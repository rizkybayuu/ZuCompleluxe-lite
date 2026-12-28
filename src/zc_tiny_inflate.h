/*
 * zc_tiny_inflate.h - Self-contained RFC 1950 (zlib) + RFC 1951 (deflate) inflater.
 *
 * Zero external dependencies (no zlib1.dll, no libz.a).
 * Heap-allocates decode workspace (~12 KB) to stay safe on small worker stacks.
 */
#ifndef ZC_TINY_INFLATE_H
#define ZC_TINY_INFLATE_H

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZCT_OK             0
#define ZCT_ERR_CORRUPT   -1
#define ZCT_ERR_HEADER    -2
#define ZCT_ERR_MEM       -3
#define ZCT_ERR_OVERFLOW  -4
#define ZCT_ERR_CHECKSUM  -5

#define ZCT_MAXBITS 15
#define ZCT_MAXLCODES 288
#define ZCT_MAXDCODES 32

typedef struct {
    int16_t count[ZCT_MAXBITS + 1];
    int16_t symbol[ZCT_MAXLCODES];
} ZctHuff;

typedef struct {
    const uint8_t *in;
    size_t in_len;
    size_t in_pos;
    uint32_t bitbuf;
    int bitcnt;

    uint8_t *out;
    size_t out_cap;
    size_t out_pos;

    ZctHuff lencode;
    ZctHuff distcode;
    int16_t lengths[ZCT_MAXLCODES + ZCT_MAXDCODES];
} ZctState;

static inline int zct_bits(ZctState *s, int need)
{
    uint32_t val = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->in_pos >= s->in_len) return -1;
        val |= ((uint32_t)s->in[s->in_pos++]) << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = val >> need;
    s->bitcnt -= need;
    return (int)(val & ((1u << need) - 1u));
}

static inline int zct_construct(ZctHuff *h, const int16_t *length, int n)
{
    int16_t offs[ZCT_MAXBITS + 1];
    int len;
    for (len = 0; len <= ZCT_MAXBITS; ++len) h->count[len] = 0;
    for (int sym = 0; sym < n; ++sym) {
        int l = length[sym];
        if (l < 0 || l > ZCT_MAXBITS) return -1;
        h->count[l]++;
    }
    if (h->count[0] == n) return 0;

    int left = 1;
    for (len = 1; len <= ZCT_MAXBITS; ++len) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return left;
    }

    offs[1] = 0;
    for (len = 1; len < ZCT_MAXBITS; ++len) {
        offs[len + 1] = (int16_t)(offs[len] + h->count[len]);
    }
    for (int sym = 0; sym < n; ++sym) {
        int l = length[sym];
        if (l != 0) h->symbol[offs[l]++] = (int16_t)sym;
    }
    return left;
}

static inline int zct_decode(ZctState *s, const ZctHuff *h)
{
    int code = 0, first = 0, index = 0;
    uint32_t bitbuf = s->bitbuf;
    int left = s->bitcnt;
    const int16_t *next = h->count + 1;
    for (int len = 1; len <= ZCT_MAXBITS; ++len) {
        if (left == 0) {
            if (s->in_pos >= s->in_len) return -1;
            bitbuf |= ((uint32_t)s->in[s->in_pos++]) << 0;
            left = 8;
        }
        code |= (int)(bitbuf & 1u);
        bitbuf >>= 1;
        left--;
        int count = *next++;
        if (code - count < first) {
            s->bitbuf = bitbuf;
            s->bitcnt = left;
            return h->symbol[index + (code - first)];
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static inline int zct_codes(ZctState *s, const ZctHuff *lencode, const ZctHuff *distcode)
{
    static const int16_t k_lens[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static const int16_t k_lext[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static const int16_t k_dists[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
        8193, 12289, 16385, 24577
    };
    static const int16_t k_dext[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };

    for (;;) {
        int sym = zct_decode(s, lencode);
        if (sym < 0) return ZCT_ERR_CORRUPT;
        if (sym < 256) {
            if (s->out_pos >= s->out_cap) return ZCT_ERR_OVERFLOW;
            s->out[s->out_pos++] = (uint8_t)sym;
        } else if (sym == 256) {
            return ZCT_OK;
        } else {
            sym -= 257;
            if (sym >= 29) return ZCT_ERR_CORRUPT;
            int eb = zct_bits(s, k_lext[sym]);
            if (eb < 0) return ZCT_ERR_CORRUPT;
            size_t len = (size_t)k_lens[sym] + (size_t)eb;

            int dsym = zct_decode(s, distcode);
            if (dsym < 0 || dsym >= 30) return ZCT_ERR_CORRUPT;
            int db = zct_bits(s, k_dext[dsym]);
            if (db < 0) return ZCT_ERR_CORRUPT;
            size_t dist = (size_t)k_dists[dsym] + (size_t)db;
            if (dist == 0 || dist > s->out_pos) return ZCT_ERR_CORRUPT;
            if (s->out_pos + len > s->out_cap) return ZCT_ERR_OVERFLOW;

            for (size_t i = 0; i < len; ++i) {
                s->out[s->out_pos] = s->out[s->out_pos - dist];
                s->out_pos++;
            }
        }
    }
}

static inline int zct_stored(ZctState *s)
{
    s->bitbuf = 0;
    s->bitcnt = 0;
    if (s->in_pos + 4u > s->in_len) return ZCT_ERR_CORRUPT;
    uint16_t len = (uint16_t)s->in[s->in_pos] | ((uint16_t)s->in[s->in_pos + 1] << 8);
    uint16_t nlen = (uint16_t)s->in[s->in_pos + 2] | ((uint16_t)s->in[s->in_pos + 3] << 8);
    s->in_pos += 4u;
    if ((uint16_t)(~len) != nlen) return ZCT_ERR_CORRUPT;
    if (s->in_pos + (size_t)len > s->in_len) return ZCT_ERR_CORRUPT;
    if (s->out_pos + (size_t)len > s->out_cap) return ZCT_ERR_OVERFLOW;
    if (len) memcpy(s->out + s->out_pos, s->in + s->in_pos, len);
    s->in_pos += len;
    s->out_pos += len;
    return ZCT_OK;
}

static inline int zct_fixed(ZctState *s)
{
    int sym;
    for (sym = 0; sym < 144; ++sym) s->lengths[sym] = 8;
    for (; sym < 256; ++sym) s->lengths[sym] = 9;
    for (; sym < 280; ++sym) s->lengths[sym] = 7;
    for (; sym < 288; ++sym) s->lengths[sym] = 8;
    if (zct_construct(&s->lencode, s->lengths, 288) != 0) return ZCT_ERR_CORRUPT;
    for (sym = 0; sym < 30; ++sym) s->lengths[sym] = 5;
    if (zct_construct(&s->distcode, s->lengths, 30) < 0) return ZCT_ERR_CORRUPT;
    return zct_codes(s, &s->lencode, &s->distcode);
}

static inline int zct_dynamic(ZctState *s)
{
    static const uint8_t k_order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    int nlen = zct_bits(s, 5);
    int ndist = zct_bits(s, 5);
    int ncode = zct_bits(s, 4);
    if (nlen < 0 || ndist < 0 || ncode < 0) return ZCT_ERR_CORRUPT;
    nlen += 257;
    ndist += 1;
    ncode += 4;
    if (nlen > 286 || ndist > 30) return ZCT_ERR_CORRUPT;

    int idx;
    for (idx = 0; idx < ncode; ++idx) {
        int b = zct_bits(s, 3);
        if (b < 0) return ZCT_ERR_CORRUPT;
        s->lengths[k_order[idx]] = (int16_t)b;
    }
    for (; idx < 19; ++idx) s->lengths[k_order[idx]] = 0;
    if (zct_construct(&s->lencode, s->lengths, 19) != 0) return ZCT_ERR_CORRUPT;

    idx = 0;
    while (idx < nlen + ndist) {
        int sym = zct_decode(s, &s->lencode);
        if (sym < 0) return ZCT_ERR_CORRUPT;
        if (sym < 16) {
            s->lengths[idx++] = (int16_t)sym;
        } else {
            int16_t len = 0;
            int rep = 0;
            if (sym == 16) {
                if (idx == 0) return ZCT_ERR_CORRUPT;
                len = s->lengths[idx - 1];
                int eb = zct_bits(s, 2);
                if (eb < 0) return ZCT_ERR_CORRUPT;
                rep = 3 + eb;
            } else if (sym == 17) {
                int eb = zct_bits(s, 3);
                if (eb < 0) return ZCT_ERR_CORRUPT;
                rep = 3 + eb;
            } else {
                int eb = zct_bits(s, 7);
                if (eb < 0) return ZCT_ERR_CORRUPT;
                rep = 11 + eb;
            }
            if (idx + rep > nlen + ndist) return ZCT_ERR_CORRUPT;
            while (rep--) s->lengths[idx++] = len;
        }
    }
    if (s->lengths[256] == 0) return ZCT_ERR_CORRUPT;
    if (zct_construct(&s->lencode, s->lengths, nlen) < 0) return ZCT_ERR_CORRUPT;
    if (zct_construct(&s->distcode, s->lengths + nlen, ndist) < 0) return ZCT_ERR_CORRUPT;
    return zct_codes(s, &s->lencode, &s->distcode);
}

static inline uint32_t zct_adler32(const uint8_t *data, size_t len)
{
    uint32_t s1 = 1u, s2 = 0u;
    size_t i = 0u;
    while (i < len) {
        size_t chunk = len - i;
        if (chunk > 5552u) chunk = 5552u;
        for (size_t j = 0; j < chunk; ++j) {
            s1 += data[i + j];
            s2 += s1;
        }
        s1 %= 65521u;
        s2 %= 65521u;
        i += chunk;
    }
    return (s2 << 16) | s1;
}

/* Decompresses an RFC 1950 zlib stream from src[0..src_len) into dst[0..*dst_len).
 * On success returns ZCT_OK and sets *dst_len to exact uncompressed byte count. */
static inline int zc_zlib_uncompress(uint8_t *dst, size_t *dst_len, const uint8_t *src, size_t src_len)
{
    if (!dst || !dst_len || !src || src_len < 6u) return ZCT_ERR_HEADER;
    uint8_t cmf = src[0];
    uint8_t flg = src[1];
    if ((cmf & 0x0Fu) != 8u) return ZCT_ERR_HEADER;
    if ((cmf >> 4) > 7u) return ZCT_ERR_HEADER;
    if ((((uint32_t)cmf << 8) | (uint32_t)flg) % 31u != 0u) return ZCT_ERR_HEADER;
    if (flg & 0x20u) return ZCT_ERR_HEADER; /* FDICT not supported */

    ZctState *s = (ZctState *)calloc(1, sizeof(ZctState));
    if (!s) return ZCT_ERR_MEM;
    s->in = src + 2u;
    s->in_len = src_len - 6u; /* reserve 4-byte Adler-32 trailer */
    s->out = dst;
    s->out_cap = *dst_len;

    int rc = ZCT_OK;
    int last = 0;
    do {
        last = zct_bits(s, 1);
        int type = zct_bits(s, 2);
        if (last < 0 || type < 0) { rc = ZCT_ERR_CORRUPT; break; }
        if (type == 0) rc = zct_stored(s);
        else if (type == 1) rc = zct_fixed(s);
        else if (type == 2) rc = zct_dynamic(s);
        else rc = ZCT_ERR_CORRUPT;
    } while (!last && rc == ZCT_OK);

    size_t out_n = s->out_pos;
    free(s);
    if (rc != ZCT_OK) return rc;

    const uint8_t *tr = src + src_len - 4u;
    uint32_t want = ((uint32_t)tr[0] << 24) | ((uint32_t)tr[1] << 16) |
                    ((uint32_t)tr[2] << 8)  | (uint32_t)tr[3];
    if (zct_adler32(dst, out_n) != want) return ZCT_ERR_CHECKSUM;

    *dst_len = out_n;
    return ZCT_OK;
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_TINY_INFLATE_H */
