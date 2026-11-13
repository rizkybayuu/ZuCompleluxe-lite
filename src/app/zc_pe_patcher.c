#include "zc_pe_patcher.h"
#include "zc_pe_core.h"
#include "zc_pe_verifier.h"
#include "zc_asset_patcher.h"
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

static bool is_custom_level_dir(const char *name) {
    if (!name) return false;
    static const char *custom_levels[] = {
        "dummy", "spiralc", "clawc", "riverbedc", "targetglyphc",
        "blackswirleyc", "turnaroundc", "longrangec", "tzompantli",
        "tiltspiralc", "underoverc", "warshakc",
        "cached_thumbnails", "perm_thumbnails"
    };
    for (size_t i = 0; i < sizeof(custom_levels) / sizeof(custom_levels[0]); ++i) {
        if (_stricmp(name, custom_levels[i]) == 0) return true;
    }
    return false;
}

bool zc_restore_vanilla(const char *target_zuma_dir, zc_log_fn logger) {
    if (!logger) logger = default_logger;
    if (!target_zuma_dir || !*target_zuma_dir) {
        logger("[ERROR] Target directory is empty.");
        return false;
    }

    char bak_path[MAX_PATH];
    snprintf(bak_path, sizeof(bak_path), "%s\\bak\\Zuma.exe", target_zuma_dir);

    if (GetFileAttributesA(bak_path) == INVALID_FILE_ATTRIBUTES) {
        // Fallback checks
        snprintf(bak_path, sizeof(bak_path), "%s\\modules\\bak\\Zuma.exe", target_zuma_dir);
    }
    if (GetFileAttributesA(bak_path) == INVALID_FILE_ATTRIBUTES) {
        snprintf(bak_path, sizeof(bak_path), "%s\\Zuma.exe.bak", target_zuma_dir);
    }

    if (GetFileAttributesA(bak_path) == INVALID_FILE_ATTRIBUTES) {
        logger("[ERROR] No vanilla backup found in bak\\Zuma.exe or modules\\bak\\Zuma.exe.");
        return false;
    }

    char zuma_dst[MAX_PATH];
    snprintf(zuma_dst, sizeof(zuma_dst), "%s\\Zuma.exe", target_zuma_dir);

    logger("[RESTORE] Restoring original Zuma.exe from backup...");
    if (!CopyFileA(bak_path, zuma_dst, FALSE)) {
        logger("[ERROR] Failed to restore Zuma.exe from backup.");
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

    // Clean up properties/layout.xml
    char layout_xml[MAX_PATH];
    snprintf(layout_xml, sizeof(layout_xml), "%s\\properties\\layout.xml", target_zuma_dir);
    if (DeleteFileA(layout_xml)) {
        logger("[RESTORE] Removed properties\\layout.xml.");
    }

    // Clean up imagescustomres/
    char custom_dir[MAX_PATH];
    snprintf(custom_dir, sizeof(custom_dir), "%s\\imagescustomres", target_zuma_dir);
    if (GetFileAttributesA(custom_dir) != INVALID_FILE_ATTRIBUTES) {
        remove_directory_recursive(custom_dir);
        logger("[RESTORE] Cleaned up imagescustomres\\ directory.");
    }

    // Restore levels.xml and any moved level directories from bak\levels
    char bak_levels_dir[MAX_PATH];
    snprintf(bak_levels_dir, sizeof(bak_levels_dir), "%s\\bak\\levels", target_zuma_dir);
    char levels_dir[MAX_PATH];
    snprintf(levels_dir, sizeof(levels_dir), "%s\\levels", target_zuma_dir);

    char bak_lvl_xml[MAX_PATH], dst_lvl_xml[MAX_PATH];
    snprintf(bak_lvl_xml, sizeof(bak_lvl_xml), "%s\\levels.xml", bak_levels_dir);
    snprintf(dst_lvl_xml, sizeof(dst_lvl_xml), "%s\\levels.xml", levels_dir);
    if (GetFileAttributesA(bak_lvl_xml) != INVALID_FILE_ATTRIBUTES) {
        CopyFileA(bak_lvl_xml, dst_lvl_xml, FALSE);
        DeleteFileA(bak_lvl_xml);
        logger("[RESTORE] Restored original levels\\levels.xml.");
    }

    // Move backed up vanilla level directories back to levels/
    char search_bak[MAX_PATH];
    snprintf(search_bak, sizeof(search_bak), "%s\\*.*", bak_levels_dir);
    WIN32_FIND_DATAA fd_b;
    HANDLE h_bak = FindFirstFileA(search_bak, &fd_b);
    if (h_bak != INVALID_HANDLE_VALUE) {
        do {
            if ((fd_b.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                strcmp(fd_b.cFileName, ".") != 0 && strcmp(fd_b.cFileName, "..") != 0) {
                char src_folder[MAX_PATH], dst_folder[MAX_PATH];
                snprintf(src_folder, sizeof(src_folder), "%s\\%s", bak_levels_dir, fd_b.cFileName);
                snprintf(dst_folder, sizeof(dst_folder), "%s\\%s", levels_dir, fd_b.cFileName);
                MoveFileA(src_folder, dst_folder);
            }
        } while (FindNextFileA(h_bak, &fd_b));
        FindClose(h_bak);
    }
    RemoveDirectoryA(bak_levels_dir);

    // Remove custom level directories
    static const char *custom_lvls_to_clean[] = {
        "dummy", "spiralc", "clawc", "riverbedc", "targetglyphc",
        "blackswirleyc", "turnaroundc", "longrangec", "tzompantli"
    };
    for (size_t i = 0; i < sizeof(custom_lvls_to_clean) / sizeof(custom_lvls_to_clean[0]); ++i) {
        char clvl_path[MAX_PATH];
        snprintf(clvl_path, sizeof(clvl_path), "%s\\levels\\%s", target_zuma_dir, custom_lvls_to_clean[i]);
        if (GetFileAttributesA(clvl_path) != INVALID_FILE_ATTRIBUTES) {
            remove_directory_recursive(clvl_path);
        }
    }

    // Remove levels_zcplx.xml
    char zcplx_xml[MAX_PATH];
    snprintf(zcplx_xml, sizeof(zcplx_xml), "%s\\levels\\levels_zcplx.xml", target_zuma_dir);
    DeleteFileA(zcplx_xml);

    // Remove custom cached thumbnails
    static const char *custom_thumbs[] = {
        "spiralc.png", "clawc.png", "riverbedc.png", "targetglyphc.png",
        "blackswirleyc.png", "turnaroundc.png", "longrangec.png", "tzompantli.png"
    };
    for (size_t i = 0; i < sizeof(custom_thumbs) / sizeof(custom_thumbs[0]); ++i) {
        char th_path[MAX_PATH];
        snprintf(th_path, sizeof(th_path), "%s\\levels\\cached_thumbnails\\%s", target_zuma_dir, custom_thumbs[i]);
        DeleteFileA(th_path);
    }

    // Clean up extra balls, powerups, baDotz_extra, dialog buttons, dev media, and temple 5
    const char *cleanup_images[] = {
        "baDotz_extra.gif", "DialogButtonLocked.jpg", "_Dialogbuttonlocked.gif", "advtemple5_tut.jpg",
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
        "baAccuracyBrown.gif",  "baBackwardsBrown.gif",  "baBombBrown.gif",  "baLightBrown.gif",  "baSlowBrown.gif"
    };
    for (size_t i = 0; i < sizeof(cleanup_images) / sizeof(cleanup_images[0]); ++i) {
        char f_path[MAX_PATH];
        snprintf(f_path, sizeof(f_path), "%s\\images\\%s", target_zuma_dir, cleanup_images[i]);
        DeleteFileA(f_path);
    }

    // Clean up sidecar DLLs in modules/
    static const char *sidecar_dlls[] = {
        "zumadllchecker.dll", "zumawebpbg.dll", "zumawebpsprite.dll",
        "zumaextrapath.dll", "zumaextracolor.dll", "zumacustommap.dll",
        "zumacplxcredit.dll", "zumatestingkit.dll", "zumadisplay.dll",
        "zumareshandler.dll", "zumapriolayer.dll", "zumapathattr.dll"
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
                const char *err = "Failed to copy original executable to bak\\Zuma.exe.";
                if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
                logger("[ERROR] Backup creation failed.");
                return false;
            }
        }
    } else {
        logger("[BACKUP] Verified existing immutable backup in bak\\Zuma.exe.");
    }

    // 2. Obtain master patched template binary
    int tmpl_res_id = opts->is_lite ? IDR_EXE_ZUMA_LITE : IDR_EXE_ZUMA_FULL;
    size_t tmpl_size = 0;
    const void *tmpl_res_data = zc_resource_get_bytes(tmpl_res_id, &tmpl_size);

    uint8_t *pe_buf = NULL;
    size_t pe_size = 0;

    if (tmpl_res_data && tmpl_size > 0) {
        pe_size = tmpl_size;
        pe_buf = (uint8_t *)malloc(pe_size);
        if (!pe_buf) {
            logger("[ERROR] Memory allocation failed for PE buffer.");
            return false;
        }
        memcpy(pe_buf, tmpl_res_data, pe_size);
        logger("[INFO] Loaded master template executable from embedded resources.");
    } else {
        // Developer fallback: check local bin/Zuma.exe or bin/Zuma_lite.exe
        const char *fallback_name = opts->is_lite ? "bin\\Zuma_lite.exe" : "bin\\Zuma.exe";
        FILE *f = fopen(fallback_name, "rb");
        if (!f && opts->is_lite) f = fopen("bin\\Zuma.exe", "rb"); // secondary fallback
        if (f) {
            fseek(f, 0, SEEK_END);
            pe_size = (size_t)ftell(f);
            fseek(f, 0, SEEK_SET);
            pe_buf = (uint8_t *)malloc(pe_size);
            if (pe_buf) {
                fread(pe_buf, 1, pe_size, f);
            }
            fclose(f);
            logger("[INFO] Loaded master template executable from local disk fallback.");
        }
    }

    if (!pe_buf || pe_size < 0x1000) {
        const char *err = "Failed to acquire master patched executable template.";
        if (out_result) snprintf(out_result->message, sizeof(out_result->message), "%s", err);
        logger("[ERROR] Master patched template not found in resources or disk.");
        if (pe_buf) free(pe_buf);
        return false;
    }

    // 3. Parse PE and inject custom resolution values
    zc_pe_t pe;
    if (!zc_pe_load_memory(pe_buf, pe_size, &pe)) {
        logger("[ERROR] Failed to parse PE structure of master template.");
        free(pe_buf);
        return false;
    }

    IMAGE_SECTION_HEADER *sec_zdata = zc_pe_find_section(&pe, ".zdata");
    IMAGE_SECTION_HEADER *sec_zres  = zc_pe_find_section(&pe, ".zres");

    if (!sec_zdata) {
        logger("[ERROR] Section .zdata missing from master template.");
        zc_pe_free(&pe);
        return false;
    }

    // Inject target resolution into .zdata + 0x1848
    DWORD zdata_raw = sec_zdata->PointerToRawData;
    if (zdata_raw + 0x1850 <= pe.size) {
        *(uint32_t *)(pe.data + zdata_raw + 0x1848) = (uint32_t)target_w;
        *(uint32_t *)(pe.data + zdata_raw + 0x184C) = (uint32_t)target_h;
    }

    // Inject target resolution into .zres + 0x48 if present
    if (sec_zres) {
        DWORD zres_raw = sec_zres->PointerToRawData;
        if (zres_raw + 0x50 <= pe.size) {
            *(uint32_t *)(pe.data + zres_raw + 0x48) = (uint32_t)target_w;
            *(uint32_t *)(pe.data + zres_raw + 0x4C) = (uint32_t)target_h;
        }
    }

    // 4. Update Microsoft PE Checksum
    zc_pe_update_checksum(&pe);
    DWORD new_checksum = pe.nt->OptionalHeader.CheckSum;
    snprintf(log_buf, sizeof(log_buf), "  [OK] PE Checksum recalculated: 0x%08X", (unsigned int)new_checksum);
    logger(log_buf);

    // 5. Deploy patched executable atomically
    char tmp_dst[MAX_PATH];
    snprintf(tmp_dst, sizeof(tmp_dst), "%s\\%s.tmp_patch", opts->target_zuma_dir, exe_name);

    FILE *f_out = fopen(tmp_dst, "wb");
    if (!f_out) {
        logger("[ERROR] Failed to create temporary patched file on target disk.");
        zc_pe_free(&pe);
        return false;
    }
    fwrite(pe.data, 1, pe.size, f_out);
    fclose(f_out);

    if (!MoveFileExA(tmp_dst, target_exe_path, MOVEFILE_REPLACE_EXISTING)) {
        // Fallback: delete target then move
        DeleteFileA(target_exe_path);
        if (!MoveFileA(tmp_dst, target_exe_path)) {
            logger("[ERROR] Failed to replace target executable with patched binary.");
            DeleteFileA(tmp_dst);
            zc_pe_free(&pe);
            return false;
        }
    }

    zc_pe_free(&pe);
    snprintf(log_buf, sizeof(log_buf), "  [OK] Patched %s deployed successfully.", exe_name);
    logger(log_buf);

    // 6. Full-Game Mode Level Backup and Swapping
    if (opts->full_game_mode) {
        char levels_dir[MAX_PATH];
        snprintf(levels_dir, sizeof(levels_dir), "%s\\levels", opts->target_zuma_dir);
        char bak_levels_dir[MAX_PATH];
        snprintf(bak_levels_dir, sizeof(bak_levels_dir), "%s\\bak\\levels", opts->target_zuma_dir);
        ensure_directory_exists(bak_levels_dir);

        // Backup levels.xml if not already backed up
        char src_levels_xml[MAX_PATH], dst_levels_xml[MAX_PATH];
        snprintf(src_levels_xml, sizeof(src_levels_xml), "%s\\levels.xml", levels_dir);
        snprintf(dst_levels_xml, sizeof(dst_levels_xml), "%s\\levels.xml", bak_levels_dir);
        if (GetFileAttributesA(dst_levels_xml) == INVALID_FILE_ATTRIBUTES && GetFileAttributesA(src_levels_xml) != INVALID_FILE_ATTRIBUTES) {
            CopyFileA(src_levels_xml, dst_levels_xml, FALSE);
            logger("[BACKUP] Backed up original levels\\levels.xml to bak\\levels\\levels.xml.");
        }

        // Clean up legacy levels_zcplx.xml if present so only one levels.xml exists
        char old_zcplx_xml[MAX_PATH];
        snprintf(old_zcplx_xml, sizeof(old_zcplx_xml), "%s\\levels_zcplx.xml", levels_dir);
        if (GetFileAttributesA(old_zcplx_xml) != INVALID_FILE_ATTRIBUTES) {
            DeleteFileA(old_zcplx_xml);
        }

        // Move unused vanilla level subdirectories into bak/levels
        char find_pattern[MAX_PATH];
        snprintf(find_pattern, sizeof(find_pattern), "%s\\*.*", levels_dir);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(find_pattern, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                    strcmp(fd.cFileName, ".") != 0 && strcmp(fd.cFileName, "..") != 0) {
                    if (!is_custom_level_dir(fd.cFileName)) {
                        char src_folder[MAX_PATH], dst_folder[MAX_PATH];
                        snprintf(src_folder, sizeof(src_folder), "%s\\%s", levels_dir, fd.cFileName);
                        snprintf(dst_folder, sizeof(dst_folder), "%s\\%s", bak_levels_dir, fd.cFileName);
                        MoveFileA(src_folder, dst_folder);
                    }
                }
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
    } else {
        // Transition: If target was previously in Full-Game Mode (bak\levels\levels.xml exists), restore vanilla levels!
        char bak_levels_dir[MAX_PATH];
        snprintf(bak_levels_dir, sizeof(bak_levels_dir), "%s\\bak\\levels", opts->target_zuma_dir);
        char bak_levels_xml[MAX_PATH];
        snprintf(bak_levels_xml, sizeof(bak_levels_xml), "%s\\levels.xml", bak_levels_dir);
        if (GetFileAttributesA(bak_levels_xml) != INVALID_FILE_ATTRIBUTES) {
            logger("[TRANSITION] Detected previous Full-Game mode; restoring vanilla level progression...");
            char levels_dir[MAX_PATH];
            snprintf(levels_dir, sizeof(levels_dir), "%s\\levels", opts->target_zuma_dir);

            // Restore levels.xml
            char active_levels_xml[MAX_PATH];
            snprintf(active_levels_xml, sizeof(active_levels_xml), "%s\\levels.xml", levels_dir);
            CopyFileA(bak_levels_xml, active_levels_xml, FALSE);
            DeleteFileA(bak_levels_xml);

            // Move vanilla level subdirectories back
            char find_pattern[MAX_PATH];
            snprintf(find_pattern, sizeof(find_pattern), "%s\\*.*", bak_levels_dir);
            WIN32_FIND_DATAA fd;
            HANDLE h = FindFirstFileA(find_pattern, &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                        strcmp(fd.cFileName, ".") != 0 && strcmp(fd.cFileName, "..") != 0) {
                        char src_folder[MAX_PATH], dst_folder[MAX_PATH];
                        snprintf(src_folder, sizeof(src_folder), "%s\\%s", bak_levels_dir, fd.cFileName);
                        snprintf(dst_folder, sizeof(dst_folder), "%s\\%s", levels_dir, fd.cFileName);
                        MoveFileA(src_folder, dst_folder);
                    }
                } while (FindNextFileA(h, &fd));
                FindClose(h);
            }
            RemoveDirectoryA(bak_levels_dir);

            // Clean up custom level directories
            static const char *custom_lvls_clean[] = {
                "dummy", "spiralc", "clawc", "riverbedc", "targetglyphc",
                "blackswirleyc", "turnaroundc", "longrangec", "tzompantli",
                "tiltspiralc", "underoverc", "warshakc"
            };
            for (size_t i = 0; i < sizeof(custom_lvls_clean) / sizeof(custom_lvls_clean[0]); ++i) {
                char clvl_path[MAX_PATH];
                snprintf(clvl_path, sizeof(clvl_path), "%s\\levels\\%s", opts->target_zuma_dir, custom_lvls_clean[i]);
                if (GetFileAttributesA(clvl_path) != INVALID_FILE_ATTRIBUTES) {
                    remove_directory_recursive(clvl_path);
                }
            }

            // Clean up levels_zcplx.xml
            char zcplx_xml[MAX_PATH];
            snprintf(zcplx_xml, sizeof(zcplx_xml), "%s\\levels\\levels_zcplx.xml", opts->target_zuma_dir);
            DeleteFileA(zcplx_xml);

            // Clean up custom cached thumbnails
            static const char *custom_thumbs[] = {
                "spiralc.png", "clawc.png", "riverbedc.png", "targetglyphc.png",
                "blackswirleyc.png", "turnaroundc.png", "longrangec.png", "tzompantli.png",
                "tiltspiralc.png", "underoverc.png", "warshakc.png"
            };
            for (size_t i = 0; i < sizeof(custom_thumbs) / sizeof(custom_thumbs[0]); ++i) {
                char th_path[MAX_PATH];
                snprintf(th_path, sizeof(th_path), "%s\\levels\\cached_thumbnails\\%s", opts->target_zuma_dir, custom_thumbs[i]);
                DeleteFileA(th_path);
            }
            logger("[TRANSITION] Restored authentic vanilla levels for Patch-Only mode.");
        }
    }

    // 7. Extract Sidecar DLLs
    logger("[EXTRACTION] Extracting native sidecar DLL modules...");
    zc_resource_extract_sidecars(opts->target_zuma_dir, opts->is_lite, opts->comp_checked, logger);

    // 8. Extract Assets and Layout XML
    logger("[ASSETS] Deploying game XML definitions and visual assets...");
    zc_asset_patch_xml_and_media(opts->target_zuma_dir, opts->is_lite, opts->official_spheres, opts->comp_checked, logger);
    zc_generate_populated_layout_xml(opts->target_zuma_dir, target_w, target_h, logger);

    if (target_w != 640 || target_h != 480) {
        logger("[ASSETS] Generating scaled high-resolution visual layout...");
        zc_asset_patch_custom_resolution(opts->target_zuma_dir, target_w, target_h, opts->comp_checked, logger);
    } else {
        char customres_dir[MAX_PATH];
        snprintf(customres_dir, sizeof(customres_dir), "%s\\imagescustomres", opts->target_zuma_dir);
        if (GetFileAttributesA(customres_dir) != INVALID_FILE_ATTRIBUTES) {
            remove_directory_recursive(customres_dir);
            logger("[CLEANUP] Removed imagescustomres\\ directory (native 640x480 uses original images\\).");
        }
    }

    // 9. Deploy custom levels if in Full-Game Mode
    if (opts->full_game_mode) {
        logger("[LEVELS] Deploying custom levels and progression (Full-Game Mode)...");
        zc_resource_extract_levels(opts->target_zuma_dir, opts->is_lite, logger);
    }

    // 8. Verify patched executable integrity
    logger("[VERIFY] Running full PE architecture & security verification...");
    zc_pe_t verified_pe;
    zc_pe_t vanilla_pe;
    bool verified_loaded = zc_pe_load(target_exe_path, &verified_pe);
    bool vanilla_loaded  = zc_pe_load(bak_path, &vanilla_pe);

    if (verified_loaded && vanilla_loaded) {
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
