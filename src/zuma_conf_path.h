/* zuma_conf_path.h - Protected-Folder Aware Shared Config Path Resolver
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite (Full & Lite Edition compatible)
 *
 * Resolves <ZumaDir>\properties\zucomplexconf.ini across the patcher executable
 * and all game-loaded sidecar DLLs using pure kernel32 APIs (zero extra DLL imports),
 * transparently migrating any legacy zucomplexconf.inf -> zucomplexconf.ini.
 *
 * When a Zuma Deluxe installation resides in a protected directory without Users
 * write permissions (e.g. C:\Program Files (x86)\...) where Windows UAC File
 * Virtualization (luafv.sys) exempts .inf files from VirtualStore redirection,
 * writes transparently fall back to:
 *     %LOCALAPPDATA%\ZuCompleluxe\installs\<fnv1a64_dir>\zucomplexconf.ini
 * Reads select whichever copy exists and has the newer last-write timestamp, and
 * writable writes automatically merge newer fallback settings back into primary.
 */
#ifndef ZUMA_CONF_PATH_H
#define ZUMA_CONF_PATH_H

#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static inline void zuma_conf_strip_trailing_slashes(char *path)
{
    if (!path) return;
    size_t n = strlen(path);
    while (n > 0 && (path[n - 1] == '\\' || path[n - 1] == '/')) {
        path[--n] = '\0';
    }
}

static inline uint64_t zuma_conf_fnv1a64_dir(const char *dir)
{
    char norm[MAX_PATH * 2];
    size_t len = 0;

    if (dir && dir[0]) {
        for (size_t i = 0; dir[i] && len + 1 < sizeof(norm); ++i) {
            char c = dir[i];
            if (c == '/') c = '\\';
            else if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
            norm[len++] = c;
        }
        norm[len] = '\0';
        while (len > 0 && norm[len - 1] == '\\') {
            if (len == 3 && norm[1] == ':') break;
            norm[--len] = '\0';
        }
    } else {
        norm[0] = '\0';
        len = 0;
    }

    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= (uint64_t)(unsigned char)norm[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static inline int zuma_conf_resolve_exe_dir(char *out, size_t cap)
{
    if (!out || cap < 4) {
        if (out && cap > 0) out[0] = '\0';
        return 0;
    }
    char mod[MAX_PATH] = {0};

    /* 0. Honor Steam DRMProtectRun2 -changedir="<game_dir>" immediately (handles C:\ProgramData\...\popcapgame1.exe) */
    const char *cmd = GetCommandLineA();
    if (cmd && cmd[0]) {
        const char *needle = "-changedir=";
        const char *p = cmd;
        while (*p) {
            size_t k = 0;
            while (needle[k] && p[k]) {
                char c = p[k];
                if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
                if (c != needle[k]) break;
                ++k;
            }
            if (needle[k] == '\0') {
                p += k;
                int quoted = 0;
                if (*p == '"') {
                    quoted = 1;
                    ++p;
                }
                char cd_buf[MAX_PATH] = {0};
                size_t ci = 0;
                while (*p && ci + 1 < sizeof(cd_buf)) {
                    if (quoted ? (*p == '"') : (*p == ' ' || *p == '\t')) break;
                    cd_buf[ci++] = *p++;
                }
                cd_buf[ci] = '\0';
                while (ci > 0 && (cd_buf[ci - 1] == '\\' || cd_buf[ci - 1] == '/')) {
                    if (ci == 3 && cd_buf[1] == ':') break;
                    cd_buf[--ci] = '\0';
                }
                if (cd_buf[0] != '\0') {
                    DWORD attr = GetFileAttributesA(cd_buf);
                    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
                        snprintf(out, cap, "%s", cd_buf);
                        out[cap - 1] = '\0';
                        return 1;
                    }
                }
                break;
            }
            ++p;
        }
    }

    /* 1. Prefer an already-loaded sidecar inside <game_dir>\modules\ (immune to Steam %TEMP%\popcapgame1.exe) */
    HMODULE hMod = GetModuleHandleA("zumadllchecker.dll");
    if (!hMod) hMod = GetModuleHandleA("zumareshandler.dll");
    if (hMod != NULL) {
        DWORD mlen = GetModuleFileNameA(hMod, mod, sizeof(mod));
        if (mlen > 0 && mlen < sizeof(mod)) {
            char *sl = strrchr(mod, '\\');
            if (!sl) sl = strrchr(mod, '/');
            if (sl) {
                *sl = '\0';
                char *sl2 = strrchr(mod, '\\');
                if (!sl2) sl2 = strrchr(mod, '/');
                if (sl2 && _stricmp(sl2 + 1, "modules") == 0) {
                    *sl2 = '\0';
                }
                if (mod[0] != '\0') {
                    snprintf(out, cap, "%s", mod);
                    out[cap - 1] = '\0';
                    return 1;
                }
            }
        }
    }

    /* 2. Host executable path, skipping %TEMP%\popcapgame*.exe unless <dir>\modules or <dir>\main.pak exists */
    DWORD len = GetModuleFileNameA(NULL, mod, sizeof(mod));
    if (len > 0 && len < sizeof(mod)) {
        char *sl = strrchr(mod, '\\');
        if (!sl) sl = strrchr(mod, '/');
        if (sl) {
            const char *base_name = sl + 1;
            int skip_mod = 0;
            *sl = '\0';
            if (_strnicmp(base_name, "popcapgame", 10) == 0) {
                char probe_mod[MAX_PATH], probe_pak[MAX_PATH];
                snprintf(probe_mod, sizeof(probe_mod), "%s\\modules", mod);
                snprintf(probe_pak, sizeof(probe_pak), "%s\\main.pak", mod);
                if (GetFileAttributesA(probe_mod) == INVALID_FILE_ATTRIBUTES &&
                    GetFileAttributesA(probe_pak) == INVALID_FILE_ATTRIBUTES) {
                    skip_mod = 1;
                }
            }
            if (!skip_mod) {
                snprintf(out, cap, "%s", mod);
                out[cap - 1] = '\0';
                return 1;
            }
        }
    }

    /* 3. Working directory fallback (Steam sets lpCurrentDirectory = <game_dir>) */
    DWORD clen = GetCurrentDirectoryA((DWORD)cap, out);
    if (clen > 0 && clen < cap) {
        zuma_conf_strip_trailing_slashes(out);
        return 1;
    }
    out[0] = '\0';
    return 0;
}

static inline int zuma_get_game_dir(char *out, size_t cap)
{
    return zuma_conf_resolve_exe_dir(out, cap);
}

static inline void zuma_conf_make_primary_path(const char *zuma_dir, int ensure_dir, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (cap < 32) {
        out[0] = '\0';
        return;
    }

    if (zuma_dir && zuma_dir[0]) {
        char clean[MAX_PATH];
        snprintf(clean, sizeof(clean), "%s", zuma_dir);
        clean[sizeof(clean) - 1] = '\0';
        zuma_conf_strip_trailing_slashes(clean);

        char prop[MAX_PATH];
        snprintf(prop, sizeof(prop), "%s\\properties", clean);
        prop[sizeof(prop) - 1] = '\0';
        if (ensure_dir) {
            CreateDirectoryA(prop, NULL);
        }
        snprintf(out, cap, "%s\\zucomplexconf.ini", prop);
        out[cap - 1] = '\0';
        return;
    }

    if (ensure_dir) {
        CreateDirectoryA("properties", NULL);
    }
    snprintf(out, cap, "properties\\zucomplexconf.ini");
    out[cap - 1] = '\0';
}

static inline void zuma_conf_make_prop_dir(const char *zuma_dir, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (zuma_dir && zuma_dir[0]) {
        char clean[MAX_PATH];
        snprintf(clean, sizeof(clean), "%s", zuma_dir);
        clean[sizeof(clean) - 1] = '\0';
        zuma_conf_strip_trailing_slashes(clean);
        snprintf(out, cap, "%s\\properties", clean);
        out[cap - 1] = '\0';
    } else {
        snprintf(out, cap, "properties");
        out[cap - 1] = '\0';
    }
}

static inline int zuma_conf_make_fallback_path(const char *zuma_dir, int ensure_dir, char *out, size_t cap)
{
    if (!out || cap == 0) return 0;
    out[0] = '\0';
    if (cap < 64) return 0;

    char base[MAX_PATH] = {0};
    DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", base, sizeof(base));
    if (n == 0 || n >= sizeof(base)) {
        n = GetEnvironmentVariableA("APPDATA", base, sizeof(base));
    }
    if (n == 0 || n >= sizeof(base)) {
        n = GetEnvironmentVariableA("TEMP", base, sizeof(base));
    }
    if (n == 0 || n >= sizeof(base)) {
        return 0;
    }
    zuma_conf_strip_trailing_slashes(base);

    char eff_dir[MAX_PATH] = {0};
    if (zuma_dir && zuma_dir[0]) {
        snprintf(eff_dir, sizeof(eff_dir), "%s", zuma_dir);
        eff_dir[sizeof(eff_dir) - 1] = '\0';
    } else {
        GetCurrentDirectoryA(sizeof(eff_dir), eff_dir);
    }

    uint64_t hash = zuma_conf_fnv1a64_dir(eff_dir);
    char hex_id[20];
    snprintf(hex_id, sizeof(hex_id), "%08x%08x",
             (unsigned int)(hash >> 32), (unsigned int)(hash & 0xFFFFFFFFU));

    char d_root[MAX_PATH];
    char d_installs[MAX_PATH];
    char d_item[MAX_PATH];
    snprintf(d_root, sizeof(d_root), "%s\\ZuCompleluxe", base);
    d_root[sizeof(d_root) - 1] = '\0';
    snprintf(d_installs, sizeof(d_installs), "%s\\installs", d_root);
    d_installs[sizeof(d_installs) - 1] = '\0';
    snprintf(d_item, sizeof(d_item), "%s\\%s", d_installs, hex_id);
    d_item[sizeof(d_item) - 1] = '\0';

    if (ensure_dir) {
        CreateDirectoryA(d_root, NULL);
        CreateDirectoryA(d_installs, NULL);
        CreateDirectoryA(d_item, NULL);
    }

    snprintf(out, cap, "%s\\zucomplexconf.ini", d_item);
    out[cap - 1] = '\0';
    return 1;
}

static inline int zuma_conf_file_exists_and_mtime(const char *path, FILETIME *out_ft)
{
    if (!path || !path[0]) return 0;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &fad)) {
        return 0;
    }
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        return 0;
    }
    if (out_ft) {
        *out_ft = fad.ftLastWriteTime;
    }
    return 1;
}

static inline int zuma_conf_make_legacy_inf_sibling(const char *ini_path, char *out_inf, size_t cap)
{
    if (!ini_path || !out_inf || cap == 0) return 0;
    out_inf[0] = '\0';
    size_t len = strlen(ini_path);
    if (len < 5 || len + 1 > cap) return 0;
    const char *ext = ini_path + len - 4;
    if (ext[0] != '.' ||
        (ext[1] != 'i' && ext[1] != 'I') ||
        (ext[2] != 'n' && ext[2] != 'N') ||
        (ext[3] != 'i' && ext[3] != 'I')) {
        return 0;
    }
    memcpy(out_inf, ini_path, len);
    out_inf[len - 1] = 'f';
    out_inf[len] = '\0';
    return 1;
}

static inline void zuma_conf_migrate_legacy_inf(const char *ini_path)
{
    if (!ini_path || !ini_path[0]) return;
    if (zuma_conf_file_exists_and_mtime(ini_path, NULL)) return;
    char legacy[MAX_PATH * 2];
    if (!zuma_conf_make_legacy_inf_sibling(ini_path, legacy, sizeof(legacy))) return;
    if (!zuma_conf_file_exists_and_mtime(legacy, NULL)) return;
    if (CopyFileA(legacy, ini_path, FALSE)) {
        SetFileAttributesA(ini_path, FILE_ATTRIBUTE_NORMAL);
        WritePrivateProfileStringA(NULL, NULL, NULL, ini_path);
        DeleteFileA(legacy);
    }
}

static inline int zuma_conf_is_primary_writable(const char *primary_inf, const char *prop_dir)
{
    if (!primary_inf || !primary_inf[0]) return 0;

    DWORD attr = GetFileAttributesA(primary_inf);
    if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        HANDLE hFile = CreateFileA(primary_inf, GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE) {
            return 0;
        }
        CloseHandle(hFile);
        return 1;
    }

    if (prop_dir && prop_dir[0]) {
        CreateDirectoryA(prop_dir, NULL);
        char probe[MAX_PATH];
        /* Use .inf extension so luafv.sys (which exempts .inf from VirtualStore)
         * reflects real write access even inside legacy 32-bit processes. */
        snprintf(probe, sizeof(probe), "%s\\._zc_conf_probe_%lu.inf",
                 prop_dir, (unsigned long)GetCurrentProcessId());
        probe[sizeof(probe) - 1] = '\0';
        HANDLE hProbe = CreateFileA(probe, GENERIC_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    NULL, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
                                    NULL);
        if (hProbe == INVALID_HANDLE_VALUE) {
            return 0;
        }
        CloseHandle(hProbe);
        return 1;
    }

    return 0;
}

static inline void zuma_conf_resolve_read_for_dir(const char *zuma_dir, char *out, size_t cap)
{
    if (!out || cap < 8) {
        if (out && cap > 0) out[0] = '\0';
        return;
    }

    char primary[MAX_PATH] = {0};
    char prop_dir[MAX_PATH] = {0};
    char fallback[MAX_PATH] = {0};

    zuma_conf_make_primary_path(zuma_dir, 0, primary, sizeof(primary));
    zuma_conf_make_prop_dir(zuma_dir, prop_dir, sizeof(prop_dir));
    int has_fb_path = zuma_conf_make_fallback_path(zuma_dir, 0, fallback, sizeof(fallback));

    zuma_conf_migrate_legacy_inf(primary);
    if (has_fb_path) zuma_conf_migrate_legacy_inf(fallback);

    FILETIME ft_pri = {0, 0};
    FILETIME ft_fb = {0, 0};
    int has_pri = zuma_conf_file_exists_and_mtime(primary, &ft_pri);
    int has_fb = has_fb_path ? zuma_conf_file_exists_and_mtime(fallback, &ft_fb) : 0;

    char eff_pri[MAX_PATH];
    snprintf(eff_pri, sizeof(eff_pri), "%s", primary);
    eff_pri[sizeof(eff_pri) - 1] = '\0';
    if (!has_pri) {
        char legacy_pri[MAX_PATH];
        if (zuma_conf_make_legacy_inf_sibling(primary, legacy_pri, sizeof(legacy_pri)) &&
            zuma_conf_file_exists_and_mtime(legacy_pri, &ft_pri)) {
            has_pri = 1;
            snprintf(eff_pri, sizeof(eff_pri), "%s", legacy_pri);
            eff_pri[sizeof(eff_pri) - 1] = '\0';
        }
    }

    if (has_fb) {
        LONG cmp = has_pri ? CompareFileTime(&ft_fb, &ft_pri) : 1;
        if (!has_pri || cmp > 0 || (cmp == 0 && !zuma_conf_is_primary_writable(primary, prop_dir))) {
            snprintf(out, cap, "%s", fallback);
            out[cap - 1] = '\0';
            return;
        }
    }

    snprintf(out, cap, "%s", eff_pri);
    out[cap - 1] = '\0';
}

static inline void zuma_conf_resolve_write_for_dir(const char *zuma_dir, char *out, size_t cap)
{
    if (!out || cap < 8) {
        if (out && cap > 0) out[0] = '\0';
        return;
    }

    char primary[MAX_PATH] = {0};
    char prop_dir[MAX_PATH] = {0};
    char fallback[MAX_PATH] = {0};

    zuma_conf_make_primary_path(zuma_dir, 1, primary, sizeof(primary));
    zuma_conf_make_prop_dir(zuma_dir, prop_dir, sizeof(prop_dir));
    int has_fb_path = zuma_conf_make_fallback_path(zuma_dir, 0, fallback, sizeof(fallback));

    if (zuma_conf_is_primary_writable(primary, prop_dir)) {
        zuma_conf_migrate_legacy_inf(primary);
    }
    if (has_fb_path) {
        zuma_conf_migrate_legacy_inf(fallback);
    }

    FILETIME ft_pri = {0, 0};
    FILETIME ft_fb = {0, 0};
    int has_pri = zuma_conf_file_exists_and_mtime(primary, &ft_pri);
    int has_fb = has_fb_path ? zuma_conf_file_exists_and_mtime(fallback, &ft_fb) : 0;

    if (zuma_conf_is_primary_writable(primary, prop_dir)) {
        if (has_fb) {
            if (!has_pri || CompareFileTime(&ft_fb, &ft_pri) > 0) {
                if (CopyFileA(fallback, primary, FALSE)) {
                    SetFileAttributesA(primary, FILE_ATTRIBUTE_NORMAL);
                    WritePrivateProfileStringA(NULL, NULL, NULL, primary);
                }
            }
            DeleteFileA(fallback);
        }
        snprintf(out, cap, "%s", primary);
        out[cap - 1] = '\0';
        return;
    }

    if (zuma_conf_make_fallback_path(zuma_dir, 1, fallback, sizeof(fallback))) {
        if (!has_pri) {
            char legacy_pri[MAX_PATH];
            if (zuma_conf_make_legacy_inf_sibling(primary, legacy_pri, sizeof(legacy_pri)) &&
                zuma_conf_file_exists_and_mtime(legacy_pri, &ft_pri) &&
                (!has_fb || CompareFileTime(&ft_pri, &ft_fb) > 0)) {
                if (CopyFileA(legacy_pri, fallback, FALSE)) {
                    SetFileAttributesA(fallback, FILE_ATTRIBUTE_NORMAL);
                    WritePrivateProfileStringA(NULL, NULL, NULL, fallback);
                }
            }
        } else if (!has_fb || CompareFileTime(&ft_pri, &ft_fb) > 0) {
            if (CopyFileA(primary, fallback, FALSE)) {
                SetFileAttributesA(fallback, FILE_ATTRIBUTE_NORMAL);
                WritePrivateProfileStringA(NULL, NULL, NULL, fallback);
            }
        }
        snprintf(out, cap, "%s", fallback);
        out[cap - 1] = '\0';
        return;
    }

    snprintf(out, cap, "%s", primary);
    out[cap - 1] = '\0';
}

static inline void zuma_conf_resolve_read(char *out, size_t cap)
{
    char exe_dir[MAX_PATH] = {0};
    zuma_conf_resolve_exe_dir(exe_dir, sizeof(exe_dir));
    zuma_conf_resolve_read_for_dir(exe_dir[0] ? exe_dir : NULL, out, cap);
}

static inline void zuma_conf_resolve_write(char *out, size_t cap)
{
    char exe_dir[MAX_PATH] = {0};
    zuma_conf_resolve_exe_dir(exe_dir, sizeof(exe_dir));
    zuma_conf_resolve_write_for_dir(exe_dir[0] ? exe_dir : NULL, out, cap);
}

#endif /* ZUMA_CONF_PATH_H */
