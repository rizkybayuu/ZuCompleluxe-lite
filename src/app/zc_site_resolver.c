#include "zc_site_resolver.h"
#include "zc_x86.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

/* ---- Low-level buffer & AOB helpers ---- */

static uint32_t rd_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static int32_t rd_i32(const uint8_t *p) {
    int32_t v;
    memcpy(&v, p, 4);
    return v;
}

static int8_t rd_i8(const uint8_t *p) {
    return (int8_t)p[0];
}

static const uint8_t *find_mem(const uint8_t *hay, size_t hay_len, const uint8_t *needle, size_t needle_len) {
    if (!hay || !needle || needle_len == 0 || hay_len < needle_len) return NULL;
    size_t lim = hay_len - needle_len;
    for (size_t i = 0; i <= lim; ++i) {
        if (hay[i] == needle[0] && memcmp(hay + i, needle, needle_len) == 0) {
            return hay + i;
        }
    }
    return NULL;
}

static const uint8_t *rfind_mem(const uint8_t *hay, size_t hay_len, const uint8_t *needle, size_t needle_len) {
    if (!hay || !needle || needle_len == 0 || hay_len < needle_len) return NULL;
    for (size_t i = hay_len - needle_len + 1; i > 0; --i) {
        size_t pos = i - 1;
        if (hay[pos] == needle[0] && memcmp(hay + pos, needle, needle_len) == 0) {
            return hay + pos;
        }
    }
    return NULL;
}

typedef struct {
    const uint8_t *text_data;
    size_t         text_size;
    DWORD          text_raw_off;
    uint32_t       text_va;
    const uint8_t *rdata_data;
    size_t         rdata_size;
    uint32_t       rdata_va;
    const uint8_t *data_sec;
    size_t         data_size;
    uint32_t       data_va;
} sec_views_t;

static void set_err(char *buf, size_t sz, const char *fmt, ...) {
    if (!buf || sz == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sz, fmt, ap);
    va_end(ap);
}

static bool find_unique_aob_in(
    const uint8_t *data, size_t size, uint32_t base_va,
    const char *pat, uint32_t *out_va
) {
    DWORD m0 = zc_pe_aob_scan(data, size, pat);
    if (m0 == (DWORD)-1) return false;
    if ((size_t)m0 + 1 < size) {
        DWORD m1 = zc_pe_aob_scan(data + m0 + 1, size - (size_t)m0 - 1, pat);
        if (m1 != (DWORD)-1) return false; /* not unique */
    }
    *out_va = base_va + m0;
    return true;
}

static bool init_views(const zc_pe_t *pe, sec_views_t *v, char *err, size_t err_sz) {
    memset(v, 0, sizeof(*v));
    IMAGE_SECTION_HEADER *t = zc_pe_find_section(pe, ".text");
    if (!t || t->PointerToRawData + t->SizeOfRawData > pe->size) {
        set_err(err, err_sz, "Section .text not found or truncated");
        return false;
    }
    DWORD t_span = t->SizeOfRawData;
    if (t->Misc.VirtualSize > 0 && t->Misc.VirtualSize < t_span) {
        t_span = t->Misc.VirtualSize;
    }
    v->text_data = pe->data + t->PointerToRawData;
    v->text_size = t_span;
    v->text_raw_off = t->PointerToRawData;
    v->text_va = pe->image_base + t->VirtualAddress;

    IMAGE_SECTION_HEADER *rd = zc_pe_find_section(pe, ".rdata");
    if (!rd || rd->PointerToRawData + rd->SizeOfRawData > pe->size) {
        set_err(err, err_sz, "Section .rdata not found or truncated");
        return false;
    }
    v->rdata_data = pe->data + rd->PointerToRawData;
    v->rdata_size = rd->SizeOfRawData;
    v->rdata_va = pe->image_base + rd->VirtualAddress;

    IMAGE_SECTION_HEADER *ds = zc_pe_find_section(pe, ".data");
    if (ds && ds->PointerToRawData + ds->SizeOfRawData <= pe->size) {
        v->data_sec = pe->data + ds->PointerToRawData;
        v->data_size = ds->SizeOfRawData;
        v->data_va = pe->image_base + ds->VirtualAddress;
    }
    return true;
}

static size_t disasm_window(
    const sec_views_t *v, uint32_t va, size_t max_bytes,
    zc_x86_insn_t *insns, size_t max_insns, bool stop_on_fn_ret
) {
    if (va < v->text_va || (size_t)(va - v->text_va) >= v->text_size) return 0;
    size_t start_off = (size_t)(va - v->text_va);
    size_t avail = v->text_size - start_off;
    if (avail > max_bytes) avail = max_bytes;

    size_t count = 0;
    size_t pos = 0;
    while (pos < avail && count < max_insns) {
        int len = zc_x86_decode(v->text_data + start_off + pos, avail - pos, va + (uint32_t)pos, &insns[count]);
        if (len <= 0) break;
        const zc_x86_insn_t *cur = &insns[count];
        count++;
        pos += (size_t)len;

        if (stop_on_fn_ret && cur->mnemonic == ZC_INSN_RET) {
            size_t next_off = start_off + pos;
            if (next_off < v->text_size) {
                uint8_t nb = v->text_data[next_off];
                if (nb == 0x90 || nb == 0xCC) break;
                if (next_off + 3 <= v->text_size &&
                    v->text_data[next_off] == 0x55 &&
                    v->text_data[next_off + 1] == 0x8B &&
                    v->text_data[next_off + 2] == 0xEC) {
                    break;
                }
            }
        }
    }
    return count;
}

static bool va_to_text_slice(const sec_views_t *v, uint32_t va, const uint8_t **out_ptr, size_t *out_avail) {
    if (va < v->text_va || (size_t)(va - v->text_va) >= v->text_size) return false;
    size_t off = (size_t)(va - v->text_va);
    *out_ptr = v->text_data + off;
    *out_avail = v->text_size - off;
    return true;
}

/* ---- Part 0: PE Metadata, GARR / zumares detection, OEP_CRT ---- */

static bool resolve_pe_metadata(
    const zc_pe_t *pe, const sec_views_t *v, zc_resolved_sites_t *out, char *err, size_t err_sz
) {
    out->image_base = pe->image_base;
    out->has_garr = (zc_pe_find_section(pe, "GARR") != NULL);
    out->has_zumares_import = false;

    DWORD imp_rva = pe->nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (imp_rva != 0) {
        DWORD imp_off = zc_pe_rva_to_offset(pe, imp_rva);
        if (imp_off != (DWORD)-1) {
            size_t idx = 0;
            while (imp_off + (idx + 1) * sizeof(IMAGE_IMPORT_DESCRIPTOR) <= pe->size) {
                IMAGE_IMPORT_DESCRIPTOR desc;
                memcpy(&desc, pe->data + imp_off + idx * sizeof(IMAGE_IMPORT_DESCRIPTOR), sizeof(desc));
                if (desc.OriginalFirstThunk == 0 && desc.TimeDateStamp == 0 &&
                    desc.ForwarderChain == 0 && desc.Name == 0 && desc.FirstThunk == 0) {
                    break;
                }
                if (desc.Name != 0) {
                    DWORD name_off = zc_pe_rva_to_offset(pe, desc.Name);
                    if (name_off != (DWORD)-1 && name_off < pe->size) {
                        const char *dll = (const char *)(pe->data + name_off);
                        if (_stricmp(dll, "zumares.dll") == 0) {
                            out->has_zumares_import = true;
                        }
                    }
                }
                idx++;
            }
        }
    }

    uint32_t va = 0;
    if (!find_unique_aob_in(
            v->text_data, v->text_size, v->text_va,
            "6A 60 68 ?? ?? ?? ?? E8 ?? ?? ?? ?? BF 94 00 00 00 8B C7 E8 ?? ?? ?? ?? 89 65 E8",
            &va)) {
        /* Fallback for MSVC6 WinMainCRTStartup */
        if (!find_unique_aob_in(
                v->text_data, v->text_size, v->text_va,
                "55 8B EC 6A FF 68 ?? ?? ?? ?? 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC ?? 53 56 57 89 65 E8",
                &va)) {
            set_err(err, err_sz, "Failed to resolve OEP WinMainCRTStartup signature (DRM-wrapped or unsupported Zuma.exe; use unwrapped GameHouse/RealArcade 1.0.0.1)");
            return false;
        }
    }
    out->oep_crt = va;
    return true;
}

/* ---- Part 1: 81 Sites from site_resolver.py ---- */

typedef struct {
    const char *name;
    const char *pat;
    uint32_t    hook_off;
    size_t      field_off;
} single_pat_entry_t;

static bool check_insn_boundary(const sec_views_t *v, uint32_t va, int exp_sz, const char *name, char *err, size_t err_sz) {
    zc_x86_insn_t insns[8];
    size_t n = disasm_window(v, va, 16, insns, 8, false);
    int cum = 0;
    for (size_t i = 0; i < n; ++i) {
        cum += insns[i].length;
        if (cum >= exp_sz) break;
    }
    if (cum != exp_sz) {
        set_err(err, err_sz, "Hook %s at 0x%08X does not align to %d-byte boundary (got %d)", name, va, exp_sz, cum);
        return false;
    }
    return true;
}

static bool resolve_baseline_81(const zc_pe_t *pe, const sec_views_t *v, zc_resolved_sites_t *out, char *err, size_t err_sz) {
    (void)pe;
    static const single_pat_entry_t table[] = {
        { "STAGE2_DESC_SITE1",          "8D 84 01 AC 00 00 00", 0, offsetof(zc_resolved_sites_t, stage2_desc_site1) },
        { "STAGE2_DESC_SITE2",          "8D 94 01 AC 00 00 00", 0, offsetof(zc_resolved_sites_t, stage2_desc_site2) },
        { "STAGE2_DESC_SITE3",          "8D 9C 02 AC 00 00 00", 0, offsetof(zc_resolved_sites_t, stage2_desc_site3) },
        { "STAGE2_BIND_VA",             "8B 4E 78 E8 ?? ?? ?? ?? 33 C9 89 4D EC 8D 7E 68", 8, offsetof(zc_resolved_sites_t, stage2_bind_va) },
        { "STAGE2_SWAP_COUNT",          "8B 8E F8 00 00 00 E8 ?? ?? ?? ?? 89 86 8C 00 00 00", 6, offsetof(zc_resolved_sites_t, stage2_swap_count) },
        { "STAGE2_CLAMP_SITE",          "8B 8E 8C 00 00 00 42 83 C0 7C 3B D1", 0, offsetof(zc_resolved_sites_t, stage2_clamp_site) },
        { "STAGE2_HOLE_HOOK1",          "55 8B EC 8B 45 08 D9 45 0C 8B 54 81 78 6B D2 38", 0, offsetof(zc_resolved_sites_t, stage2_hole_hook1) },
        { "STAGE2_HOLE_HOOK2",          "55 8B EC 8B 55 08 8B 44 91 78 6B C0 38", 0, offsetof(zc_resolved_sites_t, stage2_hole_hook2) },
        { "STAGE2_HOLE_HOOK3",          "55 8B EC D9 45 14 56 8B 35 ?? ?? ?? ?? D8 15 ?? ?? ?? ?? 8B 46 04", 0, offsetof(zc_resolved_sites_t, stage2_hole_hook3) },
        { "STAGE2_BALL_SET_WAYPOINT",   "55 8B EC 8B 45 0C 8B 55 08 89 84 91 9C 00 00 00 5D C2 08 00 90 90 90 90 90 90 90 90 90 90 90 90", 0, offsetof(zc_resolved_sites_t, stage2_ball_set_waypoint) },
        { "STAGE2_BALL_GET_WAYPOINT",   "55 8B EC 8B 45 08 8B 84 81 9C 00 00 00 5D C2 04 00 90 90 90 90 90 90 90 90 90 90 90 90 90 90 90", 0, offsetof(zc_resolved_sites_t, stage2_ball_get_waypoint) },
        { "STAGE2_SPATIAL_ADD1",        "55 8B EC 8B 45 0C 8B 14 81 56 8D 72 01 89 34 81 C1 E0 0A 03 C2 8B 55 08 89 54 81 28 5E 5D C2 08 00", 0, offsetof(zc_resolved_sites_t, stage2_spatial_add1) },
        { "STAGE2_SPATIAL_ADD2",        "55 8B EC 8B 45 0C 8B 54 81 14 56 8D 72 01 89 74 81 14 C1 E0 0A 03 C2 8B 55 08 89 94 81 28 50 00 00 5E 5D C2 08 00", 0, offsetof(zc_resolved_sites_t, stage2_spatial_add2) },
        { "STAGE2_OVERLAY_DRAW",        "55 8B EC 8B 45 0C 8D 04 40 8D 54 81 04 8B 45 08 52 50 E8", 0, offsetof(zc_resolved_sites_t, stage2_overlay_draw) },
        { "STAGE2_HOLE_BG_END",         "8B 47 74 33 DB 85 C0 7E 72 8D 8F 9C 00 00 00 89 4D 08 8B FF 53 56 8B CF E8", 0, offsetof(zc_resolved_sites_t, stage2_hole_bg_end) },
        { "STAGE2_HOLE_DRAW_LOOP",      "8B 47 74 33 DB 85 C0 7E 72 8D 8F 9C 00 00 00 89 4D 08 8B FF 53 56 8B CF E8", 20, offsetof(zc_resolved_sites_t, stage2_hole_draw_loop) },
        { "STAGE2_STATIC_BOARD_DRAW",   "5F 5E 5B 8B E5 5D C2 04 00 55 8B EC 5D E9 ?? ?? ?? ?? 90 90 90 90 90 90 90 55 8B EC 56 8B 75 08", 13, offsetof(zc_resolved_sites_t, stage2_static_board_draw) },
        { "COUNT_FN",                   "8B 91 C0 00 00 00 33 C0 85 D2 74 05 B8 01 00 00 00 8B 91 3C 01 00 00", 0, offsetof(zc_resolved_sites_t, count_fn) },
        { "STAGE1_OPNEW",               "56 8B 74 24 08 EB 10 56 E8", 0, offsetof(zc_resolved_sites_t, stage1_opnew) },
        { "STAGE1_CTOR_HOOK",           "68 2C 01 00 00 E8 ?? ?? ?? ?? 83 C4 04 89 45 08", 0, offsetof(zc_resolved_sites_t, stage1_ctor_hook) },
        { "STAGE1_SWAP_REGION",         "8B 56 68 8B 46 5C 89 56 5C 89 46 68", 0, offsetof(zc_resolved_sites_t, stage1_swap_region) },
        { "STAGE1_DTOR_VA",             "8B 0F 3B CB 74 06 8B 11 6A 01 FF 12", 0, offsetof(zc_resolved_sites_t, stage1_dtor_va) },
        { "STAGE1_HOLEMGR_ALLOC",       "33 C0 68 2C 01 00 00 C6 45 FC 08 89 46 74 E8 ?? ?? ?? ?? 83 C4 04", 2, offsetof(zc_resolved_sites_t, stage1_holemgr_alloc) },
        { "STAGE1_HOLEMGR_CREDITS_ALLOC", "C7 47 08 00 00 00 00 68 2C 01 00 00 C6 45 FC 01", 7, offsetof(zc_resolved_sites_t, stage1_holemgr_credits_alloc) },
        { "STAGE1_HOLEMGR_EH_CTOR",     "68 ?? ?? ?? ?? 6A 03 6A 38 8D 8E 84 00 00 00 51", 5, offsetof(zc_resolved_sites_t, stage1_holemgr_eh_ctor) },
        { "STAGE1_HOLEMGR_EH_DTOR",     "68 ?? ?? ?? ?? 6A 03 6A 38 8D 87 84 00 00 00 50", 5, offsetof(zc_resolved_sites_t, stage1_holemgr_eh_dtor) },
        { "STAGE1_EXTRA1",              "8B 4D 08 8B 0C 01 68 ?? ?? ?? ?? E8", 0, offsetof(zc_resolved_sites_t, stage1_extra1) },
        { "STAGE1_EXTRA2",              "8B 56 04 8B 45 FC 8B 0C 10", 0, offsetof(zc_resolved_sites_t, stage1_extra2) },
        { "STAGE1_EXTRA3_BASE",         "BB 5C 00 00 00 8D 64 24 00 8B 4E 04 8B 0C 0B", 0, offsetof(zc_resolved_sites_t, stage1_extra3_base) },
        { "STAGE1_EXTRA4_BASE",         "BF 5C 00 00 00 8B FF 83 FF 5C", 0, offsetof(zc_resolved_sites_t, stage1_extra4_base) },
        { "CURVE_CTOR",                 "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 51 53 56 8B F1 57 8D 7E 20", 0, offsetof(zc_resolved_sites_t, curve_ctor) },
        { "CURVEDESC_CTOR",             "8B C1 33 C9 89 48 14 C7 40 18 0F 00 00 00 88 48 04 BA 28 00 00 00", 0, offsetof(zc_resolved_sites_t, curvedesc_ctor) },
        { "STR_ASSIGN",                 "55 8B EC 56 8B 75 08 8B C6 57 8D 78 01 8D 49 00 8A 10 40 84 D2 75 F9 2B C7 50 56", 0, offsetof(zc_resolved_sites_t, str_assign) },
        { "CURVE_INIT",                 "55 8B EC 8B 45 08 8B 55 0C 53 56 8B F1 57 8B 7D 10 8B CF 6B C9 7C 89 46 10", 0, offsetof(zc_resolved_sites_t, curve_init) },
        { "STAGE1_CREDITS_TABLE",       "8B 7F 5C 89 7D EC 89 5D E4 0F 8E ?? ?? ?? ?? B8", 15, offsetof(zc_resolved_sites_t, stage1_credits_table) },
        { "STAGE1_CREDITS_COUNT",       "8B 15 ?? ?? ?? ?? 03 FE 41 83 C0 0C 3B CA", 0, offsetof(zc_resolved_sites_t, stage1_credits_count) },
        { "STAGE1_CREDITS_DRAW_HOOK",   "0F 8E ?? ?? ?? ?? 8B 4D 08 56 E8 ?? ?? ?? ?? 8B 55 F0", 6, offsetof(zc_resolved_sites_t, stage1_credits_draw_hook) },
        { "STAGE1_CREDITS_CLICK_HOOK",  "C6 41 1F 01 C2 0C 00 90 90 90 90 90 90 90 90 90 C6 41 1F 00 C2 08 00", 0, offsetof(zc_resolved_sites_t, stage1_credits_click_hook) },
        { "DRAW_IMAGE_RECT",            "55 8B EC 83 EC 24 8B 55 0C 53 8B D9 8B 43 0C", 0, offsetof(zc_resolved_sites_t, draw_image_rect) },
    };

    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); ++i) {
        uint32_t mva = 0;
        if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, table[i].pat, &mva)) {
            set_err(err, err_sz, "Site pattern %s did not match uniquely in .text", table[i].name);
            return false;
        }
        *(uint32_t *)((uint8_t *)out + table[i].field_off) = mva + table[i].hook_off;
    }

    /* Anchor patterns (not exposed directly as sites) */
    uint32_t fla_va = 0, bla_va = 0, zaa_va = 0, fda_va = 0, cca_va = 0;
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "F6 05 ?? ?? ?? ?? 01 8B 35 ?? ?? ?? ?? A1", &fla_va) ||
        !find_unique_aob_in(v->text_data, v->text_size, v->text_va, "33 F6 3B FE C6 45 ?? 01 75 0A 8B 3D", &bla_va) ||
        !find_unique_aob_in(v->text_data, v->text_size, v->text_va, "55 8B EC 8B 45 08 85 C0 75 ?? 8B 0D ?? ?? ?? ?? E8", &zaa_va) ||
        !find_unique_aob_in(v->text_data, v->text_size, v->text_va, "89 4B 0C 8B 0D ?? ?? ?? ?? 51 8B CE", &fda_va) ||
        !find_unique_aob_in(v->text_data, v->text_size, v->text_va, "68 FF FF FF 00 8D 4D D4 E8", &cca_va)) {
        set_err(err, err_sz, "One of Credits/App anchor signatures failed unique match");
        return false;
    }
    fda_va += 3;

    /* Semantic checks using zc_x86_decode */
    zc_x86_insn_t insns[64];
    size_t n;

    n = disasm_window(v, out->curve_ctor, 0x60, insns, 64, false);
    bool ok_lea20 = false;
    for (size_t i = 0; i < n; ++i) {
        if (insns[i].mnemonic == ZC_INSN_LEA && insns[i].op_count >= 2 &&
            insns[i].ops[1].type == ZC_OP_MEM && insns[i].ops[1].disp == 0x20) {
            ok_lea20 = true;
            break;
        }
    }
    if (n == 0 || insns[0].mnemonic != ZC_INSN_PUSH || !ok_lea20) {
        set_err(err, err_sz, "CURVE_CTOR at 0x%08X failed x86 semantic check", out->curve_ctor);
        return false;
    }

    n = disasm_window(v, out->curvedesc_ctor, 0x40, insns, 64, false);
    bool ok_mov0f = false;
    for (size_t i = 0; i < n; ++i) {
        if (insns[i].mnemonic == ZC_INSN_MOV && insns[i].op_count >= 2 &&
            insns[i].ops[1].type == ZC_OP_IMM && insns[i].ops[1].imm == 0x0F) {
            ok_mov0f = true;
            break;
        }
    }
    if (n == 0 || insns[0].mnemonic != ZC_INSN_MOV || !ok_mov0f) {
        set_err(err, err_sz, "CURVEDESC_CTOR at 0x%08X failed x86 semantic check", out->curvedesc_ctor);
        return false;
    }

    n = disasm_window(v, out->str_assign, 0x30, insns, 64, false);
    bool ok_test_dl = false, ok_ret4 = false;
    for (size_t i = 0; i < n; ++i) {
        if (insns[i].mnemonic == ZC_INSN_TEST && insns[i].op_size == 1 &&
            insns[i].ops[0].type == ZC_OP_REG && insns[i].ops[0].reg == ZC_REG_EDX) {
            ok_test_dl = true;
        }
        if (insns[i].mnemonic == ZC_INSN_RET && insns[i].op_count >= 1 &&
            insns[i].ops[0].type == ZC_OP_IMM && insns[i].ops[0].imm == 4) {
            ok_ret4 = true;
        }
    }
    if (n == 0 || insns[0].mnemonic != ZC_INSN_PUSH || !ok_test_dl || !ok_ret4) {
        set_err(err, err_sz, "STR_ASSIGN at 0x%08X failed x86 semantic check", out->str_assign);
        return false;
    }

    n = disasm_window(v, out->curve_init, 0x40, insns, 64, false);
    bool ok_imul7c = false, ok_leaac = false;
    for (size_t i = 0; i < n; ++i) {
        if (insns[i].mnemonic == ZC_INSN_IMUL &&
            ((insns[i].op_count >= 2 && insns[i].ops[1].type == ZC_OP_IMM && insns[i].ops[1].imm == 0x7C) ||
             (insns[i].op_count >= 1 && insns[i].ops[0].type == ZC_OP_IMM && insns[i].ops[0].imm == 0x7C))) {
            ok_imul7c = true;
        }
        if (insns[i].mnemonic == ZC_INSN_LEA && insns[i].op_count >= 2 &&
            insns[i].ops[1].type == ZC_OP_MEM && insns[i].ops[1].disp == 0xAC) {
            ok_leaac = true;
        }
    }
    if (n == 0 || insns[0].mnemonic != ZC_INSN_PUSH || !ok_imul7c || !ok_leaac) {
        set_err(err, err_sz, "CURVE_INIT at 0x%08X failed x86 semantic check", out->curve_init);
        return false;
    }

    /* Credits engine extractions */
    n = disasm_window(v, out->stage1_credits_table, 8, insns, 4, false);
    if (n < 1 || insns[0].mnemonic != ZC_INSN_MOV || insns[0].ops[0].type != ZC_OP_REG ||
        insns[0].ops[0].reg != ZC_REG_EAX || insns[0].ops[1].type != ZC_OP_IMM || insns[0].length != 5) {
        set_err(err, err_sz, "STAGE1_CREDITS_TABLE at 0x%08X failed x86 check", out->stage1_credits_table);
        return false;
    }
    out->zcc_table_orig = insns[0].ops[1].imm;

    n = disasm_window(v, out->stage1_credits_count, 8, insns, 4, false);
    if (n < 1 || insns[0].mnemonic != ZC_INSN_MOV || insns[0].ops[0].type != ZC_OP_REG ||
        insns[0].ops[0].reg != ZC_REG_EDX || insns[0].ops[1].type != ZC_OP_MEM || insns[0].length != 6) {
        set_err(err, err_sz, "STAGE1_CREDITS_COUNT at 0x%08X failed x86 check", out->stage1_credits_count);
        return false;
    }
    out->credits_count_ptr = (uint32_t)insns[0].ops[1].disp;

    n = disasm_window(v, out->stage1_credits_draw_hook, 16, insns, 8, false);
    if (n < 3 || insns[0].mnemonic != ZC_INSN_MOV || insns[1].mnemonic != ZC_INSN_PUSH ||
        insns[2].mnemonic != ZC_INSN_CALL || !insns[2].has_imm_va) {
        set_err(err, err_sz, "STAGE1_CREDITS_DRAW_HOOK at 0x%08X failed x86 check", out->stage1_credits_draw_hook);
        return false;
    }
    out->graphics_set_font = insns[2].imm_va;

    n = disasm_window(v, out->stage1_credits_click_hook, 8, insns, 4, false);
    if (n < 2 || insns[0].mnemonic != ZC_INSN_MOV || insns[1].mnemonic != ZC_INSN_RET) {
        set_err(err, err_sz, "STAGE1_CREDITS_CLICK_HOOK at 0x%08X failed x86 check", out->stage1_credits_click_hook);
        return false;
    }

    n = disasm_window(v, out->draw_image_rect, 16, insns, 8, false);
    if (n < 3 || insns[0].mnemonic != ZC_INSN_PUSH || insns[1].mnemonic != ZC_INSN_MOV ||
        insns[2].mnemonic != ZC_INSN_SUB) {
        set_err(err, err_sz, "DRAW_IMAGE_RECT at 0x%08X failed x86 check", out->draw_image_rect);
        return false;
    }

    /* FONT_LOADER_ANCHOR */
    n = disasm_window(v, fla_va, 0x30, insns, 16, false);
    if (n < 7 || insns[1].ops[1].type != ZC_OP_MEM || insns[2].ops[1].type != ZC_OP_MEM ||
        insns[5].ops[1].type != ZC_OP_MEM || insns[6].ops[0].type != ZC_OP_MEM) {
        set_err(err, err_sz, "FONT_LOADER_ANCHOR at 0x%08X decode mismatch", fla_va);
        return false;
    }
    out->font_header = (uint32_t)insns[1].ops[1].disp;
    out->font_name = (uint32_t)insns[2].ops[1].disp;
    out->font_title = (uint32_t)insns[5].ops[1].disp;
    out->original_credits_table = (uint32_t)insns[6].ops[0].disp;

    /* BUTTON_LOADER_ANCHOR -> IMAGE_DIALOG_BUTTON_PTR */
    n = disasm_window(v, bla_va, 0x18, insns, 12, false);
    bool got_bla = false;
    for (size_t i = 0; i < n; ++i) {
        if (insns[i].mnemonic == ZC_INSN_MOV && insns[i].op_count >= 2 &&
            insns[i].ops[0].type == ZC_OP_REG && insns[i].ops[0].reg == ZC_REG_EDI &&
            insns[i].ops[1].type == ZC_OP_MEM) {
            out->image_dialog_button_ptr = (uint32_t)insns[i].ops[1].disp;
            got_bla = true;
            break;
        }
    }
    if (!got_bla) {
        set_err(err, err_sz, "BUTTON_LOADER_ANCHOR at 0x%08X decode failed", bla_va);
        return false;
    }

    /* ZUMA_APP_ANCHOR -> ZUMA_APP_PTR */
    n = disasm_window(v, zaa_va, 0x18, insns, 12, false);
    bool got_zaa = false;
    for (size_t i = 0; i < n; ++i) {
        if (insns[i].mnemonic == ZC_INSN_MOV && insns[i].op_count >= 2 &&
            insns[i].ops[0].type == ZC_OP_REG && insns[i].ops[0].reg == ZC_REG_ECX &&
            insns[i].ops[1].type == ZC_OP_MEM) {
            out->zuma_app_ptr = (uint32_t)insns[i].ops[1].disp;
            got_zaa = true;
            break;
        }
    }
    if (!got_zaa) {
        set_err(err, err_sz, "ZUMA_APP_ANCHOR at 0x%08X decode failed", zaa_va);
        return false;
    }

    /* FONT_DIALOG_ANCHOR -> FONT_DIALOG_PTR */
    n = disasm_window(v, fda_va, 8, insns, 4, false);
    if (n < 1 || insns[0].mnemonic != ZC_INSN_MOV || insns[0].ops[0].type != ZC_OP_REG ||
        insns[0].ops[0].reg != ZC_REG_ECX || insns[0].ops[1].type != ZC_OP_MEM) {
        set_err(err, err_sz, "FONT_DIALOG_ANCHOR at 0x%08X decode failed", fda_va);
        return false;
    }
    out->font_dialog_ptr = (uint32_t)insns[0].ops[1].disp;

    /* CREDITS_COLOR_ANCHOR -> GRAPHICS_SET_COLOR (2nd call) */
    n = disasm_window(v, cca_va, 30, insns, 16, false);
    int call_idx = 0;
    bool got_cca = false;
    for (size_t i = 0; i < n; ++i) {
        if (insns[i].mnemonic == ZC_INSN_CALL && insns[i].has_imm_va) {
            call_idx++;
            if (call_idx == 2) {
                out->graphics_set_color = insns[i].imm_va;
                got_cca = true;
                break;
            }
        }
    }
    if (!got_cca) {
        set_err(err, err_sz, "CREDITS_COLOR_ANCHOR at 0x%08X decode failed", cca_va);
        return false;
    }

    /* Structural hook instruction boundary checks */
    struct { uint32_t va; int sz; const char *name; } bchecks[] = {
        { out->stage2_hole_hook1, 6, "STAGE2_HOLE_HOOK1" },
        { out->stage2_hole_hook2, 6, "STAGE2_HOLE_HOOK2" },
        { out->stage2_hole_hook3, 6, "STAGE2_HOLE_HOOK3" },
        { out->stage2_overlay_draw, 6, "STAGE2_OVERLAY_DRAW" },
        { out->stage2_hole_bg_end, 5, "STAGE2_HOLE_BG_END" },
        { out->stage2_hole_draw_loop, 9, "STAGE2_HOLE_DRAW_LOOP" },
        { out->stage2_static_board_draw, 5, "STAGE2_STATIC_BOARD_DRAW" },
        { out->stage1_holemgr_credits_alloc, 5, "STAGE1_HOLEMGR_CREDITS_ALLOC" },
        { out->stage1_credits_table, 5, "STAGE1_CREDITS_TABLE" },
        { out->stage1_credits_draw_hook, 9, "STAGE1_CREDITS_DRAW_HOOK" },
        { out->stage1_credits_click_hook, 7, "STAGE1_CREDITS_CLICK_HOOK" },
    };
    for (size_t i = 0; i < sizeof(bchecks) / sizeof(bchecks[0]); ++i) {
        if (!check_insn_boundary(v, bchecks[i].va, bchecks[i].sz, bchecks[i].name, err, err_sz)) {
            return false;
        }
    }

    /* EXTRA3 derived sites */
    n = disasm_window(v, out->stage1_extra3_base, 0x40, insns, 64, false);
    int s_idx = 0;
    uint32_t e3_sub3 = 0;
    for (size_t i = 0; i < n; ++i) {
        if (insns[i].mnemonic == ZC_INSN_MOV && insns[i].op_count >= 2 &&
            insns[i].ops[0].type == ZC_OP_REG && insns[i].ops[1].type == ZC_OP_MEM &&
            insns[i].ops[1].base == ZC_REG_ESI && insns[i].ops[1].index == ZC_REG_NONE &&
            insns[i].ops[1].disp == 4 && s_idx < 2) {
            out->stage1_extra3_sub[s_idx++] = insns[i].address;
        } else if (insns[i].mnemonic == ZC_INSN_ADD && insns[i].op_count >= 2 &&
                   insns[i].ops[0].type == ZC_OP_REG && insns[i].ops[0].reg == ZC_REG_EBX &&
                   insns[i].ops[1].type == ZC_OP_IMM && insns[i].ops[1].imm == 4) {
            e3_sub3 = insns[i].address;
        }
    }
    if (s_idx != 2 || e3_sub3 == 0) {
        set_err(err, err_sz, "Failed to resolve EXTRA3 derived instructions");
        return false;
    }
    out->stage1_extra3_sub[2] = e3_sub3;

    /* EXTRA4 derived sites */
    n = disasm_window(v, out->stage1_extra4_base, 0x40, insns, 64, false);
    uint32_t e4_1 = 0, e4_2 = 0, e4_3 = 0;
    for (size_t i = 0; i < n; ++i) {
        if (insns[i].mnemonic == ZC_INSN_CMP && insns[i].op_count >= 2 &&
            insns[i].ops[0].type == ZC_OP_REG && insns[i].ops[0].reg == ZC_REG_EDI &&
            insns[i].ops[1].type == ZC_OP_IMM && insns[i].ops[1].imm == 0x5C && !e4_1) {
            e4_1 = insns[i].address;
        } else if (insns[i].mnemonic == ZC_INSN_MOV && insns[i].op_count >= 2 &&
                   insns[i].ops[0].type == ZC_OP_REG && insns[i].ops[1].type == ZC_OP_MEM &&
                   insns[i].ops[1].base == ZC_REG_ESI && insns[i].ops[1].index == ZC_REG_NONE &&
                   insns[i].ops[1].disp == 4 && !e4_2) {
            e4_2 = insns[i].address;
        } else if (insns[i].mnemonic == ZC_INSN_ADD && insns[i].op_count >= 2 &&
                   insns[i].ops[0].type == ZC_OP_REG && insns[i].ops[0].reg == ZC_REG_EDI &&
                   insns[i].ops[1].type == ZC_OP_IMM && insns[i].ops[1].imm == 4 && !e4_3) {
            e4_3 = insns[i].address;
        }
    }
    if (!e4_1 || !e4_2 || !e4_3) {
        set_err(err, err_sz, "Failed to resolve EXTRA4 derived instructions");
        return false;
    }
    out->stage1_extra4_sub[0] = e4_1;
    out->stage1_extra4_sub[1] = e4_2;
    out->stage1_extra4_sub[2] = e4_3;

    /* Staging sites in FUN_00418c40 */
    uint32_t stg_va = 0;
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va,
            "8B 8E FC 00 00 00 53 51 8B 4E 78 E8 ?? ?? ?? ?? 33 C9", &stg_va)) {
        set_err(err, err_sz, "Staging anchor not uniquely matched");
        return false;
    }
    zc_x86_insn_t stg_insns[256];
    size_t n_stg = disasm_window(v, stg_va, 0x200, stg_insns, 256, false);
    int stg_cnt = 0;
    for (size_t i = 0; i < n_stg; ++i) {
        if (stg_insns[i].mnemonic == ZC_INSN_LEA && stg_insns[i].op_count >= 2 &&
            stg_insns[i].ops[1].type == ZC_OP_MEM && stg_insns[i].ops[1].base == ZC_REG_ESI &&
            stg_insns[i].ops[1].index == ZC_REG_NONE && stg_insns[i].ops[1].disp == 0x68) {
            if (stg_cnt < 3) out->stage1_staging[stg_cnt] = stg_insns[i].address;
            stg_cnt++;
        }
    }
    if (stg_cnt != 3) {
        set_err(err, err_sz, "Expected 3 staging sites, found %d", stg_cnt);
        return false;
    }

    /* 11 Function anchors -> 19 active sites + 4 clamp sites */
    struct { const char *name; const char *pat; int32_t off; int exp_cnt; } fn_anchors[] = {
        { "FUN_00407fa0", "55 8B EC 8B 45 08 53 8B 5D 0C 56 57 8B 7D 10 57", 0, 1 },
        { "FUN_004090d0", "55 8B EC 83 EC 54 53 56 8B F1 8B 86 68 02 00 00", 0, 2 },
        { "FUN_00409360", "55 8B EC 83 EC 10 53 8B 5D 08 56 8B F1 8B 4E 74", 0, 1 },
        { "FUN_00413ba0", "55 8B EC 83 EC 1C 53 56 8B F1 8B 86 B0 00 00 00", 0, 1 },
        { "FUN_00416b20", "64 89 25 00 00 00 00 83 EC 3C A1 ?? ?? ?? ?? 33 45 04 53 56 57 8B 7D 08", -0x11, 1 },
        { "FUN_004172f0", "55 8B EC 56 8B F1 8B 4D 08 57 E8 ?? ?? ?? ?? 85 C0", 0, 1 },
        { "FUN_0041a500", "64 89 25 00 00 00 00 83 EC 40 53 56 33 DB 57", -0x11, 1 },
        { "FUN_0041c460", "64 89 25 00 00 00 00 83 EC 38 8B 45 08 53 56 8B F1", -0x11, 2 },
        { "FUN_00421430", "56 8B F1 8B 86 B4 00 00 00 57 C6 80 50 06 00 00", 0, 3 },
        { "FUN_00421930", "55 8B EC 51 53 8B D9 8B 83 64 02 00 00 85 C0 89", 0, 3 },
        { "FUN_00421a10", "55 8B EC 51 53 56 8B F1 8B 8E 68 02 00 00 57 E8", 0, 3 },
    };

    zc_x86_insn_t fn_insns[1024];
    int active_idx = 0;

    for (size_t a = 0; a < sizeof(fn_anchors) / sizeof(fn_anchors[0]); ++a) {
        uint32_t mva = 0;
        if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, fn_anchors[a].pat, &mva)) {
            set_err(err, err_sz, "Function anchor %s failed unique match", fn_anchors[a].name);
            return false;
        }
        uint32_t fn_va = (uint32_t)((int32_t)mva + fn_anchors[a].off);
        size_t nf = disasm_window(v, fn_va, 0x1000, fn_insns, 1024, true);

        int fn_cnt = 0;
        for (size_t i = 0; i < nf; ++i) {
            bool match = false;
            if (fn_insns[i].mnemonic == ZC_INSN_LEA && fn_insns[i].op_count >= 2 &&
                fn_insns[i].ops[1].type == ZC_OP_MEM && fn_insns[i].ops[1].disp == 0x5C &&
                fn_insns[i].ops[1].index == ZC_REG_NONE &&
                (fn_insns[i].ops[1].base == ZC_REG_ESI || fn_insns[i].ops[1].base == ZC_REG_EBX)) {
                match = true;
            } else if (fn_insns[i].mnemonic == ZC_INSN_ADD && fn_insns[i].op_count >= 2 &&
                       fn_insns[i].ops[0].type == ZC_OP_REG && fn_insns[i].ops[0].reg == ZC_REG_EBX &&
                       fn_insns[i].ops[1].type == ZC_OP_IMM && fn_insns[i].ops[1].imm == 0x5C) {
                match = true;
            }
            if (match) {
                if (active_idx < 19) out->stage1_active[active_idx++] = fn_insns[i].address;
                fn_cnt++;
            }
        }
        if (fn_cnt != fn_anchors[a].exp_cnt) {
            set_err(err, err_sz, "%s: expected %d active sites, found %d", fn_anchors[a].name, fn_anchors[a].exp_cnt, fn_cnt);
            return false;
        }

        if (strcmp(fn_anchors[a].name, "FUN_00413ba0") == 0) {
            size_t store9c = nf;
            for (size_t i = 0; i < nf; ++i) {
                if (fn_insns[i].mnemonic == ZC_INSN_MOV && fn_insns[i].op_count >= 2 &&
                    fn_insns[i].ops[0].type == ZC_OP_MEM && fn_insns[i].ops[0].base == ZC_REG_ESI &&
                    fn_insns[i].ops[0].disp == 0x9C && fn_insns[i].ops[0].index == ZC_REG_NONE) {
                    store9c = i;
                    break;
                }
            }
            if (store9c >= nf) {
                set_err(err, err_sz, "FUN_00413ba0: [esi+0x9C] write not found");
                return false;
            }
            int ca = 0, cb = 0;
            for (size_t i = store9c + 1; i + 1 < nf; ++i) {
                if (fn_insns[i].mnemonic == ZC_INSN_MOV && fn_insns[i].op_count >= 2 &&
                    fn_insns[i].ops[0].type == ZC_OP_REG && fn_insns[i].ops[1].type == ZC_OP_MEM &&
                    fn_insns[i].ops[1].base == ZC_REG_ESI && fn_insns[i].ops[1].disp == 0x8C &&
                    fn_insns[i].ops[1].index == ZC_REG_NONE && fn_insns[i].length == 6) {
                    zc_x86_mnemonic_t nm = fn_insns[i + 1].mnemonic;
                    if (nm == ZC_INSN_XOR || nm == ZC_INSN_INC || nm == ZC_INSN_SUB ||
                        nm == ZC_INSN_ADD || nm == ZC_INSN_CMP) {
                        if (fn_insns[i].ops[0].reg == ZC_REG_ECX) {
                            out->stage2_treasure_clamp_a = fn_insns[i].address;
                            ca++;
                        } else if (fn_insns[i].ops[0].reg == ZC_REG_EAX) {
                            out->stage2_treasure_clamp_b = fn_insns[i].address;
                            cb++;
                        }
                    }
                }
            }
            if (ca != 1 || cb != 1) {
                set_err(err, err_sz, "FUN_00413ba0 clamp sites count mismatch (%d, %d)", ca, cb);
                return false;
            }
        } else if (strcmp(fn_anchors[a].name, "FUN_00421a10") == 0) {
            int cda = 0, cdb = 0;
            for (size_t i = 0; i + 1 < nf; ++i) {
                if (fn_insns[i].mnemonic == ZC_INSN_MOV && fn_insns[i].op_count >= 2 &&
                    fn_insns[i].ops[0].type == ZC_OP_REG && fn_insns[i].ops[1].type == ZC_OP_MEM &&
                    fn_insns[i].ops[1].base == ZC_REG_ESI && fn_insns[i].ops[1].disp == 0x8C &&
                    fn_insns[i].ops[1].index == ZC_REG_NONE && fn_insns[i].length == 6) {
                    if (fn_insns[i].ops[0].reg == ZC_REG_ECX &&
                        fn_insns[i + 1].mnemonic == ZC_INSN_XOR &&
                        fn_insns[i + 1].ops[0].reg == ZC_REG_EDX &&
                        fn_insns[i + 1].ops[1].reg == ZC_REG_EDX) {
                        out->stage2_descreset_clamp_a = fn_insns[i].address;
                        cda++;
                    } else if (fn_insns[i].ops[0].reg == ZC_REG_EAX &&
                               fn_insns[i + 1].mnemonic == ZC_INSN_INC &&
                               fn_insns[i + 1].ops[0].reg == ZC_REG_EDX) {
                        out->stage2_descreset_clamp_b = fn_insns[i].address;
                        cdb++;
                    }
                }
            }
            if (cda != 1 || cdb != 1) {
                set_err(err, err_sz, "FUN_00421a10 clamp sites count mismatch (%d, %d)", cda, cdb);
                return false;
            }
        }
    }

    if (active_idx != 19) {
        set_err(err, err_sz, "Expected 19 STAGE1_ACTIVE sites, got %d", active_idx);
        return false;
    }
    return true;
}

/* ---- Part 2: ExtraColor dynamic resolution (Full build) ---- */

static bool find_unique_u32_in_range(
    const sec_views_t *v, uint32_t fn_va, uint32_t search_len,
    uint32_t target_val, uint32_t *out_vas, int exp_cnt
) {
    const uint8_t *ptr = NULL;
    size_t avail = 0;
    if (!va_to_text_slice(v, fn_va, &ptr, &avail)) return false;
    if (avail > search_len) avail = search_len;

    uint8_t needle[4];
    memcpy(needle, &target_val, 4);

    int found = 0;
    size_t pos = 0;
    while (pos + 4 <= avail) {
        const uint8_t *m = find_mem(ptr + pos, avail - pos, needle, 4);
        if (!m) break;
        if (found < exp_cnt) {
            out_vas[found] = fn_va + (uint32_t)(m - ptr);
        }
        found++;
        pos = (size_t)(m - ptr) + 4;
    }
    return found == exp_cnt;
}

static bool resolve_extracolor_sites(
    const zc_pe_t *pe, const sec_views_t *v, zc_resolved_sites_t *out, char *err, size_t err_sz
) {
    out->has_extracolor = false;

    uint32_t ext_anchor = 0;
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va,
            "B9 0E 00 00 00 33 D2 F3 A6 75 ?? 8B 45 08 50 E8", &ext_anchor)) {
        set_err(err, err_sz, "ExtraColor EXTRACT_SITE signature failed");
        return false;
    }
    out->ec_extract_site = ext_anchor + 14; /* push eax; call VANILLA_EXTRACT */
    const uint8_t *ext_ptr = NULL;
    size_t ext_avail = 0;
    if (!va_to_text_slice(v, out->ec_extract_site, &ext_ptr, &ext_avail) || ext_avail < 6 ||
        ext_ptr[0] != 0x50 || ext_ptr[1] != 0xE8) {
        set_err(err, err_sz, "ExtraColor EXTRACT_SITE bytes mismatch");
        return false;
    }
    out->ec_vanilla_extract = out->ec_extract_site + 6 + (uint32_t)rd_i32(ext_ptr + 2);

    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va,
            "55 8B EC 8B 45 08 8B 0C 85 ?? ?? ?? ?? 8B 01 5D C3", &out->ec_get_image)) {
        set_err(err, err_sz, "ExtraColor GET_IMAGE signature failed");
        return false;
    }
    const uint8_t *gi_ptr = NULL;
    size_t gi_avail = 0;
    if (!va_to_text_slice(v, out->ec_get_image, &gi_ptr, &gi_avail) || gi_avail < 13) {
        set_err(err, err_sz, "ExtraColor GET_IMAGE slice failed");
        return false;
    }
    uint32_t res_ptr_table = rd_u32(gi_ptr + 9);

    static const uint32_t ID_ROWS[6][6] = {
        { 0x4D, 0x4E, 0x4F, 0x50, 0x51, 0x52 },
        { 0x56, 0x57, 0x58, 0x59, 0x5A, 0x5B },
        { 0x5C, 0x5D, 0x5E, 0x5F, 0x60, 0x61 },
        { 0x62, 0x63, 0x64, 0x65, 0x66, 0x67 },
        { 0x6A, 0x6B, 0x6C, 0x6D, 0x6E, 0x6F },
        { 0x70, 0x71, 0x72, 0x73, 0x74, 0x75 },
    };
    for (int k = 0; k < 6; ++k) {
        for (int c = 0; c < 6; ++c) {
            DWORD off = zc_pe_va_to_offset(pe, res_ptr_table + ID_ROWS[k][c] * 4);
            if (off == (DWORD)-1 || off + 4 > pe->size) {
                set_err(err, err_sz, "ExtraColor g_ResPtrTable VA 0x%08X invalid", res_ptr_table);
                return false;
            }
            out->ec_vanilla_globals[k][c] = rd_u32(pe->data + off);
        }
    }

    /* 4 Vanilla 24-byte palettes in .data */
    static const uint32_t OLD_PAL_WORDS[4][6] = {
        { 0x001980ff, 0x00ffff00, 0x00ff0000, 0x0000ff00, 0x00ff00ff, 0x00ffffff },
        { 0x0080ffff, 0x00ffff40, 0x00ffaaaa, 0x0080ff80, 0x00ff80ff, 0x00ffffff },
        { 0x00231679, 0x0060510a, 0x00a00f14, 0x00204422, 0x00561643, 0x00381b22 },
        { 0x002d8bff, 0x00ffff00, 0x00ff0000, 0x0000ff00, 0x00ff00ff, 0x00ffffff },
    };
    if (!v->data_sec) {
        set_err(err, err_sz, "Section .data not found for ExtraColor palettes");
        return false;
    }
    for (int p = 0; p < 4; ++p) {
        const uint8_t *m = find_mem(v->data_sec, v->data_size, (const uint8_t *)OLD_PAL_WORDS[p], 24);
        if (!m) {
            set_err(err, err_sz, "ExtraColor vanilla palette %d not found in .data", p);
            return false;
        }
        if (find_mem(m + 4, v->data_size - (size_t)(m + 4 - v->data_sec), (const uint8_t *)OLD_PAL_WORDS[p], 24)) {
            set_err(err, err_sz, "ExtraColor vanilla palette %d matched multiple times in .data", p);
            return false;
        }
        out->ec_old_pal[p] = v->data_va + (uint32_t)(m - v->data_sec);
    }

    /* 8 Image Lookup sites */
    struct {
        const char *pat;
        uint32_t    hook_off;
        uint8_t     len;
        uint8_t     pre[4];
        uint8_t     pre_len;
        uint8_t     kind;
    } img_defs[8] = {
        { "8B 47 08 83 C0 4D 50 E8 ?? ?? ?? ?? DB 45 08", 3, 9,  {0x50}, 1, 0 },
        { "8B 46 08 83 C0 4D 50 E8 ?? ?? ?? ?? 8B 48 0C", 3, 9,  {0x50}, 1, 0 },
        { "85 C9 75 ?? 53 56 83 C0 4D 57 50 E8 ?? ?? ?? ?? 8B F0 8B 46 08", 6, 10, {0x57, 0x50}, 2, 0 },
        { "8B 4E 08 53 83 C1 4D 57 51 E8", 4, 10, {0x57, 0x51}, 2, 0 },
        { "85 C0 75 ?? 8D 47 70 56 50 E8 ?? ?? ?? ?? 8B F0 8B 46 08", 4, 10, {0x56, 0x57}, 2, 2 },
        { "8B 47 08 83 C0 6A 50 E8 ?? ?? ?? ?? 8B F0 8B 46 04 99", 3, 9,  {0x50}, 1, 1 },
        { "8B 57 08 83 C2 70 52 E8 ?? ?? ?? ?? D9 45 F8", 3, 9,  {0x52}, 1, 2 },
        { "8B 4D 0C 56 03 C1 57 50 E8 ?? ?? ?? ?? 8B 4D 10", 4, 9,  {0x57, 0x50}, 2, 3 },
    };
    for (int i = 0; i < 8; ++i) {
        uint32_t mva = 0;
        if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, img_defs[i].pat, &mva)) {
            set_err(err, err_sz, "ExtraColor IMG_SITE %d failed unique match", i);
            return false;
        }
        uint32_t sva = mva + img_defs[i].hook_off;
        const uint8_t *sp = NULL;
        size_t savail = 0;
        if (!va_to_text_slice(v, sva, &sp, &savail) || savail < img_defs[i].len ||
            sp[img_defs[i].len - 5] != 0xE8) {
            set_err(err, err_sz, "ExtraColor IMG_SITE %d does not end with E8 call", i);
            return false;
        }
        uint32_t cal_tgt = sva + img_defs[i].len + (uint32_t)rd_i32(sp + img_defs[i].len - 4);
        if (cal_tgt != out->ec_get_image) {
            set_err(err, err_sz, "ExtraColor IMG_SITE %d calls 0x%08X != GET_IMAGE 0x%08X", i, cal_tgt, out->ec_get_image);
            return false;
        }
        out->ec_img_sites[i].va = sva;
        out->ec_img_sites[i].len = img_defs[i].len;
        memcpy(out->ec_img_sites[i].prefix, img_defs[i].pre, 4);
        out->ec_img_sites[i].prefix_len = img_defs[i].pre_len;
        out->ec_img_sites[i].kind = img_defs[i].kind;
    }

    /* Sentinel */
    uint32_t sent_va = 0;
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "C7 40 38 04 00 00 00", &sent_va)) {
        set_err(err, err_sz, "ExtraColor SENTINEL failed unique match");
        return false;
    }
    out->ec_sentinel_off = (uint32_t)(v->text_raw_off + (sent_va - v->text_va));

    /* Colors Loop + Mode test */
    uint32_t loop_va = 0;
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va,
            "85 C0 7E 0E 81 C7 E4 00 00 00 89 37 83 C7 7C 48 75 F8", &loop_va)) {
        set_err(err, err_sz, "ExtraColor LOOP_PAT failed unique match");
        return false;
    }
    out->ec_loop_va = loop_va;
    out->ec_loop_off = (uint32_t)(v->text_raw_off + (loop_va - v->text_va));

    size_t loop_t_off = (size_t)(loop_va - v->text_va);
    size_t fn_start = (loop_t_off >= 0x300) ? (loop_t_off - 0x300) : 0;
    bool found_mode = false;
    for (size_t i = fn_start; i + 8 <= loop_t_off; ++i) {
        if (v->text_data[i] == 0x8B &&
            ((v->text_data[i + 1] >= 0x80 && v->text_data[i + 1] <= 0x83) ||
             (v->text_data[i + 1] >= 0x85 && v->text_data[i + 1] <= 0x87)) &&
            v->text_data[i + 2] == 0x7C && v->text_data[i + 3] == 0x01 &&
            v->text_data[i + 4] == 0x00 && v->text_data[i + 5] == 0x00 &&
            v->text_data[i + 6] == 0x85 && v->text_data[i + 7] == 0xC0) {
            out->ec_mode_va = v->text_va + (uint32_t)i;
            out->ec_mode_off = (uint32_t)(v->text_raw_off + i);
            found_mode = true;
            break;
        }
    }
    if (!found_mode) {
        set_err(err, err_sz, "ExtraColor MODE_RE not found before LOOP_PAT");
        return false;
    }

    /* Particle cache, powerup rotation cache, bomb light rotation cache, cleanup loops */
    uint32_t fn_part_va = 0, fn_purot_va = 0, fn_blrot_va = 0, fn_clean_va = 0;
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va,
            "83 EC 14 8B 45 08 8B 0C 85 ?? ?? ?? ?? 85 C9", &fn_part_va) ||
        !find_unique_aob_in(v->text_data, v->text_size, v->text_va,
            "83 EC 10 8B 45 08 8D 04 40 57 8D 3C 41", &fn_purot_va) ||
        !find_unique_aob_in(v->text_data, v->text_size, v->text_va,
            "83 EC 14 8B 04 BD ?? ?? ?? ?? 85 C0 75 ?? 8D 47 70", &fn_blrot_va) ||
        !find_unique_aob_in(v->text_data, v->text_size, v->text_va,
            "53 56 57 33 F6 33 FF EB", &fn_clean_va)) {
        set_err(err, err_sz, "ExtraColor 2D rotation cache function signatures failed");
        return false;
    }

    const uint8_t *fp = NULL, *fpu = NULL, *fbl = NULL;
    size_t av = 0;
    if (!va_to_text_slice(v, fn_part_va, &fp, &av) || av < 16 ||
        !va_to_text_slice(v, fn_purot_va, &fpu, &av) || av < 24 ||
        !va_to_text_slice(v, fn_blrot_va, &fbl, &av) || av < 16) {
        set_err(err, err_sz, "ExtraColor cache function slice error");
        return false;
    }
    uint32_t part_old = rd_u32(fp + 9);
    out->ec_purot_stride_va = fn_purot_va + 6;
    if (fpu[13] != 0x8B || fpu[14] != 0x04 || fpu[15] != 0xBD) {
        set_err(err, err_sz, "ExtraColor purot base ref opcode mismatch");
        return false;
    }
    uint32_t purot_old = rd_u32(fpu + 16);
    uint32_t blrot_old = rd_u32(fbl + 6);

    if (!find_unique_u32_in_range(v, fn_part_va, 0xA0, part_old, out->ec_part_ref_vas, 3) ||
        !find_unique_u32_in_range(v, fn_purot_va, 0x80, purot_old, out->ec_purot_ref_vas, 3) ||
        !find_unique_u32_in_range(v, fn_blrot_va, 0x80, blrot_old, out->ec_blrot_ref_vas, 3)) {
        set_err(err, err_sz, "ExtraColor failed to find all 3 global refs in cache functions");
        return false;
    }

    /* Cleanup loop refs inside fn_clean_va */
    if (!find_unique_u32_in_range(v, fn_clean_va, 0x80, part_old, out->ec_clean_part_vas, 2) ||
        !find_unique_u32_in_range(v, fn_clean_va, 0x80, blrot_old, out->ec_clean_blrot_vas, 2) ||
        !find_unique_u32_in_range(v, fn_clean_va, 0x80, purot_old, &out->ec_clean_purot_va, 1)) {
        set_err(err, err_sz, "ExtraColor failed to locate cleanup loop pointers");
        return false;
    }

    zc_x86_insn_t cl_insns[64];
    size_t ncl = disasm_window(v, fn_clean_va, 0x80, cl_insns, 64, true);
    uint32_t stride_va = 0, cmp_va = 0;
    for (size_t i = 0; i < ncl; ++i) {
        if (cl_insns[i].mnemonic == ZC_INSN_ADD && cl_insns[i].op_count >= 2 &&
            cl_insns[i].ops[0].type == ZC_OP_REG && cl_insns[i].ops[0].reg == ZC_REG_ESI &&
            cl_insns[i].ops[1].type == ZC_OP_IMM && cl_insns[i].ops[1].imm == 0x18 &&
            cl_insns[i].length == 3) {
            stride_va = cl_insns[i].address + 2;
        } else if (cl_insns[i].mnemonic == ZC_INSN_CMP && cl_insns[i].op_count >= 2 &&
                   cl_insns[i].ops[0].type == ZC_OP_REG && cl_insns[i].ops[0].reg == ZC_REG_EDI &&
                   cl_insns[i].ops[1].type == ZC_OP_IMM && cl_insns[i].ops[1].imm == 0x18 &&
                   cl_insns[i].length == 3) {
            cmp_va = cl_insns[i].address + 2;
        }
    }
    if (!stride_va || !cmp_va) {
        set_err(err, err_sz, "ExtraColor failed to locate cleanup loop 0x18 strides");
        return false;
    }
    out->ec_clean_stride_byte_va = stride_va;
    out->ec_clean_cmp_byte_va = cmp_va;
    out->has_extracolor = true;
    return true;
}

/* ---- Part 3: AnimHook & Image Hierarchy dynamic resolution ---- */

static bool resolve_img_hierarchy_sites(
    const sec_views_t *v, zc_resolved_sites_t *out, char *err, size_t err_sz
) {
    out->has_img_hier = false;
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va,
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC 28 01 00 00 A1 ?? ?? ?? ?? 33 45 04 53 56 8B 75 08",
            &out->anim_loadimg_va)) {
        set_err(err, err_sz, "ImageLib::GetImage signature failed");
        return false;
    }

    size_t gi_off = (size_t)(out->anim_loadimg_va - v->text_va);
    size_t win_sz = (gi_off + 0x320 <= v->text_size) ? 0x320 : (v->text_size - gi_off);
    uint32_t jpg_base = 0, png_base = 0;

    if (!find_unique_aob_in(v->text_data + gi_off, win_sz, out->anim_loadimg_va,
            "83 7D E0 10 8B 45 CC C7 45 E4 00 00 00 00 73 03 8D 45 CC 68 ?? ?? ?? ?? 50 E8",
            &jpg_base) ||
        !find_unique_aob_in(v->text_data + gi_off, win_sz, out->anim_loadimg_va,
            "83 7D E0 10 8B 45 CC 73 03 8D 45 CC 68 ?? ?? ?? ?? 50 E8",
            &png_base)) {
        set_err(err, err_sz, "ImageLib::GetImage JPG/PNG branch AOB failed");
        return false;
    }

    out->img_jpg_p1_va   = jpg_base + 20u;
    out->img_jpg_p2_va   = jpg_base + 45u;
    out->img_jpg_call_va = jpg_base + 70u;
    out->img_png_p1_va   = png_base + 13u;
    out->img_png_p2_va   = png_base + 38u;
    out->img_png_call_va = png_base + 63u;
    out->has_img_hier    = true;
    return true;
}

static bool resolve_animhook_sites(
    const zc_pe_t *pe, const sec_views_t *v, zc_resolved_sites_t *out, char *err, size_t err_sz
) {
    (void)pe;
    out->has_animhook = false;

    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va,
            "8B 47 4C 6A 00 6A 00 50 8B CE E8 ?? ?? ?? ?? 8B 47 74 33 DB", &out->anim_hook_va)) {
        set_err(err, err_sz, "AnimHook HOOK_VA signature failed");
        return false;
    }
    if (!out->anim_loadimg_va && !resolve_img_hierarchy_sites(v, out, err, err_sz)) {
        return false;
    }
    /* Locate BitsChanged near or across .text */
    uint32_t bits_va = 0;
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va,
            "56 8B F1 E8 ?? ?? ?? ?? 8B 46 48 85 C0 74 06 8B 08 50 FF 51 08 C7 46 48 00 00 00 00 5E C3", &bits_va)) {
        set_err(err, err_sz, "AnimHook BITS_VA signature failed");
        return false;
    }
    out->anim_bits_va = bits_va;
    out->has_animhook = true;
    return true;
}

/* ---- Part 4: CustomMap dynamic resolution ---- */

static bool resolve_custommap_sites(
    const sec_views_t *v, zc_resolved_sites_t *out, char *err, size_t err_sz
) {
    /* 1. SyncLevel: scan 83 FB 0C occurrences */
    static const uint8_t pat_83fb0c[] = { 0x83, 0xFB, 0x0C };
    int sync_matches = 0;
    size_t pos = 0;
    while (pos + 3 <= v->text_size) {
        const uint8_t *m = find_mem(v->text_data + pos, v->text_size - pos, pat_83fb0c, 3);
        if (!m) break;
        size_t off = (size_t)(m - v->text_data);
        uint32_t va = v->text_va + (uint32_t)off;

        zc_x86_insn_t insns[128];
        size_t n = disasm_window(v, va, 250, insns, 128, false);
        for (size_t i = 0; i < n; ++i) {
            if (insns[i].mnemonic == ZC_INSN_CMP && insns[i].op_count >= 2 &&
                insns[i].ops[0].type == ZC_OP_MEM && insns[i].ops[0].base == ZC_REG_ESI &&
                insns[i].ops[0].index == ZC_REG_NONE && insns[i].ops[0].disp == 0xEC &&
                insns[i].ops[1].type == ZC_OP_REG && insns[i].ops[1].reg == ZC_REG_EDX) {
                if (insns[i].length != 6) {
                    set_err(err, err_sz, "CustomMap Site A length mismatch (%d != 6)", insns[i].length);
                    return false;
                }
                uint32_t site_b = 0, fn_b = 0;
                for (size_t j = i + 1; j < n && j < i + 15; ++j) {
                    if (insns[j].mnemonic == ZC_INSN_CALL && insns[j].has_imm_va) {
                        site_b = insns[j].address;
                        fn_b = insns[j].imm_va;
                        break;
                    }
                }
                if (!site_b) {
                    set_err(err, err_sz, "CustomMap Site B not found after Site A");
                    return false;
                }
                uint32_t site_c = 0, target_c = 0;
                uint8_t disp_c[4] = {0};
                uint8_t disp_c_len = 0;
                for (size_t j = i + 1; j + 1 < n && j < i + 35; ++j) {
                    if (insns[j].mnemonic == ZC_INSN_JCC && insns[j].jcc_cc == 4 &&
                        insns[j - 1].mnemonic == ZC_INSN_CMP && insns[j].has_imm_va) {
                        site_c = insns[j].address;
                        target_c = insns[j].imm_va;
                        if (insns[j].length + insns[j + 1].length != 5 || insns[j + 1].length > 4) {
                            set_err(err, err_sz, "CustomMap Site C size mismatch");
                            return false;
                        }
                        disp_c_len = insns[j + 1].length;
                        memcpy(disp_c, insns[j + 1].bytes, disp_c_len);
                        break;
                    }
                }
                if (!site_c) {
                    set_err(err, err_sz, "CustomMap Site C not found after Site A");
                    return false;
                }
                if (sync_matches == 0) {
                    out->cm_site_a = insns[i].address;
                    memcpy(out->cm_disp_bytes_a, insns[i].bytes, 6);
                    out->cm_site_b = site_b;
                    out->cm_fn_b = fn_b;
                    out->cm_site_c = site_c;
                    out->cm_target_c = target_c;
                    out->cm_disp_len_c = disp_c_len;
                    memcpy(out->cm_disp_bytes_c, disp_c, 4);
                }
                sync_matches++;
                break;
            }
        }
        pos = off + 1;
    }
    if (sync_matches != 1) {
        set_err(err, err_sz, "CustomMap SyncLevel pattern matched %d times (expected 1)", sync_matches);
        return false;
    }

    /* 2. Site D via "Survival" string in .rdata + mov edx, <str_va> (BA <va>) in .text */
    const uint8_t *surv_ptr = find_mem(v->rdata_data, v->rdata_size, (const uint8_t *)"Survival\0", 9);
    if (!surv_ptr) {
        set_err(err, err_sz, "CustomMap 'Survival' string not found in .rdata");
        return false;
    }
    uint32_t surv_va = v->rdata_va + (uint32_t)(surv_ptr - v->rdata_data);
    uint8_t mov_edx_surv[5] = { 0xBA, 0, 0, 0, 0 };
    memcpy(mov_edx_surv + 1, &surv_va, 4);

    int d_matches = 0;
    pos = 0;
    while (pos + 5 <= v->text_size) {
        const uint8_t *m = find_mem(v->text_data + pos, v->text_size - pos, mov_edx_surv, 5);
        if (!m) break;
        size_t off = (size_t)(m - v->text_data);
        zc_x86_insn_t insns[64];
        size_t n = disasm_window(v, v->text_va + (uint32_t)off, 150, insns, 64, false);
        int call_cnt = 0;
        const zc_x86_insn_t *draw_call = NULL;
        for (size_t i = 0; i < n; ++i) {
            if (insns[i].mnemonic == ZC_INSN_CALL) {
                call_cnt++;
                if (call_cnt == 3) {
                    draw_call = &insns[i];
                    break;
                }
            }
        }
        if (draw_call && draw_call->length == 5 && draw_call->has_imm_va) {
            bool has_imm_d = false;
            uint32_t imm_val = 0;
            for (size_t i = 0; i < n && insns[i].address < draw_call->address; ++i) {
                if (insns[i].mnemonic == ZC_INSN_ADD && insns[i].op_count >= 2 &&
                    insns[i].ops[0].type == ZC_OP_REG && insns[i].ops[0].reg == ZC_REG_EDX &&
                    insns[i].ops[1].type == ZC_OP_IMM) {
                    imm_val = insns[i].ops[1].imm;
                    has_imm_d = true;
                }
            }
            if (has_imm_d) {
                if (d_matches == 0) {
                    out->cm_site_d = draw_call->address;
                    out->cm_draw_fn = draw_call->imm_va;
                    out->cm_imm_d = imm_val;
                    out->cm_tag_x = 0xAAu + (0xAAu - imm_val);
                }
                d_matches++;
            }
        }
        pos = off + 1;
    }
    if (d_matches != 1) {
        set_err(err, err_sz, "CustomMap Site D pattern matched %d times (expected 1)", d_matches);
        return false;
    }

    /* 3. Site E */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "89 5E 74 88 5E 59 C6 46 5A 01 89 5E 50", &out->cm_site_e)) {
        set_err(err, err_sz, "CustomMap Site E signature failed");
        return false;
    }

    /* 4. Random & Gauntlet InitLevel picker */
    uint32_t init_va = 0;
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "83 E9 05 83 F9 0A", &init_va)) {
        set_err(err, err_sz, "CustomMap InitLevel pattern failed");
        return false;
    }
    zc_x86_insn_t back_insns[48];
    size_t nb = disasm_window(v, init_va - 60, 60, back_insns, 48, false);
    out->cm_fn_get_level_desc = 0;
    for (size_t i = nb; i > 0; --i) {
        if (back_insns[i - 1].mnemonic == ZC_INSN_CALL && back_insns[i - 1].has_imm_va) {
            out->cm_fn_get_level_desc = back_insns[i - 1].imm_va;
            break;
        }
    }
    if (!out->cm_fn_get_level_desc) {
        set_err(err, err_sz, "CustomMap fn_get_level_desc not found");
        return false;
    }

    zc_x86_insn_t fwd_insns[128];
    size_t nf = disasm_window(v, init_va, 350, fwd_insns, 128, false);
    out->cm_site_random = 0;
    out->cm_site_gauntlet = 0;
    for (size_t i = 0; i + 1 < nf; ++i) {
        if (fwd_insns[i].mnemonic == ZC_INSN_CALL && fwd_insns[i].has_imm_va) {
            const zc_x86_insn_t *nx = &fwd_insns[i + 1];
            if (nx->mnemonic == ZC_INSN_MOV && nx->op_count >= 2 &&
                nx->ops[0].type == ZC_OP_REG && nx->ops[0].reg == ZC_REG_EDI &&
                nx->ops[1].type == ZC_OP_MEM && nx->ops[1].base == ZC_REG_EBP &&
                nx->ops[1].index == ZC_REG_NONE && nx->ops[1].disp == 0x0C) {
                if (!out->cm_site_random) {
                    out->cm_site_random = fwd_insns[i].address;
                    out->cm_fn_pick_random_vanilla = fwd_insns[i].imm_va;
                } else if (!out->cm_site_gauntlet) {
                    out->cm_site_gauntlet = fwd_insns[i].address;
                    out->cm_fn_pick_gauntlet_vanilla = fwd_insns[i].imm_va;
                    break;
                }
            }
        }
    }
    if (!out->cm_site_random || !out->cm_site_gauntlet) {
        set_err(err, err_sz, "CustomMap Random/Gauntlet calls not found");
        return false;
    }

    /* 5. Helper functions: fn_assign_sub, rabbit_unlock, fn_color_ctor, fn_set_color, fn_assign_str */
    zc_x86_insn_t insns_h[64];
    size_t nh = disasm_window(v, out->cm_fn_b, 150, insns_h, 64, false);
    out->cm_fn_assign_sub = 0;
    for (size_t i = 0; i < nh; ++i) {
        if (insns_h[i].mnemonic == ZC_INSN_CALL && insns_h[i].has_imm_va) {
            out->cm_fn_assign_sub = insns_h[i].imm_va;
            break;
        }
    }
    if (!out->cm_fn_assign_sub) {
        set_err(err, err_sz, "CustomMap fn_assign_sub not found");
        return false;
    }

    nh = disasm_window(v, out->cm_site_c, 60, insns_h, 64, false);
    out->cm_rabbit_unlock = 0;
    for (size_t i = 0; i < nh; ++i) {
        if (insns_h[i].mnemonic == ZC_INSN_CMP && insns_h[i].op_count >= 2 &&
            insns_h[i].ops[0].type == ZC_OP_REG && insns_h[i].ops[0].reg == ZC_REG_EDX &&
            insns_h[i].ops[1].type == ZC_OP_IMM && insns_h[i].ops[1].imm == 3) {
            out->cm_rabbit_unlock = insns_h[i].address;
            break;
        }
    }
    if (!out->cm_rabbit_unlock) {
        set_err(err, err_sz, "CustomMap rabbit_unlock not found");
        return false;
    }

    uint32_t d_back_start = (out->cm_site_d >= v->text_va + 150) ? (out->cm_site_d - 150) : v->text_va;
    nh = disasm_window(v, d_back_start, out->cm_site_d - d_back_start, insns_h, 64, false);
    out->cm_fn_color_ctor = 0;
    out->cm_fn_set_color = 0;
    out->cm_fn_assign_str = 0;
    for (size_t i = 0; i < nh; ++i) {
        if (insns_h[i].mnemonic == ZC_INSN_PUSH && insns_h[i].op_count >= 1 &&
            insns_h[i].ops[0].type == ZC_OP_IMM && insns_h[i].ops[0].imm == 0x00FFFF00u) {
            for (size_t j = i + 1; j < nh && j < i + 5; ++j) {
                if (insns_h[j].mnemonic == ZC_INSN_CALL && insns_h[j].has_imm_va) {
                    out->cm_fn_color_ctor = insns_h[j].imm_va;
                    for (size_t k = j + 1; k < nh && k < j + 6; ++k) {
                        if (insns_h[k].mnemonic == ZC_INSN_CALL && insns_h[k].has_imm_va) {
                            out->cm_fn_set_color = insns_h[k].imm_va;
                            break;
                        }
                    }
                    break;
                }
            }
        }
        if (insns_h[i].mnemonic == ZC_INSN_LEA && insns_h[i].op_count >= 2 &&
            insns_h[i].ops[1].type == ZC_OP_MEM && insns_h[i].ops[1].base == ZC_REG_EBP &&
            insns_h[i].ops[1].index == ZC_REG_NONE && insns_h[i].ops[1].disp == -0x44) {
            for (size_t j = i + 1; j < nh && j < i + 4; ++j) {
                if (insns_h[j].mnemonic == ZC_INSN_CALL && insns_h[j].has_imm_va) {
                    out->cm_fn_assign_str = insns_h[j].imm_va;
                    break;
                }
            }
        }
    }
    if (!out->cm_fn_color_ctor || !out->cm_fn_set_color || !out->cm_fn_assign_str) {
        set_err(err, err_sz, "CustomMap color/string helper resolution failed");
        return false;
    }
    return true;
}

/* ---- Part 5: PrioLayer 14 sites dynamic resolution ---- */

static bool resolve_priolayer_sites(
    const sec_views_t *v, zc_resolved_sites_t *out, char *err, size_t err_sz
) {
    struct {
        const char *name;
        const char *pat;
        uint32_t    hook_off;
        uint8_t     patch_len;
    } defs[ZC_PRIO_SITE_COUNT] = {
        { "Site A (Load)",           "83 F8 05 7C 05 B8 04 00 00 00", 0, 5 },
        { "Site XD (XML Draw Hook)", "8D 04 40 8D 54 81 04 8B 45 08 52 50", 0, 7 },
        { "Site B (Normal Render)",  "53 8B CE E8 ?? ?? ?? ?? 5E 5B 8B E5 5D C2 04 00", 3, 5 },
        { "Site C (State 6 Render)", "57 8B CE E8 ?? ?? ?? ?? 5F 5E 5B 8B E5 5D C2 04 00", 3, 5 },
        { "Site D (Load-Begin)",     "8B 43 6C 85 C0 8D 4B 68", 0, 5 },
        { "Site E (Bake Gempa)",     "8B 4D 08 8B 81 8C 00 00 00 3B D8 74 ??", 0, 9 },
        { "M4 (Destroy Cleanup)",    "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 08 53 56 57 8B F9 89 7D F0 C7 07 ?? ?? ?? ?? 8B 4F 4C", 0, 5 },
        { "Site F (Draw Node Hook)", "8B CF E8 ?? ?? ?? ?? 8B 36 3B 73 04 75 ?? 5F 5E 5B 5D C2 08 00", 2, 5 },
        { "Site S1 (State 1 Intro)", "53 8B CF E8 ?? ?? ?? ?? 5F 5E 5B 5D C2 04 00", 3, 5 },
        { "Site S3 (State 3 Pause)", "8B 46 04 8B 48 74 57 8B 7D 08 57 E8 ?? ?? ?? ?? 57 8B CE E8 ?? ?? ?? ?? 57 8B CE E8 ?? ?? ?? ?? 57 8B CE E8 ?? ?? ?? ?? 8B 4E 04 8B 49 7C", 27, 5 },
        { "Site S4 (State 4 Color)", "68 00 FF FF 00 8D 4D E4 E8 ?? ?? ?? ?? 8D 45 E4", 8, 5 },
        { "Site DL (Draw Disp)",     "8B 41 60 48 83 F8 05 77 ?? FF 24 85", 0, 7 },
        { "Site G (Hardware Blend)", "55 8B EC 8B 45 08 56 8B F1 6A 05 85 C0 8B 46 1C", 0, 13 },
        { "Site NB (Node Blend)",    "8B 57 24 89 50 10 89 70 1C", 0, 6 },
    };

    for (int i = 0; i < ZC_PRIO_SITE_COUNT; ++i) {
        uint32_t mva = 0;
        if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, defs[i].pat, &mva)) {
            set_err(err, err_sz, "PrioLayer %s failed unique match", defs[i].name);
            return false;
        }
        uint32_t va = mva + defs[i].hook_off;
        size_t t_off = (size_t)(va - v->text_va);
        out->pl_sites[i].va = va;
        out->pl_sites[i].raw_off = (uint32_t)(v->text_raw_off + t_off);
        out->pl_sites[i].patch_len = defs[i].patch_len;
        out->pl_sites[i].orig_call = 0;
        if (v->text_data[t_off] == 0xE8 && t_off + 5 <= v->text_size) {
            out->pl_sites[i].orig_call = va + 5 + (uint32_t)rd_i32(v->text_data + t_off + 1);
        }
    }

    size_t a_off = (size_t)(out->pl_sites[ZC_PL_SITE_A].va - v->text_va);
    if (a_off + 24 > v->text_size) {
        set_err(err, err_sz, "PrioLayer Site A out of .text bounds");
        return false;
    }
    memcpy(out->pl_site_a_stolen, v->text_data + a_off + 10, 14);
    return true;
}

/* ---- Part 6: TestingKit dynamic resolution ---- */

static bool resolve_testingkit_sites(
    const sec_views_t *v, zc_resolved_sites_t *out, char *err, size_t err_sz
) {
    uint32_t mva = 0;

    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "C6 45 FC 0B FF 92 BC 00 00 00", &mva)) {
        set_err(err, err_sz, "TestingKit Site A signature failed");
        return false;
    }
    out->tk_site_a = mva + 4;

    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "3B FB 89 45 F0 74 26 8B 8E 18 01 00 00", &mva)) {
        set_err(err, err_sz, "TestingKit Site A2 signature failed");
        return false;
    }
    out->tk_site_a2 = mva;
    out->tk_skip_target_a2 = mva + 7 + rd_i8(v->text_data + (mva - v->text_va) + 6);

    /* Site B via "Welcome to Zuma,\0" in .rdata */
    const uint8_t *wel = find_mem(v->rdata_data, v->rdata_size, (const uint8_t *)"Welcome to Zuma,\0", 17);
    if (!wel) {
        set_err(err, err_sz, "TestingKit 'Welcome to Zuma,' string missing");
        return false;
    }
    uint32_t wel_va = v->rdata_va + (uint32_t)(wel - v->rdata_data);
    uint8_t push_wel[5] = { 0x68, 0, 0, 0, 0 };
    memcpy(push_wel + 1, &wel_va, 4);
    const uint8_t *pw = find_mem(v->text_data, v->text_size, push_wel, 5);
    if (!pw) {
        set_err(err, err_sz, "TestingKit push 'Welcome to Zuma,' missing");
        return false;
    }
    size_t pw_off = (size_t)(pw - v->text_data);
    size_t b_lo = (pw_off > 200) ? (pw_off - 200) : 0;
    static const uint8_t pat_b[] = { 0x68, 0xFF, 0xFF, 0xFF, 0x00, 0x8D, 0x4D, 0xE0 };
    const uint8_t *pb = rfind_mem(v->text_data + b_lo, pw_off - b_lo, pat_b, 8);
    if (!pb) {
        set_err(err, err_sz, "TestingKit Site B pattern missing before Welcome");
        return false;
    }
    out->tk_site_b = v->text_va + (uint32_t)(pb - v->text_data);

    /* Site C */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "8B 86 80 00 00 00 8B 4D E0 03 C1", &mva)) {
        set_err(err, err_sz, "TestingKit Site C signature failed");
        return false;
    }
    out->tk_site_c = mva + 11;
    out->tk_set_color_va = (out->tk_site_c + 12) + rd_i32(v->text_data + (mva - v->text_va) + 19);

    /* Site D */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "8B 8E 0C 06 00 00 50 C7 45 FC 00 00 00 00 E8", &mva)) {
        set_err(err, err_sz, "TestingKit Site D signature failed");
        return false;
    }
    out->tk_site_d = mva + 14;
    out->tk_orig_get_profile = (out->tk_site_d + 5) + rd_i32(v->text_data + (mva - v->text_va) + 15);

    /* Site E */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "C6 45 F0 01 C7 86 8C 00 00 00 03 00 00 00 8B 4E 64 8B 45 F0", &mva)) {
        set_err(err, err_sz, "TestingKit Site E signature failed");
        return false;
    }
    out->tk_site_e = mva + 14;

    /* Site F */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "83 78 28 15 7C", &mva)) {
        set_err(err, err_sz, "TestingKit Site F signature failed");
        return false;
    }
    out->tk_site_f = mva;
    out->tk_lock_target_f = out->tk_site_f + 6 + rd_i8(v->text_data + (mva - v->text_va) + 5);
    out->tk_unlock_target_f = out->tk_site_f + 6;

    /* Site G via "userdata/user%d.dat" and "userdata" */
    const uint8_t *udat = find_mem(v->rdata_data, v->rdata_size, (const uint8_t *)"userdata/user%d.dat\0", 20);
    const uint8_t *ud = find_mem(v->rdata_data, v->rdata_size, (const uint8_t *)"userdata\0", 9);
    if (!udat || !ud) {
        set_err(err, err_sz, "TestingKit userdata strings missing");
        return false;
    }
    uint32_t udat_va = v->rdata_va + (uint32_t)(udat - v->rdata_data);
    uint32_t ud_va = v->rdata_va + (uint32_t)(ud - v->rdata_data);
    uint8_t p_udat[5] = { 0x68 }, p_ud[5] = { 0x68 };
    memcpy(p_udat + 1, &udat_va, 4);
    memcpy(p_ud + 1, &ud_va, 4);

    out->tk_site_g = 0;
    size_t pos = 0;
    while (pos + 5 <= v->text_size) {
        const uint8_t *m = find_mem(v->text_data + pos, v->text_size - pos, p_udat, 5);
        if (!m) break;
        size_t off = (size_t)(m - v->text_data);
        size_t lo = (off > 0x100) ? (off - 0x100) : 0;
        if (find_mem(v->text_data + lo, off - lo, p_ud, 5)) {
            size_t lo2 = (off > 0x200) ? (off - 0x200) : 0;
            static const uint8_t pro[5] = { 0x55, 0x8B, 0xEC, 0x6A, 0xFF };
            const uint8_t *g = rfind_mem(v->text_data + lo2, off - lo2, pro, 5);
            if (g) out->tk_site_g = v->text_va + (uint32_t)(g - v->text_data);
            break;
        }
        pos = off + 1;
    }
    if (!out->tk_site_g) {
        set_err(err, err_sz, "TestingKit Site G signature failed");
        return false;
    }

    /* Site H */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "8B 4D 1C 74 0F 8B 47 04 99 F7 F9 89 46 10", &mva)) {
        set_err(err, err_sz, "TestingKit Site H signature failed");
        return false;
    }
    out->tk_site_h = mva + 5;
    out->tk_continue_target_h = out->tk_site_h + 9;

    /* Site I */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "8A 86 0C 01 00 00 84 C0", &mva)) {
        set_err(err, err_sz, "TestingKit Site I signature failed");
        return false;
    }
    out->tk_site_i = mva + 19;
    out->tk_orig_btn_draw = (out->tk_site_i + 5) + rd_i32(v->text_data + (mva - v->text_va) + 20);

    /* DialogButton::Update MarkDirty early-out bypass */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "8A 86 0D 01 00 00 84 C0 74 ?? 8B 06 8B CE", &mva)) {
        set_err(err, err_sz, "TestingKit DialogButton::Update signature failed");
        return false;
    }
    out->tk_upd_va = mva + 8;

    /* Site J */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "8B 45 E8 85 C0 C7 45 FC 00 00 00 00 74", &mva)) {
        set_err(err, err_sz, "TestingKit Site J signature failed");
        return false;
    }
    out->tk_site_j = mva;
    out->tk_cleanup_target_j = (out->tk_site_j + 14) + rd_i8(v->text_data + (mva - v->text_va) + 13);
    out->tk_continue_target_j = out->tk_site_j + 14;

    /* Site K: dynamic mov [IMAGE_DIALOG_BUTTON_PTR], eax ; cmp dword ptr [ebp-0x14], 0x10 */
    char pat_k[64];
    const uint8_t *idp_b = (const uint8_t *)&out->image_dialog_button_ptr;
    snprintf(pat_k, sizeof(pat_k), "A3 %02X %02X %02X %02X 83 7D EC 10",
             idp_b[0], idp_b[1], idp_b[2], idp_b[3]);
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, pat_k, &out->tk_site_k)) {
        set_err(err, err_sz, "TestingKit Site K dynamic pattern failed");
        return false;
    }
    out->tk_continue_target_k = out->tk_site_k + 5;
    memcpy(out->tk_disp_k, v->text_data + (out->tk_site_k - v->text_va), 5);

    /* Site L */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "8B 87 CC 01 00 00 6A 00 50 8B CE", &mva)) {
        set_err(err, err_sz, "TestingKit Site L signature failed");
        return false;
    }
    out->tk_site_l = mva;
    out->tk_continue_target_l = mva + 6;

    /* Site M */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "8B F8 3B BE BC 01 00 00", &mva)) {
        set_err(err, err_sz, "TestingKit Site M signature failed");
        return false;
    }
    out->tk_site_m = mva;
    out->tk_continue_target_m = mva + 8;

    /* Site N */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "85 C0 7C 33 3B 86 B8 01 00 00", &mva)) {
        set_err(err, err_sz, "TestingKit Site N signature failed");
        return false;
    }
    out->tk_site_n = mva;
    out->tk_skip_target_n = (mva + 4) + rd_i8(v->text_data + (mva - v->text_va) + 3);
    out->tk_continue_target_n = mva + 10;

    /* Site O (wildcarded string pointer) */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "C7 85 54 FF FF FF ?? ?? ?? ?? 0F 8C", &mva)) {
        set_err(err, err_sz, "TestingKit Site O signature failed");
        return false;
    }
    out->tk_site_o = mva + 10;
    out->tk_continue_target_skip_o = (out->tk_site_o + 6) + rd_i32(v->text_data + (mva - v->text_va) + 12);
    out->tk_continue_target_vanilla_o = out->tk_site_o + 6;

    /* Site P */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "8B 82 60 01 00 00 85 C0 7C", &mva)) {
        set_err(err, err_sz, "TestingKit Site P signature failed");
        return false;
    }
    out->tk_site_p = mva;
    out->tk_continue_target_p = mva + 10;
    out->tk_skip_target_p = (mva + 10) + rd_i8(v->text_data + (mva - v->text_va) + 9);

    /* Site Q */
    if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, "55 8B EC 56 8B F1 8B 86 B4 00 00 00 8B 88 04 06 00 00", &mva)) {
        set_err(err, err_sz, "TestingKit Site Q signature failed");
        return false;
    }
    out->tk_site_q = mva;
    out->tk_continue_target_q = mva + 6;

    /* Site R via "Don't show this screen at startup.\0" */
    const uint8_t *dss = find_mem(v->rdata_data, v->rdata_size, (const uint8_t *)"Don't show this screen at startup.\0", 35);
    if (!dss) {
        set_err(err, err_sz, "TestingKit 'Don't show this screen at startup.' missing");
        return false;
    }
    uint32_t dss_va = v->rdata_va + (uint32_t)(dss - v->rdata_data);
    uint8_t mov_dss[5] = { 0xB8 };
    memcpy(mov_dss + 1, &dss_va, 4);
    const uint8_t *md_ptr = find_mem(v->text_data, v->text_size, mov_dss, 5);
    if (!md_ptr || (size_t)(md_ptr - v->text_data) < 55) {
        set_err(err, err_sz, "TestingKit mov eax, dont_show_str missing");
        return false;
    }
    size_t idx_r = (size_t)(md_ptr - v->text_data) - 55;
    if (v->text_data[idx_r] != 0xA1 || v->text_data[idx_r + 12] != 0xE8) {
        set_err(err, err_sz, "TestingKit Site R instruction pattern mismatch");
        return false;
    }
    out->tk_site_r = v->text_va + (uint32_t)idx_r;
    out->tk_ptr_help_front_r = rd_u32(v->text_data + idx_r + 1);
    out->tk_fn_draw_image_r = (out->tk_site_r + 12) + 5 + rd_i32(v->text_data + idx_r + 13);
    out->tk_continue_target_r = out->tk_site_r + 17;

    return true;
}

/* ---- Part 7: CustomRes 17 patterns + 2 INITDX vtable slots ---- */

static bool chk_cr_call(const sec_views_t *v, uint32_t va, uint32_t *out_tgt, const char *name, char *err, size_t err_sz) {
    zc_x86_insn_t insn;
    if (disasm_window(v, va, 16, &insn, 1, false) < 1 ||
        insn.mnemonic != ZC_INSN_CALL || insn.length != 5 || !insn.has_imm_va) {
        set_err(err, err_sz, "CustomRes [%s] at 0x%08X is not call rel32", name, va);
        return false;
    }
    *out_tgt = insn.imm_va;
    return true;
}

static bool resolve_customres_sites(
    const zc_pe_t *pe, const sec_views_t *v, zc_resolved_sites_t *out, char *err, size_t err_sz
) {
    static const struct {
        const char *name;
        const char *pat;
        size_t      field_off;
    } cr_pats[] = {
        { "initdx_fn",    "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC 94 00 00 00 53", offsetof(zc_resolved_sites_t, cr_initdx) },
        { "fill_fn",      "55 8B EC 83 EC 20 56 8B F1", offsetof(zc_resolved_sites_t, cr_fill) },
        { "dd_call_a",    "E8 ?? ?? ?? ?? 8B 96 1C 03 00 00", offsetof(zc_resolved_sites_t, cr_dd_call_a) },
        { "dd_call_b",    "E8 ?? ?? ?? ?? 84 DB 74 27", offsetof(zc_resolved_sites_t, cr_dd_call_b) },
        { "dd_call_c",    "E8 ?? ?? ?? ?? 8A 8E F2 02 00 00", offsetof(zc_resolved_sites_t, cr_dd_call_c) },
        { "gfx_call",     "E8 ?? ?? ?? ?? 8B 4F 10 6A 00", offsetof(zc_resolved_sites_t, cr_gfx_call) },
        { "ds_call",      "E8 ?? ?? ?? ?? 84 C0 75 16", offsetof(zc_resolved_sites_t, cr_ds_call) },
        { "h4",           "8B 53 5C 8B 43 60 8D 4D D4", offsetof(zc_resolved_sites_t, cr_h4) },
        { "h6_move",      "56 57 E8 ?? ?? ?? ?? EB 1B", offsetof(zc_resolved_sites_t, cr_h6_move) },
        { "h6_drag",      "56 57 E8 ?? ?? ?? ?? 8A 83 D8 04 00 00", offsetof(zc_resolved_sites_t, cr_h6_drag) },
        { "bullet_l",     "D8 1D ?? ?? ?? ?? DF E0 F6 C4 05 7B 5F", offsetof(zc_resolved_sites_t, cr_bullet_l) },
        { "bullet_t",     "D8 1D ?? ?? ?? ?? DF E0 F6 C4 05 7B 4F", offsetof(zc_resolved_sites_t, cr_bullet_t) },
        { "bullet_r",     "DB 46 10 DE D9", offsetof(zc_resolved_sites_t, cr_bullet_r) },
        { "bullet_b",     "DB 46 14 DE D9", offsetof(zc_resolved_sites_t, cr_bullet_b) },
        { "drag_clamp",   "83 F8 F8", offsetof(zc_resolved_sites_t, cr_drag_clamp) },
        { "board_h",      "68 E0 01 00 00 68 80 02 00 00 53 53 FF 50 34", offsetof(zc_resolved_sites_t, cr_board_h) },
        { "board_resize", "8B 4E 60 51 8B 4E 5C 51 6A 00 89 86 E4 05 00 00", offsetof(zc_resolved_sites_t, cr_board_resize) },
    };

    for (size_t i = 0; i < sizeof(cr_pats) / sizeof(cr_pats[0]); ++i) {
        uint32_t mva = 0;
        if (!find_unique_aob_in(v->text_data, v->text_size, v->text_va, cr_pats[i].pat, &mva)) {
            set_err(err, err_sz, "CustomRes [%s] signature failed unique match", cr_pats[i].name);
            return false;
        }
        *(uint32_t *)((uint8_t *)out + cr_pats[i].field_off) = mva;
    }

    uint32_t dda = 0, ddb = 0, ddc = 0;
    if (!chk_cr_call(v, out->cr_dd_call_a, &dda, "dd_call_a", err, err_sz) ||
        !chk_cr_call(v, out->cr_dd_call_b, &ddb, "dd_call_b", err, err_sz) ||
        !chk_cr_call(v, out->cr_dd_call_c, &ddc, "dd_call_c", err, err_sz) ||
        dda != ddb || dda != ddc) {
        set_err(err, err_sz, "CustomRes DDInterface::Init call targets mismatch");
        return false;
    }
    out->cr_ddinit = dda;
    if (!chk_cr_call(v, out->cr_gfx_call, &out->cr_gfx, "gfx_call", err, err_sz) ||
        !chk_cr_call(v, out->cr_ds_call, &out->cr_ds, "ds_call", err, err_sz)) {
        return false;
    }

    zc_x86_insn_t insns[4];
    if (disasm_window(v, out->cr_h6_move, 16, insns, 3, false) < 3 ||
        insns[0].mnemonic != ZC_INSN_PUSH || insns[0].ops[0].reg != ZC_REG_ESI ||
        insns[1].mnemonic != ZC_INSN_PUSH || insns[1].ops[0].reg != ZC_REG_EDI ||
        insns[2].mnemonic != ZC_INSN_CALL || !insns[2].has_imm_va) {
        set_err(err, err_sz, "CustomRes h6_move structure mismatch");
        return false;
    }
    out->cr_h6_move_fn = insns[2].imm_va;

    if (disasm_window(v, out->cr_h6_drag, 16, insns, 3, false) < 3 ||
        insns[0].mnemonic != ZC_INSN_PUSH || insns[0].ops[0].reg != ZC_REG_ESI ||
        insns[1].mnemonic != ZC_INSN_PUSH || insns[1].ops[0].reg != ZC_REG_EDI ||
        insns[2].mnemonic != ZC_INSN_CALL || !insns[2].has_imm_va) {
        set_err(err, err_sz, "CustomRes h6_drag structure mismatch");
        return false;
    }
    out->cr_h6_drag_fn = insns[2].imm_va;

    const uint8_t *blp = NULL, *btp = NULL;
    size_t av = 0;
    if (!va_to_text_slice(v, out->cr_bullet_l, &blp, &av) || av < 6 ||
        !va_to_text_slice(v, out->cr_bullet_t, &btp, &av) || av < 6 ||
        blp[0] != 0xD8 || blp[1] != 0x1D || btp[0] != 0xD8 || btp[1] != 0x1D) {
        set_err(err, err_sz, "CustomRes bullet_l/t opcode mismatch");
        return false;
    }
    uint32_t fc_l = rd_u32(blp + 2), fc_t = rd_u32(btp + 2);
    if (fc_l != fc_t) {
        set_err(err, err_sz, "CustomRes bullet_l/t fcomp operand mismatch");
        return false;
    }
    DWORD fc_off = zc_pe_va_to_offset(pe, fc_l);
    if (fc_off == (DWORD)-1 || fc_off + 4 > pe->size || rd_u32(pe->data + fc_off) != 0) {
        set_err(err, err_sz, "CustomRes bullet fcomp float 0.0 check failed");
        return false;
    }
    out->cr_bullet_fcomp_va = fc_l;

    if (disasm_window(v, out->cr_drag_clamp, 16, insns, 2, false) < 2 ||
        insns[0].mnemonic != ZC_INSN_CMP || insns[0].ops[0].reg != ZC_REG_EAX ||
        insns[0].ops[1].type != ZC_OP_IMM || (int32_t)insns[0].ops[1].imm != -8 ||
        insns[0].length != 3 || insns[1].mnemonic != ZC_INSN_JCC || !insns[1].has_imm_va) {
        set_err(err, err_sz, "CustomRes drag_clamp instruction mismatch");
        return false;
    }
    out->cr_drag_jge = insns[1].imm_va;
    out->cr_drag_next = out->cr_drag_clamp + 5;
    out->cr_drag_tail = out->cr_drag_clamp + 0x58;
    const uint8_t *tailp = NULL;
    static const uint8_t tail_expect[6] = { 0x8B, 0x7D, 0x08, 0x8B, 0x5D, 0x0C };
    if (!va_to_text_slice(v, out->cr_drag_tail, &tailp, &av) || av < 6 ||
        memcmp(tailp, tail_expect, 6) != 0) {
        set_err(err, err_sz, "CustomRes drag_clamp tail not at +0x58");
        return false;
    }

    /* 2 INITDX vtable slots in non-executable sections */
    uint8_t init_le[4];
    memcpy(init_le, &out->cr_initdx, 4);
    int vtbl_cnt = 0;
    for (WORD s = 0; s < pe->num_sections; ++s) {
        const IMAGE_SECTION_HEADER *sec = &pe->sections[s];
        if (sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) continue;
        if (sec->PointerToRawData + sec->SizeOfRawData > pe->size) continue;
        const uint8_t *sd = pe->data + sec->PointerToRawData;
        size_t ssz = sec->SizeOfRawData;
        size_t p = 0;
        while (p + 4 <= ssz) {
            const uint8_t *m = find_mem(sd + p, ssz - p, init_le, 4);
            if (!m) break;
            if (vtbl_cnt < 2) {
                out->cr_initdx_vtbl_offs[vtbl_cnt] = sec->PointerToRawData + (uint32_t)(m - sd);
            }
            vtbl_cnt++;
            p = (size_t)(m - sd) + 1;
        }
    }
    if (vtbl_cnt != 2) {
        set_err(err, err_sz, "Expected 2 InitDirectX vtable slots, found %d", vtbl_cnt);
        return false;
    }
    return true;
}

/* ---- Public Entry Point ---- */

bool zc_resolve_all_sites(
    const zc_pe_t *pe,
    bool is_lite,
    zc_resolved_sites_t *out,
    char *err_buf,
    size_t err_buf_sz
) {
    if (!pe || !pe->data || !pe->nt || !out) {
        set_err(err_buf, err_buf_sz, "Invalid arguments to zc_resolve_all_sites");
        return false;
    }
    memset(out, 0, sizeof(*out));

    sec_views_t v;
    if (!init_views(pe, &v, err_buf, err_buf_sz)) return false;
    if (!resolve_pe_metadata(pe, &v, out, err_buf, err_buf_sz)) return false;
    if (!resolve_baseline_81(pe, &v, out, err_buf, err_buf_sz)) return false;
    if (!resolve_img_hierarchy_sites(&v, out, err_buf, err_buf_sz)) return false;
    if (!resolve_extracolor_sites(pe, &v, out, err_buf, err_buf_sz)) return false;
    if (!is_lite) {
        if (!resolve_animhook_sites(pe, &v, out, err_buf, err_buf_sz)) return false;
    }
    if (!resolve_custommap_sites(&v, out, err_buf, err_buf_sz)) return false;
    if (!resolve_priolayer_sites(&v, out, err_buf, err_buf_sz)) return false;
    if (!resolve_testingkit_sites(&v, out, err_buf, err_buf_sz)) return false;
    if (!resolve_customres_sites(pe, &v, out, err_buf, err_buf_sz)) return false;
    return true;
}
