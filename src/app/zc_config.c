#include "zc_config.h"
#include "zc_clay_ui.h"
#include "zc_menu.h"
#include "zc_update.h"
#include "../zuma_conf_path.h"
#include <shlobj.h>
#include <aclapi.h>
#ifndef ZC_BUILD_LITE
#include <wincred.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

zc_theme_pref_t g_zc_theme_pref = ZC_THEME_PREF_SYSTEM;
zc_auto_update_mode_t g_zc_auto_update_mode = ZC_AUTO_UPDATE_ASK;

bool g_zc_pref_remember_config = true;
bool g_zc_pref_auto_scroll_console = true;
bool g_zc_pref_minimize_on_launch = false;
bool g_zc_pref_auto_apply_preset = false;

zc_patch_preset_t g_zc_presets[ZC_MAX_PRESETS];
int g_zc_preset_count = 0;
int g_zc_active_preset = -1;

bool g_zc_warn_session[ZC_SAFEGUARD_COUNT] = {0};
bool g_zc_warn_perm[ZC_SAFEGUARD_COUNT] = {0};

static const char *s_safeguard_names[ZC_SAFEGUARD_COUNT] = {
    "1. Component Conflict Warning (Missing DLLs)",
    "2. Restore Original Confirmation Prompt",
    "3. Delete Saved Preset Confirmation",
    "4. 640x480 Omitted Modules Warning",
    "5. Completion Sound & Alert Beeps",
    "6. Active Game Process Warning (Patch / Restore)"
};

static const char *s_safeguard_ini_keys[ZC_SAFEGUARD_COUNT] = {
    "MuteConflictPerm",
    "MuteRestorePerm",
    "MuteDeletePresetPerm",
    "MuteLowResOmitPerm",
    "MuteSoundsPerm",
    "MuteActiveGamePerm"
};

#ifndef ZC_BUILD_LITE
#define ZC_CRED_TARGET_GITHUB          "ZuCompleluxe/GitHubSession"
#define ZC_CRED_TARGET_GITLAB          "ZuCompleluxe/GitLabSession"
#define ZC_CRED_TARGET_GITLAB_REFRESH  "ZuCompleluxe/GitLabRefresh"

static char s_gh_username[64] = {0};
static char s_gh_token[512] = {0};
static char s_gh_oauth_client_id[128] = {0};

static char s_gl_username[64] = {0};
static char s_gl_token[512] = {0};
static char s_gl_refresh_token[512] = {0};
static char s_gl_oauth_client_id[128] = {0};

static bool cred_extract_blob_utf8(const CREDENTIALA *cred, char *out_tok, size_t tok_sz) {
    if (!cred || !cred->CredentialBlob || cred->CredentialBlobSize == 0 || !out_tok || tok_sz == 0) {
        return false;
    }
    out_tok[0] = '\0';
    DWORD bsz = cred->CredentialBlobSize;
    const BYTE *b = cred->CredentialBlob;
    if (bsz >= 4 && (bsz % 2) == 0 && b[1] == 0 && b[3] == 0) {
        int wlen = (int)(bsz / 2);
        int n = WideCharToMultiByte(CP_UTF8, 0, (LPCWCH)b, wlen, out_tok, (int)(tok_sz - 1), NULL, NULL);
        if (n <= 0) return false;
        out_tok[n] = '\0';
    } else {
        size_t cpy = (bsz < tok_sz - 1) ? (size_t)bsz : (tok_sz - 1);
        memcpy(out_tok, b, cpy);
        out_tok[cpy] = '\0';
    }
    size_t len = strlen(out_tok);
    while (len > 0 && (out_tok[len - 1] == '\0' || out_tok[len - 1] == '\r' ||
                       out_tok[len - 1] == '\n' || out_tok[len - 1] == ' ' || out_tok[len - 1] == '\t')) {
        out_tok[--len] = '\0';
    }
    return (out_tok[0] != '\0');
}

static bool wincred_save_session(const char *target_name, const char *username, const char *default_user, const char *token) {
    if (!target_name || !token || !token[0]) return false;
    DWORD tok_len = (DWORD)strlen(token);
    if (tok_len > 480) tok_len = 480;
    CREDENTIALA cred;
    memset(&cred, 0, sizeof(cred));
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = (LPSTR)target_name;
    cred.CredentialBlobSize = tok_len;
    cred.CredentialBlob = (LPBYTE)token;
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    cred.UserName = (LPSTR)((username && username[0]) ? username : default_user);
    return (CredWriteA(&cred, 0) != FALSE);
}

static void wincred_load_session(
    const char *target_name, const char *ini_section, const char *default_user,
    const char *read_path, char *out_username, size_t user_sz, char *out_token, size_t tok_sz
) {
    PCREDENTIALA cred = NULL;
    if (CredReadA(target_name, CRED_TYPE_GENERIC, 0, &cred) && cred) {
        char tmp_tok[512] = {0};
        if (cred_extract_blob_utf8(cred, tmp_tok, sizeof(tmp_tok))) {
            strncpy(out_token, tmp_tok, tok_sz - 1);
            out_token[tok_sz - 1] = '\0';
            if (cred->UserName && cred->UserName[0]) {
                strncpy(out_username, cred->UserName, user_sz - 1);
                out_username[user_sz - 1] = '\0';
            } else {
                GetPrivateProfileStringA(ini_section, "Username", default_user, out_username, (DWORD)user_sz, read_path);
            }
        }
        SecureZeroMemory(tmp_tok, sizeof(tmp_tok));
        CredFree(cred);
    }
}
#endif

typedef enum {
    AppMode_Default = 0,
    AppMode_AllowDark = 1,
    AppMode_ForceDark = 2,
    AppMode_ForceLight = 3,
    AppMode_Max = 4
} PreferredAppMode;

typedef PreferredAppMode(WINAPI *pfnSetPreferredAppMode)(PreferredAppMode appMode);
typedef void(WINAPI *pfnFlushMenuThemes)(void);

static void zc_get_os_version(DWORD *out_maj, DWORD *out_min, DWORD *out_bld) {
    static LONG s_init = 0;
    static DWORD s_maj = 5, s_min = 1, s_bld = 2600;
    if (InterlockedCompareExchange(&s_init, 1, 0) == 0) {
        HMODULE hNtdll = GetModuleHandleA("ntdll.dll");
        if (hNtdll) {
            typedef struct {
                ULONG dwOSVersionInfoSize;
                ULONG dwMajorVersion;
                ULONG dwMinorVersion;
                ULONG dwBuildNumber;
                ULONG dwPlatformId;
                WCHAR szCSDVersion[128];
            } ZC_RTL_OSVERSIONINFOW;
            typedef LONG (WINAPI *pfnRtlGetVersion)(ZC_RTL_OSVERSIONINFOW *);
            pfnRtlGetVersion pRtlGetVersion = (pfnRtlGetVersion)(void*)GetProcAddress(hNtdll, "RtlGetVersion");
            if (pRtlGetVersion) {
                ZC_RTL_OSVERSIONINFOW vi;
                memset(&vi, 0, sizeof(vi));
                vi.dwOSVersionInfoSize = sizeof(vi);
                if (pRtlGetVersion(&vi) == 0) {
                    s_maj = vi.dwMajorVersion;
                    s_min = vi.dwMinorVersion;
                    s_bld = vi.dwBuildNumber;
                }
            }
        }
        InterlockedExchange(&s_init, 2);
    } else {
        while (s_init == 1) Sleep(0);
    }
    if (out_maj) *out_maj = s_maj;
    if (out_min) *out_min = s_min;
    if (out_bld) *out_bld = s_bld;
}

bool zc_is_win10_dark_mode_supported(void) {
    DWORD maj = 0, min = 0, bld = 0;
    zc_get_os_version(&maj, &min, &bld);
    (void)min;
    return (maj > 10 || (maj == 10 && bld >= 18362));
}

bool zc_is_win11_or_later(void) {
    DWORD maj = 0, min = 0, bld = 0;
    zc_get_os_version(&maj, &min, &bld);
    (void)min;
    return (maj > 10 || (maj == 10 && bld >= 22000));
}

bool zc_is_winxp_or_older(void) {
    DWORD maj = 0, min = 0, bld = 0;
    zc_get_os_version(&maj, &min, &bld);
    (void)min;
    (void)bld;
    return (maj < 6);
}

HRESULT zc_dwm_set_window_attribute(HWND hwnd, DWORD attr, LPCVOID val, DWORD cb) {
    typedef HRESULT (WINAPI *pfnDwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
    static LONG s_loaded = 0;
    static pfnDwmSetWindowAttribute pFn = NULL;
    if (InterlockedCompareExchange(&s_loaded, 1, 0) == 0) {
        HMODULE hDwm = GetModuleHandleA("dwmapi.dll");
        if (!hDwm) hDwm = LoadLibraryA("dwmapi.dll");
        if (hDwm) {
            pFn = (pfnDwmSetWindowAttribute)(void*)GetProcAddress(hDwm, "DwmSetWindowAttribute");
        }
        InterlockedExchange(&s_loaded, 2);
    } else {
        while (s_loaded == 1) Sleep(0);
    }
    if (!pFn) return E_NOTIMPL;
    return pFn(hwnd, attr, val, cb);
}

HRESULT zc_uxtheme_set_window_theme(HWND hwnd, LPCWSTR subapp, LPCWSTR subid) {
    typedef HRESULT (WINAPI *pfnSetWindowTheme)(HWND, LPCWSTR, LPCWSTR);
    static LONG s_loaded = 0;
    static pfnSetWindowTheme pFn = NULL;
    if (InterlockedCompareExchange(&s_loaded, 1, 0) == 0) {
        HMODULE hUx = GetModuleHandleA("uxtheme.dll");
        if (!hUx) hUx = LoadLibraryA("uxtheme.dll");
        if (hUx) {
            pFn = (pfnSetWindowTheme)(void*)GetProcAddress(hUx, "SetWindowTheme");
        }
        InterlockedExchange(&s_loaded, 2);
    } else {
        while (s_loaded == 1) Sleep(0);
    }
    if (!pFn) return E_NOTIMPL;
    return pFn(hwnd, subapp, subid);
}

bool is_system_dark_mode(void) {
    if (!zc_is_win10_dark_mode_supported()) return false;
    HKEY hKey;
    DWORD value = 1;
    DWORD size = sizeof(value);
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        RegQueryValueExA(hKey, "AppsUseLightTheme", NULL, NULL, (LPBYTE)&value, &size);
        RegCloseKey(hKey);
    }
    return (value == 0);
}

void update_window_theme_attributes(HWND hwnd, bool is_dark) {
    if (!hwnd || !IsWindow(hwnd)) return;
    zc_apply_menu_bar_theme(hwnd);
    if (!zc_is_win10_dark_mode_supported()) return;
    static bool s_updating_attr = false;
    if (s_updating_attr) return;
    s_updating_attr = true;

    BOOL dwm_dark = is_dark ? TRUE : FALSE;
    zc_dwm_set_window_attribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dwm_dark, sizeof(dwm_dark));
    zc_dwm_set_window_attribute(hwnd, 19 /* DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1 */, &dwm_dark, sizeof(dwm_dark));

    /* Small clean rounded corners and borders (Windows 11+) */
    if (zc_is_win11_or_later()) {
        COLORREF border_col = is_dark ? RGB(55, 65, 82) : RGB(180, 190, 205);
        zc_dwm_set_window_attribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &border_col, sizeof(border_col));
        DWORD corner_pref = 3; /* DWMWCP_ROUNDSMALL */
        zc_dwm_set_window_attribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner_pref, sizeof(corner_pref));
    }

    HMODULE hUxTheme = GetModuleHandleA("uxtheme.dll");
    if (!hUxTheme) hUxTheme = LoadLibraryA("uxtheme.dll");
    if (hUxTheme) {
        typedef BOOL (WINAPI *pfnAllowDarkModeForWindow)(HWND, BOOL);
        pfnAllowDarkModeForWindow pAllowDarkModeForWindow = (pfnAllowDarkModeForWindow)(void*)GetProcAddress(hUxTheme, MAKEINTRESOURCEA(133));
        if (pAllowDarkModeForWindow) {
            pAllowDarkModeForWindow(hwnd, dwm_dark);
        }

        pfnSetPreferredAppMode pSetPreferredAppMode = (pfnSetPreferredAppMode)(void*)GetProcAddress(hUxTheme, MAKEINTRESOURCEA(135));
        pfnFlushMenuThemes pFlushMenuThemes = (pfnFlushMenuThemes)(void*)GetProcAddress(hUxTheme, MAKEINTRESOURCEA(136));
        if (pSetPreferredAppMode) {
            pSetPreferredAppMode(is_dark ? AppMode_ForceDark : AppMode_ForceLight);
        }
        if (pFlushMenuThemes) {
            pFlushMenuThemes();
        }
    }

    DrawMenuBar(hwnd);
    s_updating_attr = false;
}

void apply_control_dark_mode(HWND hwnd_ctrl, bool is_dark) {
    if (!hwnd_ctrl || !IsWindow(hwnd_ctrl)) return;
    if (!zc_is_win10_dark_mode_supported()) {
        zc_uxtheme_set_window_theme(hwnd_ctrl, L"Explorer", NULL);
        return;
    }
    BOOL dwm_dark = is_dark ? TRUE : FALSE;
    zc_dwm_set_window_attribute(hwnd_ctrl, 20, &dwm_dark, sizeof(dwm_dark));
    zc_dwm_set_window_attribute(hwnd_ctrl, 19, &dwm_dark, sizeof(dwm_dark));

    HMODULE hUxTheme = GetModuleHandleA("uxtheme.dll");
    if (!hUxTheme) hUxTheme = LoadLibraryA("uxtheme.dll");
    if (hUxTheme) {
        typedef BOOL (WINAPI *pfnAllowDarkModeForWindow)(HWND, BOOL);
        pfnAllowDarkModeForWindow pAllowDarkModeForWindow = (pfnAllowDarkModeForWindow)(void*)GetProcAddress(hUxTheme, MAKEINTRESOURCEA(133));
        if (pAllowDarkModeForWindow) {
            pAllowDarkModeForWindow(hwnd_ctrl, dwm_dark);
        }
    }
    zc_uxtheme_set_window_theme(hwnd_ctrl, is_dark ? L"DarkMode_Explorer" : L"Explorer", NULL);
}

/* ========================================================================= */
/* Path Resolution: properties/zucomplexconf.ini + Legacy Migration          */
/* ========================================================================= */
static void get_legacy_config_ini_path(bool is_lite, char *out_path, size_t sz) {
    char appdata[MAX_PATH];
    const char *folder_name = is_lite ? "ZuCompleluxe-lite" : "ZuCompleluxe";
    if (SUCCEEDED(SHGetFolderPathA(NULL, CSIDL_APPDATA, NULL, 0, appdata))) {
        snprintf(out_path, sz, "%s\\%s\\config.ini", appdata, folder_name);
    } else {
        out_path[0] = '\0';
    }
}

static bool test_file_writable(const char *file_path) {
    if (!file_path || !file_path[0]) return false;
    HANDLE hFile = CreateFileA(
        file_path, GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL
    );
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }
    CloseHandle(hFile);
    return true;
}

static bool test_dir_writable(const char *dir_path) {
    CreateDirectoryA(dir_path, NULL);
    DWORD attr = GetFileAttributesA(dir_path);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        return false;
    }
    char probe_path[MAX_PATH];
    snprintf(probe_path, sizeof(probe_path), "%s\\._zc_write_probe.tmp", dir_path);
    HANDLE hProbe = CreateFileA(
        probe_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL
    );
    if (hProbe == INVALID_HANDLE_VALUE) {
        return false;
    }
    CloseHandle(hProbe);
    return true;
}

void zc_config_get_file_path(bool is_lite, char *out_path, size_t sz) {
    if (!out_path || sz == 0) return;

    char exe_dir[MAX_PATH] = {0};
    if (GetModuleFileNameA(NULL, exe_dir, sizeof(exe_dir)) > 0) {
        char *slash = strrchr(exe_dir, '\\');
        if (slash) *slash = '\0';
        char prop_dir[MAX_PATH];
        snprintf(prop_dir, sizeof(prop_dir), "%s\\properties", exe_dir);

        char inf_candidate[MAX_PATH];
        snprintf(inf_candidate, sizeof(inf_candidate), "%s\\zucomplexconf.ini", prop_dir);

        if (GetFileAttributesA(inf_candidate) == INVALID_FILE_ATTRIBUTES) {
            char legacy_inf[MAX_PATH];
            snprintf(legacy_inf, sizeof(legacy_inf), "%s\\zucomplexconf.inf", prop_dir);
            if (GetFileAttributesA(legacy_inf) != INVALID_FILE_ATTRIBUTES &&
                (test_dir_writable(prop_dir) || test_file_writable(legacy_inf))) {
                if (CopyFileA(legacy_inf, inf_candidate, FALSE)) {
                    SetFileAttributesA(inf_candidate, FILE_ATTRIBUTE_NORMAL);
                    WritePrivateProfileStringA(NULL, NULL, NULL, inf_candidate);
                    DeleteFileA(legacy_inf);
                }
            }
        }

        /* Use <exe_dir>\properties\zucomplexconf.ini only if writable by current token */
        if (GetFileAttributesA(inf_candidate) != INVALID_FILE_ATTRIBUTES) {
            if (test_file_writable(inf_candidate)) {
                strncpy(out_path, inf_candidate, sz - 1);
                out_path[sz - 1] = '\0';
                return;
            }
        } else if (test_dir_writable(prop_dir)) {
            strncpy(out_path, inf_candidate, sz - 1);
            out_path[sz - 1] = '\0';
            return;
        }
    }

    /* Read-only install fallback: %APPDATA%\ZuCompleluxe[-lite]\properties\zucomplexconf.ini */
    char appdata[MAX_PATH] = {0};
    const char *folder_name = is_lite ? "ZuCompleluxe-lite" : "ZuCompleluxe";
    if (SUCCEEDED(SHGetFolderPathA(NULL, CSIDL_APPDATA, NULL, 0, appdata))) {
        char app_sub[MAX_PATH], prop_sub[MAX_PATH];
        snprintf(app_sub, sizeof(app_sub), "%s\\%s", appdata, folder_name);
        CreateDirectoryA(app_sub, NULL);
        snprintf(prop_sub, sizeof(prop_sub), "%s\\properties", app_sub);
        CreateDirectoryA(prop_sub, NULL);
        snprintf(out_path, sz, "%s\\zucomplexconf.ini", prop_sub);
        zuma_conf_migrate_legacy_inf(out_path);
    } else {
        snprintf(out_path, sz, "properties\\zucomplexconf.ini");
    }
}

/* ========================================================================= */
/* Component Mask Helpers                                                    */
/* ========================================================================= */
static void encode_comp_mask(const bool comp[ZC_COMP_COUNT], char out_mask[ZC_COMP_COUNT + 1]) {
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        out_mask[i] = comp[i] ? '1' : '0';
    }
    out_mask[ZC_COMP_COUNT] = '\0';
}

static bool decode_comp_mask(const char *mask, bool comp[ZC_COMP_COUNT]) {
    if (!mask) return false;
    size_t len = strlen(mask);
    if (len < 124 || len > ZC_COMP_COUNT) return false;
    for (size_t i = 0; i < len; ++i) {
        if (mask[i] != '0' && mask[i] != '1') return false;
    }
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        comp[i] = (i < (int)len) ? (mask[i] == '1') : true;
    }
    return true;
}

static const struct {
    int         comp_idx;
    const char *dll_name;
} k_zc_sidecar_inf_map[] = {
    {   1, "zumaextracolor.dll"  },
    {   2, "zumaextracurve.dll"  },
    {   3, "zumapriority.dll"    },
    {   4, "zumacustommap.dll"   },
    {   5, "zumacplxcredit.dll"  },
    {   6, "zumatestingkit.dll"  },
    {   7, "zumadisplay.dll"     },
    {   8, "zumareshandler.dll"  },
    {   9, "zumapathattr.dll"    },
    {  10, "zumawebploader.dll"  },
    {  11, "zumawebpplayer.dll"  },
    { 130, "zumaoverlay.dll"     },
    { 131, "zumablends.dll"      },
    { 133, "zumatransition.dll"  },
    { 135, "zumaextraoption.dll" },
    { 136, "zumacolorblind.dll"  },
    { 140, "zumaerrorreport.dll" },
    { 141, "zumaextraskin.dll"   },
    { 142, "zumacustompath.dll"  },
    { 143, "zumacolorramp.dll"   }
};

static void read_sidecars_section(const char *inf_path, bool comp[ZC_COMP_COUNT]) {
    if (!inf_path || !inf_path[0] || !comp) return;
    if (GetFileAttributesA(inf_path) == INVALID_FILE_ATTRIBUTES) return;
    bool changed = false;
    for (size_t i = 0; i < sizeof(k_zc_sidecar_inf_map) / sizeof(k_zc_sidecar_inf_map[0]); ++i) {
        int idx = k_zc_sidecar_inf_map[i].comp_idx;
        if (idx < 0 || idx >= ZC_COMP_COUNT) continue;
        int val = (int)GetPrivateProfileIntA("Sidecars", k_zc_sidecar_inf_map[i].dll_name, -1, inf_path);
        if (val == -1 && idx == 136) {
            val = (int)GetPrivateProfileIntA("Sidecars", "zumablindcolor.dll", -1, inf_path);
        } else if (val == -1 && idx == 2) {
            val = (int)GetPrivateProfileIntA("Sidecars", "zumaextrapath.dll", -1, inf_path);
        }
        if (val == 0 || val == 1) {
            comp[idx] = (val != 0);
            changed = true;
        }
    }
    if (changed) {
        /* Sync critical child assets to match parent sidecar checkbox state */
        for (int c = 0; c < ZC_COMP_COUNT; ++c) {
            int p = g_comp_metas[c].parent_dep;
            if (p >= 0 && p < ZC_COMP_COUNT) {
                comp[c] = comp[p];
            }
        }
    }
}

static void write_sidecars_section(const char *inf_path, const bool comp[ZC_COMP_COUNT]) {
    if (!inf_path || !inf_path[0] || !comp) return;
    for (size_t i = 0; i < sizeof(k_zc_sidecar_inf_map) / sizeof(k_zc_sidecar_inf_map[0]); ++i) {
        int idx = k_zc_sidecar_inf_map[i].comp_idx;
        if (idx < 0 || idx >= ZC_COMP_COUNT) continue;
        WritePrivateProfileStringA("Sidecars", k_zc_sidecar_inf_map[i].dll_name,
                                   comp[idx] ? "1" : "0", inf_path);
    }
    /* Migrate away from legacy typo/renamed keys when saving */
    WritePrivateProfileStringA("Sidecars", "zumablindcolor.dll", NULL, inf_path);
    WritePrivateProfileStringA("Sidecars", "zumaextrapath.dll", NULL, inf_path);
}

static bool zc_grant_users_write_acl(const char *file_path) {
    if (!file_path || !file_path[0]) return false;
    if (GetFileAttributesA(file_path) == INVALID_FILE_ATTRIBUTES) return false;

    SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
    PSID pUsersSid = NULL;
    if (!AllocateAndInitializeSid(&nt_auth, 2,
                                  SECURITY_BUILTIN_DOMAIN_RID,
                                  DOMAIN_ALIAS_RID_USERS,
                                  0, 0, 0, 0, 0, 0, &pUsersSid)) {
        return false;
    }

    PACL pOldDacl = NULL;
    PSECURITY_DESCRIPTOR pSD = NULL;
    DWORD res = GetNamedSecurityInfoA((LPSTR)file_path, SE_FILE_OBJECT,
                                      DACL_SECURITY_INFORMATION,
                                      NULL, NULL, &pOldDacl, NULL, &pSD);
    if (res != ERROR_SUCCESS) {
        FreeSid(pUsersSid);
        return false;
    }

    EXPLICIT_ACCESSA ea;
    memset(&ea, 0, sizeof(ea));
    ea.grfAccessPermissions = FILE_GENERIC_READ | FILE_GENERIC_WRITE;
    ea.grfAccessMode = GRANT_ACCESS;
    ea.grfInheritance = NO_INHERITANCE;
    ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    ea.Trustee.TrusteeType = TRUSTEE_IS_ALIAS;
    ea.Trustee.ptstrName = (LPSTR)pUsersSid;

    PACL pNewDacl = NULL;
    res = SetEntriesInAclA(1, &ea, pOldDacl, &pNewDacl);
    if (res == ERROR_SUCCESS && pNewDacl) {
        res = SetNamedSecurityInfoA((LPSTR)file_path, SE_FILE_OBJECT,
                                    DACL_SECURITY_INFORMATION,
                                    NULL, NULL, pNewDacl, NULL);
        LocalFree(pNewDacl);
    }
    if (pSD) LocalFree(pSD);
    FreeSid(pUsersSid);
    return (res == ERROR_SUCCESS);
}

static void zc_modal_close_and_restore_owner(HWND hwnd_dlg) {
    HWND owner = (hwnd_dlg && IsWindow(hwnd_dlg)) ? GetWindow(hwnd_dlg, GW_OWNER) : NULL;
    if (owner && IsWindow(owner)) {
        if (!IsWindowEnabled(owner)) {
            EnableWindow(owner, TRUE);
        }
        SetForegroundWindow(owner);
        SetActiveWindow(owner);
    }
    if (hwnd_dlg && IsWindow(hwnd_dlg)) {
        DestroyWindow(hwnd_dlg);
    }
}

void zc_config_pull_sidecars_from_dir(const char *zuma_dir) {
    char target_inf[MAX_PATH] = {0};
    zuma_conf_resolve_read_for_dir(zuma_dir, target_inf, sizeof(target_inf));
    if (target_inf[0] && GetFileAttributesA(target_inf) != INVALID_FILE_ATTRIBUTES) {
        read_sidecars_section(target_inf, g_ui_state.comp_checked);
        if (!g_ui_state.full_game_mode) {
            memcpy(g_ui_state.patch_only_comp_checked, g_ui_state.comp_checked, sizeof(g_ui_state.comp_checked));
        }
    }
}

void zc_config_push_sidecars_to_dir(const char *zuma_dir, const bool *comp_checked) {
    if (!zuma_dir || !zuma_dir[0] || !comp_checked) return;
    char target_inf[MAX_PATH] = {0};
    zuma_conf_resolve_write_for_dir(zuma_dir, target_inf, sizeof(target_inf));
    if (!target_inf[0]) return;
    write_sidecars_section(target_inf, comp_checked);
    WritePrivateProfileStringA(NULL, NULL, NULL, target_inf);

    char primary_inf[MAX_PATH] = {0};
    zuma_conf_make_primary_path(zuma_dir, 0, primary_inf, sizeof(primary_inf));
    if (primary_inf[0] && _stricmp(target_inf, primary_inf) == 0) {
        zc_grant_users_write_acl(primary_inf);
    }
}

/* ========================================================================= */
/* Load & Save Configuration (properties/zucomplexconf.ini)                  */
/* ========================================================================= */
void load_zc_config(bool is_lite) {
    char inf_path[MAX_PATH] = {0};
    zc_config_get_file_path(is_lite, inf_path, sizeof(inf_path));

    /* If properties/zucomplexconf.ini does not exist yet, check legacy .inf then AppData config.ini */
    char read_path[MAX_PATH] = {0};
    if (GetFileAttributesA(inf_path) != INVALID_FILE_ATTRIBUTES) {
        strncpy(read_path, inf_path, sizeof(read_path) - 1);
    } else {
        char sibling_inf[MAX_PATH] = {0};
        if (zuma_conf_make_legacy_inf_sibling(inf_path, sibling_inf, sizeof(sibling_inf)) &&
            GetFileAttributesA(sibling_inf) != INVALID_FILE_ATTRIBUTES) {
            strncpy(read_path, sibling_inf, sizeof(read_path) - 1);
        } else {
            char legacy_path[MAX_PATH] = {0};
            get_legacy_config_ini_path(is_lite, legacy_path, sizeof(legacy_path));
            if (legacy_path[0] && GetFileAttributesA(legacy_path) != INVALID_FILE_ATTRIBUTES) {
                strncpy(read_path, legacy_path, sizeof(read_path) - 1);
            } else {
                strncpy(read_path, inf_path, sizeof(read_path) - 1);
            }
        }
    }

    char theme_buf[32] = {0};
    GetPrivateProfileStringA("Preferences", "Theme", "system", theme_buf, sizeof(theme_buf), read_path);
    if (_stricmp(theme_buf, "dark") == 0) {
        g_zc_theme_pref = ZC_THEME_PREF_DARK;
    } else if (_stricmp(theme_buf, "light") == 0) {
        g_zc_theme_pref = ZC_THEME_PREF_LIGHT;
    } else {
        g_zc_theme_pref = ZC_THEME_PREF_SYSTEM;
    }

    int upd_mode = (int)GetPrivateProfileIntA("Preferences", "AutoUpdateMode", (int)ZC_AUTO_UPDATE_ASK, read_path);
    if (upd_mode < 0 || upd_mode > 2) upd_mode = (int)ZC_AUTO_UPDATE_ASK;
    g_zc_auto_update_mode = (zc_auto_update_mode_t)upd_mode;

    g_zc_pref_remember_config = (GetPrivateProfileIntA("Preferences", "RememberConfig", 1, read_path) != 0);
    g_zc_pref_auto_scroll_console = (GetPrivateProfileIntA("Preferences", "AutoScrollConsole", 1, read_path) != 0);
    g_zc_pref_minimize_on_launch = (GetPrivateProfileIntA("Preferences", "MinimizeOnLaunch", 0, read_path) != 0);
    g_zc_pref_auto_apply_preset = (GetPrivateProfileIntA("Preferences", "AutoApplyPreset", 0, read_path) != 0);

    g_zc_active_preset = (int)GetPrivateProfileIntA("Preferences", "ActivePreset", -1, read_path);

    char last_dir[MAX_PATH] = {0};
    GetPrivateProfileStringA("Zuma", "RootDir", "", last_dir, sizeof(last_dir), read_path);
    if (last_dir[0] && GetFileAttributesA(last_dir) != INVALID_FILE_ATTRIBUTES) {
        strncpy(g_ui_state.zuma_dir, last_dir, sizeof(g_ui_state.zuma_dir) - 1);
    }

    g_ui_state.full_game_mode = (GetPrivateProfileIntA("Zuma", "FullGameMode", 0, read_path) != 0);

    int saved_w = (int)GetPrivateProfileIntA("Zuma", "Width", 0, read_path);
    int saved_h = (int)GetPrivateProfileIntA("Zuma", "Height", 0, read_path);
    if (saved_w >= 480 && saved_h >= 320) {
        g_ui_state.custom_w = saved_w;
        g_ui_state.custom_h = saved_h;
        if (saved_w == 640 && saved_h == 480) g_ui_state.res_preset = ZC_RES_PRESET_640x480;
        else if (saved_w == 1200 && saved_h == 675) g_ui_state.res_preset = ZC_RES_PRESET_1200x675;
        else g_ui_state.res_preset = ZC_RES_PRESET_CUSTOM;
    }

    g_ui_state.official_spheres = (GetPrivateProfileIntA("Zuma", "OfficialSpheres", 1, read_path) != 0);

    char comp_mask[ZC_COMP_COUNT + 8] = {0};
    GetPrivateProfileStringA("Zuma", "CompMask", "", comp_mask, sizeof(comp_mask), read_path);
    decode_comp_mask(comp_mask, g_ui_state.comp_checked);
    read_sidecars_section(read_path, g_ui_state.comp_checked);
    if (g_ui_state.zuma_dir[0]) {
        zc_config_pull_sidecars_from_dir(g_ui_state.zuma_dir);
    }

    /* Load independently persisted Patch-Only settings so toggling to Full-Game and back never discards them */
    int po_w = (int)GetPrivateProfileIntA("PatchOnly", "Width", 0, read_path);
    int po_h = (int)GetPrivateProfileIntA("PatchOnly", "Height", 0, read_path);
    if (po_w >= 480 && po_h >= 320) {
        g_ui_state.patch_only_w = po_w;
        g_ui_state.patch_only_h = po_h;
        if (po_w == 640 && po_h == 480) g_ui_state.patch_only_res_preset = ZC_RES_PRESET_640x480;
        else if (po_w == 1200 && po_h == 675) g_ui_state.patch_only_res_preset = ZC_RES_PRESET_1200x675;
        else g_ui_state.patch_only_res_preset = ZC_RES_PRESET_CUSTOM;
        g_ui_state.patch_only_official_spheres = (GetPrivateProfileIntA("PatchOnly", "OfficialSpheres", 1, read_path) != 0);
        char po_mask[ZC_COMP_COUNT + 8] = {0};
        GetPrivateProfileStringA("PatchOnly", "CompMask", "", po_mask, sizeof(po_mask), read_path);
        for (int k = 0; k < ZC_COMP_COUNT; ++k) g_ui_state.patch_only_comp_checked[k] = true;
        decode_comp_mask(po_mask, g_ui_state.patch_only_comp_checked);
    } else if (!g_ui_state.full_game_mode) {
        g_ui_state.patch_only_w = g_ui_state.custom_w;
        g_ui_state.patch_only_h = g_ui_state.custom_h;
        g_ui_state.patch_only_res_preset = g_ui_state.res_preset;
        g_ui_state.patch_only_official_spheres = g_ui_state.official_spheres;
        memcpy(g_ui_state.patch_only_comp_checked, g_ui_state.comp_checked, sizeof(g_ui_state.comp_checked));
    }

#ifndef ZC_BUILD_LITE
    /* Load GitHub & GitLab sessions cleanly from Windows Credential Manager (Full Edition) */
    SecureZeroMemory(s_gh_username, sizeof(s_gh_username));
    SecureZeroMemory(s_gh_token, sizeof(s_gh_token));
    SecureZeroMemory(s_gl_username, sizeof(s_gl_username));
    SecureZeroMemory(s_gl_token, sizeof(s_gl_token));
    SecureZeroMemory(s_gl_refresh_token, sizeof(s_gl_refresh_token));
    SecureZeroMemory(s_gl_oauth_client_id, sizeof(s_gl_oauth_client_id));
    GetPrivateProfileStringA("GitHubAuth", "OAuthClientId", "", s_gh_oauth_client_id, sizeof(s_gh_oauth_client_id), read_path);
    GetPrivateProfileStringA("GitLabAuth", "OAuthClientId", "", s_gl_oauth_client_id, sizeof(s_gl_oauth_client_id), read_path);
    if (!is_lite) {
        wincred_load_session(ZC_CRED_TARGET_GITHUB, "GitHubAuth", "github-user", read_path,
                             s_gh_username, sizeof(s_gh_username), s_gh_token, sizeof(s_gh_token));
        wincred_load_session(ZC_CRED_TARGET_GITLAB, "GitLabAuth", "gitlab-user", read_path,
                             s_gl_username, sizeof(s_gl_username), s_gl_token, sizeof(s_gl_token));
        char dummy_gl_user[64] = {0};
        wincred_load_session(ZC_CRED_TARGET_GITLAB_REFRESH, "GitLabAuth", "gitlab-user", read_path,
                             dummy_gl_user, sizeof(dummy_gl_user), s_gl_refresh_token, sizeof(s_gl_refresh_token));
        SecureZeroMemory(dummy_gl_user, sizeof(dummy_gl_user));
    }
#endif

    /* Load Saved Patch Presets */
    int pcount = (int)GetPrivateProfileIntA("Presets", "Count", 0, read_path);
    if (pcount < 0) pcount = 0;
    if (pcount > ZC_MAX_PRESETS) pcount = ZC_MAX_PRESETS;
    g_zc_preset_count = 0;
    for (int i = 0; i < pcount; ++i) {
        char sec[32];
        snprintf(sec, sizeof(sec), "Preset_%d", i);
        zc_patch_preset_t pr;
        memset(&pr, 0, sizeof(pr));
        GetPrivateProfileStringA(sec, "Name", "", pr.name, sizeof(pr.name), read_path);
        if (!pr.name[0]) continue;

        pr.full_game_mode = (GetPrivateProfileIntA(sec, "FullGameMode", 0, read_path) != 0);
        pr.custom_w = (int)GetPrivateProfileIntA(sec, "Width", 1200, read_path);
        pr.custom_h = (int)GetPrivateProfileIntA(sec, "Height", 675, read_path);
        if (pr.custom_w < 480) pr.custom_w = 640;
        if (pr.custom_h < 320) pr.custom_h = 480;
        int rp = (int)GetPrivateProfileIntA(sec, "ResPreset", -1, read_path);
        if (rp >= 0 && rp <= 2) {
            pr.res_preset = (zc_res_preset_t)rp;
        } else if (pr.custom_w == 640 && pr.custom_h == 480) {
            pr.res_preset = ZC_RES_PRESET_640x480;
        } else if (pr.custom_w == 1200 && pr.custom_h == 675) {
            pr.res_preset = ZC_RES_PRESET_1200x675;
        } else {
            pr.res_preset = ZC_RES_PRESET_CUSTOM;
        }
        pr.official_spheres = (GetPrivateProfileIntA(sec, "OfficialSpheres", 1, read_path) != 0);
        for (int k = 0; k < ZC_COMP_COUNT; ++k) pr.comp_checked[k] = true;
        char pmask[ZC_COMP_COUNT + 8] = {0};
        GetPrivateProfileStringA(sec, "CompMask", "", pmask, sizeof(pmask), read_path);
        decode_comp_mask(pmask, pr.comp_checked);

        g_zc_presets[g_zc_preset_count++] = pr;
    }

    if (g_zc_active_preset < -1 || g_zc_active_preset >= g_zc_preset_count) {
        g_zc_active_preset = -1;
    }

    /* Load Notifications & Safeguards (Full & Lite) */
    for (int i = 0; i < ZC_SAFEGUARD_COUNT; ++i) {
        g_zc_warn_perm[i] = (GetPrivateProfileIntA("Safeguards", s_safeguard_ini_keys[i], 0, read_path) != 0);
        g_zc_warn_session[i] = g_zc_warn_perm[i];
    }
}

void save_zc_config(bool is_lite) {
    char inf_path[MAX_PATH] = {0};
    zc_config_get_file_path(is_lite, inf_path, sizeof(inf_path));

    const char *pref_str = "system";
    if (g_zc_theme_pref == ZC_THEME_PREF_DARK) pref_str = "dark";
    else if (g_zc_theme_pref == ZC_THEME_PREF_LIGHT) pref_str = "light";

    char num_buf[32];
    WritePrivateProfileStringA("Preferences", "Theme", pref_str, inf_path);

    snprintf(num_buf, sizeof(num_buf), "%d", (int)g_zc_auto_update_mode);
    WritePrivateProfileStringA("Preferences", "AutoUpdateMode", num_buf, inf_path);

    WritePrivateProfileStringA("Preferences", "RememberConfig", g_zc_pref_remember_config ? "1" : "0", inf_path);
    WritePrivateProfileStringA("Preferences", "AutoScrollConsole", g_zc_pref_auto_scroll_console ? "1" : "0", inf_path);
    WritePrivateProfileStringA("Preferences", "MinimizeOnLaunch", g_zc_pref_minimize_on_launch ? "1" : "0", inf_path);
    WritePrivateProfileStringA("Preferences", "AutoApplyPreset", g_zc_pref_auto_apply_preset ? "1" : "0", inf_path);

    snprintf(num_buf, sizeof(num_buf), "%d", g_zc_active_preset);
    WritePrivateProfileStringA("Preferences", "ActivePreset", num_buf, inf_path);

    if (g_ui_state.zuma_dir[0]) {
        WritePrivateProfileStringA("Zuma", "RootDir", g_ui_state.zuma_dir, inf_path);
    }
    WritePrivateProfileStringA("Zuma", "FullGameMode", g_ui_state.full_game_mode ? "1" : "0", inf_path);
    snprintf(num_buf, sizeof(num_buf), "%d", g_ui_state.custom_w);
    WritePrivateProfileStringA("Zuma", "Width", num_buf, inf_path);
    snprintf(num_buf, sizeof(num_buf), "%d", g_ui_state.custom_h);
    WritePrivateProfileStringA("Zuma", "Height", num_buf, inf_path);
    WritePrivateProfileStringA("Zuma", "OfficialSpheres", g_ui_state.official_spheres ? "1" : "0", inf_path);

    if (!g_ui_state.full_game_mode) {
        g_ui_state.patch_only_w = (g_ui_state.custom_w >= 480) ? g_ui_state.custom_w : 640;
        g_ui_state.patch_only_h = (g_ui_state.custom_h >= 320) ? g_ui_state.custom_h : 480;
        g_ui_state.patch_only_res_preset = g_ui_state.res_preset;
        g_ui_state.patch_only_official_spheres = g_ui_state.official_spheres;
        memcpy(g_ui_state.patch_only_comp_checked, g_ui_state.comp_checked, sizeof(g_ui_state.comp_checked));
    }

    char comp_mask[ZC_COMP_COUNT + 1];
    encode_comp_mask(g_ui_state.comp_checked, comp_mask);
    WritePrivateProfileStringA("Zuma", "CompMask", comp_mask, inf_path);
    write_sidecars_section(inf_path, g_ui_state.comp_checked);
    if (g_ui_state.is_valid_dir && g_ui_state.zuma_dir[0]) {
        char target_inf[MAX_PATH] = {0};
        char primary_inf[MAX_PATH] = {0};
        zuma_conf_resolve_write_for_dir(g_ui_state.zuma_dir, target_inf, sizeof(target_inf));
        zuma_conf_make_primary_path(g_ui_state.zuma_dir, 0, primary_inf, sizeof(primary_inf));
        if (target_inf[0] && _stricmp(target_inf, inf_path) != 0) {
            write_sidecars_section(target_inf, g_ui_state.comp_checked);
            WritePrivateProfileStringA(NULL, NULL, NULL, target_inf);
            if (primary_inf[0] && _stricmp(target_inf, primary_inf) == 0) {
                zc_grant_users_write_acl(primary_inf);
            }
        }
    }

    snprintf(num_buf, sizeof(num_buf), "%d", (g_ui_state.patch_only_w >= 480) ? g_ui_state.patch_only_w : 640);
    WritePrivateProfileStringA("PatchOnly", "Width", num_buf, inf_path);
    snprintf(num_buf, sizeof(num_buf), "%d", (g_ui_state.patch_only_h >= 320) ? g_ui_state.patch_only_h : 480);
    WritePrivateProfileStringA("PatchOnly", "Height", num_buf, inf_path);
    WritePrivateProfileStringA("PatchOnly", "OfficialSpheres", g_ui_state.patch_only_official_spheres ? "1" : "0", inf_path);
    encode_comp_mask(g_ui_state.patch_only_comp_checked, comp_mask);
    WritePrivateProfileStringA("PatchOnly", "CompMask", comp_mask, inf_path);

#ifndef ZC_BUILD_LITE
    if (!is_lite) {
        if (s_gh_oauth_client_id[0]) {
            WritePrivateProfileStringA("GitHubAuth", "OAuthClientId", s_gh_oauth_client_id, inf_path);
        }
        if (s_gl_oauth_client_id[0]) {
            WritePrivateProfileStringA("GitLabAuth", "OAuthClientId", s_gl_oauth_client_id, inf_path);
        }
        /* Clear any legacy SessionBlob entry from .inf; token secret lives in Windows Credential Manager */
        WritePrivateProfileStringA("GitHubAuth", "SessionBlob", NULL, inf_path);
        if (s_gh_token[0]) {
            WritePrivateProfileStringA("GitHubAuth", "Username", s_gh_username, inf_path);
        } else {
            WritePrivateProfileStringA("GitHubAuth", "Username", NULL, inf_path);
        }
        if (s_gl_token[0]) {
            WritePrivateProfileStringA("GitLabAuth", "Username", s_gl_username, inf_path);
        } else {
            WritePrivateProfileStringA("GitLabAuth", "Username", NULL, inf_path);
        }
    }
#endif

    snprintf(num_buf, sizeof(num_buf), "%d", g_zc_preset_count);
    WritePrivateProfileStringA("Presets", "Count", num_buf, inf_path);

    for (int i = 0; i < g_zc_preset_count; ++i) {
        char sec[32];
        snprintf(sec, sizeof(sec), "Preset_%d", i);
        const zc_patch_preset_t *pr = &g_zc_presets[i];
        WritePrivateProfileStringA(sec, "Name", pr->name, inf_path);
        WritePrivateProfileStringA(sec, "FullGameMode", pr->full_game_mode ? "1" : "0", inf_path);
        snprintf(num_buf, sizeof(num_buf), "%d", (int)pr->res_preset);
        WritePrivateProfileStringA(sec, "ResPreset", num_buf, inf_path);
        snprintf(num_buf, sizeof(num_buf), "%d", pr->custom_w);
        WritePrivateProfileStringA(sec, "Width", num_buf, inf_path);
        snprintf(num_buf, sizeof(num_buf), "%d", pr->custom_h);
        WritePrivateProfileStringA(sec, "Height", num_buf, inf_path);
        WritePrivateProfileStringA(sec, "OfficialSpheres", pr->official_spheres ? "1" : "0", inf_path);
        encode_comp_mask(pr->comp_checked, comp_mask);
        WritePrivateProfileStringA(sec, "CompMask", comp_mask, inf_path);
    }
    for (int i = g_zc_preset_count; i < ZC_MAX_PRESETS; ++i) {
        char sec[32];
        snprintf(sec, sizeof(sec), "Preset_%d", i);
        WritePrivateProfileStringA(sec, NULL, NULL, inf_path);
    }

    /* Persist Notifications & Safeguards (Full & Lite) */
    for (int i = 0; i < ZC_SAFEGUARD_COUNT; ++i) {
        WritePrivateProfileStringA("Safeguards", s_safeguard_ini_keys[i], g_zc_warn_perm[i] ? "1" : "0", inf_path);
    }

    WritePrivateProfileStringA(NULL, NULL, NULL, inf_path); /* Flush cache to disk */
}

void apply_zc_theme_preference(HWND hwnd, zc_theme_pref_t pref) {
    static bool s_applying_theme = false;
    if (s_applying_theme) return;
    s_applying_theme = true;

    g_zc_theme_pref = pref;
    bool is_dark = false;
    if (pref == ZC_THEME_PREF_SYSTEM) {
        is_dark = is_system_dark_mode();
    } else {
        is_dark = (pref == ZC_THEME_PREF_DARK);
    }

    zc_ui_set_theme(is_dark ? ZC_THEME_DARK : ZC_THEME_LIGHT);

    if (hwnd && IsWindow(hwnd)) {
        update_window_theme_attributes(hwnd, is_dark);
        InvalidateRect(hwnd, NULL, FALSE);
    }

    s_applying_theme = false;
}

void toggle_zc_theme(HWND hwnd) {
    bool curr_dark = (g_ui_state.theme == ZC_THEME_DARK);
    apply_zc_theme_preference(hwnd, curr_dark ? ZC_THEME_PREF_LIGHT : ZC_THEME_PREF_DARK);
}

#ifndef ZC_BUILD_LITE
/* ========================================================================= */
/* GitHub & GitLab Session Helpers (Windows Credential Manager Vault)        */
/* ========================================================================= */
bool zc_config_has_github_session(void) {
    return (s_gh_token[0] != '\0');
}

bool zc_config_get_github_session(char *out_username, size_t user_sz, char *out_token, size_t tok_sz) {
    if (!s_gh_token[0]) {
        if (out_username && user_sz > 0) out_username[0] = '\0';
        if (out_token && tok_sz > 0) out_token[0] = '\0';
        return false;
    }
    if (out_username && user_sz > 0) {
        strncpy(out_username, s_gh_username, user_sz - 1);
        out_username[user_sz - 1] = '\0';
    }
    if (out_token && tok_sz > 0) {
        strncpy(out_token, s_gh_token, tok_sz - 1);
        out_token[tok_sz - 1] = '\0';
    }
    return true;
}

bool zc_config_set_github_session(const char *username, const char *token) {
    if (!token || !token[0]) return false;
    SecureZeroMemory(s_gh_username, sizeof(s_gh_username));
    SecureZeroMemory(s_gh_token, sizeof(s_gh_token));
    if (username && username[0]) {
        strncpy(s_gh_username, username, sizeof(s_gh_username) - 1);
    } else {
        strncpy(s_gh_username, "github-user", sizeof(s_gh_username) - 1);
    }
    strncpy(s_gh_token, token, sizeof(s_gh_token) - 1);
    wincred_save_session(ZC_CRED_TARGET_GITHUB, s_gh_username, "github-user", s_gh_token);
    save_zc_config(g_ui_state.is_lite);
    return true;
}

void zc_config_clear_github_session(void) {
    SecureZeroMemory(s_gh_username, sizeof(s_gh_username));
    SecureZeroMemory(s_gh_token, sizeof(s_gh_token));
    CredDeleteA(ZC_CRED_TARGET_GITHUB, CRED_TYPE_GENERIC, 0);
    save_zc_config(g_ui_state.is_lite);
}

bool zc_config_get_oauth_client_id(char *out_cid, size_t cid_sz) {
    if (!out_cid || cid_sz == 0) return false;
    out_cid[0] = '\0';

    char inf_path[MAX_PATH] = {0};
    zc_config_get_file_path(g_ui_state.is_lite, inf_path, sizeof(inf_path));
    if (inf_path[0]) {
        char live_cid[128] = {0};
        GetPrivateProfileStringA("GitHubAuth", "OAuthClientId", "", live_cid, sizeof(live_cid), inf_path);
        if (live_cid[0]) {
            snprintf(s_gh_oauth_client_id, sizeof(s_gh_oauth_client_id), "%s", live_cid);
        }
    }

    if (s_gh_oauth_client_id[0]) {
        strncpy(out_cid, s_gh_oauth_client_id, cid_sz - 1);
        return true;
    }
    if (ZC_GITHUB_OAUTH_CLIENT_ID[0]) {
        strncpy(out_cid, ZC_GITHUB_OAUTH_CLIENT_ID, cid_sz - 1);
        return true;
    }
    return false;
}

bool zc_config_has_gitlab_session(void) {
    return (s_gl_token[0] != '\0');
}

bool zc_config_get_gitlab_session(char *out_username, size_t user_sz, char *out_token, size_t tok_sz) {
    if (!s_gl_token[0]) {
        if (out_username && user_sz > 0) out_username[0] = '\0';
        if (out_token && tok_sz > 0) out_token[0] = '\0';
        return false;
    }
    if (out_username && user_sz > 0) {
        strncpy(out_username, s_gl_username, user_sz - 1);
        out_username[user_sz - 1] = '\0';
    }
    if (out_token && tok_sz > 0) {
        strncpy(out_token, s_gl_token, tok_sz - 1);
        out_token[tok_sz - 1] = '\0';
    }
    return true;
}

bool zc_config_set_gitlab_session(const char *username, const char *token) {
    if (!token || !token[0]) return false;
    SecureZeroMemory(s_gl_username, sizeof(s_gl_username));
    SecureZeroMemory(s_gl_token, sizeof(s_gl_token));
    if (username && username[0]) {
        strncpy(s_gl_username, username, sizeof(s_gl_username) - 1);
    } else {
        strncpy(s_gl_username, "gitlab-user", sizeof(s_gl_username) - 1);
    }
    strncpy(s_gl_token, token, sizeof(s_gl_token) - 1);
    wincred_save_session(ZC_CRED_TARGET_GITLAB, s_gl_username, "gitlab-user", s_gl_token);
    save_zc_config(g_ui_state.is_lite);
    return true;
}

void zc_config_clear_gitlab_session(void) {
    SecureZeroMemory(s_gl_username, sizeof(s_gl_username));
    SecureZeroMemory(s_gl_token, sizeof(s_gl_token));
    SecureZeroMemory(s_gl_refresh_token, sizeof(s_gl_refresh_token));
    CredDeleteA(ZC_CRED_TARGET_GITLAB, CRED_TYPE_GENERIC, 0);
    CredDeleteA(ZC_CRED_TARGET_GITLAB_REFRESH, CRED_TYPE_GENERIC, 0);
    save_zc_config(g_ui_state.is_lite);
}

bool zc_config_get_gitlab_oauth_client_id(char *out_cid, size_t cid_sz) {
    if (!out_cid || cid_sz == 0) return false;
    out_cid[0] = '\0';

    char inf_path[MAX_PATH] = {0};
    zc_config_get_file_path(g_ui_state.is_lite, inf_path, sizeof(inf_path));
    if (inf_path[0]) {
        char live_cid[128] = {0};
        GetPrivateProfileStringA("GitLabAuth", "OAuthClientId", "", live_cid, sizeof(live_cid), inf_path);
        if (live_cid[0]) {
            snprintf(s_gl_oauth_client_id, sizeof(s_gl_oauth_client_id), "%s", live_cid);
        }
    }

    if (s_gl_oauth_client_id[0]) {
        strncpy(out_cid, s_gl_oauth_client_id, cid_sz - 1);
        return true;
    }
    if (ZC_GITLAB_OAUTH_CLIENT_ID[0]) {
        strncpy(out_cid, ZC_GITLAB_OAUTH_CLIENT_ID, cid_sz - 1);
        return true;
    }
    return false;
}

bool zc_config_get_gitlab_refresh_token(char *out_rtok, size_t rtok_sz) {
    if (!out_rtok || rtok_sz == 0) return false;
    if (!s_gl_refresh_token[0]) {
        out_rtok[0] = '\0';
        return false;
    }
    strncpy(out_rtok, s_gl_refresh_token, rtok_sz - 1);
    out_rtok[rtok_sz - 1] = '\0';
    return true;
}

bool zc_config_set_gitlab_refresh_token(const char *username, const char *refresh_token) {
    SecureZeroMemory(s_gl_refresh_token, sizeof(s_gl_refresh_token));
    if (!refresh_token || !refresh_token[0]) {
        CredDeleteA(ZC_CRED_TARGET_GITLAB_REFRESH, CRED_TYPE_GENERIC, 0);
        return true;
    }
    strncpy(s_gl_refresh_token, refresh_token, sizeof(s_gl_refresh_token) - 1);
    const char *u = (username && username[0]) ? username : (s_gl_username[0] ? s_gl_username : "gitlab-user");
    return wincred_save_session(ZC_CRED_TARGET_GITLAB_REFRESH, u, "gitlab-user", s_gl_refresh_token);
}
#endif

/* ========================================================================= */
/* Patch Preset CRUD APIs                                                    */
/* ========================================================================= */
static void normalize_preset_name(const char *src, char *dst, size_t dst_sz) {
    if (!dst || dst_sz == 0) return;
    dst[0] = '\0';
    if (!src) return;
    while (*src && isspace((unsigned char)*src)) src++;
    size_t len = strlen(src);
    while (len > 0 && isspace((unsigned char)src[len - 1])) len--;
    if (len >= dst_sz) len = dst_sz - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static int find_preset_by_name_ci(const char *name, int ignore_idx) {
    for (int i = 0; i < g_zc_preset_count; ++i) {
        if (i == ignore_idx) continue;
        if (_stricmp(g_zc_presets[i].name, name) == 0) return i;
    }
    return -1;
}

static void capture_ui_to_preset(const char *name, zc_patch_preset_t *pr) {
    memset(pr, 0, sizeof(*pr));
    strncpy(pr->name, name, sizeof(pr->name) - 1);
    pr->full_game_mode = g_ui_state.full_game_mode;
    pr->res_preset = g_ui_state.res_preset;
    pr->custom_w = g_ui_state.custom_w;
    pr->custom_h = g_ui_state.custom_h;
    pr->official_spheres = g_ui_state.official_spheres;
    memcpy(pr->comp_checked, g_ui_state.comp_checked, sizeof(pr->comp_checked));
}

int zc_preset_create(const char *raw_name) {
    if (g_zc_preset_count >= ZC_MAX_PRESETS) return -1;
    char clean[ZC_PRESET_NAME_MAX] = {0};
    normalize_preset_name(raw_name, clean, sizeof(clean));
    if (!clean[0]) {
        for (int n = g_zc_preset_count + 1; n <= ZC_MAX_PRESETS + 10; ++n) {
            snprintf(clean, sizeof(clean), "Preset %d", n);
            if (find_preset_by_name_ci(clean, -1) < 0) break;
        }
    }
    if (find_preset_by_name_ci(clean, -1) >= 0) return -2;

    int idx = g_zc_preset_count++;
    capture_ui_to_preset(clean, &g_zc_presets[idx]);
    g_zc_active_preset = idx;
    save_zc_config(g_ui_state.is_lite);
    return idx;
}

bool zc_preset_apply(int idx) {
    if (idx < 0 || idx >= g_zc_preset_count) return false;
    const zc_patch_preset_t *pr = &g_zc_presets[idx];
    g_ui_state.full_game_mode = pr->full_game_mode;
    g_ui_state.res_preset = pr->res_preset;
    g_ui_state.custom_w = pr->custom_w;
    g_ui_state.custom_h = pr->custom_h;
    g_ui_state.official_spheres = pr->official_spheres;
    memcpy(g_ui_state.comp_checked, pr->comp_checked, sizeof(g_ui_state.comp_checked));
    g_ui_state.editing_custom_w = false;
    g_ui_state.editing_custom_h = false;
    g_ui_state.open_dropdown = ZC_DROPDOWN_NONE;
    g_zc_active_preset = idx;

    zc_ui_sanitize_omitted_components();
    save_zc_config(g_ui_state.is_lite);

    char msg[160];
    snprintf(msg, sizeof(msg), "[PRESET] Applied preset \"%s\" (%dx%d, %s).",
             pr->name, g_ui_state.custom_w, g_ui_state.custom_h,
             g_ui_state.full_game_mode ? "Full-Game" : "Patch-Only");
    zc_ui_log(msg);
    return true;
}

bool zc_preset_overwrite(int idx) {
    if (idx < 0 || idx >= g_zc_preset_count) return false;
    char old_name[ZC_PRESET_NAME_MAX];
    strncpy(old_name, g_zc_presets[idx].name, sizeof(old_name) - 1);
    old_name[sizeof(old_name) - 1] = '\0';

    capture_ui_to_preset(old_name, &g_zc_presets[idx]);
    g_zc_active_preset = idx;
    save_zc_config(g_ui_state.is_lite);
    return true;
}

bool zc_preset_rename(int idx, const char *raw_new_name) {
    if (idx < 0 || idx >= g_zc_preset_count) return false;
    char clean[ZC_PRESET_NAME_MAX] = {0};
    normalize_preset_name(raw_new_name, clean, sizeof(clean));
    if (!clean[0]) return false;
    if (find_preset_by_name_ci(clean, idx) >= 0) return false;

    strncpy(g_zc_presets[idx].name, clean, sizeof(g_zc_presets[idx].name) - 1);
    g_zc_presets[idx].name[sizeof(g_zc_presets[idx].name) - 1] = '\0';
    save_zc_config(g_ui_state.is_lite);
    return true;
}

bool zc_preset_delete(int idx) {
    if (idx < 0 || idx >= g_zc_preset_count) return false;
    for (int i = idx; i < g_zc_preset_count - 1; ++i) {
        g_zc_presets[i] = g_zc_presets[i + 1];
    }
    g_zc_preset_count--;
    memset(&g_zc_presets[g_zc_preset_count], 0, sizeof(zc_patch_preset_t));

    if (g_zc_active_preset == idx) g_zc_active_preset = -1;
    else if (g_zc_active_preset > idx) g_zc_active_preset--;

    save_zc_config(g_ui_state.is_lite);
    return true;
}

/* ========================================================================= */
/* Notifications & Safeguards API                                            */
/* ========================================================================= */
bool zc_safeguard_is_muted(int idx) {
    if (idx < 0 || idx >= ZC_SAFEGUARD_COUNT) return false;
    return (g_zc_warn_session[idx] || g_zc_warn_perm[idx]);
}

void zc_safeguard_mute(int idx, bool mute_session, bool mute_perm, bool is_lite) {
    if (idx < 0 || idx >= ZC_SAFEGUARD_COUNT) return;
    if (mute_perm) {
        g_zc_warn_perm[idx] = true;
        g_zc_warn_session[idx] = true;
        save_zc_config(is_lite);
    } else if (mute_session) {
        g_zc_warn_session[idx] = true;
    }
}

void zc_safeguard_reset_all(bool is_lite) {
    for (int i = 0; i < ZC_SAFEGUARD_COUNT; ++i) {
        g_zc_warn_session[i] = false;
        g_zc_warn_perm[i] = false;
    }
    save_zc_config(is_lite);
}

int zc_safeguard_count_muted(void) {
    int cnt = 0;
    for (int i = 0; i < ZC_SAFEGUARD_COUNT; ++i) {
        if (g_zc_warn_session[i] || g_zc_warn_perm[i]) cnt++;
    }
    return cnt;
}

const char *zc_safeguard_get_name(int idx) {
    if (idx < 0 || idx >= ZC_SAFEGUARD_COUNT) return "";
    return s_safeguard_names[idx];
}

void zc_safeguard_beep(UINT beep_type) {
    if (!zc_safeguard_is_muted(ZC_SAFE_SOUND_ALERTS)) {
        MessageBeep(beep_type);
    }
}

/* ========================================================================= */
/* Separated Patch Presets Manager Modal (ZuPather Typography & Clay Layout) */
/* ========================================================================= */
#define ZC_PREF_LIST_ROW_H  26
#define ZC_PREF_CARET_TIMER 5101

typedef enum {
    PREF_FOCUS_NONE = 0,
    PREF_FOCUS_NAME = 1,
    PREF_FOCUS_WIDTH = 2,
    PREF_FOCUS_HEIGHT = 3
} PrefFocusField;

typedef enum {
    PHIT_NONE = 0,
    PHIT_LIST_ITEM,
    PHIT_EDIT_NAME,
    PHIT_MODE_PATCH,
    PHIT_MODE_FULL,
    PHIT_RES_640,
    PHIT_RES_1200,
    PHIT_RES_CUSTOM,
    PHIT_EDIT_W,
    PHIT_EDIT_H,
    PHIT_SPH_OFFICIAL,
    PHIT_SPH_LEGACY,
    PHIT_BTN_LOAD_MAIN,
    PHIT_BTN_CREATE,
    PHIT_BTN_SAVE,
    PHIT_BTN_APPLY,
    PHIT_BTN_DELETE,
    PHIT_BTN_CLOSE
} PrefHitId;

typedef struct {
    HWND hwnd;
    HWND hwnd_owner;
    int selected_idx;
    int scroll_offset;

    zc_patch_preset_t draft;
    char name_buf[ZC_PRESET_NAME_MAX];
    char w_buf[8];
    char h_buf[8];
    bool dirty;

    PrefFocusField focus_field;
    int cursor_pos;
    bool caret_visible;

    PrefHitId hovered_hit;
    int hovered_idx;
    PrefHitId pressed_hit;
    int pressed_idx;
    bool tracking_mouse;

    char footer_note[128];
    bool is_done;
} PrefModalData;

static int count_checked_components(const bool comp[ZC_COMP_COUNT]) {
    int n = 0;
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        if (g_ui_state.is_lite && g_comp_metas[i].omitted_in_lite) continue;
        if (comp[i]) n++;
    }
    return n;
}

static int count_total_available_components(void) {
    int n = 0;
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        if (g_ui_state.is_lite && g_comp_metas[i].omitted_in_lite) continue;
        n++;
    }
    return n;
}

static void presets_compute_layout(const RECT *rc, ZCClayPresetsLayout *r) {
    int w = (rc && rc->right > rc->left) ? (rc->right - rc->left) : 628;
    zc_clay_layout_presets(w, 0, g_ui_state.is_lite, r);
}

static char *pref_active_edit_buf(PrefModalData *data, size_t *out_max_chars) {
    if (!data) return NULL;
    if (data->focus_field == PREF_FOCUS_NAME) {
        if (out_max_chars) *out_max_chars = ZC_PRESET_NAME_MAX - 1;
        return data->name_buf;
    }
    if (data->focus_field == PREF_FOCUS_WIDTH) {
        if (out_max_chars) *out_max_chars = 4;
        return data->w_buf;
    }
    if (data->focus_field == PREF_FOCUS_HEIGHT) {
        if (out_max_chars) *out_max_chars = 4;
        return data->h_buf;
    }
    if (out_max_chars) *out_max_chars = 0;
    return NULL;
}

static void pref_set_focus(PrefModalData *data, PrefFocusField fld) {
    if (!data) return;
    if (fld == PREF_FOCUS_WIDTH || fld == PREF_FOCUS_HEIGHT) {
        if (data->draft.full_game_mode) return;
        data->draft.res_preset = ZC_RES_PRESET_CUSTOM;
    }
    data->focus_field = fld;
    size_t max_c = 0;
    char *buf = pref_active_edit_buf(data, &max_c);
    if (buf) {
        data->cursor_pos = (int)strlen(buf);
        data->caret_visible = true;
        if (data->hwnd && IsWindow(data->hwnd)) {
            SetTimer(data->hwnd, ZC_PREF_CARET_TIMER, 500, NULL);
        }
    } else {
        data->cursor_pos = 0;
        data->caret_visible = false;
        if (data->hwnd && IsWindow(data->hwnd)) {
            KillTimer(data->hwnd, ZC_PREF_CARET_TIMER);
        }
    }
}

static void pref_sync_size_strings(PrefModalData *data) {
    if (!data) return;
    snprintf(data->w_buf, sizeof(data->w_buf), "%d", data->draft.custom_w);
    snprintf(data->h_buf, sizeof(data->h_buf), "%d", data->draft.custom_h);
}

static void pref_commit_numeric_draft(PrefModalData *data) {
    if (!data) return;
    if (data->draft.full_game_mode) {
        data->draft.res_preset = ZC_RES_PRESET_1200x675;
        data->draft.custom_w = 1200;
        data->draft.custom_h = 675;
        pref_sync_size_strings(data);
        return;
    }

    int w = atoi(data->w_buf);
    int h = atoi(data->h_buf);
    if (w <= 0) w = data->draft.custom_w > 0 ? data->draft.custom_w : 640;
    if (h <= 0) h = data->draft.custom_h > 0 ? data->draft.custom_h : 480;
    if (w < 480) w = 480;
    if (h < 320) h = 320;

    if (w == 640 && h == 480 && data->draft.res_preset != ZC_RES_PRESET_CUSTOM) {
        data->draft.res_preset = ZC_RES_PRESET_640x480;
    } else if (w == 1200 && h == 675 && data->draft.res_preset != ZC_RES_PRESET_CUSTOM) {
        data->draft.res_preset = ZC_RES_PRESET_1200x675;
    }
    data->draft.custom_w = w;
    data->draft.custom_h = h;
    pref_sync_size_strings(data);
}

static void pref_clamp_scroll(PrefModalData *data, const ZCClayPresetsLayout *r) {
    if (!data || !r) return;
    int inner_h = (r->rc_list_box.bottom - r->rc_list_box.top) - 4;
    int vis = inner_h / ZC_PREF_LIST_ROW_H;
    if (vis < 1) vis = 1;
    int max_sc = g_zc_preset_count - vis;
    if (max_sc < 0) max_sc = 0;
    if (data->scroll_offset < 0) data->scroll_offset = 0;
    if (data->scroll_offset > max_sc) data->scroll_offset = max_sc;
}

static void pref_ensure_sel_visible(PrefModalData *data, const ZCClayPresetsLayout *r) {
    if (!data || !r || data->selected_idx < 0) return;
    int inner_h = (r->rc_list_box.bottom - r->rc_list_box.top) - 4;
    int vis = inner_h / ZC_PREF_LIST_ROW_H;
    if (vis < 1) vis = 1;
    if (data->selected_idx < data->scroll_offset) {
        data->scroll_offset = data->selected_idx;
    } else if (data->selected_idx >= data->scroll_offset + vis) {
        data->scroll_offset = data->selected_idx - vis + 1;
    }
    pref_clamp_scroll(data, r);
}

static void pref_load_draft_from_selection(PrefModalData *data) {
    if (!data) return;
    if (data->selected_idx >= g_zc_preset_count) {
        data->selected_idx = g_zc_preset_count - 1;
    }
    if (data->selected_idx >= 0 && data->selected_idx < g_zc_preset_count) {
        data->draft = g_zc_presets[data->selected_idx];
        snprintf(data->name_buf, sizeof(data->name_buf), "%s", data->draft.name);
    } else {
        capture_ui_to_preset("", &data->draft);
        data->name_buf[0] = '\0';
    }
    if (data->draft.custom_w < 480) data->draft.custom_w = 640;
    if (data->draft.custom_h < 320) data->draft.custom_h = 480;
    pref_sync_size_strings(data);
    data->dirty = false;
    if (data->focus_field != PREF_FOCUS_NONE) {
        pref_set_focus(data, PREF_FOCUS_NONE);
    }
}

static PrefHitId pref_hit_test(const PrefModalData *data, const ZCClayPresetsLayout *r, POINT pt, int *out_idx) {
    if (out_idx) *out_idx = -1;
    if (!data || !r) return PHIT_NONE;

    if (PtInRect(&r->rc_list_box, pt)) {
        int rel_y = pt.y - (r->rc_list_box.top + 2);
        if (rel_y >= 0) {
            int row = (rel_y / ZC_PREF_LIST_ROW_H) + data->scroll_offset;
            if (row >= 0 && row < g_zc_preset_count) {
                if (out_idx) *out_idx = row;
                return PHIT_LIST_ITEM;
            }
        }
        return PHIT_NONE;
    }
    if (PtInRect(&r->rc_btn_create, pt)) return PHIT_BTN_CREATE;
    if (PtInRect(&r->rc_edit_name, pt)) return PHIT_EDIT_NAME;
    if (PtInRect(&r->rc_mode[0], pt)) return PHIT_MODE_PATCH;
    if (PtInRect(&r->rc_mode[1], pt)) return PHIT_MODE_FULL;

    if (!data->draft.full_game_mode) {
        if (PtInRect(&r->rc_res[0], pt)) return PHIT_RES_640;
        if (PtInRect(&r->rc_res[1], pt)) return PHIT_RES_1200;
        if (PtInRect(&r->rc_res[2], pt)) return PHIT_RES_CUSTOM;
        if (PtInRect(&r->rc_edit_w, pt)) return PHIT_EDIT_W;
        if (PtInRect(&r->rc_edit_h, pt)) return PHIT_EDIT_H;
        if (PtInRect(&r->rc_sph[0], pt)) return PHIT_SPH_OFFICIAL;
        if (PtInRect(&r->rc_sph[1], pt)) return PHIT_SPH_LEGACY;
    }

    if (PtInRect(&r->rc_btn_sync_main, pt)) return PHIT_BTN_LOAD_MAIN;
    if (PtInRect(&r->rc_btn_save, pt))      return PHIT_BTN_SAVE;
    if (PtInRect(&r->rc_btn_apply, pt))     return PHIT_BTN_APPLY;
    if (PtInRect(&r->rc_btn_delete, pt))    return PHIT_BTN_DELETE;

    if (PtInRect(&r->rc_btn_close, pt))  return PHIT_BTN_CLOSE;
    return PHIT_NONE;
}

static bool pref_is_action_btn(PrefHitId hit) {
    return (hit == PHIT_BTN_LOAD_MAIN || hit == PHIT_BTN_CREATE || hit == PHIT_BTN_SAVE ||
            hit == PHIT_BTN_APPLY || hit == PHIT_BTN_DELETE || hit == PHIT_BTN_CLOSE);
}

static void pref_draw_round_box(HDC hdc, RECT rc, int rad, COLORREF fill, COLORREF border) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HBRUSH ob = (HBRUSH)SelectObject(hdc, br);
    HPEN op = (HPEN)SelectObject(hdc, pen);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, rad, rad);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static void pref_draw_pill(
    HDC hdc, RECT rc, const char *label,
    bool active, bool hovered, bool disabled,
    bool is_dark, const zc_theme_colors_t *th, HFONT hf_bold, HFONT hf_reg
) {
    COLORREF bg, bd, fg;
    if (disabled) {
        bg = is_dark ? RGB(26, 29, 36) : RGB(236, 240, 246);
        bd = th->card_border;
        fg = th->text_dim;
    } else if (active) {
        bg = is_dark ? RGB(34, 88, 152) : RGB(24, 90, 175);
        bd = th->text_accent_blue;
        fg = RGB(255, 255, 255);
    } else if (hovered) {
        bg = is_dark ? RGB(44, 51, 64) : RGB(232, 240, 250);
        bd = th->text_accent_blue;
        fg = th->text_primary;
    } else {
        bg = is_dark ? RGB(34, 38, 46) : RGB(255, 255, 255);
        bd = th->btn_border;
        fg = th->text_secondary;
    }
    pref_draw_round_box(hdc, rc, 4, bg, bd);
    SelectObject(hdc, active ? hf_bold : hf_reg);
    SetTextColor(hdc, fg);
    DrawTextA(hdc, label, -1, &rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
}

static void pref_draw_action_btn(
    HDC hdc, RECT rc, const char *label, int variant,
    bool hovered, bool pressed, bool disabled,
    bool is_dark, const zc_theme_colors_t *th, HFONT hf
) {
    COLORREF bg = th->btn_bg;
    COLORREF bd = th->btn_border;
    COLORREF fg = th->btn_text;

    if (disabled) {
        bg = is_dark ? RGB(26, 29, 36) : RGB(232, 236, 242);
        bd = th->card_border;
        fg = th->text_dim;
    } else if (variant == 1) { /* Primary Blue */
        bg = pressed ? (is_dark ? RGB(26, 68, 120) : RGB(18, 70, 145))
                     : (hovered ? (is_dark ? RGB(44, 106, 180) : RGB(32, 104, 195))
                                : (is_dark ? RGB(34, 88, 152) : RGB(24, 90, 175)));
        bd = th->text_accent_blue;
        fg = RGB(255, 255, 255);
    } else if (variant == 2) { /* Green Create */
        bg = pressed ? (is_dark ? RGB(30, 82, 46) : RGB(16, 95, 38))
                     : (hovered ? (is_dark ? RGB(52, 128, 76) : RGB(28, 145, 60))
                                : (is_dark ? RGB(42, 108, 62) : RGB(22, 125, 50)));
        bd = th->text_accent_green;
        fg = RGB(255, 255, 255);
    } else if (variant == 3) { /* Danger Red */
        bg = pressed ? (is_dark ? RGB(102, 32, 38) : RGB(145, 32, 28))
                     : (hovered ? (is_dark ? RGB(156, 54, 64) : RGB(205, 58, 52))
                                : (is_dark ? RGB(130, 44, 52) : RGB(185, 45, 40)));
        bd = th->text_accent_red;
        fg = RGB(255, 255, 255);
    } else { /* Standard Button */
        if (pressed) {
            bg = th->btn_bg_pressed;
        } else if (hovered) {
            bg = is_dark ? RGB(46, 52, 63) : RGB(236, 241, 248);
            bd = th->text_accent_blue;
        }
    }

    pref_draw_round_box(hdc, rc, 4, bg, bd);
    SelectObject(hdc, hf);
    SetTextColor(hdc, fg);
    if (pressed && !disabled) {
        rc.left += 1;
        rc.top += 1;
    }
    DrawTextA(hdc, label, -1, &rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
}

static void pref_draw_textbox(
    HDC hdc, RECT rc, const char *txt, const char *placeholder,
    int cursor_pos, bool focused, bool caret_on, bool disabled,
    bool is_dark, const zc_theme_colors_t *th, HFONT hf
) {
    COLORREF bg = disabled
        ? (is_dark ? RGB(24, 27, 34) : RGB(236, 240, 246))
        : (is_dark ? RGB(15, 18, 24) : RGB(255, 255, 255));
    COLORREF bd = focused ? th->text_accent_blue : th->card_border;
    pref_draw_round_box(hdc, rc, 4, bg, bd);

    int saved = SaveDC(hdc);
    IntersectClipRect(hdc, rc.left + 6, rc.top + 2, rc.right - 6, rc.bottom - 2);
    SelectObject(hdc, hf);

    int tlen = txt ? (int)strlen(txt) : 0;
    int cpos = cursor_pos;
    if (cpos < 0) cpos = 0;
    if (cpos > tlen) cpos = tlen;

    SIZE sz_pre = { 0, 0 };
    if (tlen > 0 && cpos > 0) {
        GetTextExtentPoint32A(hdc, txt, cpos, &sz_pre);
    }
    int inner_w = (rc.right - rc.left) - 16;
    int scroll_x = 0;
    if (focused && sz_pre.cx > inner_w - 2) {
        scroll_x = sz_pre.cx - (inner_w - 2);
    }

    RECT rt = { rc.left + 8 - scroll_x, rc.top, rc.right + 400, rc.bottom };
    if (tlen > 0) {
        SetTextColor(hdc, disabled ? th->text_dim : th->text_primary);
        DrawTextA(hdc, txt, -1, &rt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else if (placeholder && placeholder[0] && !focused) {
        SetTextColor(hdc, th->text_dim);
        DrawTextA(hdc, placeholder, -1, &rt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    if (focused && caret_on && !disabled) {
        int cx = rc.left + 8 - scroll_x + sz_pre.cx;
        HPEN cp = CreatePen(PS_SOLID, 2, th->text_accent_blue);
        HPEN op = (HPEN)SelectObject(hdc, cp);
        MoveToEx(hdc, cx, rc.top + 5, NULL);
        LineTo(hdc, cx, rc.bottom - 5);
        SelectObject(hdc, op);
        DeleteObject(cp);
    }
    RestoreDC(hdc, saved);
}

static void draw_zupather_settings_card(HDC hdc, int x, int y, int w, int h, const char *title, const zc_theme_colors_t *th, bool is_dark, HFONT hf_bold) {
    COLORREF card_bg = is_dark ? RGB(28, 32, 40) : RGB(255, 255, 255);
    COLORREF card_bd = is_dark ? RGB(55, 62, 75) : RGB(215, 220, 230);

    HBRUSH br = CreateSolidBrush(card_bg);
    HPEN pen = CreatePen(PS_SOLID, 1, card_bd);
    HPEN old_pen = (HPEN)SelectObject(hdc, pen);
    HBRUSH old_br = (HBRUSH)SelectObject(hdc, br);
    RoundRect(hdc, x, y, x + w, y + h, 6, 6);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(br);
    DeleteObject(pen);

    if (title && title[0]) {
        RECT rc_t = { x + 12, y + 8, x + w - 12, y + 26 };
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, th->text_accent_blue);
        HFONT old_f = (HFONT)SelectObject(hdc, hf_bold ? hf_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
        DrawTextA(hdc, title, -1, &rc_t, DT_SINGLELINE | DT_LEFT | DT_TOP | DT_NOPREFIX);
        SelectObject(hdc, old_f);

        int sep_y = y + 28;
        HPEN sep_pen = CreatePen(PS_SOLID, 1, card_bd);
        HPEN old_sp = (HPEN)SelectObject(hdc, sep_pen);
        MoveToEx(hdc, x + 12, sep_y, NULL);
        LineTo(hdc, x + w - 12, sep_y);
        SelectObject(hdc, old_sp);
        DeleteObject(sep_pen);
    }
}

static bool pref_save_draft_to_selected(PrefModalData *data, HWND hwnd) {
    if (!data || data->selected_idx < 0 || data->selected_idx >= g_zc_preset_count) return false;
    pref_commit_numeric_draft(data);

    char clean[ZC_PRESET_NAME_MAX] = {0};
    normalize_preset_name(data->name_buf, clean, sizeof(clean));
    if (!clean[0] || find_preset_by_name_ci(clean, data->selected_idx) >= 0) {
        zc_show_themed_notice_dialog(hwnd, "Save Preset", "Invalid or Duplicate Name",
                                     "Please enter a unique non-empty preset name before saving.");
        return false;
    }

    zc_patch_preset_t *dst = &g_zc_presets[data->selected_idx];
    *dst = data->draft;
    strncpy(dst->name, clean, sizeof(dst->name) - 1);
    dst->name[sizeof(dst->name) - 1] = '\0';
    data->draft = *dst;
    snprintf(data->name_buf, sizeof(data->name_buf), "%s", clean);
    data->dirty = false;
    save_zc_config(g_ui_state.is_lite);
    snprintf(data->footer_note, sizeof(data->footer_note), "Saved \"%s\" to properties\\zucomplexconf.ini", clean);
    return true;
}

static LRESULT CALLBACK PresetsModalWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    PrefModalData *data = (PrefModalData*)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    const zc_theme_colors_t *th = zc_get_theme();
    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTA *cs = (CREATESTRUCTA*)lParam;
            data = (PrefModalData*)cs->lpCreateParams;
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)data);
            if (!data) return 0;
            data->hwnd = hwnd;
            update_window_theme_attributes(hwnd, is_dark);

            data->selected_idx = (g_zc_active_preset >= 0 && g_zc_active_preset < g_zc_preset_count)
                ? g_zc_active_preset : (g_zc_preset_count > 0 ? 0 : -1);
            pref_load_draft_from_selection(data);

            RECT rc;
            GetClientRect(hwnd, &rc);
            ZCClayPresetsLayout pr_rects;
            presets_compute_layout(&rc, &pr_rects);
            pref_ensure_sel_visible(data, &pr_rects);
            snprintf(data->footer_note, sizeof(data->footer_note), "Config: properties/zucomplexconf.ini");
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_TIMER: {
            if (data && wParam == ZC_PREF_CARET_TIMER && data->focus_field != PREF_FOCUS_NONE) {
                data->caret_visible = !data->caret_visible;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!data) break;
            if (!data->tracking_mouse) {
                TRACKMOUSEEVENT tme;
                memset(&tme, 0, sizeof(tme));
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                data->tracking_mouse = true;
            }
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            RECT rc;
            GetClientRect(hwnd, &rc);
            ZCClayPresetsLayout r;
            presets_compute_layout(&rc, &r);
            int h_idx = -1;
            PrefHitId h_id = pref_hit_test(data, &r, pt, &h_idx);
            if (h_id != data->hovered_hit || h_idx != data->hovered_idx) {
                data->hovered_hit = h_id;
                data->hovered_idx = h_idx;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            if (data) {
                data->tracking_mouse = false;
                if (data->hovered_hit != PHIT_NONE || data->hovered_idx != -1) {
                    data->hovered_hit = PHIT_NONE;
                    data->hovered_idx = -1;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            if (!data) break;
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            ScreenToClient(hwnd, &pt);
            RECT rc;
            GetClientRect(hwnd, &rc);
            ZCClayPresetsLayout r;
            presets_compute_layout(&rc, &r);
            if (PtInRect(&r.rc_list_box, pt)) {
                short delta = (short)HIWORD(wParam);
                data->scroll_offset -= (delta > 0) ? 2 : -2;
                pref_clamp_scroll(data, &r);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDBLCLK: {
            if (!data) break;
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            RECT rc;
            GetClientRect(hwnd, &rc);
            ZCClayPresetsLayout r;
            presets_compute_layout(&rc, &r);
            int h_idx = -1;
            PrefHitId h_id = pref_hit_test(data, &r, pt, &h_idx);
            if (h_id == PHIT_LIST_ITEM && h_idx >= 0 && h_idx < g_zc_preset_count) {
                data->selected_idx = h_idx;
                if (zc_preset_apply(h_idx)) {
                    pref_load_draft_from_selection(data);
                    pref_ensure_sel_visible(data, &r);
                    snprintf(data->footer_note, sizeof(data->footer_note),
                             "Applied preset \"%s\" to main patcher", g_zc_presets[h_idx].name);
                    if (data->hwnd_owner && IsWindow(data->hwnd_owner)) {
                        InvalidateRect(data->hwnd_owner, NULL, FALSE);
                    }
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            if (!data) break;
            SetFocus(hwnd);
            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            RECT rc;
            GetClientRect(hwnd, &rc);
            ZCClayPresetsLayout r;
            presets_compute_layout(&rc, &r);

            int h_idx = -1;
            PrefHitId h_id = pref_hit_test(data, &r, pt, &h_idx);

            if ((data->focus_field == PREF_FOCUS_WIDTH && h_id != PHIT_EDIT_W) ||
                (data->focus_field == PREF_FOCUS_HEIGHT && h_id != PHIT_EDIT_H)) {
                pref_commit_numeric_draft(data);
            }

            if (h_id == PHIT_EDIT_NAME) {
                pref_set_focus(data, PREF_FOCUS_NAME);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (h_id == PHIT_EDIT_W) {
                if (!data->draft.full_game_mode) {
                    pref_set_focus(data, PREF_FOCUS_WIDTH);
                    data->dirty = true;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
            if (h_id == PHIT_EDIT_H) {
                if (!data->draft.full_game_mode) {
                    pref_set_focus(data, PREF_FOCUS_HEIGHT);
                    data->dirty = true;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }

            pref_set_focus(data, PREF_FOCUS_NONE);

            if (h_id == PHIT_LIST_ITEM && h_idx >= 0 && h_idx < g_zc_preset_count) {
                if (h_idx != data->selected_idx) {
                    data->selected_idx = h_idx;
                    pref_load_draft_from_selection(data);
                    pref_ensure_sel_visible(data, &r);
                }
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }

            if (h_id == PHIT_MODE_PATCH || h_id == PHIT_MODE_FULL) {
                bool want_full = (h_id == PHIT_MODE_FULL);
                if (data->draft.full_game_mode != want_full) {
                    data->draft.full_game_mode = want_full;
                    if (want_full) {
                        data->draft.res_preset = ZC_RES_PRESET_1200x675;
                        data->draft.custom_w = 1200;
                        data->draft.custom_h = 675;
                        data->draft.official_spheres = true;
                        pref_sync_size_strings(data);
                    }
                    data->dirty = true;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }

            if (!data->draft.full_game_mode) {
                if (h_id == PHIT_RES_640) {
                    data->draft.res_preset = ZC_RES_PRESET_640x480;
                    data->draft.custom_w = 640;
                    data->draft.custom_h = 480;
                    pref_sync_size_strings(data);
                    data->dirty = true;
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
                if (h_id == PHIT_RES_1200) {
                    data->draft.res_preset = ZC_RES_PRESET_1200x675;
                    data->draft.custom_w = 1200;
                    data->draft.custom_h = 675;
                    pref_sync_size_strings(data);
                    data->dirty = true;
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
                if (h_id == PHIT_RES_CUSTOM) {
                    data->draft.res_preset = ZC_RES_PRESET_CUSTOM;
                    data->dirty = true;
                    pref_set_focus(data, PREF_FOCUS_WIDTH);
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
                if (h_id == PHIT_SPH_OFFICIAL || h_id == PHIT_SPH_LEGACY) {
                    bool off = (h_id == PHIT_SPH_OFFICIAL);
                    if (data->draft.official_spheres != off) {
                        data->draft.official_spheres = off;
                        data->dirty = true;
                        InvalidateRect(hwnd, NULL, FALSE);
                    }
                    return 0;
                }
            }

            if (pref_is_action_btn(h_id)) {
                data->pressed_hit = h_id;
                data->pressed_idx = h_idx;
                SetCapture(hwnd);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_CAPTURECHANGED: {
            if (data && data->pressed_hit != PHIT_NONE) {
                data->pressed_hit = PHIT_NONE;
                data->pressed_idx = -1;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (!data) break;
            PrefHitId was_pressed = data->pressed_hit;
            data->pressed_hit = PHIT_NONE;
            data->pressed_idx = -1;
            if (GetCapture() == hwnd) ReleaseCapture();
            if (was_pressed == PHIT_NONE) break;

            POINT pt = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            RECT rc;
            GetClientRect(hwnd, &rc);
            ZCClayPresetsLayout r;
            presets_compute_layout(&rc, &r);
            int h_idx = -1;
            PrefHitId h_id = pref_hit_test(data, &r, pt, &h_idx);
            if (h_id != was_pressed) {
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }

            if (h_id == PHIT_BTN_LOAD_MAIN) {
                memcpy(data->draft.comp_checked, g_ui_state.comp_checked, sizeof(data->draft.comp_checked));
                data->dirty = true;
                snprintf(data->footer_note, sizeof(data->footer_note),
                         "Loaded %d active component(s) from main window",
                         count_checked_components(data->draft.comp_checked));
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }

            if (h_id == PHIT_BTN_CREATE) {
                if (g_zc_preset_count >= ZC_MAX_PRESETS) {
                    zc_show_themed_notice_dialog(hwnd, "Preset Limit Reached", "Maximum Presets Reached",
                                                 "You can save up to 32 presets. Delete an existing preset before creating another.");
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
                pref_commit_numeric_draft(data);
                char req_name[ZC_PRESET_NAME_MAX] = {0};
                normalize_preset_name(data->name_buf, req_name, sizeof(req_name));
                /* If typed name matches currently selected preset, auto-generate next unused name */
                if (data->selected_idx >= 0 && data->selected_idx < g_zc_preset_count &&
                    _stricmp(req_name, g_zc_presets[data->selected_idx].name) == 0) {
                    req_name[0] = '\0';
                }
                if (!req_name[0]) {
                    for (int n = g_zc_preset_count + 1; n <= ZC_MAX_PRESETS + 10; ++n) {
                        snprintf(req_name, sizeof(req_name), "Preset %d", n);
                        if (find_preset_by_name_ci(req_name, -1) < 0) break;
                    }
                }
                if (find_preset_by_name_ci(req_name, -1) >= 0) {
                    zc_show_themed_notice_dialog(hwnd, "Duplicate Preset Name", "Preset Already Exists",
                                                 "A preset with that name already exists. Please choose a different name.");
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }

                int new_idx = g_zc_preset_count++;
                g_zc_presets[new_idx] = data->draft;
                strncpy(g_zc_presets[new_idx].name, req_name, sizeof(g_zc_presets[new_idx].name) - 1);
                g_zc_presets[new_idx].name[sizeof(g_zc_presets[new_idx].name) - 1] = '\0';
                g_zc_active_preset = new_idx;
                save_zc_config(g_ui_state.is_lite);

                data->selected_idx = new_idx;
                pref_load_draft_from_selection(data);
                pref_ensure_sel_visible(data, &r);
                pref_set_focus(data, PREF_FOCUS_NAME);
                snprintf(data->footer_note, sizeof(data->footer_note),
                         "Created preset \"%s\"", g_zc_presets[new_idx].name);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }

            if (h_id == PHIT_BTN_SAVE) {
                pref_save_draft_to_selected(data, hwnd);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }

            if (h_id == PHIT_BTN_APPLY) {
                if (data->selected_idx >= 0 && data->selected_idx < g_zc_preset_count) {
                    if (data->dirty && !pref_save_draft_to_selected(data, hwnd)) {
                        InvalidateRect(hwnd, NULL, FALSE);
                        return 0;
                    }
                    if (zc_preset_apply(data->selected_idx)) {
                        pref_load_draft_from_selection(data);
                        snprintf(data->footer_note, sizeof(data->footer_note),
                                 "Applied \"%s\" to main patcher", g_zc_presets[data->selected_idx].name);
                        if (data->hwnd_owner && IsWindow(data->hwnd_owner)) {
                            InvalidateRect(data->hwnd_owner, NULL, FALSE);
                        }
                    }
                }
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }

            if (h_id == PHIT_BTN_DELETE) {
                if (data->selected_idx >= 0 && data->selected_idx < g_zc_preset_count) {
                    char deleted_name[ZC_PRESET_NAME_MAX];
                    snprintf(deleted_name, sizeof(deleted_name), "%s", g_zc_presets[data->selected_idx].name);
                    char msg_txt[256];
                    snprintf(msg_txt, sizeof(msg_txt),
                             "Delete saved preset \"%s\" from properties/zucomplexconf.ini?", deleted_name);
                    if (zc_show_safeguard_confirm_dialog(hwnd, ZC_SAFE_DELETE_PRESET,
                                                         "Delete Preset", "Delete Saved Preset?", msg_txt)) {
                        zc_preset_delete(data->selected_idx);
                        if (data->selected_idx >= g_zc_preset_count) {
                            data->selected_idx = g_zc_preset_count - 1;
                        }
                        pref_load_draft_from_selection(data);
                        pref_clamp_scroll(data, &r);
                        snprintf(data->footer_note, sizeof(data->footer_note), "Deleted preset \"%s\"", deleted_name);
                    }
                }
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }

            if (h_id == PHIT_BTN_CLOSE) {
                data->is_done = true;
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            return 0;
        }

        case WM_CHAR: {
            if (!data || data->focus_field == PREF_FOCUS_NONE) break;
            unsigned int ch = (unsigned int)wParam;
            size_t max_chars = 0;
            char *buf = pref_active_edit_buf(data, &max_chars);
            if (!buf) break;
            int len = (int)strlen(buf);
            if (data->cursor_pos < 0) data->cursor_pos = 0;
            if (data->cursor_pos > len) data->cursor_pos = len;

            if (ch == '\r' || ch == '\n') {
                pref_commit_numeric_draft(data);
                pref_set_focus(data, PREF_FOCUS_NONE);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (ch == 0x1B) { /* ESC */
                data->is_done = true;
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            if (ch == '\b') {
                if (data->cursor_pos > 0) {
                    memmove(buf + data->cursor_pos - 1, buf + data->cursor_pos, (size_t)(len - data->cursor_pos + 1));
                    data->cursor_pos--;
                    data->dirty = true;
                    data->caret_visible = true;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }

            bool is_num = (data->focus_field == PREF_FOCUS_WIDTH || data->focus_field == PREF_FOCUS_HEIGHT);
            bool accept = is_num
                ? (ch >= '0' && ch <= '9')
                : (ch >= 32 && ch <= 126 && ch != '[' && ch != ']');
            if (accept && (size_t)len < max_chars) {
                memmove(buf + data->cursor_pos + 1, buf + data->cursor_pos, (size_t)(len - data->cursor_pos + 1));
                buf[data->cursor_pos++] = (char)ch;
                data->dirty = true;
                data->caret_visible = true;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }

        case WM_KEYDOWN: {
            if (!data) break;
            if (wParam == VK_ESCAPE) {
                data->is_done = true;
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            if (data->focus_field != PREF_FOCUS_NONE) {
                size_t max_chars = 0;
                char *buf = pref_active_edit_buf(data, &max_chars);
                if (buf) {
                    int len = (int)strlen(buf);
                    if (wParam == VK_LEFT && data->cursor_pos > 0) {
                        data->cursor_pos--;
                    } else if (wParam == VK_RIGHT && data->cursor_pos < len) {
                        data->cursor_pos++;
                    } else if (wParam == VK_HOME) {
                        data->cursor_pos = 0;
                    } else if (wParam == VK_END) {
                        data->cursor_pos = len;
                    } else if (wParam == VK_DELETE && data->cursor_pos < len) {
                        memmove(buf + data->cursor_pos, buf + data->cursor_pos + 1, (size_t)(len - data->cursor_pos));
                        data->dirty = true;
                    } else if (wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
                        buf[0] = '\0';
                        data->cursor_pos = 0;
                        data->dirty = true;
                    } else {
                        return 0;
                    }
                    data->caret_visible = true;
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
            } else {
                /* Keyboard navigation on preset list when no text field is focused */
                if ((wParam == VK_UP || wParam == VK_DOWN) && g_zc_preset_count > 0) {
                    int next = data->selected_idx + ((wParam == VK_DOWN) ? 1 : -1);
                    if (next < 0) next = 0;
                    if (next >= g_zc_preset_count) next = g_zc_preset_count - 1;
                    if (next != data->selected_idx) {
                        data->selected_idx = next;
                        pref_load_draft_from_selection(data);
                        RECT rc;
                        GetClientRect(hwnd, &rc);
                        ZCClayPresetsLayout r;
                        presets_compute_layout(&rc, &r);
                        pref_ensure_sel_visible(data, &r);
                        InvalidateRect(hwnd, NULL, FALSE);
                    }
                    return 0;
                }
            }
            break;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            ZCClayPresetsLayout r;
            presets_compute_layout(&rc, &r);

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HBITMAP old_bmp = (HBITMAP)SelectObject(mem, bmp);

            COLORREF dlg_bg = is_dark ? RGB(22, 24, 28) : RGB(238, 240, 244);
            HBRUSH bg_br = CreateSolidBrush(dlg_bg);
            FillRect(mem, &rc, bg_br);
            DeleteObject(bg_br);

            SetBkMode(mem, TRANSPARENT);
            HFONT hf_bold = g_ui_state.font_primary_bold ? g_ui_state.font_primary_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            HFONT hf_reg  = g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : hf_bold;

            /* Header (Exact ZuPather typography) */
            SelectObject(mem, hf_bold);
            SetTextColor(mem, th->text_primary);
            DrawTextA(mem, "Patch Presets", -1, &r.rc_title, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            DrawTextA(mem, "Save, switch, or apply reusable resolution, sphere, and component presets.",
                      -1, &r.rc_subtitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            /* Card: Saved Patch Presets */
            draw_zupather_settings_card(
                mem,
                r.rc_card_presets.left, r.rc_card_presets.top,
                r.rc_card_presets.right - r.rc_card_presets.left,
                r.rc_card_presets.bottom - r.rc_card_presets.top,
                "SAVED PATCH PRESETS", th, is_dark, hf_bold
            );

            if (data && data->dirty && data->selected_idx >= 0) {
                SelectObject(mem, hf_reg);
                SetTextColor(mem, th->text_accent_blue);
                DrawTextA(mem, "* Unsaved changes", -1, &r.rc_dirty_badge, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            }

            /* Left Subheader + Custom Scrollable Preset List */
            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            DrawTextA(mem, "Saved Presets", -1, &r.rc_lbl_list, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            char cnt_str[32];
            snprintf(cnt_str, sizeof(cnt_str), "%d / %d", g_zc_preset_count, ZC_MAX_PRESETS);
            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_dim);
            DrawTextA(mem, cnt_str, -1, &r.rc_lbl_count, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            COLORREF inset_bg = is_dark ? RGB(20, 23, 30) : RGB(246, 249, 253);
            pref_draw_round_box(mem, r.rc_list_box, 5, inset_bg, th->card_border);

            int list_sv = SaveDC(mem);
            IntersectClipRect(mem, r.rc_list_box.left + 2, r.rc_list_box.top + 2,
                              r.rc_list_box.right - 2, r.rc_list_box.bottom - 2);
            if (g_zc_preset_count == 0) {
                SelectObject(mem, hf_reg);
                SetTextColor(mem, th->text_dim);
                DrawTextA(mem, "No presets saved.\nClick '+ New Preset' below.",
                          -1, &r.rc_list_box, DT_CENTER | DT_VCENTER | DT_WORDBREAK | DT_NOPREFIX);
            } else {
                int vis = ((r.rc_list_box.bottom - r.rc_list_box.top) - 4) / ZC_PREF_LIST_ROW_H;
                if (vis < 1) vis = 1;
                int scroll = data ? data->scroll_offset : 0;
                bool has_sb = (g_zc_preset_count > vis);
                int row_r = has_sb ? (r.rc_list_box.right - 10) : (r.rc_list_box.right - 4);

                for (int i = scroll; i < g_zc_preset_count && (i - scroll) <= vis; ++i) {
                    int ry = r.rc_list_box.top + 2 + (i - scroll) * ZC_PREF_LIST_ROW_H;
                    RECT rr = { r.rc_list_box.left + 4, ry + 1, row_r, ry + ZC_PREF_LIST_ROW_H - 1 };
                    bool is_sel = (data && i == data->selected_idx);
                    bool is_hov = (data && data->hovered_hit == PHIT_LIST_ITEM && data->hovered_idx == i);
                    bool is_act = (i == g_zc_active_preset);

                    if (is_sel) {
                        pref_draw_round_box(mem, rr, 4,
                                            is_dark ? RGB(34, 88, 152) : RGB(24, 90, 175),
                                            th->text_accent_blue);
                    } else if (is_hov) {
                        pref_draw_round_box(mem, rr, 4,
                                            is_dark ? RGB(34, 40, 52) : RGB(230, 238, 250),
                                            is_dark ? RGB(52, 62, 78) : RGB(195, 210, 230));
                    }

                    RECT rtxt = { rr.left + 8, rr.top, rr.right - (is_act ? 58 : 6), rr.bottom };
                    SelectObject(mem, is_sel ? hf_bold : hf_reg);
                    SetTextColor(mem, is_sel ? RGB(255, 255, 255) : th->text_primary);
                    DrawTextA(mem, g_zc_presets[i].name, -1, &rtxt,
                              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

                    if (is_act) {
                        RECT rbadge = { rr.right - 52, rr.top + 4, rr.right - 4, rr.bottom - 4 };
                        COLORREF b_bg = is_sel
                            ? (is_dark ? RGB(20, 55, 102) : RGB(16, 62, 130))
                            : (is_dark ? RGB(34, 68, 44) : RGB(218, 242, 224));
                        COLORREF b_bd = is_sel ? RGB(150, 200, 255) : th->text_accent_green;
                        COLORREF b_fg = is_sel ? RGB(230, 244, 255) : th->text_accent_green;
                        pref_draw_round_box(mem, rbadge, 3, b_bg, b_bd);
                        SelectObject(mem, hf_bold);
                        SetTextColor(mem, b_fg);
                        DrawTextA(mem, "ACTIVE", -1, &rbadge, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                    }
                }

                if (has_sb) {
                    int track_t = r.rc_list_box.top + 5;
                    int track_b = r.rc_list_box.bottom - 5;
                    int track_h = track_b - track_t;
                    int thumb_h = (track_h * vis) / g_zc_preset_count;
                    if (thumb_h < 18) thumb_h = 18;
                    int max_sc = g_zc_preset_count - vis;
                    int thumb_y = track_t + ((max_sc > 0) ? ((track_h - thumb_h) * scroll) / max_sc : 0);
                    RECT rthumb = { r.rc_list_box.right - 7, thumb_y, r.rc_list_box.right - 3, thumb_y + thumb_h };
                    pref_draw_round_box(mem, rthumb, 2, th->card_border, th->card_border);
                }
            }
            RestoreDC(mem, list_sv);

            bool create_dis = (g_zc_preset_count >= ZC_MAX_PRESETS);
            pref_draw_action_btn(mem, r.rc_btn_create, "+ New Preset", 2,
                                 data && data->hovered_hit == PHIT_BTN_CREATE,
                                 data && data->pressed_hit == PHIT_BTN_CREATE,
                                 create_dis, is_dark, th, hf_bold);

            /* Right Editor Header & Recessed Panel */
            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            const char *ed_hdr = (data && data->selected_idx >= 0)
                ? "Preset Configuration (Editable)"
                : "New Preset Configuration";
            DrawTextA(mem, ed_hdr, -1, &r.rc_lbl_editor, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            pref_draw_round_box(mem, r.rc_editor_box, 5, inset_bg, th->card_border);

            /* Right Rows */
            bool has_sel = (data && data->selected_idx >= 0 && data->selected_idx < g_zc_preset_count);
            bool full_mode = data ? data->draft.full_game_mode : false;

            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            DrawTextA(mem, "Name:", -1, &r.rc_lbl_name, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            pref_draw_textbox(mem, r.rc_edit_name, data ? data->name_buf : "", "Enter preset name...",
                              data ? data->cursor_pos : 0,
                              data && data->focus_field == PREF_FOCUS_NAME,
                              data && data->caret_visible, false, is_dark, th, hf_reg);

            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            DrawTextA(mem, "Mode:", -1, &r.rc_lbl_mode, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            pref_draw_pill(mem, r.rc_mode[0], "Patch-Only", !full_mode,
                           data && data->hovered_hit == PHIT_MODE_PATCH, false, is_dark, th, hf_bold, hf_reg);
            pref_draw_pill(mem, r.rc_mode[1], "Full-Game", full_mode,
                           data && data->hovered_hit == PHIT_MODE_FULL, false, is_dark, th, hf_bold, hf_reg);

            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            DrawTextA(mem, "Resolution:", -1, &r.rc_lbl_res, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            const char *res_lbls[3] = { "640x480", "1200x675", "Custom" };
            for (int i = 0; i < 3; ++i) {
                PrefHitId hid = (PrefHitId)(PHIT_RES_640 + i);
                pref_draw_pill(mem, r.rc_res[i], res_lbls[i],
                               data && (int)data->draft.res_preset == i,
                               data && data->hovered_hit == hid,
                               full_mode, is_dark, th, hf_bold, hf_reg);
            }

            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            DrawTextA(mem, "Size (W x H):", -1, &r.rc_lbl_size, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            pref_draw_textbox(mem, r.rc_edit_w, data ? data->w_buf : "640", "W",
                              data ? data->cursor_pos : 0,
                              data && data->focus_field == PREF_FOCUS_WIDTH,
                              data && data->caret_visible, full_mode, is_dark, th, hf_reg);
            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_dim);
            DrawTextA(mem, "x", -1, &r.rc_lbl_x, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            pref_draw_textbox(mem, r.rc_edit_h, data ? data->h_buf : "480", "H",
                              data ? data->cursor_pos : 0,
                              data && data->focus_field == PREF_FOCUS_HEIGHT,
                              data && data->caret_visible, full_mode, is_dark, th, hf_reg);
            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_dim);
            DrawTextA(mem, full_mode ? "Fixed" : "px", -1, &r.rc_lbl_unit, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            DrawTextA(mem, "Ball Spheres:", -1, &r.rc_lbl_sph, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            {
                bool off_sph = data ? data->draft.official_spheres : true;
                pref_draw_pill(mem, r.rc_sph[0], "Official", off_sph,
                               data && data->hovered_hit == PHIT_SPH_OFFICIAL, full_mode, is_dark, th, hf_bold, hf_reg);
                pref_draw_pill(mem, r.rc_sph[1], "Legacy", !off_sph,
                               data && data->hovered_hit == PHIT_SPH_LEGACY, full_mode, is_dark, th, hf_bold, hf_reg);
            }

            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            DrawTextA(mem, "Components:", -1, &r.rc_lbl_comp, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            char comp_str[64];
            int total_avail = count_total_available_components();
            int checked_cnt = data ? count_checked_components(data->draft.comp_checked) : 0;
            snprintf(comp_str, sizeof(comp_str), "%d / %d active", checked_cnt, total_avail);
            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_primary);
            DrawTextA(mem, comp_str, -1, &r.rc_val_comp, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

            pref_draw_action_btn(mem, r.rc_btn_sync_main, "Sync Main", 0,
                                 data && data->hovered_hit == PHIT_BTN_LOAD_MAIN,
                                 data && data->pressed_hit == PHIT_BTN_LOAD_MAIN,
                                 false, is_dark, th, hf_reg);

            /* Right Action Buttons */
            pref_draw_action_btn(mem, r.rc_btn_save, "Save Changes", 0,
                                 data && data->hovered_hit == PHIT_BTN_SAVE,
                                 data && data->pressed_hit == PHIT_BTN_SAVE,
                                 !has_sel, is_dark, th, hf_reg);
            pref_draw_action_btn(mem, r.rc_btn_apply, "Apply Preset", 1,
                                 data && data->hovered_hit == PHIT_BTN_APPLY,
                                 data && data->pressed_hit == PHIT_BTN_APPLY,
                                 !has_sel, is_dark, th, hf_bold);
            pref_draw_action_btn(mem, r.rc_btn_delete, "Delete", 3,
                                 data && data->hovered_hit == PHIT_BTN_DELETE,
                                 data && data->pressed_hit == PHIT_BTN_DELETE,
                                 !has_sel, is_dark, th, hf_reg);

            /* Footer */
            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_dim);
            DrawTextA(mem, (data && data->footer_note[0]) ? data->footer_note : "Config: properties/zucomplexconf.ini",
                      -1, &r.rc_footer_txt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            pref_draw_action_btn(mem, r.rc_btn_close, "Close", 0,
                                 data && data->hovered_hit == PHIT_BTN_CLOSE,
                                 data && data->pressed_hit == PHIT_BTN_CLOSE,
                                 false, is_dark, th, hf_reg);

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old_bmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CLOSE:
            if (data) data->is_done = true;
            zc_modal_close_and_restore_owner(hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, ZC_PREF_CARET_TIMER);
            if (data) data->hwnd = NULL;
            break;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

void zc_show_presets_dialog(HWND parent_hwnd) {
    HINSTANCE hinst = GetModuleHandle(NULL);
    static bool s_presets_registered = false;
    if (!s_presets_registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc   = PresetsModalWndProc;
        wc.hInstance     = hinst;
        wc.lpszClassName = "ZCPatchPresetsModal";
        wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
        wc.style         = CS_DBLCLKS;
        RegisterClassA(&wc);
        s_presets_registered = true;
    }

    ZCClayPresetsLayout clay_calc;
    zc_clay_layout_presets(628, 0, g_ui_state.is_lite, &clay_calc);
    int client_w = clay_calc.dialog_width > 0 ? clay_calc.dialog_width : 628;
    int client_h = clay_calc.dialog_height > 0 ? clay_calc.dialog_height : 470;
    RECT rc_dlg = { 0, 0, client_w, client_h };
    AdjustWindowRectEx(&rc_dlg, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    int final_w = rc_dlg.right - rc_dlg.left;
    int final_h = rc_dlg.bottom - rc_dlg.top;

    HWND hwnd_owner = (parent_hwnd && IsWindow(parent_hwnd)) ? parent_hwnd : g_ui_state.hwnd;
    RECT rc_parent = {0};
    if (hwnd_owner && IsWindow(hwnd_owner)) {
        GetWindowRect(hwnd_owner, &rc_parent);
    } else {
        GetWindowRect(GetDesktopWindow(), &rc_parent);
    }
    int cx = rc_parent.left + ((rc_parent.right - rc_parent.left) - final_w) / 2;
    int cy = rc_parent.top  + ((rc_parent.bottom - rc_parent.top) - final_h) / 2;

    PrefModalData data;
    memset(&data, 0, sizeof(data));
    data.hwnd_owner = hwnd_owner;
    data.hovered_idx = -1;
    data.pressed_idx = -1;

    BOOL parent_was_enabled = TRUE;
    if (hwnd_owner && IsWindow(hwnd_owner)) {
        parent_was_enabled = IsWindowEnabled(hwnd_owner);
        if (parent_was_enabled) EnableWindow(hwnd_owner, FALSE);
    }

    HWND hdlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME, "ZCPatchPresetsModal", "Patch Presets",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        cx, cy, final_w, final_h,
        hwnd_owner, NULL, hinst, &data
    );

    MSG msg;
    while (!data.is_done && IsWindow(hdlg) && GetMessageA(&msg, NULL, 0, 0)) {
        if (data.is_done) break;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    if (hwnd_owner && IsWindow(hwnd_owner)) {
        if (parent_was_enabled && !IsWindowEnabled(hwnd_owner)) EnableWindow(hwnd_owner, TRUE);
        SetForegroundWindow(hwnd_owner);
        SetFocus(hwnd_owner);
    }
}

/* ========================================================================= */
/* Settings & Preferences Modal (100% Parity with ZuPather)                  */
/* ========================================================================= */
#define ID_SET_CHK_REMEMBER      5201
#define ID_SET_CHK_AUTOSCROLL    5202
#define ID_SET_CHK_MIN_LAUNCH    5203
#define ID_SET_COMBO_THEME       5204
#define ID_SET_COMBO_UPD         5205
#define ID_SET_CHK_AUTOAPPLY     5206
#define ID_SET_BTN_CHANGE_ZUMA   5207
#define ID_SET_COMBO_SAFEGUARD   5208
#define ID_SET_CHK_SAFE_SESS     5209
#define ID_SET_CHK_SAFE_PERM     5210
#define ID_SET_BTN_SAFE_RESET    5211
#define ID_SET_BTN_RESET_DEF     5212
#define ID_SET_BTN_CANCEL        5213
#define ID_SET_BTN_SAVE          5214

typedef struct {
    HWND hwnd;
    HWND hwnd_owner;
    HWND h_chk_remember;
    HWND h_chk_autoscroll;
    HWND h_chk_min_launch;
    HWND h_combo_theme;
    HWND h_combo_upd;
    HWND h_chk_autoapply;
    HWND h_btn_change_zuma;
    HWND h_combo_safeguard;
    HWND h_chk_safe_sess;
    HWND h_chk_safe_perm;
    HWND h_btn_safe_reset;
    HWND h_btn_reset_def;
    HWND h_btn_cancel;
    HWND h_btn_save;
    HBRUSH hbr_dlg_bg;
    HBRUSH hbr_list_bg;
    bool temp_remember_config;
    bool temp_auto_scroll;
    bool temp_min_launch;
    zc_theme_pref_t temp_theme_pref;
    zc_auto_update_mode_t temp_upd_mode;
    bool temp_auto_apply;
    char temp_zuma_dir[MAX_PATH];
    bool temp_warn_sess[ZC_SAFEGUARD_COUNT];
    bool temp_warn_perm[ZC_SAFEGUARD_COUNT];
    bool is_done;
} SettingsModalData;

static WNDPROC s_orig_settings_chk_proc = NULL;
static WNDPROC s_orig_settings_combo_proc = NULL;

static void draw_settings_themed_checkbox(HWND hwnd, HDC hdc) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    const zc_theme_colors_t *th = zc_get_theme();
    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);

    COLORREF card_bg = is_dark ? RGB(28, 32, 40) : RGB(255, 255, 255);
    HBRUSH bg_br = CreateSolidBrush(card_bg);
    FillRect(hdc, &rc, bg_br);
    DeleteObject(bg_br);

    BOOL checked = (SendMessageA(hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED);
    BOOL enabled = IsWindowEnabled(hwnd);

    int box_sz = 13;
    int box_x = 1;
    int box_y = (rc.bottom - box_sz) / 2;
    RECT rc_box = { box_x, box_y, box_x + box_sz, box_y + box_sz };

    COLORREF box_bg = enabled ? (is_dark ? RGB(36, 40, 48) : RGB(255, 255, 255))
                              : (is_dark ? RGB(26, 30, 37) : RGB(240, 242, 246));
    COLORREF box_bd = enabled ? (is_dark ? RGB(85, 95, 112) : RGB(155, 165, 180))
                              : (is_dark ? RGB(52, 58, 70) : RGB(205, 210, 220));
    HBRUSH br_box = CreateSolidBrush(box_bg);
    HPEN pen_box = CreatePen(PS_SOLID, 1, box_bd);
    HBRUSH old_b = (HBRUSH)SelectObject(hdc, br_box);
    HPEN old_p = (HPEN)SelectObject(hdc, pen_box);
    Rectangle(hdc, rc_box.left, rc_box.top, rc_box.right, rc_box.bottom);
    SelectObject(hdc, old_b);
    SelectObject(hdc, old_p);
    DeleteObject(br_box);
    DeleteObject(pen_box);

    if (checked) {
        COLORREF chk_c = enabled ? (is_dark ? RGB(97, 175, 239) : RGB(24, 90, 175))
                                 : (is_dark ? RGB(78, 108, 145) : RGB(140, 165, 200));
        HPEN pen_chk = CreatePen(PS_SOLID, 2, chk_c);
        HPEN old_cp = (HPEN)SelectObject(hdc, pen_chk);
        MoveToEx(hdc, rc_box.left + 3, rc_box.top + 6, NULL);
        LineTo(hdc, rc_box.left + 5, rc_box.top + 9);
        LineTo(hdc, rc_box.left + 10, rc_box.top + 3);
        SelectObject(hdc, old_cp);
        DeleteObject(pen_chk);
    }

    char txt[160] = {0};
    GetWindowTextA(hwnd, txt, sizeof(txt));
    RECT rc_t = { box_x + box_sz + 8, rc.top, rc.right, rc.bottom };
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, enabled ? th->text_primary : th->text_dim);
    HFONT hf = g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HFONT old_f = (HFONT)SelectObject(hdc, hf);
    DrawTextA(hdc, txt, -1, &rc_t, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_NOCLIP);
    SelectObject(hdc, old_f);
}

static LRESULT CALLBACK SettingsChkSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        draw_settings_themed_checkbox(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == BM_SETCHECK || msg == WM_ENABLE) {
        LRESULT res = s_orig_settings_chk_proc ? CallWindowProcA(s_orig_settings_chk_proc, hwnd, msg, wParam, lParam)
                                               : DefWindowProcA(hwnd, msg, wParam, lParam);
        InvalidateRect(hwnd, NULL, FALSE);
        return res;
    }
    if (msg == WM_NCDESTROY && s_orig_settings_chk_proc) {
        WNDPROC orig = s_orig_settings_chk_proc;
        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, (LONG_PTR)orig);
        return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
    }
    return s_orig_settings_chk_proc ? CallWindowProcA(s_orig_settings_chk_proc, hwnd, msg, wParam, lParam)
                                    : DefWindowProcA(hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK SettingsThemedComboSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        const zc_theme_colors_t *th = zc_get_theme();
        bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);

        COLORREF bg = is_dark ? RGB(36, 40, 48) : RGB(255, 255, 255);
        COLORREF bd = is_dark ? RGB(70, 78, 92) : RGB(190, 200, 215);
        COLORREF fg = th->text_primary;

        HBRUSH br = CreateSolidBrush(bg);
        HPEN pen = CreatePen(PS_SOLID, 1, bd);
        HBRUSH ob = (HBRUSH)SelectObject(hdc, br);
        HPEN op = (HPEN)SelectObject(hdc, pen);
        Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(br);
        DeleteObject(pen);

        int sel = (int)SendMessageA(hwnd, CB_GETCURSEL, 0, 0);
        if (sel != CB_ERR) {
            char txt[256] = {0};
            if (SendMessageA(hwnd, CB_GETLBTEXTLEN, sel, 0) < (LRESULT)sizeof(txt)) {
                SendMessageA(hwnd, CB_GETLBTEXT, sel, (LPARAM)txt);
            }
            RECT rc_text = { rc.left + 8, rc.top + 2, rc.right - 20, rc.bottom - 2 };
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, fg);
            HFONT hf = g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            HFONT old_f = (HFONT)SelectObject(hdc, hf);
            DrawTextA(hdc, txt, -1, &rc_text, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);
            SelectObject(hdc, old_f);
        }

        int div_x = rc.right - 16;
        HPEN pen_d = CreatePen(PS_SOLID, 1, bd);
        op = (HPEN)SelectObject(hdc, pen_d);
        MoveToEx(hdc, div_x, rc.top + 4, NULL);
        LineTo(hdc, div_x, rc.bottom - 4);
        SelectObject(hdc, op);
        DeleteObject(pen_d);

        int cx = rc.right - 8;
        int cy = (rc.top + rc.bottom) / 2 + 1;
        POINT pts[3] = { { cx - 4, cy - 3 }, { cx + 4, cy - 3 }, { cx, cy + 2 } };
        HBRUSH br_arr = CreateSolidBrush(th->text_secondary);
        HPEN pen_arr = CreatePen(PS_SOLID, 1, th->text_secondary);
        ob = (HBRUSH)SelectObject(hdc, br_arr);
        op = (HPEN)SelectObject(hdc, pen_arr);
        Polygon(hdc, pts, 3);
        SelectObject(hdc, ob);
        SelectObject(hdc, op);
        DeleteObject(br_arr);
        DeleteObject(pen_arr);

        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_NCDESTROY && s_orig_settings_combo_proc) {
        WNDPROC orig = s_orig_settings_combo_proc;
        SetWindowLongPtrA(hwnd, GWLP_WNDPROC, (LONG_PTR)orig);
        return CallWindowProcA(orig, hwnd, msg, wParam, lParam);
    }
    return s_orig_settings_combo_proc ? CallWindowProcA(s_orig_settings_combo_proc, hwnd, msg, wParam, lParam)
                                      : DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void settings_subclass_chk(HWND hchk) {
    if (!hchk) return;
    WNDPROC prev = (WNDPROC)SetWindowLongPtrA(hchk, GWLP_WNDPROC, (LONG_PTR)SettingsChkSubclassProc);
    if (!s_orig_settings_chk_proc) s_orig_settings_chk_proc = prev;
}

static void settings_subclass_combo(HWND hcombo) {
    if (!hcombo) return;
    WNDPROC prev = (WNDPROC)SetWindowLongPtrA(hcombo, GWLP_WNDPROC, (LONG_PTR)SettingsThemedComboSubclassProc);
    if (!s_orig_settings_combo_proc) s_orig_settings_combo_proc = prev;
}

static int settings_count_temp_muted(const SettingsModalData *data) {
    if (!data) return 0;
    int cnt = 0;
    for (int i = 0; i < ZC_SAFEGUARD_COUNT; ++i) {
        if (data->temp_warn_sess[i] || data->temp_warn_perm[i]) cnt++;
    }
    return cnt;
}

static void settings_refresh_safeguards_ui(SettingsModalData *data) {
    if (!data) return;
    int sel = (int)SendMessageA(data->h_combo_safeguard, CB_GETCURSEL, 0, 0);
    if (sel < 0 || sel >= ZC_SAFEGUARD_COUNT) sel = 0;

    bool perm = data->temp_warn_perm[sel];
    bool sess = perm || data->temp_warn_sess[sel];
    SendMessageA(data->h_chk_safe_perm, BM_SETCHECK, perm ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageA(data->h_chk_safe_sess, BM_SETCHECK, sess ? BST_CHECKED : BST_UNCHECKED, 0);
    EnableWindow(data->h_chk_safe_sess, perm ? FALSE : TRUE);

    int muted_cnt = settings_count_temp_muted(data);
    char rst_txt[48];
    if (muted_cnt > 0) snprintf(rst_txt, sizeof(rst_txt), "Reset All (%d)", muted_cnt);
    else snprintf(rst_txt, sizeof(rst_txt), "Reset All");
    SetWindowTextA(data->h_btn_safe_reset, rst_txt);
    EnableWindow(data->h_btn_safe_reset, (muted_cnt > 0) ? TRUE : FALSE);
    InvalidateRect(data->h_btn_safe_reset, NULL, FALSE);
}

static void settings_sync_controls_from_temp(SettingsModalData *data) {
    if (!data) return;
    SendMessageA(data->h_chk_remember, BM_SETCHECK, data->temp_remember_config ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageA(data->h_chk_autoscroll, BM_SETCHECK, data->temp_auto_scroll ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageA(data->h_chk_min_launch, BM_SETCHECK, data->temp_min_launch ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageA(data->h_chk_autoapply, BM_SETCHECK, data->temp_auto_apply ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageA(data->h_combo_theme, CB_SETCURSEL, (WPARAM)data->temp_theme_pref, 0);
    SendMessageA(data->h_combo_upd, CB_SETCURSEL, (WPARAM)data->temp_upd_mode, 0);
    InvalidateRect(data->h_combo_theme, NULL, FALSE);
    InvalidateRect(data->h_combo_upd, NULL, FALSE);
    settings_refresh_safeguards_ui(data);
}

static LRESULT CALLBACK SettingsModalWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsModalData *data = (SettingsModalData*)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    const zc_theme_colors_t *th = zc_get_theme();
    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTA *cs = (CREATESTRUCTA*)lParam;
            data = (SettingsModalData*)cs->lpCreateParams;
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)data);
            if (!data) return 0;
            data->hwnd = hwnd;
            update_window_theme_attributes(hwnd, is_dark);

            data->hbr_dlg_bg  = CreateSolidBrush(is_dark ? RGB(22, 24, 28) : RGB(238, 240, 244));
            data->hbr_list_bg = CreateSolidBrush(is_dark ? RGB(32, 36, 44) : RGB(255, 255, 255));

            RECT rc;
            GetClientRect(hwnd, &rc);
            ZCClayPrefLayout clay;
            zc_clay_layout_preferences(rc.right - rc.left, 0, g_ui_state.is_lite, &clay);
            HINSTANCE hi = GetModuleHandle(NULL);

            /* Card 1 Checkboxes */
            data->h_chk_remember = CreateWindowA(
                "BUTTON", "Remember last component, resolution & UI selections on startup",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                clay.rc_chk_remember.left, clay.rc_chk_remember.top,
                clay.rc_chk_remember.right - clay.rc_chk_remember.left,
                clay.rc_chk_remember.bottom - clay.rc_chk_remember.top,
                hwnd, (HMENU)(UINT_PTR)ID_SET_CHK_REMEMBER, hi, NULL
            );
            settings_subclass_chk(data->h_chk_remember);

            data->h_chk_autoscroll = CreateWindowA(
                "BUTTON", "Auto-scroll diagnostic console to bottom on new output",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                clay.rc_chk_autoscroll.left, clay.rc_chk_autoscroll.top,
                clay.rc_chk_autoscroll.right - clay.rc_chk_autoscroll.left,
                clay.rc_chk_autoscroll.bottom - clay.rc_chk_autoscroll.top,
                hwnd, (HMENU)(UINT_PTR)ID_SET_CHK_AUTOSCROLL, hi, NULL
            );
            settings_subclass_chk(data->h_chk_autoscroll);

            data->h_chk_min_launch = CreateWindowA(
                "BUTTON", "Minimize patcher automatically when launching Zuma Deluxe",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                clay.rc_chk_min_launch.left, clay.rc_chk_min_launch.top,
                clay.rc_chk_min_launch.right - clay.rc_chk_min_launch.left,
                clay.rc_chk_min_launch.bottom - clay.rc_chk_min_launch.top,
                hwnd, (HMENU)(UINT_PTR)ID_SET_CHK_MIN_LAUNCH, hi, NULL
            );
            settings_subclass_chk(data->h_chk_min_launch);

            /* Card 2 Workspace Controls */
            data->h_combo_theme = CreateWindowA(
                "COMBOBOX", "",
                WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP,
                clay.rc_combo_theme.left, clay.rc_combo_theme.top,
                clay.rc_combo_theme.right - clay.rc_combo_theme.left, 140,
                hwnd, (HMENU)(UINT_PTR)ID_SET_COMBO_THEME, hi, NULL
            );
            apply_control_dark_mode(data->h_combo_theme, is_dark);
            settings_subclass_combo(data->h_combo_theme);
            SendMessageA(data->h_combo_theme, CB_ADDSTRING, 0, (LPARAM)"Light");
            SendMessageA(data->h_combo_theme, CB_ADDSTRING, 0, (LPARAM)"Dark");
            SendMessageA(data->h_combo_theme, CB_ADDSTRING, 0, (LPARAM)"System Default");

            data->h_combo_upd = CreateWindowA(
                "COMBOBOX", "",
                WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP,
                clay.rc_combo_auto_update.left, clay.rc_combo_auto_update.top,
                clay.rc_combo_auto_update.right - clay.rc_combo_auto_update.left, 140,
                hwnd, (HMENU)(UINT_PTR)ID_SET_COMBO_UPD, hi, NULL
            );
            apply_control_dark_mode(data->h_combo_upd, is_dark);
            settings_subclass_combo(data->h_combo_upd);
            SendMessageA(data->h_combo_upd, CB_ADDSTRING, 0, (LPARAM)"Off (Manual)");
            SendMessageA(data->h_combo_upd, CB_ADDSTRING, 0, (LPARAM)"Ask on Launch");
            SendMessageA(data->h_combo_upd, CB_ADDSTRING, 0, (LPARAM)"Silent Check");

            data->h_chk_autoapply = CreateWindowA(
                "BUTTON", "Auto-apply last active patch preset on startup",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                clay.rc_chk_auto_apply_preset.left, clay.rc_chk_auto_apply_preset.top,
                clay.rc_chk_auto_apply_preset.right - clay.rc_chk_auto_apply_preset.left,
                clay.rc_chk_auto_apply_preset.bottom - clay.rc_chk_auto_apply_preset.top,
                hwnd, (HMENU)(UINT_PTR)ID_SET_CHK_AUTOAPPLY, hi, NULL
            );
            settings_subclass_chk(data->h_chk_autoapply);

            data->h_btn_change_zuma = CreateWindowA(
                "BUTTON", "Change...",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                clay.rc_btn_change_zuma.left, clay.rc_btn_change_zuma.top,
                clay.rc_btn_change_zuma.right - clay.rc_btn_change_zuma.left,
                clay.rc_btn_change_zuma.bottom - clay.rc_btn_change_zuma.top,
                hwnd, (HMENU)(UINT_PTR)ID_SET_BTN_CHANGE_ZUMA, hi, NULL
            );

            /* Card 3 Notifications & Safeguards */
            data->h_combo_safeguard = CreateWindowA(
                "COMBOBOX", "",
                WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP,
                clay.rc_safeguard_combo.left, clay.rc_safeguard_combo.top,
                clay.rc_safeguard_combo.right - clay.rc_safeguard_combo.left, 180,
                hwnd, (HMENU)(UINT_PTR)ID_SET_COMBO_SAFEGUARD, hi, NULL
            );
            apply_control_dark_mode(data->h_combo_safeguard, is_dark);
            settings_subclass_combo(data->h_combo_safeguard);
            for (int i = 0; i < ZC_SAFEGUARD_COUNT; ++i) {
                SendMessageA(data->h_combo_safeguard, CB_ADDSTRING, 0, (LPARAM)zc_safeguard_get_name(i));
            }
            SendMessageA(data->h_combo_safeguard, CB_SETCURSEL, 0, 0);

            data->h_chk_safe_sess = CreateWindowA(
                "BUTTON", "Mute this session",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                clay.rc_safeguard_chk_session.left, clay.rc_safeguard_chk_session.top,
                clay.rc_safeguard_chk_session.right - clay.rc_safeguard_chk_session.left,
                clay.rc_safeguard_chk_session.bottom - clay.rc_safeguard_chk_session.top,
                hwnd, (HMENU)(UINT_PTR)ID_SET_CHK_SAFE_SESS, hi, NULL
            );
            settings_subclass_chk(data->h_chk_safe_sess);

            data->h_chk_safe_perm = CreateWindowA(
                "BUTTON", "Mute permanently",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                clay.rc_safeguard_chk_perm.left, clay.rc_safeguard_chk_perm.top,
                clay.rc_safeguard_chk_perm.right - clay.rc_safeguard_chk_perm.left,
                clay.rc_safeguard_chk_perm.bottom - clay.rc_safeguard_chk_perm.top,
                hwnd, (HMENU)(UINT_PTR)ID_SET_CHK_SAFE_PERM, hi, NULL
            );
            settings_subclass_chk(data->h_chk_safe_perm);

            data->h_btn_safe_reset = CreateWindowA(
                "BUTTON", "Reset All",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                clay.rc_safeguard_btn_reset_all.left, clay.rc_safeguard_btn_reset_all.top,
                clay.rc_safeguard_btn_reset_all.right - clay.rc_safeguard_btn_reset_all.left,
                clay.rc_safeguard_btn_reset_all.bottom - clay.rc_safeguard_btn_reset_all.top,
                hwnd, (HMENU)(UINT_PTR)ID_SET_BTN_SAFE_RESET, hi, NULL
            );

            /* Bottom Action Buttons */
            data->h_btn_reset_def = CreateWindowA(
                "BUTTON", "Reset Defaults",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                clay.rc_btn_reset_defaults.left, clay.rc_btn_reset_defaults.top,
                clay.rc_btn_reset_defaults.right - clay.rc_btn_reset_defaults.left,
                clay.rc_btn_reset_defaults.bottom - clay.rc_btn_reset_defaults.top,
                hwnd, (HMENU)(UINT_PTR)ID_SET_BTN_RESET_DEF, hi, NULL
            );
            data->h_btn_cancel = CreateWindowA(
                "BUTTON", "Cancel",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                clay.rc_btn_cancel.left, clay.rc_btn_cancel.top,
                clay.rc_btn_cancel.right - clay.rc_btn_cancel.left,
                clay.rc_btn_cancel.bottom - clay.rc_btn_cancel.top,
                hwnd, (HMENU)(UINT_PTR)ID_SET_BTN_CANCEL, hi, NULL
            );
            data->h_btn_save = CreateWindowA(
                "BUTTON", "Save & Apply",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | BS_DEFPUSHBUTTON | WS_TABSTOP,
                clay.rc_btn_save.left, clay.rc_btn_save.top,
                clay.rc_btn_save.right - clay.rc_btn_save.left,
                clay.rc_btn_save.bottom - clay.rc_btn_save.top,
                hwnd, (HMENU)(UINT_PTR)ID_SET_BTN_SAVE, hi, NULL
            );

            settings_sync_controls_from_temp(data);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_CTLCOLORLISTBOX: {
            if (data && data->hbr_list_bg) {
                SetBkColor((HDC)wParam, is_dark ? RGB(32, 36, 44) : RGB(255, 255, 255));
                SetTextColor((HDC)wParam, th->text_primary);
                return (LRESULT)data->hbr_list_bg;
            }
            break;
        }

        case WM_MEASUREITEM: {
            MEASUREITEMSTRUCT *mis = (MEASUREITEMSTRUCT*)lParam;
            if (mis && mis->CtlType == ODT_COMBOBOX) {
                mis->itemHeight = 18;
                return TRUE;
            }
            break;
        }

        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT*)lParam;
            if (!dis) break;

            if (dis->CtlType == ODT_COMBOBOX) {
                if ((int)dis->itemID < 0) return TRUE;
                bool selected = (dis->itemState & ODS_SELECTED) != 0;
                COLORREF bg = selected
                    ? (is_dark ? RGB(45, 60, 85) : RGB(215, 230, 252))
                    : (is_dark ? RGB(32, 36, 44) : RGB(255, 255, 255));
                HBRUSH br = CreateSolidBrush(bg);
                FillRect(dis->hDC, &dis->rcItem, br);
                DeleteObject(br);

                char txt[256] = {0};
                if (SendMessageA(dis->hwndItem, CB_GETLBTEXTLEN, dis->itemID, 0) < (LRESULT)sizeof(txt)) {
                    SendMessageA(dis->hwndItem, CB_GETLBTEXT, dis->itemID, (LPARAM)txt);
                }
                RECT rt = dis->rcItem;
                rt.left += 8;
                rt.right -= 6;
                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, th->text_primary);
                HFONT hf = g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
                HFONT old_f = (HFONT)SelectObject(dis->hDC, hf);
                DrawTextA(dis->hDC, txt, -1, &rt, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);
                SelectObject(dis->hDC, old_f);
                return TRUE;
            }

            if (dis->CtlType == ODT_BUTTON) {
                bool is_primary = (dis->CtlID == ID_SET_BTN_SAVE);
                bool disabled = ((dis->itemState & ODS_DISABLED) != 0) || !IsWindowEnabled(dis->hwndItem);
                bool pressed = (dis->itemState & ODS_SELECTED) != 0;

                COLORREF bg, bd, fg;
                if (disabled) {
                    bg = is_dark ? RGB(30, 34, 42) : RGB(236, 238, 242);
                    bd = is_dark ? RGB(48, 54, 66) : RGB(210, 215, 224);
                    fg = th->text_dim;
                } else if (is_primary) {
                    bg = pressed ? (is_dark ? RGB(74, 148, 212) : RGB(18, 72, 145)) : th->text_accent_blue;
                    bd = th->text_accent_blue;
                    fg = is_dark ? RGB(12, 15, 20) : RGB(255, 255, 255);
                } else {
                    bg = pressed
                        ? (is_dark ? RGB(54, 62, 76) : RGB(222, 228, 238))
                        : (is_dark ? RGB(40, 46, 58) : RGB(246, 248, 252));
                    bd = is_dark ? RGB(70, 78, 92) : RGB(185, 195, 210);
                    fg = th->text_primary;
                }

                HBRUSH br = CreateSolidBrush(bg);
                HPEN pen = CreatePen(PS_SOLID, 1, bd);
                HBRUSH ob = (HBRUSH)SelectObject(dis->hDC, br);
                HPEN op = (HPEN)SelectObject(dis->hDC, pen);
                Rectangle(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom);
                SelectObject(dis->hDC, ob);
                SelectObject(dis->hDC, op);
                DeleteObject(br);
                DeleteObject(pen);

                char btxt[64] = {0};
                GetWindowTextA(dis->hwndItem, btxt, sizeof(btxt));
                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, fg);
                HFONT hf = is_primary
                    ? (g_ui_state.font_primary_bold ? g_ui_state.font_primary_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT))
                    : (g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
                HFONT old_f = (HFONT)SelectObject(dis->hDC, hf);
                DrawTextA(dis->hDC, btxt, -1, &dis->rcItem, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
                SelectObject(dis->hDC, old_f);
                return TRUE;
            }
            break;
        }

        case WM_COMMAND: {
            if (!data) break;
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);

            if (id == ID_SET_CHK_REMEMBER && code == BN_CLICKED) {
                data->temp_remember_config = (SendMessageA(data->h_chk_remember, BM_GETCHECK, 0, 0) == BST_CHECKED);
                return 0;
            }
            if (id == ID_SET_CHK_AUTOSCROLL && code == BN_CLICKED) {
                data->temp_auto_scroll = (SendMessageA(data->h_chk_autoscroll, BM_GETCHECK, 0, 0) == BST_CHECKED);
                return 0;
            }
            if (id == ID_SET_CHK_MIN_LAUNCH && code == BN_CLICKED) {
                data->temp_min_launch = (SendMessageA(data->h_chk_min_launch, BM_GETCHECK, 0, 0) == BST_CHECKED);
                return 0;
            }
            if (id == ID_SET_COMBO_THEME && code == CBN_SELCHANGE) {
                int s = (int)SendMessageA(data->h_combo_theme, CB_GETCURSEL, 0, 0);
                if (s >= ZC_THEME_PREF_LIGHT && s <= ZC_THEME_PREF_SYSTEM) {
                    data->temp_theme_pref = (zc_theme_pref_t)s;
                }
                return 0;
            }
            if (id == ID_SET_COMBO_UPD && code == CBN_SELCHANGE) {
                int s = (int)SendMessageA(data->h_combo_upd, CB_GETCURSEL, 0, 0);
                if (s >= ZC_AUTO_UPDATE_DISABLED && s <= ZC_AUTO_UPDATE_SILENT) {
                    data->temp_upd_mode = (zc_auto_update_mode_t)s;
                }
                return 0;
            }
            if (id == ID_SET_CHK_AUTOAPPLY && code == BN_CLICKED) {
                data->temp_auto_apply = (SendMessageA(data->h_chk_autoapply, BM_GETCHECK, 0, 0) == BST_CHECKED);
                return 0;
            }
            if (id == ID_SET_BTN_CHANGE_ZUMA && code == BN_CLICKED) {
                char picked[MAX_PATH] = {0};
                if (zc_ui_pick_folder(hwnd, data->temp_zuma_dir, picked, sizeof(picked))) {
                    snprintf(data->temp_zuma_dir, sizeof(data->temp_zuma_dir), "%s", picked);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }
            if (id == ID_SET_COMBO_SAFEGUARD && code == CBN_SELCHANGE) {
                settings_refresh_safeguards_ui(data);
                return 0;
            }
            if (id == ID_SET_CHK_SAFE_SESS && code == BN_CLICKED) {
                int sel = (int)SendMessageA(data->h_combo_safeguard, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < ZC_SAFEGUARD_COUNT && !data->temp_warn_perm[sel]) {
                    data->temp_warn_sess[sel] = (SendMessageA(data->h_chk_safe_sess, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    settings_refresh_safeguards_ui(data);
                }
                return 0;
            }
            if (id == ID_SET_CHK_SAFE_PERM && code == BN_CLICKED) {
                int sel = (int)SendMessageA(data->h_combo_safeguard, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < ZC_SAFEGUARD_COUNT) {
                    bool perm = (SendMessageA(data->h_chk_safe_perm, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    data->temp_warn_perm[sel] = perm;
                    if (perm) data->temp_warn_sess[sel] = true;
                    settings_refresh_safeguards_ui(data);
                }
                return 0;
            }
            if (id == ID_SET_BTN_SAFE_RESET && code == BN_CLICKED) {
                for (int i = 0; i < ZC_SAFEGUARD_COUNT; ++i) {
                    data->temp_warn_sess[i] = false;
                    data->temp_warn_perm[i] = false;
                }
                settings_refresh_safeguards_ui(data);
                return 0;
            }
            if (id == ID_SET_BTN_RESET_DEF && code == BN_CLICKED) {
                data->temp_remember_config = true;
                data->temp_auto_scroll = true;
                data->temp_min_launch = false;
                data->temp_theme_pref = ZC_THEME_PREF_SYSTEM;
                data->temp_upd_mode = ZC_AUTO_UPDATE_ASK;
                data->temp_auto_apply = true;
                for (int i = 0; i < ZC_SAFEGUARD_COUNT; ++i) {
                    data->temp_warn_sess[i] = false;
                    data->temp_warn_perm[i] = false;
                }
                settings_sync_controls_from_temp(data);
                return 0;
            }
            if (id == ID_SET_BTN_CANCEL && code == BN_CLICKED) {
                data->is_done = true;
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            if (id == ID_SET_BTN_SAVE && code == BN_CLICKED) {
                g_zc_pref_remember_config = data->temp_remember_config;
                g_zc_pref_auto_scroll_console = data->temp_auto_scroll;
                g_zc_pref_minimize_on_launch = data->temp_min_launch;
                g_zc_theme_pref = data->temp_theme_pref;
                g_zc_auto_update_mode = data->temp_upd_mode;
                g_zc_pref_auto_apply_preset = data->temp_auto_apply;
                for (int i = 0; i < ZC_SAFEGUARD_COUNT; ++i) {
                    g_zc_warn_session[i] = data->temp_warn_sess[i];
                    g_zc_warn_perm[i] = data->temp_warn_perm[i];
                }
                if (data->temp_zuma_dir[0] && _stricmp(data->temp_zuma_dir, g_ui_state.zuma_dir) != 0) {
                    zc_ui_set_zuma_dir(data->temp_zuma_dir);
                }
                if (data->hwnd_owner && IsWindow(data->hwnd_owner)) {
                    apply_zc_theme_preference(data->hwnd_owner, g_zc_theme_pref);
                }
                save_zc_config(g_ui_state.is_lite);
                data->is_done = true;
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            break;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            ZCClayPrefLayout clay;
            zc_clay_layout_preferences(rc.right - rc.left, 0, g_ui_state.is_lite, &clay);

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HBITMAP old_bmp = (HBITMAP)SelectObject(mem, bmp);

            COLORREF dlg_bg = is_dark ? RGB(22, 24, 28) : RGB(238, 240, 244);
            HBRUSH bg_br = CreateSolidBrush(dlg_bg);
            FillRect(mem, &rc, bg_br);
            DeleteObject(bg_br);

            SetBkMode(mem, TRANSPARENT);
            HFONT hf_bold = g_ui_state.font_primary_bold ? g_ui_state.font_primary_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            HFONT hf_reg  = g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : hf_bold;
            HFONT hf_mono = g_ui_state.font_mono_regular ? g_ui_state.font_mono_regular : hf_reg;

            /* Header */
            SelectObject(mem, hf_bold);
            SetTextColor(mem, th->text_primary);
            DrawTextA(mem, "Settings & Preferences", -1, &clay.rc_header_title,
                      DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);

            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            DrawTextA(mem, "Configure patcher behavior, workspace appearance, update mode, and safeguards.",
                      -1, &clay.rc_header_sub, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);

            /* Card 1: Patcher & Console Behavior */
            draw_zupather_settings_card(
                mem,
                clay.rc_card_behavior.left, clay.rc_card_behavior.top,
                clay.rc_card_behavior.right - clay.rc_card_behavior.left,
                clay.rc_card_behavior.bottom - clay.rc_card_behavior.top,
                "PATCHER & CONSOLE BEHAVIOR", th, is_dark, hf_bold
            );

            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_dim);
            RECT r_d1 = clay.rc_desc_remember;
            r_d1.left += 22;
            DrawTextA(mem, "Restores components, resolution, sphere mode, and toggles on startup",
                      -1, &r_d1, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);

            RECT r_d2 = clay.rc_desc_autoscroll;
            r_d2.left += 22;
            DrawTextA(mem, "Keeps diagnostic console scrolled to newest log lines during patching",
                      -1, &r_d2, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);

            RECT r_d3 = clay.rc_desc_min_launch;
            r_d3.left += 22;
            DrawTextA(mem, "Minimizes the patcher automatically when Zuma Deluxe starts",
                      -1, &r_d3, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);

            /* Card 2: Workspace & Environment */
            draw_zupather_settings_card(
                mem,
                clay.rc_card_workspace.left, clay.rc_card_workspace.top,
                clay.rc_card_workspace.right - clay.rc_card_workspace.left,
                clay.rc_card_workspace.bottom - clay.rc_card_workspace.top,
                "WORKSPACE & ENVIRONMENT", th, is_dark, hf_bold
            );

            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            DrawTextA(mem, "Theme:", -1, &clay.rc_lbl_theme, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
            DrawTextA(mem, "Auto-Update:", -1, &clay.rc_lbl_auto_update, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
            DrawTextA(mem, "Zuma Folder:", -1, &clay.rc_lbl_zuma_dir, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);

            SelectObject(mem, hf_mono);
            bool has_zdir = (data && data->temp_zuma_dir[0] != '\0');
            SetTextColor(mem, has_zdir ? th->text_accent_green : th->text_dim);
            DrawTextA(mem, has_zdir ? data->temp_zuma_dir : "(Not selected - click Change...)",
                      -1, &clay.rc_txt_zuma_dir, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_PATH_ELLIPSIS | DT_NOPREFIX);

            /* Card 3: Notifications & Safeguards */
            draw_zupather_settings_card(
                mem,
                clay.rc_card_safeguards.left, clay.rc_card_safeguards.top,
                clay.rc_card_safeguards.right - clay.rc_card_safeguards.left,
                clay.rc_card_safeguards.bottom - clay.rc_card_safeguards.top,
                "NOTIFICATIONS & SAFEGUARDS", th, is_dark, hf_bold
            );

            SelectObject(mem, hf_reg);
            SetTextColor(mem, th->text_secondary);
            DrawTextA(mem, "Safeguard Rule:", -1, &clay.rc_safeguard_label, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old_bmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CLOSE:
            if (data) data->is_done = true;
            zc_modal_close_and_restore_owner(hwnd);
            return 0;

        case WM_DESTROY:
            if (data) {
                if (data->hbr_dlg_bg)  { DeleteObject(data->hbr_dlg_bg);  data->hbr_dlg_bg = NULL; }
                if (data->hbr_list_bg) { DeleteObject(data->hbr_list_bg); data->hbr_list_bg = NULL; }
                data->hwnd = NULL;
            }
            break;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

void zc_show_preferences_dialog(HWND parent_hwnd) {
    HINSTANCE hinst = GetModuleHandle(NULL);
    static bool s_settings_registered = false;
    if (!s_settings_registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc   = SettingsModalWndProc;
        wc.hInstance     = hinst;
        wc.lpszClassName = "ZCSettingsPreferencesModal";
        wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
        RegisterClassA(&wc);
        s_settings_registered = true;
    }

    ZCClayPrefLayout clay_calc;
    zc_clay_layout_preferences(528, 0, g_ui_state.is_lite, &clay_calc);
    int client_w = clay_calc.dialog_width > 0 ? clay_calc.dialog_width : 528;
    int client_h = clay_calc.dialog_height > 0 ? clay_calc.dialog_height : 480;
    RECT rc_dlg = { 0, 0, client_w, client_h };
    AdjustWindowRectEx(&rc_dlg, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    int final_w = rc_dlg.right - rc_dlg.left;
    int final_h = rc_dlg.bottom - rc_dlg.top;

    HWND hwnd_owner = (parent_hwnd && IsWindow(parent_hwnd)) ? parent_hwnd : g_ui_state.hwnd;
    RECT rc_parent = {0};
    if (hwnd_owner && IsWindow(hwnd_owner)) {
        GetWindowRect(hwnd_owner, &rc_parent);
    } else {
        GetWindowRect(GetDesktopWindow(), &rc_parent);
    }
    int cx = rc_parent.left + ((rc_parent.right - rc_parent.left) - final_w) / 2;
    int cy = rc_parent.top  + ((rc_parent.bottom - rc_parent.top) - final_h) / 2;

    SettingsModalData data;
    memset(&data, 0, sizeof(data));
    data.hwnd_owner = hwnd_owner;
    data.temp_remember_config = g_zc_pref_remember_config;
    data.temp_auto_scroll = g_zc_pref_auto_scroll_console;
    data.temp_min_launch = g_zc_pref_minimize_on_launch;
    data.temp_theme_pref = g_zc_theme_pref;
    data.temp_upd_mode = g_zc_auto_update_mode;
    data.temp_auto_apply = g_zc_pref_auto_apply_preset;
    snprintf(data.temp_zuma_dir, sizeof(data.temp_zuma_dir), "%s", g_ui_state.zuma_dir);
    for (int i = 0; i < ZC_SAFEGUARD_COUNT; ++i) {
        data.temp_warn_sess[i] = g_zc_warn_session[i];
        data.temp_warn_perm[i] = g_zc_warn_perm[i];
    }

    BOOL parent_was_enabled = TRUE;
    if (hwnd_owner && IsWindow(hwnd_owner)) {
        parent_was_enabled = IsWindowEnabled(hwnd_owner);
        if (parent_was_enabled) EnableWindow(hwnd_owner, FALSE);
    }

    HWND hdlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME, "ZCSettingsPreferencesModal", "Settings & Preferences",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        cx, cy, final_w, final_h,
        hwnd_owner, NULL, hinst, &data
    );

    MSG msg;
    while (!data.is_done && IsWindow(hdlg) && GetMessageA(&msg, NULL, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            if ((data.h_combo_theme && SendMessageA(data.h_combo_theme, CB_GETDROPPEDSTATE, 0, 0)) ||
                (data.h_combo_upd && SendMessageA(data.h_combo_upd, CB_GETDROPPEDSTATE, 0, 0)) ||
                (data.h_combo_safeguard && SendMessageA(data.h_combo_safeguard, CB_GETDROPPEDSTATE, 0, 0))) {
                SendMessageA(data.h_combo_theme, CB_SHOWDROPDOWN, FALSE, 0);
                SendMessageA(data.h_combo_upd, CB_SHOWDROPDOWN, FALSE, 0);
                SendMessageA(data.h_combo_safeguard, CB_SHOWDROPDOWN, FALSE, 0);
                continue;
            }
            data.is_done = true;
            zc_modal_close_and_restore_owner(hdlg);
            break;
        }
        if (data.is_done) break;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    if (hwnd_owner && IsWindow(hwnd_owner)) {
        if (parent_was_enabled && !IsWindowEnabled(hwnd_owner)) EnableWindow(hwnd_owner, TRUE);
        SetForegroundWindow(hwnd_owner);
        SetFocus(hwnd_owner);
    }
}

/* =========================================================================
 * GAME FOLDER PATH MODAL DIALOG
 * ========================================================================= */
#define ID_DIR_EDIT_PATH    6101
#define ID_DIR_BTN_APPLY    6102
#define ID_DIR_BTN_CLEAR    6103
#define ID_DIR_BTN_CANCEL   6104

typedef struct {
    HWND hwnd;
    HWND hwnd_owner;
    HWND h_edit;
    HWND h_btn_apply;
    HWND h_btn_clear;
    HWND h_btn_cancel;
    WNDPROC orig_edit_proc;
    HBRUSH hbr_dlg_bg;
    HBRUSH hbr_edit_bg;
    RECT rc_input_box;
    char *out_dir;
    size_t out_sz;
    bool applied;
    bool is_done;
} DirPathModalData;

static LRESULT CALLBACK DirPathEditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    HWND hdlg = GetParent(hwnd);
    DirPathModalData *data = hdlg ? (DirPathModalData*)GetWindowLongPtrA(hdlg, GWLP_USERDATA) : NULL;

    if (msg == WM_KEYDOWN) {
        if (wParam == VK_RETURN) {
            if (hdlg) PostMessageA(hdlg, WM_COMMAND, MAKEWPARAM(ID_DIR_BTN_APPLY, BN_CLICKED), (LPARAM)hwnd);
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            if (hdlg) PostMessageA(hdlg, WM_COMMAND, MAKEWPARAM(ID_DIR_BTN_CANCEL, BN_CLICKED), (LPARAM)hwnd);
            return 0;
        }
        if (wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            SendMessageA(hwnd, EM_SETSEL, 0, -1);
            return 0;
        }
    } else if (msg == WM_CHAR) {
        if (wParam == '\r' || wParam == '\n' || wParam == VK_ESCAPE || wParam == 0x01) {
            return 0;
        }
    }

    if (data && data->orig_edit_proc) {
        return CallWindowProcA(data->orig_edit_proc, hwnd, msg, wParam, lParam);
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void dir_path_commit_apply(DirPathModalData *data, HWND hwnd) {
    if (!data || !data->out_dir || data->out_sz == 0) {
        if (data) data->is_done = true;
        zc_modal_close_and_restore_owner(hwnd);
        return;
    }

    char raw[MAX_PATH * 2];
    memset(raw, 0, sizeof(raw));
    if (data->h_edit && IsWindow(data->h_edit)) {
        GetWindowTextA(data->h_edit, raw, (int)sizeof(raw));
    }

    char *p = raw;
    while (*p && isspace((unsigned char)*p)) p++;
    size_t len = strlen(p);
    while (len > 0 && isspace((unsigned char)p[len - 1])) {
        p[--len] = '\0';
    }
    if (len >= 2 && p[0] == '"' && p[len - 1] == '"') {
        p[len - 1] = '\0';
        p++;
        while (*p && isspace((unsigned char)*p)) p++;
        len = strlen(p);
        while (len > 0 && isspace((unsigned char)p[len - 1])) {
            p[--len] = '\0';
        }
    }

    snprintf(data->out_dir, data->out_sz, "%s", p);
    data->applied = true;
    data->is_done = true;
    zc_modal_close_and_restore_owner(hwnd);
}

static LRESULT CALLBACK DirPathModalWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    DirPathModalData *data = (DirPathModalData*)GetWindowLongPtrA(hwnd, GWLP_USERDATA);
    const zc_theme_colors_t *th = zc_get_theme();
    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTA *cs = (CREATESTRUCTA*)lParam;
            data = (DirPathModalData*)cs->lpCreateParams;
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)data);
            if (!data) return 0;
            data->hwnd = hwnd;
            update_window_theme_attributes(hwnd, is_dark);

            COLORREF dlg_bg = is_dark ? RGB(22, 24, 28) : RGB(238, 240, 244);
            COLORREF edit_bg = is_dark ? RGB(20, 22, 27) : RGB(255, 255, 255);
            data->hbr_dlg_bg = CreateSolidBrush(dlg_bg);
            data->hbr_edit_bg = CreateSolidBrush(edit_bg);

            RECT rc;
            GetClientRect(hwnd, &rc);
            int cw = rc.right - rc.left;
            if (cw <= 0) cw = 440;

            data->rc_input_box.left = 20;
            data->rc_input_box.top = 50;
            data->rc_input_box.right = cw - 20;
            data->rc_input_box.bottom = 84;

            HFONT hf_mono = g_ui_state.font_mono_regular
                ? g_ui_state.font_mono_regular
                : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
            int edit_h = 18;
            HDC hdc_tmp = GetDC(hwnd);
            if (hdc_tmp) {
                HFONT old_f = (HFONT)SelectObject(hdc_tmp, hf_mono);
                TEXTMETRICA tm;
                if (GetTextMetricsA(hdc_tmp, &tm) && tm.tmHeight > 0) {
                    edit_h = tm.tmHeight + 2;
                    if (edit_h > 26) edit_h = 26;
                }
                SelectObject(hdc_tmp, old_f);
                ReleaseDC(hwnd, hdc_tmp);
            }
            int box_h = data->rc_input_box.bottom - data->rc_input_box.top;
            int edit_y = data->rc_input_box.top + (box_h - edit_h) / 2;

            HINSTANCE hi = GetModuleHandle(NULL);
            data->h_edit = CreateWindowExA(
                0, "EDIT", data->out_dir ? data->out_dir : "",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                data->rc_input_box.left + 10, edit_y,
                (data->rc_input_box.right - data->rc_input_box.left) - 20, edit_h,
                hwnd, (HMENU)(UINT_PTR)ID_DIR_EDIT_PATH, hi, NULL
            );
            SendMessageA(data->h_edit, WM_SETFONT, (WPARAM)hf_mono, TRUE);
            SendMessageA(data->h_edit, EM_LIMITTEXT, MAX_PATH - 1, 0);
            data->orig_edit_proc = (WNDPROC)SetWindowLongPtrA(
                data->h_edit, GWLP_WNDPROC, (LONG_PTR)DirPathEditSubclassProc
            );

            int gap = 11;
            int total_w = cw - 40;
            int bw = (total_w - 2 * gap) / 3;
            int by = 102;
            int bh = 32;

            data->h_btn_apply = CreateWindowA(
                "BUTTON", "Apply",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | BS_DEFPUSHBUTTON | WS_TABSTOP,
                20, by, bw, bh,
                hwnd, (HMENU)(UINT_PTR)ID_DIR_BTN_APPLY, hi, NULL
            );
            data->h_btn_clear = CreateWindowA(
                "BUTTON", "Clear",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                20 + bw + gap, by, bw, bh,
                hwnd, (HMENU)(UINT_PTR)ID_DIR_BTN_CLEAR, hi, NULL
            );
            data->h_btn_cancel = CreateWindowA(
                "BUTTON", "Cancel",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                20 + (bw + gap) * 2, by, total_w - (bw + gap) * 2, bh,
                hwnd, (HMENU)(UINT_PTR)ID_DIR_BTN_CANCEL, hi, NULL
            );

            SetFocus(data->h_edit);
            int cur_len = GetWindowTextLengthA(data->h_edit);
            SendMessageA(data->h_edit, EM_SETSEL, cur_len, cur_len);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_CTLCOLOREDIT: {
            if (data && data->hbr_edit_bg) {
                SetBkColor((HDC)wParam, is_dark ? RGB(20, 22, 27) : RGB(255, 255, 255));
                SetTextColor((HDC)wParam, th->text_primary);
                return (LRESULT)data->hbr_edit_bg;
            }
            break;
        }

        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT*)lParam;
            if (!dis || dis->CtlType != ODT_BUTTON) break;

            bool is_primary = (dis->CtlID == ID_DIR_BTN_APPLY);
            bool pressed = (dis->itemState & ODS_SELECTED) != 0;

            COLORREF bg, bd, fg;
            if (is_primary) {
                bg = pressed ? (is_dark ? RGB(74, 148, 212) : RGB(18, 72, 145)) : th->text_accent_blue;
                bd = th->text_accent_blue;
                fg = is_dark ? RGB(12, 15, 20) : RGB(255, 255, 255);
            } else {
                bg = pressed
                    ? (is_dark ? RGB(54, 62, 76) : RGB(222, 228, 238))
                    : (is_dark ? RGB(40, 46, 58) : RGB(246, 248, 252));
                bd = is_dark ? RGB(70, 78, 92) : RGB(185, 195, 210);
                fg = th->text_primary;
            }

            HBRUSH clear_br = CreateSolidBrush(is_dark ? RGB(22, 24, 28) : RGB(238, 240, 244));
            FillRect(dis->hDC, &dis->rcItem, clear_br);
            DeleteObject(clear_br);

            HBRUSH br = CreateSolidBrush(bg);
            HPEN pen = CreatePen(PS_SOLID, 1, bd);
            HBRUSH ob = (HBRUSH)SelectObject(dis->hDC, br);
            HPEN op = (HPEN)SelectObject(dis->hDC, pen);
            RoundRect(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom, 6, 6);
            SelectObject(dis->hDC, ob);
            SelectObject(dis->hDC, op);
            DeleteObject(br);
            DeleteObject(pen);

            char btxt[64] = {0};
            GetWindowTextA(dis->hwndItem, btxt, sizeof(btxt));
            SetBkMode(dis->hDC, TRANSPARENT);
            SetTextColor(dis->hDC, fg);
            HFONT hf = is_primary
                ? (g_ui_state.font_primary_bold ? g_ui_state.font_primary_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT))
                : (g_ui_state.font_primary_regular ? g_ui_state.font_primary_regular : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            HFONT old_f = (HFONT)SelectObject(dis->hDC, hf);
            DrawTextA(dis->hDC, btxt, -1, &dis->rcItem, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
            SelectObject(dis->hDC, old_f);
            return TRUE;
        }

        case WM_COMMAND: {
            if (!data) break;
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == ID_DIR_BTN_APPLY && code == BN_CLICKED) {
                dir_path_commit_apply(data, hwnd);
                return 0;
            }
            if (id == ID_DIR_BTN_CLEAR && code == BN_CLICKED) {
                if (data->h_edit && IsWindow(data->h_edit)) {
                    SetWindowTextA(data->h_edit, "");
                    SetFocus(data->h_edit);
                }
                return 0;
            }
            if (id == ID_DIR_BTN_CANCEL && code == BN_CLICKED) {
                data->applied = false;
                data->is_done = true;
                zc_modal_close_and_restore_owner(hwnd);
                return 0;
            }
            break;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HBITMAP old_bmp = (HBITMAP)SelectObject(mem, bmp);

            COLORREF dlg_bg = is_dark ? RGB(22, 24, 28) : RGB(238, 240, 244);
            HBRUSH bg_br = CreateSolidBrush(dlg_bg);
            FillRect(mem, &rc, bg_br);
            DeleteObject(bg_br);

            SetBkMode(mem, TRANSPARENT);
            HFONT hf_title = g_ui_state.font_title_bold
                ? g_ui_state.font_title_bold
                : (g_ui_state.font_primary_bold ? g_ui_state.font_primary_bold : (HFONT)GetStockObject(DEFAULT_GUI_FONT));
            SelectObject(mem, hf_title);
            SetTextColor(mem, th->text_accent_blue);
            RECT rc_title = { 20, 14, rc.right - 20, 42 };
            DrawTextA(mem, "Game Folder Path", -1, &rc_title, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);

            if (data) {
                COLORREF edit_bg = is_dark ? RGB(20, 22, 27) : RGB(255, 255, 255);
                HBRUSH br_box = CreateSolidBrush(edit_bg);
                HPEN pen_box = CreatePen(PS_SOLID, 1, th->text_accent_blue);
                HBRUSH ob = (HBRUSH)SelectObject(mem, br_box);
                HPEN op = (HPEN)SelectObject(mem, pen_box);
                RoundRect(mem, data->rc_input_box.left, data->rc_input_box.top,
                          data->rc_input_box.right, data->rc_input_box.bottom, 6, 6);
                SelectObject(mem, ob);
                SelectObject(mem, op);
                DeleteObject(br_box);
                DeleteObject(pen_box);
            }

            BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old_bmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CLOSE:
            if (data) {
                data->applied = false;
                data->is_done = true;
            }
            zc_modal_close_and_restore_owner(hwnd);
            return 0;

        case WM_DESTROY:
            if (data) {
                if (data->h_edit && IsWindow(data->h_edit) && data->orig_edit_proc) {
                    SetWindowLongPtrA(data->h_edit, GWLP_WNDPROC, (LONG_PTR)data->orig_edit_proc);
                    data->orig_edit_proc = NULL;
                }
                if (data->hbr_dlg_bg)  { DeleteObject(data->hbr_dlg_bg);  data->hbr_dlg_bg = NULL; }
                if (data->hbr_edit_bg) { DeleteObject(data->hbr_edit_bg); data->hbr_edit_bg = NULL; }
                data->hwnd = NULL;
            }
            break;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

bool zc_show_dir_path_dialog(HWND parent_hwnd, const char *cur_dir, char *out_dir, size_t out_sz) {
    if (!out_dir || out_sz == 0) return false;
    snprintf(out_dir, out_sz, "%s", cur_dir ? cur_dir : "");

    HINSTANCE hinst = GetModuleHandle(NULL);
    static bool s_dir_modal_registered = false;
    if (!s_dir_modal_registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc   = DirPathModalWndProc;
        wc.hInstance     = hinst;
        wc.lpszClassName = "ZCGameFolderPathModal";
        wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
        wc.hIcon         = LoadIconA(hinst, MAKEINTRESOURCEA(101));
        RegisterClassA(&wc);
        s_dir_modal_registered = true;
    }

    int client_w = 440;
    int client_h = 154;
    RECT rc_dlg = { 0, 0, client_w, client_h };
    AdjustWindowRectEx(&rc_dlg, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    int final_w = rc_dlg.right - rc_dlg.left;
    int final_h = rc_dlg.bottom - rc_dlg.top;

    HWND hwnd_owner = (parent_hwnd && IsWindow(parent_hwnd)) ? parent_hwnd : g_ui_state.hwnd;
    RECT rc_parent = {0};
    if (hwnd_owner && IsWindow(hwnd_owner)) {
        GetWindowRect(hwnd_owner, &rc_parent);
    } else {
        GetWindowRect(GetDesktopWindow(), &rc_parent);
    }
    int cx = rc_parent.left + ((rc_parent.right - rc_parent.left) - final_w) / 2;
    int cy = rc_parent.top  + ((rc_parent.bottom - rc_parent.top) - final_h) / 2;

    DirPathModalData data;
    memset(&data, 0, sizeof(data));
    data.hwnd_owner = hwnd_owner;
    data.out_dir = out_dir;
    data.out_sz = out_sz;

    BOOL parent_was_enabled = TRUE;
    if (hwnd_owner && IsWindow(hwnd_owner)) {
        parent_was_enabled = IsWindowEnabled(hwnd_owner);
        if (parent_was_enabled) EnableWindow(hwnd_owner, FALSE);
    }

    HWND hdlg = CreateWindowExA(
        WS_EX_DLGMODALFRAME, "ZCGameFolderPathModal", "Game Folder Path",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        cx, cy, final_w, final_h,
        hwnd_owner, NULL, hinst, &data
    );

    MSG msg;
    while (!data.is_done && IsWindow(hdlg) && GetMessageA(&msg, NULL, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            data.applied = false;
            data.is_done = true;
            zc_modal_close_and_restore_owner(hdlg);
            break;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            HWND h_foc = GetFocus();
            if (h_foc == data.h_btn_clear) {
                SendMessageA(hdlg, WM_COMMAND, MAKEWPARAM(ID_DIR_BTN_CLEAR, BN_CLICKED), (LPARAM)h_foc);
                continue;
            }
            if (h_foc == data.h_btn_cancel) {
                SendMessageA(hdlg, WM_COMMAND, MAKEWPARAM(ID_DIR_BTN_CANCEL, BN_CLICKED), (LPARAM)h_foc);
                continue;
            }
            SendMessageA(hdlg, WM_COMMAND, MAKEWPARAM(ID_DIR_BTN_APPLY, BN_CLICKED), (LPARAM)h_foc);
            continue;
        }
        if (data.is_done) break;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    if (hwnd_owner && IsWindow(hwnd_owner)) {
        if (parent_was_enabled && !IsWindowEnabled(hwnd_owner)) EnableWindow(hwnd_owner, TRUE);
        SetForegroundWindow(hwnd_owner);
        SetFocus(hwnd_owner);
    }

    return data.applied;
}
