#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
VERSION="v0.9.3"
EDITION="full"
ARCH_MODE="$(uname -m)"
MAKE_ARCHIVE=1
MACOS_MIN_OVERRIDE=""

while [ $# -gt 0 ]; do
    arg="$1"
    case "$arg" in
        --full) EDITION="full" ;;
        --lite) EDITION="lite" ;;
        --arm64) ARCH_MODE="arm64" ;;
        --x86_64) ARCH_MODE="x86_64" ;;
        --universal) ARCH_MODE="arm64;x86_64" ;;
        --no-archive) MAKE_ARCHIVE=0 ;;
        --minos) shift; MACOS_MIN_OVERRIDE="${1:-}" ;;
        *) echo "Unknown arg: $arg" >&2; exit 2 ;;
    esac
    shift
done

if [ "$EDITION" = "lite" ]; then
    LITE_FLAG=ON
    APP_NAME="ZuCompleluxe-lite"
    DISPLAY_NAME="ZuCompleluxe Lite"
    BUNDLE_ID="com.rizkybayuu.zucompleluxe.lite"
    MODULES=(
        "zumadllchecker.dll" "zumacustommap.dll" "zumacplxcredit.dll" "zumatestingkit.dll"
        "zumadisplay.dll" "zumareshandler.dll" "zumapriority.dll" "zumablends.dll"
        "zumapathattr.dll" "zumaextraoption.dll" "zumacolorblind.dll" "zumaerrorreport.dll"
        "zumaextraskin.dll" "zumacustompath.dll" "zumacolorramp.dll" "zumaachievement.dll"
        "zumaextraadv.dll" "zumapopup.dll" "zumaextracurve.dll" "zumaextracolor.dll"
    )
else
    LITE_FLAG=OFF
    APP_NAME="ZuCompleluxe"
    DISPLAY_NAME="ZuCompleluxe"
    BUNDLE_ID="com.rizkybayuu.zucompleluxe"
    MODULES=(
        "zumadllchecker.dll" "zumacustommap.dll" "zumacplxcredit.dll" "zumatestingkit.dll"
        "zumadisplay.dll" "zumareshandler.dll" "zumapriority.dll" "zumablends.dll"
        "zumapathattr.dll" "zumaextraoption.dll" "zumacolorblind.dll" "zumaerrorreport.dll"
        "zumaextraskin.dll" "zumacustompath.dll" "zumacolorramp.dll" "zumaachievement.dll"
        "zumaextraadv.dll" "zumapopup.dll" "zumawebploader.dll" "zumawebpplayer.dll" "zumaoverlay.dll" "zumatransition.dll"
        "zumaextracurve.dll" "zumaextracolor.dll"
    )
fi

BUILD_DIR="$SCRIPT_DIR/build/$EDITION"
APP_DIR="$SCRIPT_DIR/build/${APP_NAME}.app"
MACOS_DIR="$APP_DIR/Contents/MacOS"
RES_DIR="$APP_DIR/Contents/Resources"
FW_DIR="$APP_DIR/Contents/Frameworks"

rm -rf "$BUILD_DIR" "$APP_DIR"
mkdir -p "$BUILD_DIR" "$MACOS_DIR" "$RES_DIR/assets/modules" "$RES_DIR/assets/fonts" "$FW_DIR"

export PATH="${ZC_MACOS_DEPS_DIR:+$ZC_MACOS_DEPS_DIR/bin:}/opt/homebrew/bin:/usr/local/bin:$PATH"
JPEG_PC_DIR=""
if command -v brew >/dev/null 2>&1; then
    JPEG_PREFIX="$(brew --prefix jpeg-turbo 2>/dev/null || true)"
    [ -n "$JPEG_PREFIX" ] && [ -d "$JPEG_PREFIX/lib/pkgconfig" ] && JPEG_PC_DIR="$JPEG_PREFIX/lib/pkgconfig"
fi
export PKG_CONFIG_PATH="${ZC_MACOS_DEPS_DIR:+$ZC_MACOS_DEPS_DIR/lib/pkgconfig:}${JPEG_PC_DIR:+$JPEG_PC_DIR:}/opt/homebrew/lib/pkgconfig:/usr/local/lib/pkgconfig:/opt/local/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"

if [ -n "$MACOS_MIN_OVERRIDE" ]; then
    MACOS_MIN_VER="$MACOS_MIN_OVERRIDE"
elif [ "$ARCH_MODE" = "arm64" ]; then
    MACOS_MIN_VER="11.0"
else
    MACOS_MIN_VER="10.9"
fi

echo "=== Building $DISPLAY_NAME $VERSION for macOS ($ARCH_MODE, minOS=$MACOS_MIN_VER) ==="
cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES="$ARCH_MODE" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$MACOS_MIN_VER" \
    -DZC_MACOS_MIN_VER="$MACOS_MIN_VER" \
    -DZUCOMPLELUXE_EDITION_LITE="$LITE_FLAG" \
    -DZC_MACOS_DEPS_DIR="${ZC_MACOS_DEPS_DIR:-}"
cmake --build "$BUILD_DIR" --parallel

cp -f "$BUILD_DIR/zucompleluxe-gui" "$MACOS_DIR/"
cp -f "$BUILD_DIR/zucompleluxe-runner" "$MACOS_DIR/"
cp -f "$BUILD_DIR/zucompleluxe-patcher" "$MACOS_DIR/"
chmod 0755 "$MACOS_DIR/"zucompleluxe-*

# Render Info.plist
sed -e "s/@ZC_DISPLAY_NAME@/$DISPLAY_NAME/g" \
    -e "s/@ZC_BUNDLE_ID@/$BUNDLE_ID/g" \
    -e "s/@ZC_MIN_OS@/$MACOS_MIN_VER/g" \
    "$SCRIPT_DIR/Info.plist.in" > "$APP_DIR/Contents/Info.plist"

# Copy fonts and assets (zero PopCap assets)
cp -f "$REPO_ROOT/res/fonts/"*.ttf "$RES_DIR/assets/fonts/" 2>/dev/null || true
if [ -d "$REPO_ROOT/assets/patch-only" ]; then
    cp -Rf "$REPO_ROOT/assets/patch-only" "$RES_DIR/assets/patch-only"
fi
if [ "$EDITION" = "full" ] && [ -d "$REPO_ROOT/assets/full-game" ]; then
    cp -Rf "$REPO_ROOT/assets/full-game" "$RES_DIR/assets/full-game"
elif [ "$EDITION" = "lite" ]; then
    if [ -d "$REPO_ROOT/.build/lite_fullgame" ] && [ -f "$REPO_ROOT/.build/lite_fullgame/levels/levels.xml" ]; then
        cp -Rf "$REPO_ROOT/.build/lite_fullgame" "$RES_DIR/assets/full-game"
    elif [ -d "$REPO_ROOT/assets/full-game" ]; then
        cp -Rf "$REPO_ROOT/assets/full-game" "$RES_DIR/assets/full-game"
        rm -rf "$RES_DIR/assets/full-game/imagescustomres/transitions"
        find "$RES_DIR/assets/full-game" -type f -iname "*.webp" -delete
    fi
fi
for m in "${MODULES[@]}"; do
    if [ -f "$REPO_ROOT/bin/modules/$m" ]; then
        cp -f "$REPO_ROOT/bin/modules/$m" "$RES_DIR/assets/modules/$m"
    else
        echo "[WARN] Missing Win32 sidecar DLL: bin/modules/$m" >&2
    fi
done

# Generate AppIcon.icns from res/app.ico (or app_lite.ico)
ICO_SRC="$REPO_ROOT/res/app.ico"
[ "$EDITION" = "lite" ] && [ -f "$REPO_ROOT/res/app_lite.ico" ] && ICO_SRC="$REPO_ROOT/res/app_lite.ico"
if [ -f "$ICO_SRC" ] && command -v sips >/dev/null 2>&1 && command -v iconutil >/dev/null 2>&1; then
    ICONSET="$BUILD_DIR/AppIcon.iconset"
    rm -rf "$ICONSET" && mkdir -p "$ICONSET"
    PNG_TMP="$BUILD_DIR/app_icon_src.png"
    sips -s format png "$ICO_SRC" --out "$PNG_TMP" >/dev/null 2>&1 || true
    if [ -f "$PNG_TMP" ]; then
        for sz in 16 32 128 256 512; do
            sips -z "$sz" "$sz" "$PNG_TMP" --out "$ICONSET/icon_${sz}x${sz}.png" >/dev/null 2>&1 || true
            sz2=$((sz * 2))
            sips -z "$sz2" "$sz2" "$PNG_TMP" --out "$ICONSET/icon_${sz}x${sz}@2x.png" >/dev/null 2>&1 || true
        done
        iconutil -c icns "$ICONSET" -o "$RES_DIR/AppIcon.icns" >/dev/null 2>&1 || true
    fi
fi

# Bundle non-system dynamic libraries into Contents/Frameworks and rewrite install names
resolve_rpath_dep() {
    local dep="$1"
    local leaf="${dep#@rpath/}"
    local cand
    for cand in \
        "${ZC_MACOS_DEPS_DIR:+$ZC_MACOS_DEPS_DIR/lib/$leaf}" \
        "/opt/homebrew/lib/$leaf" \
        "/usr/local/lib/$leaf" \
        "/opt/local/lib/$leaf" \
        "/opt/homebrew/opt/jpeg-turbo/lib/$leaf" \
        "/usr/local/opt/jpeg-turbo/lib/$leaf"; do
        [ -n "$cand" ] || continue
        if [ -f "$cand" ]; then
            echo "$cand"
            return 0
        fi
    done
    return 1
}

bundle_deps() {
    local bin="$1"
    local dep src_dep base
    local deps
    deps="$(otool -L "$bin" | awk 'NR>1 {print $1}' | grep -vE '^(/System/|/usr/lib/|@executable_path|@loader_path)' || true)"
    for dep in $deps; do
        src_dep="$dep"
        if [[ "$dep" == @rpath/* ]]; then
            src_dep="$(resolve_rpath_dep "$dep" || true)"
            [ -n "$src_dep" ] || continue
        fi
        base="$(basename "$src_dep")"
        if [ -f "$src_dep" ] && [ ! -f "$FW_DIR/$base" ]; then
            cp -f "$src_dep" "$FW_DIR/$base"
            chmod 0755 "$FW_DIR/$base"
            install_name_tool -id "@executable_path/../Frameworks/$base" "$FW_DIR/$base" || true
            bundle_deps "$FW_DIR/$base"
        fi
        if [ -f "$FW_DIR/$base" ]; then
            install_name_tool -change "$dep" "@executable_path/../Frameworks/$base" "$bin" || true
        fi
    done
}

# Optionally bundle libopenmpt for .mo3 BGM playback out-of-the-box
for ompt in \
    "${ZC_MACOS_DEPS_DIR:+$ZC_MACOS_DEPS_DIR/lib/libopenmpt.0.dylib}" \
    /opt/homebrew/lib/libopenmpt.0.dylib \
    /usr/local/lib/libopenmpt.0.dylib \
    /opt/local/lib/libopenmpt.0.dylib; do
    [ -n "$ompt" ] || continue
    if [ -f "$ompt" ] && [ ! -f "$FW_DIR/libopenmpt.0.dylib" ]; then
        cp -f "$ompt" "$FW_DIR/libopenmpt.0.dylib"
        chmod 0755 "$FW_DIR/libopenmpt.0.dylib"
        install_name_tool -id "@executable_path/../Frameworks/libopenmpt.0.dylib" "$FW_DIR/libopenmpt.0.dylib" || true
        bundle_deps "$FW_DIR/libopenmpt.0.dylib"
        break
    fi
done

for b in "$MACOS_DIR"/zucompleluxe-*; do
    bundle_deps "$b"
done

# Homebrew's sdl2 package is now sdl2-compat, which dlopen()s libSDL3.0.dylib inside dllinit().
# otool -L does not list dlopen() targets, so bundle libSDL3.0.dylib explicitly next to libSDL2.
if [ -f "$FW_DIR/libSDL2-2.0.0.dylib" ] && strings "$FW_DIR/libSDL2-2.0.0.dylib" 2>/dev/null | grep -q "libSDL3"; then
    case "$MACOS_MIN_VER" in
        10.9*|10.10*|10.11*|10.12*)
            echo "[WARN] sdl2-compat/SDL3 requires macOS 10.13+/11.0; for true macOS $MACOS_MIN_VER Intel bundles, supply classic SDL2 (2.30.x) via ZC_MACOS_DEPS_DIR." >&2
            ;;
    esac
    SDL3_PREFIX=""
    if command -v brew >/dev/null 2>&1; then
        SDL3_PREFIX="$(brew --prefix sdl3 2>/dev/null || true)"
    fi
    for sdl3 in \
        "${ZC_MACOS_DEPS_DIR:+$ZC_MACOS_DEPS_DIR/lib/libSDL3.0.dylib}" \
        "${SDL3_PREFIX:+$SDL3_PREFIX/lib/libSDL3.0.dylib}" \
        /opt/homebrew/opt/sdl3/lib/libSDL3.0.dylib \
        /usr/local/opt/sdl3/lib/libSDL3.0.dylib \
        /opt/homebrew/lib/libSDL3.0.dylib \
        /usr/local/lib/libSDL3.0.dylib \
        /opt/local/lib/libSDL3.0.dylib; do
        [ -n "$sdl3" ] || continue
        if [ -f "$sdl3" ] && [ ! -f "$FW_DIR/libSDL3.0.dylib" ]; then
            echo "[BUNDLE] Detected sdl2-compat; bundling $sdl3 (plus libSDL3.dylib symlink)"
            cp -f "$sdl3" "$FW_DIR/libSDL3.0.dylib"
            chmod 0755 "$FW_DIR/libSDL3.0.dylib"
            install_name_tool -id "@executable_path/../Frameworks/libSDL3.0.dylib" "$FW_DIR/libSDL3.0.dylib" || true
            bundle_deps "$FW_DIR/libSDL3.0.dylib"
            ln -sf "libSDL3.0.dylib" "$FW_DIR/libSDL3.dylib"
            break
        fi
    done
    if [ ! -f "$FW_DIR/libSDL3.0.dylib" ]; then
        echo "[WARN] sdl2-compat detected in libSDL2-2.0.0.dylib, but libSDL3.0.dylib was not found!" >&2
    else
        for b in "$MACOS_DIR"/zucompleluxe-*; do
            [ -f "$b" ] || continue
            install_name_tool -add_rpath "@executable_path/../Frameworks" "$b" 2>/dev/null || true
        done
        install_name_tool -add_rpath "@loader_path" "$FW_DIR/libSDL2-2.0.0.dylib" 2>/dev/null || true
        install_name_tool -add_rpath "@executable_path/../Frameworks" "$FW_DIR/libSDL2-2.0.0.dylib" 2>/dev/null || true
    fi
fi

# Inside-out ad-hoc code signing with JIT entitlements for Apple Silicon MAP_JIT AOT execution
if command -v codesign >/dev/null 2>&1; then
    for dylib in "$FW_DIR"/*.dylib; do
        [ -f "$dylib" ] || continue
        codesign --force -s - "$dylib" || true
    done
    for b in "$MACOS_DIR"/zucompleluxe-*; do
        [ -f "$b" ] || continue
        codesign --force -s - --entitlements "$SCRIPT_DIR/Entitlements.plist" "$b" || true
    done
    codesign --force -s - --entitlements "$SCRIPT_DIR/Entitlements.plist" "$APP_DIR" || true
fi

if [ "$MAKE_ARCHIVE" -eq 1 ]; then
    ARCH_TAG="${ARCH_MODE//;/_}"
    [ "$ARCH_MODE" = "arm64;x86_64" ] && ARCH_TAG="universal"
    OUT_TAR="$SCRIPT_DIR/build/${APP_NAME}-${VERSION}-macos-${ARCH_TAG}-64bit.tar.gz"
    tar -czf "$OUT_TAR" -C "$SCRIPT_DIR/build" "${APP_NAME}.app"
    echo "=== Packaged $OUT_TAR ==="
fi
echo "=== Done: $APP_DIR ==="
