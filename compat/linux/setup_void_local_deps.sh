#!/usr/bin/env bash
set -euo pipefail

DEPS_ROOT="${ZC_VOID_DEPS_DIR:-/tmp/zc_void_deps}"
mkdir -p "$DEPS_ROOT/usr/include" "$DEPS_ROOT/usr/lib" "$DEPS_ROOT/pkgconfig" "$DEPS_ROOT/pkg"

fetch_void_pkg() {
    local pkg="$1"
    local pkgver=""
    local repo="https://repo-default.voidlinux.org/current"

    if command -v xbps-query >/dev/null 2>&1; then
        pkgver="$(xbps-query -R -p pkgver "$pkg" 2>/dev/null || true)"
        local qrepo
        qrepo="$(xbps-query -R -p repository "$pkg" 2>/dev/null || true)"
        [ -n "$qrepo" ] && repo="$qrepo"
    fi

    if [ -z "$pkgver" ]; then
        local html
        html="$(curl -fsSL "$repo/")"
        pkgver="$(printf '%s\n' "$html" | grep -oE "${pkg}-[0-9][^\"']*\\.x86_64\\.xbps" | head -n1 | sed 's/\.x86_64\.xbps$//')"
    fi

    if [ -z "$pkgver" ]; then
        echo "[ERROR] Unable to resolve Void package: $pkg" >&2
        return 1
    fi

    local archive="$DEPS_ROOT/pkg/${pkgver}.x86_64.xbps"
    if [ ! -f "$archive" ]; then
        echo "[DEPS] Fetching ${pkgver}.x86_64.xbps ..."
        curl -fL --retry 3 --connect-timeout 20 -o "${archive}.tmp" "${repo}/${pkgver}.x86_64.xbps"
        mv "${archive}.tmp" "$archive"
    fi

    tar --zstd -xf "$archive" -C "$DEPS_ROOT" ./usr/include ./usr/lib 2>/dev/null || \
        tar --zstd -xf "$archive" -C "$DEPS_ROOT"
}

if ! pkg-config --exists sdl2 2>/dev/null; then
    if [ ! -f "$DEPS_ROOT/usr/include/SDL2/SDL.h" ]; then
        fetch_void_pkg "SDL2-devel"
    fi
    SDL_SO="/usr/lib/libSDL2-2.0.so.0"
    if [ ! -e "$SDL_SO" ] && command -v ldconfig >/dev/null 2>&1; then
        SDL_SO="$(ldconfig -p 2>/dev/null | grep -m1 'libSDL2-2\.0\.so\.0.*x86-64' | awk '{print $NF}' || true)"
    fi
    ln -sf "$SDL_SO" "$DEPS_ROOT/usr/lib/libSDL2.so"
    ln -sf "$SDL_SO" "$DEPS_ROOT/usr/lib/libSDL2-2.0.so"

    SDL_VER="$(PKG_CONFIG_PATH="$DEPS_ROOT/usr/lib/pkgconfig" pkg-config --modversion sdl2 2>/dev/null || echo "2.32.10")"
    cat > "$DEPS_ROOT/pkgconfig/sdl2.pc" <<EOF
prefix=$DEPS_ROOT/usr
exec_prefix=\${prefix}
libdir=$DEPS_ROOT/usr/lib
includedir=$DEPS_ROOT/usr/include

Name: sdl2
Description: Simple DirectMedia Layer (local Void staging)
Version: $SDL_VER
Libs: -L\${libdir} -lSDL2
Cflags: -I\${includedir}/SDL2 -I\${includedir} -D_REENTRANT
EOF
fi

if [ ! -f "/usr/include/gif_lib.h" ]; then
    if [ ! -f "$DEPS_ROOT/usr/include/gif_lib.h" ]; then
        fetch_void_pkg "giflib-devel"
    fi
    GIF_SO="/usr/lib/libgif.so.7"
    if [ ! -e "$GIF_SO" ] && command -v ldconfig >/dev/null 2>&1; then
        GIF_SO="$(ldconfig -p 2>/dev/null | grep -m1 'libgif\.so\.7.*x86-64' | awk '{print $NF}' || true)"
    fi
    ln -sf "$GIF_SO" "$DEPS_ROOT/usr/lib/libgif.so"
fi

echo "ZC_VOID_DEPS_DIR=$DEPS_ROOT"
