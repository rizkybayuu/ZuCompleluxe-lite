/* zuma_portable_reg.h - Zero-Registry Portable IAT Hook (ADVAPI32 -> properties\zucomplexconf.ini)
 *
 * Redirects PopCap/Zuma Registry calls (HKLM/HKCU\SOFTWARE\PopCap\Zuma) to the
 * shared portable properties\zucomplexconf.ini via zuma_conf_path.h.
 * Installed early by zumadllchecker.dll (before WinMain / ReadFromRegistry) and
 * guarded against double-installation if zumareshandler.dll loads later.
 */
#ifndef ZUMA_PORTABLE_REG_H
#define ZUMA_PORTABLE_REG_H

#include "zuma_conf_path.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__) && defined(__i386__)
#define ZPREG_ALIGN_STACK __attribute__((force_align_arg_pointer))
#else
#define ZPREG_ALIGN_STACK
#endif

#define ZRES_SYN_REG_MAGIC 0x5A430000u
#define ZRES_SYN_REG_MAX   64

typedef LONG (WINAPI *fRegOpenKeyExA)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LONG (WINAPI *fRegCreateKeyExA)(HKEY, LPCSTR, DWORD, LPSTR, DWORD, REGSAM, const LPSECURITY_ATTRIBUTES, PHKEY, LPDWORD);
typedef LONG (WINAPI *fRegQueryValueExA)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG (WINAPI *fRegSetValueExA)(HKEY, LPCSTR, DWORD, DWORD, const BYTE *, DWORD);
typedef LONG (WINAPI *fRegDeleteValueA)(HKEY, LPCSTR);
typedef LONG (WINAPI *fRegCloseKey)(HKEY);

static fRegOpenKeyExA    g_real_RegOpenKeyExA    = NULL;
static fRegCreateKeyExA  g_real_RegCreateKeyExA  = NULL;
static fRegQueryValueExA g_real_RegQueryValueExA = NULL;
static fRegSetValueExA   g_real_RegSetValueExA   = NULL;
static fRegDeleteValueA  g_real_RegDeleteValueA  = NULL;
static fRegCloseKey      g_real_RegCloseKey      = NULL;

typedef struct {
    int  in_use;
    char path[256];
} ZresSynRegSlot;

static ZresSynRegSlot   g_syn_reg[ZRES_SYN_REG_MAX];
static CRITICAL_SECTION g_syn_reg_cs;
static int              g_syn_reg_cs_init = 0;
static int              g_reg_ini_migrated = 0;
static int              g_zpreg_installed = 0;

static void zres_reg_lock(void)
{
    if (!g_syn_reg_cs_init) {
        InitializeCriticalSection(&g_syn_reg_cs);
        g_syn_reg_cs_init = 1;
    }
    EnterCriticalSection(&g_syn_reg_cs);
}

static void zres_reg_unlock(void)
{
    if (g_syn_reg_cs_init) LeaveCriticalSection(&g_syn_reg_cs);
}

static int zres_strcasestr_pos(const char *hay, const char *needle)
{
    if (!hay || !needle || !needle[0]) return -1;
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
        if (j == nlen) return (int)i;
    }
    return -1;
}

static int zres_is_known_dword_key(const char *name)
{
    static const char *const k_dw[] = {
        "ScreenMode", "CustomCursors", "MusicVolume", "SfxVolume", "Muted",
        "WaitForVSync", "InProgress", "ITSuccess", "TimesPlayed", "TimesExecuted",
        "LastVerCheckQueryTime", "Version", "MinVidMemory", "RecVidMemory"
    };
    if (!name || !name[0]) return 0;
    for (size_t i = 0; i < sizeof(k_dw) / sizeof(k_dw[0]); ++i) {
        if (stricmp(name, k_dw[i]) == 0) return 1;
    }
    return 0;
}

static int zres_is_known_str_key(const char *name)
{
    static const char *const k_sz[] = { "CurUser", "FailureReason", "Warning" };
    if (!name || !name[0]) return 0;
    for (size_t i = 0; i < sizeof(k_sz) / sizeof(k_sz[0]); ++i) {
        if (stricmp(name, k_sz[i]) == 0) return 1;
    }
    return 0;
}

static void zres_reg_norm_sub(const char *parent, const char *sub, char *out, size_t cap)
{
    char tmp[256] = {0};
    if (parent && parent[0] && sub && sub[0]) snprintf(tmp, sizeof(tmp), "%s\\%s", parent, sub);
    else if (sub && sub[0]) snprintf(tmp, sizeof(tmp), "%s", sub);
    else if (parent && parent[0]) snprintf(tmp, sizeof(tmp), "%s", parent);

    size_t oi = 0;
    for (size_t i = 0; tmp[i] && oi + 1 < cap; ++i) {
        char ch = (tmp[i] == '/') ? '\\' : tmp[i];
        if (oi == 0 && ch == '\\') continue;
        if (oi > 0 && ch == '\\' && out[oi - 1] == '\\') continue;
        out[oi++] = ch;
    }
    while (oi > 0 && out[oi - 1] == '\\') --oi;
    out[oi] = '\0';
}

static void zres_reg_map_section(const char *norm_path, char *out_sec, size_t cap)
{
    int pos = zres_strcasestr_pos(norm_path, "PopCap\\");
    if (pos >= 0) {
        const char *after = norm_path + pos + 7; /* skip "PopCap\" */
        const char *slash = strchr(after, '\\');
        if (!slash || !slash[1]) {
            snprintf(out_sec, cap, "GameOptions");
        } else {
            char sub[128] = {0};
            size_t si = 0;
            for (const char *p = slash + 1; *p && si + 1 < sizeof(sub); ++p) {
                sub[si++] = (*p == '\\') ? ':' : *p;
            }
            sub[si] = '\0';
            snprintf(out_sec, cap, "GameOptions:%s", sub);
        }
        return;
    }
    snprintf(out_sec, cap, "REG:%s", (norm_path && norm_path[0]) ? norm_path : "ROOT");
}

static void zres_reg_migrate_legacy_ini_once(void)
{
    if (g_reg_ini_migrated) return;
    g_reg_ini_migrated = 1;

    char exe_dir[MAX_PATH] = {0};
    if (!zuma_conf_resolve_exe_dir(exe_dir, sizeof(exe_dir)) || !exe_dir[0]) return;
    char leg_path[MAX_PATH] = {0};
    snprintf(leg_path, sizeof(leg_path), "%s\\zuma_android_reg.ini", exe_dir);
    leg_path[sizeof(leg_path) - 1] = '\0';
    if (!zuma_conf_file_exists_and_mtime(leg_path, NULL)) return;

    char target_ini[MAX_PATH] = {0};
    zuma_conf_resolve_write(target_ini, sizeof(target_ini));
    if (!target_ini[0]) return;

    FILE *fp = fopen(leg_path, "r");
    if (!fp) return;

    char cur_sec[256] = {0};
    char line[1024];
    int migrated_any = 0;
    while (fgets(line, sizeof(line), fp)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r' || line[l - 1] == ' ' || line[l - 1] == '\t')) {
            line[--l] = '\0';
        }
        char *p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p || *p == ';' || *p == '#') continue;
        if (*p == '[') {
            char *rb = strchr(p + 1, ']');
            if (rb) {
                *rb = '\0';
                char *sec_raw = p + 1;
                if (strncasecmp(sec_raw, "REG:", 4) == 0) sec_raw += 4;
                zres_reg_map_section(sec_raw, cur_sec, sizeof(cur_sec));
            }
            continue;
        }
        if (!cur_sec[0]) continue;
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = p, *v = eq + 1;
        while (eq > k && (eq[-1] == ' ' || eq[-1] == '\t')) *--eq = '\0';
        while (*v == ' ' || *v == '\t') ++v;
        if (!k[0]) continue;

        char existing[64] = {0};
        GetPrivateProfileStringA(cur_sec, k, "__ZC_MISS__", existing, sizeof(existing), target_ini);
        if (strcmp(existing, "__ZC_MISS__") != 0) continue;

        char enc[1024];
        if (strncmp(v, "D:", 2) == 0 && zres_is_known_dword_key(k)) {
            DWORD dv = (DWORD)strtoul(v + 2, NULL, 16);
            snprintf(enc, sizeof(enc), "%lu", (unsigned long)dv);
        } else if (strncmp(v, "S:", 2) == 0 && zres_is_known_str_key(k)) {
            snprintf(enc, sizeof(enc), "%s", v + 2);
        } else {
            snprintf(enc, sizeof(enc), "%s", v);
        }
        if (WritePrivateProfileStringA(cur_sec, k, enc, target_ini)) migrated_any = 1;
    }
    fclose(fp);
    if (migrated_any) {
        WritePrivateProfileStringA(NULL, NULL, NULL, target_ini);
        DeleteFileA(leg_path);
    }
}

static ZresSynRegSlot *zres_lookup_syn(HKEY hk)
{
    uintptr_t v = (uintptr_t)hk;
    if ((v & 0xFFFF0000u) != ZRES_SYN_REG_MAGIC) return NULL;
    DWORD idx = (DWORD)(v & 0xFFFFu);
    if (idx >= ZRES_SYN_REG_MAX || !g_syn_reg[idx].in_use) return NULL;
    return &g_syn_reg[idx];
}

static HKEY zres_alloc_syn(const char *path)
{
    for (DWORD i = 0; i < ZRES_SYN_REG_MAX; ++i) {
        if (!g_syn_reg[i].in_use) {
            g_syn_reg[i].in_use = 1;
            snprintf(g_syn_reg[i].path, sizeof(g_syn_reg[i].path), "%s", path ? path : "");
            return (HKEY)(uintptr_t)(ZRES_SYN_REG_MAGIC | i);
        }
    }
    return NULL;
}

static ZPREG_ALIGN_STACK LONG WINAPI hk_RegOpenKeyExA(HKEY hKey, LPCSTR lpSubKey, DWORD ulOptions, REGSAM samDesired, PHKEY phkResult)
{
    zres_reg_lock();
    ZresSynRegSlot *parent = zres_lookup_syn(hKey);
    if (parent || (lpSubKey && zres_strcasestr_pos(lpSubKey, "PopCap") >= 0)) {
        if (!phkResult) { zres_reg_unlock(); return ERROR_INVALID_PARAMETER; }
        char norm[256] = {0};
        zres_reg_norm_sub(parent ? parent->path : "", lpSubKey ? lpSubKey : "", norm, sizeof(norm));
        HKEY syn = zres_alloc_syn(norm);
        zres_reg_unlock();
        if (!syn) return ERROR_NOT_ENOUGH_MEMORY;
        *phkResult = syn;
        return ERROR_SUCCESS;
    }
    zres_reg_unlock();
    return g_real_RegOpenKeyExA ? g_real_RegOpenKeyExA(hKey, lpSubKey, ulOptions, samDesired, phkResult) : ERROR_FILE_NOT_FOUND;
}

static ZPREG_ALIGN_STACK LONG WINAPI hk_RegCreateKeyExA(HKEY hKey, LPCSTR lpSubKey, DWORD Reserved, LPSTR lpClass, DWORD dwOptions,
                                      REGSAM samDesired, const LPSECURITY_ATTRIBUTES lpSA, PHKEY phkResult, LPDWORD lpdwDisp)
{
    zres_reg_lock();
    ZresSynRegSlot *parent = zres_lookup_syn(hKey);
    if (parent || (lpSubKey && zres_strcasestr_pos(lpSubKey, "PopCap") >= 0)) {
        if (!phkResult) { zres_reg_unlock(); return ERROR_INVALID_PARAMETER; }
        char norm[256] = {0};
        zres_reg_norm_sub(parent ? parent->path : "", lpSubKey ? lpSubKey : "", norm, sizeof(norm));
        HKEY syn = zres_alloc_syn(norm);
        zres_reg_unlock();
        if (!syn) return ERROR_NOT_ENOUGH_MEMORY;
        *phkResult = syn;
        if (lpdwDisp) *lpdwDisp = REG_OPENED_EXISTING_KEY;
        return ERROR_SUCCESS;
    }
    zres_reg_unlock();
    return g_real_RegCreateKeyExA
        ? g_real_RegCreateKeyExA(hKey, lpSubKey, Reserved, lpClass, dwOptions, samDesired, lpSA, phkResult, lpdwDisp)
        : ERROR_ACCESS_DENIED;
}

static ZPREG_ALIGN_STACK LONG WINAPI hk_RegQueryValueExA(HKEY hKey, LPCSTR lpValueName, LPDWORD lpReserved, LPDWORD lpType,
                                      LPBYTE lpData, LPDWORD lpcbData)
{
    zres_reg_lock();
    ZresSynRegSlot *slot = zres_lookup_syn(hKey);
    if (!slot) {
        zres_reg_unlock();
        return g_real_RegQueryValueExA ? g_real_RegQueryValueExA(hKey, lpValueName, lpReserved, lpType, lpData, lpcbData) : ERROR_FILE_NOT_FOUND;
    }
    zres_reg_migrate_legacy_ini_once();
    char sec[300] = {0}, ini_path[MAX_PATH] = {0}, raw[1024] = {0}, slot_path[256] = {0};
    snprintf(slot_path, sizeof(slot_path), "%s", slot->path);
    zres_reg_map_section(slot_path, sec, sizeof(sec));
    zuma_conf_resolve_read(ini_path, sizeof(ini_path));
    const char *vname = (lpValueName && lpValueName[0]) ? lpValueName : "(Default)";
    GetPrivateProfileStringA(sec, vname, "__ZC_MISS__", raw, sizeof(raw), ini_path);

    /* One-time migration fallback: if a key (e.g. MusicVolume/SfxVolume) is not yet in
     * properties\zucomplexconf.ini, seed it from the real Windows Registry if present. */
    if (strcmp(raw, "__ZC_MISS__") == 0 && slot_path[0] &&
        g_real_RegOpenKeyExA && g_real_RegQueryValueExA && g_real_RegCloseKey) {
        static const HKEY k_roots[2] = { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE };
        for (int r = 0; r < 2; ++r) {
            HKEY real_hk = NULL;
            if (g_real_RegOpenKeyExA(k_roots[r], slot_path, 0, KEY_READ, &real_hk) == ERROR_SUCCESS && real_hk) {
                DWORD rtype = 0, rlen = 512;
                BYTE rbuf[512] = {0};
                LONG qrc = g_real_RegQueryValueExA(real_hk, lpValueName, NULL, &rtype, rbuf, &rlen);
                g_real_RegCloseKey(real_hk);
                if (qrc == ERROR_SUCCESS) {
                    char encoded[1024] = {0};
                    if (rtype == REG_DWORD && rlen >= sizeof(DWORD)) {
                        DWORD dv = 0;
                        memcpy(&dv, rbuf, sizeof(DWORD));
                        if (zres_is_known_dword_key(vname)) snprintf(encoded, sizeof(encoded), "%lu", (unsigned long)dv);
                        else snprintf(encoded, sizeof(encoded), "D:%08lx", (unsigned long)dv);
                    } else if ((rtype == REG_SZ || rtype == REG_EXPAND_SZ) && rlen > 0) {
                        DWORD n = (rlen < sizeof(rbuf) - 1u) ? rlen : (DWORD)(sizeof(rbuf) - 1u);
                        rbuf[n] = '\0';
                        if (zres_is_known_str_key(vname)) snprintf(encoded, sizeof(encoded), "%s", (const char *)rbuf);
                        else snprintf(encoded, sizeof(encoded), "S:%s", (const char *)rbuf);
                    } else if (rlen > 0) {
                        strcpy(encoded, "B:");
                        for (DWORD i = 0; i < rlen && 2u + i * 2u + 2u < sizeof(encoded); ++i) {
                            snprintf(encoded + 2u + i * 2u, 3, "%02x", (unsigned)rbuf[i]);
                        }
                    }
                    if (encoded[0]) {
                        char write_ini[MAX_PATH] = {0};
                        zuma_conf_resolve_write(write_ini, sizeof(write_ini));
                        if (write_ini[0]) {
                            WritePrivateProfileStringA(sec, vname, encoded, write_ini);
                            WritePrivateProfileStringA(NULL, NULL, NULL, write_ini);
                        }
                        snprintf(raw, sizeof(raw), "%s", encoded);
                        break;
                    }
                }
            }
        }
    }
    zres_reg_unlock();

    if (strcmp(raw, "__ZC_MISS__") == 0) return ERROR_FILE_NOT_FOUND;

    if (strncmp(raw, "D:", 2) == 0) {
        DWORD dv = (DWORD)strtoul(raw + 2, NULL, 16);
        if (lpType) *lpType = REG_DWORD;
        DWORD cap = lpcbData ? *lpcbData : sizeof(DWORD);
        if (lpcbData) *lpcbData = sizeof(DWORD);
        if (lpData) {
            if (cap < sizeof(DWORD)) return ERROR_MORE_DATA;
            memcpy(lpData, &dv, sizeof(DWORD));
        }
        return ERROR_SUCCESS;
    } else if (strncmp(raw, "B:", 2) == 0) {
        const char *hex = raw + 2;
        DWORD blen = (DWORD)(strlen(hex) / 2u);
        if (lpType) *lpType = REG_BINARY;
        DWORD cap = lpcbData ? *lpcbData : blen;
        if (lpcbData) *lpcbData = blen;
        if (lpData) {
            if (cap < blen) return ERROR_MORE_DATA;
            for (DWORD i = 0; i < blen; ++i) {
                char hh[3] = { hex[i * 2u], hex[i * 2u + 1u], '\0' };
                lpData[i] = (BYTE)strtoul(hh, NULL, 16);
            }
        }
        return ERROR_SUCCESS;
    } else if (strncmp(raw, "S:", 2) != 0 && zres_is_known_dword_key(vname)) {
        DWORD dv = (DWORD)strtoul(raw, NULL, 0);
        if (lpType) *lpType = REG_DWORD;
        DWORD cap = lpcbData ? *lpcbData : sizeof(DWORD);
        if (lpcbData) *lpcbData = sizeof(DWORD);
        if (lpData) {
            if (cap < sizeof(DWORD)) return ERROR_MORE_DATA;
            memcpy(lpData, &dv, sizeof(DWORD));
        }
        return ERROR_SUCCESS;
    } else {
        const char *str = (strncmp(raw, "S:", 2) == 0) ? (raw + 2) : raw;
        DWORD slen = (DWORD)strlen(str) + 1u;
        if (lpType) *lpType = REG_SZ;
        DWORD cap = lpcbData ? *lpcbData : slen;
        if (lpcbData) *lpcbData = slen;
        if (lpData) {
            if (cap < slen) return ERROR_MORE_DATA;
            memcpy(lpData, str, slen);
        }
        return ERROR_SUCCESS;
    }
}

static ZPREG_ALIGN_STACK LONG WINAPI hk_RegSetValueExA(HKEY hKey, LPCSTR lpValueName, DWORD Reserved, DWORD dwType,
                                    const BYTE *lpData, DWORD cbData)
{
    zres_reg_lock();
    ZresSynRegSlot *slot = zres_lookup_syn(hKey);
    if (!slot) {
        zres_reg_unlock();
        return g_real_RegSetValueExA ? g_real_RegSetValueExA(hKey, lpValueName, Reserved, dwType, lpData, cbData) : ERROR_ACCESS_DENIED;
    }
    zres_reg_migrate_legacy_ini_once();
    char sec[300] = {0}, ini_path[MAX_PATH] = {0}, encoded[1024] = {0};
    zres_reg_map_section(slot->path, sec, sizeof(sec));
    zuma_conf_resolve_write(ini_path, sizeof(ini_path));
    const char *vname = (lpValueName && lpValueName[0]) ? lpValueName : "(Default)";

    if (dwType == REG_DWORD && lpData && cbData >= sizeof(DWORD)) {
        DWORD dv = 0;
        memcpy(&dv, lpData, sizeof(DWORD));
        if (zres_is_known_dword_key(vname)) snprintf(encoded, sizeof(encoded), "%lu", (unsigned long)dv);
        else snprintf(encoded, sizeof(encoded), "D:%08lx", (unsigned long)dv);
    } else if ((dwType == REG_SZ || dwType == REG_EXPAND_SZ) && lpData) {
        char sbuf[512] = {0};
        DWORD n = (cbData < sizeof(sbuf) - 1u) ? cbData : (DWORD)(sizeof(sbuf) - 1u);
        if (n > 0) memcpy(sbuf, lpData, n);
        sbuf[n] = '\0';
        if (zres_is_known_str_key(vname)) snprintf(encoded, sizeof(encoded), "%s", sbuf);
        else snprintf(encoded, sizeof(encoded), "S:%s", sbuf);
    } else if (lpData && cbData > 0u) {
        strcpy(encoded, "B:");
        for (DWORD i = 0; i < cbData && 2u + i * 2u + 2u < sizeof(encoded); ++i) {
            snprintf(encoded + 2u + i * 2u, 3, "%02x", lpData[i]);
        }
    } else {
        snprintf(encoded, sizeof(encoded), "D:00000000");
    }

    if (ini_path[0]) {
        WritePrivateProfileStringA(sec, vname, encoded, ini_path);
        WritePrivateProfileStringA(NULL, NULL, NULL, ini_path);
    }
    zres_reg_unlock();
    return ERROR_SUCCESS;
}

static ZPREG_ALIGN_STACK LONG WINAPI hk_RegDeleteValueA(HKEY hKey, LPCSTR lpValueName)
{
    zres_reg_lock();
    ZresSynRegSlot *slot = zres_lookup_syn(hKey);
    if (!slot) {
        zres_reg_unlock();
        return g_real_RegDeleteValueA ? g_real_RegDeleteValueA(hKey, lpValueName) : ERROR_FILE_NOT_FOUND;
    }
    zres_reg_migrate_legacy_ini_once();
    char sec[300] = {0}, ini_path[MAX_PATH] = {0};
    zres_reg_map_section(slot->path, sec, sizeof(sec));
    zuma_conf_resolve_write(ini_path, sizeof(ini_path));
    if (ini_path[0] && lpValueName && lpValueName[0]) {
        WritePrivateProfileStringA(sec, lpValueName, NULL, ini_path);
        WritePrivateProfileStringA(NULL, NULL, NULL, ini_path);
    }
    zres_reg_unlock();
    return ERROR_SUCCESS;
}

static ZPREG_ALIGN_STACK LONG WINAPI hk_RegCloseKey(HKEY hKey)
{
    zres_reg_lock();
    ZresSynRegSlot *slot = zres_lookup_syn(hKey);
    if (slot) {
        slot->in_use = 0;
        slot->path[0] = '\0';
        zres_reg_unlock();
        return ERROR_SUCCESS;
    }
    zres_reg_unlock();
    return g_real_RegCloseKey ? g_real_RegCloseKey(hKey) : ERROR_SUCCESS;
}

static inline int zuma_portable_reg_is_installed(void)
{
    return g_zpreg_installed;
}

static int zuma_install_portable_registry_hook(const char *tag, void (*log_fn)(const char *, ...))
{
    if (g_zpreg_installed) return 0;

    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        typedef int (__cdecl *fn_zdc_preg)(void);
        fn_zdc_preg fn = (fn_zdc_preg)GetProcAddress(hZdc, "ZDC_IsPortableRegInstalled");
        if (fn && fn()) return 0;
    }

    char *base = (char *)GetModuleHandleA(NULL);
    if (!base) return 0;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    DWORD impRVA = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!impRVA) return 0;

    HMODULE hAdv = GetModuleHandleA("advapi32.dll");
    FARPROC pOpen  = hAdv ? GetProcAddress(hAdv, "RegOpenKeyExA")    : NULL;
    FARPROC pCrea  = hAdv ? GetProcAddress(hAdv, "RegCreateKeyExA")  : NULL;
    FARPROC pQuery = hAdv ? GetProcAddress(hAdv, "RegQueryValueExA") : NULL;
    FARPROC pSet   = hAdv ? GetProcAddress(hAdv, "RegSetValueExA")   : NULL;
    FARPROC pDel   = hAdv ? GetProcAddress(hAdv, "RegDeleteValueA")  : NULL;
    FARPROC pClose = hAdv ? GetProcAddress(hAdv, "RegCloseKey")      : NULL;

    int patched = 0;
    IMAGE_IMPORT_DESCRIPTOR *imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + impRVA);
    for (; imp->Name; imp++) {
        if (stricmp(base + imp->Name, "advapi32.dll") == 0) {
            IMAGE_THUNK_DATA *iat = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
            IMAGE_THUNK_DATA *oft = imp->OriginalFirstThunk ? (IMAGE_THUNK_DATA *)(base + imp->OriginalFirstThunk) : NULL;
            for (int idx = 0; iat[idx].u1.Function; idx++) {
                const char *fname = NULL;
                if (oft && !IMAGE_SNAP_BY_ORDINAL(oft[idx].u1.Ordinal)) {
                    IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + oft[idx].u1.AddressOfData);
                    fname = (const char *)ibn->Name;
                }
                void *hook_fn = NULL;
                void **save_orig = NULL;
                if ((fname && strcmp(fname, "RegOpenKeyExA") == 0) || (pOpen && (FARPROC)iat[idx].u1.Function == pOpen)) {
                    hook_fn = (void *)hk_RegOpenKeyExA; save_orig = (void **)&g_real_RegOpenKeyExA;
                } else if ((fname && strcmp(fname, "RegCreateKeyExA") == 0) || (pCrea && (FARPROC)iat[idx].u1.Function == pCrea)) {
                    hook_fn = (void *)hk_RegCreateKeyExA; save_orig = (void **)&g_real_RegCreateKeyExA;
                } else if ((fname && strcmp(fname, "RegQueryValueExA") == 0) || (pQuery && (FARPROC)iat[idx].u1.Function == pQuery)) {
                    hook_fn = (void *)hk_RegQueryValueExA; save_orig = (void **)&g_real_RegQueryValueExA;
                } else if ((fname && strcmp(fname, "RegSetValueExA") == 0) || (pSet && (FARPROC)iat[idx].u1.Function == pSet)) {
                    hook_fn = (void *)hk_RegSetValueExA; save_orig = (void **)&g_real_RegSetValueExA;
                } else if ((fname && strcmp(fname, "RegDeleteValueA") == 0) || (pDel && (FARPROC)iat[idx].u1.Function == pDel)) {
                    hook_fn = (void *)hk_RegDeleteValueA; save_orig = (void **)&g_real_RegDeleteValueA;
                } else if ((fname && strcmp(fname, "RegCloseKey") == 0) || (pClose && (FARPROC)iat[idx].u1.Function == pClose)) {
                    hook_fn = (void *)hk_RegCloseKey; save_orig = (void **)&g_real_RegCloseKey;
                }
                if (hook_fn) {
                    DWORD old;
                    if (VirtualProtect(&iat[idx].u1.Function, sizeof(void *), PAGE_EXECUTE_READWRITE, &old)) {
                        if (save_orig && !*save_orig) *save_orig = (void *)(uintptr_t)iat[idx].u1.Function;
                        iat[idx].u1.Function = (DWORD)(uintptr_t)hook_fn;
                        VirtualProtect(&iat[idx].u1.Function, sizeof(void *), old, &old);
                        patched++;
                    }
                }
            }
        }
    }
    if (patched > 0) {
        g_zpreg_installed = 1;
        if (log_fn) {
            log_fn("[%s] Installed zero-Registry portable IAT hooks (%d ADVAPI32 slots -> properties\\zucomplexconf.ini)",
                   tag ? tag : "ZREG", patched);
        }
    }
    return patched;
}

#endif /* ZUMA_PORTABLE_REG_H */
