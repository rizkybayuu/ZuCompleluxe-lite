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

static void zec_log(const char *fmt, ...)
{
    if (GetFileAttributesA("zumatest.log") == INVALID_FILE_ATTRIBUTES) return;
    FILE *f = fopen("zumatest.log", "a");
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
static const char s_res_extra[] = "properties\\resources_extra.xml";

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

static void zec_install_runtime_hooks(void)
{
    static int s_done = 0;
    if (s_done) return;
    s_done = 1;

    HMODULE hExe = GetModuleHandleA(NULL);
    if (!hExe) return;

    /* Determine which extra manifest exists on disk */
    const char *target_manifest = NULL;
    if (GetFileAttributesA(s_res_extra) != INVALID_FILE_ATTRIBUTES) {
        target_manifest = s_res_extra;
    }

    if (target_manifest) {
        /* 1. Redirect properties\resources.xml in FUN_0046e3b0 */
        uint32_t *pMov  = (uint32_t *)((char *)hExe + 0x6E3CC);
        uint32_t *pPush = (uint32_t *)((char *)hExe + 0x6E3F4);
        DWORD old_prot;

        if (VirtualProtect(pMov, sizeof(uint32_t), PAGE_EXECUTE_READWRITE, &old_prot)) {
            *pMov = (uint32_t)target_manifest;
            VirtualProtect(pMov, sizeof(uint32_t), old_prot, &old_prot);
            zec_log("[ZEC] Redirected FUN_0046e3b0 mov eax -> %s\n", target_manifest);
        }
        if (VirtualProtect(pPush, sizeof(uint32_t), PAGE_EXECUTE_READWRITE, &old_prot)) {
            *pPush = (uint32_t)target_manifest;
            VirtualProtect(pPush, sizeof(uint32_t), old_prot, &old_prot);
            zec_log("[ZEC] Redirected FUN_0046e3b0 push -> %s\n", target_manifest);
        }
    }

    /* 2. Dynamically patch frog-dots divisor DIV6 / DIV11 -> DIV12 at 0x0040499E */
    unsigned char *pDiv = (unsigned char *)((char *)hExe + 0x499E);
    if ((pDiv[0] == 0xB8 && pDiv[1] == 0xAB && pDiv[2] == 0xAA && pDiv[3] == 0xAA && pDiv[4] == 0x2A) ||
        (pDiv[0] == 0x8B && pDiv[1] == 0xC2 && pDiv[2] == 0x99 && pDiv[3] == 0x51 && (pDiv[4] == 0x6A && (pDiv[5] == 0x0B || pDiv[5] == 0x0C)))) {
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
#define RES_IMAGE(r) (*(uint32_t *)((r) + 0x40))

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
    head = *(uint8_t **)((uint8_t *)resMgr + 8);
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
    color = clamp_color(color);
    switch (baseId) {
    case 0x56: return pick(K_ACCURACY,  color);
    case 0x5C: return pick(K_BACKWARDS, color);
    case 0x62: return pick(K_SLOW,      color);
    default:   return g_blk ? AT(GetImageFn, g_blk->game_get_image)(color + baseId) : NULL;
    }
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

ZEC_API int __cdecl ZEC_NumColors(int tier, int sub, int stage, int isGauntlet, int xmlColors)
{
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
        HMODULE hZep = GetModuleHandleA("zumaextrapath.dll");
        if (hZep) {
            s_pZepSync = (ZepSyncFn)GetProcAddress(hZep, "ZEP_SyncLevelDesc");
        }
        s_zepLookupDone = 1;
    }
    if (s_pZepSync) {
        s_pZepSync(level);
    }
}
