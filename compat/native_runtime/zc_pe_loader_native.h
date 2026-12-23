#ifndef ZC_PE_LOADER_NATIVE_H
#define ZC_PE_LOADER_NATIVE_H

#include "zc_native_cpu.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ZcNativePeImportEntry {
    char     dll_name[64];
    char     func_name[128];
    uint16_t ordinal;
    uint32_t iat_va;
    uint32_t stub_va;
} ZcNativePeImportEntry;

typedef struct ZcNativePeExportEntry {
    char     name[128];
    uint16_t ordinal;
    uint32_t rva;
} ZcNativePeExportEntry;

typedef struct ZcNativePeSection {
    char     name[12];
    uint32_t va;
    uint32_t vsize;
    uint32_t raw_size;
    uint32_t chars;
} ZcNativePeSection;

typedef struct ZcNativePeImage {
    char     path[512];
    char     module_name[64];
    uint32_t image_base;
    uint32_t preferred_base;
    uint32_t image_size;
    uint32_t entry_va;
    uint32_t tls_start_va;
    uint32_t tls_end_va;
    uint32_t tls_zero_fill;
    uint32_t tls_index_va;
    uint32_t tls_callbacks_va;
    int      is_dll;

    ZcNativePeImportEntry *imports;
    uint32_t               import_count;

    ZcNativePeExportEntry *exports;
    uint32_t               export_count;

    ZcNativePeSection      sections[32];
    uint32_t               section_count;
} ZcNativePeImage;

typedef uint32_t (*ZcNativePeImportResolveFn)(const char *dll_name,
                                              const char *func_name,
                                              uint16_t ordinal,
                                              uint32_t iat_va,
                                              void *user_data);

int zc_native_pe_load_file(ZcMemArena *arena, const char *pe_path, uint32_t override_base,
                           ZcNativePeImportResolveFn resolver, void *resolver_ctx,
                           ZcNativePeImage *out_img);

uint32_t zc_native_pe_find_export(const ZcNativePeImage *img, const char *name_or_ord);

void zc_native_pe_free(ZcNativePeImage *img);

#ifdef __cplusplus
}
#endif

#endif /* ZC_PE_LOADER_NATIVE_H */
