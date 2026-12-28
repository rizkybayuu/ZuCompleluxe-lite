/* zumacolorblind.c - High-Contrast Glowing Colorblind Symbol Overlay Sidecar
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite (Full & Lite Edition compatible)
 *
 * Features:
 *   - 100% AOB dynamic resolution (zero hardcoded virtual addresses)
 *   - Preserves original full PopCap ball and baDotz colors untouched
 *   - Loads PopCap alpha-image resources images/_baSymbol.jpg (384x32, 12x 32x32)
 *     and images/_baDotSymbol.jpg (180x15, 12x 15x15) via SexyAppBase::GetImage
 *     ("images/baSymbol" / "images/baDotSymbol", with explicit "_" fallback)
 *   - Pre-bakes 6 uncolorized 32-bit ARGB sheets in-memory (no 2D colorize
 *     double-premultiplication quirk; identical 3D D3D7 and 2D Software output):
 *       * Core+Outline+Shadow sheets (Normal blend): natural un-thickened
 *         linear alpha core framed by a tight pure-black (0,0,0) outline and
 *         soft color-matched outer shadow
 *       * Glow sheets (Additive blend): dual-scale 2D Gaussian color-matched
 *         neon glow, rim-trough shaped and circularly feathered at cell edge
 *       * Powerup sheets (Normal + Additive): radial center-fade (0.38x at
 *         center, 1.0x outer contour) so Bomb, Slow, Backwards, and Accuracy
 *         icons stay sharp alongside the outlined glowing emblem
 *   - Draws symbols on track balls, powerup balls, flying shot bullets, and
 *     the frog-mouth ball; draws baDotSymbol over baDotz on the frog's back:
 *       * 3D Hardware Acceleration ON : DrawImageRotated / DrawImageRotatedPivot
 *       * 3D Hardware Acceleration OFF: upright 2D symbols with PopCap-matched
 *         baDotz orbit kinematics
 */
#define ZCB_BUILD
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include "zumacolorblind.h"
#include "zuma_hook_util.h"
#include "zuma_conf_path.h"
#include "zuma_alg_synth.h"
#include "zc_tiny_inflate.h"
#include "zcb_embedded_symbols.h"

/* ------------------------------ Typedefs ------------------------------ */

typedef void  (__attribute__((thiscall)) *ZcbBallDrawFn)(void *ball, void *g);
typedef void  (__attribute__((thiscall)) *ZcbGunDrawFn)(void *gun, void *g);
typedef void *(__attribute__((thiscall)) *ZcbSexyGetImgFn)(void *app, void *msvc_str);
typedef void  (__attribute__((thiscall)) *ZcbDrawImgSrcFn)(void *g, void *img, int x, int y, const int src[4]);
typedef void  (__attribute__((thiscall)) *ZcbDrawImgRotFn)(void *g, void *img, float x, float y, double angle, const int src[4]);
typedef void  (__attribute__((thiscall)) *ZcbDrawImgRotPivotFn)(void *g, void *img, float x, float y, double angle, int rcx, int rcy, const int src[4]);
typedef void  (__attribute__((thiscall)) *ZcbDrawImgRotPivotFFn)(void *g, void *img, float x, float y, double angle, float rcx, float rcy, const int src[4]);
typedef void  (__attribute__((thiscall)) *ZcbSetColorizeFn)(void *g, uint8_t colorize);
typedef void  (__attribute__((thiscall)) *ZcbSetDrawModeFn)(void *g, int mode);
typedef int   (__cdecl *ZdcIsModuleEnabledFn)(const char *dll_name);

/* ------------------------------ Logging ------------------------------ */

static int s_log_count = 0;

static void logf_(const char *fmt, ...)
{
    if (s_log_count >= 120) return;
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
    fprintf(f, "[%8lu][Colorblind] ", (unsigned long)GetTickCount());
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

/* ------------------------------ Config & State ------------------------------ */

static volatile LONG s_zcb_enabled = 0;
static int s_conf_loaded = 0;

static int get_zuma_dir(char *out, size_t cap)
{
    if (!out || cap < 8) return 0;
    return zuma_get_game_dir(out, cap);
}

static void get_conf_inf_path(char *out, size_t cap)
{
    zuma_conf_resolve_read(out, cap);
}

static int is_extraoption_active(const char *inf_path)
{
    HMODULE hZeo = GetModuleHandleA("zumaextraoption.dll");
    if (hZeo) return 1;

    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        ZdcIsModuleEnabledFn fn = (ZdcIsModuleEnabledFn)(uintptr_t)GetProcAddress(hZdc, "ZDC_IsModuleEnabled");
        if (fn && !fn("zumaextraoption.dll")) return 0;
    }

    char dir[MAX_PATH];
    if (get_zuma_dir(dir, sizeof(dir))) {
        char mod_path[MAX_PATH];
        snprintf(mod_path, sizeof(mod_path), "%s\\modules\\zumaextraoption.dll", dir);
        mod_path[sizeof(mod_path) - 1] = '\0';
        if (GetFileAttributesA(mod_path) == INVALID_FILE_ATTRIBUTES) {
            return 0;
        }
    }
    if (inf_path && inf_path[0]) {
        if (GetPrivateProfileIntA("Sidecars", "zumaextraoption.dll", 1, inf_path) == 0) {
            return 0;
        }
    }
    return 1;
}

static void load_initial_conf(void)
{
    if (s_conf_loaded) return;
    s_conf_loaded = 1;
    char inf_path[MAX_PATH];
    get_conf_inf_path(inf_path, sizeof(inf_path));
    /* Default OFF when zumaextraoption.dll provides the user toggle in OptionsDialog;
     * default ON when running standalone without zumaextraoption.dll. */
    int def_val = is_extraoption_active(inf_path) ? 0 : 1;
    int enabled_val = (int)GetPrivateProfileIntA("ExtraOptions", "ColorblindMode", -1, inf_path);
    if (enabled_val == -1) {
        enabled_val = (int)GetPrivateProfileIntA("ExtraOptions", "BlindcolorMode", def_val, inf_path);
    }
    int enabled = (enabled_val != 0) ? 1 : 0;
    InterlockedExchange(&s_zcb_enabled, enabled);
    logf_("Init conf ColorblindMode=%d (def=%d)", enabled, def_val);
}

int ZCB_API __cdecl ZCB_IsActive(void)
{
    return 1;
}

void ZCB_API __cdecl ZCB_SetEnabled(int enabled)
{
    s_conf_loaded = 1;
    InterlockedExchange(&s_zcb_enabled, enabled ? 1 : 0);
}

int ZCB_API __cdecl ZCB_IsEnabled(void)
{
    load_initial_conf();
    return (int)s_zcb_enabled;
}

/* ------------------------------ Resolved Engine Symbols ------------------------------ */

static ZcbDrawImgRotFn      s_fn_draw_rot       = NULL;
static ZcbDrawImgRotPivotFn s_fn_draw_rot_pivot = NULL;
static ZcbSetColorizeFn     s_fn_set_colorize   = NULL;

static ZHU_Hook s_hk_ball_draw;
static ZHU_Hook s_hk_gun_draw;

static volatile int s_drawing_gun_ball = 0;

/* ------------------------------ Hardware Acceleration Query ------------------------------ */

static int query_is_3d_accelerated(void)
{
    typedef int (__cdecl *ZeoIsVisual3DFn)(void);
    HMODULE hZeo = GetModuleHandleA("zumaextraoption.dll");
    if (hZeo) {
        ZeoIsVisual3DFn fn = (ZeoIsVisual3DFn)(uintptr_t)GetProcAddress(hZeo, "ZEO_IsVisual3DEnabled");
        if (fn) return fn() ? 1 : 0;
    }

    void **p_app = zhu_get_app_ptr(logf_);
    if (!p_app || IsBadReadPtr(p_app, sizeof(void *)) || !*p_app) return 0;
    const void *dd_iface = zhu_app_dd_iface(*p_app);
    return zhu_ddiface_is_3d(dd_iface);
}

static int   s_cached_golden_val  = 0;
static DWORD s_last_golden_check  = 0;
static int   s_cached_golden_init = 0;

static int query_golden_glyphs_active(void)
{
    typedef int (__cdecl *ZacIsGoldenGlyphsFn)(void);
    static HMODULE s_zac = NULL;
    static ZacIsGoldenGlyphsFn s_fn = NULL;
    HMODULE h = GetModuleHandleA("zumaachievement.dll");
    if (h != s_zac) {
        s_zac = h;
        s_fn = h ? (ZacIsGoldenGlyphsFn)(uintptr_t)GetProcAddress(h, "ZAC_IsGoldenGlyphsActive") : NULL;
    }
    return (s_fn && s_fn() != 0) ? 1 : 0;
}

static inline int get_golden_cached(void)
{
    DWORD now = GetTickCount();
    if (!s_cached_golden_init || (now - s_last_golden_check) >= 120u) {
        s_cached_golden_val  = query_golden_glyphs_active();
        s_cached_golden_init = 1;
        s_last_golden_check  = now;
    }
    return s_cached_golden_val;
}

/* ------------------------------ High-Contrast + Glowing Emblem Synthesis ------------------------------ */

static void *s_img_symbol_core         = NULL; /* 384x32, 32x32 cells, Normal blend */
static void *s_img_symbol_powerup      = NULL; /* 384x32, 32x32 cells, Normal blend (center-faded) */
static void *s_img_symbol_glow         = NULL; /* 384x32, 32x32 cells, Additive neon bloom */
static void *s_img_symbol_powerup_glow = NULL; /* 384x32, 32x32 cells, Additive neon bloom (center-faded) */
static void *s_img_dot_core            = NULL; /* 180x15, 15x15 cells, Normal blend */
static void *s_img_dot_glow            = NULL; /* 180x15, 15x15 cells, Additive neon bloom */
static int   s_symbols_probed          = 0;

static void *s_img_gold_symbol_core         = NULL; /* Golden Aztec Glyphs (MUT_GLYPHS mutator) */
static void *s_img_gold_symbol_powerup      = NULL;
static void *s_img_gold_symbol_glow         = NULL;
static void *s_img_gold_symbol_powerup_glow = NULL;
static void *s_img_gold_dot_core            = NULL;
static void *s_img_gold_dot_glow            = NULL;
static int   s_gold_probed                  = 0;

typedef struct ZcbEmblemStyle {
    float   outline_a;  /* pure black (0,0,0) outline opacity */
    uint8_t sh_r, sh_g, sh_b;
    float   sh_a;       /* color-matched soft outer shadow opacity (Normal pass) */
    uint8_t core_r, core_g, core_b;
    uint8_t glow_r, glow_g, glow_b;
    float   glow_gain;  /* color-matched additive neon glow intensity */
    float   rim_trough; /* glow retention over black outline (keeps outline crisp) */
} ZcbEmblemStyle;

/* Engine index order 0..11:
 *   0:Blue, 1:Yellow, 2:Red, 3:Green, 4:Purple, 5:White,
 *   6:Orange, 7:Navy, 8:Cyan, 9:Black, 10:Cream, 11:Brown */
static const ZcbEmblemStyle k_emblem_palette[12] = {
    { 0.94f,   0,  36, 120, 0.50f, 232, 248, 255,  60, 195, 255, 1.00f, 0.22f }, /*  0 Blue   */
    { 0.96f, 138,  86,   0, 0.72f, 255, 254, 226, 255, 222,  50, 0.78f, 0.14f }, /*  1 Yellow */
    { 0.94f, 130,  10,  14, 0.50f, 255, 234, 234, 255, 105,  95, 1.05f, 0.22f }, /*  2 Red    */
    { 0.95f,   0,  86,  20, 0.62f, 232, 255, 238,  65, 255, 110, 0.92f, 0.16f }, /*  3 Green  */
    { 0.94f,  88,  10, 120, 0.55f, 250, 234, 255, 235, 105, 255, 0.98f, 0.20f }, /*  4 Purple */
    { 0.96f,  46,  56,  72, 0.68f, 255, 255, 255, 200, 228, 255, 0.72f, 0.12f }, /*  5 White  */
    { 0.95f, 140,  46,   0, 0.64f, 255, 244, 224, 255, 158,  45, 0.92f, 0.16f }, /*  6 Orange */
    { 0.78f,   4,  18,  72, 0.30f, 226, 242, 255, 105, 180, 255, 1.18f, 0.40f }, /*  7 Navy   */
    { 0.95f,   0,  82, 104, 0.64f, 228, 255, 255,  70, 248, 255, 0.94f, 0.16f }, /*  8 Cyan   */
    { 0.75f,  10,  12,  16, 0.25f, 255, 255, 255, 232, 240, 255, 1.15f, 0.45f }, /*  9 Black  */
    { 0.96f, 122,  84,  26, 0.70f, 255, 252, 236, 255, 230, 140, 0.75f, 0.14f }, /* 10 Cream  */
    { 0.94f,  84,  38,   6, 0.52f, 255, 242, 220, 255, 182,  92, 0.98f, 0.22f }  /* 11 Brown  */
};

static uint8_t clamp_u8(float v)
{
    int iv = (int)(v + 0.5f);
    if (iv < 0) return 0;
    if (iv > 255) return 255;
    return (uint8_t)iv;
}

static float clamp_01(float v)
{
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

/* Detect whether PopCap loaded the sheet as an alpha-only image
 * ((alpha<<24)|0x00FFFFFF, e.g. from _baSymbol.jpg) or opaque luminance RGB. */
static int detect_alpha_channel_mode(const uint32_t *bits, int w, int h)
{
    uint32_t min_a = 255;
    uint32_t max_a = 0;
    size_t total = (size_t)w * (size_t)h;
    for (size_t i = 0; i < total; i++) {
        uint32_t a = (bits[i] >> 24) & 0xFFu;
        if (a < min_a) min_a = a;
        if (a > max_a) max_a = a;
    }
    return (min_a < 250u && max_a > 20u) ? 1 : 0;
}

static void extract_cell_mask(const uint32_t *bits, int sheet_w, int cell_idx, int cw, int ch,
                              int use_alpha, float *out_mask, uint32_t thresh)
{
    int x0 = cell_idx * cw;
    float denom = (float)(255u - thresh);
    for (int ly = 0; ly < ch; ly++) {
        const uint32_t *row = bits + (size_t)ly * (size_t)sheet_w + x0;
        for (int lx = 0; lx < cw; lx++) {
            uint32_t px = row[lx];
            uint32_t raw;
            if (use_alpha) {
                raw = (px >> 24) & 0xFFu;
            } else {
                uint32_t r = (px >> 16) & 0xFFu;
                uint32_t g = (px >>  8) & 0xFFu;
                uint32_t b =  px        & 0xFFu;
                raw = r;
                if (g > raw) raw = g;
                if (b > raw) raw = b;
            }
            size_t idx = (size_t)ly * (size_t)cw + (size_t)lx;
            if (raw <= thresh) {
                out_mask[idx] = 0.0f;
            } else {
                out_mask[idx] = clamp_01((float)(raw - thresh) / denom);
            }
        }
    }
}

static void compute_cell_rim(const float *mask, int cw, int ch, float *out_rim)
{
    int small_cell = (cw < 24);
    int rad = small_cell ? 1 : 2;
    for (int ly = 0; ly < ch; ly++) {
        for (int lx = 0; lx < cw; lx++) {
            float best = 0.0f;
            for (int dy = -rad; dy <= rad; dy++) {
                int ny = ly + dy;
                if (ny < 0 || ny >= ch) continue;
                for (int dx = -rad; dx <= rad; dx++) {
                    int nx = lx + dx;
                    if (nx < 0 || nx >= cw) continue;
                    float d = sqrtf((float)(dx * dx + dy * dy));
                    float w;
                    if (!small_cell) {
                        w = (d <= 1.05f) ? 1.0f : (d < 1.65f ? (1.65f - d) / 0.60f : 0.0f);
                    } else {
                        w = (d <= 1.05f) ? 0.78f : (d < 1.48f ? 0.30f : 0.0f);
                    }
                    if (w <= 0.0f) continue;
                    float v = mask[ny * cw + nx] * w;
                    if (v > best) best = v;
                }
            }
            out_rim[ly * cw + lx] = best;
        }
    }
}

static void gaussian_blur_cell(const float *src, int cw, int ch, float sigma, int radius, float *dst)
{
    float kern[15];
    float tmp[32 * 32];
    if (radius > 7) radius = 7;

    float wsum = 0.0f;
    float denom = 2.0f * sigma * sigma;
    for (int k = -radius; k <= radius; k++) {
        float w = expf(-((float)(k * k)) / denom);
        kern[k + radius] = w;
        wsum += w;
    }
    for (int k = 0; k <= 2 * radius; k++) kern[k] /= wsum;

    /* Horizontal separable pass (zero-padded at cell boundary) */
    for (int ly = 0; ly < ch; ly++) {
        const float *srow = src + ly * cw;
        float *trow = tmp + ly * cw;
        for (int lx = 0; lx < cw; lx++) {
            float acc = 0.0f;
            for (int k = -radius; k <= radius; k++) {
                int nx = lx + k;
                if (nx >= 0 && nx < cw) {
                    acc += srow[nx] * kern[k + radius];
                }
            }
            trow[lx] = acc;
        }
    }

    /* Vertical separable pass */
    for (int ly = 0; ly < ch; ly++) {
        float *drow = dst + ly * cw;
        for (int lx = 0; lx < cw; lx++) {
            float acc = 0.0f;
            for (int k = -radius; k <= radius; k++) {
                int ny = ly + k;
                if (ny >= 0 && ny < ch) {
                    acc += tmp[ny * cw + lx] * kern[k + radius];
                }
            }
            drow[lx] = acc;
        }
    }
}

static float compute_center_fade(float r, int powerup_center_fade)
{
    if (!powerup_center_fade) return 1.0f;
    if (r <= 5.0f) return 0.38f;
    if (r >= 9.0f) return 1.0f;
    return 0.38f + 0.62f * ((r - 5.0f) / 4.0f);
}

static int build_core_sheet(void *img, int cw, int ch, uint32_t thresh,
                            float rim_scale, float core_scale, int powerup_center_fade,
                            int golden_mode)
{
    if (!img || IsBadReadPtr(img, zhu_img_min_bytes())) return 0;
    int w = zhu_img_width(img);
    int h = zhu_img_height(img);
    if (w < cw * 6 || h != ch || cw > 32 || ch > 32) return 0;

    uint32_t *bits = zhu_img_get_bits(img);
    if (!bits || IsBadWritePtr(bits, (size_t)w * (size_t)h * 4u)) return 0;

    int use_alpha = detect_alpha_channel_mode(bits, w, h);
    int num_cells = w / cw;
    if (num_cells > 12) num_cells = 12;

    float mask_m[32 * 32];
    float rim_m[32 * 32];
    float sh_blur[32 * 32];
    float cx = ((float)(cw - 1)) * 0.5f;
    float cy = ((float)(ch - 1)) * 0.5f;
    int small_cell = (cw < 24);
    float r_in  = small_cell ? 5.5f : 12.8f;
    float r_out = small_cell ? 7.3f : 15.6f;

    for (int c = 0; c < num_cells; c++) {
        const ZcbEmblemStyle *st = &k_emblem_palette[c];
        int is_bright_ball = (c == 1 || c == 5 || c == 10);
        float outl_a = golden_mode ? 0.98f : st->outline_a;
        float outl_r = golden_mode ? 14.0f : 0.0f;
        float outl_g = golden_mode ?  6.0f : 0.0f;
        float outl_b = 0.0f;
        float sh_a_base = golden_mode ? (is_bright_ball ? 0.72f : 0.50f) : st->sh_a;
        float sh_r = golden_mode ? 118.0f : (float)st->sh_r;
        float sh_g = golden_mode ?  58.0f : (float)st->sh_g;
        float sh_b = golden_mode ?   4.0f : (float)st->sh_b;

        extract_cell_mask(bits, w, c, cw, ch, use_alpha, mask_m, thresh);
        compute_cell_rim(mask_m, cw, ch, rim_m);
        if (!small_cell) {
            gaussian_blur_cell(mask_m, cw, ch, 2.35f, 6, sh_blur);
        } else {
            gaussian_blur_cell(mask_m, cw, ch, 1.15f, 3, sh_blur);
        }

        int x0 = c * cw;
        for (int ly = 0; ly < ch; ly++) {
            float v = (ch > 1) ? ((float)ly / (float)(ch - 1)) : 0.0f;
            uint32_t *drow = bits + (size_t)ly * (size_t)w + x0;
            for (int lx = 0; lx < cw; lx++) {
                float u = (cw > 1) ? ((float)lx / (float)(cw - 1)) : 0.0f;
                int idx = ly * cw + lx;
                float dx = (float)lx - cx;
                float dy = (float)ly - cy;
                float r  = sqrtf(dx * dx + dy * dy);
                float cfade  = compute_center_fade(r, powerup_center_fade);
                float edge   = (r <= r_in) ? 1.0f : (r >= r_out ? 0.0f : (r_out - r) / (r_out - r_in));
                float a_sh   = clamp_01(sh_blur[idx] * sh_a_base * 1.45f * rim_scale * cfade * edge);
                float a_outl = clamp_01(rim_m[idx] * outl_a * rim_scale * cfade);
                float a_core = clamp_01(mask_m[idx] * core_scale * cfade);

                /* Bottom-to-top Porter-Duff composite: core over outline over outer shadow */
                float om_outl = 1.0f - a_outl;
                float a1      = a_outl + a_sh * om_outl;
                float k_sh    = a_sh * om_outl;
                float om_core = 1.0f - a_core;
                float a_final = a_core + a1 * om_core;

                if (a_final < 0.004f) {
                    drow[lx] = 0x00000000u;
                } else {
                    float core_r = (float)st->core_r;
                    float core_g = (float)st->core_g;
                    float core_b = (float)st->core_b;
                    if (golden_mode) {
                        /* Sculpted vertical+diagonal metallic Aztec gold gradient */
                        float grad = clamp_01(0.72f * v + 0.28f * u);
                        if (grad <= 0.45f) {
                            float t = grad / 0.45f;
                            core_r = 255.0f;
                            core_g = 246.0f + (206.0f - 246.0f) * t;
                            core_b = 174.0f + ( 52.0f - 174.0f) * t;
                        } else {
                            float t = (grad - 0.45f) / 0.55f;
                            core_r = 255.0f + (198.0f - 255.0f) * t;
                            core_g = 206.0f + (128.0f - 206.0f) * t;
                            core_b =  52.0f + ( 18.0f -  52.0f) * t;
                        }
                    }
                    float inv = 1.0f / a_final;
                    float rf = (core_r * a_core + (outl_r * a_outl + sh_r * k_sh) * om_core) * inv;
                    float gf = (core_g * a_core + (outl_g * a_outl + sh_g * k_sh) * om_core) * inv;
                    float bf = (core_b * a_core + (outl_b * a_outl + sh_b * k_sh) * om_core) * inv;
                    drow[lx] = ((uint32_t)clamp_u8(a_final * 255.0f) << 24) |
                               ((uint32_t)clamp_u8(rf) << 16) |
                               ((uint32_t)clamp_u8(gf) <<  8) |
                               ((uint32_t)clamp_u8(bf));
                }
            }
        }
    }

    size_t flg_off = zuma_abi_is_vc80() ? 0x50u : 0x2Cu;
    *((uint8_t *)img + flg_off)      = 1; /* mForcedMode */
    *((uint8_t *)img + flg_off + 1u) = 1; /* mHasTrans   */
    *((uint8_t *)img + flg_off + 2u) = 1; /* mHasAlpha   */
    zhu_img_bits_changed(img);
    return 1;
}

static int build_glow_sheet(void *img, int cw, int ch, uint32_t thresh,
                            float glow_scale, int powerup_center_fade,
                            int golden_mode)
{
    if (!img || IsBadReadPtr(img, zhu_img_min_bytes())) return 0;
    int w = zhu_img_width(img);
    int h = zhu_img_height(img);
    if (w < cw * 6 || h != ch || cw > 32 || ch > 32) return 0;

    uint32_t *bits = zhu_img_get_bits(img);
    if (!bits || IsBadWritePtr(bits, (size_t)w * (size_t)h * 4u)) return 0;

    int use_alpha = detect_alpha_channel_mode(bits, w, h);
    int num_cells = w / cw;
    if (num_cells > 12) num_cells = 12;

    float mask_m[32 * 32];
    float rim_m[32 * 32];
    float g1[32 * 32];
    float g2[32 * 32];

    float cx = ((float)(cw - 1)) * 0.5f;
    float cy = ((float)(ch - 1)) * 0.5f;
    int small_cell = (cw < 24);
    float r_in  = small_cell ? 5.5f : 12.8f;
    float r_out = small_cell ? 7.3f : 15.6f;

    for (int c = 0; c < num_cells; c++) {
        const ZcbEmblemStyle *st = &k_emblem_palette[c];
        int is_bright_ball = (c == 1 || c == 5 || c == 10);
        uint8_t gr = golden_mode ? 255u : st->glow_r;
        uint8_t gg = golden_mode ? 204u : st->glow_g;
        uint8_t gb = golden_mode ?  48u : st->glow_b;
        float glow_gain  = golden_mode ? (is_bright_ball ? 0.68f : 1.08f) : st->glow_gain;
        float rim_trough = golden_mode ? 0.16f : st->rim_trough;

        extract_cell_mask(bits, w, c, cw, ch, use_alpha, mask_m, thresh);
        compute_cell_rim(mask_m, cw, ch, rim_m);

        if (!small_cell) {
            gaussian_blur_cell(mask_m, cw, ch, 1.35f, 4, g1);
            gaussian_blur_cell(mask_m, cw, ch, 3.10f, 7, g2);
        } else {
            gaussian_blur_cell(mask_m, cw, ch, 0.70f, 3, g1);
            gaussian_blur_cell(mask_m, cw, ch, 1.40f, 4, g2);
        }

        int x0 = c * cw;
        for (int ly = 0; ly < ch; ly++) {
            uint32_t *drow = bits + (size_t)ly * (size_t)w + x0;
            for (int lx = 0; lx < cw; lx++) {
                int idx = ly * cw + lx;
                float g_raw = small_cell ? (0.50f * g1[idx] + 0.65f * g2[idx])
                                         : (0.65f * g1[idx] + 0.95f * g2[idx]);
                float dx = (float)lx - cx;
                float dy = (float)ly - cy;
                float r  = sqrtf(dx * dx + dy * dy);
                float cfade    = compute_center_fade(r, powerup_center_fade);
                float edge     = (r <= r_in) ? 1.0f : (r >= r_out ? 0.0f : (r_out - r) / (r_out - r_in));
                float rim_only = rim_m[idx] * (1.0f - mask_m[idx]);
                float trough   = 1.0f - (1.0f - rim_trough) * rim_only;
                float ga = clamp_01(g_raw * glow_gain * glow_scale * cfade * edge * trough);
                if (ga < 0.004f) {
                    drow[lx] = 0x00000000u;
                } else {
                    drow[lx] = ((uint32_t)clamp_u8(ga * 255.0f) << 24) |
                               ((uint32_t)gr << 16) |
                               ((uint32_t)gg <<  8) |
                               ((uint32_t)gb);
                }
            }
        }
    }

    size_t flg_off = zuma_abi_is_vc80() ? 0x50u : 0x2Cu;
    *((uint8_t *)img + flg_off)      = 1; /* mForcedMode */
    *((uint8_t *)img + flg_off + 1u) = 1; /* mHasTrans   */
    *((uint8_t *)img + flg_off + 2u) = 1; /* mHasAlpha   */
    zhu_img_bits_changed(img);
    return 1;
}

static void *load_game_image(const char *path)
{
    void **p_app = zhu_get_app_ptr(logf_);
    void *fn = zhu_get_sexy_get_image(logf_);
    if (!p_app || IsBadReadPtr(p_app, sizeof(void *)) || !*p_app || !fn) return NULL;
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, path);
    return zhu_call_sexy_get_image(fn, *p_app, &ms, 1);
}

static void *load_symbol_sheet_copy(const char *base_path, const char *alpha_path, int cw, int ch)
{
    void *img = load_game_image(base_path);
    if (!img) img = load_game_image(alpha_path);
    if (!img || IsBadReadPtr(img, zhu_img_min_bytes())) return NULL;
    int w = zhu_img_width(img);
    int h = zhu_img_height(img);
    if (w < cw * 6 || h != ch) return NULL;
    return img;
}

static void ensure_symbols_loaded(void)
{
    static DWORD s_last_validate = 0;
    static DWORD s_last_probe    = 0;

    if (s_img_symbol_core && s_img_symbol_powerup && s_img_symbol_glow &&
        s_img_symbol_powerup_glow && s_img_dot_core && s_img_dot_glow) {
        DWORD now = GetTickCount();
        if ((now - s_last_validate) < 2000u) return;
        s_last_validate = now;

        size_t min_b = zhu_img_min_bytes();
        if (IsBadReadPtr(s_img_symbol_core, min_b))         s_img_symbol_core = NULL;
        if (IsBadReadPtr(s_img_symbol_powerup, min_b))      s_img_symbol_powerup = NULL;
        if (IsBadReadPtr(s_img_symbol_glow, min_b))         s_img_symbol_glow = NULL;
        if (IsBadReadPtr(s_img_symbol_powerup_glow, min_b)) s_img_symbol_powerup_glow = NULL;
        if (IsBadReadPtr(s_img_dot_core, min_b))            s_img_dot_core = NULL;
        if (IsBadReadPtr(s_img_dot_glow, min_b))            s_img_dot_glow = NULL;

        if (s_img_symbol_core && s_img_symbol_powerup && s_img_symbol_glow &&
            s_img_symbol_powerup_glow && s_img_dot_core && s_img_dot_glow) {
            return;
        }
    }

    DWORD now = GetTickCount();
    if (s_symbols_probed && (now - s_last_probe) < 1000u) return;
    s_symbols_probed = 1;
    s_last_probe = now;
    s_last_validate = now;

    if (!s_img_symbol_core) {
        void *img = load_symbol_sheet_copy("images/baSymbol", "images/_baSymbol", 32, 32);
        if (img && build_core_sheet(img, 32, 32, 18u, 1.0f, 1.0f, 0, 0)) {
            s_img_symbol_core = img;
            logf_("Baked symbol core sheet -> %p (%dx%d)", img,
                  zhu_img_width(img), zhu_img_height(img));
        }
    }
    if (!s_img_symbol_powerup) {
        void *img = load_symbol_sheet_copy("images/baSymbol", "images/_baSymbol", 32, 32);
        if (img && build_core_sheet(img, 32, 32, 18u, 0.70f, 0.85f, 1, 0)) {
            s_img_symbol_powerup = img;
            logf_("Baked symbol powerup sheet -> %p (%dx%d)", img,
                  zhu_img_width(img), zhu_img_height(img));
        }
    }
    if (!s_img_symbol_glow) {
        void *img = load_symbol_sheet_copy("images/baSymbol", "images/_baSymbol", 32, 32);
        if (img && build_glow_sheet(img, 32, 32, 18u, 1.0f, 0, 0)) {
            s_img_symbol_glow = img;
            logf_("Baked symbol glow sheet -> %p (%dx%d)", img,
                  zhu_img_width(img), zhu_img_height(img));
        }
    }
    if (!s_img_symbol_powerup_glow) {
        void *img = load_symbol_sheet_copy("images/baSymbol", "images/_baSymbol", 32, 32);
        if (img && build_glow_sheet(img, 32, 32, 18u, 0.62f, 1, 0)) {
            s_img_symbol_powerup_glow = img;
            logf_("Baked symbol powerup glow sheet -> %p (%dx%d)", img,
                  zhu_img_width(img), zhu_img_height(img));
        }
    }
    if (!s_img_dot_core) {
        void *dimg = load_symbol_sheet_copy("images/baDotSymbol", "images/_baDotSymbol", 15, 15);
        if (dimg && build_core_sheet(dimg, 15, 15, 36u, 0.85f, 1.0f, 0, 0)) {
            s_img_dot_core = dimg;
            logf_("Baked dot core sheet -> %p (%dx%d)", dimg,
                  zhu_img_width(dimg), zhu_img_height(dimg));
        }
    }
    if (!s_img_dot_glow) {
        void *dimg = load_symbol_sheet_copy("images/baDotSymbol", "images/_baDotSymbol", 15, 15);
        if (dimg && build_glow_sheet(dimg, 15, 15, 36u, 0.55f, 0, 0)) {
            s_img_dot_glow = dimg;
            logf_("Baked dot glow sheet -> %p (%dx%d)", dimg,
                  zhu_img_width(dimg), zhu_img_height(dimg));
        }
    }
}

static void ensure_golden_symbols_loaded(void)
{
    static DWORD s_last_validate = 0;
    static DWORD s_last_probe    = 0;

    if (s_img_gold_symbol_core && s_img_gold_symbol_powerup && s_img_gold_symbol_glow &&
        s_img_gold_symbol_powerup_glow && s_img_gold_dot_core && s_img_gold_dot_glow) {
        DWORD now = GetTickCount();
        if ((now - s_last_validate) < 2000u) return;
        s_last_validate = now;

        size_t min_b = zhu_img_min_bytes();
        if (IsBadReadPtr(s_img_gold_symbol_core, min_b))         s_img_gold_symbol_core = NULL;
        if (IsBadReadPtr(s_img_gold_symbol_powerup, min_b))      s_img_gold_symbol_powerup = NULL;
        if (IsBadReadPtr(s_img_gold_symbol_glow, min_b))         s_img_gold_symbol_glow = NULL;
        if (IsBadReadPtr(s_img_gold_symbol_powerup_glow, min_b)) s_img_gold_symbol_powerup_glow = NULL;
        if (IsBadReadPtr(s_img_gold_dot_core, min_b))            s_img_gold_dot_core = NULL;
        if (IsBadReadPtr(s_img_gold_dot_glow, min_b))            s_img_gold_dot_glow = NULL;

        if (s_img_gold_symbol_core && s_img_gold_symbol_powerup && s_img_gold_symbol_glow &&
            s_img_gold_symbol_powerup_glow && s_img_gold_dot_core && s_img_gold_dot_glow) {
            return;
        }
    }

    DWORD now = GetTickCount();
    if (s_gold_probed && (now - s_last_probe) < 1000u) return;
    s_gold_probed = 1;
    s_last_probe = now;
    s_last_validate = now;

    if (!s_img_gold_symbol_core) {
        void *img = load_symbol_sheet_copy("images/baSymbol", "images/_baSymbol", 32, 32);
        if (img && build_core_sheet(img, 32, 32, 18u, 1.0f, 1.0f, 0, 1)) {
            s_img_gold_symbol_core = img;
            logf_("Baked GOLDEN symbol core sheet -> %p (%dx%d)", img,
                  zhu_img_width(img), zhu_img_height(img));
        }
    }
    if (!s_img_gold_symbol_powerup) {
        void *img = load_symbol_sheet_copy("images/baSymbol", "images/_baSymbol", 32, 32);
        if (img && build_core_sheet(img, 32, 32, 18u, 0.72f, 0.88f, 1, 1)) {
            s_img_gold_symbol_powerup = img;
            logf_("Baked GOLDEN symbol powerup sheet -> %p (%dx%d)", img,
                  zhu_img_width(img), zhu_img_height(img));
        }
    }
    if (!s_img_gold_symbol_glow) {
        void *img = load_symbol_sheet_copy("images/baSymbol", "images/_baSymbol", 32, 32);
        if (img && build_glow_sheet(img, 32, 32, 18u, 1.0f, 0, 1)) {
            s_img_gold_symbol_glow = img;
            logf_("Baked GOLDEN symbol glow sheet -> %p (%dx%d)", img,
                  zhu_img_width(img), zhu_img_height(img));
        }
    }
    if (!s_img_gold_symbol_powerup_glow) {
        void *img = load_symbol_sheet_copy("images/baSymbol", "images/_baSymbol", 32, 32);
        if (img && build_glow_sheet(img, 32, 32, 18u, 0.62f, 1, 1)) {
            s_img_gold_symbol_powerup_glow = img;
            logf_("Baked GOLDEN symbol powerup glow sheet -> %p (%dx%d)", img,
                  zhu_img_width(img), zhu_img_height(img));
        }
    }
    if (!s_img_gold_dot_core) {
        void *dimg = load_symbol_sheet_copy("images/baDotSymbol", "images/_baDotSymbol", 15, 15);
        if (dimg && build_core_sheet(dimg, 15, 15, 36u, 0.88f, 1.0f, 0, 1)) {
            s_img_gold_dot_core = dimg;
            logf_("Baked GOLDEN dot core sheet -> %p (%dx%d)", dimg,
                  zhu_img_width(dimg), zhu_img_height(dimg));
        }
    }
    if (!s_img_gold_dot_glow) {
        void *dimg = load_symbol_sheet_copy("images/baDotSymbol", "images/_baDotSymbol", 15, 15);
        if (dimg && build_glow_sheet(dimg, 15, 15, 36u, 0.58f, 0, 1)) {
            s_img_gold_dot_glow = dimg;
            logf_("Baked GOLDEN dot glow sheet -> %p (%dx%d)", dimg,
                  zhu_img_width(dimg), zhu_img_height(dimg));
        }
    }
}

void ZCB_API __cdecl ZCB_PreloadAssets(void)
{
    load_initial_conf();
    s_symbols_probed = 0;
    s_gold_probed = 0;
    ensure_symbols_loaded();
    ensure_golden_symbols_loaded();
    logf_("ZCB_PreloadAssets complete (core=%p gold=%p)", s_img_symbol_core, s_img_gold_symbol_core);
}

/* ------------------------------ Graphics Mode Helpers ------------------------------ */

static void set_gfx_draw_mode(void *g, int mode)
{
    const ZHU_GraphicsFns *gf = zhu_get_graphics_fns(logf_);
    if (gf && gf->set_draw_mode) {
        ((ZcbSetDrawModeFn)(uintptr_t)gf->set_draw_mode)(g, mode);
    } else {
        *(int *)((uint8_t *)g + 0x44) = mode;
    }
}

static void set_gfx_colorize(void *g, uint8_t colorize)
{
    if (s_fn_set_colorize) {
        s_fn_set_colorize(g, colorize);
    } else {
        *(uint8_t *)((uint8_t *)g + 0x48) = colorize;
    }
}

/* ------------------------------ Symbol Overlay Rendering ------------------------------ */

static int clamp_color_idx(int c)
{
    if (c < 0) return 0;
    if (c > 11) return 11;
    return c;
}

static void draw_ball_symbol(void *g, int color, float cx, float cy, float angle_rad, int is_powerup, int is_3d, int golden)
{
    void *core_img = (golden && s_img_gold_symbol_core)
        ? (is_powerup ? (s_img_gold_symbol_powerup ? s_img_gold_symbol_powerup : s_img_gold_symbol_core) : s_img_gold_symbol_core)
        : (is_powerup ? s_img_symbol_powerup : s_img_symbol_core);
    void *glow_img = (golden && s_img_gold_symbol_core)
        ? (is_powerup ? (s_img_gold_symbol_powerup_glow ? s_img_gold_symbol_powerup_glow : s_img_gold_symbol_glow) : s_img_gold_symbol_glow)
        : (is_powerup ? s_img_symbol_powerup_glow : s_img_symbol_glow);
    if (!g || !core_img) return;

    int img_w = zhu_img_width(core_img);
    color = clamp_color_idx(color);
    int sheet_idx = color;
    if (sheet_idx * 32 + 32 > img_w) sheet_idx %= (img_w / 32);
    int src[4] = { sheet_idx * 32, 0, 32, 32 };

    uint8_t *gb = (uint8_t *)g;
    int     saved_mode     = *(const int *)(gb + 0x44);
    uint8_t saved_colorize = *(const uint8_t *)(gb + 0x48);

    /* Always draw uncolorized (mColorizeImages=0) so 2D & 3D render pre-baked ARGB identically */
    set_gfx_colorize(g, 0);

    float dx = cx - 16.0f;
    float dy = cy - 16.0f;
    const ZHU_GraphicsFns *gf = zhu_get_graphics_fns(logf_);
    ZcbDrawImgSrcFn draw_src_fn = (gf && gf->draw_src) ? (ZcbDrawImgSrcFn)(uintptr_t)gf->draw_src : NULL;

    /* Pass 1: Dark contrast rim + bolded luminous core (Normal blend) */
    set_gfx_draw_mode(g, 0);
    if (is_3d && s_fn_draw_rot) {
        s_fn_draw_rot(g, core_img, dx, dy, (double)angle_rad, src);
    } else if (draw_src_fn) {
        draw_src_fn(g, core_img, (int)(dx + 0.5f), (int)(dy + 0.5f), src);
    }

    /* Pass 2: Neon Gaussian bloom aura (Additive blend) */
    if (glow_img) {
        set_gfx_draw_mode(g, 1);
        if (is_3d && s_fn_draw_rot) {
            s_fn_draw_rot(g, glow_img, dx, dy, (double)angle_rad, src);
        } else if (draw_src_fn) {
            draw_src_fn(g, glow_img, (int)(dx + 0.5f), (int)(dy + 0.5f), src);
        }
    }

    set_gfx_draw_mode(g, saved_mode);
    set_gfx_colorize(g, saved_colorize);
}

static void draw_dot_symbol(void *g, int color, int gx, int gy, float g_angle, int is_3d, int golden)
{
    void *core_img = (golden && s_img_gold_dot_core) ? s_img_gold_dot_core : s_img_dot_core;
    void *glow_img = (golden && s_img_gold_dot_core) ? s_img_gold_dot_glow : s_img_dot_glow;
    if (!g || !core_img) return;

    int img_w = zhu_img_width(core_img);
    color = clamp_color_idx(color);
    int sheet_idx = color;
    if (sheet_idx * 15 + 15 > img_w) sheet_idx %= (img_w / 15);
    int src[4] = { sheet_idx * 15, 0, 15, 15 };

    uint8_t *gb = (uint8_t *)g;
    int     saved_mode     = *(const int *)(gb + 0x44);
    uint8_t saved_colorize = *(const uint8_t *)(gb + 0x48);

    set_gfx_colorize(g, 0);

    const ZHU_GraphicsFns *gf = zhu_get_graphics_fns(logf_);
    ZcbDrawImgSrcFn draw_src_fn = (gf && gf->draw_src) ? (ZcbDrawImgSrcFn)(uintptr_t)gf->draw_src : NULL;

    int ix2d = 0, iy2d = 0;
    if (!(is_3d && s_fn_draw_rot_pivot)) {
        /* Match PopCap DrawImageRotatedPivot CCW Y-down screen orbit for offset (+0.5, -24.5) */
        float ca = cosf(g_angle);
        float sa = sinf(g_angle);
        float dot_cx = (float)gx + 0.5f * ca - 24.5f * sa;
        float dot_cy = (float)gy - 0.5f * sa - 24.5f * ca;
        ix2d = (int)(dot_cx - 7.5f + 0.5f);
        iy2d = (int)(dot_cy - 7.5f + 0.5f);
    }

    int vc80 = zuma_abi_is_vc80();

    /* Pass 1: Core + rim (Normal blend) */
    set_gfx_draw_mode(g, 0);
    if (is_3d && s_fn_draw_rot_pivot) {
        if (vc80) {
            ((ZcbDrawImgRotPivotFFn)(uintptr_t)s_fn_draw_rot_pivot)(
                g, core_img, (float)(gx - 7), (float)(gy - 32), (double)g_angle, 7.0f, 32.0f, src);
        } else {
            s_fn_draw_rot_pivot(g, core_img, (float)(gx - 7), (float)(gy - 32),
                                (double)g_angle, 7, 32, src);
        }
    } else if (draw_src_fn) {
        draw_src_fn(g, core_img, ix2d, iy2d, src);
    }

    /* Pass 2: Compact neon glow (Additive blend) */
    if (glow_img) {
        set_gfx_draw_mode(g, 1);
        if (is_3d && s_fn_draw_rot_pivot) {
            if (vc80) {
                ((ZcbDrawImgRotPivotFFn)(uintptr_t)s_fn_draw_rot_pivot)(
                    g, glow_img, (float)(gx - 7), (float)(gy - 32), (double)g_angle, 7.0f, 32.0f, src);
            } else {
                s_fn_draw_rot_pivot(g, glow_img, (float)(gx - 7), (float)(gy - 32),
                                    (double)g_angle, 7, 32, src);
            }
        } else if (draw_src_fn) {
            draw_src_fn(g, glow_img, ix2d, iy2d, src);
        }
    }

    set_gfx_draw_mode(g, saved_mode);
    set_gfx_colorize(g, saved_colorize);
}

/* ------------------------------ Hook Detours ------------------------------ */

static int s_cached_is_3d_init = 0;
static int s_cached_is_3d_val  = 0;
static DWORD s_last_3d_check   = 0;

static inline int get_is_3d_cached(void)
{
    if (!s_cached_is_3d_init) {
        s_cached_is_3d_val = query_is_3d_accelerated();
        s_cached_is_3d_init = 1;
        s_last_3d_check = GetTickCount();
    }
    return s_cached_is_3d_val;
}

static void __attribute__((thiscall)) hk_Ball_Draw(void *ball, void *g)
{
    ZcbBallDrawFn orig = (ZcbBallDrawFn)(uintptr_t)s_hk_ball_draw.trampoline;
    if (orig) orig(ball, g);

    if (!s_zcb_enabled || s_drawing_gun_ball > 0 || !ball || !g) return;
    if (!s_img_symbol_core) {
        ensure_symbols_loaded();
        if (!s_img_symbol_core) return;
    }
    int golden = get_golden_cached();
    if (golden && !s_img_gold_symbol_core) {
        ensure_golden_symbols_loaded();
    }
    uint32_t ball_bias = zuma_abi_is_vc80() ? 4u : 0u;
    if (*(const int *)((const uint8_t *)ball + 0x34u + ball_bias) != 0) return; /* exploding */

    int color      = *(const int *)((const uint8_t *)ball + 0x08);
    float rot      = *(const float *)((const uint8_t *)ball + 0x10);
    float bx       = *(const float *)((const uint8_t *)ball + 0x1C);
    float by       = *(const float *)((const uint8_t *)ball + 0x20);
    int is_powerup = (*(const int *)((const uint8_t *)ball + 0x60u + ball_bias) != 4) ? 1 : 0;
    draw_ball_symbol(g, color, bx, by, rot, is_powerup, get_is_3d_cached(), golden);
}

static void __attribute__((thiscall)) hk_Gun_Draw(void *gun, void *g)
{
    int golden = 0;
    if (s_zcb_enabled) {
        ensure_symbols_loaded();
        golden = get_golden_cached();
        if (golden) ensure_golden_symbols_loaded();
        DWORD now = GetTickCount();
        if (!s_cached_is_3d_init || (now - s_last_3d_check) >= 250u) {
            s_cached_is_3d_val = query_is_3d_accelerated();
            s_cached_is_3d_init = 1;
            s_last_3d_check = now;
        }
    }

    /* Suppress hk_Ball_Draw only while Gun::Draw renders mCurBall underneath FrogBodyTop;
     * BulletMgr::Draw -> Bullet::Draw -> Ball::Draw stays outside with s_drawing_gun_ball == 0
     * so flying shot balls keep their colorblind symbol in flight. */
    s_drawing_gun_ball++;
    ZcbGunDrawFn orig = (ZcbGunDrawFn)(uintptr_t)s_hk_gun_draw.trampoline;
    if (orig) orig(gun, g);
    s_drawing_gun_ball--;

    if (!s_zcb_enabled || !gun || !g) return;

    int is_3d = get_is_3d_cached();
    float g_angle = *(const float *)((const uint8_t *)gun + 0x04);

    /* 1. Next-ball indicator dot on frog's back (baDotz) */
    void *next_ball = *(void * const *)((const uint8_t *)gun + 0x30);
    if (*(const uint8_t *)((const uint8_t *)gun + 0x48) != 0 &&
        next_ball != NULL &&
        *(const int *)((const uint8_t *)gun + 0x34) != 2 &&
        s_img_dot_core) {
        int gx = *(const int *)((const uint8_t *)gun + 0x08);
        int gy = *(const int *)((const uint8_t *)gun + 0x0C);
        int ncolor = *(const int *)((const uint8_t *)next_ball + 0x08);
        draw_dot_symbol(g, ncolor, gx, gy, g_angle, is_3d, golden);
    }

    /* 2. Ball inside the frog's mouth (drawn after FrogBodyTop so snout never clips the symbol) */
    uint32_t ball_bias = zuma_abi_is_vc80() ? 4u : 0u;
    void *cur_ball = *(void * const *)((const uint8_t *)gun + 0x2C);
    if (cur_ball && !IsBadReadPtr(cur_ball, 0x64u + ball_bias) &&
        *(const int *)((const uint8_t *)cur_ball + 0x34u + ball_bias) == 0 &&
        s_img_symbol_core) {
        int color      = *(const int *)((const uint8_t *)cur_ball + 0x08);
        float bx       = *(const float *)((const uint8_t *)cur_ball + 0x1C);
        float by       = *(const float *)((const uint8_t *)cur_ball + 0x20);
        int is_powerup = (*(const int *)((const uint8_t *)cur_ball + 0x60u + ball_bias) != 4) ? 1 : 0;
        draw_ball_symbol(g, color, bx, by, g_angle, is_powerup, is_3d, golden);
    }
}

/* ------------------------------ Initialization ------------------------------ */

static ZHU_Hook s_zcb_hk_getimg;
static volatile LONG s_zcb_in_synth = 0;

static ZasImageLibImg *zcb_synth_symbol_sheet(int cw, int ch)
{
    const unsigned char *zdata = NULL;
    size_t zlen = 0, raw_len = 0;
    int ew = 12 * cw, eh = ch;
    if (cw == 32 && ch == 32) {
        zdata = k_zcb_sym_384x32_z; zlen = ZCB_SYM_Z_LEN; raw_len = ZCB_SYM_RAW_LEN;
    } else if (cw == 15 && ch == 15) {
        zdata = k_zcb_dotsym_180x15_z; zlen = ZCB_DOTSYM_Z_LEN; raw_len = ZCB_DOTSYM_RAW_LEN;
    }

    ZasImageLibImg *img = zas_alloc_image(ew, eh, logf_);
    if (!img) return NULL;

    if (zdata && raw_len == (size_t)ew * (size_t)eh) {
        uint8_t *raw = (uint8_t *)malloc(raw_len);
        if (raw) {
            size_t out_n = raw_len;
            if (zc_zlib_uncompress(raw, &out_n, zdata, zlen) == 0 && out_n == raw_len) {
                for (size_t i = 0; i < raw_len; ++i) {
                    uint8_t v = raw[i];
                    img->mBits[i] = ((uint32_t)v << 24) | ((uint32_t)v << 16) | ((uint32_t)v << 8) | (uint32_t)v;
                }
                free(raw);
                logf_("Loaded embedded official symbol sheet %dx%d (%dpx cells)", ew, eh, cw);
                return img;
            }
            free(raw);
        }
    }

    double aa = (cw <= 16) ? 0.16 : 0.08;
    for (int c = 0; c < 12; ++c) {
        for (int y = 0; y < ch; ++y) {
            double ny = (ch > 1) ? (((double)y / (double)(ch - 1)) * 2.0 - 1.0) : 0.0;
            for (int x = 0; x < cw; ++x) {
                double nx = (cw > 1) ? (((double)x / (double)(cw - 1)) * 2.0 - 1.0) : 0.0;
                double cov = zas_colorblind_glyph_cov(c, nx, ny, aa);
                uint8_t v = zas_clamp_u8_d(cov * 255.0);
                img->mBits[(size_t)y * (size_t)(12 * cw) + (size_t)(c * cw + x)] =
                    ((uint32_t)v << 24) | ((uint32_t)v << 16) | ((uint32_t)v << 8) | (uint32_t)v;
            }
        }
    }
    logf_("Synthesized SDF symbol sheet %dx%d (%dpx cells)", 12 * cw, ch, cw);
    return img;
}

static void * __cdecl hk_zcb_ImageLibGetImage(void *msvc_str, int look_for_alpha)
{
    ZasGetImageFn orig = (ZasGetImageFn)(uintptr_t)s_zcb_hk_getimg.trampoline;
    if (!orig) return NULL;
    if (InterlockedCompareExchange(&s_zcb_in_synth, 1, 0) != 0) {
        return orig(msvc_str, look_for_alpha);
    }
    void *img = orig(msvc_str, look_for_alpha);
    if (img) {
        InterlockedExchange(&s_zcb_in_synth, 0);
        return img;
    }

    char req[280] = {0}, stem[128] = {0};
    zhu_read_msvc_string(msvc_str, req, sizeof(req));
    zas_normalize_stem(req, stem, sizeof(stem));

    ZasImageLibImg *out = NULL;
    if (strcmp(stem, "basymbol") == 0 || strcmp(stem, "_basymbol") == 0) {
        out = zas_try_load_cached(orig, "_baSymbol", look_for_alpha);
        if (!out) {
            out = zcb_synth_symbol_sheet(32, 32);
            if (out) zas_save_cached_image_ex("_baSymbol", out, 1, logf_);
        }
    } else if (strcmp(stem, "badotsymbol") == 0 || strcmp(stem, "_badotsymbol") == 0) {
        out = zas_try_load_cached(orig, "_baDotSymbol", look_for_alpha);
        if (!out) {
            out = zcb_synth_symbol_sheet(15, 15);
            if (out) zas_save_cached_image_ex("_baDotSymbol", out, 1, logf_);
        }
    }

    InterlockedExchange(&s_zcb_in_synth, 0);
    return out;
}

static void init_hooks(void)
{
    load_initial_conf();
    void *p_getimg = zhu_get_imagelib_getimage(logf_);
    if (p_getimg) {
        zhu_install_trampoline(&s_zcb_hk_getimg, p_getimg, 5,
                               (void *)(uintptr_t)hk_zcb_ImageLibGetImage, "ImageLib::GetImage(ZCB)", logf_);
    }
    int vc80 = zuma_abi_is_vc80();

    if (vc80) {
        const int is_stm = zuma_abi_is_steam();
        s_fn_draw_rot = (ZcbDrawImgRotFn)(uintptr_t)zhu_find_unique_pattern(
            is_stm ? "55 8B EC 83 E4 C0 8B 45 1C 83 EC 40 85 C0 8B D1 75"
                   : "8B 44 24 18 85 C0 8B D1 75 66 8B 4C 24 04",
            "Graphics::DrawImageRotated(VC80)", NULL);
        if (!s_fn_draw_rot) {
            s_fn_draw_rot = (ZcbDrawImgRotFn)(uintptr_t)zhu_find_unique_pattern(
                is_stm ? "8B 44 24 18 85 C0 8B D1 75 66 8B 4C 24 04"
                       : "55 8B EC 83 E4 C0 8B 45 1C 83 EC 40 85 C0 8B D1 75",
                "Graphics::DrawImageRotated(VC80)", logf_);
        }

        s_fn_draw_rot_pivot = (ZcbDrawImgRotPivotFn)(uintptr_t)zhu_find_unique_pattern(
            is_stm ? "55 8B EC 83 E4 C0 8B C1 D9 40 08 83 EC 34 D8 45 0C 53 56 8B 75 24"
                   : "8B C1 D9 40 08 83 EC 10 D8 44 24 18 53 56 8B 74 24 38",
            "Graphics::DrawImageRotatedPivot(VC80)", NULL);
        if (!s_fn_draw_rot_pivot) {
            s_fn_draw_rot_pivot = (ZcbDrawImgRotPivotFn)(uintptr_t)zhu_find_unique_pattern(
                is_stm ? "8B C1 D9 40 08 83 EC 10 D8 44 24 18 53 56 8B 74 24 38"
                       : "55 8B EC 83 E4 C0 8B C1 D9 40 08 83 EC 34 D8 45 0C 53 56 8B 75 24",
                "Graphics::DrawImageRotatedPivot(VC80)", logf_);
        }

        s_fn_set_colorize = (ZcbSetColorizeFn)(uintptr_t)zhu_find_unique_pattern(
            "8A 44 24 04 88 41 48 C2 04 00",
            "Graphics::SetColorizeImages(VC80)", logf_);

        void *p_ball_draw = zhu_find_unique_pattern(
            "55 8B EC 56 8B 75 08 57 8B F9 83 7F 38 00 56 74 07",
            "Ball::Draw(VC80)", logf_);
        if (p_ball_draw) {
            zhu_install_trampoline(&s_hk_ball_draw, p_ball_draw, 7,
                                   (void *)(uintptr_t)hk_Ball_Draw, "Ball::Draw", logf_);
        }

        uint8_t *p_gun_draw = (uint8_t *)zhu_find_unique_pattern(
            "55 8B EC 83 EC 18 A1 ?? ?? ?? ?? 53 56 57 6A 00 8B F1 D9 46 04",
            "Gun::Draw(VC80)", logf_);
        if (p_gun_draw) {
            zhu_install_trampoline(&s_hk_gun_draw, p_gun_draw, 6,
                                   (void *)(uintptr_t)hk_Gun_Draw, "Gun::Draw", logf_);
        }
    } else {
        s_fn_draw_rot = (ZcbDrawImgRotFn)(uintptr_t)zhu_find_unique_pattern(
            "55 8B EC 56 8B F1 8B 4D 1C 85 C9 75 37",
            "Graphics::DrawImageRotated", logf_);

        s_fn_draw_rot_pivot = (ZcbDrawImgRotPivotFn)(uintptr_t)zhu_find_unique_pattern(
            "55 8B EC 83 EC 10 8B C1 DB 40 08 53 56 8B 75 24",
            "Graphics::DrawImageRotatedPivot", logf_);

        s_fn_set_colorize = (ZcbSetColorizeFn)(uintptr_t)zhu_find_unique_pattern(
            "55 8B EC 8A 45 08 88 41 48 5D C2 04 00",
            "Graphics::SetColorizeImages", logf_);

        void *p_ball_draw = zhu_find_unique_pattern(
            "55 8B EC 56 8B 75 08 57 8B F9 8B 47 34 85 C0 56 74 07",
            "Ball::Draw", logf_);
        if (p_ball_draw) {
            zhu_install_trampoline(&s_hk_ball_draw, p_ball_draw, 7,
                                   (void *)(uintptr_t)hk_Ball_Draw, "Ball::Draw", logf_);
        }

        uint8_t *p_gun_draw = (uint8_t *)zhu_find_unique_pattern(
            "55 8B EC 83 EC 18 53 56 57 6A 00 8B F1 8B 46 04",
            "Gun::Draw", logf_);
        if (p_gun_draw) {
            zhu_install_trampoline(&s_hk_gun_draw, p_gun_draw, 6,
                                   (void *)(uintptr_t)hk_Gun_Draw, "Gun::Draw", logf_);
        }
    }

    zhu_get_graphics_fns(logf_);
    logf_("zumacolorblind.dll ready (enabled=%d, high-contrast glowing emblems)", (int)s_zcb_enabled);
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        init_hooks();
    } else if (reason == DLL_PROCESS_DETACH && reserved == NULL) {
        zhu_uninstall_trampoline(&s_zcb_hk_getimg);
        zhu_uninstall_trampoline(&s_hk_gun_draw);
        zhu_uninstall_trampoline(&s_hk_ball_draw);
    }
    return TRUE;
}
