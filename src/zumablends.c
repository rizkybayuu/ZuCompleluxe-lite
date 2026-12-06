/* zumablends.c - Standalone 33 Affinity Blend Modes Engine for Zuma Deluxe
 *
 * Modular hybrid DLL:
 *   - Supports all 33 Affinity blend modes (Normal, Pigment, Darken, Multiply,
 *     Color Burn, Linear Burn, Darker Color, Lighten, Screen, Color Dodge, Add,
 *     Lighter Color, Overlay, Soft Light, Hard Light, Vivid Light, Linear Light,
 *     Pin Light, Hard Mix, Difference, Exclusion, Subtract, Divide, Hue,
 *     Saturation, Color, Luminosity, Average, Negation, Reflect, Glow,
 *     Contrast Negate, Erase).
 *   - Works independently on vanilla sprite/cutout layers 0..4, with
 *     zumapriority.dll (layers 0..20), and/or with zumaoverlay.dll.
 *   - Zero hardcoded virtual addresses (100% AOB resolution via zuma_hook_util.h).
 */
#define ZBL_BUILD
#include <windows.h>
#include <emmintrin.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>
#include "zumablends.h"
#include "zuma_abi.h"
#include "zuma_conf_path.h"
#include "zuma_hook_util.h"

#if defined(__GNUC__) && defined(__i386__)
#define ZC_ALIGN_STACK __attribute__((force_align_arg_pointer))
#else
#define ZC_ALIGN_STACK
#endif

typedef void (__attribute__((thiscall)) *ZBL_DrawImgFn)(void *g, void *img, int x, int y);
typedef void (__attribute__((thiscall)) *ZBL_DrawImgSrcFn)(void *g, void *img, int x, int y, const ZBL_Rect *src);
typedef void (__attribute__((thiscall)) *ZBL_DrawImgDstSrcFn)(void *g, void *img, const ZBL_Rect *dst, const ZBL_Rect *src);
typedef void (__attribute__((thiscall)) *ZBL_SetModeFn)(void *g, int mode);

typedef void (__stdcall *ZOV_DrawAttachedFn)(void *g, void *img, int x, int y, const void *dst_rect, const void *src_rect);

typedef struct SpriteBlendEntry {
    char level_id[64];
    char when_expr[64];
    int  pri;
    int  blend_mode;
} SpriteBlendEntry;

#define MAX_BLEND_ENTRIES 1024
static SpriteBlendEntry g_blend_entries[MAX_BLEND_ENTRIES];
static int g_num_blend_entries = 0;
static int g_blend_parsed = 0;
static CRITICAL_SECTION g_hw_cs;
static int              g_hw_cs_init = 0;

static void ensure_hw_cs(void)
{
    if (!g_hw_cs_init) {
        InitializeCriticalSection(&g_hw_cs);
        g_hw_cs_init = 1;
    }
}

static ZBL_Sites g_sites = {0, 0};
static void *g_draw_src_fn = NULL;
static void *g_draw_dst_src_fn = NULL;
static int s_level_log_count = 0;
static int s_level_blend_counts[ZBL_BLEND_MAX + 1] = {0};
static int s_level_blend_logged = 0;

static int s_hw_mode = 0;
static void *s_dev = NULL;
static int s_hw_validated[5] = {0};
static int s_hw_supported[5] = { 1, 1, 1, 1, 1 };
static int s_hw_mult_use_zero_srccolor = 0;

typedef void *(__cdecl *ZBL_NewFn)(unsigned bytes);
typedef void *(__attribute__((thiscall)) *ZBL_DDImgCtorFn)(void *self, void *dd_iface);
typedef void  (__attribute__((thiscall)) *ZBL_DDImgCreateFn)(void *self, int w, int h);
typedef void  (__attribute__((thiscall)) *ZBL_DDImgDtorFn)(void *self);
typedef void  (__attribute__((thiscall)) *ZBL_DDImgScalarDtorFn)(void *self, uint8_t flags);
typedef void  (__cdecl *ZBL_NotifyWebpFn)(void *dd_img);

static void notify_webp_drawn(void *img)
{
    if (!img) return;
    static ZBL_NotifyWebpFn s_fn = NULL;
    static HMODULE s_last_mod = NULL;
    HMODULE hMod = GetModuleHandleA("zumawebpplayer.dll");
    if (!hMod) {
        s_fn = NULL;
        s_last_mod = NULL;
        return;
    }
    if (hMod != s_last_mod) {
        s_last_mod = hMod;
        s_fn = (ZBL_NotifyWebpFn)(uintptr_t)GetProcAddress(hMod, "ZWP_NotifyDrawn");
    }
    if (s_fn) s_fn(img);
}

static FILE *open_blends_log(void)
{
    char gdir[MAX_PATH] = {0};
    char logpath[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    if (gdir[0] && strlen(gdir) + 16 < MAX_PATH) {
        snprintf(logpath, sizeof(logpath), "%s\\zumatest.log", gdir);
        if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES) {
            return fopen(logpath, "a");
        }
    }
    if (GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        return fopen("zumatest.log", "a");
    }
    return NULL;
}

static void logf_(const char *fmt, ...)
{
    if (s_level_log_count >= 60) return;
    FILE *f = open_blends_log();
    if (!f) return;
    s_level_log_count++;
    if (s_level_log_count == 60) {
        fprintf(f, "[%8lu][Blends] Log limit reached (60).\n", (unsigned long)GetTickCount());
        fclose(f);
        return;
    }
    fprintf(f, "[%8lu][Blends] ", (unsigned long)GetTickCount());
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

static void logf_always(const char *fmt, ...)
{
    FILE *f = open_blends_log();
    if (!f) return;
    fprintf(f, "[%8lu][Blends] ", (unsigned long)GetTickCount());
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

static void ensure_sites_resolved(void)
{
    static int s_resolved = 0;
    if (s_resolved) return;
    s_resolved = 1;
    const ZHU_GraphicsFns *gf = zhu_get_graphics_fns(logf_);
    if (!g_sites.draw_image && gf->draw_xy)         g_sites.draw_image    = (uint32_t)(uintptr_t)gf->draw_xy;
    if (!g_sites.set_draw_mode && gf->set_draw_mode) g_sites.set_draw_mode = (uint32_t)(uintptr_t)gf->set_draw_mode;
    if (!g_draw_src_fn && gf->draw_src)             g_draw_src_fn         = gf->draw_src;
    if (!g_draw_dst_src_fn && gf->draw_dst_src)     g_draw_dst_src_fn     = gf->draw_dst_src;
}

/* ------------------------------ Blend Name Parser (33 Affinity Modes) ------------------------------ */

int ZBL_API ZBL_ParseBlendName(const char *name)
{
    if (!name || !*name) return ZBL_BLEND_NORMAL;
    char clean[64];
    int ci = 0;
    for (int i = 0; name[i] && ci < (int)sizeof(clean) - 1; i++) {
        char ch = name[i];
        if (ch == '-' || ch == '_' || ch == ' ' || ch == '\t') continue;
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
        clean[ci++] = ch;
    }
    clean[ci] = '\0';

    if (clean[0] >= '0' && clean[0] <= '9') {
        int id = atoi(clean);
        if (id >= 0 && id <= ZBL_BLEND_MAX) return id;
    }

    /* Category 1: Normal / Standard */
    if (strcmp(clean, "normal") == 0 || strcmp(clean, "none") == 0 || strcmp(clean, "default") == 0 || strcmp(clean, "standard") == 0) return ZBL_BLEND_NORMAL;
    if (strcmp(clean, "pigment") == 0) return ZBL_BLEND_PIGMENT;

    /* Category 2: Darken */
    if (strcmp(clean, "darken") == 0 || strcmp(clean, "dark") == 0) return ZBL_BLEND_DARKEN;
    if (strcmp(clean, "multiply") == 0 || strcmp(clean, "mult") == 0) return ZBL_BLEND_MULTIPLY;
    if (strcmp(clean, "colorburn") == 0 || strcmp(clean, "burn") == 0) return ZBL_BLEND_COLOR_BURN;
    if (strcmp(clean, "linearburn") == 0) return ZBL_BLEND_LINEAR_BURN;
    if (strcmp(clean, "darkercolor") == 0 || strcmp(clean, "darker") == 0) return ZBL_BLEND_DARKER_COLOR;

    /* Category 3: Lighten */
    if (strcmp(clean, "lighten") == 0 || strcmp(clean, "light") == 0) return ZBL_BLEND_LIGHTEN;
    if (strcmp(clean, "screen") == 0 || strcmp(clean, "scr") == 0) return ZBL_BLEND_SCREEN;
    if (strcmp(clean, "colordodge") == 0 || strcmp(clean, "dodge") == 0) return ZBL_BLEND_COLOR_DODGE;
    if (strcmp(clean, "add") == 0 || strcmp(clean, "additive") == 0 || strcmp(clean, "lineardodge") == 0 || strcmp(clean, "plus") == 0) return ZBL_BLEND_ADD;
    if (strcmp(clean, "lightercolor") == 0 || strcmp(clean, "lighter") == 0) return ZBL_BLEND_LIGHTER_COLOR;

    /* Category 4: Contrast */
    if (strcmp(clean, "overlay") == 0) return ZBL_BLEND_OVERLAY;
    if (strcmp(clean, "softlight") == 0) return ZBL_BLEND_SOFT_LIGHT;
    if (strcmp(clean, "hardlight") == 0) return ZBL_BLEND_HARD_LIGHT;
    if (strcmp(clean, "vividlight") == 0) return ZBL_BLEND_VIVID_LIGHT;
    if (strcmp(clean, "linearlight") == 0) return ZBL_BLEND_LINEAR_LIGHT;
    if (strcmp(clean, "pinlight") == 0) return ZBL_BLEND_PIN_LIGHT;
    if (strcmp(clean, "hardmix") == 0) return ZBL_BLEND_HARD_MIX;

    /* Category 5: Comparative */
    if (strcmp(clean, "difference") == 0 || strcmp(clean, "diff") == 0 || strcmp(clean, "invert") == 0 || strcmp(clean, "inversion") == 0) return ZBL_BLEND_DIFFERENCE;
    if (strcmp(clean, "exclusion") == 0 || strcmp(clean, "excl") == 0) return ZBL_BLEND_EXCLUSION;
    if (strcmp(clean, "subtract") == 0 || strcmp(clean, "sub") == 0 || strcmp(clean, "minus") == 0) return ZBL_BLEND_SUBTRACT;
    if (strcmp(clean, "divide") == 0 || strcmp(clean, "div") == 0) return ZBL_BLEND_DIVIDE;

    /* Category 6: Component / HSL */
    if (strcmp(clean, "hue") == 0) return ZBL_BLEND_HUE;
    if (strcmp(clean, "saturation") == 0 || strcmp(clean, "sat") == 0) return ZBL_BLEND_SATURATION;
    if (strcmp(clean, "color") == 0 || strcmp(clean, "colour") == 0) return ZBL_BLEND_COLOR;
    if (strcmp(clean, "luminosity") == 0 || strcmp(clean, "lum") == 0 || strcmp(clean, "luminance") == 0) return ZBL_BLEND_LUMINOSITY;

    /* Category 7: Specialized */
    if (strcmp(clean, "average") == 0 || strcmp(clean, "avg") == 0 || strcmp(clean, "mean") == 0) return ZBL_BLEND_AVERAGE;
    if (strcmp(clean, "negation") == 0 || strcmp(clean, "negate") == 0) return ZBL_BLEND_NEGATION;
    if (strcmp(clean, "reflect") == 0) return ZBL_BLEND_REFLECT;
    if (strcmp(clean, "glow") == 0) return ZBL_BLEND_GLOW;
    if (strcmp(clean, "contrastnegate") == 0 || strcmp(clean, "contrastneg") == 0) return ZBL_BLEND_CONTRAST_NEGATE;

    /* Category 8: Utility / Masking */
    if (strcmp(clean, "erase") == 0 || strcmp(clean, "eraser") == 0 || strcmp(clean, "clear") == 0) return ZBL_BLEND_ERASE;
    return ZBL_BLEND_NORMAL;
}

/* ------------------------------ Standalone levels.xml Reader ------------------------------ */

static int get_active_level_id(char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    void **app_ptr = zhu_get_app_ptr(logf_);
    if (!app_ptr || IsBadReadPtr(app_ptr, sizeof(void *)) || !*app_ptr) return 0;
    uint8_t *board = zhu_app_board(*app_ptr);
    uint32_t wb = zuma_abi_widget_bias();
    if (!board || IsBadReadPtr(board + wb, 0x100u)) return 0;

    const uint8_t *desc = *(const uint8_t **)(board + 0xF8u + wb);
    const uint8_t *tr = *(const uint8_t **)(board + 0x84u + wb);
    if (tr && !IsBadReadPtr(tr, 0x64u) && *(const int *)(tr + 0x60u) == 5) {
        const uint8_t *next_desc = *(const uint8_t **)(board + 0xFCu + wb);
        if (next_desc && !IsBadReadPtr(next_desc, 0x30)) {
            desc = next_desc;
        }
    }
    if (!desc || IsBadReadPtr(desc, 0x30)) return 0;
    return zhu_read_msvc_string(desc + 0x04, out, cap);
}

static void parse_levels_xml_blends_locked(void)
{
    if (g_blend_parsed) return;
    g_blend_parsed = 1;
    g_num_blend_entries = 0;

    FILE *f = fopen("levels/levels.xml", "rb");
    if (!f) {
        logf_("XML-Blend: could not open levels/levels.xml");
        return;
    }

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 4 * 1024 * 1024) { fclose(f); return; }

    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return; }
    fread(buf, 1, (size_t)sz, f);
    buf[sz] = 0;
    fclose(f);

    char cur_level[64] = {0};
    char *p = buf;

    while (*p) {
        char *tag = strchr(p, '<');
        if (!tag) break;
        p = tag + 1;

        if (_strnicmp(p, "Graphics ", 9) == 0 || _strnicmp(p, "Graphics\t", 9) == 0 ||
            _strnicmp(p, "Graphics\r", 9) == 0 || _strnicmp(p, "Graphics\n", 9) == 0 ||
            _strnicmp(p, "level ", 6) == 0 || _strnicmp(p, "level\t", 6) == 0 ||
            _strnicmp(p, "level\r", 6) == 0 || _strnicmp(p, "level\n", 6) == 0) {

            char *tag_end = strchr(p, '>');
            char *id_attr = strstr(p, "id=\"");
            char quote = '"';
            if (!id_attr || (tag_end && id_attr > tag_end)) {
                id_attr = strstr(p, "id='");
                quote = '\'';
            }
            if (id_attr && (!tag_end || id_attr < tag_end)) {
                id_attr += 4;
                char *end_id = strchr(id_attr, quote);
                if (end_id && (!tag_end || end_id <= tag_end)) {
                    size_t len = (size_t)(end_id - id_attr);
                    if (len >= sizeof(cur_level)) len = sizeof(cur_level) - 1;
                    memcpy(cur_level, id_attr, len);
                    cur_level[len] = 0;
                }
            }
        } else if (_strnicmp(p, "Sprite ", 7) == 0 || _strnicmp(p, "Sprite\t", 7) == 0 ||
                   _strnicmp(p, "Cutout ", 7) == 0 || _strnicmp(p, "Cutout\t", 7) == 0) {
            char *tag_end = strchr(p, '>');
            if (!tag_end) break;

            int pri = -1;
            char *pri_attr = strstr(p, "pri=\"");
            if (!pri_attr || pri_attr > tag_end) pri_attr = strstr(p, "pri='");
            if (pri_attr && pri_attr < tag_end) {
                pri = atoi(pri_attr + 5);
            }

            char blend_name[32] = {0};
            char *blend_attr = strstr(p, "blend=\"");
            char bquote = '"';
            if (!blend_attr || blend_attr > tag_end) {
                blend_attr = strstr(p, "blend='");
                bquote = '\'';
            }
            if (blend_attr && blend_attr < tag_end) {
                blend_attr += 7;
                char *end_b = strchr(blend_attr, bquote);
                if (end_b && end_b < tag_end) {
                    size_t blen = (size_t)(end_b - blend_attr);
                    if (blen >= sizeof(blend_name)) blen = sizeof(blend_name) - 1;
                    memcpy(blend_name, blend_attr, blen);
                    blend_name[blen] = 0;
                }
            }

            char when_expr[64] = {0};
            char *when_attr = strstr(p, "when=\"");
            char wquote = '"';
            if (!when_attr || when_attr > tag_end) {
                when_attr = strstr(p, "when='");
                wquote = '\'';
            }
            if (when_attr && when_attr < tag_end) {
                when_attr += 6;
                char *end_w = strchr(when_attr, wquote);
                if (end_w && end_w < tag_end) {
                    size_t wlen = (size_t)(end_w - when_attr);
                    if (wlen >= sizeof(when_expr)) wlen = sizeof(when_expr) - 1;
                    memcpy(when_expr, when_attr, wlen);
                    when_expr[wlen] = 0;
                }
            }

            if (pri >= 0 && blend_name[0] != 0 && g_num_blend_entries < MAX_BLEND_ENTRIES) {
                int bm = ZBL_ParseBlendName(blend_name);
                if (bm != ZBL_BLEND_NORMAL) {
                    SpriteBlendEntry *e = &g_blend_entries[g_num_blend_entries++];
                    snprintf(e->level_id, sizeof(e->level_id), "%s", cur_level);
                    snprintf(e->when_expr, sizeof(e->when_expr), "%s", when_expr);
                    e->pri = pri;
                    e->blend_mode = bm;
                }
            }
        }
    }

    free(buf);
}

typedef int (__cdecl *ZBL_MatchWhenActiveFn)(const char *when_expr);

static int zbl_default_when_match(const char *when_expr)
{
    if (!when_expr || !when_expr[0]) return 1;
    char buf[64];
    snprintf(buf, sizeof(buf), "%s", when_expr);
    int has_pos = 0, pos_ok = 0;
    char *p = buf;
    while (*p) {
        while (*p == ',' || *p == '|' || *p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *st = p;
        while (*p && *p != ',' && *p != '|') p++;
        if (*p) *p++ = '\0';
        size_t n = strlen(st);
        while (n > 0 && (st[n - 1] == ' ' || st[n - 1] == '\t')) st[--n] = '\0';
        if (!n) continue;
        int neg = (st[0] == '!');
        const char *v = neg ? st + 1 : st;
        while (*v == ' ' || *v == '\t') v++;
        int is_always = (*v == '\0' || _stricmp(v, "default") == 0 || _stricmp(v, "none") == 0 || _stricmp(v, "all") == 0);
        if (neg) {
            /* Without zumaextraskin.dll only base/default skin runs, so !skin always matches unless !always (ignored). */
            (void)is_always;
        } else {
            has_pos = 1;
            if (is_always) pos_ok = 1;
        }
    }
    return has_pos ? pos_ok : 1;
}

static int zbl_eval_when_expr(const char *when_expr)
{
    if (!when_expr || !when_expr[0]) return 1;
    static ZBL_MatchWhenActiveFn s_fn = NULL;
    static HMODULE s_last_mod = NULL;
    HMODULE hMod = GetModuleHandleA("zumaextraskin.dll");
    if (hMod) {
        if (hMod != s_last_mod) {
            s_last_mod = hMod;
            s_fn = (ZBL_MatchWhenActiveFn)(uintptr_t)GetProcAddress(hMod, "ZEV_MatchWhenForActiveLevel");
        }
        if (s_fn) return s_fn(when_expr);
    } else {
        s_last_mod = NULL;
        s_fn = NULL;
    }
    return zbl_default_when_match(when_expr);
}

static int get_blend_mode_for_pri(int pri)
{
    char active_id[64] = {0};
    get_active_level_id(active_id, sizeof(active_id));

    ensure_hw_cs();
    EnterCriticalSection(&g_hw_cs);
    parse_levels_xml_blends_locked();

    int found = ZBL_BLEND_NORMAL;
    if (active_id[0]) {
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < g_num_blend_entries; i++) {
                int has_when = (g_blend_entries[i].when_expr[0] != '\0');
                if ((pass == 0 && !has_when) || (pass == 1 && has_when)) continue;
                if (g_blend_entries[i].pri == pri && _stricmp(g_blend_entries[i].level_id, active_id) == 0) {
                    if (!has_when || zbl_eval_when_expr(g_blend_entries[i].when_expr)) {
                        found = g_blend_entries[i].blend_mode;
                        LeaveCriticalSection(&g_hw_cs);
                        return found;
                    }
                }
            }
        }
    }

    for (int i = 0; i < g_num_blend_entries; i++) {
        if (g_blend_entries[i].pri == pri && (!g_blend_entries[i].level_id[0] || !active_id[0])) {
            if (!g_blend_entries[i].when_expr[0] || zbl_eval_when_expr(g_blend_entries[i].when_expr)) {
                found = g_blend_entries[i].blend_mode;
                LeaveCriticalSection(&g_hw_cs);
                return found;
            }
        }
    }

    /* Safety fallback: if a blended overlay at this pri is drawn in HoleMgr even though its
     * active skin condition did not match, preserve the level's blend mode rather than
     * drawing an opaque solid overlay in ZBL_BLEND_NORMAL. */
    if (active_id[0]) {
        for (int i = 0; i < g_num_blend_entries; i++) {
            if (g_blend_entries[i].pri == pri && _stricmp(g_blend_entries[i].level_id, active_id) == 0) {
                found = g_blend_entries[i].blend_mode;
                LeaveCriticalSection(&g_hw_cs);
                return found;
            }
        }
    }

    LeaveCriticalSection(&g_hw_cs);
    return ZBL_BLEND_NORMAL;
}

/* ------------------------------ Pixel Blend Math (33 Affinity Modes) ------------------------------ */

static inline uint8_t clamp255(int v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (uint8_t)v;
}

static inline int lum(int r, int g, int b) {
    return (77 * r + 150 * g + 29 * b + 128) >> 8;
}

static inline int sat(int r, int g, int b) {
    int min = r < g ? (r < b ? r : b) : (g < b ? g : b);
    int max = r > g ? (r > b ? r : b) : (g > b ? g : b);
    return max - min;
}

static inline void clip_color(int *r, int *g, int *b) {
    int l = lum(*r, *g, *b);
    int n = *r < *g ? (*r < *b ? *r : *b) : (*g < *b ? *g : *b);
    int x = *r > *g ? (*r > *b ? *r : *b) : (*g > *b ? *g : *b);
    if (n < 0) {
        int denom = l - n;
        if (denom != 0) {
            *r = l + ((*r - l) * l) / denom;
            *g = l + ((*g - l) * l) / denom;
            *b = l + ((*b - l) * l) / denom;
        }
    }
    if (x > 255) {
        int denom = x - l;
        if (denom != 0) {
            *r = l + ((*r - l) * (255 - l)) / denom;
            *g = l + ((*g - l) * (255 - l)) / denom;
            *b = l + ((*b - l) * (255 - l)) / denom;
        }
    }
    *r = clamp255(*r);
    *g = clamp255(*g);
    *b = clamp255(*b);
}

static inline void set_lum(int *r, int *g, int *b, int l) {
    int d = l - lum(*r, *g, *b);
    *r += d; *g += d; *b += d;
    clip_color(r, g, b);
}

static inline void set_sat(int *r, int *g, int *b, int s) {
    int *cmin, *cmid, *cmax;
    if (*r <= *g) {
        if (*g <= *b)      { cmin = r; cmid = g; cmax = b; }
        else if (*r <= *b) { cmin = r; cmid = b; cmax = g; }
        else               { cmin = b; cmid = r; cmax = g; }
    } else {
        if (*r <= *b)      { cmin = g; cmid = r; cmax = b; }
        else if (*g <= *b) { cmin = g; cmid = b; cmax = r; }
        else               { cmin = b; cmid = g; cmax = r; }
    }
    if (*cmax > *cmin) {
        *cmid = ((*cmid - *cmin) * s) / (*cmax - *cmin);
        *cmax = s;
    } else {
        *cmid = *cmax = 0;
    }
    *cmin = 0;
}

static inline uint8_t div255_fast(int x) {
    int t = x + 128;
    return (uint8_t)((t + (t >> 8)) >> 8);
}

static inline uint8_t blend_channel(int mode, uint8_t d, uint8_t s) {
    switch (mode) {
        case ZBL_BLEND_NORMAL:        return s;
        case ZBL_BLEND_ADD:           return clamp255((int)d + s);
        case ZBL_BLEND_MULTIPLY:      return div255_fast((int)d * s);
        case ZBL_BLEND_SCREEN:        return (uint8_t)(255 - div255_fast((255 - (int)d) * (255 - s)));
        case ZBL_BLEND_DARKEN:        return (d < s) ? d : s;
        case ZBL_BLEND_LIGHTEN:       return (d > s) ? d : s;
        case ZBL_BLEND_COLOR_DODGE:   return (s >= 255) ? 255 : clamp255(((int)d * 255) / (255 - s));
        case ZBL_BLEND_COLOR_BURN:    return (s <= 0) ? 0 : (uint8_t)(255 - clamp255(((255 - (int)d) * 255) / s));
        case ZBL_BLEND_OVERLAY:
            if (d < 128) return clamp255(div255_fast(2 * (int)d * s));
            return (uint8_t)(255 - clamp255(div255_fast(2 * (255 - (int)d) * (255 - s))));
        case ZBL_BLEND_DIFFERENCE:    return (d > s) ? (d - s) : (s - d);
        case ZBL_BLEND_EXCLUSION:     return clamp255((int)d + s - div255_fast(2 * (int)d * s));
        case ZBL_BLEND_HARD_LIGHT:
            if (s < 128) return clamp255(div255_fast(2 * (int)d * s));
            return (uint8_t)(255 - clamp255(div255_fast(2 * (255 - (int)d) * (255 - s))));
        case ZBL_BLEND_SOFT_LIGHT: {
            int num = (255 - 2 * s) * (int)d * d + 510 * s * (int)d + 32512;
            return clamp255(num / 65025);
        }
        case ZBL_BLEND_LINEAR_BURN:   return clamp255((int)d + s - 255);
        case ZBL_BLEND_VIVID_LIGHT:
            if (s <= 128) return (s == 0) ? 0 : (uint8_t)(255 - clamp255(((255 - (int)d) * 255) / (2 * s)));
            return (s >= 255) ? 255 : clamp255(((int)d * 255) / (2 * (255 - s)));
        case ZBL_BLEND_LINEAR_LIGHT:  return clamp255((int)d + 2 * s - 255);
        case ZBL_BLEND_PIN_LIGHT:
            if (s <= 128) { int s2 = 2 * s; return (d < s2) ? d : (uint8_t)s2; }
            else          { int s2 = 2 * (s - 128); return (d > s2) ? d : (uint8_t)s2; }
        case ZBL_BLEND_HARD_MIX:      return ((int)d + s >= 255) ? 255 : 0;
        case ZBL_BLEND_SUBTRACT:      return (d > s) ? (d - s) : 0;
        case ZBL_BLEND_DIVIDE:        return (s == 0) ? 255 : clamp255(((int)d * 255) / s);
        case ZBL_BLEND_AVERAGE:       return (uint8_t)(((int)d + s) >> 1);
        case ZBL_BLEND_NEGATION:      return (uint8_t)(255 - abs(255 - (int)d - s));
        case ZBL_BLEND_REFLECT:       return (s >= 255) ? 255 : clamp255(((int)d * d) / (255 - s));
        case ZBL_BLEND_GLOW:          return (d >= 255) ? 255 : clamp255(((int)s * s) / (255 - d));
        case ZBL_BLEND_CONTRAST_NEGATE:
            return ((s > 128 && d < 128) || (s <= 128 && d >= 128)) ? (uint8_t)(255 - d) : d;
        case ZBL_BLEND_PIGMENT: {
            int inv_d = 255 - d;
            int inv_s = 255 - s;
            int mix = (int)sqrt((inv_d * inv_d + inv_s * inv_s) / 2.0);
            return (uint8_t)(255 - clamp255(mix));
        }
        default: return s;
    }
}

static inline uint32_t blend_pixel(int mode, uint32_t dst_px, uint32_t src_px) {
    uint8_t sa = (uint8_t)(src_px >> 24);
    if (sa == 0) return dst_px;

    uint8_t sr = (uint8_t)(src_px >> 16);
    uint8_t sg = (uint8_t)(src_px >> 8);
    uint8_t sb = (uint8_t)(src_px);

    uint8_t dr = (uint8_t)(dst_px >> 16);
    uint8_t dg = (uint8_t)(dst_px >> 8);
    uint8_t db = (uint8_t)(dst_px);
    uint8_t da = (uint8_t)(dst_px >> 24);

    if (mode == ZBL_BLEND_ERASE) {
        uint8_t out_a = div255_fast((int)da * (255 - sa));
        return (out_a << 24) | (dr << 16) | (dg << 8) | db;
    }

    uint8_t br, bg, bb;

    if (mode == ZBL_BLEND_DARKER_COLOR) {
        if (lum(sr, sg, sb) < lum(dr, dg, db)) { br = sr; bg = sg; bb = sb; }
        else                                   { br = dr; bg = dg; bb = db; }
    } else if (mode == ZBL_BLEND_LIGHTER_COLOR) {
        if (lum(sr, sg, sb) > lum(dr, dg, db)) { br = sr; bg = sg; bb = sb; }
        else                                   { br = dr; bg = dg; bb = db; }
    } else if (mode == ZBL_BLEND_HUE) {
        int tr = sr, tg = sg, tb = sb;
        set_sat(&tr, &tg, &tb, sat(dr, dg, db));
        set_lum(&tr, &tg, &tb, lum(dr, dg, db));
        br = (uint8_t)tr; bg = (uint8_t)tg; bb = (uint8_t)tb;
    } else if (mode == ZBL_BLEND_SATURATION) {
        int tr = dr, tg = dg, tb = db;
        set_sat(&tr, &tg, &tb, sat(sr, sg, sb));
        set_lum(&tr, &tg, &tb, lum(dr, dg, db));
        br = (uint8_t)tr; bg = (uint8_t)tg; bb = (uint8_t)tb;
    } else if (mode == ZBL_BLEND_COLOR) {
        if (sr == sg && sg == sb) {
            uint8_t ld = (uint8_t)lum(dr, dg, db);
            br = ld; bg = ld; bb = ld;
        } else {
            int tr = sr, tg = sg, tb = sb;
            set_lum(&tr, &tg, &tb, lum(dr, dg, db));
            br = (uint8_t)tr; bg = (uint8_t)tg; bb = (uint8_t)tb;
        }
    } else if (mode == ZBL_BLEND_LUMINOSITY) {
        int tr = dr, tg = dg, tb = db;
        set_lum(&tr, &tg, &tb, lum(sr, sg, sb));
        br = (uint8_t)tr; bg = (uint8_t)tg; bb = (uint8_t)tb;
    } else {
        br = blend_channel(mode, dr, sr);
        bg = blend_channel(mode, dg, sg);
        bb = blend_channel(mode, db, sb);
    }

    if (sa == 255) {
        return (da << 24) | (br << 16) | (bg << 8) | bb;
    }

    uint8_t inv_a = 255 - sa;
    uint8_t out_r = div255_fast((int)br * sa + (int)dr * inv_a);
    uint8_t out_g = div255_fast((int)bg * sa + (int)dg * inv_a);
    uint8_t out_b = div255_fast((int)bb * sa + (int)db * inv_a);

    return (da << 24) | (out_r << 16) | (out_g << 8) | out_b;
}

/* ------------------------------ D3D7 / DirectDraw Surface Support ------------------------------ */

typedef HRESULT (__stdcall *fSetRenderState)(void *dev, DWORD state, DWORD val);
typedef HRESULT (__stdcall *fSetTextureStageState)(void *dev, DWORD stage, DWORD state, DWORD val);
typedef HRESULT (__stdcall *fValidateDevice)(void *dev, DWORD *passes);
typedef HRESULT (__stdcall *fEndScene)(void *dev);
typedef HRESULT (__stdcall *fBeginScene)(void *dev);
typedef HRESULT (__stdcall *fGetRenderTarget)(void *dev, void **ppSurface);
typedef HRESULT (__stdcall *fSurfaceLock)(void *dds, RECT *rc, void *desc, DWORD flags, HANDLE hEvent);
typedef HRESULT (__stdcall *fSurfaceUnlock)(void *dds, RECT *rc);
typedef ULONG   (__stdcall *fRelease)(void *p);
typedef uint8_t (__attribute__((thiscall)) *fDDLockSurface)(void *self);
typedef uint8_t (__attribute__((thiscall)) *fDDUnlockSurface)(void *self);

#pragma pack(push, 4)
typedef struct {
    DWORD dwSize;
    DWORD dwFlags;
    DWORD dwFourCC;
    DWORD dwRGBBitCount;
    DWORD dwRBitMask;
    DWORD dwGBitMask;
    DWORD dwBBitMask;
    DWORD dwRGBAlphaBitMask;
} ZBL_DDPIXELFORMAT;

typedef struct {
    DWORD dwSize;
    DWORD dwFlags;
    DWORD dwHeight;
    DWORD dwWidth;
    LONG  lPitch;
    DWORD dwBackBufferCount;
    DWORD dwMipMapCount;
    DWORD dwAlphaBitDepth;
    DWORD dwReserved;
    void *lpSurface;
    DWORD dwCKDestOverlay[2];
    DWORD dwCKDestBlt[2];
    DWORD dwCKSrcOverlay[2];
    DWORD dwCKSrcBlt[2];
    ZBL_DDPIXELFORMAT ddpfPixelFormat;
    DWORD ddsCaps[4];
    DWORD dwTextureStage;
} ZBL_DDSURFACEDESC2;
#pragma pack(pop)

static inline HRESULT rs(void *dev, DWORD state, DWORD val) {
    if (!dev) return -1;
    fSetRenderState fn = ((fSetRenderState *)(*(void ***)dev))[20];
    return fn(dev, state, val);
}

static inline HRESULT tss(void *dev, DWORD stage, DWORD state, DWORD val) {
    if (!dev) return -1;
    fSetTextureStageState fn = ((fSetTextureStageState *)(*(void ***)dev))[37];
    return fn(dev, stage, state, val);
}

static inline HRESULT validate_device(void *dev, DWORD *passes) {
    if (!dev) return -1;
    fValidateDevice fn = ((fValidateDevice *)(*(void ***)dev))[38];
    return fn(dev, passes);
}

int ZBL_API ZBL_HwBlendHook(void *dev) {
    if (!s_hw_mode || !dev) return 0;

    DWORD src_val = 5, dst_val = 6;
    if (s_hw_mode == 2) {
        if (s_hw_mult_use_zero_srccolor) {
            src_val = 1; /* D3DBLEND_ZERO */
            dst_val = 3; /* D3DBLEND_SRCCOLOR */
        } else {
            src_val = 9; /* D3DBLEND_DESTCOLOR */
            dst_val = 1; /* D3DBLEND_ZERO */
        }
    } else if (s_hw_mode == 3) {
        src_val = 2; /* D3DBLEND_ONE */
        dst_val = 2; /* D3DBLEND_ONE */
    } else if (s_hw_mode == 4) {
        src_val = 2; /* D3DBLEND_ONE */
        dst_val = 4; /* D3DBLEND_INVSRCCOLOR */
    } else {
        return 0;
    }

    rs(dev, 19, src_val);
    rs(dev, 20, dst_val);

    if (s_hw_mode >= 2 && s_hw_mode <= 4 && !s_hw_validated[s_hw_mode]) {
        s_hw_validated[s_hw_mode] = 1;
        DWORD passes = 0;
        HRESULT hr = validate_device(dev, &passes);
        s_hw_supported[s_hw_mode] = (hr == 0) ? 1 : 0;
        logf_always("ZBL_HwBlendHook: mode=%d (%u,%u) dev=%p -> ValidateDevice hr=0x%08X passes=%u supported=%d",
                    s_hw_mode, (unsigned)src_val, (unsigned)dst_val, dev, (unsigned)hr, (unsigned)passes, s_hw_supported[s_hw_mode]);
        if (s_hw_mode == 2 && !s_hw_supported[2] && !s_hw_mult_use_zero_srccolor) {
            rs(dev, 19, 1); /* ZERO */
            rs(dev, 20, 3); /* SRCCOLOR */
            passes = 0;
            hr = validate_device(dev, &passes);
            if (hr == 0) {
                s_hw_mult_use_zero_srccolor = 1;
                s_hw_supported[2] = 1;
                logf_always("ZBL_HwBlendHook: mode=2 fallback (ZERO, SRCCOLOR) -> ValidateDevice OK!");
            } else {
                rs(dev, 19, src_val);
                rs(dev, 20, dst_val);
            }
        }
    }

    s_dev = dev;
    return 1;
}

static void *resolve_d3d_device(void *dst_img, void *dd_iface)
{
    void *dev = NULL;
    if (!zuma_abi_is_vc80() && dst_img && !IsBadReadPtr((char *)dst_img + 0x1C, sizeof(void *))) {
        dev = *(void **)((char *)dst_img + 0x1C);
    }
    if (!dev && dd_iface) {
        dev = zhu_ddiface_d3d_device(dd_iface);
    }
    if (!dev) {
        void **p_app = zhu_get_app_ptr(logf_);
        if (p_app && !IsBadReadPtr(p_app, sizeof(void *)) && *p_app) {
            dev = zhu_ddiface_d3d_device(zhu_app_dd_iface(*p_app));
        }
    }
    if (!dev && s_dev) dev = s_dev;
    return dev;
}

static inline void write_blended_row_pixels_16(uint16_t *dst_row, int col, uint32_t src_px, int mode, int is_565)
{
    if ((src_px >> 24) == 0) return;
    uint16_t d16 = dst_row[col];
    uint32_t d32;
    if (is_565) {
        uint32_t r = (d16 >> 11) & 0x1F; r = (r << 3) | (r >> 2);
        uint32_t g = (d16 >> 5)  & 0x3F; g = (g << 2) | (g >> 4);
        uint32_t b = (d16)       & 0x1F; b = (b << 3) | (b >> 2);
        d32 = 0xFF000000u | (r << 16) | (g << 8) | b;
    } else {
        uint32_t r = (d16 >> 10) & 0x1F; r = (r << 3) | (r >> 2);
        uint32_t g = (d16 >> 5)  & 0x1F; g = (g << 3) | (g >> 2);
        uint32_t b = (d16)       & 0x1F; b = (b << 3) | (b >> 2);
        d32 = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    uint32_t blended = blend_pixel(mode, d32, src_px);
    uint8_t br = (uint8_t)(blended >> 16);
    uint8_t bg = (uint8_t)(blended >> 8);
    uint8_t bb = (uint8_t)(blended);
    if (is_565) {
        dst_row[col] = (uint16_t)(((br >> 3) << 11) | ((bg >> 2) << 5) | (bb >> 3));
    } else {
        dst_row[col] = (uint16_t)(((br >> 3) << 10) | ((bg >> 3) << 5) | (bb >> 3));
    }
}

static void compute_clipped_dst_bounds(
    void *g, int dst_w, int dst_h,
    int dst_x, int dst_y, int dst_rw, int dst_rh,
    int *out_x1, int *out_y1, int *out_bw, int *out_bh)
{
    int trans_x = 0, trans_y = 0;
    zhu_gfx_trans_xy(g, &trans_x, &trans_y);
    int draw_x = dst_x + trans_x;
    int draw_y = dst_y + trans_y;

    const int *clip = zhu_gfx_clip_rect(g);
    int clip_x = clip[0];
    int clip_y = clip[1];
    int clip_w = clip[2];
    int clip_h = clip[3];

    int min_x = (clip_w > 0) ? clip_x : 0;
    int min_y = (clip_h > 0) ? clip_y : 0;
    int max_x = (clip_w > 0) ? (clip_x + clip_w) : dst_w;
    int max_y = (clip_h > 0) ? (clip_y + clip_h) : dst_h;
    if (min_x < 0) min_x = 0;
    if (min_y < 0) min_y = 0;
    if (max_x > dst_w) max_x = dst_w;
    if (max_y > dst_h) max_y = dst_h;

    int x1 = draw_x;
    int y1 = draw_y;
    int x2 = draw_x + dst_rw;
    int y2 = draw_y + dst_rh;

    if (x1 < min_x) x1 = min_x;
    if (y1 < min_y) y1 = min_y;
    if (x2 > max_x) x2 = max_x;
    if (y2 > max_y) y2 = max_y;

    *out_x1 = x1;
    *out_y1 = y1;
    *out_bw = x2 - x1;
    *out_bh = y2 - y1;
}

static int has_sse2_support(void)
{
    static int s_init = 0;
    static int s_has = 0;
    if (!s_init) {
        s_init = 1;
        s_has = IsProcessorFeaturePresent(PF_XMMI64_INSTRUCTIONS_AVAILABLE) ? 1 : 0;
    }
    return s_has;
}

static inline __attribute__((target("sse2"), always_inline)) __m128i sse2_div255_epu16(__m128i x, __m128i c128)
{
    __m128i t = _mm_add_epi16(x, c128);
    return _mm_srli_epi16(_mm_add_epi16(t, _mm_srli_epi16(t, 8)), 8);
}

static inline uint32_t scale_src_alpha(uint32_t src_px, int global_alpha)
{
    if (global_alpha >= 255) return src_px;
    uint8_t sa = (uint8_t)(src_px >> 24);
    if (sa == 0 || global_alpha <= 0) return 0;
    uint8_t eff_sa = div255_fast((int)sa * global_alpha);
    return ((uint32_t)eff_sa << 24) | (src_px & 0x00FFFFFFu);
}

static inline __attribute__((target("sse2"), always_inline)) __m128i sse2_alpha_mix_u8(
    __m128i d4, __m128i b4, __m128i s4, __m128i zero, __m128i c128, __m128i c255, __m128i mask_rgb)
{
    __m128i s_lo  = _mm_unpacklo_epi8(s4, zero);
    __m128i sa_lo = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_lo, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
    __m128i d_lo  = _mm_unpacklo_epi8(d4, zero);
    __m128i b_lo  = _mm_unpacklo_epi8(b4, zero);
    __m128i o_lo  = sse2_div255_epu16(_mm_add_epi16(_mm_mullo_epi16(b_lo, sa_lo), _mm_mullo_epi16(d_lo, _mm_sub_epi16(c255, sa_lo))), c128);

    __m128i s_hi  = _mm_unpackhi_epi8(s4, zero);
    __m128i sa_hi = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_hi, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
    __m128i d_hi  = _mm_unpackhi_epi8(d4, zero);
    __m128i b_hi  = _mm_unpackhi_epi8(b4, zero);
    __m128i o_hi  = sse2_div255_epu16(_mm_add_epi16(_mm_mullo_epi16(b_hi, sa_hi), _mm_mullo_epi16(d_hi, _mm_sub_epi16(c255, sa_hi))), c128);

    __m128i out4 = _mm_packus_epi16(o_lo, o_hi);
    return _mm_or_si128(_mm_and_si128(out4, mask_rgb), _mm_andnot_si128(mask_rgb, d4));
}

static inline __attribute__((target("sse2"), always_inline)) __m128i sse2_alpha_mix_u8_scaled(
    __m128i d4, __m128i b4, __m128i s4, __m128i zero, __m128i c128, __m128i c255, __m128i mask_rgb, __m128i ga16)
{
    __m128i s_lo  = _mm_unpacklo_epi8(s4, zero);
    __m128i sa_lo = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_lo, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
    sa_lo = sse2_div255_epu16(_mm_mullo_epi16(sa_lo, ga16), c128);
    __m128i d_lo  = _mm_unpacklo_epi8(d4, zero);
    __m128i b_lo  = _mm_unpacklo_epi8(b4, zero);
    __m128i o_lo  = sse2_div255_epu16(_mm_add_epi16(_mm_mullo_epi16(b_lo, sa_lo), _mm_mullo_epi16(d_lo, _mm_sub_epi16(c255, sa_lo))), c128);

    __m128i s_hi  = _mm_unpackhi_epi8(s4, zero);
    __m128i sa_hi = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_hi, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
    sa_hi = sse2_div255_epu16(_mm_mullo_epi16(sa_hi, ga16), c128);
    __m128i d_hi  = _mm_unpackhi_epi8(d4, zero);
    __m128i b_hi  = _mm_unpackhi_epi8(b4, zero);
    __m128i o_hi  = sse2_div255_epu16(_mm_add_epi16(_mm_mullo_epi16(b_hi, sa_hi), _mm_mullo_epi16(d_hi, _mm_sub_epi16(c255, sa_hi))), c128);

    __m128i out4 = _mm_packus_epi16(o_lo, o_hi);
    return _mm_or_si128(_mm_and_si128(out4, mask_rgb), _mm_andnot_si128(mask_rgb, d4));
}

static __attribute__((target("sse2"), noinline)) ZC_ALIGN_STACK void sse2_blend_row_hardlight(
    uint32_t *dst_row, const uint32_t *src_row, int blit_w, int global_alpha)
{
    const __m128i zero     = _mm_setzero_si128();
    const __m128i ff       = _mm_set1_epi8(-1);
    const __m128i c128     = _mm_set1_epi16(128);
    const __m128i c255     = _mm_set1_epi16(255);
    const __m128i mask_rgb = _mm_set1_epi32(0x00FFFFFF);
    const __m128i ga16     = _mm_set1_epi16((short)global_alpha);

    int col = 0;
    for (; col + 4 <= blit_w; col += 4) {
        __m128i s4 = _mm_loadu_si128((const __m128i *)(src_row + col));
        int m0 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, zero)) & 0x8888;
        if (m0 == 0x8888) continue;
        int m1 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, ff)) & 0x8888;

        __m128i d4    = _mm_loadu_si128((const __m128i *)(dst_row + col));
        __m128i gt127 = _mm_cmpgt_epi8(zero, s4);
        __m128i sf    = _mm_xor_si128(s4, gt127);
        __m128i df    = _mm_xor_si128(d4, gt127);

        __m128i lo = sse2_div255_epu16(_mm_mullo_epi16(_mm_unpacklo_epi8(df, zero), _mm_slli_epi16(_mm_unpacklo_epi8(sf, zero), 1)), c128);
        __m128i hi = sse2_div255_epu16(_mm_mullo_epi16(_mm_unpackhi_epi8(df, zero), _mm_slli_epi16(_mm_unpackhi_epi8(sf, zero), 1)), c128);
        __m128i b4 = _mm_xor_si128(_mm_packus_epi16(lo, hi), gt127);

        __m128i out4;
        if (global_alpha >= 255) {
            if ((m0 | m1) == 0x8888) {
                __m128i keep_rgb = (m1 == 0x8888) ? mask_rgb : _mm_srli_epi32(_mm_srai_epi32(s4, 31), 8);
                out4 = _mm_or_si128(_mm_and_si128(keep_rgb, b4), _mm_andnot_si128(keep_rgb, d4));
            } else {
                out4 = sse2_alpha_mix_u8(d4, b4, s4, zero, c128, c255, mask_rgb);
            }
        } else {
            out4 = sse2_alpha_mix_u8_scaled(d4, b4, s4, zero, c128, c255, mask_rgb, ga16);
        }
        _mm_storeu_si128((__m128i *)(dst_row + col), out4);
    }
    for (; col < blit_w; col++) {
        uint32_t sp = scale_src_alpha(src_row[col], global_alpha);
        if ((sp >> 24) != 0) dst_row[col] = blend_pixel(ZBL_BLEND_HARD_LIGHT, dst_row[col], sp);
    }
}

static __attribute__((target("sse2"), noinline)) ZC_ALIGN_STACK void sse2_blend_row_multiply(
    uint32_t *dst_row, const uint32_t *src_row, int blit_w, int global_alpha)
{
    const __m128i zero     = _mm_setzero_si128();
    const __m128i ff       = _mm_set1_epi8(-1);
    const __m128i c128     = _mm_set1_epi16(128);
    const __m128i c255     = _mm_set1_epi16(255);
    const __m128i mask_rgb = _mm_set1_epi32(0x00FFFFFF);
    const __m128i ga16     = _mm_set1_epi16((short)global_alpha);

    int col = 0;
    for (; col + 4 <= blit_w; col += 4) {
        __m128i s4 = _mm_loadu_si128((const __m128i *)(src_row + col));
        int m0 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, zero)) & 0x8888;
        if (m0 == 0x8888) continue;
        int m1 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, ff)) & 0x8888;

        __m128i d4 = _mm_loadu_si128((const __m128i *)(dst_row + col));
        __m128i lo = sse2_div255_epu16(_mm_mullo_epi16(_mm_unpacklo_epi8(d4, zero), _mm_unpacklo_epi8(s4, zero)), c128);
        __m128i hi = sse2_div255_epu16(_mm_mullo_epi16(_mm_unpackhi_epi8(d4, zero), _mm_unpackhi_epi8(s4, zero)), c128);
        __m128i b4 = _mm_packus_epi16(lo, hi);

        __m128i out4;
        if (global_alpha >= 255) {
            if ((m0 | m1) == 0x8888) {
                __m128i keep_rgb = (m1 == 0x8888) ? mask_rgb : _mm_srli_epi32(_mm_srai_epi32(s4, 31), 8);
                out4 = _mm_or_si128(_mm_and_si128(keep_rgb, b4), _mm_andnot_si128(keep_rgb, d4));
            } else {
                out4 = sse2_alpha_mix_u8(d4, b4, s4, zero, c128, c255, mask_rgb);
            }
        } else {
            out4 = sse2_alpha_mix_u8_scaled(d4, b4, s4, zero, c128, c255, mask_rgb, ga16);
        }
        _mm_storeu_si128((__m128i *)(dst_row + col), out4);
    }
    for (; col < blit_w; col++) {
        uint32_t sp = scale_src_alpha(src_row[col], global_alpha);
        if ((sp >> 24) != 0) dst_row[col] = blend_pixel(ZBL_BLEND_MULTIPLY, dst_row[col], sp);
    }
}

static __attribute__((target("sse2"), noinline)) ZC_ALIGN_STACK void sse2_blend_row_screen(
    uint32_t *dst_row, const uint32_t *src_row, int blit_w, int global_alpha)
{
    const __m128i zero     = _mm_setzero_si128();
    const __m128i ff       = _mm_set1_epi8(-1);
    const __m128i c128     = _mm_set1_epi16(128);
    const __m128i c255     = _mm_set1_epi16(255);
    const __m128i mask_rgb = _mm_set1_epi32(0x00FFFFFF);
    const __m128i ga16     = _mm_set1_epi16((short)global_alpha);

    int col = 0;
    for (; col + 4 <= blit_w; col += 4) {
        __m128i s4 = _mm_loadu_si128((const __m128i *)(src_row + col));
        int m0 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, zero)) & 0x8888;
        if (m0 == 0x8888) continue;
        int m1 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, ff)) & 0x8888;

        __m128i d4   = _mm_loadu_si128((const __m128i *)(dst_row + col));
        __m128i sinv = _mm_xor_si128(s4, ff);
        __m128i dinv = _mm_xor_si128(d4, ff);
        __m128i lo   = sse2_div255_epu16(_mm_mullo_epi16(_mm_unpacklo_epi8(dinv, zero), _mm_unpacklo_epi8(sinv, zero)), c128);
        __m128i hi   = sse2_div255_epu16(_mm_mullo_epi16(_mm_unpackhi_epi8(dinv, zero), _mm_unpackhi_epi8(sinv, zero)), c128);
        __m128i b4   = _mm_xor_si128(_mm_packus_epi16(lo, hi), ff);

        __m128i out4;
        if (global_alpha >= 255) {
            if ((m0 | m1) == 0x8888) {
                __m128i keep_rgb = (m1 == 0x8888) ? mask_rgb : _mm_srli_epi32(_mm_srai_epi32(s4, 31), 8);
                out4 = _mm_or_si128(_mm_and_si128(keep_rgb, b4), _mm_andnot_si128(keep_rgb, d4));
            } else {
                out4 = sse2_alpha_mix_u8(d4, b4, s4, zero, c128, c255, mask_rgb);
            }
        } else {
            out4 = sse2_alpha_mix_u8_scaled(d4, b4, s4, zero, c128, c255, mask_rgb, ga16);
        }
        _mm_storeu_si128((__m128i *)(dst_row + col), out4);
    }
    for (; col < blit_w; col++) {
        uint32_t sp = scale_src_alpha(src_row[col], global_alpha);
        if ((sp >> 24) != 0) dst_row[col] = blend_pixel(ZBL_BLEND_SCREEN, dst_row[col], sp);
    }
}

static inline __attribute__((target("sse2"), always_inline)) __m128i sse2_lum4_color(
    __m128i px4, __m128i zero, __m128i w_lum, __m128i c128_32)
{
    __m128i p_lo = _mm_madd_epi16(_mm_unpacklo_epi8(px4, zero), w_lum);
    __m128i p_hi = _mm_madd_epi16(_mm_unpackhi_epi8(px4, zero), w_lum);
    __m128i s_lo = _mm_add_epi32(p_lo, _mm_shuffle_epi32(p_lo, _MM_SHUFFLE(2, 3, 0, 1)));
    __m128i s_hi = _mm_add_epi32(p_hi, _mm_shuffle_epi32(p_hi, _MM_SHUFFLE(2, 3, 0, 1)));
    __m128i sum32 = (__m128i)_mm_shuffle_ps((__m128)s_lo, (__m128)s_hi, _MM_SHUFFLE(2, 0, 2, 0));
    return _mm_srli_epi32(_mm_add_epi32(sum32, c128_32), 8);
}

static __attribute__((target("sse2"), noinline)) ZC_ALIGN_STACK void sse2_blend_row_color(
    uint32_t *dst_row, const uint32_t *src_row, int blit_w, int global_alpha)
{
    const __m128i zero       = _mm_setzero_si128();
    const __m128i ff         = _mm_set1_epi8(-1);
    const __m128i c128       = _mm_set1_epi16(128);
    const __m128i c128_32    = _mm_set1_epi32(128);
    const __m128i c255       = _mm_set1_epi16(255);
    const __m128i mask_rgb   = _mm_set1_epi32(0x00FFFFFF);
    const __m128i mask_rg    = _mm_set1_epi32(0x0000FFFF);
    const __m128i mask_rgb16 = _mm_setr_epi16(-1, -1, -1, 0, -1, -1, -1, 0);
    const __m128i w_lum      = _mm_setr_epi16(29, 150, 77, 0, 29, 150, 77, 0);
    const __m128i ga16       = _mm_set1_epi16((short)global_alpha);

    int col = 0;
    for (; col + 4 <= blit_w; col += 4) {
        __m128i s4 = _mm_loadu_si128((const __m128i *)(src_row + col));
        int m0 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, zero)) & 0x8888;
        if (m0 == 0x8888) continue;
        int m1 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, ff)) & 0x8888;

        __m128i d4 = _mm_loadu_si128((const __m128i *)(dst_row + col));
        __m128i ld = sse2_lum4_color(d4, zero, w_lum, c128_32);

        __m128i b4;
        __m128i achrom = _mm_and_si128(_mm_xor_si128(s4, _mm_srli_epi32(s4, 8)), mask_rg);
        if (_mm_movemask_epi8(_mm_cmpeq_epi32(achrom, zero)) == 0xFFFF) {
            b4 = _mm_or_si128(_mm_or_si128(ld, _mm_slli_epi32(ld, 8)), _mm_slli_epi32(ld, 16));
        } else {
            __m128i ls      = sse2_lum4_color(s4, zero, w_lum, c128_32);
            __m128i d_lum32 = _mm_sub_epi32(ld, ls);
            __m128i d16     = _mm_packs_epi32(d_lum32, d_lum32);
            __m128i drep    = _mm_unpacklo_epi16(d16, d16);
            __m128i d_lo    = _mm_and_si128(_mm_unpacklo_epi32(drep, drep), mask_rgb16);
            __m128i d_hi    = _mm_and_si128(_mm_unpackhi_epi32(drep, drep), mask_rgb16);
            __m128i s_rgb   = _mm_and_si128(s4, mask_rgb);
            __m128i t_lo    = _mm_add_epi16(_mm_unpacklo_epi8(s_rgb, zero), d_lo);
            __m128i t_hi    = _mm_add_epi16(_mm_unpackhi_epi8(s_rgb, zero), d_hi);
            __m128i oob     = _mm_or_si128(
                _mm_or_si128(_mm_cmpgt_epi16(zero, t_lo), _mm_cmpgt_epi16(t_lo, c255)),
                _mm_or_si128(_mm_cmpgt_epi16(zero, t_hi), _mm_cmpgt_epi16(t_hi, c255)));
            if (_mm_movemask_epi8(oob) != 0) {
                for (int k = 0; k < 4; k++) {
                    uint32_t sp = scale_src_alpha(src_row[col + k], global_alpha);
                    if ((sp >> 24) != 0) dst_row[col + k] = blend_pixel(ZBL_BLEND_COLOR, dst_row[col + k], sp);
                }
                continue;
            }
            b4 = _mm_packus_epi16(t_lo, t_hi);
        }

        __m128i out4;
        if (global_alpha >= 255) {
            if ((m0 | m1) == 0x8888) {
                __m128i keep_rgb = (m1 == 0x8888) ? mask_rgb : _mm_srli_epi32(_mm_srai_epi32(s4, 31), 8);
                out4 = _mm_or_si128(_mm_and_si128(keep_rgb, b4), _mm_andnot_si128(keep_rgb, d4));
            } else {
                out4 = sse2_alpha_mix_u8(d4, b4, s4, zero, c128, c255, mask_rgb);
            }
        } else {
            out4 = sse2_alpha_mix_u8_scaled(d4, b4, s4, zero, c128, c255, mask_rgb, ga16);
        }
        _mm_storeu_si128((__m128i *)(dst_row + col), out4);
    }
    for (; col < blit_w; col++) {
        uint32_t sp = scale_src_alpha(src_row[col], global_alpha);
        if ((sp >> 24) != 0) dst_row[col] = blend_pixel(ZBL_BLEND_COLOR, dst_row[col], sp);
    }
}

static __attribute__((target("sse2"))) ZC_ALIGN_STACK void sse2_blend_rect_32_fast(
    uint8_t *surf_ptr, LONG pitch, const uint32_t *src_bits, int img_w,
    int x1, int y1, int blit_w, int blit_h, int src_start_x, int src_start_y, int mode, int global_alpha)
{
    if (mode == ZBL_BLEND_HARD_LIGHT) {
        for (int row = 0; row < blit_h; row++) {
            uint32_t *dst_row = (uint32_t *)(surf_ptr + (y1 + row) * pitch) + x1;
            const uint32_t *src_row = src_bits + (size_t)(src_start_y + row) * img_w + src_start_x;
            sse2_blend_row_hardlight(dst_row, src_row, blit_w, global_alpha);
        }
    } else if (mode == ZBL_BLEND_COLOR) {
        for (int row = 0; row < blit_h; row++) {
            uint32_t *dst_row = (uint32_t *)(surf_ptr + (y1 + row) * pitch) + x1;
            const uint32_t *src_row = src_bits + (size_t)(src_start_y + row) * img_w + src_start_x;
            sse2_blend_row_color(dst_row, src_row, blit_w, global_alpha);
        }
    } else if (mode == ZBL_BLEND_MULTIPLY) {
        for (int row = 0; row < blit_h; row++) {
            uint32_t *dst_row = (uint32_t *)(surf_ptr + (y1 + row) * pitch) + x1;
            const uint32_t *src_row = src_bits + (size_t)(src_start_y + row) * img_w + src_start_x;
            sse2_blend_row_multiply(dst_row, src_row, blit_w, global_alpha);
        }
    } else {
        for (int row = 0; row < blit_h; row++) {
            uint32_t *dst_row = (uint32_t *)(surf_ptr + (y1 + row) * pitch) + x1;
            const uint32_t *src_row = src_bits + (size_t)(src_start_y + row) * img_w + src_start_x;
            sse2_blend_row_screen(dst_row, src_row, blit_w, global_alpha);
        }
    }
}

__declspec(dllexport) __attribute__((noinline, regparm(3))) int ZBL_BlendRectToSurfacePixels(
    uint8_t *surf_ptr, LONG pitch, int bpp, int is_565, int surf_w, int surf_h,
    const uint32_t *src_bits, int img_w, int img_h,
    int draw_x, int draw_y, int dst_rw, int dst_rh,
    int src_x, int src_y, int src_rw, int src_rh,
    int x1, int y1, int blit_w, int blit_h, int mode)
{
    int global_alpha = 255 - ((mode >> 8) & 0xFF);
    mode &= 0xFF;
    if (global_alpha <= 0) return 1;

    if (!surf_ptr || pitch <= 0) return 0;
    if (x1 + blit_w > surf_w) blit_w = surf_w - x1;
    if (y1 + blit_h > surf_h) blit_h = surf_h - y1;
    if (blit_w <= 0 || blit_h <= 0) return 1;

    int one_to_one = (dst_rw == src_rw && dst_rh == src_rh);
    int src_start_x = src_x + (x1 - draw_x);
    int src_start_y = src_y + (y1 - draw_y);

    if (one_to_one) {
        if (src_start_x < 0) { x1 -= src_start_x; blit_w += src_start_x; src_start_x = 0; }
        if (src_start_y < 0) { y1 -= src_start_y; blit_h += src_start_y; src_start_y = 0; }
        if (src_start_x + blit_w > img_w) blit_w = img_w - src_start_x;
        if (src_start_y + blit_h > img_h) blit_h = img_h - src_start_y;
        if (blit_w <= 0 || blit_h <= 0) return 1;
    }

    if (bpp == 32) {
        if (one_to_one) {
            if ((mode == ZBL_BLEND_HARD_LIGHT || mode == ZBL_BLEND_MULTIPLY ||
                 mode == ZBL_BLEND_SCREEN || mode == ZBL_BLEND_COLOR) &&
                has_sse2_support()) {
                sse2_blend_rect_32_fast(surf_ptr, pitch, src_bits, img_w, x1, y1, blit_w, blit_h, src_start_x, src_start_y, mode, global_alpha);
                return 1;
            }
            for (int row = 0; row < blit_h; row++) {
                uint32_t *dst_row = (uint32_t *)(surf_ptr + (y1 + row) * pitch) + x1;
                const uint32_t *src_row = src_bits + (size_t)(src_start_y + row) * img_w + src_start_x;
                int col = 0;
                for (; col + 4 <= blit_w; ) {
                    if (((src_row[col] | src_row[col + 1] | src_row[col + 2] | src_row[col + 3]) & 0xFF000000u) == 0) {
                        col += 4;
                        continue;
                    }
                    for (int k = 0; k < 4; k++, col++) {
                        uint32_t sp = scale_src_alpha(src_row[col], global_alpha);
                        if ((sp >> 24) != 0) dst_row[col] = blend_pixel(mode, dst_row[col], sp);
                    }
                }
                for (; col < blit_w; col++) {
                    uint32_t sp = scale_src_alpha(src_row[col], global_alpha);
                    if ((sp >> 24) != 0) dst_row[col] = blend_pixel(mode, dst_row[col], sp);
                }
            }
        } else {
            for (int row = 0; row < blit_h; row++) {
                int sy = src_y + ((y1 + row - draw_y) * src_rh) / dst_rh;
                if (sy < 0) sy = 0;
                if (sy >= img_h) sy = img_h - 1;
                uint32_t *dst_row = (uint32_t *)(surf_ptr + (y1 + row) * pitch) + x1;
                const uint32_t *src_row = src_bits + (size_t)sy * img_w;
                for (int col = 0; col < blit_w; col++) {
                    int sx = src_x + ((x1 + col - draw_x) * src_rw) / dst_rw;
                    if (sx < 0) sx = 0;
                    if (sx >= img_w) sx = img_w - 1;
                    uint32_t sp = scale_src_alpha(src_row[sx], global_alpha);
                    dst_row[col] = blend_pixel(mode, dst_row[col], sp);
                }
            }
        }
        return 1;
    } else if (bpp == 16) {
        if (one_to_one) {
            for (int row = 0; row < blit_h; row++) {
                uint16_t *dst_row = (uint16_t *)(surf_ptr + (y1 + row) * pitch) + x1;
                const uint32_t *src_row = src_bits + (size_t)(src_start_y + row) * img_w + src_start_x;
                for (int col = 0; col < blit_w; col++) {
                    write_blended_row_pixels_16(dst_row, col, scale_src_alpha(src_row[col], global_alpha), mode, is_565);
                }
            }
        } else {
            for (int row = 0; row < blit_h; row++) {
                int sy = src_y + ((y1 + row - draw_y) * src_rh) / dst_rh;
                if (sy < 0) sy = 0;
                if (sy >= img_h) sy = img_h - 1;
                uint16_t *dst_row = (uint16_t *)(surf_ptr + (y1 + row) * pitch) + x1;
                const uint32_t *src_row = src_bits + (size_t)sy * img_w;
                for (int col = 0; col < blit_w; col++) {
                    int sx = src_x + ((x1 + col - draw_x) * src_rw) / dst_rw;
                    if (sx < 0) sx = 0;
                    if (sx >= img_w) sx = img_w - 1;
                    write_blended_row_pixels_16(dst_row, col, scale_src_alpha(src_row[sx], global_alpha), mode, is_565);
                }
            }
        }
        return 1;
    }

    return 0;
}

static int blend_to_dd_surface_rect(
    void *dst_img, void *img, const uint32_t *src_bits, void *g,
    int dst_x, int dst_y, int dst_rw, int dst_rh,
    int src_x, int src_y, int src_rw, int src_rh, int mode)
{
    if (!dst_img || !img || !src_bits || !g) return 0;

    int vc80 = zuma_abi_is_vc80();
    int img_w = zhu_img_width(img);
    int img_h = zhu_img_height(img);
    int dst_w = zhu_img_width(dst_img);
    int dst_h = zhu_img_height(dst_img);
    if (img_w <= 0 || img_h <= 0 || dst_w <= 0 || dst_h <= 0 || dst_rw <= 0 || dst_rh <= 0 || src_rw <= 0 || src_rh <= 0) {
        return 1;
    }

    int trans_x = 0, trans_y = 0;
    zhu_gfx_trans_xy(g, &trans_x, &trans_y);
    int draw_x = dst_x + trans_x;
    int draw_y = dst_y + trans_y;

    int x1 = 0, y1 = 0, blit_w = 0, blit_h = 0;
    compute_clipped_dst_bounds(g, dst_w, dst_h, dst_x, dst_y, dst_rw, dst_rh, &x1, &y1, &blit_w, &blit_h);
    if (blit_w <= 0 || blit_h <= 0) return 1;

    void *dd_iface = zhu_ddimg_iface(dst_img);
    int is_3d = zhu_ddiface_is_3d(dd_iface);

    if (!is_3d) {
        void **dd_vt = *(void ***)dst_img;
        size_t lock_slot = vc80 ? 47u : 34u;
        size_t unlock_slot = vc80 ? 48u : 35u;
        if (!dd_vt || IsBadReadPtr(dd_vt, (unlock_slot + 1u) * sizeof(void *))) return 0;
        fDDLockSurface pfnDDLock = (fDDLockSurface)dd_vt[lock_slot];
        fDDUnlockSurface pfnDDUnlock = (fDDUnlockSurface)dd_vt[unlock_slot];
        if (!pfnDDLock || !pfnDDUnlock || !pfnDDLock(dst_img)) return 0;

        ZBL_DDSURFACEDESC2 *desc = (ZBL_DDSURFACEDESC2 *)((char *)dst_img + (vc80 ? 0x80 : 0x54));
        int ok = ZBL_BlendRectToSurfacePixels(
            (uint8_t *)desc->lpSurface, desc->lPitch, (int)desc->ddpfPixelFormat.dwRGBBitCount,
            (desc->ddpfPixelFormat.dwGBitMask == 0x07E0), (int)desc->dwWidth, (int)desc->dwHeight,
            src_bits, img_w, img_h,
            draw_x, draw_y, dst_rw, dst_rh, src_x, src_y, src_rw, src_rh,
            x1, y1, blit_w, blit_h, mode);
        pfnDDUnlock(dst_img);
        return ok;
    }

    void *dds = zhu_ddimg_surface(dst_img);
    void *dev = resolve_d3d_device(dst_img, dd_iface);
    void *rt = NULL;
    HRESULT hr_rt = -1;
    if (dev && !IsBadReadPtr(dev, 40)) {
        fGetRenderTarget pfnGetRenderTarget = ((fGetRenderTarget *)(*(void ***)dev))[9];
        if (pfnGetRenderTarget && !IsBadCodePtr((FARPROC)pfnGetRenderTarget)) {
            hr_rt = pfnGetRenderTarget(dev, &rt);
        }
    }
    void *target_dds = (hr_rt == 0 && rt) ? rt : dds;
    if (!target_dds) return 0;

    fEndScene pfnEndScene = dev ? ((fEndScene *)(*(void ***)dev))[6] : NULL;
    fBeginScene pfnBeginScene = dev ? ((fBeginScene *)(*(void ***)dev))[5] : NULL;
    if (pfnEndScene) pfnEndScene(dev);

    ZBL_DDSURFACEDESC2 desc3d;
    memset(&desc3d, 0, sizeof(desc3d));
    desc3d.dwSize = sizeof(desc3d);

    fSurfaceLock pfnLock = ((fSurfaceLock *)(*(void ***)target_dds))[25];
    fSurfaceUnlock pfnUnlock = ((fSurfaceUnlock *)(*(void ***)target_dds))[32];

    HRESULT hr_lock = pfnLock(target_dds, NULL, &desc3d, 1, NULL);
    if ((hr_lock != 0 || !desc3d.lpSurface) && sizeof(desc3d) != 0x6C) {
        memset(&desc3d, 0, sizeof(desc3d));
        desc3d.dwSize = 0x6C;
        hr_lock = pfnLock(target_dds, NULL, &desc3d, 1, NULL);
    }
    if (hr_lock != 0 || !desc3d.lpSurface) {
        if (rt) ((fRelease)(*(void ***)rt)[2])(rt);
        if (pfnBeginScene) pfnBeginScene(dev);
        return 0;
    }

    int ok = 1;
    if ((int)desc3d.ddpfPixelFormat.dwRGBBitCount == 32 &&
        dst_rw == src_rw && dst_rh == src_rh &&
        x1 >= 0 && y1 >= 0 && blit_w > 0 && blit_w <= 2048 && blit_h > 0 &&
        (x1 + blit_w) <= (int)desc3d.dwWidth &&
        (y1 + blit_h) <= (int)desc3d.dwHeight &&
        desc3d.lPitch >= (LONG)((x1 + blit_w) * 4)) {
        static uint32_t s_vram_strip[4 * 2048];
        for (int strip_y = 0; strip_y < blit_h; strip_y += 4) {
            int sh = (blit_h - strip_y < 4) ? (blit_h - strip_y) : 4;
            size_t row_bytes = (size_t)blit_w * 4u;
            for (int r = 0; r < sh; r++) {
                const uint8_t *vrow = (const uint8_t *)desc3d.lpSurface + (size_t)(y1 + strip_y + r) * (size_t)desc3d.lPitch + (size_t)x1 * 4u;
                memcpy(s_vram_strip + (size_t)r * (size_t)blit_w, vrow, row_bytes);
            }
            if (!ZBL_BlendRectToSurfacePixels(
                    (uint8_t *)s_vram_strip, (LONG)row_bytes, 32, 0, blit_w, sh,
                    src_bits, img_w, img_h,
                    draw_x - x1, draw_y - (y1 + strip_y), dst_rw, dst_rh,
                    src_x, src_y, src_rw, src_rh, 0, 0, blit_w, sh, mode)) {
                ok = 0;
                break;
            }
            for (int r = 0; r < sh; r++) {
                uint8_t *vrow = (uint8_t *)desc3d.lpSurface + (size_t)(y1 + strip_y + r) * (size_t)desc3d.lPitch + (size_t)x1 * 4u;
                memcpy(vrow, s_vram_strip + (size_t)r * (size_t)blit_w, row_bytes);
            }
        }
    } else {
        ok = ZBL_BlendRectToSurfacePixels(
            (uint8_t *)desc3d.lpSurface, desc3d.lPitch, (int)desc3d.ddpfPixelFormat.dwRGBBitCount,
            (desc3d.ddpfPixelFormat.dwGBitMask == 0x07E0), (int)desc3d.dwWidth, (int)desc3d.dwHeight,
            src_bits, img_w, img_h,
            draw_x, draw_y, dst_rw, dst_rh, src_x, src_y, src_rw, src_rh,
            x1, y1, blit_w, blit_h, mode);
    }

    pfnUnlock(target_dds, NULL);
    if (rt) ((fRelease)(*(void ***)rt)[2])(rt);
    if (pfnBeginScene) pfnBeginScene(dev);
    return ok;
}

static void blend_to_mem_image_rect(
    void *dst_img, uint32_t *dst_bits, void *img, const uint32_t *src_bits, void *g,
    int dst_x, int dst_y, int dst_rw, int dst_rh,
    int src_x, int src_y, int src_rw, int src_rh, int mode)
{
    int img_w = zhu_img_width(img);
    int img_h = zhu_img_height(img);
    int dst_w = zhu_img_width(dst_img);
    int dst_h = zhu_img_height(dst_img);
    if (img_w <= 0 || img_h <= 0 || dst_w <= 0 || dst_h <= 0 || dst_rw <= 0 || dst_rh <= 0 || src_rw <= 0 || src_rh <= 0) return;

    if (IsBadReadPtr(src_bits, sizeof(uint32_t)) ||
        IsBadReadPtr(src_bits + (size_t)img_w * img_h - 1, sizeof(uint32_t)) ||
        IsBadWritePtr(dst_bits, sizeof(uint32_t)) ||
        IsBadWritePtr(dst_bits + (size_t)dst_w * dst_h - 1, sizeof(uint32_t))) {
        return;
    }

    int trans_x = 0, trans_y = 0;
    zhu_gfx_trans_xy(g, &trans_x, &trans_y);
    int draw_x = dst_x + trans_x;
    int draw_y = dst_y + trans_y;

    int x0 = 0, y0 = 0, bw = 0, bh = 0;
    compute_clipped_dst_bounds(g, dst_w, dst_h, dst_x, dst_y, dst_rw, dst_rh, &x0, &y0, &bw, &bh);
    if (bw <= 0 || bh <= 0) return;

    ZBL_BlendRectToSurfacePixels(
        (uint8_t *)dst_bits, (LONG)(dst_w * 4), 32, 0, dst_w, dst_h,
        src_bits, img_w, img_h,
        draw_x, draw_y, dst_rw, dst_rh, src_x, src_y, src_rw, src_rh,
        x0, y0, bw, bh, mode);

    zhu_img_bits_changed(dst_img);
}

/* ------------------------------ GPU Hardware Blend Acceleration (D3D7) ------------------------------ */

#define MAX_HW_CACHE 3

typedef struct HwBlendCacheSlot {
    void     *src_img;
    void     *dd_iface;
    void     *hw_img_M;
    void     *hw_img_A;
    int       w;
    int       h;
    int       last_mode;
    int       last_has_add;
    int       last_global_alpha;
    int       in_use;
    int       pending_evict;
    uint32_t  last_bits_changed;
    uint32_t  last_used_seq;
} HwBlendCacheSlot;

static HwBlendCacheSlot g_hw_cache[MAX_HW_CACHE];
static uint32_t         g_hw_seq = 0;
static ZHU_Hook         s_hk_dd_dtor;

#define MAX_DEFERRED_DESTROY 128
static void *g_hw_deferred[MAX_DEFERRED_DESTROY];
static int   g_hw_deferred_cnt = 0;
static volatile DWORD s_hw_render_tid = 0;
static __thread int   t_in_hw_draw = 0;

static uint8_t s_hl_M[256][256];
static uint8_t s_hl_A[256][256];
static uint8_t s_mul_M[256][256];
static uint8_t s_premul[256][256];
static int     s_luts_init = 0;

static void init_hw_luts(void)
{
    if (s_luts_init) return;
    s_luts_init = 1;
    for (int sa = 0; sa < 256; sa++) {
        int inv_a = 255 - sa;
        for (int s = 0; s < 256; s++) {
            int m_hl, a_hl;
            if (s < 128) {
                m_hl = (inv_a * 255 + sa * (s * 2) + 127) / 255;
                a_hl = 0;
            } else {
                m_hl = (inv_a * 255 + sa * (2 * (255 - s)) + 127) / 255;
                a_hl = (sa * (2 * s - 255) + 127) / 255;
            }
            if (m_hl > 255) m_hl = 255;
            if (a_hl > 255) a_hl = 255;
            s_hl_M[sa][s] = (uint8_t)m_hl;
            s_hl_A[sa][s] = (uint8_t)a_hl;

            int m_mul = (inv_a * 255 + sa * s + 127) / 255;
            if (m_mul > 255) m_mul = 255;
            s_mul_M[sa][s] = (uint8_t)m_mul;

            int pm = (sa * s + 127) / 255;
            if (pm > 255) pm = 255;
            s_premul[sa][s] = (uint8_t)pm;
        }
    }
}

static void *create_managed_dd_image(void *dd_iface, int w, int h)
{
    ZBL_NewFn fnNew = (ZBL_NewFn)(uintptr_t)zhu_get_operator_new(logf_);
    ZBL_DDImgCtorFn fnCtor = (ZBL_DDImgCtorFn)(uintptr_t)zhu_get_ddimage_ctor(logf_);
    if (!fnNew || !fnCtor || !dd_iface || w <= 0 || h <= 0) return NULL;

    void *mem = fnNew(0xC0);
    if (!mem) return NULL;
    void *dd = fnCtor(mem, dd_iface);
    if (!dd) return NULL;

    void **vt = *(void ***)dd;
    size_t create_slot = zuma_abi_is_vc80() ? 30u : 21u;
    if (!vt || IsBadReadPtr(vt, (create_slot + 1u) * sizeof(void *))) return NULL;
    ZBL_DDImgCreateFn fnCreate = (ZBL_DDImgCreateFn)vt[create_slot]; /* DDImage::Create(w, h) */
    if (!fnCreate || IsBadCodePtr((FARPROC)(uintptr_t)fnCreate)) return NULL;
    fnCreate(dd, w, h);

    if (!zhu_img_get_bits(dd)) {
        ZBL_DDImgScalarDtorFn fnDtor = (ZBL_DDImgScalarDtorFn)vt[0];
        if (fnDtor && !IsBadCodePtr((FARPROC)(uintptr_t)fnDtor)) fnDtor(dd, 1);
        return NULL;
    }
    return dd;
}

static void destroy_managed_dd_image(void *dd)
{
    if (!dd || IsBadReadPtr(dd, sizeof(void *))) return;
    void **vt = *(void ***)dd;
    if (!vt || IsBadReadPtr(vt, sizeof(void *))) return;
    ZBL_DDImgScalarDtorFn fnDtor = (ZBL_DDImgScalarDtorFn)vt[0];
    if (fnDtor && !IsBadCodePtr((FARPROC)(uintptr_t)fnDtor)) {
        fnDtor(dd, 1);
    }
}

static void enqueue_deferred_destroy_locked(void *dd)
{
    if (!dd) return;
    for (int i = 0; i < g_hw_deferred_cnt; i++) {
        if (g_hw_deferred[i] == dd) return;
    }
    if (g_hw_deferred_cnt < MAX_DEFERRED_DESTROY) {
        g_hw_deferred[g_hw_deferred_cnt++] = dd;
    }
}

static void flush_deferred_destroys(int force_any_thread)
{
    if (!g_hw_cs_init || t_in_hw_draw > 0) return;
    if (!force_any_thread) {
        DWORD rtid = s_hw_render_tid;
        if (rtid != 0 && GetCurrentThreadId() != rtid) return;
    }
    void *batch[MAX_DEFERRED_DESTROY];
    int cnt = 0;
    EnterCriticalSection(&g_hw_cs);
    if (g_hw_deferred_cnt > 0) {
        cnt = g_hw_deferred_cnt;
        if (cnt > MAX_DEFERRED_DESTROY) cnt = MAX_DEFERRED_DESTROY;
        memcpy(batch, g_hw_deferred, (size_t)cnt * sizeof(void *));
        g_hw_deferred_cnt = 0;
    }
    LeaveCriticalSection(&g_hw_cs);
    for (int i = 0; i < cnt; i++) {
        if (batch[i]) destroy_managed_dd_image(batch[i]);
    }
}

static __attribute__((target("sse2"))) ZC_ALIGN_STACK int populate_hw_hardlight_sse2(
    uint32_t *dst_m, uint32_t *dst_a, const uint32_t *src, size_t n, int global_alpha)
{
    const __m128i zero   = _mm_setzero_si128();
    const __m128i ff     = _mm_set1_epi8(-1);
    const __m128i mask_a = _mm_set1_epi32((int)0xFF000000u);
    const uint8_t *m255  = s_hl_M[255];
    const uint8_t *a255  = s_hl_A[255];
    __m128i acc_add      = zero;
    uint32_t scalar_add  = 0;
    uint8_t eff_a[256];
    if (global_alpha < 255) {
        eff_a[0] = 0;
        for (int s = 1; s < 256; s++) eff_a[s] = div255_fast(s * global_alpha);
    }

    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        __m128i s4 = _mm_loadu_si128((const __m128i *)(src + i));
        int m0 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, zero)) & 0x8888;
        if (m0 == 0x8888) {
            _mm_storeu_si128((__m128i *)(dst_m + i), ff);
            _mm_storeu_si128((__m128i *)(dst_a + i), mask_a);
            continue;
        }
        int m1 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, ff)) & 0x8888;
        if (global_alpha >= 255 && (m0 | m1) == 0x8888) {
            __m128i gt127 = _mm_cmpgt_epi8(zero, s4);
            __m128i sf    = _mm_xor_si128(s4, gt127);
            __m128i m4    = _mm_or_si128(_mm_add_epi8(sf, sf), mask_a);
            __m128i a_rgb = _mm_andnot_si128(mask_a, _mm_and_si128(_mm_xor_si128(m4, ff), gt127));
            __m128i a4    = _mm_or_si128(a_rgb, mask_a);
            if (m1 != 0x8888) {
                __m128i keep = _mm_srai_epi32(s4, 31);
                m4    = _mm_or_si128(_mm_and_si128(keep, m4), _mm_andnot_si128(keep, ff));
                a_rgb = _mm_and_si128(keep, a_rgb);
                a4    = _mm_or_si128(a_rgb, mask_a);
            }
            acc_add = _mm_or_si128(acc_add, a_rgb);
            _mm_storeu_si128((__m128i *)(dst_m + i), m4);
            _mm_storeu_si128((__m128i *)(dst_a + i), a4);
        } else {
            for (size_t k = 0; k < 4; k++) {
                uint32_t p = src[i + k];
                uint32_t sa = p >> 24;
                uint32_t eff = (global_alpha >= 255) ? sa : eff_a[sa];
                if (eff == 0) {
                    dst_m[i + k] = 0xFFFFFFFFu;
                    dst_a[i + k] = 0xFF000000u;
                } else if (eff == 255) {
                    uint32_t r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
                    uint32_t av = ((uint32_t)a255[r] << 16) | ((uint32_t)a255[g] << 8) | a255[b];
                    dst_m[i + k] = 0xFF000000u | ((uint32_t)m255[r] << 16) | ((uint32_t)m255[g] << 8) | m255[b];
                    dst_a[i + k] = 0xFF000000u | av;
                    scalar_add |= av;
                } else {
                    const uint8_t *ms = s_hl_M[eff], *as = s_hl_A[eff];
                    uint32_t r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
                    uint32_t av = ((uint32_t)as[r] << 16) | ((uint32_t)as[g] << 8) | as[b];
                    dst_m[i + k] = 0xFF000000u | ((uint32_t)ms[r] << 16) | ((uint32_t)ms[g] << 8) | ms[b];
                    dst_a[i + k] = 0xFF000000u | av;
                    scalar_add |= av;
                }
            }
        }
    }
    for (; i < n; i++) {
        uint32_t p = src[i], sa = p >> 24;
        uint32_t eff = (global_alpha >= 255) ? sa : eff_a[sa];
        if (eff == 0) {
            dst_m[i] = 0xFFFFFFFFu;
            dst_a[i] = 0xFF000000u;
        } else {
            const uint8_t *ms = s_hl_M[eff], *as = s_hl_A[eff];
            uint32_t r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
            uint32_t av = ((uint32_t)as[r] << 16) | ((uint32_t)as[g] << 8) | as[b];
            dst_m[i] = 0xFF000000u | ((uint32_t)ms[r] << 16) | ((uint32_t)ms[g] << 8) | ms[b];
            dst_a[i] = 0xFF000000u | av;
            scalar_add |= av;
        }
    }
    if (scalar_add) return 1;
    return (_mm_movemask_epi8(_mm_cmpeq_epi8(acc_add, zero)) != 0xFFFF);
}

static int populate_hw_hardlight(uint32_t *dst_m, uint32_t *dst_a, const uint32_t *src, size_t n, int global_alpha)
{
    if (has_sse2_support()) return populate_hw_hardlight_sse2(dst_m, dst_a, src, n, global_alpha);
    const uint8_t *m255 = s_hl_M[255];
    const uint8_t *a255 = s_hl_A[255];
    uint8_t eff_a[256];
    if (global_alpha < 255) {
        eff_a[0] = 0;
        for (int s = 1; s < 256; s++) eff_a[s] = div255_fast(s * global_alpha);
    }
    uint32_t any_add = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t p = src[i];
        uint32_t sa = p >> 24;
        uint32_t eff = (global_alpha >= 255) ? sa : eff_a[sa];
        if (eff == 0) {
            dst_m[i] = 0xFFFFFFFFu;
            dst_a[i] = 0xFF000000u;
        } else if (eff == 255) {
            uint32_t r = (p >> 16) & 0xFF;
            uint32_t g = (p >>  8) & 0xFF;
            uint32_t b =  p        & 0xFF;
            uint32_t av = ((uint32_t)a255[r] << 16) | ((uint32_t)a255[g] << 8) | a255[b];
            dst_m[i] = 0xFF000000u | ((uint32_t)m255[r] << 16) | ((uint32_t)m255[g] << 8) | m255[b];
            dst_a[i] = 0xFF000000u | av;
            any_add |= av;
        } else {
            const uint8_t *ms = s_hl_M[eff];
            const uint8_t *as = s_hl_A[eff];
            uint32_t r = (p >> 16) & 0xFF;
            uint32_t g = (p >>  8) & 0xFF;
            uint32_t b =  p        & 0xFF;
            uint32_t av = ((uint32_t)as[r] << 16) | ((uint32_t)as[g] << 8) | as[b];
            dst_m[i] = 0xFF000000u | ((uint32_t)ms[r] << 16) | ((uint32_t)ms[g] << 8) | ms[b];
            dst_a[i] = 0xFF000000u | av;
            any_add |= av;
        }
    }
    return any_add != 0;
}

static __attribute__((target("sse2"))) ZC_ALIGN_STACK void populate_hw_single_sse2(
    uint32_t *dst, const uint32_t *src, size_t n, uint32_t a0_val, const uint8_t lut[256][256], int global_alpha)
{
    const __m128i zero   = _mm_setzero_si128();
    const __m128i ff     = _mm_set1_epi8(-1);
    const __m128i v_a0   = _mm_set1_epi32((int)a0_val);
    const __m128i c128   = _mm_set1_epi16(128);
    const __m128i c255   = _mm_set1_epi16(255);
    const __m128i mask_a = _mm_set1_epi32((int)0xFF000000u);
    const __m128i ga16   = _mm_set1_epi16((short)global_alpha);
    const int is_screen  = (a0_val == 0xFF000000u);

    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        __m128i s4 = _mm_loadu_si128((const __m128i *)(src + i));
        int m0 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, zero)) & 0x8888;
        if (m0 == 0x8888) {
            _mm_storeu_si128((__m128i *)(dst + i), v_a0);
            continue;
        }
        int m1 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, ff)) & 0x8888;
        if (global_alpha >= 255 && (m0 | m1) == 0x8888) {
            __m128i keep = (m1 == 0x8888) ? ff : _mm_srai_epi32(s4, 31);
            _mm_storeu_si128((__m128i *)(dst + i), _mm_or_si128(_mm_and_si128(keep, s4), _mm_andnot_si128(keep, v_a0)));
        } else {
            __m128i s_lo  = _mm_unpacklo_epi8(s4, zero);
            __m128i sa_lo = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_lo, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
            __m128i s_hi  = _mm_unpackhi_epi8(s4, zero);
            __m128i sa_hi = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_hi, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
            if (global_alpha < 255) {
                sa_lo = sse2_div255_epu16(_mm_mullo_epi16(sa_lo, ga16), c128);
                sa_hi = sse2_div255_epu16(_mm_mullo_epi16(sa_hi, ga16), c128);
            }
            __m128i o_lo, o_hi;
            if (is_screen) {
                o_lo = sse2_div255_epu16(_mm_mullo_epi16(s_lo, sa_lo), c128);
                o_hi = sse2_div255_epu16(_mm_mullo_epi16(s_hi, sa_hi), c128);
            } else {
                __m128i inv_lo = _mm_sub_epi16(c255, sa_lo);
                __m128i inv_hi = _mm_sub_epi16(c255, sa_hi);
                o_lo = sse2_div255_epu16(_mm_add_epi16(_mm_mullo_epi16(inv_lo, c255), _mm_mullo_epi16(s_lo, sa_lo)), c128);
                o_hi = sse2_div255_epu16(_mm_add_epi16(_mm_mullo_epi16(inv_hi, c255), _mm_mullo_epi16(s_hi, sa_hi)), c128);
            }
            _mm_storeu_si128((__m128i *)(dst + i), _mm_or_si128(_mm_packus_epi16(o_lo, o_hi), mask_a));
        }
    }
    for (; i < n; i++) {
        uint32_t p = src[i], sa = p >> 24;
        uint32_t eff = (global_alpha >= 255) ? sa : ((sa == 0) ? 0u : (uint32_t)div255_fast((int)sa * global_alpha));
        if (eff == 0) dst[i] = a0_val;
        else if (eff == 255) dst[i] = p;
        else {
            const uint8_t *t = lut[eff];
            dst[i] = 0xFF000000u | ((uint32_t)t[(p >> 16) & 0xFF] << 16) | ((uint32_t)t[(p >> 8) & 0xFF] << 8) | t[p & 0xFF];
        }
    }
}

static void populate_hw_multiply(uint32_t *dst_m, const uint32_t *src, size_t n, int global_alpha)
{
    if (has_sse2_support()) { populate_hw_single_sse2(dst_m, src, n, 0xFFFFFFFFu, s_mul_M, global_alpha); return; }
    uint8_t eff_a[256];
    if (global_alpha < 255) {
        eff_a[0] = 0;
        for (int s = 1; s < 256; s++) eff_a[s] = div255_fast(s * global_alpha);
    }
    for (size_t i = 0; i < n; i++) {
        uint32_t p = src[i];
        uint32_t sa = p >> 24;
        uint32_t eff = (global_alpha >= 255) ? sa : eff_a[sa];
        if (eff == 0) {
            dst_m[i] = 0xFFFFFFFFu;
        } else if (eff == 255) {
            dst_m[i] = p;
        } else {
            const uint8_t *ms = s_mul_M[eff];
            dst_m[i] = 0xFF000000u |
                       ((uint32_t)ms[(p >> 16) & 0xFF] << 16) |
                       ((uint32_t)ms[(p >>  8) & 0xFF] <<  8) |
                       ms[p & 0xFF];
        }
    }
}

static void populate_hw_screen(uint32_t *dst_p, const uint32_t *src, size_t n, int global_alpha)
{
    if (has_sse2_support()) { populate_hw_single_sse2(dst_p, src, n, 0xFF000000u, s_premul, global_alpha); return; }
    uint8_t eff_a[256];
    if (global_alpha < 255) {
        eff_a[0] = 0;
        for (int s = 1; s < 256; s++) eff_a[s] = div255_fast(s * global_alpha);
    }
    for (size_t i = 0; i < n; i++) {
        uint32_t p = src[i];
        uint32_t sa = p >> 24;
        uint32_t eff = (global_alpha >= 255) ? sa : eff_a[sa];
        if (eff == 0) {
            dst_p[i] = 0xFF000000u;
        } else if (eff == 255) {
            dst_p[i] = p;
        } else {
            const uint8_t *ps = s_premul[eff];
            dst_p[i] = 0xFF000000u |
                       ((uint32_t)ps[(p >> 16) & 0xFF] << 16) |
                       ((uint32_t)ps[(p >>  8) & 0xFF] <<  8) |
                       ps[p & 0xFF];
        }
    }
}

static void invoke_dd_draw_form(void *g, void *draw_img, int x, int y, const ZBL_Rect *dst_r, const ZBL_Rect *src_r)
{
    if (dst_r && g_draw_dst_src_fn) {
        ZBL_Rect sr = src_r ? *src_r : (ZBL_Rect){ 0, 0, zhu_img_width(draw_img), zhu_img_height(draw_img) };
        ((ZBL_DrawImgDstSrcFn)g_draw_dst_src_fn)(g, draw_img, dst_r, &sr);
    } else if (!dst_r && src_r && g_draw_src_fn) {
        ((ZBL_DrawImgSrcFn)g_draw_src_fn)(g, draw_img, x, y, src_r);
    } else if (g_sites.draw_image) {
        ((ZBL_DrawImgFn)(uintptr_t)g_sites.draw_image)(g, draw_img, x, y);
    }
}

static int is_hw_accel_mode(int mode)
{
    if (mode == ZBL_BLEND_HARD_LIGHT) return s_hw_supported[2] && s_hw_supported[3];
    if (mode == ZBL_BLEND_MULTIPLY)   return s_hw_supported[2];
    if (mode == ZBL_BLEND_SCREEN)     return s_hw_supported[4];
    return 0;
}

static int try_hw_blend_draw(
    void *g, void *dst_img, void *img,
    int x, int y, const ZBL_Rect *dst_r, const ZBL_Rect *src_r, int mode, int global_alpha)
{
    static int s_hw_path_logged = 0;
    if (!is_hw_accel_mode(mode) || !g || !dst_img || !img) {
        if (!s_hw_path_logged && (mode == ZBL_BLEND_HARD_LIGHT || mode == ZBL_BLEND_MULTIPLY || mode == ZBL_BLEND_SCREEN)) {
            s_hw_path_logged = 1;
            logf_("try_hw_blend_draw skip: mode=%d supported=%d g=%p dst=%p img=%p", mode, is_hw_accel_mode(mode), g, dst_img, img);
        }
        return 0;
    }

    void *dd_iface = zhu_ddimg_iface(dst_img);
    int is_3d = zhu_ddiface_is_3d(dd_iface);
    if (!is_3d) {
        if (!s_hw_path_logged) {
            s_hw_path_logged = 1;
            logf_("try_hw_blend_draw skip: is_3d=0 dd_iface=%p mode=%d", dd_iface, mode);
        }
        return 0;
    }

    /* Require native D3D7 draw function for requested geometry */
    if (dst_r && !g_draw_dst_src_fn) return 0;
    if (!dst_r && src_r && !g_draw_src_fn) return 0;
    if (!dst_r && !src_r && !g_sites.draw_image) return 0;

    if (s_hw_render_tid == 0) s_hw_render_tid = GetCurrentThreadId();
    flush_deferred_destroys(0);

    int img_w = zhu_img_width(img);
    int img_h = zhu_img_height(img);
    if (img_w <= 0 || img_h <= 0) return 0;

    const uint32_t *src_bits = zhu_img_get_bits(img);
    if (!src_bits) return 0;
    uint32_t cur_bc = zhu_memimg_bits_changed_count(img);

    ensure_hw_cs();
    init_hw_luts();

    void *use_m = NULL, *use_a = NULL;
    int need_rebuild = 0;
    int pinned_slot = -1;

    EnterCriticalSection(&g_hw_cs);
    int slot_idx = -1;
    for (int i = 0; i < MAX_HW_CACHE; i++) {
        if (g_hw_cache[i].src_img == img && !g_hw_cache[i].pending_evict) { slot_idx = i; break; }
    }
    if (slot_idx < 0) {
        for (int i = 0; i < MAX_HW_CACHE; i++) {
            if (!g_hw_cache[i].src_img && g_hw_cache[i].in_use == 0) { slot_idx = i; break; }
        }
    }
    if (slot_idx < 0) {
        uint32_t best_seq = 0xFFFFFFFFu;
        for (int i = 0; i < MAX_HW_CACHE; i++) {
            if (g_hw_cache[i].in_use == 0 && g_hw_cache[i].last_used_seq < best_seq) {
                best_seq = g_hw_cache[i].last_used_seq;
                slot_idx = i;
            }
        }
    }
    if (slot_idx < 0) {
        LeaveCriticalSection(&g_hw_cs);
        return 0;
    }

    HwBlendCacheSlot *sl = &g_hw_cache[slot_idx];
    if (sl->src_img != img || sl->dd_iface != dd_iface || sl->w != img_w || sl->h != img_h || sl->pending_evict) {
        enqueue_deferred_destroy_locked(sl->hw_img_M);
        enqueue_deferred_destroy_locked(sl->hw_img_A);
        memset(sl, 0, sizeof(*sl));
        sl->src_img = img;
        sl->dd_iface = dd_iface;
        sl->w = img_w;
        sl->h = img_h;
        need_rebuild = 1;
    } else if (!sl->hw_img_M || (mode == ZBL_BLEND_HARD_LIGHT && !sl->hw_img_A) ||
               sl->last_mode != mode || sl->last_bits_changed != cur_bc || sl->last_global_alpha != global_alpha) {
        need_rebuild = 1;
    }

    if (need_rebuild && !sl->hw_img_M) {
        sl->hw_img_M = create_managed_dd_image(dd_iface, img_w, img_h);
    }
    if (need_rebuild && mode == ZBL_BLEND_HARD_LIGHT && !sl->hw_img_A) {
        sl->hw_img_A = create_managed_dd_image(dd_iface, img_w, img_h);
    }

    use_m = sl->hw_img_M;
    use_a = sl->hw_img_A;
    int dirty = (sl->last_mode != mode || sl->last_bits_changed != cur_bc || sl->last_global_alpha != global_alpha || need_rebuild);
    if (use_m && (mode != ZBL_BLEND_HARD_LIGHT || use_a)) {
        if (dirty) {
            uint32_t *m_bits = zhu_img_get_bits(use_m);
            uint32_t *a_bits = (mode == ZBL_BLEND_HARD_LIGHT) ? zhu_img_get_bits(use_a) : NULL;
            if (m_bits && (mode != ZBL_BLEND_HARD_LIGHT || a_bits)) {
                size_t npix = (size_t)img_w * (size_t)img_h;
                if (mode == ZBL_BLEND_HARD_LIGHT) {
                    sl->last_has_add = populate_hw_hardlight(m_bits, a_bits, src_bits, npix, global_alpha);
                    zhu_img_bits_changed(use_m);
                    if (sl->last_has_add) zhu_img_bits_changed(use_a);
                } else if (mode == ZBL_BLEND_MULTIPLY) {
                    sl->last_has_add = 0;
                    populate_hw_multiply(m_bits, src_bits, npix, global_alpha);
                    zhu_img_bits_changed(use_m);
                } else if (mode == ZBL_BLEND_SCREEN) {
                    sl->last_has_add = 0;
                    populate_hw_screen(m_bits, src_bits, npix, global_alpha);
                    zhu_img_bits_changed(use_m);
                }
                sl->last_mode = mode;
                sl->last_bits_changed = cur_bc;
                sl->last_global_alpha = global_alpha;
            } else {
                use_m = NULL;
            }
        }
        if (use_m) {
            sl->in_use++;
            pinned_slot = slot_idx;
        }
        sl->last_used_seq = ++g_hw_seq;
    } else {
        use_m = NULL;
    }
    int has_add = (use_m && sl) ? sl->last_has_add : 1;
    LeaveCriticalSection(&g_hw_cs);

    flush_deferred_destroys(0);

    if (!use_m) {
        if (!s_hw_path_logged) {
            s_hw_path_logged = 1;
            logf_("try_hw_blend_draw skip: use_m=NULL mode=%d (%dx%d) fnNew=%p fnCtor=%p",
                  mode, img_w, img_h, zhu_get_operator_new(NULL), zhu_get_ddimage_ctor(NULL));
        }
        return 0;
    }
    if (!s_hw_path_logged) {
        s_hw_path_logged = 1;
        logf_("try_hw_blend_draw ACTIVE: mode=%d (%dx%d) dst=%p src=%p use_m=%p use_a=%p",
              mode, img_w, img_h, dst_img, img, use_m, use_a);
    }

    uint8_t saved_colorize = *(uint8_t *)((uint8_t *)g + 0x48);
    *(uint8_t *)((uint8_t *)g + 0x48) = 0;

    t_in_hw_draw++;
    if (mode == ZBL_BLEND_HARD_LIGHT) {
        s_hw_mode = 2; /* Pass 1: Multiply (DST * M) */
        invoke_dd_draw_form(g, use_m, x, y, dst_r, src_r);
        if (has_add && s_hw_supported[3]) {
            s_hw_mode = 3; /* Pass 2: Add (+ A) */
            invoke_dd_draw_form(g, use_a, x, y, dst_r, src_r);
        }
    } else if (mode == ZBL_BLEND_MULTIPLY) {
        s_hw_mode = 2;
        invoke_dd_draw_form(g, use_m, x, y, dst_r, src_r);
    } else if (mode == ZBL_BLEND_SCREEN) {
        s_hw_mode = 4;
        invoke_dd_draw_form(g, use_m, x, y, dst_r, src_r);
    }
    t_in_hw_draw--;

    s_hw_mode = 0;
    *(uint8_t *)((uint8_t *)g + 0x48) = saved_colorize;
    if (s_dev) {
        rs(s_dev, 19, 5); /* restore D3DBLEND_SRCALPHA */
        rs(s_dev, 20, 6); /* restore D3DBLEND_INVSRCALPHA */
    }

    if (pinned_slot >= 0) {
        EnterCriticalSection(&g_hw_cs);
        HwBlendCacheSlot *psl = &g_hw_cache[pinned_slot];
        if (psl->in_use > 0) psl->in_use--;
        if (psl->in_use == 0 && psl->pending_evict) {
            enqueue_deferred_destroy_locked(psl->hw_img_M);
            enqueue_deferred_destroy_locked(psl->hw_img_A);
            memset(psl, 0, sizeof(*psl));
        }
        LeaveCriticalSection(&g_hw_cs);
        flush_deferred_destroys(0);
    }
    return is_hw_accel_mode(mode);
}

static void evict_hw_cache_for_image(void *img)
{
    if (!img || !g_hw_cs_init) return;
    EnterCriticalSection(&g_hw_cs);
    for (int i = 0; i < MAX_HW_CACHE; i++) {
        if (g_hw_cache[i].src_img == img || img == (void *)(uintptr_t)-1) {
            if (g_hw_cache[i].in_use > 0) {
                g_hw_cache[i].pending_evict = 1;
            } else {
                enqueue_deferred_destroy_locked(g_hw_cache[i].hw_img_M);
                enqueue_deferred_destroy_locked(g_hw_cache[i].hw_img_A);
                memset(&g_hw_cache[i], 0, sizeof(g_hw_cache[i]));
            }
        }
    }
    LeaveCriticalSection(&g_hw_cs);
    flush_deferred_destroys(0);
}

static void __attribute__((thiscall)) hk_DDImageDtor(void *self)
{
    if (self) evict_hw_cache_for_image(self);
    ZBL_DDImgDtorFn orig = (ZBL_DDImgDtorFn)(uintptr_t)s_hk_dd_dtor.trampoline;
    if (orig) orig(self);
}

/* ------------------------------ Public Exports ------------------------------ */

int ZBL_API ZBL_IsActive(void)
{
    return 1;
}

void ZBL_API ZBL_Init(const ZBL_Sites *sites)
{
    if (sites) {
        if (sites->draw_image)    g_sites.draw_image    = sites->draw_image;
        if (sites->set_draw_mode) g_sites.set_draw_mode = sites->set_draw_mode;
    }
    ensure_sites_resolved();
}

void ZBL_API ZBL_ResetLevelCache(void)
{
    ensure_hw_cs();
    s_level_log_count = 0;
    s_level_blend_logged = 0;
    memset(s_level_blend_counts, 0, sizeof(s_level_blend_counts));
    EnterCriticalSection(&g_hw_cs);
    g_blend_parsed = 0;
    LeaveCriticalSection(&g_hw_cs);
}

static int get_graphics_alpha(const void *g)
{
    if (!g || IsBadReadPtr(g, 0x49)) return 255;
    if (*(const uint8_t *)((const uint8_t *)g + 0x48) == 0) return 255;
    int a = zhu_gfx_color_ptr(g)[3];
    if (a < 0) return 0;
    if (a > 255) return 255;
    return a;
}

void ZBL_API ZBL_BlendImage(void *g, void *img, int x, int y, int blend_mode)
{
    if (!g || !img) return;
    int global_alpha = get_graphics_alpha(g);
    if (global_alpha <= 0) return;

    ensure_sites_resolved();
    notify_webp_drawn(img);
    if (blend_mode < 0 || blend_mode > ZBL_BLEND_MAX) blend_mode = ZBL_BLEND_NORMAL;

    if (blend_mode == ZBL_BLEND_NORMAL && g_sites.draw_image) {
        ((ZBL_DrawImgFn)(uintptr_t)g_sites.draw_image)(g, img, x, y);
        return;
    }

    if (blend_mode == ZBL_BLEND_ADD && g_sites.draw_image && g_sites.set_draw_mode) {
        int prev = *(int *)((uint8_t *)g + 0x44);
        ((ZBL_SetModeFn)(uintptr_t)g_sites.set_draw_mode)(g, 1);
        ((ZBL_DrawImgFn)(uintptr_t)g_sites.draw_image)(g, img, x, y);
        ((ZBL_SetModeFn)(uintptr_t)g_sites.set_draw_mode)(g, prev);
        return;
    }

    void *dst_img = *(void **)((uint8_t *)g + 4);
    int img_w = zhu_img_width(img);
    int img_h = zhu_img_height(img);
    if (!dst_img || img_w <= 0 || img_h <= 0) {
        if (g_sites.draw_image) ((ZBL_DrawImgFn)(uintptr_t)g_sites.draw_image)(g, img, x, y);
        return;
    }

    int dst_is_dd = zhu_is_ddimage(dst_img, logf_);
    if (dst_is_dd && try_hw_blend_draw(g, dst_img, img, x, y, NULL, NULL, blend_mode, global_alpha)) {
        return;
    }

    uint32_t *src_bits = zhu_img_get_bits(img);
    uint32_t *dst_bits = (!dst_is_dd) ? zhu_img_get_bits(dst_img) : NULL;
    int packed_mode = blend_mode | ((255 - global_alpha) << 8);

    if (!dst_is_dd && dst_bits && src_bits) {
        blend_to_mem_image_rect(dst_img, dst_bits, img, src_bits, g, x, y, img_w, img_h, 0, 0, img_w, img_h, packed_mode);
        return;
    }

    if (dst_is_dd && src_bits) {
        if (blend_to_dd_surface_rect(dst_img, img, src_bits, g, x, y, img_w, img_h, 0, 0, img_w, img_h, packed_mode)) {
            return;
        }
    }

    if (g_sites.draw_image) ((ZBL_DrawImgFn)(uintptr_t)g_sites.draw_image)(g, img, x, y);
}

void ZBL_API ZBL_BlendImageRect(void *g, void *img, const ZBL_Rect *dst_rect, const ZBL_Rect *src_rect, int blend_mode)
{
    if (!g || !img) return;
    int global_alpha = get_graphics_alpha(g);
    if (global_alpha <= 0) return;

    ensure_sites_resolved();
    notify_webp_drawn(img);
    if (blend_mode < 0 || blend_mode > ZBL_BLEND_MAX) blend_mode = ZBL_BLEND_NORMAL;

    int img_w = zhu_img_width(img);
    int img_h = zhu_img_height(img);
    ZBL_Rect sr = src_rect ? *src_rect : (ZBL_Rect){ 0, 0, img_w, img_h };
    ZBL_Rect dr = dst_rect ? *dst_rect : (ZBL_Rect){ 0, 0, sr.w, sr.h };

    if (blend_mode == ZBL_BLEND_NORMAL) {
        if (dst_rect && g_draw_dst_src_fn) {
            ((ZBL_DrawImgDstSrcFn)g_draw_dst_src_fn)(g, img, &dr, &sr);
            return;
        } else if (!dst_rect && src_rect && g_draw_src_fn) {
            ((ZBL_DrawImgSrcFn)g_draw_src_fn)(g, img, dr.x, dr.y, &sr);
            return;
        } else if (g_sites.draw_image) {
            ((ZBL_DrawImgFn)(uintptr_t)g_sites.draw_image)(g, img, dr.x, dr.y);
            return;
        }
    }

    if (blend_mode == ZBL_BLEND_ADD && g_sites.set_draw_mode) {
        int prev = *(int *)((uint8_t *)g + 0x44);
        ((ZBL_SetModeFn)(uintptr_t)g_sites.set_draw_mode)(g, 1);
        if (dst_rect && g_draw_dst_src_fn) {
            ((ZBL_DrawImgDstSrcFn)g_draw_dst_src_fn)(g, img, &dr, &sr);
            ((ZBL_SetModeFn)(uintptr_t)g_sites.set_draw_mode)(g, prev);
            return;
        } else if (!dst_rect && src_rect && g_draw_src_fn) {
            ((ZBL_DrawImgSrcFn)g_draw_src_fn)(g, img, dr.x, dr.y, &sr);
            ((ZBL_SetModeFn)(uintptr_t)g_sites.set_draw_mode)(g, prev);
            return;
        }
        ((ZBL_SetModeFn)(uintptr_t)g_sites.set_draw_mode)(g, prev);
    }

    void *dst_img = *(void **)((uint8_t *)g + 4);
    if (dst_img && img_w > 0 && img_h > 0) {
        int dst_is_dd = zhu_is_ddimage(dst_img, logf_);
        if (dst_is_dd && try_hw_blend_draw(g, dst_img, img, dr.x, dr.y, dst_rect ? &dr : NULL, src_rect ? &sr : NULL, blend_mode, global_alpha)) {
            return;
        }
        uint32_t *src_bits = zhu_img_get_bits(img);
        uint32_t *dst_bits = (!dst_is_dd) ? zhu_img_get_bits(dst_img) : NULL;
        int packed_mode = blend_mode | ((255 - global_alpha) << 8);

        if (!dst_is_dd && dst_bits && src_bits) {
            blend_to_mem_image_rect(dst_img, dst_bits, img, src_bits, g,
                                    dr.x, dr.y, dr.w, dr.h,
                                    sr.x, sr.y, sr.w, sr.h, packed_mode);
            return;
        }
        if (dst_is_dd && src_bits) {
            if (blend_to_dd_surface_rect(dst_img, img, src_bits, g,
                                         dr.x, dr.y, dr.w, dr.h,
                                         sr.x, sr.y, sr.w, sr.h, packed_mode)) {
                return;
            }
        }
    }

    if (dst_rect && g_draw_dst_src_fn) {
        ((ZBL_DrawImgDstSrcFn)g_draw_dst_src_fn)(g, img, &dr, &sr);
    } else if (!dst_rect && src_rect && g_draw_src_fn) {
        ((ZBL_DrawImgSrcFn)g_draw_src_fn)(g, img, dr.x, dr.y, &sr);
    } else if (g_sites.draw_image) {
        ((ZBL_DrawImgFn)(uintptr_t)g_sites.draw_image)(g, img, dr.x, dr.y);
    }
}

static int node_blend(const void *node) {
    if (!node || IsBadReadPtr(node, 0x18)) return ZBL_BLEND_NORMAL;
    uint32_t v = *(const uint32_t *)((const uint8_t *)node + 0x14);
    if ((v >> 24) != 0x5A) return ZBL_BLEND_NORMAL;
    int pri = (int)(v & 0xFFFF);
    int mode = get_blend_mode_for_pri(pri);
    if (mode < 0 || mode > ZBL_BLEND_MAX) mode = ZBL_BLEND_NORMAL;
    s_level_blend_counts[mode]++;
    if (!s_level_blend_logged && s_level_log_count < 45) {
        s_level_blend_logged = 1;
        logf_("LevelBlendStats: active mode=%d for pri=%d", mode, pri);
    }
    return mode;
}

void ZBL_API ZBL_DrawNode(void *node, void *g, void *img, int x, int y)
{
    if (!g || !img) return;
    ensure_sites_resolved();

    int blend_mode = node_blend(node);
    if (blend_mode == ZBL_BLEND_NORMAL || blend_mode == ZBL_BLEND_ADD) {
        /* Zuma Graphics::DrawImage call triggers active overlay hooks automatically */
        ZBL_BlendImage(g, img, x, y, blend_mode);
        return;
    }

    ZBL_BlendImage(g, img, x, y, blend_mode);

    /* Ensure attached overlays also draw on top of non-Normal blended Cutouts/Sprites */
    HMODULE hOv = GetModuleHandleA("zumaoverlay.dll");
    if (hOv) {
        ZOV_DrawAttachedFn fnOv = (ZOV_DrawAttachedFn)(uintptr_t)GetProcAddress(hOv, "ZOV_DrawAttached");
        if (!fnOv) fnOv = (ZOV_DrawAttachedFn)(uintptr_t)GetProcAddress(hOv, "ZOV_DrawAttached@24");
        if (fnOv) fnOv(g, img, x, y, NULL, NULL);
    }
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID r)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        ensure_hw_cs();
        init_hw_luts();
        ensure_sites_resolved();
        void *p_dd_dtor = NULL;
        zhu_get_ddimage_dtor_and_vtbl(&p_dd_dtor, NULL, logf_);
        zhu_get_operator_new(logf_);
        zhu_get_ddimage_ctor(logf_);
        if (p_dd_dtor) {
            zhu_install_trampoline(&s_hk_dd_dtor, p_dd_dtor, 5, (void *)(uintptr_t)hk_DDImageDtor, "DDImage::~DDImage", logf_);
        }
        logf_("zumablends.dll loaded (Standalone 33 Affinity Blend Modes + D3D7 Hardware HardLight/Multiply/Screen Engine active)");
    } else if (reason == DLL_PROCESS_DETACH) {
        if (r == NULL) {
            zhu_uninstall_trampoline(&s_hk_dd_dtor);
            evict_hw_cache_for_image((void *)(uintptr_t)-1);
            flush_deferred_destroys(1);
        }
    }
    return TRUE;
}
