#include "zc_arm64_emit.h"
#include "zc_aot_bundle.h"
#include "zc_native_cpu.h"

#include <stddef.h>
#include <string.h>

/* Fixed host register allocation inside AOT loop & blocks (NEVER touch X18!) */
enum {
    R_T0  = 0,  /* W0/X0  scratch / return next_eip */
    R_T1  = 1,  /* W1/X1  scratch / return insn_count */
    R_T2  = 2,  /* W2/X2  scratch */
    R_T3  = 3,  /* W3/X3  scratch */
    R_EA  = 4,  /* W4/X4  effective guest VA */
    R_VAL = 5,  /* W5/X5  scratch value */
    R_A   = 6,  /* W6/X6  ALU lhs */
    R_B   = 7,  /* W7/X7  ALU rhs */
    R_RES = 8,  /* W8/X8  ALU result */
    R_PG  = 14, /* X14    &g_zc_aot_block_pages[0] (loop only) */
    R_BUD = 15, /* X15    remaining insn budget (loop only) */
    R_CPU = 19, /* X19    ZcCpu *c */
    R_MEM = 20, /* X20    uint8_t *mem */
    R_EAX = 21  /* W21..W28 = EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI */
};

static inline int gpr_w(int x86_r) {
    return R_EAX + (x86_r & 7);
}

typedef struct A64Buf {
    uint32_t *w;
    uint32_t  cap;
    uint32_t  len;
    int       overflow;
} A64Buf;

static inline void emit(A64Buf *b, uint32_t insn) {
    if (b->len < b->cap) b->w[b->len++] = insn;
    else b->overflow = 1;
}

static inline uint32_t em_nop(void) { return 0xD503201Fu; }
static inline uint32_t em_ret(void) { return 0xD65F03C0u; }
static inline uint32_t em_blr(int rn) { return 0xD63F0000u | (((uint32_t)rn & 31u) << 5); }
static inline uint32_t em_b_words(int32_t woff) {
    return 0x14000000u | ((uint32_t)woff & 0x03FFFFFFu);
}
static inline uint32_t em_bcond_words(int cond, int32_t woff) {
    return 0x54000000u | (((uint32_t)woff & 0x7FFFFu) << 5) | ((uint32_t)cond & 15u);
}
static inline uint32_t em_cbz_words(int sf, int rt, int32_t woff) {
    return ((uint32_t)sf << 31) | 0x34000000u | (((uint32_t)woff & 0x7FFFFu) << 5) | (uint32_t)rt;
}
static inline uint32_t em_cbnz_words(int sf, int rt, int32_t woff) {
    return ((uint32_t)sf << 31) | 0x35000000u | (((uint32_t)woff & 0x7FFFFu) << 5) | (uint32_t)rt;
}
static inline uint32_t em_adr(int rd, int32_t boff) {
    uint32_t u = (uint32_t)boff;
    return 0x10000000u | ((u & 3u) << 29) | (((u >> 2) & 0x7FFFFu) << 5) | ((uint32_t)rd & 31u);
}
static inline uint32_t em_adrp(int rd, int64_t delta_pages) {
    uint32_t u = (uint32_t)delta_pages;
    return 0x90000000u | ((u & 3u) << 29) | (((u >> 2) & 0x7FFFFu) << 5) | ((uint32_t)rd & 31u);
}
static inline uint32_t em_movz(int sf, int rd, uint16_t imm16, int hw) {
    return ((uint32_t)sf << 31) | 0x52800000u | ((uint32_t)hw << 21) | ((uint32_t)imm16 << 5) | (uint32_t)rd;
}
static inline uint32_t em_movk(int sf, int rd, uint16_t imm16, int hw) {
    return ((uint32_t)sf << 31) | 0x72800000u | ((uint32_t)hw << 21) | ((uint32_t)imm16 << 5) | (uint32_t)rd;
}
static inline uint32_t em_add_imm(int sf, int rd, int rn, uint32_t imm12, int sh) {
    return ((uint32_t)sf << 31) | 0x11000000u | ((uint32_t)sh << 22) | ((imm12 & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_adds_imm(int sf, int rd, int rn, uint32_t imm12, int sh) {
    return ((uint32_t)sf << 31) | 0x31000000u | ((uint32_t)sh << 22) | ((imm12 & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_sub_imm(int sf, int rd, int rn, uint32_t imm12, int sh) {
    return ((uint32_t)sf << 31) | 0x51000000u | ((uint32_t)sh << 22) | ((imm12 & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_subs_imm(int sf, int rd, int rn, uint32_t imm12, int sh) {
    return ((uint32_t)sf << 31) | 0x71000000u | ((uint32_t)sh << 22) | ((imm12 & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_add_reg(int sf, int rd, int rn, int rm, int sh) {
    return ((uint32_t)sf << 31) | 0x0B000000u | ((uint32_t)rm << 16) | (((uint32_t)sh & 63u) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_adds_reg(int sf, int rd, int rn, int rm, int sh) {
    return ((uint32_t)sf << 31) | 0x2B000000u | ((uint32_t)rm << 16) | (((uint32_t)sh & 63u) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_sub_reg(int sf, int rd, int rn, int rm, int sh) {
    return ((uint32_t)sf << 31) | 0x4B000000u | ((uint32_t)rm << 16) | (((uint32_t)sh & 63u) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_subs_reg(int sf, int rd, int rn, int rm, int sh) {
    return ((uint32_t)sf << 31) | 0x6B000000u | ((uint32_t)rm << 16) | (((uint32_t)sh & 63u) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_add_uxtw(int rd, int rn, int rm, int amt) {
    return 0x8B204000u | ((uint32_t)rm << 16) | (((uint32_t)amt & 7u) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_and_reg(int sf, int rd, int rn, int rm) {
    return ((uint32_t)sf << 31) | 0x0A000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_orr_reg(int sf, int rd, int rn, int rm) {
    return ((uint32_t)sf << 31) | 0x2A000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_orn_reg(int sf, int rd, int rn, int rm) {
    return ((uint32_t)sf << 31) | 0x2A200000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_eor_reg(int sf, int rd, int rn, int rm) {
    return ((uint32_t)sf << 31) | 0x4A000000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_eor_lsr(int sf, int rd, int rn, int rm, int imm6) {
    return ((uint32_t)sf << 31) | 0x4A400000u | ((uint32_t)rm << 16) | (((uint32_t)imm6 & 63u) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_ubfm(int sf, int rd, int rn, int immr, int imms) {
    return ((uint32_t)sf << 31) | ((uint32_t)sf << 22) | 0x53000000u | (((uint32_t)immr & 63u) << 16) | (((uint32_t)imms & 63u) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_sbfm(int sf, int rd, int rn, int immr, int imms) {
    return ((uint32_t)sf << 31) | ((uint32_t)sf << 22) | 0x13000000u | (((uint32_t)immr & 63u) << 16) | (((uint32_t)imms & 63u) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_bfm(int sf, int rd, int rn, int immr, int imms) {
    return ((uint32_t)sf << 31) | ((uint32_t)sf << 22) | 0x33000000u | (((uint32_t)immr & 63u) << 16) | (((uint32_t)imms & 63u) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_cset(int sf, int rd, int cond) {
    return ((uint32_t)sf << 31) | 0x1A9F07E0u | (((uint32_t)(cond ^ 1) & 15u) << 12) | (uint32_t)rd;
}
static inline uint32_t em_csel(int sf, int rd, int rn, int rm, int cond) {
    return ((uint32_t)sf << 31) | 0x1A800000u | ((uint32_t)rm << 16) | (((uint32_t)cond & 15u) << 12) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_smull(int rd, int rn, int rm) {
    return 0x9B207C00u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_ldrb_imm(int rt, int rn, uint32_t off) {
    return 0x39400000u | ((off & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_strb_imm(int rt, int rn, uint32_t off) {
    return 0x39000000u | ((off & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_ldr32_imm(int rt, int rn, uint32_t off) {
    return 0xB9400000u | (((off >> 2) & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_str32_imm(int rt, int rn, uint32_t off) {
    return 0xB9000000u | (((off >> 2) & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_ldr64_imm(int rt, int rn, uint32_t off) {
    return 0xF9400000u | (((off >> 3) & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_str64_imm(int rt, int rn, uint32_t off) {
    return 0xF9000000u | (((off >> 3) & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_ldrb_uxtw(int rt, int rn, int rm) {
    return 0x38604800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_strb_uxtw(int rt, int rn, int rm) {
    return 0x38204800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_ldrh_uxtw(int rt, int rn, int rm) {
    return 0x78604800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_strh_uxtw(int rt, int rn, int rm) {
    return 0x78204800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_ldr32_uxtw(int rt, int rn, int rm) {
    return 0xB8604800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_str32_uxtw(int rt, int rn, int rm) {
    return 0xB8204800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_ldr64_uxtw3(int rt, int rn, int rm) {
    return 0xF8605800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_lslv(int sf, int rd, int rn, int rm) {
    return ((uint32_t)sf << 31) | 0x1AC02000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_lsrv(int sf, int rd, int rn, int rm) {
    return ((uint32_t)sf << 31) | 0x1AC02400u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_asrv(int sf, int rd, int rn, int rm) {
    return ((uint32_t)sf << 31) | 0x1AC02800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_ldar64(int rt, int rn) {
    return 0xC8DFFC00u | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_stp_pre(int r1, int r2, int rn, int32_t off) {
    return 0xA9800000u | ((((uint32_t)(off >> 3)) & 0x7Fu) << 15) | ((uint32_t)r2 << 10) | ((uint32_t)rn << 5) | (uint32_t)r1;
}
static inline uint32_t em_ldp_post(int r1, int r2, int rn, int32_t off) {
    return 0xA8C00000u | ((((uint32_t)(off >> 3)) & 0x7Fu) << 15) | ((uint32_t)r2 << 10) | ((uint32_t)rn << 5) | (uint32_t)r1;
}
static inline uint32_t em_stp_off(int r1, int r2, int rn, int32_t off) {
    return 0xA9000000u | ((((uint32_t)(off >> 3)) & 0x7Fu) << 15) | ((uint32_t)r2 << 10) | ((uint32_t)rn << 5) | (uint32_t)r1;
}
static inline uint32_t em_ldp_off(int r1, int r2, int rn, int32_t off) {
    return 0xA9400000u | ((((uint32_t)(off >> 3)) & 0x7Fu) << 15) | ((uint32_t)r2 << 10) | ((uint32_t)rn << 5) | (uint32_t)r1;
}

static inline void emit_mov32(A64Buf *b, int rd, uint32_t val) {
    emit(b, em_movz(0, rd, (uint16_t)(val & 0xFFFFu), 0));
    uint16_t hi = (uint16_t)(val >> 16);
    if (hi != 0u) emit(b, em_movk(0, rd, hi, 1));
}

static inline void emit_mov_w(A64Buf *b, int rd, int rm) {
    if (rd != rm) emit(b, em_orr_reg(0, rd, 31, rm));
}

/* =========================================================================
 * Public Entry Stub + Trampoline
 * ========================================================================= */
uint32_t zc_arm64_emit_entry_stub_placeholder(uint8_t *out_bytes, uint32_t cap_bytes) {
    if (!out_bytes || cap_bytes < ZC_ARM64_STUB_SIZE) return 0u;
    uint32_t *w = (uint32_t *)(void *)out_bytes;
    for (uint32_t i = 0u; i < ZC_ARM64_STUB_SIZE / 4u; ++i) w[i] = em_nop();
    return ZC_ARM64_STUB_SIZE;
}

int zc_arm64_patch_entry_stub(uint8_t *code_buf, size_t code_size,
                              uint64_t code_vaddr, uint64_t rodata_vaddr,
                              void *user_ctx) {
    (void)user_ctx;
    if (!code_buf || code_size < ZC_ARM64_STUB_SIZE) return -1;
    uint32_t *w = (uint32_t *)(void *)code_buf;

    uint64_t pc3 = code_vaddr + 12ULL;
    uint64_t pc_page = pc3 & ~0xFFFULL;
    uint64_t ro_page = rodata_vaddr & ~0xFFFULL;
    int64_t delta_pages = ((int64_t)ro_page - (int64_t)pc_page) >> 12;

    w[0] = em_cbz_words(1, 0, 3);               /* cbz x0, +12 (word 3) */
    w[1] = em_adr(1, -4);                       /* adr x1, code_vaddr */
    w[2] = em_str64_imm(1, 0, 0u);              /* str x1, [x0] */
    w[3] = em_adrp(0, delta_pages);             /* adrp x0, rodata_page */
    w[4] = em_add_imm(1, 0, 0, (uint32_t)(rodata_vaddr & 0xFFFu), 0);
    w[5] = em_ret();
    w[6] = em_nop();
    w[7] = em_nop();
    return 0;
}

uint32_t zc_arm64_emit_loop_trampoline(uint8_t *out_bytes, uint32_t cap_bytes) {
    if (!out_bytes || cap_bytes < 512u) return 0u;
    A64Buf b = { (uint32_t *)(void *)out_bytes, cap_bytes / 4u, 0u, 0 };

    emit(&b, em_stp_pre(19, 20, 31, -112));
    emit(&b, em_stp_off(21, 22, 31, 16));
    emit(&b, em_stp_off(23, 24, 31, 32));
    emit(&b, em_stp_off(25, 26, 31, 48));
    emit(&b, em_stp_off(27, 28, 31, 64));
    emit(&b, em_stp_off(29, 30, 31, 80));

    emit(&b, em_str32_imm(2, 31, 96u));  /* expected_ret_va */
    emit(&b, em_str32_imm(3, 31, 100u)); /* min_unwind_esp */
    emit(&b, em_subs_imm(1, 31, 1, 0u, 0));
    emit(&b, em_cset(0, 5, 1 /* NE */));
    emit(&b, em_str32_imm(5, 31, 104u)); /* has_budget */

    emit(&b, em_orr_reg(1, R_CPU, 31, 0)); /* X19 = c */
    emit(&b, em_orr_reg(1, R_BUD, 31, 1)); /* X15 = max_insns */
    emit(&b, em_orr_reg(1, R_PG,  31, 4)); /* X14 = block_pages */

    emit(&b, em_ldr64_imm(R_MEM, R_CPU, (uint32_t)offsetof(ZcCpu, mem)));
    for (int i = 0; i < 8; ++i) {
        emit(&b, em_ldr32_imm(gpr_w(i), R_CPU, (uint32_t)(offsetof(ZcCpu, eax) + (size_t)i * 4u)));
    }
    emit(&b, em_ldr32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, eip)));

    uint32_t idx_loop = b.len;
    uint32_t fix_ex[7];

    /* 1. if (W0 == expected_ret_va) break */
    emit(&b, em_ldr32_imm(R_T1, 31, 96u));
    emit(&b, em_subs_reg(0, 31, R_T0, R_T1, 0));
    fix_ex[0] = b.len; emit(&b, 0);

    /* 2. if (ESP >= min_unwind_esp) break */
    emit(&b, em_ldr32_imm(R_T1, 31, 100u));
    emit(&b, em_subs_reg(0, 31, gpr_w(4), R_T1, 0));
    fix_ex[1] = b.len; emit(&b, 0);

    /* 3. if (W0 >= 0x7EFF0000u) break */
    emit(&b, em_movz(0, R_T1, 0x7EFFu, 1));
    emit(&b, em_subs_reg(0, 31, R_T0, R_T1, 0));
    fix_ex[2] = b.len; emit(&b, 0);

    /* 4. if (c->stop_flag) break */
    emit(&b, em_ldr32_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, stop_flag)));
    fix_ex[3] = b.len; emit(&b, 0);

    /* 5. Lookup block in block_pages[W0 >> 12][W0 & 0xFFF] */
    emit(&b, em_ubfm(0, R_T1, R_T0, 12, 31));
    emit(&b, em_ldr64_uxtw3(R_T2, R_PG, R_T1));
    fix_ex[4] = b.len; emit(&b, 0);
    emit(&b, em_ubfm(0, R_T3, R_T0, 0, 11));
    emit(&b, em_add_uxtw(R_T2, R_T2, R_T3, 3));
    emit(&b, em_ldar64(R_T3, R_T2));
    fix_ex[5] = b.len; emit(&b, 0);

    /* Run block -> returns W0 = next_eip, W1 = insn_count */
    emit(&b, em_blr(R_T3));

    /* Update c->insns_executed += (uint64_t)W1 */
    emit(&b, em_ldr64_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, insns_executed)));
    emit(&b, em_add_uxtw(R_T2, R_T2, R_T1, 0));
    emit(&b, em_str64_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, insns_executed)));

    /* Check instruction budget if enabled */
    emit(&b, em_ldr32_imm(R_T3, 31, 104u));
    uint32_t idx_cbz_nobud = b.len; emit(&b, 0);
    emit(&b, em_ubfm(1, R_T1, R_T1, 0, 31));
    emit(&b, em_subs_reg(1, R_BUD, R_BUD, R_T1, 0));
    fix_ex[6] = b.len; emit(&b, 0);

    uint32_t idx_nobud_tgt = b.len;
    b.w[idx_cbz_nobud] = em_cbz_words(0, R_T3, (int32_t)(idx_nobud_tgt - idx_cbz_nobud));
    emit(&b, em_b_words((int32_t)(idx_loop - b.len)));

    uint32_t idx_exit = b.len;
    b.w[fix_ex[0]] = em_bcond_words(0 /* EQ */, (int32_t)(idx_exit - fix_ex[0]));
    b.w[fix_ex[1]] = em_bcond_words(2 /* HS */, (int32_t)(idx_exit - fix_ex[1]));
    b.w[fix_ex[2]] = em_bcond_words(2 /* HS */, (int32_t)(idx_exit - fix_ex[2]));
    b.w[fix_ex[3]] = em_cbnz_words(0, R_T1, (int32_t)(idx_exit - fix_ex[3]));
    b.w[fix_ex[4]] = em_cbz_words(1, R_T2, (int32_t)(idx_exit - fix_ex[4]));
    b.w[fix_ex[5]] = em_cbz_words(1, R_T3, (int32_t)(idx_exit - fix_ex[5]));
    b.w[fix_ex[6]] = em_bcond_words(9 /* LS (<=0) */, (int32_t)(idx_exit - fix_ex[6]));

    emit(&b, em_str32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, eip)));
    for (int i = 0; i < 8; ++i) {
        emit(&b, em_str32_imm(gpr_w(i), R_CPU, (uint32_t)(offsetof(ZcCpu, eax) + (size_t)i * 4u)));
    }

    emit(&b, em_ldp_off(21, 22, 31, 16));
    emit(&b, em_ldp_off(23, 24, 31, 32));
    emit(&b, em_ldp_off(25, 26, 31, 48));
    emit(&b, em_ldp_off(27, 28, 31, 64));
    emit(&b, em_ldp_off(29, 30, 31, 80));
    emit(&b, em_ldp_post(19, 20, 31, 112));
    emit(&b, em_ret());

    return b.overflow ? 0u : (b.len * 4u);
}

/* =========================================================================
 * x86 -> ARM64 Codegen Helpers (Exact Flag & Semantic Parity)
 * ========================================================================= */
static void emit_lea_ea(A64Buf *b, int dst_w, const ZcModRmInfo *m) {
    int has_base = (m->base != 0xFFu);
    int base_w = has_base ? gpr_w(m->base) : 31;
    if (m->has_sib && m->idx != 4u) {
        emit(b, em_add_reg(0, dst_w, base_w, gpr_w(m->idx), m->scale));
    } else if (has_base) {
        emit_mov_w(b, dst_w, base_w);
    } else {
        emit(b, em_movz(0, dst_w, 0u, 0));
    }
    if (m->has_disp && m->disp != 0) {
        uint32_t ud = (uint32_t)m->disp;
        if (ud <= 4095u) {
            emit(b, em_add_imm(0, dst_w, dst_w, ud, 0));
        } else if ((uint32_t)(-m->disp) <= 4095u) {
            emit(b, em_sub_imm(0, dst_w, dst_w, (uint32_t)(-m->disp), 0));
        } else {
            emit_mov32(b, R_T0, ud);
            emit(b, em_add_reg(0, dst_w, dst_w, R_T0, 0));
        }
    }
}

static void emit_load_reg8(A64Buf *b, int dst_w, int x86_r) {
    if (x86_r < 4) emit(b, em_ubfm(0, dst_w, gpr_w(x86_r), 0, 7));
    else           emit(b, em_ubfm(0, dst_w, gpr_w(x86_r - 4), 8, 15));
}

static void emit_store_reg8(A64Buf *b, int x86_r, int src_w) {
    if (x86_r < 4) emit(b, em_bfm(0, gpr_w(x86_r), src_w, 0, 7));
    else           emit(b, em_bfm(0, gpr_w(x86_r - 4), src_w, 24, 7));
}

static void emit_load_rm32(A64Buf *b, int dst_w, const ZcModRmInfo *m) {
    if (m->mod == 3u) emit_mov_w(b, dst_w, gpr_w(m->rm));
    else { emit_lea_ea(b, R_EA, m); emit(b, em_ldr32_uxtw(dst_w, R_MEM, R_EA)); }
}

static void emit_store_rm32_ea_cached(A64Buf *b, const ZcModRmInfo *m, int src_w) {
    if (m->mod == 3u) emit_mov_w(b, gpr_w(m->rm), src_w);
    else emit(b, em_str32_uxtw(src_w, R_MEM, R_EA));
}

static void emit_load_rm16(A64Buf *b, int dst_w, const ZcModRmInfo *m) {
    if (m->mod == 3u) emit(b, em_ubfm(0, dst_w, gpr_w(m->rm), 0, 15));
    else { emit_lea_ea(b, R_EA, m); emit(b, em_ldrh_uxtw(dst_w, R_MEM, R_EA)); }
}

static void emit_store_rm16_ea_cached(A64Buf *b, const ZcModRmInfo *m, int src_w) {
    if (m->mod == 3u) emit(b, em_bfm(0, gpr_w(m->rm), src_w, 0, 15));
    else emit(b, em_strh_uxtw(src_w, R_MEM, R_EA));
}

static void emit_load_rm8(A64Buf *b, int dst_w, const ZcModRmInfo *m) {
    if (m->mod == 3u) emit_load_reg8(b, dst_w, m->rm);
    else { emit_lea_ea(b, R_EA, m); emit(b, em_ldrb_uxtw(dst_w, R_MEM, R_EA)); }
}

static void emit_store_rm8_ea_cached(A64Buf *b, const ZcModRmInfo *m, int src_w) {
    if (m->mod == 3u) emit_store_reg8(b, m->rm, src_w);
    else emit(b, em_strb_uxtw(src_w, R_MEM, R_EA));
}

static void emit_push32_reg(A64Buf *b, int val_w) {
    if (val_w == gpr_w(4)) {
        emit_mov_w(b, R_T2, val_w);
        emit(b, em_sub_imm(0, gpr_w(4), gpr_w(4), 4u, 0));
        emit(b, em_str32_uxtw(R_T2, R_MEM, gpr_w(4)));
        return;
    }
    emit(b, em_sub_imm(0, gpr_w(4), gpr_w(4), 4u, 0));
    emit(b, em_str32_uxtw(val_w, R_MEM, gpr_w(4)));
}

static void emit_pop32_reg(A64Buf *b, int dst_w) {
    emit(b, em_ldr32_uxtw(R_T2, R_MEM, gpr_w(4)));
    emit(b, em_add_imm(0, gpr_w(4), gpr_w(4), 4u, 0));
    emit_mov_w(b, dst_w, R_T2);
}

static void emit_store_pf(A64Buf *b, int res_w) {
    emit(b, em_eor_lsr(0, R_T0, res_w, res_w, 4));
    emit(b, em_eor_lsr(0, R_T0, R_T0, R_T0, 2));
    emit(b, em_eor_lsr(0, R_T0, R_T0, R_T0, 1));
    emit(b, em_orn_reg(0, R_T0, 31, R_T0));
    emit(b, em_ubfm(0, R_T0, R_T0, 0, 0));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, pf)));
}

static void emit_store_zsp32(A64Buf *b, int res_w) {
    emit(b, em_subs_imm(0, 31, res_w, 0u, 0));
    emit(b, em_cset(0, R_T0, 0));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
    emit(b, em_ubfm(0, R_T0, res_w, 31, 31));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
    emit_store_pf(b, res_w);
}

static void emit_store_zsp8(A64Buf *b, int res_w) {
    emit(b, em_ubfm(0, R_T1, res_w, 0, 7));
    emit(b, em_subs_imm(0, 31, R_T1, 0u, 0));
    emit(b, em_cset(0, R_T0, 0));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
    emit(b, em_ubfm(0, R_T0, R_T1, 7, 7));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
    emit_store_pf(b, R_T1);
}

static void emit_alu32(A64Buf *b, int alu_op, int w_a, int w_b, int w_res) {
    switch (alu_op & 7) {
        case 0: /* ADD */
            emit(b, em_adds_reg(0, w_res, w_a, w_b, 0));
            emit(b, em_cset(0, R_T0, 2));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_cset(0, R_T0, 0));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
            emit(b, em_cset(0, R_T0, 4));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
            emit(b, em_cset(0, R_T0, 6));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_eor_reg(0, R_T0, w_a, w_b));
            emit(b, em_eor_reg(0, R_T0, R_T0, w_res));
            emit(b, em_ubfm(0, R_T0, R_T0, 4, 4));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
            emit_store_pf(b, w_res);
            break;
        case 5: /* SUB */
        case 7: /* CMP */
            emit(b, em_subs_reg(0, w_res, w_a, w_b, 0));
            emit(b, em_cset(0, R_T0, 3));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_cset(0, R_T0, 0));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
            emit(b, em_cset(0, R_T0, 4));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
            emit(b, em_cset(0, R_T0, 6));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_eor_reg(0, R_T0, w_a, w_b));
            emit(b, em_eor_reg(0, R_T0, R_T0, w_res));
            emit(b, em_ubfm(0, R_T0, R_T0, 4, 4));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
            emit_store_pf(b, w_res);
            break;
        case 2: /* ADC */
            emit(b, em_ubfm(1, R_T0, w_a, 0, 31));
            emit(b, em_ubfm(1, R_T1, w_b, 0, 31));
            emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_add_reg(1, R_T3, R_T0, R_T1, 0));
            emit(b, em_add_reg(1, R_T3, R_T3, R_T2, 0));
            emit_mov_w(b, w_res, R_T3);
            emit(b, em_ubfm(1, R_T0, R_T3, 32, 32));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_eor_reg(0, R_T0, w_a, w_b));
            emit(b, em_orn_reg(0, R_T0, 31, R_T0));
            emit(b, em_eor_reg(0, R_T1, w_a, w_res));
            emit(b, em_and_reg(0, R_T0, R_T0, R_T1));
            emit(b, em_ubfm(0, R_T0, R_T0, 31, 31));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_eor_reg(0, R_T0, w_a, w_b));
            emit(b, em_eor_reg(0, R_T0, R_T0, w_res));
            emit(b, em_ubfm(0, R_T0, R_T0, 4, 4));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
            emit_store_zsp32(b, w_res);
            break;
        case 3: /* SBB */
            emit(b, em_ubfm(1, R_T0, w_a, 0, 31));
            emit(b, em_ubfm(1, R_T1, w_b, 0, 31));
            emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_sub_reg(1, R_T3, R_T0, R_T1, 0));
            emit(b, em_sub_reg(1, R_T3, R_T3, R_T2, 0));
            emit_mov_w(b, w_res, R_T3);
            emit(b, em_ubfm(1, R_T0, R_T3, 63, 63));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_eor_reg(0, R_T0, w_a, w_b));
            emit(b, em_eor_reg(0, R_T1, w_a, w_res));
            emit(b, em_and_reg(0, R_T0, R_T0, R_T1));
            emit(b, em_ubfm(0, R_T0, R_T0, 31, 31));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_eor_reg(0, R_T0, w_a, w_b));
            emit(b, em_eor_reg(0, R_T0, R_T0, w_res));
            emit(b, em_ubfm(0, R_T0, R_T0, 4, 4));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
            emit_store_zsp32(b, w_res);
            break;
        case 1:
        case 4:
        case 6:
            if ((alu_op & 7) == 1) emit(b, em_orr_reg(0, w_res, w_a, w_b));
            else if ((alu_op & 7) == 4) emit(b, em_and_reg(0, w_res, w_a, w_b));
            else emit(b, em_eor_reg(0, w_res, w_a, w_b));
            emit(b, em_strb_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_strb_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_strb_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
            emit_store_zsp32(b, w_res);
            break;
    }
}

static void emit_alu8(A64Buf *b, int alu_op, int w_a, int w_b, int w_res) {
    emit(b, em_ubfm(0, w_a, w_a, 0, 7));
    emit(b, em_ubfm(0, w_b, w_b, 0, 7));
    switch (alu_op & 7) {
        case 0:
        case 2:
            emit(b, em_add_reg(0, R_T3, w_a, w_b, 0));
            if ((alu_op & 7) == 2) {
                emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
                emit(b, em_add_reg(0, R_T3, R_T3, R_T2, 0));
            }
            emit(b, em_ubfm(0, R_T0, R_T3, 8, 8));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_ubfm(0, w_res, R_T3, 0, 7));
            emit(b, em_eor_reg(0, R_T0, w_a, w_b));
            emit(b, em_orn_reg(0, R_T0, 31, R_T0));
            emit(b, em_eor_reg(0, R_T1, w_a, w_res));
            emit(b, em_and_reg(0, R_T0, R_T0, R_T1));
            emit(b, em_ubfm(0, R_T0, R_T0, 7, 7));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_eor_reg(0, R_T0, w_a, w_b));
            emit(b, em_eor_reg(0, R_T0, R_T0, w_res));
            emit(b, em_ubfm(0, R_T0, R_T0, 4, 4));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
            emit_store_zsp8(b, w_res);
            break;
        case 5:
        case 7:
        case 3:
            emit(b, em_sub_reg(0, R_T3, w_a, w_b, 0));
            if ((alu_op & 7) == 3) {
                emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
                emit(b, em_sub_reg(0, R_T3, R_T3, R_T2, 0));
            }
            emit(b, em_ubfm(0, R_T0, R_T3, 8, 8));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_ubfm(0, w_res, R_T3, 0, 7));
            emit(b, em_eor_reg(0, R_T0, w_a, w_b));
            emit(b, em_eor_reg(0, R_T1, w_a, w_res));
            emit(b, em_and_reg(0, R_T0, R_T0, R_T1));
            emit(b, em_ubfm(0, R_T0, R_T0, 7, 7));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_eor_reg(0, R_T0, w_a, w_b));
            emit(b, em_eor_reg(0, R_T0, R_T0, w_res));
            emit(b, em_ubfm(0, R_T0, R_T0, 4, 4));
            emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
            emit_store_zsp8(b, w_res);
            break;
        case 1:
        case 4:
        case 6:
            if ((alu_op & 7) == 1) emit(b, em_orr_reg(0, w_res, w_a, w_b));
            else if ((alu_op & 7) == 4) emit(b, em_and_reg(0, w_res, w_a, w_b));
            else emit(b, em_eor_reg(0, w_res, w_a, w_b));
            emit(b, em_strb_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_strb_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_strb_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
            emit_store_zsp8(b, w_res);
            break;
    }
}

static void emit_inc32(A64Buf *b, int w_a, int w_res) {
    emit(b, em_adds_imm(0, w_res, w_a, 1u, 0));
    emit(b, em_cset(0, R_T0, 0));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
    emit(b, em_cset(0, R_T0, 4));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
    emit(b, em_cset(0, R_T0, 6));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
    emit(b, em_eor_reg(0, R_T0, w_a, w_res));
    emit(b, em_ubfm(0, R_T0, R_T0, 4, 4));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
    emit_store_pf(b, w_res);
}

static void emit_dec32(A64Buf *b, int w_a, int w_res) {
    emit(b, em_subs_imm(0, w_res, w_a, 1u, 0));
    emit(b, em_cset(0, R_T0, 0));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
    emit(b, em_cset(0, R_T0, 4));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
    emit(b, em_cset(0, R_T0, 6));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
    emit(b, em_eor_reg(0, R_T0, w_a, w_res));
    emit(b, em_ubfm(0, R_T0, R_T0, 4, 4));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
    emit_store_pf(b, w_res);
}

static void emit_eval_cc(A64Buf *b, int dst_w, int cc) {
    switch (cc & 15) {
        case 0: emit(b, em_ldrb_imm(dst_w, R_CPU, (uint32_t)offsetof(ZcCpu, of))); break;
        case 1:
            emit(b, em_ldrb_imm(dst_w, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_subs_imm(0, 31, dst_w, 0u, 0));
            emit(b, em_cset(0, dst_w, 0));
            break;
        case 2: emit(b, em_ldrb_imm(dst_w, R_CPU, (uint32_t)offsetof(ZcCpu, cf))); break;
        case 3:
            emit(b, em_ldrb_imm(dst_w, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_subs_imm(0, 31, dst_w, 0u, 0));
            emit(b, em_cset(0, dst_w, 0));
            break;
        case 4: emit(b, em_ldrb_imm(dst_w, R_CPU, (uint32_t)offsetof(ZcCpu, zf))); break;
        case 5:
            emit(b, em_ldrb_imm(dst_w, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
            emit(b, em_subs_imm(0, 31, dst_w, 0u, 0));
            emit(b, em_cset(0, dst_w, 0));
            break;
        case 6:
            emit(b, em_ldrb_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
            emit(b, em_orr_reg(0, dst_w, R_T1, R_T2));
            break;
        case 7:
            emit(b, em_ldrb_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
            emit(b, em_orr_reg(0, R_T1, R_T1, R_T2));
            emit(b, em_subs_imm(0, 31, R_T1, 0u, 0));
            emit(b, em_cset(0, dst_w, 0));
            break;
        case 8: emit(b, em_ldrb_imm(dst_w, R_CPU, (uint32_t)offsetof(ZcCpu, sf))); break;
        case 9:
            emit(b, em_ldrb_imm(dst_w, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
            emit(b, em_subs_imm(0, 31, dst_w, 0u, 0));
            emit(b, em_cset(0, dst_w, 0));
            break;
        case 10: emit(b, em_ldrb_imm(dst_w, R_CPU, (uint32_t)offsetof(ZcCpu, pf))); break;
        case 11:
            emit(b, em_ldrb_imm(dst_w, R_CPU, (uint32_t)offsetof(ZcCpu, pf)));
            emit(b, em_subs_imm(0, 31, dst_w, 0u, 0));
            emit(b, em_cset(0, dst_w, 0));
            break;
        case 12:
            emit(b, em_ldrb_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
            emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_eor_reg(0, dst_w, R_T1, R_T2));
            break;
        case 13:
            emit(b, em_ldrb_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
            emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_eor_reg(0, R_T1, R_T1, R_T2));
            emit(b, em_subs_imm(0, 31, R_T1, 0u, 0));
            emit(b, em_cset(0, dst_w, 0));
            break;
        case 14:
            emit(b, em_ldrb_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
            emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_eor_reg(0, R_T1, R_T1, R_T2));
            emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
            emit(b, em_orr_reg(0, dst_w, R_T1, R_T2));
            break;
        case 15:
            emit(b, em_ldrb_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
            emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
            emit(b, em_eor_reg(0, R_T1, R_T1, R_T2));
            emit(b, em_ldrb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
            emit(b, em_orr_reg(0, R_T1, R_T1, R_T2));
            emit(b, em_subs_imm(0, 31, R_T1, 0u, 0));
            emit(b, em_cset(0, dst_w, 0));
            break;
    }
}

static void emit_imul32(A64Buf *b, int w_a, int w_b, int w_dst) {
    emit(b, em_smull(R_T3, w_a, w_b));
    emit(b, em_sbfm(1, R_T1, R_T3, 0, 31));
    emit(b, em_subs_reg(1, 31, R_T3, R_T1, 0));
    emit(b, em_cset(0, R_T0, 1));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
    emit_mov_w(b, w_dst, R_T3);
}

static void emit_shift_imm32(A64Buf *b, int subop, int w_a, uint8_t cnt, int w_res) {
    cnt &= 0x1Fu;
    if (cnt == 0u) {
        emit_mov_w(b, w_res, w_a);
        return;
    }
    if (subop == 4) {
        emit(b, em_ubfm(0, R_T0, w_a, 32 - cnt, 32 - cnt));
        emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
        emit(b, em_ubfm(0, w_res, w_a, 32 - cnt, 31 - cnt));
        emit(b, em_ubfm(0, R_T1, w_res, 31, 31));
        emit(b, em_eor_reg(0, R_T0, R_T1, R_T0));
        emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
        emit_store_zsp32(b, w_res);
    } else if (subop == 5) {
        emit(b, em_ubfm(0, R_T0, w_a, cnt - 1, cnt - 1));
        emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
        emit(b, em_ubfm(0, R_T1, w_a, 31, 31));
        emit(b, em_strb_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
        emit(b, em_ubfm(0, w_res, w_a, cnt, 31));
        emit_store_zsp32(b, w_res);
    } else {
        emit(b, em_ubfm(0, R_T0, w_a, cnt - 1, cnt - 1));
        emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
        emit(b, em_strb_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
        emit(b, em_sbfm(0, w_res, w_a, cnt, 31));
        emit_store_zsp32(b, w_res);
    }
}

static void emit_shift_cl32(A64Buf *b, int subop, int w_a, int w_res) {
    emit(b, em_ubfm(0, R_T2, gpr_w(1), 0, 4));
    emit_mov_w(b, w_res, w_a);
    uint32_t idx_skip = b->len;
    emit(b, 0);
    if (subop == 4 || subop == 6) {
        emit(b, em_movz(0, R_T3, 32u, 0));
        emit(b, em_sub_reg(0, R_T3, R_T3, R_T2, 0));
        emit(b, em_lsrv(0, R_T0, w_a, R_T3));
        emit(b, em_ubfm(0, R_T0, R_T0, 0, 0));
        emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
        emit(b, em_lslv(0, w_res, w_a, R_T2));
        emit(b, em_ubfm(0, R_T1, w_res, 31, 31));
        emit(b, em_eor_reg(0, R_T0, R_T1, R_T0));
        emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
        emit_store_zsp32(b, w_res);
    } else if (subop == 5) {
        emit(b, em_sub_imm(0, R_T3, R_T2, 1u, 0));
        emit(b, em_lsrv(0, R_T0, w_a, R_T3));
        emit(b, em_ubfm(0, R_T0, R_T0, 0, 0));
        emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
        emit(b, em_ubfm(0, R_T1, w_a, 31, 31));
        emit(b, em_strb_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
        emit(b, em_lsrv(0, w_res, w_a, R_T2));
        emit_store_zsp32(b, w_res);
    } else {
        emit(b, em_sub_imm(0, R_T3, R_T2, 1u, 0));
        emit(b, em_asrv(0, R_T0, w_a, R_T3));
        emit(b, em_ubfm(0, R_T0, R_T0, 0, 0));
        emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
        emit(b, em_strb_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
        emit(b, em_asrv(0, w_res, w_a, R_T2));
        emit_store_zsp32(b, w_res);
    }
    b->w[idx_skip] = em_cbz_words(0, R_T2, (int32_t)(b->len - idx_skip));
}

uint32_t zc_arm64_compile_block(const ZcAotImageView *view, uint32_t start_va,
                                  uint8_t *out_bytes, uint32_t cap_bytes,
                                  ZcAotCompiledBlock *out_info) {
    if (!view || !out_bytes || cap_bytes < 64u) return 0u;
    if (out_info) {
        memset(out_info, 0, sizeof(*out_info));
        out_info->start_va = start_va;
    }

    A64Buf b = { (uint32_t *)(void *)out_bytes, cap_bytes / 4u, 0u, 0 };
    uint32_t page_end = (start_va & ~0xFFFu) + 0x1000u;
    uint32_t va = start_va;
    uint32_t insn_cnt = 0u;
    int term = 0;
    uint32_t succ[2] = { 0u, 0u };
    uint8_t n_succ = 0u;

    while (!term && insn_cnt < ZC_AOT_MAX_BLOCK_INSNS && va < page_end && b.len + 128u < b.cap) {
        if (!zc_aot_view_can_read(view, va, 1u)) break;
        uint32_t avail = page_end - va;
        if (avail > view->image_end - va) avail = view->image_end - va;
        if (avail > 15u) avail = 15u;
        const uint8_t *p = zc_aot_view_ptr(view, va);

        uint32_t pos = 0u;
        int p66 = 0, p64 = 0;
        while (pos < avail && (p[pos] == 0x66u || p[pos] == 0x64u)) {
            if (p[pos] == 0x66u) p66 = 1;
            else p64 = 1;
            pos++;
        }
        if (pos >= avail) break;
        uint8_t op = p[pos++];

        if (p64) {
            ZcModRmInfo m;
            if (p66) break;
            if (op == 0xA1u && pos + 4u <= avail) {
                uint32_t off = zc_emit_rd32(p, pos); pos += 4u;
                emit(&b, em_ldr32_imm(R_EA, R_CPU, (uint32_t)offsetof(ZcCpu, teb_va)));
                if (off <= 4095u) {
                    emit(&b, em_add_imm(0, R_EA, R_EA, off, 0));
                } else {
                    emit_mov32(&b, R_T1, off);
                    emit(&b, em_add_reg(0, R_EA, R_EA, R_T1, 0));
                }
                emit(&b, em_ldr32_uxtw(gpr_w(0), R_MEM, R_EA));
                va += pos; insn_cnt++; continue;
            }
            if (op == 0xA3u && pos + 4u <= avail) {
                uint32_t off = zc_emit_rd32(p, pos); pos += 4u;
                emit(&b, em_ldr32_imm(R_EA, R_CPU, (uint32_t)offsetof(ZcCpu, teb_va)));
                if (off <= 4095u) {
                    emit(&b, em_add_imm(0, R_EA, R_EA, off, 0));
                } else {
                    emit_mov32(&b, R_T1, off);
                    emit(&b, em_add_reg(0, R_EA, R_EA, R_T1, 0));
                }
                emit(&b, em_str32_uxtw(gpr_w(0), R_MEM, R_EA));
                va += pos; insn_cnt++; continue;
            }
            if (op == 0x8Bu && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u) {
                pos += m.len;
                emit_lea_ea(&b, R_EA, &m);
                emit(&b, em_ldr32_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, teb_va)));
                emit(&b, em_add_reg(0, R_EA, R_EA, R_T1, 0));
                emit(&b, em_ldr32_uxtw(gpr_w(m.reg), R_MEM, R_EA));
                va += pos; insn_cnt++; continue;
            }
            if (op == 0x89u && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u) {
                pos += m.len;
                emit_lea_ea(&b, R_EA, &m);
                emit(&b, em_ldr32_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, teb_va)));
                emit(&b, em_add_reg(0, R_EA, R_EA, R_T1, 0));
                emit(&b, em_str32_uxtw(gpr_w(m.reg), R_MEM, R_EA));
                va += pos; insn_cnt++; continue;
            }
            if (op == 0xC7u && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u && m.reg == 0u && pos + m.len + 4u <= avail) {
                pos += m.len;
                uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
                emit_lea_ea(&b, R_EA, &m);
                emit(&b, em_ldr32_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, teb_va)));
                emit(&b, em_add_reg(0, R_EA, R_EA, R_T1, 0));
                emit_mov32(&b, R_VAL, imm);
                emit(&b, em_str32_uxtw(R_VAL, R_MEM, R_EA));
                va += pos; insn_cnt++; continue;
            }
            if (op == 0xFFu && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u && m.reg == 6u) {
                pos += m.len;
                emit_lea_ea(&b, R_EA, &m);
                emit(&b, em_ldr32_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, teb_va)));
                emit(&b, em_add_reg(0, R_EA, R_EA, R_T1, 0));
                emit(&b, em_ldr32_uxtw(R_VAL, R_MEM, R_EA));
                emit_push32_reg(&b, R_VAL);
                va += pos; insn_cnt++; continue;
            }
            if (op == 0x8Fu && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u && m.reg == 0u) {
                pos += m.len;
                emit_pop32_reg(&b, R_VAL);
                emit_lea_ea(&b, R_EA, &m);
                emit(&b, em_ldr32_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, teb_va)));
                emit(&b, em_add_reg(0, R_EA, R_EA, R_T1, 0));
                emit(&b, em_str32_uxtw(R_VAL, R_MEM, R_EA));
                va += pos; insn_cnt++; continue;
            }
            break;
        }

        if (p66) {
            ZcModRmInfo m;
            if (op == 0x89u && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit(&b, em_ubfm(0, R_VAL, gpr_w(m.reg), 0, 15));
                if (m.mod != 3u) emit_lea_ea(&b, R_EA, &m);
                emit_store_rm16_ea_cached(&b, &m, R_VAL);
                va += pos; insn_cnt++; continue;
            }
            if (op == 0x8Bu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm16(&b, R_VAL, &m);
                emit(&b, em_bfm(0, gpr_w(m.reg), R_VAL, 0, 15));
                va += pos; insn_cnt++; continue;
            }
            if (op == 0xC7u && zc_parse_modrm(p + pos, avail - pos, &m) && m.reg == 0u && pos + m.len + 2u <= avail) {
                pos += m.len;
                uint16_t imm16 = zc_emit_rd16(p, pos); pos += 2u;
                emit_mov32(&b, R_VAL, imm16);
                if (m.mod != 3u) emit_lea_ea(&b, R_EA, &m);
                emit_store_rm16_ea_cached(&b, &m, R_VAL);
                va += pos; insn_cnt++; continue;
            }
            if (op >= 0xB8u && op <= 0xBFu && pos + 2u <= avail) {
                uint16_t imm16 = zc_emit_rd16(p, pos); pos += 2u;
                emit_mov32(&b, R_VAL, imm16);
                emit(&b, em_bfm(0, gpr_w(op - 0xB8u), R_VAL, 0, 15));
                va += pos; insn_cnt++; continue;
            }
            break;
        }

        ZcModRmInfo m;
        int handled = 0;

        if (op == 0x90u) {
            handled = 1;
        } else if (op >= 0x40u && op <= 0x47u) {
            int r = op - 0x40u;
            emit_inc32(&b, gpr_w(r), R_RES);
            emit_mov_w(&b, gpr_w(r), R_RES);
            handled = 1;
        } else if (op >= 0x48u && op <= 0x4Fu) {
            int r = op - 0x48u;
            emit_dec32(&b, gpr_w(r), R_RES);
            emit_mov_w(&b, gpr_w(r), R_RES);
            handled = 1;
        } else if (op >= 0x50u && op <= 0x57u) {
            emit_push32_reg(&b, gpr_w(op - 0x50u));
            handled = 1;
        } else if (op >= 0x58u && op <= 0x5Fu) {
            emit_pop32_reg(&b, gpr_w(op - 0x58u));
            handled = 1;
        } else if (op == 0x68u && pos + 4u <= avail) {
            uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
            emit_mov32(&b, R_VAL, imm);
            emit_push32_reg(&b, R_VAL);
            handled = 1;
        } else if (op == 0x6Au && pos < avail) {
            int32_t imm = (int8_t)p[pos++];
            emit_mov32(&b, R_VAL, (uint32_t)imm);
            emit_push32_reg(&b, R_VAL);
            handled = 1;
        } else if (op == 0x99u) {
            emit(&b, em_sbfm(0, gpr_w(2), gpr_w(0), 31, 31));
            handled = 1;
        } else if (op == 0xC9u) {
            emit_mov_w(&b, gpr_w(4), gpr_w(5));
            emit_pop32_reg(&b, gpr_w(5));
            handled = 1;
        } else if (op >= 0xB0u && op <= 0xB7u && pos < avail) {
            uint8_t imm8 = p[pos++];
            emit_mov32(&b, R_VAL, imm8);
            emit_store_reg8(&b, op - 0xB0u, R_VAL);
            handled = 1;
        } else if (op >= 0xB8u && op <= 0xBFu && pos + 4u <= avail) {
            uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
            emit_mov32(&b, gpr_w(op - 0xB8u), imm);
            handled = 1;
        } else if ((op == 0xA0u || op == 0xA1u || op == 0xA2u || op == 0xA3u) && pos + 4u <= avail) {
            uint32_t addr = zc_emit_rd32(p, pos); pos += 4u;
            emit_mov32(&b, R_EA, addr);
            if (op == 0xA0u) {
                emit(&b, em_ldrb_uxtw(R_VAL, R_MEM, R_EA));
                emit_store_reg8(&b, 0, R_VAL);
            } else if (op == 0xA1u) {
                emit(&b, em_ldr32_uxtw(gpr_w(0), R_MEM, R_EA));
            } else if (op == 0xA2u) {
                emit(&b, em_strb_uxtw(gpr_w(0), R_MEM, R_EA));
            } else {
                emit(&b, em_str32_uxtw(gpr_w(0), R_MEM, R_EA));
            }
            handled = 1;
        } else if (op == 0x87u && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod == 3u) {
            pos += m.len;
            emit_mov_w(&b, R_VAL, gpr_w(m.rm));
            emit_mov_w(&b, gpr_w(m.rm), gpr_w(m.reg));
            emit_mov_w(&b, gpr_w(m.reg), R_VAL);
            handled = 1;
        } else if (op >= 0x91u && op <= 0x97u) {
            int r = op - 0x90u;
            emit_mov_w(&b, R_VAL, gpr_w(0));
            emit_mov_w(&b, gpr_w(0), gpr_w(r));
            emit_mov_w(&b, gpr_w(r), R_VAL);
            handled = 1;
        } else if (op == 0x89u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if (m.mod != 3u) emit_lea_ea(&b, R_EA, &m);
            emit_store_rm32_ea_cached(&b, &m, gpr_w(m.reg));
            handled = 1;
        } else if (op == 0x8Bu && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_rm32(&b, gpr_w(m.reg), &m);
            handled = 1;
        } else if (op == 0x88u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_reg8(&b, R_VAL, m.reg);
            if (m.mod != 3u) emit_lea_ea(&b, R_EA, &m);
            emit_store_rm8_ea_cached(&b, &m, R_VAL);
            handled = 1;
        } else if (op == 0x8Au && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_rm8(&b, R_VAL, &m);
            emit_store_reg8(&b, m.reg, R_VAL);
            handled = 1;
        } else if (op == 0x8Du && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u) {
            pos += m.len;
            emit_lea_ea(&b, gpr_w(m.reg), &m);
            handled = 1;
        } else if (op == 0xC6u && zc_parse_modrm(p + pos, avail - pos, &m) && m.reg == 0u && pos + m.len < avail) {
            pos += m.len;
            uint8_t imm8 = p[pos++];
            emit_mov32(&b, R_VAL, imm8);
            if (m.mod != 3u) emit_lea_ea(&b, R_EA, &m);
            emit_store_rm8_ea_cached(&b, &m, R_VAL);
            handled = 1;
        } else if (op == 0xC7u && zc_parse_modrm(p + pos, avail - pos, &m) && m.reg == 0u && pos + m.len + 4u <= avail) {
            pos += m.len;
            uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
            emit_mov32(&b, R_VAL, imm);
            if (m.mod != 3u) emit_lea_ea(&b, R_EA, &m);
            emit_store_rm32_ea_cached(&b, &m, R_VAL);
            handled = 1;
        } else if (op <= 0x3Du && (op & 7u) <= 5u) {
            int row = (op >> 3) & 7;
            int knd = op & 7;
            if (knd == 0 && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm8(&b, R_A, &m);
                emit_load_reg8(&b, R_B, m.reg);
                emit_alu8(&b, row, R_A, R_B, R_RES);
                if (row != 7) emit_store_rm8_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (knd == 1 && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm32(&b, R_A, &m);
                emit_alu32(&b, row, R_A, gpr_w(m.reg), R_RES);
                if (row != 7) emit_store_rm32_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (knd == 2 && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_reg8(&b, R_A, m.reg);
                emit_load_rm8(&b, R_B, &m);
                emit_alu8(&b, row, R_A, R_B, R_RES);
                if (row != 7) emit_store_reg8(&b, m.reg, R_RES);
                handled = 1;
            } else if (knd == 3 && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm32(&b, R_B, &m);
                emit_alu32(&b, row, gpr_w(m.reg), R_B, R_RES);
                if (row != 7) emit_mov_w(&b, gpr_w(m.reg), R_RES);
                handled = 1;
            } else if (knd == 4 && pos < avail) {
                uint8_t imm8 = p[pos++];
                emit_load_reg8(&b, R_A, 0);
                emit_mov32(&b, R_B, imm8);
                emit_alu8(&b, row, R_A, R_B, R_RES);
                if (row != 7) emit_store_reg8(&b, 0, R_RES);
                handled = 1;
            } else if (knd == 5 && pos + 4u <= avail) {
                uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
                emit_mov32(&b, R_B, imm);
                emit_alu32(&b, row, gpr_w(0), R_B, R_RES);
                if (row != 7) emit_mov_w(&b, gpr_w(0), R_RES);
                handled = 1;
            }
        } else if (op == 0x80u && zc_parse_modrm(p + pos, avail - pos, &m) && pos + m.len < avail) {
            pos += m.len;
            uint8_t imm8 = p[pos++];
            emit_load_rm8(&b, R_A, &m);
            emit_mov32(&b, R_B, imm8);
            emit_alu8(&b, m.reg, R_A, R_B, R_RES);
            if (m.reg != 7u) emit_store_rm8_ea_cached(&b, &m, R_RES);
            handled = 1;
        } else if ((op == 0x81u || op == 0x83u) && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            uint32_t need = (op == 0x81u) ? 4u : 1u;
            if (pos + need <= avail) {
                uint32_t imm = (op == 0x81u) ? zc_emit_rd32(p, pos) : (uint32_t)(int32_t)(int8_t)p[pos];
                pos += need;
                emit_load_rm32(&b, R_A, &m);
                emit_mov32(&b, R_B, imm);
                emit_alu32(&b, m.reg, R_A, R_B, R_RES);
                if (m.reg != 7u) emit_store_rm32_ea_cached(&b, &m, R_RES);
                handled = 1;
            }
        } else if (op == 0x84u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_rm8(&b, R_A, &m);
            emit_load_reg8(&b, R_B, m.reg);
            emit_alu8(&b, 4, R_A, R_B, R_RES);
            handled = 1;
        } else if (op == 0x85u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_rm32(&b, R_A, &m);
            emit_alu32(&b, 4, R_A, gpr_w(m.reg), R_RES);
            handled = 1;
        } else if (op == 0xA8u && pos < avail) {
            uint8_t imm8 = p[pos++];
            emit_load_reg8(&b, R_A, 0);
            emit_mov32(&b, R_B, imm8);
            emit_alu8(&b, 4, R_A, R_B, R_RES);
            handled = 1;
        } else if (op == 0xA9u && pos + 4u <= avail) {
            uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
            emit_mov32(&b, R_B, imm);
            emit_alu32(&b, 4, gpr_w(0), R_B, R_RES);
            handled = 1;
        } else if (op == 0xF6u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if ((m.reg == 0u || m.reg == 1u) && pos < avail) {
                uint8_t imm8 = p[pos++];
                emit_load_rm8(&b, R_A, &m);
                emit_mov32(&b, R_B, imm8);
                emit_alu8(&b, 4, R_A, R_B, R_RES);
                handled = 1;
            } else if (m.reg == 2u) {
                emit_load_rm8(&b, R_VAL, &m);
                emit(&b, em_orn_reg(0, R_RES, 31, R_VAL));
                emit_store_rm8_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (m.reg == 3u) {
                emit_load_rm8(&b, R_B, &m);
                emit(&b, em_movz(0, R_A, 0u, 0));
                emit_alu8(&b, 5, R_A, R_B, R_RES);
                emit_store_rm8_ea_cached(&b, &m, R_RES);
                handled = 1;
            }
        } else if (op == 0xF7u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if ((m.reg == 0u || m.reg == 1u) && pos + 4u <= avail) {
                uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
                emit_load_rm32(&b, R_A, &m);
                emit_mov32(&b, R_B, imm);
                emit_alu32(&b, 4, R_A, R_B, R_RES);
                handled = 1;
            } else if (m.reg == 2u) {
                emit_load_rm32(&b, R_VAL, &m);
                emit(&b, em_orn_reg(0, R_RES, 31, R_VAL));
                emit_store_rm32_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (m.reg == 3u) {
                emit_load_rm32(&b, R_B, &m);
                emit(&b, em_movz(0, R_A, 0u, 0));
                emit_alu32(&b, 5, R_A, R_B, R_RES);
                emit_store_rm32_ea_cached(&b, &m, R_RES);
                handled = 1;
            }
        } else if (op == 0xD3u && zc_parse_modrm(p + pos, avail - pos, &m) &&
                   (m.reg == 4u || m.reg == 5u || m.reg == 6u || m.reg == 7u)) {
            pos += m.len;
            emit_load_rm32(&b, R_A, &m);
            emit_shift_cl32(&b, m.reg, R_A, R_RES);
            emit_store_rm32_ea_cached(&b, &m, R_RES);
            handled = 1;
        } else if (op == 0xF3u && pos < avail) {
            uint8_t op2 = p[pos++];
            if (op2 == 0x90u) {
                handled = 1;
            } else if (op2 == 0xA4u || op2 == 0xA5u || op2 == 0xAAu || op2 == 0xABu) {
                uint32_t step = (op2 == 0xA5u || op2 == 0xABu) ? 4u : 1u;
                uint32_t idx_cbz = b.len;
                emit(&b, 0);
                emit(&b, em_ldrb_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, df)));
                emit(&b, em_movz(0, R_T2, (uint16_t)step, 0));
                emit(&b, em_sub_reg(0, R_T3, 31, R_T2, 0));
                emit(&b, em_subs_imm(0, 31, R_T1, 0u, 0));
                emit(&b, em_csel(0, R_T2, R_T2, R_T3, 0));
                uint32_t idx_loop = b.len;
                if (op2 == 0xA5u) {
                    emit(&b, em_ldr32_uxtw(R_VAL, R_MEM, gpr_w(6)));
                    emit(&b, em_str32_uxtw(R_VAL, R_MEM, gpr_w(7)));
                    emit(&b, em_add_reg(0, gpr_w(6), gpr_w(6), R_T2, 0));
                    emit(&b, em_add_reg(0, gpr_w(7), gpr_w(7), R_T2, 0));
                } else if (op2 == 0xA4u) {
                    emit(&b, em_ldrb_uxtw(R_VAL, R_MEM, gpr_w(6)));
                    emit(&b, em_strb_uxtw(R_VAL, R_MEM, gpr_w(7)));
                    emit(&b, em_add_reg(0, gpr_w(6), gpr_w(6), R_T2, 0));
                    emit(&b, em_add_reg(0, gpr_w(7), gpr_w(7), R_T2, 0));
                } else if (op2 == 0xABu) {
                    emit(&b, em_str32_uxtw(gpr_w(0), R_MEM, gpr_w(7)));
                    emit(&b, em_add_reg(0, gpr_w(7), gpr_w(7), R_T2, 0));
                } else {
                    emit(&b, em_strb_uxtw(gpr_w(0), R_MEM, gpr_w(7)));
                    emit(&b, em_add_reg(0, gpr_w(7), gpr_w(7), R_T2, 0));
                }
                emit(&b, em_subs_imm(0, gpr_w(1), gpr_w(1), 1u, 0));
                emit(&b, em_bcond_words(1, (int32_t)(idx_loop - b.len)));
                b.w[idx_cbz] = em_cbz_words(0, gpr_w(1), (int32_t)(b.len - idx_cbz));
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
                emit_load_rm32(&b, R_A, &m);
                emit_shift_imm32(&b, m.reg, R_A, cnt, R_RES);
                emit_store_rm32_ea_cached(&b, &m, R_RES);
                handled = 1;
            }
        } else if ((op == 0x69u || op == 0x6Bu) && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            uint32_t need = (op == 0x69u) ? 4u : 1u;
            if (pos + need <= avail) {
                uint32_t imm = (op == 0x69u) ? zc_emit_rd32(p, pos) : (uint32_t)(int32_t)(int8_t)p[pos];
                pos += need;
                emit_load_rm32(&b, R_A, &m);
                emit_mov32(&b, R_B, imm);
                emit_imul32(&b, R_A, R_B, gpr_w(m.reg));
                handled = 1;
            }
        } else if (op == 0x8Fu && zc_parse_modrm(p + pos, avail - pos, &m) && m.reg == 0u) {
            pos += m.len;
            emit_pop32_reg(&b, R_VAL);
            if (m.mod != 3u) emit_lea_ea(&b, R_EA, &m);
            emit_store_rm32_ea_cached(&b, &m, R_VAL);
            handled = 1;
        } else if (op == 0xFFu && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if (m.reg == 0u) {
                emit_load_rm32(&b, R_A, &m);
                emit_inc32(&b, R_A, R_RES);
                emit_store_rm32_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (m.reg == 1u) {
                emit_load_rm32(&b, R_A, &m);
                emit_dec32(&b, R_A, R_RES);
                emit_store_rm32_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (m.reg == 6u) {
                emit_load_rm32(&b, R_VAL, &m);
                emit_push32_reg(&b, R_VAL);
                handled = 1;
            } else if (m.reg == 2u) { /* CALL r/m32 */
                uint32_t next_va = va + pos;
                emit_load_rm32(&b, R_VAL, &m);
                emit_mov32(&b, R_T1, next_va);
                emit_push32_reg(&b, R_T1);
                emit_mov_w(&b, R_T0, R_VAL);
                succ[n_succ++] = next_va;
                handled = 1; term = 1;
            } else if (m.reg == 4u) { /* JMP r/m32 */
                emit_load_rm32(&b, R_T0, &m);
                handled = 1; term = 1;
            }
        } else if (op == 0xC3u) { /* RET */
            emit_pop32_reg(&b, R_T0);
            handled = 1; term = 1;
        } else if (op == 0xC2u && pos + 2u <= avail) { /* RET imm16 */
            uint16_t pop_n = zc_emit_rd16(p, pos); pos += 2u;
            emit(&b, em_ldr32_uxtw(R_T0, R_MEM, gpr_w(4)));
            uint32_t adj = 4u + (uint32_t)pop_n;
            if (adj <= 4095u) {
                emit(&b, em_add_imm(0, gpr_w(4), gpr_w(4), adj, 0));
            } else {
                emit_mov32(&b, R_T1, adj);
                emit(&b, em_add_reg(0, gpr_w(4), gpr_w(4), R_T1, 0));
            }
            handled = 1; term = 1;
        } else if (op == 0xEBu && pos < avail) {
            int32_t rel = (int8_t)p[pos++];
            uint32_t tgt = (uint32_t)((int32_t)(va + pos) + rel);
            emit_mov32(&b, R_T0, tgt);
            succ[n_succ++] = tgt;
            handled = 1; term = 1;
        } else if (op == 0xE9u && pos + 4u <= avail) {
            int32_t rel = (int32_t)zc_emit_rd32(p, pos); pos += 4u;
            uint32_t tgt = (uint32_t)((int32_t)(va + pos) + rel);
            emit_mov32(&b, R_T0, tgt);
            succ[n_succ++] = tgt;
            handled = 1; term = 1;
        } else if (op == 0xE8u && pos + 4u <= avail) {
            int32_t rel = (int32_t)zc_emit_rd32(p, pos); pos += 4u;
            uint32_t next_va = va + pos;
            uint32_t tgt_va = (uint32_t)((int32_t)next_va + rel);
            emit_mov32(&b, R_VAL, next_va);
            emit_push32_reg(&b, R_VAL);
            emit_mov32(&b, R_T0, tgt_va);
            succ[n_succ++] = tgt_va;
            succ[n_succ++] = next_va;
            handled = 1; term = 1;
        } else if (op >= 0x70u && op <= 0x7Fu && pos < avail) {
            int32_t rel = (int8_t)p[pos++];
            uint32_t fall_va = va + pos;
            uint32_t taken_va = (uint32_t)((int32_t)fall_va + rel);
            emit_eval_cc(&b, R_T1, op & 15);
            emit_mov32(&b, R_T2, taken_va);
            emit_mov32(&b, R_T3, fall_va);
            emit(&b, em_subs_imm(0, 31, R_T1, 0u, 0));
            emit(&b, em_csel(0, R_T0, R_T2, R_T3, 1));
            succ[n_succ++] = taken_va;
            succ[n_succ++] = fall_va;
            handled = 1; term = 1;
        } else if (op == 0x0Fu && pos < avail) {
            uint8_t op2 = p[pos++];
            if (op2 >= 0x80u && op2 <= 0x8Fu && pos + 4u <= avail) {
                int32_t rel = (int32_t)zc_emit_rd32(p, pos); pos += 4u;
                uint32_t fall_va = va + pos;
                uint32_t taken_va = (uint32_t)((int32_t)fall_va + rel);
                emit_eval_cc(&b, R_T1, op2 & 15);
                emit_mov32(&b, R_T2, taken_va);
                emit_mov32(&b, R_T3, fall_va);
                emit(&b, em_subs_imm(0, 31, R_T1, 0u, 0));
                emit(&b, em_csel(0, R_T0, R_T2, R_T3, 1));
                succ[n_succ++] = taken_va;
                succ[n_succ++] = fall_va;
                handled = 1; term = 1;
            } else if (op2 >= 0x90u && op2 <= 0x9Fu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_eval_cc(&b, R_VAL, op2 & 15);
                if (m.mod != 3u) emit_lea_ea(&b, R_EA, &m);
                emit_store_rm8_ea_cached(&b, &m, R_VAL);
                handled = 1;
            } else if (op2 >= 0x40u && op2 <= 0x4Fu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm32(&b, R_VAL, &m);
                emit_eval_cc(&b, R_T1, op2 & 15);
                emit(&b, em_subs_imm(0, 31, R_T1, 0u, 0));
                emit(&b, em_csel(0, gpr_w(m.reg), R_VAL, gpr_w(m.reg), 1));
                handled = 1;
            } else if (op2 == 0xAFu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm32(&b, R_B, &m);
                emit_imul32(&b, gpr_w(m.reg), R_B, gpr_w(m.reg));
                handled = 1;
            } else if (op2 == 0xB6u && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm8(&b, gpr_w(m.reg), &m);
                handled = 1;
            } else if (op2 == 0xB7u && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm16(&b, gpr_w(m.reg), &m);
                handled = 1;
            } else if (op2 == 0xBEu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm8(&b, R_VAL, &m);
                emit(&b, em_sbfm(0, gpr_w(m.reg), R_VAL, 0, 7));
                handled = 1;
            } else if (op2 == 0xBFu && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                emit_load_rm16(&b, R_VAL, &m);
                emit(&b, em_sbfm(0, gpr_w(m.reg), R_VAL, 0, 15));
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
        emit_mov32(&b, R_T0, va);
        if (n_succ < 2u) succ[n_succ++] = va;
    }
    emit_mov32(&b, R_T1, insn_cnt);
    emit(&b, em_ret());
    if (b.overflow) return 0u;

    if (out_info) {
        out_info->start_va    = start_va;
        out_info->end_va      = va;
        out_info->code_bytes  = b.len * 4u;
        out_info->guest_bytes = (uint16_t)(va - start_va);
        out_info->insn_count  = (uint16_t)insn_cnt;
        out_info->terminated  = (uint8_t)term;
        out_info->n_succ      = n_succ;
        out_info->succ[0]     = succ[0];
        out_info->succ[1]     = succ[1];
    }
    return b.len * 4u;
}
