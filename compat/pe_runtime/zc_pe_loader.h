#ifndef ZC_PE_LOADER_H
#define ZC_PE_LOADER_H

#include <stddef.h>
#include <stdint.h>
#include <unicorn/unicorn.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ZcPeImportEntry {
    char dll_name[64];
    char func_name[128];
    uint16_t ordinal;
    uint32_t iat_va;
    uint32_t stub_va;
} ZcPeImportEntry;

typedef struct ZcPeExportEntry {
    char name[128];
    uint16_t ordinal;
    uint32_t rva;
} ZcPeExportEntry;

typedef struct ZcPeImage {
    char path[512];
    char module_name[64];
    uint32_t image_base;
    uint32_t preferred_base;
    uint32_t image_size;
    uint32_t entry_va;
    uint32_t tls_index_va;
    uint32_t tls_callbacks_va;
    int is_dll;

    ZcPeImportEntry *imports;
    uint32_t import_count;

    ZcPeExportEntry *exports;
    uint32_t export_count;
} ZcPeImage;

/**
 * Callback invoked by the PE loader to resolve an import slot into a 32-bit
 * guest thunk address (e.g. inside the 0x7F000000 stub zone or another loaded DLL).
 */
typedef uint32_t (*ZcPeImportResolveFn)(const char *dll_name,
                                        const char *func_name,
                                        uint16_t ordinal,
                                        uint32_t iat_va,
                                        void *user_data);

/**
 * Load a PE32 executable or DLL from disk into Unicorn guest memory.
 * Pass preferred_base == 0 to use OptionalHeader.ImageBase (recommended for EXE).
 */
int zc_pe_load_file(uc_engine *uc, const char *pe_path, uint32_t override_base,
                    ZcPeImportResolveFn resolver, void *resolver_ctx,
                    ZcPeImage *out_img);

/**
 * Look up an exported RVA->VA inside a loaded PE image by name or ordinal.
 * Returns 0 if not found.
 */
uint32_t zc_pe_find_export(const ZcPeImage *img, const char *name_or_ord);

/**
 * Release host-side metadata buffers owned by ZcPeImage.
 */
void zc_pe_free(ZcPeImage *img);

#ifdef __cplusplus
}
#endif

#endif /* ZC_PE_LOADER_H */
