#include "zc_image_scaler.h"
#include "zc_resource.h"
#include "zc_proc_assets.h"
#include "zc_ach_assets.h"
#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <stdint.h>

#define MAX_SCALED_ITEMS 512

typedef struct {
    UINT32 GdiplusVersion;
    void *DebugEventCallback;
    BOOL SuppressBackgroundThread;
    BOOL SuppressExternalCodecs;
} GdiplusStartupInput;

typedef struct {
    GUID Guid;
    ULONG NumberOfValues;
    ULONG Type;
    VOID *Value;
} EncoderParameter;

typedef struct {
    UINT Count;
    EncoderParameter Parameter[1];
} EncoderParameters;

typedef void GpImage;
typedef void GpBitmap;
typedef void GpGraphics;

typedef DWORD ARGB;
typedef struct {
    UINT Width;
    UINT Height;
    INT Stride;
    INT PixelFormat;
    VOID *Scan0;
    UINT_PTR Reserved;
} GpBitmapData;

typedef struct {
    INT X;
    INT Y;
    INT Width;
    INT Height;
} GpRect;

typedef int (__stdcall *pfn_GdiplusStartup)(ULONG_PTR *, const GdiplusStartupInput *, void *);
typedef void (__stdcall *pfn_GdiplusShutdown)(ULONG_PTR);
typedef int (__stdcall *pfn_GdipLoadImageFromFile)(const WCHAR *, GpImage **);
typedef int (__stdcall *pfn_GdipSaveImageToFile)(GpImage *, const WCHAR *, const CLSID *, const EncoderParameters *);
typedef int (__stdcall *pfn_GdipGetImageWidth)(GpImage *, UINT *);
typedef int (__stdcall *pfn_GdipGetImageHeight)(GpImage *, UINT *);
typedef int (__stdcall *pfn_GdipDisposeImage)(GpImage *);
typedef int (__stdcall *pfn_GdipCreateBitmapFromScan0)(INT, INT, INT, INT, BYTE *, GpBitmap **);
typedef int (__stdcall *pfn_GdipCreateBitmapFromStream)(IStream *, GpBitmap **);
typedef int (__stdcall *pfn_GdipGetImageGraphicsContext)(GpImage *, GpGraphics **);
typedef int (__stdcall *pfn_GdipDeleteGraphics)(GpGraphics *);
typedef int (__stdcall *pfn_GdipSetInterpolationMode)(GpGraphics *, INT);
typedef int (__stdcall *pfn_GdipSetPixelOffsetMode)(GpGraphics *, INT);
typedef int (__stdcall *pfn_GdipBitmapGetPixel)(GpBitmap *, INT, INT, ARGB *);
typedef int (__stdcall *pfn_GdipBitmapSetPixel)(GpBitmap *, INT, INT, ARGB);
typedef int (__stdcall *pfn_GdipBitmapLockBits)(GpBitmap *, const GpRect *, UINT, INT, GpBitmapData *);
typedef int (__stdcall *pfn_GdipBitmapUnlockBits)(GpBitmap *, GpBitmapData *);
typedef int (__stdcall *pfn_GdipDrawImageRectRectI)(GpGraphics *, GpImage *, INT, INT, INT, INT, INT, INT, INT, INT, INT, void *, void *, void *);

static HMODULE s_hGdiPlus = NULL;
static pfn_GdiplusStartup p_GdiplusStartup = NULL;
static pfn_GdiplusShutdown p_GdiplusShutdown = NULL;
static pfn_GdipLoadImageFromFile p_GdipLoadImageFromFile = NULL;
static pfn_GdipSaveImageToFile p_GdipSaveImageToFile = NULL;
static pfn_GdipGetImageWidth p_GdipGetImageWidth = NULL;
static pfn_GdipGetImageHeight p_GdipGetImageHeight = NULL;
static pfn_GdipDisposeImage p_GdipDisposeImage = NULL;
static pfn_GdipCreateBitmapFromScan0 p_GdipCreateBitmapFromScan0 = NULL;
static pfn_GdipCreateBitmapFromStream p_GdipCreateBitmapFromStream = NULL;
static pfn_GdipGetImageGraphicsContext p_GdipGetImageGraphicsContext = NULL;
static pfn_GdipDeleteGraphics p_GdipDeleteGraphics = NULL;
static pfn_GdipSetInterpolationMode p_GdipSetInterpolationMode = NULL;
static pfn_GdipSetPixelOffsetMode p_GdipSetPixelOffsetMode = NULL;
static pfn_GdipBitmapGetPixel p_GdipBitmapGetPixel = NULL;
static pfn_GdipBitmapSetPixel p_GdipBitmapSetPixel = NULL;
static pfn_GdipBitmapLockBits p_GdipBitmapLockBits = NULL;
static pfn_GdipBitmapUnlockBits p_GdipBitmapUnlockBits = NULL;
static pfn_GdipDrawImageRectRectI p_GdipDrawImageRectRectI = NULL;

#define GdiplusStartup               p_GdiplusStartup
#define GdiplusShutdown              p_GdiplusShutdown
#define GdipLoadImageFromFile        p_GdipLoadImageFromFile
#define GdipSaveImageToFile          p_GdipSaveImageToFile
#define GdipGetImageWidth            p_GdipGetImageWidth
#define GdipGetImageHeight           p_GdipGetImageHeight
#define GdipDisposeImage             p_GdipDisposeImage
#define GdipCreateBitmapFromScan0    p_GdipCreateBitmapFromScan0
#define GdipCreateBitmapFromStream   p_GdipCreateBitmapFromStream
#define GdipGetImageGraphicsContext  p_GdipGetImageGraphicsContext
#define GdipDeleteGraphics           p_GdipDeleteGraphics
#define GdipSetInterpolationMode     p_GdipSetInterpolationMode
#define GdipSetPixelOffsetMode       p_GdipSetPixelOffsetMode
#define GdipBitmapGetPixel           p_GdipBitmapGetPixel
#define GdipBitmapSetPixel           p_GdipBitmapSetPixel
#define GdipBitmapLockBits           p_GdipBitmapLockBits
#define GdipBitmapUnlockBits         p_GdipBitmapUnlockBits
#define GdipDrawImageRectRectI       p_GdipDrawImageRectRectI

static bool zc_load_gdiplus_runtime(void) {
    if (p_GdiplusStartup && p_GdipDrawImageRectRectI) return true;
    HMODULE h = GetModuleHandleA("gdiplus.dll");
    if (!h) h = LoadLibraryA("gdiplus.dll");
    if (!h) {
        char windir[MAX_PATH] = {0};
        if (GetWindowsDirectoryA(windir, sizeof(windir)) > 0) {
            char pattern[MAX_PATH];
            snprintf(pattern, sizeof(pattern), "%s\\WinSxS\\x86_Microsoft.Windows.GdiPlus_*", windir);
            WIN32_FIND_DATAA fd;
            HANDLE hFind = FindFirstFileA(pattern, &fd);
            if (hFind != INVALID_HANDLE_VALUE) {
                char best_dir[MAX_PATH] = {0};
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                        strcmp(fd.cFileName, ".") != 0 && strcmp(fd.cFileName, "..") != 0) {
                        if (!best_dir[0] || _stricmp(fd.cFileName, best_dir) > 0) {
                            snprintf(best_dir, sizeof(best_dir), "%s", fd.cFileName);
                        }
                    }
                } while (FindNextFileA(hFind, &fd));
                FindClose(hFind);
                if (best_dir[0]) {
                    char full_dll[MAX_PATH];
                    snprintf(full_dll, sizeof(full_dll), "%s\\WinSxS\\%s\\gdiplus.dll", windir, best_dir);
                    h = LoadLibraryA(full_dll);
                }
            }
        }
    }
    if (!h) return false;
    s_hGdiPlus = h;

#define ZC_LOAD_GDIP_FN(name) \
    do { p_##name = (pfn_##name)(void *)GetProcAddress(h, #name); if (!p_##name) return false; } while (0)
    ZC_LOAD_GDIP_FN(GdiplusStartup);
    ZC_LOAD_GDIP_FN(GdiplusShutdown);
    ZC_LOAD_GDIP_FN(GdipLoadImageFromFile);
    ZC_LOAD_GDIP_FN(GdipSaveImageToFile);
    ZC_LOAD_GDIP_FN(GdipGetImageWidth);
    ZC_LOAD_GDIP_FN(GdipGetImageHeight);
    ZC_LOAD_GDIP_FN(GdipDisposeImage);
    ZC_LOAD_GDIP_FN(GdipCreateBitmapFromScan0);
    ZC_LOAD_GDIP_FN(GdipCreateBitmapFromStream);
    ZC_LOAD_GDIP_FN(GdipGetImageGraphicsContext);
    ZC_LOAD_GDIP_FN(GdipDeleteGraphics);
    ZC_LOAD_GDIP_FN(GdipSetInterpolationMode);
    ZC_LOAD_GDIP_FN(GdipSetPixelOffsetMode);
    ZC_LOAD_GDIP_FN(GdipBitmapGetPixel);
    ZC_LOAD_GDIP_FN(GdipBitmapSetPixel);
    ZC_LOAD_GDIP_FN(GdipBitmapLockBits);
    ZC_LOAD_GDIP_FN(GdipBitmapUnlockBits);
    ZC_LOAD_GDIP_FN(GdipDrawImageRectRectI);
#undef ZC_LOAD_GDIP_FN
    return true;
}

static const CLSID CLSID_JPEG = { 0x557cf401, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
static const CLSID CLSID_PNG  = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
static const CLSID CLSID_GIF  = { 0x557cf402, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
static const GUID ENCODER_QUALITY = { 0x1d5be4b5, 0xfa4a, 0x452d, { 0x9c, 0xdd, 0x5d, 0xb3, 0x51, 0x05, 0xe7, 0xeb } };

static ULONG_PTR g_gdip_token = 0;
static bool g_gdip_initialized = false;

/* Banker's rounding (round-half-to-even) strictly identical to Python 3 round() */
static int py_round(double x) {
    double r = round(x);
    if (fabs(x - floor(x) - 0.5) < 1e-9) {
        long long floor_val = (long long)floor(x);
        if (floor_val % 2 == 0) r = (double)floor_val;
        else r = (double)(floor_val + 1);
    }
    return (int)r;
}

/* ========================================================================= */
/* Standard Pure-C LZW GIF Writer (Zero Dithering, Authentic 256 Colors)     */
/* ========================================================================= */
#define GIF_HASH_SIZE 5003

typedef struct {
    FILE *fp;
    int code_size;
    int clear_code;
    int eoi_code;
    int next_code;
    int cur_code_size;
    uint32_t bit_accum;
    int bit_count;
    uint8_t packet[256];
    int packet_len;
    int hash_table[GIF_HASH_SIZE];
    int code_table[GIF_HASH_SIZE];
} LzwGifEncoder;

static void lzw_flush_packet(LzwGifEncoder *enc) {
    if (enc->packet_len > 0) {
        fputc((uint8_t)enc->packet_len, enc->fp);
        fwrite(enc->packet, 1, enc->packet_len, enc->fp);
        enc->packet_len = 0;
    }
}

static void lzw_write_bits(LzwGifEncoder *enc, int code) {
    enc->bit_accum |= ((uint32_t)code << enc->bit_count);
    enc->bit_count += enc->cur_code_size;
    while (enc->bit_count >= 8) {
        enc->packet[enc->packet_len++] = (uint8_t)(enc->bit_accum & 0xFF);
        if (enc->packet_len == 254) {
            lzw_flush_packet(enc);
        }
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

        int found = -1;
        int step = 1;
        while (enc->hash_table[hash] != -1) {
            if (enc->hash_table[hash] == key) {
                found = enc->code_table[hash];
                break;
            }
            hash = (hash + step) % GIF_HASH_SIZE;
            step += 2;
        }

        if (found != -1) {
            prefix = found;
        } else {
            lzw_write_bits(enc, prefix);
            if (enc->next_code < 4096) {
                enc->hash_table[hash] = key;
                enc->code_table[hash] = enc->next_code++;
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

    if (enc->bit_count > 0) {
        enc->packet[enc->packet_len++] = (uint8_t)(enc->bit_accum & 0xFF);
    }
    lzw_flush_packet(enc);
    fputc(0x00, enc->fp); /* Block terminator */
}

static bool write_gif_indexed(const char *filepath, int width, int height,
                              const uint8_t *pixels, const uint8_t *palette_rgb, int num_colors,
                              int transparent_idx) {
    FILE *fp = fopen(filepath, "wb");
    if (!fp) return false;

    fwrite("GIF89a", 1, 6, fp);

    uint16_t w = (uint16_t)width;
    uint16_t h = (uint16_t)height;
    fwrite(&w, 2, 1, fp);
    fwrite(&h, 2, 1, fp);

    uint8_t packed = 0xF7; /* 256 colors */
    fputc(packed, fp);
    fputc(0, fp);
    fputc(0, fp);

    uint8_t gct[256 * 3];
    memset(gct, 0, sizeof(gct));
    if (palette_rgb && num_colors > 0) {
        int copy_cols = (num_colors > 256) ? 256 : num_colors;
        memcpy(gct, palette_rgb, copy_cols * 3);
    }
    fwrite(gct, 1, 256 * 3, fp);

    if (transparent_idx >= 0 && transparent_idx < 256) {
        uint8_t gce[8] = {
            0x21, 0xF9, 0x04,
            0x01,
            0x00, 0x00,
            (uint8_t)transparent_idx,
            0x00
        };
        fwrite(gce, 1, 8, fp);
    }

    fputc(0x2C, fp);
    uint16_t zero16 = 0;
    fwrite(&zero16, 2, 1, fp);
    fwrite(&zero16, 2, 1, fp);
    fwrite(&w, 2, 1, fp);
    fwrite(&h, 2, 1, fp);
    fputc(0x00, fp);

    fputc(8, fp); /* Code size = 8 */

    LzwGifEncoder enc;
    lzw_init(&enc, fp, 8);
    lzw_encode_stream(&enc, pixels, (size_t)width * height);

    fputc(0x3B, fp);
    fclose(fp);
    return true;
}

/* ========================================================================= */
/* Median-Cut Color Quantization (Adaptive 256-color palette without noise)  */
/* ========================================================================= */
typedef struct {
    uint8_t r, g, b;
} RGBColor;

typedef struct {
    int start;
    int count;
    uint8_t min_r, max_r;
    uint8_t min_g, max_g;
    uint8_t min_b, max_b;
} ColorBox;

static void update_box_bounds(ColorBox *box, RGBColor *colors) {
    uint8_t min_r = 255, max_r = 0;
    uint8_t min_g = 255, max_g = 0;
    uint8_t min_b = 255, max_b = 0;
    for (int i = 0; i < box->count; ++i) {
        RGBColor c = colors[box->start + i];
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

static int compare_r(const void *a, const void *b) {
    return ((const RGBColor *)a)->r - ((const RGBColor *)b)->r;
}
static int compare_g(const void *a, const void *b) {
    return ((const RGBColor *)a)->g - ((const RGBColor *)b)->g;
}
static int compare_b(const void *a, const void *b) {
    return ((const RGBColor *)a)->b - ((const RGBColor *)b)->b;
}

static int quantize_median_cut(const uint32_t *argb_pixels, int num_pixels,
                               uint8_t *out_indexed_pixels, uint8_t *out_palette_rgb, int max_colors) {
    if (num_pixels <= 0) return 0;

    RGBColor *colors = (RGBColor *)malloc(num_pixels * sizeof(RGBColor));
    if (!colors) return 0;

    for (int i = 0; i < num_pixels; ++i) {
        uint32_t p = argb_pixels[i];
        colors[i].r = (uint8_t)((p >> 16) & 0xFF);
        colors[i].g = (uint8_t)((p >> 8) & 0xFF);
        colors[i].b = (uint8_t)(p & 0xFF);
    }

    ColorBox boxes[256];
    int num_boxes = 1;
    boxes[0].start = 0;
    boxes[0].count = num_pixels;
    update_box_bounds(&boxes[0], colors);

    while (num_boxes < max_colors) {
        int best_box = -1;
        int max_range = -1;
        int best_axis = 0;

        for (int i = 0; i < num_boxes; ++i) {
            if (boxes[i].count <= 1) continue;
            int r_range = boxes[i].max_r - boxes[i].min_r;
            int g_range = boxes[i].max_g - boxes[i].min_g;
            int b_range = boxes[i].max_b - boxes[i].min_b;
            int cur_max = r_range;
            int axis = 0;
            if (g_range > cur_max) { cur_max = g_range; axis = 1; }
            if (b_range > cur_max) { cur_max = b_range; axis = 2; }

            if (cur_max > max_range) {
                max_range = cur_max;
                best_box = i;
                best_axis = axis;
            }
        }

        if (best_box == -1 || max_range == 0) break;

        ColorBox *box = &boxes[best_box];
        if (best_axis == 0) {
            qsort(colors + box->start, box->count, sizeof(RGBColor), compare_r);
        } else if (best_axis == 1) {
            qsort(colors + box->start, box->count, sizeof(RGBColor), compare_g);
        } else {
            qsort(colors + box->start, box->count, sizeof(RGBColor), compare_b);
        }

        int half = box->count / 2;
        ColorBox new_box;
        new_box.start = box->start + half;
        new_box.count = box->count - half;
        box->count = half;

        update_box_bounds(box, colors);
        update_box_bounds(&new_box, colors);

        boxes[num_boxes++] = new_box;
    }

    for (int i = 0; i < num_boxes; ++i) {
        uint64_t sr = 0, sg = 0, sb = 0;
        for (int j = 0; j < boxes[i].count; ++j) {
            RGBColor c = colors[boxes[i].start + j];
            sr += c.r;
            sg += c.g;
            sb += c.b;
        }
        out_palette_rgb[i * 3 + 0] = (uint8_t)(sr / boxes[i].count);
        out_palette_rgb[i * 3 + 1] = (uint8_t)(sg / boxes[i].count);
        out_palette_rgb[i * 3 + 2] = (uint8_t)(sb / boxes[i].count);
    }
    free(colors);

    for (int i = 0; i < num_pixels; ++i) {
        uint32_t p = argb_pixels[i];
        int r = (int)((p >> 16) & 0xFF);
        int g = (int)((p >> 8) & 0xFF);
        int b = (int)(p & 0xFF);

        int best_idx = 0;
        int best_dist = 0x7FFFFFFF;
        for (int k = 0; k < num_boxes; ++k) {
            int dr = r - (int)out_palette_rgb[k * 3 + 0];
            int dg = g - (int)out_palette_rgb[k * 3 + 1];
            int db = b - (int)out_palette_rgb[k * 3 + 2];
            int dist = dr * dr + dg * dg + db * db;
            if (dist < best_dist) {
                best_dist = dist;
                best_idx = k;
                if (dist == 0) break;
            }
        }
        out_indexed_pixels[i] = (uint8_t)best_idx;
    }

    return num_boxes;
}

static bool save_gif_from_bitmap(GpBitmap *bmp, const char *out_path, bool is_mask) {
    if (!bmp || !out_path) return false;

    UINT w = 0, h = 0;
    GdipGetImageWidth((GpImage *)bmp, &w);
    GdipGetImageHeight((GpImage *)bmp, &h);
    if (w == 0 || h == 0) return false;

    GpRect rc = { 0, 0, (INT)w, (INT)h };
    GpBitmapData bd;
    if (GdipBitmapLockBits(bmp, &rc, 1 /* Read */, 0x0026200A /* 32bppARGB */, &bd) != 0) {
        return false;
    }

    int total_pixels = (int)(w * h);
    uint8_t *indexed = (uint8_t *)malloc(total_pixels);
    uint8_t pal[256 * 3];
    memset(pal, 0, sizeof(pal));

    if (!indexed) {
        GdipBitmapUnlockBits(bmp, &bd);
        return false;
    }

    if (is_mask) {
        /* Alpha mask: 256-color linear grayscale palette, pixel value = luminance */
        for (int i = 0; i < 256; ++i) {
            pal[i * 3 + 0] = (uint8_t)i;
            pal[i * 3 + 1] = (uint8_t)i;
            pal[i * 3 + 2] = (uint8_t)i;
        }

        for (UINT y = 0; y < h; ++y) {
            const uint32_t *row = (const uint32_t *)((const uint8_t *)bd.Scan0 + y * bd.Stride);
            for (UINT x = 0; x < w; ++x) {
                uint32_t c = row[x];
                uint8_t r = (uint8_t)((c >> 16) & 0xFF);
                uint8_t g = (uint8_t)((c >> 8) & 0xFF);
                uint8_t b = (uint8_t)(c & 0xFF);
                indexed[y * w + x] = (uint8_t)((r * 77 + g * 150 + b * 29) >> 8);
            }
        }
        GdipBitmapUnlockBits(bmp, &bd);
        bool ok = write_gif_indexed(out_path, (int)w, (int)h, indexed, pal, 256, -1);
        free(indexed);
        return ok;
    } else {
        /* Color GIF: adaptive 256-color palette */
        uint32_t *argb_copy = (uint32_t *)malloc(total_pixels * sizeof(uint32_t));
        if (!argb_copy) {
            free(indexed);
            GdipBitmapUnlockBits(bmp, &bd);
            return false;
        }

        for (UINT y = 0; y < h; ++y) {
            const uint32_t *row = (const uint32_t *)((const uint8_t *)bd.Scan0 + y * bd.Stride);
            memcpy(argb_copy + y * w, row, w * sizeof(uint32_t));
        }
        GdipBitmapUnlockBits(bmp, &bd);

        int transparent_idx = -1;
        bool has_alpha = false;
        int non_alpha_count = 0;
        for (int i = 0; i < total_pixels; ++i) {
            uint32_t a = (argb_copy[i] >> 24) & 0xFF;
            if (a < 128) {
                has_alpha = true;
            } else {
                non_alpha_count++;
            }
        }

        int num_colors = 0;
        if (has_alpha) {
            transparent_idx = 0;
            pal[0] = 0; pal[1] = 0; pal[2] = 0;

            if (non_alpha_count > 0) {
                uint32_t *non_alpha = (uint32_t *)malloc(non_alpha_count * sizeof(uint32_t));
                uint8_t *non_alpha_idx = (uint8_t *)malloc(non_alpha_count);
                if (non_alpha && non_alpha_idx) {
                    int k = 0;
                    for (int i = 0; i < total_pixels; ++i) {
                        if (((argb_copy[i] >> 24) & 0xFF) >= 128) {
                            non_alpha[k++] = argb_copy[i];
                        }
                    }

                    int sub_cols = quantize_median_cut(non_alpha, non_alpha_count, non_alpha_idx, pal + 3, 255);
                    k = 0;
                    for (int i = 0; i < total_pixels; ++i) {
                        if (((argb_copy[i] >> 24) & 0xFF) < 128) {
                            indexed[i] = 0;
                        } else {
                            indexed[i] = (uint8_t)(1 + non_alpha_idx[k++]);
                        }
                    }
                    num_colors = 1 + sub_cols;
                } else {
                    memset(indexed, 0, total_pixels);
                    num_colors = 1;
                }
                if (non_alpha) free(non_alpha);
                if (non_alpha_idx) free(non_alpha_idx);
            } else {
                memset(indexed, 0, total_pixels);
                num_colors = 1;
            }
        } else {
            num_colors = quantize_median_cut(argb_copy, total_pixels, indexed, pal, 256);
        }
        free(argb_copy);

        bool ok = write_gif_indexed(out_path, (int)w, (int)h, indexed, pal, num_colors, transparent_idx);
        free(indexed);
        return ok;
    }
}

bool zc_image_scaler_init(void) {
    if (g_gdip_initialized) return true;
    if (!zc_load_gdiplus_runtime()) return false;
    GdiplusStartupInput input = { 1, NULL, FALSE, FALSE };
    if (GdiplusStartup(&g_gdip_token, &input, NULL) == 0) {
        g_gdip_initialized = true;
        return true;
    }
    return false;
}

void zc_image_scaler_shutdown(void) {
    if (g_gdip_initialized) {
        GdiplusShutdown(g_gdip_token);
        g_gdip_token = 0;
        g_gdip_initialized = false;
    }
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

static GpImage *load_image_from_file(const char *path) {
    if (!path || !*path) return NULL;
    WCHAR wpath[MAX_PATH];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, MAX_PATH);
    GpImage *img = NULL;
    if (GdipLoadImageFromFile(wpath, &img) == 0) {
        return img;
    }
    return NULL;
}

static GpBitmap *load_bitmap_from_resource(int res_id) {
    size_t sz = 0;
    const void *bytes = zc_resource_get_bytes(res_id, &sz);
    if (!bytes || sz == 0) return NULL;
    if (!zc_load_gdiplus_runtime()) return NULL;

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!hMem) return NULL;
    void *dst = GlobalLock(hMem);
    if (!dst) {
        GlobalFree(hMem);
        return NULL;
    }
    memcpy(dst, bytes, sz);
    GlobalUnlock(hMem);

    IStream *stream = NULL;
    if (FAILED(CreateStreamOnHGlobal(hMem, TRUE, &stream)) || !stream) {
        GlobalFree(hMem);
        return NULL;
    }

    GpBitmap *bmp = NULL;
    GdipCreateBitmapFromStream(stream, &bmp);
    stream->lpVtbl->Release(stream);
    return bmp;
}

static bool save_image_to_file(GpImage *img, const char *path, const CLSID *clsid, int quality) {
    if (!img || !path) return false;
    WCHAR wpath[MAX_PATH];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, MAX_PATH);

    if (clsid == &CLSID_JPEG && quality > 0) {
        EncoderParameters encParams;
        ULONG q = (ULONG)quality;
        encParams.Count = 1;
        encParams.Parameter[0].Guid = ENCODER_QUALITY;
        encParams.Parameter[0].NumberOfValues = 1;
        encParams.Parameter[0].Type = 4; /* ValueTypeLong */
        encParams.Parameter[0].Value = &q;
        return (GdipSaveImageToFile(img, wpath, clsid, &encParams) == 0);
    }

    return (GdipSaveImageToFile(img, wpath, clsid, NULL) == 0);
}

static void tile_image_horizontal(GpGraphics *gfx, GpImage *tile, int dst_x, int dst_y, int length, int tile_h) {
    if (length <= 0 || !gfx || !tile) return;
    UINT tw = 0, th = 0;
    GdipGetImageWidth(tile, &tw);
    GdipGetImageHeight(tile, &th);
    if (tw == 0) return;

    int x = dst_x;
    int remaining = length;
    while (remaining > 0) {
        int draw_w = (remaining < (int)tw) ? remaining : (int)tw;
        GdipDrawImageRectRectI(gfx, tile, x, dst_y, draw_w, tile_h, 0, 0, draw_w, (INT)th, 2 /* UnitPixel */, NULL, NULL, NULL);
        x += draw_w;
        remaining -= draw_w;
    }
}

static void tile_image_vertical(GpGraphics *gfx, GpImage *tile, int dst_x, int dst_y, int tile_w, int length) {
    if (length <= 0 || !gfx || !tile) return;
    UINT tw = 0, th = 0;
    GdipGetImageWidth(tile, &tw);
    GdipGetImageHeight(tile, &th);
    if (th == 0) return;

    int y = dst_y;
    int remaining = length;
    while (remaining > 0) {
        int draw_h = (remaining < (int)th) ? remaining : (int)th;
        GdipDrawImageRectRectI(gfx, tile, dst_x, y, tile_w, draw_h, 0, 0, (INT)tw, draw_h, 2 /* UnitPixel */, NULL, NULL, NULL);
        y += draw_h;
        remaining -= draw_h;
    }
}

typedef struct {
    int w, h;
    uint8_t *data;
} ZcRawBuffer;

static bool zc_load_raw_24bpp(GpBitmap *bmp, ZcRawBuffer *out) {
    if (!bmp || !out) return false;
    UINT w = 0, h = 0;
    GdipGetImageWidth((GpImage *)bmp, &w);
    GdipGetImageHeight((GpImage *)bmp, &h);
    out->w = (int)w;
    out->h = (int)h;
    out->data = (uint8_t *)malloc(w * h * 3);
    if (!out->data) return false;
    GpRect rc = { 0, 0, (INT)w, (INT)h };
    GpBitmapData bd;
    if (GdipBitmapLockBits(bmp, &rc, 1 /* ImageLockModeRead */, 0x21808 /* PixelFormat24bppRGB */, &bd) != 0) {
        free(out->data);
        out->data = NULL;
        return false;
    }
    for (UINT y = 0; y < h; ++y) {
        memcpy(out->data + y * w * 3, (uint8_t *)bd.Scan0 + y * bd.Stride, w * 3);
    }
    GdipBitmapUnlockBits(bmp, &bd);
    return true;
}

static bool zc_load_raw_mask(GpBitmap *bmp, ZcRawBuffer *out) {
    if (!bmp || !out) return false;
    UINT w = 0, h = 0;
    GdipGetImageWidth((GpImage *)bmp, &w);
    GdipGetImageHeight((GpImage *)bmp, &h);
    out->w = (int)w;
    out->h = (int)h;
    out->data = (uint8_t *)malloc(w * h);
    if (!out->data) return false;
    GpRect rc = { 0, 0, (INT)w, (INT)h };
    GpBitmapData bd;
    if (GdipBitmapLockBits(bmp, &rc, 1 /* ImageLockModeRead */, 0x21808 /* PixelFormat24bppRGB */, &bd) != 0) {
        free(out->data);
        out->data = NULL;
        return false;
    }
    for (UINT y = 0; y < h; ++y) {
        uint8_t *src_row = (uint8_t *)bd.Scan0 + y * bd.Stride;
        uint8_t *dst_row = out->data + y * w;
        for (UINT x = 0; x < w; ++x) {
            dst_row[x] = src_row[x * 3]; // Grayscale value (R=G=B in 24bpp)
        }
    }
    GdipBitmapUnlockBits(bmp, &bd);
    return true;
}

static void zc_swap_rb_24bpp(uint8_t *buf, int n_px) {
    for (int i = 0; i < n_px; ++i) {
        uint8_t tmp = buf[i * 3 + 0];
        buf[i * 3 + 0] = buf[i * 3 + 2];
        buf[i * 3 + 2] = tmp;
    }
}

static bool win_load_raw_file(const char *img_dir, const char *filename, bool is_gray, ZcRawBuffer *out) {
    char full_path[MAX_PATH];
    snprintf(full_path, sizeof(full_path), "%s\\%s", img_dir, filename);
    GpImage *img = load_image_from_file(full_path);
    if (!img) return false;
    bool ok = is_gray ? zc_load_raw_mask((GpBitmap *)img, out) : zc_load_raw_24bpp((GpBitmap *)img, out);
    GdipDisposeImage(img);
    if (ok && !is_gray) {
        zc_swap_rb_24bpp(out->data, out->w * out->h);
    }
    return ok;
}

static bool win_save_rgb24_jpeg(const char *path, int w, int h, const uint8_t *rgb24, int quality) {
    /* GdipCreateBitmapFromScan0 requires stride divisible by 4 */
    int stride = (w * 3 + 3) & ~3;
    uint8_t *bgr = (uint8_t *)calloc((size_t)stride * (size_t)h, 1);
    if (!bgr) return false;
    for (int y = 0; y < h; ++y) {
        const uint8_t *sr = rgb24 + (size_t)y * (size_t)w * 3u;
        uint8_t *dr = bgr + (size_t)y * (size_t)stride;
        for (int x = 0; x < w; ++x) {
            dr[x * 3 + 0] = sr[x * 3 + 2];
            dr[x * 3 + 1] = sr[x * 3 + 1];
            dr[x * 3 + 2] = sr[x * 3 + 0];
        }
    }
    GpBitmap *bmp = NULL;
    bool ok = false;
    if (GdipCreateBitmapFromScan0(w, h, stride, 0x21808 /* 24bppRGB */, bgr, &bmp) == 0 && bmp) {
        ok = save_image_to_file((GpImage *)bmp, path, &CLSID_JPEG, quality);
        GdipDisposeImage((GpImage *)bmp);
    }
    free(bgr);
    return ok;
}

static bool win_save_gray8_gif(const char *path, int w, int h, const uint8_t *gray) {
    uint8_t pal[256 * 3];
    for (int i = 0; i < 256; ++i) {
        pal[i * 3 + 0] = (uint8_t)i;
        pal[i * 3 + 1] = (uint8_t)i;
        pal[i * 3 + 2] = (uint8_t)i;
    }
    return write_gif_indexed(path, w, h, gray, pal, 256, -1);
}

static void zc_raw_blit(uint8_t *dst, int dst_w, int dst_x, int dst_y,
                        const uint8_t *src, int src_w, int src_x, int src_y,
                        int w, int h, int bpp) {
    if (w <= 0 || h <= 0) return;
    for (int y = 0; y < h; ++y) {
        memcpy(dst + ((dst_y + y) * dst_w + dst_x) * bpp,
               src + ((src_y + y) * src_w + src_x) * bpp,
               w * bpp);
    }
}

static void zc_raw_tile_h(uint8_t *dst, int dst_w, int dst_x, int dst_y,
                          const uint8_t *tile, int tile_w, int tile_h, int length, int bpp) {
    if (length <= 0 || tile_w <= 0 || tile_h <= 0) return;
    int cur_x = dst_x;
    int rem = length;
    while (rem > 0) {
        int copy_w = (rem < tile_w) ? rem : tile_w;
        zc_raw_blit(dst, dst_w, cur_x, dst_y, tile, tile_w, 0, 0, copy_w, tile_h, bpp);
        cur_x += copy_w;
        rem -= copy_w;
    }
}

static void zc_raw_tile_v(uint8_t *dst, int dst_w, int dst_x, int dst_y,
                          const uint8_t *tile, int tile_w, int tile_h, int length, int bpp) {
    if (length <= 0 || tile_w <= 0 || tile_h <= 0) return;
    int cur_y = dst_y;
    int rem = length;
    while (rem > 0) {
        int copy_h = (rem < tile_h) ? rem : tile_h;
        zc_raw_blit(dst, dst_w, dst_x, cur_y, tile, tile_w, 0, 0, tile_w, copy_h, bpp);
        cur_y += copy_h;
        rem -= copy_h;
    }
}

static void zc_raw_blend_seam(uint8_t *dst, int dst_w, int seam_x, int dst_y,
                              const uint8_t *src, int src_w, int src_x, int src_y,
                              int w, int h, int blend_w, int bpp) {
    if (w <= 0 || h <= 0) return;
    if (blend_w > w) blend_w = w;
    for (int y = 0; y < h; ++y) {
        uint8_t *drow = dst + ((dst_y + y) * dst_w + seam_x) * bpp;
        const uint8_t *srow = src + ((src_y + y) * src_w + src_x) * bpp;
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
            memcpy(drow + blend_w * bpp, srow + blend_w * bpp, (size_t)(w - blend_w) * (size_t)bpp);
        }
    }
}

/* ========================================================================= */
/* 1. Procedural Menubar Reconstruction                                      */
/* ========================================================================= */
bool zc_generate_custom_menubar(const char *zuma_dir, int target_w, int target_h, zc_log_fn logger) {
    if (!zc_image_scaler_init()) return false;
    if (!zuma_dir) return false;

    if (target_w < 480) target_w = 480;
    if (target_h < 320) target_h = 320;

    char img_dir[MAX_PATH];
    char custom_dir[MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s\\images", zuma_dir);
    snprintf(custom_dir, sizeof(custom_dir), "%s\\imagescustomres", zuma_dir);
    ensure_directory_exists(custom_dir);

    /* Load vanilla menubar.jpg and _menubar.gif */
    char v_jpg_path[MAX_PATH], v_gif_path[MAX_PATH];
    snprintf(v_jpg_path, sizeof(v_jpg_path), "%s\\menubar.jpg", img_dir);
    snprintf(v_gif_path, sizeof(v_gif_path), "%s\\_menubar.gif", img_dir);

    if (GetFileAttributesA(v_jpg_path) == INVALID_FILE_ATTRIBUTES) {
        snprintf(v_jpg_path, sizeof(v_jpg_path), "%s\\Menubar.jpg", img_dir);
    }
    if (GetFileAttributesA(v_gif_path) == INVALID_FILE_ATTRIBUTES) {
        snprintf(v_gif_path, sizeof(v_gif_path), "%s\\_Menubar.gif", img_dir);
    }

    GpImage *v_rgb_img = load_image_from_file(v_jpg_path);
    GpImage *v_mask_img = load_image_from_file(v_gif_path);
    if (!v_rgb_img || !v_mask_img) {
        if (logger) logger("  [WARN] Menubar references not found in images\\, skipping menubar generation.");
        if (v_rgb_img) GdipDisposeImage(v_rgb_img);
        if (v_mask_img) GdipDisposeImage(v_mask_img);
        return false;
    }

    ZcRawBuffer raw_v_rgb = {0}, raw_v_mask = {0};
    zc_load_raw_24bpp((GpBitmap *)v_rgb_img, &raw_v_rgb);
    zc_load_raw_mask((GpBitmap *)v_mask_img, &raw_v_mask);
    GdipDisposeImage(v_rgb_img);
    GdipDisposeImage(v_mask_img);

    /* Synthesize 22 Menubar Tiles purely from retail Menubar.jpg & _Menubar.gif */
    ZcRawBuffer raw_tiles_rgb[11] = {0};
    ZcRawBuffer raw_tiles_mask[11] = {0};
    {
        ZcProcBuf p_rgb[11] = {0}, p_mask[11] = {0};
        if (zc_proc_synthesize_menubar_tiles(raw_v_rgb.data, raw_v_rgb.w, raw_v_rgb.h, raw_v_mask.data, p_rgb, p_mask)) {
            for (int i = 0; i < 11; ++i) {
                raw_tiles_rgb[i].w = p_rgb[i].w; raw_tiles_rgb[i].h = p_rgb[i].h; raw_tiles_rgb[i].data = p_rgb[i].data;
                raw_tiles_mask[i].w = p_mask[i].w; raw_tiles_mask[i].h = p_mask[i].h; raw_tiles_mask[i].data = p_mask[i].data;
            }
        }
    }

    /* Allocate raw destination buffers (out_rgb: 24bpp, out_mask: 8bpp grayscale) */
    uint8_t *out_rgb  = (uint8_t *)calloc(1, target_w * target_h * 3);
    uint8_t *out_mask = (uint8_t *)calloc(1, target_w * target_h);

    if (!out_rgb || !out_mask) {
        if (out_rgb) free(out_rgb);
        if (out_mask) free(out_mask);
        if (raw_v_rgb.data) free(raw_v_rgb.data);
        if (raw_v_mask.data) free(raw_v_mask.data);
        for (int i = 0; i < 11; ++i) {
            if (raw_tiles_rgb[i].data) free(raw_tiles_rgb[i].data);
            if (raw_tiles_mask[i].data) free(raw_tiles_mask[i].data);
        }
        return false;
    }

    /* Dual-Pass Procedural Blit (Pass 0: RGB, Pass 1: Mask) */
    for (int pass = 0; pass < 2; ++pass) {
        int bpp = (pass == 0) ? 3 : 1;
        uint8_t *out_buf = (pass == 0) ? out_rgb : out_mask;
        const uint8_t *v_src = (pass == 0) ? raw_v_rgb.data : raw_v_mask.data;
        ZcRawBuffer *tiles = (pass == 0) ? raw_tiles_rgb : raw_tiles_mask;

        int pillar_w = 24;

        /* 1. Left Pillar */
        zc_raw_blit(out_buf, target_w, 0, 0, v_src, 640, 0, 0, pillar_w, 42, bpp);
        zc_raw_blit(out_buf, target_w, 0, target_h - 24, v_src, 640, 0, 456, pillar_w, 24, bpp);
        int mid_h = target_h - 42 - 24;
        if (mid_h > 0 && tiles[7].data) {
            zc_raw_tile_v(out_buf, target_w, 0, 42, tiles[7].data, 24, 15, mid_h, bpp);
        }

        /* 2. Right Pillar */
        zc_raw_blit(out_buf, target_w, target_w - pillar_w, 0, v_src, 640, 640 - pillar_w, 0, pillar_w, 42, bpp);
        zc_raw_blit(out_buf, target_w, target_w - pillar_w, target_h - 24, v_src, 640, 640 - pillar_w, 456, pillar_w, 24, bpp);
        if (mid_h > 0 && tiles[8].data) {
            zc_raw_tile_v(out_buf, target_w, target_w - pillar_w, 42, tiles[8].data, 24, 15, mid_h, bpp);
        }

        /* 3. Bottom Border */
        int b_y = target_h - 24;
        if (target_w >= 591) {
            int delta_w = target_w - 640;
            int dw_l = (delta_w >= 0) ? (delta_w / 2) : -((-delta_w) / 2);
            int dw_r = delta_w - dw_l;

            if (dw_l >= 0) {
                int cur_x = 0;
                zc_raw_blit(out_buf, target_w, cur_x, b_y, v_src, 640, 0, 456, 124, 24, bpp);
                cur_x += 124;
                if (dw_l > 0 && tiles[9].data) zc_raw_tile_h(out_buf, target_w, cur_x, b_y, tiles[9].data, 15, 24, dw_l, bpp);
                cur_x += dw_l;
                zc_raw_blit(out_buf, target_w, cur_x, b_y, v_src, 640, 124, 456, 196, 24, bpp);
                cur_x += 196;
                zc_raw_blit(out_buf, target_w, cur_x, b_y, v_src, 640, 320, 456, 206, 24, bpp);
                cur_x += 206;
                if (dw_r > 0 && tiles[10].data) zc_raw_tile_h(out_buf, target_w, cur_x, b_y, tiles[10].data, 15, 24, dw_r, bpp);
                cur_x += dw_r;
                zc_raw_blit(out_buf, target_w, cur_x, b_y, v_src, 640, 526, 456, 114, 24, bpp);
            } else {
                int cur_x = 0;
                zc_raw_blit(out_buf, target_w, cur_x, b_y, v_src, 640, 0, 456, 124 + dw_l, 24, bpp);
                cur_x += 124 + dw_l;
                zc_raw_blit(out_buf, target_w, cur_x, b_y, v_src, 640, 124, 456, 196, 24, bpp);
                cur_x += 196;
                zc_raw_blit(out_buf, target_w, cur_x, b_y, v_src, 640, 320, 456, 206, 24, bpp);
                cur_x += 206;
                zc_raw_blit(out_buf, target_w, cur_x, b_y, v_src, 640, 526 - dw_r, 456, 114 + dw_r, 24, bpp);
            }
        } else {
            /* Compact / Sub-591 (480 <= W < 591) bottom border: Aztec motif at center */
            int rem_bot = target_w - 48 - 80;
            int side_l = rem_bot / 2;
            int side_r = rem_bot - side_l;
            int cur_x = 0;
            zc_raw_blit(out_buf, target_w, cur_x, b_y, v_src, 640, 0, 456, 24, 24, bpp);
            cur_x += 24;
            if (side_l > 0 && tiles[9].data) zc_raw_tile_h(out_buf, target_w, cur_x, b_y, tiles[9].data, 15, 24, side_l, bpp);
            cur_x += side_l;
            zc_raw_blit(out_buf, target_w, cur_x, b_y, v_src, 640, 280, 456, 80, 24, bpp);
            cur_x += 80;
            if (side_r > 0 && tiles[10].data) zc_raw_tile_h(out_buf, target_w, cur_x, b_y, tiles[10].data, 15, 24, side_r, bpp);
            cur_x += side_r;
            zc_raw_blit(out_buf, target_w, cur_x, b_y, v_src, 640, 616, 456, 24, 24, bpp);
        }

        /* 4. Top Bar & Buttons */
        if (target_w >= 591) {
            int extra_w = target_w - 800;
            int ba = 30, bb = 77, bc = 57, bd = 45;
            int add_a = 0, add_b = 0, add_c = 0, add_d = 0;

            if (extra_w >= 0) {
                add_a = (int)round(extra_w * 0.15);
                add_b = (int)round(extra_w * 0.35);
                add_c = (int)round(extra_w * 0.35);
                add_d = extra_w - add_a - add_b - add_c;
                ba += add_a;
                bb += add_b;
                bc += add_c;
                bd += add_d;
            } else {
                int s = -extra_w;
                int sha = (int)round(s * (30.0 / 209.0));
                int shb = (int)round(s * (77.0 / 209.0));
                int shc = (int)round(s * (57.0 / 209.0));
                ba = max(0, 30 - sha);
                bb = max(0, 77 - shb);
                bc = max(0, 57 - shc);
                bd = max(0, (target_w - 591) - ba - bb - bc);
            }

            int c1_w = 134;
            int c1_x = 0;
            int c2_w = 109;
            int c2_x = c1_x + c1_w + ba;
            int c3_w = 113;
            int c3_x = c2_x + c2_w + bb;
            int c4_w = 113;
            int c4_x = c3_x + c3_w + bc;
            int c5_w = 122;
            int c5_x = c4_x + c4_w + bd;

            /* Compartments */
            zc_raw_blit(out_buf, target_w, c1_x, 0, v_src, 640, 0,   0, c1_w, 42, bpp);
            zc_raw_blit(out_buf, target_w, c2_x, 0, v_src, 640, 133, 0, c2_w, 42, bpp);
            zc_raw_blit(out_buf, target_w, c3_x, 0, v_src, 640, 270, 0, c3_w, 42, bpp);
            zc_raw_blit(out_buf, target_w, c4_x, 0, v_src, 640, 390, 0, c4_w, 42, bpp);
            zc_raw_blit(out_buf, target_w, c5_x, 0, v_src, 640, 518, 0, c5_w, 42, bpp);

            /* Bridge A */
            int br_a_x = c1_x + c1_w;
            if (extra_w >= 0) {
                if (tiles[0].data) zc_raw_blit(out_buf, target_w, br_a_x, 0, tiles[0].data, 30, 0, 0, 30, 42, bpp);
                if (add_a > 0 && tiles[4].data) zc_raw_tile_h(out_buf, target_w, br_a_x + 30, 0, tiles[4].data, 15, 42, add_a, bpp);
            } else if (ba > 0 && tiles[0].data) {
                zc_raw_blit(out_buf, target_w, br_a_x, 0, tiles[0].data, 30, 0, 0, ba, 42, bpp);
            }

            /* Bridge B */
            int br_b_x = c2_x + c2_w;
            if (extra_w >= 0) {
                if (tiles[1].data) zc_raw_blit(out_buf, target_w, br_b_x, 0, tiles[1].data, 77, 0, 0, 77, 42, bpp);
                if (add_b > 0 && tiles[5].data) zc_raw_tile_h(out_buf, target_w, br_b_x + 77, 0, tiles[5].data, 26, 42, add_b, bpp);
            } else if (bb > 0 && tiles[1].data) {
                zc_raw_blit(out_buf, target_w, br_b_x, 0, tiles[1].data, 77, 0, 0, bb, 42, bpp);
            }

            /* Bridge C */
            int br_c_x = c3_x + c3_w;
            if (extra_w >= 0) {
                if (tiles[2].data) zc_raw_blit(out_buf, target_w, br_c_x, 0, tiles[2].data, 57, 0, 0, 57, 42, bpp);
                if (add_c > 0 && tiles[6].data) zc_raw_tile_h(out_buf, target_w, br_c_x + 57, 0, tiles[6].data, 26, 42, add_c, bpp);
            } else if (bc > 0 && tiles[2].data) {
                zc_raw_blit(out_buf, target_w, br_c_x, 0, tiles[2].data, 57, 0, 0, bc, 42, bpp);
            }

            /* Bridge D */
            int br_d_x = c4_x + c4_w;
            if (extra_w >= 0) {
                if (tiles[3].data) zc_raw_blit(out_buf, target_w, br_d_x, 0, tiles[3].data, 45, 0, 0, 45, 42, bpp);
                if (add_d > 0 && tiles[4].data) zc_raw_tile_h(out_buf, target_w, br_d_x + 45, 0, tiles[4].data, 15, 42, add_d, bpp);
            } else if (bd > 0 && tiles[3].data) {
                zc_raw_blit(out_buf, target_w, br_d_x, 0, tiles[3].data, 45, 0, 0, bd, 42, bpp);
            }
        } else {
            /* Compact / Sub-591 (480 <= W < 591): v0.6.2 smoothstep blend between trimmed compartments */
            int extra = target_w - 479;
            int ba = extra / 4;
            int bb = extra / 4;
            int bc = extra / 4;
            int bd = extra - ba - bb - bc;

            int cur_end = 0;
            zc_raw_blit(out_buf, target_w, 0, 0, v_src, 640, 0, 0, 126, 42, bpp);
            cur_end = 126;
            if (ba > 0 && tiles[4].data) zc_raw_tile_h(out_buf, target_w, cur_end, 0, tiles[4].data, 15, 42, ba, bpp);
            cur_end += ba;
            zc_raw_blend_seam(out_buf, target_w, cur_end - 7, 0, v_src, 640, 165, 0, 76, 42, 7, bpp);
            cur_end = cur_end - 7 + 76;
            if (bb > 0 && tiles[5].data) zc_raw_tile_h(out_buf, target_w, cur_end, 0, tiles[5].data, 26, 42, bb, bpp);
            cur_end += bb;
            zc_raw_blend_seam(out_buf, target_w, cur_end - 7, 0, v_src, 640, 260, 0, 121, 42, 7, bpp);
            cur_end = cur_end - 7 + 121;
            if (bc > 0 && tiles[5].data) zc_raw_tile_h(out_buf, target_w, cur_end, 0, tiles[5].data, 26, 42, bc, bpp);
            cur_end += bc;
            zc_raw_blend_seam(out_buf, target_w, cur_end - 7, 0, v_src, 640, 399, 0, 76, 42, 7, bpp);
            cur_end = cur_end - 7 + 76;
            if (bd > 0 && tiles[4].data) zc_raw_tile_h(out_buf, target_w, cur_end, 0, tiles[4].data, 15, 42, bd, bpp);
            cur_end += bd;
            zc_raw_blend_seam(out_buf, target_w, cur_end - 7, 0, v_src, 640, 532, 0, 108, 42, 7, bpp);
        }
    }

    /* 5. Clear inner window to solid black (0) */
    int inner_w = target_w - 48;
    int inner_h = target_h - 42 - 24;
    if (inner_w > 0 && inner_h > 0) {
        for (int y = 42; y < target_h - 24; ++y) {
            memset(out_rgb + (y * target_w + 24) * 3, 0, inner_w * 3);
            memset(out_mask + (y * target_w + 24), 0, inner_w);
        }
    }

    /* 6. Save generated menubar.jpg (quality 95) and _menubar.gif */
    char out_jpg[MAX_PATH], out_gif[MAX_PATH];
    snprintf(out_jpg, sizeof(out_jpg), "%s\\menubar.jpg", custom_dir);
    snprintf(out_gif, sizeof(out_gif), "%s\\_menubar.gif", custom_dir);

    GpBitmap *bmp_rgb = NULL;
    GdipCreateBitmapFromScan0(target_w, target_h, target_w * 3, 0x21808 /* 24bppRGB */, out_rgb, &bmp_rgb);
    if (bmp_rgb) {
        save_image_to_file((GpImage *)bmp_rgb, out_jpg, &CLSID_JPEG, 95);
        GdipDisposeImage((GpImage *)bmp_rgb);
    }

    uint8_t pal[256 * 3];
    for (int i = 0; i < 256; ++i) {
        pal[i * 3 + 0] = (uint8_t)i;
        pal[i * 3 + 1] = (uint8_t)i;
        pal[i * 3 + 2] = (uint8_t)i;
    }
    write_gif_indexed(out_gif, target_w, target_h, out_mask, pal, 256, -1);

    /* 7. Cleanup raw buffers */
    free(out_rgb);
    free(out_mask);
    if (raw_v_rgb.data) free(raw_v_rgb.data);
    if (raw_v_mask.data) free(raw_v_mask.data);
    for (int i = 0; i < 11; ++i) {
        if (raw_tiles_rgb[i].data) free(raw_tiles_rgb[i].data);
        if (raw_tiles_mask[i].data) free(raw_tiles_mask[i].data);
    }

    char log_buf[256];
    snprintf(log_buf, sizeof(log_buf), "  [OK] Procedurally reconstructed seamless menubar (%dx%d) in imagescustomres\\",
             target_w, target_h);
    if (logger) logger(log_buf);

    return true;
}

/* ========================================================================= */
/* 2. Scaled UI Asset Generation                                            */
/* ========================================================================= */
typedef struct {
    char rel_name[64];
    char full_path[MAX_PATH];
    int cols;
    int rows;
} ScaledAssetItem;

static void add_unique_scaled_asset(ScaledAssetItem *items, int *count, const char *rel_name, const char *full_path, int cols, int rows) {
    if (!rel_name || !full_path || !*rel_name || *count >= MAX_SCALED_ITEMS) return;
    for (int i = 0; i < *count; ++i) {
        if (_stricmp(items[i].rel_name, rel_name) == 0) return;
    }
    strncpy(items[*count].rel_name, rel_name, sizeof(items[*count].rel_name) - 1);
    strncpy(items[*count].full_path, full_path, sizeof(items[*count].full_path) - 1);
    items[*count].cols = (cols > 0) ? cols : 1;
    items[*count].rows = (rows > 0) ? rows : 1;
    (*count)++;
}

typedef struct {
    char lower[64];
    char real[64];
} DiskFileEntry;

static DiskFileEntry s_disk_files[1024];
static int s_disk_file_count = 0;

static void scan_disk_files(const char *img_dir) {
    s_disk_file_count = 0;
    char search[MAX_PATH];
    snprintf(search, sizeof(search), "%s\\*", img_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                if (s_disk_file_count < 1024) {
                    strncpy(s_disk_files[s_disk_file_count].real, fd.cFileName, 63);
                    s_disk_files[s_disk_file_count].real[63] = '\0';
                    strncpy(s_disk_files[s_disk_file_count].lower, fd.cFileName, 63);
                    s_disk_files[s_disk_file_count].lower[63] = '\0';
                    for (char *p = s_disk_files[s_disk_file_count].lower; *p; ++p) {
                        *p = (char)tolower((unsigned char)*p);
                    }
                    s_disk_file_count++;
                }
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
}

static bool resolve_img_file(const char *img_dir, const char *base_name, char *out_path, size_t out_len) {
    if (!img_dir || !base_name || !*base_name) return false;
    const char *exts[] = { ".jpg", ".gif", ".png" };

    for (int i = 0; i < 3; ++i) {
        char cand[128];
        snprintf(cand, sizeof(cand), "%s%s", base_name, exts[i]);
        char cand_lower[128];
        strncpy(cand_lower, cand, sizeof(cand_lower) - 1);
        cand_lower[sizeof(cand_lower) - 1] = '\0';
        for (char *p = cand_lower; *p; ++p) *p = (char)tolower((unsigned char)*p);

        for (int k = 0; k < s_disk_file_count; ++k) {
            if (strcmp(s_disk_files[k].lower, cand_lower) == 0) {
                snprintf(out_path, out_len, "%s\\%s", img_dir, s_disk_files[k].real);
                return true;
            }
        }
    }
    return false;
}

static bool is_blacklisted_for_customres(const char *name) {
    if (!name || !*name) return true;
    char lower[128];
    strncpy(lower, name, sizeof(lower) - 1);
    lower[sizeof(lower) - 1] = '\0';
    for (char *p = lower; *p; ++p) *p = (char)tolower((unsigned char)*p);

    if (strstr(lower, "ball") ||
        strstr(lower, "tut_title") ||
        strstr(lower, "cursor") ||
        strstr(lower, "tut_mouse") ||
        strcmp(lower, "_ballalpha") == 0 ||
        strcmp(lower, "ballalpha") == 0 ||
        strcmp(lower, "_ballshadow") == 0 ||
        strcmp(lower, "smallfrogonpad") == 0 ||
        strcmp(lower, "hatchback") == 0 ||
        strcmp(lower, "tongue") == 0 ||
        strcmp(lower, "eyeblink") == 0 ||
        strcmp(lower, "hole") == 0 ||
        strcmp(lower, "pitcover") == 0 ||
        strcmp(lower, "coin") == 0 ||
        strcmp(lower, "gauge") == 0 ||
        strcmp(lower, "gaugegreen") == 0 ||
        strcmp(lower, "toadlives") == 0) {
        return true;
    }
    return false;
}

bool zc_generate_scaled_ui_assets(const char *zuma_dir, int target_w, int target_h, bool full_game_mode, zc_log_fn logger) {
    if (!zc_image_scaler_init()) return false;
    if (!zuma_dir) return false;

    if (target_w < 480) target_w = 480;
    if (target_h < 320) target_h = 320;

    char img_dir[MAX_PATH];
    char custom_dir[MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s\\images", zuma_dir);
    snprintf(custom_dir, sizeof(custom_dir), "%s\\imagescustomres", zuma_dir);
    ensure_directory_exists(custom_dir);

    scan_disk_files(img_dir);

    double scale = min((double)target_w / 640.0, (double)target_h / 480.0);

    /* Read resources.xml and resources_extra.xml */
    char res_xml_path[MAX_PATH];
    snprintf(res_xml_path, sizeof(res_xml_path), "%s\\properties\\resources.xml", zuma_dir);
    FILE *f = fopen(res_xml_path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz1 = ftell(f);
    fseek(f, 0, SEEK_SET);

    char extra_xml_path[MAX_PATH];
    snprintf(extra_xml_path, sizeof(extra_xml_path), "%s\\properties\\resources_extra.xml", zuma_dir);
    FILE *f_ex = fopen(extra_xml_path, "rb");
    long sz2 = 0;
    if (f_ex) {
        fseek(f_ex, 0, SEEK_END);
        sz2 = ftell(f_ex);
        fseek(f_ex, 0, SEEK_SET);
    }

    char *xml_buf = (char *)malloc(sz1 + sz2 + 2);
    if (!xml_buf) {
        fclose(f);
        if (f_ex) fclose(f_ex);
        return false;
    }
    fread(xml_buf, 1, sz1, f);
    fclose(f);
    if (f_ex) {
        xml_buf[sz1] = '\n';
        fread(xml_buf + sz1 + 1, 1, sz2, f_ex);
        fclose(f_ex);
        xml_buf[sz1 + 1 + sz2] = '\0';
    } else {
        xml_buf[sz1] = '\0';
    }

    ScaledAssetItem items[MAX_SCALED_ITEMS];
    int item_count = 0;

    const char *target_groups[] = {
        "Init", "MainMenu", "AdventureScreen", "GauntletScreen", "HelpScreen", "MoreGames"
    };

    for (size_t g = 0; g < sizeof(target_groups) / sizeof(target_groups[0]); ++g) {
        char group_open[64];
        snprintf(group_open, sizeof(group_open), "<Resources id=\"%s\"", target_groups[g]);
        char *grp_cursor = xml_buf;
        while ((grp_cursor = strstr(grp_cursor, group_open)) != NULL) {
            char *p_grp_end = strstr(grp_cursor, "</Resources>");
            if (!p_grp_end) break;

            char *cursor = grp_cursor;
            while (cursor < p_grp_end) {
                char *p_img = strstr(cursor, "<Image ");
                if (!p_img || p_img >= p_grp_end) break;
                char *p_img_end = strstr(p_img, "/>");
                if (!p_img_end || p_img_end >= p_grp_end) break;

                /* Parse attributes */
                char tag[512];
                size_t tag_len = p_img_end - p_img;
                if (tag_len >= sizeof(tag)) tag_len = sizeof(tag) - 1;
                strncpy(tag, p_img, tag_len);
                tag[tag_len] = '\0';

                char path_val[64] = {0};
                char alpha_val[64] = {0};
                int cols = 1, rows = 1;

                char *p_path = strstr(tag, "path=\"");
                if (p_path) {
                    sscanf(p_path + 6, "%63[^\"]", path_val);
                }
                char *p_alpha = strstr(tag, "alphaimage=\"");
                if (!p_alpha) p_alpha = strstr(tag, "alphagrid=\"");
                if (p_alpha) {
                    char *q = strchr(p_alpha, '"');
                    if (q) sscanf(q + 1, "%63[^\"]", alpha_val);
                }
                char *p_cols = strstr(tag, "cols=");
                if (p_cols) {
                    if (p_cols[5] == '"') cols = atoi(p_cols + 6);
                    else cols = atoi(p_cols + 5);
                }
                char *p_rows = strstr(tag, "rows=");
                if (p_rows) {
                    if (p_rows[5] == '"') rows = atoi(p_rows + 6);
                    else rows = atoi(p_rows + 5);
                }

                const char *names[2] = { path_val, alpha_val };
                for (int n = 0; n < 2; ++n) {
                    if (!names[n][0] || is_blacklisted_for_customres(names[n])) continue;
                    if (full_game_mode && zc_fullgame_is_overridden_customres(names[n])) continue;
                    if (full_game_mode &&
                        zc_fullgame_is_overridden_customres("mmbutton") &&
                        (_stricmp(names[n], "mmarcadebutton") == 0 ||
                         _stricmp(names[n], "mmgauntletbutton") == 0 ||
                         _stricmp(names[n], "mmoptionsbutton") == 0)) {
                        continue;
                    }

                    char resolved[MAX_PATH];
                    if (resolve_img_file(img_dir, names[n], resolved, sizeof(resolved))) {
                        char *bname = strrchr(resolved, '\\');
                        if (!bname) bname = strrchr(resolved, '/');
                        bname = bname ? bname + 1 : resolved;
                        add_unique_scaled_asset(items, &item_count, bname, resolved, cols, rows);
                    }

                    /* Also check for underscore alpha mask: _<name>.(gif|jpg|png) */
                    char mask_name[128];
                    snprintf(mask_name, sizeof(mask_name), "_%s", names[n]);
                    if (resolve_img_file(img_dir, mask_name, resolved, sizeof(resolved))) {
                        char *bname = strrchr(resolved, '\\');
                        if (!bname) bname = strrchr(resolved, '/');
                        bname = bname ? bname + 1 : resolved;
                        add_unique_scaled_asset(items, &item_count, bname, resolved, cols, rows);
                    }

                    /* Also check for trailing underscore mask: <name>_.(gif|jpg|png) */
                    snprintf(mask_name, sizeof(mask_name), "%s_", names[n]);
                    if (resolve_img_file(img_dir, mask_name, resolved, sizeof(resolved))) {
                        char *bname = strrchr(resolved, '\\');
                        if (!bname) bname = strrchr(resolved, '/');
                        bname = bname ? bname + 1 : resolved;
                        add_unique_scaled_asset(items, &item_count, bname, resolved, cols, rows);
                    }
                }

                cursor = p_img_end + 2;
            }

            grp_cursor = p_grp_end + 12;
        }
    }

    free(xml_buf);

    /* Add standalone fullscreen backgrounds and frames */
    const char *extra_bases[] = {
        "mmsunglow", "_mmsunglow",
        "happyending", "_happyending",
        "nebula1"
    };
    for (size_t i = 0; i < sizeof(extra_bases) / sizeof(extra_bases[0]); ++i) {
        if (full_game_mode && zc_fullgame_is_overridden_customres(extra_bases[i])) continue;
        char resolved[MAX_PATH];
        if (resolve_img_file(img_dir, extra_bases[i], resolved, sizeof(resolved))) {
            char *bname = strrchr(resolved, '\\');
            if (!bname) bname = strrchr(resolved, '/');
            bname = bname ? bname + 1 : resolved;
            add_unique_scaled_asset(items, &item_count, bname, resolved, 1, 1);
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
        if (full_game_mode && zc_fullgame_is_overridden_customres(ach_ui_assets[i].stem)) continue;
        char resolved[MAX_PATH];
        if (resolve_img_file(img_dir, ach_ui_assets[i].stem, resolved, sizeof(resolved))) {
            char *bname = strrchr(resolved, '\\');
            if (!bname) bname = strrchr(resolved, '/');
            bname = bname ? bname + 1 : resolved;
            add_unique_scaled_asset(items, &item_count, bname, resolved, ach_ui_assets[i].cols, ach_ui_assets[i].rows);
        }
    }

    int scaled_success = 0;
    for (int i = 0; i < item_count; ++i) {
        if (full_game_mode && zc_fullgame_is_overridden_customres(items[i].rel_name)) continue;
        GpImage *src = load_image_from_file(items[i].full_path);
        if (!src) continue;

        UINT orig_w = 0, orig_h = 0;
        GdipGetImageWidth(src, &orig_w);
        GdipGetImageHeight(src, &orig_h);
        if (orig_w == 0 || orig_h == 0) {
            GdipDisposeImage(src);
            continue;
        }

        int c = items[i].cols;
        int r = items[i].rows;

        /* Adjust columns for known button frames */
        char lower[128];
        strncpy(lower, items[i].rel_name, sizeof(lower) - 1);
        lower[sizeof(lower) - 1] = '\0';
        for (char *p = lower; *p; ++p) *p = (char)tolower((unsigned char)*p);

        if (c == 1) {
            if (strstr(lower, "advdoor5")) c = 3;
            else if (strstr(lower, "door")) c = 4;
            else if (strstr(lower, "moregamesbutton")) c = 6;
            else if (strstr(lower, "button")) {
                if (orig_w % 4 == 0 && orig_w % 3 != 0) c = 4;
                else if (orig_w % 3 == 0) c = 3;
            }
        }

        double frame_w = (double)orig_w / (double)c;
        double frame_h = (double)orig_h / (double)r;
        int new_frame_w = py_round(frame_w * scale);
        int new_frame_h = py_round(frame_h * scale);
        if (new_frame_w < 1) new_frame_w = 1;
        if (new_frame_h < 1) new_frame_h = 1;
        int new_w = new_frame_w * c;
        int new_h = new_frame_h * r;

        if (strstr(lower, "nebula1")) {
            new_w = target_w;
            new_h = py_round((double)orig_h * ((double)target_w / (double)orig_w));
            if (new_h < target_h) new_h = target_h;
        } else if (((double)orig_w / (double)orig_h) > 1.35 && c == 1 && r == 1) {
            double src_ar = (double)orig_w / (double)orig_h;
            new_w = py_round(new_h * src_ar);
            if (new_w > target_w) new_w = target_w;
            if (new_w < 1) new_w = 1;
        }

        /* Create target bitmap: 32bppARGB (0x26200A) for alpha/transparency, 24bppRGB (0x21808) for JPG */
        bool is_jpg = (strstr(lower, ".jpg") != NULL || strstr(lower, ".jpeg") != NULL);
        int pixel_format = is_jpg ? 0x21808 : 0x26200A;

        GpBitmap *dst = NULL;
        GdipCreateBitmapFromScan0(new_w, new_h, 0, pixel_format, NULL, &dst);
        if (!dst) {
            GdipDisposeImage(src);
            continue;
        }

        GpGraphics *gfx = NULL;
        GdipGetImageGraphicsContext((GpImage *)dst, &gfx);
        GdipSetInterpolationMode(gfx, 7); /* HighQualityBicubic */
        GdipSetPixelOffsetMode(gfx, 2);   /* HighQuality */

        GdipDrawImageRectRectI(gfx, src, 0, 0, new_w, new_h, 0, 0, (INT)orig_w, (INT)orig_h, 2 /* UnitPixel */, NULL, NULL, NULL);

        char out_path[MAX_PATH];
        snprintf(out_path, sizeof(out_path), "%s\\%s", custom_dir, items[i].rel_name);

        bool save_ok = false;
        if (is_jpg) {
            save_ok = save_image_to_file((GpImage *)dst, out_path, &CLSID_JPEG, 95);
        } else if (strstr(lower, ".gif")) {
            bool is_mask = (items[i].rel_name[0] == '_');
            save_ok = save_gif_from_bitmap(dst, out_path, is_mask);
        } else {
            save_ok = save_image_to_file((GpImage *)dst, out_path, &CLSID_PNG, 0);
        }

        if (save_ok) {
            scaled_success++;
        }

        GdipDeleteGraphics(gfx);
        GdipDisposeImage((GpImage *)dst);
        GdipDisposeImage(src);
    }

    char log_buf[256];
    snprintf(log_buf, sizeof(log_buf), "  [OK] Successfully scaled and deployed %d menu UI assets to imagescustomres\\", scaled_success);
    if (logger) logger(log_buf);

    return true;
}

/* ========================================================================= */
/* 3. Pure Mathematical Asset Generation (Zero Baked Pre-requisites)        */
/* ========================================================================= */
static BYTE round_half_to_even(double x) {
    if (x <= 0.0) return 0;
    if (x >= 255.0) return 255;
    double floor_x = floor(x);
    double diff = x - floor_x;
    if (diff > 0.5) return (BYTE)(floor_x + 1.0);
    if (diff < 0.5) return (BYTE)floor_x;
    long long int_part = (long long)floor_x;
    if (int_part % 2 == 0) return (BYTE)int_part;
    return (BYTE)(int_part + 1);
}

static void affine_color_transform(BYTE r, BYTE g, BYTE b, const char *dst_col, BYTE *ro, BYTE *go, BYTE *bo) {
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
            out_rd = 1.314 * lum;
            out_gd = 0.918 * lum;
            out_bd = 0.563 * lum;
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
    *ro = (BYTE)(out_r + 0.5f);
    *go = (BYTE)(out_g + 0.5f);
    *bo = (BYTE)(out_b + 0.5f);
}

#include "zc_color_tables.h"

static void zc_lut_transform_exact(BYTE r, BYTE g, BYTE b, const char *table_name, const char *dst_col, BYTE *ro, BYTE *go, BYTE *bo) {
    size_t count = 0;
    const ZcColorLutEntry *lut = zc_get_color_lut(table_name, &count);
    if (lut && count > 0) {
        for (size_t i = 0; i < count; ++i) {
            if (lut[i].sr == r && lut[i].sg == g && lut[i].sb == b) {
                *ro = lut[i].dr;
                *go = lut[i].dg;
                *bo = lut[i].db;
                return;
            }
        }
    }
    affine_color_transform(r, g, b, dst_col, ro, go, bo);
}

static void zc_lut_transform_nearest(BYTE r, BYTE g, BYTE b, const char *table_name, const char *dst_col, BYTE *ro, BYTE *go, BYTE *bo) {
    size_t count = 0;
    const ZcColorLutEntry *lut = zc_get_color_lut(table_name, &count);
    if (lut && count > 0) {
        for (size_t i = 0; i < count; ++i) {
            if (lut[i].sr == r && lut[i].sg == g && lut[i].sb == b) {
                *ro = lut[i].dr;
                *go = lut[i].dg;
                *bo = lut[i].db;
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
            if (d < min_dist) {
                min_dist = d;
                best_idx = i;
            }
        }
        if (min_dist <= 2500) {
            *ro = lut[best_idx].dr;
            *go = lut[best_idx].dg;
            *bo = lut[best_idx].db;
            return;
        }
    }
    affine_color_transform(r, g, b, dst_col, ro, go, bo);
}

static double zc_clamp01(double x) {
    if (x < 0.0) return 0.0;
    if (x > 1.0) return 1.0;
    return x;
}

static BYTE zc_clamp_u8(double x) {
    if (x <= 0.0) return 0;
    if (x >= 255.0) return 255;
    int v = (int)(x + 0.5);
    return (BYTE)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

static double zc_smoothstep(double e0, double e1, double x) {
    double t = zc_clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0 - 2.0 * t);
}

static void zc_rgb_to_hsv(BYTE r, BYTE g, BYTE b, double *h_deg, double *s, double *v) {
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

static void zc_hsv_to_rgb(double h_deg, double s, double v, BYTE *ro, BYTE *go, BYTE *bo) {
    if (s <= 0.0) {
        BYTE v8 = zc_clamp_u8(v * 255.0);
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
    *ro = zc_clamp_u8(rr * 255.0);
    *go = zc_clamp_u8(gg * 255.0);
    *bo = zc_clamp_u8(bb * 255.0);
}

static void zc_hsv_jcb_transform(BYTE r, BYTE g, BYTE b, const char *dst_col, bool is_light,
                                 BYTE *ro, BYTE *go, BYTE *bo) {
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
    zc_rgb_to_hsv(r, g, b, &h_s, &s_s, &v_s);
    (void)h_s;

    if (is_light) {
        double c = zc_clamp01(s_s / 0.52);
        double h_out = h_body + (h_spec - h_body) * (1.0 - c) * 0.4;
        double s_out = zc_clamp01(s_body * pow(c, 0.80) * 0.82);
        double v_base = v_scale + 0.18;
        if (v_base < 0.58) v_base = 0.58;
        if (v_base > 1.0)  v_base = 1.0;
        double v_out = zc_clamp01(v_base + (1.0 - v_base) * (1.0 - c));
        zc_hsv_to_rgb(h_out, s_out, v_out, ro, go, bo);
        return;
    }

    double c = zc_clamp01(s_s / s_ref);
    double spec_t = zc_smoothstep(0.88, 1.0, v_s) * (1.0 - 0.65 * c * c);
    double icon_w = zc_smoothstep(0.74, 0.99, v_s) * zc_smoothstep(0.50, 0.05, c);
    double h_out = h_body + (h_spec - h_body) * zc_smoothstep(0.88, 1.0, v_s);
    double s_target = s_body + (s_spec - s_body) * spec_t;
    double s_out = zc_clamp01(s_target * pow(c, s_gam) * (1.0 - 0.82 * icon_w));
    double v_body = v_scale * pow(v_s, v_gam);
    double v_out = zc_clamp01(v_body + (v_s - v_body) * (icon_w * (0.52 + w_lift) + spec_t * w_lift));
    zc_hsv_to_rgb(h_out, s_out, v_out, ro, go, bo);
}

static void zc_dot_dark_navy_transform(BYTE r, BYTE g, BYTE b, BYTE *ro, BYTE *go, BYTE *bo) {
    double h_s, s_s, v_s;
    zc_rgb_to_hsv(r, g, b, &h_s, &s_s, &v_s);
    (void)h_s;
    BYTE minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double w = (double)minc / 255.0;
    double c = zc_clamp01(s_s / 0.77);
    double vb = zc_clamp01(0.44 * pow(v_s, 1.75));
    double sb = zc_clamp01(0.91 * pow(c, 0.35));
    /* H = 232 deg -> sector 3 (f = 52/60) */
    double br = vb * (1.0 - sb);
    double bg = vb * (1.0 - sb * (52.0 / 60.0));
    double bb = vb;
    double sp = 0.76 * pow(w, 1.7);
    *ro = zc_clamp_u8(zc_clamp01(br + sp * 0.88) * 255.0);
    *go = zc_clamp_u8(zc_clamp01(bg + sp * 0.93) * 255.0);
    *bo = zc_clamp_u8(zc_clamp01(bb + sp * 1.00) * 255.0);
}

static void zc_dot_dark_black_transform(BYTE r, BYTE g, BYTE b, BYTE *ro, BYTE *go, BYTE *bo) {
    double h_s, s_s, v_s;
    zc_rgb_to_hsv(r, g, b, &h_s, &s_s, &v_s);
    (void)h_s;
    (void)s_s;
    BYTE minc = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double w = (double)minc / 255.0;
    double vb = 0.19 * pow(v_s, 2.15);
    double sp = 0.74 * pow(w, 1.7);
    BYTE v8 = zc_clamp_u8(zc_clamp01(vb + sp) * 255.0);
    *ro = v8; *go = v8; *bo = v8;
}

bool zc_generate_dialog_button_locked(const char *target_zuma_dir, zc_log_fn logger) {
    if (!zc_image_scaler_init()) return false;
    char img_dir[MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s\\images", target_zuma_dir);

    char v_jpg[MAX_PATH], v_gif[MAX_PATH], dst_jpg[MAX_PATH], dst_gif[MAX_PATH];
    snprintf(v_jpg, sizeof(v_jpg), "%s\\DialogButton.jpg", img_dir);
    snprintf(v_gif, sizeof(v_gif), "%s\\_Dialogbutton.gif", img_dir);
    snprintf(dst_jpg, sizeof(dst_jpg), "%s\\DialogButtonLocked.jpg", img_dir);
    snprintf(dst_gif, sizeof(dst_gif), "%s\\_Dialogbuttonlocked.gif", img_dir);

    if (GetFileAttributesA(v_jpg) == INVALID_FILE_ATTRIBUTES) {
        snprintf(v_jpg, sizeof(v_jpg), "%s\\Dialogbutton.jpg", img_dir);
    }
    if (GetFileAttributesA(v_gif) == INVALID_FILE_ATTRIBUTES) {
        snprintf(v_gif, sizeof(v_gif), "%s\\_dialogbutton.gif", img_dir);
    }

    if (GetFileAttributesA(v_gif) != INVALID_FILE_ATTRIBUTES) {
        CopyFileA(v_gif, dst_gif, FALSE);
    }

    GpImage *src = load_image_from_file(v_jpg);
    if (!src) return false;

    UINT w = 0, h = 0;
    GdipGetImageWidth(src, &w);
    GdipGetImageHeight(src, &h);
    if (w == 0 || h == 0) {
        GdipDisposeImage(src);
        return false;
    }

    GpBitmap *dst = NULL;
    GdipCreateBitmapFromScan0((INT)w, (INT)h, 0, 0x0026200A /* 32bppARGB */, NULL, &dst);
    if (!dst) {
        GdipDisposeImage(src);
        return false;
    }

    GpGraphics *gfx = NULL;
    GdipGetImageGraphicsContext((GpImage *)dst, &gfx);
    GdipDrawImageRectRectI(gfx, src, 0, 0, (INT)w, (INT)h, 0, 0, (INT)w, (INT)h, 2, NULL, NULL, NULL);
    GdipDeleteGraphics(gfx);
    GdipDisposeImage(src);

    for (UINT y = 0; y < h; ++y) {
        for (UINT x = 0; x < w; ++x) {
            ARGB c = 0;
            GdipBitmapGetPixel(dst, (INT)x, (INT)y, &c);
            BYTE a = (BYTE)((c >> 24) & 0xFF);
            BYTE r = (BYTE)((c >> 16) & 0xFF);
            BYTE g = (BYTE)((c >> 8) & 0xFF);
            BYTE b = (BYTE)(c & 0xFF);
            float gray = 1.85f * (float)r - 0.15f * (float)g - 0.65f * (float)b;
            if (gray < 0.0f) gray = 0.0f;
            if (gray > 255.0f) gray = 255.0f;
            BYTE val = (BYTE)gray;
            ARGB out_c = ((ARGB)a << 24) | ((ARGB)val << 16) | ((ARGB)val << 8) | val;
            GdipBitmapSetPixel(dst, (INT)x, (INT)y, out_c);
        }
    }

    save_image_to_file((GpImage *)dst, dst_jpg, &CLSID_JPEG, 95);
    GdipDisposeImage((GpImage *)dst);

    if (logger) logger("  [OK] Mathematically generated DialogButtonLocked.jpg & _Dialogbuttonlocked.gif");
    return true;
}

bool zc_generate_advtemple5_tut(const char *target_zuma_dir, zc_log_fn logger) {
    if (!zc_image_scaler_init()) return false;
    char img_dir[MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s\\images", target_zuma_dir);

    char temple_path[MAX_PATH], door_path[MAX_PATH], dst_path[MAX_PATH];
    snprintf(temple_path, sizeof(temple_path), "%s\\advtemple5.jpg", img_dir);
    snprintf(door_path, sizeof(door_path), "%s\\advdoor5.jpg", img_dir);
    snprintf(dst_path, sizeof(dst_path), "%s\\advtemple5_tut.jpg", img_dir);

    GpImage *temple = load_image_from_file(temple_path);
    GpImage *door = load_image_from_file(door_path);
    if (!temple || !door) {
        if (temple) GdipDisposeImage(temple);
        if (door) GdipDisposeImage(door);
        return false;
    }

    GpBitmap *comp = NULL;
    GdipCreateBitmapFromScan0(330, 99, 0, 0x0026200A /* 32bppARGB */, NULL, &comp);
    if (!comp) {
        GdipDisposeImage(temple);
        GdipDisposeImage(door);
        return false;
    }

    GpGraphics *g_comp = NULL;
    GdipGetImageGraphicsContext((GpImage *)comp, &g_comp);
    GdipDrawImageRectRectI(g_comp, temple, 0, 0, 330, 99, 0, 0, 330, 99, 2, NULL, NULL, NULL);
    /* Cel 1 of advdoor5 is at src x=64, y=0, w=64, h=50; draw onto temple at (165, 28) */
    GdipDrawImageRectRectI(g_comp, door, 165, 28, 64, 50, 64, 0, 64, 50, 2, NULL, NULL, NULL);
    GdipDeleteGraphics(g_comp);

    /* Resize cropped area (x: 87..307, w: 220, h: 99) to (190, 75) */
    GpBitmap *final_bmp = NULL;
    GdipCreateBitmapFromScan0(190, 75, 0, 0x0026200A, NULL, &final_bmp);
    if (final_bmp) {
        GpGraphics *g_final = NULL;
        GdipGetImageGraphicsContext((GpImage *)final_bmp, &g_final);
        GdipSetInterpolationMode(g_final, 7 /* HighQualityBicubic */);
        GdipDrawImageRectRectI(g_final, (GpImage *)comp, 0, 0, 190, 75, 87, 0, 220, 99, 2, NULL, NULL, NULL);
        GdipDeleteGraphics(g_final);

        save_image_to_file((GpImage *)final_bmp, dst_path, &CLSID_JPEG, 95);
        GdipDisposeImage((GpImage *)final_bmp);
    }

    GdipDisposeImage((GpImage *)comp);
    GdipDisposeImage(temple);
    GdipDisposeImage(door);

    if (logger) logger("  [OK] Mathematically generated advtemple5_tut.jpg (190x75)");
    return true;
}

bool zc_generate_badotz_extra(const char *target_zuma_dir, zc_log_fn logger) {
    char img_dir[MAX_PATH], dst_path[MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s\\images", target_zuma_dir);
    snprintf(dst_path, sizeof(dst_path), "%s\\baDotz_extra.gif", img_dir);

    if (!zc_image_scaler_init()) return false;
    char dotz_path[MAX_PATH];
    snprintf(dotz_path, sizeof(dotz_path), "%s\\baDotz.gif", img_dir);

    GpImage *src_dotz = load_image_from_file(dotz_path);
    if (!src_dotz) return false;

    UINT orig_w = 0, orig_h = 0;
    GdipGetImageWidth(src_dotz, &orig_w);
    GdipGetImageHeight(src_dotz, &orig_h);
    if (orig_w == 0 || orig_h == 0) {
        GdipDisposeImage(src_dotz);
        return false;
    }

    UINT w_dot = orig_h;
    if (orig_w >= 11 * orig_h && orig_w % 11 == 0) {
        GdipDisposeImage(src_dotz);
        CopyFileA(dotz_path, dst_path, FALSE);
        return true;
    }

    UINT base_w = 6 * w_dot;
    UINT total_w = 6 * w_dot;
    UINT total_h = orig_h;

    // Pure-delta: write ONLY the 6 extra dots (Orange..Brown) into baDotz_extra.gif;
    // baDotz.gif stays untouched for cols 0..5 and zumaextracolor.dll stitches at runtime.
    uint8_t *base_rgb = (uint8_t *)calloc(base_w * total_h * 3, 1);
    uint8_t *out_rgb = (uint8_t *)calloc(total_w * total_h * 3, 1);
    if (!base_rgb || !out_rgb) {
        free(base_rgb);
        free(out_rgb);
        GdipDisposeImage(src_dotz);
        return false;
    }

    // Extract 24bpp RGB from src_dotz (first 6 dots)
    GpBitmapData bd_src;
    GpRect rc_src = { 0, 0, (INT)base_w, (INT)total_h };
    if (GdipBitmapLockBits((GpBitmap *)src_dotz, &rc_src, 1, 0x0026200A /* 32bppARGB */, &bd_src) == 0) {
        for (UINT y = 0; y < total_h; ++y) {
            const uint32_t *row_src = (const uint32_t *)((const uint8_t *)bd_src.Scan0 + y * bd_src.Stride);
            for (UINT x = 0; x < base_w; ++x) {
                uint32_t c = row_src[x];
                size_t idx = (y * base_w + x) * 3;
                base_rgb[idx + 0] = (uint8_t)((c >> 16) & 0xFF);
                base_rgb[idx + 1] = (uint8_t)((c >> 8) & 0xFF);
                base_rgb[idx + 2] = (uint8_t)(c & 0xFF);
            }
        }
        GdipBitmapUnlockBits((GpBitmap *)src_dotz, &bd_src);
    }
    GdipDisposeImage(src_dotz);

    // Transform extra dots 0..5 (Orange..Brown) from base_rgb
    static const struct {
        UINT src_dot_idx;
        const char *table_name;
        const char *col_name;
        int mode; /* 0 = LUT, 1 = JCB HSV, 2 = dark navy, 3 = dark black */
    } map[6] = {
        { 1, "baDotz_Dot2_to_Dot7_Orange", "Orange", 1 },
        { 0, "baDotz_Dot1_to_Dot8_Navy",   "Navy",   2 },
        { 0, "baDotz_Dot1_to_Dot9_Cyan",   "Cyan",   1 },
        { 3, "baDotz_Dot4_to_Dot10_Black", "Black",  3 },
        { 1, "baDotz_Dot2_to_Dot11_Cream", "Cream",  1 },
        { 4, "baDotz_Dot5_to_Dot12_Brown", "Brown",  0 }
    };

    for (int k = 0; k < 6; ++k) {
        UINT src_start_x = map[k].src_dot_idx * w_dot;
        UINT dst_start_x = k * w_dot;
        const char *tbl = map[k].table_name;
        const char *col = map[k].col_name;
        int mode = map[k].mode;

        for (UINT y = 0; y < total_h; ++y) {
            for (UINT x = 0; x < w_dot; ++x) {
                size_t s_idx = (y * base_w + (src_start_x + x)) * 3;
                size_t d_idx = (y * total_w + (dst_start_x + x)) * 3;
                BYTE r = base_rgb[s_idx + 0];
                BYTE g = base_rgb[s_idx + 1];
                BYTE b = base_rgb[s_idx + 2];
                BYTE ro, go, bo;
                if (mode == 1) {
                    zc_hsv_jcb_transform(r, g, b, col, false, &ro, &go, &bo);
                } else if (mode == 2) {
                    zc_dot_dark_navy_transform(r, g, b, &ro, &go, &bo);
                } else if (mode == 3) {
                    zc_dot_dark_black_transform(r, g, b, &ro, &go, &bo);
                } else {
                    zc_lut_transform_nearest(r, g, b, tbl, col, &ro, &go, &bo);
                }
                out_rgb[d_idx + 0] = ro;
                out_rgb[d_idx + 1] = go;
                out_rgb[d_idx + 2] = bo;
            }
        }
    }
    free(base_rgb);

    // Build palette of unique colors without any loss
    uint8_t pal[768] = {0};
    int pal_count = 0;
    size_t num_pixels = total_w * total_h;
    uint8_t *indices = (uint8_t *)malloc(num_pixels);
    if (!indices) {
        free(out_rgb);
        return false;
    }

    bool overflow = false;
    for (size_t i = 0; i < num_pixels; ++i) {
        uint8_t r = out_rgb[i * 3 + 0];
        uint8_t g = out_rgb[i * 3 + 1];
        uint8_t b = out_rgb[i * 3 + 2];
        int found = -1;
        for (int p = 0; p < pal_count; ++p) {
            if (pal[p * 3 + 0] == r && pal[p * 3 + 1] == g && pal[p * 3 + 2] == b) {
                found = p;
                break;
            }
        }
        if (found >= 0) {
            indices[i] = (uint8_t)found;
        } else {
            if (pal_count < 256) {
                pal[pal_count * 3 + 0] = r;
                pal[pal_count * 3 + 1] = g;
                pal[pal_count * 3 + 2] = b;
                indices[i] = (uint8_t)pal_count;
                pal_count++;
            } else {
                overflow = true;
                break;
            }
        }
    }

    if (overflow) {
        // Fallback to quantize_median_cut with ARGB buffer
        uint32_t *argb_buf = (uint32_t *)malloc(num_pixels * sizeof(uint32_t));
        if (argb_buf) {
            for (size_t i = 0; i < num_pixels; ++i) {
                argb_buf[i] = 0xFF000000 | ((uint32_t)out_rgb[i*3] << 16) | ((uint32_t)out_rgb[i*3+1] << 8) | out_rgb[i*3+2];
            }
            pal_count = quantize_median_cut(argb_buf, (int)num_pixels, indices, pal, 256);
            free(argb_buf);
        }
    }

    write_gif_indexed(dst_path, (int)total_w, (int)total_h, indices, pal, pal_count > 0 ? pal_count : 256, -1);
    free(indices);
    free(out_rgb);

    if (logger) logger("  [OK] Generated baDotz_extra.gif via exact mathematical color shifting (6 extra dots, pure delta, clean no-dither)");
    return true;
}

static bool generate_single_gif_palette_shift(
    const char *src_file,
    const char *dst_file,
    const char *table_name,
    const char *dst_col,
    bool is_ball,
    bool is_light,
    bool use_jcb_hsv
) {
    FILE *f_in = fopen(src_file, "rb");
    if (!f_in) return false;
    fseek(f_in, 0, SEEK_END);
    long sz = ftell(f_in);
    fseek(f_in, 0, SEEK_SET);
    if (sz < 16) { fclose(f_in); return false; }

    unsigned char *buf = (unsigned char *)malloc(sz);
    if (!buf) { fclose(f_in); return false; }
    if (fread(buf, 1, sz, f_in) != (size_t)sz) {
        free(buf);
        fclose(f_in);
        return false;
    }
    fclose(f_in);

    if (memcmp(buf, "GIF", 3) != 0) { free(buf); return false; }

    unsigned char packed = buf[10];
    bool has_gct = (packed & 0x80) != 0;
    if (has_gct) {
        int color_count = 1 << ((packed & 7) + 1);
        unsigned char *pal = &buf[13];

        int bg_idx = -1;
        if (!is_ball) {
            // Powerup sprite: read top-left pixel (0,0) index to protect transparent background
            GpImage *img = load_image_from_file(src_file);
            if (img) {
                GpBitmapData bd;
                GpRect rc = { 0, 0, 1, 1 };
                if (GdipBitmapLockBits((GpBitmap *)img, &rc, 1, 0x00030803 /* PixelFormat8bppIndexed */, &bd) == 0) {
                    bg_idx = (int)(*(const uint8_t *)bd.Scan0);
                    GdipBitmapUnlockBits((GpBitmap *)img, &bd);
                }
                GdipDisposeImage(img);
            }
            if (bg_idx < 0) bg_idx = buf[11];
        }

        for (int i = 0; i < color_count; ++i) {
            if (!is_ball && i == bg_idx) continue;
            if (!is_ball && strcmp(dst_col, "Brown") == 0 && pal[i * 3] == 0 && pal[i * 3 + 1] == 0 && pal[i * 3 + 2] == 0) {
                continue;
            }
            BYTE ro, go, bo;
            if (is_ball) {
                if (strcmp(dst_col, "Brown") == 0 && (i == 255 || (pal[i * 3] < 2 && pal[i * 3 + 1] < 2 && pal[i * 3 + 2] < 2))) {
                    ro = 0; go = 0; bo = 0;
                } else {
                    zc_lut_transform_exact(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2], table_name, dst_col, &ro, &go, &bo);
                }
            } else if (use_jcb_hsv) {
                zc_hsv_jcb_transform(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2], dst_col, is_light, &ro, &go, &bo);
            } else {
                zc_lut_transform_nearest(pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2], table_name, dst_col, &ro, &go, &bo);
            }
            pal[i * 3] = ro;
            pal[i * 3 + 1] = go;
            pal[i * 3 + 2] = bo;
        }
    }

    FILE *f_out = fopen(dst_file, "wb");
    if (!f_out) { free(buf); return false; }
    fwrite(buf, 1, sz, f_out);
    fclose(f_out);
    free(buf);
    return true;
}

bool zc_generate_powerups(const char *target_zuma_dir, const bool *comp_checked, zc_log_fn logger) {
    char img_dir[MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s\\images", target_zuma_dir);

    static const struct {
        const char *dst_col;
        const char *src_col;
        bool use_jcb_hsv;
    } pairs[6] = {
        { "Orange", "Yellow", true  },
        { "Navy",   "Yellow", false },
        { "Cyan",   "Blue",   true  },
        { "Black",  "Green",  false },
        { "Cream",  "Yellow", true  },
        { "Brown",  "Black",  false }
    };
    static const char *types[5] = { "Accuracy", "Backwards", "Bomb", "Light", "Slow" };
    static const int comp_map[6][5] = {
        { 24, 29, 34, 39, 44 },    /* Orange */
        { 23, 28, 33, 38, 43 },    /* Navy   */
        { 22, 27, 32, 37, 42 },    /* Cyan   */
        { 20, 25, 30, 35, 40 },    /* Black  */
        { 21, 26, 31, 36, 41 },    /* Cream  */
        { 125, 126, 127, 128, 129 } /* Brown  */
    };

    int count = 0;
    for (int p = 0; p < 6; ++p) {
        for (int t = 0; t < 5; ++t) {
            int cidx = comp_map[p][t];
            if (comp_checked && !comp_checked[cidx]) continue;
            char src_path[MAX_PATH], dst_path[MAX_PATH], tbl_name[128];
            snprintf(src_path, sizeof(src_path), "%s\\ba%s%s.gif", img_dir, types[t], pairs[p].src_col);
            snprintf(dst_path, sizeof(dst_path), "%s\\ba%s%s.gif", img_dir, types[t], pairs[p].dst_col);
            snprintf(tbl_name, sizeof(tbl_name), "ba%s_%s_to_%s", types[t], pairs[p].src_col, pairs[p].dst_col);
            bool is_light = (strcmp(types[t], "Light") == 0);
            if (generate_single_gif_palette_shift(src_path, dst_path, tbl_name, pairs[p].dst_col,
                                                  false, is_light, pairs[p].use_jcb_hsv)) {
                count++;
            }
        }
    }

    if (logger) {
        char buf[256];
        snprintf(buf, sizeof(buf), "  [OK] Generated %d extra-color powerup sprites via LUT in images\\", count);
        logger(buf);
    }
    return true;
}

bool zc_generate_legacy_balls(const char *target_zuma_dir, const bool *comp_checked, zc_log_fn logger) {
    char img_dir[MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s\\images", target_zuma_dir);

    static const struct {
        const char *dst_col;
        const char *src_col;
        int comp_idx;
    } pairs[6] = {
        { "Orange", "Blue",   18 },
        { "Navy",   "Yellow", 17 },
        { "Cyan",   "Red",    16 },
        { "Black",  "Green",  14 },
        { "Cream",  "White",  15 },
        { "Brown",  "Black",  124 }
    };

    int count = 0;
    for (int p = 0; p < 6; ++p) {
        if (pairs[p].comp_idx >= 0 && comp_checked && !comp_checked[pairs[p].comp_idx]) continue;
        char src_path[MAX_PATH], dst_path[MAX_PATH], tbl_name[128];
        snprintf(src_path, sizeof(src_path), "%s\\baBall%s.gif", img_dir, pairs[p].src_col);
        snprintf(dst_path, sizeof(dst_path), "%s\\baBall%s.gif", img_dir, pairs[p].dst_col);
        snprintf(tbl_name, sizeof(tbl_name), "baBall_%s_to_%s", pairs[p].src_col, pairs[p].dst_col);
        if (generate_single_gif_palette_shift(src_path, dst_path, tbl_name, pairs[p].dst_col, true, false, false)) {
            count++;
        }
    }

    if (logger) {
        char buf[256];
        snprintf(buf, sizeof(buf), "  [OK] Generated %d legacy algorithmic balls via exact LUT in images\\", count);
        logger(buf);
    }
    return true;
}

bool zc_generate_procedural_retail_assets(const char *target_zuma_dir, const bool *comp_checked, zc_log_fn logger) {
    if (!target_zuma_dir || !zc_image_scaler_init()) return false;
    char img_dir[MAX_PATH], dst_p[MAX_PATH], dst_m[MAX_PATH];
    snprintf(img_dir, sizeof(img_dir), "%s\\images", target_zuma_dir);

    /* A3: tut_mouse_m.jpg */
    if (!comp_checked || comp_checked[51]) {
        ZcRawBuffer tr = {0};
        if (win_load_raw_file(img_dir, "tut_mouse_r.jpg", false, &tr) && tr.w >= 40 && tr.h >= 29) {
            uint8_t *out_tm = (uint8_t *)malloc((size_t)tr.w * (size_t)tr.h * 3u);
            if (out_tm) {
                if (zc_proc_generate_tut_mouse_m(tr.data, tr.w, tr.h, out_tm)) {
                    snprintf(dst_p, sizeof(dst_p), "%s\\tut_mouse_m.jpg", img_dir);
                    if (win_save_rgb24_jpeg(dst_p, tr.w, tr.h, out_tm, 95) && logger) {
                        logger("  [OK] Procedurally synthesized images\\tut_mouse_m.jpg");
                    }
                }
                free(out_tm);
            }
        }
        free(tr.data);
    }

    /* A2: helpfront_dev.jpg, _helpfront_dev.gif, helpback_dev.jpg */
    if (!comp_checked || comp_checked[49] || comp_checked[50]) {
        ZcRawBuffer hf = {0}, hfa = {0}, hb = {0};
        if (win_load_raw_file(img_dir, "helpfront.jpg", false, &hf) && hf.w == 640 && hf.h == 480 &&
            win_load_raw_file(img_dir, "_helpfront.gif", true, &hfa) && hfa.w == 640 && hfa.h == 480 &&
            win_load_raw_file(img_dir, "helpback.jpg", false, &hb) && hb.w == 618 && hb.h == 363) {
            uint8_t *out_hf = (uint8_t *)malloc(640u * 480u * 3u);
            uint8_t *out_hfa = (uint8_t *)malloc(640u * 480u);
            uint8_t *out_hb = (uint8_t *)malloc(618u * 363u * 3u);
            if (out_hf && out_hfa && out_hb &&
                zc_proc_generate_help_dev(hf.data, hfa.data, hb.data, out_hf, out_hfa, out_hb)) {
                if (!comp_checked || comp_checked[50]) {
                    snprintf(dst_p, sizeof(dst_p), "%s\\helpfront_dev.jpg", img_dir);
                    snprintf(dst_m, sizeof(dst_m), "%s\\_helpfront_dev.gif", img_dir);
                    win_save_rgb24_jpeg(dst_p, 640, 480, out_hf, 95);
                    win_save_gray8_gif(dst_m, 640, 480, out_hfa);
                    if (logger) logger("  [OK] Procedurally synthesized helpfront_dev.jpg & _helpfront_dev.gif");
                }
                if (!comp_checked || comp_checked[49]) {
                    snprintf(dst_p, sizeof(dst_p), "%s\\helpback_dev.jpg", img_dir);
                    win_save_rgb24_jpeg(dst_p, 618, 363, out_hb, 95);
                    if (logger) logger("  [OK] Procedurally synthesized images\\helpback_dev.jpg");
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
        ZcRawBuffer r_bufs[11] = {0}, a_bufs[4] = {0};
        bool ok_r = true, ok_a = true;
        for (int i = 0; i < 11; ++i) {
            if (!win_load_raw_file(img_dir, rgb_names[i], false, &r_bufs[i])) ok_r = false;
        }
        if (need_t5) {
            for (int i = 0; i < 4; ++i) {
                if (!win_load_raw_file(img_dir, a_names[i], true, &a_bufs[i])) ok_a = false;
            }
            if (ok_r && ok_a) {
                ZcProcImg r_imgs[11], a_imgs[4];
                for (int i = 0; i < 11; ++i) { r_imgs[i].w = r_bufs[i].w; r_imgs[i].h = r_bufs[i].h; r_imgs[i].data = r_bufs[i].data; }
                for (int i = 0; i < 4; ++i)  { a_imgs[i].w = a_bufs[i].w; a_imgs[i].h = a_bufs[i].h; a_imgs[i].data = a_bufs[i].data; }
                uint8_t *out_t5 = (uint8_t *)malloc(391u * 100u * 3u);
                uint8_t *out_t5a = (uint8_t *)malloc(391u * 100u);
                if (out_t5 && out_t5a && zc_proc_generate_advtemple5(r_imgs, 11, a_imgs, 4, out_t5, out_t5a)) {
                    snprintf(dst_p, sizeof(dst_p), "%s\\advtemple5.jpg", img_dir);
                    snprintf(dst_m, sizeof(dst_m), "%s\\_advtemple5.gif", img_dir);
                    win_save_rgb24_jpeg(dst_p, 391, 100, out_t5, 95);
                    win_save_gray8_gif(dst_m, 391, 100, out_t5a);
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
                snprintf(dst_p, sizeof(dst_p), "%s\\advdoor5.jpg", img_dir);
                win_save_rgb24_jpeg(dst_p, 192, 50, out_d5, 95);
                if (logger) logger("  [OK] Procedurally synthesized images\\advdoor5.jpg");
            }
            free(out_d5);
        }
        for (int i = 0; i < 11; ++i) free(r_bufs[i].data);
        for (int i = 0; i < 4; ++i)  free(a_bufs[i].data);
    }

    /* C-proc: outscreen.jpg (480x160 3-theme pure Perlin temple stone strip) */
    if (!comp_checked || comp_checked[53]) {
        ZcRawBuffer hb = {0}, hf = {0}, mb = {0}, at1 = {0}, basym = {0};
        if (win_load_raw_file(img_dir, "helpback.jpg",   false, &hb)  &&
            win_load_raw_file(img_dir, "helpfront.jpg",  false, &hf)  &&
            win_load_raw_file(img_dir, "Menubar.jpg",    false, &mb)  &&
            win_load_raw_file(img_dir, "advtemple1.jpg", false, &at1)) {
            bool has_sym = win_load_raw_file(img_dir, "_baSymbol.jpg", false, &basym) &&
                           basym.w >= 384 && basym.h >= 32;
            ZcProcImg img_hb  = { hb.w,    hb.h,    hb.data };
            ZcProcImg img_hf  = { hf.w,    hf.h,    hf.data };
            ZcProcImg img_mb  = { mb.w,    mb.h,    mb.data };
            ZcProcImg img_at1 = { at1.w,   at1.h,   at1.data };
            ZcProcImg img_sym = { basym.w, basym.h, basym.data };
            uint8_t *out_os = (uint8_t *)malloc(480u * 160u * 3u);
            if (out_os && zc_proc_generate_outscreen_strip(
                    &img_hb, &img_hf, &img_mb, &img_at1,
                    has_sym ? &img_sym : NULL, out_os)) {
                snprintf(dst_p, sizeof(dst_p), "%s\\outscreen.jpg", img_dir);
                if (win_save_rgb24_jpeg(dst_p, 480, 160, out_os, 94) && logger) {
                    logger("  [OK] Procedurally synthesized 3-theme images\\outscreen.jpg (480x160 Perlin stone)");
                }
            }
            free(out_os);
        }
        free(hb.data); free(hf.data); free(mb.data); free(at1.data); free(basym.data);
    }

    /* Achievements & Trophies 12 pure-retail assets (index 144: zumaachievement.dll) */
    if (!comp_checked || comp_checked[144]) {
        /* Inline Windows callback adapters via static helper pointers */
        extern bool zc_win_ach_synth(const char *target_dir, const char *img_dir, zc_log_fn logger);
        zc_win_ach_synth(target_zuma_dir, img_dir, logger);
    }

    return true;
}

static bool win_save_rgba32_png(const char *path, int w, int h, const uint8_t *rgba) {
    int stride = w * 4;
    uint8_t *bgra = (uint8_t *)malloc((size_t)stride * (size_t)h);
    if (!bgra) return false;
    size_t np = (size_t)w * (size_t)h;
    for (size_t i = 0; i < np; ++i) {
        bgra[i * 4u + 0] = rgba[i * 4u + 2];
        bgra[i * 4u + 1] = rgba[i * 4u + 1];
        bgra[i * 4u + 2] = rgba[i * 4u + 0];
        bgra[i * 4u + 3] = rgba[i * 4u + 3];
    }
    GpBitmap *bmp = NULL;
    bool ok = false;
    if (GdipCreateBitmapFromScan0(w, h, stride, 0x26200A /* PixelFormat32bppARGB */, bgra, &bmp) == 0 && bmp) {
        ok = save_image_to_file((GpImage *)bmp, path, &CLSID_PNG, 0);
        GdipDisposeImage((GpImage *)bmp);
    }
    free(bgra);
    return ok;
}

typedef struct {
    const char *zuma_dir;
    const char *img_dir;
} ZcWinAchCtx;

static bool zc_win_ach_load_any(void *ctx, const char *rel_path, bool is_gray, ZcProcBuf *out) {
    const ZcWinAchCtx *c = (const ZcWinAchCtx *)ctx;
    char full_path[MAX_PATH];
    snprintf(full_path, sizeof(full_path), "%s\\%s", c->zuma_dir, rel_path);
    for (char *p = full_path; *p; ++p) {
        if (*p == '/') *p = '\\';
    }
    GpImage *img = load_image_from_file(full_path);
    if (!img) return false;
    ZcRawBuffer raw = { 0, 0, NULL };
    bool ok = is_gray ? zc_load_raw_mask((GpBitmap *)img, &raw) : zc_load_raw_24bpp((GpBitmap *)img, &raw);
    GdipDisposeImage(img);
    if (ok && !is_gray) zc_swap_rb_24bpp(raw.data, raw.w * raw.h);
    if (!ok) return false;
    out->w = raw.w; out->h = raw.h; out->data = raw.data;
    return true;
}

static bool zc_win_ach_load_rgb(void *ctx, const char *rel_path, ZcProcBuf *out) {
    return zc_win_ach_load_any(ctx, rel_path, false, out);
}
static bool zc_win_ach_load_gray(void *ctx, const char *rel_path, ZcProcBuf *out) {
    return zc_win_ach_load_any(ctx, rel_path, true, out);
}
static bool zc_win_ach_save_jpg(void *ctx, const char *filename, int w, int h, const uint8_t *rgb, int q) {
    const ZcWinAchCtx *c = (const ZcWinAchCtx *)ctx;
    char dst[MAX_PATH];
    snprintf(dst, sizeof(dst), "%s\\%s", c->img_dir, filename);
    return win_save_rgb24_jpeg(dst, w, h, rgb, q);
}
static bool zc_win_ach_save_png(void *ctx, const char *filename, int w, int h, const uint8_t *rgba) {
    const ZcWinAchCtx *c = (const ZcWinAchCtx *)ctx;
    char dst[MAX_PATH];
    snprintf(dst, sizeof(dst), "%s\\%s", c->img_dir, filename);
    /* Do not emit a procedural .png over an existing handcrafted .jpg/.webp (avoids mask mismatch) */
    const char *dot = strrchr(filename, '.');
    if (dot && _stricmp(dot, ".png") == 0) {
        size_t slen = (size_t)(dot - filename);
        if (slen < 120) {
            char stem[128], alt[MAX_PATH];
            memcpy(stem, filename, slen);
            stem[slen] = '\0';
            snprintf(alt, sizeof(alt), "%s\\%s.jpg", c->img_dir, stem);
            bool has_alt = (GetFileAttributesA(alt) != INVALID_FILE_ATTRIBUTES);
            if (!has_alt) {
                snprintf(alt, sizeof(alt), "%s\\%s.webp", c->img_dir, stem);
                has_alt = (GetFileAttributesA(alt) != INVALID_FILE_ATTRIBUTES);
            }
            if (has_alt) {
                DeleteFileA(dst);
                return true;
            }
        }
    }
    return win_save_rgba32_png(dst, w, h, rgba);
}

bool zc_win_ach_synth(const char *target_dir, const char *img_dir, zc_log_fn logger) {
    ZcWinAchCtx ctx = { target_dir, img_dir };
    ZcAchIoCallbacks io = {
        &ctx, zc_win_ach_load_rgb, zc_win_ach_load_gray, zc_win_ach_save_jpg, zc_win_ach_save_png
    };
    return zc_ach_synthesize_all_assets(&io, logger);
}
