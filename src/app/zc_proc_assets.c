#include "zc_proc_assets.h"
#include "zc_proc_recipes.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void zc_proc_buf_free(ZcProcBuf *buf) {
    if (!buf) return;
    free(buf->data);
    buf->data = NULL;
    buf->w = 0;
    buf->h = 0;
}

static uint8_t clamp_u8_f(float v) {
    if (v <= 0.0f) return 0u;
    if (v >= 255.0f) return 255u;
    return (uint8_t)(v + 0.5f);
}

static float clamp_f(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static float soft_clip_f(float x, float lim) {
    float u = x / lim;
    if (u >= 10.0f) return lim;
    if (u <= -10.0f) return -lim;
    if (u > -1e-3f && u < 1e-3f) return x * (1.0f - u * u * 0.33333334f);
    float e2u = expf(2.0f * u);
    return lim * ((e2u - 1.0f) / (e2u + 1.0f));
}

static void hanning_interior(int n, float *w) {
    for (int i = 0; i < n; ++i) {
        w[i] = 0.5f * (1.0f - cosf((float)(2.0 * M_PI * (double)(i + 1) / (double)(n + 1))));
    }
}

static int reflect_idx(int i, int n) {
    if (n <= 1) return 0;
    while (i < 0 || i >= n) {
        if (i < 0) i = -i;
        if (i >= n) i = 2 * (n - 1) - i;
    }
    return i;
}

static void gauss_kernel_1d(float sigma, float *k, int *out_r) {
    int r = (sigma > 0.0f) ? (int)ceilf(3.0f * sigma) : 0;
    if (r < 1 && sigma > 0.0f) r = 1;
    if (r > 16) r = 16;
    *out_r = r;
    float sum = 0.0f;
    for (int x = -r; x <= r; ++x) {
        float v = (sigma > 0.0f) ? expf(-0.5f * ((float)x / sigma) * ((float)x / sigma)) : ((x == 0) ? 1.0f : 0.0f);
        k[x + r] = v;
        sum += v;
    }
    if (sum > 0.0f) {
        for (int i = 0; i < 2 * r + 1; ++i) k[i] /= sum;
    }
}

static void gauss_blur_1d_f32(const float *src, float *dst, int w, int h, float sigma, int axis) {
    float k[33];
    int r = 0;
    gauss_kernel_1d(sigma, k, &r);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float acc = 0.0f;
            for (int t = -r; t <= r; ++t) {
                int sy = (axis == 0) ? reflect_idx(y + t, h) : y;
                int sx = (axis == 1) ? reflect_idx(x + t, w) : x;
                acc += k[t + r] * src[sy * w + sx];
            }
            dst[y * w + x] = acc;
        }
    }
}

static void gauss_blur_2d_f32(const float *src, float *dst, int w, int h, float sigma) {
    float *tmp = (float *)malloc((size_t)w * (size_t)h * sizeof(float));
    if (!tmp) {
        memcpy(dst, src, (size_t)w * (size_t)h * sizeof(float));
        return;
    }
    gauss_blur_1d_f32(src, tmp, w, h, sigma, 1);
    gauss_blur_1d_f32(tmp, dst, w, h, sigma, 0);
    free(tmp);
}

/* ========================================================================= */
/* 1. Category A1 — 22 Menubar Tiles from Retail Menubar.jpg & _Menubar.gif  */
/* ========================================================================= */
static bool alloc_crop_24_8(const uint8_t *src, int sw, int sh, int x0, int y0, int w, int h, int bpp, ZcProcBuf *out) {
    if (!src || x0 < 0 || y0 < 0 || x0 + w > sw || y0 + h > sh) return false;
    out->w = w;
    out->h = h;
    out->data = (uint8_t *)malloc((size_t)w * (size_t)h * (size_t)bpp);
    if (!out->data) return false;
    for (int y = 0; y < h; ++y) {
        memcpy(out->data + (size_t)y * (size_t)w * (size_t)bpp,
               src + ((size_t)(y0 + y) * (size_t)sw + (size_t)x0) * (size_t)bpp,
               (size_t)w * (size_t)bpp);
    }
    return true;
}

static void hflip_copy(uint8_t *dst, const uint8_t *src, int w, int h, int bpp) {
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            memcpy(dst + ((size_t)y * (size_t)w + (size_t)x) * (size_t)bpp,
                   src + ((size_t)y * (size_t)w + (size_t)(w - 1 - x)) * (size_t)bpp,
                   (size_t)bpp);
        }
    }
}

static void hroll_copy(uint8_t *dst, const uint8_t *src, int w, int h, int shift, int bpp) {
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int sx = ((x - shift) % w + w) % w;
            memcpy(dst + ((size_t)y * (size_t)w + (size_t)x) * (size_t)bpp,
                   src + ((size_t)y * (size_t)w + (size_t)sx) * (size_t)bpp,
                   (size_t)bpp);
        }
    }
}

static bool build_repeated_tile_h(const uint8_t *tile, int tw, int th, int out_w, int bpp, ZcProcBuf *out) {
    out->w = out_w;
    out->h = th;
    out->data = (uint8_t *)malloc((size_t)out_w * (size_t)th * (size_t)bpp);
    if (!out->data) return false;
    for (int y = 0; y < th; ++y) {
        for (int x = 0; x < out_w; ++x) {
            int sx = x % tw;
            memcpy(out->data + ((size_t)y * (size_t)out_w + (size_t)x) * (size_t)bpp,
                   tile + ((size_t)y * (size_t)tw + (size_t)sx) * (size_t)bpp,
                   (size_t)bpp);
        }
    }
    return true;
}

bool zc_proc_synthesize_menubar_tiles(
    const uint8_t *mb_rgb, int mb_w, int mb_h,
    const uint8_t *mb_mask,
    ZcProcBuf out_rgb[11], ZcProcBuf out_mask[11]
) {
    if (!mb_rgb || !mb_mask || !out_rgb || !out_mask || mb_w < 640 || mb_h < 480) return false;
    memset(out_rgb, 0, 11 * sizeof(ZcProcBuf));
    memset(out_mask, 0, 11 * sizeof(ZcProcBuf));

    /* Slots [7..10]: 4 direct crop tiles (8 files total with masks) */
    static const int crop_rect[4][4] = {
        { 0,   88,  24, 15 }, /* [7]  pillar_l */
        { 616, 90,  24, 15 }, /* [8]  pillar_r */
        { 188, 456, 15, 24 }, /* [9]  bottom_l */
        { 362, 456, 15, 24 }, /* [10] bottom_r */
    };
    for (int i = 0; i < 4; ++i) {
        if (!alloc_crop_24_8(mb_rgb, mb_w, mb_h, crop_rect[i][0], crop_rect[i][1], crop_rect[i][2], crop_rect[i][3], 3, &out_rgb[7 + i]) ||
            !alloc_crop_24_8(mb_mask, mb_w, mb_h, crop_rect[i][0], crop_rect[i][1], crop_rect[i][2], crop_rect[i][3], 1, &out_mask[7 + i])) {
            goto fail;
        }
    }

    /* Slot [5]: swirl_26px_b = flip_h(crop(370, 0, 26, 42)) */
    ZcProcBuf raw26_r = {0}, raw26_m = {0};
    if (!alloc_crop_24_8(mb_rgb, mb_w, mb_h, 370, 0, 26, 42, 3, &raw26_r) ||
        !alloc_crop_24_8(mb_mask, mb_w, mb_h, 370, 0, 26, 42, 1, &raw26_m)) {
        zc_proc_buf_free(&raw26_r); zc_proc_buf_free(&raw26_m);
        goto fail;
    }
    out_rgb[5].w = 26; out_rgb[5].h = 42; out_rgb[5].data = (uint8_t *)malloc(26u * 42u * 3u);
    out_mask[5].w = 26; out_mask[5].h = 42; out_mask[5].data = (uint8_t *)malloc(26u * 42u);
    out_rgb[6].w = 26; out_rgb[6].h = 42; out_rgb[6].data = (uint8_t *)malloc(26u * 42u * 3u);
    out_mask[6].w = 26; out_mask[6].h = 42; out_mask[6].data = (uint8_t *)malloc(26u * 42u);
    if (!out_rgb[5].data || !out_mask[5].data || !out_rgb[6].data || !out_mask[6].data) {
        zc_proc_buf_free(&raw26_r); zc_proc_buf_free(&raw26_m);
        goto fail;
    }
    hflip_copy(out_rgb[5].data, raw26_r.data, 26, 42, 3);
    hflip_copy(out_mask[5].data, raw26_m.data, 26, 42, 1);
    /* Slot [6]: swirl_26px_c = roll_h(raw26, +12) */
    hroll_copy(out_rgb[6].data, raw26_r.data, 26, 42, 12, 3);
    hroll_copy(out_mask[6].data, raw26_m.data, 26, 42, 12, 1);
    zc_proc_buf_free(&raw26_r);
    zc_proc_buf_free(&raw26_m);

    /* Slot [4]: swirl_15px = crop(119, 0, 15, 42) + 1px bevel cleanup + shadow taper */
    if (!alloc_crop_24_8(mb_rgb, mb_w, mb_h, 119, 0, 15, 42, 3, &out_rgb[4]) ||
        !alloc_crop_24_8(mb_mask, mb_w, mb_h, 119, 0, 15, 42, 1, &out_mask[4])) {
        goto fail;
    }
    for (int y = 12; y < 28; ++y) {
        for (int c = 0; c < 3; ++c) {
            float vL = 0.7f * (float)out_rgb[4].data[(y * 15 + 1) * 3 + c] + 0.3f * (float)out_rgb[4].data[(y * 15 + 2) * 3 + c];
            float vR = 0.7f * (float)out_rgb[4].data[(y * 15 + 13) * 3 + c] + 0.3f * (float)out_rgb[4].data[(y * 15 + 12) * 3 + c];
            out_rgb[4].data[(y * 15 + 0) * 3 + c]  = clamp_u8_f(vL);
            out_rgb[4].data[(y * 15 + 14) * 3 + c] = clamp_u8_f(vR);
        }
    }
    for (int y = 20; y < 42; ++y) {
        float lin = 1.0f - (float)(y - 19) / 14.0f;
        float decay = (lin > 0.0f) ? powf(lin, 1.35f) : 0.0f;
        float a_lin = 1.0f - (float)(y - 18) / 17.0f;
        float a_est = 255.0f * ((a_lin > 0.0f) ? a_lin : 0.0f);
        for (int x = 0; x < 15; ++x) {
            for (int c = 0; c < 3; ++c) {
                float ref_v = (float)out_rgb[4].data[(18 * 15 + x) * 3 + c] * decay * 0.85f;
                float cur_v = (float)out_rgb[4].data[(y * 15 + x) * 3 + c];
                out_rgb[4].data[(y * 15 + x) * 3 + c] = clamp_u8_f((cur_v > ref_v) ? cur_v : ref_v);
            }
            float cur_a = (float)out_mask[4].data[y * 15 + x];
            out_mask[4].data[y * 15 + x] = clamp_u8_f(0.5f * cur_a + 0.5f * a_est);
        }
    }

    /* Slots [0..3]: bridges a (30), b (77), c (57), d (45) */
    uint8_t *s15d_rgb   = (uint8_t *)malloc(15u * 42u * 3u);
    uint8_t *s15d_mask  = (uint8_t *)malloc(15u * 42u);
    uint8_t *tmp_flip_r = (uint8_t *)malloc(15u * 42u * 3u);
    uint8_t *tmp_flip_m = (uint8_t *)malloc(15u * 42u);
    if (!s15d_rgb || !s15d_mask || !tmp_flip_r || !tmp_flip_m) {
        free(s15d_rgb); free(s15d_mask); free(tmp_flip_r); free(tmp_flip_m);
        goto fail;
    }
    hflip_copy(tmp_flip_r, out_rgb[4].data, 15, 42, 3);
    hflip_copy(tmp_flip_m, out_mask[4].data, 15, 42, 1);
    hroll_copy(s15d_rgb, tmp_flip_r, 15, 42, 5, 3);
    hroll_copy(s15d_mask, tmp_flip_m, 15, 42, 5, 1);
    free(tmp_flip_r);
    free(tmp_flip_m);

    bool ok_b = build_repeated_tile_h(out_rgb[4].data,  15, 42, 30, 3, &out_rgb[0]) &&
                build_repeated_tile_h(out_mask[4].data, 15, 42, 30, 1, &out_mask[0]) &&
                build_repeated_tile_h(out_rgb[5].data,  26, 42, 77, 3, &out_rgb[1]) &&
                build_repeated_tile_h(out_mask[5].data, 26, 42, 77, 1, &out_mask[1]) &&
                build_repeated_tile_h(out_rgb[6].data,  26, 42, 57, 3, &out_rgb[2]) &&
                build_repeated_tile_h(out_mask[6].data, 26, 42, 57, 1, &out_mask[2]) &&
                build_repeated_tile_h(s15d_rgb,         15, 42, 45, 3, &out_rgb[3]) &&
                build_repeated_tile_h(s15d_mask,        15, 42, 45, 1, &out_mask[3]);
    free(s15d_rgb);
    free(s15d_mask);
    if (!ok_b) {
        goto fail;
    }
    return true;

fail:
    for (int i = 0; i < 11; ++i) {
        zc_proc_buf_free(&out_rgb[i]);
        zc_proc_buf_free(&out_mask[i]);
    }
    return false;
}

/* ========================================================================= */
/* 2. Category A3 — tut_mouse_m.jpg (40x29)                                  */
/* ========================================================================= */
bool zc_proc_generate_tut_mouse_m(const uint8_t *tr_rgb, int w, int h, uint8_t *out_rgb) {
    if (!tr_rgb || !out_rgb || w < 40 || h < 29) return false;
    memcpy(out_rgb, tr_rgb, (size_t)w * (size_t)h * 3u);

    /* Copy neutral right half (x=20..39) to left half (x=0..19) */
    for (int y = 0; y < 29; ++y) {
        memcpy(out_rgb + ((size_t)y * 40u) * 3u,
               tr_rgb + ((size_t)y * 40u + 20u) * 3u,
               20u * 3u);
    }

    static const float groove_x8[9] = { 0.95f, 0.32f, 0.45f, 0.51f, 0.51f, 0.52f, 0.52f, 0.53f, 0.67f };
    for (int y = 3; y <= 10; ++y) {
        float sc = (y == 3) ? 0.95f : ((y < 10) ? 0.85f : 0.84f);
        for (int c = 0; c < 3; ++c) {
            out_rgb[(y * 40 + 7) * 3 + c] = clamp_u8_f(roundf((float)out_rgb[(y * 40 + 7) * 3 + c] * sc));
        }
    }
    for (int y = 2; y <= 10; ++y) {
        float f = groove_x8[y - 2];
        for (int c = 0; c < 3; ++c) {
            out_rgb[(y * 40 + 8) * 3 + c]  = clamp_u8_f(roundf((float)out_rgb[(y * 40 + 8) * 3 + c] * f));
            out_rgb[(y * 40 + 28) * 3 + c] = clamp_u8_f(roundf((float)out_rgb[(y * 40 + 28) * 3 + c] * f));
        }
    }

    static const uint8_t cap1[3] = { 27u, 27u, 27u };
    static const uint8_t cap2[3] = { 50u, 50u, 50u };
    memcpy(out_rgb + (1 * 40 + 9) * 3, cap1, 3);
    memcpy(out_rgb + (1 * 40 + 29) * 3, cap1, 3);
    memcpy(out_rgb + (2 * 40 + 9) * 3, cap2, 3);
    memcpy(out_rgb + (2 * 40 + 29) * 3, cap2, 3);

    for (int y = 1; y <= 10; ++y) {
        for (int x = 29; x <= 31; ++x) {
            uint8_t *dst = out_rgb + (y * 40 + x) * 3;
            if (x == 29 && (y == 1 || y == 2)) continue;
            if (x == 31 && y == 1) { dst[0] = 68u; dst[1] = 44u; dst[2] = 44u; continue; }
            if (x == 31 && y == 2) { dst[0] = 76u; dst[1] = 74u; dst[2] = 77u; continue; }
            const uint8_t *sp = tr_rgb + (y * 40 + x) * 3;
            float L = 0.299f * (float)sp[0] + 0.587f * (float)sp[1] + 0.114f * (float)sp[2];
            if (y == 10) {
                dst[0] = clamp_u8_f(L * 1.15f + 18.0f);
                dst[1] = clamp_u8_f(L * 0.78f);
                dst[2] = clamp_u8_f(L * 0.78f);
            } else if (y <= 2) {
                dst[0] = clamp_u8_f(L * 0.90f + 100.0f);
                dst[1] = 36u;
                dst[2] = 36u;
            } else {
                dst[0] = clamp_u8_f(185.0f + 0.25f * L);
                dst[1] = clamp_u8_f(34.0f + 0.12f * L);
                dst[2] = clamp_u8_f(34.0f + 0.12f * L);
            }
        }
    }
    return true;
}

/* ========================================================================= */
/* 3. Category A2 — helpfront_dev.jpg, _helpfront_dev.gif, helpback_dev.jpg  */
/* ========================================================================= */
static void apply_help_top_slices(
    const uint8_t *src, uint8_t *dst, int bpp,
    const ZcSliceOp *ops, int n_ops, int sw, int step
) {
    const int W = 640, H = 70, bx = 188, tw = 452 - 188;
    float *acc = (float *)calloc((size_t)H * (size_t)tw * (size_t)bpp, sizeof(float));
    float *wgt = (float *)calloc((size_t)H * (size_t)tw, sizeof(float));
    float hw[16];
    hanning_interior(sw, hw);
    if (!acc || !wgt) { free(acc); free(wgt); return; }

    for (int oi = 0; oi < n_ops; ++oi) {
        int rx = oi * step;
        if (oi == n_ops - 1) rx = tw - sw;
        int di = ops[oi].donor_fl & 0x3Fu;
        int fl = (ops[oi].donor_fl >> 7) & 1;
        int d_x0 = (di == 0) ? 45 : 452;
        int sx0 = d_x0 + (int)ops[oi].src_pos;
        for (int y = 0; y < H; ++y) {
            for (int lx = 0; lx < sw; ++lx) {
                int sx = sx0 + (fl ? (sw - 1 - lx) : lx);
                float w = hw[lx];
                wgt[y * tw + rx + lx] += w;
                for (int c = 0; c < bpp; ++c) {
                    acc[(y * tw + rx + lx) * bpp + c] += (float)src[(y * W + sx) * bpp + c] * w;
                }
            }
        }
    }
    for (int y = 0; y < H; ++y) {
        for (int rx = 0; rx < tw; ++rx) {
            float w = wgt[y * tw + rx];
            if (w < 1e-6f) w = 1e-6f;
            for (int c = 0; c < bpp; ++c) {
                dst[(y * W + (bx + rx)) * bpp + c] = clamp_u8_f(acc[(y * tw + rx) * bpp + c] / w);
            }
        }
    }
    free(acc); free(wgt);
}

static void apply_help_lr_slices(
    const uint8_t *src, uint8_t *dst, int bpp,
    int x0, int x1, const ZcSliceOp *ops, int n_ops, int sh, int step
) {
    const int W = 640, by = 220, bh = 74, bw = x1 - x0;
    float *acc = (float *)calloc((size_t)bh * (size_t)bw * (size_t)bpp, sizeof(float));
    float *wgt = (float *)calloc((size_t)bh * (size_t)bw, sizeof(float));
    float hh[16];
    hanning_interior(sh, hh);
    if (!acc || !wgt) { free(acc); free(wgt); return; }

    for (int oi = 0; oi < n_ops; ++oi) {
        int ry = oi * step;
        if (oi == n_ops - 1) ry = bh - sh;
        int fl = (ops[oi].donor_fl >> 7) & 1;
        int sy0 = (int)ops[oi].src_pos;
        for (int ly = 0; ly < sh; ++ly) {
            int sy = sy0 + (fl ? (sh - 1 - ly) : ly);
            float w = hh[ly];
            for (int x = 0; x < bw; ++x) {
                wgt[(ry + ly) * bw + x] += w;
                for (int c = 0; c < bpp; ++c) {
                    acc[((ry + ly) * bw + x) * bpp + c] += (float)src[(sy * W + (x0 + x)) * bpp + c] * w;
                }
            }
        }
    }
    for (int ry = 0; ry < bh; ++ry) {
        for (int x = 0; x < bw; ++x) {
            float w = wgt[ry * bw + x];
            if (w < 1e-6f) w = 1e-6f;
            for (int c = 0; c < bpp; ++c) {
                dst[((by + ry) * W + (x0 + x)) * bpp + c] = clamp_u8_f(acc[(ry * bw + x) * bpp + c] / w);
            }
        }
    }
    free(acc); free(wgt);
}

static void apply_help_bot_slices(
    const uint8_t *src, uint8_t *dst, int bpp,
    int bx0, int bx1, const ZcSliceOp *ops, int n_ops, int sw, int step
) {
    const int W = 640, by = 404, bh = 448 - 404, bw = bx1 - bx0;
    float *acc = (float *)calloc((size_t)bh * (size_t)bw * (size_t)bpp, sizeof(float));
    float *wgt = (float *)calloc((size_t)bh * (size_t)bw, sizeof(float));
    float hw[16];
    hanning_interior(sw, hw);
    if (!acc || !wgt) { free(acc); free(wgt); return; }

    for (int oi = 0; oi < n_ops; ++oi) {
        int rx = oi * step;
        if (oi == n_ops - 1) rx = bw - sw;
        int fl = (ops[oi].donor_fl >> 7) & 1;
        int sx0 = (int)ops[oi].src_pos;
        for (int y = 0; y < bh; ++y) {
            for (int lx = 0; lx < sw; ++lx) {
                int sx = sx0 + (fl ? (sw - 1 - lx) : lx);
                float w = hw[lx];
                wgt[y * bw + rx + lx] += w;
                for (int c = 0; c < bpp; ++c) {
                    acc[(y * bw + rx + lx) * bpp + c] += (float)src[((by + y) * W + sx) * bpp + c] * w;
                }
            }
        }
    }
    for (int y = 0; y < bh; ++y) {
        for (int rx = 0; rx < bw; ++rx) {
            float w = wgt[y * bw + rx];
            if (w < 1e-6f) w = 1e-6f;
            for (int c = 0; c < bpp; ++c) {
                dst[((by + y) * W + (bx0 + rx)) * bpp + c] = clamp_u8_f(acc[(y * bw + rx) * bpp + c] / w);
            }
        }
    }
    free(acc); free(wgt);
}

bool zc_proc_generate_help_dev(
    const uint8_t *hf_rgb, const uint8_t *hfa_gray, const uint8_t *hb_rgb,
    uint8_t *out_hf_rgb, uint8_t *out_hfa_gray, uint8_t *out_hb_rgb
) {
    if (!hf_rgb || !hfa_gray || !hb_rgb || !out_hf_rgb || !out_hfa_gray || !out_hb_rgb) return false;

    const int HF_W = 640, HF_H = 480;
    memcpy(out_hf_rgb, hf_rgb, (size_t)HF_W * (size_t)HF_H * 3u);
    memcpy(out_hfa_gray, hfa_gray, (size_t)HF_W * (size_t)HF_H);

    /* Clear 4 inner divider bars strictly inside the black window */
    static const int bars[4][4] = {
        { 220, 294, 21, 617 },
        { 68,  240, 292, 348 },
        { 270, 408, 188, 252 },
        { 270, 408, 393, 457 }
    };
    for (int b = 0; b < 4; ++b) {
        for (int y = bars[b][0]; y < bars[b][1]; ++y) {
            memset(out_hf_rgb + ((size_t)y * (size_t)HF_W + (size_t)bars[b][2]) * 3u, 0, (size_t)(bars[b][3] - bars[b][2]) * 3u);
            memset(out_hfa_gray + (size_t)y * (size_t)HF_W + (size_t)bars[b][2], 0, (size_t)(bars[b][3] - bars[b][2]));
        }
    }

    /* Decoupled RGB (12px step 6: 43+12+12+11+11 = 89) & Alpha (8px step 4: 65+18+18+16+16 = 133) */
    apply_help_top_slices(hf_rgb,   out_hf_rgb,   3, zc_hf_rgb_ops + 0,  43, 12, 6);
    apply_help_lr_slices (hf_rgb,   out_hf_rgb,   3, 0,   24,  zc_hf_rgb_ops + 43, 12, 12, 6);
    apply_help_lr_slices (hf_rgb,   out_hf_rgb,   3, 615, 640, zc_hf_rgb_ops + 55, 12, 12, 6);
    apply_help_bot_slices(hf_rgb,   out_hf_rgb,   3, 186, 254, zc_hf_rgb_ops + 67, 11, 12, 6);
    apply_help_bot_slices(hf_rgb,   out_hf_rgb,   3, 391, 459, zc_hf_rgb_ops + 78, 11, 12, 6);

    apply_help_top_slices(hfa_gray, out_hfa_gray, 1, zc_hf_alpha_ops + 0,   65, 8, 4);
    apply_help_lr_slices (hfa_gray, out_hfa_gray, 1, 0,   24,  zc_hf_alpha_ops + 65,  18, 8, 4);
    apply_help_lr_slices (hfa_gray, out_hfa_gray, 1, 615, 640, zc_hf_alpha_ops + 83,  18, 8, 4);
    apply_help_bot_slices(hfa_gray, out_hfa_gray, 1, 186, 254, zc_hf_alpha_ops + 101, 16, 8, 4);
    apply_help_bot_slices(hfa_gray, out_hfa_gray, 1, 391, 459, zc_hf_alpha_ops + 117, 16, 8, 4);

    /* HelpBack 618x363 */
    const int HB_W = 618, HB_H = 363;
    memcpy(out_hb_rgb, hb_rgb, (size_t)HB_W * (size_t)HB_H * 3u);
    uint8_t *fill_mask = (uint8_t *)calloc((size_t)HB_W * (size_t)HB_H, 1);
    float *acc_hb = (float *)malloc((size_t)HB_W * (size_t)HB_H * 3u * sizeof(float));
    float *w_hb   = (float *)malloc((size_t)HB_W * (size_t)HB_H * sizeof(float));
    if (!fill_mask || !acc_hb || !w_hb) {
        free(fill_mask); free(acc_hb); free(w_hb);
        return false;
    }
    for (int i = 0; i < HB_W * HB_H; ++i) {
        w_hb[i] = 1e-4f;
        acc_hb[i * 3 + 0] = (float)hb_rgb[i * 3 + 0] * 1e-4f;
        acc_hb[i * 3 + 1] = (float)hb_rgb[i * 3 + 1] * 1e-4f;
        acc_hb[i * 3 + 2] = (float)hb_rgb[i * 3 + 2] * 1e-4f;
    }
    static const int hb_bars[4][4] = {
        { 194, 216, 0, 618 }, { 0, 196, 296, 318 }, { 214, 363, 194, 218 }, { 214, 363, 398, 424 }
    };
    for (int b = 0; b < 4; ++b) {
        int y0 = (hb_bars[b][0] > 2) ? (hb_bars[b][0] - 2) : 0;
        int y1 = (hb_bars[b][1] + 2 < HB_H) ? (hb_bars[b][1] + 2) : HB_H;
        int x0 = (hb_bars[b][2] > 2) ? (hb_bars[b][2] - 2) : 0;
        int x1 = (hb_bars[b][3] + 2 < HB_W) ? (hb_bars[b][3] + 2) : HB_W;
        for (int y = y0; y < y1; ++y) {
            memset(fill_mask + (size_t)y * (size_t)HB_W + (size_t)x0, 1, (size_t)(x1 - x0));
        }
    }

    float hw12[12];
    hanning_interior(12, hw12);
    for (int i = 0; i < 570; ++i) {
        int dy = (int)zc_hb_ops[i].dy;
        int dx = (int)zc_hb_ops[i].dx;
        int sy = (int)zc_hb_ops[i].sy;
        int sx = (int)(zc_hb_ops[i].sx_fl & 0x7FFFu);
        int fl = (int)((zc_hb_ops[i].sx_fl >> 15) & 1u);
        for (int ly = 0; ly < 12; ++ly) {
            for (int lx = 0; lx < 12; ++lx) {
                float w = hw12[ly] * hw12[lx];
                int rx = sx + (fl ? (11 - lx) : lx);
                int di_px = (dy + ly) * HB_W + (dx + lx);
                int si_px = (sy + ly) * HB_W + rx;
                w_hb[di_px] += w;
                acc_hb[di_px * 3 + 0] += (float)hb_rgb[si_px * 3 + 0] * w;
                acc_hb[di_px * 3 + 1] += (float)hb_rgb[si_px * 3 + 1] * w;
                acc_hb[di_px * 3 + 2] += (float)hb_rgb[si_px * 3 + 2] * w;
            }
        }
    }
    for (int i = 0; i < HB_W * HB_H; ++i) {
        if (fill_mask[i]) {
            float w = w_hb[i];
            out_hb_rgb[i * 3 + 0] = clamp_u8_f(acc_hb[i * 3 + 0] / w);
            out_hb_rgb[i * 3 + 1] = clamp_u8_f(acc_hb[i * 3 + 1] / w);
            out_hb_rgb[i * 3 + 2] = clamp_u8_f(acc_hb[i * 3 + 2] / w);
        }
    }
    free(fill_mask); free(acc_hb); free(w_hb);
    return true;
}

/* ========================================================================= */
/* 4. Category B — Shared DP-Seam & Hann Quilter + Detail Enhancement        */
/* ========================================================================= */
static void compute_min_seam_v(const float *e, int bh, int ov, float *mask, int bs) {
    float dp[16 * 16];
    int bt[16 * 16];
    for (int c = 0; c < ov; ++c) dp[c] = e[c];
    for (int r = 1; r < bh; ++r) {
        for (int c = 0; c < ov; ++c) {
            int c0 = (c > 0) ? (c - 1) : 0;
            int c1 = (c + 1 < ov) ? (c + 1) : (ov - 1);
            int best_c = c0;
            float best_v = dp[(r - 1) * ov + c0];
            for (int k = c0 + 1; k <= c1; ++k) {
                if (dp[(r - 1) * ov + k] < best_v) {
                    best_v = dp[(r - 1) * ov + k];
                    best_c = k;
                }
            }
            dp[r * ov + c] = e[r * ov + c] + best_v;
            bt[r * ov + c] = best_c;
        }
    }
    int path[16];
    int cur = 0;
    for (int c = 1; c < ov; ++c) {
        if (dp[(bh - 1) * ov + c] < dp[(bh - 1) * ov + cur]) cur = c;
    }
    path[bh - 1] = cur;
    for (int r = bh - 2; r >= 0; --r) {
        path[r] = bt[(r + 1) * ov + path[r + 1]];
    }
    for (int r = 0; r < bh; ++r) {
        int cut = path[r];
        for (int c = 0; c < cut; ++c) mask[r * bs + c] = 0.0f;
        if (mask[r * bs + cut] > 0.5f) mask[r * bs + cut] = 0.5f;
    }
}

static void compute_min_seam_h(const float *e, int ov, int bw, float *mask, int bs) {
    float dp[16 * 16];
    int bt[16 * 16];
    for (int r = 0; r < ov; ++r) dp[r * bw + 0] = e[r * bw + 0];
    for (int c = 1; c < bw; ++c) {
        for (int r = 0; r < ov; ++r) {
            int r0 = (r > 0) ? (r - 1) : 0;
            int r1 = (r + 1 < ov) ? (r + 1) : (ov - 1);
            int best_r = r0;
            float best_v = dp[r0 * bw + (c - 1)];
            for (int k = r0 + 1; k <= r1; ++k) {
                if (dp[k * bw + (c - 1)] < best_v) {
                    best_v = dp[k * bw + (c - 1)];
                    best_r = k;
                }
            }
            dp[r * bw + c] = e[r * bw + c] + best_v;
            bt[r * bw + c] = best_r;
        }
    }
    int path[16];
    int cur = 0;
    for (int r = 1; r < ov; ++r) {
        if (dp[r * bw + (bw - 1)] < dp[cur * bw + (bw - 1)]) cur = r;
    }
    path[bw - 1] = cur;
    for (int c = bw - 2; c >= 0; --c) {
        path[c] = bt[path[c + 1] * bw + (c + 1)];
    }
    for (int c = 0; c < bw; ++c) {
        int cut = path[c];
        for (int r = 0; r < cut; ++r) mask[r * bs + c] = 0.0f;
        if (mask[cut * bs + c] > 0.5f) mask[cut * bs + c] = 0.5f;
    }
}

static bool run_quilt_rgb(
    int W, int H, const ZcProcImg *donors, int n_donors,
    const ZcPatchRgbOp *ops, int bs, int step, bool use_dp, float *out_f32
) {
    int ys[64], xs[128], ny = 0, nx = 0;
    for (int y = 0; y < H - bs; y += step) ys[ny++] = y;
    ys[ny++] = H - bs;
    for (int x = 0; x < W - bs; x += step) xs[nx++] = x;
    xs[nx++] = W - bs;

    float *acc = NULL, *wgt = NULL;
    float hw[16];
    if (!use_dp) {
        acc = (float *)calloc((size_t)W * (size_t)H * 3u, sizeof(float));
        wgt = (float *)calloc((size_t)W * (size_t)H, sizeof(float));
        if (!acc || !wgt) { free(acc); free(wgt); return false; }
        hanning_interior(bs, hw);
    } else {
        memset(out_f32, 0, (size_t)W * (size_t)H * 3u * sizeof(float));
    }

    const int bs2 = bs * bs;
    float *q_scratch = (float *)malloc((size_t)(16 * 16 * 7) * sizeof(float));
    if (!q_scratch) { free(acc); free(wgt); return false; }
    float *patch  = q_scratch;                    /* 16*16*3 */
    float *mask   = q_scratch + 16 * 16 * 3;      /* 16*16 */
    float *mask_s = q_scratch + 16 * 16 * 4;      /* 16*16 */
    float *ev     = q_scratch + 16 * 16 * 5;      /* 16*16 */
    float *eh     = q_scratch + 16 * 16 * 6;      /* 16*16 */
    int oi = 0;
    for (int ri = 0; ri < ny; ++ri) {
        int y = ys[ri];
        int ov_top = (ri > 0) ? (ys[ri - 1] + bs - y) : 0;
        for (int ci = 0; ci < nx; ++ci) {
            int x = xs[ci];
            int ov_left = (ci > 0) ? (xs[ci - 1] + bs - x) : 0;
            const ZcPatchRgbOp *op = &ops[oi++];
            int di = (int)(op->donor_fl & 0x3Fu);
            int hfl = (op->donor_fl >> 7) & 1;
            int vfl = (op->donor_fl >> 6) & 1;
            if (di >= n_donors || !donors[di].data) {
                free(q_scratch); free(acc); free(wgt);
                return false;
            }
            const ZcProcImg *dn = &donors[di];
            float bm[3] = {0.0f, 0.0f, 0.0f};
            for (int ly = 0; ly < bs; ++ly) {
                int sy = (int)op->sy + (vfl ? (bs - 1 - ly) : ly);
                for (int lx = 0; lx < bs; ++lx) {
                    int sx = (int)op->sx + (hfl ? (bs - 1 - lx) : lx);
                    const uint8_t *sp = dn->data + (sy * dn->w + sx) * 3;
                    for (int c = 0; c < 3; ++c) {
                        float v = (float)sp[c];
                        patch[(ly * bs + lx) * 3 + c] = v;
                        bm[c] += v;
                    }
                }
            }
            float var_c[3] = {0.0f, 0.0f, 0.0f};
            for (int c = 0; c < 3; ++c) bm[c] /= (float)bs2;
            for (int p = 0; p < bs2; ++p) {
                for (int c = 0; c < 3; ++c) {
                    float d = patch[p * 3 + c] - bm[c];
                    var_c[c] += d * d;
                }
            }
            for (int c = 0; c < 3; ++c) {
                float std_c = sqrtf(var_c[c] / (float)bs2) + 2.0f;
                (void)std_c;
                float gain = (float)op->gain_q[c] * 0.01f;
                float tm = (float)op->tm[c];
                for (int p = 0; p < bs2; ++p) {
                    patch[p * 3 + c] = clamp_f((patch[p * 3 + c] - bm[c]) * gain + tm, 0.0f, 255.0f);
                }
            }

            if (!use_dp) {
                for (int ly = 0; ly < bs; ++ly) {
                    for (int lx = 0; lx < bs; ++lx) {
                        float w = hw[ly] * hw[lx];
                        int dp_idx = (y + ly) * W + (x + lx);
                        wgt[dp_idx] += w;
                        for (int c = 0; c < 3; ++c) {
                            acc[dp_idx * 3 + c] += patch[(ly * bs + lx) * 3 + c] * w;
                        }
                    }
                }
            } else {
                for (int p = 0; p < bs2; ++p) mask[p] = 1.0f;
                if (ov_left > 0) {
                    for (int ly = 0; ly < bs; ++ly) {
                        for (int lx = 0; lx < ov_left; ++lx) {
                            int ci_px = (y + ly) * W + (x + lx);
                            float e_sum = 0.0f;
                            for (int c = 0; c < 3; ++c) {
                                float d = out_f32[ci_px * 3 + c] - patch[(ly * bs + lx) * 3 + c];
                                e_sum += d * d;
                            }
                            ev[ly * ov_left + lx] = e_sum / 3.0f;
                        }
                    }
                    compute_min_seam_v(ev, bs, ov_left, mask, bs);
                }
                if (ov_top > 0) {
                    for (int ly = 0; ly < ov_top; ++ly) {
                        for (int lx = 0; lx < bs; ++lx) {
                            int ci_px = (y + ly) * W + (x + lx);
                            float e_sum = 0.0f;
                            for (int c = 0; c < 3; ++c) {
                                float d = out_f32[ci_px * 3 + c] - patch[(ly * bs + lx) * 3 + c];
                                e_sum += d * d;
                            }
                            eh[ly * bs + lx] = e_sum / 3.0f;
                        }
                    }
                    compute_min_seam_h(eh, ov_top, bs, mask, bs);
                }
                if (ov_left > 0 || ov_top > 0) {
                    gauss_blur_2d_f32(mask, mask_s, bs, bs, 0.75f);
                } else {
                    memcpy(mask_s, mask, (size_t)bs2 * sizeof(float));
                }
                for (int ly = 0; ly < bs; ++ly) {
                    for (int lx = 0; lx < bs; ++lx) {
                        float m = mask_s[ly * bs + lx];
                        int dp_idx = (y + ly) * W + (x + lx);
                        for (int c = 0; c < 3; ++c) {
                            out_f32[dp_idx * 3 + c] = out_f32[dp_idx * 3 + c] * (1.0f - m) + patch[(ly * bs + lx) * 3 + c] * m;
                        }
                    }
                }
            }
        }
    }

    free(q_scratch);
    if (!use_dp) {
        for (int i = 0; i < W * H; ++i) {
            float w = (wgt[i] > 1e-6f) ? wgt[i] : 1e-6f;
            for (int c = 0; c < 3; ++c) out_f32[i * 3 + c] = clamp_f(acc[i * 3 + c] / w, 0.0f, 255.0f);
        }
        free(acc); free(wgt);
    }
    return true;
}

bool zc_proc_generate_advtemple5(
    const ZcProcImg *rgb_donors, int n_rgb,
    const ZcProcImg *alpha_donors, int n_alpha,
    uint8_t *out_rgb_391x100, uint8_t *out_alpha_391x100
) {
    if (!rgb_donors || n_rgb < 11 || !alpha_donors || n_alpha < 4 || !out_rgb_391x100 || !out_alpha_391x100) return false;
    for (int i = 0; i < 11; ++i) if (!rgb_donors[i].data) return false;
    for (int i = 0; i < 4; ++i)  if (!alpha_donors[i].data) return false;

    const int W = 391, H = 100, N_PX = W * H;

    /* 1. Synthesize clean 3-zone alpha `_advtemple5.gif` FIRST (v5 spotless) */
    float *acc_a = (float *)calloc((size_t)N_PX, sizeof(float));
    float *wgt_a = (float *)calloc((size_t)N_PX, sizeof(float));
    if (!acc_a || !wgt_a) { free(acc_a); free(wgt_a); return false; }

    float hw8[8];
    hanning_interior(8, hw8);
    int a_ys[24], a_xs[97];
    for (int r = 0; r < 23; ++r) a_ys[r] = r * 4;
    a_ys[23] = H - 8;
    for (int c = 0; c < 96; ++c) a_xs[c] = c * 4;
    a_xs[96] = W - 8;

    int op_a = 0;
    const float a_scale = 233.0f / 255.0f;
    for (int ri = 0; ri < 24; ++ri) {
        int y = a_ys[ri];
        for (int ci = 0; ci < 97; ++ci) {
            int x = a_xs[ci];
            uint8_t z = zc_t5a_zone[ri * 97 + ci];
            if (z == 1u) {
                for (int ly = 0; ly < 8; ++ly) {
                    for (int lx = 0; lx < 8; ++lx) {
                        float w = hw8[ly] * hw8[lx];
                        acc_a[(y + ly) * W + (x + lx)] += 233.0f * w;
                        wgt_a[(y + ly) * W + (x + lx)] += w;
                    }
                }
            } else if (z == 0u) {
                for (int ly = 0; ly < 8; ++ly) {
                    for (int lx = 0; lx < 8; ++lx) {
                        wgt_a[(y + ly) * W + (x + lx)] += hw8[ly] * hw8[lx];
                    }
                }
            } else {
                const ZcPatchGrayOp *op = &zc_t5a_ops[op_a++];
                int di = (int)(op->donor_fl & 0x3Fu);
                int hfl = (op->donor_fl >> 7) & 1;
                int vfl = (op->donor_fl >> 6) & 1;
                const ZcProcImg *dn = &alpha_donors[di];
                float gp[64], bm = 0.0f;
                for (int ly = 0; ly < 8; ++ly) {
                    int sy = (int)op->sy + (vfl ? (7 - ly) : ly);
                    for (int lx = 0; lx < 8; ++lx) {
                        int sx = (int)op->sx + (hfl ? (7 - lx) : lx);
                        float v = (float)dn->data[sy * dn->w + sx] * a_scale;
                        gp[ly * 8 + lx] = v;
                        bm += v;
                    }
                }
                bm /= 64.0f;
                float gain = (float)op->gain_q * 0.01f;
                float tm = (float)op->tm;
                for (int ly = 0; ly < 8; ++ly) {
                    for (int lx = 0; lx < 8; ++lx) {
                        float w = hw8[ly] * hw8[lx];
                        float val = clamp_f((gp[ly * 8 + lx] - bm) * gain + tm, 0.0f, 233.0f);
                        acc_a[(y + ly) * W + (x + lx)] += val * w;
                        wgt_a[(y + ly) * W + (x + lx)] += w;
                    }
                }
            }
        }
    }

    float *alpha_f32 = (float *)malloc((size_t)N_PX * sizeof(float));
    if (!alpha_f32) { free(acc_a); free(wgt_a); return false; }
    for (int i = 0; i < N_PX; ++i) {
        float v = clamp_f(acc_a[i] / ((wgt_a[i] > 1e-6f) ? wgt_a[i] : 1e-6f), 0.0f, 233.0f);
        if (v < 3.5f) v = 0.0f;
        else if (v > 227.5f) v = 233.0f;
        alpha_f32[i] = v;
        out_alpha_391x100[i] = clamp_u8_f(v);
    }
    free(acc_a); free(wgt_a);

    /* 2. Build 12-slot donor array with gamma-1.25 tinted advtemple4 at index [1] */
    int at4_n = rgb_donors[0].w * rgb_donors[0].h;
    uint8_t *at4_tinted = (uint8_t *)malloc((size_t)at4_n * 3u);
    if (!at4_tinted) { free(alpha_f32); return false; }
    static const float tint_m[3] = { 1.003f, 0.965f, 0.959f };
    for (int i = 0; i < at4_n; ++i) {
        for (int c = 0; c < 3; ++c) {
            float v = powf((float)rgb_donors[0].data[i * 3 + c] / 255.0f, 1.25f) * 255.0f * tint_m[c];
            at4_tinted[i * 3 + c] = clamp_u8_f(v);
        }
    }
    ZcProcImg donors12[12];
    donors12[0] = rgb_donors[0];
    donors12[1].w = rgb_donors[0].w; donors12[1].h = rgb_donors[0].h; donors12[1].data = at4_tinted;
    for (int i = 1; i < 11; ++i) donors12[i + 1] = rgb_donors[i];

    /* 3. DP-Seam Quilting (`10x10` step 5, feather 0.75px) */
    float *q_rgb = (float *)malloc((size_t)N_PX * 3u * sizeof(float));
    if (!q_rgb) { free(at4_tinted); free(alpha_f32); return false; }
    bool q_ok = run_quilt_rgb(W, H, donors12, 12, zc_t5_ops, 10, 5, true, q_rgb);
    free(at4_tinted);
    if (!q_ok) { free(q_rgb); free(alpha_f32); return false; }

    /* 4. Extract retail botanical high-pass micro-texture from advtemple1[104:168, 0:64] */
    const ZcProcImg *at1 = &rgb_donors[1];
    float *leaf64_buf = (float *)malloc((size_t)(64 * 64 * 5) * sizeof(float));
    if (!leaf64_buf) { free(q_rgb); free(alpha_f32); return false; }
    float *leaf64_src = leaf64_buf;
    float *leaf64_sm  = leaf64_buf + 64 * 64;
    float *leaf64_hp  = leaf64_buf + 64 * 64 * 2;
    for (int c = 0; c < 3; ++c) {
        for (int ly = 0; ly < 64; ++ly) {
            for (int lx = 0; lx < 64; ++lx) {
                leaf64_src[ly * 64 + lx] = (float)at1->data[((104 + ly) * at1->w + lx) * 3 + c];
            }
        }
        gauss_blur_2d_f32(leaf64_src, leaf64_sm, 64, 64, 2.4f);
        for (int p = 0; p < 64 * 64; ++p) {
            leaf64_hp[p * 3 + c] = soft_clip_f(leaf64_src[p] - leaf64_sm[p], 24.0f);
        }
    }

    /* 5. 3-Layer Detail Enhancement: stone clarity + moss/vine relief + AO + twilight sky */
    float *Y      = (float *)malloc((size_t)N_PX * sizeof(float));
    float *Y_fine = (float *)malloc((size_t)N_PX * sizeof(float));
    float *Y_med  = (float *)malloc((size_t)N_PX * sizeof(float));
    float *Y_hor  = (float *)malloc((size_t)N_PX * sizeof(float));
    float *w_fol  = (float *)malloc((size_t)N_PX * sizeof(float));
    if (!Y || !Y_fine || !Y_med || !Y_hor || !w_fol) {
        free(Y); free(Y_fine); free(Y_med); free(Y_hor); free(w_fol);
        free(leaf64_buf); free(q_rgb); free(alpha_f32);
        return false;
    }

    for (int i = 0; i < N_PX; ++i) {
        float r = q_rgb[i * 3 + 0], g = q_rgb[i * 3 + 1], b = q_rgb[i * 3 + 2];
        Y[i] = 0.299f * r + 0.587f * g + 0.114f * b;
        float fg = clamp_f((alpha_f32[i] - 18.0f) / 40.0f, 0.0f, 1.0f);
        w_fol[i] = fg
            * clamp_f((g - r + 5.0f) / 14.0f, 0.0f, 1.0f)
            * clamp_f((g - b - 10.0f) / 18.0f, 0.0f, 1.0f)
            * clamp_f((g - 22.0f) / 30.0f, 0.0f, 1.0f);
    }
    gauss_blur_2d_f32(Y, Y_fine, W, H, 0.80f);
    gauss_blur_2d_f32(Y, Y_med,  W, H, 2.10f);
    gauss_blur_1d_f32(Y, Y_hor,  W, H, 0.70f, 1);

    for (int y = 0; y < H; ++y) {
        float sky_t = (float)y / (float)(H - 1);
        float sky_r = 20.9f * (1.0f - sky_t) + 22.2f * sky_t;
        float sky_g = 47.9f * (1.0f - sky_t) + 53.8f * sky_t;
        float sky_b = 58.9f * (1.0f - sky_t) + 54.3f * sky_t;

        int my = y % 128;
        if (my >= 64) my = 127 - my;

        for (int x = 0; x < W; ++x) {
            int i = y * W + x;
            float gx = (x > 0 && x + 1 < W) ? 0.5f * (Y[i + 1] - Y[i - 1]) : 0.0f;
            float gy = (y > 0 && y + 1 < H) ? 0.5f * (Y[i + W] - Y[i - W]) : 0.0f;
            float sun_grad = -0.6f * gx - 0.8f * gy;

            float d_fine  = Y[i] - Y_fine[i];
            float d_med   = Y_fine[i] - Y_med[i];
            float d_blade = Y[i] - Y_hor[i];

            float fg = clamp_f((alpha_f32[i] - 18.0f) / 40.0f, 0.0f, 1.0f);
            float wf = w_fol[i];
            float ws = fg * (1.0f - wf);
            bool is_grass = ((x < 92 || x > 298) && y >= 46 && (wf > 0.1f));

            float dY_stone = 0.36f * soft_clip_f(d_fine, 20.0f) + 0.16f * soft_clip_f(d_med, 18.0f) + 0.10f * soft_clip_f(sun_grad, 20.0f);
            float dY_fol   = 0.45f * soft_clip_f(d_fine, 22.0f) + 0.18f * soft_clip_f(d_med, 20.0f) + 0.14f * soft_clip_f(sun_grad, 22.0f)
                           + (is_grass ? (0.18f * soft_clip_f(d_blade, 18.0f)) : 0.0f);
            float dY = ws * dY_stone + wf * dY_fol;

            float sc = clamp_f((Y[i] + dY) / ((Y[i] > 10.0f) ? Y[i] : 10.0f), 0.65f, 1.45f);
            float dark_b = clamp_f((20.0f - Y[i]) / 20.0f, 0.0f, 1.0f);

            int mx = x % 128;
            if (mx >= 64) mx = 127 - mx;
            int m_idx = (my * 64 + mx) * 3;

            /* 3D Vine/Roof-Moss drop shadow cast down-right (+1y, +2x) */
            float wf_ul = (y >= 1 && x >= 2) ? w_fol[(y - 1) * W + (x - 2)] : 0.0f;
            float vine_sh = (alpha_f32[i] > 90.0f) ? clamp_f(wf_ul - wf, 0.0f, 1.0f) * (1.0f - wf) : 0.0f;
            float ao_mul = 1.0f - 0.26f * vine_sh;

            float pos_lit = clamp_f(sun_grad / 25.0f, 0.0f, 1.0f) * wf;
            float neg_lit = clamp_f(-sun_grad / 25.0f, 0.0f, 1.0f) * wf;

            float ch[3];
            for (int c = 0; c < 3; ++c) {
                float orig_c = q_rgb[i * 3 + c];
                float prop = orig_c * sc;
                float addi = orig_c + dY;
                float v = prop * (1.0f - 0.45f * dark_b) + addi * (0.45f * dark_b);
                v += 0.34f * leaf64_hp[m_idx + c] * wf;
                v *= ao_mul;
                ch[c] = v;
            }
            ch[0] += 5.0f * pos_lit - 9.0f * neg_lit;
            ch[1] += 12.0f * pos_lit - 3.0f * neg_lit;
            ch[2] += -3.0f * pos_lit - 8.0f * neg_lit;

            float Y_out = 0.299f * ch[0] + 0.587f * ch[1] + 0.114f * ch[2];
            float fg_blend = clamp_f(alpha_f32[i] / 14.0f, 0.0f, 1.0f);
            float sky_c[3] = { sky_r, sky_g, sky_b };
            for (int c = 0; c < 3; ++c) {
                float sat_c = ch[c] + 0.11f * wf * (ch[c] - Y_out);
                float fin_c = sat_c * fg_blend + sky_c[c] * (1.0f - fg_blend);
                out_rgb_391x100[i * 3 + c] = clamp_u8_f(fin_c);
            }
        }
    }

    free(Y); free(Y_fine); free(Y_med); free(Y_hor); free(w_fol);
    free(leaf64_buf); free(q_rgb); free(alpha_f32);
    return true;
}

/* ========================================================================= */
/* 5. Category B — advdoor5.jpg (Hybrid v6.1 Frame + v5 Silky Smooth Glow)   */
/* ========================================================================= */
bool zc_proc_generate_advdoor5(
    const ZcProcImg *door_donors, int n_door,
    uint8_t *out_rgb_192x50
) {
    if (!door_donors || n_door < 8 || !out_rgb_192x50) return false;
    for (int i = 0; i < 8; ++i) if (!door_donors[i].data) return false;

    const int W = 192, H = 50, N_PX = W * H;
    float *frame_f = (float *)malloc((size_t)N_PX * 3u * sizeof(float));
    float *glow_f  = (float *)malloc((size_t)N_PX * 3u * sizeof(float));
    float *Y       = (float *)malloc((size_t)N_PX * sizeof(float));
    float *Y_fine  = (float *)malloc((size_t)N_PX * sizeof(float));
    float *Y_med   = (float *)malloc((size_t)N_PX * sizeof(float));
    if (!frame_f || !glow_f || !Y || !Y_fine || !Y_med) {
        free(frame_f); free(glow_f); free(Y); free(Y_fine); free(Y_med);
        return false;
    }

    if (!run_quilt_rgb(W, H, door_donors, 8, zc_d5_frame_ops, 8, 4, true,  frame_f) ||
        !run_quilt_rgb(W, H, door_donors, 8, zc_d5_glow_ops,  8, 4, false, glow_f)) {
        free(frame_f); free(glow_f); free(Y); free(Y_fine); free(Y_med);
        return false;
    }

    for (int i = 0; i < N_PX; ++i) {
        Y[i] = 0.299f * frame_f[i * 3 + 0] + 0.587f * frame_f[i * 3 + 1] + 0.114f * frame_f[i * 3 + 2];
    }
    gauss_blur_2d_f32(Y, Y_fine, W, H, 0.80f);
    gauss_blur_2d_f32(Y, Y_med,  W, H, 2.00f);

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            int i = y * W + x;
            float r = frame_f[i * 3 + 0], g = frame_f[i * 3 + 1], b = frame_f[i * 3 + 2];
            float glow_f_w = clamp_f(((g - b - 35.0f) / 40.0f > (r - b - 48.0f) / 45.0f)
                                     ? ((g - b - 35.0f) / 40.0f)
                                     : ((r - b - 48.0f) / 45.0f), 0.0f, 1.0f);
            float frame_w = 1.0f - glow_f_w;
            float gx = (x > 0 && x + 1 < W) ? 0.5f * (Y[i + 1] - Y[i - 1]) : 0.0f;
            float gy = (y > 0 && y + 1 < H) ? 0.5f * (Y[i + W] - Y[i - W]) : 0.0f;
            float sun_grad = -0.6f * gx - 0.8f * gy;
            float dY = frame_w * (0.42f * soft_clip_f(Y[i] - Y_fine[i], 22.0f)
                                + 0.16f * soft_clip_f(Y_fine[i] - Y_med[i], 20.0f)
                                + 0.10f * soft_clip_f(sun_grad, 22.0f));
            float sc = clamp_f((Y[i] + dY) / ((Y[i] > 10.0f) ? Y[i] : 10.0f), 0.65f, 1.50f);

            /* Blend silky smooth v5 portal radiance wherever glow_mask > 0 */
            float rg = glow_f[i * 3 + 0], gg = glow_f[i * 3 + 1], bg = glow_f[i * 3 + 2];
            float gm = clamp_f(((gg - bg - 35.0f) / 40.0f > (rg - bg - 48.0f) / 45.0f)
                               ? ((gg - bg - 35.0f) / 40.0f)
                               : ((rg - bg - 48.0f) / 45.0f), 0.0f, 1.0f);
            for (int c = 0; c < 3; ++c) {
                float fr_c = clamp_f(frame_f[i * 3 + c] * sc, 0.0f, 255.0f);
                float val  = fr_c * (1.0f - gm) + glow_f[i * 3 + c] * gm;
                out_rgb_192x50[i * 3 + c] = clamp_u8_f(val);
            }
        }
    }

    free(frame_f); free(glow_f); free(Y); free(Y_fine); free(Y_med);
    return true;
}

/* ========================================================================= */
/* 5. Outscreen — 3-Theme Mutually-Seamless Pure Perlin Temple Stone Strip   */
/* ========================================================================= */
#define OS_W 160
#define OS_H 160
#define OS_N (OS_W * OS_H)

typedef struct {
    int id;
    int row;
    int b_idx;
    int xs;
    int ys;
    int bw;
    int bh;
    bool is_wrap;
    bool is_edge_row;
} OsBrick;

typedef struct {
    int bid[OS_N];
    OsBrick bricks[12];
    int n_bricks;
    float d_eff[OS_N];
    float mortar_mask[OS_N];
    float plat_h[OS_N];
    float x_warp[OS_N];
    float y_warp[OS_N];
    float brick_norm_y[OS_N];
    float dist_top[OS_N];
} OsGeom;

static uint64_t os_splitmix64(uint64_t *state) {
    uint64_t z = (*state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

static float os_rng_f(uint64_t *state, float lo, float hi) {
    uint64_t r = os_splitmix64(state) >> 11;
    float u = (float)r * (1.0f / 9007199254740992.0f);
    return lo + u * (hi - lo);
}

static int os_rng_int(uint64_t *state, int lo, int hi) {
    if (hi <= lo) return lo;
    uint64_t span = (uint64_t)(hi - lo);
    return lo + (int)(os_splitmix64(state) % span);
}

static float os_rgb_luma(float r, float g, float b) {
    return 0.299f * r + 0.587f * g + 0.114f * b;
}

static void os_perlin2d_toroidal(int seed, int period, float phase_off, float *grad_scratch, float *out) {
    uint64_t st = (uint64_t)(uint32_t)seed * 0xD2B74407B1CE6E93ULL + 0x123456789ABCDEFULL;
    int pn = period * period;
    float *gx_tbl = grad_scratch;
    float *gy_tbl = grad_scratch + pn;
    for (int i = 0; i < pn; ++i) {
        float ang = os_rng_f(&st, 0.0f, (float)(2.0 * M_PI));
        gx_tbl[i] = cosf(ang);
        gy_tbl[i] = sinf(ang);
    }
    float sx = (float)period / (float)OS_W;
    float sy = (float)period / (float)OS_H;
    for (int y = 0; y < OS_H; ++y) {
        float fy = ((float)y + phase_off) * sy;
        int iy0 = ((int)floorf(fy) % period + period) % period;
        int iy1 = (iy0 + 1) % period;
        float ty = fy - floorf(fy);
        float uy = ty * ty * ty * (ty * (ty * 6.0f - 15.0f) + 10.0f);
        for (int x = 0; x < OS_W; ++x) {
            float fx = ((float)x + phase_off) * sx;
            int ix0 = ((int)floorf(fx) % period + period) % period;
            int ix1 = (ix0 + 1) % period;
            float tx = fx - floorf(fx);
            float ux = tx * tx * tx * (tx * (tx * 6.0f - 15.0f) + 10.0f);

            int i00 = iy0 * period + ix0;
            int i10 = iy0 * period + ix1;
            int i01 = iy1 * period + ix0;
            int i11 = iy1 * period + ix1;

            float d00 = gx_tbl[i00] * tx + gy_tbl[i00] * ty;
            float d10 = gx_tbl[i10] * (tx - 1.0f) + gy_tbl[i10] * ty;
            float d01 = gx_tbl[i01] * tx + gy_tbl[i01] * (ty - 1.0f);
            float d11 = gx_tbl[i11] * (tx - 1.0f) + gy_tbl[i11] * (ty - 1.0f);

            float nx0 = d00 + ux * (d10 - d00);
            float nx1 = d01 + ux * (d11 - d01);
            out[y * OS_W + x] = clamp_f((nx0 + uy * (nx1 - nx0)) * 1.4142f, -1.0f, 1.0f);
        }
    }
}

static void os_perlin_fbm(int seed, const int *periods, const float *weights, int n_oct,
                          float *grad_scratch, float *tmp_oct, float *out) {
    memset(out, 0, (size_t)OS_N * sizeof(float));
    float wsum = 0.0f;
    for (int i = 0; i < n_oct; ++i) {
        float phase = 0.37f + 0.13f * (float)(i % 3);
        os_perlin2d_toroidal(seed + i * 37, periods[i], phase, grad_scratch, tmp_oct);
        float w = weights[i];
        wsum += w;
        for (int p = 0; p < OS_N; ++p) out[p] += w * tmp_oct[p];
    }
    float inv = (wsum > 1e-6f) ? (1.0f / wsum) : 1.0f;
    for (int p = 0; p < OS_N; ++p) out[p] = clamp_f(out[p] * inv, -1.0f, 1.0f);
}

static void os_perlin_ridged(int seed, const int *periods, const float *weights, int n_oct,
                             float *grad_scratch, float *tmp_oct, float *out) {
    memset(out, 0, (size_t)OS_N * sizeof(float));
    float wsum = 0.0f;
    for (int i = 0; i < n_oct; ++i) {
        os_perlin2d_toroidal(seed + i * 53, periods[i], 0.37f, grad_scratch, tmp_oct);
        float w = weights[i];
        wsum += w;
        for (int p = 0; p < OS_N; ++p) {
            float r = 1.0f - fabsf(tmp_oct[p]);
            float r2 = r * r;
            out[p] += w * (r2 * r * powf(r, 0.2f));
        }
    }
    float inv = (wsum > 1e-6f) ? (1.0f / wsum) : 1.0f;
    for (int p = 0; p < OS_N; ++p) out[p] = clamp_f(out[p] * inv, 0.0f, 1.0f);
}

static void os_domain_warped_perlin(int seed, const int *periods, const float *weights, int n_oct,
                                    float *grad_scratch, float *scratch3, float *out) {
    float *wx   = scratch3;
    float *wy   = scratch3 + OS_N;
    float *base = scratch3 + 2 * OS_N;
    float *tmp  = scratch3 + 3 * OS_N;

    os_perlin2d_toroidal(seed + 101, 4,  0.37f, grad_scratch, wx);
    os_perlin2d_toroidal(seed + 103, 10, 0.37f, grad_scratch, tmp);
    for (int p = 0; p < OS_N; ++p) wx[p] = wx[p] * 8.5f + tmp[p] * 3.0f;

    os_perlin2d_toroidal(seed + 107, 4,  0.37f, grad_scratch, wy);
    os_perlin2d_toroidal(seed + 109, 10, 0.37f, grad_scratch, tmp);
    for (int p = 0; p < OS_N; ++p) wy[p] = wy[p] * 8.5f + tmp[p] * 3.0f;

    os_perlin_fbm(seed + 211, periods, weights, n_oct, grad_scratch, tmp, base);

    for (int y = 0; y < OS_H; ++y) {
        for (int x = 0; x < OS_W; ++x) {
            int p = y * OS_W + x;
            float xw = fmodf((float)x + wx[p], (float)OS_W);
            if (xw < 0.0f) xw += (float)OS_W;
            float yw = fmodf((float)y + wy[p], (float)OS_H);
            if (yw < 0.0f) yw += (float)OS_H;

            int x0 = (int)floorf(xw) % OS_W;
            int y0 = (int)floorf(yw) % OS_H;
            int x1 = (x0 + 1) % OS_W;
            int y1 = (y0 + 1) % OS_H;
            float fx = xw - floorf(xw);
            float fy = yw - floorf(yw);

            float v00 = base[y0 * OS_W + x0], v10 = base[y0 * OS_W + x1];
            float v01 = base[y1 * OS_W + x0], v11 = base[y1 * OS_W + x1];
            float val = (v00 * (1.0f - fx) + v10 * fx) * (1.0f - fy)
                      + (v01 * (1.0f - fx) + v11 * fx) * fy;
            out[p] = clamp_f(val, -1.0f, 1.0f);
        }
    }
}

static int os_clamp_i(int v, int lo, int hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static void os_bilinear_rgb(const uint8_t *rgb, int w, int h, float fx, float fy, float out[3]) {
    int x0 = os_clamp_i((int)floorf(fx), 0, w - 1);
    int y0 = os_clamp_i((int)floorf(fy), 0, h - 1);
    int x1 = os_clamp_i(x0 + 1, 0, w - 1);
    int y1 = os_clamp_i(y0 + 1, 0, h - 1);
    float tx = fx - floorf(fx), ty = fy - floorf(fy);
    if (tx < 0.0f) tx = 0.0f;
    if (ty < 0.0f) ty = 0.0f;
    const uint8_t *p00 = rgb + ((size_t)y0 * (size_t)w + (size_t)x0) * 3u;
    const uint8_t *p10 = rgb + ((size_t)y0 * (size_t)w + (size_t)x1) * 3u;
    const uint8_t *p01 = rgb + ((size_t)y1 * (size_t)w + (size_t)x0) * 3u;
    const uint8_t *p11 = rgb + ((size_t)y1 * (size_t)w + (size_t)x1) * 3u;
    for (int c = 0; c < 3; ++c) {
        float v0 = (float)p00[c] * (1.0f - tx) + (float)p10[c] * tx;
        float v1 = (float)p01[c] * (1.0f - tx) + (float)p11[c] * tx;
        out[c] = v0 * (1.0f - ty) + v1 * ty;
    }
}

static float os_bicubic_w(float t) {
    float a = -0.5f;
    float x = fabsf(t);
    if (x <= 1.0f) return (a + 2.0f) * x * x * x - (a + 3.0f) * x * x + 1.0f;
    if (x < 2.0f)  return a * x * x * x - 5.0f * a * x * x + 8.0f * a * x - 4.0f * a;
    return 0.0f;
}

static void os_resize_luma_bicubic(const float *src, int sw, int sh, float *dst, int dw, int dh) {
    for (int y = 0; y < dh; ++y) {
        float sy = (((float)y + 0.5f) * (float)sh / (float)dh) - 0.5f;
        int iy = (int)floorf(sy);
        float fy = sy - (float)iy;
        for (int x = 0; x < dw; ++x) {
            float sx = (((float)x + 0.5f) * (float)sw / (float)dw) - 0.5f;
            int ix = (int)floorf(sx);
            float fx = sx - (float)ix;
            float sum = 0.0f, wsum = 0.0f;
            for (int dy = -1; dy <= 2; ++dy) {
                int cy = os_clamp_i(iy + dy, 0, sh - 1);
                float wy = os_bicubic_w((float)dy - fy);
                for (int dx = -1; dx <= 2; ++dx) {
                    int cx = os_clamp_i(ix + dx, 0, sw - 1);
                    float w = wy * os_bicubic_w((float)dx - fx);
                    sum += src[cy * sw + cx] * w;
                    wsum += w;
                }
            }
            dst[y * dw + x] = clamp_f((wsum > 1e-6f) ? (sum / wsum) : 0.0f, 0.0f, 1.0f);
        }
    }
}

static void os_build_shared_masonry_geometry(OsGeom *g, float *grad_scratch, float *scratch3) {
    const int seed = 700;
    const float bevel_w = 2.60f;
    const float wobble_amp = 0.62f;
    static const int row_seams[4][3] = {
        { 14, 56, 128 },
        { 36, 78, 146 },
        { 18, 94, 136 },
        { 38, 110, 152 }
    };
    const int p_w[2] = { 8, 20 };
    const float w_w[2] = { 0.65f, 0.35f };
    const int p_c[2] = { 16, 40 };
    const float w_c[2] = { 0.55f, 0.45f };

    float *wy   = scratch3;
    float *wx   = scratch3 + OS_N;
    float *chip = scratch3 + 2 * OS_N;
    float *mper = scratch3 + 3 * OS_N;
    float *tmp  = scratch3 + 4 * OS_N;

    os_perlin_fbm(seed + 10, p_w, w_w, 2, grad_scratch, tmp, wy);
    os_perlin_fbm(seed + 20, p_w, w_w, 2, grad_scratch, tmp, wx);
    os_perlin_fbm(seed + 30, p_c, w_c, 2, grad_scratch, tmp, chip);
    os_perlin2d_toroidal(seed + 40, 20, 0.37f, grad_scratch, mper);

    g->n_bricks = 0;
    for (int r = 0; r < 4; ++r) {
        int y0 = r * 40;
        for (int b = 0; b < 3; ++b) {
            int xs = row_seams[r][b];
            int xe = row_seams[r][(b + 1) % 3];
            int bw = (xe - xs + OS_W) % OS_W;
            if (bw == 0) bw = OS_W;
            OsBrick *br = &g->bricks[g->n_bricks];
            br->id = g->n_bricks;
            br->row = r;
            br->b_idx = b;
            br->xs = xs;
            br->ys = y0;
            br->bw = bw;
            br->bh = 40;
            br->is_wrap = (b == 2);
            br->is_edge_row = (r == 0 || r == 3);
            g->n_bricks++;
        }
    }

    for (int y = 0; y < OS_H; ++y) {
        for (int x = 0; x < OS_W; ++x) {
            int p = y * OS_W + x;
            float yw = fmodf((float)y + wy[p] * wobble_amp, (float)OS_H);
            if (yw < 0.0f) yw += (float)OS_H;
            float xw = fmodf((float)x + wx[p] * wobble_amp, (float)OS_W);
            if (xw < 0.0f) xw += (float)OS_W;

            g->x_warp[p] = xw;
            g->y_warp[p] = yw;
            g->brick_norm_y[p] = fmodf(yw, 40.0f) / 40.0f;

            int r = (int)(yw / 40.0f);
            if (r < 0) r = 0;
            if (r > 3) r = 3;
            float y0 = (float)(r * 40), y1 = (float)((r + 1) * 40);
            float dy_top = fabsf(yw - y0);
            float dy_bot = fabsf(y1 - yw);
            float dist_y = (dy_top < dy_bot) ? dy_top : dy_bot;
            g->dist_top[p] = dy_top;

            float dist_x = 999.0f;
            int found_id = r * 3;
            for (int b = 0; b < 3; ++b) {
                const OsBrick *br = &g->bricks[r * 3 + b];
                float lx = fmodf(xw - (float)br->xs, (float)OS_W);
                if (lx < 0.0f) lx += (float)OS_W;
                if (lx < (float)br->bw) {
                    found_id = br->id;
                    float dx2 = (float)br->bw - lx;
                    dist_x = (lx < dx2) ? lx : dx2;
                    break;
                }
            }
            g->bid[p] = found_id;

            float d_box = (dist_x < dist_y) ? dist_x : dist_y;
            float cxm = (3.8f - dist_x > 0.0f) ? (3.8f - dist_x) : 0.0f;
            float cym = (3.8f - dist_y > 0.0f) ? (3.8f - dist_y) : 0.0f;
            float d_corner = sqrtf(cxm * cxm + cym * cym);
            float erosion_fade = clamp_f((d_box - 0.9f) / 1.2f, 0.0f, 1.0f);
            float c_sub = (d_corner - 0.85f > 0.0f) ? (d_corner - 0.85f) : 0.0f;
            float d_eff = d_box - 0.30f * c_sub + 0.38f * chip[p] * erosion_fade;
            g->d_eff[p] = d_eff;

            float mp = (mper[p] > 0.0f) ? mper[p] : 0.0f;
            float mortar_hw = 0.78f + 0.16f * mp;
            float mm = clamp_f((mortar_hw - d_eff) / 0.48f, 0.0f, 1.0f);
            g->mortar_mask[p] = mm * mm * (3.0f - 2.0f * mm);

            float t = clamp_f((d_eff - (mortar_hw - 0.15f)) / bevel_w, 0.0f, 1.0f);
            float ph = t * t * (3.0f - 2.0f * t);
            float cx_n = clamp_f(dist_x / 18.0f, 0.0f, 1.0f);
            float cy_n = clamp_f(dist_y / 16.0f, 0.0f, 1.0f);
            g->plat_h[p] = ph * (0.94f + 0.06f * cx_n * cy_n);
        }
    }
}

static void os_extract_luma_panel(const ZcProcImg *img, int x0, int y0, int pw, int ph, float *out_luma) {
    for (int y = 0; y < ph; ++y) {
        int sy = os_clamp_i(y0 + y, 0, img->h - 1);
        for (int x = 0; x < pw; ++x) {
            int sx = os_clamp_i(x0 + x, 0, img->w - 1);
            const uint8_t *px = img->data + ((size_t)sy * (size_t)img->w + (size_t)sx) * 3u;
            out_luma[y * pw + x] = os_rgb_luma((float)px[0], (float)px[1], (float)px[2]);
        }
    }
}

static float os_sample_mirror_luma(const float *panel, int pw, int ph, int x, int y, bool flip_x, bool flip_y) {
    int ry = reflect_idx(y, ph);
    int rx = reflect_idx(x, pw);
    if (flip_y) ry = ph - 1 - ry;
    if (flip_x) rx = pw - 1 - rx;
    return panel[ry * pw + rx];
}

static void os_extract_ball_symbol_bold(const ZcProcImg *ba_sym, int idx, float *out_33x33) {
    float *buf = (float *)malloc((size_t)(32 * 32 + 33 * 33 * 2) * sizeof(float));
    if (!buf) { memset(out_33x33, 0, (size_t)(33 * 33) * sizeof(float)); return; }
    float *tile = buf;
    float *s = buf + 32 * 32;
    float *soft_halo = s + 33 * 33;
    int x0 = idx * 32;
    for (int y = 0; y < 32; ++y) {
        int sy = os_clamp_i(y, 0, ba_sym->h - 1);
        for (int x = 0; x < 32; ++x) {
            int sx = os_clamp_i(x0 + x, 0, ba_sym->w - 1);
            const uint8_t *px = ba_sym->data + ((size_t)sy * (size_t)ba_sym->w + (size_t)sx) * 3u;
            tile[y * 32 + x] = os_rgb_luma((float)px[0], (float)px[1], (float)px[2]) / 255.0f;
        }
    }
    os_resize_luma_bicubic(tile, 32, 32, s, 33, 33);
    gauss_blur_2d_f32(s, soft_halo, 33, 33, 0.84f);
    for (int i = 0; i < 33 * 33; ++i) {
        float s_bold = clamp_f(s[i] * 1.20f + soft_halo[i] * 0.44f, 0.0f, 1.0f);
        float sil = clamp_f((s_bold - 0.16f) / 0.55f, 0.0f, 1.0f);
        sil = sil * sil * (3.0f - 2.0f * sil);
        out_33x33[i] = clamp_f(0.72f * sil + 0.28f * sqrtf(sil), 0.0f, 1.0f);
    }
    free(buf);
}

static int os_cmp_float(const void *a, const void *b) {
    float fa = *(const float *)a, fb = *(const float *)b;
    return (fa > fb) - (fa < fb);
}

static void os_extract_glyph_stamp(const ZcProcImg *img, int x0, int y0, int x1, int y1, int tw, int th, float *out) {
    int cw = x1 - x0, ch = y1 - y0;
    float *crop = (float *)malloc((size_t)cw * (size_t)ch * sizeof(float));
    float *rsz  = (float *)malloc((size_t)tw * (size_t)th * sizeof(float));
    float *srtd = (float *)malloc((size_t)tw * (size_t)th * sizeof(float));
    if (!crop || !rsz || !srtd) {
        free(crop); free(rsz); free(srtd);
        memset(out, 0, (size_t)tw * (size_t)th * sizeof(float));
        return;
    }
    for (int y = 0; y < ch; ++y) {
        int sy = os_clamp_i(y0 + y, 0, img->h - 1);
        for (int x = 0; x < cw; ++x) {
            int sx = os_clamp_i(x0 + x, 0, img->w - 1);
            const uint8_t *px = img->data + ((size_t)sy * (size_t)img->w + (size_t)sx) * 3u;
            crop[y * cw + x] = os_rgb_luma((float)px[0], (float)px[1], (float)px[2]) / 255.0f;
        }
    }
    os_resize_luma_bicubic(crop, cw, ch, rsz, tw, th);
    memcpy(srtd, rsz, (size_t)tw * (size_t)th * sizeof(float));
    qsort(srtd, (size_t)tw * (size_t)th, sizeof(float), os_cmp_float);
    int n = tw * th;
    float lo = srtd[(int)(0.18f * (float)(n - 1))];
    float hi = srtd[(int)(0.82f * (float)(n - 1))];
    float span = (hi - lo > 0.10f) ? (hi - lo) : 0.10f;

    for (int y = 0; y < th; ++y) {
        float yy = (th > 1) ? (-1.0f + 2.0f * (float)y / (float)(th - 1)) : 0.0f;
        for (int x = 0; x < tw; ++x) {
            float xx = (tw > 1) ? (-1.0f + 2.0f * (float)x / (float)(tw - 1)) : 0.0f;
            float r = (fabsf(xx) > fabsf(yy)) ? fabsf(xx) : fabsf(yy);
            float fade = clamp_f((0.90f - r) / 0.24f, 0.0f, 1.0f);
            fade = fade * fade * (3.0f - 2.0f * fade);
            float depth = clamp_f((hi - rsz[y * tw + x]) / span - 0.20f, 0.0f, 1.0f);
            out[y * tw + x] = depth * fade;
        }
    }
    free(crop); free(rsz); free(srtd);
}

static void os_stamp_toroidal_max(float *dst, const float *patch, int pw, int ph, int cx, int cy, float weight) {
    int y0 = cy - ph / 2;
    int x0 = cx - pw / 2;
    for (int y = 0; y < ph; ++y) {
        int dy = ((y0 + y) % OS_H + OS_H) % OS_H;
        for (int x = 0; x < pw; ++x) {
            int dx = ((x0 + x) % OS_W + OS_W) % OS_W;
            float v = patch[y * pw + x] * weight;
            if (v > dst[dy * OS_W + dx]) dst[dy * OS_W + dx] = v;
        }
    }
}

static void os_load_dark_moss_tile(const ZcProcImg *at1, const ZcProcImg *hf, float *out_rgb) {
    /* m1 = hf[444:476, 20:540], fol = at1[116:266, 430:580] resized cleanly to 160x160 */
    float *raw = (float *)malloc((size_t)OS_N * 3u * sizeof(float));
    if (!raw) { memset(out_rgb, 0, (size_t)OS_N * 3u * sizeof(float)); return; }
    for (int y = 0; y < OS_H; ++y) {
        float y_m = 444.0f + ((float)y + 0.5f) * 32.0f / (float)OS_H - 0.5f;
        float y_f = 116.0f + ((float)y + 0.5f) * 150.0f / (float)OS_H - 0.5f;
        for (int x = 0; x < OS_W; ++x) {
            float x_m = 20.0f  + ((float)x + 0.5f) * 520.0f / (float)OS_W - 0.5f;
            float x_f = 430.0f + ((float)x + 0.5f) * 150.0f / (float)OS_W - 0.5f;
            float rgb_m[3], rgb_f[3];
            os_bilinear_rgb(hf->data,  hf->w,  hf->h,  x_m, y_m, rgb_m);
            os_bilinear_rgb(at1->data, at1->w, at1->h, x_f, y_f, rgb_f);
            int p = y * OS_W + x;
            raw[p * 3 + 0] = 0.62f * rgb_m[0] + 0.38f * rgb_f[0];
            raw[p * 3 + 1] = 0.62f * rgb_m[1] + 0.38f * rgb_f[1];
            raw[p * 3 + 2] = 0.62f * rgb_m[2] + 0.38f * rgb_f[2];
        }
    }
    for (int y = 0; y < OS_H; ++y) {
        float wy = 0.5f * (1.0f - cosf((float)(2.0 * M_PI * (double)y / (double)OS_H)));
        int sy = (y + OS_H / 2) % OS_H;
        for (int x = 0; x < OS_W; ++x) {
            float wx = 0.5f * (1.0f - cosf((float)(2.0 * M_PI * (double)x / (double)OS_W)));
            float w = wx * wy;
            int sx = (x + OS_W / 2) % OS_W;
            int p = y * OS_W + x;
            int ps = sy * OS_W + sx;
            out_rgb[p * 3 + 0] = clamp_f((raw[p * 3 + 0] * w + raw[ps * 3 + 0] * (1.0f - w)) * 0.67f, 0.0f, 255.0f);
            out_rgb[p * 3 + 1] = clamp_f((raw[p * 3 + 1] * w + raw[ps * 3 + 1] * (1.0f - w)) * 0.88f, 0.0f, 255.0f);
            out_rgb[p * 3 + 2] = clamp_f((raw[p * 3 + 2] * w + raw[ps * 3 + 2] * (1.0f - w)) * 0.62f, 0.0f, 255.0f);
        }
    }
    free(raw);
}

bool zc_proc_generate_outscreen_strip(
    const ZcProcImg *hb, const ZcProcImg *hf,
    const ZcProcImg *mb, const ZcProcImg *at1,
    const ZcProcImg *ba_sym,
    uint8_t *out_rgb_480x160
) {
    if (!hb || !hb->data || hb->w < 320 || hb->h < 220 ||
        !hf || !hf->data || hf->w < 600 || hf->h < 460 ||
        !mb || !mb->data || mb->w < 400 || mb->h < 34 ||
        !at1 || !at1->data || at1->w < 580 || at1->h < 266 ||
        !out_rgb_480x160) {
        return false;
    }

    float *grad_scratch = (float *)malloc(160u * 160u * 2u * sizeof(float));
    float *scratch6     = (float *)malloc((size_t)OS_N * 6u * sizeof(float));
    OsGeom *geom        = (OsGeom *)malloc(sizeof(OsGeom));
    float *stone_rgb    = (float *)malloc((size_t)OS_N * 3u * sizeof(float));
    float *moss_tile    = (float *)malloc((size_t)OS_N * 3u * sizeof(float));
    float *panel0 = (float *)malloc(292u * 190u * sizeof(float));
    float *panel1 = (float *)malloc(296u * 190u * sizeof(float));
    float *panel2 = (float *)malloc(188u * 144u * sizeof(float));
    float *panel3 = (float *)malloc(616u *  36u * sizeof(float));
    float *work_f = (float *)malloc((size_t)OS_N * 14u * sizeof(float));
    if (!grad_scratch || !scratch6 || !geom || !stone_rgb || !moss_tile ||
        !panel0 || !panel1 || !panel2 || !panel3 || !work_f) {
        free(grad_scratch); free(scratch6); free(geom); free(stone_rgb); free(moss_tile);
        free(panel0); free(panel1); free(panel2); free(panel3); free(work_f);
        return false;
    }

    os_build_shared_masonry_geometry(geom, grad_scratch, scratch6);
    os_extract_luma_panel(hb,   4,   4, 292, 190, panel0);
    os_extract_luma_panel(hb, 316,   4, 296, 190, panel1);
    os_extract_luma_panel(hb,   4, 214, 188, 144, panel2);
    os_extract_luma_panel(hf,  12, 442, 616,  36, panel3);
    const float *panels[4] = { panel0, panel1, panel2, panel3 };
    const int pw_arr[4]    = { 292, 296, 188, 616 };
    const int ph_arr[4]    = { 190, 190, 144,  36 };

    os_load_dark_moss_tile(at1, hf, moss_tile);

    /* Work arrays layout inside work_f (14 * OS_N): */
    float *warp_p1       = work_f + 0  * OS_N;
    float *warp_p2       = work_f + 1  * OS_N;
    float *rough_grit    = work_f + 2  * OS_N;
    float *pits          = work_f + 3  * OS_N;
    float *mineral_veins = work_f + 4  * OS_N;
    float *interior_w    = work_f + 5  * OS_N;
    float *moss_p        = work_f + 6  * OS_N;
    float *edge_wear     = work_f + 7  * OS_N;
    float *local_p1      = work_f + 8  * OS_N;
    float *local_p2      = work_f + 9  * OS_N;
    float *sym_relief    = work_f + 10 * OS_N;
    float *moat_depth    = work_f + 11 * OS_N;
    float *glyph_depth   = work_f + 12 * OS_N;
    float *cracks        = work_f + 13 * OS_N;

    /* Shared toroidal Perlin maps across Outscreen 1, 2, 3 */
    const int p_wp1[5]  = { 4, 8, 16, 32, 80 };      const float w_wp1[5]  = { 0.34f, 0.26f, 0.20f, 0.13f, 0.07f };
    const int p_wp2[5]  = { 5, 10, 20, 40, 80 };     const float w_wp2[5]  = { 0.32f, 0.25f, 0.21f, 0.14f, 0.08f };
    const int p_rg[5]   = { 10, 20, 40, 80, 160 };   const float w_rg[5]   = { 0.14f, 0.20f, 0.28f, 0.26f, 0.12f };
    const int p_pit[4]  = { 20, 40, 80, 160 };       const float w_pit[4]  = { 0.18f, 0.30f, 0.34f, 0.18f };
    const int p_vein[4] = { 8, 16, 32, 80 };         const float w_vein[4] = { 0.42f, 0.30f, 0.18f, 0.10f };
    const int p_moss[4] = { 8, 16, 32, 80 };         const float w_moss[4] = { 0.42f, 0.30f, 0.18f, 0.10f };

    os_domain_warped_perlin(6001, p_wp1,  w_wp1,  5, grad_scratch, scratch6, warp_p1);
    os_domain_warped_perlin(6099, p_wp2,  w_wp2,  5, grad_scratch, scratch6, warp_p2);
    os_perlin_fbm          (6307, p_rg,   w_rg,   5, grad_scratch, scratch6, rough_grit);
    os_perlin_fbm          (6421, p_pit,  w_pit,  4, grad_scratch, scratch6, pits);
    os_perlin_ridged       (6203, p_vein, w_vein, 4, grad_scratch, scratch6, mineral_veins);
    os_perlin_fbm          (710,  p_moss, w_moss, 4, grad_scratch, scratch6, moss_p);
    os_perlin2d_toroidal   (3555, 40, 0.37f, grad_scratch, edge_wear);

    for (int p = 0; p < OS_N; ++p) {
        const OsBrick *br = &geom->bricks[geom->bid[p]];
        scratch6[p] = (br->is_wrap || br->is_edge_row) ? 0.0f : 1.0f;
    }
    gauss_blur_2d_f32(scratch6, interior_w, OS_W, OS_H, 2.5f);

    /* Extract shared glyphs & tablet moat once (heap allocated to keep stack small) */
    float *glyph_buf = (float *)malloc((size_t)(15 * 15 * 2 + 14 * 14 + 36 * 36 + 33 * 33) * sizeof(float));
    if (!glyph_buf) {
        free(grad_scratch); free(scratch6); free(geom); free(stone_rgb); free(moss_tile);
        free(panel0); free(panel1); free(panel2); free(panel3); free(work_f);
        return false;
    }
    float *swirl1     = glyph_buf;
    float *swirl2     = swirl1 + 15 * 15;
    float *meander_sq = swirl2 + 15 * 15;
    float *tab_moat   = meander_sq + 14 * 14;
    float *sym33      = tab_moat + 36 * 36;
    os_extract_glyph_stamp(mb, 244,   3, 274,  33, 15, 15, swirl1);
    os_extract_glyph_stamp(mb, 366,   3, 396,  33, 15, 15, swirl2);
    os_extract_glyph_stamp(hf, 226, 411, 241, 425, 14, 14, meander_sq);
    for (int y = 0; y < 36; ++y) {
        for (int x = 0; x < 36; ++x) {
            int dx = (x < 35 - x) ? x : (35 - x);
            int dy = (y < 35 - y) ? y : (35 - y);
            int d = (dx < dy) ? dx : dy;
            float cx = (float)(3 - dx > 0 ? 3 - dx : 0);
            float cy = (float)(3 - dy > 0 ? 3 - dy : 0);
            float dc = sqrtf(cx * cx + cy * cy);
            float de = (float)d - 0.35f * (dc - 0.5f > 0.0f ? dc - 0.5f : 0.0f);
            float ad = fabsf(de - 0.9f);
            tab_moat[y * 36 + x] = (ad < 0.75f) ? ((1.0f - ad / 0.75f) * 0.42f) : 0.0f;
        }
    }

    float *grain_canvas = scratch6;                  /* 3 * OS_N floats */
    float *total_h      = scratch6 + 3 * OS_N;       /* 1 * OS_N floats */
    float *luma_buf     = scratch6 + 4 * OS_N;       /* 1 * OS_N floats */
    float *luma_blur    = scratch6 + 5 * OS_N;       /* 1 * OS_N floats */

    const bool has_sym = (ba_sym && ba_sym->data && ba_sym->w >= 384 && ba_sym->h >= 32);
    static const int sym_cx[4] = { 35, 57, 115, 131 };
    static const int sym_cy[4] = { 20, 60, 100, 140 };

    for (int theme = 0; theme < 3; ++theme) {
        /* 1. Per-brick PopCap stone brushwork sampling */
        for (int b_i = 0; b_i < geom->n_bricks; ++b_i) {
            const OsBrick *br = &geom->bricks[b_i];
            uint64_t b_seed = br->is_wrap
                ? (uint64_t)(9000 + br->id)
                : (uint64_t)(1200 * (theme + 1) + br->id * 37);
            uint64_t st = b_seed * 0x9E3779B97F4A7C15ULL + 1ULL;
            int d_idx = (br->id + (br->is_wrap ? 0 : theme)) % 4;
            const float *dn = panels[d_idx];
            int dnw = pw_arr[d_idx], dnh = ph_arr[d_idx];
            int oy = os_rng_int(&st, 0, (dnh > br->bh) ? (dnh - br->bh) : 1);
            int ox = os_rng_int(&st, 0, (dnw > br->bw) ? (dnw - br->bw) : 1);
            bool fx = (os_rng_f(&st, 0.0f, 1.0f) < 0.5f);
            bool fy = (os_rng_f(&st, 0.0f, 1.0f) < 0.5f);

            double sum_l = 0.0;
            for (int ly = 0; ly < br->bh; ++ly) {
                for (int lx = 0; lx < br->bw; ++lx) {
                    sum_l += (double)os_sample_mirror_luma(dn, dnw, dnh, ox + lx, oy + ly, fx, fy);
                }
            }
            float mean_l = (float)(sum_l / (double)(br->bw * br->bh));
            if (mean_l < 1.0f) mean_l = 1.0f;

            float vv = br->is_wrap ? 0.035f : 0.075f;
            float cv = br->is_wrap ? 0.015f : 0.042f;
            float vs = 1.0f + os_rng_f(&st, -vv, vv);
            float c0 = 1.0f + os_rng_f(&st, -cv, cv);
            float c1 = 1.0f + os_rng_f(&st, -cv, cv);
            float c2 = 1.0f + os_rng_f(&st, -cv, cv);

            for (int p = 0; p < OS_N; ++p) {
                if (geom->bid[p] != br->id) continue;
                int ly = (int)fmodf(geom->y_warp[p] - (float)br->ys + (float)OS_H, (float)OS_H);
                int lx = (int)fmodf(geom->x_warp[p] - (float)br->xs + (float)OS_W, (float)OS_W);
                ly = os_clamp_i(ly, 0, br->bh - 1);
                lx = os_clamp_i(lx, 0, br->bw - 1);
                float pl = os_sample_mirror_luma(dn, dnw, dnh, ox + lx, oy + ly, fx, fy);
                float gr = clamp_f(1.0f + (pl / mean_l - 1.0f) * 1.15f, 0.72f, 1.32f);
                grain_canvas[p * 3 + 0] = gr * vs * c0;
                grain_canvas[p * 3 + 1] = gr * vs * c1;
                grain_canvas[p * 3 + 2] = gr * vs * c2;
            }
        }

        /* 2. Pure rough Perlin rock geology calibrated to v7 (Mean Luma ~86-88) */
        const int p_lp1[5] = { 5, 10, 20, 40, 80 }; const float w_lp1[5] = { 0.32f, 0.25f, 0.20f, 0.15f, 0.08f };
        const int p_lp2[4] = { 8, 16, 32, 80 };     const float w_lp2[4] = { 0.34f, 0.28f, 0.22f, 0.16f };
        /* work_f + 10*OS_N has 4*OS_N floats (sym_relief..cracks) unused until step 3 */
        os_domain_warped_perlin(7100 + theme * 173, p_lp1, w_lp1, 5, grad_scratch, sym_relief, local_p1);
        os_perlin_fbm(7200 + theme * 197, p_lp2, w_lp2, 4, grad_scratch, sym_relief, local_p2);

        for (int p = 0; p < OS_N; ++p) {
            float iw = interior_w[p];
            float p1 = warp_p1[p] * (1.0f - iw) + (0.45f * warp_p1[p] + 0.55f * local_p1[p]) * iw;
            float p2 = warp_p2[p] * (1.0f - iw) + (0.45f * warp_p2[p] + 0.55f * local_p2[p]) * iw;

            float w_warm = clamp_f((p1 + 0.26f) / 0.68f, 0.0f, 1.0f);
            float w_moss = clamp_f((p2 + 0.05f) / 0.65f, 0.0f, 1.0f);

            float br_c = 88.0f * (1.0f - w_warm) + 115.0f * w_warm;
            float bg_c = 98.0f * (1.0f - w_warm) + 105.0f * w_warm;
            float bb_c = 96.0f * (1.0f - w_warm) +  85.0f * w_warm;

            float mr = br_c * (1.0f - 0.58f * w_moss) +  80.0f * (0.58f * w_moss);
            float mg = bg_c * (1.0f - 0.58f * w_moss) + 100.0f * (0.58f * w_moss);
            float mb_c = bb_c * (1.0f - 0.58f * w_moss) + 77.0f * (0.58f * w_moss);

            float vp = clamp_f((mineral_veins[p] - 0.42f) * 2.3f, 0.0f, 1.0f) * 0.16f;
            mr   = mr   * (1.0f - vp) + 134.0f * vp;
            mg   = mg   * (1.0f - vp) + 129.0f * vp;
            mb_c = mb_c * (1.0f - vp) + 112.0f * vp;

            float dp = clamp_f((-pits[p] - 0.14f) * 1.6f, 0.0f, 1.0f);
            float pq = clamp_f(( pits[p] - 0.22f) * 1.5f, 0.0f, 1.0f);
            float pf = 1.0f - 0.22f * dp + 0.14f * pq;

            float ny = geom->brick_norm_y[p];
            float p2p = (p2 > 0.0f) ? p2 : 0.0f;
            float top_dry  = clamp_f((0.24f - ny) / 0.24f, 0.0f, 1.0f) * (0.5f + 0.5f * ((p2p < 1.0f) ? p2p : 1.0f));
            float bot_damp = clamp_f((ny - 0.68f) / 0.32f, 0.0f, 1.0f);
            float gf = pf * (1.0f + 0.05f * top_dry - 0.11f * bot_damp);

            float r0 = clamp_f(mr   * gf * grain_canvas[p * 3 + 0], 0.0f, 255.0f);
            float g0 = clamp_f(mg   * gf * grain_canvas[p * 3 + 1], 0.0f, 255.0f);
            float b0 = clamp_f(mb_c * gf * grain_canvas[p * 3 + 2], 0.0f, 255.0f);
            stone_rgb[p * 3 + 0] = r0;
            stone_rgb[p * 3 + 1] = g0;
            stone_rgb[p * 3 + 2] = b0;
            luma_buf[p] = os_rgb_luma(r0, g0, b0) / 255.0f;
            total_h[p] = 0.14f * p1 + 0.09f * p2 + 0.24f * rough_grit[p]
                       + 0.13f * pits[p] + 0.05f * (mineral_veins[p] - 0.2f);
        }

        gauss_blur_2d_f32(luma_buf, luma_blur, OS_W, OS_H, 2.0f);

        /* 3. Bold 33x33 outward bas-relief symbols, corner glyphs & subtle rock cracks */
        memset(sym_relief,  0, (size_t)OS_N * sizeof(float));
        memset(moat_depth,  0, (size_t)OS_N * sizeof(float));
        memset(glyph_depth, 0, (size_t)OS_N * sizeof(float));
        memset(cracks,      0, (size_t)OS_N * sizeof(float));

        if (has_sym) {
            for (int k = 0; k < 4; ++k) {
                os_extract_ball_symbol_bold(ba_sym, theme * 4 + k, sym33);
                os_stamp_toroidal_max(sym_relief, sym33, 33, 33, sym_cx[k], sym_cy[k], 1.0f);
                os_stamp_toroidal_max(moat_depth, tab_moat, 36, 36, sym_cx[k], sym_cy[k], 1.0f);
            }
        }

        typedef struct { int type; int gx; int gy; float gw; } OsGlyphPos;
        static const OsGlyphPos gpos[3][6] = {
            { {0, 67,13,0.56f}, {2,117,28,0.58f}, {1, 88,52,0.54f}, {2,28, 92,0.56f}, {0,99,147,0.54f}, {2,148, 12,0.52f} },
            { {2, 67,13,0.58f}, {1,117,28,0.54f}, {2,136,68,0.56f}, {0,83,108,0.54f}, {2,48,132,0.58f}, {1,148, 52,0.52f} },
            { {1, 67,13,0.54f}, {0,117,28,0.56f}, {0,136,68,0.54f}, {2,83,108,0.56f}, {1,48,132,0.54f}, {2,148,132,0.52f} }
        };
        for (int gi = 0; gi < 6; ++gi) {
            int tp = gpos[theme][gi].type;
            if (tp == 0) os_stamp_toroidal_max(glyph_depth, swirl1,     15, 15, gpos[theme][gi].gx, gpos[theme][gi].gy, gpos[theme][gi].gw);
            else if (tp == 1) os_stamp_toroidal_max(glyph_depth, swirl2,15, 15, gpos[theme][gi].gx, gpos[theme][gi].gy, gpos[theme][gi].gw);
            else os_stamp_toroidal_max(glyph_depth, meander_sq,        14, 14, gpos[theme][gi].gx, gpos[theme][gi].gy, gpos[theme][gi].gw);
        }

        /* Subtle branching cracks */
        {
            uint64_t cst = (uint64_t)(500 + theme * 77) * 0x9E3779B97F4A7C15ULL + 3ULL;
            float *cr_raw = luma_buf;
            memset(cr_raw, 0, (size_t)OS_N * sizeof(float));
            for (int c = 0; c < 6; ++c) {
                float cx = os_rng_f(&cst, 16.0f, (float)(OS_W - 16));
                float cy = os_rng_f(&cst, 16.0f, (float)(OS_H - 16));
                float ang = os_rng_f(&cst, 0.0f, (float)(2.0 * M_PI));
                int steps = os_rng_int(&cst, 10, 22);
                for (int s = 0; s < steps; ++s) {
                    ang += os_rng_f(&cst, -0.42f, 0.42f);
                    cx += cosf(ang);
                    cy += sinf(ang);
                    int ix = (int)(cx + 0.5f), iy = (int)(cy + 0.5f);
                    if (ix >= 4 && ix < OS_W - 4 && iy >= 4 && iy < OS_H - 4) {
                        float cv = os_rng_f(&cst, 0.45f, 0.85f);
                        if (cv > cr_raw[iy * OS_W + ix]) cr_raw[iy * OS_W + ix] = cv;
                    }
                }
            }
            gauss_blur_2d_f32(cr_raw, cracks, OS_W, OS_H, 0.40f);
        }

        for (int p = 0; p < OS_N; ++p) {
            float carve_safe = clamp_f((geom->d_eff[p] - 1.5f) / 1.4f, 0.0f, 1.0f);
            float moat_safe  = clamp_f((geom->d_eff[p] - 1.2f) / 1.2f, 0.0f, 1.0f);
            sym_relief[p]  *= carve_safe;
            moat_depth[p]  *= moat_safe;
            glyph_depth[p] *= carve_safe;
            cracks[p]       = clamp_f(cracks[p] * 1.1f, 0.0f, 1.0f) * (1.0f - geom->mortar_mask[p]) * 0.34f;

            float brush_bump = (luma_buf[p] - luma_blur[p]) * 0.25f;
            float rock_bump = (total_h[p] + brush_bump) * (1.0f - 0.52f * sym_relief[p]);
            total_h[p] = geom->plat_h[p] + 1.32f * sym_relief[p] - 0.16f * moat_depth[p]
                       - 0.28f * glyph_depth[p] - 0.26f * cracks[p] + rock_bump;
        }

        /* 4. Top-left 3D lighting, cast symbol shadow & moss crevices -> out_rgb_480x160 */
        int x_off = theme * OS_W;
        for (int y = 0; y < OS_H; ++y) {
            int ym1 = (y + OS_H - 1) % OS_H;
            int yp1 = (y + 1) % OS_H;
            int ym2 = (y + OS_H - 2) % OS_H;
            for (int x = 0; x < OS_W; ++x) {
                int xm1 = (x + OS_W - 1) % OS_W;
                int xp1 = (x + 1) % OS_W;
                int xm2 = (x + OS_W - 2) % OS_W;
                int p = y * OS_W + x;

                float gx = 0.5f * (total_h[y * OS_W + xp1] - total_h[y * OS_W + xm1]);
                float gy = 0.5f * (total_h[yp1 * OS_W + x] - total_h[ym1 * OS_W + x]);
                float dir_light = 0.72f * (gx + gy);

                float ew = 1.0f + 0.24f * edge_wear[p];
                float lit = (dir_light >= 0.0f)
                    ? (1.0f + clamp_f(dir_light * 1.45f * ew, 0.0f, 0.72f) * 0.46f)
                    : (1.0f - clamp_f(-dir_light * 1.50f * ew, 0.0f, 0.72f) * 0.46f);
                lit = clamp_f(lit, 0.44f, 1.42f);

                float sh1 = sym_relief[ym1 * OS_W + xm1];
                float sh2 = sym_relief[ym2 * OS_W + xm2];
                float cast_sh = clamp_f((0.72f * sh1 + 0.42f * sh2) * (1.0f - sym_relief[p]), 0.0f, 1.0f);
                float odt = (geom->dist_top[p] - 0.8f > 0.0f) ? (geom->dist_top[p] - 0.8f) : 0.0f;
                float overhang_sh = expf(-(odt * odt) / 14.0f) * 0.14f;

                float ao_shade = 1.0f - clamp_f(0.48f * cast_sh + overhang_sh + 0.22f * moat_depth[p]
                                                + 0.35f * glyph_depth[p] + 0.46f * cracks[p], 0.0f, 0.64f);
                float srp = (sym_relief[p] > 0.0f) ? ((sym_relief[p] < 1.0f) ? sym_relief[p] : 1.0f) : 0.0f;
                float raised_pop = 1.0f + 0.10f * srp;
                float edge_ao = clamp_f(0.84f + 0.16f * (geom->d_eff[p] / 2.6f), 0.76f, 1.0f);
                float shade_mul = lit * ao_shade * raised_pop * edge_ao;

                float mm = geom->mortar_mask[p];
                float nj = geom->d_eff[p] - 1.3f;
                float near_joint = expf(-(nj * nj) / 7.0f);
                float pore_moss  = clamp_f((-pits[p] - 0.08f) * 0.55f, 0.0f, 0.40f);
                float ma = clamp_f((0.58f * near_joint + 0.28f * clamp_f(moss_p[p] + 0.22f, 0.0f, 1.0f)
                                    + 0.20f * pore_moss - 0.34f) * 0.88f, 0.0f, 0.44f);
                float sym_prot = 1.0f - 0.94f * clamp_f(sym_relief[p] * 1.8f + cast_sh * 1.2f, 0.0f, 1.0f);
                ma *= sym_prot;

                const float mortar_rgb[3] = { 18.0f, 22.0f, 19.0f };
                uint8_t *dst_px = out_rgb_480x160 + ((size_t)y * 480u + (size_t)(x_off + x)) * 3u;
                for (int c = 0; c < 3; ++c) {
                    float shaded_c = stone_rgb[p * 3 + c] * shade_mul;
                    float with_mortar = shaded_c * (1.0f - mm) + mortar_rgb[c] * mm;
                    float final_c = with_mortar * (1.0f - ma) + moss_tile[p * 3 + c] * ma;
                    dst_px[c] = clamp_u8_f(final_c);
                }
            }
        }
    }

    free(glyph_buf);
    free(grad_scratch); free(scratch6); free(geom); free(stone_rgb); free(moss_tile);
    free(panel0); free(panel1); free(panel2); free(panel3); free(work_f);
    return true;
}
