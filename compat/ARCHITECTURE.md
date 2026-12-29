# ZuCompleluxe Cross-Platform Compatibility Layer (`compat/`)

`compat/` isolates all non-Windows compatibility targets (**Android**, **Linux**, **macOS**, **iOS**) from the Windows native codebase (`src/`, `CMakeLists.txt`, `build_*.bat`, `res/`).

## Core Principle: Real `Zuma.exe` PE32 Execution (No Clean-Room Rewrite, Zero Hardcoded Addresses)

`ZuCompleluxe` never reimplements Zuma gameplay from scratch and never embeds static retail machine code or hardcoded *Zuma Deluxe* virtual addresses. Across non-Windows targets, it mirrors the Windows patching workflow:

1. **Unified Single-APK Android App (`ZuCompleluxe.apk` / `ZuCompleluxe-lite.apk`, Android 8.0–16+, `API 26+`, `16 KB` page-aligned)**:
   - Combines the `nicbarker/clay` OpenGL ES 2.0 Patcher and the integrated native Runner inside a single Multi-ABI (`arm64-v8a` + `x86_64`) v2/v3-signed APK (`0` nested APKs, `0 REQUEST_INSTALL_PACKAGES`).
   - Lets the user choose their legal *Zuma Deluxe* folder and select **Full-Game** (`1200x675`) or **Patch-Only** (modifies `Zuma.exe` in place + deploys `modules/*.dll` sidecars: **`21` in Full**, **`17` in Lite** with WebP/overlay/transition omitted when `ZUCOMPLELUXE_EDITION_LITE=1`).
   - Uses `zc_android_pe_patcher` + `zc_android_image_scaler` for dynamic UPX unpacking, PE stage injection, high-resolution asset synthesis, and non-destructive `bak/` backup & restore — **with zero PopCap assets or retail machine code bundled inside**.

2. **Cross-Platform Support Boundaries (Minimum / Maximum OS)**:
   - **Windows**: `XP SP3` (`NT 5.1`, PE Subsystem `5.1`, `-static`, pre-SSE2 fallback) -> `Windows 11` (`x64` WoW64 / `ARM64` Prism).
   - **Linux**: `x86_64 glibc >= 2.31` (CI Ubuntu 24.04 `glibc 2.39`, OpenGL 2.1 / GLES 2.0) -> latest rolling/LTS distros (Void `glibc 2.41`, SteamOS, etc.).
   - **Android**: `Android 8.0 Oreo` (`API 26`, `arm64-v8a` + `x86_64`) -> `Android 16+` (`targetSdk 34`, `16 KB` ELF page-aligned).
   - **macOS**: Intel `x86_64` `10.9 Mavericks` (live-verified `10.14.6` & `14.8.9`) / Apple Silicon `arm64` `11.0 Big Sur` -> `macOS 15 Sequoia / 26 Tahoe` (Cocoa/SDL2/OpenGL 2.1 + `.zcaot` `MAP_JIT`).
   - **iOS / iPadOS**: `13.0` (`arm64`) -> `18 / 26` latest (UIKit/GLES 2.0/CoreAudio `AudioQueue`, stock Zero-JIT W^X interpreter + optional `CS_DEBUGGED` `.zcaot`).

3. **Native Runtime (`compat/native_runtime/`)**:
   - Maps the user's patched `Zuma.exe` and `modules/*.dll` sidecars directly into a flat 2 GB guest arena via `zc_vfs` + `zc_pe_loader_native`, applying base relocations and resolving IAT/export thunks.
   - **Dynamic Unique-Attribute Symbol Resolution (`zc_guest_resolver.{h,c}`)**: Scans loaded vanilla executable sections (skipping `.z*` injected caves), VTables (`DDImage`, `MemoryImage`, `ImageLib::Image`), PE Import Directory (`KERNEL32.DLL!CreateFileA`), and `.zdata` `ZEP_EngineConfig` using unique structural byte signatures so hooks adapt dynamically to any retail/publisher *Zuma Deluxe* binary.
   - **Patch-Time AOT ELF64 Translation + Interpreter Fallback (`zc_aot_compiler.{h,c}`, `zc_arm64_emit.{h,c}`, `zc_x86_64_emit.{h,c}`, `zc_x86_patch_exec.{h,c}`)**: Statically compiles `Zuma.exe` into a W^X ELF64 shared library (`libzuma_aot.so`, `0 runtime JIT / 0 RWX`) alongside `modules/*.dll` and falls back seamlessly to the full x86-32/x87/SSE2 interpreter for self-modifying code caves and dynamic sidecars with byte-granular dirty-page cache invalidation.
   - **Native Acceleration & Win32/Media Bridges (`zc_win32_native.{h,c}`, `zc_native_blitter_inject.c`, `zc_native_webp_inject.c`)**: Bridges Win32 APIs, `ddraw.dll` software surfaces (preserving `ZuCompleluxe`'s `mIs3D=0` Affinity 33-blend-mode pipeline), OpenGL ES 2.0 presentation, `libwebp` / `libjpeg` / `libpng16`, and `libopenmpt` + AAudio audio natively to Android.

## Directory Boundaries

- `compat/common/`: Host-agnostic helpers (`zc_platform.h`, `zc_edition_caps.h`, `zc_vfs.{h,c}`, `zc_curv.{h,c}`, `zc_ico_extract.{h,c}`, `zc_android_pe_patcher.{h,c}`, `zc_android_image_scaler.{h,c}`).
- `compat/native_runtime/`: Dynamic ARM64 basic-block JIT (`zc_arm64_jit.{h,c}`), unique-attribute resolver (`zc_guest_resolver.{h,c}`), flat PE32 loader (`zc_pe_loader_native.{h,c}`), Win32/DirectDraw/BASS/GDI shim (`zc_win32_native.{h,c}`), x86-32/x87/SSE2 fallback interpreter (`zc_x86_patch_exec.{h,c}`), native blitter/WebP acceleration, and runner orchestrator (`zc_native_runner.{h,c}`).
- `compat/pe_runtime/`: Reference desktop PE loader and Win32 runtime shim components.
- `compat/android/`: Android 2-APK patcher UI, on-device APK builder/signer, OpenMPT+AAudio JNI, and `build_android.sh` pipeline.
- `compat/linux/`: Linux native build configuration (`CMakeLists.txt`).
- `compat/macos/`: Native macOS Cocoa/SDL2/OpenGL 2.1 shell (`CMakeLists.txt`, `build_macos.sh`, `zc_macos_bridge.m`, `zc_macos_app_builder.c`, `zc_macos_updater.c`).
- `compat/ios/`: Unified iOS/iPadOS UIKit/GLES2/CoreAudio shell (`CMakeLists.txt`, `build_ios.sh`, `zc_ios_glview.m`, `zc_ios_audio.c`, Zero-JIT + optional `CS_DEBUGGED` `.zcaot`).

## Legal & License Boundary

All code in `compat/` is licensed under **GPLv3 with Section 7 Non-Commercial Runtime Interoperability Exception** (`LICENSE.md`). No PopCap binaries, retail executables, assets, or decompiled proprietary dumps are tracked in `compat/`.
