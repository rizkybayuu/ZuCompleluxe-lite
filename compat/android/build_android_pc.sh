#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
COMPAT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
REPO_ROOT="$(cd "$COMPAT_DIR/.." && pwd)"

CROSS_ROOT="${ANDROID_CROSS_ROOT:-/root/android-cross}"
NDK_DIR="${ANDROID_NDK_ROOT:-$CROSS_ROOT/ndk/android-ndk-r27c}"
LLVM_BIN="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/bin"
BUILD_TOOLS="${ANDROID_BUILD_TOOLS:-$CROSS_ROOT/build-tools/android-15}"
ANDROID_JAR="${ANDROID_JAR:-$CROSS_ROOT/platforms/android-35/android.jar}"
PREBUILT_ROOT="${ANDROID_PREBUILT_ROOT:-$CROSS_ROOT/prebuilt}"
API_LEVEL=26

export PATH="$BUILD_TOOLS:$LLVM_BIN:$PATH"
if [ -n "${ANDROID_JAVA_HOME:-}" ] && [ -d "$ANDROID_JAVA_HOME/bin" ]; then
    export JAVA_HOME="$ANDROID_JAVA_HOME"
    export PATH="$JAVA_HOME/bin:$PATH"
fi

IS_LITE_ONLY_REPO=0
if [ ! -f "$REPO_ROOT/src/zumawebploader.c" ] && [ ! -f "$REPO_ROOT/res/app.ico" ]; then
    IS_LITE_ONLY_REPO=1
fi

DO_FULL=0
DO_LITE=0
DO_ZIP=1
if [ $# -eq 0 ]; then
    if [ "$IS_LITE_ONLY_REPO" -eq 1 ]; then
        DO_FULL=0
        DO_LITE=1
    else
        DO_FULL=1
        DO_LITE=1
    fi
else
    for arg in "$@"; do
        case "$arg" in
            --full) DO_FULL=1 ;;
            --lite) DO_LITE=1 ;;
            --all)
                if [ "$IS_LITE_ONLY_REPO" -eq 1 ]; then
                    DO_FULL=0
                    DO_LITE=1
                else
                    DO_FULL=1
                    DO_LITE=1
                fi
                ;;
            --no-zip) DO_ZIP=0 ;;
            *)
                echo "Unknown argument: $arg (use --full, --lite, --all, or --no-zip)" >&2
                exit 1
                ;;
        esac
    done
    if [ "$DO_FULL" -eq 0 ] && [ "$DO_LITE" -eq 0 ]; then
        if [ "$IS_LITE_ONLY_REPO" -eq 1 ]; then
            DO_LITE=1
        else
            DO_FULL=1
            DO_LITE=1
        fi
    fi
fi
if [ "$IS_LITE_ONLY_REPO" -eq 1 ] && [ "$DO_FULL" -eq 1 ]; then
    echo "ERROR: Lite-only repository detected ($REPO_ROOT): Full edition sources/assets are not present." >&2
    exit 1
fi

for req in "$ANDROID_JAR" "$BUILD_TOOLS/aapt2" "$BUILD_TOOLS/d8" "$BUILD_TOOLS/zipalign" "$BUILD_TOOLS/apksigner" "$LLVM_BIN/aarch64-linux-android26-clang" "$LLVM_BIN/x86_64-linux-android26-clang"; do
    if [ ! -e "$req" ]; then
        echo "ERROR: Required Android toolchain item missing: $req" >&2
        exit 1
    fi
done

BUILD_BASE="$SCRIPT_DIR/build"
WORK_BASE="${ANDROID_WORK_BASE:-/tmp/zc_android_pc_work}"
APP_VERSION="${APP_VERSION:-v0.9.3}"
TOOLS_DIR="$WORK_BASE/tools"
KEYSTORE="${ANDROID_RELEASE_KEYSTORE:-$CROSS_ROOT/zucompleluxe-release.keystore}"
KEY_ALIAS="${ANDROID_KEY_ALIAS:-zucompleluxe}"
KEY_PASS="${ANDROID_KEY_PASS:-zucompleluxe_rel_2026}"

mkdir -p "$BUILD_BASE" "$TOOLS_DIR"

echo "=== [TOOLS] Compiling host zc_ico_tool ==="
HOST_CC="${HOST_CC:-clang-18}"
if ! command -v "$HOST_CC" >/dev/null 2>&1; then
    HOST_CC="cc"
fi
"$HOST_CC" -O2 -Wall -Wextra -DZC_HOST_CLI \
    -I"$COMPAT_DIR/common" \
    "$COMPAT_DIR/android/tools/zc_ico_tool.c" \
    "$COMPAT_DIR/common/zc_ico_extract.c" \
    -lz -lm \
    -o "$TOOLS_DIR/zc_ico_tool"

build_placeholder_png() {
    local out_png="$1"
    python3 - "$out_png" <<'PYEOF'
import struct, sys, zlib
w, h = 48, 48
raw = bytearray()
for y in range(h):
    raw.append(0)
    for x in range(w):
        if 6 <= x < 42 and 6 <= y < 42:
            raw.extend((0x20, 0x60, 0x38, 0xFF))
        else:
            raw.extend((0x00, 0x00, 0x00, 0x00))
def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b"")
with open(sys.argv[1], "wb") as f:
    f.write(png)
PYEOF
}

verify_android_so_dir() {
    local so_dir="$1"
    local abi="$2"
    local sys_dir
    if [ "$abi" = "arm64-v8a" ]; then
        sys_dir="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/${API_LEVEL}"
    else
        sys_dir="$NDK_DIR/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/x86_64-linux-android/${API_LEVEL}"
    fi
    python3 - "$so_dir" "$sys_dir" <<'PYEOF'
import os, re, subprocess, sys

so_dir, sys_dir = sys.argv[1], sys.argv[2]
files = sorted(os.listdir(so_dir))
assert files, f"No files in {so_dir}"

sys_syms = set()
for sfn in ("libc.so", "libm.so", "libdl.so", "libz.so", "liblog.so", "libandroid.so", "libEGL.so", "libGLESv2.so", "libaaudio.so"):
    sp = os.path.join(sys_dir, sfn)
    if os.path.isfile(sp):
        for line in subprocess.check_output(["nm", "-D", "--defined-only", sp], text=True, stderr=subprocess.STDOUT).splitlines():
            pts = line.split()
            if len(pts) >= 3:
                sys_syms.add(pts[2].split("@")[0])

bundled_syms = set()
for fn in files:
    if fn.endswith(".so"):
        for line in subprocess.check_output(["nm", "-D", "--defined-only", os.path.join(so_dir, fn)], text=True, stderr=subprocess.STDOUT).splitlines():
            pts = line.split()
            if len(pts) >= 3:
                bundled_syms.add(pts[2].split("@")[0])

for fn in files:
    if not re.match(r"^lib[^/]+\.so$", fn):
        raise RuntimeError(f"Invalid Android native lib filename: {so_dir}/{fn}")
    full = os.path.join(so_dir, fn)
    d_out = subprocess.check_output(["readelf", "-W", "-d", full], text=True, stderr=subprocess.STDOUT)
    if "/data/data/com.termux" in d_out:
        raise RuntimeError(f"Termux RUNPATH/RPATH present in {full}:\n{d_out}")
    for line in d_out.splitlines():
        if "(RUNPATH)" in line or "(RPATH)" in line:
            m = re.search(r"\[([^\]]*)\]", line)
            val = m.group(1) if m else line
            if val != "$ORIGIN":
                raise RuntimeError(f"Malformed RUNPATH/RPATH {val!r} in {full}: {line}")
        if "(NEEDED)" in line or "(SONAME)" in line:
            m = re.search(r"\[([^\]]+)\]", line)
            if m:
                val = m.group(1)
                if not re.match(r"^lib[^/]+\.so$", val):
                    raise RuntimeError(f"Versioned or invalid ELF NEEDED/SONAME {val!r} in {full}: {line}")
    l_out = subprocess.check_output(["readelf", "-W", "-l", full], text=True, stderr=subprocess.STDOUT)
    for line in l_out.splitlines():
        if line.strip().startswith("LOAD"):
            align = line.split()[-1]
            if int(align, 16) < 0x4000:
                raise RuntimeError(f"ELF LOAD segment alignment < 0x4000 ({align}) in {full}")
    v_out = subprocess.check_output(["readelf", "-V", full], text=True, stderr=subprocess.STDOUT)
    for line in v_out.splitlines():
        if re.search(r"(?:File:|Name:)\s+\S+\.so\.[0-9]", line):
            raise RuntimeError(f"Versioned ELF symbol-version ref/def in {full}: {line}")
    if fn != "libc++_shared.so":
        u_out = subprocess.check_output(["nm", "-D", "-u", full], text=True, stderr=subprocess.STDOUT)
        missing = []
        for line in u_out.splitlines():
            pts = line.split()
            if len(pts) >= 2 and pts[0] != "w":
                sym = pts[-1].split("@")[0]
                if sym not in sys_syms and sym not in bundled_syms:
                    missing.append(sym)
        if missing:
            raise RuntimeError(f"Unresolved non-weak symbols in {full}: {missing[:15]}")
print(f"Verified 16KB-aligned clean ELF libs in {so_dir} ({len(files)} libs: {', '.join(files)})")
PYEOF
}

abi_cc() {
    local abi="$1"
    if [ "$abi" = "arm64-v8a" ]; then
        echo "$LLVM_BIN/aarch64-linux-android${API_LEVEL}-clang"
    elif [ "$abi" = "x86_64" ]; then
        echo "$LLVM_BIN/x86_64-linux-android${API_LEVEL}-clang"
    else
        echo "Unsupported ABI: $abi" >&2
        exit 1
    fi
}

build_runner_so_for_abi() {
    local ABI="$1"
    local LITE_RUNNER_FLAG="$2"
    local RUNNER_DIR="$3"
    local CC
    CC="$(abi_cc "$ABI")"
    local PREBUILT="$PREBUILT_ROOT/$ABI"
    local OBJ_DIR="$RUNNER_DIR/obj_runner_$ABI"
    local STAGE_LIB="$RUNNER_DIR/apk_stage/lib/$ABI"
    mkdir -p "$OBJ_DIR" "$STAGE_LIB"

    local C_SOURCES=(
        "$COMPAT_DIR/common/zc_vfs.c"
        "$COMPAT_DIR/common/zc_curv.c"
        "$COMPAT_DIR/native_runtime/zc_native_cpu.c"
        "$COMPAT_DIR/native_runtime/zc_elf_emit.c"
        "$COMPAT_DIR/native_runtime/zc_arm64_emit.c"
        "$COMPAT_DIR/native_runtime/zc_x86_64_emit.c"
        "$COMPAT_DIR/native_runtime/zc_aot_compiler.c"
        "$COMPAT_DIR/native_runtime/zc_aot_loader.c"
        "$COMPAT_DIR/native_runtime/zc_arm64_jit.c"
        "$COMPAT_DIR/native_runtime/zc_guest_resolver.c"
        "$COMPAT_DIR/native_runtime/zc_pe_loader_native.c"
        "$COMPAT_DIR/native_runtime/zc_x86_patch_exec.c"
        "$COMPAT_DIR/native_runtime/zc_win32_native.c"
        "$COMPAT_DIR/native_runtime/zc_native_runner.c"
        "$COMPAT_DIR/native_runtime/zc_native_blitter_inject.c"
        "$SCRIPT_DIR/runner/jni/zuma_runner_jni.c"
        "$SCRIPT_DIR/jni/zc_audio_openmpt.c"
    )
    if [ "$LITE_RUNNER_FLAG" -eq 0 ]; then
        C_SOURCES+=("$COMPAT_DIR/native_runtime/zc_native_webp_inject.c")
    fi
    for src_path in "${C_SOURCES[@]}"; do
        local base_name
        base_name="$(basename "${src_path%.c}")"
        "$CC" -std=c11 -O2 -fPIC -fno-strict-aliasing -Wall -Wextra \
            -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable \
            -DZUCOMPLELUXE_EDITION_LITE="$LITE_RUNNER_FLAG" \
            -I"$COMPAT_DIR/common" \
            -I"$COMPAT_DIR/native_runtime" \
            -I"$SCRIPT_DIR/jni" \
            -I"$PREBUILT/include" \
            -c "$src_path" \
            -o "$OBJ_DIR/$base_name.o"
    done

    local WEBP_LINK=()
    local EXTRA_LIBS=(libjpeg.so libpng16.so libmpg123.so libogg.so libvorbis.so libvorbisfile.so libc++_shared.so libopenmpt.so)
    if [ "$LITE_RUNNER_FLAG" -eq 0 ]; then
        WEBP_LINK=(-lwebpdecoder)
        EXTRA_LIBS=(libwebpdecoder.so "${EXTRA_LIBS[@]}")
    fi

    "$CC" -shared \
        -Wl,-soname,libzumarunner.so \
        -Wl,-z,max-page-size=16384 \
        -Wl,-z,noexecstack \
        -Wl,--export-dynamic \
        -Wl,--hash-style=gnu \
        -Wl,--no-undefined \
        -s \
        -o "$STAGE_LIB/libzumarunner.so" \
        "$OBJ_DIR/"*.o \
        -L"$PREBUILT/lib" \
        "${WEBP_LINK[@]}" -landroid -llog -lEGL -lGLESv2 -laaudio -lz -lm -ldl -pthread

    for lib in "${EXTRA_LIBS[@]}"; do
        cp -L "$PREBUILT/lib/$lib" "$STAGE_LIB/$lib"
    done
}

if [ ! -f "$KEYSTORE" ]; then
    mkdir -p "$(dirname "$KEYSTORE")"
    keytool -genkeypair -v -keystore "$KEYSTORE" \
        -storepass "$KEY_PASS" -alias "$KEY_ALIAS" -keypass "$KEY_PASS" \
        -keyalg RSA -keysize 2048 -validity 10000 \
        -dname "CN=Rizky Bayuu,OU=ZuCompleluxe,O=ZuCompleluxe,C=ID" >/dev/null 2>&1
fi

build_patcher_so_for_abi() {
    local EDITION="$1"
    local LITE_FLAG="$2"
    local BUILD_ROOT="$3"
    local ABI="$4"
    local CC
    CC="$(abi_cc "$ABI")"
    local PREBUILT="$PREBUILT_ROOT/$ABI"
    local OBJ_DIR="$BUILD_ROOT/obj_patcher_$ABI"
    local STAGE_LIB="$BUILD_ROOT/apk_stage/lib/$ABI"
    mkdir -p "$OBJ_DIR" "$STAGE_LIB"

    local C_SOURCES=(
        "$COMPAT_DIR/common/zc_vfs.c"
        "$COMPAT_DIR/common/zc_curv.c"
        "$COMPAT_DIR/common/zc_ico_extract.c"
        "$COMPAT_DIR/common/zc_android_image_scaler.c"
        "$REPO_ROOT/src/app/zc_proc_assets.c"
        "$REPO_ROOT/src/app/zc_ach_assets.c"
        "$COMPAT_DIR/common/zc_android_pe_patcher.c"
        "$COMPAT_DIR/native_runtime/zc_elf_emit.c"
        "$COMPAT_DIR/native_runtime/zc_arm64_emit.c"
        "$COMPAT_DIR/native_runtime/zc_x86_64_emit.c"
        "$COMPAT_DIR/native_runtime/zc_aot_compiler.c"
        "$REPO_ROOT/src/app/zc_pe_core.c"
        "$REPO_ROOT/src/app/zc_pe_upx.c"
        "$REPO_ROOT/src/app/zc_site_resolver.c"
        "$REPO_ROOT/src/app/zc_pe_stages.c"
        "$REPO_ROOT/src/app/zc_pe_stages_ext.c"
        "$REPO_ROOT/src/app/zc_pe_verifier.c"
        "$REPO_ROOT/src/app/zc_x86.c"
        "$SCRIPT_DIR/patcher/jni/zc_clay_gles.c"
        "$SCRIPT_DIR/patcher/jni/zc_patcher_clay_app.c"
        "$SCRIPT_DIR/patcher/jni/zuma_patcher_jni.c"
    )
    for src_path in "${C_SOURCES[@]}"; do
        local base_name
        base_name="$(basename "${src_path%.c}")"
        "$CC" -std=c11 -O2 -fPIC -Wall -Wextra -Wno-unused-parameter -Wno-unused-function \
            -Wno-unused-variable -Wno-sign-compare -Wno-missing-field-initializers \
            -DZUCOMPLELUXE_EDITION_LITE="$LITE_FLAG" \
            -I"$COMPAT_DIR/common/win32_pe_compat" \
            -I"$COMPAT_DIR/common" \
            -I"$COMPAT_DIR/native_runtime" \
            -I"$REPO_ROOT/src/app" \
            -I"$SCRIPT_DIR/patcher/jni" \
            -I"$PREBUILT/include" \
            -c "$src_path" \
            -o "$OBJ_DIR/$base_name.o"
    done

    "$CC" -shared \
        -Wl,-soname,libzupatcher.so \
        -Wl,-z,max-page-size=16384 \
        -Wl,-z,noexecstack \
        -Wl,--hash-style=gnu \
        -Wl,--no-undefined \
        -s \
        -o "$STAGE_LIB/libzupatcher.so" \
        "$OBJ_DIR/"*.o \
        -L"$PREBUILT/lib" \
        -ljpeg -lpng16 -lgif -lz -landroid -llog -lEGL -lGLESv2 -lm -ldl

    for lib in libjpeg.so libpng16.so libgif.so; do
        cp -L "$PREBUILT/lib/$lib" "$STAGE_LIB/$lib"
    done
}

build_patcher_apk() {
    local EDITION="$1"
    local LITE_FLAG="$2"
    local PKG_NAME="$3"
    local APP_LABEL="$4"
    local SRC_ICO="$5"
    local EXPECTED_DIMS="$6"
    local APK_NAME="$7"

    local BUILD_ROOT="$WORK_BASE/$EDITION"
    local OUT_APK="$BUILD_BASE/$APK_NAME"

    echo ""
    echo "=== [$EDITION] Building Unified Single-APK Multi-ABI Build ($PKG_NAME, icon=$SRC_ICO) ==="
    rm -rf "$BUILD_ROOT"
    mkdir -p "$BUILD_ROOT/res_out" "$BUILD_ROOT/res_src/values" \
             "$BUILD_ROOT/res_src/drawable" \
             "$BUILD_ROOT/res_src/xml" \
             "$BUILD_ROOT/res_src/mipmap-anydpi-v26" \
             "$BUILD_ROOT/res_src/mipmap-xxxhdpi-v4" "$BUILD_ROOT/gen" \
             "$BUILD_ROOT/classes" "$BUILD_ROOT/dex" \
             "$BUILD_ROOT/apk_stage/assets/fonts"

    local ICON_PNG="$BUILD_ROOT/res_src/mipmap-xxxhdpi-v4/ic_launcher.png"
    local FG_PNG="$BUILD_ROOT/res_src/mipmap-xxxhdpi-v4/ic_launcher_foreground.png"
    "$TOOLS_DIR/zc_ico_tool" --ico "$SRC_ICO" "$ICON_PNG" 0
    "$TOOLS_DIR/zc_ico_tool" --pad-adaptive "$ICON_PNG" "$FG_PNG"

    cp "$SCRIPT_DIR/patcher/res/drawable/ic_launcher_background.xml" \
       "$BUILD_ROOT/res_src/drawable/ic_launcher_background.xml"
    cp "$SCRIPT_DIR/patcher/res/mipmap-anydpi-v26/ic_launcher.xml" \
       "$BUILD_ROOT/res_src/mipmap-anydpi-v26/ic_launcher.xml"
    cp "$SCRIPT_DIR/patcher/res/xml/game_mode_config.xml" \
       "$BUILD_ROOT/res_src/xml/game_mode_config.xml"

    sed -e "s/package=\"com.rizkybayuu.zucompleluxe\"/package=\"$PKG_NAME\"/" \
        "$SCRIPT_DIR/patcher/AndroidManifest.xml" > "$BUILD_ROOT/AndroidManifest.xml"

    cat > "$BUILD_ROOT/res_src/values/strings.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<resources>
    <string name="app_name">$APP_LABEL</string>
</resources>
EOF

    aapt2 compile --no-crunch --dir "$BUILD_ROOT/res_src" -o "$BUILD_ROOT/res_out/res.zip"
    aapt2 link \
        -o "$BUILD_ROOT/base.apk_" \
        --manifest "$BUILD_ROOT/AndroidManifest.xml" \
        -I "$ANDROID_JAR" \
        --java "$BUILD_ROOT/gen" \
        "$BUILD_ROOT/res_out/res.zip"

    local -a JAVA_FILES CLASS_FILES
    mapfile -d '' JAVA_FILES < <(find "$SCRIPT_DIR/patcher/java" "$SCRIPT_DIR/runner/java" "$BUILD_ROOT/gen" \
        -name "*.java" ! -name "ApkBuilderSigner.java" -print0)
    javac --release 8 -Xlint:-options -cp "$ANDROID_JAR" -d "$BUILD_ROOT/classes" "${JAVA_FILES[@]}"
    mapfile -d '' CLASS_FILES < <(find "$BUILD_ROOT/classes" -name "*.class" -print0)
    d8 --min-api 26 --lib "$ANDROID_JAR" --output "$BUILD_ROOT/dex" "${CLASS_FILES[@]}"

    build_patcher_so_for_abi "$EDITION" "$LITE_FLAG" "$BUILD_ROOT" "arm64-v8a"
    build_runner_so_for_abi "arm64-v8a" "$LITE_FLAG" "$BUILD_ROOT"
    verify_android_so_dir "$BUILD_ROOT/apk_stage/lib/arm64-v8a" "arm64-v8a"

    build_patcher_so_for_abi "$EDITION" "$LITE_FLAG" "$BUILD_ROOT" "x86_64"
    build_runner_so_for_abi "x86_64" "$LITE_FLAG" "$BUILD_ROOT"
    verify_android_so_dir "$BUILD_ROOT/apk_stage/lib/x86_64" "x86_64"

    local ED_TAG="full"
    if [ "$LITE_FLAG" -eq 1 ]; then
        ED_TAG="lite"
    fi
    cat > "$BUILD_ROOT/apk_stage/assets/zc_launch_config.txt" <<EOF
game_dir=
mode=full_game
edition=$ED_TAG
EOF
    cp "$REPO_ROOT/res/fonts/"*.ttf "$BUILD_ROOT/apk_stage/assets/fonts/"

    echo "=== [$EDITION] Staging sidecar DLL modules from bin/modules (lite=$LITE_FLAG) ==="
    python3 - "$REPO_ROOT/bin/modules" \
              "$BUILD_ROOT/apk_stage/assets/modules" "$LITE_FLAG" <<'PYEOF'
import os, shutil, sys

src_dir, dst_dir, lite_flag = sys.argv[1], sys.argv[2], int(sys.argv[3])
canonical_full = {
    "zumadllchecker.dll", "zumacustommap.dll", "zumacplxcredit.dll",
    "zumatestingkit.dll", "zumadisplay.dll", "zumareshandler.dll",
    "zumapriority.dll", "zumablends.dll", "zumapathattr.dll",
    "zumaextraoption.dll", "zumacolorblind.dll", "zumaerrorreport.dll",
    "zumaextraskin.dll", "zumacustompath.dll", "zumacolorramp.dll", "zumaachievement.dll", "zumaextraadv.dll", "zumapopup.dll",
    "zumawebploader.dll", "zumawebpplayer.dll", "zumaoverlay.dll",
    "zumatransition.dll", "zumaextracurve.dll", "zumaextracolor.dll",
}
lite_dlls = {
    "zumadllchecker.dll", "zumacustommap.dll", "zumacplxcredit.dll",
    "zumatestingkit.dll", "zumadisplay.dll", "zumareshandler.dll",
    "zumapriority.dll", "zumablends.dll", "zumapathattr.dll",
    "zumaextraoption.dll", "zumacolorblind.dll", "zumaerrorreport.dll",
    "zumaextraskin.dll", "zumacustompath.dll", "zumacolorramp.dll", "zumaachievement.dll", "zumaextraadv.dll", "zumapopup.dll",
    "zumaextracurve.dll", "zumaextracolor.dll",
}
os.makedirs(dst_dir, exist_ok=True)
count = 0
for fn in sorted(os.listdir(src_dir)):
    low = fn.lower()
    if not low.endswith(".dll"):
        continue
    if lite_flag:
        if low not in lite_dlls:
            continue
    else:
        if low not in canonical_full:
            continue
    shutil.copy2(os.path.join(src_dir, fn), os.path.join(dst_dir, fn))
    count += 1

expected = 20 if lite_flag else 24
assert count == expected, f"Expected {expected} modules for lite={lite_flag}, staged {count} from {src_dir}"
print(f"Staged {count} sidecar DLLs in assets/modules/")
PYEOF

    if [ "$LITE_FLAG" -eq 0 ]; then
        cp -r "$REPO_ROOT/assets/patch-only" "$BUILD_ROOT/apk_stage/assets/"
        cp -r "$REPO_ROOT/assets/full-game" "$BUILD_ROOT/apk_stage/assets/"
    else
        echo "=== [$EDITION] Filtering Lite assets via Pillow WebP->PNG frame 0 ==="
        python3 - "$REPO_ROOT/assets" "$BUILD_ROOT/apk_stage/assets" "$WORK_BASE/lite_fullgame_cache" <<'PYEOF'
import os, shutil, sys
from PIL import Image

src_root, dst_root, cache_dir = sys.argv[1:4]
po_src = os.path.join(src_root, "patch-only")
po_dst = os.path.join(dst_root, "patch-only")
lite_po_files = [
    "properties/layout.xml",
    "images/_baSymbol.jpg",
    "images/_baDotSymbol.jpg",
    "images/zumacompleluxelogo.png",
    "images/baBallBlack.gif",
    "images/baBallBrown.gif",
    "images/baBallCream.gif",
    "images/baBallCyan.gif",
    "images/baBallNavy.gif",
    "images/baBallOrange.gif",
    "images/ach_card_trophies_6x1_sheet.jpg",
    "images/_ach_card_trophies_6x1_sheet.jpg",
    "images/ach_reward_icons_40.jpg",
    "images/_ach_reward_icons_40.jpg",
    "images/ach_mm_trophies_6x3_sheet.jpg",
    "images/_ach_mm_trophies_6x3_sheet.jpg",
    "images/ach_vfx_bomb.jpg", "images/_ach_vfx_bomb.jpg",
    "images/ach_vfx_combo.jpg", "images/_ach_vfx_combo.jpg",
    "images/ach_vfx_end_trail.jpg", "images/_ach_vfx_end_trail.jpg",
    "images/ach_vfx_laser.jpg", "images/_ach_vfx_laser.jpg",
    "images/ach_vfx_path_start.jpg", "images/_ach_vfx_path_start.jpg",
    "images/ach_vfx_pop.jpg", "images/_ach_vfx_pop.jpg",
    "images/ach_vfx_trail.jpg", "images/_ach_vfx_trail.jpg",
    "images/ach_reward_icons_locked_40.jpg",
    "images/_ach_reward_icons_locked_40.jpg",
    "images/ach_frog_emerald.jpg", "images/_ach_frog_emerald.jpg",
    "images/ach_frog_emerald_top.jpg", "images/_ach_frog_emerald_top.jpg",
    "images/ach_frog_emerald_tongue.jpg", "images/_ach_frog_emerald_tongue.jpg",
    "images/ach_frog_emerald_eyeblink.jpg", "images/_ach_frog_emerald_eyeblink.jpg",
    "images/ach_frog_obsidian.jpg", "images/_ach_frog_obsidian.jpg",
    "images/ach_frog_obsidian_top.jpg", "images/_ach_frog_obsidian_top.jpg",
    "images/ach_frog_obsidian_tongue.jpg", "images/_ach_frog_obsidian_tongue.jpg",
    "images/ach_frog_obsidian_eyeblink.jpg", "images/_ach_frog_obsidian_eyeblink.jpg",
    "images/ach_frog_sungod.jpg", "images/_ach_frog_sungod.jpg",
    "images/ach_frog_sungod_top.jpg", "images/_ach_frog_sungod_top.jpg",
    "images/ach_frog_sungod_tongue.jpg", "images/_ach_frog_sungod_tongue.jpg",
    "images/ach_frog_sungod_eyeblink.jpg", "images/_ach_frog_sungod_eyeblink.jpg",
    "images/ach_frog_cosmic.jpg", "images/_ach_frog_cosmic.jpg",
    "images/ach_frog_cosmic_top.jpg", "images/_ach_frog_cosmic_top.jpg",
    "images/ach_frog_cosmic_tongue.jpg", "images/_ach_frog_cosmic_tongue.jpg",
    "images/ach_frog_cosmic_eyeblink.jpg", "images/_ach_frog_cosmic_eyeblink.jpg",
    "images/ach_frog_prismatic.jpg", "images/_ach_frog_prismatic.jpg",
    "images/ach_frog_prismatic_top.jpg", "images/_ach_frog_prismatic_top.jpg",
    "images/ach_frog_prismatic_tongue.jpg", "images/_ach_frog_prismatic_tongue.jpg",
    "images/ach_frog_prismatic_eyeblink.jpg", "images/_ach_frog_prismatic_eyeblink.jpg",
]
for rel in lite_po_files:
    sp = os.path.join(po_src, rel)
    if not os.path.isfile(sp) and rel.startswith("images/"):
        alt = os.path.join(po_src, "media", rel[len("images/"):])
        if os.path.isfile(alt):
            sp = alt
    if os.path.isfile(sp):
        dp = os.path.join(po_dst, rel)
        os.makedirs(os.path.dirname(dp), exist_ok=True)
        shutil.copy2(sp, dp)

fg_src = os.path.join(src_root, "full-game")
fg_dst = os.path.join(dst_root, "full-game")
all_rel = set()
for dirp, _, fns in os.walk(fg_src):
    for fn in fns:
        full = os.path.join(dirp, fn)
        rel = os.path.relpath(full, fg_src).replace("\\", "/")
        all_rel.add(rel.lower())

copied_cnt, conv_cnt, skipped_trans = 0, 0, 0
for dirp, _, fns in os.walk(fg_src):
    for fn in sorted(fns):
        if fn.startswith(".") or fn.lower() in ("thumbs.db", "desktop.ini"):
            continue
        full = os.path.join(dirp, fn)
        rel = os.path.relpath(full, fg_src).replace("\\", "/")
        parts = rel.split("/")
        if len(parts) < 2:
            continue
        if len(parts) >= 2 and parts[1].lower() == "transitions":
            skipped_trans += 1
            continue
        if rel.lower().endswith(".webp"):
            png_rel = rel[:-5] + ".png"
            if png_rel.lower() in all_rel:
                continue
            cached_png = os.path.join(cache_dir, png_rel)
            if not os.path.isfile(cached_png) or os.path.getmtime(cached_png) < os.path.getmtime(full):
                os.makedirs(os.path.dirname(cached_png), exist_ok=True)
                with Image.open(full) as im:
                    im.seek(0)
                    im.convert("RGBA").save(cached_png, format="PNG")
            dp = os.path.join(fg_dst, png_rel)
            os.makedirs(os.path.dirname(dp), exist_ok=True)
            shutil.copy2(cached_png, dp)
            conv_cnt += 1
        else:
            dp = os.path.join(fg_dst, rel)
            os.makedirs(os.path.dirname(dp), exist_ok=True)
            shutil.copy2(full, dp)
            copied_cnt += 1

print(f"Lite assets ready: copied={copied_cnt}, webp->png_frame0={conv_cnt}, skipped_transitions={skipped_trans}")
PYEOF
    fi

    python3 - "$BUILD_ROOT/base.apk_" "$BUILD_ROOT/dex/classes.dex" \
              "$BUILD_ROOT/apk_stage" "$BUILD_ROOT/unaligned.apk" <<'PYEOF'
import os, sys, zipfile
base_apk, dex_path, stage_dir, out_apk = sys.argv[1:5]
with zipfile.ZipFile(base_apk, "r") as zin, zipfile.ZipFile(out_apk, "w", compression=zipfile.ZIP_DEFLATED) as zout:
    for item in zin.infolist():
        if item.filename.startswith("META-INF/"):
            continue
        if item.filename == "resources.arsc" or item.filename.endswith(".png"):
            zi = zipfile.ZipInfo(item.filename)
            zi.compress_type = zipfile.ZIP_STORED
            zout.writestr(zi, zin.read(item.filename))
        else:
            zout.writestr(item, zin.read(item.filename))
    zout.write(dex_path, "classes.dex")
    for dp, _, fns in os.walk(stage_dir):
        for fn in sorted(fns):
            full = os.path.join(dp, fn)
            arc = os.path.relpath(full, stage_dir).replace("\\", "/")
            zout.write(full, arc)
PYEOF

    zipalign -f -p 4 "$BUILD_ROOT/unaligned.apk" "$BUILD_ROOT/aligned.apk"
    apksigner sign \
        --v1-signing-enabled false \
        --v2-signing-enabled true \
        --v3-signing-enabled true \
        --ks "$KEYSTORE" \
        --ks-pass "pass:$KEY_PASS" \
        --ks-key-alias "$KEY_ALIAS" \
        --key-pass "pass:$KEY_PASS" \
        --out "$OUT_APK" \
        "$BUILD_ROOT/aligned.apk"

    apksigner verify --print-certs --verbose "$OUT_APK" | head -n 14
    ls -lh "$OUT_APK"
}

package_release_zip() {
    local APK_NAME="$1"
    local ZIP_NAME="$2"
    local APK_PATH="$BUILD_BASE/$APK_NAME"
    local ZIP_PATH="$BUILD_BASE/$ZIP_NAME"

    echo "=== [PACKAGE] Creating $ZIP_NAME (ZIP_DEFLATED) ==="
    python3 - "$APK_PATH" "$APK_NAME" "$REPO_ROOT" "$ZIP_PATH" <<'PYEOF'
import os, sys, zipfile
apk_path, apk_name, repo_root, out_zip = sys.argv[1:5]
docs = ["README.md", "CHANGELOG.md", "LICENSE.md"]
tmp_zip = out_zip + ".tmp"
with zipfile.ZipFile(tmp_zip, "w", compression=zipfile.ZIP_DEFLATED) as zout:
    zout.write(apk_path, apk_name)
    for doc in docs:
        zout.write(os.path.join(repo_root, doc), doc)
os.replace(tmp_zip, out_zip)
print(f"Packaged {out_zip} ({os.path.getsize(out_zip)} bytes)")
PYEOF
}

if [ "$DO_FULL" -eq 1 ]; then
    build_patcher_apk "full" 0 "com.rizkybayuu.zucompleluxe" "ZuCompleluxe" \
        "$REPO_ROOT/res/app.ico" "128x128" "ZuCompleluxe.apk"
    if [ "$DO_ZIP" -eq 1 ]; then
        package_release_zip "ZuCompleluxe.apk" "ZuCompleluxe-${APP_VERSION}-android.zip"
    fi
fi

if [ "$DO_LITE" -eq 1 ]; then
    build_patcher_apk "lite" 1 "com.rizkybayuu.zucompleluxe.lite" "ZuCompleluxe Lite" \
        "$REPO_ROOT/res/app_lite.ico" "256x256" "ZuCompleluxe-lite.apk"
    if [ "$DO_ZIP" -eq 1 ]; then
        package_release_zip "ZuCompleluxe-lite.apk" "ZuCompleluxe-lite-${APP_VERSION}-android.zip"
    fi
fi

echo "=== [ASSERT] Verifying Unified 1-APK Anti-Dropper Architecture, Multi-ABI, DLL parity & Lite isolation ==="
python3 - "$REPO_ROOT/bin/modules/zumareshandler.dll" "$DO_FULL" "$DO_LITE" \
          "$BUILD_BASE/ZuCompleluxe.apk" "$BUILD_BASE/ZuCompleluxe-lite.apk" \
          "$BUILD_TOOLS/aapt2" "$BUILD_TOOLS/apksigner" <<'PYEOF'
import hashlib, subprocess, sys, zipfile

ref_dll, do_full, do_lite, full_apk, lite_apk, aapt2, apksigner = (
    sys.argv[1], int(sys.argv[2]), int(sys.argv[3]),
    sys.argv[4], sys.argv[5], sys.argv[6], sys.argv[7]
)
ref_sha = hashlib.sha256(open(ref_dll, "rb").read()).hexdigest()

def check_apk(apk, is_lite):
    perms = subprocess.check_output([aapt2, "dump", "permissions", apk], text=True)
    assert "android.permission.REQUEST_INSTALL_PACKAGES" not in perms, f"{apk}: must NOT declare REQUEST_INSTALL_PACKAGES (triggers Play Protect/MIUI 'App not installed' block)!\n{perms}"
    assert "android.permission.UPDATE_PACKAGES_WITHOUT_USER_ACTION" not in perms, f"{apk}: must NOT declare UPDATE_PACKAGES_WITHOUT_USER_ACTION (Play Protect silent-installer heuristic)!\n{perms}"
    assert "android.permission.INTERNET" in perms, f"{apk}: missing INTERNET"
    assert "android.permission.MANAGE_EXTERNAL_STORAGE" in perms, f"{apk}: missing MANAGE_EXTERNAL_STORAGE"

    sig = subprocess.check_output([apksigner, "verify", "--print-certs", "--verbose", apk], text=True)
    assert "Verified using v1 scheme (JAR signing): false" in sig, f"{apk}: v1 JAR signing still enabled"
    assert "Verified using v2 scheme (APK Signature Scheme v2): true" in sig
    assert "Verified using v3 scheme (APK Signature Scheme v3): true" in sig
    assert "CN=Rizky Bayuu" in sig and "Debug" not in sig, f"{apk}: unexpected cert DN:\n{sig}"

    with zipfile.ZipFile(apk, "r") as z:
        names = set(z.namelist())
        assert not any(n.lower().endswith(".apk") for n in names), f"{apk}: still contains nested .apk!"
        assert not any(n.startswith("META-INF/") for n in names), f"{apk}: leftover META-INF entries!"
        for abi in ("arm64-v8a", "x86_64"):
            assert f"lib/{abi}/libzupatcher.so" in names, f"{apk}: missing {abi} libzupatcher.so"
            assert f"lib/{abi}/libzumarunner.so" in names, f"{apk}: missing {abi} libzumarunner.so"
            assert f"lib/{abi}/libopenmpt.so" in names, f"{apk}: missing {abi} libopenmpt.so"
            if is_lite:
                assert f"lib/{abi}/libwebpdecoder.so" not in names, f"{apk}: Lite must exclude {abi} libwebpdecoder.so"
            else:
                assert f"lib/{abi}/libwebpdecoder.so" in names, f"{apk}: Full missing {abi} libwebpdecoder.so"
        dlls = sorted(n for n in names if n.startswith("assets/modules/") and n.lower().endswith(".dll"))
        expected_dlls = 20 if is_lite else 24
        assert len(dlls) == expected_dlls, f"{apk}: expected {expected_dlls} DLLs, got {len(dlls)}"
        got_sha = hashlib.sha256(z.read("assets/modules/zumareshandler.dll")).hexdigest()
        assert got_sha == ref_sha, f"{apk}: stale zumareshandler.dll ({got_sha} != {ref_sha})"
        if is_lite:
            assert not any("webp" in n.lower() for n in names), f"{apk}: Lite APK must not contain webp assets"
    print(f"PASS Unified 1-APK check (lite={is_lite}, dlls={len(dlls)}, 0 nested APKs, 0 REQUEST_INSTALL_PACKAGES, v2+v3): {apk}")

if do_full:
    check_apk(full_apk, 0)
if do_lite:
    check_apk(lite_apk, 1)
PYEOF
echo "BUILD_ANDROID_PC_DONE"
