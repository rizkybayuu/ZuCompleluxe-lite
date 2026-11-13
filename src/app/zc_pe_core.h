#ifndef ZC_PE_CORE_H
#define ZC_PE_CORE_H

#include <windows.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t *data;
    size_t size;
    size_t capacity;
    IMAGE_DOS_HEADER *dos;
    IMAGE_NT_HEADERS32 *nt;
    IMAGE_SECTION_HEADER *sections;
    WORD num_sections;
    DWORD image_base;
    DWORD pe_offset;
} zc_pe_t;

bool zc_pe_load(const char *path, zc_pe_t *pe);
bool zc_pe_load_memory(const void *buffer, size_t size, zc_pe_t *pe);
bool zc_pe_save(const char *path, const zc_pe_t *pe);
void zc_pe_free(zc_pe_t *pe);

DWORD zc_pe_rva_to_offset(const zc_pe_t *pe, DWORD rva);
DWORD zc_pe_offset_to_rva(const zc_pe_t *pe, DWORD offset);
DWORD zc_pe_va_to_offset(const zc_pe_t *pe, DWORD va);
DWORD zc_pe_offset_to_va(const zc_pe_t *pe, DWORD offset);

IMAGE_SECTION_HEADER *zc_pe_find_section(const zc_pe_t *pe, const char *name);

IMAGE_SECTION_HEADER *zc_pe_add_section(
    zc_pe_t *pe,
    const char *name,
    const void *raw_data,
    size_t raw_size,
    DWORD characteristics,
    DWORD virtual_size
);

bool zc_pe_set_data_directory(zc_pe_t *pe, int index, DWORD rva, DWORD size);
DWORD zc_pe_compute_checksum(const void *data, size_t size, DWORD pe_offset);
void zc_pe_update_checksum(zc_pe_t *pe);

/* AOB scanner with wildcard '??' or '?' support (returns file offset or (DWORD)-1) */
DWORD zc_pe_aob_scan(const uint8_t *data, size_t data_len, const char *pattern);
DWORD zc_pe_aob_scan_section(const zc_pe_t *pe, const char *section_name, const char *pattern);

#ifdef __cplusplus
}
#endif

#endif /* ZC_PE_CORE_H */
