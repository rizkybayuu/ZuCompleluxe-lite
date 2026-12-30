#include "zc_pe_patcher.h"
#include "zc_pe_core.h"
#include "zc_pe_upx.h"
#include "zc_site_resolver.h"
#include "zc_pe_stages.h"
#include "zc_pe_verifier.h"
#include "zc_asset_patcher.h"
#include "zc_config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void default_logger(const char *msg) {
    printf("%s\n", msg);
    fflush(stdout);
}

static bool ensure_directory_exists(const char *dir_path) {
    if (!dir_path || !*dir_path) return false;
    char tmp[MAX_PATH];
    strncpy(tmp, dir_path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';

    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '\\' || *p == '/') {
            char c = *p;
            *p = '\0';
            CreateDirectoryA(tmp, NULL);
            *p = c;
        }
    }
    CreateDirectoryA(tmp, NULL);
    return (GetFileAttributesA(dir_path) != INVALID_FILE_ATTRIBUTES);
}

static bool path_matches_dir_prefix(const char *path, const char *prefix) {
    if (!path || !prefix || !*prefix) return false;
    size_t plen = strlen(prefix);
    while (plen > 0 && (prefix[plen - 1] == '\\' || prefix[plen - 1] == '/')) {
        plen--;
    }
    if (plen == 0) return false;
    if (_strnicmp(path, prefix, plen) != 0) return false;
    return (path[plen] == '\0' || path[plen] == '\\' || path[plen] == '/');
}

bool zc_is_process_elevated(void) {
    HANDLE hToken = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        return false;
    }
    TOKEN_ELEVATION elev;
    elev.TokenIsElevated = 0;
    DWORD cb = 0;
    BOOL ok = GetTokenInformation(hToken, TokenElevation, &elev, sizeof(elev), &cb);
    CloseHandle(hToken);
    return (ok && elev.TokenIsElevated != 0);
}

bool zc_is_protected_system_path(const char *dir_path) {
    if (!dir_path || !*dir_path) return false;

    char norm[MAX_PATH];
    size_t n = 0;
    for (size_t i = 0; dir_path[i] && n + 1 < sizeof(norm); ++i) {
        char c = dir_path[i];
        norm[n++] = (c == '/') ? '\\' : c;
    }
    norm[n] = '\0';
    while (n > 3 && norm[n - 1] == '\\') {
        norm[--n] = '\0';
    }

    static const char *const env_vars[] = {
        "ProgramFiles",
        "ProgramFiles(x86)",
        "ProgramW6432",
        "SystemRoot"
    };
    for (size_t i = 0; i < sizeof(env_vars) / sizeof(env_vars[0]); ++i) {
        char env_dir[MAX_PATH] = {0};
        DWORD len = GetEnvironmentVariableA(env_vars[i], env_dir, sizeof(env_dir));
        if (len > 0 && len < sizeof(env_dir)) {
            if (path_matches_dir_prefix(norm, env_dir)) {
                return true;
            }
        }
    }

    if (n >= 3 && norm[1] == ':') {
        if (path_matches_dir_prefix(norm + 1, ":\\Program Files") ||
            path_matches_dir_prefix(norm + 1, ":\\Program Files (x86)") ||
            path_matches_dir_prefix(norm + 1, ":\\Windows")) {
            return true;
        }
    }
    return false;
}

bool zc_check_dir_writable(const char *dir_path, const char *exe_name, DWORD *out_win32_err) {
    if (out_win32_err) *out_win32_err = 0;
    if (!dir_path || !*dir_path) {
        if (out_win32_err) *out_win32_err = ERROR_INVALID_PARAMETER;
        return false;
    }

    char probe_path[MAX_PATH];
    snprintf(probe_path, sizeof(probe_path), "%s\\.zc_write_probe_%lu.tmp",
             dir_path, (unsigned long)GetCurrentProcessId());
    HANDLE hProbe = CreateFileA(probe_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (hProbe == INVALID_HANDLE_VALUE) {
        if (out_win32_err) *out_win32_err = GetLastError();
        return false;
    }
    CloseHandle(hProbe);

    if (exe_name && *exe_name) {
        char exe_path[MAX_PATH];
        snprintf(exe_path, sizeof(exe_path), "%s\\%s", dir_path, exe_name);
        DWORD attr = GetFileAttributesA(exe_path);
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            HANDLE hExe = CreateFileA(exe_path, GENERIC_READ | GENERIC_WRITE,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, NULL);
            if (hExe == INVALID_HANDLE_VALUE) {
                DWORD err = GetLastError();
                if (err == ERROR_ACCESS_DENIED) {
                    if (out_win32_err) *out_win32_err = err;
                    return false;
                }
            } else {
                CloseHandle(hExe);
            }
        }
    }
    return true;
}

static bool is_valid_pe32_exe(const char *file_path) {
    FILE *f = fopen(file_path, "rb");
    if (!f) return false;

    IMAGE_DOS_HEADER dos;
    if (fread(&dos, sizeof(dos), 1, f) != 1 || dos.e_magic != 0x5A4D) {
        fclose(f);
        return false;
    }

    if (fseek(f, dos.e_lfanew, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }

    DWORD nt_sig = 0;
    if (fread(&nt_sig, sizeof(nt_sig), 1, f) != 1 || nt_sig != 0x00004550) {
        fclose(f);
        return false;
    }

    IMAGE_FILE_HEADER fh;
    if (fread(&fh, sizeof(fh), 1, f) != 1 || fh.Machine != 0x014C) { // Must be 32-bit x86
        fclose(f);
        return false;
    }

    fclose(f);
    return true;
}

bool zc_is_valid_zuma_dir(const char *dir_path, char *out_exe_name, size_t out_exe_len) {
    if (!dir_path || !*dir_path) return false;

    // 1. Check for core Zuma Deluxe assets and folder structure
    char test_path[MAX_PATH];

    snprintf(test_path, sizeof(test_path), "%s\\images", dir_path);
    DWORD attr_img = GetFileAttributesA(test_path);
    bool has_images = (attr_img != INVALID_FILE_ATTRIBUTES && (attr_img & FILE_ATTRIBUTE_DIRECTORY));

    snprintf(test_path, sizeof(test_path), "%s\\sounds", dir_path);
    DWORD attr_snd = GetFileAttributesA(test_path);
    bool has_sounds = (attr_snd != INVALID_FILE_ATTRIBUTES && (attr_snd & FILE_ATTRIBUTE_DIRECTORY));

    snprintf(test_path, sizeof(test_path), "%s\\properties", dir_path);
    DWORD attr_prop = GetFileAttributesA(test_path);
    bool has_prop = (attr_prop != INVALID_FILE_ATTRIBUTES && (attr_prop & FILE_ATTRIBUTE_DIRECTORY));

    snprintf(test_path, sizeof(test_path), "%s\\levels", dir_path);
    DWORD attr_lvl = GetFileAttributesA(test_path);
    bool has_levels = (attr_lvl != INVALID_FILE_ATTRIBUTES && (attr_lvl & FILE_ATTRIBUTE_DIRECTORY));

    snprintf(test_path, sizeof(test_path), "%s\\data", dir_path);
    DWORD attr_data = GetFileAttributesA(test_path);
    bool has_data = (attr_data != INVALID_FILE_ATTRIBUTES && (attr_data & FILE_ATTRIBUTE_DIRECTORY));

    bool has_game_assets = has_images && (has_sounds || has_prop || has_levels || has_data);
    if (!has_game_assets) {
        return false;
    }

    // 2. Fast-path check for standard known Zuma executables
    const char *common_exes[] = {
        "Zuma.exe",
        "zuma.exe",
        "Zuma Deluxe.exe",
        "Zuma-Deluxe.exe",
        "ZumaDeluxe.exe",
        "popcapgame1.exe",
        "popcap-zuma.exe"
    };

    for (size_t i = 0; i < sizeof(common_exes) / sizeof(common_exes[0]); ++i) {
        snprintf(test_path, sizeof(test_path), "%s\\%s", dir_path, common_exes[i]);
        DWORD attrs = GetFileAttributesA(test_path);
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            if (is_valid_pe32_exe(test_path)) {
                if (out_exe_name && out_exe_len > 0) {
                    strncpy(out_exe_name, common_exes[i], out_exe_len - 1);
                    out_exe_name[out_exe_len - 1] = '\0';
                }
                return true;
            }
        }
    }

    // 3. Deep scan for any .exe in the directory whose name matches Zuma variants
    char search_pattern[MAX_PATH];
    snprintf(search_pattern, sizeof(search_pattern), "%s\\*.exe", dir_path);

    WIN32_FIND_DATAA fd;
    HANDLE hFind = FindFirstFileA(search_pattern, &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;

            // Ignore patchers, uninstallers, and setup binaries
            if (_stricmp(fd.cFileName, "ZuCompleluxe.exe") == 0 ||
                _stricmp(fd.cFileName, "ZuCompleluxe-lite.exe") == 0 ||
                _stricmp(fd.cFileName, "ZuPather.exe") == 0 ||
                _stricmp(fd.cFileName, "unins000.exe") == 0 ||
                _stricmp(fd.cFileName, "uninstall.exe") == 0 ||
                _stricmp(fd.cFileName, "setup.exe") == 0) {
                continue;
            }

            char lower_name[MAX_PATH];
            strncpy(lower_name, fd.cFileName, sizeof(lower_name) - 1);
            lower_name[sizeof(lower_name) - 1] = '\0';
            for (char *p = lower_name; *p; ++p) {
                if (*p >= 'A' && *p <= 'Z') *p = (char)(*p + ('a' - 'A'));
            }

            if (strstr(lower_name, "zuma") || strstr(lower_name, "popcap")) {
                snprintf(test_path, sizeof(test_path), "%s\\%s", dir_path, fd.cFileName);
                if (is_valid_pe32_exe(test_path)) {
                    FindClose(hFind);
                    if (out_exe_name && out_exe_len > 0) {
                        strncpy(out_exe_name, fd.cFileName, out_exe_len - 1);
                        out_exe_name[out_exe_len - 1] = '\0';
                    }
                    return true;
                }
            }
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }

    return false;
}

bool zc_is_already_patched(const char *dir_path) {
    if (!dir_path || !*dir_path) return false;

    char exe_name[MAX_PATH] = "Zuma.exe";
    if (!zc_is_valid_zuma_dir(dir_path, exe_name, sizeof(exe_name))) {
        return false;
    }

    char exe_path[MAX_PATH];
    snprintf(exe_path, sizeof(exe_path), "%s\\%s", dir_path, exe_name);

    zc_pe_t pe;
    if (!zc_pe_load(exe_path, &pe)) return false;

    bool patched = (zc_pe_find_section(&pe, ".zdata") != NULL) ||
                   (zc_pe_find_section(&pe, ".zldr")  != NULL);
    zc_pe_free(&pe);
    return patched;
}

static void remove_directory_recursive(const char *dir_path) {
    if (!dir_path || !*dir_path) return;
    char search[MAX_PATH];
    snprintf(search, sizeof(search), "%s\\*", dir_path);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(fd.cFileName, ".") != 0 && strcmp(fd.cFileName, "..") != 0) {
                char fpath[MAX_PATH];
                snprintf(fpath, sizeof(fpath), "%s\\%s", dir_path, fd.cFileName);
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    remove_directory_recursive(fpath);
                } else {
                    SetFileAttributesA(fpath, FILE_ATTRIBUTE_NORMAL);
                    DeleteFileA(fpath);
                }
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    SetFileAttributesA(dir_path, FILE_ATTRIBUTE_NORMAL);
    RemoveDirectoryA(dir_path);
}

bool zc_restore_vanilla(const char *target_zuma_dir, zc_log_fn logger) {
    if (!logger) logger = default_logger;
    if (!target_zuma_dir || !*target_zuma_dir) {
        logger("[ERROR] Target directory is empty.");
        return false;
    }

    char exe_name[MAX_PATH] = "Zuma.exe";
    zc_is_valid_zuma_dir(target_zuma_dir, exe_name, sizeof(exe_name));

    DWORD perm_err = 0;
    if (!zc_check_dir_writable(target_zuma_dir, exe_name, &perm_err)) {
        char err_line[600];
        if (!zc_is_process_elevated() && (perm_err == ERROR_ACCESS_DENIED || zc_is_protected_system_path(target_zuma_dir))) {
            snprintf(err_line, sizeof(err_line),
                     "[ERROR] Access denied writing to target folder (Win32 error %lu). "
                     "If Zuma Deluxe is in C:\\Program Files or C:\\Program Files (x86), please run ZuCompleluxe as Administrator "
                     "(right-click -> Run as administrator) or move the game folder outside Program Files.",
                     (unsigned long)perm_err);
        } else {
            snprintf(err_line, sizeof(err_line),
                     "[ERROR] Cannot write to target folder or %s (Win32 error %lu). "
                     "Check folder permissions or read-only attributes.",
                     exe_name, (unsigned long)perm_err);
        }
        logger(err_line);
        return false;
    }

    const char *bak_candidates[] = {
        "%s\\bak\\%s",
        "%s\\bak\\Zuma.exe",
        "%s\\modules\\bak\\%s",
        "%s\\modules\\bak\\Zuma.exe",
        "%s\\%s.bak",
        "%s\\Zuma.exe.bak"
    };
    char bak_path[MAX_PATH] = {0};
    for (size_t i = 0; i < sizeof(bak_candidates) / sizeof(bak_candidates[0]); ++i) {
        char probe[MAX_PATH];
        if (i == 0 || i == 2 || i == 4) {
            snprintf(probe, sizeof(probe), bak_candidates[i], target_zuma_dir, exe_name);
        } else {
            snprintf(probe, sizeof(probe), bak_candidates[i], target_zuma_dir);
        }
        if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) {
            strncpy(bak_path, probe, sizeof(bak_path) - 1);
            break;
        }
    }

    if (!bak_path[0]) {
        logger("[ERROR] No vanilla backup found in bak\\ or modules\\bak\\.");
        return false;
    }

    char zuma_dst[MAX_PATH];
    snprintf(zuma_dst, sizeof(zuma_dst), "%s\\%s", target_zuma_dir, exe_name);

    char log_buf[360];
    snprintf(log_buf, sizeof(log_buf), "[RESTORE] Restoring original %s from backup...", exe_name);
    logger(log_buf);
    if (!CopyFileA(bak_path, zuma_dst, FALSE)) {
        DWORD cp_err = GetLastError();
        if (!zc_is_process_elevated() && cp_err == ERROR_ACCESS_DENIED) {
            snprintf(log_buf, sizeof(log_buf),
                     "[ERROR] Failed to restore %s from backup (Win32 error %lu: Access Denied). Run ZuCompleluxe as Administrator.",
                     exe_name, (unsigned long)cp_err);
        } else {
            snprintf(log_buf, sizeof(log_buf),
                     "[ERROR] Failed to restore %s from backup (Win32 error %lu).",
                     exe_name, (unsigned long)cp_err);
        }
        logger(log_buf);
        return false;
    }

    // Restore resources.xml if backup exists
    char xml_bak[MAX_PATH];
    char xml_dst[MAX_PATH];
    snprintf(xml_bak, sizeof(xml_bak), "%s\\properties\\resources.xml.bak", target_zuma_dir);
    snprintf(xml_dst, sizeof(xml_dst), "%s\\properties\\resources.xml", target_zuma_dir);
    if (GetFileAttributesA(xml_bak) != INVALID_FILE_ATTRIBUTES) {
        CopyFileA(xml_bak, xml_dst, FALSE);
        DeleteFileA(xml_bak);
        logger("[RESTORE] Restored original properties\\resources.xml.");
    }

    // Clean up properties/resources_extra.xml
    char extra_xml[MAX_PATH];
    snprintf(extra_xml, sizeof(extra_xml), "%s\\properties\\resources_extra.xml", target_zuma_dir);
    if (DeleteFileA(extra_xml)) {
        logger("[RESTORE] Removed properties\\resources_extra.xml.");
    }

    // Clean up properties/layout.xml, overlay.xml, and transitions.xml
    char layout_xml[MAX_PATH];
    snprintf(layout_xml, sizeof(layout_xml), "%s\\properties\\layout.xml", target_zuma_dir);
    if (DeleteFileA(layout_xml)) {
        logger("[RESTORE] Removed properties\\layout.xml.");
    }
    char overlay_xml[MAX_PATH];
    snprintf(overlay_xml, sizeof(overlay_xml), "%s\\properties\\overlay.xml", target_zuma_dir);
    if (DeleteFileA(overlay_xml)) {
        logger("[RESTORE] Removed properties\\overlay.xml.");
    }
    char trans_xml[MAX_PATH];
    snprintf(trans_xml, sizeof(trans_xml), "%s\\properties\\transitions.xml", target_zuma_dir);
    if (DeleteFileA(trans_xml)) {
        logger("[RESTORE] Removed properties\\transitions.xml.");
    }

    // Clean up generated imagescustomres/ before restoring any backed-up domains
    char custom_dir[MAX_PATH];
    snprintf(custom_dir, sizeof(custom_dir), "%s\\imagescustomres", target_zuma_dir);
    if (GetFileAttributesA(custom_dir) != INVALID_FILE_ATTRIBUTES) {
        remove_directory_recursive(custom_dir);
        logger("[RESTORE] Cleaned up imagescustomres\\ directory.");
    }

    // Remove deployed adaptive Full-Game assets and restore all backed-up domains from bak/<domain>
    zc_resource_restore_fullgame_domains(target_zuma_dir, logger);

    // Clean up extra balls, powerups, baDotz_extra, dialog buttons, dev media, and temple 5
    const char *cleanup_images[] = {
        "baDotz_extra.gif", "baSymbol.jpg", "baDotSymbol.jpg", "_baSymbol.jpg", "_baDotSymbol.jpg", "zumacompleluxelogo.png",
        "DialogButtonLocked.jpg", "_Dialogbuttonlocked.gif", "advtemple5_tut.jpg",
        "advdoor5.jpg", "advtemple5.jpg", "_advtemple5.gif",
        "helpback_dev.jpg", "helpfront_dev.jpg", "_helpfront_dev.gif",
        "tut_mouse_m.jpg", "tut_mouse_m_.jpg", "outscreen.jpg",
        "baBallOrange.gif", "baBallOrange.png", "baBallOrange.jpg",
        "baBallNavy.gif",   "baBallNavy.png",   "baBallNavy.jpg",
        "baBallCyan.gif",   "baBallCyan.png",   "baBallCyan.jpg",
        "baBallBlack.gif",  "baBallBlack.png",  "baBallBlack.jpg",
        "baBallCream.gif",  "baBallCream.png",  "baBallCream.jpg",
        "baBallBrown.gif",  "baBallBrown.png",  "baBallBrown.jpg",
        "baAccuracyOrange.gif", "baBackwardsOrange.gif", "baBombOrange.gif", "baLightOrange.gif", "baSlowOrange.gif",
        "baAccuracyNavy.gif",   "baBackwardsNavy.gif",   "baBombNavy.gif",   "baLightNavy.gif",   "baSlowNavy.gif",
        "baAccuracyCyan.gif",   "baBackwardsCyan.gif",   "baBombCyan.gif",   "baLightCyan.gif",   "baSlowCyan.gif",
        "baAccuracyBlack.gif",  "baBackwardsBlack.gif",  "baBombBlack.gif",  "baLightBlack.gif",  "baSlowBlack.gif",
        "baAccuracyCream.gif",  "baBackwardsCream.gif",  "baBombCream.gif",  "baLightCream.gif",  "baSlowCream.gif",
        "baAccuracyBrown.gif",  "baBackwardsBrown.gif",  "baBombBrown.gif",  "baLightBrown.gif",  "baSlowBrown.gif",
        "ach_screen_bg.jpg", "ach_rewards_bg.jpg", "ach_content_mask.png", "ach_border_overlay.png",
        "ach_toast_bg.png", "ach_btn_back_3state.png", "ach_btn_rewards_3state.png", "ach_btn_card_3state.png",
        "ach_mm_trophies_6x3_sheet.jpg", "_ach_mm_trophies_6x3_sheet.jpg", "ach_mm_trophies_6x3_sheet.png",
        "ach_card_trophies_6x1_sheet.jpg", "_ach_card_trophies_6x1_sheet.jpg", "ach_card_trophies_6x1_sheet.png",
        "ach_icons_atlas_40.png", "ach_icons_atlas_locked_40.png",
        "ach_tile_frames_44.png", "ach_tier_pips_8.png",
        "ach_reward_icons_40.jpg", "_ach_reward_icons_40.jpg", "ach_reward_icons_40.png",
        "ach_reward_icons_locked_40.jpg", "_ach_reward_icons_locked_40.jpg", "ach_reward_icons_locked_40.png",
        "ach_frog_emerald.jpg", "_ach_frog_emerald.jpg", "ach_frog_emerald_top.jpg", "_ach_frog_emerald_top.jpg",
        "ach_frog_emerald_tongue.jpg", "_ach_frog_emerald_tongue.jpg", "ach_frog_emerald_eyeblink.jpg", "_ach_frog_emerald_eyeblink.jpg",
        "ach_frog_obsidian.jpg", "_ach_frog_obsidian.jpg", "ach_frog_obsidian_top.jpg", "_ach_frog_obsidian_top.jpg",
        "ach_frog_obsidian_tongue.jpg", "_ach_frog_obsidian_tongue.jpg", "ach_frog_obsidian_eyeblink.jpg", "_ach_frog_obsidian_eyeblink.jpg",
        "ach_frog_sungod.jpg", "_ach_frog_sungod.jpg", "ach_frog_sungod_top.jpg", "_ach_frog_sungod_top.jpg",
        "ach_frog_sungod_tongue.jpg", "_ach_frog_sungod_tongue.jpg", "ach_frog_sungod_eyeblink.jpg", "_ach_frog_sungod_eyeblink.jpg",
        "ach_frog_cosmic.jpg", "_ach_frog_cosmic.jpg", "ach_frog_cosmic_top.jpg", "_ach_frog_cosmic_top.jpg",
        "ach_frog_cosmic_tongue.jpg", "_ach_frog_cosmic_tongue.jpg", "ach_frog_cosmic_eyeblink.jpg", "_ach_frog_cosmic_eyeblink.jpg",
        "ach_frog_prismatic.jpg", "_ach_frog_prismatic.jpg", "ach_frog_prismatic_top.jpg", "_ach_frog_prismatic_top.jpg",
        "ach_vfx_bomb.jpg", "_ach_vfx_bomb.jpg", "ach_vfx_combo.jpg", "_ach_vfx_combo.jpg",
        "ach_vfx_pop.jpg", "_ach_vfx_pop.jpg", "ach_vfx_trail.jpg", "_ach_vfx_trail.jpg",
        "ach_vfx_laser.jpg", "_ach_vfx_laser.jpg", "ach_vfx_path_start.jpg", "_ach_vfx_path_start.jpg",
        "ach_vfx_end_trail.jpg", "_ach_vfx_end_trail.jpg",
        "ach_frog_prismatic_tongue.jpg", "_ach_frog_prismatic_tongue.jpg", "ach_frog_prismatic_eyeblink.jpg", "_ach_frog_prismatic_eyeblink.jpg",
        "ach_frog_emerald.png", "ach_frog_emerald_top.png", "ach_frog_emerald_tongue.png", "ach_frog_emerald_eyeblink.png",
        "ach_frog_obsidian.png", "ach_frog_obsidian_top.png", "ach_frog_obsidian_tongue.png", "ach_frog_obsidian_eyeblink.png",
        "ach_frog_sungod.png", "ach_frog_sungod_top.png", "ach_frog_sungod_tongue.png", "ach_frog_sungod_eyeblink.png",
        "ach_frog_cosmic.png", "ach_frog_cosmic_top.png", "ach_frog_cosmic_tongue.png", "ach_frog_cosmic_eyeblink.png",
        "ach_frog_prismatic.png", "ach_frog_prismatic_top.png", "ach_frog_prismatic_tongue.png", "ach_frog_prismatic_eyeblink.png"
    };
    for (size_t i = 0; i < sizeof(cleanup_images) / sizeof(cleanup_images[0]); ++i) {
        char f_path[MAX_PATH];
        snprintf(f_path, sizeof(f_path), "%s\\images\\%s", target_zuma_dir, cleanup_images[i]);
        DeleteFileA(f_path);
    }

    // Clean up sidecar DLLs in modules/ (remove both current and legacy names)
    static const char *sidecar_dlls[] = {
        "zumadllchecker.dll",
        "zumawebploader.dll", "zumawebpplayer.dll", "zumaoverlay.dll", "zumatransition.dll",
        "zumaextracurve.dll", "zumaextracolor.dll", "zumacustommap.dll",
        "zumacplxcredit.dll", "zumatestingkit.dll", "zumadisplay.dll",
        "zumareshandler.dll", "zumapriority.dll", "zumablends.dll", "zumapathattr.dll",
        "zumaextraoption.dll", "zumacolorblind.dll", "zumablindcolor.dll",
        "zumaerrorreport.dll", "zumaextraskin.dll", "zumacustompath.dll",
        "zumacolorramp.dll", "zumaachievement.dll", "zumaextraadv.dll", "zumapopup.dll",
        "zumawebpbg.dll", "zumawebpsprite.dll", "zumapriolayer.dll",
        "zumaextrapath.dll"
    };
    for (size_t i = 0; i < sizeof(sidecar_dlls) / sizeof(sidecar_dlls[0]); ++i) {
        char dll_path[MAX_PATH];
        snprintf(dll_path, sizeof(dll_path), "%s\\modules\\%s", target_zuma_dir, sidecar_dlls[i]);
        DeleteFileA(dll_path);
    }
    char modules_dir[MAX_PATH];
    snprintf(modules_dir, sizeof(modules_dir), "%s\\modules", target_zuma_dir);
    RemoveDirectoryA(modules_dir);

    // Remove bak directory and modules\bak directory
    char root_bak_dir[MAX_PATH];
    snprintf(root_bak_dir, sizeof(root_bak_dir), "%s\\bak", target_zuma_dir);
    if (GetFileAttributesA(root_bak_dir) != INVALID_FILE_ATTRIBUTES) {
        remove_directory_recursive(root_bak_dir);
    }

    char old_bak_dir[MAX_PATH];
    snprintf(old_bak_dir, sizeof(old_bak_dir), "%s\\modules\\bak", target_zuma_dir);
    if (GetFileAttributesA(old_bak_dir) != INVALID_FILE_ATTRIBUTES) {
        remove_directory_recursive(old_bak_dir);
    }

    logger("[SUCCESS] Zuma Deluxe restored to authentic original state!");
    return true;
}

bool zc_pe_patch_game(const zc_patch_options_t *opts, zc_patch_result_t *out_result) {
    if (out_result) memset(out_result, 0, sizeof(*out_result));
    zc_log_fn logger = opts->logger ? opts->logger : default_logger;

    if (!opts->target_zuma_dir[0]) {
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "No target Zuma directory specified.");
        logger("[ERROR] No target Zuma directory specified.");
        return false;
    }

    char exe_name[MAX_PATH] = "Zuma.exe";
    if (opts->target_exe_name[0]) {
        strncpy(exe_name, opts->target_exe_name, sizeof(exe_name) - 1);
    } else {
        zc_is_valid_zuma_dir(opts->target_zuma_dir, exe_name, sizeof(exe_name));
    }

    char target_exe_path[MAX_PATH];
    snprintf(target_exe_path, sizeof(target_exe_path), "%s\\%s", opts->target_zuma_dir, exe_name);

    if (GetFileAttributesA(target_exe_path) == INVALID_FILE_ATTRIBUTES) {
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "Executable not found: %s", target_exe_path);
        logger("[ERROR] Executable not found in target directory.");
        return false;
    }

    DWORD perm_err = 0;
    if (!zc_check_dir_writable(opts->target_zuma_dir, exe_name, &perm_err)) {
        char perm_msg[512];
        if (!zc_is_process_elevated() && (perm_err == ERROR_ACCESS_DENIED || zc_is_protected_system_path(opts->target_zuma_dir))) {
            snprintf(perm_msg, sizeof(perm_msg),
                     "Access denied writing to target folder (Win32 error %lu). "
                     "If Zuma Deluxe is in C:\\Program Files or C:\\Program Files (x86), please run ZuCompleluxe as Administrator "
                     "(right-click -> Run as administrator) or move the game folder outside Program Files.",
                     (unsigned long)perm_err);
        } else {
            snprintf(perm_msg, sizeof(perm_msg),
                     "Cannot write to target folder or %s (Win32 error %lu). "
                     "Check folder permissions, read-only attributes, or antivirus exclusions.",
                     exe_name, (unsigned long)perm_err);
        }
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", perm_msg);
        char err_line[600];
        snprintf(err_line, sizeof(err_line), "[ERROR] %s", perm_msg);
        logger(err_line);
        return false;
    }

    // Target resolution clamping (minimum 480x320, no upper ceiling)
    int target_w = opts->width >= 480 ? opts->width : 480;
    int target_h = opts->height >= 320 ? opts->height : 320;

    char log_buf[256];
    snprintf(log_buf, sizeof(log_buf), "[PATCH] Starting Zuma Deluxe patching (%dx%d, %s)...",
             target_w, target_h, opts->is_lite ? "Lite" : "Full");
    logger(log_buf);

    // 1. Single-Backup Management (Root bak\ architecture with modules\bak fallback)
    char bak_dir[MAX_PATH];
    char bak_path[MAX_PATH];
    snprintf(bak_dir, sizeof(bak_dir), "%s\\bak", opts->target_zuma_dir);
    snprintf(bak_path, sizeof(bak_path), "%s\\bak\\Zuma.exe", opts->target_zuma_dir);
    ensure_directory_exists(bak_dir);

    char old_bak_path[MAX_PATH];
    snprintf(old_bak_path, sizeof(old_bak_path), "%s\\modules\\bak\\Zuma.exe", opts->target_zuma_dir);

    bool had_bak_exe = (GetFileAttributesA(bak_path) != INVALID_FILE_ATTRIBUTES) ||
                       (GetFileAttributesA(old_bak_path) != INVALID_FILE_ATTRIBUTES);

    if (GetFileAttributesA(bak_path) == INVALID_FILE_ATTRIBUTES) {
        if (GetFileAttributesA(old_bak_path) != INVALID_FILE_ATTRIBUTES) {
            CopyFileA(old_bak_path, bak_path, FALSE);
            logger("[BACKUP] Migrated existing backup from modules\\bak\\Zuma.exe to root bak\\Zuma.exe.");
        } else {
            // Target must not be already patched
            if (zc_is_already_patched(opts->target_zuma_dir)) {
                const char *err = "Target executable is already patched with ZuCompleluxe, and no backup was found in bak\\Zuma.exe!";
                if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
                logger("[ERROR] Cannot create vanilla backup from an already patched executable.");
                return false;
            }

            logger("[BACKUP] Creating immutable original backup in bak\\Zuma.exe...");
            if (!CopyFileA(target_exe_path, bak_path, FALSE)) {
                DWORD cp_err = GetLastError();
                char err_msg[512];
                if (!zc_is_process_elevated() && cp_err == ERROR_ACCESS_DENIED) {
                    snprintf(err_msg, sizeof(err_msg),
                             "Failed to copy original executable to bak\\Zuma.exe (Win32 error %lu: Access Denied). "
                             "Please run ZuCompleluxe as Administrator or move the game folder outside Program Files.",
                             (unsigned long)cp_err);
                } else {
                    snprintf(err_msg, sizeof(err_msg),
                             "Failed to copy original executable to bak\\Zuma.exe (Win32 error %lu).",
                             (unsigned long)cp_err);
                }
                if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err_msg);
                char err_line[600];
                snprintf(err_line, sizeof(err_line), "[ERROR] %s", err_msg);
                logger(err_line);
                return false;
            }
        }
    } else {
        logger("[BACKUP] Verified existing immutable backup in bak\\Zuma.exe.");
    }

    // 2. Load vanilla executable, unpack UPX if present, and dynamically resolve sites
    zc_pe_t pe;
    if (!zc_pe_load(bak_path, &pe)) {
        const char *err = "Failed to load vanilla executable from bak\\Zuma.exe.";
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
        logger("[ERROR] Failed to parse PE structure of bak\\Zuma.exe.");
        return false;
    }

    uint8_t *container_prefix = NULL;
    size_t container_prefix_len = 0;
    bool has_container = zc_pe_extract_container_envelope(pe.data, pe.size, &container_prefix, &container_prefix_len);

    bool was_upx = false;
    if (!zc_pe_ensure_unpacked(&pe, logger, &was_upx)) {
        const char *err = "Failed to unpack UPX-compressed vanilla executable.";
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
        logger("[ERROR] UPX unpacking failed on vanilla executable.");
        free(container_prefix);
        zc_pe_free(&pe);
        return false;
    }

    char stage_err[512] = {0};
    zc_resolved_sites_t sites;
    logger("[ANALYZE] Scanning vanilla executable for dynamic engine signatures...");
    if (!zc_resolve_all_sites(&pe, opts->is_lite, &sites, stage_err, sizeof(stage_err))) {
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s",
                                 stage_err[0] ? stage_err : "Dynamic site resolution failed.");
        snprintf(log_buf, sizeof(log_buf), "[ERROR] Signature scan failed: %.180s", stage_err);
        logger(log_buf);
        free(container_prefix);
        zc_pe_free(&pe);
        return false;
    }
    snprintf(log_buf, sizeof(log_buf), "  [OK] Resolved engine sites (GARR=%d, zumares_imp=%d, OEP=0x%08X)",
             sites.has_garr ? 1 : 0, sites.has_zumares_import ? 1 : 0, (unsigned int)sites.oep_crt);
    logger(log_buf);

    // Detect physical presence of zumares.dll in target game folder (adaptively strips or keeps GameHouse wrapper)
    char zumares_path[MAX_PATH];
    snprintf(zumares_path, sizeof(zumares_path), "%s\\zumares.dll", opts->target_zuma_dir);
    bool has_zumares_file = (GetFileAttributesA(zumares_path) != INVALID_FILE_ATTRIBUTES);

    // 3. Apply all PE stages & dynamic custom resolution hooks
    logger("[BUILD] Dynamically assembling ZuCompleluxe PE stages...");
    if (!zc_pe_apply_all_stages(&pe, &sites, opts->is_lite, has_zumares_file, target_w, target_h, logger, stage_err, sizeof(stage_err))) {
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s",
                                 stage_err[0] ? stage_err : "Dynamic PE patching failed.");
        snprintf(log_buf, sizeof(log_buf), "[ERROR] Stage patching failed: %.180s", stage_err);
        logger(log_buf);
        free(container_prefix);
        zc_pe_free(&pe);
        return false;
    }

    // 4. Update Microsoft PE Checksum
    zc_pe_update_checksum(&pe);
    DWORD new_checksum = pe.nt->OptionalHeader.CheckSum;
    snprintf(log_buf, sizeof(log_buf), "  [OK] PE Checksum recalculated: 0x%08X", (unsigned int)new_checksum);
    logger(log_buf);

    uint8_t *wrapped_buf = NULL;
    size_t wrapped_len = 0;
    const uint8_t *write_ptr = pe.data;
    size_t write_sz = pe.size;
    if (has_container) {
        if (!zc_pe_rewrap_container(container_prefix, container_prefix_len, &pe, &wrapped_buf, &wrapped_len)) {
            free(container_prefix);
            zc_pe_free(&pe);
            logger("[ERROR] Failed to re-wrap patched inner PE32 into Steam DRM container.");
            return false;
        }
        write_ptr = wrapped_buf;
        write_sz = wrapped_len;
        logger("  [OK] Re-wrapped patched engine PE32 inside preserved Steam DRM container.");
    }
    free(container_prefix);
    container_prefix = NULL;

    // 5. Deploy patched executable atomically
    char tmp_dst[MAX_PATH];
    snprintf(tmp_dst, sizeof(tmp_dst), "%s\\%s.tmp_patch", opts->target_zuma_dir, exe_name);

    FILE *f_out = fopen(tmp_dst, "wb");
    if (!f_out) {
        DWORD write_err = GetLastError();
        char err_msg[512];
        if (!zc_is_process_elevated() && (write_err == ERROR_ACCESS_DENIED || zc_is_protected_system_path(opts->target_zuma_dir))) {
            snprintf(err_msg, sizeof(err_msg),
                     "Failed to create temporary patched file on target disk (Win32 error %lu). "
                     "Please run ZuCompleluxe as Administrator.",
                     (unsigned long)write_err);
        } else {
            snprintf(err_msg, sizeof(err_msg),
                     "Failed to create temporary patched file on target disk (Win32 error %lu).",
                     (unsigned long)write_err);
        }
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err_msg);
        char err_line[600];
        snprintf(err_line, sizeof(err_line), "[ERROR] %s", err_msg);
        logger(err_line);
        free(wrapped_buf);
        zc_pe_free(&pe);
        return false;
    }
    fwrite(write_ptr, 1, write_sz, f_out);
    fclose(f_out);
    free(wrapped_buf);
    wrapped_buf = NULL;

    if (!MoveFileExA(tmp_dst, target_exe_path, MOVEFILE_REPLACE_EXISTING)) {
        // Fallback: delete target then move
        DeleteFileA(target_exe_path);
        if (!MoveFileA(tmp_dst, target_exe_path)) {
            DWORD move_err = GetLastError();
            char err_msg[512];
            if (!zc_is_process_elevated() && move_err == ERROR_ACCESS_DENIED) {
                snprintf(err_msg, sizeof(err_msg),
                         "Failed to replace %s with patched binary (Win32 error %lu: Access Denied). "
                         "Please run ZuCompleluxe as Administrator.",
                         exe_name, (unsigned long)move_err);
            } else {
                snprintf(err_msg, sizeof(err_msg),
                         "Failed to replace %s with patched binary (Win32 error %lu).",
                         exe_name, (unsigned long)move_err);
            }
            if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err_msg);
            char err_line[600];
            snprintf(err_line, sizeof(err_line), "[ERROR] %s", err_msg);
            logger(err_line);
            DeleteFileA(tmp_dst);
            zc_pe_free(&pe);
            return false;
        }
    }

    zc_pe_free(&pe);
    snprintf(log_buf, sizeof(log_buf), "  [OK] Patched %s deployed successfully.", exe_name);
    logger(log_buf);

    // 6. Adaptive Full-Game State Normalization & Option-A Per-Item Conflict Backup
    char bak_customres_check[MAX_PATH];
    snprintf(bak_customres_check, sizeof(bak_customres_check), "%s\\bak\\imagescustomres", opts->target_zuma_dir);
    bool had_bak_customres = (GetFileAttributesA(bak_customres_check) != INVALID_FILE_ATTRIBUTES);

    zc_resource_restore_fullgame_domains(opts->target_zuma_dir, logger);

    bool legacy_alg_patch_only = (!opts->full_game_mode && !opts->official_spheres);
    bool allow_customres = (target_w != 640 || target_h != 480) && !legacy_alg_patch_only;
    if (opts->full_game_mode) {
        bool backup_existing_customres = (!had_bak_exe || had_bak_customres);
        zc_resource_backup_fullgame_conflicts(opts->target_zuma_dir, allow_customres, backup_existing_customres, logger);
    }

    // 7. Extract Sidecar DLLs & Sync Shared [Sidecars] Configuration
    logger("[EXTRACTION] Extracting native sidecar DLL modules...");
    zc_resource_extract_sidecars(opts->target_zuma_dir, opts->is_lite, opts->comp_checked, logger);
    if (opts->comp_checked) {
        zc_config_push_sidecars_to_dir(opts->target_zuma_dir, opts->comp_checked);
    }

    // 8. Extract Assets and Layout XML
    logger("[ASSETS] Deploying game XML definitions and visual assets...");
    zc_asset_patch_xml_and_media(opts->target_zuma_dir, opts->is_lite, opts->official_spheres, opts->comp_checked, opts->full_game_mode, allow_customres, target_w, target_h, logger);

    if (!opts->full_game_mode) {
        zc_generate_populated_layout_xml(opts->target_zuma_dir, target_w, target_h, logger);
    } else {
        logger("[ASSETS] Preserved Full-Game properties\\layout.xml (fixed hardcoded Full-Game layout).");
    }

    if (allow_customres) {
        logger("[ASSETS] Generating scaled high-resolution visual layout...");
        zc_asset_patch_custom_resolution(opts->target_zuma_dir, target_w, target_h, opts->comp_checked, opts->full_game_mode, logger);
    } else {
        char customres_dir[MAX_PATH];
        snprintf(customres_dir, sizeof(customres_dir), "%s\\imagescustomres", opts->target_zuma_dir);
        if (GetFileAttributesA(customres_dir) != INVALID_FILE_ATTRIBUTES) {
            remove_directory_recursive(customres_dir);
            logger("[CLEANUP] Removed imagescustomres\\ directory (native 640x480 uses original images\\).");
        }
    }

    // 9. Deploy adaptive Full-Game assets if in Full-Game Mode
    if (opts->full_game_mode) {
        logger("[LEVELS] Deploying adaptive Full-Game assets and progression (Full-Game Mode)...");
        zc_resource_extract_fullgame(opts->target_zuma_dir, allow_customres, logger);
    }

    // 9b. Adaptively back up legacy underscore alpha masks for any native-alpha PNG/WebP assets
    zc_resource_backup_native_alpha_masks(opts->target_zuma_dir, logger);

    // 8. Verify patched executable integrity
    logger("[VERIFY] Running full PE architecture & security verification...");
    zc_pe_t verified_pe;
    zc_pe_t vanilla_pe;
    bool verified_loaded = zc_pe_load(target_exe_path, &verified_pe);
    bool vanilla_loaded  = zc_pe_load(bak_path, &vanilla_pe);

    if (verified_loaded && vanilla_loaded) {
        if (has_container) {
            zc_pe_ensure_unpacked(&verified_pe, NULL, NULL);
        }
        if (was_upx || has_container) {
            zc_pe_ensure_unpacked(&vanilla_pe, NULL, NULL);
        }
        zc_verify_result_t vres;
        memset(&vres, 0, sizeof(vres));
        if (zc_verify_pe_integrity(&verified_pe, &vanilla_pe, opts->is_lite, &vres, logger)) {
            logger("[SUCCESS] PE Architecture Verification: 100% Passed!");
        } else {
            snprintf(log_buf, sizeof(log_buf), "[WARNING] Verification reported %d issue(s): %s",
                     vres.error_count, vres.error_log);
            logger(log_buf);
        }
        zc_pe_free(&verified_pe);
        zc_pe_free(&vanilla_pe);
    }

    if (out_result) {
        out_result->success = true;
        out_result->patched_checksum = new_checksum;
        snprintf(out_result->message, sizeof(out_result->message),
                 "Zuma Deluxe successfully patched (%dx%d %s) with valid PE checksum 0x%08X!",
                 target_w, target_h, opts->is_lite ? "Lite" : "Full", (unsigned int)new_checksum);
    }

    logger("[SUCCESS] Zuma Deluxe successfully patched and ready to play!");
    return true;
}
