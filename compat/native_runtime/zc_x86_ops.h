#ifndef ZC_X86_OPS_H
#define ZC_X86_OPS_H

#include "zc_native_cpu.h"
#include <math.h>
#include <stdint.h>

/* =========================================================================
 * Condition Code Evaluation (CC 0..15)
 * ========================================================================= */
static inline int zc_cc(const ZcCpu *c, int cc) {
    switch (cc & 15) {
        case 0:  return c->of;
        case 1:  return !c->of;
        case 2:  return c->cf;
        case 3:  return !c->cf;
        case 4:  return c->zf;
        case 5:  return !c->zf;
        case 6:  return c->cf | c->zf;
        case 7:  return !c->cf & !c->zf;
        case 8:  return c->sf;
        case 9:  return !c->sf;
        case 10: return c->pf;
        case 11: return !c->pf;
        case 12: return c->sf ^ c->of;
        case 13: return !(c->sf ^ c->of);
        case 14: return c->zf | (c->sf ^ c->of);
        case 15: return !c->zf & !(c->sf ^ c->of);
        default: return 0;
    }
}

/* =========================================================================
 * Integer ALU Helpers with Exact Flags
 * ========================================================================= */
static inline void zc_set_zsp8(ZcCpu *c, uint8_t r) {
    c->zf = (r == 0);
    c->sf = (r >> 7) & 1u;
    c->pf = zc_parity8(r);
}
static inline void zc_set_zsp16(ZcCpu *c, uint16_t r) {
    c->zf = (r == 0);
    c->sf = (r >> 15) & 1u;
    c->pf = zc_parity8((uint8_t)r);
}
static inline void zc_set_zsp32(ZcCpu *c, uint32_t r) {
    c->zf = (r == 0);
    c->sf = (r >> 31) & 1u;
    c->pf = zc_parity8((uint8_t)r);
}

static inline uint8_t zc_add8(ZcCpu *c, uint8_t a, uint8_t b) {
    uint16_t s = (uint16_t)a + (uint16_t)b;
    uint8_t r = (uint8_t)s;
    c->cf = (s >> 8) & 1u;
    c->of = ((~(a ^ b) & (a ^ r)) >> 7) & 1u;
    c->af = (((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp8(c, r);
    return r;
}
static inline uint16_t zc_add16(ZcCpu *c, uint16_t a, uint16_t b) {
    uint32_t s = (uint32_t)a + (uint32_t)b;
    uint16_t r = (uint16_t)s;
    c->cf = (s >> 16) & 1u;
    c->of = ((~(a ^ b) & (a ^ r)) >> 15) & 1u;
    c->af = (((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp16(c, r);
    return r;
}
static inline uint32_t zc_add32(ZcCpu *c, uint32_t a, uint32_t b) {
    uint64_t s = (uint64_t)a + (uint64_t)b;
    uint32_t r = (uint32_t)s;
    c->cf = (uint8_t)((s >> 32) & 1u);
    c->of = (uint8_t)(((~(a ^ b) & (a ^ r)) >> 31) & 1u);
    c->af = (uint8_t)(((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp32(c, r);
    return r;
}

static inline uint8_t zc_adc8(ZcCpu *c, uint8_t a, uint8_t b) {
    uint16_t ci = c->cf;
    uint16_t s = (uint16_t)a + (uint16_t)b + ci;
    uint8_t r = (uint8_t)s;
    c->cf = (s >> 8) & 1u;
    c->of = ((~(a ^ b) & (a ^ r)) >> 7) & 1u;
    c->af = (((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp8(c, r);
    return r;
}
static inline uint16_t zc_adc16(ZcCpu *c, uint16_t a, uint16_t b) {
    uint32_t ci = c->cf;
    uint32_t s = (uint32_t)a + (uint32_t)b + ci;
    uint16_t r = (uint16_t)s;
    c->cf = (s >> 16) & 1u;
    c->of = ((~(a ^ b) & (a ^ r)) >> 15) & 1u;
    c->af = (((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp16(c, r);
    return r;
}
static inline uint32_t zc_adc32(ZcCpu *c, uint32_t a, uint32_t b) {
    uint64_t ci = c->cf;
    uint64_t s = (uint64_t)a + (uint64_t)b + ci;
    uint32_t r = (uint32_t)s;
    c->cf = (uint8_t)((s >> 32) & 1u);
    c->of = (uint8_t)(((~(a ^ b) & (a ^ r)) >> 31) & 1u);
    c->af = (uint8_t)(((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp32(c, r);
    return r;
}

static inline uint8_t zc_sub8(ZcCpu *c, uint8_t a, uint8_t b) {
    uint8_t r = (uint8_t)(a - b);
    c->cf = (a < b);
    c->of = (((a ^ b) & (a ^ r)) >> 7) & 1u;
    c->af = (((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp8(c, r);
    return r;
}
static inline uint16_t zc_sub16(ZcCpu *c, uint16_t a, uint16_t b) {
    uint16_t r = (uint16_t)(a - b);
    c->cf = (a < b);
    c->of = (((a ^ b) & (a ^ r)) >> 15) & 1u;
    c->af = (((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp16(c, r);
    return r;
}
static inline uint32_t zc_sub32(ZcCpu *c, uint32_t a, uint32_t b) {
    uint32_t r = a - b;
    c->cf = (a < b);
    c->of = (uint8_t)((((a ^ b) & (a ^ r)) >> 31) & 1u);
    c->af = (uint8_t)(((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp32(c, r);
    return r;
}

static inline uint8_t zc_sbb8(ZcCpu *c, uint8_t a, uint8_t b) {
    uint16_t ci = c->cf;
    uint16_t s = (uint16_t)a - (uint16_t)b - ci;
    uint8_t r = (uint8_t)s;
    c->cf = ((uint16_t)a < (uint16_t)b + ci);
    c->of = (((a ^ b) & (a ^ r)) >> 7) & 1u;
    c->af = (((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp8(c, r);
    return r;
}
static inline uint16_t zc_sbb16(ZcCpu *c, uint16_t a, uint16_t b) {
    uint32_t ci = c->cf;
    uint32_t s = (uint32_t)a - (uint32_t)b - ci;
    uint16_t r = (uint16_t)s;
    c->cf = ((uint32_t)a < (uint32_t)b + ci);
    c->of = (((a ^ b) & (a ^ r)) >> 15) & 1u;
    c->af = (((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp16(c, r);
    return r;
}
static inline uint32_t zc_sbb32(ZcCpu *c, uint32_t a, uint32_t b) {
    uint64_t ci = c->cf;
    uint64_t s = (uint64_t)a - (uint64_t)b - ci;
    uint32_t r = (uint32_t)s;
    c->cf = ((uint64_t)a < (uint64_t)b + ci);
    c->of = (uint8_t)((((a ^ b) & (a ^ r)) >> 31) & 1u);
    c->af = (uint8_t)(((a ^ b ^ r) >> 4) & 1u);
    zc_set_zsp32(c, r);
    return r;
}

static inline uint8_t zc_inc8(ZcCpu *c, uint8_t a) {
    uint8_t r = (uint8_t)(a + 1u);
    c->of = (a == 0x7Fu);
    c->af = ((a & 0x0Fu) == 0x0Fu);
    zc_set_zsp8(c, r);
    return r;
}
static inline uint16_t zc_inc16(ZcCpu *c, uint16_t a) {
    uint16_t r = (uint16_t)(a + 1u);
    c->of = (a == 0x7FFFu);
    c->af = ((a & 0x0Fu) == 0x0Fu);
    zc_set_zsp16(c, r);
    return r;
}
static inline uint32_t zc_inc32(ZcCpu *c, uint32_t a) {
    uint32_t r = a + 1u;
    c->of = (a == 0x7FFFFFFFu);
    c->af = ((a & 0x0Fu) == 0x0Fu);
    zc_set_zsp32(c, r);
    return r;
}

static inline uint8_t zc_dec8(ZcCpu *c, uint8_t a) {
    uint8_t r = (uint8_t)(a - 1u);
    c->of = (a == 0x80u);
    c->af = ((a & 0x0Fu) == 0u);
    zc_set_zsp8(c, r);
    return r;
}
static inline uint16_t zc_dec16(ZcCpu *c, uint16_t a) {
    uint16_t r = (uint16_t)(a - 1u);
    c->of = (a == 0x8000u);
    c->af = ((a & 0x0Fu) == 0u);
    zc_set_zsp16(c, r);
    return r;
}
static inline uint32_t zc_dec32(ZcCpu *c, uint32_t a) {
    uint32_t r = a - 1u;
    c->of = (a == 0x80000000u);
    c->af = ((a & 0x0Fu) == 0u);
    zc_set_zsp32(c, r);
    return r;
}

static inline uint8_t  zc_and8(ZcCpu *c, uint8_t a, uint8_t b)   { uint8_t r = a & b;  c->cf=0; c->of=0; c->af=0; zc_set_zsp8(c,r); return r; }
static inline uint16_t zc_and16(ZcCpu *c, uint16_t a, uint16_t b){ uint16_t r = a & b; c->cf=0; c->of=0; c->af=0; zc_set_zsp16(c,r); return r; }
static inline uint32_t zc_and32(ZcCpu *c, uint32_t a, uint32_t b){ uint32_t r = a & b; c->cf=0; c->of=0; c->af=0; zc_set_zsp32(c,r); return r; }

static inline uint8_t  zc_or8(ZcCpu *c, uint8_t a, uint8_t b)    { uint8_t r = a | b;  c->cf=0; c->of=0; c->af=0; zc_set_zsp8(c,r); return r; }
static inline uint16_t zc_or16(ZcCpu *c, uint16_t a, uint16_t b) { uint16_t r = a | b; c->cf=0; c->of=0; c->af=0; zc_set_zsp16(c,r); return r; }
static inline uint32_t zc_or32(ZcCpu *c, uint32_t a, uint32_t b) { uint32_t r = a | b; c->cf=0; c->of=0; c->af=0; zc_set_zsp32(c,r); return r; }

static inline uint8_t  zc_xor8(ZcCpu *c, uint8_t a, uint8_t b)   { uint8_t r = a ^ b;  c->cf=0; c->of=0; c->af=0; zc_set_zsp8(c,r); return r; }
static inline uint16_t zc_xor16(ZcCpu *c, uint16_t a, uint16_t b){ uint16_t r = a ^ b; c->cf=0; c->of=0; c->af=0; zc_set_zsp16(c,r); return r; }
static inline uint32_t zc_xor32(ZcCpu *c, uint32_t a, uint32_t b){ uint32_t r = a ^ b; c->cf=0; c->of=0; c->af=0; zc_set_zsp32(c,r); return r; }

static inline uint8_t zc_shl8(ZcCpu *c, uint8_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    uint8_t r = (cnt < 8) ? (uint8_t)(a << cnt) : 0;
    c->cf = (cnt <= 8) ? (uint8_t)((a >> (8 - cnt)) & 1u) : 0;
    c->of = (uint8_t)(((r >> 7) & 1u) ^ c->cf);
    zc_set_zsp8(c, r); return r;
}
static inline uint16_t zc_shl16(ZcCpu *c, uint16_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    uint16_t r = (cnt < 16) ? (uint16_t)(a << cnt) : 0;
    c->cf = (cnt <= 16) ? (uint8_t)((a >> (16 - cnt)) & 1u) : 0;
    c->of = (uint8_t)(((r >> 15) & 1u) ^ c->cf);
    zc_set_zsp16(c, r); return r;
}
static inline uint32_t zc_shl32(ZcCpu *c, uint32_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    uint32_t r = a << cnt;
    c->cf = (uint8_t)((a >> (32 - cnt)) & 1u);
    c->of = (uint8_t)(((r >> 31) & 1u) ^ c->cf);
    zc_set_zsp32(c, r); return r;
}

static inline uint8_t zc_shr8(ZcCpu *c, uint8_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    c->cf = (cnt <= 8) ? (uint8_t)((a >> (cnt - 1)) & 1u) : 0;
    uint8_t r = (cnt < 8) ? (uint8_t)(a >> cnt) : 0;
    c->of = (a >> 7) & 1u;
    zc_set_zsp8(c, r); return r;
}
static inline uint16_t zc_shr16(ZcCpu *c, uint16_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    c->cf = (cnt <= 16) ? (uint8_t)((a >> (cnt - 1)) & 1u) : 0;
    uint16_t r = (cnt < 16) ? (uint16_t)(a >> cnt) : 0;
    c->of = (a >> 15) & 1u;
    zc_set_zsp16(c, r); return r;
}
static inline uint32_t zc_shr32(ZcCpu *c, uint32_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    c->cf = (uint8_t)((a >> (cnt - 1)) & 1u);
    uint32_t r = a >> cnt;
    c->of = (a >> 31) & 1u;
    zc_set_zsp32(c, r); return r;
}

static inline uint8_t zc_sar8(ZcCpu *c, uint8_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    int8_t sa = (int8_t)a;
    uint8_t r = (cnt < 8) ? (uint8_t)(sa >> cnt) : (uint8_t)(sa >> 7);
    c->cf = (cnt < 8) ? (uint8_t)((sa >> (cnt - 1)) & 1) : ((sa < 0) ? 1 : 0);
    c->of = 0; zc_set_zsp8(c, r); return r;
}
static inline uint16_t zc_sar16(ZcCpu *c, uint16_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    int16_t sa = (int16_t)a;
    uint16_t r = (cnt < 16) ? (uint16_t)(sa >> cnt) : (uint16_t)(sa >> 15);
    c->cf = (cnt < 16) ? (uint8_t)((sa >> (cnt - 1)) & 1) : ((sa < 0) ? 1 : 0);
    c->of = 0; zc_set_zsp16(c, r); return r;
}
static inline uint32_t zc_sar32(ZcCpu *c, uint32_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    int32_t sa = (int32_t)a;
    c->cf = (uint8_t)((sa >> (cnt - 1)) & 1);
    uint32_t r = (uint32_t)(sa >> cnt);
    c->of = 0; zc_set_zsp32(c, r); return r;
}

static inline uint8_t zc_rol8(ZcCpu *c, uint8_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    uint8_t s = cnt & 7u;
    uint8_t r = s ? (uint8_t)((a << s) | (a >> (8 - s))) : a;
    c->cf = r & 1u;
    c->of = (uint8_t)(((r >> 7) & 1u) ^ c->cf);
    return r;
}
static inline uint16_t zc_rol16(ZcCpu *c, uint16_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    uint8_t s = cnt & 15u;
    uint16_t r = s ? (uint16_t)((a << s) | (a >> (16 - s))) : a;
    c->cf = r & 1u;
    c->of = (uint8_t)(((r >> 15) & 1u) ^ c->cf);
    return r;
}
static inline uint32_t zc_rol32(ZcCpu *c, uint32_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    uint32_t r = (a << cnt) | (a >> (32 - cnt));
    c->cf = r & 1u;
    c->of = (uint8_t)(((r >> 31) & 1u) ^ c->cf);
    return r;
}

static inline uint8_t zc_ror8(ZcCpu *c, uint8_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    uint8_t s = cnt & 7u;
    uint8_t r = s ? (uint8_t)((a >> s) | (a << (8 - s))) : a;
    c->cf = (r >> 7) & 1u;
    c->of = (uint8_t)(((r >> 7) ^ (r >> 6)) & 1u);
    return r;
}
static inline uint16_t zc_ror16(ZcCpu *c, uint16_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    uint8_t s = cnt & 15u;
    uint16_t r = s ? (uint16_t)((a >> s) | (a << (16 - s))) : a;
    c->cf = (r >> 15) & 1u;
    c->of = (uint8_t)(((r >> 15) ^ (r >> 14)) & 1u);
    return r;
}
static inline uint32_t zc_ror32(ZcCpu *c, uint32_t a, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return a;
    uint32_t r = (a >> cnt) | (a << (32 - cnt));
    c->cf = (r >> 31) & 1u;
    c->of = (uint8_t)(((r >> 31) ^ (r >> 30)) & 1u);
    return r;
}

static inline uint32_t zc_rcl32(ZcCpu *c, uint32_t a, uint8_t cnt) {
    cnt &= 0x1Fu;
    for (uint8_t i = 0; i < cnt; ++i) {
        uint8_t ncf = (a >> 31) & 1u;
        a = (a << 1) | c->cf;
        c->cf = ncf;
    }
    if (cnt) c->of = (uint8_t)(((a >> 31) & 1u) ^ c->cf);
    return a;
}
static inline uint32_t zc_rcr32(ZcCpu *c, uint32_t a, uint8_t cnt) {
    cnt &= 0x1Fu;
    for (uint8_t i = 0; i < cnt; ++i) {
        uint8_t ncf = a & 1u;
        a = (a >> 1) | ((uint32_t)c->cf << 31);
        c->cf = ncf;
    }
    if (cnt) c->of = (uint8_t)(((a >> 31) ^ (a >> 30)) & 1u);
    return a;
}

static inline uint32_t zc_shld32(ZcCpu *c, uint32_t dst, uint32_t src, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return dst;
    c->cf = (uint8_t)((dst >> (32 - cnt)) & 1u);
    uint32_t r = (dst << cnt) | (src >> (32 - cnt));
    c->of = (uint8_t)(((r >> 31) ^ (dst >> 31)) & 1u);
    zc_set_zsp32(c, r); return r;
}
static inline uint32_t zc_shrd32(ZcCpu *c, uint32_t dst, uint32_t src, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return dst;
    c->cf = (uint8_t)((dst >> (cnt - 1)) & 1u);
    uint32_t r = (dst >> cnt) | (src << (32 - cnt));
    c->of = (uint8_t)(((r >> 31) ^ (dst >> 31)) & 1u);
    zc_set_zsp32(c, r); return r;
}
static inline uint16_t zc_shld16(ZcCpu *c, uint16_t dst, uint16_t src, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return dst;
    if (cnt >= 16) {
        c->cf = (cnt == 16) ? (dst & 1u) : ((src >> (32 - cnt)) & 1u);
        uint16_t r = (cnt == 16) ? src : (uint16_t)(src << (cnt - 16));
        zc_set_zsp16(c, r); return r;
    }
    c->cf = (uint8_t)((dst >> (16 - cnt)) & 1u);
    uint16_t r = (uint16_t)((dst << cnt) | (src >> (16 - cnt)));
    c->of = (uint8_t)(((r >> 15) ^ (dst >> 15)) & 1u);
    zc_set_zsp16(c, r); return r;
}
static inline uint16_t zc_shrd16(ZcCpu *c, uint16_t dst, uint16_t src, uint8_t cnt) {
    cnt &= 0x1Fu; if (!cnt) return dst;
    if (cnt >= 16) {
        c->cf = (cnt == 16) ? ((dst >> 15) & 1u) : ((src >> (cnt - 17)) & 1u);
        uint16_t r = (cnt == 16) ? src : (uint16_t)(src >> (cnt - 16));
        zc_set_zsp16(c, r); return r;
    }
    c->cf = (uint8_t)((dst >> (cnt - 1)) & 1u);
    uint16_t r = (uint16_t)((dst >> cnt) | (src << (16 - cnt)));
    c->of = (uint8_t)(((r >> 15) ^ (dst >> 15)) & 1u);
    zc_set_zsp16(c, r); return r;
}

static inline uint32_t zc_imul32(ZcCpu *c, int32_t a, int32_t b) {
    int64_t p = (int64_t)a * (int64_t)b;
    int32_t r = (int32_t)p;
    c->cf = c->of = (p != (int64_t)r);
    return (uint32_t)r;
}

static inline uint16_t zc_imul16(ZcCpu *c, int16_t a, int16_t b) {
    int32_t p = (int32_t)a * (int32_t)b;
    int16_t r = (int16_t)p;
    c->cf = c->of = (p != (int32_t)r);
    return (uint16_t)r;
}

static inline uint32_t zc_bswap32(uint32_t v) {
    return __builtin_bswap32(v);
}

static inline uint32_t zc_bsf32(ZcCpu *c, uint32_t src, uint32_t old_dst) {
    if (src == 0) { c->zf = 1; return old_dst; }
    c->zf = 0; return (uint32_t)__builtin_ctz(src);
}

static inline uint32_t zc_bsr32(ZcCpu *c, uint32_t src, uint32_t old_dst) {
    if (src == 0) { c->zf = 1; return old_dst; }
    c->zf = 0; return (uint32_t)(31 - __builtin_clz(src));
}

/* =========================================================================
 * x87 FPU Helpers
 * ========================================================================= */
#define ZC_ST(c, i) ((c)->st[((c)->fpu_top + (i)) & 7])

static inline void zc_fpu_push(ZcCpu *c, double v) {
    c->fpu_top = (c->fpu_top - 1) & 7;
    c->st[c->fpu_top] = v;
}

static inline double zc_fpu_pop(ZcCpu *c) {
    double v = c->st[c->fpu_top];
    c->fpu_top = (c->fpu_top + 1) & 7;
    return v;
}

static inline void zc_fpu_cmp_sw(ZcCpu *c, double a, double b) {
    c->fpu_sw &= (uint16_t)~0x4700u; /* Clear C0, C1, C2, C3 */
    if (isnan(a) || isnan(b)) {
        c->fpu_sw |= 0x4500u;
    } else if (a < b) {
        c->fpu_sw |= 0x0100u; /* C0 */
    } else if (a == b) {
        c->fpu_sw |= 0x4000u; /* C3 */
    }
}

static inline void zc_fpu_comi(ZcCpu *c, double a, double b) {
    c->of = 0; c->sf = 0; c->af = 0;
    if (isnan(a) || isnan(b)) {
        c->zf = 1; c->pf = 1; c->cf = 1;
    } else if (a < b) {
        c->zf = 0; c->pf = 0; c->cf = 1;
    } else if (a == b) {
        c->zf = 1; c->pf = 0; c->cf = 0;
    } else {
        c->zf = 0; c->pf = 0; c->cf = 0;
    }
}

static inline double zc_fpu_round_mode(const ZcCpu *c, double v) {
    switch ((c->fpu_cw >> 10) & 3) {
        case 0: return rint(v);
        case 1: return floor(v);
        case 2: return ceil(v);
        case 3: return trunc(v);
        default: return rint(v);
    }
}

static inline int32_t zc_fpu_to_i32(const ZcCpu *c, double v) {
    if (isnan(v) || v < -2147483648.0 || v >= 2147483648.0) return (int32_t)0x80000000u;
    return (int32_t)zc_fpu_round_mode(c, v);
}

static inline int16_t zc_fpu_to_i16(const ZcCpu *c, double v) {
    if (isnan(v) || v < -32768.0 || v >= 32768.0) return (int16_t)0x8000u;
    return (int16_t)zc_fpu_round_mode(c, v);
}

static inline int64_t zc_fpu_to_i64(const ZcCpu *c, double v) {
    if (isnan(v) || v < -9223372036854775808.0 || v >= 9223372036854775808.0) {
        return (int64_t)0x8000000000000000ULL;
    }
    return (int64_t)zc_fpu_round_mode(c, v);
}

static inline uint16_t zc_fpu_sw_with_top(const ZcCpu *c) {
    return (uint16_t)((c->fpu_sw & ~0x3800u) | (((uint16_t)(c->fpu_top & 7)) << 11));
}

static inline double zc_fpu_fxam(ZcCpu *c, double v) {
    c->fpu_sw &= (uint16_t)~0x4700u;
    if (signbit(v)) c->fpu_sw |= 0x0200u; /* C1 */
    if (isnan(v)) { c->fpu_sw |= 0x0100u; } /* NaN: C0 */
    else if (isinf(v)) { c->fpu_sw |= 0x0500u; } /* Inf: C2|C0 */
    else if (v == 0.0) { c->fpu_sw |= 0x4000u; } /* Zero: C3 */
    else { c->fpu_sw |= 0x0400u; } /* Normal: C2 */
    return v;
}

static inline double zc_fpu_fprem(ZcCpu *c, double st0, double st1, int ieee) {
    c->fpu_sw &= (uint16_t)~0x4700u;
    if (st1 == 0.0 || isnan(st0) || isnan(st1) || isinf(st0)) return NAN;
    double q = ieee ? nearbyint(st0 / st1) : trunc(st0 / st1);
    long long iq = (long long)q;
    if (iq & 1LL) c->fpu_sw |= 0x0200u; /* Q0 -> C1 */
    if (iq & 2LL) c->fpu_sw |= 0x4000u; /* Q1 -> C3 */
    if (iq & 4LL) c->fpu_sw |= 0x0100u; /* Q2 -> C0 */
    return st0 - q * st1;
}

/* =========================================================================
 * SSE2 Vector Helpers
 * ========================================================================= */
static inline void zc_sse_ucomisd(ZcCpu *c, double a, double b) {
    zc_fpu_comi(c, a, b);
}
static inline void zc_sse_ucomiss(ZcCpu *c, float a, float b) {
    zc_fpu_comi(c, (double)a, (double)b);
}
static inline double zc_sse_cmpsd(double a, double b, uint8_t imm) {
    int res = 0;
    switch (imm & 7) {
        case 0: res = (a == b); break;
        case 1: res = (a < b); break;
        case 2: res = (a <= b); break;
        case 3: res = (isnan(a) || isnan(b)); break;
        case 4: res = !(a == b); break;
        case 5: res = !(a < b); break;
        case 6: res = !(a <= b); break;
        case 7: res = (!isnan(a) && !isnan(b)); break;
    }
    uint64_t bits = res ? ~0ULL : 0ULL;
    double out;
    memcpy(&out, &bits, 8);
    return out;
}

#endif /* ZC_X86_OPS_H */
