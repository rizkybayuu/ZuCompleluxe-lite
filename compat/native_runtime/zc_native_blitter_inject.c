#include "zc_native_blitter_inject.h"
#include "zc_guest_resolver.h"
#include "zc_x86_patch_exec.h"
#include "../common/zc_edition_caps.h"
#include "../common/zc_platform.h"
#include "../../src/zuma_abi.h"

#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <jpeglib.h>
#include <png.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__x86_64__)
#include <immintrin.h>
#endif

#define TAG "ZC_BLIT_INJECT"

static ZcResolvedZumaSyms g_syms = {0};

static uint32_t g_zeo_mem_rot_va = 0;
static uint32_t g_zeo_dd_rot_va = 0;
static uint32_t g_zeo_mem_str_va = 0;
static uint32_t g_zeo_dd_str_va = 0;
static uint32_t g_zeo_gun_scaled_va = 0;
static uint32_t g_zeo_is_v3d_fn_va = 0;
static uint32_t g_zeo_v3d_var_va = 0;
static uint32_t g_zbl_blend_rect_va = 0;
static uint32_t g_zt_upload_va = 0;
static uint32_t g_zt_player_ptr_va = 0;
static uint32_t g_zt_surf_ptr_va = 0;
static uint32_t g_zrh_gaunt_thumb_va = 0;
static uint32_t g_zrh_gaunt_frame_w_va = 0;
static uint32_t g_zrh_gaunt_frame_h_va = 0;
static uint32_t g_active_fs_cb_va = 0;
static uint32_t g_bg_stars_loop_va = 0;
static uint32_t g_bg_stars_maxy_ptr_slot_va = 0;
static uint32_t g_bg_stars_expire_va = 0;
static uint32_t g_bg_stars_done_va = 0;
static int      g_blitter_hooks_installed = 0;
static int      g_is_vc80 = 0;
static char     g_blitter_native_lib_dir[1024] = {0};

#define ZC_OFF_IM_DRAWN        0x04u /* VC80 only: bool Image::mDrawn */
#define ZC_OFF_IM_W            (g_is_vc80 ? 0x24u : 0x04u)
#define ZC_OFF_IM_H            (g_is_vc80 ? 0x28u : 0x08u)
#define ZC_OFF_IM_BITS         (g_is_vc80 ? 0x38u : 0x14u)
#define ZC_OFF_IM_CHANGED_CNT  (g_is_vc80 ? 0x3Cu : 0x18u)
#define ZC_OFF_IM_CTAB         (g_is_vc80 ? 0x48u : 0x24u)
#define ZC_OFF_IM_CIND         (g_is_vc80 ? 0x4Cu : 0x28u)
#define ZC_OFF_IM_FMODE        (g_is_vc80 ? 0x50u : 0x2Cu)
#define ZC_OFF_IM_TRANS        (g_is_vc80 ? 0x51u : 0x2Du)
#define ZC_OFF_IM_ALPHA        (g_is_vc80 ? 0x52u : 0x2Eu)
#define ZC_OFF_IM_VOLATILE     (g_is_vc80 ? 0x53u : 0x2Fu)
#define ZC_OFF_IM_DIRTY        (g_is_vc80 ? 0x64u : 0x3Cu)
#define ZC_MIN_MEM_IMAGE_SIZE  (g_is_vc80 ? 0x6Cu : 0x4Cu)

#define ZC_OFF_DD_IFACE        (g_is_vc80 ? 0x6Cu : 0x44u)
#define ZC_OFF_DD_SURF         (g_is_vc80 ? 0x70u : 0x48u)
#define ZC_OFF_DD_NOLOCK       (g_is_vc80 ? 0x75u : 0x4Cu)
#define ZC_OFF_DD_WANTDD       (g_is_vc80 ? 0x77u : 0x4Eu)
#define ZC_OFF_DD_LOCKCNT      (g_is_vc80 ? 0x7Cu : 0x50u)
#define ZC_OFF_DD_BPP          (g_is_vc80 ? 0xD4u : 0xA8u)
#define ZC_OFF_DD_RMASK        (g_is_vc80 ? 0xD8u : 0xACu)
#define ZC_OFF_DD_GMASK        (g_is_vc80 ? 0xDCu : 0xB0u)
#define ZC_OFF_DD_BMASK        (g_is_vc80 ? 0xE0u : 0xB4u)
#define ZC_MIN_DD_IMAGE_SIZE   (g_is_vc80 ? 0xECu : 0xB8u)

#define ZC_OFF_GFX_CLIP        (g_is_vc80 ? 0x20u : 0x10u)
#define ZC_MIN_GFX_SIZE        (g_is_vc80 ? 0x30u : 0x20u)
#define ZC_VT_BITS_CHANGED_OFF (g_is_vc80 ? (25u * 4u) : (16u * 4u))
#define ZC_VT_GET_BITS_OFF     (g_is_vc80 ? (31u * 4u) : (22u * 4u))

static inline void mark_mem_image_dirty(uint8_t *dst_obj) {
    dst_obj[ZC_OFF_IM_DIRTY] = 1u;
    if (g_is_vc80) {
        zc_wr32(dst_obj, 0x3Cu, zc_rd32(dst_obj, 0x3Cu) + 1u);
    }
}

static inline void mark_src_image_drawn(uint8_t *src_obj) {
    if (g_is_vc80) src_obj[ZC_OFF_IM_DRAWN] = 1u;
}

static inline void read_gfx_trans_xy(const ZcCpu *c, uint32_t g_va, int32_t *out_tx, int32_t *out_ty) {
    if (g_is_vc80) {
        float fx = 0.0f, fy = 0.0f;
        memcpy(&fx, c->mem + g_va + 0x08u, 4);
        memcpy(&fy, c->mem + g_va + 0x0Cu, 4);
        *out_tx = (int32_t)fx;
        *out_ty = (int32_t)fy;
    } else {
        *out_tx = (int32_t)zc_rd32(c->mem, g_va + 0x08u);
        *out_ty = (int32_t)zc_rd32(c->mem, g_va + 0x0Cu);
    }
}

void zc_native_blitter_set_native_lib_dir(const char *native_lib_dir) {
    if (native_lib_dir && native_lib_dir[0]) {
        snprintf(g_blitter_native_lib_dir, sizeof(g_blitter_native_lib_dir), "%s", native_lib_dir);
    } else {
        g_blitter_native_lib_dir[0] = '\0';
    }
}

#ifdef ZC_HOST_CLI
static uint64_t g_blt_fast = 0, g_blt_pal8_fast = 0, g_blt_fb_patch = 0, g_blt_fb_range = 0, g_blt_fb_vt = 0, g_blt_fb_nolock = 0;
static uint64_t g_blt_fb_fmt = 0, g_blt_fb_sf = 0, g_blt_fb_lock0 = 0, g_blt_fb_nobits = 0, g_blt_last_vt = 0;
static uint64_t g_cb_fast = 0, g_fr_fast = 0, g_afr_fast = 0, g_mem_blt_fast = 0, g_mem_fr_fast = 0, g_jpeg_fast = 0, g_png_fast = 0, g_zt_upload_fast = 0, g_gaunt_thumb_fast = 0;
static uint64_t g_add_fast = 0, g_str_dd_fast = 0, g_str_mem_fast = 0;
static uint64_t g_rot_dd_fast = 0, g_rot_mem_fast = 0, g_rot_axis0 = 0, g_rot_fb = 0, g_gun_scaled_fast = 0, g_bg_stars_fast = 0, g_zbl_fast = 0, g_zbl_fb = 0;
void zc_blitter_dump_stats(void) {
    ZC_LOGI(TAG, "Blitter stats: CommitBits=%llu FillRect=%llu AddFill=%llu MemBlt=%llu MemFillRect=%llu JpegFast=%llu PngFast=%llu ZtUpload=%llu GauntThumb=%llu NormalBlt_fast=%llu (pal8=%llu) AddBlt=%llu "
            "StrDD=%llu StrMem=%llu RotDD=%llu RotMem=%llu (axis0=%llu) RotFB=%llu GunScaled=%llu BgStars=%llu ZblBlend=%llu (fb=%llu) | "
            "fb(patch=%llu range=%llu vt=%llu last_vt=0x%llx nolock=%llu fmt=%llu sf=%llu lock0=%llu nobits=%llu)",
            (unsigned long long)g_cb_fast, (unsigned long long)g_fr_fast,
            (unsigned long long)g_afr_fast, (unsigned long long)g_mem_blt_fast,
            (unsigned long long)g_mem_fr_fast,
            (unsigned long long)g_jpeg_fast, (unsigned long long)g_png_fast,
            (unsigned long long)g_zt_upload_fast, (unsigned long long)g_gaunt_thumb_fast,
            (unsigned long long)g_blt_fast, (unsigned long long)g_blt_pal8_fast,
            (unsigned long long)g_add_fast, (unsigned long long)g_str_dd_fast, (unsigned long long)g_str_mem_fast,
            (unsigned long long)g_rot_dd_fast, (unsigned long long)g_rot_mem_fast,
            (unsigned long long)g_rot_axis0, (unsigned long long)g_rot_fb,
            (unsigned long long)g_gun_scaled_fast, (unsigned long long)g_bg_stars_fast,
            (unsigned long long)g_zbl_fast, (unsigned long long)g_zbl_fb,
            (unsigned long long)g_blt_fb_patch, (unsigned long long)g_blt_fb_range,
            (unsigned long long)g_blt_fb_vt, (unsigned long long)g_blt_last_vt,
            (unsigned long long)g_blt_fb_nolock, (unsigned long long)g_blt_fb_fmt,
            (unsigned long long)g_blt_fb_sf, (unsigned long long)g_blt_fb_lock0,
            (unsigned long long)g_blt_fb_nobits);
    g_blt_fast = g_blt_pal8_fast = g_blt_fb_patch = g_blt_fb_range = g_blt_fb_vt = g_blt_fb_nolock = 0;
    g_blt_fb_fmt = g_blt_fb_sf = g_blt_fb_lock0 = g_blt_fb_nobits = g_blt_last_vt = 0;
    g_cb_fast = g_fr_fast = g_afr_fast = g_mem_blt_fast = g_mem_fr_fast = g_jpeg_fast = g_png_fast = g_zt_upload_fast = g_gaunt_thumb_fast = 0;
    g_add_fast = g_str_dd_fast = g_str_mem_fast = 0;
    g_rot_dd_fast = g_rot_mem_fast = g_rot_axis0 = g_rot_fb = g_gun_scaled_fast = g_bg_stars_fast = g_zbl_fast = g_zbl_fb = 0;
}
#define BLIT_STAT(x) __atomic_add_fetch(&(x), 1ULL, __ATOMIC_RELAXED)
#else
#define BLIT_STAT(x) ((void)0)
#endif

static inline int guest_range_ok(const ZcCpu *c, uint32_t va, uint32_t sz) {
    if (va < 0x1000u || (uint64_t)va + sz > ZC_ARENA_SIZE) return 0;
    if (!zc_arena_is_va_committed(c->arena, va)) return 0;
    if (sz > 1u && !zc_arena_is_va_committed(c->arena, va + sz - 1u)) return 0;
    return 1;
}

static const ZcNativeDdSurface *find_dd_surface(ZcWin32Native *s, uint32_t obj_va) {
    if (!s || !obj_va) return NULL;
    uint32_t last = s->last_surf_idx;
    if (last < ZC_MAX_DD_SURFACES && s->surfaces[last].in_use &&
        s->surfaces[last].obj_va == obj_va) {
        return &s->surfaces[last];
    }
    uint32_t prim = s->primary_surf_idx;
    if (prim < ZC_MAX_DD_SURFACES && s->surfaces[prim].in_use &&
        s->surfaces[prim].obj_va == obj_va) {
        s->last_surf_idx = prim;
        return &s->surfaces[prim];
    }
    for (uint32_t i = 0; i < ZC_MAX_DD_SURFACES; ++i) {
        if (s->surfaces[i].in_use && s->surfaces[i].obj_va == obj_va) {
            s->last_surf_idx = i;
            return &s->surfaces[i];
        }
    }
    return NULL;
}

static const ZcNativeDdSurface *resolve_dd_src_surface(ZcCpu *c, uint32_t src_va,
                                                       uint32_t src_vt, int32_t src_w,
                                                       int32_t src_h) {
    if (src_vt != g_syms.va_dd_img_vt || src_w <= 0 || src_h <= 0 ||
        !guest_range_ok(c, src_va, ZC_MIN_DD_IMAGE_SIZE)) {
        return NULL;
    }
    const uint8_t *src_obj = c->mem + src_va;
    uint32_t ssf_va = zc_rd32(src_obj, ZC_OFF_DD_SURF);
    const ZcNativeDdSurface *ssf = find_dd_surface(c->shim, ssf_va);
    if (ssf && ssf->pixels_va && ssf->bpp == 32u && (ssf->pitch & 3u) == 0u &&
        ssf->width >= (uint32_t)src_w && ssf->height >= (uint32_t)src_h &&
        guest_range_ok(c, ssf->pixels_va, ssf->pitch * ssf->height)) {
        return ssf;
    }
    return NULL;
}

static void scan_argb_flags(const uint32_t *px, uint32_t count, uint8_t *out_trans, uint8_t *out_alpha) {
    uint8_t has_trans = 0;
    uint8_t has_alpha = 0;
    uint32_t i = 0;

#if defined(__aarch64__)
    const uint32x4_t v_ff = vdupq_n_u32(0xFFu);
    const uint32x4_t v_zero = vdupq_n_u32(0u);
    for (; i + 16u <= count && !(has_trans && has_alpha); i += 16u) {
        uint32x4_t a0 = vshrq_n_u32(vld1q_u32(px + i + 0u), 24);
        uint32x4_t a1 = vshrq_n_u32(vld1q_u32(px + i + 4u), 24);
        uint32x4_t a2 = vshrq_n_u32(vld1q_u32(px + i + 8u), 24);
        uint32x4_t a3 = vshrq_n_u32(vld1q_u32(px + i + 12u), 24);

        uint32x4_t min01 = vminq_u32(a0, a1);
        uint32x4_t min23 = vminq_u32(a2, a3);
        uint32x4_t vmin4 = vminq_u32(min01, min23);
        if (!has_trans && vminvq_u32(vmin4) == 0u) {
            has_trans = 1;
        }
        if (!has_alpha) {
            /* Semi-transparent if any lane satisfies (0 < a < 255), i.e. (a - 1) < 254 */
            uint32x4_t t0 = vcgtq_u32(a0, v_zero);
            uint32x4_t t1 = vcgtq_u32(a1, v_zero);
            uint32x4_t t2 = vcgtq_u32(a2, v_zero);
            uint32x4_t t3 = vcgtq_u32(a3, v_zero);
            uint32x4_t u0 = vcltq_u32(a0, v_ff);
            uint32x4_t u1 = vcltq_u32(a1, v_ff);
            uint32x4_t u2 = vcltq_u32(a2, v_ff);
            uint32x4_t u3 = vcltq_u32(a3, v_ff);
            uint32x4_t m0 = vandq_u32(t0, u0);
            uint32x4_t m1 = vandq_u32(t1, u1);
            uint32x4_t m2 = vandq_u32(t2, u2);
            uint32x4_t m3 = vandq_u32(t3, u3);
            uint32x4_t mall = vorrq_u32(vorrq_u32(m0, m1), vorrq_u32(m2, m3));
            if (vmaxvq_u32(mall) != 0u) {
                has_alpha = 1;
            }
        }
    }
#elif defined(__x86_64__) || defined(__SSE2__)
    const __m128i x_zero = _mm_setzero_si128();
    const __m128i x_ff   = _mm_set1_epi32((int)0xFF000000u);
    for (; i + 16u <= count && !(has_trans && has_alpha); i += 16u) {
        __m128i v0 = _mm_loadu_si128((const __m128i *)(px + i + 0u));
        __m128i v1 = _mm_loadu_si128((const __m128i *)(px + i + 4u));
        __m128i v2 = _mm_loadu_si128((const __m128i *)(px + i + 8u));
        __m128i v3 = _mm_loadu_si128((const __m128i *)(px + i + 12u));
        int z0 = _mm_movemask_epi8(_mm_cmpeq_epi8(v0, x_zero)) & 0x8888;
        int z1 = _mm_movemask_epi8(_mm_cmpeq_epi8(v1, x_zero)) & 0x8888;
        int z2 = _mm_movemask_epi8(_mm_cmpeq_epi8(v2, x_zero)) & 0x8888;
        int z3 = _mm_movemask_epi8(_mm_cmpeq_epi8(v3, x_zero)) & 0x8888;
        if (!has_trans && (z0 | z1 | z2 | z3) != 0) has_trans = 1;
        if (!has_alpha) {
            int f0 = _mm_movemask_epi8(_mm_cmpeq_epi8(v0, x_ff)) & 0x8888;
            int f1 = _mm_movemask_epi8(_mm_cmpeq_epi8(v1, x_ff)) & 0x8888;
            int f2 = _mm_movemask_epi8(_mm_cmpeq_epi8(v2, x_ff)) & 0x8888;
            int f3 = _mm_movemask_epi8(_mm_cmpeq_epi8(v3, x_ff)) & 0x8888;
            int ok_mask = (z0 | f0) & (z1 | f1) & (z2 | f2) & (z3 | f3);
            if ((ok_mask & 0x8888) != 0x8888) has_alpha = 1;
        }
    }
#endif

    for (; i < count && !(has_trans && has_alpha); ++i) {
        uint8_t a = (uint8_t)(px[i] >> 24);
        if (a == 0u) has_trans = 1;
        else if (a != 0xFFu) has_alpha = 1;
    }

    *out_trans = has_trans;
    *out_alpha = has_alpha;
}

static void commit_bits_fast(ZcCpu *c, uint32_t img_va) {
    uint8_t *img = c->mem + img_va;
    if (img[ZC_OFF_IM_DIRTY] == 0u || img[ZC_OFF_IM_FMODE] != 0u) return;

    uint32_t bits_va = zc_rd32(img, ZC_OFF_IM_BITS);
    img[ZC_OFF_IM_ALPHA] = 0u; /* mHasAlpha */
    if (bits_va != 0u) {
        int32_t w = (int32_t)zc_rd32(img, ZC_OFF_IM_W);
        int32_t h = (int32_t)zc_rd32(img, ZC_OFF_IM_H);
        int64_t npix = (int64_t)w * (int64_t)h;
        img[ZC_OFF_IM_TRANS] = 0u; /* mHasTrans */
        if (w > 0 && h > 0 && npix > 0 && npix <= (64LL * 1024LL * 1024LL) &&
            guest_range_ok(c, bits_va, (uint32_t)npix * 4u)) {
            uint8_t ht = 0, ha = 0;
            scan_argb_flags((const uint32_t *)(c->mem + bits_va), (uint32_t)npix, &ht, &ha);
            img[ZC_OFF_IM_TRANS] = ht;
            img[ZC_OFF_IM_ALPHA] = ha;
        }
        img[ZC_OFF_IM_DIRTY] = 0u;
        return;
    }

    uint32_t ctab_va = zc_rd32(img, ZC_OFF_IM_CTAB);
    if (ctab_va != 0u && guest_range_ok(c, ctab_va, 256u * 4u)) {
        img[ZC_OFF_IM_TRANS] = 0u;
        uint8_t ht = 0, ha = 0;
        scan_argb_flags((const uint32_t *)(c->mem + ctab_va), 256u, &ht, &ha);
        img[ZC_OFF_IM_TRANS] = ht;
        img[ZC_OFF_IM_ALPHA] = ha;
        img[ZC_OFF_IM_DIRTY] = 0u;
        return;
    }

    img[ZC_OFF_IM_TRANS] = 1u;
    img[ZC_OFF_IM_DIRTY] = 0u;
}

/* MemoryImage::CommitBits (__thiscall, 0 stack args) */
static void hook_MemoryImage_CommitBits(ZcCpu *c) {
    uint32_t self_va = c->ecx;
    if (__builtin_expect(zc_arena_is_va_patched(c->arena, g_syms.va_commit_bits) ||
                         c->eip != g_syms.va_commit_bits ||
                         !guest_range_ok(c, self_va, ZC_MIN_MEM_IMAGE_SIZE), 0)) {
        zc_call_va_bypass_hook(c, g_syms.va_commit_bits);
        return;
    }
    BLIT_STAT(g_cb_fast);
    commit_bits_fast(c, self_va);
    uint32_t ret_eip = zc_rd32(c->mem, c->esp);
    c->esp += 4u;
    c->eip = ret_eip;
}

/* DDImage::NormalBlt (__thiscall: Image *src, int x, int y, const Rect& srcRect, const Color& color) */
static void hook_DDImage_NormalBlt(ZcCpu *c) {
    if (__builtin_expect(zc_arena_is_va_patched(c->arena, g_syms.va_normal_blt) ||
                         c->eip != g_syms.va_normal_blt || !c->shim, 0)) {
        BLIT_STAT(g_blt_fb_patch);
        zc_call_va_bypass_hook(c, g_syms.va_normal_blt);
        return;
    }

    uint32_t dst_va   = c->ecx;
    uint32_t src_va   = zc_rd32(c->mem, c->esp + 4u);
    int32_t  dx       = (int32_t)zc_rd32(c->mem, c->esp + 8u);
    int32_t  dy       = (int32_t)zc_rd32(c->mem, c->esp + 12u);
    uint32_t rect_va  = zc_rd32(c->mem, c->esp + 16u);
    uint32_t color_va = zc_rd32(c->mem, c->esp + 20u);

    if (!guest_range_ok(c, dst_va, ZC_MIN_DD_IMAGE_SIZE) || !guest_range_ok(c, src_va, ZC_MIN_MEM_IMAGE_SIZE) ||
        !guest_range_ok(c, rect_va, 16u) || !guest_range_ok(c, color_va, 16u)) {
        BLIT_STAT(g_blt_fb_range);
        zc_call_va_bypass_hook(c, g_syms.va_normal_blt);
        return;
    }

    /* Accelerate MemoryImage and DDImage software blits backed by 32-bit mBits. */
    uint32_t src_vt = zc_rd32(c->mem, src_va);
    if (src_vt != g_syms.va_mem_img_vt && src_vt != g_syms.va_dd_img_vt) {
        BLIT_STAT(g_blt_fb_vt);
#ifdef ZC_HOST_CLI
        g_blt_last_vt = src_vt;
#endif
        zc_call_va_bypass_hook(c, g_syms.va_normal_blt);
        return;
    }

    uint8_t *dst_obj = c->mem + dst_va;
    uint8_t *src_obj = c->mem + src_va;
    if (dst_obj[ZC_OFF_DD_NOLOCK] != 0u || src_obj[ZC_OFF_IM_VOLATILE] != 0u) { /* mNoLock || mIsVolatile */
        BLIT_STAT(g_blt_fb_nolock);
        zc_call_va_bypass_hook(c, g_syms.va_normal_blt);
        return;
    }

    uint32_t surf_obj_va = zc_rd32(dst_obj, ZC_OFF_DD_SURF);
    int32_t  lock_count  = (int32_t)zc_rd32(dst_obj, ZC_OFF_DD_LOCKCNT);
    uint32_t dst_bpp     = zc_rd32(dst_obj, ZC_OFF_DD_BPP);
    uint32_t rmask       = zc_rd32(dst_obj, ZC_OFF_DD_RMASK);
    uint32_t gmask       = zc_rd32(dst_obj, ZC_OFF_DD_GMASK);
    uint32_t bmask       = zc_rd32(dst_obj, ZC_OFF_DD_BMASK);
    if (!surf_obj_va || dst_bpp != 32u ||
        rmask != 0x00FF0000u || gmask != 0x0000FF00u || bmask != 0x000000FFu) {
        BLIT_STAT(g_blt_fb_fmt);
        zc_call_va_bypass_hook(c, g_syms.va_normal_blt);
        return;
    }

    const ZcNativeDdSurface *dst_sf = find_dd_surface(c->shim, surf_obj_va);
    if (!dst_sf || !dst_sf->pixels_va) {
        BLIT_STAT(g_blt_fb_sf);
        zc_call_va_bypass_hook(c, g_syms.va_normal_blt);
        return;
    }
    /* If destination is primary surface and currently unlocked, let original Lock+Unlock present frame. */
    if (lock_count <= 0 && dst_sf->is_primary) {
        BLIT_STAT(g_blt_fb_lock0);
        zc_call_va_bypass_hook(c, g_syms.va_normal_blt);
        return;
    }

    uint32_t src_bits_va = zc_rd32(src_obj, ZC_OFF_IM_BITS);
    uint32_t src_ctab_va = zc_rd32(src_obj, ZC_OFF_IM_CTAB);
    uint32_t src_ind_va  = zc_rd32(src_obj, ZC_OFF_IM_CIND);
    int32_t  src_w = (int32_t)zc_rd32(src_obj, ZC_OFF_IM_W);
    int32_t  src_h = (int32_t)zc_rd32(src_obj, ZC_OFF_IM_H);
    int is_pal8 = (src_bits_va == 0u && src_ctab_va != 0u && src_ind_va != 0u);
    const ZcNativeDdSurface *dd_src_sf = NULL;
    if (!is_pal8 && !src_bits_va && src_vt == g_syms.va_dd_img_vt && guest_range_ok(c, src_va, ZC_MIN_DD_IMAGE_SIZE)) {
        uint32_t ssf_va = zc_rd32(src_obj, ZC_OFF_DD_SURF);
        const ZcNativeDdSurface *ssf = find_dd_surface(c->shim, ssf_va);
        if (ssf && ssf->pixels_va && ssf->bpp == 32u &&
            ssf->width >= (uint32_t)src_w && ssf->height >= (uint32_t)src_h &&
            guest_range_ok(c, ssf->pixels_va, ssf->pitch * ssf->height)) {
            dd_src_sf = ssf;
        }
    }
    if (!is_pal8 && !dd_src_sf && (!src_bits_va || src_ctab_va != 0u)) {
        BLIT_STAT(g_blt_fb_nobits);
        zc_call_va_bypass_hook(c, g_syms.va_normal_blt);
        return;
    }

    if (src_w <= 0 || src_h <= 0 ||
        (uint64_t)src_w * (uint64_t)src_h * 4ULL > (1ULL << 29) ||
        (!is_pal8 && !dd_src_sf && !guest_range_ok(c, src_bits_va, (uint32_t)((uint64_t)src_w * (uint64_t)src_h * 4ULL))) ||
        (is_pal8 && (!guest_range_ok(c, src_ctab_va, 256u * 4u) ||
                     !guest_range_ok(c, src_ind_va, (uint32_t)((uint64_t)src_w * (uint64_t)src_h)))) ||
        !guest_range_ok(c, dst_sf->pixels_va, dst_sf->pitch * dst_sf->height)) {
        BLIT_STAT(g_blt_fb_range);
        zc_call_va_bypass_hook(c, g_syms.va_normal_blt);
        return;
    }

    uint8_t bits_dirty = src_obj[ZC_OFF_IM_DIRTY];
    if (bits_dirty != 0u) {
        if (is_pal8) {
            /* Let Zuma.exe CommitBits initialize mColorTable/mHasTrans/mHasAlpha once. */
            BLIT_STAT(g_blt_fb_nobits);
            zc_call_va_bypass_hook(c, g_syms.va_normal_blt);
            return;
        }
        if (src_bits_va) commit_bits_fast(c, src_va);
    }

    uint8_t has_trans = src_obj[ZC_OFF_IM_TRANS];
    uint8_t has_alpha = src_obj[ZC_OFF_IM_ALPHA];

    int32_t cr = (int32_t)zc_rd32(c->mem, color_va + 0u);
    int32_t cg = (int32_t)zc_rd32(c->mem, color_va + 4u);
    int32_t cb = (int32_t)zc_rd32(c->mem, color_va + 8u);
    int32_t ca = (int32_t)zc_rd32(c->mem, color_va + 12u);
    int is_white_raw = (cr == 255 && cg == 255 && cb == 255 && ca == 255);

    uint32_t active_src_va = src_bits_va;
    int32_t  active_src_stride = src_w;
    if (src_vt == g_syms.va_dd_img_vt) {
        uint32_t src_surf_va = zc_rd32(src_obj, ZC_OFF_DD_SURF);
        if (src_surf_va != 0u) {
            if (dd_src_sf) {
                active_src_va = dd_src_sf->pixels_va;
                active_src_stride = (int32_t)(dd_src_sf->pitch >> 2);
            } else if (!is_pal8 && bits_dirty != 0u) {
                /* Animated WebP / BitsChanged() updated mBits: keep DD mSurface synchronized cleanly. */
                const ZcNativeDdSurface *src_sf = find_dd_surface(c->shim, src_surf_va);
                if (src_sf && src_sf->pixels_va && src_sf->bpp == 32u &&
                    src_sf->width == (uint32_t)src_w && src_sf->height == (uint32_t)src_h &&
                    guest_range_ok(c, src_sf->pixels_va, src_sf->pitch * src_sf->height)) {
                    uint32_t s_stride = src_sf->pitch >> 2;
                    const uint32_t *sb = (const uint32_t *)(c->mem + src_bits_va);
                    uint32_t *sp = (uint32_t *)(c->mem + src_sf->pixels_va);
                    if (s_stride == (uint32_t)src_w) {
                        memcpy(sp, sb, (size_t)src_w * (size_t)src_h * 4u);
                    } else {
                        for (int32_t r = 0; r < src_h; ++r) {
                            memcpy(sp + (size_t)r * s_stride, sb + (size_t)r * (size_t)src_w, (size_t)src_w * 4u);
                        }
                    }
                }
            }
        }
    }
    mark_src_image_drawn(src_obj);
    BLIT_STAT(g_blt_fast);
    if (is_pal8) BLIT_STAT(g_blt_pal8_fast);

    int32_t sx = (int32_t)zc_rd32(c->mem, rect_va + 0u);
    int32_t sy = (int32_t)zc_rd32(c->mem, rect_va + 4u);
    int32_t sw = (int32_t)zc_rd32(c->mem, rect_va + 8u);
    int32_t sh = (int32_t)zc_rd32(c->mem, rect_va + 12u);

    /* Clip against source bounds */
    if (sx < 0) { sw += sx; dx -= sx; sx = 0; }
    if (sy < 0) { sh += sy; dy -= sy; sy = 0; }
    if (sx + sw > src_w) sw = src_w - sx;
    if (sy + sh > src_h) sh = src_h - sy;

    /* Clip against destination bounds */
    int32_t dst_w = (int32_t)dst_sf->width;
    int32_t dst_h = (int32_t)dst_sf->height;
    if (dx < 0) { sw += dx; sx -= dx; dx = 0; }
    if (dy < 0) { sh += dy; sy -= dy; dy = 0; }
    if (dx + sw > dst_w) sw = dst_w - dx;
    if (dy + sh > dst_h) sh = dst_h - dy;

    if (sw > 0 && sh > 0 && ca > 0) {
        if (cr < 0) cr = 0; else if (cr > 255) cr = 255;
        if (cg < 0) cg = 0; else if (cg > 255) cg = 255;
        if (cb < 0) cb = 0; else if (cb > 255) cb = 255;
        if (ca > 255) ca = 255;

        uint32_t dst_stride = dst_sf->pitch >> 2;
        uint32_t *drow = (uint32_t *)(c->mem + dst_sf->pixels_va) + (size_t)dy * dst_stride + (size_t)dx;
        int is_white = (cr == 255 && cg == 255 && cb == 255 && ca == 255);

        if (is_pal8) {
            const uint32_t *pal = (const uint32_t *)(c->mem + src_ctab_va);
            const uint8_t *irow = (const uint8_t *)(c->mem + src_ind_va) + (size_t)sy * (size_t)src_w + (size_t)sx;
            if (is_white && !has_alpha) {
                if (!has_trans) {
                    for (int32_t y = 0; y < sh; ++y) {
                        for (int32_t x = 0; x < sw; ++x) {
                            drow[x] = pal[irow[x]] | 0xFF000000u;
                        }
                        drow += dst_stride;
                        irow += src_w;
                    }
                } else {
                    for (int32_t y = 0; y < sh; ++y) {
                        for (int32_t x = 0; x < sw; ++x) {
                            uint32_t px = pal[irow[x]];
                            if ((px & 0xFF000000u) != 0u) drow[x] = px;
                        }
                        drow += dst_stride;
                        irow += src_w;
                    }
                }
            } else if (is_white) {
#if defined(__aarch64__)
                const uint32x4_t v_rbmask = vdupq_n_u32(0x00FF00FFu);
                const uint32x4_t v_gmask  = vdupq_n_u32(0x0000FF00u);
                const uint32x4_t v_256    = vdupq_n_u32(256u);
                const uint32x4_t v_255    = vdupq_n_u32(255u);
                const uint32x4_t v_zero   = vdupq_n_u32(0u);
#endif
                for (int32_t y = 0; y < sh; ++y) {
                    int32_t x = 0;
                    for (; x + 4 <= sw; x += 4) {
                        uint32_t s0 = pal[irow[x]],     s1 = pal[irow[x + 1]];
                        uint32_t s2 = pal[irow[x + 2]], s3 = pal[irow[x + 3]];
                        if (((s0 | s1 | s2 | s3) >> 24) == 0u) continue;
                        uint32_t sv[4] = { s0, s1, s2, s3 };
#if defined(__aarch64__)
                        if ((s0 & s1 & s2 & s3) >= 0xFF000000u) {
                            vst1q_u32(drow + x, vld1q_u32(sv));
                        } else {
                            uint32x4_t vs  = vld1q_u32(sv);
                            uint32x4_t vd  = vld1q_u32(drow + x);
                            uint32x4_t va  = vshrq_n_u32(vs, 24);
                            uint32x4_t inv = vsubq_u32(v_256, va);
                            uint32x4_t rb  = vandq_u32(vshrq_n_u32(vaddq_u32(
                                vmulq_u32(vandq_u32(vs, v_rbmask), va),
                                vmulq_u32(vandq_u32(vd, v_rbmask), inv)), 8), v_rbmask);
                            uint32x4_t g   = vandq_u32(vshrq_n_u32(vaddq_u32(
                                vmulq_u32(vandq_u32(vs, v_gmask), va),
                                vmulq_u32(vandq_u32(vd, v_gmask), inv)), 8), v_gmask);
                            uint32x4_t res = vorrq_u32(rb, g);
                            res = vbslq_u32(vceqq_u32(va, v_255), vs, res);
                            res = vbslq_u32(vceqq_u32(va, v_zero), vd, res);
                            vst1q_u32(drow + x, res);
                        }
#else
                        for (int k = 0; k < 4; ++k) {
                            uint32_t s = sv[k];
                            uint32_t a = s >> 24;
                            if (a == 0u) continue;
                            if (a == 255u) {
                                drow[x + k] = s;
                            } else {
                                uint32_t d = drow[x + k];
                                uint32_t inv = 256u - a;
                                uint32_t rb = (((s & 0x00FF00FFu) * a + (d & 0x00FF00FFu) * inv) >> 8) & 0x00FF00FFu;
                                uint32_t g  = (((s & 0x0000FF00u) * a + (d & 0x0000FF00u) * inv) >> 8) & 0x0000FF00u;
                                drow[x + k] = rb | g;
                            }
                        }
#endif
                    }
                    for (; x < sw; ++x) {
                        uint32_t s = pal[irow[x]];
                        uint32_t a = s >> 24;
                        if (a == 0u) continue;
                        if (a == 255u) {
                            drow[x] = s;
                        } else {
                            uint32_t d = drow[x];
                            uint32_t inv = 256u - a;
                            uint32_t rb = (((s & 0x00FF00FFu) * a + (d & 0x00FF00FFu) * inv) >> 8) & 0x00FF00FFu;
                            uint32_t g  = (((s & 0x0000FF00u) * a + (d & 0x0000FF00u) * inv) >> 8) & 0x0000FF00u;
                            drow[x] = rb | g;
                        }
                    }
                    drow += dst_stride;
                    irow += src_w;
                }
            } else {
                uint32_t rm = (uint32_t)((cr * ca) / 255);
                uint32_t gm = (uint32_t)((cg * ca) / 255);
                uint32_t bm = (uint32_t)((cb * ca) / 255);
                uint32_t uca = (uint32_t)ca;
#if defined(__aarch64__)
                const uint8x8_t  v_rm   = vdup_n_u8((uint8_t)rm);
                const uint8x8_t  v_gm   = vdup_n_u8((uint8_t)gm);
                const uint8x8_t  v_bm   = vdup_n_u8((uint8_t)bm);
                const uint8x8_t  v_uca8 = vdup_n_u8((uint8_t)uca);
                const uint8x8_t  v_255  = vdup_n_u8(255u);
                const uint8x8_t  v_zero = vdup_n_u8(0u);
                const uint16x8_t v_256  = vdupq_n_u16(256u);
                const uint16x8_t v_one  = vdupq_n_u16(1u);
#endif
                for (int32_t y = 0; y < sh; ++y) {
                    int32_t x = 0;
#if defined(__aarch64__)
                    for (; x + 8 <= sw; x += 8) {
                        uint32_t tmp[8] = {
                            pal[irow[x + 0]], pal[irow[x + 1]], pal[irow[x + 2]], pal[irow[x + 3]],
                            pal[irow[x + 4]], pal[irow[x + 5]], pal[irow[x + 6]], pal[irow[x + 7]]
                        };
                        uint8x8x4_t spx = vld4_u8((const uint8_t *)tmp);
                        uint64_t a_mask;
                        vst1_u8((uint8_t *)&a_mask, spx.val[3]);
                        if (a_mask == 0ULL) continue;
                        uint8x8x4_t dpx = vld4_u8((const uint8_t *)(drow + x));
                        uint8x8_t sa8   = spx.val[3];
                        uint16x8_t prod = vmull_u8(sa8, v_uca8);
                        uint16x8_t ea   = vshrq_n_u16(vaddq_u16(vaddq_u16(prod, v_one), vshrq_n_u16(prod, 8)), 8);
                        uint16x8_t inv  = vsubq_u16(v_256, ea);
                        uint8x8_t sa_ff = vceq_u8(sa8, v_255);
                        uint8x8_t sr8   = vbsl_u8(sa_ff, spx.val[2], vmovn_u16(vshrq_n_u16(vmull_u8(spx.val[2], sa8), 8)));
                        uint8x8_t sg8   = vbsl_u8(sa_ff, spx.val[1], vmovn_u16(vshrq_n_u16(vmull_u8(spx.val[1], sa8), 8)));
                        uint8x8_t sb8   = vbsl_u8(sa_ff, spx.val[0], vmovn_u16(vshrq_n_u16(vmull_u8(spx.val[0], sa8), 8)));
                        uint16x8_t nr   = vshrq_n_u16(vmlal_u8(vmulq_u16(vmovl_u8(dpx.val[2]), inv), sr8, v_rm), 8);
                        uint16x8_t ng   = vshrq_n_u16(vmlal_u8(vmulq_u16(vmovl_u8(dpx.val[1]), inv), sg8, v_gm), 8);
                        uint16x8_t nb   = vshrq_n_u16(vmlal_u8(vmulq_u16(vmovl_u8(dpx.val[0]), inv), sb8, v_bm), 8);
                        uint8x8_t nz    = vcgt_u8(sa8, v_zero);
                        dpx.val[2] = vbsl_u8(nz, vqmovn_u16(nr), dpx.val[2]);
                        dpx.val[1] = vbsl_u8(nz, vqmovn_u16(ng), dpx.val[1]);
                        dpx.val[0] = vbsl_u8(nz, vqmovn_u16(nb), dpx.val[0]);
                        dpx.val[3] = vbsl_u8(nz, v_zero, dpx.val[3]);
                        vst4_u8((uint8_t *)(drow + x), dpx);
                    }
#endif
                    for (; x < sw; ++x) {
                        uint32_t s = pal[irow[x]];
                        uint32_t sa = s >> 24;
                        if (sa == 0u) continue;
                        uint32_t sr = (s >> 16) & 0xFFu;
                        uint32_t sg = (s >> 8)  & 0xFFu;
                        uint32_t sb =  s        & 0xFFu;
                        if (sa == 255u && uca == 255u) {
                            uint32_t r = (sr * rm) >> 8;
                            uint32_t g = (sg * gm) >> 8;
                            uint32_t b = (sb * bm) >> 8;
                            drow[x] = (r << 16) | (g << 8) | b;
                        } else {
                            uint32_t prod = sa * uca;
                            uint32_t ea  = (prod + 1u + (prod >> 8)) >> 8;
                            uint32_t inv = 256u - ea;
                            if (sa != 255u) {
                                sr = (sr * sa) >> 8;
                                sg = (sg * sa) >> 8;
                                sb = (sb * sa) >> 8;
                            }
                            uint32_t d = drow[x];
                            uint32_t r = (((d >> 16) & 0xFFu) * inv + sr * rm) >> 8;
                            uint32_t g = (((d >> 8)  & 0xFFu) * inv + sg * gm) >> 8;
                            uint32_t b = (( d        & 0xFFu) * inv + sb * bm) >> 8;
                            drow[x] = (r << 16) | (g << 8) | b;
                        }
                    }
                    drow += dst_stride;
                    irow += src_w;
                }
            }
        } else {
            const uint32_t *srow = (const uint32_t *)(c->mem + active_src_va) +
                                   (size_t)sy * (size_t)active_src_stride + (size_t)sx;
            if (is_white && !has_alpha) {
                if (!has_trans) {
                    size_t row_bytes = (size_t)sw * 4u;
                    for (int32_t y = 0; y < sh; ++y) {
                        memcpy(drow, srow, row_bytes);
                        drow += dst_stride;
                        srow += active_src_stride;
                    }
                } else {
                    for (int32_t y = 0; y < sh; ++y) {
                        for (int32_t x = 0; x < sw; ++x) {
                            uint32_t px = srow[x];
                            if ((px & 0xFF000000u) != 0u) drow[x] = px;
                        }
                        drow += dst_stride;
                        srow += active_src_stride;
                    }
                }
            } else if (is_white) {
                for (int32_t y = 0; y < sh; ++y) {
                    int32_t x = 0;
#if defined(__aarch64__)
                    for (; x + 16 <= sw; x += 16) {
                        uint8x16x4_t spx = vld4q_u8((const uint8_t *)(srow + x));
                        if (vmaxvq_u8(spx.val[3]) == 0u) continue;
                        if (vminvq_u8(spx.val[3]) == 255u) {
                            vst4q_u8((uint8_t *)(drow + x), spx);
                            continue;
                        }
                        uint8x16x4_t dpx = vld4q_u8((const uint8_t *)(drow + x));
                        uint8x16_t a   = spx.val[3];
                        uint8x16_t inv = vsubq_u8(vdupq_n_u8(255u), a);
                        for (int ch = 0; ch < 3; ++ch) {
                            uint16x8_t lo = vmlal_u8(vmull_u8(vget_low_u8(spx.val[ch]), vget_low_u8(a)),
                                                     vget_low_u8(dpx.val[ch]), vget_low_u8(inv));
                            uint16x8_t hi = vmlal_high_u8(vmull_high_u8(spx.val[ch], a), dpx.val[ch], inv);
                            dpx.val[ch] = vcombine_u8(vrshrn_n_u16(lo, 8), vrshrn_n_u16(hi, 8));
                        }
                        dpx.val[3] = vdupq_n_u8(0u);
                        vst4q_u8((uint8_t *)(drow + x), dpx);
                    }
#elif defined(__x86_64__)
                    {
                        const __m128i zero = _mm_setzero_si128();
                        const __m128i ff   = _mm_set1_epi8(-1);
                        const __m128i c256 = _mm_set1_epi16(256);
                        const __m128i mask_rgb = _mm_set1_epi32(0x00FFFFFF);
                        for (; x + 4 <= sw; x += 4) {
                            __m128i s4 = _mm_loadu_si128((const __m128i *)(srow + x));
                            int m0 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, zero)) & 0x8888;
                            if (m0 == 0x8888) continue;
                            int m255 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, ff)) & 0x8888;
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
                            __m128i s_lo  = _mm_unpacklo_epi8(s4, zero);
                            __m128i sa_lo = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_lo, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
                            __m128i d_lo  = _mm_unpacklo_epi8(d4, zero);
                            __m128i o_lo  = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(s_lo, sa_lo),
                                                                         _mm_mullo_epi16(d_lo, _mm_sub_epi16(c256, sa_lo))), 8);

                            __m128i s_hi  = _mm_unpackhi_epi8(s4, zero);
                            __m128i sa_hi = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_hi, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
                            __m128i d_hi  = _mm_unpackhi_epi8(d4, zero);
                            __m128i o_hi  = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(s_hi, sa_hi),
                                                                         _mm_mullo_epi16(d_hi, _mm_sub_epi16(c256, sa_hi))), 8);

                            __m128i mix   = _mm_and_si128(_mm_packus_epi16(o_lo, o_hi), mask_rgb);
                            __m128i a_zero = _mm_srai_epi32(_mm_cmpeq_epi8(_mm_and_si128(s4, _mm_set1_epi32((int)0xFF000000u)), zero), 31);
                            __m128i a_ff   = _mm_srai_epi32(_mm_cmpeq_epi8(s4, ff), 31);
                            __m128i out4   = _mm_or_si128(_mm_and_si128(a_zero, d4),
                                                          _mm_andnot_si128(a_zero,
                                                                           _mm_or_si128(_mm_and_si128(a_ff, s4),
                                                                                        _mm_andnot_si128(a_ff, mix))));
                            _mm_storeu_si128((__m128i *)(drow + x), out4);
                        }
                    }
#endif
                    for (; x < sw; ++x) {
                        uint32_t s = srow[x];
                        uint32_t a = s >> 24;
                        if (a == 0u) continue;
                        if (a == 255u) {
                            drow[x] = s;
                        } else {
                            uint32_t d = drow[x];
                            uint32_t inv = 256u - a;
                            uint32_t rb = (((s & 0x00FF00FFu) * a + (d & 0x00FF00FFu) * inv) >> 8) & 0x00FF00FFu;
                            uint32_t g  = (((s & 0x0000FF00u) * a + (d & 0x0000FF00u) * inv) >> 8) & 0x0000FF00u;
                            drow[x] = rb | g;
                        }
                    }
                    drow += dst_stride;
                    srow += active_src_stride;
                }
            } else if (!has_alpha && !has_trans && cr == 255 && cg == 255 && cb == 255) {
                /* Opaque full-frame uniform-alpha fade (WebP transitions, Adventure fade, Earthquake) */
                uint32_t uca = (uint32_t)ca;
                uint32_t inv = 256u - uca;
#if defined(__aarch64__)
                uint8x8_t va_n = vdup_n_u8((uint8_t)uca);
                uint8x8_t vi_n = vdup_n_u8((uint8_t)(255u - uca));
                uint8x16_t vaff = vdupq_n_u8(0xFFu);
#elif defined(__x86_64__)
                const __m128i zero_uf = _mm_setzero_si128();
                const __m128i uca16   = _mm_set1_epi16((short)uca);
                const __m128i inv16   = _mm_set1_epi16((short)inv);
                const __m128i mask_a  = _mm_set1_epi32((int)0xFF000000u);
#endif
                for (int32_t y = 0; y < sh; ++y) {
                    int32_t x = 0;
#if defined(__aarch64__)
                    for (; x + 16 <= sw; x += 16) {
                        uint8x16x4_t spx = vld4q_u8((const uint8_t *)(srow + x));
                        uint8x16x4_t dpx = vld4q_u8((const uint8_t *)(drow + x));
                        for (int ch = 0; ch < 3; ++ch) {
                            uint16x8_t lo = vmlal_u8(vmull_u8(vget_low_u8(spx.val[ch]), va_n),
                                                     vget_low_u8(dpx.val[ch]), vi_n);
                            uint16x8_t hi = vmlal_u8(vmull_u8(vget_high_u8(spx.val[ch]), va_n),
                                                     vget_high_u8(dpx.val[ch]), vi_n);
                            dpx.val[ch] = vcombine_u8(vrshrn_n_u16(lo, 8), vrshrn_n_u16(hi, 8));
                        }
                        dpx.val[3] = vaff;
                        vst4q_u8((uint8_t *)(drow + x), dpx);
                    }
#elif defined(__x86_64__)
                    for (; x + 4 <= sw; x += 4) {
                        __m128i s4   = _mm_loadu_si128((const __m128i *)(srow + x));
                        __m128i d4   = _mm_loadu_si128((const __m128i *)(drow + x));
                        __m128i o_lo = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(s4, zero_uf), uca16),
                                                                    _mm_mullo_epi16(_mm_unpacklo_epi8(d4, zero_uf), inv16)), 8);
                        __m128i o_hi = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(s4, zero_uf), uca16),
                                                                    _mm_mullo_epi16(_mm_unpackhi_epi8(d4, zero_uf), inv16)), 8);
                        _mm_storeu_si128((__m128i *)(drow + x), _mm_or_si128(_mm_packus_epi16(o_lo, o_hi), mask_a));
                    }
#endif
                    for (; x < sw; ++x) {
                        uint32_t s = srow[x];
                        uint32_t d = drow[x];
                        uint32_t r = (((s >> 16) & 0xFFu) * uca + ((d >> 16) & 0xFFu) * inv) >> 8;
                        uint32_t g = (((s >> 8)  & 0xFFu) * uca + ((d >> 8)  & 0xFFu) * inv) >> 8;
                        uint32_t b = (( s        & 0xFFu) * uca + ( d        & 0xFFu) * inv) >> 8;
                        drow[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
                    }
                    drow += dst_stride;
                    srow += active_src_stride;
                }
            } else {
                uint32_t rm = (uint32_t)((cr * ca) / 255);
                uint32_t gm = (uint32_t)((cg * ca) / 255);
                uint32_t bm = (uint32_t)((cb * ca) / 255);
                uint32_t uca = (uint32_t)ca;
#if defined(__aarch64__)
                const uint8x8_t  v_rm   = vdup_n_u8((uint8_t)rm);
                const uint8x8_t  v_gm   = vdup_n_u8((uint8_t)gm);
                const uint8x8_t  v_bm   = vdup_n_u8((uint8_t)bm);
                const uint8x8_t  v_uca8 = vdup_n_u8((uint8_t)uca);
                const uint8x8_t  v_255  = vdup_n_u8(255u);
                const uint8x8_t  v_zero = vdup_n_u8(0u);
                const uint16x8_t v_256  = vdupq_n_u16(256u);
                const uint16x8_t v_one  = vdupq_n_u16(1u);
#endif
                for (int32_t y = 0; y < sh; ++y) {
                    int32_t x = 0;
#if defined(__aarch64__)
                    for (; x + 8 <= sw; x += 8) {
                        uint8x8x4_t spx = vld4_u8((const uint8_t *)(srow + x));
                        uint64_t a_mask;
                        vst1_u8((uint8_t *)&a_mask, spx.val[3]);
                        if (a_mask == 0ULL) continue;
                        uint8x8x4_t dpx = vld4_u8((const uint8_t *)(drow + x));
                        uint8x8_t sa8   = spx.val[3];
                        uint16x8_t prod = vmull_u8(sa8, v_uca8);
                        uint16x8_t ea   = vshrq_n_u16(vaddq_u16(vaddq_u16(prod, v_one), vshrq_n_u16(prod, 8)), 8);
                        uint16x8_t inv  = vsubq_u16(v_256, ea);
                        uint8x8_t sa_ff = vceq_u8(sa8, v_255);
                        uint8x8_t sr8   = vbsl_u8(sa_ff, spx.val[2], vmovn_u16(vshrq_n_u16(vmull_u8(spx.val[2], sa8), 8)));
                        uint8x8_t sg8   = vbsl_u8(sa_ff, spx.val[1], vmovn_u16(vshrq_n_u16(vmull_u8(spx.val[1], sa8), 8)));
                        uint8x8_t sb8   = vbsl_u8(sa_ff, spx.val[0], vmovn_u16(vshrq_n_u16(vmull_u8(spx.val[0], sa8), 8)));
                        uint16x8_t nr   = vshrq_n_u16(vmlal_u8(vmulq_u16(vmovl_u8(dpx.val[2]), inv), sr8, v_rm), 8);
                        uint16x8_t ng   = vshrq_n_u16(vmlal_u8(vmulq_u16(vmovl_u8(dpx.val[1]), inv), sg8, v_gm), 8);
                        uint16x8_t nb   = vshrq_n_u16(vmlal_u8(vmulq_u16(vmovl_u8(dpx.val[0]), inv), sb8, v_bm), 8);
                        uint8x8_t nz    = vcgt_u8(sa8, v_zero);
                        dpx.val[2] = vbsl_u8(nz, vqmovn_u16(nr), dpx.val[2]);
                        dpx.val[1] = vbsl_u8(nz, vqmovn_u16(ng), dpx.val[1]);
                        dpx.val[0] = vbsl_u8(nz, vqmovn_u16(nb), dpx.val[0]);
                        dpx.val[3] = vbsl_u8(nz, v_zero, dpx.val[3]);
                        vst4_u8((uint8_t *)(drow + x), dpx);
                    }
#endif
                    for (; x < sw; ++x) {
                        uint32_t s = srow[x];
                        uint32_t sa = s >> 24;
                        if (sa == 0u) continue;
                        uint32_t sr = (s >> 16) & 0xFFu;
                        uint32_t sg = (s >> 8)  & 0xFFu;
                        uint32_t sb =  s        & 0xFFu;
                        if (sa == 255u && uca == 255u) {
                            uint32_t r = (sr * rm) >> 8;
                            uint32_t g = (sg * gm) >> 8;
                            uint32_t b = (sb * bm) >> 8;
                            drow[x] = (r << 16) | (g << 8) | b;
                        } else {
                            uint32_t prod = sa * uca;
                            uint32_t ea  = (prod + 1u + (prod >> 8)) >> 8;
                            uint32_t inv = 256u - ea;
                            if (sa != 255u) {
                                sr = (sr * sa) >> 8;
                                sg = (sg * sa) >> 8;
                                sb = (sb * sa) >> 8;
                            }
                            uint32_t d = drow[x];
                            uint32_t r = (((d >> 16) & 0xFFu) * inv + sr * rm) >> 8;
                            uint32_t g = (((d >> 8)  & 0xFFu) * inv + sg * gm) >> 8;
                            uint32_t b = (( d        & 0xFFu) * inv + sb * bm) >> 8;
                            drow[x] = (r << 16) | (g << 8) | b;
                        }
                    }
                    drow += dst_stride;
                    srow += active_src_stride;
                }
            }
        }
    }

    uint32_t ret_eip = zc_rd32(c->mem, c->esp);
    c->esp += 24u; /* __thiscall: ret_eip + 5 DWORD args */
    c->eip = ret_eip;
}

/* DDImage::AdditiveBlt (__thiscall: Image *src, int x, int y, const Rect& srcRect, const Color& color) */
static void hook_DDImage_AdditiveBlt(ZcCpu *c) {
    if (__builtin_expect(zc_arena_is_va_patched(c->arena, g_syms.va_additive_blt) ||
                         c->eip != g_syms.va_additive_blt || !c->shim, 0)) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_blt);
        return;
    }

    uint32_t dst_va   = c->ecx;
    uint32_t src_va   = zc_rd32(c->mem, c->esp + 4u);
    int32_t  dx       = (int32_t)zc_rd32(c->mem, c->esp + 8u);
    int32_t  dy       = (int32_t)zc_rd32(c->mem, c->esp + 12u);
    uint32_t rect_va  = zc_rd32(c->mem, c->esp + 16u);
    uint32_t color_va = zc_rd32(c->mem, c->esp + 20u);

    if (!guest_range_ok(c, dst_va, ZC_MIN_DD_IMAGE_SIZE) || !guest_range_ok(c, src_va, ZC_MIN_MEM_IMAGE_SIZE) ||
        !guest_range_ok(c, rect_va, 16u) || !guest_range_ok(c, color_va, 16u)) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_blt);
        return;
    }

    uint32_t src_vt = zc_rd32(c->mem, src_va);
    if (src_vt != g_syms.va_mem_img_vt && src_vt != g_syms.va_dd_img_vt) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_blt);
        return;
    }

    uint8_t *dst_obj = c->mem + dst_va;
    uint8_t *src_obj = c->mem + src_va;
    if (dst_obj[ZC_OFF_DD_NOLOCK] != 0u || src_obj[ZC_OFF_IM_VOLATILE] != 0u) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_blt);
        return;
    }

    uint32_t surf_obj_va = zc_rd32(dst_obj, ZC_OFF_DD_SURF);
    int32_t  lock_count  = (int32_t)zc_rd32(dst_obj, ZC_OFF_DD_LOCKCNT);
    uint32_t dst_bpp     = zc_rd32(dst_obj, ZC_OFF_DD_BPP);
    uint32_t rmask       = zc_rd32(dst_obj, ZC_OFF_DD_RMASK);
    uint32_t gmask       = zc_rd32(dst_obj, ZC_OFF_DD_GMASK);
    uint32_t bmask       = zc_rd32(dst_obj, ZC_OFF_DD_BMASK);
    if (!surf_obj_va || dst_bpp != 32u ||
        rmask != 0x00FF0000u || gmask != 0x0000FF00u || bmask != 0x000000FFu) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_blt);
        return;
    }

    const ZcNativeDdSurface *dst_sf = find_dd_surface(c->shim, surf_obj_va);
    if (!dst_sf || !dst_sf->pixels_va ||
        (lock_count <= 0 && (dst_sf->is_primary)) ||
        !guest_range_ok(c, dst_sf->pixels_va, dst_sf->pitch * dst_sf->height)) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_blt);
        return;
    }

    uint32_t src_bits_va = zc_rd32(src_obj, ZC_OFF_IM_BITS);
    uint32_t src_ctab_va = zc_rd32(src_obj, ZC_OFF_IM_CTAB);
    uint32_t src_ind_va  = zc_rd32(src_obj, ZC_OFF_IM_CIND);
    int is_pal8 = (src_bits_va == 0u && src_ctab_va != 0u && src_ind_va != 0u);
    if (!is_pal8 && (!src_bits_va || src_ctab_va != 0u)) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_blt);
        return;
    }

    int32_t src_w = (int32_t)zc_rd32(src_obj, ZC_OFF_IM_W);
    int32_t src_h = (int32_t)zc_rd32(src_obj, ZC_OFF_IM_H);
    if (src_w <= 0 || src_h <= 0 ||
        (uint64_t)src_w * (uint64_t)src_h * 4ULL > (1ULL << 29) ||
        (!is_pal8 && !guest_range_ok(c, src_bits_va, (uint32_t)((uint64_t)src_w * (uint64_t)src_h * 4ULL))) ||
        (is_pal8 && (!guest_range_ok(c, src_ctab_va, 256u * 4u) ||
                     !guest_range_ok(c, src_ind_va, (uint32_t)((uint64_t)src_w * (uint64_t)src_h))))) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_blt);
        return;
    }

    if (src_obj[ZC_OFF_IM_DIRTY] != 0u) {
        if (is_pal8) {
            zc_call_va_bypass_hook(c, g_syms.va_additive_blt);
            return;
        }
        commit_bits_fast(c, src_va);
    }
    mark_src_image_drawn(src_obj);

    BLIT_STAT(g_add_fast);

    int32_t sx = (int32_t)zc_rd32(c->mem, rect_va + 0u);
    int32_t sy = (int32_t)zc_rd32(c->mem, rect_va + 4u);
    int32_t sw = (int32_t)zc_rd32(c->mem, rect_va + 8u);
    int32_t sh = (int32_t)zc_rd32(c->mem, rect_va + 12u);
    if (sx < 0) { sw += sx; dx -= sx; sx = 0; }
    if (sy < 0) { sh += sy; dy -= sy; sy = 0; }
    if (sx + sw > src_w) sw = src_w - sx;
    if (sy + sh > src_h) sh = src_h - sy;

    int32_t dst_w = (int32_t)dst_sf->width;
    int32_t dst_h = (int32_t)dst_sf->height;
    if (dx < 0) { sw += dx; sx -= dx; dx = 0; }
    if (dy < 0) { sh += dy; sy -= dy; dy = 0; }
    if (dx + sw > dst_w) sw = dst_w - dx;
    if (dy + sh > dst_h) sh = dst_h - dy;

    int32_t cr = (int32_t)zc_rd32(c->mem, color_va + 0u);
    int32_t cg = (int32_t)zc_rd32(c->mem, color_va + 4u);
    int32_t cb = (int32_t)zc_rd32(c->mem, color_va + 8u);
    int32_t ca = (int32_t)zc_rd32(c->mem, color_va + 12u);
    if (cr < 0) cr = 0; else if (cr > 255) cr = 255;
    if (cg < 0) cg = 0; else if (cg > 255) cg = 255;
    if (cb < 0) cb = 0; else if (cb > 255) cb = 255;
    if (ca < 0) ca = 0; else if (ca > 255) ca = 255;

    if (sw > 0 && sh > 0 && ca > 0 && (cr | cg | cb) != 0) {
        uint32_t dst_stride = dst_sf->pitch >> 2;
        uint32_t *drow = (uint32_t *)(c->mem + dst_sf->pixels_va) + (size_t)dy * dst_stride + (size_t)dx;
        int mr = ((cr + (cr >> 7)) * (ca + (ca >> 7))) >> 8;
        int mg = ((cg + (cg >> 7)) * (ca + (ca >> 7))) >> 8;
        int mb = ((cb + (cb >> 7)) * (ca + (ca >> 7))) >> 8;
        int is_white = (cr == 255 && cg == 255 && cb == 255 && ca == 255);

        const uint32_t *pal = is_pal8 ? (const uint32_t *)(c->mem + src_ctab_va) : NULL;
        const uint8_t  *irow = is_pal8 ? (const uint8_t *)(c->mem + src_ind_va) + (size_t)sy * (size_t)src_w + (size_t)sx : NULL;
        const uint32_t *srow = is_pal8 ? NULL : (const uint32_t *)(c->mem + src_bits_va) + (size_t)sy * (size_t)src_w + (size_t)sx;

#if defined(__aarch64__)
        const uint16x8_t v_mr   = vdupq_n_u16((uint16_t)mr);
        const uint16x8_t v_mg   = vdupq_n_u16((uint16_t)mg);
        const uint16x8_t v_mb   = vdupq_n_u16((uint16_t)mb);
        const uint8x8_t  v_zero = vdup_n_u8(0u);
        const uint8x16_t v_qzero = vdupq_n_u8(0u);
        const uint8x16_t v_q255  = vdupq_n_u8(255u);
#endif
        for (int32_t y = 0; y < sh; ++y) {
            int32_t x = 0;
#if defined(__aarch64__)
            if (!is_pal8) {
                for (; x + 16 <= sw; x += 16) {
                    uint8x16x4_t spx = vld4q_u8((const uint8_t *)(srow + x));
                    if (vmaxvq_u8(spx.val[3]) == 0u) continue;
                    uint8x16x4_t dpx = vld4q_u8((const uint8_t *)(drow + x));
                    uint16x8_t sa_lo = vmovl_u8(vget_low_u8(spx.val[3]));
                    uint16x8_t sa_hi = vmovl_high_u8(spx.val[3]);
                    uint16x8_t sa256_lo = vaddq_u16(sa_lo, vshrq_n_u16(sa_lo, 7));
                    uint16x8_t sa256_hi = vaddq_u16(sa_hi, vshrq_n_u16(sa_hi, 7));

                    uint16x8_t sr_lo = vshrq_n_u16(vmulq_u16(vmovl_u8(vget_low_u8(spx.val[2])), sa256_lo), 8);
                    uint16x8_t sr_hi = vshrq_n_u16(vmulq_u16(vmovl_high_u8(spx.val[2]), sa256_hi), 8);
                    uint16x8_t sg_lo = vshrq_n_u16(vmulq_u16(vmovl_u8(vget_low_u8(spx.val[1])), sa256_lo), 8);
                    uint16x8_t sg_hi = vshrq_n_u16(vmulq_u16(vmovl_high_u8(spx.val[1]), sa256_hi), 8);
                    uint16x8_t sb_lo = vshrq_n_u16(vmulq_u16(vmovl_u8(vget_low_u8(spx.val[0])), sa256_lo), 8);
                    uint16x8_t sb_hi = vshrq_n_u16(vmulq_u16(vmovl_high_u8(spx.val[0]), sa256_hi), 8);
                    if (!is_white) {
                        sr_lo = vshrq_n_u16(vmulq_u16(sr_lo, v_mr), 8);
                        sr_hi = vshrq_n_u16(vmulq_u16(sr_hi, v_mr), 8);
                        sg_lo = vshrq_n_u16(vmulq_u16(sg_lo, v_mg), 8);
                        sg_hi = vshrq_n_u16(vmulq_u16(sg_hi, v_mg), 8);
                        sb_lo = vshrq_n_u16(vmulq_u16(sb_lo, v_mb), 8);
                        sb_hi = vshrq_n_u16(vmulq_u16(sb_hi, v_mb), 8);
                    }
                    uint8x16_t nz = vtstq_u8(spx.val[3], v_q255);
                    dpx.val[2] = vbslq_u8(nz, vqaddq_u8(dpx.val[2], vcombine_u8(vmovn_u16(sr_lo), vmovn_u16(sr_hi))), dpx.val[2]);
                    dpx.val[1] = vbslq_u8(nz, vqaddq_u8(dpx.val[1], vcombine_u8(vmovn_u16(sg_lo), vmovn_u16(sg_hi))), dpx.val[1]);
                    dpx.val[0] = vbslq_u8(nz, vqaddq_u8(dpx.val[0], vcombine_u8(vmovn_u16(sb_lo), vmovn_u16(sb_hi))), dpx.val[0]);
                    dpx.val[3] = vbslq_u8(nz, v_qzero, dpx.val[3]);
                    vst4q_u8((uint8_t *)(drow + x), dpx);
                }
                for (; x + 8 <= sw; x += 8) {
                    uint8x8x4_t spx = vld4_u8((const uint8_t *)(srow + x));
                    uint64_t a_mask;
                    vst1_u8((uint8_t *)&a_mask, spx.val[3]);
                    if (a_mask == 0ULL) continue;
                    uint8x8x4_t dpx = vld4_u8((const uint8_t *)(drow + x));
                    uint16x8_t sa16 = vmovl_u8(spx.val[3]);
                    uint16x8_t sa256 = vaddq_u16(sa16, vshrq_n_u16(sa16, 7));
                    uint16x8_t sr = vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[2]), sa256), 8);
                    uint16x8_t sg = vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[1]), sa256), 8);
                    uint16x8_t sb = vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[0]), sa256), 8);
                    if (!is_white) {
                        sr = vshrq_n_u16(vmulq_u16(sr, v_mr), 8);
                        sg = vshrq_n_u16(vmulq_u16(sg, v_mg), 8);
                        sb = vshrq_n_u16(vmulq_u16(sb, v_mb), 8);
                    }
                    uint8x8_t nz = vcgt_u8(spx.val[3], v_zero);
                    dpx.val[2] = vbsl_u8(nz, vqadd_u8(dpx.val[2], vqmovn_u16(sr)), dpx.val[2]);
                    dpx.val[1] = vbsl_u8(nz, vqadd_u8(dpx.val[1], vqmovn_u16(sg)), dpx.val[1]);
                    dpx.val[0] = vbsl_u8(nz, vqadd_u8(dpx.val[0], vqmovn_u16(sb)), dpx.val[0]);
                    dpx.val[3] = vbsl_u8(nz, v_zero, dpx.val[3]);
                    vst4_u8((uint8_t *)(drow + x), dpx);
                }
            } else {
                for (; x + 8 <= sw; x += 8) {
                    uint32_t tmp[8] = {
                        pal[irow[x + 0]], pal[irow[x + 1]], pal[irow[x + 2]], pal[irow[x + 3]],
                        pal[irow[x + 4]], pal[irow[x + 5]], pal[irow[x + 6]], pal[irow[x + 7]]
                    };
                    uint8x8x4_t spx = vld4_u8((const uint8_t *)tmp);
                    uint64_t a_mask;
                    vst1_u8((uint8_t *)&a_mask, spx.val[3]);
                    if (a_mask == 0ULL) continue;
                    uint8x8x4_t dpx = vld4_u8((const uint8_t *)(drow + x));
                    uint16x8_t sa16 = vmovl_u8(spx.val[3]);
                    uint16x8_t sa256 = vaddq_u16(sa16, vshrq_n_u16(sa16, 7));
                    uint16x8_t sr = vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[2]), sa256), 8);
                    uint16x8_t sg = vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[1]), sa256), 8);
                    uint16x8_t sb = vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[0]), sa256), 8);
                    if (!is_white) {
                        sr = vshrq_n_u16(vmulq_u16(sr, v_mr), 8);
                        sg = vshrq_n_u16(vmulq_u16(sg, v_mg), 8);
                        sb = vshrq_n_u16(vmulq_u16(sb, v_mb), 8);
                    }
                    uint8x8_t nz = vcgt_u8(spx.val[3], v_zero);
                    dpx.val[2] = vbsl_u8(nz, vqadd_u8(dpx.val[2], vqmovn_u16(sr)), dpx.val[2]);
                    dpx.val[1] = vbsl_u8(nz, vqadd_u8(dpx.val[1], vqmovn_u16(sg)), dpx.val[1]);
                    dpx.val[0] = vbsl_u8(nz, vqadd_u8(dpx.val[0], vqmovn_u16(sb)), dpx.val[0]);
                    dpx.val[3] = vbsl_u8(nz, v_zero, dpx.val[3]);
                    vst4_u8((uint8_t *)(drow + x), dpx);
                }
            }
#endif
            for (; x < sw; ++x) {
                uint32_t s = is_pal8 ? pal[irow[x]] : srow[x];
                int sa = (int)(s >> 24);
                if (sa == 0) continue;
                int sr = (int)((s >> 16) & 0xFFu);
                int sg = (int)((s >> 8)  & 0xFFu);
                int sb = (int)( s        & 0xFFu);
                int sa256 = sa + (sa >> 7);
                if (is_white) {
                    if (sa < 255) {
                        sr = (sr * sa256) >> 8;
                        sg = (sg * sa256) >> 8;
                        sb = (sb * sa256) >> 8;
                    }
                } else {
                    sr = (sr * sa256 * mr) >> 16;
                    sg = (sg * sa256 * mg) >> 16;
                    sb = (sb * sa256 * mb) >> 16;
                }
                uint32_t d = drow[x];
                int or_ = (int)((d >> 16) & 0xFFu) + sr; if (or_ > 255) or_ = 255;
                int og_ = (int)((d >> 8)  & 0xFFu) + sg; if (og_ > 255) og_ = 255;
                int ob_ = (int)( d        & 0xFFu) + sb; if (ob_ > 255) ob_ = 255;
                drow[x] = ((uint32_t)or_ << 16) | ((uint32_t)og_ << 8) | (uint32_t)ob_;
            }
            drow += dst_stride;
            if (is_pal8) irow += src_w; else srow += src_w;
        }
    }

    uint32_t ret_eip = zc_rd32(c->mem, c->esp);
    c->esp += 24u; /* __thiscall: ret_eip + 5 DWORD args */
    c->eip = ret_eip;
}

/* DDImage::NormalFillRect (__thiscall: const Rect& rect, const Color& color) */
static void hook_DDImage_NormalFillRect(ZcCpu *c) {
    if (__builtin_expect(zc_arena_is_va_patched(c->arena, g_syms.va_normal_fillrect) ||
                         c->eip != g_syms.va_normal_fillrect || !c->shim, 0)) {
        zc_call_va_bypass_hook(c, g_syms.va_normal_fillrect);
        return;
    }
    BLIT_STAT(g_fr_fast);

    uint32_t dst_va   = c->ecx;
    uint32_t rect_va  = zc_rd32(c->mem, c->esp + 4u);
    uint32_t color_va = zc_rd32(c->mem, c->esp + 8u);
    if (!guest_range_ok(c, dst_va, ZC_MIN_DD_IMAGE_SIZE) ||
        !guest_range_ok(c, rect_va, 16u) ||
        !guest_range_ok(c, color_va, 16u)) {
        zc_call_va_bypass_hook(c, g_syms.va_normal_fillrect);
        return;
    }

    uint8_t *dst_obj = c->mem + dst_va;
    if (dst_obj[ZC_OFF_DD_NOLOCK] != 0u) {
        zc_call_va_bypass_hook(c, g_syms.va_normal_fillrect);
        return;
    }

    uint32_t surf_obj_va = zc_rd32(dst_obj, ZC_OFF_DD_SURF);
    int32_t  lock_count  = (int32_t)zc_rd32(dst_obj, ZC_OFF_DD_LOCKCNT);
    uint32_t dst_bpp     = zc_rd32(dst_obj, ZC_OFF_DD_BPP);
    uint32_t rmask       = zc_rd32(dst_obj, ZC_OFF_DD_RMASK);
    uint32_t gmask       = zc_rd32(dst_obj, ZC_OFF_DD_GMASK);
    uint32_t bmask       = zc_rd32(dst_obj, ZC_OFF_DD_BMASK);
    if (!surf_obj_va || dst_bpp != 32u ||
        rmask != 0x00FF0000u || gmask != 0x0000FF00u || bmask != 0x000000FFu) {
        zc_call_va_bypass_hook(c, g_syms.va_normal_fillrect);
        return;
    }

    const ZcNativeDdSurface *dst_sf = find_dd_surface(c->shim, surf_obj_va);
    if (!dst_sf || !dst_sf->pixels_va ||
        (lock_count <= 0 && (dst_sf->is_primary)) ||
        !guest_range_ok(c, dst_sf->pixels_va, dst_sf->pitch * dst_sf->height)) {
        zc_call_va_bypass_hook(c, g_syms.va_normal_fillrect);
        return;
    }

    int32_t rx = (int32_t)zc_rd32(c->mem, rect_va + 0u);
    int32_t ry = (int32_t)zc_rd32(c->mem, rect_va + 4u);
    int32_t rw = (int32_t)zc_rd32(c->mem, rect_va + 8u);
    int32_t rh = (int32_t)zc_rd32(c->mem, rect_va + 12u);

    int32_t dw = (int32_t)dst_sf->width;
    int32_t dh = (int32_t)dst_sf->height;
    if (rx < 0) { rw += rx; rx = 0; }
    if (ry < 0) { rh += ry; ry = 0; }
    if (rx + rw > dw) rw = dw - rx;
    if (ry + rh > dh) rh = dh - ry;

    int32_t cr = (int32_t)zc_rd32(c->mem, color_va + 0u);
    int32_t cg = (int32_t)zc_rd32(c->mem, color_va + 4u);
    int32_t cb = (int32_t)zc_rd32(c->mem, color_va + 8u);
    int32_t ca = (int32_t)zc_rd32(c->mem, color_va + 12u);

    if (rw > 0 && rh > 0 && ca > 0) {
        if (cr < 0) cr = 0; else if (cr > 255) cr = 255;
        if (cg < 0) cg = 0; else if (cg > 255) cg = 255;
        if (cb < 0) cb = 0; else if (cb > 255) cb = 255;
        if (ca > 255) ca = 255;

        uint32_t dst_stride = dst_sf->pitch >> 2;
        uint32_t *drow = (uint32_t *)(c->mem + dst_sf->pixels_va) + (size_t)ry * dst_stride + (size_t)rx;
        if (ca == 255) {
            uint32_t col = ((uint32_t)cr << 16) | ((uint32_t)cg << 8) | (uint32_t)cb;
#if defined(__aarch64__)
            uint32x4_t vcol = vdupq_n_u32(col);
#endif
            for (int32_t y = 0; y < rh; ++y) {
                int32_t x = 0;
#if defined(__aarch64__)
                for (; x + 16 <= rw; x += 16) {
                    vst1q_u32(drow + x + 0,  vcol);
                    vst1q_u32(drow + x + 4,  vcol);
                    vst1q_u32(drow + x + 8,  vcol);
                    vst1q_u32(drow + x + 12, vcol);
                }
                for (; x + 4 <= rw; x += 4) {
                    vst1q_u32(drow + x, vcol);
                }
#endif
                for (; x < rw; ++x) drow[x] = col;
                drow += dst_stride;
            }
        } else {
            uint32_t inv  = 256u - (uint32_t)ca;
            uint32_t radd = (uint32_t)((cr * ca + 128) >> 8);
            uint32_t gadd = (uint32_t)((cg * ca + 128) >> 8);
            uint32_t badd = (uint32_t)((cb * ca + 128) >> 8);
#if defined(__aarch64__)
            const uint16x8_t v_inv  = vdupq_n_u16((uint16_t)inv);
            const uint16x8_t v_h    = vdupq_n_u16(128u);
            const uint8x8_t  v_radd = vdup_n_u8((uint8_t)radd);
            const uint8x8_t  v_gadd = vdup_n_u8((uint8_t)gadd);
            const uint8x8_t  v_badd = vdup_n_u8((uint8_t)badd);
            const uint8x8_t  v_zero = vdup_n_u8(0u);
#endif
            for (int32_t y = 0; y < rh; ++y) {
                int32_t x = 0;
#if defined(__aarch64__)
                for (; x + 8 <= rw; x += 8) {
                    uint8x8x4_t dpx = vld4_u8((const uint8_t *)(drow + x));
                    uint8x8_t dr = vmovn_u16(vshrq_n_u16(vaddq_u16(vmulq_u16(vmovl_u8(dpx.val[2]), v_inv), v_h), 8));
                    uint8x8_t dg = vmovn_u16(vshrq_n_u16(vaddq_u16(vmulq_u16(vmovl_u8(dpx.val[1]), v_inv), v_h), 8));
                    uint8x8_t db = vmovn_u16(vshrq_n_u16(vaddq_u16(vmulq_u16(vmovl_u8(dpx.val[0]), v_inv), v_h), 8));
                    dpx.val[2] = vqadd_u8(dr, v_radd);
                    dpx.val[1] = vqadd_u8(dg, v_gadd);
                    dpx.val[0] = vqadd_u8(db, v_badd);
                    dpx.val[3] = v_zero;
                    vst4_u8((uint8_t *)(drow + x), dpx);
                }
#endif
                for (; x < rw; ++x) {
                    uint32_t d = drow[x];
                    uint32_t r = ((((d >> 16) & 0xFFu) * inv + 128u) >> 8) + radd;
                    uint32_t g = ((((d >> 8)  & 0xFFu) * inv + 128u) >> 8) + gadd;
                    uint32_t b = ((( d        & 0xFFu) * inv + 128u) >> 8) + badd;
                    if (r > 255u) r = 255u;
                    if (g > 255u) g = 255u;
                    if (b > 255u) b = 255u;
                    drow[x] = (r << 16) | (g << 8) | b;
                }
                drow += dst_stride;
            }
        }
    }

    uint32_t ret_eip = zc_rd32(c->mem, c->esp);
    c->esp += 12u; /* __thiscall: ret_eip + 2 DWORD args */
    c->eip = ret_eip;
}

/* libpng png_read_filter_row (__cdecl: png_ptr, row_info, row, prev_row, filter) */
static void hook_png_read_filter_row(ZcCpu *c) {
    if (__builtin_expect(zc_arena_is_va_patched(c->arena, g_syms.va_png_filter_row) ||
                         c->eip != g_syms.va_png_filter_row, 0)) {
        zc_call_va_bypass_hook(c, g_syms.va_png_filter_row);
        return;
    }

    uint32_t ret_eip     = zc_rd32(c->mem, c->esp + 0u);
    uint32_t row_info_va = zc_rd32(c->mem, c->esp + 8u);
    uint32_t row_va      = zc_rd32(c->mem, c->esp + 12u);
    uint32_t prev_row_va = zc_rd32(c->mem, c->esp + 16u);
    uint32_t filter      = zc_rd32(c->mem, c->esp + 20u);

    if (filter > 4u || !guest_range_ok(c, row_info_va, 16u)) {
        zc_call_va_bypass_hook(c, g_syms.va_png_filter_row);
        return;
    }

    uint32_t rowbytes = zc_rd32(c->mem, row_info_va + 4u);
    uint32_t bpp      = ((uint32_t)zc_rd8(c->mem, row_info_va + 11u) + 7u) >> 3;
    if (rowbytes > (16u * 1024u * 1024u) ||
        (rowbytes > 0u && !guest_range_ok(c, row_va, rowbytes)) ||
        (filter >= 2u && rowbytes > 0u && !guest_range_ok(c, prev_row_va, rowbytes))) {
        zc_call_va_bypass_hook(c, g_syms.va_png_filter_row);
        return;
    }

    if (rowbytes > 0u) {
        uint8_t *rp = c->mem + row_va;
        const uint8_t *pp = (filter >= 2u) ? (const uint8_t *)(c->mem + prev_row_va) : NULL;
        switch (filter) {
            case 0u:
                break;
            case 1u:
                for (uint32_t i = bpp; i < rowbytes; ++i) {
                    rp[i] = (uint8_t)(rp[i] + rp[i - bpp]);
                }
                break;
            case 2u:
                for (uint32_t i = 0u; i < rowbytes; ++i) {
                    rp[i] = (uint8_t)(rp[i] + pp[i]);
                }
                break;
            case 3u: {
                uint32_t k = (bpp < rowbytes) ? bpp : rowbytes;
                for (uint32_t i = 0u; i < k; ++i) {
                    rp[i] = (uint8_t)(rp[i] + (pp[i] >> 1));
                }
                for (uint32_t i = k; i < rowbytes; ++i) {
                    rp[i] = (uint8_t)(rp[i] + (((uint32_t)rp[i - bpp] + (uint32_t)pp[i]) >> 1));
                }
                break;
            }
            case 4u: {
                uint32_t k = (bpp < rowbytes) ? bpp : rowbytes;
                for (uint32_t i = 0u; i < k; ++i) {
                    rp[i] = (uint8_t)(rp[i] + pp[i]);
                }
                for (uint32_t i = k; i < rowbytes; ++i) {
                    int a = (int)rp[i - bpp];
                    int b = (int)pp[i];
                    int d = (int)pp[i - bpp];
                    int pa = b - d; if (pa < 0) pa = -pa;
                    int pb = a - d; if (pb < 0) pb = -pb;
                    int pc = a + b - 2 * d; if (pc < 0) pc = -pc;
                    int pred = (pa <= pb && pa <= pc) ? a : ((pb <= pc) ? b : d);
                    rp[i] = (uint8_t)(rp[i] + (uint8_t)pred);
                }
                break;
            }
        }
    }

    c->esp += 4u; /* __cdecl pops return address only */
    c->eip = ret_eip;
}

/* =========================================================================
 * Step 4: Native ARM64 Bilinear Rotated Blitter (DDImage & MemoryImage)
 * ========================================================================= */

static inline int32_t rot_clamp255(int32_t v) {
    return (v < 0) ? 0 : ((v > 255) ? 255 : v);
}

static inline int64_t rot_floor_div64(int64_t a, int64_t b) {
    int64_t q = a / b;
    int64_t r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) --q;
    return q;
}

static inline int64_t rot_ceil_div64(int64_t a, int64_t b) {
    return -rot_floor_div64(-a, b);
}

static void rot_clip_fp_axis(int32_t p0, int32_t dp, int32_t min_fp, int32_t max_fp,
                             int *io_lo, int *io_hi) {
    if (*io_lo >= *io_hi) return;
    if (dp == 0) {
        if (p0 < min_fp || p0 > max_fp) *io_lo = *io_hi;
        return;
    }
    int64_t lo_b, hi_b;
    if (dp > 0) {
        lo_b = rot_ceil_div64((int64_t)min_fp - (int64_t)p0, (int64_t)dp);
        hi_b = rot_floor_div64((int64_t)max_fp - (int64_t)p0, (int64_t)dp) + 1;
    } else {
        int64_t d = -(int64_t)dp;
        lo_b = rot_ceil_div64((int64_t)p0 - (int64_t)max_fp, d);
        hi_b = rot_floor_div64((int64_t)p0 - (int64_t)min_fp, d) + 1;
    }
    if (lo_b > (int64_t)*io_lo) *io_lo = (lo_b > (int64_t)*io_hi) ? *io_hi : (int)lo_b;
    if (hi_b < (int64_t)*io_hi) *io_hi = (hi_b < (int64_t)*io_lo) ? *io_lo : (int)hi_b;
}

typedef struct {
    int cr, cg, cb, ca;
    int ca256, m_r, m_g, m_b;
    int is_white;
    int additive;
} RotColorPrep;

static inline void rot_blend_pixel32(uint32_t *dp, int dst_has_alpha,
                                     uint32_t p00, uint32_t p10, uint32_t p01, uint32_t p11,
                                     int bw00, int bw10, int bw01, int bw11,
                                     const RotColorPrep *cp) {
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

    if (cp->additive) {
        uint32_t d = *dp;
        int or_ = (int)((d >> 16) & 0xFF) + sr; if (or_ > 255) or_ = 255;
        int og_ = (int)((d >>  8) & 0xFF) + sg; if (og_ > 255) og_ = 255;
        int ob_ = (int)( d        & 0xFF) + sb; if (ob_ > 255) ob_ = 255;
        *dp = (dst_has_alpha ? (d & 0xFF000000u) : 0xFF000000u) |
              ((uint32_t)or_ << 16) | ((uint32_t)og_ << 8) | (uint32_t)ob_;
        return;
    }

    if (a_out >= 255) {
        if (sr > 255) sr = 255;
        if (sg > 255) sg = 255;
        if (sb > 255) sb = 255;
        *dp = 0xFF000000u | ((uint32_t)sr << 16) | ((uint32_t)sg << 8) | (uint32_t)sb;
        return;
    }

    uint32_t d = *dp;
    int da = (int)(d >> 24);
    int inv_a = 256 - a_out;
    int or_ = sr + (((int)((d >> 16) & 0xFF) * inv_a) >> 8);
    int og_ = sg + (((int)((d >>  8) & 0xFF) * inv_a) >> 8);
    int ob_ = sb + (((int)( d        & 0xFF) * inv_a) >> 8);
    if (or_ > 255) or_ = 255;
    if (og_ > 255) og_ = 255;
    if (ob_ > 255) ob_ = 255;
    int oa = 255;
    if (dst_has_alpha && da < 255) {
        oa = a_out + ((da * inv_a) >> 8);
        if (oa > 255) oa = 255;
    }
    *dp = ((uint32_t)oa << 24) | ((uint32_t)or_ << 16) | ((uint32_t)og_ << 8) | (uint32_t)ob_;
}

#if defined(__aarch64__)
static inline void rot_blend_4x_opaque_neon(uint32_t *dst4,
                                            const uint32_t p00[4], const uint32_t p10[4],
                                            const uint32_t p01[4], const uint32_t p11[4],
                                            const uint32_t fx[4],  const uint32_t fy[4]) {
    uint32x4_t v256 = vdupq_n_u32(256u);
    uint32x4_t vfx  = vld1q_u32(fx);
    uint32x4_t vfy  = vld1q_u32(fy);
    uint32x4_t vifx = vsubq_u32(v256, vfx);
    uint32x4_t vify = vsubq_u32(v256, vfy);
    uint32x4_t w00  = vshrq_n_u32(vmulq_u32(vifx, vify), 8);
    uint32x4_t w10  = vshrq_n_u32(vmulq_u32(vfx,  vify), 8);
    uint32x4_t w01  = vshrq_n_u32(vmulq_u32(vifx, vfy),  8);
    uint32x4_t w11  = vsubq_u32(vsubq_u32(vsubq_u32(v256, w00), w10), w01);

    uint32x4_t q00 = vld1q_u32(p00);
    uint32x4_t q10 = vld1q_u32(p10);
    uint32x4_t q01 = vld1q_u32(p01);
    uint32x4_t q11 = vld1q_u32(p11);

    uint32x4_t mask_rb  = vdupq_n_u32(0x00FF00FFu);
    uint32x4_t mask_g   = vdupq_n_u32(0x0000FF00u);
    uint32x4_t alpha_ff = vdupq_n_u32(0xFF000000u);

    uint32x4_t rb = vmulq_u32(vandq_u32(q00, mask_rb), w00);
    rb = vmlaq_u32(rb, vandq_u32(q10, mask_rb), w10);
    rb = vmlaq_u32(rb, vandq_u32(q01, mask_rb), w01);
    rb = vmlaq_u32(rb, vandq_u32(q11, mask_rb), w11);
    rb = vandq_u32(vshrq_n_u32(rb, 8), mask_rb);

    uint32x4_t g = vmulq_u32(vandq_u32(q00, mask_g), w00);
    g = vmlaq_u32(g, vandq_u32(q10, mask_g), w10);
    g = vmlaq_u32(g, vandq_u32(q01, mask_g), w01);
    g = vmlaq_u32(g, vandq_u32(q11, mask_g), w11);
    g = vandq_u32(vshrq_n_u32(g, 8), mask_g);

    vst1q_u32(dst4, vorrq_u32(alpha_ff, vorrq_u32(rb, g)));
}

static inline void rot_blend_4x_shadow_neon(uint32_t *dst4,
                                            const uint32_t a00[4], const uint32_t a10[4],
                                            const uint32_t a01[4], const uint32_t a11[4],
                                            const uint32_t fx[4],  const uint32_t fy[4],
                                            uint32_t ca256) {
    uint32x4_t v256 = vdupq_n_u32(256u);
    uint32x4_t vfx  = vld1q_u32(fx);
    uint32x4_t vfy  = vld1q_u32(fy);
    uint32x4_t vifx = vsubq_u32(v256, vfx);
    uint32x4_t vify = vsubq_u32(v256, vfy);
    uint32x4_t bw00 = vshrq_n_u32(vmulq_u32(vifx, vify), 8);
    uint32x4_t bw10 = vshrq_n_u32(vmulq_u32(vfx,  vify), 8);
    uint32x4_t bw01 = vshrq_n_u32(vmulq_u32(vifx, vfy),  8);
    uint32x4_t bw11 = vsubq_u32(vsubq_u32(vsubq_u32(v256, bw00), bw10), bw01);

    uint32x4_t qa00 = vld1q_u32(a00); qa00 = vaddq_u32(qa00, vshrq_n_u32(qa00, 7));
    uint32x4_t qa10 = vld1q_u32(a10); qa10 = vaddq_u32(qa10, vshrq_n_u32(qa10, 7));
    uint32x4_t qa01 = vld1q_u32(a01); qa01 = vaddq_u32(qa01, vshrq_n_u32(qa01, 7));
    uint32x4_t qa11 = vld1q_u32(a11); qa11 = vaddq_u32(qa11, vshrq_n_u32(qa11, 7));

    uint32x4_t w00 = vshrq_n_u32(vmulq_u32(bw00, qa00), 8);
    uint32x4_t w10 = vshrq_n_u32(vmulq_u32(bw10, qa10), 8);
    uint32x4_t w01 = vshrq_n_u32(vmulq_u32(bw01, qa01), 8);
    uint32x4_t w11 = vshrq_n_u32(vmulq_u32(bw11, qa11), 8);
    uint32x4_t a_out = vaddq_u32(vaddq_u32(w00, w10), vaddq_u32(w01, w11));
    a_out = vshrq_n_u32(vmulq_u32(a_out, vdupq_n_u32(ca256)), 8);
    a_out = vminq_u32(a_out, v256);

    uint32x4_t inv_a   = vsubq_u32(v256, a_out);
    uint32x4_t dst_px  = vld1q_u32(dst4);
    uint32x4_t mask_rb = vdupq_n_u32(0x00FF00FFu);
    uint32x4_t mask_g  = vdupq_n_u32(0x0000FF00u);
    uint32x4_t rb      = vandq_u32(vshrq_n_u32(vmulq_u32(vandq_u32(dst_px, mask_rb), inv_a), 8), mask_rb);
    uint32x4_t g       = vandq_u32(vshrq_n_u32(vmulq_u32(vandq_u32(dst_px, mask_g),  inv_a), 8), mask_g);
    uint32x4_t out_px  = vorrq_u32(vdupq_n_u32(0xFF000000u), vorrq_u32(rb, g));
    uint32x4_t nz      = vcgtq_u32(a_out, vdupq_n_u32(0u));
    vst1q_u32(dst4, vbslq_u32(nz, out_px, dst_px));
}

static inline void rot_blend_4x_general_neon(uint32_t *dst4,
                                             const uint32_t p00[4], const uint32_t p10[4],
                                             const uint32_t p01[4], const uint32_t p11[4],
                                             const uint32_t fx[4],  const uint32_t fy[4],
                                             const RotColorPrep *cp) {
    uint32x4_t v256 = vdupq_n_u32(256u);
    uint32x4_t vfx  = vld1q_u32(fx);
    uint32x4_t vfy  = vld1q_u32(fy);
    uint32x4_t vifx = vsubq_u32(v256, vfx);
    uint32x4_t vify = vsubq_u32(v256, vfy);
    uint32x4_t bw00 = vshrq_n_u32(vmulq_u32(vifx, vify), 8);
    uint32x4_t bw10 = vshrq_n_u32(vmulq_u32(vfx,  vify), 8);
    uint32x4_t bw01 = vshrq_n_u32(vmulq_u32(vifx, vfy),  8);
    uint32x4_t bw11 = vsubq_u32(vsubq_u32(vsubq_u32(v256, bw00), bw10), bw01);

    uint32x4_t q00 = vld1q_u32(p00);
    uint32x4_t q10 = vld1q_u32(p10);
    uint32x4_t q01 = vld1q_u32(p01);
    uint32x4_t q11 = vld1q_u32(p11);

    uint32x4_t qa00 = vshrq_n_u32(q00, 24); qa00 = vaddq_u32(qa00, vshrq_n_u32(qa00, 7));
    uint32x4_t qa10 = vshrq_n_u32(q10, 24); qa10 = vaddq_u32(qa10, vshrq_n_u32(qa10, 7));
    uint32x4_t qa01 = vshrq_n_u32(q01, 24); qa01 = vaddq_u32(qa01, vshrq_n_u32(qa01, 7));
    uint32x4_t qa11 = vshrq_n_u32(q11, 24); qa11 = vaddq_u32(qa11, vshrq_n_u32(qa11, 7));

    uint32x4_t w00 = vshrq_n_u32(vmulq_u32(bw00, qa00), 8);
    uint32x4_t w10 = vshrq_n_u32(vmulq_u32(bw10, qa10), 8);
    uint32x4_t w01 = vshrq_n_u32(vmulq_u32(bw01, qa01), 8);
    uint32x4_t w11 = vshrq_n_u32(vmulq_u32(bw11, qa11), 8);
    uint32x4_t a_out = vaddq_u32(vaddq_u32(w00, w10), vaddq_u32(w01, w11));

    uint32x4_t mask_rb = vdupq_n_u32(0x00FF00FFu);
    uint32x4_t mask_g  = vdupq_n_u32(0x0000FF00u);
    uint32x4_t mask_lo = vdupq_n_u32(0x000000FFu);

    uint32x4_t rb = vmulq_u32(vandq_u32(q00, mask_rb), w00);
    rb = vmlaq_u32(rb, vandq_u32(q10, mask_rb), w10);
    rb = vmlaq_u32(rb, vandq_u32(q01, mask_rb), w01);
    rb = vmlaq_u32(rb, vandq_u32(q11, mask_rb), w11);
    rb = vandq_u32(vshrq_n_u32(rb, 8), mask_rb);

    uint32x4_t g = vmulq_u32(vandq_u32(q00, mask_g), w00);
    g = vmlaq_u32(g, vandq_u32(q10, mask_g), w10);
    g = vmlaq_u32(g, vandq_u32(q01, mask_g), w01);
    g = vmlaq_u32(g, vandq_u32(q11, mask_g), w11);
    g = vandq_u32(vshrq_n_u32(g, 8), mask_g);

    uint32x4_t src_rgb;
    if (!cp->is_white) {
        uint32x4_t sr = vshrq_n_u32(vmulq_u32(vshrq_n_u32(rb, 16), vdupq_n_u32((uint32_t)cp->m_r)), 8);
        uint32x4_t sg = vshrq_n_u32(vmulq_u32(vshrq_n_u32(g, 8),   vdupq_n_u32((uint32_t)cp->m_g)), 8);
        uint32x4_t sb = vshrq_n_u32(vmulq_u32(vandq_u32(rb, mask_lo), vdupq_n_u32((uint32_t)cp->m_b)), 8);
        a_out = vshrq_n_u32(vmulq_u32(a_out, vdupq_n_u32((uint32_t)cp->ca256)), 8);
        src_rgb = vorrq_u32(vshlq_n_u32(vandq_u32(sr, mask_lo), 16),
                  vorrq_u32(vshlq_n_u32(vandq_u32(sg, mask_lo), 8), vandq_u32(sb, mask_lo)));
    } else {
        src_rgb = vorrq_u32(rb, g);
    }

    a_out = vminq_u32(a_out, v256);
    uint32x4_t dst_px = vld1q_u32(dst4);
    uint32x4_t alpha_ff = vdupq_n_u32(0xFF000000u);
    uint32x4_t out_rgb;
    if (cp->additive) {
        out_rgb = vreinterpretq_u32_u8(vqaddq_u8(vreinterpretq_u8_u32(dst_px), vreinterpretq_u8_u32(src_rgb)));
    } else {
        uint32x4_t inv_a = vsubq_u32(v256, a_out);
        uint32x4_t drb = vandq_u32(vshrq_n_u32(vmulq_u32(vandq_u32(dst_px, mask_rb), inv_a), 8), mask_rb);
        uint32x4_t dg  = vandq_u32(vshrq_n_u32(vmulq_u32(vandq_u32(dst_px, mask_g),  inv_a), 8), mask_g);
        uint32x4_t d_rgb = vorrq_u32(drb, dg);
        out_rgb = vreinterpretq_u32_u8(vqaddq_u8(vreinterpretq_u8_u32(src_rgb), vreinterpretq_u8_u32(d_rgb)));
    }
    uint32x4_t out_px = vorrq_u32(alpha_ff, out_rgb);
    uint32x4_t nz = vcgtq_u32(a_out, vdupq_n_u32(0u));
    vst1q_u32(dst4, vbslq_u32(nz, out_px, dst_px));
}
#endif

static inline void rot_blend_fast_pixel32(uint32_t *dst, uint32_t p00, uint32_t p10,
                                          uint32_t p01, uint32_t p11,
                                          uint32_t fx, uint32_t fy,
                                          const RotColorPrep *cp) {
    if ((p00 & p10 & p01 & p11) >= 0xFF000000u) {
        uint32_t ifx = 256u - fx, ify = 256u - fy;
        uint32_t bw00 = (ifx * ify) >> 8, bw10 = (fx * ify) >> 8;
        uint32_t bw01 = (ifx * fy) >> 8,  bw11 = 256u - bw00 - bw10 - bw01;
        uint32_t rb = ((p00 & 0x00FF00FFu) * bw00 + (p10 & 0x00FF00FFu) * bw10 +
                       (p01 & 0x00FF00FFu) * bw01 + (p11 & 0x00FF00FFu) * bw11) >> 8;
        uint32_t g  = ((p00 & 0x0000FF00u) * bw00 + (p10 & 0x0000FF00u) * bw10 +
                       (p01 & 0x0000FF00u) * bw01 + (p11 & 0x0000FF00u) * bw11) >> 8;
        *dst = 0xFF000000u | (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
    } else if (((p00 | p10 | p01 | p11) >> 24) != 0u) {
        int ifx = 256 - (int)fx, ify = 256 - (int)fy;
        int bw00 = (ifx * ify) >> 8, bw10 = ((int)fx * ify) >> 8;
        int bw01 = (ifx * (int)fy) >> 8, bw11 = 256 - bw00 - bw10 - bw01;
        rot_blend_pixel32(dst, 0, p00, p10, p01, p11, bw00, bw10, bw01, bw11, cp);
    }
}

static int blt_rotated_scaled_exec(
    ZcCpu *c, int dst_is_dd, uint32_t dst_va, uint32_t src_va,
    float dst_x, float dst_y,
    int32_t rx, int32_t ry, int32_t rw, int32_t rh,
    const int32_t *clip_rect_xywh, const RotColorPrep *cp_in,
    double angle, int32_t rot_cx, int32_t rot_cy, float scale, int draw_mode,
    int allow_unlocked_dd) {
    if (!c || !c->shim || scale <= 0.001f || !isfinite(angle) || !isfinite((double)scale)) return 0;
    if (!guest_range_ok(c, dst_va, dst_is_dd ? ZC_MIN_DD_IMAGE_SIZE : ZC_MIN_MEM_IMAGE_SIZE) ||
        !guest_range_ok(c, src_va, ZC_MIN_MEM_IMAGE_SIZE) ||
        (draw_mode != 0 && draw_mode != 1)) {
        return 0;
    }

    uint32_t src_vt = zc_rd32(c->mem, src_va);
    if (src_vt != g_syms.va_mem_img_vt && src_vt != g_syms.va_dd_img_vt) return 0;

    uint8_t *dst_obj = c->mem + dst_va;
    uint8_t *src_obj = c->mem + src_va;
    if (src_obj[ZC_OFF_IM_VOLATILE] != 0u) return 0;

    /* Validate & lock-check destination */
    uint8_t *dst_base = NULL;
    int32_t dst_pitch = 0, dst_w = 0, dst_h = 0, dst_has_alpha = 0;
    if (dst_is_dd) {
        if (!guest_range_ok(c, dst_va, ZC_MIN_DD_IMAGE_SIZE)) return 0;
        if (dst_obj[ZC_OFF_DD_NOLOCK] != 0u) return 0; /* mNoLock */
        uint32_t surf_obj_va = zc_rd32(dst_obj, ZC_OFF_DD_SURF);
        int32_t  lock_count  = (int32_t)zc_rd32(dst_obj, ZC_OFF_DD_LOCKCNT);
        uint32_t dst_bpp     = zc_rd32(dst_obj, ZC_OFF_DD_BPP);
        uint32_t rmask       = zc_rd32(dst_obj, ZC_OFF_DD_RMASK);
        uint32_t gmask       = zc_rd32(dst_obj, ZC_OFF_DD_GMASK);
        uint32_t bmask       = zc_rd32(dst_obj, ZC_OFF_DD_BMASK);
        if (!surf_obj_va || dst_bpp != 32u ||
            rmask != 0x00FF0000u || gmask != 0x0000FF00u || bmask != 0x000000FFu) {
            return 0;
        }
        const ZcNativeDdSurface *dst_sf = find_dd_surface(c->shim, surf_obj_va);
        if (!dst_sf || !dst_sf->pixels_va ||
            (!allow_unlocked_dd && lock_count <= 0 && (dst_sf->is_primary)) ||
            !guest_range_ok(c, dst_sf->pixels_va, dst_sf->pitch * dst_sf->height)) {
            return 0;
        }
        dst_base = c->mem + dst_sf->pixels_va;
        dst_pitch = (int32_t)dst_sf->pitch;
        dst_w = (int32_t)dst_sf->width;
        dst_h = (int32_t)dst_sf->height;
        dst_has_alpha = 0;
    } else {
        uint32_t dst_vt = zc_rd32(dst_obj, 0u);
        if (dst_vt != g_syms.va_mem_img_vt && dst_vt != g_syms.va_dd_img_vt) return 0;
        uint32_t dst_bits_va = zc_rd32(dst_obj, ZC_OFF_IM_BITS);
        uint32_t dst_ctab_va = zc_rd32(dst_obj, ZC_OFF_IM_CTAB);
        if (!dst_bits_va && dst_vt == g_syms.va_dd_img_vt && guest_range_ok(c, dst_va, ZC_MIN_DD_IMAGE_SIZE)) {
            if (dst_obj[ZC_OFF_DD_NOLOCK] != 0u) return 0;
            uint32_t surf_obj_va = zc_rd32(dst_obj, ZC_OFF_DD_SURF);
            int32_t  lock_count  = (int32_t)zc_rd32(dst_obj, ZC_OFF_DD_LOCKCNT);
            uint32_t dst_bpp     = zc_rd32(dst_obj, ZC_OFF_DD_BPP);
            uint32_t rmask       = zc_rd32(dst_obj, ZC_OFF_DD_RMASK);
            uint32_t gmask       = zc_rd32(dst_obj, ZC_OFF_DD_GMASK);
            uint32_t bmask       = zc_rd32(dst_obj, ZC_OFF_DD_BMASK);
            if (!surf_obj_va || dst_bpp != 32u ||
                rmask != 0x00FF0000u || gmask != 0x0000FF00u || bmask != 0x000000FFu) {
                return 0;
            }
            const ZcNativeDdSurface *dst_sf = find_dd_surface(c->shim, surf_obj_va);
            if (!dst_sf || !dst_sf->pixels_va ||
                (!allow_unlocked_dd && lock_count <= 0 && (dst_sf->is_primary)) ||
                !guest_range_ok(c, dst_sf->pixels_va, dst_sf->pitch * dst_sf->height)) {
                return 0;
            }
            dst_base = c->mem + dst_sf->pixels_va;
            dst_pitch = (int32_t)dst_sf->pitch;
            dst_w = (int32_t)dst_sf->width;
            dst_h = (int32_t)dst_sf->height;
            dst_has_alpha = 0;
        } else {
            dst_w = (int32_t)zc_rd32(dst_obj, ZC_OFF_IM_W);
            dst_h = (int32_t)zc_rd32(dst_obj, ZC_OFF_IM_H);
            if (!dst_bits_va || dst_ctab_va != 0u || dst_w <= 0 || dst_h <= 0 ||
                (uint64_t)dst_w * (uint64_t)dst_h * 4ULL > (1ULL << 29) ||
                !guest_range_ok(c, dst_bits_va, (uint32_t)((uint64_t)dst_w * (uint64_t)dst_h * 4ULL))) {
                return 0;
            }
            dst_base = c->mem + dst_bits_va;
            dst_pitch = dst_w * 4;
            dst_has_alpha = (dst_obj[ZC_OFF_IM_ALPHA] != 0u) ? 1 : 0;
            mark_mem_image_dirty(dst_obj);
        }
    }

    int32_t src_w = (int32_t)zc_rd32(src_obj, ZC_OFF_IM_W);
    int32_t src_h = (int32_t)zc_rd32(src_obj, ZC_OFF_IM_H);
    uint32_t src_bits_va = zc_rd32(src_obj, ZC_OFF_IM_BITS);
    uint32_t src_ctab_va = zc_rd32(src_obj, ZC_OFF_IM_CTAB);
    uint32_t src_ind_va  = zc_rd32(src_obj, ZC_OFF_IM_CIND);
    int is_pal8 = (src_bits_va == 0u && src_ctab_va != 0u && src_ind_va != 0u);
    const ZcNativeDdSurface *dd_src_sf = (!is_pal8 && !src_bits_va)
        ? resolve_dd_src_surface(c, src_va, zc_rd32(src_obj, 0u), src_w, src_h)
        : NULL;
    if (src_w <= 0 || src_h <= 0 ||
        (uint64_t)src_w * (uint64_t)src_h * 4ULL > (1ULL << 29) ||
        (!is_pal8 && !dd_src_sf && (!src_bits_va || src_ctab_va != 0u ||
                      !guest_range_ok(c, src_bits_va, (uint32_t)((uint64_t)src_w * (uint64_t)src_h * 4ULL)))) ||
        (is_pal8 && (!guest_range_ok(c, src_ctab_va, 256u * 4u) ||
                     !guest_range_ok(c, src_ind_va, (uint32_t)((uint64_t)src_w * (uint64_t)src_h))))) {
        return 0;
    }

    if (!dd_src_sf && src_obj[ZC_OFF_IM_DIRTY] != 0u) {
        if (is_pal8) return 0;
        commit_bits_fast(c, src_va);
    }
    uint32_t active_src_va = dd_src_sf ? dd_src_sf->pixels_va : src_bits_va;
    int32_t  src_stride    = dd_src_sf ? (int32_t)(dd_src_sf->pitch >> 2) : src_w;
    mark_src_image_drawn(src_obj);

    if (rx < 0) { rw += rx; rx = 0; }
    if (ry < 0) { rh += ry; ry = 0; }
    if (rx + rw > src_w) rw = src_w - rx;
    if (ry + rh > src_h) rh = src_h - ry;

    int32_t cl_x0 = 0, cl_y0 = 0, cl_x1 = dst_w, cl_y1 = dst_h;
    if (clip_rect_xywh != NULL) {
        int32_t cx = clip_rect_xywh[0];
        int32_t cy = clip_rect_xywh[1];
        int32_t cw = clip_rect_xywh[2];
        int32_t ch = clip_rect_xywh[3];
        if (cx > cl_x0) cl_x0 = cx;
        if (cy > cl_y0) cl_y0 = cy;
        if (cx + cw < cl_x1) cl_x1 = cx + cw;
        if (cy + ch < cl_y1) cl_y1 = cy + ch;
    }

    RotColorPrep cp = *cp_in;
    if (rw <= 0 || rh <= 0 || cl_x0 >= cl_x1 || cl_y0 >= cl_y1 ||
        cp.ca == 0 || (cp.additive && cp.cr == 0 && cp.cg == 0 && cp.cb == 0)) {
        return 1;
    }

    if (dst_is_dd) BLIT_STAT(g_rot_dd_fast);
    else           BLIT_STAT(g_rot_mem_fast);

    const uint32_t *bits32 = (is_pal8 || !active_src_va) ? NULL : (const uint32_t *)(c->mem + active_src_va);
    const uint32_t *pal    = is_pal8 ? (const uint32_t *)(c->mem + src_ctab_va) : NULL;
    const uint8_t  *ind    = is_pal8 ? (const uint8_t  *)(c->mem + src_ind_va)  : NULL;

    if (fabs(angle) < 1e-6 && fabsf(scale - 1.0f) < 1e-4f) {
        BLIT_STAT(g_rot_axis0);
        int32_t base_fx = (int32_t)floor((double)dst_x * 65536.0 + 0.5);
        int32_t base_fy = (int32_t)floor((double)dst_y * 65536.0 + 0.5);
        int ix0 = (int)(base_fx >> 16);
        int iy0 = (int)(base_fy >> 16);
        int fx  = (base_fx >> 8) & 0xFF;
        int fy  = (base_fy >> 8) & 0xFF;
        int subpixel = (fx != 0 || fy != 0);

        int dx0 = ix0, dx1 = ix0 + rw + (subpixel ? 1 : 0);
        int dy0 = iy0, dy1 = iy0 + rh + (subpixel ? 1 : 0);
        if (dx0 < cl_x0) dx0 = cl_x0;
        if (dy0 < cl_y0) dy0 = cl_y0;
        if (dx1 > cl_x1) dx1 = cl_x1;
        if (dy1 > cl_y1) dy1 = cl_y1;

        if (dx0 < dx1 && dy0 < dy1) {
            if (!subpixel && !cp.additive && cp.is_white && !is_pal8 &&
                src_obj[ZC_OFF_IM_ALPHA] == 0u && src_obj[ZC_OFF_IM_TRANS] == 0u && !dst_has_alpha) {
                int sx0 = rx + (dx0 - ix0);
                int sy0 = ry + (dy0 - iy0);
                size_t row_bytes = (size_t)(dx1 - dx0) * 4u;
                for (int y = dy0; y < dy1; ++y) {
                    uint32_t *drow = (uint32_t *)(dst_base + (size_t)y * (size_t)dst_pitch) + dx0;
                    const uint32_t *srow = bits32 + (size_t)(sy0 + (y - dy0)) * (size_t)src_stride + sx0;
                    memcpy(drow, srow, row_bytes);
                }
            } else if (!subpixel) {
                int sx0 = rx + (dx0 - ix0);
                int sy0 = ry + (dy0 - iy0);
                int bw = dx1 - dx0;
#if defined(__aarch64__)
                const uint16x8_t v_mr    = vdupq_n_u16((uint16_t)cp.m_r);
                const uint16x8_t v_mg    = vdupq_n_u16((uint16_t)cp.m_g);
                const uint16x8_t v_mb    = vdupq_n_u16((uint16_t)cp.m_b);
                const uint16x8_t v_ca256 = vdupq_n_u16((uint16_t)cp.ca256);
                const uint16x8_t v_256   = vdupq_n_u16(256u);
                const uint8x8_t  v_ff8   = vdup_n_u8(255u);
                const uint8x8_t  v_zero  = vdup_n_u8(0u);
#endif
                for (int y = dy0; y < dy1; ++y) {
                    uint32_t *drow = (uint32_t *)(dst_base + (size_t)y * (size_t)dst_pitch) + dx0;
                    size_t sbase = (size_t)(sy0 + (y - dy0)) * (size_t)src_stride + (size_t)sx0;
                    int x = 0;
#if defined(__aarch64__)
                    if (!is_pal8 && !cp.additive && !dst_has_alpha) {
                        for (; x + 8 <= bw; x += 8) {
                            uint8x8x4_t spx = vld4_u8((const uint8_t *)(bits32 + sbase + (size_t)x));
                            uint64_t a_mask;
                            vst1_u8((uint8_t *)&a_mask, spx.val[3]);
                            if (a_mask == 0ULL) continue;
                            uint8x8x4_t dpx = vld4_u8((const uint8_t *)(drow + x));
                            uint16x8_t sa16  = vmovl_u8(spx.val[3]);
                            uint16x8_t sa256 = vaddq_u16(sa16, vshrq_n_u16(sa16, 7));
                            uint16x8_t sr = vmovl_u8(spx.val[2]);
                            uint16x8_t sg = vmovl_u8(spx.val[1]);
                            uint16x8_t sb = vmovl_u8(spx.val[0]);
                            uint16x8_t aout = sa256;
                            if (!cp.is_white) {
                                sr = vshrq_n_u16(vmulq_u16(sr, v_mr), 8);
                                sg = vshrq_n_u16(vmulq_u16(sg, v_mg), 8);
                                sb = vshrq_n_u16(vmulq_u16(sb, v_mb), 8);
                                aout = vshrq_n_u16(vmulq_u16(sa256, v_ca256), 8);
                            }
                            sr = vshrq_n_u16(vmulq_u16(sr, sa256), 8);
                            sg = vshrq_n_u16(vmulq_u16(sg, sa256), 8);
                            sb = vshrq_n_u16(vmulq_u16(sb, sa256), 8);
                            uint16x8_t inv_a = vsubq_u16(v_256, vminq_u16(aout, v_256));
                            uint16x8_t or_ = vaddq_u16(sr, vshrq_n_u16(vmulq_u16(vmovl_u8(dpx.val[2]), inv_a), 8));
                            uint16x8_t og_ = vaddq_u16(sg, vshrq_n_u16(vmulq_u16(vmovl_u8(dpx.val[1]), inv_a), 8));
                            uint16x8_t ob_ = vaddq_u16(sb, vshrq_n_u16(vmulq_u16(vmovl_u8(dpx.val[0]), inv_a), 8));
                            uint8x8_t nz = vcgt_u8(spx.val[3], v_zero);
                            dpx.val[2] = vbsl_u8(nz, vqmovn_u16(or_), dpx.val[2]);
                            dpx.val[1] = vbsl_u8(nz, vqmovn_u16(og_), dpx.val[1]);
                            dpx.val[0] = vbsl_u8(nz, vqmovn_u16(ob_), dpx.val[0]);
                            dpx.val[3] = vbsl_u8(nz, v_ff8, dpx.val[3]);
                            vst4_u8((uint8_t *)(drow + x), dpx);
                        }
                    }
#endif
                    for (; x < bw; ++x) {
                        uint32_t p = bits32 ? bits32[sbase + (size_t)x] : pal[ind[sbase + (size_t)x]];
                        int sa = (int)(p >> 24);
                        if (sa == 0) continue;
                        int sr = (int)((p >> 16) & 0xFF);
                        int sg = (int)((p >>  8) & 0xFF);
                        int sb = (int)( p        & 0xFF);
                        int sa256 = sa + (sa >> 7);
                        int a_out = sa256;
                        if (!cp.is_white) {
                            sr = (sr * sa256 * cp.m_r) >> 16;
                            sg = (sg * sa256 * cp.m_g) >> 16;
                            sb = (sb * sa256 * cp.m_b) >> 16;
                            a_out = (sa256 * cp.ca256) >> 8;
                        } else if (sa < 255) {
                            sr = (sr * sa256) >> 8;
                            sg = (sg * sa256) >> 8;
                            sb = (sb * sa256) >> 8;
                        }
                        if (cp.additive) {
                            uint32_t d = drow[x];
                            int or_ = (int)((d >> 16) & 0xFF) + sr; if (or_ > 255) or_ = 255;
                            int og_ = (int)((d >>  8) & 0xFF) + sg; if (og_ > 255) og_ = 255;
                            int ob_ = (int)( d        & 0xFF) + sb; if (ob_ > 255) ob_ = 255;
                            drow[x] = (dst_has_alpha ? (d & 0xFF000000u) : 0xFF000000u) |
                                      ((uint32_t)or_ << 16) | ((uint32_t)og_ << 8) | (uint32_t)ob_;
                        } else if (a_out >= 255) {
                            drow[x] = 0xFF000000u | ((uint32_t)(sr > 255 ? 255 : sr) << 16) |
                                      ((uint32_t)(sg > 255 ? 255 : sg) << 8) | (uint32_t)(sb > 255 ? 255 : sb);
                        } else if (a_out > 0) {
                            uint32_t d = drow[x];
                            int inv_a = 256 - a_out;
                            int or_ = sr + (((int)((d >> 16) & 0xFF) * inv_a) >> 8);
                            int og_ = sg + (((int)((d >>  8) & 0xFF) * inv_a) >> 8);
                            int ob_ = sb + (((int)( d        & 0xFF) * inv_a) >> 8);
                            int oa = dst_has_alpha ? (a_out + (((int)(d >> 24) * inv_a) >> 8)) : 255;
                            if (or_ > 255) or_ = 255; if (og_ > 255) og_ = 255;
                            if (ob_ > 255) ob_ = 255; if (oa > 255) oa = 255;
                            drow[x] = ((uint32_t)oa << 24) | ((uint32_t)or_ << 16) |
                                      ((uint32_t)og_ << 8) | (uint32_t)ob_;
                        }
                    }
                }
            } else {
                int wfx = (256 - fx) & 0xFF;
                int wfy = (256 - fy) & 0xFF;
                int ifx = 256 - wfx, ify = 256 - wfy;
                int bw00 = (ifx * ify) >> 8, bw10 = (wfx * ify) >> 8;
                int bw01 = (ifx * wfy) >> 8, bw11 = 256 - bw00 - bw10 - bw01;
                int src_ox = (wfx > 0) ? -1 : 0;
                int src_oy = (wfy > 0) ? -1 : 0;
                int in_x0 = dx0;
                if (in_x0 < ix0 - src_ox) in_x0 = ix0 - src_ox;
                int in_x1 = dx1;
                int max_in_x1 = ix0 - src_ox + rw - 1;
                if (in_x1 > max_in_x1) in_x1 = max_in_x1;
                if (in_x1 < in_x0) in_x1 = in_x0;
#if defined(__aarch64__)
                const uint16x8_t v_bw00  = vdupq_n_u16((uint16_t)bw00);
                const uint16x8_t v_bw10  = vdupq_n_u16((uint16_t)bw10);
                const uint16x8_t v_bw01  = vdupq_n_u16((uint16_t)bw01);
                const uint16x8_t v_bw11  = vdupq_n_u16((uint16_t)bw11);
                const uint16x8_t v_mr    = vdupq_n_u16((uint16_t)cp.m_r);
                const uint16x8_t v_mg    = vdupq_n_u16((uint16_t)cp.m_g);
                const uint16x8_t v_mb    = vdupq_n_u16((uint16_t)cp.m_b);
                const uint16x8_t v_ca256 = vdupq_n_u16((uint16_t)cp.ca256);
                const uint16x8_t v_256   = vdupq_n_u16(256u);
                const uint16x8_t v_z16   = vdupq_n_u16(0u);
                const uint8x8_t  v_ff8   = vdup_n_u8(255u);
#endif
                for (int y = dy0; y < dy1; ++y) {
                    int sy0 = (y - iy0) + src_oy;
                    int sy1 = sy0 + 1;
                    uint32_t *drow = (uint32_t *)(dst_base + (size_t)y * (size_t)dst_pitch) + dx0;
                    if (sy0 >= 0 && sy1 < rh) {
                        const uint32_t *s0_32 = bits32 ? (bits32 + (size_t)(ry + sy0) * (size_t)src_stride + (size_t)rx) : NULL;
                        const uint32_t *s1_32 = bits32 ? (bits32 + (size_t)(ry + sy1) * (size_t)src_stride + (size_t)rx) : NULL;
                        const uint8_t  *s0_8  = ind    ? (ind    + (size_t)(ry + sy0) * (size_t)src_stride + (size_t)rx) : NULL;
                        const uint8_t  *s1_8  = ind    ? (ind    + (size_t)(ry + sy1) * (size_t)src_stride + (size_t)rx) : NULL;
                        int x = dx0;
                        for (; x < in_x0; ++x) {
                            int sx0 = (x - ix0) + src_ox;
                            int sx1 = sx0 + 1;
                            int sx0_ok = (sx0 >= 0 && sx0 < rw);
                            int sx1_ok = (sx1 >= 0 && sx1 < rw);
                            uint32_t p00 = sx0_ok ? (s0_32 ? s0_32[sx0] : pal[s0_8[sx0]]) : 0u;
                            uint32_t p10 = sx1_ok ? (s0_32 ? s0_32[sx1] : pal[s0_8[sx1]]) : 0u;
                            uint32_t p01 = sx0_ok ? (s1_32 ? s1_32[sx0] : pal[s1_8[sx0]]) : 0u;
                            uint32_t p11 = sx1_ok ? (s1_32 ? s1_32[sx1] : pal[s1_8[sx1]]) : 0u;
                            if (((p00 | p10 | p01 | p11) >> 24) != 0u) {
                                rot_blend_pixel32(&drow[x - dx0], dst_has_alpha, p00, p10, p01, p11, bw00, bw10, bw01, bw11, &cp);
                            }
                        }
#if defined(__aarch64__)
                        if (!cp.additive && !dst_has_alpha) {
                            const int is_shadow_only = (cp.m_r == 0 && cp.m_g == 0 && cp.m_b == 0);
                            for (; x + 8 <= in_x1; x += 8) {
                                int sx0 = (x - ix0) + src_ox;
                                uint8x8x4_t s00, s10, s01, s11;
                                if (s0_32) {
                                    s00 = vld4_u8((const uint8_t *)(s0_32 + sx0));
                                    s10 = vld4_u8((const uint8_t *)(s0_32 + sx0 + 1));
                                    s01 = vld4_u8((const uint8_t *)(s1_32 + sx0));
                                    s11 = vld4_u8((const uint8_t *)(s1_32 + sx0 + 1));
                                } else {
                                    uint32_t t00[8], t10[8], t01[8], t11[8];
                                    for (int k = 0; k < 8; ++k) {
                                        t00[k] = pal[s0_8[sx0 + k]];
                                        t10[k] = pal[s0_8[sx0 + k + 1]];
                                        t01[k] = pal[s1_8[sx0 + k]];
                                        t11[k] = pal[s1_8[sx0 + k + 1]];
                                    }
                                    s00 = vld4_u8((const uint8_t *)t00);
                                    s10 = vld4_u8((const uint8_t *)t10);
                                    s01 = vld4_u8((const uint8_t *)t01);
                                    s11 = vld4_u8((const uint8_t *)t11);
                                }
                                uint8x8_t any_a8 = vorr_u8(vorr_u8(s00.val[3], s10.val[3]), vorr_u8(s01.val[3], s11.val[3]));
                                uint64_t any_a_mask;
                                vst1_u8((uint8_t *)&any_a_mask, any_a8);
                                if (any_a_mask == 0ULL) continue;

                                uint16x8_t a00 = vmovl_u8(s00.val[3]); a00 = vaddq_u16(a00, vshrq_n_u16(a00, 7));
                                uint16x8_t a10 = vmovl_u8(s10.val[3]); a10 = vaddq_u16(a10, vshrq_n_u16(a10, 7));
                                uint16x8_t a01 = vmovl_u8(s01.val[3]); a01 = vaddq_u16(a01, vshrq_n_u16(a01, 7));
                                uint16x8_t a11 = vmovl_u8(s11.val[3]); a11 = vaddq_u16(a11, vshrq_n_u16(a11, 7));

                                uint16x8_t w00 = vshrq_n_u16(vmulq_u16(v_bw00, a00), 8);
                                uint16x8_t w10 = vshrq_n_u16(vmulq_u16(v_bw10, a10), 8);
                                uint16x8_t w01 = vshrq_n_u16(vmulq_u16(v_bw01, a01), 8);
                                uint16x8_t w11 = vshrq_n_u16(vmulq_u16(v_bw11, a11), 8);
                                uint16x8_t a_out = vaddq_u16(vaddq_u16(w00, w10), vaddq_u16(w01, w11));

                                if (is_shadow_only) {
                                    a_out = vminq_u16(vshrq_n_u16(vmulq_u16(a_out, v_ca256), 8), v_256);
                                    uint16x8_t inv_a = vsubq_u16(v_256, a_out);
                                    uint8x8x4_t dpx = vld4_u8((const uint8_t *)(drow + (x - dx0)));
                                    uint8x8_t nz = vmovn_u16(vcgtq_u16(a_out, v_z16));
                                    dpx.val[2] = vbsl_u8(nz, vmovn_u16(vshrq_n_u16(vmulq_u16(vmovl_u8(dpx.val[2]), inv_a), 8)), dpx.val[2]);
                                    dpx.val[1] = vbsl_u8(nz, vmovn_u16(vshrq_n_u16(vmulq_u16(vmovl_u8(dpx.val[1]), inv_a), 8)), dpx.val[1]);
                                    dpx.val[0] = vbsl_u8(nz, vmovn_u16(vshrq_n_u16(vmulq_u16(vmovl_u8(dpx.val[0]), inv_a), 8)), dpx.val[0]);
                                    dpx.val[3] = vbsl_u8(nz, v_ff8, dpx.val[3]);
                                    vst4_u8((uint8_t *)(drow + (x - dx0)), dpx);
                                    continue;
                                }

                                uint16x8_t sr = vaddq_u16(vaddq_u16(vmulq_u16(vmovl_u8(s00.val[2]), w00), vmulq_u16(vmovl_u8(s10.val[2]), w10)),
                                                          vaddq_u16(vmulq_u16(vmovl_u8(s01.val[2]), w01), vmulq_u16(vmovl_u8(s11.val[2]), w11)));
                                uint16x8_t sg = vaddq_u16(vaddq_u16(vmulq_u16(vmovl_u8(s00.val[1]), w00), vmulq_u16(vmovl_u8(s10.val[1]), w10)),
                                                          vaddq_u16(vmulq_u16(vmovl_u8(s01.val[1]), w01), vmulq_u16(vmovl_u8(s11.val[1]), w11)));
                                uint16x8_t sb = vaddq_u16(vaddq_u16(vmulq_u16(vmovl_u8(s00.val[0]), w00), vmulq_u16(vmovl_u8(s10.val[0]), w10)),
                                                          vaddq_u16(vmulq_u16(vmovl_u8(s01.val[0]), w01), vmulq_u16(vmovl_u8(s11.val[0]), w11)));
                                sr = vshrq_n_u16(sr, 8);
                                sg = vshrq_n_u16(sg, 8);
                                sb = vshrq_n_u16(sb, 8);
                                if (!cp.is_white) {
                                    sr = vshrq_n_u16(vmulq_u16(sr, v_mr), 8);
                                    sg = vshrq_n_u16(vmulq_u16(sg, v_mg), 8);
                                    sb = vshrq_n_u16(vmulq_u16(sb, v_mb), 8);
                                    a_out = vshrq_n_u16(vmulq_u16(a_out, v_ca256), 8);
                                }
                                a_out = vminq_u16(a_out, v_256);
                                uint16x8_t inv_a = vsubq_u16(v_256, a_out);
                                uint8x8x4_t dpx = vld4_u8((const uint8_t *)(drow + (x - dx0)));
                                uint16x8_t or_ = vaddq_u16(sr, vshrq_n_u16(vmulq_u16(vmovl_u8(dpx.val[2]), inv_a), 8));
                                uint16x8_t og_ = vaddq_u16(sg, vshrq_n_u16(vmulq_u16(vmovl_u8(dpx.val[1]), inv_a), 8));
                                uint16x8_t ob_ = vaddq_u16(sb, vshrq_n_u16(vmulq_u16(vmovl_u8(dpx.val[0]), inv_a), 8));
                                uint8x8_t nz = vmovn_u16(vcgtq_u16(a_out, v_z16));
                                dpx.val[2] = vbsl_u8(nz, vqmovn_u16(or_), dpx.val[2]);
                                dpx.val[1] = vbsl_u8(nz, vqmovn_u16(og_), dpx.val[1]);
                                dpx.val[0] = vbsl_u8(nz, vqmovn_u16(ob_), dpx.val[0]);
                                dpx.val[3] = vbsl_u8(nz, v_ff8, dpx.val[3]);
                                vst4_u8((uint8_t *)(drow + (x - dx0)), dpx);
                            }
                        }
#endif
                        for (; x < in_x1; ++x) {
                            int sx0 = (x - ix0) + src_ox;
                            uint32_t p00, p10, p01, p11;
                            if (s0_32) {
                                p00 = s0_32[sx0]; p10 = s0_32[sx0 + 1];
                                p01 = s1_32[sx0]; p11 = s1_32[sx0 + 1];
                            } else {
                                p00 = pal[s0_8[sx0]]; p10 = pal[s0_8[sx0 + 1]];
                                p01 = pal[s1_8[sx0]]; p11 = pal[s1_8[sx0 + 1]];
                            }
                            if (((p00 | p10 | p01 | p11) >> 24) != 0u) {
                                rot_blend_pixel32(&drow[x - dx0], dst_has_alpha, p00, p10, p01, p11, bw00, bw10, bw01, bw11, &cp);
                            }
                        }
                        for (; x < dx1; ++x) {
                            int sx0 = (x - ix0) + src_ox;
                            int sx1 = sx0 + 1;
                            int sx0_ok = (sx0 >= 0 && sx0 < rw);
                            int sx1_ok = (sx1 >= 0 && sx1 < rw);
                            uint32_t p00 = sx0_ok ? (s0_32 ? s0_32[sx0] : pal[s0_8[sx0]]) : 0u;
                            uint32_t p10 = sx1_ok ? (s0_32 ? s0_32[sx1] : pal[s0_8[sx1]]) : 0u;
                            uint32_t p01 = sx0_ok ? (s1_32 ? s1_32[sx0] : pal[s1_8[sx0]]) : 0u;
                            uint32_t p11 = sx1_ok ? (s1_32 ? s1_32[sx1] : pal[s1_8[sx1]]) : 0u;
                            if (((p00 | p10 | p01 | p11) >> 24) != 0u) {
                                rot_blend_pixel32(&drow[x - dx0], dst_has_alpha, p00, p10, p01, p11, bw00, bw10, bw01, bw11, &cp);
                            }
                        }
                    } else {
                        int sy0_ok = (sy0 >= 0 && sy0 < rh);
                        int sy1_ok = (sy1 >= 0 && sy1 < rh);
                        for (int x = dx0; x < dx1; ++x) {
                            int sx0 = (x - ix0) + src_ox;
                            int sx1 = sx0 + 1;
                            int sx0_ok = (sx0 >= 0 && sx0 < rw);
                            int sx1_ok = (sx1 >= 0 && sx1 < rw);
                            uint32_t p00 = (sx0_ok && sy0_ok) ? (bits32 ? bits32[(ry + sy0) * src_stride + (rx + sx0)] : pal[ind[(ry + sy0) * src_stride + (rx + sx0)]]) : 0u;
                            uint32_t p10 = (sx1_ok && sy0_ok) ? (bits32 ? bits32[(ry + sy0) * src_stride + (rx + sx1)] : pal[ind[(ry + sy0) * src_stride + (rx + sx1)]]) : 0u;
                            uint32_t p01 = (sx0_ok && sy1_ok) ? (bits32 ? bits32[(ry + sy1) * src_stride + (rx + sx0)] : pal[ind[(ry + sy1) * src_stride + (rx + sx0)]]) : 0u;
                            uint32_t p11 = (sx1_ok && sy1_ok) ? (bits32 ? bits32[(ry + sy1) * src_stride + (rx + sx1)] : pal[ind[(ry + sy1) * src_stride + (rx + sx1)]]) : 0u;
                            if (((p00 | p10 | p01 | p11) >> 24) != 0u) {
                                rot_blend_pixel32(&drow[x - dx0], dst_has_alpha, p00, p10, p01, p11, bw00, bw10, bw01, bw11, &cp);
                            }
                        }
                    }
                }
            }
        }
        return 1;
    }

    double s = (double)scale;
    double inv_s = 1.0 / s;
    if (!isfinite(inv_s) || fabs(inv_s) > 16384.0) return 0;

    double cs = cos(angle);
    double sn = sin(angle);
    double pivot_x = (double)dst_x + (double)rot_cx;
    double pivot_y = (double)dst_y + (double)rot_cy;

    double min_lx = -(double)rot_cx;
    double min_ly = -(double)rot_cy;
    double max_lx = (double)rw - (double)rot_cx;
    double max_ly = (double)rh - (double)rot_cy;
    double lx_c[4] = { min_lx, max_lx, max_lx, min_lx };
    double ly_c[4] = { min_ly, min_ly, max_ly, max_ly };
    double min_dx = 1e12, min_dy = 1e12, max_dx = -1e12, max_dy = -1e12;
    for (int i = 0; i < 4; ++i) {
        double wx = pivot_x + ( lx_c[i] * cs + ly_c[i] * sn) * s;
        double wy = pivot_y + (-lx_c[i] * sn + ly_c[i] * cs) * s;
        if (wx < min_dx) min_dx = wx;
        if (wx > max_dx) max_dx = wx;
        if (wy < min_dy) min_dy = wy;
        if (wy > max_dy) max_dy = wy;
    }

    int dy0     = (int)floor(min_dy) - 1;
    int dy1     = (int)ceil(max_dy)  + 1;
    int dx0_box = (int)floor(min_dx) - 1;
    int dx1_box = (int)ceil(max_dx)  + 1;
    if (dx0_box < cl_x0) dx0_box = cl_x0;
    if (dx1_box > cl_x1) dx1_box = cl_x1;
    if (dy0 < cl_y0) dy0 = cl_y0;
    if (dy1 > cl_y1) dy1 = cl_y1;

    if (dx0_box < dx1_box && dy0 < dy1) {
        double du_dx_f =  cs * inv_s;
        double dv_dx_f =  sn * inv_s;
        double du_dy_f = -sn * inv_s;
        double dv_dy_f =  cs * inv_s;
        int32_t du_dx = (int32_t)floor(du_dx_f * 65536.0 + 0.5);
        int32_t dv_dx = (int32_t)floor(dv_dx_f * 65536.0 + 0.5);

        int32_t out_u_min = -65535, out_u_max = rw * 65536 - 1;
        int32_t out_v_min = -65535, out_v_max = rh * 65536 - 1;
        int can_fast_interior = (rw >= 2 && rh >= 2);
        int32_t fast_u_max = (rw - 1) * 65536 - 1;
        int32_t fast_v_max = (rh - 1) * 65536 - 1;

        int span_w = dx1_box - dx0_box;
        int fast_white_normal = (cp.is_white && !cp.additive && !dst_has_alpha);
        const uint32_t *src_sub32 = bits32 ? (bits32 + (size_t)ry * (size_t)src_stride + (size_t)rx) : NULL;
        const uint8_t  *src_sub8  = ind    ? (ind    + (size_t)ry * (size_t)src_stride + (size_t)rx) : NULL;

        for (int y = dy0; y < dy1; ++y) {
            double rx_f = (double)dx0_box - pivot_x;
            double ry_f = (double)y       - pivot_y;
            int32_t u_row = (int32_t)floor(((double)rot_cx + du_dx_f * rx_f + du_dy_f * ry_f) * 65536.0 + 0.5);
            int32_t v_row = (int32_t)floor(((double)rot_cy + dv_dx_f * rx_f + dv_dy_f * ry_f) * 65536.0 + 0.5);

            int xs = 0, xe = span_w;
            rot_clip_fp_axis(u_row, du_dx, out_u_min, out_u_max, &xs, &xe);
            rot_clip_fp_axis(v_row, dv_dx, out_v_min, out_v_max, &xs, &xe);
            if (xs >= xe) continue;

            int fxs = xs, fxe = xe;
            if (can_fast_interior) {
                rot_clip_fp_axis(u_row, du_dx, 0, fast_u_max, &fxs, &fxe);
                rot_clip_fp_axis(v_row, dv_dx, 0, fast_v_max, &fxs, &fxe);
            } else {
                fxe = fxs;
            }

            uint32_t *drow = (uint32_t *)(dst_base + (size_t)y * (size_t)dst_pitch) + dx0_box;

            if (fxs < fxe) {
                for (int x = xs; x < fxs; ++x) {
                    int32_t uf = u_row + x * du_dx, vf = v_row + x * dv_dx;
                    int ix = (uf >> 16), iy = (vf >> 16);
                    uint32_t p00 = (ix     >= 0 && ix     < rw && iy     >= 0 && iy     < rh) ? (bits32 ? bits32[(ry + iy    ) * src_stride + (rx + ix    )] : pal[ind[(ry + iy    ) * src_stride + (rx + ix    )]]) : 0u;
                    uint32_t p10 = (ix + 1 >= 0 && ix + 1 < rw && iy     >= 0 && iy     < rh) ? (bits32 ? bits32[(ry + iy    ) * src_stride + (rx + ix + 1)] : pal[ind[(ry + iy    ) * src_stride + (rx + ix + 1)]]) : 0u;
                    uint32_t p01 = (ix     >= 0 && ix     < rw && iy + 1 >= 0 && iy + 1 < rh) ? (bits32 ? bits32[(ry + iy + 1) * src_stride + (rx + ix    )] : pal[ind[(ry + iy + 1) * src_stride + (rx + ix    )]]) : 0u;
                    uint32_t p11 = (ix + 1 >= 0 && ix + 1 < rw && iy + 1 >= 0 && iy + 1 < rh) ? (bits32 ? bits32[(ry + iy + 1) * src_stride + (rx + ix + 1)] : pal[ind[(ry + iy + 1) * src_stride + (rx + ix + 1)]]) : 0u;
                    if (((p00 | p10 | p01 | p11) >> 24) == 0u) continue;
                    int fx = (uf >> 8) & 0xFF, fy = (vf >> 8) & 0xFF;
                    int ifx = 256 - fx, ify = 256 - fy;
                    int bw00 = (ifx * ify) >> 8, bw10 = (fx * ify) >> 8;
                    int bw01 = (ifx * fy)  >> 8, bw11 = 256 - bw00 - bw10 - bw01;
                    rot_blend_pixel32(&drow[x], dst_has_alpha, p00, p10, p01, p11, bw00, bw10, bw01, bw11, &cp);
                }
                int32_t u_fp = u_row + fxs * du_dx;
                int32_t v_fp = v_row + fxs * dv_dx;
                if (fast_white_normal) {
                    int x = fxs;
#if defined(__aarch64__)
                    for (; x + 4 <= fxe; x += 4) {
                        uint32_t p00[4], p10[4], p01[4], p11[4], fx[4], fy[4];
                        uint32_t and_all = 0xFFFFFFFFu, or_all = 0u;
                        for (int k = 0; k < 4; ++k) {
                            int ix = u_fp >> 16, iy = v_fp >> 16;
                            size_t off = (size_t)iy * (size_t)src_stride + (size_t)ix;
                            if (src_sub32) {
                                const uint32_t *sp = src_sub32 + off;
                                p00[k] = sp[0]; p10[k] = sp[1];
                                p01[k] = sp[src_stride]; p11[k] = sp[src_stride + 1];
                            } else {
                                const uint8_t *sp8 = src_sub8 + off;
                                p00[k] = pal[sp8[0]]; p10[k] = pal[sp8[1]];
                                p01[k] = pal[sp8[src_stride]]; p11[k] = pal[sp8[src_stride + 1]];
                            }
                            and_all &= (p00[k] & p10[k] & p01[k] & p11[k]);
                            or_all  |= (p00[k] | p10[k] | p01[k] | p11[k]);
                            fx[k] = (uint32_t)((u_fp >> 8) & 0xFF);
                            fy[k] = (uint32_t)((v_fp >> 8) & 0xFF);
                            u_fp += du_dx;
                            v_fp += dv_dx;
                        }
                        if ((or_all >> 24) == 0u) continue;
                        if (and_all >= 0xFF000000u) {
                            rot_blend_4x_opaque_neon(&drow[x], p00, p10, p01, p11, fx, fy);
                        } else {
                            rot_blend_4x_general_neon(&drow[x], p00, p10, p01, p11, fx, fy, &cp);
                        }
                    }
#endif
                    if (src_sub32) {
                        for (; x < fxe; ++x) {
                            int ix = u_fp >> 16, iy = v_fp >> 16;
                            const uint32_t *sp = src_sub32 + (size_t)iy * (size_t)src_stride + (size_t)ix;
                            rot_blend_fast_pixel32(&drow[x], sp[0], sp[1], sp[src_stride], sp[src_stride + 1],
                                                   (uint32_t)((u_fp >> 8) & 0xFF),
                                                   (uint32_t)((v_fp >> 8) & 0xFF), &cp);
                            u_fp += du_dx;
                            v_fp += dv_dx;
                        }
                    } else {
                        for (; x < fxe; ++x) {
                            int ix = u_fp >> 16, iy = v_fp >> 16;
                            const uint8_t *sp8 = src_sub8 + (size_t)iy * (size_t)src_stride + (size_t)ix;
                            rot_blend_fast_pixel32(&drow[x], pal[sp8[0]], pal[sp8[1]],
                                                   pal[sp8[src_stride]], pal[sp8[src_stride + 1]],
                                                   (uint32_t)((u_fp >> 8) & 0xFF),
                                                   (uint32_t)((v_fp >> 8) & 0xFF), &cp);
                            u_fp += du_dx;
                            v_fp += dv_dx;
                        }
                    }
                } else {
                    int x = fxs;
#if defined(__aarch64__)
                    if (cp.m_r == 0 && cp.m_g == 0 && cp.m_b == 0 && !cp.additive && !dst_has_alpha) {
                        uint32_t ca256 = (uint32_t)cp.ca256;
                        for (; x + 4 <= fxe; x += 4) {
                            uint32_t a00[4], a10[4], a01[4], a11[4], fx[4], fy[4];
                            uint32_t or_a = 0u;
                            for (int k = 0; k < 4; ++k) {
                                int ix = u_fp >> 16, iy = v_fp >> 16;
                                size_t off = (size_t)iy * (size_t)src_stride + (size_t)ix;
                                if (src_sub32) {
                                    const uint32_t *sp = src_sub32 + off;
                                    a00[k] = sp[0] >> 24; a10[k] = sp[1] >> 24;
                                    a01[k] = sp[src_stride] >> 24; a11[k] = sp[src_stride + 1] >> 24;
                                } else {
                                    const uint8_t *sp8 = src_sub8 + off;
                                    a00[k] = pal[sp8[0]] >> 24; a10[k] = pal[sp8[1]] >> 24;
                                    a01[k] = pal[sp8[src_stride]] >> 24; a11[k] = pal[sp8[src_stride + 1]] >> 24;
                                }
                                or_a |= (a00[k] | a10[k] | a01[k] | a11[k]);
                                fx[k] = (uint32_t)((u_fp >> 8) & 0xFF);
                                fy[k] = (uint32_t)((v_fp >> 8) & 0xFF);
                                u_fp += du_dx;
                                v_fp += dv_dx;
                            }
                            if (or_a != 0u) {
                                rot_blend_4x_shadow_neon(&drow[x], a00, a10, a01, a11, fx, fy, ca256);
                            }
                        }
                    } else {
                        for (; x + 4 <= fxe; x += 4) {
                            uint32_t p00[4], p10[4], p01[4], p11[4], fx[4], fy[4];
                            uint32_t or_all = 0u;
                            for (int k = 0; k < 4; ++k) {
                                int ix = u_fp >> 16, iy = v_fp >> 16;
                                size_t off = (size_t)iy * (size_t)src_stride + (size_t)ix;
                                if (src_sub32) {
                                    const uint32_t *sp = src_sub32 + off;
                                    p00[k] = sp[0]; p10[k] = sp[1];
                                    p01[k] = sp[src_stride]; p11[k] = sp[src_stride + 1];
                                } else {
                                    const uint8_t *sp8 = src_sub8 + off;
                                    p00[k] = pal[sp8[0]]; p10[k] = pal[sp8[1]];
                                    p01[k] = pal[sp8[src_stride]]; p11[k] = pal[sp8[src_stride + 1]];
                                }
                                or_all |= (p00[k] | p10[k] | p01[k] | p11[k]);
                                fx[k] = (uint32_t)((u_fp >> 8) & 0xFF);
                                fy[k] = (uint32_t)((v_fp >> 8) & 0xFF);
                                u_fp += du_dx;
                                v_fp += dv_dx;
                            }
                            if ((or_all >> 24) == 0u) continue;
                            if (!dst_has_alpha) {
                                rot_blend_4x_general_neon(&drow[x], p00, p10, p01, p11, fx, fy, &cp);
                            } else {
                                for (int k = 0; k < 4; ++k) {
                                    uint32_t q00 = p00[k], q10 = p10[k], q01 = p01[k], q11 = p11[k];
                                    if (((q00 | q10 | q01 | q11) >> 24) != 0u) {
                                        int ifx = 256 - (int)fx[k], ify = 256 - (int)fy[k];
                                        int bw00 = (ifx * ify) >> 8, bw10 = ((int)fx[k] * ify) >> 8;
                                        int bw01 = (ifx * (int)fy[k]) >> 8, bw11 = 256 - bw00 - bw10 - bw01;
                                        rot_blend_pixel32(&drow[x + k], dst_has_alpha, q00, q10, q01, q11, bw00, bw10, bw01, bw11, &cp);
                                    }
                                }
                            }
                        }
                    }
#endif
                    for (; x < fxe; ++x) {
                        int ix = u_fp >> 16, iy = v_fp >> 16;
                        size_t idx = (size_t)(ry + iy) * (size_t)src_stride + (size_t)(rx + ix);
                        uint32_t p00, p10, p01, p11;
                        if (bits32) {
                            p00 = bits32[idx]; p10 = bits32[idx + 1];
                            p01 = bits32[idx + src_stride]; p11 = bits32[idx + src_stride + 1];
                        } else {
                            p00 = pal[ind[idx]]; p10 = pal[ind[idx + 1]];
                            p01 = pal[ind[idx + src_stride]]; p11 = pal[ind[idx + src_stride + 1]];
                        }
                        if (((p00 | p10 | p01 | p11) >> 24) != 0u) {
                            int fx = (u_fp >> 8) & 0xFF, fy = (v_fp >> 8) & 0xFF;
                            int ifx = 256 - fx, ify = 256 - fy;
                            int bw00 = (ifx * ify) >> 8, bw10 = (fx * ify) >> 8;
                            int bw01 = (ifx * fy)  >> 8, bw11 = 256 - bw00 - bw10 - bw01;
                            rot_blend_pixel32(&drow[x], dst_has_alpha, p00, p10, p01, p11, bw00, bw10, bw01, bw11, &cp);
                        }
                        u_fp += du_dx;
                        v_fp += dv_dx;
                    }
                }
                for (int x = fxe; x < xe; ++x) {
                    int32_t uf = u_row + x * du_dx, vf = v_row + x * dv_dx;
                    int ix = (uf >> 16), iy = (vf >> 16);
                    uint32_t p00 = (ix     >= 0 && ix     < rw && iy     >= 0 && iy     < rh) ? (bits32 ? bits32[(ry + iy    ) * src_stride + (rx + ix    )] : pal[ind[(ry + iy    ) * src_stride + (rx + ix    )]]) : 0u;
                    uint32_t p10 = (ix + 1 >= 0 && ix + 1 < rw && iy     >= 0 && iy     < rh) ? (bits32 ? bits32[(ry + iy    ) * src_stride + (rx + ix + 1)] : pal[ind[(ry + iy    ) * src_stride + (rx + ix + 1)]]) : 0u;
                    uint32_t p01 = (ix     >= 0 && ix     < rw && iy + 1 >= 0 && iy + 1 < rh) ? (bits32 ? bits32[(ry + iy + 1) * src_stride + (rx + ix    )] : pal[ind[(ry + iy + 1) * src_stride + (rx + ix    )]]) : 0u;
                    uint32_t p11 = (ix + 1 >= 0 && ix + 1 < rw && iy + 1 >= 0 && iy + 1 < rh) ? (bits32 ? bits32[(ry + iy + 1) * src_stride + (rx + ix + 1)] : pal[ind[(ry + iy + 1) * src_stride + (rx + ix + 1)]]) : 0u;
                    if (((p00 | p10 | p01 | p11) >> 24) == 0u) continue;
                    int fx = (uf >> 8) & 0xFF, fy = (vf >> 8) & 0xFF;
                    int ifx = 256 - fx, ify = 256 - fy;
                    int bw00 = (ifx * ify) >> 8, bw10 = (fx * ify) >> 8;
                    int bw01 = (ifx * fy)  >> 8, bw11 = 256 - bw00 - bw10 - bw01;
                    rot_blend_pixel32(&drow[x], dst_has_alpha, p00, p10, p01, p11, bw00, bw10, bw01, bw11, &cp);
                }
            } else {
                for (int x = xs; x < xe; ++x) {
                    int32_t uf = u_row + x * du_dx, vf = v_row + x * dv_dx;
                    int ix = (uf >> 16), iy = (vf >> 16);
                    uint32_t p00 = (ix     >= 0 && ix     < rw && iy     >= 0 && iy     < rh) ? (bits32 ? bits32[(ry + iy    ) * src_stride + (rx + ix    )] : pal[ind[(ry + iy    ) * src_stride + (rx + ix    )]]) : 0u;
                    uint32_t p10 = (ix + 1 >= 0 && ix + 1 < rw && iy     >= 0 && iy     < rh) ? (bits32 ? bits32[(ry + iy    ) * src_stride + (rx + ix + 1)] : pal[ind[(ry + iy    ) * src_stride + (rx + ix + 1)]]) : 0u;
                    uint32_t p01 = (ix     >= 0 && ix     < rw && iy + 1 >= 0 && iy + 1 < rh) ? (bits32 ? bits32[(ry + iy + 1) * src_stride + (rx + ix    )] : pal[ind[(ry + iy + 1) * src_stride + (rx + ix    )]]) : 0u;
                    uint32_t p11 = (ix + 1 >= 0 && ix + 1 < rw && iy + 1 >= 0 && iy + 1 < rh) ? (bits32 ? bits32[(ry + iy + 1) * src_stride + (rx + ix + 1)] : pal[ind[(ry + iy + 1) * src_stride + (rx + ix + 1)]]) : 0u;
                    if (((p00 | p10 | p01 | p11) >> 24) == 0u) continue;
                    int fx = (uf >> 8) & 0xFF, fy = (vf >> 8) & 0xFF;
                    int ifx = 256 - fx, ify = 256 - fy;
                    int bw00 = (ifx * ify) >> 8, bw10 = (fx * ify) >> 8;
                    int bw01 = (ifx * fy)  >> 8, bw11 = 256 - bw00 - bw10 - bw01;
                    rot_blend_pixel32(&drow[x], dst_has_alpha, p00, p10, p01, p11, bw00, bw10, bw01, bw11, &cp);
                }
            }
        }
    }
    return 1;
}

static void blt_rotated_common(ZcCpu *c, int dst_is_dd, uint32_t expected_eip,
                               int check_patch_va, uint32_t fallback_eip) {
    if (__builtin_expect(c->eip != expected_eip || !c->shim ||
                         (check_patch_va && zc_arena_is_va_patched(c->arena, expected_eip)), 0)) {
        BLIT_STAT(g_rot_fb);
        zc_call_va_bypass_hook(c, fallback_eip);
        return;
    }

    uint32_t dst_va       = c->ecx;
    uint32_t src_va       = zc_rd32(c->mem, c->esp + 4u);
    uint32_t dst_x_bits   = zc_rd32(c->mem, c->esp + 8u);
    uint32_t dst_y_bits   = zc_rd32(c->mem, c->esp + 12u);
    uint32_t src_rect_va  = zc_rd32(c->mem, c->esp + 16u);
    uint32_t clip_rect_va = zc_rd32(c->mem, c->esp + 20u);
    uint32_t color_va     = zc_rd32(c->mem, c->esp + 24u);
    int32_t  draw_mode    = (int32_t)zc_rd32(c->mem, c->esp + 28u);
    double   angle = 0.0;
    memcpy(&angle, c->mem + c->esp + 32u, 8);
    int32_t  rot_cx = 0, rot_cy = 0;
    if (g_is_vc80) {
        float fcx = 0.0f, fcy = 0.0f;
        memcpy(&fcx, c->mem + c->esp + 40u, 4);
        memcpy(&fcy, c->mem + c->esp + 44u, 4);
        rot_cx = (int32_t)lroundf(fcx);
        rot_cy = (int32_t)lroundf(fcy);
    } else {
        rot_cx = (int32_t)zc_rd32(c->mem, c->esp + 40u);
        rot_cy = (int32_t)zc_rd32(c->mem, c->esp + 44u);
    }

    float dst_x = 0.0f, dst_y = 0.0f;
    memcpy(&dst_x, &dst_x_bits, 4);
    memcpy(&dst_y, &dst_y_bits, 4);

    if (!guest_range_ok(c, src_rect_va, 16u) ||
        (clip_rect_va != 0u && !guest_range_ok(c, clip_rect_va, 16u)) ||
        (color_va != 0u && !guest_range_ok(c, color_va, 16u))) {
        BLIT_STAT(g_rot_fb);
        zc_call_va_bypass_hook(c, fallback_eip);
        return;
    }

    int32_t rx = (int32_t)zc_rd32(c->mem, src_rect_va + 0u);
    int32_t ry = (int32_t)zc_rd32(c->mem, src_rect_va + 4u);
    int32_t rw = (int32_t)zc_rd32(c->mem, src_rect_va + 8u);
    int32_t rh = (int32_t)zc_rd32(c->mem, src_rect_va + 12u);

    int32_t clip_buf[4];
    const int32_t *clip_ptr = NULL;
    if (clip_rect_va != 0u) {
        clip_buf[0] = (int32_t)zc_rd32(c->mem, clip_rect_va + 0u);
        clip_buf[1] = (int32_t)zc_rd32(c->mem, clip_rect_va + 4u);
        clip_buf[2] = (int32_t)zc_rd32(c->mem, clip_rect_va + 8u);
        clip_buf[3] = (int32_t)zc_rd32(c->mem, clip_rect_va + 12u);
        clip_ptr = clip_buf;
    }

    RotColorPrep cp;
    if (color_va != 0u) {
        cp.cr = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 0u));
        cp.cg = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 4u));
        cp.cb = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 8u));
        cp.ca = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 12u));
    } else {
        cp.cr = cp.cg = cp.cb = cp.ca = 255;
    }
    cp.additive = (draw_mode == 1) ? 1 : 0;
    cp.is_white = (cp.cr == 255 && cp.cg == 255 && cp.cb == 255 && cp.ca == 255);
    cp.ca256 = cp.ca + (cp.ca >> 7);
    cp.m_r   = ((cp.cr + (cp.cr >> 7)) * cp.ca256) >> 8;
    cp.m_g   = ((cp.cg + (cp.cg >> 7)) * cp.ca256) >> 8;
    cp.m_b   = ((cp.cb + (cp.cb >> 7)) * cp.ca256) >> 8;

    if (!blt_rotated_scaled_exec(c, dst_is_dd, dst_va, src_va, dst_x, dst_y,
                                 rx, ry, rw, rh, clip_ptr, &cp,
                                 angle, rot_cx, rot_cy, 1.0f, draw_mode, 0)) {
        BLIT_STAT(g_rot_fb);
        zc_call_va_bypass_hook(c, fallback_eip);
        return;
    }

    uint32_t ret_eip = zc_rd32(c->mem, c->esp);
    c->esp += 0x30u; /* __thiscall: ret_eip + 11 DWORD args */
    c->eip = ret_eip;
}

static uint32_t read_e9_target(const ZcMemArena *arena, uint32_t patch_va) {
    if (!arena || !arena->base || !zc_arena_is_va_committed(arena, patch_va + 4u)) return 0;
    if (arena->base[patch_va] != 0xE9u) return 0;
    int32_t rel = 0;
    memcpy(&rel, arena->base + patch_va + 1u, 4);
    return (uint32_t)((int32_t)patch_va + 5 + rel);
}

static void hook_DDImage_BltRotated(ZcCpu *c) {
    if (g_zeo_dd_rot_va != 0u && zc_arena_is_va_patched(c->arena, g_syms.va_dd_blt_rotated) &&
        read_e9_target(c->arena, g_syms.va_dd_blt_rotated) == g_zeo_dd_rot_va) {
        blt_rotated_common(c, 1, g_syms.va_dd_blt_rotated, 0, g_zeo_dd_rot_va);
        return;
    }
    blt_rotated_common(c, 1, g_syms.va_dd_blt_rotated, 1, g_syms.va_dd_blt_rotated);
}

static void hook_MemoryImage_BltRotated(ZcCpu *c) {
    if (g_zeo_mem_rot_va != 0u && zc_arena_is_va_patched(c->arena, g_syms.va_mem_blt_rotated) &&
        read_e9_target(c->arena, g_syms.va_mem_blt_rotated) == g_zeo_mem_rot_va) {
        blt_rotated_common(c, 0, g_syms.va_mem_blt_rotated, 0, g_zeo_mem_rot_va);
        return;
    }
    blt_rotated_common(c, 0, g_syms.va_mem_blt_rotated, 1, g_syms.va_mem_blt_rotated);
}

static void hook_zeo_DDImage_BltRotated(ZcCpu *c) {
    blt_rotated_common(c, 1, g_zeo_dd_rot_va, 0, g_zeo_dd_rot_va);
}

static void hook_zeo_MemoryImage_BltRotated(ZcCpu *c) {
    blt_rotated_common(c, 0, g_zeo_mem_rot_va, 0, g_zeo_mem_rot_va);
}

static uint32_t guest_call_stdcall_or_thiscall(ZcCpu *c, uint32_t target_va,
                                               int has_ecx, uint32_t ecx_val,
                                               int argc, const uint32_t *argv);

static void gun_draw_scaled_exec(ZcCpu *c, uint32_t expected_eip,
                                 int check_patch_va, uint32_t fallback_eip) {
    if (__builtin_expect(c->eip != expected_eip || !c->shim ||
                         (check_patch_va && zc_arena_is_va_patched(c->arena, expected_eip)), 0)) {
        zc_call_va_bypass_hook(c, fallback_eip);
        return;
    }

    uint32_t gun_va  = c->ecx;
    uint32_t g_va    = zc_rd32(c->mem, c->esp + 4u);
    uint32_t sc_bits = zc_rd32(c->mem, c->esp + 8u);
    float scale = 1.0f;
    memcpy(&scale, &sc_bits, 4);

    if (!guest_range_ok(c, gun_va, 0x58u) || !guest_range_ok(c, g_va, ZC_MIN_GFX_SIZE) ||
        scale <= 0.001f || !isfinite((double)scale)) {
        c->ecx = gun_va;
        zc_call_va_bypass_hook(c, fallback_eip);
        return;
    }

    uint32_t baked_img_va = zc_rd32(c->mem, gun_va + 0x4Cu);
    uint32_t dst_img_va   = zc_rd32(c->mem, g_va + 0x04u);
    if (!baked_img_va || !dst_img_va ||
        !guest_range_ok(c, baked_img_va, ZC_MIN_MEM_IMAGE_SIZE) ||
        !guest_range_ok(c, dst_img_va, ZC_MIN_MEM_IMAGE_SIZE)) {
        c->ecx = gun_va;
        zc_call_va_bypass_hook(c, fallback_eip);
        return;
    }

    float cur_angle = 0.0f, baked_angle = 0.0f;
    memcpy(&cur_angle,   c->mem + gun_va + 0x04u, 4);
    memcpy(&baked_angle, c->mem + gun_va + 0x50u, 4);

    int32_t sw = (int32_t)zc_rd32(c->mem, baked_img_va + ZC_OFF_IM_W);
    int32_t sh = (int32_t)zc_rd32(c->mem, baked_img_va + ZC_OFF_IM_H);
    if (sw <= 0 || sh <= 0) {
        c->ecx = gun_va;
        zc_call_va_bypass_hook(c, fallback_eip);
        return;
    }

    int32_t trans_x = 0, trans_y = 0;
    read_gfx_trans_xy(c, g_va, &trans_x, &trans_y);
    int32_t gun_x   = (int32_t)zc_rd32(c->mem, gun_va + 0x08u);
    int32_t gun_y   = (int32_t)zc_rd32(c->mem, gun_va + 0x0Cu);
    int32_t clip_rect[4] = {
        (int32_t)zc_rd32(c->mem, g_va + ZC_OFF_GFX_CLIP + 0u),
        (int32_t)zc_rd32(c->mem, g_va + ZC_OFF_GFX_CLIP + 4u),
        (int32_t)zc_rd32(c->mem, g_va + ZC_OFF_GFX_CLIP + 8u),
        (int32_t)zc_rd32(c->mem, g_va + ZC_OFF_GFX_CLIP + 12u)
    };

    int cx = sw / 2;
    int cy = sh / 2;
    float px = (float)(trans_x + gun_x - cx);
    float py = (float)(trans_y + gun_y - cy);
    double rot = (double)(cur_angle - baked_angle);
    int dst_is_dd = (zc_rd32(c->mem, dst_img_va) == g_syms.va_dd_img_vt) ? 1 : 0;

    int visual3d = 1;
    if (g_zeo_v3d_var_va != 0u && guest_range_ok(c, g_zeo_v3d_var_va, 4u)) {
        visual3d = (zc_rd32(c->mem, g_zeo_v3d_var_va) != 0u) ? 1 : 0;
    } else if (g_zeo_is_v3d_fn_va != 0u) {
        visual3d = (guest_call_stdcall_or_thiscall(c, g_zeo_is_v3d_fn_va, 0, 0, 0, NULL) != 0u) ? 1 : 0;
    }

    if (visual3d) {
        RotColorPrep shadow_cp;
        shadow_cp.cr = 0; shadow_cp.cg = 0; shadow_cp.cb = 0; shadow_cp.ca = 0x60;
        shadow_cp.additive = 0;
        shadow_cp.is_white = 0;
        shadow_cp.ca256 = 0x60;
        shadow_cp.m_r = 0; shadow_cp.m_g = 0; shadow_cp.m_b = 0;
        float sh_x = px - (scale - 1.0f) * 50.0f;
        float sh_y = py + (scale - 1.0f) * 100.0f;
        if (!blt_rotated_scaled_exec(c, dst_is_dd, dst_img_va, baked_img_va,
                                     sh_x, sh_y, 0, 0, sw, sh, clip_rect,
                                     &shadow_cp, rot, cx, cy, scale, 0, 1)) {
            c->ecx = gun_va;
            zc_call_va_bypass_hook(c, fallback_eip);
            return;
        }
    }

    RotColorPrep white_cp;
    white_cp.cr = 255; white_cp.cg = 255; white_cp.cb = 255; white_cp.ca = 255;
    white_cp.additive = 0;
    white_cp.is_white = 1;
    white_cp.ca256 = 256;
    white_cp.m_r = 256; white_cp.m_g = 256; white_cp.m_b = 256;
    if (!blt_rotated_scaled_exec(c, dst_is_dd, dst_img_va, baked_img_va,
                                 px, py, 0, 0, sw, sh, clip_rect,
                                 &white_cp, rot, cx, cy, scale, 0, 1)) {
        c->ecx = gun_va;
        zc_call_va_bypass_hook(c, fallback_eip);
        return;
    }

    BLIT_STAT(g_gun_scaled_fast);
    uint32_t ret_eip = zc_rd32(c->mem, c->esp);
    c->esp += 12u; /* __thiscall: ret_eip + 2 DWORD args */
    c->eip = ret_eip;
}

static void hook_Gun_DrawScaled(ZcCpu *c) {
    if (g_zeo_gun_scaled_va != 0u && zc_arena_is_va_patched(c->arena, g_syms.va_gun_draw_scaled) &&
        read_e9_target(c->arena, g_syms.va_gun_draw_scaled) == g_zeo_gun_scaled_va) {
        gun_draw_scaled_exec(c, g_syms.va_gun_draw_scaled, 0, g_zeo_gun_scaled_va);
        return;
    }
    gun_draw_scaled_exec(c, g_syms.va_gun_draw_scaled, 1, g_syms.va_gun_draw_scaled);
}

static void hook_zeo_Gun_DrawScaled(ZcCpu *c) {
    gun_draw_scaled_exec(c, g_zeo_gun_scaled_va, 0, g_zeo_gun_scaled_va);
}

static void hook_DDInterface_DrawCursorTo(ZcCpu *c) {
    if (c->shim && c->eip == g_syms.va_dd_draw_cursor_to &&
        __atomic_load_n(&c->shim->hw_pointer_active, __ATOMIC_RELAXED) != 0) {
        uint32_t ret_eip = zc_rd32(c->mem, c->esp);
        c->esp += 12u; /* __thiscall: ret_eip + 2 DWORD args */
        c->eip = ret_eip;
        return;
    }
    zc_call_va_bypass_hook(c, g_syms.va_dd_draw_cursor_to);
}

static void hook_DDInterface_SetCursorImage(ZcCpu *c) {
    uint32_t img_va = (c->eip == g_syms.va_dd_set_cursor_img && guest_range_ok(c, c->esp, 8u))
                          ? zc_rd32(c->mem, c->esp + 4u)
                          : 0u;
    zc_call_va_bypass_hook(c, g_syms.va_dd_set_cursor_img);
    if (!c->shim || c->stop_flag || c->fault_code) return;

    if (img_va == 0u) {
        zc_win32_native_set_custom_cursor(c->shim, NULL, 0, 0, 0, 0);
        return;
    }
    if (!guest_range_ok(c, img_va, ZC_MIN_MEM_IMAGE_SIZE)) return;

    uint32_t vt = zc_rd32(c->mem, img_va);
    if (vt != g_syms.va_mem_img_vt && vt != g_syms.va_dd_img_vt) return;

    int32_t w = (int32_t)zc_rd32(c->mem, img_va + ZC_OFF_IM_W);
    int32_t h = (int32_t)zc_rd32(c->mem, img_va + ZC_OFF_IM_H);
    if (w <= 0 || h <= 0 || w > 128 || h > 128) return;

    uint32_t bits_va = zc_rd32(c->mem, img_va + ZC_OFF_IM_BITS);
    uint32_t pal_va  = zc_rd32(c->mem, img_va + ZC_OFF_IM_CTAB);
    uint32_t idx_va  = zc_rd32(c->mem, img_va + ZC_OFF_IM_CIND);
    uint8_t has_trans = c->mem[img_va + ZC_OFF_IM_TRANS];
    uint8_t has_alpha = c->mem[img_va + ZC_OFF_IM_ALPHA];

    uint32_t tmp[128 * 128];
    uint32_t total = (uint32_t)w * (uint32_t)h;
    int copied = 0;

    if (idx_va && pal_va && guest_range_ok(c, pal_va, 1024u) && guest_range_ok(c, idx_va, total)) {
        const uint32_t *pal = (const uint32_t *)(c->mem + pal_va);
        const uint8_t  *ind = c->mem + idx_va;
        for (uint32_t i = 0; i < total; ++i) {
            uint32_t px = pal[ind[i]];
            if (!has_trans && !has_alpha) px |= 0xFF000000u;
            tmp[i] = px;
        }
        copied = 1;
    } else if (bits_va && guest_range_ok(c, bits_va, total * 4u)) {
        const uint32_t *src = (const uint32_t *)(c->mem + bits_va);
        for (uint32_t i = 0; i < total; ++i) {
            uint32_t px = src[i];
            if (!has_trans && !has_alpha) px |= 0xFF000000u;
            tmp[i] = px;
        }
        copied = 1;
    } else if (vt == g_syms.va_dd_img_vt && guest_range_ok(c, img_va, ZC_MIN_DD_IMAGE_SIZE)) {
        uint32_t surf_obj_va = zc_rd32(c->mem, img_va + ZC_OFF_DD_SURF);
        const ZcNativeDdSurface *sf = find_dd_surface(c->shim, surf_obj_va);
        if (sf && sf->pixels_va && sf->width >= (uint32_t)w && sf->height >= (uint32_t)h &&
            guest_range_ok(c, sf->pixels_va, sf->pitch * (uint32_t)h)) {
            const uint8_t *base = c->mem + sf->pixels_va;
            for (int32_t y = 0; y < h; ++y) {
                const uint32_t *row = (const uint32_t *)(base + (size_t)y * sf->pitch);
                for (int32_t x = 0; x < w; ++x) {
                    tmp[(uint32_t)y * (uint32_t)w + (uint32_t)x] = row[x] | 0xFF000000u;
                }
            }
            copied = 1;
        }
    }

    if (copied) {
        zc_win32_native_set_custom_cursor(c->shim, tmp, w, h, w / 2, h / 2);
    }
}

/* =========================================================================
 * Step 4B: Native ARM64 StretchBlt (DDImage::StretchBlt & MemoryImage::StretchBlt)
 * ========================================================================= */

static void stretch_blt_common(ZcCpu *c, int dst_is_dd, uint32_t expected_eip,
                               int check_patched, uint32_t fallback_va) {
    if (__builtin_expect((check_patched && zc_arena_is_va_patched(c->arena, expected_eip)) ||
                         c->eip != expected_eip || !c->shim, 0)) {
        zc_call_va_bypass_hook(c, fallback_va);
        return;
    }

    uint32_t dst_va      = c->ecx;
    uint32_t src_va      = zc_rd32(c->mem, c->esp + 4u);
    uint32_t dst_rect_va = zc_rd32(c->mem, c->esp + 8u);
    uint32_t src_rect_va = zc_rd32(c->mem, c->esp + 12u); /* VC70: FRect double[4], VC80: Rect int[4] */
    uint32_t clip_rect_va = g_is_vc80 ? zc_rd32(c->mem, c->esp + 16u) : 0u;
    uint32_t color_va    = zc_rd32(c->mem, c->esp + (g_is_vc80 ? 20u : 16u));
    int32_t  draw_mode   = (int32_t)zc_rd32(c->mem, c->esp + (g_is_vc80 ? 24u : 20u));
    uint8_t  fast_stretch = zc_rd8(c->mem, c->esp + (g_is_vc80 ? 28u : 24u));

    if (!guest_range_ok(c, dst_va, dst_is_dd ? ZC_MIN_DD_IMAGE_SIZE : ZC_MIN_MEM_IMAGE_SIZE) ||
        !guest_range_ok(c, src_va, ZC_MIN_MEM_IMAGE_SIZE) ||
        !guest_range_ok(c, dst_rect_va, 16u) ||
        !guest_range_ok(c, src_rect_va, g_is_vc80 ? 16u : 32u) ||
        (clip_rect_va != 0u && !guest_range_ok(c, clip_rect_va, 16u)) ||
        (color_va != 0u && !guest_range_ok(c, color_va, 16u)) ||
        (draw_mode != 0 && draw_mode != 1)) {
        zc_call_va_bypass_hook(c, fallback_va);
        return;
    }

    uint32_t src_vt = zc_rd32(c->mem, src_va);
    if (src_vt != g_syms.va_mem_img_vt && src_vt != g_syms.va_dd_img_vt) {
        zc_call_va_bypass_hook(c, fallback_va);
        return;
    }

    uint8_t *dst_obj = c->mem + dst_va;
    uint8_t *src_obj = c->mem + src_va;
    if (src_obj[ZC_OFF_IM_VOLATILE] != 0u) {
        zc_call_va_bypass_hook(c, fallback_va);
        return;
    }

    uint8_t *dst_base = NULL;
    int32_t dst_pitch = 0, dst_w = 0, dst_h = 0, dst_has_alpha = 0;
    if (dst_is_dd) {
        if (dst_obj[ZC_OFF_DD_NOLOCK] != 0u) {
            zc_call_va_bypass_hook(c, fallback_va);
            return;
        }
        uint32_t surf_obj_va = zc_rd32(dst_obj, ZC_OFF_DD_SURF);
        int32_t  lock_count  = (int32_t)zc_rd32(dst_obj, ZC_OFF_DD_LOCKCNT);
        uint32_t dst_bpp     = zc_rd32(dst_obj, ZC_OFF_DD_BPP);
        uint32_t rmask       = zc_rd32(dst_obj, ZC_OFF_DD_RMASK);
        uint32_t gmask       = zc_rd32(dst_obj, ZC_OFF_DD_GMASK);
        uint32_t bmask       = zc_rd32(dst_obj, ZC_OFF_DD_BMASK);
        if (!surf_obj_va || dst_bpp != 32u ||
            rmask != 0x00FF0000u || gmask != 0x0000FF00u || bmask != 0x000000FFu) {
            zc_call_va_bypass_hook(c, fallback_va);
            return;
        }
        const ZcNativeDdSurface *dst_sf = find_dd_surface(c->shim, surf_obj_va);
        if (!dst_sf || !dst_sf->pixels_va ||
            (lock_count <= 0 && (dst_sf->is_primary)) ||
            !guest_range_ok(c, dst_sf->pixels_va, dst_sf->pitch * dst_sf->height)) {
            zc_call_va_bypass_hook(c, fallback_va);
            return;
        }
        dst_base = c->mem + dst_sf->pixels_va;
        dst_pitch = (int32_t)dst_sf->pitch;
        dst_w = (int32_t)dst_sf->width;
        dst_h = (int32_t)dst_sf->height;
        dst_has_alpha = 0;
    } else {
        uint32_t dst_vt = zc_rd32(dst_obj, 0u);
        if (dst_vt != g_syms.va_mem_img_vt && dst_vt != g_syms.va_dd_img_vt) {
            zc_call_va_bypass_hook(c, fallback_va);
            return;
        }
        uint32_t dst_bits_va = zc_rd32(dst_obj, ZC_OFF_IM_BITS);
        uint32_t dst_ctab_va = zc_rd32(dst_obj, ZC_OFF_IM_CTAB);
        if (!dst_bits_va && dst_vt == g_syms.va_dd_img_vt && guest_range_ok(c, dst_va, ZC_MIN_DD_IMAGE_SIZE)) {
            if (dst_obj[ZC_OFF_DD_NOLOCK] != 0u) {
                zc_call_va_bypass_hook(c, fallback_va);
                return;
            }
            uint32_t surf_obj_va = zc_rd32(dst_obj, ZC_OFF_DD_SURF);
            int32_t  lock_count  = (int32_t)zc_rd32(dst_obj, ZC_OFF_DD_LOCKCNT);
            uint32_t dst_bpp     = zc_rd32(dst_obj, ZC_OFF_DD_BPP);
            uint32_t rmask       = zc_rd32(dst_obj, ZC_OFF_DD_RMASK);
            uint32_t gmask       = zc_rd32(dst_obj, ZC_OFF_DD_GMASK);
            uint32_t bmask       = zc_rd32(dst_obj, ZC_OFF_DD_BMASK);
            if (!surf_obj_va || dst_bpp != 32u ||
                rmask != 0x00FF0000u || gmask != 0x0000FF00u || bmask != 0x000000FFu) {
                zc_call_va_bypass_hook(c, fallback_va);
                return;
            }
            const ZcNativeDdSurface *dst_sf = find_dd_surface(c->shim, surf_obj_va);
            if (!dst_sf || !dst_sf->pixels_va ||
                (lock_count <= 0 && (dst_sf->is_primary)) ||
                !guest_range_ok(c, dst_sf->pixels_va, dst_sf->pitch * dst_sf->height)) {
                zc_call_va_bypass_hook(c, fallback_va);
                return;
            }
            dst_base = c->mem + dst_sf->pixels_va;
            dst_pitch = (int32_t)dst_sf->pitch;
            dst_w = (int32_t)dst_sf->width;
            dst_h = (int32_t)dst_sf->height;
            dst_has_alpha = 0;
        } else {
            dst_w = (int32_t)zc_rd32(dst_obj, ZC_OFF_IM_W);
            dst_h = (int32_t)zc_rd32(dst_obj, ZC_OFF_IM_H);
            if (!dst_bits_va || dst_ctab_va != 0u || dst_w <= 0 || dst_h <= 0 ||
                (uint64_t)dst_w * (uint64_t)dst_h * 4ULL > (1ULL << 29) ||
                !guest_range_ok(c, dst_bits_va, (uint32_t)((uint64_t)dst_w * (uint64_t)dst_h * 4ULL))) {
                zc_call_va_bypass_hook(c, fallback_va);
                return;
            }
            dst_base = c->mem + dst_bits_va;
            dst_pitch = dst_w * 4;
            dst_has_alpha = (dst_obj[ZC_OFF_IM_ALPHA] != 0u) ? 1 : 0;
            mark_mem_image_dirty(dst_obj);
        }
    }

    int32_t src_w = (int32_t)zc_rd32(src_obj, ZC_OFF_IM_W);
    int32_t src_h = (int32_t)zc_rd32(src_obj, ZC_OFF_IM_H);
    uint32_t src_bits_va = zc_rd32(src_obj, ZC_OFF_IM_BITS);
    uint32_t src_ctab_va = zc_rd32(src_obj, ZC_OFF_IM_CTAB);
    uint32_t src_ind_va  = zc_rd32(src_obj, ZC_OFF_IM_CIND);
    int is_pal8 = (src_bits_va == 0u && src_ctab_va != 0u && src_ind_va != 0u);
    const ZcNativeDdSurface *dd_src_sf = (!is_pal8 && !src_bits_va)
        ? resolve_dd_src_surface(c, src_va, src_vt, src_w, src_h)
        : NULL;
    if (src_w <= 0 || src_h <= 0 ||
        (uint64_t)src_w * (uint64_t)src_h * 4ULL > (1ULL << 29) ||
        (!is_pal8 && !dd_src_sf && (!src_bits_va || src_ctab_va != 0u ||
                      !guest_range_ok(c, src_bits_va, (uint32_t)((uint64_t)src_w * (uint64_t)src_h * 4ULL)))) ||
        (is_pal8 && (!guest_range_ok(c, src_ctab_va, 256u * 4u) ||
                     !guest_range_ok(c, src_ind_va, (uint32_t)((uint64_t)src_w * (uint64_t)src_h))))) {
        zc_call_va_bypass_hook(c, fallback_va);
        return;
    }

    if (!dd_src_sf && src_obj[ZC_OFF_IM_DIRTY] != 0u) {
        if (is_pal8) {
            zc_call_va_bypass_hook(c, fallback_va);
            return;
        }
        commit_bits_fast(c, src_va);
    }
    uint32_t active_src_va = dd_src_sf ? dd_src_sf->pixels_va : src_bits_va;
    int32_t  src_stride    = dd_src_sf ? (int32_t)(dd_src_sf->pitch >> 2) : src_w;
    mark_src_image_drawn(src_obj);

    if (dst_is_dd) BLIT_STAT(g_str_dd_fast);
    else           BLIT_STAT(g_str_mem_fast);

    int32_t dx0 = (int32_t)zc_rd32(c->mem, dst_rect_va + 0u);
    int32_t dy0 = (int32_t)zc_rd32(c->mem, dst_rect_va + 4u);
    int32_t drw = (int32_t)zc_rd32(c->mem, dst_rect_va + 8u);
    int32_t drh = (int32_t)zc_rd32(c->mem, dst_rect_va + 12u);

    double dsx = 0.0, dsy = 0.0, dsw = 0.0, dsh = 0.0;
    if (g_is_vc80) {
        int32_t isx = (int32_t)zc_rd32(c->mem, src_rect_va + 0u);
        int32_t isy = (int32_t)zc_rd32(c->mem, src_rect_va + 4u);
        int32_t isw = (int32_t)zc_rd32(c->mem, src_rect_va + 8u);
        int32_t ish = (int32_t)zc_rd32(c->mem, src_rect_va + 12u);
        dsx = (double)isx;
        dsy = (double)isy;
        dsw = (double)isw;
        dsh = (double)ish;
        if (drw > 0 && drh > 0 && isw > 0 && ish > 0 && clip_rect_va != 0u) {
            int32_t clx = (int32_t)zc_rd32(c->mem, clip_rect_va + 0u);
            int32_t cly = (int32_t)zc_rd32(c->mem, clip_rect_va + 4u);
            int32_t clw = (int32_t)zc_rd32(c->mem, clip_rect_va + 8u);
            int32_t clh = (int32_t)zc_rd32(c->mem, clip_rect_va + 12u);
            int32_t clx1 = clx + clw;
            int32_t cly1 = cly + clh;
            int32_t nx0 = (dx0 > clx) ? dx0 : clx;
            int32_t ny0 = (dy0 > cly) ? dy0 : cly;
            int32_t nx1 = ((dx0 + drw) < clx1) ? (dx0 + drw) : clx1;
            int32_t ny1 = ((dy0 + drh) < cly1) ? (dy0 + drh) : cly1;
            if (nx1 <= nx0 || ny1 <= ny0) goto stretch_done;
            if (nx0 != dx0 || nx1 != dx0 + drw) {
                double sx_scale = dsw / (double)drw;
                dsx += (double)(nx0 - dx0) * sx_scale;
                dsw  = (double)(nx1 - nx0) * sx_scale;
                dx0  = nx0;
                drw  = nx1 - nx0;
            }
            if (ny0 != dy0 || ny1 != dy0 + drh) {
                double sy_scale = dsh / (double)drh;
                dsy += (double)(ny0 - dy0) * sy_scale;
                dsh  = (double)(ny1 - ny0) * sy_scale;
                dy0  = ny0;
                drh  = ny1 - ny0;
            }
        }
    } else {
        memcpy(&dsx, c->mem + src_rect_va + 0u, 8);
        memcpy(&dsy, c->mem + src_rect_va + 8u, 8);
        memcpy(&dsw, c->mem + src_rect_va + 16u, 8);
        memcpy(&dsh, c->mem + src_rect_va + 24u, 8);
    }

    RotColorPrep cp;
    if (color_va != 0u) {
        cp.cr = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 0u));
        cp.cg = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 4u));
        cp.cb = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 8u));
        cp.ca = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 12u));
    } else {
        cp.cr = cp.cg = cp.cb = cp.ca = 255;
    }
    cp.additive = (draw_mode == 1) ? 1 : 0;
    cp.is_white = (cp.cr == 255 && cp.cg == 255 && cp.cb == 255 && cp.ca == 255);
    cp.ca256 = cp.ca + (cp.ca >> 7);
    cp.m_r   = ((cp.cr + (cp.cr >> 7)) * cp.ca256) >> 8;
    cp.m_g   = ((cp.cg + (cp.cg >> 7)) * cp.ca256) >> 8;
    cp.m_b   = ((cp.cb + (cp.cb >> 7)) * cp.ca256) >> 8;

    if (drw > 0 && drh > 0 && dsw > 0.0 && dsh > 0.0 &&
        !(cp.ca == 0 || (cp.additive && cp.cr == 0 && cp.cg == 0 && cp.cb == 0))) {
        int32_t cx0 = dx0 < 0 ? 0 : dx0;
        int32_t cy0 = dy0 < 0 ? 0 : dy0;
        int32_t cx1 = (dx0 + drw > dst_w) ? dst_w : (dx0 + drw);
        int32_t cy1 = (dy0 + drh > dst_h) ? dst_h : (dy0 + drh);

        if (cx0 < cx1 && cy0 < cy1) {
            const uint32_t *bits32 = (is_pal8 || !active_src_va) ? NULL : (const uint32_t *)(c->mem + active_src_va);
            const uint32_t *pal    = is_pal8 ? (const uint32_t *)(c->mem + src_ctab_va) : NULL;
            const uint8_t  *ind    = is_pal8 ? (const uint8_t  *)(c->mem + src_ind_va)  : NULL;

            int exact_1to1 = (fabs(dsw - (double)drw) < 1e-4 && fabs(dsh - (double)drh) < 1e-4 &&
                              fabs(dsx - floor(dsx + 0.5)) < 1e-4 && fabs(dsy - floor(dsy + 0.5)) < 1e-4);
            if (exact_1to1 && cp.is_white && !cp.additive && !is_pal8 &&
                src_obj[ZC_OFF_IM_ALPHA] == 0u && src_obj[ZC_OFF_IM_TRANS] == 0u && !dst_has_alpha) {
                int sx_base = (int)floor(dsx + 0.5) + (cx0 - dx0);
                int sy_base = (int)floor(dsy + 0.5) + (cy0 - dy0);
                if (sx_base >= 0 && sx_base + (cx1 - cx0) <= src_w &&
                    sy_base >= 0 && sy_base + (cy1 - cy0) <= src_h) {
                    size_t rb = (size_t)(cx1 - cx0) * 4u;
                    for (int y = cy0; y < cy1; ++y) {
                        uint32_t *drow = (uint32_t *)(dst_base + (size_t)y * (size_t)dst_pitch) + cx0;
                        const uint32_t *srow = bits32 + (size_t)(sy_base + (y - cy0)) * (size_t)src_stride + sx_base;
                        memcpy(drow, srow, rb);
                    }
                    goto stretch_done;
                }
            }

            double inv_w = dsw / (double)drw;
            double inv_h = dsh / (double)drh;
            int32_t du_fp = (int32_t)floor(inv_w * 65536.0 + 0.5);
            int min_sx = (int)floor(dsx);
            if (min_sx < 0) min_sx = 0;
            else if (min_sx >= src_w) min_sx = src_w - 1;
            int max_sx = (int)ceil(dsx + dsw) - 1;
            if (max_sx >= src_w) max_sx = src_w - 1;
            if (max_sx < min_sx) max_sx = min_sx;

            int min_sy = (int)floor(dsy);
            if (min_sy < 0) min_sy = 0;
            else if (min_sy >= src_h) min_sy = src_h - 1;
            int max_sy = (int)ceil(dsy + dsh) - 1;
            if (max_sy >= src_h) max_sy = src_h - 1;
            if (max_sy < min_sy) max_sy = min_sy;
            int bw = cx1 - cx0;

            if (fast_stretch) {
                int32_t u_start = (int32_t)floor((dsx + ((double)(cx0 - dx0) + 0.5) * inv_w) * 65536.0);
#if defined(__aarch64__)
                const uint32x4_t v_ff00  = vdupq_n_u32(0xFF000000u);
                const uint32x4_t v_ff    = vdupq_n_u32(0xFFu);
                const uint32x4_t v_256   = vdupq_n_u32(256u);
                const uint32x4_t v_zero  = vdupq_n_u32(0u);
#endif
                for (int y = cy0; y < cy1; ++y) {
                    int sy = (int)floor(dsy + ((double)(y - dy0) + 0.5) * inv_h);
                    if (sy < min_sy) sy = min_sy; else if (sy > max_sy) sy = max_sy;
                    uint32_t *drow = (uint32_t *)(dst_base + (size_t)y * (size_t)dst_pitch) + cx0;
                    size_t row_off = (size_t)sy * (size_t)src_stride;
                    int32_t u_fp = u_start;
                    int x = 0;
#if defined(__aarch64__)
                    if (cp.is_white && !cp.additive) {
                        for (; x + 4 <= bw; x += 4) {
                            uint32_t pv[4];
                            for (int k = 0; k < 4; ++k, u_fp += du_fp) {
                                int sx = u_fp >> 16;
                                if (sx < min_sx) sx = min_sx; else if (sx > max_sx) sx = max_sx;
                                pv[k] = bits32 ? bits32[row_off + (size_t)sx] : pal[ind[row_off + (size_t)sx]];
                            }
                            if (((pv[0] | pv[1] | pv[2] | pv[3]) >> 24) == 0u) continue;
                            uint32x4_t vp = vld1q_u32(pv);
                            if ((pv[0] & pv[1] & pv[2] & pv[3]) >= 0xFF000000u) {
                                vst1q_u32(drow + x, vorrq_u32(vp, v_ff00));
                            } else {
                                uint32x4_t vd    = vld1q_u32(drow + x);
                                uint32x4_t sa    = vshrq_n_u32(vp, 24);
                                uint32x4_t sa256 = vaddq_u32(sa, vshrq_n_u32(sa, 7));
                                uint32x4_t inv_a = vsubq_u32(v_256, sa256);
                                uint32x4_t sr    = vshrq_n_u32(vmulq_u32(vandq_u32(vshrq_n_u32(vp, 16), v_ff), sa256), 8);
                                uint32x4_t sg    = vshrq_n_u32(vmulq_u32(vandq_u32(vshrq_n_u32(vp, 8),  v_ff), sa256), 8);
                                uint32x4_t sb    = vshrq_n_u32(vmulq_u32(vandq_u32(vp, v_ff), sa256), 8);
                                uint32x4_t or_   = vminq_u32(vaddq_u32(sr, vshrq_n_u32(vmulq_u32(vandq_u32(vshrq_n_u32(vd, 16), v_ff), inv_a), 8)), v_ff);
                                uint32x4_t og_   = vminq_u32(vaddq_u32(sg, vshrq_n_u32(vmulq_u32(vandq_u32(vshrq_n_u32(vd, 8),  v_ff), inv_a), 8)), v_ff);
                                uint32x4_t ob_   = vminq_u32(vaddq_u32(sb, vshrq_n_u32(vmulq_u32(vandq_u32(vd, v_ff), inv_a), 8)), v_ff);
                                uint32x4_t oa    = dst_has_alpha
                                    ? vminq_u32(vaddq_u32(sa256, vshrq_n_u32(vmulq_u32(vshrq_n_u32(vd, 24), inv_a), 8)), v_ff)
                                    : v_ff;
                                uint32x4_t res   = vorrq_u32(vorrq_u32(vshlq_n_u32(oa, 24), vshlq_n_u32(or_, 16)),
                                                             vorrq_u32(vshlq_n_u32(og_, 8), ob_));
                                res = vbslq_u32(vceqq_u32(sa, v_zero), vd, res);
                                vst1q_u32(drow + x, res);
                            }
                        }
                    } else if (cp.additive) {
                        const uint32x4_t v_mr = vdupq_n_u32((uint32_t)cp.m_r);
                        const uint32x4_t v_mg = vdupq_n_u32((uint32_t)cp.m_g);
                        const uint32x4_t v_mb = vdupq_n_u32((uint32_t)cp.m_b);
                        for (; x + 4 <= bw; x += 4) {
                            uint32_t pv[4];
                            for (int k = 0; k < 4; ++k, u_fp += du_fp) {
                                int sx = u_fp >> 16;
                                if (sx < min_sx) sx = min_sx; else if (sx > max_sx) sx = max_sx;
                                pv[k] = bits32 ? bits32[row_off + (size_t)sx] : pal[ind[row_off + (size_t)sx]];
                            }
                            if (((pv[0] | pv[1] | pv[2] | pv[3]) >> 24) == 0u) continue;
                            uint32x4_t vp    = vld1q_u32(pv);
                            uint32x4_t vd    = vld1q_u32(drow + x);
                            uint32x4_t sa    = vshrq_n_u32(vp, 24);
                            uint32x4_t sa256 = vaddq_u32(sa, vshrq_n_u32(sa, 7));
                            uint32x4_t sr    = vandq_u32(vshrq_n_u32(vp, 16), v_ff);
                            uint32x4_t sg    = vandq_u32(vshrq_n_u32(vp, 8),  v_ff);
                            uint32x4_t sb    = vandq_u32(vp, v_ff);
                            if (!cp.is_white) {
                                sr = vshrq_n_u32(vmulq_u32(vmulq_u32(sr, sa256), v_mr), 16);
                                sg = vshrq_n_u32(vmulq_u32(vmulq_u32(sg, sa256), v_mg), 16);
                                sb = vshrq_n_u32(vmulq_u32(vmulq_u32(sb, sa256), v_mb), 16);
                            } else {
                                sr = vshrq_n_u32(vmulq_u32(sr, sa256), 8);
                                sg = vshrq_n_u32(vmulq_u32(sg, sa256), 8);
                                sb = vshrq_n_u32(vmulq_u32(sb, sa256), 8);
                            }
                            uint32x4_t or_ = vminq_u32(vaddq_u32(vandq_u32(vshrq_n_u32(vd, 16), v_ff), sr), v_ff);
                            uint32x4_t og_ = vminq_u32(vaddq_u32(vandq_u32(vshrq_n_u32(vd, 8),  v_ff), sg), v_ff);
                            uint32x4_t ob_ = vminq_u32(vaddq_u32(vandq_u32(vd, v_ff), sb), v_ff);
                            uint32x4_t oa  = dst_has_alpha ? vandq_u32(vd, v_ff00) : v_ff00;
                            uint32x4_t res = vorrq_u32(oa, vorrq_u32(vshlq_n_u32(or_, 16), vorrq_u32(vshlq_n_u32(og_, 8), ob_)));
                            res = vbslq_u32(vceqq_u32(sa, v_zero), vd, res);
                            vst1q_u32(drow + x, res);
                        }
                    } else {
                        const uint32x4_t v_mr    = vdupq_n_u32((uint32_t)cp.m_r);
                        const uint32x4_t v_mg    = vdupq_n_u32((uint32_t)cp.m_g);
                        const uint32x4_t v_mb    = vdupq_n_u32((uint32_t)cp.m_b);
                        const uint32x4_t v_ca256 = vdupq_n_u32((uint32_t)cp.ca256);
                        for (; x + 4 <= bw; x += 4) {
                            uint32_t pv[4];
                            for (int k = 0; k < 4; ++k, u_fp += du_fp) {
                                int sx = u_fp >> 16;
                                if (sx < min_sx) sx = min_sx; else if (sx > max_sx) sx = max_sx;
                                pv[k] = bits32 ? bits32[row_off + (size_t)sx] : pal[ind[row_off + (size_t)sx]];
                            }
                            if (((pv[0] | pv[1] | pv[2] | pv[3]) >> 24) == 0u) continue;
                            uint32x4_t vp    = vld1q_u32(pv);
                            uint32x4_t vd    = vld1q_u32(drow + x);
                            uint32x4_t sa    = vshrq_n_u32(vp, 24);
                            uint32x4_t sa256 = vaddq_u32(sa, vshrq_n_u32(sa, 7));
                            uint32x4_t a_out = vshrq_n_u32(vmulq_u32(sa256, v_ca256), 8);
                            uint32x4_t inv_a = vsubq_u32(v_256, vminq_u32(a_out, v_256));
                            uint32x4_t sr    = vshrq_n_u32(vmulq_u32(vmulq_u32(vandq_u32(vshrq_n_u32(vp, 16), v_ff), sa256), v_mr), 16);
                            uint32x4_t sg    = vshrq_n_u32(vmulq_u32(vmulq_u32(vandq_u32(vshrq_n_u32(vp, 8),  v_ff), sa256), v_mg), 16);
                            uint32x4_t sb    = vshrq_n_u32(vmulq_u32(vmulq_u32(vandq_u32(vp, v_ff), sa256), v_mb), 16);
                            uint32x4_t or_   = vminq_u32(vaddq_u32(sr, vshrq_n_u32(vmulq_u32(vandq_u32(vshrq_n_u32(vd, 16), v_ff), inv_a), 8)), v_ff);
                            uint32x4_t og_   = vminq_u32(vaddq_u32(sg, vshrq_n_u32(vmulq_u32(vandq_u32(vshrq_n_u32(vd, 8),  v_ff), inv_a), 8)), v_ff);
                            uint32x4_t ob_   = vminq_u32(vaddq_u32(sb, vshrq_n_u32(vmulq_u32(vandq_u32(vd, v_ff), inv_a), 8)), v_ff);
                            uint32x4_t oa    = dst_has_alpha
                                ? vminq_u32(vaddq_u32(a_out, vshrq_n_u32(vmulq_u32(vshrq_n_u32(vd, 24), inv_a), 8)), v_ff)
                                : v_ff;
                            uint32x4_t res   = vorrq_u32(vorrq_u32(vshlq_n_u32(oa, 24), vshlq_n_u32(or_, 16)),
                                                         vorrq_u32(vshlq_n_u32(og_, 8), ob_));
                            res = vbslq_u32(vceqq_u32(a_out, v_zero), vd, res);
                            vst1q_u32(drow + x, res);
                        }
                    }
#endif
                    for (; x < bw; ++x, u_fp += du_fp) {
                        int sx = u_fp >> 16;
                        if (sx < min_sx) sx = min_sx; else if (sx > max_sx) sx = max_sx;
                        uint32_t p = bits32 ? bits32[row_off + (size_t)sx] : pal[ind[row_off + (size_t)sx]];
                        int sa = (int)(p >> 24);
                        if (sa == 0) continue;
                        int sr = (int)((p >> 16) & 0xFF), sg = (int)((p >> 8) & 0xFF), sb = (int)(p & 0xFF);
                        int sa256 = sa + (sa >> 7);
                        int a_out = sa256;
                        if (!cp.is_white) {
                            sr = (sr * sa256 * cp.m_r) >> 16;
                            sg = (sg * sa256 * cp.m_g) >> 16;
                            sb = (sb * sa256 * cp.m_b) >> 16;
                            a_out = (sa256 * cp.ca256) >> 8;
                        } else if (sa < 255) {
                            sr = (sr * sa256) >> 8;
                            sg = (sg * sa256) >> 8;
                            sb = (sb * sa256) >> 8;
                        }
                        if (cp.additive) {
                            uint32_t d = drow[x];
                            int or_ = (int)((d >> 16) & 0xFF) + sr; if (or_ > 255) or_ = 255;
                            int og_ = (int)((d >>  8) & 0xFF) + sg; if (og_ > 255) og_ = 255;
                            int ob_ = (int)( d        & 0xFF) + sb; if (ob_ > 255) ob_ = 255;
                            drow[x] = (dst_has_alpha ? (d & 0xFF000000u) : 0xFF000000u) |
                                      ((uint32_t)or_ << 16) | ((uint32_t)og_ << 8) | (uint32_t)ob_;
                        } else if (a_out >= 255) {
                            drow[x] = 0xFF000000u | ((uint32_t)(sr > 255 ? 255 : sr) << 16) |
                                      ((uint32_t)(sg > 255 ? 255 : sg) << 8) | (uint32_t)(sb > 255 ? 255 : sb);
                        } else if (a_out > 0) {
                            uint32_t d = drow[x];
                            int inv_a = 256 - a_out;
                            int or_ = sr + (((int)((d >> 16) & 0xFF) * inv_a) >> 8);
                            int og_ = sg + (((int)((d >>  8) & 0xFF) * inv_a) >> 8);
                            int ob_ = sb + (((int)( d        & 0xFF) * inv_a) >> 8);
                            int oa = dst_has_alpha ? (a_out + (((int)(d >> 24) * inv_a) >> 8)) : 255;
                            if (or_ > 255) or_ = 255; if (og_ > 255) og_ = 255;
                            if (ob_ > 255) ob_ = 255; if (oa > 255) oa = 255;
                            drow[x] = ((uint32_t)oa << 24) | ((uint32_t)or_ << 16) |
                                      ((uint32_t)og_ << 8) | (uint32_t)ob_;
                        }
                    }
                }
            } else {
                int32_t u_start = (int32_t)floor((dsx + ((double)(cx0 - dx0) + 0.5) * inv_w - 0.5) * 65536.0 + 0.5);
                for (int y = cy0; y < cy1; ++y) {
                    int32_t v_fp = (int32_t)floor((dsy + ((double)(y - dy0) + 0.5) * inv_h - 0.5) * 65536.0 + 0.5);
                    int sy0 = v_fp >> 16;
                    int fy  = (v_fp >> 8) & 0xFF;
                    int sy1;
                    if (sy0 < min_sy) { sy0 = min_sy; sy1 = min_sy; fy = 0; }
                    else if (sy0 >= max_sy) { sy0 = max_sy; sy1 = max_sy; fy = 0; }
                    else { sy1 = sy0 + 1; }
                    int ify = 256 - fy;
                    size_t row0 = (size_t)sy0 * (size_t)src_stride;
                    size_t row1 = (size_t)sy1 * (size_t)src_stride;
                    uint32_t *drow = (uint32_t *)(dst_base + (size_t)y * (size_t)dst_pitch) + cx0;
                    int32_t u_fp = u_start;
                    int x = 0;
#if defined(__aarch64__)
                    if (!dst_has_alpha) {
                        uint32_t fy_v[4] = { (uint32_t)fy, (uint32_t)fy, (uint32_t)fy, (uint32_t)fy };
                        for (; x + 4 <= bw; x += 4) {
                            uint32_t p00[4], p10[4], p01[4], p11[4], fx_v[4];
                            uint32_t and_all = 0xFFFFFFFFu, or_all = 0u;
                            for (int k = 0; k < 4; ++k, u_fp += du_fp) {
                                int sx0 = u_fp >> 16;
                                int fx  = (u_fp >> 8) & 0xFF;
                                int sx1;
                                if (sx0 < min_sx) { sx0 = min_sx; sx1 = min_sx; fx = 0; }
                                else if (sx0 >= max_sx) { sx0 = max_sx; sx1 = max_sx; fx = 0; }
                                else { sx1 = sx0 + 1; }
                                if (bits32) {
                                    p00[k] = bits32[row0 + (size_t)sx0]; p10[k] = bits32[row0 + (size_t)sx1];
                                    p01[k] = bits32[row1 + (size_t)sx0]; p11[k] = bits32[row1 + (size_t)sx1];
                                } else {
                                    p00[k] = pal[ind[row0 + (size_t)sx0]]; p10[k] = pal[ind[row0 + (size_t)sx1]];
                                    p01[k] = pal[ind[row1 + (size_t)sx0]]; p11[k] = pal[ind[row1 + (size_t)sx1]];
                                }
                                and_all &= (p00[k] & p10[k] & p01[k] & p11[k]);
                                or_all  |= (p00[k] | p10[k] | p01[k] | p11[k]);
                                fx_v[k]  = (uint32_t)fx;
                            }
                            if ((or_all >> 24) == 0u) continue;
                            if (cp.is_white && !cp.additive && and_all >= 0xFF000000u) {
                                rot_blend_4x_opaque_neon(&drow[x], p00, p10, p01, p11, fx_v, fy_v);
                            } else {
                                rot_blend_4x_general_neon(&drow[x], p00, p10, p01, p11, fx_v, fy_v, &cp);
                            }
                        }
                    }
#endif
                    for (; x < bw; ++x, u_fp += du_fp) {
                        int sx0 = u_fp >> 16;
                        int fx  = (u_fp >> 8) & 0xFF;
                        int sx1;
                        if (sx0 < min_sx) { sx0 = min_sx; sx1 = min_sx; fx = 0; }
                        else if (sx0 >= max_sx) { sx0 = max_sx; sx1 = max_sx; fx = 0; }
                        else { sx1 = sx0 + 1; }
                        int ifx = 256 - fx;
                        int bw00 = (ifx * ify) >> 8, bw10 = (fx * ify) >> 8;
                        int bw01 = (ifx * fy)  >> 8, bw11 = 256 - bw00 - bw10 - bw01;
                        uint32_t p00, p10, p01, p11;
                        if (bits32) {
                            p00 = bits32[row0 + (size_t)sx0]; p10 = bits32[row0 + (size_t)sx1];
                            p01 = bits32[row1 + (size_t)sx0]; p11 = bits32[row1 + (size_t)sx1];
                        } else {
                            p00 = pal[ind[row0 + (size_t)sx0]]; p10 = pal[ind[row0 + (size_t)sx1]];
                            p01 = pal[ind[row1 + (size_t)sx0]]; p11 = pal[ind[row1 + (size_t)sx1]];
                        }
                        rot_blend_pixel32(&drow[x], dst_has_alpha, p00, p10, p01, p11, bw00, bw10, bw01, bw11, &cp);
                    }
                }
            }
        }
    }

stretch_done:;
    uint32_t ret_eip = zc_rd32(c->mem, c->esp);
    c->esp += g_is_vc80 ? 32u : 28u; /* __thiscall: ret_eip + 6 (VC70) or 7 (VC80) DWORD args */
    c->eip = ret_eip;
}

static void hook_DDImage_StretchBlt(ZcCpu *c) {
    if (g_zeo_dd_str_va != 0u && zc_arena_is_va_patched(c->arena, g_syms.va_dd_stretch_blt) &&
        read_e9_target(c->arena, g_syms.va_dd_stretch_blt) == g_zeo_dd_str_va) {
        stretch_blt_common(c, 1, g_syms.va_dd_stretch_blt, 0, g_zeo_dd_str_va);
        return;
    }
    stretch_blt_common(c, 1, g_syms.va_dd_stretch_blt, 1, g_syms.va_dd_stretch_blt);
}

static void hook_MemoryImage_StretchBlt(ZcCpu *c) {
    if (g_zeo_mem_str_va != 0u && zc_arena_is_va_patched(c->arena, g_syms.va_mem_stretch_blt) &&
        read_e9_target(c->arena, g_syms.va_mem_stretch_blt) == g_zeo_mem_str_va) {
        stretch_blt_common(c, 0, g_syms.va_mem_stretch_blt, 0, g_zeo_mem_str_va);
        return;
    }
    stretch_blt_common(c, 0, g_syms.va_mem_stretch_blt, 1, g_syms.va_mem_stretch_blt);
}

static void hook_zeo_DDImage_StretchBlt(ZcCpu *c) {
    stretch_blt_common(c, 1, g_zeo_dd_str_va, 0, g_zeo_dd_str_va);
}

static void hook_zeo_MemoryImage_StretchBlt(ZcCpu *c) {
    stretch_blt_common(c, 0, g_zeo_mem_str_va, 0, g_zeo_mem_str_va);
}

/* =========================================================================
 * Step 5: Native ARM64/NEON Affinity Blend Engine (zumablends.dll)
 * ========================================================================= */

static inline uint8_t zbl_div255(int x) {
    int t = x + 128;
    return (uint8_t)((t + (t >> 8)) >> 8);
}

static inline int zbl_lum(int r, int g, int b) {
    return (77 * r + 150 * g + 29 * b + 128) >> 8;
}

static inline int zbl_sat(int r, int g, int b) {
    int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    return mx - mn;
}

static inline void zbl_clip_color(int *r, int *g, int *b) {
    int l = zbl_lum(*r, *g, *b);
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
    *r = (uint8_t)rot_clamp255(*r);
    *g = (uint8_t)rot_clamp255(*g);
    *b = (uint8_t)rot_clamp255(*b);
}

static inline void zbl_set_lum(int *r, int *g, int *b, int l) {
    int d = l - zbl_lum(*r, *g, *b);
    *r += d; *g += d; *b += d;
    zbl_clip_color(r, g, b);
}

static inline void zbl_set_sat(int *r, int *g, int *b, int s) {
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

static inline uint8_t zbl_blend_channel(int mode, uint8_t d, uint8_t s) {
    switch (mode) {
        case 0:  return s; /* Normal */
        case 10: { int v = (int)d + s; return (uint8_t)(v > 255 ? 255 : v); } /* Add */
        case 3:  return zbl_div255((int)d * s); /* Multiply */
        case 8:  return (uint8_t)(255 - zbl_div255((255 - (int)d) * (255 - s))); /* Screen */
        case 2:  return (d < s) ? d : s; /* Darken */
        case 7:  return (d > s) ? d : s; /* Lighten */
        case 9:  return (s >= 255) ? 255 : (uint8_t)rot_clamp255(((int)d * 255) / (255 - s)); /* Color Dodge */
        case 4:  return (s <= 0) ? 0 : (uint8_t)(255 - rot_clamp255(((255 - (int)d) * 255) / s)); /* Color Burn */
        case 12: /* Overlay */
            if (d < 128) return zbl_div255(2 * (int)d * s);
            return (uint8_t)(255 - zbl_div255(2 * (255 - (int)d) * (255 - s)));
        case 19: return (d > s) ? (uint8_t)(d - s) : (uint8_t)(s - d); /* Difference */
        case 20: return (uint8_t)rot_clamp255((int)d + s - zbl_div255(2 * (int)d * s)); /* Exclusion */
        case 14: /* Hard Light */
            if (s < 128) return zbl_div255(2 * (int)d * s);
            return (uint8_t)(255 - zbl_div255(2 * (255 - (int)d) * (255 - s)));
        case 13: { /* Soft Light */
            int num = (255 - 2 * s) * (int)d * d + 510 * s * (int)d + 32512;
            return (uint8_t)rot_clamp255(num / 65025);
        }
        case 5:  return (uint8_t)rot_clamp255((int)d + s - 255); /* Linear Burn */
        case 15: /* Vivid Light */
            if (s <= 128) return (s == 0) ? 0 : (uint8_t)(255 - rot_clamp255(((255 - (int)d) * 255) / (2 * s)));
            return (s >= 255) ? 255 : (uint8_t)rot_clamp255(((int)d * 255) / (2 * (255 - s)));
        case 16: return (uint8_t)rot_clamp255((int)d + 2 * s - 255); /* Linear Light */
        case 17: /* Pin Light */
            if (s <= 128) { int s2 = 2 * s; return (d < s2) ? d : (uint8_t)s2; }
            else          { int s2 = 2 * (s - 128); return (d > s2) ? d : (uint8_t)s2; }
        case 18: return ((int)d + s >= 255) ? 255 : 0; /* Hard Mix */
        case 21: return (d > s) ? (uint8_t)(d - s) : 0; /* Subtract */
        case 22: return (s == 0) ? 255 : (uint8_t)rot_clamp255(((int)d * 255) / s); /* Divide */
        case 27: return (uint8_t)(((int)d + s) >> 1); /* Average */
        case 28: return (uint8_t)(255 - abs(255 - (int)d - s)); /* Negation */
        case 29: return (s >= 255) ? 255 : (uint8_t)rot_clamp255(((int)d * d) / (255 - s)); /* Reflect */
        case 30: return (d >= 255) ? 255 : (uint8_t)rot_clamp255(((int)s * s) / (255 - d)); /* Glow */
        case 31: return ((s > 128 && d < 128) || (s <= 128 && d >= 128)) ? (uint8_t)(255 - d) : d; /* Contrast Negate */
        case 1:  { /* Pigment */
            int inv_d = 255 - d, inv_s = 255 - s;
            int mix = (int)sqrt((double)(inv_d * inv_d + inv_s * inv_s) * 0.5);
            return (uint8_t)(255 - rot_clamp255(mix));
        }
        default: return s;
    }
}

static inline uint32_t zbl_blend_pixel(int mode, uint32_t dst_px, uint32_t src_px) {
    uint8_t sa = (uint8_t)(src_px >> 24);
    if (sa == 0) return dst_px;
    uint8_t sr = (uint8_t)(src_px >> 16), sg = (uint8_t)(src_px >> 8), sb = (uint8_t)(src_px);
    uint8_t dr = (uint8_t)(dst_px >> 16), dg = (uint8_t)(dst_px >> 8), db = (uint8_t)(dst_px);
    uint8_t da = (uint8_t)(dst_px >> 24);

    if (mode == 32) { /* Erase */
        uint8_t out_a = zbl_div255((int)da * (255 - sa));
        return ((uint32_t)out_a << 24) | ((uint32_t)dr << 16) | ((uint32_t)dg << 8) | db;
    }

    uint8_t br, bg, bb;
    if (mode == 6) { /* Darker Color */
        if (zbl_lum(sr, sg, sb) < zbl_lum(dr, dg, db)) { br = sr; bg = sg; bb = sb; }
        else                                           { br = dr; bg = dg; bb = db; }
    } else if (mode == 11) { /* Lighter Color */
        if (zbl_lum(sr, sg, sb) > zbl_lum(dr, dg, db)) { br = sr; bg = sg; bb = sb; }
        else                                           { br = dr; bg = dg; bb = db; }
    } else if (mode == 23) { /* Hue */
        int tr = sr, tg = sg, tb = sb;
        zbl_set_sat(&tr, &tg, &tb, zbl_sat(dr, dg, db));
        zbl_set_lum(&tr, &tg, &tb, zbl_lum(dr, dg, db));
        br = (uint8_t)tr; bg = (uint8_t)tg; bb = (uint8_t)tb;
    } else if (mode == 24) { /* Saturation */
        int tr = dr, tg = dg, tb = db;
        zbl_set_sat(&tr, &tg, &tb, zbl_sat(sr, sg, sb));
        zbl_set_lum(&tr, &tg, &tb, zbl_lum(dr, dg, db));
        br = (uint8_t)tr; bg = (uint8_t)tg; bb = (uint8_t)tb;
    } else if (mode == 25) { /* Color */
        int tr = sr, tg = sg, tb = sb;
        zbl_set_lum(&tr, &tg, &tb, zbl_lum(dr, dg, db));
        br = (uint8_t)tr; bg = (uint8_t)tg; bb = (uint8_t)tb;
    } else if (mode == 26) { /* Luminosity */
        int tr = dr, tg = dg, tb = db;
        zbl_set_lum(&tr, &tg, &tb, zbl_lum(sr, sg, sb));
        br = (uint8_t)tr; bg = (uint8_t)tg; bb = (uint8_t)tb;
    } else {
        br = zbl_blend_channel(mode, dr, sr);
        bg = zbl_blend_channel(mode, dg, sg);
        bb = zbl_blend_channel(mode, db, sb);
    }

    if (sa == 255) {
        return ((uint32_t)da << 24) | ((uint32_t)br << 16) | ((uint32_t)bg << 8) | bb;
    }
    uint8_t inv_a = (uint8_t)(255 - sa);
    uint8_t out_r = zbl_div255((int)br * sa + (int)dr * inv_a);
    uint8_t out_g = zbl_div255((int)bg * sa + (int)dg * inv_a);
    uint8_t out_b = zbl_div255((int)bb * sa + (int)db * inv_a);
    return ((uint32_t)da << 24) | ((uint32_t)out_r << 16) | ((uint32_t)out_g << 8) | out_b;
}

static inline uint32_t zbl_scale_src_alpha(uint32_t s, int global_alpha) {
    if (global_alpha >= 255) return s;
    uint8_t sa = (uint8_t)(s >> 24);
    if (sa == 0u || global_alpha <= 0) return 0u;
    uint8_t eff_sa = zbl_div255((int)sa * global_alpha);
    return ((uint32_t)eff_sa << 24) | (s & 0x00FFFFFFu);
}

#if defined(__aarch64__)
static inline uint8x8_t neon_div255_u16(uint16x8_t v) {
    uint16x8_t t = vaddq_u16(v, vdupq_n_u16(128));
    t = vshrq_n_u16(vaddq_u16(t, vshrq_n_u16(t, 8)), 8);
    return vmovn_u16(t);
}

static inline uint8x8_t neon_blend_chan_8(int mode, uint8x8_t d, uint8x8_t s) {
    switch (mode) {
        case 0: return s;
        case 2: return vmin_u8(d, s);
        case 7: return vmax_u8(d, s);
        case 10: return vqadd_u8(d, s);
        case 19: return vabd_u8(d, s);
        case 3: return neon_div255_u16(vmull_u8(d, s));
        case 8: {
            uint8x8_t id = vsub_u8(vdup_n_u8(255), d);
            uint8x8_t is = vsub_u8(vdup_n_u8(255), s);
            return vsub_u8(vdup_n_u8(255), neon_div255_u16(vmull_u8(id, is)));
        }
        case 14: { /* Hard Light */
            uint8x8_t lt = vclt_u8(s, vdup_n_u8(128));
            uint16x8_t lo = vshlq_n_u16(vmull_u8(d, s), 1);
            uint8x8_t res_lo = neon_div255_u16(lo);
            uint8x8_t id = vsub_u8(vdup_n_u8(255), d);
            uint8x8_t is = vsub_u8(vdup_n_u8(255), s);
            uint16x8_t hi = vshlq_n_u16(vmull_u8(id, is), 1);
            uint8x8_t res_hi = vsub_u8(vdup_n_u8(255), neon_div255_u16(hi));
            return vbsl_u8(lt, res_lo, res_hi);
        }
        case 12: { /* Overlay */
            uint8x8_t lt = vclt_u8(d, vdup_n_u8(128));
            uint16x8_t lo = vshlq_n_u16(vmull_u8(d, s), 1);
            uint8x8_t res_lo = neon_div255_u16(lo);
            uint8x8_t id = vsub_u8(vdup_n_u8(255), d);
            uint8x8_t is = vsub_u8(vdup_n_u8(255), s);
            uint16x8_t hi = vshlq_n_u16(vmull_u8(id, is), 1);
            uint8x8_t res_hi = vsub_u8(vdup_n_u8(255), neon_div255_u16(hi));
            return vbsl_u8(lt, res_lo, res_hi);
        }
        default: return s;
    }
}

static inline uint8x16_t neon_mul_div255_q(uint8x16_t a, uint8x16_t b) {
    uint8x8_t lo = neon_div255_u16(vmull_u8(vget_low_u8(a), vget_low_u8(b)));
    uint8x8_t hi = neon_div255_u16(vmull_high_u8(a, b));
    return vcombine_u8(lo, hi);
}

static inline uint8x16_t neon_blend_chan_16(int mode, uint8x16_t d, uint8x16_t s) {
    uint8x16_t v255 = vdupq_n_u8(255);
    switch (mode) {
        case 0: return s;
        case 2: return vminq_u8(d, s);
        case 7: return vmaxq_u8(d, s);
        case 10: return vqaddq_u8(d, s);
        case 19: return vabdq_u8(d, s);
        case 3: return neon_mul_div255_q(d, s);
        case 8: {
            uint8x16_t id = vsubq_u8(v255, d);
            uint8x16_t is = vsubq_u8(v255, s);
            return vsubq_u8(v255, neon_mul_div255_q(id, is));
        }
        case 14: { /* Hard Light */
            uint8x16_t lt = vcltq_u8(s, vdupq_n_u8(128));
            uint8x8_t lo_l = neon_div255_u16(vshlq_n_u16(vmull_u8(vget_low_u8(d), vget_low_u8(s)), 1));
            uint8x8_t lo_h = neon_div255_u16(vshlq_n_u16(vmull_high_u8(d, s), 1));
            uint8x16_t res_lo = vcombine_u8(lo_l, lo_h);
            uint8x16_t id = vsubq_u8(v255, d);
            uint8x16_t is = vsubq_u8(v255, s);
            uint8x8_t hi_l = neon_div255_u16(vshlq_n_u16(vmull_u8(vget_low_u8(id), vget_low_u8(is)), 1));
            uint8x8_t hi_h = neon_div255_u16(vshlq_n_u16(vmull_high_u8(id, is), 1));
            uint8x16_t res_hi = vsubq_u8(v255, vcombine_u8(hi_l, hi_h));
            return vbslq_u8(lt, res_lo, res_hi);
        }
        case 12: { /* Overlay */
            uint8x16_t lt = vcltq_u8(d, vdupq_n_u8(128));
            uint8x8_t lo_l = neon_div255_u16(vshlq_n_u16(vmull_u8(vget_low_u8(d), vget_low_u8(s)), 1));
            uint8x8_t lo_h = neon_div255_u16(vshlq_n_u16(vmull_high_u8(d, s), 1));
            uint8x16_t res_lo = vcombine_u8(lo_l, lo_h);
            uint8x16_t id = vsubq_u8(v255, d);
            uint8x16_t is = vsubq_u8(v255, s);
            uint8x8_t hi_l = neon_div255_u16(vshlq_n_u16(vmull_u8(vget_low_u8(id), vget_low_u8(is)), 1));
            uint8x8_t hi_h = neon_div255_u16(vshlq_n_u16(vmull_high_u8(id, is), 1));
            uint8x16_t res_hi = vsubq_u8(v255, vcombine_u8(hi_l, hi_h));
            return vbslq_u8(lt, res_lo, res_hi);
        }
        default: return s;
    }
}

static inline uint8x16_t neon_hardlight_chan_16(uint8x16_t d, uint8x16_t s) {
    uint8x16_t v255 = vdupq_n_u8(255);
    uint8x16_t lt = vcltq_u8(s, vdupq_n_u8(128));
    uint8x8_t lo_l = neon_div255_u16(vshlq_n_u16(vmull_u8(vget_low_u8(d), vget_low_u8(s)), 1));
    uint8x8_t lo_h = neon_div255_u16(vshlq_n_u16(vmull_high_u8(d, s), 1));
    uint8x16_t res_lo = vcombine_u8(lo_l, lo_h);
    uint8x16_t id = vsubq_u8(v255, d);
    uint8x16_t is = vsubq_u8(v255, s);
    uint8x8_t hi_l = neon_div255_u16(vshlq_n_u16(vmull_u8(vget_low_u8(id), vget_low_u8(is)), 1));
    uint8x8_t hi_h = neon_div255_u16(vshlq_n_u16(vmull_high_u8(id, is), 1));
    uint8x16_t res_hi = vsubq_u8(v255, vcombine_u8(hi_l, hi_h));
    return vbslq_u8(lt, res_lo, res_hi);
}

static inline uint8x8_t neon_hardlight_chan_8(uint8x8_t d, uint8x8_t s) {
    uint8x8_t v255 = vdup_n_u8(255);
    uint8x8_t lt = vclt_u8(s, vdup_n_u8(128));
    uint8x8_t res_lo = neon_div255_u16(vshlq_n_u16(vmull_u8(d, s), 1));
    uint8x8_t id = vsub_u8(v255, d);
    uint8x8_t is = vsub_u8(v255, s);
    uint8x8_t res_hi = vsub_u8(v255, neon_div255_u16(vshlq_n_u16(vmull_u8(id, is), 1)));
    return vbsl_u8(lt, res_lo, res_hi);
}

static inline void neon_lum_q_hl(uint8x16_t r, uint8x16_t g, uint8x16_t b,
                                   uint16x8_t *out_lo, uint16x8_t *out_hi) {
    uint8x8_t w77  = vdup_n_u8(77);
    uint8x8_t w150 = vdup_n_u8(150);
    uint8x8_t w29  = vdup_n_u8(29);
    uint16x8_t acc_lo = vmlal_u8(vmlal_u8(vmull_u8(vget_low_u8(r), w77), vget_low_u8(g), w150), vget_low_u8(b), w29);
    uint16x8_t acc_hi = vmlal_u8(vmlal_u8(vmull_high_u8(r, vdupq_n_u8(77)), vget_high_u8(g), w150), vget_high_u8(b), w29);
    *out_lo = vrshrq_n_u16(acc_lo, 8);
    *out_hi = vrshrq_n_u16(acc_hi, 8);
}

static void neon_blend_row32_color(uint32_t *dst, const uint32_t *src, int w, int global_alpha) {
    int col = 0;
    uint8x16_t q255 = vdupq_n_u8(255);
    uint8x16_t qga  = vdupq_n_u8((uint8_t)global_alpha);
    for (; col + 16 <= w; col += 16) {
        uint8x16x4_t sp = vld4q_u8((const uint8_t *)(src + col));
        if (vmaxvq_u8(sp.val[3]) == 0u) continue;
        uint8x16x4_t dp = vld4q_u8((const uint8_t *)(dst + col));
        uint8x16_t sa = sp.val[3];
        if (global_alpha < 255) {
            sa = neon_mul_div255_q(sa, qga);
        }

        uint16x8_t ld_lo, ld_hi;
        neon_lum_q_hl(dp.val[2], dp.val[1], dp.val[0], &ld_lo, &ld_hi);

        uint8x16_t b0, g0, r0;
        uint8x16_t achrom = vandq_u8(vceqq_u8(sp.val[0], sp.val[1]), vceqq_u8(sp.val[1], sp.val[2]));
        if (vminvq_u8(achrom) == 255u) {
            b0 = g0 = r0 = vcombine_u8(vmovn_u16(ld_lo), vmovn_u16(ld_hi));
        } else {
            uint16x8_t ls_lo, ls_hi;
            neon_lum_q_hl(sp.val[2], sp.val[1], sp.val[0], &ls_lo, &ls_hi);
            int16x8_t d_lo = vsubq_s16((int16x8_t)ld_lo, (int16x8_t)ls_lo);
            int16x8_t d_hi = vsubq_s16((int16x8_t)ld_hi, (int16x8_t)ls_hi);

            int16x8_t tb_lo = vaddq_s16((int16x8_t)vmovl_u8(vget_low_u8(sp.val[0])), d_lo);
            int16x8_t tg_lo = vaddq_s16((int16x8_t)vmovl_u8(vget_low_u8(sp.val[1])), d_lo);
            int16x8_t tr_lo = vaddq_s16((int16x8_t)vmovl_u8(vget_low_u8(sp.val[2])), d_lo);
            int16x8_t tb_hi = vaddq_s16((int16x8_t)vmovl_high_u8(sp.val[0]), d_hi);
            int16x8_t tg_hi = vaddq_s16((int16x8_t)vmovl_high_u8(sp.val[1]), d_hi);
            int16x8_t tr_hi = vaddq_s16((int16x8_t)vmovl_high_u8(sp.val[2]), d_hi);

            uint16x8_t chk = vorrq_u16(
                vorrq_u16(vorrq_u16((uint16x8_t)tb_lo, (uint16x8_t)tg_lo), (uint16x8_t)tr_lo),
                vorrq_u16(vorrq_u16((uint16x8_t)tb_hi, (uint16x8_t)tg_hi), (uint16x8_t)tr_hi));
            if (vmaxvq_u16(chk) > 255u) {
                for (int k = 0; k < 16; ++k) {
                    uint32_t s = zbl_scale_src_alpha(src[col + k], global_alpha);
                    if ((s >> 24) != 0u) dst[col + k] = zbl_blend_pixel(25, dst[col + k], s);
                }
                continue;
            }
            b0 = vcombine_u8(vmovn_u16((uint16x8_t)tb_lo), vmovn_u16((uint16x8_t)tb_hi));
            g0 = vcombine_u8(vmovn_u16((uint16x8_t)tg_lo), vmovn_u16((uint16x8_t)tg_hi));
            r0 = vcombine_u8(vmovn_u16((uint16x8_t)tr_lo), vmovn_u16((uint16x8_t)tr_hi));
        }

        if (global_alpha >= 255 && vminvq_u8(sa) == 255u) {
            dp.val[0] = b0;
            dp.val[1] = g0;
            dp.val[2] = r0;
            vst4q_u8((uint8_t *)(dst + col), dp);
            continue;
        }
        uint8x16_t inv = vsubq_u8(q255, sa);
        uint8x16_t nonzero = vtstq_u8(sa, q255);
        uint8x16_t ob = vcombine_u8(
            neon_div255_u16(vmlal_u8(vmull_u8(vget_low_u8(b0), vget_low_u8(sa)), vget_low_u8(dp.val[0]), vget_low_u8(inv))),
            neon_div255_u16(vmlal_high_u8(vmull_high_u8(b0, sa), dp.val[0], inv)));
        uint8x16_t og = vcombine_u8(
            neon_div255_u16(vmlal_u8(vmull_u8(vget_low_u8(g0), vget_low_u8(sa)), vget_low_u8(dp.val[1]), vget_low_u8(inv))),
            neon_div255_u16(vmlal_high_u8(vmull_high_u8(g0, sa), dp.val[1], inv)));
        uint8x16_t or_ = vcombine_u8(
            neon_div255_u16(vmlal_u8(vmull_u8(vget_low_u8(r0), vget_low_u8(sa)), vget_low_u8(dp.val[2]), vget_low_u8(inv))),
            neon_div255_u16(vmlal_high_u8(vmull_high_u8(r0, sa), dp.val[2], inv)));
        dp.val[0] = vbslq_u8(nonzero, ob, dp.val[0]);
        dp.val[1] = vbslq_u8(nonzero, og, dp.val[1]);
        dp.val[2] = vbslq_u8(nonzero, or_, dp.val[2]);
        vst4q_u8((uint8_t *)(dst + col), dp);
    }
    for (; col < w; ++col) {
        uint32_t s = zbl_scale_src_alpha(src[col], global_alpha);
        if ((s >> 24) != 0u) dst[col] = zbl_blend_pixel(25, dst[col], s);
    }
}

static void neon_blend_row32_hardlight(uint32_t *dst, const uint32_t *src, int w, int global_alpha) {
    int col = 0;
    uint8x16_t q255 = vdupq_n_u8(255);
    uint8x16_t qga  = vdupq_n_u8((uint8_t)global_alpha);
    for (; col + 16 <= w; col += 16) {
        uint8x16x4_t sp = vld4q_u8((const uint8_t *)(src + col));
        if (vmaxvq_u8(sp.val[3]) == 0u) continue;
        uint8x16x4_t dp = vld4q_u8((const uint8_t *)(dst + col));
        uint8x16_t sa = sp.val[3];
        if (global_alpha < 255) {
            sa = neon_mul_div255_q(sa, qga);
        }
        uint8x16_t b0 = neon_hardlight_chan_16(dp.val[0], sp.val[0]);
        uint8x16_t g0 = neon_hardlight_chan_16(dp.val[1], sp.val[1]);
        uint8x16_t r0 = neon_hardlight_chan_16(dp.val[2], sp.val[2]);
        if (global_alpha >= 255 && vminvq_u8(sa) == 255u) {
            dp.val[0] = b0;
            dp.val[1] = g0;
            dp.val[2] = r0;
            vst4q_u8((uint8_t *)(dst + col), dp);
            continue;
        }
        uint8x16_t inv = vsubq_u8(q255, sa);
        uint8x16_t nonzero = vtstq_u8(sa, q255);
        uint8x16_t ob = vcombine_u8(
            neon_div255_u16(vmlal_u8(vmull_u8(vget_low_u8(b0), vget_low_u8(sa)), vget_low_u8(dp.val[0]), vget_low_u8(inv))),
            neon_div255_u16(vmlal_high_u8(vmull_high_u8(b0, sa), dp.val[0], inv)));
        uint8x16_t og = vcombine_u8(
            neon_div255_u16(vmlal_u8(vmull_u8(vget_low_u8(g0), vget_low_u8(sa)), vget_low_u8(dp.val[1]), vget_low_u8(inv))),
            neon_div255_u16(vmlal_high_u8(vmull_high_u8(g0, sa), dp.val[1], inv)));
        uint8x16_t or_ = vcombine_u8(
            neon_div255_u16(vmlal_u8(vmull_u8(vget_low_u8(r0), vget_low_u8(sa)), vget_low_u8(dp.val[2]), vget_low_u8(inv))),
            neon_div255_u16(vmlal_high_u8(vmull_high_u8(r0, sa), dp.val[2], inv)));
        dp.val[0] = vbslq_u8(nonzero, ob, dp.val[0]);
        dp.val[1] = vbslq_u8(nonzero, og, dp.val[1]);
        dp.val[2] = vbslq_u8(nonzero, or_, dp.val[2]);
        vst4q_u8((uint8_t *)(dst + col), dp);
    }

    uint8x8_t v255 = vdup_n_u8(255);
    uint8x8_t vga  = vdup_n_u8((uint8_t)global_alpha);
    for (; col + 8 <= w; col += 8) {
        if (((src[col] | src[col+1] | src[col+2] | src[col+3] |
              src[col+4] | src[col+5] | src[col+6] | src[col+7]) & 0xFF000000u) == 0u) {
            continue;
        }
        uint8x8x4_t sp = vld4_u8((const uint8_t *)(src + col));
        uint8x8x4_t dp = vld4_u8((const uint8_t *)(dst + col));
        uint8x8_t sa = sp.val[3];
        if (global_alpha < 255) {
            sa = neon_div255_u16(vmull_u8(sa, vga));
        }
        uint8x8_t b0 = neon_hardlight_chan_8(dp.val[0], sp.val[0]);
        uint8x8_t g0 = neon_hardlight_chan_8(dp.val[1], sp.val[1]);
        uint8x8_t r0 = neon_hardlight_chan_8(dp.val[2], sp.val[2]);
        if (global_alpha >= 255 && vminv_u8(sa) == 255u) {
            dp.val[0] = b0;
            dp.val[1] = g0;
            dp.val[2] = r0;
            vst4_u8((uint8_t *)(dst + col), dp);
            continue;
        }
        uint8x8_t inv = vsub_u8(v255, sa);
        uint8x8_t nonzero = vtst_u8(sa, v255);
        uint8x8_t ob = neon_div255_u16(vmlal_u8(vmull_u8(b0, sa), dp.val[0], inv));
        uint8x8_t og = neon_div255_u16(vmlal_u8(vmull_u8(g0, sa), dp.val[1], inv));
        uint8x8_t or_ = neon_div255_u16(vmlal_u8(vmull_u8(r0, sa), dp.val[2], inv));
        dp.val[0] = vbsl_u8(nonzero, ob, dp.val[0]);
        dp.val[1] = vbsl_u8(nonzero, og, dp.val[1]);
        dp.val[2] = vbsl_u8(nonzero, or_, dp.val[2]);
        vst4_u8((uint8_t *)(dst + col), dp);
    }
    for (; col < w; ++col) {
        uint32_t s = zbl_scale_src_alpha(src[col], global_alpha);
        if ((s >> 24) != 0u) dst[col] = zbl_blend_pixel(14, dst[col], s);
    }
}

static void neon_blend_row32(uint32_t *dst, const uint32_t *src, int w, int mode, int global_alpha) {
    if (mode == 25) {
        neon_blend_row32_color(dst, src, w, global_alpha);
        return;
    }
    if (mode == 14) {
        neon_blend_row32_hardlight(dst, src, w, global_alpha);
        return;
    }
    int col = 0;
    uint8x16_t q255 = vdupq_n_u8(255);
    uint8x16_t qga  = vdupq_n_u8((uint8_t)global_alpha);
    for (; col + 16 <= w; col += 16) {
        uint8x16x4_t sp = vld4q_u8((const uint8_t *)(src + col));
        if (vmaxvq_u8(sp.val[3]) == 0u) continue;
        uint8x16x4_t dp = vld4q_u8((const uint8_t *)(dst + col));
        uint8x16_t sa = sp.val[3];
        if (global_alpha < 255) {
            sa = neon_mul_div255_q(sa, qga);
        }
        uint8x16_t b0 = neon_blend_chan_16(mode, dp.val[0], sp.val[0]);
        uint8x16_t g0 = neon_blend_chan_16(mode, dp.val[1], sp.val[1]);
        uint8x16_t r0 = neon_blend_chan_16(mode, dp.val[2], sp.val[2]);
        if (global_alpha >= 255 && vminvq_u8(sa) == 255u) {
            dp.val[0] = b0;
            dp.val[1] = g0;
            dp.val[2] = r0;
            vst4q_u8((uint8_t *)(dst + col), dp);
            continue;
        }
        uint8x16_t inv = vsubq_u8(q255, sa);
        uint8x16_t nonzero = vtstq_u8(sa, q255);

        uint8x16_t ob = vcombine_u8(
            neon_div255_u16(vmlal_u8(vmull_u8(vget_low_u8(b0), vget_low_u8(sa)), vget_low_u8(dp.val[0]), vget_low_u8(inv))),
            neon_div255_u16(vmlal_high_u8(vmull_high_u8(b0, sa), dp.val[0], inv)));
        uint8x16_t og = vcombine_u8(
            neon_div255_u16(vmlal_u8(vmull_u8(vget_low_u8(g0), vget_low_u8(sa)), vget_low_u8(dp.val[1]), vget_low_u8(inv))),
            neon_div255_u16(vmlal_high_u8(vmull_high_u8(g0, sa), dp.val[1], inv)));
        uint8x16_t or_ = vcombine_u8(
            neon_div255_u16(vmlal_u8(vmull_u8(vget_low_u8(r0), vget_low_u8(sa)), vget_low_u8(dp.val[2]), vget_low_u8(inv))),
            neon_div255_u16(vmlal_high_u8(vmull_high_u8(r0, sa), dp.val[2], inv)));

        dp.val[0] = vbslq_u8(nonzero, ob, dp.val[0]);
        dp.val[1] = vbslq_u8(nonzero, og, dp.val[1]);
        dp.val[2] = vbslq_u8(nonzero, or_, dp.val[2]);
        vst4q_u8((uint8_t *)(dst + col), dp);
    }

    uint8x8_t v255 = vdup_n_u8(255);
    uint8x8_t vga  = vdup_n_u8((uint8_t)global_alpha);
    for (; col + 8 <= w; col += 8) {
        if (((src[col] | src[col+1] | src[col+2] | src[col+3] |
              src[col+4] | src[col+5] | src[col+6] | src[col+7]) & 0xFF000000u) == 0u) {
            continue;
        }
        uint8x8x4_t sp = vld4_u8((const uint8_t *)(src + col));
        uint8x8x4_t dp = vld4_u8((const uint8_t *)(dst + col));
        uint8x8_t sa = sp.val[3];
        if (global_alpha < 255) {
            sa = neon_div255_u16(vmull_u8(sa, vga));
        }
        uint8x8_t inv = vsub_u8(v255, sa);
        uint8x8_t nonzero = vtst_u8(sa, v255);

        uint8x8_t b0 = neon_blend_chan_8(mode, dp.val[0], sp.val[0]);
        uint8x8_t g0 = neon_blend_chan_8(mode, dp.val[1], sp.val[1]);
        uint8x8_t r0 = neon_blend_chan_8(mode, dp.val[2], sp.val[2]);

        uint8x8_t ob = neon_div255_u16(vmlal_u8(vmull_u8(b0, sa), dp.val[0], inv));
        uint8x8_t og = neon_div255_u16(vmlal_u8(vmull_u8(g0, sa), dp.val[1], inv));
        uint8x8_t or_ = neon_div255_u16(vmlal_u8(vmull_u8(r0, sa), dp.val[2], inv));

        dp.val[0] = vbsl_u8(nonzero, ob, dp.val[0]);
        dp.val[1] = vbsl_u8(nonzero, og, dp.val[1]);
        dp.val[2] = vbsl_u8(nonzero, or_, dp.val[2]);
        vst4_u8((uint8_t *)(dst + col), dp);
    }
    for (; col < w; ++col) {
        uint32_t s = zbl_scale_src_alpha(src[col], global_alpha);
        if ((s >> 24) != 0u) dst[col] = zbl_blend_pixel(mode, dst[col], s);
    }
}
#endif

#if defined(__x86_64__)
static int zc_has_avx2(void) {
    static int s_init = 0;
    static int s_has  = 0;
    if (!s_init) {
        s_init = 1;
        s_has = __builtin_cpu_supports("avx2") ? 1 : 0;
    }
    return s_has;
}

static inline __m128i x86_sse2_div255_u16(__m128i x, __m128i c128) {
    __m128i t = _mm_add_epi16(x, c128);
    return _mm_srli_epi16(_mm_add_epi16(t, _mm_srli_epi16(t, 8)), 8);
}

static inline __m128i x86_sse2_blend_chan(__m128i d4, __m128i s4, int mode,
                                            __m128i zero, __m128i ff, __m128i c128) {
    switch (mode) {
        case 0: return s4;
        case 2: return _mm_min_epu8(d4, s4);
        case 7: return _mm_max_epu8(d4, s4);
        case 10: return _mm_adds_epu8(d4, s4);
        case 19: return _mm_or_si128(_mm_subs_epu8(d4, s4), _mm_subs_epu8(s4, d4));
        case 3: {
            __m128i lo = x86_sse2_div255_u16(_mm_mullo_epi16(_mm_unpacklo_epi8(d4, zero), _mm_unpacklo_epi8(s4, zero)), c128);
            __m128i hi = x86_sse2_div255_u16(_mm_mullo_epi16(_mm_unpackhi_epi8(d4, zero), _mm_unpackhi_epi8(s4, zero)), c128);
            return _mm_packus_epi16(lo, hi);
        }
        case 8: {
            __m128i id = _mm_xor_si128(d4, ff);
            __m128i is = _mm_xor_si128(s4, ff);
            __m128i lo = x86_sse2_div255_u16(_mm_mullo_epi16(_mm_unpacklo_epi8(id, zero), _mm_unpacklo_epi8(is, zero)), c128);
            __m128i hi = x86_sse2_div255_u16(_mm_mullo_epi16(_mm_unpackhi_epi8(id, zero), _mm_unpackhi_epi8(is, zero)), c128);
            return _mm_xor_si128(_mm_packus_epi16(lo, hi), ff);
        }
        case 12:
        case 14: {
            __m128i gt127 = _mm_cmpgt_epi8(zero, (mode == 14) ? s4 : d4);
            __m128i df = _mm_xor_si128(d4, gt127);
            __m128i sf = _mm_xor_si128(s4, gt127);
            __m128i lo = x86_sse2_div255_u16(_mm_mullo_epi16(_mm_unpacklo_epi8(df, zero), _mm_slli_epi16(_mm_unpacklo_epi8(sf, zero), 1)), c128);
            __m128i hi = x86_sse2_div255_u16(_mm_mullo_epi16(_mm_unpackhi_epi8(df, zero), _mm_slli_epi16(_mm_unpackhi_epi8(sf, zero), 1)), c128);
            return _mm_xor_si128(_mm_packus_epi16(lo, hi), gt127);
        }
        default: return s4;
    }
}

static inline __m128i x86_sse2_lum4(__m128i px4, __m128i zero, __m128i w_lum, __m128i c128_32) {
    __m128i p_lo = _mm_madd_epi16(_mm_unpacklo_epi8(px4, zero), w_lum);
    __m128i p_hi = _mm_madd_epi16(_mm_unpackhi_epi8(px4, zero), w_lum);
    __m128i s_lo = _mm_add_epi32(p_lo, _mm_shuffle_epi32(p_lo, _MM_SHUFFLE(2, 3, 0, 1)));
    __m128i s_hi = _mm_add_epi32(p_hi, _mm_shuffle_epi32(p_hi, _MM_SHUFFLE(2, 3, 0, 1)));
    __m128i sum32 = (__m128i)_mm_shuffle_ps((__m128)s_lo, (__m128)s_hi, _MM_SHUFFLE(2, 0, 2, 0));
    return _mm_srli_epi32(_mm_add_epi32(sum32, c128_32), 8);
}

static void x86_sse2_blend_row32_color(uint32_t *dst, const uint32_t *src, int w, int global_alpha) {
    const __m128i zero      = _mm_setzero_si128();
    const __m128i ff        = _mm_set1_epi8(-1);
    const __m128i c128      = _mm_set1_epi16(128);
    const __m128i c128_32   = _mm_set1_epi32(128);
    const __m128i c255      = _mm_set1_epi16(255);
    const __m128i mask_rgb  = _mm_set1_epi32(0x00FFFFFF);
    const __m128i mask_rg   = _mm_set1_epi32(0x0000FFFF);
    const __m128i mask_rgb16 = _mm_setr_epi16(-1, -1, -1, 0, -1, -1, -1, 0);
    const __m128i w_lum     = _mm_setr_epi16(29, 150, 77, 0, 29, 150, 77, 0);
    const __m128i ga16      = _mm_set1_epi16((short)global_alpha);

    int col = 0;
    for (; col + 4 <= w; col += 4) {
        __m128i s4 = _mm_loadu_si128((const __m128i *)(src + col));
        int m0 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, zero)) & 0x8888;
        if (m0 == 0x8888) continue;
        int m1 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, ff)) & 0x8888;

        __m128i d4 = _mm_loadu_si128((const __m128i *)(dst + col));
        __m128i ld = x86_sse2_lum4(d4, zero, w_lum, c128_32);

        __m128i b4;
        __m128i achrom = _mm_and_si128(_mm_xor_si128(s4, _mm_srli_epi32(s4, 8)), mask_rg);
        if (_mm_movemask_epi8(_mm_cmpeq_epi32(achrom, zero)) == 0xFFFF) {
            b4 = _mm_or_si128(_mm_or_si128(ld, _mm_slli_epi32(ld, 8)), _mm_slli_epi32(ld, 16));
        } else {
            __m128i ls      = x86_sse2_lum4(s4, zero, w_lum, c128_32);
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
                for (int k = 0; k < 4; ++k) {
                    uint32_t s = zbl_scale_src_alpha(src[col + k], global_alpha);
                    if ((s >> 24) != 0u) dst[col + k] = zbl_blend_pixel(25, dst[col + k], s);
                }
                continue;
            }
            b4 = _mm_packus_epi16(t_lo, t_hi);
        }

        __m128i out4;
        if (global_alpha >= 255 && (m0 | m1) == 0x8888) {
            __m128i keep_rgb = (m1 == 0x8888) ? mask_rgb : _mm_srli_epi32(_mm_srai_epi32(s4, 31), 8);
            out4 = _mm_or_si128(_mm_and_si128(keep_rgb, b4), _mm_andnot_si128(keep_rgb, d4));
        } else {
            __m128i s_lo  = _mm_unpacklo_epi8(s4, zero);
            __m128i sa_lo = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_lo, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
            __m128i s_hi  = _mm_unpackhi_epi8(s4, zero);
            __m128i sa_hi = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_hi, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
            if (global_alpha < 255) {
                sa_lo = x86_sse2_div255_u16(_mm_mullo_epi16(sa_lo, ga16), c128);
                sa_hi = x86_sse2_div255_u16(_mm_mullo_epi16(sa_hi, ga16), c128);
            }
            __m128i d_lo = _mm_unpacklo_epi8(d4, zero);
            __m128i b_lo = _mm_unpacklo_epi8(b4, zero);
            __m128i o_lo = x86_sse2_div255_u16(_mm_add_epi16(_mm_mullo_epi16(b_lo, sa_lo),
                                                             _mm_mullo_epi16(d_lo, _mm_sub_epi16(c255, sa_lo))), c128);
            __m128i d_hi = _mm_unpackhi_epi8(d4, zero);
            __m128i b_hi = _mm_unpackhi_epi8(b4, zero);
            __m128i o_hi = x86_sse2_div255_u16(_mm_add_epi16(_mm_mullo_epi16(b_hi, sa_hi),
                                                             _mm_mullo_epi16(d_hi, _mm_sub_epi16(c255, sa_hi))), c128);
            __m128i mixed = _mm_packus_epi16(o_lo, o_hi);
            out4 = _mm_or_si128(_mm_and_si128(mixed, mask_rgb), _mm_andnot_si128(mask_rgb, d4));
        }
        _mm_storeu_si128((__m128i *)(dst + col), out4);
    }
    for (; col < w; ++col) {
        uint32_t s = zbl_scale_src_alpha(src[col], global_alpha);
        if ((s >> 24) != 0u) dst[col] = zbl_blend_pixel(25, dst[col], s);
    }
}

static void x86_sse2_blend_row32(uint32_t *dst, const uint32_t *src, int w, int mode, int global_alpha) {
    if (mode == 25) {
        x86_sse2_blend_row32_color(dst, src, w, global_alpha);
        return;
    }
    const __m128i zero     = _mm_setzero_si128();
    const __m128i ff       = _mm_set1_epi8(-1);
    const __m128i c128     = _mm_set1_epi16(128);
    const __m128i c255     = _mm_set1_epi16(255);
    const __m128i mask_rgb = _mm_set1_epi32(0x00FFFFFF);
    const __m128i ga16     = _mm_set1_epi16((short)global_alpha);

    int col = 0;
    for (; col + 4 <= w; col += 4) {
        __m128i s4 = _mm_loadu_si128((const __m128i *)(src + col));
        int m0 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, zero)) & 0x8888;
        if (m0 == 0x8888) continue;
        int m1 = _mm_movemask_epi8(_mm_cmpeq_epi8(s4, ff)) & 0x8888;

        __m128i d4 = _mm_loadu_si128((const __m128i *)(dst + col));
        __m128i b4 = x86_sse2_blend_chan(d4, s4, mode, zero, ff, c128);

        __m128i out4;
        if (global_alpha >= 255 && (m0 | m1) == 0x8888) {
            __m128i keep_rgb = (m1 == 0x8888) ? mask_rgb : _mm_srli_epi32(_mm_srai_epi32(s4, 31), 8);
            out4 = _mm_or_si128(_mm_and_si128(keep_rgb, b4), _mm_andnot_si128(keep_rgb, d4));
        } else {
            __m128i s_lo  = _mm_unpacklo_epi8(s4, zero);
            __m128i sa_lo = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_lo, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
            __m128i s_hi  = _mm_unpackhi_epi8(s4, zero);
            __m128i sa_hi = _mm_shufflehi_epi16(_mm_shufflelo_epi16(s_hi, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
            if (global_alpha < 255) {
                sa_lo = x86_sse2_div255_u16(_mm_mullo_epi16(sa_lo, ga16), c128);
                sa_hi = x86_sse2_div255_u16(_mm_mullo_epi16(sa_hi, ga16), c128);
            }
            __m128i d_lo = _mm_unpacklo_epi8(d4, zero);
            __m128i b_lo = _mm_unpacklo_epi8(b4, zero);
            __m128i o_lo = x86_sse2_div255_u16(_mm_add_epi16(_mm_mullo_epi16(b_lo, sa_lo),
                                                             _mm_mullo_epi16(d_lo, _mm_sub_epi16(c255, sa_lo))), c128);
            __m128i d_hi = _mm_unpackhi_epi8(d4, zero);
            __m128i b_hi = _mm_unpackhi_epi8(b4, zero);
            __m128i o_hi = x86_sse2_div255_u16(_mm_add_epi16(_mm_mullo_epi16(b_hi, sa_hi),
                                                             _mm_mullo_epi16(d_hi, _mm_sub_epi16(c255, sa_hi))), c128);
            __m128i mixed = _mm_packus_epi16(o_lo, o_hi);
            out4 = _mm_or_si128(_mm_and_si128(mixed, mask_rgb), _mm_andnot_si128(mask_rgb, d4));
        }
        _mm_storeu_si128((__m128i *)(dst + col), out4);
    }
    for (; col < w; ++col) {
        uint32_t s = zbl_scale_src_alpha(src[col], global_alpha);
        if ((s >> 24) != 0u) dst[col] = zbl_blend_pixel(mode, dst[col], s);
    }
}

static inline __attribute__((target("avx2"), always_inline)) __m256i x86_avx2_div255_u16(__m256i x, __m256i c128) {
    __m256i t = _mm256_add_epi16(x, c128);
    return _mm256_srli_epi16(_mm256_add_epi16(t, _mm256_srli_epi16(t, 8)), 8);
}

static inline __attribute__((target("avx2"), always_inline)) __m256i x86_avx2_blend_chan(
    __m256i d8, __m256i s8, int mode, __m256i zero, __m256i ff, __m256i c128) {
    switch (mode) {
        case 0: return s8;
        case 2: return _mm256_min_epu8(d8, s8);
        case 7: return _mm256_max_epu8(d8, s8);
        case 10: return _mm256_adds_epu8(d8, s8);
        case 19: return _mm256_or_si256(_mm256_subs_epu8(d8, s8), _mm256_subs_epu8(s8, d8));
        case 3: {
            __m256i lo = x86_avx2_div255_u16(_mm256_mullo_epi16(_mm256_unpacklo_epi8(d8, zero), _mm256_unpacklo_epi8(s8, zero)), c128);
            __m256i hi = x86_avx2_div255_u16(_mm256_mullo_epi16(_mm256_unpackhi_epi8(d8, zero), _mm256_unpackhi_epi8(s8, zero)), c128);
            return _mm256_packus_epi16(lo, hi);
        }
        case 8: {
            __m256i id = _mm256_xor_si256(d8, ff);
            __m256i is = _mm256_xor_si256(s8, ff);
            __m256i lo = x86_avx2_div255_u16(_mm256_mullo_epi16(_mm256_unpacklo_epi8(id, zero), _mm256_unpacklo_epi8(is, zero)), c128);
            __m256i hi = x86_avx2_div255_u16(_mm256_mullo_epi16(_mm256_unpackhi_epi8(id, zero), _mm256_unpackhi_epi8(is, zero)), c128);
            return _mm256_xor_si256(_mm256_packus_epi16(lo, hi), ff);
        }
        case 12:
        case 14: {
            __m256i gt127 = _mm256_cmpgt_epi8(zero, (mode == 14) ? s8 : d8);
            __m256i df = _mm256_xor_si256(d8, gt127);
            __m256i sf = _mm256_xor_si256(s8, gt127);
            __m256i lo = x86_avx2_div255_u16(_mm256_mullo_epi16(_mm256_unpacklo_epi8(df, zero), _mm256_slli_epi16(_mm256_unpacklo_epi8(sf, zero), 1)), c128);
            __m256i hi = x86_avx2_div255_u16(_mm256_mullo_epi16(_mm256_unpackhi_epi8(df, zero), _mm256_slli_epi16(_mm256_unpackhi_epi8(sf, zero), 1)), c128);
            return _mm256_xor_si256(_mm256_packus_epi16(lo, hi), gt127);
        }
        default: return s8;
    }
}

static inline __attribute__((target("avx2"), always_inline)) __m256i x86_avx2_lum8(
    __m256i px8, __m256i zero, __m256i w_lum, __m256i c128_32) {
    __m256i p_lo = _mm256_madd_epi16(_mm256_unpacklo_epi8(px8, zero), w_lum);
    __m256i p_hi = _mm256_madd_epi16(_mm256_unpackhi_epi8(px8, zero), w_lum);
    __m256i s_lo = _mm256_add_epi32(p_lo, _mm256_shuffle_epi32(p_lo, _MM_SHUFFLE(2, 3, 0, 1)));
    __m256i s_hi = _mm256_add_epi32(p_hi, _mm256_shuffle_epi32(p_hi, _MM_SHUFFLE(2, 3, 0, 1)));
    __m256i sum32 = (__m256i)_mm256_shuffle_ps((__m256)s_lo, (__m256)s_hi, _MM_SHUFFLE(2, 0, 2, 0));
    return _mm256_srli_epi32(_mm256_add_epi32(sum32, c128_32), 8);
}

static __attribute__((target("avx2"))) void x86_avx2_blend_row32_color(
    uint32_t *dst, const uint32_t *src, int w, int global_alpha) {
    const __m256i zero       = _mm256_setzero_si256();
    const __m256i ff         = _mm256_set1_epi8(-1);
    const __m256i c128       = _mm256_set1_epi16(128);
    const __m256i c128_32    = _mm256_set1_epi32(128);
    const __m256i c255       = _mm256_set1_epi16(255);
    const __m256i mask_rgb   = _mm256_set1_epi32(0x00FFFFFF);
    const __m256i mask_rg    = _mm256_set1_epi32(0x0000FFFF);
    const __m256i mask_rgb16 = _mm256_setr_epi16(
        -1, -1, -1, 0, -1, -1, -1, 0,
        -1, -1, -1, 0, -1, -1, -1, 0);
    const __m256i w_lum      = _mm256_setr_epi16(
        29, 150, 77, 0, 29, 150, 77, 0,
        29, 150, 77, 0, 29, 150, 77, 0);
    const __m256i ga16       = _mm256_set1_epi16((short)global_alpha);

    int col = 0;
    for (; col + 8 <= w; col += 8) {
        __m256i s8 = _mm256_loadu_si256((const __m256i *)(src + col));
        uint32_t m0 = (uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(s8, zero)) & 0x88888888u;
        if (m0 == 0x88888888u) continue;
        uint32_t m1 = (uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(s8, ff)) & 0x88888888u;

        __m256i d8 = _mm256_loadu_si256((const __m256i *)(dst + col));
        __m256i ld = x86_avx2_lum8(d8, zero, w_lum, c128_32);

        __m256i b8;
        __m256i achrom = _mm256_and_si256(_mm256_xor_si256(s8, _mm256_srli_epi32(s8, 8)), mask_rg);
        if (_mm256_movemask_epi8(_mm256_cmpeq_epi32(achrom, zero)) == -1) {
            b8 = _mm256_or_si256(_mm256_or_si256(ld, _mm256_slli_epi32(ld, 8)), _mm256_slli_epi32(ld, 16));
        } else {
            __m256i ls      = x86_avx2_lum8(s8, zero, w_lum, c128_32);
            __m256i d_lum32 = _mm256_sub_epi32(ld, ls);
            __m256i d16     = _mm256_packs_epi32(d_lum32, d_lum32);
            __m256i drep    = _mm256_unpacklo_epi16(d16, d16);
            __m256i d_lo    = _mm256_and_si256(_mm256_unpacklo_epi32(drep, drep), mask_rgb16);
            __m256i d_hi    = _mm256_and_si256(_mm256_unpackhi_epi32(drep, drep), mask_rgb16);
            __m256i s_rgb   = _mm256_and_si256(s8, mask_rgb);
            __m256i t_lo    = _mm256_add_epi16(_mm256_unpacklo_epi8(s_rgb, zero), d_lo);
            __m256i t_hi    = _mm256_add_epi16(_mm256_unpackhi_epi8(s_rgb, zero), d_hi);
            __m256i oob     = _mm256_or_si256(
                _mm256_or_si256(_mm256_cmpgt_epi16(zero, t_lo), _mm256_cmpgt_epi16(t_lo, c255)),
                _mm256_or_si256(_mm256_cmpgt_epi16(zero, t_hi), _mm256_cmpgt_epi16(t_hi, c255)));
            if (_mm256_movemask_epi8(oob) != 0) {
                for (int k = 0; k < 8; ++k) {
                    uint32_t s = zbl_scale_src_alpha(src[col + k], global_alpha);
                    if ((s >> 24) != 0u) dst[col + k] = zbl_blend_pixel(25, dst[col + k], s);
                }
                continue;
            }
            b8 = _mm256_packus_epi16(t_lo, t_hi);
        }

        __m256i out8;
        if (global_alpha >= 255 && (m0 | m1) == 0x88888888u) {
            __m256i keep_rgb = (m1 == 0x88888888u) ? mask_rgb : _mm256_srli_epi32(_mm256_srai_epi32(s8, 31), 8);
            out8 = _mm256_or_si256(_mm256_and_si256(keep_rgb, b8), _mm256_andnot_si256(keep_rgb, d8));
        } else {
            __m256i s_lo  = _mm256_unpacklo_epi8(s8, zero);
            __m256i sa_lo = _mm256_shufflehi_epi16(_mm256_shufflelo_epi16(s_lo, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
            __m256i s_hi  = _mm256_unpackhi_epi8(s8, zero);
            __m256i sa_hi = _mm256_shufflehi_epi16(_mm256_shufflelo_epi16(s_hi, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
            if (global_alpha < 255) {
                sa_lo = x86_avx2_div255_u16(_mm256_mullo_epi16(sa_lo, ga16), c128);
                sa_hi = x86_avx2_div255_u16(_mm256_mullo_epi16(sa_hi, ga16), c128);
            }
            __m256i d_lo = _mm256_unpacklo_epi8(d8, zero);
            __m256i b_lo = _mm256_unpacklo_epi8(b8, zero);
            __m256i o_lo = x86_avx2_div255_u16(_mm256_add_epi16(_mm256_mullo_epi16(b_lo, sa_lo),
                                                                _mm256_mullo_epi16(d_lo, _mm256_sub_epi16(c255, sa_lo))), c128);
            __m256i d_hi = _mm256_unpackhi_epi8(d8, zero);
            __m256i b_hi = _mm256_unpackhi_epi8(b8, zero);
            __m256i o_hi = x86_avx2_div255_u16(_mm256_add_epi16(_mm256_mullo_epi16(b_hi, sa_hi),
                                                                _mm256_mullo_epi16(d_hi, _mm256_sub_epi16(c255, sa_hi))), c128);
            __m256i mixed = _mm256_packus_epi16(o_lo, o_hi);
            out8 = _mm256_or_si256(_mm256_and_si256(mixed, mask_rgb), _mm256_andnot_si256(mask_rgb, d8));
        }
        _mm256_storeu_si256((__m256i *)(dst + col), out8);
    }
    if (col < w) {
        x86_sse2_blend_row32_color(dst + col, src + col, w - col, global_alpha);
    }
}

static __attribute__((target("avx2"))) void x86_avx2_blend_row32(
    uint32_t *dst, const uint32_t *src, int w, int mode, int global_alpha) {
    if (mode == 25) {
        x86_avx2_blend_row32_color(dst, src, w, global_alpha);
        return;
    }
    const __m256i zero     = _mm256_setzero_si256();
    const __m256i ff       = _mm256_set1_epi8(-1);
    const __m256i c128     = _mm256_set1_epi16(128);
    const __m256i c255     = _mm256_set1_epi16(255);
    const __m256i mask_rgb = _mm256_set1_epi32(0x00FFFFFF);
    const __m256i ga16     = _mm256_set1_epi16((short)global_alpha);

    int col = 0;
    for (; col + 8 <= w; col += 8) {
        __m256i s8 = _mm256_loadu_si256((const __m256i *)(src + col));
        uint32_t m0 = (uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(s8, zero)) & 0x88888888u;
        if (m0 == 0x88888888u) continue;
        uint32_t m1 = (uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(s8, ff)) & 0x88888888u;

        __m256i d8 = _mm256_loadu_si256((const __m256i *)(dst + col));
        __m256i b8 = x86_avx2_blend_chan(d8, s8, mode, zero, ff, c128);

        __m256i out8;
        if (global_alpha >= 255 && (m0 | m1) == 0x88888888u) {
            __m256i keep_rgb = (m1 == 0x88888888u) ? mask_rgb : _mm256_srli_epi32(_mm256_srai_epi32(s8, 31), 8);
            out8 = _mm256_or_si256(_mm256_and_si256(keep_rgb, b8), _mm256_andnot_si256(keep_rgb, d8));
        } else {
            __m256i s_lo  = _mm256_unpacklo_epi8(s8, zero);
            __m256i sa_lo = _mm256_shufflehi_epi16(_mm256_shufflelo_epi16(s_lo, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
            __m256i s_hi  = _mm256_unpackhi_epi8(s8, zero);
            __m256i sa_hi = _mm256_shufflehi_epi16(_mm256_shufflelo_epi16(s_hi, _MM_SHUFFLE(3, 3, 3, 3)), _MM_SHUFFLE(3, 3, 3, 3));
            if (global_alpha < 255) {
                sa_lo = x86_avx2_div255_u16(_mm256_mullo_epi16(sa_lo, ga16), c128);
                sa_hi = x86_avx2_div255_u16(_mm256_mullo_epi16(sa_hi, ga16), c128);
            }
            __m256i d_lo = _mm256_unpacklo_epi8(d8, zero);
            __m256i b_lo = _mm256_unpacklo_epi8(b8, zero);
            __m256i o_lo = x86_avx2_div255_u16(_mm256_add_epi16(_mm256_mullo_epi16(b_lo, sa_lo),
                                                                _mm256_mullo_epi16(d_lo, _mm256_sub_epi16(c255, sa_lo))), c128);
            __m256i d_hi = _mm256_unpackhi_epi8(d8, zero);
            __m256i b_hi = _mm256_unpackhi_epi8(b8, zero);
            __m256i o_hi = x86_avx2_div255_u16(_mm256_add_epi16(_mm256_mullo_epi16(b_hi, sa_hi),
                                                                _mm256_mullo_epi16(d_hi, _mm256_sub_epi16(c255, sa_hi))), c128);
            __m256i mixed = _mm256_packus_epi16(o_lo, o_hi);
            out8 = _mm256_or_si256(_mm256_and_si256(mixed, mask_rgb), _mm256_andnot_si256(mask_rgb, d8));
        }
        _mm256_storeu_si256((__m256i *)(dst + col), out8);
    }
    if (col < w) {
        x86_sse2_blend_row32(dst + col, src + col, w - col, mode, global_alpha);
    }
}
#endif

static void zbl_blend_rows_range(
    uint8_t *surf_ptr, int32_t pitch, const uint32_t *src_bits, int32_t img_w,
    int32_t x1, int32_t y1, int32_t blit_w, int32_t src_sx, int32_t src_sy,
    int32_t row_start, int32_t row_end, int32_t mode, int32_t global_alpha, int is_simd_mode)
{
    (void)is_simd_mode;
    for (int32_t row = row_start; row < row_end; ++row) {
        uint32_t *dst_row = (uint32_t *)(surf_ptr + (size_t)(y1 + row) * (size_t)pitch) + x1;
        const uint32_t *src_row = src_bits + (size_t)(src_sy + row) * (size_t)img_w + src_sx;
#if defined(__aarch64__)
        if (is_simd_mode) {
            neon_blend_row32(dst_row, src_row, blit_w, mode, global_alpha);
            continue;
        }
#elif defined(__x86_64__)
        if (is_simd_mode) {
            if (zc_has_avx2()) {
                x86_avx2_blend_row32(dst_row, src_row, blit_w, mode, global_alpha);
            } else {
                x86_sse2_blend_row32(dst_row, src_row, blit_w, mode, global_alpha);
            }
            continue;
        }
#endif
        int32_t col = 0;
        for (; col + 4 <= blit_w; ) {
            if (((src_row[col] | src_row[col+1] | src_row[col+2] | src_row[col+3]) & 0xFF000000u) == 0u) {
                col += 4;
                continue;
            }
            for (int k = 0; k < 4; ++k, ++col) {
                uint32_t s = zbl_scale_src_alpha(src_row[col], global_alpha);
                if ((s >> 24) != 0u) dst_row[col] = zbl_blend_pixel(mode, dst_row[col], s);
            }
        }
        for (; col < blit_w; ++col) {
            uint32_t s = zbl_scale_src_alpha(src_row[col], global_alpha);
            if ((s >> 24) != 0u) dst_row[col] = zbl_blend_pixel(mode, dst_row[col], s);
        }
    }
}

#if !defined(ZC_DISABLE_BLEND_THREADS)
#define ZC_BLEND_WORKERS 3
typedef struct ZcBlendPool {
    pthread_mutex_t mtx;
    pthread_cond_t  job_cond;
    pthread_cond_t  done_cond;
    uint32_t        job_gen;
    int             pending;
    uint8_t        *surf_ptr;
    int32_t         pitch;
    const uint32_t *src_bits;
    int32_t         img_w;
    int32_t         x1;
    int32_t         y1;
    int32_t         blit_w;
    int32_t         blit_h;
    int32_t         src_sx;
    int32_t         src_sy;
    int32_t         mode;
    int32_t         global_alpha;
    int             is_simd_mode;
} ZcBlendPool;

static ZcBlendPool    g_zbl_pool = { .mtx = PTHREAD_MUTEX_INITIALIZER, .job_cond = PTHREAD_COND_INITIALIZER, .done_cond = PTHREAD_COND_INITIALIZER };
static pthread_once_t g_zbl_pool_once = PTHREAD_ONCE_INIT;
static volatile int   g_zbl_pool_busy = 0;

static void *zbl_pool_worker(void *arg) {
    int wid = (int)(intptr_t)arg;
    uint32_t seen_gen = 0u;
    for (;;) {
        pthread_mutex_lock(&g_zbl_pool.mtx);
        while (g_zbl_pool.job_gen == seen_gen) {
            pthread_cond_wait(&g_zbl_pool.job_cond, &g_zbl_pool.mtx);
        }
        seen_gen = g_zbl_pool.job_gen;
        uint8_t        *surf_ptr     = g_zbl_pool.surf_ptr;
        int32_t         pitch        = g_zbl_pool.pitch;
        const uint32_t *src_bits     = g_zbl_pool.src_bits;
        int32_t         img_w        = g_zbl_pool.img_w;
        int32_t         x1           = g_zbl_pool.x1;
        int32_t         y1           = g_zbl_pool.y1;
        int32_t         blit_w       = g_zbl_pool.blit_w;
        int32_t         blit_h       = g_zbl_pool.blit_h;
        int32_t         src_sx       = g_zbl_pool.src_sx;
        int32_t         src_sy       = g_zbl_pool.src_sy;
        int32_t         mode         = g_zbl_pool.mode;
        int32_t         global_alpha = g_zbl_pool.global_alpha;
        int             is_simd_mode = g_zbl_pool.is_simd_mode;
        pthread_mutex_unlock(&g_zbl_pool.mtx);

        int32_t r0 = ((wid + 1) * blit_h) / (ZC_BLEND_WORKERS + 1);
        int32_t r1 = ((wid + 2) * blit_h) / (ZC_BLEND_WORKERS + 1);
        if (r1 > r0) {
            zbl_blend_rows_range(surf_ptr, pitch, src_bits, img_w, x1, y1,
                                 blit_w, src_sx, src_sy, r0, r1, mode, global_alpha, is_simd_mode);
        }

        if (__atomic_sub_fetch(&g_zbl_pool.pending, 1, __ATOMIC_ACQ_REL) == 0) {
            pthread_mutex_lock(&g_zbl_pool.mtx);
            pthread_cond_signal(&g_zbl_pool.done_cond);
            pthread_mutex_unlock(&g_zbl_pool.mtx);
        }
    }
    return NULL;
}

static void zbl_pool_init_once(void) {
    for (int i = 0; i < ZC_BLEND_WORKERS; ++i) {
        pthread_t tid;
        if (pthread_create(&tid, NULL, zbl_pool_worker, (void *)(intptr_t)i) == 0) {
            pthread_detach(tid);
        }
    }
}
#endif

static void hook_zumablends_blend_rect(ZcCpu *c) {
    if (__builtin_expect(c->eip != g_zbl_blend_rect_va || !c->shim, 0)) {
        BLIT_STAT(g_zbl_fb);
        zc_call_va_bypass_hook(c, g_zbl_blend_rect_va);
        return;
    }

    uint32_t surf_va     = c->eax;
    int32_t  pitch       = (int32_t)c->edx;
    int32_t  bpp         = (int32_t)c->ecx;
    uint32_t sp          = c->esp + 4u;
    int32_t  is_565      = (int32_t)zc_rd32(c->mem, sp + 0x00u);
    int32_t  surf_w      = (int32_t)zc_rd32(c->mem, sp + 0x04u);
    int32_t  surf_h      = (int32_t)zc_rd32(c->mem, sp + 0x08u);
    uint32_t src_bits_va =           zc_rd32(c->mem, sp + 0x0Cu);
    int32_t  img_w       = (int32_t)zc_rd32(c->mem, sp + 0x10u);
    int32_t  img_h       = (int32_t)zc_rd32(c->mem, sp + 0x14u);
    int32_t  draw_x      = (int32_t)zc_rd32(c->mem, sp + 0x18u);
    int32_t  draw_y      = (int32_t)zc_rd32(c->mem, sp + 0x1Cu);
    int32_t  dst_rw      = (int32_t)zc_rd32(c->mem, sp + 0x20u);
    int32_t  dst_rh      = (int32_t)zc_rd32(c->mem, sp + 0x24u);
    int32_t  src_x       = (int32_t)zc_rd32(c->mem, sp + 0x28u);
    int32_t  src_y       = (int32_t)zc_rd32(c->mem, sp + 0x2Cu);
    int32_t  src_rw      = (int32_t)zc_rd32(c->mem, sp + 0x30u);
    int32_t  src_rh      = (int32_t)zc_rd32(c->mem, sp + 0x34u);
    int32_t  x1          = (int32_t)zc_rd32(c->mem, sp + 0x38u);
    int32_t  y1          = (int32_t)zc_rd32(c->mem, sp + 0x3Cu);
    int32_t  blit_w      = (int32_t)zc_rd32(c->mem, sp + 0x40u);
    int32_t  blit_h      = (int32_t)zc_rd32(c->mem, sp + 0x44u);
    int32_t  mode        = (int32_t)zc_rd32(c->mem, sp + 0x48u);
    (void)is_565;

    if (!surf_va || pitch <= 0) {
        c->eax = 0u;
        uint32_t ret = zc_rd32(c->mem, c->esp);
        c->esp += 4u;
        c->eip = ret;
        return;
    }

    if (bpp != 32 || surf_w <= 0 || surf_h <= 0 || img_w <= 0 || img_h <= 0 ||
        !guest_range_ok(c, surf_va, (uint32_t)((uint64_t)pitch * (uint64_t)surf_h)) ||
        !guest_range_ok(c, src_bits_va, (uint32_t)((uint64_t)img_w * (uint64_t)img_h * 4ULL))) {
        BLIT_STAT(g_zbl_fb);
        zc_call_va_bypass_hook(c, g_zbl_blend_rect_va);
        return;
    }

    BLIT_STAT(g_zbl_fast);

    int32_t global_alpha = 255 - ((mode >> 8) & 0xFF);
    mode &= 0xFF;
    int32_t ok = 1;
    if (global_alpha <= 0) {
        c->eax = (uint32_t)ok;
        uint32_t ret = zc_rd32(c->mem, c->esp);
        c->esp += 4u;
        c->eip = ret;
        return;
    }

    if (x1 + blit_w > surf_w) blit_w = surf_w - x1;
    if (y1 + blit_h > surf_h) blit_h = surf_h - y1;
    if (blit_w > 0 && blit_h > 0) {
        int one_to_one = (dst_rw == src_rw && dst_rh == src_rh);
        int32_t src_sx = src_x + (x1 - draw_x);
        int32_t src_sy = src_y + (y1 - draw_y);
        if (one_to_one) {
            if (src_sx < 0) { x1 -= src_sx; blit_w += src_sx; src_sx = 0; }
            if (src_sy < 0) { y1 -= src_sy; blit_h += src_sy; src_sy = 0; }
            if (src_sx + blit_w > img_w) blit_w = img_w - src_sx;
            if (src_sy + blit_h > img_h) blit_h = img_h - src_sy;
        }
        if (blit_w > 0 && blit_h > 0) {
            uint8_t *surf_ptr = c->mem + surf_va;
            const uint32_t *src_bits = (const uint32_t *)(c->mem + src_bits_va);
            if (one_to_one) {
#if defined(__aarch64__) || defined(__x86_64__)
                int is_simd_mode = (mode == 0 || mode == 2 || mode == 3 || mode == 7 ||
                                    mode == 8 || mode == 10 || mode == 12 || mode == 14 ||
                                    mode == 19 || mode == 25);
#else
                int is_simd_mode = 0;
#endif
#if !defined(ZC_DISABLE_BLEND_THREADS)
                if (blit_h >= 128 && (int64_t)blit_w * (int64_t)blit_h >= 131072 &&
                    __atomic_exchange_n(&g_zbl_pool_busy, 1, __ATOMIC_ACQUIRE) == 0) {
                    pthread_once(&g_zbl_pool_once, zbl_pool_init_once);
                    pthread_mutex_lock(&g_zbl_pool.mtx);
                    g_zbl_pool.surf_ptr     = surf_ptr;
                    g_zbl_pool.pitch        = pitch;
                    g_zbl_pool.src_bits     = src_bits;
                    g_zbl_pool.img_w        = img_w;
                    g_zbl_pool.x1           = x1;
                    g_zbl_pool.y1           = y1;
                    g_zbl_pool.blit_w       = blit_w;
                    g_zbl_pool.blit_h       = blit_h;
                    g_zbl_pool.src_sx       = src_sx;
                    g_zbl_pool.src_sy       = src_sy;
                    g_zbl_pool.mode         = mode;
                    g_zbl_pool.global_alpha = global_alpha;
                    g_zbl_pool.is_simd_mode = is_simd_mode;
                    __atomic_store_n(&g_zbl_pool.pending, ZC_BLEND_WORKERS, __ATOMIC_RELEASE);
                    g_zbl_pool.job_gen++;
                    pthread_cond_broadcast(&g_zbl_pool.job_cond);
                    pthread_mutex_unlock(&g_zbl_pool.mtx);

                    int32_t r1 = blit_h / (ZC_BLEND_WORKERS + 1);
                    if (r1 > 0) {
                        zbl_blend_rows_range(surf_ptr, pitch, src_bits, img_w, x1, y1,
                                             blit_w, src_sx, src_sy, 0, r1, mode, global_alpha, is_simd_mode);
                    }
                    if (__atomic_load_n(&g_zbl_pool.pending, __ATOMIC_ACQUIRE) > 0) {
                        pthread_mutex_lock(&g_zbl_pool.mtx);
                        while (__atomic_load_n(&g_zbl_pool.pending, __ATOMIC_ACQUIRE) > 0) {
                            pthread_cond_wait(&g_zbl_pool.done_cond, &g_zbl_pool.mtx);
                        }
                        pthread_mutex_unlock(&g_zbl_pool.mtx);
                    }
                    __atomic_store_n(&g_zbl_pool_busy, 0, __ATOMIC_RELEASE);
                } else
#endif
                {
                    zbl_blend_rows_range(surf_ptr, pitch, src_bits, img_w, x1, y1,
                                         blit_w, src_sx, src_sy, 0, blit_h, mode, global_alpha, is_simd_mode);
                }
            } else if (dst_rw > 0 && dst_rh > 0) {
                for (int32_t row = 0; row < blit_h; ++row) {
                    int32_t sy_ = src_y + ((y1 + row - draw_y) * src_rh) / dst_rh;
                    if (sy_ < 0) sy_ = 0;
                    if (sy_ >= img_h) sy_ = img_h - 1;
                    uint32_t *dst_row = (uint32_t *)(surf_ptr + (size_t)(y1 + row) * (size_t)pitch) + x1;
                    const uint32_t *src_row = src_bits + (size_t)sy_ * (size_t)img_w;
                    for (int32_t col = 0; col < blit_w; ++col) {
                        int32_t sx_ = src_x + ((x1 + col - draw_x) * src_rw) / dst_rw;
                        if (sx_ < 0) sx_ = 0;
                        if (sx_ >= img_w) sx_ = img_w - 1;
                        uint32_t s = zbl_scale_src_alpha(src_row[sx_], global_alpha);
                        dst_row[col] = zbl_blend_pixel(mode, dst_row[col], s);
                    }
                }
            }
        }
    }

    c->eax = (uint32_t)ok;
    uint32_t ret = zc_rd32(c->mem, c->esp);
    c->esp += 4u;
    c->eip = ret;
}

/* =========================================================================
 * Native ARM64 Hooks: AdditiveFillRect, MemoryImage::Blt, libjpeg, zt_upload
 * ========================================================================= */

/* DDImage::AdditiveFillRect (__thiscall: const Rect& rect, const Color& color) */
static void hook_DDImage_AdditiveFillRect(ZcCpu *c) {
    if (__builtin_expect(zc_arena_is_va_patched(c->arena, g_syms.va_additive_fillrect) ||
                         c->eip != g_syms.va_additive_fillrect || !c->shim, 0)) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_fillrect);
        return;
    }

    uint32_t dst_va   = c->ecx;
    uint32_t rect_va  = zc_rd32(c->mem, c->esp + 4u);
    uint32_t color_va = zc_rd32(c->mem, c->esp + 8u);
    if (!guest_range_ok(c, dst_va, ZC_MIN_DD_IMAGE_SIZE) ||
        !guest_range_ok(c, rect_va, 16u) ||
        !guest_range_ok(c, color_va, 16u)) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_fillrect);
        return;
    }

    uint8_t *dst_obj = c->mem + dst_va;
    if (dst_obj[ZC_OFF_DD_NOLOCK] != 0u) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_fillrect);
        return;
    }

    uint32_t surf_obj_va = zc_rd32(dst_obj, ZC_OFF_DD_SURF);
    int32_t  lock_count  = (int32_t)zc_rd32(dst_obj, ZC_OFF_DD_LOCKCNT);
    uint32_t dst_bpp     = zc_rd32(dst_obj, ZC_OFF_DD_BPP);
    uint32_t rmask       = zc_rd32(dst_obj, ZC_OFF_DD_RMASK);
    uint32_t gmask       = zc_rd32(dst_obj, ZC_OFF_DD_GMASK);
    uint32_t bmask       = zc_rd32(dst_obj, ZC_OFF_DD_BMASK);
    if (!surf_obj_va || dst_bpp != 32u ||
        rmask != 0x00FF0000u || gmask != 0x0000FF00u || bmask != 0x000000FFu) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_fillrect);
        return;
    }

    const ZcNativeDdSurface *dst_sf = find_dd_surface(c->shim, surf_obj_va);
    if (!dst_sf || !dst_sf->pixels_va ||
        (lock_count <= 0 && (dst_sf->is_primary)) ||
        !guest_range_ok(c, dst_sf->pixels_va, dst_sf->pitch * dst_sf->height)) {
        zc_call_va_bypass_hook(c, g_syms.va_additive_fillrect);
        return;
    }

    BLIT_STAT(g_afr_fast);

    int32_t rx = (int32_t)zc_rd32(c->mem, rect_va + 0u);
    int32_t ry = (int32_t)zc_rd32(c->mem, rect_va + 4u);
    int32_t rw = (int32_t)zc_rd32(c->mem, rect_va + 8u);
    int32_t rh = (int32_t)zc_rd32(c->mem, rect_va + 12u);

    int32_t dw = (int32_t)dst_sf->width;
    int32_t dh = (int32_t)dst_sf->height;
    if (rx < 0) { rw += rx; rx = 0; }
    if (ry < 0) { rh += ry; ry = 0; }
    if (rx + rw > dw) rw = dw - rx;
    if (ry + rh > dh) rh = dh - ry;

    int32_t cr = (int32_t)zc_rd32(c->mem, color_va + 0u);
    int32_t cg = (int32_t)zc_rd32(c->mem, color_va + 4u);
    int32_t cb = (int32_t)zc_rd32(c->mem, color_va + 8u);
    int32_t ca = (int32_t)zc_rd32(c->mem, color_va + 12u);

    if (rw > 0 && rh > 0 && ca > 0) {
        if (cr < 0) cr = 0; else if (cr > 255) cr = 255;
        if (cg < 0) cg = 0; else if (cg > 255) cg = 255;
        if (cb < 0) cb = 0; else if (cb > 255) cb = 255;
        if (ca > 255) ca = 255;

        uint32_t radd = (uint32_t)((cr * ca + 128) >> 8);
        uint32_t gadd = (uint32_t)((cg * ca + 128) >> 8);
        uint32_t badd = (uint32_t)((cb * ca + 128) >> 8);
        uint32_t add_px = (radd << 16) | (gadd << 8) | badd;

        uint32_t dst_stride = dst_sf->pitch >> 2;
        uint32_t *drow = (uint32_t *)(c->mem + dst_sf->pixels_va) + (size_t)ry * dst_stride + (size_t)rx;
#if defined(__aarch64__)
        uint8x16_t vadd = vreinterpretq_u8_u32(vdupq_n_u32(add_px));
#endif
        for (int32_t y = 0; y < rh; ++y) {
            int32_t x = 0;
#if defined(__aarch64__)
            for (; x + 4 <= rw; x += 4) {
                uint8x16_t vd = vld1q_u8((const uint8_t *)(drow + x));
                vd = vqaddq_u8(vd, vadd);
                vst1q_u8((uint8_t *)(drow + x), vd);
            }
#endif
            for (; x < rw; ++x) {
                uint32_t d = drow[x];
                uint32_t r = ((d >> 16) & 0xFFu) + radd; if (r > 255u) r = 255u;
                uint32_t g = ((d >> 8)  & 0xFFu) + gadd; if (g > 255u) g = 255u;
                uint32_t b = ( d        & 0xFFu) + badd; if (b > 255u) b = 255u;
                drow[x] = (r << 16) | (g << 8) | b;
            }
            drow += dst_stride;
        }
    }

    uint32_t ret_eip = zc_rd32(c->mem, c->esp);
    c->esp += 12u;
    c->eip = ret_eip;
}

/* MemoryImage::Blt (__thiscall: Image *src, int x, int y, Rect& srcRect, Color& color, int drawMode) */
static void hook_MemoryImage_Blt(ZcCpu *c) {
    if (__builtin_expect(zc_arena_is_va_patched(c->arena, g_syms.va_mem_blt) ||
                         c->eip != g_syms.va_mem_blt || !c->shim, 0)) {
        zc_call_va_bypass_hook(c, g_syms.va_mem_blt);
        return;
    }

    uint32_t dst_va   = c->ecx;
    uint32_t src_va   = zc_rd32(c->mem, c->esp + 4u);
    int32_t  dst_x    = (int32_t)zc_rd32(c->mem, c->esp + 8u);
    int32_t  dst_y    = (int32_t)zc_rd32(c->mem, c->esp + 12u);
    uint32_t rect_va  = zc_rd32(c->mem, c->esp + 16u);
    uint32_t color_va = zc_rd32(c->mem, c->esp + 20u);
    int32_t  draw_mod = (int32_t)zc_rd32(c->mem, c->esp + 24u);

    if (draw_mod != 0 && draw_mod != 1) {
        uint32_t ret_eip = zc_rd32(c->mem, c->esp);
        c->esp += 28u;
        c->eip = ret_eip;
        return;
    }

    if (!guest_range_ok(c, dst_va, ZC_MIN_MEM_IMAGE_SIZE) || !guest_range_ok(c, src_va, ZC_MIN_MEM_IMAGE_SIZE) ||
        !guest_range_ok(c, rect_va, 16u) || !guest_range_ok(c, color_va, 16u)) {
        zc_call_va_bypass_hook(c, g_syms.va_mem_blt);
        return;
    }

    int32_t cr = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 0u));
    int32_t cg = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 4u));
    int32_t cb = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 8u));
    int32_t ca = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 12u));
    if (draw_mod != 0 && draw_mod != 1) {
        zc_call_va_bypass_hook(c, g_syms.va_mem_blt);
        return;
    }

    uint8_t *dst_obj = c->mem + dst_va;
    uint8_t *src_obj = c->mem + src_va;
    uint32_t dst_vt  = zc_rd32(dst_obj, 0u);
    uint32_t src_vt  = zc_rd32(src_obj, 0u);
    if ((dst_vt != g_syms.va_mem_img_vt && dst_vt != g_syms.va_dd_img_vt) ||
        (src_vt != g_syms.va_mem_img_vt && src_vt != g_syms.va_dd_img_vt)) {
        zc_call_va_bypass_hook(c, g_syms.va_mem_blt);
        return;
    }

    int32_t dw = (int32_t)zc_rd32(dst_obj, ZC_OFF_IM_W);
    int32_t dh = (int32_t)zc_rd32(dst_obj, ZC_OFF_IM_H);
    uint32_t dst_bits_va = zc_rd32(dst_obj, ZC_OFF_IM_BITS);
    uint32_t dst_pal_va  = zc_rd32(dst_obj, ZC_OFF_IM_CTAB);
    int dst_is_dd_sf = 0;
    uint32_t dst_pixels_va = dst_bits_va;
    int32_t dst_stride = dw;
    if (!dst_bits_va && dst_vt == g_syms.va_dd_img_vt && guest_range_ok(c, dst_va, ZC_MIN_DD_IMAGE_SIZE)) {
        if (dst_obj[ZC_OFF_DD_NOLOCK] != 0u) {
            zc_call_va_bypass_hook(c, g_syms.va_mem_blt);
            return;
        }
        uint32_t surf_obj_va = zc_rd32(dst_obj, ZC_OFF_DD_SURF);
        int32_t  lock_count  = (int32_t)zc_rd32(dst_obj, ZC_OFF_DD_LOCKCNT);
        uint32_t dst_bpp     = zc_rd32(dst_obj, ZC_OFF_DD_BPP);
        uint32_t rmask       = zc_rd32(dst_obj, ZC_OFF_DD_RMASK);
        uint32_t gmask       = zc_rd32(dst_obj, ZC_OFF_DD_GMASK);
        uint32_t bmask       = zc_rd32(dst_obj, ZC_OFF_DD_BMASK);
        const ZcNativeDdSurface *dst_sf = (surf_obj_va && dst_bpp == 32u &&
            rmask == 0x00FF0000u && gmask == 0x0000FF00u && bmask == 0x000000FFu)
            ? find_dd_surface(c->shim, surf_obj_va) : NULL;
        if (!dst_sf || !dst_sf->pixels_va || (dst_sf->pitch & 3u) != 0u ||
            (lock_count <= 0 && (dst_sf->is_primary)) ||
            !guest_range_ok(c, dst_sf->pixels_va, dst_sf->pitch * dst_sf->height)) {
            zc_call_va_bypass_hook(c, g_syms.va_mem_blt);
            return;
        }
        dst_pixels_va = dst_sf->pixels_va;
        dw = (int32_t)dst_sf->width;
        dh = (int32_t)dst_sf->height;
        dst_stride = (int32_t)(dst_sf->pitch >> 2);
        dst_is_dd_sf = 1;
    } else if (dw <= 0 || dh <= 0 || !dst_bits_va || dst_pal_va != 0u ||
        !guest_range_ok(c, dst_bits_va, (uint32_t)dw * (uint32_t)dh * 4u)) {
        zc_call_va_bypass_hook(c, g_syms.va_mem_blt);
        return;
    }

    int32_t sw = (int32_t)zc_rd32(src_obj, ZC_OFF_IM_W);
    int32_t sh = (int32_t)zc_rd32(src_obj, ZC_OFF_IM_H);
    uint32_t src_bits_va = zc_rd32(src_obj, ZC_OFF_IM_BITS);
    uint32_t src_pal_va  = zc_rd32(src_obj, ZC_OFF_IM_CTAB);
    uint32_t src_idx_va  = zc_rd32(src_obj, ZC_OFF_IM_CIND);
    uint8_t  has_trans   = src_obj[ZC_OFF_IM_TRANS];
    uint8_t  has_alpha   = src_obj[ZC_OFF_IM_ALPHA];
    mark_src_image_drawn(src_obj);

    int is_pal8 = 0;
    uint32_t active_src_va = src_bits_va;
    int32_t src_stride = sw;
    if (src_idx_va && src_pal_va &&
        guest_range_ok(c, src_pal_va, 1024u) &&
        guest_range_ok(c, src_idx_va, (uint32_t)sw * (uint32_t)sh)) {
        is_pal8 = 1;
    } else if (!src_bits_va && src_vt == g_syms.va_dd_img_vt) {
        const ZcNativeDdSurface *dd_src_sf = resolve_dd_src_surface(c, src_va, src_vt, sw, sh);
        if (!dd_src_sf) {
            zc_call_va_bypass_hook(c, g_syms.va_mem_blt);
            return;
        }
        active_src_va = dd_src_sf->pixels_va;
        src_stride = (int32_t)(dd_src_sf->pitch >> 2);
    } else if (!src_bits_va || !guest_range_ok(c, src_bits_va, (uint32_t)sw * (uint32_t)sh * 4u)) {
        zc_call_va_bypass_hook(c, g_syms.va_mem_blt);
        return;
    }

    int32_t sx = (int32_t)zc_rd32(c->mem, rect_va + 0u);
    int32_t sy = (int32_t)zc_rd32(c->mem, rect_va + 4u);
    int32_t rw = (int32_t)zc_rd32(c->mem, rect_va + 8u);
    int32_t rh = (int32_t)zc_rd32(c->mem, rect_va + 12u);

    if (sx < 0) { dst_x -= sx; rw += sx; sx = 0; }
    if (sy < 0) { dst_y -= sy; rh += sy; sy = 0; }
    if (sx + rw > sw) rw = sw - sx;
    if (sy + rh > sh) rh = sh - sy;
    if (dst_x < 0) { sx -= dst_x; rw += dst_x; dst_x = 0; }
    if (dst_y < 0) { sy -= dst_y; rh += dst_y; dst_y = 0; }
    if (dst_x + rw > dw) rw = dw - dst_x;
    if (dst_y + rh > dh) rh = dh - dst_y;

    BLIT_STAT(g_mem_blt_fast);

    int no_op = (ca == 0) || (draw_mod == 1 && cr == 0 && cg == 0 && cb == 0);
    if (rw > 0 && rh > 0 && !no_op) {
        uint32_t *drow = (uint32_t *)(c->mem + dst_pixels_va) + (size_t)dst_y * (size_t)dst_stride + (size_t)dst_x;
        const uint32_t *pal = is_pal8 ? (const uint32_t *)(c->mem + src_pal_va) : NULL;
        const uint8_t  *irow = is_pal8 ? (const uint8_t *)(c->mem + src_idx_va) + (size_t)sy * (size_t)sw + (size_t)sx : NULL;
        const uint32_t *srow = is_pal8 ? NULL : (const uint32_t *)(c->mem + active_src_va) + (size_t)sy * (size_t)src_stride + (size_t)sx;
        int is_white = (cr == 255 && cg == 255 && cb == 255 && ca == 255);
        int rgb_white = (cr == 255 && cg == 255 && cb == 255);
        uint32_t cr256 = (uint32_t)cr + ((uint32_t)cr >> 7);
        uint32_t cg256 = (uint32_t)cg + ((uint32_t)cg >> 7);
        uint32_t cb256 = (uint32_t)cb + ((uint32_t)cb >> 7);
        uint32_t ca256 = (uint32_t)ca + ((uint32_t)ca >> 7);
        uint32_t mr = (cr256 * ca256) >> 8;
        uint32_t mg = (cg256 * ca256) >> 8;
        uint32_t mb = (cb256 * ca256) >> 8;

        if (draw_mod == 0 && is_white && !is_pal8 && !has_trans && !has_alpha) {
            size_t bytes = (size_t)rw * 4u;
            for (int32_t y = 0; y < rh; ++y) {
                memcpy(drow, srow, bytes);
                drow += dst_stride;
                srow += src_stride;
            }
        } else if (draw_mod == 0) {
#if defined(__aarch64__)
            const uint8x8_t  v_uca8  = vdup_n_u8((uint8_t)ca);
            const uint8x8_t  v_zero  = vdup_n_u8(0u);
            const uint8x8_t  v_255   = vdup_n_u8(255u);
            const uint16x8_t v_one   = vdupq_n_u16(1u);
            const uint16x8_t v_256   = vdupq_n_u16(256u);
            const uint16x8_t v_h     = vdupq_n_u16(128u);
            const uint16x8_t v_cr256 = vdupq_n_u16((uint16_t)cr256);
            const uint16x8_t v_cg256 = vdupq_n_u16((uint16_t)cg256);
            const uint16x8_t v_cb256 = vdupq_n_u16((uint16_t)cb256);
#endif
            for (int32_t y = 0; y < rh; ++y) {
                int32_t x = 0;
#if defined(__aarch64__)
                if (!is_pal8) {
                    for (; x + 8 <= rw; x += 8) {
                        uint8x8x4_t spx = vld4_u8((const uint8_t *)(srow + x));
                        uint64_t a_mask;
                        vst1_u8((uint8_t *)&a_mask, spx.val[3]);
                        if (a_mask == 0ULL) continue;
                        uint8x8x4_t dpx = vld4_u8((const uint8_t *)(drow + x));
                        uint8x8_t ea8;
                        if (ca == 255) {
                            ea8 = spx.val[3];
                        } else {
                            uint16x8_t prod = vmull_u8(spx.val[3], v_uca8);
                            ea8 = vmovn_u16(vshrq_n_u16(vaddq_u16(vaddq_u16(prod, v_one), vshrq_n_u16(prod, 8)), 8));
                        }
                        uint16x8_t sr16 = rgb_white ? vmovl_u8(spx.val[2]) : vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[2]), v_cr256), 8);
                        uint16x8_t sg16 = rgb_white ? vmovl_u8(spx.val[1]) : vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[1]), v_cg256), 8);
                        uint16x8_t sb16 = rgb_white ? vmovl_u8(spx.val[0]) : vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[0]), v_cb256), 8);
                        uint8x8_t sr8 = vmovn_u16(sr16);
                        uint8x8_t sg8 = vmovn_u16(sg16);
                        uint8x8_t sb8 = vmovn_u16(sb16);

                        uint16x8_t ea16  = vmovl_u8(ea8);
                        uint16x8_t oma16 = vsubq_u16(v_256, ea16);
                        uint16x8_t oa16  = vaddq_u16(ea16, vshrq_n_u16(vaddq_u16(vmulq_u16(vmovl_u8(dpx.val[3]), oma16), v_h), 8));
                        uint16x8_t br16  = vshrq_n_u16(vaddq_u16(vmulq_u16(sr16, ea16), vmulq_u16(vmovl_u8(dpx.val[2]), oma16)), 8);
                        uint16x8_t bg16  = vshrq_n_u16(vaddq_u16(vmulq_u16(sg16, ea16), vmulq_u16(vmovl_u8(dpx.val[1]), oma16)), 8);
                        uint16x8_t bb16  = vshrq_n_u16(vaddq_u16(vmulq_u16(sb16, ea16), vmulq_u16(vmovl_u8(dpx.val[0]), oma16)), 8);

                        uint8x8_t use_src = vorr_u8(vceq_u8(dpx.val[3], v_zero), vceq_u8(ea8, v_255));
                        uint8x8_t nz      = vcgt_u8(ea8, v_zero);
                        dpx.val[2] = vbsl_u8(nz, vbsl_u8(use_src, sr8, vqmovn_u16(br16)), dpx.val[2]);
                        dpx.val[1] = vbsl_u8(nz, vbsl_u8(use_src, sg8, vqmovn_u16(bg16)), dpx.val[1]);
                        dpx.val[0] = vbsl_u8(nz, vbsl_u8(use_src, sb8, vqmovn_u16(bb16)), dpx.val[0]);
                        dpx.val[3] = vbsl_u8(nz, vqmovn_u16(oa16), dpx.val[3]);
                        vst4_u8((uint8_t *)(drow + x), dpx);
                    }
                }
#endif
                for (; x < rw; ++x) {
                    uint32_t s = is_pal8 ? pal[irow[x]] : srow[x];
                    uint32_t sa = s >> 24;
                    if (sa == 0u) continue;
                    uint32_t ea = (ca == 255) ? sa : ((((sa * (uint32_t)ca) + 1u + ((sa * (uint32_t)ca) >> 8)) >> 8));
                    if (ea == 0u) continue;
                    uint32_t sr = (s >> 16) & 0xFFu;
                    uint32_t sg = (s >> 8)  & 0xFFu;
                    uint32_t sb =  s        & 0xFFu;
                    if (!rgb_white) {
                        sr = (sr * cr256) >> 8;
                        sg = (sg * cg256) >> 8;
                        sb = (sb * cb256) >> 8;
                    }
                    uint32_t d = drow[x];
                    uint32_t da = d >> 24;
                    if (ea == 255u) {
                        drow[x] = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
                    } else if (da == 0u) {
                        drow[x] = (ea << 24) | (sr << 16) | (sg << 8) | sb;
                    } else {
                        uint32_t oma = 256u - ea;
                        uint32_t oa = ea + ((da * oma + 128u) >> 8);
                        if (oa > 255u) oa = 255u;
                        uint32_t r = (sr * ea + ((d >> 16) & 0xFFu) * oma) >> 8;
                        uint32_t g = (sg * ea + ((d >> 8)  & 0xFFu) * oma) >> 8;
                        uint32_t b = (sb * ea + ( d        & 0xFFu) * oma) >> 8;
                        if (r > 255u) r = 255u;
                        if (g > 255u) g = 255u;
                        if (b > 255u) b = 255u;
                        drow[x] = (oa << 24) | (r << 16) | (g << 8) | b;
                    }
                }
                drow += dst_stride;
                if (is_pal8) irow += sw; else srow += src_stride;
            }
        } else {
#if defined(__aarch64__)
            const uint16x8_t v_mr   = vdupq_n_u16((uint16_t)mr);
            const uint16x8_t v_mg   = vdupq_n_u16((uint16_t)mg);
            const uint16x8_t v_mb   = vdupq_n_u16((uint16_t)mb);
            const uint8x8_t  v_zero = vdup_n_u8(0u);
#endif
            for (int32_t y = 0; y < rh; ++y) {
                int32_t x = 0;
#if defined(__aarch64__)
                if (!is_pal8) {
                    for (; x + 8 <= rw; x += 8) {
                        uint8x8x4_t spx = vld4_u8((const uint8_t *)(srow + x));
                        uint64_t a_mask;
                        vst1_u8((uint8_t *)&a_mask, spx.val[3]);
                        if (a_mask == 0ULL) continue;
                        uint8x8x4_t dpx = vld4_u8((const uint8_t *)(drow + x));
                        uint16x8_t sa16 = vmovl_u8(spx.val[3]);
                        uint16x8_t sa256 = vaddq_u16(sa16, vshrq_n_u16(sa16, 7));
                        uint16x8_t sr = vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[2]), sa256), 8);
                        uint16x8_t sg = vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[1]), sa256), 8);
                        uint16x8_t sb = vshrq_n_u16(vmulq_u16(vmovl_u8(spx.val[0]), sa256), 8);
                        if (!is_white) {
                            sr = vshrq_n_u16(vmulq_u16(sr, v_mr), 8);
                            sg = vshrq_n_u16(vmulq_u16(sg, v_mg), 8);
                            sb = vshrq_n_u16(vmulq_u16(sb, v_mb), 8);
                        }
                        uint8x8_t nz = vcgt_u8(spx.val[3], v_zero);
                        dpx.val[2] = vbsl_u8(nz, vqadd_u8(dpx.val[2], vqmovn_u16(sr)), dpx.val[2]);
                        dpx.val[1] = vbsl_u8(nz, vqadd_u8(dpx.val[1], vqmovn_u16(sg)), dpx.val[1]);
                        dpx.val[0] = vbsl_u8(nz, vqadd_u8(dpx.val[0], vqmovn_u16(sb)), dpx.val[0]);
                        vst4_u8((uint8_t *)(drow + x), dpx);
                    }
                }
#endif
                for (; x < rw; ++x) {
                    uint32_t s = is_pal8 ? pal[irow[x]] : srow[x];
                    uint32_t sa = s >> 24;
                    if (sa == 0u) continue;
                    uint32_t sa256 = sa + (sa >> 7);
                    uint32_t sr = (((s >> 16) & 0xFFu) * sa256) >> 8;
                    uint32_t sg = (((s >> 8)  & 0xFFu) * sa256) >> 8;
                    uint32_t sb = (( s        & 0xFFu) * sa256) >> 8;
                    if (!is_white) {
                        sr = (sr * mr) >> 8;
                        sg = (sg * mg) >> 8;
                        sb = (sb * mb) >> 8;
                    }
                    uint32_t d = drow[x];
                    uint32_t r = ((d >> 16) & 0xFFu) + sr; if (r > 255u) r = 255u;
                    uint32_t g = ((d >> 8)  & 0xFFu) + sg; if (g > 255u) g = 255u;
                    uint32_t b = ( d        & 0xFFu) + sb; if (b > 255u) b = 255u;
                    drow[x] = (d & 0xFF000000u) | (r << 16) | (g << 8) | b;
                }
                drow += dst_stride;
                if (is_pal8) irow += sw; else srow += src_stride;
            }
        }
        if (!dst_is_dd_sf) mark_mem_image_dirty(dst_obj);
    }

    uint32_t ret_eip = zc_rd32(c->mem, c->esp);
    c->esp += 28u;
    c->eip = ret_eip;
}

/* MemoryImage::FillRect (__thiscall: const Rect &theRect, const Color &theColor, int theDrawMode) */
static void hook_MemoryImage_FillRect(ZcCpu *c) {
    if (__builtin_expect(zc_arena_is_va_patched(c->arena, g_syms.va_mem_fillrect) ||
                         c->eip != g_syms.va_mem_fillrect || !c->shim, 0)) {
        zc_call_va_bypass_hook(c, g_syms.va_mem_fillrect);
        return;
    }

    uint32_t dst_va   = c->ecx;
    uint32_t rect_va  = zc_rd32(c->mem, c->esp + 4u);
    uint32_t color_va = zc_rd32(c->mem, c->esp + 8u);
    int32_t  draw_mode = (int32_t)zc_rd32(c->mem, c->esp + 12u);
    if (draw_mode != 0 ||
        !guest_range_ok(c, dst_va, ZC_MIN_MEM_IMAGE_SIZE) ||
        !guest_range_ok(c, rect_va, 16u) ||
        !guest_range_ok(c, color_va, 16u)) {
        zc_call_va_bypass_hook(c, g_syms.va_mem_fillrect);
        return;
    }

    uint8_t *dst_obj = c->mem + dst_va;
    uint32_t dst_vt = zc_rd32(dst_obj, 0u);
    if (dst_vt != g_syms.va_mem_img_vt && dst_vt != g_syms.va_dd_img_vt) {
        zc_call_va_bypass_hook(c, g_syms.va_mem_fillrect);
        return;
    }

    int32_t dw = (int32_t)zc_rd32(dst_obj, ZC_OFF_IM_W);
    int32_t dh = (int32_t)zc_rd32(dst_obj, ZC_OFF_IM_H);
    uint32_t dst_bits_va = zc_rd32(dst_obj, ZC_OFF_IM_BITS);
    uint32_t dst_pal_va  = zc_rd32(dst_obj, ZC_OFF_IM_CTAB);
    int dst_is_dd_sf = 0;
    uint32_t dst_pixels_va = dst_bits_va;
    int32_t dst_stride = dw;
    if (!dst_bits_va && dst_vt == g_syms.va_dd_img_vt && guest_range_ok(c, dst_va, ZC_MIN_DD_IMAGE_SIZE)) {
        if (dst_obj[ZC_OFF_DD_NOLOCK] != 0u) {
            zc_call_va_bypass_hook(c, g_syms.va_mem_fillrect);
            return;
        }
        uint32_t surf_obj_va = zc_rd32(dst_obj, ZC_OFF_DD_SURF);
        int32_t  lock_count  = (int32_t)zc_rd32(dst_obj, ZC_OFF_DD_LOCKCNT);
        uint32_t dst_bpp     = zc_rd32(dst_obj, ZC_OFF_DD_BPP);
        uint32_t rmask       = zc_rd32(dst_obj, ZC_OFF_DD_RMASK);
        uint32_t gmask       = zc_rd32(dst_obj, ZC_OFF_DD_GMASK);
        uint32_t bmask       = zc_rd32(dst_obj, ZC_OFF_DD_BMASK);
        const ZcNativeDdSurface *dst_sf = (surf_obj_va && dst_bpp == 32u &&
            rmask == 0x00FF0000u && gmask == 0x0000FF00u && bmask == 0x000000FFu)
            ? find_dd_surface(c->shim, surf_obj_va) : NULL;
        if (!dst_sf || !dst_sf->pixels_va || (dst_sf->pitch & 3u) != 0u ||
            (lock_count <= 0 && (dst_sf->is_primary)) ||
            !guest_range_ok(c, dst_sf->pixels_va, dst_sf->pitch * dst_sf->height)) {
            zc_call_va_bypass_hook(c, g_syms.va_mem_fillrect);
            return;
        }
        dst_pixels_va = dst_sf->pixels_va;
        dw = (int32_t)dst_sf->width;
        dh = (int32_t)dst_sf->height;
        dst_stride = (int32_t)(dst_sf->pitch >> 2);
        dst_is_dd_sf = 1;
    } else if (dw <= 0 || dh <= 0 || !dst_bits_va || dst_pal_va != 0u ||
        !guest_range_ok(c, dst_bits_va, (uint32_t)dw * (uint32_t)dh * 4u)) {
        zc_call_va_bypass_hook(c, g_syms.va_mem_fillrect);
        return;
    }

    int32_t rx = (int32_t)zc_rd32(c->mem, rect_va + 0u);
    int32_t ry = (int32_t)zc_rd32(c->mem, rect_va + 4u);
    int32_t rw = (int32_t)zc_rd32(c->mem, rect_va + 8u);
    int32_t rh = (int32_t)zc_rd32(c->mem, rect_va + 12u);
    if (rx < 0) { rw += rx; rx = 0; }
    if (ry < 0) { rh += ry; ry = 0; }
    if (rx + rw > dw) rw = dw - rx;
    if (ry + rh > dh) rh = dh - ry;

    int32_t cr = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 0u));
    int32_t cg = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 4u));
    int32_t cb = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 8u));
    int32_t ca = rot_clamp255((int32_t)zc_rd32(c->mem, color_va + 12u));

    BLIT_STAT(g_mem_fr_fast);

    if (rw > 0 && rh > 0 && ca > 0) {
        uint32_t *drow = (uint32_t *)(c->mem + dst_pixels_va) + (size_t)ry * (size_t)dst_stride + (size_t)rx;
        if (ca == 255) {
            uint32_t col = 0xFF000000u | ((uint32_t)cr << 16) | ((uint32_t)cg << 8) | (uint32_t)cb;
#if defined(__aarch64__)
            uint32x4_t vcol = vdupq_n_u32(col);
#endif
            for (int32_t y = 0; y < rh; ++y) {
                int32_t x = 0;
#if defined(__aarch64__)
                for (; x + 16 <= rw; x += 16) {
                    vst1q_u32(drow + x + 0,  vcol);
                    vst1q_u32(drow + x + 4,  vcol);
                    vst1q_u32(drow + x + 8,  vcol);
                    vst1q_u32(drow + x + 12, vcol);
                }
                for (; x + 4 <= rw; x += 4) {
                    vst1q_u32(drow + x, vcol);
                }
#endif
                for (; x < rw; ++x) drow[x] = col;
                drow += dst_stride;
            }
        } else {
            uint32_t inv  = 256u - (uint32_t)ca;
            uint32_t radd = (uint32_t)((cr * ca + 128) >> 8);
            uint32_t gadd = (uint32_t)((cg * ca + 128) >> 8);
            uint32_t badd = (uint32_t)((cb * ca + 128) >> 8);
#if defined(__aarch64__)
            const uint16x8_t v_inv  = vdupq_n_u16((uint16_t)inv);
            const uint16x8_t v_h    = vdupq_n_u16(128u);
            const uint8x8_t  v_ca   = vdup_n_u8((uint8_t)ca);
            const uint8x8_t  v_radd = vdup_n_u8((uint8_t)radd);
            const uint8x8_t  v_gadd = vdup_n_u8((uint8_t)gadd);
            const uint8x8_t  v_badd = vdup_n_u8((uint8_t)badd);
#endif
            for (int32_t y = 0; y < rh; ++y) {
                int32_t x = 0;
#if defined(__aarch64__)
                for (; x + 8 <= rw; x += 8) {
                    uint8x8x4_t dpx = vld4_u8((const uint8_t *)(drow + x));
                    uint8x8_t da = vmovn_u16(vshrq_n_u16(vaddq_u16(vmulq_u16(vmovl_u8(dpx.val[3]), v_inv), v_h), 8));
                    uint8x8_t dr = vmovn_u16(vshrq_n_u16(vaddq_u16(vmulq_u16(vmovl_u8(dpx.val[2]), v_inv), v_h), 8));
                    uint8x8_t dg = vmovn_u16(vshrq_n_u16(vaddq_u16(vmulq_u16(vmovl_u8(dpx.val[1]), v_inv), v_h), 8));
                    uint8x8_t db = vmovn_u16(vshrq_n_u16(vaddq_u16(vmulq_u16(vmovl_u8(dpx.val[0]), v_inv), v_h), 8));
                    dpx.val[3] = vqadd_u8(da, v_ca);
                    dpx.val[2] = vqadd_u8(dr, v_radd);
                    dpx.val[1] = vqadd_u8(dg, v_gadd);
                    dpx.val[0] = vqadd_u8(db, v_badd);
                    vst4_u8((uint8_t *)(drow + x), dpx);
                }
#endif
                for (; x < rw; ++x) {
                    uint32_t d = drow[x];
                    uint32_t oa = ((((d >> 24) & 0xFFu) * inv + 128u) >> 8) + (uint32_t)ca;
                    uint32_t r  = ((((d >> 16) & 0xFFu) * inv + 128u) >> 8) + radd;
                    uint32_t g  = ((((d >> 8)  & 0xFFu) * inv + 128u) >> 8) + gadd;
                    uint32_t b  = ((( d        & 0xFFu) * inv + 128u) >> 8) + badd;
                    if (oa > 255u) oa = 255u;
                    if (r  > 255u) r  = 255u;
                    if (g  > 255u) g  = 255u;
                    if (b  > 255u) b  = 255u;
                    drow[x] = (oa << 24) | (r << 16) | (g << 8) | b;
                }
                drow += dst_stride;
            }
        }
        if (!dst_is_dd_sf) mark_mem_image_dirty(dst_obj);
    }

    uint32_t ret_eip = zc_rd32(c->mem, c->esp);
    c->esp += 16u; /* __thiscall: ret_eip + 3 DWORD args (Rect&, Color&, drawMode) */
    c->eip = ret_eip;
}

/* Native ARM64 libjpeg-turbo v8 loader via dlopen("libjpeg.so") */
typedef struct JpegSymTable {
    int attempted;
    int ready;
    struct jpeg_error_mgr *(*p_std_error)(struct jpeg_error_mgr *);
    void (*p_CreateDecompress)(j_decompress_ptr, int, size_t);
    void (*p_mem_src)(j_decompress_ptr, const unsigned char *, unsigned long);
    int  (*p_read_header)(j_decompress_ptr, boolean);
    boolean (*p_start_decompress)(j_decompress_ptr);
    JDIMENSION (*p_read_scanlines)(j_decompress_ptr, JSAMPARRAY, JDIMENSION);
    boolean (*p_finish_decompress)(j_decompress_ptr);
    void (*p_destroy_decompress)(j_decompress_ptr);
} JpegSymTable;

static JpegSymTable g_jpeg = {0};
static pthread_mutex_t g_jpeg_init_mtx = PTHREAD_MUTEX_INITIALIZER;

typedef struct ZcJpegErrMgr {
    struct jpeg_error_mgr pub;
    jmp_buf setjmp_buf;
} ZcJpegErrMgr;

static void zc_jpeg_error_exit(j_common_ptr cinfo) {
    ZcJpegErrMgr *err = (ZcJpegErrMgr *)cinfo->err;
    longjmp(err->setjmp_buf, 1);
}

static void zc_jpeg_emit_msg(j_common_ptr cinfo, int msg_level) {
    (void)cinfo; (void)msg_level;
}

static int ensure_libjpeg_loaded(void) {
    if (g_jpeg.attempted) return g_jpeg.ready;
    pthread_mutex_lock(&g_jpeg_init_mtx);
    if (!g_jpeg.attempted) {
        g_jpeg.attempted = 1;
        void *h = NULL;
        const char *src_desc = "unknown";
#if defined(__APPLE__)
        g_jpeg.p_std_error         = jpeg_std_error;
        g_jpeg.p_CreateDecompress  = jpeg_CreateDecompress;
        g_jpeg.p_mem_src           = jpeg_mem_src;
        g_jpeg.p_read_header       = jpeg_read_header;
        g_jpeg.p_start_decompress  = jpeg_start_decompress;
        g_jpeg.p_read_scanlines    = jpeg_read_scanlines;
        g_jpeg.p_finish_decompress = jpeg_finish_decompress;
        g_jpeg.p_destroy_decompress= jpeg_destroy_decompress;
        g_jpeg.ready = 1;
        ZC_LOGI(TAG, "libjpeg native acceleration ready=1 (static/linked Apple build)");
#else
        void *self_h = dlopen(NULL, RTLD_NOW);
        if (self_h && dlsym(self_h, "jpeg_CreateDecompress")) {
            h = self_h;
            src_desc = "process global (RTLD_DEFAULT)";
        }
#if defined(JPEG_LIB_VERSION) && (JPEG_LIB_VERSION >= 80)
        static const char *const jpeg_sonames[] = { "libjpeg.so.8", "libjpeg.so", "libjpeg.8.dylib", "libjpeg.dylib" };
#else
        static const char *const jpeg_sonames[] = { "libjpeg.so.62", "libjpeg.so", "libjpeg.8.dylib", "libjpeg.dylib" };
#endif
        for (size_t i = 0; !h && i < sizeof(jpeg_sonames) / sizeof(jpeg_sonames[0]); ++i) {
            if (g_blitter_native_lib_dir[0]) {
                char path[1200];
                snprintf(path, sizeof(path), "%s/%s", g_blitter_native_lib_dir, jpeg_sonames[i]);
                h = dlopen(path, RTLD_NOW);
                if (h) src_desc = jpeg_sonames[i];
            }
            if (!h) {
                h = dlopen(jpeg_sonames[i], RTLD_NOW);
                if (h) src_desc = jpeg_sonames[i];
            }
        }
        if (h) {
            g_jpeg.p_std_error         = (struct jpeg_error_mgr *(*)(struct jpeg_error_mgr *))dlsym(h, "jpeg_std_error");
            g_jpeg.p_CreateDecompress  = (void (*)(j_decompress_ptr, int, size_t))dlsym(h, "jpeg_CreateDecompress");
            g_jpeg.p_mem_src           = (void (*)(j_decompress_ptr, const unsigned char *, unsigned long))dlsym(h, "jpeg_mem_src");
            g_jpeg.p_read_header       = (int (*)(j_decompress_ptr, boolean))dlsym(h, "jpeg_read_header");
            g_jpeg.p_start_decompress  = (boolean (*)(j_decompress_ptr))dlsym(h, "jpeg_start_decompress");
            g_jpeg.p_read_scanlines    = (JDIMENSION (*)(j_decompress_ptr, JSAMPARRAY, JDIMENSION))dlsym(h, "jpeg_read_scanlines");
            g_jpeg.p_finish_decompress = (boolean (*)(j_decompress_ptr))dlsym(h, "jpeg_finish_decompress");
            g_jpeg.p_destroy_decompress= (void (*)(j_decompress_ptr))dlsym(h, "jpeg_destroy_decompress");
            g_jpeg.ready = (g_jpeg.p_std_error && g_jpeg.p_CreateDecompress &&
                            g_jpeg.p_mem_src && g_jpeg.p_read_header &&
                            g_jpeg.p_start_decompress && g_jpeg.p_read_scanlines &&
                            g_jpeg.p_finish_decompress && g_jpeg.p_destroy_decompress);
            ZC_LOGI(TAG, "libjpeg native acceleration ready=%d (via %s)", g_jpeg.ready, src_desc);
        } else {
            ZC_LOGE(TAG, "libjpeg unavailable (%s); falling back to x86 GetJPEGImage", dlerror());
        }
#endif
    }
    pthread_mutex_unlock(&g_jpeg_init_mtx);
    return g_jpeg.ready;
}

static uint32_t guest_op_new(ZcCpu *c, uint32_t size) {
    if (!g_syms.va_op_new) return 0u;
    uint32_t saved_eip = c->eip;
    uint32_t _se = c->esp;
    zc_push32(c, size);
    zc_push32(c, ZC_GUEST_CALL_RET_SENTINEL);
    zc_call_va(c, g_syms.va_op_new, ZC_GUEST_CALL_RET_SENTINEL, _se);
    uint32_t res = c->eax;
    c->esp = _se;
    c->eip = saved_eip;
    return (c->stop_flag || c->fault_code) ? 0u : res;
}

/* ImageLib::GetJPEGImage (__cdecl: const std::string *theFileName) */
static void hook_GetJPEGImage(ZcCpu *c) {
    if (__builtin_expect(zc_arena_is_va_patched(c->arena, g_syms.va_get_jpeg_image) ||
                         c->eip != g_syms.va_get_jpeg_image || !c->shim, 0) ||
        !g_syms.va_op_new || !g_syms.va_imagelib_img_vt || !g_syms.va_iat_createfilea ||
        !ensure_libjpeg_loaded()) {
        zc_call_va_bypass_hook(c, g_syms.va_get_jpeg_image);
        return;
    }

    uint32_t saved_esp = c->esp;
    uint32_t saved_ebx = c->ebx, saved_ecx = c->ecx, saved_edx = c->edx;
    uint32_t saved_esi = c->esi, saved_edi = c->edi, saved_ebp = c->ebp;

    uint32_t ret_eip = zc_rd32(c->mem, saved_esp);
    uint32_t str_va  = zc_rd32(c->mem, saved_esp + 4u);
    if (!guest_range_ok(c, str_va, 28u)) {
        zc_call_va_bypass_hook(c, g_syms.va_get_jpeg_image);
        return;
    }
    uint32_t cap = zc_rd32(c->mem, str_va + 0x18u);
    uint32_t cstr_va = (cap >= 16u) ? zc_rd32(c->mem, str_va + 4u) : (str_va + 4u);
    if (!guest_range_ok(c, cstr_va, 4u)) {
        zc_call_va_bypass_hook(c, g_syms.va_get_jpeg_image);
        return;
    }

    /* Call guest CreateFileA IAT so zumareshandler.dll customres redirection executes */
    uint32_t cf_va = zc_rd32(c->mem, g_syms.va_iat_createfilea);
    uint32_t _se = saved_esp;
    zc_push32(c, 0u);          /* hTemplateFile */
    zc_push32(c, 0x80u);       /* FILE_ATTRIBUTE_NORMAL */
    zc_push32(c, 3u);          /* OPEN_EXISTING */
    zc_push32(c, 0u);          /* lpSecurityAttributes */
    zc_push32(c, 1u);          /* FILE_SHARE_READ */
    zc_push32(c, 0x80000000u); /* GENERIC_READ */
    zc_push32(c, cstr_va);
    zc_push32(c, ZC_GUEST_CALL_RET_SENTINEL);
    zc_call_va(c, cf_va, ZC_GUEST_CALL_RET_SENTINEL, _se);
    uint32_t h_file = c->eax;
    c->esp = saved_esp;

    uint8_t *file_buf = NULL;
    size_t   file_len = 0;
    if (c->stop_flag || c->fault_code || h_file == 0xFFFFFFFFu ||
        !zc_win32_native_read_and_close_file_handle(c->shim, h_file, &file_buf, &file_len)) {
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        c->eip = g_syms.va_get_jpeg_image;
        if (!c->stop_flag && !c->fault_code) zc_call_va_bypass_hook(c, g_syms.va_get_jpeg_image);
        return;
    }

    if (file_len < 3u || file_buf[0] != 0xFFu || file_buf[1] != 0xD8u) {
        free(file_buf);
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        c->eip = g_syms.va_get_jpeg_image;
        zc_call_va_bypass_hook(c, g_syms.va_get_jpeg_image);
        return;
    }

    struct jpeg_decompress_struct cinfo;
    ZcJpegErrMgr jerr;
    cinfo.err = g_jpeg.p_std_error(&jerr.pub);
    jerr.pub.error_exit = zc_jpeg_error_exit;
    jerr.pub.emit_message = zc_jpeg_emit_msg;
    if (setjmp(jerr.setjmp_buf)) {
        g_jpeg.p_destroy_decompress(&cinfo);
        free(file_buf);
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        c->eip = g_syms.va_get_jpeg_image;
        zc_call_va_bypass_hook(c, g_syms.va_get_jpeg_image);
        return;
    }

    g_jpeg.p_CreateDecompress(&cinfo, JPEG_LIB_VERSION, sizeof(struct jpeg_decompress_struct));
    g_jpeg.p_mem_src(&cinfo, file_buf, (unsigned long)file_len);
    g_jpeg.p_read_header(&cinfo, TRUE);
    if (cinfo.jpeg_color_space == JCS_CMYK || cinfo.jpeg_color_space == JCS_YCCK) {
        g_jpeg.p_destroy_decompress(&cinfo);
        free(file_buf);
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        c->eip = g_syms.va_get_jpeg_image;
        zc_call_va_bypass_hook(c, g_syms.va_get_jpeg_image);
        return;
    }

    cinfo.out_color_space = JCS_EXT_BGRA;
    g_jpeg.p_start_decompress(&cinfo);
    uint32_t w = (uint32_t)cinfo.output_width;
    uint32_t h = (uint32_t)cinfo.output_height;
    if (w == 0u || h == 0u || (uint64_t)w * (uint64_t)h > (64ULL * 1024ULL * 1024ULL)) {
        g_jpeg.p_destroy_decompress(&cinfo);
        free(file_buf);
        c->eax = 0u;
        c->ebx = saved_ebx; c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp + 4u;
        c->eip = ret_eip;
        return;
    }

    uint32_t bits_va = guest_op_new(c, w * h * 4u);
    uint32_t img_va  = bits_va ? guest_op_new(c, 0x10u) : 0u;
    if (!bits_va || !img_va ||
        !guest_range_ok(c, bits_va, w * h * 4u) ||
        !guest_range_ok(c, img_va, 0x10u)) {
        g_jpeg.p_destroy_decompress(&cinfo);
        free(file_buf);
        c->eax = 0u;
        c->ebx = saved_ebx; c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp + 4u;
        c->eip = ret_eip;
        return;
    }

    uint8_t *dst_px = c->mem + bits_va;
    uint32_t row_bytes = w * 4u;
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row_ptr[1];
        row_ptr[0] = (JSAMPROW)(dst_px + (size_t)cinfo.output_scanline * row_bytes);
        g_jpeg.p_read_scanlines(&cinfo, row_ptr, 1);
    }
    g_jpeg.p_finish_decompress(&cinfo);
    g_jpeg.p_destroy_decompress(&cinfo);
    free(file_buf);

    zc_wr32(c->mem, img_va + 0x0u, g_syms.va_imagelib_img_vt);
    zc_wr32(c->mem, img_va + 0x4u, w);
    zc_wr32(c->mem, img_va + 0x8u, h);
    zc_wr32(c->mem, img_va + 0xCu, bits_va);

    BLIT_STAT(g_jpeg_fast);
    c->eax = img_va;
    c->ebx = saved_ebx; c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
    c->esp = saved_esp + 4u;
    c->eip = ret_eip;
}

/* zumatransition.dll upload_player_to_surface() (__cdecl void, 0 args) */
static void hook_zt_upload_player_to_surface(ZcCpu *c) {
    if (__builtin_expect(!c->shim || !g_zt_player_ptr_va || !g_zt_surf_ptr_va, 0)) {
        zc_call_va_bypass_hook(c, g_zt_upload_va);
        return;
    }

    uint32_t player_va = zc_rd32(c->mem, g_zt_player_ptr_va);
    uint32_t surf_va   = zc_rd32(c->mem, g_zt_surf_ptr_va);
    if (!player_va || !surf_va) {
        uint32_t ret = zc_rd32(c->mem, c->esp);
        c->esp += 4u;
        c->eip = ret;
        return;
    }

    if (!guest_range_ok(c, player_va, 0x30u) || !guest_range_ok(c, surf_va, ZC_MIN_DD_IMAGE_SIZE)) {
        zc_call_va_bypass_hook(c, g_zt_upload_va);
        return;
    }

    int32_t  sw     = (int32_t)zc_rd32(c->mem, player_va + 0x04u);
    int32_t  sh     = (int32_t)zc_rd32(c->mem, player_va + 0x08u);
    uint32_t src_va = zc_rd32(c->mem, player_va + 0x28u); /* front_pixels */

    int32_t  w       = (int32_t)zc_rd32(c->mem, surf_va + ZC_OFF_IM_W);
    int32_t  h       = (int32_t)zc_rd32(c->mem, surf_va + ZC_OFF_IM_H);
    uint32_t bits_va = zc_rd32(c->mem, surf_va + ZC_OFF_IM_BITS);

    if (!src_va || !bits_va || w <= 0 || h <= 0 || sw <= 0 || sh <= 0 ||
        !guest_range_ok(c, src_va, (uint32_t)sw * (uint32_t)sh * 4u) ||
        !guest_range_ok(c, bits_va, (uint32_t)w * (uint32_t)h * 4u)) {
        zc_call_va_bypass_hook(c, g_zt_upload_va);
        return;
    }

    int32_t cw = (sw < w) ? sw : w;
    int32_t ch = (sh < h) ? sh : h;
    const uint32_t *src = (const uint32_t *)(c->mem + src_va);
    uint32_t       *dst = (uint32_t *)(c->mem + bits_va);

    const ZcNativeDdSurface *dd_sf = NULL;
    uint32_t *dd_dst = NULL;
    uint32_t dd_stride = 0u;
    if (zc_rd32(c->mem, surf_va) == g_syms.va_dd_img_vt) {
        uint32_t sf_va = zc_rd32(c->mem, surf_va + ZC_OFF_DD_SURF);
        dd_sf = find_dd_surface(c->shim, sf_va);
        if (dd_sf && dd_sf->pixels_va && dd_sf->bpp == 32u &&
            dd_sf->width == (uint32_t)w && dd_sf->height == (uint32_t)h &&
            guest_range_ok(c, dd_sf->pixels_va, dd_sf->pitch * dd_sf->height)) {
            dd_dst = (uint32_t *)(c->mem + dd_sf->pixels_va);
            dd_stride = dd_sf->pitch >> 2;
        }
    }

#if defined(__aarch64__)
    uint32x4_t alpha_mask = vdupq_n_u32(0xFF000000u);
#endif
    for (int32_t y = 0; y < ch; ++y) {
        const uint32_t *srow = src + (size_t)y * (size_t)sw;
        uint32_t       *drow = dst + (size_t)y * (size_t)w;
        int32_t x = 0;
#if defined(__aarch64__)
        for (; x + 4 <= cw; x += 4) {
            uint32x4_t v = vld1q_u32(srow + x);
            v = vorrq_u32(v, alpha_mask);
            vst1q_u32(drow + x, v);
        }
#endif
        for (; x < cw; ++x) drow[x] = srow[x] | 0xFF000000u;
        if (dd_dst) {
            memcpy(dd_dst + (size_t)y * (size_t)dd_stride, drow, (size_t)cw * 4u);
        }
    }

    if (dd_dst) {
        /* Surface pixels already synced and opaque — skip redundant CommitBits scan */
        c->mem[surf_va + ZC_OFF_IM_TRANS] = 0u; /* mHasTrans = 0 */
        c->mem[surf_va + ZC_OFF_IM_ALPHA] = 0u; /* mHasAlpha = 0 */
        c->mem[surf_va + ZC_OFF_IM_DIRTY] = 0u; /* mBitsChanged = 0 */
        if (g_is_vc80) {
            zc_wr32(c->mem, surf_va + ZC_OFF_IM_CHANGED_CNT,
                    zc_rd32(c->mem, surf_va + ZC_OFF_IM_CHANGED_CNT) + 1u);
        }
    } else {
        uint32_t saved_esp = c->esp;
        uint32_t vt_va = zc_rd32(c->mem, surf_va);
        if (guest_range_ok(c, vt_va, ZC_VT_BITS_CHANGED_OFF + 4u)) {
            uint32_t fn_bits_changed = zc_rd32(c->mem, vt_va + ZC_VT_BITS_CHANGED_OFF);
            if (fn_bits_changed) {
                uint32_t _se = saved_esp;
                c->ecx = surf_va;
                zc_push32(c, ZC_GUEST_CALL_RET_SENTINEL);
                zc_call_va(c, fn_bits_changed, ZC_GUEST_CALL_RET_SENTINEL, _se);
                c->esp = saved_esp;
            }
        }
    }
    uint32_t ret_eip = zc_rd32(c->mem, c->esp);
    zc_wr32(c->mem, g_zt_player_ptr_va + 16u, 1u); /* g_tr.surf_has_frame = 1 */
    BLIT_STAT(g_zt_upload_fast);
    c->esp += 4u;
    c->eip = ret_eip;
}

/* Native ARM64 Gauntlet Thumbnail Bilinear Crop-Scale Cache + Blitter
 * Replaces zumareshandler.dll hk_draw_gauntlet_thumbnail (__thiscall Graphics*, Image*, int x, int y) */
static uint32_t *g_gaunt_cache_px = NULL;
static size_t    g_gaunt_cache_cap = 0;
static int       g_gaunt_cache_fw = 0, g_gaunt_cache_fh = 0;
static int       g_gaunt_cache_sx0 = 0, g_gaunt_cache_sy0 = 0, g_gaunt_cache_sw = 0, g_gaunt_cache_sh = 0;
static uint32_t  g_gaunt_cache_img = 0, g_gaunt_cache_sig = 0;

static void native_bilinear_stretch_crop(
    const uint32_t *src, int src_pitch, int sx0, int sy0, int sw, int sh,
    uint32_t *dst, int dw, int dh) {
    for (int dy = 0; dy < dh; ++dy) {
        uint64_t fy_num = ((uint64_t)dy * (uint64_t)(sh > 1 ? sh - 1 : 0)) << 16;
        int fy16 = (dh > 1) ? (int)(fy_num / (uint64_t)(dh - 1)) : 0;
        int iy   = sy0 + (fy16 >> 16);
        int iy1  = (iy + 1 < sy0 + sh) ? (iy + 1) : iy;
        uint32_t wy  = (uint32_t)(fy16 & 0xFFFF);
        uint32_t iwy = 65536u - wy;
        const uint32_t *r0 = src + (size_t)iy * (size_t)src_pitch;
        const uint32_t *r1 = src + (size_t)iy1 * (size_t)src_pitch;
        uint32_t *drow = dst + (size_t)dy * (size_t)dw;
        for (int dx = 0; dx < dw; ++dx) {
            uint64_t fx_num = ((uint64_t)dx * (uint64_t)(sw > 1 ? sw - 1 : 0)) << 16;
            int fx16 = (dw > 1) ? (int)(fx_num / (uint64_t)(dw - 1)) : 0;
            int ix   = sx0 + (fx16 >> 16);
            int ix1  = (ix + 1 < sx0 + sw) ? (ix + 1) : ix;
            uint32_t wx  = (uint32_t)(fx16 & 0xFFFF);
            uint32_t iwx = 65536u - wx;
            uint32_t c00 = r0[ix], c10 = r0[ix1], c01 = r1[ix], c11 = r1[ix1];
            uint32_t w00 = (uint32_t)(((uint64_t)iwx * iwy) >> 16);
            uint32_t w10 = (uint32_t)(((uint64_t)wx  * iwy) >> 16);
            uint32_t w01 = (uint32_t)(((uint64_t)iwx * wy)  >> 16);
            uint32_t w11 = 65536u - w00 - w10 - w01;
            uint32_t r = ((((c00 >> 16) & 0xFFu) * w00 + ((c10 >> 16) & 0xFFu) * w10 +
                           ((c01 >> 16) & 0xFFu) * w01 + ((c11 >> 16) & 0xFFu) * w11) + 32768u) >> 16;
            uint32_t g = ((((c00 >>  8) & 0xFFu) * w00 + ((c10 >>  8) & 0xFFu) * w10 +
                           ((c01 >>  8) & 0xFFu) * w01 + ((c11 >>  8) & 0xFFu) * w11) + 32768u) >> 16;
            uint32_t b = ((( c00        & 0xFFu) * w00 + ( c10        & 0xFFu) * w10 +
                           ( c01        & 0xFFu) * w01 + ( c11        & 0xFFu) * w11) + 32768u) >> 16;
            drow[dx] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}

static void hook_zrh_draw_gauntlet_thumbnail(ZcCpu *c) {
    uint32_t saved_esp = c->esp;
    uint32_t saved_ebx = c->ebx, saved_ecx = c->ecx, saved_edx = c->edx;
    uint32_t saved_esi = c->esi, saved_edi = c->edi, saved_ebp = c->ebp;

    uint32_t g_va   = c->ecx;
    uint32_t ret_eip = zc_rd32(c->mem, saved_esp);
    uint32_t img_va = zc_rd32(c->mem, saved_esp + 4u);
    int32_t  draw_x = (int32_t)zc_rd32(c->mem, saved_esp + 8u);
    int32_t  draw_y = (int32_t)zc_rd32(c->mem, saved_esp + 12u);

    if (!c->shim || !guest_range_ok(c, g_va, ZC_MIN_GFX_SIZE) || !guest_range_ok(c, img_va, ZC_MIN_MEM_IMAGE_SIZE)) {
        zc_call_va_bypass_hook(c, g_zrh_gaunt_thumb_va);
        return;
    }

    int32_t img_w = (int32_t)zc_rd32(c->mem, img_va + ZC_OFF_IM_W);
    int32_t img_h = (int32_t)zc_rd32(c->mem, img_va + ZC_OFF_IM_H);
    if (img_w <= 0 || img_h <= 0) {
        c->esp = saved_esp + 16u;
        c->eip = ret_eip;
        return;
    }

    double mw = (c->shim->mode_w > 0u) ? (double)c->shim->mode_w : 640.0;
    double mh = (c->shim->mode_h > 0u) ? (double)c->shim->mode_h : 480.0;
    double sx_f = mw / 640.0, sy_f = mh / 480.0;
    double scale = (sx_f < sy_f) ? sx_f : sy_f;
    if (scale <= 0.0) scale = 1.0;

    int32_t gw = (g_zrh_gaunt_frame_w_va && guest_range_ok(c, g_zrh_gaunt_frame_w_va, 8u))
                 ? (int32_t)zc_rd32(c->mem, g_zrh_gaunt_frame_w_va) : 0;
    int32_t gh = (g_zrh_gaunt_frame_h_va && guest_range_ok(c, g_zrh_gaunt_frame_h_va, 4u))
                 ? (int32_t)zc_rd32(c->mem, g_zrh_gaunt_frame_h_va) : 0;
    /* ProjectCoord1to1Dim: explicit gw/gh (>0) is 1:1 pixel dim; only ZRH_COORD_AUTO (<=0) scales from 320x240 */
    int frame_w = (gw > 0) ? (int)gw : (int)floor(320.0 * scale + 0.5);
    int frame_h = (gh > 0) ? (int)gh : (int)floor(240.0 * scale + 0.5);
    if (frame_w <= 0 || frame_h <= 0) {
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        zc_call_va_bypass_hook(c, g_zrh_gaunt_thumb_va);
        return;
    }

    /* Prefer live DDImage surface pixels when source thumbnail is a clean DDImage */
    uint32_t img_vt = zc_rd32(c->mem, img_va);
    uint32_t sbits_va = 0u;
    int      src_pitch = img_w;
    if (img_vt == g_syms.va_dd_img_vt && guest_range_ok(c, img_va, ZC_MIN_DD_IMAGE_SIZE) && c->mem[img_va + ZC_OFF_IM_DIRTY] == 0u) {
        uint32_t ssf_va = zc_rd32(c->mem, img_va + ZC_OFF_DD_SURF);
        const ZcNativeDdSurface *src_sf = find_dd_surface(c->shim, ssf_va);
        if (src_sf && src_sf->pixels_va && src_sf->bpp == 32u &&
            src_sf->width >= (uint32_t)img_w && src_sf->height >= (uint32_t)img_h &&
            guest_range_ok(c, src_sf->pixels_va, src_sf->pitch * src_sf->height)) {
            sbits_va = src_sf->pixels_va;
            src_pitch = (int)(src_sf->pitch >> 2);
        }
    }
    if (!sbits_va) {
        sbits_va = zc_rd32(c->mem, img_va + ZC_OFF_IM_BITS);
        if (!sbits_va && guest_range_ok(c, img_vt, ZC_VT_GET_BITS_OFF + 4u)) {
            uint32_t fn_getbits = zc_rd32(c->mem, img_vt + ZC_VT_GET_BITS_OFF);
            if (fn_getbits) {
                uint32_t _se = saved_esp;
                c->ecx = img_va;
                zc_push32(c, ZC_GUEST_CALL_RET_SENTINEL);
                zc_call_va(c, fn_getbits, ZC_GUEST_CALL_RET_SENTINEL, _se);
                sbits_va = c->eax ? c->eax : zc_rd32(c->mem, img_va + ZC_OFF_IM_BITS);
                c->esp = saved_esp;
            }
        }
        src_pitch = img_w;
    }
    if (!sbits_va || src_pitch < img_w ||
        !guest_range_ok(c, sbits_va, (uint32_t)src_pitch * (uint32_t)img_h * 4u)) {
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        c->eip = g_zrh_gaunt_thumb_va;
        if (!c->stop_flag && !c->fault_code) zc_call_va_bypass_hook(c, g_zrh_gaunt_thumb_va);
        return;
    }

    /* Check destination surface BEFORE doing any work */
    uint32_t dst_img_va = zc_rd32(c->mem, g_va + 4u);
    if (!guest_range_ok(c, dst_img_va, ZC_MIN_MEM_IMAGE_SIZE)) {
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        c->eip = g_zrh_gaunt_thumb_va;
        zc_call_va_bypass_hook(c, g_zrh_gaunt_thumb_va);
        return;
    }

    uint8_t *dst_obj = c->mem + dst_img_va;
    uint32_t dst_vt  = zc_rd32(dst_obj, 0u);
    uint32_t dst_px_va = 0;
    uint32_t dst_stride = 0;
    int32_t  dst_w = 0, dst_h = 0;
    int      dst_is_mem = 0;

    if (g_syms.va_dd_img_vt && dst_vt == g_syms.va_dd_img_vt && guest_range_ok(c, dst_img_va, ZC_MIN_DD_IMAGE_SIZE) && dst_obj[ZC_OFF_DD_NOLOCK] == 0u) {
        uint32_t sf_va = zc_rd32(dst_obj, ZC_OFF_DD_SURF);
        const ZcNativeDdSurface *sf = find_dd_surface(c->shim, sf_va);
        if (sf && sf->pixels_va && guest_range_ok(c, sf->pixels_va, sf->pitch * sf->height)) {
            dst_px_va = sf->pixels_va;
            dst_stride = sf->pitch >> 2;
            dst_w = (int32_t)sf->width;
            dst_h = (int32_t)sf->height;
        }
    } else if (g_syms.va_mem_img_vt && dst_vt == g_syms.va_mem_img_vt) {
        uint32_t bits_va = zc_rd32(dst_obj, ZC_OFF_IM_BITS);
        int32_t mw_d = (int32_t)zc_rd32(dst_obj, ZC_OFF_IM_W);
        int32_t mh_d = (int32_t)zc_rd32(dst_obj, ZC_OFF_IM_H);
        if (bits_va && mw_d > 0 && mh_d > 0 && zc_rd32(dst_obj, ZC_OFF_IM_CTAB) == 0u &&
            guest_range_ok(c, bits_va, (uint32_t)mw_d * (uint32_t)mh_d * 4u)) {
            dst_px_va = bits_va;
            dst_stride = (uint32_t)mw_d;
            dst_w = mw_d;
            dst_h = mh_d;
            dst_is_mem = 1;
        }
    }

    if (!dst_px_va) {
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        c->eip = g_zrh_gaunt_thumb_va;
        zc_call_va_bypass_hook(c, g_zrh_gaunt_thumb_va);
        return;
    }

    int sx0 = 0, sy0 = 0, sw = img_w, sh = img_h;
    int64_t lhs = (int64_t)img_w * (int64_t)frame_h;
    int64_t rhs = (int64_t)frame_w * (int64_t)img_h;
    if (lhs > rhs) {
        int scw = (int)(((int64_t)img_h * (int64_t)frame_w) / (int64_t)frame_h);
        sx0 = (img_w - scw) / 2;
        sw  = scw;
    } else if (lhs < rhs) {
        int sch = (int)(((int64_t)img_w * (int64_t)frame_h) / (int64_t)frame_w);
        sy0 = (img_h - sch) / 2;
        sh  = sch;
    }
    if (sx0 < 0) sx0 = 0;
    if (sy0 < 0) sy0 = 0;
    if (sx0 + sw > img_w) sw = img_w - sx0;
    if (sy0 + sh > img_h) sh = img_h - sy0;

    const uint32_t *sbits = (const uint32_t *)(c->mem + sbits_va);
    uint32_t sig = zc_rd32(c->mem, img_va + ZC_OFF_IM_CHANGED_CNT) ^ sbits_va ^ ((uint32_t)src_pitch << 16);
    for (int gy_s = 0; gy_s < 8; ++gy_s) {
        int py_s = (gy_s * img_h) / 8 + (img_h / 16);
        if (py_s >= img_h) py_s = img_h - 1;
        for (int gx_s = 0; gx_s < 8; ++gx_s) {
            int px_s = (gx_s * img_w) / 8 + (img_w / 16);
            if (px_s >= img_w) px_s = img_w - 1;
            sig = sig * 16777619u ^ sbits[(size_t)py_s * (size_t)src_pitch + (size_t)px_s];
        }
    }

    size_t need = (size_t)frame_w * (size_t)frame_h;
    if (!g_gaunt_cache_px || need > g_gaunt_cache_cap) {
        uint32_t *nb = (uint32_t *)realloc(g_gaunt_cache_px, need * sizeof(uint32_t));
        if (!nb) {
            c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
            c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
            c->esp = saved_esp;
            c->eip = g_zrh_gaunt_thumb_va;
            zc_call_va_bypass_hook(c, g_zrh_gaunt_thumb_va);
            return;
        }
        g_gaunt_cache_px = nb;
        g_gaunt_cache_cap = need;
        g_gaunt_cache_fw = 0;
    }

    if (g_gaunt_cache_fw != frame_w || g_gaunt_cache_fh != frame_h ||
        g_gaunt_cache_img != img_va || g_gaunt_cache_sig != sig ||
        g_gaunt_cache_sx0 != sx0 || g_gaunt_cache_sy0 != sy0 ||
        g_gaunt_cache_sw != sw || g_gaunt_cache_sh != sh) {
        native_bilinear_stretch_crop(sbits, src_pitch, sx0, sy0, sw, sh, g_gaunt_cache_px, frame_w, frame_h);
        g_gaunt_cache_fw = frame_w; g_gaunt_cache_fh = frame_h;
        g_gaunt_cache_sx0 = sx0;    g_gaunt_cache_sy0 = sy0;
        g_gaunt_cache_sw = sw;      g_gaunt_cache_sh = sh;
        g_gaunt_cache_img = img_va; g_gaunt_cache_sig = sig;
    }

    int32_t tx = 0, ty = 0;
    read_gfx_trans_xy(c, g_va, &tx, &ty);
    int32_t cx = (int32_t)zc_rd32(c->mem, g_va + ZC_OFF_GFX_CLIP + 0u);
    int32_t cy = (int32_t)zc_rd32(c->mem, g_va + ZC_OFF_GFX_CLIP + 4u);
    int32_t cw = (int32_t)zc_rd32(c->mem, g_va + ZC_OFF_GFX_CLIP + 8u);
    int32_t ch = (int32_t)zc_rd32(c->mem, g_va + ZC_OFF_GFX_CLIP + 12u);

    int32_t gx = draw_x + tx;
    int32_t gy = draw_y + ty;
    int32_t bw = frame_w, bh = frame_h;
    int32_t sx = 0, sy = 0;

    int32_t min_x = (cx > 0) ? cx : 0;
    int32_t min_y = (cy > 0) ? cy : 0;
    int32_t max_x = ((cx + cw) < dst_w) ? (cx + cw) : dst_w;
    int32_t max_y = ((cy + ch) < dst_h) ? (cy + ch) : dst_h;

    if (gx < min_x) { int32_t d = min_x - gx; sx += d; bw -= d; gx = min_x; }
    if (gy < min_y) { int32_t d = min_y - gy; sy += d; bh -= d; gy = min_y; }
    if (gx + bw > max_x) bw = max_x - gx;
    if (gy + bh > max_y) bh = max_y - gy;

    if (bw > 0 && bh > 0) {
        uint32_t *drow = (uint32_t *)(c->mem + dst_px_va) + (size_t)gy * dst_stride + (size_t)gx;
        const uint32_t *srow = g_gaunt_cache_px + (size_t)sy * (size_t)frame_w + (size_t)sx;
        size_t bytes = (size_t)bw * 4u;
        for (int32_t y = 0; y < bh; ++y) {
            memcpy(drow, srow, bytes);
            drow += dst_stride;
            srow += frame_w;
        }
        if (dst_is_mem) mark_mem_image_dirty(dst_obj);
    }

    BLIT_STAT(g_gaunt_thumb_fast);
    c->ebx = saved_ebx; c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
    c->esp = saved_esp + 16u;
    c->eip = ret_eip;
}

/* =========================================================================
 * Native ARM64 libpng16 Decoder (ImageLib::GetPNGImage)
 * ========================================================================= */

typedef struct PngSymTable {
    int attempted;
    int ready;
    png_structp (*p_create_read_struct)(png_const_charp, png_voidp, png_error_ptr, png_error_ptr);
    png_infop   (*p_create_info_struct)(png_const_structrp);
    void        (*p_destroy_read_struct)(png_structpp, png_infopp, png_infopp);
    jmp_buf *   (*p_set_longjmp_fn)(png_structrp, png_longjmp_ptr, size_t);
    void        (*p_set_read_fn)(png_structrp, png_voidp, png_rw_ptr);
    png_voidp   (*p_get_io_ptr)(png_const_structrp);
    void        (*p_read_info)(png_structrp, png_infop);
    png_uint_32 (*p_get_IHDR)(png_const_structrp, png_const_inforp, png_uint_32 *, png_uint_32 *, int *, int *, int *, int *, int *);
    void        (*p_set_palette_to_rgb)(png_structrp);
    void        (*p_set_expand_gray)(png_structrp);
    png_uint_32 (*p_get_valid)(png_const_structrp, png_const_inforp, png_uint_32);
    void        (*p_set_tRNS_to_alpha)(png_structrp);
    void        (*p_set_strip_16)(png_structrp);
    void        (*p_set_gray_to_rgb)(png_structrp);
    void        (*p_set_bgr)(png_structrp);
    void        (*p_set_filler)(png_structrp, png_uint_32, int);
    int         (*p_set_interlace)(png_structrp);
    void        (*p_read_update_info)(png_structrp, png_infop);
    void        (*p_read_image)(png_structrp, png_bytepp);
    void        (*p_read_end)(png_structrp, png_infop);
} PngSymTable;

static PngSymTable g_png = {0};
static pthread_mutex_t g_png_init_mtx = PTHREAD_MUTEX_INITIALIZER;

typedef struct ZcPngMemReader {
    const uint8_t *data;
    size_t         size;
    size_t         pos;
} ZcPngMemReader;

static void zc_png_read_mem(png_structp png_ptr, png_bytep out, png_size_t len) {
    ZcPngMemReader *r = (ZcPngMemReader *)g_png.p_get_io_ptr(png_ptr);
    if (!r || r->pos + (size_t)len > r->size) {
        if (out && len > 0) memset(out, 0, (size_t)len);
        return;
    }
    memcpy(out, r->data + r->pos, (size_t)len);
    r->pos += (size_t)len;
}

static void zc_png_warn_nop(png_structp p, png_const_charp m) {
    (void)p; (void)m;
}

static int ensure_libpng_loaded(void) {
    if (g_png.attempted) return g_png.ready;
    pthread_mutex_lock(&g_png_init_mtx);
    if (!g_png.attempted) {
        g_png.attempted = 1;
        void *h = NULL;
        const char *src_desc = "unknown";
#if defined(__APPLE__)
        g_png.p_create_read_struct  = png_create_read_struct;
        g_png.p_create_info_struct  = png_create_info_struct;
        g_png.p_destroy_read_struct = png_destroy_read_struct;
        g_png.p_set_longjmp_fn      = png_set_longjmp_fn;
        g_png.p_set_read_fn         = png_set_read_fn;
        g_png.p_get_io_ptr          = png_get_io_ptr;
        g_png.p_read_info           = png_read_info;
        g_png.p_get_IHDR            = png_get_IHDR;
        g_png.p_set_palette_to_rgb  = png_set_palette_to_rgb;
        g_png.p_set_expand_gray     = png_set_expand_gray_1_2_4_to_8;
        g_png.p_get_valid           = png_get_valid;
        g_png.p_set_tRNS_to_alpha   = png_set_tRNS_to_alpha;
        g_png.p_set_strip_16        = png_set_strip_16;
        g_png.p_set_gray_to_rgb     = png_set_gray_to_rgb;
        g_png.p_set_bgr             = png_set_bgr;
        g_png.p_set_filler          = png_set_filler;
        g_png.p_set_interlace       = png_set_interlace_handling;
        g_png.p_read_update_info    = png_read_update_info;
        g_png.p_read_image          = png_read_image;
        g_png.p_read_end            = png_read_end;
        g_png.ready = 1;
        ZC_LOGI(TAG, "libpng16 native acceleration ready=1 (static/linked Apple build)");
#else
        void *self_h = dlopen(NULL, RTLD_NOW);
        if (self_h && dlsym(self_h, "png_create_read_struct")) {
            h = self_h;
            src_desc = "process global (RTLD_DEFAULT)";
        }
        static const char *const png_sonames[] = { "libpng16.so.16", "libpng16.so", "libpng16.16.dylib", "libpng.dylib" };
        for (size_t i = 0; !h && i < sizeof(png_sonames) / sizeof(png_sonames[0]); ++i) {
            if (g_blitter_native_lib_dir[0]) {
                char path[1200];
                snprintf(path, sizeof(path), "%s/%s", g_blitter_native_lib_dir, png_sonames[i]);
                h = dlopen(path, RTLD_NOW);
                if (h) src_desc = png_sonames[i];
            }
            if (!h) {
                h = dlopen(png_sonames[i], RTLD_NOW);
                if (h) src_desc = png_sonames[i];
            }
        }
        if (h) {
            g_png.p_create_read_struct  = dlsym(h, "png_create_read_struct");
            g_png.p_create_info_struct  = dlsym(h, "png_create_info_struct");
            g_png.p_destroy_read_struct = dlsym(h, "png_destroy_read_struct");
            g_png.p_set_longjmp_fn      = dlsym(h, "png_set_longjmp_fn");
            g_png.p_set_read_fn         = dlsym(h, "png_set_read_fn");
            g_png.p_get_io_ptr          = dlsym(h, "png_get_io_ptr");
            g_png.p_read_info           = dlsym(h, "png_read_info");
            g_png.p_get_IHDR            = dlsym(h, "png_get_IHDR");
            g_png.p_set_palette_to_rgb  = dlsym(h, "png_set_palette_to_rgb");
            g_png.p_set_expand_gray     = dlsym(h, "png_set_expand_gray_1_2_4_to_8");
            g_png.p_get_valid           = dlsym(h, "png_get_valid");
            g_png.p_set_tRNS_to_alpha   = dlsym(h, "png_set_tRNS_to_alpha");
            g_png.p_set_strip_16        = dlsym(h, "png_set_strip_16");
            g_png.p_set_gray_to_rgb     = dlsym(h, "png_set_gray_to_rgb");
            g_png.p_set_bgr             = dlsym(h, "png_set_bgr");
            g_png.p_set_filler          = dlsym(h, "png_set_filler");
            g_png.p_set_interlace       = dlsym(h, "png_set_interlace_handling");
            g_png.p_read_update_info    = dlsym(h, "png_read_update_info");
            g_png.p_read_image          = dlsym(h, "png_read_image");
            g_png.p_read_end            = dlsym(h, "png_read_end");
            g_png.ready = (g_png.p_create_read_struct && g_png.p_create_info_struct &&
                           g_png.p_destroy_read_struct && g_png.p_set_longjmp_fn &&
                           g_png.p_set_read_fn && g_png.p_get_io_ptr &&
                           g_png.p_read_info && g_png.p_get_IHDR &&
                           g_png.p_set_palette_to_rgb && g_png.p_set_expand_gray &&
                           g_png.p_get_valid && g_png.p_set_tRNS_to_alpha &&
                           g_png.p_set_strip_16 && g_png.p_set_gray_to_rgb &&
                           g_png.p_set_bgr && g_png.p_set_filler &&
                           g_png.p_set_interlace && g_png.p_read_update_info &&
                           g_png.p_read_image && g_png.p_read_end);
            ZC_LOGI(TAG, "libpng16 native acceleration ready=%d (via %s)", g_png.ready, src_desc);
        } else {
            ZC_LOGE(TAG, "libpng16 unavailable (%s); using x86 GetPNGImage", dlerror());
        }
#endif
    }
    pthread_mutex_unlock(&g_png_init_mtx);
    return g_png.ready;
}

static void hook_GetPNGImage(ZcCpu *c) {
    if (__builtin_expect(!g_syms.va_get_png_image || !g_syms.va_iat_createfilea ||
                         zc_arena_is_va_patched(c->arena, g_syms.va_get_png_image) ||
                         c->eip != g_syms.va_get_png_image || !c->shim, 0) ||
        !ensure_libpng_loaded()) {
        zc_call_va_bypass_hook(c, g_syms.va_get_png_image);
        return;
    }

    uint32_t saved_esp = c->esp;
    uint32_t saved_ebx = c->ebx, saved_ecx = c->ecx, saved_edx = c->edx;
    uint32_t saved_esi = c->esi, saved_edi = c->edi, saved_ebp = c->ebp;

    uint32_t ret_eip = zc_rd32(c->mem, saved_esp);
    uint32_t str_va  = zc_rd32(c->mem, saved_esp + 4u);
    if (!guest_range_ok(c, str_va, 28u)) {
        zc_call_va_bypass_hook(c, g_syms.va_get_png_image);
        return;
    }
    uint32_t cap = zc_rd32(c->mem, str_va + 0x18u);
    uint32_t cstr_va = (cap >= 16u) ? zc_rd32(c->mem, str_va + 4u) : (str_va + 4u);
    if (!guest_range_ok(c, cstr_va, 4u)) {
        zc_call_va_bypass_hook(c, g_syms.va_get_png_image);
        return;
    }

    uint32_t cf_va = zc_rd32(c->mem, g_syms.va_iat_createfilea);
    uint32_t _se = saved_esp;
    zc_push32(c, 0u);
    zc_push32(c, 0x80u);
    zc_push32(c, 3u);
    zc_push32(c, 0u);
    zc_push32(c, 1u);
    zc_push32(c, 0x80000000u);
    zc_push32(c, cstr_va);
    zc_push32(c, ZC_GUEST_CALL_RET_SENTINEL);
    zc_call_va(c, cf_va, ZC_GUEST_CALL_RET_SENTINEL, _se);
    uint32_t h_file = c->eax;
    c->esp = saved_esp;

    uint8_t *file_buf = NULL;
    size_t   file_len = 0;
    static const uint8_t png_sig[8] = { 0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au };
    if (c->stop_flag || c->fault_code || h_file == 0xFFFFFFFFu ||
        !zc_win32_native_read_and_close_file_handle(c->shim, h_file, &file_buf, &file_len)) {
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        c->eip = g_syms.va_get_png_image;
        if (!c->stop_flag && !c->fault_code) zc_call_va_bypass_hook(c, g_syms.va_get_png_image);
        return;
    }

    if (file_len < 24u || memcmp(file_buf, png_sig, 8) != 0) {
        free(file_buf);
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        c->eip = g_syms.va_get_png_image;
        zc_call_va_bypass_hook(c, g_syms.va_get_png_image);
        return;
    }

    png_structp png_ptr = g_png.p_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, zc_png_warn_nop);
    png_infop   info_ptr = png_ptr ? g_png.p_create_info_struct(png_ptr) : NULL;
    png_bytep  *rows = NULL;
    if (!png_ptr || !info_ptr) {
        if (png_ptr) g_png.p_destroy_read_struct(&png_ptr, info_ptr ? &info_ptr : NULL, NULL);
        free(file_buf);
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        c->eip = g_syms.va_get_png_image;
        zc_call_va_bypass_hook(c, g_syms.va_get_png_image);
        return;
    }

    jmp_buf *jbuf = g_png.p_set_longjmp_fn(png_ptr, longjmp, sizeof(jmp_buf));
    if (!jbuf || setjmp(*jbuf)) {
        free(rows);
        g_png.p_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        free(file_buf);
        c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
        c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp;
        c->eip = g_syms.va_get_png_image;
        zc_call_va_bypass_hook(c, g_syms.va_get_png_image);
        return;
    }

    ZcPngMemReader rdr = { file_buf, file_len, 0u };
    g_png.p_set_read_fn(png_ptr, &rdr, zc_png_read_mem);
    g_png.p_read_info(png_ptr, info_ptr);

    png_uint_32 pw = 0, ph = 0;
    int bit_depth = 0, color_type = 0, interlace = 0;
    g_png.p_get_IHDR(png_ptr, info_ptr, &pw, &ph, &bit_depth, &color_type, &interlace, NULL, NULL);
    if (pw == 0u || ph == 0u || (uint64_t)pw * (uint64_t)ph > (64ULL * 1024ULL * 1024ULL)) {
        g_png.p_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        free(file_buf);
        c->eax = 0u;
        c->ebx = saved_ebx; c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp + 4u;
        c->eip = ret_eip;
        return;
    }

    if (bit_depth == 16) g_png.p_set_strip_16(png_ptr);
    if (color_type == PNG_COLOR_TYPE_PALETTE) g_png.p_set_palette_to_rgb(png_ptr);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) g_png.p_set_expand_gray(png_ptr);
    if (g_png.p_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) g_png.p_set_tRNS_to_alpha(png_ptr);
    if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY ||
        color_type == PNG_COLOR_TYPE_PALETTE) {
        g_png.p_set_filler(png_ptr, 0xFFu, PNG_FILLER_AFTER);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        g_png.p_set_gray_to_rgb(png_ptr);
    }
    g_png.p_set_bgr(png_ptr);
    g_png.p_set_interlace(png_ptr);
    g_png.p_read_update_info(png_ptr, info_ptr);

    uint32_t w = (uint32_t)pw;
    uint32_t h = (uint32_t)ph;
    uint32_t bits_va = guest_op_new(c, w * h * 4u);
    uint32_t img_va  = bits_va ? guest_op_new(c, 0x10u) : 0u;
    rows = (png_bytep *)malloc((size_t)h * sizeof(png_bytep));
    if (!bits_va || !img_va || !rows ||
        !guest_range_ok(c, bits_va, w * h * 4u) ||
        !guest_range_ok(c, img_va, 0x10u)) {
        free(rows); rows = NULL;
        g_png.p_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        free(file_buf);
        c->eax = 0u;
        c->ebx = saved_ebx; c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
        c->esp = saved_esp + 4u;
        c->eip = ret_eip;
        return;
    }

    uint8_t *dst_px = c->mem + bits_va;
    for (uint32_t y = 0; y < h; ++y) {
        rows[y] = (png_bytep)(dst_px + (size_t)y * (size_t)w * 4u);
    }
    g_png.p_read_image(png_ptr, rows);
    g_png.p_read_end(png_ptr, NULL);

    free(rows); rows = NULL;
    g_png.p_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    free(file_buf);

    zc_wr32(c->mem, img_va + 0x0u, g_syms.va_imagelib_img_vt);
    zc_wr32(c->mem, img_va + 0x4u, w);
    zc_wr32(c->mem, img_va + 0x8u, h);
    zc_wr32(c->mem, img_va + 0xCu, bits_va);

    BLIT_STAT(g_png_fast);
    c->eax = img_va;
    c->ebx = saved_ebx; c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
    c->esp = saved_esp + 4u;
    c->eip = ret_eip;
}

/* =========================================================================
 * Android Fullscreen Option Lock (Matches Colorblind Disabled Style)
 * ========================================================================= */

typedef struct LockedGrayCloneEntry {
    uint32_t src_va;
    uint32_t dst_va;
} LockedGrayCloneEntry;

static LockedGrayCloneEntry g_fs_cb_clone     = {0u, 0u};
static LockedGrayCloneEntry g_fs_sliver_clone = {0u, 0u};
static LockedGrayCloneEntry g_fs_cap_clone    = {0u, 0u};

static uint32_t guest_call_stdcall_or_thiscall(ZcCpu *c, uint32_t target_va,
                                               int has_ecx, uint32_t ecx_val,
                                               int argc, const uint32_t *argv) {
    uint32_t saved_eip = c->eip;
    uint32_t saved_esp = c->esp;
    uint32_t saved_eax = c->eax, saved_ebx = c->ebx, saved_ecx = c->ecx, saved_edx = c->edx;
    uint32_t saved_esi = c->esi, saved_edi = c->edi, saved_ebp = c->ebp;
    if (has_ecx) c->ecx = ecx_val;
    for (int i = argc - 1; i >= 0; --i) zc_push32(c, argv[i]);
    zc_push32(c, ZC_GUEST_CALL_RET_SENTINEL);
    zc_call_va(c, target_va, ZC_GUEST_CALL_RET_SENTINEL, saved_esp + 0x20u);
    uint32_t res = c->eax;
    c->eax = saved_eax; c->ebx = saved_ebx; c->ecx = saved_ecx; c->edx = saved_edx;
    c->esi = saved_esi; c->edi = saved_edi; c->ebp = saved_ebp;
    c->esp = saved_esp;
    c->eip = saved_eip;
    return (c->stop_flag || c->fault_code) ? 0u : res;
}

static uint32_t get_locked_gray_clone_guest(ZcCpu *c, LockedGrayCloneEntry *cache, uint32_t src_img_va) {
    const uint32_t min_img_hdr = g_is_vc80 ? 0x54u : 0x30u;
    const uint32_t min_dd_sz   = g_is_vc80 ? 0xDCu : 0xB8u;
    const uint32_t min_vt_sz   = g_is_vc80 ? 0x84u : 0x60u;
    const uint32_t cb_chk_off  = g_is_vc80 ? 0x98u : 0x68u;
    if (!c || !cache || !src_img_va || !guest_range_ok(c, src_img_va, min_img_hdr)) return 0u;
    if (cache->src_va == src_img_va && cache->dst_va && guest_range_ok(c, cache->dst_va, min_img_hdr)) {
        return cache->dst_va;
    }

    int32_t w = (int32_t)zc_rd32(c->mem, src_img_va + ZC_OFF_IM_W);
    int32_t h = (int32_t)zc_rd32(c->mem, src_img_va + ZC_OFF_IM_H);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return 0u;

    /* Obtain dd_iface from DDImage (+0x6C VC80 / +0x44 VC70) or active checkbox */
    uint32_t dd_iface = 0u;
    if (zc_rd32(c->mem, src_img_va) == g_syms.va_dd_img_vt && guest_range_ok(c, src_img_va, min_dd_sz)) {
        dd_iface = zc_rd32(c->mem, src_img_va + ZC_OFF_DD_IFACE);
    }
    if (!dd_iface && g_active_fs_cb_va && guest_range_ok(c, g_active_fs_cb_va, cb_chk_off + 8u)) {
        uint32_t chk_va = zc_rd32(c->mem, g_active_fs_cb_va + cb_chk_off);
        if (chk_va && guest_range_ok(c, chk_va, min_dd_sz) && zc_rd32(c->mem, chk_va) == g_syms.va_dd_img_vt) {
            dd_iface = zc_rd32(c->mem, chk_va + ZC_OFF_DD_IFACE);
        }
    }
    if (!dd_iface || !g_syms.va_dd_img_ctor) return 0u;

    uint32_t s_eax = c->eax, s_ebx = c->ebx, s_ecx = c->ecx, s_edx = c->edx;
    uint32_t s_esi = c->esi, s_edi = c->edi, s_ebp = c->ebp, s_eip = c->eip;
    uint32_t out_dst = 0u;

    uint32_t src_bits_va = zc_rd32(c->mem, src_img_va + ZC_OFF_IM_BITS);
    if (!src_bits_va) {
        uint32_t svt = zc_rd32(c->mem, src_img_va);
        if (guest_range_ok(c, svt, min_vt_sz)) {
            uint32_t fn_getbits = zc_rd32(c->mem, svt + ZC_VT_GET_BITS_OFF);
            if (fn_getbits) {
                src_bits_va = guest_call_stdcall_or_thiscall(c, fn_getbits, 1, src_img_va, 0, NULL);
                if (!src_bits_va) src_bits_va = zc_rd32(c->mem, src_img_va + ZC_OFF_IM_BITS);
            }
        }
    }
    if (!src_bits_va || !guest_range_ok(c, src_bits_va, (uint32_t)w * (uint32_t)h * 4u)) goto restore_regs;

    uint32_t dd_alloc = g_is_vc80 ? 0xE8u : 0xC0u;
    uint32_t dst_raw = guest_op_new(c, dd_alloc);
    if (!dst_raw || !guest_range_ok(c, dst_raw, dd_alloc)) goto restore_regs;
    uint32_t dd_arg[1] = { dd_iface };
    uint32_t dst_img = guest_call_stdcall_or_thiscall(c, g_syms.va_dd_img_ctor, 1, dst_raw, 1, dd_arg);
    if (!dst_img || !guest_range_ok(c, dst_img, min_dd_sz)) goto restore_regs;

    uint32_t dvt = zc_rd32(c->mem, dst_img);
    if (!guest_range_ok(c, dvt, min_vt_sz)) goto restore_regs;
    uint32_t fn_create  = zc_rd32(c->mem, dvt + (g_is_vc80 ? 0x78u : 0x54u));
    uint32_t fn_getbits = zc_rd32(c->mem, dvt + ZC_VT_GET_BITS_OFF);
    uint32_t fn_changed = zc_rd32(c->mem, dvt + ZC_VT_BITS_CHANGED_OFF);
    if (!fn_create || !fn_getbits) goto restore_regs;

    uint32_t cr_args[2] = { (uint32_t)w, (uint32_t)h };
    guest_call_stdcall_or_thiscall(c, fn_create, 1, dst_img, 2, cr_args);
    uint32_t dst_bits_va = guest_call_stdcall_or_thiscall(c, fn_getbits, 1, dst_img, 0, NULL);
    if (!dst_bits_va) dst_bits_va = zc_rd32(c->mem, dst_img + ZC_OFF_IM_BITS);
    if (!dst_bits_va || !guest_range_ok(c, dst_bits_va, (uint32_t)w * (uint32_t)h * 4u)) goto restore_regs;

    const uint32_t *sp = (const uint32_t *)(c->mem + src_bits_va);
    uint32_t       *dp = (uint32_t *)(c->mem + dst_bits_va);
    int count = w * h;
    for (int i = 0; i < count; ++i) {
        uint32_t px = sp[i];
        uint32_t a  = (px >> 24) & 0xFFu;
        if (a == 0u) {
            dp[i] = 0u;
            continue;
        }
        uint32_t r = (px >> 16) & 0xFFu;
        uint32_t g = (px >>  8) & 0xFFu;
        uint32_t b =  px        & 0xFFu;
        uint32_t luma = (84u * r + 108u * g + 64u * b) >> 8;
        uint32_t max_rb = (r > b) ? r : b;
        if (max_rb > g + 30u) {
            luma = (luma * 3u + max_rb) >> 2;
        }
        uint32_t gray = (luma * 215u + 1020u) / 255u;
        if (gray > 255u) gray = 255u;
        uint32_t a_locked = (a * 212u) / 255u;
        dp[i] = (a_locked << 24) | (gray << 16) | (gray << 8) | gray;
    }

    c->mem[dst_img + ZC_OFF_IM_FMODE] = 1u; /* mForcedMode */
    c->mem[dst_img + ZC_OFF_IM_TRANS] = 1u; /* mHasTrans   */
    c->mem[dst_img + ZC_OFF_IM_ALPHA] = 1u; /* mHasAlpha   */
    if (fn_changed) guest_call_stdcall_or_thiscall(c, fn_changed, 1, dst_img, 0, NULL);

    cache->src_va = src_img_va;
    cache->dst_va = dst_img;
    out_dst = dst_img;

restore_regs:
    c->eax = s_eax; c->ebx = s_ebx; c->ecx = s_ecx; c->edx = s_edx;
    c->esi = s_esi; c->edi = s_edi; c->ebp = s_ebp; c->eip = s_eip;
    return out_dst;
}

static void lock_fullscreen_checkbox(ZcCpu *c, uint32_t cb_va) {
    const uint32_t cb_min_sz = g_is_vc80 ? 0xA0u : 0x70u;
    const uint32_t cb_ck_off = g_is_vc80 ? 0x90u : 0x60u;
    const uint32_t cb_uc_off = g_is_vc80 ? 0x94u : 0x64u;
    const uint32_t cb_ch_off = g_is_vc80 ? 0x98u : 0x68u;
    if (!cb_va || !guest_range_ok(c, cb_va, cb_min_sz)) return;
    g_active_fs_cb_va = cb_va;
    c->mem[cb_va + cb_ck_off] = 1u;
    uint32_t chk_va = zc_rd32(c->mem, cb_va + cb_ch_off);
    uint32_t l_cb = get_locked_gray_clone_guest(c, &g_fs_cb_clone, chk_va);
    if (l_cb) {
        zc_wr32(c->mem, cb_va + cb_ch_off, l_cb);
        zc_wr32(c->mem, cb_va + cb_uc_off, l_cb);
    }
}

static void hook_OptionsDialog_Ctor(ZcCpu *c) {
    uint32_t dlg_va = c->ecx;
    zc_call_va_bypass_hook(c, g_syms.va_opt_ctor);
    const uint32_t dlg_min_sz = g_is_vc80 ? 0x170u : 0x148u;
    const uint32_t dlg_fs_off = g_is_vc80 ? 0x164u : 0x124u;
    if (!c->stop_flag && !c->fault_code && guest_range_ok(c, dlg_va, dlg_min_sz)) {
        uint32_t cb_fs = zc_rd32(c->mem, dlg_va + dlg_fs_off);
        lock_fullscreen_checkbox(c, cb_fs);
    }
}

static void hook_DrawCheckboxText(ZcCpu *c) {
    uint32_t g_va  = zc_rd32(c->mem, c->esp + 4u);
    uint32_t cb_va = zc_rd32(c->mem, c->esp + 12u);
    const uint32_t g_col_off = g_is_vc80 ? 0x30u : 0x20u;
    const uint32_t g_min_sz  = g_col_off + 16u;
    if (cb_va != 0u && cb_va == g_active_fs_cb_va &&
        guest_range_ok(c, g_va, g_min_sz) &&
        g_syms.va_img_sliver_ptr && g_syms.va_img_cap_ptr) {
        uint32_t saved_col[4];
        for (int i = 0; i < 4; ++i) saved_col[i] = zc_rd32(c->mem, g_va + g_col_off + (uint32_t)i * 4u);
        zc_wr32(c->mem, g_va + g_col_off + 0u,  142u);
        zc_wr32(c->mem, g_va + g_col_off + 4u,  142u);
        zc_wr32(c->mem, g_va + g_col_off + 8u,  142u);
        zc_wr32(c->mem, g_va + g_col_off + 12u, 220u);

        uint32_t orig_sliver = zc_rd32(c->mem, g_syms.va_img_sliver_ptr);
        uint32_t orig_cap    = zc_rd32(c->mem, g_syms.va_img_cap_ptr);
        uint32_t l_sliver    = get_locked_gray_clone_guest(c, &g_fs_sliver_clone, orig_sliver);
        uint32_t l_cap       = get_locked_gray_clone_guest(c, &g_fs_cap_clone, orig_cap);
        if (l_sliver) zc_wr32(c->mem, g_syms.va_img_sliver_ptr, l_sliver);
        if (l_cap)    zc_wr32(c->mem, g_syms.va_img_cap_ptr,    l_cap);

        zc_call_va_bypass_hook(c, g_syms.va_draw_cb_text);

        if (l_sliver) zc_wr32(c->mem, g_syms.va_img_sliver_ptr, orig_sliver);
        if (l_cap)    zc_wr32(c->mem, g_syms.va_img_cap_ptr,    orig_cap);
        for (int i = 0; i < 4; ++i) zc_wr32(c->mem, g_va + g_col_off + (uint32_t)i * 4u, saved_col[i]);
        return;
    }
    zc_call_va_bypass_hook(c, g_syms.va_draw_cb_text);
}

static void hook_OptionsDialog_CheckboxChecked(ZcCpu *c) {
    uint32_t id = zc_rd32(c->mem, c->esp + 4u);
    if (id == 2u) { /* Fullscreen checkbox locked to TRUE */
        const uint32_t cb_min_sz = g_is_vc80 ? 0xA0u : 0x70u;
        const uint32_t cb_ck_off = g_is_vc80 ? 0x90u : 0x60u;
        if (g_active_fs_cb_va && guest_range_ok(c, g_active_fs_cb_va, cb_min_sz)) {
            c->mem[g_active_fs_cb_va + cb_ck_off] = 1u;
        }
        uint32_t ret_eip = zc_rd32(c->mem, c->esp);
        c->esp += 12u;
        c->eip = ret_eip;
        return;
    }
    zc_call_va_bypass_hook(c, g_syms.va_opt_cb_checked);
}

static void hook_FinishOptionsDialog(ZcCpu *c) {
    const uint32_t cb_min_sz = g_is_vc80 ? 0xA0u : 0x70u;
    const uint32_t cb_ck_off = g_is_vc80 ? 0x90u : 0x60u;
    if (g_active_fs_cb_va && guest_range_ok(c, g_active_fs_cb_va, cb_min_sz)) {
        c->mem[g_active_fs_cb_va + cb_ck_off] = 1u;
    }
    zc_call_va_bypass_hook(c, g_syms.va_finish_opt);
    g_active_fs_cb_va = 0u;
}

static int native_is_vc80_guest(const ZcWin32Native *shim) {
    if (!shim || !shim->arena.base) return 0;
    const ZcNativePeImage *img = &shim->main_image;
    for (uint32_t s = 0; s < img->section_count; ++s) {
        const ZcNativePeSection *sec = &img->sections[s];
        if (strcmp(sec->name, ".zdata") != 0) continue;
        uint32_t sz = sec->vsize ? sec->vsize : sec->raw_size;
        if (sz < ZUMA_ABI_ZDATA_OFFSET + 20u) return 0;
        uint32_t va = sec->va + ZUMA_ABI_ZDATA_OFFSET;
        if (!zc_arena_is_va_committed(&shim->arena, va) ||
            !zc_arena_is_va_committed(&shim->arena, va + 19u)) return 0;
        ZumaAbiHeader hdr;
        memset(&hdr, 0, sizeof(hdr));
        memcpy(&hdr, shim->arena.base + va, 20u);
        if (hdr.magic == ZUMA_ABI_MAGIC && hdr.version == ZUMA_ABI_VER &&
            (hdr.flags & ZUMA_ABI_F_VC80)) {
            return 1;
        }
        return 0;
    }
    return 0;
}

void zc_native_blitter_on_dll_loaded(ZcWin32Native *shim, const ZcNativePeImage *img) {
    if (!shim || !img || !img->module_name[0]) return;
    const int is_vc80 = native_is_vc80_guest(shim);
    if (strcasecmp(img->module_name, "zumareshandler.dll") == 0) {
        uint32_t exp_thumb = zc_native_pe_find_export(img, "ZRH_DrawGauntletThumbnail");
        uint32_t exp_dims  = zc_native_pe_find_export(img, "ZRH_GauntletDimsAddrs");
        if (exp_thumb != 0u) {
            if (exp_dims != 0u && zc_arena_is_va_committed(&shim->arena, exp_dims + 7u)) {
                g_zrh_gaunt_frame_w_va = zc_rd32(shim->arena.base, exp_dims);
                g_zrh_gaunt_frame_h_va = zc_rd32(shim->arena.base, exp_dims + 4u);
            }
            g_zrh_gaunt_thumb_va = exp_thumb;
            zc_aot_register_native_hook(exp_thumb, hook_zrh_draw_gauntlet_thumbnail);
            ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " GauntletThumbnail bilinear scaler @ 0x%08x (gw=0x%08x, export)",
                    exp_thumb, g_zrh_gaunt_frame_w_va);
            return;
        }
        if (is_vc80) return;
        static const uint8_t sig_thumb[] = {
            0x57, 0x8D, 0x7C, 0x24, 0x08, 0x83, 0xE4, 0xF0,
            0xFF, 0x77, 0xFC, 0x55, 0x89, 0xE5, 0x57, 0x56,
            0x53, 0x81, 0xEC, 0x3C, 0x01, 0x00, 0x00, 0x8B,
            0x07, 0x8B, 0x35
        };
        static const uint8_t sig_thumb_gcc15[] = {
            0x55, 0x57, 0x56, 0x53, 0x81, 0xEC, 0x1C, 0x01, 0x00, 0x00,
            0x8B, 0x84, 0x24, 0x30, 0x01, 0x00, 0x00,
            0x89, 0x8C, 0x24, 0x80, 0x00, 0x00, 0x00,
            0x89, 0x84, 0x24, 0xA4, 0x00, 0x00, 0x00
        };
        for (uint32_t s = 0; s < img->section_count; ++s) {
            const ZcNativePeSection *sec = &img->sections[s];
            if (!(sec->chars & 0x20000000u) || sec->vsize < sizeof(sig_thumb) + 0xC0u ||
                sec->va >= ZC_ARENA_SIZE) continue;
            const uint8_t *code = shim->arena.base + sec->va;
            size_t sz = sec->vsize;
            for (size_t i = 0; i + sizeof(sig_thumb_gcc15) + 0xC0u <= sz; ++i) {
                int match_legacy = (code[i] == 0x57u && memcmp(code + i, sig_thumb, sizeof(sig_thumb)) == 0);
                int match_gcc15  = (!match_legacy && code[i] == 0x55u && memcmp(code + i, sig_thumb_gcc15, sizeof(sig_thumb_gcc15)) == 0);
                if (match_legacy || match_gcc15) {
                    uint32_t fn_va = sec->va + (uint32_t)i;
                    for (size_t j = i + 0x60u; j + 9u <= i + 0xC0u; ++j) {
                        if (code[j] == 0xA1u && code[j + 5u] == 0x85u && code[j + 6u] == 0xC0u &&
                            code[j + 7u] == 0x0Fu && code[j + 8u] == 0x8Fu) {
                            g_zrh_gaunt_frame_w_va = zc_rd32(code, (uint32_t)(j + 1u));
                            g_zrh_gaunt_frame_h_va = g_zrh_gaunt_frame_w_va + 4u;
                            break;
                        }
                    }
                    g_zrh_gaunt_thumb_va = fn_va;
                    zc_aot_register_native_hook(fn_va, hook_zrh_draw_gauntlet_thumbnail);
                    ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " GauntletThumbnail bilinear scaler @ 0x%08x (gw=0x%08x)",
                            fn_va, g_zrh_gaunt_frame_w_va);
                    break;
                }
            }
            if (g_zrh_gaunt_thumb_va) break;
        }
    } else if (strcasecmp(img->module_name, "zumatransition.dll") == 0) {
        uint32_t exp_up    = zc_native_pe_find_export(img, "ZT_UploadPlayerToSurface");
        uint32_t exp_addrs = zc_native_pe_find_export(img, "ZT_HookAddrs");
        if (exp_up != 0u && exp_addrs != 0u && zc_arena_is_va_committed(&shim->arena, exp_addrs + 7u)) {
            g_zt_player_ptr_va = zc_rd32(shim->arena.base, exp_addrs);
            g_zt_surf_ptr_va   = zc_rd32(shim->arena.base, exp_addrs + 4u);
            g_zt_upload_va     = exp_up;
            zc_aot_register_native_hook(exp_up, hook_zt_upload_player_to_surface);
            ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " upload_player_to_surface @ 0x%08x (player=0x%08x surf=0x%08x, export)",
                    exp_up, g_zt_player_ptr_va, g_zt_surf_ptr_va);
            return;
        }
        if (is_vc80) return;
        for (uint32_t s = 0; s < img->section_count; ++s) {
            const ZcNativePeSection *sec = &img->sections[s];
            if (!(sec->chars & 0x20000000u) || sec->vsize < 24u || sec->va >= ZC_ARENA_SIZE) continue;
            const uint8_t *code = shim->arena.base + sec->va;
            size_t sz = sec->vsize;
            for (size_t i = 0; i + 19u <= sz; ++i) {
                if (code[i] == 0xA1u &&
                    code[i + 5u] == 0x85u && code[i + 6u] == 0xC0u &&
                    code[i + 7u] == 0x0Fu && code[i + 8u] == 0x84u &&
                    code[i + 9u] == 0xABu && code[i + 10u] == 0x01u &&
                    code[i + 11u] == 0x00u && code[i + 12u] == 0x00u &&
                    code[i + 13u] == 0x8Bu && code[i + 14u] == 0x15u) {
                    uint32_t fn_va = sec->va + (uint32_t)i;
                    g_zt_player_ptr_va = zc_rd32(code, (uint32_t)(i + 1u));
                    g_zt_surf_ptr_va   = zc_rd32(code, (uint32_t)(i + 15u));
                    g_zt_upload_va = fn_va;
                    zc_aot_register_native_hook(fn_va, hook_zt_upload_player_to_surface);
                    ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " upload_player_to_surface @ 0x%08x (player=0x%08x surf=0x%08x)",
                            fn_va, g_zt_player_ptr_va, g_zt_surf_ptr_va);
                    break;
                }
            }
            if (g_zt_upload_va) break;
        }
    } else if (strcasecmp(img->module_name, "zumaextraoption.dll") == 0) {
        uint32_t dd_t = 0u, mem_t = 0u, dd_str_t = 0u, mem_str_t = 0u, gun_t = 0u;
        uint32_t exp_detours = zc_native_pe_find_export(img, "ZEO_BlitterDetours");
        if (exp_detours != 0u && zc_arena_is_va_committed(&shim->arena, exp_detours + 39u)) {
            if (is_vc80) {
                dd_t      = zc_rd32(shim->arena.base, exp_detours + 5u * 4u);
                mem_t     = zc_rd32(shim->arena.base, exp_detours + 6u * 4u);
                dd_str_t  = zc_rd32(shim->arena.base, exp_detours + 7u * 4u);
                mem_str_t = zc_rd32(shim->arena.base, exp_detours + 8u * 4u);
            } else {
                dd_t      = zc_rd32(shim->arena.base, exp_detours + 0u * 4u);
                mem_t     = zc_rd32(shim->arena.base, exp_detours + 1u * 4u);
                dd_str_t  = zc_rd32(shim->arena.base, exp_detours + 2u * 4u);
                mem_str_t = zc_rd32(shim->arena.base, exp_detours + 3u * 4u);
            }
            gun_t = zc_rd32(shim->arena.base, exp_detours + 4u * 4u);
        }
        if (!dd_t      && g_syms.va_dd_blt_rotated)  dd_t      = read_e9_target(&shim->arena, g_syms.va_dd_blt_rotated);
        if (!mem_t     && g_syms.va_mem_blt_rotated) mem_t     = read_e9_target(&shim->arena, g_syms.va_mem_blt_rotated);
        if (!dd_str_t  && g_syms.va_dd_stretch_blt)  dd_str_t  = read_e9_target(&shim->arena, g_syms.va_dd_stretch_blt);
        if (!mem_str_t && g_syms.va_mem_stretch_blt) mem_str_t = read_e9_target(&shim->arena, g_syms.va_mem_stretch_blt);
        if (!gun_t     && g_syms.va_gun_draw_scaled) gun_t     = read_e9_target(&shim->arena, g_syms.va_gun_draw_scaled);
        if (dd_t >= img->image_base && dd_t < img->image_base + img->image_size) {
            g_zeo_dd_rot_va = dd_t;
            zc_aot_register_native_hook(dd_t, hook_zeo_DDImage_BltRotated);
        }
        if (mem_t >= img->image_base && mem_t < img->image_base + img->image_size) {
            g_zeo_mem_rot_va = mem_t;
            zc_aot_register_native_hook(mem_t, hook_zeo_MemoryImage_BltRotated);
        }
        if (dd_str_t >= img->image_base && dd_str_t < img->image_base + img->image_size) {
            g_zeo_dd_str_va = dd_str_t;
            zc_aot_register_native_hook(dd_str_t, hook_zeo_DDImage_StretchBlt);
        }
        if (mem_str_t >= img->image_base && mem_str_t < img->image_base + img->image_size) {
            g_zeo_mem_str_va = mem_str_t;
            zc_aot_register_native_hook(mem_str_t, hook_zeo_MemoryImage_StretchBlt);
        }
        if (gun_t >= img->image_base && gun_t < img->image_base + img->image_size) {
            g_zeo_gun_scaled_va = gun_t;
            zc_aot_register_native_hook(gun_t, hook_zeo_Gun_DrawScaled);
        }
        uint32_t v3d_fn = zc_native_pe_find_export(img, "ZEO_IsVisual3DEnabled");
        if (v3d_fn != 0u) {
            g_zeo_is_v3d_fn_va = v3d_fn;
            if (zc_arena_is_va_committed(&shim->arena, v3d_fn + 5u) &&
                shim->arena.base[v3d_fn] == 0xA1u) {
                g_zeo_v3d_var_va = zc_rd32(shim->arena.base, v3d_fn + 1u);
            } else if (zc_arena_is_va_committed(&shim->arena, v3d_fn + 6u) &&
                       shim->arena.base[v3d_fn] == 0x8Bu &&
                       (shim->arena.base[v3d_fn + 1u] == 0x15u || shim->arena.base[v3d_fn + 1u] == 0x0Du)) {
                g_zeo_v3d_var_va = zc_rd32(shim->arena.base, v3d_fn + 2u);
            } else if (zc_arena_is_va_committed(&shim->arena, v3d_fn + 8u) &&
                       shim->arena.base[v3d_fn] == 0x31u &&
                       shim->arena.base[v3d_fn + 2u] == 0x83u &&
                       shim->arena.base[v3d_fn + 3u] == 0x3Du) {
                g_zeo_v3d_var_va = zc_rd32(shim->arena.base, v3d_fn + 4u);
            }
        }
        ZC_LOGI(TAG, "Intercepted zumaextraoption.dll blitters: DD=0x%08x Mem=0x%08x DDstr=0x%08x MemStr=0x%08x Gun=0x%08x V3dFn=0x%08x Var=0x%08x",
                g_zeo_dd_rot_va, g_zeo_mem_rot_va, g_zeo_dd_str_va, g_zeo_mem_str_va, g_zeo_gun_scaled_va, g_zeo_is_v3d_fn_va, g_zeo_v3d_var_va);
    } else if (strcasecmp(img->module_name, "zumablends.dll") == 0) {
        uint32_t found_va = zc_native_pe_find_export(img, "ZBL_BlendRectToSurfacePixels");
        if (found_va == 0u) {
            static const uint8_t sig[] = {
                0x57, 0x8D, 0x7C, 0x24, 0x08, 0x83, 0xE4, 0xF0,
                0xFF, 0x77, 0xFC, 0x55, 0x89, 0xE5, 0x57, 0x56,
                0x53, 0x89, 0xFB, 0x81, 0xEC, 0x8C, 0x00, 0x00, 0x00
            };
            static const uint8_t sig_gcc15[] = {
                0x55, 0x57, 0x56, 0x53, 0x83, 0xEC, 0x7C,
                0x8B, 0x9C, 0x24, 0xD8, 0x00, 0x00, 0x00,
                0x89, 0x54, 0x24, 0x48, 0x89, 0xDF, 0xC1, 0xFF, 0x08
            };
            for (uint32_t s = 0; s < img->section_count && !found_va; ++s) {
                const ZcNativePeSection *sec = &img->sections[s];
                if (!(sec->chars & 0x20000000u) || sec->vsize < sizeof(sig) || sec->va >= ZC_ARENA_SIZE) continue;
                uint32_t lo = sec->va;
                uint32_t hi = sec->va + sec->vsize;
                for (uint32_t va = lo; va + sizeof(sig) <= hi; ++va) {
                    if ((va & 0xFFFu) == 0u && !zc_arena_is_va_committed(&shim->arena, va)) {
                        va += 0xFFFu;
                        continue;
                    }
                    if (shim->arena.base[va] == sig[0] &&
                        zc_arena_is_va_committed(&shim->arena, va + sizeof(sig) - 1u) &&
                        memcmp(shim->arena.base + va, sig, sizeof(sig)) == 0) {
                        found_va = va;
                        break;
                    }
                    if (shim->arena.base[va] == sig_gcc15[0] &&
                        zc_arena_is_va_committed(&shim->arena, va + sizeof(sig_gcc15) - 1u) &&
                        memcmp(shim->arena.base + va, sig_gcc15, sizeof(sig_gcc15)) == 0) {
                        found_va = va;
                        break;
                    }
                }
            }
        }
        if (found_va != 0u) {
            g_zbl_blend_rect_va = found_va;
            zc_aot_register_native_hook(found_va, hook_zumablends_blend_rect);
            ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " Affinity blend engine @ 0x%08x (zumablends.dll)",
                    found_va);
        }
    }
}

static void hook_BgStars_UpdateLoop(ZcCpu *c) {
    if (__builtin_expect(!c || !c->shim || c->eip != g_bg_stars_loop_va ||
                         !g_bg_stars_maxy_ptr_slot_va || !g_bg_stars_expire_va || !g_bg_stars_done_va, 0)) {
        zc_call_va_bypass_hook(c, g_bg_stars_loop_va);
        return;
    }
    uint32_t maxy_va = zc_rd32(c->mem, g_bg_stars_maxy_ptr_slot_va);
    if (!guest_range_ok(c, maxy_va, 4u) || !guest_range_ok(c, c->esi, 0x68u)) {
        zc_call_va_bypass_hook(c, g_bg_stars_loop_va);
        return;
    }
    float max_y = 480.0f;
    memcpy(&max_y, c->mem + maxy_va, 4);
    uint32_t head = zc_rd32(c->mem, c->esi + 0x60u);
    uint32_t node = c->edi;
    BLIT_STAT(g_bg_stars_fast);
    for (int iter = 0; iter < 8192 && node != head; ++iter) {
        if (!guest_range_ok(c, node, 20u)) {
            c->edi = node;
            zc_call_va_bypass_hook(c, g_bg_stars_loop_va);
            return;
        }
        float y = 0.0f, vy = 0.0f;
        memcpy(&y, c->mem + node + 12u, 4);
        memcpy(&vy, c->mem + node + 16u, 4);
        y += vy;
        memcpy(c->mem + node + 12u, &y, 4);
        if (y >= max_y) {
            c->edi = node;
            c->eip = g_bg_stars_expire_va;
            return;
        }
        node = zc_rd32(c->mem, node);
    }
    c->edi = node;
    c->eip = (node == head) ? g_bg_stars_done_va : g_bg_stars_loop_va;
}

static void find_and_hook_bg_stars_loop(ZcWin32Native *shim) {
    g_bg_stars_loop_va = 0u;
    g_bg_stars_maxy_ptr_slot_va = 0u;
    g_bg_stars_expire_va = 0u;
    g_bg_stars_done_va = 0u;
    if (!shim || !shim->arena.base || g_is_vc80) return;
    /* VC70 Background::Update star loop:
     * 8B 38 3B 7E 60 74 49 D9 47 10 D8 47 0C D9 57 0C D8 1D ?? ?? ?? ?? DF E0 F6 C4 01 75 2C */
    static const uint8_t p_head[] = { 0x8Bu, 0x38u, 0x3Bu, 0x7Eu, 0x60u, 0x74u, 0x49u,
                                      0xD9u, 0x47u, 0x10u, 0xD8u, 0x47u, 0x0Cu,
                                      0xD9u, 0x57u, 0x0Cu, 0xD8u, 0x1Du };
    static const uint8_t p_tail[] = { 0xDFu, 0xE0u, 0xF6u, 0xC4u, 0x01u, 0x75u, 0x2Cu };
    const ZcNativePeImage *img = &shim->main_image;
    for (uint32_t s = 0; s < img->section_count; ++s) {
        const ZcNativePeSection *sec = &img->sections[s];
        if (!(sec->chars & 0x20000000u) || sec->vsize < 40u || sec->va >= ZC_ARENA_SIZE) continue;
        const uint8_t *code = shim->arena.base + sec->va;
        size_t sz = sec->vsize;
        for (size_t i = 0; i + 30u <= sz; ++i) {
            if (code[i] == 0x8Bu &&
                memcmp(code + i, p_head, sizeof(p_head)) == 0 &&
                memcmp(code + i + 22u, p_tail, sizeof(p_tail)) == 0) {
                uint32_t mva = sec->va + (uint32_t)i;
                g_bg_stars_loop_va          = mva + 7u;
                g_bg_stars_maxy_ptr_slot_va = mva + 18u;
                g_bg_stars_expire_va        = mva + 29u;
                g_bg_stars_done_va          = mva + 80u;
                zc_aot_register_native_hook(g_bg_stars_loop_va, hook_BgStars_UpdateLoop);
                ZC_LOGI(TAG, "Injected native " ZC_ARCH_NAME " BgStars loop @ 0x%08x (maxy_slot=0x%08x expire=0x%08x done=0x%08x)",
                        g_bg_stars_loop_va, g_bg_stars_maxy_ptr_slot_va,
                        g_bg_stars_expire_va, g_bg_stars_done_va);
                return;
            }
        }
    }
}

void zc_native_blitter_install(ZcWin32Native *shim) {
    if (!shim) return;
    g_zeo_mem_rot_va = 0u;
    g_zeo_dd_rot_va = 0u;
    g_zeo_mem_str_va = 0u;
    g_zeo_dd_str_va = 0u;
    g_zeo_gun_scaled_va = 0u;
    g_zeo_is_v3d_fn_va = 0u;
    g_zeo_v3d_var_va = 0u;
    g_zbl_blend_rect_va = 0u;
    g_zt_upload_va = 0u;
    g_zt_player_ptr_va = 0u;
    g_zt_surf_ptr_va = 0u;
    g_zrh_gaunt_thumb_va = 0u;
    g_zrh_gaunt_frame_w_va = 0u;
    g_zrh_gaunt_frame_h_va = 0u;
    g_active_fs_cb_va = 0u;

    g_is_vc80 = native_is_vc80_guest(shim);
    zc_guest_resolve_zuma(&shim->arena, &shim->main_image, &g_syms);
    shim->zuma_app_ptr_va       = g_syms.va_zuma_app_ptr;
    shim->board_pause_off       = g_syms.off_board_paused;
    shim->edit_widget_vtable_va = g_syms.va_edit_widget_vtable;

    if (g_syms.va_commit_bits)        zc_aot_register_native_hook(g_syms.va_commit_bits,        hook_MemoryImage_CommitBits);
    if (g_syms.va_normal_blt)         zc_aot_register_native_hook(g_syms.va_normal_blt,         hook_DDImage_NormalBlt);
    if (g_syms.va_additive_blt)       zc_aot_register_native_hook(g_syms.va_additive_blt,       hook_DDImage_AdditiveBlt);
    if (g_syms.va_normal_fillrect)    zc_aot_register_native_hook(g_syms.va_normal_fillrect,    hook_DDImage_NormalFillRect);
    if (g_syms.va_additive_fillrect)  zc_aot_register_native_hook(g_syms.va_additive_fillrect,  hook_DDImage_AdditiveFillRect);
    if (g_syms.va_mem_blt)            zc_aot_register_native_hook(g_syms.va_mem_blt,            hook_MemoryImage_Blt);
    if (g_syms.va_mem_fillrect)       zc_aot_register_native_hook(g_syms.va_mem_fillrect,       hook_MemoryImage_FillRect);
    if (g_syms.va_get_jpeg_image)     zc_aot_register_native_hook(g_syms.va_get_jpeg_image,     hook_GetJPEGImage);
    if (g_syms.va_get_png_image)      zc_aot_register_native_hook(g_syms.va_get_png_image,      hook_GetPNGImage);
#ifdef __ANDROID__
    if (g_syms.va_opt_ctor)           zc_aot_register_native_hook(g_syms.va_opt_ctor,           hook_OptionsDialog_Ctor);
    if (g_syms.va_opt_cb_checked)     zc_aot_register_native_hook(g_syms.va_opt_cb_checked,     hook_OptionsDialog_CheckboxChecked);
    if (g_syms.va_finish_opt)         zc_aot_register_native_hook(g_syms.va_finish_opt,         hook_FinishOptionsDialog);
    if (g_syms.va_draw_cb_text)       zc_aot_register_native_hook(g_syms.va_draw_cb_text,       hook_DrawCheckboxText);
#endif
    if (g_syms.va_png_filter_row)     zc_aot_register_native_hook(g_syms.va_png_filter_row,     hook_png_read_filter_row);
    if (g_syms.va_dd_stretch_blt)     zc_aot_register_native_hook(g_syms.va_dd_stretch_blt,     hook_DDImage_StretchBlt);
    if (g_syms.va_mem_stretch_blt)    zc_aot_register_native_hook(g_syms.va_mem_stretch_blt,    hook_MemoryImage_StretchBlt);
    if (g_syms.va_dd_blt_rotated)     zc_aot_register_native_hook(g_syms.va_dd_blt_rotated,     hook_DDImage_BltRotated);
    if (g_syms.va_mem_blt_rotated)    zc_aot_register_native_hook(g_syms.va_mem_blt_rotated,    hook_MemoryImage_BltRotated);
    if (g_syms.va_gun_draw_scaled)    zc_aot_register_native_hook(g_syms.va_gun_draw_scaled,    hook_Gun_DrawScaled);
    if (g_syms.va_dd_draw_cursor_to)  zc_aot_register_native_hook(g_syms.va_dd_draw_cursor_to,  hook_DDInterface_DrawCursorTo);
    if (g_syms.va_dd_set_cursor_img)  zc_aot_register_native_hook(g_syms.va_dd_set_cursor_img,  hook_DDInterface_SetCursorImage);
    find_and_hook_bg_stars_loop(shim);
    g_blitter_hooks_installed = 1;

    ZC_LOGI(TAG, "Dynamic " ZC_ARCH_NAME " blitter hooks ready (CommitBits=0x%08x NormalBlt=0x%08x AddBlt=0x%08x NormalFillRect=0x%08x AddFillRect=0x%08x MemBlt=0x%08x MemFillRect=0x%08x GetJPEG=0x%08x GetPNG=0x%08x OptFs=0x%08x StrDD=0x%08x StrMem=0x%08x RotDD=0x%08x RotMem=0x%08x GunSc=0x%08x Cur=0x%08x/0x%08x)",
            g_syms.va_commit_bits, g_syms.va_normal_blt, g_syms.va_additive_blt,
            g_syms.va_normal_fillrect, g_syms.va_additive_fillrect,
            g_syms.va_mem_blt, g_syms.va_mem_fillrect, g_syms.va_get_jpeg_image, g_syms.va_get_png_image,
            g_syms.va_opt_ctor,
            g_syms.va_dd_stretch_blt, g_syms.va_mem_stretch_blt,
            g_syms.va_dd_blt_rotated, g_syms.va_mem_blt_rotated,
            g_syms.va_gun_draw_scaled, g_syms.va_dd_set_cursor_img, g_syms.va_dd_draw_cursor_to);
}
