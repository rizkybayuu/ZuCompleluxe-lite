#include "zc_x86_64_emit.h"
#include "zc_aot_bundle.h"
#include "zc_native_cpu.h"

#include <stddef.h>
#include <string.h>

/* Host register IDs (0..15) */
enum {
    H_RAX = 0,
    H_RCX = 1,
    H_RDX = 2,
    H_RBX = 3,
    H_RSP = 4,
    H_RBP = 5,
    H_RSI = 6,
    H_RDI = 7,
    H_R8  = 8,
    H_R9  = 9,
    H_R10 = 10,
    H_R11 = 11,
    H_R12 = 12, /* ZcCpu *c */
    H_R13 = 13, /* uint8_t *mem */
    H_R14 = 14, /* void **block_pages (trampoline only) */
    H_R15 = 15  /* uint64_t rem_budget (trampoline only) */
};

/* Pinned guest 32-bit registers: EAX..EDI -> H_* */
static const int kGuestH[8] = {
    H_R8,  /* 0: EAX */
    H_R9,  /* 1: ECX */
    H_R10, /* 2: EDX */
    H_R11, /* 3: EBX */
    H_RBX, /* 4: ESP */
    H_RBP, /* 5: EBP */
    H_RSI, /* 6: ESI */
    H_RDI  /* 7: EDI */
};

typedef struct X64Buf {
    uint8_t *p;
    uint32_t cap;
    uint32_t len;
    int      overflow;
} X64Buf;

static inline void eb(X64Buf *b, uint8_t v) {
    if (b->len < b->cap) b->p[b->len++] = v;
    else b->overflow = 1;
}

static inline void eu16(X64Buf *b, uint16_t v) {
    eb(b, (uint8_t)(v & 0xFFu));
    eb(b, (uint8_t)((v >> 8) & 0xFFu));
}

static inline void eu32(X64Buf *b, uint32_t v) {
    eb(b, (uint8_t)(v & 0xFFu));
    eb(b, (uint8_t)((v >> 8) & 0xFFu));
    eb(b, (uint8_t)((v >> 16) & 0xFFu));
    eb(b, (uint8_t)((v >> 24) & 0xFFu));
}

static inline void em_rex_opt(X64Buf *b, int w, int r, int x, int bn) {
    uint8_t v = 0x40u | (w ? 8u : 0u) | ((r >= 8) ? 4u : 0u) |
                ((x >= 8) ? 2u : 0u) | ((bn >= 8) ? 1u : 0u);
    if (v != 0x40u) eb(b, v);
}

static inline void em_rex8(X64Buf *b, int r, int x, int bn) {
    uint8_t v = 0x40u | ((r >= 8) ? 4u : 0u) | ((x >= 8) ? 2u : 0u) | ((bn >= 8) ? 1u : 0u);
    if (v != 0x40u || (r >= 4 && r <= 7) || (bn >= 4 && bn <= 7)) eb(b, v);
}

static inline uint8_t modrm(int mod, int reg, int rm) {
    return (uint8_t)(((mod & 3) << 6) | ((reg & 7) << 3) | (rm & 7));
}

static inline uint8_t sib(int scale, int idx, int base) {
    return (uint8_t)(((scale & 3) << 6) | ((idx & 7) << 3) | (base & 7));
}

static void em_op_cpu_disp(X64Buf *b, int is64, uint8_t op, int reg, uint32_t disp) {
    em_rex_opt(b, is64, reg, 0, H_R12);
    eb(b, op);
    eb(b, modrm(2, reg, 4));
    eb(b, sib(0, 4, 4));
    eu32(b, disp);
}

static void em_mov_cpu_to_r32(X64Buf *b, int dst, uint32_t disp) {
    em_op_cpu_disp(b, 0, 0x8Bu, dst, disp);
}
static void em_mov_r32_to_cpu(X64Buf *b, uint32_t disp, int src) {
    em_op_cpu_disp(b, 0, 0x89u, src, disp);
}
static void em_mov_cpu_to_r64(X64Buf *b, int dst, uint32_t disp) {
    em_op_cpu_disp(b, 1, 0x8Bu, dst, disp);
}
static void em_movzx8_cpu(X64Buf *b, int dst, uint32_t disp) {
    em_rex_opt(b, 0, dst, 0, H_R12);
    eb(b, 0x0Fu); eb(b, 0xB6u);
    eb(b, modrm(2, dst, 4));
    eb(b, sib(0, 4, 4));
    eu32(b, disp);
}
static void em_mov_imm8_to_cpu(X64Buf *b, uint32_t disp, uint8_t val) {
    em_rex_opt(b, 0, 0, 0, H_R12);
    eb(b, 0xC6u);
    eb(b, modrm(2, 0, 4));
    eb(b, sib(0, 4, 4));
    eu32(b, disp);
    eb(b, val);
}
static void em_setcc_cpu(X64Buf *b, uint8_t cc_op2, uint32_t disp) {
    em_rex_opt(b, 0, 0, 0, H_R12);
    eb(b, 0x0Fu); eb(b, cc_op2);
    eb(b, modrm(2, 0, 4));
    eb(b, sib(0, 4, 4));
    eu32(b, disp);
}

static void em_ld_mem32(X64Buf *b, int dst, int idx_h) {
    em_rex_opt(b, 0, dst, idx_h, H_R13);
    eb(b, 0x8Bu);
    eb(b, modrm(1, dst, 4));
    eb(b, sib(0, idx_h, 5));
    eb(b, 0x00u);
}
static void em_st_mem32(X64Buf *b, int idx_h, int src) {
    em_rex_opt(b, 0, src, idx_h, H_R13);
    eb(b, 0x89u);
    eb(b, modrm(1, src, 4));
    eb(b, sib(0, idx_h, 5));
    eb(b, 0x00u);
}
static void em_ld_mem16_zx(X64Buf *b, int dst, int idx_h) {
    em_rex_opt(b, 0, dst, idx_h, H_R13);
    eb(b, 0x0Fu); eb(b, 0xB7u);
    eb(b, modrm(1, dst, 4));
    eb(b, sib(0, idx_h, 5));
    eb(b, 0x00u);
}
static void em_st_mem16(X64Buf *b, int idx_h, int src) {
    eb(b, 0x66u);
    em_rex_opt(b, 0, src, idx_h, H_R13);
    eb(b, 0x89u);
    eb(b, modrm(1, src, 4));
    eb(b, sib(0, idx_h, 5));
    eb(b, 0x00u);
}
static void em_ld_mem8_zx(X64Buf *b, int dst, int idx_h) {
    em_rex_opt(b, 0, dst, idx_h, H_R13);
    eb(b, 0x0Fu); eb(b, 0xB6u);
    eb(b, modrm(1, dst, 4));
    eb(b, sib(0, idx_h, 5));
    eb(b, 0x00u);
}
static void em_st_mem8(X64Buf *b, int idx_h, int src) {
    em_rex8(b, src, idx_h, H_R13);
    eb(b, 0x88u);
    eb(b, modrm(1, src, 4));
    eb(b, sib(0, idx_h, 5));
    eb(b, 0x00u);
}

static void em_mov_rr32(X64Buf *b, int dst, int src) {
    if (dst == src) return;
    em_rex_opt(b, 0, src, 0, dst);
    eb(b, 0x89u);
    eb(b, modrm(3, src, dst));
}
static void em_mov_rr64(X64Buf *b, int dst, int src) {
    if (dst == src) return;
    em_rex_opt(b, 1, src, 0, dst);
    eb(b, 0x89u);
    eb(b, modrm(3, src, dst));
}
static void em_mov_r32_imm32(X64Buf *b, int dst, uint32_t imm) {
    em_rex_opt(b, 0, 0, 0, dst);
    eb(b, (uint8_t)(0xB8u + (dst & 7)));
    eu32(b, imm);
}
static void em_add_r32_imm32(X64Buf *b, int dst, int32_t imm) {
    em_rex_opt(b, 0, 0, 0, dst);
    if (imm >= -128 && imm <= 127) {
        eb(b, 0x83u); eb(b, modrm(3, 0, dst)); eb(b, (uint8_t)(int8_t)imm);
    } else {
        eb(b, 0x81u); eb(b, modrm(3, 0, dst)); eu32(b, (uint32_t)imm);
    }
}
static void em_sub_r32_imm32(X64Buf *b, int dst, int32_t imm) {
    em_rex_opt(b, 0, 0, 0, dst);
    if (imm >= -128 && imm <= 127) {
        eb(b, 0x83u); eb(b, modrm(3, 5, dst)); eb(b, (uint8_t)(int8_t)imm);
    } else {
        eb(b, 0x81u); eb(b, modrm(3, 5, dst)); eu32(b, (uint32_t)imm);
    }
}
static void em_shl_r32_imm8(X64Buf *b, int dst, uint8_t cnt) {
    cnt &= 31u;
    if (cnt == 0u) return;
    em_rex_opt(b, 0, 0, 0, dst);
    if (cnt == 1u) { eb(b, 0xD1u); eb(b, modrm(3, 4, dst)); }
    else           { eb(b, 0xC1u); eb(b, modrm(3, 4, dst)); eb(b, cnt); }
}

/* =========================================================================
 * Public Entry Stub + Trampoline
 * ========================================================================= */
uint32_t zc_x86_64_emit_entry_stub_placeholder(uint8_t *out_bytes, uint32_t cap_bytes) {
    if (!out_bytes || cap_bytes < ZC_X86_64_STUB_SIZE) return 0u;
    memset(out_bytes, 0x90, ZC_X86_64_STUB_SIZE);
    return ZC_X86_64_STUB_SIZE;
}

int zc_x86_64_patch_entry_stub(uint8_t *code_buf, size_t code_size,
                               uint64_t code_vaddr, uint64_t rodata_vaddr,
                               void *user_ctx) {
    (void)user_ctx;
    if (!code_buf || code_size < ZC_X86_64_STUB_SIZE) return -1;
    X64Buf b = { code_buf, ZC_X86_64_STUB_SIZE, 0u, 0 };

    eb(&b, 0x48u); eb(&b, 0x85u); eb(&b, 0xFFu); /* test rdi, rdi */
    eb(&b, 0x74u); eb(&b, 0x0Au);                /* jz +10 */
    eb(&b, 0x48u); eb(&b, 0x8Du); eb(&b, 0x05u); eu32(&b, (uint32_t)(int32_t)-12);
    eb(&b, 0x48u); eb(&b, 0x89u); eb(&b, 0x07u); /* mov [rdi], rax */
    int32_t disp = (int32_t)((int64_t)rodata_vaddr - (int64_t)(code_vaddr + 22ULL));
    eb(&b, 0x48u); eb(&b, 0x8Du); eb(&b, 0x05u); eu32(&b, (uint32_t)disp);
    eb(&b, 0xC3u);                               /* ret */
    while (b.len < ZC_X86_64_STUB_SIZE) eb(&b, 0x90u);
    return b.overflow ? -2 : 0;
}

uint32_t zc_x86_64_emit_loop_trampoline(uint8_t *out_bytes, uint32_t cap_bytes) {
    if (!out_bytes || cap_bytes < 512u) return 0u;
    X64Buf b = { out_bytes, cap_bytes, 0u, 0 };

    eb(&b, 0x53u);
    eb(&b, 0x55u);
    eb(&b, 0x41u); eb(&b, 0x54u);
    eb(&b, 0x41u); eb(&b, 0x55u);
    eb(&b, 0x41u); eb(&b, 0x56u);
    eb(&b, 0x41u); eb(&b, 0x57u);
    eb(&b, 0x48u); eb(&b, 0x83u); eb(&b, 0xECu); eb(&b, 24u);

    eb(&b, 0x89u); eb(&b, 0x54u); eb(&b, 0x24u); eb(&b, 0x00u);
    eb(&b, 0x89u); eb(&b, 0x4Cu); eb(&b, 0x24u); eb(&b, 0x04u);
    eb(&b, 0x31u); eb(&b, 0xC0u);
    eb(&b, 0x48u); eb(&b, 0x85u); eb(&b, 0xF6u);
    eb(&b, 0x0Fu); eb(&b, 0x95u); eb(&b, 0xC0u);
    eb(&b, 0x88u); eb(&b, 0x44u); eb(&b, 0x24u); eb(&b, 0x08u);

    em_mov_rr64(&b, H_R12, H_RDI);
    em_mov_rr64(&b, H_R15, H_RSI);
    em_mov_rr64(&b, H_R14, H_R8);

    em_mov_cpu_to_r64(&b, H_R13, (uint32_t)offsetof(ZcCpu, mem));
    for (int i = 0; i < 8; ++i) {
        em_mov_cpu_to_r32(&b, kGuestH[i], (uint32_t)(offsetof(ZcCpu, eax) + (size_t)i * 4u));
    }
    em_mov_cpu_to_r32(&b, H_RAX, (uint32_t)offsetof(ZcCpu, eip));

    uint32_t loop_top = b.len;
    uint32_t fix_ex[7];

    /* 1. expected_ret_va */
    eb(&b, 0x3Bu); eb(&b, 0x44u); eb(&b, 0x24u); eb(&b, 0x00u);
    eb(&b, 0x0Fu); eb(&b, 0x84u); fix_ex[0] = b.len; eu32(&b, 0u);

    /* 2. ESP >= min_unwind_esp */
    eb(&b, 0x3Bu); eb(&b, 0x5Cu); eb(&b, 0x24u); eb(&b, 0x04u);
    eb(&b, 0x0Fu); eb(&b, 0x83u); fix_ex[1] = b.len; eu32(&b, 0u);

    /* 3. eax >= 0x7EFF0000 */
    eb(&b, 0x3Du); eu32(&b, 0x7EFF0000u);
    eb(&b, 0x0Fu); eb(&b, 0x83u); fix_ex[2] = b.len; eu32(&b, 0u);

    /* 4. stop_flag */
    em_rex_opt(&b, 0, 0, 0, H_R12);
    eb(&b, 0x83u); eb(&b, modrm(2, 7, 4)); eb(&b, sib(0, 4, 4));
    eu32(&b, (uint32_t)offsetof(ZcCpu, stop_flag)); eb(&b, 0u);
    eb(&b, 0x0Fu); eb(&b, 0x85u); fix_ex[3] = b.len; eu32(&b, 0u);

    /* 5. Lookup block_pages[eax >> 12][eax & 0xFFF] */
    em_mov_rr32(&b, H_RDX, H_RAX);
    eb(&b, 0xC1u); eb(&b, modrm(3, 5, H_RDX)); eb(&b, 12u);
    eb(&b, 0x49u); eb(&b, 0x8Bu); eb(&b, modrm(0, H_RDX, 4)); eb(&b, sib(3, H_RDX, 6));
    eb(&b, 0x48u); eb(&b, 0x85u); eb(&b, modrm(3, H_RDX, H_RDX));
    eb(&b, 0x0Fu); eb(&b, 0x84u); fix_ex[4] = b.len; eu32(&b, 0u);

    em_mov_rr32(&b, H_RCX, H_RAX);
    eb(&b, 0x81u); eb(&b, modrm(3, 4, H_RCX)); eu32(&b, 0xFFFu);
    eb(&b, 0x48u); eb(&b, 0x8Bu); eb(&b, modrm(0, H_RCX, 4)); eb(&b, sib(3, H_RCX, H_RDX));
    eb(&b, 0x48u); eb(&b, 0x85u); eb(&b, modrm(3, H_RCX, H_RCX));
    eb(&b, 0x0Fu); eb(&b, 0x84u); fix_ex[5] = b.len; eu32(&b, 0u);

    eb(&b, 0xFFu); eb(&b, modrm(3, 2, H_RCX)); /* call rcx */

    /* Update c->insns_executed += (uint64_t)edx */
    eb(&b, 0x89u); eb(&b, 0xD2u); /* mov edx, edx (explicit zero-ext!) */
    em_op_cpu_disp(&b, 1, 0x01u, H_RDX, (uint32_t)offsetof(ZcCpu, insns_executed));

    /* Check budget */
    eb(&b, 0x80u); eb(&b, 0x7Cu); eb(&b, 0x24u); eb(&b, 0x08u); eb(&b, 0x00u);
    eb(&b, 0x74u); uint32_t idx_nobud = b.len; eb(&b, 0u);
    eb(&b, 0x49u); eb(&b, 0x29u); eb(&b, modrm(3, H_RDX, H_R15));
    eb(&b, 0x0Fu); eb(&b, 0x86u); fix_ex[6] = b.len; eu32(&b, 0u);

    b.p[idx_nobud] = (uint8_t)(b.len - (idx_nobud + 1u));
    eb(&b, 0xE9u);
    int32_t jmp_back = (int32_t)loop_top - (int32_t)(b.len + 4u);
    eu32(&b, (uint32_t)jmp_back);

    uint32_t exit_off = b.len;
    for (int k = 0; k < 7; ++k) {
        int32_t rel = (int32_t)exit_off - (int32_t)(fix_ex[k] + 4u);
        memcpy(b.p + fix_ex[k], &rel, 4);
    }

    em_mov_r32_to_cpu(&b, (uint32_t)offsetof(ZcCpu, eip), H_RAX);
    for (int i = 0; i < 8; ++i) {
        em_mov_r32_to_cpu(&b, (uint32_t)(offsetof(ZcCpu, eax) + (size_t)i * 4u), kGuestH[i]);
    }

    eb(&b, 0x48u); eb(&b, 0x83u); eb(&b, 0xC4u); eb(&b, 24u);
    eb(&b, 0x41u); eb(&b, 0x5Fu);
    eb(&b, 0x41u); eb(&b, 0x5Eu);
    eb(&b, 0x41u); eb(&b, 0x5Du);
    eb(&b, 0x41u); eb(&b, 0x5Cu);
    eb(&b, 0x5Du);
    eb(&b, 0x5Bu);
    eb(&b, 0xC3u);

    return b.overflow ? 0u : b.len;
}

/* =========================================================================
 * Effective Address & Operand Helpers
 * ========================================================================= */
static void emit_lea_ea(X64Buf *b, int dst_h, const ZcModRmInfo *m) {
    int has_base = (m->base != 0xFFu);
    int has_idx  = (m->has_sib && m->idx != 4u);
    int base_h   = has_base ? kGuestH[m->base] : 0;
    int idx_h    = has_idx ? kGuestH[m->idx] : 0;
    int32_t disp = m->has_disp ? m->disp : 0;

    if (has_base && has_idx) {
        int need_disp32 = (disp != 0 || (base_h & 7) == 5);
        em_rex_opt(b, 0, dst_h, idx_h, base_h);
        eb(b, 0x8Du);
        eb(b, modrm(need_disp32 ? 2 : 0, dst_h, 4));
        eb(b, sib(m->scale, idx_h, base_h));
        if (need_disp32) eu32(b, (uint32_t)disp);
    } else if (has_base) {
        if (disp == 0) {
            em_mov_rr32(b, dst_h, base_h);
        } else {
            em_rex_opt(b, 0, dst_h, 0, base_h);
            eb(b, 0x8Du);
            eb(b, modrm(2, dst_h, base_h));
            eu32(b, (uint32_t)disp);
        }
    } else if (has_idx) {
        em_rex_opt(b, 0, dst_h, idx_h, 5);
        eb(b, 0x8Du);
        eb(b, modrm(0, dst_h, 4));
        eb(b, sib(m->scale, idx_h, 5));
        eu32(b, (uint32_t)disp);
    } else {
        em_mov_r32_imm32(b, dst_h, (uint32_t)disp);
    }
}

static void emit_load_reg8(X64Buf *b, int dst_h, int x86_r) {
    if (x86_r < 4) {
        int src = kGuestH[x86_r];
        em_rex_opt(b, 0, dst_h, 0, src);
        eb(b, 0x0Fu); eb(b, 0xB6u);
        eb(b, modrm(3, dst_h, src));
    } else {
        int src = kGuestH[x86_r - 4];
        em_mov_rr32(b, dst_h, src);
        em_rex_opt(b, 0, 0, 0, dst_h);
        eb(b, 0xC1u); eb(b, modrm(3, 5, dst_h)); eb(b, 8u);
        em_rex_opt(b, 0, 0, 0, dst_h);
        eb(b, 0x81u); eb(b, modrm(3, 4, dst_h)); eu32(b, 0xFFu);
    }
}

static void emit_store_reg8(X64Buf *b, int x86_r, int src_h) {
    if (x86_r < 4) {
        int dst = kGuestH[x86_r];
        em_rex8(b, src_h, 0, dst);
        eb(b, 0x88u);
        eb(b, modrm(3, src_h, dst));
    } else {
        int dst = kGuestH[x86_r - 4];
        int tmp = (src_h == H_RCX) ? H_RDX : H_RCX;
        em_rex_opt(b, 0, tmp, 0, src_h);
        eb(b, 0x0Fu); eb(b, 0xB6u); eb(b, modrm(3, tmp, src_h));
        em_shl_r32_imm8(b, tmp, 8u);
        em_rex_opt(b, 0, 0, 0, dst);
        eb(b, 0x81u); eb(b, modrm(3, 4, dst)); eu32(b, 0xFFFF00FFu);
        em_rex_opt(b, 0, tmp, 0, dst);
        eb(b, 0x09u); eb(b, modrm(3, tmp, dst));
    }
}

static void emit_load_rm32(X64Buf *b, int dst_h, const ZcModRmInfo *m) {
    if (m->mod == 3u) em_mov_rr32(b, dst_h, kGuestH[m->rm]);
    else { emit_lea_ea(b, H_RAX, m); em_ld_mem32(b, dst_h, H_RAX); }
}
static void emit_store_rm32_ea_rax(X64Buf *b, const ZcModRmInfo *m, int src_h) {
    if (m->mod == 3u) em_mov_rr32(b, kGuestH[m->rm], src_h);
    else em_st_mem32(b, H_RAX, src_h);
}
static void emit_load_rm16(X64Buf *b, int dst_h, const ZcModRmInfo *m) {
    if (m->mod == 3u) {
        int src = kGuestH[m->rm];
        em_rex_opt(b, 0, dst_h, 0, src);
        eb(b, 0x0Fu); eb(b, 0xB7u); eb(b, modrm(3, dst_h, src));
    } else {
        emit_lea_ea(b, H_RAX, m);
        em_ld_mem16_zx(b, dst_h, H_RAX);
    }
}
static void emit_store_rm16_ea_rax(X64Buf *b, const ZcModRmInfo *m, int src_h) {
    if (m->mod == 3u) {
        int dst = kGuestH[m->rm];
        eb(b, 0x66u);
        em_rex_opt(b, 0, src_h, 0, dst);
        eb(b, 0x89u); eb(b, modrm(3, src_h, dst));
    } else {
        em_st_mem16(b, H_RAX, src_h);
    }
}
static void emit_load_rm8(X64Buf *b, int dst_h, const ZcModRmInfo *m) {
    if (m->mod == 3u) emit_load_reg8(b, dst_h, m->rm);
    else { emit_lea_ea(b, H_RAX, m); em_ld_mem8_zx(b, dst_h, H_RAX); }
}
static void emit_store_rm8_ea_rax(X64Buf *b, const ZcModRmInfo *m, int src_h) {
    if (m->mod == 3u) emit_store_reg8(b, m->rm, src_h);
    else em_st_mem8(b, H_RAX, src_h);
}

static void emit_push32(X64Buf *b, int val_h) {
    em_sub_r32_imm32(b, H_RBX, 4);
    em_st_mem32(b, H_RBX, val_h);
}
static void emit_pop32(X64Buf *b, int dst_h) {
    em_ld_mem32(b, H_RCX, H_RBX);
    em_add_r32_imm32(b, H_RBX, 4);
    em_mov_rr32(b, dst_h, H_RCX);
}

static void emit_capture_flags(X64Buf *b, int save_cf, int save_of, int af_mode) {
    if (save_cf == 1) em_setcc_cpu(b, 0x92u, (uint32_t)offsetof(ZcCpu, cf));
    else if (save_cf == 0) em_mov_imm8_to_cpu(b, (uint32_t)offsetof(ZcCpu, cf), 0u);

    em_setcc_cpu(b, 0x9Au, (uint32_t)offsetof(ZcCpu, pf));
    em_setcc_cpu(b, 0x94u, (uint32_t)offsetof(ZcCpu, zf));
    em_setcc_cpu(b, 0x98u, (uint32_t)offsetof(ZcCpu, sf));

    if (save_of == 1) em_setcc_cpu(b, 0x90u, (uint32_t)offsetof(ZcCpu, of));
    else if (save_of == 0) em_mov_imm8_to_cpu(b, (uint32_t)offsetof(ZcCpu, of), 0u);

    if (af_mode == 1) {
        eb(b, 0x9Cu); /* pushfq */
        eb(b, 0x59u); /* pop rcx */
        eb(b, 0xC1u); eb(b, 0xE9u); eb(b, 4u);
        eb(b, 0x83u); eb(b, 0xE1u); eb(b, 1u);
        em_rex8(b, H_RCX, 0, H_R12);
        eb(b, 0x88u); eb(b, modrm(2, H_RCX, 4)); eb(b, sib(0, 4, 4));
        eu32(b, (uint32_t)offsetof(ZcCpu, af));
    } else if (af_mode == 0) {
        em_mov_imm8_to_cpu(b, (uint32_t)offsetof(ZcCpu, af), 0u);
    }
}

static void emit_bt_cf(X64Buf *b) {
    em_movzx8_cpu(b, H_RCX, (uint32_t)offsetof(ZcCpu, cf));
    eb(b, 0x0Fu); eb(b, 0xBAu); eb(b, modrm(3, 4, H_RCX)); eb(b, 0u);
}

static void emit_alu32_rr(X64Buf *b, int row, int a_h, int b_h) {
    int op = row & 7;
    if (op == 2 || op == 3) emit_bt_cf(b);
    static const uint8_t kOpc[8] = { 0x01u, 0x09u, 0x11u, 0x19u, 0x21u, 0x29u, 0x31u, 0x39u };
    em_rex_opt(b, 0, b_h, 0, a_h);
    eb(b, kOpc[op]);
    eb(b, modrm(3, b_h, a_h));
    if (op == 1 || op == 4 || op == 6) emit_capture_flags(b, 0, 0, 0);
    else emit_capture_flags(b, 1, 1, 1);
}

static void emit_alu32_ri(X64Buf *b, int row, int a_h, uint32_t imm) {
    int op = row & 7;
    if (op == 2 || op == 3) emit_bt_cf(b);
    em_rex_opt(b, 0, 0, 0, a_h);
    if ((int32_t)imm >= -128 && (int32_t)imm <= 127) {
        eb(b, 0x83u); eb(b, modrm(3, op, a_h)); eb(b, (uint8_t)(int8_t)(int32_t)imm);
    } else {
        eb(b, 0x81u); eb(b, modrm(3, op, a_h)); eu32(b, imm);
    }
    if (op == 1 || op == 4 || op == 6) emit_capture_flags(b, 0, 0, 0);
    else emit_capture_flags(b, 1, 1, 1);
}

static void emit_alu8_rr(X64Buf *b, int row, int a_h, int b_h) {
    int op = row & 7;
    if (op == 2 || op == 3) emit_bt_cf(b);
    static const uint8_t kOpc[8] = { 0x00u, 0x08u, 0x10u, 0x18u, 0x20u, 0x28u, 0x30u, 0x38u };
    em_rex8(b, b_h, 0, a_h);
    eb(b, kOpc[op]);
    eb(b, modrm(3, b_h, a_h));
    if (op == 1 || op == 4 || op == 6) emit_capture_flags(b, 0, 0, 0);
    else emit_capture_flags(b, 1, 1, 1);
}

static void emit_alu8_ri(X64Buf *b, int row, int a_h, uint8_t imm8) {
    int op = row & 7;
    if (op == 2 || op == 3) emit_bt_cf(b);
    em_rex8(b, 0, 0, a_h);
    eb(b, 0x80u); eb(b, modrm(3, op, a_h)); eb(b, imm8);
    if (op == 1 || op == 4 || op == 6) emit_capture_flags(b, 0, 0, 0);
    else emit_capture_flags(b, 1, 1, 1);
}

static void emit_inc32(X64Buf *b, int h_reg) {
    em_rex_opt(b, 0, 0, 0, h_reg);
    eb(b, 0xFFu); eb(b, modrm(3, 0, h_reg));
    emit_capture_flags(b, -1, 1, 1);
}

static void emit_dec32(X64Buf *b, int h_reg) {
    em_rex_opt(b, 0, 0, 0, h_reg);
    eb(b, 0xFFu); eb(b, modrm(3, 1, h_reg));
    emit_capture_flags(b, -1, 1, 1);
}

static void emit_eval_cc(X64Buf *b, int dst_h, int cc) {
    int tmp = (dst_h == H_RCX) ? H_RDX : H_RCX;
    switch (cc & 15) {
        case 0: em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, of)); break;
        case 1: em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, of)); eb(b, 0x83u); eb(b, modrm(3, 6, dst_h)); eb(b, 1u); break;
        case 2: em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, cf)); break;
        case 3: em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, cf)); eb(b, 0x83u); eb(b, modrm(3, 6, dst_h)); eb(b, 1u); break;
        case 4: em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, zf)); break;
        case 5: em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, zf)); eb(b, 0x83u); eb(b, modrm(3, 6, dst_h)); eb(b, 1u); break;
        case 6:
            em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, cf));
            em_movzx8_cpu(b, tmp,   (uint32_t)offsetof(ZcCpu, zf));
            eb(b, 0x09u); eb(b, modrm(3, tmp, dst_h));
            break;
        case 7:
            em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, cf));
            em_movzx8_cpu(b, tmp,   (uint32_t)offsetof(ZcCpu, zf));
            eb(b, 0x09u); eb(b, modrm(3, tmp, dst_h));
            eb(b, 0x83u); eb(b, modrm(3, 6, dst_h)); eb(b, 1u);
            break;
        case 8: em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, sf)); break;
        case 9: em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, sf)); eb(b, 0x83u); eb(b, modrm(3, 6, dst_h)); eb(b, 1u); break;
        case 10: em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, pf)); break;
        case 11: em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, pf)); eb(b, 0x83u); eb(b, modrm(3, 6, dst_h)); eb(b, 1u); break;
        case 12:
            em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, sf));
            em_movzx8_cpu(b, tmp,   (uint32_t)offsetof(ZcCpu, of));
            eb(b, 0x31u); eb(b, modrm(3, tmp, dst_h));
            break;
        case 13:
            em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, sf));
            em_movzx8_cpu(b, tmp,   (uint32_t)offsetof(ZcCpu, of));
            eb(b, 0x31u); eb(b, modrm(3, tmp, dst_h));
            eb(b, 0x83u); eb(b, modrm(3, 6, dst_h)); eb(b, 1u);
            break;
        case 14:
            em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, sf));
            em_movzx8_cpu(b, tmp,   (uint32_t)offsetof(ZcCpu, of));
            eb(b, 0x31u); eb(b, modrm(3, tmp, dst_h));
            em_movzx8_cpu(b, tmp,   (uint32_t)offsetof(ZcCpu, zf));
            eb(b, 0x09u); eb(b, modrm(3, tmp, dst_h));
            break;
        case 15:
            em_movzx8_cpu(b, dst_h, (uint32_t)offsetof(ZcCpu, sf));
            em_movzx8_cpu(b, tmp,   (uint32_t)offsetof(ZcCpu, of));
            eb(b, 0x31u); eb(b, modrm(3, tmp, dst_h));
            em_movzx8_cpu(b, tmp,   (uint32_t)offsetof(ZcCpu, zf));
            eb(b, 0x09u); eb(b, modrm(3, tmp, dst_h));
            eb(b, 0x83u); eb(b, modrm(3, 6, dst_h)); eb(b, 1u);
            break;
    }
}

static void emit_imul32_rr(X64Buf *b, int dst_h, int src_h) {
    em_rex_opt(b, 0, dst_h, 0, src_h);
    eb(b, 0x0Fu); eb(b, 0xAFu); eb(b, modrm(3, dst_h, src_h));
    em_setcc_cpu(b, 0x92u, (uint32_t)offsetof(ZcCpu, cf));
    em_setcc_cpu(b, 0x90u, (uint32_t)offsetof(ZcCpu, of));
}

static void emit_shift_imm32(X64Buf *b, int subop, int h_reg, uint8_t cnt) {
    cnt &= 0x1Fu;
    if (cnt == 0u) return;
    int sreg = (subop == 6) ? 4 : subop;
    em_rex_opt(b, 0, 0, 0, h_reg);
    if (cnt == 1u) { eb(b, 0xD1u); eb(b, modrm(3, sreg, h_reg)); }
    else           { eb(b, 0xC1u); eb(b, modrm(3, sreg, h_reg)); eb(b, cnt); }
    emit_capture_flags(b, 1, 1, -1);
}

static void emit_shift_cl32(X64Buf *b, int subop, int h_reg) {
    em_mov_rr32(b, H_RCX, kGuestH[1]);
    eb(b, 0x83u); eb(b, modrm(3, 4, H_RCX)); eb(b, 0x1Fu);
    eb(b, 0x74u); uint32_t idx_skip = b->len; eb(b, 0u);
    int sreg = (subop == 6) ? 4 : subop;
    em_rex_opt(b, 0, 0, 0, h_reg);
    eb(b, 0xD3u); eb(b, modrm(3, sreg, h_reg));
    emit_capture_flags(b, 1, 1, -1);
    b->p[idx_skip] = (uint8_t)(b->len - (idx_skip + 1u));
}

static void emit_fs_ea_to_rdx(X64Buf *b, const ZcModRmInfo *m) {
    emit_lea_ea(b, H_RDX, m);
    em_op_cpu_disp(b, 0, 0x03u, H_RDX, (uint32_t)offsetof(ZcCpu, teb_va));
}

uint32_t zc_x86_64_compile_block(const ZcAotImageView *view, uint32_t start_va,
                                   uint8_t *out_bytes, uint32_t cap_bytes,
                                   ZcAotCompiledBlock *out_info) {
    if (!view || !out_bytes || cap_bytes < 64u) return 0u;
    if (out_info) {
        memset(out_info, 0, sizeof(*out_info));
        out_info->start_va = start_va;
    }

    X64Buf b = { out_bytes, cap_bytes, 0u, 0 };
    uint32_t page_end = (start_va & ~0xFFFu) + 0x1000u;
    uint32_t va = start_va;
    uint32_t insn_cnt = 0u;
    int term = 0;
    uint32_t succ[2] = { 0u, 0u };
    uint8_t n_succ = 0u;

    while (!term && insn_cnt < ZC_AOT_MAX_BLOCK_INSNS && va < page_end && b.len + 256u < b.cap) {
        if (!zc_aot_view_can_read(view, va, 1u)) break;
        uint32_t avail = page_end - va;
        if (avail > view->image_end - va) avail = view->image_end - va;
        if (avail > 15u) avail = 15u;
        const uint8_t *p = zc_aot_view_ptr(view, va);

        uint32_t pos = 0u;
        int p66 = 0, p64 = 0, p_lock = 0;
        while (pos < avail && (p[pos] == 0x66u || p[pos] == 0x64u || p[pos] == 0xF0u)) {
            if (p[pos] == 0x66u) p66 = 1;
            else if (p[pos] == 0x64u) p64 = 1;
            else p_lock = 1;
            pos++;
        }
        if (pos >= avail) break;
        uint8_t op = p[pos++];
        if (p_lock && (p66 || p64 || (op != 0x87u && op != 0x0Fu))) {
            if (out_info) out_info->unhandled_va = va;
            break;
        }

        if (p64) {
            ZcModRmInfo m;
            if (p66) break;
            if (op == 0xA1u && pos + 4u <= avail) {
                uint32_t off = zc_emit_rd32(p, pos); pos += 4u;
                em_mov_cpu_to_r32(&b, H_RDX, (uint32_t)offsetof(ZcCpu, teb_va));
                em_add_r32_imm32(&b, H_RDX, (int32_t)off);
                em_ld_mem32(&b, kGuestH[0], H_RDX);
                va += pos; insn_cnt++; continue;
            }
            if (op == 0xA3u && pos + 4u <= avail) {
                uint32_t off = zc_emit_rd32(p, pos); pos += 4u;
                em_mov_cpu_to_r32(&b, H_RDX, (uint32_t)offsetof(ZcCpu, teb_va));
                em_add_r32_imm32(&b, H_RDX, (int32_t)off);
                em_st_mem32(&b, H_RDX, kGuestH[0]);
                va += pos; insn_cnt++; continue;
            }
            if (op == 0x8Bu && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u) {
                pos += m.len;
                emit_fs_ea_to_rdx(&b, &m);
                em_ld_mem32(&b, kGuestH[m.reg], H_RDX);
                va += pos; insn_cnt++; continue;
            }
            if (op == 0x89u && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u) {
                pos += m.len;
                emit_fs_ea_to_rdx(&b, &m);
                em_st_mem32(&b, H_RDX, kGuestH[m.reg]);
                va += pos; insn_cnt++; continue;
            }
            if (op == 0xC7u && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u && m.reg == 0u && pos + m.len + 4u <= avail) {
                pos += m.len;
                uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
                emit_fs_ea_to_rdx(&b, &m);
                em_mov_r32_imm32(&b, H_RCX, imm);
                em_st_mem32(&b, H_RDX, H_RCX);
                va += pos; insn_cnt++; continue;
            }
            if (op == 0xFFu && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u && m.reg == 6u) {
                pos += m.len;
                emit_fs_ea_to_rdx(&b, &m);
                em_ld_mem32(&b, H_RCX, H_RDX);
                emit_push32(&b, H_RCX);
                va += pos; insn_cnt++; continue;
            }
            if (op == 0x8Fu && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u && m.reg == 0u) {
                pos += m.len;
                emit_pop32(&b, H_RCX);
                emit_fs_ea_to_rdx(&b, &m);
                em_st_mem32(&b, H_RDX, H_RCX);
                va += pos; insn_cnt++; continue;
            }
            if (out_info) out_info->unhandled_va = va;
            break;
        }

        if (p66) {
            ZcModRmInfo m;
            if (op == 0x89u && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                if (m.mod != 3u) emit_lea_ea(&b, H_RAX, &m);
                emit_store_rm16_ea_rax(&b, &m, kGuestH[m.reg]);
                va += pos; insn_cnt++; continue;
            }
            if (op == 0x8Bu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm16(&b, H_RCX, &m);
                eb(&b, 0x66u);
                em_rex_opt(&b, 0, H_RCX, 0, kGuestH[m.reg]);
                eb(&b, 0x89u); eb(&b, modrm(3, H_RCX, kGuestH[m.reg]));
                va += pos; insn_cnt++; continue;
            }
            if (op == 0xC7u && zc_parse_modrm(p + pos, avail - pos, &m) && m.reg == 0u && pos + m.len + 2u <= avail) {
                pos += m.len;
                uint16_t imm16 = zc_emit_rd16(p, pos); pos += 2u;
                em_mov_r32_imm32(&b, H_RCX, imm16);
                if (m.mod != 3u) emit_lea_ea(&b, H_RAX, &m);
                emit_store_rm16_ea_rax(&b, &m, H_RCX);
                va += pos; insn_cnt++; continue;
            }
            if (op >= 0xB8u && op <= 0xBFu && pos + 2u <= avail) {
                uint16_t imm16 = zc_emit_rd16(p, pos); pos += 2u;
                int dst = kGuestH[op - 0xB8u];
                eb(&b, 0x66u); em_rex_opt(&b, 0, 0, 0, dst);
                eb(&b, (uint8_t)(0xB8u + (dst & 7))); eu16(&b, imm16);
                va += pos; insn_cnt++; continue;
            }
            if (out_info) out_info->unhandled_va = va;
            break;
        }

        ZcModRmInfo m;
        int handled = 0;

        if (op == 0x90u) {
            handled = 1;
        } else if (op >= 0x40u && op <= 0x47u) {
            emit_inc32(&b, kGuestH[op - 0x40u]);
            handled = 1;
        } else if (op >= 0x48u && op <= 0x4Fu) {
            emit_dec32(&b, kGuestH[op - 0x48u]);
            handled = 1;
        } else if (op >= 0x50u && op <= 0x57u) {
            emit_push32(&b, kGuestH[op - 0x50u]);
            handled = 1;
        } else if (op >= 0x58u && op <= 0x5Fu) {
            emit_pop32(&b, kGuestH[op - 0x58u]);
            handled = 1;
        } else if (op == 0x68u && pos + 4u <= avail) {
            uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
            em_mov_r32_imm32(&b, H_RCX, imm);
            emit_push32(&b, H_RCX);
            handled = 1;
        } else if (op == 0x6Au && pos < avail) {
            int32_t imm = (int8_t)p[pos++];
            em_mov_r32_imm32(&b, H_RCX, (uint32_t)imm);
            emit_push32(&b, H_RCX);
            handled = 1;
        } else if (op == 0x99u) {
            em_mov_rr32(&b, kGuestH[2], kGuestH[0]);
            em_rex_opt(&b, 0, 0, 0, kGuestH[2]);
            eb(&b, 0xC1u); eb(&b, modrm(3, 7, kGuestH[2])); eb(&b, 31u);
            handled = 1;
        } else if (op == 0xC9u) {
            em_mov_rr32(&b, H_RBX, H_RBP);
            emit_pop32(&b, H_RBP);
            handled = 1;
        } else if (op >= 0xB0u && op <= 0xB7u && pos < avail) {
            uint8_t imm8 = p[pos++];
            em_mov_r32_imm32(&b, H_RAX, imm8);
            emit_store_reg8(&b, op - 0xB0u, H_RAX);
            handled = 1;
        } else if (op >= 0xB8u && op <= 0xBFu && pos + 4u <= avail) {
            uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
            em_mov_r32_imm32(&b, kGuestH[op - 0xB8u], imm);
            handled = 1;
        } else if ((op == 0xA0u || op == 0xA1u || op == 0xA2u || op == 0xA3u) && pos + 4u <= avail) {
            uint32_t addr = zc_emit_rd32(p, pos); pos += 4u;
            em_mov_r32_imm32(&b, H_RAX, addr);
            if (op == 0xA0u) {
                em_ld_mem8_zx(&b, H_RDX, H_RAX);
                emit_store_reg8(&b, 0, H_RDX);
            } else if (op == 0xA1u) {
                em_ld_mem32(&b, kGuestH[0], H_RAX);
            } else if (op == 0xA2u) {
                em_st_mem8(&b, H_RAX, kGuestH[0]);
            } else {
                em_st_mem32(&b, H_RAX, kGuestH[0]);
            }
            handled = 1;
        } else if (op == 0x87u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if (m.mod == 3u) {
                em_mov_rr32(&b, H_RCX, kGuestH[m.rm]);
                em_mov_rr32(&b, kGuestH[m.rm], kGuestH[m.reg]);
                em_mov_rr32(&b, kGuestH[m.reg], H_RCX);
            } else {
                emit_lea_ea(&b, H_RAX, &m);
                em_mov_rr32(&b, H_RDX, kGuestH[m.reg]);
                em_rex_opt(&b, 0, H_RDX, H_RAX, H_R13);
                eb(&b, 0x87u);
                eb(&b, modrm(1, H_RDX, 4));
                eb(&b, sib(0, H_RAX, 5));
                eb(&b, 0x00u);
                em_mov_rr32(&b, kGuestH[m.reg], H_RDX);
            }
            handled = 1;
        } else if (op >= 0x91u && op <= 0x97u) {
            int r = op - 0x90u;
            em_mov_rr32(&b, H_RCX, kGuestH[0]);
            em_mov_rr32(&b, kGuestH[0], kGuestH[r]);
            em_mov_rr32(&b, kGuestH[r], H_RCX);
            handled = 1;
        } else if (op == 0x89u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if (m.mod != 3u) emit_lea_ea(&b, H_RAX, &m);
            emit_store_rm32_ea_rax(&b, &m, kGuestH[m.reg]);
            handled = 1;
        } else if (op == 0x8Bu && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_rm32(&b, kGuestH[m.reg], &m);
            handled = 1;
        } else if (op == 0x88u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_reg8(&b, H_RDX, m.reg);
            if (m.mod != 3u) emit_lea_ea(&b, H_RAX, &m);
            emit_store_rm8_ea_rax(&b, &m, H_RDX);
            handled = 1;
        } else if (op == 0x8Au && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_rm8(&b, H_RDX, &m);
            emit_store_reg8(&b, m.reg, H_RDX);
            handled = 1;
        } else if (op == 0x8Du && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u) {
            pos += m.len;
            emit_lea_ea(&b, kGuestH[m.reg], &m);
            handled = 1;
        } else if (op == 0xC6u && zc_parse_modrm(p + pos, avail - pos, &m) && m.reg == 0u && pos + m.len < avail) {
            pos += m.len;
            uint8_t imm8 = p[pos++];
            em_mov_r32_imm32(&b, H_RDX, imm8);
            if (m.mod != 3u) emit_lea_ea(&b, H_RAX, &m);
            emit_store_rm8_ea_rax(&b, &m, H_RDX);
            handled = 1;
        } else if (op == 0xC7u && zc_parse_modrm(p + pos, avail - pos, &m) && m.reg == 0u && pos + m.len + 4u <= avail) {
            pos += m.len;
            uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
            em_mov_r32_imm32(&b, H_RDX, imm);
            if (m.mod != 3u) emit_lea_ea(&b, H_RAX, &m);
            emit_store_rm32_ea_rax(&b, &m, H_RDX);
            handled = 1;
        } else if (op <= 0x3Du && (op & 7u) <= 5u) {
            int row = (op >> 3) & 7;
            int knd = op & 7;
            if (knd == 0 && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                if (m.mod != 3u) {
                    emit_lea_ea(&b, H_RAX, &m);
                    em_ld_mem8_zx(&b, H_RDX, H_RAX);
                    if (m.reg < 4) {
                        emit_alu8_rr(&b, row, H_RDX, kGuestH[m.reg]);
                        if (row != 7) em_st_mem8(&b, H_RAX, H_RDX);
                    } else {
                        eb(&b, 0x50u); /* push rax */
                        emit_load_reg8(&b, H_RAX, m.reg);
                        emit_alu8_rr(&b, row, H_RDX, H_RAX);
                        eb(&b, 0x58u); /* pop rax */
                        if (row != 7) em_st_mem8(&b, H_RAX, H_RDX);
                    }
                } else {
                    emit_load_reg8(&b, H_RAX, m.rm);
                    emit_load_reg8(&b, H_RDX, m.reg);
                    emit_alu8_rr(&b, row, H_RAX, H_RDX);
                    if (row != 7) emit_store_reg8(&b, m.rm, H_RAX);
                }
                handled = 1;
            } else if (knd == 1 && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                if (m.mod != 3u) {
                    emit_lea_ea(&b, H_RAX, &m);
                    em_ld_mem32(&b, H_RDX, H_RAX);
                    emit_alu32_rr(&b, row, H_RDX, kGuestH[m.reg]);
                    if (row != 7) em_st_mem32(&b, H_RAX, H_RDX);
                } else {
                    if (row == 7) {
                        em_mov_rr32(&b, H_RAX, kGuestH[m.rm]);
                        emit_alu32_rr(&b, row, H_RAX, kGuestH[m.reg]);
                    } else {
                        emit_alu32_rr(&b, row, kGuestH[m.rm], kGuestH[m.reg]);
                    }
                }
                handled = 1;
            } else if (knd == 2 && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_reg8(&b, H_RDX, m.reg);
                if (m.mod != 3u) {
                    emit_lea_ea(&b, H_RAX, &m);
                    em_ld_mem8_zx(&b, H_RAX, H_RAX);
                } else {
                    emit_load_reg8(&b, H_RAX, m.rm);
                }
                emit_alu8_rr(&b, row, H_RDX, H_RAX);
                if (row != 7) emit_store_reg8(&b, m.reg, H_RDX);
                handled = 1;
            } else if (knd == 3 && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm32(&b, H_RDX, &m);
                if (row == 7) {
                    em_mov_rr32(&b, H_RAX, kGuestH[m.reg]);
                    emit_alu32_rr(&b, row, H_RAX, H_RDX);
                } else {
                    emit_alu32_rr(&b, row, kGuestH[m.reg], H_RDX);
                }
                handled = 1;
            } else if (knd == 4 && pos < avail) {
                uint8_t imm8 = p[pos++];
                emit_load_reg8(&b, H_RAX, 0);
                emit_alu8_ri(&b, row, H_RAX, imm8);
                if (row != 7) emit_store_reg8(&b, 0, H_RAX);
                handled = 1;
            } else if (knd == 5 && pos + 4u <= avail) {
                uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
                if (row == 7) {
                    em_mov_rr32(&b, H_RAX, kGuestH[0]);
                    emit_alu32_ri(&b, row, H_RAX, imm);
                } else {
                    emit_alu32_ri(&b, row, kGuestH[0], imm);
                }
                handled = 1;
            }
        } else if (op == 0x80u && zc_parse_modrm(p + pos, avail - pos, &m) && pos + m.len < avail) {
            pos += m.len;
            uint8_t imm8 = p[pos++];
            if (m.mod != 3u) {
                emit_lea_ea(&b, H_RAX, &m);
                em_ld_mem8_zx(&b, H_RDX, H_RAX);
                emit_alu8_ri(&b, m.reg, H_RDX, imm8);
                if (m.reg != 7u) em_st_mem8(&b, H_RAX, H_RDX);
            } else {
                emit_load_reg8(&b, H_RDX, m.rm);
                emit_alu8_ri(&b, m.reg, H_RDX, imm8);
                if (m.reg != 7u) emit_store_reg8(&b, m.rm, H_RDX);
            }
            handled = 1;
        } else if ((op == 0x81u || op == 0x83u) && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            uint32_t need = (op == 0x81u) ? 4u : 1u;
            if (pos + need <= avail) {
                uint32_t imm = (op == 0x81u) ? zc_emit_rd32(p, pos) : (uint32_t)(int32_t)(int8_t)p[pos];
                pos += need;
                if (m.mod != 3u) {
                    emit_lea_ea(&b, H_RAX, &m);
                    em_ld_mem32(&b, H_RDX, H_RAX);
                    emit_alu32_ri(&b, m.reg, H_RDX, imm);
                    if (m.reg != 7u) em_st_mem32(&b, H_RAX, H_RDX);
                } else {
                    if (m.reg == 7u) {
                        em_mov_rr32(&b, H_RDX, kGuestH[m.rm]);
                        emit_alu32_ri(&b, m.reg, H_RDX, imm);
                    } else {
                        emit_alu32_ri(&b, m.reg, kGuestH[m.rm], imm);
                    }
                }
                handled = 1;
            }
        } else if (op == 0x84u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_rm8(&b, H_RAX, &m);
            emit_load_reg8(&b, H_RDX, m.reg);
            emit_alu8_rr(&b, 4, H_RAX, H_RDX);
            handled = 1;
        } else if (op == 0x85u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_rm32(&b, H_RAX, &m);
            int reg_h = kGuestH[m.reg];
            em_rex_opt(&b, 0, reg_h, 0, H_RAX);
            eb(&b, 0x85u); eb(&b, modrm(3, reg_h, H_RAX));
            emit_capture_flags(&b, 0, 0, 0);
            handled = 1;
        } else if (op == 0xA8u && pos < avail) {
            uint8_t imm8 = p[pos++];
            emit_load_reg8(&b, H_RAX, 0);
            emit_alu8_ri(&b, 4, H_RAX, imm8);
            handled = 1;
        } else if (op == 0xA9u && pos + 4u <= avail) {
            uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
            em_mov_rr32(&b, H_RAX, kGuestH[0]);
            emit_alu32_ri(&b, 4, H_RAX, imm);
            handled = 1;
        } else if (op == 0xF6u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if ((m.reg == 0u || m.reg == 1u) && pos < avail) {
                uint8_t imm8 = p[pos++];
                emit_load_rm8(&b, H_RAX, &m);
                emit_alu8_ri(&b, 4, H_RAX, imm8);
                handled = 1;
            } else if (m.reg == 2u) {
                if (m.mod != 3u) {
                    emit_lea_ea(&b, H_RAX, &m);
                    em_ld_mem8_zx(&b, H_RDX, H_RAX);
                    eb(&b, 0xF6u); eb(&b, modrm(3, 2, H_RDX)); /* not dl */
                    em_st_mem8(&b, H_RAX, H_RDX);
                } else {
                    emit_load_reg8(&b, H_RDX, m.rm);
                    eb(&b, 0xF6u); eb(&b, modrm(3, 2, H_RDX));
                    emit_store_reg8(&b, m.rm, H_RDX);
                }
                handled = 1;
            } else if (m.reg == 3u) {
                if (m.mod != 3u) {
                    emit_lea_ea(&b, H_RAX, &m);
                    em_ld_mem8_zx(&b, H_RDX, H_RAX);
                    eb(&b, 0xF6u); eb(&b, modrm(3, 3, H_RDX)); /* neg dl */
                    emit_capture_flags(&b, 1, 1, 1);
                    em_st_mem8(&b, H_RAX, H_RDX);
                } else {
                    emit_load_reg8(&b, H_RDX, m.rm);
                    eb(&b, 0xF6u); eb(&b, modrm(3, 3, H_RDX));
                    emit_capture_flags(&b, 1, 1, 1);
                    emit_store_reg8(&b, m.rm, H_RDX);
                }
                handled = 1;
            }
        } else if (op == 0xF7u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if ((m.reg == 0u || m.reg == 1u) && pos + 4u <= avail) {
                uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
                emit_load_rm32(&b, H_RAX, &m);
                emit_alu32_ri(&b, 4, H_RAX, imm);
                handled = 1;
            } else if (m.reg == 2u) {
                if (m.mod != 3u) {
                    emit_lea_ea(&b, H_RAX, &m);
                    em_ld_mem32(&b, H_RDX, H_RAX);
                    eb(&b, 0xF7u); eb(&b, modrm(3, 2, H_RDX));
                    em_st_mem32(&b, H_RAX, H_RDX);
                } else {
                    int dst = kGuestH[m.rm];
                    em_rex_opt(&b, 0, 0, 0, dst);
                    eb(&b, 0xF7u); eb(&b, modrm(3, 2, dst));
                }
                handled = 1;
            } else if (m.reg == 3u) {
                if (m.mod != 3u) {
                    emit_lea_ea(&b, H_RAX, &m);
                    em_ld_mem32(&b, H_RDX, H_RAX);
                    eb(&b, 0xF7u); eb(&b, modrm(3, 3, H_RDX));
                    emit_capture_flags(&b, 1, 1, 1);
                    em_st_mem32(&b, H_RAX, H_RDX);
                } else {
                    int dst = kGuestH[m.rm];
                    em_rex_opt(&b, 0, 0, 0, dst);
                    eb(&b, 0xF7u); eb(&b, modrm(3, 3, dst));
                    emit_capture_flags(&b, 1, 1, 1);
                }
                handled = 1;
            } else if (m.reg == 4u || m.reg == 5u) { /* MUL / IMUL r/m32 */
                emit_load_rm32(&b, H_RCX, &m);
                /* mov eax, r8d (guest EAX) */
                eb(&b, 0x44u); eb(&b, 0x89u); eb(&b, 0xC0u);
                /* mul/imul ecx -> edx:eax */
                eb(&b, 0xF7u); eb(&b, modrm(3, m.reg, H_RCX));
                emit_capture_flags(&b, 1, 1, 0);
                /* mov r8d, eax; mov r10d, edx */
                eb(&b, 0x41u); eb(&b, 0x89u); eb(&b, 0xC0u);
                eb(&b, 0x41u); eb(&b, 0x89u); eb(&b, 0xD2u);
                handled = 1;
            }
        } else if (op == 0xD3u && zc_parse_modrm(p + pos, avail - pos, &m) &&
                   (m.reg == 4u || m.reg == 5u || m.reg == 6u || m.reg == 7u)) {
            pos += m.len;
            if (m.mod != 3u) {
                emit_lea_ea(&b, H_RAX, &m);
                em_ld_mem32(&b, H_RDX, H_RAX);
                emit_shift_cl32(&b, m.reg, H_RDX);
                em_st_mem32(&b, H_RAX, H_RDX);
            } else {
                emit_shift_cl32(&b, m.reg, kGuestH[m.rm]);
            }
            handled = 1;
        } else if (op == 0xF3u && pos < avail) {
            uint8_t op2 = p[pos++];
            if (op2 == 0x90u) {
                handled = 1;
            } else if (op2 == 0xA4u || op2 == 0xA5u || op2 == 0xAAu || op2 == 0xABu) {
                uint32_t step = (op2 == 0xA5u || op2 == 0xABu) ? 4u : 1u;
                /* if (R9D == 0) skip */
                eb(&b, 0x45u); eb(&b, 0x85u); eb(&b, 0xC9u); /* test r9d, r9d */
                eb(&b, 0x0Fu); eb(&b, 0x84u); uint32_t fix_done = b.len; eu32(&b, 0u);
                /* H_RAX = step; H_RDX = -step; if (c->df) H_RAX = H_RDX */
                em_mov_r32_imm32(&b, H_RAX, step);
                em_mov_r32_imm32(&b, H_RDX, (uint32_t)(-(int32_t)step));
                em_movzx8_cpu(&b, H_RCX, (uint32_t)offsetof(ZcCpu, df));
                eb(&b, 0x85u); eb(&b, 0xC9u); /* test ecx, ecx */
                eb(&b, 0x0Fu); eb(&b, 0x45u); eb(&b, 0xC2u); /* cmovnz eax, edx */

                uint32_t idx_loop = b.len;
                if (op2 == 0xA5u) {
                    em_ld_mem32(&b, H_RCX, H_RSI);
                    em_st_mem32(&b, H_RDI, H_RCX);
                    eb(&b, 0x01u); eb(&b, 0xC6u); /* add esi, eax */
                    eb(&b, 0x01u); eb(&b, 0xC7u); /* add edi, eax */
                } else if (op2 == 0xA4u) {
                    em_ld_mem8_zx(&b, H_RCX, H_RSI);
                    em_st_mem8(&b, H_RDI, H_RCX);
                    eb(&b, 0x01u); eb(&b, 0xC6u);
                    eb(&b, 0x01u); eb(&b, 0xC7u);
                } else if (op2 == 0xABu) {
                    em_st_mem32(&b, H_RDI, kGuestH[0]);
                    eb(&b, 0x01u); eb(&b, 0xC7u);
                } else {
                    em_st_mem8(&b, H_RDI, kGuestH[0]);
                    eb(&b, 0x01u); eb(&b, 0xC7u);
                }
                eb(&b, 0x41u); eb(&b, 0x83u); eb(&b, 0xE9u); eb(&b, 0x01u); /* sub r9d, 1 */
                eb(&b, 0x75u); eb(&b, (uint8_t)(int8_t)((int32_t)idx_loop - (int32_t)(b.len + 1u)));
                int32_t rel_done = (int32_t)b.len - (int32_t)(fix_done + 4u);
                memcpy(b.p + fix_done, &rel_done, 4);
                handled = 1;
            }
        } else if ((op == 0xC1u || op == 0xD1u) && zc_parse_modrm(p + pos, avail - pos, &m) &&
                   (m.reg == 4u || m.reg == 5u || m.reg == 7u)) {
            pos += m.len;
            uint8_t cnt = 1u;
            int ok_cnt = 1;
            if (op == 0xC1u) {
                if (pos < avail) cnt = p[pos++] & 0x1Fu;
                else ok_cnt = 0;
            }
            if (ok_cnt) {
                if (m.mod != 3u) {
                    emit_lea_ea(&b, H_RAX, &m);
                    em_ld_mem32(&b, H_RDX, H_RAX);
                    emit_shift_imm32(&b, m.reg, H_RDX, cnt);
                    em_st_mem32(&b, H_RAX, H_RDX);
                } else {
                    emit_shift_imm32(&b, m.reg, kGuestH[m.rm], cnt);
                }
                handled = 1;
            }
        } else if ((op == 0x69u || op == 0x6Bu) && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            uint32_t need = (op == 0x69u) ? 4u : 1u;
            if (pos + need <= avail) {
                uint32_t imm = (op == 0x69u) ? zc_emit_rd32(p, pos) : (uint32_t)(int32_t)(int8_t)p[pos];
                pos += need;
                emit_load_rm32(&b, H_RDX, &m);
                eb(&b, 0x69u); eb(&b, modrm(3, H_RDX, H_RDX)); eu32(&b, imm);
                em_setcc_cpu(&b, 0x92u, (uint32_t)offsetof(ZcCpu, cf));
                em_setcc_cpu(&b, 0x90u, (uint32_t)offsetof(ZcCpu, of));
                em_mov_rr32(&b, kGuestH[m.reg], H_RDX);
                handled = 1;
            }
        } else if (op == 0x8Fu && zc_parse_modrm(p + pos, avail - pos, &m) && m.reg == 0u) {
            pos += m.len;
            emit_pop32(&b, H_RDX);
            if (m.mod != 3u) emit_lea_ea(&b, H_RAX, &m);
            emit_store_rm32_ea_rax(&b, &m, H_RDX);
            handled = 1;
        } else if (op == 0xFFu && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if (m.reg == 0u) {
                if (m.mod != 3u) {
                    emit_lea_ea(&b, H_RAX, &m);
                    em_ld_mem32(&b, H_RDX, H_RAX);
                    emit_inc32(&b, H_RDX);
                    em_st_mem32(&b, H_RAX, H_RDX);
                } else {
                    emit_inc32(&b, kGuestH[m.rm]);
                }
                handled = 1;
            } else if (m.reg == 1u) {
                if (m.mod != 3u) {
                    emit_lea_ea(&b, H_RAX, &m);
                    em_ld_mem32(&b, H_RDX, H_RAX);
                    emit_dec32(&b, H_RDX);
                    em_st_mem32(&b, H_RAX, H_RDX);
                } else {
                    emit_dec32(&b, kGuestH[m.rm]);
                }
                handled = 1;
            } else if (m.reg == 6u) {
                emit_load_rm32(&b, H_RDX, &m);
                emit_push32(&b, H_RDX);
                handled = 1;
            } else if (m.reg == 2u) { /* CALL r/m32 */
                uint32_t next_va = va + pos;
                emit_load_rm32(&b, H_RDX, &m);
                em_mov_r32_imm32(&b, H_RCX, next_va);
                emit_push32(&b, H_RCX);
                em_mov_rr32(&b, H_RAX, H_RDX);
                succ[n_succ++] = next_va;
                handled = 1; term = 1;
            } else if (m.reg == 4u) { /* JMP r/m32 */
                emit_load_rm32(&b, H_RAX, &m);
                handled = 1; term = 1;
            }
        } else if (op == 0xC3u) { /* RET */
            emit_pop32(&b, H_RAX);
            handled = 1; term = 1;
        } else if (op == 0xC2u && pos + 2u <= avail) { /* RET imm16 */
            uint16_t pop_n = zc_emit_rd16(p, pos); pos += 2u;
            em_ld_mem32(&b, H_RAX, H_RBX);
            em_add_r32_imm32(&b, H_RBX, (int32_t)(4u + (uint32_t)pop_n));
            handled = 1; term = 1;
        } else if (op == 0xEBu && pos < avail) {
            int32_t rel = (int8_t)p[pos++];
            uint32_t tgt = (uint32_t)((int32_t)(va + pos) + rel);
            em_mov_r32_imm32(&b, H_RAX, tgt);
            succ[n_succ++] = tgt;
            handled = 1; term = 1;
        } else if (op == 0xE9u && pos + 4u <= avail) {
            int32_t rel = (int32_t)zc_emit_rd32(p, pos); pos += 4u;
            uint32_t tgt = (uint32_t)((int32_t)(va + pos) + rel);
            em_mov_r32_imm32(&b, H_RAX, tgt);
            succ[n_succ++] = tgt;
            handled = 1; term = 1;
        } else if (op == 0xE8u && pos + 4u <= avail) {
            int32_t rel = (int32_t)zc_emit_rd32(p, pos); pos += 4u;
            uint32_t next_va = va + pos;
            uint32_t tgt_va = (uint32_t)((int32_t)next_va + rel);
            em_mov_r32_imm32(&b, H_RCX, next_va);
            emit_push32(&b, H_RCX);
            em_mov_r32_imm32(&b, H_RAX, tgt_va);
            succ[n_succ++] = tgt_va;
            succ[n_succ++] = next_va;
            handled = 1; term = 1;
        } else if (op >= 0x70u && op <= 0x7Fu && pos < avail) {
            int32_t rel = (int8_t)p[pos++];
            uint32_t fall_va = va + pos;
            uint32_t taken_va = (uint32_t)((int32_t)fall_va + rel);
            emit_eval_cc(&b, H_RCX, op & 15);
            em_mov_r32_imm32(&b, H_RAX, fall_va);
            em_mov_r32_imm32(&b, H_RDX, taken_va);
            eb(&b, 0x85u); eb(&b, 0xC9u); /* test ecx, ecx */
            eb(&b, 0x0Fu); eb(&b, 0x45u); eb(&b, 0xC2u); /* cmovnz eax, edx */
            succ[n_succ++] = taken_va;
            succ[n_succ++] = fall_va;
            handled = 1; term = 1;
        } else if (op == 0x0Fu && pos < avail) {
            uint8_t op2 = p[pos++];
            if (p_lock && op2 != 0xB1u) {
                if (out_info) out_info->unhandled_va = va;
                break;
            }
            if (op2 == 0xB1u && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                if (m.mod == 3u) {
                    em_mov_rr32(&b, H_RCX, kGuestH[m.rm]);
                    em_mov_rr32(&b, H_RDX, kGuestH[m.reg]);
                    em_mov_rr32(&b, H_RAX, kGuestH[0]);
                    eb(&b, 0x0Fu); eb(&b, 0xB1u); eb(&b, modrm(3, H_RDX, H_RCX));
                    em_mov_rr32(&b, kGuestH[0], H_RAX);
                    em_mov_rr32(&b, kGuestH[m.rm], H_RCX);
                    emit_capture_flags(&b, 1, 1, 1);
                } else {
                    emit_lea_ea(&b, H_RCX, &m);
                    em_mov_rr32(&b, H_RDX, kGuestH[m.reg]);
                    em_mov_rr32(&b, H_RAX, kGuestH[0]);
                    if (p_lock) eb(&b, 0xF0u);
                    em_rex_opt(&b, 0, H_RDX, H_RCX, H_R13);
                    eb(&b, 0x0Fu); eb(&b, 0xB1u);
                    eb(&b, modrm(1, H_RDX, 4));
                    eb(&b, sib(0, H_RCX, 5));
                    eb(&b, 0x00u);
                    emit_capture_flags(&b, 1, 1, 1);
                    em_mov_rr32(&b, kGuestH[0], H_RAX);
                }
                handled = 1;
            } else if (op2 >= 0x80u && op2 <= 0x8Fu && pos + 4u <= avail) {
                int32_t rel = (int32_t)zc_emit_rd32(p, pos); pos += 4u;
                uint32_t fall_va = va + pos;
                uint32_t taken_va = (uint32_t)((int32_t)fall_va + rel);
                emit_eval_cc(&b, H_RCX, op2 & 15);
                em_mov_r32_imm32(&b, H_RAX, fall_va);
                em_mov_r32_imm32(&b, H_RDX, taken_va);
                eb(&b, 0x85u); eb(&b, 0xC9u);
                eb(&b, 0x0Fu); eb(&b, 0x45u); eb(&b, 0xC2u);
                succ[n_succ++] = taken_va;
                succ[n_succ++] = fall_va;
                handled = 1; term = 1;
            } else if (op2 >= 0x90u && op2 <= 0x9Fu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_eval_cc(&b, H_RDX, op2 & 15);
                if (m.mod != 3u) emit_lea_ea(&b, H_RAX, &m);
                emit_store_rm8_ea_rax(&b, &m, H_RDX);
                handled = 1;
            } else if (op2 >= 0x40u && op2 <= 0x4Fu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_eval_cc(&b, H_RCX, op2 & 15);
                emit_load_rm32(&b, H_RDX, &m);
                eb(&b, 0x85u); eb(&b, 0xC9u);
                int dst = kGuestH[m.reg];
                em_rex_opt(&b, 0, dst, 0, H_RDX);
                eb(&b, 0x0Fu); eb(&b, 0x45u); eb(&b, modrm(3, dst, H_RDX));
                handled = 1;
            } else if (op2 == 0xAFu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm32(&b, H_RDX, &m);
                emit_imul32_rr(&b, kGuestH[m.reg], H_RDX);
                handled = 1;
            } else if (op2 == 0xB6u && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm8(&b, kGuestH[m.reg], &m);
                handled = 1;
            } else if (op2 == 0xB7u && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm16(&b, kGuestH[m.reg], &m);
                handled = 1;
            } else if (op2 == 0xBEu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm8(&b, H_RDX, &m);
                int dst = kGuestH[m.reg];
                em_rex_opt(&b, 0, dst, 0, H_RDX);
                eb(&b, 0x0Fu); eb(&b, 0xBEu); eb(&b, modrm(3, dst, H_RDX));
                handled = 1;
            } else if (op2 == 0xBFu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm16(&b, H_RDX, &m);
                int dst = kGuestH[m.reg];
                em_rex_opt(&b, 0, dst, 0, H_RDX);
                eb(&b, 0x0Fu); eb(&b, 0xBFu); eb(&b, modrm(3, dst, H_RDX));
                handled = 1;
            }
        }

        if (!handled) {
            if (out_info) out_info->unhandled_va = va;
            break;
        }
        va += pos;
        insn_cnt++;
    }

    if (insn_cnt == 0u || b.overflow) return 0u;
    if (!term) {
        em_mov_r32_imm32(&b, H_RAX, va);
        if (n_succ < 2u) succ[n_succ++] = va;
    }
    em_mov_r32_imm32(&b, H_RDX, insn_cnt);
    eb(&b, 0xC3u);
    if (b.overflow) return 0u;

    if (out_info) {
        out_info->start_va    = start_va;
        out_info->end_va      = va;
        out_info->code_bytes  = b.len;
        out_info->guest_bytes = (uint16_t)(va - start_va);
        out_info->insn_count  = (uint16_t)insn_cnt;
        out_info->terminated  = (uint8_t)term;
        out_info->n_succ      = n_succ;
        out_info->succ[0]     = succ[0];
        out_info->succ[1]     = succ[1];
    }
    return b.len;
}
