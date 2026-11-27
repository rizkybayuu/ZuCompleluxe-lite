# ZuCompleluxe Native Linux `x86_64` Compatibility — Technical Blueprint & VoidHostX64 Handoff

**Authoring Session:** Windows Host + WSL 2 Ubuntu (`x86_64`) verification  
**Target Handoff Machine:** `VoidHostX64` — **Void Linux `x86_64` (`glibc`)**  
**ZuCompleluxe Version:** `v0.8` (Full Edition + Lite Edition)  
**Zero Wine / Zero Box64 / Zero Runtime JIT (`0 RWX`)**

---

## 1. Executive Summary & Architecture

ZuCompleluxe `v0.8` brings retail 32-bit x86 *Zuma Deluxe* (`Zuma.exe`) and its full sidecar ecosystem (`17` DLLs in Full Edition, `13` DLLs in Lite Edition: core + `zumaextracolor.dll` + `zumaextrapath.dll`, omitting WebP/overlay/transition modules) natively to **Linux `x86_64`** without Wine, Box64, QEMU user-mode, or any precompiled retail binaries.

Instead of dynamic CPU emulation or runtime RWX JIT pages, Linux shares the exact same core **Static AOT Binary Translation + Compatibility Shim** engine built for Android `x86_64` (`compat/native_runtime/` + `compat/common/`), paired with a thin native Linux SDL2 desktop host (`compat/linux/`):

```
+-------------------------------------------------------------------------+
|              Native Linux x86_64 Desktop Host (.AppImage)               |
|  - Patcher GUI & Checker Dialog    : nicbarker/clay (SDL2 + GLES2 + FT2)|
|  - Game Window / Scaling / F11     : SDL2 (ABGR8888, aspect letterbox)  |
|  - Custom 32-bit ARGB Game Cursors : SDL_CreateColorCursor (ARGB8888)   |
|  - BGM (.mo3) + 256-Voice SFX      : libopenmpt.so.0 (dlopen) + SDL2    |
|  - Browser URLs (ShellExecuteA/W)  : xdg-open                           |
+------------------------------------+------------------------------------+
                                     |
+------------------------------------v------------------------------------+
|              Shared Compatibility & Static AOT Runtime                  |
|  - Patch-Time AOT ELF64 Compiler   : zc_aot_compiler + zc_x86_64_emit   |
|    -> Emits W^X libzuma_aot.so (EM_X86_64, 0 runtime JIT / 0 RWX)       |
|  - Flat 2 GB Guest Arena & PE/DLL  : zc_native_cpu + zc_pe_loader_native|
|  - Win32/MSVCRT/DDraw/DSound/BASS  : zc_win32_native (ABGR8888 output)  |
|  - Unique Signature Symbol Resolver: zc_guest_resolver (30/30 auto)     |
|  - Case-Insensitive POSIX VFS      : zc_vfs + zc_curv                   |
|  - Native WebP / Blit Accelerators : zc_native_{webp,blitter}_inject    |
+------------------------------------+------------------------------------+
                                     |
+------------------------------------v------------------------------------+
|            User's Patched Retail Zuma Deluxe Directory                  |
|  - Zuma.exe (x86-32 dynamically patched + bak/Zuma.exe immutable)       |
|  - modules/*.dll (17 Full / 13 Lite) + libzuma_aot.so (ELF64 cache)     |
|  - imagescustomres/, properties/zucomplexconf.ini, <App Name>.AppImage   |
+-------------------------------------------------------------------------+
```

---

## 2. File Inventory

### Linux Host Layer & Packaging (`compat/linux/`)
| File | Purpose |
| :--- | :--- |
| [CMakeLists.txt](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/CMakeLists.txt) | CMake C11 build (`-O2 -fno-strict-aliasing`) defining `zucompleluxe-gui`, `zucompleluxe-patcher`, and `zucompleluxe-runner` (`SDL2`, `glesv2`, `freetype2`) with `-DZUCOMPLELUXE_EDITION_LITE=0/1`. |
| [build_linux.sh](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/build_linux.sh), [setup_void_local_deps.sh](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/setup_void_local_deps.sh) | Builds `--full`, `--lite`, or `--all` (auto-falling back to `/tmp/zc_linux_build` when repo sits on NTFS/noexec and staging Void headers if missing), bundles `AppRun`, `mksquashfs` + runtime + libs, and copies executable `ZuCompleluxe.AppImage` & `ZuCompleluxe-lite.AppImage` (alongside versioned `-v0.8-linux-x86_64.tar.gz` archives) to `compat/linux/build/` and `~/ZuCompleluxe-Linux/`. |
| [zuma_linux_gui.c](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/zuma_linux_gui.c) | `zucompleluxe-gui`: SDL2 + GLES2/GL2.1 desktop host (`780x756` stacked `<1040px` / side-by-side `>=1040px`, title `"ZuCompleluxe"` / `"ZuCompleluxe Lite"`) running the shared `nicbarker/clay` UI (`zc_patcher_clay_app.c` + `zc_clay_gles.c`), native icon window, default launch-dir fallback, `kdialog`/`zenity`/inline text edit, Windows-exact menu bar & submenus, threaded Patch + ELF64 AOT + standalone `<App Name>.AppImage` packaging + `.desktop` creation + Restore + live Launch/Quit Game tracking + on-demand Auto-Root (`pkexec`/`kdesu`). |
| [zuma_linux_checker_ui.h](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/zuma_linux_checker_ui.h), [zuma_linux_checker_ui.c](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/zuma_linux_checker_ui.c) | Pre-launch Module & Dependency Checker (`zc_linux_show_dll_checker`) matching Windows `zumadllchecker.dll` (`656x616`, non-resizable, Zuma window icon, `"ZuCompleluxe v0.8 - Module & Dependency Checker"`): reads PE `VS_FIXEDFILEINFO` + `properties/zucomplexconf.ini`, renders `Developer: Rizky Bayuu` + clickable GitHub/GitLab vector icons, interactive `[Sidecars]` toggles, `Quit` / `Run Game`. |
| [zc_font_atlas_ft.h](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/zc_font_atlas_ft.h), [zc_font_atlas_ft.c](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/zc_font_atlas_ft.c) | FreeType2 5-strike 1:1 pixel-hinted `1024x1024` RGBA atlas (`AtkinsonHyperlegible-{Regular 14px,Bold 13px,TitleBold 19px}`, `JetBrainsMono-{Regular 13px,Bold 13px}`). |
| [zc_audio_sdl2.c](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/zc_audio_sdl2.c) | Implements `compat/android/jni/zc_audio_openmpt.h` for Linux: runtime `dlopen("libopenmpt.so.0")` for 8-slot `.mo3` tracker playback + 256-voice interpolated stereo DirectSound SFX mixer outputting float32 audio through SDL2 Audio (PipeWire / PulseAudio / ALSA). |
| [zc_zuma_appimage_builder.h](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/zc_zuma_appimage_builder.h), [zc_zuma_appimage_builder.c](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/zc_zuma_appimage_builder.c) | Packages a completely standalone native `<App Name>.AppImage` (default `"Zuma Deluxe.AppImage"`) inside `<game_dir>`, bundling `zucompleluxe-runner`, libs, fonts, `libzuma_aot.so`, `game_dir.cfg`, and `zuma.png`, mirroring into `~/.local/share/ZuCompleluxe/apps/` on `noexec`/NTFS mounts and cleaning stale renamed `.AppImage`s on rename/restore. |
| [zuma_linux_runner.c](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/zuma_linux_runner.c) | `zucompleluxe-runner`: resolves bundled `game_dir.cfg` / `APPIMAGE` parent dir when run standalone, shows `zc_linux_show_dll_checker` interactively (skippable via `--skip-checker` or `zumadllchecker.dll=0`), loads `libzuma_aot.so` (`EM_X86_64`) with `~/.cache/ZuCompleluxe/aot/` `noexec` fallback, boots patched `Zuma.exe` + sidecars, presents RGBA framebuffers via `SDL_PIXELFORMAT_ABGR8888`, handles aspect-preserved resize & `F11`/`Alt+Enter` fullscreen, syncs custom ARGB cursors, and supports `--headless-frames N --dump-ppm`. |
| [zuma_linux_patcher.c](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/zuma_linux_patcher.c) | `zucompleluxe-patcher`: CLI with `info`, `patch` (`--full-game` / `--patch-only`, `--res`, `--official-spheres`, `--comp-mask`, `--name`, `--assets-dir`, `--install-desktop`, `--skip-aot`), `aot`, and `restore`. Resolves `$ZC_APPDIR` assets, builds standalone `<App Name>.AppImage`, and installs `~/.local/share/applications/zucompleluxe-*.desktop`. |
| [README.md](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/linux/README.md) | Quickstart build, GUI, `.AppImage`, and CLI reference for Linux users. |

### Shared Portability Updates (Windows / Android / Linux)
- [zc_brand_icons.h](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/common/zc_brand_icons.h): Header-only 4x4 SSAA vector rasterizer rendering compact clickable **GitHub** and **GitLab** icons beside `Developer: Rizky Bayuu` across Windows GDI (`src/zumadllchecker.dll.c`, `src/app/zc_update.c`), Android (`ZumaRunnerActivity.java` `Canvas`/`Path` + `zc_patcher_clay_app.c` / `zc_clay_gles.c`), and Linux (`zuma_linux_checker_ui.c`, `zucompleluxe-gui`).
- [zc_vfs.c](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/common/zc_vfs.c): Guards `"FOUND (libopenmpt + SDL2 Audio ready)"` under `#ifndef __ANDROID__` while keeping Android's `"AAudio ready"` intact.
- [zc_edition_caps.h](file:///D:/Files/Project/Reverse%20Engineer/ZuCompleluxe/compat/common/zc_edition_caps.h): Reports `"ZuCompleluxe {Full,Lite} v0.8 (Linux Native)"` on non-Android builds.

---

## 3. VoidHostX64 Environment Audit & Prerequisites

Direct filesystem audit of `VoidHostX64` (`W:\` from Windows) confirmed:
- **OS:** Void Linux `x86_64` (`NAME="Void"`, **glibc** `libc.so.6` — *NOT musl*).
- **Already Installed on `VoidHostX64`:**
  - Compilers/build: `/usr/bin/gcc`, `/usr/bin/cmake`, `/usr/bin/pkg-config`
  - Shared runtime libraries: `libSDL2-2.0.so.0`, `libopenmpt.so.0`, `libwebp.so.7`, `libjpeg.so.8`, `libpng16.so.16`, `libgif.so.7`, `libGL.so.1`, `libGLESv2.so.2`, `libfreetype`
  - Development headers (`-devel`): `webp/`, `jpeglib.h`, `png.h`, `zlib.h`, `GL/`, `GLES2/`
- **Missing / Required Packages on `VoidHostX64` (`SDL2/SDL.h`, `gif_lib.h`, FreeType2 headers, AppImage packaging):**
  Run on VoidHostX64 before building:
  ```bash
  sudo xbps-install -S SDL2-devel giflib-devel freetype-devel MesaLib-devel squashfs-tools
  ```
- **Complete One-Line Dependency List (Fresh Void Linux `glibc` Box):**
  ```bash
  sudo xbps-install -S gcc cmake pkg-config SDL2-devel freetype-devel MesaLib-devel libwebp-devel libjpeg-turbo-devel libpng-devel giflib-devel zlib-devel libopenmpt squashfs-tools
  ```

> [!IMPORTANT]
> **glibc Version Compatibility Warning (WSL 2 Ubuntu vs VoidHostX64):**  
> WSL 2 Ubuntu (`26.04` / `glibc 2.43`) links host binaries against newer GLIBC symbol versions than Void Linux rolling `glibc`. **Never copy prebuilt ELF binaries or `.AppImage` files built under WSL 2 `compat/linux/build/` to run directly on VoidHostX64.** Once booted into VoidHostX64, always rebuild cleanly on Void itself with `bash compat/linux/build_linux.sh --all --appimage`.

---

## 4. Build, Patch, Run & Restore Commands (On VoidHostX64)

### A. Build Both Editions (`Full` + `Lite`) + Clickable `.AppImage` Packages
*(Requires `bin/modules/*.dll` to already exist in the repo, which are prebuilt.)*
```bash
cd "/path/to/ZuCompleluxe"   # e.g., mounted repo path on VoidHostX64
bash compat/linux/build_linux.sh --all --appimage
```
Outputs:
- `compat/linux/build/ZuCompleluxe.AppImage` (clickable Desktop GUI + CLI + Runner)
- `compat/linux/build/ZuCompleluxe-lite.AppImage` (clickable Desktop GUI + CLI + Runner)
- `compat/linux/build/dist_full/{zucompleluxe-gui,zucompleluxe-patcher,zucompleluxe-runner,assets/,fonts/}`
- `compat/linux/build/dist_lite/{zucompleluxe-gui,zucompleluxe-patcher,zucompleluxe-runner,assets/,fonts/}`

### B. Double-Click GUI, or Inspect / Patch / Launch / Restore via CLI
*(Always test on a **copy** of vanilla retail Zuma Deluxe first, never an unbacked production folder.)*
```bash
APP="./compat/linux/build/ZuCompleluxe.AppImage"
ZUMA_DIR="/tmp/ZumaTestLinux"   # or ~/Games/ZumaDeluxe

# 0. Open the nicbarker/clay Desktop Patcher GUI (matches Windows):
"$APP"

# 1. Inspect vanilla/patched state
"$APP" info "$ZUMA_DIR"

# 2. Patch Full-Game HD (1200x675) + compile libzuma_aot.so + standalone Zuma Deluxe.AppImage
"$APP" patch "$ZUMA_DIR" --full-game --res 1200x675 --install-desktop
# Or customize the output AppImage name:
"$APP" patch "$ZUMA_DIR" --full-game --res 1200x675 --name "Zuma Custom HD"

# 3. Launch standalone game directly (opens 656x616 Pre-Launch Checker, F11/Alt+Enter fullscreen)
"$ZUMA_DIR/Zuma Deluxe.AppImage"
# Or skip checker directly:
"$ZUMA_DIR/Zuma Deluxe.AppImage" --skip-checker

# 4. Headless frame/boot verification (works even over SSH/no X11; checker skipped)
"$ZUMA_DIR/Zuma Deluxe.AppImage" --headless-frames 10 --timeout 120 --dump-ppm /tmp/zuma_frame.ppm

# 5. Clean restore back to byte-for-byte original retail state
"$APP" restore "$ZUMA_DIR"
```

For **Lite Edition (`640x480` or custom `--res WxH`)**:
```bash
APP_LITE="./compat/linux/build/ZuCompleluxe-lite.AppImage"
"$APP_LITE" patch "$ZUMA_DIR" --patch-only --res 640x480
"$ZUMA_DIR/Zuma Deluxe.AppImage"
"$APP_LITE" restore "$ZUMA_DIR"
```

---

## 5. Verification Results (`VoidHostX64` Void Linux `x86_64` `glibc 2.41` + Live X11)

Verified natively on `VoidHostX64` (`DISPLAY=:0`) against clean isolated copies of retail *Zuma Deluxe* (`/tmp/ZumaTestLinux`, vanilla `Zuma.exe` SHA-256 `ec3aaf01a887b8f6093aef7ff7c20d8612f86ebecaabbc35ac18b0d1977eb00d`):

| Check | Result | Measured Metrics |
| :--- | :--- | :--- |
| **Native Void Build (`--all --appimage`)** | **PASS** | Compiled `zucompleluxe-gui`, `zucompleluxe-patcher`, `zucompleluxe-runner` + built `ZuCompleluxe.AppImage` & `ZuCompleluxe-lite.AppImage`, runnable directly via FUSE without `--appimage-extract-and-run` |
| **Full (`1200x675`) Patch + Standalone `.AppImage`** | **PASS** | Patched PE checksum `0x00154F04`, `17` DLLs, `42` patch-only + `177` full-game + `108` `imagescustomres/` assets, strict PE verifier 100% pass, built standalone `Zuma Deluxe.AppImage` (`~7.4M`) |
| **Full AOT ELF64 Compilation** | **PASS** | `libzuma_aot.so`: `76,305` blocks, `397,469` insns, `10,609 KB` ELF in **`54-56 ms`** (`0 runtime JIT / 0 RWX`) |
| **Standalone `Zuma Deluxe.AppImage` Run (10 frames)** | **PASS** | `elapsed=36.43s`, `frames=10`, `size=1200x675`, `non_black=810000` (100% lit pixels), `dlls=17`, `aot=1` (`76,285` blocks), `webp=13`, `api_calls=799037`, `exited=0` |
| **Custom `--name "Zuma Custom HD"` Rename + Cleanup** | **PASS** | Automatically removed previous `Zuma Deluxe.AppImage`, packaged `Zuma Custom HD.AppImage` (`7.4M`), verified `frames=8`, `size=1200x675`, `non_black=810000`, `dlls=17`, `aot=1` |
| **Clean `restore` Verification** | **PASS** | Removed custom `.AppImage`, `.zc_linux_appimage`, mirrors, `libzuma_aot.so`, `zuma_icon.png`, and all 323 patch files; restored `Zuma.exe` SHA-256 `ec3aaf01a887b8f6093aef7ff7c20d8612f86ebecaabbc35ac18b0d1977eb00d` (`OK`) |
| **Live X11 GUI & Checker 1:1 Parity Audit** | **PASS** | Verified `780x756` stacked Dark/Light (`ZuCompleluxe`), `Help -> Auto-Update` nested submenus & shortcuts, crisp 5-strike FreeType2 text, `656x616` non-resizable Pre-Launch Checker with Zuma icon, and `gcc -fsyntax-only -D__ANDROID__` (`0` errors, `0` warnings) |

---

## 6. Live Interactive Checklist for Antigravity on VoidHostX64

Once booted into **VoidHostX64**, rebuild with `build_linux.sh --all --appimage` and verify these desktop-specific behaviors that cannot be tested in headless WSL 2:

1. **Dependencies & Clean Native Void Build:**
   - Install `SDL2-devel`, `giflib-devel`, `freetype-devel`, `MesaLib-devel`, and `squashfs-tools` via `xbps-install`, run `bash compat/linux/build_linux.sh --all --appimage`, and verify `.AppImage` launches directly with FUSE/native runtime (or `--appimage-extract-and-run`).
2. **Clay Desktop Patcher GUI (`zucompleluxe-gui`) & Pre-Launch Checker (`zuma_linux_checker_ui`):**
   - Double-click `ZuCompleluxe.AppImage` to open the SDL2 + GLES2 `nicbarker/clay` Patcher window matching Windows (Light/Dark/System themes, menu bar, inline text edit fallback if `zenity`/`kdialog` is absent, folder pick, **Patch & Compile AOT**, **Restore**, **Launch Game**).
   - Open `Help -> About` in `zucompleluxe-gui` AND launch the game to inspect the Pre-Launch Checker dialog: confirm **`Developer: Rizky Bayuu`** shows clickable **GitHub** and **GitLab** vector icons beside the name and opens `https://github.com/rizkybayuu` / `https://gitlab.com/rizkybayuu` via `xdg-open`, while checkbox edits persist to `[Sidecars]` in `properties/zucomplexconf.ini`.
3. **Startup Timing Expectations (`~25–34s` Cold Boot):**
   - `Zuma.exe` executes via native `libzuma_aot.so` (`x86_64`), while sidecar DLLs in `modules/*.dll` currently run their `DllMain` AoB pattern scans under `zc_native_cpu` on startup. Tail stdout/stderr logs to watch `[ZC_WIN32_NAT] LoadLibraryA(...)` progress.
4. **Display, Resize, HiDPI & Wayland/X11 Verification:**
   - Launch windowed `1200x675`, drag-resize arbitrarily (verify aspect-ratio letterboxing & mouse coordinate unprojection), test **`F11`** and **`Alt+Enter`** borderless fullscreen toggle, and test under native Wayland vs `SDL_VIDEODRIVER=x11`.
5. **Audio Playback (PipeWire / PulseAudio / ALSA):**
   - Confirm `zuma.mo3` music plays cleanly across Main Menu, Adventure, and Gauntlet transitions (`ZuAudioLinux: Loaded libopenmpt via dlopen`), and test SFX + volume sliders + minimize/restore audio pause.
6. **Dual Input, Custom Cursors & v0.8 Visual Feature Parity (`1200x675`):**
   - Verify frog aim, left/right/middle click, keyboard typing, custom 32-bit ARGB cursors (`SDL_CreateColorCursor`), `33` **Affinity blend modes** (`zumablends.dll`), animated WebP overlays, `pri = 10..20` fade-out/fade-in transitions with frog underneath `pri >= 10` overlays, and accurate RGB channels.

---

## 7. Known Invariants & Future Linux Milestones

- **Pixel Format Invariant (Do Not Change):**
  - `zc_win32_native` stores framebuffers as `R, G, B, A` bytes (`0xAABBGGRR` little-endian) -> **must** use `SDL_PIXELFORMAT_ABGR8888`.
  - `zc_win32_native` stores custom cursors as `0xAARRGGBB` `uint32_t` -> **must** use `SDL_PIXELFORMAT_ARGB8888` (`0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000`).
- **Blitter Hook Log Labels:** `zc_native_blitter_inject.c` logs `"ARM64/NEON"` in one `ZC_LOGI` string regardless of host arch; on `x86_64` it executes standard scalar `C` blitters cleanly (optionally optimizable with SSE2/AVX2 later).
- **Sidecar DLL AOT Caching (Future Perf Optimization):** Compiling the 17 small sidecar DLLs alongside `Zuma.exe` (or parallelizing DLL loading) would cut the 25–34s startup DLL AoB scan to `< 1s`.
