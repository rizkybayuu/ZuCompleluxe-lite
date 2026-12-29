/* =========================================================================
 * zuma_alg_synth.h - Pure-Math Algorithmic Runtime Texture Synthesizer
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite
 * ZERO embedded images, ZERO bitmaps, ZERO recipe blobs, ZERO zlib.
 * Synthesizes missing images purely mathematically in RAM from the active
 * mod's own loaded base ImageLib::Image assets via ImageLib::GetImage.
 * ========================================================================= */
#ifndef ZUMA_ALG_SYNTH_H
#define ZUMA_ALG_SYNTH_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "zuma_hook_util.h"
#include "zac_jpeg_writer.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void     *vtable;
    int       mWidth;
    int       mHeight;
    uint32_t *mBits;
} ZasImageLibImg;

typedef void *(__cdecl *ZasNewFn)(size_t bytes);
typedef void  (__attribute__((thiscall)) *ZasImageCtorFn)(void *self);
typedef void *(__cdecl *ZasGetImageFn)(void *msvc_str, int look_for_alpha);
typedef void *(__cdecl *ZasZwlLoadFn)(const void *msvc_str, char allow_alpha);

enum {
    ZAS_COL_ORANGE = 0,
    ZAS_COL_NAVY   = 1,
    ZAS_COL_CYAN   = 2,
    ZAS_COL_BLACK  = 3,
    ZAS_COL_CREAM  = 4,
    ZAS_COL_BROWN  = 5
};

/* ---------------- Memory & Engine ImageLib Helpers ---------------- */

static inline ZasImageLibImg *zas_alloc_image(int w, int h, ZHU_LogFn log_fn)
{
    if (w <= 0 || h <= 0) return NULL;
    ZasNewFn fnNew = (ZasNewFn)(uintptr_t)zhu_get_operator_new(log_fn);
    ZasImageCtorFn fnCtor = (ZasImageCtorFn)(uintptr_t)zhu_get_imagelib_ctor(log_fn);
    if (!fnNew || !fnCtor) return NULL;
    size_t npx = (size_t)w * (size_t)h;
    if (npx == 0 || npx > (64u * 1024u * 1024u)) return NULL;
    uint32_t *pix = (uint32_t *)fnNew(npx * 4u);
    if (!pix) return NULL;
    memset(pix, 0, npx * 4u);
    ZasImageLibImg *img = (ZasImageLibImg *)fnNew(0x10u);
    if (!img) return NULL;
    fnCtor(img);
    img->mWidth = w;
    img->mHeight = h;
    img->mBits = pix;
    return img;
}

static inline void zas_free_image(void *img)
{
    if (!img || IsBadReadPtr(img, sizeof(void *))) return;
    void **vt = *(void ***)img;
    if (!vt || IsBadReadPtr(vt, sizeof(void *)) || !vt[0] || IsBadCodePtr((FARPROC)(uintptr_t)vt[0])) return;
    typedef void *(__attribute__((thiscall)) *DtorFn)(void *self, int flags);
    ((DtorFn)(uintptr_t)vt[0])(img, 1);
}

static inline ZasImageLibImg *zas_call_orig_or_webp(ZasGetImageFn orig_fn, const char *stem, int look_for_alpha)
{
    if (!orig_fn || !stem || !stem[0]) return NULL;
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, stem);
    ZasImageLibImg *img = (ZasImageLibImg *)orig_fn(&ms, look_for_alpha);
    if (!img) {
        HMODULE hZwl = GetModuleHandleA("zumawebploader.dll");
        if (hZwl) {
            ZasZwlLoadFn fnZwl = (ZasZwlLoadFn)(uintptr_t)GetProcAddress(hZwl, "ZWL_LoadImage");
            if (fnZwl) img = (ZasImageLibImg *)fnZwl(&ms, (char)look_for_alpha);
        }
    }
    if (!img || IsBadReadPtr(img, sizeof(ZasImageLibImg))) return NULL;
    if (img->mWidth <= 0 || img->mHeight <= 0 || !img->mBits) {
        zas_free_image(img);
        return NULL;
    }
    return img;
}

/* Loads base-resolution donor assets strictly from images/ (bypassing imagescustomres/
 * redirection in zumareshandler.dll and zumawebploader.dll) for 640x480-calibrated synth. */
static inline ZasImageLibImg *zas_call_orig_or_webp_base(ZasGetImageFn orig_fn, const char *stem, int look_for_alpha)
{
    typedef void (__cdecl *ZasVoidFn)(void);
    HMODULE hZrh = GetModuleHandleA("zumareshandler.dll");
    HMODULE hZwl = GetModuleHandleA("zumawebploader.dll");
    ZasVoidFn fnZrhPush = hZrh ? (ZasVoidFn)(uintptr_t)GetProcAddress(hZrh, "ZRH_PushBypassImagesRedirect") : NULL;
    ZasVoidFn fnZrhPop  = hZrh ? (ZasVoidFn)(uintptr_t)GetProcAddress(hZrh, "ZRH_PopBypassImagesRedirect")  : NULL;
    ZasVoidFn fnZwlPush = hZwl ? (ZasVoidFn)(uintptr_t)GetProcAddress(hZwl, "ZWL_PushBypassCustomres")      : NULL;
    ZasVoidFn fnZwlPop  = hZwl ? (ZasVoidFn)(uintptr_t)GetProcAddress(hZwl, "ZWL_PopBypassCustomres")       : NULL;
    if (fnZrhPush) fnZrhPush();
    if (fnZwlPush) fnZwlPush();
    ZasImageLibImg *img = zas_call_orig_or_webp(orig_fn, stem, look_for_alpha);
    if (fnZwlPop) fnZwlPop();
    if (fnZrhPop) fnZrhPop();
    return img;
}

/* Normalizes e.g. "imagescustomres\\baBallOrange.gif" -> "baballorange" */
static inline void zas_normalize_stem(const char *raw, char *out, size_t cap)
{
    if (!out || cap == 0u) return;
    out[0] = '\0';
    if (!raw || !raw[0]) return;
    char tmp[320];
    size_t n = 0u;
    for (size_t i = 0u; raw[i] && n + 1u < sizeof(tmp); ++i) {
        char c = raw[i];
        if (c == '\\') c = '/';
        else if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
        tmp[n++] = c;
    }
    tmp[n] = '\0';
    const char *s = tmp;
    if (s[0] == '.' && s[1] == '/') s += 2;
    const char *sl = strrchr(s, '/');
    if (sl) s = sl + 1;
    size_t slen = strlen(s);
    if (slen >= 4u && (strcmp(s + slen - 4u, ".gif") == 0 ||
                       strcmp(s + slen - 4u, ".jpg") == 0 ||
                       strcmp(s + slen - 4u, ".png") == 0)) {
        slen -= 4u;
    } else if (slen >= 5u && (strcmp(s + slen - 5u, ".jpeg") == 0 ||
                              strcmp(s + slen - 5u, ".webp") == 0)) {
        slen -= 5u;
    }
    if (slen >= cap) slen = cap - 1u;
    if (slen) memcpy(out, s, slen);
    out[slen] = '\0';
}

/* ---------------- Pure-Math Scalar / Color Primitives ---------------- */

static inline double zas_clamp01(double x) {
    return (x < 0.0) ? 0.0 : ((x > 1.0) ? 1.0 : x);
}

static inline uint8_t zas_clamp_u8_d(double x) {
    if (x <= 0.0) return 0u;
    if (x >= 255.0) return 255u;
    int v = (int)(x + 0.5);
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static inline uint8_t zas_round_half_even(double x) {
    double f = floor(x);
    double d = x - f;
    double r;
    if (d < 0.5) r = f;
    else if (d > 0.5) r = f + 1.0;
    else r = (fmod(f, 2.0) == 0.0) ? f : (f + 1.0);
    if (r < 0.0) return 0u;
    if (r > 255.0) return 255u;
    return (uint8_t)r;
}

static inline double zas_smoothstep(double e0, double e1, double x) {
    double t = zas_clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0 - 2.0 * t);
}

static inline void zas_rgb_to_hsv(uint8_t r, uint8_t g, uint8_t b, double *h_deg, double *s, double *v) {
    double rf = (double)r / 255.0;
    double gf = (double)g / 255.0;
    double bf = (double)b / 255.0;
    double maxc = rf > gf ? (rf > bf ? rf : bf) : (gf > bf ? gf : bf);
    double minc = rf < gf ? (rf < bf ? rf : bf) : (gf < bf ? gf : bf);
    *v = maxc;
    if (maxc <= minc) { *h_deg = 0.0; *s = 0.0; return; }
    double d = maxc - minc;
    *s = d / maxc;
    double rc = (maxc - rf) / d, gc = (maxc - gf) / d, bc = (maxc - bf) / d;
    double h;
    if (rf == maxc) h = bc - gc;
    else if (gf == maxc) h = 2.0 + rc - bc;
    else h = 4.0 + gc - rc;
    h = fmod(h / 6.0, 1.0);
    if (h < 0.0) h += 1.0;
    *h_deg = h * 360.0;
}

static inline void zas_hsv_to_rgb(double h_deg, double s, double v, uint8_t *ro, uint8_t *go, uint8_t *bo) {
    if (s <= 0.0) {
        uint8_t v8 = zas_clamp_u8_d(v * 255.0);
        *ro = v8; *go = v8; *bo = v8;
        return;
    }
    double h = fmod(h_deg / 360.0, 1.0);
    if (h < 0.0) h += 1.0;
    double h6 = h * 6.0;
    int i = (int)h6;
    double f = h6 - (double)i;
    double p = v * (1.0 - s);
    double q = v * (1.0 - s * f);
    double t = v * (1.0 - s * (1.0 - f));
    double rr, gg, bb;
    switch (i % 6) {
        case 0:  rr = v; gg = t; bb = p; break;
        case 1:  rr = q; gg = v; bb = p; break;
        case 2:  rr = p; gg = v; bb = t; break;
        case 3:  rr = p; gg = q; bb = v; break;
        case 4:  rr = t; gg = p; bb = v; break;
        default: rr = v; gg = p; bb = q; break;
    }
    *ro = zas_clamp_u8_d(rr * 255.0);
    *go = zas_clamp_u8_d(gg * 255.0);
    *bo = zas_clamp_u8_d(bb * 255.0);
}

/* Exact affine color transform matrices ported from zc_android_image_scaler.c */
static inline void zas_affine_color_transform(uint8_t r, uint8_t g, uint8_t b, int dst_col_id,
                                              uint8_t *ro, uint8_t *go, uint8_t *bo)
{
    float fr = (float)r, fg = (float)g, fb = (float)b;
    float out_r = fr, out_g = fg, out_b = fb;
    if (dst_col_id == ZAS_COL_ORANGE) {
        out_r = 0.9202f * fr + 1.0647f * fg + 0.5275f * fb;
        out_g = 0.7240f * fg;
        out_b = 0.5802f * fr;
    } else if (dst_col_id == ZAS_COL_NAVY) {
        out_r = 0.1927f * fr - 0.1730f * fg + 0.2830f * fb - 0.0965f;
        out_g = 0.8909f * fr - 0.8568f * fg + 1.4533f * fb - 19.8374f;
        out_b = 1.2832f * fr - 1.1449f * fg + 1.2608f * fb + 2.0065f;
    } else if (dst_col_id == ZAS_COL_CYAN) {
        out_r = 0.9250f * fg;
        out_g = 0.8937f * fr;
        out_b = 1.1964f * fr - 0.1120f * fg - 0.0697f * fb;
    } else if (dst_col_id == ZAS_COL_BLACK) {
        float gray = 1.85f * fr - 0.15f * fg - 0.65f * fb;
        out_r = out_g = out_b = gray;
    } else if (dst_col_id == ZAS_COL_CREAM) {
        out_r = 1.8323f * fr - 0.8496f * fg + 0.0252f * fb - 3.4022f;
        out_g = 2.8938f * fr - 1.9396f * fg + 0.0678f * fb - 6.0122f;
        out_b = 0.7056f * fr + 0.3436f * fg - 0.3086f * fb + 0.9749f;
    } else if (dst_col_id == ZAS_COL_BROWN) {
        double frd = (double)r, fgd = (double)g, fbd = (double)b;
        double lum = (r == g && g == b) ? frd : (0.299 * frd + 0.587 * fgd + 0.114 * fbd);
        double out_rd, out_gd, out_bd;
        if (lum <= 137.0) {
            out_rd = 1.314 * lum; out_gd = 0.918 * lum; out_bd = 0.563 * lum;
        } else {
            double t = (lum - 137.0) / (255.0 - 137.0);
            out_rd = 180.0 + t * (246.0 - 180.0);
            out_gd = 126.0 + t * (239.0 - 126.0);
            out_bd = 78.0  + t * (233.0 - 78.0);
        }
        *ro = zas_round_half_even(out_rd);
        *go = zas_round_half_even(out_gd);
        *bo = zas_round_half_even(out_bd);
        return;
    }
    if (out_r < 0.0f) out_r = 0.0f; else if (out_r > 255.0f) out_r = 255.0f;
    if (out_g < 0.0f) out_g = 0.0f; else if (out_g > 255.0f) out_g = 255.0f;
    if (out_b < 0.0f) out_b = 0.0f; else if (out_b > 255.0f) out_b = 255.0f;
    *ro = (uint8_t)(out_r + 0.5f);
    *go = (uint8_t)(out_g + 0.5f);
    *bo = (uint8_t)(out_b + 0.5f);
}

static inline void zas_hsv_jcb_transform(uint8_t r, uint8_t g, uint8_t b, int dst_col_id, int is_light,
                                         uint8_t *ro, uint8_t *go, uint8_t *bo)
{
    double s_ref, h_body, h_spec, s_body, s_spec, s_gam, v_scale, v_gam, w_lift;
    if (dst_col_id == ZAS_COL_ORANGE) {
        s_ref = 0.85; h_body = 28.5; h_spec = 39.0; s_body = 0.940; s_spec = 0.78; s_gam = 0.72;
        v_scale = 0.98; v_gam = 1.24; w_lift = 0.08;
    } else if (dst_col_id == ZAS_COL_CYAN) {
        s_ref = 0.77; h_body = 181.3; h_spec = 180.0; s_body = 0.910; s_spec = 0.78; s_gam = 0.70;
        v_scale = 0.97; v_gam = 1.08; w_lift = 0.12;
    } else if (dst_col_id == ZAS_COL_CREAM) {
        s_ref = 0.85; h_body = 54.2; h_spec = 58.0; s_body = 0.435; s_spec = 0.15; s_gam = 0.92;
        v_scale = 0.94; v_gam = 1.12; w_lift = 0.14;
    } else {
        *ro = r; *go = g; *bo = b;
        return;
    }
    double h_s, s_s, v_s;
    zas_rgb_to_hsv(r, g, b, &h_s, &s_s, &v_s);
    (void)h_s;
    if (is_light) {
        double c = zas_clamp01(s_s / 0.52);
        double h_out = h_body + (h_spec - h_body) * (1.0 - c) * 0.4;
        double s_out = zas_clamp01(s_body * pow(c, 0.80) * 0.82);
        double v_base = v_scale + 0.18;
        if (v_base < 0.58) v_base = 0.58;
        if (v_base > 1.0)  v_base = 1.0;
        double v_out = zas_clamp01(v_base + (1.0 - v_base) * (1.0 - c));
        zas_hsv_to_rgb(h_out, s_out, v_out, ro, go, bo);
        return;
    }
    double c = zas_clamp01(s_s / s_ref);
    double spec_t = zas_smoothstep(0.88, 1.0, v_s) * (1.0 - 0.65 * c * c);
    double icon_w = zas_smoothstep(0.74, 0.99, v_s) * zas_smoothstep(0.50, 0.05, c);
    double h_out = h_body + (h_spec - h_body) * zas_smoothstep(0.88, 1.0, v_s);
    double s_target = s_body + (s_spec - s_body) * spec_t;
    double s_out = zas_clamp01(s_target * pow(c, s_gam) * (1.0 - 0.82 * icon_w));
    double v_body = v_scale * pow(v_s, v_gam);
    double v_out = zas_clamp01(v_body + (v_s - v_body) * (icon_w * (0.52 + w_lift) + spec_t * w_lift));
    zas_hsv_to_rgb(h_out, s_out, v_out, ro, go, bo);
}

static inline void zas_dot_dark_navy_transform(uint8_t r, uint8_t g, uint8_t b, uint8_t *ro, uint8_t *go, uint8_t *bo) {
    double h_s, s_s, v_s;
    zas_rgb_to_hsv(r, g, b, &h_s, &s_s, &v_s);
    (void)h_s;
    uint8_t minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double w = (double)minc / 255.0;
    double c = zas_clamp01(s_s / 0.77);
    double vb = zas_clamp01(0.44 * pow(v_s, 1.75));
    double sb = zas_clamp01(0.91 * pow(c, 0.35));
    double br = vb * (1.0 - sb);
    double bg = vb * (1.0 - sb * (52.0 / 60.0));
    double bb = vb;
    double sp = 0.76 * pow(w, 1.7);
    *ro = zas_clamp_u8_d(zas_clamp01(br + sp * 0.88) * 255.0);
    *go = zas_clamp_u8_d(zas_clamp01(bg + sp * 0.93) * 255.0);
    *bo = zas_clamp_u8_d(zas_clamp01(bb + sp * 1.00) * 255.0);
}

static inline void zas_dot_dark_black_transform(uint8_t r, uint8_t g, uint8_t b, uint8_t *ro, uint8_t *go, uint8_t *bo) {
    double h_s, s_s, v_s;
    zas_rgb_to_hsv(r, g, b, &h_s, &s_s, &v_s);
    (void)h_s; (void)s_s;
    uint8_t minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double w = (double)minc / 255.0;
    double vb = 0.19 * pow(v_s, 2.15);
    double sp = 0.74 * pow(w, 1.7);
    uint8_t v8 = zas_clamp_u8_d(zas_clamp01(vb + sp) * 255.0);
    *ro = v8; *go = v8; *bo = v8;
}

static inline void zas_hsv_dark_palette_transform(uint8_t r, uint8_t g, uint8_t b, int dst_col_id, int is_light,
                                                    uint8_t *ro, uint8_t *go, uint8_t *bo)
{
    double h_s, s_s, v_s;
    zas_rgb_to_hsv(r, g, b, &h_s, &s_s, &v_s);
    (void)h_s;
    if (dst_col_id == ZAS_COL_BLACK) {
        if (is_light) {
            double c = zas_clamp01(s_s / 0.52);
            double v_out = zas_clamp01(0.42 + 0.54 * (1.0 - c));
            zas_hsv_to_rgb(0.0, 0.0, v_out, ro, go, bo);
            return;
        }
        double icon_w = zas_smoothstep(0.60, 0.96, v_s) * zas_smoothstep(0.65, 0.08, s_s);
        double spec = zas_smoothstep(0.84, 1.0, v_s) * (1.0 - 0.5 * s_s);
        double lift = (icon_w > spec * 0.85) ? icon_w : (spec * 0.85);
        double v_body = 0.24 * pow(zas_clamp01(v_s), 1.75);
        double v_out = zas_clamp01(v_body + (0.90 - v_body) * lift);
        zas_hsv_to_rgb(0.0, 0.0, v_out, ro, go, bo);
        return;
    }
    if (dst_col_id == ZAS_COL_NAVY) {
        if (is_light) {
            double c = zas_clamp01(s_s / 0.52);
            double h_out = 228.0 + (218.0 - 228.0) * (1.0 - c);
            double s_out = zas_clamp01(0.72 * pow(c, 0.75));
            double v_out = zas_clamp01(0.66 + 0.34 * (1.0 - c));
            zas_hsv_to_rgb(h_out, s_out, v_out, ro, go, bo);
            return;
        }
        double icon_w = zas_smoothstep(0.62, 0.96, v_s) * zas_smoothstep(0.58, 0.08, s_s);
        double spec = zas_smoothstep(0.86, 1.0, v_s) * (1.0 - 0.55 * s_s);
        double m_h = (icon_w > spec) ? icon_w : spec;
        double m_s = (icon_w * 0.85 > spec * 0.70) ? (icon_w * 0.85) : (spec * 0.70);
        double m_v = (icon_w > spec * 0.82) ? icon_w : (spec * 0.82);
        double h_out = 230.0 + (218.0 - 230.0) * m_h;
        double s_body = 0.88 * (0.72 + 0.28 * zas_clamp01(s_s / 0.80));
        double s_out = zas_clamp01(s_body + (0.28 - s_body) * m_s);
        double v_body = 0.60 * pow(zas_clamp01(v_s), 1.22);
        double v_out = zas_clamp01(v_body + (0.92 - v_body) * m_v);
        zas_hsv_to_rgb(h_out, s_out, v_out, ro, go, bo);
        return;
    }
    if (dst_col_id == ZAS_COL_BROWN) {
        if (is_light) {
            double c = zas_clamp01(s_s / 0.52);
            double h_out = 26.0 + (34.0 - 26.0) * (1.0 - c);
            double s_out = zas_clamp01(0.62 * pow(c, 0.75));
            double v_out = zas_clamp01(0.72 + 0.28 * (1.0 - c));
            zas_hsv_to_rgb(h_out, s_out, v_out, ro, go, bo);
            return;
        }
        double icon_w = zas_smoothstep(0.62, 0.96, v_s) * zas_smoothstep(0.58, 0.08, s_s);
        double spec = zas_smoothstep(0.86, 1.0, v_s) * (1.0 - 0.55 * s_s);
        double m_h = (icon_w > spec) ? icon_w : spec;
        double m_s = (icon_w * 0.88 > spec * 0.72) ? (icon_w * 0.88) : (spec * 0.72);
        double m_v = (icon_w > spec * 0.82) ? icon_w : (spec * 0.82);
        double h_out = 26.0 + (34.0 - 26.0) * m_h;
        double s_body = 0.72 * (0.75 + 0.25 * zas_clamp01(s_s / 0.75));
        double s_out = zas_clamp01(s_body + (0.24 - s_body) * m_s);
        double v_body = 0.66 * pow(zas_clamp01(v_s), 1.18);
        double v_out = zas_clamp01(v_body + (0.93 - v_body) * m_v);
        zas_hsv_to_rgb(h_out, s_out, v_out, ro, go, bo);
        return;
    }
    *ro = r; *go = g; *bo = b;
}

static inline void zas_recolor_pixels_inplace(
    ZasImageLibImg *img,
    int dst_col_id,
    int is_ball,
    int is_light,
    int use_jcb_hsv,
    int skip_bg_corner
)
{
    if (!img || !img->mBits || img->mWidth <= 0 || img->mHeight <= 0) return;
    size_t npx = (size_t)img->mWidth * (size_t)img->mHeight;
    uint32_t *bits = img->mBits;
    int has_alpha = 0;
    for (size_t i = 0u; i < npx; ++i) {
        if ((bits[i] & 0xFF000000u) != 0u) { has_alpha = 1; break; }
    }
    uint32_t bg_rgb = bits[0] & 0x00FFFFFFu;
    for (size_t i = 0u; i < npx; ++i) {
        uint32_t px = bits[i];
        uint32_t a = px & 0xFF000000u;
        if (has_alpha && a == 0u) continue;
        if (skip_bg_corner && (px & 0x00FFFFFFu) == bg_rgb) continue;
        uint8_t r = (uint8_t)((px >> 16) & 0xFFu);
        uint8_t g = (uint8_t)((px >>  8) & 0xFFu);
        uint8_t b = (uint8_t)( px        & 0xFFu);
        if (is_ball && r < 2u && g < 2u && b < 2u) continue;
        if (!is_ball && dst_col_id == ZAS_COL_BROWN && r == 0u && g == 0u && b == 0u) continue;
        uint8_t ro = r, go = g, bo = b;
        if (dst_col_id == ZAS_COL_BLACK || dst_col_id == ZAS_COL_NAVY || dst_col_id == ZAS_COL_BROWN) {
            zas_hsv_dark_palette_transform(r, g, b, dst_col_id, is_light, &ro, &go, &bo);
        } else if (!is_ball && use_jcb_hsv) {
            zas_hsv_jcb_transform(r, g, b, dst_col_id, is_light, &ro, &go, &bo);
        } else {
            zas_affine_color_transform(r, g, b, dst_col_id, &ro, &go, &bo);
        }
        bits[i] = a | ((uint32_t)ro << 16) | ((uint32_t)go << 8) | (uint32_t)bo;
    }
}

/* ---------------- Bilinear Resize & Blending ---------------- */

static inline void zas_bilinear_resize(const uint32_t *src, int sw, int sh, uint32_t *dst, int dw, int dh)
{
    if (!src || !dst || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    for (int y = 0; y < dh; ++y) {
        double sy = (dh > 1) ? ((double)y * (double)(sh - 1) / (double)(dh - 1)) : 0.0;
        int y0 = (int)sy;
        int y1 = (y0 + 1 < sh) ? (y0 + 1) : y0;
        double fy = sy - (double)y0;
        for (int x = 0; x < dw; ++x) {
            double sx = (dw > 1) ? ((double)x * (double)(sw - 1) / (double)(dw - 1)) : 0.0;
            int x0 = (int)sx;
            int x1 = (x0 + 1 < sw) ? (x0 + 1) : x0;
            double fx = sx - (double)x0;
            uint32_t p00 = src[(size_t)y0 * (size_t)sw + (size_t)x0];
            uint32_t p10 = src[(size_t)y0 * (size_t)sw + (size_t)x1];
            uint32_t p01 = src[(size_t)y1 * (size_t)sw + (size_t)x0];
            uint32_t p11 = src[(size_t)y1 * (size_t)sw + (size_t)x1];
            uint32_t out = 0u;
            for (int shift = 0; shift <= 24; shift += 8) {
                double c00 = (double)((p00 >> shift) & 0xFFu);
                double c10 = (double)((p10 >> shift) & 0xFFu);
                double c01 = (double)((p01 >> shift) & 0xFFu);
                double c11 = (double)((p11 >> shift) & 0xFFu);
                double top = c00 + (c10 - c00) * fx;
                double bot = c01 + (c11 - c01) * fx;
                out |= ((uint32_t)zas_clamp_u8_d(top + (bot - top) * fy) << shift);
            }
            dst[(size_t)y * (size_t)dw + (size_t)x] = out;
        }
    }
}

static inline uint32_t zas_blend_over(uint32_t dst, uint32_t src)
{
    double sa = (double)((src >> 24) & 0xFFu) / 255.0;
    if (sa <= 0.0) return dst;
    if (sa >= 1.0) return src;
    double da = (double)((dst >> 24) & 0xFFu) / 255.0;
    double oa = sa + da * (1.0 - sa);
    if (oa <= 1e-6) return 0u;
    double sr = (double)((src >> 16) & 0xFFu), sg = (double)((src >> 8) & 0xFFu), sb = (double)(src & 0xFFu);
    double dr = (double)((dst >> 16) & 0xFFu), dg = (double)((dst >> 8) & 0xFFu), db = (double)(dst & 0xFFu);
    uint8_t r = zas_clamp_u8_d((sr * sa + dr * da * (1.0 - sa)) / oa);
    uint8_t g = zas_clamp_u8_d((sg * sa + dg * da * (1.0 - sa)) / oa);
    uint8_t b = zas_clamp_u8_d((sb * sa + db * da * (1.0 - sa)) / oa);
    uint8_t a = zas_clamp_u8_d(oa * 255.0);
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline uint32_t zas_argb_with_alpha(uint32_t rgb, double cov)
{
    uint8_t a = zas_clamp_u8_d(zas_clamp01(cov) * 255.0);
    return ((uint32_t)a << 24) | (rgb & 0x00FFFFFFu);
}

/* ---------------- Pure-Math 2D SDF Primitives ---------------- */

static inline double zas_sdf_circle(double px, double py, double cx, double cy, double rad)
{
    double dx = px - cx, dy = py - cy;
    return sqrt(dx * dx + dy * dy) - rad;
}

static inline double zas_sdf_rounded_box(double px, double py, double cx, double cy,
                                         double hw, double hh, double r)
{
    double qx = fabs(px - cx) - (hw - r);
    double qy = fabs(py - cy) - (hh - r);
    double ox = (qx > 0.0) ? qx : 0.0;
    double oy = (qy > 0.0) ? qy : 0.0;
    double inside = (qx > qy ? qx : qy);
    if (inside > 0.0) inside = 0.0;
    return sqrt(ox * ox + oy * oy) + inside - r;
}

static inline double zas_sdf_segment(double px, double py, double ax, double ay, double bx, double by)
{
    double pax = px - ax, pay = py - ay;
    double bax = bx - ax, bay = by - ay;
    double den = bax * bax + bay * bay;
    double h = (den > 1e-8) ? zas_clamp01((pax * bax + pay * bay) / den) : 0.0;
    double dx = pax - bax * h, dy = pay - bay * h;
    return sqrt(dx * dx + dy * dy);
}

static inline double zas_sdf_triangle(double px, double py,
                                      double ax, double ay, double bx, double by, double cx, double cy)
{
    double d1 = zas_sdf_segment(px, py, ax, ay, bx, by);
    double d2 = zas_sdf_segment(px, py, bx, by, cx, cy);
    double d3 = zas_sdf_segment(px, py, cx, cy, ax, ay);
    double dm = d1 < d2 ? (d1 < d3 ? d1 : d3) : (d2 < d3 ? d2 : d3);
    double s1 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
    double s2 = (cx - bx) * (py - by) - (cy - by) * (px - bx);
    double s3 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx);
    int inside = ((s1 >= 0.0 && s2 >= 0.0 && s3 >= 0.0) || (s1 <= 0.0 && s2 <= 0.0 && s3 <= 0.0));
    return inside ? -dm : dm;
}

/* Evaluates normalized [-1..1] SDF for 12 distinct colorblind ball emblems:
 *  0:Blue=Diamond, 1:Yellow=Star5, 2:Red=Triangle, 3:Green=Plus,
 *  4:Purple=Ring, 5:White=SquareFrame, 6:Orange=Hexagon, 7:Navy=Chevron,
 *  8:Cyan=Hourglass, 9:Black=CrossX, 10:Cream=Crescent, 11:Brown=Bullseye */
static inline double zas_colorblind_glyph_cov(int sym_idx, double nx, double ny, double aa)
{
    double d = 1.0;
    switch (sym_idx % 12) {
        case 0: /* Diamond */
            d = (fabs(nx) + fabs(ny)) * 0.7071 - 0.44;
            break;
        case 1: { /* 5-point Star */
            double ang = atan2(ny, nx) + 1.57079632679;
            double r = sqrt(nx * nx + ny * ny);
            double seg = 1.2566370614359; /* 2*pi/5 */
            double a = fmod(ang + 6.28318530718, seg) - seg * 0.5;
            double star_r = 0.62 - 0.30 * fabs(a) / (seg * 0.5);
            d = r - star_r;
            break;
        }
        case 2: /* Triangle */
            d = zas_sdf_triangle(nx, ny, 0.0, -0.58, 0.56, 0.46, -0.56, 0.46);
            break;
        case 3: { /* Plus */
            double h = zas_sdf_rounded_box(nx, ny, 0.0, 0.0, 0.56, 0.19, 0.05);
            double v = zas_sdf_rounded_box(nx, ny, 0.0, 0.0, 0.19, 0.56, 0.05);
            d = (h < v) ? h : v;
            break;
        }
        case 4: /* Ring */
            d = fabs(sqrt(nx * nx + ny * ny) - 0.44) - 0.13;
            break;
        case 5: { /* Square Frame */
            double outer = zas_sdf_rounded_box(nx, ny, 0.0, 0.0, 0.48, 0.48, 0.07);
            double inner = zas_sdf_rounded_box(nx, ny, 0.0, 0.0, 0.24, 0.24, 0.04);
            d = (outer > -inner) ? outer : -inner;
            break;
        }
        case 6: { /* Hexagon */
            double ax = fabs(nx), ay = fabs(ny);
            double d1 = ax * 0.8660254 + ay * 0.5;
            d = ((d1 > ay) ? d1 : ay) - 0.50;
            break;
        }
        case 7: { /* Up Chevron */
            double s1 = zas_sdf_segment(nx, ny, -0.50, 0.24, 0.0, -0.34) - 0.14;
            double s2 = zas_sdf_segment(nx, ny,  0.50, 0.24, 0.0, -0.34) - 0.14;
            d = (s1 < s2) ? s1 : s2;
            break;
        }
        case 8: { /* Hourglass */
            double t1 = zas_sdf_triangle(nx, ny, -0.46, -0.52, 0.46, -0.52, 0.0, 0.04);
            double t2 = zas_sdf_triangle(nx, ny, -0.46,  0.52, 0.46,  0.52, 0.0, -0.04);
            d = (t1 < t2) ? t1 : t2;
            break;
        }
        case 9: { /* Diagonal X Cross */
            double s1 = zas_sdf_segment(nx, ny, -0.44, -0.44, 0.44, 0.44) - 0.14;
            double s2 = zas_sdf_segment(nx, ny, -0.44,  0.44, 0.44, -0.44) - 0.14;
            d = (s1 < s2) ? s1 : s2;
            break;
        }
        case 10: { /* Crescent */
            double c1 = zas_sdf_circle(nx, ny, -0.08, 0.0, 0.52);
            double c2 = zas_sdf_circle(nx, ny,  0.22, -0.06, 0.44);
            d = (c1 > -c2) ? c1 : -c2;
            break;
        }
        default: { /* Bullseye */
            double ring = fabs(sqrt(nx * nx + ny * ny) - 0.46) - 0.10;
            double dot = sqrt(nx * nx + ny * ny) - 0.20;
            d = (ring < dot) ? ring : dot;
            break;
        }
    }
    if (aa < 1e-4) aa = 0.06;
    return zas_clamp01(0.5 - d / aa);
}

/* =========================================================================
 * Persistent cached_images/ JPEG cache helpers (.jpg + _*.jpg alpha pair)
 * Hierarchy: images/ (active mod) > cached_images/ > runtime math synth
 * ========================================================================= */
static inline int zas_write_jpg_pair(const char *dir, const char *stem, const uint32_t *argb, int w, int h, int skip_alpha_file)
{
    if (!dir || !dir[0] || !stem || !stem[0] || !argb || w <= 0 || h <= 0 || w > 4096 || h > 4096) return 0;

    size_t np = (size_t)w * (size_t)h;
    uint8_t *rgb = (uint8_t *)malloc(np * 3u);
    if (!rgb) return 0;

    int has_trans = 0;
    for (size_t i = 0; i < np; ++i) {
        uint32_t px = argb[i];
        uint32_t a = (px >> 24) & 0xFFu;
        if (a < 254u) has_trans = 1;
        rgb[i * 3u + 0] = (uint8_t)((px >> 16) & 0xFFu);
        rgb[i * 3u + 1] = (uint8_t)((px >>  8) & 0xFFu);
        rgb[i * 3u + 2] = (uint8_t)( px        & 0xFFu);
    }

    char p_rgb[MAX_PATH];
    snprintf(p_rgb, sizeof(p_rgb), "%s\\%s.jpg", dir, stem);
    int ok = (zac_write_jpeg_rgb(p_rgb, rgb, w, h, 90) > 0);

    size_t slen = strlen(stem);
    int is_alpha_stem = (stem[0] == '_' || (slen > 0 && stem[slen - 1] == '_'));
    if (ok && !skip_alpha_file && has_trans && !is_alpha_stem) {
        for (size_t i = 0; i < np; ++i) {
            uint8_t a = (uint8_t)((argb[i] >> 24) & 0xFFu);
            rgb[i * 3u + 0] = a;
            rgb[i * 3u + 1] = a;
            rgb[i * 3u + 2] = a;
        }
        char p_alp[MAX_PATH];
        snprintf(p_alp, sizeof(p_alp), "%s\\_%s.jpg", dir, stem);
        zac_write_jpeg_rgb(p_alp, rgb, w, h, 90);
    }

    free(rgb);
    return ok ? (has_trans && !skip_alpha_file && !is_alpha_stem ? 2 : 1) : 0;
}

static inline void zas_get_game_dir(char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    DWORD n = GetModuleFileNameA(NULL, out, (DWORD)cap);
    if (n == 0 || n >= cap) { out[0] = '\0'; return; }
    char *slash = strrchr(out, '\\');
    char *fslash = strrchr(out, '/');
    if (fslash && (!slash || fslash > slash)) slash = fslash;
    if (slash) *slash = '\0';
    else out[0] = '\0';
}

static inline ZasImageLibImg *zas_try_load_cached(ZasGetImageFn orig, const char *stem, int look_for_alpha)
{
    if (!orig || !stem || !stem[0]) return NULL;
    static const char *const k_exts[2] = { ".jpg", ".png" };
    char p[MAX_PATH], gdir[MAX_PATH] = {0};
    int found = 0;
    for (int i = 0; i < 2 && !found; ++i) {
        snprintf(p, sizeof(p), "cached_images\\%s%s", stem, k_exts[i]);
        DWORD attr = GetFileAttributesA(p);
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            found = 1;
            break;
        }
    }
    if (!found) {
        zas_get_game_dir(gdir, MAX_PATH);
        if (gdir[0]) {
            for (int i = 0; i < 2 && !found; ++i) {
                snprintf(p, sizeof(p), "%s\\cached_images\\%s%s", gdir, stem, k_exts[i]);
                DWORD attr = GetFileAttributesA(p);
                if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                    found = 1;
                    break;
                }
            }
        }
    }
    if (!found) return NULL;
    char req[180];
    snprintf(req, sizeof(req), "cached_images/%s", stem);
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, req);
    ZasImageLibImg *img = (ZasImageLibImg *)orig(&ms, look_for_alpha);
    if (img && (img->mWidth <= 0 || img->mHeight <= 0)) return NULL;
    return img;
}

static inline int zas_save_cached_image_ex(const char *stem, const ZasImageLibImg *img, int skip_alpha_file, ZHU_LogFn log_fn)
{
    if (!stem || !stem[0] || !img || !img->mBits || img->mWidth <= 0 || img->mHeight <= 0) return 0;
    CreateDirectoryA("cached_images", NULL);
    int res = zas_write_jpg_pair("cached_images", stem, img->mBits, img->mWidth, img->mHeight, skip_alpha_file);
    if (!res) {
        char gdir[MAX_PATH] = {0};
        zas_get_game_dir(gdir, MAX_PATH);
        if (gdir[0]) {
            char d[MAX_PATH];
            snprintf(d, sizeof(d), "%s\\cached_images", gdir);
            CreateDirectoryA(d, NULL);
            res = zas_write_jpg_pair(d, stem, img->mBits, img->mWidth, img->mHeight, skip_alpha_file);
        }
    }
    if (res && log_fn) {
        log_fn("[CACHE] Saved cached_images/%s.jpg %s (%dx%d)\n",
               stem, (res == 2) ? "(+alpha)" : "(unified/opaque)", img->mWidth, img->mHeight);
    }
    return (res > 0);
}

static inline int zas_save_cached_image(const char *stem, const ZasImageLibImg *img, ZHU_LogFn log_fn)
{
    return zas_save_cached_image_ex(stem, img, 0, log_fn);
}

#ifdef __cplusplus
}
#endif

#endif /* ZUMA_ALG_SYNTH_H */
