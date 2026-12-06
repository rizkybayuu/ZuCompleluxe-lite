#ifndef ZC_SITE_RESOLVER_H
#define ZC_SITE_RESOLVER_H

#include "zc_pe_core.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_HOLEMGR_MAX_HOLES    10
#define ZC_HOLEMGR_BUFFER_SIZE  0x308
#define ZC_PRIO_SITE_COUNT      14

typedef struct {
    uint32_t va;
    uint8_t  len;
    uint8_t  prefix[8];
    uint8_t  prefix_len;
    uint8_t  kind; /* 0=ball, 1=bomb, 2=light, 3=powerup */
} zc_ec_img_site_t;

typedef enum {
    ZC_PL_SITE_A = 0,
    ZC_PL_SITE_XD,
    ZC_PL_SITE_B,
    ZC_PL_SITE_C,
    ZC_PL_SITE_D,
    ZC_PL_SITE_E,
    ZC_PL_SITE_M4,
    ZC_PL_SITE_F,
    ZC_PL_SITE_S1,
    ZC_PL_SITE_S3,
    ZC_PL_SITE_S4,
    ZC_PL_SITE_DL,
    ZC_PL_SITE_G,
    ZC_PL_SITE_NB
} zc_pl_site_id_t;

typedef struct {
    uint32_t va;
    uint32_t raw_off;
    uint8_t  patch_len;
    uint32_t orig_call;
} zc_pl_site_t;

typedef enum {
    ZC_EDITION_VC70_1001        = 0,
    ZC_EDITION_VC80_STEAM       = 1,
    ZC_EDITION_VC80_POPCAP_1100 = 2
} zc_engine_edition_t;

typedef struct {
    /* PE & GARR/zumares classification */
    uint32_t image_base;
    uint32_t oep_crt; /* WinMainCRTStartup resolved via AOB */
    bool     has_garr;
    bool     has_zumares_import;
    zc_engine_edition_t edition;
    bool                is_vc80;
    uint32_t            widget_bias; /* 0x00 on VC70, 0x30 on VC80 */
    uint32_t            app_bias;    /* 0x00 on VC70, 0x154 on Steam VC80, 0x15C on PopCap 1.1.0.0 */

    /* --- 81 Baseline Engine & Stage 1/2/Credits Sites --- */
    uint32_t stage2_desc_site1;
    uint32_t stage2_desc_site2;
    uint32_t stage2_desc_site3;
    uint32_t stage2_bind_va;
    uint32_t stage2_swap_count;
    uint32_t stage2_clamp_site;
    uint32_t stage2_hole_hook1;
    uint32_t stage2_hole_hook2;
    uint32_t stage2_hole_hook3;
    uint32_t stage2_ball_set_waypoint;
    uint32_t stage2_ball_get_waypoint;
    uint32_t stage2_spatial_add1;
    uint32_t stage2_spatial_add2;
    uint32_t stage2_overlay_draw;
    uint32_t stage2_hole_bg_end;
    uint32_t stage2_hole_draw_loop;
    uint32_t stage2_static_board_draw;
    uint32_t count_fn;

    uint32_t stage1_opnew;
    uint32_t stage1_ctor_hook;
    uint32_t stage1_swap_region;
    uint32_t stage1_dtor_va;
    uint32_t stage1_holemgr_alloc;
    uint32_t stage1_holemgr_credits_alloc;
    uint32_t stage1_holemgr_eh_ctor;
    uint32_t stage1_holemgr_eh_dtor;
    uint32_t stage1_extra1;
    uint32_t stage1_extra1_init; /* VC80 pre-loop init at stage1_extra1 - 10 */
    uint32_t stage1_extra2;
    uint32_t stage1_extra2_init; /* VC80 pre-loop init at stage1_extra2 - 11 */
    uint32_t stage1_extra3_base;
    uint32_t stage1_extra4_base;

    uint32_t curve_ctor;
    uint32_t curvedesc_ctor;
    uint32_t str_assign;
    uint32_t curve_init;

    uint32_t stage1_credits_table;
    uint32_t stage1_credits_count;
    uint32_t stage1_credits_draw_hook;
    uint32_t stage1_credits_click_hook;
    uint32_t draw_image_rect;
    uint32_t credits_count_ptr;
    uint32_t graphics_set_font;
    uint32_t font_header;
    uint32_t font_name;
    uint32_t font_title;
    uint32_t original_credits_table;
    uint32_t image_dialog_button_ptr;
    uint32_t zuma_app_ptr;
    uint32_t font_dialog_ptr;
    uint32_t graphics_set_color;

    uint32_t stage1_extra3_sub[3];
    uint32_t stage1_extra4_sub[3];
    uint32_t stage1_staging[3];
    uint32_t stage1_active[19];

    uint32_t stage2_treasure_clamp_a;
    uint32_t stage2_treasure_clamp_b;
    uint32_t stage2_descreset_clamp_a;
    uint32_t stage2_descreset_clamp_b;

    /* --- ZCCredit extra --- */
    uint32_t zcc_table_orig;

    /* --- ExtraColor (Full only) --- */
    bool     has_extracolor;
    uint32_t ec_extract_site;
    uint32_t ec_vanilla_extract;
    uint32_t ec_get_image;
    uint32_t ec_vanilla_globals[6][6];
    uint32_t ec_old_pal[4]; /* rgb, spark, shadow, proj */
    uint32_t ec_sentinel_off;
    uint32_t ec_loop_off;
    uint32_t ec_loop_va;
    uint32_t ec_mode_off;
    uint32_t ec_mode_va;
    zc_ec_img_site_t ec_img_sites[8];
    uint32_t ec_part_ref_vas[3];
    uint32_t ec_purot_stride_va;
    uint32_t ec_purot_ref_vas[3];
    uint32_t ec_blrot_ref_vas[3];
    uint32_t ec_clean_part_vas[2];
    uint32_t ec_clean_blrot_vas[2];
    uint32_t ec_clean_purot_va;
    uint32_t ec_clean_stride_byte_va;
    uint32_t ec_clean_cmp_byte_va;
    uint8_t  ec_mode_len;
    uint8_t  ec_loop_len;
    bool     ec_purot_has_push_edi;

    /* --- AnimHook & Image Hierarchy --- */
    bool     has_animhook;
    uint32_t anim_hook_va;
    uint32_t anim_bits_va;
    uint32_t anim_loadimg_va;
    bool     has_img_hier;
    uint32_t img_jpg_p1_va;
    uint32_t img_jpg_p2_va;
    uint32_t img_jpg_call_va;
    uint32_t img_png_p1_va;
    uint32_t img_png_p2_va;
    uint32_t img_png_call_va;

    /* --- CustomMap --- */
    uint32_t cm_site_a;
    uint8_t  cm_disp_bytes_a[6];
    uint32_t cm_site_b;
    uint32_t cm_fn_b;
    uint32_t cm_site_c;
    uint32_t cm_target_c;
    uint8_t  cm_disp_bytes_c[4];
    uint8_t  cm_disp_len_c;
    uint32_t cm_site_d;
    uint32_t cm_draw_fn;
    uint32_t cm_imm_d;
    uint32_t cm_tag_x;
    uint32_t cm_site_e;
    uint32_t cm_fn_get_level_desc;
    uint32_t cm_site_random;
    uint32_t cm_fn_pick_random_vanilla;
    uint32_t cm_site_gauntlet;
    uint32_t cm_fn_pick_gauntlet_vanilla;
    uint32_t cm_fn_assign_sub;
    uint32_t cm_rabbit_unlock;
    uint32_t cm_fn_color_ctor;
    uint32_t cm_fn_set_color;
    uint32_t cm_fn_assign_str;

    /* --- PrioLayer --- */
    zc_pl_site_t pl_sites[ZC_PRIO_SITE_COUNT];
    uint8_t      pl_site_a_stolen[14];

    /* --- TestingKit --- */
    uint32_t tk_site_a;
    uint32_t tk_site_a2;
    uint32_t tk_skip_target_a2;
    uint32_t tk_site_b;
    uint32_t tk_site_c;
    uint32_t tk_set_color_va;
    uint32_t tk_site_d;
    uint32_t tk_orig_get_profile;
    uint32_t tk_site_e;
    uint32_t tk_site_f;
    uint32_t tk_lock_target_f;
    uint32_t tk_unlock_target_f;
    uint32_t tk_site_g;
    uint32_t tk_site_h;
    uint32_t tk_continue_target_h;
    uint32_t tk_site_i;
    uint32_t tk_orig_btn_draw;
    uint32_t tk_site_j;
    uint32_t tk_cleanup_target_j;
    uint32_t tk_continue_target_j;
    uint32_t tk_site_k;
    uint32_t tk_continue_target_k;
    uint8_t  tk_disp_k[5];
    uint32_t tk_site_l;
    uint32_t tk_continue_target_l;
    uint32_t tk_site_m;
    uint32_t tk_continue_target_m;
    uint32_t tk_site_n;
    uint32_t tk_skip_target_n;
    uint32_t tk_continue_target_n;
    uint32_t tk_site_o;
    uint32_t tk_continue_target_skip_o;
    uint32_t tk_continue_target_vanilla_o;
    uint32_t tk_site_p;
    uint32_t tk_continue_target_p;
    uint32_t tk_skip_target_p;
    uint32_t tk_site_q;
    uint32_t tk_continue_target_q;
    uint32_t tk_site_r;
    uint32_t tk_ptr_help_front_r;
    uint32_t tk_fn_draw_image_r;
    uint32_t tk_continue_target_r;
    uint32_t tk_upd_va;

    /* --- CustomRes --- */
    uint32_t cr_initdx;
    uint32_t cr_fill;
    uint32_t cr_dd_call_a;
    uint32_t cr_dd_call_b;
    uint32_t cr_dd_call_c;
    uint32_t cr_gfx_call;
    uint32_t cr_ds_call;
    uint32_t cr_ddinit;
    uint32_t cr_gfx;
    uint32_t cr_ds;
    uint32_t cr_h4;
    uint32_t cr_h6_move;
    uint32_t cr_h6_move_fn;
    uint32_t cr_h6_drag;
    uint32_t cr_h6_drag_fn;
    uint32_t cr_bullet_l;
    uint32_t cr_bullet_t;
    uint32_t cr_bullet_fcomp_va;
    uint32_t cr_bullet_r;
    uint32_t cr_bullet_b;
    uint32_t cr_drag_clamp;
    uint32_t cr_drag_jge;
    uint32_t cr_drag_next;
    uint32_t cr_drag_tail;
    uint32_t cr_board_h;
    uint32_t cr_board_resize;
    uint32_t cr_initdx_vtbl_offs[3];
    uint8_t  cr_initdx_vtbl_count;
    uint32_t cr_remap_mouse;
    uint8_t  cr_remap_mouse_len;

    /* Core engine RVAs / offsets exported into ZumaAbiHeader (.zdata+0x10) */
    uint32_t abi_sexy_get_image;
    uint32_t abi_ddimage_ctor;
    uint32_t abi_ddimage_dtor;
    uint32_t abi_ddimage_vtbl;
    uint32_t abi_imagelib_ctor;
    uint32_t abi_resmgr_doloadimage;
    uint32_t abi_widgetmgr_drawscreen;
    uint32_t abi_gfx_draw_xy;
    uint32_t abi_gfx_draw_src;
    uint32_t abi_gfx_draw_dst_src;
    uint32_t abi_gfx_draw_fxy;
    uint32_t abi_gfx_set_draw_mode;
    uint32_t abi_app_set_cursor;
    uint32_t abi_resmgr_imgmap_offset;
    uint32_t abi_wm_mouse_y_offset;
} zc_resolved_sites_t;

bool zc_resolve_all_sites(
    const zc_pe_t *pe,
    bool is_lite,
    zc_resolved_sites_t *out,
    char *err_buf,
    size_t err_buf_sz
);

#ifdef __cplusplus
}
#endif

#endif /* ZC_SITE_RESOLVER_H */
