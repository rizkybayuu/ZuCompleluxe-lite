#include "zc_elf_emit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Self-Contained SHA-256
 * ========================================================================= */
static inline uint32_t ror32(uint32_t v, uint32_t n) {
    return (v >> n) | (v << (32u - n));
}

typedef struct ZcSha256Ctx {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t  buf[64];
    size_t   buflen;
} ZcSha256Ctx;

static void sha256_transform(ZcSha256Ctx *ctx, const uint8_t blk[64]) {
    static const uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)blk[i * 4] << 24) |
               ((uint32_t)blk[i * 4 + 1] << 16) |
               ((uint32_t)blk[i * 4 + 2] << 8) |
               ((uint32_t)blk[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = ror32(w[i - 15], 7u) ^ ror32(w[i - 15], 18u) ^ (w[i - 15] >> 3);
        uint32_t s1 = ror32(w[i - 2], 17u) ^ ror32(w[i - 2], 19u) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = ror32(e, 6u) ^ ror32(e, 11u) ^ ror32(e, 25u);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = ror32(a, 2u) ^ ror32(a, 13u) ^ ror32(a, 22u);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
    ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

static void sha256_init(ZcSha256Ctx *ctx) {
    ctx->state[0] = 0x6a09e667u; ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u; ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu; ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu; ctx->state[7] = 0x5be0cd19u;
    ctx->bitlen = 0u;
    ctx->buflen = 0u;
}

static void sha256_update(ZcSha256Ctx *ctx, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    ctx->bitlen += (uint64_t)len * 8ULL;
    while (len > 0u) {
        size_t take = 64u - ctx->buflen;
        if (take > len) take = len;
        memcpy(ctx->buf + ctx->buflen, p, take);
        ctx->buflen += take;
        p += take;
        len -= take;
        if (ctx->buflen == 64u) {
            sha256_transform(ctx, ctx->buf);
            ctx->buflen = 0u;
        }
    }
}

static void sha256_final(ZcSha256Ctx *ctx, uint8_t out[32]) {
    ctx->buf[ctx->buflen++] = 0x80u;
    if (ctx->buflen > 56u) {
        while (ctx->buflen < 64u) ctx->buf[ctx->buflen++] = 0u;
        sha256_transform(ctx, ctx->buf);
        ctx->buflen = 0u;
    }
    while (ctx->buflen < 56u) ctx->buf[ctx->buflen++] = 0u;
    for (int i = 7; i >= 0; --i) {
        ctx->buf[56 + (7 - i)] = (uint8_t)((ctx->bitlen >> (i * 8)) & 0xFFu);
    }
    sha256_transform(ctx, ctx->buf);
    for (int i = 0; i < 8; ++i) {
        out[i * 4 + 0] = (uint8_t)(ctx->state[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
        out[i * 4 + 3] = (uint8_t)(ctx->state[i]);
    }
}

void zc_sha256_mem(const void *data, size_t len, uint8_t out_hash[32]) {
    ZcSha256Ctx ctx;
    sha256_init(&ctx);
    if (data && len > 0u) sha256_update(&ctx, data, len);
    sha256_final(&ctx, out_hash);
}

int zc_sha256_file(const char *path, uint8_t out_hash[32]) {
    if (!path || !out_hash) return -1;
    FILE *fp = fopen(path, "rb");
    if (!fp) return -2;
    ZcSha256Ctx ctx;
    sha256_init(&ctx);
    uint8_t buf[16384];
    for (;;) {
        size_t n = fread(buf, 1u, sizeof(buf), fp);
        if (n > 0u) sha256_update(&ctx, buf, n);
        if (n < sizeof(buf)) {
            if (ferror(fp)) { fclose(fp); return -3; }
            break;
        }
    }
    fclose(fp);
    sha256_final(&ctx, out_hash);
    return 0;
}

/* =========================================================================
 * Minimal ELF64 Definitions (Portably decoupled from <elf.h>)
 * ========================================================================= */
#define ZC_ET_DYN        3u
#define ZC_EM_X86_64     62u
#define ZC_EM_AARCH64    183u

#define ZC_PT_LOAD       1u
#define ZC_PT_DYNAMIC    2u
#define ZC_PT_PHDR       6u
#define ZC_PT_GNU_STACK  0x6474e551u

#define ZC_PF_X          1u
#define ZC_PF_W          2u
#define ZC_PF_R          4u

#define ZC_SHT_PROGBITS  1u
#define ZC_SHT_STRTAB    3u
#define ZC_SHT_HASH      5u
#define ZC_SHT_DYNAMIC   6u
#define ZC_SHT_DYNSYM    11u

#define ZC_SHF_WRITE     1u
#define ZC_SHF_ALLOC     2u
#define ZC_SHF_EXECINSTR 4u

#define ZC_DT_NULL       0
#define ZC_DT_HASH       4
#define ZC_DT_STRTAB     5
#define ZC_DT_SYMTAB     6
#define ZC_DT_STRSZ      10
#define ZC_DT_SYMENT     11
#define ZC_DT_SONAME     14
#define ZC_DT_FLAGS      30
#define ZC_DF_BIND_NOW   8

#define ZC_PAGE_ALIGN    0x4000u

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} ZcElf64_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} ZcElf64_Phdr;

typedef struct {
    uint32_t sh_name;
    uint32_t sh_type;
    uint64_t sh_flags;
    uint64_t sh_addr;
    uint64_t sh_offset;
    uint64_t sh_size;
    uint32_t sh_link;
    uint32_t sh_info;
    uint64_t sh_addralign;
    uint64_t sh_entsize;
} ZcElf64_Shdr;

typedef struct {
    uint32_t st_name;
    uint8_t  st_info;
    uint8_t  st_other;
    uint16_t st_shndx;
    uint64_t st_value;
    uint64_t st_size;
} ZcElf64_Sym;

typedef struct {
    int64_t  d_tag;
    uint64_t d_val;
} ZcElf64_Dyn;

static size_t align_up(size_t v, size_t a) {
    return (v + (a - 1u)) & ~(a - 1u);
}

int zc_elf_emit_shared_object(
    uint32_t target_arch,
    const ZcAotBundleHeader *header,
    const ZcAotModuleHash *modules,
    const ZcAotBlockEntry *blocks,
    uint8_t *code_buf,
    size_t code_size,
    uint32_t stub_entry_off,
    ZcElfPatchStubFn patch_stub_fn,
    void *patch_stub_ctx,
    const char *out_elf_path,
    uint32_t *out_elf_bytes) {

    if (!header || !code_buf || code_size == 0u || !out_elf_path) return -1;

    uint16_t e_machine;
    if (target_arch == ZC_AOT_ARCH_ARM64)       e_machine = ZC_EM_AARCH64;
    else if (target_arch == ZC_AOT_ARCH_X86_64) e_machine = ZC_EM_X86_64;
    else return -2;

    /* String tables */
    static const char kDynStr[] = "\0libzuma_aot.so\0zc_aot_get_bundle\0";
    const uint32_t kSonameOff = 1u;
    const uint32_t kSymNameOff = 16u;

    static const char kShStr[] = "\0.hash\0.dynsym\0.dynstr\0.rodata\0.text\0.dynamic\0.shstrtab\0";
    const uint32_t shn_hash     = 1u;
    const uint32_t shn_dynsym   = 7u;
    const uint32_t shn_dynstr   = 15u;
    const uint32_t shn_rodata   = 23u;
    const uint32_t shn_text     = 31u;
    const uint32_t shn_dynamic  = 37u;
    const uint32_t shn_shstrtab = 46u;

    /* SysV hash table: 1 bucket -> chain of 2 symbols ([0]=UNDEF, [1]=zc_aot_get_bundle) */
    uint32_t hash_tbl[5] = { 1u, 2u, 1u, 0u, 0u };

    const uint16_t n_phdrs = 6u; /* PT_PHDR, PT_LOAD(R), PT_LOAD(RX), PT_LOAD(RW), PT_DYNAMIC, PT_GNU_STACK */
    const uint16_t n_shdrs = 8u; /* NULL, .hash, .dynsym, .dynstr, .rodata, .text, .dynamic, .shstrtab */

    size_t phdr_off   = sizeof(ZcElf64_Ehdr);
    size_t hash_off   = align_up(phdr_off + n_phdrs * sizeof(ZcElf64_Phdr), 8u);
    size_t dynsym_off = align_up(hash_off + sizeof(hash_tbl), 8u);
    size_t dynstr_off = dynsym_off + 2u * sizeof(ZcElf64_Sym);
    size_t rodata_off = align_up(dynstr_off + sizeof(kDynStr), 16u);

    size_t mods_size   = (size_t)header->module_count * sizeof(ZcAotModuleHash);
    size_t blocks_size = (size_t)header->block_count * sizeof(ZcAotBlockEntry);
    size_t rodata_size = sizeof(ZcAotBundleHeader) + mods_size + blocks_size;

    size_t load0_end  = rodata_off + rodata_size;
    size_t text_off   = align_up(load0_end, ZC_PAGE_ALIGN);
    size_t dyn_off    = align_up(text_off + code_size, ZC_PAGE_ALIGN);

    const size_t n_dyn = 8u;
    size_t dyn_size   = n_dyn * sizeof(ZcElf64_Dyn);
    size_t load2_end  = dyn_off + dyn_size;

    size_t shstr_off  = align_up(load2_end, 16u);
    size_t shdr_off   = align_up(shstr_off + sizeof(kShStr), 8u);
    size_t total_size = shdr_off + n_shdrs * sizeof(ZcElf64_Shdr);

    uint8_t *img = (uint8_t *)calloc(1u, total_size);
    if (!img) return -3;

    /* Patch the target-specific PC-relative zc_aot_get_bundle stub before copying .text */
    if (patch_stub_fn) {
        if (patch_stub_fn(code_buf, code_size, (uint64_t)text_off, (uint64_t)rodata_off,
                          patch_stub_ctx) != 0) {
            free(img);
            return -4;
        }
    }

    /* 1. ELF Header */
    ZcElf64_Ehdr *eh = (ZcElf64_Ehdr *)img;
    eh->e_ident[0] = 0x7Fu; eh->e_ident[1] = 'E'; eh->e_ident[2] = 'L'; eh->e_ident[3] = 'F';
    eh->e_ident[4] = 2u;    /* ELFCLASS64 */
    eh->e_ident[5] = 1u;    /* ELFDATA2LSB */
    eh->e_ident[6] = 1u;    /* EV_CURRENT */
    eh->e_type      = ZC_ET_DYN;
    eh->e_machine   = e_machine;
    eh->e_version   = 1u;
    eh->e_entry     = 0u;
    eh->e_phoff     = phdr_off;
    eh->e_shoff     = shdr_off;
    eh->e_flags     = 0u;
    eh->e_ehsize    = sizeof(ZcElf64_Ehdr);
    eh->e_phentsize = sizeof(ZcElf64_Phdr);
    eh->e_phnum     = n_phdrs;
    eh->e_shentsize = sizeof(ZcElf64_Shdr);
    eh->e_shnum     = n_shdrs;
    eh->e_shstrndx  = 7u; /* .shstrtab */

    /* 2. Program Headers */
    ZcElf64_Phdr *ph = (ZcElf64_Phdr *)(img + phdr_off);
    ph[0] = (ZcElf64_Phdr){
        .p_type = ZC_PT_PHDR, .p_flags = ZC_PF_R,
        .p_offset = phdr_off, .p_vaddr = phdr_off, .p_paddr = phdr_off,
        .p_filesz = n_phdrs * sizeof(ZcElf64_Phdr),
        .p_memsz  = n_phdrs * sizeof(ZcElf64_Phdr),
        .p_align  = 8u
    };
    ph[1] = (ZcElf64_Phdr){
        .p_type = ZC_PT_LOAD, .p_flags = ZC_PF_R,
        .p_offset = 0u, .p_vaddr = 0u, .p_paddr = 0u,
        .p_filesz = load0_end, .p_memsz = load0_end,
        .p_align  = ZC_PAGE_ALIGN
    };
    ph[2] = (ZcElf64_Phdr){
        .p_type = ZC_PT_LOAD, .p_flags = ZC_PF_R | ZC_PF_X,
        .p_offset = text_off, .p_vaddr = text_off, .p_paddr = text_off,
        .p_filesz = code_size, .p_memsz = code_size,
        .p_align  = ZC_PAGE_ALIGN
    };
    ph[3] = (ZcElf64_Phdr){
        .p_type = ZC_PT_LOAD, .p_flags = ZC_PF_R | ZC_PF_W,
        .p_offset = dyn_off, .p_vaddr = dyn_off, .p_paddr = dyn_off,
        .p_filesz = dyn_size, .p_memsz = dyn_size,
        .p_align  = ZC_PAGE_ALIGN
    };
    ph[4] = (ZcElf64_Phdr){
        .p_type = ZC_PT_DYNAMIC, .p_flags = ZC_PF_R | ZC_PF_W,
        .p_offset = dyn_off, .p_vaddr = dyn_off, .p_paddr = dyn_off,
        .p_filesz = dyn_size, .p_memsz = dyn_size,
        .p_align  = 8u
    };
    ph[5] = (ZcElf64_Phdr){
        .p_type = ZC_PT_GNU_STACK, .p_flags = ZC_PF_R | ZC_PF_W,
        .p_offset = 0u, .p_vaddr = 0u, .p_paddr = 0u,
        .p_filesz = 0u, .p_memsz = 0u,
        .p_align  = 16u
    };

    /* 3. .hash, .dynsym, .dynstr */
    memcpy(img + hash_off, hash_tbl, sizeof(hash_tbl));

    ZcElf64_Sym *syms = (ZcElf64_Sym *)(img + dynsym_off);
    syms[1].st_name  = kSymNameOff;
    syms[1].st_info  = (uint8_t)((1u << 4) | 2u); /* STB_GLOBAL | STT_FUNC */
    syms[1].st_other = 0u; /* STV_DEFAULT */
    syms[1].st_shndx = 5u; /* .text */
    syms[1].st_value = text_off + stub_entry_off;
    syms[1].st_size  = 32u;

    memcpy(img + dynstr_off, kDynStr, sizeof(kDynStr));

    /* 4. .rodata (ZcAotBundleHeader + modules + blocks) */
    memcpy(img + rodata_off, header, sizeof(ZcAotBundleHeader));
    if (mods_size > 0u && modules) {
        memcpy(img + rodata_off + sizeof(ZcAotBundleHeader), modules, mods_size);
    }
    if (blocks_size > 0u && blocks) {
        memcpy(img + rodata_off + sizeof(ZcAotBundleHeader) + mods_size, blocks, blocks_size);
    }

    /* 5. .text */
    memcpy(img + text_off, code_buf, code_size);

    /* 6. .dynamic */
    ZcElf64_Dyn *dyn = (ZcElf64_Dyn *)(img + dyn_off);
    dyn[0] = (ZcElf64_Dyn){ ZC_DT_SONAME, kSonameOff };
    dyn[1] = (ZcElf64_Dyn){ ZC_DT_HASH,   hash_off };
    dyn[2] = (ZcElf64_Dyn){ ZC_DT_STRTAB, dynstr_off };
    dyn[3] = (ZcElf64_Dyn){ ZC_DT_SYMTAB, dynsym_off };
    dyn[4] = (ZcElf64_Dyn){ ZC_DT_STRSZ,  sizeof(kDynStr) };
    dyn[5] = (ZcElf64_Dyn){ ZC_DT_SYMENT, sizeof(ZcElf64_Sym) };
    dyn[6] = (ZcElf64_Dyn){ ZC_DT_FLAGS,  ZC_DF_BIND_NOW };
    dyn[7] = (ZcElf64_Dyn){ ZC_DT_NULL,   0u };

    /* 7. .shstrtab & Section Headers */
    memcpy(img + shstr_off, kShStr, sizeof(kShStr));

    ZcElf64_Shdr *sh = (ZcElf64_Shdr *)(img + shdr_off);
    sh[1] = (ZcElf64_Shdr){
        .sh_name = shn_hash, .sh_type = ZC_SHT_HASH, .sh_flags = ZC_SHF_ALLOC,
        .sh_addr = hash_off, .sh_offset = hash_off, .sh_size = sizeof(hash_tbl),
        .sh_link = 2u, .sh_addralign = 4u, .sh_entsize = 4u
    };
    sh[2] = (ZcElf64_Shdr){
        .sh_name = shn_dynsym, .sh_type = ZC_SHT_DYNSYM, .sh_flags = ZC_SHF_ALLOC,
        .sh_addr = dynsym_off, .sh_offset = dynsym_off, .sh_size = 2u * sizeof(ZcElf64_Sym),
        .sh_link = 3u, .sh_info = 1u, .sh_addralign = 8u, .sh_entsize = sizeof(ZcElf64_Sym)
    };
    sh[3] = (ZcElf64_Shdr){
        .sh_name = shn_dynstr, .sh_type = ZC_SHT_STRTAB, .sh_flags = ZC_SHF_ALLOC,
        .sh_addr = dynstr_off, .sh_offset = dynstr_off, .sh_size = sizeof(kDynStr),
        .sh_addralign = 1u
    };
    sh[4] = (ZcElf64_Shdr){
        .sh_name = shn_rodata, .sh_type = ZC_SHT_PROGBITS, .sh_flags = ZC_SHF_ALLOC,
        .sh_addr = rodata_off, .sh_offset = rodata_off, .sh_size = rodata_size,
        .sh_addralign = 16u
    };
    sh[5] = (ZcElf64_Shdr){
        .sh_name = shn_text, .sh_type = ZC_SHT_PROGBITS, .sh_flags = ZC_SHF_ALLOC | ZC_SHF_EXECINSTR,
        .sh_addr = text_off, .sh_offset = text_off, .sh_size = code_size,
        .sh_addralign = 16u
    };
    sh[6] = (ZcElf64_Shdr){
        .sh_name = shn_dynamic, .sh_type = ZC_SHT_DYNAMIC, .sh_flags = ZC_SHF_ALLOC | ZC_SHF_WRITE,
        .sh_addr = dyn_off, .sh_offset = dyn_off, .sh_size = dyn_size,
        .sh_link = 3u, .sh_addralign = 8u, .sh_entsize = sizeof(ZcElf64_Dyn)
    };
    sh[7] = (ZcElf64_Shdr){
        .sh_name = shn_shstrtab, .sh_type = ZC_SHT_STRTAB, .sh_flags = 0u,
        .sh_addr = 0u, .sh_offset = shstr_off, .sh_size = sizeof(kShStr),
        .sh_addralign = 1u
    };

    FILE *fp = fopen(out_elf_path, "wb");
    if (!fp) {
        free(img);
        return -5;
    }
    size_t wr = fwrite(img, 1u, total_size, fp);
    fclose(fp);
    free(img);

    if (wr != total_size) return -6;
    if (out_elf_bytes) *out_elf_bytes = (uint32_t)total_size;
    return 0;
}
