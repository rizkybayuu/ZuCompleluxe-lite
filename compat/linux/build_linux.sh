#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
REPO_BUILD_DIR="$SCRIPT_DIR/build"
VERSION="v0.9.3"

mkdir -p "$REPO_BUILD_DIR"
WORK_PROBE="$REPO_BUILD_DIR/.exec_probe_$$"
CAN_EXEC_REPO_BUILD=0
if touch "$WORK_PROBE" 2>/dev/null && chmod 0755 "$WORK_PROBE" 2>/dev/null && [ -x "$WORK_PROBE" ]; then
    CAN_EXEC_REPO_BUILD=1
fi
rm -f "$WORK_PROBE" 2>/dev/null || true

if [ -n "${ZC_BUILD_WORK_DIR:-}" ]; then
    BUILD_BASE="$ZC_BUILD_WORK_DIR"
elif [ "$CAN_EXEC_REPO_BUILD" -eq 1 ]; then
    BUILD_BASE="$REPO_BUILD_DIR"
else
    BUILD_BASE="/tmp/zc_linux_build"
    echo "[INFO] $REPO_BUILD_DIR does not preserve +x (e.g. NTFS mount); building in $BUILD_BASE"
fi
mkdir -p "$BUILD_BASE"

CMAKE_EXTRA_ARGS=()
if ! pkg-config --exists sdl2 2>/dev/null || [ ! -f /usr/include/gif_lib.h ]; then
    if [ -f "$SCRIPT_DIR/setup_void_local_deps.sh" ]; then
        bash "$SCRIPT_DIR/setup_void_local_deps.sh" >/dev/null
        DEPS_ROOT="${ZC_VOID_DEPS_DIR:-/tmp/zc_void_deps}"
        export PKG_CONFIG_PATH="$DEPS_ROOT/pkgconfig:$DEPS_ROOT/usr/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
        CMAKE_EXTRA_ARGS+=(
            "-DCMAKE_INCLUDE_PATH=$DEPS_ROOT/usr/include"
            "-DCMAKE_LIBRARY_PATH=$DEPS_ROOT/usr/lib"
        )
    fi
fi

DO_FULL=0
DO_LITE=0
DO_APPIMAGE=0
DO_TARBALL=0

for arg in "$@"; do
    case "$arg" in
        --full)     DO_FULL=1 ;;
        --lite)     DO_LITE=1 ;;
        --all)      DO_FULL=1; DO_LITE=1 ;;
        --appimage) DO_APPIMAGE=1 ;;
        --package)  DO_APPIMAGE=1 ;;
        --tarball)  DO_TARBALL=1 ;;
        --help|-h)
            echo "Usage: $0 [--full | --lite | --all] [--appimage] [--tarball]"
            exit 0
            ;;
        *)
            echo "Unknown argument: $arg" >&2
            exit 1
            ;;
    esac
done

IS_LITE_ONLY_REPO=0
if [ ! -f "$REPO_ROOT/src/zumawebploader.c" ] && [ ! -f "$REPO_ROOT/res/app.ico" ]; then
    IS_LITE_ONLY_REPO=1
fi

if [ "$IS_LITE_ONLY_REPO" -eq 1 ] && [ "$DO_FULL" -eq 1 ]; then
    echo "[ERROR] Lite-only repository detected ($REPO_ROOT): Full edition sources/assets are not present." >&2
    exit 1
fi

if [ "$DO_FULL" -eq 0 ] && [ "$DO_LITE" -eq 0 ]; then
    if [ "$IS_LITE_ONLY_REPO" -eq 1 ]; then
        DO_FULL=0
        DO_LITE=1
    else
        DO_FULL=1
        DO_LITE=1
    fi
fi

stage_runtime_assets() {
    local ASSETS_OUT="$1"
    local LITE_FLAG="$2"
    rm -rf "$ASSETS_OUT"
    mkdir -p "$ASSETS_OUT/modules"

    local DLL_LIST_FULL=(
        "zumadllchecker.dll" "zumacustommap.dll" "zumacplxcredit.dll"
        "zumatestingkit.dll" "zumadisplay.dll" "zumareshandler.dll"
        "zumapriority.dll" "zumablends.dll" "zumapathattr.dll"
        "zumaextraoption.dll" "zumacolorblind.dll" "zumaerrorreport.dll"
        "zumaextraskin.dll" "zumacustompath.dll" "zumacolorramp.dll" "zumaachievement.dll" "zumaextraadv.dll" "zumapopup.dll" "zumawebploader.dll" "zumawebpplayer.dll" "zumaoverlay.dll"
        "zumatransition.dll" "zumaextracurve.dll" "zumaextracolor.dll"
    )
    local DLL_LIST_LITE=(
        "zumadllchecker.dll" "zumacustommap.dll" "zumacplxcredit.dll"
        "zumatestingkit.dll" "zumadisplay.dll" "zumareshandler.dll"
        "zumapriority.dll" "zumablends.dll" "zumapathattr.dll"
        "zumaextraoption.dll" "zumacolorblind.dll" "zumaerrorreport.dll"
        "zumaextraskin.dll" "zumacustompath.dll" "zumacolorramp.dll" "zumaachievement.dll" "zumaextraadv.dll" "zumapopup.dll" "zumaextracurve.dll" "zumaextracolor.dll"
    )

    local -a WANTED=()
    if [ "$LITE_FLAG" -eq 1 ]; then
        WANTED=("${DLL_LIST_LITE[@]}")
    else
        WANTED=("${DLL_LIST_FULL[@]}")
    fi

    local count=0
    for dll in "${WANTED[@]}"; do
        local src="$REPO_ROOT/bin/modules/$dll"
        if [ -f "$src" ]; then
            cp "$src" "$ASSETS_OUT/modules/$dll"
            count=$((count + 1))
        else
            echo "[WARN] Missing module $src (run Windows build_modules_all.bat first)" >&2
        fi
    done
    echo "Staged $count sidecar DLL(s) -> $ASSETS_OUT/modules/"

    if [ "$LITE_FLAG" -eq 0 ]; then
        cp -r "$REPO_ROOT/assets/patch-only" "$ASSETS_OUT/"
        cp -r "$REPO_ROOT/assets/full-game" "$ASSETS_OUT/"
    else
        local LITE_PO=(
            "properties/layout.xml"
            "images/_baSymbol.jpg"
            "images/_baDotSymbol.jpg"
            "images/zumacompleluxelogo.png"
            "images/baBallBlack.gif"
            "images/baBallBrown.gif"
            "images/baBallCream.gif"
            "images/baBallCyan.gif"
            "images/baBallNavy.gif"
            "images/baBallOrange.gif"
            "images/ach_card_trophies_6x1_sheet.jpg"
            "images/_ach_card_trophies_6x1_sheet.jpg"
            "images/ach_mm_trophies_6x3_sheet.jpg"
            "images/_ach_mm_trophies_6x3_sheet.jpg"
            "images/ach_reward_icons_40.jpg"
            "images/_ach_reward_icons_40.jpg"
            "images/ach_reward_icons_locked_40.jpg"
            "images/_ach_reward_icons_locked_40.jpg"
            "images/ach_frog_emerald.jpg"
            "images/_ach_frog_emerald.jpg"
            "images/ach_frog_emerald_top.jpg"
            "images/_ach_frog_emerald_top.jpg"
            "images/ach_frog_emerald_tongue.jpg"
            "images/_ach_frog_emerald_tongue.jpg"
            "images/ach_frog_emerald_eyeblink.jpg"
            "images/_ach_frog_emerald_eyeblink.jpg"
            "images/ach_frog_obsidian.jpg"
            "images/_ach_frog_obsidian.jpg"
            "images/ach_frog_obsidian_top.jpg"
            "images/_ach_frog_obsidian_top.jpg"
            "images/ach_frog_obsidian_tongue.jpg"
            "images/_ach_frog_obsidian_tongue.jpg"
            "images/ach_frog_obsidian_eyeblink.jpg"
            "images/_ach_frog_obsidian_eyeblink.jpg"
            "images/ach_frog_sungod.jpg"
            "images/_ach_frog_sungod.jpg"
            "images/ach_frog_sungod_top.jpg"
            "images/_ach_frog_sungod_top.jpg"
            "images/ach_frog_sungod_tongue.jpg"
            "images/_ach_frog_sungod_tongue.jpg"
            "images/ach_frog_sungod_eyeblink.jpg"
            "images/_ach_frog_sungod_eyeblink.jpg"
            "images/ach_frog_cosmic.jpg"
            "images/_ach_frog_cosmic.jpg"
            "images/ach_frog_cosmic_top.jpg"
            "images/_ach_frog_cosmic_top.jpg"
            "images/ach_frog_cosmic_tongue.jpg"
            "images/_ach_frog_cosmic_tongue.jpg"
            "images/ach_frog_cosmic_eyeblink.jpg"
            "images/_ach_frog_cosmic_eyeblink.jpg"
            "images/ach_frog_prismatic.jpg"
            "images/_ach_frog_prismatic.jpg"
            "images/ach_frog_prismatic_top.jpg"
            "images/_ach_frog_prismatic_top.jpg"
            "images/ach_frog_prismatic_tongue.jpg"
            "images/_ach_frog_prismatic_tongue.jpg"
            "images/ach_frog_prismatic_eyeblink.jpg"
            "images/_ach_frog_prismatic_eyeblink.jpg"
            "images/ach_vfx_bomb.jpg"
            "images/_ach_vfx_bomb.jpg"
            "images/ach_vfx_combo.jpg"
            "images/_ach_vfx_combo.jpg"
            "images/ach_vfx_pop.jpg"
            "images/_ach_vfx_pop.jpg"
            "images/ach_vfx_trail.jpg"
            "images/_ach_vfx_trail.jpg"
            "images/ach_vfx_laser.jpg"
            "images/_ach_vfx_laser.jpg"
            "images/ach_vfx_path_start.jpg"
            "images/_ach_vfx_path_start.jpg"
            "images/ach_vfx_end_trail.jpg"
            "images/_ach_vfx_end_trail.jpg"
        )
        for rel in "${LITE_PO[@]}"; do
            local po_src=""
            if [ -f "$REPO_ROOT/assets/patch-only/$rel" ]; then
                po_src="$REPO_ROOT/assets/patch-only/$rel"
            elif [[ "$rel" == images/* ]] && [ -f "$REPO_ROOT/assets/patch-only/media/${rel#images/}" ]; then
                po_src="$REPO_ROOT/assets/patch-only/media/${rel#images/}"
            fi
            if [ -n "$po_src" ]; then
                mkdir -p "$ASSETS_OUT/patch-only/$(dirname "$rel")"
                cp "$po_src" "$ASSETS_OUT/patch-only/$rel"
            fi
        done
        # Stage Lite Full-Game assets (levels/ + PNG static loadingscreen/mmscreen, no WebP/transitions)
        if [ -d "$REPO_ROOT/.build/lite_fullgame" ] && [ -f "$REPO_ROOT/.build/lite_fullgame/levels/levels.xml" ]; then
            cp -r "$REPO_ROOT/.build/lite_fullgame" "$ASSETS_OUT/full-game"
        elif [ -d "$REPO_ROOT/assets/full-game" ]; then
            cp -r "$REPO_ROOT/assets/full-game" "$ASSETS_OUT/full-game"
            rm -rf "$ASSETS_OUT/full-game/imagescustomres/transitions"
            find "$ASSETS_OUT/full-game" -type f -iname "*.webp" -delete
            python3 - "$REPO_ROOT/assets/full-game" "$ASSETS_OUT/full-game" <<'PYEOF'
import os, sys
from PIL import Image

src_root, dst_root = sys.argv[1], sys.argv[2]
for dp, _, fns in os.walk(src_root):
    rel_dir = os.path.relpath(dp, src_root).replace("\\", "/")
    if rel_dir == "." :
        rel_dir = ""
    if "transitions" in rel_dir.lower().split("/"):
        continue
    for fn in sorted(fns):
        if not fn.lower().endswith(".webp"):
            continue
        stem = os.path.splitext(fn)[0]
        dst_dir = os.path.join(dst_root, rel_dir) if rel_dir else dst_root
        os.makedirs(dst_dir, exist_ok=True)
        dst_p = os.path.join(dst_dir, f"{stem}.png")
        if os.path.isfile(dst_p):
            continue
        src_p = os.path.join(dp, fn)
        with Image.open(src_p) as im:
            im.seek(0)
            im.convert("RGBA").save(dst_p, format="PNG")
PYEOF
        fi
    fi
}

stage_fonts() {
    local FONTS_OUT="$1"
    mkdir -p "$FONTS_OUT"
    for f in AtkinsonHyperlegible-Regular.ttf AtkinsonHyperlegible-Bold.ttf JetBrainsMono-Regular.ttf JetBrainsMono-Bold.ttf; do
        if [ -f "$REPO_ROOT/res/fonts/$f" ]; then
            cp "$REPO_ROOT/res/fonts/$f" "$FONTS_OUT/$f"
        fi
    done
}

extract_ico_to_png() {
    local ICO_PATH="$1"
    local OUT_PNG="$2"
    python3 - "$ICO_PATH" "$OUT_PNG" <<'PYEOF'
import struct, sys, zlib

ico_path, out_png = sys.argv[1], sys.argv[2]
with open(ico_path, "rb") as f:
    data = f.read()

reserved, typ, count = struct.unpack_from("<HHH", data, 0)
assert typ == 1 and count > 0, "Not a valid ICO"

best = None
best_score = -1
for i in range(count):
    w, h, cols, res, planes, bpp, size, off = struct.unpack_from("<BBBBHHII", data, 6 + i * 16)
    rw = 256 if w == 0 else w
    rh = 256 if h == 0 else h
    score = rw * rh * (bpp if bpp else 32)
    if score > best_score:
        best_score = score
        best = (rw, rh, data[off:off + size])

rw, rh, payload = best
if payload[:8] == b"\x89PNG\r\n\x1a\n":
    with open(out_png, "wb") as f:
        f.write(payload)
    sys.exit(0)

# Fallback: parse 32-bit DIB BITMAPINFOHEADER inside ICO
hdr_sz = struct.unpack_from("<I", payload, 0)[0]
bmp_w = struct.unpack_from("<i", payload, 4)[0]
bmp_h = struct.unpack_from("<i", payload, 8)[0] // 2
bpp = struct.unpack_from("<H", payload, 14)[0]
assert hdr_sz >= 40 and bpp == 32, f"Unsupported DIB bpp={bpp}"
px_off = hdr_sz
rows = []
row_bytes = bmp_w * 4
for y in range(bmp_h):
    src_y = bmp_h - 1 - y
    row_bgra = payload[px_off + src_y * row_bytes : px_off + (src_y + 1) * row_bytes]
    out_row = bytearray(1 + bmp_w * 4)
    for x in range(bmp_w):
        b, g, r, a = row_bgra[x*4 : x*4+4]
        out_row[1 + x*4 : 1 + x*4 + 4] = bytes((r, g, b, a))
    rows.append(bytes(out_row))

def chunk(tag, body):
    return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

ihdr = struct.pack(">IIBBBBB", bmp_w, bmp_h, 8, 6, 0, 0, 0)
idat = zlib.compress(b"".join(rows), 9)
with open(out_png, "wb") as f:
    f.write(b"\x89PNG\r\n\x1a\n")
    f.write(chunk(b"IHDR", ihdr))
    f.write(chunk(b"IDAT", idat))
    f.write(chunk(b"IEND", b""))
PYEOF
}

bundle_safe_libs() {
    local LIB_DIR="$1"
    shift
    mkdir -p "$LIB_DIR"

    local -a QUEUE=("$@")
    local OPENMPT_PATH=""
    if command -v ldconfig >/dev/null 2>&1; then
        OPENMPT_PATH="$(ldconfig -p 2>/dev/null | grep -m1 'libopenmpt\.so\.0[[:space:]].*x86-64' | awk '{print $NF}' || true)"
    fi
    if [ -n "$OPENMPT_PATH" ] && [ -f "$OPENMPT_PATH" ]; then
        cp -L "$OPENMPT_PATH" "$LIB_DIR/libopenmpt.so.0"
        chmod 0755 "$LIB_DIR/libopenmpt.so.0"
        QUEUE+=("$OPENMPT_PATH")
    fi

    local -A SEEN=()
    local idx=0
    while [ "$idx" -lt "${#QUEUE[@]}" ]; do
        local target="${QUEUE[$idx]}"
        idx=$((idx + 1))
        [ -f "$target" ] || continue
        while IFS= read -r libpath; do
            [ -f "$libpath" ] || continue
            local bname
            bname="$(basename "$libpath")"
            if [ -n "${SEEN[$bname]:-}" ]; then
                continue
            fi
            SEEN["$bname"]=1
            case "$bname" in
                libwebp*.so*|libsharpyuv*.so*|libgif*.so*|libopenmpt*.so*|libmpg123*.so*|libogg*.so*|libvorbis*.so*|libSDL2*.so*|libfreetype*.so*|libpng16*.so*|libjpeg*.so*|libturbojpeg*.so*|libbz2*.so*|libbrotli*.so*|liblz4*.so*|libzstd*.so*|liblzo2*.so*|liblzma*.so*)
                    cp -L "$libpath" "$LIB_DIR/$bname"
                    chmod 0755 "$LIB_DIR/$bname"
                    QUEUE+=("$libpath")
                    ;;
                *)
                    ;;
            esac
        done < <(ldd "$target" 2>/dev/null | awk '/=> \// {print $3}')
    done
}

ensure_appimage_runtime() {
    local CACHE_DIR="$BUILD_BASE/cache"
    local RUNTIME="$CACHE_DIR/runtime-x86_64"
    mkdir -p "$CACHE_DIR"
    if [ -f "$RUNTIME" ] && [ "$(stat -c %s "$RUNTIME")" -gt 65536 ]; then
        chmod 0755 "$RUNTIME" || true
        echo "$RUNTIME"
        return 0
    fi
    if [ -f "$REPO_BUILD_DIR/cache/runtime-x86_64" ] && [ "$(stat -c %s "$REPO_BUILD_DIR/cache/runtime-x86_64")" -gt 65536 ]; then
        cp "$REPO_BUILD_DIR/cache/runtime-x86_64" "$RUNTIME"
        chmod 0755 "$RUNTIME"
        echo "$RUNTIME"
        return 0
    fi
    local URL="https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-x86_64"
    echo "[APPIMAGE] Downloading official type2 runtime-x86_64..." >&2
    if command -v curl >/dev/null 2>&1; then
        curl -fL --retry 3 --connect-timeout 20 -o "$RUNTIME.tmp" "$URL"
    elif command -v wget >/dev/null 2>&1; then
        wget -O "$RUNTIME.tmp" "$URL"
    else
        echo "[ERROR] Neither curl nor wget found to download runtime-x86_64" >&2
        return 1
    fi
    mv "$RUNTIME.tmp" "$RUNTIME"
    chmod 0755 "$RUNTIME"
    echo "$RUNTIME"
}

build_appimage() {
    local EDITION="$1"
    local LITE_FLAG="$2"
    local PKG_NAME="$3"
    local STAGE_DIR="$BUILD_BASE/dist_$EDITION"

    local MKSQUASH_BIN
    MKSQUASH_BIN="$(command -v mksquashfs || true)"
    if [ -z "$MKSQUASH_BIN" ]; then
        echo "[ERROR] mksquashfs not found (install squashfs-tools)" >&2
        return 1
    fi

    local RUNTIME_BIN
    RUNTIME_BIN="$(ensure_appimage_runtime)"

    local APPDIR="$BUILD_BASE/${PKG_NAME}.AppDir"
    local SQUASH="$BUILD_BASE/${PKG_NAME}.squashfs"
    local OUT_APPIMAGE="$BUILD_BASE/${PKG_NAME}.AppImage"
    rm -rf "$APPDIR" "$SQUASH" "$OUT_APPIMAGE"

    mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/lib" "$APPDIR/usr/share/zucompleluxe/docs"
    cp "$STAGE_DIR/zucompleluxe-gui"     "$APPDIR/usr/bin/zucompleluxe-gui"
    cp "$STAGE_DIR/zucompleluxe-patcher" "$APPDIR/usr/bin/zucompleluxe-patcher"
    cp "$STAGE_DIR/zucompleluxe-runner"  "$APPDIR/usr/bin/zucompleluxe-runner"
    cp "$MKSQUASH_BIN"                   "$APPDIR/usr/bin/mksquashfs"
    chmod 0755 "$APPDIR/usr/bin/"*

    cp "$RUNTIME_BIN" "$APPDIR/usr/share/zucompleluxe/runtime-x86_64"
    chmod 0755 "$APPDIR/usr/share/zucompleluxe/runtime-x86_64"

    cp -r "$STAGE_DIR/assets" "$APPDIR/usr/share/zucompleluxe/assets"
    cp -r "$STAGE_DIR/fonts"  "$APPDIR/usr/share/zucompleluxe/fonts"
    for doc in README.md CHANGELOG.md LICENSE.md; do
        if [ -f "$REPO_ROOT/$doc" ]; then
            cp "$REPO_ROOT/$doc" "$APPDIR/usr/share/zucompleluxe/docs/$doc"
        fi
    done

    bundle_safe_libs "$APPDIR/usr/lib" \
        "$APPDIR/usr/bin/zucompleluxe-gui" \
        "$APPDIR/usr/bin/zucompleluxe-patcher" \
        "$APPDIR/usr/bin/zucompleluxe-runner" \
        "$APPDIR/usr/bin/mksquashfs"

    local ICO_SRC="$REPO_ROOT/res/app.ico"
    local DESKTOP_NAME="ZuCompleluxe"
    if [ "$LITE_FLAG" -eq 1 ]; then
        ICO_SRC="$REPO_ROOT/res/app_lite.ico"
        DESKTOP_NAME="ZuCompleluxe Lite"
    fi
    extract_ico_to_png "$ICO_SRC" "$APPDIR/zucompleluxe.png"
    cp "$APPDIR/zucompleluxe.png" "$APPDIR/.DirIcon"

    cat > "$APPDIR/zucompleluxe.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=$DESKTOP_NAME
Comment=Zuma Deluxe Mod Loader & Native Linux x86_64 Compatibility Runtime
Exec=AppRun
Icon=zucompleluxe
Terminal=false
Categories=Game;Utility;
StartupNotify=true
EOF

    cat > "$BUILD_BASE/AppRun.c" <<'EOF'
#define _GNU_SOURCE
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    char self[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (n <= 0) return 127;
    self[n] = '\0';
    char *slash = strrchr(self, '/');
    if (!slash) return 127;
    *slash = '\0';

    setenv("ZC_APPDIR", self, 1);

    const char *old_ld = getenv("LD_LIBRARY_PATH");
    char ld_buf[PATH_MAX * 2];
    if (old_ld && old_ld[0]) {
        snprintf(ld_buf, sizeof(ld_buf), "%s/usr/lib:%s", self, old_ld);
    } else {
        snprintf(ld_buf, sizeof(ld_buf), "%s/usr/lib", self);
    }
    setenv("LD_LIBRARY_PATH", ld_buf, 1);

    char target[PATH_MAX + 64];
    char **exec_argv = argv;
    if (argc > 1) {
        const char *cmd = argv[1];
        if (strcmp(cmd, "patch") == 0 || strcmp(cmd, "info") == 0 ||
            strcmp(cmd, "aot") == 0 || strcmp(cmd, "restore") == 0 ||
            strcmp(cmd, "kill-game") == 0 || strcmp(cmd, "replace-self") == 0) {
            snprintf(target, sizeof(target), "%s/usr/bin/zucompleluxe-patcher", self);
        } else if (strcmp(cmd, "run") == 0) {
            snprintf(target, sizeof(target), "%s/usr/bin/zucompleluxe-runner", self);
            exec_argv = argv + 1;
        } else if (strcmp(cmd, "--cli") == 0) {
            snprintf(target, sizeof(target), "%s/usr/bin/zucompleluxe-patcher", self);
            exec_argv = argv + 1;
        } else {
            snprintf(target, sizeof(target), "%s/usr/bin/zucompleluxe-gui", self);
        }
    } else {
        snprintf(target, sizeof(target), "%s/usr/bin/zucompleluxe-gui", self);
    }
    exec_argv[0] = target;
    execv(target, exec_argv);
    perror("AppRun: execv failed");
    return 127;
}
EOF
    gcc -O2 -s -Wl,-z,relro,-z,now "$BUILD_BASE/AppRun.c" -o "$APPDIR/AppRun"
    rm -f "$BUILD_BASE/AppRun.c"
    chmod 0755 "$APPDIR/AppRun"

    mksquashfs "$APPDIR" "$SQUASH" -root-owned -noappend -comp zstd -Xcompression-level 10 -b 128K >/dev/null
    cat "$RUNTIME_BIN" "$SQUASH" > "$OUT_APPIMAGE"
    chmod 0755 "$OUT_APPIMAGE"
    rm -f "$SQUASH"
    echo "=== [$EDITION] Packaged AppImage -> $OUT_APPIMAGE ($(du -h "$OUT_APPIMAGE" | awk '{print $1}')) ==="
}

build_edition() {
    local EDITION="$1"
    local LITE_FLAG="$2"
    local PKG_NAME="$3"

    local BDIR="$BUILD_BASE/$EDITION"
    local STAGE_DIR="$BUILD_BASE/dist_$EDITION"
    mkdir -p "$BDIR"

    echo ""
    echo "=== [$EDITION] Configuring & Building Native Linux x86_64 (LITE=$LITE_FLAG) ==="
    cmake -S "$SCRIPT_DIR" -B "$BDIR" \
        -DCMAKE_BUILD_TYPE=Release \
        -DZUCOMPLELUXE_EDITION_LITE="$LITE_FLAG" \
        "${CMAKE_EXTRA_ARGS[@]}"
    cmake --build "$BDIR" -j"$(nproc)"

    rm -rf "$STAGE_DIR"
    mkdir -p "$STAGE_DIR"
    cp "$BDIR/zucompleluxe-gui"     "$STAGE_DIR/zucompleluxe-gui"
    cp "$BDIR/zucompleluxe-patcher" "$STAGE_DIR/zucompleluxe-patcher"
    cp "$BDIR/zucompleluxe-runner"  "$STAGE_DIR/zucompleluxe-runner"
    chmod 0755 "$STAGE_DIR/zucompleluxe-gui" "$STAGE_DIR/zucompleluxe-patcher" "$STAGE_DIR/zucompleluxe-runner"

    stage_runtime_assets "$STAGE_DIR/assets" "$LITE_FLAG"
    stage_fonts "$STAGE_DIR/fonts"

    local RUNTIME_CACHE
    RUNTIME_CACHE="$(ensure_appimage_runtime)"
    cp "$RUNTIME_CACHE" "$STAGE_DIR/runtime-x86_64"
    chmod 0755 "$STAGE_DIR/runtime-x86_64"

    if [ "$DO_APPIMAGE" -eq 1 ]; then
        build_appimage "$EDITION" "$LITE_FLAG" "$PKG_NAME"
        if [ "$BUILD_BASE" != "$REPO_BUILD_DIR" ]; then
            cp -f "$BUILD_BASE/${PKG_NAME}.AppImage" "$REPO_BUILD_DIR/${PKG_NAME}.AppImage.tmp"
            mv -f "$REPO_BUILD_DIR/${PKG_NAME}.AppImage.tmp" "$REPO_BUILD_DIR/${PKG_NAME}.AppImage"
            chmod 0755 "$REPO_BUILD_DIR/${PKG_NAME}.AppImage"
            if [ -n "${HOME:-}" ] && [ -w "$HOME" ]; then
                mkdir -p "$HOME/ZuCompleluxe-Linux"
                cp -f "$BUILD_BASE/${PKG_NAME}.AppImage" "$HOME/ZuCompleluxe-Linux/${PKG_NAME}.AppImage.tmp"
                mv -f "$HOME/ZuCompleluxe-Linux/${PKG_NAME}.AppImage.tmp" "$HOME/ZuCompleluxe-Linux/${PKG_NAME}.AppImage"
                chmod 0755 "$HOME/ZuCompleluxe-Linux/${PKG_NAME}.AppImage"
            fi
        fi
    fi

    if [ "$DO_TARBALL" -eq 1 ]; then
        for doc in README.md CHANGELOG.md LICENSE.md; do
            if [ -f "$REPO_ROOT/$doc" ]; then
                cp "$REPO_ROOT/$doc" "$STAGE_DIR/$doc"
            fi
        done
        local OUT_TAR="$BUILD_BASE/${PKG_NAME}-${VERSION}-linux-x86_64.tar.gz"
        tar -C "$STAGE_DIR" -czf "$OUT_TAR" .
        echo "=== [$EDITION] Packaged Tarball -> $OUT_TAR ($(du -h "$OUT_TAR" | awk '{print $1}')) ==="
        if [ "$BUILD_BASE" != "$REPO_BUILD_DIR" ]; then
            cp -f "$OUT_TAR" "$REPO_BUILD_DIR/"
        fi
    fi
}

if [ "$DO_FULL" -eq 1 ]; then
    build_edition "full" 0 "ZuCompleluxe"
fi

if [ "$DO_LITE" -eq 1 ]; then
    build_edition "lite" 1 "ZuCompleluxe-lite"
fi

echo ""
echo "Linux build complete:"
if [ "$DO_FULL" -eq 1 ]; then echo "  Full stage: $BUILD_BASE/dist_full"; fi
if [ "$DO_LITE" -eq 1 ]; then echo "  Lite stage: $BUILD_BASE/dist_lite"; fi
