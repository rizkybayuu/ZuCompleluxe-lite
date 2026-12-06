#include "zc_pe_upx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef IMAGE_DIRECTORY_ENTRY_SECURITY
#define IMAGE_DIRECTORY_ENTRY_SECURITY 4
#endif

static uint16_t u16_le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t u32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint32_t align_up_u32(uint32_t val, uint32_t align) {
    if (align == 0) return val;
    return ((val + align - 1u) / align) * align;
}

bool zc_pe_is_upx(const zc_pe_t *pe) {
    if (!pe || !pe->data || pe->size < 0x200) return false;
    if (zc_pe_find_section(pe, "UPX0") != NULL || zc_pe_find_section(pe, "UPX1") != NULL) {
        return true;
    }
    size_t scan = pe->size < 0x2000 ? pe->size : 0x2000;
    for (size_t i = 0; i + 4 <= scan; ++i) {
        if (memcmp(pe->data + i, "UPX!", 4) == 0) return true;
    }
    return false;
}

static size_t pe_max_raw_section_end(const zc_pe_t *pe) {
    if (!pe || !pe->sections || pe->num_sections == 0) return 0;
    size_t max_end = 0;
    for (WORD i = 0; i < pe->num_sections; ++i) {
        const IMAGE_SECTION_HEADER *sec = &pe->sections[i];
        if (sec->PointerToRawData > 0 && sec->SizeOfRawData > 0) {
            size_t end = (size_t)sec->PointerToRawData + (size_t)sec->SizeOfRawData;
            if (end > max_end) max_end = end;
        }
    }
    return max_end;
}

static size_t find_popcap_container_marker(const zc_pe_t *pe) {
    static const char k_magic[18] = "!popcapdrmprotect!";
    if (!pe || !pe->data || !pe->nt || pe->size < 0x1000) return (size_t)-1;
    size_t raw_end = pe_max_raw_section_end(pe);
    if (raw_end == 0 || raw_end + 0x200 >= pe->size) return (size_t)-1;
    size_t limit = raw_end + 0x4000;
    if (limit > pe->size - 18) limit = pe->size - 18;
    for (size_t i = raw_end; i <= limit; ++i) {
        if (pe->data[i] == '!' && memcmp(pe->data + i, k_magic, 18) == 0) {
            return i;
        }
    }
    return (size_t)-1;
}

bool zc_pe_is_popcap_container(const zc_pe_t *pe) {
    return find_popcap_container_marker(pe) != (size_t)-1;
}

static bool unwrap_popcap_container(zc_pe_t *pe, zc_upx_log_fn logger) {
    size_t marker_off = find_popcap_container_marker(pe);
    if (marker_off == (size_t)-1) return false;

    size_t scan_lo = marker_off + 18;
    size_t scan_hi = marker_off + 0x600;
    if (pe->size < 0x200) return false;
    if (scan_hi > pe->size - 0x200) scan_hi = pe->size - 0x200;

    size_t found_off = (size_t)-1;
    size_t inner_raw_end = 0;
    for (size_t cand = scan_lo; cand <= scan_hi; ++cand) {
        if (pe->data[cand] != 'M' || pe->data[cand + 1] != 'Z') continue;
        uint32_t lfanew = u32_le(pe->data + cand + 0x3C);
        if (lfanew < 0x40 || lfanew > 0x400) continue;
        if (cand + lfanew + sizeof(IMAGE_NT_HEADERS32) > pe->size) continue;
        const uint8_t *nt = pe->data + cand + lfanew;
        if (memcmp(nt, "PE\0\0", 4) != 0) continue;
        if (u16_le(nt + 4) != 0x014C || u16_le(nt + 24) != 0x010B) continue;

        WORD nsec = u16_le(nt + 6);
        WORD opt_sz = u16_le(nt + 20);
        size_t sec_hdr_off = cand + lfanew + 24u + (size_t)opt_sz;
        if (nsec < 1 || nsec > 32 || sec_hdr_off + (size_t)nsec * 40u > pe->size) continue;

        size_t max_end = 0;
        for (WORD i = 0; i < nsec; ++i) {
            const uint8_t *sh = pe->data + sec_hdr_off + (size_t)i * 40u;
            uint32_t rsz = u32_le(sh + 16);
            uint32_t roff = u32_le(sh + 20);
            if (roff > 0 && rsz > 0) {
                size_t end = (size_t)roff + (size_t)rsz;
                if (end > max_end) max_end = end;
            }
        }
        if (max_end >= 0x10000 && cand + max_end <= pe->size) {
            found_off = cand;
            inner_raw_end = max_end;
            break;
        }
    }

    if (found_off == (size_t)-1) {
        if (logger) logger("[ERROR] [CONTAINER] !popcapdrmprotect! marker found but valid inner PE32 header not located.");
        return false;
    }

    zc_pe_t inner_pe;
    if (!zc_pe_load_memory(pe->data + found_off, inner_raw_end, &inner_pe)) {
        if (logger) logger("[ERROR] [CONTAINER] Failed to parse unwrapped inner PE32 image.");
        return false;
    }

    if (inner_pe.nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_SECURITY) {
        zc_pe_set_data_directory(&inner_pe, IMAGE_DIRECTORY_ENTRY_SECURITY, 0, 0);
    }
    inner_pe.nt->OptionalHeader.DllCharacteristics &= (WORD)~IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE;
    zc_pe_update_checksum(&inner_pe);

    zc_pe_free(pe);
    *pe = inner_pe;

    if (logger) {
        char log_buf[192];
        snprintf(log_buf, sizeof(log_buf),
                 "  [PE] Located embedded engine PE32 inside Steam container (%zu bytes, OEP 0x%08X); outer DRM wrapper preserved",
                 pe->size, (unsigned)(pe->image_base + pe->nt->OptionalHeader.AddressOfEntryPoint));
        logger(log_buf);
    }
    return true;
}

static bool find_container_layout(
    const uint8_t *raw_data,
    size_t raw_size,
    size_t *out_inner_off,
    size_t *out_inner_raw_end
) {
    if (out_inner_off) *out_inner_off = 0;
    if (out_inner_raw_end) *out_inner_raw_end = 0;
    if (!raw_data || raw_size < 0x1000) return false;

    zc_pe_t probe;
    if (!zc_pe_load_memory(raw_data, raw_size, &probe)) return false;

    size_t marker_off = find_popcap_container_marker(&probe);
    zc_pe_free(&probe);
    if (marker_off == (size_t)-1) return false;

    size_t scan_lo = marker_off + 18;
    size_t scan_hi = marker_off + 0x600;
    if (scan_hi > raw_size - 0x200) scan_hi = raw_size - 0x200;

    for (size_t cand = scan_lo; cand <= scan_hi; ++cand) {
        if (raw_data[cand] != 'M' || raw_data[cand + 1] != 'Z') continue;
        uint32_t lfanew = u32_le(raw_data + cand + 0x3C);
        if (lfanew < 0x40 || lfanew > 0x400) continue;
        if (cand + lfanew + sizeof(IMAGE_NT_HEADERS32) > raw_size) continue;
        const uint8_t *nt = raw_data + cand + lfanew;
        if (memcmp(nt, "PE\0\0", 4) != 0) continue;
        if (u16_le(nt + 4) != 0x014C || u16_le(nt + 24) != 0x010B) continue;

        WORD nsec = u16_le(nt + 6);
        WORD opt_sz = u16_le(nt + 20);
        size_t sec_hdr_off = cand + lfanew + 24u + (size_t)opt_sz;
        if (nsec < 1 || nsec > 32 || sec_hdr_off + (size_t)nsec * 40u > raw_size) continue;

        size_t max_end = 0;
        for (WORD i = 0; i < nsec; ++i) {
            const uint8_t *sh = raw_data + sec_hdr_off + (size_t)i * 40u;
            uint32_t rsz = u32_le(sh + 16);
            uint32_t roff = u32_le(sh + 20);
            if (roff > 0 && rsz > 0) {
                size_t end = (size_t)roff + (size_t)rsz;
                if (end > max_end) max_end = end;
            }
        }
        if (max_end < 0x10000 || cand + max_end > raw_size) continue;

        static const char k_end_magic[18] = "!popcapdrmprotend!";
        bool has_end = false;
        size_t tail_start = cand + max_end;
        if (tail_start + sizeof(k_end_magic) <= raw_size) {
            size_t tail_lim = raw_size - sizeof(k_end_magic);
            for (size_t t = tail_start; t <= tail_lim; ++t) {
                if (raw_data[t] == '!' && memcmp(raw_data + t, k_end_magic, sizeof(k_end_magic)) == 0) {
                    has_end = true;
                    break;
                }
            }
        }
        if (!has_end) continue;

        if (out_inner_off) *out_inner_off = cand;
        if (out_inner_raw_end) *out_inner_raw_end = max_end;
        return true;
    }
    return false;
}

bool zc_pe_extract_container_envelope(
    const uint8_t *raw_data,
    size_t raw_size,
    uint8_t **out_prefix,
    size_t *out_prefix_len
) {
    if (out_prefix) *out_prefix = NULL;
    if (out_prefix_len) *out_prefix_len = 0;
    if (!raw_data || raw_size < 0x1000 || !out_prefix || !out_prefix_len) return false;

    size_t inner_off = 0, inner_raw_end = 0;
    if (!find_container_layout(raw_data, raw_size, &inner_off, &inner_raw_end) || inner_off == 0) {
        return false;
    }

    uint8_t *prefix = (uint8_t *)malloc(inner_off);
    if (!prefix) return false;
    memcpy(prefix, raw_data, inner_off);

    uint32_t lfanew = u32_le(prefix + 0x3C);
    if ((size_t)lfanew + sizeof(IMAGE_NT_HEADERS32) <= inner_off) {
        IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(prefix + lfanew);
        if (nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_SECURITY) {
            nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY].VirtualAddress = 0;
            nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY].Size = 0;
        }
    }

    *out_prefix = prefix;
    *out_prefix_len = inner_off;
    return true;
}

bool zc_pe_rewrap_container(
    const uint8_t *prefix,
    size_t prefix_len,
    const zc_pe_t *inner_pe,
    uint8_t **out_buf,
    size_t *out_len
) {
    if (out_buf) *out_buf = NULL;
    if (out_len) *out_len = 0;
    if (!prefix || prefix_len < sizeof(IMAGE_DOS_HEADER) ||
        !inner_pe || !inner_pe->data || inner_pe->size == 0 ||
        !out_buf || !out_len) {
        return false;
    }

    static const uint8_t k_end_trailer[22] = {
        '!','p','o','p','c','a','p','d','r','m','p','r','o','t','e','n','d','!',0,0,0,0
    };
    size_t total = prefix_len + inner_pe->size + sizeof(k_end_trailer);
    uint8_t *buf = (uint8_t *)malloc(total);
    if (!buf) return false;

    memcpy(buf, prefix, prefix_len);
    memcpy(buf + prefix_len, inner_pe->data, inner_pe->size);
    memcpy(buf + prefix_len + inner_pe->size, k_end_trailer, sizeof(k_end_trailer));

    uint32_t lfanew = u32_le(buf + 0x3C);
    if ((size_t)lfanew + sizeof(IMAGE_NT_HEADERS32) <= prefix_len) {
        IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(buf + lfanew);
        nt->OptionalHeader.CheckSum = 0;
        nt->OptionalHeader.CheckSum = zc_pe_compute_checksum(buf, total, lfanew);
    }

    *out_buf = buf;
    *out_len = total;
    return true;
}

static bool strip_authenticode_overlay(zc_pe_t *pe, zc_upx_log_fn logger) {
    if (!pe || !pe->nt) return false;
    if (pe->nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_SECURITY) return false;
    DWORD sec_off = pe->nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY].VirtualAddress;
    DWORD sec_sz = pe->nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY].Size;
    if (sec_off == 0 && sec_sz == 0) return false;

    size_t raw_end = pe_max_raw_section_end(pe);
    if (raw_end > 0 && sec_off >= raw_end && raw_end <= pe->size) {
        pe->size = raw_end;
    }
    zc_pe_set_data_directory(pe, IMAGE_DIRECTORY_ENTRY_SECURITY, 0, 0);
    zc_pe_update_checksum(pe);
    if (logger) logger("  [PE] Stripped trailing Authenticode signature directory prior to patching");
    return true;
}

/* ========================================================================= */
/* UCL NRV2B / NRV2D / NRV2E LE32 Decompressors                              */
/* ========================================================================= */
typedef struct {
    const uint8_t *src;
    size_t src_len;
    size_t pos;
    uint32_t bb;
    bool err;
} nrv_bitreader_t;

static inline uint32_t nrv_getbit(nrv_bitreader_t *r) {
    uint32_t cf = (r->bb >> 31) & 1u;
    r->bb <<= 1;
    if (r->bb == 0) {
        if (r->pos + 4 > r->src_len) {
            r->err = true;
            return 0;
        }
        uint32_t w = u32_le(r->src + r->pos);
        r->pos += 4;
        cf = (w >> 31) & 1u;
        r->bb = (w << 1) | 1u;
    }
    return cf;
}

static bool upx_decompress_nrv(
    uint8_t method,
    const uint8_t *src,
    size_t src_len,
    uint8_t *dst,
    size_t expected_len
) {
    nrv_bitreader_t r = { src, src_len, 0, 0, false };
    size_t olen = 0;
    uint32_t last_m_off = 1;
    uint32_t threshold = (method == 2) ? 0xD00u : 0x500u;

    for (;;) {
        while (nrv_getbit(&r)) {
            if (r.err || r.pos >= src_len || olen >= expected_len) return false;
            dst[olen++] = src[r.pos++];
        }
        if (r.err) return false;

        uint32_t m_off = 1;
        uint32_t m_len = 0;
        if (method == 2) {
            for (;;) {
                m_off = (m_off << 1) | nrv_getbit(&r);
                if (r.err) return false;
                if (nrv_getbit(&r)) break;
                if (m_off > 0x01000000u) return false;
            }
            if (r.err) return false;
            if (m_off == 2) {
                m_off = last_m_off;
            } else {
                if (r.pos >= src_len) return false;
                m_off = ((m_off - 3u) << 8) + src[r.pos++];
                if (m_off == 0xFFFFFFFFu) break;
                m_off += 1u;
                last_m_off = m_off;
            }
            m_len = (nrv_getbit(&r) << 1) | nrv_getbit(&r);
            if (r.err) return false;
            if (m_len == 0) {
                m_len = 1;
                for (;;) {
                    m_len = (m_len << 1) | nrv_getbit(&r);
                    if (r.err) return false;
                    if (nrv_getbit(&r)) break;
                    if (m_len > expected_len) return false;
                }
                m_len += 2u;
            }
        } else {
            for (;;) {
                m_off = (m_off << 1) | nrv_getbit(&r);
                if (r.err) return false;
                if (nrv_getbit(&r)) break;
                m_off = ((m_off - 1u) << 1) | nrv_getbit(&r);
                if (r.err || m_off > 0x01000000u) return false;
            }
            if (r.err) return false;
            if (m_off == 2) {
                m_off = last_m_off;
                m_len = nrv_getbit(&r);
                if (r.err) return false;
            } else {
                if (r.pos >= src_len) return false;
                uint32_t raw_off = ((m_off - 3u) << 8) + src[r.pos++];
                if (raw_off == 0xFFFFFFFFu) break;
                m_len = (raw_off ^ 1u) & 1u;
                m_off = (raw_off >> 1) + 1u;
                last_m_off = m_off;
            }
            if (method == 5) {
                m_len = (m_len << 1) | nrv_getbit(&r);
                if (r.err) return false;
                if (m_len == 0) {
                    m_len = 1;
                    for (;;) {
                        m_len = (m_len << 1) | nrv_getbit(&r);
                        if (r.err) return false;
                        if (nrv_getbit(&r)) break;
                        if (m_len > expected_len) return false;
                    }
                    m_len += 2u;
                }
            } else {
                if (m_len) {
                    m_len = 1u + nrv_getbit(&r);
                } else if (nrv_getbit(&r)) {
                    m_len = 3u + nrv_getbit(&r);
                } else {
                    m_len = 1u;
                    for (;;) {
                        m_len = (m_len << 1) | nrv_getbit(&r);
                        if (r.err) return false;
                        if (nrv_getbit(&r)) break;
                        if (m_len > expected_len) return false;
                    }
                    m_len += 3u;
                }
                if (r.err) return false;
            }
        }

        m_len += (m_off > threshold) ? 2u : 1u;
        if (m_off == 0 || m_off > olen || olen + m_len > expected_len) return false;
        size_t back = olen - m_off;
        for (uint32_t k = 0; k < m_len; ++k) {
            dst[olen++] = dst[back++];
        }
    }

    return (olen == expected_len);
}

/* ========================================================================= */
/* Minimal Public-Domain LZMA1 Decoder (UPX method 14, raw no-EOS stream)    */
/* ========================================================================= */
#define LZMA_NUM_POS_STATES_MAX 16
#define LZMA_NUM_STATES         12
#define LZMA_NUM_LEN_TO_POS     4
#define LZMA_NUM_ALIGN_BITS     4
#define LZMA_START_POS_MODEL    4
#define LZMA_END_POS_MODEL      14
#define LZMA_NUM_FULL_DISTS     (1 << (LZMA_END_POS_MODEL / 2))
#define LZMA_LEN_NUM_LOW_BITS   3
#define LZMA_LEN_NUM_MID_BITS   3
#define LZMA_LEN_NUM_HIGH_BITS  8
#define LZMA_LEN_CHOICE         0
#define LZMA_LEN_CHOICE2        1
#define LZMA_LEN_LOW            2
#define LZMA_LEN_MID            (2 + (1 << (LZMA_LEN_NUM_LOW_BITS + 4)))
#define LZMA_LEN_HIGH           (LZMA_LEN_MID + (1 << (LZMA_LEN_NUM_MID_BITS + 4)))
#define LZMA_NUM_LEN_PROBS      (LZMA_LEN_HIGH + (1 << LZMA_LEN_NUM_HIGH_BITS))

#define LZMA_IS_MATCH           0
#define LZMA_IS_REP             (LZMA_IS_MATCH + (LZMA_NUM_STATES << 4))
#define LZMA_IS_REP_G0          (LZMA_IS_REP + LZMA_NUM_STATES)
#define LZMA_IS_REP_G1          (LZMA_IS_REP_G0 + LZMA_NUM_STATES)
#define LZMA_IS_REP_G2          (LZMA_IS_REP_G1 + LZMA_NUM_STATES)
#define LZMA_IS_REP0_LONG       (LZMA_IS_REP_G2 + LZMA_NUM_STATES)
#define LZMA_POS_SLOT           (LZMA_IS_REP0_LONG + (LZMA_NUM_STATES << 4))
#define LZMA_SPEC_POS           (LZMA_POS_SLOT + (LZMA_NUM_LEN_TO_POS << 6))
#define LZMA_ALIGN              (LZMA_SPEC_POS + LZMA_NUM_FULL_DISTS - LZMA_END_POS_MODEL)
#define LZMA_LEN_CODER          (LZMA_ALIGN + (1 << LZMA_NUM_ALIGN_BITS))
#define LZMA_REP_LEN_CODER      (LZMA_LEN_CODER + LZMA_NUM_LEN_PROBS)
#define LZMA_LITERAL_BASE       (LZMA_REP_LEN_CODER + LZMA_NUM_LEN_PROBS)

#define LZMA_BASE_SIZE          1846u

typedef struct {
    const uint8_t *buf;
    size_t len;
    size_t pos;
    uint32_t range;
    uint32_t code;
    bool err;
} lzma_rc_t;

static inline void rc_norm(lzma_rc_t *rc) {
    if (rc->range < 0x01000000u) {
        if (rc->pos >= rc->len) {
            rc->err = true;
            return;
        }
        rc->range <<= 8;
        rc->code = (rc->code << 8) | rc->buf[rc->pos++];
    }
}

static inline uint32_t rc_bit(lzma_rc_t *rc, uint16_t *prob) {
    rc_norm(rc);
    if (rc->err) return 0;
    uint32_t bound = (rc->range >> 11) * (uint32_t)(*prob);
    if (rc->code < bound) {
        rc->range = bound;
        *prob = (uint16_t)(*prob + ((2048u - *prob) >> 5));
        return 0;
    } else {
        rc->range -= bound;
        rc->code -= bound;
        *prob = (uint16_t)(*prob - (*prob >> 5));
        return 1;
    }
}

static uint32_t rc_bittree(lzma_rc_t *rc, uint16_t *probs, int num_bits) {
    uint32_t m = 1;
    for (int i = 0; i < num_bits; ++i) {
        m = (m << 1) | rc_bit(rc, probs + m);
    }
    return m - (1u << num_bits);
}

static uint32_t rc_bittree_rev(lzma_rc_t *rc, uint16_t *probs, int num_bits) {
    uint32_t m = 1;
    uint32_t sym = 0;
    for (int i = 0; i < num_bits; ++i) {
        uint32_t bit = rc_bit(rc, probs + m);
        m = (m << 1) | bit;
        sym |= (bit << i);
    }
    return sym;
}

static uint32_t lzma_decode_len(lzma_rc_t *rc, uint16_t *probs, uint32_t pos_state) {
    if (rc_bit(rc, probs + LZMA_LEN_CHOICE) == 0) {
        return rc_bittree(rc, probs + LZMA_LEN_LOW + (pos_state << LZMA_LEN_NUM_LOW_BITS), LZMA_LEN_NUM_LOW_BITS);
    }
    if (rc_bit(rc, probs + LZMA_LEN_CHOICE2) == 0) {
        return 8u + rc_bittree(rc, probs + LZMA_LEN_MID + (pos_state << LZMA_LEN_NUM_MID_BITS), LZMA_LEN_NUM_MID_BITS);
    }
    return 16u + rc_bittree(rc, probs + LZMA_LEN_HIGH, LZMA_LEN_NUM_HIGH_BITS);
}

static bool upx_decompress_lzma(
    const uint8_t *src,
    size_t src_len,
    uint8_t *dst,
    size_t expected_len
) {
    if (src_len < 7 || expected_len == 0) return false;
    uint8_t b0 = src[0];
    uint8_t b1 = src[1];
    uint32_t pb = b0 & 7u;
    uint32_t lc = b1 & 15u;
    uint32_t lp = (b1 >> 4) & 15u;
    if (pb > 4 || lc > 8 || lp > 4) return false;

    size_t num_probs = (size_t)LZMA_LITERAL_BASE + ((size_t)768u << (lc + lp));
    uint16_t *probs = (uint16_t *)malloc(num_probs * sizeof(uint16_t));
    if (!probs) return false;
    for (size_t i = 0; i < num_probs; ++i) probs[i] = 1024u;

    lzma_rc_t rc;
    rc.buf = src + 2;
    rc.len = src_len - 2;
    rc.pos = 0;
    rc.range = 0xFFFFFFFFu;
    rc.code = 0;
    rc.err = false;
    for (int i = 0; i < 5; ++i) {
        if (rc.pos >= rc.len) { free(probs); return false; }
        rc.code = (rc.code << 8) | rc.buf[rc.pos++];
    }

    uint32_t pos_mask = (1u << pb) - 1u;
    uint32_t lit_mask = (1u << lp) - 1u;
    uint32_t state = 0;
    uint32_t rep0 = 0, rep1 = 0, rep2 = 0, rep3 = 0;
    size_t olen = 0;

    static const uint8_t next_lit_state[12] = { 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 4, 5 };

    while (olen < expected_len && !rc.err) {
        uint32_t pos_state = (uint32_t)olen & pos_mask;
        if (rc_bit(&rc, probs + LZMA_IS_MATCH + (state << 4) + pos_state) == 0) {
            uint8_t prev = (olen > 0) ? dst[olen - 1] : 0;
            uint32_t lit_idx = (((uint32_t)olen & lit_mask) << lc) + (prev >> (8u - lc));
            uint16_t *lprobs = probs + LZMA_LITERAL_BASE + (size_t)lit_idx * 768u;
            uint32_t sym = 1;
            if (state >= 7) {
                uint32_t match_byte = (rep0 < olen) ? dst[olen - 1u - rep0] : 0;
                do {
                    uint32_t match_bit = (match_byte >> 7) & 1u;
                    match_byte <<= 1;
                    uint32_t bit = rc_bit(&rc, lprobs + ((1u + match_bit) << 8) + sym);
                    sym = (sym << 1) | bit;
                    if (match_bit != bit) break;
                } while (sym < 0x100u);
            }
            while (sym < 0x100u) {
                sym = (sym << 1) | rc_bit(&rc, lprobs + sym);
            }
            dst[olen++] = (uint8_t)(sym - 0x100u);
            state = next_lit_state[state];
        } else {
            uint32_t len;
            if (rc_bit(&rc, probs + LZMA_IS_REP + state) == 1) {
                len = 0;
                if (rc_bit(&rc, probs + LZMA_IS_REP_G0 + state) == 0) {
                    if (rc_bit(&rc, probs + LZMA_IS_REP0_LONG + (state << 4) + pos_state) == 0) {
                        state = (state < 7) ? 9u : 11u;
                        if (rep0 >= olen) { free(probs); return false; }
                        dst[olen] = dst[olen - 1u - rep0];
                        olen++;
                        continue;
                    }
                } else {
                    uint32_t dist;
                    if (rc_bit(&rc, probs + LZMA_IS_REP_G1 + state) == 0) {
                        dist = rep1;
                    } else {
                        if (rc_bit(&rc, probs + LZMA_IS_REP_G2 + state) == 0) {
                            dist = rep2;
                        } else {
                            dist = rep3;
                            rep3 = rep2;
                        }
                        rep2 = rep1;
                    }
                    rep1 = rep0;
                    rep0 = dist;
                }
                len = lzma_decode_len(&rc, probs + LZMA_REP_LEN_CODER, pos_state) + 2u;
                state = (state < 7) ? 8u : 11u;
            } else {
                rep3 = rep2;
                rep2 = rep1;
                rep1 = rep0;
                len = lzma_decode_len(&rc, probs + LZMA_LEN_CODER, pos_state) + 2u;
                state = (state < 7) ? 7u : 10u;
                uint32_t len_state = (len - 2u < LZMA_NUM_LEN_TO_POS) ? (len - 2u) : (LZMA_NUM_LEN_TO_POS - 1u);
                uint32_t pos_slot = rc_bittree(&rc, probs + LZMA_POS_SLOT + (len_state << 6), 6);
                if (pos_slot >= LZMA_START_POS_MODEL) {
                    uint32_t num_direct = (pos_slot >> 1) - 1u;
                    rep0 = (2u | (pos_slot & 1u)) << num_direct;
                    if (pos_slot < LZMA_END_POS_MODEL) {
                        rep0 += rc_bittree_rev(&rc, probs + LZMA_SPEC_POS + rep0 - pos_slot - 1u, (int)num_direct);
                    } else {
                        uint32_t direct_bits = num_direct - LZMA_NUM_ALIGN_BITS;
                        uint32_t high = 0;
                        for (uint32_t i = 0; i < direct_bits; ++i) {
                            rc_norm(&rc);
                            rc.range >>= 1;
                            uint32_t t = (rc.code - rc.range) >> 31;
                            rc.code -= rc.range & (t - 1u);
                            high = (high << 1) | (1u - t);
                        }
                        rep0 += high << LZMA_NUM_ALIGN_BITS;
                        rep0 += rc_bittree_rev(&rc, probs + LZMA_ALIGN, LZMA_NUM_ALIGN_BITS);
                        if (rep0 == 0xFFFFFFFFu) {
                            /* Optional EOS marker */
                            break;
                        }
                    }
                } else {
                    rep0 = pos_slot;
                }
            }
            if (rep0 >= olen) { free(probs); return false; }
            for (uint32_t i = 0; i < len && olen < expected_len; ++i) {
                dst[olen] = dst[olen - 1u - rep0];
                olen++;
            }
        }
    }

    free(probs);
    return (!rc.err && olen == expected_len);
}

/* ========================================================================= */
/* UPX x86 Filter Unfiltering + Resource/Import Reconstruction               */
/* ========================================================================= */
static void upx_unfilter_x86(uint8_t *buf, size_t code_len, uint8_t filt, uint8_t cto) {
    if (filt == 0 || code_len < 6) return;

    if (filt == 0x24 || filt == 0x26) {
        size_t pos = 0;
        uint8_t al = buf[pos++];
        while (pos + 4 <= code_len) {
            if ((uint8_t)(al - 0xE8u) <= 1u && buf[pos] == cto) {
                uint32_t b1 = buf[pos + 1];
                uint32_t b2 = buf[pos + 2];
                uint32_t b3 = buf[pos + 3];
                uint8_t bl = (pos + 4 < code_len) ? buf[pos + 4] : 0;
                uint32_t val = (b3 | (b2 << 8) | (b1 << 16)) - (uint32_t)pos;
                put32_le(buf + pos, val);
                pos += 5;
                if (pos + 4 > code_len) break;
                al = bl;
                continue;
            }
            al = buf[pos++];
        }
    } else if (filt == 0x46 || filt == 0x49) {
        for (size_t i = 0; i + 5 <= code_len; ++i) {
            bool match = false;
            size_t joff = 0;
            if (buf[i] == 0xE8 || buf[i] == 0xE9) {
                match = true;
                joff = i + 1;
            } else if (i + 6 <= code_len && buf[i] == 0x0F && (buf[i + 1] & 0xF0u) == 0x80u) {
                match = true;
                joff = i + 2;
            }
            if (match && joff + 4 <= code_len && buf[joff] == cto) {
                uint32_t b1 = buf[joff + 1];
                uint32_t b2 = buf[joff + 2];
                uint32_t b3 = buf[joff + 3];
                uint32_t val = (b3 | (b2 << 8) | (b1 << 16)) - (uint32_t)joff;
                put32_le(buf + joff, val);
                i = joff + 3;
            }
        }
    } else if (filt >= 0x11 && filt <= 0x16) {
        bool allow_e9 = (filt >= 0x14);
        for (size_t i = 0; i + 5 <= code_len; ++i) {
            if (buf[i] == 0xE8 || (allow_e9 && buf[i] == 0xE9)) {
                uint32_t b0 = buf[i + 1], b1 = buf[i + 2], b2 = buf[i + 3], b3 = buf[i + 4];
                uint32_t val = ((filt & 0x0Fu) >= 3)
                    ? (b3 | (b2 << 8) | (b1 << 16) | (b0 << 24))
                    : (b0 | (b1 << 8) | (b2 << 16) | (b3 << 24));
                val -= (uint32_t)(i + 1);
                put32_le(buf + i + 1, val);
                i += 4;
            }
        }
    }
}

static void relocate_rsrc_dir(uint8_t *rsrc, size_t rsrc_sz, size_t dir_off, int32_t rva_delta) {
    if (dir_off + 16 > rsrc_sz) return;
    uint16_t n_named = u16_le(rsrc + dir_off + 12);
    uint16_t n_id = u16_le(rsrc + dir_off + 14);
    uint32_t total = (uint32_t)n_named + (uint32_t)n_id;
    size_t ent_off = dir_off + 16;
    for (uint32_t i = 0; i < total; ++i) {
        if (ent_off + (size_t)i * 8 + 8 > rsrc_sz) break;
        uint32_t off_to_data = u32_le(rsrc + ent_off + i * 8 + 4);
        if (off_to_data & 0x80000000u) {
            uint32_t child_dir = off_to_data & 0x7FFFFFFFu;
            relocate_rsrc_dir(rsrc, rsrc_sz, child_dir, rva_delta);
        } else {
            size_t leaf_off = off_to_data;
            if (leaf_off + 16 <= rsrc_sz) {
                uint32_t old_rva = u32_le(rsrc + leaf_off);
                put32_le(rsrc + leaf_off, (uint32_t)((int32_t)old_rva + rva_delta));
            }
        }
    }
}

bool zc_pe_ensure_unpacked(zc_pe_t *pe, zc_upx_log_fn logger, bool *out_was_upx) {
    if (out_was_upx) *out_was_upx = false;
    if (!pe || !pe->data || !pe->nt) return false;

    bool unpacked_any = false;
    if (zc_pe_is_popcap_container(pe)) {
        if (!unwrap_popcap_container(pe, logger)) {
            return false;
        }
        unpacked_any = true;
    }

    if (!zc_pe_is_upx(pe)) {
        if (strip_authenticode_overlay(pe, logger)) {
            unpacked_any = true;
        }
        if (out_was_upx) *out_was_upx = unpacked_any;
        return true;
    }

    if (out_was_upx) *out_was_upx = true;
    if (logger) logger("[UPX] UPX-packed executable detected; unpacking natively in RAM...");

    /* Locate "UPX!" packheader */
    size_t scan = pe->size < 0x4000 ? pe->size : 0x4000;
    size_t upx_hdr_off = (size_t)-1;
    for (size_t i = 0; i + 32 <= scan; ++i) {
        if (memcmp(pe->data + i, "UPX!", 4) == 0) {
            upx_hdr_off = i;
            break;
        }
    }
    if (upx_hdr_off == (size_t)-1) {
        if (logger) logger("[ERROR] [UPX] Signature detected but UPX! packheader not found.");
        return false;
    }

    uint8_t method = pe->data[upx_hdr_off + 6];
    uint32_t u_len = u32_le(pe->data + upx_hdr_off + 16);
    uint32_t c_len = u32_le(pe->data + upx_hdr_off + 20);
    uint8_t filt = pe->data[upx_hdr_off + 28];
    uint8_t cto = pe->data[upx_hdr_off + 29];

    const IMAGE_SECTION_HEADER *upx1 = zc_pe_find_section(pe, "UPX1");
    if (!upx1) {
        for (WORD i = 0; i < pe->num_sections; ++i) {
            if (pe->sections[i].PointerToRawData != 0 && pe->sections[i].SizeOfRawData >= c_len) {
                upx1 = &pe->sections[i];
                break;
            }
        }
    }
    if (!upx1 || u_len < 0x1000 || u_len > 64u * 1024u * 1024u ||
        (size_t)upx1->PointerToRawData + c_len > pe->size) {
        if (logger) logger("[ERROR] [UPX] Compressed section UPX1 metadata is invalid or truncated.");
        return false;
    }

    uint8_t *raw_dec = (uint8_t *)calloc(1, u_len);
    if (!raw_dec) return false;

    const uint8_t *comp_ptr = pe->data + upx1->PointerToRawData;
    bool dec_ok = false;
    if (method == 2 || method == 5 || method == 8) {
        dec_ok = upx_decompress_nrv(method, comp_ptr, c_len, raw_dec, u_len);
    } else if (method == 14) {
        dec_ok = upx_decompress_lzma(comp_ptr, c_len, raw_dec, u_len);
    } else {
        char log_buf[128];
        snprintf(log_buf, sizeof(log_buf), "[ERROR] [UPX] Unsupported compression method %u.", (unsigned)method);
        if (logger) logger(log_buf);
        free(raw_dec);
        return false;
    }

    if (!dec_ok) {
        if (logger) logger("[ERROR] [UPX] In-memory stream decompression failed.");
        free(raw_dec);
        return false;
    }

    /* Locate saved original IMAGE_NT_HEADERS32 & sections at raw_dec + pe_hdr_off */
    uint32_t orig_pe_off = u32_le(raw_dec + u_len - 4);
    if (orig_pe_off + sizeof(IMAGE_NT_HEADERS32) > u_len ||
        memcmp(raw_dec + orig_pe_off, "PE\0\0", 4) != 0) {
        if (logger) logger("[ERROR] [UPX] Could not locate saved original PE header inside stream.");
        free(raw_dec);
        return false;
    }

    IMAGE_NT_HEADERS32 orig_nt;
    memcpy(&orig_nt, raw_dec + orig_pe_off, sizeof(orig_nt));
    WORD orig_nsec = orig_nt.FileHeader.NumberOfSections;
    WORD orig_opt_sz = orig_nt.FileHeader.SizeOfOptionalHeader;
    size_t orig_sec_off = (size_t)orig_pe_off + 24u + orig_opt_sz;
    if (orig_nsec == 0 || orig_nsec > 32 || orig_sec_off + (size_t)orig_nsec * 40u > u_len) {
        free(raw_dec);
        return false;
    }

    const IMAGE_SECTION_HEADER *orig_secs = (const IMAGE_SECTION_HEADER *)(raw_dec + orig_sec_off);
    uint32_t va_base = orig_secs[0].VirtualAddress;

    size_t trailer_off = orig_sec_off + (size_t)orig_nsec * 40u;
    uint32_t imp_stream_off = (trailer_off + 4 <= u_len - 4) ? u32_le(raw_dec + trailer_off) : 0;

    /* Unfilter executable section(s) */
    size_t code_limit = orig_secs[0].SizeOfRawData;
    if (orig_secs[0].Misc.VirtualSize > code_limit) code_limit = orig_secs[0].Misc.VirtualSize;
    if (code_limit > orig_pe_off) code_limit = orig_pe_off;
    upx_unfilter_x86(raw_dec, code_limit, filt, cto);

    /* Determine output PE file buffer size */
    uint32_t hdr_size = align_up_u32(pe->pe_offset + 24u + orig_opt_sz + (uint32_t)orig_nsec * 40u,
                                     orig_nt.OptionalHeader.FileAlignment);
    if (hdr_size < orig_nt.OptionalHeader.SizeOfHeaders) {
        hdr_size = orig_nt.OptionalHeader.SizeOfHeaders;
    }

    size_t out_file_end = hdr_size;
    for (WORD i = 0; i < orig_nsec; ++i) {
        if (orig_secs[i].SizeOfRawData > 0) {
            size_t sec_end = (size_t)orig_secs[i].PointerToRawData + orig_secs[i].SizeOfRawData;
            if (sec_end > out_file_end) out_file_end = sec_end;
        }
    }

    uint8_t *out_buf = (uint8_t *)calloc(1, out_file_end);
    if (!out_buf) { free(raw_dec); return false; }

    /* Copy DOS header/stub from packed PE up to pe->pe_offset, write saved NT & section headers */
    size_t dos_copy = (pe->pe_offset <= out_file_end) ? pe->pe_offset : out_file_end;
    memcpy(out_buf, pe->data, dos_copy);
    if (orig_opt_sz == sizeof(IMAGE_OPTIONAL_HEADER32)) {
        memcpy(out_buf + pe->pe_offset, &orig_nt, sizeof(orig_nt));
    } else {
        memcpy(out_buf + pe->pe_offset, raw_dec + orig_pe_off, 24u + orig_opt_sz);
    }
    memcpy(out_buf + pe->pe_offset + 24u + orig_opt_sz, orig_secs, (size_t)orig_nsec * 40u);

    const IMAGE_SECTION_HEADER *upx_rsrc = zc_pe_find_section(pe, ".rsrc");
    uint32_t orig_rsrc_rva = orig_nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE].VirtualAddress;

    for (WORD i = 0; i < orig_nsec; ++i) {
        const IMAGE_SECTION_HEADER *s = &orig_secs[i];
        if (s->SizeOfRawData == 0 || s->PointerToRawData == 0) continue;
        if ((size_t)s->PointerToRawData + s->SizeOfRawData > out_file_end) continue;

        if (upx_rsrc && orig_rsrc_rva != 0 && s->VirtualAddress == orig_rsrc_rva &&
            upx_rsrc->SizeOfRawData > 0 && (size_t)upx_rsrc->PointerToRawData + upx_rsrc->SizeOfRawData <= pe->size) {
            uint32_t copy_rsrc = s->SizeOfRawData;
            if (copy_rsrc > upx_rsrc->SizeOfRawData) copy_rsrc = upx_rsrc->SizeOfRawData;
            memcpy(out_buf + s->PointerToRawData, pe->data + upx_rsrc->PointerToRawData, copy_rsrc);
            int32_t delta = (int32_t)orig_rsrc_rva - (int32_t)upx_rsrc->VirtualAddress;
            if (delta != 0) {
                relocate_rsrc_dir(out_buf + s->PointerToRawData, s->SizeOfRawData, 0, delta);
            }
        } else if (s->VirtualAddress >= va_base) {
            size_t dec_off = (size_t)(s->VirtualAddress - va_base);
            if (dec_off < orig_pe_off) {
                size_t avail = orig_pe_off - dec_off;
                size_t to_copy = (s->SizeOfRawData < avail) ? s->SizeOfRawData : avail;
                memcpy(out_buf + s->PointerToRawData, raw_dec + dec_off, to_copy);
            }
        }
    }

    zc_pe_t new_pe;
    if (!zc_pe_load_memory(out_buf, out_file_end, &new_pe)) {
        free(out_buf);
        free(raw_dec);
        return false;
    }
    free(out_buf);

    /* Reconstruct clean PE Import Directory from UPX compact import stream */
    if (imp_stream_off != 0 && imp_stream_off < orig_pe_off &&
        pe->nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress != 0) {

        uint32_t upx_imp_dir_rva = pe->nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;

        /* Pass 1: count descriptors & bytes needed for descriptors + INT + HintNames + DLL names */
        typedef struct {
            char dll_name[128];
            uint32_t iat_rva;
            uint32_t first_item_idx;
            uint32_t item_count;
        } upx_imp_dll_t;

        typedef struct {
            bool is_ord;
            uint16_t ord;
            char name[128];
        } upx_imp_item_t;

        upx_imp_dll_t *dlls = (upx_imp_dll_t *)calloc(64, sizeof(upx_imp_dll_t));
        size_t item_cap = 1024;
        upx_imp_item_t *items = (upx_imp_item_t *)calloc(item_cap, sizeof(upx_imp_item_t));
        uint32_t dll_cnt = 0;
        uint32_t item_cnt = 0;

        if (!dlls || !items) {
            free(dlls); free(items); free(raw_dec); zc_pe_free(&new_pe); return false;
        }

        size_t p = imp_stream_off;
        while (p + 8 <= orig_pe_off) {
            uint32_t dll_off = u32_le(raw_dec + p);
            uint32_t iat_rel = u32_le(raw_dec + p + 4);
            p += 8;
            if (dll_off == 0) break;
            if (dll_cnt >= 63) break;

            DWORD str_off = zc_pe_rva_to_offset(pe, upx_imp_dir_rva + dll_off);
            if (str_off == (DWORD)-1 || str_off >= pe->size) break;

            upx_imp_dll_t *d = &dlls[dll_cnt];
            strncpy(d->dll_name, (const char *)(pe->data + str_off), sizeof(d->dll_name) - 1);
            d->iat_rva = va_base + iat_rel;
            d->first_item_idx = item_cnt;
            d->item_count = 0;

            while (p < orig_pe_off && raw_dec[p] != 0) {
                uint8_t tag = raw_dec[p++];
                if (item_cnt >= item_cap) {
                    item_cap *= 2;
                    upx_imp_item_t *ni = (upx_imp_item_t *)realloc(items, item_cap * sizeof(upx_imp_item_t));
                    if (!ni) break;
                    items = ni;
                }
                upx_imp_item_t *it = &items[item_cnt++];
                memset(it, 0, sizeof(*it));
                if (tag == 1) {
                    const char *fn = (const char *)(raw_dec + p);
                    size_t fn_len = 0;
                    while (p + fn_len < orig_pe_off && raw_dec[p + fn_len] != 0) fn_len++;
                    size_t cpy = (fn_len < sizeof(it->name) - 1) ? fn_len : sizeof(it->name) - 1;
                    memcpy(it->name, fn, cpy);
                    it->name[cpy] = '\0';
                    p += fn_len + 1;
                    d->item_count++;
                } else if (tag == 0xFF && p + 2 <= orig_pe_off) {
                    it->is_ord = true;
                    it->ord = u16_le(raw_dec + p);
                    p += 2;
                    d->item_count++;
                } else {
                    item_cnt--;
                    break;
                }
            }
            if (p < orig_pe_off && raw_dec[p] == 0) p++;
            dll_cnt++;
        }

        if (dll_cnt > 0) {
            size_t desc_bytes = ((size_t)dll_cnt + 1u) * sizeof(IMAGE_IMPORT_DESCRIPTOR);
            size_t int_bytes = 0;
            size_t names_bytes = 0;
            for (uint32_t i = 0; i < dll_cnt; ++i) {
                int_bytes += ((size_t)dlls[i].item_count + 1u) * 4u;
                names_bytes += strlen(dlls[i].dll_name) + 1u;
                for (uint32_t j = 0; j < dlls[i].item_count; ++j) {
                    const upx_imp_item_t *it = &items[dlls[i].first_item_idx + j];
                    if (!it->is_ord) {
                        names_bytes += 2u + strlen(it->name) + 1u;
                        if (names_bytes & 1u) names_bytes++;
                    }
                }
            }
            size_t imp_sec_sz = align_up_u32((uint32_t)(desc_bytes + int_bytes + names_bytes), 16u);
            uint8_t *imp_sec = (uint8_t *)calloc(1, imp_sec_sz);
            if (!imp_sec) {
                free(dlls); free(items); free(raw_dec); zc_pe_free(&new_pe); return false;
            }

            IMAGE_SECTION_HEADER *sec = zc_pe_add_section(&new_pe, ".upximp", imp_sec, imp_sec_sz, 0x40000040u, (DWORD)imp_sec_sz);
            free(imp_sec);
            if (!sec) {
                free(dlls); free(items); free(raw_dec); zc_pe_free(&new_pe); return false;
            }

            uint32_t sec_rva = sec->VirtualAddress;
            uint8_t *sec_ptr = new_pe.data + sec->PointerToRawData;
            size_t int_cur = desc_bytes;
            size_t str_cur = desc_bytes + int_bytes;

            for (uint32_t i = 0; i < dll_cnt; ++i) {
                IMAGE_IMPORT_DESCRIPTOR *desc = (IMAGE_IMPORT_DESCRIPTOR *)(sec_ptr + i * sizeof(IMAGE_IMPORT_DESCRIPTOR));
                size_t dll_str_off = str_cur;
                size_t dll_len = strlen(dlls[i].dll_name) + 1u;
                memcpy(sec_ptr + dll_str_off, dlls[i].dll_name, dll_len);
                str_cur += dll_len;

                desc->OriginalFirstThunk = sec_rva + (uint32_t)int_cur;
                desc->TimeDateStamp = 0;
                desc->ForwarderChain = 0;
                desc->Name = sec_rva + (uint32_t)dll_str_off;
                desc->FirstThunk = dlls[i].iat_rva;

                for (uint32_t j = 0; j < dlls[i].item_count; ++j) {
                    const upx_imp_item_t *it = &items[dlls[i].first_item_idx + j];
                    uint32_t thunk_val;
                    if (it->is_ord) {
                        thunk_val = 0x80000000u | (uint32_t)it->ord;
                    } else {
                        if (str_cur & 1u) str_cur++;
                        size_t hn_off = str_cur;
                        put32_le(sec_ptr + hn_off, 0); /* Hint = 0 */
                        size_t fn_len = strlen(it->name) + 1u;
                        memcpy(sec_ptr + hn_off + 2u, it->name, fn_len);
                        str_cur += 2u + fn_len;
                        thunk_val = sec_rva + (uint32_t)hn_off;
                    }

                    put32_le(sec_ptr + int_cur, thunk_val);
                    int_cur += 4u;

                    DWORD iat_slot_off = zc_pe_rva_to_offset(&new_pe, dlls[i].iat_rva + j * 4u);
                    if (iat_slot_off != (DWORD)-1 && iat_slot_off + 4u <= new_pe.size) {
                        put32_le(new_pe.data + iat_slot_off, thunk_val);
                    }
                }
                put32_le(sec_ptr + int_cur, 0);
                int_cur += 4u;

                DWORD iat_end_off = zc_pe_rva_to_offset(&new_pe, dlls[i].iat_rva + dlls[i].item_count * 4u);
                if (iat_end_off != (DWORD)-1 && iat_end_off + 4u <= new_pe.size) {
                    put32_le(new_pe.data + iat_end_off, 0);
                }
            }

            zc_pe_set_data_directory(&new_pe, IMAGE_DIRECTORY_ENTRY_IMPORT, sec_rva, (DWORD)desc_bytes);
            /* Note: UPX cleared IAT dir or left scattered IATs; clear IAT DataDir cleanly until patch_imports migrates */
            zc_pe_set_data_directory(&new_pe, IMAGE_DIRECTORY_ENTRY_IAT, 0, 0);
        }

        free(dlls);
        free(items);
    }

    /* Strip base relocs and Authenticode certificate directory unless already stripped safely */
    if (new_pe.nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_SECURITY) {
        zc_pe_set_data_directory(&new_pe, IMAGE_DIRECTORY_ENTRY_SECURITY, 0, 0);
    }
    new_pe.nt->OptionalHeader.DllCharacteristics &= (WORD)~IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE;
    zc_pe_update_checksum(&new_pe);

    zc_pe_free(pe);
    *pe = new_pe;
    free(raw_dec);

    if (logger) {
        char log_buf[160];
        snprintf(log_buf, sizeof(log_buf), "  [OK] Unpacked UPX (method %u, %u sections recovered, OEP 0x%08X)",
                 (unsigned)method, (unsigned)pe->num_sections,
                 (unsigned)(pe->image_base + pe->nt->OptionalHeader.AddressOfEntryPoint));
        logger(log_buf);
    }
    return true;
}
