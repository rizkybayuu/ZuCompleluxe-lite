#ifndef ZAC_JPEG_WRITER_H
#define ZAC_JPEG_WRITER_H

#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/*
 * Zero-dependency baseline JPEG encoder (JFIF APP0, 4:4:4 YCbCr, Annex K
 * quantization & Huffman tables). Buffers encoded output in memory and writes
 * through Win32 CreateFileA/WriteFile so it works identically on Windows and
 * inside the Linux native runtime (including COMDLG32.DLL save-dialog paths).
 */

typedef struct {
    uint8_t *data;
    size_t   len;
    size_t   cap;
    int      oom;
    uint32_t bitbuf;
    int      bitcnt;
} ZacJpegBuf;

static void zac_jpg_put_byte(ZacJpegBuf *jb, uint8_t b)
{
    if (jb->oom) return;
    if (jb->len + 2u > jb->cap) {
        size_t ncap = jb->cap ? (jb->cap * 2u) : 65536u;
        uint8_t *nd = (uint8_t *)realloc(jb->data, ncap);
        if (!nd) { jb->oom = 1; return; }
        jb->data = nd;
        jb->cap = ncap;
    }
    jb->data[jb->len++] = b;
}

static void zac_jpg_put_bytes(ZacJpegBuf *jb, const uint8_t *src, size_t n)
{
    for (size_t i = 0; i < n; ++i) zac_jpg_put_byte(jb, src[i]);
}

static void zac_jpg_put_be16(ZacJpegBuf *jb, uint16_t v)
{
    zac_jpg_put_byte(jb, (uint8_t)((v >> 8) & 0xFFu));
    zac_jpg_put_byte(jb, (uint8_t)(v & 0xFFu));
}

static void zac_jpg_put_bits(ZacJpegBuf *jb, uint32_t code, int nbits)
{
    if (nbits <= 0 || jb->oom) return;
    jb->bitbuf = (jb->bitbuf << nbits) | (code & ((1u << nbits) - 1u));
    jb->bitcnt += nbits;
    while (jb->bitcnt >= 8) {
        jb->bitcnt -= 8;
        uint8_t b = (uint8_t)((jb->bitbuf >> jb->bitcnt) & 0xFFu);
        zac_jpg_put_byte(jb, b);
        if (b == 0xFFu) zac_jpg_put_byte(jb, 0x00u);
    }
}

static void zac_jpg_flush_bits(ZacJpegBuf *jb)
{
    if (jb->bitcnt > 0) {
        int pad = 8 - jb->bitcnt;
        zac_jpg_put_bits(jb, (1u << pad) - 1u, pad);
    }
    jb->bitbuf = 0;
    jb->bitcnt = 0;
}

typedef struct {
    uint16_t code[256];
    uint8_t  len[256];
} ZacJpegHuff;

static void zac_jpg_build_huff(const uint8_t bits[16], const uint8_t *vals, ZacJpegHuff *out)
{
    memset(out, 0, sizeof(*out));
    uint32_t code = 0;
    int idx = 0;
    for (int l = 1; l <= 16; ++l) {
        for (int j = 0; j < bits[l - 1]; ++j) {
            uint8_t sym = vals[idx++];
            out->code[sym] = (uint16_t)code;
            out->len[sym]  = (uint8_t)l;
            code++;
        }
        code <<= 1;
    }
}

static int zac_jpg_cat_bits(int val, uint32_t *out_bits)
{
    if (val == 0) { *out_bits = 0; return 0; }
    int av = (val < 0) ? -val : val;
    int n = 0;
    while (av > 0) { n++; av >>= 1; }
    *out_bits = (val < 0) ? (uint32_t)(val + (1 << n) - 1) : (uint32_t)val;
    return n;
}

static void zac_jpg_fdct_1d(const float in[8], float out[8])
{
    static const float c[8][8] = {
        { 0.35355339f,  0.35355339f,  0.35355339f,  0.35355339f,  0.35355339f,  0.35355339f,  0.35355339f,  0.35355339f },
        { 0.49039264f,  0.41573481f,  0.27778512f,  0.09754516f, -0.09754516f, -0.27778512f, -0.41573481f, -0.49039264f },
        { 0.46193977f,  0.19134172f, -0.19134172f, -0.46193977f, -0.46193977f, -0.19134172f,  0.19134172f,  0.46193977f },
        { 0.41573481f, -0.09754516f, -0.49039264f, -0.27778512f,  0.27778512f,  0.49039264f,  0.09754516f, -0.41573481f },
        { 0.35355339f, -0.35355339f, -0.35355339f,  0.35355339f,  0.35355339f, -0.35355339f, -0.35355339f,  0.35355339f },
        { 0.27778512f, -0.49039264f,  0.09754516f,  0.41573481f, -0.41573481f, -0.09754516f,  0.49039264f, -0.27778512f },
        { 0.19134172f, -0.46193977f,  0.46193977f, -0.19134172f, -0.19134172f,  0.46193977f, -0.46193977f,  0.19134172f },
        { 0.09754516f, -0.27778512f,  0.41573481f, -0.49039264f,  0.49039264f, -0.41573481f,  0.27778512f, -0.09754516f }
    };
    for (int u = 0; u < 8; ++u) {
        out[u] = in[0] * c[u][0] + in[1] * c[u][1] + in[2] * c[u][2] + in[3] * c[u][3]
               + in[4] * c[u][4] + in[5] * c[u][5] + in[6] * c[u][6] + in[7] * c[u][7];
    }
}

static void zac_jpg_encode_du(ZacJpegBuf *jb, const float block[64], const float inv_q_zz[64],
                              const ZacJpegHuff *h_dc, const ZacJpegHuff *h_ac, int *io_prev_dc)
{
    static const uint8_t k_zz[64] = {
         0,  1,  5,  6, 14, 15, 27, 28,
         2,  4,  7, 13, 16, 26, 29, 42,
         3,  8, 12, 17, 25, 30, 41, 43,
         9, 11, 18, 24, 31, 40, 44, 53,
        10, 19, 23, 32, 39, 45, 52, 54,
        20, 22, 33, 38, 46, 51, 55, 60,
        21, 34, 37, 47, 50, 56, 59, 61,
        35, 36, 48, 49, 57, 58, 62, 63
    };

    float tmp[64], dct[64];
    for (int r = 0; r < 8; ++r) {
        zac_jpg_fdct_1d(&block[r * 8], &tmp[r * 8]);
    }
    for (int c = 0; c < 8; ++c) {
        float col_in[8], col_out[8];
        for (int r = 0; r < 8; ++r) col_in[r] = tmp[r * 8 + c];
        zac_jpg_fdct_1d(col_in, col_out);
        for (int r = 0; r < 8; ++r) dct[k_zz[r * 8 + c]] = col_out[r];
    }

    int q[64];
    for (int i = 0; i < 64; ++i) {
        float v = dct[i] * inv_q_zz[i];
        q[i] = (v >= 0.0f) ? (int)(v + 0.5f) : (int)(v - 0.5f);
    }

    /* DC differential */
    int diff = q[0] - *io_prev_dc;
    *io_prev_dc = q[0];
    uint32_t mbits = 0;
    int ssss = zac_jpg_cat_bits(diff, &mbits);
    zac_jpg_put_bits(jb, h_dc->code[ssss], h_dc->len[ssss]);
    if (ssss > 0) zac_jpg_put_bits(jb, mbits, ssss);

    /* AC run-length */
    int end_nz = 63;
    while (end_nz > 0 && q[end_nz] == 0) end_nz--;
    int i = 1;
    while (i <= end_nz) {
        int zrun = 0;
        while (i <= end_nz && q[i] == 0) { zrun++; i++; }
        while (zrun >= 16) {
            zac_jpg_put_bits(jb, h_ac->code[0xF0], h_ac->len[0xF0]); /* ZRL */
            zrun -= 16;
        }
        int val = q[i++];
        int cat = zac_jpg_cat_bits(val, &mbits);
        uint8_t sym = (uint8_t)((zrun << 4) | cat);
        zac_jpg_put_bits(jb, h_ac->code[sym], h_ac->len[sym]);
        zac_jpg_put_bits(jb, mbits, cat);
    }
    if (end_nz < 63) {
        zac_jpg_put_bits(jb, h_ac->code[0x00], h_ac->len[0x00]); /* EOB */
    }
}

static int zac_write_jpeg_rgb(const char *path, const uint8_t *rgb_top_down, int w, int h, int quality)
{
    if (!path || !path[0] || !rgb_top_down || w <= 0 || h <= 0) return 0;
    if (quality < 1) quality = 1;
    if (quality > 100) quality = 100;

    static const uint8_t k_q_luma[64] = {
        16, 11, 10, 16,  24,  40,  51,  61,
        12, 12, 14, 19,  26,  58,  60,  55,
        14, 13, 16, 24,  40,  57,  69,  56,
        14, 17, 22, 29,  51,  87,  80,  62,
        18, 22, 37, 56,  68, 109, 103,  77,
        24, 35, 55, 64,  81, 104, 113,  92,
        49, 64, 78, 87, 103, 121, 120, 101,
        72, 92, 95, 98, 112, 100, 103,  99
    };
    static const uint8_t k_q_chroma[64] = {
        17, 18, 24, 47, 99, 99, 99, 99,
        18, 21, 26, 66, 99, 99, 99, 99,
        24, 26, 56, 99, 99, 99, 99, 99,
        47, 66, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99,
        99, 99, 99, 99, 99, 99, 99, 99
    };
    static const uint8_t k_zz[64] = {
         0,  1,  5,  6, 14, 15, 27, 28,
         2,  4,  7, 13, 16, 26, 29, 42,
         3,  8, 12, 17, 25, 30, 41, 43,
         9, 11, 18, 24, 31, 40, 44, 53,
        10, 19, 23, 32, 39, 45, 52, 54,
        20, 22, 33, 38, 46, 51, 55, 60,
        21, 34, 37, 47, 50, 56, 59, 61,
        35, 36, 48, 49, 57, 58, 62, 63
    };
    static const uint8_t k_dc_luma_bits[16] = { 0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0 };
    static const uint8_t k_dc_luma_vals[12] = { 0,1,2,3,4,5,6,7,8,9,10,11 };
    static const uint8_t k_dc_chr_bits[16]  = { 0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0 };
    static const uint8_t k_dc_chr_vals[12]  = { 0,1,2,3,4,5,6,7,8,9,10,11 };
    static const uint8_t k_ac_luma_bits[16] = { 0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,0x7D };
    static const uint8_t k_ac_luma_vals[162] = {
        0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
        0x22,0x71,0x14,0x32,0x81,0x91,0xA1,0x08,0x23,0x42,0xB1,0xC1,0x15,0x52,0xD1,0xF0,
        0x24,0x33,0x62,0x72,0x82,0x09,0x0A,0x16,0x17,0x18,0x19,0x1A,0x25,0x26,0x27,0x28,
        0x29,0x2A,0x34,0x35,0x36,0x37,0x38,0x39,0x3A,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
        0x4A,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
        0x6A,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
        0x8A,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9A,0xA2,0xA3,0xA4,0xA5,0xA6,0xA7,
        0xA8,0xA9,0xAA,0xB2,0xB3,0xB4,0xB5,0xB6,0xB7,0xB8,0xB9,0xBA,0xC2,0xC3,0xC4,0xC5,
        0xC6,0xC7,0xC8,0xC9,0xCA,0xD2,0xD3,0xD4,0xD5,0xD6,0xD7,0xD8,0xD9,0xDA,0xE1,0xE2,
        0xE3,0xE4,0xE5,0xE6,0xE7,0xE8,0xE9,0xEA,0xF1,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7,0xF8,
        0xF9,0xFA
    };
    static const uint8_t k_ac_chr_bits[16]  = { 0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,0x77 };
    static const uint8_t k_ac_chr_vals[162] = {
        0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,
        0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xA1,0xB1,0xC1,0x09,0x23,0x33,0x52,0xF0,
        0x15,0x62,0x72,0xD1,0x0A,0x16,0x24,0x34,0xE1,0x25,0xF1,0x17,0x18,0x19,0x1A,0x26,
        0x27,0x28,0x29,0x2A,0x35,0x36,0x37,0x38,0x39,0x3A,0x43,0x44,0x45,0x46,0x47,0x48,
        0x49,0x4A,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A,0x63,0x64,0x65,0x66,0x67,0x68,
        0x69,0x6A,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0x82,0x83,0x84,0x85,0x86,0x87,
        0x88,0x89,0x8A,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9A,0xA2,0xA3,0xA4,0xA5,
        0xA6,0xA7,0xA8,0xA9,0xAA,0xB2,0xB3,0xB4,0xB5,0xB6,0xB7,0xB8,0xB9,0xBA,0xC2,0xC3,
        0xC4,0xC5,0xC6,0xC7,0xC8,0xC9,0xCA,0xD2,0xD3,0xD4,0xD5,0xD6,0xD7,0xD8,0xD9,0xDA,
        0xE2,0xE3,0xE4,0xE5,0xE6,0xE7,0xE8,0xE9,0xEA,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7,0xF8,
        0xF9,0xFA
    };

    int scale_q = (quality < 50) ? (5000 / quality) : (200 - quality * 2);
    uint8_t ql_zz[64], qc_zz[64];
    float inv_ql_zz[64], inv_qc_zz[64];
    for (int i = 0; i < 64; ++i) {
        int lv = (k_q_luma[i] * scale_q + 50) / 100;
        int cv = (k_q_chroma[i] * scale_q + 50) / 100;
        if (lv < 1) lv = 1; else if (lv > 255) lv = 255;
        if (cv < 1) cv = 1; else if (cv > 255) cv = 255;
        ql_zz[k_zz[i]] = (uint8_t)lv;
        qc_zz[k_zz[i]] = (uint8_t)cv;
        inv_ql_zz[k_zz[i]] = 1.0f / (float)lv;
        inv_qc_zz[k_zz[i]] = 1.0f / (float)cv;
    }

    ZacJpegHuff h_dc_l, h_dc_c, h_ac_l, h_ac_c;
    zac_jpg_build_huff(k_dc_luma_bits, k_dc_luma_vals, &h_dc_l);
    zac_jpg_build_huff(k_dc_chr_bits,  k_dc_chr_vals,  &h_dc_c);
    zac_jpg_build_huff(k_ac_luma_bits, k_ac_luma_vals, &h_ac_l);
    zac_jpg_build_huff(k_ac_chr_bits,  k_ac_chr_vals,  &h_ac_c);

    ZacJpegBuf jb;
    memset(&jb, 0, sizeof(jb));
    jb.cap = (size_t)w * (size_t)h / 2u + 16384u;
    jb.data = (uint8_t *)malloc(jb.cap);
    if (!jb.data) return 0;

    /* SOI + JFIF APP0 */
    zac_jpg_put_be16(&jb, 0xFFD8u);
    zac_jpg_put_be16(&jb, 0xFFE0u);
    zac_jpg_put_be16(&jb, 16u);
    static const uint8_t k_jfif[14] = { 'J','F','I','F',0, 1,1, 0, 0,1, 0,1, 0,0 };
    zac_jpg_put_bytes(&jb, k_jfif, sizeof(k_jfif));

    /* DQT (0=luma, 1=chroma) */
    zac_jpg_put_be16(&jb, 0xFFDBu);
    zac_jpg_put_be16(&jb, 67u);
    zac_jpg_put_byte(&jb, 0x00u);
    zac_jpg_put_bytes(&jb, ql_zz, 64u);

    zac_jpg_put_be16(&jb, 0xFFDBu);
    zac_jpg_put_be16(&jb, 67u);
    zac_jpg_put_byte(&jb, 0x01u);
    zac_jpg_put_bytes(&jb, qc_zz, 64u);

    /* SOF0 (Baseline DCT, 4:4:4 YCbCr 1x1 sampling for crisp text edges) */
    zac_jpg_put_be16(&jb, 0xFFC0u);
    zac_jpg_put_be16(&jb, 17u);
    zac_jpg_put_byte(&jb, 8u);
    zac_jpg_put_be16(&jb, (uint16_t)h);
    zac_jpg_put_be16(&jb, (uint16_t)w);
    zac_jpg_put_byte(&jb, 3u);
    zac_jpg_put_byte(&jb, 1u); zac_jpg_put_byte(&jb, 0x11u); zac_jpg_put_byte(&jb, 0u);
    zac_jpg_put_byte(&jb, 2u); zac_jpg_put_byte(&jb, 0x11u); zac_jpg_put_byte(&jb, 1u);
    zac_jpg_put_byte(&jb, 3u); zac_jpg_put_byte(&jb, 0x11u); zac_jpg_put_byte(&jb, 1u);

    /* DHT */
    zac_jpg_put_be16(&jb, 0xFFC4u); zac_jpg_put_be16(&jb, 2u + 1u + 16u + 12u);
    zac_jpg_put_byte(&jb, 0x00u); zac_jpg_put_bytes(&jb, k_dc_luma_bits, 16u); zac_jpg_put_bytes(&jb, k_dc_luma_vals, 12u);
    zac_jpg_put_be16(&jb, 0xFFC4u); zac_jpg_put_be16(&jb, 2u + 1u + 16u + 12u);
    zac_jpg_put_byte(&jb, 0x01u); zac_jpg_put_bytes(&jb, k_dc_chr_bits, 16u);  zac_jpg_put_bytes(&jb, k_dc_chr_vals, 12u);
    zac_jpg_put_be16(&jb, 0xFFC4u); zac_jpg_put_be16(&jb, 2u + 1u + 16u + 162u);
    zac_jpg_put_byte(&jb, 0x10u); zac_jpg_put_bytes(&jb, k_ac_luma_bits, 16u); zac_jpg_put_bytes(&jb, k_ac_luma_vals, 162u);
    zac_jpg_put_be16(&jb, 0xFFC4u); zac_jpg_put_be16(&jb, 2u + 1u + 16u + 162u);
    zac_jpg_put_byte(&jb, 0x11u); zac_jpg_put_bytes(&jb, k_ac_chr_bits, 16u);  zac_jpg_put_bytes(&jb, k_ac_chr_vals, 162u);

    /* SOS */
    zac_jpg_put_be16(&jb, 0xFFDAu);
    zac_jpg_put_be16(&jb, 12u);
    zac_jpg_put_byte(&jb, 3u);
    zac_jpg_put_byte(&jb, 1u); zac_jpg_put_byte(&jb, 0x00u);
    zac_jpg_put_byte(&jb, 2u); zac_jpg_put_byte(&jb, 0x11u);
    zac_jpg_put_byte(&jb, 3u); zac_jpg_put_byte(&jb, 0x11u);
    zac_jpg_put_byte(&jb, 0u); zac_jpg_put_byte(&jb, 63u); zac_jpg_put_byte(&jb, 0u);

    /* Encode 8x8 MCUs (clamp edges for non-multiple-of-8 height like 675) */
    int prev_y = 0, prev_cb = 0, prev_cr = 0;
    float blk_y[64], blk_cb[64], blk_cr[64];
    for (int by = 0; by < h; by += 8) {
        for (int bx = 0; bx < w; bx += 8) {
            for (int dy = 0; dy < 8; ++dy) {
                int yy = (by + dy < h) ? (by + dy) : (h - 1);
                const uint8_t *row = rgb_top_down + (size_t)yy * (size_t)w * 3u;
                for (int dx = 0; dx < 8; ++dx) {
                    int xx = (bx + dx < w) ? (bx + dx) : (w - 1);
                    float r = (float)row[xx * 3 + 0];
                    float g = (float)row[xx * 3 + 1];
                    float b = (float)row[xx * 3 + 2];
                    int k = dy * 8 + dx;
                    blk_y[k]  =  0.299f    * r + 0.587f    * g + 0.114f    * b - 128.0f;
                    blk_cb[k] = -0.168736f * r - 0.331264f * g + 0.5f      * b;
                    blk_cr[k] =  0.5f      * r - 0.418688f * g - 0.081312f * b;
                }
            }
            zac_jpg_encode_du(&jb, blk_y,  inv_ql_zz, &h_dc_l, &h_ac_l, &prev_y);
            zac_jpg_encode_du(&jb, blk_cb, inv_qc_zz, &h_dc_c, &h_ac_c, &prev_cb);
            zac_jpg_encode_du(&jb, blk_cr, inv_qc_zz, &h_dc_c, &h_ac_c, &prev_cr);
        }
    }

    zac_jpg_flush_bits(&jb);
    zac_jpg_put_be16(&jb, 0xFFD9u); /* EOI */

    int total = 0;
    if (!jb.oom && jb.len > 0) {
        HANDLE hf = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hf != INVALID_HANDLE_VALUE) {
            DWORD off = 0;
            int ok = 1;
            while (off < (DWORD)jb.len) {
                DWORD chunk = (DWORD)jb.len - off;
                DWORD wr = 0;
                if (!WriteFile(hf, jb.data + off, chunk, &wr, NULL) || wr == 0) { ok = 0; break; }
                off += wr;
            }
            CloseHandle(hf);
            if (ok && off == (DWORD)jb.len) total = (int)jb.len;
        }
    }
    free(jb.data);
    return total;
}

#endif /* ZAC_JPEG_WRITER_H */
