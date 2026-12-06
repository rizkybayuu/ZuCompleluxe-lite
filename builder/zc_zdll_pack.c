/* Build-time helper: packs DLLs with "ZCZL" + zlib-9 compression, stamps PE, and appends full-game ZIP overlays. */
#ifdef _WIN32
#include <windows.h>
#define strcasecmp _stricmp
#else
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v); p[1] = (uint8_t)(v >> 8); }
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

typedef struct {
    char disk_path[1024];
    char zip_name[1024];
    uint32_t crc;
    uint32_t uncomp_sz;
    uint32_t comp_sz;
    uint32_t local_off;
    uint16_t method;
} ZipPackItem;

typedef struct {
    ZipPackItem *items;
    size_t count;
    size_t cap;
} ZipPackList;

static bool zip_ignore_name(const char *name) {
    if (!name || !*name) return true;
    if (name[0] == '.') return true;
    if (strcasecmp(name, "Thumbs.db") == 0) return true;
    if (strcasecmp(name, "desktop.ini") == 0) return true;
    return false;
}

static bool zip_collect_dir(ZipPackList *list, const char *disk_dir, const char *rel_prefix) {
#ifdef _WIN32
    char pattern[1024];
    snprintf(pattern, sizeof(pattern), "%s\\*", disk_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        if (zip_ignore_name(fd.cFileName)) continue;
        char child_disk[1024], child_rel[1024];
        snprintf(child_disk, sizeof(child_disk), "%s/%s", disk_dir, fd.cFileName);
        snprintf(child_rel, sizeof(child_rel), "%s/%s", rel_prefix, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!zip_collect_dir(list, child_disk, child_rel)) { FindClose(h); return false; }
        } else {
            if (list->count == list->cap) {
                size_t nc = list->cap ? list->cap * 2 : 64;
                ZipPackItem *np = (ZipPackItem *)realloc(list->items, nc * sizeof(ZipPackItem));
                if (!np) { FindClose(h); return false; }
                list->items = np;
                list->cap = nc;
            }
            ZipPackItem *it = &list->items[list->count++];
            memset(it, 0, sizeof(*it));
            snprintf(it->disk_path, sizeof(it->disk_path), "%s", child_disk);
            snprintf(it->zip_name, sizeof(it->zip_name), "%s", child_rel);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return true;
#else
    DIR *dir = opendir(disk_dir);
    if (!dir) return false;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (zip_ignore_name(ent->d_name)) continue;
        char child_disk[1024], child_rel[1024];
        snprintf(child_disk, sizeof(child_disk), "%s/%s", disk_dir, ent->d_name);
        snprintf(child_rel, sizeof(child_rel), "%s/%s", rel_prefix, ent->d_name);
        struct stat st;
        if (stat(child_disk, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!zip_collect_dir(list, child_disk, child_rel)) { closedir(dir); return false; }
        } else if (S_ISREG(st.st_mode)) {
            if (list->count == list->cap) {
                size_t nc = list->cap ? list->cap * 2 : 64;
                ZipPackItem *np = (ZipPackItem *)realloc(list->items, nc * sizeof(ZipPackItem));
                if (!np) { closedir(dir); return false; }
                list->items = np;
                list->cap = nc;
            }
            ZipPackItem *it = &list->items[list->count++];
            memset(it, 0, sizeof(*it));
            snprintf(it->disk_path, sizeof(it->disk_path), "%s", child_disk);
            snprintf(it->zip_name, sizeof(it->zip_name), "%s", child_rel);
        }
    }
    closedir(dir);
    return true;
#endif
}

static int zip_cmp_items(const void *a, const void *b) {
    const ZipPackItem *ia = (const ZipPackItem *)a;
    const ZipPackItem *ib = (const ZipPackItem *)b;
    return strcmp(ia->zip_name, ib->zip_name);
}

static bool deflate_raw(const uint8_t *src, size_t src_len, uint8_t **out_buf, size_t *out_len) {
    *out_buf = NULL;
    *out_len = 0;
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    if (deflateInit2(&zs, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) return false;
    uLong cap = deflateBound(&zs, (uLong)src_len);
    uint8_t *dst = (uint8_t *)malloc((size_t)cap + 16);
    if (!dst) { deflateEnd(&zs); return false; }
    zs.next_in = (Bytef *)src;
    zs.avail_in = (uInt)src_len;
    zs.next_out = dst;
    zs.avail_out = (uInt)(cap + 16);
    int rc = deflate(&zs, Z_FINISH);
    size_t written = (size_t)zs.total_out;
    deflateEnd(&zs);
    if (rc != Z_STREAM_END) { free(dst); return false; }
    *out_buf = dst;
    *out_len = written;
    return true;
}

static size_t pe_clean_end_offset(const uint8_t *buf, size_t sz) {
    if (sz < 0x100 || buf[0] != 'M' || buf[1] != 'Z') return sz;
    uint32_t pe_off = rd32(buf + 0x3C);
    if (pe_off + 0x98 > sz || memcmp(buf + pe_off, "PE\0\0", 4) != 0) return sz;
    uint16_t nsec = rd16(buf + pe_off + 6);
    uint16_t opt_sz = rd16(buf + pe_off + 20);
    size_t sec_off = (size_t)pe_off + 24 + (size_t)opt_sz;
    if (sec_off + (size_t)nsec * 40 > sz) return sz;
    size_t pe_end = 0;
    for (uint16_t i = 0; i < nsec; ++i) {
        const uint8_t *s = buf + sec_off + (size_t)i * 40;
        uint32_t rsz = rd32(s + 16);
        uint32_t rptr = rd32(s + 20);
        if (rsz > 0 && (size_t)rptr + (size_t)rsz > pe_end) {
            pe_end = (size_t)rptr + (size_t)rsz;
        }
    }
    if (pe_end > 0) {
        uint32_t sym_off = rd32(buf + pe_off + 12);
        uint32_t num_syms = rd32(buf + pe_off + 16);
        if ((size_t)sym_off >= pe_end && num_syms > 0 &&
            (uint64_t)sym_off + (uint64_t)num_syms * 18ULL + 4ULL <= (uint64_t)sz) {
            size_t str_off = (size_t)sym_off + (size_t)num_syms * 18u;
            uint32_t str_sz = rd32(buf + str_off);
            if (str_sz >= 4u && (uint64_t)str_off + (uint64_t)str_sz <= (uint64_t)sz &&
                str_off + (size_t)str_sz > pe_end) {
                pe_end = str_off + (size_t)str_sz;
            }
        }
    }
    return (pe_end > 0 && pe_end <= sz) ? pe_end : sz;
}

static int cmd_append_zip(const char *exe_path, int argc, char **argv) {
    size_t exe_sz = 0;
    uint8_t *exe_raw = read_entire_file(exe_path, &exe_sz);
    if (!exe_raw) {
        fprintf(stderr, "[ERROR] Failed to read %s\n", exe_path);
        return 1;
    }
    size_t pe_base_sz = pe_clean_end_offset(exe_raw, exe_sz);

    ZipPackList list;
    memset(&list, 0, sizeof(list));
    for (int a = 3; a + 1 < argc; a += 2) {
        const char *src_dir = argv[a];
        const char *zip_prefix = argv[a + 1];
        char norm_prefix[256];
        snprintf(norm_prefix, sizeof(norm_prefix), "%s", zip_prefix);
        size_t plen = strlen(norm_prefix);
        while (plen > 0 && (norm_prefix[plen - 1] == '/' || norm_prefix[plen - 1] == '\\')) {
            norm_prefix[--plen] = '\0';
        }
        if (!zip_collect_dir(&list, src_dir, norm_prefix)) {
            free(exe_raw);
            free(list.items);
            fprintf(stderr, "[ERROR] Failed collecting files under %s\n", src_dir);
            return 1;
        }
    }
    if (list.count == 0) {
        free(exe_raw);
        free(list.items);
        fprintf(stderr, "[ERROR] No files collected for trailing ZIP overlay\n");
        return 1;
    }
    qsort(list.items, list.count, sizeof(ZipPackItem), zip_cmp_items);

    FILE *fp = fopen(exe_path, "wb");
    if (!fp) {
        free(exe_raw);
        free(list.items);
        fprintf(stderr, "[ERROR] Failed to open %s for writing\n", exe_path);
        return 1;
    }
    if (fwrite(exe_raw, 1, pe_base_sz, fp) != pe_base_sz) {
        fclose(fp);
        free(exe_raw);
        free(list.items);
        return 1;
    }
    free(exe_raw);

    uint32_t zip_cursor = 0;
    for (size_t i = 0; i < list.count; ++i) {
        ZipPackItem *it = &list.items[i];
        size_t fsz = 0;
        uint8_t *fdata = read_entire_file(it->disk_path, &fsz);
        if (!fdata) {
            /* Handle 0-byte file gracefully */
            FILE *tf = fopen(it->disk_path, "rb");
            if (!tf) { fclose(fp); free(list.items); return 1; }
            fclose(tf);
            fdata = (uint8_t *)malloc(1);
            fsz = 0;
        }
        uint32_t crc = (uint32_t)crc32(0L, fdata, (uInt)fsz);
        uint8_t *comp = NULL;
        size_t clen = 0;
        uint16_t method = 0;
        const uint8_t *payload = fdata;
        size_t pay_len = fsz;
        if (fsz > 0 && deflate_raw(fdata, fsz, &comp, &clen) && clen < fsz) {
            method = 8;
            payload = comp;
            pay_len = clen;
        }

        uint16_t nlen = (uint16_t)strlen(it->zip_name);
        uint8_t lfh[30];
        memset(lfh, 0, sizeof(lfh));
        wr32(lfh + 0, 0x04034B50u);
        wr16(lfh + 4, 20);
        wr16(lfh + 6, 0);
        wr16(lfh + 8, method);
        wr16(lfh + 10, 0);
        wr16(lfh + 12, 0x5421u);
        wr32(lfh + 14, crc);
        wr32(lfh + 18, (uint32_t)pay_len);
        wr32(lfh + 22, (uint32_t)fsz);
        wr16(lfh + 26, nlen);
        wr16(lfh + 28, 0);

        it->crc = crc;
        it->uncomp_sz = (uint32_t)fsz;
        it->comp_sz = (uint32_t)pay_len;
        it->local_off = zip_cursor;
        it->method = method;

        if (fwrite(lfh, 1, 30, fp) != 30 ||
            fwrite(it->zip_name, 1, nlen, fp) != nlen ||
            (pay_len > 0 && fwrite(payload, 1, pay_len, fp) != pay_len)) {
            free(comp);
            free(fdata);
            fclose(fp);
            free(list.items);
            return 1;
        }
        zip_cursor += 30u + (uint32_t)nlen + (uint32_t)pay_len;
        free(comp);
        free(fdata);
    }

    uint32_t cd_off = zip_cursor;
    uint32_t cd_sz = 0;
    for (size_t i = 0; i < list.count; ++i) {
        const ZipPackItem *it = &list.items[i];
        uint16_t nlen = (uint16_t)strlen(it->zip_name);
        uint8_t cdh[46];
        memset(cdh, 0, sizeof(cdh));
        wr32(cdh + 0, 0x02014B50u);
        wr16(cdh + 4, 20);
        wr16(cdh + 6, 20);
        wr16(cdh + 8, 0);
        wr16(cdh + 10, it->method);
        wr16(cdh + 12, 0);
        wr16(cdh + 14, 0x5421u);
        wr32(cdh + 16, it->crc);
        wr32(cdh + 20, it->comp_sz);
        wr32(cdh + 24, it->uncomp_sz);
        wr16(cdh + 28, nlen);
        wr32(cdh + 42, it->local_off);
        if (fwrite(cdh, 1, 46, fp) != 46 || fwrite(it->zip_name, 1, nlen, fp) != nlen) {
            fclose(fp);
            free(list.items);
            return 1;
        }
        cd_sz += 46u + (uint32_t)nlen;
    }

    uint8_t eocd[22];
    memset(eocd, 0, sizeof(eocd));
    wr32(eocd + 0, 0x06054B50u);
    wr16(eocd + 8, (uint16_t)list.count);
    wr16(eocd + 10, (uint16_t)list.count);
    wr32(eocd + 12, cd_sz);
    wr32(eocd + 16, cd_off);
    if (fwrite(eocd, 1, 22, fp) != 22) {
        fclose(fp);
        free(list.items);
        return 1;
    }
    fclose(fp);
    printf("Appended %zu assets/full-game files as trailing ZIP overlay (zip=%u bytes)\n",
           list.count, cd_off + cd_sz + 22u);
    free(list.items);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage:\n  %s pack <in.dll> <out.zdll>\n  %s stage <in.dll> <out.dll>\n  %s stamp <pe_file>\n  %s append-zip <exe_file> <src_dir> <zip_prefix> [<src_dir2> <zip_prefix2> ...]\n", argv[0], argv[0], argv[0], argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "stage") == 0 && argc >= 4) {
        size_t raw_sz = 0;
        uint8_t *raw = read_entire_file(argv[2], &raw_sz);
        if (!raw) {
            fprintf(stderr, "[ERROR] Failed to read %s\n", argv[2]);
            return 1;
        }
        bool dummy = false;
        pe_fix_stamp_and_checksum(raw, raw_sz, &dummy);
        bool ok = write_entire_file(argv[3], raw, raw_sz);
        free(raw);
        if (!ok) {
            fprintf(stderr, "[ERROR] Failed to write %s\n", argv[3]);
            return 1;
        }
        return 0;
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

    if (strcmp(argv[1], "append-zip") == 0 && argc >= 5 && ((argc - 3) % 2) == 0) {
        return cmd_append_zip(argv[2], argc, argv);
    }

    fprintf(stderr, "[ERROR] Unknown command: %s\n", argv[1]);
    return 1;
}
