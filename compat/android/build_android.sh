#!/data/data/com.termux/files/usr/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
COMPAT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
REPO_ROOT="$(cd "$COMPAT_DIR/.." && pwd)"
PREFIX_DIR="${PREFIX:-/data/data/com.termux/files/usr}"
ANDROID_JAR="${ANDROID_JAR:-$PREFIX_DIR/share/android-sdk/android-35/android.jar}"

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

if [ ! -f "$ANDROID_JAR" ]; then
    echo "ERROR: android.jar not found at $ANDROID_JAR" >&2
    exit 1
fi

BUILD_BASE="$SCRIPT_DIR/build"
APP_VERSION="${APP_VERSION:-v0.9.0.1}"
TOOLS_DIR="${TMPDIR:-/data/data/com.termux/files/usr/tmp}/zc_tools"
KEYSTORE="${ANDROID_RELEASE_KEYSTORE:-$HOME/.zucompleluxe-release.keystore}"
KEY_ALIAS="${ANDROID_KEY_ALIAS:-zucompleluxe}"
KEY_PASS="${ANDROID_KEY_PASS:-zucompleluxe_rel_2026}"

mkdir -p "$TOOLS_DIR" "$BUILD_BASE"

echo "=== [TOOLS] Compiling zc_ico_tool ==="
clang -O2 -Wall -Wextra -DZC_HOST_CLI \
    -I"$COMPAT_DIR/common" \
    "$COMPAT_DIR/android/tools/zc_ico_tool.c" \
    "$COMPAT_DIR/common/zc_ico_extract.c" \
    -lz -lm \
    -o "$TOOLS_DIR/zc_ico_tool"

echo "=== [TOOLS] Compiling dlopen_check (Android linker64 smoke tester) ==="
cat > "$TOOLS_DIR/dlopen_check.c" <<'CEOF'
#include <dlfcn.h>
#include <stdio.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <lib.so> [...]\n", argv[0]);
        return 2;
    }
    for (int i = 1; i < argc; i++) {
        dlerror();
        void *h = dlopen(argv[i], RTLD_NOW);
        if (!h) {
            const char *err = dlerror();
            fprintf(stderr, "dlopen_check FAIL: %s: %s\n", argv[i], err ? err : "unknown error");
            return 1;
        }
        printf("dlopen_check OK: %s\n", argv[i]);
    }
    return 0;
}
CEOF
clang --target=aarch64-linux-android26 -O2 -fPIE -c \
    "$TOOLS_DIR/dlopen_check.c" -o "$TOOLS_DIR/dlopen_check.o"
ld.lld -pie -dynamic-linker /system/bin/linker64 -z noexecstack --eh-frame-hdr --hash-style=gnu -s \
    -o "$TOOLS_DIR/dlopen_check" \
    "$PREFIX_DIR/lib/crtbegin_dynamic.o" \
    "$TOOLS_DIR/dlopen_check.o" \
    /system/lib64/libdl.so \
    /system/lib64/libc.so \
    "$PREFIX_DIR/lib/crtend_android.o"
if readelf -d "$TOOLS_DIR/dlopen_check" | grep -q "/data/data/com.termux"; then
    echo "ERROR: Termux RUNPATH leaked into $TOOLS_DIR/dlopen_check" >&2
    exit 1
fi

# Generate neutral transparent placeholder 48x48 RGBA PNG for runner_template.apk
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

sanitize_android_so() {
    python3 - "$@" <<'PYEOF'
import os, struct, sys

RENAME_MAP = {
    b"libjpeg.so.8": b"libjpeg.so",
    b"libgif.so.7": b"libgif.so",
    b"libz.so.1": b"libz1.so",
}

def elf_hash(name: bytes) -> int:
    h = 0
    for byte in name:
        h = ((h << 4) + byte) & 0xFFFFFFFF
        g = h & 0xF0000000
        if g:
            h ^= (g >> 24)
        h &= (~g) & 0xFFFFFFFF
    return h

def read_cstr(buf: bytearray, start: int) -> bytes:
    end = buf.find(b"\x00", start)
    if end < 0:
        raise RuntimeError(f"Unterminated string in .dynstr at offset {start}")
    return bytes(buf[start:end])

for path in sys.argv[1:]:
    with open(path, "rb") as f:
        data = bytearray(f.read())

    if data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        raise RuntimeError(f"{path}: expected 64-bit little-endian ELF")

    e_shoff, = struct.unpack_from("<Q", data, 40)
    e_shentsize, e_shnum = struct.unpack_from("<HH", data, 58)
    secs = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        secs.append(struct.unpack_from("<IIQQQQIIQQ", data, off))

    dyn_secs = [s for s in secs if s[1] == 6]  # SHT_DYNAMIC
    if not dyn_secs:
        raise RuntimeError(f"{path}: missing SHT_DYNAMIC")
    dyn_sec = dyn_secs[0]
    dyn_off, dyn_sz, dynstr_idx = dyn_sec[4], dyn_sec[5], dyn_sec[6]
    dynstr_sec = secs[dynstr_idx]
    dynstr_off, dynstr_sz = dynstr_sec[4], dynstr_sec[5]

    dynsym_names = set()
    for s in secs:
        if s[1] == 11 and s[6] == dynstr_idx:  # SHT_DYNSYM linked to .dynstr
            sym_off, sym_sz = s[4], s[5]
            entsize = s[9] or 24
            for pos in range(sym_off, sym_off + sym_sz, entsize):
                st_name, = struct.unpack_from("<I", data, pos)
                dynsym_names.add(st_name)

    dyn_entries = []
    dyn_str_offsets = set()
    for pos in range(dyn_off, dyn_off + dyn_sz, 16):
        d_tag, d_val = struct.unpack_from("<QQ", data, pos)
        dyn_entries.append((d_tag, d_val))
        if d_tag in (1, 14, 15, 29):  # NEEDED, SONAME, RPATH, RUNPATH
            dyn_str_offsets.add(d_val)
        if d_tag == 0:
            break

    # Collect string offsets to patch: list of (str_idx, verdef_off_or_None)
    targets = []
    for d_tag, d_val in dyn_entries:
        if d_tag in (1, 14):  # DT_NEEDED, DT_SONAME
            targets.append((d_val, None))

    for s in secs:
        if s[1] == 0x6FFFFFFE and s[6] == dynstr_idx:  # SHT_GNU_verneed
            vn_off = s[4]
            vn_num = s[7]
            cur = vn_off
            for _ in range(vn_num):
                _ver, _cnt, vn_file, _aux, vn_next = struct.unpack_from("<HHIII", data, cur)
                targets.append((vn_file, None))
                dyn_str_offsets.add(vn_file)
                if vn_next == 0:
                    break
                cur += vn_next
        elif s[1] == 0x6FFFFFFD and s[6] == dynstr_idx:  # SHT_GNU_verdef
            vd_off = s[4]
            vd_num = s[7]
            cur = vd_off
            for _ in range(vd_num):
                _ver, _flags, _ndx, vd_cnt, _hash, vd_aux, vd_next = struct.unpack_from("<HHHHIII", data, cur)
                if vd_cnt >= 1:
                    vda_name, _vda_next = struct.unpack_from("<II", data, cur + vd_aux)
                    targets.append((vda_name, cur))
                    dyn_str_offsets.add(vda_name)
                if vd_next == 0:
                    break
                cur += vd_next

    patched_strings = set()
    for str_idx, verdef_cur in targets:
        cur_val = read_cstr(data, dynstr_off + str_idx)
        new_val = RENAME_MAP.get(cur_val)
        if new_val is None:
            continue
        assert len(new_val) < len(cur_val) or len(new_val) == len(cur_val), \
            f"{path}: replacement {new_val!r} longer than {cur_val!r}"
        # Ensure no other .dynsym or .dynamic/.gnu.version_* string offset shares a suffix inside (str_idx, str_idx + len(cur_val)]
        span_end = str_idx + len(cur_val)
        for other in dynsym_names | dyn_str_offsets:
            if str_idx < other <= span_end:
                raise RuntimeError(
                    f"{path}: .dynstr suffix-sharing collision at {str_idx} ({cur_val!r}) with offset {other}"
                )
        if verdef_cur is not None:
            # Recompute vd_hash for Elf64_Verdef.vd_hash (byte offset +8 within Elf64_Verdef)
            struct.pack_into("<I", data, verdef_cur + 8, elf_hash(new_val))
        patched_bytes = new_val + b"\x00" * (len(cur_val) - len(new_val))
        data[dynstr_off + str_idx : dynstr_off + str_idx + len(cur_val)] = patched_bytes
        patched_strings.add((cur_val.decode(), new_val.decode()))

    # Remove DT_RUNPATH (29) and DT_RPATH (15) from .dynamic cleanly
    orig_count = len(dyn_entries)
    filtered = [(t, v) for (t, v) in dyn_entries if t not in (0, 15, 29)]
    removed_rpath = len(dyn_entries) - 1 - len(filtered)
    while len(filtered) < orig_count:
        filtered.append((0, 0))
    for i, (t, v) in enumerate(filtered):
        struct.pack_into("<QQ", data, dyn_off + i * 16, t, v)

    with open(path, "wb") as f:
        f.write(data)
    if patched_strings or removed_rpath:
        print(f"Sanitized {os.path.basename(path)}: renames={sorted(patched_strings)}, stripped_rpath={removed_rpath}")
PYEOF
}

verify_android_so_dir() {
    local so_dir="$1"
    python3 - "$so_dir" <<'PYEOF'
import os, re, subprocess, sys

so_dir = sys.argv[1]
files = sorted(os.listdir(so_dir))
assert files, f"No files in {so_dir}"
for fn in files:
    if not re.match(r"^lib[^/]+\.so$", fn):
        raise RuntimeError(f"Invalid Android native lib filename (must strictly match lib*.so): {so_dir}/{fn}")
    full = os.path.join(so_dir, fn)
    d_out = subprocess.check_output(["readelf", "-d", full], text=True, stderr=subprocess.STDOUT)
    if "/data/data/com.termux" in d_out:
        raise RuntimeError(f"Termux RUNPATH/RPATH still present in {full}:\n{d_out}")
    for line in d_out.splitlines():
        if "(NEEDED)" in line or "(SONAME)" in line:
            m = re.search(r"\[([^\]]+)\]", line)
            if m:
                val = m.group(1)
                if not re.match(r"^lib[^/]+\.so$", val):
                    raise RuntimeError(f"Versioned or invalid ELF NEEDED/SONAME {val!r} in {full}: {line}")
    v_out = subprocess.check_output(["readelf", "-V", full], text=True, stderr=subprocess.STDOUT)
    for line in v_out.splitlines():
        if re.search(r"(?:File:|Name:)\s+\S+\.so\.[0-9]", line):
            raise RuntimeError(f"Versioned ELF symbol-version ref/def in {full}: {line}")
print(f"Verified Android ELF cleanliness in {so_dir} ({len(files)} libs: {', '.join(files)})")
PYEOF
}

build_runner_so() {
    local LITE_RUNNER_FLAG="$1"
    local BUILD_ROOT="$2"
    mkdir -p "$BUILD_ROOT/obj_runner" "$BUILD_ROOT/apk_stage/lib/arm64-v8a"

    local C_SOURCES=(
        "$COMPAT_DIR/common/zc_vfs.c"
        "$COMPAT_DIR/common/zc_curv.c"
        "$COMPAT_DIR/native_runtime/zc_native_cpu.c"
        "$COMPAT_DIR/native_runtime/zc_elf_emit.c"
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
        clang --target=aarch64-linux-android26 \
            -std=c11 -O2 -fPIC -fno-strict-aliasing -Wall -Wextra \
            -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable \
            -DZUCOMPLELUXE_EDITION_LITE="$LITE_RUNNER_FLAG" \
            -I"$COMPAT_DIR/common" \
            -I"$COMPAT_DIR/native_runtime" \
            -I"$SCRIPT_DIR/jni" \
            -I"$PREFIX_DIR/include" \
            -c "$src_path" \
            -o "$BUILD_ROOT/obj_runner/$base_name.o"
    done

    local RT_BUILTINS
    RT_BUILTINS=$(clang --target=aarch64-linux-android26 -print-libgcc-file-name)
    local RUNNER_SO="$BUILD_ROOT/apk_stage/lib/arm64-v8a/libzumarunner.so"

    local WEBP_LINK=()
    if [ "$LITE_RUNNER_FLAG" -eq 0 ]; then
        WEBP_LINK=("$PREFIX_DIR/lib/libwebpdecoder.so")
    fi

    ld.lld -shared -soname libzumarunner.so --export-dynamic -z noexecstack --eh-frame-hdr --hash-style=gnu -s --no-undefined \
        -o "$RUNNER_SO" \
        "$PREFIX_DIR/lib/crtbegin_so.o" \
        "$BUILD_ROOT/obj_runner/"*.o \
        "$RT_BUILTINS" \
        "$PREFIX_DIR/lib/libunwind.a" \
        "${WEBP_LINK[@]}" \
        /system/lib64/libz.so \
        /system/lib64/libandroid.so \
        /system/lib64/liblog.so \
        /system/lib64/libEGL.so \
        /system/lib64/libGLESv2.so \
        /system/lib64/libaaudio.so \
        /system/lib64/libm.so \
        /system/lib64/libdl.so \
        /system/lib64/libc.so \
        "$PREFIX_DIR/lib/crtend_so.o"

    if [ "$LITE_RUNNER_FLAG" -eq 0 ]; then
        cp -L "$PREFIX_DIR/lib/libwebpdecoder.so" "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libwebpdecoder.so"
    fi
    local OPENMPT_DEPS=(
        libmpg123.so
        libogg.so
        libvorbis.so
        libvorbisfile.so
        libc++_shared.so
        libopenmpt.so
    )
    for lib in "${OPENMPT_DEPS[@]}"; do
        cp -L "$PREFIX_DIR/lib/$lib" "$BUILD_ROOT/apk_stage/lib/arm64-v8a/$lib"
    done
}

if [ ! -f "$KEYSTORE" ]; then
    mkdir -p "$(dirname "$KEYSTORE")"
    keytool -genkeypair -v -keystore "$KEYSTORE" \
        -storepass "$KEY_PASS" -alias "$KEY_ALIAS" -keypass "$KEY_PASS" \
        -keyalg RSA -keysize 2048 -validity 10000 \
        -dname "CN=Rizky Bayuu,OU=ZuCompleluxe,O=ZuCompleluxe,C=ID" >/dev/null 2>&1
fi

build_patcher_apk() {
    local EDITION="$1"
    local LITE_FLAG="$2"
    local PKG_NAME="$3"
    local APP_LABEL="$4"
    local SRC_ICO="$5"
    local EXPECTED_DIMS="$6"
    local APK_NAME="$7"

    local BUILD_ROOT="$BUILD_BASE/$EDITION"
    local OUT_APK="$BUILD_BASE/$APK_NAME"

    echo ""
    echo "=== [$EDITION] Building Patcher APK ($PKG_NAME, icon=$SRC_ICO) ==="
    rm -rf "$BUILD_ROOT"
    mkdir -p "$BUILD_ROOT/res_out" "$BUILD_ROOT/res_src/values" \
             "$BUILD_ROOT/res_src/drawable" \
             "$BUILD_ROOT/res_src/mipmap-anydpi-v26" \
             "$BUILD_ROOT/res_src/mipmap-xxxhdpi-v4" "$BUILD_ROOT/gen" \
             "$BUILD_ROOT/classes" "$BUILD_ROOT/dex" "$BUILD_ROOT/obj" \
             "$BUILD_ROOT/apk_stage/lib/arm64-v8a" \
             "$BUILD_ROOT/apk_stage/assets/fonts"

    local ICON_PNG="$BUILD_ROOT/res_src/mipmap-xxxhdpi-v4/ic_launcher.png"
    local FG_PNG="$BUILD_ROOT/res_src/mipmap-xxxhdpi-v4/ic_launcher_foreground.png"
    "$TOOLS_DIR/zc_ico_tool" --ico "$SRC_ICO" "$ICON_PNG" 0
    "$TOOLS_DIR/zc_ico_tool" --pad-adaptive "$ICON_PNG" "$FG_PNG"

    cp "$SCRIPT_DIR/patcher/res/drawable/ic_launcher_background.xml" \
       "$BUILD_ROOT/res_src/drawable/ic_launcher_background.xml"
    cp "$SCRIPT_DIR/patcher/res/mipmap-anydpi-v26/ic_launcher.xml" \
       "$BUILD_ROOT/res_src/mipmap-anydpi-v26/ic_launcher.xml"

    python3 - "$ICON_PNG" "$FG_PNG" "$EXPECTED_DIMS" "$EDITION" <<'PYEOF'
import struct, sys, zlib
p, fg, exp, ed = sys.argv[1:5]
with open(p, "rb") as f:
    b = f.read(24)
assert b[:8] == b"\x89PNG\r\n\x1a\n", f"{ed}: invalid PNG signature"
w, h = struct.unpack(">II", b[16:24])
actual = f"{w}x{h}"
assert actual == exp, f"{ed}: icon dimension mismatch: got {actual}, expected {exp}"
with open(fg, "rb") as f:
    fb = f.read()
fw, fh = struct.unpack(">II", fb[16:24])
assert fw >= w and fh >= h, f"{ed}: invalid padded foreground dims {fw}x{fh}"
print(f"Verified {ed} icons: legacy={actual}, adaptive_fg={fw}x{fh}")
PYEOF

    sed -e "s/package=\"com.rizkybayuu.zucompleluxe\"/package=\"$PKG_NAME\"/" \
        -e "s/android:taskAffinity=\"com.rizkybayuu.zucompleluxe.game\"/android:taskAffinity=\"${PKG_NAME}.game\"/" \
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

    local JAVA_FILES CLASS_FILES
    JAVA_FILES=$(find "$SCRIPT_DIR/patcher/java" "$SCRIPT_DIR/runner/java" "$BUILD_ROOT/gen" -name "*.java" ! -name "ApkBuilderSigner.java")
    javac --release 8 -Xlint:-options -cp "$ANDROID_JAR" -d "$BUILD_ROOT/classes" $JAVA_FILES
    CLASS_FILES=$(find "$BUILD_ROOT/classes" -name "*.class")
    d8 --min-api 26 --lib "$ANDROID_JAR" --output "$BUILD_ROOT/dex" $CLASS_FILES

    build_runner_so "$LITE_FLAG" "$BUILD_ROOT"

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
        clang --target=aarch64-linux-android26 \
            -std=c11 -O2 -fPIC -Wall -Wextra -Wno-unused-parameter -Wno-unused-function \
            -Wno-unused-variable -Wno-sign-compare -Wno-missing-field-initializers \
            -DZUCOMPLELUXE_EDITION_LITE="$LITE_FLAG" \
            -I"$COMPAT_DIR/common/win32_pe_compat" \
            -I"$COMPAT_DIR/common" \
            -I"$COMPAT_DIR/native_runtime" \
            -I"$REPO_ROOT/src/app" \
            -I"$SCRIPT_DIR/patcher/jni" \
            -I"$PREFIX_DIR/include" \
            -c "$src_path" \
            -o "$BUILD_ROOT/obj/$base_name.o"
    done

    cp -L "$PREFIX_DIR/lib/libjpeg.so.8" "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libjpeg.so"
    cp -L "$PREFIX_DIR/lib/libpng16.so"  "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libpng16.so"
    cp -L "$PREFIX_DIR/lib/libgif.so.7"  "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libgif.so"
    cp -L "$PREFIX_DIR/lib/libz.so.1"    "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libz1.so"
    sanitize_android_so \
        "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libjpeg.so" \
        "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libpng16.so" \
        "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libgif.so" \
        "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libz1.so"

    local RT_BUILTINS
    RT_BUILTINS=$(clang --target=aarch64-linux-android26 -print-libgcc-file-name)
    ld.lld -shared -soname libzupatcher.so -z noexecstack --eh-frame-hdr --hash-style=gnu -s --no-undefined \
        -o "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libzupatcher.so" \
        "$PREFIX_DIR/lib/crtbegin_so.o" \
        "$BUILD_ROOT/obj/"*.o \
        "$RT_BUILTINS" \
        "$PREFIX_DIR/lib/libunwind.a" \
        "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libjpeg.so" \
        "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libpng16.so" \
        "$BUILD_ROOT/apk_stage/lib/arm64-v8a/libgif.so" \
        /system/lib64/libz.so \
        /system/lib64/libandroid.so \
        /system/lib64/liblog.so \
        /system/lib64/libEGL.so \
        /system/lib64/libGLESv2.so \
        /system/lib64/libm.so \
        /system/lib64/libc.so \
        "$PREFIX_DIR/lib/crtend_so.o"

    verify_android_so_dir "$BUILD_ROOT/apk_stage/lib/arm64-v8a"
    rm -rf "$TOOLS_DIR/dlopen_stage_$EDITION"
    mkdir -p "$TOOLS_DIR/dlopen_stage_$EDITION"
    cp "$BUILD_ROOT/apk_stage/lib/arm64-v8a/"*.so "$TOOLS_DIR/dlopen_stage_$EDITION/"
    chmod 755 "$TOOLS_DIR/dlopen_stage_$EDITION/"*.so
    env -i LD_LIBRARY_PATH="$TOOLS_DIR/dlopen_stage_$EDITION" \
        "$TOOLS_DIR/dlopen_check" \
        "$TOOLS_DIR/dlopen_stage_$EDITION/libzupatcher.so"
    rm -rf "$TOOLS_DIR/dlopen_stage_$EDITION"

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

    echo "=== [$EDITION] Staging sidecar DLL modules (lite=$LITE_FLAG) ==="
    python3 - "/storage/emulated/0/Download/Zuma Deluxe - Experiment (patched).zip" \
              "$BUILD_ROOT/apk_stage/assets/modules" "$LITE_FLAG" <<'PYEOF'
import os, sys, zipfile

zip_path, dst_dir, lite_flag = sys.argv[1], sys.argv[2], int(sys.argv[3])
lite_dlls = {
    "zumadllchecker.dll",
    "zumacustommap.dll",
    "zumacplxcredit.dll",
    "zumatestingkit.dll",
    "zumadisplay.dll",
    "zumareshandler.dll",
    "zumapriority.dll",
    "zumablends.dll",
    "zumapathattr.dll",
    "zumaextraoption.dll",
    "zumacolorblind.dll",
    "zumaerrorreport.dll",
    "zumaextraskin.dll",
    "zumacustompath.dll",
    "zumacolorramp.dll",
    "zumaachievement.dll",
    "zumaextracurve.dll",
    "zumaextracolor.dll",
}
os.makedirs(dst_dir, exist_ok=True)
count = 0
with zipfile.ZipFile(zip_path, "r") as z:
    for name in sorted(z.namelist()):
        low = name.lower()
        if "/modules/" not in low or not low.endswith(".dll"):
            continue
        base = os.path.basename(name)
        if lite_flag and base.lower() not in lite_dlls:
            continue
        with open(os.path.join(dst_dir, base), "wb") as f:
            f.write(z.read(name))
        count += 1

expected = 17 if lite_flag else 21
assert count == expected, f"Expected {expected} modules for lite={lite_flag}, extracted {count}"
print(f"Staged {count} sidecar DLLs in assets/modules/")
PYEOF

    if [ "$LITE_FLAG" -eq 0 ]; then
        cp -r "$REPO_ROOT/assets/patch-only" "$BUILD_ROOT/apk_stage/assets/"
        cp -r "$REPO_ROOT/assets/full-game" "$BUILD_ROOT/apk_stage/assets/"
    else
        echo "=== [$EDITION] Filtering authentic Lite assets (excluding WebP & transitions/) ==="
        python3 - "$REPO_ROOT/assets" "$BUILD_ROOT/apk_stage/assets" "$BUILD_BASE/lite_fullgame_cache" <<'PYEOF'
import os, shutil, subprocess, sys

src_root, dst_root, cache_dir = sys.argv[1:4]

# 1. patch-only: keep exact Lite subset matching res/zucompleluxe_lite.rc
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

# 2. full-game: mirror builder/zc_fullgame_gen.c lite (skip transitions/ and convert .webp frame 0 -> .png if no .png sibling)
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
                rc = subprocess.call(["ffmpeg", "-y", "-loglevel", "error", "-i", full, "-vframes", "1", cached_png])
                if rc != 0 or not os.path.isfile(cached_png):
                    raise RuntimeError(f"Failed to convert WebP frame 0 to PNG: {rel}")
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

    echo ""
    echo "=== [PACKAGE] Creating $ZIP_NAME (ZIP_DEFLATED) ==="
    python3 - "$APK_PATH" "$APK_NAME" "$REPO_ROOT" "$ZIP_PATH" <<'PYEOF'
import os, sys, zipfile

apk_path, apk_name, repo_root, out_zip = sys.argv[1:5]
docs = ["README.md", "CHANGELOG.md", "LICENSE.md"]
assert os.path.isfile(apk_path), f"Missing APK to package: {apk_path}"
for doc in docs:
    dp = os.path.join(repo_root, doc)
    assert os.path.isfile(dp), f"Missing required release doc: {dp}"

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
    rm -f "$BUILD_BASE/ZuCompleluxe-v0.8-arm64.apk"
    build_patcher_apk "full" 0 "com.rizkybayuu.zucompleluxe" "ZuCompleluxe" \
        "$REPO_ROOT/res/app.ico" "128x128" "ZuCompleluxe.apk"
    if [ "$DO_ZIP" -eq 1 ]; then
        package_release_zip "ZuCompleluxe.apk" "ZuCompleluxe-${APP_VERSION}-android.zip"
    fi
fi

if [ "$DO_LITE" -eq 1 ]; then
    rm -f "$BUILD_BASE/ZuCompleluxe-lite-v0.8-arm64.apk"
    build_patcher_apk "lite" 1 "com.rizkybayuu.zucompleluxe.lite" "ZuCompleluxe Lite" \
        "$REPO_ROOT/res/app_lite.ico" "256x256" "ZuCompleluxe-lite.apk"
    if [ "$DO_ZIP" -eq 1 ]; then
        package_release_zip "ZuCompleluxe-lite.apk" "ZuCompleluxe-lite-${APP_VERSION}-android.zip"
    fi
fi

if [ "$DO_FULL" -eq 1 ] && [ "$DO_LITE" -eq 1 ] && [ "$DO_ZIP" -eq 1 ]; then
    echo ""
    echo "=== [ASSERT] Verifying Full vs Lite APKs, Icons, and Release ZIPs ==="
    python3 - "$BUILD_BASE/ZuCompleluxe.apk" \
              "$BUILD_BASE/ZuCompleluxe-lite.apk" \
              "$BUILD_BASE/ZuCompleluxe-${APP_VERSION}-android.zip" \
              "$BUILD_BASE/ZuCompleluxe-lite-${APP_VERSION}-android.zip" <<'PYEOF'
import hashlib, os, struct, sys, zipfile, zlib
full_apk, lite_apk, full_zip, lite_zip = sys.argv[1:5]

def check_transparent_corners(png_data, label):
    w, h = struct.unpack(">II", png_data[16:24])
    pos = 8
    idat = bytearray()
    while pos + 12 <= len(png_data):
        clen = struct.unpack(">I", png_data[pos:pos+4])[0]
        tag = png_data[pos+4:pos+8]
        if tag == b"IDAT":
            idat.extend(png_data[pos+8:pos+8+clen])
        elif tag == b"IEND":
            break
        pos += 12 + clen
    raw = zlib.decompress(bytes(idat))
    stride = 1 + w * 4
    corners = [
        raw[1 + 3],
        raw[1 + (w - 1) * 4 + 3],
        raw[(h - 1) * stride + 1 + 3],
        raw[(h - 1) * stride + 1 + (w - 1) * 4 + 3],
    ]
    assert all(a == 0 for a in corners), f"{label}: corners not transparent: {corners}"
    return w, h

def inspect_apk_icons(apk_path, label):
    with zipfile.ZipFile(apk_path, "r") as z:
        names = set(z.namelist())
        assert "res/mipmap-anydpi-v26/ic_launcher.xml" in names, f"{label}: missing adaptive icon xml"
        assert "res/drawable/ic_launcher_background.xml" in names, f"{label}: missing transparent background drawable"
        assert "res/mipmap-xxxhdpi-v4/ic_launcher_foreground.png" in names, f"{label}: missing adaptive foreground png"
        ic_data = z.read("res/mipmap-xxxhdpi-v4/ic_launcher.png")
        fg_data = z.read("res/mipmap-xxxhdpi-v4/ic_launcher_foreground.png")
        w, h = check_transparent_corners(ic_data, f"{label}/ic_launcher")
        fw, fh = check_transparent_corners(fg_data, f"{label}/ic_launcher_foreground")
        hsh = hashlib.sha256(ic_data).hexdigest()
        print(f"  {label}: ic={w}x{h} fg={fw}x{fh} corners_alpha=0 sha256={hsh}")
        return (w, h, fw, fh, hsh)

fw, fh, ffgw, ffgh, fhash = inspect_apk_icons(full_apk, "Full")
lw, lh, lfgw, lfgh, lhash = inspect_apk_icons(lite_apk, "Lite")
assert (fw, fh) == (128, 128), f"Full dims expected 128x128, got {fw}x{fh}"
assert (lw, lh) == (256, 256), f"Lite dims expected 256x256, got {lw}x{lh}"
assert ffgw == 192 and lfgw == 384, f"Unexpected adaptive padding sizes: {ffgw}, {lfgw}"
assert fhash != lhash, "FATAL: Full and Lite icons must NOT match!"
print("PASS: Full (128x128 -> 192x192 fg) and Lite (256x256 -> 384x384 fg) transparent adaptive icons verified distinct.")

with zipfile.ZipFile(full_apk, "r") as zf:
    full_names = zf.namelist()
with zipfile.ZipFile(lite_apk, "r") as zl:
    lite_names = zl.namelist()

lite_webp = [n for n in lite_names if n.lower().endswith(".webp")]
lite_trans = [n for n in lite_names if "/transitions/" in n.lower()]
lite_extra_balls = [n for n in lite_names if "/baball" in n.lower()]
lite_ov_tr = [n for n in lite_names if n.endswith("properties/overlay.xml") or n.endswith("properties/transitions.xml")]
full_mods = sorted([n for n in full_names if n.startswith("assets/modules/") and n.lower().endswith(".dll")])
lite_mods = sorted([n for n in lite_names if n.startswith("assets/modules/") and n.lower().endswith(".dll")])
full_only_dlls = {
    "assets/modules/zumawebploader.dll",
    "assets/modules/zumawebpplayer.dll",
    "assets/modules/zumaoverlay.dll",
    "assets/modules/zumatransition.dll",
}
assert len(full_mods) == 17, f"Full must have 17 modules, found {len(full_mods)}"
assert len(lite_mods) == 13, f"Lite must have 13 modules, found {len(lite_mods)}"
assert not any(m.lower() in full_only_dlls for m in lite_mods), f"Lite must not include WebP/overlay/transition DLLs: {lite_mods}"
assert not lite_webp, f"Lite must have 0 .webp files, found {lite_webp[:5]}"
assert not lite_trans, f"Lite must have 0 transitions/, found {lite_trans[:5]}"
assert len(lite_extra_balls) == 6, f"Lite must include 6 extra baBall*.gif spheres, found {lite_extra_balls}"
assert not lite_ov_tr, f"Lite must omit overlay.xml/transitions.xml, found {lite_ov_tr}"
full_webp = [n for n in full_names if n.lower().endswith(".webp")]
assert len(full_webp) > 0, "Full must include .webp full-game assets"
print(f"PASS: Full ({len(full_mods)} DLLs) & Lite ({len(lite_mods)} DLLs, {len(lite_extra_balls)} extra balls, 0 WebP/transitions/overlay) verified ({len(lite_names)} vs {len(full_names)} zip entries).")

for zpath, expected_apk in ((full_zip, "ZuCompleluxe.apk"), (lite_zip, "ZuCompleluxe-lite.apk")):
    with zipfile.ZipFile(zpath, "r") as zp:
        infos = zp.infolist()
        znames = [i.filename for i in infos]
        expected_entries = [expected_apk, "README.md", "CHANGELOG.md", "LICENSE.md"]
        assert sorted(znames) == sorted(expected_entries), f"{zpath}: unexpected entries {znames}"
        assert all(i.compress_type == zipfile.ZIP_DEFLATED for i in infos), f"{zpath}: must use ZIP_DEFLATED"
    print(f"PASS: {os.path.basename(zpath)} contains exact root entries {expected_entries} (ZIP_DEFLATED).")
PYEOF
fi
