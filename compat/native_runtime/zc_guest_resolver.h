#ifndef ZC_GUEST_RESOLVER_H
#define ZC_GUEST_RESOLVER_H

#include "zc_native_cpu.h"
#include "zc_pe_loader_native.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ZcResolvedZumaSyms {
    uint32_t va_zuma_app_ptr;
    uint32_t off_board_paused;

    uint32_t va_mem_img_vt;
    uint32_t va_dd_img_vt;
    uint32_t va_imagelib_img_vt;

    uint32_t va_commit_bits;
    uint32_t va_normal_blt;
    uint32_t va_additive_blt;
    uint32_t va_normal_fillrect;
    uint32_t va_additive_fillrect;
    uint32_t va_mem_blt;
    uint32_t va_mem_fillrect;
    uint32_t va_mem_stretch_blt;
    uint32_t va_dd_stretch_blt;
    uint32_t va_mem_blt_rotated;
    uint32_t va_dd_blt_rotated;

    uint32_t va_sexy_get_image;
    uint32_t va_op_new;
    uint32_t va_dd_img_ctor;
    uint32_t va_iat_createfilea;

    uint32_t va_get_jpeg_image;
    uint32_t va_get_png_image;
    uint32_t va_png_filter_row;

    uint32_t va_opt_ctor;
    uint32_t va_opt_cb_checked;
    uint32_t va_finish_opt;
    uint32_t va_draw_cb_text;
    uint32_t va_img_sliver_ptr;
    uint32_t va_img_cap_ptr;

    uint32_t va_gun_draw_scaled;
    uint32_t va_dd_draw_cursor_to;
    uint32_t va_dd_set_cursor_img;
    uint32_t va_edit_widget_vtable;
} ZcResolvedZumaSyms;

int zc_guest_resolve_zuma(const ZcMemArena *arena, const ZcNativePeImage *img,
                          ZcResolvedZumaSyms *out_syms);

uint32_t zc_guest_find_aob_in_image(const ZcMemArena *arena, const ZcNativePeImage *img,
                                    const char *pattern, int require_unique,
                                    int *out_match_count);

#ifdef __cplusplus
}
#endif

#endif /* ZC_GUEST_RESOLVER_H */
