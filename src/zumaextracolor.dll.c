/*
 * zumaextracolor.dll.c - 12-ball color sidecar for Zuma Deluxe 1.0.0.1 retail
 *
 * Implements resource image lookup, extraction from std::map<std::string, ResInfo*>,
 * and dynamic color progression for Gauntlet and Adventure modes.
 * Linked dynamically via .zdata IAT and .zcol pure RX trampoline section.
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

#if defined(_WIN32)
#  define ZEC_API __declspec(dllexport)
#else
#  define ZEC_API
#  define __cdecl
#endif

#define ZEC_MAGIC     0x4243455Au   /* "ZECB" little-endian */
#define ZEC_VERSION   1u
#define ZEC_NSLOTS    12            /* colors 0..11 */
#define ZEC_NVANILLA  6             /* colors 0..5 come from the game's own globals */
#define ZEC_NEXTRA    6             /* orange, navy, cyan, black, cream, brown */
#define ZEC_NKINDS    6
#define ZEC_NODE_CAP  200000        /* sanity cap for the tree walk */

enum { K_BALL, K_ACCURACY, K_BACKWARDS, K_SLOW, K_BOMB, K_LIGHT };

#include <windows.h>
#include "zuma_abi.h"
#include "zuma_conf_path.h"
#include "zuma_hook_util.h"
#include "zuma_res_merger.h"
#include "zuma_alg_synth.h"

static void zec_log(const char *fmt, ...)
{
    char gdir[MAX_PATH] = {0};
    char logpath[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    FILE *f = NULL;
    if (gdir[0] && strlen(gdir) + 16 < MAX_PATH) {
        snprintf(logpath, sizeof(logpath), "%s\\zumatest.log", gdir);
        if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES) f = fopen(logpath, "a");
    }
    if (!f && GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        f = fopen("zumatest.log", "a");
    }
    if (!f) return;
    fprintf(f, "[%8lu][ExtraColor] ", (unsigned long)GetTickCount());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fflush(f);
    fclose(f);
}

/* Written statically by the patcher at the start of the .zdata cave (all fields are VAs/dwords). */
typedef struct ZecBlock {
    uint32_t magic;
    uint32_t version;
    uint32_t images[ZEC_NKINDS];                   /* VA of each 12-slot Image* array in .zdata   */
    uint32_t vanilla[ZEC_NKINDS][ZEC_NVANILLA];    /* VA of game globals holding Image* (0..5)    */
    uint32_t gauntlet_flag;                        /* VA of mode flag, set by the entry stub      */
    uint32_t game_get_image;                       /* VA of GetImage(int id), cdecl (0x42A010)    */
} ZecBlock;

typedef void *(__cdecl *GetImageFn)(int);
#define AT(T, va) ((T)(uintptr_t)(va))

static const ZecBlock *g_blk;

static const char *const kColor[ZEC_NEXTRA]  = { "ORANGE", "NAVY", "CYAN", "BLACK", "CREAM", "BROWN" };
static const char *const kKind[ZEC_NKINDS]   = { "BALL", "ACCURACY", "BACKWARDS", "SLOW", "BOMB", "LIGHT" };

/* ---- 1. Resource extraction ------------------------------------------------------------ */

/* DIV12 replacement opcode sequence for Zuma.exe @ 0x0040499E (14 bytes) */
static const unsigned char s_div12_code[14] = {
    0x8B, 0xC2,                         /* mov eax, edx */
    0x99,                               /* cdq */
    0x51,                               /* push ecx */
    0x6A, 0x0C,                         /* push 12 */
    0x59,                               /* pop ecx */
    0xF7, 0xF9,                         /* idiv ecx */
    0x59,                               /* pop ecx */
    0x8B, 0xD0,                         /* mov edx, eax */
    0x90, 0x90                          /* nop nop */
};

static ZHU_Hook s_zec_hk_getimg;
static volatile LONG s_zec_in_synth = 0;

static ZasImageLibImg *zec_build_dotz_combined(ZasGetImageFn orig, ZasImageLibImg *disk_extra)
{
    ZasImageLibImg *src = zas_call_orig_or_webp(orig, "images/baDotz", 1);
    if (!src) src = zas_call_orig_or_webp(orig, "images/baDotz", 0);
    if (!src || src->mWidth < 6 || src->mHeight <= 0) {
        if (src) zas_free_image(src);
        return disk_extra;
    }
    int cell_w = (src->mWidth % 6 == 0) ? (src->mWidth / 6) : src->mHeight;
    if (cell_w <= 0) {
        zas_free_image(src);
        return disk_extra;
    }
    int h = src->mHeight;
    int base_w = 6 * cell_w;
    int total_w = 12 * cell_w;
    ZasImageLibImg *dst = zas_alloc_image(total_w, h, zec_log);
    if (!dst) {
        zas_free_image(src);
        return disk_extra;
    }

    int copy_w = (src->mWidth < base_w) ? src->mWidth : base_w;
    for (int y = 0; y < h; ++y) {
        memcpy(dst->mBits + (size_t)y * (size_t)total_w,
               src->mBits + (size_t)y * (size_t)src->mWidth,
               (size_t)copy_w * sizeof(uint32_t));
    }
    zas_free_image(src);

    if (disk_extra && disk_extra->mWidth > 0 && disk_extra->mHeight > 0 && disk_extra->mBits) {
        /* Pure-delta 6-col baDotz_extra (e.g. 90x15) uses src_x0=0; legacy 12-col uses src_x0=half width. */
        int is_legacy_full = (disk_extra->mWidth >= 11 * disk_extra->mHeight);
        int ext_src_x0 = is_legacy_full ? (disk_extra->mWidth / 2) : 0;
        int ext_src_w  = disk_extra->mWidth - ext_src_x0;
        if (ext_src_w <= 0) { ext_src_x0 = 0; ext_src_w = disk_extra->mWidth; }
        for (int y = 0; y < h; ++y) {
            int sy = (y * disk_extra->mHeight) / h;
            for (int x = 0; x < base_w; ++x) {
                int sx = ext_src_x0 + (x * ext_src_w) / base_w;
                if (sx >= disk_extra->mWidth) sx = disk_extra->mWidth - 1;
                dst->mBits[(size_t)y * (size_t)total_w + (size_t)(base_w + x)] =
                    disk_extra->mBits[(size_t)sy * (size_t)disk_extra->mWidth + (size_t)sx];
            }
        }
        zas_free_image(disk_extra);
        zec_log("[ZEC] Stitched baDotz (0..5) + %s baDotz_extra (6..11) -> %dx%d\n",
                is_legacy_full ? "legacy-tail" : "pure-delta", total_w, h);
        return dst;
    }

    static const struct { int src_dot; int col_id; int mode; } k_map[6] = {
        { 1, ZAS_COL_ORANGE, 1 },
        { 0, ZAS_COL_NAVY,   2 },
        { 0, ZAS_COL_CYAN,   1 },
        { 3, ZAS_COL_BLACK,  3 },
        { 1, ZAS_COL_CREAM,  1 },
        { 4, ZAS_COL_BROWN,  0 }
    };
    for (int k = 0; k < 6; ++k) {
        int sx0 = k_map[k].src_dot * cell_w;
        int dx0 = (6 + k) * cell_w;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < cell_w; ++x) {
                uint32_t px = dst->mBits[(size_t)y * (size_t)total_w + (size_t)(sx0 + x)];
                uint32_t a = px & 0xFF000000u;
                uint8_t r = (uint8_t)((px >> 16) & 0xFFu);
                uint8_t g = (uint8_t)((px >>  8) & 0xFFu);
                uint8_t b = (uint8_t)( px        & 0xFFu);
                uint8_t ro = r, go = g, bo = b;
                if (k_map[k].mode == 1) {
                    zas_hsv_jcb_transform(r, g, b, k_map[k].col_id, 0, &ro, &go, &bo);
                } else {
                    zas_hsv_dark_palette_transform(r, g, b, k_map[k].col_id, 0, &ro, &go, &bo);
                }
                dst->mBits[(size_t)y * (size_t)total_w + (size_t)(dx0 + x)] =
                    a | ((uint32_t)ro << 16) | ((uint32_t)go << 8) | (uint32_t)bo;
            }
        }
    }
    zec_log("[ZEC] Synthesized baDotz_extra (%dx%d) from active mod baDotz\n", total_w, h);
    {
        /* Save pure-delta columns (6..11) to cached_images/baDotz_extra.png */
        ZasImageLibImg *delta = zas_alloc_image(6 * cell_w, h, zec_log);
        if (delta && delta->mBits) {
            for (int y = 0; y < h; ++y) {
                memcpy(delta->mBits + (size_t)y * (size_t)(6 * cell_w),
                       dst->mBits + (size_t)y * (size_t)total_w + (size_t)(6 * cell_w),
                       (size_t)(6 * cell_w) * sizeof(uint32_t));
            }
            zas_save_cached_image("baDotz_extra", delta, zec_log);
            zas_free_image(delta);
        }
    }
    return dst;
}

static void * __cdecl hk_zec_ImageLibGetImage(void *msvc_str, int look_for_alpha)
{
    ZasGetImageFn orig = (ZasGetImageFn)(uintptr_t)s_zec_hk_getimg.trampoline;
    if (!orig) return NULL;
    if (InterlockedCompareExchange(&s_zec_in_synth, 1, 0) != 0) {
        return orig(msvc_str, look_for_alpha);
    }

    char req[280] = {0}, stem[128] = {0};
    zhu_read_msvc_string(msvc_str, req, sizeof(req));
    zas_normalize_stem(req, stem, sizeof(stem));

    /* Always stitch active mod's baDotz (cols 0..5) with pure-delta baDotz_extra (cols 6..11). */
    if (strcmp(stem, "badotz_extra") == 0) {
        ZasImageLibImg *disk_extra = (ZasImageLibImg *)orig(msvc_str, look_for_alpha);
        if (!disk_extra) {
            disk_extra = zas_try_load_cached(orig, "baDotz_extra", look_for_alpha);
        }
        ZasImageLibImg *combined = zec_build_dotz_combined(orig, disk_extra);
        InterlockedExchange(&s_zec_in_synth, 0);
        return combined;
    }

    void *img = orig(msvc_str, look_for_alpha);
    if (img) {
        InterlockedExchange(&s_zec_in_synth, 0);
        return img;
    }

    ZasImageLibImg *cached = zas_try_load_cached(orig, stem, look_for_alpha);
    if (cached) {
        InterlockedExchange(&s_zec_in_synth, 0);
        return cached;
    }

    ZasImageLibImg *out = NULL;
    if (strncmp(stem, "baball", 6) == 0) {
        static const struct { const char *name; const char *donor; int col_id; } k_balls[6] = {
            { "orange", "images/baBallBlue",   ZAS_COL_ORANGE },
            { "navy",   "images/baBallYellow", ZAS_COL_NAVY   },
            { "cyan",   "images/baBallRed",    ZAS_COL_CYAN   },
            { "black",  "images/baBallGreen",  ZAS_COL_BLACK  },
            { "cream",  "images/baBallWhite",  ZAS_COL_CREAM  },
            { "brown",  "images/baBallPurple", ZAS_COL_BROWN  }
        };
        for (int i = 0; i < 6; ++i) {
            if (strcmp(stem + 6, k_balls[i].name) == 0) {
                out = zas_call_orig_or_webp(orig, k_balls[i].donor, look_for_alpha);
                if (out) {
                    zas_recolor_pixels_inplace(out, k_balls[i].col_id, 1, 0, 0, 0);
                    zec_log("[ZEC] Synthesized %s (%dx%d) from %s\n", stem, out->mWidth, out->mHeight, k_balls[i].donor);
                }
                break;
            }
        }
    } else if (strncmp(stem, "ba", 2) == 0) {
        static const char *const k_types[5] = { "accuracy", "backwards", "bomb", "light", "slow" };
        static const char *const k_type_case[5] = { "Accuracy", "Backwards", "Bomb", "Light", "Slow" };
        static const struct { const char *name; const char *src_col; int col_id; int use_jcb; } k_cols[6] = {
            { "orange", "Yellow", ZAS_COL_ORANGE, 1 },
            { "navy",   "Yellow", ZAS_COL_NAVY,   0 },
            { "cyan",   "Blue",   ZAS_COL_CYAN,   1 },
            { "black",  "Green",  ZAS_COL_BLACK,  0 },
            { "cream",  "Yellow", ZAS_COL_CREAM,  1 },
            { "brown",  "Purple", ZAS_COL_BROWN,  0 }
        };
        for (int t = 0; t < 5 && !out; ++t) {
            size_t tl = strlen(k_types[t]);
            if (strncmp(stem + 2, k_types[t], tl) == 0) {
                const char *cname = stem + 2 + tl;
                for (int c = 0; c < 6; ++c) {
                    if (strcmp(cname, k_cols[c].name) == 0) {
                        char donor[96];
                        snprintf(donor, sizeof(donor), "images/ba%s%s", k_type_case[t], k_cols[c].src_col);
                        out = zas_call_orig_or_webp(orig, donor, look_for_alpha);
                        if (out) {
                            int is_light = (t == 3);
                            zas_recolor_pixels_inplace(out, k_cols[c].col_id, 0, is_light, k_cols[c].use_jcb, 1);
                            zec_log("[ZEC] Synthesized %s (%dx%d) from %s\n", stem, out->mWidth, out->mHeight, donor);
                        }
                        break;
                    }
                }
                break;
            }
        }
    }

    if (out) {
        zas_save_cached_image(stem, out, zec_log);
    }
    InterlockedExchange(&s_zec_in_synth, 0);
    return out;
}

static void zec_install_runtime_hooks(void)
{
    static int s_done = 0;
    if (s_done) return;
    s_done = 1;

    HMODULE hExe = GetModuleHandleA(NULL);
    if (!hExe) return;

    /* 1. Ensure dual-manifest XML merger is installed (no-op if zumadllchecker already installed it) */
    zuma_install_res_merger_hook("ZEC", zec_log);

    /* 1b. Pure-math ImageLib::GetImage runtime fallback for 6 extra balls, 30 powerups, baDotz_extra */
    void *p_getimg = zhu_get_imagelib_getimage(zec_log);
    if (p_getimg) {
        zhu_install_trampoline(&s_zec_hk_getimg, p_getimg, 5,
                               (void *)(uintptr_t)hk_zec_ImageLibGetImage, "ImageLib::GetImage(ZEC)", zec_log);
    }

    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)hExe;
    const IMAGE_NT_HEADERS *nt = (dos && dos->e_magic == IMAGE_DOS_SIGNATURE)
        ? (const IMAGE_NT_HEADERS *)((const uint8_t *)hExe + dos->e_lfanew) : NULL;

    /* 2. Dynamically patch frog-dots divisor DIV6 / DIV11 -> DIV12 in Ball::Draw */
    unsigned char *pDiv = NULL;
    if (nt && nt->Signature == IMAGE_NT_SIGNATURE) {
        const IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
            if (sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) {
                uint8_t *tbase = (uint8_t *)hExe + sec[i].VirtualAddress;
                size_t tsize = sec[i].Misc.VirtualSize;
                const uint8_t *hit = zhu_find_pattern_in_range(tbase, tsize,
                    "8B 51 ?? B8 AB AA AA 2A F7 EA 8B C2 C1 E8 1F 03 ?? 8B 51");
                if (!hit) {
                    hit = zhu_find_pattern_in_range(tbase, tsize,
                        "8B 51 ?? B8 AB AA AA 2A F7 EA 8B C2 C1 E8 1F 03 ?? 8B 41");
                }
                if (!hit) {
                    hit = zhu_find_pattern_in_range(tbase, tsize,
                        "8B 51 ?? 8B C2 99 51 6A");
                }
                if (hit) pDiv = (unsigned char *)(hit + 3);
                break;
            }
        }
    }
    if (!pDiv && !zuma_abi_is_vc80()) {
        pDiv = (unsigned char *)((char *)hExe + 0x499E);
    }
    if (pDiv &&
        ((pDiv[0] == 0xB8 && pDiv[1] == 0xAB && pDiv[2] == 0xAA && pDiv[3] == 0xAA && pDiv[4] == 0x2A) ||
         (pDiv[0] == 0x8B && pDiv[1] == 0xC2 && pDiv[2] == 0x99 && pDiv[3] == 0x51 && (pDiv[4] == 0x6A && (pDiv[5] == 0x0B || pDiv[5] == 0x0C))))) {
        DWORD old_prot;
        if (VirtualProtect(pDiv, sizeof(s_div12_code), PAGE_EXECUTE_READWRITE, &old_prot)) {
            memcpy(pDiv, s_div12_code, sizeof(s_div12_code));
            VirtualProtect(pDiv, sizeof(s_div12_code), old_prot, &old_prot);
            zec_log("[ZEC] Patched frog-dots divisor to DIV12 @ %p\n", pDiv);
        }
    }
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved)
{
    (void)hinstDLL;
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        zec_install_runtime_hooks();
    }
    return TRUE;
}

/* MSVC 7.1 std::map<std::string, ResInfo*> node, as used by the existing cave:
 *   +0x00 left, +0x04 parent, +0x08 right
 *   +0x0C std::string { alloc, buf[16] @+0x10, size @+0x20, res @+0x24 }  (res<16 => inline)
 *   +0x28 ResInfo*   (image pointer = ResInfo +0x40)
 *   +0x2C color, +0x2D isnil
 */
#define N_LEFT(n)   (*(uint8_t **)((n) + 0x00))
#define N_RIGHT(n)  (*(uint8_t **)((n) + 0x08))
#define N_ISNIL(n)  (*(uint8_t *)((n) + 0x2D))
#define N_KEYRES(n) (*(uint32_t *)((n) + 0x24))
#define N_KEY(n)    (N_KEYRES(n) < 16 ? (const char *)((n) + 0x10) : *(const char **)((n) + 0x10))
#define N_RES(n)    (*(uint8_t **)((n) + 0x28))
static uint32_t zec_res_get_image(const uint8_t *r)
{
    return (uint32_t)(uintptr_t)zhu_imgres_get_ddimage(r);
}
#define RES_IMAGE(r) zec_res_get_image(r)

static int classify(const char *k, int *color, int *kind)
{
    int c, kd;
    if (strncmp(k, "IMAGE_", 6) != 0) return 0;
    k += 6;
    for (c = 0; c < ZEC_NEXTRA; c++) {
        size_t l = strlen(kColor[c]);
        if (strncmp(k, kColor[c], l) == 0 && k[l] == '_') {
            for (kd = 0; kd < ZEC_NKINDS; kd++)
                if (strcmp(k + l + 1, kKind[kd]) == 0) { *color = c; *kind = kd; return 1; }
        }
    }
    return 0;
}

static void walk(uint8_t *n, uint8_t *head, int *budget)
{
    int color, kind;
    uint8_t *res;
    if (!n || n == head || N_ISNIL(n) || --*budget < 0) return;
    walk(N_LEFT(n), head, budget);
    res = N_RES(n);
    if (res && RES_IMAGE(res) && classify(N_KEY(n), &color, &kind)) {
        uint32_t img = RES_IMAGE(res);
        AT(uint32_t *, g_blk->images[kind])[ZEC_NVANILLA + color] = img;
        zec_log("[ZEC] Matched %s -> kind=%d, color=%d, img=0x%08X\n", N_KEY(n), kind, color, img);
    }
    walk(N_RIGHT(n), head, budget);
}

/* Called by the extraction stub AFTER the vanilla extractor ran. resMgr = the stub's argument. */
ZEC_API void __cdecl ZEC_ExtractAll(void *resMgr, const ZecBlock *blk)
{
    zec_install_runtime_hooks();
    int k, i, budget = ZEC_NODE_CAP;
    uint8_t *head, *root;
    zec_log("[ZEC] ZEC_ExtractAll called: resMgr=%p, blk=%p\n", resMgr, blk);
    if (!blk) {
        zec_log("[ZEC] Error: blk is NULL\n");
        return;
    }
    zec_log("[ZEC] blk magic=0x%08X, ver=%u\n", blk->magic, blk->version);
    if (blk->magic != ZEC_MAGIC || blk->version != ZEC_VERSION || !resMgr) {
        zec_log("[ZEC] Error: validation failed (magic/ver/resMgr)\n");
        return;
    }
    g_blk = blk;
    for (k = 0; k < ZEC_NKINDS; k++) {
        for (i = 0; i < ZEC_NVANILLA; i++) {
            uint32_t v_va = blk->vanilla[k][i];
            uint32_t v_val = *AT(uint32_t *, v_va);
            AT(uint32_t *, blk->images[k])[i] = v_val;
        }
    }
    zec_log("[ZEC] Vanilla globals copied successfully\n");
    const ZumaAbiHeader *abi = zuma_get_abi();
    uint32_t map_off = (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->resmgr_imgmap_offset)
        ? abi->resmgr_imgmap_offset : (zuma_abi_is_vc80() ? 0x14u : 0x08u);
    head = *(uint8_t **)((uint8_t *)resMgr + map_off);
    zec_log("[ZEC] head=%p\n", head);
    if (!head) return;
    root = *(uint8_t **)(head + 4);
    zec_log("[ZEC] root=%p\n", root);
    walk(root, head, &budget);
    zec_log("[ZEC] Tree walk complete. Remaining budget=%d\n", budget);
}

/* ---- 2. Image getters (cdecl, called through 6-byte "jmp [IAT]" thunks) ---------------- */
static int clamp_color(int c) { return c < 0 ? 0 : (c > ZEC_NSLOTS - 1 ? ZEC_NSLOTS - 1 : c); }

static void *pick(int kind, int color)
{
    uint32_t *a;
    uint32_t img;
    if (!g_blk) return NULL;
    a = AT(uint32_t *, g_blk->images[kind]);
    img = a[clamp_color(color)];
    return AT(void *, img ? img : a[0]);          /* never return NULL */
}

ZEC_API void *__cdecl ZEC_GetBallImage(int color)  { return pick(K_BALL,  color); }
ZEC_API void *__cdecl ZEC_GetBombImage(int color)  { return pick(K_BOMB,  color); }
ZEC_API void *__cdecl ZEC_GetLightImage(int color) { return pick(K_LIGHT, color); }

/* Original convention: color on the stack, base id in ECX. The stub thunk converts it to
 * cdecl (color, baseId), so this stays a normal exported function. */
ZEC_API void *__cdecl ZEC_GetPowerupImage(int color, int baseId)
{
    const int p_delta = zuma_abi_is_vc80() ? 0x0D : 0x00;
    color = clamp_color(color);
    if (baseId == 0x56 + p_delta) return pick(K_ACCURACY,  color);
    if (baseId == 0x5C + p_delta) return pick(K_BACKWARDS, color);
    if (baseId == 0x62 + p_delta) return pick(K_SLOW,      color);
    return g_blk ? AT(GetImageFn, g_blk->game_get_image)(color + baseId) : NULL;
}

/* ---- 3. Color progression --------------------------------------------------------------- */
/*
 * Color progression rules:
 * In build_full:
 * - Default Adventure:
 *     Stage 1 - 3 (stage 0..2)   : 4 colors
 *     Stage 4 - 6 (stage 3..5)   : 6 colors
 *     Stage 7 - 9 (stage 6..8)   : 8 colors
 *     Stage 10 - 12 (stage 9..11): 10 colors
 *     Stage 13+ (stage >= 12)    : 12 colors (Cream + Brown)
 * - Default Gauntlet:
 *     Rabbit (tier 0)            : 4 colors
 *     Eagle (tier 1)             : 6 colors
 *     Jaguar (tier 2)            : 8 colors
 *     Sun God 1 - 7 (tier 3, sub 0..6): 10 colors
 *     Sun God 8+ (tier 3, sub >= 7)   : 12 colors (Cream + Brown)
 *     Beyond Sun God (tier > 3)       : 12 colors (Cream + Brown)
 * - Manual XML Override:
 *     If xmlColors > 0 (manually specified in levels.xml), default is ignored!
 *     The level uses the manual XML setting (clamped between 1 and 12).
 */
static const uint8_t kAdvByStage[15] = {
    4, 4, 4,       /* Stage 1, 2, 3   -> 4 colors */
    6, 6, 6,       /* Stage 4, 5, 6   -> 6 colors */
    8, 8, 8,       /* Stage 7, 8, 9   -> 8 colors */
    10, 10, 10,    /* Stage 10, 11, 12-> 10 colors */
    12, 12, 12     /* Stage 13+       -> 12 colors (Cream + Brown) */
};

static int zec_is_chaos12_active(void)
{
    static HMODULE s_zac = NULL;
    typedef int (__cdecl *Fn)(void);
    static Fn s_fn = NULL;
    HMODULE h = GetModuleHandleA("zumaachievement.dll");
    if (h != s_zac) {
        s_zac = h;
        s_fn = h ? (Fn)(uintptr_t)GetProcAddress(h, "ZAC_IsChaos12Active") : NULL;
    }
    return (s_fn && s_fn() != 0) ? 1 : 0;
}

ZEC_API int __cdecl ZEC_NumColors(int tier, int sub, int stage, int isGauntlet, int xmlColors)
{
    if (zec_is_chaos12_active()) return ZEC_NSLOTS;
    /* Manual XML Override: if manual color variable in levels.xml, ignore default (applies to all modes) */
    if (xmlColors > 0) {
        if (xmlColors > ZEC_NSLOTS) return ZEC_NSLOTS;
        if (xmlColors < 1) return 1;
        return xmlColors;
    }

    if (isGauntlet) {
        if (tier < 0) tier = 0;
        if (tier == 0) return 4;
        if (tier == 1) return 6;
        if (tier == 2) return 8;
        if (tier == 3) return (sub >= 7) ? 12 : 10;
        return 12;
    }

    /* Default Adventure progression: Stage 13+ (stage >= 12) gets 12 colors naturally */
    if (stage < 0) stage = 0;
    if (stage >= 12) return 12;
    return kAdvByStage[stage];
}

/* Replacement for vanilla's "curve->mNumColors = esi" loop.
 * level = edi at the loop, count = eax (vanilla 0x404CF0 result, max 3).
 * Slot i colors field = level + 0xE4 + i*0x7C. */
ZEC_API void __cdecl ZEC_ApplyColors(uint8_t *level, int count, int isGauntlet)
{
    int i, n, stage, sub, xml_colors;
    if (!level || count <= 0) return;

    /* 12-Color Chaos mutator overrides ColorRamp and XML defaults directly */
    if (zec_is_chaos12_active()) {
        for (i = 0; i < count; i++) {
            *(int *)(level + 0xE4 + i * 0x7C) = ZEC_NSLOTS;
        }
        typedef void (__cdecl *ZepSyncFn)(void *);
        HMODULE hZep = GetModuleHandleA("zumaextracurve.dll");
        if (hZep) {
            ZepSyncFn fn = (ZepSyncFn)(uintptr_t)GetProcAddress(hZep, "ZEP_SyncLevelDesc");
            if (fn) fn(level);
        }
        zec_log("[ZEC] Chaos12 mutator active: forced %d colors on %d curves\n", ZEC_NSLOTS, count);
        return;
    }

    /* Delegate to zumacolorramp.dll when loaded and active */
    typedef int (__cdecl *ZcrApplyFn)(uint8_t *, int, int);
    static ZcrApplyFn s_pZcrApply = NULL;
    static int s_zcrLookupDone = 0;
    if (!s_zcrLookupDone) {
        HMODULE hZcr = GetModuleHandleA("zumacolorramp.dll");
        if (hZcr) {
            s_pZcrApply = (ZcrApplyFn)(uintptr_t)GetProcAddress(hZcr, "ZCR_OnApplyLevel");
        }
        s_zcrLookupDone = 1;
    }
    if (s_pZcrApply) {
        int start_c = s_pZcrApply(level, count, isGauntlet);
        if (start_c > 0) {
            zec_log("[ZEC] Delegated level colors to zumacolorramp.dll (start=%d, curves=%d)\n",
                    start_c, count);
            return;
        }
    }

    stage = *(int *)(level + 0xA4);
    sub   = *(int *)(level + 0xA8);
    xml_colors = *(int *)(level + 0xE4);

    n = ZEC_NumColors(stage, sub, stage, isGauntlet, xml_colors);
    zec_log("[ZEC] ApplyColors: isGauntlet=%d, stage=%d, sub=%d, xml=%d -> result=%d (curves=%d)\n",
            isGauntlet, stage, sub, xml_colors, n, count);

    for (i = 0; i < count; i++) {
        *(int *)(level + 0xE4 + i * 0x7C) = n;
    }

    /* Keep sidecar extra curves (curve4+) instantly synchronized */
    typedef void (__cdecl *ZepSyncFn)(void *);
    static ZepSyncFn s_pZepSync = NULL;
    static int s_zepLookupDone = 0;
    if (!s_zepLookupDone) {
        HMODULE hZep = GetModuleHandleA("zumaextracurve.dll");
        if (hZep) {
            s_pZepSync = (ZepSyncFn)GetProcAddress(hZep, "ZEP_SyncLevelDesc");
        }
        s_zepLookupDone = 1;
    }
    if (s_pZepSync) {
        s_pZepSync(level);
    }
}
