#ifndef ZC_VFS_H
#define ZC_VFS_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int  dir_exists;
    int  has_exe;
    char exe_name[128];
    int  has_levels_xml;
    int  has_main_pak;
    int  pak_entries;
    int  has_resources_xml;
    int  has_music_mo3;
    int  has_zumatest_log;
    int  level_count;
    int  is_valid;
} ZcPcDirReport;

int zc_vfs_resolve_file(const char *root_dir, const char *rel_path, char *out_abs, size_t out_cap);
int zc_vfs_resolve_dir(const char *root_dir, const char *rel_dir, char *out_abs, size_t out_cap);
int zc_vfs_resolve_image(const char *root_dir, const char *subdir, const char *stem, char *out_abs, size_t out_cap);
void zc_vfs_invalidate_cache(void);
int zc_pak_probe(const char *pak_path, int *out_entry_count);
void zc_vfs_validate_pc_dir(const char *root_dir, ZcPcDirReport *out);
void zc_vfs_format_report(const ZcPcDirReport *rep, char *out_buf, size_t out_cap);

#endif /* ZC_VFS_H */
