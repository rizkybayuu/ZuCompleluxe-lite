#ifndef ZC_FONT_ATLAS_FT_H
#define ZC_FONT_ATLAS_FT_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Locate bundled ZuCompleluxe TTF fonts (Atkinson Hyperlegible & JetBrains Mono),
 * rasterize ASCII 32..126 via FreeType2 into a 1024x1024 RGBA atlas, and stage it
 * for zc_clay_gles via zc_clay_gles_upload_atlas().
 *
 * Returns 0 on success, negative on error.
 */
int zc_font_atlas_init_ft(const char *optional_font_dir);

/**
 * Locate Windows Segoe UI or closest Linux humanist sans-serif system font
 * (Segoe UI -> Noto Sans -> Source Sans Pro -> Carlito -> Liberation Sans -> DejaVu Sans)
 * and rasterize 1:1 DLL Checker metrics matching Windows `zumadllchecker.dll.c`:
 *  - ZC_FONT_REGULAR      : Normal 12px (Segoe UI 15px GDI cell)
 *  - ZC_FONT_BOLD         : SemiBold 12px
 *  - ZC_FONT_MONO_REGULAR : Note Regular 10px (Segoe UI 13px GDI cell)
 *  - ZC_FONT_MONO_BOLD    : Bold 12px
 *  - ZC_FONT_TITLE_BOLD   : Bold 12px
 * Falls back cleanly to zc_font_atlas_init_ft(NULL) if no system font exists.
 */
int zc_font_atlas_init_checker_ft(void);
int zc_font_atlas_init_error_ft(const char *optional_font_dir);

#ifdef __cplusplus
}
#endif

#endif /* ZC_FONT_ATLAS_FT_H */
