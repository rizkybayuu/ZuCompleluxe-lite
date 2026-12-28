#include "zc_android_image_scaler.h"
#include "zc_color_tables.h"
#include "../../src/app/zc_proc_assets.h"
#include "../../src/app/zc_ach_assets.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <gif_lib.h>
#include <jpeglib.h>
#include <png.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

#define SC_MAX_PATH 512
#define SC_MAX_ITEMS 256
#define GIF_HASH_SIZE 5003

/* ========================================================================= */
/* Path & Case-Insensitive POSIX Helpers                                     */
/* ========================================================================= */

static bool ensure_dir_recursive(const char *dir_path) {
    if (!dir_path || !*dir_path) return false;
    char tmp[SC_MAX_PATH];
    snprintf(tmp, sizeof(tmp), "%s", dir_path);
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0775);
            *p = '/';
        }
    }
    mkdir(tmp, 0775);
    struct stat st;
    return (stat(tmp, &st) == 0 && S_ISDIR(st.st_mode));
}

static bool resolve_ci_file(const char *dir_path, const char *filename, char *out_path, size_t out_sz) {
    if (!dir_path || !filename || !*filename) return false;
    char direct[SC_MAX_PATH];
    snprintf(direct, sizeof(direct), "%s/%s", dir_path, filename);
    struct stat st;
    if (stat(direct, &st) == 0 && S_ISREG(st.st_mode)) {
        snprintf(out_path, out_sz, "%s", direct);
        return true;
    }
    DIR *dp = opendir(dir_path);
    if (!dp) return false;
    struct dirent *de;
    bool found = false;
    while ((de = readdir(dp)) != NULL) {
        if (strcasecmp(de->d_name, filename) == 0) {
            snprintf(out_path, out_sz, "%s/%s", dir_path, de->d_name);
            if (stat(out_path, &st) == 0 && S_ISREG(st.st_mode)) {
                found = true;
                break;
            }
        }
    }
    closedir(dp);
    return found;
}

static bool copy_file_posix(const char *src, const char *dst) {
    FILE *fi = fopen(src, "rb");
    if (!fi) return false;
    FILE *fo = fopen(dst, "wb");
    if (!fo) { fclose(fi); return false; }
    uint8_t buf[16384];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), fi)) > 0) {
        if (fwrite(buf, 1, n, fo) != n) { ok = false; break; }
    }
    fclose(fi);
    fclose(fo);
    return ok;
}

static int py_round(double v) {
    double f = floor(v);
    double diff = v - f;
    if (diff > 0.5) return (int)(f + 1.0);
    if (diff < 0.5) return (int)f;
    int fl = (int)f;
    return (fl % 2 == 0) ? fl : (fl + 1);
}

static uint8_t round_half_to_even(double x) {
    if (x <= 0.0) return 0;
    if (x >= 255.0) return 255;
    double fx = floor(x);
    double d = x - fx;
    if (d > 0.5) return (uint8_t)(fx + 1.0);
    if (d < 0.5) return (uint8_t)fx;
    long long iv = (long long)fx;
    return (iv % 2 == 0) ? (uint8_t)iv : (uint8_t)(iv + 1);
}

static bool has_ci_substr(const char *hay, const char *needle) {
    if (!hay || !needle || !*needle) return false;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        if (strncasecmp(p, needle, nl) == 0) return true;
    }
    return false;
}

static void extract_stem_lc(const char *name, char *out, size_t out_sz) {
    if (!name || !out || out_sz == 0) return;
    const char *base = name;
    for (const char *p = name; *p; ++p) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    const char *dot = strrchr(base, '.');
    size_t len = dot ? (size_t)(dot - base) : strlen(base);
    if (len >= out_sz) len = out_sz - 1;
    for (size_t i = 0; i < len; ++i) {
        out[i] = (char)tolower((unsigned char)base[i]);
    }
    out[len] = '\0';
}

static bool is_fullgame_customres_override(const char *stem_or_name) {
    static const char *const k_overrides[] = {
        "_ach_mm_trophies_6x3_sheet",
        "_loaderbar",
        "ach_mm_trophies_6x3_sheet",
        "loaderbar",
        "loadingscreen",
        "_mmbutton",
        "mmbutton",
        "mmbutton_trigger",
        "_mmmoregamesbutton",
        "mmmoregamesbutton",
        "_mmquitbutton",
        "mmquitbutton",
        "mmscreen"
    };
    char stem[128];
    extract_stem_lc(stem_or_name, stem, sizeof(stem));
    for (size_t i = 0; i < sizeof(k_overrides) / sizeof(k_overrides[0]); ++i) {
        if (strcmp(stem, k_overrides[i]) == 0) return true;
    }
    return false;
}

/* ========================================================================= */
/* ARGB Image Buffer & Codecs (libjpeg / libpng / libgif + LZW GIF Writer)   */
/* ========================================================================= */

typedef struct {
    int w;
    int h;
    uint32_t *argb; /* 0xAARRGGBB */
} ScImage;

static void sc_image_free(ScImage *img) {
    if (img && img->argb) {
        free(img->argb);
        img->argb = NULL;
    }
    if (img) { img->w = 0; img->h = 0; }
}

typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf env;
} ScJpegErr;

static void sc_jpeg_err_exit(j_common_ptr cinfo) {
    ScJpegErr *err = (ScJpegErr *)cinfo->err;
    char msg[JMSG_LENGTH_MAX];
    msg[0] = '\0';
    if (cinfo && cinfo->err && cinfo->err->format_message) {
        cinfo->err->format_message(cinfo, msg);
    }
    fprintf(stderr, "[SCALER] libjpeg error: %s\n", msg[0] ? msg : "(unknown)");
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_ERROR, "ZcScaler", "libjpeg error: %s", msg[0] ? msg : "(unknown)");
#endif
    longjmp(err->env, 1);
}

static bool load_jpeg_argb(const char *path, ScImage *out) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    struct jpeg_decompress_struct cinfo;
    ScJpegErr jerr;
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = sc_jpeg_err_exit;
    uint32_t *argb = NULL;
    uint8_t *row = NULL;
    if (setjmp(jerr.env)) {
        free(row);
        free(argb);
        jpeg_destroy_decompress(&cinfo);
        fclose(fp);
        return false;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_stdio_src(&cinfo, fp);
    jpeg_read_header(&cinfo, TRUE);
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);
    int w = (int)cinfo.output_width;
    int h = (int)cinfo.output_height;
    int ch = (int)cinfo.output_components;
    if (w <= 0 || h <= 0 || ch < 3 || (uint64_t)w * (uint64_t)h > (64ULL << 20)) {
        jpeg_finish_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);
        fclose(fp);
        return false;
    }
    argb = (uint32_t *)malloc((size_t)w * (size_t)h * sizeof(uint32_t));
    row  = (uint8_t *)malloc((size_t)w * (size_t)ch);
    if (!argb || !row) {
        free(row); free(argb);
        jpeg_destroy_decompress(&cinfo);
        fclose(fp);
        return false;
    }
    while (cinfo.output_scanline < cinfo.output_height) {
        int y = (int)cinfo.output_scanline;
        JSAMPROW rp = row;
        jpeg_read_scanlines(&cinfo, &rp, 1);
        uint32_t *dst = argb + (size_t)y * (size_t)w;
        for (int x = 0; x < w; ++x) {
            uint8_t r = row[x * ch + 0];
            uint8_t g = row[x * ch + 1];
            uint8_t b = row[x * ch + 2];
            dst[x] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
    free(row);
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    fclose(fp);
    out->w = w;
    out->h = h;
    out->argb = argb;
    return true;
}

static bool save_jpeg_rgb(const char *path, int w, int h, const uint8_t *rgb24, int quality) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    struct jpeg_compress_struct cinfo;
    ScJpegErr jerr;
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = sc_jpeg_err_exit;
    if (setjmp(jerr.env)) {
        jpeg_destroy_compress(&cinfo);
        fclose(fp);
        return false;
    }
    jpeg_create_compress(&cinfo);
    jpeg_stdio_dest(&cinfo, fp);
    cinfo.image_width = (JDIMENSION)w;
    cinfo.image_height = (JDIMENSION)h;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, quality, TRUE);
    jpeg_start_compress(&cinfo, TRUE);
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW rp = (JSAMPROW)(rgb24 + (size_t)cinfo.next_scanline * (size_t)w * 3u);
        jpeg_write_scanlines(&cinfo, &rp, 1);
    }
    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    fclose(fp);
    return true;
}

static bool save_jpeg_argb(const char *path, int w, int h, const uint32_t *argb, int quality) {
    uint8_t *rgb = (uint8_t *)malloc((size_t)w * (size_t)h * 3u);
    if (!rgb) return false;
    for (size_t i = 0; i < (size_t)w * (size_t)h; ++i) {
        uint32_t p = argb[i];
        rgb[i * 3 + 0] = (uint8_t)((p >> 16) & 0xFFu);
        rgb[i * 3 + 1] = (uint8_t)((p >>  8) & 0xFFu);
        rgb[i * 3 + 2] = (uint8_t)( p        & 0xFFu);
    }
    bool ok = save_jpeg_rgb(path, w, h, rgb, quality);
    free(rgb);
    return ok;
}

static bool load_png_argb(const char *path, ScImage *out) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png ? png_create_info_struct(png) : NULL;
    if (!png || !info) {
        if (png) png_destroy_read_struct(&png, info ? &info : NULL, NULL);
        fclose(fp);
        return false;
    }
    uint32_t *argb = NULL;
    png_bytep *rows = NULL;
    uint8_t *raw = NULL;
    if (setjmp(png_jmpbuf(png))) {
        free(rows); free(raw); free(argb);
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        return false;
    }
    png_init_io(png, fp);
    png_read_info(png, info);
    int w = (int)png_get_image_width(png, info);
    int h = (int)png_get_image_height(png, info);
    png_byte ctype = png_get_color_type(png, info);
    png_byte bdepth = png_get_bit_depth(png, info);
    if (bdepth == 16) png_set_strip_16(png);
    if (ctype == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (ctype == PNG_COLOR_TYPE_GRAY && bdepth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (ctype == PNG_COLOR_TYPE_RGB || ctype == PNG_COLOR_TYPE_GRAY || ctype == PNG_COLOR_TYPE_PALETTE) {
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    }
    if (ctype == PNG_COLOR_TYPE_GRAY || ctype == PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(png);
    png_read_update_info(png, info);

    size_t rowbytes = png_get_rowbytes(png, info);
    raw  = (uint8_t *)malloc(rowbytes * (size_t)h);
    rows = (png_bytep *)malloc((size_t)h * sizeof(png_bytep));
    argb = (uint32_t *)malloc((size_t)w * (size_t)h * sizeof(uint32_t));
    if (!raw || !rows || !argb || w <= 0 || h <= 0) {
        free(rows); free(raw); free(argb);
        png_destroy_read_struct(&png, &info, NULL);
        fclose(fp);
        return false;
    }
    for (int y = 0; y < h; ++y) rows[y] = raw + (size_t)y * rowbytes;
    png_read_image(png, rows);
    for (int y = 0; y < h; ++y) {
        const uint8_t *sr = rows[y];
        uint32_t *dr = argb + (size_t)y * (size_t)w;
        for (int x = 0; x < w; ++x) {
            uint8_t r = sr[x * 4 + 0], g = sr[x * 4 + 1], b = sr[x * 4 + 2], a = sr[x * 4 + 3];
            dr[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
    free(rows);
    free(raw);
    png_destroy_read_struct(&png, &info, NULL);
    fclose(fp);
    out->w = w;
    out->h = h;
    out->argb = argb;
    return true;
}

static bool save_png_argb(const char *path, int w, int h, const uint32_t *argb) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png ? png_create_info_struct(png) : NULL;
    if (!png || !info) {
        if (png) png_destroy_write_struct(&png, info ? &info : NULL);
        fclose(fp);
        return false;
    }
    uint8_t *row = (uint8_t *)malloc((size_t)w * 4u);
    if (!row) {
        png_destroy_write_struct(&png, &info);
        fclose(fp);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        free(row);
        png_destroy_write_struct(&png, &info);
        fclose(fp);
        return false;
    }
    png_init_io(png, fp);
    png_set_IHDR(png, info, (png_uint_32)w, (png_uint_32)h, 8, PNG_COLOR_TYPE_RGBA,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    for (int y = 0; y < h; ++y) {
        const uint32_t *sr = argb + (size_t)y * (size_t)w;
        for (int x = 0; x < w; ++x) {
            uint32_t p = sr[x];
            row[x * 4 + 0] = (uint8_t)((p >> 16) & 0xFFu);
            row[x * 4 + 1] = (uint8_t)((p >>  8) & 0xFFu);
            row[x * 4 + 2] = (uint8_t)( p        & 0xFFu);
            row[x * 4 + 3] = (uint8_t)((p >> 24) & 0xFFu);
        }
        png_write_row(png, row);
    }
    png_write_end(png, NULL);
    free(row);
    png_destroy_write_struct(&png, &info);
    fclose(fp);
    return true;
}

static bool load_gif_argb_and_top_left_idx(const char *path, ScImage *out, int *out_tl_idx) {
    if (out_tl_idx) *out_tl_idx = -1;
    int err = 0;
    GifFileType *gif = DGifOpenFileName(path, &err);
    if (!gif) return false;
    if (DGifSlurp(gif) != GIF_OK || gif->ImageCount < 1) {
        DGifCloseFile(gif, &err);
        return false;
    }
    SavedImage *si = &gif->SavedImages[0];
    int fw = gif->SWidth, fh = gif->SHeight;
    if (fw <= 0 || fh <= 0) {
        DGifCloseFile(gif, &err);
        return false;
    }
    ColorMapObject *cmap = si->ImageDesc.ColorMap ? si->ImageDesc.ColorMap : gif->SColorMap;
    if (!cmap || cmap->ColorCount <= 0) {
        DGifCloseFile(gif, &err);
        return false;
    }
    int trans_idx = -1;
    for (int i = 0; i < si->ExtensionBlockCount; ++i) {
        ExtensionBlock *eb = &si->ExtensionBlocks[i];
        if (eb->Function == GRAPHICS_EXT_FUNC_CODE && eb->ByteCount >= 4 && (eb->Bytes[0] & 1)) {
            trans_idx = (unsigned char)eb->Bytes[3];
        }
    }
    uint32_t *argb = (uint32_t *)calloc((size_t)fw * (size_t)fh, sizeof(uint32_t));
    if (!argb) {
        DGifCloseFile(gif, &err);
        return false;
    }
    int left = si->ImageDesc.Left, top = si->ImageDesc.Top;
    int iw = si->ImageDesc.Width, ih = si->ImageDesc.Height;
    static const int il_off[4]  = { 0, 4, 2, 1 };
    static const int il_jump[4] = { 8, 8, 4, 2 };
    int src_row = 0;
    if (si->ImageDesc.Interlace) {
        for (int p = 0; p < 4; ++p) {
            for (int y = il_off[p]; y < ih; y += il_jump[p]) {
                int gy = top + y;
                if (gy >= 0 && gy < fh && src_row < ih) {
                    for (int x = 0; x < iw; ++x) {
                        int gx = left + x;
                        if (gx < 0 || gx >= fw) continue;
                        uint8_t idx = (uint8_t)si->RasterBits[src_row * iw + x];
                        if (out_tl_idx && gx == 0 && gy == 0) *out_tl_idx = (int)idx;
                        if ((int)idx == trans_idx || idx >= cmap->ColorCount) {
                            argb[(size_t)gy * (size_t)fw + (size_t)gx] = 0u;
                        } else {
                            GifColorType c = cmap->Colors[idx];
                            argb[(size_t)gy * (size_t)fw + (size_t)gx] =
                                0xFF000000u | ((uint32_t)c.Red << 16) | ((uint32_t)c.Green << 8) | (uint32_t)c.Blue;
                        }
                    }
                }
                src_row++;
            }
        }
    } else {
        for (int y = 0; y < ih; ++y) {
            int gy = top + y;
            if (gy < 0 || gy >= fh) continue;
            for (int x = 0; x < iw; ++x) {
                int gx = left + x;
                if (gx < 0 || gx >= fw) continue;
                uint8_t idx = (uint8_t)si->RasterBits[y * iw + x];
                if (out_tl_idx && gx == 0 && gy == 0) *out_tl_idx = (int)idx;
                if ((int)idx == trans_idx || idx >= cmap->ColorCount) {
                    argb[(size_t)gy * (size_t)fw + (size_t)gx] = 0u;
                } else {
                    GifColorType c = cmap->Colors[idx];
                    argb[(size_t)gy * (size_t)fw + (size_t)gx] =
                        0xFF000000u | ((uint32_t)c.Red << 16) | ((uint32_t)c.Green << 8) | (uint32_t)c.Blue;
                }
            }
        }
    }
    DGifCloseFile(gif, &err);
    if (out) {
        out->w = fw;
        out->h = fh;
        out->argb = argb;
    } else {
        free(argb);
    }
    return true;
}

static bool load_image_argb(const char *path, ScImage *out) {
    if (!path || !out) return false;
    out->w = 0; out->h = 0; out->argb = NULL;
    const char *dot = strrchr(path, '.');
    if (dot) {
        if (strcasecmp(dot, ".png") == 0) return load_png_argb(path, out);
        if (strcasecmp(dot, ".gif") == 0) return load_gif_argb_and_top_left_idx(path, out, NULL);
        if (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0) return load_jpeg_argb(path, out);
    }
    return load_png_argb(path, out) || load_jpeg_argb(path, out) || load_gif_argb_and_top_left_idx(path, out, NULL);
}

/* ========================================================================= */
/* Pure-C LZW GIF Writer + Median-Cut Quantizer                              */
/* ========================================================================= */

typedef struct {
    FILE *fp;
    int code_size, cur_code_size, clear_code, eoi_code, next_code;
    uint32_t bit_accum;
    int bit_count;
    uint8_t packet[255];
    int packet_len;
    int32_t hash_table[GIF_HASH_SIZE];
    int16_t code_table[GIF_HASH_SIZE];
} LzwGifEncoder;

static void lzw_flush_packet(LzwGifEncoder *enc) {
    if (enc->packet_len > 0) {
        fputc(enc->packet_len, enc->fp);
        fwrite(enc->packet, 1, (size_t)enc->packet_len, enc->fp);
        enc->packet_len = 0;
    }
}

static void lzw_write_bits(LzwGifEncoder *enc, int code) {
    enc->bit_accum |= ((uint32_t)code << enc->bit_count);
    enc->bit_count += enc->cur_code_size;
    while (enc->bit_count >= 8) {
        enc->packet[enc->packet_len++] = (uint8_t)(enc->bit_accum & 0xFFu);
        if (enc->packet_len == 254) lzw_flush_packet(enc);
        enc->bit_accum >>= 8;
        enc->bit_count -= 8;
    }
}

static void lzw_clear_dict(LzwGifEncoder *enc) {
    memset(enc->hash_table, -1, sizeof(enc->hash_table));
    enc->cur_code_size = enc->code_size + 1;
    enc->next_code = enc->clear_code + 2;
}

static void lzw_init(LzwGifEncoder *enc, FILE *fp, int code_size) {
    enc->fp = fp;
    enc->code_size = code_size;
    enc->clear_code = 1 << code_size;
    enc->eoi_code = enc->clear_code + 1;
    enc->bit_accum = 0;
    enc->bit_count = 0;
    enc->packet_len = 0;
    lzw_clear_dict(enc);
    lzw_write_bits(enc, enc->clear_code);
}

static void lzw_encode_stream(LzwGifEncoder *enc, const uint8_t *pixels, size_t total_pixels) {
    if (total_pixels == 0) return;
    int prefix = pixels[0];
    for (size_t i = 1; i < total_pixels; ++i) {
        int byte = pixels[i];
        int key = (prefix << 8) | byte;
        int hash = (key * 31) % GIF_HASH_SIZE;
        if (hash < 0) hash += GIF_HASH_SIZE;
        int found = -1, step = 1;
        while (enc->hash_table[hash] != -1) {
            if (enc->hash_table[hash] == key) { found = enc->code_table[hash]; break; }
            hash = (hash + step) % GIF_HASH_SIZE;
            step += 2;
        }
        if (found != -1) {
            prefix = found;
        } else {
            lzw_write_bits(enc, prefix);
            if (enc->next_code < 4096) {
                enc->hash_table[hash] = key;
                enc->code_table[hash] = (int16_t)(enc->next_code++);
                if (enc->next_code > (1 << enc->cur_code_size) && enc->cur_code_size < 12) {
                    enc->cur_code_size++;
                }
            } else {
                lzw_write_bits(enc, enc->clear_code);
                lzw_clear_dict(enc);
            }
            prefix = byte;
        }
    }
    lzw_write_bits(enc, prefix);
    lzw_write_bits(enc, enc->eoi_code);
    if (enc->bit_count > 0) enc->packet[enc->packet_len++] = (uint8_t)(enc->bit_accum & 0xFFu);
    lzw_flush_packet(enc);
    fputc(0x00, enc->fp);
}

static bool write_gif_indexed(const char *filepath, int width, int height,
                              const uint8_t *pixels, const uint8_t *palette_rgb,
                              int num_colors, int transparent_idx) {
    FILE *fp = fopen(filepath, "wb");
    if (!fp) return false;
    fwrite("GIF89a", 1, 6, fp);
    uint16_t w = (uint16_t)width, h = (uint16_t)height;
    fwrite(&w, 2, 1, fp);
    fwrite(&h, 2, 1, fp);
    fputc(0xF7, fp); fputc(0, fp); fputc(0, fp);
    uint8_t gct[256 * 3];
    memset(gct, 0, sizeof(gct));
    if (palette_rgb && num_colors > 0) {
        int cc = (num_colors > 256) ? 256 : num_colors;
        memcpy(gct, palette_rgb, (size_t)cc * 3u);
    }
    fwrite(gct, 1, sizeof(gct), fp);
    if (transparent_idx >= 0 && transparent_idx < 256) {
        uint8_t gce[8] = { 0x21, 0xF9, 0x04, 0x01, 0x00, 0x00, (uint8_t)transparent_idx, 0x00 };
        fwrite(gce, 1, 8, fp);
    }
    fputc(0x2C, fp);
    uint16_t zero16 = 0;
    fwrite(&zero16, 2, 1, fp); fwrite(&zero16, 2, 1, fp);
    fwrite(&w, 2, 1, fp); fwrite(&h, 2, 1, fp);
    fputc(0x00, fp);
    fputc(8, fp);
    LzwGifEncoder enc;
    lzw_init(&enc, fp, 8);
    lzw_encode_stream(&enc, pixels, (size_t)width * (size_t)height);
    fputc(0x3B, fp);
    fclose(fp);
    return true;
}

typedef struct { uint8_t r, g, b; } ScRgbColor;
typedef struct {
    int start, count;
    uint8_t min_r, max_r, min_g, max_g, min_b, max_b;
} ScColorBox;

static void update_box_bounds(ScColorBox *box, ScRgbColor *cols) {
    uint8_t min_r = 255, max_r = 0, min_g = 255, max_g = 0, min_b = 255, max_b = 0;
    for (int i = 0; i < box->count; ++i) {
        ScRgbColor c = cols[box->start + i];
        if (c.r < min_r) min_r = c.r;
        if (c.r > max_r) max_r = c.r;
        if (c.g < min_g) min_g = c.g;
        if (c.g > max_g) max_g = c.g;
        if (c.b < min_b) min_b = c.b;
        if (c.b > max_b) max_b = c.b;
    }
    box->min_r = min_r; box->max_r = max_r;
    box->min_g = min_g; box->max_g = max_g;
    box->min_b = min_b; box->max_b = max_b;
}

static int cmp_r(const void *a, const void *b) { return ((const ScRgbColor *)a)->r - ((const ScRgbColor *)b)->r; }
static int cmp_g(const void *a, const void *b) { return ((const ScRgbColor *)a)->g - ((const ScRgbColor *)b)->g; }
static int cmp_b(const void *a, const void *b) { return ((const ScRgbColor *)a)->b - ((const ScRgbColor *)b)->b; }

static int quantize_median_cut(const uint32_t *argb_pixels, int num_pixels,
                               uint8_t *out_indexed, uint8_t *out_pal_rgb, int max_colors) {
    if (num_pixels <= 0) return 0;
    ScRgbColor *cols = (ScRgbColor *)malloc((size_t)num_pixels * sizeof(ScRgbColor));
    if (!cols) return 0;
    for (int i = 0; i < num_pixels; ++i) {
        uint32_t p = argb_pixels[i];
        cols[i].r = (uint8_t)((p >> 16) & 0xFFu);
        cols[i].g = (uint8_t)((p >>  8) & 0xFFu);
        cols[i].b = (uint8_t)( p        & 0xFFu);
    }
    ScColorBox boxes[256];
    int num_boxes = 1;
    boxes[0].start = 0;
    boxes[0].count = num_pixels;
    update_box_bounds(&boxes[0], cols);

    while (num_boxes < max_colors) {
        int best_box = -1, max_range = -1, best_axis = 0;
        for (int i = 0; i < num_boxes; ++i) {
            if (boxes[i].count <= 1) continue;
            int rr = boxes[i].max_r - boxes[i].min_r;
            int gr = boxes[i].max_g - boxes[i].min_g;
            int br = boxes[i].max_b - boxes[i].min_b;
            int cm = rr, ax = 0;
            if (gr > cm) { cm = gr; ax = 1; }
            if (br > cm) { cm = br; ax = 2; }
            if (cm > max_range) { max_range = cm; best_box = i; best_axis = ax; }
        }
        if (best_box == -1 || max_range == 0) break;
        ScColorBox *box = &boxes[best_box];
        qsort(cols + box->start, (size_t)box->count, sizeof(ScRgbColor),
              best_axis == 0 ? cmp_r : (best_axis == 1 ? cmp_g : cmp_b));
        int half = box->count / 2;
        ScColorBox nb;
        nb.start = box->start + half;
        nb.count = box->count - half;
        box->count = half;
        update_box_bounds(box, cols);
        update_box_bounds(&nb, cols);
        boxes[num_boxes++] = nb;
    }
    for (int i = 0; i < num_boxes; ++i) {
        uint64_t sr = 0, sg = 0, sb = 0;
        for (int j = 0; j < boxes[i].count; ++j) {
            ScRgbColor c = cols[boxes[i].start + j];
            sr += c.r; sg += c.g; sb += c.b;
        }
        out_pal_rgb[i * 3 + 0] = (uint8_t)(sr / (uint64_t)boxes[i].count);
        out_pal_rgb[i * 3 + 1] = (uint8_t)(sg / (uint64_t)boxes[i].count);
        out_pal_rgb[i * 3 + 2] = (uint8_t)(sb / (uint64_t)boxes[i].count);
    }
    free(cols);

    for (int i = 0; i < num_pixels; ++i) {
        uint32_t p = argb_pixels[i];
        int r = (int)((p >> 16) & 0xFFu), g = (int)((p >> 8) & 0xFFu), b = (int)(p & 0xFFu);
        int best_idx = 0, best_dist = 0x7FFFFFFF;
        for (int k = 0; k < num_boxes; ++k) {
            int dr = r - (int)out_pal_rgb[k * 3 + 0];
            int dg = g - (int)out_pal_rgb[k * 3 + 1];
            int db = b - (int)out_pal_rgb[k * 3 + 2];
            int d = dr * dr + dg * dg + db * db;
            if (d < best_dist) { best_dist = d; best_idx = k; if (d == 0) break; }
        }
        out_indexed[i] = (uint8_t)best_idx;
    }
    return num_boxes;
}

static bool save_gif_from_argb(const char *out_path, int w, int h, const uint32_t *argb, bool is_mask) {
    if (!argb || !out_path || w <= 0 || h <= 0) return false;
    int total = w * h;
    uint8_t *indexed = (uint8_t *)malloc((size_t)total);
    uint8_t pal[256 * 3];
    memset(pal, 0, sizeof(pal));
    if (!indexed) return false;

    if (is_mask) {
        for (int i = 0; i < 256; ++i) { pal[i*3+0] = (uint8_t)i; pal[i*3+1] = (uint8_t)i; pal[i*3+2] = (uint8_t)i; }
        for (int i = 0; i < total; ++i) {
            uint32_t c = argb[i];
            uint8_t r = (uint8_t)((c >> 16) & 0xFFu);
            uint8_t g = (uint8_t)((c >>  8) & 0xFFu);
            uint8_t b = (uint8_t)( c        & 0xFFu);
            indexed[i] = (uint8_t)((r * 77u + g * 150u + b * 29u) >> 8);
        }
        bool ok = write_gif_indexed(out_path, w, h, indexed, pal, 256, -1);
        free(indexed);
        return ok;
    }

    int trans_idx = -1, non_alpha = 0;
    for (int i = 0; i < total; ++i) {
        if (((argb[i] >> 24) & 0xFFu) >= 128u) non_alpha++;
    }
    int num_colors = 0;
    if (non_alpha < total) {
        trans_idx = 0;
        if (non_alpha > 0) {
            uint32_t *na = (uint32_t *)malloc((size_t)non_alpha * sizeof(uint32_t));
            uint8_t  *ni = (uint8_t  *)malloc((size_t)non_alpha);
            if (na && ni) {
                int k = 0;
                for (int i = 0; i < total; ++i) {
                    if (((argb[i] >> 24) & 0xFFu) >= 128u) na[k++] = argb[i];
                }
                int sc = quantize_median_cut(na, non_alpha, ni, pal + 3, 255);
                k = 0;
                for (int i = 0; i < total; ++i) {
                    indexed[i] = (((argb[i] >> 24) & 0xFFu) < 128u) ? 0u : (uint8_t)(1 + ni[k++]);
                }
                num_colors = 1 + sc;
            } else {
                memset(indexed, 0, (size_t)total);
                num_colors = 1;
            }
            free(na); free(ni);
        } else {
            memset(indexed, 0, (size_t)total);
            num_colors = 1;
        }
    } else {
        num_colors = quantize_median_cut(argb, total, indexed, pal, 256);
    }
    bool ok = write_gif_indexed(out_path, w, h, indexed, pal, num_colors, trans_idx);
    free(indexed);
    return ok;
}

/* ========================================================================= */
/* High-Quality Catmull-Rom Bicubic Resampler & Sprite Compositor            */
/* ========================================================================= */

static inline double catmull_rom(double x) {
    if (x < 0.0) x = -x;
    if (x <= 1.0) return 1.5 * x * x * x - 2.5 * x * x + 1.0;
    if (x <  2.0) return -0.5 * x * x * x + 2.5 * x * x - 4.0 * x + 2.0;
    return 0.0;
}

static bool resize_argb_bicubic(const uint32_t *src, int sw, int sh,
                                int dst_w, int dst_h, uint32_t **out_argb) {
    if (!src || sw <= 0 || sh <= 0 || dst_w <= 0 || dst_h <= 0) return false;
    uint32_t *dst = (uint32_t *)malloc((size_t)dst_w * (size_t)dst_h * sizeof(uint32_t));
    if (!dst) return false;

    double sx_ratio = (double)sw / (double)dst_w;
    double sy_ratio = (double)sh / (double)dst_h;

    for (int dy = 0; dy < dst_h; ++dy) {
        double fy = ((double)dy + 0.5) * sy_ratio - 0.5;
        int iy0 = (int)floor(fy);
        double wy[4];
        for (int j = -1; j <= 2; ++j) wy[j + 1] = catmull_rom(fy - (double)(iy0 + j));

        for (int dx = 0; dx < dst_w; ++dx) {
            double fx = ((double)dx + 0.5) * sx_ratio - 0.5;
            int ix0 = (int)floor(fx);
            double acc_r = 0.0, acc_g = 0.0, acc_b = 0.0, acc_a = 0.0, w_sum = 0.0, wa_sum = 0.0;
            for (int j = -1; j <= 2; ++j) {
                int sy = iy0 + j;
                if (sy < 0) sy = 0; else if (sy >= sh) sy = sh - 1;
                double wj = wy[j + 1];
                for (int i = -1; i <= 2; ++i) {
                    int sx = ix0 + i;
                    if (sx < 0) sx = 0; else if (sx >= sw) sx = sw - 1;
                    double w = wj * catmull_rom(fx - (double)(ix0 + i));
                    uint32_t p = src[(size_t)sy * (size_t)sw + (size_t)sx];
                    double pa = (double)((p >> 24) & 0xFFu);
                    double pr = (double)((p >> 16) & 0xFFu);
                    double pg = (double)((p >>  8) & 0xFFu);
                    double pb = (double)( p        & 0xFFu);
                    double wa = w * (pa / 255.0);
                    acc_a += w * pa;
                    acc_r += wa * pr;
                    acc_g += wa * pg;
                    acc_b += wa * pb;
                    w_sum += w;
                    wa_sum += wa;
                }
            }
            if (w_sum > 1e-6) acc_a /= w_sum;
            if (wa_sum > 1e-6) {
                acc_r /= wa_sum; acc_g /= wa_sum; acc_b /= wa_sum;
            } else {
                acc_r = acc_g = acc_b = 0.0;
            }
            int ia = (int)llround(acc_a); if (ia < 0) ia = 0; else if (ia > 255) ia = 255;
            int ir = (int)llround(acc_r); if (ir < 0) ir = 0; else if (ir > 255) ir = 255;
            int ig = (int)llround(acc_g); if (ig < 0) ig = 0; else if (ig > 255) ig = 255;
            int ib = (int)llround(acc_b); if (ib < 0) ib = 0; else if (ib > 255) ib = 255;
            dst[(size_t)dy * (size_t)dst_w + (size_t)dx] =
                ((uint32_t)ia << 24) | ((uint32_t)ir << 16) | ((uint32_t)ig << 8) | (uint32_t)ib;
        }
    }
    *out_argb = dst;
    return true;
}

static void sc_blit_argb(uint32_t *dst, int dw, int dx, int dy,
                         const uint32_t *src, int sw, int sx, int sy, int w, int h) {
    for (int y = 0; y < h; ++y) {
        memcpy(dst + (size_t)(dy + y) * (size_t)dw + dx,
               src + (size_t)(sy + y) * (size_t)sw + sx,
               (size_t)w * sizeof(uint32_t));
    }
}

/* ========================================================================= */
/* 1. Derived Assets (DialogButtonLocked, advtemple5_tut, baDotz, Powerups)  */
/* ========================================================================= */

static void affine_color_transform(uint8_t r, uint8_t g, uint8_t b, const char *dst_col,
                                   uint8_t *ro, uint8_t *go, uint8_t *bo) {
    float fr = (float)r, fg = (float)g, fb = (float)b;
    float out_r = fr, out_g = fg, out_b = fb;
    if (strcmp(dst_col, "Orange") == 0) {
        out_r = 0.9202f * fr + 1.0647f * fg + 0.5275f * fb;
        out_g = 0.7240f * fg;
        out_b = 0.5802f * fr;
    } else if (strcmp(dst_col, "Navy") == 0) {
        out_r = 0.1927f * fr - 0.1730f * fg + 0.2830f * fb - 0.0965f;
        out_g = 0.8909f * fr - 0.8568f * fg + 1.4533f * fb - 19.8374f;
        out_b = 1.2832f * fr - 1.1449f * fg + 1.2608f * fb + 2.0065f;
    } else if (strcmp(dst_col, "Cyan") == 0) {
        out_r = 0.9250f * fg;
        out_g = 0.8937f * fr;
        out_b = 1.1964f * fr - 0.1120f * fg - 0.0697f * fb;
    } else if (strcmp(dst_col, "Black") == 0) {
        float gray = 1.85f * fr - 0.15f * fg - 0.65f * fb;
        out_r = out_g = out_b = gray;
    } else if (strcmp(dst_col, "Cream") == 0) {
        out_r = 1.8323f * fr - 0.8496f * fg + 0.0252f * fb - 3.4022f;
        out_g = 2.8938f * fr - 1.9396f * fg + 0.0678f * fb - 6.0122f;
        out_b = 0.7056f * fr + 0.3436f * fg - 0.3086f * fb + 0.9749f;
    } else if (strcmp(dst_col, "Brown") == 0) {
        double frd = (double)r, fgd = (double)g, fbd = (double)b;
        double lum = (r == g && g == b) ? frd : (0.299 * frd + 0.587 * fgd + 0.114 * fbd);
        double out_rd, out_gd, out_bd;
        if (lum <= 137.0) {
            out_rd = 1.314 * lum; out_gd = 0.918 * lum; out_bd = 0.563 * lum;
        } else {
            double t = (lum - 137.0) / (255.0 - 137.0);
            out_rd = 180.0 + t * (246.0 - 180.0);
            out_gd = 126.0 + t * (239.0 - 126.0);
            out_bd = 78.0  + t * (233.0 - 78.0);
        }
        *ro = round_half_to_even(out_rd);
        *go = round_half_to_even(out_gd);
        *bo = round_half_to_even(out_bd);
        return;
    }
    if (out_r < 0.0f) out_r = 0.0f; if (out_r > 255.0f) out_r = 255.0f;
    if (out_g < 0.0f) out_g = 0.0f; if (out_g > 255.0f) out_g = 255.0f;
    if (out_b < 0.0f) out_b = 0.0f; if (out_b > 255.0f) out_b = 255.0f;
    *ro = (uint8_t)(out_r + 0.5f);
    *go = (uint8_t)(out_g + 0.5f);
    *bo = (uint8_t)(out_b + 0.5f);
}

static void sc_lut_transform_exact(uint8_t r, uint8_t g, uint8_t b,
                                   const char *table_name, const char *dst_col,
                                   uint8_t *ro, uint8_t *go, uint8_t *bo) {
    size_t count = 0;
    const ZcColorLutEntry *lut = zc_get_color_lut(table_name, &count);
    if (lut && count > 0) {
        for (size_t i = 0; i < count; ++i) {
            if (lut[i].sr == r && lut[i].sg == g && lut[i].sb == b) {
                *ro = lut[i].dr; *go = lut[i].dg; *bo = lut[i].db;
                return;
            }
        }
    }
    affine_color_transform(r, g, b, dst_col, ro, go, bo);
}

static void sc_lut_transform_nearest(uint8_t r, uint8_t g, uint8_t b,
                                     const char *table_name, const char *dst_col,
                                     uint8_t *ro, uint8_t *go, uint8_t *bo) {
    size_t count = 0;
    const ZcColorLutEntry *lut = zc_get_color_lut(table_name, &count);
    if (lut && count > 0) {
        for (size_t i = 0; i < count; ++i) {
            if (lut[i].sr == r && lut[i].sg == g && lut[i].sb == b) {
                *ro = lut[i].dr; *go = lut[i].dg; *bo = lut[i].db;
                return;
            }
        }
        int min_dist = 99999999;
        size_t best_idx = 0;
        for (size_t i = 0; i < count; ++i) {
            int dr = (int)r - (int)lut[i].sr;
            int dg = (int)g - (int)lut[i].sg;
            int db = (int)b - (int)lut[i].sb;
            int d = dr * dr + dg * dg + db * db;
            if (d < min_dist) { min_dist = d; best_idx = i; }
        }
        if (min_dist <= 2500) {
            *ro = lut[best_idx].dr; *go = lut[best_idx].dg; *bo = lut[best_idx].db;
            return;
        }
    }
    affine_color_transform(r, g, b, dst_col, ro, go, bo);
}

static double sc_clamp01(double x) {
    if (x < 0.0) return 0.0;
    if (x > 1.0) return 1.0;
    return x;
}

static uint8_t sc_clamp_u8(double x) {
    if (x <= 0.0) return 0;
    if (x >= 255.0) return 255;
    int v = (int)(x + 0.5);
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static double sc_smoothstep(double e0, double e1, double x) {
    double t = sc_clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0 - 2.0 * t);
}

static void sc_rgb_to_hsv(uint8_t r, uint8_t g, uint8_t b, double *h_deg, double *s, double *v) {
    double rf = (double)r / 255.0;
    double gf = (double)g / 255.0;
    double bf = (double)b / 255.0;
    double maxc = rf > gf ? (rf > bf ? rf : bf) : (gf > bf ? gf : bf);
    double minc = rf < gf ? (rf < bf ? rf : bf) : (gf < bf ? gf : bf);
    *v = maxc;
    if (maxc <= minc) {
        *h_deg = 0.0;
        *s = 0.0;
        return;
    }
    double d = maxc - minc;
    *s = d / maxc;
    double rc = (maxc - rf) / d;
    double gc = (maxc - gf) / d;
    double bc = (maxc - bf) / d;
    double h;
    if (rf == maxc) h = bc - gc;
    else if (gf == maxc) h = 2.0 + rc - bc;
    else h = 4.0 + gc - rc;
    h = fmod(h / 6.0, 1.0);
    if (h < 0.0) h += 1.0;
    *h_deg = h * 360.0;
}

static void sc_hsv_to_rgb(double h_deg, double s, double v, uint8_t *ro, uint8_t *go, uint8_t *bo) {
    if (s <= 0.0) {
        uint8_t v8 = sc_clamp_u8(v * 255.0);
        *ro = v8; *go = v8; *bo = v8;
        return;
    }
    double h = fmod(h_deg / 360.0, 1.0);
    if (h < 0.0) h += 1.0;
    double h6 = h * 6.0;
    int i = (int)h6;
    double f = h6 - (double)i;
    double p = v * (1.0 - s);
    double q = v * (1.0 - s * f);
    double t = v * (1.0 - s * (1.0 - f));
    double rr, gg, bb;
    switch (i % 6) {
        case 0:  rr = v; gg = t; bb = p; break;
        case 1:  rr = q; gg = v; bb = p; break;
        case 2:  rr = p; gg = v; bb = t; break;
        case 3:  rr = p; gg = q; bb = v; break;
        case 4:  rr = t; gg = p; bb = v; break;
        default: rr = v; gg = p; bb = q; break;
    }
    *ro = sc_clamp_u8(rr * 255.0);
    *go = sc_clamp_u8(gg * 255.0);
    *bo = sc_clamp_u8(bb * 255.0);
}

static void sc_hsv_jcb_transform(uint8_t r, uint8_t g, uint8_t b, const char *dst_col, bool is_light,
                                 uint8_t *ro, uint8_t *go, uint8_t *bo) {
    double s_ref, h_body, h_spec, s_body, s_spec, s_gam, v_scale, v_gam, w_lift;
    if (strcmp(dst_col, "Orange") == 0) {
        s_ref = 0.85; h_body = 28.5; h_spec = 39.0; s_body = 0.940; s_spec = 0.78; s_gam = 0.72;
        v_scale = 0.98; v_gam = 1.24; w_lift = 0.08;
    } else if (strcmp(dst_col, "Cyan") == 0) {
        s_ref = 0.77; h_body = 181.3; h_spec = 180.0; s_body = 0.910; s_spec = 0.78; s_gam = 0.70;
        v_scale = 0.97; v_gam = 1.08; w_lift = 0.12;
    } else if (strcmp(dst_col, "Cream") == 0) {
        s_ref = 0.85; h_body = 54.2; h_spec = 58.0; s_body = 0.435; s_spec = 0.15; s_gam = 0.92;
        v_scale = 0.94; v_gam = 1.12; w_lift = 0.14;
    } else {
        *ro = r; *go = g; *bo = b;
        return;
    }

    double h_s, s_s, v_s;
    sc_rgb_to_hsv(r, g, b, &h_s, &s_s, &v_s);
    (void)h_s;

    if (is_light) {
        double c = sc_clamp01(s_s / 0.52);
        double h_out = h_body + (h_spec - h_body) * (1.0 - c) * 0.4;
        double s_out = sc_clamp01(s_body * pow(c, 0.80) * 0.82);
        double v_base = v_scale + 0.18;
        if (v_base < 0.58) v_base = 0.58;
        if (v_base > 1.0)  v_base = 1.0;
        double v_out = sc_clamp01(v_base + (1.0 - v_base) * (1.0 - c));
        sc_hsv_to_rgb(h_out, s_out, v_out, ro, go, bo);
        return;
    }

    double c = sc_clamp01(s_s / s_ref);
    double spec_t = sc_smoothstep(0.88, 1.0, v_s) * (1.0 - 0.65 * c * c);
    double icon_w = sc_smoothstep(0.74, 0.99, v_s) * sc_smoothstep(0.50, 0.05, c);
    double h_out = h_body + (h_spec - h_body) * sc_smoothstep(0.88, 1.0, v_s);
    double s_target = s_body + (s_spec - s_body) * spec_t;
    double s_out = sc_clamp01(s_target * pow(c, s_gam) * (1.0 - 0.82 * icon_w));
    double v_body = v_scale * pow(v_s, v_gam);
    double v_out = sc_clamp01(v_body + (v_s - v_body) * (icon_w * (0.52 + w_lift) + spec_t * w_lift));
    sc_hsv_to_rgb(h_out, s_out, v_out, ro, go, bo);
}

static void sc_dot_dark_navy_transform(uint8_t r, uint8_t g, uint8_t b, uint8_t *ro, uint8_t *go, uint8_t *bo) {
    double h_s, s_s, v_s;
    sc_rgb_to_hsv(r, g, b, &h_s, &s_s, &v_s);
    (void)h_s;
    uint8_t minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double w = (double)minc / 255.0;
    double c = sc_clamp01(s_s / 0.77);
    double vb = sc_clamp01(0.44 * pow(v_s, 1.75));
    double sb = sc_clamp01(0.91 * pow(c, 0.35));
    /* H = 232 deg -> sector 3 (f = 52/60) */
    double br = vb * (1.0 - sb);
    double bg = vb * (1.0 - sb * (52.0 / 60.0));
    double bb = vb;
    double sp = 0.76 * pow(w, 1.7);
    *ro = sc_clamp_u8(sc_clamp01(br + sp * 0.88) * 255.0);
    *go = sc_clamp_u8(sc_clamp01(bg + sp * 0.93) * 255.0);
    *bo = sc_clamp_u8(sc_clamp01(bb + sp * 1.00) * 255.0);
}

static void sc_dot_dark_black_transform(uint8_t r, uint8_t g, uint8_t b, uint8_t *ro, uint8_t *go, uint8_t *bo) {
    double h_s, s_s, v_s;
    sc_rgb_to_hsv(r, g, b, &h_s, &s_s, &v_s);
    (void)h_s;
    (void)s_s;
    uint8_t minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double w = (double)minc / 255.0;
    double vb = 0.19 * pow(v_s, 2.15);
    double sp = 0.74 * pow(w, 1.7);
    uint8_t v8 = sc_clamp_u8(sc_clamp01(vb + sp) * 255.0);
    *ro = v8; *go = v8; *bo = v8;
}

bool zc_android_generate_dialog_button_locked(const char *target_dir, zc_android_scaler_log_fn logger) {
    if (!target_dir) return false;
    char img_dir[SC_MAX_PATH], src_jpg[SC_MAX_PATH], src_gif[SC_MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s/images", target_dir);
    if (!resolve_ci_file(img_dir, "Dialogbutton.jpg", src_jpg, sizeof(src_jpg))) return false;

    char dst_gif[SC_MAX_PATH], dst_jpg[SC_MAX_PATH];
    snprintf(dst_gif, sizeof(dst_gif), "%s/_Dialogbuttonlocked.gif", img_dir);
    snprintf(dst_jpg, sizeof(dst_jpg), "%s/DialogButtonLocked.jpg", img_dir);
    if (resolve_ci_file(img_dir, "_dialogbutton.gif", src_gif, sizeof(src_gif))) {
        copy_file_posix(src_gif, dst_gif);
    }

    ScImage img;
    if (!load_image_argb(src_jpg, &img)) return false;
    for (int i = 0; i < img.w * img.h; ++i) {
        uint32_t c = img.argb[i];
        uint8_t a = (uint8_t)((c >> 24) & 0xFFu);
        uint8_t r = (uint8_t)((c >> 16) & 0xFFu);
        uint8_t g = (uint8_t)((c >>  8) & 0xFFu);
        uint8_t b = (uint8_t)( c        & 0xFFu);
        float gray = 1.85f * (float)r - 0.15f * (float)g - 0.65f * (float)b;
        if (gray < 0.0f) gray = 0.0f; else if (gray > 255.0f) gray = 255.0f;
        uint8_t v = (uint8_t)gray;
        img.argb[i] = ((uint32_t)a << 24) | ((uint32_t)v << 16) | ((uint32_t)v << 8) | (uint32_t)v;
    }
    bool ok = save_jpeg_argb(dst_jpg, img.w, img.h, img.argb, 95);
    sc_image_free(&img);
    if (ok && logger) logger("  [OK] Generated DialogButtonLocked.jpg & _Dialogbuttonlocked.gif");
    return ok;
}

bool zc_android_generate_advtemple5_tut(const char *target_dir, zc_android_scaler_log_fn logger) {
    if (!target_dir) return false;
    char img_dir[SC_MAX_PATH], t_path[SC_MAX_PATH], d_path[SC_MAX_PATH], dst_path[SC_MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s/images", target_dir);
    if (!resolve_ci_file(img_dir, "advtemple5.jpg", t_path, sizeof(t_path))) return false;
    if (!resolve_ci_file(img_dir, "advdoor5.jpg", d_path, sizeof(d_path))) return false;
    snprintf(dst_path, sizeof(dst_path), "%s/advtemple5_tut.jpg", img_dir);

    ScImage temple = {0}, door = {0};
    if (!load_image_argb(t_path, &temple) || !load_image_argb(d_path, &door)) {
        sc_image_free(&temple); sc_image_free(&door);
        return false;
    }
    const int cw = 330, ch = 99;
    uint32_t *comp = (uint32_t *)calloc((size_t)cw * (size_t)ch, sizeof(uint32_t));
    if (!comp) {
        sc_image_free(&temple); sc_image_free(&door);
        return false;
    }
    int copy_w = temple.w < cw ? temple.w : cw;
    int copy_h = temple.h < ch ? temple.h : ch;
    sc_blit_argb(comp, cw, 0, 0, temple.argb, temple.w, 0, 0, copy_w, copy_h);
    if (door.w >= 128 && door.h >= 50) {
        sc_blit_argb(comp, cw, 165, 28, door.argb, door.w, 64, 0, 64, 50);
    }
    sc_image_free(&temple);
    sc_image_free(&door);

    const int crop_x = 87, crop_w = 220, crop_h = 99;
    uint32_t *cropped = (uint32_t *)malloc((size_t)crop_w * (size_t)crop_h * sizeof(uint32_t));
    uint32_t *final_argb = NULL;
    bool ok = false;
    if (cropped) {
        sc_blit_argb(cropped, crop_w, 0, 0, comp, cw, crop_x, 0, crop_w, crop_h);
        if (resize_argb_bicubic(cropped, crop_w, crop_h, 190, 75, &final_argb)) {
            ok = save_jpeg_argb(dst_path, 190, 75, final_argb, 95);
            free(final_argb);
        }
        free(cropped);
    }
    free(comp);
    if (ok && logger) logger("  [OK] Generated advtemple5_tut.jpg (190x75)");
    return ok;
}

bool zc_android_generate_badotz_extra(const char *target_dir, zc_android_scaler_log_fn logger) {
    if (!target_dir) return false;
    char img_dir[SC_MAX_PATH], dotz_path[SC_MAX_PATH], dst_path[SC_MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s/images", target_dir);
    if (!resolve_ci_file(img_dir, "baDotz.gif", dotz_path, sizeof(dotz_path))) return false;
    snprintf(dst_path, sizeof(dst_path), "%s/baDotz_extra.gif", img_dir);

    ScImage src = {0};
    if (!load_image_argb(dotz_path, &src) || src.w <= 0 || src.h <= 0) {
        sc_image_free(&src);
        return false;
    }
    int w_dot = src.h;
    if (src.w >= 11 * src.h && src.w % 11 == 0) {
        sc_image_free(&src);
        return copy_file_posix(dotz_path, dst_path);
    }
    int total_w = 6 * w_dot, total_h = src.h;
    uint8_t *out_rgb = (uint8_t *)calloc((size_t)total_w * (size_t)total_h * 3u, 1);
    if (!out_rgb) { sc_image_free(&src); return false; }

    /* Pure-delta: write ONLY the 6 extra dots (Orange..Brown) into baDotz_extra.gif;
     * active mod's baDotz.gif stays untouched for cols 0..5 and zumaextracolor.dll stitches at load time. */
    static const struct { int src_dot_idx; const char *tbl; const char *col; int mode; } map[6] = {
        { 1, "baDotz_Dot2_to_Dot7_Orange", "Orange", 1 },
        { 0, "baDotz_Dot1_to_Dot8_Navy",   "Navy",   2 },
        { 0, "baDotz_Dot1_to_Dot9_Cyan",   "Cyan",   1 },
        { 3, "baDotz_Dot4_to_Dot10_Black", "Black",  3 },
        { 1, "baDotz_Dot2_to_Dot11_Cream", "Cream",  1 },
        { 4, "baDotz_Dot5_to_Dot12_Brown", "Brown",  0 }
    };
    for (int k = 0; k < 6; ++k) {
        int sx0 = map[k].src_dot_idx * w_dot;
        int dx0 = k * w_dot;
        int mode = map[k].mode;
        for (int y = 0; y < total_h; ++y) {
            for (int x = 0; x < w_dot; ++x) {
                int sx = sx0 + x;
                uint32_t c = (sx < src.w) ? src.argb[(size_t)y * (size_t)src.w + (size_t)sx] : 0;
                uint8_t r = (uint8_t)((c >> 16) & 0xFFu);
                uint8_t g = (uint8_t)((c >>  8) & 0xFFu);
                uint8_t b = (uint8_t)( c        & 0xFFu);
                size_t di = ((size_t)y * (size_t)total_w + (size_t)(dx0 + x)) * 3u;
                uint8_t ro, go, bo;
                if (mode == 1) {
                    sc_hsv_jcb_transform(r, g, b, map[k].col, false, &ro, &go, &bo);
                } else if (mode == 2) {
                    sc_dot_dark_navy_transform(r, g, b, &ro, &go, &bo);
                } else if (mode == 3) {
                    sc_dot_dark_black_transform(r, g, b, &ro, &go, &bo);
                } else {
                    sc_lut_transform_nearest(r, g, b, map[k].tbl, map[k].col, &ro, &go, &bo);
                }
                out_rgb[di] = ro; out_rgb[di + 1] = go; out_rgb[di + 2] = bo;
            }
        }
    }
    sc_image_free(&src);

    uint8_t pal[768]; memset(pal, 0, sizeof(pal));
    int pal_count = 0;
    size_t num_px = (size_t)total_w * (size_t)total_h;
    uint8_t *indices = (uint8_t *)malloc(num_px);
    if (!indices) { free(out_rgb); return false; }
    bool overflow = false;
    for (size_t i = 0; i < num_px; ++i) {
        uint8_t r = out_rgb[i * 3 + 0], g = out_rgb[i * 3 + 1], b = out_rgb[i * 3 + 2];
        int found = -1;
        for (int p = 0; p < pal_count; ++p) {
            if (pal[p * 3] == r && pal[p * 3 + 1] == g && pal[p * 3 + 2] == b) { found = p; break; }
        }
        if (found >= 0) {
            indices[i] = (uint8_t)found;
        } else if (pal_count < 256) {
            pal[pal_count * 3 + 0] = r; pal[pal_count * 3 + 1] = g; pal[pal_count * 3 + 2] = b;
            indices[i] = (uint8_t)(pal_count++);
        } else {
            overflow = true;
            break;
        }
    }
    if (overflow) {
        uint32_t *abuf = (uint32_t *)malloc(num_px * sizeof(uint32_t));
        if (abuf) {
            for (size_t i = 0; i < num_px; ++i) {
                abuf[i] = 0xFF000000u | ((uint32_t)out_rgb[i*3] << 16) | ((uint32_t)out_rgb[i*3+1] << 8) | out_rgb[i*3+2];
            }
            pal_count = quantize_median_cut(abuf, (int)num_px, indices, pal, 256);
            free(abuf);
        }
    }
    bool ok = write_gif_indexed(dst_path, total_w, total_h, indices, pal, pal_count > 0 ? pal_count : 256, -1);
    free(indices);
    free(out_rgb);
    if (ok && logger) logger("  [OK] Generated baDotz_extra.gif (6 extra dots, pure delta)");
    return ok;
}

static bool generate_single_gif_palette_shift(const char *src_file, const char *dst_file,
                                              const char *tbl_name, const char *dst_col,
                                              bool is_ball, bool is_light, bool use_jcb_hsv) {
    FILE *fi = fopen(src_file, "rb");
    if (!fi) return false;
    fseek(fi, 0, SEEK_END);
    long sz = ftell(fi);
    fseek(fi, 0, SEEK_SET);
    if (sz < 16 || sz > 4 * 1024 * 1024) { fclose(fi); return false; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(fi); return false; }
    if (fread(buf, 1, (size_t)sz, fi) != (size_t)sz) { free(buf); fclose(fi); return false; }
    fclose(fi);
    if (memcmp(buf, "GIF", 3) != 0) { free(buf); return false; }

    uint8_t packed = buf[10];
    if ((packed & 0x80u) != 0 && 13 + (1 << ((packed & 7u) + 1)) * 3 <= sz) {
        int color_count = 1 << ((packed & 7u) + 1);
        uint8_t *pal = &buf[13];
        int bg_idx = -1;
        if (!is_ball) {
            load_gif_argb_and_top_left_idx(src_file, NULL, &bg_idx);
            if (bg_idx < 0) bg_idx = buf[11];
        }
        for (int i = 0; i < color_count; ++i) {
            if (!is_ball && i == bg_idx) continue;
            if (!is_ball && strcmp(dst_col, "Brown") == 0 &&
                pal[i*3] == 0 && pal[i*3+1] == 0 && pal[i*3+2] == 0) continue;
            uint8_t ro, go, bo;
            if (is_ball) {
                if (strcmp(dst_col, "Brown") == 0 &&
                    (i == 255 || (pal[i*3] < 2 && pal[i*3+1] < 2 && pal[i*3+2] < 2))) {
                    ro = go = bo = 0;
                } else {
                    sc_lut_transform_exact(pal[i*3], pal[i*3+1], pal[i*3+2], tbl_name, dst_col, &ro, &go, &bo);
                }
            } else if (use_jcb_hsv) {
                sc_hsv_jcb_transform(pal[i*3], pal[i*3+1], pal[i*3+2], dst_col, is_light, &ro, &go, &bo);
            } else {
                sc_lut_transform_nearest(pal[i*3], pal[i*3+1], pal[i*3+2], tbl_name, dst_col, &ro, &go, &bo);
            }
            pal[i*3] = ro; pal[i*3+1] = go; pal[i*3+2] = bo;
        }
    }
    FILE *fo = fopen(dst_file, "wb");
    if (!fo) { free(buf); return false; }
    bool ok = (fwrite(buf, 1, (size_t)sz, fo) == (size_t)sz);
    fclose(fo);
    free(buf);
    return ok;
}

bool zc_android_generate_powerups(const char *target_dir, const bool *comp_checked, zc_android_scaler_log_fn logger) {
    if (!target_dir) return false;
    char img_dir[SC_MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s/images", target_dir);
    static const struct { const char *dst_col; const char *src_col; bool use_jcb_hsv; } pairs[6] = {
        { "Orange", "Yellow", true  }, { "Navy",  "Yellow", false }, { "Cyan",  "Blue",  true  },
        { "Black",  "Green",  false }, { "Cream", "Yellow", true  }, { "Brown", "Black", false }
    };
    static const char *types[5] = { "Accuracy", "Backwards", "Bomb", "Light", "Slow" };
    static const int comp_map[6][5] = {
        { 24, 29, 34, 39, 44 }, { 23, 28, 33, 38, 43 }, { 22, 27, 32, 37, 42 },
        { 20, 25, 30, 35, 40 }, { 21, 26, 31, 36, 41 }, { 125, 126, 127, 128, 129 }
    };
    int count = 0;
    for (int p = 0; p < 6; ++p) {
        for (int t = 0; t < 5; ++t) {
            int cidx = comp_map[p][t];
            if (comp_checked && !comp_checked[cidx]) continue;
            char req[128], src_path[SC_MAX_PATH], dst_path[SC_MAX_PATH], tbl[128];
            snprintf(req, sizeof(req), "ba%s%s.gif", types[t], pairs[p].src_col);
            if (!resolve_ci_file(img_dir, req, src_path, sizeof(src_path))) continue;
            snprintf(dst_path, sizeof(dst_path), "%s/ba%s%s.gif", img_dir, types[t], pairs[p].dst_col);
            snprintf(tbl, sizeof(tbl), "ba%s_%s_to_%s", types[t], pairs[p].src_col, pairs[p].dst_col);
            bool is_light = (strcmp(types[t], "Light") == 0);
            if (generate_single_gif_palette_shift(src_path, dst_path, tbl, pairs[p].dst_col,
                                                  false, is_light, pairs[p].use_jcb_hsv)) count++;
        }
    }
    if (logger) {
        char buf[192];
        snprintf(buf, sizeof(buf), "  [OK] Generated %d extra-color powerup sprite(s) in images/", count);
        logger(buf);
    }
    return true;
}

/* ========================================================================= */
/* 2. properties/resources_extra.xml Generator (Delta-Only)                  */
/* ========================================================================= */

static void sc_append_xml_fmt(char *buf, size_t cap, size_t *pos, const char *fmt, ...) {
    if (!buf || !pos || *pos >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *pos, cap - *pos, fmt, ap);
    va_end(ap);
    if (n > 0) {
        size_t adv = (size_t)n;
        if (*pos + adv >= cap) *pos = cap - 1;
        else *pos += adv;
    }
}

static int detect_gif_rows_for_stem(const char *img_dir, const char *stem, int fallback_rows) {
    char fn[96], rp[SC_MAX_PATH];
    snprintf(fn, sizeof(fn), "%s.gif", stem);
    if (!resolve_ci_file(img_dir, fn, rp, sizeof(rp))) return fallback_rows;
    FILE *fp = fopen(rp, "rb");
    if (!fp) return fallback_rows;
    uint8_t hdr[10];
    size_t n = fread(hdr, 1, 10, fp);
    fclose(fp);
    if (n != 10 || memcmp(hdr, "GIF", 3) != 0) return fallback_rows;
    int w = (int)hdr[6] | ((int)hdr[7] << 8);
    int h = (int)hdr[8] | ((int)hdr[9] << 8);
    if (w > 0 && h >= w && (h % w) == 0) return h / w;
    return fallback_rows;
}

bool zc_android_generate_resources_extra_xml(const char *target_dir, bool is_lite, bool full_game_mode,
                                             int target_w, int target_h, const bool *comp_checked,
                                             zc_android_scaler_log_fn logger) {
    (void)target_w; (void)target_h;
    if (!target_dir) return false;
    if (comp_checked && !comp_checked[13]) return true;

    char prop_dir[SC_MAX_PATH], res_path[SC_MAX_PATH], dst_path[SC_MAX_PATH], img_dir[SC_MAX_PATH], cust_dir[SC_MAX_PATH];
    snprintf(prop_dir, sizeof(prop_dir), "%s/properties", target_dir);
    snprintf(img_dir, sizeof(img_dir), "%s/images", target_dir);
    snprintf(cust_dir, sizeof(cust_dir), "%s/imagescustomres", target_dir);
    ensure_dir_recursive(prop_dir);
    if (!resolve_ci_file(prop_dir, "resources.xml", res_path, sizeof(res_path))) return false;
    snprintf(dst_path, sizeof(dst_path), "%s/resources_extra.xml", prop_dir);

    /* Inspect vanilla resources.xml read-only solely for WHITE_BALL alphagrid/rows defaults */
    char w_alpha[96] = "_ballalpha";
    int w_rows = 50;
    FILE *f = fopen(res_path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz > 0 && sz <= 4 * 1024 * 1024) {
        char *base = (char *)malloc((size_t)sz + 1u);
        if (base) {
            size_t rd = fread(base, 1, (size_t)sz, f);
            base[rd] = '\0';
            char *p_white = strstr(base, "<Image id=\"WHITE_BALL\"");
            if (p_white) {
                char *p_end = strchr(p_white, '>');
                if (p_end) {
                    char w_tag[512];
                    size_t wtl = (size_t)(p_end - p_white + 1);
                    if (wtl >= sizeof(w_tag)) wtl = sizeof(w_tag) - 1;
                    memcpy(w_tag, p_white, wtl);
                    w_tag[wtl] = '\0';
                    char *qa = strstr(w_tag, "alphagrid=\"");
                    if (!qa) qa = strstr(w_tag, "alphaimage=\"");
                    if (qa) { char *qq = strchr(qa, '"'); if (qq) sscanf(qq + 1, "%95[^\"]", w_alpha); }
                    char *qr = strstr(w_tag, "rows=");
                    if (qr) { w_rows = atoi(qr[5] == '"' ? qr + 6 : qr + 5); if (w_rows <= 0) w_rows = 50; }
                }
            }
            free(base);
        }
    }
    fclose(f);

    bool inc_dlg_locked = (!comp_checked || comp_checked[48]);
    bool inc_temple5    = (!comp_checked || comp_checked[46]);
    bool inc_door5      = (!comp_checked || comp_checked[45]);
    bool inc_tut5       = (!comp_checked || comp_checked[47]);
    bool inc_help_back  = (!comp_checked || comp_checked[49]);
    bool inc_help_front = (!comp_checked || comp_checked[50]);
    bool inc_tut_m      = (!comp_checked || comp_checked[51]);
    char mmbtn_p[SC_MAX_PATH];
    bool inc_mm_comp    = (full_game_mode &&
                           (resolve_ci_file(cust_dir, "mmbutton.jpg", mmbtn_p, sizeof(mmbtn_p)) ||
                            resolve_ci_file(cust_dir, "mmbutton.png", mmbtn_p, sizeof(mmbtn_p))));
    bool inc_extracolor = (!comp_checked || comp_checked[1]);
    bool inc_powerups   = (inc_extracolor && (!comp_checked || comp_checked[44]));

    char *out = (char *)malloc(16384u);
    if (!out) return false;
    out[0] = '\0';
    size_t pos = 0u;

    sc_append_xml_fmt(out, 16384u, &pos,
        "<?xml version=\"1.0\"?>\r\n"
        "<!-- ZuCompleluxe delta-only extra manifest (merged atop vanilla properties/resources.xml at runtime) -->\r\n"
        "<ResourceManifest>\r\n");

    if (inc_dlg_locked) {
        sc_append_xml_fmt(out, 16384u, &pos,
            "\r\n<Resources id=\"Register\">\r\n"
            "<SetDefaults path=\"images\" idprefix=\"IMAGE_\" />\r\n"
            "<Image id=\"DIALOG_BUTTON_LOCKED\"\t\tpath=\"DialogButtonLocked\" requires=\"zumatestingkit.dll\" />\r\n"
            "</Resources>\r\n");
    }

    if (inc_help_front || inc_help_back || inc_tut_m || inc_tut5) {
        sc_append_xml_fmt(out, 16384u, &pos,
            "\r\n<Resources id=\"HelpScreen\">\r\n"
            "<SetDefaults path=\"images\" idprefix=\"IMAGE_\" />\r\n");
        if (inc_help_front)
            sc_append_xml_fmt(out, 16384u, &pos,
                "<Image id=\"HELP_FRONT_DEV\"\t\t\t\tpath=\"helpfront_dev\" requires=\"zumatestingkit.dll\" />\r\n");
        if (inc_help_back)
            sc_append_xml_fmt(out, 16384u, &pos,
                "<Image id=\"HELP_BACK_DEV\"\t\t\t\tpath=\"helpback_dev\" requires=\"zumatestingkit.dll\" />\r\n");
        if (inc_tut_m)
            sc_append_xml_fmt(out, 16384u, &pos,
                "<Image id=\"TUT_MOUSE_M\"\t\t\t\t\tpath=\"tut_mouse_m\" cols=\"2\" requires=\"zumatestingkit.dll\" />\r\n");
        if (inc_tut5)
            sc_append_xml_fmt(out, 16384u, &pos,
                "<Image id=\"TUT_TEMPLE5\"\t\t\t\t\tpath=\"advtemple5_tut\" requires=\"zumatestingkit.dll\" />\r\n");
        sc_append_xml_fmt(out, 16384u, &pos, "</Resources>\r\n");
    }

    if (inc_mm_comp) {
        sc_append_xml_fmt(out, 16384u, &pos,
            "\r\n<Resources id=\"MainMenu\">\r\n"
            "<SetDefaults path=\"images\" idprefix=\"IMAGE_\" />\r\n"
            "<Image id=\"MM_BUTTON\"\t\t\t\t\tpath=\"mmbutton\" cols=\"7\" requires=\"zumareshandler.dll\" />\r\n"
            "<Image id=\"MM_BUTTON_TRIGGER\"\t\t\tpath=\"mmbutton_trigger\" cols=\"3\" requires=\"zumareshandler.dll\" />\r\n"
            "</Resources>\r\n");
    }

    if (inc_temple5 || inc_door5) {
        sc_append_xml_fmt(out, 16384u, &pos,
            "\r\n<Resources id=\"AdventureScreen\">\r\n"
            "<SetDefaults path=\"images\" idprefix=\"IMAGE_\" />\r\n");
        if (inc_temple5)
            sc_append_xml_fmt(out, 16384u, &pos,
                "<Image id=\"ADVTEMPLE5\"\t\t\t\t\tpath=\"advtemple5\" alphaimage=\"_advtemple5\" requires=\"zumatestingkit.dll\" />\r\n");
        if (inc_door5)
            sc_append_xml_fmt(out, 16384u, &pos,
                "<Image id=\"ADVDOOR5\"\t\t\t\t\tpath=\"advdoor5\" cols=\"3\" requires=\"zumatestingkit.dll\" />\r\n");
        sc_append_xml_fmt(out, 16384u, &pos, "</Resources>\r\n");
    }

    if (inc_extracolor) {
        int r_or = detect_gif_rows_for_stem(img_dir, "baBallOrange", w_rows);
        int r_nv = detect_gif_rows_for_stem(img_dir, "baBallNavy",   w_rows);
        int r_cy = detect_gif_rows_for_stem(img_dir, "baBallCyan",   w_rows);
        int r_bk = detect_gif_rows_for_stem(img_dir, "baBallBlack",  w_rows);
        int r_cr = detect_gif_rows_for_stem(img_dir, "baBallCream",  w_rows);
        int r_br = detect_gif_rows_for_stem(img_dir, "baBallBrown",  w_rows);

        sc_append_xml_fmt(out, 16384u, &pos,
            "\r\n<Resources id=\"LoadingThread\" requires=\"zumaextracolor.dll\">\r\n"
            "<SetDefaults path=\"images\" idprefix=\"IMAGE_\" />\r\n"
            "<Image id=\"ORANGE_BALL\"\t\t\t\t\tpath=\"baBallOrange\" alphagrid=\"%s\" rows=\"%d\" />\r\n"
            "<Image id=\"NAVY_BALL\"\t\t\t\t\tpath=\"baBallNavy\" alphagrid=\"%s\" rows=\"%d\" />\r\n"
            "<Image id=\"CYAN_BALL\"\t\t\t\t\tpath=\"baBallCyan\" alphagrid=\"%s\" rows=\"%d\" />\r\n"
            "<Image id=\"BLACK_BALL\"\t\t\t\t\tpath=\"baBallBlack\" alphagrid=\"%s\" rows=\"%d\" />\r\n"
            "<Image id=\"CREAM_BALL\"\t\t\t\t\tpath=\"baBallCream\" alphagrid=\"%s\" rows=\"%d\" />\r\n"
            "<Image id=\"BROWN_BALL\"\t\t\t\t\tpath=\"baBallBrown\" alphagrid=\"%s\" rows=\"%d\" alias=\"BALL_END\" />\r\n"
            "<Image id=\"NEXT_BALL\"\t\t\t\t\tpath=\"baDotz_extra\" cols=\"12\" />\r\n",
            w_alpha, r_or, w_alpha, r_nv, w_alpha, r_cy,
            w_alpha, r_bk, w_alpha, r_cr, w_alpha, r_br);

        if (inc_powerups) {
            sc_append_xml_fmt(out, 16384u, &pos,
                "\r\n"
                "<Image id=\"ORANGE_ACCURACY\"\t\t\t\tpath=\"baAccuracyOrange\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"NAVY_ACCURACY\"\t\t\t\tpath=\"baAccuracyNavy\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CYAN_ACCURACY\"\t\t\t\tpath=\"baAccuracyCyan\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BLACK_ACCURACY\"\t\t\t\tpath=\"baAccuracyBlack\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CREAM_ACCURACY\"\t\t\t\tpath=\"baAccuracyCream\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BROWN_ACCURACY\"\t\t\t\tpath=\"baAccuracyBrown\" alphaimage=\"_ballalpha\" />\r\n"
                "\r\n"
                "<Image id=\"ORANGE_BACKWARDS\"\t\t\t\tpath=\"baBackwardsOrange\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"NAVY_BACKWARDS\"\t\t\t\tpath=\"baBackwardsNavy\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CYAN_BACKWARDS\"\t\t\t\tpath=\"baBackwardsCyan\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BLACK_BACKWARDS\"\t\t\t\tpath=\"baBackwardsBlack\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CREAM_BACKWARDS\"\t\t\t\tpath=\"baBackwardsCream\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BROWN_BACKWARDS\"\t\t\t\tpath=\"baBackwardsBrown\" alphaimage=\"_ballalpha\" />\r\n"
                "\r\n"
                "<Image id=\"ORANGE_SLOW\"\t\t\t\t\tpath=\"baSlowOrange\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"NAVY_SLOW\"\t\t\t\t\tpath=\"baSlowNavy\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CYAN_SLOW\"\t\t\t\t\tpath=\"baSlowCyan\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BLACK_SLOW\"\t\t\t\t\tpath=\"baSlowBlack\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"CREAM_SLOW\"\t\t\t\t\tpath=\"baSlowCream\" alphaimage=\"_ballalpha\" />\r\n"
                "<Image id=\"BROWN_SLOW\"\t\t\t\t\tpath=\"baSlowBrown\" alphaimage=\"_ballalpha\" />\r\n"
                "\r\n"
                "<Image id=\"ORANGE_BOMB\"\t\t\t\t\tpath=\"baBombOrange\" alphaimage=\"_baBomb\" />\r\n"
                "<Image id=\"NAVY_BOMB\"\t\t\t\t\tpath=\"baBombNavy\" alphaimage=\"_baBomb\" />\r\n"
                "<Image id=\"CYAN_BOMB\"\t\t\t\t\tpath=\"baBombCyan\" alphaimage=\"_baBomb\" />\r\n"
                "<Image id=\"BLACK_BOMB\"\t\t\t\t\tpath=\"baBombBlack\" alphaimage=\"_baBomb\" />\r\n"
                "<Image id=\"CREAM_BOMB\"\t\t\t\t\tpath=\"baBombCream\" alphaimage=\"_baBomb\" />\r\n"
                "<Image id=\"BROWN_BOMB\"\t\t\t\t\tpath=\"baBombBrown\" alphaimage=\"_baBomb\" />\r\n"
                "\r\n"
                "<Image id=\"ORANGE_LIGHT\"\t\t\t\tpath=\"baLightOrange\" alphaimage=\"_baLight\" />\r\n"
                "<Image id=\"NAVY_LIGHT\"\t\t\t\t\tpath=\"baLightNavy\" alphaimage=\"_baLight\" />\r\n"
                "<Image id=\"CYAN_LIGHT\"\t\t\t\t\tpath=\"baLightCyan\" alphaimage=\"_baLight\" />\r\n"
                "<Image id=\"BLACK_LIGHT\"\t\t\t\t\tpath=\"baLightBlack\" alphaimage=\"_baLight\" />\r\n"
                "<Image id=\"CREAM_LIGHT\"\t\t\t\t\tpath=\"baLightCream\" alphaimage=\"_baLight\" />\r\n"
                "<Image id=\"BROWN_LIGHT\"\t\t\t\t\tpath=\"baLightBrown\" alphaimage=\"_baLight\" />\r\n");
        }
        sc_append_xml_fmt(out, 16384u, &pos, "</Resources>\r\n");
    }

    sc_append_xml_fmt(out, 16384u, &pos, "\r\n</ResourceManifest>\r\n");

    FILE *fo = fopen(dst_path, "wb");
    bool ok = false;
    if (fo) {
        ok = (fwrite(out, 1, pos, fo) == pos);
        fclose(fo);
    }
    free(out);
    if (ok && logger) {
        char buf[192];
        snprintf(buf, sizeof(buf), "  [OK] Generated delta-only properties/resources_extra.xml (%s: optional extra/override entries)", is_lite ? "Lite" : "Full");
        logger(buf);
    }
    return ok;
}

/* ========================================================================= */
/* 3. Procedural Custom Menubar Reconstruction                               */
/* ========================================================================= */

typedef struct { int w, h; uint8_t *data; } RawBuf;

static bool load_raw_rgb24(const char *path, RawBuf *out) {
    ScImage img = {0};
    if (!load_image_argb(path, &img)) return false;
    uint8_t *d = (uint8_t *)malloc((size_t)img.w * (size_t)img.h * 3u);
    if (!d) { sc_image_free(&img); return false; }
    for (int i = 0; i < img.w * img.h; ++i) {
        uint32_t c = img.argb[i];
        d[i*3 + 0] = (uint8_t)((c >> 16) & 0xFFu);
        d[i*3 + 1] = (uint8_t)((c >>  8) & 0xFFu);
        d[i*3 + 2] = (uint8_t)( c        & 0xFFu);
    }
    out->w = img.w; out->h = img.h; out->data = d;
    sc_image_free(&img);
    return true;
}

static bool load_raw_mask8(const char *path, RawBuf *out) {
    ScImage img = {0};
    if (!load_image_argb(path, &img)) return false;
    uint8_t *d = (uint8_t *)malloc((size_t)img.w * (size_t)img.h);
    if (!d) { sc_image_free(&img); return false; }
    for (int i = 0; i < img.w * img.h; ++i) {
        uint32_t c = img.argb[i];
        uint8_t r = (uint8_t)((c >> 16) & 0xFFu);
        uint8_t g = (uint8_t)((c >>  8) & 0xFFu);
        uint8_t b = (uint8_t)( c        & 0xFFu);
        d[i] = (uint8_t)((r * 77u + g * 150u + b * 29u) >> 8);
    }
    out->w = img.w; out->h = img.h; out->data = d;
    sc_image_free(&img);
    return true;
}

static void raw_blit(uint8_t *dst, int dst_w, int dst_x, int dst_y,
                     const uint8_t *src, int src_w, int src_x, int src_y,
                     int w, int h, int bpp) {
    if (!dst || !src || w <= 0 || h <= 0) return;
    for (int y = 0; y < h; ++y) {
        memcpy(dst + ((size_t)(dst_y + y) * (size_t)dst_w + (size_t)dst_x) * (size_t)bpp,
               src + ((size_t)(src_y + y) * (size_t)src_w + (size_t)src_x) * (size_t)bpp,
               (size_t)w * (size_t)bpp);
    }
}

static void raw_tile_h(uint8_t *dst, int dst_w, int dst_x, int dst_y,
                       const uint8_t *tile, int tile_w, int tile_h, int length, int bpp) {
    if (!dst || !tile || length <= 0 || tile_w <= 0 || tile_h <= 0) return;
    int cur_x = dst_x, rem = length;
    while (rem > 0) {
        int cw = rem < tile_w ? rem : tile_w;
        raw_blit(dst, dst_w, cur_x, dst_y, tile, tile_w, 0, 0, cw, tile_h, bpp);
        cur_x += cw; rem -= cw;
    }
}

static void raw_tile_v(uint8_t *dst, int dst_w, int dst_x, int dst_y,
                       const uint8_t *tile, int tile_w, int tile_h, int length, int bpp) {
    if (!dst || !tile || length <= 0 || tile_w <= 0 || tile_h <= 0) return;
    int cur_y = dst_y, rem = length;
    while (rem > 0) {
        int ch = rem < tile_h ? rem : tile_h;
        raw_blit(dst, dst_w, dst_x, cur_y, tile, tile_w, 0, 0, tile_w, ch, bpp);
        cur_y += ch; rem -= ch;
    }
}

static void raw_blend_seam(uint8_t *dst, int dst_w, int seam_x, int dst_y,
                           const uint8_t *src, int src_w, int src_x, int src_y,
                           int w, int h, int blend_w, int bpp) {
    if (!dst || !src || w <= 0 || h <= 0) return;
    if (blend_w > w) blend_w = w;
    for (int y = 0; y < h; ++y) {
        uint8_t *drow = dst + ((size_t)(dst_y + y) * (size_t)dst_w + (size_t)seam_x) * (size_t)bpp;
        const uint8_t *srow = src + ((size_t)(src_y + y) * (size_t)src_w + (size_t)src_x) * (size_t)bpp;
        for (int x = 0; x < blend_w; ++x) {
            double t = (blend_w > 1) ? ((double)x / (double)(blend_w - 1)) : 1.0;
            double wt = 3.0 * t * t - 2.0 * t * t * t;
            for (int c = 0; c < bpp; ++c) {
                double v = (1.0 - wt) * (double)drow[x * bpp + c] + wt * (double)srow[x * bpp + c];
                int iv = (int)(v + 0.5);
                if (iv < 0) iv = 0;
                if (iv > 255) iv = 255;
                drow[x * bpp + c] = (uint8_t)iv;
            }
        }
        if (w > blend_w) {
            memcpy(drow + (size_t)blend_w * (size_t)bpp,
                   srow + (size_t)blend_w * (size_t)bpp,
                   (size_t)(w - blend_w) * (size_t)bpp);
        }
    }
}

bool zc_android_generate_custom_menubar(const char *target_dir, int target_w, int target_h,
                                        zc_android_scaler_log_fn logger) {
    if (!target_dir) return false;
    if (target_w < 480) target_w = 480;
    if (target_h < 320) target_h = 320;

    char img_dir[SC_MAX_PATH], custom_dir[SC_MAX_PATH], p_rgb[SC_MAX_PATH], p_mask[SC_MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s/images", target_dir);
    snprintf(custom_dir, sizeof(custom_dir), "%s/imagescustomres", target_dir);
    ensure_dir_recursive(custom_dir);

    if (!resolve_ci_file(img_dir, "menubar.jpg", p_rgb, sizeof(p_rgb)) ||
        !resolve_ci_file(img_dir, "_menubar.gif", p_mask, sizeof(p_mask))) {
        return false;
    }
    RawBuf v_rgb = {0}, v_mask = {0};
    if (!load_raw_rgb24(p_rgb, &v_rgb) || !load_raw_mask8(p_mask, &v_mask)) {
        free(v_rgb.data); free(v_mask.data);
        return false;
    }

    /* Synthesize all 22 Menubar Tiles purely from retail menubar.jpg & _menubar.gif */
    RawBuf t_rgb[11] = {{0}}, t_mask[11] = {{0}};
    {
        ZcProcBuf p_rgb[11] = {{0}}, p_mask[11] = {{0}};
        if (zc_proc_synthesize_menubar_tiles(v_rgb.data, v_rgb.w, v_rgb.h, v_mask.data, p_rgb, p_mask)) {
            for (int i = 0; i < 11; ++i) {
                t_rgb[i].w = p_rgb[i].w; t_rgb[i].h = p_rgb[i].h; t_rgb[i].data = p_rgb[i].data;
                t_mask[i].w = p_mask[i].w; t_mask[i].h = p_mask[i].h; t_mask[i].data = p_mask[i].data;
            }
        }
    }

    uint8_t *out_rgb  = (uint8_t *)calloc((size_t)target_w * (size_t)target_h * 3u, 1);
    uint8_t *out_mask = (uint8_t *)calloc((size_t)target_w * (size_t)target_h, 1);
    if (!out_rgb || !out_mask) {
        free(out_rgb); free(out_mask); free(v_rgb.data); free(v_mask.data);
        for (int i = 0; i < 11; ++i) { free(t_rgb[i].data); free(t_mask[i].data); }
        return false;
    }

    for (int pass = 0; pass < 2; ++pass) {
        uint8_t *out_buf = (pass == 0) ? out_rgb : out_mask;
        const uint8_t *v_src = (pass == 0) ? v_rgb.data : v_mask.data;
        RawBuf *tiles = (pass == 0) ? t_rgb : t_mask;
        int bpp = (pass == 0) ? 3 : 1;
        int pillar_w = 24, mid_h = target_h - 42 - 24;

        /* 1. Left & Right Pillars */
        raw_blit(out_buf, target_w, 0, 0, v_src, 640, 0, 0, pillar_w, 42, bpp);
        raw_blit(out_buf, target_w, 0, target_h - 24, v_src, 640, 0, 456, pillar_w, 24, bpp);
        if (mid_h > 0 && tiles[7].data) raw_tile_v(out_buf, target_w, 0, 42, tiles[7].data, 24, 15, mid_h, bpp);

        raw_blit(out_buf, target_w, target_w - pillar_w, 0, v_src, 640, 640 - pillar_w, 0, pillar_w, 42, bpp);
        raw_blit(out_buf, target_w, target_w - pillar_w, target_h - 24, v_src, 640, 640 - pillar_w, 456, pillar_w, 24, bpp);
        if (mid_h > 0 && tiles[8].data) raw_tile_v(out_buf, target_w, target_w - pillar_w, 42, tiles[8].data, 24, 15, mid_h, bpp);

        /* 3. Bottom Border */
        int b_y = target_h - 24;
        if (target_w >= 591) {
            int delta_w = target_w - 640;
            int dw_l = (delta_w >= 0) ? (delta_w / 2) : -((-delta_w) / 2);
            int dw_r = delta_w - dw_l;
            if (dw_l >= 0) {
                int cx = 0;
                raw_blit(out_buf, target_w, cx, b_y, v_src, 640, 0, 456, 124, 24, bpp); cx += 124;
                if (dw_l > 0 && tiles[9].data) raw_tile_h(out_buf, target_w, cx, b_y, tiles[9].data, 15, 24, dw_l, bpp);
                cx += dw_l;
                raw_blit(out_buf, target_w, cx, b_y, v_src, 640, 124, 456, 196, 24, bpp); cx += 196;
                raw_blit(out_buf, target_w, cx, b_y, v_src, 640, 320, 456, 206, 24, bpp); cx += 206;
                if (dw_r > 0 && tiles[10].data) raw_tile_h(out_buf, target_w, cx, b_y, tiles[10].data, 15, 24, dw_r, bpp);
                cx += dw_r;
                raw_blit(out_buf, target_w, cx, b_y, v_src, 640, 526, 456, 114, 24, bpp);
            } else {
                int cx = 0;
                raw_blit(out_buf, target_w, cx, b_y, v_src, 640, 0, 456, 124 + dw_l, 24, bpp); cx += 124 + dw_l;
                raw_blit(out_buf, target_w, cx, b_y, v_src, 640, 124, 456, 196, 24, bpp); cx += 196;
                raw_blit(out_buf, target_w, cx, b_y, v_src, 640, 320, 456, 206, 24, bpp); cx += 206;
                raw_blit(out_buf, target_w, cx, b_y, v_src, 640, 526 - dw_r, 456, 114 + dw_r, 24, bpp);
            }
        } else {
            int rem_bot = target_w - 48 - 80;
            int side_l = rem_bot / 2, side_r = rem_bot - side_l, cx = 0;
            raw_blit(out_buf, target_w, cx, b_y, v_src, 640, 0, 456, 24, 24, bpp); cx += 24;
            if (side_l > 0 && tiles[9].data) raw_tile_h(out_buf, target_w, cx, b_y, tiles[9].data, 15, 24, side_l, bpp);
            cx += side_l;
            raw_blit(out_buf, target_w, cx, b_y, v_src, 640, 280, 456, 80, 24, bpp); cx += 80;
            if (side_r > 0 && tiles[10].data) raw_tile_h(out_buf, target_w, cx, b_y, tiles[10].data, 15, 24, side_r, bpp);
            cx += side_r;
            raw_blit(out_buf, target_w, cx, b_y, v_src, 640, 616, 456, 24, 24, bpp);
        }

        /* 4. Top Bar & Buttons */
        if (target_w >= 591) {
            int extra_w = target_w - 800;
            int ba = 30, bb = 77, bc = 57, bd = 45;
            int add_a = 0, add_b = 0, add_c = 0, add_d = 0;
            if (extra_w >= 0) {
                add_a = (int)llround(extra_w * 0.15);
                add_b = (int)llround(extra_w * 0.35);
                add_c = (int)llround(extra_w * 0.35);
                add_d = extra_w - add_a - add_b - add_c;
                ba += add_a; bb += add_b; bc += add_c; bd += add_d;
            } else {
                int s = -extra_w;
                int sha = (int)llround(s * (30.0 / 209.0)), shb = (int)llround(s * (77.0 / 209.0));
                int shc = (int)llround(s * (57.0 / 209.0));
                ba = ba > sha ? ba - sha : 0; bb = bb > shb ? bb - shb : 0;
                bc = bc > shc ? bc - shc : 0;
                bd = (target_w - 591) - ba - bb - bc;
                if (bd < 0) bd = 0;
            }
            int c1_w = 134, c2_w = 109, c3_w = 113, c4_w = 113, c5_w = 122;
            int c1_x = 0, c2_x = c1_x + c1_w + ba, c3_x = c2_x + c2_w + bb;
            int c4_x = c3_x + c3_w + bc, c5_x = c4_x + c4_w + bd;
            raw_blit(out_buf, target_w, c1_x, 0, v_src, 640, 0,   0, c1_w, 42, bpp);
            raw_blit(out_buf, target_w, c2_x, 0, v_src, 640, 133, 0, c2_w, 42, bpp);
            raw_blit(out_buf, target_w, c3_x, 0, v_src, 640, 270, 0, c3_w, 42, bpp);
            raw_blit(out_buf, target_w, c4_x, 0, v_src, 640, 390, 0, c4_w, 42, bpp);
            raw_blit(out_buf, target_w, c5_x, 0, v_src, 640, 518, 0, c5_w, 42, bpp);

            int bra = c1_x + c1_w, brb = c2_x + c2_w, brc = c3_x + c3_w, brd = c4_x + c4_w;
            if (extra_w >= 0) {
                if (tiles[0].data) raw_blit(out_buf, target_w, bra, 0, tiles[0].data, 30, 0, 0, 30, 42, bpp);
                if (add_a > 0 && tiles[4].data) raw_tile_h(out_buf, target_w, bra + 30, 0, tiles[4].data, 15, 42, add_a, bpp);
                if (tiles[1].data) raw_blit(out_buf, target_w, brb, 0, tiles[1].data, 77, 0, 0, 77, 42, bpp);
                if (add_b > 0 && tiles[5].data) raw_tile_h(out_buf, target_w, brb + 77, 0, tiles[5].data, 26, 42, add_b, bpp);
                if (tiles[2].data) raw_blit(out_buf, target_w, brc, 0, tiles[2].data, 57, 0, 0, 57, 42, bpp);
                if (add_c > 0 && tiles[6].data) raw_tile_h(out_buf, target_w, brc + 57, 0, tiles[6].data, 26, 42, add_c, bpp);
                if (tiles[3].data) raw_blit(out_buf, target_w, brd, 0, tiles[3].data, 45, 0, 0, 45, 42, bpp);
                if (add_d > 0 && tiles[4].data) raw_tile_h(out_buf, target_w, brd + 45, 0, tiles[4].data, 15, 42, add_d, bpp);
            } else {
                if (ba > 0 && tiles[0].data) raw_blit(out_buf, target_w, bra, 0, tiles[0].data, 30, 0, 0, ba, 42, bpp);
                if (bb > 0 && tiles[1].data) raw_blit(out_buf, target_w, brb, 0, tiles[1].data, 77, 0, 0, bb, 42, bpp);
                if (bc > 0 && tiles[2].data) raw_blit(out_buf, target_w, brc, 0, tiles[2].data, 57, 0, 0, bc, 42, bpp);
                if (bd > 0 && tiles[3].data) raw_blit(out_buf, target_w, brd, 0, tiles[3].data, 45, 0, 0, bd, 42, bpp);
            }
        } else {
            /* Compact / Sub-591 (480 <= W < 591): v0.6.2 smoothstep blend between trimmed compartments */
            int extra = target_w - 479;
            int ba = extra / 4, bb = extra / 4, bc = extra / 4, bd = extra - ba - bb - bc;
            int cur_end = 0;
            raw_blit(out_buf, target_w, 0, 0, v_src, 640, 0, 0, 126, 42, bpp);
            cur_end = 126;
            if (ba > 0 && tiles[4].data) raw_tile_h(out_buf, target_w, cur_end, 0, tiles[4].data, 15, 42, ba, bpp);
            cur_end += ba;
            raw_blend_seam(out_buf, target_w, cur_end - 7, 0, v_src, 640, 165, 0, 76, 42, 7, bpp);
            cur_end = cur_end - 7 + 76;
            if (bb > 0 && tiles[5].data) raw_tile_h(out_buf, target_w, cur_end, 0, tiles[5].data, 26, 42, bb, bpp);
            cur_end += bb;
            raw_blend_seam(out_buf, target_w, cur_end - 7, 0, v_src, 640, 260, 0, 121, 42, 7, bpp);
            cur_end = cur_end - 7 + 121;
            if (bc > 0 && tiles[5].data) raw_tile_h(out_buf, target_w, cur_end, 0, tiles[5].data, 26, 42, bc, bpp);
            cur_end += bc;
            raw_blend_seam(out_buf, target_w, cur_end - 7, 0, v_src, 640, 399, 0, 76, 42, 7, bpp);
            cur_end = cur_end - 7 + 76;
            if (bd > 0 && tiles[4].data) raw_tile_h(out_buf, target_w, cur_end, 0, tiles[4].data, 15, 42, bd, bpp);
            cur_end += bd;
            raw_blend_seam(out_buf, target_w, cur_end - 7, 0, v_src, 640, 532, 0, 108, 42, 7, bpp);
        }
    }

    int inner_w = target_w - 48;
    if (inner_w > 0 && target_h > 66) {
        for (int y = 42; y < target_h - 24; ++y) {
            memset(out_rgb + ((size_t)y * (size_t)target_w + 24u) * 3u, 0, (size_t)inner_w * 3u);
            memset(out_mask + (size_t)y * (size_t)target_w + 24u, 0, (size_t)inner_w);
        }
    }

    char out_jpg[SC_MAX_PATH], out_gif[SC_MAX_PATH];
    snprintf(out_jpg, sizeof(out_jpg), "%s/menubar.jpg", custom_dir);
    snprintf(out_gif, sizeof(out_gif), "%s/_menubar.gif", custom_dir);
    bool ok1 = save_jpeg_rgb(out_jpg, target_w, target_h, out_rgb, 95);
    uint8_t gpal[256 * 3];
    for (int i = 0; i < 256; ++i) { gpal[i*3] = (uint8_t)i; gpal[i*3+1] = (uint8_t)i; gpal[i*3+2] = (uint8_t)i; }
    bool ok2 = write_gif_indexed(out_gif, target_w, target_h, out_mask, gpal, 256, -1);

    free(out_rgb); free(out_mask); free(v_rgb.data); free(v_mask.data);
    for (int i = 0; i < 11; ++i) { free(t_rgb[i].data); free(t_mask[i].data); }
    if (ok1 && ok2 && logger) {
        char buf[160];
        snprintf(buf, sizeof(buf), "  [OK] Procedurally reconstructed menubar (%dx%d) in imagescustomres/", target_w, target_h);
        logger(buf);
    }
    return ok1 && ok2;
}

/* ========================================================================= */
/* 4. Scaled UI Assets -> imagescustomres/                                   */
/* ========================================================================= */

typedef struct {
    char rel_name[96];
    char full_path[SC_MAX_PATH];
    int cols, rows;
} ScScaledItem;

static void add_scaled_item(ScScaledItem *items, int *count, const char *rel, const char *full, int c, int r) {
    if (!rel || !full || !*rel || *count >= SC_MAX_ITEMS) return;
    for (int i = 0; i < *count; ++i) {
        if (strcasecmp(items[i].rel_name, rel) == 0) return;
    }
    snprintf(items[*count].rel_name, sizeof(items[*count].rel_name), "%s", rel);
    snprintf(items[*count].full_path, sizeof(items[*count].full_path), "%s", full);
    items[*count].cols = c > 0 ? c : 1;
    items[*count].rows = r > 0 ? r : 1;
    (*count)++;
}

static bool resolve_img_by_stem(const char *img_dir, const char *base_name,
                                char *out_path, size_t out_sz, char *out_base, size_t base_sz) {
    static const char *const exts[3] = { ".jpg", ".gif", ".png" };
    for (int i = 0; i < 3; ++i) {
        char cand[128];
        snprintf(cand, sizeof(cand), "%s%s", base_name, exts[i]);
        if (resolve_ci_file(img_dir, cand, out_path, out_sz)) {
            const char *sl = strrchr(out_path, '/');
            snprintf(out_base, base_sz, "%s", sl ? sl + 1 : out_path);
            return true;
        }
    }
    return false;
}

static bool is_blacklisted_for_customres(const char *name) {
    if (!name || !*name) return true;
    char lc[128];
    snprintf(lc, sizeof(lc), "%s", name);
    for (char *p = lc; *p; ++p) *p = (char)tolower((unsigned char)*p);
    if (strstr(lc, "ball") || strstr(lc, "tut_title") ||
        strstr(lc, "cursor") || strstr(lc, "tut_mouse") ||
        strcmp(lc, "_ballalpha") == 0 || strcmp(lc, "ballalpha") == 0 ||
        strcmp(lc, "_ballshadow") == 0 || strcmp(lc, "smallfrogonpad") == 0 ||
        strcmp(lc, "hatchback") == 0 || strcmp(lc, "tongue") == 0 ||
        strcmp(lc, "eyeblink") == 0 || strcmp(lc, "hole") == 0 ||
        strcmp(lc, "pitcover") == 0 || strcmp(lc, "coin") == 0 ||
        strcmp(lc, "gauge") == 0 || strcmp(lc, "gaugegreen") == 0 ||
        strcmp(lc, "toadlives") == 0) {
        return true;
    }
    return false;
}

bool zc_android_generate_scaled_ui_assets(const char *target_dir, int target_w, int target_h,
                                          bool full_game_mode, zc_android_scaler_log_fn logger) {
    if (!target_dir) return false;
    if (target_w < 480) target_w = 480;
    if (target_h < 320) target_h = 320;

    char img_dir[SC_MAX_PATH], prop_dir[SC_MAX_PATH], custom_dir[SC_MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s/images", target_dir);
    snprintf(prop_dir, sizeof(prop_dir), "%s/properties", target_dir);
    snprintf(custom_dir, sizeof(custom_dir), "%s/imagescustomres", target_dir);
    ensure_dir_recursive(custom_dir);

    double sx = (double)target_w / 640.0, sy = (double)target_h / 480.0;
    double scale = sx < sy ? sx : sy;

    char res_p[SC_MAX_PATH], extra_p[SC_MAX_PATH];
    if (!resolve_ci_file(prop_dir, "resources.xml", res_p, sizeof(res_p))) return false;
    FILE *f1 = fopen(res_p, "rb");
    if (!f1) return false;
    fseek(f1, 0, SEEK_END); long sz1 = ftell(f1); fseek(f1, 0, SEEK_SET);
    long sz2 = 0;
    FILE *f2 = resolve_ci_file(prop_dir, "resources_extra.xml", extra_p, sizeof(extra_p)) ? fopen(extra_p, "rb") : NULL;
    if (f2) { fseek(f2, 0, SEEK_END); sz2 = ftell(f2); fseek(f2, 0, SEEK_SET); }
    char *xml = (char *)malloc((size_t)(sz1 + sz2 + 2));
    if (!xml) { fclose(f1); if (f2) fclose(f2); return false; }
    fread(xml, 1, (size_t)sz1, f1); fclose(f1);
    if (f2) {
        xml[sz1] = '\n';
        fread(xml + sz1 + 1, 1, (size_t)sz2, f2); fclose(f2);
        xml[sz1 + 1 + sz2] = '\0';
    } else {
        xml[sz1] = '\0';
    }

    ScScaledItem items[SC_MAX_ITEMS];
    int item_count = 0;
    static const char *const groups[6] = {
        "Init", "MainMenu", "AdventureScreen", "GauntletScreen", "HelpScreen", "MoreGames"
    };
    for (size_t g = 0; g < 6; ++g) {
        char g_open[64];
        snprintf(g_open, sizeof(g_open), "<Resources id=\"%s\"", groups[g]);
        char *gc = xml;
        while ((gc = strstr(gc, g_open)) != NULL) {
            char *ge = strstr(gc, "</Resources>");
            if (!ge) break;
            char *cur = gc;
            while (cur < ge) {
                char *pi = strstr(cur, "<Image ");
                if (!pi || pi >= ge) break;
                char *pe = strstr(pi, "/>");
                if (!pe || pe >= ge) break;
                char tag[512];
                size_t tl = (size_t)(pe - pi);
                if (tl >= sizeof(tag)) tl = sizeof(tag) - 1;
                memcpy(tag, pi, tl); tag[tl] = '\0';

                char pv[96] = {0}, av[96] = {0};
                int cols = 1, rows = 1;
                char *pp = strstr(tag, "path=\"");
                if (pp) sscanf(pp + 6, "%95[^\"]", pv);
                char *pa = strstr(tag, "alphaimage=\"");
                if (!pa) pa = strstr(tag, "alphagrid=\"");
                if (pa) { char *q = strchr(pa, '"'); if (q) sscanf(q + 1, "%95[^\"]", av); }
                char *pc = strstr(tag, "cols=");
                if (pc) cols = atoi(pc[5] == '"' ? pc + 6 : pc + 5);
                char *pr = strstr(tag, "rows=");
                if (pr) rows = atoi(pr[5] == '"' ? pr + 6 : pr + 5);

                const char *names[2] = { pv, av };
                for (int n = 0; n < 2; ++n) {
                    if (!names[n][0] || is_blacklisted_for_customres(names[n])) continue;
                    if (full_game_mode && is_fullgame_customres_override(names[n])) continue;
                    if (full_game_mode &&
                        (strcasecmp(names[n], "mmarcadebutton") == 0 ||
                         strcasecmp(names[n], "mmgauntletbutton") == 0 ||
                         strcasecmp(names[n], "mmoptionsbutton") == 0)) {
                        continue;
                    }
                    char rp[SC_MAX_PATH], bn[96], mn[112];
                    if (resolve_img_by_stem(img_dir, names[n], rp, sizeof(rp), bn, sizeof(bn))) {
                        add_scaled_item(items, &item_count, bn, rp, cols, rows);
                    }
                    snprintf(mn, sizeof(mn), "_%s", names[n]);
                    if (resolve_img_by_stem(img_dir, mn, rp, sizeof(rp), bn, sizeof(bn))) {
                        add_scaled_item(items, &item_count, bn, rp, cols, rows);
                    }
                    snprintf(mn, sizeof(mn), "%s_", names[n]);
                    if (resolve_img_by_stem(img_dir, mn, rp, sizeof(rp), bn, sizeof(bn))) {
                        add_scaled_item(items, &item_count, bn, rp, cols, rows);
                    }
                }
                cur = pe + 2;
            }
            gc = ge + 12;
        }
    }
    free(xml);

    static const char *const extra_bases[5] = {
        "mmsunglow", "_mmsunglow", "happyending", "_happyending", "nebula1"
    };
    for (size_t i = 0; i < 5; ++i) {
        if (full_game_mode && is_fullgame_customres_override(extra_bases[i])) continue;
        char rp[SC_MAX_PATH], bn[96];
        if (resolve_img_by_stem(img_dir, extra_bases[i], rp, sizeof(rp), bn, sizeof(bn))) {
            add_scaled_item(items, &item_count, bn, rp, 1, 1);
        }
    }

    static const struct { const char *stem; int cols; int rows; } ach_ui_assets[] = {
        { "ach_mm_trophies_6x3_sheet",   6, 3 },
        { "_ach_mm_trophies_6x3_sheet",  6, 3 },
        { "ach_screen_bg",               1, 1 },
        { "ach_content_mask",            1, 1 },
        { "ach_toast_bg",                1, 1 },
        { "ach_btn_back_3state",         3, 1 },
        { "ach_btn_rewards_3state",      3, 1 },
        { "ach_btn_card_3state",         3, 1 },
        { "ach_card_trophies_6x1_sheet", 6, 1 },
        { "_ach_card_trophies_6x1_sheet",6, 1 },
        { "ach_icons_atlas_40",          8, 6 },
        { "ach_icons_atlas_locked_40",   8, 6 },
        { "ach_tile_frames_44",          6, 1 },
        { "ach_tier_pips_8",             6, 1 },
        { "ach_reward_icons_40",         6, 4 },
        { "_ach_reward_icons_40",        6, 4 },
        { "ach_reward_icons_locked_40",  6, 4 },
        { "_ach_reward_icons_locked_40", 6, 4 }
    };
    for (size_t i = 0; i < sizeof(ach_ui_assets) / sizeof(ach_ui_assets[0]); ++i) {
        if (full_game_mode && is_fullgame_customres_override(ach_ui_assets[i].stem)) continue;
        char rp[SC_MAX_PATH], bn[96];
        if (resolve_img_by_stem(img_dir, ach_ui_assets[i].stem, rp, sizeof(rp), bn, sizeof(bn))) {
            add_scaled_item(items, &item_count, bn, rp, ach_ui_assets[i].cols, ach_ui_assets[i].rows);
        }
    }

    int scaled_ok = 0;
    int scaled_fail = 0;
    for (int i = 0; i < item_count; ++i) {
        if (full_game_mode && is_fullgame_customres_override(items[i].rel_name)) continue;
        ScImage src = {0};
        if (!load_image_argb(items[i].full_path, &src) || src.w <= 0 || src.h <= 0) {
            if (logger) {
                char msg[600];
                snprintf(msg, sizeof(msg), "  [WARN] Failed to decode image for scaling: %s", items[i].rel_name);
                logger(msg);
            }
            scaled_fail++;
            sc_image_free(&src);
            continue;
        }
        int c = items[i].cols, r = items[i].rows;
        if (c == 1) {
            if (has_ci_substr(items[i].rel_name, "advdoor5")) c = 3;
            else if (has_ci_substr(items[i].rel_name, "door")) c = 4;
            else if (has_ci_substr(items[i].rel_name, "moregamesbutton")) c = 6;
            else if (has_ci_substr(items[i].rel_name, "button")) {
                if (src.w % 4 == 0 && src.w % 3 != 0) c = 4;
                else if (src.w % 3 == 0) c = 3;
            }
        }
        int nfw = py_round(((double)src.w / (double)c) * scale); if (nfw < 1) nfw = 1;
        int nfh = py_round(((double)src.h / (double)r) * scale); if (nfh < 1) nfh = 1;
        int new_w = nfw * c, new_h = nfh * r;
        if (has_ci_substr(items[i].rel_name, "nebula1")) {
            new_w = target_w;
            new_h = py_round((double)src.h * ((double)target_w / (double)src.w));
            if (new_h < target_h) new_h = target_h;
        } else if (((double)src.w / (double)src.h) > 1.35 && c == 1 && r == 1) {
            new_w = py_round((double)new_h * ((double)src.w / (double)src.h));
            if (new_w > target_w) new_w = target_w;
            if (new_w < 1) new_w = 1;
        }

        uint32_t *dst_argb = NULL;
        bool saved = false;
        if (resize_argb_bicubic(src.argb, src.w, src.h, new_w, new_h, &dst_argb)) {
            char out_path[SC_MAX_PATH];
            snprintf(out_path, sizeof(out_path), "%s/%s", custom_dir, items[i].rel_name);
            const char *dot = strrchr(items[i].rel_name, '.');
            if (dot && (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0)) {
                saved = save_jpeg_argb(out_path, new_w, new_h, dst_argb, 95);
            } else if (dot && strcasecmp(dot, ".gif") == 0) {
                saved = save_gif_from_argb(out_path, new_w, new_h, dst_argb, items[i].rel_name[0] == '_');
            } else {
                saved = save_png_argb(out_path, new_w, new_h, dst_argb);
            }
            free(dst_argb);
        }
        sc_image_free(&src);
        if (saved) {
            scaled_ok++;
        } else {
            scaled_fail++;
            if (logger) {
                char msg[256];
                snprintf(msg, sizeof(msg), "  [WARN] Failed to save scaled image: %s", items[i].rel_name);
                logger(msg);
            }
        }
    }

    if (logger) {
        char buf[192];
        snprintf(buf, sizeof(buf), "  [OK] Scaled and deployed %d menu UI asset(s) to imagescustomres/%s",
                 scaled_ok, scaled_fail > 0 ? " (with warnings)" : "");
        logger(buf);
    }
    return true;
}

/* ========================================================================= */
/* 5. Populated properties/layout.xml (Matching src/app/zc_asset_patcher.c)  */
/* ========================================================================= */

static inline int32_t rd32_le(const uint8_t *p) {
    int32_t v = 0;
    memcpy(&v, p, 4);
    return v;
}

static const uint8_t *find_pat_bytes(const uint8_t *data, size_t sz, const char *pat) {
    uint8_t bytes[128], wild[128];
    int len = 0;
    const char *p = pat;
    while (*p && len < 128) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (p[0] == '?' && p[1] == '?') { bytes[len] = 0; wild[len++] = 1; p += 2; }
        else { unsigned int v = 0; sscanf(p, "%2x", &v); bytes[len] = (uint8_t)v; wild[len++] = 0; p += 2; }
    }
    if (len == 0 || sz < (size_t)len) return NULL;
    for (size_t i = 0; i <= sz - (size_t)len; ++i) {
        int ok = 1;
        for (int j = 0; j < len; ++j) {
            if (!wild[j] && data[i + j] != bytes[j]) { ok = 0; break; }
        }
        if (ok) return data + i;
    }
    return NULL;
}

bool zc_android_generate_populated_layout_xml(const char *target_dir, const char *exe_path,
                                              int target_w, int target_h, zc_android_scaler_log_fn logger) {
    if (!target_dir) return false;
    struct {
        int adv_temple1_x, adv_temple1_y, adv_temple2_x, adv_temple2_y;
        int adv_temple3_x, adv_temple3_y, adv_temple4_x, adv_temple4_y;
        int adv_temple5_x, adv_temple5_y, adv_middle_x, adv_middle_y;
        int adv_btn_mm_x, adv_btn_mm_y, adv_btn_play_x, adv_btn_play_y;
        int gaunt_btn_back_x, gaunt_btn_back_y, gaunt_btn_play_x, gaunt_btn_play_y;
        int gaunt_btn_next_x, gaunt_btn_next_y, gaunt_btn_mm_x, gaunt_btn_mm_y;
        int gaunt_btn_surv_x, gaunt_btn_surv_y, gaunt_btn_prac_x, gaunt_btn_prac_y;
        int mg_back_x, mg_back_y;
        int mm_btn1_x, mm_btn1_y, mm_btn2_x, mm_btn2_y, mm_btn3_x, mm_btn3_y;
        int mm_btn4_x, mm_btn4_y, mm_btn5_x, mm_btn5_y;
        int mm_hat_x, mm_hat_y, mm_eyes_x, mm_eyes_y;
        int frog_body_bottom_rot_x, frog_body_bottom_rot_y, frog_body_bottom_offset_x, frog_body_bottom_offset_y;
        int frog_tongue_rot_x, frog_tongue_rot_y, frog_tongue_offset_x, frog_tongue_offset_y, frog_tongue_rest_len;
        int frog_next_ball_rot_x, frog_next_ball_rot_y, frog_next_ball_offset_x, frog_next_ball_offset_y;
        int frog_body_top_rot_x, frog_body_top_rot_y, frog_body_top_offset_x, frog_body_top_offset_y;
        int frog_eyes_rot_x, frog_eyes_rot_y, frog_eyes_offset_x, frog_eyes_offset_y;
        int frog_mouth_ball_offset_x, frog_mouth_ball_offset_y;
        int gaunt_doors[4][2];
        int help_done_x, help_done_w, help_cb_x;
    } c = {
        0, 188, 0, 112, 395, 125, 174, 1, 126, 148, 0, 72,
        0, 438, 542, 441,
        177, 444, 277, 444, 390, 444, 10, 422, 506, 413, 505, 446,
        164, 445,
        452, 64, 436, 153, 418, 236, 394, 305, 496, 315,
        188, 247, 191, 331,
        54, 54, -54, -54,
        16, 3, -16, -3, 37,
        7, 32, -7, -32,
        23, 42, -23, -42,
        29, 12, -29, -12,
        1, 25,
        { {209, 179}, {232, 129}, {249, 82}, {265, 28} },
        480, 150, 10
    };

    if (exe_path && exe_path[0]) {
        FILE *fe = fopen(exe_path, "rb");
        if (fe) {
            fseek(fe, 0, SEEK_END); long fsz = ftell(fe); fseek(fe, 0, SEEK_SET);
            if (fsz > 0 && fsz < 16 * 1024 * 1024) {
                uint8_t *buf = (uint8_t *)malloc((size_t)fsz);
                if (buf && fread(buf, 1, (size_t)fsz, fe) == (size_t)fsz) {
                    const uint8_t *p;
                    p = find_pat_bytes(buf, (size_t)fsz, "55 8B EC A1 ?? ?? ?? ?? 56 57 8B 7D 08 68 ?? ?? ?? ?? 6A ?? 8B F1 50 8B CF E8");
                    if (p) { c.adv_temple1_y = rd32_le(p + 14); c.adv_temple1_x = (int)(int8_t)p[19]; }
                    p = find_pat_bytes(buf, (size_t)fsz, "83 7B 64 03 6A ?? 6A ?? 7D");
                    if (p) { c.adv_temple2_y = (int)(int8_t)p[5]; c.adv_temple2_x = (int)(int8_t)p[7]; }
                    p = find_pat_bytes(buf, (size_t)fsz, "83 7B 64 06 6A ?? 68 ?? ?? ?? ?? 7D");
                    if (p) { c.adv_temple3_y = (int)(int8_t)p[5]; c.adv_temple3_x = rd32_le(p + 7); }
                    p = find_pat_bytes(buf, (size_t)fsz, "83 7E 64 09 0F 8C ?? ?? ?? ?? A1 ?? ?? ?? ?? 8B 7D 08 6A ?? 68 ?? ?? ?? ?? 50 8B CF E8");
                    if (p) { c.adv_temple4_y = (int)(int8_t)p[19]; c.adv_temple4_x = rd32_le(p + 21); }
                    p = find_pat_bytes(buf, (size_t)fsz, "6A 48 6A 00 51 8B CF E8");
                    if (p) { c.adv_middle_y = (int)(int8_t)p[1]; c.adv_middle_x = (int)(int8_t)p[3]; }
                    p = find_pat_bytes(buf, (size_t)fsz, "8D 87 B6 01 00 00 50 53 FF 52 34");
                    if (p) { c.adv_btn_mm_y = rd32_le(p + 2); c.adv_btn_play_y = rd32_le(p + 26); c.adv_btn_play_x = rd32_le(p + 33); }
                    p = find_pat_bytes(buf, (size_t)fsz, "8B 4E 60 8B 41 14 8B 11 50 8B 41 10 50 8D 83");
                    if (p) {
                        c.gaunt_btn_back_y = rd32_le(p + 15); c.gaunt_btn_back_x = rd32_le(p + 22);
                        c.gaunt_btn_play_y = rd32_le(p + 45); c.gaunt_btn_play_x = rd32_le(p + 52);
                        c.gaunt_btn_next_y = rd32_le(p + 75); c.gaunt_btn_next_x = rd32_le(p + 82);
                        c.gaunt_btn_mm_y   = rd32_le(p + 105); c.gaunt_btn_mm_x  = (int)(int8_t)p[112];
                        c.gaunt_btn_surv_y = rd32_le(p + 132); c.gaunt_btn_surv_x = rd32_le(p + 139);
                        c.gaunt_btn_prac_y = rd32_le(p + 162); c.gaunt_btn_prac_x = rd32_le(p + 169);
                    }
                    p = find_pat_bytes(buf, (size_t)fsz, "89 86 90 00 00 00 33 C0 8D 7D 8C C7 85 6C FF FF FF ?? ?? ?? ?? C7 85 70 FF FF FF ?? ?? ?? ?? C7 85 74 FF FF FF ?? ?? ?? ?? C7 85 78 FF FF FF ?? ?? ?? ?? C7 85 7C FF FF FF ?? ?? ?? ?? C7 45 80 ?? ?? ?? ?? C7 45 84 ?? ?? ?? ?? C7 45 88 ?? ?? ?? ??");
                    if (p) {
                        static const int gd_offs[4][2] = { {17, 27}, {37, 47}, {57, 64}, {71, 78} };
                        for (int i = 0; i < 4; ++i) {
                            c.gaunt_doors[i][0] = rd32_le(p + gd_offs[i][0]);
                            c.gaunt_doors[i][1] = rd32_le(p + gd_offs[i][1]);
                        }
                    }
                    p = find_pat_bytes(buf, (size_t)fsz, "8B 4E 74 8B 41 14 8B 11 50 2B F8 68 ?? ?? ?? ?? 83 C7 ?? 57 81 C3 ?? ?? ?? ?? 53 FF 52 34");
                    if (p) {
                        c.help_done_w = rd32_le(p + 12);
                        c.help_done_x = 640 + rd32_le(p + 22);
                    }
                    p = find_pat_bytes(buf, (size_t)fsz, "8B 4E 60 68 DC 00 00 00 03 D8 03 FA 83 C0 ??");
                    if (p) {
                        c.help_cb_x = (int)(int8_t)p[14];
                    }
                    p = find_pat_bytes(buf, (size_t)fsz, "81 C7 BD 01 00 00 57 81 C3 A4 00 00 00 53");
                    if (p) { c.mg_back_y = rd32_le(p + 2); c.mg_back_x = rd32_le(p + 9); }
                    p = find_pat_bytes(buf, (size_t)fsz, "6A 40 68 C4 01 00 00");
                    if (p) { c.mm_btn1_y = p[1]; c.mm_btn1_x = rd32_le(p + 3); }
                    p = find_pat_bytes(buf, (size_t)fsz, "68 99 00 00 00 68 B4 01 00 00");
                    if (p) { c.mm_btn2_y = rd32_le(p + 1); c.mm_btn2_x = rd32_le(p + 6); }
                    p = find_pat_bytes(buf, (size_t)fsz, "68 EC 00 00 00 68 A2 01 00 00");
                    if (p) { c.mm_btn3_y = rd32_le(p + 1); c.mm_btn3_x = rd32_le(p + 6); }
                    p = find_pat_bytes(buf, (size_t)fsz, "68 31 01 00 00 68 8A 01 00 00");
                    if (p) { c.mm_btn4_y = rd32_le(p + 1); c.mm_btn4_x = rd32_le(p + 6); }
                    p = find_pat_bytes(buf, (size_t)fsz, "68 3B 01 00 00 68 F0 01 00 00");
                    if (p) { c.mm_btn5_y = rd32_le(p + 1); c.mm_btn5_x = rd32_le(p + 6); }
                    p = find_pat_bytes(buf, (size_t)fsz, "F7 00 00 00 68 BC 00 00 00 51 8B CE");
                    if (p) { c.mm_hat_y = rd32_le(p); c.mm_hat_x = rd32_le(p + 5); }
                    p = find_pat_bytes(buf, (size_t)fsz, "BF 00 00 00 B9 4B");
                    if (p) { c.mm_eyes_x = rd32_le(p); c.mm_eyes_y = rd32_le(p + 5); }
                    p = find_pat_bytes(buf, (size_t)fsz, "55 8B EC 83 EC 18 53 56 57 6A 00 8B F1");
                    if (p && (size_t)((p - buf) + 0x200) <= (size_t)fsz) {
                        if (p[0x1C] == 0x6A && p[0x1E] == 0x6A && p[0x29] == 0x83 && p[0x2A] == 0xEB && p[0x30] == 0x83 && p[0x31] == 0xEF) {
                            int brx = (int)(int8_t)p[0x1F], bry = (int)(int8_t)p[0x1D];
                            int box = -(int)(int8_t)p[0x32], boy = -(int)(int8_t)p[0x2B];
                            c.frog_body_bottom_rot_x = brx; c.frog_body_bottom_rot_y = bry;
                            c.frog_body_bottom_offset_x = box; c.frog_body_bottom_offset_y = boy;
                            if (p[0x8D] == 0xB8 && p[0x9E] == 0xB8 && p[0xAE] == 0xBA && p[0xB6] == 0x6A && p[0xC1] == 0x8D && p[0xC2] == 0x47) {
                                int ta = rd32_le(p + 0x8E), tr = rd32_le(p + 0x9F), td = rd32_le(p + 0xAF);
                                c.frog_tongue_offset_y = boy + ta; c.frog_tongue_rest_len = tr;
                                c.frog_tongue_rot_y = td - ta; c.frog_tongue_rot_x = (int)(int8_t)p[0xB7];
                                c.frog_tongue_offset_x = box + (int)(int8_t)p[0xC3];
                            }
                            if (p[0x128] == 0x6A && p[0x12A] == 0x6A && p[0x132] == 0x8D && p[0x133] == 0x43 && p[0x13C] == 0x8D && p[0x13D] == 0x57) {
                                c.frog_next_ball_rot_y = (int)(int8_t)p[0x129]; c.frog_next_ball_rot_x = (int)(int8_t)p[0x12B];
                                c.frog_next_ball_offset_y = boy + (int)(int8_t)p[0x134]; c.frog_next_ball_offset_x = box + (int)(int8_t)p[0x13E];
                            }
                            if (p[0x16A] == 0x6A && p[0x16C] == 0x6A && p[0x174] == 0x8D && p[0x175] == 0x43 && p[0x178] == 0x8D && p[0x179] == 0x4F) {
                                c.frog_body_top_rot_y = (int)(int8_t)p[0x16B]; c.frog_body_top_rot_x = (int)(int8_t)p[0x16D];
                                c.frog_body_top_offset_y = boy + (int)(int8_t)p[0x176]; c.frog_body_top_offset_x = box + (int)(int8_t)p[0x17A];
                            }
                            if (p[0x1EA] == 0x6A && p[0x1EC] == 0x6A && p[0x1F1] == 0x83 && p[0x1F2] == 0xC3 && p[0x1FB] == 0x83 && p[0x1FC] == 0xC7) {
                                c.frog_eyes_rot_y = (int)(int8_t)p[0x1EB]; c.frog_eyes_rot_x = (int)(int8_t)p[0x1ED];
                                c.frog_eyes_offset_y = boy + (int)(int8_t)p[0x1F3]; c.frog_eyes_offset_x = box + (int)(int8_t)p[0x1FD];
                            }
                        }
                    }
                    p = find_pat_bytes(buf, (size_t)fsz, "55 8B EC 83 EC 10 56 8B F1 8B 56 2C 85 D2");
                    if (p && (size_t)((p - buf) + 0x35) <= (size_t)fsz) {
                        if (p[0x20] == 0x8D && p[0x21] == 0x41) c.frog_mouth_ball_offset_y = (int)(int8_t)p[0x22];
                        if (p[0x31] == 0x40) c.frog_mouth_ball_offset_x = 1;
                        else if (p[0x31] == 0x48) c.frog_mouth_ball_offset_x = -1;
                        else if (p[0x31] == 0x90) c.frog_mouth_ball_offset_x = 0;
                    }
                }
                free(buf);
            }
            fclose(fe);
        }
    }

    static const struct { int id, dx, dy, fx, fy; } adv_doors[13] = {
        {0, 226, 300, 256, 361}, {1, 296, 270, 327, 364}, {2, 366, 300, 398, 360},
        {3,   0, 164,  56, 218}, {4,  69, 159, 116, 201}, {5, 120, 155, 167, 188},
        {6, 452, 154, 462, 188}, {7, 509, 154, 521, 192}, {8, 568, 154, 584, 196},
        {9, 220,  35, 248,  86}, {10,291,  35, 324,  86}, {11,369,  35, 408,  85},
        {12,291, 176, 323, 201}
    };
    static const struct { int id, x, y; } gaunt_doors[4] = {
        {0, 209, 179}, {1, 232, 129}, {2, 249, 82}, {3, 265, 28}
    };

    char prop_dir[SC_MAX_PATH], dst_layout[SC_MAX_PATH];
    snprintf(prop_dir, sizeof(prop_dir), "%s/properties", target_dir);
    ensure_dir_recursive(prop_dir);
    snprintf(dst_layout, sizeof(dst_layout), "%s/layout.xml", prop_dir);
    FILE *fo = fopen(dst_layout, "wb");
    if (!fo) return false;

    double sw = (double)target_w / 640.0, sh = (double)target_h / 480.0;
    double scale = sw < sh ? sw : sh;
#define ZC_SC(v) ((int)((double)(v) * scale + ((v) >= 0 ? 0.5 : -0.5)))
    int dx = (target_w - 640) / 2, dy = (target_h - 480) / 2, scx = target_w / 2;
    int st_y = 150 + dy, comp_cy = 250 + dy;
    int frog_bx = scx - (int)(170.0 * sw + 0.5), frog_cx = scx + (int)(180.0 * sw + 0.5);
    int help_bot = target_h - 48; if (help_bot < 0) help_bot = 0;

    fprintf(fo, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<Layout>\r\n");
    fprintf(fo, "    <AdventureTemples>\r\n"
                "        <AdvBack x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Temple1 x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Temple2 x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Temple2V x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Temple3 x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Temple3V x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Temple4 x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Temple5 x=\"%d\" y=\"%d\" />\r\n"
                "        <Middle x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "    </AdventureTemples>\r\n\r\n",
            ZC_SC(0), ZC_SC(0), ZC_SC(c.adv_temple1_x), ZC_SC(c.adv_temple1_y),
            ZC_SC(c.adv_temple2_x), ZC_SC(c.adv_temple2_y), ZC_SC(c.adv_temple2_x), ZC_SC(c.adv_temple2_y),
            ZC_SC(c.adv_temple3_x), ZC_SC(c.adv_temple3_y), ZC_SC(c.adv_temple3_x), ZC_SC(c.adv_temple3_y),
            ZC_SC(c.adv_temple4_x), ZC_SC(c.adv_temple4_y), ZC_SC(c.adv_temple5_x), ZC_SC(c.adv_temple5_y),
            ZC_SC(c.adv_middle_x), ZC_SC(c.adv_middle_y));

    fprintf(fo, "    <AdventureDoors>\r\n");
    for (int i = 0; i < 13; ++i) {
        fprintf(fo, "        <Door id=\"%d\" doorX=\"%d\" doorY=\"%d\" frogX=\"%d\" frogY=\"%d\" />\r\n",
                adv_doors[i].id, ZC_SC(adv_doors[i].dx), ZC_SC(adv_doors[i].dy),
                ZC_SC(adv_doors[i].fx), ZC_SC(adv_doors[i].fy));
    }
    fprintf(fo, "    </AdventureDoors>\r\n\r\n");

    fprintf(fo, "    <AdventureButtons>\r\n"
                "        <MainMenu x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Play x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "    </AdventureButtons>\r\n\r\n",
            ZC_SC(c.adv_btn_mm_x), ZC_SC(c.adv_btn_mm_y), ZC_SC(c.adv_btn_play_x), ZC_SC(c.adv_btn_play_y));

    fprintf(fo, "    <AdventureLabels>\r\n"
                "        <AdventureTitle x=\"%d\" y=\"%d\" />\r\n"
                "        <HighscoreTitle x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <BottomBox x=\"%d\" y=\"%d\" />\r\n"
                "        <StageNum x=\"%d\" y=\"%d\" />\r\n"
                "        <StageText y=\"%d\" centerX=\"%d\" />\r\n"
                "        <Subtitle y=\"%d\" centerX=\"%d\" />\r\n"
                "        <HighscoreScores x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <HighscoreDate x=\"%d\" />\r\n"
                "        <HighscoreNames x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <HighscoreRow spacing=\"%d\" />\r\n"
                "        <InfoBox x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" lineSpacing=\"%d\" />\r\n"
                "        <Stage13Badge x=\"%d\" y=\"%d\" />\r\n"
                "        <Stage13Num x=\"%d\" y=\"%d\" />\r\n"
                "        <Stage13Title y=\"%d\" centerX=\"%d\" />\r\n"
                "        <Stage13Subtitle y=\"%d\" centerX=\"%d\" />\r\n"
                "    </AdventureLabels>\r\n\r\n",
            ZC_SC(0), ZC_SC(0), ZC_SC(456), ZC_SC(0), ZC_SC(289), ZC_SC(382),
            ZC_SC(344), ZC_SC(396), ZC_SC(422), ZC_SC(326), ZC_SC(456), ZC_SC(326),
            ZC_SC(575), ZC_SC(70), ZC_SC(567), ZC_SC(470), ZC_SC(70), ZC_SC(18),
            ZC_SC(20), ZC_SC(60), ZC_SC(150), ZC_SC(100), ZC_SC(14),
            ZC_SC(289), ZC_SC(382), ZC_SC(344), ZC_SC(396), ZC_SC(422), ZC_SC(326), ZC_SC(456), ZC_SC(326));

    fprintf(fo, "    <GauntletDoors>\r\n");
    for (int i = 0; i < 4; ++i) {
        fprintf(fo, "        <Door id=\"%d\" x=\"%d\" y=\"%d\" />\r\n",
                i, ZC_SC(c.gaunt_doors[i][0]), ZC_SC(c.gaunt_doors[i][1]));
    }
    fprintf(fo, "    </GauntletDoors>\r\n\r\n");

    fprintf(fo, "    <GauntletButtons>\r\n"
                "        <Back x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Play x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Next x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <MainMenu x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Survival x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Practice x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <SkinSwitcher x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n"
                "    </GauntletButtons>\r\n\r\n",
            ZC_SC(c.gaunt_btn_back_x), ZC_SC(c.gaunt_btn_back_y), ZC_SC(c.gaunt_btn_play_x), ZC_SC(c.gaunt_btn_play_y),
            ZC_SC(c.gaunt_btn_next_x), ZC_SC(c.gaunt_btn_next_y), ZC_SC(c.gaunt_btn_mm_x), ZC_SC(c.gaunt_btn_mm_y),
            ZC_SC(c.gaunt_btn_surv_x), ZC_SC(c.gaunt_btn_surv_y), ZC_SC(c.gaunt_btn_prac_x), ZC_SC(c.gaunt_btn_prac_y),
            ZC_SC(c.gaunt_btn_mm_x), ZC_SC(c.gaunt_btn_mm_y - 30), ZC_SC(141), ZC_SC(24));

    fprintf(fo, "    <GauntletLabels>\r\n"
                "        <GauntletTitle x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <DoorFrame x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" />\r\n"
                "        <HighscoreTitle x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <DoorName x=\"%d\" y=\"%d\" />\r\n"
                "        <PracticeText x=\"%d\" y=\"%d\" />\r\n"
                "        <CustomMapTag x=\"%d\" y=\"%d\" />\r\n"
                "        <Gem x=\"%d\" y=\"%d\" />\r\n"
                "        <HighscoreScores x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <HighscoreNames x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <HighscoreRow spacing=\"%d\" />\r\n"
                "        <HighscoreClip w=\"%d\" />\r\n"
                "        <InfoBox x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" lineSpacing=\"%d\" />\r\n"
                "    </GauntletLabels>\r\n\r\n",
            ZC_SC(0), ZC_SC(0), ZC_SC(170), ZC_SC(220), ZC_SC(320), ZC_SC(240),
            ZC_SC(434), ZC_SC(0), ZC_SC(170), ZC_SC(427), ZC_SC(150), ZC_SC(260),
            ZC_SC(190), ZC_SC(260), ZC_SC(560), ZC_SC(220), ZC_SC(575), ZC_SC(70),
            ZC_SC(445), ZC_SC(70), ZC_SC(18), ZC_SC(567),
            ZC_SC(20), ZC_SC(60), ZC_SC(150), ZC_SC(100), ZC_SC(14));

    fprintf(fo, "    <MainMenu>\r\n"
                "        <MMSky visible=\"true\" />\r\n"
                "        <AdventureBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <GauntletBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <OptionsBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <MoreGamesBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <QuitBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <TrophiesBtn x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n"
                "        <WelcomeText y=\"%d\" visible=\"true\" />\r\n"
                "        <UserSwitchText y=\"%d\" visible=\"true\" />\r\n"
                "        <FrogEyes x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Hat x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <Sun x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <MMSun x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "        <EyeRay1 x=\"%d\" y=\"%d\" />\r\n"
                "        <EyeRay2 x=\"%d\" y=\"%d\" />\r\n"
                "        <EyeIdle1 x=\"%d\" y=\"%d\" />\r\n"
                "        <EyeIdle2 x=\"%d\" y=\"%d\" />\r\n"
                "    </MainMenu>\r\n\r\n",
            ZC_SC(c.mm_btn1_x), ZC_SC(c.mm_btn1_y), ZC_SC(c.mm_btn2_x), ZC_SC(c.mm_btn2_y),
            ZC_SC(c.mm_btn3_x), ZC_SC(c.mm_btn3_y), ZC_SC(c.mm_btn4_x), ZC_SC(c.mm_btn4_y),
            ZC_SC(c.mm_btn5_x), ZC_SC(c.mm_btn5_y), ZC_SC(8), ZC_SC(288), ZC_SC(128), ZC_SC(192), ZC_SC(2), ZC_SC(43),
            ZC_SC(c.mm_eyes_x), ZC_SC(c.mm_eyes_y), ZC_SC(c.mm_hat_x), ZC_SC(c.mm_hat_y),
            ZC_SC(-135), ZC_SC(-140), ZC_SC(0), ZC_SC(0),
            ZC_SC(29), ZC_SC(25), ZC_SC(87), ZC_SC(16), ZC_SC(219), ZC_SC(368), ZC_SC(276), ZC_SC(355));

    fprintf(fo, "    <MoreGames>\r\n"
                "        <Thumb0 x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n"
                "        <Thumb1 x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n"
                "        <Thumb2 x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n"
                "        <Thumb3 x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" visible=\"true\" />\r\n"
                "        <BackBtn x=\"%d\" y=\"%d\" visible=\"true\" />\r\n"
                "    </MoreGames>\r\n\r\n",
            ZC_SC(58), ZC_SC(107), ZC_SC(250), ZC_SC(150),
            ZC_SC(330), ZC_SC(107), ZC_SC(250), ZC_SC(150),
            ZC_SC(58), ZC_SC(277), ZC_SC(250), ZC_SC(150),
            ZC_SC(330), ZC_SC(277), ZC_SC(250), ZC_SC(150),
            ZC_SC(c.mg_back_x), ZC_SC(c.mg_back_y));

    fprintf(fo, "    <LoadingScreen>\r\n"
                "        <LoadingBar x=\"%d\" y=\"%d\" />\r\n"
                "        <ClickToPlay y=\"%d\" />\r\n"
                "    </LoadingScreen>\r\n\r\n",
            ZC_SC(128), ZC_SC(349), ZC_SC(430));

    fprintf(fo, "    <InGameHUD>\r\n"
                "        <LevelBanner offsetX=\"%d\" offsetY=\"%d\" />\r\n"
                "        <LivesBanner centerX=\"%d\" centerY=\"%d\" />\r\n"
                "        <Menubar livesX=\"%d\" stageCX=\"%d\" scoreRX=\"%d\" zumaX=\"%d\" menuX=\"%d\" />\r\n"
                "        <LivesPos x=\"%d\" y=\"%d\" spacing=\"%d\" />\r\n"
                "        <StageName centerX=\"%d\" y=\"%d\" font=\"Cancun12\" color=\"#FFF000\" />\r\n"
                "        <ScoreText rightX=\"%d\" y=\"%d\" font=\"Cancun12\" color=\"#FFF000\" />\r\n"
                "        <ProgressBar x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" />\r\n"
                "        <MenuBtn x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" />\r\n"
                "        <MenubarMargins top=\"50\" bottom=\"100\" left=\"200\" right=\"150\" />\r\n"
                "    </InGameHUD>\r\n\r\n",
            ZC_SC(40), ZC_SC(40), ZC_SC(320), ZC_SC(240),
            ZC_SC(28), ZC_SC(200), ZC_SC(360), ZC_SC(409), ZC_SC(540),
            ZC_SC(28), ZC_SC(6), ZC_SC(26), ZC_SC(200), ZC_SC(8),
            ZC_SC(360), ZC_SC(8), ZC_SC(409), ZC_SC(2), ZC_SC(178), ZC_SC(24),
            ZC_SC(540), ZC_SC(4), ZC_SC(67), ZC_SC(27));

    fprintf(fo, "    <StageComplete>\r\n"
                "        <StageText x=\"%d\" y=\"%d\" align=\"top-center\" />\r\n"
                "        <CompleteText x=\"%d\" y=\"%d\" align=\"center\" />\r\n"
                "        <FrogWriting y=\"%d\" align=\"top-center\" />\r\n"
                "        <FrogWaypoints bx=\"%d\" cx=\"%d\" dx=\"%d\" y=\"%d\" align=\"center\" />\r\n"
                "        <FrogTarget x=\"%d\" y=\"%d\" align=\"center\" />\r\n"
                "    </StageComplete>\r\n\r\n",
            scx, st_y, scx, comp_cy, comp_cy, frog_bx, frog_cx, scx, comp_cy, scx, 200 + dy);

    fprintf(fo, "    <TempleCleared>\r\n"
                "        <ContinueBtn x=\"%d\" y=\"%d\" align=\"center\" />\r\n"
                "        <Title x=\"%d\" y=\"120\" align=\"center\" />\r\n"
                "        <TikiHead x=\"%d\" y=\"%d\" align=\"center\" />\r\n"
                "        <DialogText x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" align=\"center\" />\r\n"
                "        <FrogMedallion x=\"%d\" y=\"%d\" align=\"center\" />\r\n"
                "        <FrogReply x=\"%d\" y=\"%d\" align=\"center\" />\r\n"
                "    </TempleCleared>\r\n\r\n",
            410 + dx, 450 + dy, scx, 50 + dx, 160 + dy,
            220 + dx, 180 + dy, ZC_SC(380), ZC_SC(150), 120 + dx, 290 + dy, 220 + dx, 350 + dy);

    fprintf(fo, "    <CreditsScreen>\r\n"
                "        <WhateverBtn offsetX=\"130\" />\r\n"
                "        <CreditsText centerX=\"%d\" />\r\n"
                "        <ScrollStart y=\"%d\" />\r\n"
                "    </CreditsScreen>\r\n\r\n", scx, target_h + 20);

    fprintf(fo, "    <HelpScreen>\r\n"
                "        <HelpBack x=\"%d\" y=\"%d\" />\r\n"
                "        <Skull x=\"%d\" y=\"%d\" />\r\n"
                "        <Coin x=\"%d\" y=\"%d\" />\r\n"
                "        <Frog x=\"%d\" y=\"%d\" />\r\n"
                "        <TopText1 x=\"%d\" y=\"%d\" />\r\n"
                "        <TopText2 x=\"%d\" y=\"%d\" />\r\n"
                "        <SwapClick x=\"%d\" y=\"%d\" />\r\n"
                "        <SwapMouse x=\"%d\" y=\"%d\" />\r\n"
                "        <BallTarget x=\"%d\" y=\"%d\" />\r\n"
                "        <DontShowCheckbox x=\"%d\" y=\"%d\" />\r\n"
                "        <DoneBtn x=\"%d\" y=\"%d\" w=\"%d\" h=\"48\" />\r\n"
                "        <DevTemple5 x=\"%d\" y=\"%d\" />\r\n"
                "        <DevMouseM x=\"%d\" y=\"%d\" />\r\n"
                "    </HelpScreen>\r\n\r\n",
            ZC_SC(11), ZC_SC(51), ZC_SC(65), ZC_SC(20), ZC_SC(282), ZC_SC(45), ZC_SC(500), ZC_SC(65),
            ZC_SC(30), ZC_SC(40), ZC_SC(8), ZC_SC(40), ZC_SC(560), ZC_SC(55), ZC_SC(580), ZC_SC(60),
            ZC_SC(240), ZC_SC(160), ZC_SC(c.help_cb_x), help_bot, ZC_SC(c.help_done_x), help_bot, ZC_SC(c.help_done_w),
            ZC_SC(225), ZC_SC(114), ZC_SC(465), ZC_SC(145));

    fprintf(fo, "    <Dialogs>\r\n"
                "        <Dialog minTop=\"%d\" align=\"center\" />\r\n"
                "        <DevDialog width=\"%d\" minTop=\"%d\" align=\"center\" />\r\n"
                "    </Dialogs>\r\n\r\n", ZC_SC(10), ZC_SC(380), ZC_SC(10));

    fprintf(fo, "    <DevHelpScreen>\r\n"
                "        <HeaderTitle x=\"%d\" y=\"%d\" />\r\n"
                "        <HeaderSubtitle x=\"%d\" y=\"%d\" />\r\n"
                "        <Columns col1X=\"%d\" col2X=\"%d\" />\r\n"
                "        <AdvHeader y=\"%d\" />\r\n"
                "        <Temple5Preview x=\"%d\" y=\"%d\" />\r\n"
                "        <AdvBullets x=\"%d\" y=\"%d\" spacing=\"%d\" />\r\n"
                "        <GauntHeader y=\"%d\" />\r\n"
                "        <GauntBullets x=\"%d\" y=\"%d\" spacing=\"%d\" />\r\n"
                "        <CheatHeader y=\"%d\" />\r\n"
                "        <CheatBullets x=\"%d\" y=\"%d\" spacing=\"%d\" />\r\n"
                "        <DemoBalls x=\"%d\" y=\"%d\" spacing=\"32\" />\r\n"
                "        <DemoMouse x=\"%d\" y=\"%d\" />\r\n"
                "        <DemoClick x=\"%d\" y=\"%d\" />\r\n"
                "        <DemoClear x=\"%d\" y=\"%d\" />\r\n"
                "        <DevDialog width=\"%d\" minTop=\"%d\" />\r\n"
                "    </DevHelpScreen>\r\n\r\n",
            ZC_SC(320), ZC_SC(28), ZC_SC(320), ZC_SC(78), ZC_SC(162), ZC_SC(478), ZC_SC(108),
            ZC_SC(67), ZC_SC(114), ZC_SC(30), ZC_SC(206), ZC_SC(18), ZC_SC(108),
            ZC_SC(343), ZC_SC(132), ZC_SC(21), ZC_SC(282), ZC_SC(30), ZC_SC(304), ZC_SC(18),
            ZC_SC(478), ZC_SC(295), ZC_SC(508), ZC_SC(350), ZC_SC(458), ZC_SC(362), ZC_SC(478), ZC_SC(303),
            ZC_SC(380), ZC_SC(10));

    fprintf(fo, "    <FrogShooter>\r\n"
                "        <Eyes offsetX=\"%d\" offsetY=\"%d\" rotCenterX=\"%d\" rotCenterY=\"%d\" />\r\n"
                "        <Tongue offsetX=\"%d\" offsetY=\"%d\" rotCenterX=\"%d\" rotCenterY=\"%d\" restLen=\"%d\" />\r\n"
                "        <NextBall offsetX=\"%d\" offsetY=\"%d\" rotCenterX=\"%d\" rotCenterY=\"%d\" />\r\n"
                "        <MouthBall offsetX=\"%d\" offsetY=\"%d\" />\r\n"
                "        <BodyBottom offsetX=\"%d\" offsetY=\"%d\" rotCenterX=\"%d\" rotCenterY=\"%d\" />\r\n"
                "        <BodyTop offsetX=\"%d\" offsetY=\"%d\" rotCenterX=\"%d\" rotCenterY=\"%d\" />\r\n"
                "    </FrogShooter>\r\n\r\n"
                "    <AchievementsScreen space=\"640x480\">\r\n"
                "        <BackButton x=\"8\" y=\"2\" w=\"93\" h=\"33\" visible=\"true\" />\r\n"
                "        <RewardsButton x=\"539\" y=\"2\" w=\"93\" h=\"33\" visible=\"true\" />\r\n"
                "        <ProgressBar x=\"46\" y=\"64\" w=\"548\" h=\"22\" visible=\"true\" />\r\n"
                "        <ContentMask enabled=\"true\" />\r\n"
                "        <Viewport x=\"15\" y=\"86\" w=\"609\" h=\"376\" />\r\n"
                "        <Scrollbar x=\"604\" y=\"92\" w=\"8\" h=\"346\" visible=\"true\" />\r\n"
                "        <Grid x=\"30\" w=\"562\" columns=\"2\" colGap=\"18\" topPad=\"16\" bottomPad=\"16\" rowGap=\"16\" itemH=\"56\" iconSize=\"40\" frameSize=\"44\" pipSize=\"8\" pipGap=\"2\" pipOffsetY=\"4\" textOffsetX=\"52\" titleScale=\"0.94\" descScale=\"0.92\" badgeScale=\"0.85\" titleDy=\"-1\" desc1Dy=\"16\" desc2Dy=\"29\" badgeDy=\"44\" dividerDy=\"8\" />\r\n"
                "        <Toast w=\"210\" h=\"36\" marginX=\"10\" topY=\"34\" bottomY=\"434\" adaptiveMode=\"quadrant\" lockOnSpawn=\"true\" idleAlpha=\"0.45\" hoverAlpha=\"1.0\" closeBtn=\"true\" pauseOnHover=\"true\" durationMs=\"4000\" visible=\"true\" />\r\n"
                "    </AchievementsScreen>\r\n\r\n"
                "    <RewardsScreen space=\"640x480\">\r\n"
                "        <BackButton x=\"8\" y=\"2\" w=\"93\" h=\"33\" visible=\"true\" />\r\n"
                "        <CardButton x=\"539\" y=\"2\" w=\"93\" h=\"33\" visible=\"true\" />\r\n"
                "        <ProgressBar x=\"46\" y=\"64\" w=\"548\" h=\"22\" visible=\"true\" />\r\n"
                "        <ContentMask enabled=\"true\" />\r\n"
                "        <Viewport x=\"15\" y=\"86\" w=\"609\" h=\"376\" />\r\n"
                "        <Scrollbar x=\"604\" y=\"92\" w=\"8\" h=\"346\" visible=\"true\" />\r\n"
                "        <Grid x=\"30\" w=\"562\" columns=\"2\" colGap=\"18\" topPad=\"16\" bottomPad=\"16\" rowGap=\"14\" itemH=\"62\" iconSize=\"40\" frameSize=\"44\" textOffsetX=\"52\" />\r\n"
                "    </RewardsScreen>\r\n"
                "</Layout>\r\n",
            c.frog_eyes_offset_x, c.frog_eyes_offset_y, c.frog_eyes_rot_x, c.frog_eyes_rot_y,
            c.frog_tongue_offset_x, c.frog_tongue_offset_y, c.frog_tongue_rot_x, c.frog_tongue_rot_y, c.frog_tongue_rest_len,
            c.frog_next_ball_offset_x, c.frog_next_ball_offset_y, c.frog_next_ball_rot_x, c.frog_next_ball_rot_y,
            c.frog_mouth_ball_offset_x, c.frog_mouth_ball_offset_y,
            c.frog_body_bottom_offset_x, c.frog_body_bottom_offset_y, c.frog_body_bottom_rot_x, c.frog_body_bottom_rot_y,
            c.frog_body_top_offset_x, c.frog_body_top_offset_y, c.frog_body_top_rot_x, c.frog_body_top_rot_y);
#undef ZC_SC
    fclose(fo);
    if (logger) {
        char buf[192];
        snprintf(buf, sizeof(buf), "  [OK] Generated populated properties/layout.xml for %dx%d", target_w, target_h);
        logger(buf);
    }
    return true;
}

static bool save_gray_gif(const char *path, int w, int h, const uint8_t *gray) {
    uint8_t gpal[256 * 3];
    for (int i = 0; i < 256; ++i) { gpal[i*3] = (uint8_t)i; gpal[i*3+1] = (uint8_t)i; gpal[i*3+2] = (uint8_t)i; }
    return write_gif_indexed(path, w, h, gray, gpal, 256, -1);
}

bool zc_android_generate_procedural_retail_assets(const char *target_dir, const bool *comp_checked, zc_android_scaler_log_fn logger) {
    if (!target_dir) return false;
    char img_dir[SC_MAX_PATH], src_p[SC_MAX_PATH], dst_p[SC_MAX_PATH], dst_m[SC_MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s/images", target_dir);

    /* A3: tut_mouse_m.jpg */
    if (!comp_checked || comp_checked[51]) {
        RawBuf tr = {0};
        if (resolve_ci_file(img_dir, "tut_mouse_r.jpg", src_p, sizeof(src_p)) &&
            load_raw_rgb24(src_p, &tr) && tr.w >= 40 && tr.h >= 29) {
            uint8_t *out_tm = (uint8_t *)malloc((size_t)tr.w * (size_t)tr.h * 3u);
            if (out_tm) {
                if (zc_proc_generate_tut_mouse_m(tr.data, tr.w, tr.h, out_tm)) {
                    snprintf(dst_p, sizeof(dst_p), "%s/tut_mouse_m.jpg", img_dir);
                    if (save_jpeg_rgb(dst_p, tr.w, tr.h, out_tm, 95) && logger) {
                        logger("  [OK] Procedurally synthesized images/tut_mouse_m.jpg");
                    }
                }
                free(out_tm);
            }
        }
        free(tr.data);
    }

    /* A2: helpfront_dev.jpg, _helpfront_dev.gif, helpback_dev.jpg */
    if (!comp_checked || comp_checked[49] || comp_checked[50]) {
        char p_hf[SC_MAX_PATH], p_hfa[SC_MAX_PATH], p_hb[SC_MAX_PATH];
        RawBuf hf = {0}, hfa = {0}, hb = {0};
        if (resolve_ci_file(img_dir, "helpfront.jpg", p_hf, sizeof(p_hf)) &&
            resolve_ci_file(img_dir, "_helpfront.gif", p_hfa, sizeof(p_hfa)) &&
            resolve_ci_file(img_dir, "helpback.jpg", p_hb, sizeof(p_hb)) &&
            load_raw_rgb24(p_hf, &hf) && hf.w == 640 && hf.h == 480 &&
            load_raw_mask8(p_hfa, &hfa) && hfa.w == 640 && hfa.h == 480 &&
            load_raw_rgb24(p_hb, &hb) && hb.w == 618 && hb.h == 363) {
            uint8_t *out_hf = (uint8_t *)malloc(640u * 480u * 3u);
            uint8_t *out_hfa = (uint8_t *)malloc(640u * 480u);
            uint8_t *out_hb = (uint8_t *)malloc(618u * 363u * 3u);
            if (out_hf && out_hfa && out_hb &&
                zc_proc_generate_help_dev(hf.data, hfa.data, hb.data, out_hf, out_hfa, out_hb)) {
                if (!comp_checked || comp_checked[50]) {
                    snprintf(dst_p, sizeof(dst_p), "%s/helpfront_dev.jpg", img_dir);
                    snprintf(dst_m, sizeof(dst_m), "%s/_helpfront_dev.gif", img_dir);
                    save_jpeg_rgb(dst_p, 640, 480, out_hf, 95);
                    save_gray_gif(dst_m, 640, 480, out_hfa);
                    if (logger) logger("  [OK] Procedurally synthesized helpfront_dev.jpg & _helpfront_dev.gif");
                }
                if (!comp_checked || comp_checked[49]) {
                    snprintf(dst_p, sizeof(dst_p), "%s/helpback_dev.jpg", img_dir);
                    save_jpeg_rgb(dst_p, 618, 363, out_hb, 95);
                    if (logger) logger("  [OK] Procedurally synthesized images/helpback_dev.jpg");
                }
            }
            free(out_hf); free(out_hfa); free(out_hb);
        }
        free(hf.data); free(hfa.data); free(hb.data);
    }

    /* B: advtemple5.jpg, _advtemple5.gif, advdoor5.jpg */
    bool need_t5 = (!comp_checked || comp_checked[46]);
    bool need_d5 = (!comp_checked || comp_checked[45]);
    if (need_t5 || need_d5) {
        static const char *const rgb_names[11] = {
            "advtemple4.jpg", "advtemple1.jpg", "advtemple2.jpg", "advtemple3.jpg",
            "advmiddle.jpg",
            "advdoor4A.jpg", "advdoor4B.jpg", "advdoor4C.jpg",
            "advdoor1A.jpg", "advdoor1B.jpg", "advdoor1C.jpg"
        };
        static const char *const a_names[4] = {
            "_advtemple4.gif", "_advtemple1.gif", "_advtemple2.gif", "_advtemple3.gif"
        };
        RawBuf r_bufs[11] = {{0}}, a_bufs[4] = {{0}};
        bool ok_r = true, ok_a = true;
        for (int i = 0; i < 11; ++i) {
            if (!resolve_ci_file(img_dir, rgb_names[i], src_p, sizeof(src_p)) ||
                !load_raw_rgb24(src_p, &r_bufs[i])) {
                ok_r = false;
            }
        }
        if (need_t5) {
            for (int i = 0; i < 4; ++i) {
                if (!resolve_ci_file(img_dir, a_names[i], src_p, sizeof(src_p)) ||
                    !load_raw_mask8(src_p, &a_bufs[i])) {
                    ok_a = false;
                }
            }
            if (ok_r && ok_a) {
                ZcProcImg r_imgs[11], a_imgs[4];
                for (int i = 0; i < 11; ++i) { r_imgs[i].w = r_bufs[i].w; r_imgs[i].h = r_bufs[i].h; r_imgs[i].data = r_bufs[i].data; }
                for (int i = 0; i < 4; ++i)  { a_imgs[i].w = a_bufs[i].w; a_imgs[i].h = a_bufs[i].h; a_imgs[i].data = a_bufs[i].data; }
                uint8_t *out_t5 = (uint8_t *)malloc(391u * 100u * 3u);
                uint8_t *out_t5a = (uint8_t *)malloc(391u * 100u);
                if (out_t5 && out_t5a && zc_proc_generate_advtemple5(r_imgs, 11, a_imgs, 4, out_t5, out_t5a)) {
                    snprintf(dst_p, sizeof(dst_p), "%s/advtemple5.jpg", img_dir);
                    snprintf(dst_m, sizeof(dst_m), "%s/_advtemple5.gif", img_dir);
                    save_jpeg_rgb(dst_p, 391, 100, out_t5, 95);
                    save_gray_gif(dst_m, 391, 100, out_t5a);
                    if (logger) logger("  [OK] Procedurally synthesized advtemple5.jpg & _advtemple5.gif (DP-Seam + 3-Zone Alpha)");
                }
                free(out_t5); free(out_t5a);
            }
        }
        if (need_d5 && r_bufs[0].data && r_bufs[1].data && r_bufs[5].data && r_bufs[6].data &&
            r_bufs[7].data && r_bufs[8].data && r_bufs[9].data && r_bufs[10].data) {
            ZcProcImg d_imgs[8] = {
                { r_bufs[5].w,  r_bufs[5].h,  r_bufs[5].data },
                { r_bufs[6].w,  r_bufs[6].h,  r_bufs[6].data },
                { r_bufs[7].w,  r_bufs[7].h,  r_bufs[7].data },
                { r_bufs[8].w,  r_bufs[8].h,  r_bufs[8].data },
                { r_bufs[9].w,  r_bufs[9].h,  r_bufs[9].data },
                { r_bufs[10].w, r_bufs[10].h, r_bufs[10].data },
                { r_bufs[0].w,  r_bufs[0].h,  r_bufs[0].data },
                { r_bufs[1].w,  r_bufs[1].h,  r_bufs[1].data }
            };
            uint8_t *out_d5 = (uint8_t *)malloc(192u * 50u * 3u);
            if (out_d5 && zc_proc_generate_advdoor5(d_imgs, 8, out_d5)) {
                snprintf(dst_p, sizeof(dst_p), "%s/advdoor5.jpg", img_dir);
                save_jpeg_rgb(dst_p, 192, 50, out_d5, 95);
                if (logger) logger("  [OK] Procedurally synthesized images/advdoor5.jpg");
            }
            free(out_d5);
        }
        for (int i = 0; i < 11; ++i) free(r_bufs[i].data);
        for (int i = 0; i < 4; ++i)  free(a_bufs[i].data);
    }

    /* C-proc: outscreen.jpg (480x160 3-theme pure Perlin temple stone strip) */
    if (!comp_checked || comp_checked[53]) {
        char p_hb[SC_MAX_PATH], p_hf[SC_MAX_PATH], p_mb[SC_MAX_PATH], p_at1[SC_MAX_PATH], p_sym[SC_MAX_PATH];
        RawBuf hb = {0}, hf = {0}, mb = {0}, at1 = {0}, basym = {0};
        if (resolve_ci_file(img_dir, "helpback.jpg",   p_hb,  sizeof(p_hb))  && load_raw_rgb24(p_hb,  &hb)  &&
            resolve_ci_file(img_dir, "helpfront.jpg",  p_hf,  sizeof(p_hf))  && load_raw_rgb24(p_hf,  &hf)  &&
            resolve_ci_file(img_dir, "Menubar.jpg",    p_mb,  sizeof(p_mb))  && load_raw_rgb24(p_mb,  &mb)  &&
            resolve_ci_file(img_dir, "advtemple1.jpg", p_at1, sizeof(p_at1)) && load_raw_rgb24(p_at1, &at1)) {
            bool has_sym = resolve_ci_file(img_dir, "_baSymbol.jpg", p_sym, sizeof(p_sym)) &&
                           load_raw_rgb24(p_sym, &basym) && basym.w >= 384 && basym.h >= 32;
            ZcProcImg img_hb  = { hb.w,    hb.h,    hb.data };
            ZcProcImg img_hf  = { hf.w,    hf.h,    hf.data };
            ZcProcImg img_mb  = { mb.w,    mb.h,    mb.data };
            ZcProcImg img_at1 = { at1.w,   at1.h,   at1.data };
            ZcProcImg img_sym = { basym.w, basym.h, basym.data };
            uint8_t *out_os = (uint8_t *)malloc(480u * 160u * 3u);
            if (out_os && zc_proc_generate_outscreen_strip(
                    &img_hb, &img_hf, &img_mb, &img_at1,
                    has_sym ? &img_sym : NULL, out_os)) {
                snprintf(dst_p, sizeof(dst_p), "%s/outscreen.jpg", img_dir);
                if (save_jpeg_rgb(dst_p, 480, 160, out_os, 94) && logger) {
                    logger("  [OK] Procedurally synthesized 3-theme images/outscreen.jpg (480x160 Perlin stone)");
                }
            }
            free(out_os);
        }
        free(hb.data); free(hf.data); free(mb.data); free(at1.data); free(basym.data);
    }

    /* Achievements & Trophies 13 pure-retail assets (index 144: zumaachievement.dll) */
    if (!comp_checked || comp_checked[144]) {
        extern bool zc_posix_ach_synth(const char *target_dir, const char *img_dir, zc_android_scaler_log_fn logger);
        zc_posix_ach_synth(target_dir, img_dir, logger);
    }

    return true;
}

typedef struct {
    const char *zuma_dir;
    const char *img_dir;
} ZcPosixAchCtx;

static bool zc_posix_ach_load_any(void *ctx, const char *rel_path, bool is_gray, ZcProcBuf *out) {
    const ZcPosixAchCtx *c = (const ZcPosixAchCtx *)ctx;
    const char *slash = strchr(rel_path, '/');
    char dir_p[SC_MAX_PATH], resolved[SC_MAX_PATH];
    const char *fname = rel_path;
    if (slash) {
        size_t dlen = (size_t)(slash - rel_path);
        char sub[64];
        if (dlen >= sizeof(sub)) dlen = sizeof(sub) - 1;
        memcpy(sub, rel_path, dlen);
        sub[dlen] = '\0';
        fname = slash + 1;
        if (strcasecmp(sub, "images") == 0) {
            snprintf(dir_p, sizeof(dir_p), "%s", c->img_dir);
        } else {
            bool found_dir = false;
            DIR *dp = opendir(c->zuma_dir);
            if (dp) {
                struct dirent *de;
                while ((de = readdir(dp)) != NULL) {
                    if (strcasecmp(de->d_name, sub) == 0) {
                        char cand[SC_MAX_PATH];
                        struct stat dst;
                        snprintf(cand, sizeof(cand), "%s/%s", c->zuma_dir, de->d_name);
                        if (stat(cand, &dst) == 0 && S_ISDIR(dst.st_mode)) {
                            snprintf(dir_p, sizeof(dir_p), "%s", cand);
                            found_dir = true;
                            break;
                        }
                    }
                }
                closedir(dp);
            }
            if (!found_dir) snprintf(dir_p, sizeof(dir_p), "%s/%s", c->zuma_dir, sub);
        }
    } else {
        snprintf(dir_p, sizeof(dir_p), "%s", c->img_dir);
    }
    if (!resolve_ci_file(dir_p, fname, resolved, sizeof(resolved))) return false;
    RawBuf raw = { 0, 0, NULL };
    bool ok = is_gray ? load_raw_mask8(resolved, &raw) : load_raw_rgb24(resolved, &raw);
    if (!ok) return false;
    out->w = raw.w; out->h = raw.h; out->data = raw.data;
    return true;
}

static bool zc_posix_ach_load_rgb(void *ctx, const char *rel_path, ZcProcBuf *out) {
    return zc_posix_ach_load_any(ctx, rel_path, false, out);
}
static bool zc_posix_ach_load_gray(void *ctx, const char *rel_path, ZcProcBuf *out) {
    return zc_posix_ach_load_any(ctx, rel_path, true, out);
}
static bool zc_posix_ach_save_jpg(void *ctx, const char *filename, int w, int h, const uint8_t *rgb, int q) {
    const ZcPosixAchCtx *c = (const ZcPosixAchCtx *)ctx;
    char dst[SC_MAX_PATH];
    snprintf(dst, sizeof(dst), "%s/%s", c->img_dir, filename);
    return save_jpeg_rgb(dst, w, h, rgb, q);
}
static bool zc_posix_ach_save_png(void *ctx, const char *filename, int w, int h, const uint8_t *rgba) {
    const ZcPosixAchCtx *c = (const ZcPosixAchCtx *)ctx;
    char dst[SC_MAX_PATH];
    snprintf(dst, sizeof(dst), "%s/%s", c->img_dir, filename);
    /* Do not emit a procedural .png over an existing handcrafted .jpg/.webp (avoids mask mismatch) */
    const char *dot = strrchr(filename, '.');
    if (dot && strcasecmp(dot, ".png") == 0) {
        size_t slen = (size_t)(dot - filename);
        if (slen < 120) {
            char stem[128], alt[SC_MAX_PATH];
            memcpy(stem, filename, slen);
            stem[slen] = '\0';
            struct stat st_alt;
            snprintf(alt, sizeof(alt), "%s/%s.jpg", c->img_dir, stem);
            bool has_alt = (stat(alt, &st_alt) == 0);
            if (!has_alt) {
                snprintf(alt, sizeof(alt), "%s/%s.webp", c->img_dir, stem);
                has_alt = (stat(alt, &st_alt) == 0);
            }
            if (has_alt) {
                remove(dst);
                return true;
            }
        }
    }
    size_t np = (size_t)w * (size_t)h;
    uint32_t *argb = (uint32_t *)malloc(np * sizeof(uint32_t));
    if (!argb) return false;
    for (size_t i = 0; i < np; ++i) {
        argb[i] = ((uint32_t)rgba[i * 4u + 3] << 24) |
                  ((uint32_t)rgba[i * 4u + 0] << 16) |
                  ((uint32_t)rgba[i * 4u + 1] << 8)  |
                  ((uint32_t)rgba[i * 4u + 2]);
    }
    bool ok = save_png_argb(dst, w, h, argb);
    free(argb);
    return ok;
}

bool zc_posix_ach_synth(const char *target_dir, const char *img_dir, zc_android_scaler_log_fn logger) {
    ZcPosixAchCtx ctx = { target_dir, img_dir };
    ZcAchIoCallbacks io = {
        &ctx, zc_posix_ach_load_rgb, zc_posix_ach_load_gray, zc_posix_ach_save_jpg, zc_posix_ach_save_png
    };
    return zc_ach_synthesize_all_assets(&io, logger);
}
