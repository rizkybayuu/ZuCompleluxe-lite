#include "zc_aot_compiler.h"
#include "zc_aot_emit_common.h"
#include "zc_arm64_emit.h"
#include "zc_x86_64_emit.h"
#include "zc_elf_emit.h"
#include "../../src/zuma_abi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__APPLE__)
#include <mach/mach_time.h>
#endif

static uint64_t now_ms(void) {
#if defined(__APPLE__)
    static mach_timebase_info_data_t s_tb = {0, 0};
    if (s_tb.denom == 0) mach_timebase_info(&s_tb);
    uint64_t t = mach_absolute_time();
    return (uint64_t)(((double)t * (double)s_tb.numer / (double)s_tb.denom) / 1e6);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
#endif
}

static inline uint16_t rd16_le(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
static inline uint32_t rd32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

typedef struct ExecSecRange {
    uint32_t start_va;
    uint32_t end_va;
    int      is_zcave;
} ExecSecRange;

/* Lightweight x86-32 instruction length decoder for skipping unhandled ops
 * (e.g. x87 FPU, SSE2, DIV/IDIV, string ops) to enqueue the next instruction.
 */
static uint32_t x86_32_insn_len(const uint8_t *p, uint32_t avail) {
    if (!p || avail == 0u) return 0u;
    if (avail > 15u) avail = 15u;
    uint32_t pos = 0u;
    int p66 = 0, p67 = 0;

    while (pos < avail) {
        uint8_t b = p[pos];
        if (b == 0x66u) { p66 = 1; pos++; continue; }
        if (b == 0x67u) { p67 = 1; pos++; continue; }
        if (b == 0xF0u || b == 0xF2u || b == 0xF3u ||
            b == 0x26u || b == 0x2Eu || b == 0x36u || b == 0x3Eu ||
            b == 0x64u || b == 0x65u) {
            pos++;
            continue;
        }
        break;
    }
    if (pos >= avail) return 0u;
    uint32_t addr_imm = p67 ? 2u : 4u;
    uint32_t data_imm = p66 ? 2u : 4u;
    uint8_t op = p[pos++];

    if (op == 0x0Fu) {
        if (pos >= avail) return 0u;
        uint8_t op2 = p[pos++];
        if (op2 == 0x38u || op2 == 0x3Au) {
            if (pos >= avail) return 0u;
            pos++; /* op3 */
            ZcModRmInfo m;
            if (!zc_parse_modrm(p + pos, avail - pos, &m)) return 0u;
            pos += m.len;
            if (op2 == 0x3Au) {
                if (pos >= avail) return 0u;
                pos += 1u;
            }
            return (pos <= avail) ? pos : 0u;
        }
        if (op2 >= 0x80u && op2 <= 0x8Fu) {
            pos += 4u;
            return (pos <= avail) ? pos : 0u;
        }
        if ((op2 >= 0x10u && op2 <= 0x17u) || (op2 >= 0x28u && op2 <= 0x2Fu) ||
            (op2 >= 0x40u && op2 <= 0x7Fu) || (op2 >= 0x90u && op2 <= 0x9Fu) ||
            op2 == 0xA3u || op2 == 0xA5u || op2 == 0xABu || op2 == 0xADu ||
            op2 == 0xAFu || (op2 >= 0xB0u && op2 <= 0xBFu && op2 != 0xB8u) ||
            op2 == 0xC0u || op2 == 0xC1u || (op2 >= 0xD0u)) {
            ZcModRmInfo m;
            if (!zc_parse_modrm(p + pos, avail - pos, &m)) return 0u;
            pos += m.len;
            if (op2 == 0x70u || op2 == 0x71u || op2 == 0x72u || op2 == 0x73u ||
                op2 == 0xA4u || op2 == 0xACu || op2 == 0xBAu ||
                op2 == 0xC2u || op2 == 0xC4u || op2 == 0xC5u || op2 == 0xC6u) {
                pos += 1u;
            }
            return (pos <= avail) ? pos : 0u;
        }
        if (op2 == 0x31u || op2 == 0x32u || op2 == 0xA0u || op2 == 0xA1u ||
            op2 == 0xA2u || op2 == 0xA8u || op2 == 0xA9u ||
            (op2 >= 0xC8u && op2 <= 0xCFu)) {
            return (pos <= avail) ? pos : 0u;
        }
        return 0u;
    }

    /* 1-byte opcodes */
    if ((op <= 0x3Fu && (op & 7u) <= 3u) ||
        op == 0x62u || op == 0x63u || (op >= 0x84u && op <= 0x8Fu) ||
        op == 0xC0u || op == 0xC1u || op == 0xC4u || op == 0xC5u ||
        op == 0xC6u || op == 0xC7u || (op >= 0xD0u && op <= 0xD3u) ||
        (op >= 0xD8u && op <= 0xDFu) || op == 0xFEu || op == 0xFFu ||
        op == 0x69u || op == 0x6Bu || op == 0x80u || op == 0x81u || op == 0x82u || op == 0x83u ||
        op == 0xF6u || op == 0xF7u) {
        ZcModRmInfo m;
        if (!zc_parse_modrm(p + pos, avail - pos, &m)) return 0u;
        pos += m.len;
        if (op == 0x80u || op == 0x82u || op == 0x83u || op == 0x6Bu ||
            op == 0xC0u || op == 0xC1u || op == 0xC6u) {
            pos += 1u;
        } else if (op == 0x69u || op == 0x81u || op == 0xC7u) {
            pos += data_imm;
        } else if (op == 0xF6u && (m.reg == 0u || m.reg == 1u)) {
            pos += 1u;
        } else if (op == 0xF7u && (m.reg == 0u || m.reg == 1u)) {
            pos += data_imm;
        }
        return (pos <= avail) ? pos : 0u;
    }

    if ((op <= 0x3Fu && (op & 7u) == 4u) || op == 0x6Au ||
        (op >= 0x70u && op <= 0x7Fu) || op == 0xA8u ||
        (op >= 0xB0u && op <= 0xB7u) || op == 0xCDu ||
        op == 0xE4u || op == 0xE5u || op == 0xE6u || op == 0xE7u ||
        op == 0xE0u || op == 0xE1u || op == 0xE2u || op == 0xE3u || op == 0xEBu) {
        pos += 1u;
        return (pos <= avail) ? pos : 0u;
    }
    if ((op <= 0x3Fu && (op & 7u) == 5u) || op == 0x68u || op == 0xA9u ||
        (op >= 0xB8u && op <= 0xBFu) || op == 0xE8u || op == 0xE9u) {
        pos += data_imm;
        return (pos <= avail) ? pos : 0u;
    }
    if (op >= 0xA0u && op <= 0xA3u) {
        pos += addr_imm;
        return (pos <= avail) ? pos : 0u;
    }
    if (op == 0xC2u || op == 0xCAu) {
        pos += 2u;
        return (pos <= avail) ? pos : 0u;
    }
    if (op == 0xC8u) {
        pos += 3u;
        return (pos <= avail) ? pos : 0u;
    }
    if (op == 0x9Au || op == 0xEAu) {
        pos += data_imm + 2u;
        return (pos <= avail) ? pos : 0u;
    }
    if ((op >= 0x40u && op <= 0x5Fu) ||
        (op >= 0x90u && op <= 0x9Fu) ||
        (op >= 0xA4u && op <= 0xA7u) ||
        (op >= 0xAAu && op <= 0xAFu) ||
        op == 0xC3u || op == 0xC9u || op == 0xCBu || op == 0xCCu || op == 0xCFu ||
        (op >= 0xF4u && op <= 0xFDu && op != 0xF6u && op != 0xF7u)) {
        return (pos <= avail) ? pos : 0u;
    }
    return 0u;
}

static int is_common_prologue(const uint8_t *p, uint32_t avail) {
    if (avail < 2u) return 0;
    if (p[0] == 0x55u && (p[1] == 0x8Bu || p[1] == 0x89u || p[1] == 0x57u || p[1] == 0x56u || p[1] == 0x53u)) return 1;
    if (p[0] == 0x83u && p[1] == 0xECu) return 1; /* sub esp, imm8 */
    if (p[0] == 0x81u && p[1] == 0xECu) return 1; /* sub esp, imm32 */
    if (p[0] == 0x6Au && (p[1] == 0xFFu || p[1] == 0x00u)) return 1; /* SEH prologue */
    if (p[0] == 0x64u && p[1] == 0xA1u) return 1; /* fs:[0] prologue */
    if (p[0] == 0x56u || p[0] == 0x57u || p[0] == 0x53u || p[0] == 0x51u) {
        if (p[1] == 0x8Bu || p[1] == 0x83u || p[1] == 0x55u || p[1] == 0x56u ||
            p[1] == 0x57u || p[1] == 0x53u || p[1] == 0x52u) return 1;
    }
    if (p[0] == 0xE9u || p[0] == 0xEBu || p[0] == 0xA1u || p[0] == 0xB8u) return 1;
    if (p[0] == 0x8Bu && (p[1] == 0xFFu || p[1] == 0x41u || p[1] == 0x44u || p[1] == 0x49u ||
                          p[1] == 0x4Cu || p[1] == 0x51u || p[1] == 0x54u || p[1] == 0x59u)) return 1;
    if (p[0] == 0x85u && (p[1] == 0xC9u || p[1] == 0xD2u || p[1] == 0xC0u)) return 1;
    if (p[0] == 0xF6u && p[1] == 0x41u) return 1;
    if (p[0] == 0x80u && p[1] == 0x79u) return 1;
    if (p[0] == 0x0Fu && p[1] == 0xB6u) return 1;
    if (p[0] == 0x33u && p[1] == 0xC0u) return 1; /* xor eax, eax */
    return 0;
}

static int is_va_exec(const ExecSecRange *secs, uint32_t n_secs, uint32_t va) {
    for (uint32_t i = 0u; i < n_secs; ++i) {
        if (va >= secs[i].start_va && va < secs[i].end_va) return 1;
    }
    return 0;
}

typedef struct SeedWorklist {
    uint32_t *items;
    uint32_t  count;
    uint32_t  cap;
    uint8_t  *queued_bits;
    uint32_t  image_base;
    uint32_t  image_size;
} SeedWorklist;

static void wl_push(SeedWorklist *wl, uint32_t va) {
    if (va < wl->image_base || va >= wl->image_base + wl->image_size) return;
    uint32_t rva = va - wl->image_base;
    uint32_t byte_idx = rva >> 3;
    uint8_t bit = (uint8_t)(1u << (rva & 7u));
    if (wl->queued_bits[byte_idx] & bit) return;
    wl->queued_bits[byte_idx] |= bit;

    if (wl->count >= wl->cap) {
        uint32_t ncap = (wl->cap == 0u) ? 16384u : wl->cap * 2u;
        uint32_t *ni = (uint32_t *)realloc(wl->items, (size_t)ncap * sizeof(uint32_t));
        if (!ni) return;
        wl->items = ni;
        wl->cap = ncap;
    }
    wl->items[wl->count++] = va;
}

static void wl_push_with_resume(SeedWorklist *wl,
                                const ExecSecRange *exec_secs, uint32_t n_exec,
                                const ZcAotImageView *view, uint32_t va) {
    wl_push(wl, va);
    if (!is_va_exec(exec_secs, n_exec, va)) return;
    uint32_t off = 0u;
    while (off < 12u && is_va_exec(exec_secs, n_exec, va + off)) {
        uint32_t avail = view->image_end - (va + off);
        if (avail > 15u) avail = 15u;
        uint32_t ilen = x86_32_insn_len(zc_aot_view_ptr(view, va + off), avail);
        if (ilen == 0u) break;
        off += ilen;
        if (off >= 5u && off <= 12u && is_va_exec(exec_secs, n_exec, va + off)) {
            wl_push(wl, va + off);
        }
    }
}

static int write_raw_aot_bundle(const char *out_path,
                                const ZcAotBundleHeader *hdr,
                                const ZcAotModuleHash *mod_hash,
                                const ZcAotBlockEntry *blocks,
                                const uint8_t *code_buf,
                                uint32_t code_size,
                                uint32_t *out_bytes) {
    char tmp_path[1200];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", out_path);
    FILE *fp = fopen(tmp_path, "wb");
    if (!fp) return -1;

    size_t hdr_sz  = sizeof(*hdr);
    size_t mod_sz  = (size_t)hdr->module_count * sizeof(*mod_hash);
    size_t blk_sz  = (size_t)hdr->block_count * sizeof(*blocks);
    size_t ok = 1u;
    if (fwrite(hdr, 1u, hdr_sz, fp) != hdr_sz) ok = 0u;
    if (ok && fwrite(mod_hash, 1u, mod_sz, fp) != mod_sz) ok = 0u;
    if (ok && blk_sz > 0u && fwrite(blocks, 1u, blk_sz, fp) != blk_sz) ok = 0u;
    if (ok && code_size > 0u && fwrite(code_buf, 1u, code_size, fp) != code_size) ok = 0u;
    if (fclose(fp) != 0) ok = 0u;

    if (!ok) {
        remove(tmp_path);
        return -2;
    }
    if (rename(tmp_path, out_path) != 0) {
        remove(tmp_path);
        return -3;
    }
    if (out_bytes) {
        *out_bytes = (uint32_t)(hdr_sz + mod_sz + blk_sz + code_size);
    }
    return 0;
}

static int compile_pe_internal(const char *exe_path,
                               uint32_t target_arch,
                               uint32_t target_image_base,
                               int write_elf,
                               const char *out_path,
                               ZcAotCompileStats *out_stats,
                               char *err_buf,
                               size_t err_cap) {
    uint64_t t0 = now_ms();
    if (!exe_path || !out_path) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Invalid AOT compiler args");
        return -1;
    }
    if (target_arch != ZC_AOT_ARCH_ARM64 && target_arch != ZC_AOT_ARCH_X86_64) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Unsupported AOT target_arch=%u", target_arch);
        return -2;
    }

    FILE *fp = fopen(exe_path, "rb");
    if (!fp) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Cannot open exe: %s", exe_path);
        return -3;
    }
    fseek(fp, 0, SEEK_END);
    long fsz_l = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsz_l <= 0x100L || fsz_l > 64L * 1024L * 1024L) {
        fclose(fp);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Invalid PE file size (%ld)", fsz_l);
        return -4;
    }
    size_t disk_size = (size_t)fsz_l;
    uint8_t *raw_alloc = (uint8_t *)malloc(disk_size);
    if (!raw_alloc || fread(raw_alloc, 1u, disk_size, fp) != disk_size) {
        fclose(fp);
        free(raw_alloc);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Failed reading PE file");
        return -5;
    }
    fclose(fp);

    const uint8_t *raw = raw_alloc;
    size_t raw_size = disk_size;
    size_t cont_off = 0, cont_len = 0;
    if (zuma_slice_popcap_container_pe(raw_alloc, disk_size, &cont_off, &cont_len)) {
        raw = raw_alloc + cont_off;
        raw_size = cont_len;
    }

    /* Validate PE32 headers */
    if (raw[0] != 'M' || raw[1] != 'Z') {
        free(raw_alloc);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Missing MZ header");
        return -6;
    }
    uint32_t e_lfanew = rd32_le(raw + 0x3C);
    if (e_lfanew > raw_size - 0x100u || memcmp(raw + e_lfanew, "PE\0\0", 4) != 0) {
        free(raw_alloc);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Invalid PE signature");
        return -7;
    }
    const uint8_t *coff = raw + e_lfanew + 4u;
    uint16_t machine = rd16_le(coff + 0);
    uint16_t n_secs = rd16_le(coff + 2);
    uint16_t opt_sz = rd16_le(coff + 16);
    if (machine != 0x014Cu || opt_sz < 96u) {
        free(raw_alloc);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Not an x86-32 PE32 binary");
        return -8;
    }
    const uint8_t *opt = coff + 20u;
    if (rd16_le(opt) != 0x010Bu) {
        free(raw_alloc);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Not PE32 (OptionalHeader magic mismatch)");
        return -9;
    }
    uint32_t entry_rva      = rd32_le(opt + 16u);
    uint32_t preferred_base = rd32_le(opt + 28u);
    uint32_t image_base     = preferred_base;
    uint32_t image_size     = rd32_le(opt + 56u);
    uint32_t hdrs_size      = rd32_le(opt + 60u);
    uint32_t exp_rva        = (opt_sz >= 104u) ? rd32_le(opt + 96u) : 0u;
    uint32_t exp_sz         = (opt_sz >= 104u) ? rd32_le(opt + 100u) : 0u;
    uint32_t reloc_rva      = (opt_sz >= 144u) ? rd32_le(opt + 136u) : 0u;
    uint32_t reloc_sz       = (opt_sz >= 144u) ? rd32_le(opt + 140u) : 0u;
    if (target_image_base != 0u && target_image_base != preferred_base) {
        image_base = target_image_base;
    }
    if (image_size < 0x1000u || image_size > 128u * 1024u * 1024u || n_secs == 0u || n_secs > 64u) {
        free(raw_alloc);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Unreasonable PE ImageSize/sections");
        return -10;
    }

    uint8_t *img = (uint8_t *)calloc(1u, image_size);
    if (!img) {
        free(raw_alloc);
        return -11;
    }
    size_t hdr_copy = (hdrs_size < raw_size) ? hdrs_size : raw_size;
    if (hdr_copy > image_size) hdr_copy = image_size;
    memcpy(img, raw, hdr_copy);

    const uint8_t *sec_tbl = opt + opt_sz;
    ExecSecRange exec_secs[64];
    uint32_t n_exec = 0u;

    for (uint16_t i = 0u; i < n_secs; ++i) {
        const uint8_t *sh = sec_tbl + (size_t)i * 40u;
        if ((size_t)(sh + 40u - raw) > raw_size) break;
        uint32_t vsize = rd32_le(sh + 8u);
        uint32_t vaddr = rd32_le(sh + 12u);
        uint32_t rsize = rd32_le(sh + 16u);
        uint32_t rptr  = rd32_le(sh + 20u);
        uint32_t chars = rd32_le(sh + 36u);
        if (rsize > 0u && rptr < raw_size && vaddr < image_size) {
            size_t cpy = rsize;
            if (rptr + cpy > raw_size) cpy = raw_size - rptr;
            if (vaddr + cpy > image_size) cpy = image_size - vaddr;
            memcpy(img + vaddr, raw + rptr, cpy);
        }
        uint32_t span = (vsize > rsize) ? vsize : rsize;
        if ((chars & 0x20000020u) != 0u && vaddr < image_size && span > 0u) {
            uint32_t end_rva = vaddr + span;
            if (end_rva > image_size) end_rva = image_size;
            exec_secs[n_exec].start_va = image_base + vaddr;
            exec_secs[n_exec].end_va   = image_base + end_rva;
            exec_secs[n_exec].is_zcave = (sh[0] == '.' && sh[1] == 'z') ? 1 : 0;
            n_exec++;
        }
    }

    if (image_base != preferred_base) {
        if (reloc_rva == 0u || reloc_sz < 8u || (uint64_t)reloc_rva + reloc_sz > image_size) {
            free(img);
            free(raw_alloc);
            if (err_buf && err_cap) snprintf(err_buf, err_cap, "Relocated PE missing base relocations");
            return -16;
        }
        int32_t delta = (int32_t)(image_base - preferred_base);
        uint32_t off = 0u;
        while (off + 8u <= reloc_sz) {
            uint32_t page_rva = rd32_le(img + reloc_rva + off);
            uint32_t blk_sz   = rd32_le(img + reloc_rva + off + 4u);
            if (blk_sz < 8u || off + blk_sz > reloc_sz) break;
            uint32_t n_ent = (blk_sz - 8u) / 2u;
            for (uint32_t ei = 0u; ei < n_ent; ++ei) {
                uint16_t e = rd16_le(img + reloc_rva + off + 8u + ei * 2u);
                uint32_t rtype = (uint32_t)(e >> 12);
                uint32_t roff  = (uint32_t)(e & 0x0FFFu);
                if (rtype == 3u) { /* IMAGE_REL_BASED_HIGHLOW */
                    uint32_t fix_rva = page_rva + roff;
                    if (fix_rva + 4u <= image_size) {
                        uint32_t v = rd32_le(img + fix_rva) + (uint32_t)delta;
                        img[fix_rva + 0u] = (uint8_t)(v & 0xFFu);
                        img[fix_rva + 1u] = (uint8_t)((v >> 8) & 0xFFu);
                        img[fix_rva + 2u] = (uint8_t)((v >> 16) & 0xFFu);
                        img[fix_rva + 3u] = (uint8_t)((v >> 24) & 0xFFu);
                    }
                }
            }
            off += blk_sz;
        }
    }

    ZcAotModuleHash mod_hash;
    memset(&mod_hash, 0, sizeof(mod_hash));
    mod_hash.image_base = image_base;
    mod_hash.image_size = image_size;
    zc_sha256_mem(raw_alloc, disk_size, mod_hash.sha256);
    const char *bn = strrchr(exe_path, '/');
    if (!bn) bn = strrchr(exe_path, '\\');
    snprintf(mod_hash.name, sizeof(mod_hash.name), "%s", bn ? (bn + 1) : exe_path);

    free(raw_alloc);

    ZcAotImageView view = {
        .base        = img,
        .image_base  = image_base,
        .image_end   = image_base + image_size,
        .exec_bitmap = NULL
    };

    SeedWorklist wl = {0};
    wl.image_base = image_base;
    wl.image_size = image_size;
    wl.queued_bits = (uint8_t *)calloc(1u, (image_size + 7u) >> 3);
    if (!wl.queued_bits) {
        free(img);
        return -12;
    }

    /* Seed 1: OEP & .z* cave entries */
    wl_push(&wl, image_base + entry_rva);
    for (uint32_t i = 0u; i < n_exec; ++i) {
        if (exec_secs[i].is_zcave) {
            wl_push(&wl, exec_secs[i].start_va);
        }
    }

    /* Seed 1B: PE Export Directory functions (essential for sidecar DLLs) */
    {
        if (exp_rva != 0u && exp_sz >= 40u && exp_rva + 40u <= image_size) {
            uint32_t n_funcs = rd32_le(img + exp_rva + 20u);
            uint32_t aof_rva = rd32_le(img + exp_rva + 28u);
            if (n_funcs > 0u && n_funcs <= 4096u && aof_rva != 0u &&
                aof_rva + (uint64_t)n_funcs * 4u <= image_size) {
                for (uint32_t fi = 0u; fi < n_funcs; ++fi) {
                    uint32_t fn_rva = rd32_le(img + aof_rva + fi * 4u);
                    if (fn_rva != 0u) {
                        uint32_t fn_va = image_base + fn_rva;
                        if (is_va_exec(exec_secs, n_exec, fn_va)) {
                            wl_push_with_resume(&wl, exec_secs, n_exec, &view, fn_va);
                        }
                    }
                }
            }
        }
    }

    /* Seed 1C: PE Base Relocation (.reloc) HIGHLOW targets pointing into executable code */
    if (reloc_rva != 0u && reloc_sz >= 8u && (uint64_t)reloc_rva + reloc_sz <= image_size) {
        uint32_t off = 0u;
        while (off + 8u <= reloc_sz) {
            uint32_t page_rva = rd32_le(img + reloc_rva + off);
            uint32_t blk_sz   = rd32_le(img + reloc_rva + off + 4u);
            if (blk_sz < 8u || off + blk_sz > reloc_sz) break;
            uint32_t n_ent = (blk_sz - 8u) / 2u;
            for (uint32_t ei = 0u; ei < n_ent; ++ei) {
                uint16_t e = rd16_le(img + reloc_rva + off + 8u + ei * 2u);
                if ((uint32_t)(e >> 12) == 3u) { /* IMAGE_REL_BASED_HIGHLOW */
                    uint32_t fix_rva = page_rva + (uint32_t)(e & 0x0FFFu);
                    if (fix_rva + 4u <= image_size) {
                        uint32_t tgt_va = rd32_le(img + fix_rva);
                        if (is_va_exec(exec_secs, n_exec, tgt_va)) {
                            uint32_t trva = tgt_va - image_base;
                            if (trva + 2u <= image_size &&
                                !(img[trva] == 0x00u && img[trva + 1u] == 0x00u)) {
                                wl_push_with_resume(&wl, exec_secs, n_exec, &view, tgt_va);
                            }
                        }
                    }
                }
            }
            off += blk_sz;
        }
    }

    /* Seed 2: All E8 rel32 call targets, prologues, and post-trampoline resume sites */
    for (uint32_t i = 0u; i < n_exec; ++i) {
        uint32_t s_va = exec_secs[i].start_va;
        uint32_t e_va = exec_secs[i].end_va;
        for (uint32_t va = s_va; va + 5u <= e_va; ++va) {
            const uint8_t *p = zc_aot_view_ptr(&view, va);
            if (p[0] == 0xE8u) {
                int32_t rel = (int32_t)rd32_le(p + 1u);
                uint32_t tgt = (uint32_t)((int32_t)(va + 5u) + rel);
                if (is_va_exec(exec_secs, n_exec, tgt) && is_common_prologue(zc_aot_view_ptr(&view, tgt), 4u)) {
                    wl_push_with_resume(&wl, exec_secs, n_exec, &view, tgt);
                    wl_push(&wl, va + 5u);
                }
            }
            if ((p[0] == 0x55u && p[1] == 0x8Bu && p[2] == 0xECu) ||
                (p[0] == 0x55u && p[1] == 0x89u && p[2] == 0xE5u) ||
                (p[0] == 0x64u && p[1] == 0xA1u && p[2] == 0x00u && p[3] == 0x00u)) {
                wl_push_with_resume(&wl, exec_secs, n_exec, &view, va);
            } else if ((va & 0xFu) == 0u && p[0] == 0x55u &&
                       (p[1] == 0x57u || p[1] == 0x56u || p[1] == 0x53u)) {
                wl_push_with_resume(&wl, exec_secs, n_exec, &view, va);
            }
            /* Seed 2B: 16-byte-aligned .text immediate pointers (callbacks/static MinGW -O2 fns) */
            if (p[0] == 0x68u || (p[0] >= 0xB8u && p[0] <= 0xBFu)) {
                uint32_t imm_va = rd32_le(p + 1u);
                if ((imm_va & 0xFu) == 0u && is_va_exec(exec_secs, n_exec, imm_va)) {
                    uint32_t rem = (image_base + image_size) - imm_va;
                    if (is_common_prologue(zc_aot_view_ptr(&view, imm_va), rem)) {
                        wl_push_with_resume(&wl, exec_secs, n_exec, &view, imm_va);
                    }
                }
            } else if (p[0] == 0xC7u && va + 6u <= e_va) {
                uint32_t avail = e_va - va;
                if (avail > 15u) avail = 15u;
                uint32_t ilen = x86_32_insn_len(p, avail);
                if (ilen >= 6u && ilen <= avail) {
                    uint32_t imm_va = rd32_le(p + ilen - 4u);
                    if ((imm_va & 0xFu) == 0u && is_va_exec(exec_secs, n_exec, imm_va)) {
                        uint32_t rem = (image_base + image_size) - imm_va;
                        if (is_common_prologue(zc_aot_view_ptr(&view, imm_va), rem)) {
                            wl_push_with_resume(&wl, exec_secs, n_exec, &view, imm_va);
                        }
                    }
                }
            }
        }
    }

    /* Seed 3: 4-byte aligned pointers across image data pointing to code prologues */
    for (uint32_t rva = 0x1000u; rva + 4u <= image_size; rva += 4u) {
        uint32_t ptr_va = rd32_le(img + rva);
        if (is_va_exec(exec_secs, n_exec, ptr_va)) {
            uint32_t rem = (image_base + image_size) - ptr_va;
            if (is_common_prologue(zc_aot_view_ptr(&view, ptr_va), rem)) {
                wl_push_with_resume(&wl, exec_secs, n_exec, &view, ptr_va);
            }
        }
    }

    /* Code emission buffer & block table */
    uint32_t code_cap = 16u * 1024u * 1024u;
    uint8_t *code_buf = (uint8_t *)malloc(code_cap);
    uint32_t blocks_cap = 65536u;
    ZcAotBlockEntry *blocks = (ZcAotBlockEntry *)malloc((size_t)blocks_cap * sizeof(ZcAotBlockEntry));
    if (!code_buf || !blocks) {
        free(wl.items); free(wl.queued_bits); free(img);
        free(code_buf); free(blocks);
        return -13;
    }

    uint32_t code_cursor = 0u;
    if (target_arch == ZC_AOT_ARCH_ARM64) {
        code_cursor = zc_arm64_emit_entry_stub_placeholder(code_buf, code_cap);
    } else {
        code_cursor = zc_x86_64_emit_entry_stub_placeholder(code_buf, code_cap);
    }
    while (code_cursor < 64u) code_buf[code_cursor++] = 0u;
    uint32_t trampoline_off = code_cursor;
    uint32_t tramp_sz = (target_arch == ZC_AOT_ARCH_ARM64)
        ? zc_arm64_emit_loop_trampoline(code_buf + code_cursor, code_cap - code_cursor)
        : zc_x86_64_emit_loop_trampoline(code_buf + code_cursor, code_cap - code_cursor);
    if (tramp_sz == 0u) {
        free(wl.items); free(wl.queued_bits); free(img);
        free(code_buf); free(blocks);
        return -14;
    }
    code_cursor = (code_cursor + tramp_sz + 15u) & ~15u;

    uint32_t n_blocks = 0u;
    uint64_t total_insns = 0ULL;
    uint32_t skipped_unhandled = 0u;
    uint8_t  blk_scratch[16384];

    for (uint32_t q = 0u; q < wl.count; ++q) {
        uint32_t va = wl.items[q];
        if (!is_va_exec(exec_secs, n_exec, va)) continue;

        ZcAotCompiledBlock info;
        uint32_t bsz = (target_arch == ZC_AOT_ARCH_ARM64)
            ? zc_arm64_compile_block(&view, va, blk_scratch, sizeof(blk_scratch), &info)
            : zc_x86_64_compile_block(&view, va, blk_scratch, sizeof(blk_scratch), &info);

        if (bsz == 0u) {
            /* Stopped immediately on unsupported opcode -> advance past single insn & seed next */
            uint32_t avail = view.image_end - va;
            if (avail > 15u) avail = 15u;
            uint32_t ilen = x86_32_insn_len(zc_aot_view_ptr(&view, va), avail);
            if (ilen > 0u && is_va_exec(exec_secs, n_exec, va + ilen)) {
                wl_push(&wl, va + ilen);
                skipped_unhandled++;
            }
            continue;
        }

        if (code_cursor + bsz + 16u > code_cap) {
            uint32_t ncap = code_cap * 2u;
            uint8_t *nb = (uint8_t *)realloc(code_buf, ncap);
            if (!nb) break;
            code_buf = nb;
            code_cap = ncap;
        }
        if (n_blocks >= blocks_cap) {
            uint32_t nbc = blocks_cap * 2u;
            ZcAotBlockEntry *nbk = (ZcAotBlockEntry *)realloc(blocks, (size_t)nbc * sizeof(ZcAotBlockEntry));
            if (!nbk) break;
            blocks = nbk;
            blocks_cap = nbc;
        }

        memcpy(code_buf + code_cursor, blk_scratch, bsz);
        blocks[n_blocks].guest_va    = va;
        blocks[n_blocks].code_offset = code_cursor;
        blocks[n_blocks].guest_bytes = info.guest_bytes;
        blocks[n_blocks].insn_count  = info.insn_count;
        n_blocks++;
        total_insns += info.insn_count;

        code_cursor = (code_cursor + bsz + 15u) & ~15u;

        for (uint8_t s = 0u; s < info.n_succ; ++s) {
            if (is_va_exec(exec_secs, n_exec, info.succ[s])) {
                wl_push(&wl, info.succ[s]);
            }
        }
        if (info.unhandled_va != 0u) {
            uint32_t avail = view.image_end - info.unhandled_va;
            if (avail > 15u) avail = 15u;
            uint32_t ilen = x86_32_insn_len(zc_aot_view_ptr(&view, info.unhandled_va), avail);
            if (ilen > 0u && is_va_exec(exec_secs, n_exec, info.unhandled_va + ilen)) {
                wl_push(&wl, info.unhandled_va + ilen);
                skipped_unhandled++;
            }
        }
    }

    ZcAotBundleHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic           = ZC_AOT_BUNDLE_MAGIC;
    hdr.version         = ZC_AOT_BUNDLE_VERSION;
    hdr.arch            = target_arch;
    hdr.flags           = 0u;
    hdr.trampoline_off  = trampoline_off;
    hdr.block_count     = n_blocks;
    hdr.code_size       = code_cursor;
    hdr.module_count    = 1u;
    hdr.build_timestamp = (uint64_t)time(NULL);

    uint32_t out_bytes = 0u;
    int rc = 0;
    if (write_elf) {
        ZcElfPatchStubFn patch_fn = (target_arch == ZC_AOT_ARCH_ARM64)
            ? zc_arm64_patch_entry_stub
            : zc_x86_64_patch_entry_stub;
        rc = zc_elf_emit_shared_object(
            target_arch, &hdr, &mod_hash, blocks, code_buf, code_cursor,
            0u, patch_fn, NULL, out_path, &out_bytes);
    } else {
        rc = write_raw_aot_bundle(out_path, &hdr, &mod_hash, blocks,
                                  code_buf, code_cursor, &out_bytes);
    }

    free(wl.items);
    free(wl.queued_bits);
    free(img);
    free(code_buf);
    free(blocks);

    if (rc != 0) {
        if (err_buf && err_cap) {
            snprintf(err_buf, err_cap, "%s writer failed (rc=%d)",
                     write_elf ? "ELF emitter" : "Bundle", rc);
        }
        return -15;
    }

    if (out_stats) {
        out_stats->block_count       = n_blocks;
        out_stats->insn_count        = (uint32_t)(total_insns > 0xFFFFFFFFULL ? 0xFFFFFFFFu : total_insns);
        out_stats->code_bytes        = code_cursor;
        out_stats->elf_bytes         = out_bytes;
        out_stats->elapsed_ms        = (uint32_t)(now_ms() - t0);
        out_stats->skipped_unhandled = skipped_unhandled;
    }
    return 0;
}

int zc_aot_compile_pe_to_elf(const char *exe_path,
                             uint32_t target_arch,
                             const char *out_elf_path,
                             ZcAotCompileStats *out_stats,
                             char *err_buf,
                             size_t err_cap) {
    return compile_pe_internal(exe_path, target_arch, 0u, 1, out_elf_path,
                               out_stats, err_buf, err_cap);
}

int zc_aot_compile_pe_to_elf_at_base(const char *exe_path,
                                     uint32_t target_arch,
                                     uint32_t target_image_base,
                                     const char *out_elf_path,
                                     ZcAotCompileStats *out_stats,
                                     char *err_buf,
                                     size_t err_cap) {
    return compile_pe_internal(exe_path, target_arch, target_image_base, 1, out_elf_path,
                               out_stats, err_buf, err_cap);
}

int zc_aot_compile_pe_to_bundle(const char *exe_path,
                                uint32_t target_arch,
                                const char *out_bundle_path,
                                ZcAotCompileStats *out_stats,
                                char *err_buf,
                                size_t err_cap) {
    return compile_pe_internal(exe_path, target_arch, 0u, 0, out_bundle_path,
                               out_stats, err_buf, err_cap);
}

int zc_aot_compile_pe_to_bundle_at_base(const char *exe_path,
                                        uint32_t target_arch,
                                        uint32_t target_image_base,
                                        const char *out_bundle_path,
                                        ZcAotCompileStats *out_stats,
                                        char *err_buf,
                                        size_t err_cap) {
    return compile_pe_internal(exe_path, target_arch, target_image_base, 0, out_bundle_path,
                               out_stats, err_buf, err_cap);
}
