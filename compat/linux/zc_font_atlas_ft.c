#include "zc_font_atlas_ft.h"
#include "../android/patcher/jni/zc_clay_gles.h"
#include "../common/zc_platform.h"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TAG "ZcFontFT"

static int reg_exists(const char *p) {
    struct stat st;
    return (p && p[0] && stat(p, &st) == 0 && S_ISREG(st.st_mode));
}

static void resolve_exe_dir(char *out, size_t out_sz) {
    char buf[1024];
    if (zc_get_self_exe_path(buf, sizeof(buf))) {
        char *sl = strrchr(buf, '/');
        if (sl) {
            *sl = '\0';
            snprintf(out, out_sz, "%s", buf);
            return;
        }
    }
    snprintf(out, out_sz, ".");
}

static int find_font_file(const char *explicit_dir, const char *filename, char *out, size_t out_sz) {
    if (explicit_dir && explicit_dir[0]) {
        snprintf(out, out_sz, "%s/%s", explicit_dir, filename);
        if (reg_exists(out)) return 1;
    }

    const char *appdir = getenv("ZC_APPDIR");
    if (!appdir || !appdir[0]) appdir = getenv("APPDIR");
    if (appdir && appdir[0]) {
        snprintf(out, out_sz, "%s/usr/share/zucompleluxe/fonts/%s", appdir, filename);
        if (reg_exists(out)) return 1;
    }

    char self_dir[1024];
    resolve_exe_dir(self_dir, sizeof(self_dir));

    const char *fmts[] = {
        "%s/../Resources/assets/fonts/%s",
        "%s/../Resources/fonts/%s",
        "%s/../share/zucompleluxe/fonts/%s",
        "%s/fonts/%s",
        "%s/../../res/fonts/%s",
        "%s/../../../res/fonts/%s",
        "%s/../../../../res/fonts/%s"
    };
    for (size_t i = 0; i < sizeof(fmts) / sizeof(fmts[0]); ++i) {
        snprintf(out, out_sz, fmts[i], self_dir, filename);
        if (reg_exists(out)) return 1;
    }

    snprintf(out, out_sz, "res/fonts/%s", filename);
    if (reg_exists(out)) return 1;

    return 0;
}

static int rasterize_ft_atlas_paths(const char *const font_paths[ZC_FONT_COUNT],
                                    const int font_px[ZC_FONT_COUNT],
                                    float base_px_size,
                                    bool compact_cell,
                                    const char *atlas_tag) {
    FT_Library ft = NULL;
    if (FT_Init_FreeType(&ft) != 0 || !ft) {
        ZC_LOGE(TAG, "FT_Init_FreeType failed");
        return -1;
    }

    const int atlas_w = 1024;
    const int atlas_h = 1024;

    uint8_t *alpha = (uint8_t *)calloc((size_t)atlas_w * (size_t)atlas_h, 1u);
    if (!alpha) {
        FT_Done_FreeType(ft);
        return -2;
    }

    zc_font_atlas_info_t info;
    memset(&info, 0, sizeof(info));
    info.base_px_size = base_px_size;
    info.atlas_w = atlas_w;
    info.atlas_h = atlas_h;
    info.uploaded = false;

    int pen_x = 2;
    int pen_y = 2;
    int row_h = 0;

    for (int f = 0; f < ZC_FONT_COUNT; ++f) {
        if (f > 0 && row_h > 0) {
            pen_x = 2;
            pen_y += row_h + 2;
            row_h = 0;
        }
        int px = font_px[f];
        float base_px = (float)px;
        info.slot_px_size[f] = base_px;

        const char *fpath = font_paths[f];
        if (!fpath || !fpath[0] || !reg_exists(fpath)) {
            fpath = font_paths[0];
        }
        if (!fpath || !fpath[0] || !reg_exists(fpath)) {
            free(alpha);
            FT_Done_FreeType(ft);
            return -3;
        }

        FT_Face face = NULL;
        if (FT_New_Face(ft, fpath, 0, &face) != 0 || !face) {
            ZC_LOGE(TAG, "FT_New_Face failed for %s", fpath);
            free(alpha);
            FT_Done_FreeType(ft);
            return -4;
        }
        FT_Set_Pixel_Sizes(face, 0, (FT_UInt)px);

        float asc = (float)(face->size->metrics.ascender >> 6);
        float desc = (float)(-(face->size->metrics.descender >> 6));
        if (asc < base_px * 0.6f) asc = base_px * 0.80f;
        if (desc < 2.0f) desc = base_px * 0.25f;
        float line_h = compact_cell ? ceilf(asc + desc + 1.0f) : ceilf(asc + desc + 2.0f);
        int cell_h = (int)line_h;
        int min_h = px + 3;
        if (cell_h < min_h) cell_h = min_h;
        if (compact_cell && cell_h > px + 4) {
            cell_h = px + 4;
        }

        info.ascent[f] = asc;
        info.line_h[f] = (float)cell_h;

        for (int c = ZC_ATLAS_FIRST_CHAR; c <= ZC_ATLAS_LAST_CHAR; ++c) {
            int gi = c - ZC_ATLAS_FIRST_CHAR;
            if (FT_Load_Char(face, (FT_ULong)c, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL) != 0) {
                info.advance[f][gi] = base_px * 0.5f;
                info.gw[f][gi] = base_px * 0.5f;
                info.gh[f][gi] = (float)cell_h;
                continue;
            }

            FT_GlyphSlot slot = face->glyph;
            float adv = (float)slot->advance.x / 64.0f;
            int bmp_w = (int)slot->bitmap.width;
            int bmp_h = (int)slot->bitmap.rows;
            int bmp_l = slot->bitmap_left;
            int bmp_t = slot->bitmap_top;

            int need_w = (int)ceilf(adv);
            if (bmp_l + bmp_w > need_w) need_w = bmp_l + bmp_w;
            if (need_w < 2) need_w = 2;

            if (pen_x + need_w + 2 > atlas_w) {
                pen_x = 2;
                pen_y += row_h + 2;
                row_h = 0;
            }
            if (pen_y + cell_h + 2 > atlas_h) {
                ZC_LOGE(TAG, "Font atlas full (%dx%d)", atlas_w, atlas_h);
                break;
            }
            if (cell_h > row_h) row_h = cell_h;

            int base_row = (int)roundf(asc);
            for (int ry = 0; ry < bmp_h; ++ry) {
                int dy = pen_y + (base_row - bmp_t) + ry;
                if (dy < pen_y || dy >= pen_y + cell_h) continue;
                const uint8_t *srow = slot->bitmap.buffer + ry * slot->bitmap.pitch;
                for (int rx = 0; rx < bmp_w; ++rx) {
                    int dx = pen_x + bmp_l + rx;
                    if (dx < pen_x || dx >= pen_x + need_w) continue;
                    uint8_t a = srow[rx];
                    if (a > alpha[dy * atlas_w + dx]) {
                        alpha[dy * atlas_w + dx] = a;
                    }
                }
            }

            info.advance[f][gi] = adv;
            info.gw[f][gi] = (float)need_w;
            info.gh[f][gi] = (float)cell_h;
            info.u0[f][gi] = (float)pen_x / (float)atlas_w;
            info.v0[f][gi] = (float)pen_y / (float)atlas_h;
            info.u1[f][gi] = (float)(pen_x + need_w) / (float)atlas_w;
            info.v1[f][gi] = (float)(pen_y + cell_h) / (float)atlas_h;

            pen_x += need_w + 2;
        }
        FT_Done_Face(face);
    }

    zc_clay_gles_upload_atlas(&info, alpha, false);
    free(alpha);
    FT_Done_FreeType(ft);
    ZC_LOGI(TAG, "Rasterized FreeType2 5-strike 1:1 %s atlas (%dx%d)", atlas_tag, atlas_w, atlas_h);
    return 0;
}

int zc_font_atlas_init_ft(const char *optional_font_dir) {
    static const char *const kFontNames[ZC_FONT_COUNT] = {
        "AtkinsonHyperlegible-Regular.ttf",
        "AtkinsonHyperlegible-Bold.ttf",
        "JetBrainsMono-Regular.ttf",
        "JetBrainsMono-Bold.ttf",
        "AtkinsonHyperlegible-Bold.ttf"
    };
    static const int kFontPx[ZC_FONT_COUNT] = { 14, 13, 13, 13, 19 };

    char resolved[ZC_FONT_COUNT][1200];
    const char *ptrs[ZC_FONT_COUNT];
    for (int f = 0; f < ZC_FONT_COUNT; ++f) {
        if (!find_font_file(optional_font_dir, kFontNames[f], resolved[f], sizeof(resolved[f]))) {
            ZC_LOGW(TAG, "Font %s not found; trying fallback Regular", kFontNames[f]);
            if (f == 0 || !find_font_file(optional_font_dir, kFontNames[0], resolved[f], sizeof(resolved[f]))) {
                return -3;
            }
        }
        ptrs[f] = resolved[f];
    }
    return rasterize_ft_atlas_paths(ptrs, kFontPx, 14.0f, false, "Patcher");
}

static bool pick_first_existing_font(const char *const *cands, int n_cands, char *out, size_t out_sz) {
    for (int i = 0; i < n_cands; ++i) {
        if (cands[i] && reg_exists(cands[i])) {
            snprintf(out, out_sz, "%s", cands[i]);
            return true;
        }
    }
    return false;
}

static bool resolve_checker_sans_fonts(char *reg_path, size_t reg_sz,
                                       char *sb_path, size_t sb_sz,
                                       char *bd_path, size_t bd_sz) {
    const char *home = getenv("HOME");
    char user_reg[1024] = {0}, user_sb[1024] = {0}, user_bd[1024] = {0};
    if (home && home[0]) {
        snprintf(user_reg, sizeof(user_reg), "%s/.local/share/fonts/segoeui.ttf", home);
        snprintf(user_sb,  sizeof(user_sb),  "%s/.local/share/fonts/seguisb.ttf", home);
        snprintf(user_bd,  sizeof(user_bd),  "%s/.local/share/fonts/segoeuib.ttf", home);
    }

    const char *reg_cands[] = {
        user_reg[0] ? user_reg : NULL,
        "/usr/share/fonts/TTF/segoeui.ttf",
        "/usr/share/fonts/truetype/segoeui.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/TTF/adobe/SourceSansPro-Regular.ttf",
        "/usr/share/fonts/OTF/adobe/SourceSansPro-Regular.otf",
        "/usr/share/fonts/TTF/crosextra/Carlito-Regular.ttf",
        "/usr/share/fonts/TTF/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
    };
    const char *sb_cands[] = {
        user_sb[0] ? user_sb : NULL,
        "/usr/share/fonts/TTF/seguisb.ttf",
        "/usr/share/fonts/truetype/seguisb.ttf",
        "/usr/share/fonts/noto/NotoSans-SemiBold.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-SemiBold.ttf",
        "/usr/share/fonts/TTF/adobe/SourceSansPro-Semibold.ttf",
        "/usr/share/fonts/OTF/adobe/SourceSansPro-Semibold.otf",
        "/usr/share/fonts/TTF/crosextra/Carlito-Bold.ttf",
        "/usr/share/fonts/TTF/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
    };
    const char *bd_cands[] = {
        user_bd[0] ? user_bd : NULL,
        "/usr/share/fonts/TTF/segoeuib.ttf",
        "/usr/share/fonts/truetype/segoeuib.ttf",
        "/usr/share/fonts/noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/TTF/adobe/SourceSansPro-Bold.ttf",
        "/usr/share/fonts/OTF/adobe/SourceSansPro-Bold.otf",
        "/usr/share/fonts/TTF/crosextra/Carlito-Bold.ttf",
        "/usr/share/fonts/TTF/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
    };

    if (!pick_first_existing_font(reg_cands, (int)(sizeof(reg_cands) / sizeof(reg_cands[0])), reg_path, reg_sz)) {
        return false;
    }
    if (!pick_first_existing_font(sb_cands, (int)(sizeof(sb_cands) / sizeof(sb_cands[0])), sb_path, sb_sz)) {
        snprintf(sb_path, sb_sz, "%s", reg_path);
    }
    if (!pick_first_existing_font(bd_cands, (int)(sizeof(bd_cands) / sizeof(bd_cands[0])), bd_path, bd_sz)) {
        snprintf(bd_path, bd_sz, "%s", sb_path);
    }
    return true;
}

int zc_font_atlas_init_checker_ft(void) {
    char reg_path[1024] = {0}, sb_path[1024] = {0}, bd_path[1024] = {0};
    if (!resolve_checker_sans_fonts(reg_path, sizeof(reg_path), sb_path, sizeof(sb_path), bd_path, sizeof(bd_path))) {
        return zc_font_atlas_init_ft(NULL);
    }

    ZC_LOGI(TAG, "Checker system sans fonts: reg=%s semibold=%s bold=%s", reg_path, sb_path, bd_path);

    const char *ptrs[ZC_FONT_COUNT] = {
        reg_path, /* ZC_FONT_REGULAR      (Windows ZDC_FONT_NORMAL)   */
        sb_path,  /* ZC_FONT_BOLD         (Windows ZDC_FONT_SEMIBOLD) */
        reg_path, /* ZC_FONT_MONO_REGULAR (Windows ZDC_FONT_NOTE)     */
        bd_path,  /* ZC_FONT_MONO_BOLD    (Windows ZDC_FONT_BOLD)     */
        bd_path   /* ZC_FONT_TITLE_BOLD                               */
    };
    /* Match Windows GDI CreateFontA(15) (~12px em) and CreateFontA(13) (~10px em) */
    static const int kCheckerPx[ZC_FONT_COUNT] = { 12, 12, 10, 12, 12 };
    return rasterize_ft_atlas_paths(ptrs, kCheckerPx, 12.0f, true, "Checker");
}

int zc_font_atlas_init_error_ft(const char *optional_font_dir) {
    char reg_path[1024] = {0}, sb_path[1024] = {0}, bd_path[1024] = {0};
    if (!resolve_checker_sans_fonts(reg_path, sizeof(reg_path), sb_path, sizeof(sb_path), bd_path, sizeof(bd_path))) {
        return zc_font_atlas_init_ft(optional_font_dir);
    }

    char mono_reg[1024] = {0}, mono_bd[1024] = {0};
    if (!find_font_file(optional_font_dir, "JetBrainsMono-Regular.ttf", mono_reg, sizeof(mono_reg))) {
        snprintf(mono_reg, sizeof(mono_reg), "%s", reg_path);
    }
    if (!find_font_file(optional_font_dir, "JetBrainsMono-Bold.ttf", mono_bd, sizeof(mono_bd))) {
        snprintf(mono_bd, sizeof(mono_bd), "%s", mono_reg[0] ? mono_reg : bd_path);
    }

    ZC_LOGI(TAG, "ErrorReporter hybrid fonts: sans=%s semibold=%s mono=%s", reg_path, sb_path, mono_reg);

    const char *ptrs[ZC_FONT_COUNT] = {
        reg_path, /* ZC_FONT_REGULAR      : Checker UI sans 12px       */
        sb_path,  /* ZC_FONT_BOLD         : Checker UI semibold 12px   */
        mono_reg, /* ZC_FONT_MONO_REGULAR : JetBrains Mono 12px        */
        mono_bd,  /* ZC_FONT_MONO_BOLD    : JetBrains Mono Bold 12px   */
        bd_path   /* ZC_FONT_TITLE_BOLD   : Checker UI title bold 15px */
    };
    static const int kErrPx[ZC_FONT_COUNT] = { 12, 12, 12, 12, 15 };
    return rasterize_ft_atlas_paths(ptrs, kErrPx, 12.0f, true, "ErrorReporter");
}
