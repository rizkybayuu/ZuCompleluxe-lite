#include "zc_resource.h"
#include "zc_image_scaler.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
        { IDR_DLL_PRIOLAYER,  "zumapriolayer.dll",   false, 3 },
        { IDR_DLL_PATHATTR,   "zumapathattr.dll",    false, 9 },
        { IDR_DLL_WEBPBG,     "zumawebpbg.dll",      true,  10 },
        { IDR_DLL_WEBPSRITE,  "zumawebpsprite.dll",  true,  11 },
        { IDR_DLL_EXTRAPATH,  "zumaextrapath.dll",   true,  2 },
        { IDR_DLL_EXTRACOLOR, "zumaextracolor.dll",  true,  1 },
    };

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

    /* 1. Layout configuration XML */
    if (!comp_checked || comp_checked[12 /* ZC_COMP_PROP_LAYOUT */]) {
        char layout_dst[MAX_PATH];
        snprintf(layout_dst, sizeof(layout_dst), "%s\\layout.xml", prop_dir);
        if (zc_resource_extract_to_file(IDR_XML_LAYOUT, layout_dst)) {
            if (logger) logger("  [OK] Deployed properties\\layout.xml");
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

    /* Also replicate tut_mouse_r_.jpg -> tut_mouse_m_.jpg if needed */
    if (!comp_checked || comp_checked[51 /* tut_mouse_m */]) {
        char mr_path[MAX_PATH], mm_mask_path[MAX_PATH];
        snprintf(mr_path, sizeof(mr_path), "%s\\tut_mouse_r_.jpg", img_dir);
        snprintf(mm_mask_path, sizeof(mm_mask_path), "%s\\tut_mouse_m_.jpg", img_dir);
        if (GetFileAttributesA(mr_path) != INVALID_FILE_ATTRIBUTES) {
            CopyFileA(mr_path, mm_mask_path, FALSE);
        }
    }

    /* 3. Full Edition: 5 extra color spheres (Official Handcrafted vs Legacy Algorithmic) */
    if (!is_lite) {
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
    }

    return true;
}



/* Custom Levels Manifest Table */
static const struct {
    int res_id;
    const char *rel_path;
} LEVEL_COMMON_ASSETS[] = {
    { 2400, "levels/blackswirleyc/blackswirleyc-1.dat" },
    { 2401, "levels/blackswirleyc/blackswirleyc-2.dat" },
    { 2402, "levels/blackswirleyc/blackswirleyc.jpg" },
    { 2403, "levels/blackswirleyc/sprite1.png" },
    { 2404, "levels/blackswirleyc/sprite2.png" },
    { 2405, "levels/blackswirleyc/sprite3.png" },
    { 2406, "levels/cached_thumbnails/blackswirleyc.png" },
    { 2407, "levels/cached_thumbnails/clawc.png" },
    { 2408, "levels/cached_thumbnails/longrangec.png" },
    { 2409, "levels/cached_thumbnails/riverbedc.png" },
    { 2410, "levels/cached_thumbnails/spiralc.png" },
    { 2411, "levels/cached_thumbnails/targetglyphc.png" },
    { 2412, "levels/cached_thumbnails/tiltspiralc.png" },
    { 2413, "levels/cached_thumbnails/turnaroundc.png" },
    { 2414, "levels/cached_thumbnails/tzompantli.png" },
    { 2415, "levels/cached_thumbnails/underoverc.png" },
    { 2416, "levels/cached_thumbnails/warshakc.png" },
    { 2417, "levels/clawc/clawc.dat" },
    { 2418, "levels/clawc/clawc.jpg" },
    { 2419, "levels/clawc/sprite.png" },
    { 2420, "levels/dummy/dummy.dat" },
    { 2421, "levels/levels.xml" },
    { 2422, "levels/longrangec/longrangec.dat" },
    { 2423, "levels/longrangec/longrangec.jpg" },
    { 2424, "levels/longrangec/sprite1.png" },
    { 2425, "levels/longrangec/sprite2.png" },
    { 2426, "levels/longrangec/sprite3.png" },
    { 2427, "levels/longrangec/sprite4.png" },
    { 2428, "levels/longrangec/sprite5.png" },
    { 2429, "levels/longrangec/sprite6.png" },
    { 2430, "levels/riverbedc/_quake1.gif" },
    { 2431, "levels/riverbedc/_quake2.gif" },
    { 2432, "levels/riverbedc/_quake3.gif" },
    { 2433, "levels/riverbedc/_quake4.gif" },
    { 2434, "levels/riverbedc/_quake5.gif" },
    { 2435, "levels/riverbedc/_quake6.gif" },
    { 2436, "levels/riverbedc/_quake7.gif" },
    { 2437, "levels/riverbedc/_quake8.gif" },
    { 2438, "levels/riverbedc/riverbedc.dat" },
    { 2439, "levels/riverbedc/riverbedc.jpg" },
    { 2440, "levels/riverbedc/sprite1.png" },
    { 2441, "levels/riverbedc/sprite2.png" },
    { 2442, "levels/spiralc/spiralc.dat" },
    { 2443, "levels/spiralc/spiralc.jpg" },
    { 2444, "levels/spiralc/sprite1.png" },
    { 2445, "levels/spiralc/sprite2.png" },
    { 2446, "levels/targetglyphc/sprite1.png" },
    { 2447, "levels/targetglyphc/sprite2.png" },
    { 2448, "levels/targetglyphc/targetglyphc.dat" },
    { 2449, "levels/targetglyphc/targetglyphc.jpg" },
    { 2450, "levels/tiltspiralc/sprite1.png" },
    { 2451, "levels/tiltspiralc/sprite2.png" },
    { 2452, "levels/tiltspiralc/sprite3.png" },
    { 2453, "levels/tiltspiralc/tiltspiralc.dat" },
    { 2454, "levels/tiltspiralc/tiltspiralc.jpg" },
    { 2455, "levels/turnaroundc/sprite1.png" },
    { 2456, "levels/turnaroundc/sprite2.png" },
    { 2457, "levels/turnaroundc/sprite3.png" },
    { 2458, "levels/turnaroundc/turnaroundc.dat" },
    { 2459, "levels/turnaroundc/turnaroundc.jpg" },
    { 2460, "levels/tzompantli/sprite1.png" },
    { 2461, "levels/tzompantli/sprite2.png" },
    { 2462, "levels/tzompantli/sprite3.png" },
    { 2463, "levels/tzompantli/sprite4.png" },
    { 2464, "levels/tzompantli/tzompantli-1.dat" },
    { 2465, "levels/tzompantli/tzompantli-2.dat" },
    { 2466, "levels/tzompantli/tzompantli-3.dat" },
    { 2467, "levels/tzompantli/tzompantli.jpg" },
    { 2468, "levels/underoverc/sprite1.png" },
    { 2469, "levels/underoverc/sprite2.png" },
    { 2470, "levels/underoverc/sprite3.png" },
    { 2471, "levels/underoverc/underoverc.dat" },
    { 2472, "levels/underoverc/underoverc.jpg" },
    { 2473, "levels/warshakc/sprite1.png" },
    { 2474, "levels/warshakc/sprite2.png" },
    { 2475, "levels/warshakc/warshakc.dat" },
    { 2476, "levels/warshakc/warshakc.jpg" },
};

static const struct {
    int res_id;
    const char *dir_name;
} LEVEL_OVERLAYS[] = {
    { 2477, "blackswirleyc" },
    { 2478, "clawc" },
    { 2479, "longrangec" },
    { 2480, "riverbedc" },
    { 2481, "spiralc" },
    { 2482, "targetglyphc" },
    { 2483, "tiltspiralc" },
    { 2484, "turnaroundc" },
    { 2485, "tzompantli" },
    { 2486, "underoverc" },
    { 2487, "warshakc" },
};

bool zc_resource_extract_levels(const char *target_zuma_dir, bool is_lite, zc_log_fn logger) {
    if (!target_zuma_dir) return false;
    char path[MAX_PATH];

    if (logger) logger("[LEVELS] Extracting custom level assets (Full-Game Mode)...");

    /* 1. Extract common assets (dat tracks, jpg backgrounds, png sprites, thumbnails) */
    size_t count = sizeof(LEVEL_COMMON_ASSETS) / sizeof(LEVEL_COMMON_ASSETS[0]);
    for (size_t i = 0; i < count; i++) {
        snprintf(path, sizeof(path), "%s/%s", target_zuma_dir, LEVEL_COMMON_ASSETS[i].rel_path);
        if (!zc_resource_extract_to_file(LEVEL_COMMON_ASSETS[i].res_id, path)) {
            char err[MAX_PATH + 64];
            snprintf(err, sizeof(err), "[ERROR] Failed to extract level asset: %s", LEVEL_COMMON_ASSETS[i].rel_path);
            if (logger) logger(err);
            return false;
        }
    }

    /* 2. Extract overlays (overlay.webp for Full, overlay.png for Lite) */
    size_t ov_count = sizeof(LEVEL_OVERLAYS) / sizeof(LEVEL_OVERLAYS[0]);
    for (size_t i = 0; i < ov_count; i++) {
        const char *ext = is_lite ? "png" : "webp";
        if (is_lite) {
            char stale_path[MAX_PATH];
            snprintf(stale_path, sizeof(stale_path), "%s/levels/%s/overlay.webp", target_zuma_dir, LEVEL_OVERLAYS[i].dir_name);
            DeleteFileA(stale_path);
        }
        snprintf(path, sizeof(path), "%s/levels/%s/overlay.%s", target_zuma_dir, LEVEL_OVERLAYS[i].dir_name, ext);
        if (!zc_resource_extract_to_file(LEVEL_OVERLAYS[i].res_id, path)) {
            char err[MAX_PATH + 64];
            snprintf(err, sizeof(err), "[ERROR] Failed to extract overlay for level: %s", LEVEL_OVERLAYS[i].dir_name);
            if (logger) logger(err);
            return false;
        }
    }

    if (logger) logger("[LEVELS] Custom levels installed successfully (spiralc, clawc, blackswirleyc, etc.)!");
    return true;
}
