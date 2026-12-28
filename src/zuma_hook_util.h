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
#include "zuma_abi.h"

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
                DWORD rd = 0;
                if (fsize != INVALID_FILE_SIZE && fsize >= sizeof(IMAGE_DOS_HEADER) && fsize <= 16u * 1024u * 1024u) {
                    uint8_t *file_buf = (uint8_t *)HeapAlloc(GetProcessHeap(), 0, fsize);
                    if (file_buf) {
                        if (ReadFile(hFile, file_buf, fsize, &rd, NULL) && rd == fsize) {
                            size_t pe_off = 0, pe_len = fsize;
                            zuma_slice_popcap_container_pe(file_buf, fsize, &pe_off, &pe_len);
                            if (pe_off <= fsize && pe_len >= sizeof(IMAGE_DOS_HEADER) && pe_len <= fsize - pe_off) {
                                const uint8_t *pe_raw = file_buf + pe_off;
                                const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)pe_raw;
                                if (dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew > 0 &&
                                    (size_t)dos->e_lfanew + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) <= pe_len) {
                                    const uint8_t *nt_ptr = pe_raw + dos->e_lfanew;
                                    DWORD pe_sig = 0;
                                    memcpy(&pe_sig, nt_ptr, sizeof(pe_sig));
                                    const IMAGE_FILE_HEADER *fh = (const IMAGE_FILE_HEADER *)(nt_ptr + sizeof(DWORD));
                                    size_t sec_off = (size_t)dos->e_lfanew + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) + (size_t)fh->SizeOfOptionalHeader;
                                    if (pe_sig == IMAGE_NT_SIGNATURE && sec_off <= pe_len) {
                                        for (WORD s = 0; s < fh->NumberOfSections && s_cache.num_secs < 16; s++) {
                                            size_t sh_pos = sec_off + (size_t)s * sizeof(IMAGE_SECTION_HEADER);
                                            if (sh_pos + sizeof(IMAGE_SECTION_HEADER) > pe_len) break;
                                            const IMAGE_SECTION_HEADER *sh = (const IMAGE_SECTION_HEADER *)(pe_raw + sh_pos);
                                            if (!(sh->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
                                            if (sh->PointerToRawData == 0 || sh->SizeOfRawData == 0 || sh->PointerToRawData >= pe_len) continue;
                                            DWORD raw_sz = sh->SizeOfRawData;
                                            DWORD avail = (DWORD)(pe_len - sh->PointerToRawData);
                                            if (raw_sz > avail) raw_sz = avail;
                                            if (sh->Misc.VirtualSize > 0 && sh->Misc.VirtualSize < raw_sz) {
                                                raw_sz = sh->Misc.VirtualSize;
                                            }
                                            if (raw_sz == 0) continue;
                                            unsigned char *buf = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, raw_sz);
                                            if (buf) {
                                                memcpy(buf, pe_raw + sh->PointerToRawData, raw_sz);
                                                WORD idx = s_cache.num_secs++;
                                                s_cache.secs[idx].va = sh->VirtualAddress;
                                                s_cache.secs[idx].size = raw_sz;
                                                s_cache.secs[idx].data = buf;
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        HeapFree(GetProcessHeap(), 0, file_buf);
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

static inline void *zhu_find_pattern_ex(const char *pattern, const char *name, ZHU_LogFn log_fn, int require_unique)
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
    size_t pat_len = zhu_parse_pattern(pattern, pat_bytes, pat_mask, sizeof(pat_bytes));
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
                    if (!require_unique) {
                        if (log_fn) log_fn("AOB '%s' resolved -> %p (first)", name ? name : "?", found_match);
                        return found_match;
                    }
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
        void *disk_match = zhu_find_pattern_on_disk(base, pattern, name, log_fn, require_unique, &disk_matches);
        if (disk_match) return disk_match;
        if (log_fn) {
            log_fn("AOB ERROR '%s': expected %s match, found 0 in RAM and %d on disk!",
                   name ? name : "?", require_unique ? "1" : "at least 1", disk_matches);
        }
        return NULL;
    }
    if (log_fn) {
        log_fn("AOB ERROR '%s': expected 1 match, found %d!", name ? name : "?", match_count);
    }
    return NULL;
}

static inline void *zhu_find_unique_pattern(const char *pattern, const char *name, ZHU_LogFn log_fn)
{
    return zhu_find_pattern_ex(pattern, name, log_fn, 1);
}

static inline void *zhu_find_first_pattern(const char *pattern, const char *name, ZHU_LogFn log_fn)
{
    return zhu_find_pattern_ex(pattern, name, log_fn, 0);
}

static inline void *zhu_find_first_pattern_any(const char *const *patterns, size_t count, const char *name, ZHU_LogFn log_fn)
{
    if (!patterns) return NULL;
    for (size_t i = 0; i < count; ++i) {
        if (!patterns[i]) continue;
        void *p = zhu_find_pattern_ex(patterns[i], NULL, NULL, 0);
        if (p) {
            if (log_fn && name) log_fn("AOB '%s' resolved -> %p (cand %u)", name, p, (unsigned)i);
            return p;
        }
    }
    if (log_fn && name) {
        log_fn("AOB ERROR '%s': none of %u candidate patterns matched!", name, (unsigned)count);
    }
    return NULL;
}

typedef struct ZHU_Hook {
    void   *target;
    void   *trampoline;
    void   *detour;
    size_t  steal_len;
    uint8_t orig_bytes[32];
    int     installed;
    int     chained_on_e9;
} ZHU_Hook;

static inline size_t zhu_x86_modrm_len(const uint8_t *p)
{
    uint8_t m = p[0];
    uint8_t mod = (m >> 6) & 3u;
    uint8_t rm  = m & 7u;
    size_t  len = 1u;
    if (mod != 3u && rm == 4u) {
        uint8_t sib = p[1];
        len++;
        if (mod == 0u && (sib & 7u) == 5u) return len + 4u;
    } else if (mod == 0u && rm == 5u) {
        return len + 4u;
    }
    if (mod == 1u) return len + 1u;
    if (mod == 2u) return len + 4u;
    return len;
}

/* Minimal 32-bit x86 prologue instruction length decoder (returns 0 on unknown opcode). */
static inline size_t zhu_x86_insn_len(const uint8_t *p)
{
    size_t pos = 0;
    int opsz16 = 0;
    while (pos < 4u) {
        uint8_t b = p[pos];
        if (b == 0x66u) { opsz16 = 1; pos++; }
        else if (b == 0x64u || b == 0x65u || b == 0x26u || b == 0x2Eu || b == 0x36u || b == 0x3Eu ||
                 b == 0xF0u || b == 0xF2u || b == 0xF3u || b == 0x67u) { pos++; }
        else break;
    }
    uint8_t op = p[pos++];
    size_t imm32 = opsz16 ? 2u : 4u;

    if ((op >= 0x50u && op <= 0x5Fu) || op == 0x90u || op == 0x99u || op == 0x9Cu || op == 0x9Du || op == 0xC3u || op == 0xCCu) {
        return pos;
    }
    if (op == 0x6Au || (op >= 0x70u && op <= 0x7Fu) || op == 0xEBu || op == 0xA8u ||
        op == 0x04u || op == 0x0Cu || op == 0x14u || op == 0x1Cu || op == 0x24u || op == 0x2Cu || op == 0x34u || op == 0x3Cu) {
        return pos + 1u;
    }
    if (op == 0xC2u) return pos + 2u;
    if (op == 0x68u || (op >= 0xB8u && op <= 0xBFu) || op == 0xE8u || op == 0xE9u ||
        op == 0x05u || op == 0x0Du || op == 0x15u || op == 0x1Du || op == 0x25u || op == 0x2Du || op == 0x35u || op == 0x3Du || op == 0xA9u) {
        return pos + imm32;
    }
    if (op >= 0xA0u && op <= 0xA3u) {
        return pos + 4u; /* moffs32 */
    }
    if (op >= 0xD8u && op <= 0xDFu) {
        if (p[pos] >= 0xC0u) return pos + 1u; /* e.g. D9 E8 (fld1), D9 EE (fldz), DF E0 (fnstsw ax) */
        return pos + zhu_x86_modrm_len(p + pos);
    }
    if (op == 0x0Fu) {
        uint8_t op2 = p[pos++];
        if (op2 >= 0x80u && op2 <= 0x8Fu) return pos + 4u;
        if ((op2 >= 0x90u && op2 <= 0x9Fu) || op2 == 0xAFu || op2 == 0xB6u || op2 == 0xB7u || op2 == 0xBEu || op2 == 0xBFu) {
            return pos + zhu_x86_modrm_len(p + pos);
        }
        return 0u;
    }
    if (op == 0xFFu || op == 0x8Fu || op == 0x8Du ||
        op == 0x84u || op == 0x85u || (op >= 0x88u && op <= 0x8Bu) ||
        op == 0x00u || op == 0x01u || op == 0x02u || op == 0x03u ||
        op == 0x08u || op == 0x09u || op == 0x0Au || op == 0x0Bu ||
        op == 0x20u || op == 0x21u || op == 0x22u || op == 0x23u ||
        op == 0x28u || op == 0x29u || op == 0x2Au || op == 0x2Bu ||
        op == 0x30u || op == 0x31u || op == 0x32u || op == 0x33u ||
        op == 0x38u || op == 0x39u || op == 0x3Au || op == 0x3Bu) {
        return pos + zhu_x86_modrm_len(p + pos);
    }
    if (op == 0x80u || op == 0x83u || op == 0xC0u || op == 0xC1u || op == 0xC6u || op == 0x6Bu) {
        return pos + zhu_x86_modrm_len(p + pos) + 1u;
    }
    if (op == 0x81u || op == 0xC7u || op == 0x69u) {
        return pos + zhu_x86_modrm_len(p + pos) + imm32;
    }
    if (op == 0xF6u || op == 0xF7u) {
        uint8_t reg = (p[pos] >> 3) & 7u;
        size_t ml = zhu_x86_modrm_len(p + pos);
        if (reg == 0u || reg == 1u) ml += (op == 0xF6u) ? 1u : imm32;
        return pos + ml;
    }
    return 0u;
}

static inline size_t zhu_calc_steal_len(const uint8_t *t, size_t min_len)
{
    if (!t) return min_len;
    if (t[0] == 0xE9u) return 5u;
    size_t req = (min_len < 5u) ? 5u : min_len;
    size_t total = 0u;
    while (total < req) {
        size_t l = zhu_x86_insn_len(t + total);
        if (l == 0u || total + l > 28u) return min_len;
        total += l;
    }
    return total;
}

/* Install an x86 E9 inline trampoline hook.
 * If another DLL already hooked target[0] with E9, automatically chains through
 * the previous hook's target destination so independent DLLs stack safely. */
static inline int zhu_install_trampoline(ZHU_Hook *hk, void *target, size_t steal_len, void *detour, const char *name, ZHU_LogFn log_fn)
{
    if (!hk || !target || !detour || steal_len < 5 || steal_len > sizeof(hk->orig_bytes)) return 0;
    if (hk->installed) return 1;

    uint8_t *t = (uint8_t *)target;
    steal_len = zhu_calc_steal_len(t, steal_len);
    if (steal_len < 5 || steal_len > sizeof(hk->orig_bytes)) return 0;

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
        size_t src_pos = 0;
        size_t tramp_pos = 0;
        while (src_pos < steal_len) {
            size_t ilen = zhu_x86_insn_len(t + src_pos);
            if (ilen == 0 || src_pos + ilen > steal_len) {
                memcpy(tramp + tramp_pos, t + src_pos, steal_len - src_pos);
                tramp_pos += (steal_len - src_pos);
                src_pos = steal_len;
                break;
            }
            uint8_t op = t[src_pos];
            if ((op == 0xE8u || op == 0xE9u) && ilen == 5u) {
                int32_t orig_rel = 0;
                memcpy(&orig_rel, t + src_pos + 1u, 4);
                uintptr_t dest = (uintptr_t)t + src_pos + 5u + (uintptr_t)(intptr_t)orig_rel;
                int32_t new_rel = (int32_t)((intptr_t)dest - (intptr_t)(tramp + tramp_pos + 5u));
                tramp[tramp_pos] = op;
                memcpy(tramp + tramp_pos + 1u, &new_rel, 4);
                tramp_pos += 5u;
            } else if (op == 0xEBu && ilen == 2u) {
                int8_t r8 = (int8_t)t[src_pos + 1u];
                uintptr_t dest = (uintptr_t)t + src_pos + 2u + (uintptr_t)(intptr_t)r8;
                if (dest < (uintptr_t)t || dest >= (uintptr_t)(t + steal_len)) {
                    int32_t new_rel = (int32_t)((intptr_t)dest - (intptr_t)(tramp + tramp_pos + 5u));
                    tramp[tramp_pos] = 0xE9u;
                    memcpy(tramp + tramp_pos + 1u, &new_rel, 4);
                    tramp_pos += 5u;
                } else {
                    memcpy(tramp + tramp_pos, t + src_pos, ilen);
                    tramp_pos += ilen;
                }
            } else if (op >= 0x70u && op <= 0x7Fu && ilen == 2u) {
                int8_t r8 = (int8_t)t[src_pos + 1u];
                uintptr_t dest = (uintptr_t)t + src_pos + 2u + (uintptr_t)(intptr_t)r8;
                if (dest < (uintptr_t)t || dest >= (uintptr_t)(t + steal_len)) {
                    int32_t new_rel = (int32_t)((intptr_t)dest - (intptr_t)(tramp + tramp_pos + 6u));
                    tramp[tramp_pos] = 0x0Fu;
                    tramp[tramp_pos + 1u] = (uint8_t)(0x80u | (op & 0x0Fu));
                    memcpy(tramp + tramp_pos + 2u, &new_rel, 4);
                    tramp_pos += 6u;
                } else {
                    memcpy(tramp + tramp_pos, t + src_pos, ilen);
                    tramp_pos += ilen;
                }
            } else {
                memcpy(tramp + tramp_pos, t + src_pos, ilen);
                tramp_pos += ilen;
            }
            src_pos += ilen;
        }
        tramp[tramp_pos] = 0xE9;
        uintptr_t ret_addr = (uintptr_t)(t + steal_len);
        int32_t ret_rel = (int32_t)((intptr_t)ret_addr - (intptr_t)(tramp + tramp_pos + 5));
        memcpy(tramp + tramp_pos + 1, &ret_rel, 4);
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
    const ZumaAbiHeader *abi = zuma_get_abi();
    if (abi && abi->zuma_app_rva != 0u) {
        const uint8_t *base = (const uint8_t *)GetModuleHandleA(NULL);
        if (base) {
            s_app_ptr = (void **)(uintptr_t)(base + abi->zuma_app_rva);
            if (log_fn) log_fn("ZABI 'g_pApp' resolved -> %p", (void *)s_app_ptr);
            return s_app_ptr;
        }
    }
    void *p = zhu_find_unique_pattern("55 8B EC A1 ?? ?? ?? ?? 8B 88 C0 04 00 00 8B 11", "g_pApp", log_fn);
    if (p) s_app_ptr = *(void ***)((uint8_t *)p + 4);
    return s_app_ptr;
}

static inline void *zhu_abi_rva_ptr(uint32_t rva)
{
    const ZumaAbiHeader *abi = zuma_get_abi();
    if (!abi || abi->size < (uint32_t)sizeof(ZumaAbiHeader) || rva == 0u) return NULL;
    const uint8_t *base = (const uint8_t *)GetModuleHandleA(NULL);
    return base ? (void *)(base + rva) : NULL;
}

static inline void *zhu_get_str_assign(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_resolved = 0;
    if (s_resolved) return s_fn;
    s_resolved = 1;
    /* NOTE: abi->str_assign_rva stores the 1-arg assign(const char *) (ret 4);
     * zhu_get_str_assign must resolve the 2-arg assign(const char *, size_type)
     * overload (ret 8) expected by ZcpStdStrAssignFn. */
    if (zuma_abi_is_vc80()) {
        static const char *const k_pats[] = {
            "53 55 56 8B F1 8B 4E 18 83 F9 10 8D 5E 04 72 04",
            "55 8B EC 53 56 8B F1 8B 4E 18 83 F9 10 57 8D 5E 04 72 04"
        };
        s_fn = zhu_find_first_pattern_any(k_pats, 2, "std::string::assign", log_fn);
    } else {
        s_fn = zhu_find_unique_pattern(
            "55 8B EC 53 8B D9 8B 53 18 83 FA 10 56 57 72 05 8B 43 04 EB 03 8D 43 04",
            "std::string::assign", log_fn);
    }
    return s_fn;
}

static inline void *zhu_get_sexy_get_image(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    const ZumaAbiHeader *abi = zuma_get_abi();
    if (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->sexy_get_image_rva) {
        s_fn = zhu_abi_rva_ptr(abi->sexy_get_image_rva);
        if (s_fn) {
            if (log_fn) log_fn("ZABI 'SexyAppBase::GetImage' -> %p", s_fn);
            return s_fn;
        }
    }
    if (!zuma_abi_is_vc80()) {
        s_fn = zhu_find_unique_pattern(
            "55 8B EC 64 A1 00 00 00 00 6A FF 68 ?? ?? ?? ?? 50 8B 45 08 64 89 25 00 00 00 00 53 56 57 6A 01 50 8B F9 E8",
            "SexyAppBase::GetImage", log_fn);
    }
    return s_fn;
}

static inline void *zhu_get_operator_new(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    const ZumaAbiHeader *abi = zuma_get_abi();
    if (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->operator_new_rva) {
        s_fn = zhu_abi_rva_ptr(abi->operator_new_rva);
        if (s_fn) {
            if (log_fn) log_fn("ZABI 'operator new' -> %p", s_fn);
            return s_fn;
        }
    }
    if (!zuma_abi_is_vc80()) {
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
    }
    return s_fn;
}

static inline void *zhu_get_ddimage_ctor(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    const ZumaAbiHeader *abi = zuma_get_abi();
    if (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->ddimage_ctor_rva) {
        s_fn = zhu_abi_rva_ptr(abi->ddimage_ctor_rva);
        if (s_fn) {
            if (log_fn) log_fn("ZABI 'DDImage::ctor' -> %p", s_fn);
            return s_fn;
        }
    }
    if (!zuma_abi_is_vc80()) {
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
    }
    return s_fn;
}

static inline void *zhu_get_imagelib_ctor(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    const ZumaAbiHeader *abi = zuma_get_abi();
    if (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->imagelib_ctor_rva) {
        s_fn = zhu_abi_rva_ptr(abi->imagelib_ctor_rva);
        if (s_fn) {
            if (log_fn) log_fn("ZABI 'ImageLib::Image::ctor' -> %p", s_fn);
            return s_fn;
        }
    }
    if (!zuma_abi_is_vc80()) {
        s_fn = zhu_find_unique_pattern(
            "8B C1 33 C9 C7 00 ?? ?? ?? ?? 89 48 04 89 48 08 89 48 0C C3 90 90 90 90 90 90 90 90 90 90 90 90 8B 41 0C 50",
            "ImageLib::Image::ctor", log_fn);
    }
    return s_fn;
}

static inline void *zhu_get_imagelib_getimage(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    const ZumaAbiHeader *abi = zuma_get_abi();
    if (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->imagelib_getimage_rva) {
        s_fn = zhu_abi_rva_ptr(abi->imagelib_getimage_rva);
        if (s_fn) {
            if (log_fn) log_fn("ZABI 'ImageLib::GetImage' -> %p", s_fn);
            return s_fn;
        }
    }
    if (!zuma_abi_is_vc80()) {
        s_fn = zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC 28 01 00 00 A1 ?? ?? ?? ?? 33 45 04 53 56 8B 75 08",
            "ImageLib::GetImage", log_fn);
    }
    return s_fn;
}

static inline void *zhu_get_resmgr_doloadimage(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    const ZumaAbiHeader *abi = zuma_get_abi();
    if (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->resmgr_doloadimage_rva) {
        s_fn = zhu_abi_rva_ptr(abi->resmgr_doloadimage_rva);
        if (s_fn) {
            if (log_fn) log_fn("ZABI 'ResourceManager::DoLoadImage' -> %p", s_fn);
            return s_fn;
        }
    }
    if (!zuma_abi_is_vc80()) {
        s_fn = zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 24 53 56 8B 75 08 8B 46 58",
            "ResourceManager::DoLoadImage", log_fn);
    }
    return s_fn;
}

static inline void zhu_get_ddimage_dtor_and_vtbl(void **out_dtor, uintptr_t *out_vtbl, ZHU_LogFn log_fn)
{
    static void *s_dtor = NULL;
    static uintptr_t s_vtbl = 0;
    static int s_init = 0;
    if (!s_init) {
        s_init = 1;
        const ZumaAbiHeader *abi = zuma_get_abi();
        if (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) &&
            abi->ddimage_dtor_rva && abi->ddimage_vtbl_rva) {
            s_dtor = zhu_abi_rva_ptr(abi->ddimage_dtor_rva);
            s_vtbl = (uintptr_t)zhu_abi_rva_ptr(abi->ddimage_vtbl_rva);
            if (log_fn) log_fn("ZABI 'DDImage::~DDImage/vtbl' -> %p / 0x%p", s_dtor, (void *)s_vtbl);
        } else if (!zuma_abi_is_vc80()) {
            void *p = zhu_find_unique_pattern(
                "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 51 56 8B F1 89 75 F0 C7 06 ?? ?? ?? ?? 8B 46 48 85 C0",
                "DDImage::~DDImage", log_fn);
            if (p) {
                s_dtor = p;
                s_vtbl = *(const uintptr_t *)((const uint8_t *)p + 0x21);
                if (log_fn) log_fn("AOB 'DDImage::vtable' resolved -> 0x%p", (void *)s_vtbl);
            }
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
    const ZumaAbiHeader *abi = zuma_get_abi();
    if (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->widgetmgr_drawscreen_rva) {
        s_fn = zhu_abi_rva_ptr(abi->widgetmgr_drawscreen_rva);
        if (s_fn) {
            if (log_fn) log_fn("ZABI 'WidgetManager::DrawScreen' -> %p", s_fn);
            return s_fn;
        }
    }
    if (!zuma_abi_is_vc80()) {
        s_fn = zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC 18 01 00 00 53 56",
            "WidgetManager::DrawScreen", log_fn);
    }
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
        const ZumaAbiHeader *abi = zuma_get_abi();
        if (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) &&
            abi->gfx_draw_xy_rva && abi->gfx_draw_src_rva &&
            abi->gfx_draw_dst_src_rva && abi->gfx_draw_fxy_rva &&
            abi->gfx_set_draw_mode_rva) {
            s_fns.draw_xy       = zhu_abi_rva_ptr(abi->gfx_draw_xy_rva);
            s_fns.draw_src      = zhu_abi_rva_ptr(abi->gfx_draw_src_rva);
            s_fns.draw_dst_src  = zhu_abi_rva_ptr(abi->gfx_draw_dst_src_rva);
            s_fns.draw_fxy      = zhu_abi_rva_ptr(abi->gfx_draw_fxy_rva);
            s_fns.set_draw_mode = zhu_abi_rva_ptr(abi->gfx_set_draw_mode_rva);
            if (log_fn) log_fn("ZABI 'GraphicsFns' resolved -> xy=%p dst=%p", s_fns.draw_xy, s_fns.draw_dst_src);
        } else if (!zuma_abi_is_vc80()) {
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
    }
    return &s_fns;
}

static inline void *zhu_get_app_set_cursor(ZHU_LogFn log_fn)
{
    static void *s_fn = NULL;
    static int s_init = 0;
    if (s_init) return s_fn;
    s_init = 1;
    const ZumaAbiHeader *abi = zuma_get_abi();
    if (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->app_set_cursor_rva) {
        s_fn = zhu_abi_rva_ptr(abi->app_set_cursor_rva);
        if (s_fn) {
            if (log_fn) log_fn("ZABI 'SexyAppBase::SetCursor' -> %p", s_fn);
            return s_fn;
        }
    }
    if (!zuma_abi_is_vc80()) {
        s_fn = zhu_find_unique_pattern(
            "55 8B EC 8B 45 08 8B 11 89 81 BC 04 00 00 FF 52 20 5D C2 04 00",
            "SexyAppBase::SetCursor", log_fn);
    }
    return s_fn;
}

/* Cross-edition SexyAppBase::GetImage caller (VC70 takes 1 arg ret 4; VC80 takes 2 args ret 8). */
static inline void *zhu_call_sexy_get_image(void *fn_get_image, void *app, const void *msvc_str, int look_for_alpha)
{
    if (!fn_get_image || !app || !msvc_str) return NULL;
    if (zuma_abi_is_vc80()) {
        typedef void *(__attribute__((thiscall)) *GetImgFn80)(void *, const void *, int);
        return ((GetImgFn80)fn_get_image)(app, msvc_str, look_for_alpha ? 1 : 0);
    }
    typedef void *(__attribute__((thiscall)) *GetImgFn70)(void *, const void *);
    return ((GetImgFn70)fn_get_image)(app, msvc_str);
}

/* ---- Cross-edition Sexy/Zuma struct accessors ---- */

static inline size_t zhu_img_min_bytes(void)
{
    return zuma_abi_is_vc80() ? 0x38u : 0x18u;
}

static inline int zhu_img_width(const void *img)
{
    return *(const int *)((const uint8_t *)img + (zuma_abi_is_vc80() ? 0x24u : 0x04u));
}

static inline int zhu_img_height(const void *img)
{
    return *(const int *)((const uint8_t *)img + (zuma_abi_is_vc80() ? 0x28u : 0x08u));
}

static inline void zhu_img_set_dims(void *img, int w, int h)
{
    uint32_t off = zuma_abi_is_vc80() ? 0x24u : 0x04u;
    *(int *)((uint8_t *)img + off)      = w;
    *(int *)((uint8_t *)img + off + 4u) = h;
}

static inline int zhu_img_num_rows(const void *img)
{
    return *(const int *)((const uint8_t *)img + (zuma_abi_is_vc80() ? 0x2Cu : 0x0Cu));
}

static inline int zhu_img_num_cols(const void *img)
{
    return *(const int *)((const uint8_t *)img + (zuma_abi_is_vc80() ? 0x30u : 0x10u));
}

static inline uint32_t zhu_memimg_bits_changed_count(const void *img)
{
    return *(const uint32_t *)((const uint8_t *)img + (zuma_abi_is_vc80() ? 0x3Cu : 0x18u));
}

static inline void *zhu_ddimg_iface(const void *dd)
{
    size_t off = zuma_abi_is_vc80() ? 0x6Cu : 0x44u;
    if (!dd || IsBadReadPtr((const uint8_t *)dd + off, sizeof(void *))) return NULL;
    return *(void * const *)((const uint8_t *)dd + off);
}

static inline void *zhu_ddimg_surface(const void *dd)
{
    size_t off = zuma_abi_is_vc80() ? 0x70u : 0x48u;
    if (!dd || IsBadReadPtr((const uint8_t *)dd + off, sizeof(void *))) return NULL;
    return *(void * const *)((const uint8_t *)dd + off);
}

static inline int zhu_ddiface_is_3d(const void *dd_iface)
{
    size_t off = zuma_abi_is_vc80() ? 0x38u : 0x10u;
    if (!dd_iface || IsBadReadPtr((const uint8_t *)dd_iface + off, 1u)) return 0;
    return *(const uint8_t *)((const uint8_t *)dd_iface + off) != 0 ? 1 : 0;
}

static inline void *zhu_ddiface_d3d_device(const void *dd_iface)
{
    size_t helper_off = zuma_abi_is_vc80() ? 0x30u : 0x08u;
    if (!dd_iface || IsBadReadPtr((const uint8_t *)dd_iface + helper_off, sizeof(void *))) return NULL;
    void *helper = *(void * const *)((const uint8_t *)dd_iface + helper_off);
    if (!helper || IsBadReadPtr((const uint8_t *)helper + 0x1Cu, sizeof(void *))) return NULL;
    return *(void * const *)((const uint8_t *)helper + 0x1Cu);
}

static inline int zhu_app_screen_w(const void *app)
{
    if (!app) return 640;
    size_t off = zuma_abi_is_vc80() ? 0xC0u : 0x5Cu;
    return IsBadReadPtr((const uint8_t *)app + off, 4u) ? 640 : *(const int *)((const uint8_t *)app + off);
}

static inline int zhu_app_screen_h(const void *app)
{
    if (!app) return 480;
    size_t off = zuma_abi_is_vc80() ? 0xC4u : 0x60u;
    return IsBadReadPtr((const uint8_t *)app + off, 4u) ? 480 : *(const int *)((const uint8_t *)app + off);
}

static inline void *zhu_app_widget_mgr(const void *app)
{
    if (!app) return NULL;
    size_t off = zuma_abi_is_vc80() ? 0x320u : 0x2DCu;
    return IsBadReadPtr((const uint8_t *)app + off, sizeof(void *)) ? NULL : *(void * const *)((const uint8_t *)app + off);
}

static inline HWND zhu_app_hwnd(const void *app)
{
    if (!app) return NULL;
    size_t off = zuma_abi_is_vc80() ? 0x350u : 0x2FCu;
    return IsBadReadPtr((const uint8_t *)app + off, sizeof(HWND)) ? NULL : *(HWND const *)((const uint8_t *)app + off);
}

static inline void *zhu_app_dd_iface(const void *app)
{
    if (!app) return NULL;
    size_t off = zuma_abi_is_vc80() ? 0x36Cu : 0x31Cu;
    return IsBadReadPtr((const uint8_t *)app + off, sizeof(void *)) ? NULL : *(void * const *)((const uint8_t *)app + off);
}

static inline uint8_t *zhu_app_board(const void *app)
{
    if (!app) return NULL;
    size_t off = (zuma_abi_is_vc80() ? 0x5D8u : 0x5E4u) + zuma_abi_app_bias();
    return IsBadReadPtr((const uint8_t *)app + off, sizeof(void *)) ? NULL : *(uint8_t * const *)((const uint8_t *)app + off);
}

static inline void *zhu_app_profile(const void *app)
{
    if (!app) return NULL;
    size_t off = 0x614u + zuma_abi_app_bias();
    return IsBadReadPtr((const uint8_t *)app + off, sizeof(void *)) ? NULL : *(void * const *)((const uint8_t *)app + off);
}

static inline void *zhu_app_mover(const void *app)
{
    if (!app) return NULL;
    size_t off = (zuma_abi_is_vc80() ? 0x5D4u : 0x5E0u) + zuma_abi_app_bias();
    return IsBadReadPtr((const uint8_t *)app + off, sizeof(void *)) ? NULL : *(void * const *)((const uint8_t *)app + off);
}

static inline size_t zhu_app_is_windowed_off(void)
{
    return zuma_abi_is_vc80() ? 0x343u : 0x2F2u;
}

static inline size_t zhu_app_cursor_num_off(void)
{
    return zuma_abi_is_vc80() ? 0x4B0u : 0x4BCu;
}

static inline size_t zhu_app_custom_cursors_off(void)
{
    return zuma_abi_is_vc80() ? 0x3B4u : 0x3BCu;
}

static inline size_t zhu_app_custom_cursors_enabled_off(void)
{
    return zuma_abi_is_vc80() ? 0x500u : 0x4CCu;
}

static inline uint8_t zhu_call_wm_drawscreen(void *fn, void *wm)
{
    if (!fn || !wm) return 0;
    if (zuma_abi_edition() == ZUMA_ED_VC80_STEAM) {
        uint8_t ret = 0;
        __asm__ volatile (
            "call *%2"
            : "=a"(ret), "+D"(wm)
            : "r"(fn)
            : "ecx", "edx", "cc", "memory"
        );
        return ret;
    }
    typedef uint8_t (__attribute__((thiscall)) *DrawScreenFn)(void *wm);
    return ((DrawScreenFn)fn)(wm);
}

static inline void *zhu_app_level_mgr(const void *app)
{
    if (!app) return NULL;
    size_t off = 0x608u + zuma_abi_app_bias();
    return IsBadReadPtr((const uint8_t *)app + off, sizeof(void *)) ? NULL : *(void * const *)((const uint8_t *)app + off);
}

static inline void zhu_wm_mouse_xy(const void *wm, int *out_x, int *out_y)
{
    const ZumaAbiHeader *abi = zuma_get_abi();
    uint32_t off_y = (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->wm_mouse_y_offset)
        ? abi->wm_mouse_y_offset : (zuma_abi_is_vc80() ? 0xE4u : 0x58u);
    if (!wm || IsBadReadPtr((const uint8_t *)wm + (off_y - 4u), 8u)) {
        if (out_x) *out_x = 0;
        if (out_y) *out_y = 0;
        return;
    }
    if (out_x) *out_x = *(const int *)((const uint8_t *)wm + (off_y - 4u));
    if (out_y) *out_y = *(const int *)((const uint8_t *)wm + off_y);
}

static inline void zhu_gfx_trans_xy(const void *g, int *out_tx, int *out_ty)
{
    if (!g) {
        if (out_tx) *out_tx = 0;
        if (out_ty) *out_ty = 0;
        return;
    }
    if (zuma_abi_is_vc80()) {
        if (out_tx) *out_tx = (int)(*(const float *)((const uint8_t *)g + 0x08u));
        if (out_ty) *out_ty = (int)(*(const float *)((const uint8_t *)g + 0x0Cu));
    } else {
        if (out_tx) *out_tx = *(const int *)((const uint8_t *)g + 0x08u);
        if (out_ty) *out_ty = *(const int *)((const uint8_t *)g + 0x0Cu);
    }
}

static inline const int *zhu_gfx_clip_rect(const void *g)
{
    return (const int *)((const uint8_t *)g + (zuma_abi_is_vc80() ? 0x20u : 0x10u));
}

static inline const int *zhu_gfx_color_ptr(const void *g)
{
    return (const int *)((const uint8_t *)g + (zuma_abi_is_vc80() ? 0x30u : 0x20u));
}

static inline void *zhu_imgres_get_ddimage(const void *item)
{
    if (!item) return NULL;
    if (!zuma_abi_is_vc80()) {
        return IsBadReadPtr((const uint8_t *)item + 0x40u, sizeof(void *))
            ? NULL : *(void * const *)((const uint8_t *)item + 0x40u);
    }
    if (IsBadReadPtr((const uint8_t *)item + 0x6Cu, 8u)) return NULL;
    void *sh = *(void * const *)((const uint8_t *)item + 0x6Cu);
    if (sh && !IsBadReadPtr(sh, sizeof(void *))) {
        void *img = *(void * const *)sh;
        if (img) return img;
    }
    return *(void * const *)((const uint8_t *)item + 0x70u);
}

static inline uint32_t *zhu_img_get_bits(void *img)
{
    int vc80 = zuma_abi_is_vc80();
    size_t bits_off = vc80 ? 0x38u : 0x14u;
    size_t getbits_slot = vc80 ? 31u : 22u;
    if (!img || IsBadReadPtr(img, bits_off + sizeof(uint32_t *))) return NULL;
    uint32_t *bits = *(uint32_t **)((uint8_t *)img + bits_off);
    if (!bits) {
        void **vt = *(void ***)img;
        if (vt && !IsBadReadPtr(vt, (getbits_slot + 1u) * sizeof(void *))) {
            typedef uint32_t *(__attribute__((thiscall)) *GetBitsFn)(void *self);
            GetBitsFn fn = (GetBitsFn)vt[getbits_slot]; /* slot 22 (VC70 +0x58) / slot 31 (VC80 +0x7C) */
            if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) {
                bits = fn(img);
            }
        }
    }
    if (!bits) bits = *(uint32_t **)((uint8_t *)img + bits_off);
    return bits;
}

static inline void zhu_img_bits_changed(void *img)
{
    if (!img || IsBadReadPtr(img, sizeof(void *))) return;
    size_t bc_slot = zuma_abi_is_vc80() ? 25u : 16u;
    void **vt = *(void ***)img;
    if (!vt || IsBadReadPtr(vt, (bc_slot + 1u) * sizeof(void *))) return;
    typedef void (__attribute__((thiscall)) *BitsChangedFn)(void *self);
    BitsChangedFn fn = (BitsChangedFn)vt[bc_slot]; /* slot 16 (+0x40 VC70) / slot 25 (+0x64 VC80) */
    if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) {
        fn(img);
    }
}

static inline int zhu_zcp_resolve_asset(const char *base_dir_or_id, const char *raw_attr, char *out, int cap)
{
    if (!out || cap <= 0 || !raw_attr || !raw_attr[0]) return 0;
    typedef int (__cdecl *ZcpResolveAssetFn)(const char *, const char *, char *, int);
    HMODULE hZcp = GetModuleHandleA("zumacustompath.dll");
    if (hZcp) {
        ZcpResolveAssetFn fn = (ZcpResolveAssetFn)(uintptr_t)GetProcAddress(hZcp, "ZCP_ResolveAsset");
        if (fn && fn(base_dir_or_id, raw_attr, out, cap)) return 1;
    }
    return 0;
}

static inline int zhu_zcp_sanitize_thumb_id(const char *level_id, char *out, int cap)
{
    if (!out || cap <= 0 || !level_id || !level_id[0]) return 0;
    typedef int (__cdecl *ZcpSanitizeThumbFn)(const char *, char *, int);
    HMODULE hZcp = GetModuleHandleA("zumacustompath.dll");
    if (hZcp) {
        ZcpSanitizeThumbFn fn = (ZcpSanitizeThumbFn)(uintptr_t)GetProcAddress(hZcp, "ZCP_SanitizeThumbId");
        if (fn && fn(level_id, out, cap)) return 1;
    }
    return 0;
}

static inline int zhu_dir_has_any_file(const char *pattern)
{
    if (!pattern || !pattern[0]) return 0;
    WIN32_FIND_DATAA fd;
    memset(&fd, 0, sizeof(fd));
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int found = 0;
    do {
        if (fd.cFileName[0] == '.' &&
            (fd.cFileName[1] == '\0' || (fd.cFileName[1] == '.' && fd.cFileName[2] == '\0'))) {
            continue;
        }
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            found = 1;
            break;
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return found;
}

/* Returns 1 only if the active mod/game directory contains an imagescustomres/
 * folder with at least one asset file. Cached per-process. */
static inline int zhu_has_customres_assets_in_dir(const char *game_dir)
{
    static volatile LONG s_cached = -1;
    LONG cur = s_cached;
    if (cur >= 0) return (int)cur;

    int has = 0;
    if (zhu_dir_has_any_file("imagescustomres\\*")) {
        has = 1;
    }
    if (!has && game_dir && game_dir[0]) {
        char pat[MAX_PATH * 2];
        size_t gl = strlen(game_dir);
        while (gl > 0 && (game_dir[gl - 1] == '\\' || game_dir[gl - 1] == '/')) gl--;
        if (gl > 0 && gl + 24 < sizeof(pat)) {
            snprintf(pat, sizeof(pat), "%.*s\\imagescustomres\\*", (int)gl, game_dir);
            if (zhu_dir_has_any_file(pat)) has = 1;
        }
    }
    if (!has) {
        static const char *const k_sentinels[] = {
            "imagescustomres\\mmscreen.jpg",
            "imagescustomres\\mmscreen.webp",
            "imagescustomres\\mmscreen.png",
            "imagescustomres\\menubar.jpg",
            "imagescustomres\\menubar.png",
            "imagescustomres\\advback.jpg"
        };
        for (size_t i = 0; i < sizeof(k_sentinels) / sizeof(k_sentinels[0]); ++i) {
            DWORD a = GetFileAttributesA(k_sentinels[i]);
            if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) {
                has = 1;
                break;
            }
            if (game_dir && game_dir[0]) {
                char cand[MAX_PATH * 2];
                size_t gl = strlen(game_dir);
                while (gl > 0 && (game_dir[gl - 1] == '\\' || game_dir[gl - 1] == '/')) gl--;
                if (gl > 0 && gl + 48 < sizeof(cand)) {
                    snprintf(cand, sizeof(cand), "%.*s\\%s", (int)gl, game_dir, k_sentinels[i]);
                    a = GetFileAttributesA(cand);
                    if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) {
                        has = 1;
                        break;
                    }
                }
            }
        }
    }
    InterlockedExchange(&s_cached, has ? 1 : 0);
    return has;
}

static inline int zhu_has_customres_assets(void)
{
    char exe_dir[MAX_PATH] = {0};
    DWORD n = GetModuleFileNameA(NULL, exe_dir, (DWORD)(sizeof(exe_dir) - 1));
    if (n > 0 && n < sizeof(exe_dir)) {
        exe_dir[n] = '\0';
        for (int i = (int)n - 1; i >= 0; --i) {
            if (exe_dir[i] == '\\' || exe_dir[i] == '/') {
                exe_dir[i] = '\0';
                break;
            }
        }
    }
    return zhu_has_customres_assets_in_dir(exe_dir);
}

#endif /* ZUMA_HOOK_UTIL_H */
