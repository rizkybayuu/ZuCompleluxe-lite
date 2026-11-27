#ifndef ZC_BRAND_ICONS_H
#define ZC_BRAND_ICONS_H

#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

static inline int zc_bi_pt_in_tri(float px, float py,
                                  float ax, float ay,
                                  float bx, float by,
                                  float cx, float cy) {
    float c1 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
    float c2 = (cx - bx) * (py - by) - (cy - by) * (px - bx);
    float c3 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx);
    int has_neg = (c1 < 0.0f) || (c2 < 0.0f) || (c3 < 0.0f);
    int has_pos = (c1 > 0.0f) || (c2 > 0.0f) || (c3 > 0.0f);
    return !(has_neg && has_pos);
}

static inline float zc_bi_dist2_seg(float px, float py,
                                    float ax, float ay,
                                    float bx, float by) {
    float vx = bx - ax;
    float vy = by - ay;
    float wx = px - ax;
    float wy = py - ay;
    float len2 = vx * vx + vy * vy;
    float t = (len2 > 1e-6f) ? ((wx * vx + wy * vy) / len2) : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    float dx = px - (ax + t * vx);
    float dy = py - (ay + t * vy);
    return dx * dx + dy * dy;
}

static inline int zc_bi_github_sample(float x, float y) {
    /* Circular Invertocat outer silhouette centered at (12, 12), r = 10.6 */
    float dx = x - 12.0f;
    float dy = y - 12.0f;
    if (dx * dx + dy * dy > 10.6f * 10.6f) {
        return 0;
    }

    /* Inner transparent cutout = Octocat head + pointed ears + torso + left tail */
    float ex = (x - 12.0f) / 6.3f;
    float ey = (y - 11.4f) / 4.85f;
    if (ex * ex + ey * ey <= 1.0f) return 0;

    if (zc_bi_pt_in_tri(x, y, 6.25f, 9.2f, 6.65f, 4.7f, 9.75f, 7.1f)) return 0;
    if (zc_bi_pt_in_tri(x, y, 17.75f, 9.2f, 17.35f, 4.7f, 14.25f, 7.1f)) return 0;

    /* Neck + torso connecting bottom edge */
    if (y >= 15.2f && y <= 23.0f) {
        float t = (y - 15.2f) / 7.8f;
        float half_w = 2.15f + 0.55f * t;
        if (x >= 12.0f - half_w && x <= 12.0f + half_w) return 0;
    }
    if (zc_bi_dist2_seg(x, y, 10.2f, 15.5f, 13.8f, 15.5f) <= 1.25f * 1.25f) return 0;

    /* Signature curved Octocat tail */
    if (zc_bi_dist2_seg(x, y, 6.2f, 16.3f, 8.0f, 18.2f) <= 0.92f * 0.92f) return 0;
    if (zc_bi_dist2_seg(x, y, 8.0f, 18.2f, 10.1f, 18.85f) <= 0.96f * 0.96f) return 0;

    return 1;
}

/**
 * Rasterize the monochrome GitHub Invertocat mark using 4x4 supersampling into
 * `out_rgba` (`size * size * 4` bytes, RGBA byte order).
 */
static inline void zc_brand_render_github_rgba(uint8_t *out_rgba, int size,
                                               uint8_t r, uint8_t g, uint8_t b) {
    if (!out_rgba || size <= 0) return;
    const float inv_s = 24.0f / (float)size;
    for (int py = 0; py < size; ++py) {
        for (int px = 0; px < size; ++px) {
            int hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                float fy = ((float)py + ((float)sy + 0.5f) * 0.25f) * inv_s;
                for (int sx = 0; sx < 4; ++sx) {
                    float fx = ((float)px + ((float)sx + 0.5f) * 0.25f) * inv_s;
                    hits += zc_bi_github_sample(fx, fy);
                }
            }
            size_t idx = ((size_t)py * (size_t)size + (size_t)px) * 4u;
            out_rgba[idx + 0] = r;
            out_rgba[idx + 1] = g;
            out_rgba[idx + 2] = b;
            out_rgba[idx + 3] = (uint8_t)((hits * 255 + 8) / 16);
        }
    }
}

/**
 * Rasterize the 3-tone GitLab Tanuki vector emblem using 4x4 supersampling into
 * `out_rgba` (`size * size * 4` bytes, RGBA byte order).
 */
static inline void zc_brand_render_gitlab_rgba(uint8_t *out_rgba, int size) {
    if (!out_rgba || size <= 0) return;
    const float inv_s = 24.0f / (float)size;
    for (int py = 0; py < size; ++py) {
        for (int px = 0; px < size; ++px) {
            int acc_r = 0, acc_g = 0, acc_b = 0, hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                float fy = ((float)py + ((float)sy + 0.5f) * 0.25f) * inv_s;
                for (int sx = 0; sx < 4; ++sx) {
                    float fx = ((float)px + ((float)sx + 0.5f) * 0.25f) * inv_s;
                    int sr = 0, sg = 0, sb = 0, hit = 1;
                    /* Primary dark-red center diamond & left/right ears (#E24329) */
                    if (zc_bi_pt_in_tri(fx, fy, 8.3f, 9.6f, 15.7f, 9.6f, 12.0f, 21.8f) ||
                        zc_bi_pt_in_tri(fx, fy, 3.3f, 9.6f, 5.75f, 2.3f, 8.3f, 9.6f) ||
                        zc_bi_pt_in_tri(fx, fy, 15.7f, 9.6f, 18.25f, 2.3f, 20.7f, 9.6f)) {
                        sr = 226; sg = 67; sb = 41;
                    /* Inner orange cheeks (#FC6D26) */
                    } else if (zc_bi_pt_in_tri(fx, fy, 3.3f, 9.6f, 8.3f, 9.6f, 12.0f, 21.8f) ||
                               zc_bi_pt_in_tri(fx, fy, 15.7f, 9.6f, 20.7f, 9.6f, 12.0f, 21.8f)) {
                        sr = 252; sg = 109; sb = 38;
                    /* Outer golden amber cheeks (#FCA326) */
                    } else if (zc_bi_pt_in_tri(fx, fy, 1.45f, 14.35f, 3.3f, 9.6f, 12.0f, 21.8f) ||
                               zc_bi_pt_in_tri(fx, fy, 20.7f, 9.6f, 22.55f, 14.35f, 12.0f, 21.8f)) {
                        sr = 252; sg = 163; sb = 38;
                    } else {
                        hit = 0;
                    }
                    if (hit) {
                        acc_r += sr;
                        acc_g += sg;
                        acc_b += sb;
                        hits++;
                    }
                }
            }
            size_t idx = ((size_t)py * (size_t)size + (size_t)px) * 4u;
            if (hits > 0) {
                out_rgba[idx + 0] = (uint8_t)((acc_r + hits / 2) / hits);
                out_rgba[idx + 1] = (uint8_t)((acc_g + hits / 2) / hits);
                out_rgba[idx + 2] = (uint8_t)((acc_b + hits / 2) / hits);
                out_rgba[idx + 3] = (uint8_t)((hits * 255 + 8) / 16);
            } else {
                out_rgba[idx + 0] = 0;
                out_rgba[idx + 1] = 0;
                out_rgba[idx + 2] = 0;
                out_rgba[idx + 3] = 0;
            }
        }
    }
}

/**
 * Composite an RGBA icon buffer over a solid Windows `COLORREF` (`0x00BBGGRR`)
 * into a top-down 32-bit BGRA DIB buffer suitable for `SetDIBitsToDevice`.
 */
static inline void zc_brand_blend_over_bgra(uint32_t *dst_bgra, const uint8_t *src_rgba,
                                            int w, int h, uint32_t bg_colorref) {
    if (!dst_bgra || !src_rgba || w <= 0 || h <= 0) return;
    uint32_t bg_r = (bg_colorref >> 0)  & 0xFFu;
    uint32_t bg_g = (bg_colorref >> 8)  & 0xFFu;
    uint32_t bg_b = (bg_colorref >> 16) & 0xFFu;
    size_t n = (size_t)w * (size_t)h;
    for (size_t i = 0; i < n; ++i) {
        uint32_t sr = src_rgba[i * 4u + 0u];
        uint32_t sg = src_rgba[i * 4u + 1u];
        uint32_t sb = src_rgba[i * 4u + 2u];
        uint32_t sa = src_rgba[i * 4u + 3u];
        uint32_t inv = 255u - sa;
        uint32_t or_ = (sr * sa + bg_r * inv + 127u) / 255u;
        uint32_t og  = (sg * sa + bg_g * inv + 127u) / 255u;
        uint32_t ob  = (sb * sa + bg_b * inv + 127u) / 255u;
        dst_bgra[i] = 0xFF000000u | (or_ << 16) | (og << 8) | ob;
    }
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_BRAND_ICONS_H */
