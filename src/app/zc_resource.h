#ifndef ZC_RESOURCE_H
#define ZC_RESOURCE_H

#include <windows.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Application Icon */
#define IDI_APP_ICON        101

/* Fonts */
#define IDR_FONT_ATKINSON_REGULAR    103
#define IDR_FONT_ATKINSON_BOLD       104
#define IDR_FONT_JETBRAINS_REGULAR   105
#define IDR_FONT_JETBRAINS_BOLD      106

/* Sidecar DLL Modules (2001 - 2015) */
#define IDR_DLL_CHECKER     2001
#define IDR_DLL_WEBPLOADER  2002
#define IDR_DLL_WEBPPLAYER  2003
#define IDR_DLL_EXTRAPATH   2004
#define IDR_DLL_EXTRACOLOR  2005
#define IDR_DLL_CUSTOMMAP   2006
#define IDR_DLL_CPLXCREDIT  2007
#define IDR_DLL_TESTINGKIT  2008
#define IDR_DLL_DISPLAY     2009
#define IDR_DLL_RESHANDLER  2010
#define IDR_DLL_PRIORITY    2011
#define IDR_DLL_PATHATTR    2012
#define IDR_DLL_OVERLAY     2013
#define IDR_DLL_BLENDS      2014
#define IDR_DLL_TRANSITION  2015
#define IDR_DLL_EXTRAOPTION 2016
#define IDR_DLL_COLORBLIND  2017
#define IDR_DLL_ERRORREPORT 2018

/* Configuration XMLs */
#define IDR_XML_LAYOUT      2100
#define IDR_XML_OVERLAY     2101
#define IDR_XML_TRANSITIONS 2102

/* Core Handcrafted Media Assets (2201 - 2218) */
#define IDR_ASSET_BALL_BLACK         2201
#define IDR_ASSET_BALL_CREAM         2202
#define IDR_ASSET_BALL_CYAN          2203
#define IDR_ASSET_BALL_NAVY          2204
#define IDR_ASSET_BALL_ORANGE        2205
#define IDR_ASSET_BALL_BROWN         2215
#define IDR_ASSET_ADVDOOR5           2206
#define IDR_ASSET_ADVTEMPLE5         2207
#define IDR_ASSET_ADVTEMPLE5_MASK    2208
#define IDR_ASSET_HELPBACK           2209
#define IDR_ASSET_HELPFRONT          2210
#define IDR_ASSET_HELPFRONT_MASK     2211
#define IDR_ASSET_TUT_MOUSE          2212
#define IDR_ASSET_OUTSCREEN          2213
#define IDR_ASSET_BADOTZ_EXTRA       2214
#define IDR_ASSET_BASYMBOL           2216
#define IDR_ASSET_BADOTSYMBOL        2217
#define IDR_ASSET_ZCLOGO             2218

/* 22 Menubar Reconstruction Tiles (2260 - 2281) */
#define IDR_MB_BRIDGE_A              2260
#define IDR_MB_MASK_BRIDGE_A         2261
#define IDR_MB_BRIDGE_B              2262
#define IDR_MB_MASK_BRIDGE_B         2263
#define IDR_MB_BRIDGE_C              2264
#define IDR_MB_MASK_BRIDGE_C         2265
#define IDR_MB_BRIDGE_D              2266
#define IDR_MB_MASK_BRIDGE_D         2267
#define IDR_MB_SWIRL_15              2268
#define IDR_MB_MASK_SWIRL_15         2269
#define IDR_MB_SWIRL_26B             2270
#define IDR_MB_MASK_SWIRL_26B        2271
#define IDR_MB_SWIRL_26C             2272
#define IDR_MB_MASK_SWIRL_26C        2273
#define IDR_MB_PILLAR_L              2274
#define IDR_MB_MASK_PILLAR_L         2275
#define IDR_MB_PILLAR_R              2276
#define IDR_MB_MASK_PILLAR_R         2277
#define IDR_MB_BOTTOM_L              2278
#define IDR_MB_MASK_BOTTOM_L         2279
#define IDR_MB_BOTTOM_R              2280
#define IDR_MB_MASK_BOTTOM_R         2281

typedef void (*zc_log_fn)(const char *msg);

/* Extracts a single RCDATA resource to file on disk */
bool zc_resource_extract_to_file(int res_id, const char *dest_path);

/* Gets raw pointer and size to an embedded resource */
const void *zc_resource_get_bytes(int res_id, size_t *out_size);

/* Extracts all embedded sidecar DLLs into <target_zuma_dir>\modules */
bool zc_resource_extract_sidecars(const char *target_zuma_dir, bool is_lite, const bool *comp_checked, zc_log_fn logger);

/* Extracts embedded assets into <target_zuma_dir> (properties/layout.xml, media balls, powerups, etc.) */
bool zc_resource_extract_assets(const char *target_zuma_dir, bool is_lite, bool official_spheres, const bool *comp_checked, zc_log_fn logger);




/* Dynamic adaptive manifest entry for assets/full-game/ (generated at build time) */
typedef struct {
    int res_id;
    const char *domain;   /* Top-level folder under assets/full-game (levels, imagescustomres, etc.) */
    const char *sub_dir;  /* First subdirectory under domain (level ID, perm_thumbnails, cached_thumbnails, etc.) or "" */
    const char *rel_path; /* Relative path from target root using '/' */
    const char *stem;     /* Lowercased base filename without extension */
    bool is_image;
} ZCFullGameItem;

/* Checks whether a stem/filename is overridden by assets/full-game/imagescustomres/ */
bool zc_fullgame_is_overridden_customres(const char *stem_or_name);

/* Checks whether a PNG or WebP file carries a native alpha channel */
bool zc_file_has_native_alpha(const char *file_path);

/* Moves legacy underscore alpha masks (_<stem>.* / <stem>_.*) to bak\images\ for any native-alpha PNG/WebP */
bool zc_resource_backup_native_alpha_masks(const char *target_zuma_dir, zc_log_fn logger);

/* Option-A per-item adaptive backup before deploying Full-Game assets */
bool zc_resource_backup_fullgame_conflicts(const char *target_zuma_dir, bool allow_customres, bool backup_existing_customres, zc_log_fn logger);

/* Deploys all adaptive Full-Game assets into target_zuma_dir */
bool zc_resource_extract_fullgame(const char *target_zuma_dir, bool allow_customres, zc_log_fn logger);

/* Cleans up deployed Full-Game items and restores all backed-up domains from bak/<domain> */
bool zc_resource_restore_fullgame_domains(const char *target_zuma_dir, zc_log_fn logger);

#ifdef __cplusplus
}
#endif

#endif /* ZC_RESOURCE_H */
