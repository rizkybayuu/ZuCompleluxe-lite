#include "zc_resource.h"
#include "zc_image_scaler.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <zlib.h>

const void *zc_resource_get_bytes(int res_id, size_t *out_size) {
    if (out_size) *out_size = 0;
    HMODULE hMod = GetModuleHandle(NULL);
    HRSRC hRes = FindResourceA(hMod, MAKEINTRESOURCEA(res_id), RT_RCDATA);
    if (!hRes) return NULL;
    HGLOBAL hData = LoadResource(hMod, hRes);
    if (!hData) return NULL;
    DWORD sz = SizeofResource(hMod, hRes);
    const void *ptr = LockResource(hData);
    if (out_size) *out_size = (size_t)sz;
    return ptr;
}

static bool ensure_directory_exists(const char *dir_path) {
    if (!dir_path || !*dir_path) return false;
    char tmp[MAX_PATH];
    strncpy(tmp, dir_path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';

    for (char *p = tmp; *p; ++p) {
        if (*p == '/') *p = '\\';
    }

    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '\\') {
            *p = '\0';
            CreateDirectoryA(tmp, NULL);
            *p = '\\';
        }
    }
    CreateDirectoryA(tmp, NULL);
    return (GetFileAttributesA(tmp) != INVALID_FILE_ATTRIBUTES);
}

bool zc_resource_extract_to_file(int res_id, const char *dest_path) {
    if (!dest_path) return false;
    size_t sz = 0;
    const void *bytes = zc_resource_get_bytes(res_id, &sz);
    if (!bytes || sz == 0) return false;

    char dir[MAX_PATH];
    strncpy(dir, dest_path, sizeof(dir) - 1);
    dir[sizeof(dir) - 1] = '\0';
    for (char *p = dir; *p; ++p) {
        if (*p == '/') *p = '\\';
    }
    char *slash = strrchr(dir, '\\');
    if (slash) {
        *slash = '\0';
        ensure_directory_exists(dir);
    }

    FILE *f = fopen(dest_path, "wb");
    if (!f) return false;

    bool ok = false;
    if (sz >= 8 && memcmp(bytes, "ZCZL", 4) == 0) {
        uint32_t raw_sz = 0;
        memcpy(&raw_sz, (const uint8_t *)bytes + 4, 4);
        if (raw_sz > 0 && raw_sz <= 32u * 1024u * 1024u) {
            uint8_t *raw_buf = (uint8_t *)malloc((size_t)raw_sz);
            if (raw_buf) {
                uLongf dest_len = (uLongf)raw_sz;
                int zrc = uncompress(raw_buf, &dest_len, (const Bytef *)bytes + 8, (uLong)(sz - 8));
                if (zrc == Z_OK && dest_len == (uLongf)raw_sz) {
                    ok = (fwrite(raw_buf, 1, (size_t)dest_len, f) == (size_t)dest_len);
                }
                free(raw_buf);
            }
        }
    } else {
        ok = (fwrite(bytes, 1, sz, f) == sz);
    }

    fclose(f);
    if (!ok) DeleteFileA(dest_path);
    return ok;
}

bool zc_resource_extract_sidecars(const char *target_zuma_dir, bool is_lite, const bool *comp_checked, zc_log_fn logger) {
    if (!target_zuma_dir) return false;
    char modules_dir[MAX_PATH];
    snprintf(modules_dir, sizeof(modules_dir), "%s\\modules", target_zuma_dir);
    ensure_directory_exists(modules_dir);

    struct {
        int id;
        const char *name;
        bool full_only;
        int comp_idx;
    } sidecars[] = {
        { IDR_DLL_CHECKER,    "zumadllchecker.dll", false, 0 },
        { IDR_DLL_CUSTOMMAP,  "zumacustommap.dll",   false, 4 },
        { IDR_DLL_CPLXCREDIT, "zumacplxcredit.dll",  false, 5 },
        { IDR_DLL_TESTINGKIT, "zumatestingkit.dll",  false, 6 },
        { IDR_DLL_DISPLAY,    "zumadisplay.dll",     false, 7 },
        { IDR_DLL_RESHANDLER, "zumareshandler.dll",  false, 8 },
        { IDR_DLL_PRIORITY,   "zumapriority.dll",    false, 3 },
        { IDR_DLL_BLENDS,      "zumablends.dll",      false, 131 },
        { IDR_DLL_PATHATTR,    "zumapathattr.dll",    false, 9   },
        { IDR_DLL_EXTRAOPTION, "zumaextraoption.dll", false, 135 },
        { IDR_DLL_COLORBLIND,  "zumacolorblind.dll",  false, 136 },
        { IDR_DLL_ERRORREPORT, "zumaerrorreport.dll", false, 140 },
        { IDR_DLL_WEBPLOADER,  "zumawebploader.dll",  true,  10  },
        { IDR_DLL_WEBPPLAYER, "zumawebpplayer.dll",  true,  11 },
        { IDR_DLL_OVERLAY,    "zumaoverlay.dll",     true,  130 },
        { IDR_DLL_TRANSITION, "zumatransition.dll",  true,  133 },
        { IDR_DLL_EXTRAPATH,  "zumaextrapath.dll",   false, 2 },
        { IDR_DLL_EXTRACOLOR, "zumaextracolor.dll",  false, 1 },
    };

    /* Also clean legacy split/merged DLL names if upgrading an older patch directory */
    static const char *legacy_dlls[] = {
        "zumawebpbg.dll", "zumawebpsprite.dll", "zumapriolayer.dll", "zumablindcolor.dll"
    };
    for (size_t i = 0; i < sizeof(legacy_dlls) / sizeof(legacy_dlls[0]); ++i) {
        char old_path[MAX_PATH];
        snprintf(old_path, sizeof(old_path), "%s\\%s", modules_dir, legacy_dlls[i]);
        DeleteFileA(old_path);
    }

    char log_buf[256];
    for (size_t i = 0; i < sizeof(sidecars) / sizeof(sidecars[0]); ++i) {
        char out_path[MAX_PATH];
        snprintf(out_path, sizeof(out_path), "%s\\%s", modules_dir, sidecars[i].name);
        if (is_lite && sidecars[i].full_only) {
            DeleteFileA(out_path);
            continue;
        }
        if (comp_checked && !comp_checked[sidecars[i].comp_idx]) continue;

        if (zc_resource_extract_to_file(sidecars[i].id, out_path)) {
            if (logger) {
                snprintf(log_buf, sizeof(log_buf), "  [OK] Extracted modules\\%s", sidecars[i].name);
                logger(log_buf);
            }
        } else {
            if (logger) {
                snprintf(log_buf, sizeof(log_buf), "  [WARN] Missing embedded resource for %s", sidecars[i].name);
                logger(log_buf);
            }
        }
    }

    return true;
}

bool zc_resource_extract_assets(const char *target_zuma_dir, bool is_lite, bool official_spheres, const bool *comp_checked, zc_log_fn logger) {
    if (!target_zuma_dir) return false;
    char prop_dir[MAX_PATH];
    char img_dir[MAX_PATH];
    snprintf(prop_dir, sizeof(prop_dir), "%s\\properties", target_zuma_dir);
    snprintf(img_dir, sizeof(img_dir), "%s\\images", target_zuma_dir);
    ensure_directory_exists(prop_dir);
    ensure_directory_exists(img_dir);

    /* 1. Layout & Overlay configuration XML */
    if (!comp_checked || comp_checked[12 /* ZC_COMP_PROP_LAYOUT */]) {
        char layout_dst[MAX_PATH];
        snprintf(layout_dst, sizeof(layout_dst), "%s\\layout.xml", prop_dir);
        if (zc_resource_extract_to_file(IDR_XML_LAYOUT, layout_dst)) {
            if (logger) logger("  [OK] Deployed properties\\layout.xml");
        }
    }
    if (!is_lite && (!comp_checked || comp_checked[132 /* ZC_COMP_PROP_OVERLAY */])) {
        char overlay_dst[MAX_PATH];
        snprintf(overlay_dst, sizeof(overlay_dst), "%s\\overlay.xml", prop_dir);
        if (zc_resource_extract_to_file(IDR_XML_OVERLAY, overlay_dst)) {
            if (logger) logger("  [OK] Deployed properties\\overlay.xml");
        }
    }
    if (!is_lite && (!comp_checked || comp_checked[134 /* ZC_COMP_PROP_TRANSITIONS */])) {
        char trans_dst[MAX_PATH];
        snprintf(trans_dst, sizeof(trans_dst), "%s\\transitions.xml", prop_dir);
        if (zc_resource_extract_to_file(IDR_XML_TRANSITIONS, trans_dst)) {
            if (logger) logger("  [OK] Deployed properties\\transitions.xml");
        }
    }

    /* 2. Common media assets (deployed in both Full and Lite) */
    struct {
        int id;
        const char *name;
        int comp_idx;
    } common_media[] = {
        { IDR_ASSET_ADVDOOR5,        "advdoor5.jpg",           45 /* Temple 5 Door */ },
        { IDR_ASSET_ADVTEMPLE5,      "advtemple5.jpg",          46 /* Temple 5 Island */ },
        { IDR_ASSET_ADVTEMPLE5_MASK, "_advtemple5.gif",         46 /* Temple 5 Island */ },
        { IDR_ASSET_HELPBACK,        "helpback_dev.jpg",        49 /* Dev help back */ },
        { IDR_ASSET_HELPFRONT,       "helpfront_dev.jpg",       50 /* Dev help front */ },
        { IDR_ASSET_HELPFRONT_MASK,  "_helpfront_dev.gif",      50 /* Dev help front */ },
        { IDR_ASSET_TUT_MOUSE,       "tut_mouse_m.jpg",         51 /* Dev help tut */ },
        { IDR_ASSET_OUTSCREEN,       "outscreen.jpg",           53 /* Outscreen */ },
        { IDR_ASSET_BASYMBOL,        "_baSymbol.jpg",           137 /* Colorblind ball symbol alpha sheet */ },
        { IDR_ASSET_BADOTSYMBOL,     "_baDotSymbol.jpg",        138 /* Colorblind frog dot symbol alpha sheet */ },
        { IDR_ASSET_ZCLOGO,          "zumacompleluxelogo.png",  139 /* Credits logo banner */ },
    };

    char log_buf[256];
    for (size_t i = 0; i < sizeof(common_media) / sizeof(common_media[0]); ++i) {
        // outscreen.jpg is active in Lite too
        if (comp_checked && !comp_checked[common_media[i].comp_idx]) continue;
        char dst[MAX_PATH];
        snprintf(dst, sizeof(dst), "%s\\%s", img_dir, common_media[i].name);
        if (zc_resource_extract_to_file(common_media[i].id, dst)) {
            if (logger) {
                snprintf(log_buf, sizeof(log_buf), "  [OK] Deployed images\\%s", common_media[i].name);
                logger(log_buf);
            }
        }
    }

    /* Clean up legacy non-underscore symbol filenames so PopCap alpha-image resolution uses _baSymbol/_baDotSymbol */
    if (!comp_checked || comp_checked[137]) {
        char legacy_sym[MAX_PATH];
        snprintf(legacy_sym, sizeof(legacy_sym), "%s\\baSymbol.jpg", img_dir);
        DeleteFileA(legacy_sym);
    }
    if (!comp_checked || comp_checked[138]) {
        char legacy_dot[MAX_PATH];
        snprintf(legacy_dot, sizeof(legacy_dot), "%s\\baDotSymbol.jpg", img_dir);
        DeleteFileA(legacy_dot);
    }

    /* Also replicate tut_mouse_r_.jpg -> tut_mouse_m_.jpg if needed */
    if (!comp_checked || comp_checked[51 /* tut_mouse_m */]) {
        char mr_path[MAX_PATH], mm_mask_path[MAX_PATH];
        snprintf(mr_path, sizeof(mr_path), "%s\\tut_mouse_r_.jpg", img_dir);
        snprintf(mm_mask_path, sizeof(mm_mask_path), "%s\\tut_mouse_m_.jpg", img_dir);
        if (GetFileAttributesA(mr_path) != INVALID_FILE_ATTRIBUTES) {
            CopyFileA(mr_path, mm_mask_path, FALSE);
        }
    }

    /* 3. 6 extra color spheres (Official Handcrafted vs Legacy Algorithmic) */
    if (official_spheres) {
        struct {
            int id;
            const char *name;
            int comp_idx;
        } balls[] = {
            { IDR_ASSET_BALL_BLACK,  "baBallBlack.gif",  14 },
            { IDR_ASSET_BALL_CREAM,  "baBallCream.gif",  15 },
            { IDR_ASSET_BALL_CYAN,   "baBallCyan.gif",   16 },
            { IDR_ASSET_BALL_NAVY,   "baBallNavy.gif",   17 },
            { IDR_ASSET_BALL_ORANGE, "baBallOrange.gif", 18 },
            { IDR_ASSET_BALL_BROWN,  "baBallBrown.gif",  124 },
        };

        for (size_t i = 0; i < sizeof(balls) / sizeof(balls[0]); ++i) {
            if (balls[i].comp_idx >= 0 && comp_checked && !comp_checked[balls[i].comp_idx]) continue;
            char dst[MAX_PATH];
            snprintf(dst, sizeof(dst), "%s\\%s", img_dir, balls[i].name);
            if (zc_resource_extract_to_file(balls[i].id, dst)) {
                if (logger) {
                    snprintf(log_buf, sizeof(log_buf), "  [OK] Deployed images\\%s", balls[i].name);
                    logger(log_buf);
                }
            }
        }
    } else {
        zc_generate_legacy_balls(target_zuma_dir, comp_checked, logger);
    }

    return true;
}



/* Adaptive Full-Game Manifest Table (generated at build time into .build/) */
#ifdef ZC_BUILD_LITE
#include "zc_fullgame_lite.inc"
#else
#include "zc_fullgame_full.inc"
#endif

static bool is_img_ext_ci(const char *name) {
    if (!name) return false;
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    return (_stricmp(dot, ".webp") == 0 || _stricmp(dot, ".png") == 0 ||
            _stricmp(dot, ".jpg") == 0  || _stricmp(dot, ".jpeg") == 0 ||
            _stricmp(dot, ".gif") == 0);
}

static void extract_stem_lc(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!in || !*in) return;
    const char *s1 = strrchr(in, '/');
    const char *s2 = strrchr(in, '\\');
    const char *base = (s1 > s2) ? (s1 + 1) : (s2 ? (s2 + 1) : in);
    const char *dot = strrchr(base, '.');
    size_t len = (dot && dot != base) ? (size_t)(dot - base) : strlen(base);
    if (len >= cap) len = cap - 1;
    for (size_t i = 0; i < len; ++i) {
        out[i] = (char)tolower((unsigned char)base[i]);
    }
    out[len] = '\0';
}

static bool remove_dir_recursive_local(const char *dir_path) {
    char search_path[MAX_PATH];
    snprintf(search_path, sizeof(search_path), "%s\\*", dir_path);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search_path, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
            char item_path[MAX_PATH];
            snprintf(item_path, sizeof(item_path), "%s\\%s", dir_path, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                remove_dir_recursive_local(item_path);
            } else {
                SetFileAttributesA(item_path, FILE_ATTRIBUTE_NORMAL);
                DeleteFileA(item_path);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    return RemoveDirectoryA(dir_path) != 0;
}

static void move_file_to_bak_once(const char *src_file, const char *bak_file) {
    DWORD sa = GetFileAttributesA(src_file);
    if (sa == INVALID_FILE_ATTRIBUTES || (sa & FILE_ATTRIBUTE_DIRECTORY)) return;

    if (GetFileAttributesA(bak_file) != INVALID_FILE_ATTRIBUTES) {
        SetFileAttributesA(src_file, FILE_ATTRIBUTE_NORMAL);
        DeleteFileA(src_file);
        return;
    }

    char bak_parent[MAX_PATH];
    snprintf(bak_parent, sizeof(bak_parent), "%s", bak_file);
    char *sl = strrchr(bak_parent, '\\');
    if (sl) {
        *sl = '\0';
        ensure_directory_exists(bak_parent);
    }

    if (!MoveFileExA(src_file, bak_file, MOVEFILE_COPY_ALLOWED)) {
        if (CopyFileA(src_file, bak_file, FALSE)) {
            SetFileAttributesA(src_file, FILE_ATTRIBUTE_NORMAL);
            DeleteFileA(src_file);
        }
    }
}

static void rel_to_win_parent_dir(const char *rel_path, char *out_dir_bs, size_t cap, char *out_file, size_t fcap) {
    char tmp[MAX_PATH];
    snprintf(tmp, sizeof(tmp), "%s", rel_path ? rel_path : "");
    for (char *p = tmp; *p; ++p) {
        if (*p == '/') *p = '\\';
    }
    char *sl = strrchr(tmp, '\\');
    if (sl) {
        *sl = '\0';
        snprintf(out_dir_bs, cap, "%s", tmp);
        snprintf(out_file, fcap, "%s", sl + 1);
    } else {
        out_dir_bs[0] = '\0';
        snprintf(out_file, fcap, "%s", tmp);
    }
}

static void backup_dir_conflicts(
    const char *target_zuma_dir,
    const char *src_rel_dir_bs,
    const char *bak_rel_dir_bs,
    const char *stem_lc,
    bool is_image,
    const char *exact_fname
) {
    char src_dir[MAX_PATH], bak_dir[MAX_PATH];
    snprintf(src_dir, sizeof(src_dir), "%s\\%s", target_zuma_dir, src_rel_dir_bs);
    snprintf(bak_dir, sizeof(bak_dir), "%s\\bak\\%s", target_zuma_dir, bak_rel_dir_bs);

    DWORD dir_attr = GetFileAttributesA(src_dir);
    if (dir_attr == INVALID_FILE_ATTRIBUTES || !(dir_attr & FILE_ATTRIBUTE_DIRECTORY)) return;

    if (!is_image) {
        char src_file[MAX_PATH], bak_file[MAX_PATH];
        snprintf(src_file, sizeof(src_file), "%s\\%s", src_dir, exact_fname);
        snprintf(bak_file, sizeof(bak_file), "%s\\%s", bak_dir, exact_fname);
        move_file_to_bak_once(src_file, bak_file);
        return;
    }

    char pattern[MAX_PATH];
    snprintf(pattern, sizeof(pattern), "%s\\*", src_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!is_img_ext_ci(fd.cFileName)) continue;
        char cand_stem[128];
        extract_stem_lc(fd.cFileName, cand_stem, sizeof(cand_stem));
        if (_stricmp(cand_stem, stem_lc) == 0) {
            char src_file[MAX_PATH], bak_file[MAX_PATH];
            snprintf(src_file, sizeof(src_file), "%s\\%s", src_dir, fd.cFileName);
            snprintf(bak_file, sizeof(bak_file), "%s\\%s", bak_dir, fd.cFileName);
            move_file_to_bak_once(src_file, bak_file);
        }
    } while (FindNextFileA(h, &fd));

    FindClose(h);
}

static void backup_level_subdir_once(const char *target_zuma_dir, const char *level_sub) {
    char pattern[MAX_PATH];
    snprintf(pattern, sizeof(pattern), "%s\\levels\\*", target_zuma_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        if (_stricmp(fd.cFileName, level_sub) == 0) {
            char src_dir[MAX_PATH], bak_levels_root[MAX_PATH], bak_dir[MAX_PATH];
            snprintf(src_dir, sizeof(src_dir), "%s\\levels\\%s", target_zuma_dir, fd.cFileName);
            snprintf(bak_levels_root, sizeof(bak_levels_root), "%s\\bak\\levels", target_zuma_dir);
            snprintf(bak_dir, sizeof(bak_dir), "%s\\%s", bak_levels_root, fd.cFileName);

            if (GetFileAttributesA(bak_dir) != INVALID_FILE_ATTRIBUTES) {
                remove_dir_recursive_local(src_dir);
            } else {
                ensure_directory_exists(bak_levels_root);
                if (!MoveFileExA(src_dir, bak_dir, MOVEFILE_COPY_ALLOWED)) {
                    /* Fallback copy not usually needed on same volume */
                    remove_dir_recursive_local(src_dir);
                }
            }
            break;
        }
    } while (FindNextFileA(h, &fd));

    FindClose(h);
}

static void delete_matching_image_stems_in_dir(const char *dir_path, const char *stem_lc) {
    char pattern[MAX_PATH];
    snprintf(pattern, sizeof(pattern), "%s\\*", dir_path);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!is_img_ext_ci(fd.cFileName)) continue;
        char cand_stem[128];
        extract_stem_lc(fd.cFileName, cand_stem, sizeof(cand_stem));
        if (_stricmp(cand_stem, stem_lc) == 0) {
            char fp[MAX_PATH];
            snprintf(fp, sizeof(fp), "%s\\%s", dir_path, fd.cFileName);
            SetFileAttributesA(fp, FILE_ATTRIBUTE_NORMAL);
            DeleteFileA(fp);
        }
    } while (FindNextFileA(h, &fd));

    FindClose(h);
}

static void restore_bak_domain_recursive(const char *bak_dir, const char *dst_dir) {
    ensure_directory_exists(dst_dir);
    char pattern[MAX_PATH];
    snprintf(pattern, sizeof(pattern), "%s\\*", bak_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        RemoveDirectoryA(bak_dir);
        return;
    }

    do {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        char src_p[MAX_PATH], dst_p[MAX_PATH];
        snprintf(src_p, sizeof(src_p), "%s\\%s", bak_dir, fd.cFileName);
        snprintf(dst_p, sizeof(dst_p), "%s\\%s", dst_dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            restore_bak_domain_recursive(src_p, dst_p);
        } else {
            if (!MoveFileExA(src_p, dst_p, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
                if (CopyFileA(src_p, dst_p, FALSE)) {
                    SetFileAttributesA(src_p, FILE_ATTRIBUTE_NORMAL);
                    DeleteFileA(src_p);
                }
            }
        }
    } while (FindNextFileA(h, &fd));

    FindClose(h);
    RemoveDirectoryA(bak_dir);
}

static bool fullgame_has_customres_stem(const char *stem_lc) {
    if (!stem_lc || !*stem_lc) return false;
    for (size_t i = 0; i < ZC_FULLGAME_ITEM_COUNT; ++i) {
        const ZCFullGameItem *it = &ZC_FULLGAME_ITEMS[i];
        if (!it->domain || !it->stem) continue;
        if (_stricmp(it->domain, "imagescustomres") == 0 && _stricmp(it->stem, stem_lc) == 0) {
            return true;
        }
    }
    return false;
}

bool zc_fullgame_is_overridden_customres(const char *stem_or_name) {
    if (!stem_or_name || !*stem_or_name) return false;
    char q_stem[128];
    extract_stem_lc(stem_or_name, q_stem, sizeof(q_stem));
    return fullgame_has_customres_stem(q_stem);
}

static bool has_png_or_webp_ext_ci(const char *name) {
    if (!name) return false;
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    return (_stricmp(dot, ".png") == 0 || _stricmp(dot, ".webp") == 0);
}

bool zc_file_has_native_alpha(const char *file_path) {
    if (!file_path || !*file_path) return false;
    const char *dot = strrchr(file_path, '.');
    if (!dot) return false;
    bool is_png  = (_stricmp(dot, ".png") == 0);
    bool is_webp = (_stricmp(dot, ".webp") == 0);
    if (!is_png && !is_webp) return false;

    FILE *f = fopen(file_path, "rb");
    if (!f) return false;

    bool has_alpha = false;
    unsigned char buf[40];
    if (is_png) {
        static const unsigned char png_sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
        if (fread(buf, 1, 33, f) == 33 &&
            memcmp(buf, png_sig, 8) == 0 && memcmp(buf + 12, "IHDR", 4) == 0) {
            unsigned char ctype = buf[25];
            if (ctype == 4 || ctype == 6) {
                has_alpha = true;
            } else if (ctype == 0 || ctype == 2 || ctype == 3) {
                for (int i = 0; i < 64; ++i) {
                    unsigned char ch[8];
                    if (fread(ch, 1, 8, f) < 8) break;
                    unsigned int clen = ((unsigned int)ch[0] << 24) | ((unsigned int)ch[1] << 16) |
                                        ((unsigned int)ch[2] << 8)  | (unsigned int)ch[3];
                    if (memcmp(ch + 4, "tRNS", 4) == 0) { has_alpha = true; break; }
                    if (memcmp(ch + 4, "IDAT", 4) == 0 || memcmp(ch + 4, "IEND", 4) == 0) break;
                    if (clen > 64u * 1024u * 1024u || fseek(f, (long)(clen + 4u), SEEK_CUR) != 0) break;
                }
            }
        }
    } else if (is_webp) {
        size_t got = fread(buf, 1, 30, f);
        if (got >= 25 && memcmp(buf, "RIFF", 4) == 0 && memcmp(buf + 8, "WEBP", 4) == 0) {
            if (memcmp(buf + 12, "VP8X", 4) == 0) {
                has_alpha = ((buf[20] & 0x10) != 0);
            } else if (memcmp(buf + 12, "VP8L", 4) == 0 && buf[20] == 0x2F) {
                unsigned int bits = (unsigned int)buf[21] | ((unsigned int)buf[22] << 8) |
                                    ((unsigned int)buf[23] << 16) | ((unsigned int)buf[24] << 24);
                has_alpha = (((bits >> 28) & 1u) != 0);
            }
        }
    }

    fclose(f);
    return has_alpha;
}

static int backup_matching_image_stems_to_bak(
    const char *target_zuma_dir,
    const char *src_rel_dir_bs,
    const char *stem_lc
) {
    char src_dir[MAX_PATH], bak_dir[MAX_PATH];
    snprintf(src_dir, sizeof(src_dir), "%s\\%s", target_zuma_dir, src_rel_dir_bs);
    snprintf(bak_dir, sizeof(bak_dir), "%s\\bak\\%s", target_zuma_dir, src_rel_dir_bs);

    DWORD dir_attr = GetFileAttributesA(src_dir);
    if (dir_attr == INVALID_FILE_ATTRIBUTES || !(dir_attr & FILE_ATTRIBUTE_DIRECTORY)) return 0;

    char pattern[MAX_PATH];
    snprintf(pattern, sizeof(pattern), "%s\\*", src_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;

    int moved = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!is_img_ext_ci(fd.cFileName)) continue;
        char cand_stem[128];
        extract_stem_lc(fd.cFileName, cand_stem, sizeof(cand_stem));
        if (_stricmp(cand_stem, stem_lc) == 0) {
            char src_file[MAX_PATH], bak_file[MAX_PATH];
            snprintf(src_file, sizeof(src_file), "%s\\%s", src_dir, fd.cFileName);
            snprintf(bak_file, sizeof(bak_file), "%s\\%s", bak_dir, fd.cFileName);
            move_file_to_bak_once(src_file, bak_file);
            moved++;
        }
    } while (FindNextFileA(h, &fd));

    FindClose(h);
    return moved;
}

bool zc_resource_backup_native_alpha_masks(const char *target_zuma_dir, zc_log_fn logger) {
    if (!target_zuma_dir) return false;
    static const char *const scan_dirs[2] = { "imagescustomres", "images" };
    int moved_total = 0;

    for (int d = 0; d < 2; ++d) {
        char dir_path[MAX_PATH], pattern[MAX_PATH];
        snprintf(dir_path, sizeof(dir_path), "%s\\%s", target_zuma_dir, scan_dirs[d]);
        DWORD attr = GetFileAttributesA(dir_path);
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) continue;

        snprintf(pattern, sizeof(pattern), "%s\\*", dir_path);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE) continue;

        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!has_png_or_webp_ext_ci(fd.cFileName)) continue;

            char stem[128];
            extract_stem_lc(fd.cFileName, stem, sizeof(stem));
            size_t slen = strlen(stem);
            if (slen == 0 || stem[0] == '_' || stem[slen - 1] == '_') continue;

            char full_path[MAX_PATH];
            snprintf(full_path, sizeof(full_path), "%s\\%s", dir_path, fd.cFileName);
            if (!zc_file_has_native_alpha(full_path)) continue;

            char mask_stems[2][136];
            snprintf(mask_stems[0], sizeof(mask_stems[0]), "_%s", stem);
            snprintf(mask_stems[1], sizeof(mask_stems[1]), "%s_", stem);

            for (int m = 0; m < 2; ++m) {
                if (fullgame_has_customres_stem(mask_stems[m])) continue;
                moved_total += backup_matching_image_stems_to_bak(target_zuma_dir, "images", mask_stems[m]);

                char cust_dir[MAX_PATH];
                snprintf(cust_dir, sizeof(cust_dir), "%s\\imagescustomres", target_zuma_dir);
                if (GetFileAttributesA(cust_dir) != INVALID_FILE_ATTRIBUTES) {
                    delete_matching_image_stems_in_dir(cust_dir, mask_stems[m]);
                }
            }
        } while (FindNextFileA(h, &fd));

        FindClose(h);
    }

    if (logger && moved_total > 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "[BACKUP] Moved %d legacy underscore alpha mask(s) for native-alpha PNG/WebP assets to bak\\images\\.", moved_total);
        logger(msg);
    }
    return true;
}

bool zc_resource_backup_fullgame_conflicts(const char *target_zuma_dir, bool allow_customres, bool backup_existing_customres, zc_log_fn logger) {
    if (!target_zuma_dir) return false;

    const char *seen_levels[256];
    size_t seen_count = 0;
    int domain_hits = 0;

    for (size_t i = 0; i < ZC_FULLGAME_ITEM_COUNT; ++i) {
        const ZCFullGameItem *it = &ZC_FULLGAME_ITEMS[i];
        if (!it->domain || !it->rel_path) continue;
        if (!allow_customres && _stricmp(it->domain, "imagescustomres") == 0) continue;

        char rel_dir_bs[MAX_PATH], exact_fname[MAX_PATH];
        rel_to_win_parent_dir(it->rel_path, rel_dir_bs, sizeof(rel_dir_bs), exact_fname, sizeof(exact_fname));

        if (_stricmp(it->domain, "levels") == 0) {
            if (!it->sub_dir || !it->sub_dir[0]) {
                backup_dir_conflicts(target_zuma_dir, rel_dir_bs, rel_dir_bs, it->stem, it->is_image, exact_fname);
            } else if (_stricmp(it->sub_dir, "cached_thumbnails") == 0 || _stricmp(it->sub_dir, "perm_thumbnails") == 0) {
                backup_dir_conflicts(target_zuma_dir, rel_dir_bs, rel_dir_bs, it->stem, it->is_image, exact_fname);
            } else {
                bool seen = false;
                for (size_t j = 0; j < seen_count; ++j) {
                    if (_stricmp(seen_levels[j], it->sub_dir) == 0) { seen = true; break; }
                }
                if (!seen) {
                    if (seen_count < sizeof(seen_levels) / sizeof(seen_levels[0])) {
                        seen_levels[seen_count++] = it->sub_dir;
                    }
                    backup_level_subdir_once(target_zuma_dir, it->sub_dir);
                }
            }
        } else if (_stricmp(it->domain, "imagescustomres") == 0) {
            /* Two-domain adaptive backup: check BOTH images/ AND imagescustomres/ */
            const char *suffix = rel_dir_bs + strlen("imagescustomres");
            char img_rel_bs[MAX_PATH];
            snprintf(img_rel_bs, sizeof(img_rel_bs), "images%s", suffix);
            backup_dir_conflicts(target_zuma_dir, img_rel_bs, img_rel_bs, it->stem, it->is_image, exact_fname);
            if (backup_existing_customres) {
                backup_dir_conflicts(target_zuma_dir, rel_dir_bs, rel_dir_bs, it->stem, it->is_image, exact_fname);
            } else {
                char cust_dir[MAX_PATH];
                snprintf(cust_dir, sizeof(cust_dir), "%s\\%s", target_zuma_dir, rel_dir_bs);
                if (GetFileAttributesA(cust_dir) != INVALID_FILE_ATTRIBUTES) {
                    if (it->is_image) {
                        delete_matching_image_stems_in_dir(cust_dir, it->stem);
                    } else {
                        char dst_p[MAX_PATH];
                        snprintf(dst_p, sizeof(dst_p), "%s\\%s", cust_dir, exact_fname);
                        DeleteFileA(dst_p);
                    }
                }
            }
            /* Also suppress legacy _<stem> and <stem>_ alpha masks in images/ and imagescustomres/
             * for native-alpha formats (.png / .webp) when not explicitly provided in imagescustomres/. */
            size_t slen = strlen(it->stem);
            if (it->is_image && has_png_or_webp_ext_ci(it->rel_path) &&
                slen > 0 && it->stem[0] != '_' && it->stem[slen - 1] != '_') {
                char mask_stems[2][136];
                snprintf(mask_stems[0], sizeof(mask_stems[0]), "_%s", it->stem);
                snprintf(mask_stems[1], sizeof(mask_stems[1]), "%s_", it->stem);
                for (int m = 0; m < 2; ++m) {
                    if (fullgame_has_customres_stem(mask_stems[m])) continue;
                    backup_dir_conflicts(target_zuma_dir, img_rel_bs, img_rel_bs, mask_stems[m], true, "");
                    if (backup_existing_customres) {
                        backup_dir_conflicts(target_zuma_dir, rel_dir_bs, rel_dir_bs, mask_stems[m], true, "");
                    } else {
                        char cust_dir[MAX_PATH];
                        snprintf(cust_dir, sizeof(cust_dir), "%s\\%s", target_zuma_dir, rel_dir_bs);
                        if (GetFileAttributesA(cust_dir) != INVALID_FILE_ATTRIBUTES) {
                            delete_matching_image_stems_in_dir(cust_dir, mask_stems[m]);
                        }
                    }
                }
            }
            domain_hits++;
        } else {
            backup_dir_conflicts(target_zuma_dir, rel_dir_bs, rel_dir_bs, it->stem, it->is_image, exact_fname);
            domain_hits++;
        }
    }

    if (logger && (seen_count > 0 || domain_hits > 0)) {
        char msg[256];
        snprintf(msg, sizeof(msg), "[BACKUP] Adaptive per-item backup completed (%u level dir(s), %d asset rule(s)); unrelated originals untouched.",
                 (unsigned)seen_count, domain_hits);
        logger(msg);
    }
    return true;
}

bool zc_resource_extract_fullgame(const char *target_zuma_dir, bool allow_customres, zc_log_fn logger) {
    if (!target_zuma_dir) return false;
    char path[MAX_PATH];
    int extracted = 0;

    for (size_t i = 0; i < ZC_FULLGAME_ITEM_COUNT; ++i) {
        const ZCFullGameItem *it = &ZC_FULLGAME_ITEMS[i];
        if (!it->rel_path || it->res_id == 0) continue;
        if (!allow_customres && it->domain && _stricmp(it->domain, "imagescustomres") == 0) continue;

        snprintf(path, sizeof(path), "%s/%s", target_zuma_dir, it->rel_path);
        if (!zc_resource_extract_to_file(it->res_id, path)) {
            char err[MAX_PATH + 64];
            snprintf(err, sizeof(err), "[ERROR] Failed to extract Full-Game asset: %s", it->rel_path);
            if (logger) logger(err);
            return false;
        }
        extracted++;
    }

    /* Record Full-Game deployment marker so Restore / mode transitions know Full-Game assets were deployed */
    char bak_dir[MAX_PATH], marker[MAX_PATH];
    snprintf(bak_dir, sizeof(bak_dir), "%s\\bak", target_zuma_dir);
    ensure_directory_exists(bak_dir);
    snprintf(marker, sizeof(marker), "%s\\.fullgame_deployed", bak_dir);
    FILE *fm = fopen(marker, "wb");
    if (fm) {
        fprintf(fm, "1\n");
        fclose(fm);
    }

    if (logger) {
        char ok_msg[256];
        snprintf(ok_msg, sizeof(ok_msg), "[LEVELS] Deployed %d adaptive Full-Game assets successfully!", extracted);
        logger(ok_msg);
    }
    return true;
}

bool zc_resource_restore_fullgame_domains(const char *target_zuma_dir, zc_log_fn logger) {
    if (!target_zuma_dir) return false;

    char fg_marker[MAX_PATH], legacy_lvl_bak[MAX_PATH];
    snprintf(fg_marker, sizeof(fg_marker), "%s\\bak\\.fullgame_deployed", target_zuma_dir);
    snprintf(legacy_lvl_bak, sizeof(legacy_lvl_bak), "%s\\bak\\levels\\levels.xml", target_zuma_dir);
    bool fullgame_was_deployed =
        (GetFileAttributesA(fg_marker) != INVALID_FILE_ATTRIBUTES) ||
        (GetFileAttributesA(legacy_lvl_bak) != INVALID_FILE_ATTRIBUTES);

    const char *cleaned_levels[256];
    size_t cleaned_count = 0;
    int restored_domains = 0;

    /* 1. Remove deployed Full-Game items ONLY when Full-Game was previously deployed */
    if (fullgame_was_deployed) {
        for (size_t i = 0; i < ZC_FULLGAME_ITEM_COUNT; ++i) {
        const ZCFullGameItem *it = &ZC_FULLGAME_ITEMS[i];
        if (!it->domain || !it->rel_path) continue;

        char rel_dir_bs[MAX_PATH], exact_fname[MAX_PATH];
        rel_to_win_parent_dir(it->rel_path, rel_dir_bs, sizeof(rel_dir_bs), exact_fname, sizeof(exact_fname));

        if (_stricmp(it->domain, "levels") == 0 && it->sub_dir && it->sub_dir[0] &&
            _stricmp(it->sub_dir, "cached_thumbnails") != 0 && _stricmp(it->sub_dir, "perm_thumbnails") != 0) {
            bool seen = false;
            for (size_t j = 0; j < cleaned_count; ++j) {
                if (_stricmp(cleaned_levels[j], it->sub_dir) == 0) { seen = true; break; }
            }
            if (!seen) {
                if (cleaned_count < sizeof(cleaned_levels) / sizeof(cleaned_levels[0])) {
                    cleaned_levels[cleaned_count++] = it->sub_dir;
                }
                char lvl_dir[MAX_PATH];
                snprintf(lvl_dir, sizeof(lvl_dir), "%s\\levels\\%s", target_zuma_dir, it->sub_dir);
                if (GetFileAttributesA(lvl_dir) != INVALID_FILE_ATTRIBUTES) {
                    remove_dir_recursive_local(lvl_dir);
                }
            }
        } else if (it->is_image && (_stricmp(it->domain, "imagescustomres") == 0 ||
                   (_stricmp(it->domain, "levels") == 0 && it->sub_dir && (_stricmp(it->sub_dir, "cached_thumbnails") == 0 || _stricmp(it->sub_dir, "perm_thumbnails") == 0)))) {
            char dir_p[MAX_PATH];
            snprintf(dir_p, sizeof(dir_p), "%s\\%s", target_zuma_dir, rel_dir_bs);
            if (GetFileAttributesA(dir_p) != INVALID_FILE_ATTRIBUTES) {
                delete_matching_image_stems_in_dir(dir_p, it->stem);
            }
        } else {
            char dst_p[MAX_PATH];
            snprintf(dst_p, sizeof(dst_p), "%s\\%s\\%s", target_zuma_dir, rel_dir_bs, exact_fname);
            SetFileAttributesA(dst_p, FILE_ATTRIBUTE_NORMAL);
            DeleteFileA(dst_p);
        }
    }
    }

    DeleteFileA(fg_marker);

    /* Clean legacy levels_zcplx.xml if present */
    char old_zcplx_xml[MAX_PATH];
    snprintf(old_zcplx_xml, sizeof(old_zcplx_xml), "%s\\levels\\levels_zcplx.xml", target_zuma_dir);
    DeleteFileA(old_zcplx_xml);

    /* 2. Restore every domain subdirectory inside bak/ back into target root */
    char bak_search[MAX_PATH];
    snprintf(bak_search, sizeof(bak_search), "%s\\bak\\*", target_zuma_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(bak_search, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;

            char bak_dom[MAX_PATH], dst_dom[MAX_PATH];
            snprintf(bak_dom, sizeof(bak_dom), "%s\\bak\\%s", target_zuma_dir, fd.cFileName);
            snprintf(dst_dom, sizeof(dst_dom), "%s\\%s", target_zuma_dir, fd.cFileName);
            restore_bak_domain_recursive(bak_dom, dst_dom);
            restored_domains++;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }

    if (logger && restored_domains > 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "[RESTORE] Restored %d backed-up asset domain(s) from bak\\.", restored_domains);
        logger(msg);
    }
    return true;
}
