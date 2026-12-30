#include "zc_win32_native.h"
#include "zc_aot_loader.h"
#include "zc_arm64_jit.h"
#include "zc_x86_patch_exec.h"
#include "../common/zc_edition_caps.h"
#include "../common/zc_platform.h"
#include "../common/zc_vfs.h"
#include "../../src/zuma_abi.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#if defined(__linux__)
#include <setjmp.h>
#include <signal.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#if defined(__APPLE__)
#include <sys/time.h>
#endif
#include <unistd.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__x86_64__) || defined(__SSE2__)
#include <emmintrin.h>
#endif

#define TAG "ZC_WIN32_NAT"

/* =========================================================================
 * Direct Arena Memory Helpers (Unaligned ARM64-Safe)
 * ========================================================================= */

static inline uint8_t *arena_ptr(const ZcWin32Native *s, uint32_t va) {
    return s->arena.base + va;
}

static inline int va_ok(const ZcWin32Native *s, uint32_t va, uint32_t sz) {
    if (va < 0x1000u || (uint64_t)va + sz > ZC_ARENA_SIZE) return 0;
    return zc_arena_is_va_committed(&s->arena, va);
}

static inline uint32_t n_rd32(const ZcWin32Native *s, uint32_t va) {
    if (!va_ok(s, va, 4)) return 0;
    return zc_rd32(s->arena.base, va);
}

static inline void n_wr32(ZcWin32Native *s, uint32_t va, uint32_t val) {
    if (!va_ok(s, va, 4)) return;
    zc_wr32(s->arena.base, va, val);
}

static inline uint16_t n_rd16(const ZcWin32Native *s, uint32_t va) {
    if (!va_ok(s, va, 2)) return 0;
    return zc_rd16(s->arena.base, va);
}

static inline void n_wr16(ZcWin32Native *s, uint32_t va, uint16_t val) {
    if (!va_ok(s, va, 2)) return;
    zc_wr16(s->arena.base, va, val);
}

static void n_rd_bytes(const ZcWin32Native *s, uint32_t va, void *dst, size_t len) {
    if (!dst || len == 0) return;
    if (!va_ok(s, va, (uint32_t)len)) {
        memset(dst, 0, len);
        return;
    }
    memcpy(dst, arena_ptr(s, va), len);
}

static void n_wr_bytes(ZcWin32Native *s, uint32_t va, const void *src, size_t len) {
    if (!src || len == 0 || !va_ok(s, va, (uint32_t)len)) return;
    memcpy(arena_ptr(s, va), src, len);
}

static void n_rd_cstr(const ZcWin32Native *s, uint32_t va, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    buf[0] = '\0';
    if (!va_ok(s, va, 1)) return;
    const char *p = (const char *)arena_ptr(s, va);
    size_t i = 0;
    for (; i + 1 < cap && va_ok(s, va + (uint32_t)i, 1); ++i) {
        char c = p[i];
        buf[i] = c;
        if (c == '\0') return;
    }
    buf[i] = '\0';
}

static void n_rd_wstr_ascii(const ZcWin32Native *s, uint32_t va, char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    buf[0] = '\0';
    if (!va_ok(s, va, 2)) return;
    size_t i = 0;
    for (; i + 1 < cap && va_ok(s, va + (uint32_t)i * 2u, 2); ++i) {
        uint16_t wc = zc_rd16(s->arena.base, va + (uint32_t)i * 2u);
        if (wc == 0) break;
        buf[i] = (wc < 128u) ? (char)wc : '?';
    }
    buf[i] = '\0';
}

static uint32_t n_wr_static_cstr(ZcWin32Native *s, const char *str) {
    size_t len = strlen(str) + 1u;
    pthread_mutex_lock(&s->api_mtx);
    uint32_t va = s->static_cursor;
    if (va + len > ZC_GUEST_DATA_BASE + ZC_GUEST_DATA_SIZE) {
        pthread_mutex_unlock(&s->api_mtx);
        return 0;
    }
    memcpy(arena_ptr(s, va), str, len);
    s->static_cursor = (va + (uint32_t)len + 3u) & ~3u;
    pthread_mutex_unlock(&s->api_mtx);
    return va;
}

static uint32_t n_wr_static_bytes(ZcWin32Native *s, const void *data, size_t len) {
    pthread_mutex_lock(&s->api_mtx);
    uint32_t va = s->static_cursor;
    if (va + len > ZC_GUEST_DATA_BASE + ZC_GUEST_DATA_SIZE) {
        pthread_mutex_unlock(&s->api_mtx);
        return 0;
    }
    memcpy(arena_ptr(s, va), data, len);
    s->static_cursor = (va + (uint32_t)len + 3u) & ~3u;
    pthread_mutex_unlock(&s->api_mtx);
    return va;
}

static int heap_bucket_floor(uint32_t aligned) {
    uint32_t units = aligned >> 4;
    int b = 0;
    while (b < 31 && (1u << (b + 1)) <= units) b++;
    return b;
}

static inline void heap_free_insert(ZcWin32Native *s, uint32_t hdr) {
    uint32_t aligned = zc_rd32(s->arena.base, hdr);
    if (aligned < 16u) aligned = 16u;
    int b = heap_bucket_floor(aligned);
    uint32_t old_head = s->heap_free_head[b];
    zc_wr32(s->arena.base, hdr + 4u, 0x5A434652u); /* 'ZCFR' */
    zc_wr32(s->arena.base, hdr + 8u, old_head);
    zc_wr32(s->arena.base, hdr + 16u, 0u);          /* prev_free */
    if (old_head) zc_wr32(s->arena.base, old_head + 16u, hdr);
    s->heap_free_head[b] = hdr;
}

static inline void heap_free_remove(ZcWin32Native *s, uint32_t hdr) {
    uint32_t aligned = zc_rd32(s->arena.base, hdr);
    if (aligned < 16u) aligned = 16u;
    int b = heap_bucket_floor(aligned);
    uint32_t next_f = zc_rd32(s->arena.base, hdr + 8u);
    uint32_t prev_f = zc_rd32(s->arena.base, hdr + 16u);
    if (prev_f) zc_wr32(s->arena.base, prev_f + 8u, next_f);
    else s->heap_free_head[b] = next_f;
    if (next_f) zc_wr32(s->arena.base, next_f + 16u, prev_f);
    zc_wr32(s->arena.base, hdr + 4u, 0u);
    zc_wr32(s->arena.base, hdr + 8u, 0u);
}

static uint32_t heap_take_free_block_locked(ZcWin32Native *s, uint32_t best_hdr, uint32_t aligned) {
    heap_free_remove(s, best_hdr);
    uint32_t bsz = zc_rd32(s->arena.base, best_hdr);
    if (bsz >= aligned + 32u) {
        uint32_t rem_hdr = best_hdr + 16u + aligned;
        uint32_t rem_aligned = bsz - aligned - 16u;
        zc_wr32(s->arena.base, best_hdr, aligned);
        zc_wr32(s->arena.base, rem_hdr, rem_aligned);
        zc_wr32(s->arena.base, rem_hdr + 12u, best_hdr); /* phys_prev */
        uint32_t after = rem_hdr + 16u + rem_aligned;
        if (after < s->heap_cursor) {
            zc_wr32(s->arena.base, after + 12u, rem_hdr);
        } else {
            s->heap_last_hdr = rem_hdr;
        }
        heap_free_insert(s, rem_hdr);
    }
    zc_wr32(s->arena.base, best_hdr + 4u, 0x5A434850u); /* 'ZCHP' */
    zc_wr32(s->arena.base, best_hdr + 8u, 0u);
    return best_hdr + 16u;
}

uint32_t zc_win32_native_guest_alloc(ZcWin32Native *s, uint32_t size) {
    if (size == 0) size = 16u;
    uint32_t aligned = (size + 15u) & ~15u;
    if (aligned < size) return 0; /* overflow guard */
    uint32_t total = aligned + 16u; /* 16-byte header storing allocation size & links */
    if (total < aligned) return 0;

    pthread_mutex_lock(&s->heap_mtx);
    int b0 = heap_bucket_floor(aligned);
    /* Scan floor bucket (up to 256 nodes) for tightest fit */
    uint32_t best_hdr = 0, best_sz = 0xFFFFFFFFu;
    uint32_t cur = s->heap_free_head[b0];
    int step = 0;
    for (; cur && step < 256; ++step) {
        uint32_t bsz = zc_rd32(s->arena.base, cur);
        if (bsz >= aligned && bsz < best_sz) {
            best_hdr = cur; best_sz = bsz;
            if (bsz == aligned) break;
        }
        cur = zc_rd32(s->arena.base, cur + 8u);
    }
    /* Fallback to larger buckets (all nodes >= 16<<(b0+1) > aligned) */
    if (!best_hdr) {
        for (int b = b0 + 1; b < 32; ++b) {
            uint32_t c2 = s->heap_free_head[b];
            if (c2) {
                for (int s2 = 0; c2 && s2 < 8; ++s2) {
                    uint32_t bsz = zc_rd32(s->arena.base, c2);
                    if (bsz >= aligned && bsz < best_sz) {
                        best_hdr = c2; best_sz = bsz;
                    }
                    c2 = zc_rd32(s->arena.base, c2 + 8u);
                }
                if (best_hdr) break;
            }
        }
    }
    if (best_hdr) {
        uint32_t ret = heap_take_free_block_locked(s, best_hdr, aligned);
        pthread_mutex_unlock(&s->heap_mtx);
        return ret;
    }

    uint32_t hdr = s->heap_cursor;
    uint64_t end = (uint64_t)hdr + total;
    if (end > ZC_GUEST_HEAP_MAX) {
        /* Exhaustive scan of remaining nodes in b0 before failing OOM */
        while (cur) {
            uint32_t bsz = zc_rd32(s->arena.base, cur);
            if (bsz >= aligned) {
                uint32_t ret = heap_take_free_block_locked(s, cur, aligned);
                pthread_mutex_unlock(&s->heap_mtx);
                return ret;
            }
            cur = zc_rd32(s->arena.base, cur + 8u);
        }
        pthread_mutex_unlock(&s->heap_mtx);
        return 0;
    }
    while (end > s->heap_mapped_end) {
        uint32_t chunk = 0x00400000u; /* 4 MB commit step */
        if (zc_arena_commit(&s->arena, s->heap_mapped_end, chunk) != 0) {
            pthread_mutex_unlock(&s->heap_mtx);
            return 0;
        }
        s->heap_mapped_end += chunk;
    }
    uint32_t prev_hdr = s->heap_last_hdr;
    zc_wr32(s->arena.base, hdr, aligned);
    zc_wr32(s->arena.base, hdr + 4u, 0x5A434850u); /* 'ZCHP' */
    zc_wr32(s->arena.base, hdr + 8u, 0u);
    zc_wr32(s->arena.base, hdr + 12u, prev_hdr);
    s->heap_cursor = (uint32_t)end;
    s->heap_last_hdr = hdr;
    pthread_mutex_unlock(&s->heap_mtx);
    return hdr + 16u;
}

static void zc_win32_native_guest_free(ZcWin32Native *s, uint32_t ptr) {
    if (!s || ptr < ZC_GUEST_HEAP_BASE + 16u || (ptr & 15u)) return;
    pthread_mutex_lock(&s->heap_mtx);
    if (ptr >= s->heap_cursor) {
        pthread_mutex_unlock(&s->heap_mtx);
        return;
    }
    uint32_t hdr = ptr - 16u;
    uint32_t magic = zc_rd32(s->arena.base, hdr + 4u);
    if (magic != 0x5A434850u) {
        pthread_mutex_unlock(&s->heap_mtx);
        return;
    }
    uint32_t aligned = zc_rd32(s->arena.base, hdr);
    if (aligned < 16u) aligned = 16u;

    /* Coalesce backward with physically preceding free block */
    uint32_t prev = zc_rd32(s->arena.base, hdr + 12u);
    if (prev >= ZC_GUEST_HEAP_BASE && prev < hdr &&
        zc_rd32(s->arena.base, prev + 4u) == 0x5A434652u) {
        uint32_t prev_sz = zc_rd32(s->arena.base, prev);
        if (prev + 16u + prev_sz == hdr) {
            heap_free_remove(s, prev);
            aligned += 16u + prev_sz;
            hdr = prev;
            zc_wr32(s->arena.base, hdr, aligned);
            uint32_t nxt = hdr + 16u + aligned;
            if (nxt < s->heap_cursor) {
                zc_wr32(s->arena.base, nxt + 12u, hdr);
            } else {
                s->heap_last_hdr = hdr;
            }
        }
    }

    /* Coalesce forward with physically next free block */
    uint32_t nxt = hdr + 16u + aligned;
    if (nxt < s->heap_cursor && zc_rd32(s->arena.base, nxt + 4u) == 0x5A434652u) {
        uint32_t nxt_sz = zc_rd32(s->arena.base, nxt);
        heap_free_remove(s, nxt);
        aligned += 16u + nxt_sz;
        zc_wr32(s->arena.base, hdr, aligned);
        uint32_t nxt2 = hdr + 16u + aligned;
        if (nxt2 < s->heap_cursor) {
            zc_wr32(s->arena.base, nxt2 + 12u, hdr);
        } else {
            s->heap_last_hdr = hdr;
        }
    }

    /* Reclaim tail directly into heap_cursor when adjacent to heap_cursor */
    if (hdr + 16u + aligned == s->heap_cursor) {
        uint32_t old_cursor = s->heap_cursor;
        zc_wr32(s->arena.base, hdr + 4u, 0u);
        s->heap_last_hdr = zc_rd32(s->arena.base, hdr + 12u);
        s->heap_cursor = hdr;
        uint32_t p_start = (hdr + 4095u) & ~4095u;
        uint32_t p_end   = (old_cursor + 4095u) & ~4095u;
        if (p_end > s->heap_mapped_end) p_end = s->heap_mapped_end;
        if (p_end > p_start && (p_end - p_start) >= 16384u) {
            madvise(s->arena.base + p_start, (size_t)(p_end - p_start), MADV_DONTNEED);
        }
    } else {
        heap_free_insert(s, hdr);
        uint32_t p_start = (hdr + 20u + 4095u) & ~4095u;
        uint32_t p_end   = (hdr + 16u + aligned) & ~4095u;
        if (p_end > p_start && (p_end - p_start) >= 16384u) {
            madvise(s->arena.base + p_start, (size_t)(p_end - p_start), MADV_DONTNEED);
        }
    }
    pthread_mutex_unlock(&s->heap_mtx);
}

/* =========================================================================
 * Handle Table (Protected by api_mtx)
 * ========================================================================= */

typedef enum ZcNativeHandleKind {
    ZC_NHK_NONE = 0,
    ZC_NHK_FILE,
    ZC_NHK_MUTEX,
    ZC_NHK_EVENT,
    ZC_NHK_HEAP,
    ZC_NHK_MODULE,
    ZC_NHK_HWND,
    ZC_NHK_THREAD,
    ZC_NHK_FIND,
    ZC_NHK_REGKEY,
    ZC_NHK_MAPPING
} ZcNativeHandleKind;

typedef struct ZcNativeHandleEntry {
    ZcNativeHandleKind kind;
    FILE    *fp;
    char     name[256];
    uint32_t val;
    uint32_t extra;
    uint32_t userdata;
    uint32_t style;
    uint32_t exstyle;
    uint32_t ctrl_id;
} ZcNativeHandleEntry;

static ZcNativeHandleEntry g_nhandles[ZC_MAX_NATIVE_HANDLES];

static uint32_t alloc_handle(ZcWin32Native *s, ZcNativeHandleKind kind, FILE *fp,
                             const char *name, uint32_t val, uint32_t extra) {
    pthread_mutex_lock(&s->api_mtx);
    for (uint32_t i = 4; i < ZC_MAX_NATIVE_HANDLES; ++i) {
        if (g_nhandles[i].kind == ZC_NHK_NONE) {
            memset(&g_nhandles[i], 0, sizeof(g_nhandles[i]));
            g_nhandles[i].kind = kind;
            g_nhandles[i].fp = fp;
            g_nhandles[i].val = val;
            g_nhandles[i].extra = extra;
            if (name) snprintf(g_nhandles[i].name, sizeof(g_nhandles[i].name), "%s", name);
            pthread_mutex_unlock(&s->api_mtx);
            return 0x1000u + i * 4u;
        }
    }
    pthread_mutex_unlock(&s->api_mtx);
    return 0;
}

static ZcNativeHandleEntry *lookup_handle_nolock(uint32_t h) {
    if (h < 0x1010u || ((h - 0x1000u) & 3u) != 0) return NULL;
    uint32_t idx = (h - 0x1000u) / 4u;
    if (idx >= ZC_MAX_NATIVE_HANDLES || g_nhandles[idx].kind == ZC_NHK_NONE) return NULL;
    return &g_nhandles[idx];
}

/* =========================================================================
 * Helpers: Path & Real INI (.inf / .ini) Access
 * ========================================================================= */

static void normalize_upper(const char *src, char *dst, size_t cap) {
    size_t i = 0;
    for (; src && src[i] && i + 1 < cap; ++i) {
        dst[i] = (char)toupper((unsigned char)src[i]);
    }
    dst[i] = '\0';
}

static const char *extract_basename_ptr(const char *p) {
    if (!p) return "";
    const char *s1 = strrchr(p, '/');
    const char *s2 = strrchr(p, '\\');
    const char *b = p;
    if (s1 && s1 + 1 > b) b = s1 + 1;
    if (s2 && s2 + 1 > b) b = s2 + 1;
    return b;
}

static const char *strip_win_drive_prefix(const char *win_path) {
    const char *rel = win_path;
    if (strlen(win_path) >= 2 && win_path[1] == ':') rel = win_path + 2;
    while (*rel == '\\' || *rel == '/') rel++;
    if (strncasecmp(rel, "Games\\Zuma\\", 11) == 0 ||
        strncasecmp(rel, "Games/Zuma/", 11) == 0) {
        rel += 11;
    }
    return rel;
}

static int resolve_ini_path(const ZcWin32Native *s, const char *win_ini,
                            char *out_abs, size_t cap) {
    if (!win_ini || !win_ini[0]) {
        if (zc_vfs_resolve_file(s->game_root, "properties/zucomplexconf.ini", out_abs, cap)) return 1;
        snprintf(out_abs, cap, "%s/properties/zucomplexconf.ini", s->game_root);
        return 1;
    }
    const char *rel = strip_win_drive_prefix(win_ini);
    const char *base = extract_basename_ptr(rel);
    if (strcasecmp(base, "zucomplexconf.ini") == 0 || strcasecmp(base, "zucomplexconf.inf") == 0) {
        if (zc_vfs_resolve_file(s->game_root, "properties/zucomplexconf.ini", out_abs, cap)) return 1;
        if (s->reg_ini_path[0]) {
            snprintf(out_abs, cap, "%s", s->reg_ini_path);
            return 1;
        }
        snprintf(out_abs, cap, "%s/properties/zucomplexconf.ini", s->game_root);
        return 1;
    }
    if (zc_vfs_resolve_file(s->game_root, rel, out_abs, cap)) return 1;
    snprintf(out_abs, cap, "%s/%s", s->game_root, rel);
    for (char *p = out_abs; *p; ++p) if (*p == '\\') *p = '/';
    return 0;
}

static int ini_read_key(const char *abs_path, const char *section, const char *key,
                        char *out_val, size_t cap) {
    FILE *fp = fopen(abs_path, "r");
    if (!fp) return 0;
    char line[1024];
    int in_sec = 0;
    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        size_t len = strlen(p);
        while (len > 0 && (p[len - 1] == '\n' || p[len - 1] == '\r' || p[len - 1] == ' ' || p[len - 1] == '\t')) {
            p[--len] = '\0';
        }
        if (len == 0 || p[0] == ';' || p[0] == '#') continue;
        if (p[0] == '[') {
            char *end = strchr(p, ']');
            if (end) {
                *end = '\0';
                in_sec = (strcasecmp(p + 1, section) == 0);
            }
            continue;
        }
        if (!in_sec) continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = p;
        char *kend = eq - 1;
        while (kend >= k && (*kend == ' ' || *kend == '\t')) *kend-- = '\0';
        if (strcasecmp(k, key) == 0) {
            char *v = eq + 1;
            while (*v == ' ' || *v == '\t') v++;
            snprintf(out_val, cap, "%s", v);
            fclose(fp);
            return 1;
        }
    }
    fclose(fp);
    return 0;
}

/* =========================================================================
 * Nested Synchronous Guest Execution Helper (DllMain / WndProc / initterm)
 * ========================================================================= */

static uint32_t call_guest_sync(ZcWin32Native *s, ZcCpu *c, uint32_t fn_va,
                                int is_stdcall, int argc, const uint32_t *argv) {
    (void)s;
    (void)is_stdcall;
    uint32_t saved_eip = c->eip;
    uint32_t saved_esp = c->esp;

    for (int i = argc - 1; i >= 0; --i) {
        zc_push32(c, argv[i]);
    }
    zc_push32(c, ZC_GUEST_CALL_RET_SENTINEL);
    uint32_t min_unwind_esp = saved_esp;

    zc_call_va(c, fn_va, ZC_GUEST_CALL_RET_SENTINEL, min_unwind_esp);
    uint32_t res = c->eax;

    if (c->eip == ZC_GUEST_CALL_RET_SENTINEL) {
        c->esp = saved_esp;
        c->eip = saved_eip;
    }
    return res;
}

/* =========================================================================
 * Stub Table Registration & Dispatch
 * ========================================================================= */

static uint32_t register_stub(ZcWin32Native *s, const char *dll, const char *name,
                              uint16_t ordinal, uint16_t arg_count, ZcNativeShimFn fn) {
    char dll_up[64];
    normalize_upper(dll, dll_up, sizeof(dll_up));

    pthread_mutex_lock(&s->api_mtx);
    for (uint32_t i = 0; i < s->stub_count; ++i) {
        ZcNativeApiStub *st = &s->stubs[i];
        if (strcmp(st->dll, dll_up) == 0 && strcmp(st->name, name) == 0) {
            if (fn) {
                st->fn = fn;
                st->arg_count = arg_count;
            }
            uint32_t va = st->stub_va;
            pthread_mutex_unlock(&s->api_mtx);
            return va;
        }
    }
    if (s->stub_count >= ZC_MAX_STUBS) {
        pthread_mutex_unlock(&s->api_mtx);
        return 0;
    }
    uint32_t idx = s->stub_count++;
    ZcNativeApiStub *st = &s->stubs[idx];
    memset(st, 0, sizeof(*st));
    snprintf(st->dll, sizeof(st->dll), "%s", dll_up);
    snprintf(st->name, sizeof(st->name), "%s", name);
    st->ordinal = ordinal;
    st->arg_count = arg_count;
    st->fn = fn;
    st->stub_va = ZC_GUEST_STUB_BASE + idx * 4u;

    /* Also write clean x86 RET bytes in arena in case anything inspects [stub_va] */
    uint16_t pop_bytes = (!fn || arg_count == 0xFFFFu) ? 0u : (uint16_t)(arg_count * 4u);
    uint8_t code[4];
    if (pop_bytes == 0) {
        code[0] = 0xC3; code[1] = 0x90; code[2] = 0x90; code[3] = 0x90;
    } else {
        code[0] = 0xC2; code[1] = (uint8_t)(pop_bytes & 0xFFu); code[2] = (uint8_t)(pop_bytes >> 8); code[3] = 0x90;
    }
    memcpy(arena_ptr(s, st->stub_va), code, 4);
    pthread_mutex_unlock(&s->api_mtx);
    return st->stub_va;
}

static const char *normalize_crt_dll_name(const char *dll_up) {
    if (!dll_up || !dll_up[0]) return NULL;
    if (strncasecmp(dll_up, "API-MS-WIN-CRT-", 15) == 0 ||
        strncasecmp(dll_up, "UCRTBASE", 8) == 0 ||
        strncasecmp(dll_up, "VCRUNTIME", 9) == 0 ||
        strncasecmp(dll_up, "MSVCR", 5) == 0) {
        return "MSVCRT.DLL";
    }
    if (strncasecmp(dll_up, "API-MS-WIN-CORE-", 16) == 0 ||
        strncasecmp(dll_up, "KERNELBASE", 10) == 0) {
        return "KERNEL32.DLL";
    }
    return NULL;
}

static uint32_t find_or_create_stub(ZcWin32Native *s, const char *dll,
                                    const char *name, uint16_t ordinal) {
    char dll_up[64];
    normalize_upper(dll, dll_up, sizeof(dll_up));
    const char *norm_dll = normalize_crt_dll_name(dll_up);
    pthread_mutex_lock(&s->api_mtx);
    for (uint32_t i = 0; i < s->stub_count; ++i) {
        ZcNativeApiStub *st = &s->stubs[i];
        if (strcmp(st->dll, dll_up) == 0) {
            if ((name && name[0] && strcmp(st->name, name) == 0) ||
                (ordinal != 0 && st->ordinal == ordinal && name && name[0] == '#')) {
                uint32_t va = st->stub_va;
                pthread_mutex_unlock(&s->api_mtx);
                return va;
            }
        }
    }
    if (norm_dll && strcmp(norm_dll, dll_up) != 0) {
        for (uint32_t i = 0; i < s->stub_count; ++i) {
            ZcNativeApiStub *st = &s->stubs[i];
            if (st->fn != NULL && strcmp(st->dll, norm_dll) == 0) {
                if ((name && name[0] && strcmp(st->name, name) == 0) ||
                    (ordinal != 0 && st->ordinal == ordinal && name && name[0] == '#')) {
                    uint32_t va = st->stub_va;
                    pthread_mutex_unlock(&s->api_mtx);
                    return va;
                }
            }
        }
    }
    pthread_mutex_unlock(&s->api_mtx);
    return register_stub(s, dll_up, (name && name[0]) ? name : "#unknown", ordinal, 0u, NULL);
}

static uint32_t find_implemented_stub(ZcWin32Native *s, const char *dll,
                                      const char *name, uint16_t ordinal) {
    char dll_up[64];
    normalize_upper(dll, dll_up, sizeof(dll_up));
    const char *norm_dll = normalize_crt_dll_name(dll_up);
    pthread_mutex_lock(&s->api_mtx);
    for (uint32_t i = 0; i < s->stub_count; ++i) {
        ZcNativeApiStub *st = &s->stubs[i];
        if (st->fn != NULL && strcmp(st->dll, dll_up) == 0) {
            if ((name && name[0] && strcmp(st->name, name) == 0) ||
                (ordinal != 0 && st->ordinal == ordinal && name && name[0] == '#')) {
                uint32_t va = st->stub_va;
                pthread_mutex_unlock(&s->api_mtx);
                return va;
            }
        }
    }
    if (norm_dll && strcmp(norm_dll, dll_up) != 0) {
        for (uint32_t i = 0; i < s->stub_count; ++i) {
            ZcNativeApiStub *st = &s->stubs[i];
            if (st->fn != NULL && strcmp(st->dll, norm_dll) == 0) {
                if ((name && name[0] && strcmp(st->name, name) == 0) ||
                    (ordinal != 0 && st->ordinal == ordinal && name && name[0] == '#')) {
                    uint32_t va = st->stub_va;
                    pthread_mutex_unlock(&s->api_mtx);
                    return va;
                }
            }
        }
    }
    pthread_mutex_unlock(&s->api_mtx);
    return 0;
}

/* =========================================================================
 * Shimmed Win32 Implementations
 * ========================================================================= */

static uint32_t sh_ReturnOne(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 1u;
}
static uint32_t sh_ReturnZero(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 0u;
}
static uint32_t sh_GetVersion(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 0x0A280105u;
}
static uint32_t sh_GetVersionExA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0]) return 0;
    n_wr32(s, a[0] + 4u, 5u);
    n_wr32(s, a[0] + 8u, 1u);
    n_wr32(s, a[0] + 12u, 2600u);
    n_wr32(s, a[0] + 16u, 2u);
    return 1u;
}

static uint32_t find_virtual_dll_handle(const char *name) {
    const char *base = extract_basename_ptr(name);
    if (strcasecmp(base, "kernel32") == 0 || strcasecmp(base, "kernel32.dll") == 0) return 0x77E60000u;
    if (strcasecmp(base, "user32") == 0 || strcasecmp(base, "user32.dll") == 0) return 0x77D40000u;
    if (strcasecmp(base, "gdi32") == 0 || strcasecmp(base, "gdi32.dll") == 0) return 0x77F10000u;
    if (strcasecmp(base, "winmm") == 0 || strcasecmp(base, "winmm.dll") == 0) return 0x76B40000u;
    if (strcasecmp(base, "advapi32") == 0 || strcasecmp(base, "advapi32.dll") == 0) return 0x77DD0000u;
    if (strcasecmp(base, "ddraw") == 0 || strcasecmp(base, "ddraw.dll") == 0) return 0x73760000u;
    if (strcasecmp(base, "dsound") == 0 || strcasecmp(base, "dsound.dll") == 0) return 0x73F10000u;
    if (strcasecmp(base, "bass") == 0 || strcasecmp(base, "bass.dll") == 0) return 0x11000000u;
    if (strcasecmp(base, "zumares") == 0 || strcasecmp(base, "zumares.dll") == 0) return 0x12000000u;
    if (strcasecmp(base, "version") == 0 || strcasecmp(base, "version.dll") == 0) return 0x77C00000u;
    if (strcasecmp(base, "ole32") == 0 || strcasecmp(base, "ole32.dll") == 0) return 0x774E0000u;
    if (strcasecmp(base, "oleaut32") == 0 || strcasecmp(base, "oleaut32.dll") == 0) return 0x77120000u;
    if (strcasecmp(base, "shell32") == 0 || strcasecmp(base, "shell32.dll") == 0) return 0x7C9C0000u;
    if (strcasecmp(base, "wsock32") == 0 || strcasecmp(base, "wsock32.dll") == 0 ||
        strcasecmp(base, "ws2_32") == 0 || strcasecmp(base, "ws2_32.dll") == 0) return 0x71AB0000u;
    if (strcasecmp(base, "comctl32") == 0 || strcasecmp(base, "comctl32.dll") == 0) return 0x773D0000u;
    if (strcasecmp(base, "comdlg32") == 0 || strcasecmp(base, "comdlg32.dll") == 0) return 0x763B0000u;
    if (strcasecmp(base, "msvcrt") == 0 || strcasecmp(base, "msvcrt.dll") == 0) return 0x77C10000u;
    const char *norm = normalize_crt_dll_name(base);
    if (norm) {
        if (strcmp(norm, "MSVCRT.DLL") == 0) return 0x77C10000u;
        if (strcmp(norm, "KERNEL32.DLL") == 0) return 0x77E60000u;
    }
    return 0;
}

static uint32_t sh_GetModuleHandleA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] == 0) return s->main_image.image_base ? s->main_image.image_base : 0x00400000u;
    char name[128];
    n_rd_cstr(s, a[0], name, sizeof(name));
    uint32_t vh = find_virtual_dll_handle(name);
    if (vh) return vh;
    const char *base = extract_basename_ptr(name);
    if (strcasecmp(base, "zumaerrorreport.dll") == 0 && s->error_reporter_enabled) {
        return 0x13000000u;
    }
    pthread_mutex_lock(&s->api_mtx);
    for (uint32_t i = 0; i < s->loaded_dll_count; ++i) {
        if (strcasecmp(s->loaded_dlls[i].module_name, base) == 0) {
            uint32_t h = s->loaded_dlls[i].image_base;
            pthread_mutex_unlock(&s->api_mtx);
            return h;
        }
    }
    pthread_mutex_unlock(&s->api_mtx);
    return 0;
}

static uint32_t sh_GetModuleHandleW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] == 0) return s->main_image.image_base ? s->main_image.image_base : 0x00400000u;
    char name[128];
    n_rd_wstr_ascii(s, a[0], name, sizeof(name));
    uint32_t vh = find_virtual_dll_handle(name);
    if (vh) return vh;
    const char *base = extract_basename_ptr(name);
    if (strcasecmp(base, "zumaerrorreport.dll") == 0 && s->error_reporter_enabled) {
        return 0x13000000u;
    }
    pthread_mutex_lock(&s->api_mtx);
    for (uint32_t i = 0; i < s->loaded_dll_count; ++i) {
        if (strcasecmp(s->loaded_dlls[i].module_name, base) == 0) {
            uint32_t h = s->loaded_dlls[i].image_base;
            pthread_mutex_unlock(&s->api_mtx);
            return h;
        }
    }
    pthread_mutex_unlock(&s->api_mtx);
    return 0;
}

static int peek_pe_preferred_range(const char *path, uint32_t *out_base, uint32_t *out_sz) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    uint8_t hdr[512];
    size_t n = fread(hdr, 1, sizeof(hdr), fp);
    fclose(fp);
    if (n < 0x100 || hdr[0] != 'M' || hdr[1] != 'Z') return 0;
    uint32_t pe = zc_rd32(hdr, 0x3Cu);
    if (pe + 96u > n || memcmp(hdr + pe, "PE\0\0", 4) != 0) return 0;
    *out_base = zc_rd32(hdr, pe + 24u + 28u);
    *out_sz   = (zc_rd32(hdr, pe + 24u + 56u) + 0xFFFu) & ~0xFFFu;
    return 1;
}

static void init_thread_static_tls_slot(ZcWin32Native *s, uint32_t teb_va, uint32_t slot) {
    if (!s || !teb_va || slot >= ZC_MAX_STATIC_TLS) return;
    uint32_t arr_va = teb_va + 0x200u;
    zc_wr32(s->arena.base, teb_va + 0x2Cu, arr_va);
    uint32_t raw_len = s->static_tls[slot].raw_len;
    uint32_t total_len = s->static_tls[slot].total_len;
    uint32_t alloc_len = (total_len < 64u) ? 64u : total_len;
    uint32_t blk_va = zc_win32_native_guest_alloc(s, alloc_len);
    if (!blk_va) return;
    if (va_ok(s, blk_va, alloc_len)) {
        memset(s->arena.base + blk_va, 0, alloc_len);
        uint32_t src_va = s->static_tls[slot].start_va;
        if (raw_len > 0 && raw_len <= alloc_len && src_va != 0 && va_ok(s, src_va, raw_len)) {
            memcpy(s->arena.base + blk_va, s->arena.base + src_va, raw_len);
        }
    }
    zc_wr32(s->arena.base, arr_va + slot * 4u, blk_va);
}

static uint32_t sh_LoadLibraryA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char name[256];
    n_rd_cstr(s, a[0], name, sizeof(name));

    uint32_t vh = find_virtual_dll_handle(name);
    if (vh) return vh;

    const char *base = extract_basename_ptr(name);

    /* Respect sidecar enable/disable toggle in properties/zucomplexconf.ini */
    if (strncasecmp(base, "zuma", 4) == 0 &&
        strcasecmp(base, "zumadllchecker.dll") != 0 &&
        strcasecmp(base, "zumares.dll") != 0) {
        char inf_path[1024], val_s[32];
        resolve_ini_path(s, "properties\\zucomplexconf.ini", inf_path, sizeof(inf_path));
        if (ini_read_key(inf_path, "Sidecars", base, val_s, sizeof(val_s)) && atoi(val_s) == 0) {
            ZC_LOGI(TAG, "LoadLibraryA(\"%s\") skipped (disabled in zucomplexconf.ini)", base);
            return 0;
        }
    }
    if (strcasecmp(base, "zumaerrorreport.dll") == 0) {
        s->error_reporter_enabled = 1;
        ZC_LOGI(TAG, "LoadLibraryA(\"zumaerrorreport.dll\") -> handled natively by host Error Reporter");
        return 0x13000000u;
    }

    pthread_mutex_lock(&s->api_mtx);
    for (uint32_t i = 0; i < s->loaded_dll_count; ++i) {
        if (strcasecmp(s->loaded_dlls[i].module_name, base) == 0) {
            uint32_t h = s->loaded_dlls[i].image_base;
            pthread_mutex_unlock(&s->api_mtx);
            return h;
        }
    }
    pthread_mutex_unlock(&s->api_mtx);

    char abs_path[1024];
    int found = zc_vfs_resolve_file(s->game_root, name, abs_path, sizeof(abs_path));
    if (!found) {
        char mod_rel[300];
        snprintf(mod_rel, sizeof(mod_rel), "modules/%s", base);
        found = zc_vfs_resolve_file(s->game_root, mod_rel, abs_path, sizeof(abs_path));
    }

    if (found) {
        uint32_t pref_base = 0, img_sz = 0;
        uint32_t override_base = 0;
        if (peek_pe_preferred_range(abs_path, &pref_base, &img_sz) &&
            pref_base >= 0x10000000u && (uint64_t)pref_base + img_sz < 0x71A00000ULL &&
            zc_arena_is_chunk_free(&s->arena, pref_base, img_sz)) {
            override_base = 0; /* load at exact Preferred ImageBase -> 0 relocs & 1:1 AOT match! */
        } else {
            pthread_mutex_lock(&s->api_mtx);
            override_base = (s->next_dll_base + 0xFFFFu) & ~0xFFFFu;
            s->next_dll_base = override_base + 0x00400000u;
            pthread_mutex_unlock(&s->api_mtx);
        }

        ZcNativePeImage tmp_img;
        if (zc_native_pe_load_file(&s->arena, abs_path, override_base,
                                   zc_win32_native_resolve_import, s, &tmp_img) == 0) {
            pthread_mutex_lock(&s->api_mtx);
            if (s->loaded_dll_count >= ZC_MAX_LOADED_DLLS) {
                pthread_mutex_unlock(&s->api_mtx);
                zc_native_pe_free(&tmp_img);
                return 0;
            }
            ZcNativePeImage *img = &s->loaded_dlls[s->loaded_dll_count++];
            *img = tmp_img;
            uint32_t hmod = img->image_base;
            uint32_t entry_va = img->entry_va;
            if (override_base != 0) {
                uint32_t end_va = (override_base + img->image_size + 0xFFFFu) & ~0xFFFFu;
                if (end_va > s->next_dll_base) s->next_dll_base = end_va;
            }
            if (img->tls_index_va != 0 && va_ok(s, img->tls_index_va, 4u) &&
                s->static_tls_count < ZC_MAX_STATIC_TLS) {
                uint32_t tslot = s->static_tls_count++;
                uint32_t raw_len = (img->tls_end_va > img->tls_start_va)
                    ? (img->tls_end_va - img->tls_start_va) : 0u;
                if (raw_len > 65536u) raw_len = 0u;
                uint32_t zfill = (img->tls_zero_fill <= 65536u) ? img->tls_zero_fill : 0u;
                s->static_tls[tslot].start_va = img->tls_start_va;
                s->static_tls[tslot].raw_len = raw_len;
                s->static_tls[tslot].total_len = raw_len + zfill;
                zc_wr32(s->arena.base, img->tls_index_va, tslot);
                for (uint32_t ti = 0; ti < ZC_MAX_NATIVE_THREADS; ++ti) {
                    if (s->threads[ti].in_use && s->threads[ti].teb_va != 0) {
                        init_thread_static_tls_slot(s, s->threads[ti].teb_va, tslot);
                    }
                }
                ZC_LOGI(TAG, "Assigned static TLS slot=%u for %s (raw=%u, zero=%u, idx=0x%08x)",
                        tslot, img->module_name, raw_len, zfill, img->tls_index_va);
            }
            pthread_mutex_unlock(&s->api_mtx);

            if (s->dll_load_hook) {
                s->dll_load_hook(s, img);
            }

            ZC_LOGI(TAG, "LoadLibraryA(\"%s\") -> loaded \"%s\" @ 0x%08x (entry=0x%08x)",
                    name, abs_path, hmod, entry_va);
            if (entry_va != 0) {
                uint32_t dm_args[3] = { hmod, 1u /* DLL_PROCESS_ATTACH */, 0u };
                call_guest_sync(s, c, entry_va, 1, 3, dm_args);
            }
            if (s->dll_post_init_hook) {
                s->dll_post_init_hook(s, img);
            }
            return hmod;
        }
    }

    s->threads[c->thread_idx].last_error = 126u;
    return 0;
}

static const char *module_handle_to_dll(uint32_t h) {
    switch (h) {
        case 0x77E60000u: return "KERNEL32.DLL";
        case 0x77D40000u: return "USER32.DLL";
        case 0x77F10000u: return "GDI32.DLL";
        case 0x76B40000u: return "WINMM.DLL";
        case 0x77DD0000u: return "ADVAPI32.DLL";
        case 0x73760000u: return "DDRAW.DLL";
        case 0x73F10000u: return "DSOUND.DLL";
        case 0x11000000u: return "BASS.DLL";
        case 0x12000000u: return "ZUMARES.DLL";
        case 0x77C00000u: return "VERSION.DLL";
        case 0x774E0000u: return "OLE32.DLL";
        case 0x77120000u: return "OLEAUT32.DLL";
        case 0x7C9C0000u: return "SHELL32.DLL";
        case 0x71AB0000u: return "WSOCK32.DLL";
        case 0x773D0000u: return "COMCTL32.DLL";
        case 0x763B0000u: return "COMDLG32.DLL";
        case 0x77C10000u: return "MSVCRT.DLL";
        default: return "DYNAMIC.DLL";
    }
}

static void ensure_msvcrt_globals(ZcWin32Native *s);

static uint32_t sh_GetProcAddress(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char proc[128];
    const char *query = NULL;
    uint16_t ordinal = 0;
    if (a[1] <= 0xFFFFu) {
        ordinal = (uint16_t)a[1];
        query = (const char *)(uintptr_t)a[1];
        snprintf(proc, sizeof(proc), "#%u", a[1]);
    } else {
        n_rd_cstr(s, a[1], proc, sizeof(proc));
        query = proc;
    }

    pthread_mutex_lock(&s->api_mtx);
    for (uint32_t i = 0; i < s->loaded_dll_count; ++i) {
        if (s->loaded_dlls[i].image_base == a[0]) {
            uint32_t exp_va = zc_native_pe_find_export(&s->loaded_dlls[i], query);
            pthread_mutex_unlock(&s->api_mtx);
            return exp_va;
        }
    }
    pthread_mutex_unlock(&s->api_mtx);

    const char *dll = module_handle_to_dll(a[0]);
    if (strcasecmp(dll, "MSVCRT.DLL") == 0) {
        ensure_msvcrt_globals(s);
        if (strcmp(proc, "_iob") == 0) return s->msvcrt_iob_va;
        if (strcmp(proc, "__mb_cur_max") == 0) return s->msvcrt_mbcur_va;
        if (strcmp(proc, "__lc_codepage") == 0) return s->msvcrt_errno_va + 8u;
    }

    const char *lookup_proc = proc;
    if (strcasecmp(dll, "BASS.DLL") == 0 && strcmp(proc, "BASS_ChannelSetPosition") == 0) {
        /* VC80 GetProcAddress resolves BASS 2.0 3-DWORD (handle, QWORD pos) signature */
        lookup_proc = "BASS_ChannelSetPosition_v2";
    }
    uint32_t va = find_implemented_stub(s, dll, lookup_proc, ordinal);
    if (va != 0) return va;

    if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) {
        s->threads[c->thread_idx].last_error = 127u; /* ERROR_PROC_NOT_FOUND */
    }
    ZC_LOGI(TAG, "GetProcAddress(%s, %s) -> NULL (not implemented)", dll, proc);
    return 0;
}

static uint32_t sh_GetModuleHandleExA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[2] || !va_ok(s, a[2], 4)) {
        if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 87u;
        return 0;
    }
    uint32_t flags = a[0];
    uint32_t h = 0;
    if (flags & 0x04u) { /* GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS */
        uint32_t addr = a[1];
        uint32_t mb = s->main_image.image_base ? s->main_image.image_base : 0x00400000u;
        uint32_t ms = s->main_image.image_size ? s->main_image.image_size : 0x00400000u;
        if (addr >= mb && addr < mb + ms) {
            h = mb;
        } else {
            pthread_mutex_lock(&s->api_mtx);
            for (uint32_t i = 0; i < s->loaded_dll_count; ++i) {
                uint32_t db = s->loaded_dlls[i].image_base;
                uint32_t ds = s->loaded_dlls[i].image_size;
                if (addr >= db && addr < db + ds) {
                    h = db;
                    break;
                }
            }
            pthread_mutex_unlock(&s->api_mtx);
            if (!h && addr) h = mb;
        }
    } else if (a[1] == 0) {
        h = s->main_image.image_base ? s->main_image.image_base : 0x00400000u;
    } else {
        char name[128];
        n_rd_cstr(s, a[1], name, sizeof(name));
        h = find_virtual_dll_handle(name);
        if (!h) {
            const char *base = extract_basename_ptr(name);
            if (strcasecmp(base, "zumaerrorreport.dll") == 0 && s->error_reporter_enabled) {
                h = 0x13000000u;
            } else {
                pthread_mutex_lock(&s->api_mtx);
                for (uint32_t i = 0; i < s->loaded_dll_count; ++i) {
                    if (strcasecmp(s->loaded_dlls[i].module_name, base) == 0) {
                        h = s->loaded_dlls[i].image_base;
                        break;
                    }
                }
                pthread_mutex_unlock(&s->api_mtx);
            }
        }
    }
    n_wr32(s, a[2], h);
    if (!h && c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 126u;
    return h ? 1u : 0u;
}

static uint32_t sh_GetModuleHandleExW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[2] || !va_ok(s, a[2], 4)) {
        if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 87u;
        return 0;
    }
    uint32_t flags = a[0];
    if ((flags & 0x04u) || a[1] == 0) {
        return sh_GetModuleHandleExA(s, c, a, r);
    }
    char name[128];
    n_rd_wstr_ascii(s, a[1], name, sizeof(name));
    uint32_t h = find_virtual_dll_handle(name);
    if (!h) {
        const char *base = extract_basename_ptr(name);
        if (strcasecmp(base, "zumaerrorreport.dll") == 0 && s->error_reporter_enabled) {
            h = 0x13000000u;
        } else {
            pthread_mutex_lock(&s->api_mtx);
            for (uint32_t i = 0; i < s->loaded_dll_count; ++i) {
                if (strcasecmp(s->loaded_dlls[i].module_name, base) == 0) {
                    h = s->loaded_dlls[i].image_base;
                    break;
                }
            }
            pthread_mutex_unlock(&s->api_mtx);
        }
    }
    n_wr32(s, a[2], h);
    if (!h && c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 126u;
    return h ? 1u : 0u;
}

static uint32_t sh_GetModuleFileNameA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    const char *path = "C:\\Games\\Zuma\\Zuma.exe";
    uint32_t buf = a[1], nsize = a[2];
    if (!buf || nsize == 0) return 0;
    size_t len = strlen(path);
    size_t copy = (len + 1u <= nsize) ? (len + 1u) : nsize;
    n_wr_bytes(s, buf, path, copy);
    if (copy == nsize) { uint8_t z = 0; n_wr_bytes(s, buf + nsize - 1u, &z, 1); }
    return (uint32_t)(copy > 0 ? copy - 1u : 0);
}

static uint32_t sh_GetModuleFileNameW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    const char *path = "C:\\Games\\Zuma\\Zuma.exe";
    uint32_t buf = a[1], nsize = a[2];
    if (!buf || nsize == 0) return 0;
    size_t len = strlen(path);
    size_t count = (len < (size_t)(nsize - 1u)) ? len : (size_t)(nsize - 1u);
    for (size_t i = 0; i < count; ++i) {
        n_wr16(s, buf + (uint32_t)i * 2u, (uint16_t)(uint8_t)path[i]);
    }
    n_wr16(s, buf + (uint32_t)count * 2u, 0u);
    return (uint32_t)count;
}

static uint32_t sh_GetCommandLineA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; return s->cmdline_va;
}

static uint32_t sh_GetCommandLineW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; return s->cmdline_wide_va;
}

static uint32_t sh_EncodePointer(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return a[0] ^ 0x5A434550u;
}
static uint32_t sh_DecodePointer(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return a[0] ^ 0x5A434550u;
}

static uint32_t sh_GetStartupInfoA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0] || !va_ok(s, a[0], 68u)) return 0;
    memset(arena_ptr(s, a[0]), 0, 68u);
    n_wr32(s, a[0], 68u);
    n_wr32(s, a[0] + 48u, 1u);
    return 0;
}

static uint32_t sh_GetEnvironmentStrings(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; return s->env_ansi_va;
}
static uint32_t sh_GetEnvironmentStringsW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; return s->env_wide_va;
}

static uint32_t sh_HeapCreate(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; return alloc_handle(s, ZC_NHK_HEAP, NULL, "heap", 0, 0);
}
static uint32_t sh_GetProcessHeap(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 0x10000001u;
}
static uint32_t sh_HeapAlloc(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t flags = a[1], sz = a[2] ? a[2] : 1u;
    uint32_t va = zc_win32_native_guest_alloc(s, sz);
    if (va && (flags & 0x08u) && va_ok(s, va, sz)) {
        memset(arena_ptr(s, va), 0, sz);
    }
    return va;
}
static uint32_t sh_HeapSize(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[2] >= ZC_GUEST_HEAP_BASE + 16u && n_rd32(s, a[2] - 12u) == 0x5A434850u) {
        return n_rd32(s, a[2] - 16u);
    }
    return 0;
}
static uint32_t sh_HeapReAlloc(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t old_ptr = a[2], new_sz = a[3] ? a[3] : 1u;
    if (!old_ptr) return zc_win32_native_guest_alloc(s, new_sz);
    uint32_t old_sz = sh_HeapSize(s, c, a, r);
    if (old_sz >= new_sz) return old_ptr;
    uint32_t nv = zc_win32_native_guest_alloc(s, new_sz);
    if (!nv) return 0;
    if (a[1] & 0x08u) memset(arena_ptr(s, nv), 0, new_sz);
    uint32_t cp = old_sz ? (old_sz < new_sz ? old_sz : new_sz) : (new_sz < 4096u ? new_sz : 4096u);
    if (va_ok(s, old_ptr, cp)) memcpy(arena_ptr(s, nv), arena_ptr(s, old_ptr), cp);
    zc_win32_native_guest_free(s, old_ptr);
    return nv;
}
static uint32_t sh_VirtualAlloc(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t sz = a[1] ? a[1] : 4096u;
    uint32_t va = zc_win32_native_guest_alloc(s, (sz + 0xFFFu) & ~0xFFFu);
    if (va && va_ok(s, va, sz)) memset(arena_ptr(s, va), 0, sz);
    return va;
}
static uint32_t sh_HeapFree(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[2]) zc_win32_native_guest_free(s, a[2]);
    return 1u;
}
static uint32_t sh_VirtualFree(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] && (a[2] & 0x8000u)) zc_win32_native_guest_free(s, a[0]);
    return 1u;
}
static uint32_t sh_GlobalFree(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0]) zc_win32_native_guest_free(s, a[0]);
    return 0u;
}
static uint32_t sh_GlobalAlloc(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    uint32_t ha[3] = {0x10000001u, (a[0] & 0x40u) ? 0x08u : 0u, a[1]};
    return sh_HeapAlloc(s, c, ha, r);
}
static uint32_t sh_GlobalLock(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return a[0];
}
static uint32_t sh_GetStdHandle(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r;
    if (a[0] == 0xFFFFFFF6u) return 0x101u;
    if (a[0] == 0xFFFFFFF5u) return 0x102u;
    if (a[0] == 0xFFFFFFF4u) return 0x103u;
    return 0x104u;
}
static uint32_t sh_GetFileType(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 2u;
}
static uint32_t sh_TlsAlloc(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    uint32_t slot = s->next_tls_slot < 63u ? s->next_tls_slot++ : 63u;
    pthread_mutex_unlock(&s->api_mtx);
    return slot;
}
static uint32_t sh_TlsGetValue(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[0] >= 64u || c->thread_idx >= ZC_MAX_NATIVE_THREADS) return 0;
    return s->threads[c->thread_idx].tls_values[a[0]];
}
static uint32_t sh_TlsSetValue(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[0] >= 64u || c->thread_idx >= ZC_MAX_NATIVE_THREADS) return 0;
    s->threads[c->thread_idx].tls_values[a[0]] = a[1];
    return 1u;
}
static uint32_t sh_GetLastError(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)a; (void)r; return s->threads[c->thread_idx].last_error;
}
static uint32_t sh_SetLastError(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r; s->threads[c->thread_idx].last_error = a[0]; return 0;
}

static uint32_t sh_InterlockedIncrement(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 4)) return 0;
    uint32_t *p = (uint32_t *)arena_ptr(s, a[0]);
    return __atomic_add_fetch(p, 1u, __ATOMIC_SEQ_CST);
}
static uint32_t sh_InterlockedDecrement(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 4)) return 0;
    uint32_t *p = (uint32_t *)arena_ptr(s, a[0]);
    return __atomic_sub_fetch(p, 1u, __ATOMIC_SEQ_CST);
}
static uint32_t sh_InterlockedExchange(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 4)) return 0;
    uint32_t *p = (uint32_t *)arena_ptr(s, a[0]);
    return __atomic_exchange_n(p, a[1], __ATOMIC_SEQ_CST);
}
static uint32_t sh_InterlockedCompareExchange(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 4)) return 0;
    uint32_t *p = (uint32_t *)arena_ptr(s, a[0]);
    uint32_t expected = a[2];
    __atomic_compare_exchange_n(p, &expected, a[1], 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}
static uint32_t sh_InterlockedExchangeAdd(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 4)) return 0;
    uint32_t *p = (uint32_t *)arena_ptr(s, a[0]);
    return __atomic_fetch_add(p, a[1], __ATOMIC_SEQ_CST);
}
static uint32_t sh_InitializeSListHead(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] && va_ok(s, a[0], 8)) memset(arena_ptr(s, a[0]), 0, 8);
    return 0;
}

/* ---- Recursive Real CRITICAL_SECTION Table (O(1) lock-free probe cache) ---- */
static pthread_mutex_t *find_or_create_cs(ZcWin32Native *s, uint32_t guest_va) {
    if (!guest_va) return NULL;
    uint32_t h = ((guest_va >> 3) ^ (guest_va >> 13)) & 1023u;
    for (uint32_t probe = 0; probe < 4u; ++probe) {
        uint32_t slot = (h + probe) & 1023u;
        uint32_t cached_va = __atomic_load_n(&s->cs_hash_va[slot], __ATOMIC_ACQUIRE);
        if (cached_va == guest_va) {
            uint32_t idx = __atomic_load_n(&s->cs_hash_idx[slot], __ATOMIC_RELAXED);
            if (idx < ZC_MAX_NATIVE_CS && s->cs_entries[idx].in_use &&
                s->cs_entries[idx].guest_va == guest_va) {
                return &s->cs_entries[idx].mtx;
            }
        } else if (cached_va == 0u) {
            break;
        }
    }

    pthread_mutex_lock(&s->cs_tbl_mtx);
    uint32_t found_idx = ZC_MAX_NATIVE_CS;
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_CS; ++i) {
        if (s->cs_entries[i].in_use && s->cs_entries[i].guest_va == guest_va) {
            found_idx = i;
            break;
        }
    }
    if (found_idx == ZC_MAX_NATIVE_CS) {
        for (uint32_t i = 0; i < ZC_MAX_NATIVE_CS; ++i) {
            if (!s->cs_entries[i].in_use) {
                s->cs_entries[i].in_use = 1;
                s->cs_entries[i].guest_va = guest_va;
                pthread_mutexattr_t attr;
                pthread_mutexattr_init(&attr);
                pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
                pthread_mutex_init(&s->cs_entries[i].mtx, &attr);
                pthread_mutexattr_destroy(&attr);
                found_idx = i;
                break;
            }
        }
    }
    if (found_idx < ZC_MAX_NATIVE_CS) {
        for (uint32_t probe = 0; probe < 4u; ++probe) {
            uint32_t slot = (h + probe) & 1023u;
            uint32_t cur = __atomic_load_n(&s->cs_hash_va[slot], __ATOMIC_RELAXED);
            if (cur == 0u || cur == guest_va) {
                __atomic_store_n(&s->cs_hash_idx[slot], found_idx, __ATOMIC_RELAXED);
                __atomic_store_n(&s->cs_hash_va[slot], guest_va, __ATOMIC_RELEASE);
                break;
            }
        }
        pthread_mutex_unlock(&s->cs_tbl_mtx);
        return &s->cs_entries[found_idx].mtx;
    }
    pthread_mutex_unlock(&s->cs_tbl_mtx);
    return NULL;
}

static uint32_t sh_InitializeCriticalSection(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    (void)find_or_create_cs(s, a[0]);
    return 1u;
}
static uint32_t sh_EnterCriticalSection(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (s->shutting_down || (c && c->stop_flag)) return 0u;
    pthread_mutex_t *m = find_or_create_cs(s, a[0]);
    if (!m) return 0u;
    int spin = 0;
    while (pthread_mutex_trylock(m) != 0) {
        if (s->shutting_down || (c && c->stop_flag)) return 0u;
        if (spin < 8) {
            spin++;
            sched_yield();
        } else {
            usleep(100u);
        }
    }
    return 0u;
}
static uint32_t sh_TryEnterCriticalSection(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_t *m = find_or_create_cs(s, a[0]);
    if (!m) return 1u;
    return (pthread_mutex_trylock(m) == 0) ? 1u : 0u;
}
static uint32_t sh_LeaveCriticalSection(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_t *m = find_or_create_cs(s, a[0]);
    if (m) pthread_mutex_unlock(m);
    return 0u;
}
static uint32_t sh_DeleteCriticalSection(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->cs_tbl_mtx);
    uint32_t h = ((a[0] >> 3) ^ (a[0] >> 13)) & 1023u;
    for (uint32_t probe = 0; probe < 4u; ++probe) {
        uint32_t slot = (h + probe) & 1023u;
        if (__atomic_load_n(&s->cs_hash_va[slot], __ATOMIC_RELAXED) == a[0]) {
            __atomic_store_n(&s->cs_hash_va[slot], 0u, __ATOMIC_RELEASE);
        }
    }
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_CS; ++i) {
        if (s->cs_entries[i].in_use && s->cs_entries[i].guest_va == a[0]) {
            pthread_mutex_destroy(&s->cs_entries[i].mtx);
            s->cs_entries[i].in_use = 0;
            s->cs_entries[i].guest_va = 0;
            break;
        }
    }
    pthread_mutex_unlock(&s->cs_tbl_mtx);
    return 0u;
}

/* ---- Locale / Codepage / Timing ---- */
static uint32_t sh_GetACP(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 1252u;
}
static uint32_t sh_GetOEMCP(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 437u;
}
static uint32_t sh_GetCPInfo(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[1]) return 0;
    uint8_t info[20] = {0};
    info[0] = 1; info[4] = '?';
    n_wr_bytes(s, a[1], info, sizeof(info));
    return 1u;
}
static uint32_t sh_GetStringTypeW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t info_type = a[0], src = a[1], cnt = a[2], dst = a[3];
    if (!src || !dst || cnt == 0u) return 0u;
    if ((int32_t)cnt < 0) {
        uint32_t actual = 0u;
        while (actual < 65535u && n_rd16(s, src + actual * 2u) != 0u) actual++;
        cnt = actual + 1u;
    }
    if (cnt > 65536u) return 0u;
    for (uint32_t i = 0; i < cnt; ++i) {
        uint16_t t = 0u;
        if (info_type == 1u) {
            uint16_t wc = n_rd16(s, src + i * 2u);
            if (wc < 128u) {
                int ch = (int)wc;
                if (isupper(ch)) t |= 0x0001u;
                if (islower(ch)) t |= 0x0002u;
                if (isdigit(ch)) t |= 0x0004u;
                if (isspace(ch)) t |= 0x0008u;
                if (ispunct(ch)) t |= 0x0010u;
                if (iscntrl(ch)) t |= 0x0020u;
                if (ch == ' ' || ch == '\t') t |= 0x0040u;
                if (isxdigit(ch)) t |= 0x0080u;
                if (isalpha(ch)) t |= 0x0100u;
            }
        }
        n_wr16(s, dst + i * 2u, t);
    }
    return 1u;
}
static uint32_t sh_GetStringTypeA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t info_type = a[1], src = a[2], cnt = a[3], dst = a[4];
    if (!src || !dst || cnt == 0u) return 0u;
    if ((int32_t)cnt < 0) {
        uint32_t actual = 0u;
        while (actual < 65535u && va_ok(s, src + actual, 1) && zc_rd8(s->arena.base, src + actual) != 0u) actual++;
        cnt = actual + 1u;
    }
    if (cnt > 65536u) return 0u;
    for (uint32_t i = 0; i < cnt; ++i) {
        uint16_t t = 0u;
        if (info_type == 1u) {
            int ch = (int)(uint8_t)(va_ok(s, src + i, 1) ? zc_rd8(s->arena.base, src + i) : 0);
            if (ch < 128) {
                if (isupper(ch)) t |= 0x0001u;
                if (islower(ch)) t |= 0x0002u;
                if (isdigit(ch)) t |= 0x0004u;
                if (isspace(ch)) t |= 0x0008u;
                if (ispunct(ch)) t |= 0x0010u;
                if (iscntrl(ch)) t |= 0x0020u;
                if (ch == ' ' || ch == '\t') t |= 0x0040u;
                if (isxdigit(ch)) t |= 0x0080u;
                if (isalpha(ch)) t |= 0x0100u;
            }
        }
        n_wr16(s, dst + i * 2u, t);
    }
    return 1u;
}
static uint32_t sh_MultiByteToWideChar(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t src = a[2], slen = a[3], dst = a[4], dlen = a[5];
    if (!src) return 0;
    uint32_t actual = 0;
    if ((int32_t)slen < 0) {
        while (actual < 65535u && va_ok(s, src + actual, 1) && zc_rd8(s->arena.base, src + actual) != 0) actual++;
        actual++;
    } else actual = slen;
    if (dlen == 0 || !dst) return actual;
    uint32_t wr = actual < dlen ? actual : dlen;
    for (uint32_t i = 0; i < wr; ++i) {
        uint8_t ch = va_ok(s, src + i, 1) ? zc_rd8(s->arena.base, src + i) : 0;
        n_wr16(s, dst + i * 2u, (uint16_t)ch);
    }
    return wr;
}
static uint32_t sh_WideCharToMultiByte(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t src = a[2], slen = a[3], dst = a[4], dlen = a[5];
    if (!src) return 0;
    uint32_t actual = 0;
    if ((int32_t)slen < 0) {
        while (actual < 65535u && n_rd16(s, src + actual * 2u) != 0) actual++;
        actual++;
    } else actual = slen;
    if (dlen == 0 || !dst) return actual;
    uint32_t wr = actual < dlen ? actual : dlen;
    for (uint32_t i = 0; i < wr; ++i) {
        uint16_t wc = n_rd16(s, src + i * 2u);
        uint8_t ch = (wc < 256u) ? (uint8_t)wc : '?';
        n_wr_bytes(s, dst + i, &ch, 1);
    }
    return wr;
}
static uint32_t sh_LCMapStringW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t flags = a[1], src = a[2], slen = a[3], dst = a[4], dlen = a[5];
    if (!src) return 0u;
    uint32_t actual = 0u;
    if ((int32_t)slen < 0) {
        while (actual < 65535u && n_rd16(s, src + actual * 2u) != 0u) actual++;
        actual++;
    } else {
        actual = slen;
    }
    if ((flags & 0x00000400u) != 0u) { /* LCMAP_SORTKEY */
        uint32_t nonnul = 0u;
        while (nonnul < actual && n_rd16(s, src + nonnul * 2u) != 0u) nonnul++;
        uint32_t sk_len = nonnul + 1u;
        if (dlen == 0u) return sk_len;
        if (!dst || dlen < sk_len) {
            if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 122u;
            return 0u;
        }
        for (uint32_t i = 0u; i < nonnul; ++i) {
            uint16_t wc = n_rd16(s, src + i * 2u);
            uint8_t b = (wc < 128u)
                ? (uint8_t)((flags & 1u) ? tolower((int)wc) : (int)wc)
                : (uint8_t)(wc & 0xFFu);
            if (b == 0u) b = 1u;
            n_wr_bytes(s, dst + i, &b, 1u);
        }
        uint8_t nul = 0u;
        n_wr_bytes(s, dst + nonnul, &nul, 1u);
        if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 0u;
        return sk_len;
    }
    if (dlen == 0u) return actual;
    if (!dst || dlen < actual) {
        if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 122u;
        return 0u;
    }
    for (uint32_t i = 0u; i < actual; ++i) {
        uint16_t wc = n_rd16(s, src + i * 2u);
        if (wc < 128u) {
            if (flags & 0x200u) wc = (uint16_t)toupper((int)wc);
            else if (flags & 0x101u) wc = (uint16_t)tolower((int)wc);
        }
        n_wr16(s, dst + i * 2u, wc);
    }
    if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 0u;
    return actual;
}
static uint32_t sh_LCMapStringA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t flags = a[1], src = a[2], slen = a[3], dst = a[4], dlen = a[5];
    if (!src) return 0u;
    uint32_t actual = 0u;
    if ((int32_t)slen < 0) {
        while (actual < 65535u && zc_rd8(s->arena.base, src + actual) != 0u) actual++;
        actual++;
    } else {
        actual = slen;
    }
    if ((flags & 0x00000400u) != 0u) { /* LCMAP_SORTKEY */
        uint32_t nonnul = 0u;
        while (nonnul < actual && va_ok(s, src + nonnul, 1u) && zc_rd8(s->arena.base, src + nonnul) != 0u) nonnul++;
        uint32_t sk_len = nonnul + 1u;
        if (dlen == 0u) return sk_len;
        if (!dst || dlen < sk_len) {
            if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 122u;
            return 0u;
        }
        for (uint32_t i = 0u; i < nonnul; ++i) {
            uint8_t b = va_ok(s, src + i, 1u) ? zc_rd8(s->arena.base, src + i) : 1u;
            if (b < 128u && (flags & 1u)) b = (uint8_t)tolower((int)b);
            if (b == 0u) b = 1u;
            n_wr_bytes(s, dst + i, &b, 1u);
        }
        uint8_t nul = 0u;
        n_wr_bytes(s, dst + nonnul, &nul, 1u);
        if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 0u;
        return sk_len;
    }
    if (dlen == 0u) return actual;
    if (!dst || dlen < actual) {
        if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 122u;
        return 0u;
    }
    for (uint32_t i = 0u; i < actual; ++i) {
        uint8_t ch = va_ok(s, src + i, 1u) ? zc_rd8(s->arena.base, src + i) : 0u;
        if (ch < 128u) {
            if (flags & 0x200u) ch = (uint8_t)toupper((int)ch);
            else if (flags & 0x101u) ch = (uint8_t)tolower((int)ch);
        }
        n_wr_bytes(s, dst + i, &ch, 1u);
    }
    if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 0u;
    return actual;
}
static uint32_t sh_CompareStringA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t flags = a[1], s1 = a[2], c1 = a[3], s2 = a[4], c2 = a[5];
    if (!s1 || !s2) return 0u;
    uint32_t len1 = 0u, len2 = 0u;
    if ((int32_t)c1 < 0) {
        while (len1 < 65535u && va_ok(s, s1 + len1, 1u) && zc_rd8(s->arena.base, s1 + len1) != 0u) len1++;
    } else {
        len1 = c1;
    }
    if ((int32_t)c2 < 0) {
        while (len2 < 65535u && va_ok(s, s2 + len2, 1u) && zc_rd8(s->arena.base, s2 + len2) != 0u) len2++;
    } else {
        len2 = c2;
    }
    uint32_t minlen = (len1 < len2) ? len1 : len2;
    for (uint32_t i = 0u; i < minlen; ++i) {
        uint8_t ch1 = va_ok(s, s1 + i, 1u) ? zc_rd8(s->arena.base, s1 + i) : 0u;
        uint8_t ch2 = va_ok(s, s2 + i, 1u) ? zc_rd8(s->arena.base, s2 + i) : 0u;
        if ((flags & 1u) != 0u) {
            if (ch1 < 128u) ch1 = (uint8_t)tolower((int)ch1);
            if (ch2 < 128u) ch2 = (uint8_t)tolower((int)ch2);
        }
        if (ch1 < ch2) return 1u;
        if (ch1 > ch2) return 3u;
    }
    if (len1 < len2) return 1u;
    if (len1 > len2) return 3u;
    return 2u;
}
static uint32_t sh_CompareStringW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t flags = a[1], s1 = a[2], c1 = a[3], s2 = a[4], c2 = a[5];
    if (!s1 || !s2) return 0u;
    uint32_t len1 = 0u, len2 = 0u;
    if ((int32_t)c1 < 0) {
        while (len1 < 65535u && n_rd16(s, s1 + len1 * 2u) != 0u) len1++;
    } else {
        len1 = c1;
    }
    if ((int32_t)c2 < 0) {
        while (len2 < 65535u && n_rd16(s, s2 + len2 * 2u) != 0u) len2++;
    } else {
        len2 = c2;
    }
    uint32_t minlen = (len1 < len2) ? len1 : len2;
    for (uint32_t i = 0u; i < minlen; ++i) {
        uint16_t ch1 = n_rd16(s, s1 + i * 2u);
        uint16_t ch2 = n_rd16(s, s2 + i * 2u);
        if ((flags & 1u) != 0u) {
            if (ch1 < 128u) ch1 = (uint16_t)tolower((int)ch1);
            if (ch2 < 128u) ch2 = (uint16_t)tolower((int)ch2);
        }
        if (ch1 < ch2) return 1u;
        if (ch1 > ch2) return 3u;
    }
    if (len1 < len2) return 1u;
    if (len1 > len2) return 3u;
    return 2u;
}
static const char *win32_en_us_locale_str(uint32_t lctype) {
    switch (lctype) {
        case 0x0001u: return "0409"; /* LOCALE_ILANGUAGE */
        case 0x0002u: return "English (United States)"; /* LOCALE_SLANGUAGE */
        case 0x0003u: return "ENU"; /* LOCALE_SABBREVLANGNAME */
        case 0x0004u: return "English"; /* LOCALE_SNATIVELANGNAME */
        case 0x0005u: return "1"; /* LOCALE_ICOUNTRY */
        case 0x0006u: return "United States"; /* LOCALE_SCOUNTRY */
        case 0x0007u: return "USA"; /* LOCALE_SABBREVCTRYNAME */
        case 0x0008u: return "United States"; /* LOCALE_SNATIVECTRYNAME */
        case 0x0009u: return "0409"; /* LOCALE_IDEFAULTLANGUAGE */
        case 0x000Au: return "1"; /* LOCALE_IDEFAULTCOUNTRY */
        case 0x000Bu: return "437"; /* LOCALE_IDEFAULTCODEPAGE */
        case 0x000Cu: return ","; /* LOCALE_SLIST */
        case 0x000Du: return "1"; /* LOCALE_IMEASURE */
        case 0x000Eu: return "."; /* LOCALE_SDECIMAL */
        case 0x000Fu: return ","; /* LOCALE_STHOUSAND */
        case 0x0010u: return "3;0"; /* LOCALE_SGROUPING */
        case 0x0011u: return "2"; /* LOCALE_IDIGITS */
        case 0x0012u: return "1"; /* LOCALE_ILZERO */
        case 0x0013u: return "0123456789"; /* LOCALE_SNATIVEDIGITS */
        case 0x0014u: return "$"; /* LOCALE_SCURRENCY */
        case 0x0015u: return "USD"; /* LOCALE_SINTLSYMBOL */
        case 0x0016u: return "."; /* LOCALE_SMONDECIMALSEP */
        case 0x0017u: return ","; /* LOCALE_SMONTHOUSANDSEP */
        case 0x0018u: return "3;0"; /* LOCALE_SMONGROUPING */
        case 0x0019u: return "2"; /* LOCALE_ICURRDIGITS */
        case 0x001Au: return "2"; /* LOCALE_IINTLCURRDIGITS */
        case 0x001Bu: return "0"; /* LOCALE_ICURRENCY */
        case 0x001Cu: return "0"; /* LOCALE_INEGCURR */
        case 0x001Du: return "/"; /* LOCALE_SDATE */
        case 0x001Eu: return ":"; /* LOCALE_STIME */
        case 0x001Fu: return "M/d/yyyy"; /* LOCALE_SSHORTDATE */
        case 0x0020u: return "dddd, MMMM dd, yyyy"; /* LOCALE_SLONGDATE */
        case 0x0021u: return "0"; /* LOCALE_IDATE */
        case 0x0022u: return "0"; /* LOCALE_ILDATE */
        case 0x0023u: return "0"; /* LOCALE_ITIME */
        case 0x0024u: return "1"; /* LOCALE_ICENTURY */
        case 0x0025u: return "0"; /* LOCALE_ITLZERO */
        case 0x0026u: return "0"; /* LOCALE_IDAYLZERO */
        case 0x0027u: return "0"; /* LOCALE_IMONLZERO */
        case 0x0028u: return "AM"; /* LOCALE_S1159 */
        case 0x0029u: return "PM"; /* LOCALE_S2359 */
        case 0x002Au: return "Monday"; /* LOCALE_SDAYNAME1 */
        case 0x002Bu: return "Tuesday";
        case 0x002Cu: return "Wednesday";
        case 0x002Du: return "Thursday";
        case 0x002Eu: return "Friday";
        case 0x002Fu: return "Saturday";
        case 0x0030u: return "Sunday";
        case 0x0031u: return "Mon"; /* LOCALE_SABBREVDAYNAME1 */
        case 0x0032u: return "Tue";
        case 0x0033u: return "Wed";
        case 0x0034u: return "Thu";
        case 0x0035u: return "Fri";
        case 0x0036u: return "Sat";
        case 0x0037u: return "Sun";
        case 0x0038u: return "January"; /* LOCALE_SMONTHNAME1 */
        case 0x0039u: return "February";
        case 0x003Au: return "March";
        case 0x003Bu: return "April";
        case 0x003Cu: return "May";
        case 0x003Du: return "June";
        case 0x003Eu: return "July";
        case 0x003Fu: return "August";
        case 0x0040u: return "September";
        case 0x0041u: return "October";
        case 0x0042u: return "November";
        case 0x0043u: return "December";
        case 0x0044u: return "Jan"; /* LOCALE_SABBREVMONTHNAME1 */
        case 0x0045u: return "Feb";
        case 0x0046u: return "Mar";
        case 0x0047u: return "Apr";
        case 0x0048u: return "May";
        case 0x0049u: return "Jun";
        case 0x004Au: return "Jul";
        case 0x004Bu: return "Aug";
        case 0x004Cu: return "Sep";
        case 0x004Du: return "Oct";
        case 0x004Eu: return "Nov";
        case 0x004Fu: return "Dec";
        case 0x0050u: return ""; /* LOCALE_SPOSITIVESIGN */
        case 0x0051u: return "-"; /* LOCALE_SNEGATIVESIGN */
        case 0x0052u: return "3"; /* LOCALE_IPOSSIGNPOSN */
        case 0x0053u: return "0"; /* LOCALE_INEGSIGNPOSN */
        case 0x0054u: return "1"; /* LOCALE_IPOSSYMPRECEDES */
        case 0x0055u: return "0"; /* LOCALE_IPOSSEPBYSPACE */
        case 0x0056u: return "1"; /* LOCALE_INEGSYMPRECEDES */
        case 0x0057u: return "0"; /* LOCALE_INEGSEPBYSPACE */
        case 0x0059u: return "en"; /* LOCALE_SISO639LANGNAME */
        case 0x005Au: return "US"; /* LOCALE_SISO3166CTRYNAME */
        case 0x005Cu: return "en-US"; /* LOCALE_SNAME */
        case 0x1001u: return "English"; /* LOCALE_SENGLANGUAGE */
        case 0x1002u: return "United States"; /* LOCALE_SENGCOUNTRY */
        case 0x1003u: return "h:mm:ss tt"; /* LOCALE_STIMEFORMAT */
        case 0x1004u: return "1252"; /* LOCALE_IDEFAULTANSICODEPAGE */
        case 0x1005u: return "0"; /* LOCALE_ITIMEMARKPOSN */
        case 0x1006u: return "MMMM, yyyy"; /* LOCALE_SYEARMONTH */
        case 0x1009u: return "1"; /* LOCALE_ICALENDARTYPE */
        case 0x100Au: return "1"; /* LOCALE_IPAPERSIZE */
        case 0x100Bu: return "0"; /* LOCALE_IOPTIONALCALENDAR */
        case 0x100Cu: return "6"; /* LOCALE_IFIRSTDAYOFWEEK */
        case 0x100Du: return "0"; /* LOCALE_IFIRSTWEEKOFYEAR */
        case 0x100Eu: return ""; /* LOCALE_SMONTHNAME13 */
        case 0x100Fu: return ""; /* LOCALE_SABBREVMONTHNAME13 */
        case 0x1010u: return "1"; /* LOCALE_INEGNUMBER */
        case 0x1011u: return "10000"; /* LOCALE_IDEFAULTMACCODEPAGE */
        case 0x1012u: return "37"; /* LOCALE_IDEFAULTEBCDICCODEPAGE */
        case 0x1014u: return "1"; /* LOCALE_IDIGITSUBSTITUTION */
        default:      return "0";
    }
}
static uint32_t sh_GetUserDefaultLCID(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 0x0409u;
}
static uint32_t sh_ConvertDefaultLocale(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r;
    uint32_t lcid = a[0];
    return (lcid == 0u || lcid == 0x0400u || lcid == 0x0800u) ? 0x0409u : lcid;
}
static uint32_t sh_EnumSystemLocalesA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t cb = a[0];
    if (!cb) return 0u;
    if (!s->nls_enum_str_va) {
        s->nls_enum_str_va = zc_win32_native_guest_alloc(s, 16u);
    }
    if (!s->nls_enum_str_va) return 0u;
    n_wr_bytes(s, s->nls_enum_str_va, "00000409", 9u);
    call_guest_sync(s, c, cb, 1, 1, &s->nls_enum_str_va);
    return 1u;
}
static uint32_t sh_GetLocaleInfoA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t raw_type = a[1];
    uint32_t lctype = raw_type & 0x0FFFFFFFu;
    const char *val = win32_en_us_locale_str(lctype);
    if ((raw_type & 0x20000000u) != 0u) { /* LOCALE_RETURN_NUMBER */
        if (a[3] == 0u) return 4u;
        if (!a[2] || a[3] < 4u) {
            if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 122u;
            return 0u;
        }
        n_wr32(s, a[2], (uint32_t)atoi(val));
        if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 0u;
        return 4u;
    }
    size_t len = strlen(val) + 1u;
    if (a[3] == 0u) return (uint32_t)len;
    if (!a[2] || a[3] < len) {
        if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 122u;
        return 0u;
    }
    n_wr_bytes(s, a[2], val, len);
    if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 0u;
    return (uint32_t)len;
}
static uint32_t sh_GetLocaleInfoW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t raw_type = a[1];
    uint32_t lctype = raw_type & 0x0FFFFFFFu;
    const char *val = win32_en_us_locale_str(lctype);
    if ((raw_type & 0x20000000u) != 0u) { /* LOCALE_RETURN_NUMBER */
        if (a[3] == 0u) return 2u;
        if (!a[2] || a[3] < 2u) {
            if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 122u;
            return 0u;
        }
        n_wr32(s, a[2], (uint32_t)atoi(val));
        if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 0u;
        return 2u;
    }
    size_t len = strlen(val) + 1u;
    if (a[3] == 0u) return (uint32_t)len;
    if (!a[2] || a[3] < len) {
        if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 122u;
        return 0u;
    }
    for (size_t i = 0; i < len; ++i) n_wr16(s, a[2] + (uint32_t)(i * 2u), (uint16_t)(uint8_t)val[i]);
    if (c && c->thread_idx < ZC_MAX_NATIVE_THREADS) s->threads[c->thread_idx].last_error = 0u;
    return (uint32_t)len;
}
static uint32_t sh_GetCurrentProcessId(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 1000u;
}
static uint32_t sh_GetCurrentThreadId(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)a; (void)r; return s->threads[c->thread_idx].tid;
}
static uint32_t sh_GetCurrentProcess(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 0xFFFFFFFFu;
}
static uint32_t sh_GetCurrentThread(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 0xFFFFFFFEu;
}
void zc_win32_native_record_crash(ZcWin32Native *s, ZcCpu *c,
                                  const char *title, const char *summary, const char *details);
static uint32_t sh_ExitProcess(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    s->stats.exit_requested = 1;
    s->stats.exit_code = a[0];
    snprintf(s->stats.last_halt_reason, sizeof(s->stats.last_halt_reason),
             "ExitProcess(%u) called", a[0]);
    if (c) c->stop_flag = 1;
    zc_win32_native_signal_stop(s);
    return 0;
}
static uint32_t sh_UnhandledExceptionFilter(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t ep = a[0];
    if (ep && va_ok(s, ep, 8u)) {
        uint32_t er = zc_rd32(s->arena.base, ep);
        uint32_t ctx = zc_rd32(s->arena.base, ep + 4u);
        uint32_t code = (er && va_ok(s, er, 16u)) ? zc_rd32(s->arena.base, er) : 0u;
        uint32_t addr = (er && va_ok(s, er, 16u)) ? zc_rd32(s->arena.base, er + 12u) : 0u;
        uint32_t ctx_ebp = (ctx && va_ok(s, ctx, 0xCCu)) ? zc_rd32(s->arena.base, ctx + 0xB4u) : 0u;
        uint32_t ctx_eip = (ctx && va_ok(s, ctx, 0xCCu)) ? zc_rd32(s->arena.base, ctx + 0xB8u) : 0u;
        uint32_t ctx_esp = (ctx && va_ok(s, ctx, 0xCCu)) ? zc_rd32(s->arena.base, ctx + 0xC4u) : 0u;
        ZC_LOGE(TAG, "UnhandledExceptionFilter(ep=0x%08X, code=0x%08X, addr=0x%08X, ctx_eip=0x%08X, ctx_ebp=0x%08X, ctx_esp=0x%08X)",
                ep, code, addr, ctx_eip, ctx_ebp, ctx_esp);
    } else {
        ZC_LOGE(TAG, "UnhandledExceptionFilter(ep=0x%08X)", ep);
    }
    return 0u;
}
static uint32_t sh_TerminateProcess(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    uint32_t hproc = a[0], code = a[1];
    ZC_LOGE(TAG, "TerminateProcess(hProc=0x%08X, exitCode=0x%08X) ret=0x%08X EBP=0x%08X ESP=0x%08X",
            hproc, code, r, c ? c->ebp : 0u, c ? c->esp : 0u);
    if (c && code != 0u) {
        uint32_t fp = c->ebp;
        for (int i = 0; i < 16; ++i) {
            if (!fp || !va_ok(s, fp, 8u)) break;
            uint32_t next_fp = zc_rd32(s->arena.base, fp);
            uint32_t ret_va = zc_rd32(s->arena.base, fp + 4u);
            ZC_LOGE(TAG, "  EBP[%d] fp=0x%08X ret=0x%08X", i, fp, ret_va);
            if (next_fp <= fp) break;
            fp = next_fp;
        }
        uint32_t sp = c->esp;
        int stk_logged = 0;
        for (uint32_t off = 0u; off < 0x600u && stk_logged < 16; off += 4u) {
            if (!sp || !va_ok(s, sp + off, 4u)) break;
            uint32_t v = zc_rd32(s->arena.base, sp + off);
            if ((v >= 0x00401000u && v <= 0x00670000u) ||
                (v >= 0x10000000u && v <= 0x12000000u) ||
                (v >= 0x60000000u && v <= 0x72000000u)) {
                ZC_LOGE(TAG, "  STK[+0x%03X @ 0x%08X] = 0x%08X", off, sp + off, v);
                stk_logged++;
            }
        }
        char reason_buf[192];
        snprintf(reason_buf, sizeof(reason_buf),
                 "TerminateProcess(hProc=0x%08X, exitCode=0x%08X) @ caller 0x%08x",
                 hproc, code, r);
        zc_win32_native_record_crash(s, c, "Abnormal TerminateProcess", reason_buf,
                                     "Guest called TerminateProcess with non-zero status.");
    }
    s->stats.exit_requested = 1;
    s->stats.exit_code = code;
    snprintf(s->stats.last_halt_reason, sizeof(s->stats.last_halt_reason),
             "TerminateProcess(0x%08X, 0x%08X) called @ 0x%08X", hproc, code, r);
    if (c) c->stop_flag = 1;
    zc_win32_native_signal_stop(s);
    return 1u;
}
static uint32_t sh_GetTickCount(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r;
    return (uint32_t)(zc_time_now_sec() * 1000.0);
}
static uint32_t sh_GetTickCount64(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    uint64_t ms = (uint64_t)(zc_time_now_sec() * 1000.0);
    if (c) c->edx = (uint32_t)(ms >> 32);
    return (uint32_t)(ms & 0xFFFFFFFFu);
}
static uint32_t sh_QueryPerformanceFrequency(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint64_t freq = 1000000ULL;
    if (a[0] && va_ok(s, a[0], 8)) zc_wr64(s->arena.base, a[0], freq);
    return 1u;
}
static uint32_t sh_QueryPerformanceCounter(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint64_t ctr = (uint64_t)(zc_time_now_sec() * 1000000.0);
    if (a[0] && va_ok(s, a[0], 8)) zc_wr64(s->arena.base, a[0], ctr);
    return 1u;
}
static uint32_t sh_Sleep(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t rem = a[0];
    if (s->shutting_down || (c && c->stop_flag)) return 0;
    if (rem == 1u) {
        usleep(1000u);
    } else if (rem > 0) {
        if (rem > 500u) rem = 500u;
        while (rem > 0 && !s->shutting_down && !(c && c->stop_flag)) {
            uint32_t step = (rem > 10u) ? 10u : rem;
            usleep(step * 1000u);
            rem -= step;
        }
    } else {
        usleep(200u);
    }
    return 0;
}

/* ---- Real POSIX Worker Threads + Events ---- */
#if defined(__linux__)
static _Thread_local sigjmp_buf g_worker_fault_jmp;
static _Thread_local volatile sig_atomic_t g_worker_fault_armed = 0;
static _Thread_local volatile sig_atomic_t g_worker_fault_sig = 0;
static _Thread_local volatile uintptr_t g_worker_fault_addr = 0;
static _Thread_local volatile int g_worker_fault_si_code = 0;

int zc_win32_native_try_worker_fault(int sig, uintptr_t addr, int si_code) {
    if (!g_worker_fault_armed) return 0;
    g_worker_fault_armed = 0;
    g_worker_fault_sig = sig;
    g_worker_fault_addr = addr;
    g_worker_fault_si_code = si_code;
    siglongjmp(g_worker_fault_jmp, 1);
    return 1;
}

static struct sigaction g_prev_worker_sa[4];
static const int g_worker_sigs[4] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL };
static pthread_once_t g_worker_sig_once = PTHREAD_ONCE_INIT;

static void worker_fault_sigaction(int sig, siginfo_t *si, void *ucontext) {
    if (zc_win32_native_try_worker_fault(sig, si ? (uintptr_t)si->si_addr : 0u, si ? si->si_code : 0)) {
        return;
    }
    for (int i = 0; i < 4; ++i) {
        if (g_worker_sigs[i] == sig) {
            if ((g_prev_worker_sa[i].sa_flags & SA_SIGINFO) && g_prev_worker_sa[i].sa_sigaction) {
                g_prev_worker_sa[i].sa_sigaction(sig, si, ucontext);
                return;
            }
            if (g_prev_worker_sa[i].sa_handler != SIG_DFL && g_prev_worker_sa[i].sa_handler != SIG_IGN) {
                g_prev_worker_sa[i].sa_handler(sig);
                return;
            }
            break;
        }
    }
    struct sigaction dfl;
    memset(&dfl, 0, sizeof(dfl));
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    sigaction(sig, &dfl, NULL);
    raise(sig);
}

static void install_worker_fault_handlers_once(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = worker_fault_sigaction;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int i = 0; i < 4; ++i) {
        sigaction(g_worker_sigs[i], &sa, &g_prev_worker_sa[i]);
    }
}
#endif
static void *native_worker_thread_proc(void *arg) {
    ZcNativeThreadSlot *ts = (ZcNativeThreadSlot *)arg;
    ZcWin32Native *s = ts->owner;
    ZcCpu *c = &ts->cpu;

    uint32_t teb_va = ts->teb_va;
    zc_wr32(s->arena.base, teb_va + 0x00u, 0xFFFFFFFFu);
    uint32_t stack_top = ts->stack_base + ts->stack_size;
    zc_wr32(s->arena.base, teb_va + 0x04u, stack_top);
    zc_wr32(s->arena.base, teb_va + 0x08u, ts->stack_base);
    zc_wr32(s->arena.base, teb_va + 0x18u, teb_va);
    zc_wr32(s->arena.base, teb_va + 0x20u, 1000u);
    zc_wr32(s->arena.base, teb_va + 0x24u, ts->tid);
    zc_wr32(s->arena.base, teb_va + 0x2Cu, teb_va + 0x200u);
    zc_wr32(s->arena.base, teb_va + 0x30u, ZC_GUEST_PEB_BASE);
    pthread_mutex_lock(&s->api_mtx);
    uint32_t tls_cnt = s->static_tls_count;
    for (uint32_t ti = 0; ti < tls_cnt && ti < ZC_MAX_STATIC_TLS; ++ti) {
        init_thread_static_tls_slot(s, teb_va, ti);
    }
    pthread_mutex_unlock(&s->api_mtx);

    ZC_LOGI(TAG, "Native worker pthread slot=%u tid=%u starting @ 0x%08x",
            ts->slot_idx, ts->tid, ts->start_va);
#if defined(__linux__)
    pthread_once(&g_worker_sig_once, install_worker_fault_handlers_once);
    stack_t w_ss, w_oss;
    memset(&w_ss, 0, sizeof(w_ss));
    memset(&w_oss, 0, sizeof(w_oss));
    void *w_alt = calloc(1, 65536u);
    int w_alt_ok = 0;
    if (w_alt) {
        w_ss.ss_sp = w_alt;
        w_ss.ss_size = 65536u;
        w_ss.ss_flags = 0;
        if (sigaltstack(&w_ss, &w_oss) == 0) w_alt_ok = 1;
    }
    if (sigsetjmp(g_worker_fault_jmp, 1) == 0) {
        g_worker_fault_armed = 1;
        zc_native_exec_until_sentinel(c, ts->start_va, 0);
        g_worker_fault_armed = 0;
    } else {
        g_worker_fault_armed = 0;
        int fsig = (int)g_worker_fault_sig;
        uintptr_t faddr = g_worker_fault_addr;
        int fcode = (int)g_worker_fault_si_code;
        const char *ftitle = "Worker Thread Native Fault";
        if (fsig == SIGSEGV)      ftitle = "Access Violation (SIGSEGV) (0xC0000005)";
        else if (fsig == SIGBUS)  ftitle = "Bus Error (SIGBUS)";
        else if (fsig == SIGFPE)  ftitle = "Arithmetic Exception (SIGFPE)";
        else if (fsig == SIGILL)  ftitle = "Illegal Instruction (SIGILL)";
        char fsummary[256];
        char fdetails[512];
        uintptr_t arena_base = (uintptr_t)s->arena.base;
        if (arena_base && faddr >= arena_base && faddr < arena_base + (uintptr_t)ZC_ARENA_SIZE) {
            uint32_t guest_va = (uint32_t)(faddr - arena_base);
            snprintf(fsummary, sizeof(fsummary),
                     "%s in worker tid=%u accessing unmapped/protected guest VA 0x%08X (EIP=0x%08X).",
                     ftitle, ts->tid, guest_va, c->eip);
            snprintf(fdetails, sizeof(fdetails),
                     "Worker thread slot=%u tid=%u signal=%d (si_code=%d) host_addr=0x%llX inside guest arena -> guest VA 0x%08X (last guest EIP=0x%08X).",
                     ts->slot_idx, ts->tid, fsig, fcode, (unsigned long long)faddr, guest_va, c->eip);
        } else {
            snprintf(fsummary, sizeof(fsummary),
                     "%s in worker tid=%u at host address 0x%llX (last guest EIP=0x%08X).",
                     ftitle, ts->tid, (unsigned long long)faddr, c->eip);
            snprintf(fdetails, sizeof(fdetails),
                     "Worker thread slot=%u tid=%u signal=%d (si_code=%d) host_addr=0x%llX (last guest EIP=0x%08X).",
                     ts->slot_idx, ts->tid, fsig, fcode, (unsigned long long)faddr, c->eip);
        }
        ZC_LOGE(TAG, "%s", fsummary);
        pthread_mutex_lock(&s->api_mtx);
        if (!s->crash_pending) {
            snprintf(s->stats.last_halt_reason, sizeof(s->stats.last_halt_reason), "%s", fsummary);
            zc_win32_native_record_crash(s, c, ftitle, fsummary, fdetails);
        }
        s->stats.exit_requested = 1;
        s->stats.exit_code = (fsig == SIGSEGV) ? 0xC0000005u : (uint32_t)(128 + fsig);
        pthread_mutex_unlock(&s->api_mtx);
        c->stop_flag = 1;
        zc_win32_native_signal_stop(s);
    }
    if (w_alt_ok) {
        stack_t dis;
        memset(&dis, 0, sizeof(dis));
        dis.ss_flags = SS_DISABLE;
        sigaltstack(&dis, NULL);
    }
    free(w_alt);
#else
    zc_native_exec_until_sentinel(c, ts->start_va, 0);
#endif

    pthread_mutex_lock(&ts->mtx);
    ts->finished = 1;
    ts->exit_code = c->eax;
    pthread_cond_broadcast(&ts->cond);
    pthread_mutex_unlock(&ts->mtx);
    ZC_LOGI(TAG, "Native worker pthread slot=%u tid=%u finished (code=%u)",
            ts->slot_idx, ts->tid, ts->exit_code);
    return NULL;
}

static uint32_t spawn_native_thread(ZcWin32Native *s, uint32_t start_va, uint32_t param,
                                    uint32_t creation_flags, uint32_t lp_tid) {
    if (!start_va) return 0;
    pthread_mutex_lock(&s->api_mtx);
    uint32_t slot = 0;
    for (uint32_t i = 1; i < ZC_MAX_NATIVE_THREADS; ++i) {
        if (!s->threads[i].in_use) {
            slot = i;
            break;
        }
    }
    if (slot == 0) {
        for (uint32_t i = 1; i < ZC_MAX_NATIVE_THREADS; ++i) {
            if (s->threads[i].in_use && s->threads[i].finished && s->threads[i].handle_closed) {
                slot = i;
                pthread_t old_pt = s->threads[slot].pt;
                int was_started = s->threads[slot].started;
                s->threads[slot].started = 0;
                pthread_mutex_unlock(&s->api_mtx);
                if (was_started) pthread_join(old_pt, NULL);
                pthread_mutex_destroy(&s->threads[slot].mtx);
                pthread_cond_destroy(&s->threads[slot].cond);
                pthread_mutex_lock(&s->api_mtx);
                break;
            }
        }
    }
    if (slot == 0) {
        pthread_mutex_unlock(&s->api_mtx);
        ZC_LOGW(TAG, "Max native threads reached");
        return 0;
    }

    ZcNativeThreadSlot *ts = &s->threads[slot];
    memset(ts, 0, sizeof(*ts));
    ts->in_use = 1;
    ts->slot_idx = slot;
    ts->tid = 1001u + slot;
    ts->start_va = start_va;
    ts->param = param;
    ts->stack_size = ZC_GUEST_WORKER_STACK_STRIDE;
    ts->stack_base = ZC_GUEST_WORKER_STACK_BASE + (slot - 1u) * ZC_GUEST_WORKER_STACK_STRIDE;
    ts->teb_va     = ZC_GUEST_WORKER_TEB_BASE + slot * 0x1000u;
    ts->owner      = s;
    pthread_mutex_init(&ts->mtx, NULL);
    pthread_cond_init(&ts->cond, NULL);

    zc_arena_commit(&s->arena, ts->stack_base, ts->stack_size);
    zc_arena_commit(&s->arena, ts->teb_va, 0x1000u);

    uint32_t esp = ts->stack_base + ts->stack_size - 0x100u;
    zc_wr32(s->arena.base, esp + 0u, ZC_GUEST_THREAD_EXIT_SENT);
    zc_wr32(s->arena.base, esp + 4u, param);

    memset(&ts->cpu, 0, sizeof(ts->cpu));
    ts->cpu.eip = start_va;
    ts->cpu.esp = esp;
    ts->cpu.ebp = esp;
    ts->cpu.fpu_cw = 0x037Fu;
    ts->cpu.mxcsr  = 0x1F80u;
    ts->cpu.mem    = s->arena.base;
    ts->cpu.arena  = &s->arena;
    ts->cpu.shim   = s;
    ts->cpu.teb_va = ts->teb_va;
    ts->cpu.thread_idx = slot;
    pthread_mutex_unlock(&s->api_mtx);

    ts->handle = alloc_handle(s, ZC_NHK_THREAD, NULL, "thread", slot, ts->tid);
    if (lp_tid) n_wr32(s, lp_tid, ts->tid);

    if ((creation_flags & 0x04u) == 0u) {
        ts->started = 1;
        pthread_create(&ts->pt, NULL, native_worker_thread_proc, ts);
    }
    return ts->handle;
}

static uint32_t sh_CreateThread(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r; return spawn_native_thread(s, a[2], a[3], a[4], a[5]);
}
static uint32_t sh_msvcrt_beginthreadex(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r; return spawn_native_thread(s, a[2], a[3], a[4], a[5]);
}
static uint32_t sh_ResumeThread(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    uint32_t slot = (e && e->kind == ZC_NHK_THREAD) ? e->val : 0;
    pthread_mutex_unlock(&s->api_mtx);
    if (slot > 0 && slot < ZC_MAX_NATIVE_THREADS) {
        ZcNativeThreadSlot *ts = &s->threads[slot];
        if (!ts->started && !ts->finished) {
            ts->started = 1;
            pthread_create(&ts->pt, NULL, native_worker_thread_proc, ts);
            return 1u;
        }
    }
    return 0u;
}
static uint32_t sh_ExitThread(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    if (c->thread_idx > 0) {
        c->eax = a[0];
        c->stop_flag = 1;
        return a[0];
    }
    return sh_ExitProcess(s, c, a, r);
}

static uint32_t sh_CreateEventA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    uint32_t idx = ZC_MAX_NATIVE_EVENTS;
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_EVENTS; ++i) {
        if (!s->event_entries[i].in_use) { idx = i; break; }
    }
    if (idx >= ZC_MAX_NATIVE_EVENTS) {
        pthread_mutex_unlock(&s->api_mtx);
        return 0;
    }
    ZcNativeEventEntry *ev = &s->event_entries[idx];
    ev->in_use = 1;
    ev->manual_reset = a[1] ? 1 : 0;
    ev->signaled = a[2] ? 1 : 0;
    pthread_mutex_init(&ev->mtx, NULL);
    pthread_cond_init(&ev->cond, NULL);
    pthread_mutex_unlock(&s->api_mtx);
    return alloc_handle(s, ZC_NHK_EVENT, NULL, "event", idx, 0);
}

static uint32_t sh_SetEvent(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    uint32_t idx = (e && e->kind == ZC_NHK_EVENT) ? e->val : ZC_MAX_NATIVE_EVENTS;
    pthread_mutex_unlock(&s->api_mtx);
    if (idx >= ZC_MAX_NATIVE_EVENTS || !s->event_entries[idx].in_use) return 0;
    ZcNativeEventEntry *ev = &s->event_entries[idx];
    pthread_mutex_lock(&ev->mtx);
    ev->signaled = 1;
    if (ev->manual_reset) pthread_cond_broadcast(&ev->cond);
    else pthread_cond_signal(&ev->cond);
    pthread_mutex_unlock(&ev->mtx);
    return 1u;
}

static uint32_t sh_ResetEvent(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    uint32_t idx = (e && e->kind == ZC_NHK_EVENT) ? e->val : ZC_MAX_NATIVE_EVENTS;
    pthread_mutex_unlock(&s->api_mtx);
    if (idx >= ZC_MAX_NATIVE_EVENTS || !s->event_entries[idx].in_use) return 0;
    ZcNativeEventEntry *ev = &s->event_entries[idx];
    pthread_mutex_lock(&ev->mtx);
    ev->signaled = 0;
    pthread_mutex_unlock(&ev->mtx);
    return 1u;
}

static void zc_realtime_now(struct timespec *out) {
#if defined(__APPLE__)
    struct timeval tv;
    gettimeofday(&tv, NULL);
    out->tv_sec = tv.tv_sec;
    out->tv_nsec = (long)tv.tv_usec * 1000L;
#else
    clock_gettime(CLOCK_REALTIME, out);
#endif
}

static void compute_abs_deadline_ms(struct timespec *out, uint32_t ms) {
    zc_realtime_now(out);
    out->tv_sec  += ms / 1000u;
    out->tv_nsec += (long)(ms % 1000u) * 1000000L;
    if (out->tv_nsec >= 1000000000L) {
        out->tv_sec++;
        out->tv_nsec -= 1000000000L;
    }
}

static void slice_deadline_50ms(struct timespec *step, const struct timespec *end_ts) {
    compute_abs_deadline_ms(step, 50u);
    if (step->tv_sec > end_ts->tv_sec ||
        (step->tv_sec == end_ts->tv_sec && step->tv_nsec > end_ts->tv_nsec)) {
        *step = *end_ts;
    }
}

static uint32_t sh_WaitForSingleObject(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    ZcNativeHandleKind kind = e ? e->kind : ZC_NHK_NONE;
    uint32_t val = e ? e->val : 0;
    pthread_mutex_unlock(&s->api_mtx);

    if (kind == ZC_NHK_EVENT && val < ZC_MAX_NATIVE_EVENTS) {
        ZcNativeEventEntry *ev = &s->event_entries[val];
        pthread_mutex_lock(&ev->mtx);
        if (!ev->signaled && a[1] == 0u) {
            pthread_mutex_unlock(&ev->mtx);
            return 0x00000102u; /* WAIT_TIMEOUT */
        }
        if (a[1] == 0xFFFFFFFFu) {
            while (!ev->signaled && !s->shutting_down && !c->stop_flag) {
                struct timespec ts;
                compute_abs_deadline_ms(&ts, 50u);
                pthread_cond_timedwait(&ev->cond, &ev->mtx, &ts);
            }
        } else if (!ev->signaled && a[1] > 0u) {
            struct timespec end_ts;
            compute_abs_deadline_ms(&end_ts, a[1]);
            while (!ev->signaled && !s->shutting_down && !c->stop_flag) {
                struct timespec step;
                slice_deadline_50ms(&step, &end_ts);
                int rc = pthread_cond_timedwait(&ev->cond, &ev->mtx, &step);
                if (rc == ETIMEDOUT &&
                    step.tv_sec == end_ts.tv_sec && step.tv_nsec == end_ts.tv_nsec) {
                    break;
                }
            }
        }
        int got = ev->signaled;
        if (got && !ev->manual_reset) ev->signaled = 0;
        pthread_mutex_unlock(&ev->mtx);
        return got ? 0u : 0x00000102u;
    }

    if (kind == ZC_NHK_THREAD && val > 0 && val < ZC_MAX_NATIVE_THREADS) {
        ZcNativeThreadSlot *ts = &s->threads[val];
        pthread_mutex_lock(&ts->mtx);
        if (!ts->finished && a[1] == 0u) {
            pthread_mutex_unlock(&ts->mtx);
            return 0x00000102u;
        }
        if (a[1] == 0xFFFFFFFFu) {
            while (!ts->finished && !s->shutting_down && !c->stop_flag) {
                struct timespec dts;
                compute_abs_deadline_ms(&dts, 50u);
                pthread_cond_timedwait(&ts->cond, &ts->mtx, &dts);
            }
        } else if (!ts->finished && a[1] > 0u) {
            struct timespec end_ts;
            compute_abs_deadline_ms(&end_ts, a[1]);
            while (!ts->finished && !s->shutting_down && !c->stop_flag) {
                struct timespec step;
                slice_deadline_50ms(&step, &end_ts);
                int rc = pthread_cond_timedwait(&ts->cond, &ts->mtx, &step);
                if (rc == ETIMEDOUT &&
                    step.tv_sec == end_ts.tv_sec && step.tv_nsec == end_ts.tv_nsec) {
                    break;
                }
            }
        }
        int done = ts->finished;
        pthread_mutex_unlock(&ts->mtx);
        return done ? 0u : 0x00000102u;
    }
    return 0u;
}

static void ensure_parent_dirs(const char *abs_path) {
    if (!abs_path || !abs_path[0]) return;
    char tmp[1024];
    snprintf(tmp, sizeof(tmp), "%s", abs_path);
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0775);
            *p = '/';
        }
    }
}

static int ini_write_or_delete_key(const char *abs_path, const char *section,
                                   const char *key, const char *val) {
    if (!abs_path || !section || !section[0]) return 0;

    char **lines = NULL;
    size_t nlines = 0, caplines = 0;
    FILE *fp = fopen(abs_path, "rb");
    if (fp) {
        char buf[2048];
        while (fgets(buf, sizeof(buf), fp)) {
            size_t len = strlen(buf);
            while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = '\0';
            if (nlines == caplines) {
                size_t nc = caplines ? (caplines * 2u) : 32u;
                char **nl = (char **)realloc(lines, nc * sizeof(char *));
                if (!nl) { fclose(fp); for (size_t i = 0; i < nlines; ++i) free(lines[i]); free(lines); return 0; }
                lines = nl; caplines = nc;
            }
            lines[nlines] = strdup(buf);
            if (lines[nlines]) nlines++;
        }
        fclose(fp);
    }

    ensure_parent_dirs(abs_path);
    FILE *out = fopen(abs_path, "wb");
    if (!out) {
        for (size_t i = 0; i < nlines; ++i) free(lines[i]);
        free(lines);
        return 0;
    }

    int in_sec = 0, sec_found = 0, key_written = 0;
    for (size_t i = 0; i < nlines; ++i) {
        char *ln = lines[i];
        char *p = ln;
        while (*p == ' ' || *p == '\t') p++;
        if (p[0] == '[') {
            char *end = strchr(p, ']');
            char sec_hdr[256] = {0};
            if (end) {
                size_t sl = (size_t)(end - (p + 1));
                if (sl >= sizeof(sec_hdr)) sl = sizeof(sec_hdr) - 1u;
                memcpy(sec_hdr, p + 1, sl);
                sec_hdr[sl] = '\0';
            }
            if (in_sec && !key_written && key && val) {
                fprintf(out, "%s=%s\r\n", key, val);
                key_written = 1;
            }
            int is_target = (strcasecmp(sec_hdr, section) == 0);
            in_sec = is_target;
            if (is_target) {
                sec_found = 1;
                if (!key) continue; /* Delete entire section */
            }
            fprintf(out, "%s\r\n", ln);
            continue;
        }
        if (in_sec) {
            if (!key) continue; /* Deleting section */
            char *eq = strchr(p, '=');
            if (eq && p[0] != ';' && p[0] != '#') {
                char kbuf[256];
                size_t kl = (size_t)(eq - p);
                while (kl > 0 && (p[kl - 1] == ' ' || p[kl - 1] == '\t')) kl--;
                if (kl >= sizeof(kbuf)) kl = sizeof(kbuf) - 1u;
                memcpy(kbuf, p, kl);
                kbuf[kl] = '\0';
                if (strcasecmp(kbuf, key) == 0) {
                    if (val) {
                        if (!key_written) {
                            fprintf(out, "%s=%s\r\n", key, val);
                            key_written = 1;
                        }
                    }
                    continue; /* Drop old line (or delete if val == NULL) */
                }
            }
        }
        fprintf(out, "%s\r\n", ln);
    }

    if (key && val && !key_written) {
        if (!sec_found) {
            if (nlines > 0) fprintf(out, "\r\n");
            fprintf(out, "[%s]\r\n", section);
        }
        fprintf(out, "%s=%s\r\n", key, val);
    }

    fflush(out);
    fclose(out);
    for (size_t i = 0; i < nlines; ++i) free(lines[i]);
    free(lines);
    zc_vfs_invalidate_cache();
    return 1;
}

static uint32_t sh_WritePrivateProfileStringA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0] && !a[1] && !a[2]) return 1u; /* Flush */
    if (!a[0] || !a[3]) return 0u;
    char sec[128] = {0}, key[128] = {0}, val[512] = {0}, fname[256] = {0}, abs[1024] = {0};
    n_rd_cstr(s, a[0], sec, sizeof(sec));
    if (a[1]) n_rd_cstr(s, a[1], key, sizeof(key));
    if (a[2]) n_rd_cstr(s, a[2], val, sizeof(val));
    n_rd_cstr(s, a[3], fname, sizeof(fname));
    resolve_ini_path(s, fname, abs, sizeof(abs));
    pthread_mutex_lock(&s->api_mtx);
    int ok = ini_write_or_delete_key(abs, sec, a[1] ? key : NULL, a[2] ? val : NULL);
    pthread_mutex_unlock(&s->api_mtx);
    return ok ? 1u : 0u;
}

/* =========================================================================
 * Persistent Registry & Options Emulation (<game_root>/properties/zucomplexconf.ini)
 * ========================================================================= */

static int reg_is_known_dword_key(const char *name) {
    static const char *const k_dw[] = {
        "ScreenMode", "CustomCursors", "MusicVolume", "SfxVolume", "Muted",
        "WaitForVSync", "InProgress", "ITSuccess", "TimesPlayed", "TimesExecuted",
        "LastVerCheckQueryTime", "Version", "MinVidMemory", "RecVidMemory"
    };
    if (!name || !name[0]) return 0;
    for (size_t i = 0; i < sizeof(k_dw) / sizeof(k_dw[0]); ++i) {
        if (strcasecmp(name, k_dw[i]) == 0) return 1;
    }
    return 0;
}

static int reg_is_known_str_key(const char *name) {
    static const char *const k_sz[] = { "CurUser", "FailureReason", "Warning" };
    if (!name || !name[0]) return 0;
    for (size_t i = 0; i < sizeof(k_sz) / sizeof(k_sz[0]); ++i) {
        if (strcasecmp(name, k_sz[i]) == 0) return 1;
    }
    return 0;
}

static void reg_normalize_key(const char *parent_sub, const char *sub, char *out, size_t cap) {
    char tmp[256] = {0};
    if (parent_sub && parent_sub[0] && sub && sub[0]) {
        snprintf(tmp, sizeof(tmp), "%s\\%s", parent_sub, sub);
    } else if (sub && sub[0]) {
        snprintf(tmp, sizeof(tmp), "%s", sub);
    } else if (parent_sub && parent_sub[0]) {
        snprintf(tmp, sizeof(tmp), "%s", parent_sub);
    }
    size_t i = 0;
    for (size_t j = 0; tmp[j] && i + 1 < cap; ++j) {
        char ch = tmp[j];
        if (ch == '/') ch = '\\';
        if (i == 0 && ch == '\\') continue;
        if (i > 0 && ch == '\\' && out[i - 1] == '\\') continue;
        out[i++] = ch;
    }
    while (i > 0 && out[i - 1] == '\\') --i;
    out[i] = '\0';
}

static void reg_make_section(const char *subkey, char *out, size_t cap) {
    if (subkey && subkey[0]) {
        const char *hit = strcasestr(subkey, "PopCap\\");
        if (hit) {
            const char *after = hit + 7; /* skip "PopCap\" */
            const char *slash = strchr(after, '\\');
            if (!slash || !slash[1]) {
                snprintf(out, cap, "GameOptions");
            } else {
                char sub[128] = {0};
                size_t si = 0;
                for (const char *p = slash + 1; *p && si + 1 < sizeof(sub); ++p) {
                    sub[si++] = (*p == '\\') ? ':' : *p;
                }
                sub[si] = '\0';
                snprintf(out, cap, "GameOptions:%s", sub);
            }
            return;
        }
    }
    snprintf(out, cap, "REG:%s", (subkey && subkey[0]) ? subkey : "ROOT");
}

static void migrate_legacy_game_configs(const char *game_root, const char *conf_ini) {
    if (!game_root || !game_root[0] || !conf_ini || !conf_ini[0]) return;

    struct stat st_ini;
    if (stat(conf_ini, &st_ini) != 0) {
        char leg_inf[1024] = {0};
        if (zc_vfs_resolve_file(game_root, "properties/zucomplexconf.inf", leg_inf, sizeof(leg_inf))) {
            if (rename(leg_inf, conf_ini) == 0) {
                ZC_LOGI(TAG, "Migrated %s -> %s", leg_inf, conf_ini);
            }
        }
    }

    char leg_reg[1024] = {0};
    int has_reg = zc_vfs_resolve_file(game_root, "zuma_android_reg.ini", leg_reg, sizeof(leg_reg));
    if (!has_reg) {
        snprintf(leg_reg, sizeof(leg_reg), "%s/zuma_android_reg.ini", game_root);
        struct stat st_r;
        has_reg = (stat(leg_reg, &st_r) == 0 && S_ISREG(st_r.st_mode));
    }
    if (!has_reg) return;

    FILE *fp = fopen(leg_reg, "r");
    if (!fp) return;
    char cur_sec[300] = {0};
    char line[1024];
    int migrated_any = 0;
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t')) {
            line[--len] = '\0';
        }
        char *p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p || *p == ';' || *p == '#') continue;
        if (p[0] == '[') {
            char *rb = strchr(p + 1, ']');
            if (rb) {
                *rb = '\0';
                char *sec_raw = p + 1;
                if (strncasecmp(sec_raw, "REG:", 4) == 0) sec_raw += 4;
                reg_make_section(sec_raw, cur_sec, sizeof(cur_sec));
            }
            continue;
        }
        if (!cur_sec[0]) continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = p, *v = eq + 1;
        char *kend = eq - 1;
        while (kend >= k && (*kend == ' ' || *kend == '\t')) *kend-- = '\0';
        while (*v == ' ' || *v == '\t') ++v;
        if (!k[0]) continue;

        char existing[64];
        if (ini_read_key(conf_ini, cur_sec, k, existing, sizeof(existing))) {
            migrated_any = 1;
            continue;
        }

        char enc[1024];
        if (strncmp(v, "D:", 2) == 0 && reg_is_known_dword_key(k)) {
            uint32_t dv = (uint32_t)strtoul(v + 2, NULL, 16);
            snprintf(enc, sizeof(enc), "%u", (unsigned)dv);
        } else if (strncmp(v, "S:", 2) == 0 && reg_is_known_str_key(k)) {
            snprintf(enc, sizeof(enc), "%s", v + 2);
        } else {
            snprintf(enc, sizeof(enc), "%s", v);
        }
        if (ini_write_or_delete_key(conf_ini, cur_sec, k, enc)) migrated_any = 1;
    }
    fclose(fp);
    if (migrated_any) {
        unlink(leg_reg);
        ZC_LOGI(TAG, "Migrated %s into %s", leg_reg, conf_ini);
    }
}

static void reg_parent_prefix(ZcWin32Native *s, uint32_t hkey, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (hkey == 0x80000001u) { snprintf(out, cap, "HKCU"); return; }
    if (hkey == 0x80000002u) { snprintf(out, cap, "HKLM"); return; }
    if (hkey == 0x80000000u) { snprintf(out, cap, "HKCR"); return; }
    if (hkey == 0x80000003u) { snprintf(out, cap, "HKU");  return; }
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(hkey);
    if (e && e->kind == ZC_NHK_REGKEY) snprintf(out, cap, "%s", e->name);
    pthread_mutex_unlock(&s->api_mtx);
}

static uint32_t sh_RegOpenOrCreateKeyExA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r, int is_create) {
    (void)c; (void)r;
    uint32_t hParent = a[0];
    uint32_t sub_va  = a[1];
    uint32_t phk_va  = is_create ? a[7] : a[4];
    if (!phk_va) return 87u; /* ERROR_INVALID_PARAMETER */
    char sub[256] = {0}, parent[256] = {0}, norm[256] = {0};
    if (sub_va) n_rd_cstr(s, sub_va, sub, sizeof(sub));
    reg_parent_prefix(s, hParent, parent, sizeof(parent));
    reg_normalize_key(parent, sub, norm, sizeof(norm));
    uint32_t hk = alloc_handle(s, ZC_NHK_REGKEY, NULL, norm, 0u, 0u);
    if (!hk) return 14u; /* ERROR_OUTOFMEMORY */
    n_wr32(s, phk_va, hk);
    if (is_create && a[8]) n_wr32(s, a[8], 2u); /* REG_OPENED_EXISTING_KEY */
    return 0u; /* ERROR_SUCCESS */
}

static uint32_t sh_RegOpenKeyExA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    return sh_RegOpenOrCreateKeyExA(s, c, a, r, 0);
}

static uint32_t sh_RegCreateKeyExA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    return sh_RegOpenOrCreateKeyExA(s, c, a, r, 1);
}

static uint32_t sh_RegQueryValueExA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t hk = a[0], val_va = a[1], type_va = a[3], data_va = a[4], cb_va = a[5];
    char vname[128] = {0};
    if (val_va) n_rd_cstr(s, val_va, vname, sizeof(vname));

#ifdef __ANDROID__
    /* ScreenMode is ALWAYS locked to Fullscreen (DWORD 1) on Android */
    if (strcasecmp(vname, "ScreenMode") == 0) {
        if (type_va) n_wr32(s, type_va, 4u); /* REG_DWORD */
        if (cb_va) {
            uint32_t cap = n_rd32(s, cb_va);
            n_wr32(s, cb_va, 4u);
            if (data_va && cap >= 4u) n_wr32(s, data_va, 1u);
            else if (data_va && cap < 4u) return 234u; /* ERROR_MORE_DATA */
        } else if (data_va) {
            n_wr32(s, data_va, 1u);
        }
        return 0u;
    }
#endif

    char sub[256] = {0}, sec[300] = {0}, raw[1024] = {0};
    reg_parent_prefix(s, hk, sub, sizeof(sub));
    reg_make_section(sub, sec, sizeof(sec));
    pthread_mutex_lock(&s->api_mtx);
    int found = (s->reg_ini_path[0] && ini_read_key(s->reg_ini_path, sec, vname, raw, sizeof(raw)));
    pthread_mutex_unlock(&s->api_mtx);

#ifndef __ANDROID__
    if ((s->initial_fullscreen || !found) && strcasecmp(vname, "ScreenMode") == 0) {
        uint32_t dv = s->initial_fullscreen ? 1u : 0u;
        if (type_va) n_wr32(s, type_va, 4u);
        if (cb_va) {
            uint32_t cap = n_rd32(s, cb_va);
            n_wr32(s, cb_va, 4u);
            if (data_va && cap >= 4u) n_wr32(s, data_va, dv);
            else if (data_va && cap < 4u) return 234u;
        } else if (data_va) {
            n_wr32(s, data_va, dv);
        }
        return 0u;
    }
#endif

    if (!found) return 2u; /* ERROR_FILE_NOT_FOUND */

    if (strncmp(raw, "D:", 2) == 0) {
        uint32_t dv = (uint32_t)strtoul(raw + 2, NULL, 16);
        if (type_va) n_wr32(s, type_va, 4u);
        uint32_t cap = cb_va ? n_rd32(s, cb_va) : 4u;
        if (cb_va) n_wr32(s, cb_va, 4u);
        if (data_va) {
            if (cap < 4u) return 234u;
            n_wr32(s, data_va, dv);
        }
        return 0u;
    } else if (strncmp(raw, "B:", 2) == 0) {
        const char *hex = raw + 2;
        uint32_t blen = (uint32_t)(strlen(hex) / 2u);
        if (type_va) n_wr32(s, type_va, 3u);
        uint32_t cap = cb_va ? n_rd32(s, cb_va) : blen;
        if (cb_va) n_wr32(s, cb_va, blen);
        if (data_va) {
            if (cap < blen) return 234u;
            uint8_t tmp[512];
            uint32_t copy_n = (blen < sizeof(tmp)) ? blen : (uint32_t)sizeof(tmp);
            for (uint32_t i = 0; i < copy_n; ++i) {
                char hh[3] = { hex[i * 2u], hex[i * 2u + 1u], '\0' };
                tmp[i] = (uint8_t)strtoul(hh, NULL, 16);
            }
            n_wr_bytes(s, data_va, tmp, copy_n);
        }
        return 0u;
    } else if (strncmp(raw, "S:", 2) != 0 && reg_is_known_dword_key(vname)) {
        uint32_t dv = (uint32_t)strtoul(raw, NULL, 0);
        if (type_va) n_wr32(s, type_va, 4u);
        uint32_t cap = cb_va ? n_rd32(s, cb_va) : 4u;
        if (cb_va) n_wr32(s, cb_va, 4u);
        if (data_va) {
            if (cap < 4u) return 234u;
            n_wr32(s, data_va, dv);
        }
        return 0u;
    } else {
        const char *str = (strncmp(raw, "S:", 2) == 0) ? (raw + 2) : raw;
        uint32_t slen = (uint32_t)strlen(str) + 1u;
        if (type_va) n_wr32(s, type_va, 1u);
        uint32_t cap = cb_va ? n_rd32(s, cb_va) : slen;
        if (cb_va) n_wr32(s, cb_va, slen);
        if (data_va) {
            if (cap < slen) return 234u;
            n_wr_bytes(s, data_va, str, slen);
        }
        return 0u;
    }
}

static uint32_t sh_RegSetValueExA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t hk = a[0], val_va = a[1], dwType = a[3], data_va = a[4], cbData = a[5];
    char vname[128] = {0}, sub[256] = {0}, sec[300] = {0}, encoded[1024] = {0};
    if (val_va) n_rd_cstr(s, val_va, vname, sizeof(vname));

#ifdef __ANDROID__
    /* Android stays Fullscreen without overwriting PC ScreenMode in shared zucomplexconf.ini */
    if (strcasecmp(vname, "ScreenMode") == 0) {
        return 0u;
    }
#endif
    if (dwType == 4u && data_va && cbData >= 4u) {
        uint32_t dv = n_rd32(s, data_va);
#ifndef __ANDROID__
        if (strcasecmp(vname, "ScreenMode") == 0) {
            int fs = (dv != 0u) ? 1 : 0;
            pthread_mutex_lock(&s->api_mtx);
            if (fs != s->guest_fullscreen) {
                s->guest_fullscreen = fs;
                s->guest_fullscreen_gen++;
            }
            pthread_mutex_unlock(&s->api_mtx);
        }
#endif
        if (reg_is_known_dword_key(vname)) snprintf(encoded, sizeof(encoded), "%u", (unsigned)dv);
        else snprintf(encoded, sizeof(encoded), "D:%08x", dv);
    } else if ((dwType == 1u || dwType == 2u) && data_va && cbData > 0u) {
        char sbuf[512] = {0};
        uint32_t n = (cbData < sizeof(sbuf) - 1u) ? cbData : (uint32_t)(sizeof(sbuf) - 1u);
        n_rd_bytes(s, data_va, sbuf, n);
        sbuf[n] = '\0';
        if (reg_is_known_str_key(vname)) snprintf(encoded, sizeof(encoded), "%s", sbuf);
        else snprintf(encoded, sizeof(encoded), "S:%s", sbuf);
    } else if (data_va && cbData > 0u) {
        uint8_t bbuf[256];
        uint32_t n = (cbData < sizeof(bbuf)) ? cbData : (uint32_t)sizeof(bbuf);
        n_rd_bytes(s, data_va, bbuf, n);
        strcpy(encoded, "B:");
        for (uint32_t i = 0; i < n && 2u + i * 2u + 2u < sizeof(encoded); ++i) {
            snprintf(encoded + 2u + i * 2u, 3, "%02x", bbuf[i]);
        }
    } else {
        snprintf(encoded, sizeof(encoded), "D:00000000");
    }

    reg_parent_prefix(s, hk, sub, sizeof(sub));
    reg_make_section(sub, sec, sizeof(sec));
    pthread_mutex_lock(&s->api_mtx);
    if (s->reg_ini_path[0]) ini_write_or_delete_key(s->reg_ini_path, sec, vname, encoded);
    pthread_mutex_unlock(&s->api_mtx);
    return 0u;
}

static uint32_t sh_RegDeleteValueA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t hk = a[0], val_va = a[1];
    char vname[128] = {0}, sub[256] = {0}, sec[300] = {0};
    if (val_va) n_rd_cstr(s, val_va, vname, sizeof(vname));
    reg_parent_prefix(s, hk, sub, sizeof(sub));
    reg_make_section(sub, sec, sizeof(sec));
    pthread_mutex_lock(&s->api_mtx);
    if (s->reg_ini_path[0]) ini_write_or_delete_key(s->reg_ini_path, sec, vname, NULL);
    pthread_mutex_unlock(&s->api_mtx);
    return 0u;
}

static uint32_t sh_RegCloseKey(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t hk = a[0];
    if (hk >= 0x80000000u) return 0u;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(hk);
    if (e && e->kind == ZC_NHK_REGKEY) memset(e, 0, sizeof(*e));
    pthread_mutex_unlock(&s->api_mtx);
    return 0u;
}
static uint32_t sh_RegOpenKeyA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    uint32_t ex[5] = { a[0], a[1], 0u, 0xF003Fu, a[2] };
    return sh_RegOpenKeyExA(s, c, ex, r);
}

static uint32_t sh_GetPrivateProfileIntA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    char sec[128] = {0}, key[128] = {0}, fname[256] = {0}, abs[1024], val[64];
    if (a[0]) n_rd_cstr(s, a[0], sec, sizeof(sec));
    if (a[1]) n_rd_cstr(s, a[1], key, sizeof(key));
    if (a[3]) n_rd_cstr(s, a[3], fname, sizeof(fname));
    resolve_ini_path(s, fname, abs, sizeof(abs));
    pthread_mutex_lock(&s->api_mtx);
    int ok = ini_read_key(abs, sec, key, val, sizeof(val));
    pthread_mutex_unlock(&s->api_mtx);
    if (ok) {
        return (uint32_t)atoi(val);
    }
    return a[2];
}

static uint32_t sh_GetPrivateProfileStringA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    char sec[128] = {0}, key[128] = {0}, def_s[256] = {0}, fname[256] = {0}, abs[1024], out_s[256] = {0};
    if (a[0]) n_rd_cstr(s, a[0], sec, sizeof(sec));
    if (a[1]) n_rd_cstr(s, a[1], key, sizeof(key));
    if (a[2]) n_rd_cstr(s, a[2], def_s, sizeof(def_s));
    if (a[5]) n_rd_cstr(s, a[5], fname, sizeof(fname));
    resolve_ini_path(s, fname, abs, sizeof(abs));
    pthread_mutex_lock(&s->api_mtx);
    int ok = ini_read_key(abs, sec, key, out_s, sizeof(out_s));
    pthread_mutex_unlock(&s->api_mtx);
    if (!ok) {
        snprintf(out_s, sizeof(out_s), "%s", def_s);
    }
    uint32_t dst = a[3], nsize = a[4];
    if (!dst || nsize == 0) return 0;
    size_t len = strlen(out_s);
    if (len >= nsize) len = nsize - 1u;
    n_wr_bytes(s, dst, out_s, len);
    uint8_t z = 0; n_wr_bytes(s, dst + (uint32_t)len, &z, 1);
    return (uint32_t)len;
}

static uint32_t sh_getenv(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    char key[128];
    n_rd_cstr(s, a[0], key, sizeof(key));
    if (strcasecmp(key, "ZUMA_NO_CHECKER") == 0) return n_wr_static_cstr(s, "1");
    if (strcasecmp(key, "ZUMA_HOST_PLATFORM") == 0) {
#if defined(__ANDROID__)
        return n_wr_static_cstr(s, "android");
#elif defined(__APPLE__) && defined(TARGET_OS_IOS) && TARGET_OS_IOS
        return n_wr_static_cstr(s, "ios");
#elif defined(__APPLE__)
        return n_wr_static_cstr(s, "macos");
#elif defined(_WIN32)
        return n_wr_static_cstr(s, "windows");
#else
        return n_wr_static_cstr(s, "linux");
#endif
    }
    return 0u;
}
static uint32_t sh_GetEnvironmentVariableA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char key[128];
    n_rd_cstr(s, a[0], key, sizeof(key));
    if (strcasecmp(key, "ZUMA_NO_CHECKER") == 0) {
        if (a[1] && a[2] >= 2u) n_wr_bytes(s, a[1], "1", 2);
        return 1u;
    }
    if (strcasecmp(key, "ZUMA_HOST_PLATFORM") == 0) {
#if defined(__ANDROID__)
        const char *plat = "android";
#elif defined(__APPLE__) && defined(TARGET_OS_IOS) && TARGET_OS_IOS
        const char *plat = "ios";
#elif defined(__APPLE__)
        const char *plat = "macos";
#elif defined(_WIN32)
        const char *plat = "windows";
#else
        const char *plat = "linux";
#endif
        uint32_t plen = (uint32_t)strlen(plat);
        if (a[1] && a[2] > plen) {
            n_wr_bytes(s, a[1], plat, plen + 1u);
            return plen;
        }
        return plen + 1u;
    }
    s->threads[c->thread_idx].last_error = 203u;
    return 0u;
}
static inline void set_last_error(ZcWin32Native *s, ZcCpu *c, uint32_t err) {
    if (s && c && c->thread_idx < ZC_MAX_NATIVE_THREADS) {
        s->threads[c->thread_idx].last_error = err;
    }
}

static int build_game_abs_path(const ZcWin32Native *s, const char *win_path,
                               char *out_abs, size_t out_sz) {
    if (!s || !win_path || !win_path[0] || !out_abs || out_sz == 0) return 0;
    const char *rel = strip_win_drive_prefix(win_path);
    while (rel[0] == '.' && (rel[1] == '/' || rel[1] == '\\')) rel += 2;
    if (!rel[0]) return 0;
    if (strncasecmp(rel, "Windows\\", 8) == 0 || strncasecmp(rel, "Windows/", 8) == 0) {
        return 0;
    }
    char clean_rel[512];
    snprintf(clean_rel, sizeof(clean_rel), "%s", rel);
    for (char *p = clean_rel; *p; ++p) if (*p == '\\') *p = '/';

    /* Resolve parent directory case-insensitively when present */
    char *sl = strrchr(clean_rel, '/');
    if (sl && sl != clean_rel) {
        *sl = '\0';
        const char *leaf = sl + 1;
        char resolved_dir[1024];
        if (zc_vfs_resolve_dir(s->game_root, clean_rel, resolved_dir, sizeof(resolved_dir))) {
            snprintf(out_abs, out_sz, "%s/%s", resolved_dir, leaf);
            return 1;
        }
        *sl = '/';
    }
    snprintf(out_abs, out_sz, "%s/%s", s->game_root, clean_rel);
    return 1;
}

static uint32_t sh_GetSystemTimeAsFileTime(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint64_t ft = (11644473600ULL + (uint64_t)time(NULL)) * 10000000ULL;
    if (a[0] && va_ok(s, a[0], 8)) zc_wr64(s->arena.base, a[0], ft);
    return 0;
}
static uint32_t sh_GetLocalTime(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    time_t now = time(NULL);
    struct tm tm_buf;
    struct tm *lt = localtime_r(&now, &tm_buf);
    uint16_t st[8] = {
        (uint16_t)(lt ? (lt->tm_year + 1900) : 2026),
        (uint16_t)(lt ? (lt->tm_mon + 1) : 11),
        (uint16_t)(lt ? lt->tm_wday : 3),
        (uint16_t)(lt ? lt->tm_mday : 25),
        (uint16_t)(lt ? lt->tm_hour : 12),
        (uint16_t)(lt ? lt->tm_min : 0),
        (uint16_t)(lt ? lt->tm_sec : 0),
        0
    };
    if (a[0]) n_wr_bytes(s, a[0], st, sizeof(st));
    return 0;
}
static uint32_t sh_GetSystemTime(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    time_t now = time(NULL);
    struct tm tm_buf;
    struct tm *gt = gmtime_r(&now, &tm_buf);
    uint16_t st[8] = {
        (uint16_t)(gt ? (gt->tm_year + 1900) : 2026),
        (uint16_t)(gt ? (gt->tm_mon + 1) : 11),
        (uint16_t)(gt ? gt->tm_wday : 3),
        (uint16_t)(gt ? gt->tm_mday : 25),
        (uint16_t)(gt ? gt->tm_hour : 12),
        (uint16_t)(gt ? gt->tm_min : 0),
        (uint16_t)(gt ? gt->tm_sec : 0),
        0
    };
    if (a[0]) n_wr_bytes(s, a[0], st, sizeof(st));
    return 0;
}
static uint32_t sh_OutputDebugStringA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    char msg[256];
    n_rd_cstr(s, a[0], msg, sizeof(msg));
    size_t n = strlen(msg);
    while (n > 0 && (msg[n - 1] == '\n' || msg[n - 1] == '\r')) msg[--n] = '\0';
    if (!s->trace_calls) {
        if (strncmp(msg, "[ZRES_FILE] FALLBACK:", 21) == 0 ||
            strncmp(msg, "[ZRES] VERIFY FAILED", 20) == 0 ||
            strncmp(msg, "[ZRES] Patched ", 15) == 0 ||
            strncmp(msg, "[ADV_RUNTIME] Patch ", 20) == 0 ||
            strncmp(msg, "[GAUNT_RUNTIME] Patch ", 22) == 0) {
            return 0;
        }
    }
    ZC_LOGI(TAG, "OutputDebugStringA: %s", msg);
    return 0;
}

/* ---- File I/O ---- */
static uint32_t create_file_common(ZcWin32Native *s, ZcCpu *c, const char *win_path, const uint32_t *a) {
    uint32_t access = a[1], disp = a[4];
    char abs_path[1024];
    int exists = 0;
    int bypass_vfs = 0;
    if (s->last_save_dialog_path[0] != '\0' && win_path && win_path[0] != '\0') {
        char norm_wp[1024];
        size_t wi = 0;
        for (; win_path[wi] && wi + 1 < sizeof(norm_wp); ++wi) {
            norm_wp[wi] = (win_path[wi] == '\\') ? '/' : win_path[wi];
        }
        norm_wp[wi] = '\0';
        if (strcmp(norm_wp, s->last_save_dialog_path) == 0 ||
            strcmp(win_path, s->last_save_dialog_path) == 0) {
            snprintf(abs_path, sizeof(abs_path), "%s", s->last_save_dialog_path);
            struct stat st;
            exists = (stat(abs_path, &st) == 0);
            bypass_vfs = 1;
        }
    }
    if (!bypass_vfs) {
        const char *rel = strip_win_drive_prefix(win_path);
        exists = zc_vfs_resolve_file(s->game_root, rel, abs_path, sizeof(abs_path));
        if (!exists && !build_game_abs_path(s, win_path, abs_path, sizeof(abs_path))) {
            set_last_error(s, c, 2u);
            return 0xFFFFFFFFu;
        }
    }

    FILE *fp = NULL;
    if (disp == 1u) { /* CREATE_NEW */
        if (exists) {
            set_last_error(s, c, 80u); /* ERROR_FILE_EXISTS */
            return 0xFFFFFFFFu;
        }
        ensure_parent_dirs(abs_path);
        fp = fopen(abs_path, "w+b");
        if (fp) zc_vfs_invalidate_cache();
    } else if (disp == 2u) { /* CREATE_ALWAYS */
        ensure_parent_dirs(abs_path);
        fp = fopen(abs_path, "w+b");
        if (fp) zc_vfs_invalidate_cache();
    } else if (disp == 3u) { /* OPEN_EXISTING */
        if (exists) {
            fp = fopen(abs_path, (access & 0x40000000u) ? "r+b" : "rb");
        }
    } else if (disp == 4u) { /* OPEN_ALWAYS */
        if (exists) {
            fp = fopen(abs_path, (access & 0x40000000u) ? "r+b" : "rb");
        } else {
            ensure_parent_dirs(abs_path);
            fp = fopen(abs_path, "w+b");
            if (fp) zc_vfs_invalidate_cache();
        }
    } else if (disp == 5u) { /* TRUNCATE_EXISTING */
        if (exists) {
            fp = fopen(abs_path, "w+b");
            if (fp) zc_vfs_invalidate_cache();
        }
    }

    if (!fp) {
        set_last_error(s, c, exists ? 5u : 2u);
        return 0xFFFFFFFFu;
    }
    set_last_error(s, c, exists && disp == 2u ? 183u : 0u);
    return alloc_handle(s, ZC_NHK_FILE, fp, abs_path, 0, bypass_vfs ? 1u : 0u);
}
static uint32_t sh_CreateFileA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char win_path[512];
    n_rd_cstr(s, a[0], win_path, sizeof(win_path));
    return create_file_common(s, c, win_path, a);
}
static uint32_t sh_CreateFileW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char win_path[512];
    n_rd_wstr_ascii(s, a[0], win_path, sizeof(win_path));
    return create_file_common(s, c, win_path, a);
}

static uint32_t create_file_mapping_common(ZcWin32Native *s, ZcCpu *c,
                                           uint32_t hFile, uint32_t maxLo, const char *name) {
    pthread_mutex_lock(&s->api_mtx);
    if (name && name[0]) {
        for (uint32_t i = 0; i < ZC_MAX_NATIVE_MAPPINGS; ++i) {
            ZcNativeMappingEntry *m = &s->mappings[i];
            if (m->in_use && strcmp(m->name, name) == 0) {
                m->handle_refs++;
                pthread_mutex_unlock(&s->api_mtx);
                uint32_t h = alloc_handle(s, ZC_NHK_MAPPING, NULL, name, i, 0);
                if (!h) {
                    pthread_mutex_lock(&s->api_mtx);
                    if (m->in_use && m->handle_refs > 0) m->handle_refs--;
                    pthread_mutex_unlock(&s->api_mtx);
                    set_last_error(s, c, 8u);
                    return 0u;
                }
                set_last_error(s, c, 183u); /* ERROR_ALREADY_EXISTS */
                return h;
            }
        }
    }

    uint32_t free_idx = ZC_MAX_NATIVE_MAPPINGS;
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_MAPPINGS; ++i) {
        if (!s->mappings[i].in_use) { free_idx = i; break; }
    }
    if (free_idx >= ZC_MAX_NATIVE_MAPPINGS) {
        pthread_mutex_unlock(&s->api_mtx);
        set_last_error(s, c, 8u);
        return 0u;
    }

    FILE *fp = NULL;
    long file_sz = 0;
    if (hFile != 0xFFFFFFFFu && hFile != 0u) {
        ZcNativeHandleEntry *fe = lookup_handle_nolock(hFile);
        if (!fe || fe->kind != ZC_NHK_FILE || !fe->fp) {
            pthread_mutex_unlock(&s->api_mtx);
            set_last_error(s, c, 6u);
            return 0u;
        }
        fp = fe->fp;
        long saved = ftell(fp);
        if (fseek(fp, 0, SEEK_END) == 0) {
            file_sz = ftell(fp);
            fseek(fp, saved >= 0 ? saved : 0, SEEK_SET);
        }
    }
    pthread_mutex_unlock(&s->api_mtx);

    uint32_t map_sz = maxLo;
    if (map_sz == 0u) {
        map_sz = fp ? (uint32_t)(file_sz > 0 ? file_sz : 0) : 4096u;
    }
    if (map_sz == 0u || map_sz > 256u * 1024u * 1024u) {
        set_last_error(s, c, 1006u); /* ERROR_FILE_INVALID */
        return 0u;
    }
    uint32_t alloc_sz = (map_sz < 64u) ? 64u : map_sz;
    uint32_t guest_va = zc_win32_native_guest_alloc(s, alloc_sz);
    if (!guest_va || !va_ok(s, guest_va, alloc_sz)) {
        if (guest_va) zc_win32_native_guest_free(s, guest_va);
        set_last_error(s, c, 8u);
        return 0u;
    }
    memset(arena_ptr(s, guest_va), 0, alloc_sz);

    if (fp && file_sz > 0) {
        pthread_mutex_lock(&s->api_mtx);
        ZcNativeHandleEntry *fe = lookup_handle_nolock(hFile);
        if (fe && fe->kind == ZC_NHK_FILE && fe->fp == fp) {
            long saved = ftell(fp);
            fseek(fp, 0, SEEK_SET);
            size_t to_read = ((size_t)file_sz < (size_t)map_sz) ? (size_t)file_sz : (size_t)map_sz;
            size_t got = fread(arena_ptr(s, guest_va), 1, to_read, fp);
            (void)got;
            fseek(fp, saved >= 0 ? saved : 0, SEEK_SET);
        }
        pthread_mutex_unlock(&s->api_mtx);
    }

    pthread_mutex_lock(&s->api_mtx);
    uint32_t slot = ZC_MAX_NATIVE_MAPPINGS;
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_MAPPINGS; ++i) {
        if (!s->mappings[i].in_use) { slot = i; break; }
    }
    if (slot >= ZC_MAX_NATIVE_MAPPINGS) {
        pthread_mutex_unlock(&s->api_mtx);
        zc_win32_native_guest_free(s, guest_va);
        set_last_error(s, c, 8u);
        return 0u;
    }
    ZcNativeMappingEntry *m = &s->mappings[slot];
    memset(m, 0, sizeof(*m));
    m->in_use = 1;
    m->guest_va = guest_va;
    m->size = map_sz;
    m->handle_refs = 1u;
    m->view_refs = 0u;
    if (name && name[0]) snprintf(m->name, sizeof(m->name), "%s", name);
    pthread_mutex_unlock(&s->api_mtx);

    uint32_t h = alloc_handle(s, ZC_NHK_MAPPING, NULL, name ? name : "", slot, 0);
    if (!h) {
        pthread_mutex_lock(&s->api_mtx);
        memset(&s->mappings[slot], 0, sizeof(s->mappings[slot]));
        pthread_mutex_unlock(&s->api_mtx);
        zc_win32_native_guest_free(s, guest_va);
        set_last_error(s, c, 8u);
        return 0u;
    }
    set_last_error(s, c, 0u);
    return h;
}
static uint32_t sh_CreateFileMappingA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char name[128] = {0};
    if (a[5]) n_rd_cstr(s, a[5], name, sizeof(name));
    return create_file_mapping_common(s, c, a[0], a[4], name);
}
static uint32_t sh_CreateFileMappingW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char name[128] = {0};
    if (a[5]) n_rd_wstr_ascii(s, a[5], name, sizeof(name));
    return create_file_mapping_common(s, c, a[0], a[4], name);
}
static uint32_t open_file_mapping_common(ZcWin32Native *s, ZcCpu *c, const char *name) {
    if (!name || !name[0]) {
        set_last_error(s, c, 2u);
        return 0u;
    }
    pthread_mutex_lock(&s->api_mtx);
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_MAPPINGS; ++i) {
        ZcNativeMappingEntry *m = &s->mappings[i];
        if (m->in_use && strcmp(m->name, name) == 0) {
            m->handle_refs++;
            pthread_mutex_unlock(&s->api_mtx);
            uint32_t h = alloc_handle(s, ZC_NHK_MAPPING, NULL, name, i, 0);
            if (!h) {
                pthread_mutex_lock(&s->api_mtx);
                if (m->in_use && m->handle_refs > 0) m->handle_refs--;
                pthread_mutex_unlock(&s->api_mtx);
                set_last_error(s, c, 8u);
                return 0u;
            }
            set_last_error(s, c, 0u);
            return h;
        }
    }
    pthread_mutex_unlock(&s->api_mtx);
    set_last_error(s, c, 2u); /* ERROR_FILE_NOT_FOUND */
    return 0u;
}
static uint32_t sh_OpenFileMappingA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char name[128] = {0};
    if (a[2]) n_rd_cstr(s, a[2], name, sizeof(name));
    return open_file_mapping_common(s, c, name);
}
static uint32_t sh_OpenFileMappingW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char name[128] = {0};
    if (a[2]) n_rd_wstr_ascii(s, a[2], name, sizeof(name));
    return open_file_mapping_common(s, c, name);
}
static uint32_t sh_MapViewOfFile(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t hmap = a[0], off_lo = a[3];
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(hmap);
    uint32_t slot = (e && e->kind == ZC_NHK_MAPPING) ? e->val : ZC_MAX_NATIVE_MAPPINGS;
    uint32_t view_va = 0u;
    if (slot < ZC_MAX_NATIVE_MAPPINGS && s->mappings[slot].in_use &&
        off_lo <= s->mappings[slot].size) {
        s->mappings[slot].view_refs++;
        view_va = s->mappings[slot].guest_va + off_lo;
    }
    pthread_mutex_unlock(&s->api_mtx);
    if (!view_va) set_last_error(s, c, 6u);
    else set_last_error(s, c, 0u);
    return view_va;
}
static uint32_t sh_UnmapViewOfFile(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t base = a[0], free_va = 0u;
    if (base) {
        pthread_mutex_lock(&s->api_mtx);
        for (uint32_t i = 0; i < ZC_MAX_NATIVE_MAPPINGS; ++i) {
            ZcNativeMappingEntry *m = &s->mappings[i];
            if (m->in_use && base >= m->guest_va && base <= m->guest_va + m->size) {
                if (m->view_refs > 0u) m->view_refs--;
                if (m->handle_refs == 0u && m->view_refs == 0u) {
                    free_va = m->guest_va;
                    memset(m, 0, sizeof(*m));
                }
                break;
            }
        }
        pthread_mutex_unlock(&s->api_mtx);
        if (free_va) zc_win32_native_guest_free(s, free_va);
    }
    return 1u;
}

static uint32_t resolve_rsrc_dir_va(const ZcWin32Native *s, uint32_t hmod, uint32_t *out_mod_base) {
    uint32_t base = hmod ? hmod : (s->main_image.image_base ? s->main_image.image_base : 0x00400000u);
    if (out_mod_base) *out_mod_base = base;
    if (!va_ok(s, base, 0x100u) || n_rd16(s, base) != 0x5A4Du) return 0u;
    uint32_t lfa = n_rd32(s, base + 0x3Cu);
    if (lfa < 0x40u || lfa > 0x1000u || !va_ok(s, base + lfa, 24u + 120u)) return 0u;
    if (n_rd32(s, base + lfa) != 0x00004550u) return 0u;
    uint32_t rva = n_rd32(s, base + lfa + 24u + 112u);
    uint32_t rsz = n_rd32(s, base + lfa + 24u + 116u);
    if (!rva || rsz < 16u || !va_ok(s, base + rva, 16u)) return 0u;
    return base + rva;
}
static uint32_t rsrc_lookup_entry(const ZcWin32Native *s, uint32_t rsrc_root,
                                  uint32_t dir_va, uint32_t key, char *int_buf, size_t int_cap) {
    (void)int_buf; (void)int_cap;
    if (!dir_va || !va_ok(s, dir_va, 16u)) return 0u;
    uint16_t n_named = n_rd16(s, dir_va + 12u);
    uint16_t n_id    = n_rd16(s, dir_va + 14u);
    uint32_t total   = (uint32_t)n_named + (uint32_t)n_id;
    int is_id = (key <= 0xFFFFu);
    char want_str[128] = {0};
    if (!is_id) {
        n_rd_cstr(s, key, want_str, sizeof(want_str));
        if (want_str[0] == '#') {
            is_id = 1;
            key = (uint32_t)strtoul(want_str + 1, NULL, 10);
        }
    }
    for (uint32_t i = 0; i < total; ++i) {
        uint32_t ent_va = dir_va + 16u + i * 8u;
        if (!va_ok(s, ent_va, 8u)) break;
        uint32_t name_or_id = n_rd32(s, ent_va);
        uint32_t off_to_data = n_rd32(s, ent_va + 4u);
        if (is_id) {
            if ((name_or_id & 0x80000000u) == 0u && name_or_id == (key & 0xFFFFu)) {
                return off_to_data;
            }
        } else if (name_or_id & 0x80000000u) {
            uint32_t str_va = rsrc_root + (name_or_id & 0x7FFFFFFFu);
            if (va_ok(s, str_va, 4u)) {
                uint16_t slen = n_rd16(s, str_va);
                char got[128] = {0};
                size_t k = 0;
                for (; k < slen && k + 1 < sizeof(got) && va_ok(s, str_va + 2u + (uint32_t)k * 2u, 2u); ++k) {
                    uint16_t wc = n_rd16(s, str_va + 2u + (uint32_t)k * 2u);
                    got[k] = (wc < 128u) ? (char)wc : '?';
                }
                got[k] = '\0';
                if (strcasecmp(got, want_str) == 0) return off_to_data;
            }
        }
    }
    return 0u;
}
static uint32_t sh_FindResourceA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t mod_base = 0u;
    uint32_t rsrc_root = resolve_rsrc_dir_va(s, a[0], &mod_base);
    if (!rsrc_root) { set_last_error(s, c, 1813u); return 0u; }
    uint32_t off1 = rsrc_lookup_entry(s, rsrc_root, rsrc_root, a[2], NULL, 0);
    if (!(off1 & 0x80000000u)) { set_last_error(s, c, 1813u); return 0u; }
    uint32_t dir2 = rsrc_root + (off1 & 0x7FFFFFFFu);
    uint32_t off2 = rsrc_lookup_entry(s, rsrc_root, dir2, a[1], NULL, 0);
    if (!(off2 & 0x80000000u)) { set_last_error(s, c, 1814u); return 0u; }
    uint32_t dir3 = rsrc_root + (off2 & 0x7FFFFFFFu);
    if (!va_ok(s, dir3, 24u)) { set_last_error(s, c, 1814u); return 0u; }
    uint16_t cnt3 = n_rd16(s, dir3 + 12u) + n_rd16(s, dir3 + 14u);
    if (cnt3 == 0u) { set_last_error(s, c, 1814u); return 0u; }
    uint32_t off3 = n_rd32(s, dir3 + 20u);
    if (off3 & 0x80000000u) { set_last_error(s, c, 1814u); return 0u; }
    uint32_t data_entry_va = rsrc_root + off3;
    if (!va_ok(s, data_entry_va, 16u)) { set_last_error(s, c, 1814u); return 0u; }
    set_last_error(s, c, 0u);
    return data_entry_va;
}
static uint32_t sh_SizeofResource(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[1] || !va_ok(s, a[1], 16u)) return 0u;
    return n_rd32(s, a[1] + 4u);
}
static uint32_t sh_LoadResource(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r;
    return a[1];
}
static uint32_t sh_LockResource(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t entry_va = a[0];
    if (!entry_va || !va_ok(s, entry_va, 16u)) return 0u;
    uint32_t mod_base = 0u;
    uint32_t mb = s->main_image.image_base ? s->main_image.image_base : 0x00400000u;
    uint32_t ms = s->main_image.image_size ? s->main_image.image_size : 0x01000000u;
    if (entry_va >= mb && entry_va < mb + ms) {
        mod_base = mb;
    } else {
        pthread_mutex_lock(&s->api_mtx);
        for (uint32_t i = 0; i < s->loaded_dll_count; ++i) {
            uint32_t db = s->loaded_dlls[i].image_base;
            uint32_t ds = s->loaded_dlls[i].image_size;
            if (entry_va >= db && entry_va < db + ds) {
                mod_base = db;
                break;
            }
        }
        pthread_mutex_unlock(&s->api_mtx);
    }
    if (!mod_base) return 0u;
    uint32_t data_rva = n_rd32(s, entry_va);
    return data_rva ? (mod_base + data_rva) : 0u;
}
static uint32_t sh_GetFileAttributesA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char win_path[512];
    n_rd_cstr(s, a[0], win_path, sizeof(win_path));
    const char *rel = strip_win_drive_prefix(win_path);
    char abs_path[1024];
    if (zc_vfs_resolve_file(s->game_root, rel, abs_path, sizeof(abs_path))) return 0x80u;
    if (zc_vfs_resolve_dir(s->game_root, rel, abs_path, sizeof(abs_path))) return 0x10u;
    s->threads[c->thread_idx].last_error = 2u;
    return 0xFFFFFFFFu;
}
static void unix_sec_to_filetime(uint64_t sec, uint32_t *out_lo, uint32_t *out_hi) {
    uint64_t ft = (11644473600ULL + sec) * 10000000ULL;
    *out_lo = (uint32_t)(ft & 0xFFFFFFFFULL);
    *out_hi = (uint32_t)(ft >> 32);
}
static uint32_t sh_GetFileAttributesExA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[0] || !a[2] || !va_ok(s, a[2], 36u)) {
        s->threads[c->thread_idx].last_error = 87u;
        return 0u;
    }
    char win_path[512];
    n_rd_cstr(s, a[0], win_path, sizeof(win_path));
    const char *rel = strip_win_drive_prefix(win_path);
    char abs_path[1024];
    uint32_t attrs = 0;
    if (zc_vfs_resolve_file(s->game_root, rel, abs_path, sizeof(abs_path))) {
        attrs = 0x80u;
    } else if (zc_vfs_resolve_dir(s->game_root, rel, abs_path, sizeof(abs_path))) {
        attrs = 0x10u;
    } else {
        s->threads[c->thread_idx].last_error = 2u;
        return 0u;
    }
    struct stat st;
    if (stat(abs_path, &st) != 0) {
        s->threads[c->thread_idx].last_error = 2u;
        return 0u;
    }
    uint8_t fad[36];
    memset(fad, 0, sizeof(fad));
    uint32_t ft_lo = 0, ft_hi = 0;
    unix_sec_to_filetime((uint64_t)(st.st_mtime > 0 ? st.st_mtime : 0), &ft_lo, &ft_hi);
    zc_wr32(fad, 0x00u, attrs);
    zc_wr32(fad, 0x04u, ft_lo); zc_wr32(fad, 0x08u, ft_hi);
    zc_wr32(fad, 0x0Cu, ft_lo); zc_wr32(fad, 0x10u, ft_hi);
    zc_wr32(fad, 0x14u, ft_lo); zc_wr32(fad, 0x18u, ft_hi);
    uint64_t fsz = (attrs & 0x10u) ? 0ULL : (uint64_t)(st.st_size > 0 ? st.st_size : 0);
    zc_wr32(fad, 0x1Cu, (uint32_t)(fsz >> 32));
    zc_wr32(fad, 0x20u, (uint32_t)(fsz & 0xFFFFFFFFULL));
    n_wr_bytes(s, a[2], fad, sizeof(fad));
    return 1u;
}
static int win32_wildcard_match_ci(const char *pat, const char *str) {
    if (!pat || !str) return 0;
    if (strcmp(pat, "*.*") == 0 || strcmp(pat, "*") == 0) return 1;
    const char *p = pat, *s = str;
    const char *star_p = NULL, *star_s = NULL;
    while (*s) {
        if (*p == '*') {
            star_p = p++;
            star_s = s;
        } else if (*p == '?' || tolower((unsigned char)*p) == tolower((unsigned char)*s)) {
            p++;
            s++;
        } else if (star_p) {
            p = star_p + 1;
            s = ++star_s;
        } else {
            return 0;
        }
    }
    while (*p == '*') p++;
    /* On Windows, trailing ".*" in pattern also matches names with no dot (e.g. "foo*.*") */
    if (*p == '\0') return 1;
    if (strcmp(p, ".*") == 0 || strcmp(p, ".") == 0) return 1;
    return 0;
}
static void write_win32_find_data_a(ZcWin32Native *s, uint32_t dst_va, const ZcNativeFindItem *it) {
    uint8_t fd[320];
    memset(fd, 0, sizeof(fd));
    uint32_t ft_lo = 0, ft_hi = 0;
    unix_sec_to_filetime(it->mtime_sec, &ft_lo, &ft_hi);
    zc_wr32(fd, 0x00u, it->attrs);
    zc_wr32(fd, 0x04u, ft_lo); zc_wr32(fd, 0x08u, ft_hi);
    zc_wr32(fd, 0x0Cu, ft_lo); zc_wr32(fd, 0x10u, ft_hi);
    zc_wr32(fd, 0x14u, ft_lo); zc_wr32(fd, 0x18u, ft_hi);
    zc_wr32(fd, 0x1Cu, (uint32_t)(it->size >> 32));
    zc_wr32(fd, 0x20u, (uint32_t)(it->size & 0xFFFFFFFFULL));
    snprintf((char *)(fd + 0x2Cu), 260, "%s", it->name);
    n_wr_bytes(s, dst_va, fd, sizeof(fd));
}
static uint32_t sh_FindFirstFileA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[0] || !a[1] || !va_ok(s, a[1], 320u)) {
        s->threads[c->thread_idx].last_error = 87u;
        return 0xFFFFFFFFu;
    }
    char win_pat[512];
    n_rd_cstr(s, a[0], win_pat, sizeof(win_pat));
    const char *rel = strip_win_drive_prefix(win_pat);
    char rel_norm[512];
    snprintf(rel_norm, sizeof(rel_norm), "%s", rel);
    for (char *p = rel_norm; *p; ++p) if (*p == '\\') *p = '/';
    char *slash = strrchr(rel_norm, '/');
    char dir_rel[512], pat[260];
    if (slash) {
        size_t dlen = (size_t)(slash - rel_norm);
        if (dlen >= sizeof(dir_rel)) dlen = sizeof(dir_rel) - 1u;
        memcpy(dir_rel, rel_norm, dlen);
        dir_rel[dlen] = '\0';
        snprintf(pat, sizeof(pat), "%s", slash + 1);
    } else {
        dir_rel[0] = '\0';
        snprintf(pat, sizeof(pat), "%s", rel_norm);
    }
    if (!pat[0]) {
        s->threads[c->thread_idx].last_error = 2u;
        return 0xFFFFFFFFu;
    }

    char abs_dir[1024];
    if (!zc_vfs_resolve_dir(s->game_root, dir_rel, abs_dir, sizeof(abs_dir))) {
        s->threads[c->thread_idx].last_error = 2u;
        return 0xFFFFFFFFu;
    }

    DIR *d = opendir(abs_dir);
    if (!d) {
        s->threads[c->thread_idx].last_error = 2u;
        return 0xFFFFFFFFu;
    }

    ZcNativeFindItem *items = NULL;
    uint32_t cnt = 0, cap = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.' &&
            (ent->d_name[1] == '\0' || (ent->d_name[1] == '.' && ent->d_name[2] == '\0'))) {
            continue;
        }
        if (!win32_wildcard_match_ci(pat, ent->d_name)) continue;
        if (cnt >= cap) {
            uint32_t ncap = cap ? cap * 2u : 32u;
            ZcNativeFindItem *tmp = (ZcNativeFindItem *)realloc(items, (size_t)ncap * sizeof(ZcNativeFindItem));
            if (!tmp) break;
            items = tmp;
            cap = ncap;
        }
        ZcNativeFindItem *it = &items[cnt++];
        memset(it, 0, sizeof(*it));
        snprintf(it->name, sizeof(it->name), "%s", ent->d_name);
        char full[1280];
        snprintf(full, sizeof(full), "%s/%s", abs_dir, ent->d_name);
        struct stat st;
        if (stat(full, &st) == 0) {
            it->attrs = S_ISDIR(st.st_mode) ? 0x10u : 0x80u;
            it->size  = S_ISDIR(st.st_mode) ? 0ULL : (uint64_t)(st.st_size > 0 ? st.st_size : 0);
            it->mtime_sec = (uint64_t)(st.st_mtime > 0 ? st.st_mtime : 0);
        } else {
            it->attrs = (ent->d_type == DT_DIR) ? 0x10u : 0x80u;
        }
    }
    closedir(d);

    if (cnt == 0) {
        free(items);
        s->threads[c->thread_idx].last_error = 2u;
        return 0xFFFFFFFFu;
    }

    pthread_mutex_lock(&s->api_mtx);
    uint32_t fslot = ZC_MAX_NATIVE_FINDS;
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_FINDS; ++i) {
        if (!s->find_entries[i].in_use) { fslot = i; break; }
    }
    if (fslot >= ZC_MAX_NATIVE_FINDS) {
        pthread_mutex_unlock(&s->api_mtx);
        free(items);
        s->threads[c->thread_idx].last_error = 8u;
        return 0xFFFFFFFFu;
    }
    s->find_entries[fslot].in_use = 1;
    s->find_entries[fslot].items = items;
    s->find_entries[fslot].count = cnt;
    s->find_entries[fslot].pos = 1u;
    pthread_mutex_unlock(&s->api_mtx);

    write_win32_find_data_a(s, a[1], &items[0]);
    uint32_t h = alloc_handle(s, ZC_NHK_FIND, NULL, win_pat, fslot, 0);
    if (!h) {
        pthread_mutex_lock(&s->api_mtx);
        free(s->find_entries[fslot].items);
        memset(&s->find_entries[fslot], 0, sizeof(s->find_entries[fslot]));
        pthread_mutex_unlock(&s->api_mtx);
        return 0xFFFFFFFFu;
    }
    return h;
}
static uint32_t sh_FindNextFileA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[1] || !va_ok(s, a[1], 320u)) return 0u;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    uint32_t fslot = (e && e->kind == ZC_NHK_FIND) ? e->val : ZC_MAX_NATIVE_FINDS;
    if (fslot >= ZC_MAX_NATIVE_FINDS || !s->find_entries[fslot].in_use) {
        pthread_mutex_unlock(&s->api_mtx);
        s->threads[c->thread_idx].last_error = 6u;
        return 0u;
    }
    ZcNativeFindEntry *fe = &s->find_entries[fslot];
    if (fe->pos >= fe->count) {
        pthread_mutex_unlock(&s->api_mtx);
        s->threads[c->thread_idx].last_error = 18u; /* ERROR_NO_MORE_FILES */
        return 0u;
    }
    ZcNativeFindItem item = fe->items[fe->pos++];
    pthread_mutex_unlock(&s->api_mtx);
    write_win32_find_data_a(s, a[1], &item);
    return 1u;
}
static uint32_t sh_FindClose(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    if (e && e->kind == ZC_NHK_FIND) {
        uint32_t fslot = e->val;
        if (fslot < ZC_MAX_NATIVE_FINDS && s->find_entries[fslot].in_use) {
            free(s->find_entries[fslot].items);
            memset(&s->find_entries[fslot], 0, sizeof(s->find_entries[fslot]));
        }
        memset(e, 0, sizeof(*e));
    }
    pthread_mutex_unlock(&s->api_mtx);
    return 1u;
}
static uint32_t sh_GetFileSize(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp) return 0xFFFFFFFFu;
    long cur = ftell(fp); fseek(fp, 0, SEEK_END); long sz = ftell(fp); fseek(fp, cur, SEEK_SET);
    if (a[1]) n_wr32(s, a[1], 0);
    return (uint32_t)sz;
}
static uint32_t sh_GetFileSizeEx(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp) return 0;
    long cur = ftell(fp); fseek(fp, 0, SEEK_END); long sz = ftell(fp); fseek(fp, cur, SEEK_SET);
    if (sz < 0) return 0;
    if (a[1] && va_ok(s, a[1], 8)) zc_wr64(s->arena.base, a[1], (uint64_t)sz);
    return 1u;
}
static uint32_t sh_SetFilePointer(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp) return 0xFFFFFFFFu;
    int whence = (a[3] == 1u) ? SEEK_CUR : (a[3] == 2u ? SEEK_END : SEEK_SET);
    fseek(fp, (int32_t)a[1], whence);
    return (uint32_t)ftell(fp);
}
static uint32_t sh_SetFilePointerEx(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp) return 0;
    int64_t dist = (int64_t)(((uint64_t)a[2] << 32) | a[1]);
    int whence = (a[4] == 1u) ? SEEK_CUR : (a[4] == 2u ? SEEK_END : SEEK_SET);
    if (fseek(fp, (long)dist, whence) != 0) return 0;
    long pos = ftell(fp);
    if (pos < 0) return 0;
    if (a[3] && va_ok(s, a[3], 8)) zc_wr64(s->arena.base, a[3], (uint64_t)pos);
    return 1u;
}
static uint32_t sh_ReadFile(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp || !va_ok(s, a[1], a[2])) return 0;
    size_t got = fread(arena_ptr(s, a[1]), 1, a[2], fp);
    if (a[3]) n_wr32(s, a[3], (uint32_t)got);
    return 1u;
}
static uint32_t sh_WriteFile(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] == 0x102u || a[0] == 0x103u) {
        if (a[3]) n_wr32(s, a[3], a[2]);
        return 1u;
    }
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp || !va_ok(s, a[1], a[2])) return 0;
    size_t put = fwrite(arena_ptr(s, a[1]), 1, a[2], fp);
    if (a[3]) n_wr32(s, a[3], (uint32_t)put);
    return 1u;
}
static uint32_t sh_WriteConsoleW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[3] && va_ok(s, a[3], 4)) n_wr32(s, a[3], a[2]);
    return 1u;
}
static uint32_t sh_ReturnInvalidHandle(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 0xFFFFFFFFu;
}
static uint32_t sh_CloseHandle(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t free_map_va = 0u;
    int is_save_commit = 0;
    char commit_path[1024] = "";
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    if (e) {
        if (e->kind == ZC_NHK_FILE && e->fp) {
            if (e->extra == 1u && s->last_save_dialog_path[0] != '\0') {
                is_save_commit = 1;
                snprintf(commit_path, sizeof(commit_path), "%s", s->last_save_dialog_path);
            }
            fclose(e->fp);
        }
        else if (e->kind == ZC_NHK_MAPPING && e->val < ZC_MAX_NATIVE_MAPPINGS &&
                 s->mappings[e->val].in_use) {
            ZcNativeMappingEntry *m = &s->mappings[e->val];
            if (m->handle_refs > 0u) m->handle_refs--;
            if (m->handle_refs == 0u && m->view_refs == 0u) {
                free_map_va = m->guest_va;
                memset(m, 0, sizeof(*m));
            }
        }
        else if (e->kind == ZC_NHK_FIND && e->val < ZC_MAX_NATIVE_FINDS && s->find_entries[e->val].in_use) {
            free(s->find_entries[e->val].items);
            memset(&s->find_entries[e->val], 0, sizeof(s->find_entries[e->val]));
        }
        else if (e->kind == ZC_NHK_EVENT && e->val < ZC_MAX_NATIVE_EVENTS) {
            pthread_mutex_destroy(&s->event_entries[e->val].mtx);
            pthread_cond_destroy(&s->event_entries[e->val].cond);
            s->event_entries[e->val].in_use = 0;
        }
        else if (e->kind == ZC_NHK_THREAD && e->val > 0 && e->val < ZC_MAX_NATIVE_THREADS) {
            s->threads[e->val].handle_closed = 1;
        }
        memset(e, 0, sizeof(*e));
    }
    pthread_mutex_unlock(&s->api_mtx);
    if (free_map_va) zc_win32_native_guest_free(s, free_map_va);
    if (is_save_commit && commit_path[0] && s->save_dialog_cb.on_save_file_committed) {
        s->save_dialog_cb.on_save_file_committed(commit_path, s->save_dialog_cb.user_data);
    }
    return 1u;
}
static uint32_t sh_GetCurrentDirectoryA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    const char *dir = "C:\\Games\\Zuma";
    size_t len = strlen(dir);
    if (a[0] > len && a[1]) n_wr_bytes(s, a[1], dir, len + 1u);
    return (uint32_t)len;
}
static uint32_t sh_CreateDirectoryA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char win_path[512];
    n_rd_cstr(s, a[0], win_path, sizeof(win_path));
    const char *rel = strip_win_drive_prefix(win_path);
    char abs_path[1024];
    if (zc_vfs_resolve_dir(s->game_root, rel, abs_path, sizeof(abs_path))) {
        set_last_error(s, c, 183u); /* ERROR_ALREADY_EXISTS */
        return 0u;
    }
    if (!build_game_abs_path(s, win_path, abs_path, sizeof(abs_path))) {
        set_last_error(s, c, 3u);
        return 0u;
    }
    if (mkdir(abs_path, 0775) == 0) {
        zc_vfs_invalidate_cache();
        set_last_error(s, c, 0u);
        return 1u;
    }
    set_last_error(s, c, (errno == EEXIST) ? 183u : 3u);
    return 0u;
}
static uint32_t sh_DeleteFileA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char win_path[512];
    n_rd_cstr(s, a[0], win_path, sizeof(win_path));
    const char *rel = strip_win_drive_prefix(win_path);
    char abs_path[1024];
    if (!zc_vfs_resolve_file(s->game_root, rel, abs_path, sizeof(abs_path)) &&
        !build_game_abs_path(s, win_path, abs_path, sizeof(abs_path))) {
        set_last_error(s, c, 2u);
        return 0u;
    }
    if (unlink(abs_path) == 0) {
        zc_vfs_invalidate_cache();
        set_last_error(s, c, 0u);
        return 1u;
    }
    set_last_error(s, c, 2u);
    return 0u;
}
static uint32_t sh_RemoveDirectoryA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char win_path[512];
    n_rd_cstr(s, a[0], win_path, sizeof(win_path));
    const char *rel = strip_win_drive_prefix(win_path);
    char abs_path[1024];
    if (!zc_vfs_resolve_dir(s->game_root, rel, abs_path, sizeof(abs_path)) &&
        !build_game_abs_path(s, win_path, abs_path, sizeof(abs_path))) {
        set_last_error(s, c, 2u);
        return 0u;
    }
    if (rmdir(abs_path) == 0) {
        zc_vfs_invalidate_cache();
        set_last_error(s, c, 0u);
        return 1u;
    }
    set_last_error(s, c, 3u);
    return 0u;
}
static uint32_t sh_CopyFileA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char src_win[512], dst_win[512];
    n_rd_cstr(s, a[0], src_win, sizeof(src_win));
    n_rd_cstr(s, a[1], dst_win, sizeof(dst_win));
    uint32_t fail_if_exists = a[2];
    const char *src_rel = strip_win_drive_prefix(src_win);
    const char *dst_rel = strip_win_drive_prefix(dst_win);
    char src_abs[1024], dst_abs[1024];
    if (!zc_vfs_resolve_file(s->game_root, src_rel, src_abs, sizeof(src_abs))) {
        set_last_error(s, c, 2u);
        return 0u;
    }
    int dst_exists = zc_vfs_resolve_file(s->game_root, dst_rel, dst_abs, sizeof(dst_abs));
    if (fail_if_exists && dst_exists) {
        set_last_error(s, c, 80u); /* ERROR_FILE_EXISTS */
        return 0u;
    }
    if (!dst_exists && !build_game_abs_path(s, dst_win, dst_abs, sizeof(dst_abs))) {
        set_last_error(s, c, 3u);
        return 0u;
    }
    ensure_parent_dirs(dst_abs);
    FILE *fi = fopen(src_abs, "rb");
    if (!fi) { set_last_error(s, c, 2u); return 0u; }
    FILE *fo = fopen(dst_abs, "wb");
    if (!fo) { fclose(fi); set_last_error(s, c, 5u); return 0u; }
    uint8_t buf[32768];
    size_t n;
    int ok = 1;
    while ((n = fread(buf, 1, sizeof(buf), fi)) > 0) {
        if (fwrite(buf, 1, n, fo) != n) { ok = 0; break; }
    }
    if (ferror(fi) || fflush(fo) != 0) ok = 0;
    fclose(fo);
    fclose(fi);
    if (!ok) {
        unlink(dst_abs);
        set_last_error(s, c, 5u);
        return 0u;
    }
    zc_vfs_invalidate_cache();
    set_last_error(s, c, 0u);
    return 1u;
}
static uint32_t sh_MoveFileExA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char src_win[512], dst_win[512];
    n_rd_cstr(s, a[0], src_win, sizeof(src_win));
    if (!a[1]) {
        /* MOVEFILE_DELAY_UNTIL_REBOOT delete not applicable in sandbox */
        set_last_error(s, c, 0u);
        return 1u;
    }
    n_rd_cstr(s, a[1], dst_win, sizeof(dst_win));
    uint32_t flags = a[2];
    const char *src_rel = strip_win_drive_prefix(src_win);
    const char *dst_rel = strip_win_drive_prefix(dst_win);
    char src_abs[1024], dst_abs[1024];
    if (!zc_vfs_resolve_file(s->game_root, src_rel, src_abs, sizeof(src_abs))) {
        set_last_error(s, c, 2u);
        return 0u;
    }
    int dst_exists = zc_vfs_resolve_file(s->game_root, dst_rel, dst_abs, sizeof(dst_abs));
    if (dst_exists && !(flags & 0x1u /* MOVEFILE_REPLACE_EXISTING */)) {
        set_last_error(s, c, 183u /* ERROR_ALREADY_EXISTS */);
        return 0u;
    }
    if (!dst_exists && !build_game_abs_path(s, dst_win, dst_abs, sizeof(dst_abs))) {
        set_last_error(s, c, 3u);
        return 0u;
    }
    ensure_parent_dirs(dst_abs);
    if (rename(src_abs, dst_abs) == 0) {
        zc_vfs_invalidate_cache();
        set_last_error(s, c, 0u);
        return 1u;
    }
    set_last_error(s, c, 5u);
    return 0u;
}
static uint32_t sh_MoveFileA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    uint32_t ex_args[3] = { a[0], a[1], 0u };
    return sh_MoveFileExA(s, c, ex_args, r);
}
static uint32_t sh_CompareFileTime(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0] || !a[1] || !va_ok(s, a[0], 8u) || !va_ok(s, a[1], 8u)) return 0u;
    uint64_t t1 = zc_rd64(s->arena.base, a[0]);
    uint64_t t2 = zc_rd64(s->arena.base, a[1]);
    if (t1 < t2) return 0xFFFFFFFFu;
    if (t1 > t2) return 1u;
    return 0u;
}
static uint32_t sh_GetFileTime(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp) { set_last_error(s, c, 6u); return 0u; }
    struct stat st;
    if (fstat(fileno(fp), &st) != 0) { set_last_error(s, c, 6u); return 0u; }
    uint32_t fts[3][2];
    unix_sec_to_filetime((uint64_t)(st.st_ctime > 0 ? st.st_ctime : 0), &fts[0][0], &fts[0][1]);
    unix_sec_to_filetime((uint64_t)(st.st_atime > 0 ? st.st_atime : 0), &fts[1][0], &fts[1][1]);
    unix_sec_to_filetime((uint64_t)(st.st_mtime > 0 ? st.st_mtime : 0), &fts[2][0], &fts[2][1]);
    for (int i = 0; i < 3; ++i) {
        if (a[1 + i] && va_ok(s, a[1 + i], 8u)) {
            n_wr_bytes(s, a[1 + i], fts[i], 8u);
        }
    }
    return 1u;
}
static uint32_t sh_FlushFileBuffers(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (fp) fflush(fp);
    return 1u;
}
static uint32_t sh_SetEndOfFile(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp) { set_last_error(s, c, 6u); return 0u; }
    fflush(fp);
    off_t pos = ftello(fp);
    if (pos < 0 || ftruncate(fileno(fp), pos) != 0) {
        set_last_error(s, c, 5u);
        return 0u;
    }
    return 1u;
}
static uint32_t sh_IsBadPtr(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t lp = a[0], ucb = a[1];
    if (ucb == 0u) return 0u;
    if (lp < 0x10000u || (uint64_t)lp + (uint64_t)ucb > ZC_ARENA_SIZE) return 1u;
    uint32_t start_chunk = lp >> 16;
    uint32_t end_chunk = (lp + ucb - 1u) >> 16;
    for (uint32_t ch = start_chunk; ch <= end_chunk; ++ch) {
        if (!s->arena.committed[ch]) return 1u;
    }
    return 0u;
}
static uint32_t sh_IsBadStringPtrA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t lp = a[0], maxc = a[1];
    if (maxc == 0u) return 0u;
    if (lp < 0x10000u || lp >= ZC_ARENA_SIZE) return 1u;
    uint32_t lim = maxc;
    if (lim > ZC_ARENA_SIZE - lp) lim = (uint32_t)(ZC_ARENA_SIZE - lp);
    for (uint32_t i = 0; i < lim; ++i) {
        uint32_t va = lp + i;
        if (!s->arena.committed[va >> 16]) return 1u;
        if (s->arena.base[va] == 0u) return 0u;
    }
    return 0u;
}
static uint32_t sh_IsBadCodePtr(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t lp = a[0];
    return (lp < 0x10000u || !va_ok(s, lp, 1u)) ? 1u : 0u;
}

/* ---- SEH: RaiseException & RtlUnwind ---- */
static void ensure_seh_buffers(ZcWin32Native *s) {
    if (s->seh_exrec_va) return;
    s->seh_exrec_va = zc_win32_native_guest_alloc(s, 128);
    s->seh_ctx_va   = zc_win32_native_guest_alloc(s, 768);
    s->seh_disp_va  = zc_win32_native_guest_alloc(s, 16);
}

static uint32_t sh_RaiseException(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    uint8_t er[80] = {0}, ctx[716] = {0};
    uint32_t nparams = a[2] > 15u ? 15u : a[2];
    memcpy(er + 0x00, &a[0], 4);
    memcpy(er + 0x04, &a[1], 4);
    memcpy(er + 0x0C, &r, 4);
    memcpy(er + 0x10, &nparams, 4);
    if (nparams > 0 && a[3]) n_rd_bytes(s, a[3], er + 0x14, nparams * 4u);

    uint32_t orig_esp = c->esp;
    uint32_t ctx_flags = 0x10007u, eflags = zc_pack_eflags(c);
    memcpy(ctx + 0x00, &ctx_flags, 4);
    memcpy(ctx + 0x9C, &c->edi, 4);
    memcpy(ctx + 0xA0, &c->esi, 4);
    memcpy(ctx + 0xA4, &c->ebx, 4);
    memcpy(ctx + 0xB4, &c->ebp, 4);
    memcpy(ctx + 0xB8, &r, 4);
    memcpy(ctx + 0xC0, &eflags, 4);
    memcpy(ctx + 0xC4, &orig_esp, 4);

    uint32_t seh_base = (orig_esp - 864u) & ~15u;
    uint32_t exrec_va = seh_base;
    uint32_t disp_va  = seh_base + 80u;
    uint32_t guard_va = seh_base + 96u;
    uint32_t ctx_va   = seh_base + 112u;
    uint8_t zero16[16] = {0};
    n_wr_bytes(s, exrec_va, er, sizeof(er));
    n_wr_bytes(s, disp_va, zero16, sizeof(zero16));
    n_wr_bytes(s, ctx_va, ctx, sizeof(ctx));
    s->seh_exrec_va = exrec_va;
    s->seh_ctx_va   = ctx_va;
    s->seh_disp_va  = disp_va;

    uint32_t frame = n_rd32(s, c->teb_va);
    while (frame != 0xFFFFFFFFu && frame != 0u && !c->stop_flag) {
        uint32_t handler = n_rd32(s, frame + 4u);
        uint32_t next_frame = n_rd32(s, frame);
        if (!handler) break;
        uint32_t orig_fs0 = n_rd32(s, c->teb_va);
        n_wr32(s, guard_va + 0u, orig_fs0);
        n_wr32(s, guard_va + 4u, 0u);
        n_wr32(s, guard_va + 8u, frame);
        n_wr32(s, c->teb_va, guard_va);
        c->esp = seh_base;
        uint32_t hargs[4] = { exrec_va, frame, ctx_va, disp_va };
        uint32_t disp = call_guest_sync(s, c, handler, 0, 4, hargs);
        if (c->esp > seh_base || disp == 0u) {
            return 0u;
        }
        n_wr32(s, c->teb_va, orig_fs0);
        c->esp = orig_esp;
        frame = next_frame;
    }
    c->esp = orig_esp;
    if (!c->stop_flag) {
        uint32_t caller_va = (c->ebp && va_ok(s, c->ebp + 4u, 4u)) ? n_rd32(s, c->ebp + 4u) : 0u;
        ZC_LOGW(TAG, "Uncaught SEH exception 0x%08x @ ret=0x%08x caller=0x%08x", a[0], r, caller_va);
    }
    return 0u;
}

static uint32_t sh_RtlUnwind(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    ensure_seh_buffers(s);
    uint32_t target_frame = a[0];
    uint32_t exrec = a[2] ? a[2] : s->seh_exrec_va;
    uint32_t flags = n_rd32(s, exrec + 4u) | 2u; /* EH_UNWINDING */
    n_wr32(s, exrec + 4u, flags);

    uint32_t frame = n_rd32(s, c->teb_va);
    while (frame != 0xFFFFFFFFu && frame != 0u && frame != target_frame && !c->stop_flag) {
        uint32_t next_frame = n_rd32(s, frame);
        uint32_t handler = n_rd32(s, frame + 4u);
        n_wr32(s, c->teb_va, next_frame);
        if (handler) {
            uint32_t hargs[4] = { exrec, frame, s->seh_ctx_va, s->seh_disp_va };
            call_guest_sync(s, c, handler, 0, 4, hargs);
        }
        frame = next_frame;
    }
    return a[3];
}

/* ---- MSVCRT ---- */
static void ensure_msvcrt_globals(ZcWin32Native *s) {
    pthread_mutex_lock(&s->api_mtx);
    if (!s->msvcrt_errno_va) {
        s->msvcrt_errno_va = zc_win32_native_guest_alloc(s, 64);
        s->msvcrt_iob_va   = zc_win32_native_guest_alloc(s, 512);
        s->msvcrt_mbcur_va = zc_win32_native_guest_alloc(s, 16);
        uint32_t one = 1u;
        n_wr_bytes(s, s->msvcrt_mbcur_va, &one, 4);
        if (s->msvcrt_errno_va) {
            /* +0x04=argc(1), +0x14="Zuma.exe", +0x20=argv[], +0x28=&argv */
            n_wr32(s, s->msvcrt_errno_va + 0x04u, 1u);
            n_wr_bytes(s, s->msvcrt_errno_va + 0x14u, "Zuma.exe", 9u);
            uint32_t argv0 = s->msvcrt_errno_va + 0x14u;
            uint32_t argvp = s->msvcrt_errno_va + 0x20u;
            n_wr32(s, s->msvcrt_errno_va + 0x20u, argv0);
            n_wr32(s, s->msvcrt_errno_va + 0x24u, 0u);
            n_wr32(s, s->msvcrt_errno_va + 0x28u, argvp);
        }
    }
    pthread_mutex_unlock(&s->api_mtx);
}

static uint32_t sh_msvcrt_initterm(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t cur = a[0], end = a[1];
    while (cur < end && !c->stop_flag) {
        uint32_t fn = n_rd32(s, cur);
        cur += 4u;
        if (fn != 0u) call_guest_sync(s, c, fn, 0, 0, NULL);
    }
    return 0;
}
static uint32_t sh_msvcrt_initterm_e(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t cur = a[0], end = a[1];
    while (cur < end && !c->stop_flag) {
        uint32_t fn = n_rd32(s, cur);
        cur += 4u;
        if (fn != 0u) {
            uint32_t rc = call_guest_sync(s, c, fn, 0, 0, NULL);
            if (rc != 0u) return rc;
        }
    }
    return 0;
}
static uint32_t sh_msvcrt_p_argc(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; ensure_msvcrt_globals(s); return s->msvcrt_errno_va + 0x04u;
}
static uint32_t sh_msvcrt_p_argv(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; ensure_msvcrt_globals(s); return s->msvcrt_errno_va + 0x28u;
}
static uint32_t sh_msvcrt_p_commode(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; ensure_msvcrt_globals(s); return s->msvcrt_errno_va + 0x0Cu;
}
static uint32_t sh_msvcrt_p_fmode(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; ensure_msvcrt_globals(s); return s->msvcrt_errno_va + 0x10u;
}
static uint32_t sh_msvcrt_init_narrow_env(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; ensure_msvcrt_globals(s); return s->msvcrt_errno_va + 0x2Cu;
}
static uint32_t sh_msvcrt_acrt_iob_func(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r; ensure_msvcrt_globals(s);
    uint32_t idx = (a[0] < 8u) ? a[0] : 0u;
    return s->msvcrt_iob_va + idx * 64u;
}
static uint32_t sh_msvcrt_init_onexit_table(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] && va_ok(s, a[0], 12u)) memset(arena_ptr(s, a[0]), 0, 12u);
    return 0u;
}
static uint32_t sh_msvcrt_malloc(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r; return zc_win32_native_guest_alloc(s, a[0] ? a[0] : 1u);
}
static uint32_t sh_msvcrt_calloc(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    uint32_t tot = a[0] * a[1];
    uint32_t ha[3] = {0x10000001u, 0x08u, tot ? tot : 1u};
    return sh_HeapAlloc(s, c, ha, r);
}
static uint32_t sh_msvcrt_realloc(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    uint32_t hra[4] = {0x10000001u, 0x08u, a[0], a[1]};
    return sh_HeapReAlloc(s, c, hra, r);
}
static uint32_t sh_msvcrt_free(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0]) zc_win32_native_guest_free(s, a[0]);
    return 0u;
}
static uint32_t sh_msvcrt_memcpy(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] && a[1] && a[2] > 0 && va_ok(s, a[0], a[2]) && va_ok(s, a[1], a[2])) {
        memmove(arena_ptr(s, a[0]), arena_ptr(s, a[1]), a[2]);
    }
    return a[0];
}
static uint32_t sh_msvcrt_memset(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] && a[2] > 0 && va_ok(s, a[0], a[2])) {
        memset(arena_ptr(s, a[0]), (int)(a[1] & 0xFFu), a[2]);
    }
    return a[0];
}
static uint32_t sh_msvcrt_memcmp(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0] || !a[1] || a[2] == 0 || !va_ok(s, a[0], a[2]) || !va_ok(s, a[1], a[2])) return 0;
    return (uint32_t)memcmp(arena_ptr(s, a[0]), arena_ptr(s, a[1]), a[2]);
}
static uint32_t sh_msvcrt_strlen(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1)) return 0;
    return (uint32_t)strlen((const char *)arena_ptr(s, a[0]));
}
static uint32_t sh_msvcrt_strcmp(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1) || !va_ok(s, a[1], 1)) return 0;
    return (uint32_t)strcmp((const char *)arena_ptr(s, a[0]), (const char *)arena_ptr(s, a[1]));
}
static uint32_t sh_msvcrt_stricmp(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1) || !va_ok(s, a[1], 1)) return 0;
    return (uint32_t)strcasecmp((const char *)arena_ptr(s, a[0]), (const char *)arena_ptr(s, a[1]));
}
static uint32_t sh_msvcrt_strncmp(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1) || !va_ok(s, a[1], 1)) return 0;
    return (uint32_t)strncmp((const char *)arena_ptr(s, a[0]), (const char *)arena_ptr(s, a[1]), a[2]);
}
static uint32_t sh_msvcrt_strnicmp(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1) || !va_ok(s, a[1], 1)) return 0;
    return (uint32_t)strncasecmp((const char *)arena_ptr(s, a[0]), (const char *)arena_ptr(s, a[1]), a[2]);
}
static uint32_t sh_msvcrt_strcpy(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (va_ok(s, a[0], 1) && va_ok(s, a[1], 1)) {
        strcpy((char *)arena_ptr(s, a[0]), (const char *)arena_ptr(s, a[1]));
    }
    return a[0];
}
static uint32_t sh_msvcrt_strdup(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1)) return 0;
    const char *src = (const char *)arena_ptr(s, a[0]);
    size_t len = strlen(src) + 1u;
    uint32_t p = zc_win32_native_guest_alloc(s, (uint32_t)len);
    if (p) memcpy(arena_ptr(s, p), src, len);
    return p;
}
static uint32_t sh_msvcrt_strchr(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1)) return 0;
    const char *base = (const char *)arena_ptr(s, a[0]);
    const char *f = strchr(base, (int)(a[1] & 0xFFu));
    return f ? (a[0] + (uint32_t)(f - base)) : 0u;
}
static uint32_t sh_msvcrt_strrchr(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1)) return 0;
    const char *base = (const char *)arena_ptr(s, a[0]);
    const char *f = strrchr(base, (int)(a[1] & 0xFFu));
    return f ? (a[0] + (uint32_t)(f - base)) : 0u;
}
static uint32_t sh_msvcrt_strstr(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1) || !va_ok(s, a[1], 1)) return 0;
    const char *base = (const char *)arena_ptr(s, a[0]);
    const char *f = strstr(base, (const char *)arena_ptr(s, a[1]));
    return f ? (a[0] + (uint32_t)(f - base)) : 0u;
}
static uint32_t sh_msvcrt_errno(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; ensure_msvcrt_globals(s); return s->msvcrt_errno_va;
}
static uint32_t sh_msvcrt_piob(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; ensure_msvcrt_globals(s); return s->msvcrt_iob_va;
}
static size_t format_guest_printf(ZcWin32Native *s, char *out, size_t out_cap,
                                  uint32_t fmt_va, const uint32_t *direct_args,
                                  uint32_t max_direct, uint32_t va_list_va) {
    if (!out || out_cap == 0u) return 0u;
    out[0] = '\0';
    if (!fmt_va || !va_ok(s, fmt_va, 1u)) return 0u;

    char fmt[512];
    n_rd_cstr(s, fmt_va, fmt, sizeof(fmt));

    size_t oi = 0u;
    uint32_t ai = 0u;
    #define NEXT_U32() ((va_list_va != 0u) ? (ai++, n_rd32(s, va_list_va + (ai - 1u) * 4u)) \
                                           : (ai < max_direct ? direct_args[ai++] : 0u))

    for (size_t fi = 0; fmt[fi] && oi + 1u < out_cap; ++fi) {
        if (fmt[fi] != '%' || !fmt[fi + 1]) {
            out[oi++] = fmt[fi];
            continue;
        }
        char spec[32];
        size_t si = 0u;
        spec[si++] = '%';
        fi++;
        while (fmt[fi] && si + 2u < sizeof(spec) &&
               (fmt[fi] == '-' || fmt[fi] == '+' || fmt[fi] == ' ' || fmt[fi] == '#' || fmt[fi] == '0')) {
            spec[si++] = fmt[fi++];
        }
        if (fmt[fi] == '*') {
            int w = (int32_t)NEXT_U32();
            int wn = snprintf(spec + si, sizeof(spec) - si, "%d", w);
            if (wn > 0) si += (size_t)wn;
            fi++;
        } else {
            while (fmt[fi] >= '0' && fmt[fi] <= '9' && si + 2u < sizeof(spec)) spec[si++] = fmt[fi++];
        }
        if (fmt[fi] == '.' && si + 2u < sizeof(spec)) {
            spec[si++] = fmt[fi++];
            if (fmt[fi] == '*') {
                int p = (int32_t)NEXT_U32();
                int pn = snprintf(spec + si, sizeof(spec) - si, "%d", p);
                if (pn > 0) si += (size_t)pn;
                fi++;
            } else {
                while (fmt[fi] >= '0' && fmt[fi] <= '9' && si + 2u < sizeof(spec)) spec[si++] = fmt[fi++];
            }
        }
        int is_ll = 0;
        while ((fmt[fi] == 'l' || fmt[fi] == 'h') && si + 2u < sizeof(spec)) {
            if (fmt[fi] == 'l') is_ll++;
            if (fmt[fi] == 'l' && is_ll <= 2) spec[si++] = fmt[fi];
            fi++;
        }
        char conv = fmt[fi];
        if (!conv) break;
        if (conv == '%') {
            out[oi++] = '%';
            continue;
        }
        if (si + 2u < sizeof(spec)) {
            spec[si++] = conv;
            spec[si] = '\0';
        } else {
            snprintf(spec, sizeof(spec), "%%%c", conv);
        }

        int n = 0;
        size_t rem = out_cap - oi;
        if (conv == 's') {
            uint32_t str_va = NEXT_U32();
            if (!str_va || !va_ok(s, str_va, 1u)) {
                n = snprintf(out + oi, rem, "%s", "(null)");
            } else {
                char tmp[512];
                n_rd_cstr(s, str_va, tmp, sizeof(tmp));
                n = snprintf(out + oi, rem, spec, tmp);
            }
        } else if (conv == 'd' || conv == 'i') {
            if (is_ll >= 2) {
                uint32_t lo = NEXT_U32(), hi = NEXT_U32();
                int64_t v = (int64_t)(((uint64_t)hi << 32) | lo);
                n = snprintf(out + oi, rem, spec, (long long)v);
            } else {
                n = snprintf(out + oi, rem, spec, (int32_t)NEXT_U32());
            }
        } else if (conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o') {
            if (is_ll >= 2) {
                uint32_t lo = NEXT_U32(), hi = NEXT_U32();
                uint64_t v = ((uint64_t)hi << 32) | lo;
                n = snprintf(out + oi, rem, spec, (unsigned long long)v);
            } else {
                n = snprintf(out + oi, rem, spec, NEXT_U32());
            }
        } else if (conv == 'p') {
            uint32_t ptr_va = NEXT_U32();
            n = snprintf(out + oi, rem, "0x%08X", ptr_va);
        } else if (conv == 'c') {
            int ch = (int)(NEXT_U32() & 0xFFu);
            n = snprintf(out + oi, rem, "%c", ch);
        } else if (conv == 'f' || conv == 'F' || conv == 'e' || conv == 'E' || conv == 'g' || conv == 'G') {
            uint32_t lo = NEXT_U32(), hi = NEXT_U32();
            uint64_t bits = ((uint64_t)hi << 32) | lo;
            double dv = 0.0;
            memcpy(&dv, &bits, sizeof(dv));
            n = snprintf(out + oi, rem, spec, dv);
        } else {
            out[oi++] = conv;
            n = 0;
        }
        if (n > 0) {
            if ((size_t)n >= rem) {
                oi = out_cap - 1u;
                break;
            }
            oi += (size_t)n;
        }
    }
    #undef NEXT_U32
    out[oi] = '\0';
    return oi;
}
static uint32_t sh_msvcrt_strncpy(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] && a[1] && a[2] > 0 && va_ok(s, a[0], a[2]) && va_ok(s, a[1], 1u)) {
        uint8_t *dst = arena_ptr(s, a[0]);
        const uint8_t *src = arena_ptr(s, a[1]);
        uint32_t i = 0;
        for (; i < a[2] && src[i] != '\0'; ++i) {
            dst[i] = src[i];
        }
        for (; i < a[2]; ++i) {
            dst[i] = '\0';
        }
    }
    return a[0];
}
static uint32_t sh_msvcrt_strncat(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] && a[1] && a[2] > 0 && va_ok(s, a[0], 1u) && va_ok(s, a[1], 1u)) {
        char *dst = (char *)arena_ptr(s, a[0]);
        const char *src = (const char *)arena_ptr(s, a[1]);
        size_t dlen = strlen(dst);
        uint32_t i = 0;
        for (; i < a[2] && src[i] != '\0'; ++i) {
            if (!va_ok(s, a[0] + (uint32_t)dlen + i, 2u)) break;
            dst[dlen + i] = src[i];
        }
        dst[dlen + i] = '\0';
    }
    return a[0];
}
static uint32_t sh_msvcrt_pmbcur(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; ensure_msvcrt_globals(s); return s->msvcrt_mbcur_va;
}
static uint32_t sh_wsprintfA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r);
static uint32_t sh_msvcrt_snprintf(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0] || a[1] == 0u || !va_ok(s, a[0], a[1])) return 0u;
    char out[2048];
    size_t cap = a[1] < sizeof(out) ? (size_t)a[1] : sizeof(out);
    size_t written = format_guest_printf(s, out, cap, a[2], &a[3], 13u, 0u);
    n_wr_bytes(s, a[0], out, written + 1u);
    return (uint32_t)written;
}
static uint32_t sh_msvcrt_vsnprintf(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0] || a[1] == 0u || !va_ok(s, a[0], a[1])) return 0u;
    char out[2048];
    size_t cap = a[1] < sizeof(out) ? (size_t)a[1] : sizeof(out);
    size_t written = format_guest_printf(s, out, cap, a[2], NULL, 0u, a[3]);
    n_wr_bytes(s, a[0], out, written + 1u);
    return (uint32_t)written;
}
static FILE *lookup_guest_file_nolock(ZcWin32Native *s, uint32_t stream) {
    (void)s;
    if (stream < 0x1000u) return NULL;
    ZcNativeHandleEntry *e = lookup_handle_nolock(stream);
    return (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
}
static uint32_t sh_msvcrt_fprintf(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    char out[2048];
    size_t written = format_guest_printf(s, out, sizeof(out), a[1], &a[2], 14u, 0u);
    pthread_mutex_lock(&s->api_mtx);
    FILE *fp = lookup_guest_file_nolock(s, a[0]);
    if (fp && written > 0u) fwrite(out, 1, written, fp);
    pthread_mutex_unlock(&s->api_mtx);
    return (uint32_t)written;
}
static uint32_t sh_msvcrt_vfprintf(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    char out[2048];
    size_t written = format_guest_printf(s, out, sizeof(out), a[1], NULL, 0u, a[2]);
    pthread_mutex_lock(&s->api_mtx);
    FILE *fp = lookup_guest_file_nolock(s, a[0]);
    if (fp && written > 0u) fwrite(out, 1, written, fp);
    pthread_mutex_unlock(&s->api_mtx);
    return (uint32_t)written;
}
static uint32_t sh_msvcrt_stdio_common_vsprintf(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    /* x86 cdecl: uint64_t options (a[0..1]), char* buf (a[2]), size_t cnt (a[3]), char* fmt (a[4]), loc (a[5]), va (a[6]) */
    char out[2048];
    size_t cap = (a[2] && a[3] > 0u) ? (a[3] < sizeof(out) ? (size_t)a[3] : sizeof(out)) : sizeof(out);
    size_t written = format_guest_printf(s, out, cap, a[4], NULL, 0u, a[6]);
    if (a[2] && a[3] > 0u && va_ok(s, a[2], a[3])) {
        n_wr_bytes(s, a[2], out, written + 1u);
    }
    return (uint32_t)written;
}
static uint32_t sh_msvcrt_stdio_common_vfprintf(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    /* x86 cdecl: uint64_t options (a[0..1]), FILE* fp (a[2]), char* fmt (a[3]), loc (a[4]), va (a[5]) */
    char out[2048];
    size_t written = format_guest_printf(s, out, sizeof(out), a[3], NULL, 0u, a[5]);
    pthread_mutex_lock(&s->api_mtx);
    FILE *fp = lookup_guest_file_nolock(s, a[2]);
    if (fp && written > 0u) fwrite(out, 1, written, fp);
    pthread_mutex_unlock(&s->api_mtx);
    return (uint32_t)written;
}
static uint32_t sh_msvcrt_fputs(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0] || !va_ok(s, a[0], 1u)) return 0u;
    const char *str = (const char *)arena_ptr(s, a[0]);
    pthread_mutex_lock(&s->api_mtx);
    FILE *fp = lookup_guest_file_nolock(s, a[1]);
    if (fp) fputs(str, fp);
    pthread_mutex_unlock(&s->api_mtx);
    return 0u;
}
static uint32_t sh_msvcrt_fputc(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    int ch = (int)(a[0] & 0xFFu);
    pthread_mutex_lock(&s->api_mtx);
    FILE *fp = lookup_guest_file_nolock(s, a[1]);
    if (fp) fputc(ch, fp);
    pthread_mutex_unlock(&s->api_mtx);
    return (uint32_t)ch;
}
static uint32_t sh_msvcrt_fflush(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    FILE *fp = lookup_guest_file_nolock(s, a[0]);
    if (fp) fflush(fp);
    pthread_mutex_unlock(&s->api_mtx);
    return 0u;
}
static uint32_t sh_msvcrt_fopen(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    char p[512], mode[32];
    n_rd_cstr(s, a[0], p, sizeof(p));
    n_rd_cstr(s, a[1], mode, sizeof(mode));
    const char *rel = strip_win_drive_prefix(p);
    char abs[1024];
    FILE *fp = NULL;
    int is_write = (strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+')) ? 1 : 0;
    if (zc_vfs_resolve_file(s->game_root, rel, abs, sizeof(abs))) {
        fp = fopen(abs, mode);
    } else if (strchr(mode, 'w') || strchr(mode, 'a')) {
        snprintf(abs, sizeof(abs), "%s/%s", s->game_root, rel);
        for (char *q = abs; *q; ++q) if (*q == '\\') *q = '/';
        fp = fopen(abs, mode);
        if (fp && is_write) zc_vfs_invalidate_cache();
    }
    if (!fp) return 0;
    return alloc_handle(s, ZC_NHK_FILE, fp, abs, 0, 0);
}
static uint32_t sh_msvcrt_fread(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[3]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    uint64_t total = (uint64_t)a[1] * (uint64_t)a[2];
    if (!fp || a[1] == 0 || a[2] == 0 || total > 0x20000000ULL || !va_ok(s, a[0], (uint32_t)total)) return 0;
    return (uint32_t)fread(arena_ptr(s, a[0]), a[1], a[2], fp);
}
static uint32_t sh_msvcrt_fwrite(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[1] == 0 || a[2] == 0) return 0;
    uint64_t total = (uint64_t)a[1] * (uint64_t)a[2];
    if (total > 0x20000000ULL || !va_ok(s, a[0], (uint32_t)total)) return 0;
    if (s->msvcrt_iob_va && a[3] >= s->msvcrt_iob_va && a[3] < s->msvcrt_iob_va + 0x100u) {
        return a[2];
    }
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[3]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp) return 0;
    return (uint32_t)fwrite(arena_ptr(s, a[0]), a[1], a[2], fp);
}
static uint32_t sh_msvcrt_fgets(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    int32_t n = (int32_t)a[1];
    if (n <= 0 || !a[0] || !va_ok(s, a[0], (uint32_t)n)) return 0;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[2]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp) return 0;
    if ((uint32_t)n > 65536u) n = 65536;
    char stack_buf[4096];
    char *heap_buf = NULL;
    char *tmp = stack_buf;
    if ((size_t)n > sizeof(stack_buf)) {
        heap_buf = (char *)malloc((size_t)n);
        if (!heap_buf) return 0;
        tmp = heap_buf;
    }
    char *got = fgets(tmp, (int)n, fp);
    uint32_t ret = 0u;
    if (got) {
        size_t len = strlen(tmp);
        if (len >= (size_t)n) len = (size_t)n - 1u;
        n_wr_bytes(s, a[0], tmp, len + 1u);
        ret = a[0];
    }
    free(heap_buf);
    return ret;
}
static uint32_t sh_msvcrt_fclose(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    if (e && e->kind == ZC_NHK_FILE) {
        if (e->fp) fclose(e->fp);
        memset(e, 0, sizeof(*e));
    }
    pthread_mutex_unlock(&s->api_mtx);
    return 0;
}
static uint32_t sh_msvcrt_fseek(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp) return (uint32_t)-1;
    return (uint32_t)fseek(fp, (int32_t)a[1], (int)a[2]);
}
static uint32_t sh_msvcrt_ftell(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp) return (uint32_t)-1;
    return (uint32_t)ftell(fp);
}
static uint32_t sh_msvcrt_atoi(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1)) return 0;
    return (uint32_t)atoi((const char *)arena_ptr(s, a[0]));
}
static uint32_t sh_msvcrt_tolower(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return (uint32_t)tolower((int)(a[0] & 0xFFu));
}
static uint32_t sh_msvcrt_toupper(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return (uint32_t)toupper((int)(a[0] & 0xFFu));
}
static uint32_t sh_msvcrt_isalpha(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return isalpha((int)(a[0] & 0xFFu)) ? 1u : 0u;
}
static uint32_t sh_msvcrt_isdigit(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return isdigit((int)(a[0] & 0xFFu)) ? 1u : 0u;
}
static uint32_t sh_msvcrt_isalnum(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return isalnum((int)(a[0] & 0xFFu)) ? 1u : 0u;
}
static uint32_t sh_msvcrt_islower(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return islower((int)(a[0] & 0xFFu)) ? 1u : 0u;
}
static uint32_t sh_msvcrt_isupper(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return isupper((int)(a[0] & 0xFFu)) ? 1u : 0u;
}
static uint32_t sh_gdi32_SetDIBitsToDevice(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r;
    return a[8]; /* cLines */
}
static uint32_t sh_msvcrt_isspace(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return (uint32_t)isspace((int)(a[0] & 0xFFu));
}
static uint32_t sh_msvcrt_isxdigit(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r; return (uint32_t)isxdigit((int)(a[0] & 0xFFu));
}
static uint32_t sh_msvcrt_strtol(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1)) return 0;
    const char *base = (const char *)arena_ptr(s, a[0]);
    char *end = NULL;
    long v = strtol(base, &end, (int)a[2]);
    if (a[1] && end) n_wr32(s, a[1], a[0] + (uint32_t)(end - base));
    return (uint32_t)(int32_t)v;
}
static uint32_t sh_msvcrt_strtoul(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!va_ok(s, a[0], 1)) return 0;
    const char *base = (const char *)arena_ptr(s, a[0]);
    char *end = NULL;
    unsigned long v = strtoul(base, &end, (int)a[2]);
    if (a[1] && end) n_wr32(s, a[1], a[0] + (uint32_t)(end - base));
    return (uint32_t)v;
}
static uint32_t sh_msvcrt_memchr(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0] || a[2] == 0 || !va_ok(s, a[0], a[2])) return 0u;
    const uint8_t *base = arena_ptr(s, a[0]);
    const void *p = memchr(base, (int)(a[1] & 0xFFu), a[2]);
    return p ? (a[0] + (uint32_t)((const uint8_t *)p - base)) : 0u;
}
static uint32_t sh_msvcrt_wcslen(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0]) return 0u;
    uint32_t len = 0;
    while (len < 65536u && n_rd16(s, a[0] + len * 2u) != 0) len++;
    return len;
}
static uint32_t sh_msvcrt_ultoa(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    char out[64] = {0};
    int radix = (int)a[2];
    if (radix == 16) snprintf(out, sizeof(out), "%x", a[0]);
    else if (radix == 8) snprintf(out, sizeof(out), "%o", a[0]);
    else snprintf(out, sizeof(out), "%u", a[0]);
    if (a[1]) n_wr_bytes(s, a[1], out, strlen(out) + 1u);
    return a[1];
}
static uint32_t sh_msvcrt_rand_s(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    static uint32_t rng = 0x9E3779B9u;
    uint32_t v = __atomic_add_fetch(&rng, 0x9E3779B9u, __ATOMIC_RELAXED);
    v ^= v << 13; v ^= v >> 17; v ^= v << 5;
    if (a[0]) n_wr32(s, a[0], v);
    return 0u;
}
static uint32_t sh_msvcrt_localeconv(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    uint32_t lv = s->msvcrt_lconv_va;
    pthread_mutex_unlock(&s->api_mtx);
    if (!lv) {
        uint32_t dot = n_wr_static_cstr(s, ".");
        uint32_t empty = n_wr_static_cstr(s, "");
        uint32_t lc[12];
        lc[0] = dot;
        for (int i = 1; i < 12; ++i) lc[i] = empty;
        lv = n_wr_static_bytes(s, lc, sizeof(lc));
        s->msvcrt_lconv_va = lv;
    }
    return lv;
}
static uint32_t sh_msvcrt_srand(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    s->msvcrt_rand_state = a[0];
    s->msvcrt_rand_seeded = 1;
    pthread_mutex_unlock(&s->api_mtx);
    return 0u;
}
static uint32_t sh_msvcrt_rand(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    if (!s->msvcrt_rand_seeded) {
        s->msvcrt_rand_state = 1u;
        s->msvcrt_rand_seeded = 1;
    }
    s->msvcrt_rand_state = s->msvcrt_rand_state * 214013u + 2531011u;
    uint32_t out = (s->msvcrt_rand_state >> 16) & 0x7FFFu;
    pthread_mutex_unlock(&s->api_mtx);
    return out;
}
static uint32_t sh_msvcrt_atof(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    double v = (a[0] && va_ok(s, a[0], 1u)) ? strtod((const char *)arena_ptr(s, a[0]), NULL) : 0.0;
    if (c) {
        c->fpu_top = (c->fpu_top - 1) & 7;
        c->st[c->fpu_top] = v;
    }
    return 0u;
}
static double msvcrt_arg_f64(const uint32_t *a, int idx) {
    uint64_t bits = (uint64_t)a[idx] | ((uint64_t)a[idx + 1] << 32);
    double v = 0.0;
    memcpy(&v, &bits, sizeof(v));
    return v;
}
static uint32_t msvcrt_ret_f64(ZcCpu *c, double v) {
    if (c) {
        c->fpu_top = (c->fpu_top - 1) & 7;
        c->st[c->fpu_top] = v;
    }
    return 0u;
}
static uint32_t sh_msvcrt_tanh(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, tanh(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_sinh(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, sinh(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_cosh(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, cosh(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_ldexp(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, ldexp(msvcrt_arg_f64(a, 0), (int32_t)a[2])); }
static uint32_t sh_msvcrt_exp(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, exp(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_log(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, log(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_log10(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, log10(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_pow(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, pow(msvcrt_arg_f64(a, 0), msvcrt_arg_f64(a, 2))); }
static uint32_t sh_msvcrt_sin(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, sin(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_cos(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, cos(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_tan(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, tan(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_atan2(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, atan2(msvcrt_arg_f64(a, 0), msvcrt_arg_f64(a, 2))); }
static uint32_t sh_msvcrt_sqrt(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, sqrt(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_floor(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, floor(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_ceil(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, ceil(msvcrt_arg_f64(a, 0))); }
static uint32_t sh_msvcrt_fmod(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, fmod(msvcrt_arg_f64(a, 0), msvcrt_arg_f64(a, 2))); }
static uint32_t sh_msvcrt_fabs(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) { (void)s; (void)r; return msvcrt_ret_f64(c, fabs(msvcrt_arg_f64(a, 0))); }
static void qsort_sift_down(ZcWin32Native *s, ZcCpu *c, uint32_t base, uint8_t *arr,
                            uint8_t *tmp, uint32_t size, uint32_t compar,
                            uint32_t start, uint32_t count) {
    uint32_t root = start;
    while (root * 2u + 1u < count) {
        uint32_t child = root * 2u + 1u;
        if (child + 1u < count) {
            uint32_t cargs[2] = { base + child * size, base + (child + 1u) * size };
            if ((int32_t)call_guest_sync(s, c, compar, 0, 2, cargs) < 0) child++;
        }
        uint32_t cargs2[2] = { base + root * size, base + child * size };
        if ((int32_t)call_guest_sync(s, c, compar, 0, 2, cargs2) < 0) {
            memcpy(tmp, arr + (size_t)root * size, size);
            memcpy(arr + (size_t)root * size, arr + (size_t)child * size, size);
            memcpy(arr + (size_t)child * size, tmp, size);
            root = child;
        } else {
            break;
        }
    }
}
static uint32_t sh_msvcrt_qsort(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t base = a[0], nmemb = a[1], size = a[2], compar = a[3];
    if (!c || !base || !compar || nmemb <= 1u || nmemb > 100000u ||
        size == 0u || size > 4096u || !va_ok(s, base, nmemb * size)) {
        return 0u;
    }
    uint8_t tmp[4096];
    uint8_t *arr = arena_ptr(s, base);
    for (uint32_t start = nmemb / 2u; start > 0u; --start) {
        qsort_sift_down(s, c, base, arr, tmp, size, compar, start - 1u, nmemb);
    }
    for (uint32_t end = nmemb - 1u; end > 0u; --end) {
        memcpy(tmp, arr, size);
        memcpy(arr, arr + (size_t)end * size, size);
        memcpy(arr + (size_t)end * size, tmp, size);
        qsort_sift_down(s, c, base, arr, tmp, size, compar, 0u, end);
    }
    return 0u;
}
static uint32_t sh_msvcrt_warn_stub(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 0u;
}

static uint32_t sh_MulDiv(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r;
    int32_t den = (int32_t)a[2];
    if (den == 0) return 0xFFFFFFFFu;
    int64_t prod = (int64_t)(int32_t)a[0] * (int64_t)(int32_t)a[1];
    return (uint32_t)(int32_t)(prod / den);
}
static uint32_t sh_GetWindowsDirectoryA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    const char *wdir = "C:\\Windows";
    size_t len = strlen(wdir);
    if (a[0] && a[1] > len) n_wr_bytes(s, a[0], wdir, len + 1u);
    return (uint32_t)len;
}
static uint32_t sh_GetSystemDirectoryA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    const char *sdir = "C:\\Windows\\System32";
    size_t len = strlen(sdir);
    if (a[0] && a[1] > len) {
        n_wr_bytes(s, a[0], sdir, len + 1u);
        return (uint32_t)len;
    }
    return (uint32_t)(len + 1u);
}
static uint32_t sh_GetSystemInfo(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0]) return 0;
    uint32_t si[9] = {0, 4096u, 0x00010000u, 0x7FFEFFFFu, 0xFu, 4u, 586u, 65536u, 0x0006u};
    n_wr_bytes(s, a[0], si, sizeof(si));
    return 0;
}
static uint32_t sh_VirtualQuery(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[1] || a[2] < 28u) return 0;
    uint32_t mbi[7] = {a[0] & ~0xFFFu, a[0] & ~0xFFFu, 0x40u, 0x00100000u, 0x1000u, 0x40u, 0x00020000u};
    n_wr_bytes(s, a[1], mbi, sizeof(mbi));
    return 28u;
}
static uint32_t sh_VirtualProtect(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    /* Whenever guest asks to make executable memory writable (or modifies code),
     * mark exact bytes [lpAddress .. lpAddress + dwSize) as dynamically patched. */
    uint32_t addr = a[0], sz = a[1], prot = a[2];
    if (sz > 0 && addr < 0x7F000000u) {
        if ((prot & 0xCCu) != 0u) { /* PAGE_READWRITE / WRITECOPY / EXECUTE_READWRITE / EXECUTE_WRITECOPY */
            zc_arena_mark_patched(&s->arena, addr, sz);
        }
        zc_jit_invalidate_range(addr, sz);
    }
    if (a[3]) n_wr32(s, a[3], 0x40u);
    return 1u;
}
static uint32_t sh_FlushInstructionCache(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r;
    if (a[2] > 0 && a[1] < 0x7F000000u) {
        zc_aot_loader_invalidate_range(a[1], a[2]);
    }
    zc_jit_invalidate_range(a[1], a[2]);
    return 1u;
}
static uint32_t sh_GetFullPathNameA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    char in_p[256], out_p[320];
    n_rd_cstr(s, a[0], in_p, sizeof(in_p));
    snprintf(out_p, sizeof(out_p), "C:\\Games\\Zuma\\%s", in_p);
    size_t len = strlen(out_p);
    if (a[2] && a[1] > len) {
        n_wr_bytes(s, a[2], out_p, len + 1u);
        if (a[3]) {
            const char *sl = strrchr(out_p, '\\');
            n_wr32(s, a[3], a[2] + (uint32_t)(sl ? (sl + 1 - out_p) : 0));
        }
    }
    return (uint32_t)len;
}

/* ---- ZUMARES.DLL Unwrapper ---- */
static uint32_t compute_zumares_oep_key(const char *game_root) {
    char zr_path[1024];
    if (!zc_vfs_resolve_file(game_root, "zumares.dll", zr_path, sizeof(zr_path))) return 0;
    FILE *fp = fopen(zr_path, "rb");
    if (!fp) return 0;
    fseek(fp, 0, SEEK_END); long fsz = ftell(fp); fseek(fp, 0, SEEK_SET);
    if (fsz <= 0 || fsz > 1024 * 1024) { fclose(fp); return 0; }
    uint8_t *buf = (uint8_t *)malloc((size_t)fsz);
    if (!buf) { fclose(fp); return 0; }
    size_t got = fread(buf, 1, (size_t)fsz, fp);
    fclose(fp);
    uint32_t key = 0;
    if (got > 0x100 && buf[0] == 'M' && buf[1] == 'Z') {
        uint32_t pe_off = zc_rd32(buf, 0x3Cu);
        if (pe_off + 24u < got) {
            uint16_t nsec = zc_rd16(buf, pe_off + 6u);
            uint16_t opt = zc_rd16(buf, pe_off + 20u);
            size_t sec_off = (size_t)pe_off + 24u + opt;
            for (uint16_t i = 0; i < nsec && sec_off + (size_t)i * 40u + 40u <= got; ++i) {
                const uint8_t *sh = buf + sec_off + (size_t)i * 40u;
                uint32_t va = zc_rd32(sh, 12), rsz = zc_rd32(sh, 16), rptr = zc_rd32(sh, 20);
                if (0x6000u >= va && 0x6000u < va + rsz) {
                    size_t off = (size_t)rptr + (0x6000u - va);
                    while (off < got && buf[off] != 0) {
                        key = (key >> 24) | (key << 8) | (uint32_t)buf[off];
                        off++;
                    }
                    break;
                }
            }
        }
    }
    free(buf);
    return key;
}
static uint32_t skip_guest_cstr_list(const ZcWin32Native *s, uint32_t p, int list_mode) {
    if (!list_mode) {
        for (int i = 0; i < 1024; ++i) {
            uint8_t ch = zc_rd8(s->arena.base, p++);
            if (ch == 0) break;
        }
        return p;
    }
    for (int outer = 0; outer < 1024; ++outer) {
        if (zc_rd8(s->arena.base, p) == 0) return p + 1u;
        p = skip_guest_cstr_list(s, p, 0);
    }
    return p;
}
static uint32_t sh_ZumaRes_DoMessage(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t param2 = a[1];
    uint32_t key = compute_zumares_oep_key(s->game_root);
    if (param2 != 0 && key != 0) {
        uint32_t p = param2 + 4u;
        p = skip_guest_cstr_list(s, p, 0);
        p = skip_guest_cstr_list(s, p, 0);
        p = skip_guest_cstr_list(s, p, 1);
        p = skip_guest_cstr_list(s, p, 1);
        uint32_t mode = n_rd32(s, p); p += 4u;
        if (mode != 0 && mode != 1) p += 4u;
        uint32_t enc_oep = n_rd32(s, p);
        uint32_t real_oep = enc_oep ^ key;
        ZC_LOGI(TAG, "ZUMARES!DoMessage unwrapped real CRT OEP = 0x%08x", real_oep);
        c->esp = ZC_GUEST_STACK_TOP;
        n_wr32(s, c->esp, ZC_GUEST_EXIT_SENTINEL);
        c->eip = real_oep;
    }
    return 0;
}

/* ---- USER32 / Windowing ---- */
static int n_strcasestr_ci(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    size_t nlen = strlen(needle);
    for (size_t i = 0; hay[i]; ++i) {
        size_t j = 0;
        while (j < nlen && hay[i + j]) {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a += ('a' - 'A');
            if (b >= 'A' && b <= 'Z') b += ('a' - 'A');
            if (a != b) break;
            ++j;
        }
        if (j == nlen) return 1;
    }
    return 0;
}

void zc_win32_native_record_crash(ZcWin32Native *s, ZcCpu *c,
                                  const char *title, const char *summary, const char *details) {
    if (!s) return;
    const char *ttl = (title && title[0]) ? title : "Fatal Error";
    const char *sum = (summary && summary[0]) ? summary : "An unexpected error occurred.";
    const char *det = (details && details[0]) ? details : "";

    snprintf(s->crash_title, sizeof(s->crash_title), "%s", ttl);
    snprintf(s->crash_summary, sizeof(s->crash_summary), "%s", sum);

    if (s->game_root[0]) {
        snprintf(s->crash_path, sizeof(s->crash_path), "%s/crash.txt", s->game_root);
    } else {
        snprintf(s->crash_path, sizeof(s->crash_path), "crash.txt");
    }

    const char *plat = ZC_PLATFORM_NAME " (Native " ZC_ARCH_NAME " Runner)";

    size_t pos = 0;
    size_t cap = sizeof(s->crash_text);
    pos += (size_t)snprintf(s->crash_text + pos, (pos < cap) ? (cap - pos) : 0,
        "Zuma Deluxe - Fatal Error Report\n"
        "Platform: %s\n"
        "Error: %s\n"
        "Summary: %s\n",
        plat, s->crash_title, s->crash_summary);
    if (det[0] && pos < cap) {
        pos += (size_t)snprintf(s->crash_text + pos, cap - pos, "Details: %s\n", det);
    }
    if (c && pos < cap) {
        uint32_t eflags = 0x00000202u
                        | (c->cf ? 0x0001u : 0u)
                        | (c->pf ? 0x0004u : 0u)
                        | (c->af ? 0x0010u : 0u)
                        | (c->zf ? 0x0040u : 0u)
                        | (c->sf ? 0x0080u : 0u)
                        | (c->df ? 0x0400u : 0u)
                        | (c->of ? 0x0800u : 0u);
        pos += (size_t)snprintf(s->crash_text + pos, cap - pos,
            "\nGuest CPU State:\n"
            "  EIP=%08X  ESP=%08X  EBP=%08X  EFlags=%08X\n"
            "  EAX=%08X  EBX=%08X  ECX=%08X  EDX=%08X\n"
            "  ESI=%08X  EDI=%08X\n",
            c->eip, c->esp, c->ebp, eflags,
            c->eax, c->ebx, c->ecx, c->edx, c->esi, c->edi);
    }
    if (pos < cap) {
        pos += (size_t)snprintf(s->crash_text + pos, cap - pos,
            "\nRuntime Stats:\n"
            "  Frames Presented: %llu\n"
            "  Total API Calls:  %llu\n"
            "  Last Halt Reason: %s\n"
            "  Loaded DLLs (%u):\n",
            (unsigned long long)s->frames_presented,
            (unsigned long long)s->stats.total_api_calls,
            s->stats.last_halt_reason[0] ? s->stats.last_halt_reason : "(none)",
            s->loaded_dll_count);
    }
    for (uint32_t i = 0; i < s->loaded_dll_count && pos < cap; ++i) {
        pos += (size_t)snprintf(s->crash_text + pos, cap - pos,
                                "    - %s (base=0x%08X)\n",
                                s->loaded_dlls[i].module_name, s->loaded_dlls[i].image_base);
    }
    if (s->missing_api_count > 0 && pos < cap) {
        pos += (size_t)snprintf(s->crash_text + pos, cap - pos,
                                "\nMissing APIs (%u):\n", s->missing_api_count);
        for (uint32_t i = 0; i < s->missing_api_count && i < 12 && pos < cap; ++i) {
            pos += (size_t)snprintf(s->crash_text + pos, cap - pos,
                                    "    - %s\n", s->missing_apis[i]);
        }
    }

    FILE *fp = fopen(s->crash_path, "wb");
    if (fp) {
        fwrite(s->crash_text, 1, strlen(s->crash_text), fp);
        fclose(fp);
    }
    s->crash_pending = 1;
    ZC_LOGE(TAG, "Crash recorded -> %s (%s: %s)", s->crash_path, s->crash_title, s->crash_summary);
}

static uint32_t messagebox_common(ZcWin32Native *s, ZcCpu *c, const char *text,
                                  const char *cap, uint32_t flags) {
    ZC_LOGI(TAG, "MessageBox(\"%s\", \"%s\", flags=0x%X)", cap, text, flags);
    int is_fatal = ((flags & 0xF0u) == 0x10u) ||
                   n_strcasestr_ci(cap, "Fatal") ||
                   n_strcasestr_ci(cap, "Error") ||
                   n_strcasestr_ci(cap, "Exception") ||
                   n_strcasestr_ci(text, "Fatal") ||
                   n_strcasestr_ci(text, "Exception") ||
                   n_strcasestr_ci(text, "Failed to");
    if (is_fatal) {
        const char *ttl = cap[0] ? cap : "Fatal Error";
        const char *msg = text[0] ? text : "Application reported a fatal error.";
        snprintf(s->stats.last_halt_reason, sizeof(s->stats.last_halt_reason),
                 "%s: %s", ttl, msg);
        zc_win32_native_record_crash(s, c, ttl, msg, "Intercepted Zuma.exe MessageBox fatal error.");
        s->stats.exit_requested = 1;
        s->stats.exit_code = 1;
        if (c) c->stop_flag = 1;
        zc_win32_native_signal_stop(s);
    }
    return 1u;
}
static uint32_t sh_MessageBoxA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char text[1024] = {0}, cap[128] = {0};
    if (a[1]) n_rd_cstr(s, a[1], text, sizeof(text));
    if (a[2]) n_rd_cstr(s, a[2], cap, sizeof(cap));
    return messagebox_common(s, c, text, cap, a[3]);
}
static uint32_t sh_MessageBoxW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char text[1024] = {0}, cap[128] = {0};
    if (a[1]) n_rd_wstr_ascii(s, a[1], text, sizeof(text));
    if (a[2]) n_rd_wstr_ascii(s, a[2], cap, sizeof(cap));
    return messagebox_common(s, c, text, cap, a[3]);
}
static uint32_t find_wndproc_for_class(const ZcWin32Native *s, const char *cls_name) {
    for (uint32_t i = 0; i < s->wnd_class_count; ++i) {
        if (strcasecmp(s->wnd_classes[i].name, cls_name) == 0) return s->wnd_classes[i].wndproc;
    }
    return 0;
}
static uint32_t sh_RegisterClassCommon(ZcWin32Native *s, uint32_t wc_va, int is_ex) {
    if (!wc_va) return 0;
    uint32_t wndproc = n_rd32(s, wc_va + (is_ex ? 8u : 4u));
    uint32_t name_ptr = n_rd32(s, wc_va + (is_ex ? 40u : 36u));
    char cls_name[96];
    if (name_ptr > 0xFFFFu) n_rd_cstr(s, name_ptr, cls_name, sizeof(cls_name));
    else snprintf(cls_name, sizeof(cls_name), "#%u", name_ptr);
    pthread_mutex_lock(&s->api_mtx);
    if (s->wnd_class_count < ZC_MAX_WND_CLASSES) {
        ZcNativeWndClass *wc = &s->wnd_classes[s->wnd_class_count++];
        snprintf(wc->name, sizeof(wc->name), "%s", cls_name);
        wc->wndproc = wndproc;
    }
    uint32_t atom = 0xC000u + s->wnd_class_count;
    pthread_mutex_unlock(&s->api_mtx);
    return atom;
}
static uint32_t sh_RegisterClassA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r; return sh_RegisterClassCommon(s, a[0], 0);
}
static uint32_t sh_RegisterClassExA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r; return sh_RegisterClassCommon(s, a[0], 1);
}
static uint32_t resolve_caller_tid(const ZcWin32Native *s, const ZcCpu *c) {
    uint32_t main_tid = (s && s->threads[0].tid) ? s->threads[0].tid : 1001u;
    if (s && c && c->thread_idx < ZC_MAX_NATIVE_THREADS && s->threads[c->thread_idx].tid) {
        return s->threads[c->thread_idx].tid;
    }
    return main_tid;
}

static uint32_t resolve_hwnd_owner_tid(ZcWin32Native *s, uint32_t hwnd) {
    uint32_t main_tid = (s && s->threads[0].tid) ? s->threads[0].tid : 1001u;
    if (!s || !hwnd || hwnd == s->main_hwnd) return main_tid;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(hwnd);
    uint32_t tid = (e && e->kind == ZC_NHK_HWND && e->extra) ? e->extra : main_tid;
    pthread_mutex_unlock(&s->api_mtx);
    return tid;
}

static uint32_t create_window_common(ZcWin32Native *s, ZcCpu *c,
                                     const char *cls, const char *title, const uint32_t *a) {
    uint32_t wndproc = find_wndproc_for_class(s, cls);
    uint32_t owner_tid = resolve_caller_tid(s, c);
    uint32_t hwnd = alloc_handle(s, ZC_NHK_HWND, NULL, title, wndproc, owner_tid);
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(hwnd);
    if (e) { e->exstyle = a[0]; e->style = a[3]; e->ctrl_id = a[9]; }
    if ((int32_t)a[6] >= 320 || strcasecmp(cls, "MainWindow") == 0) {
        s->main_hwnd = hwnd;
        s->main_wndproc = wndproc;
        if (a[6] >= 320u && a[6] <= 2048u && a[7] >= 240u && a[7] <= 2048u) {
            s->mode_w = a[6];
            s->mode_h = a[7];
        }
#ifndef __ANDROID__
        int want_fs = ((a[3] & 0x00C00000u) == 0u) ? 1 : 0;
        if (want_fs != s->guest_fullscreen) {
            s->guest_fullscreen = want_fs;
            s->guest_fullscreen_gen++;
        }
#endif
    }
    pthread_mutex_unlock(&s->api_mtx);
    s->stats.winmain_reached = 1;
    ZC_LOGI(TAG, "CreateWindowEx(\"%s\", \"%s\", %ux%u, wndproc=0x%08x, tid=%u)", cls, title, a[6], a[7], wndproc, owner_tid);
    return hwnd;
}
static uint32_t sh_CreateWindowExA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char cls[128] = {0}, title[128] = {0};
    if (a[1] > 0xFFFFu) n_rd_cstr(s, a[1], cls, sizeof(cls));
    else snprintf(cls, sizeof(cls), "#%u", a[1]);
    if (a[2]) n_rd_cstr(s, a[2], title, sizeof(title));
    return create_window_common(s, c, cls, title, a);
}
static uint32_t sh_CreateWindowExW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    char cls[128] = {0}, title[128] = {0};
    if (a[1] > 0xFFFFu) n_rd_wstr_ascii(s, a[1], cls, sizeof(cls));
    else snprintf(cls, sizeof(cls), "#%u", a[1]);
    if (a[2]) n_rd_wstr_ascii(s, a[2], title, sizeof(title));
    return create_window_common(s, c, cls, title, a);
}

static void enqueue_window_msg_ex(ZcWin32Native *s, uint32_t hwnd, uint32_t target_tid,
                                  uint32_t message, uint32_t wparam, uint32_t lparam) {
    if (!s) return;
    if (target_tid == 0u) {
        target_tid = resolve_hwnd_owner_tid(s, hwnd);
    }
    pthread_mutex_lock(&s->msg_mtx);
    uint32_t next_tail = (s->msg_tail + 1u) % ZC_MSG_QUEUE_CAP;
    if (next_tail != s->msg_head) {
        ZcNativeGuestMsg *m = &s->msg_queue[s->msg_tail];
        m->hwnd = hwnd;
        m->target_tid = target_tid;
        m->message = message;
        m->wparam = wparam;
        m->lparam = lparam;
        m->time_ms = (uint32_t)(zc_time_now_sec() * 1000.0);
        m->pt_x = s->cursor_x;
        m->pt_y = s->cursor_y;
        s->msg_tail = next_tail;
        pthread_cond_broadcast(&s->msg_cond);
    }
    pthread_mutex_unlock(&s->msg_mtx);
}

static void enqueue_window_msg(ZcWin32Native *s, uint32_t hwnd, uint32_t message,
                               uint32_t wparam, uint32_t lparam) {
    enqueue_window_msg_ex(s, hwnd ? hwnd : (s ? s->main_hwnd : 0u), 0u, message, wparam, lparam);
}

static uint32_t sh_SetWindowLongA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    if (!e || e->kind != ZC_NHK_HWND) { pthread_mutex_unlock(&s->api_mtx); return 0u; }
    uint32_t old = 0u;
    switch ((int32_t)a[1]) {
        case -4:  old = e->val; e->val = a[2]; if (a[0] == s->main_hwnd) s->main_wndproc = a[2]; break;
        case -21: old = e->userdata; e->userdata = a[2]; break;
        case -16:
            old = e->style;
            e->style = a[2];
#ifndef __ANDROID__
            if (a[0] == s->main_hwnd) {
                int want_fs = ((a[2] & 0x00C00000u) == 0u) ? 1 : 0;
                if (want_fs != s->guest_fullscreen) {
                    s->guest_fullscreen = want_fs;
                    s->guest_fullscreen_gen++;
                }
            }
#endif
            break;
        case -20: old = e->exstyle; e->exstyle = a[2]; break;
        case -12: old = e->ctrl_id; e->ctrl_id = a[2]; break;
        case -6:  old = s->main_image.image_base ? s->main_image.image_base : 0x00400000u; break;
        default:  break;
    }
    pthread_mutex_unlock(&s->api_mtx);
    return old;
}
static uint32_t sh_GetWindowLongA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    uint32_t out = 0u;
    if (e && e->kind == ZC_NHK_HWND) {
        switch ((int32_t)a[1]) {
            case -4:  out = e->val; break;
            case -21: out = e->userdata; break;
            case -16: out = e->style; break;
            case -20: out = e->exstyle; break;
            case -12: out = e->ctrl_id; break;
            case -6:  out = s->main_image.image_base ? s->main_image.image_base : 0x00400000u; break;
            default:  out = 0u; break;
        }
    }
    pthread_mutex_unlock(&s->api_mtx);
    return out;
}
static uint32_t sh_ShowWindow(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] == s->main_hwnd && a[1] != 0) {
        enqueue_window_msg(s, a[0], 0x001Cu, 1u, 0u);
        enqueue_window_msg(s, a[0], 0x0006u, 1u, 0u);
        enqueue_window_msg(s, a[0], 0x0007u, 0u, 0u);
        enqueue_window_msg(s, a[0], 0x000Fu, 0u, 0u);
    }
    return 1u;
}
static uint32_t sh_GetLastInputInfo(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0]) return 0u;
    n_wr32(s, a[0] + 4u, (uint32_t)(zc_time_now_sec() * 1000.0));
    return 1u;
}
static uint32_t sh_GetClientRect(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[1]) return 0;
    uint32_t rc[4] = {0, 0, s->mode_w ? s->mode_w : 640u, s->mode_h ? s->mode_h : 480u};
    n_wr_bytes(s, a[1], rc, sizeof(rc));
    return 1u;
}
static uint32_t sh_GetCursorPos(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0]) return 0;
    int32_t pt[2] = {s->cursor_x, s->cursor_y};
    n_wr_bytes(s, a[0], pt, sizeof(pt));
    return 1u;
}
static int is_supported_url(const char *url) {
    if (!url || !url[0]) return 0;
    return (strncasecmp(url, "http://", 7) == 0 ||
            strncasecmp(url, "https://", 8) == 0 ||
            strncasecmp(url, "mailto:", 7) == 0);
}
static int queue_open_url(ZcWin32Native *s, const char *url) {
    if (!s || !is_supported_url(url)) return 0;
    pthread_mutex_lock(&s->api_mtx);
    snprintf(s->pending_open_url, sizeof(s->pending_open_url), "%s", url);
    s->pending_open_url_ready = 1;
    pthread_mutex_unlock(&s->api_mtx);
    ZC_LOGI(TAG, "ShellExecute queued URL: %s", s->pending_open_url);
    return 1;
}
static uint32_t sh_ShellExecuteA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    char file_buf[1024], param_buf[1024];
    file_buf[0] = '\0'; param_buf[0] = '\0';
    if (a[2]) n_rd_cstr(s, a[2], file_buf, sizeof(file_buf));
    if (a[3]) n_rd_cstr(s, a[3], param_buf, sizeof(param_buf));
    int queued = 0;
    if (is_supported_url(file_buf)) queued = queue_open_url(s, file_buf);
    else if (is_supported_url(param_buf)) queued = queue_open_url(s, param_buf);
    if (queued && s->main_hwnd != 0u) {
        enqueue_window_msg(s, s->main_hwnd, 0x001Cu, 0u, 0u);
        enqueue_window_msg(s, s->main_hwnd, 0x001Cu, 1u, 0u);
    }
    return 33u; /* HINSTANCE > 32 = success */
}
static uint32_t sh_ShellExecuteW(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    char file_buf[1024], param_buf[1024];
    file_buf[0] = '\0'; param_buf[0] = '\0';
    if (a[2]) n_rd_wstr_ascii(s, a[2], file_buf, sizeof(file_buf));
    if (a[3]) n_rd_wstr_ascii(s, a[3], param_buf, sizeof(param_buf));
    int queued = 0;
    if (is_supported_url(file_buf)) queued = queue_open_url(s, file_buf);
    else if (is_supported_url(param_buf)) queued = queue_open_url(s, param_buf);
    if (queued && s->main_hwnd != 0u) {
        enqueue_window_msg(s, s->main_hwnd, 0x001Cu, 0u, 0u);
        enqueue_window_msg(s, s->main_hwnd, 0x001Cu, 1u, 0u);
    }
    return 33u;
}
static uint32_t sh_LoadCursorA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r;
    uint32_t lp = a[1];
    if (lp != 0u && lp < 0x10000u) return 0xC0000000u | lp;
    return 0xC0007F00u; /* IDC_ARROW */
}
static uint32_t sh_CreateCursor(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r;
    pthread_mutex_lock(&s->cursor_mtx);
    s->create_cursor_seq++;
    uint32_t seq = s->create_cursor_seq;
    pthread_mutex_unlock(&s->cursor_mtx);
    return 0xC0010000u | (seq & 0xFFFFu);
}
static uint32_t sh_CreateDIBSection(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t pbmi_va = a[1];
    uint32_t ppv_va  = a[3];
    if (!pbmi_va || !zc_arena_is_va_committed(&s->arena, pbmi_va + 15u)) return 0;
    int32_t bi_w   = (int32_t)zc_rd32(s->arena.base, pbmi_va + 4u);
    int32_t bi_h   = (int32_t)zc_rd32(s->arena.base, pbmi_va + 8u);
    uint16_t bi_bc = zc_rd16(s->arena.base, pbmi_va + 14u);
    int top_down = (bi_h < 0) ? 1 : 0;
    int32_t h = (bi_h < 0) ? -bi_h : bi_h;
    uint32_t bpp = (bi_bc == 0u) ? 32u : (uint32_t)bi_bc;
    if (bi_w <= 0 || h <= 0 || bi_w > 512 || h > 512) return 0;

    uint32_t row_bytes = (((uint32_t)bi_w * bpp + 31u) / 32u) * 4u;
    uint32_t sz = row_bytes * (uint32_t)h;
    uint32_t bits_va = zc_win32_native_guest_alloc(s, sz);
    if (!bits_va || !zc_arena_is_va_committed(&s->arena, bits_va + sz - 1u)) return 0;
    memset(s->arena.base + bits_va, 0, sz);

    if (ppv_va != 0u && zc_arena_is_va_committed(&s->arena, ppv_va + 3u)) {
        zc_wr32(s->arena.base, ppv_va, bits_va);
    }

    uint32_t handle = 0;
    pthread_mutex_lock(&s->cursor_mtx);
    int free_idx = -1;
    for (int i = 0; i < 32; ++i) {
        if (!s->dib_sections[i].in_use) { free_idx = i; break; }
    }
    if (free_idx >= 0) {
        s->dib_sections[free_idx].in_use   = 1;
        handle = 0xD1B00001u + (uint32_t)free_idx;
        s->dib_sections[free_idx].handle   = handle;
        s->dib_sections[free_idx].w        = bi_w;
        s->dib_sections[free_idx].h        = h;
        s->dib_sections[free_idx].top_down = top_down;
        s->dib_sections[free_idx].bits_va  = bits_va;
    }
    pthread_mutex_unlock(&s->cursor_mtx);
    return handle ? handle : 1u;
}
static uint32_t sh_DeleteObject(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t obj = a[0];
    uint32_t free_bits_va = 0u;
    if ((obj & 0xFFFF0000u) == 0xD1B00000u) {
        pthread_mutex_lock(&s->cursor_mtx);
        for (int i = 0; i < 32; ++i) {
            if (s->dib_sections[i].in_use && s->dib_sections[i].handle == obj) {
                free_bits_va = s->dib_sections[i].bits_va;
                s->dib_sections[i].bits_va = 0u;
                s->dib_sections[i].in_use = 0;
                break;
            }
        }
        pthread_mutex_unlock(&s->cursor_mtx);
        if (free_bits_va) zc_win32_native_guest_free(s, free_bits_va);
    }
    return 1;
}
static uint32_t sh_CreateIconIndirect(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t ii_va = a[0];
    if (!ii_va || !zc_arena_is_va_committed(&s->arena, ii_va + 19u)) return 0xC0010001u;
    int32_t hot_x = (int32_t)zc_rd32(s->arena.base, ii_va + 4u);
    int32_t hot_y = (int32_t)zc_rd32(s->arena.base, ii_va + 8u);
    uint32_t hbm_color = zc_rd32(s->arena.base, ii_va + 16u);

    uint32_t handle = 0;
    pthread_mutex_lock(&s->cursor_mtx);
    const ZcNativeDibSection *dib = NULL;
    for (int i = 0; i < 32; ++i) {
        if (s->dib_sections[i].in_use && s->dib_sections[i].handle == hbm_color) {
            dib = &s->dib_sections[i];
            break;
        }
    }
    if (dib && dib->w > 0 && dib->h > 0 && dib->w <= 128 && dib->h <= 128 &&
        dib->bits_va != 0u &&
        zc_arena_is_va_committed(&s->arena, dib->bits_va + (uint32_t)dib->w * (uint32_t)dib->h * 4u - 1u)) {
        int free_idx = -1;
        for (int i = 0; i < 32; ++i) {
            if (!s->custom_cursors[i].in_use) { free_idx = i; break; }
        }
        if (free_idx >= 0) {
            int32_t w = dib->w, h = dib->h;
            uint32_t *buf = (uint32_t *)malloc((size_t)w * (size_t)h * sizeof(uint32_t));
            if (buf) {
                const uint32_t *src = (const uint32_t *)(s->arena.base + dib->bits_va);
                for (int32_t y = 0; y < h; ++y) {
                    int32_t sy = dib->top_down ? y : (h - 1 - y);
                    const uint32_t *srow = src + (size_t)sy * (size_t)w;
                    uint32_t *drow = buf + (size_t)y * (size_t)w;
                    for (int32_t x = 0; x < w; ++x) {
                        uint32_t p = srow[x];
                        uint32_t pa = p >> 24;
                        if (pa == 0u) {
                            drow[x] = 0u;
                        } else if (pa == 255u) {
                            drow[x] = p;
                        } else {
                            uint32_t cr = (((p >> 16) & 0xFFu) * 255u + (pa >> 1)) / pa;
                            uint32_t cg = (((p >>  8) & 0xFFu) * 255u + (pa >> 1)) / pa;
                            uint32_t cb = (( p        & 0xFFu) * 255u + (pa >> 1)) / pa;
                            if (cr > 255u) cr = 255u;
                            if (cg > 255u) cg = 255u;
                            if (cb > 255u) cb = 255u;
                            drow[x] = (pa << 24) | (cr << 16) | (cg << 8) | cb;
                        }
                    }
                }
                if (hot_x < 0) hot_x = 0;
                if (hot_y < 0) hot_y = 0;
                if (hot_x >= w) hot_x = w - 1;
                if (hot_y >= h) hot_y = h - 1;
                handle = 0xC0020001u + (uint32_t)free_idx;
                s->custom_cursors[free_idx].in_use = 1;
                s->custom_cursors[free_idx].handle = handle;
                s->custom_cursors[free_idx].w      = w;
                s->custom_cursors[free_idx].h      = h;
                s->custom_cursors[free_idx].hot_x  = hot_x;
                s->custom_cursors[free_idx].hot_y  = hot_y;
                s->custom_cursors[free_idx].argb   = buf;
            }
        }
    }
    pthread_mutex_unlock(&s->cursor_mtx);
    return handle ? handle : 0xC0010001u;
}
static uint32_t sh_DestroyIcon(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    if ((h & 0xFFFF0000u) == 0xC0020000u) {
        pthread_mutex_lock(&s->cursor_mtx);
        for (int i = 0; i < 32; ++i) {
            if (s->custom_cursors[i].in_use && s->custom_cursors[i].handle == h) {
                free(s->custom_cursors[i].argb);
                s->custom_cursors[i].argb = NULL;
                s->custom_cursors[i].in_use = 0;
                break;
            }
        }
        pthread_mutex_unlock(&s->cursor_mtx);
    }
    return 1;
}
static uint32_t sh_SetCursor(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    pthread_mutex_lock(&s->cursor_mtx);
    if ((h & 0xFFFF0000u) == 0xC0020000u) {
        for (int i = 0; i < 32; ++i) {
            if (s->custom_cursors[i].in_use && s->custom_cursors[i].handle == h &&
                s->custom_cursors[i].argb != NULL) {
                size_t npx = (size_t)s->custom_cursors[i].w * (size_t)s->custom_cursors[i].h;
                memcpy(s->cursor_argb, s->custom_cursors[i].argb, npx * sizeof(uint32_t));
                s->cursor_w = s->custom_cursors[i].w;
                s->cursor_h = s->custom_cursors[i].h;
                s->cursor_hot_x = s->custom_cursors[i].hot_x;
                s->cursor_hot_y = s->custom_cursors[i].hot_y;
                s->cursor_has_custom = 1;
                s->cursor_mode = 3;
                s->cursor_gen++;
                break;
            }
        }
    } else {
        int sys_mode = 0;
        if (h == 0u) sys_mode = 5;                      /* hidden */
        else if (h == 0xC0007F01u) sys_mode = 2;        /* IDC_IBEAM */
        else if (h == 0xC0007F88u) sys_mode = 4;        /* IDC_NO */
        else if (h == 0xC0007F89u || (h & 0xFFFF0000u) == 0xC0010000u) sys_mode = 1; /* hand/drag */
        else sys_mode = 0;                              /* arrow */
        int had_custom = s->cursor_has_custom;
        s->cursor_has_custom = 0;
        s->last_sys_cursor_mode = sys_mode;
        if (had_custom || s->cursor_mode != sys_mode) {
            s->cursor_mode = sys_mode;
            s->cursor_gen++;
        }
    }
    pthread_mutex_unlock(&s->cursor_mtx);
    return h;
}
static uint32_t sh_GetMainHwnd(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r;
    return s->main_hwnd ? s->main_hwnd : 0x00001028u;
}
static uint32_t sh_GetKeyState(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    return s->key_state[a[0] & 0xFFu] ? 0x8000u : 0u;
}
static uint32_t msg_to_vk_down(uint32_t message, uint32_t wparam) {
    if (message == 0x0201u) return 0x01u; /* WM_LBUTTONDOWN */
    if (message == 0x0204u) return 0x02u; /* WM_RBUTTONDOWN */
    if (message == 0x0207u) return 0x04u; /* WM_MBUTTONDOWN */
    if (message == 0x0100u) return wparam & 0xFFu; /* WM_KEYDOWN */
    return 0u;
}
static uint32_t msg_to_vk_up(uint32_t message, uint32_t wparam) {
    if (message == 0x0202u) return 0x01u; /* WM_LBUTTONUP */
    if (message == 0x0205u) return 0x02u; /* WM_RBUTTONUP */
    if (message == 0x0208u) return 0x04u; /* WM_MBUTTONUP */
    if (message == 0x0101u) return wparam & 0xFFu; /* WM_KEYUP */
    return 0u;
}
static uint32_t peek_message_for_thread(ZcWin32Native *s, ZcCpu *c,
                                        uint32_t lp_msg, uint32_t hwnd_filter,
                                        uint32_t msg_min, uint32_t msg_max,
                                        uint32_t remove_flags, uint32_t *out_msg_id) {
    if (!s || !lp_msg) return 0u;
    uint32_t main_tid = s->threads[0].tid ? s->threads[0].tid : 1001u;
    uint32_t caller_tid = resolve_caller_tid(s, c);

    pthread_mutex_lock(&s->msg_mtx);
    uint32_t idx = s->msg_head;
    while (idx != s->msg_tail) {
        ZcNativeGuestMsg gm = s->msg_queue[idx];
        uint32_t m_tid = gm.target_tid ? gm.target_tid : main_tid;
        if (m_tid != caller_tid) {
            idx = (idx + 1u) % ZC_MSG_QUEUE_CAP;
            continue;
        }
        uint32_t eff_hwnd = gm.hwnd ? gm.hwnd : ((caller_tid == main_tid) ? s->main_hwnd : 0u);
        if (hwnd_filter == 0xFFFFFFFFu) {
            if (gm.hwnd != 0u) {
                idx = (idx + 1u) % ZC_MSG_QUEUE_CAP;
                continue;
            }
        } else if (hwnd_filter != 0u && eff_hwnd != hwnd_filter) {
            idx = (idx + 1u) % ZC_MSG_QUEUE_CAP;
            continue;
        }
        if ((msg_min != 0u || msg_max != 0u) && (gm.message < msg_min || gm.message > msg_max)) {
            idx = (idx + 1u) % ZC_MSG_QUEUE_CAP;
            continue;
        }
        uint32_t up_vk = msg_to_vk_up(gm.message, gm.wparam);
        if (caller_tid == main_tid && up_vk != 0u && s->key_down_frame_pending[up_vk]) {
            uint64_t cur_frame = s->frames_presented;
            uint32_t now_ms = (uint32_t)(zc_time_now_sec() * 1000.0);
            if (cur_frame == s->key_down_frame_id[up_vk] &&
                (uint32_t)(now_ms - s->key_down_time_ms[up_vk]) < 120u) {
                pthread_mutex_unlock(&s->msg_mtx);
                return 0u;
            }
        }
        if (remove_flags & 1u) {
            uint32_t cur = idx;
            while (cur != s->msg_head) {
                uint32_t prev = (cur + ZC_MSG_QUEUE_CAP - 1u) % ZC_MSG_QUEUE_CAP;
                s->msg_queue[cur] = s->msg_queue[prev];
                cur = prev;
            }
            s->msg_head = (s->msg_head + 1u) % ZC_MSG_QUEUE_CAP;
            if (caller_tid == main_tid) {
                if (gm.message >= 0x0200u && gm.message <= 0x0209u) {
                    s->cursor_x = gm.pt_x;
                    s->cursor_y = gm.pt_y;
                }
                uint32_t down_vk = msg_to_vk_down(gm.message, gm.wparam);
                if (down_vk != 0u) {
                    s->key_state[down_vk] = 1u;
                    s->key_down_frame_pending[down_vk] = 1u;
                    s->key_down_frame_id[down_vk] = s->frames_presented;
                    s->key_down_time_ms[down_vk] = (uint32_t)(zc_time_now_sec() * 1000.0);
                } else if (up_vk != 0u) {
                    s->key_state[up_vk] = 0u;
                    s->key_down_frame_pending[up_vk] = 0u;
                }
            }
        }
        pthread_mutex_unlock(&s->msg_mtx);
        uint32_t raw[7] = {
            eff_hwnd, gm.message, gm.wparam, gm.lparam,
            gm.time_ms, (uint32_t)gm.pt_x, (uint32_t)gm.pt_y
        };
        n_wr_bytes(s, lp_msg, raw, sizeof(raw));
        if (out_msg_id) *out_msg_id = gm.message;
        return 1u;
    }
    pthread_mutex_unlock(&s->msg_mtx);
    return 0u;
}
static uint32_t sh_PeekMessageA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    return peek_message_for_thread(s, c, a[0], a[1], a[2], a[3], a[4], NULL);
}
static uint32_t sh_GetMessageA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!s || !a[0]) return 0u;
    while (!s->shutting_down && !(c && c->stop_flag)) {
        uint32_t mid = 0u;
        if (peek_message_for_thread(s, c, a[0], a[1], a[2], a[3], 1u, &mid)) {
            return (mid == 0x0012u) ? 0u : 1u;
        }
        pthread_mutex_lock(&s->msg_mtx);
        if (!s->shutting_down && !(c && c->stop_flag)) {
            struct timespec ts;
            compute_abs_deadline_ms(&ts, 20u);
            pthread_cond_timedwait(&s->msg_cond, &s->msg_mtx, &ts);
        }
        pthread_mutex_unlock(&s->msg_mtx);
    }
    return 0u;
}
static uint32_t sh_TranslateMessage(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!s || !a[0]) return 0u;
    uint32_t raw[7] = {0};
    n_rd_bytes(s, a[0], raw, sizeof(raw));
    if (raw[1] != 0x0100u) return 0u; /* only translate WM_KEYDOWN */
    uint32_t vk = raw[2] & 0xFFu;
    uint32_t ch = 0u;
    if (vk == 0x20u || vk == 0x0Du || vk == 0x08u || vk == 0x09u || vk == 0x1Bu) {
        ch = vk;
    } else if (vk >= 0x30u && vk <= 0x39u) {
        ch = vk;
    } else if (vk >= 0x41u && vk <= 0x5Au) {
        pthread_mutex_lock(&s->msg_mtx);
        uint8_t shifted = s->key_state[0x10];
        pthread_mutex_unlock(&s->msg_mtx);
        ch = shifted ? vk : (vk + 32u);
    }
    if (ch == 0u) return 0u;
    uint32_t caller_tid = resolve_caller_tid(s, c);
    pthread_mutex_lock(&s->msg_mtx);
    uint32_t next_tail = (s->msg_tail + 1u) % ZC_MSG_QUEUE_CAP;
    if (next_tail != s->msg_head) {
        ZcNativeGuestMsg *m = &s->msg_queue[s->msg_tail];
        m->hwnd = raw[0] ? raw[0] : s->main_hwnd;
        m->target_tid = caller_tid;
        m->message = 0x0102u; /* WM_CHAR */
        m->wparam = ch;
        m->lparam = raw[3];
        m->time_ms = raw[4];
        m->pt_x = (int32_t)raw[5];
        m->pt_y = (int32_t)raw[6];
        s->msg_tail = next_tail;
        pthread_cond_broadcast(&s->msg_cond);
    }
    pthread_mutex_unlock(&s->msg_mtx);
    return 1u;
}
static uint32_t sh_DispatchMessageA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[0]) return 0;
    uint32_t msg_raw[4] = {0};
    n_rd_bytes(s, a[0], msg_raw, sizeof(msg_raw));
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(msg_raw[0]);
    uint32_t wndproc = (e && e->kind == ZC_NHK_HWND) ? e->val : 0;
    pthread_mutex_unlock(&s->api_mtx);
    if (!wndproc) wndproc = s->main_wndproc;
    if (!wndproc) return 0;
    return call_guest_sync(s, c, wndproc, 1, 4, msg_raw);
}
static uint32_t sh_CallWindowProcA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t prev = a[0];
    if (!prev || (prev >= ZC_GUEST_STUB_BASE && prev < ZC_GUEST_STUB_BASE + ZC_GUEST_STUB_SIZE)) return 0;
    return call_guest_sync(s, c, prev, 1, 4, &a[1]);
}
static uint32_t sh_GetSystemMetrics(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] == 0) return s->mode_w ? s->mode_w : 640u;
    if (a[0] == 1) return s->mode_h ? s->mode_h : 480u;
#ifndef __ANDROID__
    if (a[0] == 16 || a[0] == 17) return 4096u;
#endif
    return 0u;
}
static uint32_t sh_GetDeviceCaps(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    switch (a[1]) {
        case 12: return 32u;
        case 8:  return s->mode_w ? s->mode_w : 640u;
        case 10: return s->mode_h ? s->mode_h : 480u;
        case 14: return 1u;
        default: return 0u;
    }
}
static uint32_t sh_GetDC(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 0xDC000001u;
}
static uint32_t sh_wsprintfA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0] || !va_ok(s, a[0], 1u)) return 0u;
    char out[1024];
    size_t written = format_guest_printf(s, out, sizeof(out), a[1], &a[2], 14u, 0u);
    n_wr_bytes(s, a[0], out, written + 1u);
    return (uint32_t)written;
}
static uint32_t sh_GetTextMetricsA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[1]) return 0;
    uint32_t tm[14] = {16, 13, 3, 0, 0, 8, 16, 0};
    n_wr_bytes(s, a[1], tm, sizeof(tm));
    return 1u;
}
static uint32_t sh_IsWindow(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] == 0u) return 0u;
    if (a[0] == s->main_hwnd) return 1u;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(a[0]);
    int ok = (e && e->kind == ZC_NHK_HWND);
    pthread_mutex_unlock(&s->api_mtx);
    return ok ? 1u : 0u;
}
static uint32_t sh_GetWindowInfo(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[1] || !va_ok(s, a[1], 60u)) return 0u;
    uint32_t w = s->mode_w ? s->mode_w : 640u;
    uint32_t h = s->mode_h ? s->mode_h : 480u;
    uint8_t wi[60];
    memset(wi, 0, sizeof(wi));
    zc_wr32(wi, 0u, 60u);
    zc_wr32(wi, 12u, w);
    zc_wr32(wi, 16u, h);
    zc_wr32(wi, 28u, w);
    zc_wr32(wi, 32u, h);
    zc_wr32(wi, 44u, 1u); /* WS_ACTIVECAPTION */
    n_wr_bytes(s, a[1], wi, sizeof(wi));
    return 1u;
}
static uint32_t sh_EnumDisplaySettingsA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if ((a[1] != 0xFFFFFFFFu && a[1] != 0u) || !a[2] || !va_ok(s, a[2], 156u)) return 0u;
    uint32_t w = s->mode_w ? s->mode_w : 1920u;
    uint32_t h = s->mode_h ? s->mode_h : 1080u;
    memset(arena_ptr(s, a[2]), 0, 156u);
    n_wr16(s, a[2] + 36u, 156u);
    n_wr32(s, a[2] + 40u, 0x005C0000u); /* DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY */
    n_wr32(s, a[2] + 104u, 32u);
    n_wr32(s, a[2] + 108u, w);
    n_wr32(s, a[2] + 112u, h);
    n_wr32(s, a[2] + 120u, 60u);
    return 1u;
}
static uint32_t sh_PostMessageA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[0] == 0xFFFFu) return 1u; /* ignore HWND_BROADCAST external-launcher probes */
    if (a[0] == 0u) enqueue_window_msg_ex(s, 0u, resolve_caller_tid(s, c), a[1], a[2], a[3]);
    else enqueue_window_msg_ex(s, a[0], 0u, a[1], a[2], a[3]);
    return 1u;
}
static uint32_t sh_PostThreadMessageA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    enqueue_window_msg_ex(s, 0u, a[0], a[1], a[2], a[3]);
    return 1u;
}
static uint32_t sh_PostQuitMessage(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    if (!c || c->thread_idx == 0u) return sh_ExitProcess(s, c, a, r);
    enqueue_window_msg_ex(s, 0u, resolve_caller_tid(s, c), 0x0012u, a[0], 0u);
    return 0u;
}
static uint32_t sh_WSAStartup(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[1] && va_ok(s, a[1], 400u)) {
        memset(arena_ptr(s, a[1]), 0, 400u);
        n_wr16(s, a[1], 0x0101u);
        n_wr16(s, a[1] + 2u, 0x0202u);
    }
    return 0u;
}
static uint32_t sh_wsock_htons(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)r;
    uint16_t v = (uint16_t)(a[0] & 0xFFFFu);
    return (uint32_t)(((v & 0xFFu) << 8) | (v >> 8));
}
static uint32_t sh_SysAllocString(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[0] || !va_ok(s, a[0], 2u)) return 0u;
    uint32_t len = 0u;
    while (len < 65536u && n_rd16(s, a[0] + len * 2u) != 0u) len++;
    uint32_t byte_len = len * 2u;
    uint32_t blk = zc_win32_native_guest_alloc(s, 4u + byte_len + 2u);
    if (!blk || !va_ok(s, blk, 4u + byte_len + 2u)) return 0u;
    n_wr32(s, blk, byte_len);
    for (uint32_t i = 0u; i <= len; ++i) {
        uint16_t wc = (i < len) ? n_rd16(s, a[0] + i * 2u) : 0u;
        n_wr16(s, blk + 4u + i * 2u, wc);
    }
    return blk + 4u;
}
static uint32_t sh_SysFreeString(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] >= ZC_GUEST_HEAP_BASE + 20u) {
        zc_win32_native_guest_free(s, a[0] - 4u);
    }
    return 0u;
}
static uint32_t sh_VariantClear(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] && va_ok(s, a[0], 16u)) {
        if (n_rd16(s, a[0]) == 8u) { /* VT_BSTR */
            uint32_t bstr_va = n_rd32(s, a[0] + 8u);
            if (bstr_va >= ZC_GUEST_HEAP_BASE + 20u) {
                zc_win32_native_guest_free(s, bstr_va - 4u);
            }
        }
        memset(arena_ptr(s, a[0]), 0, 16u);
    }
    return 0u;
}

/* =========================================================================
 * DirectDraw7 2D Software Surface & Zero-Copy Present Pipeline
 * ========================================================================= */

static void resize_host_framebuffer(ZcWin32Native *s, uint32_t w, uint32_t h) {
    if (w == 0 || h == 0 || w > 2048 || h > 2048) return;
    uint32_t need = w * h;
    pthread_mutex_lock(&s->fb_mtx);
    if (s->fb_w != w || s->fb_h != h || !s->fb_rgba || s->fb_cap_pixels < need) {
        uint32_t *nb = (uint32_t *)calloc((size_t)need, sizeof(uint32_t));
        if (nb) {
            free(s->fb_rgba);
            s->fb_rgba = nb;
            s->fb_cap_pixels = need;
            s->fb_w = w;
            s->fb_h = h;
        }
    }
    if (s->fb_back && s->fb_back_cap_pixels < need) {
        free(s->fb_back);
        s->fb_back = NULL;
        s->fb_back_cap_pixels = 0u;
    }
    pthread_mutex_unlock(&s->fb_mtx);
}
static ZcNativeDdSurface *find_surface_by_obj(ZcWin32Native *s, uint32_t obj_va) {
    uint32_t last = s->last_surf_idx;
    if (last < ZC_MAX_DD_SURFACES && s->surfaces[last].in_use &&
        s->surfaces[last].obj_va == obj_va) {
        return &s->surfaces[last];
    }
    for (uint32_t i = 0; i < ZC_MAX_DD_SURFACES; ++i) {
        if (s->surfaces[i].in_use && s->surfaces[i].obj_va == obj_va) {
            s->last_surf_idx = i;
            return &s->surfaces[i];
        }
    }
    return NULL;
}
static ZcNativeDdSurface *alloc_dd_surface(ZcWin32Native *s, uint32_t w, uint32_t h,
                                           int is_primary, int is_backbuffer, uint32_t *out_idx) {
    if (w == 0) w = s->mode_w ? s->mode_w : 640u;
    if (h == 0) h = s->mode_h ? s->mode_h : 480u;
    pthread_mutex_lock(&s->api_mtx);
    for (uint32_t i = 0; i < ZC_MAX_DD_SURFACES; ++i) {
        if (!s->surfaces[i].in_use) {
            ZcNativeDdSurface *sf = &s->surfaces[i];
            memset(sf, 0, sizeof(*sf));
            sf->in_use = 1; sf->width = w; sf->height = h; sf->bpp = 32; sf->pitch = w * 4u;
            sf->is_primary = is_primary; sf->is_backbuffer = is_backbuffer; sf->attached_idx = 0xFFFFFFFFu;
            sf->refcount = 1u;
            sf->obj_va = zc_win32_native_guest_alloc(s, 16);
            sf->pixels_va = zc_win32_native_guest_alloc(s, sf->pitch * sf->height);
            if (!sf->obj_va || !sf->pixels_va) {
                uint32_t ov = sf->obj_va, pv = sf->pixels_va;
                sf->in_use = 0; sf->obj_va = 0; sf->pixels_va = 0;
                pthread_mutex_unlock(&s->api_mtx);
                if (ov) zc_win32_native_guest_free(s, ov);
                if (pv) zc_win32_native_guest_free(s, pv);
                return NULL;
            }
            zc_wr32(s->arena.base, sf->obj_va, s->dd_surf_vt_va);
            if (is_primary) s->primary_surf_idx = i;
            if (out_idx) *out_idx = i;
            pthread_mutex_unlock(&s->api_mtx);
            if (is_primary) resize_host_framebuffer(s, w, h);
            return sf;
        }
    }
    pthread_mutex_unlock(&s->api_mtx);
    return NULL;
}

#ifdef ZC_HOST_CLI
static uint64_t g_prof_pres_primary = 0;
static uint64_t g_prof_pres_backbuf = 0;
#endif

static void present_guest_surface(ZcWin32Native *s, const ZcNativeDdSurface *sf) {
    if (!sf || !sf->pixels_va || sf->width == 0 || sf->height == 0) return;
#ifdef ZC_HOST_CLI
    if (sf->is_primary) __atomic_add_fetch(&g_prof_pres_primary, 1ULL, __ATOMIC_RELAXED);
    else __atomic_add_fetch(&g_prof_pres_backbuf, 1ULL, __ATOMIC_RELAXED);
#endif
    uint32_t w = sf->width, h = sf->height, pitch = sf->pitch;
    if (!va_ok(s, sf->pixels_va, pitch * h)) return;
    const uint8_t *src_base = arena_ptr(s, sf->pixels_va);

    uint32_t need = w * h;
    pthread_mutex_lock(&s->fb_mtx);
    uint32_t *work_buf = s->fb_back;
    uint32_t  work_cap = s->fb_back_cap_pixels;
    s->fb_back = NULL;
    s->fb_back_cap_pixels = 0u;
    int keep_bgra = s->fb_keep_bgra;
    pthread_mutex_unlock(&s->fb_mtx);

    if (!work_buf || work_cap < need) {
        uint32_t *nb = (uint32_t *)malloc((size_t)need * sizeof(uint32_t));
        if (!nb) {
            if (work_buf) {
                pthread_mutex_lock(&s->fb_mtx);
                if (!s->fb_back) { s->fb_back = work_buf; s->fb_back_cap_pixels = work_cap; }
                else free(work_buf);
                pthread_mutex_unlock(&s->fb_mtx);
            }
            return;
        }
        free(work_buf);
        work_buf = nb;
        work_cap = need;
    }

    if (keep_bgra) {
        size_t row_bytes = (size_t)w * 4u;
        if (pitch == row_bytes) {
            memcpy(work_buf, src_base, row_bytes * (size_t)h);
        } else {
            for (uint32_t y = 0; y < h; ++y) {
                memcpy(work_buf + (size_t)y * w, src_base + (size_t)y * pitch, row_bytes);
            }
        }
    } else {
#if defined(__aarch64__)
        const uint8x16_t a_ff = vdupq_n_u8(0xFFu);
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t *srow = src_base + (size_t)y * pitch;
            uint8_t *drow = (uint8_t *)(work_buf + (size_t)y * w);
            uint32_t x = 0;
            for (; x + 16u <= w; x += 16u) {
                uint8x16x4_t px = vld4q_u8(srow + x * 4u);
                uint8x16x4_t out;
                out.val[0] = px.val[2]; /* R */
                out.val[1] = px.val[1]; /* G */
                out.val[2] = px.val[0]; /* B */
                out.val[3] = a_ff;      /* A = 255 */
                vst4q_u8(drow + x * 4u, out);
            }
            const uint32_t *sr32 = (const uint32_t *)srow;
            uint32_t *dr32 = (uint32_t *)drow;
            for (; x < w; ++x) {
                uint32_t bgra = sr32[x];
                dr32[x] = ((bgra & 0x00FF0000u) >> 16) | (bgra & 0x0000FF00u) |
                          ((bgra & 0x000000FFu) << 16) | 0xFF000000u;
            }
        }
#elif defined(__x86_64__) || defined(__SSE2__)
        const __m128i mask_g   = _mm_set1_epi32((int)0x0000FF00u);
        const __m128i alpha_ff = _mm_set1_epi32((int)0xFF000000u);
        const __m128i mask_rb  = _mm_set1_epi32((int)0x00FF00FFu);
        for (uint32_t y = 0; y < h; ++y) {
            const uint32_t *srow = (const uint32_t *)(src_base + (size_t)y * pitch);
            uint32_t *drow = work_buf + (size_t)y * w;
            uint32_t x = 0;
            for (; x + 4u <= w; x += 4u) {
                __m128i bgra = _mm_loadu_si128((const __m128i *)(srow + x));
                __m128i r_lo = _mm_and_si128(_mm_srli_epi32(bgra, 16), mask_rb);
                __m128i b_hi = _mm_and_si128(_mm_slli_epi32(bgra, 16), mask_rb);
                __m128i out  = _mm_or_si128(
                    _mm_or_si128(r_lo, b_hi),
                    _mm_or_si128(_mm_and_si128(bgra, mask_g), alpha_ff));
                _mm_storeu_si128((__m128i *)(drow + x), out);
            }
            for (; x < w; ++x) {
                uint32_t bgra = srow[x];
                drow[x] = ((bgra & 0x00FF0000u) >> 16) | (bgra & 0x0000FF00u) |
                          ((bgra & 0x000000FFu) << 16) | 0xFF000000u;
            }
        }
#else
        for (uint32_t y = 0; y < h; ++y) {
            const uint32_t *srow = (const uint32_t *)(src_base + (size_t)y * pitch);
            uint32_t *drow = work_buf + (size_t)y * w;
            for (uint32_t x = 0; x < w; ++x) {
                uint32_t bgra = srow[x];
                drow[x] = ((bgra & 0x00FF0000u) >> 16) | (bgra & 0x0000FF00u) |
                          ((bgra & 0x000000FFu) << 16) | 0xFF000000u;
            }
        }
#endif
    }

    pthread_mutex_lock(&s->fb_mtx);
    uint32_t *old_front = s->fb_rgba;
    uint32_t  old_cap   = s->fb_cap_pixels;
    s->fb_rgba = work_buf;
    s->fb_cap_pixels = work_cap;
    s->fb_w = w;
    s->fb_h = h;
    if (old_front) {
        if (!s->fb_back) {
            s->fb_back = old_front;
            s->fb_back_cap_pixels = old_cap;
        } else {
            free(old_front);
        }
    }
    s->frames_presented++;
    pthread_cond_signal(&s->fb_cond);
    if (s->stop_after_frames && s->frames_presented >= s->stop_after_frames) {
        s->main_cpu.stop_flag = 1;
    }
    pthread_mutex_unlock(&s->fb_mtx);
}

static void write_ddpixelformat(ZcWin32Native *s, uint32_t pf_va) {
    uint32_t pf[8] = {32u, 0x40u, 0u, 32u, 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u};
    n_wr_bytes(s, pf_va, pf, sizeof(pf));
}
static void write_ddsurfacedesc(ZcWin32Native *s, uint32_t ddsd_va, uint32_t w, uint32_t h,
                                uint32_t pitch, uint32_t pixels_va, int is_primary) {
    uint32_t caller_sz = n_rd32(s, ddsd_va);
    uint32_t out_sz = (caller_sz == 108u || caller_sz == 124u) ? caller_sz : 124u;
    uint8_t buf[124] = {0};
    uint32_t flags = 0x0000100Fu | (pixels_va ? 0x04u : 0u);
    uint32_t caps = is_primary ? 0x00000200u : 0x00000040u;
    memcpy(buf + 0x00, &out_sz, 4); memcpy(buf + 0x04, &flags, 4);
    memcpy(buf + 0x08, &h, 4);      memcpy(buf + 0x0C, &w, 4);
    memcpy(buf + 0x10, &pitch, 4);  memcpy(buf + 0x24, &pixels_va, 4);
    uint32_t pf[8] = {32u, 0x40u, 0u, 32u, 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u};
    memcpy(buf + 0x48, pf, sizeof(pf)); memcpy(buf + 0x68, &caps, 4);
    n_wr_bytes(s, ddsd_va, buf, out_sz);
}

static uint32_t sh_DirectDrawCreate(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    s->stats.winmain_reached = 1; s->stats.ddraw_initialized = 1;
    if (a[1]) n_wr32(s, a[1], s->dd1_com_obj_va);
    return 0;
}
static uint32_t sh_DirectDrawCreateEx(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    s->stats.winmain_reached = 1; s->stats.ddraw_initialized = 1;
    if (a[1]) n_wr32(s, a[1], s->dd_com_obj_va);
    return 0;
}
static uint32_t sh_DDraw_QueryInterface(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    static const uint8_t kIID1[16] = {0x80,0xdb,0x14,0x6c, 0x33,0xa7, 0xce,0x11, 0xa5,0x21, 0x00,0x20,0xaf,0x0b,0xe5,0x60};
    static const uint8_t kIID2[16] = {0xc0,0x5e,0x6c,0xb3, 0x60,0x35, 0xce,0x11, 0xa5,0x21, 0x00,0x20,0xaf,0x0b,0xe5,0x60};
    static const uint8_t kIID7[16] = {0xc0,0x5e,0xe6,0x15, 0x9c,0x3b, 0xd2,0x11, 0xb9,0x2f, 0x00,0x60,0x97,0x97,0xea,0x5b};
    uint8_t guid[16] = {0};
    if (a[1]) n_rd_bytes(s, a[1], guid, 16);
    if (memcmp(guid, kIID1, 16) == 0 || memcmp(guid, kIID2, 16) == 0) {
        if (a[2]) n_wr32(s, a[2], s->dd1_com_obj_va);
        return 0;
    }
    if (memcmp(guid, kIID7, 16) == 0) {
        if (a[2]) n_wr32(s, a[2], s->dd_com_obj_va);
        return 0;
    }
    if (a[2]) n_wr32(s, a[2], 0);
    return 0x80005002u;
}
static uint32_t sh_DDraw_CreateClipper(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r; if (a[2]) n_wr32(s, a[2], s->dd_clip_obj_va); return 0;
}
static uint32_t sh_DDraw_CreateSurface(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t ddsd_va = a[1], flags = 0, w = 0, h = 0, bb_cnt = 0, caps = 0;
    if (ddsd_va) {
        flags = n_rd32(s, ddsd_va + 0x04u);
        if (flags & 0x02u) h = n_rd32(s, ddsd_va + 0x08u);
        if (flags & 0x04u) w = n_rd32(s, ddsd_va + 0x0Cu);
        if (flags & 0x20u) bb_cnt = n_rd32(s, ddsd_va + 0x14u);
        if (flags & 0x01u) caps = n_rd32(s, ddsd_va + 0x68u);
    }
    if (caps & 0x00002000u) { if (a[2]) n_wr32(s, a[2], 0); return 0x887600D4u; }
    int is_prim = (caps & 0x00000200u) ? 1 : 0;
    uint32_t surf_idx = 0;
    ZcNativeDdSurface *sf = alloc_dd_surface(s, w, h, is_prim, 0, &surf_idx);
    if (!sf) return 0x8007000Eu;
    if (is_prim && bb_cnt > 0) {
        uint32_t bb_idx = 0;
        if (alloc_dd_surface(s, sf->width, sf->height, 0, 1, &bb_idx)) sf->attached_idx = bb_idx;
    }
    if (a[2]) n_wr32(s, a[2], sf->obj_va);
    return 0;
}
static uint32_t sh_DDraw_GetCaps(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[1]) {
        uint32_t sz = n_rd32(s, a[1]);
        if (sz > 1024u) sz = 380u;
        if (sz >= 12u && va_ok(s, a[1], sz)) {
            memset(arena_ptr(s, a[1]), 0, sz);
            n_wr32(s, a[1], sz);
            if (sz >= 0x4Cu) { n_wr32(s, a[1] + 0x44u, 64u*1024u*1024u); n_wr32(s, a[1] + 0x48u, 64u*1024u*1024u); }
        }
    }
    if (a[2]) {
        uint32_t sz = n_rd32(s, a[2]);
        if (sz > 0 && sz <= 1024u && va_ok(s, a[2], sz)) {
            memset(arena_ptr(s, a[2]), 0, sz);
            n_wr32(s, a[2], sz);
        }
    }
    return 0;
}
static uint32_t sh_DDraw_GetDisplayMode(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[1]) return 0x80070057u;
    uint32_t w = s->mode_w ? s->mode_w : 640u, h = s->mode_h ? s->mode_h : 480u;
    write_ddsurfacedesc(s, a[1], w, h, w * 4u, 0, 1);
    return 0;
}
static uint32_t sh_DDraw_SetDisplayMode(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[1] > 0 && a[2] > 0 && a[1] <= 2048 && a[2] <= 2048) {
        s->mode_w = a[1]; s->mode_h = a[2]; s->mode_bpp = a[3] ? a[3] : 32u;
        resize_host_framebuffer(s, s->mode_w, s->mode_h);
    }
    return 0;
}
static uint32_t sh_DDraw_GetAvailableVidMem(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t v = 64u * 1024u * 1024u;
    if (a[2]) n_wr32(s, a[2], v);
    if (a[3]) n_wr32(s, a[3], v);
    return 0;
}
static uint32_t sh_DDraw_GetGDISurface(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t obj = 0;
    pthread_mutex_lock(&s->api_mtx);
    if (s->primary_surf_idx < ZC_MAX_DD_SURFACES && s->surfaces[s->primary_surf_idx].in_use) {
        s->surfaces[s->primary_surf_idx].refcount++;
        obj = s->surfaces[s->primary_surf_idx].obj_va;
    }
    pthread_mutex_unlock(&s->api_mtx);
    if (a[1]) n_wr32(s, a[1], obj);
    return obj ? 0u : 0x8876021Bu;
}
static uint32_t sh_DDSurf_QueryInterface(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    static const uint8_t kI1[16] = {0x81,0xdb,0x14,0x6c, 0x33,0xa7, 0xce,0x11, 0xa5,0x21, 0x00,0x20,0xaf,0x0b,0xe5,0x60};
    static const uint8_t kI7[16] = {0x80,0x5a,0x67,0x06, 0x9b,0x3b, 0xd2,0x11, 0xb9,0x2f, 0x00,0x60,0x97,0x97,0xea,0x5b};
    uint8_t guid[16] = {0};
    if (a[1]) n_rd_bytes(s, a[1], guid, 16);
    if (memcmp(guid, kI1, 16) == 0 || memcmp(guid, kI7, 16) == 0) {
        pthread_mutex_lock(&s->api_mtx);
        ZcNativeDdSurface *sf = find_surface_by_obj(s, a[0]);
        if (sf) sf->refcount++;
        pthread_mutex_unlock(&s->api_mtx);
        if (a[2]) n_wr32(s, a[2], a[0]);
        return 0;
    }
    if (a[2]) n_wr32(s, a[2], 0);
    return 0x80005002u;
}
static uint32_t sh_DDSurf_AddRef(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDdSurface *sf = find_surface_by_obj(s, a[0]);
    uint32_t rc = sf ? ++sf->refcount : 1u;
    pthread_mutex_unlock(&s->api_mtx);
    return rc;
}
static uint32_t dd_surf_release_one_nolock(ZcWin32Native *s, ZcNativeDdSurface *sf,
                                           uint32_t *out_frees, int *io_nfree, int max_free) {
    if (!sf || !sf->in_use) return 0u;
    if (sf->refcount > 1u) {
        return --sf->refcount;
    }
    uint32_t ov = sf->obj_va, pv = sf->pixels_va;
    uint32_t att = sf->attached_idx;
    if (sf->is_primary) s->primary_surf_idx = 0xFFFFFFFFu;
    memset(sf, 0, sizeof(*sf));
    if (ov && *io_nfree < max_free) out_frees[(*io_nfree)++] = ov;
    if (pv && *io_nfree < max_free) out_frees[(*io_nfree)++] = pv;
    if (att < ZC_MAX_DD_SURFACES && s->surfaces[att].in_use) {
        dd_surf_release_one_nolock(s, &s->surfaces[att], out_frees, io_nfree, max_free);
    }
    return 0u;
}
static uint32_t sh_DDSurf_Release(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t to_free[8] = {0};
    int n_free = 0;
    uint32_t rc = 0u;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (sf) rc = dd_surf_release_one_nolock(s, sf, to_free, &n_free, 8);
    pthread_mutex_unlock(&s->api_mtx);
    for (int i = 0; i < n_free; ++i) {
        if (to_free[i]) zc_win32_native_guest_free(s, to_free[i]);
    }
    return rc;
}
static uint32_t sh_DDSurf_Lock(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    ZcNativeDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (!sf || !a[2]) return 0x80070057u;
    sf->locked = 1;
    write_ddsurfacedesc(s, a[2], sf->width, sf->height, sf->pitch, sf->pixels_va, sf->is_primary);
    return 0;
}
static uint32_t sh_DDSurf_Unlock(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    ZcNativeDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (sf) {
        sf->locked = 0;
        if (sf->is_primary) present_guest_surface(s, sf);
    }
    return 0;
}
static uint32_t sh_DDSurf_Blt(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    ZcNativeDdSurface *dst = find_surface_by_obj(s, a[0]);
    if (!dst || !dst->pixels_va) return 0;
    int32_t dx0 = 0, dy0 = 0, dx1 = (int32_t)dst->width, dy1 = (int32_t)dst->height;
    if (a[1]) {
        int32_t rc[4]; n_rd_bytes(s, a[1], rc, sizeof(rc));
        dx0 = rc[0]; dy0 = rc[1]; dx1 = rc[2]; dy1 = rc[3];
    }
    if (dx0 < 0) dx0 = 0; if (dy0 < 0) dy0 = 0;
    if (dx1 > (int32_t)dst->width) dx1 = (int32_t)dst->width;
    if (dy1 > (int32_t)dst->height) dy1 = (int32_t)dst->height;
    if (dx1 <= dx0 || dy1 <= dy0) return 0;

    uint32_t dw_flags = a[4];
    ZcNativeDdSurface *src = a[2] ? find_surface_by_obj(s, a[2]) : NULL;
    if ((dw_flags & 0x00000400u) && a[5]) {
        uint32_t fill = n_rd32(s, a[5] + 0x54u);
        for (int32_t y = dy0; y < dy1; ++y) {
            uint32_t *row = (uint32_t *)(arena_ptr(s, dst->pixels_va) + (size_t)y * dst->pitch) + dx0;
            for (int32_t x = 0; x < dx1 - dx0; ++x) row[x] = fill;
        }
    } else if (src && src->pixels_va) {
        int32_t sx0 = 0, sy0 = 0, sx1 = (int32_t)src->width, sy1 = (int32_t)src->height;
        if (a[3]) {
            int32_t rc[4]; n_rd_bytes(s, a[3], rc, sizeof(rc));
            sx0 = rc[0]; sy0 = rc[1]; sx1 = rc[2]; sy1 = rc[3];
        }
        if (sx0 < 0) sx0 = 0; if (sy0 < 0) sy0 = 0;
        if (sx1 > (int32_t)src->width) sx1 = (int32_t)src->width;
        if (sy1 > (int32_t)src->height) sy1 = (int32_t)src->height;
        int32_t src_w = sx1 - sx0, src_h = sy1 - sy0, dst_w = dx1 - dx0, dst_h = dy1 - dy0;
        if (src_w > 0 && src_h > 0 && dst_w > 0 && dst_h > 0) {
            int use_ckey = (dw_flags & 0x00008000u) ? 1 : 0;
            uint32_t ckey = src->color_key & 0x00FFFFFFu;
            const uint8_t *sb = arena_ptr(s, src->pixels_va);
            uint8_t *db = arena_ptr(s, dst->pixels_va);
            if (dst_w == src_w && dst_h == src_h && !use_ckey) {
                for (int32_t y = 0; y < dst_h; ++y) {
                    memcpy(db + (size_t)(dy0 + y) * dst->pitch + (size_t)dx0 * 4u,
                           sb + (size_t)(sy0 + y) * src->pitch + (size_t)sx0 * 4u,
                           (size_t)dst_w * 4u);
                }
            } else {
                for (int32_t y = 0; y < dst_h; ++y) {
                    int32_t sy = sy0 + (int32_t)(((int64_t)y * src_h) / dst_h);
                    const uint32_t *srow = (const uint32_t *)(sb + (size_t)sy * src->pitch) + sx0;
                    uint32_t *drow = (uint32_t *)(db + (size_t)(dy0 + y) * dst->pitch) + dx0;
                    for (int32_t x = 0; x < dst_w; ++x) {
                        int32_t sx = (dst_w == src_w) ? x : (int32_t)(((int64_t)x * src_w) / dst_w);
                        uint32_t px = srow[sx];
                        if (!use_ckey || (px & 0x00FFFFFFu) != ckey) drow[x] = px;
                    }
                }
            }
        }
    }
    if (dst->is_primary) present_guest_surface(s, dst);
    return 0;
}
static uint32_t sh_DDSurf_BltFast(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    ZcNativeDdSurface *dst = find_surface_by_obj(s, a[0]);
    ZcNativeDdSurface *src = a[3] ? find_surface_by_obj(s, a[3]) : NULL;
    if (!dst || !dst->pixels_va || !src || !src->pixels_va) return 0;
    int32_t dx = (int32_t)a[1], dy = (int32_t)a[2];
    int32_t sx0 = 0, sy0 = 0, sx1 = (int32_t)src->width, sy1 = (int32_t)src->height;
    if (a[4]) {
        int32_t rc[4]; n_rd_bytes(s, a[4], rc, sizeof(rc));
        sx0 = rc[0]; sy0 = rc[1]; sx1 = rc[2]; sy1 = rc[3];
    }
    if (sx0 < 0) { dx -= sx0; sx0 = 0; } if (sy0 < 0) { dy -= sy0; sy0 = 0; }
    if (sx1 > (int32_t)src->width) sx1 = (int32_t)src->width;
    if (sy1 > (int32_t)src->height) sy1 = (int32_t)src->height;
    if (dx < 0) { sx0 -= dx; dx = 0; } if (dy < 0) { sy0 -= dy; dy = 0; }
    int32_t copy_w = sx1 - sx0, copy_h = sy1 - sy0;
    if (dx + copy_w > (int32_t)dst->width) copy_w = (int32_t)dst->width - dx;
    if (dy + copy_h > (int32_t)dst->height) copy_h = (int32_t)dst->height - dy;
    if (copy_w > 0 && copy_h > 0) {
        int use_ckey = (a[5] & 0x10u) ? 1 : 0;
        uint32_t ckey = src->color_key & 0x00FFFFFFu;
        const uint8_t *sb = arena_ptr(s, src->pixels_va);
        uint8_t *db = arena_ptr(s, dst->pixels_va);
        for (int32_t y = 0; y < copy_h; ++y) {
            const uint32_t *srow = (const uint32_t *)(sb + (size_t)(sy0 + y) * src->pitch) + sx0;
            uint32_t *drow = (uint32_t *)(db + (size_t)(dy + y) * dst->pitch) + dx;
            if (!use_ckey) memcpy(drow, srow, (size_t)copy_w * 4u);
            else for (int32_t x = 0; x < copy_w; ++x) if ((srow[x] & 0x00FFFFFFu) != ckey) drow[x] = srow[x];
        }
    }
    if (dst->is_primary) present_guest_surface(s, dst);
    return 0;
}
static uint32_t sh_DDSurf_Flip(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    ZcNativeDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (sf && sf->attached_idx < ZC_MAX_DD_SURFACES && s->surfaces[sf->attached_idx].in_use) {
        present_guest_surface(s, &s->surfaces[sf->attached_idx]);
    } else if (sf) {
        present_guest_surface(s, sf);
    }
    return 0;
}
static uint32_t sh_DDSurf_GetAttachedSurface(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    ZcNativeDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (!sf || !a[2]) return 0x80070057u;
    if (sf->attached_idx >= ZC_MAX_DD_SURFACES || !s->surfaces[sf->attached_idx].in_use) {
        uint32_t bb_idx = 0;
        if (!alloc_dd_surface(s, sf->width, sf->height, 0, 1, &bb_idx)) return 0x8007000Eu;
        sf->attached_idx = bb_idx;
    } else {
        s->surfaces[sf->attached_idx].refcount++;
    }
    n_wr32(s, a[2], s->surfaces[sf->attached_idx].obj_va);
    return 0;
}
static uint32_t sh_DDSurf_GetSurfaceDesc(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    ZcNativeDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (!sf || !a[1]) return 0x80070057u;
    write_ddsurfacedesc(s, a[1], sf->width, sf->height, sf->pitch, sf->pixels_va, sf->is_primary);
    return 0;
}
static uint32_t sh_DDSurf_GetPixelFormat(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r; if (!a[1]) return 0x80070057u; write_ddpixelformat(s, a[1]); return 0;
}
static uint32_t sh_DDSurf_GetCaps(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    ZcNativeDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (a[1]) n_wr32(s, a[1], (sf && sf->is_primary) ? 0x200u : 0x40u);
    return 0;
}
static uint32_t sh_DDSurf_SetColorKey(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    ZcNativeDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (sf && a[2]) sf->color_key = n_rd32(s, a[2]);
    return 0;
}
static uint32_t sh_DDSurf_GetDC(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r; if (a[1]) n_wr32(s, a[1], 0xDC000001u); return 0;
}

/* ---- DirectSound & BASS ---- */
static ZcNativeDsBuffer *find_ds_buf_nolock(ZcWin32Native *s, uint32_t obj_va) {
    if (!s || !obj_va) return NULL;
    for (int i = 0; i < ZC_MAX_DS_BUFFERS; ++i) {
        if (s->ds_buffers[i].in_use && s->ds_buffers[i].obj_va == obj_va) {
            return &s->ds_buffers[i];
        }
    }
    return NULL;
}

static ZcNativeDsBuffer *alloc_ds_buf_slot_nolock(ZcWin32Native *s) {
    for (int i = 0; i < ZC_MAX_DS_BUFFERS; ++i) {
        if (!s->ds_buffers[i].in_use) {
            memset(&s->ds_buffers[i], 0, sizeof(s->ds_buffers[i]));
            s->ds_buffers[i].in_use = 1;
            s->ds_buffers[i].buf_id = -1;
            s->ds_buffers[i].voice_id = -1;
            s->ds_buffers[i].refcount = 1;
            return &s->ds_buffers[i];
        }
    }
    return NULL;
}

static uint32_t sh_DirectSoundCreate(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r; if (a[1]) n_wr32(s, a[1], s->ds_com_obj_va); return 0;
}

static uint32_t sh_DSound_CreateSoundBuffer(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t desc_va = a[1];
    uint32_t out_pp  = a[2];
    if (!desc_va || !out_pp) return 0x80070057u;

    uint32_t dwFlags    = n_rd32(s, desc_va + 4u);
    uint32_t dwBytes    = n_rd32(s, desc_va + 8u);
    uint32_t wfx_va     = n_rd32(s, desc_va + 16u);
    int      is_primary = (dwFlags & 1u) || (wfx_va == 0u) || (dwBytes == 0u);

    int ch = 1, rate = 22050, bps = 16;
    if (!is_primary && va_ok(s, wfx_va, 16u)) {
        ch   = (int)n_rd16(s, wfx_va + 2u);
        rate = (int)n_rd32(s, wfx_va + 4u);
        bps  = (int)n_rd16(s, wfx_va + 14u);
        if (ch <= 0 || ch > 2) ch = 1;
        if (rate < 4000 || rate > 192000) rate = 22050;
        if (bps != 8 && bps != 16) bps = 16;
    }

    uint32_t alloc_sz = is_primary ? 0u : ((dwBytes > (32u << 20)) ? (32u << 20) : dwBytes);
    uint32_t pcm_va = alloc_sz ? zc_win32_native_guest_alloc(s, alloc_sz) : 0u;
    if (alloc_sz && !pcm_va) return 0x8007000Eu;

    uint32_t obj_va = zc_win32_native_guest_alloc(s, 16u);
    if (!obj_va) return 0x8007000Eu;
    n_wr32(s, obj_va, s->ds_buf_vt_va);

    int buf_id = -1;
    int voice_id = -1;
    if (!is_primary && s->audio_cb.on_sfx_alloc_buf) {
        buf_id = s->audio_cb.on_sfx_alloc_buf(s->audio_cb.user_data);
    }

    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = alloc_ds_buf_slot_nolock(s);
    if (!b) {
        pthread_mutex_unlock(&s->api_mtx);
        n_wr32(s, out_pp, s->ds_buf_obj_va);
        return 0;
    }
    b->is_primary = is_primary;
    b->obj_va = obj_va;
    b->buf_id = buf_id;
    b->voice_id = voice_id;
    b->pcm_va = pcm_va;
    b->byte_len = alloc_sz;
    b->rate = rate;
    b->channels = ch;
    b->bps = bps;
    pthread_mutex_unlock(&s->api_mtx);

    n_wr32(s, out_pp, obj_va);
    return 0;
}

static uint32_t sh_DSound_DuplicateSoundBuffer(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (!a[1] || !a[2]) return 0x80070057u;

    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *src = find_ds_buf_nolock(s, a[1]);
    if (!src || src->is_primary) {
        pthread_mutex_unlock(&s->api_mtx);
        n_wr32(s, a[2], a[1]);
        return 0;
    }
    int src_buf_id = src->buf_id;
    int src_rate = src->rate;
    int src_ch = src->channels;
    int src_bps = src->bps;
    uint32_t src_len = src->byte_len;
    pthread_mutex_unlock(&s->api_mtx);

    uint32_t obj_va = zc_win32_native_guest_alloc(s, 16u);
    if (!obj_va) return 0x8007000Eu;
    n_wr32(s, obj_va, s->ds_buf_vt_va);

    int voice_id = (src_buf_id >= 0 && s->audio_cb.on_sfx_alloc_voice)
        ? s->audio_cb.on_sfx_alloc_voice(src_buf_id, src_rate, s->audio_cb.user_data)
        : -1;

    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *dst = alloc_ds_buf_slot_nolock(s);
    if (dst) {
        dst->obj_va = obj_va;
        dst->buf_id = src_buf_id;
        dst->voice_id = voice_id;
        dst->byte_len = src_len;
        dst->rate = src_rate;
        dst->channels = src_ch;
        dst->bps = src_bps;
    }
    pthread_mutex_unlock(&s->api_mtx);

    n_wr32(s, a[2], obj_va);
    return 0;
}

static uint32_t sh_DSBuf_AddRef(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    uint32_t rc = b ? ++b->refcount : 1u;
    pthread_mutex_unlock(&s->api_mtx);
    return rc;
}

static uint32_t sh_DSBuf_Release(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    int rel_voice = -1;
    uint32_t free_obj_va = 0u, free_pcm_va = 0u;
    uint32_t rc = 0u;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    if (b) {
        if (b->refcount > 1u) {
            rc = --b->refcount;
        } else {
            rel_voice = b->voice_id;
            free_obj_va = b->obj_va;
            free_pcm_va = b->pcm_va;
            memset(b, 0, sizeof(*b));
            rc = 0u;
        }
    }
    pthread_mutex_unlock(&s->api_mtx);
    if (free_pcm_va) zc_win32_native_guest_free(s, free_pcm_va);
    if (free_obj_va) zc_win32_native_guest_free(s, free_obj_va);
    if (rel_voice >= 0 && s->audio_cb.on_sfx_release) {
        s->audio_cb.on_sfx_release(rel_voice, s->audio_cb.user_data);
    }
    return rc;
}

static uint32_t sh_DSBuf_GetFormat(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t wfx_va = a[1];
    uint32_t alloc_sz = a[2];
    uint32_t written_va = a[3];
    if (!wfx_va && !written_va) return 0x80070057u;
    int ch = 1, rate = 22050, bps = 16;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    if (b) {
        if (b->channels > 0) ch = b->channels;
        if (b->rate > 0)     rate = b->rate;
        if (b->bps > 0)      bps = b->bps;
    }
    pthread_mutex_unlock(&s->api_mtx);
    uint16_t block_align = (uint16_t)(ch * (bps / 8));
    uint32_t avg_bytes   = (uint32_t)rate * (uint32_t)block_align;
    uint8_t wfx[18];
    memset(wfx, 0, sizeof(wfx));
    wfx[0] = 1u; wfx[1] = 0u; /* WAVE_FORMAT_PCM */
    wfx[2] = (uint8_t)(ch & 0xFF); wfx[3] = (uint8_t)((ch >> 8) & 0xFF);
    memcpy(wfx + 4, &rate, 4);
    memcpy(wfx + 8, &avg_bytes, 4);
    memcpy(wfx + 12, &block_align, 2);
    uint16_t wbps = (uint16_t)bps;
    memcpy(wfx + 14, &wbps, 2);
    uint32_t to_copy = (alloc_sz < 18u) ? alloc_sz : 18u;
    if (wfx_va && to_copy > 0u && va_ok(s, wfx_va, to_copy)) {
        n_wr_bytes(s, wfx_va, wfx, to_copy);
    }
    if (written_va && va_ok(s, written_va, 4u)) {
        n_wr32(s, written_va, wfx_va ? to_copy : 18u);
    }
    return 0u;
}

static uint32_t sh_DSBuf_GetStatus(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    int voice_id = -1, looping = 0;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    if (b) {
        voice_id = b->voice_id;
        looping = b->looping;
    }
    pthread_mutex_unlock(&s->api_mtx);
    uint32_t status = 0u;
    if (voice_id >= 0 && s->audio_cb.on_sfx_is_playing &&
        s->audio_cb.on_sfx_is_playing(voice_id, s->audio_cb.user_data)) {
        status = 1u | (looping ? 4u : 0u);
    }
    if (a[1]) n_wr32(s, a[1], status);
    return 0;
}

static uint32_t sh_DSBuf_Lock(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t off   = a[1];
    uint32_t bytes = a[2];

    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    uint32_t pcm_va = b ? b->pcm_va : 0u;
    uint32_t max_len = b ? b->byte_len : 0u;
    pthread_mutex_unlock(&s->api_mtx);

    if (pcm_va != 0u && max_len > 0u) {
        if (off >= max_len) off = 0u;
        uint32_t avail = max_len - off;
        if (bytes == 0u || bytes > avail) bytes = avail;
        if (a[3]) n_wr32(s, a[3], pcm_va + off);
        if (a[4]) n_wr32(s, a[4], bytes);
        if (a[5]) n_wr32(s, a[5], 0);
        if (a[6]) n_wr32(s, a[6], 0);
        return 0;
    }

    uint32_t alloc_sz = bytes ? (bytes > (32u << 20) ? (32u << 20) : bytes) : 4096u;
    uint32_t buf = zc_win32_native_guest_alloc(s, alloc_sz);
    if (!buf) {
        if (a[3]) n_wr32(s, a[3], 0);
        if (a[4]) n_wr32(s, a[4], 0);
        return 0x8007000Eu;
    }
    if (a[3]) n_wr32(s, a[3], buf);
    if (a[4]) n_wr32(s, a[4], alloc_sz);
    if (a[5]) n_wr32(s, a[5], 0);
    if (a[6]) n_wr32(s, a[6], 0);
    return 0;
}

static uint32_t sh_DSBuf_Unlock(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    if (!b || b->is_primary || b->buf_id < 0 || !b->pcm_va || b->byte_len == 0u) {
        pthread_mutex_unlock(&s->api_mtx);
        return 0;
    }
    int buf_id = b->buf_id;
    int voice_id = b->voice_id;
    uint32_t pcm_va = b->pcm_va;
    uint32_t byte_len = b->byte_len;
    int rate = b->rate;
    int ch = b->channels;
    int bps = b->bps;
    pthread_mutex_unlock(&s->api_mtx);

    if (va_ok(s, pcm_va, byte_len) && s->audio_cb.on_sfx_upload) {
        s->audio_cb.on_sfx_upload(buf_id, arena_ptr(s, pcm_va), (size_t)byte_len,
                                  rate, ch, bps, s->audio_cb.user_data);
    }
    if (voice_id < 0 && s->audio_cb.on_sfx_alloc_voice) {
        int new_vid = s->audio_cb.on_sfx_alloc_voice(buf_id, rate, s->audio_cb.user_data);
        pthread_mutex_lock(&s->api_mtx);
        ZcNativeDsBuffer *b2 = find_ds_buf_nolock(s, a[0]);
        if (b2 && b2->voice_id < 0) b2->voice_id = new_vid;
        pthread_mutex_unlock(&s->api_mtx);
    }
    return 0;
}

static uint32_t sh_DSBuf_Play(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    int loop = (a[3] & 1u) ? 1 : 0;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    int voice_id = b ? b->voice_id : -1;
    if (b) b->looping = loop;
    pthread_mutex_unlock(&s->api_mtx);
    if (voice_id >= 0 && s->audio_cb.on_sfx_play) {
        s->audio_cb.on_sfx_play(voice_id, loop, s->audio_cb.user_data);
    }
    return 0;
}

static uint32_t sh_DSBuf_Stop(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    int voice_id = b ? b->voice_id : -1;
    if (b) b->looping = 0;
    pthread_mutex_unlock(&s->api_mtx);
    if (voice_id >= 0 && s->audio_cb.on_sfx_stop) {
        s->audio_cb.on_sfx_stop(voice_id, s->audio_cb.user_data);
    }
    return 0;
}

static uint32_t sh_DSBuf_SetCurrentPosition(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    int voice_id = b ? b->voice_id : -1;
    int ch = b ? b->channels : 1;
    int bps = b ? b->bps : 16;
    pthread_mutex_unlock(&s->api_mtx);
    uint32_t frame_bytes = (uint32_t)(ch * (bps / 8));
    if (frame_bytes == 0u) frame_bytes = 2u;
    if (voice_id >= 0 && s->audio_cb.on_sfx_set_pos) {
        s->audio_cb.on_sfx_set_pos(voice_id, a[1] / frame_bytes, s->audio_cb.user_data);
    }
    return 0;
}

static uint32_t sh_DSBuf_SetVolume(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    int32_t mb = (int32_t)a[1];
    float vol = (mb >= 0) ? 1.0f : ((mb <= -10000) ? 0.0f : powf(10.0f, (float)mb / 2000.0f));
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    int voice_id = b ? b->voice_id : -1;
    pthread_mutex_unlock(&s->api_mtx);
    if (voice_id >= 0 && s->audio_cb.on_sfx_set_vol) {
        s->audio_cb.on_sfx_set_vol(voice_id, vol, s->audio_cb.user_data);
    }
    return 0;
}

static uint32_t sh_DSBuf_SetPan(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    int32_t pan_mb = (int32_t)a[1];
    float pan = (float)pan_mb / 10000.0f;
    if (pan < -1.0f) pan = -1.0f;
    if (pan > 1.0f) pan = 1.0f;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    int voice_id = b ? b->voice_id : -1;
    pthread_mutex_unlock(&s->api_mtx);
    if (voice_id >= 0 && s->audio_cb.on_sfx_set_pan) {
        s->audio_cb.on_sfx_set_pan(voice_id, pan, s->audio_cb.user_data);
    }
    return 0;
}

static uint32_t sh_DSBuf_SetFrequency(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeDsBuffer *b = find_ds_buf_nolock(s, a[0]);
    int voice_id = b ? b->voice_id : -1;
    int rate = b ? b->rate : 22050;
    pthread_mutex_unlock(&s->api_mtx);
    int freq = a[1] ? (int)a[1] : rate;
    if (voice_id >= 0 && s->audio_cb.on_sfx_set_freq) {
        s->audio_cb.on_sfx_set_freq(voice_id, freq, s->audio_cb.user_data);
    }
    return 0;
}

static uint32_t sh_BASS_Init(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r; s->stats.bass_initialized = 1; return 1u;
}
static uint32_t sh_BASS_Free(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r;
    s->bass_active_mask = 0u;
    s->bass_paused_mask = 0u;
    s->bass_next_slot = 0u;
    if (s->audio_cb.on_music_free) s->audio_cb.on_music_free(0u, s->audio_cb.user_data);
    else if (s->audio_cb.on_music_stop) s->audio_cb.on_music_stop(0u, s->audio_cb.user_data);
    return 1u;
}
static uint32_t sh_BASS_Start(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r;
    if (s->audio_cb.on_music_set_global_pause) s->audio_cb.on_music_set_global_pause(0, s->audio_cb.user_data);
    return 1u;
}
static uint32_t sh_BASS_Stop(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r;
    if (s->audio_cb.on_music_set_global_pause) s->audio_cb.on_music_set_global_pause(1, s->audio_cb.user_data);
    return 1u;
}
/* Resolve readable guest buffer length for BASS mem!=0 calls (VC80 passes length==0). */
static uint32_t guest_resolve_mem_length(const ZcWin32Native *s, uint32_t base_ptr, uint32_t offset, uint32_t req_len) {
    if (req_len > 0u) return req_len;
    if (!s || base_ptr == 0u) return 0u;
    uint32_t data_va = base_ptr + offset;
    if (data_va < base_ptr || data_va < 0x1000u) return 0u;

    if (base_ptr >= ZC_GUEST_HEAP_BASE + 16u && (base_ptr & 15u) == 0u &&
        va_ok(s, base_ptr - 16u, 16u) && n_rd32(s, base_ptr - 12u) == 0x5A434850u) {
        uint32_t blk_sz = n_rd32(s, base_ptr - 16u);
        if (blk_sz > offset) {
            uint32_t avail = blk_sz - offset;
            if (avail > 32u * 1024u * 1024u) avail = 32u * 1024u * 1024u;
            if (va_ok(s, data_va, 1u) && va_ok(s, data_va + avail - 1u, 1u)) return avail;
        }
    }

    if (data_va >= ZC_GUEST_HEAP_BASE && data_va < s->heap_cursor) {
        uint32_t avail = s->heap_cursor - data_va;
        if (avail > 32u * 1024u * 1024u) avail = 32u * 1024u * 1024u;
        if (va_ok(s, data_va, 1u) && va_ok(s, data_va + avail - 1u, 1u)) return avail;
    }

    if (!zc_arena_is_va_committed(&s->arena, data_va)) return 0u;
    uint32_t page_end = (data_va & ~0xFFFu) + 0x1000u;
    uint32_t probe = page_end - data_va;
    while (probe < 16u * 1024u * 1024u && (uint64_t)data_va + probe < ZC_ARENA_SIZE &&
           zc_arena_is_va_committed(&s->arena, data_va + probe)) {
        uint32_t step = 0x1000u;
        if (probe + step > 16u * 1024u * 1024u) break;
        probe += step;
    }
    return probe;
}

static uint32_t sh_BASS_MusicLoad(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t mem = a[0];
    uint32_t file_ptr = a[1];
    uint32_t offset = a[2];
    uint32_t length = a[3];
    uint32_t flags = a[4];
    int loop = (flags & 4u) ? 1 : 0; /* BASS_MUSIC_LOOP == BASS_SAMPLE_LOOP == 4 */
    uint32_t handle = 0u;

    if (mem == 0u && file_ptr != 0u) {
        char path[512], abs_path[1024];
        n_rd_cstr(s, file_ptr, path, sizeof(path));
        const char *rel = strip_win_drive_prefix(path);
        if (zc_vfs_resolve_file(s->game_root, rel, abs_path, sizeof(abs_path))) {
            if (s->audio_cb.on_music_load_file) {
                handle = s->audio_cb.on_music_load_file(abs_path, loop, s->audio_cb.user_data);
            } else {
                uint32_t slot = s->bass_next_slot++;
                if (slot < 32u) handle = 0x5001u + slot;
            }
        }
    } else if (mem != 0u && file_ptr != 0u) {
        uint32_t data_va = file_ptr + offset;
        uint32_t eff_len = guest_resolve_mem_length(s, file_ptr, offset, length);
        if (eff_len > 0u && va_ok(s, data_va, eff_len) && va_ok(s, data_va + eff_len - 1u, 1u)) {
            if (s->audio_cb.on_music_load_mem) {
                handle = s->audio_cb.on_music_load_mem(arena_ptr(s, data_va), (size_t)eff_len,
                                                       loop, s->audio_cb.user_data);
            } else {
                uint32_t slot = s->bass_next_slot++;
                if (slot < 32u) handle = 0x5001u + slot;
            }
        }
    }
    return handle;
}
static uint32_t sh_BASS_MusicFree(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    if (h >= 0x5001u && h < 0x5021u) {
        uint32_t bit = 1u << (h - 0x5001u);
        s->bass_active_mask &= ~bit;
        s->bass_paused_mask &= ~bit;
    }
    if (s->audio_cb.on_music_free) s->audio_cb.on_music_free(h, s->audio_cb.user_data);
    return 1u;
}
static uint32_t sh_BASS_MusicPlay(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    if (h >= 0x5001u && h < 0x5021u) {
        uint32_t bit = 1u << (h - 0x5001u);
        s->bass_active_mask |= bit;
        s->bass_paused_mask &= ~bit;
    }
    if (s->audio_cb.on_music_play_ex) {
        s->audio_cb.on_music_play_ex(h, -1, 0, 0, 0, 0, s->audio_cb.user_data);
    }
    return 1u;
}
static uint32_t sh_BASS_StreamPlay(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    int flush = (a[1] != 0u) ? 1 : 0;
    uint32_t flags = a[2];
    int loop = (flags & 4u) ? 1 : 0;
    if (h >= 0x5001u && h < 0x5021u) {
        uint32_t bit = 1u << (h - 0x5001u);
        s->bass_active_mask |= bit;
        s->bass_paused_mask &= ~bit;
    }
    if (s->audio_cb.on_music_play_ex) {
        s->audio_cb.on_music_play_ex(h, flush ? 0 : -1, 0, loop, 1, flush, s->audio_cb.user_data);
    }
    return 1u;
}
static uint32_t sh_BASS_GetVersion(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r; return 0x00080001u; /* BASS 1.8 per .bass.dll.c */
}
static uint32_t sh_BASS_MusicPlayEx(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h     = a[0];
    uint32_t pos   = a[1];
    uint32_t flags = a[2];
    int      reset = (a[3] != 0u) ? 1 : 0;
    int update_flags = (flags != 0xFFFFFFFFu) ? 1 : 0;
    int loop = (update_flags && (flags & 4u)) ? 1 : 0; /* BASS_MUSIC_LOOP == 4 */
    int order, row;

    if (pos == 0xFFFFFFFFu) {
        /* Per .bass.dll.c @ BASS_MusicPlayEx: pos == -1 updates flags only without seeking/starting */
        order = -3;
        row   = 0;
    } else {
        order = (int)(pos & 0xFFFFu);
        row   = (int)((pos >> 16) & 0xFFFFu);
        if (h >= 0x5001u && h < 0x5021u) {
            uint32_t bit = 1u << (h - 0x5001u);
            s->bass_active_mask |= bit;
            s->bass_paused_mask &= ~bit;
        }
    }
    if (s->audio_cb.on_music_play_ex) {
        s->audio_cb.on_music_play_ex(h, order, row, loop, update_flags, reset, s->audio_cb.user_data);
    }
    return 1u;
}
static uint32_t sh_BASS_ChannelSetPosition(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    uint32_t pos = a[1];
    int order = (int)(pos & 0xFFFFu);
    int row   = (pos & 0x80000000u) ? (int)((pos >> 16) & 0xFFu) : (int)((pos >> 16) & 0xFFFFu);
    if (s->audio_cb.on_music_set_pos) {
        s->audio_cb.on_music_set_pos(h, order, row, s->audio_cb.user_data);
    }
    return 1u;
}
static uint32_t sh_BASS_ChannelResume(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    if (h >= 0x5001u && h < 0x5021u) {
        uint32_t bit = 1u << (h - 0x5001u);
        s->bass_active_mask |= bit;
        s->bass_paused_mask &= ~bit;
    }
    if (s->audio_cb.on_music_resume) s->audio_cb.on_music_resume(h, s->audio_cb.user_data);
    else if (s->audio_cb.on_music_play_ex) s->audio_cb.on_music_play_ex(h, -2, 0, 1, 0, 0, s->audio_cb.user_data);
    return 1u;
}
static uint32_t sh_BASS_ChannelPause(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    if (h >= 0x5001u && h < 0x5021u) {
        uint32_t bit = 1u << (h - 0x5001u);
        if (s->bass_active_mask & bit) s->bass_paused_mask |= bit;
    }
    if (s->audio_cb.on_music_pause) s->audio_cb.on_music_pause(h, s->audio_cb.user_data);
    return 1u;
}
static uint32_t sh_BASS_ChannelStop(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    if (h >= 0x5001u && h < 0x5021u) {
        uint32_t bit = 1u << (h - 0x5001u);
        s->bass_active_mask &= ~bit;
        s->bass_paused_mask &= ~bit;
    }
    if (s->audio_cb.on_music_stop) s->audio_cb.on_music_stop(h, s->audio_cb.user_data);
    return 1u;
}
static uint32_t sh_BASS_ChannelSetAttributes(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    int32_t vol = (int32_t)a[2];
    int32_t pan = (int32_t)a[3];
    int set_vol = (vol >= 0) ? 1 : 0;
    int set_pan = (pan >= -100 && pan <= 100) ? 1 : 0;
    if (vol > 100) vol = 100;
    if (s->audio_cb.on_music_set_attrs) {
        s->audio_cb.on_music_set_attrs(h, set_vol ? ((float)vol / 100.0f) : 1.0f, set_vol,
                                       set_pan ? ((float)pan / 100.0f) : 0.0f, set_pan,
                                       s->audio_cb.user_data);
    }
    return 1u;
}
static uint32_t sh_BASS_SetGlobalVolumes(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    int32_t musvol = (int32_t)a[0];
    if (musvol >= 0 && s->audio_cb.on_music_set_global_volume) {
        if (musvol > 100) musvol = 100;
        s->audio_cb.on_music_set_global_volume((float)musvol / 100.0f, s->audio_cb.user_data);
    }
    return 1u;
}
static uint32_t sh_BASS_ChannelIsActive(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    if (s->audio_cb.on_music_is_active) {
        return (uint32_t)s->audio_cb.on_music_is_active(h, s->audio_cb.user_data);
    }
    if (h >= 0x5001u && h < 0x5021u) {
        uint32_t bit = 1u << (h - 0x5001u);
        if (s->bass_active_mask & bit) return (s->bass_paused_mask & bit) ? 3u : 1u;
    }
    return 0u;
}
static uint32_t sh_BASS_SetVolume(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t vol = a[0];
    if (vol > 100u) vol = 100u;
    s->bass_global_vol = vol;
    if (s->audio_cb.on_music_set_global_volume) {
        s->audio_cb.on_music_set_global_volume((float)vol / 100.0f, s->audio_cb.user_data);
    }
    return 1u;
}
static uint32_t sh_BASS_GetVolume(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)a; (void)r;
    return s->bass_global_vol;
}
static uint32_t sh_BASS_GetInfo(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[0] && va_ok(s, a[0], 4u)) {
        uint32_t sz = n_rd32(s, a[0]);
        if (sz > 4u && sz <= 64u && va_ok(s, a[0], sz)) {
            uint8_t zero[64] = {0};
            n_wr_bytes(s, a[0] + 4u, zero, sz - 4u);
        }
    }
    return 1u;
}
static uint32_t sh_BASS_ChannelPlay(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    int restart = (a[1] != 0u) ? 1 : 0;
    int was_paused = 0;
    if (h >= 0x5001u && h < 0x5021u) {
        uint32_t bit = 1u << (h - 0x5001u);
        was_paused = (s->bass_paused_mask & bit) ? 1 : 0;
        s->bass_active_mask |= bit;
        s->bass_paused_mask &= ~bit;
    }
    if (!restart && was_paused) {
        if (s->audio_cb.on_music_resume) s->audio_cb.on_music_resume(h, s->audio_cb.user_data);
        else if (s->audio_cb.on_music_play_ex) s->audio_cb.on_music_play_ex(h, -2, 0, 1, 0, 0, s->audio_cb.user_data);
    } else if (s->audio_cb.on_music_play_ex) {
        s->audio_cb.on_music_play_ex(h, restart ? 0 : -1, 0, 0, 0, restart, s->audio_cb.user_data);
    }
    return 1u;
}
static uint32_t sh_BASS_ChannelSetFlags(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t h = a[0];
    int loop = (a[1] & 4u) ? 1 : 0;
    if (s->audio_cb.on_music_play_ex) {
        s->audio_cb.on_music_play_ex(h, -3, 0, loop, 1, 0, s->audio_cb.user_data);
    }
    return 1u;
}
static uint32_t sh_BASS_ChannelGetAttributes(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    if (a[1] && va_ok(s, a[1], 4u)) n_wr32(s, a[1], 44100u);
    if (a[2] && va_ok(s, a[2], 4u)) n_wr32(s, a[2], 100u);
    if (a[3] && va_ok(s, a[3], 4u)) n_wr32(s, a[3], 0u);
    return 1u;
}
static uint32_t sh_BASS_ChannelGetPosition(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    if (c) c->edx = 0u;
    return 0u;
}
static uint32_t sh_BASS_MusicGetAttribute(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)s; (void)c; (void)a; (void)r;
    return 100u;
}

/* =========================================================================
 * COMDLG32 Save File Dialog (kdialog / zenity)
 * ========================================================================= */

#if !defined(__ANDROID__) && !defined(__APPLE__)
static int ci_contains_kde_nat(const char *s) {
    if (!s) return 0;
    for (; *s; ++s) {
        if (tolower((unsigned char)s[0]) == 'k' &&
            tolower((unsigned char)s[1]) == 'd' &&
            tolower((unsigned char)s[2]) == 'e') {
            return 1;
        }
    }
    return 0;
}

static int find_cmd_in_path_nat(const char *cmd, char *out, size_t cap) {
    const char *path_env = getenv("PATH");
    if (!path_env || !cmd || !cmd[0]) return 0;
    const char *p = path_env;
    while (*p) {
        const char *sep = strchr(p, ':');
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        if (len > 0 && len + 1 + strlen(cmd) + 1 < cap) {
            memcpy(out, p, len);
            out[len] = '/';
            strcpy(out + len + 1, cmd);
            if (access(out, X_OK) == 0) return 1;
        }
        if (!sep) break;
        p = sep + 1;
    }
    return 0;
}

static int run_save_picker_exec(int kind, const char *bin, const char *start_path,
                                const char *title, char *out_path, size_t out_cap) {
    int pfd[2];
    if (pipe(pfd) != 0) return 0;
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return 0;
    }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[1]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        if (kind == 1) {
            char *argv[] = {
                (char *)bin,
                (char *)"--getsavefilename",
                (char *)start_path,
                (char *)"JPEG Image (*.jpg *.jpeg)",
                (char *)"--title",
                (char *)title,
                NULL
            };
            execv(bin, argv);
        } else {
            char fn_arg[1088];
            char ttl_arg[320];
            snprintf(fn_arg, sizeof(fn_arg), "--filename=%s", start_path);
            snprintf(ttl_arg, sizeof(ttl_arg), "--title=%s", title);
            char *argv[] = {
                (char *)bin,
                (char *)"--file-selection",
                (char *)"--save",
                (char *)"--confirm-overwrite",
                fn_arg,
                (char *)"--file-filter=JPEG images (*.jpg *.jpeg) | *.jpg *.jpeg",
                ttl_arg,
                NULL
            };
            execv(bin, argv);
        }
        _exit(127);
    }
    close(pfd[1]);
    size_t pos = 0;
    while (pos + 1 < out_cap) {
        ssize_t nr = read(pfd[0], out_path + pos, out_cap - 1 - pos);
        if (nr <= 0) break;
        pos += (size_t)nr;
    }
    out_path[pos] = '\0';
    close(pfd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    while (pos > 0 && (out_path[pos - 1] == '\n' || out_path[pos - 1] == '\r')) {
        out_path[--pos] = '\0';
    }
    return (WIFEXITED(st) && WEXITSTATUS(st) == 0 && pos > 0) ? 1 : 0;
}
#endif

static uint32_t sh_GetSaveFileNameA(ZcWin32Native *s, ZcCpu *c, const uint32_t *a, uint32_t r) {
    (void)c; (void)r;
    uint32_t ofn_va = a[0];
    if (!ofn_va || !va_ok(s, ofn_va, 76u)) return 0u;
    uint32_t file_va  = n_rd32(s, ofn_va + 0x1Cu);
    uint32_t max_file = n_rd32(s, ofn_va + 0x20u);
    uint32_t init_va  = n_rd32(s, ofn_va + 0x2Cu);
    uint32_t title_va = n_rd32(s, ofn_va + 0x30u);
    uint32_t ext_va   = n_rd32(s, ofn_va + 0x3Cu);
    if (!file_va || max_file < 16u || !va_ok(s, file_va, max_file)) return 0u;

    char suggested[512] = "";
    char init_dir[512] = "";
    char title[256] = "Save File";
    char defext[32] = "";
    n_rd_cstr(s, file_va, suggested, sizeof(suggested));
    if (init_va)  n_rd_cstr(s, init_va, init_dir, sizeof(init_dir));
    if (title_va) {
        n_rd_cstr(s, title_va, title, sizeof(title));
        if (!title[0]) snprintf(title, sizeof(title), "Save File");
    }
    if (ext_va) n_rd_cstr(s, ext_va, defext, sizeof(defext));

    char picked[1024] = "";
    int used_host_cb = 0;
    const char *test_override = getenv("ZC_TEST_SAVE_PATH");
    if (test_override && test_override[0]) {
        snprintf(picked, sizeof(picked), "%s", test_override);
    } else {
        const char *base_name = extract_basename_ptr(suggested[0] ? suggested : "trophy_card.jpg");
        if (s->save_dialog_cb.on_save_file_dialog) {
            int ok = s->save_dialog_cb.on_save_file_dialog(base_name, title, defext,
                                                           picked, sizeof(picked),
                                                           s->save_dialog_cb.user_data);
            if (!ok || !picked[0]) return 0u;
            used_host_cb = 1;
        } else {
#if !defined(__ANDROID__) && !defined(__APPLE__)
            const char *home = getenv("HOME");
            const char *start_dir = (home && home[0]) ? home : s->game_root;
            char start_path[1024];
            snprintf(start_path, sizeof(start_path), "%s/%s", start_dir ? start_dir : ".", base_name);

            char kdialog_bin[1024] = "", zenity_bin[1024] = "";
            int has_kd = find_cmd_in_path_nat("kdialog", kdialog_bin, sizeof(kdialog_bin));
            int has_zn = find_cmd_in_path_nat("zenity", zenity_bin, sizeof(zenity_bin));
            const char *de = getenv("XDG_CURRENT_DESKTOP");
            int prefer_kde = ci_contains_kde_nat(de);

            int kinds[2] = { 0, 0 };
            const char *bins[2] = { NULL, NULL };
            int nc = 0;
            if (prefer_kde) {
                if (has_kd) { kinds[nc] = 1; bins[nc++] = kdialog_bin; }
                if (has_zn) { kinds[nc] = 2; bins[nc++] = zenity_bin; }
            } else {
                if (has_zn) { kinds[nc] = 2; bins[nc++] = zenity_bin; }
                if (has_kd) { kinds[nc] = 1; bins[nc++] = kdialog_bin; }
            }
            if (nc == 0) {
                snprintf(picked, sizeof(picked), "%s/userdata/%s", s->game_root ? s->game_root : ".", base_name);
            } else {
                int got = 0;
                for (int i = 0; i < nc; ++i) {
                    if (run_save_picker_exec(kinds[i], bins[i], start_path, title, picked, sizeof(picked))) {
                        got = 1;
                        break;
                    }
                    /* Clean cancel on the preferred picker: stop rather than popping a second dialog */
                    break;
                }
                if (!got) return 0u;
            }
#else
            snprintf(picked, sizeof(picked), "%s/userdata/%s", s->game_root ? s->game_root : ".", base_name);
#endif
        }
    }

    size_t plen = strlen(picked);
    if (!used_host_cb && (strcasecmp(defext, "jpg") == 0 || strcasecmp(defext, "jpeg") == 0)) {
        int has_jpg = (plen >= 4 && strcasecmp(picked + plen - 4, ".jpg") == 0) ||
                      (plen >= 5 && strcasecmp(picked + plen - 5, ".jpeg") == 0);
        if (!has_jpg && plen + 5 < sizeof(picked)) {
            strcat(picked, ".jpg");
            plen += 4;
        }
    }

    snprintf(s->last_save_dialog_path, sizeof(s->last_save_dialog_path), "%s", picked);
    size_t copy_n = plen;
    if (copy_n >= (size_t)max_file) copy_n = (size_t)max_file - 1u;
    memcpy(s->arena.base + file_va, picked, copy_n);
    s->arena.base[file_va + copy_n] = '\0';
    ZC_LOGI(TAG, "GetSaveFileNameA -> \"%s\"", s->last_save_dialog_path);
    return 1u;
}

/* =========================================================================
 * COM Objects & API Registry
 * ========================================================================= */

static void init_com_objects(ZcWin32Native *s) {
    static const uint16_t dd7_args[28] = {3,1,1,1, 4,5,4,3, 5,5,1,3, 2,3,2,2, 2,2,2,1, 3,6,3,4, 3,1,1,3};
    uint32_t dd7_vt[28];
    for (int i = 0; i < 28; ++i) {
        char mn[48]; snprintf(mn, sizeof(mn), "IDirectDraw7::M%d", i);
        ZcNativeShimFn fn = sh_ReturnZero;
        if (i == 0) fn = sh_DDraw_QueryInterface; else if (i == 1) fn = sh_ReturnOne;
        else if (i == 4) fn = sh_DDraw_CreateClipper; else if (i == 6) fn = sh_DDraw_CreateSurface;
        else if (i == 11) fn = sh_DDraw_GetCaps; else if (i == 12) fn = sh_DDraw_GetDisplayMode;
        else if (i == 14) fn = sh_DDraw_GetGDISurface; else if (i == 21) fn = sh_DDraw_SetDisplayMode;
        else if (i == 23) fn = sh_DDraw_GetAvailableVidMem;
        dd7_vt[i] = register_stub(s, "DDRAW7_COM", mn, 0, dd7_args[i], fn);
    }
    s->dd_vt_va = n_wr_static_bytes(s, dd7_vt, sizeof(dd7_vt));
    s->dd_com_obj_va = zc_win32_native_guest_alloc(s, 16);
    n_wr32(s, s->dd_com_obj_va, s->dd_vt_va);

    static const uint16_t dd1_args[24] = {3,1,1,1, 4,5,4,3, 5,5,1,3, 2,3,2,2, 2,2,2,1, 3,4,3,1};
    uint32_t dd1_vt[24];
    for (int i = 0; i < 24; ++i) {
        char mn[48]; snprintf(mn, sizeof(mn), "IDirectDraw1::M%d", i);
        ZcNativeShimFn fn = sh_ReturnZero;
        if (i == 0) fn = sh_DDraw_QueryInterface; else if (i == 1) fn = sh_ReturnOne;
        else if (i == 4) fn = sh_DDraw_CreateClipper; else if (i == 6) fn = sh_DDraw_CreateSurface;
        else if (i == 11) fn = sh_DDraw_GetCaps; else if (i == 12) fn = sh_DDraw_GetDisplayMode;
        else if (i == 14) fn = sh_DDraw_GetGDISurface; else if (i == 21) fn = sh_DDraw_SetDisplayMode;
        dd1_vt[i] = register_stub(s, "DDRAW1_COM", mn, 0, dd1_args[i], fn);
    }
    uint32_t dd1_vt_va = n_wr_static_bytes(s, dd1_vt, sizeof(dd1_vt));
    s->dd1_com_obj_va = zc_win32_native_guest_alloc(s, 16);
    n_wr32(s, s->dd1_com_obj_va, dd1_vt_va);

    static const uint16_t clip_args[10] = {3,1,1,4, 2,3,2,3, 3,2};
    uint32_t clip_vt[10];
    for (int i = 0; i < 10; ++i) {
        char mn[48]; snprintf(mn, sizeof(mn), "IDDClipper::M%d", i);
        clip_vt[i] = register_stub(s, "DDRAW_CLIP", mn, 0, clip_args[i], (i == 1) ? sh_ReturnOne : sh_ReturnZero);
    }
    uint32_t clip_vt_va = n_wr_static_bytes(s, clip_vt, sizeof(clip_vt));
    s->dd_clip_obj_va = zc_win32_native_guest_alloc(s, 16);
    n_wr32(s, s->dd_clip_obj_va, clip_vt_va);

    static const uint16_t surf_args[36] = {
        3,1,1,2, 2,6,4,6, 3,3,4,3, 3,2,2,2, 3,2,2,3, 2,2,2,3, 1,5,2,1, 2,3,3,2, 2,6,2,3
    };
    uint32_t surf_vt[36];
    for (int i = 0; i < 36; ++i) {
        char mn[48]; snprintf(mn, sizeof(mn), "IDDSurface::M%d", i);
        ZcNativeShimFn fn = sh_ReturnZero;
        if (i == 0) fn = sh_DDSurf_QueryInterface; else if (i == 1) fn = sh_DDSurf_AddRef;
        else if (i == 2) fn = sh_DDSurf_Release;
        else if (i == 5) fn = sh_DDSurf_Blt; else if (i == 7) fn = sh_DDSurf_BltFast;
        else if (i == 11) fn = sh_DDSurf_Flip; else if (i == 12) fn = sh_DDSurf_GetAttachedSurface;
        else if (i == 14) fn = sh_DDSurf_GetCaps; else if (i == 17) fn = sh_DDSurf_GetDC;
        else if (i == 21) fn = sh_DDSurf_GetPixelFormat; else if (i == 22) fn = sh_DDSurf_GetSurfaceDesc;
        else if (i == 25) fn = sh_DDSurf_Lock; else if (i == 29) fn = sh_DDSurf_SetColorKey;
        else if (i == 32) fn = sh_DDSurf_Unlock;
        surf_vt[i] = register_stub(s, "DDRAW_SURF", mn, 0, surf_args[i], fn);
    }
    s->dd_surf_vt_va = n_wr_static_bytes(s, surf_vt, sizeof(surf_vt));

    static const uint16_t ds_args[12] = {3,1,1,4, 2,3,3,1, 2,2,2,2};
    uint32_t ds_vt[12];
    for (int i = 0; i < 12; ++i) {
        char mn[48]; snprintf(mn, sizeof(mn), "IDirectSound::M%d", i);
        ZcNativeShimFn fn = sh_ReturnZero;
        if (i == 1) fn = sh_ReturnOne;
        else if (i == 3) fn = sh_DSound_CreateSoundBuffer;
        else if (i == 5) fn = sh_DSound_DuplicateSoundBuffer;
        ds_vt[i] = register_stub(s, "DSOUND_COM", mn, 0, ds_args[i], fn);
    }
    uint32_t ds_vt_va = n_wr_static_bytes(s, ds_vt, sizeof(ds_vt));
    s->ds_com_obj_va = zc_win32_native_guest_alloc(s, 16);
    n_wr32(s, s->ds_com_obj_va, ds_vt_va);

    static const uint16_t dsb_args[24] = {3,1,1,2, 3,4,2,2, 2,2,3,8, 4,2,2,2, 2,2,1,5, 1,2,2,2};
    uint32_t dsb_vt[24];
    for (int i = 0; i < 24; ++i) {
        char mn[48]; snprintf(mn, sizeof(mn), "IDSBuf::M%d", i);
        ZcNativeShimFn fn = sh_ReturnZero;
        if (i == 1) fn = sh_DSBuf_AddRef;
        else if (i == 2) fn = sh_DSBuf_Release;
        else if (i == 5) fn = sh_DSBuf_GetFormat;
        else if (i == 9) fn = sh_DSBuf_GetStatus;
        else if (i == 11) fn = sh_DSBuf_Lock;
        else if (i == 12) fn = sh_DSBuf_Play;
        else if (i == 13) fn = sh_DSBuf_SetCurrentPosition;
        else if (i == 15) fn = sh_DSBuf_SetVolume;
        else if (i == 16) fn = sh_DSBuf_SetPan;
        else if (i == 17) fn = sh_DSBuf_SetFrequency;
        else if (i == 18) fn = sh_DSBuf_Stop;
        else if (i == 19) fn = sh_DSBuf_Unlock;
        dsb_vt[i] = register_stub(s, "DSOUND_BUF", mn, 0, dsb_args[i], fn);
    }
    s->ds_buf_vt_va = n_wr_static_bytes(s, dsb_vt, sizeof(dsb_vt));
    s->ds_buf_obj_va = zc_win32_native_guest_alloc(s, 16);
    n_wr32(s, s->ds_buf_obj_va, s->ds_buf_vt_va);
}

static void register_known_apis(ZcWin32Native *s) {
    /* KERNEL32.DLL */
    register_stub(s, "KERNEL32.DLL", "GetVersion", 0, 0, sh_GetVersion);
    register_stub(s, "KERNEL32.DLL", "GetVersionExA", 0, 1, sh_GetVersionExA);
    register_stub(s, "KERNEL32.DLL", "GetModuleHandleA", 0, 1, sh_GetModuleHandleA);
    register_stub(s, "KERNEL32.DLL", "GetModuleHandleW", 0, 1, sh_GetModuleHandleW);
    register_stub(s, "KERNEL32.DLL", "GetModuleFileNameA", 0, 3, sh_GetModuleFileNameA);
    register_stub(s, "KERNEL32.DLL", "LoadLibraryA", 0, 1, sh_LoadLibraryA);
    register_stub(s, "KERNEL32.DLL", "FreeLibrary", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "GetProcAddress", 0, 2, sh_GetProcAddress);
    register_stub(s, "KERNEL32.DLL", "GetCommandLineA", 0, 0, sh_GetCommandLineA);
    register_stub(s, "KERNEL32.DLL", "GetStartupInfoA", 0, 1, sh_GetStartupInfoA);
    register_stub(s, "KERNEL32.DLL", "GetEnvironmentStrings", 0, 0, sh_GetEnvironmentStrings);
    register_stub(s, "KERNEL32.DLL", "GetEnvironmentStringsW", 0, 0, sh_GetEnvironmentStringsW);
    register_stub(s, "KERNEL32.DLL", "FreeEnvironmentStringsA", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "FreeEnvironmentStringsW", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "HeapCreate", 0, 3, sh_HeapCreate);
    register_stub(s, "KERNEL32.DLL", "HeapDestroy", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "GetProcessHeap", 0, 0, sh_GetProcessHeap);
    register_stub(s, "KERNEL32.DLL", "HeapAlloc", 0, 3, sh_HeapAlloc);
    register_stub(s, "KERNEL32.DLL", "HeapReAlloc", 0, 4, sh_HeapReAlloc);
    register_stub(s, "KERNEL32.DLL", "HeapFree", 0, 3, sh_HeapFree);
    register_stub(s, "KERNEL32.DLL", "HeapSize", 0, 3, sh_HeapSize);
    register_stub(s, "KERNEL32.DLL", "VirtualAlloc", 0, 4, sh_VirtualAlloc);
    register_stub(s, "KERNEL32.DLL", "VirtualFree", 0, 3, sh_VirtualFree);
    register_stub(s, "KERNEL32.DLL", "GlobalAlloc", 0, 2, sh_GlobalAlloc);
    register_stub(s, "KERNEL32.DLL", "GlobalFree", 0, 1, sh_GlobalFree);
    register_stub(s, "KERNEL32.DLL", "GlobalLock", 0, 1, sh_GlobalLock);
    register_stub(s, "KERNEL32.DLL", "GlobalUnlock", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "LocalAlloc", 0, 2, sh_GlobalAlloc);
    register_stub(s, "KERNEL32.DLL", "LocalFree", 0, 1, sh_GlobalFree);
    register_stub(s, "KERNEL32.DLL", "GetStdHandle", 0, 1, sh_GetStdHandle);
    register_stub(s, "KERNEL32.DLL", "SetHandleCount", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "GetFileType", 0, 1, sh_GetFileType);
    register_stub(s, "KERNEL32.DLL", "TlsAlloc", 0, 0, sh_TlsAlloc);
    register_stub(s, "KERNEL32.DLL", "TlsFree", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "TlsGetValue", 0, 1, sh_TlsGetValue);
    register_stub(s, "KERNEL32.DLL", "TlsSetValue", 0, 2, sh_TlsSetValue);
    register_stub(s, "KERNEL32.DLL", "GetLastError", 0, 0, sh_GetLastError);
    register_stub(s, "KERNEL32.DLL", "SetLastError", 0, 1, sh_SetLastError);
    register_stub(s, "KERNEL32.DLL", "InitializeCriticalSection", 0, 1, sh_InitializeCriticalSection);
    register_stub(s, "KERNEL32.DLL", "InitializeCriticalSectionAndSpinCount", 0, 2, sh_InitializeCriticalSection);
    register_stub(s, "KERNEL32.DLL", "InitializeCriticalSectionEx", 0, 3, sh_InitializeCriticalSection);
    register_stub(s, "KERNEL32.DLL", "EnterCriticalSection", 0, 1, sh_EnterCriticalSection);
    register_stub(s, "KERNEL32.DLL", "TryEnterCriticalSection", 0, 1, sh_TryEnterCriticalSection);
    register_stub(s, "KERNEL32.DLL", "LeaveCriticalSection", 0, 1, sh_LeaveCriticalSection);
    register_stub(s, "KERNEL32.DLL", "DeleteCriticalSection", 0, 1, sh_DeleteCriticalSection);
    register_stub(s, "KERNEL32.DLL", "InterlockedIncrement", 0, 1, sh_InterlockedIncrement);
    register_stub(s, "KERNEL32.DLL", "InterlockedDecrement", 0, 1, sh_InterlockedDecrement);
    register_stub(s, "KERNEL32.DLL", "InterlockedExchange", 0, 2, sh_InterlockedExchange);
    register_stub(s, "KERNEL32.DLL", "GetACP", 0, 0, sh_GetACP);
    register_stub(s, "KERNEL32.DLL", "GetOEMCP", 0, 0, sh_GetOEMCP);
    register_stub(s, "KERNEL32.DLL", "IsValidCodePage", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "GetCPInfo", 0, 2, sh_GetCPInfo);
    register_stub(s, "KERNEL32.DLL", "GetStringTypeA", 0, 5, sh_GetStringTypeA);
    register_stub(s, "KERNEL32.DLL", "GetStringTypeW", 0, 4, sh_GetStringTypeW);
    register_stub(s, "KERNEL32.DLL", "MultiByteToWideChar", 0, 6, sh_MultiByteToWideChar);
    register_stub(s, "KERNEL32.DLL", "WideCharToMultiByte", 0, 8, sh_WideCharToMultiByte);
    register_stub(s, "KERNEL32.DLL", "LCMapStringA", 0, 6, sh_LCMapStringA);
    register_stub(s, "KERNEL32.DLL", "LCMapStringW", 0, 6, sh_LCMapStringW);
    register_stub(s, "KERNEL32.DLL", "GetLocaleInfoA", 0, 4, sh_GetLocaleInfoA);
    register_stub(s, "KERNEL32.DLL", "GetLocaleInfoW", 0, 4, sh_GetLocaleInfoW);
    register_stub(s, "KERNEL32.DLL", "GetCurrentProcessId", 0, 0, sh_GetCurrentProcessId);
    register_stub(s, "KERNEL32.DLL", "GetCurrentThreadId", 0, 0, sh_GetCurrentThreadId);
    register_stub(s, "KERNEL32.DLL", "GetCurrentProcess", 0, 0, sh_GetCurrentProcess);
    register_stub(s, "KERNEL32.DLL", "GetCurrentThread", 0, 0, sh_GetCurrentThread);
    register_stub(s, "KERNEL32.DLL", "ExitProcess", 0, 1, sh_ExitProcess);
    register_stub(s, "KERNEL32.DLL", "TerminateProcess", 0, 2, sh_TerminateProcess);
    register_stub(s, "KERNEL32.DLL", "GetTickCount", 0, 0, sh_GetTickCount);
    register_stub(s, "KERNEL32.DLL", "QueryPerformanceFrequency", 0, 1, sh_QueryPerformanceFrequency);
    register_stub(s, "KERNEL32.DLL", "QueryPerformanceCounter", 0, 1, sh_QueryPerformanceCounter);
    register_stub(s, "KERNEL32.DLL", "Sleep", 0, 1, sh_Sleep);
    register_stub(s, "KERNEL32.DLL", "GetSystemTimeAsFileTime", 0, 1, sh_GetSystemTimeAsFileTime);
    register_stub(s, "KERNEL32.DLL", "GetLocalTime", 0, 1, sh_GetLocalTime);
    register_stub(s, "KERNEL32.DLL", "GetSystemTime", 0, 1, sh_GetSystemTime);
    register_stub(s, "KERNEL32.DLL", "SetUnhandledExceptionFilter", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "UnhandledExceptionFilter", 0, 1, sh_UnhandledExceptionFilter);
    register_stub(s, "KERNEL32.DLL", "SetErrorMode", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "OutputDebugStringA", 0, 1, sh_OutputDebugStringA);
    register_stub(s, "KERNEL32.DLL", "CreateFileA", 0, 7, sh_CreateFileA);
    register_stub(s, "KERNEL32.DLL", "CreateFileW", 0, 7, sh_CreateFileW);
    register_stub(s, "KERNEL32.DLL", "CreateFileMappingA", 0, 6, sh_CreateFileMappingA);
    register_stub(s, "KERNEL32.DLL", "CreateFileMappingW", 0, 6, sh_CreateFileMappingW);
    register_stub(s, "KERNEL32.DLL", "OpenFileMappingA", 0, 3, sh_OpenFileMappingA);
    register_stub(s, "KERNEL32.DLL", "OpenFileMappingW", 0, 3, sh_OpenFileMappingW);
    register_stub(s, "KERNEL32.DLL", "MapViewOfFile", 0, 5, sh_MapViewOfFile);
    register_stub(s, "KERNEL32.DLL", "MapViewOfFileEx", 0, 6, sh_MapViewOfFile);
    register_stub(s, "KERNEL32.DLL", "UnmapViewOfFile", 0, 1, sh_UnmapViewOfFile);
    register_stub(s, "KERNEL32.DLL", "FindResourceA", 0, 3, sh_FindResourceA);
    register_stub(s, "KERNEL32.DLL", "SizeofResource", 0, 2, sh_SizeofResource);
    register_stub(s, "KERNEL32.DLL", "LoadResource", 0, 2, sh_LoadResource);
    register_stub(s, "KERNEL32.DLL", "LockResource", 0, 1, sh_LockResource);
    register_stub(s, "KERNEL32.DLL", "FreeResource", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "GetFileAttributesA", 0, 1, sh_GetFileAttributesA);
    register_stub(s, "KERNEL32.DLL", "GetFileSize", 0, 2, sh_GetFileSize);
    register_stub(s, "KERNEL32.DLL", "SetFilePointer", 0, 4, sh_SetFilePointer);
    register_stub(s, "KERNEL32.DLL", "ReadFile", 0, 5, sh_ReadFile);
    register_stub(s, "KERNEL32.DLL", "WriteFile", 0, 5, sh_WriteFile);
    register_stub(s, "KERNEL32.DLL", "FlushFileBuffers", 0, 1, sh_FlushFileBuffers);
    register_stub(s, "KERNEL32.DLL", "CloseHandle", 0, 1, sh_CloseHandle);
    register_stub(s, "KERNEL32.DLL", "GetCurrentDirectoryA", 0, 2, sh_GetCurrentDirectoryA);
    register_stub(s, "KERNEL32.DLL", "SetCurrentDirectoryA", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "CreateDirectoryA", 0, 2, sh_CreateDirectoryA);
    register_stub(s, "KERNEL32.DLL", "DeleteFileA", 0, 1, sh_DeleteFileA);
    register_stub(s, "KERNEL32.DLL", "FindFirstFileA", 0, 2, sh_FindFirstFileA);
    register_stub(s, "KERNEL32.DLL", "FindNextFileA", 0, 2, sh_FindNextFileA);
    register_stub(s, "KERNEL32.DLL", "FindClose", 0, 1, sh_FindClose);
    register_stub(s, "KERNEL32.DLL", "CreateEventA", 0, 4, sh_CreateEventA);
    register_stub(s, "KERNEL32.DLL", "CreateMutexA", 0, 3, sh_HeapCreate);
    register_stub(s, "KERNEL32.DLL", "SetEvent", 0, 1, sh_SetEvent);
    register_stub(s, "KERNEL32.DLL", "ResetEvent", 0, 1, sh_ResetEvent);
    register_stub(s, "KERNEL32.DLL", "WaitForSingleObject", 0, 2, sh_WaitForSingleObject);
    register_stub(s, "KERNEL32.DLL", "ReleaseMutex", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "IsBadReadPtr", 0, 2, sh_IsBadPtr);
    register_stub(s, "KERNEL32.DLL", "IsBadWritePtr", 0, 2, sh_IsBadPtr);
    register_stub(s, "KERNEL32.DLL", "IsBadStringPtrA", 0, 2, sh_IsBadStringPtrA);
    register_stub(s, "KERNEL32.DLL", "RtlUnwind", 0, 4, sh_RtlUnwind);
    register_stub(s, "KERNEL32.DLL", "CreateThread", 0, 6, sh_CreateThread);
    register_stub(s, "KERNEL32.DLL", "GetUserDefaultLCID", 0, 0, sh_GetUserDefaultLCID);
    register_stub(s, "KERNEL32.DLL", "GetSystemDefaultLCID", 0, 0, sh_GetUserDefaultLCID);
    register_stub(s, "KERNEL32.DLL", "GetThreadLocale", 0, 0, sh_GetUserDefaultLCID);
    register_stub(s, "KERNEL32.DLL", "ConvertDefaultLocale", 0, 1, sh_ConvertDefaultLocale);
    register_stub(s, "KERNEL32.DLL", "IsProcessorFeaturePresent", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "GlobalMemoryStatus", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "SetFileAttributesA", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "FileTimeToLocalFileTime", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "FileTimeToSystemTime", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "CompareStringA", 0, 6, sh_CompareStringA);
    register_stub(s, "KERNEL32.DLL", "CompareStringW", 0, 6, sh_CompareStringW);
    register_stub(s, "KERNEL32.DLL", "GetTimeZoneInformation", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "DuplicateHandle", 0, 7, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "SetThreadPriority", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "GetThreadPriority", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "MulDiv", 0, 3, sh_MulDiv);
    register_stub(s, "KERNEL32.DLL", "GetWindowsDirectoryA", 0, 2, sh_GetWindowsDirectoryA);
    register_stub(s, "KERNEL32.DLL", "GetSystemDirectoryA", 0, 2, sh_GetSystemDirectoryA);
    register_stub(s, "KERNEL32.DLL", "VirtualQuery", 0, 3, sh_VirtualQuery);
    register_stub(s, "KERNEL32.DLL", "VirtualProtect", 0, 4, sh_VirtualProtect);
    register_stub(s, "KERNEL32.DLL", "GetSystemInfo", 0, 1, sh_GetSystemInfo);
    register_stub(s, "KERNEL32.DLL", "GetFileTime", 0, 4, sh_GetFileTime);
    register_stub(s, "KERNEL32.DLL", "RaiseException", 0, 4, sh_RaiseException);
    register_stub(s, "KERNEL32.DLL", "ExitThread", 0, 1, sh_ExitThread);
    register_stub(s, "KERNEL32.DLL", "ResumeThread", 0, 1, sh_ResumeThread);
    register_stub(s, "KERNEL32.DLL", "GetDriveTypeA", 0, 1, sh_GetFileType);
    register_stub(s, "KERNEL32.DLL", "GetFullPathNameA", 0, 4, sh_GetFullPathNameA);
    register_stub(s, "KERNEL32.DLL", "GetTimeFormatA", 0, 6, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "GetDateFormatA", 0, 6, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "EnumSystemLocalesA", 0, 2, sh_EnumSystemLocalesA);
    register_stub(s, "KERNEL32.DLL", "IsValidLocale", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "IsBadCodePtr", 0, 1, sh_IsBadCodePtr);
    register_stub(s, "KERNEL32.DLL", "SetStdHandle", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "SetEnvironmentVariableA", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "SetEndOfFile", 0, 1, sh_SetEndOfFile);
    register_stub(s, "KERNEL32.DLL", "RemoveDirectoryA", 0, 1, sh_RemoveDirectoryA);
    register_stub(s, "KERNEL32.DLL", "GetDiskFreeSpaceA", 0, 5, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "SetDllDirectoryA", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "lstrlenA", 0, 1, sh_msvcrt_strlen);
    register_stub(s, "KERNEL32.DLL", "DisableThreadLibraryCalls", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "FlushInstructionCache", 0, 3, sh_FlushInstructionCache);
    register_stub(s, "KERNEL32.DLL", "LoadLibraryW", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "IsDebuggerPresent", 0, 0, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "GetEnvironmentVariableA", 0, 3, sh_GetEnvironmentVariableA);
    register_stub(s, "KERNEL32.DLL", "GetPrivateProfileIntA", 0, 4, sh_GetPrivateProfileIntA);
    register_stub(s, "KERNEL32.DLL", "GetPrivateProfileStringA", 0, 6, sh_GetPrivateProfileStringA);
    register_stub(s, "KERNEL32.DLL", "WritePrivateProfileStringA", 0, 4, sh_WritePrivateProfileStringA);
    register_stub(s, "KERNEL32.DLL", "CreateSemaphoreA", 0, 4, sh_HeapCreate);
    register_stub(s, "KERNEL32.DLL", "ReleaseSemaphore", 0, 3, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "WaitForSingleObjectEx", 0, 3, sh_WaitForSingleObject);
    register_stub(s, "KERNEL32.DLL", "WaitForMultipleObjects", 0, 4, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "AddVectoredExceptionHandler", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "RemoveVectoredExceptionHandler", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "SuspendThread", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "GetThreadContext", 0, 2, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "SetThreadContext", 0, 2, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "GetProcessAffinityMask", 0, 3, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "SetProcessAffinityMask", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "OpenProcess", 0, 3, sh_GetCurrentProcess);
    register_stub(s, "KERNEL32.DLL", "GetHandleInformation", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "GetFileAttributesExA", 0, 3, sh_GetFileAttributesExA);
    register_stub(s, "KERNEL32.DLL", "CopyFileA", 0, 3, sh_CopyFileA);
    register_stub(s, "KERNEL32.DLL", "MoveFileA", 0, 2, sh_MoveFileA);
    register_stub(s, "KERNEL32.DLL", "MoveFileExA", 0, 3, sh_MoveFileExA);
    register_stub(s, "KERNEL32.DLL", "CompareFileTime", 0, 2, sh_CompareFileTime);
    register_stub(s, "KERNEL32.DLL", "IsDBCSLeadByteEx", 0, 2, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "InitializeConditionVariable", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "SleepConditionVariableCS", 0, 3, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "WakeConditionVariable", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "EncodePointer", 0, 1, sh_EncodePointer);
    register_stub(s, "KERNEL32.DLL", "DecodePointer", 0, 1, sh_DecodePointer);
    register_stub(s, "KERNEL32.DLL", "EncodeSystemPointer", 0, 1, sh_EncodePointer);
    register_stub(s, "KERNEL32.DLL", "DecodeSystemPointer", 0, 1, sh_DecodePointer);
    register_stub(s, "KERNEL32.DLL", "FlsAlloc", 0, 1, sh_TlsAlloc);
    register_stub(s, "KERNEL32.DLL", "FlsFree", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "FlsGetValue", 0, 1, sh_TlsGetValue);
    register_stub(s, "KERNEL32.DLL", "FlsSetValue", 0, 2, sh_TlsSetValue);
    register_stub(s, "KERNEL32.DLL", "InterlockedCompareExchange", 0, 3, sh_InterlockedCompareExchange);
    register_stub(s, "KERNEL32.DLL", "InterlockedExchangeAdd", 0, 2, sh_InterlockedExchangeAdd);
    register_stub(s, "KERNEL32.DLL", "InitializeSListHead", 0, 1, sh_InitializeSListHead);
    register_stub(s, "KERNEL32.DLL", "InterlockedFlushSList", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "HeapSetInformation", 0, 4, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "HeapQueryInformation", 0, 5, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "GetModuleHandleExA", 0, 3, sh_GetModuleHandleExA);
    register_stub(s, "KERNEL32.DLL", "GetModuleHandleExW", 0, 3, sh_GetModuleHandleExW);
    register_stub(s, "KERNEL32.DLL", "GetModuleFileNameW", 0, 3, sh_GetModuleFileNameW);
    register_stub(s, "KERNEL32.DLL", "GetCommandLineW", 0, 0, sh_GetCommandLineW);
    register_stub(s, "KERNEL32.DLL", "GetStartupInfoW", 0, 1, sh_GetStartupInfoA);
    register_stub(s, "KERNEL32.DLL", "GetVersionExW", 0, 1, sh_GetVersionExA);
    register_stub(s, "KERNEL32.DLL", "GetTickCount64", 0, 0, sh_GetTickCount64);
    register_stub(s, "KERNEL32.DLL", "SetThreadStackGuarantee", 0, 1, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "GetConsoleCP", 0, 0, sh_GetACP);
    register_stub(s, "KERNEL32.DLL", "GetConsoleOutputCP", 0, 0, sh_GetACP);
    register_stub(s, "KERNEL32.DLL", "GetConsoleMode", 0, 2, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "WriteConsoleA", 0, 5, sh_WriteFile);
    register_stub(s, "KERNEL32.DLL", "WriteConsoleW", 0, 5, sh_WriteConsoleW);
    register_stub(s, "KERNEL32.DLL", "SetFilePointerEx", 0, 5, sh_SetFilePointerEx);
    register_stub(s, "KERNEL32.DLL", "GetFileSizeEx", 0, 2, sh_GetFileSizeEx);
    register_stub(s, "KERNEL32.DLL", "CreateActCtxA", 0, 1, sh_ReturnInvalidHandle);
    register_stub(s, "KERNEL32.DLL", "CreateActCtxW", 0, 1, sh_ReturnInvalidHandle);
    register_stub(s, "KERNEL32.DLL", "ActivateActCtx", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "DeactivateActCtx", 0, 2, sh_ReturnOne);
    register_stub(s, "KERNEL32.DLL", "ReleaseActCtx", 0, 1, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "VerifyVersionInfoA", 0, 4, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "VerifyVersionInfoW", 0, 4, sh_ReturnZero);
    register_stub(s, "KERNEL32.DLL", "VerSetConditionMask", 0, 4, sh_ReturnZero);

    /* MSVCRT.DLL */
    register_stub(s, "MSVCRT.DLL", "_initterm", 0, 0xFFFFu, sh_msvcrt_initterm);
    register_stub(s, "MSVCRT.DLL", "_initterm_e", 0, 0xFFFFu, sh_msvcrt_initterm_e);
    register_stub(s, "MSVCRT.DLL", "_crt_atexit", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_register_onexit_function", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_initialize_onexit_table", 0, 0xFFFFu, sh_msvcrt_init_onexit_table);
    register_stub(s, "MSVCRT.DLL", "_execute_onexit_table", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_configure_narrow_argv", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_initialize_narrow_environment", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_get_initial_narrow_environment", 0, 0xFFFFu, sh_msvcrt_init_narrow_env);
    register_stub(s, "MSVCRT.DLL", "__p___argc", 0, 0xFFFFu, sh_msvcrt_p_argc);
    register_stub(s, "MSVCRT.DLL", "__p___argv", 0, 0xFFFFu, sh_msvcrt_p_argv);
    register_stub(s, "MSVCRT.DLL", "__p__commode", 0, 0xFFFFu, sh_msvcrt_p_commode);
    register_stub(s, "MSVCRT.DLL", "__p__fmode", 0, 0xFFFFu, sh_msvcrt_p_fmode);
    register_stub(s, "MSVCRT.DLL", "_set_fmode", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_set_app_type", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_set_new_mode", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_configthreadlocale", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_controlfp_s", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_seh_filter_exe", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_seh_filter_dll", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_register_thread_local_exe_atexit_callback", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "__acrt_iob_func", 0, 0xFFFFu, sh_msvcrt_acrt_iob_func);
    register_stub(s, "MSVCRT.DLL", "__stdio_common_vsprintf", 0, 0xFFFFu, sh_msvcrt_stdio_common_vsprintf);
    register_stub(s, "MSVCRT.DLL", "__stdio_common_vfprintf", 0, 0xFFFFu, sh_msvcrt_stdio_common_vfprintf);
    register_stub(s, "MSVCRT.DLL", "_c_exit", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_cexit", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_exit", 0, 0xFFFFu, sh_ExitProcess);
    register_stub(s, "MSVCRT.DLL", "terminate", 0, 0xFFFFu, sh_ExitProcess);
    register_stub(s, "MSVCRT.DLL", "_invalid_parameter_noinfo_noreturn", 0, 0xFFFFu, sh_ExitProcess);
    register_stub(s, "MSVCRT.DLL", "__setusermatherr", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_amsg_exit", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_lock", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_unlock", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_errno", 0, 0xFFFFu, sh_msvcrt_errno);
    register_stub(s, "MSVCRT.DLL", "__p__iob", 0, 0xFFFFu, sh_msvcrt_piob);
    register_stub(s, "MSVCRT.DLL", "__p___mb_cur_max", 0, 0xFFFFu, sh_msvcrt_pmbcur);
    register_stub(s, "MSVCRT.DLL", "malloc", 0, 0xFFFFu, sh_msvcrt_malloc);
    register_stub(s, "MSVCRT.DLL", "calloc", 0, 0xFFFFu, sh_msvcrt_calloc);
    register_stub(s, "MSVCRT.DLL", "realloc", 0, 0xFFFFu, sh_msvcrt_realloc);
    register_stub(s, "MSVCRT.DLL", "free", 0, 0xFFFFu, sh_msvcrt_free);
    register_stub(s, "MSVCRT.DLL", "memcpy", 0, 0xFFFFu, sh_msvcrt_memcpy);
    register_stub(s, "MSVCRT.DLL", "memmove", 0, 0xFFFFu, sh_msvcrt_memcpy);
    register_stub(s, "MSVCRT.DLL", "memset", 0, 0xFFFFu, sh_msvcrt_memset);
    register_stub(s, "MSVCRT.DLL", "memcmp", 0, 0xFFFFu, sh_msvcrt_memcmp);
    register_stub(s, "MSVCRT.DLL", "strlen", 0, 0xFFFFu, sh_msvcrt_strlen);
    register_stub(s, "MSVCRT.DLL", "strcmp", 0, 0xFFFFu, sh_msvcrt_strcmp);
    register_stub(s, "MSVCRT.DLL", "_stricmp", 0, 0xFFFFu, sh_msvcrt_stricmp);
    register_stub(s, "MSVCRT.DLL", "strncmp", 0, 0xFFFFu, sh_msvcrt_strncmp);
    register_stub(s, "MSVCRT.DLL", "_strnicmp", 0, 0xFFFFu, sh_msvcrt_strnicmp);
    register_stub(s, "MSVCRT.DLL", "strcpy", 0, 0xFFFFu, sh_msvcrt_strcpy);
    register_stub(s, "MSVCRT.DLL", "strncpy", 0, 0xFFFFu, sh_msvcrt_strncpy);
    register_stub(s, "MSVCRT.DLL", "strncat", 0, 0xFFFFu, sh_msvcrt_strncat);
    register_stub(s, "MSVCRT.DLL", "_strdup", 0, 0xFFFFu, sh_msvcrt_strdup);
    register_stub(s, "MSVCRT.DLL", "strchr", 0, 0xFFFFu, sh_msvcrt_strchr);
    register_stub(s, "MSVCRT.DLL", "strrchr", 0, 0xFFFFu, sh_msvcrt_strrchr);
    register_stub(s, "MSVCRT.DLL", "strstr", 0, 0xFFFFu, sh_msvcrt_strstr);
    register_stub(s, "MSVCRT.DLL", "_snprintf", 0, 0xFFFFu, sh_msvcrt_snprintf);
    register_stub(s, "MSVCRT.DLL", "_vsnprintf", 0, 0xFFFFu, sh_msvcrt_vsnprintf);
    register_stub(s, "MSVCRT.DLL", "printf", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "fprintf", 0, 0xFFFFu, sh_msvcrt_fprintf);
    register_stub(s, "MSVCRT.DLL", "vfprintf", 0, 0xFFFFu, sh_msvcrt_vfprintf);
    register_stub(s, "MSVCRT.DLL", "fopen", 0, 0xFFFFu, sh_msvcrt_fopen);
    register_stub(s, "MSVCRT.DLL", "fread", 0, 0xFFFFu, sh_msvcrt_fread);
    register_stub(s, "MSVCRT.DLL", "fwrite", 0, 0xFFFFu, sh_msvcrt_fwrite);
    register_stub(s, "MSVCRT.DLL", "fgets", 0, 0xFFFFu, sh_msvcrt_fgets);
    register_stub(s, "MSVCRT.DLL", "fclose", 0, 0xFFFFu, sh_msvcrt_fclose);
    register_stub(s, "MSVCRT.DLL", "fflush", 0, 0xFFFFu, sh_msvcrt_fflush);
    register_stub(s, "MSVCRT.DLL", "fseek", 0, 0xFFFFu, sh_msvcrt_fseek);
    register_stub(s, "MSVCRT.DLL", "ftell", 0, 0xFFFFu, sh_msvcrt_ftell);
    register_stub(s, "MSVCRT.DLL", "atoi", 0, 0xFFFFu, sh_msvcrt_atoi);
    register_stub(s, "MSVCRT.DLL", "tolower", 0, 0xFFFFu, sh_msvcrt_tolower);
    register_stub(s, "MSVCRT.DLL", "toupper", 0, 0xFFFFu, sh_msvcrt_toupper);
    register_stub(s, "MSVCRT.DLL", "isalpha", 0, 0xFFFFu, sh_msvcrt_isalpha);
    register_stub(s, "MSVCRT.DLL", "isdigit", 0, 0xFFFFu, sh_msvcrt_isdigit);
    register_stub(s, "MSVCRT.DLL", "isalnum", 0, 0xFFFFu, sh_msvcrt_isalnum);
    register_stub(s, "MSVCRT.DLL", "islower", 0, 0xFFFFu, sh_msvcrt_islower);
    register_stub(s, "MSVCRT.DLL", "isupper", 0, 0xFFFFu, sh_msvcrt_isupper);
    register_stub(s, "MSVCRT.DLL", "isspace", 0, 0xFFFFu, sh_msvcrt_isspace);
    register_stub(s, "MSVCRT.DLL", "isxdigit", 0, 0xFFFFu, sh_msvcrt_isxdigit);
    register_stub(s, "MSVCRT.DLL", "strtol", 0, 0xFFFFu, sh_msvcrt_strtol);
    register_stub(s, "MSVCRT.DLL", "strtoul", 0, 0xFFFFu, sh_msvcrt_strtoul);
    register_stub(s, "MSVCRT.DLL", "_strtoi64", 0, 0xFFFFu, sh_msvcrt_strtol);
    register_stub(s, "MSVCRT.DLL", "_strtoui64", 0, 0xFFFFu, sh_msvcrt_strtoul);
    register_stub(s, "MSVCRT.DLL", "atof", 0, 0xFFFFu, sh_msvcrt_atof);
    register_stub(s, "MSVCRT.DLL", "strtod", 0, 0xFFFFu, sh_msvcrt_atof);
    register_stub(s, "MSVCRT.DLL", "tanh", 0, 0xFFFFu, sh_msvcrt_tanh);
    register_stub(s, "MSVCRT.DLL", "sinh", 0, 0xFFFFu, sh_msvcrt_sinh);
    register_stub(s, "MSVCRT.DLL", "cosh", 0, 0xFFFFu, sh_msvcrt_cosh);
    register_stub(s, "MSVCRT.DLL", "ldexp", 0, 0xFFFFu, sh_msvcrt_ldexp);
    register_stub(s, "MSVCRT.DLL", "exp", 0, 0xFFFFu, sh_msvcrt_exp);
    register_stub(s, "MSVCRT.DLL", "log", 0, 0xFFFFu, sh_msvcrt_log);
    register_stub(s, "MSVCRT.DLL", "log10", 0, 0xFFFFu, sh_msvcrt_log10);
    register_stub(s, "MSVCRT.DLL", "pow", 0, 0xFFFFu, sh_msvcrt_pow);
    register_stub(s, "MSVCRT.DLL", "sin", 0, 0xFFFFu, sh_msvcrt_sin);
    register_stub(s, "MSVCRT.DLL", "cos", 0, 0xFFFFu, sh_msvcrt_cos);
    register_stub(s, "MSVCRT.DLL", "tan", 0, 0xFFFFu, sh_msvcrt_tan);
    register_stub(s, "MSVCRT.DLL", "atan2", 0, 0xFFFFu, sh_msvcrt_atan2);
    register_stub(s, "MSVCRT.DLL", "sqrt", 0, 0xFFFFu, sh_msvcrt_sqrt);
    register_stub(s, "MSVCRT.DLL", "floor", 0, 0xFFFFu, sh_msvcrt_floor);
    register_stub(s, "MSVCRT.DLL", "ceil", 0, 0xFFFFu, sh_msvcrt_ceil);
    register_stub(s, "MSVCRT.DLL", "fmod", 0, 0xFFFFu, sh_msvcrt_fmod);
    register_stub(s, "MSVCRT.DLL", "fabs", 0, 0xFFFFu, sh_msvcrt_fabs);
    register_stub(s, "MSVCRT.DLL", "memchr", 0, 0xFFFFu, sh_msvcrt_memchr);
    register_stub(s, "MSVCRT.DLL", "wcslen", 0, 0xFFFFu, sh_msvcrt_wcslen);
    register_stub(s, "MSVCRT.DLL", "_ultoa", 0, 0xFFFFu, sh_msvcrt_ultoa);
    register_stub(s, "MSVCRT.DLL", "rand_s", 0, 0xFFFFu, sh_msvcrt_rand_s);
    register_stub(s, "MSVCRT.DLL", "localeconv", 0, 0xFFFFu, sh_msvcrt_localeconv);
    register_stub(s, "MSVCRT.DLL", "qsort", 0, 0xFFFFu, sh_msvcrt_qsort);
    register_stub(s, "MSVCRT.DLL", "_setjmp3", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "longjmp", 0, 0xFFFFu, sh_msvcrt_warn_stub);
    register_stub(s, "MSVCRT.DLL", "_vsnwprintf", 0, 0xFFFFu, sh_GetCurrentProcess);
    register_stub(s, "MSVCRT.DLL", "___lc_codepage_func", 0, 0xFFFFu, sh_GetACP);
    register_stub(s, "MSVCRT.DLL", "___mb_cur_max_func", 0, 0xFFFFu, sh_ReturnOne);
    register_stub(s, "MSVCRT.DLL", "_get_osfhandle", 0, 0xFFFFu, sh_GetCurrentProcess);
    register_stub(s, "MSVCRT.DLL", "_write", 0, 0xFFFFu, sh_ReturnOne);
    register_stub(s, "MSVCRT.DLL", "fgetwc", 0, 0xFFFFu, sh_GetCurrentProcess);
    register_stub(s, "MSVCRT.DLL", "fputc", 0, 0xFFFFu, sh_msvcrt_fputc);
    register_stub(s, "MSVCRT.DLL", "fputs", 0, 0xFFFFu, sh_msvcrt_fputs);
    register_stub(s, "MSVCRT.DLL", "getc", 0, 0xFFFFu, sh_GetCurrentProcess);
    register_stub(s, "MSVCRT.DLL", "ungetc", 0, 0xFFFFu, sh_GlobalLock);
    register_stub(s, "MSVCRT.DLL", "abort", 0, 0xFFFFu, sh_ExitProcess);
    register_stub(s, "MSVCRT.DLL", "exit", 0, 0xFFFFu, sh_ExitProcess);
    register_stub(s, "MSVCRT.DLL", "getenv", 0, 0xFFFFu, sh_getenv);
    register_stub(s, "MSVCRT.DLL", "setlocale", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "srand", 0, 0xFFFFu, sh_msvcrt_srand);
    register_stub(s, "MSVCRT.DLL", "rand", 0, 0xFFFFu, sh_msvcrt_rand);
    register_stub(s, "MSVCRT.DLL", "strerror", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(s, "MSVCRT.DLL", "_beginthreadex", 0, 0xFFFFu, sh_msvcrt_beginthreadex);
    register_stub(s, "MSVCRT.DLL", "_endthreadex", 0, 0xFFFFu, sh_ExitThread);

    /* WINMM.DLL */
    register_stub(s, "WINMM.DLL", "timeGetTime", 0, 0, sh_GetTickCount);
    register_stub(s, "WINMM.DLL", "PlaySoundA", 0, 3, sh_ReturnOne);
    register_stub(s, "WINMM.DLL", "timeBeginPeriod", 0, 1, sh_ReturnZero);
    register_stub(s, "WINMM.DLL", "timeEndPeriod", 0, 1, sh_ReturnZero);
    register_stub(s, "WINMM.DLL", "timeGetDevCaps", 0, 2, sh_ReturnZero);
    register_stub(s, "WINMM.DLL", "mixerClose", 0, 1, sh_ReturnZero);
    register_stub(s, "WINMM.DLL", "mixerGetControlDetailsA", 0, 3, sh_ReturnOne);
    register_stub(s, "WINMM.DLL", "mixerGetLineControlsA", 0, 3, sh_ReturnOne);
    register_stub(s, "WINMM.DLL", "mixerGetLineInfoA", 0, 3, sh_ReturnOne);
    register_stub(s, "WINMM.DLL", "mixerGetDevCapsA", 0, 3, sh_ReturnOne);
    register_stub(s, "WINMM.DLL", "mixerOpen", 0, 5, sh_ReturnOne);
    register_stub(s, "WINMM.DLL", "mixerSetControlDetails", 0, 3, sh_ReturnOne);

    /* USER32.DLL */
    register_stub(s, "USER32.DLL", "MessageBoxA", 0, 4, sh_MessageBoxA);
    register_stub(s, "USER32.DLL", "MessageBoxW", 0, 4, sh_MessageBoxW);
    register_stub(s, "USER32.DLL", "RegisterClassA", 0, 1, sh_RegisterClassA);
    register_stub(s, "USER32.DLL", "RegisterClassExA", 0, 1, sh_RegisterClassExA);
    register_stub(s, "USER32.DLL", "CreateWindowExA", 0, 12, sh_CreateWindowExA);
    register_stub(s, "USER32.DLL", "CreateWindowExW", 0, 12, sh_CreateWindowExW);
    register_stub(s, "USER32.DLL", "ShowWindow", 0, 2, sh_ShowWindow);
    register_stub(s, "USER32.DLL", "UpdateWindow", 0, 1, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "DestroyWindow", 0, 1, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "PeekMessageA", 0, 5, sh_PeekMessageA);
    register_stub(s, "USER32.DLL", "GetMessageA", 0, 4, sh_GetMessageA);
    register_stub(s, "USER32.DLL", "TranslateMessage", 0, 1, sh_TranslateMessage);
    register_stub(s, "USER32.DLL", "DispatchMessageA", 0, 1, sh_DispatchMessageA);
    register_stub(s, "USER32.DLL", "CallWindowProcA", 0, 5, sh_CallWindowProcA);
    register_stub(s, "USER32.DLL", "PostQuitMessage", 0, 1, sh_PostQuitMessage);
    register_stub(s, "USER32.DLL", "DefWindowProcA", 0, 4, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "DefWindowProcW", 0, 4, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "GetSystemMetrics", 0, 1, sh_GetSystemMetrics);
    register_stub(s, "USER32.DLL", "LoadCursorA", 0, 2, sh_LoadCursorA);
    register_stub(s, "USER32.DLL", "LoadIconA", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "SetCursor", 0, 1, sh_SetCursor);
    register_stub(s, "USER32.DLL", "ShowCursor", 0, 1, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "GetDesktopWindow", 0, 0, sh_GetProcessHeap);
    register_stub(s, "USER32.DLL", "AdjustWindowRect", 0, 3, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "AdjustWindowRectEx", 0, 4, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "SetWindowPos", 0, 7, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "MoveWindow", 0, 6, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "GetClientRect", 0, 2, sh_GetClientRect);
    register_stub(s, "USER32.DLL", "GetWindowRect", 0, 2, sh_GetClientRect);
    register_stub(s, "USER32.DLL", "GetWindowInfo", 0, 2, sh_GetWindowInfo);
    register_stub(s, "USER32.DLL", "GetWindowPlacement", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "ClientToScreen", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "ScreenToClient", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "GetKeyState", 0, 1, sh_GetKeyState);
    register_stub(s, "USER32.DLL", "GetAsyncKeyState", 0, 1, sh_GetKeyState);
    register_stub(s, "USER32.DLL", "GetCursorPos", 0, 1, sh_GetCursorPos);
    register_stub(s, "USER32.DLL", "WindowFromPoint", 0, 2, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "SetCapture", 0, 1, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "ReleaseCapture", 0, 0, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "wsprintfA", 0, 0xFFFFu, sh_wsprintfA);
    register_stub(s, "USER32.DLL", "SetTimer", 0, 4, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "KillTimer", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "FindWindowA", 0, 2, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "SetForegroundWindow", 0, 1, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "SetFocus", 0, 1, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "GetActiveWindow", 0, 0, sh_GetMainHwnd);
    register_stub(s, "USER32.DLL", "GetFocus", 0, 0, sh_GetMainHwnd);
    register_stub(s, "USER32.DLL", "SetWindowTextA", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "GetWindowTextA", 0, 3, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "SetWindowLongA", 0, 3, sh_SetWindowLongA);
    register_stub(s, "USER32.DLL", "GetWindowLongA", 0, 2, sh_GetWindowLongA);
    register_stub(s, "USER32.DLL", "SendMessageA", 0, 4, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "PostMessageA", 0, 4, sh_PostMessageA);
    register_stub(s, "USER32.DLL", "PostThreadMessageA", 0, 4, sh_PostThreadMessageA);
    register_stub(s, "USER32.DLL", "RegisterWindowMessageA", 0, 1, sh_RegisterClassA);
    register_stub(s, "USER32.DLL", "IsWindow", 0, 1, sh_IsWindow);
    register_stub(s, "USER32.DLL", "IsWindowVisible", 0, 1, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "IsIconic", 0, 1, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "EnumWindows", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "EnumDisplaySettingsA", 0, 3, sh_EnumDisplaySettingsA);
    register_stub(s, "USER32.DLL", "ChangeDisplaySettingsA", 0, 2, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "CreateCaret", 0, 4, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "DestroyCaret", 0, 0, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "ShowCaret", 0, 1, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "HideCaret", 0, 1, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "SetCaretPos", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "GetLastInputInfo", 0, 1, sh_GetLastInputInfo);
    register_stub(s, "USER32.DLL", "CloseWindow", 0, 1, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "LoadStringA", 0, 4, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "BeginPaint", 0, 2, sh_GetDC);
    register_stub(s, "USER32.DLL", "EndPaint", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "FillRect", 0, 3, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "OffsetRect", 0, 3, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "DrawTextA", 0, 5, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "DrawTextExA", 0, 6, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "CreateCursor", 0, 7, sh_CreateCursor);
    register_stub(s, "USER32.DLL", "DestroyCursor", 0, 1, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "OpenClipboard", 0, 1, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "CloseClipboard", 0, 0, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "EmptyClipboard", 0, 0, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "SetClipboardData", 0, 2, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "GetClipboardData", 0, 1, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "EndDialog", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "GetDlgItem", 0, 2, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "DialogBoxIndirectParamA", 0, 5, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "IsDialogMessageA", 0, 2, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "GetSysColor", 0, 1, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "GetSysColorBrush", 0, 1, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "SystemParametersInfoA", 0, 4, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "GetDC", 0, 1, sh_GetDC);
    register_stub(s, "USER32.DLL", "ReleaseDC", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "InvalidateRect", 0, 3, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "GetForegroundWindow", 0, 0, sh_GetMainHwnd);
    register_stub(s, "USER32.DLL", "PtInRect", 0, 3, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "EqualRect", 0, 2, sh_ReturnZero);
    register_stub(s, "USER32.DLL", "MapWindowPoints", 0, 4, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "CreateIconIndirect", 0, 1, sh_CreateIconIndirect);
    register_stub(s, "USER32.DLL", "DestroyIcon", 0, 1, sh_DestroyIcon);
    register_stub(s, "USER32.DLL", "TrackMouseEvent", 0, 1, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "UnregisterClassA", 0, 2, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "GetProcessWindowStation", 0, 0, sh_ReturnOne);
    register_stub(s, "USER32.DLL", "GetLastActivePopup", 0, 1, sh_GetDC);
    register_stub(s, "USER32.DLL", "GetUserObjectInformationA", 0, 5, sh_ReturnZero);

    /* VERSION / GDI32 / ADVAPI32 / OLE / SHELL / WSOCK / DDRAW / DSOUND / BASS */
    register_stub(s, "VERSION.DLL", "GetFileVersionInfoSizeA", 0, 2, sh_ReturnZero);
    register_stub(s, "VERSION.DLL", "GetFileVersionInfoA", 0, 4, sh_ReturnZero);
    register_stub(s, "VERSION.DLL", "VerQueryValueA", 0, 4, sh_ReturnZero);
    register_stub(s, "GDI32.DLL", "GetDeviceCaps", 0, 2, sh_GetDeviceCaps);
    register_stub(s, "GDI32.DLL", "GetStockObject", 0, 1, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "CreateCompatibleDC", 0, 1, sh_GetDC);
    register_stub(s, "GDI32.DLL", "DeleteDC", 0, 1, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "SelectObject", 0, 2, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "DeleteObject", 0, 1, sh_DeleteObject);
    register_stub(s, "GDI32.DLL", "CreateFontA", 0, 14, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "CreateFontIndirectA", 0, 1, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "CreateSolidBrush", 0, 1, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "GetTextMetricsA", 0, 2, sh_GetTextMetricsA);
    register_stub(s, "GDI32.DLL", "GetTextExtentPoint32A", 0, 4, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "TextOutA", 0, 5, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "SetTextColor", 0, 2, sh_ReturnZero);
    register_stub(s, "GDI32.DLL", "SetBkMode", 0, 2, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "GetObjectA", 0, 3, sh_ReturnZero);
    register_stub(s, "GDI32.DLL", "IntersectClipRect", 0, 5, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "BitBlt", 0, 9, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "CreateBitmap", 0, 5, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "CreateCompatibleBitmap", 0, 3, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "CreateDIBSection", 0, 6, sh_CreateDIBSection);
    register_stub(s, "GDI32.DLL", "CreatePen", 0, 3, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "CreateRectRgn", 0, 4, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "SelectClipRgn", 0, 2, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "SetBkColor", 0, 2, sh_ReturnZero);
    register_stub(s, "GDI32.DLL", "MoveToEx", 0, 4, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "LineTo", 0, 3, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "Rectangle", 0, 5, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "RoundRect", 0, 7, sh_ReturnOne);
    register_stub(s, "GDI32.DLL", "SetDIBitsToDevice", 0, 12, sh_gdi32_SetDIBitsToDevice);
    register_stub(s, "ADVAPI32.DLL", "RegOpenKeyA", 0, 3, sh_RegOpenKeyA);
    register_stub(s, "ADVAPI32.DLL", "RegOpenKeyExA", 0, 5, sh_RegOpenKeyExA);
    register_stub(s, "ADVAPI32.DLL", "RegCreateKeyExA", 0, 9, sh_RegCreateKeyExA);
    register_stub(s, "ADVAPI32.DLL", "RegQueryValueExA", 0, 6, sh_RegQueryValueExA);
    register_stub(s, "ADVAPI32.DLL", "RegSetValueExA", 0, 6, sh_RegSetValueExA);
    register_stub(s, "ADVAPI32.DLL", "RegDeleteValueA", 0, 2, sh_RegDeleteValueA);
    register_stub(s, "ADVAPI32.DLL", "RegCloseKey", 0, 1, sh_RegCloseKey);
    register_stub(s, "OLE32.DLL", "CoInitialize", 0, 1, sh_ReturnZero);
    register_stub(s, "OLE32.DLL", "CoUninitialize", 0, 0, sh_ReturnZero);
    register_stub(s, "OLE32.DLL", "CoCreateInstance", 0, 5, sh_ReturnZero);
    register_stub(s, "OLEAUT32.DLL", "SysAllocString", 2, 1, sh_SysAllocString);
    register_stub(s, "OLEAUT32.DLL", "SysFreeString", 6, 1, sh_SysFreeString);
    register_stub(s, "OLEAUT32.DLL", "VariantClear", 9, 1, sh_VariantClear);
    register_stub(s, "SHELL32.DLL", "ShellExecuteA", 0, 6, sh_ShellExecuteA);
    register_stub(s, "SHELL32.DLL", "ShellExecuteW", 0, 6, sh_ShellExecuteW);
    register_stub(s, "COMDLG32.DLL", "GetSaveFileNameA", 0, 1, sh_GetSaveFileNameA);
    register_stub(s, "ZUMARES.DLL", "DoMessage", 0, 2, sh_ZumaRes_DoMessage);
    register_stub(s, "WSOCK32.DLL", "WSAStartup", 115, 2, sh_WSAStartup);
    register_stub(s, "WSOCK32.DLL", "WSACleanup", 116, 0, sh_ReturnZero);
    register_stub(s, "WSOCK32.DLL", "__WSAFDIsSet", 151, 2, sh_ReturnZero);
    register_stub(s, "WSOCK32.DLL", "select", 18, 5, sh_ReturnZero);
    register_stub(s, "WSOCK32.DLL", "closesocket", 3, 1, sh_ReturnZero);
    register_stub(s, "WSOCK32.DLL", "recv", 16, 4, sh_ReturnInvalidHandle);
    register_stub(s, "WSOCK32.DLL", "send", 19, 4, sh_ReturnInvalidHandle);
    register_stub(s, "WSOCK32.DLL", "WSAGetLastError", 111, 0, sh_GetLastError);
    register_stub(s, "WSOCK32.DLL", "inet_addr", 10, 1, sh_ReturnInvalidHandle);
    register_stub(s, "WSOCK32.DLL", "ioctlsocket", 12, 3, sh_ReturnZero);
    register_stub(s, "WSOCK32.DLL", "gethostbyname", 52, 1, sh_ReturnZero);
    register_stub(s, "WSOCK32.DLL", "htons", 9, 1, sh_wsock_htons);
    register_stub(s, "WSOCK32.DLL", "connect", 4, 3, sh_ReturnInvalidHandle);
    register_stub(s, "WSOCK32.DLL", "socket", 23, 3, sh_ReturnInvalidHandle);
    register_stub(s, "DDRAW.DLL", "DirectDrawCreate", 0, 3, sh_DirectDrawCreate);
    register_stub(s, "DDRAW.DLL", "DirectDrawCreateEx", 0, 4, sh_DirectDrawCreateEx);
    register_stub(s, "DSOUND.DLL", "DirectSoundCreate", 0, 3, sh_DirectSoundCreate);
    register_stub(s, "BASS.DLL", "BASS_Init", 0, 4, sh_BASS_Init);
    register_stub(s, "BASS.DLL", "BASS_Free", 0, 0, sh_BASS_Free);
    register_stub(s, "BASS.DLL", "BASS_Start", 0, 0, sh_BASS_Start);
    register_stub(s, "BASS.DLL", "BASS_Stop", 0, 0, sh_BASS_Stop);
    register_stub(s, "BASS.DLL", "BASS_SetGlobalVolumes", 0, 3, sh_BASS_SetGlobalVolumes);
    register_stub(s, "BASS.DLL", "BASS_MusicLoad", 0, 5, sh_BASS_MusicLoad);
    register_stub(s, "BASS.DLL", "BASS_MusicFree", 0, 1, sh_BASS_MusicFree);
    register_stub(s, "BASS.DLL", "BASS_MusicPlay", 0, 1, sh_BASS_MusicPlay);
    register_stub(s, "BASS.DLL", "BASS_MusicPlayEx", 0, 4, sh_BASS_MusicPlayEx);
    register_stub(s, "BASS.DLL", "BASS_StreamCreateFile", 0, 5, sh_BASS_MusicLoad);
    register_stub(s, "BASS.DLL", "BASS_StreamPlay", 0, 3, sh_BASS_StreamPlay);
    register_stub(s, "BASS.DLL", "BASS_StreamFree", 0, 1, sh_BASS_MusicFree);
    register_stub(s, "BASS.DLL", "BASS_ChannelStop", 0, 1, sh_BASS_ChannelStop);
    register_stub(s, "BASS.DLL", "BASS_ChannelPause", 0, 1, sh_BASS_ChannelPause);
    register_stub(s, "BASS.DLL", "BASS_ChannelResume", 0, 1, sh_BASS_ChannelResume);
    register_stub(s, "BASS.DLL", "BASS_ChannelSetAttributes", 0, 4, sh_BASS_ChannelSetAttributes);
    register_stub(s, "BASS.DLL", "BASS_ChannelSetPosition", 0, 2, sh_BASS_ChannelSetPosition);
    register_stub(s, "BASS.DLL", "BASS_ChannelSetPosition_v2", 0, 3, sh_BASS_ChannelSetPosition);
    register_stub(s, "BASS.DLL", "BASS_ChannelIsActive", 0, 1, sh_BASS_ChannelIsActive);
    register_stub(s, "BASS.DLL", "BASS_GetVersion", 0, 0, sh_BASS_GetVersion);
    register_stub(s, "BASS.DLL", "BASS_ErrorGetCode", 0, 0, sh_ReturnZero);
    register_stub(s, "BASS.DLL", "BASS_MusicSetAmplify", 0, 2, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_MusicSetPanSep", 0, 2, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_SetLogCurves", 0, 2, sh_ReturnOne);
    /* BASS 2.0 dynamic GetProcAddress symbols (BASS_SetConfig omitted -> mVersion2==0) */
    register_stub(s, "BASS.DLL", "BASS_SetVolume", 0, 1, sh_BASS_SetVolume);
    register_stub(s, "BASS.DLL", "BASS_GetVolume", 0, 0, sh_BASS_GetVolume);
    register_stub(s, "BASS.DLL", "BASS_GetInfo", 0, 1, sh_BASS_GetInfo);
    register_stub(s, "BASS.DLL", "BASS_ChannelPlay", 0, 2, sh_BASS_ChannelPlay);
    register_stub(s, "BASS.DLL", "BASS_ChannelSetFlags", 0, 2, sh_BASS_ChannelSetFlags);
    register_stub(s, "BASS.DLL", "BASS_ChannelGetAttributes", 0, 4, sh_BASS_ChannelGetAttributes);
    register_stub(s, "BASS.DLL", "BASS_ChannelGetPosition", 0, 1, sh_BASS_ChannelGetPosition);
    register_stub(s, "BASS.DLL", "BASS_ChannelSlideAttributes", 0, 5, sh_BASS_ChannelSetAttributes);
    register_stub(s, "BASS.DLL", "BASS_ChannelIsSliding", 0, 1, sh_ReturnZero);
    register_stub(s, "BASS.DLL", "BASS_ChannelGetLevel", 0, 1, sh_ReturnZero);
    register_stub(s, "BASS.DLL", "BASS_ChannelSetSync", 0, 6, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_ChannelRemoveSync", 0, 2, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_ChannelGetData", 0, 3, sh_ReturnZero);
    register_stub(s, "BASS.DLL", "BASS_FXSetParameters", 0, 2, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_FXGetParameters", 0, 2, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_ChannelSetFX", 0, 2, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_ChannelRemoveFX", 0, 2, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_MusicGetAttribute", 0, 2, sh_BASS_MusicGetAttribute);
    register_stub(s, "BASS.DLL", "BASS_MusicSetAttribute", 0, 3, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_MusicGetOrders", 0, 1, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_MusicGetOrderPosition", 0, 1, sh_ReturnZero);
    register_stub(s, "BASS.DLL", "BASS_SampleLoad", 0, 6, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_SampleFree", 0, 1, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_SampleSetInfo", 0, 2, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_SampleGetInfo", 0, 2, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_SampleGetChannel", 0, 2, sh_ReturnOne);
    register_stub(s, "BASS.DLL", "BASS_SampleStop", 0, 1, sh_ReturnOne);
}

/* =========================================================================
 * Lifecycle, Dispatch, Input, Framebuffer & Export API
 * ========================================================================= */

int zc_win32_native_init(ZcWin32Native *s, const char *game_root, int trace_calls) {
    if (!s || !game_root) return -1;
    memset(s, 0, sizeof(*s));
    memset(g_nhandles, 0, sizeof(g_nhandles));

    if (zc_arena_init(&s->arena) != 0) return -2;

    /* Commit essential fixed regions in the 2 GB flat arena */
    if (zc_arena_commit(&s->arena, ZC_GUEST_STACK_BASE, ZC_GUEST_STACK_SIZE) != 0 ||
        zc_arena_commit(&s->arena, ZC_GUEST_HEAP_BASE, ZC_GUEST_HEAP_INITIAL) != 0 ||
        zc_arena_commit(&s->arena, ZC_GUEST_DATA_BASE, 0x10000u) != 0 ||
        zc_arena_commit(&s->arena, ZC_GUEST_TEB_BASE, 0x10000u) != 0 ||
        zc_arena_commit(&s->arena, ZC_GUEST_STUB_BASE, ZC_GUEST_STUB_SIZE) != 0 ||
        zc_arena_commit(&s->arena, ZC_GUEST_EXIT_SENTINEL, 0x1000u) != 0) {
        zc_arena_destroy(&s->arena);
        return -3;
    }

    pthread_mutex_init(&s->api_mtx, NULL);
    pthread_mutex_init(&s->heap_mtx, NULL);
    pthread_mutex_init(&s->cs_tbl_mtx, NULL);
    pthread_mutex_init(&s->fb_mtx, NULL);
    pthread_cond_init(&s->fb_cond, NULL);
    pthread_mutex_init(&s->msg_mtx, NULL);
    pthread_cond_init(&s->msg_cond, NULL);
    pthread_mutex_init(&s->cursor_mtx, NULL);
    s->cursor_gen = 1u;
    s->cursor_mode = 0;
    s->last_sys_cursor_mode = 0;

    snprintf(s->game_root, sizeof(s->game_root), "%s", game_root);
    s->heap_cursor = ZC_GUEST_HEAP_BASE;
    s->heap_mapped_end = ZC_GUEST_HEAP_BASE + ZC_GUEST_HEAP_INITIAL;
    s->static_cursor = ZC_GUEST_DATA_BASE;
    s->next_dll_base = 0x48000000u;
    s->trace_calls = trace_calls;
    s->mode_w = 640u;
    s->mode_h = 480u;
    s->mode_bpp = 32u;
    s->primary_surf_idx = 0xFFFFFFFFu;
    s->bass_global_vol = 100u;
    s->fb_w = 640u;
    s->fb_h = 480u;
    s->fb_rgba = (uint32_t *)calloc(640u * 480u, sizeof(uint32_t));
    s->fb_cap_pixels = s->fb_rgba ? (640u * 480u) : 0u;
    s->fb_back = NULL;
    s->fb_back_cap_pixels = 0u;
    s->fb_keep_bgra = 0;

    /* Setup main TEB & PEB */
    zc_wr32(s->arena.base, ZC_GUEST_TEB_BASE + 0x00u, 0xFFFFFFFFu);
    zc_wr32(s->arena.base, ZC_GUEST_TEB_BASE + 0x04u, ZC_GUEST_STACK_TOP);
    zc_wr32(s->arena.base, ZC_GUEST_TEB_BASE + 0x08u, ZC_GUEST_STACK_BASE);
    zc_wr32(s->arena.base, ZC_GUEST_TEB_BASE + 0x18u, ZC_GUEST_TEB_BASE);
    zc_wr32(s->arena.base, ZC_GUEST_TEB_BASE + 0x20u, 1000u);
    zc_wr32(s->arena.base, ZC_GUEST_TEB_BASE + 0x24u, 1001u);
    zc_wr32(s->arena.base, ZC_GUEST_TEB_BASE + 0x2Cu, ZC_GUEST_TEB_BASE + 0x200u);
    zc_wr32(s->arena.base, ZC_GUEST_TEB_BASE + 0x30u, ZC_GUEST_PEB_BASE);

    zc_wr32(s->arena.base, ZC_GUEST_PEB_BASE + 0x08u, 0x00400000u);
    zc_wr32(s->arena.base, ZC_GUEST_PEB_BASE + 0x18u, 0x10000001u);

    s->threads[0].in_use = 1;
    s->threads[0].tid = 1001u;
    s->threads[0].teb_va = ZC_GUEST_TEB_BASE;
    s->threads[0].stack_base = ZC_GUEST_STACK_BASE;
    s->threads[0].stack_size = ZC_GUEST_STACK_SIZE;

    const char *cmdline_str = "\"C:\\Games\\Zuma\\Zuma.exe\"";
    s->cmdline_va = n_wr_static_cstr(s, cmdline_str);
    uint16_t cmdline_w[32];
    size_t cmd_len = strlen(cmdline_str) + 1u;
    for (size_t i = 0; i < cmd_len; ++i) cmdline_w[i] = (uint16_t)(uint8_t)cmdline_str[i];
    s->cmdline_wide_va = n_wr_static_bytes(s, cmdline_w, cmd_len * sizeof(uint16_t));
    s->modpath_va = n_wr_static_cstr(s, "C:\\Games\\Zuma\\Zuma.exe");
    if (s->game_root[0]) {
        char prop_dir[1024] = {0};
        if (!zc_vfs_resolve_dir(s->game_root, "properties", prop_dir, sizeof(prop_dir))) {
            snprintf(prop_dir, sizeof(prop_dir), "%s/properties", s->game_root);
            mkdir(prop_dir, 0755);
        }
        if (zc_vfs_resolve_file(s->game_root, "properties/zucomplexconf.ini",
                                s->reg_ini_path, sizeof(s->reg_ini_path))) {
            /* resolved case-insensitively */
        } else {
            snprintf(s->reg_ini_path, sizeof(s->reg_ini_path), "%s/zucomplexconf.ini", prop_dir);
        }
        migrate_legacy_game_configs(s->game_root, s->reg_ini_path);
    }
    const char env_ansi[] = "PATH=C:\\Windows\0OS=Windows_NT\0ZUMA_NO_CHECKER=1\0";
    s->env_ansi_va = n_wr_static_bytes(s, env_ansi, sizeof(env_ansi));
    uint16_t env_w[64];
    size_t wi = 0;
    for (size_t i = 0; i < sizeof(env_ansi) && wi < 64; ++i) env_w[wi++] = (uint16_t)(uint8_t)env_ansi[i];
    s->env_wide_va = n_wr_static_bytes(s, env_w, wi * sizeof(uint16_t));

    register_known_apis(s);
    init_com_objects(s);
    return 0;
}

void zc_win32_native_signal_stop(ZcWin32Native *s) {
    if (!s) return;
    s->shutting_down = 1;
    s->main_cpu.stop_flag = 1;
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_THREADS; ++i) {
        s->threads[i].cpu.stop_flag = 1;
    }
    pthread_mutex_lock(&s->fb_mtx);
    pthread_cond_broadcast(&s->fb_cond);
    pthread_mutex_unlock(&s->fb_mtx);
    pthread_mutex_lock(&s->msg_mtx);
    pthread_cond_broadcast(&s->msg_cond);
    pthread_mutex_unlock(&s->msg_mtx);
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_EVENTS; ++i) {
        if (s->event_entries[i].in_use) {
            pthread_mutex_lock(&s->event_entries[i].mtx);
            pthread_cond_broadcast(&s->event_entries[i].cond);
            pthread_mutex_unlock(&s->event_entries[i].mtx);
        }
    }
    for (uint32_t i = 1; i < ZC_MAX_NATIVE_THREADS; ++i) {
        if (s->threads[i].in_use) {
            pthread_mutex_lock(&s->threads[i].mtx);
            pthread_cond_broadcast(&s->threads[i].cond);
            pthread_mutex_unlock(&s->threads[i].mtx);
        }
    }
}

void zc_win32_native_destroy(ZcWin32Native *s) {
    if (!s) return;
    zc_win32_native_signal_stop(s);
    for (uint32_t i = 1; i < ZC_MAX_NATIVE_THREADS; ++i) {
        if (s->threads[i].in_use && s->threads[i].started) {
            pthread_join(s->threads[i].pt, NULL);
            pthread_mutex_destroy(&s->threads[i].mtx);
            pthread_cond_destroy(&s->threads[i].cond);
        }
    }
    zc_vfs_invalidate_cache();
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_HANDLES; ++i) {
        if (g_nhandles[i].kind == ZC_NHK_FILE && g_nhandles[i].fp) fclose(g_nhandles[i].fp);
        g_nhandles[i].kind = ZC_NHK_NONE;
    }
    for (uint32_t i = 0; i < s->loaded_dll_count; ++i) zc_native_pe_free(&s->loaded_dlls[i]);
    zc_native_pe_free(&s->main_image);
    for (int i = 0; i < 32; ++i) {
        if (s->custom_cursors[i].in_use && s->custom_cursors[i].argb) {
            free(s->custom_cursors[i].argb);
            s->custom_cursors[i].argb = NULL;
        }
        s->custom_cursors[i].in_use = 0;
        s->dib_sections[i].in_use = 0;
    }

    for (uint32_t i = 0; i < ZC_MAX_NATIVE_CS; ++i) {
        if (s->cs_entries[i].in_use) pthread_mutex_destroy(&s->cs_entries[i].mtx);
    }
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_EVENTS; ++i) {
        if (s->event_entries[i].in_use) {
            pthread_mutex_destroy(&s->event_entries[i].mtx);
            pthread_cond_destroy(&s->event_entries[i].cond);
        }
    }
    for (uint32_t i = 0; i < ZC_MAX_NATIVE_FINDS; ++i) {
        if (s->find_entries[i].in_use) {
            free(s->find_entries[i].items);
            memset(&s->find_entries[i], 0, sizeof(s->find_entries[i]));
        }
    }
    memset(s->mappings, 0, sizeof(s->mappings));

    pthread_mutex_lock(&s->fb_mtx);
    free(s->fb_rgba);
    s->fb_rgba = NULL;
    s->fb_cap_pixels = 0u;
    free(s->fb_back);
    s->fb_back = NULL;
    s->fb_back_cap_pixels = 0u;
    pthread_mutex_unlock(&s->fb_mtx);

    pthread_mutex_destroy(&s->api_mtx);
    pthread_mutex_destroy(&s->heap_mtx);
    pthread_mutex_destroy(&s->cs_tbl_mtx);
    pthread_cond_destroy(&s->fb_cond);
    pthread_mutex_destroy(&s->fb_mtx);
    pthread_cond_destroy(&s->msg_cond);
    pthread_mutex_destroy(&s->msg_mtx);
    pthread_mutex_destroy(&s->cursor_mtx);
    zc_arena_destroy(&s->arena);
}

void zc_win32_native_set_audio_callbacks(ZcWin32Native *s, const ZcNativeAudioCallbacks *cb) {
    if (!s) return;
    if (cb) s->audio_cb = *cb;
    else memset(&s->audio_cb, 0, sizeof(s->audio_cb));
}

void zc_win32_native_set_save_dialog_callbacks(ZcWin32Native *s, const ZcNativeSaveDialogCallbacks *cb) {
    if (!s) return;
    if (cb) s->save_dialog_cb = *cb;
    else memset(&s->save_dialog_cb, 0, sizeof(s->save_dialog_cb));
}

void zc_win32_native_set_dll_hook(ZcWin32Native *s, ZcNativeDllLoadHookFn hook) {
    if (s) s->dll_load_hook = hook;
}

void zc_win32_native_set_dll_post_init_hook(ZcWin32Native *s, ZcNativeDllLoadHookFn hook) {
    if (s) s->dll_post_init_hook = hook;
}

uint32_t zc_win32_native_resolve_import(const char *dll_name, const char *func_name,
                                        uint16_t ordinal, uint32_t iat_va, void *user_data) {
    (void)iat_va;
    ZcWin32Native *s = (ZcWin32Native *)user_data;
    const char *norm_dll = dll_name ? normalize_crt_dll_name(dll_name) : NULL;
    int is_crt_dll = (dll_name && (strcasecmp(dll_name, "MSVCRT.DLL") == 0 ||
                                    (norm_dll && strcmp(norm_dll, "MSVCRT.DLL") == 0)));
    if (is_crt_dll && func_name) {
        ensure_msvcrt_globals(s);
        if (strcmp(func_name, "_iob") == 0) return s->msvcrt_iob_va;
        if (strcmp(func_name, "__mb_cur_max") == 0) return s->msvcrt_mbcur_va;
        if (strcmp(func_name, "__lc_codepage") == 0) return s->msvcrt_errno_va + 8u;
    }
    return find_or_create_stub(s, dll_name, func_name, ordinal);
}

int zc_win32_native_handle_stub(ZcWin32Native *s, ZcCpu *c, uint32_t stub_va) {
    if (!s || !c || stub_va < ZC_GUEST_STUB_BASE) return -1;
    uint32_t idx = (stub_va - ZC_GUEST_STUB_BASE) / 4u;
    if (idx >= s->stub_count) return -1;
    ZcNativeApiStub *st = &s->stubs[idx];

    uint32_t esp = c->esp;
    uint32_t words[17] = {0};
    words[0] = zc_rd32(s->arena.base, esp);
    uint32_t nargs = (st->fn && st->arg_count <= 16u) ? (uint32_t)st->arg_count : (st->fn ? 16u : 4u);
    for (uint32_t i = 1u; i <= nargs; ++i) {
        words[i] = zc_rd32(s->arena.base, esp + i * 4u);
    }
    uint32_t ret_eip = words[0];
    const uint32_t *args = &words[1];

    __atomic_add_fetch(&s->stats.total_api_calls, 1ULL, __ATOMIC_RELAXED);
    __atomic_add_fetch(&st->call_count, 1u, __ATOMIC_RELAXED);

    if (!st->fn) {
        pthread_mutex_lock(&s->api_mtx);
        if (s->missing_api_count < ZC_MAX_MISSING_APIS) {
            snprintf(s->missing_apis[s->missing_api_count++], 192,
                     "%s!%s (ret=0x%08x, args=0x%x,0x%x,0x%x,0x%x)",
                     st->dll, st->name, ret_eip, args[0], args[1], args[2], args[3]);
        }
        s->stats.missing_api_count = s->missing_api_count;
        s->stats.halted_on_missing = 1;
        snprintf(s->stats.last_halt_reason, sizeof(s->stats.last_halt_reason),
                 "Unimplemented API: %s!%s @ caller 0x%08x", st->dll, st->name, ret_eip);
        pthread_mutex_unlock(&s->api_mtx);
        ZC_LOGW(TAG, "%s", s->stats.last_halt_reason);
        c->stop_flag = 1;
        return -2;
    }

    if (s->trace_calls && (s->trace_calls > 1 || !s->unique_call_logged[idx])) {
        s->unique_call_logged[idx] = 1;
        ZC_LOGI(TAG, "[API #%03llu] (tid=%u) %s!%s(0x%x, 0x%x, 0x%x) <- 0x%08x",
                (unsigned long long)s->stats.total_api_calls,
                c->thread_idx, st->dll, st->name, args[0], args[1], args[2], ret_eip);
    }

    /* Advance caller ESP + EIP BEFORE executing body so re-entrant callbacks (LoadLibrary/DispatchMessage/etc) see clean stack */
    uint32_t pop_dwords = (st->arg_count == 0xFFFFu) ? 0u : (uint32_t)st->arg_count;
    c->esp = esp + 4u + pop_dwords * 4u;
    c->eip = ret_eip;

    uint32_t ret_val = st->fn(s, c, args, ret_eip);
    if (c->eip == ret_eip) {
        c->eax = ret_val;
    }
    return 0;
}

FILE *zc_win32_native_get_host_file(ZcWin32Native *shim, uint32_t guest_handle) {
    if (!shim || !guest_handle) return NULL;
    pthread_mutex_lock(&shim->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(guest_handle);
    FILE *fp = (e && e->kind == ZC_NHK_FILE) ? e->fp : NULL;
    pthread_mutex_unlock(&shim->api_mtx);
    return fp;
}

int zc_win32_native_read_and_close_file_handle(ZcWin32Native *s, uint32_t guest_handle,
                                               uint8_t **out_buf, size_t *out_len) {
    if (!s || !guest_handle || !out_buf || !out_len) return 0;
    *out_buf = NULL;
    *out_len = 0;

    FILE *fp = NULL;
    pthread_mutex_lock(&s->api_mtx);
    ZcNativeHandleEntry *e = lookup_handle_nolock(guest_handle);
    if (e && e->kind == ZC_NHK_FILE && e->fp) {
        fp = e->fp;
        e->fp = NULL;
        e->kind = ZC_NHK_NONE;
    }
    pthread_mutex_unlock(&s->api_mtx);
    if (!fp) return 0;

    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return 0; }
    long sz = ftell(fp);
    if (sz <= 0 || sz > (64L * 1024L * 1024L)) { fclose(fp); return 0; }
    if (fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return 0; }

    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(fp); return 0; }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    if (got != (size_t)sz) {
        free(buf);
        return 0;
    }
    *out_buf = buf;
    *out_len = got;
    return 1;
}

void zc_win32_native_push_mouse(ZcWin32Native *s, int32_t x, int32_t y,
                                uint32_t message, uint32_t wparam) {
    if (!s) return;
    uint32_t main_tid = s->threads[0].tid ? s->threads[0].tid : 1001u;
    pthread_mutex_lock(&s->msg_mtx);
    uint32_t next_tail = (s->msg_tail + 1u) % ZC_MSG_QUEUE_CAP;
    if (s->msg_head == s->msg_tail) {
        s->cursor_x = x;
        s->cursor_y = y;
    }
    if (next_tail != s->msg_head) {
        ZcNativeGuestMsg *m = &s->msg_queue[s->msg_tail];
        m->hwnd = s->main_hwnd;
        m->target_tid = main_tid;
        m->message = message;
        m->wparam = wparam;
        m->lparam = ((uint32_t)(y & 0xFFFF) << 16) | ((uint32_t)(x & 0xFFFF));
        m->time_ms = (uint32_t)(zc_time_now_sec() * 1000.0);
        m->pt_x = x; m->pt_y = y;
        s->msg_tail = next_tail;
        pthread_cond_broadcast(&s->msg_cond);
    } else {
        s->cursor_x = x;
        s->cursor_y = y;
        if (message == 0x0201u) s->key_state[0x01] = 1u;
        else if (message == 0x0202u) s->key_state[0x01] = 0u;
        else if (message == 0x0204u) s->key_state[0x02] = 1u;
        else if (message == 0x0205u) s->key_state[0x02] = 0u;
        else if (message == 0x0207u) s->key_state[0x04] = 1u;
        else if (message == 0x0208u) s->key_state[0x04] = 0u;
    }
    pthread_mutex_unlock(&s->msg_mtx);
}

void zc_win32_native_push_key(ZcWin32Native *s, uint32_t vk, int down) {
    if (!s || vk >= 256u) return;
    uint32_t main_tid = s->threads[0].tid ? s->threads[0].tid : 1001u;
    pthread_mutex_lock(&s->msg_mtx);
    uint32_t next_tail = (s->msg_tail + 1u) % ZC_MSG_QUEUE_CAP;
    if (next_tail != s->msg_head) {
        ZcNativeGuestMsg *m = &s->msg_queue[s->msg_tail];
        m->hwnd = s->main_hwnd;
        m->target_tid = main_tid;
        m->message = down ? 0x0100u : 0x0101u;
        m->wparam = vk;
        m->lparam = down ? 1u : 0xC0000001u;
        m->time_ms = (uint32_t)(zc_time_now_sec() * 1000.0);
        m->pt_x = s->cursor_x; m->pt_y = s->cursor_y;
        s->msg_tail = next_tail;
        pthread_cond_broadcast(&s->msg_cond);
    } else {
        s->key_state[vk] = down ? 1u : 0u;
    }
    pthread_mutex_unlock(&s->msg_mtx);
}

void zc_win32_native_push_char(ZcWin32Native *s, uint32_t ch) {
    if (!s || !s->main_hwnd || ch < 0x20u || ch > 0x7Eu) return;
    enqueue_window_msg(s, s->main_hwnd, 0x0102u, ch, 1u);
}

static int native_read_guest_abi(const ZcWin32Native *s, ZumaAbiHeader *out_abi) {
    if (!s || !out_abi || !s->arena.base) return 0;
    const ZcNativePeImage *img = &s->main_image;
    for (uint32_t i = 0; i < img->section_count; ++i) {
        const ZcNativePeSection *sec = &img->sections[i];
        if (strcmp(sec->name, ".zdata") != 0) continue;
        uint32_t sec_sz = sec->vsize ? sec->vsize : sec->raw_size;
        if (sec_sz < ZUMA_ABI_ZDATA_OFFSET + 28u) return 0;
        uint32_t va = sec->va + ZUMA_ABI_ZDATA_OFFSET;
        if (!va_ok(s, va, 28u)) return 0;
        ZumaAbiHeader hdr;
        memset(&hdr, 0, sizeof(hdr));
        memcpy(&hdr, arena_ptr(s, va), 28u);
        if (hdr.magic != ZUMA_ABI_MAGIC || hdr.version != ZUMA_ABI_VER || hdr.size < 28u) {
            return 0;
        }
        uint32_t copy_sz = hdr.size < (uint32_t)sizeof(hdr) ? hdr.size : (uint32_t)sizeof(hdr);
        if (va_ok(s, va, copy_sz)) {
            memcpy(&hdr, arena_ptr(s, va), copy_sz);
        }
        *out_abi = hdr;
        return 1;
    }
    return 0;
}

static uint32_t get_active_board_va(const ZcWin32Native *s) {
    if (!s || !s->arena.base || !s->zuma_app_ptr_va ||
        !zc_arena_is_va_committed(&s->arena, s->zuma_app_ptr_va + 3u)) {
        return 0u;
    }
    ZumaAbiHeader abi;
    int abi_ok = native_read_guest_abi(s, &abi);
    int is_vc80 = (abi_ok && (abi.flags & ZUMA_ABI_F_VC80)) ? 1 : 0;
    uint32_t app_bias = abi_ok ? abi.app_bias : 0u;
    uint32_t mboard_off = (is_vc80 ? 0x5D8u : 0x5E4u) + app_bias;

    uint32_t app_va = zc_rd32(s->arena.base, s->zuma_app_ptr_va);
    if (app_va < 0x10000u || (uint64_t)app_va + mboard_off + 4ULL >= ZC_ARENA_SIZE ||
        !zc_arena_is_va_committed(&s->arena, app_va + mboard_off + 3u)) {
        return 0u;
    }
    uint32_t board_va = zc_rd32(s->arena.base, app_va + mboard_off);
    return (board_va >= 0x10000u && board_va < ZC_ARENA_SIZE) ? board_va : 0u;
}

int zc_win32_native_is_in_gameplay(const ZcWin32Native *s) {
    return (get_active_board_va(s) != 0u) ? 1 : 0;
}

int zc_win32_native_is_text_input_active(const ZcWin32Native *s) {
    if (!s || !s->arena.base || !s->zuma_app_ptr_va ||
        !zc_arena_is_va_committed(&s->arena, s->zuma_app_ptr_va + 3u)) {
        return 0;
    }
    ZumaAbiHeader abi;
    int abi_ok = native_read_guest_abi(s, &abi);
    int is_vc80 = (abi_ok && (abi.flags & ZUMA_ABI_F_VC80)) ? 1 : 0;
    uint32_t wm_off = is_vc80 ? 0x320u : 0x2DCu;
    uint32_t focus_off = is_vc80 ? 0x88u : 0x40u;
    uint32_t cursor_num_off = is_vc80 ? 0x4B0u : 0x4BCu;

    uint32_t app_va = zc_rd32(s->arena.base, s->zuma_app_ptr_va);
    if (app_va < 0x10000u || (uint64_t)app_va + cursor_num_off + 4ULL >= ZC_ARENA_SIZE ||
        !zc_arena_is_va_committed(&s->arena, app_va + cursor_num_off + 3u)) {
        return 0;
    }
    if (s->edit_widget_vtable_va != 0u &&
        zc_arena_is_va_committed(&s->arena, app_va + wm_off + 3u)) {
        uint32_t wm_va = zc_rd32(s->arena.base, app_va + wm_off);
        if (wm_va >= 0x10000u && (uint64_t)wm_va + focus_off + 4ULL < ZC_ARENA_SIZE &&
            zc_arena_is_va_committed(&s->arena, wm_va + focus_off + 3u)) {
            uint32_t focus_va = zc_rd32(s->arena.base, wm_va + focus_off);
            if (focus_va >= 0x10000u && (uint64_t)focus_va + 4ULL < ZC_ARENA_SIZE &&
                zc_arena_is_va_committed(&s->arena, focus_va + 3u)) {
                if (zc_rd32(s->arena.base, focus_va) == s->edit_widget_vtable_va) {
                    return 1;
                }
            }
        }
    }
    /* Secondary fallback: SexyAppBase::mCursorNum == CURSOR_TEXT (3) */
    if ((int32_t)zc_rd32(s->arena.base, app_va + cursor_num_off) == 3) {
        return 1;
    }
    return 0;
}

int zc_win32_native_is_gameplay_paused(const ZcWin32Native *s) {
    uint32_t board_va = get_active_board_va(s);
    if (board_va == 0u || s->board_pause_off == 0u ||
        (uint64_t)board_va + (uint64_t)s->board_pause_off + 4ULL > ZC_ARENA_SIZE ||
        !zc_arena_is_va_committed(&s->arena, board_va + s->board_pause_off + 3u)) {
        return 0;
    }
    return ((int32_t)zc_rd32(s->arena.base, board_va + s->board_pause_off) > 0) ? 1 : 0;
}

void zc_win32_native_request_gameplay_pause(ZcWin32Native *s) {
    if (!zc_win32_native_is_in_gameplay(s)) return;
    if (s->board_pause_off != 0u && zc_win32_native_is_gameplay_paused(s)) return;
    /* sh_PeekMessageA holds WM_KEYUP for one presented frame via key_down_frame_pending. */
    zc_win32_native_push_key(s, 0x20u, 1);
    zc_win32_native_push_key(s, 0x20u, 0);
}

int zc_win32_native_copy_framebuffer(ZcWin32Native *s, uint32_t *out_rgba, uint32_t max_pixels,
                                     uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id) {
    if (!s) return -1;
    pthread_mutex_lock(&s->fb_mtx);
    uint32_t w = s->fb_w, h = s->fb_h;
    uint64_t fid = s->frames_presented;
    int copied = 0;
    if (s->fb_rgba && out_rgba && (uint64_t)w * (uint64_t)h <= max_pixels) {
        memcpy(out_rgba, s->fb_rgba, (size_t)w * (size_t)h * sizeof(uint32_t));
        copied = 1;
    }
    pthread_mutex_unlock(&s->fb_mtx);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    if (out_frame_id) *out_frame_id = fid;
    return copied ? 0 : -2;
}

int zc_win32_native_wait_copy_framebuffer(ZcWin32Native *s, uint32_t *out_rgba, uint32_t max_pixels,
                                          uint64_t last_frame_id, uint32_t timeout_ms,
                                          uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id) {
    if (!s) return -1;
    pthread_mutex_lock(&s->fb_mtx);
    if (s->frames_presented == last_frame_id && !s->shutting_down && timeout_ms > 0u) {
        struct timespec ts;
        zc_realtime_now(&ts);
        ts.tv_sec += (time_t)(timeout_ms / 1000u);
        ts.tv_nsec += (long)(timeout_ms % 1000u) * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        pthread_cond_timedwait(&s->fb_cond, &s->fb_mtx, &ts);
    }
    uint32_t w = s->fb_w, h = s->fb_h;
    uint64_t fid = s->frames_presented;
    int status = 0;
    if (fid != last_frame_id && s->fb_rgba && out_rgba && (uint64_t)w * (uint64_t)h <= max_pixels) {
        memcpy(out_rgba, s->fb_rgba, (size_t)w * (size_t)h * sizeof(uint32_t));
        status = 1;
    }
    pthread_mutex_unlock(&s->fb_mtx);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    if (out_frame_id) *out_frame_id = fid;
    return status;
}

int zc_win32_native_wait_swap_framebuffer(ZcWin32Native *s, uint32_t **io_buf, uint32_t *io_cap_pixels,
                                          uint64_t last_frame_id, uint32_t timeout_ms,
                                          uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id) {
    if (!s) return -1;
    pthread_mutex_lock(&s->fb_mtx);
    if (s->frames_presented == last_frame_id && !s->shutting_down && timeout_ms > 0u) {
        struct timespec ts;
        zc_realtime_now(&ts);
        ts.tv_sec += (time_t)(timeout_ms / 1000u);
        ts.tv_nsec += (long)(timeout_ms % 1000u) * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        pthread_cond_timedwait(&s->fb_cond, &s->fb_mtx, &ts);
    }
    uint32_t w = s->fb_w, h = s->fb_h;
    uint64_t fid = s->frames_presented;
    int status = 0;
    if (fid != last_frame_id && s->fb_rgba && io_buf && io_cap_pixels) {
        uint32_t *ret_buf = s->fb_rgba;
        uint32_t  ret_cap = s->fb_cap_pixels;
        uint32_t *old_buf = *io_buf;
        uint32_t  old_cap = *io_cap_pixels;
        if (!s->fb_back) {
            s->fb_back = old_buf;
            s->fb_back_cap_pixels = old_cap;
            s->fb_rgba = NULL;
            s->fb_cap_pixels = 0u;
        } else {
            s->fb_rgba = old_buf;
            s->fb_cap_pixels = old_cap;
        }
        *io_buf = ret_buf;
        *io_cap_pixels = ret_cap;
        status = 1;
    }
    pthread_mutex_unlock(&s->fb_mtx);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    if (out_frame_id) *out_frame_id = fid;
    return status;
}

int zc_win32_native_wait_frame(ZcWin32Native *s, uint64_t last_frame_id, uint32_t timeout_ms,
                               uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id) {
    if (!s) return -1;
    pthread_mutex_lock(&s->fb_mtx);
    if (s->frames_presented == last_frame_id && !s->shutting_down && timeout_ms > 0u) {
        struct timespec ts;
        zc_realtime_now(&ts);
        ts.tv_sec += (time_t)(timeout_ms / 1000u);
        ts.tv_nsec += (long)(timeout_ms % 1000u) * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        pthread_cond_timedwait(&s->fb_cond, &s->fb_mtx, &ts);
    }
    uint32_t w = s->fb_w, h = s->fb_h;
    uint64_t fid = s->frames_presented;
    int status = (fid != last_frame_id && s->fb_rgba) ? 1 : 0;
    pthread_mutex_unlock(&s->fb_mtx);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    if (out_frame_id) *out_frame_id = fid;
    return status;
}

int zc_win32_native_poll_open_url(ZcWin32Native *s, char *out_url, size_t out_cap) {
    if (!s || !out_url || out_cap == 0u) return 0;
    int got = 0;
    pthread_mutex_lock(&s->api_mtx);
    if (s->pending_open_url_ready && s->pending_open_url[0]) {
        snprintf(out_url, out_cap, "%s", s->pending_open_url);
        s->pending_open_url_ready = 0;
        s->pending_open_url[0] = '\0';
        got = 1;
    }
    pthread_mutex_unlock(&s->api_mtx);
    return got;
}

void zc_win32_native_set_hw_pointer(ZcWin32Native *s, int active) {
    if (!s) return;
    s->hw_pointer_active = active ? 1 : 0;
}

void zc_win32_native_set_custom_cursor(ZcWin32Native *s, const uint32_t *argb,
                                       int w, int h, int hot_x, int hot_y) {
    if (!s) return;
    pthread_mutex_lock(&s->cursor_mtx);
    if (argb && w > 0 && h > 0 && w <= 128 && h <= 128) {
        size_t n = (size_t)w * (size_t)h;
        memcpy(s->cursor_argb, argb, n * sizeof(uint32_t));
        s->cursor_has_custom = 1;
        s->cursor_mode = 3;
        s->cursor_w = w;
        s->cursor_h = h;
        s->cursor_hot_x = (hot_x >= 0 && hot_x < w) ? hot_x : (w / 2);
        s->cursor_hot_y = (hot_y >= 0 && hot_y < h) ? hot_y : (h / 2);
        s->cursor_gen++;
    } else {
        if (s->cursor_has_custom || s->cursor_mode == 3) {
            s->cursor_has_custom = 0;
            s->cursor_mode = s->last_sys_cursor_mode;
            s->cursor_w = 0;
            s->cursor_h = 0;
            s->cursor_gen++;
        }
    }
    pthread_mutex_unlock(&s->cursor_mtx);
}

uint32_t zc_win32_native_get_cursor_gen(ZcWin32Native *s) {
    if (!s) return 0u;
    pthread_mutex_lock(&s->cursor_mtx);
    uint32_t g = s->cursor_gen;
    pthread_mutex_unlock(&s->cursor_mtx);
    return g;
}

int zc_win32_native_copy_cursor(ZcWin32Native *s, int *out_mode, int *out_w, int *out_h,
                                int *out_hot_x, int *out_hot_y, uint32_t *out_argb, size_t max_pixels) {
    if (!s) return 0;
    pthread_mutex_lock(&s->cursor_mtx);
    int mode = s->cursor_mode;
    int w = s->cursor_w;
    int h = s->cursor_h;
    int hx = s->cursor_hot_x;
    int hy = s->cursor_hot_y;
    int count = 0;
    if (mode == 3 && s->cursor_has_custom && w > 0 && h > 0 && w <= 128 && h <= 128) {
        size_t need = (size_t)w * (size_t)h;
        if (out_argb && need <= max_pixels) {
            memcpy(out_argb, s->cursor_argb, need * sizeof(uint32_t));
            count = (int)need;
        }
    }
    pthread_mutex_unlock(&s->cursor_mtx);
    if (out_mode)  *out_mode  = mode;
    if (out_w)     *out_w     = w;
    if (out_h)     *out_h     = h;
    if (out_hot_x) *out_hot_x = hx;
    if (out_hot_y) *out_hot_y = hy;
    return count;
}

void zc_win32_native_set_initial_fullscreen(ZcWin32Native *s, int is_fs) {
    if (!s) return;
    pthread_mutex_lock(&s->api_mtx);
    int fs = is_fs ? 1 : 0;
    s->initial_fullscreen = fs;
    s->guest_fullscreen = fs;
    pthread_mutex_unlock(&s->api_mtx);
}

int zc_win32_native_poll_fullscreen(ZcWin32Native *s, uint32_t *io_gen, int *out_fs) {
    if (!s || !io_gen) return 0;
    int changed = 0;
    pthread_mutex_lock(&s->api_mtx);
#ifndef __ANDROID__
    if (s->main_hwnd != 0u && s->frames_presented > 0u &&
        s->zuma_app_ptr_va != 0u && va_ok(s, s->zuma_app_ptr_va, 4u)) {
        ZumaAbiHeader abi;
        int abi_ok = native_read_guest_abi(s, &abi);
        uint32_t is_win_off = (abi_ok && (abi.flags & ZUMA_ABI_F_VC80)) ? 0x343u : 0x2F2u;
        uint32_t app_va = zc_rd32(s->arena.base, s->zuma_app_ptr_va);
        if (app_va != 0u && va_ok(s, app_va, is_win_off + 4u)) {
            uint8_t is_win = s->arena.base[app_va + is_win_off];
            if (is_win <= 1u) {
                int app_fs = (is_win == 0u) ? 1 : 0;
                if (app_fs != s->guest_fullscreen) {
                    s->guest_fullscreen = app_fs;
                    s->guest_fullscreen_gen++;
                }
            }
        }
    }
#endif
    if (s->guest_fullscreen_gen != *io_gen) {
        *io_gen = s->guest_fullscreen_gen;
        if (out_fs) *out_fs = s->guest_fullscreen;
        changed = 1;
    }
    pthread_mutex_unlock(&s->api_mtx);
    return changed;
}

void zc_win32_native_set_guest_fullscreen(ZcWin32Native *s, int is_fs) {
    if (!s) return;
    int fs = is_fs ? 1 : 0;
    pthread_mutex_lock(&s->api_mtx);
    s->guest_fullscreen = fs;
    if (s->zuma_app_ptr_va != 0u && va_ok(s, s->zuma_app_ptr_va, 4u)) {
        ZumaAbiHeader abi;
        int abi_ok = native_read_guest_abi(s, &abi);
        uint32_t is_win_off = (abi_ok && (abi.flags & ZUMA_ABI_F_VC80)) ? 0x343u : 0x2F2u;
        uint32_t app_va = zc_rd32(s->arena.base, s->zuma_app_ptr_va);
        if (app_va != 0u && va_ok(s, app_va, is_win_off + 4u)) {
            s->arena.base[app_va + is_win_off] = fs ? 0u : 1u;
        }
    }
    pthread_mutex_unlock(&s->api_mtx);
}

void zc_win32_native_dump_summary(const ZcWin32Native *s) {
    ZC_LOGI(TAG, "=== Native Win32 Summary: calls=%llu, frames=%llu, dlls=%u, webp_hijacks=%llu ===",
            (unsigned long long)s->stats.total_api_calls,
            (unsigned long long)s->frames_presented,
            s->loaded_dll_count,
            (unsigned long long)s->webp_hijack_calls);
#ifdef ZC_HOST_CLI
    fprintf(stderr, "  present_calls: primary=%llu backbuffer=%llu total=%llu\n",
            (unsigned long long)g_prof_pres_primary,
            (unsigned long long)g_prof_pres_backbuf,
            (unsigned long long)(g_prof_pres_primary + g_prof_pres_backbuf));
#endif
    if (s->missing_api_count > 0) {
        ZC_LOGW(TAG, "=== Missing APIs (%u) ===", s->missing_api_count);
        for (uint32_t i = 0; i < s->missing_api_count; ++i) {
            ZC_LOGW(TAG, "  %s", s->missing_apis[i]);
        }
    }
}
