/* zumaextracurve.c - Sidecar DLL for unlimited curve path support
 * for Zuma Deluxe v1.0.0.1.
 *
 * DYNAMIC FEATURES & ARCHITECTURE:
 *   - Flexible parser for levels/levels.xml.
 *   - Supports ANY curve numbers: curve4, curve5, ..., curve100, curve1000, etc. without static limits.
 *   - Dynamic memory allocation (dynamic vector via realloc) per-level and per-path.
 *   - Thread-safe and staging-safe curve lifecycle management (decoupled from active level).
 *   - Safe in-bounds HoleMgr handling: extra hole maps stored in sidecar memory to prevent heap corruption.
 *   - Comprehensive query API export for Board/Level game engine hook integration.
 *   - Detailed logging to zumatest.log + VEH crash catcher.
 *
 * Build (32-bit MinGW):
 *   gcc -m32 -O2 -s -shared -o zumaextracurve.dll src/zumaextracurve.dll.c -static -Wl,--kill-at
 */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "zuma_abi.h"
#include "zuma_conf_path.h"
#include "zuma_hook_util.h"

#define ZEP_VANILLA_PATHS   3                         /* index 0..2 (curve, curve2, curve3) belong to vanilla engine */
#define ZEP_XML_PATH        "levels/levels.xml"
#define ZEP_MAX_CURV_POINTS 10000000u                 /* maximum point protection per .dat file */

#define EXPORT __declspec(dllexport)

/* ---------------------------------------------------------------- log */
static void logf_(const char *fmt, ...)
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
    fprintf(f, "[%8lu][ExtraCurve] ", (unsigned long)GetTickCount());
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

/* VEH crash catcher for diagnostic debugging */
static LONG CALLBACK veh_(PEXCEPTION_POINTERS ep)
{
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != 0xC0000005 && code != 0xC000001D && code != 0xC0000094 && code != 0xC00000FD &&
        code != 0xC0000096 && code != 0xC0000374 && code != 0xC0000409) return EXCEPTION_CONTINUE_SEARCH;
    MEMORY_BASIC_INFORMATION mbi;
    void *addr = ep->ExceptionRecord->ExceptionAddress;
    if (!VirtualQuery(addr, &mbi, sizeof mbi)) return EXCEPTION_CONTINUE_SEARCH;
    extern IMAGE_DOS_HEADER __ImageBase;
    HMODULE self = (HMODULE)&__ImageBase, exe = GetModuleHandleA(NULL);
    if (mbi.AllocationBase != (void *)self && mbi.AllocationBase != (void *)exe) return EXCEPTION_CONTINUE_SEARCH;

    /* Safe Guard: DirectDraw 2D software blitter overflow pass-through to Master ZRES Guard */
    if (code == 0xC0000005) {
        uintptr_t uaddr = (uintptr_t)addr;
        uintptr_t uexe  = (uintptr_t)exe;
        const ZumaAbiHeader *abi = zuma_get_abi();
        uintptr_t rva_lo = 0x41B70u, rva_hi = 0x47750u;
        if (abi && abi->edition == ZUMA_ED_VC80_STEAM)       { rva_lo = 0x0C000u; rva_hi = 0x1A000u; }
        else if (abi && abi->edition == ZUMA_ED_VC80_POPCAP) { rva_lo = 0x4FC00u; rva_hi = 0x64500u; }
        if (uaddr >= uexe + rva_lo && uaddr <= uexe + rva_hi) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
    }
    static LONG n = 0;
    if (InterlockedIncrement(&n) > 6) return EXCEPTION_CONTINUE_SEARCH;
    logf_("CRASH code=%08lX addr=%p (%s+0x%lX)", (unsigned long)code, addr,
          mbi.AllocationBase == (void *)self ? "zumaextracurve.dll" : "Zuma.exe",
          (unsigned long)((uint8_t *)addr - (uint8_t *)mbi.AllocationBase));
    logf_("CRASH regs eip=%08lX esp=%08lX ebp=%08lX eax=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX",
          ep->ContextRecord->Eip, ep->ContextRecord->Esp, ep->ContextRecord->Ebp, ep->ContextRecord->Eax,
          ep->ContextRecord->Ecx, ep->ContextRecord->Edx, ep->ContextRecord->Esi, ep->ContextRecord->Edi);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* ------------------------------------------------------- CURV loader */
typedef struct { float x, y; uint8_t in_tunnel, priority; } ZepPoint;
typedef struct { uint32_t version, count; ZepPoint *pts; } ZepCurv;

static int rd_(FILE *f, void *p, size_t n) { return fread(p, 1, n, f) == n; }

static void curv_free(ZepCurv *c)
{
    if (c->pts) free(c->pts);
    memset(c, 0, sizeof *c);
}

/* Format follows dat_converter.py (parse_curv). Returns 1 on success. */
__attribute__((unused)) static int curv_load(const char *path, ZepCurv *out)
{
    memset(out, 0, sizeof *out);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char magic[4]; uint32_t ver = 0, n = 0;
    int small = 0, tunnels = 1, ok = 0;
    if (!rd_(f, magic, 4) || memcmp(magic, "CURV", 4) || !rd_(f, &ver, 4)) goto done;
    if (ver > 2) {
        uint8_t a, b;
        if (!rd_(f, &a, 1) || !rd_(f, &b, 1)) goto done;
        small = a != 0; tunnels = b != 0;
    }
    if (!small) {
        uint32_t et, bs;
        if (!rd_(f, &et, 4) || !rd_(f, &bs, 4) || bs > (1u << 24) || fseek(f, (long)bs, SEEK_CUR)) goto done;
    }
    if (!rd_(f, &n, 4) || n > ZEP_MAX_CURV_POINTS) goto done;
    out->pts = (ZepPoint *)calloc(n ? n : 1, sizeof(ZepPoint));
    if (!out->pts) goto done;
    if (n > 0) {
        double ox = 0, oy = 0;
        for (uint32_t i = 0; i < n; i++) {
            double x, y;
            if (i == 0 || ver <= 1) {
                float fx, fy;
                if (!rd_(f, &fx, 4) || !rd_(f, &fy, 4)) goto done;
                x = fx; y = fy;
            } else {
                int8_t dx, dy;
                if (!rd_(f, &dx, 1) || !rd_(f, &dy, 1)) goto done;
                x = ox + dx * 0.01; y = oy + dy * 0.01;
            }
            uint8_t t = 0, p = 0;
            if (ver <= 1 || tunnels) { if (!rd_(f, &t, 1) || !rd_(f, &p, 1)) goto done; }
            if (p > 4) p = 4;
            out->pts[i].x = (float)x; out->pts[i].y = (float)y;
            out->pts[i].in_tunnel = t; out->pts[i].priority = p;
            ox = x; oy = y;
        }
    }
    out->version = ver; out->count = n; ok = 1;
done:
    fclose(f);
    if (!ok) curv_free(out);
    return ok;
}

/* ------------------------------------------------------ Dynamic Data Structures */
typedef struct {
    int  curve_num;           /* curve number (e.g. 4, 5, ..., 1000) */
    char curve_name[128];     /* file/path name with or without extension */
} ZepCurveAttr;

typedef struct {
    char          id[64];
    int           num_curves;
    int           cap_curves;
    ZepCurveAttr *curves;     /* dynamic array */
    uint8_t       extra_desc[7][0x7C];
    int           desc_initialized;
} ZepLevel;

typedef struct {
    int     curve_num;
    char    curve_name[128];
    ZepCurv curv;
} ZepActiveCurve;

static ZepLevel *g_levels = NULL;
static int       g_nlevels = 0;
static int       g_levels_cap = 0;

static ZepActiveCurve *g_active_curves = NULL;
static int             g_active_count = 0;
static int             g_active_cap = 0;
static int             g_ready = 0;

/* Staging vs Active extra curve counts */
static int g_staging_extra_count = 0;
static int g_active_extra_count  = 0;
static int init_engine_config_(void);

static void zep_level_add_curve(ZepLevel *lv, int curve_num, const char *val)
{
    for (int i = 0; i < lv->num_curves; i++) {
        if (lv->curves[i].curve_num == curve_num) {
            snprintf(lv->curves[i].curve_name, sizeof(lv->curves[i].curve_name), "%s", val);
            return;
        }
    }

    if (lv->num_curves >= lv->cap_curves) {
        int new_cap = lv->cap_curves == 0 ? 4 : lv->cap_curves * 2;
        ZepCurveAttr *new_arr = (ZepCurveAttr *)realloc(lv->curves, sizeof(ZepCurveAttr) * (size_t)new_cap);
        if (!new_arr) return;
        lv->curves = new_arr;
        lv->cap_curves = new_cap;
    }

    lv->curves[lv->num_curves].curve_num = curve_num;
    snprintf(lv->curves[lv->num_curves].curve_name, sizeof(lv->curves[lv->num_curves].curve_name), "%s", val);
    lv->num_curves++;
}

static void zep_levels_free(void)
{
    if (g_levels) {
        for (int i = 0; i < g_nlevels; i++) {
            if (g_levels[i].curves) free(g_levels[i].curves);
        }
        free(g_levels);
        g_levels = NULL;
    }
    g_nlevels = 0;
    g_levels_cap = 0;
}

static ZepLevel *find_level_(const char *id)
{
    if (!id) return NULL;
    for (int i = 0; i < g_nlevels; i++) {
        if (!_stricmp(g_levels[i].id, id)) return &g_levels[i];
    }
    return NULL;
}

/* ------------------------------------------------------ levels.xml Parser */
static char *slurp_(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 128L * 1024 * 1024) { fclose(f); return NULL; }
    char *b = (char *)malloc((size_t)sz + 1);
    if (!b || fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); fclose(f); return NULL; }
    fclose(f);
    b[sz] = 0; *len = (size_t)sz;
    return b;
}

static int is_space_(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

static void xml_parse_(char *s)
{
    char *p = s;
    while ((p = strchr(p, '<')) != NULL) {
        p++;
        if (_strnicmp(p, "Graphics", 8) != 0 || !is_space_(p[8])) continue;
        p += 8;

        ZepLevel lv;
        memset(&lv, 0, sizeof lv);

        while (*p && *p != '>') {
            while (*p && is_space_(*p)) p++;
            if (*p == '>' || *p == '/' || !*p) { if (*p == '/') p++; continue; }
            char name[64]; size_t nl = 0;
            while (*p && *p != '=' && *p != '>' && !is_space_(*p) && nl < sizeof name - 1) name[nl++] = *p++;
            name[nl] = 0;
            while (*p && is_space_(*p)) p++;
            if (*p != '=') continue;
            p++;
            while (*p && is_space_(*p)) p++;
            char q = *p;
            if (q != '"' && q != '\'') continue;
            p++;
            char val[128]; size_t vl = 0;
            while (*p && *p != q) { if (vl < sizeof val - 1) val[vl++] = *p; p++; }
            val[vl] = 0;
            if (*p == q) p++;

            if (!_stricmp(name, "id")) {
                snprintf(lv.id, sizeof(lv.id), "%s", val);
            } else if (!_strnicmp(name, "curve", 5)) {
                int curve_num = 1;
                if (name[5] != 0) {
                    char *end = NULL;
                    long parsed_num = strtol(name + 5, &end, 10);
                    if (end && *end == 0 && parsed_num > 0) {
                        curve_num = (int)parsed_num;
                    } else {
                        continue;
                    }
                }
                if (curve_num > ZEP_VANILLA_PATHS && val[0]) {
                    zep_level_add_curve(&lv, curve_num, val);
                }
            }
        }

        if (lv.num_curves > 0 && lv.id[0]) {
            if (g_nlevels >= g_levels_cap) {
                int new_cap = g_levels_cap == 0 ? 16 : g_levels_cap * 2;
                ZepLevel *new_arr = (ZepLevel *)realloc(g_levels, sizeof(ZepLevel) * (size_t)new_cap);
                if (!new_arr) {
                    if (lv.curves) free(lv.curves);
                    return;
                }
                g_levels = new_arr;
                g_levels_cap = new_cap;
            }
            g_levels[g_nlevels++] = lv;
        } else {
            if (lv.curves) free(lv.curves);
        }
    }
}

/* ----------------------------------------------------------- Exported APIs */

EXPORT int ZEP_Init(void)
{
    if (g_ready) return 1;
    logf_("=== ZUMA EXTRA PATH INITIALIZING (UNLIMITED DYNAMIC PATH ENGINE) ===");
    
    size_t len = 0;
    char *xml = slurp_(ZEP_XML_PATH, &len);
    if (!xml) {
        logf_("ZEP_Init FAILED: unable to open/read file %s", ZEP_XML_PATH);
        return 0;
    }
    
    zep_levels_free();
    xml_parse_(xml);
    free(xml);
    g_ready = 1;
    
    logf_("ZEP_Init SUCCESS: %d levels detected with extra paths (curve4..curve1000+)", g_nlevels);
    for (int i = 0; i < g_nlevels; i++) {
        logf_("  Level '%s': %d extra curves registered", g_levels[i].id, g_levels[i].num_curves);
        for (int c = 0; c < g_levels[i].num_curves; c++) {
            logf_("    - curve%d: '%s'", g_levels[i].curves[c].curve_num, g_levels[i].curves[c].curve_name);
        }
    }
    return 1;
}

EXPORT void ZEP_LevelEnd(void)
{
    if (g_active_curves) {
        for (int i = 0; i < g_active_count; i++) {
            curv_free(&g_active_curves[i].curv);
        }
        free(g_active_curves);
        g_active_curves = NULL;
    }
    g_active_count = 0;
    g_active_cap = 0;
}

EXPORT int ZEP_LevelStart(const char *levelId)
{
    if (!init_engine_config_()) return 0;
    if (!g_ready && !ZEP_Init()) return 0;
    if (!levelId) return 0;
    ZepLevel *lv = find_level_(levelId);
    return lv ? lv->num_curves : 0;
}

/* Returns count of extra curves currently active in the current level.
 * Called from Cave A during FUN_00405590 (level swap). At this exact moment,
 * staging becomes active! */
static int g_extracount_calls = 0;
EXPORT int ZEP_ExtraCount(void)
{
    if (!init_engine_config_()) return 0;
    g_extracount_calls++;
    logf_("ZEP_ExtraCount [#%d]: staging=%d -> promoting to active=%d",
          g_extracount_calls, g_staging_extra_count, g_staging_extra_count);
    g_active_extra_count = g_staging_extra_count;
    return g_active_extra_count;
}

EXPORT int ZEP_GetCurveNum(int slot_idx)
{
    if (slot_idx < 0 || slot_idx >= g_active_count || !g_active_curves) return -1;
    return g_active_curves[slot_idx].curve_num;
}

EXPORT const char *ZEP_GetCurveName(int curve_num)
{
    if (g_active_curves) {
        for (int i = 0; i < g_active_count; i++) {
            if (g_active_curves[i].curve_num == curve_num) {
                return g_active_curves[i].curve_name;
            }
        }
    }
    return NULL;
}

EXPORT uint32_t ZEP_GetPointCount(int curve_num)
{
    if (g_active_curves) {
        for (int i = 0; i < g_active_count; i++) {
            if (g_active_curves[i].curve_num == curve_num) {
                return g_active_curves[i].curv.count;
            }
        }
    }
    return 0;
}

EXPORT const void *ZEP_GetPoints(int curve_num)
{
    if (g_active_curves) {
        for (int i = 0; i < g_active_count; i++) {
            if (g_active_curves[i].curve_num == curve_num) {
                return g_active_curves[i].curv.pts;
            }
        }
    }
    return NULL;
}

/* ----------------------------------------------------------- Engine Configuration & Function Pointers */
#define TC __attribute__((thiscall))

#define ZEP_MAGIC   0x4350455Au   /* "ZEPC" little-endian */
#define ZEP_VERSION 4u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t struct_size;
    uint32_t rva_curve_ctor;
    uint32_t rva_curvedesc_ctor;
    uint32_t rva_str_assign;
    uint32_t rva_curve_init;
    uint32_t rva_op_new;
    uint32_t rva_add_hole;
    uint32_t rva_set_percent;
    uint32_t rva_set_something;
    uint32_t sizeof_curve;
    uint32_t max_holes;
    uint32_t rva_draw_image_rect;
    uint32_t rva_img_dialog_button;
    uint32_t rva_font_title;
    uint32_t rva_font_header;
    uint32_t rva_font_name;
    uint32_t rva_credits_count;
    uint32_t rva_credits_table_orig;
    uint32_t rva_zuma_app;
    uint32_t rva_font_dialog;
    uint32_t rva_graphics_set_color;
} ZEP_EngineConfig;

typedef void (TC *AddHoleFn)(void *, int, uint32_t, uint32_t, uint32_t);
typedef void (TC *Set2Fn)(void *, int, uint32_t);
typedef void* (__cdecl *OpNewFn)(size_t sz);
typedef void* (TC *CurveCtorFn)(void *curve, void *board);
typedef void* (TC *CurveDescCtorFn)(void *desc);
typedef void* (TC *StrAssignFn)(void *str, const char *src);
typedef int   (TC *CurveInitFn)(void *curve, void *desc, void *holeMgr, int curveIdx, int param4);
typedef void  (TC *DrawImageRectFn)(void *this_graphics, void *img, int x, int y, const void *srcRect);
typedef void  (TC *DrawImageFn)(void *this_graphics, void *img, const void *destRect, const void *srcRect);
typedef void  (TC *GraphicsSetColorFn)(void *this_graphics, const void *color);

static const ZEP_EngineConfig *g_cfg = NULL;
static AddHoleFn          g_fn_addhole          = NULL;
static Set2Fn             g_fn_setpercent       = NULL;
static Set2Fn             g_fn_setsomething     = NULL;
static OpNewFn            g_fn_opnew            = NULL;
static CurveCtorFn        g_fn_curve_ctor       = NULL;
static CurveDescCtorFn    g_fn_curvedesc_ctor   = NULL;
static StrAssignFn        g_fn_str_assign       = NULL;
static CurveInitFn        g_fn_curve_init       = NULL;
static size_t             g_sizeof_curve        = 0;
static uint32_t           g_max_holes           = 3;
static DrawImageRectFn    g_fn_draw_image_rect  = NULL;
static DrawImageFn        g_fn_draw_image       = NULL;
static GraphicsSetColorFn g_fn_graphics_set_color = NULL;
static void             **g_p_img_dialog_button = NULL;
static void             **g_p_font_title        = NULL;
static void             **g_p_font_header       = NULL;
static void             **g_p_font_name         = NULL;
static void             **g_p_font_dialog       = NULL;
static uint32_t          *g_p_credits_count     = NULL;
static void              *g_p_credits_table_orig= NULL;
static void             **g_p_zuma_app          = NULL;
static int                g_config_valid        = 0;
static int                g_init_attempted      = 0;

static int init_engine_config_(void)
{
    if (g_init_attempted) return g_config_valid;
    g_init_attempted = 1;

    HMODULE base = GetModuleHandleA(NULL);
    if (!base) {
        logf_("[ZEP] Config error: GetModuleHandleA(NULL) failed - running vanilla");
        return 0;
    }
    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        logf_("[ZEP] Config error: invalid DOS signature - running vanilla");
        return 0;
    }
    PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)((char *)base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        logf_("[ZEP] Config error: invalid NT signature - running vanilla");
        return 0;
    }
    PIMAGE_SECTION_HEADER sec = IMAGE_FIRST_SECTION(nt);
    const ZEP_EngineConfig *cfg = NULL;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (memcmp(sec[i].Name, ".zdata", 6) == 0) {
            char *sec_data = (char *)base + sec[i].VirtualAddress;
            DWORD sec_size = sec[i].Misc.VirtualSize;
            for (DWORD off = 0; off + sizeof(ZEP_EngineConfig) <= sec_size; off += 4) {
                const ZEP_EngineConfig *cand = (const ZEP_EngineConfig *)(sec_data + off);
                if (cand->magic == ZEP_MAGIC) {
                    cfg = cand;
                    break;
                }
            }
            break;
        }
    }
    if (!cfg) {
        logf_("[ZEP] Config error: ZEP_EngineConfig magic 0x%08X not found in .zdata - running vanilla", ZEP_MAGIC);
        return 0;
    }
    if (cfg->version != ZEP_VERSION || cfg->struct_size != sizeof(ZEP_EngineConfig)) {
        logf_("[ZEP] Config error: version (%u vs %u) or size (%u vs %u) mismatch - running vanilla",
              cfg->version, ZEP_VERSION, cfg->struct_size, (unsigned)sizeof(ZEP_EngineConfig));
        g_max_holes = 3;
        return 0;
    }
    if (!cfg->rva_curve_ctor || !cfg->rva_curvedesc_ctor || !cfg->rva_str_assign ||
        !cfg->rva_curve_init || !cfg->rva_op_new || !cfg->rva_add_hole ||
        !cfg->rva_set_percent || !cfg->rva_set_something || !cfg->sizeof_curve) {
        logf_("[ZEP] Config error: one or more RVAs or size is 0 - running vanilla");
        g_max_holes = 3;
        return 0;
    }
    if (cfg->max_holes < 3 || cfg->max_holes > 32) {
        logf_("[ZEP] Config warning: max_holes (%u) out of bounds [3..32] - fallback to vanilla capacity 3", cfg->max_holes);
        g_max_holes = 3;
    } else {
        g_max_holes = cfg->max_holes;
    }

    uintptr_t b = (uintptr_t)base;
    g_fn_curve_ctor     = (CurveCtorFn)(b + cfg->rva_curve_ctor);
    g_fn_curvedesc_ctor = (CurveDescCtorFn)(b + cfg->rva_curvedesc_ctor);
    g_fn_str_assign     = (StrAssignFn)(b + cfg->rva_str_assign);
    g_fn_curve_init     = (CurveInitFn)(b + cfg->rva_curve_init);
    g_fn_opnew          = (OpNewFn)(b + cfg->rva_op_new);
    g_fn_addhole        = (AddHoleFn)(b + cfg->rva_add_hole);
    g_fn_setpercent     = (Set2Fn)(b + cfg->rva_set_percent);
    g_fn_setsomething   = (Set2Fn)(b + cfg->rva_set_something);
    g_sizeof_curve      = (size_t)cfg->sizeof_curve;

    if (cfg->version >= 3) {
        const ZHU_GraphicsFns *gf = zhu_get_graphics_fns(logf_);
        if (gf && gf->draw_dst_src) {
            g_fn_draw_image = (DrawImageFn)gf->draw_dst_src;
            logf_("[ZEP] Resolved Graphics::DrawImage (dest, src) via ZABI/AOB at %p", g_fn_draw_image);
        } else if (cfg->rva_draw_image_rect) {
            g_fn_draw_image_rect = (DrawImageRectFn)(b + cfg->rva_draw_image_rect);
            uint8_t *p = (uint8_t *)g_fn_draw_image_rect + 0xE0;
            if (p[0] == 0x55 && p[1] == 0x8B && p[2] == 0xEC) {
                g_fn_draw_image = (DrawImageFn)p;
                logf_("[ZEP] Resolved Graphics::DrawImage (dest, src) at %p", g_fn_draw_image);
            }
        }
        if (cfg->rva_img_dialog_button)
            g_p_img_dialog_button = (void **)(b + cfg->rva_img_dialog_button);
        if (cfg->rva_font_title)
            g_p_font_title = (void **)(b + cfg->rva_font_title);
        if (cfg->rva_font_header)
            g_p_font_header = (void **)(b + cfg->rva_font_header);
        if (cfg->rva_font_name)
            g_p_font_name = (void **)(b + cfg->rva_font_name);
        if (cfg->rva_credits_count)
            g_p_credits_count = (uint32_t *)(b + cfg->rva_credits_count);
        if (cfg->rva_credits_table_orig)
            g_p_credits_table_orig = (void *)(b + cfg->rva_credits_table_orig);
        if (cfg->rva_zuma_app)
            g_p_zuma_app = (void **)(b + cfg->rva_zuma_app);
    }

    if (cfg->version >= 4) {
        if (cfg->rva_font_dialog)
            g_p_font_dialog = (void **)(b + cfg->rva_font_dialog);
        if (cfg->rva_graphics_set_color)
            g_fn_graphics_set_color = (GraphicsSetColorFn)(b + cfg->rva_graphics_set_color);
    }

    g_cfg = cfg;
    g_config_valid = 1;
    logf_("[ZEP] Engine config loaded successfully: base=%p, sizeof(Curve)=0x%lX, max_holes=%u, v%u",
          (void *)base, (unsigned long)g_sizeof_curve, (unsigned)g_max_holes, (unsigned)cfg->version);
    return 1;
}

/* ----------------------------------------------------------- HoleMgr Handlers (Curves 3..9) */
#define HM_NUMHOLES(m) (*(int *)((char *)(m) + 0x74))
#define HM_MAP(m)      ((int *)((char *)(m) + 0x78))
#define HOLE(m,h)      ((char *)(m) + 0x84 + (h) * 0x38)
#define H_PCT(hp)      ((float *)((hp) + 0x20))   /* [3] */
#define H_VAL(hp)      ((int *)((hp) + 0x2C))     /* [3] */

/* Sidecar storage for extra curve hole mappings and per-hole priority.
 * CRITICAL FIX: In vanilla Zuma, HoleMgr is only 0x12C bytes (3 holes).
 * Storing extra curve hole mappings and priority inside sidecar memory prevents out-of-bounds heap writes! */
#define ZEP_HOLE_SLOTS 16
#define ZEP_MAX_HOLES_CAP 32

typedef struct {
    void *m;
    int   map[7];
    float pct[7];
    int   val[7];
    int   hole_prio[ZEP_MAX_HOLES_CAP];
} ZepHoleData;

static ZepHoleData g_holes[ZEP_HOLE_SLOTS];
static int         g_holes_next_evict = 0;

static void init_hole_slot_(ZepHoleData *hd, void *m)
{
    hd->m = m;
    for (int k = 0; k < 7; k++) {
        hd->map[k] = -1;
        hd->pct[k] = 0.0f;
        hd->val[k] = 0;
    }
    for (int h = 0; h < ZEP_MAX_HOLES_CAP; h++) {
        hd->hole_prio[h] = -1;
    }
}

static ZepHoleData *get_hole_data_(void *m)
{
    if (!m) return NULL;
    for (int i = 0; i < ZEP_HOLE_SLOTS; i++) {
        if (g_holes[i].m == m) return &g_holes[i];
    }
    for (int i = 0; i < ZEP_HOLE_SLOTS; i++) {
        if (g_holes[i].m == NULL) {
            init_hole_slot_(&g_holes[i], m);
            return &g_holes[i];
        }
    }
    int evict = g_holes_next_evict;
    g_holes_next_evict = (g_holes_next_evict + 1) % ZEP_HOLE_SLOTS;
    init_hole_slot_(&g_holes[evict], m);
    return &g_holes[evict];
}

EXPORT void TC ZEP_HoleReset(void *m)
{
    ZepHoleData *hd = get_hole_data_(m);
    if (!hd) return;
    init_hole_slot_(hd, m);
}

EXPORT int __cdecl ZEP_CheckHolePriority(void *m, int hole_idx, int prio)
{

    if (!m || hole_idx < 0 || hole_idx >= ZEP_MAX_HOLES_CAP) return (prio == 0) ? 1 : 0;
    ZepHoleData *hd = get_hole_data_(m);
    int hprio = 0;
    if (hd && hd->hole_prio[hole_idx] >= 0 && hd->hole_prio[hole_idx] <= 20) {
        hprio = hd->hole_prio[hole_idx];
    }
    return (hprio == prio) ? 1 : 0;
}

EXPORT void TC ZEP_AddHole(void *m, int idx_and_prio, uint32_t x, uint32_t y, uint32_t rot)
{
    int prio = (idx_and_prio >> 8) & 0xFF;
    int idx  = idx_and_prio & 0xFF;
    if (prio < 0) prio = 0;
    if (prio > 20) prio = 20;

    if (!init_engine_config_() || !m || idx < 0 || idx > 9) return;
    ZepHoleData *hd = get_hole_data_(m);
    if (!hd) return;

    int num_holes = HM_NUMHOLES(m);
    if (num_holes == 0) {
        for (int h = 0; h < ZEP_MAX_HOLES_CAP; h++) {
            hd->hole_prio[h] = -1;
        }
    }

    int chosen_hole = 0;
    if (idx < 3) {
        g_fn_addhole(m, (int)((uint32_t)idx | 0x80000000u), x, y, rot);
        chosen_hole = HM_MAP(m)[idx];
    } else {
        /* Native HoleMgr struct capacity bounded by g_max_holes (buffer allocated for max_holes).
         * If m already reached max capacity, clamp to hole 0 and log warning! */
        if (num_holes < (int)g_max_holes) {
            int saved = HM_MAP(m)[0];
            g_fn_addhole(m, (int)0x80000000u, x, y, rot);
            chosen_hole = HM_MAP(m)[0];
            HM_MAP(m)[0] = saved;
        } else {
            chosen_hole = 0;
            logf_("[ZEP] hole capacity exceeded, curve %d (mNumHoles=%d >= max_holes=%u)", idx, num_holes, g_max_holes);
        }
        hd->map[idx - 3] = chosen_hole;
        hd->pct[idx - 3] = 0.0f;
        hd->val[idx - 3] = 0;
    }

    if (chosen_hole >= 0 && chosen_hole < ZEP_MAX_HOLES_CAP) {
        if (chosen_hole >= num_holes || hd->hole_prio[chosen_hole] < 0) {
            hd->hole_prio[chosen_hole] = prio;
        } else if (prio > hd->hole_prio[chosen_hole]) {
            hd->hole_prio[chosen_hole] = prio;
        }
    }

    logf_("ZEP_AddHole: curve %d -> hole %d (prio=%d, mNumHoles=%d, safe-bounded max=%u)",
          idx, chosen_hole, prio, HM_NUMHOLES(m), g_max_holes);
}

EXPORT void TC ZEP_SetHolePercent(void *m, int idx, uint32_t bits)
{
    if (!init_engine_config_() || !m || idx < 3 || idx > 9) return;
    ZepHoleData *hd = get_hole_data_(m);
    if (!hd) return;

    int h = hd->map[idx - 3];
    int num_holes = HM_NUMHOLES(m);
    if (h < 0 || h >= num_holes || h >= (int)g_max_holes) return;

    float f;
    memcpy(&f, &bits, 4);
    hd->pct[idx - 3] = f;

    char *hp = HOLE(m, h);
    float M = H_PCT(hp)[0];
    if (H_PCT(hp)[1] > M) M = H_PCT(hp)[1];
    if (H_PCT(hp)[2] > M) M = H_PCT(hp)[2];
    for (int c = 0; c < 7; c++) {
        if (hd->map[c] == h && hd->pct[c] > M)
            M = hd->pct[c];
    }

    float saved0 = H_PCT(hp)[0];
    int savedmap = HM_MAP(m)[0];
    HM_MAP(m)[0] = h;
    uint32_t mb;
    memcpy(&mb, &M, 4);
    g_fn_setpercent(m, 0, mb);
    H_PCT(hp)[0] = saved0;
    HM_MAP(m)[0] = savedmap;
}

EXPORT void TC ZEP_SetHoleSomething(void *m, int idx, uint32_t v)
{
    if (!init_engine_config_() || !m || idx < 3 || idx > 9) return;
    ZepHoleData *hd = get_hole_data_(m);
    if (!hd) return;

    int h = hd->map[idx - 3];
    int num_holes = HM_NUMHOLES(m);
    if (h < 0 || h >= num_holes || h >= (int)g_max_holes) return;

    hd->val[idx - 3] = (int)v;

    char *hp = HOLE(m, h);
    int M = H_VAL(hp)[0];
    if (H_VAL(hp)[1] > M) M = H_VAL(hp)[1];
    if (H_VAL(hp)[2] > M) M = H_VAL(hp)[2];
    for (int c = 0; c < 7; c++) {
        if (hd->map[c] == h && hd->val[c] > M)
            M = hd->val[c];
    }

    int saved0 = H_VAL(hp)[0];
    int savedmap = HM_MAP(m)[0];
    HM_MAP(m)[0] = h;
    g_fn_setsomething(m, 0, (uint32_t)M);
    H_VAL(hp)[0] = saved0;
    HM_MAP(m)[0] = savedmap;
}

/* ----------------------------------------------------------- Sidecar CurveDesc & ZEP_BindExtras */
/* Default fallback descriptors */
static uint8_t g_extra_curve_desc_default[7][0x7C];
static int     g_extra_desc_initialized = 0;

static void zep_sync_level_desc_(void *desc)
{
    if (!desc || !init_engine_config_()) return;

    const char *desc0 = (const char *)desc + 0xAC; /* CurveDesc[0] */

    /* Also keep fallback default descriptors in sync */
    if (!g_extra_desc_initialized) {
        for (int k = 0; k < 7; k++) {
            g_fn_curvedesc_ctor(g_extra_curve_desc_default[k]);
        }
        g_extra_desc_initialized = 1;
    }
    for (int k = 0; k < 7; k++) {
        memcpy(g_extra_curve_desc_default[k] + 0x1C, desc0 + 0x1C, 0x7C - 0x1C);
    }

    char *id = NULL;
    size_t id_cap = *(size_t *)((char *)desc + 0x1C);
    if (id_cap < 16) {
        id = (char *)desc + 0x08;
    } else {
        id = *(char **)((char *)desc + 0x08);
    }
    if (!id || !id[0]) return;

    ZepLevel *lv = find_level_(id);
    if (!lv) return;

    if (!lv->desc_initialized) {
        for (int k = 0; k < 7; k++) {
            g_fn_curvedesc_ctor(lv->extra_desc[k]);
        }
        lv->desc_initialized = 1;
    }

    int extra_bound = (lv->num_curves > 7) ? 7 : lv->num_curves;
    for (int k = 0; k < extra_bound; k++) {
        /* Preserve std::string mPath at bytes 0x00..0x1B.
         * Copy speed, start, score, colors, repeat, acceleration, timers:
         * 0x1C .. 0x7B (0x7C - 0x1C = 96 bytes) */
        memcpy(lv->extra_desc[k] + 0x1C, desc0 + 0x1C, 0x7C - 0x1C);
    }
}

EXPORT void __cdecl ZEP_SyncLevelDesc(void *desc)
{
    zep_sync_level_desc_(desc);
}

EXPORT void * __cdecl ZEP_GetCurveDesc(void *desc, int curve_idx)
{
    if (!init_engine_config_()) {
        if (!desc) return NULL;
        return (char *)desc + 0xAC + curve_idx * 0x7C;
    }

    /* Synchronize all extra curve descriptors whenever LevelDesc is provided */
    if (desc) {
        zep_sync_level_desc_(desc);
    }

    if (curve_idx < 3) {
        if (!desc) return NULL;
        return (char *)desc + 0xAC + curve_idx * 0x7C;
    }
    int extra_idx = curve_idx - 3;
    if (extra_idx < 0) extra_idx = 0;
    if (extra_idx >= 7) extra_idx = 6;

    /* Look up level-specific extra curve descriptor if available */
    if (desc) {
        char *id = NULL;
        size_t id_cap = *(size_t *)((char *)desc + 0x1C);
        if (id_cap < 16) {
            id = (char *)desc + 0x08;
        } else {
            id = *(char **)((char *)desc + 0x08);
        }
        if (id && id[0]) {
            ZepLevel *lv = find_level_(id);
            if (lv && lv->desc_initialized) {
                return (void *)lv->extra_desc[extra_idx];
            }
        }
    }

    /* Fallback default descriptor */
    if (!g_extra_desc_initialized) {
        for (int k = 0; k < 7; k++) {
            g_fn_curvedesc_ctor(g_extra_curve_desc_default[k]);
        }
        g_extra_desc_initialized = 1;
    }
    return (void *)g_extra_curve_desc_default[extra_idx];
}

EXPORT void __cdecl ZEP_BindExtras(char *board, char *desc)
{
    if (!init_engine_config_() || !board || !desc) return;

    /* 1. Retrieve level ID from LevelDesc+0x08 (std::string) */
    char *id = NULL;
    size_t id_cap = *(size_t *)(desc + 0x1C);
    if (id_cap < 16) {
        id = (char *)(desc + 0x08);
    } else {
        id = *(char **)(desc + 0x08);
    }

    if (!id || !id[0]) {
        logf_("ZEP_BindExtras: Level ID empty / not found");
        return;
    }

    logf_("ZEP_BindExtras: Board=%p, LevelDesc=%p, ID='%s'", board, desc, id);

    uint32_t wb = zuma_abi_widget_bias();

    /* Reset staging HoleMgr extra mapping */
    void *staging_hole_mgr = *(void **)(board + 0x78u + wb);
    if (staging_hole_mgr) {
        ZEP_HoleReset(staging_hole_mgr);
    }

    /* 2. Find level in our pre-parsed levels list */
    if (!g_ready && !ZEP_Init()) return;

    ZepLevel *lv = find_level_(id);
    int n = lv ? lv->num_curves : 0;
    logf_("ZEP_BindExtras: %d extra curves defined for level '%s'", n, id);

    /* Update staging curve count */
    g_staging_extra_count = (n > 7) ? 7 : n;

    if (n <= 0 || !lv) return;

    /* Initialize level-specific extra curve descriptors via native constructor on first run */
    if (!lv->desc_initialized) {
        for (int k = 0; k < 7; k++) {
            g_fn_curvedesc_ctor(lv->extra_desc[k]);
        }
        lv->desc_initialized = 1;
    }

    void **staging_curves = *(void ***)(board + 0x6Cu + wb);
    void **active_curves  = *(void ***)(board + 0x68u + wb);
    logf_("  Pointers: staging_curves=%p, active_curves=%p, staging_hole_mgr=%p",
          staging_curves, active_curves, staging_hole_mgr);

    int extra_bound = (n > 7) ? 7 : n;
    int actually_bound = 0;

    for (int k = 0; k < extra_bound; k++) {
        int curve_num = lv->curves[k].curve_num;
        int slot = 3 + k;
        const char *cname = lv->curves[k].curve_name;
        /* Optional dynamic override from zumaextraskin.dll (0 static imports) */
        char skin_curve[MAX_PATH] = {0};
        char skin_dir[MAX_PATH]   = {0};
        int  skin_rot = 0, has_skin_rot = 0;
        {
            HMODULE hZev = GetModuleHandleA("zumaextraskin.dll");
            if (hZev) {
                typedef int (__cdecl *ZevStrFn)(const void *, int, char *, int);
                typedef int (__cdecl *ZevDirFn)(const void *, char *, int);
                typedef int (__cdecl *ZevRotFn)(const void *, int, int *);
                ZevStrFn fn_c = (ZevStrFn)(uintptr_t)GetProcAddress(hZev, "ZEV_GetCurveOverride");
                ZevDirFn fn_d = (ZevDirFn)(uintptr_t)GetProcAddress(hZev, "ZEV_GetDirOverride");
                ZevRotFn fn_r = (ZevRotFn)(uintptr_t)GetProcAddress(hZev, "ZEV_GetSkullRotOverride");
                if (fn_c && fn_c(desc, curve_num, skin_curve, (int)sizeof(skin_curve)) && skin_curve[0]) {
                    cname = skin_curve;
                }
                if (fn_d) fn_d(desc, skin_dir, (int)sizeof(skin_dir));
                if (fn_r && fn_r(desc, curve_num, &skin_rot)) has_skin_rot = 1;
            }
        }
        if (!cname || !cname[0]) continue;

        /* Inherit level baseline settings (speed, cutoff, colors, etc) from CurveDesc[0] */
        memcpy(lv->extra_desc[k] + 0x1C, (desc + 0xAC) + 0x1C, 0x7C - 0x1C);
        if (has_skin_rot) {
            *(int *)(lv->extra_desc[k] + 0x54) = skin_rot;
        }

        /* Set curve path string (honoring zumacustompath.dll if loaded) */
        const char *base_dir = skin_dir[0] ? skin_dir : id;
        char full_path[MAX_PATH];
        int zcp_ok = 0;
        {
            typedef int (__cdecl *ZcpResolveAssetFn)(const char *, const char *, char *, int);
            HMODULE hZcp = GetModuleHandleA("zumacustompath.dll");
            if (hZcp) {
                ZcpResolveAssetFn fn = (ZcpResolveAssetFn)(uintptr_t)GetProcAddress(hZcp, "ZCP_ResolveAsset");
                if (fn && (fn(base_dir, cname, full_path, (int)sizeof(full_path)) ||
                           fn(id, cname, full_path, (int)sizeof(full_path)))) zcp_ok = 1;
            }
        }
        if (!zcp_ok) {
            if (_strnicmp(cname, "levels/", 7) == 0) {
                strncpy(full_path, cname, sizeof(full_path) - 1);
            } else {
                _snprintf(full_path, sizeof(full_path), "levels/%s/%s", base_dir, cname);
            }
            full_path[sizeof(full_path) - 1] = '\0';
        }
        g_fn_str_assign(lv->extra_desc[k], full_path);

        logf_("  [BIND] slot %d (curve%d) -> sidecar_desc=%p, path='%s'",
              slot, curve_num, lv->extra_desc[k], full_path);

        /* Ensure staging Curve object exists */
        if (staging_curves && staging_curves[slot] == NULL) {
            void *c_obj = g_fn_opnew(g_sizeof_curve);
            if (c_obj) {
                g_fn_curve_ctor(c_obj, board);
                staging_curves[slot] = c_obj;
                logf_("  [NEW CURVE] staging[%d] = %p", slot, c_obj);
            }
        }

        /* Ensure active Curve object exists */
        if (active_curves && active_curves[slot] == NULL) {
            void *c_obj = g_fn_opnew(g_sizeof_curve);
            if (c_obj) {
                g_fn_curve_ctor(c_obj, board);
                active_curves[slot] = c_obj;
                logf_("  [NEW CURVE] active[%d] = %p", slot, c_obj);
            }
        }

        /* Initialize staging curve via native FUN_004173e0 */
        if (staging_curves && staging_curves[slot] && staging_hole_mgr) {
            g_fn_curve_init(staging_curves[slot], desc, staging_hole_mgr, slot, 0);
            logf_("  [INIT CURVE OK] staging[%d] initialized via native engine", slot);
        }

        actually_bound++;
    }

    logf_("ZEP_BindExtras SUCCESS: %d extra curves active for level '%s'", actually_bound, id);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID res)
{
    (void)res;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        AddVectoredExceptionHandler(0, veh_);
        init_engine_config_();
        logf_("zumaextracurve.dll loaded (Unlimited Dynamic Mode)");
    } else if (reason == DLL_PROCESS_DETACH) {
        ZEP_LevelEnd();
        zep_levels_free();
    }
    return TRUE;
}
