#ifndef ZC_AOT_EMIT_COMMON_H
#define ZC_AOT_EMIT_COMMON_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_AOT_MAX_BLOCK_INSNS 64u

/**
 * Abstract read-only view of mapped guest memory (e.g. mapped PE image sections).
 * Allows offline AOT compilation in the Patcher without allocating a 2 GB arena.
 */
typedef struct ZcAotImageView {
    const uint8_t *base;       /* Points to virtual address `image_base` (or mem[0] if base_va == 0) */
    uint32_t       image_base; /* Guest VA corresponding to base[0] */
    uint32_t       image_end;  /* Exclusive upper guest VA (image_base + size) */
    const uint8_t *exec_bitmap;/* Optional: 1 bit per byte of [image_base, image_end), or NULL */
} ZcAotImageView;

static inline int zc_aot_view_can_read(const ZcAotImageView *v, uint32_t va, uint32_t n) {
    if (!v || !v->base || va < v->image_base || va >= v->image_end) return 0;
    if (n > v->image_end - va) return 0;
    return 1;
}

static inline const uint8_t *zc_aot_view_ptr(const ZcAotImageView *v, uint32_t va) {
    return v->base + (size_t)(va - v->image_base);
}

typedef struct ZcAotCompiledBlock {
    uint32_t start_va;
    uint32_t end_va;           /* VA immediately after last compiled instruction */
    uint32_t code_bytes;       /* Emitted native machine code bytes */
    uint16_t guest_bytes;      /* Consumed x86 guest bytes */
    uint16_t insn_count;       /* Number of x86 instructions in this block */
    uint32_t succ[2];          /* Static successor VAs (jump/call targets or fallthrough) */
    uint8_t  n_succ;
    uint8_t  terminated;       /* 1 if ended at JMP/Jcc/CALL/RET */
    uint32_t unhandled_va;     /* Non-zero if stopped on an unhandled opcode at this VA */
    uint8_t  unhandled_len;    /* Byte length of the unhandled instruction (for skip seed) */
} ZcAotCompiledBlock;

/* ModR/M decoder shared across emitters and length decoder */
typedef struct ZcModRmInfo {
    uint8_t  mod;
    uint8_t  reg;
    uint8_t  rm;
    uint8_t  has_sib;
    uint8_t  scale;
    uint8_t  idx;
    uint8_t  base;
    uint8_t  has_disp;
    int32_t  disp;
    uint32_t len;
} ZcModRmInfo;

static inline int zc_parse_modrm(const uint8_t *p, uint32_t max_len, ZcModRmInfo *m) {
    if (max_len < 1u) return 0;
    uint8_t b = p[0];
    uint32_t pos = 1u;
    memset(m, 0, sizeof(*m));
    m->mod = (b >> 6) & 3u;
    m->reg = (b >> 3) & 7u;
    m->rm  = b & 7u;
    if (m->mod == 3u) {
        m->len = pos;
        return 1;
    }
    if (m->rm == 4u) {
        if (pos + 1u > max_len) return 0;
        uint8_t sib = p[pos++];
        m->has_sib = 1;
        m->scale = (sib >> 6) & 3u;
        m->idx   = (sib >> 3) & 7u;
        m->base  = sib & 7u;
        if (m->base == 5u && m->mod == 0u) {
            if (pos + 4u > max_len) return 0;
            m->disp = (int32_t)((uint32_t)p[pos] | ((uint32_t)p[pos + 1] << 8) |
                                ((uint32_t)p[pos + 2] << 16) | ((uint32_t)p[pos + 3] << 24));
            pos += 4u;
            m->has_disp = 1;
            m->base = 0xFFu;
        }
    } else if (m->rm == 5u && m->mod == 0u) {
        if (pos + 4u > max_len) return 0;
        m->disp = (int32_t)((uint32_t)p[pos] | ((uint32_t)p[pos + 1] << 8) |
                            ((uint32_t)p[pos + 2] << 16) | ((uint32_t)p[pos + 3] << 24));
        pos += 4u;
        m->has_disp = 1;
        m->base = 0xFFu;
    } else {
        m->base = m->rm;
    }
    if (m->mod == 1u) {
        if (pos + 1u > max_len) return 0;
        m->disp = (int32_t)(int8_t)p[pos++];
        m->has_disp = 1;
    } else if (m->mod == 2u) {
        if (pos + 4u > max_len) return 0;
        m->disp = (int32_t)((uint32_t)p[pos] | ((uint32_t)p[pos + 1] << 8) |
                            ((uint32_t)p[pos + 2] << 16) | ((uint32_t)p[pos + 3] << 24));
        pos += 4u;
        m->has_disp = 1;
    }
    m->len = pos;
    return 1;
}

static inline uint16_t zc_emit_rd16(const uint8_t *p, uint32_t off) {
    return (uint16_t)((uint16_t)p[off] | ((uint16_t)p[off + 1u] << 8));
}

static inline uint32_t zc_emit_rd32(const uint8_t *p, uint32_t off) {
    return (uint32_t)p[off] | ((uint32_t)p[off + 1u] << 8) |
           ((uint32_t)p[off + 2u] << 16) | ((uint32_t)p[off + 3u] << 24);
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_AOT_EMIT_COMMON_H */
