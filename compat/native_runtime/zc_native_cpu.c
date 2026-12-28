#include "zc_native_cpu.h"
#include "zc_aot_loader.h"
#include "zc_arm64_jit.h"
#include "../common/zc_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif
#ifndef MAP_NORESERVE
#define MAP_NORESERVE 0
#endif

#define TAG "ZC_ARENA"

ZcAotFn *g_zc_aot_pages[ZC_NUM_PAGES] = {0};
uint8_t  g_zc_hook_pages[ZC_NUM_PAGES] = {0};

#define ZC_MAX_NATIVE_HOOKS 128u
static uint32_t g_zc_native_hook_vas[ZC_MAX_NATIVE_HOOKS];
static uint32_t g_zc_native_hook_count = 0u;

void zc_aot_table_reset(void) {
    for (uint32_t i = 0; i < ZC_NUM_PAGES; ++i) {
        if (g_zc_aot_pages[i]) {
            free(g_zc_aot_pages[i]);
            g_zc_aot_pages[i] = NULL;
        }
        g_zc_hook_pages[i] = 0;
    }
    g_zc_native_hook_count = 0u;
    zc_aot_loader_reset();
}

void zc_aot_register(uint32_t va, ZcAotFn fn) {
    if (va >= 0x80000000u || !fn) return;
    uint32_t pg = va >> 12;
    if (!g_zc_aot_pages[pg]) {
        g_zc_aot_pages[pg] = (ZcAotFn *)calloc(4096u, sizeof(ZcAotFn));
        if (!g_zc_aot_pages[pg]) return;
    }
    g_zc_aot_pages[pg][va & 0xFFFu] = fn;
}

void zc_aot_register_native_hook(uint32_t va, ZcAotFn fn) {
    if (va >= 0x80000000u || !fn) return;
    uint32_t pg = va >> 12;
    if (!g_zc_aot_pages[pg]) {
        g_zc_aot_pages[pg] = (ZcAotFn *)calloc(4096u, sizeof(ZcAotFn));
        if (!g_zc_aot_pages[pg]) return;
    }
    g_zc_aot_pages[pg][va & 0xFFFu] = fn;
    g_zc_hook_pages[pg] = 1;
    for (uint32_t i = 0; i < g_zc_native_hook_count; ++i) {
        if (g_zc_native_hook_vas[i] == va) return;
    }
    if (g_zc_native_hook_count < ZC_MAX_NATIVE_HOOKS) {
        g_zc_native_hook_vas[g_zc_native_hook_count++] = va;
    }
    zc_aot_loader_invalidate_range(va, 1u);
    zc_jit_invalidate_range(va, 1u);
}

int zc_aot_is_native_hook(uint32_t va) {
    if (va >= 0x80000000u) return 0;
    if (__builtin_expect(g_zc_hook_pages[va >> 12] == 0, 1)) return 0;
    for (uint32_t i = 0; i < g_zc_native_hook_count; ++i) {
        if (g_zc_native_hook_vas[i] == va) return 1;
    }
    return 0;
}

int zc_arena_init(ZcMemArena *arena) {
    if (!arena) return -1;
    memset(arena, 0, sizeof(*arena));
    pthread_mutex_init(&arena->mtx, NULL);

    void *p = mmap(NULL, (size_t)ZC_ARENA_SIZE, PROT_NONE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) {
        ZC_LOGE(TAG, "mmap 2GB arena failed");
        pthread_mutex_destroy(&arena->mtx);
        return -2;
    }
    arena->base = (uint8_t *)p;
    ZC_LOGI(TAG, "Reserved 2 GB flat guest arena @ %p", p);
    return 0;
}

void zc_arena_destroy(ZcMemArena *arena) {
    if (!arena) return;
    for (uint32_t i = 0; i < ZC_NUM_PAGES; ++i) {
        free(arena->patch_bits[i]);
        arena->patch_bits[i] = NULL;
    }
    if (arena->base && arena->base != MAP_FAILED) {
        munmap(arena->base, (size_t)ZC_ARENA_SIZE);
        arena->base = NULL;
    }
    pthread_mutex_destroy(&arena->mtx);
}

int zc_arena_commit(ZcMemArena *arena, uint32_t va, uint32_t size) {
    if (!arena || !arena->base || size == 0) return 0;
    uint64_t end64 = (uint64_t)va + (uint64_t)size;
    if (end64 > ZC_ARENA_SIZE) return -1;

    uint32_t c0 = va >> 16;
    uint32_t c1 = (uint32_t)((end64 - 1u) >> 16);

    pthread_mutex_lock(&arena->mtx);
    for (uint32_t c = c0; c <= c1; ++c) {
        if (!arena->committed[c]) {
            void *addr = arena->base + ((size_t)c << 16);
            if (mprotect(addr, ZC_CHUNK_SIZE, PROT_READ | PROT_WRITE) != 0) {
                pthread_mutex_unlock(&arena->mtx);
                ZC_LOGE(TAG, "mprotect failed @ VA 0x%08x", c << 16);
                return -2;
            }
            arena->committed[c] = 1;
        }
    }
    pthread_mutex_unlock(&arena->mtx);
    return 0;
}

int zc_arena_is_chunk_free(ZcMemArena *arena, uint32_t va, uint32_t size) {
    if (!arena || size == 0) return 0;
    uint64_t end64 = (uint64_t)va + (uint64_t)size;
    if (end64 > ZC_ARENA_SIZE) return 0;
    uint32_t c0 = va >> 16;
    uint32_t c1 = (uint32_t)((end64 - 1u) >> 16);
    pthread_mutex_lock(&arena->mtx);
    for (uint32_t c = c0; c <= c1; ++c) {
        if (arena->committed[c]) {
            pthread_mutex_unlock(&arena->mtx);
            return 0;
        }
    }
    pthread_mutex_unlock(&arena->mtx);
    return 1;
}

int zc_arena_is_va_committed(const ZcMemArena *arena, uint32_t va) {
    if (!arena || va >= 0x80000000u) return 0;
    return arena->committed[va >> 16] != 0;
}

void zc_arena_mark_patched(ZcMemArena *arena, uint32_t va, uint32_t size) {
    if (!arena || size == 0 || va >= 0x80000000u) return;
    uint64_t end64 = (uint64_t)va + (uint64_t)size;
    if (end64 > ZC_ARENA_SIZE) end64 = ZC_ARENA_SIZE;

    pthread_mutex_lock(&arena->mtx);
    uint32_t cur = va;
    uint32_t end = (uint32_t)end64;
    while (cur < end) {
        uint32_t pg = cur >> 12;
        uint32_t pg_end = (pg + 1u) << 12;
        if (pg_end > end || pg_end == 0) pg_end = end;

        if (!arena->patch_bits[pg]) {
            arena->patch_bits[pg] = (ZcPatchPageBits *)calloc(1, sizeof(ZcPatchPageBits));
        }
        ZcPatchPageBits *bits = arena->patch_bits[pg];
        if (bits) {
            uint32_t b0 = cur & 0xFFFu;
            uint32_t b1 = (pg_end - 1u) & 0xFFFu;
            for (uint32_t b = b0; b <= b1; ++b) {
                bits->words[b >> 6] |= (1ULL << (b & 63u));
            }
        }
        arena->dirty_page[pg] = 1;
        if (pg_end == end) break;
        cur = pg_end;
    }
    pthread_mutex_unlock(&arena->mtx);
    zc_aot_loader_invalidate_range(va, size);
    zc_jit_invalidate_range(va, size);
}

void zc_arena_clear_patched(ZcMemArena *arena, uint32_t va, uint32_t size) {
    if (!arena || size == 0 || va >= 0x80000000u) return;
    uint64_t end64 = (uint64_t)va + (uint64_t)size;
    if (end64 > ZC_ARENA_SIZE) end64 = ZC_ARENA_SIZE;

    pthread_mutex_lock(&arena->mtx);
    uint32_t cur = va;
    uint32_t end = (uint32_t)end64;
    while (cur < end) {
        uint32_t pg = cur >> 12;
        uint32_t pg_end = (pg + 1u) << 12;
        if (pg_end > end || pg_end == 0) pg_end = end;
        ZcPatchPageBits *bits = arena->patch_bits[pg];
        if (bits) {
            uint32_t b0 = cur & 0xFFFu;
            uint32_t b1 = (pg_end - 1u) & 0xFFFu;
            for (uint32_t b = b0; b <= b1; ++b) {
                bits->words[b >> 6] &= ~(1ULL << (b & 63u));
            }
            int any = 0;
            for (int w = 0; w < 64; ++w) {
                if (bits->words[w]) { any = 1; break; }
            }
            if (!any) arena->dirty_page[pg] = 0;
        }
        if (pg_end == end) break;
        cur = pg_end;
    }
    pthread_mutex_unlock(&arena->mtx);
    zc_aot_loader_invalidate_range(va, size);
    zc_jit_invalidate_range(va, size);
}

int zc_arena_is_va_patched_slow(const ZcMemArena *arena, uint32_t va) {
    if (!arena || va >= 0x80000000u) return 0;
    uint32_t pg = va >> 12;
    const ZcPatchPageBits *bits = arena->patch_bits[pg];
    if (!bits) return 1;
    uint32_t b = va & 0xFFFu;
    return (bits->words[b >> 6] & (1ULL << (b & 63u))) != 0;
}

int zc_arena_is_range_patched_slow(const ZcMemArena *arena, uint32_t va, uint32_t len) {
    if (!arena || len == 0 || va >= 0x80000000u) return 0;
    uint64_t end64 = (uint64_t)va + (uint64_t)len;
    if (end64 > ZC_ARENA_SIZE) end64 = ZC_ARENA_SIZE;
    uint32_t cur = va;
    uint32_t end = (uint32_t)end64;
    while (cur < end) {
        uint32_t pg = cur >> 12;
        uint32_t pg_end = (pg + 1u) << 12;
        if (pg_end > end || pg_end == 0) pg_end = end;
        if (arena->dirty_page[pg]) {
            const ZcPatchPageBits *bits = arena->patch_bits[pg];
            if (!bits) return 1;
            uint32_t b0 = cur & 0xFFFu;
            uint32_t b1 = (pg_end - 1u) & 0xFFFu;
            uint32_t w0 = b0 >> 6;
            uint32_t w1 = b1 >> 6;
            uint64_t m0 = (~0ULL) << (b0 & 63u);
            uint64_t m1 = (~0ULL) >> (63u - (b1 & 63u));
            if (w0 == w1) {
                if (bits->words[w0] & (m0 & m1)) return 1;
            } else {
                if (bits->words[w0] & m0) return 1;
                for (uint32_t w = w0 + 1u; w < w1; ++w) {
                    if (bits->words[w]) return 1;
                }
                if (bits->words[w1] & m1) return 1;
            }
        }
        if (pg_end == end) break;
        cur = pg_end;
    }
    return 0;
}

void zc_cpu_init_main(ZcCpu *c, ZcMemArena *arena, ZcWin32Native *shim,
                      uint32_t entry_va, uint32_t teb_va, uint32_t esp_top) {
    memset(c, 0, sizeof(*c));
    c->eip = entry_va;
    c->esp = esp_top;
    c->fpu_cw = 0x037Fu;
    c->mxcsr = 0x1F80u;
    c->mem = arena->base;
    c->arena = arena;
    c->shim = shim;
    c->teb_va = teb_va;
    c->thread_idx = 0;
}
