#include "zc_native_webp_inject.h"
#include "zc_x86_patch_exec.h"
#include "../common/zc_edition_caps.h"
#include "../common/zc_platform.h"
#include "../common/zc_vfs.h"
#include "../../src/zuma_abi.h"

#include <ctype.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <webp/decode.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__x86_64__)
#include <emmintrin.h>
#endif

#define TAG "ZC_WEBP_INJECT"

typedef struct WebpTlsScratch {
    uint8_t  *io_buf;
    size_t    io_cap;
    uint32_t *rgba_buf;
    size_t    rgba_cap;
} WebpTlsScratch;

static pthread_key_t  g_tls_key;
static pthread_once_t g_tls_once = PTHREAD_ONCE_INIT;

static void tls_destroy(void *p) {
    WebpTlsScratch *s = (WebpTlsScratch *)p;
    if (!s) return;
    free(s->io_buf);
    free(s->rgba_buf);
    free(s);
}

static void tls_init_key(void) {
    pthread_key_create(&g_tls_key, tls_destroy);
}

static WebpTlsScratch *get_tls_scratch(void) {
    pthread_once(&g_tls_once, tls_init_key);
    WebpTlsScratch *s = (WebpTlsScratch *)pthread_getspecific(g_tls_key);
    if (!s) {
        s = (WebpTlsScratch *)calloc(1, sizeof(*s));
        if (s) pthread_setspecific(g_tls_key, s);
    }
    return s;
}

typedef struct WebpSlotHooks {
    uint32_t decode_canvas_va;
} WebpSlotHooks;

static WebpSlotHooks g_player_hooks = {0};
static WebpSlotHooks g_trans_hooks  = {0};

static inline uint8_t div255_u32(uint32_t v) {
    uint32_t t = v + 128u;
    return (uint8_t)((t + (t >> 8)) >> 8);
}

/* Native ARM64 hook replacing x86 __cdecl:
 * uint8_t* WebPDecodeBGRAInto(const uint8_t* data, size_t data_size,
 *                             uint8_t* output_buffer, size_t output_buffer_size,
 *                             int output_stride)
 */
static void hook_WebPDecodeBGRAInto(ZcCpu *c) {
    uint32_t ret_eip  = zc_rd32(c->mem, c->esp + 0u);
    uint32_t data_va  = zc_rd32(c->mem, c->esp + 4u);
    uint32_t data_sz  = zc_rd32(c->mem, c->esp + 8u);
    uint32_t out_va   = zc_rd32(c->mem, c->esp + 12u);
    uint32_t out_sz   = zc_rd32(c->mem, c->esp + 16u);
    int32_t  stride   = (int32_t)zc_rd32(c->mem, c->esp + 20u);

    uint32_t ret = 0u;
    if (data_va >= 0x1000u && out_va >= 0x1000u && data_sz > 0u && out_sz > 0u &&
        (uint64_t)data_va + data_sz <= ZC_ARENA_SIZE &&
        (uint64_t)out_va + out_sz <= ZC_ARENA_SIZE) {
        const uint8_t *src = c->mem + data_va;
        uint8_t       *dst = c->mem + out_va;
        uint8_t *ok = WebPDecodeBGRAInto(src, (size_t)data_sz, dst, (size_t)out_sz, stride);
        if (ok != NULL) {
            ret = out_va;
        }
    }

    if (c->shim) {
        __atomic_add_fetch(&c->shim->webp_hijack_calls, 1ULL, __ATOMIC_RELAXED);
    }

    c->eax = ret;
    c->esp += 4u; /* __cdecl pops return address only */
    c->eip = ret_eip;
}

static inline int range_ok(const ZcCpu *c, uint32_t va, uint32_t sz) {
    if (va < 0x1000u || (uint64_t)va + sz > ZC_ARENA_SIZE) return 0;
    if (!zc_arena_is_va_committed(c->arena, va)) return 0;
    if (sz > 1u && !zc_arena_is_va_committed(c->arena, va + sz - 1u)) return 0;
    return 1;
}

static inline void composite_px_src_over(uint32_t *dp, uint32_t s) {
    uint32_t sa = s >> 24;
    if (sa == 0u) return;
    if (sa == 255u) {
        *dp = s;
        return;
    }
    uint32_t d = *dp;
    uint32_t da = d >> 24;
    if (da == 0u) {
        *dp = s;
        return;
    }
    uint32_t sb = s & 0xFFu, sg = (s >> 8) & 0xFFu, sr = (s >> 16) & 0xFFu;
    uint32_t db = d & 0xFFu, dg = (d >> 8) & 0xFFu, dr = (d >> 16) & 0xFFu;
    uint32_t inv_sa = 255u - sa;
    if (da == 255u) {
        uint32_t ob = div255_u32(sb * sa + db * inv_sa);
        uint32_t og = div255_u32(sg * sa + dg * inv_sa);
        uint32_t or_ = div255_u32(sr * sa + dr * inv_sa);
        *dp = 0xFF000000u | (or_ << 16) | (og << 8) | ob;
    } else {
        uint32_t d_scaled = div255_u32(da * inv_sa);
        uint32_t out_a = sa + d_scaled;
        if (out_a == 0u) {
            *dp = 0u;
        } else {
            uint32_t half = out_a >> 1;
            uint32_t ob = (sb * sa + db * d_scaled + half) / out_a;
            uint32_t og = (sg * sa + dg * d_scaled + half) / out_a;
            uint32_t or_ = (sr * sa + dr * d_scaled + half) / out_a;
            if (ob > 255u) ob = 255u;
            if (og > 255u) og = 255u;
            if (or_ > 255u) or_ = 255u;
            *dp = (out_a << 24) | (or_ << 16) | (og << 8) | ob;
        }
    }
}

#if defined(__aarch64__)
static inline uint8x8_t webp_neon_div255_u16(uint16x8_t v) {
    uint16x8_t t = vaddq_u16(v, vdupq_n_u16(128u));
    return vmovn_u16(vshrq_n_u16(vaddq_u16(t, vshrq_n_u16(t, 8)), 8));
}
#elif defined(__x86_64__)
static inline __m128i webp_sse2_div255_u16(__m128i v, __m128i c128) {
    __m128i t = _mm_add_epi16(v, c128);
    return _mm_srli_epi16(_mm_add_epi16(t, _mm_srli_epi16(t, 8)), 8);
}
#endif

static void composite_src_over_bgra(uint32_t *dst_canvas, uint32_t cw,
                                    const uint32_t *src_buf, uint32_t fw, uint32_t fh,
                                    uint32_t fx, uint32_t fy, uint32_t cw_lim, uint32_t ch_lim) {
    uint32_t vis_w = (fx + fw <= cw_lim) ? fw : ((fx < cw_lim) ? (cw_lim - fx) : 0u);
    uint32_t vis_h = (fy + fh <= ch_lim) ? fh : ((fy < ch_lim) ? (ch_lim - fy) : 0u);
#if defined(__aarch64__)
    const uint8x16_t v255 = vdupq_n_u8(255u);
#elif defined(__x86_64__)
    const __m128i x_zero  = _mm_setzero_si128();
    const __m128i x_ff    = _mm_set1_epi8(-1);
    const __m128i x_c128  = _mm_set1_epi16(128);
    const __m128i x_c255  = _mm_set1_epi16(255);
    const __m128i x_maska = _mm_set1_epi32((int)0xFF000000u);
#endif
    for (uint32_t y = 0u; y < vis_h; ++y) {
        uint32_t *drow = dst_canvas + (size_t)(fy + y) * (size_t)cw + fx;
        const uint32_t *srow = src_buf + (size_t)y * (size_t)fw;
        uint32_t x = 0u;
#if defined(__aarch64__)
        for (; x + 16u <= vis_w; x += 16u) {
            uint8x16x4_t spx = vld4q_u8((const uint8_t *)(srow + x));
            if (vmaxvq_u8(spx.val[3]) == 0u) continue;
            if (vminvq_u8(spx.val[3]) == 255u) {
                vst4q_u8((uint8_t *)(drow + x), spx);
                continue;
            }
            uint8x16x4_t dpx = vld4q_u8((const uint8_t *)(drow + x));
            if (vmaxvq_u8(dpx.val[3]) == 0u) {
                uint8x16_t nz = vtstq_u8(spx.val[3], v255);
                dpx.val[0] = vbslq_u8(nz, spx.val[0], dpx.val[0]);
                dpx.val[1] = vbslq_u8(nz, spx.val[1], dpx.val[1]);
                dpx.val[2] = vbslq_u8(nz, spx.val[2], dpx.val[2]);
                dpx.val[3] = vbslq_u8(nz, spx.val[3], dpx.val[3]);
                vst4q_u8((uint8_t *)(drow + x), dpx);
            } else if (vminvq_u8(dpx.val[3]) == 255u) {
                uint8x16_t sa  = spx.val[3];
                uint8x16_t inv = vsubq_u8(v255, sa);
                uint8x16_t nz  = vtstq_u8(sa, v255);
                for (int ch = 0; ch < 3; ++ch) {
                    uint16x8_t lo = vmlal_u8(vmull_u8(vget_low_u8(spx.val[ch]), vget_low_u8(sa)),
                                             vget_low_u8(dpx.val[ch]), vget_low_u8(inv));
                    uint16x8_t hi = vmlal_high_u8(vmull_high_u8(spx.val[ch], sa), dpx.val[ch], inv);
                    uint8x8_t  lo8 = webp_neon_div255_u16(lo);
                    uint8x8_t  hi8 = webp_neon_div255_u16(hi);
                    dpx.val[ch] = vbslq_u8(nz, vcombine_u8(lo8, hi8), dpx.val[ch]);
                }
                dpx.val[3] = vbslq_u8(nz, v255, dpx.val[3]);
                vst4q_u8((uint8_t *)(drow + x), dpx);
            } else {
                for (uint32_t k = 0u; k < 16u; ++k) {
                    composite_px_src_over(&drow[x + k], srow[x + k]);
                }
            }
        }
#elif defined(__x86_64__)
        for (; x + 4u <= vis_w; x += 4u) {
            __m128i s4 = _mm_loadu_si128((const __m128i *)(srow + x));
            int m0 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, x_zero)) & 0x8888;
            if (m0 == 0x8888) continue;
            int m255 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, x_ff)) & 0x8888;
            if (m255 == 0x8888) {
                _mm_storeu_si128((__m128i *)(drow + x), s4);
                continue;
            }
            __m128i d4 = _mm_loadu_si128((const __m128i *)(drow + x));
            if ((m0 | m255) == 0x8888) {
                __m128i keep = _mm_srai_epi32(s4, 31);
                _mm_storeu_si128((__m128i *)(drow + x),
                                 _mm_or_si128(_mm_and_si128(keep, s4), _mm_andnot_si128(keep, d4)));
                continue;
            }
            int md255 = _mm_movemask_epi8(_mm_cmpeq_epi8(d4, x_ff)) & 0x8888;
            if (md255 == 0x8888) {
                __m128i s_lo  = _mm_unpacklo_epi8(s4, x_zero);
                __m128i sa_lo = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_lo, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
                __m128i d_lo  = _mm_unpacklo_epi8(d4, x_zero);
                __m128i o_lo  = webp_sse2_div255_u16(_mm_add_epi16(_mm_mullo_epi16(s_lo, sa_lo),
                                                                   _mm_mullo_epi16(d_lo, _mm_sub_epi16(x_c255, sa_lo))), x_c128);
                __m128i s_hi  = _mm_unpackhi_epi8(s4, x_zero);
                __m128i sa_hi = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_hi, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
                __m128i d_hi  = _mm_unpackhi_epi8(d4, x_zero);
                __m128i o_hi  = webp_sse2_div255_u16(_mm_add_epi16(_mm_mullo_epi16(s_hi, sa_hi),
                                                                   _mm_mullo_epi16(d_hi, _mm_sub_epi16(x_c255, sa_hi))), x_c128);
                _mm_storeu_si128((__m128i *)(drow + x), _mm_or_si128(_mm_packus_epi16(o_lo, o_hi), x_maska));
            } else {
                for (uint32_t k = 0u; k < 4u; ++k) {
                    composite_px_src_over(&drow[x + k], srow[x + k]);
                }
            }
        }
#endif
        for (; x + 4u <= vis_w; x += 4u) {
            if (((srow[x] | srow[x + 1u] | srow[x + 2u] | srow[x + 3u]) & 0xFF000000u) == 0u) continue;
            for (uint32_t k = 0u; k < 4u; ++k) {
                composite_px_src_over(&drow[x + k], srow[x + k]);
            }
        }
        for (; x < vis_w; ++x) {
            composite_px_src_over(&drow[x], srow[x]);
        }
    }
}

/* Native ARM64 replacement for GCC regparm:
 * int __attribute__((regparm(2))) decode_frame_into_canvas(WebpSlot *slot [eax], uint32_t frame_idx [edx])
 * Returns 1 on success, 0 on failure. Plain `retl` (no stack arg pop).
 */
static void decode_canvas_common(ZcCpu *c, const WebpSlotHooks *hk) {
    if (__builtin_expect(!c->shim || c->eip != hk->decode_canvas_va, 0)) {
        zc_call_va_bypass_hook(c, hk->decode_canvas_va);
        return;
    }

    uint32_t slot_va   = c->eax;
    uint32_t frame_idx = c->edx;
    if (!range_ok(c, slot_va, 0x64u)) {
        zc_call_va_bypass_hook(c, hk->decode_canvas_va);
        return;
    }

    uint32_t guest_fp    = zc_rd32(c->mem, slot_va + 0x00u);
    uint32_t cw          = zc_rd32(c->mem, slot_va + 0x04u);
    uint32_t ch          = zc_rd32(c->mem, slot_va + 0x08u);
    uint32_t frame_count = zc_rd32(c->mem, slot_va + 0x0Cu);
    uint32_t frames_va   = zc_rd32(c->mem, slot_va + 0x1Cu);
    uint32_t canvas_va   = zc_rd32(c->mem, slot_va + 0x2Cu);

    if (!guest_fp || cw == 0u || ch == 0u || cw > 8192u || ch > 8192u ||
        frame_idx >= frame_count || !frames_va || !canvas_va ||
        !range_ok(c, frames_va, frame_count * 20u) ||
        !range_ok(c, canvas_va, cw * ch * 4u)) {
        zc_call_va_bypass_hook(c, hk->decode_canvas_va);
        return;
    }

    FILE *fp = zc_win32_native_get_host_file(c->shim, guest_fp);
    if (!fp) {
        zc_call_va_bypass_hook(c, hk->decode_canvas_va);
        return;
    }

    uint32_t f_va = frames_va + frame_idx * 20u;
    uint32_t file_off   = zc_rd32(c->mem, f_va + 0x00u);
    uint32_t payload_sz = zc_rd32(c->mem, f_va + 0x04u);
    uint16_t fx         = zc_rd16(c->mem, f_va + 0x08u);
    uint16_t fy         = zc_rd16(c->mem, f_va + 0x0Au);
    uint16_t fw         = zc_rd16(c->mem, f_va + 0x0Cu);
    uint16_t fh         = zc_rd16(c->mem, f_va + 0x0Eu);
    uint8_t  dispose    = zc_rd8(c->mem,  f_va + 0x12u);
    uint8_t  blend      = zc_rd8(c->mem,  f_va + 0x13u);

    if (payload_sz < 8u || payload_sz > (32u * 1024u * 1024u) || fw == 0u || fh == 0u) {
        c->eax = 0u;
        uint32_t ret = zc_rd32(c->mem, c->esp);
        c->esp += 4u;
        c->eip = ret;
        return;
    }

    WebpTlsScratch *tls = get_tls_scratch();
    size_t need_io = (size_t)payload_sz + 32u;
    if (!tls || (tls->io_cap < need_io)) {
        uint8_t *nb = tls ? (uint8_t *)realloc(tls->io_buf, need_io) : NULL;
        if (!nb) {
            zc_call_va_bypass_hook(c, hk->decode_canvas_va);
            return;
        }
        tls->io_buf = nb;
        tls->io_cap = need_io;
    }

    uint32_t *canvas = (uint32_t *)(c->mem + canvas_va);
    if (frame_idx == 0u) {
        memset(canvas, 0, (size_t)cw * (size_t)ch * 4u);
        zc_wr32(c->mem, slot_va + 0x54u, 0u);
    } else {
        uint32_t has_prev = zc_rd32(c->mem, slot_va + 0x54u);
        uint8_t  prev_disp = zc_rd8(c->mem, slot_va + 0x60u);
        if (has_prev && prev_disp == 1u) {
            uint16_t px = zc_rd16(c->mem, slot_va + 0x58u);
            uint16_t py = zc_rd16(c->mem, slot_va + 0x5Au);
            uint16_t pw = zc_rd16(c->mem, slot_va + 0x5Cu);
            uint16_t ph = zc_rd16(c->mem, slot_va + 0x5Eu);
            uint32_t x1 = ((uint32_t)px + pw <= cw) ? ((uint32_t)px + pw) : cw;
            uint32_t y1 = ((uint32_t)py + ph <= ch) ? ((uint32_t)py + ph) : ch;
            if (px < x1 && py < y1) {
                size_t clr_bytes = (size_t)(x1 - px) * 4u;
                for (uint32_t yy = py; yy < y1; ++yy) {
                    memset(canvas + (size_t)yy * (size_t)cw + px, 0, clr_bytes);
                }
            }
            zc_wr32(c->mem, slot_va + 0x54u, 0u);
        }
    }

    uint8_t *payload = tls->io_buf + 30u;
    if (fseek(fp, (long)file_off, SEEK_SET) != 0 ||
        fread(payload, 1, (size_t)payload_sz, fp) != (size_t)payload_sz) {
        c->eax = 0u;
        uint32_t ret = zc_rd32(c->mem, c->esp);
        c->esp += 4u;
        c->eip = ret;
        return;
    }

    const uint8_t *webp_data = NULL;
    size_t webp_size = 0u;
    if (payload_sz >= 12u && memcmp(payload, "RIFF", 4) == 0 && memcmp(payload + 8, "WEBP", 4) == 0) {
        webp_data = payload;
        webp_size = payload_sz;
    } else if (memcmp(payload, "VP8 ", 4) == 0 || memcmp(payload, "VP8L", 4) == 0) {
        uint8_t *hdr = tls->io_buf + 18u;
        uint32_t riff_sz = payload_sz + 4u;
        memcpy(hdr + 0, "RIFF", 4);
        zc_wr32(hdr, 4u, riff_sz);
        memcpy(hdr + 8, "WEBP", 4);
        webp_data = hdr;
        webp_size = (size_t)payload_sz + 12u;
    } else {
        uint8_t *hdr = tls->io_buf;
        uint32_t riff_sz = payload_sz + 22u;
        uint8_t flags = (memcmp(payload, "ALPH", 4) == 0) ? 0x10u : 0x00u;
        uint32_t w1 = (uint32_t)fw - 1u;
        uint32_t h1 = (uint32_t)fh - 1u;
        memcpy(hdr + 0, "RIFF", 4);
        zc_wr32(hdr, 4u, riff_sz);
        memcpy(hdr + 8, "WEBP", 4);
        memcpy(hdr + 12, "VP8X", 4);
        zc_wr32(hdr, 16u, 10u);
        hdr[20] = flags; hdr[21] = 0u; hdr[22] = 0u; hdr[23] = 0u;
        hdr[24] = (uint8_t)(w1 & 0xFFu);
        hdr[25] = (uint8_t)((w1 >> 8) & 0xFFu);
        hdr[26] = (uint8_t)((w1 >> 16) & 0xFFu);
        hdr[27] = (uint8_t)(h1 & 0xFFu);
        hdr[28] = (uint8_t)((h1 >> 8) & 0xFFu);
        hdr[29] = (uint8_t)((h1 >> 16) & 0xFFu);
        webp_data = hdr;
        webp_size = (size_t)payload_sz + 30u;
    }

    int direct_overwrite = ((frame_idx == 0u || blend == 1u) &&
                            ((uint32_t)fx + fw <= cw) &&
                            ((uint32_t)fy + fh <= ch));
    uint8_t *dec_ok = NULL;
    if (direct_overwrite) {
        uint32_t *dst_ptr = canvas + (size_t)fy * (size_t)cw + fx;
        size_t rem_bytes = ((size_t)(ch - fy) * (size_t)cw - fx) * 4u;
        dec_ok = WebPDecodeBGRAInto(webp_data, webp_size, (uint8_t *)dst_ptr,
                                    rem_bytes, (int)(cw * 4u));
    } else {
        size_t need_px = (size_t)fw * (size_t)fh;
        if (tls->rgba_cap < need_px) {
            uint32_t *nb = (uint32_t *)realloc(tls->rgba_buf, need_px * 4u);
            if (!nb) {
                zc_call_va_bypass_hook(c, hk->decode_canvas_va);
                return;
            }
            tls->rgba_buf = nb;
            tls->rgba_cap = need_px;
        }
        dec_ok = WebPDecodeBGRAInto(webp_data, webp_size, (uint8_t *)tls->rgba_buf,
                                    need_px * 4u, (int)(fw * 4u));
        if (dec_ok) {
            if (frame_idx == 0u || blend == 1u) {
                uint32_t vw = (fx + fw <= cw) ? fw : ((fx < cw) ? (cw - fx) : 0u);
                uint32_t vh = (fy + fh <= ch) ? fh : ((fy < ch) ? (ch - fy) : 0u);
                for (uint32_t y = 0u; y < vh; ++y) {
                    memcpy(canvas + (size_t)(fy + y) * (size_t)cw + fx,
                           tls->rgba_buf + (size_t)y * (size_t)fw,
                           (size_t)vw * 4u);
                }
            } else {
                composite_src_over_bgra(canvas, cw, tls->rgba_buf, fw, fh, fx, fy, cw, ch);
            }
        }
    }

    if (!dec_ok) {
        c->eax = 0u;
        uint32_t ret = zc_rd32(c->mem, c->esp);
        c->esp += 4u;
        c->eip = ret;
        return;
    }

    zc_wr32(c->mem, slot_va + 0x50u, frame_idx);
    zc_wr32(c->mem, slot_va + 0x54u, 1u);
    zc_wr16(c->mem, slot_va + 0x58u, fx);
    zc_wr16(c->mem, slot_va + 0x5Au, fy);
    zc_wr16(c->mem, slot_va + 0x5Cu, fw);
    zc_wr16(c->mem, slot_va + 0x5Eu, fh);
    zc_wr8(c->mem,  slot_va + 0x60u, dispose);

    __atomic_add_fetch(&c->shim->webp_hijack_calls, 1ULL, __ATOMIC_RELAXED);

    c->eax = 1u;
    uint32_t ret = zc_rd32(c->mem, c->esp);
    c->esp += 4u;
    c->eip = ret;
}

static void hook_ZWP_CopyOrFlattenToDst(ZcCpu *c) {
    uint32_t ret_eip       = zc_rd32(c->mem, c->esp + 0u);
    uint32_t dst_va        = zc_rd32(c->mem, c->esp + 4u);
    int32_t  dw            = (int32_t)zc_rd32(c->mem, c->esp + 8u);
    int32_t  dh            = (int32_t)zc_rd32(c->mem, c->esp + 12u);
    uint32_t src_va        = zc_rd32(c->mem, c->esp + 16u);
    int32_t  sw            = (int32_t)zc_rd32(c->mem, c->esp + 20u);
    int32_t  sh            = (int32_t)zc_rd32(c->mem, c->esp + 24u);
    int32_t  flatten       = (int32_t)zc_rd32(c->mem, c->esp + 28u);
    int32_t  src_has_alpha = (int32_t)zc_rd32(c->mem, c->esp + 32u);

    if (dst_va && src_va && dw > 0 && dh > 0 && sw > 0 && sh > 0) {
        uint64_t dst_bytes = (uint64_t)dw * (uint64_t)dh * 4ULL;
        uint64_t src_bytes = (uint64_t)sw * (uint64_t)sh * 4ULL;
        if (dst_bytes <= (1ULL << 29) && src_bytes <= (1ULL << 29) &&
            range_ok(c, dst_va, (uint32_t)dst_bytes) &&
            range_ok(c, src_va, (uint32_t)src_bytes)) {
            uint32_t *dst = (uint32_t *)(c->mem + dst_va);
            const uint32_t *src = (const uint32_t *)(c->mem + src_va);
            int copy_w = (sw < dw) ? sw : dw;
            int copy_h = (sh < dh) ? sh : dh;
            if (!flatten) {
                if (dw == sw && dh == sh) {
                    memcpy(dst, src, (size_t)dst_bytes);
                } else {
                    for (int y = 0; y < copy_h; ++y) {
                        uint32_t *drow = dst + (size_t)y * (size_t)dw;
                        const uint32_t *srow = src + (size_t)y * (size_t)sw;
                        memcpy(drow, srow, (size_t)copy_w * 4u);
                        if (copy_w < dw) memset(drow + copy_w, 0, (size_t)(dw - copy_w) * 4u);
                    }
                    for (int y = copy_h; y < dh; ++y) {
                        memset(dst + (size_t)y * (size_t)dw, 0, (size_t)dw * 4u);
                    }
                }
            } else {
#if defined(__aarch64__)
                const uint32x4_t v_amask32 = vdupq_n_u32(0xFF000000u);
                const uint8x16_t v_255 = vdupq_n_u8(255u);
#endif
                if (!src_has_alpha) {
                    for (int y = 0; y < copy_h; ++y) {
                        uint32_t *drow = dst + (size_t)y * (size_t)dw;
                        const uint32_t *srow = src + (size_t)y * (size_t)sw;
                        int x = 0;
#if defined(__aarch64__)
                        for (; x + 8 <= copy_w; x += 8) {
                            uint32x4_t v0 = vorrq_u32(vld1q_u32(srow + x), v_amask32);
                            uint32x4_t v1 = vorrq_u32(vld1q_u32(srow + x + 4), v_amask32);
                            vst1q_u32(drow + x, v0);
                            vst1q_u32(drow + x + 4, v1);
                        }
                        for (; x + 4 <= copy_w; x += 4) {
                            vst1q_u32(drow + x, vorrq_u32(vld1q_u32(srow + x), v_amask32));
                        }
#endif
                        for (; x < copy_w; ++x) drow[x] = srow[x] | 0xFF000000u;
                        for (int px = copy_w; px < dw; ++px) drow[px] = 0xFF000000u;
                    }
                } else {
                    for (int y = 0; y < copy_h; ++y) {
                        uint32_t *drow = dst + (size_t)y * (size_t)dw;
                        const uint32_t *srow = src + (size_t)y * (size_t)sw;
                        int x = 0;
#if defined(__aarch64__)
                        for (; x + 16 <= copy_w; x += 16) {
                            uint8x16x4_t spx = vld4q_u8((const uint8_t *)(srow + x));
                            if (vminvq_u8(spx.val[3]) == 255u) {
                                vst4q_u8((uint8_t *)(drow + x), spx);
                                continue;
                            }
                            if (vmaxvq_u8(spx.val[3]) == 0u) {
                                uint8x16x4_t blk;
                                blk.val[0] = blk.val[1] = blk.val[2] = vdupq_n_u8(0u);
                                blk.val[3] = v_255;
                                vst4q_u8((uint8_t *)(drow + x), blk);
                                continue;
                            }
                            uint16x8_t sa_lo = vmovl_u8(vget_low_u8(spx.val[3]));
                            uint16x8_t sa_hi = vmovl_high_u8(spx.val[3]);
                            uint8x8_t b_lo = webp_neon_div255_u16(vmulq_u16(vmovl_u8(vget_low_u8(spx.val[0])), sa_lo));
                            uint8x8_t b_hi = webp_neon_div255_u16(vmulq_u16(vmovl_high_u8(spx.val[0]), sa_hi));
                            uint8x8_t g_lo = webp_neon_div255_u16(vmulq_u16(vmovl_u8(vget_low_u8(spx.val[1])), sa_lo));
                            uint8x8_t g_hi = webp_neon_div255_u16(vmulq_u16(vmovl_high_u8(spx.val[1]), sa_hi));
                            uint8x8_t r_lo = webp_neon_div255_u16(vmulq_u16(vmovl_u8(vget_low_u8(spx.val[2])), sa_lo));
                            uint8x8_t r_hi = webp_neon_div255_u16(vmulq_u16(vmovl_high_u8(spx.val[2]), sa_hi));
                            spx.val[0] = vcombine_u8(b_lo, b_hi);
                            spx.val[1] = vcombine_u8(g_lo, g_hi);
                            spx.val[2] = vcombine_u8(r_lo, r_hi);
                            spx.val[3] = v_255;
                            vst4q_u8((uint8_t *)(drow + x), spx);
                        }
#endif
                        for (; x < copy_w; ++x) {
                            uint32_t s = srow[x];
                            uint32_t a = s >> 24;
                            if (a == 255u) {
                                drow[x] = s;
                            } else if (a == 0u) {
                                drow[x] = 0xFF000000u;
                            } else {
                                uint32_t b = div255_u32((s & 0xFFu) * a);
                                uint32_t g = div255_u32(((s >> 8) & 0xFFu) * a);
                                uint32_t r = div255_u32(((s >> 16) & 0xFFu) * a);
                                drow[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
                            }
                        }
                        for (int px = copy_w; px < dw; ++px) drow[px] = 0xFF000000u;
                    }
                }
                for (int y = copy_h; y < dh; ++y) {
                    uint32_t *drow = dst + (size_t)y * (size_t)dw;
                    for (int x = 0; x < dw; ++x) drow[x] = 0xFF000000u;
                }
            }
            if (c->shim) {
                __atomic_add_fetch(&c->shim->webp_hijack_calls, 1ULL, __ATOMIC_RELAXED);
            }
        }
    }

    c->esp += 4u; /* __cdecl pops return address only */
    c->eip = ret_eip;
}

static void hook_decode_canvas_player(ZcCpu *c) {
    decode_canvas_common(c, &g_player_hooks);
}

static void hook_decode_canvas_trans(ZcCpu *c) {
    decode_canvas_common(c, &g_trans_hooks);
}

/* =========================================================================
 * Native ARM64 AOB Pattern Scanner (Eliminates 6s DLL Load / Transition Stalls)
 * ========================================================================= */

typedef struct NativeAobPattern {
    uint8_t bytes[128];
    uint8_t mask[128]; /* 1 = match byte, 0 = wildcard */
    int     len;
    int     anchor_idx;
} NativeAobPattern;

static int parse_native_aob(const char *pat_str, NativeAobPattern *out) {
    if (!pat_str || !out) return 0;
    out->len = 0;
    out->anchor_idx = -1;
    const char *p = pat_str;
    while (*p && out->len < (int)sizeof(out->bytes)) {
        while (*p && isspace((unsigned char)*p)) ++p;
        if (!*p) break;
        if (*p == '?') {
            out->bytes[out->len] = 0u;
            out->mask[out->len] = 0u;
            ++p;
            if (*p == '?') ++p;
            out->len++;
        } else if (isxdigit((unsigned char)p[0]) && isxdigit((unsigned char)p[1])) {
            char hex[3] = { p[0], p[1], '\0' };
            out->bytes[out->len] = (uint8_t)strtoul(hex, NULL, 16);
            out->mask[out->len] = 1u;
            if (out->anchor_idx < 0 ||
                (out->bytes[out->len] != 0x00u && out->bytes[out->len] != 0xFFu &&
                 out->bytes[out->len] != 0x8Bu && out->bytes[out->len] != 0x89u)) {
                out->anchor_idx = out->len;
            }
            out->len++;
            p += 2;
        } else {
            ++p;
        }
    }
    return (out->len > 0 && out->anchor_idx >= 0) ? 1 : (out->len > 0 ? 1 : 0);
}

static int scan_buf_aob(const uint8_t *buf, size_t buf_len, uint32_t base_va,
                        const NativeAobPattern *pat, int max_hits, uint32_t *out_va) {
    if (!buf || !pat || pat->len <= 0 || buf_len < (size_t)pat->len) return 0;
    int hits = 0;
    size_t plen = (size_t)pat->len;
    size_t limit = buf_len - plen;
    if (pat->anchor_idx >= 0) {
        size_t aidx = (size_t)pat->anchor_idx;
        uint8_t aval = pat->bytes[aidx];
        const uint8_t *cur = buf + aidx;
        const uint8_t *end = buf + limit + aidx + 1u;
        while (cur < end) {
            const uint8_t *hit = (const uint8_t *)memchr(cur, aval, (size_t)(end - cur));
            if (!hit) break;
            size_t pos = (size_t)(hit - buf) - aidx;
            int ok = 1;
            for (size_t k = 0; k < plen; ++k) {
                if (pat->mask[k] && buf[pos + k] != pat->bytes[k]) {
                    ok = 0;
                    break;
                }
            }
            if (ok) {
                if (hits == 0 && out_va) *out_va = base_va + (uint32_t)pos;
                hits++;
                if (hits >= max_hits) return hits;
            }
            cur = hit + 1;
        }
    } else {
        *out_va = base_va;
        return 1;
    }
    return hits;
}

static pthread_mutex_t g_disk_zuma_mtx = PTHREAD_MUTEX_INITIALIZER;
static uint8_t        *g_disk_zuma_buf = NULL;
static size_t          g_disk_zuma_len = 0;
static int             g_disk_zuma_loaded = 0;
typedef struct DiskExecSec {
    uint32_t va;
    uint32_t raw_off;
    uint32_t raw_sz;
} DiskExecSec;
static DiskExecSec     g_disk_secs[16];
static uint32_t        g_disk_sec_count = 0;
static uint32_t        g_disk_image_base = 0u;

static void ensure_disk_zuma_loaded(const ZcWin32Native *shim) {
    pthread_mutex_lock(&g_disk_zuma_mtx);
    if (!g_disk_zuma_loaded && shim && shim->game_root[0]) {
        g_disk_zuma_loaded = 1;
        g_disk_image_base = shim->main_image.image_base;
        char path[1024];
        const char *exe_path = (shim->main_image.path[0] != '\0') ? shim->main_image.path : NULL;
        if (exe_path || zc_vfs_resolve_file(shim->game_root, "Zuma.exe", path, sizeof(path))) {
            FILE *fp = fopen(exe_path ? exe_path : path, "rb");
            if (fp) {
                if (fseek(fp, 0, SEEK_END) == 0) {
                    long sz = ftell(fp);
                    if (sz > 512 && sz <= (32L * 1024L * 1024L) && fseek(fp, 0, SEEK_SET) == 0) {
                        uint8_t *buf = (uint8_t *)malloc((size_t)sz);
                        if (buf && fread(buf, 1, (size_t)sz, fp) == (size_t)sz) {
                            g_disk_zuma_buf = buf;
                            g_disk_zuma_len = (size_t)sz;
                            size_t cont_off = 0, cont_len = (size_t)sz;
                            zuma_slice_popcap_container_pe(buf, (size_t)sz, &cont_off, &cont_len);
                            const uint8_t *pe_b = buf + cont_off;
                            if (cont_len >= 0x40 && pe_b[0] == 'M' && pe_b[1] == 'Z') {
                                uint32_t pe = zc_rd32(pe_b, 0x3Cu);
                                if ((size_t)pe + 24u + 224u <= cont_len &&
                                    memcmp(pe_b + pe, "PE\0\0", 4) == 0) {
                                    uint16_t nsec = (uint16_t)(pe_b[pe + 6] | (pe_b[pe + 7] << 8));
                                    uint16_t opt  = (uint16_t)(pe_b[pe + 20] | (pe_b[pe + 21] << 8));
                                    g_disk_image_base = zc_rd32(pe_b, pe + 24u + 28u);
                                    uint32_t sec_off = pe + 24u + (uint32_t)opt;
                                    for (uint16_t i = 0; i < nsec && g_disk_sec_count < 16; ++i) {
                                        uint32_t off = sec_off + (uint32_t)i * 40u;
                                        if ((size_t)off + 40u > cont_len) break;
                                        uint32_t chars = zc_rd32(pe_b, off + 36u);
                                        if (chars & 0x20000000u) {
                                            uint32_t va = zc_rd32(pe_b, off + 12u);
                                            uint32_t rsz = zc_rd32(pe_b, off + 16u);
                                            uint32_t rptr = zc_rd32(pe_b, off + 20u);
                                            if ((size_t)rptr < cont_len && rsz > 0u) {
                                                if ((size_t)rptr + rsz > cont_len) {
                                                    rsz = (uint32_t)(cont_len - rptr);
                                                }
                                                g_disk_secs[g_disk_sec_count].va = va;
                                                g_disk_secs[g_disk_sec_count].raw_off = (uint32_t)cont_off + rptr;
                                                g_disk_secs[g_disk_sec_count].raw_sz = rsz;
                                                g_disk_sec_count++;
                                            }
                                        }
                                    }
                                }
                            }
                        } else {
                            free(buf);
                        }
                    }
                }
                fclose(fp);
            }
        }
    }
    pthread_mutex_unlock(&g_disk_zuma_mtx);
}

void zc_native_webp_release_disk_cache(void) {
    pthread_mutex_lock(&g_disk_zuma_mtx);
    free(g_disk_zuma_buf);
    g_disk_zuma_buf = NULL;
    g_disk_zuma_len = 0u;
    g_disk_zuma_loaded = 0;
    g_disk_sec_count = 0u;
    pthread_mutex_unlock(&g_disk_zuma_mtx);
}

static uint32_t scan_zuma_aob_impl(ZcWin32Native *shim, const char *pat_str,
                                    int require_unique, int allow_disk_fallback) {
    if (!shim || !pat_str) return 0u;
    NativeAobPattern pat;
    if (!parse_native_aob(pat_str, &pat)) return 0u;

    const ZcNativePeImage *main_img = &shim->main_image;
    uint32_t hit_va = 0u;
    int total_hits = 0;
    int max_needed = require_unique ? 2 : 1;

    for (uint32_t s = 0; s < main_img->section_count; ++s) {
        const ZcNativePeSection *sec = &main_img->sections[s];
        if (!(sec->chars & 0x20000000u)) continue;
        if (sec->vsize == 0u || sec->va >= ZC_ARENA_SIZE ||
            (uint64_t)sec->va + sec->vsize > ZC_ARENA_SIZE) continue;
        uint32_t first = 0u;
        int n = scan_buf_aob(shim->arena.base + sec->va, sec->vsize, sec->va, &pat,
                             max_needed - total_hits, &first);
        if (n > 0) {
            if (total_hits == 0) hit_va = first;
            total_hits += n;
            if (total_hits >= max_needed) {
                return require_unique ? 0u : hit_va;
            }
        }
    }
    if (total_hits == 1) return hit_va;
    if (total_hits == 0 && allow_disk_fallback) {
        ensure_disk_zuma_loaded(shim);
        if (g_disk_zuma_buf) {
            uint32_t d_hit = 0u;
            int d_total = 0;
            int d_max = require_unique ? 2 : 1;
            for (uint32_t i = 0; i < g_disk_sec_count; ++i) {
                uint32_t first = 0u;
                int n = scan_buf_aob(g_disk_zuma_buf + g_disk_secs[i].raw_off,
                                     g_disk_secs[i].raw_sz,
                                     g_disk_image_base + g_disk_secs[i].va,
                                     &pat, d_max - d_total, &first);
                if (n > 0) {
                    if (d_total == 0) d_hit = first;
                    d_total += n;
                    if (d_total >= d_max) return require_unique ? 0u : d_hit;
                }
            }
            if (d_total == 1) return d_hit;
        }
    }
    return 0u;
}

/* zumareshandler.dll FindPattern(const char *pattern) — regparm(1) in EAX */
static void hook_zrh_find_pattern(ZcCpu *c) {
    uint32_t pat_va = c->eax;
    uint32_t res = 0u;
    if (c->shim && pat_va >= 0x1000u && pat_va < ZC_ARENA_SIZE &&
        zc_arena_is_va_committed(c->arena, pat_va)) {
        char pat_buf[512];
        size_t n = 0;
        while (n + 1 < sizeof(pat_buf) && pat_va + n < ZC_ARENA_SIZE) {
            uint8_t ch = c->mem[pat_va + n];
            if (ch == 0u) break;
            pat_buf[n++] = (char)ch;
        }
        pat_buf[n] = '\0';
        res = scan_zuma_aob_impl(c->shim, pat_buf, 0, 0);
    }
    c->eax = res;
    uint32_t ret = zc_rd32(c->mem, c->esp);
    c->esp += 4u;
    c->eip = ret;
}

/* zhu_find_unique_pattern(pattern, name, log_fn) — regparm(3) in EAX, EDX, ECX */
static void hook_zhu_find_unique_pattern(ZcCpu *c) {
    uint32_t pat_va = c->eax;
    uint32_t res = 0u;
    if (c->shim && pat_va >= 0x1000u && pat_va < ZC_ARENA_SIZE &&
        zc_arena_is_va_committed(c->arena, pat_va)) {
        char pat_buf[512];
        size_t n = 0;
        while (n + 1 < sizeof(pat_buf) && pat_va + n < ZC_ARENA_SIZE) {
            uint8_t ch = c->mem[pat_va + n];
            if (ch == 0u) break;
            pat_buf[n++] = (char)ch;
        }
        pat_buf[n] = '\0';
        res = scan_zuma_aob_impl(c->shim, pat_buf, 1, 1);
    }
    c->eax = res;
    uint32_t ret = zc_rd32(c->mem, c->esp);
    c->esp += 4u;
    c->eip = ret;
}

void zc_native_webp_on_dll_loaded(ZcWin32Native *shim, const ZcNativePeImage *img) {
    if (!shim || !img || !shim->arena.base) return;

    int is_loader     = (strcasecmp(img->module_name, "zumawebploader.dll") == 0);
    int is_player     = (strcasecmp(img->module_name, "zumawebpplayer.dll") == 0);
    int is_trans      = (strcasecmp(img->module_name, "zumatransition.dll") == 0);
    int is_reshandler = (strcasecmp(img->module_name, "zumareshandler.dll") == 0);
    if (!is_loader && !is_player && !is_trans && !is_reshandler) {
        return;
    }

    if (is_reshandler || is_trans) {
        int found_findpat = 0;
        int found_unique  = 0;
        if (is_reshandler) {
            uint32_t exp_fp = zc_native_pe_find_export(img, "ZRH_FindPattern");
            if (exp_fp != 0u) {
                zc_aot_register_native_hook(exp_fp, hook_zrh_find_pattern);
                ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " FindPattern @ 0x%08x (%s, export)", exp_fp, img->module_name);
                found_findpat = 1;
            }
            uint32_t exp_uq = zc_native_pe_find_export(img, "ZRH_FindUniquePattern");
            if (exp_uq != 0u) {
                zc_aot_register_native_hook(exp_uq, hook_zhu_find_unique_pattern);
                ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " zhu_find_unique_pattern @ 0x%08x (%s, export)", exp_uq, img->module_name);
                found_unique = 1;
            }
        } else if (is_trans) {
            uint32_t exp_uq = zc_native_pe_find_export(img, "ZT_FindUniquePattern");
            if (exp_uq != 0u) {
                zc_aot_register_native_hook(exp_uq, hook_zhu_find_unique_pattern);
                ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " zhu_find_unique_pattern @ 0x%08x (%s, export)", exp_uq, img->module_name);
                found_unique = 1;
            }
        }
        static const uint8_t sig_zrh_find[] = {
            0x55, 0x57, 0x56, 0x89, 0xC6, 0x53, 0x81, 0xEC, 0x3C, 0x01, 0x00, 0x00,
            0xC7, 0x04, 0x24, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x15
        };
        static const uint8_t sig_zrh_unique[] = {
            0x55, 0x57, 0x56, 0x89, 0xC6, 0x53, 0x81, 0xEC, 0xCC, 0x01, 0x00, 0x00,
            0x89, 0x44, 0x24, 0x28, 0x89, 0x54, 0x24, 0x2C
        };
        static const uint8_t sig_zt_unique[] = {
            0x55, 0x57, 0x89, 0xC7, 0x56, 0x53, 0x81, 0xEC, 0xDC, 0x04, 0x00, 0x00,
            0x89, 0x54, 0x24, 0x38
        };
        for (uint32_t s = 0; s < img->section_count && (!found_findpat || !found_unique); ++s) {
            const ZcNativePeSection *sec = &img->sections[s];
            if (!(sec->chars & 0x20000000u) || sec->vsize < 64u || sec->va >= ZC_ARENA_SIZE) continue;
            const uint8_t *code = shim->arena.base + sec->va;
            size_t sz = sec->vsize;
            for (size_t i = 0; i + 24u <= sz; ++i) {
                if (code[i] != 0x55u) continue;
                if (is_reshandler && !found_findpat &&
                    memcmp(code + i, sig_zrh_find, sizeof(sig_zrh_find)) == 0) {
                    uint32_t va = sec->va + (uint32_t)i;
                    zc_aot_register_native_hook(va, hook_zrh_find_pattern);
                    ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " FindPattern @ 0x%08x (%s)", va, img->module_name);
                    found_findpat = 1;
                } else if (is_reshandler && !found_unique &&
                           memcmp(code + i, sig_zrh_unique, sizeof(sig_zrh_unique)) == 0) {
                    uint32_t va = sec->va + (uint32_t)i;
                    zc_aot_register_native_hook(va, hook_zhu_find_unique_pattern);
                    ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " zhu_find_unique_pattern @ 0x%08x (%s)", va, img->module_name);
                    found_unique = 1;
                } else if (is_trans && !found_unique &&
                           memcmp(code + i, sig_zt_unique, sizeof(sig_zt_unique)) == 0) {
                    uint32_t va = sec->va + (uint32_t)i;
                    zc_aot_register_native_hook(va, hook_zhu_find_unique_pattern);
                    ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " zhu_find_unique_pattern @ 0x%08x (%s)", va, img->module_name);
                    found_unique = 1;
                }
            }
        }
        if (is_reshandler) return;
    }

    int found_decode_bgra = 0;
    int found_canvas_fn   = 0;

    if (is_player || is_trans) {
        uint32_t exp_canvas = zc_native_pe_find_export(img, "ZWP_DecodeFrameOntoWork");
        if (exp_canvas != 0u) {
            if (is_player) {
                g_player_hooks.decode_canvas_va = exp_canvas;
                zc_aot_register_native_hook(exp_canvas, hook_decode_canvas_player);
            } else {
                g_trans_hooks.decode_canvas_va = exp_canvas;
                zc_aot_register_native_hook(exp_canvas, hook_decode_canvas_trans);
            }
            ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " WebP canvas compositor @ 0x%08x (%s, export)",
                    exp_canvas, img->module_name);
            found_canvas_fn = 1;
        }
        uint32_t exp_copy = zc_native_pe_find_export(img, "ZWP_CopyOrFlattenToDst");
        if (exp_copy != 0u) {
            zc_aot_register_native_hook(exp_copy, hook_ZWP_CopyOrFlattenToDst);
            ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " WebP copy/flatten @ 0x%08x (%s, export)",
                    exp_copy, img->module_name);
        }
    }

    for (uint32_t s = 0; s < img->section_count; ++s) {
        const ZcNativePeSection *sec = &img->sections[s];
        if (!(sec->chars & 0x20000000u)) continue; /* IMAGE_SCN_MEM_EXECUTE */
        if (sec->vsize < 128u || sec->va >= ZC_ARENA_SIZE) continue;

        const uint8_t *code = shim->arena.base + sec->va;
        size_t sz = sec->vsize;

        /* 1. WebPDecodeBGRAInto */
        static const uint8_t sig_vp8[] = {
            0x81, 0x78, 0x1E, 0x56, 0x50, 0x38, 0x20,
            0x74, 0x09,
            0x81, 0x78, 0x1E, 0x56, 0x50, 0x38, 0x4C
        };

        for (size_t i = 0; !found_decode_bgra && i + sizeof(sig_vp8) + 128u <= sz; ++i) {
            if (memcmp(code + i, sig_vp8, sizeof(sig_vp8)) != 0) continue;
            for (size_t j = i + sizeof(sig_vp8); j + 5u <= i + 110u && j + 5u <= sz; ++j) {
                if (code[j] == 0xE8u) {
                    int32_t rel = (int32_t)zc_rd32(code, (uint32_t)(j + 1u));
                    uint32_t call_va = sec->va + (uint32_t)j;
                    uint32_t target_va = call_va + 5u + (uint32_t)rel;
                    if (target_va >= img->image_base && target_va < img->image_base + img->image_size) {
                        uint8_t b0 = zc_rd8(shim->arena.base, target_va);
                        uint8_t b1 = zc_rd8(shim->arena.base, target_va + 1u);
                        uint8_t b2 = zc_rd8(shim->arena.base, target_va + 2u);
                        if (b0 == 0x55u && b1 == 0x89u && b2 == 0xE5u) {
                            zc_aot_register_native_hook(target_va, hook_WebPDecodeBGRAInto);
                            ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " libwebpdecoder WebPDecodeBGRAInto @ 0x%08x (%s)",
                                    target_va, img->module_name);
                            found_decode_bgra = 1;
                            break;
                        }
                    }
                }
            }
        }

        /* 2. Full animated WebP decode + SrcOver canvas compositor in player & transition DLLs */
        if ((is_player || is_trans) && !found_canvas_fn) {
            static const uint8_t sig_canvas[] = {
                0x57, 0x8D, 0x7C, 0x24, 0x08, 0x83, 0xE4, 0xF0,
                0xFF, 0x77, 0xFC, 0x55, 0x89, 0xE5, 0x57, 0x56,
                0x53, 0x83, 0xEC, 0x7C, 0x89, 0x55, 0xE0
            };
            uint32_t fn_va = 0u;
            for (size_t i = 0; i + sizeof(sig_canvas) <= sz; ++i) {
                if (code[i] == 0x57u && memcmp(code + i, sig_canvas, sizeof(sig_canvas)) == 0) {
                    fn_va = sec->va + (uint32_t)i;
                    break;
                }
            }
            if (fn_va == 0u) {
                /* GCC 15 i686 (-m32 -O2 without -mstackrealign on decode_frame_onto_work):
                 * 85 c0 0f 84 ?? ?? 00 00 55 57 56 89 d6 53 89 c3 83 ec ?? 8b 40 0c 39 c2 */
                for (size_t i = 0; i + 24u <= sz; ++i) {
                    if (code[i] == 0x85u && code[i + 1] == 0xC0u &&
                        code[i + 2] == 0x0Fu && code[i + 3] == 0x84u &&
                        code[i + 6] == 0x00u && code[i + 7] == 0x00u &&
                        code[i + 8] == 0x55u && code[i + 9] == 0x57u &&
                        code[i + 10] == 0x56u && code[i + 11] == 0x89u &&
                        code[i + 12] == 0xD6u && code[i + 13] == 0x53u &&
                        code[i + 14] == 0x89u && code[i + 15] == 0xC3u &&
                        code[i + 16] == 0x83u && code[i + 17] == 0xECu &&
                        code[i + 19] == 0x8Bu && code[i + 20] == 0x40u &&
                        code[i + 21] == 0x0Cu && code[i + 22] == 0x39u &&
                        code[i + 23] == 0xC2u) {
                        fn_va = sec->va + (uint32_t)i;
                        break;
                    }
                }
            }
            if (fn_va != 0u) {
                if (is_player) {
                    g_player_hooks.decode_canvas_va = fn_va;
                    zc_aot_register_native_hook(fn_va, hook_decode_canvas_player);
                } else {
                    g_trans_hooks.decode_canvas_va = fn_va;
                    zc_aot_register_native_hook(fn_va, hook_decode_canvas_trans);
                }
                ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " WebP canvas compositor @ 0x%08x (%s)",
                        fn_va, img->module_name);
                found_canvas_fn = 1;
            }
        }
    }
    if (!found_decode_bgra) {
        ZC_LOGW(TAG, "WebPDecodeBGRAInto signature not found in %s", img->module_name);
    }
}
