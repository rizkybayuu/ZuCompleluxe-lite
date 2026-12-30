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

typedef struct {
    char *name;
    uint16_t method;
    uint32_t crc;
    uint32_t comp_sz;
    uint32_t uncomp_sz;
    uint32_t local_off;
} ZCZipEntry;

typedef struct {
    FILE *fp;
    uint64_t zip_base;
    ZCZipEntry *entries;
    size_t count;
} ZCZipOverlay;

static bool zc_zip_overlay_open(ZCZipOverlay *z);
static void zc_zip_overlay_close(ZCZipOverlay *z);
static bool zc_zip_overlay_extract(const ZCZipOverlay *z, const char *zip_name, const char *dest_path);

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
        { IDR_DLL_EXTRASKIN,   "zumaextraskin.dll",  false, 141 },
        { IDR_DLL_CUSTOMPATH,  "zumacustompath.dll", false, 142 },
        { IDR_DLL_COLORRAMP,   "zumacolorramp.dll",   false, 143 },
        { IDR_DLL_ACHIEVEMENT, "zumaachievement.dll", false, 144 },
        { IDR_DLL_EXTRAADV,    "zumaextraadv.dll",    false, 145 },
        { IDR_DLL_POPUP,       "zumapopup.dll",       false, 146 },
        { IDR_DLL_WEBPLOADER,  "zumawebploader.dll",  true,  10  },
        { IDR_DLL_WEBPPLAYER, "zumawebpplayer.dll",  true,  11 },
        { IDR_DLL_OVERLAY,    "zumaoverlay.dll",     true,  130 },
        { IDR_DLL_TRANSITION, "zumatransition.dll",  true,  133 },
        { IDR_DLL_EXTRACURVE, "zumaextracurve.dll",  false, 2 },
        { IDR_DLL_EXTRACOLOR, "zumaextracolor.dll",  false, 1 },
    };

    /* Also clean legacy split/merged DLL names if upgrading an older patch directory */
    static const char *legacy_dlls[] = {
        "zumawebpbg.dll", "zumawebpsprite.dll", "zumapriolayer.dll", "zumablindcolor.dll",
        "zumaextrapath.dll"
    };
    for (size_t i = 0; i < sizeof(legacy_dlls) / sizeof(legacy_dlls[0]); ++i) {
        char old_path[MAX_PATH];
        snprintf(old_path, sizeof(old_path), "%s\\%s", modules_dir, legacy_dlls[i]);
        DeleteFileA(old_path);
    }

    ZCZipOverlay zov;
    memset(&zov, 0, sizeof(zov));
    int zov_state = 0; /* 0 = untested, 1 = open, -1 = unavailable */

    char log_buf[256];
    for (size_t i = 0; i < sizeof(sidecars) / sizeof(sidecars[0]); ++i) {
        char out_path[MAX_PATH];
        snprintf(out_path, sizeof(out_path), "%s\\%s", modules_dir, sidecars[i].name);
        if (is_lite && sidecars[i].full_only) {
            DeleteFileA(out_path);
            continue;
        }
        if (sidecars[i].comp_idx >= 0 && comp_checked && !comp_checked[sidecars[i].comp_idx]) continue;

        bool ok = zc_resource_extract_to_file(sidecars[i].id, out_path);
        if (!ok) {
            if (zov_state == 0) {
                zov_state = zc_zip_overlay_open(&zov) ? 1 : -1;
            }
            if (zov_state == 1) {
                char zip_entry[MAX_PATH];
                snprintf(zip_entry, sizeof(zip_entry), "assets/modules/%s", sidecars[i].name);
                ok = zc_zip_overlay_extract(&zov, zip_entry, out_path);
            }
        }
        if (ok) {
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

    if (zov_state == 1) zc_zip_overlay_close(&zov);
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
        { IDR_ASSET_BASYMBOL,        "_baSymbol.jpg",           137 /* Colorblind ball symbol alpha sheet */ },
        { IDR_ASSET_BADOTSYMBOL,     "_baDotSymbol.jpg",        138 /* Colorblind frog dot symbol alpha sheet */ },
        { IDR_ASSET_ZCLOGO,          "zumacompleluxelogo.png",  139 /* Credits logo banner */ },
        { IDR_ASSET_ACH_CARD_TROPHIES,        "ach_card_trophies_6x1_sheet.jpg",  144 },
        { IDR_ASSET_ACH_CARD_TROPHIES_A,      "_ach_card_trophies_6x1_sheet.jpg", 144 },
        { IDR_ASSET_ACH_MM_TROPHIES,          "ach_mm_trophies_6x3_sheet.jpg",    144 },
        { IDR_ASSET_ACH_MM_TROPHIES_A,        "_ach_mm_trophies_6x3_sheet.jpg",   144 },
        { IDR_ASSET_ACH_REW_ICONS40,          "ach_reward_icons_40.jpg",          144 },
        { IDR_ASSET_ACH_REW_ICONS40_A,        "_ach_reward_icons_40.jpg",         144 },
        { IDR_ASSET_ACH_REW_ICONS40_LOCK,     "ach_reward_icons_locked_40.jpg",   144 },
        { IDR_ASSET_ACH_REW_ICONS40_LOCK_A,   "_ach_reward_icons_locked_40.jpg",  144 },
        { IDR_ASSET_ACH_FROG_EMERALD,         "ach_frog_emerald.jpg",             144 },
        { IDR_ASSET_ACH_FROG_EMERALD_A,       "_ach_frog_emerald.jpg",            144 },
        { IDR_ASSET_ACH_FROG_EMERALD_TOP,     "ach_frog_emerald_top.jpg",         144 },
        { IDR_ASSET_ACH_FROG_EMERALD_TOP_A,   "_ach_frog_emerald_top.jpg",        144 },
        { IDR_ASSET_ACH_FROG_EMERALD_TNG,     "ach_frog_emerald_tongue.jpg",      144 },
        { IDR_ASSET_ACH_FROG_EMERALD_TNG_A,   "_ach_frog_emerald_tongue.jpg",     144 },
        { IDR_ASSET_ACH_FROG_EMERALD_EYE,     "ach_frog_emerald_eyeblink.jpg",    144 },
        { IDR_ASSET_ACH_FROG_EMERALD_EYE_A,   "_ach_frog_emerald_eyeblink.jpg",   144 },
        { IDR_ASSET_ACH_FROG_OBSIDIAN,        "ach_frog_obsidian.jpg",            144 },
        { IDR_ASSET_ACH_FROG_OBSIDIAN_A,      "_ach_frog_obsidian.jpg",           144 },
        { IDR_ASSET_ACH_FROG_OBSIDIAN_TOP,    "ach_frog_obsidian_top.jpg",        144 },
        { IDR_ASSET_ACH_FROG_OBSIDIAN_TOP_A,  "_ach_frog_obsidian_top.jpg",       144 },
        { IDR_ASSET_ACH_FROG_OBSIDIAN_TNG,    "ach_frog_obsidian_tongue.jpg",     144 },
        { IDR_ASSET_ACH_FROG_OBSIDIAN_TNG_A,  "_ach_frog_obsidian_tongue.jpg",    144 },
        { IDR_ASSET_ACH_FROG_OBSIDIAN_EYE,    "ach_frog_obsidian_eyeblink.jpg",   144 },
        { IDR_ASSET_ACH_FROG_OBSIDIAN_EYE_A,  "_ach_frog_obsidian_eyeblink.jpg",  144 },
        { IDR_ASSET_ACH_FROG_SUNGOD,          "ach_frog_sungod.jpg",              144 },
        { IDR_ASSET_ACH_FROG_SUNGOD_A,        "_ach_frog_sungod.jpg",             144 },
        { IDR_ASSET_ACH_FROG_SUNGOD_TOP,      "ach_frog_sungod_top.jpg",          144 },
        { IDR_ASSET_ACH_FROG_SUNGOD_TOP_A,    "_ach_frog_sungod_top.jpg",         144 },
        { IDR_ASSET_ACH_FROG_SUNGOD_TNG,      "ach_frog_sungod_tongue.jpg",       144 },
        { IDR_ASSET_ACH_FROG_SUNGOD_TNG_A,    "_ach_frog_sungod_tongue.jpg",      144 },
        { IDR_ASSET_ACH_FROG_SUNGOD_EYE,      "ach_frog_sungod_eyeblink.jpg",     144 },
        { IDR_ASSET_ACH_FROG_SUNGOD_EYE_A,    "_ach_frog_sungod_eyeblink.jpg",    144 },
        { IDR_ASSET_ACH_FROG_COSMIC,          "ach_frog_cosmic.jpg",              144 },
        { IDR_ASSET_ACH_FROG_COSMIC_A,        "_ach_frog_cosmic.jpg",             144 },
        { IDR_ASSET_ACH_FROG_COSMIC_TOP,      "ach_frog_cosmic_top.jpg",          144 },
        { IDR_ASSET_ACH_FROG_COSMIC_TOP_A,    "_ach_frog_cosmic_top.jpg",         144 },
        { IDR_ASSET_ACH_FROG_COSMIC_TNG,      "ach_frog_cosmic_tongue.jpg",       144 },
        { IDR_ASSET_ACH_FROG_COSMIC_TNG_A,    "_ach_frog_cosmic_tongue.jpg",      144 },
        { IDR_ASSET_ACH_FROG_COSMIC_EYE,      "ach_frog_cosmic_eyeblink.jpg",     144 },
        { IDR_ASSET_ACH_FROG_COSMIC_EYE_A,    "_ach_frog_cosmic_eyeblink.jpg",    144 },
        { IDR_ASSET_ACH_FROG_PRISMATIC,       "ach_frog_prismatic.jpg",           144 },
        { IDR_ASSET_ACH_FROG_PRISMATIC_A,     "_ach_frog_prismatic.jpg",          144 },
        { IDR_ASSET_ACH_FROG_PRISMATIC_TOP,   "ach_frog_prismatic_top.jpg",       144 },
        { IDR_ASSET_ACH_FROG_PRISMATIC_TOP_A, "_ach_frog_prismatic_top.jpg",      144 },
        { IDR_ASSET_ACH_FROG_PRISMATIC_TNG,   "ach_frog_prismatic_tongue.jpg",    144 },
        { IDR_ASSET_ACH_FROG_PRISMATIC_TNG_A, "_ach_frog_prismatic_tongue.jpg",   144 },
        { IDR_ASSET_ACH_FROG_PRISMATIC_EYE,   "ach_frog_prismatic_eyeblink.jpg",  144 },
        { IDR_ASSET_ACH_FROG_PRISMATIC_EYE_A, "_ach_frog_prismatic_eyeblink.jpg", 144 },
    };

    /* 2. Common media assets (Official Handcrafted mode only; Legacy Algorithmic synthesizes in RAM) */
    char log_buf[256];
    if (official_spheres) {
        for (size_t i = 0; i < sizeof(common_media) / sizeof(common_media[0]); ++i) {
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
    }

    /* Clean up stale legacy .png achievement assets so PopCap ImageLib loads the new .jpg + _*.jpg pairs */
    if (!comp_checked || comp_checked[144]) {
        static const char *const k_legacy_ach_pngs[] = {
            "ach_card_trophies_6x1_sheet.png",
            "ach_mm_trophies_6x3_sheet.png",
            "ach_reward_icons_40.png", "ach_reward_icons_locked_40.png",
            "ach_frog_emerald.png", "ach_frog_emerald_top.png", "ach_frog_emerald_tongue.png", "ach_frog_emerald_eyeblink.png",
            "ach_frog_obsidian.png", "ach_frog_obsidian_top.png", "ach_frog_obsidian_tongue.png", "ach_frog_obsidian_eyeblink.png",
            "ach_frog_sungod.png", "ach_frog_sungod_top.png", "ach_frog_sungod_tongue.png", "ach_frog_sungod_eyeblink.png",
            "ach_frog_cosmic.png", "ach_frog_cosmic_top.png", "ach_frog_cosmic_tongue.png", "ach_frog_cosmic_eyeblink.png",
            "ach_frog_prismatic.png", "ach_frog_prismatic_top.png", "ach_frog_prismatic_tongue.png", "ach_frog_prismatic_eyeblink.png"
        };
        for (size_t i = 0; i < sizeof(k_legacy_ach_pngs) / sizeof(k_legacy_ach_pngs[0]); ++i) {
            char old_p[MAX_PATH];
            snprintf(old_p, sizeof(old_p), "%s\\%s", img_dir, k_legacy_ach_pngs[i]);
            DeleteFileA(old_p);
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

    /* Also replicate tut_mouse_r_.jpg -> tut_mouse_m_.jpg if needed (Official Handcrafted mode only) */
    if (official_spheres && (!comp_checked || comp_checked[51 /* tut_mouse_m */])) {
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
        if (logger) {
            logger("  [INFO] Legacy Algorithmic Mode: extra balls/powerups/UI assets synthesized dynamically at runtime (no synthetic images written).");
        }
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
                if (d == 0) {
                    /* imagescustomres/: only clean legacy masks within imagescustomres/,
                     * never move vanilla images/ files to bak/images/. */
                    char cust_dir[MAX_PATH];
                    snprintf(cust_dir, sizeof(cust_dir), "%s\\imagescustomres", target_zuma_dir);
                    if (GetFileAttributesA(cust_dir) != INVALID_FILE_ATTRIBUTES) {
                        delete_matching_image_stems_in_dir(cust_dir, mask_stems[m]);
                    }
                } else {
                    /* images/: same-folder legacy mask conflict inside images/. */
                    moved_total += backup_matching_image_stems_to_bak(target_zuma_dir, "images", mask_stems[m]);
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
            if (!it->sub_dir || !it->sub_dir[0] ||
                _stricmp(it->sub_dir, "cached_thumbnails") == 0 ||
                _stricmp(it->sub_dir, "perm_thumbnails") == 0) {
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
            /* Never move vanilla images/ files into bak/images/ when deploying into
             * imagescustomres/, so both vanilla (images/) and HD (imagescustomres/)
             * coexist and disabling zumareshandler.dll never causes missing assets.
             * Same-folder conflicts in images/ are handled in the else branch below. */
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
            /* Also suppress legacy _<stem> and <stem>_ alpha masks inside imagescustomres/
             * for native-alpha formats (.png / .webp) when not explicitly provided in imagescustomres/. */
            size_t slen = strlen(it->stem);
            if (it->is_image && has_png_or_webp_ext_ci(it->rel_path) &&
                slen > 0 && it->stem[0] != '_' && it->stem[slen - 1] != '_') {
                char mask_stems[2][136];
                snprintf(mask_stems[0], sizeof(mask_stems[0]), "_%s", it->stem);
                snprintf(mask_stems[1], sizeof(mask_stems[1]), "%s_", it->stem);
                for (int m = 0; m < 2; ++m) {
                    if (fullgame_has_customres_stem(mask_stems[m])) continue;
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

static uint16_t zc_rd16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t zc_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void zc_zip_overlay_close(ZCZipOverlay *z) {
    if (!z) return;
    if (z->fp) fclose(z->fp);
    if (z->entries) {
        for (size_t i = 0; i < z->count; ++i) free(z->entries[i].name);
        free(z->entries);
    }
    memset(z, 0, sizeof(*z));
}

static bool zc_zip_overlay_open(ZCZipOverlay *z) {
    if (!z) return false;
    memset(z, 0, sizeof(*z));
    char exe_path[MAX_PATH];
    if (GetModuleFileNameA(NULL, exe_path, MAX_PATH) == 0) return false;

    FILE *fp = fopen(exe_path, "rb");
    if (!fp) return false;
    if (_fseeki64(fp, 0, SEEK_END) != 0) { fclose(fp); return false; }
    __int64 fsz_i = _ftelli64(fp);
    if (fsz_i < 22) { fclose(fp); return false; }
    uint64_t fsz = (uint64_t)fsz_i;

    /* If Authenticode-signed (e.g. SignPath / signtool), WIN_CERTIFICATE sits at EOF
     * after optional 8-byte alignment zero-padding. Bound ZIP EOCD scan before it. */
    uint64_t zip_end = fsz;
    bool has_authenticode = false;
    {
        uint8_t hdr[4096];
        size_t hdr_read = (fsz < sizeof(hdr)) ? (size_t)fsz : sizeof(hdr);
        if (hdr_read >= 0x100 && _fseeki64(fp, 0, SEEK_SET) == 0 && fread(hdr, 1, hdr_read, fp) == hdr_read) {
            if (hdr[0] == 'M' && hdr[1] == 'Z') {
                uint32_t pe_off = zc_rd32(hdr + 0x3C);
                if (pe_off <= hdr_read - 26u && memcmp(hdr + pe_off, "PE\0\0", 4) == 0) {
                    uint16_t magic = zc_rd16(hdr + pe_off + 24);
                    uint32_t num_rva_off = 0, dd_off = 0;
                    if (magic == 0x010Bu) {
                        num_rva_off = pe_off + 24u + 92u;
                        dd_off = pe_off + 24u + 96u;
                    } else if (magic == 0x020Bu) {
                        num_rva_off = pe_off + 24u + 108u;
                        dd_off = pe_off + 24u + 112u;
                    }
                    if (dd_off > 0 && num_rva_off + 4u <= hdr_read && dd_off + 40u <= hdr_read) {
                        uint32_t num_rva = zc_rd32(hdr + num_rva_off);
                        if (num_rva > 4u) {
                            uint32_t cert_off = zc_rd32(hdr + dd_off + 32u);
                            uint32_t cert_sz = zc_rd32(hdr + dd_off + 36u);
                            if (cert_off >= 22u && cert_sz > 0 &&
                                (uint64_t)cert_off < fsz &&
                                (uint64_t)cert_off + (uint64_t)cert_sz <= fsz) {
                                zip_end = (uint64_t)cert_off;
                                has_authenticode = true;
                            }
                        }
                    }
                }
            }
        }
    }

    size_t tail_sz = (zip_end > 66000u) ? 66000u : (size_t)zip_end;
    uint8_t *tail = (uint8_t *)malloc(tail_sz);
    if (!tail) { fclose(fp); return false; }
    if (_fseeki64(fp, (__int64)(zip_end - tail_sz), SEEK_SET) != 0 ||
        fread(tail, 1, tail_sz, fp) != tail_sz) {
        free(tail);
        fclose(fp);
        return false;
    }

    size_t eocd_rel = SIZE_MAX;
    for (size_t i = tail_sz - 22; ; --i) {
        if (zc_rd32(tail + i) == 0x06054B50u) {
            uint16_t comm_len = zc_rd16(tail + i + 20);
            size_t eocd_end = i + 22u + (size_t)comm_len;
            if (eocd_end == tail_sz) {
                eocd_rel = i;
                break;
            }
            if (has_authenticode && eocd_end <= tail_sz && (tail_sz - eocd_end) <= 8u) {
                bool zeros_only = true;
                for (size_t k = eocd_end; k < tail_sz; ++k) {
                    if (tail[k] != 0) { zeros_only = false; break; }
                }
                if (zeros_only) {
                    eocd_rel = i;
                    break;
                }
            }
        }
        if (i == 0) break;
    }
    if (eocd_rel == SIZE_MAX) {
        free(tail);
        fclose(fp);
        return false;
    }

    uint16_t tot_entries = zc_rd16(tail + eocd_rel + 10);
    uint32_t cd_sz = zc_rd32(tail + eocd_rel + 12);
    uint32_t cd_off = zc_rd32(tail + eocd_rel + 16);
    free(tail);

    uint64_t eocd_abs = (zip_end - tail_sz) + (uint64_t)eocd_rel;
    if ((uint64_t)cd_sz + (uint64_t)cd_off > eocd_abs) {
        fclose(fp);
        return false;
    }
    uint64_t zip_base = eocd_abs - (uint64_t)cd_sz - (uint64_t)cd_off;
    uint64_t cd_abs = zip_base + (uint64_t)cd_off;

    uint8_t *cd = (uint8_t *)malloc(cd_sz ? cd_sz : 1);
    if (!cd) { fclose(fp); return false; }
    if (_fseeki64(fp, (__int64)cd_abs, SEEK_SET) != 0 ||
        (cd_sz > 0 && fread(cd, 1, cd_sz, fp) != cd_sz)) {
        free(cd);
        fclose(fp);
        return false;
    }

    ZCZipEntry *entries = (ZCZipEntry *)calloc(tot_entries ? tot_entries : 1, sizeof(ZCZipEntry));
    if (!entries) { free(cd); fclose(fp); return false; }

    size_t pos = 0;
    size_t parsed = 0;
    while (pos + 46 <= cd_sz && parsed < tot_entries) {
        if (zc_rd32(cd + pos) != 0x02014B50u) break;
        uint16_t method = zc_rd16(cd + pos + 10);
        uint32_t crc = zc_rd32(cd + pos + 16);
        uint32_t comp_sz = zc_rd32(cd + pos + 20);
        uint32_t uncomp_sz = zc_rd32(cd + pos + 24);
        uint16_t nlen = zc_rd16(cd + pos + 28);
        uint16_t exlen = zc_rd16(cd + pos + 30);
        uint16_t cmlen = zc_rd16(cd + pos + 32);
        uint32_t local_off = zc_rd32(cd + pos + 42);
        if (pos + 46 + nlen + exlen + cmlen > cd_sz) break;

        char *nm = (char *)malloc((size_t)nlen + 1);
        if (!nm) break;
        memcpy(nm, cd + pos + 46, nlen);
        nm[nlen] = '\0';

        entries[parsed].name = nm;
        entries[parsed].method = method;
        entries[parsed].crc = crc;
        entries[parsed].comp_sz = comp_sz;
        entries[parsed].uncomp_sz = uncomp_sz;
        entries[parsed].local_off = local_off;
        parsed++;
        pos += 46 + nlen + exlen + cmlen;
    }
    free(cd);

    if (parsed == 0) {
        free(entries);
        fclose(fp);
        return false;
    }

    z->fp = fp;
    z->zip_base = zip_base;
    z->entries = entries;
    z->count = parsed;
    return true;
}

static bool zc_zip_overlay_extract(const ZCZipOverlay *z, const char *zip_name, const char *dest_path) {
    if (!z || !z->fp || !zip_name || !dest_path) return false;
    const ZCZipEntry *found = NULL;
    for (size_t i = 0; i < z->count; ++i) {
        if (_stricmp(z->entries[i].name, zip_name) == 0) {
            found = &z->entries[i];
            break;
        }
    }
    if (!found) return false;

    uint8_t lfh[30];
    if (_fseeki64(z->fp, (__int64)(z->zip_base + (uint64_t)found->local_off), SEEK_SET) != 0 ||
        fread(lfh, 1, 30, z->fp) != 30 ||
        zc_rd32(lfh) != 0x04034B50u) {
        return false;
    }
    uint16_t l_nlen = zc_rd16(lfh + 26);
    uint16_t l_exlen = zc_rd16(lfh + 28);
    uint64_t data_off = z->zip_base + (uint64_t)found->local_off + 30u + (uint64_t)l_nlen + (uint64_t)l_exlen;
    if (_fseeki64(z->fp, (__int64)data_off, SEEK_SET) != 0) return false;

    if (found->comp_sz > 64u * 1024u * 1024u || found->uncomp_sz > 64u * 1024u * 1024u) return false;
    uint8_t *comp = (uint8_t *)malloc(found->comp_sz ? found->comp_sz : 1);
    if (!comp) return false;
    if (found->comp_sz > 0 && fread(comp, 1, found->comp_sz, z->fp) != found->comp_sz) {
        free(comp);
        return false;
    }

    uint8_t *raw = NULL;
    if (found->method == 0) {
        if (found->comp_sz != found->uncomp_sz) { free(comp); return false; }
        raw = comp;
    } else if (found->method == 8) {
        raw = (uint8_t *)malloc(found->uncomp_sz ? found->uncomp_sz : 1);
        if (!raw) { free(comp); return false; }
        z_stream zs;
        memset(&zs, 0, sizeof(zs));
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
            free(raw);
            free(comp);
            return false;
        }
        zs.next_in = comp;
        zs.avail_in = found->comp_sz;
        zs.next_out = raw;
        zs.avail_out = found->uncomp_sz;
        int zrc = inflate(&zs, Z_FINISH);
        uLong got = zs.total_out;
        inflateEnd(&zs);
        free(comp);
        if (zrc != Z_STREAM_END || got != found->uncomp_sz) {
            free(raw);
            return false;
        }
    } else {
        free(comp);
        return false;
    }

    uint32_t actual_crc = (uint32_t)crc32(0L, raw, found->uncomp_sz);
    if (actual_crc != found->crc) {
        free(raw);
        return false;
    }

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

    FILE *out = fopen(dest_path, "wb");
    bool ok = false;
    if (out) {
        ok = (found->uncomp_sz == 0 || fwrite(raw, 1, found->uncomp_sz, out) == found->uncomp_sz);
        fclose(out);
        if (!ok) DeleteFileA(dest_path);
    }
    free(raw);
    return ok;
}

static void append_manifest_line_unique(const char *manifest_path, const char *line) {
    if (!manifest_path || !*manifest_path || !line || !*line) return;
    FILE *fr = fopen(manifest_path, "rb");
    if (fr) {
        char buf[MAX_PATH * 2];
        while (fgets(buf, sizeof(buf), fr)) {
            size_t len = strlen(buf);
            while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = '\0';
            if (_stricmp(buf, line) == 0) {
                fclose(fr);
                return;
            }
        }
        fclose(fr);
    }
    FILE *fa = fopen(manifest_path, "ab");
    if (fa) {
        fprintf(fa, "%s\n", line);
        fclose(fa);
    }
}

static void track_new_parent_dirs_win(const char *target_zuma_dir, const char *dirs_manifest, const char *rel_path) {
    if (!target_zuma_dir || !dirs_manifest || !rel_path) return;
    char rel_norm[MAX_PATH];
    snprintf(rel_norm, sizeof(rel_norm), "%s", rel_path);
    for (char *p = rel_norm; *p; ++p) {
        if (*p == '\\') *p = '/';
    }

    for (char *p = rel_norm; *p; ++p) {
        if (*p == '/' && p != rel_norm) {
            *p = '\0';
            char win_sub[MAX_PATH], abs_sub[MAX_PATH];
            snprintf(win_sub, sizeof(win_sub), "%s", rel_norm);
            for (char *q = win_sub; *q; ++q) {
                if (*q == '/') *q = '\\';
            }
            snprintf(abs_sub, sizeof(abs_sub), "%s\\%s", target_zuma_dir, win_sub);
            if (GetFileAttributesA(abs_sub) == INVALID_FILE_ATTRIBUTES) {
                if (CreateDirectoryA(abs_sub, NULL) || GetFileAttributesA(abs_sub) != INVALID_FILE_ATTRIBUTES) {
                    append_manifest_line_unique(dirs_manifest, rel_norm);
                }
            }
            *p = '/';
        }
    }
}

bool zc_resource_extract_fullgame(const char *target_zuma_dir, bool allow_customres, zc_log_fn logger) {
    if (!target_zuma_dir) return false;
    char path[MAX_PATH];
    int extracted = 0;
    ZCZipOverlay zip_ov;
    bool zip_opened = false;
    bool zip_tried = false;

    char bak_dir[MAX_PATH], files_manifest[MAX_PATH], dirs_manifest[MAX_PATH];
    snprintf(bak_dir, sizeof(bak_dir), "%s\\bak", target_zuma_dir);
    ensure_directory_exists(bak_dir);
    snprintf(files_manifest, sizeof(files_manifest), "%s\\.zc_deployed_manifest.txt", bak_dir);
    snprintf(dirs_manifest, sizeof(dirs_manifest), "%s\\.zc_created_dirs.txt", bak_dir);

    for (size_t i = 0; i < ZC_FULLGAME_ITEM_COUNT; ++i) {
        const ZCFullGameItem *it = &ZC_FULLGAME_ITEMS[i];
        if (!it->rel_path || it->res_id == 0) continue;
        if (!allow_customres && it->domain && _stricmp(it->domain, "imagescustomres") == 0) continue;

        track_new_parent_dirs_win(target_zuma_dir, dirs_manifest, it->rel_path);
        {
            char rel_bs[MAX_PATH], bak_check[MAX_PATH];
            snprintf(rel_bs, sizeof(rel_bs), "%s", it->rel_path);
            for (char *p = rel_bs; *p; ++p) {
                if (*p == '/') *p = '\\';
            }
            snprintf(bak_check, sizeof(bak_check), "%s\\%s", bak_dir, rel_bs);
            if (GetFileAttributesA(bak_check) == INVALID_FILE_ATTRIBUTES) {
                append_manifest_line_unique(files_manifest, it->rel_path);
            }
        }

        snprintf(path, sizeof(path), "%s/%s", target_zuma_dir, it->rel_path);
        bool ok = false;
        if (FindResourceA(GetModuleHandle(NULL), MAKEINTRESOURCEA(it->res_id), RT_RCDATA) != NULL) {
            ok = zc_resource_extract_to_file(it->res_id, path);
        } else {
            if (!zip_tried) {
                zip_tried = true;
                zip_opened = zc_zip_overlay_open(&zip_ov);
            }
            if (zip_opened) {
                char zname[1024];
                snprintf(zname, sizeof(zname), "assets/full-game/%s", it->rel_path);
                ok = zc_zip_overlay_extract(&zip_ov, zname, path);
            }
        }
        if (!ok) {
            if (zip_opened) zc_zip_overlay_close(&zip_ov);
            char err[MAX_PATH + 64];
            snprintf(err, sizeof(err), "[ERROR] Failed to extract Full-Game asset: %s", it->rel_path);
            if (logger) logger(err);
            return false;
        }
        extracted++;
    }

    if (zip_opened) zc_zip_overlay_close(&zip_ov);

    /* Record Full-Game deployment marker so Restore / mode transitions know Full-Game assets were deployed */
    char marker[MAX_PATH];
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
                RemoveDirectoryA(dir_p);
            }
        } else {
            char dst_p[MAX_PATH], dir_p[MAX_PATH];
            snprintf(dst_p, sizeof(dst_p), "%s\\%s\\%s", target_zuma_dir, rel_dir_bs, exact_fname);
            SetFileAttributesA(dst_p, FILE_ATTRIBUTE_NORMAL);
            DeleteFileA(dst_p);
            snprintf(dir_p, sizeof(dir_p), "%s\\%s", target_zuma_dir, rel_dir_bs);
            RemoveDirectoryA(dir_p);
        }
    }
    }

    DeleteFileA(fg_marker);
    {
        char meta_p[MAX_PATH];
        snprintf(meta_p, sizeof(meta_p), "%s\\bak\\.zc_deployed_manifest.txt", target_zuma_dir);
        DeleteFileA(meta_p);
        snprintf(meta_p, sizeof(meta_p), "%s\\bak\\.zc_created_dirs.txt", target_zuma_dir);
        DeleteFileA(meta_p);
        snprintf(meta_p, sizeof(meta_p), "%s\\bak\\.zc_backed_level_dirs.txt", target_zuma_dir);
        DeleteFileA(meta_p);
    }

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
