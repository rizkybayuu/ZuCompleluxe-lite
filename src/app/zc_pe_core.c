#include "zc_pe_core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static inline DWORD align_up(DWORD val, DWORD alignment) {
    if (alignment <= 1) return val;
    return (val + alignment - 1) / alignment * alignment;
}

static bool refresh_pointers(zc_pe_t *pe) {
    if (!pe || !pe->data || pe->size < sizeof(IMAGE_DOS_HEADER)) return false;
    pe->dos = (IMAGE_DOS_HEADER *)pe->data;
    if (pe->dos->e_magic != IMAGE_DOS_SIGNATURE) return false;

    pe->pe_offset = (DWORD)pe->dos->e_lfanew;
    if (pe->pe_offset + sizeof(IMAGE_NT_HEADERS32) > pe->size) return false;

    pe->nt = (IMAGE_NT_HEADERS32 *)(pe->data + pe->pe_offset);
    if (pe->nt->Signature != IMAGE_NT_SIGNATURE) return false;
    if (pe->nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return false;

    pe->num_sections = pe->nt->FileHeader.NumberOfSections;
    pe->image_base = pe->nt->OptionalHeader.ImageBase;
    pe->sections = IMAGE_FIRST_SECTION(pe->nt);
    return true;
}

bool zc_pe_load(const char *path, zc_pe_t *pe) {
    if (!path || !pe) return false;
    memset(pe, 0, sizeof(zc_pe_t));

    FILE *f = fopen(path, "rb");
    if (!f) return false;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (sz <= 0 || sz > 128 * 1024 * 1024) {
        fclose(f);
        return false;
    }

    size_t cap = (size_t)sz + 1024 * 1024; /* 1MB extra headroom for appended sections */
    pe->data = (uint8_t *)malloc(cap);
    if (!pe->data) {
        fclose(f);
        return false;
    }

    if (fread(pe->data, 1, sz, f) != (size_t)sz) {
        free(pe->data);
        memset(pe, 0, sizeof(zc_pe_t));
        fclose(f);
        return false;
    }
    fclose(f);

    pe->size = (size_t)sz;
    pe->capacity = cap;

    if (!refresh_pointers(pe)) {
        free(pe->data);
        memset(pe, 0, sizeof(zc_pe_t));
        return false;
    }

    return true;
}

bool zc_pe_load_memory(const void *buffer, size_t size, zc_pe_t *pe) {
    if (!buffer || size < sizeof(IMAGE_DOS_HEADER) || !pe) return false;
    memset(pe, 0, sizeof(zc_pe_t));

    size_t cap = size + 1024 * 1024;
    pe->data = (uint8_t *)malloc(cap);
    if (!pe->data) return false;

    memcpy(pe->data, buffer, size);
    pe->size = size;
    pe->capacity = cap;

    if (!refresh_pointers(pe)) {
        free(pe->data);
        memset(pe, 0, sizeof(zc_pe_t));
        return false;
    }
    return true;
}

bool zc_pe_save(const char *path, const zc_pe_t *pe) {
    if (!path || !pe || !pe->data || pe->size == 0) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    size_t written = fwrite(pe->data, 1, pe->size, f);
    fclose(f);
    return (written == pe->size);
}

void zc_pe_free(zc_pe_t *pe) {
    if (!pe) return;
    if (pe->data) free(pe->data);
    memset(pe, 0, sizeof(zc_pe_t));
}

DWORD zc_pe_rva_to_offset(const zc_pe_t *pe, DWORD rva) {
    if (!pe || !pe->sections) return (DWORD)-1;
    for (WORD i = 0; i < pe->num_sections; ++i) {
        const IMAGE_SECTION_HEADER *sec = &pe->sections[i];
        DWORD span = sec->Misc.VirtualSize > sec->SizeOfRawData ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (rva >= sec->VirtualAddress && rva < sec->VirtualAddress + span) {
            return sec->PointerToRawData + (rva - sec->VirtualAddress);
        }
    }
    return (DWORD)-1;
}

DWORD zc_pe_offset_to_rva(const zc_pe_t *pe, DWORD offset) {
    if (!pe || !pe->sections) return (DWORD)-1;
    for (WORD i = 0; i < pe->num_sections; ++i) {
        const IMAGE_SECTION_HEADER *sec = &pe->sections[i];
        if (offset >= sec->PointerToRawData && offset < sec->PointerToRawData + sec->SizeOfRawData) {
            return sec->VirtualAddress + (offset - sec->PointerToRawData);
        }
    }
    return (DWORD)-1;
}

DWORD zc_pe_va_to_offset(const zc_pe_t *pe, DWORD va) {
    if (!pe) return (DWORD)-1;
    return zc_pe_rva_to_offset(pe, va - pe->image_base);
}

DWORD zc_pe_offset_to_va(const zc_pe_t *pe, DWORD offset) {
    if (!pe) return (DWORD)-1;
    DWORD rva = zc_pe_offset_to_rva(pe, offset);
    if (rva == (DWORD)-1) return (DWORD)-1;
    return pe->image_base + rva;
}

IMAGE_SECTION_HEADER *zc_pe_find_section(const zc_pe_t *pe, const char *name) {
    if (!pe || !pe->sections || !name) return NULL;
    char sec_name[9] = {0};
    for (WORD i = 0; i < pe->num_sections; ++i) {
        memcpy(sec_name, pe->sections[i].Name, 8);
        sec_name[8] = '\0';
        if (strncmp(sec_name, name, 8) == 0) {
            return &pe->sections[i];
        }
    }
    return NULL;
}

IMAGE_SECTION_HEADER *zc_pe_add_section(
    zc_pe_t *pe,
    const char *name,
    const void *raw_data,
    size_t raw_size,
    DWORD characteristics,
    DWORD virtual_size
) {
    if (!pe || !name || !raw_data) return NULL;
    if (zc_pe_find_section(pe, name)) return NULL; /* already exists */

    DWORD sec_align = pe->nt->OptionalHeader.SectionAlignment;
    DWORD file_align = pe->nt->OptionalHeader.FileAlignment;

    /* 1. Calculate free space in PE header for new 40-byte section header */
    size_t hdr_table_off = (size_t)pe->pe_offset + 4 + sizeof(IMAGE_FILE_HEADER) + pe->nt->FileHeader.SizeOfOptionalHeader;
    size_t new_hdr_pos = hdr_table_off + pe->num_sections * sizeof(IMAGE_SECTION_HEADER);

    DWORD first_raw = pe->nt->OptionalHeader.SizeOfHeaders;
    for (WORD i = 0; i < pe->num_sections; ++i) {
        if (pe->sections[i].PointerToRawData > 0 && pe->sections[i].PointerToRawData < first_raw) {
            first_raw = pe->sections[i].PointerToRawData;
        }
    }
    if (new_hdr_pos + sizeof(IMAGE_SECTION_HEADER) > first_raw) {
        return NULL; /* Header space exhausted */
    }

    /* 2. Compute new VirtualAddress */
    DWORD max_vaddr = 0;
    DWORD max_span = 0;
    for (WORD i = 0; i < pe->num_sections; ++i) {
        DWORD span = pe->sections[i].Misc.VirtualSize > pe->sections[i].SizeOfRawData ?
                     pe->sections[i].Misc.VirtualSize : pe->sections[i].SizeOfRawData;
        if (pe->sections[i].VirtualAddress >= max_vaddr) {
            max_vaddr = pe->sections[i].VirtualAddress;
            max_span = span;
        }
    }
    DWORD new_vaddr = align_up(max_vaddr + max_span, sec_align);

    /* 3. Compute raw sizes and offsets */
    DWORD aligned_raw_sz = align_up((DWORD)raw_size, file_align);
    DWORD v_size = virtual_size > 0 ? virtual_size : (DWORD)raw_size;
    if (v_size < aligned_raw_sz) v_size = aligned_raw_sz;

    DWORD aligned_file_len = align_up((DWORD)pe->size, file_align);
    size_t needed_cap = aligned_file_len + aligned_raw_sz;
    if (needed_cap > pe->capacity) {
        size_t new_cap = needed_cap + 1024 * 1024;
        uint8_t *new_buf = (uint8_t *)realloc(pe->data, new_cap);
        if (!new_buf) return NULL;
        pe->data = new_buf;
        pe->capacity = new_cap;
        refresh_pointers(pe);
    }

    if (pe->size < aligned_file_len) {
        memset(pe->data + pe->size, 0, aligned_file_len - pe->size);
        pe->size = aligned_file_len;
    }

    DWORD new_raw_offset = (DWORD)pe->size;
    memcpy(pe->data + new_raw_offset, raw_data, raw_size);
    if (aligned_raw_sz > raw_size) {
        memset(pe->data + new_raw_offset + raw_size, 0, aligned_raw_sz - raw_size);
    }
    pe->size = new_raw_offset + aligned_raw_sz;

    /* 4. Write section header (40 bytes) */
    IMAGE_SECTION_HEADER *new_sec = (IMAGE_SECTION_HEADER *)(pe->data + new_hdr_pos);
    memset(new_sec, 0, sizeof(IMAGE_SECTION_HEADER));
    size_t nlen = strlen(name);
    memcpy(new_sec->Name, name, nlen > 8 ? 8 : nlen);
    new_sec->Misc.VirtualSize = v_size;
    new_sec->VirtualAddress = new_vaddr;
    new_sec->SizeOfRawData = aligned_raw_sz;
    new_sec->PointerToRawData = new_raw_offset;
    new_sec->Characteristics = characteristics;

    /* 5. Update PE headers */
    pe->nt->FileHeader.NumberOfSections++;
    pe->num_sections++;
    pe->nt->OptionalHeader.SizeOfImage = align_up(new_vaddr + v_size, sec_align);

    refresh_pointers(pe);
    return zc_pe_find_section(pe, name);
}

bool zc_pe_set_data_directory(zc_pe_t *pe, int index, DWORD rva, DWORD size) {
    if (!pe || !pe->nt || index < 0 || index >= IMAGE_NUMBEROF_DIRECTORY_ENTRIES) return false;
    pe->nt->OptionalHeader.DataDirectory[index].VirtualAddress = rva;
    pe->nt->OptionalHeader.DataDirectory[index].Size = size;
    return true;
}

DWORD zc_pe_compute_checksum(const void *data, size_t size, DWORD pe_offset) {
    if (!data || size == 0) return 0;
    const uint8_t *bytes = (const uint8_t *)data;
    size_t checksum_offset = (size_t)pe_offset + 0x58; /* OptionalHeader.CheckSum offset in PE32 */

    uint64_t checksum = 0;
    size_t remainder = size % 4;
    size_t limit = size - remainder;

    for (size_t i = 0; i < limit; i += 4) {
        if (i == checksum_offset) continue;
        uint32_t dword = *(const uint32_t *)(bytes + i);
        checksum += dword;
        if (checksum > 0xFFFFFFFFULL) {
            checksum = (checksum & 0xFFFFFFFFULL) + (checksum >> 32);
        }
    }

    if (remainder) {
        uint32_t val = 0;
        for (size_t j = 0; j < remainder; ++j) {
            val |= ((uint32_t)bytes[limit + j]) << (j * 8);
        }
        checksum += val;
        if (checksum > 0xFFFFFFFFULL) {
            checksum = (checksum & 0xFFFFFFFFULL) + (checksum >> 32);
        }
    }

    checksum = (checksum & 0xFFFF) + (checksum >> 16);
    checksum = checksum + (checksum >> 16);
    checksum = checksum & 0xFFFF;
    return (DWORD)((checksum + size) & 0xFFFFFFFFULL);
}

void zc_pe_update_checksum(zc_pe_t *pe) {
    if (!pe || !pe->nt) return;
    pe->nt->OptionalHeader.CheckSum = 0;
    pe->nt->OptionalHeader.CheckSum = zc_pe_compute_checksum(pe->data, pe->size, pe->pe_offset);
}

/* Parse pattern string e.g. "8B 4E ?? E8" into byte array and mask */
DWORD zc_pe_aob_scan(const uint8_t *data, size_t data_len, const char *pattern) {
    if (!data || data_len == 0 || !pattern) return (DWORD)-1;

    uint8_t pat_bytes[256];
    uint8_t pat_mask[256]; /* 1 for exact match, 0 for wildcard */
    size_t pat_len = 0;

    const char *p = pattern;
    while (*p && pat_len < sizeof(pat_bytes)) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;

        if (*p == '?') {
            pat_bytes[pat_len] = 0;
            pat_mask[pat_len] = 0;
            p++;
            if (*p == '?') p++;
            pat_len++;
        } else {
            char hex[3] = { p[0], p[1], '\0' };
            if (!isxdigit((unsigned char)p[0]) || !isxdigit((unsigned char)p[1])) {
                break;
            }
            pat_bytes[pat_len] = (uint8_t)strtoul(hex, NULL, 16);
            pat_mask[pat_len] = 1;
            p += 2;
            pat_len++;
        }
    }

    if (pat_len == 0 || pat_len > data_len) return (DWORD)-1;

    size_t max_idx = data_len - pat_len;
    for (size_t i = 0; i <= max_idx; ++i) {
        bool match = true;
        for (size_t j = 0; j < pat_len; ++j) {
            if (pat_mask[j] && data[i + j] != pat_bytes[j]) {
                match = false;
                break;
            }
        }
        if (match) {
            return (DWORD)i;
        }
    }

    return (DWORD)-1;
}

DWORD zc_pe_aob_scan_section(const zc_pe_t *pe, const char *section_name, const char *pattern) {
    if (!pe || !section_name || !pattern) return (DWORD)-1;
    IMAGE_SECTION_HEADER *sec = zc_pe_find_section(pe, section_name);
    if (!sec || sec->PointerToRawData + sec->SizeOfRawData > pe->size) return (DWORD)-1;

    DWORD off = zc_pe_aob_scan(pe->data + sec->PointerToRawData, sec->SizeOfRawData, pattern);
    if (off == (DWORD)-1) return (DWORD)-1;
    return sec->PointerToRawData + off;
}
