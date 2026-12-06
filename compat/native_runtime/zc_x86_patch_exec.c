#include "zc_x86_patch_exec.h"
#include "zc_aot_loader.h"
#include "zc_x86_ops.h"
#include "../common/zc_platform.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define TAG "ZC_X86_EXEC"

#ifdef ZC_HOST_CLI
static uint64_t g_prof_aot_calls = 0;
static uint64_t g_prof_interp_insns = 0;
static uint64_t g_prof_self_yields = 0;
typedef struct { uint32_t tag; uint64_t cnt; } ZcProfBucket;
static ZcProfBucket g_prof_interp_bins[1024];
static ZcProfBucket g_prof_yield_bins[256];
static ZcProfBucket g_prof_aot_bins[2048];

static inline void prof_add(ZcProfBucket *bins, uint32_t mask, uint32_t key, uint64_t delta) {
    if (delta == 0) return;
    uint32_t idx = (key ^ (key >> 10)) & mask;
    for (uint32_t p = 0; p < 16u; ++p) {
        ZcProfBucket *b = &bins[(idx + p) & mask];
        uint32_t cur = __atomic_load_n(&b->tag, __ATOMIC_RELAXED);
        if (cur == key || cur == 0) {
            if (cur == 0) __atomic_store_n(&b->tag, key, __ATOMIC_RELAXED);
            __atomic_add_fetch(&b->cnt, delta, __ATOMIC_RELAXED);
            return;
        }
    }
}

static inline void prof_record(ZcProfBucket *bins, uint32_t mask, uint32_t key) {
    prof_add(bins, mask, key, 1ULL);
}

void zc_x86_dump_profile(void) {
    fprintf(stderr, "=== X86 EXEC PROFILE ===\n");
    fprintf(stderr, "  aot_calls=%llu interp_insns=%llu self_yields=%llu\n",
            (unsigned long long)g_prof_aot_calls,
            (unsigned long long)g_prof_interp_insns,
            (unsigned long long)g_prof_self_yields);
    fprintf(stderr, "  Top 15 AOT entry VAs (self+children insns):\n");
    for (int top = 0; top < 15; ++top) {
        int best = -1;
        for (int i = 0; i < 2048; ++i) {
            if (g_prof_aot_bins[i].cnt &&
                (best < 0 || g_prof_aot_bins[i].cnt > g_prof_aot_bins[best].cnt)) {
                best = i;
            }
        }
        if (best < 0) break;
        fprintf(stderr, "    0x%08x : %llu\n",
                g_prof_aot_bins[best].tag,
                (unsigned long long)g_prof_aot_bins[best].cnt);
        g_prof_aot_bins[best].cnt = 0;
    }
    /* Top 16 interpreted 64-byte regions */
    fprintf(stderr, "  Top interpreted 64B VA blocks:\n");
    for (int top = 0; top < 16; ++top) {
        int best = -1;
        for (int i = 0; i < 1024; ++i) {
            if (g_prof_interp_bins[i].cnt &&
                (best < 0 || g_prof_interp_bins[i].cnt > g_prof_interp_bins[best].cnt)) {
                best = i;
            }
        }
        if (best < 0) break;
        fprintf(stderr, "    0x%08x : %llu\n",
                g_prof_interp_bins[best].tag,
                (unsigned long long)g_prof_interp_bins[best].cnt);
        g_prof_interp_bins[best].cnt = 0;
    }
    fprintf(stderr, "  Top self-yield VAs:\n");
    for (int top = 0; top < 8; ++top) {
        int best = -1;
        for (int i = 0; i < 256; ++i) {
            if (g_prof_yield_bins[i].cnt &&
                (best < 0 || g_prof_yield_bins[i].cnt > g_prof_yield_bins[best].cnt)) {
                best = i;
            }
        }
        if (best < 0) break;
        fprintf(stderr, "    0x%08x : %llu\n",
                g_prof_yield_bins[best].tag,
                (unsigned long long)g_prof_yield_bins[best].cnt);
        g_prof_yield_bins[best].cnt = 0;
    }
}
#endif

/* Win32 stub entry declared in zc_win32_native.c */
extern int zc_win32_native_handle_stub(ZcWin32Native *shim, ZcCpu *cpu, uint32_t stub_va);

static inline uint32_t get_reg32(const ZcCpu *c, int r) {
    switch (r & 7) {
        case 0: return c->eax;
        case 1: return c->ecx;
        case 2: return c->edx;
        case 3: return c->ebx;
        case 4: return c->esp;
        case 5: return c->ebp;
        case 6: return c->esi;
        case 7: return c->edi;
        default: return 0;
    }
}

static inline void set_reg32(ZcCpu *c, int r, uint32_t v) {
    switch (r & 7) {
        case 0: c->eax = v; break;
        case 1: c->ecx = v; break;
        case 2: c->edx = v; break;
        case 3: c->ebx = v; break;
        case 4: c->esp = v; break;
        case 5: c->ebp = v; break;
        case 6: c->esi = v; break;
        case 7: c->edi = v; break;
    }
}

static inline uint16_t get_reg16(const ZcCpu *c, int r) {
    return (uint16_t)(get_reg32(c, r) & 0xFFFFu);
}

static inline void set_reg16(ZcCpu *c, int r, uint16_t v) {
    set_reg32(c, r, (get_reg32(c, r) & 0xFFFF0000u) | (uint32_t)v);
}

static inline uint8_t get_reg8(const ZcCpu *c, int r) {
    switch (r & 7) {
        case 0: return (uint8_t)(c->eax & 0xFFu);
        case 1: return (uint8_t)(c->ecx & 0xFFu);
        case 2: return (uint8_t)(c->edx & 0xFFu);
        case 3: return (uint8_t)(c->ebx & 0xFFu);
        case 4: return (uint8_t)((c->eax >> 8) & 0xFFu);
        case 5: return (uint8_t)((c->ecx >> 8) & 0xFFu);
        case 6: return (uint8_t)((c->edx >> 8) & 0xFFu);
        case 7: return (uint8_t)((c->ebx >> 8) & 0xFFu);
        default: return 0;
    }
}

static inline void set_reg8(ZcCpu *c, int r, uint8_t v) {
    switch (r & 7) {
        case 0: c->eax = (c->eax & 0xFFFFFF00u) | v; break;
        case 1: c->ecx = (c->ecx & 0xFFFFFF00u) | v; break;
        case 2: c->edx = (c->edx & 0xFFFFFF00u) | v; break;
        case 3: c->ebx = (c->ebx & 0xFFFFFF00u) | v; break;
        case 4: c->eax = (c->eax & 0xFFFF00FFu) | ((uint32_t)v << 8); break;
        case 5: c->ecx = (c->ecx & 0xFFFF00FFu) | ((uint32_t)v << 8); break;
        case 6: c->edx = (c->edx & 0xFFFF00FFu) | ((uint32_t)v << 8); break;
        case 7: c->ebx = (c->ebx & 0xFFFF00FFu) | ((uint32_t)v << 8); break;
    }
}

typedef struct ModRM {
    uint8_t mod;
    uint8_t reg;
    uint8_t rm;
    uint32_t ea;
    int is_mem;
} ModRM;

static ModRM decode_modrm(ZcCpu *c, const uint8_t *p, uint32_t *len, uint32_t seg_base) {
    ModRM m = {0};
    uint8_t b = p[(*len)++];
    m.mod = (b >> 6) & 3u;
    m.reg = (b >> 3) & 7u;
    m.rm  = b & 7u;

    if (m.mod == 3u) {
        m.is_mem = 0;
        return m;
    }
    m.is_mem = 1;
    uint32_t addr = 0;
    if (m.rm == 4u) {
        uint8_t sib = p[(*len)++];
        uint8_t scale = (sib >> 6) & 3u;
        uint8_t idx   = (sib >> 3) & 7u;
        uint8_t base  = sib & 7u;
        if (base == 5u && m.mod == 0u) {
            addr = zc_rd32(p, *len);
            *len += 4u;
        } else {
            addr = get_reg32(c, base);
        }
        if (idx != 4u) {
            addr += get_reg32(c, idx) << scale;
        }
    } else if (m.rm == 5u && m.mod == 0u) {
        addr = zc_rd32(p, *len);
        *len += 4u;
    } else {
        addr = get_reg32(c, m.rm);
    }

    if (m.mod == 1u) {
        addr += (uint32_t)(int32_t)(int8_t)p[(*len)++];
    } else if (m.mod == 2u) {
        addr += zc_rd32(p, *len);
        *len += 4u;
    }
    m.ea = addr + seg_base;
    return m;
}

static inline uint32_t rd_rm32(const ZcCpu *c, const ModRM *m) {
    return m->is_mem ? zc_rd32(c->mem, m->ea) : get_reg32(c, m->rm);
}
static inline void wr_rm32(ZcCpu *c, const ModRM *m, uint32_t v) {
    if (m->is_mem) zc_wr32(c->mem, m->ea, v); else set_reg32(c, m->rm, v);
}
static inline uint16_t rd_rm16(const ZcCpu *c, const ModRM *m) {
    return m->is_mem ? zc_rd16(c->mem, m->ea) : get_reg16(c, m->rm);
}
static inline void wr_rm16(ZcCpu *c, const ModRM *m, uint16_t v) {
    if (m->is_mem) zc_wr16(c->mem, m->ea, v); else set_reg16(c, m->rm, v);
}
static inline uint8_t rd_rm8(const ZcCpu *c, const ModRM *m) {
    return m->is_mem ? zc_rd8(c->mem, m->ea) : get_reg8(c, m->rm);
}
static inline void wr_rm8(ZcCpu *c, const ModRM *m, uint8_t v) {
    if (m->is_mem) zc_wr8(c->mem, m->ea, v); else set_reg8(c, m->rm, v);
}

static inline uint32_t alu_op32(ZcCpu *c, int op, uint32_t dst, uint32_t src) {
    switch (op & 7) {
        case 0: return zc_add32(c, dst, src);
        case 1: return zc_or32(c, dst, src);
        case 2: return zc_adc32(c, dst, src);
        case 3: return zc_sbb32(c, dst, src);
        case 4: return zc_and32(c, dst, src);
        case 5: return zc_sub32(c, dst, src);
        case 6: return zc_xor32(c, dst, src);
        case 7: zc_sub32(c, dst, src); return dst;
        default: return dst;
    }
}
static inline uint16_t alu_op16(ZcCpu *c, int op, uint16_t dst, uint16_t src) {
    switch (op & 7) {
        case 0: return zc_add16(c, dst, src);
        case 1: return zc_or16(c, dst, src);
        case 2: return zc_adc16(c, dst, src);
        case 3: return zc_sbb16(c, dst, src);
        case 4: return zc_and16(c, dst, src);
        case 5: return zc_sub16(c, dst, src);
        case 6: return zc_xor16(c, dst, src);
        case 7: zc_sub16(c, dst, src); return dst;
        default: return dst;
    }
}
static inline uint8_t alu_op8(ZcCpu *c, int op, uint8_t dst, uint8_t src) {
    switch (op & 7) {
        case 0: return zc_add8(c, dst, src);
        case 1: return zc_or8(c, dst, src);
        case 2: return zc_adc8(c, dst, src);
        case 3: return zc_sbb8(c, dst, src);
        case 4: return zc_and8(c, dst, src);
        case 5: return zc_sub8(c, dst, src);
        case 6: return zc_xor8(c, dst, src);
        case 7: zc_sub8(c, dst, src); return dst;
        default: return dst;
    }
}

static inline uint32_t shift_op32(ZcCpu *c, int op, uint32_t dst, uint8_t cnt) {
    switch (op & 7) {
        case 0: return zc_rol32(c, dst, cnt);
        case 1: return zc_ror32(c, dst, cnt);
        case 2: return zc_rcl32(c, dst, cnt);
        case 3: return zc_rcr32(c, dst, cnt);
        case 4:
        case 6: return zc_shl32(c, dst, cnt);
        case 5: return zc_shr32(c, dst, cnt);
        case 7: return zc_sar32(c, dst, cnt);
        default: return dst;
    }
}
static inline uint16_t shift_op16(ZcCpu *c, int op, uint16_t dst, uint8_t cnt) {
    switch (op & 7) {
        case 0: return zc_rol16(c, dst, cnt);
        case 1: return zc_ror16(c, dst, cnt);
        case 4:
        case 6: return zc_shl16(c, dst, cnt);
        case 5: return zc_shr16(c, dst, cnt);
        case 7: return zc_sar16(c, dst, cnt);
        default: return dst;
    }
}
static inline uint8_t shift_op8(ZcCpu *c, int op, uint8_t dst, uint8_t cnt) {
    switch (op & 7) {
        case 0: return zc_rol8(c, dst, cnt);
        case 1: return zc_ror8(c, dst, cnt);
        case 4:
        case 6: return zc_shl8(c, dst, cnt);
        case 5: return zc_shr8(c, dst, cnt);
        case 7: return zc_sar8(c, dst, cnt);
        default: return dst;
    }
}

/* 80-bit extended precision float <-> IEEE-754 double */
static double rd_f80(const uint8_t *p, uint32_t va) {
    uint64_t mant = zc_rd64(p, va);
    uint16_t se   = zc_rd16(p, va + 8u);
    int sign = (se >> 15) & 1;
    int exp  = se & 0x7FFFu;
    if (exp == 0 && mant == 0) return sign ? -0.0 : 0.0;
    if (exp == 0x7FFFu) {
        return (mant & 0x7FFFFFFFFFFFFFFFULL) ? NAN : (sign ? -INFINITY : INFINITY);
    }
    int unbiased = (exp == 0) ? (1 - 16383) : (exp - 16383);
    double m = (double)mant / (double)(1ULL << 63);
    double v = ldexp(m, unbiased);
    return sign ? -v : v;
}

static void wr_f80(uint8_t *p, uint32_t va, double v) {
    uint64_t mant = 0;
    uint16_t se = 0;
    if (v != 0.0) {
        int sign = signbit(v) ? 1 : 0;
        double av = fabs(v);
        if (isnan(av)) { se = 0x7FFFu; mant = 0xC000000000000000ULL; }
        else if (isinf(av)) { se = (uint16_t)((sign << 15) | 0x7FFFu); mant = 0x8000000000000000ULL; }
        else {
            int e = 0;
            double f = frexp(av, &e); /* f in [0.5, 1.0) -> av = f * 2^e */
            mant = (uint64_t)((f * 2.0) * 9223372036854775808.0);
            int exp15 = (e - 1) + 16383;
            if (exp15 <= 0) { exp15 = 0; mant = 0; }
            else if (exp15 >= 0x7FFF) { exp15 = 0x7FFF; mant = 0x8000000000000000ULL; }
            se = (uint16_t)((sign << 15) | (exp15 & 0x7FFF));
        }
    }
    zc_wr64(p, va, mant);
    zc_wr16(p, va + 8u, se);
}

static int exec_x87(ZcCpu *c, uint8_t esc, const ModRM *m) {
    /* m->mod == 3 -> register form; m->mod < 3 -> memory form */
    uint8_t op = esc & 7u;
    uint8_t r = m->reg;
    uint8_t idx = m->rm;

    if (m->is_mem) {
        switch (op) {
            case 0: { /* D8 mem: float32 op with ST(0) */
                double v = (double)zc_rdf32(c->mem, m->ea);
                switch (r) {
                    case 0: ZC_ST(c, 0) += v; break;
                    case 1: ZC_ST(c, 0) *= v; break;
                    case 2: zc_fpu_cmp_sw(c, ZC_ST(c, 0), v); break;
                    case 3: zc_fpu_cmp_sw(c, ZC_ST(c, 0), v); zc_fpu_pop(c); break;
                    case 4: ZC_ST(c, 0) -= v; break;
                    case 5: ZC_ST(c, 0) = v - ZC_ST(c, 0); break;
                    case 6: ZC_ST(c, 0) /= v; break;
                    case 7: ZC_ST(c, 0) = v / ZC_ST(c, 0); break;
                }
                return 0;
            }
            case 1: { /* D9 mem */
                switch (r) {
                    case 0: zc_fpu_push(c, (double)zc_rdf32(c->mem, m->ea)); return 0;
                    case 2: zc_wrf32(c->mem, m->ea, (float)ZC_ST(c, 0)); return 0;
                    case 3: zc_wrf32(c->mem, m->ea, (float)zc_fpu_pop(c)); return 0;
                    case 4: { /* FLDENV 28 bytes */
                        c->fpu_cw = zc_rd16(c->mem, m->ea + 0);
                        c->fpu_sw = zc_rd16(c->mem, m->ea + 4);
                        c->fpu_top = (c->fpu_sw >> 11) & 7;
                        return 0;
                    }
                    case 5: c->fpu_cw = zc_rd16(c->mem, m->ea); return 0;
                    case 6: { /* FNSTENV 28 bytes */
                        uint16_t sw = zc_fpu_sw_with_top(c);
                        zc_wr32(c->mem, m->ea + 0, c->fpu_cw);
                        zc_wr32(c->mem, m->ea + 4, sw);
                        zc_wr32(c->mem, m->ea + 8, 0xFFFFu);
                        return 0;
                    }
                    case 7: zc_wr16(c->mem, m->ea, c->fpu_cw); return 0;
                    default: return -1;
                }
            }
            case 2: { /* DA mem: int32 op */
                double v = (double)(int32_t)zc_rd32(c->mem, m->ea);
                switch (r) {
                    case 0: ZC_ST(c, 0) += v; break;
                    case 1: ZC_ST(c, 0) *= v; break;
                    case 2: zc_fpu_cmp_sw(c, ZC_ST(c, 0), v); break;
                    case 3: zc_fpu_cmp_sw(c, ZC_ST(c, 0), v); zc_fpu_pop(c); break;
                    case 4: ZC_ST(c, 0) -= v; break;
                    case 5: ZC_ST(c, 0) = v - ZC_ST(c, 0); break;
                    case 6: ZC_ST(c, 0) /= v; break;
                    case 7: ZC_ST(c, 0) = v / ZC_ST(c, 0); break;
                }
                return 0;
            }
            case 3: { /* DB mem */
                switch (r) {
                    case 0: zc_fpu_push(c, (double)(int32_t)zc_rd32(c->mem, m->ea)); return 0;
                    case 1: zc_wr32(c->mem, m->ea, (uint32_t)(int32_t)trunc(zc_fpu_pop(c))); return 0; /* FISTTP */
                    case 2: zc_wr32(c->mem, m->ea, (uint32_t)zc_fpu_to_i32(c, ZC_ST(c, 0))); return 0;
                    case 3: zc_wr32(c->mem, m->ea, (uint32_t)zc_fpu_to_i32(c, zc_fpu_pop(c))); return 0;
                    case 5: zc_fpu_push(c, rd_f80(c->mem, m->ea)); return 0;
                    case 7: wr_f80(c->mem, m->ea, zc_fpu_pop(c)); return 0;
                    default: return -1;
                }
            }
            case 4: { /* DC mem: float64 op */
                double v = zc_rdf64(c->mem, m->ea);
                switch (r) {
                    case 0: ZC_ST(c, 0) += v; break;
                    case 1: ZC_ST(c, 0) *= v; break;
                    case 2: zc_fpu_cmp_sw(c, ZC_ST(c, 0), v); break;
                    case 3: zc_fpu_cmp_sw(c, ZC_ST(c, 0), v); zc_fpu_pop(c); break;
                    case 4: ZC_ST(c, 0) -= v; break;
                    case 5: ZC_ST(c, 0) = v - ZC_ST(c, 0); break;
                    case 6: ZC_ST(c, 0) /= v; break;
                    case 7: ZC_ST(c, 0) = v / ZC_ST(c, 0); break;
                }
                return 0;
            }
            case 5: { /* DD mem */
                switch (r) {
                    case 0: zc_fpu_push(c, zc_rdf64(c->mem, m->ea)); return 0;
                    case 2: zc_wrf64(c->mem, m->ea, ZC_ST(c, 0)); return 0;
                    case 3: zc_wrf64(c->mem, m->ea, zc_fpu_pop(c)); return 0;
                    case 4: { /* FRSTOR */
                        c->fpu_cw = zc_rd16(c->mem, m->ea + 0);
                        c->fpu_sw = zc_rd16(c->mem, m->ea + 4);
                        c->fpu_top = (c->fpu_sw >> 11) & 7;
                        for (int k = 0; k < 8; ++k) {
                            ZC_ST(c, k) = rd_f80(c->mem, m->ea + 28u + (uint32_t)k * 10u);
                        }
                        return 0;
                    }
                    case 6: { /* FNSAVE */
                        uint16_t sw = zc_fpu_sw_with_top(c);
                        zc_wr32(c->mem, m->ea + 0, c->fpu_cw);
                        zc_wr32(c->mem, m->ea + 4, sw);
                        zc_wr32(c->mem, m->ea + 8, 0xFFFFu);
                        for (int k = 0; k < 8; ++k) {
                            wr_f80(c->mem, m->ea + 28u + (uint32_t)k * 10u, ZC_ST(c, k));
                        }
                        c->fpu_cw = 0x037Fu; c->fpu_sw = 0; c->fpu_top = 0;
                        return 0;
                    }
                    case 7: zc_wr16(c->mem, m->ea, zc_fpu_sw_with_top(c)); return 0;
                    default: return -1;
                }
            }
            case 6: { /* DE mem: int16 op */
                double v = (double)(int16_t)zc_rd16(c->mem, m->ea);
                switch (r) {
                    case 0: ZC_ST(c, 0) += v; break;
                    case 1: ZC_ST(c, 0) *= v; break;
                    case 2: zc_fpu_cmp_sw(c, ZC_ST(c, 0), v); break;
                    case 3: zc_fpu_cmp_sw(c, ZC_ST(c, 0), v); zc_fpu_pop(c); break;
                    case 4: ZC_ST(c, 0) -= v; break;
                    case 5: ZC_ST(c, 0) = v - ZC_ST(c, 0); break;
                    case 6: ZC_ST(c, 0) /= v; break;
                    case 7: ZC_ST(c, 0) = v / ZC_ST(c, 0); break;
                }
                return 0;
            }
            case 7: { /* DF mem */
                switch (r) {
                    case 0: zc_fpu_push(c, (double)(int16_t)zc_rd16(c->mem, m->ea)); return 0;
                    case 2: zc_wr16(c->mem, m->ea, (uint16_t)zc_fpu_to_i16(c, ZC_ST(c, 0))); return 0;
                    case 3: zc_wr16(c->mem, m->ea, (uint16_t)zc_fpu_to_i16(c, zc_fpu_pop(c))); return 0;
                    case 5: zc_fpu_push(c, (double)(int64_t)zc_rd64(c->mem, m->ea)); return 0;
                    case 7: zc_wr64(c->mem, m->ea, (uint64_t)zc_fpu_to_i64(c, zc_fpu_pop(c))); return 0;
                    default: return -1;
                }
            }
        }
        return -1;
    }

    /* Register forms (mod == 3) */
    uint8_t modrm_b = (uint8_t)(0xC0u | (r << 3) | idx);
    switch (op) {
        case 0: /* D8 reg */
            switch (r) {
                case 0: ZC_ST(c, 0) += ZC_ST(c, idx); return 0;
                case 1: ZC_ST(c, 0) *= ZC_ST(c, idx); return 0;
                case 2: zc_fpu_cmp_sw(c, ZC_ST(c, 0), ZC_ST(c, idx)); return 0;
                case 3: zc_fpu_cmp_sw(c, ZC_ST(c, 0), ZC_ST(c, idx)); zc_fpu_pop(c); return 0;
                case 4: ZC_ST(c, 0) -= ZC_ST(c, idx); return 0;
                case 5: ZC_ST(c, 0) = ZC_ST(c, idx) - ZC_ST(c, 0); return 0;
                case 6: ZC_ST(c, 0) /= ZC_ST(c, idx); return 0;
                case 7: ZC_ST(c, 0) = ZC_ST(c, idx) / ZC_ST(c, 0); return 0;
            }
            break;
        case 1: /* D9 reg */
            if (r == 0) { zc_fpu_push(c, ZC_ST(c, idx)); return 0; }
            if (r == 1) {
                double t = ZC_ST(c, 0);
                ZC_ST(c, 0) = ZC_ST(c, idx);
                ZC_ST(c, idx) = t;
                return 0;
            }
            if (modrm_b == 0xD0u) return 0; /* FNOP */
            switch (modrm_b) {
                case 0xE0: ZC_ST(c, 0) = -ZC_ST(c, 0); return 0; /* FCHS */
                case 0xE1: ZC_ST(c, 0) = fabs(ZC_ST(c, 0)); return 0; /* FABS */
                case 0xE4: zc_fpu_cmp_sw(c, ZC_ST(c, 0), 0.0); return 0; /* FTST */
                case 0xE5: zc_fpu_fxam(c, ZC_ST(c, 0)); return 0; /* FXAM */
                case 0xE8: zc_fpu_push(c, 1.0); return 0; /* FLD1 */
                case 0xE9: zc_fpu_push(c, log2(10.0)); return 0; /* FLDL2T */
                case 0xEA: zc_fpu_push(c, M_LOG2E); return 0; /* FLDL2E */
                case 0xEB: zc_fpu_push(c, M_PI); return 0; /* FLDPI */
                case 0xEC: zc_fpu_push(c, log10(2.0)); return 0; /* FLDLG2 */
                case 0xED: zc_fpu_push(c, M_LN2); return 0; /* FLDLN2 */
                case 0xEE: zc_fpu_push(c, 0.0); return 0; /* FLDZ */
                case 0xF0: ZC_ST(c, 0) = exp2(ZC_ST(c, 0)) - 1.0; return 0; /* F2XM1 */
                case 0xF1: { double x = zc_fpu_pop(c); ZC_ST(c, 0) *= log2(x); return 0; } /* FYL2X */
                case 0xF2: ZC_ST(c, 0) = tan(ZC_ST(c, 0)); zc_fpu_push(c, 1.0); return 0; /* FPTAN */
                case 0xF3: { double x = zc_fpu_pop(c); ZC_ST(c, 0) = atan2(ZC_ST(c, 0), x); return 0; } /* FPATAN */
                case 0xF4: { /* FXTRACT */
                    int e = 0; double m0 = frexp(ZC_ST(c, 0), &e);
                    ZC_ST(c, 0) = (double)(e - 1); zc_fpu_push(c, m0 * 2.0); return 0;
                }
                case 0xF5: ZC_ST(c, 0) = zc_fpu_fprem(c, ZC_ST(c, 0), ZC_ST(c, 1), 1); return 0; /* FPREM1 */
                case 0xF6: c->fpu_top = (c->fpu_top - 1) & 7; return 0; /* FDECSTP */
                case 0xF7: c->fpu_top = (c->fpu_top + 1) & 7; return 0; /* FINCSTP */
                case 0xF8: ZC_ST(c, 0) = zc_fpu_fprem(c, ZC_ST(c, 0), ZC_ST(c, 1), 0); return 0; /* FPREM */
                case 0xF9: { double x = zc_fpu_pop(c); ZC_ST(c, 0) *= log2(x + 1.0); return 0; } /* FYL2XP1 */
                case 0xFA: ZC_ST(c, 0) = sqrt(ZC_ST(c, 0)); return 0; /* FSQRT */
                case 0xFB: { double a = ZC_ST(c, 0); ZC_ST(c, 0) = sin(a); zc_fpu_push(c, cos(a)); return 0; } /* FSINCOS */
                case 0xFC: ZC_ST(c, 0) = zc_fpu_round_mode(c, ZC_ST(c, 0)); return 0; /* FRNDINT */
                case 0xFD: ZC_ST(c, 0) = ldexp(ZC_ST(c, 0), (int)trunc(ZC_ST(c, 1))); return 0; /* FSCALE */
                case 0xFE: ZC_ST(c, 0) = sin(ZC_ST(c, 0)); return 0; /* FSIN */
                case 0xFF: ZC_ST(c, 0) = cos(ZC_ST(c, 0)); return 0; /* FCOS */
            }
            break;
        case 2: /* DA reg: FCMOV + FUCOMPP */
            switch (r) {
                case 0: if (c->cf) ZC_ST(c, 0) = ZC_ST(c, idx); return 0;
                case 1: if (c->zf) ZC_ST(c, 0) = ZC_ST(c, idx); return 0;
                case 2: if (c->cf || c->zf) ZC_ST(c, 0) = ZC_ST(c, idx); return 0;
                case 3: if (c->pf) ZC_ST(c, 0) = ZC_ST(c, idx); return 0;
                case 5: if (idx == 1) { zc_fpu_cmp_sw(c, ZC_ST(c, 0), ZC_ST(c, 1)); zc_fpu_pop(c); zc_fpu_pop(c); return 0; } break;
            }
            break;
        case 3: /* DB reg */
            switch (r) {
                case 0: if (!c->cf) ZC_ST(c, 0) = ZC_ST(c, idx); return 0;
                case 1: if (!c->zf) ZC_ST(c, 0) = ZC_ST(c, idx); return 0;
                case 2: if (!c->cf && !c->zf) ZC_ST(c, 0) = ZC_ST(c, idx); return 0;
                case 3: if (!c->pf) ZC_ST(c, 0) = ZC_ST(c, idx); return 0;
                case 4:
                    if (modrm_b == 0xE2u) { c->fpu_sw &= (uint16_t)~0x80FFu; return 0; } /* FNCLEX */
                    if (modrm_b == 0xE3u) { c->fpu_cw = 0x037Fu; c->fpu_sw = 0; c->fpu_top = 0; return 0; } /* FNINIT */
                    return 0;
                case 5: zc_fpu_comi(c, ZC_ST(c, 0), ZC_ST(c, idx)); return 0; /* FUCOMI */
                case 6: zc_fpu_comi(c, ZC_ST(c, 0), ZC_ST(c, idx)); return 0; /* FCOMI */
            }
            break;
        case 4: /* DC reg */
            switch (r) {
                case 0: ZC_ST(c, idx) += ZC_ST(c, 0); return 0;
                case 1: ZC_ST(c, idx) *= ZC_ST(c, 0); return 0;
                case 4: ZC_ST(c, idx) = ZC_ST(c, 0) - ZC_ST(c, idx); return 0; /* FSUBR */
                case 5: ZC_ST(c, idx) -= ZC_ST(c, 0); return 0; /* FSUB */
                case 6: ZC_ST(c, idx) = ZC_ST(c, 0) / ZC_ST(c, idx); return 0; /* FDIVR */
                case 7: ZC_ST(c, idx) /= ZC_ST(c, 0); return 0; /* FDIV */
            }
            break;
        case 5: /* DD reg */
            switch (r) {
                case 0: return 0; /* FFREE */
                case 2: ZC_ST(c, idx) = ZC_ST(c, 0); return 0; /* FST */
                case 3: ZC_ST(c, idx) = ZC_ST(c, 0); zc_fpu_pop(c); return 0; /* FSTP */
                case 4: zc_fpu_cmp_sw(c, ZC_ST(c, 0), ZC_ST(c, idx)); return 0; /* FUCOM */
                case 5: zc_fpu_cmp_sw(c, ZC_ST(c, 0), ZC_ST(c, idx)); zc_fpu_pop(c); return 0; /* FUCOMP */
            }
            break;
        case 6: /* DE reg */
            switch (r) {
                case 0: ZC_ST(c, idx) += ZC_ST(c, 0); zc_fpu_pop(c); return 0;
                case 1: ZC_ST(c, idx) *= ZC_ST(c, 0); zc_fpu_pop(c); return 0;
                case 3: if (idx == 1) { zc_fpu_cmp_sw(c, ZC_ST(c, 0), ZC_ST(c, 1)); zc_fpu_pop(c); zc_fpu_pop(c); return 0; } break; /* FCOMPP */
                case 4: ZC_ST(c, idx) = ZC_ST(c, 0) - ZC_ST(c, idx); zc_fpu_pop(c); return 0; /* FSUBRP st(i), st(0) */
                case 5: ZC_ST(c, idx) -= ZC_ST(c, 0); zc_fpu_pop(c); return 0; /* FSUBP st(i), st(0) */
                case 6: ZC_ST(c, idx) = ZC_ST(c, 0) / ZC_ST(c, idx); zc_fpu_pop(c); return 0; /* FDIVRP */
                case 7: ZC_ST(c, idx) /= ZC_ST(c, 0); zc_fpu_pop(c); return 0; /* FDIVP */
            }
            break;
        case 7: /* DF reg */
            if (modrm_b == 0xE0u) { set_reg16(c, 0, zc_fpu_sw_with_top(c)); return 0; } /* FNSTSW AX */
            if (r == 5) { zc_fpu_comi(c, ZC_ST(c, 0), ZC_ST(c, idx)); zc_fpu_pop(c); return 0; } /* FUCOMIP */
            if (r == 6) { zc_fpu_comi(c, ZC_ST(c, 0), ZC_ST(c, idx)); zc_fpu_pop(c); return 0; } /* FCOMIP */
            break;
    }
    return -1;
}

static inline ZcXmmReg rd_xmm_m128(const ZcCpu *c, const ModRM *m) {
    ZcXmmReg r;
    if (m->is_mem) memcpy(&r, c->mem + m->ea, 16);
    else r = c->xmm[m->rm];
    return r;
}
static inline void wr_xmm_m128(ZcCpu *c, const ModRM *m, const ZcXmmReg *v) {
    if (m->is_mem) memcpy(c->mem + m->ea, v, 16);
    else c->xmm[m->rm] = *v;
}

static int exec_0f(ZcCpu *c, const uint8_t *p, uint32_t *len,
                   int opsize16, uint8_t rep_pfx, uint32_t seg_base) {
    uint8_t op2 = p[(*len)++];
    uint32_t next_eip_base = c->eip;

    /* Jcc rel32: 0x80..0x8F */
    if ((op2 & 0xF0u) == 0x80u) {
        int32_t rel = (int32_t)zc_rd32(p, *len);
        *len += 4u;
        uint32_t fall = next_eip_base + *len;
        c->eip = zc_cc(c, op2 & 0x0Fu) ? (fall + (uint32_t)rel) : fall;
        return 1; /* eip already updated */
    }
    /* SETcc r/m8: 0x90..0x9F */
    if ((op2 & 0xF0u) == 0x90u) {
        ModRM m = decode_modrm(c, p, len, seg_base);
        wr_rm8(c, &m, zc_cc(c, op2 & 0x0Fu) ? 1u : 0u);
        return 0;
    }
    /* CMOVcc r, r/m: 0x40..0x4F */
    if ((op2 & 0xF0u) == 0x40u) {
        ModRM m = decode_modrm(c, p, len, seg_base);
        if (opsize16) {
            uint16_t v = rd_rm16(c, &m);
            if (zc_cc(c, op2 & 0x0Fu)) set_reg16(c, m.reg, v);
        } else {
            uint32_t v = rd_rm32(c, &m);
            if (zc_cc(c, op2 & 0x0Fu)) set_reg32(c, m.reg, v);
        }
        return 0;
    }
    /* BSWAP r32: 0xC8..0xCF */
    if ((op2 & 0xF8u) == 0xC8u) {
        int r = op2 & 7u;
        set_reg32(c, r, zc_bswap32(get_reg32(c, r)));
        return 0;
    }

    switch (op2) {
        case 0x1F: { ModRM m = decode_modrm(c, p, len, seg_base); (void)m; return 0; } /* Multi-byte NOP */
        case 0x31: { /* RDTSC */
            static uint64_t fake_tsc = 0x10000000ULL;
            fake_tsc += 400ULL;
            c->eax = (uint32_t)(fake_tsc & 0xFFFFFFFFu);
            c->edx = (uint32_t)(fake_tsc >> 32);
            return 0;
        }
        case 0xA2: { /* CPUID: advertise Pentium4 SSE2 only (no SSE3/SSSE3/SSE4/AVX) */
            uint32_t leaf = c->eax;
            if (leaf == 0u) {
                c->eax = 1u;
                c->ebx = 0x756E6547u; /* "Genu" */
                c->edx = 0x49656E69u; /* "ineI" */
                c->ecx = 0x6C65746Eu; /* "ntel" */
            } else if (leaf == 1u) {
                c->eax = 0x00000F20u;
                c->ebx = 0x00010800u;
                c->ecx = 0u; /* No SSE3/SSSE3/SSE4/AVX */
                c->edx = (1u<<0)|(1u<<4)|(1u<<8)|(1u<<15)|(1u<<23)|(1u<<24)|(1u<<25)|(1u<<26); /* FPU+TSC+CX8+CMOV+MMX+FXSR+SSE+SSE2 */
            } else {
                c->eax = c->ebx = c->ecx = c->edx = 0u;
            }
            return 0;
        }
        case 0xA3:
        case 0xAB:
        case 0xB3:
        case 0xBB: { /* BT / BTS / BTR / BTC r/m, r */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (opsize16) {
                int16_t off = (int16_t)get_reg16(c, m.reg);
                uint32_t bit = (uint32_t)off & 15u;
                if (m.is_mem) m.ea += (uint32_t)((int32_t)(off >> 4) * 2);
                uint16_t v = rd_rm16(c, &m);
                c->cf = (uint8_t)((v >> bit) & 1u);
                if (op2 == 0xABu)      wr_rm16(c, &m, (uint16_t)(v | (uint16_t)(1u << bit)));
                else if (op2 == 0xB3u) wr_rm16(c, &m, (uint16_t)(v & (uint16_t)~(1u << bit)));
                else if (op2 == 0xBBu) wr_rm16(c, &m, (uint16_t)(v ^ (uint16_t)(1u << bit)));
            } else {
                int32_t off = (int32_t)get_reg32(c, m.reg);
                uint32_t bit = (uint32_t)off & 31u;
                if (m.is_mem) m.ea += (uint32_t)((off >> 5) * 4);
                uint32_t v = rd_rm32(c, &m);
                c->cf = (uint8_t)((v >> bit) & 1u);
                if (op2 == 0xABu)      wr_rm32(c, &m, v | (1u << bit));
                else if (op2 == 0xB3u) wr_rm32(c, &m, v & ~(1u << bit));
                else if (op2 == 0xBBu) wr_rm32(c, &m, v ^ (1u << bit));
            }
            return 0;
        }
        case 0xBA: { /* Grp8 BT/BTS/BTR/BTC imm8 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (opsize16) {
                uint8_t imm = p[(*len)++] & 15u;
                uint16_t v = rd_rm16(c, &m);
                c->cf = (uint8_t)((v >> imm) & 1u);
                if (m.reg == 5)      wr_rm16(c, &m, (uint16_t)(v | (uint16_t)(1u << imm)));
                else if (m.reg == 6) wr_rm16(c, &m, (uint16_t)(v & (uint16_t)~(1u << imm)));
                else if (m.reg == 7) wr_rm16(c, &m, (uint16_t)(v ^ (uint16_t)(1u << imm)));
            } else {
                uint8_t imm = p[(*len)++] & 31u;
                uint32_t v = rd_rm32(c, &m);
                c->cf = (uint8_t)((v >> imm) & 1u);
                if (m.reg == 5)      wr_rm32(c, &m, v | (1u << imm));
                else if (m.reg == 6) wr_rm32(c, &m, v & ~(1u << imm));
                else if (m.reg == 7) wr_rm32(c, &m, v ^ (1u << imm));
            }
            return 0;
        }
        case 0xBC: { /* BSF / TZCNT */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint32_t s = rd_rm32(c, &m);
            if (rep_pfx == 0xF3u) {
                uint32_t r = s ? (uint32_t)__builtin_ctz(s) : 32u;
                c->cf = (s == 0); c->zf = (r == 0);
                set_reg32(c, m.reg, r);
            } else {
                set_reg32(c, m.reg, zc_bsf32(c, s, get_reg32(c, m.reg)));
            }
            return 0;
        }
        case 0xBD: { /* BSR */
            ModRM m = decode_modrm(c, p, len, seg_base);
            set_reg32(c, m.reg, zc_bsr32(c, rd_rm32(c, &m), get_reg32(c, m.reg)));
            return 0;
        }
        case 0xA4: { /* SHLD r/m, r, imm8 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t imm = p[(*len)++];
            if (opsize16) wr_rm16(c, &m, zc_shld16(c, rd_rm16(c, &m), get_reg16(c, m.reg), imm));
            else          wr_rm32(c, &m, zc_shld32(c, rd_rm32(c, &m), get_reg32(c, m.reg), imm));
            return 0;
        }
        case 0xA5: { /* SHLD r/m, r, CL */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t cnt = (uint8_t)c->ecx;
            if (opsize16) wr_rm16(c, &m, zc_shld16(c, rd_rm16(c, &m), get_reg16(c, m.reg), cnt));
            else          wr_rm32(c, &m, zc_shld32(c, rd_rm32(c, &m), get_reg32(c, m.reg), cnt));
            return 0;
        }
        case 0xAC: { /* SHRD r/m, r, imm8 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t imm = p[(*len)++];
            if (opsize16) wr_rm16(c, &m, zc_shrd16(c, rd_rm16(c, &m), get_reg16(c, m.reg), imm));
            else          wr_rm32(c, &m, zc_shrd32(c, rd_rm32(c, &m), get_reg32(c, m.reg), imm));
            return 0;
        }
        case 0xAD: { /* SHRD r/m, r, CL */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t cnt = (uint8_t)c->ecx;
            if (opsize16) wr_rm16(c, &m, zc_shrd16(c, rd_rm16(c, &m), get_reg16(c, m.reg), cnt));
            else          wr_rm32(c, &m, zc_shrd32(c, rd_rm32(c, &m), get_reg32(c, m.reg), cnt));
            return 0;
        }
        case 0xAF: { /* IMUL r, r/m */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (opsize16) set_reg16(c, m.reg, zc_imul16(c, (int16_t)get_reg16(c, m.reg), (int16_t)rd_rm16(c, &m)));
            else          set_reg32(c, m.reg, zc_imul32(c, (int32_t)get_reg32(c, m.reg), (int32_t)rd_rm32(c, &m)));
            return 0;
        }
        case 0xB0: { /* CMPXCHG r/m8, r8 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t dst = rd_rm8(c, &m);
            uint8_t al = (uint8_t)(c->eax & 0xFFu);
            zc_sub8(c, al, dst);
            if (al == dst) wr_rm8(c, &m, get_reg8(c, m.reg));
            else set_reg8(c, 0, dst);
            return 0;
        }
        case 0xB1: { /* CMPXCHG r/m32, r32 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (opsize16) {
                uint16_t dst = rd_rm16(c, &m), ax = (uint16_t)c->eax;
                zc_sub16(c, ax, dst);
                if (ax == dst) wr_rm16(c, &m, get_reg16(c, m.reg));
                else set_reg16(c, 0, dst);
            } else {
                uint32_t dst = rd_rm32(c, &m), eax = c->eax;
                zc_sub32(c, eax, dst);
                if (eax == dst) wr_rm32(c, &m, get_reg32(c, m.reg));
                else c->eax = dst;
            }
            return 0;
        }
        case 0xB6: { /* MOVZX r, r/m8 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t v = rd_rm8(c, &m);
            if (opsize16) set_reg16(c, m.reg, v); else set_reg32(c, m.reg, v);
            return 0;
        }
        case 0xB7: { /* MOVZX r32, r/m16 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            set_reg32(c, m.reg, rd_rm16(c, &m));
            return 0;
        }
        case 0xBE: { /* MOVSX r, r/m8 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            int8_t v = (int8_t)rd_rm8(c, &m);
            if (opsize16) set_reg16(c, m.reg, (uint16_t)(int16_t)v);
            else set_reg32(c, m.reg, (uint32_t)(int32_t)v);
            return 0;
        }
        case 0xBF: { /* MOVSX r32, r/m16 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            set_reg32(c, m.reg, (uint32_t)(int32_t)(int16_t)rd_rm16(c, &m));
            return 0;
        }
        case 0xC0: { /* XADD r/m8, r8 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t d = rd_rm8(c, &m), s = get_reg8(c, m.reg);
            wr_rm8(c, &m, zc_add8(c, d, s)); set_reg8(c, m.reg, d);
            return 0;
        }
        case 0xC1: { /* XADD r/m32, r32 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint32_t d = rd_rm32(c, &m), s = get_reg32(c, m.reg);
            wr_rm32(c, &m, zc_add32(c, d, s)); set_reg32(c, m.reg, d);
            return 0;
        }
        case 0xAE: { /* LDMXCSR/STMXCSR/MFENCE */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (!m.is_mem) return 0; /* mfence etc */
            if (m.reg == 2) c->mxcsr = zc_rd32(c->mem, m.ea);
            else if (m.reg == 3) zc_wr32(c->mem, m.ea, c->mxcsr);
            return 0;
        }

        /* ---- SSE / SSE2 ---- */
        case 0x10: { /* MOVUPS/MOVUPD/MOVSD/MOVSS xmm, xmm/m */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (rep_pfx == 0xF2u) {
                if (m.is_mem) { c->xmm[m.reg].u64[0] = zc_rd64(c->mem, m.ea); c->xmm[m.reg].u64[1] = 0; }
                else c->xmm[m.reg].u64[0] = c->xmm[m.rm].u64[0];
            } else if (rep_pfx == 0xF3u) {
                if (m.is_mem) { c->xmm[m.reg].u32[0] = zc_rd32(c->mem, m.ea); c->xmm[m.reg].u32[1]=c->xmm[m.reg].u32[2]=c->xmm[m.reg].u32[3]=0; }
                else c->xmm[m.reg].u32[0] = c->xmm[m.rm].u32[0];
            } else {
                c->xmm[m.reg] = rd_xmm_m128(c, &m);
            }
            return 0;
        }
        case 0x11: { /* MOVUPS/MOVUPD/MOVSD/MOVSS m, xmm */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (rep_pfx == 0xF2u) {
                if (m.is_mem) zc_wr64(c->mem, m.ea, c->xmm[m.reg].u64[0]);
                else c->xmm[m.rm].u64[0] = c->xmm[m.reg].u64[0];
            } else if (rep_pfx == 0xF3u) {
                if (m.is_mem) zc_wr32(c->mem, m.ea, c->xmm[m.reg].u32[0]);
                else c->xmm[m.rm].u32[0] = c->xmm[m.reg].u32[0];
            } else {
                wr_xmm_m128(c, &m, &c->xmm[m.reg]);
            }
            return 0;
        }
        case 0x12: { /* MOVLPD / MOVLPS / MOVHLPS */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (m.is_mem) c->xmm[m.reg].u64[0] = zc_rd64(c->mem, m.ea);
            else c->xmm[m.reg].u64[0] = c->xmm[m.rm].u64[1];
            return 0;
        }
        case 0x13: { /* MOVLPD/MOVLPS m64, xmm */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (m.is_mem) zc_wr64(c->mem, m.ea, c->xmm[m.reg].u64[0]);
            return 0;
        }
        case 0x14: { /* UNPCKLPS / UNPCKLPD */
            ModRM m = decode_modrm(c, p, len, seg_base);
            ZcXmmReg s = rd_xmm_m128(c, &m), d = c->xmm[m.reg], o;
            if (opsize16) { o.u64[0] = d.u64[0]; o.u64[1] = s.u64[0]; }
            else { o.u32[0]=d.u32[0]; o.u32[1]=s.u32[0]; o.u32[2]=d.u32[1]; o.u32[3]=s.u32[1]; }
            c->xmm[m.reg] = o;
            return 0;
        }
        case 0x15: { /* UNPCKHPS / UNPCKHPD */
            ModRM m = decode_modrm(c, p, len, seg_base);
            ZcXmmReg s = rd_xmm_m128(c, &m), d = c->xmm[m.reg], o;
            if (opsize16) { o.u64[0] = d.u64[1]; o.u64[1] = s.u64[1]; }
            else { o.u32[0]=d.u32[2]; o.u32[1]=s.u32[2]; o.u32[2]=d.u32[3]; o.u32[3]=s.u32[3]; }
            c->xmm[m.reg] = o;
            return 0;
        }
        case 0x16: { /* MOVHPS / MOVHPD / MOVLHPS */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (m.is_mem) c->xmm[m.reg].u64[1] = zc_rd64(c->mem, m.ea);
            else c->xmm[m.reg].u64[1] = c->xmm[m.rm].u64[0];
            return 0;
        }
        case 0x17: { /* MOVHPS / MOVHPD m64, xmm */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (m.is_mem) zc_wr64(c->mem, m.ea, c->xmm[m.reg].u64[1]);
            return 0;
        }
        case 0x28: case 0x6F: { /* MOVAPS/MOVAPD/MOVDQA/MOVDQU load */
            ModRM m = decode_modrm(c, p, len, seg_base);
            c->xmm[m.reg] = rd_xmm_m128(c, &m);
            return 0;
        }
        case 0x29: case 0x7F: { /* MOVAPS/MOVAPD/MOVDQA/MOVDQU store */
            ModRM m = decode_modrm(c, p, len, seg_base);
            wr_xmm_m128(c, &m, &c->xmm[m.reg]);
            return 0;
        }
        case 0x2A: { /* CVTSI2SD / CVTSI2SS */
            ModRM m = decode_modrm(c, p, len, seg_base);
            int32_t v = (int32_t)rd_rm32(c, &m);
            if (rep_pfx == 0xF2u) c->xmm[m.reg].f64[0] = (double)v;
            else c->xmm[m.reg].f32[0] = (float)v;
            return 0;
        }
        case 0x2C: case 0x2D: { /* CVTT[SD/SS]2SI / CVT[SD/SS]2SI */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (rep_pfx == 0xF2u) {
                double d = m.is_mem ? zc_rdf64(c->mem, m.ea) : c->xmm[m.rm].f64[0];
                int32_t res = (op2 == 0x2C) ? (int32_t)trunc(d) : (int32_t)llrint(d);
                set_reg32(c, m.reg, (uint32_t)res);
            } else if (rep_pfx == 0xF3u) {
                float f = m.is_mem ? zc_rdf32(c->mem, m.ea) : c->xmm[m.rm].f32[0];
                int32_t res = (op2 == 0x2C) ? (int32_t)truncf(f) : (int32_t)llrintf(f);
                set_reg32(c, m.reg, (uint32_t)res);
            }
            return 0;
        }
        case 0x2E: case 0x2F: { /* UCOMIS* / COMIS* */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (opsize16) {
                double b = m.is_mem ? zc_rdf64(c->mem, m.ea) : c->xmm[m.rm].f64[0];
                zc_sse_ucomisd(c, c->xmm[m.reg].f64[0], b);
            } else {
                float b = m.is_mem ? zc_rdf32(c->mem, m.ea) : c->xmm[m.rm].f32[0];
                zc_sse_ucomiss(c, c->xmm[m.reg].f32[0], b);
            }
            return 0;
        }
        case 0x51: { /* SQRT SD/SS/PD/PS */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (rep_pfx == 0xF2u) {
                double b = m.is_mem ? zc_rdf64(c->mem, m.ea) : c->xmm[m.rm].f64[0];
                c->xmm[m.reg].f64[0] = sqrt(b);
            } else if (rep_pfx == 0xF3u) {
                float b = m.is_mem ? zc_rdf32(c->mem, m.ea) : c->xmm[m.rm].f32[0];
                c->xmm[m.reg].f32[0] = sqrtf(b);
            } else if (opsize16) {
                ZcXmmReg s = rd_xmm_m128(c, &m);
                c->xmm[m.reg].f64[0] = sqrt(s.f64[0]);
                c->xmm[m.reg].f64[1] = sqrt(s.f64[1]);
            } else {
                ZcXmmReg s = rd_xmm_m128(c, &m);
                for (int k = 0; k < 4; ++k) c->xmm[m.reg].f32[k] = sqrtf(s.f32[k]);
            }
            return 0;
        }
        case 0x5A: { /* CVTSD2SS / CVTSS2SD / CVTPD2PS / CVTPS2PD */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (rep_pfx == 0xF2u) {
                double b = m.is_mem ? zc_rdf64(c->mem, m.ea) : c->xmm[m.rm].f64[0];
                c->xmm[m.reg].f32[0] = (float)b;
            } else if (rep_pfx == 0xF3u) {
                float b = m.is_mem ? zc_rdf32(c->mem, m.ea) : c->xmm[m.rm].f32[0];
                c->xmm[m.reg].f64[0] = (double)b;
            }
            return 0;
        }
        case 0x5B: { /* CVTDQ2PS / CVTPS2DQ / CVTTPS2DQ */
            ModRM m = decode_modrm(c, p, len, seg_base);
            ZcXmmReg s = rd_xmm_m128(c, &m);
            if (rep_pfx == 0xF3u) {
                for (int k = 0; k < 4; ++k) c->xmm[m.reg].i32[k] = (int32_t)truncf(s.f32[k]);
            } else if (opsize16) {
                for (int k = 0; k < 4; ++k) c->xmm[m.reg].i32[k] = (int32_t)llrintf(s.f32[k]);
            } else {
                for (int k = 0; k < 4; ++k) c->xmm[m.reg].f32[k] = (float)s.i32[k];
            }
            return 0;
        }
        case 0xC6: { /* SHUFPS / SHUFPD */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t imm = p[(*len)++];
            ZcXmmReg s = rd_xmm_m128(c, &m), d = c->xmm[m.reg], o;
            if (opsize16) {
                o.u64[0] = d.u64[(imm >> 0) & 1];
                o.u64[1] = s.u64[(imm >> 1) & 1];
            } else {
                o.u32[0] = d.u32[(imm >> 0) & 3];
                o.u32[1] = d.u32[(imm >> 2) & 3];
                o.u32[2] = s.u32[(imm >> 4) & 3];
                o.u32[3] = s.u32[(imm >> 6) & 3];
            }
            c->xmm[m.reg] = o;
            return 0;
        }
        case 0x54: case 0x55: case 0x56: case 0x57: { /* ANDP* / ANDNP* / ORP* / XORP* */
            ModRM m = decode_modrm(c, p, len, seg_base);
            ZcXmmReg s = rd_xmm_m128(c, &m);
            for (int k = 0; k < 2; ++k) {
                if (op2 == 0x54) c->xmm[m.reg].u64[k] &= s.u64[k];
                else if (op2 == 0x55) c->xmm[m.reg].u64[k] = (~c->xmm[m.reg].u64[k]) & s.u64[k];
                else if (op2 == 0x56) c->xmm[m.reg].u64[k] |= s.u64[k];
                else c->xmm[m.reg].u64[k] ^= s.u64[k];
            }
            return 0;
        }
        case 0x58: case 0x59: case 0x5C: case 0x5E: { /* ADD/MUL/SUB/DIV SD/SS/PD/PS */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (rep_pfx == 0xF2u) {
                double b = m.is_mem ? zc_rdf64(c->mem, m.ea) : c->xmm[m.rm].f64[0];
                double a = c->xmm[m.reg].f64[0];
                if (op2 == 0x58) a += b; else if (op2 == 0x59) a *= b; else if (op2 == 0x5C) a -= b; else a /= b;
                c->xmm[m.reg].f64[0] = a;
            } else if (rep_pfx == 0xF3u) {
                float b = m.is_mem ? zc_rdf32(c->mem, m.ea) : c->xmm[m.rm].f32[0];
                float a = c->xmm[m.reg].f32[0];
                if (op2 == 0x58) a += b; else if (op2 == 0x59) a *= b; else if (op2 == 0x5C) a -= b; else a /= b;
                c->xmm[m.reg].f32[0] = a;
            } else if (opsize16) {
                ZcXmmReg s = rd_xmm_m128(c, &m);
                for (int k = 0; k < 2; ++k) {
                    if (op2 == 0x58) c->xmm[m.reg].f64[k] += s.f64[k];
                    else if (op2 == 0x59) c->xmm[m.reg].f64[k] *= s.f64[k];
                    else if (op2 == 0x5C) c->xmm[m.reg].f64[k] -= s.f64[k];
                    else c->xmm[m.reg].f64[k] /= s.f64[k];
                }
            } else {
                ZcXmmReg s = rd_xmm_m128(c, &m);
                for (int k = 0; k < 4; ++k) {
                    if (op2 == 0x58) c->xmm[m.reg].f32[k] += s.f32[k];
                    else if (op2 == 0x59) c->xmm[m.reg].f32[k] *= s.f32[k];
                    else if (op2 == 0x5C) c->xmm[m.reg].f32[k] -= s.f32[k];
                    else c->xmm[m.reg].f32[k] /= s.f32[k];
                }
            }
            return 0;
        }
        case 0x6E: { /* MOVD xmm, r/m32 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            c->xmm[m.reg].u64[0] = 0;
            c->xmm[m.reg].u64[1] = 0;
            c->xmm[m.reg].u32[0] = rd_rm32(c, &m);
            return 0;
        }
        case 0x7E: { /* MOVD r/m32, xmm OR F3 0F 7E MOVQ xmm, xmm/m64 */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (rep_pfx == 0xF3u) {
                uint64_t v = m.is_mem ? zc_rd64(c->mem, m.ea) : c->xmm[m.rm].u64[0];
                c->xmm[m.reg].u64[0] = v;
                c->xmm[m.reg].u64[1] = 0;
            } else {
                wr_rm32(c, &m, c->xmm[m.reg].u32[0]);
            }
            return 0;
        }
        case 0xD6: { /* 66 0F D6 MOVQ xmm/m64, xmm */
            ModRM m = decode_modrm(c, p, len, seg_base);
            if (m.is_mem) zc_wr64(c->mem, m.ea, c->xmm[m.reg].u64[0]);
            else { c->xmm[m.rm].u64[0] = c->xmm[m.reg].u64[0]; c->xmm[m.rm].u64[1] = 0; }
            return 0;
        }
        case 0x70: { /* PSHUFD / PSHUFHW / PSHUFLW */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t imm = p[(*len)++];
            ZcXmmReg s = rd_xmm_m128(c, &m), o = s;
            if (opsize16) {
                for (int k = 0; k < 4; ++k) o.u32[k] = s.u32[(imm >> (k * 2)) & 3];
            } else if (rep_pfx == 0xF2u) {
                for (int k = 0; k < 4; ++k) o.u16[k] = s.u16[(imm >> (k * 2)) & 3];
            } else if (rep_pfx == 0xF3u) {
                for (int k = 0; k < 4; ++k) o.u16[4 + k] = s.u16[4 + ((imm >> (k * 2)) & 3)];
            }
            c->xmm[m.reg] = o;
            return 0;
        }
        case 0x71: case 0x72: case 0x73: { /* PSLL/PSRL/PSRA W/D/Q/DQ */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t imm = p[(*len)++];
            ZcXmmReg *x = &c->xmm[m.rm];
            if (op2 == 0x71) {
                uint8_t s = imm & 15u;
                for (int k=0;k<8;++k) {
                    if (m.reg == 2) x->u16[k] = (imm >= 16) ? 0 : (uint16_t)(x->u16[k] >> s);
                    else if (m.reg == 4) x->i16[k] = (imm >= 16) ? (x->i16[k] < 0 ? -1 : 0) : (int16_t)(x->i16[k] >> s);
                    else if (m.reg == 6) x->u16[k] = (imm >= 16) ? 0 : (uint16_t)(x->u16[k] << s);
                }
            } else if (op2 == 0x72) {
                uint8_t s = imm & 31u;
                for (int k=0;k<4;++k) {
                    if (m.reg == 2) x->u32[k] = (imm >= 32) ? 0 : (x->u32[k] >> s);
                    else if (m.reg == 4) x->i32[k] = (imm >= 32) ? (x->i32[k] < 0 ? -1 : 0) : (x->i32[k] >> s);
                    else if (m.reg == 6) x->u32[k] = (imm >= 32) ? 0 : (x->u32[k] << s);
                }
            } else {
                if (m.reg == 3) { /* PSRLDQ */
                    int sh = imm > 16 ? 16 : imm;
                    ZcXmmReg o = {{0}};
                    for (int k = 0; k + sh < 16; ++k) o.u8[k] = x->u8[k + sh];
                    *x = o;
                } else if (m.reg == 7) { /* PSLLDQ */
                    int sh = imm > 16 ? 16 : imm;
                    ZcXmmReg o = {{0}};
                    for (int k = sh; k < 16; ++k) o.u8[k] = x->u8[k - sh];
                    *x = o;
                } else {
                    for (int k=0;k<2;++k) {
                        if (m.reg == 2) x->u64[k] = (imm >= 64) ? 0 : (x->u64[k] >> imm);
                        else if (m.reg == 6) x->u64[k] = (imm >= 64) ? 0 : (x->u64[k] << imm);
                    }
                }
            }
            return 0;
        }
        case 0xC2: { /* CMPPD/CMPSD/CMPPS/CMPSS */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t imm = p[(*len)++];
            if (rep_pfx == 0xF2u) {
                double b = m.is_mem ? zc_rdf64(c->mem, m.ea) : c->xmm[m.rm].f64[0];
                c->xmm[m.reg].f64[0] = zc_sse_cmpsd(c->xmm[m.reg].f64[0], b, imm);
            } else if (opsize16) {
                ZcXmmReg s = rd_xmm_m128(c, &m);
                c->xmm[m.reg].f64[0] = zc_sse_cmpsd(c->xmm[m.reg].f64[0], s.f64[0], imm);
                c->xmm[m.reg].f64[1] = zc_sse_cmpsd(c->xmm[m.reg].f64[1], s.f64[1], imm);
            }
            return 0;
        }
        case 0xC4: { /* PINSRW */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t imm = p[(*len)++] & 7u;
            uint16_t v = m.is_mem ? zc_rd16(c->mem, m.ea) : get_reg16(c, m.rm);
            c->xmm[m.reg].u16[imm] = v;
            return 0;
        }
        case 0xC5: { /* PEXTRW */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint8_t imm = p[(*len)++] & 7u;
            set_reg32(c, m.reg, c->xmm[m.rm].u16[imm]);
            return 0;
        }
        case 0xD7: { /* PMOVMSKB */
            ModRM m = decode_modrm(c, p, len, seg_base);
            uint32_t mask = 0;
            for (int k = 0; k < 16; ++k) {
                if (c->xmm[m.rm].u8[k] & 0x80u) mask |= (1u << k);
            }
            set_reg32(c, m.reg, mask);
            return 0;
        }
        case 0xE6: { /* CVTDQ2PD */
            ModRM m = decode_modrm(c, p, len, seg_base);
            ZcXmmReg s = rd_xmm_m128(c, &m);
            c->xmm[m.reg].f64[0] = (double)s.i32[0];
            c->xmm[m.reg].f64[1] = (double)s.i32[1];
            return 0;
        }
        case 0xDB: case 0xDF: case 0xEB: case 0xEF: /* PAND/PANDN/POR/PXOR */
        case 0x64: case 0x65: case 0x66:            /* PCMPGT B/W/D */
        case 0x74: case 0x75: case 0x76:            /* PCMPEQ B/W/D */
        case 0xFC: case 0xFD: case 0xFE: case 0xD4: /* PADD B/W/D/Q */
        case 0xF8: case 0xF9: case 0xFA: case 0xFB: /* PSUB B/W/D/Q */
        case 0xEC: case 0xED: case 0xDC: case 0xDD: /* PADDS/PADDUS B/W */
        case 0xE8: case 0xE9: case 0xD8: case 0xD9: /* PSUBS/PSUBUS B/W */
        case 0x63: case 0x67: case 0x6B:            /* PACK SSWB/USWB/SSDW */
        case 0xD5: case 0xE4: case 0xE5: case 0xF4: case 0xF5: /* PMULLW/HUW/HW/UDQ/ADDWD */
        case 0xE0: case 0xE3: case 0xDE: case 0xDA: case 0xEA: case 0xF6: /* PAVG/PMAXUB/PMIN/PSADBW */
        case 0xD1: case 0xD2: case 0xD3:            /* PSRL W/D/Q (xmm cnt) */
        case 0xE1: case 0xE2:                       /* PSRA W/D (xmm cnt) */
        case 0xF1: case 0xF2: case 0xF3:            /* PSLL W/D/Q (xmm cnt) */
        case 0xF7:                                  /* MASKMOVDQU */
        case 0x60: case 0x61: case 0x62: case 0x6C: /* PUNPCKL */
        case 0x68: case 0x69: case 0x6A: case 0x6D: /* PUNPCKH */
        {
            ModRM m = decode_modrm(c, p, len, seg_base);
            ZcXmmReg s = rd_xmm_m128(c, &m), *d = &c->xmm[m.reg], o = *d;
            switch (op2) {
                case 0xDB: d->u64[0]&=s.u64[0]; d->u64[1]&=s.u64[1]; break;
                case 0xDF: d->u64[0]=(~d->u64[0])&s.u64[0]; d->u64[1]=(~d->u64[1])&s.u64[1]; break;
                case 0xEB: d->u64[0]|=s.u64[0]; d->u64[1]|=s.u64[1]; break;
                case 0xEF: d->u64[0]^=s.u64[0]; d->u64[1]^=s.u64[1]; break;
                case 0x64: for(int k=0;k<16;++k) d->u8[k]  = (d->i8[k] > s.i8[k])   ? 0xFFu : 0u; break;
                case 0x65: for(int k=0;k<8; ++k) d->u16[k] = (d->i16[k]> s.i16[k])  ? 0xFFFFu : 0u; break;
                case 0x66: for(int k=0;k<4; ++k) d->u32[k] = (d->i32[k]> s.i32[k])  ? 0xFFFFFFFFu : 0u; break;
                case 0x74: for(int k=0;k<16;++k) d->u8[k]  = (d->u8[k]==s.u8[k])   ? 0xFFu : 0u; break;
                case 0x75: for(int k=0;k<8; ++k) d->u16[k] = (d->u16[k]==s.u16[k]) ? 0xFFFFu : 0u; break;
                case 0x76: for(int k=0;k<4; ++k) d->u32[k] = (d->u32[k]==s.u32[k]) ? 0xFFFFFFFFu : 0u; break;
                case 0xFC: for(int k=0;k<16;++k) d->u8[k]  += s.u8[k]; break;
                case 0xFD: for(int k=0;k<8; ++k) d->u16[k] += s.u16[k]; break;
                case 0xFE: for(int k=0;k<4; ++k) d->u32[k] += s.u32[k]; break;
                case 0xD4: for(int k=0;k<2; ++k) d->u64[k] += s.u64[k]; break;
                case 0xF8: for(int k=0;k<16;++k) d->u8[k]  -= s.u8[k]; break;
                case 0xF9: for(int k=0;k<8; ++k) d->u16[k] -= s.u16[k]; break;
                case 0xFA: for(int k=0;k<4; ++k) d->u32[k] -= s.u32[k]; break;
                case 0xFB: for(int k=0;k<2; ++k) d->u64[k] -= s.u64[k]; break;
                case 0xEC: for(int k=0;k<16;++k){ int v=(int)d->i8[k]+s.i8[k]; d->i8[k]=(int8_t)(v<-128?-128:(v>127?127:v)); } break;
                case 0xED: for(int k=0;k<8; ++k){ int32_t v=(int32_t)d->i16[k]+s.i16[k]; d->i16[k]=(int16_t)(v<-32768?-32768:(v>32767?32767:v)); } break;
                case 0xDC: for(int k=0;k<16;++k){ uint32_t v=(uint32_t)d->u8[k]+s.u8[k]; d->u8[k]=(uint8_t)(v>255u?255u:v); } break;
                case 0xDD: for(int k=0;k<8; ++k){ uint32_t v=(uint32_t)d->u16[k]+s.u16[k]; d->u16[k]=(uint16_t)(v>65535u?65535u:v); } break;
                case 0xE8: for(int k=0;k<16;++k){ int v=(int)d->i8[k]-s.i8[k]; d->i8[k]=(int8_t)(v<-128?-128:(v>127?127:v)); } break;
                case 0xE9: for(int k=0;k<8; ++k){ int32_t v=(int32_t)d->i16[k]-s.i16[k]; d->i16[k]=(int16_t)(v<-32768?-32768:(v>32767?32767:v)); } break;
                case 0xD8: for(int k=0;k<16;++k) d->u8[k]  = (d->u8[k] > s.u8[k])  ? (uint8_t)(d->u8[k]  - s.u8[k])  : 0u; break;
                case 0xD9: for(int k=0;k<8; ++k) d->u16[k] = (d->u16[k]> s.u16[k]) ? (uint16_t)(d->u16[k] - s.u16[k]) : 0u; break;
                case 0x63: for(int k=0;k<8;++k){ int32_t a=d->i16[k],b=s.i16[k]; o.i8[k]=(int8_t)(a<-128?-128:(a>127?127:a)); o.i8[8+k]=(int8_t)(b<-128?-128:(b>127?127:b)); } *d=o; break;
                case 0x67: for(int k=0;k<8;++k){ int32_t a=d->i16[k],b=s.i16[k]; o.u8[k]=(uint8_t)(a<0?0:(a>255?255:a)); o.u8[8+k]=(uint8_t)(b<0?0:(b>255?255:b)); } *d=o; break;
                case 0x6B: for(int k=0;k<4;++k){ int32_t a=d->i32[k],b=s.i32[k]; o.i16[k]=(int16_t)(a<-32768?-32768:(a>32767?32767:a)); o.i16[4+k]=(int16_t)(b<-32768?-32768:(b>32767?32767:b)); } *d=o; break;
                case 0xD5: for(int k=0;k<8;++k) d->i16[k]=(int16_t)((int32_t)d->i16[k]*(int32_t)s.i16[k]); break;
                case 0xE4: for(int k=0;k<8;++k) d->u16[k]=(uint16_t)(((uint32_t)d->u16[k]*(uint32_t)s.u16[k])>>16); break;
                case 0xE5: for(int k=0;k<8;++k) d->i16[k]=(int16_t)(((int32_t)d->i16[k]*(int32_t)s.i16[k])>>16); break;
                case 0xF4: { uint64_t p0=(uint64_t)d->u32[0]*(uint64_t)s.u32[0]; uint64_t p1=(uint64_t)d->u32[2]*(uint64_t)s.u32[2]; d->u64[0]=p0; d->u64[1]=p1; break; }
                case 0xF5: for(int k=0;k<4;++k) d->i32[k]=(int32_t)o.i16[2*k]*(int32_t)s.i16[2*k]+(int32_t)o.i16[2*k+1]*(int32_t)s.i16[2*k+1]; break;
                case 0xE0: for(int k=0;k<16;++k) d->u8[k]=(uint8_t)(((uint32_t)d->u8[k]+s.u8[k]+1u)>>1); break;
                case 0xE3: for(int k=0;k<8;++k) d->u16[k]=(uint16_t)(((uint32_t)d->u16[k]+s.u16[k]+1u)>>1); break;
                case 0xDE: for(int k=0;k<16;++k) if(s.u8[k]>d->u8[k]) d->u8[k]=s.u8[k]; break;
                case 0xDA: for(int k=0;k<16;++k) if(s.u8[k]<d->u8[k]) d->u8[k]=s.u8[k]; break;
                case 0xEA: for(int k=0;k<8;++k) if(s.i16[k]<d->i16[k]) d->i16[k]=s.i16[k]; break;
                case 0xF6: {
                    uint16_t s0=0,s1=0;
                    for(int k=0;k<8;++k){ int df=(int)d->u8[k]-s.u8[k]; s0+=(uint16_t)(df<0?-df:df); }
                    for(int k=8;k<16;++k){ int df=(int)d->u8[k]-s.u8[k]; s1+=(uint16_t)(df<0?-df:df); }
                    d->u64[0]=s0; d->u64[1]=s1; break;
                }
                case 0xD1: { uint64_t sh=s.u64[0]; for(int k=0;k<8;++k) d->u16[k]=(sh>=16u)?0u:(uint16_t)(d->u16[k]>>sh); break; }
                case 0xD2: { uint64_t sh=s.u64[0]; for(int k=0;k<4;++k) d->u32[k]=(sh>=32u)?0u:(d->u32[k]>>sh); break; }
                case 0xD3: { uint64_t sh=s.u64[0]; for(int k=0;k<2;++k) d->u64[k]=(sh>=64u)?0u:(d->u64[k]>>sh); break; }
                case 0xE1: { uint64_t sh=s.u64[0]; for(int k=0;k<8;++k) d->i16[k]=(sh>=16u)?(d->i16[k]<0?-1:0):(int16_t)(d->i16[k]>>sh); break; }
                case 0xE2: { uint64_t sh=s.u64[0]; for(int k=0;k<4;++k) d->i32[k]=(sh>=32u)?(d->i32[k]<0?-1:0):(d->i32[k]>>sh); break; }
                case 0xF1: { uint64_t sh=s.u64[0]; for(int k=0;k<8;++k) d->u16[k]=(sh>=16u)?0u:(uint16_t)(d->u16[k]<<sh); break; }
                case 0xF2: { uint64_t sh=s.u64[0]; for(int k=0;k<4;++k) d->u32[k]=(sh>=32u)?0u:(d->u32[k]<<sh); break; }
                case 0xF3: { uint64_t sh=s.u64[0]; for(int k=0;k<2;++k) d->u64[k]=(sh>=64u)?0u:(d->u64[k]<<sh); break; }
                case 0xF7: for(int k=0;k<16;++k) if(s.u8[k]&0x80u) zc_wr8(c->mem, seg_base+c->edi+(uint32_t)k, d->u8[k]); break;
                case 0x60: for(int k=0;k<8; ++k){ o.u8[2*k]=d->u8[k]; o.u8[2*k+1]=s.u8[k]; } *d=o; break;
                case 0x61: for(int k=0;k<4; ++k){ o.u16[2*k]=d->u16[k]; o.u16[2*k+1]=s.u16[k]; } *d=o; break;
                case 0x62: for(int k=0;k<2; ++k){ o.u32[2*k]=d->u32[k]; o.u32[2*k+1]=s.u32[k]; } *d=o; break;
                case 0x6C: o.u64[0]=d->u64[0]; o.u64[1]=s.u64[0]; *d=o; break;
                case 0x68: for(int k=0;k<8; ++k){ o.u8[2*k]=d->u8[8+k]; o.u8[2*k+1]=s.u8[8+k]; } *d=o; break;
                case 0x69: for(int k=0;k<4; ++k){ o.u16[2*k]=d->u16[4+k]; o.u16[2*k+1]=s.u16[4+k]; } *d=o; break;
                case 0x6A: for(int k=0;k<2; ++k){ o.u32[2*k]=d->u32[2+k]; o.u32[2*k+1]=s.u32[2+k]; } *d=o; break;
                case 0x6D: o.u64[0]=d->u64[1]; o.u64[1]=s.u64[1]; *d=o; break;
            }
            return 0;
        }
        case 0xEE: { /* PMAXSW */
            ModRM m = decode_modrm(c, p, len, seg_base);
            ZcXmmReg s = rd_xmm_m128(c, &m);
            for (int k = 0; k < 8; ++k) {
                if (s.i16[k] > c->xmm[m.reg].i16[k]) c->xmm[m.reg].i16[k] = s.i16[k];
            }
            return 0;
        }
        default:
            return -1;
    }
}

int zc_x86_exec_one(ZcCpu *c) {
    uint32_t eip0 = c->eip;
    const uint8_t *p = c->mem + eip0;
    uint32_t len = 0;

    int opsize16 = 0;
    uint8_t rep_pfx = 0;
    uint32_t seg_base = 0;

    /* Prefixes */
    for (;;) {
        uint8_t b = p[len];
        if (b == 0x66u) { opsize16 = 1; len++; }
        else if (b == 0x67u) { len++; } /* ignored 16-bit addr override in flat 32 */
        else if (b == 0xF2u || b == 0xF3u) { rep_pfx = b; len++; }
        else if (b == 0x64u) { seg_base = c->teb_va; len++; }
        else if (b == 0x26u || b == 0x2Eu || b == 0x36u || b == 0x3Eu || b == 0x65u || b == 0xF0u) { len++; }
        else break;
        if (len > 15u) return -1;
    }

    uint8_t op = p[len++];
    c->insns_executed++;

    /* 0F two-byte instructions */
    if (op == 0x0Fu) {
        int r0f = exec_0f(c, p, &len, opsize16, rep_pfx, seg_base);
        if (r0f < 0) {
            snprintf(c->fault_msg, sizeof(c->fault_msg), "Unknown 0F op 0x%02x @ 0x%08x", p[len-1], eip0);
            return -1;
        }
        if (r0f == 0) c->eip = eip0 + len;
        return 0;
    }

    /* Main ALU 00..3F: op_type = (op >> 3) & 7 */
    if (op < 0x40u && (op & 7u) < 6u) {
        int alu = (op >> 3) & 7;
        uint8_t sub = op & 7u;
        if (sub == 0u) {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            wr_rm8(c, &m, alu_op8(c, alu, rd_rm8(c, &m), get_reg8(c, m.reg)));
        } else if (sub == 1u) {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            if (opsize16) wr_rm16(c, &m, alu_op16(c, alu, rd_rm16(c, &m), get_reg16(c, m.reg)));
            else          wr_rm32(c, &m, alu_op32(c, alu, rd_rm32(c, &m), get_reg32(c, m.reg)));
        } else if (sub == 2u) {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            set_reg8(c, m.reg, alu_op8(c, alu, get_reg8(c, m.reg), rd_rm8(c, &m)));
        } else if (sub == 3u) {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            if (opsize16) set_reg16(c, m.reg, alu_op16(c, alu, get_reg16(c, m.reg), rd_rm16(c, &m)));
            else          set_reg32(c, m.reg, alu_op32(c, alu, get_reg32(c, m.reg), rd_rm32(c, &m)));
        } else if (sub == 4u) {
            uint8_t imm = p[len++];
            set_reg8(c, 0, alu_op8(c, alu, get_reg8(c, 0), imm));
        } else { /* sub == 5u */
            if (opsize16) { uint16_t imm = zc_rd16(p, len); len += 2u; set_reg16(c, 0, alu_op16(c, alu, get_reg16(c, 0), imm)); }
            else          { uint32_t imm = zc_rd32(p, len); len += 4u; set_reg32(c, 0, alu_op32(c, alu, get_reg32(c, 0), imm)); }
        }
        c->eip = eip0 + len;
        return 0;
    }

    /* INC/DEC/PUSH/POP r32 (0x40..0x5F) */
    if (op >= 0x40u && op <= 0x47u) {
        int r = op & 7u;
        if (opsize16) set_reg16(c, r, zc_inc16(c, get_reg16(c, r)));
        else          set_reg32(c, r, zc_inc32(c, get_reg32(c, r)));
        c->eip = eip0 + len; return 0;
    }
    if (op >= 0x48u && op <= 0x4Fu) {
        int r = op & 7u;
        if (opsize16) set_reg16(c, r, zc_dec16(c, get_reg16(c, r)));
        else          set_reg32(c, r, zc_dec32(c, get_reg32(c, r)));
        c->eip = eip0 + len; return 0;
    }
    if (op >= 0x50u && op <= 0x57u) {
        zc_push32(c, get_reg32(c, op & 7u));
        c->eip = eip0 + len; return 0;
    }
    if (op >= 0x58u && op <= 0x5Fu) {
        set_reg32(c, op & 7u, zc_pop32(c));
        c->eip = eip0 + len; return 0;
    }
    /* Jcc rel8 (0x70..0x7F) */
    if ((op & 0xF0u) == 0x70u) {
        int8_t rel = (int8_t)p[len++];
        uint32_t fall = eip0 + len;
        c->eip = zc_cc(c, op & 0x0Fu) ? (fall + (uint32_t)(int32_t)rel) : fall;
        return 0;
    }
    /* MOV r, imm (0xB0..0xBF) */
    if (op >= 0xB0u && op <= 0xB7u) {
        set_reg8(c, op & 7u, p[len++]);
        c->eip = eip0 + len; return 0;
    }
    if (op >= 0xB8u && op <= 0xBFu) {
        if (opsize16) { set_reg16(c, op & 7u, zc_rd16(p, len)); len += 2u; }
        else          { set_reg32(c, op & 7u, zc_rd32(p, len)); len += 4u; }
        c->eip = eip0 + len; return 0;
    }
    /* x87 FPU (0xD8..0xDF) */
    if (op >= 0xD8u && op <= 0xDFu) {
        ModRM m = decode_modrm(c, p, &len, seg_base);
        if (exec_x87(c, op, &m) != 0) {
            snprintf(c->fault_msg, sizeof(c->fault_msg), "Unsupported x87 %02X /%u @ 0x%08x", op, m.reg, eip0);
            return -1;
        }
        c->eip = eip0 + len;
        return 0;
    }

    switch (op) {
        case 0x60: { /* PUSHAD */
            uint32_t sp = c->esp;
            zc_push32(c, c->eax); zc_push32(c, c->ecx); zc_push32(c, c->edx); zc_push32(c, c->ebx);
            zc_push32(c, sp);     zc_push32(c, c->ebp); zc_push32(c, c->esi); zc_push32(c, c->edi);
            break;
        }
        case 0x61: { /* POPAD */
            c->edi = zc_pop32(c); c->esi = zc_pop32(c); c->ebp = zc_pop32(c); (void)zc_pop32(c);
            c->ebx = zc_pop32(c); c->edx = zc_pop32(c); c->ecx = zc_pop32(c); c->eax = zc_pop32(c);
            break;
        }
        case 0x68: { uint32_t imm = zc_rd32(p, len); len += 4u; zc_push32(c, imm); break; }
        case 0x6A: { uint32_t imm = (uint32_t)(int32_t)(int8_t)p[len++]; zc_push32(c, imm); break; }
        case 0x69: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            if (opsize16) { int16_t imm = (int16_t)zc_rd16(p, len); len += 2u; set_reg16(c, m.reg, zc_imul16(c, (int16_t)rd_rm16(c, &m), imm)); }
            else          { int32_t imm = (int32_t)zc_rd32(p, len); len += 4u; set_reg32(c, m.reg, zc_imul32(c, (int32_t)rd_rm32(c, &m), imm)); }
            break;
        }
        case 0x6B: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            int32_t imm = (int8_t)p[len++];
            if (opsize16) set_reg16(c, m.reg, zc_imul16(c, (int16_t)rd_rm16(c, &m), (int16_t)imm));
            else          set_reg32(c, m.reg, zc_imul32(c, (int32_t)rd_rm32(c, &m), imm));
            break;
        }
        case 0x80: case 0x82: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            uint8_t imm = p[len++];
            wr_rm8(c, &m, alu_op8(c, m.reg, rd_rm8(c, &m), imm));
            break;
        }
        case 0x81: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            if (opsize16) { uint16_t imm = zc_rd16(p, len); len += 2u; wr_rm16(c, &m, alu_op16(c, m.reg, rd_rm16(c, &m), imm)); }
            else          { uint32_t imm = zc_rd32(p, len); len += 4u; wr_rm32(c, &m, alu_op32(c, m.reg, rd_rm32(c, &m), imm)); }
            break;
        }
        case 0x83: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            uint32_t imm = (uint32_t)(int32_t)(int8_t)p[len++];
            if (opsize16) wr_rm16(c, &m, alu_op16(c, m.reg, rd_rm16(c, &m), (uint16_t)imm));
            else          wr_rm32(c, &m, alu_op32(c, m.reg, rd_rm32(c, &m), imm));
            break;
        }
        case 0x84: { ModRM m = decode_modrm(c, p, &len, seg_base); zc_and8(c, rd_rm8(c, &m), get_reg8(c, m.reg)); break; }
        case 0x85: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            if (opsize16) zc_and16(c, rd_rm16(c, &m), get_reg16(c, m.reg));
            else          zc_and32(c, rd_rm32(c, &m), get_reg32(c, m.reg));
            break;
        }
        case 0x86: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            uint8_t d = rd_rm8(c, &m); wr_rm8(c, &m, get_reg8(c, m.reg)); set_reg8(c, m.reg, d);
            break;
        }
        case 0x87: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            if (opsize16) { uint16_t d = rd_rm16(c, &m); wr_rm16(c, &m, get_reg16(c, m.reg)); set_reg16(c, m.reg, d); }
            else          { uint32_t d = rd_rm32(c, &m); wr_rm32(c, &m, get_reg32(c, m.reg)); set_reg32(c, m.reg, d); }
            break;
        }
        case 0x88: { ModRM m = decode_modrm(c, p, &len, seg_base); wr_rm8(c, &m, get_reg8(c, m.reg)); break; }
        case 0x89: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            if (opsize16) wr_rm16(c, &m, get_reg16(c, m.reg)); else wr_rm32(c, &m, get_reg32(c, m.reg));
            break;
        }
        case 0x8A: { ModRM m = decode_modrm(c, p, &len, seg_base); set_reg8(c, m.reg, rd_rm8(c, &m)); break; }
        case 0x8B: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            if (opsize16) set_reg16(c, m.reg, rd_rm16(c, &m)); else set_reg32(c, m.reg, rd_rm32(c, &m));
            break;
        }
        case 0x8C: { /* MOV r/m16, Sreg */
            static const uint16_t sreg_vals[8] = { 0x23u, 0x1Bu, 0x23u, 0x23u, 0x3Bu, 0x00u, 0x00u, 0x00u };
            ModRM m = decode_modrm(c, p, &len, seg_base);
            uint16_t sel = sreg_vals[m.reg & 7u];
            if (m.is_mem) zc_wr16(c->mem, m.ea, sel);
            else if (opsize16) set_reg16(c, m.rm, sel);
            else set_reg32(c, m.rm, (uint32_t)sel);
            break;
        }
        case 0x8D: { /* LEA */
            ModRM m = decode_modrm(c, p, &len, 0u);
            set_reg32(c, m.reg, m.ea);
            break;
        }
        case 0x8E: { /* MOV Sreg, r/m16 */
            ModRM m = decode_modrm(c, p, &len, seg_base);
            (void)rd_rm16(c, &m);
            break;
        }
        case 0x8F: { /* POP r/m32 */
            ModRM m = decode_modrm(c, p, &len, seg_base);
            wr_rm32(c, &m, zc_pop32(c));
            break;
        }
        case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: {
            int r = op & 7u;
            if (r != 0) { uint32_t t = c->eax; c->eax = get_reg32(c, r); set_reg32(c, r, t); }
            break;
        }
        case 0x98: { /* CWDE / CBW */
            if (opsize16) set_reg16(c, 0, (uint16_t)(int16_t)(int8_t)(c->eax & 0xFFu));
            else          c->eax = (uint32_t)(int32_t)(int16_t)(c->eax & 0xFFFFu);
            break;
        }
        case 0x99: c->edx = ((int32_t)c->eax < 0) ? 0xFFFFFFFFu : 0u; break; /* CDQ */
        case 0x9B: break; /* WAIT/FWAIT */
        case 0x9C: zc_push32(c, zc_pack_eflags(c)); break;
        case 0x9D: zc_unpack_eflags(c, zc_pop32(c)); break;
        case 0x9E: { /* SAHF */
            uint8_t ah = (uint8_t)((c->eax >> 8) & 0xFFu);
            c->cf = ah & 1u; c->pf = (ah >> 2) & 1u; c->af = (ah >> 4) & 1u; c->zf = (ah >> 6) & 1u; c->sf = (ah >> 7) & 1u;
            break;
        }
        case 0x9F: { /* LAHF */
            uint8_t ah = (uint8_t)(0x02u | c->cf | (c->pf<<2) | (c->af<<4) | (c->zf<<6) | (c->sf<<7));
            c->eax = (c->eax & 0xFFFF00FFu) | ((uint32_t)ah << 8);
            break;
        }
        case 0xA0: { uint32_t va = zc_rd32(p, len) + seg_base; len += 4u; set_reg8(c, 0, zc_rd8(c->mem, va)); break; }
        case 0xA1: { uint32_t va = zc_rd32(p, len) + seg_base; len += 4u;
            if (opsize16) set_reg16(c, 0, zc_rd16(c->mem, va)); else c->eax = zc_rd32(c->mem, va); break; }
        case 0xA2: { uint32_t va = zc_rd32(p, len) + seg_base; len += 4u; zc_wr8(c->mem, va, (uint8_t)c->eax); break; }
        case 0xA3: { uint32_t va = zc_rd32(p, len) + seg_base; len += 4u;
            if (opsize16) zc_wr16(c->mem, va, (uint16_t)c->eax); else zc_wr32(c->mem, va, c->eax); break; }
        case 0xA4: { /* MOVSB */
            int step = c->df ? -1 : 1;
            uint32_t cnt = rep_pfx ? c->ecx : 1u;
            if (rep_pfx && step == 1 && cnt > 0 && (c->edi >= c->esi + cnt || c->esi >= c->edi + cnt)) {
                memcpy(c->mem + c->edi, c->mem + c->esi, cnt);
                c->edi += cnt; c->esi += cnt; c->ecx = 0;
            } else {
                while (cnt--) { zc_wr8(c->mem, c->edi, zc_rd8(c->mem, c->esi)); c->edi += (uint32_t)step; c->esi += (uint32_t)step; }
                if (rep_pfx) c->ecx = 0;
            }
            break;
        }
        case 0xA5: { /* MOVSD / MOVSW */
            uint32_t sz = opsize16 ? 2u : 4u;
            int step = c->df ? -(int)sz : (int)sz;
            uint32_t cnt = rep_pfx ? c->ecx : 1u;
            if (rep_pfx && step > 0 && cnt > 0 &&
                ((uint64_t)c->edi >= (uint64_t)c->esi + (uint64_t)cnt * sz || (uint64_t)c->esi >= (uint64_t)c->edi + (uint64_t)cnt * sz)) {
                memcpy(c->mem + c->edi, c->mem + c->esi, (size_t)cnt * sz);
                c->edi += cnt * sz; c->esi += cnt * sz; c->ecx = 0;
            } else {
                while (cnt--) {
                    if (sz == 2u) zc_wr16(c->mem, c->edi, zc_rd16(c->mem, c->esi));
                    else          zc_wr32(c->mem, c->edi, zc_rd32(c->mem, c->esi));
                    c->edi += (uint32_t)step; c->esi += (uint32_t)step;
                }
                if (rep_pfx) c->ecx = 0;
            }
            break;
        }
        case 0xA6: { /* CMPSB */
            int step = c->df ? -1 : 1;
            uint32_t cnt = rep_pfx ? c->ecx : 1u;
            while (cnt--) {
                uint8_t a = zc_rd8(c->mem, c->esi), b = zc_rd8(c->mem, c->edi);
                zc_sub8(c, a, b); c->esi += (uint32_t)step; c->edi += (uint32_t)step;
                if (rep_pfx) { c->ecx--; if (rep_pfx == 0xF3u && !c->zf) break; if (rep_pfx == 0xF2u && c->zf) break; }
            }
            break;
        }
        case 0xA7: { /* CMPSD / CMPSW */
            uint32_t sz = opsize16 ? 2u : 4u;
            int step = c->df ? -(int)sz : (int)sz;
            uint32_t cnt = rep_pfx ? c->ecx : 1u;
            while (cnt--) {
                if (sz == 2u) zc_sub16(c, zc_rd16(c->mem, c->esi), zc_rd16(c->mem, c->edi));
                else          zc_sub32(c, zc_rd32(c->mem, c->esi), zc_rd32(c->mem, c->edi));
                c->esi += (uint32_t)step; c->edi += (uint32_t)step;
                if (rep_pfx) { c->ecx--; if (rep_pfx == 0xF3u && !c->zf) break; if (rep_pfx == 0xF2u && c->zf) break; }
            }
            break;
        }
        case 0xA8: zc_and8(c, (uint8_t)c->eax, p[len++]); break;
        case 0xA9:
            if (opsize16) { zc_and16(c, (uint16_t)c->eax, zc_rd16(p, len)); len += 2u; }
            else          { zc_and32(c, c->eax, zc_rd32(p, len)); len += 4u; }
            break;
        case 0xAA: { /* STOSB */
            int step = c->df ? -1 : 1;
            uint32_t cnt = rep_pfx ? c->ecx : 1u;
            uint8_t al = (uint8_t)c->eax;
            if (rep_pfx && step == 1 && cnt > 0) {
                memset(c->mem + c->edi, al, cnt); c->edi += cnt; c->ecx = 0;
            } else {
                while (cnt--) { zc_wr8(c->mem, c->edi, al); c->edi += (uint32_t)step; }
                if (rep_pfx) c->ecx = 0;
            }
            break;
        }
        case 0xAB: { /* STOSD / STOSW */
            uint32_t sz = opsize16 ? 2u : 4u;
            int step = c->df ? -(int)sz : (int)sz;
            uint32_t cnt = rep_pfx ? c->ecx : 1u;
            while (cnt--) {
                if (sz == 2u) zc_wr16(c->mem, c->edi, (uint16_t)c->eax);
                else          zc_wr32(c->mem, c->edi, c->eax);
                c->edi += (uint32_t)step;
            }
            if (rep_pfx) c->ecx = 0;
            break;
        }
        case 0xAD: { uint32_t step = c->df ? (uint32_t)-4 : 4u; c->eax = zc_rd32(c->mem, c->esi); c->esi += step; break; }
        case 0xAE: { /* SCASB */
            int step = c->df ? -1 : 1;
            uint32_t cnt = rep_pfx ? c->ecx : 1u;
            uint8_t al = (uint8_t)c->eax;
            while (cnt--) {
                zc_sub8(c, al, zc_rd8(c->mem, c->edi)); c->edi += (uint32_t)step;
                if (rep_pfx) { c->ecx--; if (rep_pfx == 0xF3u && !c->zf) break; if (rep_pfx == 0xF2u && c->zf) break; }
            }
            break;
        }
        case 0xAF: { /* SCASD */
            int step = c->df ? -4 : 4;
            uint32_t cnt = rep_pfx ? c->ecx : 1u;
            while (cnt--) {
                zc_sub32(c, c->eax, zc_rd32(c->mem, c->edi)); c->edi += (uint32_t)step;
                if (rep_pfx) { c->ecx--; if (rep_pfx == 0xF3u && !c->zf) break; if (rep_pfx == 0xF2u && c->zf) break; }
            }
            break;
        }
        case 0xC0: { ModRM m = decode_modrm(c, p, &len, seg_base); uint8_t cnt = p[len++]; wr_rm8(c, &m, shift_op8(c, m.reg, rd_rm8(c, &m), cnt)); break; }
        case 0xC1: {
            ModRM m = decode_modrm(c, p, &len, seg_base); uint8_t cnt = p[len++];
            if (opsize16) wr_rm16(c, &m, shift_op16(c, m.reg, rd_rm16(c, &m), cnt));
            else          wr_rm32(c, &m, shift_op32(c, m.reg, rd_rm32(c, &m), cnt));
            break;
        }
        case 0xC2: { uint16_t imm = zc_rd16(p, len); c->eip = zc_pop32(c); c->esp += imm; return 0; }
        case 0xC3: { c->eip = zc_pop32(c); return 0; }
        case 0xC6: { ModRM m = decode_modrm(c, p, &len, seg_base); wr_rm8(c, &m, p[len++]); break; }
        case 0xC7: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            if (opsize16) { uint16_t imm = zc_rd16(p, len); len += 2u; wr_rm16(c, &m, imm); }
            else          { uint32_t imm = zc_rd32(p, len); len += 4u; wr_rm32(c, &m, imm); }
            break;
        }
        case 0xC8: { /* ENTER */
            uint16_t alloc = zc_rd16(p, len); uint8_t lvl = p[len + 2u] & 31u; len += 3u;
            zc_push32(c, c->ebp); uint32_t ft = c->esp;
            if (lvl > 0) { for (uint8_t i = 1; i < lvl; ++i) { c->ebp -= 4u; zc_push32(c, zc_rd32(c->mem, c->ebp)); } zc_push32(c, ft); }
            c->ebp = ft; c->esp -= alloc;
            break;
        }
        case 0xC9: { c->esp = c->ebp; c->ebp = zc_pop32(c); break; } /* LEAVE */
        case 0xCC: { c->stop_flag = 1; snprintf(c->fault_msg, sizeof(c->fault_msg), "INT3 @ 0x%08x", eip0); return -1; }
        case 0xD0: { ModRM m = decode_modrm(c, p, &len, seg_base); wr_rm8(c, &m, shift_op8(c, m.reg, rd_rm8(c, &m), 1)); break; }
        case 0xD1: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            if (opsize16) wr_rm16(c, &m, shift_op16(c, m.reg, rd_rm16(c, &m), 1));
            else          wr_rm32(c, &m, shift_op32(c, m.reg, rd_rm32(c, &m), 1));
            break;
        }
        case 0xD2: { ModRM m = decode_modrm(c, p, &len, seg_base); wr_rm8(c, &m, shift_op8(c, m.reg, rd_rm8(c, &m), (uint8_t)c->ecx)); break; }
        case 0xD3: {
            ModRM m = decode_modrm(c, p, &len, seg_base); uint8_t cnt = (uint8_t)c->ecx;
            if (opsize16) wr_rm16(c, &m, shift_op16(c, m.reg, rd_rm16(c, &m), cnt));
            else          wr_rm32(c, &m, shift_op32(c, m.reg, rd_rm32(c, &m), cnt));
            break;
        }
        case 0xD7: { c->eax = (c->eax & 0xFFFFFF00u) | zc_rd8(c->mem, c->ebx + (c->eax & 0xFFu) + seg_base); break; } /* XLATB */
        case 0xE0: case 0xE1: case 0xE2: { /* LOOPNE/LOOPE/LOOP */
            int8_t rel = (int8_t)p[len++];
            c->ecx--;
            int take = (c->ecx != 0);
            if (op == 0xE0) take = take && !c->zf;
            else if (op == 0xE1) take = take && c->zf;
            c->eip = take ? (eip0 + len + (uint32_t)(int32_t)rel) : (eip0 + len);
            return 0;
        }
        case 0xE3: { int8_t rel = (int8_t)p[len++]; c->eip = (c->ecx == 0) ? (eip0 + len + (uint32_t)(int32_t)rel) : (eip0 + len); return 0; }
        case 0xE8: { /* CALL rel32 */
            int32_t rel = (int32_t)zc_rd32(p, len); len += 4u;
            uint32_t ret = eip0 + len;
            zc_push32(c, ret);
            c->eip = ret + (uint32_t)rel;
            return 0;
        }
        case 0xE9: { int32_t rel = (int32_t)zc_rd32(p, len); len += 4u; c->eip = eip0 + len + (uint32_t)rel; return 0; }
        case 0xEB: { int8_t rel = (int8_t)p[len++]; c->eip = eip0 + len + (uint32_t)(int32_t)rel; return 0; }
        case 0xF5: c->cf = !c->cf; break; /* CMC */
        case 0xF6: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            uint8_t d = rd_rm8(c, &m);
            switch (m.reg) {
                case 0: case 1: zc_and8(c, d, p[len++]); break;
                case 2: wr_rm8(c, &m, ~d); break;
                case 3: wr_rm8(c, &m, zc_sub8(c, 0, d)); break;
                case 4: { uint16_t p2 = (uint16_t)(c->eax & 0xFFu) * d; c->eax = (c->eax & 0xFFFF0000u) | p2; c->cf = c->of = ((p2 >> 8) != 0); break; }
                case 5: { int16_t p2 = (int8_t)c->eax * (int8_t)d; c->eax = (c->eax & 0xFFFF0000u) | (uint16_t)p2; c->cf = c->of = (p2 != (int8_t)p2); break; }
                case 6: { uint16_t num = (uint16_t)c->eax; if (d) { set_reg8(c, 0, (uint8_t)(num / d)); set_reg8(c, 4, (uint8_t)(num % d)); } break; }
                case 7: { int16_t num = (int16_t)c->eax; if (d) { set_reg8(c, 0, (uint8_t)(int8_t)(num / (int8_t)d)); set_reg8(c, 4, (uint8_t)(int8_t)(num % (int8_t)d)); } break; }
            }
            break;
        }
        case 0xF7: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            if (opsize16) {
                uint16_t d = rd_rm16(c, &m);
                switch (m.reg) {
                    case 0: case 1: zc_and16(c, d, zc_rd16(p, len)); len += 2u; break;
                    case 2: wr_rm16(c, &m, ~d); break;
                    case 3: wr_rm16(c, &m, zc_sub16(c, 0, d)); break;
                    case 4: { uint32_t pr = (uint32_t)(uint16_t)c->eax * d; set_reg16(c,0,(uint16_t)pr); set_reg16(c,2,(uint16_t)(pr>>16)); c->cf=c->of=((pr>>16)!=0); break; }
                    case 5: { int32_t pr = (int32_t)(int16_t)c->eax * (int16_t)d; set_reg16(c,0,(uint16_t)pr); set_reg16(c,2,(uint16_t)(pr>>16)); c->cf=c->of=(pr!=(int16_t)pr); break; }
                    case 6: if (d) { uint32_t num=((uint32_t)(uint16_t)c->edx<<16)|(uint16_t)c->eax; set_reg16(c,0,(uint16_t)(num/d)); set_reg16(c,2,(uint16_t)(num%d)); } break;
                    case 7: if (d) { int32_t num=(int32_t)(((uint32_t)(uint16_t)c->edx<<16)|(uint16_t)c->eax); set_reg16(c,0,(uint16_t)(num/(int16_t)d)); set_reg16(c,2,(uint16_t)(num%(int16_t)d)); } break;
                }
            } else {
                uint32_t d = rd_rm32(c, &m);
                switch (m.reg) {
                    case 0: case 1: zc_and32(c, d, zc_rd32(p, len)); len += 4u; break;
                    case 2: wr_rm32(c, &m, ~d); break;
                    case 3: wr_rm32(c, &m, zc_sub32(c, 0, d)); break;
                    case 4: { uint64_t pr = (uint64_t)c->eax * d; c->eax=(uint32_t)pr; c->edx=(uint32_t)(pr>>32); c->cf=c->of=(c->edx!=0); break; }
                    case 5: { int64_t pr = (int64_t)(int32_t)c->eax * (int64_t)(int32_t)d; c->eax=(uint32_t)pr; c->edx=(uint32_t)((uint64_t)pr>>32); c->cf=c->of=(pr!=(int64_t)(int32_t)pr); break; }
                    case 6: if (d) { uint64_t num=((uint64_t)c->edx<<32)|c->eax; c->eax=(uint32_t)(num/d); c->edx=(uint32_t)(num%d); } break;
                    case 7: if (d) { int64_t num=(int64_t)(((uint64_t)c->edx<<32)|c->eax); c->eax=(uint32_t)(num/(int32_t)d); c->edx=(uint32_t)(num%(int32_t)d); } break;
                }
            }
            break;
        }
        case 0xF8: c->cf = 0; break;
        case 0xF9: c->cf = 1; break;
        case 0xFC: c->df = 0; break;
        case 0xFD: c->df = 1; break;
        case 0xFE: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            uint8_t d = rd_rm8(c, &m);
            if (m.reg == 0) wr_rm8(c, &m, zc_inc8(c, d));
            else if (m.reg == 1) wr_rm8(c, &m, zc_dec8(c, d));
            else return -1;
            break;
        }
        case 0xFF: {
            ModRM m = decode_modrm(c, p, &len, seg_base);
            switch (m.reg) {
                case 0: wr_rm32(c, &m, zc_inc32(c, rd_rm32(c, &m))); break;
                case 1: wr_rm32(c, &m, zc_dec32(c, rd_rm32(c, &m))); break;
                case 2: { uint32_t target = rd_rm32(c, &m); zc_push32(c, eip0 + len); c->eip = target; return 0; }
                case 4: { c->eip = rd_rm32(c, &m); return 0; }
                case 6: zc_push32(c, rd_rm32(c, &m)); break;
                default:
                    snprintf(c->fault_msg, sizeof(c->fault_msg), "Unknown FF /%u @ 0x%08x", m.reg, eip0);
                    return -1;
            }
            break;
        }
        default:
            snprintf(c->fault_msg, sizeof(c->fault_msg), "Unknown opcode 0x%02x @ 0x%08x", op, eip0);
            return -1;
    }

    c->eip = eip0 + len;
    return 0;
}

/* =========================================================================
 * Native AOT <-> Patch Executor Dispatch Loop
 * ========================================================================= */
static inline int can_run_aot(const ZcCpu *c, uint32_t va, ZcAotFn *out_fn) {
    ZcAotFn fn = zc_aot_lookup(va);
    if (!fn) return 0;
    /* Native C hooks (e.g. WebP / Blitter ARM64 binary injection) are checked by exact VA */
    if (!zc_aot_is_native_hook(va) && zc_arena_is_va_patched(c->arena, va)) {
        return 0;
    }
    *out_fn = fn;
    return 1;
}

static int check_exec_ip(const ZcCpu *c, uint32_t ip) {
    static __thread uint32_t ring[32];
    static __thread uint32_t ring_idx = 0;
    if (ip < 0x1000u) {
        ZC_LOGE(TAG, "JUMP TO LOW VA 0x%08x ESP=0x%08x EBP=0x%08x; last 20 EIPs:", ip, c->esp, c->ebp);
        for (int k = 0; k < 20; ++k) {
            ZC_LOGE(TAG, "  [-%2d] 0x%08x", 20 - k, ring[(ring_idx - 20u + (uint32_t)k) & 31u]);
        }
        return -1;
    }
    ring[(ring_idx++) & 31u] = ip;
    return 0;
}

int zc_x86_run_patch_or_fallback(ZcCpu *c, uint64_t max_insns) {
    uint64_t steps = 0;
    while (!c->stop_flag) {
        uint32_t ip = c->eip;
        if (check_exec_ip(c, ip) != 0) return -1;
        if (ip >= ZC_GUEST_EXIT_SENTINEL && ip < ZC_GUEST_SENTINEL_END) return 0;
        if (ip >= ZC_GUEST_STUB_BASE && ip < ZC_GUEST_STUB_BASE + ZC_GUEST_STUB_SIZE) {
            if (zc_win32_native_handle_stub(c->shim, c, ip) != 0) return -1;
            continue;
        }
        ZcAotFn fn = NULL;
        if (can_run_aot(c, ip, &fn)) {
            return 0;
        }
        if (zc_x86_exec_one(c) != 0) {
            ZC_LOGE(TAG, "x86 exec fault: %s", c->fault_msg);
            c->fault_code = -1;
            return -1;
        }
        steps++;
        if (max_insns > 0 && steps >= max_insns) return 0;
    }
    return 0;
}

void zc_call_va(ZcCpu *c, uint32_t target_va, uint32_t expected_ret_va, uint32_t min_unwind_esp) {
    c->eip = target_va;
    c->call_depth++;
    while (!c->stop_flag) {
        uint32_t ip = c->eip;
        if (ip == expected_ret_va) break;
        if (c->esp >= min_unwind_esp) break; /* stack unwound past caller (SEH/longjmp) */
        if (ip >= ZC_GUEST_EXIT_SENTINEL && ip < ZC_GUEST_SENTINEL_END) break;
        if (check_exec_ip(c, ip) != 0) { c->fault_code = -1; break; }

        if (ip >= ZC_GUEST_STUB_BASE && ip < ZC_GUEST_STUB_BASE + ZC_GUEST_STUB_SIZE) {
            if (zc_win32_native_handle_stub(c->shim, c, ip) != 0) {
                c->fault_code = -1;
                break;
            }
            continue;
        }

        ZcAotFn fn = NULL;
        if (can_run_aot(c, ip, &fn)) {
#ifdef ZC_HOST_CLI
            __atomic_add_fetch(&g_prof_aot_calls, 1ULL, __ATOMIC_RELAXED);
            uint64_t _ins0 = c->insns_executed;
#endif
            fn(c);
#ifdef ZC_HOST_CLI
            prof_add(g_prof_aot_bins, 2047u, ip, c->insns_executed - _ins0);
#endif
            if (!c->stop_flag && c->fault_code == 0 && c->eip == ip) {
#ifdef ZC_HOST_CLI
                __atomic_add_fetch(&g_prof_self_yields, 1ULL, __ATOMIC_RELAXED);
                prof_record(g_prof_yield_bins, 255u, ip);
#endif
                if (zc_x86_exec_one(c) != 0) {
                    ZC_LOGE(TAG, "x86 self-yield fault @ 0x%08x (tid=%u ESP=0x%08x): %s",
                            ip, c->thread_idx, c->esp, c->fault_msg);
                    c->fault_code = -1;
                    break;
                }
            }
            continue;
        }

        if (zc_aot_run(c, 0u, expected_ret_va, min_unwind_esp) > 0) {
            continue;
        }

#ifdef ZC_HOST_CLI
        __atomic_add_fetch(&g_prof_interp_insns, 1ULL, __ATOMIC_RELAXED);
        prof_record(g_prof_interp_bins, 1023u, ip & ~0x3Fu);
#endif
        if (zc_x86_exec_one(c) != 0) {
            ZC_LOGE(TAG, "x86 fallback fault @ 0x%08x (tid=%u ESP=0x%08x EBP=0x%08x EAX=0x%08x): %s",
                    ip, c->thread_idx, c->esp, c->ebp, c->eax, c->fault_msg);
            for (int k = 0; k < 16; ++k) {
                ZC_LOGE(TAG, "  [ESP+%02x] = 0x%08x", k * 4, zc_rd32(c->mem, c->esp + (uint32_t)(k * 4)));
            }
            c->fault_code = -1;
            break;
        }
    }
    c->call_depth--;
}

void zc_tail_jump_va(ZcCpu *c, uint32_t target_va) {
    c->eip = target_va;
}

int zc_native_exec_until_sentinel(ZcCpu *c, uint32_t start_va, uint64_t max_insns) {
    c->eip = start_va;
    uint64_t base_insns = c->insns_executed;
    while (!c->stop_flag) {
        uint32_t ip = c->eip;
        if (ip >= ZC_GUEST_EXIT_SENTINEL && ip < ZC_GUEST_SENTINEL_END) return 0;
        if (check_exec_ip(c, ip) != 0) { c->fault_code = -1; return -1; }

        if (ip >= ZC_GUEST_STUB_BASE && ip < ZC_GUEST_STUB_BASE + ZC_GUEST_STUB_SIZE) {
            if (zc_win32_native_handle_stub(c->shim, c, ip) != 0) return -1;
            if (max_insns > 0 && (c->insns_executed - base_insns) >= max_insns) return 0;
            continue;
        }

        ZcAotFn fn = NULL;
        if (can_run_aot(c, ip, &fn)) {
#ifdef ZC_HOST_CLI
            __atomic_add_fetch(&g_prof_aot_calls, 1ULL, __ATOMIC_RELAXED);
            uint64_t _ins0 = c->insns_executed;
#endif
            fn(c);
#ifdef ZC_HOST_CLI
            prof_add(g_prof_aot_bins, 2047u, ip, c->insns_executed - _ins0);
#endif
            if (c->fault_code != 0) return -1;
            if (!c->stop_flag && c->eip == ip) {
#ifdef ZC_HOST_CLI
                __atomic_add_fetch(&g_prof_self_yields, 1ULL, __ATOMIC_RELAXED);
                prof_record(g_prof_yield_bins, 255u, ip);
#endif
                if (zc_x86_exec_one(c) != 0) {
                    ZC_LOGE(TAG, "x86 self-yield error @ 0x%08x (tid=%u ESP=0x%08x): %s",
                            ip, c->thread_idx, c->esp, c->fault_msg);
                    c->fault_code = -1;
                    return -1;
                }
            }
            if (max_insns > 0 && (c->insns_executed - base_insns) >= max_insns) return 0;
            continue;
        }

        uint64_t rem = (max_insns > 0u) ? (max_insns - (c->insns_executed - base_insns)) : 0u;
        if (max_insns > 0u && c->insns_executed - base_insns >= max_insns) return 0;
        if (zc_aot_run(c, rem, 0xFFFFFFFFu, 0xFFFFFFFFu) > 0) {
            if (max_insns > 0u && (c->insns_executed - base_insns) >= max_insns) return 0;
            continue;
        }

#ifdef ZC_HOST_CLI
        __atomic_add_fetch(&g_prof_interp_insns, 1ULL, __ATOMIC_RELAXED);
        prof_record(g_prof_interp_bins, 1023u, ip & ~0x3Fu);
#endif
        if (zc_x86_exec_one(c) != 0) {
            ZC_LOGE(TAG, "x86 exec error @ 0x%08x (tid=%u ESP=0x%08x EBP=0x%08x EAX=0x%08x): %s",
                    ip, c->thread_idx, c->esp, c->ebp, c->eax, c->fault_msg);
            for (int k = 0; k < 16; ++k) {
                ZC_LOGE(TAG, "  [ESP+%02x] = 0x%08x", k * 4, zc_rd32(c->mem, c->esp + (uint32_t)(k * 4)));
            }
            c->fault_code = -1;
            return -1;
        }
        if (max_insns > 0 && (c->insns_executed - base_insns) >= max_insns) return 0;
    }
    return 0;
}

void zc_call_va_bypass_hook(ZcCpu *c, uint32_t va) {
    if (!c || !va) return;
    uint32_t saved_esp = c->esp;
    uint32_t saved_ret = zc_rd32(c->mem, saved_esp);
    zc_wr32(c->mem, saved_esp, ZC_GUEST_CALL_RET_SENTINEL);
    if (zc_arena_is_va_patched(c->arena, va) && c->mem[va] == 0xE9u) {
        uint32_t target = va + 5u + (uint32_t)(int32_t)zc_rd32(c->mem, va + 1u);
        if (target != va && !zc_aot_is_native_hook(target)) {
            zc_call_va(c, target, ZC_GUEST_CALL_RET_SENTINEL, saved_esp + 0x80u);
            if (c->eip == ZC_GUEST_CALL_RET_SENTINEL) c->eip = saved_ret;
            return;
        }
    }
    c->eip = va;
    if (zc_x86_exec_one(c) != 0) {
        c->fault_code = -1;
        return;
    }
    if (c->eip != ZC_GUEST_CALL_RET_SENTINEL && c->esp < saved_esp + 0x80u) {
        zc_call_va(c, c->eip, ZC_GUEST_CALL_RET_SENTINEL, saved_esp + 0x80u);
    }
    if (c->eip == ZC_GUEST_CALL_RET_SENTINEL) {
        c->eip = saved_ret;
    }
}
