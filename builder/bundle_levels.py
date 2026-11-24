#!/usr/bin/env python3
"""
bundle_levels.py - Bundles custom ZuCompleluxe levels from Zuma Compleluxe source
into assets/full-game/levels/ with automatic .webp -> .png conversion for Lite Edition.
"""

import os
import sys
import shutil
from PIL import Image

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC_LEVELS_DIR = os.path.normpath(os.path.join(PROJECT_ROOT, "..", "Zuma Compleluxe", "levels"))
DST_LEVELS_DIR = os.path.join(PROJECT_ROOT, "assets", "full-game", "levels")

CUSTOM_LEVEL_NAMES = [
    "dummy",
    "spiral",
    "claw",
    "riverbed",
    "targetglyph",
    "blackswirley",
    "turnaround",
    "longrange",
    "tzompantli",
    "tiltspiral",
    "underover",
    "warshak",
    "loopy",
    "snakepit",
    "groovefest",
    "spaceinvaders",
    "triangle",
    "coaster",
    "squaresville",
    "tunnellevel",
]

CUSTOM_THUMBNAILS = [
    "blackswirley.jpg",
    "claw.jpg",
    "coaster.jpg",
    "groovefest.jpg",
    "longrange.jpg",
    "loopy.jpg",
    "riverbed.jpg",
    "snakepit.jpg",
    "spaceinvaders.jpg",
    "spiral.jpg",
    "squaresville.jpg",
    "targetglyph.jpg",
    "tiltspiral.jpg",
    "triangle.jpg",
    "tunnellevel.jpg",
    "turnaround.jpg",
    "tzompantli.jpg",
    "underover.jpg",
    "warshak.jpg",
]

def main():
    print(f"[INFO] Source levels dir: {SRC_LEVELS_DIR}")
    print(f"[INFO] Destination levels dir: {DST_LEVELS_DIR}")
    os.makedirs(DST_LEVELS_DIR, exist_ok=True)

    # 1. Copy levels.xml
    src_xml = os.path.join(SRC_LEVELS_DIR, "levels_zcplx.xml")
    if not os.path.exists(src_xml):
        src_xml = os.path.join(SRC_LEVELS_DIR, "levels.xml")
    dst_xml = os.path.join(DST_LEVELS_DIR, "levels.xml")
    if os.path.exists(src_xml):
        shutil.copy2(src_xml, dst_xml)
        print(f"[OK] Copied {os.path.basename(src_xml)} ({os.path.getsize(dst_xml)} bytes)")
    else:
        print(f"[ERROR] {src_xml} does not exist!")
        return 1

    # 2. Copy each custom level directory
    for lvl in CUSTOM_LEVEL_NAMES:
        src_lvl_dir = os.path.join(SRC_LEVELS_DIR, lvl)
        dst_lvl_dir = os.path.join(DST_LEVELS_DIR, lvl)
        os.makedirs(dst_lvl_dir, exist_ok=True)

        if not os.path.exists(src_lvl_dir):
            print(f"[WARN] Level dir {src_lvl_dir} not found!")
            continue

        for fname in os.listdir(src_lvl_dir):
            if fname.endswith(".bak") or ".bak." in fname:
                continue
            src_file = os.path.join(src_lvl_dir, fname)
            if os.path.isfile(src_file):
                dst_file = os.path.join(dst_lvl_dir, fname)
                shutil.copy2(src_file, dst_file)

        # Convert overlay.webp to overlay.png if present
        webp_overlay = os.path.join(dst_lvl_dir, "overlay.webp")
        png_overlay = os.path.join(dst_lvl_dir, "overlay.png")
        if os.path.exists(webp_overlay):
            im = Image.open(webp_overlay)
            im.save(png_overlay, format="PNG", optimize=True)
            print(f"[OK] Level {lvl}: Copied files & generated overlay.png ({os.path.getsize(png_overlay)} bytes)")
        else:
            print(f"[OK] Level {lvl}: Copied files")

    # 3. Copy perm thumbnails
    dst_thumb_dir = os.path.join(DST_LEVELS_DIR, "perm_thumbnails")
    os.makedirs(dst_thumb_dir, exist_ok=True)
    src_thumb_dir = os.path.join(SRC_LEVELS_DIR, "perm_thumbnails")
    for thumb in CUSTOM_THUMBNAILS:
        src_thumb = os.path.join(src_thumb_dir, thumb)
        if os.path.exists(src_thumb):
            dst_thumb = os.path.join(dst_thumb_dir, thumb)
            shutil.copy2(src_thumb, dst_thumb)
            print(f"[OK] Copied thumbnail {thumb}")

    print("\n[SUCCESS] All custom levels bundled and pre-baked successfully into assets/full-game/levels/!")
    return 0

if __name__ == "__main__":
    sys.exit(main())
