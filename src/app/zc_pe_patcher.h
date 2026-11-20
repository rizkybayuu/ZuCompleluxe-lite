#ifndef ZC_PE_PATCHER_H
#define ZC_PE_PATCHER_H

#include <windows.h>
#include <stdbool.h>
#include <stddef.h>
#include "zc_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ZC_COMP_COUNT
#define ZC_COMP_COUNT 135
#endif

typedef struct {
    char target_zuma_dir[MAX_PATH];
    char target_exe_name[MAX_PATH];
    int width;
    int height;
    bool is_lite;
    bool official_spheres;
    bool full_game_mode;
    bool comp_checked[ZC_COMP_COUNT];
    zc_log_fn logger;
} zc_patch_options_t;

typedef struct {
    bool success;
    char message[512];
    DWORD patched_checksum;
    int files_extracted;
} zc_patch_result_t;

/* Patches Zuma Deluxe with ZuCompleluxe engine */
bool zc_pe_patch_game(const zc_patch_options_t *opts, zc_patch_result_t *out_result);

/* Restores original Zuma.exe from modules\bak\Zuma.exe */
bool zc_restore_vanilla(const char *target_zuma_dir, zc_log_fn logger);

/* Checks if target directory has a valid Zuma Deluxe installation */
bool zc_is_valid_zuma_dir(const char *dir_path, char *out_exe_name, size_t out_exe_len);

/* Checks if Zuma Deluxe in target directory is already patched */
bool zc_is_already_patched(const char *dir_path);

#ifdef __cplusplus
}
#endif

#endif /* ZC_PE_PATCHER_H */
