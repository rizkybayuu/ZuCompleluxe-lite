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

/* Sidecar DLL Modules (2001 - 2012) */
#define IDR_DLL_CHECKER     2001
#define IDR_DLL_WEBPBG      2002
#define IDR_DLL_WEBPSRITE   2003
#define IDR_DLL_EXTRAPATH   2004
#define IDR_DLL_EXTRACOLOR  2005
#define IDR_DLL_CUSTOMMAP   2006
#define IDR_DLL_CPLXCREDIT  2007
#define IDR_DLL_TESTINGKIT  2008
#define IDR_DLL_DISPLAY     2009
#define IDR_DLL_RESHANDLER  2010
#define IDR_DLL_PRIOLAYER   2011
#define IDR_DLL_PATHATTR    2012

/* Executable Templates & Layout */
#define IDR_EXE_ZUMA_FULL   2060
#define IDR_EXE_ZUMA_LITE   2061
#define IDR_XML_LAYOUT      2100

/* Core Handcrafted Media Assets (2201 - 2217) */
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




/* Custom Level Assets (2400 - 2467) */
#define IDR_LVL_BLACKSWIRLEYC_BLACKSWIRLEYC_1_DAT 2400
#define IDR_LVL_BLACKSWIRLEYC_BLACKSWIRLEYC_2_DAT 2401
#define IDR_LVL_BLACKSWIRLEYC_BLACKSWIRLEYC_JPG 2402
#define IDR_LVL_BLACKSWIRLEYC_SPRITE1_PNG    2403
#define IDR_LVL_BLACKSWIRLEYC_SPRITE2_PNG    2404
#define IDR_LVL_BLACKSWIRLEYC_SPRITE3_PNG    2405
#define IDR_LVL_CACHED_THUMBNAILS_BLACKSWIRLEYC_PNG 2406
#define IDR_LVL_CACHED_THUMBNAILS_CLAWC_PNG  2407
#define IDR_LVL_CACHED_THUMBNAILS_LONGRANGEC_PNG 2408
#define IDR_LVL_CACHED_THUMBNAILS_RIVERBEDC_PNG 2409
#define IDR_LVL_CACHED_THUMBNAILS_SPIRALC_PNG 2410
#define IDR_LVL_CACHED_THUMBNAILS_TARGETGLYPHC_PNG 2411
#define IDR_LVL_CACHED_THUMBNAILS_TILTSPIRALC_PNG 2412
#define IDR_LVL_CACHED_THUMBNAILS_TURNAROUNDC_PNG 2413
#define IDR_LVL_CACHED_THUMBNAILS_TZOMPANTLI_PNG 2414
#define IDR_LVL_CACHED_THUMBNAILS_UNDEROVERC_PNG 2415
#define IDR_LVL_CACHED_THUMBNAILS_WARSHAKC_PNG 2416
#define IDR_LVL_CLAWC_CLAWC_DAT              2417
#define IDR_LVL_CLAWC_CLAWC_JPG              2418
#define IDR_LVL_CLAWC_SPRITE_PNG             2419
#define IDR_LVL_DUMMY_DUMMY_DAT              2420
#define IDR_LVL_LEVELS_XML                   2421
#define IDR_LVL_LONGRANGEC_LONGRANGEC_DAT    2422
#define IDR_LVL_LONGRANGEC_LONGRANGEC_JPG    2423
#define IDR_LVL_LONGRANGEC_SPRITE1_PNG       2424
#define IDR_LVL_LONGRANGEC_SPRITE2_PNG       2425
#define IDR_LVL_LONGRANGEC_SPRITE3_PNG       2426
#define IDR_LVL_LONGRANGEC_SPRITE4_PNG       2427
#define IDR_LVL_LONGRANGEC_SPRITE5_PNG       2428
#define IDR_LVL_LONGRANGEC_SPRITE6_PNG       2429
#define IDR_LVL_RIVERBEDC__QUAKE1_GIF        2430
#define IDR_LVL_RIVERBEDC__QUAKE2_GIF        2431
#define IDR_LVL_RIVERBEDC__QUAKE3_GIF        2432
#define IDR_LVL_RIVERBEDC__QUAKE4_GIF        2433
#define IDR_LVL_RIVERBEDC__QUAKE5_GIF        2434
#define IDR_LVL_RIVERBEDC__QUAKE6_GIF        2435
#define IDR_LVL_RIVERBEDC__QUAKE7_GIF        2436
#define IDR_LVL_RIVERBEDC__QUAKE8_GIF        2437
#define IDR_LVL_RIVERBEDC_RIVERBEDC_DAT      2438
#define IDR_LVL_RIVERBEDC_RIVERBEDC_JPG      2439
#define IDR_LVL_RIVERBEDC_SPRITE1_PNG        2440
#define IDR_LVL_RIVERBEDC_SPRITE2_PNG        2441
#define IDR_LVL_SPIRALC_SPIRALC_DAT          2442
#define IDR_LVL_SPIRALC_SPIRALC_JPG          2443
#define IDR_LVL_SPIRALC_SPRITE1_PNG          2444
#define IDR_LVL_SPIRALC_SPRITE2_PNG          2445
#define IDR_LVL_TARGETGLYPHC_SPRITE1_PNG     2446
#define IDR_LVL_TARGETGLYPHC_SPRITE2_PNG     2447
#define IDR_LVL_TARGETGLYPHC_TARGETGLYPHC_DAT 2448
#define IDR_LVL_TARGETGLYPHC_TARGETGLYPHC_JPG 2449
#define IDR_LVL_TILTSPIRALC_SPRITE1_PNG      2450
#define IDR_LVL_TILTSPIRALC_SPRITE2_PNG      2451
#define IDR_LVL_TILTSPIRALC_SPRITE3_PNG      2452
#define IDR_LVL_TILTSPIRALC_TILTSPIRALC_DAT  2453
#define IDR_LVL_TILTSPIRALC_TILTSPIRALC_JPG  2454
#define IDR_LVL_TURNAROUNDC_SPRITE1_PNG      2455
#define IDR_LVL_TURNAROUNDC_SPRITE2_PNG      2456
#define IDR_LVL_TURNAROUNDC_SPRITE3_PNG      2457
#define IDR_LVL_TURNAROUNDC_TURNAROUNDC_DAT  2458
#define IDR_LVL_TURNAROUNDC_TURNAROUNDC_JPG  2459
#define IDR_LVL_TZOMPANTLI_SPRITE1_PNG       2460
#define IDR_LVL_TZOMPANTLI_SPRITE2_PNG       2461
#define IDR_LVL_TZOMPANTLI_SPRITE3_PNG       2462
#define IDR_LVL_TZOMPANTLI_SPRITE4_PNG       2463
#define IDR_LVL_TZOMPANTLI_TZOMPANTLI_1_DAT  2464
#define IDR_LVL_TZOMPANTLI_TZOMPANTLI_2_DAT  2465
#define IDR_LVL_TZOMPANTLI_TZOMPANTLI_3_DAT  2466
#define IDR_LVL_TZOMPANTLI_TZOMPANTLI_JPG    2467
#define IDR_LVL_UNDEROVERC_SPRITE1_PNG       2468
#define IDR_LVL_UNDEROVERC_SPRITE2_PNG       2469
#define IDR_LVL_UNDEROVERC_SPRITE3_PNG       2470
#define IDR_LVL_UNDEROVERC_UNDEROVERC_DAT    2471
#define IDR_LVL_UNDEROVERC_UNDEROVERC_JPG    2472
#define IDR_LVL_WARSHAKC_SPRITE1_PNG         2473
#define IDR_LVL_WARSHAKC_SPRITE2_PNG         2474
#define IDR_LVL_WARSHAKC_WARSHAKC_DAT        2475
#define IDR_LVL_WARSHAKC_WARSHAKC_JPG        2476
#define IDR_LVL_BLACKSWIRLEYC_OVERLAY        2477
#define IDR_LVL_CLAWC_OVERLAY                2478
#define IDR_LVL_LONGRANGEC_OVERLAY           2479
#define IDR_LVL_RIVERBEDC_OVERLAY            2480
#define IDR_LVL_SPIRALC_OVERLAY              2481
#define IDR_LVL_TARGETGLYPHC_OVERLAY         2482
#define IDR_LVL_TILTSPIRALC_OVERLAY          2483
#define IDR_LVL_TURNAROUNDC_OVERLAY          2484
#define IDR_LVL_TZOMPANTLI_OVERLAY           2485
#define IDR_LVL_UNDEROVERC_OVERLAY           2486
#define IDR_LVL_WARSHAKC_OVERLAY             2487

/* Extracts custom levels for Full-Game mode into <target_zuma_dir>\levels */
bool zc_resource_extract_levels(const char *target_zuma_dir, bool is_lite, zc_log_fn logger);

#ifdef __cplusplus
}
#endif

#endif /* ZC_RESOURCE_H */
