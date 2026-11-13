#!/usr/bin/env python3
"""
update_level_resources.py - Automates registration of custom level assets
into zc_resource.h, zucompleluxe.rc, zucompleluxe_lite.rc, and zc_resource.c.
"""

import os
import sys

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LEVELS_DIR = os.path.join(PROJECT_ROOT, "assets", "full-game", "levels")
RC_H = os.path.join(PROJECT_ROOT, "src", "app", "zc_resource.h")
RC_C = os.path.join(PROJECT_ROOT, "src", "app", "zc_resource.c")
RC_FULL = os.path.join(PROJECT_ROOT, "res", "zucompleluxe.rc")
RC_LITE = os.path.join(PROJECT_ROOT, "res", "zucompleluxe_lite.rc")

def get_level_assets():
    common_files = []
    overlay_bases = set()
    for dirpath, _, filenames in os.walk(LEVELS_DIR):
        for f in filenames:
            full = os.path.join(dirpath, f)
            rel = os.path.relpath(full, LEVELS_DIR).replace('\\', '/')
            if rel.endswith("overlay.webp"):
                overlay_bases.add(rel[:-5]) # path without .webp
            elif rel.endswith("overlay.png"):
                overlay_bases.add(rel[:-4]) # path without .png
            else:
                common_files.append(rel)
    return sorted(common_files), sorted(overlay_bases)

def main():
    common_files, overlays = get_level_assets()
    print(f"[INFO] Found {len(common_files)} common files and {len(overlays)} overlays.")

    # 1. Update zc_resource.h
    # Assign IDs:
    # 2400..2459: common files
    # 2460..2467: overlays
    with open(RC_H, "r", encoding="utf-8") as f:
        rc_h_content = f.read()

    # Build #define block
    lines_h = ["\n/* Custom Level Assets (2400 - 2467) */\n"]
    res_id = 2400
    id_map = {}
    for f in common_files:
        var_name = "IDR_LVL_" + f.replace("/", "_").replace(".", "_").replace("-", "_").upper()
        lines_h.append(f"#define {var_name:<36} {res_id}\n")
        id_map[f] = (res_id, var_name)
        res_id += 1

    for ov in overlays:
        # e.g. spiralc/overlay
        var_name = "IDR_LVL_" + ov.replace("/", "_").replace(".", "_").replace("-", "_").upper()
        lines_h.append(f"#define {var_name:<36} {res_id}\n")
        id_map[ov] = (res_id, var_name)
        res_id += 1

    decl = "/* Extracts custom levels for Full-Game mode into <target_zuma_dir>\\levels */\n" \
           "bool zc_resource_extract_levels(const char *target_zuma_dir, bool is_lite, zc_log_fn logger);\n\n"

    # Insert before #ifdef __cplusplus or zc_resource_extract_assets
    if "/* Custom Level Assets" in rc_h_content:
        # Already present, replace the section
        import re
        rc_h_content = re.sub(r'/\* Custom Level Assets.*?(?=/\* Extracts custom levels|\#ifdef __cplusplus)', ''.join(lines_h) + '\n', rc_h_content, flags=re.DOTALL)
        if "zc_resource_extract_levels" not in rc_h_content:
            rc_h_content = rc_h_content.replace("#ifdef __cplusplus", decl + "#ifdef __cplusplus")
    else:
        # Insert before #ifdef __cplusplus
        rc_h_content = rc_h_content.replace("#ifdef __cplusplus", ''.join(lines_h) + '\n' + decl + "#ifdef __cplusplus")

    with open(RC_H, "w", encoding="utf-8") as f:
        f.write(rc_h_content)
    print(f"[OK] Updated {RC_H}")

    # 2. Update res/zucompleluxe.rc (if present)
    if os.path.exists(RC_FULL):
        rc_full_lines = ["\n/* Custom Level Assets (Full-Game Mode) */\n"]
        for f in common_files:
            rid, _ = id_map[f]
            rc_full_lines.append(f'{rid} RCDATA "assets/full-game/levels/{f}"\n')
        for ov in overlays:
            rid, _ = id_map[ov]
            rc_full_lines.append(f'{rid} RCDATA "assets/full-game/levels/{ov}.webp"\n')

        with open(RC_FULL, "r", encoding="utf-8") as f:
            full_content = f.read()
        if "/* Custom Level Assets" in full_content:
            import re
            full_content = re.sub(r'/\* Custom Level Assets.*', ''.join(rc_full_lines), full_content, flags=re.DOTALL)
        else:
            full_content += ''.join(rc_full_lines)
        with open(RC_FULL, "w", encoding="utf-8") as f:
            f.write(full_content)
        print(f"[OK] Updated {RC_FULL}")

    # 3. Update res/zucompleluxe_lite.rc (if present)
    if os.path.exists(RC_LITE):
        rc_lite_lines = ["\n/* Custom Level Assets (Full-Game Mode - Lite Edition with PNG overlays) */\n"]
        for f in common_files:
            rid, _ = id_map[f]
            rc_lite_lines.append(f'{rid} RCDATA "assets/full-game/levels/{f}"\n')
        for ov in overlays:
            rid, _ = id_map[ov]
            rc_lite_lines.append(f'{rid} RCDATA "assets/full-game/levels/{ov}.png"\n')

        with open(RC_LITE, "r", encoding="utf-8") as f:
            lite_content = f.read()
        if "/* Custom Level Assets" in lite_content:
            import re
            lite_content = re.sub(r'/\* Custom Level Assets.*', ''.join(rc_lite_lines), lite_content, flags=re.DOTALL)
        else:
            lite_content += ''.join(rc_lite_lines)
        with open(RC_LITE, "w", encoding="utf-8") as f:
            f.write(lite_content)
        print(f"[OK] Updated {RC_LITE}")

    # 4. Update src/app/zc_resource.c
    # Generate level manifest table and extraction function
    table_lines = ["\n/* Custom Levels Manifest Table */\n",
                   "static const struct {\n",
                   "    int res_id;\n",
                   "    const char *rel_path;\n",
                   "} LEVEL_COMMON_ASSETS[] = {\n"]
    for f in common_files:
        rid, _ = id_map[f]
        table_lines.append(f'    {{ {rid}, "levels/{f}" }},\n')
    table_lines.append("};\n\n")

    table_lines.append("static const struct {\n"
                       "    int res_id;\n"
                       "    const char *dir_name;\n"
                       "} LEVEL_OVERLAYS[] = {\n")
    for ov in overlays:
        rid, _ = id_map[ov]
        # ov is e.g. "spiralc/overlay" -> dir_name is "spiralc"
        dir_name = ov.split('/')[0]
        table_lines.append(f'    {{ {rid}, "{dir_name}" }},\n')
    table_lines.append("};\n\n")

    fn_code = """bool zc_resource_extract_levels(const char *target_zuma_dir, bool is_lite, zc_log_fn logger) {
    if (!target_zuma_dir) return false;
    char path[MAX_PATH];

    if (logger) logger("[LEVELS] Extracting custom level assets (Full-Game Mode)...");

    /* 1. Extract common assets (dat tracks, jpg backgrounds, png sprites, thumbnails) */
    size_t count = sizeof(LEVEL_COMMON_ASSETS) / sizeof(LEVEL_COMMON_ASSETS[0]);
    for (size_t i = 0; i < count; i++) {
        snprintf(path, sizeof(path), "%s/%s", target_zuma_dir, LEVEL_COMMON_ASSETS[i].rel_path);
        if (!zc_resource_extract_to_file(LEVEL_COMMON_ASSETS[i].res_id, path)) {
            char err[MAX_PATH + 64];
            snprintf(err, sizeof(err), "[ERROR] Failed to extract level asset: %s", LEVEL_COMMON_ASSETS[i].rel_path);
            if (logger) logger(err);
            return false;
        }
    }

    /* 2. Extract overlays (overlay.webp for Full, overlay.png for Lite) */
    size_t ov_count = sizeof(LEVEL_OVERLAYS) / sizeof(LEVEL_OVERLAYS[0]);
    for (size_t i = 0; i < ov_count; i++) {
        const char *ext = is_lite ? "png" : "webp";
        snprintf(path, sizeof(path), "%s/levels/%s/overlay.%s", target_zuma_dir, LEVEL_OVERLAYS[i].dir_name, ext);
        if (!zc_resource_extract_to_file(LEVEL_OVERLAYS[i].res_id, path)) {
            char err[MAX_PATH + 64];
            snprintf(err, sizeof(err), "[ERROR] Failed to extract overlay for level: %s", LEVEL_OVERLAYS[i].dir_name);
            if (logger) logger(err);
            return false;
        }
    }

    if (logger) logger("[LEVELS] Custom levels installed successfully (spiralc, clawc, blackswirleyc, etc.)!");
    return true;
}
"""
    with open(RC_C, "r", encoding="utf-8") as f:
        rc_c_content = f.read()

    if "zc_resource_extract_levels" in rc_c_content:
        import re
        rc_c_content = re.sub(r'/\* Custom Levels Manifest Table.*', ''.join(table_lines) + fn_code, rc_c_content, flags=re.DOTALL)
    else:
        rc_c_content += ''.join(table_lines) + fn_code

    with open(RC_C, "w", encoding="utf-8") as f:
        f.write(rc_c_content)
    print(f"[OK] Updated {RC_C}")

    print("\n[SUCCESS] Level resource registration complete!")
    return 0

if __name__ == "__main__":
    sys.exit(main())
