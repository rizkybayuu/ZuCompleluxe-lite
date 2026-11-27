#include "zc_ico_extract.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t rd32s(const uint8_t *p) {
    return (int32_t)rd32(p);
}

static void wr32_be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static uint32_t rd32_be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int read_entire_file(const char *path, uint8_t **out_buf, size_t *out_len) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return -2;
    }
    long sz = ftell(fp);
    if (sz <= 0) {
        fclose(fp);
        return -3;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return -4;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(fp);
        return -5;
    }
    size_t got = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    if (got != (size_t)sz) {
        free(buf);
        return -6;
    }
    *out_buf = buf;
    *out_len = got;
    return 0;
}

static int write_entire_file(const char *path, const uint8_t *buf, size_t len) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return -1;
    size_t put = fwrite(buf, 1, len, fp);
    int rc = fclose(fp);
    return (put == len && rc == 0) ? 0 : -2;
}

static int is_png_blob(const uint8_t *data, size_t len) {
    static const uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    return len >= 24 && memcmp(data, kPngSig, 8) == 0 &&
           memcmp(data + 12, "IHDR", 4) == 0;
}

static int write_png_chunk(FILE *fp, const char tag[4], const uint8_t *data, uint32_t len) {
    uint8_t hdr[8];
    wr32_be(hdr, len);
    memcpy(hdr + 4, tag, 4);
    if (fwrite(hdr, 1, 8, fp) != 8) return -1;
    if (len > 0 && fwrite(data, 1, len, fp) != len) return -1;

    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, (const Bytef *)tag, 4);
    if (len > 0) {
        crc = crc32(crc, (const Bytef *)data, len);
    }
    uint8_t crc_be[4];
    wr32_be(crc_be, (uint32_t)crc);
    if (fwrite(crc_be, 1, 4, fp) != 4) return -1;
    return 0;
}

static int encode_rgba_to_png_file(const char *out_path, uint32_t width, uint32_t height,
                                   const uint8_t *rgba, size_t *out_bytes) {
    if (width == 0 || height == 0 || width > 4096 || height > 4096) return -1;

    size_t row_bytes = (size_t)width * 4u + 1u;
    size_t raw_size = row_bytes * (size_t)height;
    uint8_t *raw = (uint8_t *)malloc(raw_size);
    if (!raw) return -2;

    for (uint32_t y = 0; y < height; ++y) {
        uint8_t *dst = raw + (size_t)y * row_bytes;
        dst[0] = 0; /* PNG filter type 0 (None) */
        memcpy(dst + 1, rgba + (size_t)y * (size_t)width * 4u, (size_t)width * 4u);
    }

    uLongf zcap = compressBound((uLong)raw_size);
    uint8_t *zbuf = (uint8_t *)malloc((size_t)zcap);
    if (!zbuf) {
        free(raw);
        return -3;
    }

    uLongf zlen = zcap;
    int zrc = compress2(zbuf, &zlen, raw, (uLong)raw_size, Z_BEST_COMPRESSION);
    free(raw);
    if (zrc != Z_OK) {
        free(zbuf);
        return -4;
    }

    FILE *fp = fopen(out_path, "wb");
    if (!fp) {
        free(zbuf);
        return -5;
    }

    static const uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (fwrite(kPngSig, 1, 8, fp) != 8) {
        fclose(fp);
        free(zbuf);
        return -6;
    }

    uint8_t ihdr[13];
    wr32_be(ihdr + 0, width);
    wr32_be(ihdr + 4, height);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 6;  /* color type: RGBA */
    ihdr[10] = 0; /* compression */
    ihdr[11] = 0; /* filter */
    ihdr[12] = 0; /* interlace */

    int ok = 0;
    if (write_png_chunk(fp, "IHDR", ihdr, 13) != 0 ||
        write_png_chunk(fp, "IDAT", zbuf, (uint32_t)zlen) != 0 ||
        write_png_chunk(fp, "IEND", NULL, 0) != 0) {
        ok = -7;
    }

    long total = ftell(fp);
    if (fclose(fp) != 0) ok = -8;
    free(zbuf);

    if (ok == 0 && out_bytes && total > 0) {
        *out_bytes = (size_t)total;
    }
    return ok;
}

static int decode_dib_icon_to_rgba(const uint8_t *blob, size_t len,
                                   uint32_t expected_w, uint32_t expected_h,
                                   uint8_t **out_rgba, uint32_t *out_w,
                                   uint32_t *out_h, uint32_t *out_bpp) {
    if (len < 40) return -1;
    uint32_t bi_size = rd32(blob + 0);
    if (bi_size < 40 || bi_size > len) return -2;

    int32_t bi_w = rd32s(blob + 4);
    int32_t bi_h = rd32s(blob + 8);
    uint16_t bit_count = rd16(blob + 14);
    uint32_t compression = rd32(blob + 16);
    uint32_t clr_used = rd32(blob + 32);

    if (bi_w <= 0 || bi_h == 0) return -3;
    if (compression != 0 && compression != 3) return -4;

    int top_down = (bi_h < 0);
    uint32_t abs_h = (uint32_t)(top_down ? -bi_h : bi_h);
    uint32_t w = (uint32_t)bi_w;
    uint32_t h = (expected_h > 0 && expected_h <= abs_h) ? expected_h : (abs_h / 2u);
    if (h == 0) h = abs_h;
    if (expected_w > 0 && expected_w != w) w = (uint32_t)bi_w;
    if (w > 1024 || h > 1024) return -5;

    uint32_t palette_entries = 0;
    if (bit_count <= 8) {
        palette_entries = (clr_used != 0) ? clr_used : (1u << bit_count);
    } else if (compression == 3 && bi_size == 40) {
        /* BI_BITFIELDS adds 3 DWORD masks after a 40-byte header */
        palette_entries = 3;
    }

    size_t palette_off = bi_size;
    size_t palette_bytes = (size_t)palette_entries * 4u;
    if (palette_off + palette_bytes > len) return -6;
    const uint8_t *palette = blob + palette_off;

    size_t xor_off = palette_off + palette_bytes;
    size_t xor_stride = (((size_t)w * (size_t)bit_count + 31u) / 32u) * 4u;
    size_t xor_bytes = xor_stride * (size_t)h;
    if (xor_off + xor_bytes > len) return -7;
    const uint8_t *xor_bits = blob + xor_off;

    size_t mask_off = xor_off + xor_bytes;
    size_t mask_stride = (((size_t)w + 31u) / 32u) * 4u;
    size_t mask_bytes = mask_stride * (size_t)h;
    int has_and_mask = (mask_off + mask_bytes <= len);
    const uint8_t *and_bits = has_and_mask ? (blob + mask_off) : NULL;

    uint8_t *rgba = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
    if (!rgba) return -8;

    int any_nonzero_alpha = 0;
    for (uint32_t y = 0; y < h; ++y) {
        uint32_t src_y = top_down ? y : (h - 1u - y);
        const uint8_t *src_row = xor_bits + (size_t)src_y * xor_stride;
        uint8_t *dst_row = rgba + (size_t)y * (size_t)w * 4u;

        for (uint32_t x = 0; x < w; ++x) {
            uint8_t r = 0, g = 0, b = 0, a = 255;
            if (bit_count == 32) {
                const uint8_t *px = src_row + (size_t)x * 4u;
                b = px[0];
                g = px[1];
                r = px[2];
                a = px[3];
                if (a != 0) any_nonzero_alpha = 1;
            } else if (bit_count == 24) {
                const uint8_t *px = src_row + (size_t)x * 3u;
                b = px[0];
                g = px[1];
                r = px[2];
            } else if (bit_count == 8 || bit_count == 4 || bit_count == 1) {
                uint32_t idx = 0;
                if (bit_count == 8) {
                    idx = src_row[x];
                } else if (bit_count == 4) {
                    uint8_t byte_val = src_row[x >> 1];
                    idx = (x & 1u) ? (byte_val & 0x0Fu) : ((byte_val >> 4) & 0x0Fu);
                } else {
                    uint8_t byte_val = src_row[x >> 3];
                    idx = (byte_val >> (7u - (x & 7u))) & 1u;
                }
                if (idx < palette_entries) {
                    const uint8_t *c = palette + (size_t)idx * 4u;
                    b = c[0];
                    g = c[1];
                    r = c[2];
                }
            } else {
                free(rgba);
                return -9;
            }

            dst_row[(size_t)x * 4u + 0] = r;
            dst_row[(size_t)x * 4u + 1] = g;
            dst_row[(size_t)x * 4u + 2] = b;
            dst_row[(size_t)x * 4u + 3] = a;
        }
    }

    /* Apply 1bpp AND mask if non-32bpp or if 32bpp image left alpha channel zeroed */
    if (has_and_mask && (bit_count != 32 || !any_nonzero_alpha)) {
        for (uint32_t y = 0; y < h; ++y) {
            uint32_t src_y = top_down ? y : (h - 1u - y);
            const uint8_t *m_row = and_bits + (size_t)src_y * mask_stride;
            uint8_t *dst_row = rgba + (size_t)y * (size_t)w * 4u;
            for (uint32_t x = 0; x < w; ++x) {
                uint8_t transparent = (m_row[x >> 3] >> (7u - (x & 7u))) & 1u;
                dst_row[(size_t)x * 4u + 3] = transparent ? 0u : 255u;
            }
        }
    }

    *out_rgba = rgba;
    *out_w = w;
    *out_h = h;
    *out_bpp = bit_count;
    return 0;
}

static int score_icon_candidate(uint32_t w, uint32_t bpp, uint32_t desired_size) {
    if (desired_size > 0) {
        int diff = (w >= desired_size) ? (int)(w - desired_size) : (int)(desired_size - w) + 256;
        return 1000000 - diff * 100 + (int)bpp;
    }
    return (int)w * 1000 + (int)bpp;
}

static int write_icon_blob_as_png(const uint8_t *blob, size_t len,
                                  uint32_t expected_w, uint32_t expected_h,
                                  const char *png_out_path, ZcExtractedPngInfo *out_info) {
    if (is_png_blob(blob, len)) {
        if (write_entire_file(png_out_path, blob, len) != 0) return -10;
        if (out_info) {
            out_info->width = rd32_be(blob + 16);
            out_info->height = rd32_be(blob + 20);
            out_info->bit_count = 32;
            out_info->png_bytes = len;
        }
        return 0;
    }

    uint8_t *rgba = NULL;
    uint32_t w = 0, h = 0, bpp = 0;
    int rc = decode_dib_icon_to_rgba(blob, len, expected_w, expected_h, &rgba, &w, &h, &bpp);
    if (rc != 0) return rc;

    size_t png_bytes = 0;
    rc = encode_rgba_to_png_file(png_out_path, w, h, rgba, &png_bytes);
    free(rgba);
    if (rc == 0 && out_info) {
        out_info->width = w;
        out_info->height = h;
        out_info->bit_count = bpp;
        out_info->png_bytes = png_bytes;
    }
    return rc;
}

int zc_ico_file_to_png(const char *ico_path, const char *png_out_path,
                       uint32_t desired_size, ZcExtractedPngInfo *out_info) {
    uint8_t *buf = NULL;
    size_t len = 0;
    if (read_entire_file(ico_path, &buf, &len) != 0) return -1;
    if (len < 6) {
        free(buf);
        return -2;
    }

    uint16_t reserved = rd16(buf + 0);
    uint16_t type = rd16(buf + 2);
    uint16_t count = rd16(buf + 4);
    if (reserved != 0 || type != 1 || count == 0 || (size_t)count * 16u + 6u > len) {
        free(buf);
        return -3;
    }

    int best_idx = -1;
    int best_score = -1;
    uint32_t best_w = 0, best_h = 0;

    for (uint16_t i = 0; i < count; ++i) {
        const uint8_t *ent = buf + 6 + (size_t)i * 16u;
        uint32_t w = (ent[0] == 0) ? 256u : ent[0];
        uint32_t h = (ent[1] == 0) ? 256u : ent[1];
        uint16_t bpp = rd16(ent + 6);
        uint32_t bytes_in_res = rd32(ent + 8);
        uint32_t offset = rd32(ent + 12);
        if ((size_t)offset + (size_t)bytes_in_res > len || bytes_in_res == 0) continue;
        if (bpp == 0 && bytes_in_res >= 16) bpp = rd16(buf + offset + 14);
        int sc = score_icon_candidate(w, bpp, desired_size);
        if (best_idx < 0 || sc > best_score) {
            best_idx = (int)i;
            best_score = sc;
            best_w = w;
            best_h = h;
        }
    }

    if (best_idx < 0) {
        free(buf);
        return -4;
    }

    const uint8_t *best = buf + 6 + (size_t)best_idx * 16u;
    uint32_t blob_sz = rd32(best + 8);
    uint32_t blob_off = rd32(best + 12);
    int rc = write_icon_blob_as_png(buf + blob_off, blob_sz, best_w, best_h, png_out_path, out_info);
    free(buf);
    return rc;
}

typedef struct PeSecInfo {
    uint32_t va;
    uint32_t vsize;
    uint32_t raw_off;
    uint32_t raw_size;
} PeSecInfo;

static int pe_rva_to_off(const PeSecInfo *secs, uint16_t nsec, uint32_t rva, uint32_t *out_off) {
    for (uint16_t i = 0; i < nsec; ++i) {
        uint32_t span = secs[i].vsize > secs[i].raw_size ? secs[i].vsize : secs[i].raw_size;
        if (rva >= secs[i].va && rva < secs[i].va + span) {
            uint32_t delta = rva - secs[i].va;
            if (delta < secs[i].raw_size) {
                *out_off = secs[i].raw_off + delta;
                return 0;
            }
        }
    }
    return -1;
}

typedef struct RsrcLeaf {
    uint32_t id;
    uint32_t rva;
    uint32_t size;
} RsrcLeaf;

static void collect_rsrc_leaves_lvl3(const uint8_t *rsrc, size_t rsrc_cap,
                                     uint32_t dir_off, uint32_t item_id,
                                     RsrcLeaf *out, uint32_t *count, uint32_t max_out) {
    if ((size_t)dir_off + 16u > rsrc_cap) return;
    uint16_t n_named = rd16(rsrc + dir_off + 12);
    uint16_t n_id = rd16(rsrc + dir_off + 14);
    uint32_t total = (uint32_t)n_named + (uint32_t)n_id;
    for (uint32_t i = 0; i < total; ++i) {
        size_t eoff = (size_t)dir_off + 16u + (size_t)i * 8u;
        if (eoff + 8u > rsrc_cap) break;
        uint32_t child = rd32(rsrc + eoff + 4);
        if ((child & 0x80000000u) == 0 && (size_t)child + 16u <= rsrc_cap) {
            if (*count < max_out) {
                out[*count].id = item_id;
                out[*count].rva = rd32(rsrc + child + 0);
                out[*count].size = rd32(rsrc + child + 4);
                (*count)++;
            }
            return; /* One language leaf per icon id is sufficient */
        }
    }
}

static void collect_rsrc_type_items(const uint8_t *rsrc, size_t rsrc_cap,
                                    uint32_t target_type, RsrcLeaf *out,
                                    uint32_t *count, uint32_t max_out) {
    *count = 0;
    if (rsrc_cap < 16) return;
    uint16_t n_named = rd16(rsrc + 12);
    uint16_t n_id = rd16(rsrc + 14);
    uint32_t total = (uint32_t)n_named + (uint32_t)n_id;

    for (uint32_t i = 0; i < total; ++i) {
        size_t eoff = 16u + (size_t)i * 8u;
        if (eoff + 8u > rsrc_cap) break;
        uint32_t name_or_id = rd32(rsrc + eoff + 0);
        uint32_t child = rd32(rsrc + eoff + 4);
        if ((name_or_id & 0x80000000u) == 0 && name_or_id == target_type &&
            (child & 0x80000000u) != 0) {
            uint32_t lvl2_off = child & 0x7FFFFFFFu;
            if ((size_t)lvl2_off + 16u > rsrc_cap) return;
            uint16_t n2_named = rd16(rsrc + lvl2_off + 12);
            uint16_t n2_id = rd16(rsrc + lvl2_off + 14);
            uint32_t t2 = (uint32_t)n2_named + (uint32_t)n2_id;
            for (uint32_t j = 0; j < t2; ++j) {
                size_t e2 = (size_t)lvl2_off + 16u + (size_t)j * 8u;
                if (e2 + 8u > rsrc_cap) break;
                uint32_t id2 = rd32(rsrc + e2 + 0);
                uint32_t c2 = rd32(rsrc + e2 + 4);
                if ((c2 & 0x80000000u) != 0) {
                    collect_rsrc_leaves_lvl3(rsrc, rsrc_cap, c2 & 0x7FFFFFFFu,
                                             id2 & 0xFFFFu, out, count, max_out);
                }
            }
            return;
        }
    }
}

int zc_pe_icon_to_png(const char *pe_path, const char *png_out_path,
                      uint32_t desired_size, ZcExtractedPngInfo *out_info) {
    uint8_t *pe = NULL;
    size_t pe_len = 0;
    if (read_entire_file(pe_path, &pe, &pe_len) != 0) return -1;

    if (pe_len < 0x100 || rd16(pe) != 0x5A4Du) {
        free(pe);
        return -2;
    }
    uint32_t pe_off = rd32(pe + 0x3C);
    if ((size_t)pe_off + 24u > pe_len || memcmp(pe + pe_off, "PE\0\0", 4) != 0) {
        free(pe);
        return -3;
    }

    uint16_t num_sec = rd16(pe + pe_off + 6);
    uint16_t opt_sz = rd16(pe + pe_off + 20);
    size_t opt_off = (size_t)pe_off + 24u;
    size_t sec_off = opt_off + (size_t)opt_sz;
    if (opt_sz < 120 || sec_off + (size_t)num_sec * 40u > pe_len || rd16(pe + opt_off) != 0x010Bu) {
        free(pe);
        return -4;
    }

    /* DataDirectory[2] = Resource table at opt_off + 96 + 2 * 8 */
    uint32_t num_rva = rd32(pe + opt_off + 92);
    if (num_rva <= 2) {
        free(pe);
        return -5;
    }
    uint32_t rsrc_rva = rd32(pe + opt_off + 96 + 16);
    if (rsrc_rva == 0) {
        free(pe);
        return -6;
    }

    PeSecInfo secs[64];
    uint16_t max_sec = num_sec < 64 ? num_sec : 64;
    for (uint16_t i = 0; i < max_sec; ++i) {
        const uint8_t *sh = pe + sec_off + (size_t)i * 40u;
        secs[i].vsize = rd32(sh + 8);
        secs[i].va = rd32(sh + 12);
        secs[i].raw_size = rd32(sh + 16);
        secs[i].raw_off = rd32(sh + 20);
    }

    uint32_t rsrc_off = 0;
    if (pe_rva_to_off(secs, max_sec, rsrc_rva, &rsrc_off) != 0 || rsrc_off >= pe_len) {
        free(pe);
        return -7;
    }

    const uint8_t *rsrc = pe + rsrc_off;
    size_t rsrc_cap = pe_len - rsrc_off;

    RsrcLeaf icons[64];
    uint32_t icon_count = 0;
    collect_rsrc_type_items(rsrc, rsrc_cap, 3u /* RT_ICON */, icons, &icon_count, 64);
    if (icon_count == 0) {
        free(pe);
        return -8;
    }

    int best_idx = -1;
    int best_score = -1;
    uint32_t best_w = 0, best_h = 0;

    /* Prefer RT_GROUP_ICON (#14) metadata for exact width/height/bit_count matching */
    RsrcLeaf groups[16];
    uint32_t group_count = 0;
    collect_rsrc_type_items(rsrc, rsrc_cap, 14u /* RT_GROUP_ICON */, groups, &group_count, 16);
    for (uint32_t g = 0; g < group_count; ++g) {
        uint32_t goff = 0;
        if (pe_rva_to_off(secs, max_sec, groups[g].rva, &goff) != 0) continue;
        if ((size_t)goff + groups[g].size > pe_len || groups[g].size < 6) continue;
        const uint8_t *gd = pe + goff;
        uint16_t cnt = rd16(gd + 4);
        for (uint16_t i = 0; i < cnt; ++i) {
            size_t eoff = 6u + (size_t)i * 14u;
            if (eoff + 14u > groups[g].size) break;
            const uint8_t *ent = gd + eoff;
            uint32_t w = (ent[0] == 0) ? 256u : ent[0];
            uint32_t h = (ent[1] == 0) ? 256u : ent[1];
            uint16_t bpp = rd16(ent + 6);
            uint16_t nid = rd16(ent + 12);
            for (uint32_t k = 0; k < icon_count; ++k) {
                if (icons[k].id == nid) {
                    int sc = score_icon_candidate(w, bpp, desired_size);
                    if (best_idx < 0 || sc > best_score) {
                        best_idx = (int)k;
                        best_score = sc;
                        best_w = w;
                        best_h = h;
                    }
                    break;
                }
            }
        }
    }

    /* Fallback: inspect RT_ICON leaves directly if RT_GROUP_ICON didn't match */
    if (best_idx < 0) {
        for (uint32_t k = 0; k < icon_count; ++k) {
            uint32_t ioff = 0;
            if (pe_rva_to_off(secs, max_sec, icons[k].rva, &ioff) != 0) continue;
            if ((size_t)ioff + icons[k].size > pe_len || icons[k].size < 24) continue;
            const uint8_t *blob = pe + ioff;
            uint32_t w = 0, h = 0, bpp = 32;
            if (is_png_blob(blob, icons[k].size)) {
                w = rd32_be(blob + 16);
                h = rd32_be(blob + 20);
            } else if (icons[k].size >= 40) {
                w = (uint32_t)rd32s(blob + 4);
                int32_t bih = rd32s(blob + 8);
                h = (uint32_t)(bih < 0 ? -bih : bih) / 2u;
                bpp = rd16(blob + 14);
            }
            int sc = score_icon_candidate(w, bpp, desired_size);
            if (best_idx < 0 || sc > best_score) {
                best_idx = (int)k;
                best_score = sc;
                best_w = w;
                best_h = h;
            }
        }
    }

    if (best_idx < 0) {
        free(pe);
        return -9;
    }

    uint32_t icon_off = 0;
    if (pe_rva_to_off(secs, max_sec, icons[best_idx].rva, &icon_off) != 0 ||
        (size_t)icon_off + icons[best_idx].size > pe_len) {
        free(pe);
        return -10;
    }

    int rc = write_icon_blob_as_png(pe + icon_off, icons[best_idx].size, best_w, best_h,
                                    png_out_path, out_info);
    free(pe);
    return rc;
}
