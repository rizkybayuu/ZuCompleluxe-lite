#include "zc_pe_loader_native.h"
#include "../common/zc_platform.h"
#include "../../src/zuma_abi.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "ZC_PE_NATIVE"

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t align_up(uint32_t val, uint32_t align) {
    return (val + align - 1u) & ~(align - 1u);
}

static void extract_basename_lower(const char *path, char *out, size_t cap) {
    const char *slash1 = strrchr(path, '/');
    const char *slash2 = strrchr(path, '\\');
    const char *base = path;
    if (slash1 && slash1 + 1 > base) base = slash1 + 1;
    if (slash2 && slash2 + 1 > base) base = slash2 + 1;

    size_t i = 0;
    for (; base[i] && i + 1 < cap; ++i) {
        out[i] = (char)tolower((unsigned char)base[i]);
    }
    out[i] = '\0';
}

static int apply_relocations(uint8_t *mem, uint32_t image_size,
                             uint32_t reloc_rva, uint32_t reloc_size,
                             int32_t delta) {
    if (delta == 0 || reloc_rva == 0 || reloc_size == 0) return 0;
    if ((uint64_t)reloc_rva + reloc_size > image_size) return -1;

    uint32_t off = reloc_rva;
    uint32_t end = reloc_rva + reloc_size;
    while (off + 8u <= end) {
        uint32_t page_rva = rd32(mem + off);
        uint32_t block_sz = rd32(mem + off + 4);
        if (block_sz < 8u || off + block_sz > end) break;
        uint32_t count = (block_sz - 8u) / 2u;
        for (uint32_t i = 0; i < count; ++i) {
            uint16_t entry = rd16(mem + off + 8u + i * 2u);
            uint16_t type = entry >> 12;
            uint16_t r_off = entry & 0x0FFFu;
            uint32_t target = page_rva + r_off;
            if (type == 3u && target + 4u <= image_size) {
                uint32_t v = rd32(mem + target);
                wr32(mem + target, (uint32_t)((int32_t)v + delta));
            }
        }
        off += block_sz;
    }
    return 0;
}

static void parse_exports(uint8_t *mem, uint32_t image_size,
                          uint32_t exp_rva, uint32_t exp_size,
                          ZcNativePeImage *img) {
    if (exp_rva == 0 || exp_size < 40u || (uint64_t)exp_rva + 40u > image_size) return;

    uint32_t ord_base = rd32(mem + exp_rva + 16);
    uint32_t num_funcs = rd32(mem + exp_rva + 20);
    uint32_t num_names = rd32(mem + exp_rva + 24);
    uint32_t addr_funcs_rva = rd32(mem + exp_rva + 28);
    uint32_t addr_names_rva = rd32(mem + exp_rva + 32);
    uint32_t addr_ords_rva = rd32(mem + exp_rva + 36);

    if (num_funcs == 0 || num_funcs > 16384u) return;
    if ((uint64_t)addr_funcs_rva + (uint64_t)num_funcs * 4u > image_size) return;

    img->exports = (ZcNativePeExportEntry *)calloc(num_funcs, sizeof(ZcNativePeExportEntry));
    if (!img->exports) return;
    img->export_count = num_funcs;

    for (uint32_t i = 0; i < num_funcs; ++i) {
        img->exports[i].ordinal = (uint16_t)(ord_base + i);
        img->exports[i].rva = rd32(mem + addr_funcs_rva + i * 4u);
    }

    if (num_names > 0 &&
        (uint64_t)addr_names_rva + (uint64_t)num_names * 4u <= image_size &&
        (uint64_t)addr_ords_rva + (uint64_t)num_names * 2u <= image_size) {
        for (uint32_t i = 0; i < num_names; ++i) {
            uint32_t name_rva = rd32(mem + addr_names_rva + i * 4u);
            uint16_t idx = rd16(mem + addr_ords_rva + i * 2u);
            if (idx < num_funcs && name_rva > 0 && name_rva < image_size) {
                const char *s = (const char *)(mem + name_rva);
                size_t max_len = image_size - name_rva;
                size_t n = 0;
                while (n < max_len && n + 1 < sizeof(img->exports[idx].name) && s[n] != '\0') {
                    img->exports[idx].name[n] = s[n];
                    n++;
                }
                img->exports[idx].name[n] = '\0';
            }
        }
    }
}

static int parse_and_bind_imports(uint8_t *mem, uint32_t image_size, uint32_t image_base,
                                  uint32_t imp_rva, uint32_t imp_size,
                                  ZcNativePeImportResolveFn resolver, void *resolver_ctx,
                                  ZcNativePeImage *img) {
    if (imp_rva == 0 || imp_size < 20u || (uint64_t)imp_rva + 20u > image_size) return 0;

    uint32_t total = 0;
    for (uint32_t desc_off = imp_rva; desc_off + 20u <= image_size; desc_off += 20u) {
        uint32_t oft = rd32(mem + desc_off + 0);
        uint32_t name_rva = rd32(mem + desc_off + 12);
        uint32_t ft = rd32(mem + desc_off + 16);
        if (name_rva == 0 || ft == 0) break;
        uint32_t thunk_rva = oft ? oft : ft;
        while (thunk_rva + 4u <= image_size) {
            uint32_t val = rd32(mem + thunk_rva);
            if (val == 0) break;
            total++;
            thunk_rva += 4u;
        }
    }

    if (total == 0) return 0;
    img->imports = (ZcNativePeImportEntry *)calloc(total, sizeof(ZcNativePeImportEntry));
    if (!img->imports) return -1;

    uint32_t idx = 0;
    for (uint32_t desc_off = imp_rva; desc_off + 20u <= image_size; desc_off += 20u) {
        uint32_t oft = rd32(mem + desc_off + 0);
        uint32_t name_rva = rd32(mem + desc_off + 12);
        uint32_t ft = rd32(mem + desc_off + 16);
        if (name_rva == 0 || ft == 0) break;

        char dll_name[64];
        memset(dll_name, 0, sizeof(dll_name));
        if (name_rva < image_size) {
            const char *raw_dll = (const char *)(mem + name_rva);
            size_t max_len = image_size - name_rva;
            for (size_t k = 0; k < max_len && k + 1 < sizeof(dll_name) && raw_dll[k]; ++k) {
                dll_name[k] = (char)toupper((unsigned char)raw_dll[k]);
            }
        }

        uint32_t lookup_rva = oft ? oft : ft;
        uint32_t iat_rva = ft;
        while (lookup_rva + 4u <= image_size && iat_rva + 4u <= image_size) {
            uint32_t val = rd32(mem + lookup_rva);
            if (val == 0) break;

            ZcNativePeImportEntry *ent = &img->imports[idx++];
            snprintf(ent->dll_name, sizeof(ent->dll_name), "%s", dll_name);
            ent->iat_va = image_base + iat_rva;

            if (val & 0x80000000u) {
                ent->ordinal = (uint16_t)(val & 0xFFFFu);
                snprintf(ent->func_name, sizeof(ent->func_name), "#%u", ent->ordinal);
            } else {
                uint32_t hint_rva = val;
                if (hint_rva + 2u < image_size) {
                    ent->ordinal = rd16(mem + hint_rva);
                    const char *fn = (const char *)(mem + hint_rva + 2u);
                    size_t max_len = image_size - (hint_rva + 2u);
                    size_t k = 0;
                    for (; k < max_len && k + 1 < sizeof(ent->func_name) && fn[k]; ++k) {
                        ent->func_name[k] = fn[k];
                    }
                    ent->func_name[k] = '\0';
                }
            }

            uint32_t stub_va = 0;
            if (resolver) {
                stub_va = resolver(ent->dll_name, ent->func_name, ent->ordinal,
                                   ent->iat_va, resolver_ctx);
            }
            ent->stub_va = stub_va;
            wr32(mem + iat_rva, stub_va);

            lookup_rva += 4u;
            iat_rva += 4u;
        }
    }
    img->import_count = idx;
    return 0;
}

int zc_native_pe_load_file(ZcMemArena *arena, const char *pe_path, uint32_t override_base,
                           ZcNativePeImportResolveFn resolver, void *resolver_ctx,
                           ZcNativePeImage *out_img) {
    if (!arena || !arena->base || !pe_path || !out_img) return -1;
    memset(out_img, 0, sizeof(*out_img));

    FILE *fp = fopen(pe_path, "rb");
    if (!fp) {
        ZC_LOGE(TAG, "Cannot open PE file: %s", pe_path);
        return -2;
    }
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsz < 0x100) {
        fclose(fp);
        return -3;
    }
    uint8_t *raw_alloc = (uint8_t *)malloc((size_t)fsz);
    if (!raw_alloc) {
        fclose(fp);
        return -4;
    }
    size_t got = fread(raw_alloc, 1, (size_t)fsz, fp);
    fclose(fp);
    if (got != (size_t)fsz) {
        free(raw_alloc);
        return -5;
    }

    const uint8_t *raw = raw_alloc;
    size_t raw_sz = (size_t)fsz;
    size_t cont_off = 0, cont_len = 0;
    if (zuma_slice_popcap_container_pe(raw_alloc, (size_t)fsz, &cont_off, &cont_len)) {
        raw = raw_alloc + cont_off;
        raw_sz = cont_len;
    }

    if (rd16(raw) != 0x5A4Du) {
        free(raw_alloc);
        return -6;
    }
    uint32_t pe_off = rd32(raw + 0x3C);
    if ((size_t)pe_off + 24u > raw_sz || memcmp(raw + pe_off, "PE\0\0", 4) != 0) {
        free(raw_alloc);
        return -7;
    }

    uint16_t machine = rd16(raw + pe_off + 4);
    uint16_t num_sec = rd16(raw + pe_off + 6);
    uint16_t opt_sz = rd16(raw + pe_off + 20);
    uint16_t chars = rd16(raw + pe_off + 22);
    size_t opt_off = (size_t)pe_off + 24u;
    size_t sec_off = opt_off + (size_t)opt_sz;

    if (machine != 0x014Cu || opt_sz < 120 ||
        sec_off + (size_t)num_sec * 40u > raw_sz || rd16(raw + opt_off) != 0x010Bu) {
        ZC_LOGE(TAG, "Unsupported PE32 header (machine=0x%04x)", machine);
        free(raw_alloc);
        return -8;
    }

    uint32_t entry_rva = rd32(raw + opt_off + 16);
    uint32_t preferred_base = rd32(raw + opt_off + 28);
    uint32_t image_size = align_up(rd32(raw + opt_off + 56), 0x1000u);
    uint32_t headers_sz = rd32(raw + opt_off + 60);

    uint32_t image_base = override_base ? override_base : preferred_base;
    if (!zc_arena_commit(arena, image_base, image_size)) {
        /* ok: 0 means committed */
    }
    if (zc_arena_commit(arena, image_base, image_size) != 0) {
        ZC_LOGE(TAG, "Arena commit failed for 0x%08x+0x%x", image_base, image_size);
        free(raw_alloc);
        return -9;
    }

    uint8_t *image = arena->base + image_base;
    memset(image, 0, image_size);

    uint32_t hdr_copy = headers_sz < (uint32_t)raw_sz ? headers_sz : (uint32_t)raw_sz;
    if (hdr_copy > image_size) hdr_copy = image_size;
    memcpy(image, raw, hdr_copy);

    out_img->section_count = 0;
    for (uint16_t i = 0; i < num_sec; ++i) {
        const uint8_t *sh = raw + sec_off + (size_t)i * 40u;
        uint32_t vsize = rd32(sh + 8);
        uint32_t va = rd32(sh + 12);
        uint32_t raw_sec_sz = rd32(sh + 16);
        uint32_t raw_ptr = rd32(sh + 20);
        uint32_t schars = rd32(sh + 36);

        if (out_img->section_count < 32u) {
            ZcNativePeSection *ds = &out_img->sections[out_img->section_count++];
            memcpy(ds->name, sh, 8);
            ds->name[8] = '\0';
            ds->va = image_base + va;
            ds->vsize = vsize;
            ds->raw_size = raw_sec_sz;
            ds->chars = schars;
        }

        if (raw_sec_sz == 0 || raw_ptr >= (uint32_t)raw_sz || va >= image_size) continue;
        uint32_t avail = (uint32_t)raw_sz - raw_ptr;
        uint32_t copy_sz = raw_sec_sz < avail ? raw_sec_sz : avail;
        if (copy_sz > image_size - va) copy_sz = image_size - va;
        memcpy(image + va, raw + raw_ptr, copy_sz);
    }

    uint32_t num_rva = rd32(raw + opt_off + 92);
    uint32_t exp_rva = (num_rva > 0) ? rd32(raw + opt_off + 96 + 0 * 8) : 0;
    uint32_t exp_sz = (num_rva > 0) ? rd32(raw + opt_off + 96 + 0 * 8 + 4) : 0;
    uint32_t imp_rva = (num_rva > 1) ? rd32(raw + opt_off + 96 + 1 * 8) : 0;
    uint32_t imp_sz = (num_rva > 1) ? rd32(raw + opt_off + 96 + 1 * 8 + 4) : 0;
    uint32_t reloc_rva = (num_rva > 5) ? rd32(raw + opt_off + 96 + 5 * 8) : 0;
    uint32_t reloc_sz = (num_rva > 5) ? rd32(raw + opt_off + 96 + 5 * 8 + 4) : 0;
    uint32_t tls_rva = (num_rva > 9) ? rd32(raw + opt_off + 96 + 9 * 8) : 0;
    free(raw_alloc);

    snprintf(out_img->path, sizeof(out_img->path), "%s", pe_path);
    extract_basename_lower(pe_path, out_img->module_name, sizeof(out_img->module_name));
    out_img->image_base = image_base;
    out_img->preferred_base = preferred_base;
    out_img->image_size = image_size;
    out_img->entry_va = entry_rva ? (image_base + entry_rva) : 0;
    out_img->is_dll = (chars & 0x2000u) ? 1 : 0;

    if (image_base != preferred_base) {
        int32_t delta = (int32_t)(image_base - preferred_base);
        if (apply_relocations(image, image_size, reloc_rva, reloc_sz, delta) != 0) {
            ZC_LOGW(TAG, "Relocation failed for %s", pe_path);
        }
    }

    if (tls_rva != 0 && (uint64_t)tls_rva + 24u <= image_size) {
        out_img->tls_start_va = rd32(image + tls_rva + 0);
        out_img->tls_end_va = rd32(image + tls_rva + 4);
        out_img->tls_index_va = rd32(image + tls_rva + 8);
        out_img->tls_callbacks_va = rd32(image + tls_rva + 12);
        out_img->tls_zero_fill = rd32(image + tls_rva + 16);
    }

    parse_exports(image, image_size, exp_rva, exp_sz, out_img);
    if (parse_and_bind_imports(image, image_size, image_base, imp_rva, imp_sz,
                               resolver, resolver_ctx, out_img) != 0) {
        zc_native_pe_free(out_img);
        return -10;
    }

    ZC_LOGI(TAG, "Flat-mapped %s @ 0x%08x..0x%08x (pref=0x%08x, OEP=0x%08x, %u imports, %u exports)",
            out_img->module_name, image_base, image_base + image_size,
            preferred_base, out_img->entry_va, out_img->import_count, out_img->export_count);
    return 0;
}

uint32_t zc_native_pe_find_export(const ZcNativePeImage *img, const char *name_or_ord) {
    if (!img || !name_or_ord || !img->exports) return 0;

    if ((uintptr_t)name_or_ord <= 0xFFFFu) {
        uint16_t ord = (uint16_t)(uintptr_t)name_or_ord;
        for (uint32_t i = 0; i < img->export_count; ++i) {
            if (img->exports[i].ordinal == ord && img->exports[i].rva != 0) {
                return img->image_base + img->exports[i].rva;
            }
        }
        return 0;
    }

    for (uint32_t i = 0; i < img->export_count; ++i) {
        if (img->exports[i].name[0] &&
            strcmp(img->exports[i].name, name_or_ord) == 0 &&
            img->exports[i].rva != 0) {
            return img->image_base + img->exports[i].rva;
        }
    }
    return 0;
}

void zc_native_pe_free(ZcNativePeImage *img) {
    if (!img) return;
    free(img->imports);
    free(img->exports);
    memset(img, 0, sizeof(*img));
}
