#ifndef ZC_ANDROID_PE_PATCHER_H
#define ZC_ANDROID_PE_PATCHER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_ANDROID_COMP_COUNT 144

typedef void (*zc_android_log_fn)(const char *msg);

typedef struct {
    bool valid;
    bool has_images;
    bool has_sounds;
    bool has_properties;
    bool has_levels;
    bool has_exe;
    bool has_backup;
    bool is_patched;
    bool is_lite_patched;
    bool is_full_game_assets;
    bool has_modules_dir;
    int  module_count;
    int  patched_w;
    int  patched_h;
    char exe_name[128];
} zc_android_dir_status_t;

typedef struct {
    const char *target_dir;
    const char *assets_root_dir; /* Optional unpacked assets dir containing patch-only/ and full-game/ */
    bool        is_lite;
    bool        full_game_mode;
    bool        official_spheres;
    int         width;
    int         height;
    const bool *comp_checked;   /* NULL = all enabled, or array of ZC_ANDROID_COMP_COUNT bools */
    zc_android_log_fn logger;
} zc_android_patch_opts_t;

typedef struct {
    bool     success;
    uint32_t patched_checksum;
    int      patched_w;
    int      patched_h;
    char     exe_path[512];
    char     message[512];
} zc_android_patch_result_t;

/* Inspects target Zuma Deluxe folder (case-insensitive) for vanilla/patched/backup status. */
bool zc_android_inspect_zuma_dir(const char *dir_path, zc_android_dir_status_t *out_status);

/* Runs the real Windows C PE patching pipeline on <dir>/Zuma.exe with immutable bak/Zuma.exe backup. */
bool zc_android_patch_game(const zc_android_patch_opts_t *opts, zc_android_patch_result_t *out_result);

/* Restores original Zuma.exe from bak/Zuma.exe and removes generated ZuCompleluxe patch artifacts. */
bool zc_android_restore_game(
    const char *dir_path,
    zc_android_log_fn logger,
    char *err_buf,
    size_t err_buf_sz
);

#ifdef __cplusplus
}
#endif

#endif /* ZC_ANDROID_PE_PATCHER_H */
