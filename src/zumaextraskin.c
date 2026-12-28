/* zumaextraskin.c - Parameterized Level Variants, Per-Profile Unlock & Gauntlet Skin Switcher
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite (Full & Lite Edition compatible)
 *
 * Architecture:
 *   - 100% AOB dynamic resolution (zero hardcoded virtual addresses or global VAs)
 *   - ZERO static imports from any sibling sidecar DLL (zumaextraskin.dll can be removed
 *     or disabled cleanly, and all other sidecars operate without hard dependencies)
 *   - Parameterized <Levels>:
 *       * <StageProgression stage1=".." var1=".." ... stage13=".." var13=".." />
 *       * <Graphics id="..." vars="..."> + optional <Variant id="..." dispname="..." thumbnail="..." image="..." />
 *       * Conditional when="..." expressions on <Sprite>, <Cutout>, <BackgroundAlpha>, <TreasurePoint>:
 *           - Empty / missing / "default" / "none" / "all": always included across all modes
 *           - when="storm"         : included only when active var == "storm"
 *           - when="storm,night"   : multi-condition OR (comma or '|' separated)
 *           - when="!storm"        : excluded when active var == "storm" (shown in all other modes)
 *   - Thread-safe double-buffered LevelDesc binding (Adventure + Async Preload + Gauntlet)
 *   - Per-profile Adventure->Gauntlet unlock stored in userdata/variants.ini
 *     ("DevTester" unlocks all variants; default variant unlocked automatically with map)
 *   - Gauntlet PracticeScreen Concept A golden stone skin switcher positioned above
 *     mMainMenuButton using native Cell 3 blank stone sprites (hidden when unlocked <= 1)
 *   - Random-within-Random & Sequence-within-Random on Gauntlet runs
 */
#define ZEV_BUILD
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include "zumaextraskin.h"
#include "zuma_hook_util.h"
#include "zuma_conf_path.h"

#define ZEV_MAX_MAPS          96
#define ZEV_MAX_VARIANTS      64
#define ZEV_MAX_ELEMS_PER_LIST 128
#define ZEV_MAX_VAR_RULES     256
#define ZEV_MAX_CURVES        10
#define ZEV_MAX_STAGES        16
#define ZEV_MAX_STAGE_SLOTS   16
#define ZEV_MAX_ALIASES       128
#define ZEV_MAX_DESC_BINDINGS 16
#define ZEV_WHEN_LEN          64
#define ZEV_ID_LEN            64
#define ZEV_PATH_LEN          128

/* ------------------------------ Structs ------------------------------ */

enum {
    ZEV_RULE_FROG       = 1,
    ZEV_RULE_DISPNAME   = 2,
    ZEV_RULE_IMAGE      = 3,
    ZEV_RULE_DIR        = 4,
    ZEV_RULE_CURVE      = 5,
    ZEV_RULE_SKULLROT   = 6,
    ZEV_RULE_CURVESTYLE = 7,
    ZEV_RULE_GENERIC    = 8
};

enum {
    ZEV_F_X           = 1u << 0,
    ZEV_F_Y           = 1u << 1,
    ZEV_F_DISPNAME    = 1u << 2,
    ZEV_F_IMAGE       = 1u << 3,
    ZEV_F_DIR         = 1u << 4,
    ZEV_F_CURVE       = 1u << 5,
    ZEV_F_SKULLROT    = 1u << 6,
    ZEV_F_DRAWCURVE   = 1u << 7,
    ZEV_F_DRAWTUNNELS = 1u << 8,
    ZEV_F_DESTROYALL  = 1u << 9,
    ZEV_F_CURVECOLOR  = 1u << 10,
    ZEV_F_BGCOLOR     = 1u << 11,
    ZEV_F_FIRESPEED   = 1u << 12,
    ZEV_F_RELOADDELAY = 1u << 13,
    ZEV_F_DIFFICULTY  = 1u << 14,
    ZEV_F_HUEROT      = 1u << 15,
    ZEV_F_TREASUREFRQ = 1u << 16,
    ZEV_F_PARTIME     = 1u << 17,
    ZEV_F_SPACE       = 1u << 18
};

typedef struct {
    uint8_t  kind;
    uint8_t  index;             /* 0 = all (for skullrot/curvestyle), 1..10 = curve index */
    uint32_t flags;
    char     when_expr[ZEV_WHEN_LEN];
    char     name[24];          /* for <Var name="..." /> */
    char     str_val[ZEV_PATH_LEN];
    int32_t  x, y;
    int32_t  skullrot;
    uint8_t  drawcurve, drawtunnels, destroyall, space;
    uint32_t curvecolor, bgcolor;
    float    firespeed;
    int32_t  reloaddelay, difficulty, huerot, treasurefreq, partime;
} ZevVarRule;

typedef struct {
    char     dispname[ZEV_ID_LEN];
    char     image[ZEV_PATH_LEN];
    char     dir[ZEV_PATH_LEN];
    char     curves[ZEV_MAX_CURVES][ZEV_PATH_LEN];
    int32_t  gx, gy;
    uint32_t bgcolor;
    float    firespeed;
    int32_t  reloaddelay, difficulty, huerot, treasurefreq, partime;
    uint8_t  space;
    int32_t  skullrot[ZEV_MAX_CURVES];
    uint8_t  has_skullrot[ZEV_MAX_CURVES];
    uint32_t curvecolor[3];
    uint8_t  has_curvecolor[3];
    uint8_t  drawcurve[3], has_drawcurve[3];
    uint8_t  drawtunnels[3], has_drawtunnels[3];
    uint8_t  destroyall[3], has_destroyall[3];
    uint32_t flags;
} ZevResolvedOverrides;

typedef struct {
    char id[ZEV_ID_LEN];        /* "" for default/none, lowercase */
    char dispname[ZEV_ID_LEN];  /* e.g. "Storm", or "Default" (Gauntlet skin button label) */
    char thumbnail[ZEV_PATH_LEN];
    char image[ZEV_PATH_LEN];   /* optional background image override */
    uint8_t in_stage_progression; /* 1 if assigned in an active <StageProgression> */
    ZevResolvedOverrides *ov;   /* lazy-allocated <Variant ... /> shorthand overrides */
} ZevVariantDef;

typedef struct {
    char when_expr[ZEV_WHEN_LEN];
} ZevCondSlot;

typedef struct {
    char id[ZEV_ID_LEN];
    ZevVariantDef variants[ZEV_MAX_VARIANTS]; /* [0] is "" ("Default") unless explicit variants are declared */
    int num_variants;
    int has_explicit_variants;
    uint8_t prog_has_empty_var; /* 1 if an active <StageProgression> referenced this map with empty var */
    ZevCondSlot sprites[ZEV_MAX_ELEMS_PER_LIST]; /* Sprite + Cutout */
    int num_sprites;
    ZevCondSlot bgalphas[ZEV_MAX_ELEMS_PER_LIST];
    int num_bgalphas;
    ZevCondSlot treasures[ZEV_MAX_ELEMS_PER_LIST];
    int num_treasures;
    ZevVarRule *var_rules;      /* lazy-allocated array up to ZEV_MAX_VAR_RULES */
    int num_var_rules;
    int var_rules_cap;
} ZevMapDef;

typedef struct {
    char level_id[ZEV_ID_LEN];
    char graphics_id[ZEV_ID_LEN];
} ZevLevelAlias;

typedef struct {
    const void *desc_ptr;
    char level_id[ZEV_ID_LEN];
    char active_var[ZEV_ID_LEN];
    uint32_t seq;
} ZevDescBinding;

typedef struct {
    char level_id[ZEV_ID_LEN];
    char sel_var[ZEV_ID_LEN];
} ZevSelectedSkin;

typedef struct {
    char level_id[ZEV_ID_LEN];
    char last_rand_var[ZEV_ID_LEN];
} ZevLastRandom;

/* ------------------------------ Engine Types ------------------------------ */

typedef void  (__attribute__((thiscall)) *ZevSetupLevelDescFn)(void *board, uint32_t level_num, void *pDestDesc, char *forcedName);
typedef void  (__attribute__((thiscall)) *ZevBoardResetFn)(void *board, char isNewGame, char isRestart);
typedef void  (__fastcall *ZevPracticeSyncFn)(void *ps);
typedef void  (__attribute__((thiscall)) *ZevPracticeDrawFn)(void *ps, void *g);
typedef void  (__attribute__((thiscall)) *ZevPracticeMouseMoveFn)(void *ps, int x, int y);
typedef void  (__attribute__((thiscall)) *ZevPracticeMouseDownFn)(void *ps, int x, int y, int clickCount);
typedef void  (__attribute__((thiscall)) *ZevCreateCachedThumbFn)(void *board, void *holeMgr, void *pLevelDesc);

typedef void *(__attribute__((thiscall)) *ZevListEraseFn)(void *list, void **out_it, void *first, void *last);
typedef void *(__attribute__((thiscall)) *ZevStdStrAssignFn)(void *msvc_str, const char *src, uint32_t len);
typedef void  (__cdecl *ZevCrtFreeFn)(void *ptr);

typedef void *(__stdcall *ZevGetThumbnailFn)(const void *pLevelIdStdStr);
typedef void *(__attribute__((thiscall)) *ZevGetImageFn)(void *app, const void *msvc_str);
typedef void  (__attribute__((thiscall)) *ZevDrawImgStretchFn)(void *g, void *img, const int *dstRect, const int *srcRect);
typedef void  (__attribute__((thiscall)) *ZevSetColorFn)(void *g, const int *rgba4);
typedef void  (__attribute__((thiscall)) *ZevSetFontFn)(void *g, void *font);
typedef void  (__attribute__((thiscall)) *ZevSetColorizeFn)(void *g, uint8_t on);
typedef void  (__attribute__((thiscall)) *ZevSetDrawModeFn)(void *g, int mode);
typedef void  (__attribute__((thiscall)) *ZevDrawStringFn)(void *g, const void *msvc_str, int x, int y);
typedef void  (__attribute__((thiscall)) *ZevSetCursorFn)(void *app, int cursor_id);

typedef int   (__cdecl *ZdcIsModuleEnabledFn)(const char *dll_name);

/* ------------------------------ Globals ------------------------------ */

static HINSTANCE g_hInst = NULL;
static CRITICAL_SECTION g_cs;
static volatile LONG g_cs_init = 0;

static ZevMapDef *g_maps = NULL;
static int g_num_maps = 0;
static ZevLevelAlias g_aliases[ZEV_MAX_ALIASES];
static int g_num_aliases = 0;

static char g_stage_boards[ZEV_MAX_STAGES][ZEV_MAX_STAGE_SLOTS][ZEV_ID_LEN];
static char g_stage_vars[ZEV_MAX_STAGES][ZEV_MAX_STAGE_SLOTS][ZEV_ID_LEN];
static int  g_stage_counts[ZEV_MAX_STAGES];
static int  g_xml_parsed = 0;

static ZevDescBinding g_bindings[ZEV_MAX_DESC_BINDINGS];
static uint32_t g_binding_seq = 1;

static ZevSelectedSkin g_selected_skins[ZEV_MAX_MAPS];
static int g_num_selected_skins = 0;
static ZevLastRandom g_last_randoms[ZEV_MAX_MAPS];
static int g_num_last_randoms = 0;

static char g_locked_practice_board[ZEV_ID_LEN] = {0};
static char g_locked_practice_var[ZEV_ID_LEN]   = {0};
static int  g_has_locked_practice_var = 0;
static volatile LONG g_in_board_restart = 0;

/* Concept A PracticeScreen runtime UI state */
typedef struct {
    int left_x, left_y, left_w, left_h;
    int mid_x,  mid_y,  mid_w,  mid_h;
    int right_x,right_y,right_w,right_h;
    int hdr_off_y;
    int pad_x;
    int pad_mid;
} ZevUiRects;

typedef struct {
    int parsed;
    int visible;
    int has_x, has_y, has_w, has_h;
    int has_arrow_w, has_gap, has_hdr_off;
    int x, y, w, h;
    int arrow_w, gap, hdr_off;
    int space_w, space_h;
} ZevSkinLayout;

static ZevSkinLayout g_skin_layout = { 0, 1, 0,0,0,0, 0,0,0, 0,0,0,0, 0,0,-4, 0,0 };

static void *g_ps_cur = NULL;
static int   g_ps_visible = 0;
static int   g_ps_hover_btn = 0; /* 0=none, 1=left, 2=mid, 3=right */
static char  g_ps_board_id[ZEV_ID_LEN] = {0};
static char  g_ps_base_dispname[ZEV_ID_LEN] = {0};
static char  g_ps_unlocked[ZEV_MAX_VARIANTS][ZEV_ID_LEN];
static int   g_ps_unlocked_count = 0;
static int   g_ps_sel_idx = 0;
static ZevUiRects g_ps_rects = {0};

/* Resolved Zuma functions & globals */
static void **g_ppApp = NULL;
static void **g_ppImgGauntBack = NULL;
static void **g_ppImgGauntPlay = NULL;
static void **g_ppImgGauntNext = NULL;
static void **g_ppFontMain10Outline = NULL;
static void **g_pGetThumbnailCallSite = NULL;

static ZevListEraseFn    g_fnListEraseSprite   = NULL;
static ZevListEraseFn    g_fnListEraseTreasure = NULL;
static ZevStdStrAssignFn g_fnStdStrAssign      = NULL;
static ZevCrtFreeFn      g_fnCrtFree           = NULL;
static ZevGetImageFn     g_fnGetImage          = NULL;
static ZevDrawImgStretchFn g_fnDrawImgStretch  = NULL;
static ZevSetColorFn     g_fnSetColor          = NULL;
static ZevSetFontFn      g_fnSetFont           = NULL;
static ZevSetColorizeFn  g_fnSetColorize       = NULL;
static ZevSetDrawModeFn  g_fnSetDrawMode       = NULL;
static ZevDrawStringFn   g_fnDrawString        = NULL;
static ZevSetCursorFn    g_fnSetCursor         = NULL;
static ZevGetThumbnailFn g_fnFallbackGetThumb  = NULL;

/* Detour structs & originals */
static ZHU_Hook g_hkSetupLevelDesc   = {0};
static ZHU_Hook g_hkBoardReset       = {0};
static ZHU_Hook g_hkPracticeSync     = {0};
static ZHU_Hook g_hkPracticeDraw     = {0};
static ZHU_Hook g_hkPracticeMouseMove = {0};
static ZHU_Hook g_hkPracticeMouseDown = {0};
static ZHU_Hook g_hkCreateCachedThumb = {0};

static ZevSetupLevelDescFn   g_origSetupLevelDesc   = NULL;
static ZevBoardResetFn       g_origBoardReset       = NULL;
static ZevPracticeSyncFn     g_origPracticeSync     = NULL;
static ZevPracticeDrawFn     g_origPracticeDraw     = NULL;
static ZevPracticeMouseMoveFn g_origPracticeMouseMove = NULL;
static ZevPracticeMouseDownFn g_origPracticeMouseDown = NULL;
static ZevCreateCachedThumbFn g_origCreateCachedThumb = NULL;

static uint8_t *g_variant_tag_stub = NULL;
static uintptr_t g_variant_skip_target = 0;
static uintptr_t g_variant_resume_target = 0;

/* ------------------------------ Logging & Lock ------------------------------ */

static int s_log_count = 0;

static void logf_(const char *fmt, ...)
{
    if (s_log_count >= 160) return;
    char logpath[MAX_PATH];
    FILE *f = NULL;
    if (zuma_get_game_dir(logpath, MAX_PATH) &&
        strlen(logpath) + sizeof("\\zumatest.log") <= MAX_PATH) {
        strcat(logpath, "\\zumatest.log");
        if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES) f = fopen(logpath, "a");
    }
    if (!f && GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        f = fopen("zumatest.log", "a");
    }
    if (!f) return;
    s_log_count++;
    fprintf(f, "[%8lu][ExtraSkin] ", (unsigned long)GetTickCount());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

static void ensure_cs(void)
{
    if (g_cs_init == 2) return;
    if (InterlockedCompareExchange(&g_cs_init, 1, 0) == 0) {
        InitializeCriticalSection(&g_cs);
        InterlockedExchange(&g_cs_init, 2);
    } else {
        while (g_cs_init != 2) Sleep(0);
    }
}

/* ------------------------------ MSVC 7.1 Helpers ------------------------------ */

static const char *msvc_cstr(const void *pStdStr)
{
    if (!pStdStr || IsBadReadPtr(pStdStr, 28)) return "";
    uint32_t res = *(const uint32_t *)((const uint8_t *)pStdStr + 0x18);
    if (res >= 16) {
        const char *p = *(const char *const *)((const uint8_t *)pStdStr + 0x04);
        if (!p || IsBadStringPtrA(p, 512)) return "";
        return p;
    }
    return (const char *)((const uint8_t *)pStdStr + 0x04);
}

typedef struct {
    uint32_t pad;
    union {
        char buf[16];
        char *ptr;
    } u;
    uint32_t size;
    uint32_t res;
} ZevMsvcStr;

static void init_msvc_str(ZevMsvcStr *s, const char *txt)
{
    memset(s, 0, sizeof(*s));
    s->res = 15;
    if (!txt || !txt[0]) return;
    size_t len = strlen(txt);
    if (len < 16) {
        memcpy(s->u.buf, txt, len + 1);
        s->size = (uint32_t)len;
    } else if (g_fnStdStrAssign) {
        g_fnStdStrAssign(s, txt, (uint32_t)len);
    }
}

static void free_msvc_str(ZevMsvcStr *s)
{
    if (s->res >= 16 && s->u.ptr && g_fnCrtFree) {
        g_fnCrtFree(s->u.ptr);
    }
    s->res = 15;
    s->size = 0;
    s->u.buf[0] = '\0';
}

/* ------------------------------ String & Normalization ------------------------------ */

static void safe_copy(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = 0; return; }
    snprintf(dst, cap, "%s", src);
}

static void trim_copy(const char *src, char *dst, size_t cap)
{
    if (!dst || cap == 0) return;
    dst[0] = '\0';
    if (!src) return;
    while (*src && isspace((unsigned char)*src)) src++;
    size_t n = strlen(src);
    while (n > 0 && isspace((unsigned char)src[n - 1])) n--;
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void norm_var_id(const char *src, char *dst, size_t cap)
{
    trim_copy(src, dst, cap);
    for (size_t i = 0; dst[i]; i++) {
        dst[i] = (char)tolower((unsigned char)dst[i]);
    }
    if (strcmp(dst, "none") == 0 || strcmp(dst, "default") == 0) {
        dst[0] = '\0';
    }
}

static void upper_copy(const char *src, char *dst, size_t cap)
{
    if (!dst || cap == 0) return;
    size_t i = 0;
    if (src) {
        for (; src[i] && i + 1 < cap; i++) {
            dst[i] = (char)toupper((unsigned char)src[i]);
        }
    }
    dst[i] = '\0';
}

static int is_always_when_token(const char *s)
{
    char tmp[ZEV_ID_LEN];
    trim_copy(s, tmp, sizeof(tmp));
    if (!tmp[0]) return 1;
    return (_stricmp(tmp, "default") == 0 ||
            _stricmp(tmp, "none") == 0 ||
            _stricmp(tmp, "all") == 0);
}

/* ------------------------------ `when` Expression Evaluator ------------------------------ */

static int zev_match_when_impl(const char *when_expr, const char *active_var)
{
    if (!when_expr || !when_expr[0]) return 1;

    char trimmed[ZEV_WHEN_LEN];
    trim_copy(when_expr, trimmed, sizeof(trimmed));
    if (!trimmed[0]) return 1;

    char act[ZEV_ID_LEN];
    norm_var_id(active_var, act, sizeof(act));
    int is_default = (act[0] == '\0');

    int has_pos = 0;
    int matched_pos = 0;

    char *p = trimmed;
    while (*p) {
        while (*p == ',' || *p == '|' || isspace((unsigned char)*p)) p++;
        if (!*p) break;

        char *start = p;
        while (*p && *p != ',' && *p != '|') p++;
        size_t tok_len = (size_t)(p - start);
        while (tok_len > 0 && isspace((unsigned char)start[tok_len - 1])) tok_len--;
        if (tok_len == 0) continue;

        char tok[ZEV_ID_LEN];
        if (tok_len >= sizeof(tok)) tok_len = sizeof(tok) - 1;
        memcpy(tok, start, tok_len);
        tok[tok_len] = '\0';

        int neg = 0;
        const char *val = tok;
        if (val[0] == '!') {
            neg = 1;
            val++;
            while (*val && isspace((unsigned char)*val)) val++;
        }

        if (neg) {
            if (!is_always_when_token(val)) {
                char norm_tok[ZEV_ID_LEN];
                norm_var_id(val, norm_tok, sizeof(norm_tok));
                if (!is_default && strcmp(norm_tok, act) == 0) return 0;
            }
        } else {
            has_pos = 1;
            if (is_always_when_token(val)) {
                matched_pos = 1;
            } else {
                char norm_tok[ZEV_ID_LEN];
                norm_var_id(val, norm_tok, sizeof(norm_tok));
                if (!is_default && strcmp(norm_tok, act) == 0) matched_pos = 1;
            }
        }
    }

    if (has_pos) return matched_pos;
    return 1;
}

ZEV_API int __cdecl ZEV_MatchWhen(const char *when_expr, const char *active_var)
{
    return zev_match_when_impl(when_expr, active_var);
}

/* ------------------------------ Map & Variant Registry ------------------------------ */

static void resolve_graphics_id(const char *level_id, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!level_id || !level_id[0]) return;
    for (int i = 0; i < g_num_aliases; i++) {
        if (_stricmp(g_aliases[i].level_id, level_id) == 0) {
            safe_copy(out, cap, g_aliases[i].graphics_id);
            out[cap - 1] = '\0';
            return;
        }
    }
    safe_copy(out, cap, level_id);
    out[cap - 1] = '\0';
}

static ZevMapDef *find_or_create_map(const char *id)
{
    if (!id || !id[0]) return NULL;
    if (!g_maps) {
        g_maps = (ZevMapDef *)calloc(ZEV_MAX_MAPS, sizeof(ZevMapDef));
        if (!g_maps) return NULL;
    }
    for (int i = 0; i < g_num_maps; i++) {
        if (_stricmp(g_maps[i].id, id) == 0) return &g_maps[i];
    }
    if (g_num_maps >= ZEV_MAX_MAPS) return NULL;
    ZevMapDef *m = &g_maps[g_num_maps++];
    memset(m, 0, sizeof(*m));
    safe_copy(m->id, sizeof(m->id), id);
    /* Index 0 is always the base/default variant "" */
    strcpy(m->variants[0].id, "");
    strcpy(m->variants[0].dispname, "Default");
    m->num_variants = 1;
    return m;
}

static ZevMapDef *find_map_for_level(const char *level_or_gfx_id)
{
    if (!g_maps) return NULL;
    char gfx_id[ZEV_ID_LEN];
    resolve_graphics_id(level_or_gfx_id, gfx_id, sizeof(gfx_id));
    for (int i = 0; i < g_num_maps; i++) {
        if (_stricmp(g_maps[i].id, gfx_id) == 0) return &g_maps[i];
    }
    return NULL;
}

static ZevVariantDef *find_or_add_variant(ZevMapDef *m, const char *raw_id)
{
    if (!m) return NULL;
    char vid[ZEV_ID_LEN];
    norm_var_id(raw_id, vid, sizeof(vid));
    if (vid[0] && !m->has_explicit_variants) {
        /* First declared variant replaces the implicit "Default" slot [0] */
        ZevVariantDef *v = &m->variants[0];
        memset(v, 0, sizeof(*v));
        safe_copy(v->id, sizeof(v->id), vid);
        safe_copy(v->dispname, sizeof(v->dispname), vid);
        if (v->dispname[0]) v->dispname[0] = (char)toupper((unsigned char)v->dispname[0]);
        m->has_explicit_variants = 1;
        m->num_variants = 1;
        return v;
    }
    for (int i = 0; i < m->num_variants; i++) {
        if (strcmp(m->variants[i].id, vid) == 0) return &m->variants[i];
    }
    if (!vid[0]) return &m->variants[0];
    if (m->num_variants >= ZEV_MAX_VARIANTS) return NULL;
    ZevVariantDef *v = &m->variants[m->num_variants++];
    memset(v, 0, sizeof(*v));
    safe_copy(v->id, sizeof(v->id), vid);
    /* Pretty fallback display name (Title Case of vid) */
    safe_copy(v->dispname, sizeof(v->dispname), vid);
    if (v->dispname[0]) v->dispname[0] = (char)toupper((unsigned char)v->dispname[0]);
    return v;
}

static void register_variants_from_when(ZevMapDef *m, const char *when_expr)
{
    if (!m || !when_expr || !when_expr[0]) return;
    char buf[ZEV_WHEN_LEN];
    safe_copy(buf, sizeof(buf), when_expr);
    buf[sizeof(buf) - 1] = '\0';
    char *p = buf;
    while (*p) {
        while (*p == ',' || *p == '|' || isspace((unsigned char)*p)) p++;
        if (!*p) break;
        char *start = p;
        while (*p && *p != ',' && *p != '|') p++;
        size_t len = (size_t)(p - start);
        while (len > 0 && isspace((unsigned char)start[len - 1])) len--;
        if (len == 0 || start[0] == '!') continue;
        char tok[ZEV_ID_LEN];
        if (len >= sizeof(tok)) len = sizeof(tok) - 1;
        memcpy(tok, start, len);
        tok[len] = '\0';
        if (is_always_when_token(tok)) continue;
        char norm[ZEV_ID_LEN];
        norm_var_id(tok, norm, sizeof(norm));
        if (norm[0]) find_or_add_variant(m, norm);
    }
}

/* Parse compact attribute syntax: vars="storm:Storm:turnaround_storm:bg_override;night:Night" */
static void parse_vars_attr(ZevMapDef *m, const char *vars_attr)
{
    if (!m || !vars_attr || !vars_attr[0]) return;
    char buf[512];
    safe_copy(buf, sizeof(buf), vars_attr);
    buf[sizeof(buf) - 1] = '\0';

    char *p = buf;
    while (*p) {
        while (*p == ';' || *p == ',' || isspace((unsigned char)*p)) p++;
        if (!*p) break;
        char *entry = p;
        while (*p && *p != ';' && *p != ',') p++;
        if (*p) *p++ = '\0';

        char *fields[4] = { entry, NULL, NULL, NULL };
        int nf = 1;
        for (char *q = entry; *q && nf < 4; q++) {
            if (*q == ':') {
                *q = '\0';
                fields[nf++] = q + 1;
            }
        }
        ZevVariantDef *v = find_or_add_variant(m, fields[0]);
        if (v) {
            if (fields[1] && fields[1][0]) {
                trim_copy(fields[1], v->dispname, sizeof(v->dispname));
            }
            if (fields[2] && fields[2][0]) {
                trim_copy(fields[2], v->thumbnail, sizeof(v->thumbnail));
            }
            if (fields[3] && fields[3][0]) {
                trim_copy(fields[3], v->image, sizeof(v->image));
            }
        }
    }
}

/* ------------------------------ Standalone XML Parser ------------------------------ */

static int extract_xml_attr(const char *tag_start, const char *tag_end, const char *attr_name, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!tag_start || !tag_end || tag_end <= tag_start || !attr_name) return 0;

    size_t alen = strlen(attr_name);
    const char *p = tag_start;
    while (p < tag_end) {
        /* Skip tag name or non-whitespace inside attrs carefully */
        while (p < tag_end && isspace((unsigned char)*p)) p++;
        if (p >= tag_end) break;

        /* Scan attr key */
        const char *kstart = p;
        while (p < tag_end && !isspace((unsigned char)*p) && *p != '=' && *p != '>' && *p != '/') p++;
        size_t klen = (size_t)(p - kstart);

        while (p < tag_end && isspace((unsigned char)*p)) p++;
        if (p < tag_end && *p == '=') {
            p++;
            while (p < tag_end && isspace((unsigned char)*p)) p++;
            if (p < tag_end && (*p == '"' || *p == '\'')) {
                char q = *p++;
                const char *vstart = p;
                while (p < tag_end && *p != q) p++;
                size_t vlen = (size_t)(p - vstart);
                if (p < tag_end && *p == q) p++;

                if (klen == alen && _strnicmp(kstart, attr_name, alen) == 0) {
                    if (vlen >= cap) vlen = cap - 1;
                    memcpy(out, vstart, vlen);
                    out[vlen] = '\0';
                    return 1;
                }
            } else {
                while (p < tag_end && !isspace((unsigned char)*p)) p++;
            }
        } else {
            if (p == kstart) p++;
        }
    }
    return 0;
}

static void split_csv_slots(const char *csv, char out_slots[][ZEV_ID_LEN], int max_slots, int *out_count, int norm_as_var)
{
    int cnt = 0;
    const char *p = csv ? csv : "";
    while (cnt < max_slots) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        char tmp[ZEV_ID_LEN];
        if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
        memcpy(tmp, p, len);
        tmp[len] = '\0';
        if (norm_as_var) norm_var_id(tmp, out_slots[cnt], ZEV_ID_LEN);
        else trim_copy(tmp, out_slots[cnt], ZEV_ID_LEN);
        cnt++;
        if (!comma) break;
        p = comma + 1;
    }
    if (out_count) *out_count = cnt;
}

static int parse_bool_val(const char *s, uint8_t *out)
{
    if (!s || !s[0] || !out) return 0;
    if (_stricmp(s, "true") == 0 || strcmp(s, "1") == 0 || _stricmp(s, "yes") == 0) {
        *out = 1; return 1;
    }
    if (_stricmp(s, "false") == 0 || strcmp(s, "0") == 0 || _stricmp(s, "no") == 0) {
        *out = 0; return 1;
    }
    return 0;
}

static int parse_hex_u32(const char *s, uint32_t *out)
{
    if (!s || !s[0] || !out) return 0;
    const char *p = s;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p[0] == '#') p++;
    else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
    unsigned int v = 0;
    if (sscanf(p, "%x", &v) == 1) {
        *out = (uint32_t)v;
        return 1;
    }
    return 0;
}

static int parse_curve_idx_attr(const char *s, int def_val)
{
    if (!s || !s[0]) return def_val;
    if (_stricmp(s, "all") == 0 || strcmp(s, "*") == 0) return 0;
    int v = atoi(s);
    if (v >= 1 && v <= ZEV_MAX_CURVES) return v;
    return def_val;
}

static void parse_frog_pair(const char *s, int32_t *ox, int32_t *oy, uint32_t *flags)
{
    if (!s || !s[0] || !flags) return;
    int a = 0, b = 0;
    if (sscanf(s, " %d , %d", &a, &b) == 2 || sscanf(s, " %d %d", &a, &b) == 2) {
        if (ox) *ox = a;
        if (oy) *oy = b;
        *flags |= (ZEV_F_X | ZEV_F_Y);
    }
}

static void apply_generic_var_to_resolved(ZevResolvedOverrides *ov, const char *name, const char *val, int idx_hint)
{
    if (!ov || !name || !name[0] || !val) return;
    if (_stricmp(name, "dispname") == 0 || _stricmp(name, "leveldispname") == 0) {
        trim_copy(val, ov->dispname, sizeof(ov->dispname));
        ov->flags |= ZEV_F_DISPNAME;
    } else if (_stricmp(name, "image") == 0) {
        trim_copy(val, ov->image, sizeof(ov->image));
        ov->flags |= ZEV_F_IMAGE;
    } else if (_stricmp(name, "dir") == 0) {
        trim_copy(val, ov->dir, sizeof(ov->dir));
        ov->flags |= ZEV_F_DIR;
    } else if (_stricmp(name, "frog") == 0) {
        parse_frog_pair(val, &ov->gx, &ov->gy, &ov->flags);
    } else if (_stricmp(name, "gx") == 0) {
        ov->gx = (int32_t)atoi(val);
        ov->flags |= ZEV_F_X;
    } else if (_stricmp(name, "gy") == 0) {
        ov->gy = (int32_t)atoi(val);
        ov->flags |= ZEV_F_Y;
    } else if (_stricmp(name, "bgcolor") == 0) {
        if (parse_hex_u32(val, &ov->bgcolor)) ov->flags |= ZEV_F_BGCOLOR;
    } else if (_stricmp(name, "firespeed") == 0) {
        ov->firespeed = (float)atof(val);
        ov->flags |= ZEV_F_FIRESPEED;
    } else if (_stricmp(name, "reloaddelay") == 0) {
        ov->reloaddelay = (int32_t)atoi(val);
        ov->flags |= ZEV_F_RELOADDELAY;
    } else if (_stricmp(name, "difficulty") == 0) {
        ov->difficulty = (int32_t)atoi(val);
        ov->flags |= ZEV_F_DIFFICULTY;
    } else if (_stricmp(name, "huerot") == 0) {
        ov->huerot = (int32_t)atoi(val);
        ov->flags |= ZEV_F_HUEROT;
    } else if (_stricmp(name, "treasurefreq") == 0) {
        ov->treasurefreq = (int32_t)atoi(val);
        ov->flags |= ZEV_F_TREASUREFRQ;
    } else if (_stricmp(name, "partime") == 0) {
        ov->partime = (int32_t)atoi(val);
        ov->flags |= ZEV_F_PARTIME;
    } else if (_stricmp(name, "space") == 0) {
        if (parse_bool_val(val, &ov->space)) ov->flags |= ZEV_F_SPACE;
    } else if (_strnicmp(name, "skullrot", 8) == 0) {
        int32_t rot = (int32_t)atoi(val);
        int ci = (name[8] == '\0') ? idx_hint : atoi(name + 8);
        if (ci >= 1 && ci <= ZEV_MAX_CURVES) {
            ov->skullrot[ci - 1] = rot;
            ov->has_skullrot[ci - 1] = 1;
            ov->flags |= ZEV_F_SKULLROT;
        } else if (name[8] == '\0') {
            for (int i = 0; i < ZEV_MAX_CURVES; i++) {
                ov->skullrot[i] = rot;
                ov->has_skullrot[i] = 1;
            }
            ov->flags |= ZEV_F_SKULLROT;
        }
    } else if (_stricmp(name, "curvecolor") == 0) {
        uint32_t c = 0;
        if (parse_hex_u32(val, &c)) {
            if (idx_hint >= 1 && idx_hint <= 3) {
                ov->curvecolor[idx_hint - 1] = c;
                ov->has_curvecolor[idx_hint - 1] = 1;
            } else {
                for (int i = 0; i < 3; i++) {
                    ov->curvecolor[i] = c;
                    ov->has_curvecolor[i] = 1;
                }
            }
            ov->flags |= ZEV_F_CURVECOLOR;
        }
    } else if (_stricmp(name, "drawcurve") == 0) {
        uint8_t b = 0;
        if (parse_bool_val(val, &b)) {
            if (idx_hint >= 1 && idx_hint <= 3) {
                ov->drawcurve[idx_hint - 1] = b; ov->has_drawcurve[idx_hint - 1] = 1;
            } else {
                for (int i = 0; i < 3; i++) { ov->drawcurve[i] = b; ov->has_drawcurve[i] = 1; }
            }
            ov->flags |= ZEV_F_DRAWCURVE;
        }
    } else if (_stricmp(name, "drawtunnels") == 0) {
        uint8_t b = 0;
        if (parse_bool_val(val, &b)) {
            if (idx_hint >= 1 && idx_hint <= 3) {
                ov->drawtunnels[idx_hint - 1] = b; ov->has_drawtunnels[idx_hint - 1] = 1;
            } else {
                for (int i = 0; i < 3; i++) { ov->drawtunnels[i] = b; ov->has_drawtunnels[i] = 1; }
            }
            ov->flags |= ZEV_F_DRAWTUNNELS;
        }
    } else if (_stricmp(name, "destroyall") == 0) {
        uint8_t b = 0;
        if (parse_bool_val(val, &b)) {
            if (idx_hint >= 1 && idx_hint <= 3) {
                ov->destroyall[idx_hint - 1] = b; ov->has_destroyall[idx_hint - 1] = 1;
            } else {
                for (int i = 0; i < 3; i++) { ov->destroyall[i] = b; ov->has_destroyall[i] = 1; }
            }
            ov->flags |= ZEV_F_DESTROYALL;
        }
    } else if (_strnicmp(name, "curve", 5) == 0) {
        int ci = 0;
        if (name[5] == '\0') ci = (idx_hint >= 1 && idx_hint <= ZEV_MAX_CURVES) ? idx_hint : 1;
        else ci = atoi(name + 5);
        if (ci >= 1 && ci <= ZEV_MAX_CURVES) {
            trim_copy(val, ov->curves[ci - 1], sizeof(ov->curves[0]));
            ov->flags |= ZEV_F_CURVE;
        }
    }
}

static void apply_rule_to_resolved(ZevResolvedOverrides *ov, const ZevVarRule *r)
{
    if (!ov || !r) return;
    switch (r->kind) {
        case ZEV_RULE_FROG:
            if (r->flags & ZEV_F_X) { ov->gx = r->x; ov->flags |= ZEV_F_X; }
            if (r->flags & ZEV_F_Y) { ov->gy = r->y; ov->flags |= ZEV_F_Y; }
            break;
        case ZEV_RULE_DISPNAME:
            if (r->flags & ZEV_F_DISPNAME) {
                safe_copy(ov->dispname, sizeof(ov->dispname), r->str_val);
                ov->flags |= ZEV_F_DISPNAME;
            }
            break;
        case ZEV_RULE_IMAGE:
            if (r->flags & ZEV_F_IMAGE) {
                safe_copy(ov->image, sizeof(ov->image), r->str_val);
                ov->flags |= ZEV_F_IMAGE;
            }
            break;
        case ZEV_RULE_DIR:
            if (r->flags & ZEV_F_DIR) {
                safe_copy(ov->dir, sizeof(ov->dir), r->str_val);
                ov->flags |= ZEV_F_DIR;
            }
            break;
        case ZEV_RULE_CURVE: {
            int ci = (r->index >= 1 && r->index <= ZEV_MAX_CURVES) ? r->index : 1;
            if ((r->flags & ZEV_F_CURVE) && r->str_val[0]) {
                safe_copy(ov->curves[ci - 1], sizeof(ov->curves[0]), r->str_val);
                ov->flags |= ZEV_F_CURVE;
            }
            if (r->flags & ZEV_F_SKULLROT) {
                ov->skullrot[ci - 1] = r->skullrot;
                ov->has_skullrot[ci - 1] = 1;
                ov->flags |= ZEV_F_SKULLROT;
            }
            break;
        }
        case ZEV_RULE_SKULLROT:
            if (r->flags & ZEV_F_SKULLROT) {
                if (r->index >= 1 && r->index <= ZEV_MAX_CURVES) {
                    ov->skullrot[r->index - 1] = r->skullrot;
                    ov->has_skullrot[r->index - 1] = 1;
                } else {
                    for (int i = 0; i < ZEV_MAX_CURVES; i++) {
                        ov->skullrot[i] = r->skullrot;
                        ov->has_skullrot[i] = 1;
                    }
                }
                ov->flags |= ZEV_F_SKULLROT;
            }
            break;
        case ZEV_RULE_CURVESTYLE:
            if (r->flags & ZEV_F_BGCOLOR) { ov->bgcolor = r->bgcolor; ov->flags |= ZEV_F_BGCOLOR; }
            for (int i = 0; i < 3; i++) {
                if (r->index != 0 && r->index != i + 1) continue;
                if (r->flags & ZEV_F_DRAWCURVE)   { ov->drawcurve[i] = r->drawcurve;     ov->has_drawcurve[i] = 1;   ov->flags |= ZEV_F_DRAWCURVE; }
                if (r->flags & ZEV_F_DRAWTUNNELS) { ov->drawtunnels[i] = r->drawtunnels; ov->has_drawtunnels[i] = 1; ov->flags |= ZEV_F_DRAWTUNNELS; }
                if (r->flags & ZEV_F_DESTROYALL)  { ov->destroyall[i] = r->destroyall;   ov->has_destroyall[i] = 1;  ov->flags |= ZEV_F_DESTROYALL; }
                if (r->flags & ZEV_F_CURVECOLOR)  { ov->curvecolor[i] = r->curvecolor;   ov->has_curvecolor[i] = 1;  ov->flags |= ZEV_F_CURVECOLOR; }
            }
            break;
        case ZEV_RULE_GENERIC:
            apply_generic_var_to_resolved(ov, r->name, r->str_val, (int)r->index);
            break;
        default:
            break;
    }
}

static ZevResolvedOverrides *ensure_variant_ov(ZevVariantDef *v)
{
    if (!v) return NULL;
    if (!v->ov) {
        v->ov = (ZevResolvedOverrides *)calloc(1, sizeof(ZevResolvedOverrides));
    }
    return v->ov;
}

static ZevVarRule *alloc_var_rule(ZevMapDef *m)
{
    if (!m || m->num_var_rules >= ZEV_MAX_VAR_RULES) return NULL;
    if (m->num_var_rules >= m->var_rules_cap) {
        int new_cap = (m->var_rules_cap > 0) ? (m->var_rules_cap * 2) : 32;
        if (new_cap > ZEV_MAX_VAR_RULES) new_cap = ZEV_MAX_VAR_RULES;
        ZevVarRule *nr = (ZevVarRule *)realloc(m->var_rules, (size_t)new_cap * sizeof(ZevVarRule));
        if (!nr) return NULL;
        m->var_rules = nr;
        m->var_rules_cap = new_cap;
    }
    ZevVarRule *r = &m->var_rules[m->num_var_rules++];
    memset(r, 0, sizeof(*r));
    return r;
}

static void merge_variant_overrides(ZevResolvedOverrides *dst, const ZevVariantDef *v)
{
    if (!dst || !v) return;
    if (v->image[0]) {
        safe_copy(dst->image, sizeof(dst->image), v->image);
        dst->flags |= ZEV_F_IMAGE;
    }
    if (!v->ov) return;
    const ZevResolvedOverrides *s = v->ov;
    if (s->flags == 0) return;
    if (s->flags & ZEV_F_DISPNAME)    { safe_copy(dst->dispname, sizeof(dst->dispname), s->dispname); dst->flags |= ZEV_F_DISPNAME; }
    if (s->flags & ZEV_F_IMAGE)       { safe_copy(dst->image, sizeof(dst->image), s->image); dst->flags |= ZEV_F_IMAGE; }
    if (s->flags & ZEV_F_DIR)         { safe_copy(dst->dir, sizeof(dst->dir), s->dir); dst->flags |= ZEV_F_DIR; }
    if (s->flags & ZEV_F_X)           { dst->gx = s->gx; dst->flags |= ZEV_F_X; }
    if (s->flags & ZEV_F_Y)           { dst->gy = s->gy; dst->flags |= ZEV_F_Y; }
    if (s->flags & ZEV_F_BGCOLOR)     { dst->bgcolor = s->bgcolor; dst->flags |= ZEV_F_BGCOLOR; }
    if (s->flags & ZEV_F_FIRESPEED)   { dst->firespeed = s->firespeed; dst->flags |= ZEV_F_FIRESPEED; }
    if (s->flags & ZEV_F_RELOADDELAY) { dst->reloaddelay = s->reloaddelay; dst->flags |= ZEV_F_RELOADDELAY; }
    if (s->flags & ZEV_F_DIFFICULTY)  { dst->difficulty = s->difficulty; dst->flags |= ZEV_F_DIFFICULTY; }
    if (s->flags & ZEV_F_HUEROT)      { dst->huerot = s->huerot; dst->flags |= ZEV_F_HUEROT; }
    if (s->flags & ZEV_F_TREASUREFRQ) { dst->treasurefreq = s->treasurefreq; dst->flags |= ZEV_F_TREASUREFRQ; }
    if (s->flags & ZEV_F_PARTIME)     { dst->partime = s->partime; dst->flags |= ZEV_F_PARTIME; }
    if (s->flags & ZEV_F_SPACE)       { dst->space = s->space; dst->flags |= ZEV_F_SPACE; }
    if (s->flags & ZEV_F_CURVE) {
        for (int i = 0; i < ZEV_MAX_CURVES; i++) {
            if (s->curves[i][0]) {
                safe_copy(dst->curves[i], sizeof(dst->curves[0]), s->curves[i]);
                dst->flags |= ZEV_F_CURVE;
            }
        }
    }
    if (s->flags & ZEV_F_SKULLROT) {
        for (int i = 0; i < ZEV_MAX_CURVES; i++) {
            if (s->has_skullrot[i]) { dst->skullrot[i] = s->skullrot[i]; dst->has_skullrot[i] = 1; dst->flags |= ZEV_F_SKULLROT; }
        }
    }
    for (int i = 0; i < 3; i++) {
        if (s->has_curvecolor[i])  { dst->curvecolor[i] = s->curvecolor[i];   dst->has_curvecolor[i] = 1;  dst->flags |= ZEV_F_CURVECOLOR; }
        if (s->has_drawcurve[i])   { dst->drawcurve[i] = s->drawcurve[i];     dst->has_drawcurve[i] = 1;   dst->flags |= ZEV_F_DRAWCURVE; }
        if (s->has_drawtunnels[i]) { dst->drawtunnels[i] = s->drawtunnels[i]; dst->has_drawtunnels[i] = 1; dst->flags |= ZEV_F_DRAWTUNNELS; }
        if (s->has_destroyall[i])  { dst->destroyall[i] = s->destroyall[i];   dst->has_destroyall[i] = 1;  dst->flags |= ZEV_F_DESTROYALL; }
    }
}

static void resolve_map_overrides_locked(const ZevMapDef *m, const char *active_var, ZevResolvedOverrides *out)
{
    memset(out, 0, sizeof(*out));
    if (!m) return;
    /* Optionality rule: single-variant maps with no var_rules keep base <Graphics> untouched */
    if (m->num_variants <= 1 && m->num_var_rules == 0) {
        if (m->num_variants == 1 && (!m->variants[0].ov || m->variants[0].ov->flags == 0) && !m->variants[0].image[0]) {
            return;
        }
    }
    /* Layer 1: Conditional child tags (later rule wins) */
    for (int i = 0; i < m->num_var_rules; i++) {
        const ZevVarRule *r = &m->var_rules[i];
        if (!r->when_expr[0] || zev_match_when_impl(r->when_expr, active_var)) {
            apply_rule_to_resolved(out, r);
        }
    }
    /* Layer 2: Explicit <Variant id="..." ... /> shorthand overrides */
    for (int i = 0; i < m->num_variants; i++) {
        if (strcmp(m->variants[i].id, active_var ? active_var : "") == 0) {
            merge_variant_overrides(out, &m->variants[i]);
            break;
        }
    }
}

static void ensure_xml_parsed_locked(void)
{
    if (g_xml_parsed) return;
    g_xml_parsed = 1;
    g_num_maps = 0;
    g_num_aliases = 0;
    memset(g_stage_boards, 0, sizeof(g_stage_boards));
    memset(g_stage_vars,   0, sizeof(g_stage_vars));
    memset(g_stage_counts, 0, sizeof(g_stage_counts));

    char xml_path[MAX_PATH] = {0};
    char exe_dir[MAX_PATH] = {0};
    FILE *f = NULL;
    if (zuma_get_game_dir(exe_dir, MAX_PATH) && exe_dir[0]) {
        snprintf(xml_path, sizeof(xml_path), "%s\\levels\\levels.xml", exe_dir);
        f = fopen(xml_path, "rb");
    }
    if (!f) f = fopen("levels/levels.xml", "rb");
    if (!f) {
        logf_("XML: failed to open levels/levels.xml");
        return;
    }

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 8 * 1024 * 1024) {
        fclose(f);
        return;
    }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return;
    }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);

    ZevMapDef *cur_map = NULL;
    int prog_seen = 0;
    const char *p = buf;
    while (*p) {
        const char *lt = strchr(p, '<');
        if (!lt) break;
        if (strncmp(lt, "<!--", 4) == 0) {
            const char *ce = strstr(lt + 4, "-->");
            p = ce ? (ce + 3) : (lt + 4);
            continue;
        }
        const char *tag_start = lt + 1;
        while (*tag_start && isspace((unsigned char)*tag_start)) tag_start++;
        const char *gt = strchr(tag_start, '>');
        if (!gt) break;
        p = gt + 1;

        if (*tag_start == '?' || *tag_start == '!') continue;

        /* Tag name boundaries */
        const char *tname_end = tag_start;
        while (tname_end < gt && !isspace((unsigned char)*tname_end) && *tname_end != '/') tname_end++;
        size_t tlen = (size_t)(tname_end - tag_start);

        if (tlen == 9 && _strnicmp(tag_start, "/Graphics", 9) == 0) {
            cur_map = NULL;
            continue;
        }

        const char *attr_area = tname_end;
        int self_closing = (gt > tag_start && *(gt - 1) == '/');

        if (tlen == 8 && _strnicmp(tag_start, "Graphics", 8) == 0) {
            char gid[ZEV_ID_LEN] = {0};
            if (extract_xml_attr(attr_area, gt, "id", gid, sizeof(gid)) && gid[0]) {
                cur_map = find_or_create_map(gid);
                char vars_str[512] = {0};
                if (cur_map && extract_xml_attr(attr_area, gt, "vars", vars_str, sizeof(vars_str))) {
                    parse_vars_attr(cur_map, vars_str);
                }
                if (cur_map && extract_xml_attr(attr_area, gt, "variants", vars_str, sizeof(vars_str))) {
                    parse_vars_attr(cur_map, vars_str);
                }
                if (self_closing) cur_map = NULL;
            }
        } else if (cur_map && tlen == 7 && _strnicmp(tag_start, "Variant", 7) == 0) {
            char vid[ZEV_ID_LEN] = {0};
            if (extract_xml_attr(attr_area, gt, "id", vid, sizeof(vid))) {
                ZevVariantDef *v = find_or_add_variant(cur_map, vid);
                if (v) {
                    char tmp[ZEV_PATH_LEN];
                    if (extract_xml_attr(attr_area, gt, "dispname", tmp, sizeof(tmp)) && tmp[0]) {
                        trim_copy(tmp, v->dispname, sizeof(v->dispname));
                    }
                    if (extract_xml_attr(attr_area, gt, "thumbnail", tmp, sizeof(tmp)) && tmp[0]) {
                        trim_copy(tmp, v->thumbnail, sizeof(v->thumbnail));
                    }
                    if (extract_xml_attr(attr_area, gt, "image", tmp, sizeof(tmp)) && tmp[0]) {
                        trim_copy(tmp, v->image, sizeof(v->image));
                    }
                    /* Optional <Variant ... /> shorthand overrides */
                    static const char *const k_shorthands[] = {
                        "leveldispname", "dir", "frog", "gx", "gy",
                        "curve", "curve2", "curve3", "curve4", "curve5",
                        "curve6", "curve7", "curve8", "curve9", "curve10",
                        "skullrot", "skullrot1", "skullrot2", "skullrot3", "skullrot4", "skullrot5",
                        "skullrot6", "skullrot7", "skullrot8", "skullrot9", "skullrot10",
                        "drawcurve", "drawtunnels", "destroyall",
                        "curvecolor", "bgcolor", "firespeed", "reloaddelay",
                        "difficulty", "huerot", "treasurefreq", "partime", "space"
                    };
                    for (size_t si = 0; si < sizeof(k_shorthands) / sizeof(k_shorthands[0]); si++) {
                        if (extract_xml_attr(attr_area, gt, k_shorthands[si], tmp, sizeof(tmp)) && tmp[0]) {
                            ZevResolvedOverrides *ov = ensure_variant_ov(v);
                            if (ov) apply_generic_var_to_resolved(ov, k_shorthands[si], tmp, 0);
                        }
                    }
                }
            }
        } else if (cur_map && tlen == 4 && _strnicmp(tag_start, "Frog", 4) == 0) {
            ZevVarRule *r = alloc_var_rule(cur_map);
            if (r) {
                r->kind = ZEV_RULE_FROG;
                char tmp[ZEV_PATH_LEN];
                if (extract_xml_attr(attr_area, gt, "x", tmp, sizeof(tmp)) && tmp[0]) { r->x = (int32_t)atoi(tmp); r->flags |= ZEV_F_X; }
                if (extract_xml_attr(attr_area, gt, "y", tmp, sizeof(tmp)) && tmp[0]) { r->y = (int32_t)atoi(tmp); r->flags |= ZEV_F_Y; }
                extract_xml_attr(attr_area, gt, "when", r->when_expr, sizeof(r->when_expr));
                if (r->when_expr[0]) register_variants_from_when(cur_map, r->when_expr);
            }
        } else if (cur_map && tlen == 8 && _strnicmp(tag_start, "DispName", 8) == 0) {
            ZevVarRule *r = alloc_var_rule(cur_map);
            if (r) {
                r->kind = ZEV_RULE_DISPNAME;
                char tmp[ZEV_PATH_LEN];
                if ((extract_xml_attr(attr_area, gt, "value", tmp, sizeof(tmp)) ||
                     extract_xml_attr(attr_area, gt, "dispname", tmp, sizeof(tmp)))) {
                    trim_copy(tmp, r->str_val, sizeof(r->str_val));
                    r->flags |= ZEV_F_DISPNAME;
                }
                extract_xml_attr(attr_area, gt, "when", r->when_expr, sizeof(r->when_expr));
                if (r->when_expr[0]) register_variants_from_when(cur_map, r->when_expr);
            }
        } else if (cur_map && tlen == 5 && _strnicmp(tag_start, "Image", 5) == 0) {
            ZevVarRule *r = alloc_var_rule(cur_map);
            if (r) {
                r->kind = ZEV_RULE_IMAGE;
                char tmp[ZEV_PATH_LEN];
                if ((extract_xml_attr(attr_area, gt, "value", tmp, sizeof(tmp)) ||
                     extract_xml_attr(attr_area, gt, "image", tmp, sizeof(tmp))) && tmp[0]) {
                    trim_copy(tmp, r->str_val, sizeof(r->str_val));
                    r->flags |= ZEV_F_IMAGE;
                }
                extract_xml_attr(attr_area, gt, "when", r->when_expr, sizeof(r->when_expr));
                if (r->when_expr[0]) register_variants_from_when(cur_map, r->when_expr);
            }
        } else if (cur_map && tlen == 3 && _strnicmp(tag_start, "Dir", 3) == 0) {
            ZevVarRule *r = alloc_var_rule(cur_map);
            if (r) {
                r->kind = ZEV_RULE_DIR;
                char tmp[ZEV_PATH_LEN];
                if ((extract_xml_attr(attr_area, gt, "value", tmp, sizeof(tmp)) ||
                     extract_xml_attr(attr_area, gt, "dir", tmp, sizeof(tmp))) && tmp[0]) {
                    trim_copy(tmp, r->str_val, sizeof(r->str_val));
                    r->flags |= ZEV_F_DIR;
                }
                extract_xml_attr(attr_area, gt, "when", r->when_expr, sizeof(r->when_expr));
                if (r->when_expr[0]) register_variants_from_when(cur_map, r->when_expr);
            }
        } else if (cur_map && tlen == 5 && _strnicmp(tag_start, "Curve", 5) == 0) {
            ZevVarRule *r = alloc_var_rule(cur_map);
            if (r) {
                r->kind = ZEV_RULE_CURVE;
                char tmp[ZEV_PATH_LEN];
                extract_xml_attr(attr_area, gt, "index", tmp, sizeof(tmp));
                r->index = (uint8_t)parse_curve_idx_attr(tmp, 1);
                if ((extract_xml_attr(attr_area, gt, "value", tmp, sizeof(tmp)) ||
                     extract_xml_attr(attr_area, gt, "curve", tmp, sizeof(tmp))) && tmp[0]) {
                    trim_copy(tmp, r->str_val, sizeof(r->str_val));
                    r->flags |= ZEV_F_CURVE;
                }
                if (extract_xml_attr(attr_area, gt, "skullrot", tmp, sizeof(tmp)) && tmp[0]) {
                    r->skullrot = (int32_t)atoi(tmp);
                    r->flags |= ZEV_F_SKULLROT;
                }
                extract_xml_attr(attr_area, gt, "when", r->when_expr, sizeof(r->when_expr));
                if (r->when_expr[0]) register_variants_from_when(cur_map, r->when_expr);
            }
        } else if (cur_map && tlen == 8 && _strnicmp(tag_start, "SkullRot", 8) == 0) {
            ZevVarRule *r = alloc_var_rule(cur_map);
            if (r) {
                r->kind = ZEV_RULE_SKULLROT;
                char tmp[ZEV_PATH_LEN];
                extract_xml_attr(attr_area, gt, "index", tmp, sizeof(tmp));
                r->index = (uint8_t)parse_curve_idx_attr(tmp, 1);
                if ((extract_xml_attr(attr_area, gt, "value", tmp, sizeof(tmp)) ||
                     extract_xml_attr(attr_area, gt, "rot", tmp, sizeof(tmp))) && tmp[0]) {
                    r->skullrot = (int32_t)atoi(tmp);
                    r->flags |= ZEV_F_SKULLROT;
                }
                extract_xml_attr(attr_area, gt, "when", r->when_expr, sizeof(r->when_expr));
                if (r->when_expr[0]) register_variants_from_when(cur_map, r->when_expr);
            }
        } else if (cur_map && tlen == 10 && _strnicmp(tag_start, "CurveStyle", 10) == 0) {
            ZevVarRule *r = alloc_var_rule(cur_map);
            if (r) {
                r->kind = ZEV_RULE_CURVESTYLE;
                char tmp[ZEV_PATH_LEN];
                extract_xml_attr(attr_area, gt, "index", tmp, sizeof(tmp));
                r->index = (uint8_t)parse_curve_idx_attr(tmp, 0);
                if (extract_xml_attr(attr_area, gt, "drawcurve", tmp, sizeof(tmp)) && parse_bool_val(tmp, &r->drawcurve)) {
                    r->flags |= ZEV_F_DRAWCURVE;
                }
                if (extract_xml_attr(attr_area, gt, "drawtunnels", tmp, sizeof(tmp)) && parse_bool_val(tmp, &r->drawtunnels)) {
                    r->flags |= ZEV_F_DRAWTUNNELS;
                }
                if (extract_xml_attr(attr_area, gt, "destroyall", tmp, sizeof(tmp)) && parse_bool_val(tmp, &r->destroyall)) {
                    r->flags |= ZEV_F_DESTROYALL;
                }
                if (extract_xml_attr(attr_area, gt, "curvecolor", tmp, sizeof(tmp)) && parse_hex_u32(tmp, &r->curvecolor)) {
                    r->flags |= ZEV_F_CURVECOLOR;
                }
                if (extract_xml_attr(attr_area, gt, "bgcolor", tmp, sizeof(tmp)) && parse_hex_u32(tmp, &r->bgcolor)) {
                    r->flags |= ZEV_F_BGCOLOR;
                }
                extract_xml_attr(attr_area, gt, "when", r->when_expr, sizeof(r->when_expr));
                if (r->when_expr[0]) register_variants_from_when(cur_map, r->when_expr);
            }
        } else if (cur_map && tlen == 3 && _strnicmp(tag_start, "Var", 3) == 0) {
            ZevVarRule *r = alloc_var_rule(cur_map);
            if (r) {
                r->kind = ZEV_RULE_GENERIC;
                char tmp[ZEV_PATH_LEN];
                if (extract_xml_attr(attr_area, gt, "name", tmp, sizeof(tmp))) trim_copy(tmp, r->name, sizeof(r->name));
                if (extract_xml_attr(attr_area, gt, "value", tmp, sizeof(tmp))) trim_copy(tmp, r->str_val, sizeof(r->str_val));
                if (extract_xml_attr(attr_area, gt, "index", tmp, sizeof(tmp))) r->index = (uint8_t)parse_curve_idx_attr(tmp, 0);
                extract_xml_attr(attr_area, gt, "when", r->when_expr, sizeof(r->when_expr));
                if (r->when_expr[0]) register_variants_from_when(cur_map, r->when_expr);
            }
        } else if (cur_map && ((tlen == 6 && _strnicmp(tag_start, "Sprite", 6) == 0) ||
                               (tlen == 6 && _strnicmp(tag_start, "Cutout", 6) == 0))) {
            if (cur_map->num_sprites < ZEV_MAX_ELEMS_PER_LIST) {
                char wh[ZEV_WHEN_LEN] = {0};
                extract_xml_attr(attr_area, gt, "when", wh, sizeof(wh));
                safe_copy(cur_map->sprites[cur_map->num_sprites++].when_expr, sizeof(cur_map->sprites[0].when_expr), wh);
                if (wh[0]) register_variants_from_when(cur_map, wh);
            }
        } else if (cur_map && tlen == 15 && _strnicmp(tag_start, "BackgroundAlpha", 15) == 0) {
            if (cur_map->num_bgalphas < ZEV_MAX_ELEMS_PER_LIST) {
                char wh[ZEV_WHEN_LEN] = {0};
                extract_xml_attr(attr_area, gt, "when", wh, sizeof(wh));
                safe_copy(cur_map->bgalphas[cur_map->num_bgalphas++].when_expr, sizeof(cur_map->bgalphas[0].when_expr), wh);
                if (wh[0]) register_variants_from_when(cur_map, wh);
            }
        } else if (cur_map && tlen == 13 && _strnicmp(tag_start, "TreasurePoint", 13) == 0) {
            if (cur_map->num_treasures < ZEV_MAX_ELEMS_PER_LIST) {
                char wh[ZEV_WHEN_LEN] = {0};
                extract_xml_attr(attr_area, gt, "when", wh, sizeof(wh));
                safe_copy(cur_map->treasures[cur_map->num_treasures++].when_expr, sizeof(cur_map->treasures[0].when_expr), wh);
                if (wh[0]) register_variants_from_when(cur_map, wh);
            }
        } else if (tlen == 5 && _strnicmp(tag_start, "Level", 5) == 0) {
            char lid[ZEV_ID_LEN] = {0}, gid[ZEV_ID_LEN] = {0};
            extract_xml_attr(attr_area, gt, "graphics", gid, sizeof(gid));
            if (!extract_xml_attr(attr_area, gt, "id", lid, sizeof(lid)) || !lid[0]) {
                safe_copy(lid, sizeof(lid), gid);
            }
            if (lid[0] && gid[0] && _stricmp(lid, gid) != 0 && g_num_aliases < ZEV_MAX_ALIASES) {
                safe_copy(g_aliases[g_num_aliases].level_id, sizeof(g_aliases[g_num_aliases].level_id), lid);
                safe_copy(g_aliases[g_num_aliases].graphics_id, sizeof(g_aliases[g_num_aliases].graphics_id), gid);
                g_num_aliases++;
            }
        } else if (tlen == 16 && _strnicmp(tag_start, "StageProgression", 16) == 0) {
            char prog_id[ZEV_ID_LEN] = {0};
            extract_xml_attr(attr_area, gt, "id", prog_id, sizeof(prog_id));
            int is_primary = (prog_seen == 0 && !prog_id[0]) ? 1 : 0;
            int prog_counts = (is_primary || GetModuleHandleA("zumaextraadv.dll") != NULL) ? 1 : 0;
            prog_seen++;

            for (int st = 1; st <= 13; st++) {
                char skey[16], vkey[16];
                char sbuf[1024] = {0}, vbuf[1024] = {0};
                snprintf(skey, sizeof(skey), "stage%d", st);
                snprintf(vkey, sizeof(vkey), "var%d", st);
                if (extract_xml_attr(attr_area, gt, skey, sbuf, sizeof(sbuf)) && sbuf[0]) {
                    int sidx = st - 1;
                    char tmp_boards[ZEV_MAX_STAGE_SLOTS][ZEV_ID_LEN];
                    char tmp_vars[ZEV_MAX_STAGE_SLOTS][ZEV_ID_LEN];
                    int sc = 0;
                    memset(tmp_boards, 0, sizeof(tmp_boards));
                    memset(tmp_vars, 0, sizeof(tmp_vars));
                    split_csv_slots(sbuf, tmp_boards, ZEV_MAX_STAGE_SLOTS, &sc, 0);
                    if (extract_xml_attr(attr_area, gt, vkey, vbuf, sizeof(vbuf)) && vbuf[0]) {
                        int vc = 0;
                        split_csv_slots(vbuf, tmp_vars, ZEV_MAX_STAGE_SLOTS, &vc, 1);
                    }
                    if (is_primary) {
                        memcpy(g_stage_boards[sidx], tmp_boards, sizeof(tmp_boards));
                        memcpy(g_stage_vars[sidx], tmp_vars, sizeof(tmp_vars));
                        g_stage_counts[sidx] = sc;
                    }
                    /* Ensure every variant mentioned in StageProgression is known on its map,
                     * and mark active progression variants so unused variants are flagged Custom Skin. */
                    for (int sl = 0; sl < sc; sl++) {
                        if (!tmp_boards[sl][0]) continue;
                        ZevMapDef *m = find_map_for_level(tmp_boards[sl]);
                        if (!m) {
                            char gfx[ZEV_ID_LEN];
                            resolve_graphics_id(tmp_boards[sl], gfx, sizeof(gfx));
                            m = find_or_create_map(gfx);
                        }
                        if (!m) continue;
                        if (tmp_vars[sl][0]) {
                            ZevVariantDef *v = find_or_add_variant(m, tmp_vars[sl]);
                            if (v && prog_counts) v->in_stage_progression = 1;
                        } else if (prog_counts) {
                            m->prog_has_empty_var = 1;
                            if (m->num_variants > 0) m->variants[0].in_stage_progression = 1;
                        }
                    }
                }
            }
        }
    }

    free(buf);
    for (int mi = 0; mi < g_num_maps; mi++) {
        if (g_maps[mi].prog_has_empty_var && g_maps[mi].num_variants > 0) {
            g_maps[mi].variants[0].in_stage_progression = 1;
        }
    }
    logf_("XML parsed: %d maps, %d aliases", g_num_maps, g_num_aliases);
}

/* ------------------------------ Profile & Unlock Persistence ------------------------------ */

static void get_variants_ini_path(char *out, size_t cap)
{
    if (!out || cap < 24) return;
    out[0] = '\0';
    char dir[MAX_PATH] = {0};
    if (zuma_get_game_dir(dir, MAX_PATH) && dir[0]) {
        char udir[MAX_PATH];
        snprintf(udir, sizeof(udir), "%s\\userdata", dir);
        CreateDirectoryA(udir, NULL);
        snprintf(out, cap, "%s\\userdata\\variants.ini", dir);
        return;
    }
    CreateDirectoryA("userdata", NULL);
    safe_copy(out, cap, "userdata\\variants.ini");
    out[cap - 1] = '\0';
}

static const char *get_profile_name_cstr(const void *pProf)
{
    if (!pProf || IsBadReadPtr(pProf, 28)) return "Default";
    const char *nm = msvc_cstr(pProf);
    return (nm && nm[0]) ? nm : "Default";
}

static int is_dev_tester_profile(const void *pProf)
{
    const char *nm = get_profile_name_cstr(pProf);
    return _stricmp(nm, "DevTester") == 0;
}

static int get_unlocked_variants_for_board(
    const void *pProf,
    const char *level_id,
    char out_vars[][ZEV_ID_LEN],
    int max_vars
) {
    if (!out_vars || max_vars <= 0) return 0;
    ensure_cs();
    EnterCriticalSection(&g_cs);
    ensure_xml_parsed_locked();

    ZevMapDef *m = find_map_for_level(level_id);
    if (!m || m->num_variants <= 0) {
        out_vars[0][0] = '\0';
        LeaveCriticalSection(&g_cs);
        return 1;
    }

    /* Slot [0] is the base skin (implicit "" Default when 0 declared, or variants[0] e.g. "day")
     * and is always unlocked by default. */
    safe_copy(out_vars[0], sizeof(out_vars[0]), m->variants[0].id);
    int count = 1;

    if (m->num_variants <= 1) {
        LeaveCriticalSection(&g_cs);
        return count;
    }

    if (is_dev_tester_profile(pProf)) {
        for (int i = 1; i < m->num_variants && count < max_vars; i++) {
            safe_copy(out_vars[count++], sizeof(out_vars[0]), m->variants[i].id);
        }
        LeaveCriticalSection(&g_cs);
        return count;
    }

    char ini[MAX_PATH];
    get_variants_ini_path(ini, sizeof(ini));
    const char *prof_name = get_profile_name_cstr(pProf);

    char raw[2048] = {0};
    GetPrivateProfileStringA(prof_name, m->id, "", raw, sizeof(raw), ini);
    if (!raw[0] && _stricmp(m->id, level_id) != 0) {
        GetPrivateProfileStringA(prof_name, level_id, "", raw, sizeof(raw), ini);
    }

    char toks[ZEV_MAX_VARIANTS][ZEV_ID_LEN];
    int ntok = 0;
    if (raw[0]) {
        split_csv_slots(raw, toks, ZEV_MAX_VARIANTS, &ntok, 1);
    }

    /* Preserve XML declaration order; auto-unlock Custom Skins (variants never in StageProgression) */
    for (int i = 1; i < m->num_variants && count < max_vars; i++) {
        int unlocked = !m->variants[i].in_stage_progression;
        if (!unlocked) {
            for (int t = 0; t < ntok; t++) {
                if (toks[t][0] && strcmp(m->variants[i].id, toks[t]) == 0) {
                    unlocked = 1;
                    break;
                }
            }
        }
        if (unlocked) {
            safe_copy(out_vars[count++], sizeof(out_vars[0]), m->variants[i].id);
        }
    }

    LeaveCriticalSection(&g_cs);
    return count;
}

static void record_variant_unlock(const void *pProf, const char *level_id, const char *var_id)
{
    char norm[ZEV_ID_LEN];
    norm_var_id(var_id, norm, sizeof(norm));
    if (!norm[0] || !level_id || !level_id[0] || !pProf) return;
    if (is_dev_tester_profile(pProf)) return;

    ensure_cs();
    EnterCriticalSection(&g_cs);
    ensure_xml_parsed_locked();
    char gfx_id[ZEV_ID_LEN];
    resolve_graphics_id(level_id, gfx_id, sizeof(gfx_id));
    ZevMapDef *m = find_map_for_level(level_id);
    int is_base_var = (m && m->num_variants > 0 && strcmp(m->variants[0].id, norm) == 0);
    LeaveCriticalSection(&g_cs);
    if (is_base_var) return; /* First declared variant replaces Default and is always unlocked */

    char ini[MAX_PATH];
    get_variants_ini_path(ini, sizeof(ini));
    const char *prof_name = get_profile_name_cstr(pProf);

    char raw[2048] = {0};
    GetPrivateProfileStringA(prof_name, gfx_id, "", raw, sizeof(raw), ini);

    char existing[ZEV_MAX_VARIANTS][ZEV_ID_LEN];
    int n = 0;
    if (raw[0]) split_csv_slots(raw, existing, ZEV_MAX_VARIANTS, &n, 1);

    for (int i = 0; i < n; i++) {
        if (strcmp(existing[i], norm) == 0) return; /* Already unlocked */
    }

    char updated[2048] = {0};
    if (raw[0]) snprintf(updated, sizeof(updated), "%s,%s", raw, norm);
    else snprintf(updated, sizeof(updated), "%s", norm);

    WritePrivateProfileStringA(prof_name, gfx_id, updated, ini);
    logf_("Unlocked variant '%s' for map '%s' (profile='%s')", norm, gfx_id, prof_name);
}

/* ------------------------------ Selected Skin & Active Bindings ------------------------------ */

static void get_selected_skin_for_board(const char *level_id, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!level_id || !level_id[0]) return;
    ensure_cs();
    EnterCriticalSection(&g_cs);
    char gfx[ZEV_ID_LEN];
    resolve_graphics_id(level_id, gfx, sizeof(gfx));
    for (int i = 0; i < g_num_selected_skins; i++) {
        if (_stricmp(g_selected_skins[i].level_id, gfx) == 0) {
            safe_copy(out, cap, g_selected_skins[i].sel_var);
            out[cap - 1] = '\0';
            break;
        }
    }
    LeaveCriticalSection(&g_cs);
}

static void set_selected_skin_for_board(const char *level_id, const char *var_id)
{
    if (!level_id || !level_id[0]) return;
    char norm[ZEV_ID_LEN];
    norm_var_id(var_id, norm, sizeof(norm));
    ensure_cs();
    EnterCriticalSection(&g_cs);
    char gfx[ZEV_ID_LEN];
    resolve_graphics_id(level_id, gfx, sizeof(gfx));
    for (int i = 0; i < g_num_selected_skins; i++) {
        if (_stricmp(g_selected_skins[i].level_id, gfx) == 0) {
            safe_copy(g_selected_skins[i].sel_var, sizeof(g_selected_skins[i].sel_var), norm);
            LeaveCriticalSection(&g_cs);
            return;
        }
    }
    if (g_num_selected_skins < ZEV_MAX_MAPS) {
        safe_copy(g_selected_skins[g_num_selected_skins].level_id, sizeof(g_selected_skins[g_num_selected_skins].level_id), gfx);
        safe_copy(g_selected_skins[g_num_selected_skins].sel_var, sizeof(g_selected_skins[g_num_selected_skins].sel_var), norm);
        g_num_selected_skins++;
    }
    LeaveCriticalSection(&g_cs);
}

static void bind_desc_variant(const void *pDesc, const char *level_id, const char *active_var)
{
    if (!pDesc) return;
    ensure_cs();
    EnterCriticalSection(&g_cs);
    int slot = -1;
    uint32_t oldest_seq = 0xFFFFFFFFu;
    int oldest_idx = 0;
    for (int i = 0; i < ZEV_MAX_DESC_BINDINGS; i++) {
        if (g_bindings[i].desc_ptr == pDesc) {
            slot = i;
            break;
        }
        if (g_bindings[i].desc_ptr == NULL && slot < 0) {
            slot = i;
        }
        if (g_bindings[i].seq < oldest_seq) {
            oldest_seq = g_bindings[i].seq;
            oldest_idx = i;
        }
    }
    if (slot < 0) slot = oldest_idx;
    g_bindings[slot].desc_ptr = pDesc;
    safe_copy(g_bindings[slot].level_id, sizeof(g_bindings[slot].level_id), level_id ? level_id : "");
    g_bindings[slot].level_id[ZEV_ID_LEN - 1] = '\0';
    norm_var_id(active_var, g_bindings[slot].active_var, ZEV_ID_LEN);
    g_bindings[slot].seq = g_binding_seq++;
    LeaveCriticalSection(&g_cs);
}

ZEV_API const char * __cdecl ZEV_GetActiveVarForLevelDesc(const void *pLevelDesc)
{
    static char s_tls_ret[ZEV_ID_LEN];
    s_tls_ret[0] = '\0';
    if (!pLevelDesc) return "";
    ensure_cs();
    EnterCriticalSection(&g_cs);
    for (int i = 0; i < ZEV_MAX_DESC_BINDINGS; i++) {
        if (g_bindings[i].desc_ptr == pLevelDesc) {
            safe_copy(s_tls_ret, sizeof(s_tls_ret), g_bindings[i].active_var);
            s_tls_ret[sizeof(s_tls_ret) - 1] = '\0';
            break;
        }
    }
    LeaveCriticalSection(&g_cs);
    return s_tls_ret;
}

static int query_resolved_for_desc(const void *pLevelDesc, ZevResolvedOverrides *out, char *out_gfx_id, size_t gid_cap)
{
    if (!pLevelDesc || !out) return 0;
    memset(out, 0, sizeof(*out));
    if (out_gfx_id && gid_cap > 0) out_gfx_id[0] = '\0';
    ensure_cs();
    EnterCriticalSection(&g_cs);
    ensure_xml_parsed_locked();
    int ok = 0;
    for (int i = 0; i < ZEV_MAX_DESC_BINDINGS; i++) {
        if (g_bindings[i].desc_ptr == pLevelDesc) {
            ZevMapDef *m = find_map_for_level(g_bindings[i].level_id);
            if (m) {
                resolve_map_overrides_locked(m, g_bindings[i].active_var, out);
                if (out_gfx_id && gid_cap > 0) safe_copy(out_gfx_id, gid_cap, m->id);
                ok = 1;
            }
            break;
        }
    }
    LeaveCriticalSection(&g_cs);
    return ok;
}

ZEV_API int __cdecl ZEV_GetCurveOverride(const void *pLevelDesc, int curve_idx_1based, char *out_buf, int cap)
{
    if (!out_buf || cap <= 0 || curve_idx_1based < 1 || curve_idx_1based > ZEV_MAX_CURVES) return 0;
    out_buf[0] = '\0';
    static ZevResolvedOverrides s_ov;
    if (!query_resolved_for_desc(pLevelDesc, &s_ov, NULL, 0)) return 0;
    const char *c = s_ov.curves[curve_idx_1based - 1];
    if (!c[0]) return 0;
    safe_copy(out_buf, (size_t)cap, c);
    return 1;
}

ZEV_API int __cdecl ZEV_GetSkullRotOverride(const void *pLevelDesc, int curve_idx_1based, int *out_rot)
{
    if (!out_rot || curve_idx_1based < 1 || curve_idx_1based > ZEV_MAX_CURVES) return 0;
    static ZevResolvedOverrides s_ov;
    if (!query_resolved_for_desc(pLevelDesc, &s_ov, NULL, 0)) return 0;
    if (!s_ov.has_skullrot[curve_idx_1based - 1]) return 0;
    *out_rot = s_ov.skullrot[curve_idx_1based - 1];
    return 1;
}

ZEV_API int __cdecl ZEV_GetDirOverride(const void *pLevelDesc, char *out_buf, int cap)
{
    if (!out_buf || cap <= 0) return 0;
    out_buf[0] = '\0';
    static ZevResolvedOverrides s_ov;
    if (!query_resolved_for_desc(pLevelDesc, &s_ov, NULL, 0)) return 0;
    if (!(s_ov.flags & ZEV_F_DIR) || !s_ov.dir[0]) return 0;
    safe_copy(out_buf, (size_t)cap, s_ov.dir);
    return 1;
}

ZEV_API int __cdecl ZEV_GetDispNameOverride(const void *pLevelDesc, char *out_buf, int cap)
{
    if (!out_buf || cap <= 0) return 0;
    out_buf[0] = '\0';
    static ZevResolvedOverrides s_ov;
    if (!query_resolved_for_desc(pLevelDesc, &s_ov, NULL, 0)) return 0;
    if (!(s_ov.flags & ZEV_F_DISPNAME)) return 0;
    safe_copy(out_buf, (size_t)cap, s_ov.dispname);
    return 1;
}

static int get_bound_variant_for_desc(const void *pLevelDesc, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (!pLevelDesc) return 0;
    ensure_cs();
    EnterCriticalSection(&g_cs);
    int found = 0;
    for (int i = 0; i < ZEV_MAX_DESC_BINDINGS; i++) {
        if (g_bindings[i].desc_ptr == pLevelDesc) {
            safe_copy(out, cap, g_bindings[i].active_var);
            out[cap - 1] = '\0';
            found = 1;
            break;
        }
    }
    LeaveCriticalSection(&g_cs);
    return found;
}

static void get_base_variant_for_level(const char *level_id, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!level_id || !level_id[0]) return;
    ensure_cs();
    EnterCriticalSection(&g_cs);
    ensure_xml_parsed_locked();
    ZevMapDef *m = find_map_for_level(level_id);
    if (m && m->num_variants > 0) {
        safe_copy(out, cap, m->variants[0].id);
        out[cap - 1] = '\0';
    }
    LeaveCriticalSection(&g_cs);
}

static const void *get_active_or_loading_level_desc(void)
{
    if (!g_ppApp || IsBadReadPtr(g_ppApp, sizeof(void *)) || !*g_ppApp) return NULL;
    const uint8_t *board = (const uint8_t *)zhu_app_board(*g_ppApp);
    const uint32_t wb = zuma_abi_widget_bias();
    if (!board || IsBadReadPtr(board, 0x104u + wb)) return NULL;

    const void *desc = *(const void *const *)(board + 0xF8u + wb);
    const uint8_t *tr = *(const uint8_t *const *)(board + 0x84u + wb);
    if (tr && !IsBadReadPtr(tr, 0x64) && *(const int *)(tr + 0x60) == 5) {
        const void *next_desc = *(const void *const *)(board + 0xFCu + wb);
        if (next_desc && !IsBadReadPtr(next_desc, 0x30)) desc = next_desc;
    }
    return desc;
}

ZEV_API int __cdecl ZEV_MatchWhenForActiveLevel(const char *when_expr)
{
    const void *desc = get_active_or_loading_level_desc();
    const char *act = desc ? ZEV_GetActiveVarForLevelDesc(desc) : "";
    return zev_match_when_impl(when_expr, act);
}

/* ------------------------------ Random-within-Random ------------------------------ */

static int pick_random_variant_idx(const char *level_id, char vars[][ZEV_ID_LEN], int count)
{
    if (count <= 1) return 0;

    static int s_seeded = 0;
    if (!s_seeded) {
        LARGE_INTEGER qpc;
        QueryPerformanceCounter(&qpc);
        srand((unsigned int)(GetTickCount() ^ qpc.LowPart ^ (GetCurrentProcessId() << 8)));
        s_seeded = 1;
    }

    char last[ZEV_ID_LEN] = {0};
    ensure_cs();
    EnterCriticalSection(&g_cs);
    char gfx[ZEV_ID_LEN];
    resolve_graphics_id(level_id, gfx, sizeof(gfx));
    for (int i = 0; i < g_num_last_randoms; i++) {
        if (_stricmp(g_last_randoms[i].level_id, gfx) == 0) {
            safe_copy(last, sizeof(last), g_last_randoms[i].last_rand_var);
            break;
        }
    }
    LeaveCriticalSection(&g_cs);

    int pick = rand() % count;
    for (int retry = 0; retry < 8; retry++) {
        if (strcmp(vars[pick], last) != 0) break;
        pick = rand() % count;
    }

    ensure_cs();
    EnterCriticalSection(&g_cs);
    int found = 0;
    for (int i = 0; i < g_num_last_randoms; i++) {
        if (_stricmp(g_last_randoms[i].level_id, gfx) == 0) {
            safe_copy(g_last_randoms[i].last_rand_var, sizeof(g_last_randoms[i].last_rand_var), vars[pick]);
            found = 1;
            break;
        }
    }
    if (!found && g_num_last_randoms < ZEV_MAX_MAPS) {
        safe_copy(g_last_randoms[g_num_last_randoms].level_id, sizeof(g_last_randoms[g_num_last_randoms].level_id), gfx);
        safe_copy(g_last_randoms[g_num_last_randoms].last_rand_var, sizeof(g_last_randoms[g_num_last_randoms].last_rand_var), vars[pick]);
        g_num_last_randoms++;
    }
    LeaveCriticalSection(&g_cs);

    return pick;
}

/* ------------------------------ Filtering LevelDesc in RAM ------------------------------ */

static void filter_std_list(void *list_ptr, ZevListEraseFn fn_erase, const ZevCondSlot *slots, int num_slots, const char *active_var, int is_sprite)
{
    const int vc80 = zuma_abi_is_vc80();
    if (!list_ptr || (!vc80 && !fn_erase) || (vc80 && !g_fnCrtFree) || !slots || num_slots <= 0) return;
    if (IsBadReadPtr(list_ptr, 12)) return;

    void *head = *(void **)((uint8_t *)list_ptr + 4);
    if (!head || IsBadReadPtr(head, 8)) return;

    void *cur = *(void **)head;
    int idx = 0;
    int guard = 0;
    while (cur && cur != head && guard++ < 512) {
        if (IsBadReadPtr(cur, 8)) break;
        void *next = *(void **)cur;
        int keep = 1;
        if (idx < num_slots && slots[idx].when_expr[0]) {
            keep = zev_match_when_impl(slots[idx].when_expr, active_var);
        }
        if (!keep) {
            if (vc80) {
                void *prev = *(void **)((uint8_t *)cur + 4);
                if (prev && !IsBadWritePtr(prev, 8) && !IsBadWritePtr((uint8_t *)next + 4, 4)) {
                    *(void **)prev = next;
                    *(void **)((uint8_t *)next + 4) = prev;
                    uint32_t *psz = (uint32_t *)((uint8_t *)list_ptr + 8);
                    if (*psz > 0) (*psz)--;
                }
                if (is_sprite && !IsBadReadPtr(cur, 0x24) && *(uint32_t *)((uint8_t *)cur + 0x20) >= 16u) {
                    void *sbuf = *(void **)((uint8_t *)cur + 0x0C);
                    if (sbuf) g_fnCrtFree(sbuf);
                }
                g_fnCrtFree(cur);
            } else {
                void *out_it = NULL;
                fn_erase(list_ptr, &out_it, cur, next);
            }
        }
        cur = next;
        idx++;
    }
}

static void apply_variant_to_level_desc(void *pDestDesc, const char *level_id, const char *active_var)
{
    if (!pDestDesc || IsBadReadPtr(pDestDesc, 0xA8)) return;
    bind_desc_variant(pDestDesc, level_id, active_var);

    ensure_cs();
    EnterCriticalSection(&g_cs);
    ensure_xml_parsed_locked();

    ZevMapDef *m = find_map_for_level(level_id);
    if (!m) {
        LeaveCriticalSection(&g_cs);
        return;
    }

    /* Copy filter conditions and resolved variable overrides locally so lock isn't held during MSVC ops */
    static ZevCondSlot s_sp[ZEV_MAX_ELEMS_PER_LIST];
    static ZevCondSlot s_ba[ZEV_MAX_ELEMS_PER_LIST];
    static ZevCondSlot s_tr[ZEV_MAX_ELEMS_PER_LIST];
    static ZevResolvedOverrides s_ov;
    int n_sp = m->num_sprites;
    int n_ba = m->num_bgalphas;
    int n_tr = m->num_treasures;
    if (n_sp > 0) memcpy(s_sp, m->sprites, (size_t)n_sp * sizeof(ZevCondSlot));
    if (n_ba > 0) memcpy(s_ba, m->bgalphas, (size_t)n_ba * sizeof(ZevCondSlot));
    if (n_tr > 0) memcpy(s_tr, m->treasures, (size_t)n_tr * sizeof(ZevCondSlot));

    resolve_map_overrides_locked(m, active_var, &s_ov);
    char gfx_id[ZEV_ID_LEN];
    safe_copy(gfx_id, sizeof(gfx_id), m->id);
    LeaveCriticalSection(&g_cs);

    filter_std_list((uint8_t *)pDestDesc + 0x7C, g_fnListEraseSprite,   s_sp, n_sp, active_var, 1);
    filter_std_list((uint8_t *)pDestDesc + 0x88, g_fnListEraseSprite,   s_ba, n_ba, active_var, 1);
    filter_std_list((uint8_t *)pDestDesc + 0x94, g_fnListEraseTreasure, s_tr, n_tr, active_var, 0);

    if (s_ov.flags == 0) return;

    const char *base_dir = ((s_ov.flags & ZEV_F_DIR) && s_ov.dir[0]) ? s_ov.dir : gfx_id;

    if ((s_ov.flags & ZEV_F_DISPNAME) && g_fnStdStrAssign && !IsBadWritePtr((uint8_t *)pDestDesc + 0x20, 0x1C)) {
        g_fnStdStrAssign((uint8_t *)pDestDesc + 0x20, s_ov.dispname, (uint32_t)strlen(s_ov.dispname));
    }

    if ((s_ov.flags & ZEV_F_IMAGE) && s_ov.image[0] && g_fnStdStrAssign && !IsBadWritePtr((uint8_t *)pDestDesc + 0x3C, 0x1C)) {
        char full_path[256];
        if (!zhu_zcp_resolve_asset(base_dir, s_ov.image, full_path, (int)sizeof(full_path)) &&
            !zhu_zcp_resolve_asset(gfx_id, s_ov.image, full_path, (int)sizeof(full_path))) {
            if (strchr(s_ov.image, '/') || strchr(s_ov.image, '\\')) {
                snprintf(full_path, sizeof(full_path), "%s", s_ov.image);
            } else {
                snprintf(full_path, sizeof(full_path), "levels/%s/%s", base_dir, s_ov.image);
            }
        }
        g_fnStdStrAssign((uint8_t *)pDestDesc + 0x3C, full_path, (uint32_t)strlen(full_path));
    }

    if (!IsBadWritePtr((uint8_t *)pDestDesc + 0x58, 0x4C)) {
        if (s_ov.flags & ZEV_F_FIRESPEED)   *(float    *)((uint8_t *)pDestDesc + 0x58) = s_ov.firespeed;
        if (s_ov.flags & ZEV_F_RELOADDELAY) *(int32_t  *)((uint8_t *)pDestDesc + 0x5C) = s_ov.reloaddelay;
        if (s_ov.flags & ZEV_F_X)           *(int32_t  *)((uint8_t *)pDestDesc + 0x60) = s_ov.gx;
        if (s_ov.flags & ZEV_F_Y)           *(int32_t  *)((uint8_t *)pDestDesc + 0x64) = s_ov.gy;
        if (s_ov.flags & ZEV_F_BGCOLOR)     *(uint32_t *)((uint8_t *)pDestDesc + 0x68) = s_ov.bgcolor;
        if (s_ov.flags & ZEV_F_DIFFICULTY)  *(int32_t  *)((uint8_t *)pDestDesc + 0x6C) = s_ov.difficulty;
        if (s_ov.flags & ZEV_F_HUEROT)      *(int32_t  *)((uint8_t *)pDestDesc + 0x70) = s_ov.huerot;
        if (s_ov.flags & ZEV_F_TREASUREFRQ) *(int32_t  *)((uint8_t *)pDestDesc + 0x74) = s_ov.treasurefreq;
        if (s_ov.flags & ZEV_F_PARTIME)     *(int32_t  *)((uint8_t *)pDestDesc + 0x78) = s_ov.partime;
        if (s_ov.flags & ZEV_F_SPACE)       *(uint8_t  *)((uint8_t *)pDestDesc + 0xA0) = s_ov.space;
    }

    for (int i = 0; i < 3; i++) {
        uint8_t *slot = (uint8_t *)pDestDesc + 0xAC + (size_t)i * 0x7C;
        if (IsBadWritePtr(slot, 0x7C)) continue;
        if (s_ov.curves[i][0] && g_fnStdStrAssign) {
            char cpath[256];
            if (!zhu_zcp_resolve_asset(base_dir, s_ov.curves[i], cpath, (int)sizeof(cpath)) &&
                !zhu_zcp_resolve_asset(gfx_id, s_ov.curves[i], cpath, (int)sizeof(cpath))) {
                if (strchr(s_ov.curves[i], '/') || strchr(s_ov.curves[i], '\\')) {
                    snprintf(cpath, sizeof(cpath), "%s", s_ov.curves[i]);
                } else {
                    snprintf(cpath, sizeof(cpath), "levels/%s/%s", base_dir, s_ov.curves[i]);
                }
            }
            g_fnStdStrAssign(slot, cpath, (uint32_t)strlen(cpath));
        }
        if (s_ov.has_skullrot[i])    *(int32_t  *)(slot + 0x54) = s_ov.skullrot[i];
        if (s_ov.has_curvecolor[i])  *(uint32_t *)(slot + 0x74) = s_ov.curvecolor[i];
        if (s_ov.has_drawcurve[i])   *(uint8_t  *)(slot + 0x78) = s_ov.drawcurve[i];
        if (s_ov.has_drawtunnels[i]) *(uint8_t  *)(slot + 0x79) = s_ov.drawtunnels[i];
        if (s_ov.has_destroyall[i])  *(uint8_t  *)(slot + 0x7A) = s_ov.destroyall[i];
    }
}

/* ------------------------------ Adventure & Gauntlet Hooks ------------------------------ */

static void get_adventure_var_for_level_num(uint32_t level_num, const char *level_id, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';

    ensure_cs();
    EnterCriticalSection(&g_cs);
    ensure_xml_parsed_locked();

    uint32_t rem = level_num;
    for (int s = 0; s < ZEV_MAX_STAGES; s++) {
        int c = g_stage_counts[s];
        if (c <= 0) continue;
        if (rem < (uint32_t)c) {
            /* Sanity check: if IDs match, take the slot's var */
            if (!level_id || !level_id[0] || _stricmp(g_stage_boards[s][rem], level_id) == 0) {
                safe_copy(out, cap, g_stage_vars[s][rem]);
                out[cap - 1] = '\0';
            }
            break;
        }
        rem -= (uint32_t)c;
    }

    LeaveCriticalSection(&g_cs);
}

static void __attribute__((thiscall)) hk_Board_SetupLevelDesc(
    void *board,
    uint32_t level_num,
    void *pDestDesc,
    char *forcedName
) {
    if (g_origSetupLevelDesc) {
        g_origSetupLevelDesc(board, level_num, pDestDesc, forcedName);
    }
    if (!board || !pDestDesc || IsBadReadPtr(pDestDesc, 0x40)) return;

    const char *level_id = msvc_cstr((const uint8_t *)pDestDesc + 0x04);
    if (!level_id || !level_id[0]) return;

    const uint32_t wb = zuma_abi_widget_bias();
    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : *(void **)((uint8_t *)board + 0xB4u + wb);
    void *pProf = zhu_app_profile(app);

    int is_gauntlet = *(int *)((uint8_t *)board + 0x17Cu + wb);
    char chosen_var[ZEV_ID_LEN] = {0};
    void *cur_desc = *(void **)((uint8_t *)board + 0xF8u + wb);

    if (g_in_board_restart && pDestDesc == cur_desc &&
        get_bound_variant_for_desc(pDestDesc, chosen_var, sizeof(chosen_var))) {
        /* Lose a life / level restart reuses HoleMgr without calling HoleMgr::LoadLevel:
         * preserve the already-loaded skin so overlays keep matching blend/opacity rules. */
        logf_("SetupLevelDesc(desc=%p, id='%s', lvl=%u, restart=1) -> preserved var='%s'",
              pDestDesc, level_id, (unsigned)level_num,
              chosen_var[0] ? chosen_var : "default");
        apply_variant_to_level_desc(pDestDesc, level_id, chosen_var);
        return;
    }

    if (!is_gauntlet) {
        get_adventure_var_for_level_num(level_num, level_id, chosen_var, sizeof(chosen_var));
        if (!chosen_var[0]) {
            get_base_variant_for_level(level_id, chosen_var, sizeof(chosen_var));
        }
    } else {
        int gmode = *(int *)((uint8_t *)board + 0x1A0u + wb);
        const char *orig_door = msvc_cstr((const uint8_t *)board + 0x184u + wb);
        int from_random_door = (orig_door && _stricmp(orig_door, "random") == 0);
        int is_practice = (*(uint8_t *)((uint8_t *)board + 0x15Bu + wb) != 0);

        char unlocked[ZEV_MAX_VARIANTS][ZEV_ID_LEN];
        int n_un = get_unlocked_variants_for_board(pProf, level_id, unlocked, ZEV_MAX_VARIANTS);
        if (n_un > 0) {
            safe_copy(chosen_var, sizeof(chosen_var), unlocked[0]);
        }

        if (n_un > 1) {
            if (gmode == 1 && !from_random_door) {
                /* Player picked this specific board in Practice/Survival: use selected skin */
                char sel[ZEV_ID_LEN] = {0};
                get_selected_skin_for_board(level_id, sel, sizeof(sel));
                for (int i = 0; i < n_un; i++) {
                    if (strcmp(unlocked[i], sel) == 0) {
                        safe_copy(chosen_var, sizeof(chosen_var), sel);
                        break;
                    }
                }
            } else if (gmode == 1 && from_random_door && is_practice &&
                       g_has_locked_practice_var &&
                       _stricmp(g_locked_practice_board, level_id) == 0) {
                /* Keep randomly chosen skin across Rabbit->Sun God Practice run */
                safe_copy(chosen_var, sizeof(chosen_var), g_locked_practice_var);
            } else {
                /* Gauntlet Random, Sequence, or initial Random Practice: Random-within-Random */
                int pick = pick_random_variant_idx(level_id, unlocked, n_un);
                safe_copy(chosen_var, sizeof(chosen_var), unlocked[pick]);
                if (is_practice && (gmode == 2 || from_random_door)) {
                    safe_copy(g_locked_practice_board, sizeof(g_locked_practice_board), level_id);
                    safe_copy(g_locked_practice_var, sizeof(g_locked_practice_var), chosen_var);
                    g_has_locked_practice_var = 1;
                }
            }
        }
    }

    logf_("SetupLevelDesc(desc=%p, id='%s', lvl=%u, gaunt=%d) -> var='%s'",
          pDestDesc, level_id, (unsigned)level_num, is_gauntlet,
          chosen_var[0] ? chosen_var : "default");

    apply_variant_to_level_desc(pDestDesc, level_id, chosen_var);
}

static void __attribute__((thiscall)) hk_Board_Reset(void *board, char isNewGame, char isRestart)
{
    if (isNewGame) {
        g_has_locked_practice_var = 0;
        g_locked_practice_board[0] = '\0';
        g_locked_practice_var[0]   = '\0';
    }
    LONG prev_restart = InterlockedExchange(&g_in_board_restart, (isRestart != 0) ? 1 : 0);
    if (g_origBoardReset) {
        g_origBoardReset(board, isNewGame, isRestart);
    }
    InterlockedExchange(&g_in_board_restart, prev_restart);
    const uint32_t wb = zuma_abi_widget_bias();
    if (!board || IsBadReadPtr(board, 0x180u + wb)) return;

    int is_gauntlet = *(int *)((uint8_t *)board + 0x17Cu + wb);
    if (!is_gauntlet && isRestart == 0) {
        void *mDesc = *(void **)((uint8_t *)board + 0xF8u + wb);
        if (mDesc && !IsBadReadPtr(mDesc, 0x30)) {
            const char *level_id = msvc_cstr((const uint8_t *)mDesc + 0x04);
            const char *act_var  = ZEV_GetActiveVarForLevelDesc(mDesc);
            if (level_id[0] && act_var[0]) {
                void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : *(void **)((uint8_t *)board + 0xB4u + wb);
                void *pProf = zhu_app_profile(app);
                record_variant_unlock(pProf, level_id, act_var);
            }
        }
    }
}

/* ------------------------------ PracticeScreen Concept A UI ------------------------------ */

static ZevGetThumbnailFn resolve_live_get_thumbnail_fn(void)
{
    if (g_pGetThumbnailCallSite && !IsBadReadPtr(g_pGetThumbnailCallSite, 5)) {
        const uint8_t *ins = (const uint8_t *)g_pGetThumbnailCallSite;
        if (ins[0] == 0xE8) {
            int32_t rel = 0;
            memcpy(&rel, ins + 1, 4);
            return (ZevGetThumbnailFn)(ins + 5 + rel);
        }
    }
    return g_fnFallbackGetThumb;
}

static void *call_get_thumbnail(void *ps, ZevGetThumbnailFn pfn, const void *ms)
{
    if (!pfn) return NULL;
    if (zuma_abi_is_vc80()) {
        typedef void *(__attribute__((thiscall)) *ZevGetThumbnailThisFn)(void *, const void *);
        return ((ZevGetThumbnailThisFn)(uintptr_t)pfn)(ps, ms);
    }
    return pfn(ms);
}

static void resolve_variant_thumb_stem(const char *level_id, const char *var_id, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!level_id || !level_id[0] || !var_id || !var_id[0]) return;

    char raw_thumb[ZEV_PATH_LEN] = {0};
    ensure_cs();
    EnterCriticalSection(&g_cs);
    ZevMapDef *m = find_map_for_level(level_id);
    if (m) {
        for (int i = 0; i < m->num_variants; i++) {
            if (strcmp(m->variants[i].id, var_id) == 0 && m->variants[i].thumbnail[0]) {
                safe_copy(raw_thumb, sizeof(raw_thumb), m->variants[i].thumbnail);
                break;
            }
        }
    }
    LeaveCriticalSection(&g_cs);

    if (raw_thumb[0]) {
        char san_thumb[ZEV_PATH_LEN];
        if (zhu_zcp_sanitize_thumb_id(raw_thumb, san_thumb, (int)sizeof(san_thumb)) && san_thumb[0]) {
            safe_copy(out, cap, san_thumb);
        } else {
            safe_copy(out, cap, raw_thumb);
        }
    } else {
        char san_id[ZEV_ID_LEN];
        const char *base_id = zhu_zcp_sanitize_thumb_id(level_id, san_id, (int)sizeof(san_id)) ? san_id : level_id;
        snprintf(out, cap, "%s_%s", base_id, var_id);
    }
}

static void update_practice_dispname_for_variant(void *ps, const char *level_id, const char *var_id)
{
    const int vc80 = zuma_abi_is_vc80();
    const uint32_t disp_off = vc80 ? 0x140u : 0x10Cu;
    if (!ps || !g_fnStdStrAssign || IsBadWritePtr((uint8_t *)ps + disp_off, 0x1Cu)) return;

    char target[ZEV_ID_LEN] = {0};
    if (level_id && level_id[0] && var_id && var_id[0]) {
        static ZevResolvedOverrides s_ov;
        ensure_cs();
        EnterCriticalSection(&g_cs);
        ensure_xml_parsed_locked();
        ZevMapDef *m = find_map_for_level(level_id);
        if (m) {
            resolve_map_overrides_locked(m, var_id, &s_ov);
            if ((s_ov.flags & ZEV_F_DISPNAME) && s_ov.dispname[0]) {
                safe_copy(target, sizeof(target), s_ov.dispname);
            }
        }
        LeaveCriticalSection(&g_cs);
    }
    if (!target[0] && g_ps_base_dispname[0]) {
        safe_copy(target, sizeof(target), g_ps_base_dispname);
    }
    if (target[0]) {
        g_fnStdStrAssign((uint8_t *)ps + disp_off, target, (uint32_t)strlen(target));
    }
}

static void __attribute__((thiscall)) hk_CreateCachedThumbnail(void *board, void *holeMgr, void *pLevelDesc)
{
    if (!g_origCreateCachedThumb) return;

    char var_id[ZEV_ID_LEN] = {0};
    if (pLevelDesc && g_fnStdStrAssign && !IsBadWritePtr((uint8_t *)pLevelDesc + 0x04, 0x1Cu) &&
        get_bound_variant_for_desc(pLevelDesc, var_id, sizeof(var_id)) && var_id[0]) {
        const char *orig_cstr = msvc_cstr((const uint8_t *)pLevelDesc + 0x04);
        if (orig_cstr && orig_cstr[0]) {
            char orig_name[ZEV_ID_LEN];
            char thumb_stem[ZEV_PATH_LEN];
            safe_copy(orig_name, sizeof(orig_name), orig_cstr);
            resolve_variant_thumb_stem(orig_name, var_id, thumb_stem, sizeof(thumb_stem));
            if (thumb_stem[0] && _stricmp(thumb_stem, orig_name) != 0) {
                g_fnStdStrAssign((uint8_t *)pLevelDesc + 0x04, thumb_stem, (uint32_t)strlen(thumb_stem));
                g_origCreateCachedThumb(board, holeMgr, pLevelDesc);
                g_fnStdStrAssign((uint8_t *)pLevelDesc + 0x04, orig_name, (uint32_t)strlen(orig_name));
                logf_("Cached thumbnail routed for variant: '%s' -> 'levels/cached_thumbnails/%s.png'",
                      orig_name, thumb_stem);
                return;
            }
        }
    }

    g_origCreateCachedThumb(board, holeMgr, pLevelDesc);
}

static void swap_practice_thumbnail_for_variant(void *ps, const char *level_id, const char *var_id)
{
    const int vc80 = zuma_abi_is_vc80();
    if (!ps || IsBadReadPtr(ps, vc80 ? 0x168u : 0x80u) || !level_id || !level_id[0]) return;

    char thumb_name[ZEV_PATH_LEN] = {0};
    if (var_id && var_id[0]) {
        ensure_cs();
        EnterCriticalSection(&g_cs);
        ZevMapDef *m = find_map_for_level(level_id);
        if (m) {
            for (int i = 0; i < m->num_variants; i++) {
                if (strcmp(m->variants[i].id, var_id) == 0 && m->variants[i].thumbnail[0]) {
                    safe_copy(thumb_name, sizeof(thumb_name), m->variants[i].thumbnail);
                    break;
                }
            }
        }
        LeaveCriticalSection(&g_cs);
        if (!thumb_name[0]) {
            char san_id[ZEV_ID_LEN];
            const char *base_id = zhu_zcp_sanitize_thumb_id(level_id, san_id, (int)sizeof(san_id)) ? san_id : level_id;
            snprintf(thumb_name, sizeof(thumb_name), "%s_%s", base_id, var_id);
        }
    }

    void *new_img = NULL;
    ZevGetThumbnailFn pfnThumb = resolve_live_get_thumbnail_fn();
    if (thumb_name[0]) {
        if (g_ppApp && *g_ppApp) {
            char perm_path[256];
            if ((strchr(thumb_name, '/') || strchr(thumb_name, '\\')) &&
                zhu_zcp_resolve_asset(level_id, thumb_name, perm_path, (int)sizeof(perm_path))) {
                /* resolved relative/root thumbnail path */
            } else {
                char san_thumb[ZEV_PATH_LEN];
                const char *tstem = zhu_zcp_sanitize_thumb_id(thumb_name, san_thumb, (int)sizeof(san_thumb)) ? san_thumb : thumb_name;
                snprintf(perm_path, sizeof(perm_path), "levels/perm_thumbnails/%s", tstem);
            }
            ZevMsvcStr ms;
            init_msvc_str(&ms, perm_path);
            void *fn_gi = g_fnGetImage ? (void *)g_fnGetImage : zhu_get_sexy_get_image(logf_);
            new_img = fn_gi ? zhu_call_sexy_get_image(fn_gi, *g_ppApp, &ms, 1) : NULL;
            free_msvc_str(&ms);
        }
        if (!new_img && pfnThumb) {
            ZevMsvcStr ms;
            init_msvc_str(&ms, thumb_name);
            new_img = call_get_thumbnail(ps, pfnThumb, &ms);
            free_msvc_str(&ms);
        }
    }

    /* Switching back to default (or custom thumbnail missing): reload base level thumbnail */
    if (!new_img && pfnThumb) {
        ZevMsvcStr ms;
        init_msvc_str(&ms, level_id);
        new_img = call_get_thumbnail(ps, pfnThumb, &ms);
        free_msvc_str(&ms);
    }

    if (new_img) {
        const uint32_t thumb_off = vc80 ? 0xA4u : 0x74u;
        void *old_img = *(void **)((uint8_t *)ps + thumb_off);
        *(void **)((uint8_t *)ps + thumb_off) = new_img;
        if (old_img && old_img != new_img && !IsBadReadPtr(old_img, sizeof(void *))) {
            void **vt = *(void ***)old_img;
            if (vt && !IsBadCodePtr((FARPROC)vt[0])) {
                typedef void (__attribute__((thiscall)) *ImgScalarDtorFn)(void *, int);
                ((ImgScalarDtorFn)vt[0])(old_img, 1);
            }
        }
    }
}

static void get_variant_dispname_upper(const char *level_id, const char *var_id, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    ensure_cs();
    EnterCriticalSection(&g_cs);
    ZevMapDef *m = find_map_for_level(level_id);
    if (m) {
        for (int i = 0; i < m->num_variants; i++) {
            if (strcmp(m->variants[i].id, var_id ? var_id : "") == 0 && m->variants[i].dispname[0]) {
                upper_copy(m->variants[i].dispname, out, cap);
                LeaveCriticalSection(&g_cs);
                return;
            }
        }
    }
    LeaveCriticalSection(&g_cs);
    upper_copy((var_id && var_id[0]) ? var_id : "DEFAULT", out, cap);
}

static int parse_layout_int(const char *s, int *out_val)
{
    if (!s || !s[0] || !out_val) return 0;
    char *endp = NULL;
    long v = strtol(s, &endp, 10);
    if (endp == s) return 0;
    *out_val = (int)v;
    return 1;
}

static void parse_layout_space_attr(const char *s, int *out_w, int *out_h)
{
    if (!s || !s[0] || !out_w || !out_h) return;
    int w = 0, h = 0;
    if (sscanf(s, "%d x %d", &w, &h) == 2 || sscanf(s, "%dX%d", &w, &h) == 2) {
        if (w > 0 && h > 0) {
            *out_w = w;
            *out_h = h;
        }
    }
}

static void ensure_skin_layout_parsed(void)
{
    if (g_skin_layout.parsed) return;
    g_skin_layout.parsed = 1;
    g_skin_layout.visible = 1;
    g_skin_layout.hdr_off = -4;

    char layout_path[MAX_PATH] = {0};
    char exe_dir[MAX_PATH] = {0};
    FILE *f = NULL;
    if (zuma_get_game_dir(exe_dir, MAX_PATH) && exe_dir[0]) {
        snprintf(layout_path, sizeof(layout_path), "%s\\properties\\layout.xml", exe_dir);
        f = fopen(layout_path, "rb");
    }
    if (!f) f = fopen("properties/layout.xml", "rb");
    if (!f) return;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 2 * 1024 * 1024) {
        fclose(f);
        return;
    }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return;
    }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);

    int in_gauntlet_btns = 0;
    const char *p = buf;
    while (*p) {
        const char *lt = strchr(p, '<');
        if (!lt) break;
        if (strncmp(lt, "<!--", 4) == 0) {
            const char *ce = strstr(lt + 4, "-->");
            p = ce ? (ce + 3) : (lt + 4);
            continue;
        }
        const char *tag_start = lt + 1;
        while (*tag_start && isspace((unsigned char)*tag_start)) tag_start++;
        const char *gt = strchr(tag_start, '>');
        if (!gt) break;
        p = gt + 1;

        if (*tag_start == '?' || *tag_start == '!') continue;
        if (*tag_start == '/') {
            const char *cn = tag_start + 1;
            while (*cn && isspace((unsigned char)*cn)) cn++;
            const char *ce = cn;
            while (ce < gt && !isspace((unsigned char)*ce) && *ce != '>') ce++;
            if ((size_t)(ce - cn) == 15 && _strnicmp(cn, "GauntletButtons", 15) == 0) {
                in_gauntlet_btns = 0;
            }
            continue;
        }

        const char *tn_end = tag_start;
        while (tn_end < gt && !isspace((unsigned char)*tn_end) && *tn_end != '/') tn_end++;
        size_t tlen = (size_t)(tn_end - tag_start);
        const char *attr_area = tn_end;

        if (tlen == 15 && _strnicmp(tag_start, "GauntletButtons", 15) == 0) {
            int self_close = (gt > attr_area && gt[-1] == '/');
            char sbuf[64] = {0};
            if (extract_xml_attr(attr_area, gt, "space", sbuf, sizeof(sbuf))) {
                parse_layout_space_attr(sbuf, &g_skin_layout.space_w, &g_skin_layout.space_h);
            }
            if (!self_close) in_gauntlet_btns = 1;
        } else if (in_gauntlet_btns && tlen == 12 && _strnicmp(tag_start, "SkinSwitcher", 12) == 0) {
            char vbuf[64] = {0};
            if (extract_xml_attr(attr_area, gt, "visible", vbuf, sizeof(vbuf))) {
                if (_stricmp(vbuf, "false") == 0 || strcmp(vbuf, "0") == 0) {
                    g_skin_layout.visible = 0;
                } else {
                    g_skin_layout.visible = 1;
                }
            }
            if (extract_xml_attr(attr_area, gt, "x", vbuf, sizeof(vbuf))) {
                g_skin_layout.has_x = parse_layout_int(vbuf, &g_skin_layout.x);
            }
            if (extract_xml_attr(attr_area, gt, "y", vbuf, sizeof(vbuf))) {
                g_skin_layout.has_y = parse_layout_int(vbuf, &g_skin_layout.y);
            }
            if (extract_xml_attr(attr_area, gt, "w", vbuf, sizeof(vbuf))) {
                g_skin_layout.has_w = parse_layout_int(vbuf, &g_skin_layout.w);
            }
            if (extract_xml_attr(attr_area, gt, "h", vbuf, sizeof(vbuf))) {
                g_skin_layout.has_h = parse_layout_int(vbuf, &g_skin_layout.h);
            }
            if (extract_xml_attr(attr_area, gt, "arrowW", vbuf, sizeof(vbuf))) {
                g_skin_layout.has_arrow_w = parse_layout_int(vbuf, &g_skin_layout.arrow_w);
            }
            if (extract_xml_attr(attr_area, gt, "gap", vbuf, sizeof(vbuf))) {
                g_skin_layout.has_gap = parse_layout_int(vbuf, &g_skin_layout.gap);
            }
            if (extract_xml_attr(attr_area, gt, "headerOffsetY", vbuf, sizeof(vbuf))) {
                g_skin_layout.has_hdr_off = parse_layout_int(vbuf, &g_skin_layout.hdr_off);
            }
        }
    }

    free(buf);
    logf_("Layout SkinSwitcher parsed: visible=%d x=%d(%d) y=%d(%d) w=%d(%d) h=%d(%d) space=%dx%d",
          g_skin_layout.visible,
          g_skin_layout.has_x, g_skin_layout.x,
          g_skin_layout.has_y, g_skin_layout.y,
          g_skin_layout.has_w, g_skin_layout.w,
          g_skin_layout.has_h, g_skin_layout.h,
          g_skin_layout.space_w, g_skin_layout.space_h);
}

static void compute_concept_a_rects(void *ps, ZevUiRects *r)
{
    memset(r, 0, sizeof(*r));
    r->hdr_off_y = -4;
    r->pad_x = 2;
    r->pad_mid = 8;
    ensure_skin_layout_parsed();
    const int vc80 = zuma_abi_is_vc80();
    if (!ps || IsBadReadPtr(ps, vc80 ? 0xA0u : 0x70u)) return;

    const uint32_t x_off = vc80 ? 0x30u : 0x08u;
    const uint32_t y_off = vc80 ? 0x34u : 0x0Cu;
    const uint32_t w_off = vc80 ? 0x38u : 0x10u;
    const uint32_t h_off = vc80 ? 0x3Cu : 0x14u;
    int ps_x = *(int *)((uint8_t *)ps + x_off);
    int ps_y = *(int *)((uint8_t *)ps + y_off);
    int ps_w = *(int *)((uint8_t *)ps + w_off);
    int ps_h = *(int *)((uint8_t *)ps + h_off);

    double res_scale = 1.0;
    if (ps_w > 0 && ps_h > 0) {
        double sw = (double)ps_w / 640.0;
        double sh = (double)ps_h / 480.0;
        res_scale = (sw < sh) ? sw : sh;
        if (res_scale < 0.25) res_scale = 0.25;
    }

    void *btn_mm = *(void **)((uint8_t *)ps + (vc80 ? 0x98u : 0x68u)); /* mMainMenuButton */
    int has_btn_mm = (btn_mm && !IsBadReadPtr(btn_mm, vc80 ? 0x40u : 0x20u));
    int mm_x = (int)(10.0 * res_scale + 0.5);
    int mm_y = (int)(422.0 * res_scale + 0.5);
    int mm_w = (int)(141.0 * res_scale + 0.5);
    int mm_h = (int)(56.0 * res_scale + 0.5);
    if (has_btn_mm) {
        int bx = *(int *)((uint8_t *)btn_mm + x_off) - ps_x;
        int by = *(int *)((uint8_t *)btn_mm + y_off) - ps_y;
        int bw = *(int *)((uint8_t *)btn_mm + w_off);
        int bh = *(int *)((uint8_t *)btn_mm + h_off);
        mm_x = bx;
        mm_y = by;
        if (bw > 0) mm_w = bw;
        if (bh > 0) mm_h = bh;
    }

    double sx = 1.0, sy = 1.0;
    if (g_skin_layout.space_w > 0 && g_skin_layout.space_h > 0 && ps_w > 0 && ps_h > 0) {
        sx = (double)ps_w / (double)g_skin_layout.space_w;
        sy = (double)ps_h / (double)g_skin_layout.space_h;
    }

    int w = (g_skin_layout.has_w && g_skin_layout.w > 0)
            ? (int)(g_skin_layout.w * sx + 0.5)
            : mm_w;
    if (w < 32) w = 32;

    int row_h = (g_skin_layout.has_h && g_skin_layout.h > 0)
                ? (int)(g_skin_layout.h * sy + 0.5)
                : ((mm_h * 24 + 28) / 56);
    if (row_h < 10) row_h = 10;

    int arrow_w = (g_skin_layout.has_arrow_w && g_skin_layout.arrow_w > 0)
                  ? (int)(g_skin_layout.arrow_w * sx + 0.5)
                  : ((row_h * 44 + 16) / 33);
    int def_gap = (int)(2.0 * res_scale + 0.5);
    if (def_gap < 1) def_gap = 1;
    int gap = (g_skin_layout.has_gap && g_skin_layout.gap >= 0)
              ? (int)(g_skin_layout.gap * sx + 0.5)
              : def_gap;

    int mid_w = w - 2 * (arrow_w + gap);
    int min_mid_ref = (int)(54.0 * res_scale + 0.5);
    if (min_mid_ref < 20) min_mid_ref = 20;
    if (mid_w < min_mid_ref && !g_skin_layout.has_arrow_w) {
        arrow_w = (int)(24.0 * res_scale + 0.5);
        if (arrow_w < 8) arrow_w = 8;
        mid_w = w - 2 * (arrow_w + gap);
    }
    if (mid_w < 20) mid_w = 20;

    int def_vgap = (int)(6.0 * res_scale + 0.5);
    if (def_vgap < 2) def_vgap = 2;
    int row_x = g_skin_layout.has_x ? (int)(g_skin_layout.x * sx + 0.5) : mm_x;
    int row_y = g_skin_layout.has_y ? (int)(g_skin_layout.y * sy + 0.5) : (mm_y - row_h - def_vgap);

    int def_hdr = (int)(4.0 * res_scale + 0.5);
    if (def_hdr < 2) def_hdr = 2;
    r->hdr_off_y = g_skin_layout.has_hdr_off
                   ? (int)(g_skin_layout.hdr_off * sy + (g_skin_layout.hdr_off >= 0 ? 0.5 : -0.5))
                   : -def_hdr;
    r->pad_x = (int)(2.0 * res_scale + 0.5);
    if (r->pad_x < 2) r->pad_x = 2;
    r->pad_mid = (int)(8.0 * res_scale + 0.5);
    if (r->pad_mid < 6) r->pad_mid = 6;

    r->left_x  = row_x;
    r->left_y  = row_y;
    r->left_w  = arrow_w;
    r->left_h  = row_h;

    r->mid_x   = row_x + arrow_w + gap;
    r->mid_y   = row_y;
    r->mid_w   = mid_w;
    r->mid_h   = row_h;

    r->right_x = r->mid_x + mid_w + gap;
    r->right_y = row_y;
    r->right_w = arrow_w;
    r->right_h = row_h;
}

static int pt_in_rect(int x, int y, int rx, int ry, int rw, int rh)
{
    return (x >= rx && x < rx + rw && y >= ry && y < ry + rh);
}

static int hit_test_concept_a(const ZevUiRects *r, int x, int y)
{
    if (pt_in_rect(x, y, r->left_x,  r->left_y,  r->left_w,  r->left_h))  return 1;
    if (pt_in_rect(x, y, r->mid_x,   r->mid_y,   r->mid_w,   r->mid_h))   return 2;
    if (pt_in_rect(x, y, r->right_x, r->right_y, r->right_w, r->right_h)) return 3;
    return 0;
}

static void mark_widget_dirty(void *ps)
{
    if (!ps || IsBadReadPtr(ps, sizeof(void *))) return;
    void **vt = *(void ***)ps;
    const int md_slot = zuma_abi_is_vc80() ? 19 : (0xAC / 4);
    if (!vt || IsBadReadPtr(vt, (size_t)(md_slot + 1) * sizeof(void *)) || IsBadCodePtr((FARPROC)vt[md_slot])) return;
    typedef void (__attribute__((thiscall)) *MarkDirtyFn)(void *);
    ((MarkDirtyFn)vt[md_slot])(ps);
}

static void __fastcall hk_Practice_SyncLevel(void *ps)
{
    const int vc80 = zuma_abi_is_vc80();
    if (g_origPracticeSync) g_origPracticeSync(ps);
    if (!ps || IsBadReadPtr(ps, vc80 ? 0x168u : 0x130u)) return;

    g_ps_cur = ps;
    g_ps_hover_btn = 0;

    int cur_idx    = *(int *)((uint8_t *)ps + (vc80 ? 0x120u : 0xECu));
    uint8_t locked = *(uint8_t *)((uint8_t *)ps + (vc80 ? 0x160u : 0x12Cu));
    const char *level_id = msvc_cstr((const uint8_t *)ps + (vc80 ? 0x124u : 0xF0u));
    const uint32_t disp_off = vc80 ? 0x140u : 0x10Cu;
    g_ps_base_dispname[0] = '\0';
    if (!IsBadReadPtr((const uint8_t *)ps + disp_off, 0x1Cu)) {
        const char *base_dn = msvc_cstr((const uint8_t *)ps + disp_off);
        if (base_dn && base_dn[0]) safe_copy(g_ps_base_dispname, sizeof(g_ps_base_dispname), base_dn);
    }

    if (locked || cur_idx == 0 || !level_id || !level_id[0]) {
        g_ps_visible = 0;
        g_ps_board_id[0] = '\0';
        g_ps_unlocked_count = 0;
        return;
    }

    void *pProf = (g_ppApp && *g_ppApp) ? zhu_app_profile(*g_ppApp) : NULL;

    g_ps_unlocked_count = get_unlocked_variants_for_board(pProf, level_id, g_ps_unlocked, ZEV_MAX_VARIANTS);
    if (g_ps_unlocked_count <= 1) {
        g_ps_visible = 0;
        g_ps_sel_idx = 0;
        if (g_ps_unlocked_count == 1) {
            safe_copy(g_ps_board_id, sizeof(g_ps_board_id), level_id);
            g_ps_board_id[sizeof(g_ps_board_id) - 1] = '\0';
            if (g_ps_unlocked[0][0]) {
                swap_practice_thumbnail_for_variant(ps, level_id, g_ps_unlocked[0]);
                update_practice_dispname_for_variant(ps, level_id, g_ps_unlocked[0]);
            }
        } else {
            g_ps_board_id[0] = '\0';
        }
        return;
    }

    safe_copy(g_ps_board_id, sizeof(g_ps_board_id), level_id);
    g_ps_board_id[sizeof(g_ps_board_id) - 1] = '\0';

    char sel[ZEV_ID_LEN] = {0};
    get_selected_skin_for_board(level_id, sel, sizeof(sel));
    g_ps_sel_idx = 0;
    for (int i = 0; i < g_ps_unlocked_count; i++) {
        if (strcmp(g_ps_unlocked[i], sel) == 0) {
            g_ps_sel_idx = i;
            break;
        }
    }
    set_selected_skin_for_board(level_id, g_ps_unlocked[g_ps_sel_idx]);
    ensure_skin_layout_parsed();
    g_ps_visible = g_skin_layout.visible ? 1 : 0;

    if (g_ps_unlocked[g_ps_sel_idx][0]) {
        swap_practice_thumbnail_for_variant(ps, level_id, g_ps_unlocked[g_ps_sel_idx]);
    }
    update_practice_dispname_for_variant(ps, level_id, g_ps_unlocked[g_ps_sel_idx]);
    if (g_ps_visible) {
        compute_concept_a_rects(ps, &g_ps_rects);
    }
}

ZEV_API int __cdecl ZEV_IsVariantCustom(const char *level_id, const char *var_id)
{
    if (!level_id || !level_id[0] || !var_id) return 0;
    char norm[ZEV_ID_LEN];
    norm_var_id(var_id, norm, sizeof(norm));
    if (!norm[0]) return 0;

    ensure_cs();
    EnterCriticalSection(&g_cs);
    ensure_xml_parsed_locked();
    ZevMapDef *m = find_map_for_level(level_id);
    int is_custom = 0;
    if (m) {
        for (int i = 0; i < m->num_variants; i++) {
            if (strcmp(m->variants[i].id, norm) == 0) {
                is_custom = m->variants[i].in_stage_progression ? 0 : 1;
                break;
            }
        }
    }
    LeaveCriticalSection(&g_cs);
    return is_custom;
}

ZEV_API int __cdecl ZEV_IsPracticeSkinCustom(const void *pPracticeScreen)
{
    const int vc80 = zuma_abi_is_vc80();
    if (!pPracticeScreen || IsBadReadPtr(pPracticeScreen, vc80 ? 0x168u : 0x130u)) return 0;

    int cur_idx    = *(const int *)((const uint8_t *)pPracticeScreen + (vc80 ? 0x120u : 0xECu));
    uint8_t locked = *(const uint8_t *)((const uint8_t *)pPracticeScreen + (vc80 ? 0x160u : 0x12Cu));
    const char *level_id = msvc_cstr((const uint8_t *)pPracticeScreen + (vc80 ? 0x124u : 0xF0u));
    if (locked || cur_idx <= 0 || !level_id || !level_id[0]) return 0;

    char active_var[ZEV_ID_LEN] = {0};
    if (pPracticeScreen == g_ps_cur && g_ps_unlocked_count > 0 &&
        g_ps_board_id[0] && _stricmp(g_ps_board_id, level_id) == 0 &&
        g_ps_sel_idx >= 0 && g_ps_sel_idx < g_ps_unlocked_count) {
        safe_copy(active_var, sizeof(active_var), g_ps_unlocked[g_ps_sel_idx]);
    } else {
        get_selected_skin_for_board(level_id, active_var, sizeof(active_var));
        if (!active_var[0]) {
            get_base_variant_for_level(level_id, active_var, sizeof(active_var));
        }
    }
    return ZEV_IsVariantCustom(level_id, active_var);
}

static void draw_stone_arrow_left(void *g, void *img, int dx, int dy, int dw, int dh)
{
    int iw = zhu_img_width(img);
    int ih = zhu_img_height(img);
    if (iw <= 0 || ih <= 0) return;

    int w_tip = (dw * 37) / 44;
    if (w_tip < 1) w_tip = dw - 4;
    int dst1[4] = { dx, dy, w_tip, dh };
    int src1[4] = { (279 * iw) / 372, 0, (37 * iw) / 372, ih };
    g_fnDrawImgStretch(g, img, dst1, src1);

    if (dw - w_tip > 0) {
        int dst2[4] = { dx + w_tip, dy, dw - w_tip, dh };
        int src2[4] = { (365 * iw) / 372, 0, iw - (365 * iw) / 372, ih };
        g_fnDrawImgStretch(g, img, dst2, src2);
    }
}

static void draw_stone_arrow_right(void *g, void *img, int dx, int dy, int dw, int dh)
{
    int iw = zhu_img_width(img);
    int ih = zhu_img_height(img);
    if (iw <= 0 || ih <= 0) return;

    int w_tip = (dw * 37) / 44;
    if (w_tip < 1) w_tip = dw - 4;
    int w_bev = dw - w_tip;
    if (w_bev > 0) {
        int dst1[4] = { dx, dy, w_bev, dh };
        int src1[4] = { (282 * iw) / 376, 0, (7 * iw) / 376, ih };
        g_fnDrawImgStretch(g, img, dst1, src1);
    }
    int dst2[4] = { dx + w_bev, dy, w_tip, dh };
    int src2[4] = { (339 * iw) / 376, 0, iw - (339 * iw) / 376, ih };
    g_fnDrawImgStretch(g, img, dst2, src2);
}

static void draw_stone_mid(void *g, void *img, int dx, int dy, int dw, int dh)
{
    int iw = zhu_img_width(img);
    int ih = zhu_img_height(img);
    if (iw <= 0 || ih <= 0) return;
    int sx = (315 * iw) / 420;
    int dst[4] = { dx, dy, dw, dh };
    int src[4] = { sx, 0, iw - sx, ih };
    g_fnDrawImgStretch(g, img, dst, src);
}

static int font_string_width(void *font, const void *msvc_str)
{
    if (!font || !msvc_str || IsBadReadPtr(font, sizeof(void *))) return 0;
    void **vt = *(void ***)font;
    if (!vt || IsBadCodePtr((FARPROC)vt[0x1C / 4])) return 0;
    typedef int (__attribute__((thiscall)) *StrWidthFn)(void *, const void *);
    return ((StrWidthFn)vt[0x1C / 4])(font, msvc_str);
}

static int font_get_ascent(void *font)
{
    if (!font || IsBadReadPtr(font, sizeof(void *))) return 12;
    void **vt = *(void ***)font;
    if (!vt || IsBadCodePtr((FARPROC)vt[0x04 / 4])) return 12;
    typedef int (__attribute__((thiscall)) *GetHeightFn)(void *);
    return ((GetHeightFn)vt[0x04 / 4])(font);
}

static void __attribute__((thiscall)) hk_Practice_Draw(void *ps, void *g)
{
    if (g_origPracticeDraw) g_origPracticeDraw(ps, g);
    if (!g_ps_visible || ps != g_ps_cur || !g || !g_fnDrawImgStretch) return;
    if (!g_ppImgGauntBack || !g_ppImgGauntPlay || !g_ppImgGauntNext) return;

    void *img_back = *g_ppImgGauntBack;
    void *img_play = *g_ppImgGauntPlay;
    void *img_next = *g_ppImgGauntNext;
    if (!img_back || !img_play || !img_next) return;

    compute_concept_a_rects(ps, &g_ps_rects);
    const ZevUiRects *r = &g_ps_rects;

    /* Draw base stone tiles */
    draw_stone_arrow_left(g, img_back, r->left_x, r->left_y, r->left_w, r->left_h);
    draw_stone_mid(g, img_play, r->mid_x, r->mid_y, r->mid_w, r->mid_h);
    draw_stone_arrow_right(g, img_next, r->right_x, r->right_y, r->right_w, r->right_h);

    /* Subtle warm additive hover glow on hovered stone piece */
    if (g_ps_hover_btn >= 1 && g_ps_hover_btn <= 3 && g_fnSetColorize && g_fnSetColor && g_fnSetDrawMode) {
        int glow_col[4] = { 65, 52, 20, 255 };
        g_fnSetDrawMode(g, 1); /* Additive */
        g_fnSetColorize(g, 1);
        g_fnSetColor(g, glow_col);
        if (g_ps_hover_btn == 1) draw_stone_arrow_left(g, img_back, r->left_x, r->left_y, r->left_w, r->left_h);
        else if (g_ps_hover_btn == 2) draw_stone_mid(g, img_play, r->mid_x, r->mid_y, r->mid_w, r->mid_h);
        else if (g_ps_hover_btn == 3) draw_stone_arrow_right(g, img_next, r->right_x, r->right_y, r->right_w, r->right_h);
        g_fnSetColorize(g, 0);
        g_fnSetDrawMode(g, 0);
    }

    /* Draw gold header "SKIN" + "i/N" and centered skin name inside stone plate */
    if (g_ppFontMain10Outline && *g_ppFontMain10Outline && g_fnSetFont && g_fnSetColor && g_fnDrawString) {
        void *font = *g_ppFontMain10Outline;
        g_fnSetFont(g, font);
        int fh = font_get_ascent(font);
        if (fh <= 0 || fh > 160) fh = (r->mid_h * 13 + 12) / 24;

        /* Header: "SKIN" left, "i/N" right */
        int col_hdr[4] = { 0xF7, 0xC9, 0x48, 0xFF };
        g_fnSetColor(g, col_hdr);
        int hdr_y = r->left_y + r->hdr_off_y;

        ZevMsvcStr s_hdr;
        init_msvc_str(&s_hdr, "SKIN");
        g_fnDrawString(g, &s_hdr, r->left_x + r->pad_x, hdr_y);
        free_msvc_str(&s_hdr);

        char cnt_buf[24];
        snprintf(cnt_buf, sizeof(cnt_buf), "%d/%d", g_ps_sel_idx + 1, g_ps_unlocked_count);
        ZevMsvcStr s_cnt;
        init_msvc_str(&s_cnt, cnt_buf);
        int cw = font_string_width(font, &s_cnt);
        g_fnDrawString(g, &s_cnt, r->right_x + r->right_w - cw - r->pad_x, hdr_y);
        free_msvc_str(&s_cnt);

        /* Centered skin name on mid plate */
        char skin_disp[ZEV_ID_LEN];
        get_variant_dispname_upper(g_ps_board_id, g_ps_unlocked[g_ps_sel_idx], skin_disp, sizeof(skin_disp));

        ZevMsvcStr s_skin;
        init_msvc_str(&s_skin, skin_disp);
        int sw = font_string_width(font, &s_skin);
        while (sw > r->mid_w - r->pad_mid && strlen(skin_disp) > 3) {
            size_t len = strlen(skin_disp);
            skin_disp[len - 1] = '\0';
            free_msvc_str(&s_skin);
            init_msvc_str(&s_skin, skin_disp);
            sw = font_string_width(font, &s_skin);
        }

        int col_txt[4] = { 0xFF, 0xF2, 0xB2, 0xFF };
        g_fnSetColor(g, col_txt);
        int tx = r->mid_x + (r->mid_w - sw) / 2;
        int ty = r->mid_y + (r->mid_h + fh) / 2 - r->pad_x;
        g_fnDrawString(g, &s_skin, tx, ty);
        free_msvc_str(&s_skin);
    }
}

static void __attribute__((thiscall)) hk_Practice_MouseMove(void *ps, int x, int y)
{
    if (g_ps_visible && ps == g_ps_cur) {
        int hit = hit_test_concept_a(&g_ps_rects, x, y);
        if (hit != g_ps_hover_btn) {
            g_ps_hover_btn = hit;
            if (g_fnSetCursor && g_ppApp && *g_ppApp) {
                g_fnSetCursor(*g_ppApp, hit > 0 ? 1 : 0);
            }
            mark_widget_dirty(ps);
        }
        if (hit > 0) return;
    }
    if (g_origPracticeMouseMove) g_origPracticeMouseMove(ps, x, y);
}

static void __attribute__((thiscall)) hk_Practice_MouseDown(void *ps, int x, int y, int clickCount)
{
    if (g_ps_visible && ps == g_ps_cur && g_ps_unlocked_count > 1) {
        int hit = hit_test_concept_a(&g_ps_rects, x, y);
        if (hit > 0) {
            int delta = (hit == 1) ? -1 : 1;
            g_ps_sel_idx = (g_ps_sel_idx + delta + g_ps_unlocked_count) % g_ps_unlocked_count;
            set_selected_skin_for_board(g_ps_board_id, g_ps_unlocked[g_ps_sel_idx]);
            swap_practice_thumbnail_for_variant(ps, g_ps_board_id, g_ps_unlocked[g_ps_sel_idx]);
            update_practice_dispname_for_variant(ps, g_ps_board_id, g_ps_unlocked[g_ps_sel_idx]);
            mark_widget_dirty(ps);
            logf_("Skin switched: map='%s' -> '%s' (%d/%d)",
                  g_ps_board_id,
                  g_ps_unlocked[g_ps_sel_idx][0] ? g_ps_unlocked[g_ps_sel_idx] : "default",
                  g_ps_sel_idx + 1, g_ps_unlocked_count);
            return;
        }
    }
    if (g_origPracticeMouseDown) g_origPracticeMouseDown(ps, x, y, clickCount);
}

/* ------------------------------ <Variant> Tag Skip Stub ------------------------------ */

static int __cdecl zev_is_variant_tag(const void *pMsvcStr)
{
    const char *s = msvc_cstr(pMsvcStr);
    if (!s || !s[0]) return 0;
    return (_stricmp(s, "Variant")    == 0 ||
            _stricmp(s, "Frog")       == 0 ||
            _stricmp(s, "DispName")   == 0 ||
            _stricmp(s, "Image")      == 0 ||
            _stricmp(s, "Dir")        == 0 ||
            _stricmp(s, "Curve")      == 0 ||
            _stricmp(s, "SkullRot")   == 0 ||
            _stricmp(s, "CurveStyle") == 0 ||
            _stricmp(s, "Var")        == 0) ? 1 : 0;
}

static void *follow_rel32_call(const uint8_t *call_insn);

static int install_variant_tag_hook(void)
{
    const int vc80 = zuma_abi_is_vc80();
    if (vc80) {
        uint8_t *pSite = (uint8_t *)zhu_find_unique_pattern(
            "84 C0 0F 85 ?? FA FF FF E9 ?? 01 00 00 BF 0F 00 00 00",
            "LevelParser::InvalidSection", logf_);
        if (!pSite) return 0;

        const uint8_t *pContinue = (const uint8_t *)zhu_find_pattern_in_range(
            pSite - 0x50, 0x50, "C7 45 FC FF FF FF FF E8");
        if (!pContinue) {
            logf_("ERROR: Failed to locate LevelParser loop continue target before %p", pSite);
            return 0;
        }
        if (pContinue[-3] == 0x8D && pContinue[-2] == 0x4D) {
            pContinue -= 3; /* lea ecx, [ebp + disp8] before mov [ebp-4], -1 */
        } else if (pContinue[-6] == 0x8D && pContinue[-5] == 0x8D) {
            pContinue -= 6; /* lea ecx, [ebp + disp32] before mov [ebp-4], -1 */
        }

        int32_t tag_disp = 0;
        int steal_len = 0;
        if (pSite[18] == 0x8D && pSite[19] == 0x45) {
            tag_disp = (int32_t)(int8_t)pSite[20];
            steal_len = 3;
            if (pSite[21] >= 0x50 && pSite[21] <= 0x57) steal_len++;
            if (pSite[18 + steal_len] == 0x8D && pSite[19 + steal_len] == 0x4D) {
                steal_len += 3;
            } else if (pSite[18 + steal_len] == 0x8D && pSite[19 + steal_len] == 0x8D) {
                steal_len += 6;
            } else if (pSite[18 + steal_len] == 0x8D && pSite[19 + steal_len] == 0x45) {
                steal_len += 3;
            } else if (pSite[18 + steal_len] == 0x8D && pSite[19 + steal_len] == 0x85) {
                steal_len += 6;
            }
        } else if (pSite[18] == 0x8D && pSite[19] == 0x85) {
            memcpy(&tag_disp, pSite + 20, 4);
            steal_len = 6;
        } else {
            logf_("ERROR: Unexpected LevelParser tag lea opcode at %p", pSite + 18);
            return 0;
        }
        if (steal_len < 5 || steal_len > 12) {
            logf_("ERROR: Unsupported LevelParser steal_len=%d at %p", steal_len, pSite + 18);
            return 0;
        }

        uint8_t *patch_addr = pSite + 18; /* After BF 0F 00 00 00 so direct branches to pSite+18 are also hooked */
        g_variant_skip_target = (uintptr_t)pContinue;
        g_variant_resume_target = (uintptr_t)(patch_addr + steal_len);

        const uint8_t *free_call = (const uint8_t *)zhu_find_pattern_in_range(pSite + 0x45, 0x25, "50 E8 ?? ?? ?? ?? 83 C4 04");
        if (free_call) {
            g_fnCrtFree = (ZevCrtFreeFn)(uintptr_t)follow_rel32_call(free_call + 1);
            logf_("Resolved Zuma CRT free -> %p", g_fnCrtFree);
        }

        uint8_t *stub = (uint8_t *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!stub) return 0;

        int pos = 0;
        /* push ecx; push edx */
        stub[pos++] = 0x51;
        stub[pos++] = 0x52;
        /* lea edx, [ebp + tag_disp] */
        stub[pos++] = 0x8D; stub[pos++] = 0x95;
        memcpy(stub + pos, &tag_disp, 4); pos += 4;
        /* push edx; call zev_is_variant_tag; add esp, 4; test eax, eax; pop edx; pop ecx; jz +5 */
        stub[pos++] = 0x52;
        stub[pos++] = 0xE8;
        int32_t rel_fn = (int32_t)((uintptr_t)zev_is_variant_tag - (uintptr_t)(stub + pos + 4));
        memcpy(stub + pos, &rel_fn, 4); pos += 4;
        stub[pos++] = 0x83; stub[pos++] = 0xC4; stub[pos++] = 0x04;
        stub[pos++] = 0x85; stub[pos++] = 0xC0;
        stub[pos++] = 0x5A;
        stub[pos++] = 0x59;
        stub[pos++] = 0x74; stub[pos++] = 0x05;
        /* jmp g_variant_skip_target */
        stub[pos++] = 0xE9;
        int32_t rel_skip = (int32_t)(g_variant_skip_target - (uintptr_t)(stub + pos + 4));
        memcpy(stub + pos, &rel_skip, 4); pos += 4;
        /* replay stolen bytes from pSite + 18 */
        memcpy(stub + pos, patch_addr, (size_t)steal_len); pos += steal_len;
        /* jmp g_variant_resume_target */
        stub[pos++] = 0xE9;
        int32_t rel_res = (int32_t)(g_variant_resume_target - (uintptr_t)(stub + pos + 4));
        memcpy(stub + pos, &rel_res, 4); pos += 4;

        FlushInstructionCache(GetCurrentProcess(), stub, (SIZE_T)pos);
        g_variant_tag_stub = stub;

        DWORD oldProt = 0;
        if (!VirtualProtect(patch_addr, (SIZE_T)steal_len, PAGE_EXECUTE_READWRITE, &oldProt)) return 0;
        patch_addr[0] = 0xE9;
        int32_t rel_to_stub = (int32_t)((uintptr_t)stub - (uintptr_t)(patch_addr + 5));
        memcpy(patch_addr + 1, &rel_to_stub, 4);
        for (int i = 5; i < steal_len; ++i) patch_addr[i] = 0x90;
        VirtualProtect(patch_addr, (SIZE_T)steal_len, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), patch_addr, (SIZE_T)steal_len);
        logf_("Hooked LevelParser <Variant> tag skip @ %p (steal=%d) -> stub %p (skip=%p, resume=%p)",
              patch_addr, steal_len, stub, (void *)g_variant_skip_target, (void *)g_variant_resume_target);
        return 1;
    }

    /* Match LevelParser::InvalidSection jump & lea edx, [ebp-0x9C] */
    uint8_t *pSite = (uint8_t *)zhu_find_unique_pattern(
        "E9 ?? ?? ?? ?? 8D 95 64 FF FF FF 52 8D 85 28 FF FF FF 68 ?? ?? ?? ?? 50 E8 ?? ?? ?? ??",
        "LevelParser::InvalidSection", logf_);
    if (!pSite) return 0;

    /* Locate true while-loop continue prologue (LAB_00425555) right before pSite;
       the E9 at pSite jumps to loop exit (0x0042566D), NOT continue. */
    const uint8_t *pContinue = (const uint8_t *)zhu_find_pattern_in_range(
        pSite - 0x50, 0x50, "8D 8D 44 FF FF FF C7 45 FC FF FF FF FF E8");
    if (!pContinue) {
        logf_("ERROR: Failed to locate LevelParser loop continue target before %p", pSite);
        return 0;
    }

    uint8_t *patch_addr = pSite + 5; /* 0x00425591: 6 bytes `8D 95 64 FF FF FF` */
    g_variant_skip_target = (uintptr_t)pContinue;          /* 0x00425555 */
    g_variant_resume_target = (uintptr_t)(patch_addr + 6); /* 0x00425597 */

    /* Resolve CRT _free from call instruction at pSite + 0x47 (0x004255D4) */
    const uint8_t *free_call = (const uint8_t *)zhu_find_pattern_in_range(patch_addr, 0x50, "8B 55 D0 52 E8");
    if (free_call) {
        int32_t f_rel = 0;
        memcpy(&f_rel, free_call + 5, 4);
        g_fnCrtFree = (ZevCrtFreeFn)(uintptr_t)(free_call + 9 + f_rel);
        logf_("Resolved Zuma CRT free -> %p", g_fnCrtFree);
    }

    uint8_t *stub = (uint8_t *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!stub) return 0;

    int pos = 0;
    /* lea edx, [ebp-0x9C] */
    stub[pos++] = 0x8D; stub[pos++] = 0x95;
    stub[pos++] = 0x64; stub[pos++] = 0xFF; stub[pos++] = 0xFF; stub[pos++] = 0xFF;
    /* push edx */
    stub[pos++] = 0x52;
    /* call zev_is_variant_tag */
    stub[pos++] = 0xE8;
    int32_t rel_fn = (int32_t)((uintptr_t)zev_is_variant_tag - (uintptr_t)(stub + pos + 4));
    memcpy(stub + pos, &rel_fn, 4); pos += 4;
    /* add esp, 4 */
    stub[pos++] = 0x83; stub[pos++] = 0xC4; stub[pos++] = 0x04;
    /* test eax, eax */
    stub[pos++] = 0x85; stub[pos++] = 0xC0;
    /* jz +5 (skip next E9) */
    stub[pos++] = 0x74; stub[pos++] = 0x05;
    /* jmp g_variant_skip_target */
    stub[pos++] = 0xE9;
    int32_t rel_skip = (int32_t)(g_variant_skip_target - (uintptr_t)(stub + pos + 4));
    memcpy(stub + pos, &rel_skip, 4); pos += 4;
    /* lea edx, [ebp-0x9C] */
    stub[pos++] = 0x8D; stub[pos++] = 0x95;
    stub[pos++] = 0x64; stub[pos++] = 0xFF; stub[pos++] = 0xFF; stub[pos++] = 0xFF;
    /* jmp g_variant_resume_target */
    stub[pos++] = 0xE9;
    int32_t rel_res = (int32_t)(g_variant_resume_target - (uintptr_t)(stub + pos + 4));
    memcpy(stub + pos, &rel_res, 4); pos += 4;

    FlushInstructionCache(GetCurrentProcess(), stub, (SIZE_T)pos);
    g_variant_tag_stub = stub;

    DWORD oldProt = 0;
    if (!VirtualProtect(patch_addr, 6, PAGE_EXECUTE_READWRITE, &oldProt)) return 0;
    patch_addr[0] = 0xE9;
    int32_t rel_to_stub = (int32_t)((uintptr_t)stub - (uintptr_t)(patch_addr + 5));
    memcpy(patch_addr + 1, &rel_to_stub, 4);
    patch_addr[5] = 0x90;
    VirtualProtect(patch_addr, 6, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), patch_addr, 6);
    logf_("Hooked LevelParser <Variant> tag skip @ %p -> stub %p (skip=%p, resume=%p)",
          patch_addr, stub, (void *)g_variant_skip_target, (void *)g_variant_resume_target);
    return 1;
}

/* ------------------------------ Module Check & Initialization ------------------------------ */

static int should_activate(void)
{
    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        ZdcIsModuleEnabledFn fn = (ZdcIsModuleEnabledFn)(uintptr_t)GetProcAddress(hZdc, "ZDC_IsModuleEnabled");
        if (fn && !fn("zumaextraskin.dll")) return 0;
    }
    char conf[MAX_PATH];
    zuma_conf_resolve_read(conf, sizeof(conf));
    if (conf[0] && GetPrivateProfileIntA("Sidecars", "zumaextraskin.dll", 1, conf) == 0) {
        return 0;
    }
    return 1;
}

static void *follow_rel32_call(const uint8_t *call_insn)
{
    if (!call_insn || call_insn[0] != 0xE8) return NULL;
    int32_t rel = 0;
    memcpy(&rel, call_insn + 1, 4);
    return (void *)(uintptr_t)(call_insn + 5 + rel);
}

static void init_hooks(void)
{
    static volatile LONG s_inited = 0;
    if (InterlockedCompareExchange(&s_inited, 1, 0) != 0) return;
    if (!should_activate()) {
        logf_("zumaextraskin.dll disabled in config/checker — skipping all hooks");
        return;
    }

    const int vc80 = zuma_abi_is_vc80();
    ensure_cs();
    g_ppApp = zhu_get_app_ptr(logf_);

    /* 1. List::erase functions from LevelDesc::operator= (`FUN_00418e50`) */
    if (!vc80) {
        const uint8_t *ld_copy = (const uint8_t *)zhu_find_unique_pattern(
            "8D 97 88 00 00 00 52 8D 8E 88 00 00 00 E8 ?? ?? ?? ?? 8D 87 94 00 00 00 50 8D 8E 94 00 00 00 E8",
            "LevelDesc::CopyLists", logf_);
        if (ld_copy) {
            const uint8_t *fn_copy_sprites  = (const uint8_t *)follow_rel32_call(ld_copy + 13);
            const uint8_t *fn_copy_treasures = (const uint8_t *)follow_rel32_call(ld_copy + 31);
            if (fn_copy_sprites) {
                const uint8_t *c_erase = zhu_find_pattern_in_range(fn_copy_sprites, 0x50, "50 51 8D 45 08 50 8B CE E8");
                if (c_erase) g_fnListEraseSprite = (ZevListEraseFn)follow_rel32_call(c_erase + 8);
            }
            if (fn_copy_treasures) {
                const uint8_t *c_erase = zhu_find_pattern_in_range(fn_copy_treasures, 0x50, "50 51 8D 45 08 50 8B CE E8");
                if (c_erase) g_fnListEraseTreasure = (ZevListEraseFn)follow_rel32_call(c_erase + 8);
            }
        }
    }

    /* 2. String, Image, Cursor & Graphics helpers */
    if (vc80) {
        static const char *const k_str_assign_pats[] = {
            "53 55 56 8B F1 8B 4E 18 83 F9 10 8D 5E 04",
            "55 8B EC 53 56 8B F1 8B 4E 18 83 F9 10 57 8D 5E 04"
        };
        g_fnStdStrAssign = (ZevStdStrAssignFn)zhu_find_first_pattern_any(k_str_assign_pats, 2, "std::string::assign", logf_);
    } else {
        g_fnStdStrAssign = (ZevStdStrAssignFn)zhu_find_unique_pattern(
            "55 8B EC 53 8B D9 8B 53 18 83 FA 10 56 57 72 05 8B 43 04 EB 03 8D 43 04",
            "std::string::assign", logf_);
        g_fnGetImage = (ZevGetImageFn)zhu_find_unique_pattern(
            "55 8B EC 64 A1 00 00 00 00 6A FF 68 ?? ?? ?? ?? 50 8B 45 08 64 89 25 00 00 00 00 53 56 57 6A 01 50 8B F9",
            "SexyAppBase::GetImage", logf_);
    }
    const ZHU_GraphicsFns *gfns = zhu_get_graphics_fns(logf_);
    if (gfns) {
        g_fnDrawImgStretch = (ZevDrawImgStretchFn)gfns->draw_dst_src;
        g_fnSetDrawMode    = (ZevSetDrawModeFn)gfns->set_draw_mode;
    }
    if (!g_fnDrawImgStretch && !vc80) {
        g_fnDrawImgStretch = (ZevDrawImgStretchFn)zhu_find_unique_pattern(
            "55 8B EC 83 EC 50 8B 45 0C 53 8B 18 56 8B F1",
            "Graphics::DrawImageStretch", logf_);
    }
    g_fnSetColor = (ZevSetColorFn)zhu_find_unique_pattern(
        vc80
        ? "8B 44 24 04 8B 10 89 51 30 8B 50 04 89 51 34"
        : "55 8B EC 8B 45 08 8B 10 83 C1 20 89 11 8B 50 04",
        "Graphics::SetColor", logf_);
    g_fnSetFont = (ZevSetFontFn)zhu_find_unique_pattern(
        vc80
        ? "8B 44 24 04 89 41 40 C2 04 00"
        : "55 8B EC 8B 45 08 89 41 40 5D C2 04 00",
        "Graphics::SetFont", logf_);
    g_fnSetColorize = (ZevSetColorizeFn)zhu_find_unique_pattern(
        vc80
        ? "8A 44 24 04 88 41 48 C2 04 00"
        : "55 8B EC 8A 45 08 88 41 48 5D C2 04 00",
        "Graphics::SetColorizeImages", logf_);
    g_fnDrawString = (ZevDrawStringFn)zhu_find_unique_pattern(
        vc80
        ? "8B C1 83 78 40 00 74 24 8B 48 40 8B 11 56 8D 70 20 56 8D 70 30"
        : "55 8B EC 8B C1 8B 48 40 85 C9 74 1C 8B 11 56 8D 70 10",
        "Graphics::DrawString", logf_);
    g_fnSetCursor = (ZevSetCursorFn)zhu_get_app_set_cursor(logf_);

    /* 3. Resolve Gauntlet stone button Image** & Font** globals from PracticeScreen ctor & Draw */
    const uint8_t *ps_ctor = (const uint8_t *)zhu_find_unique_pattern(
        vc80
        ? "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 84 00 00 00 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F1 89 75 D0 E8"
        : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC 88 00 00 00 53 56 8B F1 57 89 75 CC",
        "PracticeScreen::ctor", logf_);
    if (ps_ctor) {
        const uint8_t *m_next = zhu_find_pattern_in_range(ps_ctor, 0xE0, "6A 04 50 6A 01 8D 4D D8 51 57 53");
        if (m_next && *(m_next - 5) == 0xA1) {
            g_ppImgGauntNext = *(void ***)(m_next - 4);
        }
        const uint8_t *m_back = zhu_find_pattern_in_range(ps_ctor + (vc80 ? 0xE0 : 0x100), 0x80, "6A 04 50 6A 01 8D 4D D8 51 57 6A 01");
        if (m_back && *(m_back - 5) == 0xA1) {
            g_ppImgGauntBack = *(void ***)(m_back - 4);
        }
        const uint8_t *m_play = zhu_find_pattern_in_range(ps_ctor + (vc80 ? 0x130 : 0x160), 0x80, "6A 04 50 6A 01 8D 4D D8 51 57 6A 02");
        if (m_play && *(m_play - 5) == 0xA1) {
            g_ppImgGauntPlay = *(void ***)(m_play - 4);
        }
        logf_("Resolved Gauntlet button globals: Next=%p Back=%p Play=%p",
              g_ppImgGauntNext, g_ppImgGauntBack, g_ppImgGauntPlay);
    }

    /* 4. Install <Variant> tag skip hook */
    install_variant_tag_hook();

    /* 5. Hook Board::SetupLevelDesc & Board::Reset */
    void *pReset = zhu_find_unique_pattern(
        vc80
        ? "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 3C 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F1 33 DB 89 9E F4 00 00 00"
        : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 40 53 56 33 DB 57",
        "Board::Reset", logf_);
    void *pSetup = NULL;
    if (vc80) {
        if (pReset) {
            const uint8_t *s_call = zhu_find_pattern_in_range(
                (const uint8_t *)pReset + 0x1D0, 0x50,
                "8B 86 28 01 00 00 8B 8E 9C 02 00 00 53 50 51 8B CE E8");
            if (s_call) pSetup = follow_rel32_call(s_call + 17);
        }
    } else {
        pSetup = zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 2C 56 8B F1",
            "Board::SetupLevelDesc", logf_);
    }
    if (pSetup && zhu_install_trampoline(&g_hkSetupLevelDesc, pSetup, 5, (void *)hk_Board_SetupLevelDesc, "Board::SetupLevelDesc", logf_)) {
        g_origSetupLevelDesc = (ZevSetupLevelDescFn)g_hkSetupLevelDesc.trampoline;
    }

    if (pReset && zhu_install_trampoline(&g_hkBoardReset, pReset, 5, (void *)hk_Board_Reset, "Board::Reset", logf_)) {
        g_origBoardReset = (ZevBoardResetFn)g_hkBoardReset.trampoline;
    }

    /* 6. Hook PracticeScreen SyncLevel / Draw / MouseMove / MouseDown */
    const uint8_t *pSync = (const uint8_t *)zhu_find_unique_pattern(
        vc80
        ? "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 70 03 00 00 A1"
        : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC C8 00 00 00 53 56 8B F1 8B 4E 74 57 33 FF 3B CF 74 06",
        "PracticeScreen::SyncLevel", logf_);
    if (pSync) {
        const uint8_t *call_site = vc80
            ? zhu_find_pattern_in_range(pSync + 0x490, 0x50, "8D 86 24 01 00 00 50 8B CE E8")
            : zhu_find_pattern_in_range(pSync + 0x170, 0x60, "FF 52 10 53 8B CE E8");
        if (call_site) {
            int cs_off = vc80 ? 9 : 6;
            g_pGetThumbnailCallSite = (void **)(uintptr_t)(call_site + cs_off);
            g_fnFallbackGetThumb = (ZevGetThumbnailFn)follow_rel32_call(call_site + cs_off);
        }
        if (zhu_install_trampoline(&g_hkPracticeSync, (void *)pSync, 5, (void *)hk_Practice_SyncLevel, "PracticeScreen::SyncLevel", logf_)) {
            g_origPracticeSync = (ZevPracticeSyncFn)g_hkPracticeSync.trampoline;
        }
    }

    const uint8_t *pDraw = NULL;
    void *pMove = NULL, *pDown = NULL;
    if (vc80 && ps_ctor) {
        const uint8_t *vt_ins = zhu_find_pattern_in_range(ps_ctor + 0x20, 0x80, "C7 06 ?? ?? ?? 00");
        if (vt_ins) {
            void **ps_vt = *(void ***)(vt_ins + 2);
            if (ps_vt && !IsBadReadPtr(ps_vt, 55 * sizeof(void *))) {
                pDraw = (const uint8_t *)ps_vt[26];
                pMove = ps_vt[52];
                pDown = ps_vt[54];
            }
        }
    } else if (!vc80) {
        pDraw = (const uint8_t *)zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC BC 00 00 00",
            "PracticeScreen::Draw", logf_);
        pMove = zhu_find_unique_pattern(
            "55 8B EC 53 8B 5D 08 56 57 8B 7D 0C 57 53 8B F1 E8 ?? ?? ?? ?? 57 53 8B CE E8",
            "PracticeScreen::MouseMove", logf_);
        pDown = zhu_find_unique_pattern(
            "55 8B EC 8B 45 10 53 8B 5D 08 56 57 8B 7D 0C 50 57 53 8B F1 E8 ?? ?? ?? ?? 57 53 8B CE E8",
            "PracticeScreen::MouseDown", logf_);
    }
    if (pDraw) {
        const uint8_t *font_ref = zhu_find_pattern_in_range(pDraw + 0x140, 0x40, "8B 1D ?? ?? ?? ?? 68 FF FF FF 00");
        if (font_ref) {
            g_ppFontMain10Outline = *(void ***)(font_ref + 2);
        }
        if (zhu_install_trampoline(&g_hkPracticeDraw, (void *)pDraw, 5, (void *)hk_Practice_Draw, "PracticeScreen::Draw", logf_)) {
            g_origPracticeDraw = (ZevPracticeDrawFn)g_hkPracticeDraw.trampoline;
        }
    }

    if (pMove && zhu_install_trampoline(&g_hkPracticeMouseMove, pMove, 7, (void *)hk_Practice_MouseMove, "PracticeScreen::MouseMove", logf_)) {
        g_origPracticeMouseMove = (ZevPracticeMouseMoveFn)g_hkPracticeMouseMove.trampoline;
    }

    if (pDown && zhu_install_trampoline(&g_hkPracticeMouseDown, pDown, 6, (void *)hk_Practice_MouseDown, "PracticeScreen::MouseDown", logf_)) {
        g_origPracticeMouseDown = (ZevPracticeMouseDownFn)g_hkPracticeMouseDown.trampoline;
    }

    /* 7. Hook Board::CreateCachedThumbnail so runtime thumbnail generation is per-variant (<id>_<var>.png) */
    const uint8_t *pThumbAnchor = (const uint8_t *)zhu_find_unique_pattern(
        vc80
        ? "89 9D B8 FE FF FF 89 9D BC FE FF FF 89 9D A8 FE FF FF 89 9D AC FE FF FF E8"
        : "8D 85 00 FF FF FF 50 8D 8D A8 FE FF FF 89 5D 98 89 5D 9C 89 5D 88 89 5D 8C E8",
        "Board::CreateCachedThumbnail anchor", logf_);
    if (pThumbAnchor) {
        uint8_t *pThumbFn = NULL;
        for (int back = 0x20; back <= 0x280; back++) {
            const uint8_t *cand = pThumbAnchor - back;
            if (IsBadReadPtr(cand, 6)) break;
            if (cand[0] == 0x55 && cand[1] == 0x8B && cand[2] == 0xEC &&
                cand[3] == 0x6A && cand[4] == 0xFF && cand[5] == 0x68) {
                pThumbFn = (uint8_t *)(uintptr_t)cand;
                break;
            }
        }
        if (pThumbFn && zhu_install_trampoline(&g_hkCreateCachedThumb, pThumbFn, 5,
                                               (void *)hk_CreateCachedThumbnail,
                                               "Board::CreateCachedThumbnail", logf_)) {
            g_origCreateCachedThumb = (ZevCreateCachedThumbFn)g_hkCreateCachedThumb.trampoline;
        } else {
            logf_("WARN: failed to locate/hook Board::CreateCachedThumbnail prologue from anchor %p", pThumbAnchor);
        }
    }

    logf_("zumaextraskin initialized (listErase=%p/%p, stdAssign=%p, crtFree=%p, font=%p, thumbSite=%p, thumbGen=%p)",
          g_fnListEraseSprite, g_fnListEraseTreasure, g_fnStdStrAssign, g_fnCrtFree,
          g_ppFontMain10Outline, g_pGetThumbnailCallSite, g_origCreateCachedThumb);
}

ZEV_API int WINAPI ZEV_IsActive(void)
{
    init_hooks();
    return 1;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved)
{
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_hInst = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        init_hooks();
    } else if (fdwReason == DLL_PROCESS_DETACH && g_cs_init == 2) {
        DeleteCriticalSection(&g_cs);
    }
    return TRUE;
}
