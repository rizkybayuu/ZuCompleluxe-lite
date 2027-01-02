# Toolchain Setup and Sidecar DLL Build Guide

## 1. Compilers & Pure-C99 Build Pipeline

All sidecar DLLs and standalone patcher binaries are built strictly in **pure C99** using **CMake >= 3.20** and **MinGW32 GCC** (`i686-w64-mingw32-gcc` or `tools\w64devkit\bin\gcc.exe`):

- **Standard Windows sidecar flags**:
  ```bash
  i686-w64-mingw32-gcc -m32 -O2 -march=i686 -mno-sse -mno-sse2 -mstackrealign -s -shared -static -Wl,--image-base,<BASE> -o <output>.dll <sources>
  ```
  - Produces a valid PE32 DLL (`Machine: 0x14c` / i386, `PE Subsystem 5.1` Windows XP SP3 compatible).
  - `-static` / `-static-libgcc` eliminates external `libgcc_s` runtime dependencies.
  - Conflict-free per-DLL `--image-base` addresses are enforced directly in `CMakeLists.txt` (eliminating AOT relocation penalties on Linux/Android/macOS).
- **Windows standalone patcher builders**:
  - `ZuCompleluxe` (Full, **24** DLLs): `build_app_full.bat` or `cmake -S . -B build -G "MinGW Makefiles"`
  - `ZuCompleluxe-lite` (Lite, **20** active DLLs, zero `libwebp`): `build_app_lite.bat` or `cmake -S . -B build -G "MinGW Makefiles"`
  - `ZuLuxer` (**18** DLLs, Luxor `data.mjz` synthesizer): `build_app_full.bat` or `cmake -B build_win32 -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw32.cmake -DCMAKE_BUILD_TYPE=Release`
- **Bundled 32-bit `libwebp` SDK (Full Edition only)**:
  - `builder/libwebp/include/webp/` and `builder/libwebp/lib/` (`libwebpdemux.a`, `libwebpdecoder.a`) are bundled for `zumawebploader.dll` and `zumawebpplayer.dll` (which replaced the legacy `zumawebpbg` / `zumawebpsprite` split).
  - `ZuCompleluxe-lite` and `ZuLuxer` omit `libwebp` completely.
- **Pure-C PE & Asset Patching**:
  - Legacy Python scripts (`builder/patch_*.py`), `builder/bootstrap.bat`, and Keystone Assembler are retired. All dynamic PE section injection, UPX unpacking, AOB resolution, and asset generation live in pure C99 inside `src/app/` (`zc_pe_upx.c`, `zc_x86.c`, `zc_site_resolver.c`, `zc_pe_stages.c`, `zc_pe_stages_ext.c`, `zc_asset_patcher.c`, `zc_image_scaler.c`, plus `zl_luxor_synth.c` in `ZuLuxer`).

## 2. Sidecar DLL Inventory

See [`sidecar_dll_overview.md`](sidecar_dll_overview.md) for the authoritative per-repo module table, `ImageBase` assignments, PE section mappings, and key exports (`24` in `ZuCompleluxe` Full, `20` active in `ZuCompleluxe-lite`, `18` in `ZuLuxer`).

## 3. Calling Conventions & Hook Chaining

- All sidecar DLL exports use `__declspec(dllexport)` with default `__cdecl` convention.
- Hooks intercepting `__thiscall` engine methods receive `this` in `ecx` and must preserve `ecx`/`edx` across any `__cdecl` sidecar call (see [`credits_system.md`](credits_system.md)).
- Shared dynamic AOB helpers live in `src/zuma_hook_util.h` (`zhu_find_pattern_on_disk()` enables safe trampoline chaining when multiple DLLs hook adjacent functions).

## 4. Non-Windows Cross-Platform Toolchains

- **Linux (`x86_64` AppImage)**: `bash compat/linux/build_linux.sh` (CMake + SDL2 + OpenGL 2.1/GLES 2.0 + FreeType2 + `libopenmpt` + `squashfs-tools`).
- **Android (`arm64-v8a` + `x86_64` Unified APK)**: `bash compat/android/build_android_pc.sh` (Android NDK `r27c+`, SDK Build-Tools `35.0.1`, `16 KB` page-aligned).
- **macOS (`arm64` / `x86_64` / Universal `.app`)**: `bash compat/macos/build_macos.sh` (Xcode CLT + Homebrew deps, `MACOSX_DEPLOYMENT_TARGET=10.9` for Intel).
- **iOS & iPadOS (`arm64` `.ipa`)**: `bash compat/ios/build_ios.sh` (Xcode iOS SDK, `MinimumOSVersion 13.0`).
