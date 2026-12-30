#include "zc_pe_stages_int.h"
#include "zc_x86.h"
#include "../zuma_abi.h"
#include <ctype.h>

static uint32_t rd_u32_le(const uint8_t *p) {
    uint32_t v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

static int32_t rd_i32_le(const uint8_t *p) {
    int32_t v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

static int8_t rd_i8_le(const uint8_t *p) {
    return (int8_t)p[0];
}

static void wr_u32_le(uint8_t *p, uint32_t v) {
    memcpy(p, &v, sizeof(v));
}

static void wr_i32_le(uint8_t *p, int32_t v) {
    memcpy(p, &v, sizeof(v));
}

static int icmp_ascii(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static bool va_call_target(const zc_pe_t *pe, uint32_t call_va, uint32_t *out_tgt) {
    DWORD off = zc_pe_va_to_offset(pe, call_va);
    if (off == (DWORD)-1 || (size_t)off + 5 > pe->size || pe->data[off] != 0xE8) {
        return false;
    }
    *out_tgt = call_va + 5u + (uint32_t)rd_i32_le(pe->data + off + 1);
    return true;
}

/* ---- Shared PE & IAT Utilities ---- */

uint32_t zc_stage_find_iat(const zc_pe_t *pe, const char *dll_name, const char *func_name) {
    if (!pe || !pe->nt || pe->nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {
        return 0;
    }
    DWORD imp_rva = pe->nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (imp_rva == 0) return 0;

    DWORD p = zc_pe_rva_to_offset(pe, imp_rva);
    if (p == (DWORD)-1) return 0;

    while ((size_t)p + 20 <= pe->size) {
        const uint8_t *desc = pe->data + p;
        uint32_t oft = rd_u32_le(desc + 0);
        uint32_t ts = rd_u32_le(desc + 4);
        uint32_t fwd = rd_u32_le(desc + 8);
        uint32_t name_rva = rd_u32_le(desc + 12);
        uint32_t ft = rd_u32_le(desc + 16);

        if (oft == 0 && ts == 0 && fwd == 0 && name_rva == 0 && ft == 0) {
            /* Continue across a null separator if a secondary sidecar descriptor block follows immediately. */
            DWORD np = p + 20;
            if ((size_t)np + 20 <= pe->size) {
                const uint8_t *nd = pe->data + np;
                uint32_t noft = rd_u32_le(nd + 0);
                uint32_t nname = rd_u32_le(nd + 12);
                uint32_t nft = rd_u32_le(nd + 16);
                if (!(noft == 0 && nname == 0 && nft == 0) &&
                    zc_pe_rva_to_offset(pe, nname) != (DWORD)-1 &&
                    (nft == 0 || zc_pe_rva_to_offset(pe, nft) != (DWORD)-1)) {
                    p = np;
                    continue;
                }
            }
            break;
        }

        DWORD name_off = zc_pe_rva_to_offset(pe, name_rva);
        if (name_off != (DWORD)-1 && name_off < pe->size) {
            size_t max_len = pe->size - name_off;
            const void *nul = memchr(pe->data + name_off, '\0', max_len);
            if (nul) {
                const char *cur_dll = (const char *)(pe->data + name_off);
                if (icmp_ascii(cur_dll, dll_name) == 0) {
                    uint32_t thunk_rva = oft ? oft : ft;
                    DWORD thunk_off = zc_pe_rva_to_offset(pe, thunk_rva);
                    if (thunk_off != (DWORD)-1) {
                        for (uint32_t idx = 0; (size_t)thunk_off + (size_t)(idx + 1) * 4 <= pe->size; ++idx) {
                            uint32_t entry_val = rd_u32_le(pe->data + thunk_off + idx * 4);
                            if (entry_val == 0) break;
                            if (entry_val & 0x80000000u) continue;
                            DWORD hn_off = zc_pe_rva_to_offset(pe, entry_val);
                            if (hn_off != (DWORD)-1 && (size_t)hn_off + 3 <= pe->size) {
                                size_t fn_max = pe->size - (hn_off + 2);
                                if (memchr(pe->data + hn_off + 2, '\0', fn_max)) {
                                    const char *cur_fn = (const char *)(pe->data + hn_off + 2);
                                    if (strcmp(cur_fn, func_name) == 0) {
                                        return (uint32_t)pe->image_base + ft + idx * 4u;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        p += 20;
    }
    return 0;
}

bool zc_stage_write_site(
    zc_pe_t *pe, const char *name, uint32_t va,
    const uint8_t *expect, size_t expect_len,
    const uint8_t *patch, size_t patch_len,
    char *err, size_t err_sz
) {
    if (patch_len != expect_len) {
        snprintf(err, err_sz, "Site %s length mismatch (%zu != %zu)", name, patch_len, expect_len);
        return false;
    }
    DWORD off = zc_pe_va_to_offset(pe, va);
    if (off == (DWORD)-1 || (size_t)off + expect_len > pe->size) {
        snprintf(err, err_sz, "Site %s @ 0x%08X outside PE bounds", name, va);
        return false;
    }
    if (memcmp(pe->data + off, expect, expect_len) != 0) {
        snprintf(err, err_sz, "Site %s @ 0x%08X byte validation failed", name, va);
        return false;
    }
    memcpy(pe->data + off, patch, patch_len);
    return true;
}

void zc_stage_patch_jmp(zc_pe_t *pe, uint32_t va, uint32_t target_va, size_t total_len) {
    DWORD off = zc_pe_va_to_offset(pe, va);
    if (off == (DWORD)-1 || (size_t)off + total_len > pe->size || total_len < 5) return;
    pe->data[off] = 0xE9;
    wr_i32_le(pe->data + off + 1, (int32_t)(target_va - (va + 5u)));
    for (size_t i = 5; i < total_len; ++i) {
        pe->data[off + i] = 0x90;
    }
}

void zc_stage_patch_call(zc_pe_t *pe, uint32_t va, uint32_t target_va, size_t total_len) {
    DWORD off = zc_pe_va_to_offset(pe, va);
    if (off == (DWORD)-1 || (size_t)off + total_len > pe->size || total_len < 5) return;
    pe->data[off] = 0xE8;
    wr_i32_le(pe->data + off + 1, (int32_t)(target_va - (va + 5u)));
    for (size_t i = 5; i < total_len; ++i) {
        pe->data[off + i] = 0x90;
    }
}

/* ---- Stage 1: Imports & Sidecar Module Loader (.zdata + .zldr) ---- */

typedef struct {
    const char *dll;
    bool        lite_excluded;
    size_t      func_count;
    const char *funcs[20];
} zc_dll_import_def_t;

static const zc_dll_import_def_t g_new_dlls[] = {
    { "zumadllchecker.dll", false, 1, { "ZDC_RunChecker" } },
    { "zumaextracurve.dll", false, 7, {
        "ZEP_BindExtras", "ZEP_AddHole", "ZEP_SetHolePercent",
        "ZEP_SetHoleSomething", "ZEP_ExtraCount", "ZEP_GetCurveDesc",
        "ZEP_CheckHolePriority"
    } },
    { "zumawebploader.dll", true, 1, { "ZWL_LoadImage" } },
    { "zumawebpplayer.dll", true, 2, { "ZWP_PreDraw", "ZWP_AnimateSprites" } },
    { "zumaoverlay.dll", true, 1, { "ZOV_IsActive" } },
    { "zumatransition.dll", true, 1, { "ZTR_IsActive" } },
    { "zumaextracolor.dll", false, 6, {
        "ZEC_ExtractAll", "ZEC_GetBallImage", "ZEC_GetBombImage",
        "ZEC_GetLightImage", "ZEC_GetPowerupImage", "ZEC_ApplyColors"
    } },
    { "zumacustommap.dll", false, 7, {
        "zcm_AdjustCount", "zcm_GetSrcId", "zcm_GetSrcName",
        "zcm_GetVPtr", "zcm_GetV", "zcm_PickRandomLevel", "zcm_PickGauntletLevel"
    } },
    { "zumacplxcredit.dll", false, 3, {
        "ZCC_GetCreditsTable", "ZCC_PreDrawCreditLine", "ZCC_OnMouseDown"
    } },
    { "zumatestingkit.dll", false, 19, {
        "ZTK_IsActive", "ZTK_OnUserDialogInit", "ZTK_CheckCurUserSkip",
        "ZTK_GetItemColor", "ZTK_GetWelcomeColor", "ZTK_GetProfile",
        "ZTK_SyncPractice", "ZTK_CheckStageUnlock", "ZTK_SaveDetails",
        "ZTK_PreButtonDraw", "ZTK_CheckUserDialogAction", "ZTK_OnRegisterResources",
        "ZTK_DrawTemple5", "ZTK_CheckDoor5Hit", "ZTK_CheckDoor5Click",
        "ZTK_DrawStage13Banner", "ZTK_GetSelectedStage", "ZTK_UpdateDevCheat",
        "ZTK_DrawHelpScreen"
    } },
    { "zumadisplay.dll", false, 2, { "ZDISP_IsActive", "ZDISP_ScreenToGameCoords" } },
    { "zumapriority.dll", false, 6, {
        "ZPR_OnLoadBegin", "ZPR_OnHoleMgrDestroy",
        "ZPR_GetListBase", "ZPR_DrawHigh", "ZPR_DrawBake",
        "ZPR_OnStateDraw"
    } },
    { "zumablends.dll", false, 2, {
        "ZBL_DrawNode", "ZBL_HwBlendHook"
    } },
    { "zumaextraoption.dll", false, 1, { "ZEO_IsActive" } },
    { "zumacolorblind.dll",  false, 1, { "ZCB_IsActive" } },
    { "zumaerrorreport.dll", false, 1, { "ZER_IsActive" } },
    { "zumaextraskin.dll",   false, 1, { "ZEV_IsActive" } },
    { "zumacustompath.dll",  false, 1, { "ZCP_IsActive" } },
    { "zumacolorramp.dll",   false, 1, { "ZCR_IsActive" } },
    { "zumaachievement.dll", false, 1, { "ZAC_IsActive" } },
    { "zumaextraadv.dll", false, 1, { "ZEA_IsActive" } },
    { "zumapopup.dll",    false, 1, { "ZPP_IsActive" } },
};

static bool desc_is_dll_name(const zc_pe_t *pe, uint32_t name_rva, const char *target_dll) {
    DWORD off = zc_pe_rva_to_offset(pe, name_rva);
    if (off == (DWORD)-1 || off >= pe->size) return false;
    if (!memchr(pe->data + off, '\0', pe->size - off)) return false;
    return icmp_ascii((const char *)(pe->data + off), target_dll) == 0;
}

static bool sec_contains_rva(const IMAGE_SECTION_HEADER *sec, uint32_t rva) {
    if (!sec) return false;
    uint32_t sz = sec->Misc.VirtualSize > sec->SizeOfRawData ? sec->Misc.VirtualSize : sec->SizeOfRawData;
    return rva >= sec->VirtualAddress && rva < sec->VirtualAddress + sz;
}

static void compute_fallback_iat_bounds(
    const zc_pe_t *pe,
    const uint8_t *kept_descs,
    size_t kept_count,
    const IMAGE_SECTION_HEADER *garr_sec,
    uint32_t *out_rva,
    uint32_t *out_size
) {
    *out_rva = 0;
    *out_size = 0;

    const IMAGE_SECTION_HEADER *primary_sec = NULL;
    for (size_t i = 0; i < kept_count; ++i) {
        uint32_t ft = rd_u32_le(kept_descs + i * 20 + 16);
        if (ft == 0) continue;
        for (WORD s = 0; s < pe->num_sections; ++s) {
            const IMAGE_SECTION_HEADER *sec = &pe->sections[s];
            if (sec == garr_sec) continue;
            if (sec_contains_rva(sec, ft)) {
                primary_sec = sec;
                break;
            }
        }
        if (primary_sec) break;
    }
    if (!primary_sec) return;

    uint32_t min_rva = 0xFFFFFFFFu;
    uint32_t max_rva = 0;
    for (size_t i = 0; i < kept_count; ++i) {
        uint32_t ft = rd_u32_le(kept_descs + i * 20 + 16);
        if (ft == 0 || !sec_contains_rva(primary_sec, ft)) continue;
        DWORD ft_off = zc_pe_rva_to_offset(pe, ft);
        if (ft_off == (DWORD)-1) continue;
        DWORD cur = ft_off;
        while ((size_t)cur + 4 <= pe->size) {
            uint32_t entry = rd_u32_le(pe->data + cur);
            cur += 4;
            if (entry == 0) break;
        }
        uint32_t end_rva = ft + (cur - ft_off);
        if (ft < min_rva) min_rva = ft;
        if (end_rva > max_rva) max_rva = end_rva;
    }
    if (min_rva < max_rva) {
        *out_rva = min_rva;
        *out_size = max_rva - min_rva;
    }
}

bool zc_stage_imports(
    zc_pe_t *pe,
    const zc_resolved_sites_t *sites,
    bool is_lite,
    bool has_zumares_file,
    zc_upx_log_fn logger,
    char *err,
    size_t err_sz
) {
    if (zc_pe_find_section(pe, ".zdata")) {
        if (logger) logger("[INFO] Section .zdata already present.");
        return true;
    }

    const size_t zdata_reserve = 0x3000;
    const DWORD zdata_chars = IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE | IMAGE_SCN_CNT_INITIALIZED_DATA;

    if (pe->nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {
        zc_st_err(err, err_sz, "Missing import data directory entry");
        return false;
    }
    DWORD imp_rva = pe->nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    DWORD imp_off = zc_pe_rva_to_offset(pe, imp_rva);
    if (imp_off == (DWORD)-1) {
        zc_st_err(err, err_sz, "Cannot locate existing import directory");
        return false;
    }

    /* Collect existing descriptors; strip zumares.dll (and GARR-scoped thunks when bypassing GARR) in Case C. */
    IMAGE_SECTION_HEADER *garr_sec = zc_pe_find_section(pe, "GARR");
    DWORD init_ep_rva = pe->nt->OptionalHeader.AddressOfEntryPoint;
    bool strip_zumares = (sites->has_zumares_import && !has_zumares_file);
    bool will_bypass_garr = (!has_zumares_file && sites->has_garr && garr_sec &&
                             sec_contains_rva(garr_sec, init_ep_rva) && sites->oep_crt != 0);
    uint8_t old_descs[64 * 20];
    size_t kept_count = 0;
    DWORD scan_off = imp_off;
    while ((size_t)scan_off + 20 <= pe->size && kept_count < 64) {
        const uint8_t *d = pe->data + scan_off;
        uint32_t oft = rd_u32_le(d + 0);
        uint32_t ts = rd_u32_le(d + 4);
        uint32_t fwd = rd_u32_le(d + 8);
        uint32_t name_rva = rd_u32_le(d + 12);
        uint32_t ft = rd_u32_le(d + 16);
        if (oft == 0 && ts == 0 && fwd == 0 && name_rva == 0 && ft == 0) break;

        bool skip_desc = false;
        if (strip_zumares && desc_is_dll_name(pe, name_rva, "zumares.dll")) {
            skip_desc = true;
        } else if (will_bypass_garr && garr_sec && sec_contains_rva(garr_sec, ft)) {
            skip_desc = true;
        }
        if (!skip_desc) {
            memcpy(old_descs + kept_count * 20, d, 20);
            kept_count++;
        }
        scan_off += 20;
    }
    if (kept_count == 0) {
        zc_st_err(err, err_sz, "No valid import descriptors preserved");
        return false;
    }
    uint32_t orig_iat_rva = 0, orig_iat_size = 0;
    if (pe->nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_IAT) {
        orig_iat_rva = pe->nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT].VirtualAddress;
        orig_iat_size = pe->nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT].Size;
    }
    bool iat_hits_garr = false;
    if (orig_iat_size > 0 && garr_sec) {
        uint32_t g_lo = garr_sec->VirtualAddress;
        uint32_t g_sz = garr_sec->Misc.VirtualSize > garr_sec->SizeOfRawData
                            ? garr_sec->Misc.VirtualSize : garr_sec->SizeOfRawData;
        uint32_t g_hi = g_lo + g_sz;
        uint32_t i_hi = orig_iat_rva + orig_iat_size;
        if (orig_iat_rva < g_hi && i_hi > g_lo) iat_hits_garr = true;
    }
    if (orig_iat_size == 0 || ((strip_zumares || will_bypass_garr) && iat_hits_garr)) {
        compute_fallback_iat_bounds(pe, old_descs, kept_count, garr_sec, &orig_iat_rva, &orig_iat_size);
    }

    size_t dll_total = sizeof(g_new_dlls) / sizeof(g_new_dlls[0]);
    size_t active_idx[32];
    size_t active_cnt = 0;
    for (size_t i = 0; i < dll_total && active_cnt < 32; ++i) {
        if (is_lite && g_new_dlls[i].lite_excluded) continue;
        active_idx[active_cnt++] = i;
    }

    uint32_t zdata_rva = zc_st_next_sec_rva(pe);
    zc_asm_t zb;
    zc_asm_init(&zb, (uint32_t)pe->image_base + zdata_rva);

    size_t num_descs = kept_count + 1 + active_cnt + 1;
    for (size_t i = 0; i < num_descs * 20; ++i) zc_asm_u8(&zb, 0);
    memcpy(zb.buf, old_descs, kept_count * 20);

    if (zb.len > 0xC00) {
        zc_asm_free(&zb);
        zc_st_err(err, err_sz, "Import descriptors exceeded .zdata ZEP config margin (0xC00)");
        return false;
    }
    /* Preserve 0x0C00..0x18FF for ZEP_EngineConfig (0xC00), ZumaAbiHeader (0xC80),
     * ExtraColor ZecBlock (0x1000..0x13BB), and .zres ZTable (0x1800..0x184F). */
    while (zb.len < 0x1900) zc_asm_u8(&zb, 0);

    uint32_t dll_name_rvas[32];
    uint32_t hn_rvas[32][20];
    uint32_t ilt_rvas[32];
    uint32_t iat_rvas[32];

    for (size_t ai = 0; ai < active_cnt; ++ai) {
        const zc_dll_import_def_t *def = &g_new_dlls[active_idx[ai]];
        dll_name_rvas[ai] = zdata_rva + (uint32_t)zb.len;
        zc_asm_str(&zb, def->dll);
    }
    zc_asm_align4(&zb, 0);

    for (size_t ai = 0; ai < active_cnt; ++ai) {
        const zc_dll_import_def_t *def = &g_new_dlls[active_idx[ai]];
        for (size_t fi = 0; fi < def->func_count; ++fi) {
            hn_rvas[ai][fi] = zdata_rva + (uint32_t)zb.len;
            zc_asm_u16(&zb, 0);
            zc_asm_str(&zb, def->funcs[fi]);
            if (zb.len & 1u) zc_asm_u8(&zb, 0);
        }
    }
    zc_asm_align4(&zb, 0);

    for (size_t ai = 0; ai < active_cnt; ++ai) {
        const zc_dll_import_def_t *def = &g_new_dlls[active_idx[ai]];
        ilt_rvas[ai] = zdata_rva + (uint32_t)zb.len;
        for (size_t fi = 0; fi < def->func_count; ++fi) zc_asm_u32(&zb, hn_rvas[ai][fi]);
        zc_asm_u32(&zb, 0);

        iat_rvas[ai] = zdata_rva + (uint32_t)zb.len;
        for (size_t fi = 0; fi < def->func_count; ++fi) zc_asm_u32(&zb, 0);
        zc_asm_u32(&zb, 0);
    }

    for (size_t ai = 0; ai < active_cnt; ++ai) {
        size_t slot = (kept_count + 1 + ai) * 20;
        wr_u32_le(zb.buf + slot + 0, ilt_rvas[ai]);
        wr_u32_le(zb.buf + slot + 4, 0);
        wr_u32_le(zb.buf + slot + 8, 0);
        wr_u32_le(zb.buf + slot + 12, dll_name_rvas[ai]);
        wr_u32_le(zb.buf + slot + 16, iat_rvas[ai]);
    }

    if (zb.len > zdata_reserve) {
        zc_asm_free(&zb);
        zc_st_err(err, err_sz, "Import table exceeded .zdata reserve (0x3000)");
        return false;
    }
    while (zb.len < zdata_reserve) zc_asm_u8(&zb, 0);

    /* Write ZEP_EngineConfig v4 (23 dwords = 92 bytes) at .zdata + 0xC00. */
    uint32_t base = (uint32_t)pe->image_base;
    uint32_t cfg[23] = {
        0x4350455Au, 4u, 92u,
        sites->curve_ctor - base,
        sites->curvedesc_ctor - base,
        sites->str_assign - base,
        sites->curve_init - base,
        sites->stage1_opnew - base,
        sites->stage2_hole_hook3 - base,
        sites->stage2_hole_hook1 - base,
        sites->stage2_hole_hook2 - base,
        0x84u,
        ZC_HOLEMGR_MAX_HOLES,
        sites->draw_image_rect - base,
        sites->image_dialog_button_ptr - base,
        sites->font_title - base,
        sites->font_header - base,
        sites->font_name - base,
        sites->credits_count_ptr - base,
        sites->original_credits_table - base,
        sites->zuma_app_ptr - base,
        sites->font_dialog_ptr - base,
        sites->graphics_set_color - base
    };
    memcpy(zb.buf + 0xC00, cfg, sizeof(cfg));

    ZumaAbiHeader abi;
    memset(&abi, 0, sizeof(abi));
    abi.magic          = ZUMA_ABI_MAGIC;
    abi.version        = ZUMA_ABI_VER;
    abi.size           = (uint32_t)sizeof(abi);
    abi.edition        = (uint32_t)sites->edition;
    abi.flags          = sites->is_vc80 ? (ZUMA_ABI_F_VC80 | ZUMA_ABI_F_SSO_STRING) : 0u;
    abi.widget_bias    = sites->widget_bias;
    abi.app_bias       = sites->app_bias;
    abi.dd_bits_offset = sites->is_vc80 ? 0x70u : 0x48u;
    abi.str_assign_rva = sites->str_assign ? (sites->str_assign - base) : 0u;
    abi.zuma_app_rva   = sites->zuma_app_ptr ? (sites->zuma_app_ptr - base) : 0u;
    abi.sexy_get_image_rva     = sites->abi_sexy_get_image     ? (sites->abi_sexy_get_image     - base) : 0u;
    abi.operator_new_rva       = sites->stage1_opnew           ? (sites->stage1_opnew           - base) : 0u;
    abi.ddimage_ctor_rva       = sites->abi_ddimage_ctor       ? (sites->abi_ddimage_ctor       - base) : 0u;
    abi.ddimage_dtor_rva       = sites->abi_ddimage_dtor       ? (sites->abi_ddimage_dtor       - base) : 0u;
    abi.ddimage_vtbl_rva       = sites->abi_ddimage_vtbl       ? (sites->abi_ddimage_vtbl       - base) : 0u;
    abi.imagelib_ctor_rva      = sites->abi_imagelib_ctor      ? (sites->abi_imagelib_ctor      - base) : 0u;
    abi.imagelib_getimage_rva  = sites->anim_loadimg_va        ? (sites->anim_loadimg_va        - base) : 0u;
    abi.resmgr_doloadimage_rva = sites->abi_resmgr_doloadimage ? (sites->abi_resmgr_doloadimage - base) : 0u;
    abi.widgetmgr_drawscreen_rva = sites->abi_widgetmgr_drawscreen ? (sites->abi_widgetmgr_drawscreen - base) : 0u;
    abi.gfx_draw_xy_rva        = sites->abi_gfx_draw_xy        ? (sites->abi_gfx_draw_xy        - base) : 0u;
    abi.gfx_draw_src_rva       = sites->abi_gfx_draw_src       ? (sites->abi_gfx_draw_src       - base) : 0u;
    abi.gfx_draw_dst_src_rva   = sites->abi_gfx_draw_dst_src   ? (sites->abi_gfx_draw_dst_src   - base) : 0u;
    abi.gfx_draw_fxy_rva       = sites->abi_gfx_draw_fxy       ? (sites->abi_gfx_draw_fxy       - base) : 0u;
    abi.gfx_set_draw_mode_rva  = sites->abi_gfx_set_draw_mode  ? (sites->abi_gfx_set_draw_mode  - base) : 0u;
    abi.app_set_cursor_rva     = sites->abi_app_set_cursor     ? (sites->abi_app_set_cursor     - base) : 0u;
    abi.resmgr_imgmap_offset   = sites->abi_resmgr_imgmap_offset;
    abi.wm_mouse_y_offset      = sites->abi_wm_mouse_y_offset;
    memcpy(zb.buf + ZUMA_ABI_ZDATA_OFFSET, &abi, sizeof(abi));

    if (zb.oom || !zc_pe_add_section(pe, ".zdata", zb.buf, zb.len, zdata_chars, (DWORD)zdata_reserve)) {
        zc_asm_free(&zb);
        zc_st_err(err, err_sz, "Failed to add .zdata section");
        return false;
    }
    zc_asm_free(&zb);

    zc_pe_set_data_directory(pe, IMAGE_DIRECTORY_ENTRY_IMPORT, zdata_rva, (DWORD)((kept_count + 1) * 20));
    if (pe->nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_BOUND_IMPORT) {
        zc_pe_set_data_directory(pe, IMAGE_DIRECTORY_ENTRY_BOUND_IMPORT, 0, 0);
    }
    if (pe->nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_IAT && orig_iat_size > 0) {
        zc_pe_set_data_directory(pe, IMAGE_DIRECTORY_ENTRY_IAT, orig_iat_rva, orig_iat_size);
    }

    /* Resolve kernel32 / user32 IAT slots after DataDirectory updates. */
    uint32_t iat_loadlib = zc_stage_find_iat(pe, "kernel32.dll", "LoadLibraryA");
    uint32_t iat_getproc = zc_stage_find_iat(pe, "kernel32.dll", "GetProcAddress");
    uint32_t iat_exitproc = zc_stage_find_iat(pe, "kernel32.dll", "ExitProcess");
    uint32_t iat_msgbox = zc_stage_find_iat(pe, "user32.dll", "MessageBoxA");
    if (!iat_loadlib || !iat_getproc || !iat_exitproc) {
        zc_st_err(err, err_sz, "Could not resolve LoadLibraryA/GetProcAddress/ExitProcess IAT");
        return false;
    }

    /* Decode >= 5 bytes at Entry Point using x86 decoder. */
    DWORD ep_rva = pe->nt->OptionalHeader.AddressOfEntryPoint;
    uint32_t ep_va = base + ep_rva;
    DWORD ep_off = zc_pe_rva_to_offset(pe, ep_rva);
    if (ep_off == (DWORD)-1 || (size_t)ep_off + 32 > pe->size) {
        zc_st_err(err, err_sz, "Cannot resolve Entry Point in PE");
        return false;
    }

    size_t displaced_len = 0;
    while (displaced_len < 5) {
        zc_x86_insn_t ins;
        int ilen = zc_x86_decode(pe->data + ep_off + displaced_len, pe->size - ep_off - displaced_len,
                                 ep_va + (uint32_t)displaced_len, &ins);
        if (ilen <= 0) break;
        displaced_len += (size_t)ilen;
        if (displaced_len > 16) break;
    }
    if (displaced_len < 5 || displaced_len > 16) {
        zc_st_err(err, err_sz, "Could not cleanly decode >= 5 Entry Point bytes");
        return false;
    }
    uint8_t disp_ep_bytes[16];
    memcpy(disp_ep_bytes, pe->data + ep_off, displaced_len);

    /* Case C (!has_zumares_file && has GARR): bypass GameHouse wrapper to OEP_CRT without shifting EP. */
    bool bypass_garr = false;
    if (!has_zumares_file && sites->has_garr) {
        garr_sec = zc_pe_find_section(pe, "GARR");
        if (garr_sec && sec_contains_rva(garr_sec, ep_rva) && sites->oep_crt != 0) {
            bypass_garr = true;
        }
    }

    /* Build .zldr section (pure RX code/rodata). */
    uint32_t zldr_va = zc_st_next_sec_va(pe);
    zc_asm_t zl;
    zc_asm_init(&zl, zldr_va);

    zc_asm_u8(&zl, 0xE9);
    zc_asm_i32(&zl, 0); /* Patched to code_start_offset - 5 */

    uint32_t str_kernel32      = zc_asm_va(&zl); zc_asm_str(&zl, "kernel32.dll");
    uint32_t str_setdlldir     = zc_asm_va(&zl); zc_asm_str(&zl, "SetDllDirectoryA");
    uint32_t str_getcmdline    = zc_asm_va(&zl); zc_asm_str(&zl, "GetCommandLineA");
    uint32_t str_setcurdir     = zc_asm_va(&zl); zc_asm_str(&zl, "SetCurrentDirectoryA");
    uint32_t str_getcurdir     = zc_asm_va(&zl); zc_asm_str(&zl, "GetCurrentDirectoryA");
    uint32_t str_getmodfn      = zc_asm_va(&zl); zc_asm_str(&zl, "GetModuleFileNameA");
    uint32_t str_getfileattr   = zc_asm_va(&zl); zc_asm_str(&zl, "GetFileAttributesA");
    uint32_t str_changedir     = zc_asm_va(&zl); zc_asm_str(&zl, "-changedir=");
    uint32_t str_modules       = zc_asm_va(&zl); zc_asm_str(&zl, "modules");
    uint32_t str_checker_dll   = zc_asm_va(&zl); zc_asm_str(&zl, "modules\\zumadllchecker.dll");
    uint32_t str_checker_fn    = zc_asm_va(&zl); zc_asm_str(&zl, "ZDC_RunChecker");
    uint32_t str_err_title     = zc_asm_va(&zl); zc_asm_str(&zl, "ZuCompleluxe Integrity Error");
    uint32_t str_err_msg       = zc_asm_va(&zl); zc_asm_str(&zl,
        "Fatal Error: modules\\zumadllchecker.dll is missing or corrupt!\n"
        "Zuma Deluxe (ZuCompleluxe) cannot run without this required core module.");
    uint32_t str_teleport_dll  = zc_asm_va(&zl); zc_asm_str(&zl, "modules\\zumapathattr.dll");

    uint32_t loader_dll_va[32];
    uint32_t loader_fn_va[32][20];
    char path_buf[128];
    for (size_t ai = 0; ai < active_cnt; ++ai) {
        const zc_dll_import_def_t *def = &g_new_dlls[active_idx[ai]];
        snprintf(path_buf, sizeof(path_buf), "modules\\%s", def->dll);
        loader_dll_va[ai] = zc_asm_va(&zl);
        zc_asm_str(&zl, path_buf);
        for (size_t fi = 0; fi < def->func_count; ++fi) {
            loader_fn_va[ai][fi] = zc_asm_va(&zl);
            zc_asm_str(&zl, def->funcs[fi]);
        }
    }
    zc_asm_align4(&zl, 0);

    uint32_t table_va = zc_asm_va(&zl);
    for (size_t ai = 0; ai < active_cnt; ++ai) {
        const zc_dll_import_def_t *def = &g_new_dlls[active_idx[ai]];
        zc_asm_u32(&zl, loader_dll_va[ai]);
        zc_asm_u32(&zl, (uint32_t)def->func_count);
        for (size_t fi = 0; fi < def->func_count; ++fi) {
            zc_asm_u32(&zl, loader_fn_va[ai][fi]);
            zc_asm_u32(&zl, base + iat_rvas[ai] + (uint32_t)fi * 4u);
        }
    }
    zc_asm_u32(&zl, 0);
    zc_asm_align4(&zl, 0);

    /* Local helper: strip_trailing_slashes on game_dir at [ebp-0x240]. Preserves ebx/esi/edi/ebp/ecx. */
    uint32_t fn_strip_va = zc_asm_va(&zl);
    {
        static const uint8_t init_b[] = {
            0x56, 0x57,                                     /* push esi; push edi */
            0x8D, 0xB5, 0xC0, 0xFD, 0xFF, 0xFF,             /* lea esi, [ebp-0x240] */
            0x89, 0xF7,                                     /* mov edi, esi */
        };
        zc_asm_bytes(&zl, init_b, sizeof(init_b));
        size_t l_find = zl.len;
        { static const uint8_t b[] = { 0x80, 0x3F, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); }
        size_t jz_trim = zc_asm_j8_ph(&zl, 0x74);
        zc_asm_u8(&zl, 0x47); /* inc edi */
        size_t jmp_find = zc_asm_j8_ph(&zl, 0xEB);
        zc_asm_patch_j8_to(&zl, jmp_find, l_find);

        zc_asm_patch_j8(&zl, jz_trim);
        size_t l_trim = zl.len;
        { static const uint8_t b[] = { 0x8D, 0x46, 0x01, 0x39, 0xC7 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* lea eax, [esi+1]; cmp edi, eax */
        size_t jbe_done = zc_asm_j8_ph(&zl, 0x76);
        { static const uint8_t b[] = { 0x8A, 0x47, 0xFF, 0x3C, 0x5C }; zc_asm_bytes(&zl, b, sizeof(b)); } /* mov al, [edi-1]; cmp al, '\\' */
        size_t je_sl1 = zc_asm_j8_ph(&zl, 0x74);
        { static const uint8_t b[] = { 0x3C, 0x2F }; zc_asm_bytes(&zl, b, sizeof(b)); } /* cmp al, '/' */
        size_t jne_done = zc_asm_j8_ph(&zl, 0x75);
        zc_asm_patch_j8(&zl, je_sl1);
        { static const uint8_t b[] = { 0x89, 0xF8, 0x29, 0xF0, 0x83, 0xF8, 0x03 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* mov eax, edi; sub eax, esi; cmp eax, 3 */
        size_t jne_do = zc_asm_j8_ph(&zl, 0x75);
        { static const uint8_t b[] = { 0x80, 0x7E, 0x01, 0x3A }; zc_asm_bytes(&zl, b, sizeof(b)); } /* cmp byte [esi+1], ':' */
        size_t je_done_drv = zc_asm_j8_ph(&zl, 0x74);
        zc_asm_patch_j8(&zl, jne_do);
        { static const uint8_t b[] = { 0x4F, 0xC6, 0x07, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* dec edi; mov byte [edi], 0 */
        size_t jmp_trim = zc_asm_j8_ph(&zl, 0xEB);
        zc_asm_patch_j8_to(&zl, jmp_trim, l_trim);

        zc_asm_patch_j8(&zl, jbe_done);
        zc_asm_patch_j8(&zl, jne_done);
        zc_asm_patch_j8(&zl, je_done_drv);
        { static const uint8_t b[] = { 0x5F, 0x5E, 0xC3 }; zc_asm_bytes(&zl, b, sizeof(b)); }
    }

    /* Local helper: build_abs_path(eax = rel_str) -> eax = abs path in [ebp-0x4C0],
     * or rel_str if game_dir[0]==0, or 0 if rel_str==NULL or rel_str[0]==0.
     * Preserves ebx/esi/edi/ebp/ecx/edx. */
    uint32_t fn_build_abs_va = zc_asm_va(&zl);
    {
        zc_asm_u16(&zl, 0xC085); /* test eax, eax */
        size_t jz_ret1 = zc_asm_j8_ph(&zl, 0x74);
        { static const uint8_t b[] = { 0x80, 0x38, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* cmp byte [eax], 0 */
        size_t jz_zero = zc_asm_j8_ph(&zl, 0x74);
        { static const uint8_t b[] = { 0x80, 0xBD, 0xC0, 0xFD, 0xFF, 0xFF, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* cmp byte [ebp-0x240], 0 */
        size_t jz_ret2 = zc_asm_j8_ph(&zl, 0x74);
        {
            static const uint8_t b[] = {
                0x56, 0x57, 0x51, 0x52,                     /* push esi; push edi; push ecx; push edx */
                0x89, 0xC2,                                 /* mov edx, eax */
                0x8D, 0xB5, 0xC0, 0xFD, 0xFF, 0xFF,         /* lea esi, [ebp-0x240] (game_dir) */
                0x8D, 0xBD, 0x40, 0xFB, 0xFF, 0xFF,         /* lea edi, [ebp-0x4C0] (path_buf) */
                0xB9, 0x7E, 0x02, 0x00, 0x00,               /* mov ecx, 638 */
            };
            zc_asm_bytes(&zl, b, sizeof(b));
        }
        size_t l1 = zl.len;
        {
            static const uint8_t b[] = { 0x8A, 0x06, 0x84, 0xC0 }; /* mov al, [esi]; test al, al */
            zc_asm_bytes(&zl, b, sizeof(b));
        }
        size_t jz_l1 = zc_asm_j8_ph(&zl, 0x74);
        {
            static const uint8_t b[] = { 0x85, 0xC9 }; /* test ecx, ecx */
            zc_asm_bytes(&zl, b, sizeof(b));
        }
        size_t jz_l1b = zc_asm_j8_ph(&zl, 0x74);
        {
            static const uint8_t b[] = { 0x88, 0x07, 0x46, 0x47, 0x49 }; /* mov [edi], al; inc esi; inc edi; dec ecx */
            zc_asm_bytes(&zl, b, sizeof(b));
        }
        size_t jmp_l1 = zc_asm_j8_ph(&zl, 0xEB);
        zc_asm_patch_j8_to(&zl, jmp_l1, l1);
        zc_asm_patch_j8(&zl, jz_l1);
        zc_asm_patch_j8(&zl, jz_l1b);
        {
            static const uint8_t b[] = { 0x80, 0x7F, 0xFF, 0x5C }; /* cmp byte [edi-1], '\\' */
            zc_asm_bytes(&zl, b, sizeof(b));
        }
        size_t je_skip_sep = zc_asm_j8_ph(&zl, 0x74);
        { static const uint8_t b[] = { 0x85, 0xC9 }; zc_asm_bytes(&zl, b, sizeof(b)); }
        size_t jz_done_all = zc_asm_j8_ph(&zl, 0x74);
        { static const uint8_t b[] = { 0xC6, 0x07, 0x5C, 0x47, 0x49 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* mov byte [edi], '\\'; inc edi; dec ecx */
        zc_asm_patch_j8(&zl, je_skip_sep);
        { static const uint8_t b[] = { 0x89, 0xD6 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* mov esi, edx */
        size_t l2 = zl.len;
        {
            static const uint8_t b[] = { 0x8A, 0x06, 0x84, 0xC0 }; /* mov al, [esi]; test al, al */
            zc_asm_bytes(&zl, b, sizeof(b));
        }
        size_t jz_l2 = zc_asm_j8_ph(&zl, 0x74);
        { static const uint8_t b[] = { 0x85, 0xC9 }; zc_asm_bytes(&zl, b, sizeof(b)); }
        size_t jz_l2b = zc_asm_j8_ph(&zl, 0x74);
        {
            static const uint8_t b[] = { 0x88, 0x07, 0x46, 0x47, 0x49 }; /* mov [edi], al; inc esi; inc edi; dec ecx */
            zc_asm_bytes(&zl, b, sizeof(b));
        }
        size_t jmp_l2 = zc_asm_j8_ph(&zl, 0xEB);
        zc_asm_patch_j8_to(&zl, jmp_l2, l2);
        zc_asm_patch_j8(&zl, jz_l2);
        zc_asm_patch_j8(&zl, jz_l2b);
        zc_asm_patch_j8(&zl, jz_done_all);
        {
            static const uint8_t b[] = {
                0xC6, 0x07, 0x00,                               /* mov byte [edi], 0 */
                0x8D, 0x85, 0x40, 0xFB, 0xFF, 0xFF,             /* lea eax, [ebp-0x4C0] */
                0x5A, 0x59, 0x5F, 0x5E, 0xC3                    /* pop edx; pop ecx; pop edi; pop esi; ret */
            };
            zc_asm_bytes(&zl, b, sizeof(b));
        }
        zc_asm_patch_j8(&zl, jz_zero);
        zc_asm_u16(&zl, 0xC031); /* xor eax, eax */
        zc_asm_patch_j8(&zl, jz_ret1);
        zc_asm_patch_j8(&zl, jz_ret2);
        zc_asm_u8(&zl, 0xC3); /* ret */
    }

    /* Local helper: load_rel_dll(eax = rel_str) -> eax = HMODULE (0 if disabled/missing). */
    uint32_t fn_load_rel_va = zc_asm_va(&zl);
    {
        zc_asm_call(&zl, fn_build_abs_va);
        zc_asm_u16(&zl, 0xC085); /* test eax, eax */
        size_t jz_ret0 = zc_asm_j8_ph(&zl, 0x74);
        zc_asm_u8(&zl, 0x50); /* push eax */
        zc_asm_u16(&zl, 0x15FF); zc_asm_u32(&zl, iat_loadlib);
        zc_asm_patch_j8(&zl, jz_ret0);
        zc_asm_u8(&zl, 0xC3); /* ret */
    }

    zc_asm_align4(&zl, 0);
    size_t code_start_off = zl.len;
    uint32_t code_start_va = zc_asm_va(&zl);
    wr_i32_le(zl.buf + 1, (int32_t)(code_start_off - 5));

    /* Prologue: preserve regs/flags and allocate 0x500-byte stack frame (< 1 page, zero RW in .zldr) */
    {
        static const uint8_t b[] = {
            0x60, 0x9C,                                 /* pushad; pushfd */
            0x55, 0x89, 0xE5,                           /* push ebp; mov ebp, esp */
            0x81, 0xEC, 0x00, 0x05, 0x00, 0x00,         /* sub esp, 0x500 */
            0xC6, 0x85, 0xC0, 0xFD, 0xFF, 0xFF, 0x00,   /* mov byte [ebp-0x240], 0 (game_dir[0]=0) */
        };
        zc_asm_bytes(&zl, b, sizeof(b));
    }

    /* Resolve kernel32.dll handle and 6 helper APIs into [ebp-0x04..-0x1C] */
    zc_asm_u8(&zl, 0x68); zc_asm_u32(&zl, str_kernel32);
    zc_asm_u16(&zl, 0x15FF); zc_asm_u32(&zl, iat_loadlib);
    { static const uint8_t b[] = { 0x89, 0x45, 0xFC }; zc_asm_bytes(&zl, b, sizeof(b)); } /* mov [ebp-4], eax */

    const struct { uint32_t str_va; uint8_t slot; } k32_procs[6] = {
        { str_setdlldir,   0xF8 }, /* [ebp-0x08] SetDllDirectoryA */
        { str_getcmdline,  0xF4 }, /* [ebp-0x0C] GetCommandLineA */
        { str_setcurdir,   0xF0 }, /* [ebp-0x10] SetCurrentDirectoryA */
        { str_getcurdir,   0xEC }, /* [ebp-0x14] GetCurrentDirectoryA */
        { str_getmodfn,    0xE8 }, /* [ebp-0x18] GetModuleFileNameA */
        { str_getfileattr, 0xE4 }, /* [ebp-0x1C] GetFileAttributesA */
    };
    for (int ki = 0; ki < 6; ++ki) {
        { static const uint8_t b[] = { 0x31, 0xC0, 0x89, 0x45 }; zc_asm_bytes(&zl, b, sizeof(b)); zc_asm_u8(&zl, k32_procs[ki].slot); }
        { static const uint8_t b[] = { 0x8B, 0x45, 0xFC, 0x85, 0xC0 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* mov eax, [ebp-4]; test eax, eax */
        size_t jz_sk = zc_asm_j8_ph(&zl, 0x74);
        zc_asm_u8(&zl, 0x68); zc_asm_u32(&zl, k32_procs[ki].str_va);
        zc_asm_u8(&zl, 0x50);
        zc_asm_u16(&zl, 0x15FF); zc_asm_u32(&zl, iat_getproc);
        { static const uint8_t b[] = { 0x89, 0x45 }; zc_asm_bytes(&zl, b, sizeof(b)); zc_asm_u8(&zl, k32_procs[ki].slot); }
        zc_asm_patch_j8(&zl, jz_sk);
    }

    /* Tier 1: Parse -changedir= from GetCommandLineA() (case-insensitive, quoted or unquoted) */
    { static const uint8_t b[] = { 0x8B, 0x45, 0xF4, 0x85, 0xC0 }; zc_asm_bytes(&zl, b, sizeof(b)); }
    size_t jz_tier2_a = zc_asm_jcc32_ph(&zl, ZC_CC_E);
    zc_asm_u16(&zl, 0xD0FF); /* call eax (GetCommandLineA) */
    zc_asm_u16(&zl, 0xC085); /* test eax, eax */
    size_t jz_tier2_b = zc_asm_jcc32_ph(&zl, ZC_CC_E);
    { static const uint8_t b[] = { 0x89, 0xC6 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* mov esi, eax */

    size_t cmd_scan_off = zl.len;
    { static const uint8_t b[] = { 0x80, 0x3E, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* cmp byte [esi], 0 */
    size_t jz_tier2_c = zc_asm_jcc32_ph(&zl, ZC_CC_E);
    {
        static const uint8_t b[] = { 0x31, 0xC9 }; /* xor ecx, ecx */
        zc_asm_bytes(&zl, b, sizeof(b));
        zc_asm_u8(&zl, 0xBF); zc_asm_u32(&zl, str_changedir); /* mov edi, str_changedir */
    }
    size_t cmp_loop_off = zl.len;
    {
        static const uint8_t b[] = {
            0x8A, 0x04, 0x0E,       /* mov al, [esi+ecx] */
            0x84, 0xC0,             /* test al, al */
        };
        zc_asm_bytes(&zl, b, sizeof(b));
    }
    size_t jz_tier2_d = zc_asm_jcc32_ph(&zl, ZC_CC_E);
    {
        static const uint8_t b[] = {
            0x3C, 0x41,             /* cmp al, 'A' */
            0x72, 0x06,             /* jb .no_lc */
            0x3C, 0x5A,             /* cmp al, 'Z' */
            0x77, 0x02,             /* ja .no_lc */
            0x04, 0x20,             /* add al, 0x20 */
            /* .no_lc: */
            0x3A, 0x04, 0x0F,       /* cmp al, [edi+ecx] */
        };
        zc_asm_bytes(&zl, b, sizeof(b));
    }
    size_t jne_next_char = zc_asm_j8_ph(&zl, 0x75);
    {
        static const uint8_t b[] = {
            0x41,                   /* inc ecx */
            0x83, 0xF9, 0x0B,       /* cmp ecx, 11 (strlen("-changedir=")) */
        };
        zc_asm_bytes(&zl, b, sizeof(b));
    }
    size_t jb_cmp_loop = zc_asm_j8_ph(&zl, 0x72);
    zc_asm_patch_j8_to(&zl, jb_cmp_loop, cmp_loop_off);

    /* Matched "-changedir=": copy value into [ebp-0x240] */
    {
        static const uint8_t b[] = {
            0x83, 0xC6, 0x0B,                           /* add esi, 11 */
            0x30, 0xDB,                                 /* xor bl, bl (quoted=0) */
            0x80, 0x3E, 0x22,                           /* cmp byte [esi], '"' */
            0x75, 0x03,                                 /* jne .not_q */
            0x46, 0xB3, 0x01,                           /* inc esi; mov bl, 1 */
            /* .not_q: */
            0x8D, 0xBD, 0xC0, 0xFD, 0xFF, 0xFF,         /* lea edi, [ebp-0x240] */
            0xB9, 0x00, 0x02, 0x00, 0x00,               /* mov ecx, 512 */
        };
        zc_asm_bytes(&zl, b, sizeof(b));
    }
    size_t val_copy_off = zl.len;
    { static const uint8_t b[] = { 0x8A, 0x06, 0x84, 0xC0 }; zc_asm_bytes(&zl, b, sizeof(b)); }
    size_t jz_val_done1 = zc_asm_j8_ph(&zl, 0x74);
    { static const uint8_t b[] = { 0x84, 0xDB }; zc_asm_bytes(&zl, b, sizeof(b)); } /* test bl, bl */
    size_t jz_unquoted = zc_asm_j8_ph(&zl, 0x74);
    { static const uint8_t b[] = { 0x3C, 0x22 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* cmp al, '"' */
    size_t je_val_done2 = zc_asm_j8_ph(&zl, 0x74);
    size_t jmp_store = zc_asm_j8_ph(&zl, 0xEB);
    zc_asm_patch_j8(&zl, jz_unquoted);
    { static const uint8_t b[] = { 0x3C, 0x20 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* cmp al, ' ' */
    size_t je_val_done3 = zc_asm_j8_ph(&zl, 0x74);
    { static const uint8_t b[] = { 0x3C, 0x09 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* cmp al, '\t' */
    size_t je_val_done4 = zc_asm_j8_ph(&zl, 0x74);
    zc_asm_patch_j8(&zl, jmp_store);
    { static const uint8_t b[] = { 0x88, 0x07, 0x46, 0x47, 0x49 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* mov [edi], al; inc esi; inc edi; dec ecx */
    size_t jnz_val_copy = zc_asm_j8_ph(&zl, 0x75);
    zc_asm_patch_j8_to(&zl, jnz_val_copy, val_copy_off);
    zc_asm_patch_j8(&zl, jz_val_done1);
    zc_asm_patch_j8(&zl, je_val_done2);
    zc_asm_patch_j8(&zl, je_val_done3);
    zc_asm_patch_j8(&zl, je_val_done4);
    { static const uint8_t b[] = { 0xC6, 0x07, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* mov byte [edi], 0 */
    zc_asm_call(&zl, fn_strip_va);
    { static const uint8_t b[] = { 0x80, 0xBD, 0xC0, 0xFD, 0xFF, 0xFF, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); }
    size_t jz_tier2_e = zc_asm_jcc32_ph(&zl, ZC_CC_E);
    { static const uint8_t b[] = { 0x8B, 0x45, 0xF0, 0x85, 0xC0 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* pSetCurrentDirectoryA */
    size_t jz_have_dir1 = zc_asm_jcc32_ph(&zl, ZC_CC_E);
    { static const uint8_t b[] = { 0x8D, 0x8D, 0xC0, 0xFD, 0xFF, 0xFF, 0x51, 0xFF, 0xD0 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* lea ecx, [ebp-0x240]; push ecx; call eax */
    size_t jmp_have_dir1 = zc_asm_jcc32_ph(&zl, 0x80); /* unused placeholder, emit E9 below */
    zl.len -= 6;
    size_t jmp_dir_ready1 = zl.len;
    zc_asm_u8(&zl, 0xE9); zc_asm_i32(&zl, 0);
    (void)jmp_have_dir1;

    /* Next char in cmdline scan */
    zc_asm_patch_j8(&zl, jne_next_char);
    zc_asm_u8(&zl, 0x46); /* inc esi */
    zc_asm_jmp(&zl, zl.base_va + (uint32_t)cmd_scan_off);

    /* Tier 2: CWD probe */
    zc_asm_patch_jcc32(&zl, jz_tier2_a);
    zc_asm_patch_jcc32(&zl, jz_tier2_b);
    zc_asm_patch_jcc32(&zl, jz_tier2_c);
    zc_asm_patch_jcc32(&zl, jz_tier2_d);
    zc_asm_patch_jcc32(&zl, jz_tier2_e);

    { static const uint8_t b[] = { 0x8B, 0x45, 0xEC, 0x85, 0xC0 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* pGetCurrentDirectoryA */
    size_t jz_tier3_a = zc_asm_jcc32_ph(&zl, ZC_CC_E);
    {
        static const uint8_t b[] = {
            0x8D, 0x8D, 0xC0, 0xFD, 0xFF, 0xFF, /* lea ecx, [ebp-0x240] */
            0x51,                               /* push ecx */
            0x68, 0x00, 0x02, 0x00, 0x00,       /* push 512 */
            0xFF, 0xD0,                         /* call eax */
            0x85, 0xC0,                         /* test eax, eax */
        };
        zc_asm_bytes(&zl, b, sizeof(b));
    }
    size_t jz_tier3_b = zc_asm_jcc32_ph(&zl, ZC_CC_E);
    { static const uint8_t b[] = { 0x3D, 0x00, 0x02, 0x00, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* cmp eax, 512 */
    size_t jae_tier3_c = zc_asm_jcc32_ph(&zl, 0x03); /* jae */
    zc_asm_call(&zl, fn_strip_va);
    { static const uint8_t b[] = { 0x8B, 0x55, 0xE4, 0x85, 0xD2 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* mov edx, pGetFileAttributesA; test edx, edx */
    size_t jz_dir_ready2 = zc_asm_jcc32_ph(&zl, ZC_CC_E);
    zc_asm_u8(&zl, 0xB8); zc_asm_u32(&zl, str_checker_dll);
    zc_asm_call(&zl, fn_build_abs_va);
    { static const uint8_t b[] = { 0x50, 0xFF, 0x55, 0xE4, 0x83, 0xF8, 0xFF }; zc_asm_bytes(&zl, b, sizeof(b)); } /* push eax; call [ebp-0x1C]; cmp eax, -1 */
    size_t jne_dir_ready3 = zc_asm_jcc32_ph(&zl, ZC_CC_NE);
    { static const uint8_t b[] = { 0xC6, 0x85, 0xC0, 0xFD, 0xFF, 0xFF, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* game_dir[0] = 0 */

    /* Tier 3: Exe dir fallback */
    zc_asm_patch_jcc32(&zl, jz_tier3_a);
    zc_asm_patch_jcc32(&zl, jz_tier3_b);
    zc_asm_patch_jcc32(&zl, jae_tier3_c);
    { static const uint8_t b[] = { 0xC6, 0x85, 0xC0, 0xFD, 0xFF, 0xFF, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); }
    { static const uint8_t b[] = { 0x8B, 0x45, 0xE8, 0x85, 0xC0 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* pGetModuleFileNameA */
    size_t jz_dir_done_a = zc_asm_jcc32_ph(&zl, ZC_CC_E);
    {
        static const uint8_t b[] = {
            0x68, 0x00, 0x02, 0x00, 0x00,       /* push 512 */
            0x8D, 0x8D, 0xC0, 0xFD, 0xFF, 0xFF, /* lea ecx, [ebp-0x240] */
            0x51,                               /* push ecx */
            0x6A, 0x00,                         /* push 0 */
            0xFF, 0xD0,                         /* call eax */
            0x85, 0xC0,                         /* test eax, eax */
        };
        zc_asm_bytes(&zl, b, sizeof(b));
    }
    size_t jz_dir_done_b = zc_asm_jcc32_ph(&zl, ZC_CC_E);
    { static const uint8_t b[] = { 0x3D, 0x00, 0x02, 0x00, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); }
    size_t jae_dir_done_c = zc_asm_jcc32_ph(&zl, 0x03); /* jae */
    {
        static const uint8_t b[] = {
            0x8D, 0xB5, 0xC0, 0xFD, 0xFF, 0xFF, /* lea esi, [ebp-0x240] */
            0x8D, 0x3C, 0x06,                   /* lea edi, [esi+eax] */
        };
        zc_asm_bytes(&zl, b, sizeof(b));
    }
    size_t rfind_loop = zl.len;
    { static const uint8_t b[] = { 0x39, 0xF7 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* cmp edi, esi */
    size_t jbe_no_slash = zc_asm_j8_ph(&zl, 0x76);
    {
        static const uint8_t b[] = {
            0x4F,                               /* dec edi */
            0x8A, 0x07,                         /* mov al, [edi] */
            0x3C, 0x5C,                         /* cmp al, '\\' */
        };
        zc_asm_bytes(&zl, b, sizeof(b));
    }
    size_t je_found_slash1 = zc_asm_j8_ph(&zl, 0x74);
    { static const uint8_t b[] = { 0x3C, 0x2F }; zc_asm_bytes(&zl, b, sizeof(b)); } /* cmp al, '/' */
    size_t je_found_slash2 = zc_asm_j8_ph(&zl, 0x74);
    size_t jmp_rfind = zc_asm_j8_ph(&zl, 0xEB);
    zc_asm_patch_j8_to(&zl, jmp_rfind, rfind_loop);

    zc_asm_patch_j8(&zl, jbe_no_slash);
    { static const uint8_t b[] = { 0xC6, 0x06, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* game_dir[0] = 0 */
    size_t jmp_dir_done_d = zc_asm_j8_ph(&zl, 0xEB);

    zc_asm_patch_j8(&zl, je_found_slash1);
    zc_asm_patch_j8(&zl, je_found_slash2);
    {
        { static const uint8_t b[] = { 0x89, 0xF8, 0x29, 0xF0, 0x83, 0xF8, 0x02 }; zc_asm_bytes(&zl, b, sizeof(b)); }
        size_t jne_norm1 = zc_asm_j8_ph(&zl, 0x75);
        { static const uint8_t b[] = { 0x80, 0x7E, 0x01, 0x3A }; zc_asm_bytes(&zl, b, sizeof(b)); }
        size_t jne_norm2 = zc_asm_j8_ph(&zl, 0x75);
        { static const uint8_t b[] = { 0xC6, 0x47, 0x01, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* preserve C:\ */
        size_t jmp_cut_ok = zc_asm_j8_ph(&zl, 0xEB);
        zc_asm_patch_j8(&zl, jne_norm1);
        zc_asm_patch_j8(&zl, jne_norm2);
        { static const uint8_t b[] = { 0xC6, 0x07, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); }
        zc_asm_patch_j8(&zl, jmp_cut_ok);
    }
    { static const uint8_t b[] = { 0x8B, 0x55, 0xE4, 0x85, 0xD2 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* pGetFileAttributesA */
    size_t jz_dir_done_e = zc_asm_j8_ph(&zl, 0x74);
    zc_asm_u8(&zl, 0xB8); zc_asm_u32(&zl, str_checker_dll);
    zc_asm_call(&zl, fn_build_abs_va);
    { static const uint8_t b[] = { 0x50, 0xFF, 0x55, 0xE4, 0x83, 0xF8, 0xFF }; zc_asm_bytes(&zl, b, sizeof(b)); }
    size_t je_dir_done_f = zc_asm_j8_ph(&zl, 0x74);
    { static const uint8_t b[] = { 0x8B, 0x45, 0xF0, 0x85, 0xC0 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* pSetCurrentDirectoryA */
    size_t jz_dir_done_g = zc_asm_j8_ph(&zl, 0x74);
    { static const uint8_t b[] = { 0x8D, 0x8D, 0xC0, 0xFD, 0xFF, 0xFF, 0x51, 0xFF, 0xD0 }; zc_asm_bytes(&zl, b, sizeof(b)); }

    /* Patch all dir_ready jumps here */
    {
        int32_t rel = (int32_t)((ptrdiff_t)zl.len - (ptrdiff_t)(jmp_dir_ready1 + 5));
        memcpy(zl.buf + jmp_dir_ready1 + 1, &rel, 4);
    }
    zc_asm_patch_jcc32(&zl, jz_have_dir1);
    zc_asm_patch_jcc32(&zl, jz_dir_ready2);
    zc_asm_patch_jcc32(&zl, jne_dir_ready3);
    zc_asm_patch_jcc32(&zl, jz_dir_done_a);
    zc_asm_patch_jcc32(&zl, jz_dir_done_b);
    zc_asm_patch_jcc32(&zl, jae_dir_done_c);
    zc_asm_patch_j8(&zl, jmp_dir_done_d);
    zc_asm_patch_j8(&zl, jz_dir_done_e);
    zc_asm_patch_j8(&zl, je_dir_done_f);
    zc_asm_patch_j8(&zl, jz_dir_done_g);

    /* 1. Call SetDllDirectoryA("<game_dir>\\modules") (or "modules" if game_dir empty) */
    { static const uint8_t b[] = { 0x8B, 0x45, 0xF8, 0x85, 0xC0 }; zc_asm_bytes(&zl, b, sizeof(b)); }
    size_t jz_skip_set = zc_asm_j8_ph(&zl, 0x74);
    zc_asm_u8(&zl, 0xB8); zc_asm_u32(&zl, str_modules);
    zc_asm_call(&zl, fn_build_abs_va);
    zc_asm_u8(&zl, 0x50);
    { static const uint8_t b[] = { 0xFF, 0x55, 0xF8 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* call [ebp-0x08] */
    zc_asm_patch_j8(&zl, jz_skip_set);

    /* 2. Gatekeeper: <game_dir>\modules\zumadllchecker.dll -> ZDC_RunChecker() */
    zc_asm_u8(&zl, 0xB8); zc_asm_u32(&zl, str_checker_dll);
    zc_asm_call(&zl, fn_load_rel_va);
    zc_asm_u16(&zl, 0xC085);
    size_t jz_fatal1 = zc_asm_jcc32_ph(&zl, ZC_CC_E);

    zc_asm_u16(&zl, 0xC389); /* mov ebx, eax */
    zc_asm_u8(&zl, 0x68); zc_asm_u32(&zl, str_checker_fn);
    zc_asm_u8(&zl, 0x53);
    zc_asm_u16(&zl, 0x15FF); zc_asm_u32(&zl, iat_getproc);
    zc_asm_u16(&zl, 0xC085);
    size_t jz_fatal2 = zc_asm_jcc32_ph(&zl, ZC_CC_E);

    zc_asm_u16(&zl, 0xD0FF); /* call eax */
    zc_asm_u16(&zl, 0xC085);
    size_t jz_quit = zc_asm_jcc32_ph(&zl, ZC_CC_E);

    /* 3. Populate optional sidecar IAT slots (loading via absolute <game_dir>\modules\<dll>) */
    zc_asm_u8(&zl, 0xBE); zc_asm_u32(&zl, table_va); /* mov esi, table_va */
    size_t dll_loop_off = zl.len;
    zc_asm_u16(&zl, 0x068B); /* mov eax, [esi] */
    zc_asm_u16(&zl, 0xC085);
    size_t jz_done = zc_asm_j8_ph(&zl, 0x74);
    zc_asm_call(&zl, fn_load_rel_va);
    zc_asm_u16(&zl, 0xC389); /* mov ebx, eax */
    { static const uint8_t b[] = { 0x8B, 0x4E, 0x04, 0x83, 0xC6, 0x08 }; zc_asm_bytes(&zl, b, sizeof(b)); }

    size_t fn_loop_off = zl.len;
    zc_asm_u16(&zl, 0xC985); /* test ecx, ecx */
    size_t jz_next_dll = zc_asm_j8_ph(&zl, 0x74);
    zc_asm_u16(&zl, 0xDB85); /* test ebx, ebx */
    size_t jz_skip_fn = zc_asm_j8_ph(&zl, 0x74);
    {
        static const uint8_t b1[] = { 0x51, 0xFF, 0x36, 0x53, 0xFF, 0x15 };
        zc_asm_bytes(&zl, b1, sizeof(b1));
        zc_asm_u32(&zl, iat_getproc);
        static const uint8_t b2[] = { 0x59, 0x8B, 0x56, 0x04, 0x89, 0x02 };
        zc_asm_bytes(&zl, b2, sizeof(b2));
    }
    zc_asm_patch_j8(&zl, jz_skip_fn);
    { static const uint8_t b[] = { 0x83, 0xC6, 0x08, 0x49 }; zc_asm_bytes(&zl, b, sizeof(b)); }
    size_t jmp_fn = zc_asm_j8_ph(&zl, 0xEB);
    zc_asm_patch_j8_to(&zl, jmp_fn, fn_loop_off);

    zc_asm_patch_j8(&zl, jz_next_dll);
    size_t jmp_dll = zc_asm_j8_ph(&zl, 0xEB);
    zc_asm_patch_j8_to(&zl, jmp_dll, dll_loop_off);

    zc_asm_patch_j8(&zl, jz_done);
    zc_asm_u8(&zl, 0xB8); zc_asm_u32(&zl, str_teleport_dll);
    zc_asm_call(&zl, fn_load_rel_va);

    /* 4. Switch SetDllDirectoryA to <game_dir> (or NULL if empty) so Zuma's own
     *    LoadLibraryA("bass.dll") resolves from <game_dir> under Steam DRMProtectRun2
     *    (leaving SetDllDirectoryA on <game_dir>\modules removes CWD from search order). */
    { static const uint8_t b[] = { 0x8B, 0x45, 0xF8, 0x85, 0xC0 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* mov eax, [ebp-8]; test eax, eax */
    size_t jz_skip_restore = zc_asm_j8_ph(&zl, 0x74);
    { static const uint8_t b[] = { 0x8D, 0x8D, 0xC0, 0xFD, 0xFF, 0xFF, 0x80, 0x39, 0x00 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* lea ecx, [ebp-0x240]; cmp byte [ecx], 0 */
    size_t jne_use_gdir = zc_asm_j8_ph(&zl, 0x75);
    { static const uint8_t b[] = { 0x31, 0xC9 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* xor ecx, ecx */
    zc_asm_patch_j8(&zl, jne_use_gdir);
    { static const uint8_t b[] = { 0x51, 0xFF, 0xD0 }; zc_asm_bytes(&zl, b, sizeof(b)); } /* push ecx; call eax */
    zc_asm_patch_j8(&zl, jz_skip_restore);

    /* Epilogue: tear down stack frame and restore flags/regs */
    {
        static const uint8_t b[] = {
            0x89, 0xEC, /* mov esp, ebp */
            0x5D,       /* pop ebp */
            0x9D,       /* popfd */
            0x61,       /* popad */
        };
        zc_asm_bytes(&zl, b, sizeof(b));
    }
    {
        size_t cur = 0;
        while (cur < displaced_len) {
            zc_x86_insn_t ins;
            int ilen = zc_x86_decode(disp_ep_bytes + cur, displaced_len - cur,
                                     ep_va + (uint32_t)cur, &ins);
            if (ilen <= 0) {
                zc_asm_bytes(&zl, disp_ep_bytes + cur, displaced_len - cur);
                break;
            }
            uint32_t ins_va = ep_va + (uint32_t)cur;
            if (ilen == 5 && disp_ep_bytes[cur] == 0xE8) {
                zc_asm_call(&zl, ins_va + 5u + (uint32_t)rd_i32_le(disp_ep_bytes + cur + 1));
            } else if (ilen == 5 && disp_ep_bytes[cur] == 0xE9) {
                zc_asm_jmp(&zl, ins_va + 5u + (uint32_t)rd_i32_le(disp_ep_bytes + cur + 1));
            } else if (ilen == 2 && disp_ep_bytes[cur] == 0xEB) {
                zc_asm_jmp(&zl, ins_va + 2u + (uint32_t)(int32_t)rd_i8_le(disp_ep_bytes + cur + 1));
            } else {
                zc_asm_bytes(&zl, disp_ep_bytes + cur, (size_t)ilen);
            }
            cur += (size_t)ilen;
        }
    }
    zc_asm_jmp(&zl, ep_va + (uint32_t)displaced_len);

    zc_asm_patch_jcc32(&zl, jz_fatal1);
    zc_asm_patch_jcc32(&zl, jz_fatal2);
    if (iat_msgbox) {
        zc_asm_u16(&zl, 0x106A);
        zc_asm_u8(&zl, 0x68); zc_asm_u32(&zl, str_err_title);
        zc_asm_u8(&zl, 0x68); zc_asm_u32(&zl, str_err_msg);
        zc_asm_u16(&zl, 0x006A);
        zc_asm_u16(&zl, 0x15FF); zc_asm_u32(&zl, iat_msgbox);
    }
    zc_asm_u16(&zl, 0x016A);
    zc_asm_u16(&zl, 0x15FF); zc_asm_u32(&zl, iat_exitproc);

    zc_asm_patch_jcc32(&zl, jz_quit);
    zc_asm_u16(&zl, 0x006A);
    zc_asm_u16(&zl, 0x15FF); zc_asm_u32(&zl, iat_exitproc);

    if (zl.oom || zl.overflow ||
        !zc_pe_add_section(pe, ".zldr", zl.buf, zl.len, 0x60000020, 0)) {
        zc_asm_free(&zl);
        zc_st_err(err, err_sz, "Failed to add .zldr section");
        return false;
    }
    zc_asm_free(&zl);

    /* Hook Entry Point in place while preserving AddressOfEntryPoint. */
    zc_stage_patch_jmp(pe, ep_va, code_start_va, displaced_len);

    if (bypass_garr) {
        garr_sec = zc_pe_find_section(pe, "GARR");
        DWORD garr_raw_end = garr_sec->PointerToRawData + garr_sec->SizeOfRawData;
        DWORD stub_off = ep_off + (DWORD)displaced_len;
        if (stub_off + 15 <= garr_raw_end && stub_off + 15 <= pe->size) {
            memset(pe->data + stub_off, 0x90, 15);
            size_t pos = 0;
            if (displaced_len == 5 && disp_ep_bytes[0] == 0x68) {
                pe->data[stub_off + pos++] = 0x58; /* pop eax to balance GameHouse's pushed dword */
            }
            uint32_t jmp_va = ep_va + (uint32_t)displaced_len + (uint32_t)pos;
            pe->data[stub_off + pos] = 0xE9;
            wr_i32_le(pe->data + stub_off + pos + 1, (int32_t)(sites->oep_crt - (jmp_va + 5u)));
            garr_sec->Characteristics &= ~IMAGE_SCN_MEM_WRITE;
            if (logger) logger("  [GARR] Adapted GameHouse stub -> OEP_CRT (zumares.dll bypassed)");
        }
    }

    if (logger) {
        char buf[192];
        snprintf(buf, sizeof(buf), "  [OK] .zdata + .zldr injected (%s, zumares_present=%d)",
                 is_lite ? "Lite" : "Full", has_zumares_file ? 1 : 0);
        logger(buf);
    }
    return true;
}

/* ---- Stage 2: ExtraColor 11-Color Support (.zcol) ---- */

static void emit_ec_getter(zc_asm_t *a, uint32_t va_arr, uint32_t va_default) {
    static const uint8_t head[] = {
        0x8B, 0x44, 0x24, 0x04,       /* mov eax, [esp+4] */
        0x85, 0xC0,                   /* test eax, eax */
        0x79, 0x02,                   /* jns +2 */
        0x31, 0xC0,                   /* xor eax, eax */
        0x83, 0xF8, 0x0B,             /* cmp eax, 11 */
        0x7E, 0x05,                   /* jle +5 */
        0xB8, 0x0B, 0x00, 0x00, 0x00, /* mov eax, 11 */
        0x8B, 0x04, 0x85              /* mov eax, [eax*4 + va_arr] */
    };
    zc_asm_bytes(a, head, sizeof(head));
    zc_asm_u32(a, va_arr);
    static const uint8_t tail[] = { 0x85, 0xC0, 0x75, 0x05, 0xA1 };
    zc_asm_bytes(a, tail, sizeof(tail));
    zc_asm_u32(a, va_default);
    zc_asm_u8(a, 0xC3);
}

bool zc_stage_extracolor(
    zc_pe_t *pe,
    const zc_resolved_sites_t *sites,
    zc_upx_log_fn logger,
    char *err,
    size_t err_sz
) {
    if (zc_pe_find_section(pe, ".zcol")) return true;
    if (!sites->has_extracolor) {
        zc_st_err(err, err_sz, "ExtraColor sites were not resolved");
        return false;
    }
    IMAGE_SECTION_HEADER *zdata = zc_pe_find_section(pe, ".zdata");
    IMAGE_SECTION_HEADER *text = zc_pe_find_section(pe, ".text");
    if (!zdata || !text) {
        zc_st_err(err, err_sz, "Missing .zdata or .text for ExtraColor");
        return false;
    }

    static const char *ec_names[6] = {
        "ZEC_ExtractAll", "ZEC_GetBallImage", "ZEC_GetBombImage",
        "ZEC_GetLightImage", "ZEC_GetPowerupImage", "ZEC_ApplyColors"
    };
    uint32_t iat[6];
    for (int i = 0; i < 6; ++i) {
        iat[i] = zc_stage_find_iat(pe, "zumaextracolor.dll", ec_names[i]);
        if (!iat[i]) {
            zc_st_err(err, err_sz, "Missing zumaextracolor.dll IAT slots");
            return false;
        }
    }

    uint32_t ext_tgt = 0;
    DWORD ext_off = zc_pe_va_to_offset(pe, sites->ec_extract_site);
    if (ext_off == (DWORD)-1 || pe->data[ext_off] != 0x50 ||
        !va_call_target(pe, sites->ec_extract_site + 1u, &ext_tgt) ||
        ext_tgt != sites->ec_vanilla_extract) {
        zc_st_err(err, err_sz, "ExtraColor extraction site validation failed");
        return false;
    }

    for (int i = 0; i < 8; ++i) {
        uint32_t call_va = sites->ec_img_sites[i].va + sites->ec_img_sites[i].len - 5u;
        uint32_t tgt = 0;
        if (!va_call_target(pe, call_va, &tgt) || tgt != sites->ec_get_image) {
            zc_st_err(err, err_sz, "ExtraColor image lookup site validation failed");
            return false;
        }
    }

    static const uint8_t sent_pat[7] = { 0xC7, 0x40, 0x38, 0x04, 0x00, 0x00, 0x00 };
    static const uint8_t sent_new[7] = { 0xC7, 0x40, 0x38, 0x00, 0x00, 0x00, 0x00 };
    static const uint8_t loop_pat_vc70[18] = {
        0x85, 0xC0, 0x7E, 0x0E, 0x81, 0xC7, 0xE4, 0x00, 0x00,
        0x00, 0x89, 0x37, 0x83, 0xC7, 0x7C, 0x48, 0x75, 0xF8
    };
    static const uint8_t loop_pat_vc80[27] = {
        0x85, 0xC0, 0x7E, 0x17, 0x81, 0xC7, 0xE4, 0x00, 0x00,
        0x00, 0x8D, 0xA4, 0x24, 0x00, 0x00, 0x00, 0x00, 0x89,
        0x17, 0x83, 0xC7, 0x7C, 0x83, 0xE8, 0x01, 0x75, 0xF6
    };
    size_t ec_loop_len = sites->ec_loop_len ? sites->ec_loop_len : (sites->is_vc80 ? 27u : 18u);
    size_t ec_mode_len = sites->ec_mode_len ? sites->ec_mode_len : (sites->is_vc80 ? 7u : 6u);
    const uint8_t *loop_expect = sites->is_vc80 ? loop_pat_vc80 : loop_pat_vc70;
    size_t loop_expect_len = sites->is_vc80 ? sizeof(loop_pat_vc80) : sizeof(loop_pat_vc70);
    if (sites->ec_sentinel_off + 7 > pe->size ||
        memcmp(pe->data + sites->ec_sentinel_off, sent_pat, 7) != 0 ||
        ec_loop_len != loop_expect_len ||
        sites->ec_loop_off + loop_expect_len > pe->size ||
        memcmp(pe->data + sites->ec_loop_off, loop_expect, loop_expect_len) != 0) {
        zc_st_err(err, err_sz, "ExtraColor sentinel or colors loop validation failed");
        return false;
    }

    const uint32_t cave_off_rel = 0x1000u;
    const uint32_t nslots_bytes = 12u * 4u;
    const uint32_t block_bytes = 46u * 4u;
    const uint32_t cave_len = block_bytes + 4u * nslots_bytes + 6u * nslots_bytes + 4u + 6u * nslots_bytes;
    DWORD cave_foff = zdata->PointerToRawData + cave_off_rel;
    if ((size_t)cave_foff + cave_len > pe->size) {
        zc_st_err(err, err_sz, ".zdata cave out of bounds");
        return false;
    }
    for (uint32_t i = 0; i < cave_len; ++i) {
        if (pe->data[cave_foff + i] != 0) {
            zc_st_err(err, err_sz, ".zdata cave not empty");
            return false;
        }
    }

    uint32_t base = (uint32_t)pe->image_base;
    uint32_t cur_va = base + zdata->VirtualAddress + cave_off_rel;
    uint32_t va_block = cur_va; cur_va += block_bytes;
    uint32_t va_pal[4];
    for (int p = 0; p < 4; ++p) { va_pal[p] = cur_va; cur_va += nslots_bytes; }
    uint32_t va_arr[6];
    for (int k = 0; k < 6; ++k) { va_arr[k] = cur_va; cur_va += nslots_bytes; }
    uint32_t va_flag = cur_va; cur_va += 4u;
    uint32_t va_particle_balls = cur_va; cur_va += nslots_bytes;
    uint32_t va_powerup_rot = cur_va; cur_va += 4u * nslots_bytes;
    uint32_t va_bomblight_rot = cur_va; cur_va += nslots_bytes;

    /* Populate ZecBlock */
    uint8_t *blk = pe->data + cave_foff;
    wr_u32_le(blk + 0, 0x4243455Au);
    wr_u32_le(blk + 4, 1u);
    for (int k = 0; k < 6; ++k) wr_u32_le(blk + 8 + (size_t)k * 4, va_arr[k]);
    for (int k = 0; k < 6; ++k) {
        for (int c = 0; c < 6; ++c) {
            wr_u32_le(blk + 32 + ((size_t)k * 6 + (size_t)c) * 4, sites->ec_vanilla_globals[k][c]);
        }
    }
    wr_u32_le(blk + 176, va_flag);
    wr_u32_le(blk + 180, sites->ec_get_image);

    static const uint32_t pals[4][12] = {
        { 0x001980ff, 0x00ffff00, 0x00ff0000, 0x0000ff00, 0x00ff00ff, 0x00ffffff,
          0x00ff8000, 0x00002080, 0x0000ffff, 0x00202020, 0x00fff0be, 0x00804010 },
        { 0x0080ffff, 0x00ffff40, 0x00ffaaaa, 0x0080ff80, 0x00ff80ff, 0x00ffffff,
          0x00ffc080, 0x004060c0, 0x0080ffff, 0x00606060, 0x00fffae0, 0x00d09050 },
        { 0x00231679, 0x0060510a, 0x00a00f14, 0x00204422, 0x00561643, 0x00381b22,
          0x00804000, 0x00101040, 0x00006060, 0x00181818, 0x00605030, 0x00381b10 },
        { 0x002d8bff, 0x00ffff00, 0x00ff0000, 0x0000ff00, 0x00ff00ff, 0x00ffffff,
          0x00ffa500, 0x00002080, 0x0000ffff, 0x00303030, 0x00fff0be, 0x00904818 },
    };
    for (int p = 0; p < 4; ++p) {
        DWORD po = zc_pe_va_to_offset(pe, va_pal[p]);
        memcpy(pe->data + po, pals[p], nslots_bytes);
    }

    uint8_t mode_orig[8];
    memset(mode_orig, 0, sizeof(mode_orig));
    if (sites->ec_mode_off + ec_mode_len > pe->size || ec_mode_len > sizeof(mode_orig)) {
        zc_st_err(err, err_sz, "ExtraColor mode test slice invalid");
        return false;
    }
    memcpy(mode_orig, pe->data + sites->ec_mode_off, ec_mode_len);

    /* Build .zcol pure RX code */
    zc_asm_t a;
    zc_asm_init(&a, zc_st_next_sec_va(pe));
    uint32_t va_ball, va_bomb, va_light, va_powerup, va_extract;

    va_ball = zc_asm_va(&a);
    emit_ec_getter(&a, va_arr[0], sites->ec_vanilla_globals[0][0]);
    zc_asm_pad16(&a, 0xCC);

    va_bomb = zc_asm_va(&a);
    emit_ec_getter(&a, va_arr[4], sites->ec_vanilla_globals[4][0]);
    zc_asm_pad16(&a, 0xCC);

    va_light = zc_asm_va(&a);
    emit_ec_getter(&a, va_arr[5], sites->ec_vanilla_globals[5][0]);
    zc_asm_pad16(&a, 0xCC);

    va_powerup = zc_asm_va(&a);
    {
        static const uint8_t p_head[] = {
            0x8B, 0x44, 0x24, 0x04, 0x85, 0xC0, 0x79, 0x02,
            0x31, 0xC0, 0x83, 0xF8, 0x0B, 0x7E, 0x05, 0xB8,
            0x0B, 0x00, 0x00, 0x00
        };
        zc_asm_bytes(&a, p_head, sizeof(p_head));
        const uint8_t p_delta = sites->is_vc80 ? 0x0Du : 0x00u;
        zc_asm_u8(&a, 0x83); zc_asm_u8(&a, 0xF9); zc_asm_u8(&a, (uint8_t)(0x56 + p_delta));
        size_t j_acc = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, 0x83); zc_asm_u8(&a, 0xF9); zc_asm_u8(&a, (uint8_t)(0x5C + p_delta));
        size_t j_bkw = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, 0x83); zc_asm_u8(&a, 0xF9); zc_asm_u8(&a, (uint8_t)(0x62 + p_delta));
        size_t j_slw = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u16(&a, 0xC801); zc_asm_u8(&a, 0x50);
        zc_asm_call(&a, sites->ec_get_image);
        static const uint8_t f_tail[] = { 0x83, 0xC4, 0x04, 0xC3 };
        zc_asm_bytes(&a, f_tail, sizeof(f_tail));

        size_t p_j[3] = { j_acc, j_bkw, j_slw };
        for (int idx = 0; idx < 3; ++idx) {
            zc_asm_patch_j8(&a, p_j[idx]);
            static const uint8_t g1[] = { 0x8B, 0x04, 0x85 };
            zc_asm_bytes(&a, g1, sizeof(g1));
            zc_asm_u32(&a, va_arr[idx + 1]);
            static const uint8_t g2[] = { 0x85, 0xC0, 0x75, 0x05, 0xA1 };
            zc_asm_bytes(&a, g2, sizeof(g2));
            zc_asm_u32(&a, sites->ec_vanilla_globals[idx + 1][0]);
            zc_asm_u8(&a, 0xC3);
        }
        zc_asm_pad16(&a, 0xCC);
    }

    va_extract = zc_asm_va(&a);
    {
        static const uint8_t ff[] = { 0xFF, 0x74, 0x24, 0x04 };
        zc_asm_bytes(&a, ff, sizeof(ff));
        zc_asm_call(&a, sites->ec_vanilla_extract);
        static const uint8_t st[] = { 0x83, 0xC4, 0x04, 0x50 };
        zc_asm_bytes(&a, st, sizeof(st));
        for (int k = 0; k < 6; ++k) {
            for (int c = 0; c < 6; ++c) {
                zc_asm_u16(&a, 0x158B); zc_asm_u32(&a, sites->ec_vanilla_globals[k][c]);
                zc_asm_u16(&a, 0x1589); zc_asm_u32(&a, va_arr[k] + (uint32_t)c * 4u);
            }
            for (int c = 6; c < 12; ++c) {
                zc_asm_u16(&a, 0x158B); zc_asm_u32(&a, va_arr[k]);
                zc_asm_u16(&a, 0x1589); zc_asm_u32(&a, va_arr[k] + (uint32_t)c * 4u);
            }
        }
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[0]); zc_asm_u8(&a, 0x00);
        size_t j_skip = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, 0x68); zc_asm_u32(&a, va_block);
        static const uint8_t p_arg1[] = { 0xFF, 0x74, 0x24, 0x0C, 0xFF, 0x15 };
        zc_asm_bytes(&a, p_arg1, sizeof(p_arg1));
        zc_asm_u32(&a, iat[0]);
        static const uint8_t c_end[] = { 0x83, 0xC4, 0x08 };
        zc_asm_bytes(&a, c_end, sizeof(c_end));
        zc_asm_patch_j8(&a, j_skip);
        zc_asm_u8(&a, 0x58);
        zc_asm_u8(&a, 0xC3);
        zc_asm_pad16(&a, 0xCC);
    }

    uint32_t va_mode = zc_asm_va(&a);
    if (!sites->is_vc80) {
        zc_asm_bytes(&a, mode_orig, 6);
        zc_asm_u8(&a, 0xA3); zc_asm_u32(&a, va_flag);
        zc_asm_u8(&a, 0xC3);
    } else {
        /* mode_orig = 83 BE <disp32> 00 (cmp dword ptr [esi+0x1AC], 0) */
        zc_asm_u16(&a, 0x868B); zc_asm_bytes(&a, mode_orig + 2, 4); /* mov eax, [esi+0x1AC] */
        zc_asm_u8(&a, 0xA3); zc_asm_u32(&a, va_flag);
        zc_asm_u16(&a, 0xC085); /* test eax, eax (preserve ZF for following mov+je) */
        zc_asm_u8(&a, 0xC3);
    }
    zc_asm_pad16(&a, 0xCC);

    uint32_t va_colors = zc_asm_va(&a);
    uint32_t loop_back_va = sites->ec_loop_va + (uint32_t)ec_loop_len;
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[5]); zc_asm_u8(&a, 0x00);
        size_t j_van = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u16(&a, 0x9C60);
        zc_asm_u16(&a, 0x35FF); zc_asm_u32(&a, va_flag);
        zc_asm_u16(&a, 0x5750);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat[5]);
        static const uint8_t ap[] = { 0x83, 0xC4, 0x0C, 0x9D, 0x61 };
        zc_asm_bytes(&a, ap, sizeof(ap));
        zc_asm_jmp(&a, loop_back_va);

        zc_asm_patch_j8(&a, j_van);
        zc_asm_u16(&a, 0xC085);
        zc_asm_jcc32(&a, ZC_CC_LE, loop_back_va);
        static const uint8_t xml_chk[] = { 0x8B, 0x8F, 0xE4, 0x00, 0x00, 0x00, 0x85, 0xC9 };
        zc_asm_bytes(&a, xml_chk, sizeof(xml_chk));
        size_t jz_reg = zc_asm_j8_ph(&a, 0x74);
        if (!sites->is_vc80) {
            static const uint8_t clamp_c[] = { 0x89, 0xCE, 0x83, 0xFE, 0x06 };
            zc_asm_bytes(&a, clamp_c, sizeof(clamp_c));
            size_t jle_clamp = zc_asm_j8_ph(&a, 0x7E);
            static const uint8_t mov_esi6[] = { 0xBE, 0x06, 0x00, 0x00, 0x00 };
            zc_asm_bytes(&a, mov_esi6, sizeof(mov_esi6));
            zc_asm_patch_j8(&a, jle_clamp);
        } else {
            static const uint8_t clamp_d[] = { 0x89, 0xCA, 0x83, 0xFA, 0x06 };
            zc_asm_bytes(&a, clamp_d, sizeof(clamp_d));
            size_t jle_clamp = zc_asm_j8_ph(&a, 0x7E);
            static const uint8_t mov_edx6[] = { 0xBA, 0x06, 0x00, 0x00, 0x00 };
            zc_asm_bytes(&a, mov_edx6, sizeof(mov_edx6));
            zc_asm_patch_j8(&a, jle_clamp);
        }
        zc_asm_patch_j8(&a, jz_reg);
        static const uint8_t add_e4[] = { 0x81, 0xC7, 0xE4, 0x00, 0x00, 0x00 };
        zc_asm_bytes(&a, add_e4, sizeof(add_e4));
        size_t ltop = a.len;
        if (!sites->is_vc80) {
            static const uint8_t lbody[] = { 0x89, 0x37, 0x83, 0xC7, 0x7C, 0x48 };
            zc_asm_bytes(&a, lbody, sizeof(lbody));
        } else {
            static const uint8_t lbody_vc80[] = { 0x89, 0x17, 0x83, 0xC7, 0x7C, 0x83, 0xE8, 0x01 };
            zc_asm_bytes(&a, lbody_vc80, sizeof(lbody_vc80));
        }
        size_t jnz_top = zc_asm_j8_ph(&a, 0x75);
        zc_asm_patch_j8_to(&a, jnz_top, ltop);
        zc_asm_jmp(&a, loop_back_va);
        zc_asm_pad16(&a, 0xCC);
    }

    if (a.oom || a.overflow ||
        !zc_pe_add_section(pe, ".zcol", a.buf, a.len, 0x60000020, 0)) {
        zc_asm_free(&a);
        zc_st_err(err, err_sz, "Failed to add .zcol section");
        return false;
    }
    zc_asm_free(&a);

    /* Apply ExtraColor hooks into .text */
    zc_stage_patch_call(pe, sites->ec_extract_site + 1u, va_extract, 5);
    uint32_t kind_vas[4] = { va_ball, va_bomb, va_light, va_powerup };
    for (int i = 0; i < 8; ++i) {
        const zc_ec_img_site_t *s = &sites->ec_img_sites[i];
        DWORD off = zc_pe_va_to_offset(pe, s->va);
        uint8_t buf[16];
        memset(buf, 0x90, s->len);
        memcpy(buf, s->prefix, s->prefix_len);
        buf[s->prefix_len] = 0xE8;
        wr_i32_le(buf + s->prefix_len + 1,
                  (int32_t)(kind_vas[s->kind] - (s->va + s->prefix_len + 5u)));
        memcpy(pe->data + off, buf, s->len);
    }

    zc_stage_patch_call(pe, sites->ec_mode_va, va_mode, ec_mode_len);
    zc_stage_patch_jmp(pe, sites->ec_loop_va, va_colors, ec_loop_len);
    memcpy(pe->data + sites->ec_sentinel_off, sent_new, 7);

    /* Repoint 4 palettes across .text */
    text = zc_pe_find_section(pe, ".text");
    DWORD t_lo = text->PointerToRawData;
    DWORD t_hi = t_lo + text->SizeOfRawData;
    for (int p = 0; p < 4; ++p) {
        for (DWORD off = t_lo; off + 4 <= t_hi; ) {
            if (rd_u32_le(pe->data + off) == sites->ec_old_pal[p]) {
                wr_u32_le(pe->data + off, va_pal[p]);
                off += 4;
            } else {
                off++;
            }
        }
    }

    /* Restore DIV6 if DIV11 or DIV12 was baked */
    static const uint8_t div6[13]  = { 0xB8, 0xAB, 0xAA, 0xAA, 0x2A, 0xF7, 0xEA, 0x8B, 0xC2, 0xC1, 0xE8, 0x1F, 0x03 };
    (void)div6;
    static const uint8_t div6_full[14]  = { 0xB8, 0xAB, 0xAA, 0xAA, 0x2A, 0xF7, 0xEA, 0x8B, 0xC2, 0xC1, 0xE8, 0x1F, 0x03, 0xD0 };
    static const uint8_t div11_full[14] = { 0x8B, 0xC2, 0x99, 0x51, 0x6A, 0x0B, 0x59, 0xF7, 0xF9, 0x59, 0x8B, 0xD0, 0x90, 0x90 };
    static const uint8_t div12_full[14] = { 0x8B, 0xC2, 0x99, 0x51, 0x6A, 0x0C, 0x59, 0xF7, 0xF9, 0x59, 0x8B, 0xD0, 0x90, 0x90 };
    for (DWORD off = t_lo; off + 14 <= t_hi; ++off) {
        if (memcmp(pe->data + off, div11_full, 14) == 0 ||
            memcmp(pe->data + off, div12_full, 14) == 0) {
            memcpy(pe->data + off, div6_full, 14);
            break;
        }
    }

    /* 2D rotation caches & cleanup loop stride updates */
    for (int i = 0; i < 3; ++i) {
        wr_u32_le(pe->data + zc_pe_va_to_offset(pe, sites->ec_part_ref_vas[i]), va_particle_balls);
        wr_u32_le(pe->data + zc_pe_va_to_offset(pe, sites->ec_purot_ref_vas[i]), va_powerup_rot);
        wr_u32_le(pe->data + zc_pe_va_to_offset(pe, sites->ec_blrot_ref_vas[i]), va_bomblight_rot);
    }
    if (sites->ec_purot_has_push_edi || !sites->is_vc80) {
        static const uint8_t purot_stride[7] = { 0x6B, 0xC0, 0x0C, 0x57, 0x8D, 0x3C, 0x01 };
        memcpy(pe->data + zc_pe_va_to_offset(pe, sites->ec_purot_stride_va), purot_stride, 7);
    } else {
        static const uint8_t purot_stride_vc80[6] = { 0x6B, 0xC0, 0x0C, 0x8D, 0x3C, 0x01 };
        memcpy(pe->data + zc_pe_va_to_offset(pe, sites->ec_purot_stride_va), purot_stride_vc80, 6);
    }

    for (int i = 0; i < 2; ++i) {
        wr_u32_le(pe->data + zc_pe_va_to_offset(pe, sites->ec_clean_part_vas[i]), va_particle_balls);
        wr_u32_le(pe->data + zc_pe_va_to_offset(pe, sites->ec_clean_blrot_vas[i]), va_bomblight_rot);
    }
    wr_u32_le(pe->data + zc_pe_va_to_offset(pe, sites->ec_clean_purot_va), va_powerup_rot);
    pe->data[zc_pe_va_to_offset(pe, sites->ec_clean_stride_byte_va)] = 0x30;
    pe->data[zc_pe_va_to_offset(pe, sites->ec_clean_cmp_byte_va)] = 0x30;

    IMAGE_SECTION_HEADER *rdata = zc_pe_find_section(pe, ".rdata");
    if (rdata) rdata->Characteristics &= ~IMAGE_SCN_MEM_WRITE;

    if (logger) logger("  [OK] .zcol applied (11 ball colors + dynamic caches)");
    return true;
}

/* ---- Stage 3: Image Hierarchy (PNG->JPG->GIF) & Animated WebP Hook (.anim) ---- */

static bool zc_stage_image_hierarchy(
    zc_pe_t *pe,
    const zc_resolved_sites_t *sites,
    zc_upx_log_fn logger,
    char *err,
    size_t err_sz
) {
    if (!sites->has_img_hier) {
        zc_st_err(err, err_sz, "Image hierarchy sites not resolved");
        return false;
    }

    DWORD o_jpg_p1 = zc_pe_va_to_offset(pe, sites->img_jpg_p1_va);
    DWORD o_jpg_p2 = zc_pe_va_to_offset(pe, sites->img_jpg_p2_va);
    DWORD o_jpg_c  = zc_pe_va_to_offset(pe, sites->img_jpg_call_va);
    DWORD o_png_p1 = zc_pe_va_to_offset(pe, sites->img_png_p1_va);
    DWORD o_png_p2 = zc_pe_va_to_offset(pe, sites->img_png_p2_va);
    DWORD o_png_c  = zc_pe_va_to_offset(pe, sites->img_png_call_va);
    if (o_jpg_p1 == (DWORD)-1 || o_jpg_p2 == (DWORD)-1 || o_jpg_c == (DWORD)-1 ||
        o_png_p1 == (DWORD)-1 || o_png_p2 == (DWORD)-1 || o_png_c == (DWORD)-1) {
        zc_st_err(err, err_sz, "Image hierarchy VA->offset translation failed");
        return false;
    }

    if (pe->data[o_jpg_c] != 0xE8 || pe->data[o_png_c] != 0xE8) {
        zc_st_err(err, err_sz, "Image hierarchy call opcode mismatch");
        return false;
    }

    uint32_t va_str1 = rd_u32_le(pe->data + o_jpg_p1);
    DWORD off_str1 = zc_pe_va_to_offset(pe, va_str1);
    if (off_str1 != (DWORD)-1 && (size_t)off_str1 + 4 <= pe->size &&
        (pe->data[off_str1 + 1] == 'p' || pe->data[off_str1 + 1] == 'P')) {
        return true; /* Already swapped (.png -> .jpg -> .gif) */
    }

    uint32_t va_jpg_1 = rd_u32_le(pe->data + o_jpg_p1);
    uint32_t va_jpg_2 = rd_u32_le(pe->data + o_jpg_p2);
    uint32_t va_png_1 = rd_u32_le(pe->data + o_png_p1);
    uint32_t va_png_2 = rd_u32_le(pe->data + o_png_p2);

    uint32_t target_jpg = sites->img_jpg_call_va + 5u + (uint32_t)rd_i32_le(pe->data + o_jpg_c + 1);
    uint32_t target_png = sites->img_png_call_va + 5u + (uint32_t)rd_i32_le(pe->data + o_png_c + 1);

    wr_u32_le(pe->data + o_jpg_p1, va_png_1);
    wr_u32_le(pe->data + o_jpg_p2, va_png_2);
    wr_u32_le(pe->data + o_png_p1, va_jpg_1);
    wr_u32_le(pe->data + o_png_p2, va_jpg_2);
    wr_i32_le(pe->data + o_jpg_c + 1, (int32_t)(target_png - (sites->img_jpg_call_va + 5u)));
    wr_i32_le(pe->data + o_png_c + 1, (int32_t)(target_jpg - (sites->img_png_call_va + 5u)));

    if (logger) logger("  [OK] ImageLib::GetImage hierarchy swapped -> .png -> .jpg -> .gif");
    return true;
}

bool zc_stage_anim_hook(
    zc_pe_t *pe,
    const zc_resolved_sites_t *sites,
    zc_upx_log_fn logger,
    char *err,
    size_t err_sz
) {
    if (zc_pe_find_section(pe, ".anim")) return true;
    if (!sites->has_animhook) {
        zc_st_err(err, err_sz, "AnimHook sites not resolved");
        return false;
    }

    uint32_t iat_loadimg = zc_stage_find_iat(pe, "zumawebploader.dll", "ZWL_LoadImage");
    uint32_t iat_predraw = zc_stage_find_iat(pe, "zumawebpplayer.dll", "ZWP_PreDraw");
    uint32_t iat_sprite  = zc_stage_find_iat(pe, "zumawebpplayer.dll", "ZWP_AnimateSprites");
    if (!iat_predraw || !iat_loadimg) {
        zc_st_err(err, err_sz, "Missing zumawebploader.dll / zumawebpplayer.dll IAT slots");
        return false;
    }

    static const uint8_t hook_expect[11] = { 0x8B, 0x47, 0x4C, 0x6A, 0x00, 0x6A, 0x00, 0x50, 0x8B, 0xCE, 0xE8 };
    static const uint8_t bits_expect[3] = { 0x56, 0x8B, 0xF1 };
    DWORD hook_off = zc_pe_va_to_offset(pe, sites->anim_hook_va);
    DWORD bits_off = zc_pe_va_to_offset(pe, sites->anim_bits_va);
    if (hook_off == (DWORD)-1 || (size_t)hook_off + 11 > pe->size ||
        bits_off == (DWORD)-1 || (size_t)bits_off + 3 > pe->size ||
        memcmp(pe->data + hook_off, hook_expect, 11) != 0 ||
        memcmp(pe->data + bits_off, bits_expect, 3) != 0) {
        zc_st_err(err, err_sz, "AnimHook byte check failed");
        return false;
    }

    uint32_t call_offs[64], call_vas[64];
    size_t call_cnt = 0;
    uint32_t base = (uint32_t)pe->image_base;
    for (WORD s = 0; s < pe->num_sections; ++s) {
        const IMAGE_SECTION_HEADER *sec = &pe->sections[s];
        if (!(sec->Characteristics & IMAGE_SCN_CNT_CODE) || !sec->SizeOfRawData) continue;
        uint32_t n = (sec->Misc.VirtualSize && sec->Misc.VirtualSize < sec->SizeOfRawData)
                         ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        for (uint32_t i = 0; i + 5 <= n; ++i) {
            if (pe->data[sec->PointerToRawData + i] == 0xE8) {
                uint32_t va = base + sec->VirtualAddress + i;
                int32_t rel = rd_i32_le(pe->data + sec->PointerToRawData + i + 1);
                if (va + 5u + (uint32_t)rel == sites->anim_loadimg_va && call_cnt < 64) {
                    call_offs[call_cnt] = sec->PointerToRawData + i;
                    call_vas[call_cnt] = va;
                    call_cnt++;
                }
            }
        }
    }
    if (call_cnt == 0) {
        zc_st_err(err, err_sz, "No GetImage call sites found for AnimHook");
        return false;
    }

    zc_asm_t a;
    zc_asm_init(&a, zc_st_next_sec_va(pe));

    uint32_t va_cave = zc_asm_va(&a);
    {
        static const uint8_t b1[] = { 0x60, 0x9C, 0x8B, 0x47, 0x4C, 0x50, 0x57, 0xA1 };
        zc_asm_bytes(&a, b1, sizeof(b1));
        zc_asm_u32(&a, iat_predraw);
        static const uint8_t b2[] = { 0x85, 0xC0, 0x74, 0x02, 0xFF, 0xD0, 0x83, 0xC4, 0x08 };
        zc_asm_bytes(&a, b2, sizeof(b2));
        if (iat_sprite) {
            zc_asm_u16(&a, 0xA157);
            zc_asm_u32(&a, iat_sprite);
            static const uint8_t b3[] = { 0x85, 0xC0, 0x74, 0x02, 0xFF, 0xD0, 0x83, 0xC4, 0x04 };
            zc_asm_bytes(&a, b3, sizeof(b3));
        }
        static const uint8_t b4[] = { 0x9D, 0x61, 0x8B, 0x47, 0x4C, 0x6A, 0x00 };
        zc_asm_bytes(&a, b4, sizeof(b4));
        zc_asm_jmp(&a, sites->anim_hook_va + 5u);
        zc_asm_pad16(&a, 0xCC);
    }

    uint32_t va_cave2 = zc_asm_va(&a);
    {
        zc_asm_u8(&a, 0xA1); zc_asm_u32(&a, iat_loadimg);
        zc_asm_u16(&a, 0xC085);
        size_t jz_orig = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t b[] = {
            0xFF, 0x74, 0x24, 0x08, 0xFF, 0x74, 0x24, 0x08,
            0xFF, 0xD0, 0x83, 0xC4, 0x08, 0x85, 0xC0, 0x75, 0x05
        };
        zc_asm_bytes(&a, b, sizeof(b));
        zc_asm_patch_j8(&a, jz_orig);
        zc_asm_jmp(&a, sites->anim_loadimg_va);
        zc_asm_u8(&a, 0xC3);
    }

    if (a.oom || a.overflow ||
        !zc_pe_add_section(pe, ".anim", a.buf, a.len, 0x60000020, 0)) {
        zc_asm_free(&a);
        zc_st_err(err, err_sz, "Failed to add .anim section");
        return false;
    }
    zc_asm_free(&a);

    zc_stage_patch_jmp(pe, sites->anim_hook_va, va_cave, 5);
    for (size_t i = 0; i < call_cnt; ++i) {
        wr_i32_le(pe->data + call_offs[i] + 1, (int32_t)(va_cave2 - (call_vas[i] + 5u)));
    }
    if (logger) logger("  [OK] .anim hook installed");
    return true;
}

/* ---- Stage 4: ExtraPath Stage 1 (.zep, 39 sites) ---- */

bool zc_stage_extrapath(
    zc_pe_t *pe,
    const zc_resolved_sites_t *sites,
    zc_upx_log_fn logger,
    char *err,
    size_t err_sz
) {
    if (zc_pe_find_section(pe, ".zep")) return true;

    uint32_t new_va = zc_st_next_sec_va(pe);
    zc_asm_t a;
    zc_asm_init(&a, new_va);
    {
        zc_asm_u8(&a, 0x60);
        zc_asm_u16(&a, 0x286A); zc_asm_call(&a, sites->stage1_opnew);
        static const uint8_t s1[] = { 0x83, 0xC4, 0x04, 0x89, 0xC7, 0x6A, 0x28 };
        zc_asm_bytes(&a, s1, sizeof(s1));
        zc_asm_call(&a, sites->stage1_opnew);
        static const uint8_t s2[] = { 0x83, 0xC4, 0x04, 0x89, 0xC3, 0x31, 0xC0 };
        zc_asm_bytes(&a, s2, sizeof(s2));
        for (uint8_t d = 0x0C; d < 0x28; d += 4) {
            zc_asm_u8(&a, 0x89); zc_asm_u8(&a, 0x47); zc_asm_u8(&a, d);
        }
        for (uint8_t d = 0x0C; d < 0x28; d += 4) {
            zc_asm_u8(&a, 0x89); zc_asm_u8(&a, 0x43); zc_asm_u8(&a, d);
        }
        if (sites->is_vc80) {
            static const uint8_t s3_vc80[] = {
                0x8B, 0x86, 0x8C, 0x00, 0x00, 0x00, 0x89, 0x07,
                0x8B, 0x86, 0x90, 0x00, 0x00, 0x00, 0x89, 0x47, 0x04,
                0x8B, 0x86, 0x94, 0x00, 0x00, 0x00, 0x89, 0x47, 0x08,
                0x8B, 0x86, 0x98, 0x00, 0x00, 0x00, 0x89, 0x03,
                0x8B, 0x86, 0x9C, 0x00, 0x00, 0x00, 0x89, 0x43, 0x04,
                0x8B, 0x86, 0xA0, 0x00, 0x00, 0x00, 0x89, 0x43, 0x08,
                0x89, 0xBE, 0x98, 0x00, 0x00, 0x00,
                0x89, 0x9E, 0x9C, 0x00, 0x00, 0x00,
                0x61, 0x68
            };
            zc_asm_bytes(&a, s3_vc80, sizeof(s3_vc80));
        } else {
            static const uint8_t s3[] = {
                0x8B, 0x46, 0x5C, 0x89, 0x07,
                0x8B, 0x46, 0x60, 0x89, 0x47, 0x04,
                0x8B, 0x46, 0x64, 0x89, 0x47, 0x08,
                0x8B, 0x46, 0x68, 0x89, 0x03,
                0x8B, 0x46, 0x6C, 0x89, 0x43, 0x04,
                0x8B, 0x46, 0x70, 0x89, 0x43, 0x08,
                0x89, 0x7E, 0x68, 0x89, 0x5E, 0x6C, 0x61, 0x68
            };
            zc_asm_bytes(&a, s3, sizeof(s3));
        }
        zc_asm_u32(&a, ZC_HOLEMGR_BUFFER_SIZE);
        zc_asm_jmp(&a, sites->stage1_ctor_hook + 5u);
    }

    if (a.oom || !zc_pe_add_section(pe, ".zep", a.buf, a.len, 0x60000020, 0)) {
        zc_asm_free(&a);
        zc_st_err(err, err_sz, "Failed to add .zep section");
        return false;
    }
    zc_asm_free(&a);

    if (sites->is_vc80) {
        for (int i = 0; i < 19; ++i) {
            DWORD off_a = zc_pe_va_to_offset(pe, sites->stage1_active[i]);
            if (off_a == (DWORD)-1 || (size_t)off_a + 6 > pe->size) {
                if (err && err_sz) snprintf(err, err_sz, "VC80 STAGE1_ACTIVE[%d] outside PE bounds", i);
                return false;
            }
            const uint8_t *orig = pe->data + off_a;
            if (orig[0] != 0x8D || ((orig[1] & 0xC7) != 0x86 && (orig[1] & 0xC7) != 0x83) ||
                rd_u32_le(orig + 2) != 0x8Cu) {
                if (err && err_sz) snprintf(err, err_sz, "VC80 STAGE1_ACTIVE[%d] byte check mismatch at 0x%08X", i, sites->stage1_active[i]);
                return false;
            }
            uint8_t nw[6] = { 0x8B, orig[1], 0x98, 0x00, 0x00, 0x00 };
            if (!zc_stage_write_site(pe, "STAGE1_ACTIVE", sites->stage1_active[i],
                                     orig, 6, nw, 6, err, err_sz)) return false;
        }
        for (int i = 0; i < 3; ++i) {
            DWORD off_s = zc_pe_va_to_offset(pe, sites->stage1_staging[i]);
            if (off_s == (DWORD)-1 || (size_t)off_s + 6 > pe->size) {
                if (err && err_sz) snprintf(err, err_sz, "VC80 STAGE1_STAGING[%d] outside PE bounds", i);
                return false;
            }
            const uint8_t *orig = pe->data + off_s;
            if (orig[0] != 0x8D || (orig[1] & 0xC7) != 0x86 || rd_u32_le(orig + 2) != 0x98u) {
                if (err && err_sz) snprintf(err, err_sz, "VC80 STAGE1_STAGING[%d] byte check mismatch at 0x%08X", i, sites->stage1_staging[i]);
                return false;
            }
            uint8_t nw[6] = { 0x8B, orig[1], 0x9C, 0x00, 0x00, 0x00 };
            if (!zc_stage_write_site(pe, "STAGE1_STAGING", sites->stage1_staging[i],
                                     orig, 6, nw, 6, err, err_sz)) return false;
        }
    } else {
        static const uint8_t active_orig[19][3] = {
            {0x8D,0x56,0x5C}, {0x8D,0x5E,0x5C}, {0x8D,0x7E,0x5C}, {0x8D,0x5E,0x5C},
            {0x8D,0x4E,0x5C}, {0x8D,0x56,0x5C}, {0x8D,0x5E,0x5C}, {0x8D,0x46,0x5C},
            {0x8D,0x46,0x5C}, {0x8D,0x46,0x5C}, {0x8D,0x5E,0x5C}, {0x8D,0x7E,0x5C},
            {0x8D,0x5E,0x5C}, {0x8D,0x7B,0x5C}, {0x83,0xC3,0x5C}, {0x8D,0x4B,0x5C},
            {0x8D,0x56,0x5C}, {0x8D,0x7E,0x5C}, {0x8D,0x5E,0x5C}
        };
        for (int i = 0; i < 19; ++i) {
            uint8_t nw[3];
            if (active_orig[i][0] == 0x8D) {
                nw[0] = 0x8B; nw[1] = active_orig[i][1]; nw[2] = 0x68;
            } else {
                nw[0] = 0x8B; nw[1] = 0x5B; nw[2] = 0x68;
            }
            if (!zc_stage_write_site(pe, "STAGE1_ACTIVE", sites->stage1_active[i],
                                     active_orig[i], 3, nw, 3, err, err_sz)) return false;
        }

        static const uint8_t stg_orig[3][3] = {
            {0x8D,0x7E,0x68}, {0x8D,0x46,0x68}, {0x8D,0x5E,0x68}
        };
        for (int i = 0; i < 3; ++i) {
            uint8_t nw[3] = { 0x8B, stg_orig[i][1], 0x6C };
            if (!zc_stage_write_site(pe, "STAGE1_STAGING", sites->stage1_staging[i],
                                     stg_orig[i], 3, nw, 3, err, err_sz)) return false;
        }
    }

    static const uint8_t dtor_exp[2] = { 0x8B, 0x0F };
    static const uint8_t dtor_new[2] = { 0x33, 0xC9 };
    if (!zc_stage_write_site(pe, "STAGE1_DTOR", sites->stage1_dtor_va, dtor_exp, 2, dtor_new, 2, err, err_sz)) return false;

    uint8_t alloc_exp[5] = { 0x68, 0x2C, 0x01, 0x00, 0x00 };
    uint8_t alloc_new[5] = { 0x68, 0, 0, 0, 0 };
    wr_u32_le(alloc_new + 1, ZC_HOLEMGR_BUFFER_SIZE);
    if (!zc_stage_write_site(pe, "HOLEMGR_ALLOC", sites->stage1_holemgr_alloc, alloc_exp, 5, alloc_new, 5, err, err_sz) ||
        !zc_stage_write_site(pe, "HOLEMGR_CREDS", sites->stage1_holemgr_credits_alloc, alloc_exp, 5, alloc_new, 5, err, err_sz)) {
        return false;
    }

    uint8_t eh_exp[2] = { 0x6A, 0x03 };
    uint8_t eh_new[2] = { 0x6A, ZC_HOLEMGR_MAX_HOLES };
    if (!zc_stage_write_site(pe, "HOLEMGR_EH_CTOR", sites->stage1_holemgr_eh_ctor, eh_exp, 2, eh_new, 2, err, err_sz) ||
        !zc_stage_write_site(pe, "HOLEMGR_EH_DTOR", sites->stage1_holemgr_eh_dtor, eh_exp, 2, eh_new, 2, err, err_sz)) {
        return false;
    }

    static const uint8_t e3s1_e[6] = { 0x8B,0x4E,0x04,0x8B,0x0C,0x0B };
    static const uint8_t e3s2_e[6] = { 0x8B,0x56,0x04,0x8B,0x0C,0x13 };
    static const uint8_t e3s_n[6]  = { 0x8B,0x0C,0xBB,0x90,0x90,0x90 };
    static const uint8_t e3s3_e[3] = { 0x83,0xC3,0x04 };
    static const uint8_t nop3[3]   = { 0x90,0x90,0x90 };

    if (sites->is_vc80) {
        static const uint8_t e1i_e[10] = { 0xC7,0x45,0x08,0x8C,0x00,0x00,0x00,0x8D,0x49,0x00 };
        static const uint8_t e1i_n[10] = { 0x8B,0x88,0x98,0x00,0x00,0x00,0x89,0x4D,0x08,0x90 };
        static const uint8_t e1_e[6]   = { 0x8B,0x4D,0x08,0x8B,0x0C,0x01 };
        static const uint8_t e1_n[6]   = { 0x8B,0x4D,0x08,0x8B,0x09,0x90 };
        static const uint8_t e2i_e[11] = { 0xC7,0x45,0xFC,0x8C,0x00,0x00,0x00,0x8D,0x64,0x24,0x00 };
        static const uint8_t e2i_n[11] = { 0x8B,0x88,0x98,0x00,0x00,0x00,0x89,0x4D,0xFC,0x90,0x90 };
        static const uint8_t e2_e[9]   = { 0x8B,0x56,0x04,0x8B,0x45,0xFC,0x8B,0x0C,0x10 };
        static const uint8_t e2_n[9]   = { 0x8B,0x45,0xFC,0x8B,0x08,0x90,0x90,0x90,0x90 };
        static const uint8_t e3b_e[15] = { 0xBB,0x8C,0x00,0x00,0x00,0xEB,0x08,0x8D,0xA4,0x24,0x00,0x00,0x00,0x00,0x90 };
        static const uint8_t e3b_n[15] = { 0x8B,0x5E,0x04,0x8B,0x9B,0x98,0x00,0x00,0x00,0x90,0x90,0x90,0x90,0x90,0x90 };
        static const uint8_t e4b_e[9]  = { 0xBB,0x8C,0x00,0x00,0x00,0x8D,0x64,0x24,0x00 };
        static const uint8_t e4b_n[9]  = { 0x8B,0x5E,0x04,0x8B,0x9B,0x98,0x00,0x00,0x00 };
        static const uint8_t e4s2_e[7] = { 0x8B,0x56,0x04,0x51,0x8B,0x0C,0x1A };
        static const uint8_t e4s2_n[7] = { 0x51,0x8B,0x0C,0xBB,0x90,0x90,0x90 };

        if (!zc_stage_write_site(pe, "EXTRA1_INIT", sites->stage1_extra1_init, e1i_e, 10, e1i_n, 10, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA1", sites->stage1_extra1, e1_e, 6, e1_n, 6, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA2_INIT", sites->stage1_extra2_init, e2i_e, 11, e2i_n, 11, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA2", sites->stage1_extra2, e2_e, 9, e2_n, 9, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA3_BASE", sites->stage1_extra3_base, e3b_e, 15, e3b_n, 15, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA3_SUB1", sites->stage1_extra3_sub[0], e3s1_e, 6, e3s_n, 6, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA3_SUB2", sites->stage1_extra3_sub[1], e3s2_e, 6, e3s_n, 6, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA3_SUB3", sites->stage1_extra3_sub[2], e3s3_e, 3, nop3, 3, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA4_BASE", sites->stage1_extra4_base, e4b_e, 9, e4b_n, 9, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA4_SUB2", sites->stage1_extra4_sub[1], e4s2_e, 7, e4s2_n, 7, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA4_SUB3", sites->stage1_extra4_sub[2], e3s3_e, 3, nop3, 3, err, err_sz)) {
            return false;
        }

        static const uint8_t swap_exp_vc80[0x90] = {
            0x8B,0x96,0x98,0x00,0x00,0x00, 0x8B,0x86,0x8C,0x00,0x00,0x00, 0x89,0x96,0x8C,0x00,0x00,0x00, 0x89,0x86,0x98,0x00,0x00,0x00,
            0x8B,0x8E,0xA8,0x00,0x00,0x00, 0x8B,0x86,0xA4,0x00,0x00,0x00, 0x89,0x8E,0xA4,0x00,0x00,0x00, 0x89,0x86,0xA8,0x00,0x00,0x00,
            0x8B,0x96,0x9C,0x00,0x00,0x00, 0x8B,0x86,0x90,0x00,0x00,0x00, 0x89,0x96,0x90,0x00,0x00,0x00, 0x89,0x86,0x9C,0x00,0x00,0x00,
            0x8B,0x8E,0xA8,0x00,0x00,0x00, 0x8B,0x86,0xA4,0x00,0x00,0x00, 0x89,0x8E,0xA4,0x00,0x00,0x00, 0x89,0x86,0xA8,0x00,0x00,0x00,
            0x8B,0x86,0x94,0x00,0x00,0x00, 0x8B,0x96,0xA0,0x00,0x00,0x00, 0x89,0x96,0x94,0x00,0x00,0x00, 0x89,0x86,0xA0,0x00,0x00,0x00,
            0x8B,0x8E,0xA8,0x00,0x00,0x00, 0x8B,0x86,0xA4,0x00,0x00,0x00, 0x89,0x8E,0xA4,0x00,0x00,0x00, 0x89,0x86,0xA8,0x00,0x00,0x00
        };
        uint8_t swap_new_vc80[0x90];
        static const uint8_t swap_hdr_vc80[] = {
            0x8B,0x96,0x9C,0x00,0x00,0x00, 0x8B,0x86,0x98,0x00,0x00,0x00, 0x89,0x96,0x98,0x00,0x00,0x00, 0x89,0x86,0x9C,0x00,0x00,0x00,
            0x8B,0x8E,0xA8,0x00,0x00,0x00, 0x8B,0x86,0xA4,0x00,0x00,0x00, 0x89,0x8E,0xA4,0x00,0x00,0x00, 0x89,0x86,0xA8,0x00,0x00,0x00,
            0x8B,0x86,0x98,0x00,0x00,0x00,
            0x8B,0x08, 0x89,0x8E,0x8C,0x00,0x00,0x00,
            0x8B,0x48,0x04, 0x89,0x8E,0x90,0x00,0x00,0x00,
            0x8B,0x48,0x08, 0x89,0x8E,0x94,0x00,0x00,0x00
        };
        memset(swap_new_vc80, 0x90, sizeof(swap_new_vc80));
        memcpy(swap_new_vc80, swap_hdr_vc80, sizeof(swap_hdr_vc80));
        if (!zc_stage_write_site(pe, "STAGE1_SWAP", sites->stage1_swap_region, swap_exp_vc80, 0x90, swap_new_vc80, 0x90, err, err_sz)) {
            return false;
        }
    } else {
        static const uint8_t e1_e[6] = { 0x8B,0x4D,0x08,0x8B,0x0C,0x01 };
        static const uint8_t e1_n[6] = { 0x8B,0x48,0x68,0x8B,0x0C,0x99 };
        static const uint8_t e2_e[9] = { 0x8B,0x56,0x04,0x8B,0x45,0xFC,0x8B,0x0C,0x10 };
        static const uint8_t e2_n[9] = { 0x8B,0x56,0x04,0x8B,0x52,0x68,0x8B,0x0C,0x9A };
        static const uint8_t e3b_e[9] = { 0xBB,0x5C,0x00,0x00,0x00,0x8D,0x64,0x24,0x00 };
        static const uint8_t e3b_n[9] = { 0x8B,0x5E,0x04,0x8B,0x5B,0x68,0x90,0x90,0x90 };
        static const uint8_t e4b_e[7]  = { 0xBF,0x5C,0x00,0x00,0x00,0x8B,0xFF };
        static const uint8_t e4b_n[7]  = { 0x8B,0x7E,0x04,0x8B,0x7F,0x68,0x90 };
        static const uint8_t e4s1_e[3] = { 0x83,0xFF,0x5C };
        static const uint8_t e4s1_n[3] = { 0x83,0xFB,0x00 };
        static const uint8_t e4s2_e[7] = { 0x8B,0x56,0x04,0x51,0x8B,0x0C,0x3A };
        static const uint8_t e4s2_n[7] = { 0x51,0x8B,0x0C,0x9F,0x90,0x90,0x90 };
        static const uint8_t e4s3_e[3] = { 0x83,0xC7,0x04 };

        if (!zc_stage_write_site(pe, "EXTRA1", sites->stage1_extra1, e1_e, 6, e1_n, 6, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA2", sites->stage1_extra2, e2_e, 9, e2_n, 9, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA3_BASE", sites->stage1_extra3_base, e3b_e, 9, e3b_n, 9, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA3_SUB1", sites->stage1_extra3_sub[0], e3s1_e, 6, e3s_n, 6, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA3_SUB2", sites->stage1_extra3_sub[1], e3s2_e, 6, e3s_n, 6, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA3_SUB3", sites->stage1_extra3_sub[2], e3s3_e, 3, nop3, 3, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA4_BASE", sites->stage1_extra4_base, e4b_e, 7, e4b_n, 7, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA4_SUB1", sites->stage1_extra4_sub[0], e4s1_e, 3, e4s1_n, 3, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA4_SUB2", sites->stage1_extra4_sub[1], e4s2_e, 7, e4s2_n, 7, err, err_sz) ||
            !zc_stage_write_site(pe, "EXTRA4_SUB3", sites->stage1_extra4_sub[2], e4s3_e, 3, nop3, 3, err, err_sz)) {
            return false;
        }

        static const uint8_t swap_exp[0x48] = {
            0x8B,0x56,0x68, 0x8B,0x46,0x5C, 0x89,0x56,0x5C, 0x89,0x46,0x68,
            0x8B,0x4E,0x78, 0x8B,0x46,0x74, 0x89,0x4E,0x74, 0x89,0x46,0x78,
            0x8B,0x56,0x6C, 0x8B,0x46,0x60, 0x89,0x56,0x60, 0x89,0x46,0x6C,
            0x8B,0x4E,0x78, 0x8B,0x46,0x74, 0x89,0x4E,0x74, 0x89,0x46,0x78,
            0x8B,0x56,0x70, 0x8B,0x46,0x64, 0x89,0x56,0x64, 0x89,0x46,0x70,
            0x8B,0x4E,0x78, 0x8B,0x46,0x74, 0x89,0x4E,0x74, 0x89,0x46,0x78
        };
        uint8_t swap_new[0x48];
        static const uint8_t swap_hdr[] = {
            0x8B,0x56,0x6C, 0x8B,0x46,0x68, 0x89,0x56,0x68, 0x89,0x46,0x6C,
            0x8B,0x4E,0x78, 0x8B,0x46,0x74, 0x89,0x4E,0x74, 0x89,0x46,0x78,
            0x8B,0x46,0x68, 0x8B,0x08, 0x89,0x4E,0x5C,
            0x8B,0x48,0x04, 0x89,0x4E,0x60,
            0x8B,0x48,0x08, 0x89,0x4E,0x64
        };
        memset(swap_new, 0x90, sizeof(swap_new));
        memcpy(swap_new, swap_hdr, sizeof(swap_hdr));
        if (!zc_stage_write_site(pe, "STAGE1_SWAP", sites->stage1_swap_region, swap_exp, 0x48, swap_new, 0x48, err, err_sz)) {
            return false;
        }
    }

    uint8_t ctor_jmp[5] = { 0xE9, 0, 0, 0, 0 };
    wr_i32_le(ctor_jmp + 1, (int32_t)(new_va - (sites->stage1_ctor_hook + 5u)));
    if (!zc_stage_write_site(pe, "STAGE1_CTOR_HOOK", sites->stage1_ctor_hook, alloc_exp, 5, ctor_jmp, 5, err, err_sz)) {
        return false;
    }

    if (logger) logger("  [OK] .zep Stage 1 applied (39 sites)");
    return true;
}

/* ---- Stage 5: ExtraPath Stage 2 (.zep2, 22 sites) ---- */

bool zc_stage_extrapath_stage2(
    zc_pe_t *pe,
    const zc_resolved_sites_t *sites,
    zc_upx_log_fn logger,
    char *err,
    size_t err_sz
) {
    if (!zc_pe_find_section(pe, ".zep")) {
        zc_st_err(err, err_sz, "Stage 2 requires .zep Stage 1 first");
        return false;
    }
    if (zc_pe_find_section(pe, ".zep2")) return true;

    static const char *zep_names[7] = {
        "ZEP_BindExtras", "ZEP_AddHole", "ZEP_SetHolePercent",
        "ZEP_SetHoleSomething", "ZEP_ExtraCount", "ZEP_GetCurveDesc",
        "ZEP_CheckHolePriority"
    };
    uint32_t iat[7];
    for (int i = 0; i < 7; ++i) {
        iat[i] = zc_stage_find_iat(pe, "zumaextracurve.dll", zep_names[i]);
        if (!iat[i]) {
            zc_st_err(err, err_sz, "Missing zumaextracurve.dll IAT slots");
            return false;
        }
    }

    uint32_t swap_tgt = 0;
    if (!va_call_target(pe, sites->stage2_swap_count, &swap_tgt) || swap_tgt != sites->count_fn) {
        zc_st_err(err, err_sz, "Stage 2 swap count hook does not target COUNT_FN");
        return false;
    }

    DWORD off_bg = zc_pe_va_to_offset(pe, sites->stage2_hole_bg_end);
    DWORD off_loop = zc_pe_va_to_offset(pe, sites->stage2_hole_draw_loop);
    DWORD off_stat = zc_pe_va_to_offset(pe, sites->stage2_static_board_draw);
    if (off_bg == (DWORD)-1 || (size_t)off_bg + 9 > pe->size ||
        off_loop == (DWORD)-1 || (size_t)off_loop + 17 > pe->size ||
        off_stat == (DWORD)-1 || (size_t)off_stat + 5 > pe->size) {
        zc_st_err(err, err_sz, "Stage 2 HoleMgr sites outside PE bounds");
        return false;
    }

    static const uint8_t bind_exp[5] = { 0x33, 0xC9, 0x89, 0x4D, 0xEC };
    static const uint8_t desc1_exp[7] = { 0x8D, 0x84, 0x01, 0xAC, 0x00, 0x00, 0x00 };
    static const uint8_t desc2_exp[7] = { 0x8D, 0x94, 0x01, 0xAC, 0x00, 0x00, 0x00 };
    static const uint8_t desc3_exp[7] = { 0x8D, 0x9C, 0x02, 0xAC, 0x00, 0x00, 0x00 };
    static const uint8_t clamp_ecx_exp[6] = { 0x8B, 0x8E, 0x8C, 0x00, 0x00, 0x00 };
    static const uint8_t clamp_eax_exp[6] = { 0x8B, 0x86, 0x8C, 0x00, 0x00, 0x00 };
    static const uint8_t cmp_edx_bc_exp[6] = { 0x3B, 0x96, 0xBC, 0x00, 0x00, 0x00 };
    static const uint8_t cmp_eax_bc_exp[6] = { 0x3B, 0x86, 0xBC, 0x00, 0x00, 0x00 };
    static const uint8_t ovl_exp[6] = { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x0C };
    static const uint8_t hbg_exp[5] = { 0x8B, 0x47, 0x74, 0x33, 0xDB };
    static const uint8_t hbg_exp_vc80[5] = { 0x33, 0xDB, 0x39, 0x5F, 0x74 };
    static const uint8_t adv_exp[5] = { 0x8B, 0x7E, 0x68, 0x8B, 0xFF };
    static const uint8_t adv_exp_vc80[6] = { 0x8B, 0xBE, 0x98, 0x00, 0x00, 0x00 };
    static const uint8_t hloop_pfx[4] = { 0x53, 0x56, 0x8B, 0xCF };
    uint32_t advance_sync_va = sites->stage1_active[11];

    const uint8_t *hbg_cur = sites->is_vc80 ? hbg_exp_vc80 : hbg_exp;
    const uint8_t *clamp_main_exp = sites->is_vc80 ? cmp_edx_bc_exp : clamp_ecx_exp;
    bool ok_adv = sites->is_vc80
        ? (memcmp(pe->data + zc_pe_va_to_offset(pe, advance_sync_va), adv_exp_vc80, 6) == 0)
        : (memcmp(pe->data + zc_pe_va_to_offset(pe, advance_sync_va), adv_exp, 5) == 0);
    if (sites->is_vc80) {
        if (memcmp(pe->data + zc_pe_va_to_offset(pe, sites->stage2_treasure_clamp_b), cmp_eax_bc_exp, 6) != 0 ||
            memcmp(pe->data + zc_pe_va_to_offset(pe, sites->stage2_descreset_clamp_b), cmp_edx_bc_exp, 6) != 0) {
            zc_st_err(err, err_sz, "Stage 2 VC80 clamp pattern verification failed");
            return false;
        }
    }

    if (memcmp(pe->data + zc_pe_va_to_offset(pe, sites->stage2_bind_va), bind_exp, 5) != 0 ||
        memcmp(pe->data + zc_pe_va_to_offset(pe, sites->stage2_desc_site1), desc1_exp, 7) != 0 ||
        memcmp(pe->data + zc_pe_va_to_offset(pe, sites->stage2_desc_site2), desc2_exp, 7) != 0 ||
        memcmp(pe->data + zc_pe_va_to_offset(pe, sites->stage2_desc_site3), desc3_exp, 7) != 0 ||
        memcmp(pe->data + zc_pe_va_to_offset(pe, sites->stage2_clamp_site), clamp_main_exp, 6) != 0 ||
        memcmp(pe->data + zc_pe_va_to_offset(pe, sites->stage2_overlay_draw), ovl_exp, 6) != 0 ||
        memcmp(pe->data + off_bg, hbg_cur, 5) != 0 ||
        memcmp(pe->data + off_loop, hloop_pfx, 4) != 0 ||
        pe->data[off_loop + 4] != 0xE8 || pe->data[off_stat] != 0xE9 ||
        !ok_adv) {
        zc_st_err(err, err_sz, "Stage 2 pattern verification failed");
        return false;
    }

    uint32_t epilogue_va = sites->is_vc80
        ? ((sites->stage2_hole_bg_end + 7u) + (uint32_t)(int32_t)rd_i8_le(pe->data + off_bg + 6))
        : ((sites->stage2_hole_bg_end + 9u) + (uint32_t)(int32_t)rd_i8_le(pe->data + off_bg + 8));
    uint32_t draw_single_hole_va = (sites->stage2_hole_draw_loop + 9u) + (uint32_t)rd_i32_le(pe->data + off_loop + 5);
    uint32_t skip_hole_va = (sites->stage2_hole_draw_loop + 17u) + (uint32_t)(int32_t)rd_i8_le(pe->data + off_loop + 16);
    uint32_t draw_bg_va = (sites->stage2_static_board_draw + 5u) + (uint32_t)rd_i32_le(pe->data + off_stat + 1);

    uint8_t hole_steal[3][6];
    uint32_t hole_vas[3] = { sites->stage2_hole_hook1, sites->stage2_hole_hook2, sites->stage2_hole_hook3 };
    for (int i = 0; i < 3; ++i) {
        DWORD ho = zc_pe_va_to_offset(pe, hole_vas[i]);
        memcpy(hole_steal[i], pe->data + ho, 6);
    }

    /* Assemble .zep2 caves */
    zc_asm_t a;
    zc_asm_init(&a, zc_st_next_sec_va(pe));

    /* Cave A: va_swap */
    uint32_t va_swap = zc_asm_va(&a);
    {
        zc_asm_u8(&a, 0x51);
        zc_asm_call(&a, sites->count_fn);
        zc_asm_u8(&a, 0x59);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[4]); zc_asm_u8(&a, 0x00);
        size_t jz_e = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u8(&a, 0x50);
        zc_asm_u16(&a, 0x15FF); zc_asm_u32(&a, iat[4]);
        static const uint8_t add_e[] = { 0x5A, 0x01, 0xD0 };
        zc_asm_bytes(&a, add_e, sizeof(add_e));
        zc_asm_patch_j8(&a, jz_e);
        zc_asm_u8(&a, 0xC3);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave B: va_bind */
    uint32_t va_bind = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x9C60);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[0]); zc_asm_u8(&a, 0x00);
        size_t jz_b = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u16(&a, 0xB6FF);
        zc_asm_u32(&a, 0xFCu + sites->widget_bias);
        static const uint8_t pb_tail[] = { 0x56, 0xFF, 0x15 };
        zc_asm_bytes(&a, pb_tail, sizeof(pb_tail));
        zc_asm_u32(&a, iat[0]);
        static const uint8_t ab[] = { 0x83, 0xC4, 0x08 };
        zc_asm_bytes(&a, ab, sizeof(ab));
        zc_asm_patch_j8(&a, jz_b);
        zc_asm_u16(&a, 0x619D);
        zc_asm_bytes(&a, bind_exp, 5);
        zc_asm_jmp(&a, sites->stage2_bind_va + 5u);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave C: va_desc1 */
    uint32_t va_desc1 = zc_asm_va(&a);
    {
        static const uint8_t cmp_d1[] = { 0x83, 0xFF, 0x03 };
        zc_asm_bytes(&a, cmp_d1, sizeof(cmp_d1));
        size_t jl_d1 = zc_asm_j8_ph(&a, 0x7C);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[5]); zc_asm_u8(&a, 0x00);
        size_t je_d1 = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t gd1[] = { 0x52, 0x57, 0x50, 0xFF, 0x15 };
        zc_asm_bytes(&a, gd1, sizeof(gd1));
        zc_asm_u32(&a, iat[5]);
        static const uint8_t gd1t[] = { 0x83, 0xC4, 0x08, 0x5A, 0xC3 };
        zc_asm_bytes(&a, gd1t, sizeof(gd1t));
        zc_asm_patch_j8(&a, jl_d1);
        zc_asm_patch_j8(&a, je_d1);
        zc_asm_bytes(&a, desc1_exp, 7);
        zc_asm_u8(&a, 0xC3);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave D: va_desc2 */
    uint32_t va_desc2 = zc_asm_va(&a);
    {
        static const uint8_t cmp_d2[] = { 0x83, 0x7E, 0x1C, 0x03 };
        zc_asm_bytes(&a, cmp_d2, sizeof(cmp_d2));
        size_t jl_d2 = zc_asm_j8_ph(&a, 0x7C);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[5]); zc_asm_u8(&a, 0x00);
        size_t je_d2 = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t gd2[] = { 0x51, 0x50, 0xFF, 0x76, 0x1C, 0x50, 0xFF, 0x15 };
        zc_asm_bytes(&a, gd2, sizeof(gd2));
        zc_asm_u32(&a, iat[5]);
        static const uint8_t gd2t[] = { 0x83, 0xC4, 0x08, 0x89, 0xC2, 0x58, 0x59, 0xC3 };
        zc_asm_bytes(&a, gd2t, sizeof(gd2t));
        zc_asm_patch_j8(&a, jl_d2);
        zc_asm_patch_j8(&a, je_d2);
        zc_asm_bytes(&a, desc2_exp, 7);
        zc_asm_u8(&a, 0xC3);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave E: va_desc3 */
    uint32_t va_desc3 = zc_asm_va(&a);
    {
        static const uint8_t cmp_d3[] = { 0x83, 0x79, 0x1C, 0x03 };
        zc_asm_bytes(&a, cmp_d3, sizeof(cmp_d3));
        size_t jl_d3 = zc_asm_j8_ph(&a, 0x7C);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[5]); zc_asm_u8(&a, 0x00);
        size_t je_d3 = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t gd3[] = { 0x51, 0x52, 0x50, 0xFF, 0x71, 0x1C, 0x50, 0xFF, 0x15 };
        zc_asm_bytes(&a, gd3, sizeof(gd3));
        zc_asm_u32(&a, iat[5]);
        static const uint8_t gd3t[] = { 0x83, 0xC4, 0x08, 0x89, 0xC3, 0x58, 0x5A, 0x59, 0xC3 };
        zc_asm_bytes(&a, gd3t, sizeof(gd3t));
        zc_asm_patch_j8(&a, jl_d3);
        zc_asm_patch_j8(&a, je_d3);
        zc_asm_bytes(&a, desc3_exp, 7);
        zc_asm_u8(&a, 0xC3);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave F & F2: clamp caves */
    uint32_t va_clamp_1 = 0, va_clamp_2 = 0;
    if (sites->is_vc80) {
        va_clamp_1 = zc_asm_va(&a); /* va_clamp_cmp_edx */
        {
            static const uint8_t cd[] = {
                0x50,
                0x8B, 0x86, 0xBC, 0x00, 0x00, 0x00,
                0x83, 0xF8, 0x03,
                0x7E, 0x05,
                0xB8, 0x03, 0x00, 0x00, 0x00,
                0x3B, 0xD0,
                0x58,
                0xC3
            };
            zc_asm_bytes(&a, cd, sizeof(cd));
            zc_asm_pad16(&a, 0xCC);
        }
        va_clamp_2 = zc_asm_va(&a); /* va_clamp_cmp_eax */
        {
            static const uint8_t ca[] = {
                0x52,
                0x8B, 0x96, 0xBC, 0x00, 0x00, 0x00,
                0x83, 0xFA, 0x03,
                0x7E, 0x05,
                0xBA, 0x03, 0x00, 0x00, 0x00,
                0x3B, 0xC2,
                0x5A,
                0xC3
            };
            zc_asm_bytes(&a, ca, sizeof(ca));
            zc_asm_pad16(&a, 0xCC);
        }
    } else {
        va_clamp_1 = zc_asm_va(&a); /* va_clamp_ecx */
        {
            zc_asm_bytes(&a, clamp_ecx_exp, 6);
            static const uint8_t c1[] = { 0x83, 0xF9, 0x03 }; zc_asm_bytes(&a, c1, 3);
            size_t jle_c = zc_asm_j8_ph(&a, 0x7E);
            static const uint8_t mc[] = { 0xB9, 0x03, 0x00, 0x00, 0x00 }; zc_asm_bytes(&a, mc, 5);
            zc_asm_patch_j8(&a, jle_c);
            zc_asm_u8(&a, 0xC3);
            zc_asm_pad16(&a, 0xCC);
        }
        va_clamp_2 = zc_asm_va(&a); /* va_clamp_eax */
        {
            zc_asm_bytes(&a, clamp_eax_exp, 6);
            static const uint8_t c2[] = { 0x83, 0xF8, 0x03 }; zc_asm_bytes(&a, c2, 3);
            size_t jle_a = zc_asm_j8_ph(&a, 0x7E);
            static const uint8_t ma[] = { 0xB8, 0x03, 0x00, 0x00, 0x00 }; zc_asm_bytes(&a, ma, 5);
            zc_asm_patch_j8(&a, jle_a);
            zc_asm_u8(&a, 0xC3);
            zc_asm_pad16(&a, 0xCC);
        }
    }

    /* Cave G: HoleMgr::AddHole dispatch (hole_hook3) */
    uint32_t va_hole[3];
    va_hole[2] = zc_asm_va(&a);
    {
        static const uint8_t btr[] = { 0x0F, 0xBA, 0x74, 0x24, 0x04, 0x1F };
        zc_asm_bytes(&a, btr, sizeof(btr));
        size_t jc_o = zc_asm_j8_ph(&a, 0x72);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[1]); zc_asm_u8(&a, 0x00);
        size_t je_o = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u16(&a, 0xF685);
        size_t jz1 = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t cmphm[] = { 0x39, 0x4E, 0x18 }; zc_asm_bytes(&a, cmphm, 3);
        size_t jne2 = zc_asm_j8_ph(&a, 0x75);
        static const uint8_t wpm[] = { 0x8B, 0x46, 0x0C, 0x85, 0xC0 }; zc_asm_bytes(&a, wpm, 5);
        size_t jz3 = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t rng[] = { 0x8B, 0x50, 0x0C, 0x3B, 0x50, 0x08 }; zc_asm_bytes(&a, rng, 6);
        size_t jbe4 = zc_asm_j8_ph(&a, 0x76);
        static const uint8_t pri[] = { 0x0F, 0xB6, 0x52, 0xFD, 0xC1, 0xE2, 0x08, 0x09, 0x54, 0x24, 0x04 };
        zc_asm_bytes(&a, pri, sizeof(pri));
        zc_asm_patch_j8(&a, jz1);
        zc_asm_patch_j8(&a, jne2);
        zc_asm_patch_j8(&a, jz3);
        zc_asm_patch_j8(&a, jbe4);
        zc_asm_u16(&a, 0x25FF); zc_asm_u32(&a, iat[1]);
        zc_asm_patch_j8(&a, jc_o);
        zc_asm_patch_j8(&a, je_o);
        zc_asm_bytes(&a, hole_steal[2], 6);
        zc_asm_jmp(&a, hole_vas[2] + 6u);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave H, I: SetHolePercent (hook1) / SetHoleSomething (hook2) */
    for (int hi = 0; hi < 2; ++hi) {
        uint32_t slot = (hi == 0) ? iat[2] : iat[3];
        va_hole[hi] = zc_asm_va(&a);
        static const uint8_t cmp3[] = { 0x83, 0x7C, 0x24, 0x04, 0x03 };
        zc_asm_bytes(&a, cmp3, sizeof(cmp3));
        size_t jl_orig = zc_asm_j8_ph(&a, 0x7C);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, slot); zc_asm_u8(&a, 0x00);
        size_t je_ret = zc_asm_j8_ph(&a, 0x74);
        zc_asm_u16(&a, 0x25FF); zc_asm_u32(&a, slot);
        zc_asm_patch_j8(&a, je_ret);
        zc_asm_u8(&a, 0xC2); zc_asm_u16(&a, 0x08);
        zc_asm_patch_j8(&a, jl_orig);
        zc_asm_bytes(&a, hole_steal[hi], 6);
        zc_asm_jmp(&a, hole_vas[hi] + 6u);
        zc_asm_pad16(&a, 0xCC);
    }

    /* Cave J1, J2, J3, K, L, M, N */
    uint32_t va_orig_5af0 = zc_asm_va(&a);
    zc_asm_bytes(&a, ovl_exp, 6);
    zc_asm_jmp(&a, sites->stage2_overlay_draw + 6u);
    zc_asm_pad16(&a, 0xCC);

    uint32_t va_run_hole_loop = zc_asm_va(&a);
    {
        static const uint8_t j2[] = { 0x55,0x8B,0xEC,0x83,0xEC,0x10,0x53,0x56,0x8B,0x75,0x08,0x57,0x8B,0xF9 };
        zc_asm_bytes(&a, j2, sizeof(j2));
        zc_asm_bytes(&a, hbg_cur, 5);
        zc_asm_jmp(&a, sites->stage2_hole_bg_end + 5u);
        zc_asm_pad16(&a, 0xCC);
    }

    uint32_t va_draw_prio_layer = zc_asm_va(&a);
    {
        static const uint8_t j3a[] = { 0x55,0x8B,0xEC,0x56,0x8B,0xF1, 0xFF,0x75,0x0C,0xFF,0x75,0x08,0x8B,0xCE };
        zc_asm_bytes(&a, j3a, sizeof(j3a));
        zc_asm_call(&a, va_orig_5af0);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[6]); zc_asm_u8(&a, 0x00);
        size_t jz_s = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t j3b[] = { 0xFF,0x75,0x08,0x8B,0xCE };
        zc_asm_bytes(&a, j3b, sizeof(j3b));
        zc_asm_call(&a, va_run_hole_loop);
        zc_asm_patch_j8(&a, jz_s);
        static const uint8_t j3c[] = { 0x5E,0x5D,0xC2,0x08,0x00 };
        zc_asm_bytes(&a, j3c, sizeof(j3c));
        zc_asm_pad16(&a, 0xCC);
    }

    uint32_t va_hole_loop_check = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[6]); zc_asm_u8(&a, 0x00);
        size_t je_d = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t ka[] = { 0x8B,0x45,0x00,0xFF,0x70,0x0C,0x53,0x57,0xFF,0x15 };
        zc_asm_bytes(&a, ka, sizeof(ka));
        zc_asm_u32(&a, iat[6]);
        static const uint8_t kb[] = { 0x83,0xC4,0x0C,0x85,0xC0 };
        zc_asm_bytes(&a, kb, sizeof(kb));
        size_t jz_sk = zc_asm_j8_ph(&a, 0x74);
        zc_asm_patch_j8(&a, je_d);
        static const uint8_t kc[] = { 0x53,0x56,0x8B,0xCF };
        zc_asm_bytes(&a, kc, sizeof(kc));
        zc_asm_call(&a, draw_single_hole_va);
        zc_asm_jmp(&a, sites->stage2_hole_draw_loop + 9u);
        zc_asm_patch_j8(&a, jz_sk);
        zc_asm_jmp(&a, skip_hole_va);
        zc_asm_pad16(&a, 0xCC);
    }

    uint32_t va_draw_static_board = zc_asm_va(&a);
    {
        static const uint8_t la[] = { 0x55,0x8B,0xEC,0x56,0x57,0x8B,0xF1 };
        zc_asm_bytes(&a, la, sizeof(la));
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[6]); zc_asm_u8(&a, 0x00);
        size_t jnz_p = zc_asm_j8_ph(&a, 0x75);
        static const uint8_t lb[] = { 0xFF,0x75,0x08,0x8B,0xCE };
        zc_asm_bytes(&a, lb, sizeof(lb));
        zc_asm_call(&a, draw_bg_va);
        static const uint8_t lret[] = { 0x5F,0x5E,0x5D,0xC2,0x04,0x00 };
        zc_asm_bytes(&a, lret, sizeof(lret));

        zc_asm_patch_j8(&a, jnz_p);
        zc_asm_bytes(&a, lb, sizeof(lb));
        zc_asm_call(&a, draw_bg_va);
        zc_asm_u16(&a, 0xFF33); /* xor edi, edi */
        size_t lprio = a.len;
        static const uint8_t lc[] = { 0x57,0xFF,0x75,0x08,0x8B,0xCE };
        zc_asm_bytes(&a, lc, sizeof(lc));
        zc_asm_call(&a, va_draw_prio_layer);
        static const uint8_t ld[] = { 0x47,0x83,0xFF,0x0A };
        zc_asm_bytes(&a, ld, sizeof(ld));
        size_t jl_p = zc_asm_j8_ph(&a, 0x7C);
        zc_asm_patch_j8_to(&a, jl_p, lprio);
        zc_asm_bytes(&a, lret, sizeof(lret));
        zc_asm_pad16(&a, 0xCC);
    }

    uint32_t va_cave_hole_bg_end = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[6]); zc_asm_u8(&a, 0x00);
        size_t jnz_s = zc_asm_j8_ph(&a, 0x75);
        zc_asm_bytes(&a, hbg_cur, 5);
        zc_asm_jmp(&a, sites->stage2_hole_bg_end + 5u);
        zc_asm_patch_j8(&a, jnz_s);
        zc_asm_jmp(&a, epilogue_va);
        zc_asm_pad16(&a, 0xCC);
    }

    uint32_t va_advance_sync = zc_asm_va(&a);
    {
        zc_asm_u16(&a, 0x9C60);
        zc_asm_u16(&a, 0x3D83); zc_asm_u32(&a, iat[5]); zc_asm_u8(&a, 0x00);
        size_t jz_s = zc_asm_j8_ph(&a, 0x74);
        static const uint8_t na_pfx[] = { 0x6A,0x03,0xFF,0xB6 };
        zc_asm_bytes(&a, na_pfx, sizeof(na_pfx));
        zc_asm_u32(&a, 0xF8u + sites->widget_bias);
        static const uint8_t na_call[] = { 0xFF,0x15 };
        zc_asm_bytes(&a, na_call, sizeof(na_call));
        zc_asm_u32(&a, iat[5]);
        static const uint8_t nb[] = { 0x83,0xC4,0x08 };
        zc_asm_bytes(&a, nb, sizeof(nb));
        zc_asm_patch_j8(&a, jz_s);
        zc_asm_u16(&a, 0x619D);
        if (sites->is_vc80) {
            zc_asm_bytes(&a, adv_exp_vc80, 6);
            zc_asm_jmp(&a, advance_sync_va + 6u);
        } else {
            zc_asm_bytes(&a, adv_exp, 5);
            zc_asm_jmp(&a, advance_sync_va + 5u);
        }
        zc_asm_pad16(&a, 0xCC);
    }

    if (a.oom || a.overflow ||
        !zc_pe_add_section(pe, ".zep2", a.buf, a.len, 0x60000020, 0)) {
        zc_asm_free(&a);
        zc_st_err(err, err_sz, "Failed to add .zep2 section");
        return false;
    }
    zc_asm_free(&a);

    /* Apply all 22 Stage 2 code patches */
    zc_stage_patch_call(pe, sites->stage2_swap_count, va_swap, 5);
    zc_stage_patch_jmp(pe, sites->stage2_bind_va, va_bind, 5);
    zc_stage_patch_call(pe, sites->stage2_desc_site1, va_desc1, 7);
    zc_stage_patch_call(pe, sites->stage2_desc_site2, va_desc2, 7);
    zc_stage_patch_call(pe, sites->stage2_desc_site3, va_desc3, 7);
    zc_stage_patch_call(pe, sites->stage2_clamp_site, va_clamp_1, 6);
    if (sites->stage2_treasure_clamp_a) {
        zc_stage_patch_call(pe, sites->stage2_treasure_clamp_a, va_clamp_1, 6);
    }
    zc_stage_patch_call(pe, sites->stage2_treasure_clamp_b, va_clamp_2, 6);
    if (sites->stage2_descreset_clamp_a) {
        zc_stage_patch_call(pe, sites->stage2_descreset_clamp_a, va_clamp_1, 6);
        zc_stage_patch_call(pe, sites->stage2_descreset_clamp_b, va_clamp_2, 6);
    } else {
        zc_stage_patch_call(pe, sites->stage2_descreset_clamp_b, va_clamp_1, 6);
    }
    for (int hi = 0; hi < 3; ++hi) {
        zc_stage_patch_jmp(pe, hole_vas[hi], va_hole[hi], 6);
    }

    if (sites->is_vc80) {
        static const uint8_t bset_exp_vc80[32] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x0C,0x8B,0x55,0x08,0x89,0x84,0x91,0xA0,0x00,0x00,0x00,
            0x5D,0xC2,0x08,0x00,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC
        };
        static const uint8_t bset_new_vc80[32] = {
            0x55,0x8B,0xEC,0x8B,0x55,0x08,0x83,0xFA,0x03,0x73,0x0A,0x8B,0x45,0x0C,0x89,0x84,
            0x91,0xA0,0x00,0x00,0x00,0x5D,0xC2,0x08,0x00,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC
        };
        static const uint8_t bget_exp_vc80[32] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x08,0x8B,0x84,0x81,0xA0,0x00,0x00,0x00,0x5D,0xC2,0x04,
            0x00,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC
        };
        static const uint8_t bget_new_vc80[32] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x08,0x83,0xF8,0x03,0x73,0x0B,0x8B,0x84,0x81,0xA0,0x00,
            0x00,0x00,0x5D,0xC2,0x04,0x00,0x31,0xC0,0x5D,0xC2,0x04,0x00,0xCC,0xCC,0xCC,0xCC
        };
        static const uint8_t sp1_exp_vc80[47] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x0C,0x8B,0x14,0x81,0x56,0x8D,0x72,0x01,0x89,0x34,0x81,
            0xC1,0xE0,0x0A,0x03,0xC2,0x8B,0x55,0x08,0x89,0x54,0x81,0x28,0x5E,0x5D,0xC2,0x08,0x00,
            0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC
        };
        static const uint8_t sp1_new_vc80[47] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x0C,0x83,0xF8,0x04,0x76,0x03,0x6A,0x04,0x58,0x8B,0x14,
            0x81,0x56,0x8D,0x72,0x01,0x89,0x34,0x81,0xC1,0xE0,0x0A,0x03,0xC2,0x8B,0x55,0x08,
            0x89,0x54,0x81,0x28,0x5E,0x5D,0xC2,0x08,0x00,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC
        };
        static const uint8_t sp2_exp_vc80[47] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x0C,0x8B,0x54,0x81,0x14,0x56,0x8D,0x72,0x01,0x89,0x74,
            0x81,0x14,0xC1,0xE0,0x0A,0x03,0xC2,0x8B,0x55,0x08,0x89,0x94,0x81,0x28,0x50,0x00,
            0x00,0x5E,0x5D,0xC2,0x08,0x00,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC
        };
        static const uint8_t sp2_new_vc80[47] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x0C,0x83,0xF8,0x04,0x76,0x03,0x6A,0x04,0x58,0x8B,0x54,
            0x81,0x14,0x56,0x8D,0x72,0x01,0x89,0x74,0x81,0x14,0xC1,0xE0,0x0A,0x03,0xC2,0x8B,
            0x55,0x08,0x89,0x94,0x81,0x28,0x50,0x00,0x00,0x5E,0x5D,0xC2,0x08,0x00,0xCC
        };
        if (!zc_stage_write_site(pe, "BALL_SET_WP", sites->stage2_ball_set_waypoint, bset_exp_vc80, 32, bset_new_vc80, 32, err, err_sz) ||
            !zc_stage_write_site(pe, "BALL_GET_WP", sites->stage2_ball_get_waypoint, bget_exp_vc80, 32, bget_new_vc80, 32, err, err_sz) ||
            !zc_stage_write_site(pe, "SPATIAL_ADD1", sites->stage2_spatial_add1, sp1_exp_vc80, 47, sp1_new_vc80, 47, err, err_sz) ||
            !zc_stage_write_site(pe, "SPATIAL_ADD2", sites->stage2_spatial_add2, sp2_exp_vc80, 47, sp2_new_vc80, 47, err, err_sz)) {
            return false;
        }
    } else {
        static const uint8_t bset_exp[32] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x0C,0x8B,0x55,0x08,0x89,0x84,0x91,0x9C,0x00,0x00,0x00,
            0x5D,0xC2,0x08,0x00,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90
        };
        static const uint8_t bset_new[32] = {
            0x55,0x8B,0xEC,0x8B,0x55,0x08,0x83,0xFA,0x03,0x73,0x0A,0x8B,0x45,0x0C,0x89,0x84,
            0x91,0x9C,0x00,0x00,0x00,0x5D,0xC2,0x08,0x00,0x90,0x90,0x90,0x90,0x90,0x90,0x90
        };
        static const uint8_t bget_exp[32] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x08,0x8B,0x84,0x81,0x9C,0x00,0x00,0x00,0x5D,0xC2,0x04,
            0x00,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90
        };
        static const uint8_t bget_new[32] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x08,0x83,0xF8,0x03,0x73,0x0B,0x8B,0x84,0x81,0x9C,0x00,
            0x00,0x00,0x5D,0xC2,0x04,0x00,0x31,0xC0,0x5D,0xC2,0x04,0x00,0x90,0x90,0x90,0x90
        };
        static const uint8_t sp1_exp[47] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x0C,0x8B,0x14,0x81,0x56,0x8D,0x72,0x01,0x89,0x34,0x81,
            0xC1,0xE0,0x0A,0x03,0xC2,0x8B,0x55,0x08,0x89,0x54,0x81,0x28,0x5E,0x5D,0xC2,0x08,0x00,
            0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90
        };
        static const uint8_t sp1_new[47] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x0C,0x83,0xF8,0x04,0x76,0x03,0x6A,0x04,0x58,0x8B,0x14,
            0x81,0x56,0x8D,0x72,0x01,0x89,0x34,0x81,0xC1,0xE0,0x0A,0x03,0xC2,0x8B,0x55,0x08,
            0x89,0x54,0x81,0x28,0x5E,0x5D,0xC2,0x08,0x00,0x90,0x90,0x90,0x90,0x90,0x90
        };
        static const uint8_t sp2_exp[47] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x0C,0x8B,0x54,0x81,0x14,0x56,0x8D,0x72,0x01,0x89,0x74,
            0x81,0x14,0xC1,0xE0,0x0A,0x03,0xC2,0x8B,0x55,0x08,0x89,0x94,0x81,0x28,0x50,0x00,
            0x00,0x5E,0x5D,0xC2,0x08,0x00,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90
        };
        static const uint8_t sp2_new[47] = {
            0x55,0x8B,0xEC,0x8B,0x45,0x0C,0x83,0xF8,0x04,0x76,0x03,0x6A,0x04,0x58,0x8B,0x54,
            0x81,0x14,0x56,0x8D,0x72,0x01,0x89,0x74,0x81,0x14,0xC1,0xE0,0x0A,0x03,0xC2,0x8B,
            0x55,0x08,0x89,0x94,0x81,0x28,0x50,0x00,0x00,0x5E,0x5D,0xC2,0x08,0x00,0x90
        };
        if (!zc_stage_write_site(pe, "BALL_SET_WP", sites->stage2_ball_set_waypoint, bset_exp, 32, bset_new, 32, err, err_sz) ||
            !zc_stage_write_site(pe, "BALL_GET_WP", sites->stage2_ball_get_waypoint, bget_exp, 32, bget_new, 32, err, err_sz) ||
            !zc_stage_write_site(pe, "SPATIAL_ADD1", sites->stage2_spatial_add1, sp1_exp, 47, sp1_new, 47, err, err_sz) ||
            !zc_stage_write_site(pe, "SPATIAL_ADD2", sites->stage2_spatial_add2, sp2_exp, 47, sp2_new, 47, err, err_sz)) {
            return false;
        }
    }

    zc_stage_patch_jmp(pe, sites->stage2_overlay_draw, va_draw_prio_layer, 6);
    zc_stage_patch_jmp(pe, sites->stage2_hole_bg_end, va_cave_hole_bg_end, 5);
    zc_stage_patch_jmp(pe, sites->stage2_hole_draw_loop, va_hole_loop_check, 9);
    zc_stage_patch_jmp(pe, sites->stage2_static_board_draw, va_draw_static_board, 5);
    zc_stage_patch_jmp(pe, advance_sync_va, va_advance_sync, sites->is_vc80 ? 6 : 5);

    if (logger) logger("  [OK] .zep2 Stage 2 applied (22 sites)");
    return true;
}

typedef struct {
    const char    *name;
    const uint8_t *pat;
    size_t         pat_len;
    size_t         patch_off;
    const uint8_t *repl;
    size_t         repl_len;
} zc_engine_hotfix_t;

static void zc_stage_engine_bugfixes(zc_pe_t *pe, zc_upx_log_fn logger) {
    static const uint8_t p_addscore[]       = { 0x8B,0x47,0x28, 0x8B,0x4A,0x28, 0x3B,0xC1, 0x74,0xFC, 0x3B,0xD3, 0x74,0x18 };
    static const uint8_t r_addscore[]       = { 0x90,0x90 };
    static const uint8_t p_star_brd[]       = { 0x83,0xF8,0x53, 0x75,0x0E, 0x8B,0x76,0x74, 0x8A,0x46,0x5A, 0x84,0xC0, 0x0F,0x94,0xC0, 0x88,0x46,0x5A };
    static const uint8_t p_star_stg[]       = { 0x83,0xF8,0x73, 0x75,0x0E, 0x8B,0x46,0x6C, 0x8A,0x48,0x5A, 0x84,0xC9, 0x0F,0x94,0xC1, 0x88,0x48,0x5A };
    static const uint8_t p_star_brd_vc80[]  = { 0x83,0xF8,0x53, 0x75,0x10, 0x8B,0xB6,0xA4,0x00,0x00,0x00, 0x80,0x7E,0x5A,0x00, 0x0F,0x94,0xC1, 0x88,0x4E,0x5A };
    static const uint8_t p_star_stg_vc80[]  = { 0x83,0xF8,0x73, 0x75,0x10, 0x8B,0x86,0x9C,0x00,0x00,0x00, 0x80,0x78,0x5A,0x00, 0x0F,0x94,0xC1, 0x88,0x48,0x5A };
    static const uint8_t r_jmp_short[]      = { 0xEB };
    static const uint8_t p_vol_db[]         = { 0x3D,0x30,0xF8,0xFF,0xFF, 0x7D,0x05, 0xB8,0xF0,0xD8,0xFF,0xFF };
    static const uint8_t r_vol_db[]         = { 0x04,0xF7,0xFF,0xFF }; /* -2300 mB instead of -2000 mB */

    static const zc_engine_hotfix_t fixes[] = {
        { "HighScoreMgr::AddScore tie-loop",        p_addscore,      sizeof(p_addscore),      8, r_addscore,  sizeof(r_addscore) },
        { "Board::KeyChar star toggle",             p_star_brd,      sizeof(p_star_brd),      3, r_jmp_short, sizeof(r_jmp_short) },
        { "StageScreen::KeyChar star toggle",       p_star_stg,      sizeof(p_star_stg),      3, r_jmp_short, sizeof(r_jmp_short) },
        { "Board::KeyChar star toggle (VC80)",      p_star_brd_vc80, sizeof(p_star_brd_vc80), 3, r_jmp_short, sizeof(r_jmp_short) },
        { "StageScreen::KeyChar star toggle (VC80)",p_star_stg_vc80, sizeof(p_star_stg_vc80), 3, r_jmp_short, sizeof(r_jmp_short) },
        { "VolumeToDB low-SFX threshold",           p_vol_db,        sizeof(p_vol_db),        1, r_vol_db,    sizeof(r_vol_db) }
    };

    IMAGE_SECTION_HEADER *text = zc_pe_find_section(pe, ".text");
    if (!text || text->SizeOfRawData == 0 || (size_t)text->PointerToRawData + text->SizeOfRawData > pe->size) return;

    uint8_t *sec = pe->data + text->PointerToRawData;
    size_t sec_sz = text->SizeOfRawData;
    int applied = 0;

    for (size_t f = 0; f < sizeof(fixes) / sizeof(fixes[0]); ++f) {
        const zc_engine_hotfix_t *fx = &fixes[f];
        if (sec_sz < fx->pat_len) continue;
        size_t hit = (size_t)-1;
        int count = 0;
        for (size_t i = 0; i <= sec_sz - fx->pat_len; ++i) {
            if (memcmp(sec + i, fx->pat, fx->pat_len) == 0) {
                hit = i;
                if (++count > 1) break;
            }
        }
        if (count == 1) {
            memcpy(sec + hit + fx->patch_off, fx->repl, fx->repl_len);
            applied++;
        } else if (logger && count > 1) {
            char msg[160];
            snprintf(msg, sizeof(msg), "  [WARN] Hotfix '%s' skipped (%d matches)", fx->name, count);
            logger(msg);
        }
    }
    if (logger && applied > 0) {
        char msg[128];
        snprintf(msg, sizeof(msg), "  [OK] Applied %d engine bugfixes (tie-freeze, star-pause, low-SFX threshold)", applied);
        logger(msg);
    }
}

/* ---- Unified Orchestrator ---- */

bool zc_pe_apply_all_stages(
    zc_pe_t *pe,
    const zc_resolved_sites_t *sites,
    bool is_lite,
    bool target_has_zumares_file,
    int target_w,
    int target_h,
    zc_upx_log_fn logger,
    char *err_buf,
    size_t err_buf_sz
) {
    if (!pe || !sites) {
        zc_st_err(err_buf, err_buf_sz, "Null arguments to zc_pe_apply_all_stages");
        return false;
    }
    char err[512];
    err[0] = '\0';

    bool ok = zc_stage_imports(pe, sites, is_lite, target_has_zumares_file, logger, err, sizeof(err));
    if (ok) ok = zc_stage_image_hierarchy(pe, sites, logger, err, sizeof(err));
    if (ok) ok = zc_stage_extracolor(pe, sites, logger, err, sizeof(err));
    if (ok && !is_lite) {
        ok = zc_stage_anim_hook(pe, sites, logger, err, sizeof(err));
    }
    if (ok) ok = zc_stage_extrapath(pe, sites, logger, err, sizeof(err));
    if (ok) ok = zc_stage_extrapath_stage2(pe, sites, logger, err, sizeof(err));
    if (ok) ok = zc_stage_custommap(pe, sites, logger, err, sizeof(err));
    if (ok) ok = zc_stage_zccredit(pe, sites, logger, err, sizeof(err));
    if (ok) ok = zc_stage_testingkit(pe, sites, logger, err, sizeof(err));
    if (ok) ok = zc_stage_priolayer(pe, sites, logger, err, sizeof(err));
    if (ok) ok = zc_stage_customres(pe, sites, target_w, target_h, logger, err, sizeof(err));
    if (ok) zc_stage_engine_bugfixes(pe, logger);

    if (!ok && err_buf && err_buf_sz > 0) {
        snprintf(err_buf, err_buf_sz, "%s", err[0] ? err : "Stage pipeline failed");
    }
    return ok;
}
