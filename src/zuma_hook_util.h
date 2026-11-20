/* =========================================================================
 * zuma_hook_util.h - Shared AOB Pattern Scanner, Trampoline Chaining & Core ABI
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite
 * Guarantees 100% AOB dynamic resolution (zero hardcoded virtual addresses)
 * and safe hook chaining across independent/hybrid sidecar DLLs.
 * ========================================================================= */
#ifndef ZUMA_HOOK_UTIL_H
#define ZUMA_HOOK_UTIL_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

typedef void (*ZHU_LogFn)(const char *fmt, ...);

static inline size_t zhu_parse_pattern(const char *pattern, unsigned char *pat_bytes, char *pat_mask, size_t max_len)
{
    size_t pat_len = 0;
    const char *p = pattern;
    while (*p && pat_len < max_len) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '?') {
            pat_bytes[pat_len] = 0;
            pat_mask[pat_len] = '?';
            pat_len++;
            if (*(p + 1) == '?') p += 2;
            else p++;
        } else {
            char hex[3] = { p[0], p[1], 0 };
            pat_bytes[pat_len] = (unsigned char)strtoul(hex, NULL, 16);
            pat_mask[pat_len] = 'x';
            pat_len++;
            p += 2;
        }
    }
    return pat_len;
}

static inline const uint8_t *zhu_find_pattern_in_range(const uint8_t *data, size_t size, const char *pattern)
{
    if (!data || !size || !pattern) return NULL;

    unsigned char pat_bytes[192];
    char pat_mask[192];
    size_t pat_len = zhu_parse_pattern(pattern, pat_bytes, pat_mask, sizeof(pat_bytes));
    if (pat_len == 0 || size < pat_len) return NULL;

    for (size_t i = 0; i <= size - pat_len; i++) {
        int match = 1;
        for (size_t j = 0; j < pat_len; j++) {
            if (pat_mask[j] == 'x' && data[i + j] != pat_bytes[j]) {
                match = 0;
                break;
            }
        }
        if (match) return data + i;
    }
    return NULL;
}

typedef struct {
    DWORD va;
    DWORD size;
    unsigned char *data;
} ZHU_DiskExecSec;

typedef struct {
    volatile LONG state; /* 0 = uninit, 1 = loading, 2 = ready, -1 = failed */
    WORD num_secs;
    ZHU_DiskExecSec secs[16];
} ZHU_DiskExecCache;

static inline void *zhu_find_pattern_on_disk(const char *base, const char *pattern, const char *name, ZHU_LogFn log_fn, int require_unique, int *out_disk_matches)
{
    static ZHU_DiskExecCache s_cache;
    if (out_disk_matches) *out_disk_matches = 0;
    if (!base || !pattern) return NULL;

    if (s_cache.state == 0 && InterlockedCompareExchange(&s_cache.state, 1, 0) == 0) {
        char exe_path[MAX_PATH * 2];
        DWORD n = GetModuleFileNameA(NULL, exe_path, (DWORD)(sizeof(exe_path) - 1));
        if (n > 0 && n < sizeof(exe_path) - 1) {
            exe_path[n] = '\0';
            HANDLE hFile = CreateFileA(exe_path, GENERIC_READ,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                       NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            if (hFile != INVALID_HANDLE_VALUE) {
                DWORD fsize = GetFileSize(hFile, NULL);
                IMAGE_DOS_HEADER dos;
                DWORD rd = 0;
                if (fsize != INVALID_FILE_SIZE && fsize >= sizeof(IMAGE_DOS_HEADER) &&
                    ReadFile(hFile, &dos, sizeof(dos), &rd, NULL) && rd == sizeof(dos) &&
                    dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0 &&
                    (DWORD)dos.e_lfanew + 4 + sizeof(IMAGE_FILE_HEADER) <= fsize) {
                    DWORD pe_sig = 0;
                    IMAGE_FILE_HEADER fh;
                    SetFilePointer(hFile, (LONG)dos.e_lfanew, NULL, FILE_BEGIN);
                    if (ReadFile(hFile, &pe_sig, sizeof(pe_sig), &rd, NULL) && rd == sizeof(pe_sig) &&
                        pe_sig == IMAGE_NT_SIGNATURE &&
                        ReadFile(hFile, &fh, sizeof(fh), &rd, NULL) && rd == sizeof(fh)) {
                        DWORD sec_off = (DWORD)dos.e_lfanew + 4 + sizeof(IMAGE_FILE_HEADER) + fh.SizeOfOptionalHeader;
                        if (sec_off < fsize) {
                            SetFilePointer(hFile, (LONG)sec_off, NULL, FILE_BEGIN);
                            for (WORD s = 0; s < fh.NumberOfSections && s_cache.num_secs < 16; s++) {
                                IMAGE_SECTION_HEADER sh;
                                if (!ReadFile(hFile, &sh, sizeof(sh), &rd, NULL) || rd != sizeof(sh)) break;
                                if (!(sh.Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
                                if (sh.PointerToRawData == 0 || sh.SizeOfRawData == 0 || sh.PointerToRawData >= fsize) continue;
                                DWORD raw_sz = sh.SizeOfRawData;
                                DWORD avail = fsize - sh.PointerToRawData;
                                if (raw_sz > avail) raw_sz = avail;
                                if (sh.Misc.VirtualSize > 0 && sh.Misc.VirtualSize < raw_sz) {
                                    raw_sz = sh.Misc.VirtualSize;
                                }
                                if (raw_sz == 0) continue;
                                unsigned char *buf = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, raw_sz);
                                if (buf) {
                                    DWORD cur_pos = SetFilePointer(hFile, 0, NULL, FILE_CURRENT);
                                    SetFilePointer(hFile, (LONG)sh.PointerToRawData, NULL, FILE_BEGIN);
                                    if (ReadFile(hFile, buf, raw_sz, &rd, NULL) && rd == raw_sz) {
                                        WORD idx = s_cache.num_secs++;
                                        s_cache.secs[idx].va = sh.VirtualAddress;
                                        s_cache.secs[idx].size = raw_sz;
                                        s_cache.secs[idx].data = buf;
                                    } else {
                                        HeapFree(GetProcessHeap(), 0, buf);
                                    }
                                    SetFilePointer(hFile, (LONG)cur_pos, NULL, FILE_BEGIN);
                                }
                            }
                        }
                    }
                }
                CloseHandle(hFile);
            }
        }
        InterlockedExchange(&s_cache.state, (s_cache.num_secs > 0) ? 2 : -1);
    } else {
        while (s_cache.state == 1) Sleep(0);
    }

    if (s_cache.state != 2) return NULL;

    unsigned char pat_bytes[192];
    char pat_mask[192];
    size_t pat_len = zhu_parse_pattern(pattern, pat_bytes, pat_mask, sizeof(pat_bytes));
    if (pat_len == 0) return NULL;

    void *found_match = NULL;
    int match_count = 0;
    for (WORD s = 0; s < s_cache.num_secs; s++) {
        const unsigned char *sec_data = s_cache.secs[s].data;
        DWORD sec_size = s_cache.secs[s].size;
        if (sec_size < pat_len) continue;
        for (DWORD i = 0; i <= sec_size - pat_len; i++) {
            int match = 1;
            for (size_t j = 0; j < pat_len; j++) {
                if (pat_mask[j] == 'x' && sec_data[i + j] != pat_bytes[j]) {
                    match = 0;
                    break;
                }
            }
            if (match) {
                found_match = (void *)((const char *)base + s_cache.secs[s].va + i);
                match_count++;
                if (!require_unique) {
                    if (out_disk_matches) *out_disk_matches = 1;
                    return found_match;
                }
            }
        }
    }

    if (out_disk_matches) *out_disk_matches = match_count;
    if (match_count == 1) {
        if (log_fn) log_fn("AOB '%s' resolved -> %p (unique, clean disk fallback)", name ? name : "?", found_match);
        return found_match;
    }
    return NULL;
}

static inline void *zhu_find_unique_pattern(const char *pattern, const char *name, ZHU_LogFn log_fn)
{
    char *base = (char *)GetModuleHandleA(NULL);
    if (!base) return NULL;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);

    unsigned char pat_bytes[192];
    char pat_mask[192];
    size_t pat_len = 0;
    const char *p = pattern;
    while (*p && pat_len < sizeof(pat_bytes)) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '?') {
            pat_bytes[pat_len] = 0;
            pat_mask[pat_len] = '?';
            pat_len++;
            if (*(p + 1) == '?') p += 2;
            else p++;
        } else {
            char hex[3] = { p[0], p[1], 0 };
            pat_bytes[pat_len] = (unsigned char)strtoul(hex, NULL, 16);
            pat_mask[pat_len] = 'x';
            pat_len++;
            p += 2;
        }
    }
    if (pat_len == 0) return NULL;

    void *found_match = NULL;
    int match_count = 0;

    for (WORD s = 0; s < nt->FileHeader.NumberOfSections; s++) {
        if (!(sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        unsigned char *sec_data = (unsigned char *)(base + sec[s].VirtualAddress);
        DWORD sec_size = sec[s].Misc.VirtualSize;
        if (sec_size == 0) sec_size = sec[s].SizeOfRawData;
        if (sec_size < pat_len) continue;
        for (DWORD i = 0; i <= sec_size - pat_len; i++) {
            int match = 1;
            for (size_t j = 0; j < pat_len; j++) {
                if (pat_mask[j] == 'x' && sec_data[i + j] != pat_bytes[j]) {
                    match = 0;
                    break;
                }
            }
            if (match) {
                match_count++;
                if (match_count == 1) {
                    found_match = (void *)(sec_data + i);
                }
            }
        }
    }

    if (match_count == 1) {
        if (log_fn) log_fn("AOB '%s' resolved -> %p (unique)", name ? name : "?", found_match);
        return found_match;
    }
    if (match_count == 0) {
        int disk_matches = 0;
        void *disk_match = zhu_find_pattern_on_disk(base, pattern, name, log_fn, 1, &disk_matches);
        if (disk_match) return disk_match;
        if (log_fn) {
            log_fn("AOB ERROR '%s': expected 1 match, found 0 in RAM and %d on disk!", name ? name : "?", disk_matches);
        }
        return NULL;
    }
    if (log_fn) {
        log_fn("AOB ERROR '%s': expected 1 match, found %d!", name ? name : "?", match_count);
    }
    return NULL;
}

typedef struct ZHU_Hook {
    void   *target;
    void   *trampoline;
    void   *detour;
    size_t  steal_len;
    uint8_t orig_bytes[16];
    int     installed;
    int     chained_on_e9;
} ZHU_Hook;

/* Install an x86 E9 inline trampoline hook.
 * If another DLL already hooked target[0] with E9, automatically chains through
 * the previous hook's target destination so independent DLLs stack safely. */
static inline int zhu_install_trampoline(ZHU_Hook *hk, void *target, size_t steal_len, void *detour, const char *name, ZHU_LogFn log_fn)
{
    if (!hk || !target || !detour || steal_len < 5 || steal_len > sizeof(hk->orig_bytes)) return 0;
    if (hk->installed) return 1;

    uint8_t *t = (uint8_t *)target;
    uint8_t *tramp = (uint8_t *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return 0;

    DWORD old = 0;
    if (!VirtualProtect(t, steal_len, PAGE_EXECUTE_READWRITE, &old)) {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return 0;
    }

    memcpy(hk->orig_bytes, t, steal_len);

    if (t[0] == 0xE9) {
        int32_t prev_rel = 0;
        memcpy(&prev_rel, t + 1, 4);
        uintptr_t prev_dest = (uintptr_t)t + 5 + (uintptr_t)(intptr_t)prev_rel;
        tramp[0] = 0xE9;
        int32_t tramp_rel = (int32_t)((intptr_t)prev_dest - (intptr_t)(tramp + 5));
        memcpy(tramp + 1, &tramp_rel, 4);
        hk->chained_on_e9 = 1;
    } else {
        memcpy(tramp, t, steal_len);
        /* Relocate leading E8/E9 if present */
        if ((tramp[0] == 0xE8 || tramp[0] == 0xE9) && steal_len >= 5) {
            int32_t orig_rel = 0;
            memcpy(&orig_rel, t + 1, 4);
            uintptr_t dest = (uintptr_t)t + 5 + (uintptr_t)(intptr_t)orig_rel;
            int32_t new_rel = (int32_t)((intptr_t)dest - (intptr_t)(tramp + 5));
            memcpy(tramp + 1, &new_rel, 4);
        }
        tramp[steal_len] = 0xE9;
        uintptr_t ret_addr = (uintptr_t)(t + steal_len);
        int32_t ret_rel = (int32_t)((intptr_t)ret_addr - (intptr_t)(tramp + steal_len + 5));
        memcpy(tramp + steal_len + 1, &ret_rel, 4);
        hk->chained_on_e9 = 0;
    }

    int32_t detour_rel = (int32_t)((intptr_t)detour - (intptr_t)(t + 5));
    t[0] = 0xE9;
    memcpy(t + 1, &detour_rel, 4);
    if (!hk->chained_on_e9) {
        for (size_t i = 5; i < steal_len; i++) t[i] = 0x90;
    }

    VirtualProtect(t, steal_len, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, steal_len);
    FlushInstructionCache(GetCurrentProcess(), tramp, 64);

    hk->target = target;
    hk->trampoline = tramp;
    hk->detour = detour;
    hk->steal_len = steal_len;
    hk->installed = 1;
    if (log_fn) {
        log_fn("Hook '%s' installed @ %p (steal=%u, chained=%d, tramp=%p)",
               name ? name : "?", target, (unsigned)steal_len, hk->chained_on_e9, tramp);
    }
    return 1;
}

static inline void zhu_uninstall_trampoline(ZHU_Hook *hk)
{
    if (!hk || !hk->installed || !hk->target) return;
    uint8_t *t = (uint8_t *)hk->target;
    /* Only restore target bytes if we are still the top hook on target;
     * otherwise keep tramp alive until process exit so downstream callers don't crash. */
    if (!IsBadReadPtr(t, 5) && t[0] == 0xE9) {
        int32_t cur_rel = 0;
        memcpy(&cur_rel, t + 1, 4);
        uintptr_t cur_dest = (uintptr_t)t + 5 + (uintptr_t)(intptr_t)cur_rel;
        if (cur_dest == (uintptr_t)hk->detour) {
            DWORD old = 0;
            size_t len = hk->chained_on_e9 ? 5 : hk->steal_len;
            if (VirtualProtect(t, len, PAGE_EXECUTE_READWRITE, &old)) {
                memcpy(t, hk->orig_bytes, len);
                VirtualProtect(t, len, old, &old);
                FlushInstructionCache(GetCurrentProcess(), t, len);
            }
            if (hk->trampoline) VirtualFree(hk->trampoline, 0, MEM_RELEASE);
        }
    }
    hk->installed = 0;
    hk->trampoline = NULL;
}

/* MSVC 2003 std::string layout (sizeof == 0x1C) */
typedef struct ZHU_MsvcString {
    uint32_t _alloc_pad;
    union {
        char        buf[16];
        const char *ptr;
    } u;
    uint32_t size;
    uint32_t res;
} ZHU_MsvcString;

static inline int zhu_read_msvc_string(const void *str_ptr, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    if (!str_ptr || IsBadReadPtr(str_ptr, 0x1C)) return 0;
    const uint8_t *p = (const uint8_t *)str_ptr;
    uint32_t size = *(const uint32_t *)(p + 0x14);
    uint32_t res  = *(const uint32_t *)(p + 0x18);
    if (size == 0 || size >= cap || size > 511 || size > res) return 0;
    const char *s = (res < 0x10) ? (const char *)(p + 4) : *(const char * const *)(p + 4);
    if (!s || IsBadReadPtr(s, size)) return 0;
    memcpy(out, s, size);
    out[size] = 0;
    return (int)size;
}

static inline void zhu_init_temp_msvc_string(ZHU_MsvcString *s, const char *cstr)
{
    memset(s, 0, sizeof(*s));
    if (!cstr) {
        s->res = 15;
        return;
    }
    size_t len = strlen(cstr);
    if (len < 16) {
        memcpy(s->u.buf, cstr, len + 1);
        s->size = (uint32_t)len;
        s->res = 15;
    } else {
        s->u.ptr = cstr;
        s->size = (uint32_t)len;
        s->res = (uint32_t)len;
    }
}

/* Core Zuma AOB lookups (per-module cached, zero hardcoded addresses) */
static inline void **zhu_get_app_ptr(ZHU_LogFn log_fn)
{
    static void **s_app_ptr = NULL;
    static int s_init = 0;
    if (s_init) return s_app_ptr;
    s_init = 1;
    void *p = zhu_find_unique_pattern("55 8B EC A1 ?? ?? ?? ?? 8B 88 C0 04 00 00 8B 11", "g_pApp", log_fn);
    if (p) s_app_ptr = *(void ***)((uint8_t *)p + 4);
    return s_app_ptr;
}

static inline void *zhu_get_sexy_get_image(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    s_fn = zhu_find_unique_pattern(
        "55 8B EC 64 A1 00 00 00 00 6A FF 68 ?? ?? ?? ?? 50 8B 45 08 64 89 25 00 00 00 00 53 56 57 6A 01 50 8B F9 E8",
        "SexyAppBase::GetImage", log_fn);
    return s_fn;
}

static inline void *zhu_get_operator_new(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    const uint8_t *gi = (const uint8_t *)zhu_get_sexy_get_image(log_fn);
    if (gi) {
        const uint8_t *call_site = zhu_find_pattern_in_range(gi + 0x20, 0x70, "68 C0 00 00 00 E8 ?? ?? ?? ??");
        if (call_site) {
            int32_t rel = 0;
            memcpy(&rel, call_site + 6, 4);
            s_fn = (void *)(call_site + 10 + rel);
            if (log_fn) log_fn("AOB 'operator new' resolved -> %p", s_fn);
        }
    }
    return s_fn;
}

static inline void *zhu_get_ddimage_ctor(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    const uint8_t *gi = (const uint8_t *)zhu_get_sexy_get_image(log_fn);
    if (gi) {
        const uint8_t *call_site = zhu_find_pattern_in_range(gi + 0x40, 0x70, "8B 8F 1C 03 00 00 51 8B C8 E8 ?? ?? ?? ??");
        if (call_site) {
            int32_t rel = 0;
            memcpy(&rel, call_site + 10, 4);
            s_fn = (void *)(call_site + 14 + rel);
            if (log_fn) log_fn("AOB 'DDImage::ctor' resolved -> %p", s_fn);
        }
    }
    return s_fn;
}

static inline void *zhu_get_imagelib_ctor(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    s_fn = zhu_find_unique_pattern(
        "8B C1 33 C9 C7 00 ?? ?? ?? ?? 89 48 04 89 48 08 89 48 0C C3 90 90 90 90 90 90 90 90 90 90 90 90 8B 41 0C 50",
        "ImageLib::Image::ctor", log_fn);
    return s_fn;
}

static inline void *zhu_get_imagelib_getimage(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    s_fn = zhu_find_unique_pattern(
        "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC 28 01 00 00 A1 ?? ?? ?? ?? 33 45 04 53 56 8B 75 08",
        "ImageLib::GetImage", log_fn);
    return s_fn;
}

static inline void *zhu_get_resmgr_doloadimage(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    s_fn = zhu_find_unique_pattern(
        "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 24 53 56 8B 75 08 8B 46 58",
        "ResourceManager::DoLoadImage", log_fn);
    return s_fn;
}

static inline void zhu_get_ddimage_dtor_and_vtbl(void **out_dtor, uintptr_t *out_vtbl, ZHU_LogFn log_fn)
{
    static void *s_dtor = NULL;
    static uintptr_t s_vtbl = 0;
    static int s_init = 0;
    if (!s_init) {
        s_init = 1;
        void *p = zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 51 56 8B F1 89 75 F0 C7 06 ?? ?? ?? ?? 8B 46 48 85 C0",
            "DDImage::~DDImage", log_fn);
        if (p) {
            s_dtor = p;
            s_vtbl = *(const uintptr_t *)((const uint8_t *)p + 0x21);
            if (log_fn) log_fn("AOB 'DDImage::vtable' resolved -> 0x%p", (void *)s_vtbl);
        }
    }
    if (out_dtor) *out_dtor = s_dtor;
    if (out_vtbl) *out_vtbl = s_vtbl;
}

static inline int zhu_is_ddimage(const void *img, ZHU_LogFn log_fn)
{
    uintptr_t ddv = 0;
    zhu_get_ddimage_dtor_and_vtbl(NULL, &ddv, log_fn);
    if (!img || !ddv || IsBadReadPtr(img, sizeof(void *))) return 0;
    return *(const uintptr_t *)img == ddv;
}

static inline void *zhu_get_widgetmgr_drawscreen(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    s_fn = zhu_find_unique_pattern(
        "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC 18 01 00 00 53 56",
        "WidgetManager::DrawScreen", log_fn);
    return s_fn;
}

typedef struct ZHU_GraphicsFns {
    void *draw_xy;       /* thiscall(g, img, x, y) ret C */
    void *draw_src;      /* thiscall(g, img, x, y, srcRect) ret 10 */
    void *draw_dst_src;  /* thiscall(g, img, dstRect, srcRect) ret C */
    void *draw_fxy;      /* thiscall(g, img, float x, float y) ret C */
    void *set_draw_mode; /* thiscall(g, int mode) ret 4 */
} ZHU_GraphicsFns;

static inline const ZHU_GraphicsFns *zhu_get_graphics_fns(ZHU_LogFn log_fn)
{
    static ZHU_GraphicsFns s_fns;
    static int s_init = 0;
    if (!s_init) {
        s_init = 1;
        s_fns.draw_xy = zhu_find_unique_pattern(
            "55 8B EC 83 EC 20 53 56 8B F1 8B 5E 08 8B 56 0C",
            "Graphics::DrawImage(xy)", log_fn);
        s_fns.draw_src = zhu_find_unique_pattern(
            "55 8B EC 83 EC 24 8B 55 0C 53 8B D9 8B 43 0C",
            "Graphics::DrawImage(srcRect)", log_fn);
        s_fns.draw_dst_src = zhu_find_unique_pattern(
            "55 8B EC 83 EC 50 8B 45 0C 53 8B 18 56 8B F1",
            "Graphics::DrawImage(dst,src)", log_fn);
        s_fns.draw_fxy = zhu_find_unique_pattern(
            "55 8B EC 83 EC 60 53 56 8B F1 DB 46 08",
            "Graphics::DrawImageF(xy)", log_fn);
        s_fns.set_draw_mode = zhu_find_unique_pattern(
            "55 8B EC 8B 45 08 89 41 44 5D C2 04 00",
            "Graphics::SetDrawMode", log_fn);
    }
    return &s_fns;
}

static inline uint32_t *zhu_img_get_bits(void *img)
{
    if (!img || IsBadReadPtr(img, 0x20)) return NULL;
    uint32_t *bits = *(uint32_t **)((uint8_t *)img + 0x14);
    if (!bits) {
        void **vt = *(void ***)img;
        if (vt && !IsBadReadPtr(vt, 0x60)) {
            typedef uint32_t *(__attribute__((thiscall)) *GetBitsFn)(void *self);
            GetBitsFn fn = (GetBitsFn)vt[22]; /* slot 22 (offset 0x58) */
            if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) {
                bits = fn(img);
            }
        }
    }
    if (!bits) bits = *(uint32_t **)((uint8_t *)img + 0x14);
    return bits;
}

static inline void zhu_img_bits_changed(void *img)
{
    if (!img || IsBadReadPtr(img, sizeof(void *))) return;
    void **vt = *(void ***)img;
    if (!vt || IsBadReadPtr(vt, 0x48)) return;
    typedef void (__attribute__((thiscall)) *BitsChangedFn)(void *self);
    BitsChangedFn fn = (BitsChangedFn)vt[16]; /* slot 16 (+0x40): BitsChanged on both MemoryImage & DDImage */
    if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) {
        fn(img);
    }
}

#endif /* ZUMA_HOOK_UTIL_H */
