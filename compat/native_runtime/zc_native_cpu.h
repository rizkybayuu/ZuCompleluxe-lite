#ifndef ZC_NATIVE_CPU_H
#define ZC_NATIVE_CPU_H

#include <pthread.h>
#include <stdalign.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Guest Address Space Constants (2 GB Flat Win32 User Space)
 * ========================================================================= */
#define ZC_ARENA_SIZE                0x80000000ULL /* 2 GB: 0x00000000..0x7FFFFFFF */
#define ZC_PAGE_SIZE                 4096u
#define ZC_NUM_PAGES                 (0x80000u)    /* 2 GB / 4 KB */
#define ZC_CHUNK_SIZE                65536u
#define ZC_NUM_CHUNKS                (0x8000u)     /* 2 GB / 64 KB */

#define ZC_GUEST_STACK_BASE          0x00100000u
#define ZC_GUEST_STACK_SIZE          0x00100000u
#define ZC_GUEST_STACK_TOP           0x001FE000u

#define ZC_GUEST_HEAP_BASE           0x10000000u
#define ZC_GUEST_HEAP_INITIAL        0x01000000u   /* 16 MB initial */
#define ZC_GUEST_HEAP_MAX            0x40000000u   /* Up to 0x40000000 (768 MB heap) */

#define ZC_GUEST_DATA_BASE           0x7FFD8000u
#define ZC_GUEST_DATA_SIZE           0x00004000u

#define ZC_GUEST_TEB_BASE            0x7FFD0000u   /* Thread i -> TEB_BASE - i*0x1000 or +... wait: see layout */
#define ZC_GUEST_PEB_BASE            0x7FFDC000u
#define ZC_GUEST_KUSER_BASE          0x7FFE0000u

#define ZC_GUEST_STUB_BASE           0x7F000000u
#define ZC_GUEST_STUB_SIZE           0x00040000u

#define ZC_GUEST_EXIT_SENTINEL       0x7EFF0000u
#define ZC_GUEST_THREAD_EXIT_SENT    0x7EFF0010u
#define ZC_GUEST_CALL_RET_SENTINEL   0x7EFF0020u
#define ZC_GUEST_SENTINEL_END        0x7EFF1000u

/* Worker TEB pages live at 0x7FFC0000 + slot*0x1000 (slot 0 uses 0x7FFD0000) */
#define ZC_GUEST_WORKER_TEB_BASE     0x7FFC0000u
/* Dedicated worker stacks live at 0x42000000 .. 0x47F00000 (1 MB each, zero collision with Zuma.exe 0x400000) */
#define ZC_GUEST_WORKER_STACK_BASE   0x42000000u
#define ZC_GUEST_WORKER_STACK_STRIDE 0x00100000u

/* =========================================================================
 * CPU / FPU / SSE2 State
 * ========================================================================= */
typedef struct ZcWin32Native ZcWin32Native;
typedef struct ZcMemArena    ZcMemArena;
typedef struct ZcCpu         ZcCpu;

typedef void (*ZcAotFn)(ZcCpu *cpu);

typedef union ZcXmmReg {
    uint8_t  u8[16];
    int8_t   i8[16];
    uint16_t u16[8];
    int16_t  i16[8];
    uint32_t u32[4];
    int32_t  i32[4];
    uint64_t u64[2];
    int64_t  i64[2];
    float    f32[4];
    double   f64[2];
} ZcXmmReg;

struct ZcCpu {
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t eip;

    /* Explicit flags (fast C/ARM64 access without bit-packing on every op) */
    uint8_t cf, pf, af, zf, sf, of, df;

    /* x87 FPU stack */
    double   st[8];
    int32_t  fpu_top;
    uint16_t fpu_cw;
    uint16_t fpu_sw;

    /* SSE / SSE2 registers */
    alignas(16) ZcXmmReg xmm[8];
    uint32_t mxcsr;

    /* Flat memory & runtime pointers */
    uint8_t       *mem;
    ZcMemArena    *arena;
    ZcWin32Native *shim;

    uint32_t teb_va;
    uint32_t thread_idx;
    uint32_t call_depth;
    uint64_t insns_executed;
    volatile int stop_flag;
    int          fault_code;
    char         fault_msg[128];
};

/* =========================================================================
 * 2 GB Flat Arena + Page Dirty / Byte-Granular Patch Tracking
 * ========================================================================= */
typedef struct ZcPatchPageBits {
    uint64_t words[64]; /* 4096 bits = 1 bit per byte in a 4 KB page */
} ZcPatchPageBits;

struct ZcMemArena {
    uint8_t         *base;
    pthread_mutex_t  mtx;
    uint8_t          committed[ZC_NUM_CHUNKS];  /* 64 KB chunk commit state */
    uint8_t          dirty_page[ZC_NUM_PAGES];  /* 1 if 4 KB page has any patched/modified code byte */
    ZcPatchPageBits *patch_bits[ZC_NUM_PAGES];  /* Lazily allocated for dirty pages */

    /* Code origin ranges for reference / code-diffing */
    uint32_t         exe_code_start;
    uint32_t         exe_code_end;
};

int  zc_arena_init(ZcMemArena *arena);
void zc_arena_destroy(ZcMemArena *arena);
int  zc_arena_commit(ZcMemArena *arena, uint32_t va, uint32_t size);
int  zc_arena_is_chunk_free(ZcMemArena *arena, uint32_t va, uint32_t size);
int  zc_arena_is_va_committed(const ZcMemArena *arena, uint32_t va);
void zc_arena_mark_patched(ZcMemArena *arena, uint32_t va, uint32_t size);
void zc_arena_clear_patched(ZcMemArena *arena, uint32_t va, uint32_t size);
int  zc_arena_is_va_patched_slow(const ZcMemArena *arena, uint32_t va);
int  zc_arena_is_range_patched_slow(const ZcMemArena *arena, uint32_t va, uint32_t len);

static inline int zc_arena_is_va_patched(const ZcMemArena *arena, uint32_t va) {
    if (__builtin_expect(va >= 0x80000000u, 0)) return 0;
    if (__builtin_expect(arena->dirty_page[va >> 12] == 0, 1)) return 0;
    return zc_arena_is_va_patched_slow(arena, va);
}

static inline int zc_arena_is_range_patched(const ZcMemArena *arena, uint32_t va, uint32_t len) {
    if (__builtin_expect(va >= 0x80000000u || len == 0, 0)) return 0;
    uint32_t p0 = va >> 12;
    uint32_t p1 = (va + len - 1u) >> 12;
    if (__builtin_expect(p0 == p1 && arena->dirty_page[p0] == 0, 1)) return 0;
    return zc_arena_is_range_patched_slow(arena, va, len);
}

/* =========================================================================
 * AOT Function & Native Hook Dispatch Table (O(1) 2-level lookup)
 * ========================================================================= */
extern ZcAotFn *g_zc_aot_pages[ZC_NUM_PAGES];
extern uint8_t  g_zc_hook_pages[ZC_NUM_PAGES]; /* 1 if page has native C binary hook (immune to static diff) */

void    zc_aot_table_reset(void);
void    zc_aot_register(uint32_t va, ZcAotFn fn);
void    zc_aot_register_native_hook(uint32_t va, ZcAotFn fn);
int     zc_aot_is_native_hook(uint32_t va);

static inline ZcAotFn zc_aot_lookup(uint32_t va) {
    if (__builtin_expect(va >= 0x80000000u, 0)) return NULL;
    ZcAotFn *pg = g_zc_aot_pages[va >> 12];
    if (__builtin_expect(!pg, 0)) return NULL;
    return pg[va & 0xFFFu];
}

/* =========================================================================
 * Fast Direct Unaligned Memory Helpers (ARM64 safe, zero UB)
 * ========================================================================= */
static inline uint8_t zc_rd8(const uint8_t *mem, uint32_t va) {
    return mem[va];
}
static inline uint16_t zc_rd16(const uint8_t *mem, uint32_t va) {
    uint16_t v;
    memcpy(&v, mem + va, 2);
    return v;
}
static inline uint32_t zc_rd32(const uint8_t *mem, uint32_t va) {
    uint32_t v;
    memcpy(&v, mem + va, 4);
    return v;
}
static inline uint64_t zc_rd64(const uint8_t *mem, uint32_t va) {
    uint64_t v;
    memcpy(&v, mem + va, 8);
    return v;
}
static inline void zc_wr8(uint8_t *mem, uint32_t va, uint8_t v) {
    mem[va] = v;
}
static inline void zc_wr16(uint8_t *mem, uint32_t va, uint16_t v) {
    memcpy(mem + va, &v, 2);
}
static inline void zc_wr32(uint8_t *mem, uint32_t va, uint32_t v) {
    memcpy(mem + va, &v, 4);
}
static inline void zc_wr64(uint8_t *mem, uint32_t va, uint64_t v) {
    memcpy(mem + va, &v, 8);
}

static inline float zc_rdf32(const uint8_t *mem, uint32_t va) {
    float v;
    memcpy(&v, mem + va, 4);
    return v;
}
static inline double zc_rdf64(const uint8_t *mem, uint32_t va) {
    double v;
    memcpy(&v, mem + va, 8);
    return v;
}
static inline void zc_wrf32(uint8_t *mem, uint32_t va, float v) {
    memcpy(mem + va, &v, 4);
}
static inline void zc_wrf64(uint8_t *mem, uint32_t va, double v) {
    memcpy(mem + va, &v, 8);
}

static inline void zc_push32(ZcCpu *c, uint32_t v) {
    c->esp -= 4u;
    zc_wr32(c->mem, c->esp, v);
}
static inline uint32_t zc_pop32(ZcCpu *c) {
    uint32_t v = zc_rd32(c->mem, c->esp);
    c->esp += 4u;
    return v;
}

/* Pack/unpack EFLAGS */
static inline uint32_t zc_pack_eflags(const ZcCpu *c) {
    uint32_t f = 0x00000202u; /* reserved bit 1 + IF */
    if (c->cf) f |= (1u << 0);
    if (c->pf) f |= (1u << 2);
    if (c->af) f |= (1u << 4);
    if (c->zf) f |= (1u << 6);
    if (c->sf) f |= (1u << 7);
    if (c->df) f |= (1u << 10);
    if (c->of) f |= (1u << 11);
    return f;
}

static inline void zc_unpack_eflags(ZcCpu *c, uint32_t f) {
    c->cf = (uint8_t)((f >> 0) & 1u);
    c->pf = (uint8_t)((f >> 2) & 1u);
    c->af = (uint8_t)((f >> 4) & 1u);
    c->zf = (uint8_t)((f >> 6) & 1u);
    c->sf = (uint8_t)((f >> 7) & 1u);
    c->df = (uint8_t)((f >> 10) & 1u);
    c->of = (uint8_t)((f >> 11) & 1u);
}

static inline uint8_t zc_parity8(uint8_t v) {
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return (uint8_t)(~v & 1u);
}

/* Native call & patch trampoline dispatch (implemented in zc_x86_patch_exec.c) */
void zc_call_va(ZcCpu *c, uint32_t target_va, uint32_t expected_ret_va, uint32_t min_unwind_esp);
void zc_tail_jump_va(ZcCpu *c, uint32_t target_va);
int  zc_native_exec_until_sentinel(ZcCpu *c, uint32_t start_va, uint64_t max_insns);

void zc_cpu_init_main(ZcCpu *c, ZcMemArena *arena, ZcWin32Native *shim,
                      uint32_t entry_va, uint32_t teb_va, uint32_t esp_top);

#ifdef __cplusplus
}
#endif

#endif /* ZC_NATIVE_CPU_H */
