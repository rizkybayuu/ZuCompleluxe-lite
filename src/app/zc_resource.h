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
#define IDR_DLL_EXTRACURVE  2004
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
#define IDR_DLL_EXTRASKIN   2019
#define IDR_DLL_CUSTOMPATH  2020
#define IDR_DLL_COLORRAMP   2021
#define IDR_DLL_ACHIEVEMENT 2022
#define IDR_DLL_EXTRAADV    2023
#define IDR_DLL_POPUP       2024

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
#define IDR_ASSET_BADOTZ_EXTRA       2214
#define IDR_ASSET_BASYMBOL           2216
#define IDR_ASSET_BADOTSYMBOL        2217
#define IDR_ASSET_ZCLOGO             2218

/* Achievement & Reward JPG+Alpha Pairs (2220 - 2265) */
#define IDR_ASSET_ACH_CARD_TROPHIES        2220
#define IDR_ASSET_ACH_CARD_TROPHIES_A      2221
#define IDR_ASSET_ACH_REW_ICONS40          2222
#define IDR_ASSET_ACH_REW_ICONS40_A        2223
#define IDR_ASSET_ACH_REW_ICONS40_LOCK     2224
#define IDR_ASSET_ACH_REW_ICONS40_LOCK_A   2225
#define IDR_ASSET_ACH_FROG_EMERALD         2226
#define IDR_ASSET_ACH_FROG_EMERALD_A       2227
#define IDR_ASSET_ACH_FROG_EMERALD_TOP     2228
#define IDR_ASSET_ACH_FROG_EMERALD_TOP_A   2229
#define IDR_ASSET_ACH_FROG_EMERALD_TNG     2230
#define IDR_ASSET_ACH_FROG_EMERALD_TNG_A   2231
#define IDR_ASSET_ACH_FROG_EMERALD_EYE     2232
#define IDR_ASSET_ACH_FROG_EMERALD_EYE_A   2233
#define IDR_ASSET_ACH_FROG_OBSIDIAN        2234
#define IDR_ASSET_ACH_FROG_OBSIDIAN_A      2235
#define IDR_ASSET_ACH_FROG_OBSIDIAN_TOP    2236
#define IDR_ASSET_ACH_FROG_OBSIDIAN_TOP_A  2237
#define IDR_ASSET_ACH_FROG_OBSIDIAN_TNG    2238
#define IDR_ASSET_ACH_FROG_OBSIDIAN_TNG_A  2239
#define IDR_ASSET_ACH_FROG_OBSIDIAN_EYE    2240
#define IDR_ASSET_ACH_FROG_OBSIDIAN_EYE_A  2241
#define IDR_ASSET_ACH_FROG_SUNGOD          2242
#define IDR_ASSET_ACH_FROG_SUNGOD_A        2243
#define IDR_ASSET_ACH_FROG_SUNGOD_TOP      2244
#define IDR_ASSET_ACH_FROG_SUNGOD_TOP_A    2245
#define IDR_ASSET_ACH_FROG_SUNGOD_TNG      2246
#define IDR_ASSET_ACH_FROG_SUNGOD_TNG_A    2247
#define IDR_ASSET_ACH_FROG_SUNGOD_EYE      2248
#define IDR_ASSET_ACH_FROG_SUNGOD_EYE_A    2249
#define IDR_ASSET_ACH_FROG_COSMIC          2250
#define IDR_ASSET_ACH_FROG_COSMIC_A        2251
#define IDR_ASSET_ACH_FROG_COSMIC_TOP      2252
#define IDR_ASSET_ACH_FROG_COSMIC_TOP_A    2253
#define IDR_ASSET_ACH_FROG_COSMIC_TNG      2254
#define IDR_ASSET_ACH_FROG_COSMIC_TNG_A    2255
#define IDR_ASSET_ACH_FROG_COSMIC_EYE      2256
#define IDR_ASSET_ACH_FROG_COSMIC_EYE_A    2257
#define IDR_ASSET_ACH_FROG_PRISMATIC       2258
#define IDR_ASSET_ACH_FROG_PRISMATIC_A     2259
#define IDR_ASSET_ACH_FROG_PRISMATIC_TOP   2260
#define IDR_ASSET_ACH_FROG_PRISMATIC_TOP_A 2261
#define IDR_ASSET_ACH_FROG_PRISMATIC_TNG   2262
#define IDR_ASSET_ACH_FROG_PRISMATIC_TNG_A 2263
#define IDR_ASSET_ACH_FROG_PRISMATIC_EYE   2264
#define IDR_ASSET_ACH_FROG_PRISMATIC_EYE_A 2265
#define IDR_ASSET_ACH_MM_TROPHIES          2266
#define IDR_ASSET_ACH_MM_TROPHIES_A        2267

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
