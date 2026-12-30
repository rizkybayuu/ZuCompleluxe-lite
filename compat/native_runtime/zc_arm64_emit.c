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
    R_RET  = 9,  /* W9     expected_ret_va (loop only) */
    R_ESP  = 10, /* W10    min_unwind_esp (loop only) */
    R_SEN  = 11, /* W11    0x7EFF0000 sentinel (loop only) */
    R_HBUD = 12, /* W12    has_budget boolean (loop only) */
    R_ICNT = 13, /* X13    accumulated insns_executed delta (loop only) */
    R_PG   = 14, /* X14    &g_zc_aot_block_pages[0] (loop only) */
    R_BUD  = 15, /* X15    remaining insn budget (loop only) */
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

static inline uint32_t em_ldaxr32(int rt, int rn) {
    return 0x885FFC00u | (((uint32_t)rn & 31u) << 5) | ((uint32_t)rt & 31u);
}
static inline uint32_t em_stlxr32(int rs, int rt, int rn) {
    return 0x8800FC00u | (((uint32_t)rs & 31u) << 16) | (((uint32_t)rn & 31u) << 5) | ((uint32_t)rt & 31u);
}
static inline uint32_t em_clrex(void) { return 0xD5033F5Fu; }
static inline uint32_t em_nop(void) { return 0xD503201Fu; }
static inline uint32_t em_ret(void) { return 0xD65F03C0u; }
static inline uint32_t em_blr(int rn) { return 0xD63F0000u | (((uint32_t)rn & 31u) << 5); }
static inline uint32_t em_br(int rn) { return 0xD61F0000u | (((uint32_t)rn & 31u) << 5); }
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
static inline uint32_t em_umull(int rd, int rn, int rm) {
    return 0x9BA07C00u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_udiv(int sf, int rd, int rn, int rm) {
    return ((uint32_t)sf << 31) | 0x1AC00800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_sdiv(int sf, int rd, int rn, int rm) {
    return ((uint32_t)sf << 31) | 0x1AC00C00u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_msub(int sf, int rd, int rn, int rm, int ra) {
    return ((uint32_t)sf << 31) | 0x1B008000u | ((uint32_t)rm << 16) | ((uint32_t)ra << 10) | ((uint32_t)rn << 5) | (uint32_t)rd;
}
static inline uint32_t em_orr_lsl32_x(int rd, int rn, int rm) {
    return 0xAA008000u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd;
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

static inline uint32_t em_ldrh_imm(int rt, int rn, uint32_t off) {
    return 0x79400000u | (((off >> 1) & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_strh_imm(int rt, int rn, uint32_t off) {
    return 0x79000000u | (((off >> 1) & 0xFFFu) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_ldr64_uxtw(int rt, int rn, int rm) {
    return 0xF8604800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_str64_uxtw(int rt, int rn, int rm) {
    return 0xF8204800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt;
}
static inline uint32_t em_ldr_s_uxtw(int st, int rn, int rm) {
    return 0xBC604800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)st;
}
static inline uint32_t em_str_s_uxtw(int st, int rn, int rm) {
    return 0xBC204800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)st;
}
static inline uint32_t em_ldr_d_uxtw(int dt, int rn, int rm) {
    return 0xFC604800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)dt;
}
static inline uint32_t em_str_d_uxtw(int dt, int rn, int rm) {
    return 0xFC204800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)dt;
}
static inline uint32_t em_ldr_d_uxtw3(int dt, int rn, int rm) {
    return 0xFC605800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)dt;
}
static inline uint32_t em_str_d_uxtw3(int dt, int rn, int rm) {
    return 0xFC205800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)dt;
}
static inline uint32_t em_fcvt_ds(int dd, int sn) {
    return 0x1E22C000u | ((uint32_t)sn << 5) | (uint32_t)dd;
}
static inline uint32_t em_fcvt_sd(int sd, int dn) {
    return 0x1E624000u | ((uint32_t)dn << 5) | (uint32_t)sd;
}
static inline uint32_t em_scvtf_dw(int dd, int wn) {
    return 0x1E620000u | ((uint32_t)wn << 5) | (uint32_t)dd;
}
static inline uint32_t em_scvtf_dx(int dd, int xn) {
    return 0x9E620000u | ((uint32_t)xn << 5) | (uint32_t)dd;
}
static inline uint32_t em_fcvtzs_wd(int wd, int dn) {
    return 0x1E780000u | ((uint32_t)dn << 5) | (uint32_t)wd;
}
static inline uint32_t em_fcvtzs_xd(int xd, int dn) {
    return 0x9E780000u | ((uint32_t)dn << 5) | (uint32_t)xd;
}
static inline uint32_t em_fmov_dx(int dd, int xn) {
    return 0x9E670000u | ((uint32_t)xn << 5) | (uint32_t)dd;
}
static inline uint32_t em_fmov_dd(int dd, int dn) {
    return 0x1E604000u | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_fadd_d(int dd, int dn, int dm) {
    return 0x1E602800u | ((uint32_t)dm << 16) | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_fsub_d(int dd, int dn, int dm) {
    return 0x1E603800u | ((uint32_t)dm << 16) | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_fmul_d(int dd, int dn, int dm) {
    return 0x1E600800u | ((uint32_t)dm << 16) | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_fdiv_d(int dd, int dn, int dm) {
    return 0x1E601800u | ((uint32_t)dm << 16) | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_fabs_d(int dd, int dn) {
    return 0x1E60C000u | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_fneg_d(int dd, int dn) {
    return 0x1E614000u | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_fsqrt_d(int dd, int dn) {
    return 0x1E61C000u | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_frintn_d(int dd, int dn) {
    return 0x1E644000u | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_frintp_d(int dd, int dn) {
    return 0x1E64C000u | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_frintm_d(int dd, int dn) {
    return 0x1E654000u | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_frintz_d(int dd, int dn) {
    return 0x1E65C000u | ((uint32_t)dn << 5) | (uint32_t)dd;
}
static inline uint32_t em_fcmp_d(int dn, int dm) {
    return 0x1E602000u | ((uint32_t)dm << 16) | ((uint32_t)dn << 5);
}
static inline uint32_t em_fcmp_d0(int dn) {
    return 0x1E602008u | ((uint32_t)dn << 5);
}

static inline void emit_mov32(A64Buf *b, int rd, uint32_t val) {
    emit(b, em_movz(0, rd, (uint16_t)(val & 0xFFFFu), 0));
    uint16_t hi = (uint16_t)(val >> 16);
    if (hi != 0u) emit(b, em_movk(0, rd, hi, 1));
}

static inline void emit_mov64(A64Buf *b, int xd, uint64_t val) {
    int first = 1;
    for (int hw = 0; hw < 4; ++hw) {
        uint16_t chunk = (uint16_t)((val >> (hw * 16)) & 0xFFFFu);
        if (chunk != 0u || (hw == 3 && first)) {
            emit(b, first ? em_movz(1, xd, chunk, hw) : em_movk(1, xd, chunk, hw));
            first = 0;
        }
    }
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

    emit(&b, em_orr_reg(0, R_RET,  31, 2)); /* W9  = expected_ret_va */
    emit(&b, em_orr_reg(0, R_ESP,  31, 3)); /* W10 = min_unwind_esp */
    emit(&b, em_movz(0, R_SEN, 0x7EFFu, 1)); /* W11 = 0x7EFF0000 */
    emit(&b, em_subs_imm(1, 31, 1, 0u, 0));
    emit(&b, em_cset(0, R_HBUD, 1 /* NE */)); /* W12 = has_budget */
    emit(&b, em_movz(1, R_ICNT, 0u, 0));     /* X13 = 0 */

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
    emit(&b, em_subs_reg(0, 31, R_T0, R_RET, 0));
    fix_ex[0] = b.len; emit(&b, 0);

    /* 2. if (ESP >= min_unwind_esp) break */
    emit(&b, em_subs_reg(0, 31, gpr_w(4), R_ESP, 0));
    fix_ex[1] = b.len; emit(&b, 0);

    /* 3. if (W0 >= 0x7EFF0000u) break */
    emit(&b, em_subs_reg(0, 31, R_T0, R_SEN, 0));
    fix_ex[2] = b.len; emit(&b, 0);

    /* 4. if (c->stop_flag) break */
    emit(&b, em_ldr32_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, stop_flag)));
    fix_ex[3] = b.len; emit(&b, 0);

    /* 5. Lookup block in block_pages[W0 >> 12][W0 & 0xFFF] */
    emit(&b, em_ubfm(0, R_T1, R_T0, 12, 31));
    emit(&b, em_ldr64_uxtw3(R_T2, R_PG, R_T1));
    fix_ex[4] = b.len; emit(&b, 0);
    emit(&b, em_ubfm(0, R_T3, R_T0, 0, 11));
    emit(&b, em_ldr64_uxtw3(R_T3, R_T2, R_T3));
    fix_ex[5] = b.len; emit(&b, 0);

    /* Run block -> returns W0 = next_eip, W1 = insn_count */
    emit(&b, em_blr(R_T3));

    /* Accumulate insn delta in X13; flush once on exit */
    emit(&b, em_add_uxtw(R_ICNT, R_ICNT, R_T1, 0));

    /* Check instruction budget if enabled */
    uint32_t idx_cbz_nobud = b.len; emit(&b, 0);
    emit(&b, em_ubfm(1, R_T1, R_T1, 0, 31));
    emit(&b, em_subs_reg(1, R_BUD, R_BUD, R_T1, 0));
    fix_ex[6] = b.len; emit(&b, 0);

    uint32_t idx_nobud_tgt = b.len;
    b.w[idx_cbz_nobud] = em_cbz_words(0, R_HBUD, (int32_t)(idx_nobud_tgt - idx_cbz_nobud));
    emit(&b, em_b_words((int32_t)(idx_loop - b.len)));

    uint32_t idx_exit = b.len;
    b.w[fix_ex[0]] = em_bcond_words(0 /* EQ */, (int32_t)(idx_exit - fix_ex[0]));
    b.w[fix_ex[1]] = em_bcond_words(2 /* HS */, (int32_t)(idx_exit - fix_ex[1]));
    b.w[fix_ex[2]] = em_bcond_words(2 /* HS */, (int32_t)(idx_exit - fix_ex[2]));
    b.w[fix_ex[3]] = em_cbnz_words(0, R_T1, (int32_t)(idx_exit - fix_ex[3]));
    b.w[fix_ex[4]] = em_cbz_words(1, R_T2, (int32_t)(idx_exit - fix_ex[4]));
    b.w[fix_ex[5]] = em_cbz_words(1, R_T3, (int32_t)(idx_exit - fix_ex[5]));
    b.w[fix_ex[6]] = em_bcond_words(9 /* LS (<=0) */, (int32_t)(idx_exit - fix_ex[6]));

    emit(&b, em_ldr64_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, insns_executed)));
    emit(&b, em_add_reg(1, R_T2, R_T2, R_ICNT, 0));
    emit(&b, em_str64_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, insns_executed)));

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

static void emit_alu32_ex(A64Buf *b, int alu_op, int w_a, int w_b, int w_res, int dead_flags) {
    if (dead_flags) {
        switch (alu_op & 7) {
            case 0: emit(b, em_add_reg(0, w_res, w_a, w_b, 0)); return;
            case 1: emit(b, em_orr_reg(0, w_res, w_a, w_b));    return;
            case 4: emit(b, em_and_reg(0, w_res, w_a, w_b));    return;
            case 5: emit(b, em_sub_reg(0, w_res, w_a, w_b, 0)); return;
            case 6: emit(b, em_eor_reg(0, w_res, w_a, w_b));    return;
        }
    }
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

static void emit_alu8_ex(A64Buf *b, int alu_op, int w_a, int w_b, int w_res, int dead_flags) {
    emit(b, em_ubfm(0, w_a, w_a, 0, 7));
    emit(b, em_ubfm(0, w_b, w_b, 0, 7));
    if (dead_flags) {
        switch (alu_op & 7) {
            case 0: emit(b, em_add_reg(0, w_res, w_a, w_b, 0)); emit(b, em_ubfm(0, w_res, w_res, 0, 7)); return;
            case 1: emit(b, em_orr_reg(0, w_res, w_a, w_b));    return;
            case 4: emit(b, em_and_reg(0, w_res, w_a, w_b));    return;
            case 5: emit(b, em_sub_reg(0, w_res, w_a, w_b, 0)); emit(b, em_ubfm(0, w_res, w_res, 0, 7)); return;
            case 6: emit(b, em_eor_reg(0, w_res, w_a, w_b));    return;
        }
    }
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

static void emit_inc32_ex(A64Buf *b, int w_a, int w_res, int dead_flags) {
    if (dead_flags) {
        emit(b, em_add_imm(0, w_res, w_a, 1u, 0));
        return;
    }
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

static void emit_dec32_ex(A64Buf *b, int w_a, int w_res, int dead_flags) {
    if (dead_flags) {
        emit(b, em_sub_imm(0, w_res, w_a, 1u, 0));
        return;
    }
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

static void emit_shift_imm32_ex(A64Buf *b, int subop, int w_a, uint8_t cnt, int w_res, int dead_flags) {
    cnt &= 0x1Fu;
    if (cnt == 0u) {
        emit_mov_w(b, w_res, w_a);
        return;
    }
    if (dead_flags) {
        if (subop == 4)      emit(b, em_ubfm(0, w_res, w_a, 32 - cnt, 31 - cnt));
        else if (subop == 5) emit(b, em_ubfm(0, w_res, w_a, cnt, 31));
        else                 emit(b, em_sbfm(0, w_res, w_a, cnt, 31));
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

static void emit_shift_cl32_ex(A64Buf *b, int subop, int w_a, int w_res, int dead_flags) {
    emit(b, em_ubfm(0, R_T2, gpr_w(1), 0, 4));
    if (dead_flags) {
        if (subop == 4 || subop == 6) emit(b, em_lslv(0, w_res, w_a, R_T2));
        else if (subop == 5)          emit(b, em_lsrv(0, w_res, w_a, R_T2));
        else                          emit(b, em_asrv(0, w_res, w_a, R_T2));
        return;
    }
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

/* =========================================================================
 * x87 FPU ARM64 Codegen Helpers (Scalar IEEE-754 double st[8])
 * ========================================================================= */
_Static_assert((offsetof(ZcCpu, st) % 8u) == 0u, "ZcCpu.st must be 8-byte aligned");
_Static_assert((offsetof(ZcCpu, fpu_cw) % 2u) == 0u, "ZcCpu.fpu_cw must be 2-byte aligned");
_Static_assert((offsetof(ZcCpu, fpu_sw) % 2u) == 0u, "ZcCpu.fpu_sw must be 2-byte aligned");

static void emit_fpu_slot_reg(A64Buf *b, int slot_w, int top_w, uint32_t idx) {
    if ((idx & 7u) == 0u) {
        emit(b, em_ubfm(0, slot_w, top_w, 0, 2));
    } else {
        emit(b, em_add_imm(0, slot_w, top_w, idx & 7u, 0));
        emit(b, em_ubfm(0, slot_w, slot_w, 0, 2));
    }
    emit(b, em_add_imm(0, slot_w, slot_w, (uint32_t)(offsetof(ZcCpu, st) / 8u), 0));
}

static void emit_fpu_load_st(A64Buf *b, int dt, uint32_t idx) {
    emit(b, em_ldr32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_top)));
    emit_fpu_slot_reg(b, R_T1, R_T0, idx);
    emit(b, em_ldr_d_uxtw3(dt, R_CPU, R_T1));
}

static void emit_fpu_store_st(A64Buf *b, int dt, uint32_t idx) {
    emit(b, em_ldr32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_top)));
    emit_fpu_slot_reg(b, R_T1, R_T0, idx);
    emit(b, em_str_d_uxtw3(dt, R_CPU, R_T1));
}

static void emit_fpu_push_d(A64Buf *b, int dt) {
    emit(b, em_ldr32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_top)));
    emit(b, em_sub_imm(0, R_T0, R_T0, 1u, 0));
    emit(b, em_ubfm(0, R_T0, R_T0, 0, 2));
    emit(b, em_str32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_top)));
    emit(b, em_add_imm(0, R_T1, R_T0, (uint32_t)(offsetof(ZcCpu, st) / 8u), 0));
    emit(b, em_str_d_uxtw3(dt, R_CPU, R_T1));
}

static void emit_fpu_pop_n(A64Buf *b, uint32_t n) {
    emit(b, em_ldr32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_top)));
    emit(b, em_add_imm(0, R_T0, R_T0, n & 7u, 0));
    emit(b, em_ubfm(0, R_T0, R_T0, 0, 2));
    emit(b, em_str32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_top)));
}

static void emit_fpu_load_f64_imm(A64Buf *b, int dd, uint64_t bits) {
    emit_mov64(b, R_T0, bits);
    emit(b, em_fmov_dx(dd, R_T0));
}

/* Sets c->fpu_sw (C0..C3 cleared, then set from ARM64 FCMP NZCV flags) */
static void emit_fpu_cmp_sw_from_nzcv(A64Buf *b) {
    emit(b, em_ldrh_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_sw)));
    emit_mov32(b, R_T1, 0xB8FFu);
    emit(b, em_and_reg(0, R_T0, R_T0, R_T1));

    emit(b, em_cset(0, R_T1, 4));  /* MI: a < b -> 0x0100 */
    emit(b, em_cset(0, R_T2, 0));  /* EQ: a == b -> 0x4000 */
    emit(b, em_cset(0, R_T3, 6));  /* VS: unord -> 0x4500 */

    emit_mov32(b, R_A, 0x0100u);
    emit(b, em_subs_imm(0, 31, R_T1, 0u, 0));
    emit(b, em_csel(0, R_T1, R_A, 31, 1));
    emit(b, em_orr_reg(0, R_T0, R_T0, R_T1));

    emit_mov32(b, R_A, 0x4000u);
    emit(b, em_subs_imm(0, 31, R_T2, 0u, 0));
    emit(b, em_csel(0, R_T2, R_A, 31, 1));
    emit(b, em_orr_reg(0, R_T0, R_T0, R_T2));

    emit_mov32(b, R_A, 0x4500u);
    emit(b, em_subs_imm(0, 31, R_T3, 0u, 0));
    emit(b, em_csel(0, R_T3, R_A, 31, 1));
    emit(b, em_orr_reg(0, R_T0, R_T0, R_T3));

    emit(b, em_strh_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_sw)));
}

/* Sets CF/PF/ZF/OF/SF/AF matching zc_fpu_comi from ARM64 FCMP NZCV flags */
static void emit_fpu_comi_from_nzcv(A64Buf *b) {
    emit(b, em_cset(0, R_T0, 4)); /* MI: a < b */
    emit(b, em_cset(0, R_T1, 0)); /* EQ: a == b */
    emit(b, em_cset(0, R_T2, 6)); /* VS: unordered */
    emit(b, em_orr_reg(0, R_T0, R_T0, R_T2)); /* CF = (<) | unord */
    emit(b, em_orr_reg(0, R_T1, R_T1, R_T2)); /* ZF = (==) | unord */
    emit(b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
    emit(b, em_strb_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
    emit(b, em_strb_imm(R_T2, R_CPU, (uint32_t)offsetof(ZcCpu, pf)));
    emit(b, em_strb_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
    emit(b, em_strb_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
    emit(b, em_strb_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
}

/* Applies c->fpu_cw rounding mode to D0 in-place (clobbers R_T0). */
static void emit_fpu_round_d0(A64Buf *b) {
    emit(b, em_ldrh_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_cw)));
    emit(b, em_ubfm(0, R_T0, R_T0, 10, 11));

    uint32_t idx_nz0 = b->len; emit(b, 0); /* cbnz rc, check1 */
    emit(b, em_frintn_d(0, 0));
    uint32_t idx_b0 = b->len; emit(b, 0);

    uint32_t idx_chk1 = b->len;
    b->w[idx_nz0] = em_cbnz_words(0, R_T0, (int32_t)(idx_chk1 - idx_nz0));
    emit(b, em_subs_imm(0, 31, R_T0, 1u, 0));
    uint32_t idx_ne1 = b->len; emit(b, 0);
    emit(b, em_frintm_d(0, 0));
    uint32_t idx_b1 = b->len; emit(b, 0);

    uint32_t idx_chk2 = b->len;
    b->w[idx_ne1] = em_bcond_words(1 /* NE */, (int32_t)(idx_chk2 - idx_ne1));
    emit(b, em_subs_imm(0, 31, R_T0, 2u, 0));
    uint32_t idx_ne2 = b->len; emit(b, 0);
    emit(b, em_frintp_d(0, 0));
    uint32_t idx_b2 = b->len; emit(b, 0);

    uint32_t idx_rc3 = b->len;
    b->w[idx_ne2] = em_bcond_words(1 /* NE */, (int32_t)(idx_rc3 - idx_ne2));
    emit(b, em_frintz_d(0, 0));

    uint32_t idx_done = b->len;
    b->w[idx_b0] = em_b_words((int32_t)(idx_done - idx_b0));
    b->w[idx_b1] = em_b_words((int32_t)(idx_done - idx_b1));
    b->w[idx_b2] = em_b_words((int32_t)(idx_done - idx_b2));
}

/* Converts D0 -> int32 in dst_w (matches zc_fpu_to_i32 / FISTTP, preserves R_EA). */
static void emit_fpu_d0_to_i32(A64Buf *b, int dst_w, int is_trunc) {
    emit_fpu_load_f64_imm(b, 1, 0xC1E0000000000000ULL); /* -2147483648.0 */
    emit(b, em_fcmp_d(0, 1));
    uint32_t fix_vs = b->len; emit(b, 0);
    uint32_t fix_mi = b->len; emit(b, 0);

    emit_fpu_load_f64_imm(b, 1, 0x41E0000000000000ULL); /* +2147483648.0 */
    emit(b, em_fcmp_d(0, 1));
    uint32_t fix_eq = b->len; emit(b, 0);
    uint32_t fix_gt = b->len; emit(b, 0);

    if (!is_trunc) emit_fpu_round_d0(b);
    emit(b, em_fcvtzs_wd(dst_w, 0));
    uint32_t fix_done = b->len; emit(b, 0);

    uint32_t idx_indef = b->len;
    b->w[fix_vs] = em_bcond_words(6 /* VS */, (int32_t)(idx_indef - fix_vs));
    b->w[fix_mi] = em_bcond_words(4 /* MI */, (int32_t)(idx_indef - fix_mi));
    b->w[fix_eq] = em_bcond_words(0 /* EQ */, (int32_t)(idx_indef - fix_eq));
    b->w[fix_gt] = em_bcond_words(12 /* GT */, (int32_t)(idx_indef - fix_gt));
    emit(b, em_movz(0, dst_w, 0x8000u, 1));

    uint32_t idx_end = b->len;
    b->w[fix_done] = em_b_words((int32_t)(idx_end - fix_done));
}

/* Converts D0 -> int16 in dst_w (matches zc_fpu_to_i16, preserves R_EA). */
static void emit_fpu_d0_to_i16(A64Buf *b, int dst_w) {
    emit_fpu_load_f64_imm(b, 1, 0xC0E0000000000000ULL); /* -32768.0 */
    emit(b, em_fcmp_d(0, 1));
    uint32_t fix_vs = b->len; emit(b, 0);
    uint32_t fix_mi = b->len; emit(b, 0);

    emit_fpu_load_f64_imm(b, 1, 0x40E0000000000000ULL); /* +32768.0 */
    emit(b, em_fcmp_d(0, 1));
    uint32_t fix_eq = b->len; emit(b, 0);
    uint32_t fix_gt = b->len; emit(b, 0);

    emit_fpu_round_d0(b);
    emit(b, em_fcvtzs_wd(dst_w, 0));
    uint32_t fix_done = b->len; emit(b, 0);

    uint32_t idx_indef = b->len;
    b->w[fix_vs] = em_bcond_words(6 /* VS */, (int32_t)(idx_indef - fix_vs));
    b->w[fix_mi] = em_bcond_words(4 /* MI */, (int32_t)(idx_indef - fix_mi));
    b->w[fix_eq] = em_bcond_words(0 /* EQ */, (int32_t)(idx_indef - fix_eq));
    b->w[fix_gt] = em_bcond_words(12 /* GT */, (int32_t)(idx_indef - fix_gt));
    emit(b, em_movz(0, dst_w, 0x8000u, 0));

    uint32_t idx_end = b->len;
    b->w[fix_done] = em_b_words((int32_t)(idx_end - fix_done));
}

/* Converts D0 -> int64 in dst_x (matches zc_fpu_to_i64, preserves R_EA). */
static void emit_fpu_d0_to_i64(A64Buf *b, int dst_x) {
    emit_fpu_load_f64_imm(b, 1, 0xC3E0000000000000ULL); /* -2^63 */
    emit(b, em_fcmp_d(0, 1));
    uint32_t fix_vs = b->len; emit(b, 0);
    uint32_t fix_mi = b->len; emit(b, 0);

    emit_fpu_load_f64_imm(b, 1, 0x43E0000000000000ULL); /* +2^63 */
    emit(b, em_fcmp_d(0, 1));
    uint32_t fix_eq = b->len; emit(b, 0);
    uint32_t fix_gt = b->len; emit(b, 0);

    emit_fpu_round_d0(b);
    emit(b, em_fcvtzs_xd(dst_x, 0));
    uint32_t fix_done = b->len; emit(b, 0);

    uint32_t idx_indef = b->len;
    b->w[fix_vs] = em_bcond_words(6 /* VS */, (int32_t)(idx_indef - fix_vs));
    b->w[fix_mi] = em_bcond_words(4 /* MI */, (int32_t)(idx_indef - fix_mi));
    b->w[fix_eq] = em_bcond_words(0 /* EQ */, (int32_t)(idx_indef - fix_eq));
    b->w[fix_gt] = em_bcond_words(12 /* GT */, (int32_t)(idx_indef - fix_gt));
    emit(b, em_movz(1, dst_x, 0x8000u, 3));

    uint32_t idx_end = b->len;
    b->w[fix_done] = em_b_words((int32_t)(idx_end - fix_done));
}

/* Performs standard ST(0) op= D1 (r = 0..7) matching D8/DA/DC/DE mem and D8 reg */
static void emit_fpu_arith_st0_d1(A64Buf *b, uint8_t r, int pop_after) {
    emit_fpu_load_st(b, 0, 0);
    if (r == 2 || r == 3) {
        emit(b, em_fcmp_d(0, 1));
        emit_fpu_cmp_sw_from_nzcv(b);
        if (r == 3 || pop_after) emit_fpu_pop_n(b, 1);
        return;
    }
    switch (r) {
        case 0: emit(b, em_fadd_d(0, 0, 1)); break;
        case 1: emit(b, em_fmul_d(0, 0, 1)); break;
        case 4: emit(b, em_fsub_d(0, 0, 1)); break;
        case 5: emit(b, em_fsub_d(0, 1, 0)); break;
        case 6: emit(b, em_fdiv_d(0, 0, 1)); break;
        case 7: emit(b, em_fdiv_d(0, 1, 0)); break;
    }
    emit_fpu_store_st(b, 0, 0);
    if (pop_after) emit_fpu_pop_n(b, 1);
}

static int emit_x87_arm64(A64Buf *b, uint8_t esc, const ZcModRmInfo *m) {
    uint8_t op = (uint8_t)(esc & 7u);
    uint8_t r = m->reg;
    uint8_t idx = m->rm;

    if (m->mod != 3u) {
        switch (op) {
            case 0: /* D8 mem: float32 op ST(0) */
                emit_lea_ea(b, R_EA, m);
                emit(b, em_ldr_s_uxtw(1, R_MEM, R_EA));
                emit(b, em_fcvt_ds(1, 1));
                emit_fpu_arith_st0_d1(b, r, 0);
                return 1;
            case 1: /* D9 mem */
                switch (r) {
                    case 0: /* FLD m32fp */
                        emit_lea_ea(b, R_EA, m);
                        emit(b, em_ldr_s_uxtw(0, R_MEM, R_EA));
                        emit(b, em_fcvt_ds(0, 0));
                        emit_fpu_push_d(b, 0);
                        return 1;
                    case 2: /* FST m32fp */
                    case 3: /* FSTP m32fp */
                        emit_lea_ea(b, R_EA, m);
                        emit_fpu_load_st(b, 0, 0);
                        emit(b, em_fcvt_sd(0, 0));
                        emit(b, em_str_s_uxtw(0, R_MEM, R_EA));
                        if (r == 3) emit_fpu_pop_n(b, 1);
                        return 1;
                    case 5: /* FLDCW m16 */
                        emit_lea_ea(b, R_EA, m);
                        emit(b, em_ldrh_uxtw(R_VAL, R_MEM, R_EA));
                        emit(b, em_strh_imm(R_VAL, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_cw)));
                        return 1;
                    case 7: /* FNSTCW m16 */
                        emit_lea_ea(b, R_EA, m);
                        emit(b, em_ldrh_imm(R_VAL, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_cw)));
                        emit(b, em_strh_uxtw(R_VAL, R_MEM, R_EA));
                        return 1;
                }
                return 0;
            case 2: /* DA mem: int32 op ST(0) */
                emit_lea_ea(b, R_EA, m);
                emit(b, em_ldr32_uxtw(R_VAL, R_MEM, R_EA));
                emit(b, em_scvtf_dw(1, R_VAL));
                emit_fpu_arith_st0_d1(b, r, 0);
                return 1;
            case 3: /* DB mem */
                switch (r) {
                    case 0: /* FILD m32 */
                        emit_lea_ea(b, R_EA, m);
                        emit(b, em_ldr32_uxtw(R_VAL, R_MEM, R_EA));
                        emit(b, em_scvtf_dw(0, R_VAL));
                        emit_fpu_push_d(b, 0);
                        return 1;
                    case 1: /* FISTTP m32 */
                    case 2: /* FIST m32 */
                    case 3: /* FISTP m32 */
                        emit_lea_ea(b, R_EA, m);
                        emit_fpu_load_st(b, 0, 0);
                        emit_fpu_d0_to_i32(b, R_VAL, r == 1);
                        emit(b, em_str32_uxtw(R_VAL, R_MEM, R_EA));
                        if (r != 2) emit_fpu_pop_n(b, 1);
                        return 1;
                }
                return 0;
            case 4: /* DC mem: float64 op ST(0) */
                emit_lea_ea(b, R_EA, m);
                emit(b, em_ldr_d_uxtw(1, R_MEM, R_EA));
                emit_fpu_arith_st0_d1(b, r, 0);
                return 1;
            case 5: /* DD mem */
                switch (r) {
                    case 0: /* FLD m64fp */
                        emit_lea_ea(b, R_EA, m);
                        emit(b, em_ldr_d_uxtw(0, R_MEM, R_EA));
                        emit_fpu_push_d(b, 0);
                        return 1;
                    case 2: /* FST m64fp */
                    case 3: /* FSTP m64fp */
                        emit_lea_ea(b, R_EA, m);
                        emit_fpu_load_st(b, 0, 0);
                        emit(b, em_str_d_uxtw(0, R_MEM, R_EA));
                        if (r == 3) emit_fpu_pop_n(b, 1);
                        return 1;
                    case 7: /* FNSTSW m16 */
                        emit_lea_ea(b, R_EA, m);
                        emit(b, em_ldrh_imm(R_VAL, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_sw)));
                        emit(b, em_ldr32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_top)));
                        emit(b, em_ubfm(0, R_T0, R_T0, 0, 2));
                        emit(b, em_bfm(0, R_VAL, R_T0, 21, 2));
                        emit(b, em_strh_uxtw(R_VAL, R_MEM, R_EA));
                        return 1;
                }
                return 0;
            case 6: /* DE mem: int16 op ST(0) */
                emit_lea_ea(b, R_EA, m);
                emit(b, em_ldrh_uxtw(R_VAL, R_MEM, R_EA));
                emit(b, em_sbfm(0, R_VAL, R_VAL, 0, 15));
                emit(b, em_scvtf_dw(1, R_VAL));
                emit_fpu_arith_st0_d1(b, r, 0);
                return 1;
            case 7: /* DF mem */
                switch (r) {
                    case 0: /* FILD m16 */
                        emit_lea_ea(b, R_EA, m);
                        emit(b, em_ldrh_uxtw(R_VAL, R_MEM, R_EA));
                        emit(b, em_sbfm(0, R_VAL, R_VAL, 0, 15));
                        emit(b, em_scvtf_dw(0, R_VAL));
                        emit_fpu_push_d(b, 0);
                        return 1;
                    case 2: /* FIST m16 */
                    case 3: /* FISTP m16 */
                        emit_lea_ea(b, R_EA, m);
                        emit_fpu_load_st(b, 0, 0);
                        emit_fpu_d0_to_i16(b, R_VAL);
                        emit(b, em_strh_uxtw(R_VAL, R_MEM, R_EA));
                        if (r == 3) emit_fpu_pop_n(b, 1);
                        return 1;
                    case 5: /* FILD m64 */
                        emit_lea_ea(b, R_EA, m);
                        emit(b, em_ldr64_uxtw(R_VAL, R_MEM, R_EA));
                        emit(b, em_scvtf_dx(0, R_VAL));
                        emit_fpu_push_d(b, 0);
                        return 1;
                    case 7: /* FISTP m64 */
                        emit_lea_ea(b, R_EA, m);
                        emit_fpu_load_st(b, 0, 0);
                        emit_fpu_d0_to_i64(b, R_VAL);
                        emit(b, em_str64_uxtw(R_VAL, R_MEM, R_EA));
                        emit_fpu_pop_n(b, 1);
                        return 1;
                }
                return 0;
        }
        return 0;
    }

    /* Register forms (mod == 3) */
    uint8_t modrm_b = (uint8_t)(0xC0u | (r << 3) | idx);
    switch (op) {
        case 0: /* D8 reg */
            emit_fpu_load_st(b, 1, idx);
            emit_fpu_arith_st0_d1(b, r, 0);
            return 1;
        case 1: /* D9 reg */
            if (r == 0) {
                emit_fpu_load_st(b, 0, idx);
                emit_fpu_push_d(b, 0);
                return 1;
            }
            if (r == 1) {
                if (idx != 0u) {
                    emit(b, em_ldr32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_top)));
                    emit_fpu_slot_reg(b, R_T1, R_T0, 0);
                    emit_fpu_slot_reg(b, R_T2, R_T0, idx);
                    emit(b, em_ldr_d_uxtw3(0, R_CPU, R_T1));
                    emit(b, em_ldr_d_uxtw3(1, R_CPU, R_T2));
                    emit(b, em_str_d_uxtw3(1, R_CPU, R_T1));
                    emit(b, em_str_d_uxtw3(0, R_CPU, R_T2));
                }
                return 1;
            }
            if (modrm_b == 0xD0u) return 1; /* FNOP */
            switch (modrm_b) {
                case 0xE0: /* FCHS */
                    emit_fpu_load_st(b, 0, 0);
                    emit(b, em_fneg_d(0, 0));
                    emit_fpu_store_st(b, 0, 0);
                    return 1;
                case 0xE1: /* FABS */
                    emit_fpu_load_st(b, 0, 0);
                    emit(b, em_fabs_d(0, 0));
                    emit_fpu_store_st(b, 0, 0);
                    return 1;
                case 0xE4: /* FTST */
                    emit_fpu_load_st(b, 0, 0);
                    emit(b, em_fcmp_d0(0));
                    emit_fpu_cmp_sw_from_nzcv(b);
                    return 1;
                case 0xE8: emit_fpu_load_f64_imm(b, 0, 0x3FF0000000000000ULL); emit_fpu_push_d(b, 0); return 1;
                case 0xE9: emit_fpu_load_f64_imm(b, 0, 0x400A934F0979A371ULL); emit_fpu_push_d(b, 0); return 1;
                case 0xEA: emit_fpu_load_f64_imm(b, 0, 0x3FF71547652B82FEULL); emit_fpu_push_d(b, 0); return 1;
                case 0xEB: emit_fpu_load_f64_imm(b, 0, 0x400921FB54442D18ULL); emit_fpu_push_d(b, 0); return 1;
                case 0xEC: emit_fpu_load_f64_imm(b, 0, 0x3FD34413509F79FFULL); emit_fpu_push_d(b, 0); return 1;
                case 0xED: emit_fpu_load_f64_imm(b, 0, 0x3FE62E42FEFA39EFULL); emit_fpu_push_d(b, 0); return 1;
                case 0xEE: emit_fpu_load_f64_imm(b, 0, 0x0000000000000000ULL); emit_fpu_push_d(b, 0); return 1;
                case 0xF6: emit_fpu_pop_n(b, 7); return 1; /* FDECSTP: (top - 1) & 7 */
                case 0xF7: emit_fpu_pop_n(b, 1); return 1; /* FINCSTP */
                case 0xFA: /* FSQRT */
                    emit_fpu_load_st(b, 0, 0);
                    emit(b, em_fsqrt_d(0, 0));
                    emit_fpu_store_st(b, 0, 0);
                    return 1;
                case 0xFC: /* FRNDINT */
                    emit_fpu_load_st(b, 0, 0);
                    emit_fpu_round_d0(b);
                    emit_fpu_store_st(b, 0, 0);
                    return 1;
            }
            return 0;
        case 2: /* DA reg: FCMOVcc / FUCOMPP */
            if (r <= 3u) {
                if (idx != 0u) {
                    int cc = (r == 0) ? 2 : (r == 1) ? 4 : (r == 2) ? 6 : 10; /* B, E, BE, U */
                    emit_eval_cc(b, R_VAL, cc);
                    uint32_t fix_skip = b->len; emit(b, 0);
                    emit_fpu_load_st(b, 0, idx);
                    emit_fpu_store_st(b, 0, 0);
                    b->w[fix_skip] = em_cbz_words(0, R_VAL, (int32_t)(b->len - fix_skip));
                }
                return 1;
            }
            if (r == 5u && idx == 1u) {
                emit_fpu_load_st(b, 0, 0);
                emit_fpu_load_st(b, 1, 1);
                emit(b, em_fcmp_d(0, 1));
                emit_fpu_cmp_sw_from_nzcv(b);
                emit_fpu_pop_n(b, 2);
                return 1;
            }
            return 0;
        case 3: /* DB reg */
            if (r <= 3u) {
                if (idx != 0u) {
                    int cc = (r == 0) ? 3 : (r == 1) ? 5 : (r == 2) ? 7 : 11; /* NB, NE, NBE, NU */
                    emit_eval_cc(b, R_VAL, cc);
                    uint32_t fix_skip = b->len; emit(b, 0);
                    emit_fpu_load_st(b, 0, idx);
                    emit_fpu_store_st(b, 0, 0);
                    b->w[fix_skip] = em_cbz_words(0, R_VAL, (int32_t)(b->len - fix_skip));
                }
                return 1;
            }
            if (r == 4u) {
                if (modrm_b == 0xE2u) { /* FNCLEX */
                    emit(b, em_ldrh_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_sw)));
                    emit_mov32(b, R_T1, 0x7F00u);
                    emit(b, em_and_reg(0, R_T0, R_T0, R_T1));
                    emit(b, em_strh_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_sw)));
                    return 1;
                }
                if (modrm_b == 0xE3u) { /* FNINIT */
                    emit_mov32(b, R_T0, 0x037Fu);
                    emit(b, em_strh_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_cw)));
                    emit(b, em_strh_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_sw)));
                    emit(b, em_str32_imm(31, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_top)));
                    return 1;
                }
                return 1;
            }
            if (r == 5u || r == 6u) { /* FUCOMI / FCOMI */
                emit_fpu_load_st(b, 0, 0);
                emit_fpu_load_st(b, 1, idx);
                emit(b, em_fcmp_d(0, 1));
                emit_fpu_comi_from_nzcv(b);
                return 1;
            }
            return 0;
        case 4: /* DC reg: ST(idx) op= ST(0) */
        case 6: /* DE reg: ST(idx) op= ST(0); pop */
            if (op == 6 && r == 3u && idx == 1u) { /* FCOMPP */
                emit_fpu_load_st(b, 0, 0);
                emit_fpu_load_st(b, 1, 1);
                emit(b, em_fcmp_d(0, 1));
                emit_fpu_cmp_sw_from_nzcv(b);
                emit_fpu_pop_n(b, 2);
                return 1;
            }
            if (r == 0u || r == 1u || (r >= 4u && r <= 7u)) {
                emit(b, em_ldr32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_top)));
                emit_fpu_slot_reg(b, R_T1, R_T0, 0);
                emit_fpu_slot_reg(b, R_T2, R_T0, idx);
                emit(b, em_ldr_d_uxtw3(0, R_CPU, R_T1));
                emit(b, em_ldr_d_uxtw3(1, R_CPU, R_T2));
                switch (r) {
                    case 0: emit(b, em_fadd_d(1, 1, 0)); break;
                    case 1: emit(b, em_fmul_d(1, 1, 0)); break;
                    case 4: emit(b, em_fsub_d(1, 0, 1)); break; /* FSUBR: ST0 - STi */
                    case 5: emit(b, em_fsub_d(1, 1, 0)); break; /* FSUB:  STi - ST0 */
                    case 6: emit(b, em_fdiv_d(1, 0, 1)); break; /* FDIVR: ST0 / STi */
                    case 7: emit(b, em_fdiv_d(1, 1, 0)); break; /* FDIV:  STi / ST0 */
                }
                emit(b, em_str_d_uxtw3(1, R_CPU, R_T2));
                if (op == 6) emit_fpu_pop_n(b, 1);
                return 1;
            }
            return 0;
        case 5: /* DD reg */
            switch (r) {
                case 0: return 1; /* FFREE */
                case 2: /* FST ST(i) */
                case 3: /* FSTP ST(i) */
                    if (idx != 0u) {
                        emit_fpu_load_st(b, 0, 0);
                        emit_fpu_store_st(b, 0, idx);
                    }
                    if (r == 3) emit_fpu_pop_n(b, 1);
                    return 1;
                case 4: /* FUCOM */
                case 5: /* FUCOMP */
                    emit_fpu_load_st(b, 0, 0);
                    emit_fpu_load_st(b, 1, idx);
                    emit(b, em_fcmp_d(0, 1));
                    emit_fpu_cmp_sw_from_nzcv(b);
                    if (r == 5) emit_fpu_pop_n(b, 1);
                    return 1;
            }
            return 0;
        case 7: /* DF reg */
            if (modrm_b == 0xE0u) { /* FNSTSW AX */
                emit(b, em_ldrh_imm(R_VAL, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_sw)));
                emit(b, em_ldr32_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, fpu_top)));
                emit(b, em_ubfm(0, R_T0, R_T0, 0, 2));
                emit(b, em_bfm(0, R_VAL, R_T0, 21, 2));
                emit(b, em_bfm(0, gpr_w(0), R_VAL, 0, 15));
                return 1;
            }
            if (r == 5u || r == 6u) { /* FUCOMIP / FCOMIP */
                emit_fpu_load_st(b, 0, 0);
                emit_fpu_load_st(b, 1, idx);
                emit(b, em_fcmp_d(0, 1));
                emit_fpu_comi_from_nzcv(b);
                emit_fpu_pop_n(b, 1);
                return 1;
            }
            return 0;
    }
    return 0;
}

/* Returns 1 iff all arithmetic flags (CF/PF/AF/ZF/SF/OF) are guaranteed dead
 * after the current instruction within the same block/page before any branch,
 * unknown op, or flag reader. Lookahead bounded to 8 instructions. */
static int zc_flags_dead_after(const ZcAotImageView *view, uint32_t scan_va, uint32_t page_end) {
    uint32_t va = scan_va;
    for (int step = 0; step < 8 && va < page_end; ++step) {
        if (!zc_aot_view_can_read(view, va, 1u)) return 0;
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
        if (pos >= avail) return 0;
        uint8_t op = p[pos++];

        if (p64) {
            ZcModRmInfo m;
            if (p66) return 0;
            if ((op == 0xA1u || op == 0xA3u) && pos + 4u <= avail) { va += pos + 4u; continue; }
            if ((op == 0x8Bu || op == 0x89u) && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u) {
                va += pos + m.len; continue;
            }
            if (op == 0xC7u && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u && m.reg == 0u && pos + m.len + 4u <= avail) {
                va += pos + m.len + 4u; continue;
            }
            if (op == 0xFFu && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u && m.reg == 6u) {
                va += pos + m.len; continue;
            }
            if (op == 0x8Fu && zc_parse_modrm(p + pos, avail - pos, &m) && m.mod != 3u && m.reg == 0u) {
                va += pos + m.len; continue;
            }
            return 0;
        }
        if (p66) {
            ZcModRmInfo m;
            if ((op == 0x89u || op == 0x8Bu) && zc_parse_modrm(p + pos, avail - pos, &m)) {
                va += pos + m.len; continue;
            }
            if (op == 0xC7u && zc_parse_modrm(p + pos, avail - pos, &m) && m.reg == 0u && pos + m.len + 2u <= avail) {
                va += pos + m.len + 2u; continue;
            }
            if (op >= 0xB8u && op <= 0xBFu && pos + 2u <= avail) {
                va += pos + 2u; continue;
            }
            return 0;
        }

        /* Unconditional full arithmetic EFLAGS clobberers */
        if (op <= 0x3Du && (op & 7u) <= 5u) {
            int row = (op >> 3) & 7;
            if (row == 2 || row == 3) return 0; /* ADC/SBB read CF! */
            int knd = op & 7;
            if (knd <= 3) {
                ZcModRmInfo m;
                if (!zc_parse_modrm(p + pos, avail - pos, &m)) return 0;
                return 1;
            }
            if (knd == 4 && pos < avail) return 1;
            if (knd == 5 && pos + 4u <= avail) return 1;
            return 0;
        }
        if (op == 0x80u || op == 0x81u || op == 0x83u) {
            ZcModRmInfo m;
            if (!zc_parse_modrm(p + pos, avail - pos, &m)) return 0;
            uint32_t need = (op == 0x81u) ? 4u : 1u;
            if (pos + m.len + need > avail) return 0;
            if (m.reg == 2u || m.reg == 3u) return 0; /* ADC/SBB read CF */
            return 1;
        }
        if (op == 0x84u || op == 0x85u) {
            ZcModRmInfo m;
            return zc_parse_modrm(p + pos, avail - pos, &m) ? 1 : 0;
        }
        if (op == 0xA8u && pos < avail) return 1;
        if (op == 0xA9u && pos + 4u <= avail) return 1;
        if (op == 0xF6u || op == 0xF7u) {
            ZcModRmInfo m;
            if (!zc_parse_modrm(p + pos, avail - pos, &m)) return 0;
            uint32_t need = (m.reg <= 1u) ? ((op == 0xF7u) ? 4u : 1u) : 0u;
            if (pos + m.len + need > avail) return 0;
            if (m.reg == 2u) { va += pos + m.len; continue; } /* NOT preserves flags */
            if (m.reg <= 1u || m.reg == 3u) return 1; /* TEST / NEG overwrite all 6 flags */
            return 0;
        }

        /* Flag-preserving instructions safe to skip past */
        if (op == 0x90u || op == 0x9Bu || op == 0x99u || op == 0xC9u ||
            (op >= 0x50u && op <= 0x5Fu) || (op >= 0x91u && op <= 0x97u)) {
            va += pos; continue;
        }
        if ((op == 0x6Au || (op >= 0xB0u && op <= 0xB7u)) && pos < avail) { va += pos + 1u; continue; }
        if ((op == 0x68u || (op >= 0xA0u && op <= 0xA3u) || (op >= 0xB8u && op <= 0xBFu)) && pos + 4u <= avail) {
            va += pos + 4u; continue;
        }
        if (op == 0x87u || (op >= 0x88u && op <= 0x8Bu) || op == 0x8Du || op == 0x8Fu) {
            ZcModRmInfo m;
            if (!zc_parse_modrm(p + pos, avail - pos, &m)) return 0;
            if (op == 0x8Du && m.mod == 3u) return 0;
            if (op == 0x8Fu && m.reg != 0u) return 0;
            va += pos + m.len; continue;
        }
        if ((op == 0xC6u || op == 0xC7u)) {
            ZcModRmInfo m;
            uint32_t need = (op == 0xC7u) ? 4u : 1u;
            if (!zc_parse_modrm(p + pos, avail - pos, &m) || m.reg != 0u || pos + m.len + need > avail) return 0;
            va += pos + m.len + need; continue;
        }
        if (op == 0xFFu) {
            ZcModRmInfo m;
            if (zc_parse_modrm(p + pos, avail - pos, &m) && m.reg == 6u) {
                va += pos + m.len; continue; /* PUSH r/m32 preserves flags */
            }
            return 0;
        }
        if (op == 0x0Fu && pos < avail) {
            uint8_t op2 = p[pos++];
            if (op2 == 0xB6u || op2 == 0xB7u || op2 == 0xBEu || op2 == 0xBFu) {
                ZcModRmInfo m;
                if (!zc_parse_modrm(p + pos, avail - pos, &m)) return 0;
                va += pos + m.len; continue;
            }
            return 0;
        }
        /* x87 opcodes without EFLAGS reads/writes: D8, D9, DC, DD, DE */
        if (op == 0xD8u || op == 0xD9u || op == 0xDCu || op == 0xDDu || op == 0xDEu) {
            ZcModRmInfo m;
            if (!zc_parse_modrm(p + pos, avail - pos, &m)) return 0;
            va += pos + m.len; continue;
        }
        return 0;
    }
    return 0;
}

static void emit_tail_chain_va(A64Buf *b, uint32_t tgt_va, uint32_t total_insns, int check_stop) {
    if (tgt_va >= 0x7EFF0000u || total_insns == 0u || total_insns > 4095u) {
        emit_mov32(b, R_T0, tgt_va);
        emit_mov32(b, R_T1, total_insns);
        emit(b, em_ret());
        return;
    }

    emit_mov32(b, R_T0, tgt_va);
    uint32_t fix_bud = b->len; emit(b, 0); /* cbnz w12, idx_bud */
    emit(b, em_add_imm(1, R_ICNT, R_ICNT, total_insns, 0));

    emit(b, em_subs_reg(0, 31, R_T0, R_RET, 0));
    uint32_t fix_retva = b->len; emit(b, 0); /* b.eq idx_zero */

    uint32_t fix_stop = 0u;
    if (check_stop) {
        emit(b, em_ldr32_imm(R_T1, R_CPU, (uint32_t)offsetof(ZcCpu, stop_flag)));
        fix_stop = b->len; emit(b, 0); /* cbnz w1, idx_zero */
    }

    emit_mov32(b, R_T1, tgt_va >> 12);
    emit(b, em_ldr64_uxtw3(R_T2, R_PG, R_T1));
    uint32_t fix_pg = b->len; emit(b, 0); /* cbz x2, idx_zero */
    emit(b, em_ldr64_imm(R_T3, R_T2, (tgt_va & 0xFFFu) * 8u));
    uint32_t fix_fn = b->len; emit(b, 0); /* cbz x3, idx_zero */
    emit(b, em_br(R_T3));

    uint32_t idx_zero = b->len;
    b->w[fix_retva] = em_bcond_words(0 /* EQ */, (int32_t)(idx_zero - fix_retva));
    if (check_stop) b->w[fix_stop] = em_cbnz_words(0, R_T1, (int32_t)(idx_zero - fix_stop));
    b->w[fix_pg] = em_cbz_words(1, R_T2, (int32_t)(idx_zero - fix_pg));
    b->w[fix_fn] = em_cbz_words(1, R_T3, (int32_t)(idx_zero - fix_fn));
    emit(b, em_movz(0, R_T1, 0u, 0));
    emit(b, em_ret());

    uint32_t idx_bud = b->len;
    b->w[fix_bud] = em_cbnz_words(0, R_HBUD, (int32_t)(idx_bud - fix_bud));
    emit_mov32(b, R_T1, total_insns);
    emit(b, em_ret());
}

static void emit_cond_branch_chain(A64Buf *b, int cc, uint32_t taken_va, uint32_t fall_va,
                                   uint32_t total_insns, int check_stop_taken) {
    emit_eval_cc(b, R_T1, cc);
    uint32_t fix_nt = b->len; emit(b, 0); /* cbz w1, fall_path */
    emit_tail_chain_va(b, taken_va, total_insns, check_stop_taken);
    uint32_t idx_fall = b->len;
    b->w[fix_nt] = em_cbz_words(0, R_T1, (int32_t)(idx_fall - fix_nt));
    emit_tail_chain_va(b, fall_va, total_insns, 0);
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
    int chained = 0;
    uint32_t succ[2] = { 0u, 0u };
    uint8_t n_succ = 0u;

    while (!term && insn_cnt < ZC_AOT_MAX_BLOCK_INSNS && va < page_end && b.len + 128u < b.cap) {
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

        if (op == 0x90u || op == 0x9Bu) {
            handled = 1;
        } else if (op == 0x9Eu) {
            emit(&b, em_ubfm(0, R_T0, gpr_w(0), 8, 8));
            emit(&b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
            emit(&b, em_ubfm(0, R_T0, gpr_w(0), 10, 10));
            emit(&b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, pf)));
            emit(&b, em_ubfm(0, R_T0, gpr_w(0), 12, 12));
            emit(&b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, af)));
            emit(&b, em_ubfm(0, R_T0, gpr_w(0), 14, 14));
            emit(&b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, zf)));
            emit(&b, em_ubfm(0, R_T0, gpr_w(0), 15, 15));
            emit(&b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, sf)));
            handled = 1;
        } else if (op >= 0xD8u && op <= 0xDFu && zc_parse_modrm(p + pos, avail - pos, &m)) {
            if (emit_x87_arm64(&b, op, &m)) {
                pos += m.len;
                handled = 1;
            }
        } else if (op >= 0x40u && op <= 0x47u) {
            int r = op - 0x40u;
            int dead = zc_flags_dead_after(view, va + pos, page_end);
            int dst = dead ? gpr_w(r) : R_RES;
            emit_inc32_ex(&b, gpr_w(r), dst, dead);
            emit_mov_w(&b, gpr_w(r), dst);
            handled = 1;
        } else if (op >= 0x48u && op <= 0x4Fu) {
            int r = op - 0x48u;
            int dead = zc_flags_dead_after(view, va + pos, page_end);
            int dst = dead ? gpr_w(r) : R_RES;
            emit_dec32_ex(&b, gpr_w(r), dst, dead);
            emit_mov_w(&b, gpr_w(r), dst);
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
        } else if (op == 0x87u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if (m.mod == 3u) {
                emit_mov_w(&b, R_VAL, gpr_w(m.rm));
                emit_mov_w(&b, gpr_w(m.rm), gpr_w(m.reg));
                emit_mov_w(&b, gpr_w(m.reg), R_VAL);
            } else {
                emit_lea_ea(&b, R_EA, &m);
                emit(&b, em_add_uxtw(R_T2, R_MEM, R_EA, 0));
                emit(&b, em_ldaxr32(R_VAL, R_T2));
                emit(&b, em_stlxr32(R_T3, gpr_w(m.reg), R_T2));
                emit(&b, em_cbnz_words(0, R_T3, -2));
                emit_mov_w(&b, gpr_w(m.reg), R_VAL);
            }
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
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_rm8(&b, R_A, &m);
                emit_load_reg8(&b, R_B, m.reg);
                emit_alu8_ex(&b, row, R_A, R_B, R_RES, dead);
                if (row != 7) emit_store_rm8_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (knd == 1 && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_rm32(&b, R_A, &m);
                emit_alu32_ex(&b, row, R_A, gpr_w(m.reg), R_RES, dead);
                if (row != 7) emit_store_rm32_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (knd == 2 && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_reg8(&b, R_A, m.reg);
                emit_load_rm8(&b, R_B, &m);
                emit_alu8_ex(&b, row, R_A, R_B, R_RES, dead);
                if (row != 7) emit_store_reg8(&b, m.reg, R_RES);
                handled = 1;
            } else if (knd == 3 && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_rm32(&b, R_B, &m);
                int dst = (dead && row != 7 && row != 2 && row != 3) ? gpr_w(m.reg) : R_RES;
                emit_alu32_ex(&b, row, gpr_w(m.reg), R_B, dst, dead);
                if (row != 7) emit_mov_w(&b, gpr_w(m.reg), dst);
                handled = 1;
            } else if (knd == 4 && pos < avail) {
                uint8_t imm8 = p[pos++];
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_reg8(&b, R_A, 0);
                emit_mov32(&b, R_B, imm8);
                emit_alu8_ex(&b, row, R_A, R_B, R_RES, dead);
                if (row != 7) emit_store_reg8(&b, 0, R_RES);
                handled = 1;
            } else if (knd == 5 && pos + 4u <= avail) {
                uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_mov32(&b, R_B, imm);
                int dst = (dead && row != 7 && row != 2 && row != 3) ? gpr_w(0) : R_RES;
                emit_alu32_ex(&b, row, gpr_w(0), R_B, dst, dead);
                if (row != 7) emit_mov_w(&b, gpr_w(0), dst);
                handled = 1;
            }
        } else if (op == 0x80u && zc_parse_modrm(p + pos, avail - pos, &m) && pos + m.len < avail) {
            pos += m.len;
            uint8_t imm8 = p[pos++];
            int dead = zc_flags_dead_after(view, va + pos, page_end);
            emit_load_rm8(&b, R_A, &m);
            emit_mov32(&b, R_B, imm8);
            emit_alu8_ex(&b, m.reg, R_A, R_B, R_RES, dead);
            if (m.reg != 7u) emit_store_rm8_ea_cached(&b, &m, R_RES);
            handled = 1;
        } else if ((op == 0x81u || op == 0x83u) && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            uint32_t need = (op == 0x81u) ? 4u : 1u;
            if (pos + need <= avail) {
                uint32_t imm = (op == 0x81u) ? zc_emit_rd32(p, pos) : (uint32_t)(int32_t)(int8_t)p[pos];
                pos += need;
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_rm32(&b, R_A, &m);
                emit_mov32(&b, R_B, imm);
                int dst = (dead && m.mod == 3u && m.reg != 7u && m.reg != 2u && m.reg != 3u) ? gpr_w(m.rm) : R_RES;
                emit_alu32_ex(&b, m.reg, R_A, R_B, dst, dead);
                if (m.reg != 7u) emit_store_rm32_ea_cached(&b, &m, dst);
                handled = 1;
            }
        } else if (op == 0x84u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_rm8(&b, R_A, &m);
            emit_load_reg8(&b, R_B, m.reg);
            emit_alu8_ex(&b, 4, R_A, R_B, R_RES, 0);
            handled = 1;
        } else if (op == 0x85u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            emit_load_rm32(&b, R_A, &m);
            emit_alu32_ex(&b, 4, R_A, gpr_w(m.reg), R_RES, 0);
            handled = 1;
        } else if (op == 0xA8u && pos < avail) {
            uint8_t imm8 = p[pos++];
            emit_load_reg8(&b, R_A, 0);
            emit_mov32(&b, R_B, imm8);
            emit_alu8_ex(&b, 4, R_A, R_B, R_RES, 0);
            handled = 1;
        } else if (op == 0xA9u && pos + 4u <= avail) {
            uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
            emit_mov32(&b, R_B, imm);
            emit_alu32_ex(&b, 4, gpr_w(0), R_B, R_RES, 0);
            handled = 1;
        } else if (op == 0xF6u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if ((m.reg == 0u || m.reg == 1u) && pos < avail) {
                uint8_t imm8 = p[pos++];
                emit_load_rm8(&b, R_A, &m);
                emit_mov32(&b, R_B, imm8);
                emit_alu8_ex(&b, 4, R_A, R_B, R_RES, 0);
                handled = 1;
            } else if (m.reg == 2u) {
                emit_load_rm8(&b, R_VAL, &m);
                emit(&b, em_orn_reg(0, R_RES, 31, R_VAL));
                emit_store_rm8_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (m.reg == 3u) {
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_rm8(&b, R_B, &m);
                emit(&b, em_movz(0, R_A, 0u, 0));
                emit_alu8_ex(&b, 5, R_A, R_B, R_RES, dead);
                emit_store_rm8_ea_cached(&b, &m, R_RES);
                handled = 1;
            }
        } else if (op == 0xF7u && zc_parse_modrm(p + pos, avail - pos, &m)) {
            pos += m.len;
            if ((m.reg == 0u || m.reg == 1u) && pos + 4u <= avail) {
                uint32_t imm = zc_emit_rd32(p, pos); pos += 4u;
                emit_load_rm32(&b, R_A, &m);
                emit_mov32(&b, R_B, imm);
                emit_alu32_ex(&b, 4, R_A, R_B, R_RES, 0);
                handled = 1;
            } else if (m.reg == 2u) {
                emit_load_rm32(&b, R_VAL, &m);
                emit(&b, em_orn_reg(0, R_RES, 31, R_VAL));
                emit_store_rm32_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (m.reg == 3u) {
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_rm32(&b, R_B, &m);
                emit(&b, em_movz(0, R_A, 0u, 0));
                emit_alu32_ex(&b, 5, R_A, R_B, R_RES, dead);
                emit_store_rm32_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (m.reg == 4u) { /* MUL r/m32 */
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_rm32(&b, R_VAL, &m);
                emit(&b, em_umull(R_T3, gpr_w(0), R_VAL));
                emit_mov_w(&b, gpr_w(0), R_T3);
                emit(&b, em_ubfm(1, gpr_w(2), R_T3, 32, 63));
                if (!dead) {
                    emit(&b, em_subs_imm(0, 31, gpr_w(2), 0u, 0));
                    emit(&b, em_cset(0, R_T0, 1));
                    emit(&b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
                    emit(&b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
                }
                handled = 1;
            } else if (m.reg == 5u) { /* IMUL r/m32 */
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_rm32(&b, R_VAL, &m);
                emit(&b, em_smull(R_T3, gpr_w(0), R_VAL));
                emit_mov_w(&b, gpr_w(0), R_T3);
                emit(&b, em_ubfm(1, gpr_w(2), R_T3, 32, 63));
                if (!dead) {
                    emit(&b, em_sbfm(1, R_T1, R_T3, 0, 31));
                    emit(&b, em_subs_reg(1, 31, R_T3, R_T1, 0));
                    emit(&b, em_cset(0, R_T0, 1));
                    emit(&b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, cf)));
                    emit(&b, em_strb_imm(R_T0, R_CPU, (uint32_t)offsetof(ZcCpu, of)));
                }
                handled = 1;
            } else if (m.reg == 6u) { /* DIV r/m32 (64-bit unsigned EDX:EAX / r/m32) */
                emit_load_rm32(&b, R_VAL, &m);
                uint32_t fix_d0 = b.len; emit(&b, 0);
                emit(&b, em_ubfm(1, R_T3, gpr_w(0), 0, 31));
                emit(&b, em_orr_lsl32_x(R_T3, R_T3, gpr_w(2)));
                emit(&b, em_udiv(1, R_T0, R_T3, R_VAL));
                emit(&b, em_msub(1, R_T1, R_T0, R_VAL, R_T3));
                emit(&b, em_ubfm(1, gpr_w(0), R_T0, 0, 31));
                emit(&b, em_ubfm(1, gpr_w(2), R_T1, 0, 31));
                b.w[fix_d0] = em_cbz_words(0, R_VAL, (int32_t)(b.len - fix_d0));
                handled = 1;
            } else if (m.reg == 7u) { /* IDIV r/m32 (64-bit signed EDX:EAX / r/m32) */
                emit_load_rm32(&b, R_VAL, &m);
                uint32_t fix_d0 = b.len; emit(&b, 0);
                emit(&b, em_ubfm(1, R_T3, gpr_w(0), 0, 31));
                emit(&b, em_orr_lsl32_x(R_T3, R_T3, gpr_w(2)));
                emit(&b, em_sbfm(1, R_T2, R_VAL, 0, 31));
                emit(&b, em_sdiv(1, R_T0, R_T3, R_T2));
                emit(&b, em_msub(1, R_T1, R_T0, R_T2, R_T3));
                emit(&b, em_ubfm(1, gpr_w(0), R_T0, 0, 31));
                emit(&b, em_ubfm(1, gpr_w(2), R_T1, 0, 31));
                b.w[fix_d0] = em_cbz_words(0, R_VAL, (int32_t)(b.len - fix_d0));
                handled = 1;
            }
        } else if (op == 0xD3u && zc_parse_modrm(p + pos, avail - pos, &m) &&
                   (m.reg == 4u || m.reg == 5u || m.reg == 6u || m.reg == 7u)) {
            pos += m.len;
            int dead = zc_flags_dead_after(view, va + pos, page_end);
            emit_load_rm32(&b, R_A, &m);
            emit_shift_cl32_ex(&b, m.reg, R_A, R_RES, dead);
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
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_rm32(&b, R_A, &m);
                emit_shift_imm32_ex(&b, m.reg, R_A, cnt, R_RES, dead);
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
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_rm32(&b, R_A, &m);
                emit_inc32_ex(&b, R_A, R_RES, dead);
                emit_store_rm32_ea_cached(&b, &m, R_RES);
                handled = 1;
            } else if (m.reg == 1u) {
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                emit_load_rm32(&b, R_A, &m);
                emit_dec32_ex(&b, R_A, R_RES, dead);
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
            emit_tail_chain_va(&b, tgt, insn_cnt + 1u, tgt <= va);
            succ[n_succ++] = tgt;
            chained = 1; handled = 1; term = 1;
        } else if (op == 0xE9u && pos + 4u <= avail) {
            int32_t rel = (int32_t)zc_emit_rd32(p, pos); pos += 4u;
            uint32_t tgt = (uint32_t)((int32_t)(va + pos) + rel);
            emit_tail_chain_va(&b, tgt, insn_cnt + 1u, tgt <= va);
            succ[n_succ++] = tgt;
            chained = 1; handled = 1; term = 1;
        } else if (op == 0xE8u && pos + 4u <= avail) {
            int32_t rel = (int32_t)zc_emit_rd32(p, pos); pos += 4u;
            uint32_t next_va = va + pos;
            uint32_t tgt_va = (uint32_t)((int32_t)next_va + rel);
            emit_mov32(&b, R_VAL, next_va);
            emit_push32_reg(&b, R_VAL);
            emit_tail_chain_va(&b, tgt_va, insn_cnt + 1u, 1);
            succ[n_succ++] = tgt_va;
            succ[n_succ++] = next_va;
            chained = 1; handled = 1; term = 1;
        } else if (op >= 0x70u && op <= 0x7Fu && pos < avail) {
            int32_t rel = (int8_t)p[pos++];
            uint32_t fall_va = va + pos;
            uint32_t taken_va = (uint32_t)((int32_t)fall_va + rel);
            emit_cond_branch_chain(&b, op & 15, taken_va, fall_va, insn_cnt + 1u, taken_va <= va);
            succ[n_succ++] = taken_va;
            succ[n_succ++] = fall_va;
            chained = 1; handled = 1; term = 1;
        } else if (op == 0x0Fu && pos < avail) {
            uint8_t op2 = p[pos++];
            if (p_lock && op2 != 0xB1u) {
                if (out_info) out_info->unhandled_va = va;
                break;
            }
            if (op2 == 0xB1u && zc_parse_modrm(p + pos, avail - pos, &m)) {
                pos += m.len;
                int dead = zc_flags_dead_after(view, va + pos, page_end);
                if (m.mod == 3u) {
                    emit_mov_w(&b, R_VAL, gpr_w(m.rm));
                    emit_mov_w(&b, R_B, gpr_w(m.reg));
                    if (!dead) emit_alu32_ex(&b, 7, gpr_w(0), R_VAL, R_RES, 0);
                    emit(&b, em_subs_reg(0, 31, gpr_w(0), R_VAL, 0));
                    emit(&b, em_csel(0, gpr_w(0), gpr_w(0), R_VAL, 0));
                    emit(&b, em_csel(0, gpr_w(m.rm), R_B, R_VAL, 0));
                } else {
                    emit_lea_ea(&b, R_EA, &m);
                    emit(&b, em_add_uxtw(R_T2, R_MEM, R_EA, 0));
                    emit(&b, em_ldaxr32(R_VAL, R_T2));
                    emit(&b, em_subs_reg(0, R_RES, gpr_w(0), R_VAL, 0));
                    emit(&b, em_bcond_words(1, 3)); /* b.ne +3 -> skip stlxr+cbnz */
                    emit(&b, em_stlxr32(R_T3, gpr_w(m.reg), R_T2));
                    emit(&b, em_cbnz_words(0, R_T3, -4));
                    emit(&b, em_clrex());
                    if (!dead) emit_alu32_ex(&b, 7, gpr_w(0), R_VAL, R_RES, 0);
                    emit(&b, em_subs_reg(0, 31, gpr_w(0), R_VAL, 0));
                    emit(&b, em_csel(0, gpr_w(0), gpr_w(0), R_VAL, 0));
                }
                handled = 1;
            } else if (op2 >= 0x80u && op2 <= 0x8Fu && pos + 4u <= avail) {
                int32_t rel = (int32_t)zc_emit_rd32(p, pos); pos += 4u;
                uint32_t fall_va = va + pos;
                uint32_t taken_va = (uint32_t)((int32_t)fall_va + rel);
                emit_cond_branch_chain(&b, op2 & 15, taken_va, fall_va, insn_cnt + 1u, taken_va <= va);
                succ[n_succ++] = taken_va;
                succ[n_succ++] = fall_va;
                chained = 1; handled = 1; term = 1;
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
    if (!chained) {
        if (!term) {
            if (n_succ < 2u) succ[n_succ++] = va;
            emit_tail_chain_va(&b, va, insn_cnt, 0);
        } else {
            emit_mov32(&b, R_T1, insn_cnt);
            emit(&b, em_ret());
        }
    }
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
