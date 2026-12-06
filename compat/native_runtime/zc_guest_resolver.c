#include "zc_guest_resolver.h"
#include "../common/zc_platform.h"
#include "../../src/zuma_abi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define TAG "ZC_RESOLVER"

static size_t parse_aob(const char *pattern, uint8_t *bytes, char *mask, size_t cap) {
    size_t n = 0;
    const char *p = pattern;
    while (p && *p && n < cap) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '?') {
            bytes[n] = 0;
            mask[n] = '?';
            n++;
            p += (p[1] == '?') ? 2 : 1;
        } else {
            char hex[3] = { p[0], p[1], 0 };
            bytes[n] = (uint8_t)strtoul(hex, NULL, 16);
            mask[n] = 'x';
            n++;
            p += (p[1] != '\0') ? 2 : 1;
        }
    }
    return n;
}

static uint32_t find_aob_range(const ZcMemArena *arena, uint32_t start_va, uint32_t size,
                               const char *pattern) {
    if (!arena || !arena->base || size == 0 || !pattern) return 0u;
    if ((uint64_t)start_va + size > ZC_ARENA_SIZE) return 0u;
    if (!zc_arena_is_va_committed(arena, start_va) ||
        !zc_arena_is_va_committed(arena, start_va + size - 1u)) {
        return 0u;
    }

    uint8_t pat_b[128];
    char pat_m[128];
    size_t pat_len = parse_aob(pattern, pat_b, pat_m, sizeof(pat_b));
    if (pat_len == 0 || size < pat_len) return 0u;

    const uint8_t *buf = arena->base + start_va;
    for (uint32_t i = 0; i <= size - (uint32_t)pat_len; ++i) {
        int ok = 1;
        for (size_t j = 0; j < pat_len; ++j) {
            if (pat_m[j] == 'x' && buf[i + j] != pat_b[j]) {
                ok = 0;
                break;
            }
        }
        if (ok) return start_va + i;
    }
    return 0u;
}

uint32_t zc_guest_find_aob_in_image(const ZcMemArena *arena, const ZcNativePeImage *img,
                                    const char *pattern, int require_unique,
                                    int *out_match_count) {
    if (out_match_count) *out_match_count = 0;
    if (!arena || !arena->base || !img || !pattern) return 0u;

    uint8_t pat_b[128];
    char pat_m[128];
    size_t pat_len = parse_aob(pattern, pat_b, pat_m, sizeof(pat_b));
    if (pat_len == 0) return 0u;

    uint32_t first_hit = 0u;
    int matches = 0;

    for (uint32_t s = 0; s < img->section_count; ++s) {
        const ZcNativePeSection *sec = &img->sections[s];
        if (!(sec->chars & 0x20000000u)) continue; /* IMAGE_SCN_MEM_EXECUTE */
        /* Skip ZuCompleluxe injected sections (.zldr/.zcol/etc.) when locating base engine sites */
        if (sec->name[0] == '.' && sec->name[1] == 'z') continue;

        uint32_t sz = sec->vsize ? sec->vsize : sec->raw_size;
        if (sz < pat_len || (uint64_t)sec->va + sz > ZC_ARENA_SIZE) continue;
        if (!zc_arena_is_va_committed(arena, sec->va) ||
            !zc_arena_is_va_committed(arena, sec->va + sz - 1u)) {
            continue;
        }

        const uint8_t *buf = arena->base + sec->va;
        for (uint32_t i = 0; i <= sz - (uint32_t)pat_len; ++i) {
            int ok = 1;
            for (size_t j = 0; j < pat_len; ++j) {
                if (pat_m[j] == 'x' && buf[i + j] != pat_b[j]) {
                    ok = 0;
                    break;
                }
            }
            if (ok) {
                if (matches == 0) first_hit = sec->va + i;
                matches++;
                if (!require_unique) {
                    if (out_match_count) *out_match_count = 1;
                    return first_hit;
                }
            }
        }
    }

    if (out_match_count) *out_match_count = matches;
    if (require_unique && matches != 1) return 0u;
    return first_hit;
}

static int is_exec_va(const ZcNativePeImage *img, uint32_t va) {
    if (!img || va == 0u) return 0;
    for (uint32_t s = 0; s < img->section_count; ++s) {
        const ZcNativePeSection *sec = &img->sections[s];
        if (!(sec->chars & 0x20000000u)) continue;
        uint32_t sz = sec->vsize ? sec->vsize : sec->raw_size;
        if (va >= sec->va && (uint64_t)va < (uint64_t)sec->va + sz) return 1;
    }
    return 0;
}

static int is_image_data_va(const ZcNativePeImage *img, uint32_t va) {
    if (!img || va == 0u) return 0;
    return (va >= img->image_base &&
            (uint64_t)va < (uint64_t)img->image_base + img->image_size);
}

static uint32_t read_vtbl_slot(const ZcMemArena *arena, const ZcNativePeImage *img,
                               uint32_t vtbl_va, uint32_t slot) {
    if (!vtbl_va || !is_image_data_va(img, vtbl_va + slot * 4u + 3u)) return 0u;
    if (!zc_arena_is_va_committed(arena, vtbl_va + slot * 4u + 3u)) return 0u;
    uint32_t fn = zc_rd32(arena->base, vtbl_va + slot * 4u);
    return is_exec_va(img, fn) ? fn : 0u;
}

static uint32_t resolve_rel_call_at(const ZcMemArena *arena, const ZcNativePeImage *img,
                                    uint32_t call_va) {
    if (!call_va || !zc_arena_is_va_committed(arena, call_va + 4u)) return 0u;
    if (arena->base[call_va] != 0xE8u && arena->base[call_va] != 0xE9u) return 0u;
    int32_t rel = (int32_t)zc_rd32(arena->base, call_va + 1u);
    uint32_t tgt = (uint32_t)((int32_t)call_va + 5 + rel);
    return is_exec_va(img, tgt) ? tgt : 0u;
}

static uint32_t resolve_board_pause_offset(const ZcMemArena *arena, const ZcNativePeImage *img) {
    if (!arena || !arena->base || !img) return 0u;

    /* 1. Locate NUL-terminated "PAUSED" in read-only data sections (skip injected .z* sections). */
    uint32_t paused_str_va = 0u;
    for (uint32_t s = 0; s < img->section_count && !paused_str_va; ++s) {
        const ZcNativePeSection *sec = &img->sections[s];
        if (sec->chars & 0x20000000u) continue;
        if (sec->name[0] == '.' && sec->name[1] == 'z') continue;
        uint32_t sz = sec->vsize ? sec->vsize : sec->raw_size;
        if (sz < 7u || (uint64_t)sec->va + sz > ZC_ARENA_SIZE) continue;
        if (!zc_arena_is_va_committed(arena, sec->va) ||
            !zc_arena_is_va_committed(arena, sec->va + sz - 1u)) {
            continue;
        }
        const uint8_t *buf = arena->base + sec->va;
        for (uint32_t i = 0; i + 7u <= sz; ++i) {
            if (memcmp(buf + i, "PAUSED\0", 7u) == 0 && (i == 0u || buf[i - 1u] == 0u)) {
                paused_str_va = sec->va + i;
                break;
            }
        }
    }
    if (!paused_str_va) return 0u;

    /* 2. Find .text xref to "PAUSED" and scan backwards for mov eax, [reg + off32]; test eax, eax; jz. */
    uint8_t needle[4] = {
        (uint8_t)(paused_str_va & 0xFFu),
        (uint8_t)((paused_str_va >> 8) & 0xFFu),
        (uint8_t)((paused_str_va >> 16) & 0xFFu),
        (uint8_t)((paused_str_va >> 24) & 0xFFu)
    };
    for (uint32_t s = 0; s < img->section_count; ++s) {
        const ZcNativePeSection *sec = &img->sections[s];
        if (!(sec->chars & 0x20000000u)) continue;
        if (sec->name[0] == '.' && sec->name[1] == 'z') continue;
        uint32_t sz = sec->vsize ? sec->vsize : sec->raw_size;
        if (sz < 16u || (uint64_t)sec->va + sz > ZC_ARENA_SIZE) continue;
        if (!zc_arena_is_va_committed(arena, sec->va) ||
            !zc_arena_is_va_committed(arena, sec->va + sz - 1u)) {
            continue;
        }
        const uint8_t *buf = arena->base + sec->va;
        for (uint32_t k = 0; k + 4u <= sz; ++k) {
            if (memcmp(buf + k, needle, 4u) != 0) continue;
            uint32_t win_start = (k > 220u) ? (k - 220u) : 0u;
            if (k < win_start + 10u) continue;
            for (uint32_t j = k - 10u;; --j) {
                if (buf[j] == 0x8Bu && (buf[j + 1u] & 0xF8u) == 0x80u &&
                    buf[j + 6u] == 0x85u && buf[j + 7u] == 0xC0u &&
                    buf[j + 8u] == 0x0Fu &&
                    (buf[j + 9u] == 0x84u || buf[j + 9u] == 0x85u)) {
                    uint32_t off = zc_rd32(buf, j + 2u);
                    if (off >= 0x40u && off <= 0x400u) {
                        return off;
                    }
                }
                if (buf[j] == 0x83u && buf[j + 1u] >= 0xB8u && buf[j + 1u] <= 0xBFu &&
                    buf[j + 6u] == 0x00u && buf[j + 7u] == 0x0Fu &&
                    (buf[j + 8u] == 0x84u || buf[j + 8u] == 0x85u)) {
                    uint32_t off = zc_rd32(buf, j + 2u);
                    if (off >= 0x40u && off <= 0x400u) {
                        return off;
                    }
                }
                if (j == win_start) break;
            }
        }
    }
    return 0u;
}

static int read_zabi_header(const ZcMemArena *arena, const ZcNativePeImage *img, ZumaAbiHeader *out_abi) {
    if (!arena || !arena->base || !img || !out_abi) return 0;
    for (uint32_t s = 0; s < img->section_count; ++s) {
        const ZcNativePeSection *sec = &img->sections[s];
        if (strcmp(sec->name, ".zdata") != 0) continue;
        uint32_t sz = sec->vsize ? sec->vsize : sec->raw_size;
        if (sz < ZUMA_ABI_ZDATA_OFFSET + 0x48u) continue;
        if (!zc_arena_is_va_committed(arena, sec->va + ZUMA_ABI_ZDATA_OFFSET + 0x47u)) continue;
        uint32_t amagic = zc_rd32(arena->base, sec->va + ZUMA_ABI_ZDATA_OFFSET);
        uint32_t aver   = zc_rd32(arena->base, sec->va + ZUMA_ABI_ZDATA_OFFSET + 4u);
        uint32_t asz    = zc_rd32(arena->base, sec->va + ZUMA_ABI_ZDATA_OFFSET + 8u);
        if (amagic == ZUMA_ABI_MAGIC && aver == ZUMA_ABI_VER && asz >= 0x48u) {
            memset(out_abi, 0, sizeof(*out_abi));
            uint32_t csz = asz < (uint32_t)sizeof(*out_abi) ? asz : (uint32_t)sizeof(*out_abi);
            if (ZUMA_ABI_ZDATA_OFFSET + csz <= sz &&
                zc_arena_is_va_committed(arena, sec->va + ZUMA_ABI_ZDATA_OFFSET + csz - 1u)) {
                memcpy(out_abi, arena->base + sec->va + ZUMA_ABI_ZDATA_OFFSET, csz);
                return 1;
            }
        }
    }
    return 0;
}

static void read_zep_config_fallbacks(const ZcMemArena *arena, const ZcNativePeImage *img,
                                      ZcResolvedZumaSyms *out) {
    ZumaAbiHeader abi;
    if (read_zabi_header(arena, img, &abi)) {
        if (!out->va_zuma_app_ptr && abi.zuma_app_rva) {
            uint32_t cand = img->image_base + abi.zuma_app_rva;
            if (is_image_data_va(img, cand + 3u)) out->va_zuma_app_ptr = cand;
        }
        if (!out->va_sexy_get_image && abi.sexy_get_image_rva) {
            uint32_t cand = img->image_base + abi.sexy_get_image_rva;
            if (is_exec_va(img, cand)) out->va_sexy_get_image = cand;
        }
        if (!out->va_op_new && abi.operator_new_rva) {
            uint32_t cand = img->image_base + abi.operator_new_rva;
            if (is_exec_va(img, cand)) out->va_op_new = cand;
        }
        if (!out->va_dd_img_ctor && abi.ddimage_ctor_rva) {
            uint32_t cand = img->image_base + abi.ddimage_ctor_rva;
            if (is_exec_va(img, cand)) out->va_dd_img_ctor = cand;
        }
        if (!out->va_dd_img_vt && abi.ddimage_vtbl_rva) {
            uint32_t cand = img->image_base + abi.ddimage_vtbl_rva;
            if (is_image_data_va(img, cand + 3u)) out->va_dd_img_vt = cand;
        }
    }

    for (uint32_t s = 0; s < img->section_count; ++s) {
        const ZcNativePeSection *sec = &img->sections[s];
        if (strcmp(sec->name, ".zdata") != 0) continue;
        uint32_t sz = sec->vsize ? sec->vsize : sec->raw_size;
        if (sz < 92u || !zc_arena_is_va_committed(arena, sec->va + sz - 1u)) continue;

        for (uint32_t off = 0; off + 92u <= sz; off += 4u) {
            uint32_t magic = zc_rd32(arena->base, sec->va + off);
            if (magic != 0x4350455Au) continue; /* "ZEPC" */
            uint32_t ver = zc_rd32(arena->base, sec->va + off + 4u);
            uint32_t ssz = zc_rd32(arena->base, sec->va + off + 8u);
            if ((ver == 3u || ver == 4u) && ssz >= 92u) {
                uint32_t rva_opnew = zc_rd32(arena->base, sec->va + off + 28u);
                uint32_t rva_app   = zc_rd32(arena->base, sec->va + off + 80u);
                if (!out->va_op_new && rva_opnew) {
                    uint32_t cand = img->image_base + rva_opnew;
                    if (is_exec_va(img, cand)) out->va_op_new = cand;
                }
                if (!out->va_zuma_app_ptr && rva_app) {
                    uint32_t cand = img->image_base + rva_app;
                    if (is_image_data_va(img, cand + 3u)) out->va_zuma_app_ptr = cand;
                }
                break;
            }
        }
    }
}

int zc_guest_resolve_zuma(const ZcMemArena *arena, const ZcNativePeImage *img,
                          ZcResolvedZumaSyms *out) {
    if (!arena || !arena->base || !img || !out) return -1;
    memset(out, 0, sizeof(*out));

    ZumaAbiHeader abi;
    int has_abi = read_zabi_header(arena, img, &abi);
    int is_vc80 = (has_abi && (abi.flags & ZUMA_ABI_F_VC80)) ? 1 : 0;

    if (is_vc80) {
        if (abi.zuma_app_rva) {
            uint32_t cand = img->image_base + abi.zuma_app_rva;
            if (is_image_data_va(img, cand + 3u)) out->va_zuma_app_ptr = cand;
        }
        if (abi.sexy_get_image_rva) {
            uint32_t cand = img->image_base + abi.sexy_get_image_rva;
            if (is_exec_va(img, cand)) out->va_sexy_get_image = cand;
        }
        if (abi.operator_new_rva) {
            uint32_t cand = img->image_base + abi.operator_new_rva;
            if (is_exec_va(img, cand)) out->va_op_new = cand;
        }
        if (abi.ddimage_ctor_rva) {
            uint32_t cand = img->image_base + abi.ddimage_ctor_rva;
            if (is_exec_va(img, cand)) out->va_dd_img_ctor = cand;
        }
        if (abi.ddimage_vtbl_rva) {
            uint32_t vt = img->image_base + abi.ddimage_vtbl_rva;
            if (is_image_data_va(img, vt + 41u * 4u)) {
                out->va_dd_img_vt         = vt;
                out->va_dd_blt_rotated    = read_vtbl_slot(arena, img, vt, 11u);
                out->va_dd_stretch_blt    = read_vtbl_slot(arena, img, vt, 12u);
                out->va_normal_fillrect   = read_vtbl_slot(arena, img, vt, 37u);
                out->va_additive_fillrect = read_vtbl_slot(arena, img, vt, 38u);
                out->va_normal_blt        = read_vtbl_slot(arena, img, vt, 39u);
                out->va_additive_blt      = read_vtbl_slot(arena, img, vt, 40u);
            }
        }
        if (out->va_dd_img_ctor && zc_arena_is_va_committed(arena, out->va_dd_img_ctor + 0x48u)) {
            uint32_t mi_ctor = 0u;
            for (uint32_t off = 0x18u; off <= 0x44u; ++off) {
                uint32_t cand = resolve_rel_call_at(arena, img, out->va_dd_img_ctor + off);
                if (cand) { mi_ctor = cand; break; }
            }
            if (mi_ctor && zc_arena_is_va_committed(arena, mi_ctor + 0x60u)) {
                uint32_t c7_hit = find_aob_range(arena, mi_ctor + 0x18u, 0x48u, "C7 06 ?? ?? ?? ??");
                if (c7_hit && zc_arena_is_va_committed(arena, c7_hit + 5u)) {
                    uint32_t vt = zc_rd32(arena->base, c7_hit + 2u);
                    if (is_image_data_va(img, vt + 27u * 4u)) {
                        out->va_mem_img_vt      = vt;
                        out->va_mem_fillrect    = read_vtbl_slot(arena, img, vt, 2u);
                        out->va_mem_blt         = read_vtbl_slot(arena, img, vt, 9u);
                        out->va_mem_blt_rotated = read_vtbl_slot(arena, img, vt, 11u);
                        out->va_mem_stretch_blt = read_vtbl_slot(arena, img, vt, 12u);
                        out->va_commit_bits     = read_vtbl_slot(arena, img, vt, 26u);
                    }
                }
            }
        }
        if (abi.imagelib_ctor_rva) {
            uint32_t il_ctor = img->image_base + abi.imagelib_ctor_rva;
            if (is_exec_va(img, il_ctor) && zc_arena_is_va_committed(arena, il_ctor + 0x14u)) {
                uint32_t c7_hit = find_aob_range(arena, il_ctor, 0x14u, "C7 00 ?? ?? ?? ??");
                if (c7_hit && zc_arena_is_va_committed(arena, c7_hit + 5u)) {
                    uint32_t vt = zc_rd32(arena->base, c7_hit + 2u);
                    if (is_image_data_va(img, vt + 16u)) out->va_imagelib_img_vt = vt;
                }
            }
        }
        if (abi.imagelib_getimage_rva) {
            uint32_t il_get = img->image_base + abi.imagelib_getimage_rva;
            if (is_exec_va(img, il_get) && zc_arena_is_va_committed(arena, il_get + 0x420u)) {
                const uint8_t *buf = arena->base + il_get;
                for (uint32_t off = 0u; off + 13u <= 0x420u; ++off) {
                    if (buf[off] == 0xC6u && buf[off + 1u] == 0x84u && buf[off + 2u] == 0x24u &&
                        buf[off + 5u] == 0x00u && buf[off + 6u] == 0x00u && buf[off + 8u] == 0xE8u) {
                        uint8_t st = buf[off + 7u];
                        uint32_t tgt = resolve_rel_call_at(arena, img, il_get + off + 8u);
                        if (st == 0x05u && tgt && !out->va_get_png_image)  out->va_get_png_image  = tgt;
                        if (st == 0x06u && tgt && !out->va_get_jpeg_image) out->va_get_jpeg_image = tgt;
                    }
                }
            }
        }
        out->va_gun_draw_scaled = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 83 EC 50 53 56 8B F1 8B 5E 4C 8B 4B 24 8B C1 99 2B C2 57 8B F8",
            1, NULL);
    } else {
        /* 1. g_pApp global pointer */
        uint32_t app_fn = zc_guest_find_aob_in_image(
            arena, img, "55 8B EC A1 ?? ?? ?? ?? 8B 88 C0 04 00 00 8B 11", 1, NULL);
        if (app_fn && zc_arena_is_va_committed(arena, app_fn + 7u)) {
            uint32_t ptr = zc_rd32(arena->base, app_fn + 4u);
            if (is_image_data_va(img, ptr + 3u)) out->va_zuma_app_ptr = ptr;
        }

        /* 2. DDImage vtable via DDImage::~DDImage */
        uint32_t dd_dtor = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 51 56 8B F1 89 75 F0 C7 06 ?? ?? ?? ?? 8B 46 48 85 C0",
            1, NULL);
        if (dd_dtor && zc_arena_is_va_committed(arena, dd_dtor + 0x24u)) {
            uint32_t vt = zc_rd32(arena->base, dd_dtor + 0x21u);
            if (is_image_data_va(img, vt + 32u * 4u)) {
                out->va_dd_img_vt         = vt;
                out->va_dd_blt_rotated    = read_vtbl_slot(arena, img, vt, 8u);
                out->va_dd_stretch_blt    = read_vtbl_slot(arena, img, vt, 9u);
                out->va_normal_fillrect   = read_vtbl_slot(arena, img, vt, 28u);
                out->va_additive_fillrect = read_vtbl_slot(arena, img, vt, 29u);
                out->va_normal_blt        = read_vtbl_slot(arena, img, vt, 30u);
                out->va_additive_blt      = read_vtbl_slot(arena, img, vt, 31u);
            }
        }

        /* 3. MemoryImage vtable via MemoryImage::~MemoryImage */
        uint32_t mem_dtor = zc_guest_find_aob_in_image(
            arena, img,
            "51 56 8B F1 89 75 F0 C7 06 ?? ?? ?? ?? 8B 4E 40 56 C7 45 FC 00 00 00 00 E8",
            1, NULL);
        if (mem_dtor && zc_arena_is_va_committed(arena, mem_dtor + 12u)) {
            uint32_t vt = zc_rd32(arena->base, mem_dtor + 9u);
            if (is_image_data_va(img, vt + 20u * 4u)) {
                out->va_mem_img_vt      = vt;
                out->va_mem_fillrect    = read_vtbl_slot(arena, img, vt, 1u);
                out->va_mem_blt         = read_vtbl_slot(arena, img, vt, 6u);
                out->va_mem_blt_rotated = read_vtbl_slot(arena, img, vt, 8u);
                out->va_mem_stretch_blt = read_vtbl_slot(arena, img, vt, 9u);
                out->va_commit_bits     = read_vtbl_slot(arena, img, vt, 17u);
            }
        }

        /* 4. SexyAppBase::GetImage -> operator new + DDImage ctor */
        out->va_sexy_get_image = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 64 A1 00 00 00 00 6A FF 68 ?? ?? ?? ?? 50 8B 45 08 64 89 25 00 00 00 00 53 56 57 6A 01 50 8B F9 E8",
            1, NULL);
        if (out->va_sexy_get_image) {
            uint32_t op_site = find_aob_range(arena, out->va_sexy_get_image + 0x20u, 0x70u,
                                              "68 C0 00 00 00 E8 ?? ?? ?? ??");
            if (op_site) out->va_op_new = resolve_rel_call_at(arena, img, op_site + 5u);

            uint32_t dd_site = find_aob_range(arena, out->va_sexy_get_image + 0x40u, 0x70u,
                                              "8B 8F 1C 03 00 00 51 8B C8 E8 ?? ?? ?? ??");
            if (dd_site) out->va_dd_img_ctor = resolve_rel_call_at(arena, img, dd_site + 9u);
        }

        /* 5. ImageLib::Image vtable */
        uint32_t il_ctor = zc_guest_find_aob_in_image(
            arena, img,
            "8B C1 33 C9 C7 00 ?? ?? ?? ?? 89 48 04 89 48 08 89 48 0C C3 90 90 90 90 90 90 90 90 90 90 90 90 8B 41 0C 50",
            1, NULL);
        if (il_ctor && zc_arena_is_va_committed(arena, il_ctor + 9u)) {
            uint32_t vt = zc_rd32(arena->base, il_ctor + 6u);
            if (is_image_data_va(img, vt + 3u)) out->va_imagelib_img_vt = vt;
        }
    }

    /* 6. KERNEL32!CreateFileA IAT slot from PE Import Directory */
    for (uint32_t i = 0; i < img->import_count; ++i) {
        const ZcNativePeImportEntry *imp = &img->imports[i];
        if (strcasecmp(imp->dll_name, "KERNEL32.DLL") == 0 &&
            strcmp(imp->func_name, "CreateFileA") == 0) {
            out->va_iat_createfilea = imp->iat_va;
            break;
        }
    }

    if (!is_vc80) {
        /* 7. ImageLib::GetJPEGImage / GetPNGImage / png_read_filter_row */
        out->va_get_jpeg_image = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 81 EC 84 02 00 00 A1 ?? ?? ?? ?? 33 45 04 53 89 45 FC 8B 45 08 83 78 18 10 56 57 72 05",
            1, NULL);
        out->va_get_png_image = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 83 EC 24 8B 45 08 83 78 18 10 53 56 57 72 05 8B 40 04 EB 03 83 C0 04 68 ?? ?? ?? ?? 50",
            1, NULL);
        out->va_png_filter_row = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 83 EC 14 8B 45 18 83 F8 04 53 56 57 0F 87 ?? ?? 00 00 FF 24 85 ?? ?? ?? ?? 8B 45 0C",
            1, NULL);

        /* 8. OptionsDialog / Checkbox visuals */
        out->va_opt_ctor = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 78 8A 45 08 53 56 33 DB",
            1, NULL);
        out->va_opt_cb_checked = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC FC 00 00 00 8B 45",
            1, NULL);
        out->va_finish_opt = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 51 56 57 8B F1 8B 06 6A 00 FF 90 D8 00 00 00 8B F8 85 FF 74 ?? 8A 45 08 84 C0",
            1, NULL);
        out->va_draw_cb_text = zc_guest_find_aob_in_image(
            arena, img, "55 8B EC 83 EC 14 8B 45 10 8B 50 08 53 56", 1, NULL);
        if (out->va_draw_cb_text) {
            uint32_t sliv = find_aob_range(arena, out->va_draw_cb_text + 0x35u, 0x30u,
                                           "8B 15 ?? ?? ?? ?? 83 C3 05");
            if (sliv) {
                uint32_t p = zc_rd32(arena->base, sliv + 2u);
                if (is_image_data_va(img, p + 3u)) out->va_img_sliver_ptr = p;
            }
            uint32_t cap = find_aob_range(arena, out->va_draw_cb_text + 0x90u, 0x40u,
                                          "8B 15 ?? ?? ?? ?? 83 C1 1D");
            if (cap) {
                uint32_t p = zc_rd32(arena->base, cap + 2u);
                if (is_image_data_va(img, p + 3u)) out->va_img_cap_ptr = p;
            }
        }

        /* 9. Gun & Cursor hooks */
        out->va_gun_draw_scaled = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 83 EC 50 53 56 8B F1 8B 5E 4C 8B 4B 04 8B C1 99 2B C2 57 8B F8",
            1, NULL);
        out->va_dd_draw_cursor_to = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC 98 01 00 00 53 56",
            1, NULL);
        out->va_dd_set_cursor_img = zc_guest_find_aob_in_image(
            arena, img,
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 51 53 56 8B F1 57 8D 5E",
            1, NULL);
    }

    /* 10. Dynamically resolve Board::mPauseCount offset via "PAUSED" draw check */
    out->off_board_paused = resolve_board_pause_offset(arena, img);

    /* 10b. EditWidget vtable for reliable text-input focus detection */
    uint32_t ew_hit = zc_guest_find_aob_in_image(
        arena, img,
        "C7 06 ?? ?? ?? ?? B9 0F 00 00 00 89 4E 74 89 46 70 89 45 FC 88 46 60",
        1, NULL);
    if (!ew_hit) {
        ew_hit = zc_guest_find_aob_in_image(
            arena, img,
            "C7 06 ?? ?? ?? ?? 8B 4E 78 33 DB 3B CB C7 45 FC 02 00 00 00 74 06 8B 01 6A 01 FF 10",
            1, NULL);
    }
    if (ew_hit && zc_arena_is_va_committed(arena, ew_hit + 5u)) {
        uint32_t vt = zc_rd32(arena->base, ew_hit + 2u);
        if (is_image_data_va(img, vt + 3u)) out->va_edit_widget_vtable = vt;
    }

    /* 11. Optional ZEP_EngineConfig (.zdata) fallback for core pointers */
    read_zep_config_fallbacks(arena, img, out);

    int ok_cnt = 0;
    const uint32_t fields[] = {
        out->va_zuma_app_ptr, out->va_mem_img_vt, out->va_dd_img_vt, out->va_imagelib_img_vt,
        out->va_commit_bits, out->va_normal_blt, out->va_additive_blt, out->va_normal_fillrect,
        out->va_additive_fillrect, out->va_mem_blt, out->va_mem_fillrect, out->va_mem_stretch_blt,
        out->va_dd_stretch_blt, out->va_mem_blt_rotated, out->va_dd_blt_rotated,
        out->va_op_new, out->va_dd_img_ctor, out->va_iat_createfilea,
        out->va_get_jpeg_image, out->va_get_png_image, out->va_png_filter_row,
        out->va_opt_ctor, out->va_opt_cb_checked, out->va_finish_opt, out->va_draw_cb_text,
        out->va_img_sliver_ptr, out->va_img_cap_ptr, out->va_gun_draw_scaled,
        out->va_dd_draw_cursor_to, out->va_dd_set_cursor_img, out->va_edit_widget_vtable
    };
    const int total = (int)(sizeof(fields) / sizeof(fields[0]));
    for (int i = 0; i < total; ++i) {
        if (fields[i] != 0u) ok_cnt++;
    }
    ZC_LOGI(TAG, "Dynamic guest resolver: %d/%d symbols matched (app=0x%08x pause_off=0x%x dd_vt=0x%08x mem_vt=0x%08x il_vt=0x%08x cfA=0x%08x)",
            ok_cnt, total, out->va_zuma_app_ptr, out->off_board_paused, out->va_dd_img_vt,
            out->va_mem_img_vt, out->va_imagelib_img_vt, out->va_iat_createfilea);
    return (ok_cnt == total) ? 0 : 1;
}
