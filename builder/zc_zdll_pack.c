/* Build-time helper: packs DLLs with "ZCZL" + zlib-9 compression and ensures valid PE TimeDateStamp & CheckSum. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v); p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

static uint32_t pe_checksum(const uint8_t *data, size_t size, size_t csum_off) {
    uint64_t sum = 0;
    size_t i = 0;
    while (i + 1 < size) {
        if (i == csum_off || i == csum_off + 2) {
            i += 2;
            continue;
        }
        uint16_t w = (uint16_t)data[i] | ((uint16_t)data[i + 1] << 8);
        sum += w;
        if (sum > 0xFFFFFFFFULL) sum = (sum & 0xFFFFFFFFULL) + (sum >> 32);
        i += 2;
    }
    if (i < size) {
        sum += data[i];
        if (sum > 0xFFFFFFFFULL) sum = (sum & 0xFFFFFFFFULL) + (sum >> 32);
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFFULL) + (sum >> 16);
    }
    return (uint32_t)(sum + size);
}

static void pe_fix_stamp_and_checksum(uint8_t *buf, size_t sz, bool *out_modified) {
    if (out_modified) *out_modified = false;
    if (sz < 0x100 || buf[0] != 'M' || buf[1] != 'Z') return;
    uint32_t pe_off = rd32(buf + 0x3C);
    if (pe_off + 0x98 > sz || memcmp(buf + pe_off, "PE\0\0", 4) != 0) return;

    uint32_t old_ts = rd32(buf + pe_off + 8);
    if (old_ts == 0) {
        uint32_t now_ts = (uint32_t)time(NULL);
        if (now_ts == 0) now_ts = 0x69000000u;
        wr32(buf + pe_off + 8, now_ts);
        if (out_modified) *out_modified = true;
    }

    size_t opt_off = (size_t)pe_off + 24;
    uint16_t magic = rd16(buf + opt_off);
    if (magic != 0x010B && magic != 0x020B) return;

    size_t csum_off = opt_off + 64;
    if (csum_off + 4 > sz) return;
    uint32_t old_csum = rd32(buf + csum_off);
    uint32_t new_csum = pe_checksum(buf, sz, csum_off);
    if (old_csum != new_csum) {
        wr32(buf + csum_off, new_csum);
        if (out_modified) *out_modified = true;
    }
}

static uint8_t *read_entire_file(const char *path, size_t *out_sz) {
    *out_sz = 0;
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    if (fsz <= 0) { fclose(fp); return NULL; }
    fseek(fp, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)fsz);
    if (!buf) { fclose(fp); return NULL; }
    if (fread(buf, 1, (size_t)fsz, fp) != (size_t)fsz) {
        free(buf);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    *out_sz = (size_t)fsz;
    return buf;
}

static bool write_entire_file(const char *path, const void *buf, size_t sz) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    bool ok = (fwrite(buf, 1, sz, fp) == sz);
    fclose(fp);
    return ok;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage:\n  %s pack <in.dll> <out.zdll>\n  %s stamp <pe_file>\n", argv[0], argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "pack") == 0 && argc >= 4) {
        size_t raw_sz = 0;
        uint8_t *raw = read_entire_file(argv[2], &raw_sz);
        if (!raw) {
            fprintf(stderr, "[ERROR] Failed to read %s\n", argv[2]);
            return 1;
        }
        bool dummy = false;
        pe_fix_stamp_and_checksum(raw, raw_sz, &dummy);

        uLongf comp_cap = compressBound((uLong)raw_sz);
        uint8_t *out = (uint8_t *)malloc(8 + (size_t)comp_cap);
        if (!out) { free(raw); return 1; }
        memcpy(out, "ZCZL", 4);
        wr32(out + 4, (uint32_t)raw_sz);

        uLongf comp_len = comp_cap;
        int rc = compress2(out + 8, &comp_len, raw, (uLong)raw_sz, 9);
        free(raw);
        if (rc != Z_OK) {
            free(out);
            fprintf(stderr, "[ERROR] compress2 failed (%d) for %s\n", rc, argv[2]);
            return 1;
        }
        bool ok = write_entire_file(argv[3], out, 8 + (size_t)comp_len);
        free(out);
        if (!ok) {
            fprintf(stderr, "[ERROR] Failed to write %s\n", argv[3]);
            return 1;
        }
        return 0;
    }

    if (strcmp(argv[1], "stamp") == 0) {
        size_t sz = 0;
        uint8_t *buf = read_entire_file(argv[2], &sz);
        if (!buf) {
            fprintf(stderr, "[ERROR] Failed to read %s\n", argv[2]);
            return 1;
        }
        bool modified = false;
        pe_fix_stamp_and_checksum(buf, sz, &modified);
        if (modified && !write_entire_file(argv[2], buf, sz)) {
            free(buf);
            fprintf(stderr, "[ERROR] Failed to write %s\n", argv[2]);
            return 1;
        }
        free(buf);
        return 0;
    }

    fprintf(stderr, "[ERROR] Unknown command: %s\n", argv[1]);
    return 1;
}
