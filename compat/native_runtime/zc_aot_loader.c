#include "zc_aot_loader.h"
#include "zc_elf_emit.h"
#include "../common/zc_platform.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#if defined(__GLIBC__)
#include <malloc.h>
#endif
#if defined(__APPLE__)
#include <TargetConditionals.h>
#include <libkern/OSCacheControl.h>
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif
#ifndef MAP_JIT
#define MAP_JIT 0x0800
#endif
#if TARGET_OS_IOS && !TARGET_OS_SIMULATOR
extern int csops(pid_t pid, unsigned int ops, void *useraddr, size_t usersize);
static int zc_apple_ios_has_jit(void) {
    uint32_t flags = 0u;
    if (csops(getpid(), 0u /* CS_OPS_STATUS */, &flags, sizeof(flags)) == 0) {
        return (flags & 0x10000000u /* CS_DEBUGGED */) != 0u;
    }
    return 0;
}
#endif
#endif

#define TAG "ZC_AOT"

#define ZC_AOT_MAX_MODULES 32u

typedef struct ZcAotMapRegion {
    void  *addr;
    size_t len;
} ZcAotMapRegion;

static pthread_mutex_t  g_aot_mtx = PTHREAD_MUTEX_INITIALIZER;
static void            *g_aot_dls[ZC_AOT_MAX_MODULES] = {0};
static uint32_t         g_aot_dl_count = 0u;
static ZcAotMapRegion   g_aot_maps[ZC_AOT_MAX_MODULES] = {{0}};
static uint32_t         g_aot_map_count = 0u;
static char             g_aot_cache_dir[1024] = {0};
static ZcAotLoopFn      g_aot_loop_fn = NULL;
static const uint8_t   *g_aot_code_base = NULL;
static uint32_t         g_aot_block_count = 0u;
static int              g_aot_active = 0;

/* 2-level O(1) dispatch directory passed to native loop trampoline */
static void           **g_zc_aot_block_pages[ZC_NUM_PAGES] = {0};

#define ZC_AOT_SLAB_BYTES (2u * 1024u * 1024u)
#define ZC_AOT_MAX_SLABS  64u

typedef struct ZcAotSlab {
    uint8_t *base;
    size_t   len;
    size_t   used;
} ZcAotSlab;

static ZcAotSlab g_aot_slabs[ZC_AOT_MAX_SLABS] = {{0}};
static uint32_t  g_aot_slab_count = 0u;

static void **zc_aot_alloc_block_page(void) {
    const size_t page_bytes = 4096u * sizeof(void *);
    if (g_aot_slab_count > 0u) {
        ZcAotSlab *cur = &g_aot_slabs[g_aot_slab_count - 1u];
        if (cur->base && cur->used + page_bytes <= cur->len) {
            void **ret = (void **)(void *)(cur->base + cur->used);
            cur->used += page_bytes;
            return ret;
        }
    }
    if (g_aot_slab_count < ZC_AOT_MAX_SLABS) {
        void *m = mmap(NULL, ZC_AOT_SLAB_BYTES, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m != MAP_FAILED) {
            ZcAotSlab *cur = &g_aot_slabs[g_aot_slab_count++];
            cur->base = (uint8_t *)m;
            cur->len  = ZC_AOT_SLAB_BYTES;
            cur->used = page_bytes;
            return (void **)m; /* Demand-paged zero pages from kernel */
        }
    }
    return (void **)calloc(4096u, sizeof(void *));
}

static void zc_aot_free_all_block_pages(void) {
    for (uint32_t i = 0u; i < ZC_NUM_PAGES; ++i) {
        void *p = g_zc_aot_block_pages[i];
        if (!p) continue;
        int in_slab = 0;
        for (uint32_t s = 0u; s < g_aot_slab_count; ++s) {
            const uint8_t *sb = g_aot_slabs[s].base;
            if (sb && (const uint8_t *)p >= sb && (const uint8_t *)p < sb + g_aot_slabs[s].len) {
                in_slab = 1;
                break;
            }
        }
        if (!in_slab) free(p);
    }
    memset(g_zc_aot_block_pages, 0, sizeof(g_zc_aot_block_pages));
    for (uint32_t s = 0u; s < g_aot_slab_count; ++s) {
        if (g_aot_slabs[s].base) munmap(g_aot_slabs[s].base, g_aot_slabs[s].len);
        g_aot_slabs[s].base = NULL;
        g_aot_slabs[s].len  = 0u;
        g_aot_slabs[s].used = 0u;
    }
    g_aot_slab_count = 0u;
}
/* Compact per-module block lengths for exact-overlap invalidation (~6 B/block vs 8 KB/page) */
typedef struct ZcAotModLens {
    uint32_t  min_va;
    uint32_t  max_va;
    uint32_t  count;
    uint32_t *vas;
    uint16_t *lens;
} ZcAotModLens;
static ZcAotModLens     g_aot_mod_lens[ZC_AOT_MAX_MODULES] = {{0}};
static uint32_t         g_aot_mod_len_count = 0u;

static uint32_t expected_host_arch(void) {
#if defined(__aarch64__)
    return ZC_AOT_ARCH_ARM64;
#elif defined(__x86_64__)
    return ZC_AOT_ARCH_X86_64;
#else
    return 0u;
#endif
}

void zc_aot_loader_reset(void) {
    pthread_mutex_lock(&g_aot_mtx);
    zc_aot_free_all_block_pages();
    uint32_t mlc = __atomic_load_n(&g_aot_mod_len_count, __ATOMIC_RELAXED);
    __atomic_store_n(&g_aot_mod_len_count, 0u, __ATOMIC_RELEASE);
    for (uint32_t i = 0u; i < mlc && i < ZC_AOT_MAX_MODULES; ++i) {
        free(g_aot_mod_lens[i].vas);
        free(g_aot_mod_lens[i].lens);
        g_aot_mod_lens[i].vas = NULL;
        g_aot_mod_lens[i].lens = NULL;
        g_aot_mod_lens[i].count = 0u;
        g_aot_mod_lens[i].min_va = 0u;
        g_aot_mod_lens[i].max_va = 0u;
    }
    for (uint32_t i = 0u; i < g_aot_dl_count; ++i) {
        if (g_aot_dls[i]) {
            dlclose(g_aot_dls[i]);
            g_aot_dls[i] = NULL;
        }
    }
    g_aot_dl_count = 0u;
    for (uint32_t i = 0u; i < g_aot_map_count; ++i) {
        if (g_aot_maps[i].addr && g_aot_maps[i].len > 0u) {
            munmap(g_aot_maps[i].addr, g_aot_maps[i].len);
            g_aot_maps[i].addr = NULL;
            g_aot_maps[i].len = 0u;
        }
    }
    g_aot_map_count = 0u;
    g_aot_loop_fn = NULL;
    g_aot_code_base = NULL;
    g_aot_block_count = 0u;
    g_aot_active = 0;
    pthread_mutex_unlock(&g_aot_mtx);
}

void zc_aot_loader_set_cache_dir(const char *cache_dir) {
    pthread_mutex_lock(&g_aot_mtx);
    snprintf(g_aot_cache_dir, sizeof(g_aot_cache_dir), "%s", cache_dir ? cache_dir : "");
    pthread_mutex_unlock(&g_aot_mtx);
}

void zc_aot_loader_get_cache_dir(char *out, size_t cap) {
    if (!out || cap == 0u) return;
    pthread_mutex_lock(&g_aot_mtx);
    snprintf(out, cap, "%s", g_aot_cache_dir);
    pthread_mutex_unlock(&g_aot_mtx);
}

void zc_aot_loader_invalidate_range(uint32_t va, uint32_t size) {
    if (!__atomic_load_n(&g_aot_active, __ATOMIC_ACQUIRE)) return;
    if (va >= 0x80000000u || size == 0u) return;
    uint64_t end64 = (uint64_t)va + (uint64_t)size;
    if (end64 > 0x80000000ULL) end64 = 0x80000000ULL;
    uint32_t end = (uint32_t)end64;

    uint32_t mlc = __atomic_load_n(&g_aot_mod_len_count, __ATOMIC_ACQUIRE);
    for (uint32_t m = 0u; m < mlc && m < ZC_AOT_MAX_MODULES; ++m) {
        const ZcAotModLens *ml = &g_aot_mod_lens[m];
        if (ml->count == 0u || ml->max_va <= va || ml->min_va >= end) continue;
        const uint32_t *vas  = ml->vas;
        const uint16_t *lens = ml->lens;
        if (!vas || !lens) continue;
        for (uint32_t i = 0u; i < ml->count; ++i) {
            uint32_t blk_s = vas[i];
            uint32_t blk_len = lens[i] ? (uint32_t)lens[i] : 1u;
            if (blk_s < end && blk_s + blk_len > va) {
                void **ptrs = g_zc_aot_block_pages[blk_s >> 12];
                if (ptrs) {
                    uint32_t off = blk_s & 0xFFFu;
                    if (__atomic_load_n(&ptrs[off], __ATOMIC_RELAXED) != NULL) {
                        __atomic_store_n(&ptrs[off], NULL, __ATOMIC_RELEASE);
                    }
                }
            }
        }
    }
}

static int register_aot_tables(const ZcAotBundleHeader *hdr,
                               const ZcAotModuleHash *mods,
                               const ZcAotBlockEntry *blks,
                               const uint8_t *code_base,
                               void *dl_handle,
                               void *map_addr,
                               size_t map_len,
                               uint32_t host_arch,
                               int set_primary) {
    pthread_mutex_lock(&g_aot_mtx);
    if ((dl_handle && g_aot_dl_count >= ZC_AOT_MAX_MODULES) ||
        (map_addr && g_aot_map_count >= ZC_AOT_MAX_MODULES)) {
        pthread_mutex_unlock(&g_aot_mtx);
        return -11;
    }
    uint32_t *mod_vas  = hdr->block_count ? (uint32_t *)malloc((size_t)hdr->block_count * sizeof(uint32_t)) : NULL;
    uint16_t *mod_lens = hdr->block_count ? (uint16_t *)malloc((size_t)hdr->block_count * sizeof(uint16_t)) : NULL;
    uint32_t  min_va = 0xFFFFFFFFu;
    uint32_t  max_va = 0u;
    uint32_t  registered = 0u;
    for (uint32_t i = 0u; i < hdr->block_count; ++i) {
        uint32_t va = blks[i].guest_va;
        uint32_t off = blks[i].code_offset;
        if (va >= 0x80000000u || off >= hdr->code_size) continue;
        if (zc_aot_is_native_hook(va)) continue;
        uint32_t pg = va >> 12;
        if (!g_zc_aot_block_pages[pg]) {
            g_zc_aot_block_pages[pg] = zc_aot_alloc_block_page();
            if (!g_zc_aot_block_pages[pg]) continue;
        }
        g_zc_aot_block_pages[pg][va & 0xFFFu] = (void *)(uintptr_t)(code_base + off);
        if (mod_vas && mod_lens) {
            uint16_t gbytes = blks[i].guest_bytes;
            uint32_t end_va = va + (gbytes ? (uint32_t)gbytes : 1u);
            mod_vas[registered]  = va;
            mod_lens[registered] = gbytes;
            if (va < min_va) min_va = va;
            if (end_va > max_va) max_va = end_va;
        }
        registered++;
    }
    if (mod_vas && mod_lens && registered > 0u && g_aot_mod_len_count < ZC_AOT_MAX_MODULES) {
        uint32_t *shrunk_vas  = (uint32_t *)realloc(mod_vas,  (size_t)registered * sizeof(uint32_t));
        uint16_t *shrunk_lens = (uint16_t *)realloc(mod_lens, (size_t)registered * sizeof(uint16_t));
        uint32_t m_idx = g_aot_mod_len_count;
        g_aot_mod_lens[m_idx].min_va = min_va;
        g_aot_mod_lens[m_idx].max_va = max_va;
        g_aot_mod_lens[m_idx].count  = registered;
        g_aot_mod_lens[m_idx].vas    = shrunk_vas  ? shrunk_vas  : mod_vas;
        g_aot_mod_lens[m_idx].lens   = shrunk_lens ? shrunk_lens : mod_lens;
        __atomic_store_n(&g_aot_mod_len_count, m_idx + 1u, __ATOMIC_RELEASE);
    } else {
        free(mod_vas);
        free(mod_lens);
    }

    if (dl_handle) g_aot_dls[g_aot_dl_count++] = dl_handle;
    if (map_addr) {
        g_aot_maps[g_aot_map_count].addr = map_addr;
        g_aot_maps[g_aot_map_count].len = map_len;
        g_aot_map_count++;
    }
    if (set_primary) {
        g_aot_code_base = code_base;
        g_aot_loop_fn = (ZcAotLoopFn)(uintptr_t)(code_base + hdr->trampoline_off);
        g_aot_block_count = registered;
        __atomic_store_n(&g_aot_active, 1, __ATOMIC_RELEASE);
    } else {
        g_aot_block_count += registered;
    }
    pthread_mutex_unlock(&g_aot_mtx);
#if defined(__GLIBC__)
    malloc_trim(0);
#endif

    ZC_LOGI(TAG, "Loaded %s AOT module (%s, arch=%s, blocks=%u/%u, code=%u KB)",
            mods[0].name[0] ? mods[0].name : "module",
            map_addr ? "wx-bundle" : "elf",
            (host_arch == ZC_AOT_ARCH_ARM64) ? "arm64-v8a" : "x86_64",
            registered, hdr->block_count, (hdr->code_size + 1023u) / 1024u);
    return 0;
}

static int validate_and_register_aot_bundle(void *dl, const char *pe_path, uint32_t expected_base,
                                            uint32_t host_arch, int set_primary) {
    ZcAotGetBundleFn get_bundle = (ZcAotGetBundleFn)dlsym(dl, "zc_aot_get_bundle");
    if (!get_bundle) {
        ZC_LOGE(TAG, "zc_aot_get_bundle symbol missing in AOT module");
        return -3;
    }

    const uint8_t *code_base = NULL;
    const ZcAotBundleHeader *hdr = get_bundle(&code_base);
    if (!hdr || !code_base) {
        ZC_LOGE(TAG, "zc_aot_get_bundle returned NULL");
        return -4;
    }
    if (hdr->magic != ZC_AOT_BUNDLE_MAGIC || hdr->version != ZC_AOT_BUNDLE_VERSION) {
        ZC_LOGE(TAG, "Invalid AOT header magic=0x%08x ver=%u", hdr->magic, hdr->version);
        return -5;
    }
    if (hdr->arch != host_arch) {
        ZC_LOGE(TAG, "AOT arch mismatch: bundle=%u host=%u", hdr->arch, host_arch);
        return -6;
    }
    if (hdr->module_count == 0u || hdr->trampoline_off >= hdr->code_size) {
        ZC_LOGE(TAG, "Corrupt AOT header counts");
        return -7;
    }

    const ZcAotModuleHash *mods = (const ZcAotModuleHash *)(const void *)(hdr + 1);
    const ZcAotBlockEntry *blks = (const ZcAotBlockEntry *)(const void *)(mods + hdr->module_count);

    if (pe_path && pe_path[0]) {
        uint8_t file_sha[32];
        if (zc_sha256_file(pe_path, file_sha) != 0) {
            ZC_LOGE(TAG, "Failed hashing %s for AOT validation", pe_path);
            return -8;
        }
        if (memcmp(file_sha, mods[0].sha256, 32u) != 0) {
            ZC_LOGE(TAG, "AOT SHA-256 mismatch with %s", pe_path);
            return -9;
        }
        if (expected_base != 0u && mods[0].image_base != expected_base) {
            ZC_LOGE(TAG, "AOT ImageBase mismatch: aot=0x%08x loaded=0x%08x",
                    mods[0].image_base, expected_base);
            return -10;
        }
    }

    return register_aot_tables(hdr, mods, blks, code_base, dl, NULL, 0u, host_arch, set_primary);
}

static int load_raw_aot_bundle_file(const char *bundle_path, const char *pe_path, uint32_t expected_base,
                                    uint32_t host_arch, int set_primary) {
    FILE *fp = fopen(bundle_path, "rb");
    if (!fp) return -2;

    ZcAotBundleHeader hdr;
    if (fread(&hdr, 1u, sizeof(hdr), fp) != sizeof(hdr)) {
        fclose(fp);
        return -4;
    }
    if (hdr.magic != ZC_AOT_BUNDLE_MAGIC || hdr.version != ZC_AOT_BUNDLE_VERSION ||
        hdr.arch != host_arch || hdr.module_count == 0u || hdr.module_count > 16u ||
        hdr.code_size == 0u || hdr.code_size > 64u * 1024u * 1024u ||
        hdr.trampoline_off >= hdr.code_size || hdr.block_count > 2000000u) {
        fclose(fp);
        ZC_LOGW(TAG, "Invalid raw AOT bundle header in %s", bundle_path);
        return -5;
    }

    size_t mod_sz = (size_t)hdr.module_count * sizeof(ZcAotModuleHash);
    size_t blk_sz = (size_t)hdr.block_count * sizeof(ZcAotBlockEntry);
    ZcAotModuleHash *mods = (ZcAotModuleHash *)malloc(mod_sz);
    ZcAotBlockEntry *blks = blk_sz ? (ZcAotBlockEntry *)malloc(blk_sz) : NULL;
    if (!mods || (blk_sz && !blks)) {
        free(mods);
        free(blks);
        fclose(fp);
        return -11;
    }
    if (fread(mods, 1u, mod_sz, fp) != mod_sz ||
        (blk_sz && fread(blks, 1u, blk_sz, fp) != blk_sz)) {
        free(mods);
        free(blks);
        fclose(fp);
        return -5;
    }

    if (pe_path && pe_path[0]) {
        uint8_t file_sha[32];
        if (zc_sha256_file(pe_path, file_sha) != 0 ||
            memcmp(file_sha, mods[0].sha256, 32u) != 0 ||
            (expected_base != 0u && mods[0].image_base != expected_base)) {
            free(mods);
            free(blks);
            fclose(fp);
            ZC_LOGW(TAG, "Raw AOT bundle hash/base mismatch for %s", pe_path);
            return -9;
        }
    }

    /* Strict W^X anonymous allocation: allocate RW, load machine code, flip RX (never RWX). */
    long sys_pg = sysconf(_SC_PAGESIZE);
    size_t page_sz = (sys_pg > 0) ? (size_t)sys_pg : 4096u;
    size_t map_sz = ((size_t)hdr.code_size + page_sz - 1u) & ~(page_sz - 1u);
#if defined(__APPLE__) && TARGET_OS_IOS && !TARGET_OS_SIMULATOR
    if (!zc_apple_ios_has_jit()) {
        ZC_LOGI(TAG, "iOS stock W^X mode: using x86 interpreter + native blitter acceleration");
        free(mods);
        free(blks);
        fclose(fp);
        return -13;
    }
#endif
    void *code_mem = MAP_FAILED;
#if defined(__APPLE__)
    int used_map_jit = 0;
#if TARGET_OS_OSX
    code_mem = mmap(NULL, map_sz, PROT_READ | PROT_WRITE | PROT_EXEC,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT, -1, 0);
    if (code_mem != MAP_FAILED) {
        used_map_jit = 1;
    } else
#endif
    {
        code_mem = mmap(NULL, map_sz, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    }
    if (code_mem == MAP_FAILED) {
        free(mods);
        free(blks);
        fclose(fp);
        return -12;
    }
#if defined(__aarch64__) && TARGET_OS_OSX
    if (used_map_jit) {
        pthread_jit_write_protect_np(0);
    }
#endif
    size_t got = fread(code_mem, 1u, hdr.code_size, fp);
#if defined(__aarch64__) && TARGET_OS_OSX
    if (used_map_jit) {
        pthread_jit_write_protect_np(1);
    }
#endif
    fclose(fp);
    if (got != hdr.code_size) {
        munmap(code_mem, map_sz);
        free(mods);
        free(blks);
        return -5;
    }
    sys_icache_invalidate(code_mem, hdr.code_size);
    if (!used_map_jit && mprotect(code_mem, map_sz, PROT_READ | PROT_EXEC) != 0) {
        ZC_LOGE(TAG, "mprotect(PROT_READ|PROT_EXEC) failed for AOT bundle");
        munmap(code_mem, map_sz);
        free(mods);
        free(blks);
        return -13;
    }
#else
    code_mem = mmap(NULL, map_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (code_mem == MAP_FAILED) {
        free(mods);
        free(blks);
        fclose(fp);
        return -12;
    }
    if (fread(code_mem, 1u, hdr.code_size, fp) != hdr.code_size) {
        munmap(code_mem, map_sz);
        free(mods);
        free(blks);
        fclose(fp);
        return -5;
    }
    fclose(fp);

    __builtin___clear_cache((char *)code_mem, (char *)code_mem + hdr.code_size);
    if (mprotect(code_mem, map_sz, PROT_READ | PROT_EXEC) != 0) {
        ZC_LOGE(TAG, "mprotect(PROT_READ|PROT_EXEC) failed for AOT bundle");
        munmap(code_mem, map_sz);
        free(mods);
        free(blks);
        return -13;
    }
#endif

    int rc = register_aot_tables(&hdr, mods, blks, (const uint8_t *)code_mem,
                                 NULL, code_mem, map_sz, host_arch, set_primary);
    free(mods);
    free(blks);
    if (rc != 0) {
        munmap(code_mem, map_sz);
    }
    return rc;
}

int zc_aot_loader_init(const char *native_lib_dir, const char *exe_path, uint32_t exe_image_base) {
    char cache_dir_copy[1024];
    pthread_mutex_lock(&g_aot_mtx);
    snprintf(cache_dir_copy, sizeof(cache_dir_copy), "%s", g_aot_cache_dir);
    pthread_mutex_unlock(&g_aot_mtx);

    zc_aot_loader_reset();

    uint32_t host_arch = expected_host_arch();
    if (host_arch == 0u) {
        ZC_LOGW(TAG, "Unsupported host arch for AOT ELF");
        return -1;
    }

    if (cache_dir_copy[0] && exe_path && exe_path[0]) {
        uint8_t file_sha[32];
        if (zc_sha256_file(exe_path, file_sha) == 0) {
            char sha16[17];
            for (int i = 0; i < 8; ++i) {
                snprintf(sha16 + i * 2, 3, "%02x", (unsigned)file_sha[i]);
            }
            sha16[16] = '\0';
            char bundle_path[1200];
            snprintf(bundle_path, sizeof(bundle_path), "%s/zuma_%s_%s.zcaot",
                     cache_dir_copy,
                     (host_arch == ZC_AOT_ARCH_ARM64) ? "arm64-v8a" : "x86_64",
                     sha16);
            int brc = load_raw_aot_bundle_file(bundle_path, exe_path, exe_image_base, host_arch, 1);
            if (brc == 0) {
                return 0;
            }
        }
    }

    void *dl = NULL;
    if (native_lib_dir && native_lib_dir[0]) {
        char path[1200];
        snprintf(path, sizeof(path), "%s/libzuma_aot.so", native_lib_dir);
        dl = dlopen(path, RTLD_NOW);
        if (!dl) {
            ZC_LOGW(TAG, "dlopen(%s) failed: %s", path, dlerror());
        }
    }
    if (!dl) {
        dl = dlopen("libzuma_aot.so", RTLD_NOW);
    }
    if (!dl) {
        ZC_LOGW(TAG, "libzuma_aot.so not available (%s)", dlerror());
        return -2;
    }

    int rc = validate_and_register_aot_bundle(dl, exe_path, exe_image_base, host_arch, 1);
    if (rc != 0) {
        dlclose(dl);
        return rc;
    }
    return 0;
}

int zc_aot_loader_add_module(const char *so_path, const char *pe_path, uint32_t loaded_image_base) {
    if (!so_path || !so_path[0] || !__atomic_load_n(&g_aot_active, __ATOMIC_ACQUIRE)) {
        return -1;
    }
    uint32_t host_arch = expected_host_arch();
    if (host_arch == 0u) return -2;

    void *dl = dlopen(so_path, RTLD_NOW);
    if (!dl) {
        return -3;
    }
    int rc = validate_and_register_aot_bundle(dl, pe_path, loaded_image_base, host_arch, 0);
    if (rc != 0) {
        dlclose(dl);
        return rc;
    }
    return 0;
}

int zc_aot_loader_add_bundle(const char *bundle_path, const char *pe_path, uint32_t loaded_image_base) {
    if (!bundle_path || !bundle_path[0] || !__atomic_load_n(&g_aot_active, __ATOMIC_ACQUIRE)) {
        return -1;
    }
    uint32_t host_arch = expected_host_arch();
    if (host_arch == 0u) return -2;
    return load_raw_aot_bundle_file(bundle_path, pe_path, loaded_image_base, host_arch, 0);
}

int zc_aot_loader_is_active(void) {
    return __atomic_load_n(&g_aot_active, __ATOMIC_ACQUIRE);
}

uint32_t zc_aot_loader_block_count(void) {
    return g_aot_block_count;
}

int zc_aot_run(ZcCpu *c, uint64_t max_insns,
               uint32_t expected_ret_va, uint32_t min_unwind_esp) {
    if (!c || !__atomic_load_n(&g_aot_active, __ATOMIC_ACQUIRE) || !g_aot_loop_fn) {
        return 0;
    }
    uint32_t va = c->eip;
    if (va < 0x1000u || va >= ZC_GUEST_EXIT_SENTINEL || zc_aot_is_native_hook(va)) {
        return 0;
    }
    void **pg = g_zc_aot_block_pages[va >> 12];
    if (!pg || !__atomic_load_n(&pg[va & 0xFFFu], __ATOMIC_ACQUIRE)) {
        return 0;
    }

    uint64_t ins0 = c->insns_executed;
    g_aot_loop_fn(c, max_insns, expected_ret_va, min_unwind_esp, g_zc_aot_block_pages);
    return (c->insns_executed > ins0) ? 1 : 0;
}
