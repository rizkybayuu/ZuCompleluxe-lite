#ifndef ZC_PE_STAGES_INT_H
#define ZC_PE_STAGES_INT_H

#include "zc_pe_stages.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Error & Logging Helpers ---- */

static inline void zc_st_err(char *err, size_t err_sz, const char *msg) {
    if (err && err_sz > 0) {
        snprintf(err, err_sz, "%s", msg ? msg : "Unknown PE stage error");
    }
}

static inline uint32_t zc_st_align(uint32_t v, uint32_t a) {
    if (a == 0) return v;
    return (v + a - 1u) / a * a;
}

static inline uint32_t zc_st_next_sec_rva(const zc_pe_t *pe) {
    uint32_t max_end = 0;
    for (WORD i = 0; i < pe->num_sections; ++i) {
        const IMAGE_SECTION_HEADER *s = &pe->sections[i];
        uint32_t sz = s->Misc.VirtualSize > s->SizeOfRawData ? s->Misc.VirtualSize : s->SizeOfRawData;
        uint32_t end = s->VirtualAddress + sz;
        if (end > max_end) max_end = end;
    }
    return zc_st_align(max_end, pe->nt->OptionalHeader.SectionAlignment);
}

static inline uint32_t zc_st_next_sec_va(const zc_pe_t *pe) {
    return (uint32_t)pe->image_base + zc_st_next_sec_rva(pe);
}

/* ---- x86 Cave Assembler Buffer ---- */

#define ZC_CC_E   0x04
#define ZC_CC_NE  0x05
#define ZC_CC_L   0x0C
#define ZC_CC_GE  0x0D
#define ZC_CC_LE  0x0E
#define ZC_CC_G   0x0F

typedef struct {
    uint8_t *buf;
    size_t   len;
    size_t   cap;
    uint32_t base_va;
    bool     oom;
    bool     overflow;
} zc_asm_t;

typedef struct {
    const char *name;
    uint32_t    va;
} zc_lbl_def_t;

typedef struct {
    size_t      rel_off;
    const char *name;
} zc_lbl_fix_t;

typedef struct {
    zc_lbl_def_t defs[48];
    size_t       def_cnt;
    zc_lbl_fix_t fixes[64];
    size_t       fix_cnt;
} zc_lbl_tbl_t;

static inline void zc_asm_init(zc_asm_t *a, uint32_t base_va) {
    memset(a, 0, sizeof(*a));
    a->base_va = base_va;
}

static inline void zc_asm_free(zc_asm_t *a) {
    free(a->buf);
    memset(a, 0, sizeof(*a));
}

static inline uint32_t zc_asm_va(const zc_asm_t *a) {
    return a->base_va + (uint32_t)a->len;
}

static inline bool zc_asm_reserve(zc_asm_t *a, size_t extra) {
    if (a->oom) return false;
    if (a->len + extra <= a->cap) return true;
    size_t ncap = a->cap ? a->cap * 2 : 512;
    while (ncap < a->len + extra) ncap *= 2;
    uint8_t *nb = (uint8_t *)realloc(a->buf, ncap);
    if (!nb) {
        a->oom = true;
        return false;
    }
    a->buf = nb;
    a->cap = ncap;
    return true;
}

static inline void zc_asm_bytes(zc_asm_t *a, const void *p, size_t n) {
    if (n == 0 || !zc_asm_reserve(a, n)) return;
    memcpy(a->buf + a->len, p, n);
    a->len += n;
}

static inline void zc_asm_u8(zc_asm_t *a, uint8_t v) {
    zc_asm_bytes(a, &v, 1);
}

static inline void zc_asm_u16(zc_asm_t *a, uint16_t v) {
    zc_asm_bytes(a, &v, 2);
}

static inline void zc_asm_u32(zc_asm_t *a, uint32_t v) {
    zc_asm_bytes(a, &v, 4);
}

static inline void zc_asm_i32(zc_asm_t *a, int32_t v) {
    zc_asm_bytes(a, &v, 4);
}

static inline void zc_asm_str(zc_asm_t *a, const char *s) {
    zc_asm_bytes(a, s, strlen(s) + 1);
}

static inline void zc_asm_align4(zc_asm_t *a, uint8_t fill) {
    while (a->len % 4) zc_asm_u8(a, fill);
}

static inline void zc_asm_pad16(zc_asm_t *a, uint8_t fill) {
    while (a->len % 16) zc_asm_u8(a, fill);
}

static inline void zc_asm_call(zc_asm_t *a, uint32_t target_va) {
    uint32_t next_va = zc_asm_va(a) + 5u;
    zc_asm_u8(a, 0xE8);
    zc_asm_i32(a, (int32_t)(target_va - next_va));
}

static inline void zc_asm_jmp(zc_asm_t *a, uint32_t target_va) {
    uint32_t next_va = zc_asm_va(a) + 5u;
    zc_asm_u8(a, 0xE9);
    zc_asm_i32(a, (int32_t)(target_va - next_va));
}

static inline void zc_asm_jcc32(zc_asm_t *a, uint8_t cc, uint32_t target_va) {
    uint32_t next_va = zc_asm_va(a) + 6u;
    zc_asm_u8(a, 0x0F);
    zc_asm_u8(a, (uint8_t)(0x80u + cc));
    zc_asm_i32(a, (int32_t)(target_va - next_va));
}

/* Emits 2-byte short branch placeholder (e.g. 0x74=jz, 0x75=jnz, 0x7E=jle, 0x7D=jge, 0x7C=jl, 0xEB=jmp). */
static inline size_t zc_asm_j8_ph(zc_asm_t *a, uint8_t opcode) {
    size_t pos = a->len;
    zc_asm_u8(a, opcode);
    zc_asm_u8(a, 0x00);
    return pos;
}

static inline void zc_asm_patch_j8_to(zc_asm_t *a, size_t ph_pos, size_t target_off) {
    if (ph_pos + 2 > a->len) return;
    ptrdiff_t rel = (ptrdiff_t)target_off - (ptrdiff_t)(ph_pos + 2);
    if (rel < -128 || rel > 127) {
        a->overflow = true;
        return;
    }
    a->buf[ph_pos + 1] = (uint8_t)(int8_t)rel;
}

static inline void zc_asm_patch_j8(zc_asm_t *a, size_t ph_pos) {
    zc_asm_patch_j8_to(a, ph_pos, a->len);
}

static inline size_t zc_asm_jcc32_ph(zc_asm_t *a, uint8_t cc) {
    size_t pos = a->len;
    zc_asm_u8(a, 0x0F);
    zc_asm_u8(a, (uint8_t)(0x80u + cc));
    zc_asm_i32(a, 0);
    return pos;
}

static inline void zc_asm_patch_jcc32(zc_asm_t *a, size_t ph_pos) {
    if (ph_pos + 6 > a->len) return;
    int32_t rel = (int32_t)((ptrdiff_t)a->len - (ptrdiff_t)(ph_pos + 6));
    memcpy(a->buf + ph_pos + 2, &rel, 4);
}

static inline void zc_lbl_init(zc_lbl_tbl_t *t) {
    memset(t, 0, sizeof(*t));
}

static inline void zc_lbl_mark(zc_lbl_tbl_t *t, const zc_asm_t *a, const char *name) {
    if (t->def_cnt < 48) {
        t->defs[t->def_cnt].name = name;
        t->defs[t->def_cnt].va = zc_asm_va(a);
        t->def_cnt++;
    }
}

static inline void zc_lbl_jmp(zc_lbl_tbl_t *t, zc_asm_t *a, const char *name) {
    zc_asm_u8(a, 0xE9);
    if (t->fix_cnt < 64) {
        t->fixes[t->fix_cnt].rel_off = a->len;
        t->fixes[t->fix_cnt].name = name;
        t->fix_cnt++;
    }
    zc_asm_i32(a, 0);
}

static inline void zc_lbl_call(zc_lbl_tbl_t *t, zc_asm_t *a, const char *name) {
    zc_asm_u8(a, 0xE8);
    if (t->fix_cnt < 64) {
        t->fixes[t->fix_cnt].rel_off = a->len;
        t->fixes[t->fix_cnt].name = name;
        t->fix_cnt++;
    }
    zc_asm_i32(a, 0);
}

static inline void zc_lbl_jcc(zc_lbl_tbl_t *t, zc_asm_t *a, uint8_t cc, const char *name) {
    zc_asm_u8(a, 0x0F);
    zc_asm_u8(a, (uint8_t)(0x80u + cc));
    if (t->fix_cnt < 64) {
        t->fixes[t->fix_cnt].rel_off = a->len;
        t->fixes[t->fix_cnt].name = name;
        t->fix_cnt++;
    }
    zc_asm_i32(a, 0);
}

static inline bool zc_lbl_resolve(const zc_lbl_tbl_t *t, zc_asm_t *a) {
    for (size_t i = 0; i < t->fix_cnt; ++i) {
        bool found = false;
        for (size_t d = 0; d < t->def_cnt; ++d) {
            if (strcmp(t->fixes[i].name, t->defs[d].name) == 0) {
                uint32_t next_va = a->base_va + (uint32_t)t->fixes[i].rel_off + 4u;
                int32_t rel = (int32_t)(t->defs[d].va - next_va);
                memcpy(a->buf + t->fixes[i].rel_off, &rel, 4);
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

/* ---- Shared PE & IAT Utilities ---- */

uint32_t zc_stage_find_iat(const zc_pe_t *pe, const char *dll_name, const char *func_name);
bool zc_stage_write_site(
    zc_pe_t *pe, const char *name, uint32_t va,
    const uint8_t *expect, size_t expect_len,
    const uint8_t *patch, size_t patch_len,
    char *err, size_t err_sz
);
void zc_stage_patch_jmp(zc_pe_t *pe, uint32_t va, uint32_t target_va, size_t total_len);
void zc_stage_patch_call(zc_pe_t *pe, uint32_t va, uint32_t target_va, size_t total_len);

/* ---- Stage Functions (implemented across zc_pe_stages.c & zc_pe_stages_ext.c) ---- */

bool zc_stage_imports(zc_pe_t *pe, const zc_resolved_sites_t *sites, bool is_lite, bool has_zumares_file, zc_upx_log_fn logger, char *err, size_t err_sz);
bool zc_stage_extracolor(zc_pe_t *pe, const zc_resolved_sites_t *sites, zc_upx_log_fn logger, char *err, size_t err_sz);
bool zc_stage_anim_hook(zc_pe_t *pe, const zc_resolved_sites_t *sites, zc_upx_log_fn logger, char *err, size_t err_sz);
bool zc_stage_extrapath(zc_pe_t *pe, const zc_resolved_sites_t *sites, zc_upx_log_fn logger, char *err, size_t err_sz);
bool zc_stage_extrapath_stage2(zc_pe_t *pe, const zc_resolved_sites_t *sites, zc_upx_log_fn logger, char *err, size_t err_sz);

bool zc_stage_custommap(zc_pe_t *pe, const zc_resolved_sites_t *sites, zc_upx_log_fn logger, char *err, size_t err_sz);
bool zc_stage_zccredit(zc_pe_t *pe, const zc_resolved_sites_t *sites, zc_upx_log_fn logger, char *err, size_t err_sz);
bool zc_stage_priolayer(zc_pe_t *pe, const zc_resolved_sites_t *sites, zc_upx_log_fn logger, char *err, size_t err_sz);
bool zc_stage_testingkit(zc_pe_t *pe, const zc_resolved_sites_t *sites, zc_upx_log_fn logger, char *err, size_t err_sz);
bool zc_stage_customres(zc_pe_t *pe, const zc_resolved_sites_t *sites, int target_w, int target_h, zc_upx_log_fn logger, char *err, size_t err_sz);

#endif /* ZC_PE_STAGES_INT_H */
