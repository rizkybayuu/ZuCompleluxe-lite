/* zuma_rotator.h - Adaptive CPUID-Dispatched 2x2 Bilinear Software Image Rotator
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite (Full & Lite Edition compatible)
 *
 * Architecture:
 *   - Replaces PopCap's incomplete software BltRotated loops (which reject
 *     colorize tint != White and have no DRAWMODE_ADDITIVE support) with a fast,
 *     zero-stall CPU-native renderer keeping DirectDraw on 32-bit/16-bit system
 *     RAM surfaces (eliminating Direct3D7/WDDM PCIe lock stalls and >4GB VRAM checks).
 *   - Runtime CPUID + OS XS/XMMI64 detection:
 *       * Modern CPUs (SSE2): executes __attribute__((target("sse2"))) SIMD inner loops.
 *       * Legacy CPUs (pre-SSE2): falls back transparently to pure 16:16 fixed-point integer loops.
 *   - Supports 32-bit ARGB & 8-bit palettized sources, 32-bit XRGB/ARGB & 16-bit
 *     RGB565/555 destinations, RGBA colorize tinting, DRAWMODE_NORMAL & ADDITIVE,
 *     exact Porter-Duff destination alpha when writing MemoryImage buffers,
 *     scale factors (for Gun::DrawScaled intro/outro frog zoom), and srcRect clamping
 *     so vertical sprite sheets (e.g. 50-frame baBall strips) never bleed across frames.
 */
#ifndef ZUMA_ROTATOR_H
#define ZUMA_ROTATOR_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <cpuid.h>
#include <emmintrin.h>
#include "zuma_hook_util.h"

#if defined(__GNUC__) && defined(__i386__)
#define ZC_ALIGN_STACK __attribute__((force_align_arg_pointer))
#else
#define ZC_ALIGN_STACK
#endif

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
} ZR_DDPIXELFORMAT;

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
    ZR_DDPIXELFORMAT ddpfPixelFormat;
    DWORD ddsCaps[4];
    DWORD dwTextureStage;
} ZR_DDSURFACEDESC2;
#pragma pack(pop)

typedef uint8_t  (__attribute__((thiscall)) *ZR_DDLockFn)(void *self);
typedef uint8_t  (__attribute__((thiscall)) *ZR_DDUnlockFn)(void *self);
typedef void     (__attribute__((thiscall)) *ZR_VoidThisFn)(void *self);

typedef struct ZR_SrcView {
    const uint32_t *bits32;
    const uint32_t *palette;
    const uint8_t  *indices;
    int full_w;
    int full_h;
    int rect_x;
    int rect_y;
    int rect_w;
    int rect_h;
} ZR_SrcView;

typedef struct ZR_DstView {
    uint8_t *base;
    int pitch;
    int w;
    int h;
    int bpp;           /* 32 or 16 */
    int is_565;        /* for bpp == 16 */
    int is_bgr32;      /* rare 0xXXBBGGRR 32-bit surface */
    int dst_has_alpha; /* 1 for MemoryImage ARGB buffer, 0 for DD surface */
} ZR_DstView;

typedef struct ZR_ColorPrep {
    int cr, cg, cb, ca;
    int m_r, m_g, m_b, ca256; /* 0..256 scale factors */
    int is_white;
    int additive;
} ZR_ColorPrep;

/* Runtime CPUID + OS SSE2 detection cached safely */
static inline int zr_has_sse2(void)
{
    static volatile LONG s_cached = -1;
    LONG cur = s_cached;
    if (cur >= 0) return (int)cur;

    int ok = 0;
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    if (__get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
        if ((edx & (1u << 26)) != 0 && IsProcessorFeaturePresent(10)) {
            ok = 1;
        }
    }
    InterlockedExchange(&s_cached, ok);
    return ok;
}

static inline int zr_clamp255(int v)
{
    if (v < 0) return 0;
    if (v > 255) return 255;
    return v;
}

static inline int32_t zr_fp_floor_i(int32_t fp)
{
    return (fp >= 0) ? (int32_t)((uint32_t)fp >> 16)
                     : (int32_t)(~((uint32_t)(~fp) >> 16));
}

static inline void zr_bilinear_weights(int32_t u_fp, int32_t v_fp,
                                       int *ix, int *iy, int bw[4])
{
    int iux = (int)zr_fp_floor_i(u_fp);
    int iuy = (int)zr_fp_floor_i(v_fp);
    int fx  = (int)(((uint32_t)u_fp >> 8) & 0xFFu);
    int fy  = (int)(((uint32_t)v_fp >> 8) & 0xFFu);
    int ifx = 256 - fx;
    int ify = 256 - fy;
    *ix = iux;
    *iy = iuy;
    bw[0] = (ifx * ify) >> 8;
    bw[1] = ( fx * ify) >> 8;
    bw[2] = (ifx *  fy) >> 8;
    bw[3] = 256 - (bw[0] + bw[1] + bw[2]);
}

static inline int64_t zr_floor_div64(int64_t num, int64_t den)
{
    int64_t q = num / den;
    int64_t r = num % den;
    if (r < 0) q--;
    return q;
}

static inline int64_t zr_ceil_div64(int64_t num, int64_t den)
{
    int64_t q = num / den;
    int64_t r = num % den;
    if (r > 0) q++;
    return q;
}

static inline void zr_clip_fp_axis(int32_t p0, int32_t dp, int32_t min_fp, int32_t max_fp,
                                   int *io_lo, int *io_hi)
{
    if (*io_lo >= *io_hi) return;
    if (dp == 0) {
        if (p0 < min_fp || p0 > max_fp) {
            *io_lo = 1;
            *io_hi = 0;
        }
        return;
    }

    int64_t lo_bound, hi_bound;
    if (dp > 0) {
        lo_bound = zr_ceil_div64((int64_t)min_fp - (int64_t)p0, (int64_t)dp);
        hi_bound = zr_floor_div64((int64_t)max_fp - (int64_t)p0, (int64_t)dp) + 1;
    } else {
        int64_t d = -(int64_t)dp;
        lo_bound = zr_ceil_div64((int64_t)p0 - (int64_t)max_fp, d);
        hi_bound = zr_floor_div64((int64_t)p0 - (int64_t)min_fp, d) + 1;
    }

    if (lo_bound > (int64_t)*io_lo) *io_lo = (lo_bound > (int64_t)*io_hi) ? *io_hi : (int)lo_bound;
    if (hi_bound < (int64_t)*io_hi) *io_hi = (hi_bound < (int64_t)*io_lo) ? *io_lo : (int)hi_bound;
}

static inline uint32_t zr_read_src_safe(const ZR_SrcView *sv, int ix, int iy)
{
    if (ix < 0 || ix >= sv->rect_w || iy < 0 || iy >= sv->rect_h) return 0u;
    int idx = (sv->rect_y + iy) * sv->full_w + (sv->rect_x + ix);
    return sv->bits32 ? sv->bits32[idx] : sv->palette[sv->indices[idx]];
}

static inline void zr_unpack_16_to_rgb(uint16_t px, int is_565, int *r, int *g, int *b)
{
    if (is_565) {
        int r5 = (px >> 11) & 0x1F;
        int g6 = (px >>  5) & 0x3F;
        int b5 =  px        & 0x1F;
        *r = (r5 << 3) | (r5 >> 2);
        *g = (g6 << 2) | (g6 >> 4);
        *b = (b5 << 3) | (b5 >> 2);
    } else {
        int r5 = (px >> 10) & 0x1F;
        int g5 = (px >>  5) & 0x1F;
        int b5 =  px        & 0x1F;
        *r = (r5 << 3) | (r5 >> 2);
        *g = (g5 << 3) | (g5 >> 2);
        *b = (b5 << 3) | (b5 >> 2);
    }
}

static inline uint16_t zr_pack_rgb_to_16(int r, int g, int b, int is_565)
{
    if (is_565) {
        return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    }
    return (uint16_t)(((r & 0xF8) << 7) | ((g & 0xF8) << 2) | (b >> 3));
}

/* Blend one sampled pixel (from border or scalar path) into dst buffer */
static inline void zr_blend_sample_scalar(
    const ZR_DstView *dv, uint8_t *dst_ptr, int dst_x_px,
    uint32_t p00, uint32_t p10, uint32_t p01, uint32_t p11,
    int bw00, int bw10, int bw01, int bw11,
    const ZR_ColorPrep *cp)
{
    int a00 = (int)(p00 >> 24);
    int a10 = (int)(p10 >> 24);
    int a01 = (int)(p01 >> 24);
    int a11 = (int)(p11 >> 24);

    int w00 = (bw00 * (a00 + (a00 >> 7))) >> 8;
    int w10 = (bw10 * (a10 + (a10 >> 7))) >> 8;
    int w01 = (bw01 * (a01 + (a01 >> 7))) >> 8;
    int w11 = (bw11 * (a11 + (a11 >> 7))) >> 8;
    int a_sum = w00 + w10 + w01 + w11;
    if (a_sum <= 0) return;

    int sr = ((int)((p00 >> 16) & 0xFF) * w00 + (int)((p10 >> 16) & 0xFF) * w10 +
              (int)((p01 >> 16) & 0xFF) * w01 + (int)((p11 >> 16) & 0xFF) * w11) >> 8;
    int sg = ((int)((p00 >>  8) & 0xFF) * w00 + (int)((p10 >>  8) & 0xFF) * w10 +
              (int)((p01 >>  8) & 0xFF) * w01 + (int)((p11 >>  8) & 0xFF) * w11) >> 8;
    int sb = ((int)( p00        & 0xFF) * w00 + (int)( p10        & 0xFF) * w10 +
              (int)( p01        & 0xFF) * w01 + (int)( p11        & 0xFF) * w11) >> 8;

    int a_out = a_sum;
    if (!cp->is_white) {
        sr = (sr * cp->m_r) >> 8;
        sg = (sg * cp->m_g) >> 8;
        sb = (sb * cp->m_b) >> 8;
        a_out = (a_sum * cp->ca256) >> 8;
        if (a_out <= 0) return;
    }
    if (sr > 255) sr = 255;
    if (sg > 255) sg = 255;
    if (sb > 255) sb = 255;

    if (dv->bpp == 32) {
        uint32_t *dp = ((uint32_t *)dst_ptr) + dst_x_px;
        if (cp->additive) {
            uint32_t d = *dp;
            int dr = (int)(dv->is_bgr32 ? (d & 0xFF) : ((d >> 16) & 0xFF)) + sr;
            int dg = (int)((d >> 8) & 0xFF) + sg;
            int db = (int)(dv->is_bgr32 ? ((d >> 16) & 0xFF) : (d & 0xFF)) + sb;
            if (dr > 255) dr = 255;
            if (dg > 255) dg = 255;
            if (db > 255) db = 255;
            uint32_t da = dv->dst_has_alpha ? (d & 0xFF000000u) : 0xFF000000u;
            *dp = dv->is_bgr32
                ? (da | ((uint32_t)db << 16) | ((uint32_t)dg << 8) | (uint32_t)dr)
                : (da | ((uint32_t)dr << 16) | ((uint32_t)dg << 8) | (uint32_t)db);
            return;
        }
        if (a_out >= 255) {
            *dp = dv->is_bgr32
                ? (0xFF000000u | ((uint32_t)sb << 16) | ((uint32_t)sg << 8) | (uint32_t)sr)
                : (0xFF000000u | ((uint32_t)sr << 16) | ((uint32_t)sg << 8) | (uint32_t)sb);
            return;
        }
        uint32_t d = *dp;
        int dr = (int)(dv->is_bgr32 ? (d & 0xFF) : ((d >> 16) & 0xFF));
        int dg = (int)((d >> 8) & 0xFF);
        int db = (int)(dv->is_bgr32 ? ((d >> 16) & 0xFF) : (d & 0xFF));
        int inv_a = 256 - a_out;
        if (dv->dst_has_alpha) {
            int da = (int)(d >> 24);
            if (da == 0) {
                int oa = a_out;
                int or_ = (oa > 0) ? (sr * 256 / oa) : 0;
                int og_ = (oa > 0) ? (sg * 256 / oa) : 0;
                int ob_ = (oa > 0) ? (sb * 256 / oa) : 0;
                if (or_ > 255) or_ = 255;
                if (og_ > 255) og_ = 255;
                if (ob_ > 255) ob_ = 255;
                *dp = ((uint32_t)oa << 24) | ((uint32_t)or_ << 16) | ((uint32_t)og_ << 8) | (uint32_t)ob_;
                return;
            }
            if (da < 255) {
                int d_inv = (da * inv_a) >> 8;
                int oa = a_out + d_inv;
                if (oa > 255) oa = 255;
                int or_ = (sr * 256 + dr * d_inv) / (oa > 0 ? oa : 1);
                int og_ = (sg * 256 + dg * d_inv) / (oa > 0 ? oa : 1);
                int ob_ = (sb * 256 + db * d_inv) / (oa > 0 ? oa : 1);
                if (or_ > 255) or_ = 255;
                if (og_ > 255) og_ = 255;
                if (ob_ > 255) ob_ = 255;
                *dp = ((uint32_t)oa << 24) | ((uint32_t)or_ << 16) | ((uint32_t)og_ << 8) | (uint32_t)ob_;
                return;
            }
        }
        int or_ = sr + ((dr * inv_a) >> 8);
        int og_ = sg + ((dg * inv_a) >> 8);
        int ob_ = sb + ((db * inv_a) >> 8);
        if (or_ > 255) or_ = 255;
        if (og_ > 255) og_ = 255;
        if (ob_ > 255) ob_ = 255;
        *dp = dv->is_bgr32
            ? (0xFF000000u | ((uint32_t)ob_ << 16) | ((uint32_t)og_ << 8) | (uint32_t)or_)
            : (0xFF000000u | ((uint32_t)or_ << 16) | ((uint32_t)og_ << 8) | (uint32_t)ob_);
    } else {
        uint16_t *dp = ((uint16_t *)dst_ptr) + dst_x_px;
        int dr = 0, dg = 0, db = 0;
        if (cp->additive) {
            zr_unpack_16_to_rgb(*dp, dv->is_565, &dr, &dg, &db);
            int or_ = dr + sr; if (or_ > 255) or_ = 255;
            int og_ = dg + sg; if (og_ > 255) og_ = 255;
            int ob_ = db + sb; if (ob_ > 255) ob_ = 255;
            *dp = zr_pack_rgb_to_16(or_, og_, ob_, dv->is_565);
            return;
        }
        if (a_out >= 255) {
            *dp = zr_pack_rgb_to_16(sr, sg, sb, dv->is_565);
            return;
        }
        zr_unpack_16_to_rgb(*dp, dv->is_565, &dr, &dg, &db);
        int inv_a = 256 - a_out;
        int or_ = sr + ((dr * inv_a) >> 8); if (or_ > 255) or_ = 255;
        int og_ = sg + ((dg * inv_a) >> 8); if (og_ > 255) og_ = 255;
        int ob_ = sb + ((db * inv_a) >> 8); if (ob_ > 255) ob_ = 255;
        *dp = zr_pack_rgb_to_16(or_, og_, ob_, dv->is_565);
    }
}

/* Edge-border span helper (handles pixels where bilinear window partially exits srcRect) */
static void zr_scanline_border_scalar(
    const ZR_SrcView *sv, const ZR_DstView *dv, uint8_t *dst_row,
    int x_s, int x_e, int32_t u_fp, int32_t v_fp, int32_t du, int32_t dv_step,
    const ZR_ColorPrep *cp)
{
    for (int x = x_s; x < x_e; x++) {
        int ix = 0, iy = 0;
        int bw[4];
        zr_bilinear_weights(u_fp, v_fp, &ix, &iy, bw);
        uint32_t p00 = zr_read_src_safe(sv, ix,     iy);
        uint32_t p10 = zr_read_src_safe(sv, ix + 1, iy);
        uint32_t p01 = zr_read_src_safe(sv, ix,     iy + 1);
        uint32_t p11 = zr_read_src_safe(sv, ix + 1, iy + 1);
        zr_blend_sample_scalar(dv, dst_row, x, p00, p10, p01, p11, bw[0], bw[1], bw[2], bw[3], cp);
        u_fp += du;
        v_fp += dv_step;
    }
}

/* Pre-SSE2 Scalar Integer Fixed-Point Interior Kernel (branchless src access) */
static void zr_scanline_interior_scalar(
    const ZR_SrcView *sv, const ZR_DstView *dv, uint8_t *dst_row,
    int x_s, int x_e, int32_t u_fp, int32_t v_fp, int32_t du, int32_t dv_step,
    const ZR_ColorPrep *cp)
{
    int fw = sv->full_w;
    int sx0 = sv->rect_x;
    int sy0 = sv->rect_y;
    const uint32_t *bits32 = sv->bits32;
    const uint32_t *pal = sv->palette;
    const uint8_t  *ind = sv->indices;
    const int fast_white_normal_32 = (cp->is_white && !cp->additive && dv->bpp == 32 && !dv->is_bgr32);
    uint32_t *dp32 = (uint32_t *)dst_row + x_s;

    for (int x = x_s; x < x_e; x++, dp32++) {
        int ix = (int)((uint32_t)u_fp >> 16);
        int iy = (int)((uint32_t)v_fp >> 16);
        int idx = (sy0 + iy) * fw + (sx0 + ix);
        uint32_t p00, p10, p01, p11;
        if (bits32) {
            p00 = bits32[idx];
            p10 = bits32[idx + 1];
            p01 = bits32[idx + fw];
            p11 = bits32[idx + fw + 1];
        } else {
            p00 = pal[ind[idx]];
            p10 = pal[ind[idx + 1]];
            p01 = pal[ind[idx + fw]];
            p11 = pal[ind[idx + fw + 1]];
        }

        if (((p00 | p10 | p01 | p11) & 0xFF000000u) == 0u) {
            u_fp += du;
            v_fp += dv_step;
            continue;
        }

        int fx = (u_fp >> 8) & 0xFF;
        int fy = (v_fp >> 8) & 0xFF;
        int ifx = 256 - fx;
        int ify = 256 - fy;
        int bw0 = (ifx * ify) >> 8;
        int bw1 = ( fx * ify) >> 8;
        int bw2 = (ifx *  fy) >> 8;
        int bw3 = 256 - (bw0 + bw1 + bw2);

        if (fast_white_normal_32 && ((p00 & p10 & p01 & p11) >= 0xFF000000u)) {
            uint32_t rb = ((((p00 & 0x00FF00FFu) * (uint32_t)bw0) +
                            ((p10 & 0x00FF00FFu) * (uint32_t)bw1) +
                            ((p01 & 0x00FF00FFu) * (uint32_t)bw2) +
                            ((p11 & 0x00FF00FFu) * (uint32_t)bw3)) >> 8) & 0x00FF00FFu;
            uint32_t g  = ((((p00 & 0x0000FF00u) * (uint32_t)bw0) +
                            ((p10 & 0x0000FF00u) * (uint32_t)bw1) +
                            ((p01 & 0x0000FF00u) * (uint32_t)bw2) +
                            ((p11 & 0x0000FF00u) * (uint32_t)bw3)) >> 8) & 0x0000FF00u;
            *dp32 = 0xFF000000u | rb | g;
            u_fp += du;
            v_fp += dv_step;
            continue;
        }

        zr_blend_sample_scalar(dv, dst_row, x, p00, p10, p01, p11, bw0, bw1, bw2, bw3, cp);
        u_fp += du;
        v_fp += dv_step;
    }
}

/* Modern CPU SSE2 Fast Interior Kernel (zero bounds checks, 128-bit parallel RGBA) */
static __attribute__((target("sse2"))) ZC_ALIGN_STACK void zr_scanline_interior_sse2_32(
    const ZR_SrcView *sv, uint8_t *dst_row, int dst_has_alpha,
    int x_s, int x_e, int32_t u_fp, int32_t v_fp, int32_t du, int32_t dv_step,
    const ZR_ColorPrep *cp)
{
    int fw = sv->full_w;
    int sx0 = sv->rect_x;
    int sy0 = sv->rect_y;
    const uint32_t *bits32 = sv->bits32;
    const uint32_t *pal = sv->palette;
    const uint8_t  *ind = sv->indices;
    uint32_t *dp = (uint32_t *)dst_row + x_s;
    const int fast_white_normal = (cp->is_white && !cp->additive);

    const __m128i zero = _mm_setzero_si128();
    const __m128i tint_vec = _mm_set_epi16(0, 0, 0, 0,
        (short)cp->ca256, (short)cp->m_r, (short)cp->m_g, (short)cp->m_b);
    const __m128i alpha_opaque = _mm_set1_epi32((int)0xFF000000u);

    for (int x = x_s; x < x_e; x++, dp++) {
        int ix = (int)((uint32_t)u_fp >> 16);
        int iy = (int)((uint32_t)v_fp >> 16);
        int idx = (sy0 + iy) * fw + (sx0 + ix);
        uint32_t p00, p10, p01, p11;
        if (bits32) {
            p00 = bits32[idx];
            p10 = bits32[idx + 1];
            p01 = bits32[idx + fw];
            p11 = bits32[idx + fw + 1];
        } else {
            p00 = pal[ind[idx]];
            p10 = pal[ind[idx + 1]];
            p01 = pal[ind[idx + fw]];
            p11 = pal[ind[idx + fw + 1]];
        }

        if (((p00 | p10 | p01 | p11) & 0xFF000000u) == 0u) {
            u_fp += du;
            v_fp += dv_step;
            continue;
        }

        int fx = (u_fp >> 8) & 0xFF;
        int fy = (v_fp >> 8) & 0xFF;
        int ifx = 256 - fx;
        int ify = 256 - fy;
        int bw0 = (ifx * ify) >> 8;
        int bw1 = ( fx * ify) >> 8;
        int bw2 = (ifx *  fy) >> 8;
        int bw3 = 256 - (bw0 + bw1 + bw2);

        if (fast_white_normal && ((p00 & p10 & p01 & p11) >= 0xFF000000u)) {
            __m128i s0 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p00), zero);
            __m128i s1 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p10), zero);
            __m128i s2 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p01), zero);
            __m128i s3 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p11), zero);

            __m128i acc = _mm_mullo_epi16(s0, _mm_set1_epi16((short)bw0));
            acc = _mm_add_epi16(acc, _mm_mullo_epi16(s1, _mm_set1_epi16((short)bw1)));
            acc = _mm_add_epi16(acc, _mm_mullo_epi16(s2, _mm_set1_epi16((short)bw2)));
            acc = _mm_add_epi16(acc, _mm_mullo_epi16(s3, _mm_set1_epi16((short)bw3)));
            __m128i src16 = _mm_srli_epi16(acc, 8);
            __m128i spk = _mm_or_si128(_mm_packus_epi16(src16, zero), alpha_opaque);
            *dp = (uint32_t)_mm_cvtsi128_si32(spk);
            u_fp += du;
            v_fp += dv_step;
            continue;
        }

        int a00 = (int)(p00 >> 24);
        int a10 = (int)(p10 >> 24);
        int a01 = (int)(p01 >> 24);
        int a11 = (int)(p11 >> 24);

        int w0 = (bw0 * (a00 + (a00 >> 7))) >> 8;
        int w1 = (bw1 * (a10 + (a10 >> 7))) >> 8;
        int w2 = (bw2 * (a01 + (a01 >> 7))) >> 8;
        int w3 = (bw3 * (a11 + (a11 >> 7))) >> 8;
        int a_sum = w0 + w1 + w2 + w3;
        if (a_sum <= 0) {
            u_fp += du;
            v_fp += dv_step;
            continue;
        }

        __m128i s0 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p00), zero);
        __m128i s1 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p10), zero);
        __m128i s2 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p01), zero);
        __m128i s3 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p11), zero);

        __m128i acc = _mm_mullo_epi16(s0, _mm_set1_epi16((short)w0));
        acc = _mm_add_epi16(acc, _mm_mullo_epi16(s1, _mm_set1_epi16((short)w1)));
        acc = _mm_add_epi16(acc, _mm_mullo_epi16(s2, _mm_set1_epi16((short)w2)));
        acc = _mm_add_epi16(acc, _mm_mullo_epi16(s3, _mm_set1_epi16((short)w3)));
        __m128i src16 = _mm_srli_epi16(acc, 8); /* [B, G, R, A] in 0..255 */

        int a_out = a_sum;
        if (!cp->is_white) {
            src16 = _mm_srli_epi16(_mm_mullo_epi16(src16, tint_vec), 8);
            a_out = (a_sum * cp->ca256) >> 8;
            if (a_out <= 0) {
                u_fp += du;
                v_fp += dv_step;
                continue;
            }
        }

        if (cp->additive) {
            __m128i spk = _mm_packus_epi16(src16, zero);
            uint32_t d = *dp;
            __m128i dpk = _mm_cvtsi32_si128((int)(d & 0x00FFFFFFu));
            __m128i sum = _mm_adds_epu8(_mm_and_si128(spk, _mm_set1_epi32(0x00FFFFFF)), dpk);
            uint32_t out_rgb = (uint32_t)_mm_cvtsi128_si32(sum) & 0x00FFFFFFu;
            *dp = (dst_has_alpha ? (d & 0xFF000000u) : 0xFF000000u) | out_rgb;
        } else if (a_out >= 255) {
            __m128i spk = _mm_or_si128(_mm_packus_epi16(src16, zero), alpha_opaque);
            *dp = (uint32_t)_mm_cvtsi128_si32(spk);
        } else {
            uint32_t d = *dp;
            int da = (int)(d >> 24);
            if (!dst_has_alpha || da == 255) {
                __m128i dst16 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)d), zero);
                __m128i inv_v = _mm_set1_epi16((short)(256 - a_out));
                __m128i dsc16 = _mm_srli_epi16(_mm_mullo_epi16(dst16, inv_v), 8);
                __m128i res16 = _mm_adds_epu16(src16, dsc16);
                __m128i res8  = _mm_or_si128(_mm_packus_epi16(res16, zero), alpha_opaque);
                *dp = (uint32_t)_mm_cvtsi128_si32(res8);
            } else {
                /* Destination MemoryImage has partial transparency: preserve exact Porter-Duff alpha */
                uint32_t p_packed = (uint32_t)_mm_cvtsi128_si32(_mm_packus_epi16(src16, zero));
                int sb = (int)( p_packed        & 0xFF);
                int sg = (int)((p_packed >>  8) & 0xFF);
                int sr = (int)((p_packed >> 16) & 0xFF);
                int dr = (int)((d >> 16) & 0xFF);
                int dg = (int)((d >>  8) & 0xFF);
                int db = (int)( d        & 0xFF);
                int inv_a = 256 - a_out;
                int d_inv = (da * inv_a) >> 8;
                int oa = a_out + d_inv;
                if (oa > 255) oa = 255;
                int div = (oa > 0) ? oa : 1;
                int or_ = (sr * 256 + dr * d_inv) / div; if (or_ > 255) or_ = 255;
                int og_ = (sg * 256 + dg * d_inv) / div; if (og_ > 255) og_ = 255;
                int ob_ = (sb * 256 + db * d_inv) / div; if (ob_ > 255) ob_ = 255;
                *dp = ((uint32_t)oa << 24) | ((uint32_t)or_ << 16) | ((uint32_t)og_ << 8) | (uint32_t)ob_;
            }
        }

        u_fp += du;
        v_fp += dv_step;
    }
}

static __attribute__((target("sse2"))) ZC_ALIGN_STACK void zr_scanline_interior_sse2_16(
    const ZR_SrcView *sv, uint8_t *dst_row, int is_565,
    int x_s, int x_e, int32_t u_fp, int32_t v_fp, int32_t du, int32_t dv_step,
    const ZR_ColorPrep *cp)
{
    int fw = sv->full_w;
    int sx0 = sv->rect_x;
    int sy0 = sv->rect_y;
    const uint32_t *bits32 = sv->bits32;
    const uint32_t *pal = sv->palette;
    const uint8_t  *ind = sv->indices;
    uint16_t *dp = (uint16_t *)dst_row + x_s;
    const int fast_white_normal = (cp->is_white && !cp->additive);

    const __m128i zero = _mm_setzero_si128();
    const __m128i tint_vec = _mm_set_epi16(0, 0, 0, 0,
        (short)cp->ca256, (short)cp->m_r, (short)cp->m_g, (short)cp->m_b);

    for (int x = x_s; x < x_e; x++, dp++) {
        int ix = (int)((uint32_t)u_fp >> 16);
        int iy = (int)((uint32_t)v_fp >> 16);
        int idx = (sy0 + iy) * fw + (sx0 + ix);
        uint32_t p00, p10, p01, p11;
        if (bits32) {
            p00 = bits32[idx];
            p10 = bits32[idx + 1];
            p01 = bits32[idx + fw];
            p11 = bits32[idx + fw + 1];
        } else {
            p00 = pal[ind[idx]];
            p10 = pal[ind[idx + 1]];
            p01 = pal[ind[idx + fw]];
            p11 = pal[ind[idx + fw + 1]];
        }

        if (((p00 | p10 | p01 | p11) & 0xFF000000u) == 0u) {
            u_fp += du;
            v_fp += dv_step;
            continue;
        }

        int fx = (u_fp >> 8) & 0xFF;
        int fy = (v_fp >> 8) & 0xFF;
        int ifx = 256 - fx;
        int ify = 256 - fy;
        int bw0 = (ifx * ify) >> 8;
        int bw1 = ( fx * ify) >> 8;
        int bw2 = (ifx *  fy) >> 8;
        int bw3 = 256 - (bw0 + bw1 + bw2);

        if (fast_white_normal && ((p00 & p10 & p01 & p11) >= 0xFF000000u)) {
            __m128i s0 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p00), zero);
            __m128i s1 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p10), zero);
            __m128i s2 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p01), zero);
            __m128i s3 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p11), zero);

            __m128i acc = _mm_mullo_epi16(s0, _mm_set1_epi16((short)bw0));
            acc = _mm_add_epi16(acc, _mm_mullo_epi16(s1, _mm_set1_epi16((short)bw1)));
            acc = _mm_add_epi16(acc, _mm_mullo_epi16(s2, _mm_set1_epi16((short)bw2)));
            acc = _mm_add_epi16(acc, _mm_mullo_epi16(s3, _mm_set1_epi16((short)bw3)));
            __m128i src16 = _mm_srli_epi16(acc, 8);
            uint32_t s_packed = (uint32_t)_mm_cvtsi128_si32(_mm_packus_epi16(src16, zero));
            int sr = (int)((s_packed >> 16) & 0xFF);
            int sg = (int)((s_packed >>  8) & 0xFF);
            int sb = (int)( s_packed        & 0xFF);
            *dp = zr_pack_rgb_to_16(sr, sg, sb, is_565);
            u_fp += du;
            v_fp += dv_step;
            continue;
        }

        int a00 = (int)(p00 >> 24);
        int a10 = (int)(p10 >> 24);
        int a01 = (int)(p01 >> 24);
        int a11 = (int)(p11 >> 24);

        int w0 = (bw0 * (a00 + (a00 >> 7))) >> 8;
        int w1 = (bw1 * (a10 + (a10 >> 7))) >> 8;
        int w2 = (bw2 * (a01 + (a01 >> 7))) >> 8;
        int w3 = (bw3 * (a11 + (a11 >> 7))) >> 8;
        int a_sum = w0 + w1 + w2 + w3;
        if (a_sum <= 0) {
            u_fp += du;
            v_fp += dv_step;
            continue;
        }

        __m128i s0 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p00), zero);
        __m128i s1 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p10), zero);
        __m128i s2 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p01), zero);
        __m128i s3 = _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)p11), zero);

        __m128i acc = _mm_mullo_epi16(s0, _mm_set1_epi16((short)w0));
        acc = _mm_add_epi16(acc, _mm_mullo_epi16(s1, _mm_set1_epi16((short)w1)));
        acc = _mm_add_epi16(acc, _mm_mullo_epi16(s2, _mm_set1_epi16((short)w2)));
        acc = _mm_add_epi16(acc, _mm_mullo_epi16(s3, _mm_set1_epi16((short)w3)));
        __m128i src16 = _mm_srli_epi16(acc, 8);

        int a_out = a_sum;
        if (!cp->is_white) {
            src16 = _mm_srli_epi16(_mm_mullo_epi16(src16, tint_vec), 8);
            a_out = (a_sum * cp->ca256) >> 8;
            if (a_out <= 0) {
                u_fp += du;
                v_fp += dv_step;
                continue;
            }
        }

        uint32_t s_packed = (uint32_t)_mm_cvtsi128_si32(_mm_packus_epi16(src16, zero));
        int sr = (int)((s_packed >> 16) & 0xFF);
        int sg = (int)((s_packed >>  8) & 0xFF);
        int sb = (int)( s_packed        & 0xFF);

        if (cp->additive) {
            int dr = 0, dg = 0, db = 0;
            zr_unpack_16_to_rgb(*dp, is_565, &dr, &dg, &db);
            int or_ = dr + sr; if (or_ > 255) or_ = 255;
            int og_ = dg + sg; if (og_ > 255) og_ = 255;
            int ob_ = db + sb; if (ob_ > 255) ob_ = 255;
            *dp = zr_pack_rgb_to_16(or_, og_, ob_, is_565);
        } else if (a_out >= 255) {
            *dp = zr_pack_rgb_to_16(sr, sg, sb, is_565);
        } else {
            int dr = 0, dg = 0, db = 0;
            zr_unpack_16_to_rgb(*dp, is_565, &dr, &dg, &db);
            int inv_a = 256 - a_out;
            int or_ = sr + ((dr * inv_a) >> 8); if (or_ > 255) or_ = 255;
            int og_ = sg + ((dg * inv_a) >> 8); if (og_ > 255) og_ = 255;
            int ob_ = sb + ((db * inv_a) >> 8); if (ob_ > 255) ob_ = 255;
            *dp = zr_pack_rgb_to_16(or_, og_, ob_, is_565);
        }

        u_fp += du;
        v_fp += dv_step;
    }
}

/* Unified rotated+scaled blitter for both 32-bit/16-bit DD surfaces and 32-bit MemoryImages */
static void zr_blt_rotated_scaled_raw(
    const ZR_DstView *dv, const ZR_SrcView *sv,
    float dst_x, float dst_y,
    const int clip_rect[4], const int color[4], int draw_mode,
    double angle, int rot_cx, int rot_cy, float scale)
{
    if (!dv || !dv->base || !sv || dv->w <= 0 || dv->h <= 0 || sv->rect_w <= 0 || sv->rect_h <= 0) return;
    if (!sv->bits32 && (!sv->palette || !sv->indices)) return;
    if (scale <= 1e-5f) return;

    ZR_ColorPrep cp;
    cp.cr = color ? zr_clamp255(color[0]) : 255;
    cp.cg = color ? zr_clamp255(color[1]) : 255;
    cp.cb = color ? zr_clamp255(color[2]) : 255;
    cp.ca = color ? zr_clamp255(color[3]) : 255;
    cp.additive = (draw_mode == 1) ? 1 : 0;
    if (cp.ca == 0 || (cp.additive && cp.cr == 0 && cp.cg == 0 && cp.cb == 0)) return;

    cp.is_white = (cp.cr == 255 && cp.cg == 255 && cp.cb == 255 && cp.ca == 255);
    cp.ca256 = cp.ca + (cp.ca >> 7);
    cp.m_r   = ((cp.cr + (cp.cr >> 7)) * cp.ca256) >> 8;
    cp.m_g   = ((cp.cg + (cp.cg >> 7)) * cp.ca256) >> 8;
    cp.m_b   = ((cp.cb + (cp.cb >> 7)) * cp.ca256) >> 8;

    int cl_x0 = 0, cl_y0 = 0, cl_x1 = dv->w, cl_y1 = dv->h;
    if (clip_rect) {
        if (clip_rect[0] > cl_x0) cl_x0 = clip_rect[0];
        if (clip_rect[1] > cl_y0) cl_y0 = clip_rect[1];
        if (clip_rect[0] + clip_rect[2] < cl_x1) cl_x1 = clip_rect[0] + clip_rect[2];
        if (clip_rect[1] + clip_rect[3] < cl_y1) cl_y1 = clip_rect[1] + clip_rect[3];
    }
    if (cl_x0 >= cl_x1 || cl_y0 >= cl_y1) return;

    double cs = cos(angle);
    double sn = sin(angle);
    double sc = (double)scale;
    double pivot_x = (double)dst_x + (double)rot_cx;
    double pivot_y = (double)dst_y + (double)rot_cy;

    /* Forward map 4 source corners relative to pivot to compute tight clipped dst AABB */
    double min_lx = -(double)rot_cx;
    double min_ly = -(double)rot_cy;
    double max_lx = (double)sv->rect_w - (double)rot_cx;
    double max_ly = (double)sv->rect_h - (double)rot_cy;
    double lx_c[4] = { min_lx, max_lx, max_lx, min_lx };
    double ly_c[4] = { min_ly, min_ly, max_ly, max_ly };
    double min_dx = 1e12, min_dy = 1e12, max_dx = -1e12, max_dy = -1e12;
    for (int i = 0; i < 4; i++) {
        double wx = pivot_x + sc * ( lx_c[i] * cs + ly_c[i] * sn);
        double wy = pivot_y + sc * (-lx_c[i] * sn + ly_c[i] * cs);
        if (wx < min_dx) min_dx = wx;
        if (wx > max_dx) max_dx = wx;
        if (wy < min_dy) min_dy = wy;
        if (wy > max_dy) max_dy = wy;
    }

    int dy0 = (int)floor(min_dy) - 1;
    int dy1 = (int)ceil(max_dy) + 1;
    int dx0_box = (int)floor(min_dx) - 1;
    int dx1_box = (int)ceil(max_dx) + 1;
    if (dx0_box < cl_x0) dx0_box = cl_x0;
    if (dx1_box > cl_x1) dx1_box = cl_x1;
    if (dy0 < cl_y0) dy0 = cl_y0;
    if (dy1 > cl_y1) dy1 = cl_y1;
    if (dx0_box >= dx1_box || dy0 >= dy1) return;

    double inv_sc = 1.0 / sc;
    double du_dx_f =  cs * inv_sc;
    double dv_dx_f =  sn * inv_sc;
    double du_dy_f = -sn * inv_sc;
    double dv_dy_f =  cs * inv_sc;

    int32_t du_dx = (int32_t)floor(du_dx_f * 65536.0 + 0.5);
    int32_t dv_dx = (int32_t)floor(dv_dx_f * 65536.0 + 0.5);
    int32_t du_dy = (int32_t)floor(du_dy_f * 65536.0 + 0.5);
    int32_t dv_dy = (int32_t)floor(dv_dy_f * 65536.0 + 0.5);

    int32_t out_u_min = -65535;
    int32_t out_u_max = sv->rect_w * 65536 - 1;
    int32_t out_v_min = -65535;
    int32_t out_v_max = sv->rect_h * 65536 - 1;

    int can_fast_interior = (sv->rect_w >= 2 && sv->rect_h >= 2);
    int32_t fast_u_max = (sv->rect_w - 1) * 65536 - 1;
    int32_t fast_v_max = (sv->rect_h - 1) * 65536 - 1;

    int use_sse2 = zr_has_sse2() && (!dv->is_bgr32);
    int span_w = dx1_box - dx0_box;

    double rx0 = (double)dx0_box - pivot_x;
    double ry0 = (double)dy0     - pivot_y;
    int32_t u_row = (int32_t)floor(((double)rot_cx + du_dx_f * rx0 + du_dy_f * ry0) * 65536.0 + 0.5);
    int32_t v_row = (int32_t)floor(((double)rot_cy + dv_dx_f * rx0 + dv_dy_f * ry0) * 65536.0 + 0.5);

    for (int y = dy0; y < dy1; y++, u_row += du_dy, v_row += dv_dy) {

        int xs = 0, xe = span_w;
        zr_clip_fp_axis(u_row, du_dx, out_u_min, out_u_max, &xs, &xe);
        zr_clip_fp_axis(v_row, dv_dx, out_v_min, out_v_max, &xs, &xe);
        if (xs >= xe) continue;

        int fxs = xs, fxe = xe;
        if (can_fast_interior) {
            zr_clip_fp_axis(u_row, du_dx, 0, fast_u_max, &fxs, &fxe);
            zr_clip_fp_axis(v_row, dv_dx, 0, fast_v_max, &fxs, &fxe);
        } else {
            fxe = fxs;
        }

        uint8_t *dst_row = dv->base + y * dv->pitch +
                           ((dv->bpp == 32) ? (dx0_box * 4) : (dx0_box * 2));

        if (fxs < fxe) {
            if (xs < fxs) {
                zr_scanline_border_scalar(sv, dv, dst_row, xs, fxs,
                                          u_row + xs * du_dx, v_row + xs * dv_dx, du_dx, dv_dx, &cp);
            }
            int32_t fu = u_row + fxs * du_dx;
            int32_t fv = v_row + fxs * dv_dx;
            if (use_sse2) {
                if (dv->bpp == 32) {
                    zr_scanline_interior_sse2_32(sv, dst_row, dv->dst_has_alpha,
                                                 fxs, fxe, fu, fv, du_dx, dv_dx, &cp);
                } else {
                    zr_scanline_interior_sse2_16(sv, dst_row, dv->is_565,
                                                 fxs, fxe, fu, fv, du_dx, dv_dx, &cp);
                }
            } else {
                zr_scanline_interior_scalar(sv, dv, dst_row, fxs, fxe, fu, fv, du_dx, dv_dx, &cp);
            }
            if (fxe < xe) {
                zr_scanline_border_scalar(sv, dv, dst_row, fxe, xe,
                                          u_row + fxe * du_dx, v_row + fxe * dv_dx, du_dx, dv_dx, &cp);
            }
        } else {
            zr_scanline_border_scalar(sv, dv, dst_row, xs, xe,
                                      u_row + xs * du_dx, v_row + xs * dv_dx, du_dx, dv_dx, &cp);
        }
    }
}

static inline int zr_prepare_src_view(void *src_img, const int *src_rect, int *io_cx, int *io_cy,
                                      ZR_SrcView *out_sv)
{
    if ((uintptr_t)src_img < 0x10000u || !out_sv) return 0;
    int full_w = *(const int *)((const uint8_t *)src_img + 4);
    int full_h = *(const int *)((const uint8_t *)src_img + 8);
    if (full_w <= 0 || full_h <= 0 || full_w > 8192 || full_h > 8192) return 0;

    void **svt = *(void ***)src_img;
    if ((uintptr_t)svt >= 0x10000u) {
        static void **s_last_src_vt = NULL;
        static ZR_VoidThisFn s_last_src_commit = NULL;
        static int s_last_src_commit_checked = 0;
        if (svt == s_last_src_vt && s_last_src_commit_checked) {
            if (s_last_src_commit) s_last_src_commit(src_img);
        } else if (!IsBadReadPtr(svt, 0x60)) {
            ZR_VoidThisFn fn_commit = (ZR_VoidThisFn)(uintptr_t)svt[17]; /* +0x44 */
            if (fn_commit && !IsBadCodePtr((FARPROC)(uintptr_t)fn_commit)) {
                s_last_src_vt = svt;
                s_last_src_commit = fn_commit;
                s_last_src_commit_checked = 1;
                fn_commit(src_img);
            } else {
                s_last_src_vt = svt;
                s_last_src_commit = NULL;
                s_last_src_commit_checked = 1;
            }
        }
    }

    const uint32_t *pal = *(const uint32_t * const *)((const uint8_t *)src_img + 0x24);
    const uint8_t  *ind = *(const uint8_t  * const *)((const uint8_t *)src_img + 0x28);
    const uint32_t *bits = NULL;
    if (!pal || !ind) {
        pal = NULL;
        ind = NULL;
        bits = zhu_img_get_bits(src_img);
        if (!bits) return 0;
    }

    int rx = src_rect ? src_rect[0] : 0;
    int ry = src_rect ? src_rect[1] : 0;
    int rw = src_rect ? src_rect[2] : full_w;
    int rh = src_rect ? src_rect[3] : full_h;

    if (rx < 0) {
        if (io_cx) *io_cx += rx;
        rw += rx;
        rx = 0;
    }
    if (ry < 0) {
        if (io_cy) *io_cy += ry;
        rh += ry;
        ry = 0;
    }
    if (rx + rw > full_w) rw = full_w - rx;
    if (ry + rh > full_h) rh = full_h - ry;
    if (rw <= 0 || rh <= 0) return 0;

    out_sv->bits32  = bits;
    out_sv->palette = pal;
    out_sv->indices = ind;
    out_sv->full_w  = full_w;
    out_sv->full_h  = full_h;
    out_sv->rect_x  = rx;
    out_sv->rect_y  = ry;
    out_sv->rect_w  = rw;
    out_sv->rect_h  = rh;
    return 1;
}

static inline void zr_blt_rotated_scaled_to_mem(
    void *dst_mem, void *src_img,
    float dst_x, float dst_y,
    const int src_rect[4], const int clip_rect[4], const int color[4], int draw_mode,
    double angle, int rot_cx, int rot_cy, float scale)
{
    if ((uintptr_t)dst_mem < 0x10000u) return;
    int dw = *(const int *)((const uint8_t *)dst_mem + 4);
    int dh = *(const int *)((const uint8_t *)dst_mem + 8);
    if (dw <= 0 || dh <= 0) return;

    ZR_SrcView sv;
    if (!zr_prepare_src_view(src_img, src_rect, &rot_cx, &rot_cy, &sv)) return;

    uint32_t *dst_bits = zhu_img_get_bits(dst_mem);
    if (!dst_bits) return;

    ZR_DstView dv;
    dv.base          = (uint8_t *)dst_bits;
    dv.pitch         = dw * 4;
    dv.w             = dw;
    dv.h             = dh;
    dv.bpp           = 32;
    dv.is_565        = 0;
    dv.is_bgr32      = 0;
    dv.dst_has_alpha = 1;

    zr_blt_rotated_scaled_raw(&dv, &sv, dst_x, dst_y, clip_rect, color, draw_mode,
                              angle, rot_cx, rot_cy, scale);
    zhu_img_bits_changed(dst_mem);
}

static inline int zr_blt_rotated_scaled_to_dd(
    void *dst_dd, void *src_img,
    float dst_x, float dst_y,
    const int src_rect[4], const int clip_rect[4], const int color[4], int draw_mode,
    double angle, int rot_cx, int rot_cy, float scale)
{
    if ((uintptr_t)dst_dd < 0x10000u) return 0;
    if (*((const uint8_t *)dst_dd + 0x4C) != 0) return 1; /* video-memory-only / no lock */

    void *dd_iface = *(void * const *)((const uint8_t *)dst_dd + 0x44);
    if ((uintptr_t)dd_iface < 0x10000u) return 0;
    if (*((const uint8_t *)dd_iface + 0x10) != 0) return 0; /* let HW D3D handle if ever active */

    void **dd_vt = *(void ***)dst_dd;
    if ((uintptr_t)dd_vt < 0x10000u) return 0;

    static void **s_last_dd_vt = NULL;
    static ZR_VoidThisFn s_last_dd_commit = NULL;
    static int s_last_dd_checked = 0;
    if (dd_vt == s_last_dd_vt && s_last_dd_checked) {
        if (s_last_dd_commit) s_last_dd_commit(dst_dd);
    } else {
        if (IsBadReadPtr(dd_vt, 0x90)) return 0;
        ZR_VoidThisFn fn_commit = (ZR_VoidThisFn)(uintptr_t)dd_vt[17]; /* +0x44 */
        if (fn_commit && !IsBadCodePtr((FARPROC)(uintptr_t)fn_commit)) {
            s_last_dd_vt = dd_vt;
            s_last_dd_commit = fn_commit;
            s_last_dd_checked = 1;
            fn_commit(dst_dd);
        } else {
            s_last_dd_vt = dd_vt;
            s_last_dd_commit = NULL;
            s_last_dd_checked = 1;
        }
    }

    uint8_t has_alpha = *((const uint8_t *)dst_dd + 0x2E);
    uint8_t has_trans = *((const uint8_t *)dst_dd + 0x2D);
    uint8_t want_dd   = *((const uint8_t *)dst_dd + 0x4E);
    if (has_alpha != 0 || (has_trans != 0 && want_dd == 0)) {
        zr_blt_rotated_scaled_to_mem(dst_dd, src_img, dst_x, dst_y, src_rect, clip_rect,
                                     color, draw_mode, angle, rot_cx, rot_cy, scale);
        return 1;
    }

    ZR_SrcView sv;
    if (!zr_prepare_src_view(src_img, src_rect, &rot_cx, &rot_cy, &sv)) return 1;

    int32_t lock_cnt = *(const int32_t *)((const uint8_t *)dst_dd + 0x50);
    const ZR_DDSURFACEDESC2 *desc = (const ZR_DDSURFACEDESC2 *)((const uint8_t *)dst_dd + 0x54);
    int did_lock = 0;
    ZR_DDUnlockFn fn_unlock = NULL;
    if (!(lock_cnt > 0 && desc->lpSurface != NULL)) {
        ZR_DDLockFn fn_lock = (ZR_DDLockFn)(uintptr_t)dd_vt[34];
        fn_unlock = (ZR_DDUnlockFn)(uintptr_t)dd_vt[35];
        if (!fn_lock || !fn_unlock || !fn_lock(dst_dd)) return 0;
        did_lock = 1;
    }

    int bpp = (int)desc->ddpfPixelFormat.dwRGBBitCount;
    if (desc->lpSurface && (bpp == 32 || bpp == 16)) {
        ZR_DstView dv;
        dv.base          = (uint8_t *)desc->lpSurface;
        dv.pitch         = (int)desc->lPitch;
        dv.w             = *(const int *)((const uint8_t *)dst_dd + 4);
        dv.h             = *(const int *)((const uint8_t *)dst_dd + 8);
        dv.bpp           = bpp;
        dv.is_565        = (bpp == 16 && desc->ddpfPixelFormat.dwGBitMask == 0x07E0) ? 1 : 0;
        dv.is_bgr32      = (bpp == 32 && desc->ddpfPixelFormat.dwRBitMask == 0x000000FFu) ? 1 : 0;
        dv.dst_has_alpha = 0;

        zr_blt_rotated_scaled_raw(&dv, &sv, dst_x, dst_y, clip_rect, color, draw_mode,
                                  angle, rot_cx, rot_cy, scale);
    }

    if (did_lock) fn_unlock(dst_dd);
    return 1;
}

#endif /* ZUMA_ROTATOR_H */
