#include "zc_pe_stages_int.h"
#include <string.h>

static void wr_u32_le(uint8_t *p, uint32_t v) {
    memcpy(p, &v, sizeof(v));
}

static bool write_u32_va(zc_pe_t *pe, uint32_t va, uint32_t val) {
    DWORD off = zc_pe_va_to_offset(pe, va);
    if (off == (DWORD)-1 || (size_t)off + 4 > pe->size) return false;
    wr_u32_le(pe->data + off, val);
    return true;
}

/* ---- Stage 6: Custom Map Gauntlet (.zcm) ---- */

bool zc_stage_custommap(
    zc_pe_t *pe, const zc_resolved_sites_t *sites,
    zc_upx_log_fn logger, char *err, size_t err_sz
) {
    if (zc_pe_find_section(pe, ".zcm")) {
        if (logger) logger("  [INFO] .zcm section already present");
        return true;
    }

    if (!sites->cm_site_a || !sites->cm_site_b || !sites->cm_fn_b ||
        !sites->cm_site_c || !sites->cm_target_c || !sites->cm_site_d ||
        !sites->cm_draw_fn || !sites->cm_fn_get_level_desc ||
        !sites->cm_site_random || !sites->cm_fn_pick_random_vanilla ||
        !sites->cm_site_gauntlet || !sites->cm_fn_pick_gauntlet_vanilla ||
        !sites->cm_fn_assign_sub || !sites->cm_rabbit_unlock ||
        !sites->cm_fn_color_ctor || !sites->cm_fn_set_color ||
        !sites->cm_fn_assign_str ||
        (!sites->is_vc80 && (sites->cm_disp_len_c == 0 || sites->cm_disp_len_c > sizeof(sites->cm_disp_bytes_c)))) {
        zc_st_err(err, err_sz, "Missing resolved sites for .zcm stage");
        return false;
    }

    uint32_t iat_adj = zc_stage_find_iat(pe, "zumacustommap.dll", "zcm_AdjustCount");
    uint32_t iat_id  = zc_stage_find_iat(pe, "zumacustommap.dll", "zcm_GetSrcId");
    uint32_t iat_nm  = zc_stage_find_iat(pe, "zumacustommap.dll", "zcm_GetSrcName");
    uint32_t iat_v   = zc_stage_find_iat(pe, "zumacustommap.dll", "zcm_GetV");
    uint32_t iat_rnd = zc_stage_find_iat(pe, "zumacustommap.dll", "zcm_PickRandomLevel");
    uint32_t iat_gnt = zc_stage_find_iat(pe, "zumacustommap.dll", "zcm_PickGauntletLevel");
    if (!iat_adj || !iat_id || !iat_nm || !iat_v || !iat_rnd || !iat_gnt) {
        zc_st_err(err, err_sz, "Missing IAT imports for zumacustommap.dll");
        return false;
    }

    zc_asm_t a;
    zc_asm_init(&a, zc_st_next_sec_va(pe));

    uint32_t va_str_cm = zc_asm_va(&a);
    zc_asm_str(&a, "CUSTOM MAP");
    zc_asm_pad16(&a, 0xCC);

    /* Cave A: Adjust level count */
    uint32_t va_cave_a = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_adj); zc_asm_u8(&a, 0x00);
        size_t jz_van = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, 0x51); zc_asm_u8(&a, 0x52);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_adj);
        if (!sites->is_vc80) {
            zc_asm_u8(&a, 0x5A); zc_asm_u16(&a, 0xC289); zc_asm_u8(&a, 0x59);
        } else {
            /* On VC80, count is in EAX; restore EDX & ECX without overwriting EDX */
            zc_asm_u8(&a, 0x5A); zc_asm_u8(&a, 0x59);
        }
        zc_asm_patch_j8(&a, jz_van);
        zc_asm_bytes(&a, sites->cm_disp_bytes_a, 6);
        zc_asm_jmp(&a, sites->cm_site_a + 6u);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave B: Route level id & display name */
    uint32_t va_cave_b = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_v); zc_asm_u8(&a, 0x00);
        size_t jz_init = zc_asm_j8_ph(&a, 0x74);

        static const uint8_t b_head[] = {
            0x53, 0x56, 0x57, 0x55, 0x51,
            0xFF, 0x15
        };
        zc_asm_bytes(&a, b_head, sizeof(b_head));
        zc_asm_u32(&a, iat_v);
        static const uint8_t b_cmp[] = { 0x89, 0xC2, 0x8B, 0x44, 0x24, 0x18, 0x39, 0xD0 };
        zc_asm_bytes(&a, b_cmp, sizeof(b_cmp));
        size_t jle_van = zc_asm_j8_ph(&a, 0x7E);

        static const uint8_t b_id[] = { 0x29, 0xD0, 0x48, 0x89, 0xC6, 0x56, 0xFF, 0x15 };
        zc_asm_bytes(&a, b_id, sizeof(b_id));
        zc_asm_u32(&a, iat_id);
        static const uint8_t b_tst[] = { 0x5A, 0x85, 0xC0 };
        zc_asm_bytes(&a, b_tst, sizeof(b_tst));
        size_t jz_van2 = zc_asm_j8_ph(&a, 0x74);

        static const uint8_t b_asg1[] = { 0x6A, 0xFF, 0x6A, 0x00, 0x50, 0x8B, 0x4C, 0x24, 0x28 };
        zc_asm_bytes(&a, b_asg1, sizeof(b_asg1));
        zc_asm_call(&a, sites->cm_fn_assign_sub);

        zc_asm_u8(&a, 0x56);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_nm);
        zc_asm_bytes(&a, b_tst, sizeof(b_tst));
        size_t jz_van3 = zc_asm_j8_ph(&a, 0x74);

        static const uint8_t b_asg2[] = { 0x6A, 0xFF, 0x6A, 0x00, 0x50, 0x8B, 0x4C, 0x24, 0x2C };
        zc_asm_bytes(&a, b_asg2, sizeof(b_asg2));
        zc_asm_call(&a, sites->cm_fn_assign_sub);

        static const uint8_t b_ret[] = { 0x59, 0x5D, 0x5F, 0x5E, 0x5B, 0xC2, 0x0C, 0x00 };
        zc_asm_bytes(&a, b_ret, sizeof(b_ret));

        zc_asm_patch_j8(&a, jle_van);
        zc_asm_patch_j8(&a, jz_van2);
        zc_asm_patch_j8(&a, jz_van3);
        static const uint8_t b_pop[] = { 0x59, 0x5D, 0x5F, 0x5E, 0x5B };
        zc_asm_bytes(&a, b_pop, sizeof(b_pop));
        zc_asm_patch_j8(&a, jz_init);
        zc_asm_jmp(&a, sites->cm_fn_b);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave C: Unlock custom maps */
    uint32_t va_cave_c = zc_asm_va(&a);
    {
        size_t jne_found = zc_asm_j8_ph(&a, 0x75);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_v); zc_asm_u8(&a, 0x00);
        size_t jz_null = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_v);
        if (!sites->is_vc80) {
            static const uint8_t c_cmp[] = { 0x39, 0x86, 0xEC, 0x00, 0x00, 0x00 };
            zc_asm_bytes(&a, c_cmp, sizeof(c_cmp));
            size_t jle_lock = zc_asm_j8_ph(&a, 0x7E);
            zc_asm_u16(&a, 0xD231);
            zc_asm_jmp(&a, sites->cm_rabbit_unlock);

            zc_asm_patch_j8(&a, jz_null);
            zc_asm_patch_j8(&a, jle_lock);
            zc_asm_jmp(&a, sites->cm_target_c);

            zc_asm_patch_j8(&a, jne_found);
            zc_asm_bytes(&a, sites->cm_disp_bytes_c, sites->cm_disp_len_c);
            zc_asm_jmp(&a, sites->cm_site_c + 5u);
        } else {
            static const uint8_t c_cmp[] = { 0x39, 0x86, 0x20, 0x01, 0x00, 0x00 };
            zc_asm_bytes(&a, c_cmp, sizeof(c_cmp));
            size_t jle_lock = zc_asm_j8_ph(&a, 0x7E);
            zc_asm_u16(&a, 0xC031); /* xor eax, eax */
            zc_asm_jmp(&a, sites->cm_rabbit_unlock);

            zc_asm_patch_j8(&a, jz_null);
            zc_asm_patch_j8(&a, jle_lock);
            zc_asm_jmp(&a, sites->cm_target_c);

            zc_asm_patch_j8(&a, jne_found);
            zc_asm_jmp(&a, sites->cm_site_c + 6u);
        }
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave D: Draw green "CUSTOM MAP" tag */
    uint32_t va_cave_d = zc_asm_va(&a);
    {
        zc_asm_call(&a, sites->cm_draw_fn);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_v); zc_asm_u8(&a, 0x00);
        size_t jz_null = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_v);
        if (!sites->is_vc80) {
            static const uint8_t d_cmp[] = { 0x39, 0x87, 0xEC, 0x00, 0x00, 0x00 };
            zc_asm_bytes(&a, d_cmp, sizeof(d_cmp));
        } else {
            static const uint8_t d_cmp[] = { 0x39, 0x87, 0x20, 0x01, 0x00, 0x00 };
            zc_asm_bytes(&a, d_cmp, sizeof(d_cmp));
        }
        size_t jle_back = zc_asm_j8_ph(&a, 0x7E);

        zc_asm_u8(&a, 0x53); /* push ebx */
        uint8_t col_disp = sites->is_vc80 ? 0xB0u : 0xD8u;
        uint8_t str_disp = sites->is_vc80 ? 0xD4u : 0xBCu;
        uint8_t d_grn[8] = { 0x68, 0x00, 0xFF, 0x00, 0x00, 0x8D, 0x4D, col_disp };
        zc_asm_bytes(&a, d_grn, sizeof(d_grn));
        zc_asm_call(&a, sites->cm_fn_color_ctor);
        uint8_t d_sc[6] = { 0x8D, 0x4D, col_disp, 0x51, 0x89, 0xF1 };
        zc_asm_bytes(&a, d_sc, sizeof(d_sc));
        zc_asm_call(&a, sites->cm_fn_set_color);

        zc_asm_u16(&a, 0x0A6A);
        zc_asm_u8(&a, 0x68); zc_asm_u32(&a, va_str_cm);
        uint8_t d_lea[3] = { 0x8D, 0x4D, str_disp };
        zc_asm_bytes(&a, d_lea, sizeof(d_lea));
        zc_asm_call(&a, sites->cm_fn_assign_str);

        static const uint8_t d_y[] = { 0x68, 0x04, 0x01, 0x00, 0x00 };
        zc_asm_bytes(&a, d_y, sizeof(d_y));
        zc_asm_u8(&a, 0x68); zc_asm_u32(&a, sites->cm_tag_x);
        uint8_t d_ds[6] = { 0x8D, 0x45, str_disp, 0x50, 0x89, 0xF1 };
        zc_asm_bytes(&a, d_ds, sizeof(d_ds));
        zc_asm_call(&a, sites->cm_draw_fn);

        uint8_t d_yel[8] = { 0x68, 0x00, 0xFF, 0xFF, 0x00, 0x8D, 0x4D, col_disp };
        zc_asm_bytes(&a, d_yel, sizeof(d_yel));
        zc_asm_call(&a, sites->cm_fn_color_ctor);
        zc_asm_bytes(&a, d_sc, sizeof(d_sc));
        zc_asm_call(&a, sites->cm_fn_set_color);
        zc_asm_u8(&a, 0x5B); /* pop ebx */

        zc_asm_patch_j8(&a, jz_null);
        zc_asm_patch_j8(&a, jle_back);
        zc_asm_jmp(&a, sites->cm_site_d + 5u);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave E (optional): SpriteMgr mWaveIdx zero-init */
    uint32_t va_cave_e = 0;
    if (sites->cm_site_e) {
        va_cave_e = zc_asm_va(&a);
        static const uint8_t e_body[] = {
            0x89, 0x5E, 0x74, 0x89, 0x5E, 0x78, 0x89, 0x5E, 0x7C,
            0x89, 0x9E, 0x80, 0x00, 0x00, 0x00, 0x88, 0x5E, 0x59
        };
        zc_asm_bytes(&a, e_body, sizeof(e_body));
        zc_asm_jmp(&a, sites->cm_site_e + 6u);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave F: PickRandomLevel hook */
    uint32_t va_cave_f = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_rnd); zc_asm_u8(&a, 0x00);
        size_t jz_van = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, 0x68); zc_asm_u32(&a, sites->cm_fn_get_level_desc);
        zc_asm_u8(&a, 0x68); zc_asm_u32(&a, sites->cm_fn_pick_random_vanilla);
        static const uint8_t f_args[] = {
            0xFF, 0x74, 0x24, 0x18, 0xFF, 0x74, 0x24, 0x18,
            0xFF, 0x74, 0x24, 0x18, 0xFF, 0x74, 0x24, 0x18,
            0x51, 0xFF, 0x15
        };
        zc_asm_bytes(&a, f_args, sizeof(f_args));
        zc_asm_u32(&a, iat_rnd);
        static const uint8_t f_ret[] = { 0x83, 0xC4, 0x1C, 0xC2, 0x10, 0x00 };
        zc_asm_bytes(&a, f_ret, sizeof(f_ret));
        zc_asm_patch_j8(&a, jz_van);
        zc_asm_jmp(&a, sites->cm_fn_pick_random_vanilla);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave G: PickGauntletLevel hook */
    uint32_t va_cave_g = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_gnt); zc_asm_u8(&a, 0x00);
        size_t jz_van = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, 0x68); zc_asm_u32(&a, sites->cm_fn_get_level_desc);
        zc_asm_u8(&a, 0x68); zc_asm_u32(&a, sites->cm_fn_pick_gauntlet_vanilla);
        static const uint8_t g_args[] = {
            0xFF, 0x74, 0x24, 0x14, 0xFF, 0x74, 0x24, 0x14,
            0xFF, 0x74, 0x24, 0x14, 0x51, 0xFF, 0x15
        };
        zc_asm_bytes(&a, g_args, sizeof(g_args));
        zc_asm_u32(&a, iat_gnt);
        static const uint8_t g_ret[] = { 0x83, 0xC4, 0x18, 0xC2, 0x0C, 0x00 };
        zc_asm_bytes(&a, g_ret, sizeof(g_ret));
        zc_asm_patch_j8(&a, jz_van);
        zc_asm_jmp(&a, sites->cm_fn_pick_gauntlet_vanilla);
        zc_asm_pad16(&a, 0xCC);
    }

    if (a.oom || a.overflow || !zc_pe_add_section(pe, ".zcm", a.buf, a.len, 0x60000020, 0)) {
        zc_asm_free(&a);
        zc_st_err(err, err_sz, "Failed to add .zcm section");
        return false;
    }
    zc_asm_free(&a);

    zc_stage_patch_jmp(pe, sites->cm_site_a, va_cave_a, 6);
    zc_stage_patch_call(pe, sites->cm_site_b, va_cave_b, 5);
    zc_stage_patch_jmp(pe, sites->cm_site_c, va_cave_c, sites->is_vc80 ? 6 : 5);
    zc_stage_patch_jmp(pe, sites->cm_site_d, va_cave_d, 5);
    if (sites->cm_site_e) {
        zc_stage_patch_jmp(pe, sites->cm_site_e, va_cave_e, 6);
    }
    zc_stage_patch_call(pe, sites->cm_site_random, va_cave_f, 5);
    zc_stage_patch_call(pe, sites->cm_site_gauntlet, va_cave_g, 5);

    if (logger) logger("  [OK] .zcm Custom Map stage applied");
    return true;
}

/* ---- Stage 7: Extended Credits (.zcc) ---- */

bool zc_stage_zccredit(
    zc_pe_t *pe, const zc_resolved_sites_t *sites,
    zc_upx_log_fn logger, char *err, size_t err_sz
) {
    if (zc_pe_find_section(pe, ".zcc")) {
        if (logger) logger("  [INFO] .zcc section already present");
        return true;
    }

    uint32_t orig_table = sites->zcc_table_orig ? sites->zcc_table_orig : sites->original_credits_table;
    if (!orig_table || !sites->stage1_credits_table ||
        !sites->stage1_credits_draw_hook || !sites->graphics_set_font ||
        !sites->stage1_credits_click_hook) {
        zc_st_err(err, err_sz, "Missing resolved sites for .zcc stage");
        return false;
    }

    uint32_t iat_tbl  = zc_stage_find_iat(pe, "zumacplxcredit.dll", "ZCC_GetCreditsTable");
    uint32_t iat_draw = zc_stage_find_iat(pe, "zumacplxcredit.dll", "ZCC_PreDrawCreditLine");
    uint32_t iat_clk  = zc_stage_find_iat(pe, "zumacplxcredit.dll", "ZCC_OnMouseDown");
    if (!iat_tbl || !iat_draw || !iat_clk) {
        zc_st_err(err, err_sz, "Missing IAT imports for zumacplxcredit.dll");
        return false;
    }

    zc_asm_t a;
    zc_asm_init(&a, zc_st_next_sec_va(pe));

    /* Cave A: Credits table getter */
    uint32_t va_cave_a = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_tbl); zc_asm_u8(&a, 0x00);
        size_t jz_fb = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_tbl);
        zc_asm_u8(&a, 0xC3);
        zc_asm_patch_j8(&a, jz_fb);
        zc_asm_u8(&a, 0xB8); zc_asm_u32(&a, orig_table);
        zc_asm_u8(&a, 0xC3);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave B: PreDrawCreditLine hook */
    uint32_t va_cave_b = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_draw); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t b_call_vc70[] = {
            0x50, 0x51, 0x52,
            0xFF, 0x75, 0xEC,
            0x8B, 0x55, 0xF0,
            0xFF, 0x32,
            0x56,
            0xFF, 0x75, 0x08,
            0xFF, 0x75, 0xE8,
            0xFF, 0x15
        };
        static const uint8_t b_call_vc80[] = {
            0x50, 0x51, 0x52,
            0xFF, 0x75, 0xF0,
            0x8B, 0x55, 0xEC,
            0xFF, 0x32,
            0x56,
            0xFF, 0x75, 0x08,
            0xFF, 0x75, 0xE8,
            0xFF, 0x15
        };
        if (sites->is_vc80) {
            zc_asm_bytes(&a, b_call_vc80, sizeof(b_call_vc80));
        } else {
            zc_asm_bytes(&a, b_call_vc70, sizeof(b_call_vc70));
        }
        zc_asm_u32(&a, iat_draw);
        static const uint8_t b_pop[] = { 0x83, 0xC4, 0x14, 0x5A, 0x59, 0x58 };
        zc_asm_bytes(&a, b_pop, sizeof(b_pop));
        zc_asm_patch_j8(&a, jz_skip);
        static const uint8_t b_van[] = { 0x8B, 0x4D, 0x08, 0x56 };
        zc_asm_bytes(&a, b_van, sizeof(b_van));
        zc_asm_call(&a, sites->graphics_set_font);
        zc_asm_jmp(&a, sites->stage1_credits_draw_hook + 9u);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave C: Widget::MouseDown hook */
    uint32_t va_cave_c = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_clk); zc_asm_u8(&a, 0x00);
        size_t jz_van = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t c_call[] = {
            0x51, 0x52,
            0xFF, 0x74, 0x24, 0x10,
            0xFF, 0x74, 0x24, 0x10,
            0xFF, 0x74, 0x24, 0x0C,
            0xFF, 0x15
        };
        zc_asm_bytes(&a, c_call, sizeof(c_call));
        zc_asm_u32(&a, iat_clk);
        static const uint8_t c_end[] = {
            0x83, 0xC4, 0x0C, 0x5A, 0x59, 0x85, 0xC0,
            0x74, 0x03, 0xC2, 0x0C, 0x00
        };
        zc_asm_bytes(&a, c_end, sizeof(c_end));
        zc_asm_patch_j8(&a, jz_van);
        if (sites->is_vc80) {
            static const uint8_t c_van_vc80[] = { 0x8B, 0x44, 0x24, 0x0C, 0x83, 0xF8, 0x03 };
            zc_asm_bytes(&a, c_van_vc80, sizeof(c_van_vc80));
            zc_asm_jmp(&a, sites->stage1_credits_click_hook + 7u);
        } else {
            static const uint8_t c_van[] = { 0xC6, 0x41, 0x1F, 0x01, 0xC2, 0x0C, 0x00 };
            zc_asm_bytes(&a, c_van, sizeof(c_van));
        }
        zc_asm_pad16(&a, 0xCC);
    }

    if (a.oom || a.overflow || !zc_pe_add_section(pe, ".zcc", a.buf, a.len, 0x60000020, 0)) {
        zc_asm_free(&a);
        zc_st_err(err, err_sz, "Failed to add .zcc section");
        return false;
    }
    zc_asm_free(&a);

    zc_stage_patch_call(pe, sites->stage1_credits_table, va_cave_a, 5);
    zc_stage_patch_jmp(pe, sites->stage1_credits_draw_hook, va_cave_b, 9);

    DWORD off_c = zc_pe_va_to_offset(pe, sites->stage1_credits_click_hook);
    if (sites->is_vc80) {
        if (off_c == (DWORD)-1 || (size_t)off_c + 7 > pe->size) {
            zc_st_err(err, err_sz, "Site Credits Click outside PE bounds");
            return false;
        }
        zc_stage_patch_jmp(pe, sites->stage1_credits_click_hook, va_cave_c, 7);
    } else {
        if (off_c == (DWORD)-1 || (size_t)off_c + 16 > pe->size) {
            zc_st_err(err, err_sz, "Site Credits Click outside PE bounds");
            return false;
        }
        uint8_t patch_c[16];
        patch_c[0] = 0xE9;
        int32_t rel_c = (int32_t)(va_cave_c - (sites->stage1_credits_click_hook + 5u));
        memcpy(patch_c + 1, &rel_c, 4);
        patch_c[5] = 0xC2; patch_c[6] = 0x0C; patch_c[7] = 0x00;
        memset(patch_c + 8, 0x90, 8);
        memcpy(pe->data + off_c, patch_c, 16);
    }

    if (logger) logger("  [OK] .zcc Extended Credits stage applied");
    return true;
}

/* ---- Stage 8: Priority Layering (.zprio) ---- */

static uint32_t emit_pl_drawhigh_hook(
    zc_asm_t *a, uint32_t iat_dh, const zc_pl_site_t *s,
    const uint8_t *pre, size_t pre_len,
    const uint8_t *post, size_t post_len,
    bool call_before_orig
) {
    uint32_t va = zc_asm_va(a);
    if (!call_before_orig) {
        zc_asm_call(a, s->orig_call);
    }
    zc_asm_u16(a, 0x3D83); zc_asm_u32(a, iat_dh); zc_asm_u8(a, 0x00);
    size_t jz_skip = zc_asm_j8_ph(a, 0x74);
    zc_asm_bytes(a, pre, pre_len);
    zc_asm_u16(a, 0x15FF); zc_asm_u32(a, iat_dh);
    zc_asm_bytes(a, post, post_len);
    zc_asm_patch_j8(a, jz_skip);
    if (call_before_orig) {
        zc_asm_call(a, s->orig_call);
    }
    zc_asm_jmp(a, s->va + 5u);
    return va;
}

bool zc_stage_priolayer(
    zc_pe_t *pe, const zc_resolved_sites_t *sites,
    zc_upx_log_fn logger, char *err, size_t err_sz
) {
    if (zc_pe_find_section(pe, ".zprio")) {
        if (logger) logger("  [INFO] .zprio section already present");
        return true;
    }

    for (size_t i = 0; i < ZC_PRIO_SITE_COUNT; ++i) {
        if (!sites->pl_sites[i].va || sites->pl_sites[i].patch_len < 5) {
            zc_st_err(err, err_sz, "Missing resolved sites for .zprio stage");
            return false;
        }
    }

    uint32_t iat_glb   = zc_stage_find_iat(pe, "zumapriority.dll", "ZPR_GetListBase");
    uint32_t iat_dh    = zc_stage_find_iat(pe, "zumapriority.dll", "ZPR_DrawHigh");
    uint32_t iat_bake  = zc_stage_find_iat(pe, "zumapriority.dll", "ZPR_DrawBake");
    uint32_t iat_load  = zc_stage_find_iat(pe, "zumapriority.dll", "ZPR_OnLoadBegin");
    uint32_t iat_destr = zc_stage_find_iat(pe, "zumapriority.dll", "ZPR_OnHoleMgrDestroy");
    uint32_t iat_dnode = zc_stage_find_iat(pe, "zumablends.dll",   "ZBL_DrawNode");
    uint32_t iat_hw    = zc_stage_find_iat(pe, "zumablends.dll",   "ZBL_HwBlendHook");
    uint32_t iat_sdraw = zc_stage_find_iat(pe, "zumapriority.dll", "ZPR_OnStateDraw");
    if (!iat_glb || !iat_dh || !iat_bake || !iat_load ||
        !iat_destr || !iat_dnode || !iat_hw || !iat_sdraw) {
        zc_st_err(err, err_sz, "Missing IAT imports for zumapriority.dll / zumablends.dll");
        return false;
    }

    zc_asm_t a;
    zc_asm_init(&a, zc_st_next_sec_va(pe));
    uint32_t cave_va[ZC_PRIO_SITE_COUNT];
    memset(cave_va, 0, sizeof(cave_va));

    /* Cave A: Load */
    {
        const zc_pl_site_t *s = &sites->pl_sites[ZC_PL_SITE_A];
        cave_va[ZC_PL_SITE_A] = zc_asm_va(&a);
        static const uint8_t head[] = { 0x83, 0xF8, 0x05, 0x7D, 0x05 };
        zc_asm_bytes(&a, head, sizeof(head));
        zc_asm_jmp(&a, s->va + 10u);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_glb); zc_asm_u8(&a, 0x00);
        size_t jz_clamp = zc_asm_j8_ph(&a, 0x74);
        zc_asm_bytes(&a, sites->pl_site_a_stolen, 14);
        if (!sites->is_vc80) {
            zc_asm_u8(&a, 0x50); zc_asm_u8(&a, 0x53);
            zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_glb);
            zc_asm_u16(&a, 0xD88B);
            zc_asm_jmp(&a, s->va + 30u);
        } else {
            /* On VC80: HoleMgr* in ESI; set EBX=[Slot+8], EDX=[EBX+4], ESI=Slot+4, jump s->va + 38u */
            zc_asm_u8(&a, 0x50); zc_asm_u8(&a, 0x56);
            zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_glb);
            static const uint8_t a_vc80_tail[] = { 0x8B, 0x58, 0x08, 0x8B, 0x53, 0x04, 0x8D, 0x70, 0x04 };
            zc_asm_bytes(&a, a_vc80_tail, sizeof(a_vc80_tail));
            zc_asm_jmp(&a, s->va + 38u);
        }
        zc_asm_patch_j8(&a, jz_clamp);
        static const uint8_t clamp[] = { 0xB8, 0x04, 0x00, 0x00, 0x00 };
        zc_asm_bytes(&a, clamp, sizeof(clamp));
        zc_asm_jmp(&a, s->va + 10u);
    }

    /* Cave B: Normal render */
    {
        static const uint8_t pre[] = { 0x53, 0x56 };
        cave_va[ZC_PL_SITE_B] = emit_pl_drawhigh_hook(&a, iat_dh, &sites->pl_sites[ZC_PL_SITE_B], pre, sizeof(pre), NULL, 0, false);
    }

    /* Cave C: State 6 render */
    {
        static const uint8_t pre[] = { 0x57, 0xFF, 0x76, 0x04 };
        static const uint8_t post[] = { 0x8B, 0xCE };
        cave_va[ZC_PL_SITE_C] = emit_pl_drawhigh_hook(&a, iat_dh, &sites->pl_sites[ZC_PL_SITE_C], pre, sizeof(pre), post, sizeof(post), true);
    }

    /* Cave D: Load-begin */
    {
        const zc_pl_site_t *s = &sites->pl_sites[ZC_PL_SITE_D];
        cave_va[ZC_PL_SITE_D] = zc_asm_va(&a);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_load); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, sites->is_vc80 ? 0x56u : 0x53u);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_load);
        zc_asm_patch_j8(&a, jz_skip);
        if (!sites->is_vc80) {
            static const uint8_t d_tail[] = { 0x8B, 0x43, 0x6C, 0x85, 0xC0 };
            zc_asm_bytes(&a, d_tail, sizeof(d_tail));
        } else {
            static const uint8_t d_tail[] = { 0x8B, 0x4E, 0x6C, 0x8B, 0x01 };
            zc_asm_bytes(&a, d_tail, sizeof(d_tail));
        }
        zc_asm_jmp(&a, s->va + 5u);
    }

    /* Cave E: Earthquake bake */
    {
        const zc_pl_site_t *s = &sites->pl_sites[ZC_PL_SITE_E];
        cave_va[ZC_PL_SITE_E] = zc_asm_va(&a);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_bake); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_j8_ph(&a, 0x74);
        if (!sites->is_vc80) {
            static const uint8_t e_pre[] = { 0x8D, 0x85, 0x50, 0xFF, 0xFF, 0xFF, 0x50, 0x56 };
            zc_asm_bytes(&a, e_pre, sizeof(e_pre));
            zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_bake);
            zc_asm_patch_j8(&a, jz_skip);
            static const uint8_t e_tail[] = { 0x8B, 0x4D, 0x08, 0x8B, 0x81, 0x8C, 0x00, 0x00, 0x00 };
            zc_asm_bytes(&a, e_tail, sizeof(e_tail));
            zc_asm_jmp(&a, s->va + 9u);
        } else {
            /* VC80: EDI = HoleMgr* (this), ESI = LevelDesc* ([ebp+8]) */
            static const uint8_t e_pre[] = { 0x8D, 0x85, 0x14, 0xFF, 0xFF, 0xFF, 0x50, 0x57 };
            zc_asm_bytes(&a, e_pre, sizeof(e_pre));
            zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_bake);
            zc_asm_patch_j8(&a, jz_skip);
            static const uint8_t e_tail[] = { 0x8B, 0x86, 0x8C, 0x00, 0x00, 0x00, 0x8B, 0x18 };
            zc_asm_bytes(&a, e_tail, sizeof(e_tail));
            zc_asm_jmp(&a, s->va + 8u);
        }
    }

    /* Cave M4: HoleMgr destroy */
    {
        const zc_pl_site_t *s = &sites->pl_sites[ZC_PL_SITE_M4];
        cave_va[ZC_PL_SITE_M4] = zc_asm_va(&a);
        static const uint8_t m4_pre[] = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
        zc_asm_bytes(&a, m4_pre, sizeof(m4_pre));
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_destr); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, 0x60); zc_asm_u8(&a, 0x51);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_destr);
        zc_asm_u8(&a, 0x61);
        zc_asm_patch_j8(&a, jz_skip);
        zc_asm_jmp(&a, s->va + 5u);
    }

    /* Cave F: DrawNode hook */
    {
        const zc_pl_site_t *s = &sites->pl_sites[ZC_PL_SITE_F];
        cave_va[ZC_PL_SITE_F] = zc_asm_va(&a);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_dnode); zc_asm_u8(&a, 0x00);
        size_t jz_orig = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t f_pre[] = { 0x58, 0x5A, 0x52, 0x50, 0x51, 0x56 };
        zc_asm_bytes(&a, f_pre, sizeof(f_pre));
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_dnode);
        zc_asm_jmp(&a, s->va + 5u);
        zc_asm_patch_j8(&a, jz_orig);
        zc_asm_call(&a, s->orig_call);
        zc_asm_jmp(&a, s->va + 5u);
    }

    /* Cave S1: State 1 Intro */
    {
        static const uint8_t pre[] = { 0x53, 0xFF, 0x77, 0x04 };
        static const uint8_t post[] = { 0x8B, 0xCF };
        cave_va[ZC_PL_SITE_S1] = emit_pl_drawhigh_hook(&a, iat_dh, &sites->pl_sites[ZC_PL_SITE_S1], pre, sizeof(pre), post, sizeof(post), true);
    }

    /* Cave S3: State 3 Stage Complete */
    {
        const zc_pl_site_t *s = &sites->pl_sites[ZC_PL_SITE_S3];
        cave_va[ZC_PL_SITE_S3] = zc_asm_va(&a);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_dh); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t s3_pre[] = { 0x57, 0xFF, 0x76, 0x04 };
        zc_asm_bytes(&a, s3_pre, sizeof(s3_pre));
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_dh);
        zc_asm_patch_j8(&a, jz_skip);
        zc_asm_u16(&a, 0xCE8B);
        zc_asm_call(&a, s->orig_call);
        zc_asm_jmp(&a, s->va + 5u);
    }

    /* Cave S4: State 4 Color ctor passthrough */
    {
        const zc_pl_site_t *s = &sites->pl_sites[ZC_PL_SITE_S4];
        cave_va[ZC_PL_SITE_S4] = zc_asm_va(&a);
        zc_asm_call(&a, s->orig_call);
        zc_asm_jmp(&a, s->va + 5u);
    }

    /* Cave G: Hardware Blend hook */
    {
        const zc_pl_site_t *s = &sites->pl_sites[ZC_PL_SITE_G];
        cave_va[ZC_PL_SITE_G] = zc_asm_va(&a);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_hw); zc_asm_u8(&a, 0x00);
        size_t jz1 = zc_asm_j8_ph(&a, 0x74);
        if (!sites->is_vc80) {
            static const uint8_t g_pre[] = { 0x51, 0xFF, 0x71, 0x1C, 0xFF, 0x15 };
            zc_asm_bytes(&a, g_pre, sizeof(g_pre));
            zc_asm_u32(&a, iat_hw);
            static const uint8_t g_tst[] = { 0x59, 0x85, 0xC0 };
            zc_asm_bytes(&a, g_tst, sizeof(g_tst));
            size_t jz2 = zc_asm_j8_ph(&a, 0x74);
            static const uint8_t g_ret[] = { 0xC2, 0x08, 0x00 };
            zc_asm_bytes(&a, g_ret, sizeof(g_ret));
            zc_asm_patch_j8(&a, jz1);
            zc_asm_patch_j8(&a, jz2);
            static const uint8_t g_orig[] = {
                0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x56, 0x8B, 0xF1, 0x6A, 0x05, 0x85, 0xC0
            };
            zc_asm_bytes(&a, g_orig, sizeof(g_orig));
            zc_asm_jmp(&a, s->va + 13u);
        } else if (sites->edition == ZC_EDITION_VC80_STEAM) {
            /* Steam LTCG SetDrawMode: this=eax, dev=[eax+0x20], ret 4 */
            static const uint8_t g_pre[] = { 0x50, 0x51, 0x52, 0xFF, 0x70, 0x20, 0xFF, 0x15 };
            zc_asm_bytes(&a, g_pre, sizeof(g_pre));
            zc_asm_u32(&a, iat_hw);
            static const uint8_t g_tst[] = { 0x85, 0xC0, 0x5A, 0x59, 0x58 };
            zc_asm_bytes(&a, g_tst, sizeof(g_tst));
            size_t jz2 = zc_asm_j8_ph(&a, 0x74);
            static const uint8_t g_ret[] = { 0xC2, 0x04, 0x00 };
            zc_asm_bytes(&a, g_ret, sizeof(g_ret));
            zc_asm_patch_j8(&a, jz1);
            zc_asm_patch_j8(&a, jz2);
            static const uint8_t g_orig[] = { 0x83, 0x7C, 0x24, 0x04, 0x00 };
            zc_asm_bytes(&a, g_orig, sizeof(g_orig));
            zc_asm_jmp(&a, s->va + 5u);
        } else {
            /* PopCap 1.1.0.0 SetDrawMode: this=ecx, dev=[ecx+0x20], ret 0xC */
            static const uint8_t g_pre[] = { 0x51, 0x52, 0xFF, 0x71, 0x20, 0xFF, 0x15 };
            zc_asm_bytes(&a, g_pre, sizeof(g_pre));
            zc_asm_u32(&a, iat_hw);
            static const uint8_t g_tst[] = { 0x85, 0xC0, 0x5A, 0x59 };
            zc_asm_bytes(&a, g_tst, sizeof(g_tst));
            size_t jz2 = zc_asm_j8_ph(&a, 0x74);
            static const uint8_t g_ret[] = { 0xC2, 0x0C, 0x00 };
            zc_asm_bytes(&a, g_ret, sizeof(g_ret));
            zc_asm_patch_j8(&a, jz1);
            zc_asm_patch_j8(&a, jz2);
            static const uint8_t g_orig[] = { 0x83, 0x7C, 0x24, 0x04, 0x00 };
            zc_asm_bytes(&a, g_orig, sizeof(g_orig));
            zc_asm_jmp(&a, s->va + 5u);
        }
    }

    /* Cave NB: Node Blend Tag magic */
    {
        const zc_pl_site_t *s = &sites->pl_sites[ZC_PL_SITE_NB];
        cave_va[ZC_PL_SITE_NB] = zc_asm_va(&a);
        if (!sites->is_vc80) {
            static const uint8_t nb[] = {
                0x8B, 0x57, 0x24, 0x89, 0x50, 0x10, 0x51, 0x8B, 0x4F, 0x1C,
                0x81, 0xE1, 0xFF, 0xFF, 0x00, 0x00,
                0x81, 0xC9, 0x00, 0x00, 0x00, 0x5A,
                0x89, 0x48, 0x14, 0x59
            };
            zc_asm_bytes(&a, nb, sizeof(nb));
        } else {
            static const uint8_t nb[] = {
                0x8B, 0x50, 0x24, 0x89, 0x53, 0x10, 0x51, 0x8B, 0x48, 0x1C,
                0x81, 0xE1, 0xFF, 0xFF, 0x00, 0x00,
                0x81, 0xC9, 0x00, 0x00, 0x00, 0x5A,
                0x89, 0x4B, 0x14, 0x59
            };
            zc_asm_bytes(&a, nb, sizeof(nb));
        }
        zc_asm_jmp(&a, s->va + 6u);
    }

    /* Cave DL: Draw dispatcher state logger */
    {
        const zc_pl_site_t *s = &sites->pl_sites[ZC_PL_SITE_DL];
        cave_va[ZC_PL_SITE_DL] = zc_asm_va(&a);
        static const uint8_t dl_pre[] = { 0x8B, 0x41, 0x60, 0x51, 0x52, 0x50 };
        zc_asm_bytes(&a, dl_pre, sizeof(dl_pre));
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_sdraw); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_sdraw);
        size_t jmp_done = zc_asm_j8_ph(&a, 0xEB);
        zc_asm_patch_j8(&a, jz_skip);
        zc_asm_u8(&a, 0x58);
        zc_asm_patch_j8(&a, jmp_done);
        if (!sites->is_vc80) {
            static const uint8_t dl_tail[] = {
                0x5A, 0x59, 0x8B, 0x41, 0x60, 0x48, 0x83, 0xF8, 0x05
            };
            zc_asm_bytes(&a, dl_tail, sizeof(dl_tail));
            zc_asm_jmp(&a, s->va + 7u);
        } else {
            static const uint8_t dl_tail[] = {
                0x5A, 0x59, 0x8B, 0x41, 0x60, 0x83, 0xC0, 0xFF, 0x83, 0xF8, 0x05
            };
            zc_asm_bytes(&a, dl_tail, sizeof(dl_tail));
            zc_asm_jmp(&a, s->va + 9u);
        }
    }

    /* Cave XD: XML Draw cutout routing (pri 0..20) */
    {
        const zc_pl_site_t *s = &sites->pl_sites[ZC_PL_SITE_XD];
        cave_va[ZC_PL_SITE_XD] = zc_asm_va(&a);
        static const uint8_t xd_cmp[] = { 0x83, 0xF8, 0x05 };
        zc_asm_bytes(&a, xd_cmp, sizeof(xd_cmp));
        size_t jge_cust = zc_asm_j8_ph(&a, 0x7D);
        static const uint8_t xd_lo[] = { 0x8D, 0x04, 0x40, 0x8D, 0x54, 0x81, 0x04 };
        zc_asm_bytes(&a, xd_lo, sizeof(xd_lo));
        zc_asm_jmp(&a, s->va + 7u);

        zc_asm_patch_j8(&a, jge_cust);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat_glb); zc_asm_u8(&a, 0x00);
        size_t jz1 = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, 0x50); zc_asm_u8(&a, 0x51);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat_glb);
        zc_asm_u16(&a, 0xC085);
        size_t jz2 = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t xd_hi[] = { 0x8D, 0x50, 0x04 };
        zc_asm_bytes(&a, xd_hi, sizeof(xd_hi));
        zc_asm_jmp(&a, s->va + 7u);

        zc_asm_patch_j8(&a, jz1);
        zc_asm_patch_j8(&a, jz2);
        static const uint8_t xd_ret[] = { 0x5D, 0xC2, 0x08, 0x00 };
        zc_asm_bytes(&a, xd_ret, sizeof(xd_ret));
    }

    while (a.len < 2048) zc_asm_u8(&a, 0xCC);

    if (a.oom || a.overflow || !zc_pe_add_section(pe, ".zprio", a.buf, a.len, 0x60000020, 0)) {
        zc_asm_free(&a);
        zc_st_err(err, err_sz, "Failed to add .zprio section");
        return false;
    }
    zc_asm_free(&a);

    for (size_t i = 0; i < ZC_PRIO_SITE_COUNT; ++i) {
        zc_stage_patch_jmp(pe, sites->pl_sites[i].va, cave_va[i], sites->pl_sites[i].patch_len);
    }

    if (logger) logger("  [OK] .zprio Priority Layer stage applied (14 sites)");
    return true;
}

/* ---- Stage 9: Developer Testing Kit (.ztk) ---- */

bool zc_stage_testingkit(
    zc_pe_t *pe, const zc_resolved_sites_t *sites,
    zc_upx_log_fn logger, char *err, size_t err_sz
) {
    if (zc_pe_find_section(pe, ".ztk")) {
        if (logger) logger("  [INFO] .ztk section already present");
        return true;
    }

    if (!sites->tk_site_a2 || !sites->tk_skip_target_a2 || !sites->tk_site_b ||
        !sites->tk_site_c || !sites->tk_set_color_va || !sites->tk_site_d ||
        !sites->tk_orig_get_profile || !sites->tk_site_e || !sites->tk_site_f ||
        !sites->tk_lock_target_f || !sites->tk_unlock_target_f || !sites->tk_site_g ||
        !sites->tk_site_h || !sites->tk_continue_target_h || !sites->tk_site_i ||
        !sites->tk_orig_btn_draw || !sites->tk_site_j || !sites->tk_cleanup_target_j ||
        !sites->tk_continue_target_j || !sites->tk_site_k || !sites->tk_continue_target_k ||
        !sites->tk_site_l || !sites->tk_continue_target_l || !sites->tk_site_m ||
        !sites->tk_continue_target_m || !sites->tk_site_n || !sites->tk_skip_target_n ||
        !sites->tk_continue_target_n || !sites->tk_site_o ||
        !sites->tk_continue_target_skip_o || !sites->tk_continue_target_vanilla_o ||
        !sites->tk_site_p || !sites->tk_continue_target_p || !sites->tk_skip_target_p ||
        !sites->tk_site_q || !sites->tk_continue_target_q || !sites->tk_site_r ||
        !sites->tk_ptr_help_front_r || !sites->tk_fn_draw_image_r ||
        !sites->tk_continue_target_r || !sites->tk_upd_va || !sites->zuma_app_ptr) {
        zc_st_err(err, err_sz, "Missing resolved sites for .ztk stage");
        return false;
    }

    static const char *const k_ztk_funcs[19] = {
        "ZTK_IsActive",
        "ZTK_OnUserDialogInit",
        "ZTK_CheckCurUserSkip",
        "ZTK_GetItemColor",
        "ZTK_GetWelcomeColor",
        "ZTK_GetProfile",
        "ZTK_SyncPractice",
        "ZTK_CheckStageUnlock",
        "ZTK_SaveDetails",
        "ZTK_PreButtonDraw",
        "ZTK_CheckUserDialogAction",
        "ZTK_OnRegisterResources",
        "ZTK_DrawTemple5",
        "ZTK_CheckDoor5Hit",
        "ZTK_CheckDoor5Click",
        "ZTK_DrawStage13Banner",
        "ZTK_GetSelectedStage",
        "ZTK_UpdateDevCheat",
        "ZTK_DrawHelpScreen"
    };
    uint32_t iat[19];
    for (size_t i = 0; i < 19; ++i) {
        iat[i] = zc_stage_find_iat(pe, "zumatestingkit.dll", k_ztk_funcs[i]);
        if (!iat[i]) {
            snprintf(err, err_sz, "Missing IAT import for zumatestingkit.dll!%s", k_ztk_funcs[i]);
            return false;
        }
    }

    zc_asm_t a;
    zc_asm_init(&a, zc_st_next_sec_va(pe));

    /* Cave A2 */
    uint32_t va_a2 = zc_asm_va(&a);
    if (sites->is_vc80) {
        static const uint8_t h[] = { 0x3B, 0xC3, 0x89, 0x4D, 0xF0, 0x89, 0x45, 0xE4 };
        zc_asm_bytes(&a, h, sizeof(h));
        zc_asm_jcc32(&a, ZC_CC_E, sites->tk_skip_target_a2);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[1]); zc_asm_u8(&a, 0x00);
        zc_asm_jcc32(&a, ZC_CC_E, sites->tk_site_a2 + 10u);
        static const uint8_t b1[] = { 0x50, 0x56, 0xFF, 0xB6, 0x58, 0x01, 0x00, 0x00, 0xFF, 0x15 };
        zc_asm_bytes(&a, b1, sizeof(b1));
        zc_asm_u32(&a, iat[1]);
        static const uint8_t b2[] = { 0x83, 0xC4, 0x08, 0x58, 0x50, 0xFF, 0x15 };
        zc_asm_bytes(&a, b2, sizeof(b2));
        zc_asm_u32(&a, iat[2]);
        static const uint8_t b3[] = { 0x83, 0xC4, 0x04, 0x85, 0xC0 };
        zc_asm_bytes(&a, b3, sizeof(b3));
        /* MOV does not alter ZF from `test eax, eax`; restore EAX (curUser) and ECX (gSexyAppBase)
         * before jumping to tk_skip_target_a2 (`mov eax, [ecx+0x760]`) as well as fall-through. */
        static const uint8_t tail[] = { 0x8B, 0x45, 0xE4, 0x8B, 0x4D, 0xF0 };
        zc_asm_bytes(&a, tail, sizeof(tail));
        zc_asm_jcc32(&a, ZC_CC_NE, sites->tk_skip_target_a2);
        zc_asm_jmp(&a, sites->tk_site_a2 + 10u);
        zc_asm_pad16(&a, 0xCC);
    } else {
        static const uint8_t h[] = { 0x89, 0x45, 0xF0, 0x3B, 0xFB };
        zc_asm_bytes(&a, h, sizeof(h));
        zc_asm_jcc32(&a, ZC_CC_E, sites->tk_skip_target_a2);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[1]); zc_asm_u8(&a, 0x00);
        zc_asm_jcc32(&a, ZC_CC_E, sites->tk_site_a2 + 7u);
        static const uint8_t b1[] = { 0x51, 0x52, 0x56, 0xFF, 0xB6, 0x18, 0x01, 0x00, 0x00, 0xFF, 0x15 };
        zc_asm_bytes(&a, b1, sizeof(b1));
        zc_asm_u32(&a, iat[1]);
        static const uint8_t b2[] = { 0x83, 0xC4, 0x08, 0x5A, 0x59, 0x57, 0xFF, 0x15 };
        zc_asm_bytes(&a, b2, sizeof(b2));
        zc_asm_u32(&a, iat[2]);
        static const uint8_t b3[] = { 0x83, 0xC4, 0x04, 0x85, 0xC0 };
        zc_asm_bytes(&a, b3, sizeof(b3));
        size_t jnz_skip = zc_asm_j8_ph(&a, 0x75);
        zc_asm_jmp(&a, sites->tk_site_a2 + 7u);
        zc_asm_patch_j8(&a, jnz_skip);
        static const uint8_t tail[] = { 0x8B, 0x45, 0xF0 };
        zc_asm_bytes(&a, tail, sizeof(tail));
        zc_asm_jmp(&a, sites->tk_skip_target_a2);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave B */
    uint32_t va_b = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[4]); zc_asm_u8(&a, 0x00);
        size_t jz_van = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat[4]);
        zc_asm_u8(&a, 0x50);
        zc_asm_jmp(&a, sites->tk_site_b + 5u);
        zc_asm_patch_j8(&a, jz_van);
        static const uint8_t van[] = { 0x68, 0xFF, 0xFF, 0xFF, 0x00 };
        zc_asm_bytes(&a, van, sizeof(van));
        zc_asm_jmp(&a, sites->tk_site_b + 5u);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave C */
    uint32_t va_c = zc_asm_va(&a);
    if (sites->is_vc80) {
        DWORD c_off = zc_pe_va_to_offset(pe, sites->tk_site_c);
        uint8_t idx_push = (c_off != (DWORD)-1 && c_off >= 20u &&
            pe->data[c_off - 20u] == 0x3Bu && pe->data[c_off - 19u] == 0xF8u) ? 0x57u : 0x53u;
        uint8_t g_off = (c_off != (DWORD)-1 && (size_t)c_off + 4u <= pe->size) ? pe->data[c_off + 3u] : 0x38u;
        zc_asm_u8(&a, 0x58u); /* pop eax (Color* pushed by branch/normal path before mva+11) */
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[3]); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, idx_push);
        static const uint8_t pre[] = { 0x56, 0x50, 0xFF, 0x15 };
        zc_asm_bytes(&a, pre, sizeof(pre));
        zc_asm_u32(&a, iat[3]);
        static const uint8_t post[] = { 0x83, 0xC4, 0x0C };
        zc_asm_bytes(&a, post, sizeof(post));
        zc_asm_patch_j8(&a, jz_skip);
        uint8_t tail[] = { 0x50, 0x8D, 0x4C, 0x24, g_off };
        zc_asm_bytes(&a, tail, sizeof(tail));
        zc_asm_call(&a, sites->tk_set_color_va);
        zc_asm_jmp(&a, sites->tk_site_c + 9u);
        zc_asm_pad16(&a, 0xCC);
    } else {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[3]); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t pre[] = { 0x57, 0x56, 0x50, 0xFF, 0x15 };
        zc_asm_bytes(&a, pre, sizeof(pre));
        zc_asm_u32(&a, iat[3]);
        static const uint8_t post[] = { 0x83, 0xC4, 0x0C };
        zc_asm_bytes(&a, post, sizeof(post));
        zc_asm_patch_j8(&a, jz_skip);
        static const uint8_t tail[] = { 0x8D, 0x8D, 0x5C, 0xFF, 0xFF, 0xFF, 0x50 };
        zc_asm_bytes(&a, tail, sizeof(tail));
        zc_asm_call(&a, sites->tk_set_color_va);
        zc_asm_jmp(&a, sites->tk_site_c + 12u);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave D */
    uint32_t va_d = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[5]); zc_asm_u8(&a, 0x00);
        zc_asm_jcc32(&a, ZC_CC_E, sites->tk_orig_get_profile);
        zc_asm_u8(&a, 0x68); zc_asm_u32(&a, sites->tk_orig_get_profile);
        static const uint8_t d1[] = { 0xFF, 0x74, 0x24, 0x08, 0x51, 0xFF, 0x15 };
        zc_asm_bytes(&a, d1, sizeof(d1));
        zc_asm_u32(&a, iat[5]);
        static const uint8_t d2[] = { 0x83, 0xC4, 0x0C, 0xC2, 0x04, 0x00 };
        zc_asm_bytes(&a, d2, sizeof(d2));
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave E */
    uint32_t va_e = zc_asm_va(&a);
    if (sites->is_vc80) {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[6]); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t e1[] = { 0x8D, 0x85, 0xC8, 0xFD, 0xFF, 0xFF, 0x50, 0x56, 0xFF, 0x15 };
        zc_asm_bytes(&a, e1, sizeof(e1));
        zc_asm_u32(&a, iat[6]);
        static const uint8_t e2[] = { 0x83, 0xC4, 0x08 };
        zc_asm_bytes(&a, e2, sizeof(e2));
        zc_asm_patch_j8(&a, jz_skip);
        static const uint8_t tail[] = { 0x8B, 0x8E, 0x94, 0x00, 0x00, 0x00 };
        zc_asm_bytes(&a, tail, sizeof(tail));
        zc_asm_jmp(&a, sites->tk_site_e + 6u);
        zc_asm_pad16(&a, 0xCC);
    } else {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[6]); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t e1[] = { 0x8D, 0x45, 0xF0, 0x50, 0x56, 0xFF, 0x15 };
        zc_asm_bytes(&a, e1, sizeof(e1));
        zc_asm_u32(&a, iat[6]);
        static const uint8_t e2[] = { 0x83, 0xC4, 0x08 };
        zc_asm_bytes(&a, e2, sizeof(e2));
        zc_asm_patch_j8(&a, jz_skip);
        static const uint8_t tail[] = { 0x8B, 0x4E, 0x64, 0x8B, 0x45, 0xF0 };
        zc_asm_bytes(&a, tail, sizeof(tail));
        zc_asm_jmp(&a, sites->tk_site_e + 6u);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave F */
    uint32_t va_f = zc_asm_va(&a);
    if (sites->is_vc80) {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[7]); zc_asm_u8(&a, 0x00);
        size_t jnz_side = zc_asm_j8_ph(&a, 0x75);
        static const uint8_t cmp21[] = { 0x83, 0x7F, 0x28, 0x15 };
        zc_asm_bytes(&a, cmp21, sizeof(cmp21));
        zc_asm_jcc32(&a, ZC_CC_L, sites->tk_lock_target_f);
        zc_asm_jmp(&a, sites->tk_unlock_target_f);
        zc_asm_patch_j8(&a, jnz_side);
        zc_asm_u8(&a, 0x57);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat[7]);
        static const uint8_t ftst[] = { 0x83, 0xC4, 0x04, 0x85, 0xC0 };
        zc_asm_bytes(&a, ftst, sizeof(ftst));
        zc_asm_jcc32(&a, ZC_CC_E, sites->tk_lock_target_f);
        zc_asm_jmp(&a, sites->tk_unlock_target_f);
        zc_asm_pad16(&a, 0xCC);
    } else {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[7]); zc_asm_u8(&a, 0x00);
        size_t jnz_side = zc_asm_j8_ph(&a, 0x75);
        static const uint8_t cmp21[] = { 0x83, 0x78, 0x28, 0x15 };
        zc_asm_bytes(&a, cmp21, sizeof(cmp21));
        zc_asm_jcc32(&a, ZC_CC_L, sites->tk_lock_target_f);
        zc_asm_jmp(&a, sites->tk_unlock_target_f);
        zc_asm_patch_j8(&a, jnz_side);
        zc_asm_u8(&a, 0x50);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat[7]);
        static const uint8_t ftst[] = { 0x83, 0xC4, 0x04, 0x85, 0xC0 };
        zc_asm_bytes(&a, ftst, sizeof(ftst));
        zc_asm_jcc32(&a, ZC_CC_E, sites->tk_lock_target_f);
        zc_asm_jmp(&a, sites->tk_unlock_target_f);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave G */
    uint32_t va_g = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[8]); zc_asm_u8(&a, 0x00);
        size_t jz_dir = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t g1[] = { 0x51, 0x51, 0xFF, 0x15 };
        zc_asm_bytes(&a, g1, sizeof(g1));
        zc_asm_u32(&a, iat[8]);
        static const uint8_t g2[] = { 0x83, 0xC4, 0x04, 0x85, 0xC0, 0x74, 0x02, 0x59, 0xC3, 0x59 };
        zc_asm_bytes(&a, g2, sizeof(g2));
        zc_asm_patch_j8(&a, jz_dir);
        static const uint8_t prol[] = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
        zc_asm_bytes(&a, prol, sizeof(prol));
        zc_asm_jmp(&a, sites->tk_site_g + 5u);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave H */
    uint32_t va_h = zc_asm_va(&a);
    {
        static const uint8_t h_body_van[] = {
            0x8B, 0x47, 0x04, 0x3D, 0xE0, 0x01, 0x00, 0x00,
            0x75, 0x05, 0xB9, 0x04, 0x00, 0x00, 0x00,
            0x99, 0xF7, 0xF9, 0x89, 0x46, 0x10
        };
        static const uint8_t h_body_vc80[] = {
            0x8B, 0x43, 0x24, 0x3D, 0xE0, 0x01, 0x00, 0x00,
            0x75, 0x05, 0xB9, 0x04, 0x00, 0x00, 0x00,
            0x99, 0xF7, 0xF9, 0x89, 0x46, 0x38
        };
        zc_asm_bytes(&a, sites->is_vc80 ? h_body_vc80 : h_body_van, sizeof(h_body_van));
        zc_asm_jmp(&a, sites->tk_continue_target_h);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave I */
    uint32_t va_i = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[9]); zc_asm_u8(&a, 0x00);
        size_t jz_fb = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, 0x68); zc_asm_u32(&a, sites->tk_orig_btn_draw);
        static const uint8_t i1[] = { 0xFF, 0x74, 0x24, 0x08, 0x56, 0xFF, 0x15 };
        zc_asm_bytes(&a, i1, sizeof(i1));
        zc_asm_u32(&a, iat[9]);
        static const uint8_t i2[] = { 0x83, 0xC4, 0x0C, 0xC2, 0x04, 0x00 };
        zc_asm_bytes(&a, i2, sizeof(i2));
        zc_asm_patch_j8(&a, jz_fb);
        zc_asm_u16(&a, 0xCE8B);
        zc_asm_jmp(&a, sites->tk_orig_btn_draw);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave J */
    uint32_t va_j = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[10]); zc_asm_u8(&a, 0x00);
        size_t jz_allow = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t j1[] = { 0x57, 0x8D, 0x45, 0xD4, 0x50, 0xFF, 0x15 };
        zc_asm_bytes(&a, j1, sizeof(j1));
        zc_asm_u32(&a, iat[10]);
        static const uint8_t j2[] = { 0x83, 0xC4, 0x08, 0x85, 0xC0 };
        zc_asm_bytes(&a, j2, sizeof(j2));
        size_t jz_blk1 = zc_asm_j8_ph(&a, 0x74);

        zc_asm_patch_j8(&a, jz_allow);
        static const uint8_t j3_van[]  = { 0x8B, 0x45, 0xE8, 0x85, 0xC0, 0xC7, 0x45, 0xFC, 0x00, 0x00, 0x00, 0x00 };
        static const uint8_t j3_vc80[] = { 0x83, 0x7D, 0xE8, 0x00, 0xC7, 0x45, 0xFC, 0x00, 0x00, 0x00, 0x00 };
        if (sites->is_vc80) zc_asm_bytes(&a, j3_vc80, sizeof(j3_vc80));
        else                zc_asm_bytes(&a, j3_van, sizeof(j3_van));
        size_t jz_blk2 = zc_asm_j8_ph(&a, 0x74);
        zc_asm_jmp(&a, sites->tk_continue_target_j);

        zc_asm_patch_j8(&a, jz_blk1);
        zc_asm_patch_j8(&a, jz_blk2);
        static const uint8_t j4[] = { 0xC7, 0x45, 0xFC, 0x00, 0x00, 0x00, 0x00 };
        zc_asm_bytes(&a, j4, sizeof(j4));
        zc_asm_jmp(&a, sites->tk_cleanup_target_j);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave K */
    uint32_t va_k = zc_asm_va(&a);
    {
        zc_asm_bytes(&a, sites->tk_disp_k, 5);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[11]); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t k1_van[]  = { 0x50, 0x51, 0x52, 0x50, 0x57, 0xFF, 0x15 };
        static const uint8_t k1_vc80[] = { 0x50, 0x51, 0x52, 0x50, 0x56, 0xFF, 0x15 };
        zc_asm_bytes(&a, sites->is_vc80 ? k1_vc80 : k1_van, sizeof(k1_van));
        zc_asm_u32(&a, iat[11]);
        static const uint8_t k2[] = { 0x83, 0xC4, 0x08, 0x5A, 0x59, 0x58 };
        zc_asm_bytes(&a, k2, sizeof(k2));
        zc_asm_patch_j8(&a, jz_skip);
        zc_asm_jmp(&a, sites->tk_continue_target_k);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave L */
    uint32_t va_l = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[12]); zc_asm_u8(&a, 0x00);
        size_t jz_fb = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t l1[] = { 0x51, 0x52, 0x56, 0x57, 0xFF, 0x15 };
        zc_asm_bytes(&a, l1, sizeof(l1));
        zc_asm_u32(&a, iat[12]);
        static const uint8_t l2[] = { 0x83, 0xC4, 0x08, 0x5A, 0x59 };
        zc_asm_bytes(&a, l2, sizeof(l2));
        zc_asm_patch_j8(&a, jz_fb);
        static const uint8_t l_tail_van[]  = { 0x8B, 0x87, 0xCC, 0x01, 0x00, 0x00 };
        static const uint8_t l_tail_vc80[] = { 0x8B, 0x87, 0x00, 0x02, 0x00, 0x00 };
        zc_asm_bytes(&a, sites->is_vc80 ? l_tail_vc80 : l_tail_van, sizeof(l_tail_van));
        zc_asm_jmp(&a, sites->tk_continue_target_l);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave M */
    uint32_t va_m = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[13]); zc_asm_u8(&a, 0x00);
        size_t jz_van = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t m1[] = { 0x51, 0x52, 0x50, 0xFF, 0x75, 0x0C, 0x53, 0x56, 0xFF, 0x15 };
        zc_asm_bytes(&a, m1, sizeof(m1));
        zc_asm_u32(&a, iat[13]);
        static const uint8_t m2[] = { 0x83, 0xC4, 0x10, 0x5A, 0x59 };
        zc_asm_bytes(&a, m2, sizeof(m2));
        zc_asm_patch_j8(&a, jz_van);
        static const uint8_t m_tail_van[]  = { 0x8B, 0xF8, 0x3B, 0xBE, 0xBC, 0x01, 0x00, 0x00 };
        static const uint8_t m_tail_vc80[] = { 0x8B, 0xF8, 0x3B, 0xBE, 0xEC, 0x01, 0x00, 0x00 };
        zc_asm_bytes(&a, sites->is_vc80 ? m_tail_vc80 : m_tail_van, sizeof(m_tail_van));
        zc_asm_jmp(&a, sites->tk_continue_target_m);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave N */
    uint32_t va_n = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0xC085); /* test eax, eax */
        size_t jns_van = zc_asm_jcc32_ph(&a, 0x09); /* JNS = 0F 89 */
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[14]); zc_asm_u8(&a, 0x00);
        size_t jz_noc = zc_asm_jcc32_ph(&a, ZC_CC_E);
        static const uint8_t n1[] = { 0x51, 0x52, 0x57, 0x53, 0x56, 0xFF, 0x15 };
        zc_asm_bytes(&a, n1, sizeof(n1));
        zc_asm_u32(&a, iat[14]);
        static const uint8_t n2[] = { 0x83, 0xC4, 0x0C, 0x5A, 0x59, 0x85, 0xC0 };
        zc_asm_bytes(&a, n2, sizeof(n2));
        zc_asm_jcc32(&a, ZC_CC_NE, sites->tk_skip_target_n);

        zc_asm_patch_jcc32(&a, jz_noc);
        zc_asm_jmp(&a, sites->tk_skip_target_n);

        zc_asm_patch_jcc32(&a, jns_van);
        static const uint8_t n_van_70[] = { 0x3B, 0x86, 0xB8, 0x01, 0x00, 0x00 };
        static const uint8_t n_van_80[] = { 0x3B, 0x86, 0xE8, 0x01, 0x00, 0x00 };
        zc_asm_bytes(&a, sites->is_vc80 ? n_van_80 : n_van_70, sizeof(n_van_70));
        zc_asm_jmp(&a, sites->tk_continue_target_n);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave O */
    uint32_t va_o = zc_asm_va(&a);
    {
        size_t jns_van;
        if (sites->is_vc80) {
            /* VC80 MapScreen::Draw does `cmp dword ptr [edi+0x1e8], 0` before `jl`
             * (it does NOT load mCurSelection into EAX). Re-test [edi+0x1e8] directly. */
            static const uint8_t o_cmp80[] = { 0x83, 0xBF, 0xE8, 0x01, 0x00, 0x00, 0x00 };
            zc_asm_bytes(&a, o_cmp80, sizeof(o_cmp80));
            jns_van = zc_asm_jcc32_ph(&a, 0x0D); /* JGE (0F 8D) */
        } else {
            zc_asm_u16(&a, 0xC085);
            jns_van = zc_asm_jcc32_ph(&a, 0x09); /* JNS (0F 89) */
        }
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[15]); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_jcc32_ph(&a, ZC_CC_E);
        static const uint8_t o1[] = { 0x51, 0x52, 0x56, 0x57, 0xFF, 0x15 };
        zc_asm_bytes(&a, o1, sizeof(o1));
        zc_asm_u32(&a, iat[15]);
        static const uint8_t o2[] = { 0x83, 0xC4, 0x08, 0x5A, 0x59 };
        zc_asm_bytes(&a, o2, sizeof(o2));
        zc_asm_patch_jcc32(&a, jz_skip);
        zc_asm_jmp(&a, sites->tk_continue_target_skip_o);
        zc_asm_patch_jcc32(&a, jns_van);
        zc_asm_jmp(&a, sites->tk_continue_target_vanilla_o);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave P */
    uint32_t va_p = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[16]); zc_asm_u8(&a, 0x00);
        size_t jz_fb = zc_asm_jcc32_ph(&a, ZC_CC_E);
        static const uint8_t p1_van[]  = { 0x8D, 0x42, 0xA8, 0x50, 0xFF, 0x15 };
        static const uint8_t p1_vc80[] = { 0x8D, 0x86, 0x78, 0xFF, 0xFF, 0xFF, 0x50, 0xFF, 0x15 };
        if (sites->is_vc80) zc_asm_bytes(&a, p1_vc80, sizeof(p1_vc80));
        else                zc_asm_bytes(&a, p1_van, sizeof(p1_van));
        zc_asm_u32(&a, iat[16]);
        static const uint8_t p2[] = { 0x83, 0xC4, 0x04, 0x85, 0xC0 };
        zc_asm_bytes(&a, p2, sizeof(p2));
        zc_asm_jcc32(&a, ZC_CC_L, sites->tk_skip_target_p);
        zc_asm_u16(&a, 0x0D8B); zc_asm_u32(&a, sites->zuma_app_ptr);
        zc_asm_jmp(&a, sites->tk_continue_target_p);

        zc_asm_patch_jcc32(&a, jz_fb);
        static const uint8_t p3_van[]  = { 0x8B, 0x82, 0x60, 0x01, 0x00, 0x00, 0x85, 0xC0 };
        static const uint8_t p3_vc80[] = { 0x8B, 0x86, 0x60, 0x01, 0x00, 0x00, 0x85, 0xC0 };
        zc_asm_bytes(&a, sites->is_vc80 ? p3_vc80 : p3_van, sizeof(p3_van));
        zc_asm_jcc32(&a, ZC_CC_L, sites->tk_skip_target_p);
        zc_asm_u16(&a, 0x0D8B); zc_asm_u32(&a, sites->zuma_app_ptr);
        zc_asm_jmp(&a, sites->tk_continue_target_p);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave Q */
    uint32_t va_q = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[17]); zc_asm_u8(&a, 0x00);
        size_t jz_skip = zc_asm_jcc32_ph(&a, ZC_CC_E);
        static const uint8_t q1[] = { 0x50, 0x51, 0x52, 0x51, 0xFF, 0x15 };
        zc_asm_bytes(&a, q1, sizeof(q1));
        zc_asm_u32(&a, iat[17]);
        static const uint8_t q2[] = { 0x83, 0xC4, 0x04, 0x5A, 0x59, 0x58 };
        zc_asm_bytes(&a, q2, sizeof(q2));
        zc_asm_patch_jcc32(&a, jz_skip);
        static const uint8_t q3[] = { 0x55, 0x8B, 0xEC, 0x56, 0x8B, 0xF1 };
        zc_asm_bytes(&a, q3, sizeof(q3));
        zc_asm_jmp(&a, sites->tk_continue_target_q);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave R */
    uint32_t va_r = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[18]); zc_asm_u8(&a, 0x00);
        size_t jz_fb = zc_asm_jcc32_ph(&a, ZC_CC_E);
        zc_asm_u8(&a, 0x68); zc_asm_u32(&a, sites->tk_fn_draw_image_r);
        static const uint8_t r1[] = { 0x56, 0x57, 0xFF, 0x15 };
        zc_asm_bytes(&a, r1, sizeof(r1));
        zc_asm_u32(&a, iat[18]);
        static const uint8_t r2[] = { 0x83, 0xC4, 0x0C, 0x85, 0xC0 };
        zc_asm_bytes(&a, r2, sizeof(r2));
        zc_asm_jcc32(&a, ZC_CC_NE, sites->tk_continue_target_r);

        zc_asm_patch_jcc32(&a, jz_fb);
        zc_asm_u8(&a, 0xA1); zc_asm_u32(&a, sites->tk_ptr_help_front_r);
        static const uint8_t r3[] = { 0x6A, 0x00, 0x6A, 0x00, 0x50, 0x8B, 0xCE };
        zc_asm_bytes(&a, r3, sizeof(r3));
        zc_asm_call(&a, sites->tk_fn_draw_image_r);
        zc_asm_jmp(&a, sites->tk_continue_target_r);
        zc_asm_pad16(&a, 0xCC);
    }

    if (a.oom || a.overflow || !zc_pe_add_section(pe, ".ztk", a.buf, a.len, 0x60000020, 0)) {
        zc_asm_free(&a);
        zc_st_err(err, err_sz, "Failed to add .ztk section");
        return false;
    }
    zc_asm_free(&a);

    zc_stage_patch_jmp(pe, sites->tk_site_a2, va_a2, sites->is_vc80 ? 10 : 7);
    zc_stage_patch_jmp(pe, sites->tk_site_b, va_b, 5);
    zc_stage_patch_jmp(pe, sites->tk_site_c, va_c, sites->is_vc80 ? 9 : 12);
    zc_stage_patch_call(pe, sites->tk_site_d, va_d, 5);
    zc_stage_patch_jmp(pe, sites->tk_site_e, va_e, 6);
    zc_stage_patch_jmp(pe, sites->tk_site_f, va_f, 6);
    zc_stage_patch_jmp(pe, sites->tk_site_g, va_g, 5);
    zc_stage_patch_jmp(pe, sites->tk_site_h, va_h, 9);
    zc_stage_patch_call(pe, sites->tk_site_i, va_i, 5);
    zc_stage_patch_jmp(pe, sites->tk_site_j, va_j, sites->is_vc80 ? 13 : 14);
    zc_stage_patch_jmp(pe, sites->tk_site_k, va_k, 5);
    zc_stage_patch_jmp(pe, sites->tk_site_l, va_l, 6);
    zc_stage_patch_jmp(pe, sites->tk_site_m, va_m, 8);
    zc_stage_patch_jmp(pe, sites->tk_site_n, va_n, 10);
    zc_stage_patch_jmp(pe, sites->tk_site_o, va_o, 6);
    zc_stage_patch_jmp(pe, sites->tk_site_p, va_p, 10);
    zc_stage_patch_jmp(pe, sites->tk_site_q, va_q, 6);
    zc_stage_patch_jmp(pe, sites->tk_site_r, va_r, 17);

    DWORD upd_off = zc_pe_va_to_offset(pe, sites->tk_upd_va);
    if (upd_off == (DWORD)-1 || (size_t)upd_off + 2 > pe->size) {
        zc_st_err(err, err_sz, "Site DialogButton::Update outside PE bounds");
        return false;
    }
    pe->data[upd_off] = 0x90;
    pe->data[upd_off + 1] = 0x90;

    if (logger) logger("  [OK] .ztk Testing Kit stage applied (18 hooks)");
    return true;
}

/* ---- Stage 10: Custom Resolution (.zres) ---- */

static void emit_cr_thunk(
    zc_asm_t *a, zc_lbl_tbl_t *lbl, uint32_t *out_va,
    const char *go_lbl, const char *orig_lbl,
    uint32_t slot_va, uint32_t tried_va, uint32_t orig_va, uint8_t api_off
) {
    *out_va = zc_asm_va(a);
    zc_asm_u8(a, 0xA1); zc_asm_u32(a, slot_va);
    zc_asm_u16(a, 0xC085);
    zc_lbl_jcc(lbl, a, ZC_CC_NE, go_lbl);
    zc_asm_u16(a, 0x3D80); zc_asm_u32(a, tried_va); zc_asm_u8(a, 0x00);
    zc_lbl_jcc(lbl, a, ZC_CC_NE, orig_lbl);
    zc_lbl_call(lbl, a, "resolve");
    zc_asm_u8(a, 0xA1); zc_asm_u32(a, slot_va);
    zc_asm_u16(a, 0xC085);
    zc_lbl_jcc(lbl, a, ZC_CC_E, orig_lbl);
    zc_lbl_mark(lbl, a, go_lbl);
    zc_asm_u16(a, 0x60FF); zc_asm_u8(a, api_off);
    zc_lbl_mark(lbl, a, orig_lbl);
    zc_asm_jmp(a, orig_va);
}

bool zc_stage_customres(
    zc_pe_t *pe, const zc_resolved_sites_t *sites,
    int target_w, int target_h,
    zc_upx_log_fn logger, char *err, size_t err_sz
) {
    if (zc_pe_find_section(pe, ".zres")) {
        if (logger) logger("  [INFO] .zres section already present");
        return true;
    }

    uint32_t w = (target_w < 480) ? 480u : (uint32_t)target_w;
    uint32_t h = (target_h < 320) ? 320u : (uint32_t)target_h;

    bool mouse_ok = sites->is_vc80
        ? (sites->cr_remap_mouse != 0 && sites->cr_remap_mouse_len != 0)
        : (sites->cr_h6_move != 0 && sites->cr_h6_move_fn != 0 &&
           sites->cr_h6_drag != 0 && sites->cr_h6_drag_fn != 0);
    if (!sites->cr_initdx || !sites->cr_fill || !sites->cr_dd_call_a ||
        !sites->cr_dd_call_b || !sites->cr_dd_call_c || !sites->cr_gfx_call ||
        !sites->cr_ds_call || !sites->cr_ddinit || !sites->cr_gfx || !sites->cr_ds ||
        !sites->cr_h4 || !mouse_ok || !sites->cr_bullet_l ||
        !sites->cr_bullet_t || !sites->cr_bullet_r || !sites->cr_bullet_b ||
        !sites->cr_drag_clamp || !sites->cr_drag_jge || !sites->cr_drag_next ||
        !sites->cr_drag_tail || !sites->cr_board_h || !sites->cr_board_resize ||
        sites->cr_initdx_vtbl_count < 2 ||
        !sites->cr_initdx_vtbl_offs[0] || !sites->cr_initdx_vtbl_offs[1]) {
        zc_st_err(err, err_sz, "Missing resolved sites for .zres stage");
        return false;
    }

    uint32_t loadlib = zc_stage_find_iat(pe, "kernel32.dll", "LoadLibraryA");
    if (!loadlib) {
        zc_st_err(err, err_sz, "Missing IAT kernel32.dll!LoadLibraryA for .zres stage");
        return false;
    }

    IMAGE_SECTION_HEADER *zdata = zc_pe_find_section(pe, ".zdata");
    const uint32_t ZRES_DATA_OFF = 0x1800u;
    if (!zdata || zdata->SizeOfRawData < ZRES_DATA_OFF + 0x50u ||
        (size_t)zdata->PointerToRawData + ZRES_DATA_OFF + 0x50u > pe->size) {
        zc_st_err(err, err_sz, "Invalid or undersized .zdata section for .zres ZTable");
        return false;
    }

    uint32_t base = (uint32_t)pe->image_base;
    uint32_t ztable_va = base + zdata->VirtualAddress + ZRES_DATA_OFF;
    size_t   ztable_foff = (size_t)zdata->PointerToRawData + ZRES_DATA_OFF;

    uint32_t slot_va  = ztable_va + 0x18u;
    uint32_t tried_va = ztable_va + 0x1Cu;
    uint32_t negx_va  = ztable_va + 0x20u;
    uint32_t negy_va  = ztable_va + 0x24u;
    uint32_t rlim_va  = ztable_va + 0x28u;
    uint32_t blim_va  = ztable_va + 0x2Cu;
    uint32_t dminx_va = ztable_va + 0x30u;
    uint32_t dmaxx_va = ztable_va + 0x34u;
    uint32_t dminy_va = ztable_va + 0x38u;
    uint32_t dmaxy_va = ztable_va + 0x3Cu;
    uint32_t bw_va    = ztable_va + 0x40u;
    uint32_t bh_va    = ztable_va + 0x44u;

    uint32_t sec_va = zc_st_next_sec_va(pe);
    static const char k_dll_rel[] = "modules\\zumareshandler.dll";
    const uint32_t off_name = 0x50u;
    uint32_t off_code = zc_st_align(off_name + (uint32_t)sizeof(k_dll_rel), 16u);
    uint32_t name_va = sec_va + off_name;

    zc_asm_t a;
    zc_asm_init(&a, sec_va + off_code);
    zc_lbl_tbl_t lbl;
    zc_lbl_init(&lbl);

    /* resolve stub: keep "modules\\zumareshandler.dll" verbatim at name_va for zumadllchecker.dll
     * neutralization (name_va[0] = '\0'), and pass name_va directly to LoadLibraryA. Because it
     * contains a backslash, Win32 resolves it relative to CWD (<game_dir>, set by .zldr and
     * PopCap's -changedir=), working reliably after .zldr switches SetDllDirectoryA back to
     * <game_dir> so bass.dll resolves under Steam DRMProtectRun2. */
    zc_lbl_mark(&lbl, &a, "resolve");
    zc_asm_u16(&a, 0x609C);
    zc_asm_u16(&a, 0x05C6); zc_asm_u32(&a, tried_va); zc_asm_u8(&a, 0x01);
    { static const uint8_t cmp_z[] = { 0x80, 0x3D }; zc_asm_bytes(&a, cmp_z, sizeof(cmp_z)); }
    zc_asm_u32(&a, name_va);
    zc_asm_u8(&a, 0x00);
    size_t je_skip_zrh = zc_asm_j8_ph(&a, 0x74);
    zc_asm_u8(&a, 0x68); zc_asm_u32(&a, name_va);
    zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, loadlib);
    zc_asm_patch_j8(&a, je_skip_zrh);
    static const uint8_t res_ret[] = { 0x61, 0x9D, 0xC3 };
    zc_asm_bytes(&a, res_ret, sizeof(res_ret));

    uint32_t t_initdx = 0, t_dd = 0, t_gfx = 0, t_ds = 0;
    emit_cr_thunk(&a, &lbl, &t_initdx, "initdx.go", "initdx.orig", slot_va, tried_va, sites->cr_initdx, 0x00);
    emit_cr_thunk(&a, &lbl, &t_dd,     "dd.go",     "dd.orig",     slot_va, tried_va, sites->cr_ddinit, 0x04);
    emit_cr_thunk(&a, &lbl, &t_gfx,    "gfx.go",    "gfx.orig",    slot_va, tried_va, sites->cr_gfx,    0x08);
    emit_cr_thunk(&a, &lbl, &t_ds,     "ds.go",     "ds.orig",     slot_va, tried_va, sites->cr_ds,     0x0C);

    /* h4 */
    uint32_t t_h4 = zc_asm_va(&a);
    if (sites->is_vc80) {
        DWORD h4_off = zc_pe_va_to_offset(pe, sites->cr_h4);
        if (h4_off == (DWORD)-1 || (size_t)h4_off + 12u > pe->size) {
            zc_asm_free(&a);
            zc_st_err(err, err_sz, "Invalid cr_h4 offset for VC80 .zres stage");
            return false;
        }
        bool stm_mode = (pe->data[h4_off + 1u] == 0x96u);
        zc_asm_bytes(&a, pe->data + h4_off, 12u);
        if (stm_mode) {
            zc_asm_u16(&a, 0x0D8Bu); zc_asm_u32(&a, slot_va); /* mov ecx, [slot_va] */
            static const uint8_t h4s[] = { 0x85, 0xC9, 0x74, 0x06, 0x8B, 0x51, 0x10, 0x8B, 0x41, 0x14 };
            zc_asm_bytes(&a, h4s, sizeof(h4s));
        } else {
            zc_asm_u16(&a, 0x158Bu); zc_asm_u32(&a, slot_va); /* mov edx, [slot_va] */
            static const uint8_t h4g[] = { 0x85, 0xD2, 0x74, 0x06, 0x8B, 0x42, 0x10, 0x8B, 0x4A, 0x14 };
            zc_asm_bytes(&a, h4g, sizeof(h4g));
        }
        zc_asm_jmp(&a, sites->cr_h4 + 12u);
    } else {
        static const uint8_t h4a[] = { 0x8B, 0x53, 0x5C, 0x8B, 0x43, 0x60 };
        zc_asm_bytes(&a, h4a, sizeof(h4a));
        zc_asm_u16(&a, 0x0D8B); zc_asm_u32(&a, slot_va);
        static const uint8_t h4b[] = { 0x85, 0xC9, 0x74, 0x06, 0x8B, 0x51, 0x10, 0x8B, 0x41, 0x14 };
        zc_asm_bytes(&a, h4b, sizeof(h4b));
        zc_asm_jmp(&a, sites->cr_h4 + 6u);
    }

    /* mouse offset hooks: RemapMouse (VC80) or h6_move/h6_drag (VC70) */
    uint32_t t_remap_mouse = 0, t_h6_move = 0, t_h6_drag = 0;
    uint32_t t_bullet_l = 0, t_bullet_t = 0;
    if (sites->is_vc80) {
        t_remap_mouse = zc_asm_va(&a);
        static const uint8_t rm_head[] = { 0x03, 0x81, 0xC0, 0x00, 0x00, 0x00, 0x89, 0x06 };
        zc_asm_bytes(&a, rm_head, sizeof(rm_head));
        zc_asm_u8(&a, 0xA1); zc_asm_u32(&a, slot_va);
        zc_asm_u16(&a, 0xC085u);
        size_t jz_rm = zc_asm_j8_ph(&a, 0x74);
        if (sites->cr_remap_mouse_len == 9u) {
            static const uint8_t rm_stm[] = {
                0x8B, 0x50, 0x18, 0x29, 0x17, 0x8B, 0x50, 0x1C, 0x29, 0x16
            };
            zc_asm_bytes(&a, rm_stm, sizeof(rm_stm));
            zc_asm_patch_j8(&a, jz_rm);
            zc_asm_u8(&a, 0xC3u);
        } else {
            static const uint8_t rm_gdr[] = {
                0x8B, 0x4C, 0x24, 0x08, 0x8B, 0x50, 0x18, 0x29, 0x11,
                0x8B, 0x50, 0x1C, 0x29, 0x16
            };
            zc_asm_bytes(&a, rm_gdr, sizeof(rm_gdr));
            zc_asm_patch_j8(&a, jz_rm);
            static const uint8_t rm_ret[] = { 0x5E, 0xC2, 0x08, 0x00 };
            zc_asm_bytes(&a, rm_ret, sizeof(rm_ret));
        }

        t_bullet_l = zc_asm_va(&a);
        zc_asm_u16(&a, 0x3D83u); zc_asm_u32(&a, slot_va); zc_asm_u8(&a, 0x00);
        zc_lbl_jcc(&lbl, &a, ZC_CC_E, "bullet_l.van");
        zc_asm_u16(&a, 0x05D9u); zc_asm_u32(&a, negx_va);
        zc_lbl_jmp(&lbl, &a, "bullet_l.end");
        zc_lbl_mark(&lbl, &a, "bullet_l.van");
        zc_asm_u16(&a, 0xEED9u); /* fldz (D9 EE) */
        zc_lbl_mark(&lbl, &a, "bullet_l.end");
        static const uint8_t bl_tail[] = { 0xD8, 0x57, 0x1C };
        zc_asm_bytes(&a, bl_tail, sizeof(bl_tail));
        zc_asm_jmp(&a, sites->cr_bullet_l + 5u);

        t_bullet_t = zc_asm_va(&a);
        zc_asm_u16(&a, 0x3D83u); zc_asm_u32(&a, slot_va); zc_asm_u8(&a, 0x00);
        zc_lbl_jcc(&lbl, &a, ZC_CC_E, "bullet_t.end");
        zc_asm_u16(&a, 0xD8DDu); /* fstp st(0) (DD D8) */
        zc_asm_u16(&a, 0x05D9u); zc_asm_u32(&a, negy_va);
        zc_lbl_mark(&lbl, &a, "bullet_t.end");
        static const uint8_t bt_tail[] = { 0xD8, 0x5F, 0x20, 0xDF, 0xE0 };
        zc_asm_bytes(&a, bt_tail, sizeof(bt_tail));
        zc_asm_jmp(&a, sites->cr_bullet_t + 5u);
    } else {
        t_h6_move = zc_asm_va(&a);
        {
            zc_asm_u8(&a, 0x50); zc_asm_u8(&a, 0xA1); zc_asm_u32(&a, slot_va);
            static const uint8_t m1[] = { 0x85, 0xC0, 0x74, 0x06, 0x2B, 0x78, 0x18, 0x2B, 0x70, 0x1C, 0x58, 0x56, 0x57 };
            zc_asm_bytes(&a, m1, sizeof(m1));
            zc_asm_call(&a, sites->cr_h6_move_fn);
            zc_asm_jmp(&a, sites->cr_h6_move + 7u);
        }
        t_h6_drag = zc_asm_va(&a);
        {
            zc_asm_u8(&a, 0x50); zc_asm_u8(&a, 0xA1); zc_asm_u32(&a, slot_va);
            static const uint8_t d1[] = { 0x85, 0xC0, 0x74, 0x06, 0x2B, 0x78, 0x18, 0x2B, 0x70, 0x1C, 0x58, 0x56, 0x57 };
            zc_asm_bytes(&a, d1, sizeof(d1));
            zc_asm_call(&a, sites->cr_h6_drag_fn);
            zc_asm_jmp(&a, sites->cr_h6_drag + 7u);
        }
    }

    /* bullet_r */
    uint32_t t_bullet_r = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, slot_va); zc_asm_u8(&a, 0x00);
        zc_lbl_jcc(&lbl, &a, ZC_CC_E, "bullet_r.van");
        zc_asm_u16(&a, 0x05DB); zc_asm_u32(&a, rlim_va);
        zc_lbl_jmp(&lbl, &a, "bullet_r.end");
        zc_lbl_mark(&lbl, &a, "bullet_r.van");
        static const uint8_t brv_70[] = { 0xDB, 0x46, 0x10 };
        static const uint8_t brv_80[] = { 0xDB, 0x46, 0x38 };
        zc_asm_bytes(&a, sites->is_vc80 ? brv_80 : brv_70, 3u);
        zc_lbl_mark(&lbl, &a, "bullet_r.end");
        if (sites->is_vc80) {
            static const uint8_t br_cmp[] = { 0xD8, 0xDA };
            zc_asm_bytes(&a, br_cmp, sizeof(br_cmp));
        } else {
            zc_asm_u16(&a, 0xD9DE);
        }
        zc_asm_jmp(&a, sites->cr_bullet_r + 5u);
    }

    /* bullet_b */
    uint32_t t_bullet_b = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, slot_va); zc_asm_u8(&a, 0x00);
        zc_lbl_jcc(&lbl, &a, ZC_CC_E, "bullet_b.van");
        zc_asm_u16(&a, 0x05DB); zc_asm_u32(&a, blim_va);
        zc_lbl_jmp(&lbl, &a, "bullet_b.end");
        zc_lbl_mark(&lbl, &a, "bullet_b.van");
        static const uint8_t bbv_70[] = { 0xDB, 0x46, 0x14 };
        static const uint8_t bbv_80[] = { 0xDB, 0x46, 0x3C };
        zc_asm_bytes(&a, sites->is_vc80 ? bbv_80 : bbv_70, 3u);
        zc_lbl_mark(&lbl, &a, "bullet_b.end");
        zc_asm_u16(&a, 0xD9DE);
        zc_asm_jmp(&a, sites->cr_bullet_b + 5u);
    }

    /* drag */
    uint32_t t_drag = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, slot_va); zc_asm_u8(&a, 0x00);
        zc_lbl_jcc(&lbl, &a, ZC_CC_E, "d.van");

        zc_asm_u16(&a, 0x053B); zc_asm_u32(&a, dminx_va);
        zc_lbl_jcc(&lbl, &a, ZC_CC_GE, "d.xmax");
        zc_asm_u8(&a, 0xA1); zc_asm_u32(&a, dminx_va);
        zc_lbl_jmp(&lbl, &a, "d.y");

        zc_lbl_mark(&lbl, &a, "d.xmax");
        if (sites->is_vc80) {
            static const uint8_t dx1[] = { 0x8B, 0x59, 0x38, 0x03, 0xD8, 0x8B, 0x2D };
            zc_asm_bytes(&a, dx1, sizeof(dx1));
            zc_asm_u32(&a, dmaxx_va);
            zc_asm_u16(&a, 0xDD3Bu);
            zc_lbl_jcc(&lbl, &a, ZC_CC_LE, "d.y");
            static const uint8_t dx2[] = { 0x8B, 0xC5, 0x2B, 0x41, 0x38 };
            zc_asm_bytes(&a, dx2, sizeof(dx2));
        } else {
            static const uint8_t dx1[] = { 0x8B, 0x59, 0x10, 0x03, 0xD8, 0x8B, 0x3D };
            zc_asm_bytes(&a, dx1, sizeof(dx1));
            zc_asm_u32(&a, dmaxx_va);
            zc_asm_u16(&a, 0xDF3B);
            zc_lbl_jcc(&lbl, &a, ZC_CC_LE, "d.y");
            static const uint8_t dx2[] = { 0x8B, 0xC7, 0x2B, 0x41, 0x10 };
            zc_asm_bytes(&a, dx2, sizeof(dx2));
        }

        zc_lbl_mark(&lbl, &a, "d.y");
        zc_asm_u16(&a, 0x153B); zc_asm_u32(&a, dminy_va);
        zc_lbl_jcc(&lbl, &a, ZC_CC_GE, "d.ymax");
        zc_asm_u16(&a, 0x158B); zc_asm_u32(&a, dminy_va);
        zc_lbl_jmp(&lbl, &a, "d.end");

        zc_lbl_mark(&lbl, &a, "d.ymax");
        if (sites->is_vc80) {
            static const uint8_t dy1[] = { 0x8B, 0x59, 0x3C, 0x03, 0xDA, 0x8B, 0x2D };
            zc_asm_bytes(&a, dy1, sizeof(dy1));
            zc_asm_u32(&a, dmaxy_va);
            zc_asm_u16(&a, 0xDD3Bu);
            zc_lbl_jcc(&lbl, &a, ZC_CC_LE, "d.end");
            static const uint8_t dy2[] = { 0x8B, 0xD5, 0x2B, 0x51, 0x3C };
            zc_asm_bytes(&a, dy2, sizeof(dy2));
        } else {
            static const uint8_t dy1[] = { 0x8B, 0x59, 0x14, 0x03, 0xDA, 0x8B, 0x3D };
            zc_asm_bytes(&a, dy1, sizeof(dy1));
            zc_asm_u32(&a, dmaxy_va);
            zc_asm_u16(&a, 0xDF3B);
            zc_lbl_jcc(&lbl, &a, ZC_CC_LE, "d.end");
            static const uint8_t dy2[] = { 0x8B, 0xD7, 0x2B, 0x51, 0x14 };
            zc_asm_bytes(&a, dy2, sizeof(dy2));
        }

        zc_lbl_mark(&lbl, &a, "d.end");
        zc_asm_jmp(&a, sites->cr_drag_tail);

        zc_lbl_mark(&lbl, &a, "d.van");
        static const uint8_t dvan[] = { 0x83, 0xF8, 0xF8 };
        zc_asm_bytes(&a, dvan, sizeof(dvan));
        zc_asm_jcc32(&a, ZC_CC_GE, sites->cr_drag_jge);
        zc_asm_jmp(&a, sites->cr_drag_next);
    }

    /* board_h, board_w, board_resize */
    uint32_t t_board_h = zc_asm_va(&a);
    zc_asm_u16(&a, 0x35FF); zc_asm_u32(&a, bh_va);
    zc_asm_jmp(&a, sites->cr_board_h + 5u);

    uint32_t t_board_w = zc_asm_va(&a);
    zc_asm_u16(&a, 0x35FF); zc_asm_u32(&a, bw_va);
    zc_asm_jmp(&a, sites->cr_board_h + 10u);

    uint32_t t_board_resize = zc_asm_va(&a);
    zc_asm_u16(&a, 0x35FF); zc_asm_u32(&a, bh_va);
    zc_asm_u16(&a, 0x35FF); zc_asm_u32(&a, bw_va);
    zc_asm_jmp(&a, sites->cr_board_resize + (sites->is_vc80 ? 14u : 8u));

    if (a.oom || a.overflow || !zc_lbl_resolve(&lbl, &a)) {
        zc_asm_free(&a);
        zc_st_err(err, err_sz, "Failed to assemble/resolve .zres caves");
        return false;
    }

    size_t sec_sz = off_code + a.len;
    uint8_t *blob = (uint8_t *)calloc(1, sec_sz);
    if (!blob) {
        zc_asm_free(&a);
        zc_st_err(err, err_sz, "OOM allocating .zres section");
        return false;
    }

    /* Populate mutable ZTable in .zdata + 0x1800 */
    uint32_t zhdr[6] = {
        0x53455A52u, sites->cr_initdx, sites->cr_ddinit,
        sites->cr_gfx, sites->cr_fill, sites->cr_ds
    };
    memset(pe->data + ztable_foff, 0, 0x50u);
    memcpy(pe->data + ztable_foff, zhdr, sizeof(zhdr));
    wr_u32_le(pe->data + ztable_foff + 0x40u, 640u);
    wr_u32_le(pe->data + ztable_foff + 0x44u, 480u);
    wr_u32_le(pe->data + ztable_foff + 0x48u, w);
    wr_u32_le(pe->data + ztable_foff + 0x4Cu, h);

    /* Populate RX metadata in .zres + 0x00 */
    zhdr[1] = ztable_va;
    memcpy(blob, zhdr, sizeof(zhdr));
    wr_u32_le(blob + 0x40u, 640u);
    wr_u32_le(blob + 0x44u, 480u);
    wr_u32_le(blob + 0x48u, w);
    wr_u32_le(blob + 0x4Cu, h);
    memcpy(blob + off_name, k_dll_rel, sizeof(k_dll_rel));
    memcpy(blob + off_code, a.buf, a.len);
    zc_asm_free(&a);

    if (!zc_pe_add_section(pe, ".zres", blob, sec_sz, 0x60000020, 0)) {
        free(blob);
        zc_st_err(err, err_sz, "Failed to add .zres section");
        return false;
    }
    free(blob);

    /* Validate vtbl raw offsets before writing */
    for (uint32_t k = 0; k < sites->cr_initdx_vtbl_count; ++k) {
        if ((size_t)sites->cr_initdx_vtbl_offs[k] + 4 > pe->size) {
            zc_st_err(err, err_sz, "InitDirectX vtbl offset outside PE bounds");
            return false;
        }
        wr_u32_le(pe->data + sites->cr_initdx_vtbl_offs[k], t_initdx);
    }

    zc_stage_patch_call(pe, sites->cr_dd_call_a, t_dd, 5);
    zc_stage_patch_call(pe, sites->cr_dd_call_b, t_dd, 5);
    zc_stage_patch_call(pe, sites->cr_dd_call_c, t_dd, 5);
    zc_stage_patch_call(pe, sites->cr_gfx_call,  t_gfx, 5);
    zc_stage_patch_call(pe, sites->cr_ds_call,   t_ds, 5);

    zc_stage_patch_jmp(pe, sites->cr_h4, t_h4, sites->is_vc80 ? 12 : 6);
    if (sites->is_vc80) {
        /* Patch only the 8B tail body so epilogue at +8 (C3 or 5E C2 08 00) stays intact for early-return je jumps */
        zc_stage_patch_jmp(pe, sites->cr_remap_mouse, t_remap_mouse, 8u);
        zc_stage_patch_jmp(pe, sites->cr_bullet_l, t_bullet_l, 5);
        zc_stage_patch_jmp(pe, sites->cr_bullet_t, t_bullet_t, 5);
    } else {
        zc_stage_patch_jmp(pe, sites->cr_h6_move, t_h6_move, 7);
        zc_stage_patch_jmp(pe, sites->cr_h6_drag, t_h6_drag, 7);
        if (!write_u32_va(pe, sites->cr_bullet_l + 2u, negx_va) ||
            !write_u32_va(pe, sites->cr_bullet_t + 2u, negy_va)) {
            zc_st_err(err, err_sz, "Bullet fcomp operand outside PE bounds");
            return false;
        }
    }

    zc_stage_patch_jmp(pe, sites->cr_bullet_r,     t_bullet_r, 5);
    zc_stage_patch_jmp(pe, sites->cr_bullet_b,     t_bullet_b, 5);
    zc_stage_patch_jmp(pe, sites->cr_drag_clamp,   t_drag, 5);
    zc_stage_patch_jmp(pe, sites->cr_board_h,      t_board_h, 5);
    zc_stage_patch_jmp(pe, sites->cr_board_h + 5u, t_board_w, 5);
    zc_stage_patch_jmp(pe, sites->cr_board_resize, t_board_resize, sites->is_vc80 ? 14 : 8);

    if (logger) logger("  [OK] .zres Custom Resolution stage applied");
    return true;
}
