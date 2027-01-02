# ZuCompleluxe Lite (v0.9.3)

> **Version:** 0.9.3 (Lite Edition)  
> **Target Game:** *Zuma Deluxe* v1.0.0.1 (GameHouse / PopCap / Steam / RealArcade / UPX PE Builds)  
> **Architecture:** 32-bit x86 Pure-C Dynamic PE Binary Patching + 20 Active Modular Sidecar DLLs (Zero `libwebp`) + Native 5-OS Runtime (`ZC_AOT_BUNDLE_VERSION = 7`)  
> **Project Scope:** Lightweight Core Engine Framework for *Zuma Deluxe* Modding  
> **Developer:** [Rizky Bayuu](https://github.com/rizkybayuu)  
> **Full Edition:** [ZuCompleluxe (24 DLLs, Animated WebP & Transitions)](https://github.com/rizkybayuu/ZuCompleluxe)  
> **Repositories:** [GitHub](https://github.com/rizkybayuu/ZuCompleluxe-lite) | [GitLab](https://gitlab.com/rizkybayuu/ZuCompleluxe-lite)  
> **Website:** [rizkybayuu.github.io/projects/ZuCompleluxe](https://rizkybayuu.github.io/projects/ZuCompleluxe)  
> **Community Discord:** [discord.gg/8cgTdExQUJ](https://discord.gg/8cgTdExQUJ)  
> **Changelog:** [CHANGELOG.md](CHANGELOG.md)  
> **Security & Signing Policy:** [SECURITY.md](SECURITY.md) | [docs/SIGNING_AND_TRUST.md](docs/SIGNING_AND_TRUST.md)  
> **License:** [GPLv3 License (with Interoperability Exception)](LICENSE.md)

**ZuCompleluxe Lite** is the official lightweight edition of the ZuCompleluxe reverse-engineering and modding framework for *Zuma Deluxe* (v1.0.0.1). It delivers **20 active modular sidecar DLLs** across all 5 supported operating systems while omitting the 4 Full-only WebP/overlay/transition modules (`zumawebploader.dll`, `zumawebpplayer.dll`, `zumaoverlay.dll`, `zumatransition.dll`) and `libwebp` to stay fast and compact (`~32-52 MB`).

Neither this repository nor its release artifacts contain proprietary PopCap executables, `.pak` archives, audio tracks, or commercial game assets. Users must supply their own legal copy of *Zuma Deluxe* (v1.0.0.1).

> [!NOTE]
> **Full vs Lite Edition:**  
> Both **Full Edition** ([ZuCompleluxe](https://github.com/rizkybayuu/ZuCompleluxe)) and **Lite Edition** ([ZuCompleluxe-lite](https://github.com/rizkybayuu/ZuCompleluxe-lite)) are publicly open-source under GPLv3 (with Section 7 Runtime Interoperability Exception). Full Edition bundles animated WebP backgrounds, stacked companion overlays, and hybrid WebP screen transitions (`24` DLLs, `~145 MB`), while Lite Edition uses static RGBA PNG fallbacks with zero `libwebp` linkage (`20` active DLLs across `24` checker rows).

---

## Supported Operating Systems & Minimum / Maximum Specifications

| Platform | Minimum Supported OS | Maximum / Latest Tested OS | CPU / ABI & Binary Packaging | Runtime Engine & Key Requirements |
| :--- | :--- | :--- | :--- | :--- |
| **Windows** | **Windows XP SP3** (`NT 5.1`, 32-bit & 64-bit) | **Windows 11 (`24H2`/`25H2` -- no hard upper cap)**; `x64` via WoW64 & `ARM64` via Prism | **32-bit `x86` (`i686`)** (`ZuCompleluxe-lite.exe` + 20 `modules\*.dll`; `PE Subsystem 5.1`, `-mno-sse -mno-sse2 -mstackrealign`, `-static`) | Native Win32 PE execution, CPUID-dispatched SSE2 + pre-SSE2 scalar fallback, zero Vista+ static imports, zero `libwebp`, on-demand UAC (`asInvoker`), zero Registry writes (`properties/zucomplexconf.ini`). |
| **Linux** | **`x86_64` glibc `>= 2.31` / CI Ubuntu 24.04 (`glibc 2.39`), Kernel `>= 4.15`**, OpenGL 2.1 / GLES 2.0 | **Latest rolling & LTS `x86_64` distros** (Void `glibc 2.41`, Arch, Fedora 41+, Ubuntu 24.04/25.04+, Debian 12/13, SteamOS -- no hard upper cap) | **`x86_64`** (`ZuCompleluxe-lite.AppImage` Type-2 / `ZuCompleluxe-lite-v0.9.3-linux-x86_64-64bit.tar.gz`) | Native **Patch-Time AOT ELF64** (`libzuma_aot.so`, `0` Wine / Box64 / runtime JIT / RWX / `libwebp`), SDL2 + OpenMPT audio, on-demand Auto-Root (`pkexec` / `kdesu`). |
| **Android** | **Android 8.0 Oreo (`API 26`, `minSdkVersion 26`)** *(32-bit & Android `<= 7.1` unsupported)* | **Android 16 (`API 36` & newer -- no hard upper cap)**; `targetSdkVersion 34`, `compileSdk 35`, `16 KB` ELF page-aligned | Unified Single-APK Multi-ABI **`arm64-v8a` + `x86_64`** (`ZuCompleluxe-lite.apk`, `com.rizkybayuu.zucompleluxe.lite`) | Native **Patch-Time AOT ELF64** + OpenGL ES 2.0 + OpenMPT/AAudio (`0` nested APKs, `0 REQUEST_INSTALL_PACKAGES`, `0 libwebp`), ADPF `APerformanceHintManager` (API 33+), Game Mode, `MANAGE_EXTERNAL_STORAGE`. |
| **macOS** | **Intel `x86_64`:** **OS X 10.9 Mavericks**<br>**Apple Silicon `arm64`:** **macOS 11.0 Big Sur** | **macOS 15 Sequoia / macOS 26 Tahoe (latest -- no hard upper cap while OpenGL 2.1 is present)** | **`x86_64`**, **`arm64`**, or **Universal (`arm64;x86_64`)** `.app` (`ZuCompleluxe-lite-v0.9.3-macos-<arch>-64bit.tar.gz`) | Native Cocoa bridge + SDL2 / OpenGL 2.1 + `.zcaot` (`MAP_JIT` on `arm64`) + OpenMPT/SDL2 audio; self-contained `Contents/Frameworks/`, zero `libwebp` (ad-hoc signed). |
| **iOS & iPadOS** | **iOS / iPadOS 13.0** (`MinimumOSVersion 13.0`) | **iOS / iPadOS 18 / 26 (latest -- no hard upper cap)** | **`arm64`** unsigned/sideloadable `.ipa` (`ZuCompleluxe-lite-v0.9.3-ios-arm64-64bit.ipa`) | Unified UIKit / OpenGL ES 2.0 (`CAEAGLLayer`) / CoreAudio (`MixWithOthers`) + Game Mode flags + `UIDocumentPickerViewController` bookmarks, zero `libwebp`. |

> **Hardware Guidance:** Minimum ~512 MB RAM (desktop) / 2 GB RAM (Android/iOS) and ~80 MB free disk for Lite patched assets (~250 MB Full). Recommended 2+ CPU cores and hardware OpenGL 2.1 / GLES 2.0 GPU for smooth `1200x675` rendering and 33 Affinity blend modes.  
> **Supported Retail *Zuma Deluxe* Builds:** *Zuma Deluxe* v1.0.0.1 across **GameHouse** (with or without `zumares.dll`), **PopCap Retail**, **Steam**, **RealArcade**, and **UPX-packed** executables.

---

## Core Architecture & Engineering Philosophy

### 1. `Zuma.exe`-Exclusive Binary Patching & `modules\` Isolation
- **Exclusive Executable Modifications**: Engine hooks and code caves live inside `Zuma.exe` via native PE sections (`.zdata`, `.zldr`, `.zcol`, `.zep`, `.zep2`, `.zcm`, `.zcc`, `.ztk`, `.zprio`, `.zres`, plus `.png -> .jpg -> .gif` ImageLib order swap), with untouched retail backups stored in `bak\`.
- **Dedicated `modules\` Subdirectory**: All **20 active Lite sidecar DLLs** live inside `modules\`, leaving third-party commercial dependencies (`bass.dll` and optional `zumares.dll`) untouched. When `zumares.dll` is absent, `ZuCompleluxe Lite` strips `zumares.dll` + `GARR`-scoped thunks and adapts entry directly to `OEP_CRT`.

### 2. Mandatory Gatekeeper (`zumadllchecker.dll`) & Pre-Launch Diagnostics
- Unlike the 19 optional active sidecars, `modules\zumadllchecker.dll` is a **strictly binding dependency** enforced by `.zldr` (`0x0058C000`). If missing or failing to load, `Zuma.exe` shows a modal error dialog and exits cleanly.
- Displays PE version metadata, `ZuCompleluxe v0.9.3 Lite`, developer links (**Rizky Bayuu** with clickable GitHub & GitLab vector icons), `GPLv3 License`, aspect ratio, resolution, and real-time checks for all **20 active modules** (marking the **4 Full-only WebP/overlay/transition modules** as `[OMITTED]` across `24` rows), synced 3-way with `ZuCompleluxe-lite` and `zumaextraoption.dll` in `properties/zucomplexconf.ini`.

### 3. 100% Independent & Optional Feature Sidecars (Zero-Dependency Graceful Degradation)
`DataDirectory[1]` preserves only valid vanilla DLL descriptors; `.zldr` loads optional DLLs dynamically via `LoadLibraryA` + `GetProcAddress`, and every code cave null-checks its `.zdata` IAT slot:
- **Missing `zumaextracolor.dll`**: Copies the 36 vanilla ball/powerup `Image*` globals and clamps curves to `<= 6` colors.
- **Missing `zumacolorramp.dll`**: Falls back to static per-stage `ZEC_NumColors` with vanilla clump density.
- **Missing `zumaextracurve.dll`**: Ignores curves `4..10` (`<= 3` curves) and restores vanilla hole drawing.
- **Missing `zumacustommap.dll`**: Gauntlet falls back to the 12 vanilla stages and stock level pickers.
- **Missing `zumacplxcredit.dll`**: Credits roll falls back to the vanilla credit table (`0x00503A08`).
- **Missing `zumatestingkit.dll`**: User profile dialog, unlocking, Gauntlet defaults, and Help run pure vanilla.
- **Missing `zumareshandler.dll`**: Asset loading falls back directly to standard `images/`.
- **Missing `zumapriority.dll` / `zumablends.dll`**: Renders vanilla priority layers `0..4` and stock draw modes.
- **Omitted `zumawebpplayer.dll` or unchecked `zumacolorblind.dll`**: Locks the corresponding Options checkbox in stone-gray (`DialogButtonLocked.jpg` style) while preserving saved `properties/zucomplexconf.ini` values. `3-D Visual Acceleration` remains active.
- **Missing `zumaextraoption.dll` / `zumacolorblind.dll`**: Reverts `OptionsDialog` to vanilla `"3-D Hardware Acceleration"` and disables colorblind symbol overlays.
- **Missing `zumaerrorreport.dll`**: Falls back to PopCap's standard Win32 crash handler without generating `<game_dir>/crash.txt`.
- **Missing `zumaextraskin.dll`**: Conditional `when="..."` elements and `<StageProgression var1..var13>` attributes are ignored cleanly.
- **Missing `zumacustompath.dll`**: Uses stock Zuma directory resolution without relative `./` / `../` / `dir="..."` rewriting.
- **Missing `zumaachievement.dll`**: Skips Achievement & Reward Trophy overlays, trophy cards, and triggers cleanly.
- **Missing `zumaextraadv.dll`**: Uses the single vanilla `<StageProgression>` chain without multi-mode `<AdventureMode>` switching.
- **Missing `zumapopup.dll`**: Loading screens run cleanly without the delayed tips popup or `? TIPS` corner pill.

### 4. Semantic Unique Attributes over Hardcoded Addresses (AOB Scanning)
Replaces brittle hardcoded offsets with dynamic AOB + structural instruction scanning across `.text`, resolving coordinates, viewports, and clip rects dynamically at load time with zero hardcoded RVAs.

---

## Key Features

- **Standalone Pure-C99 Patcher (`ZuCompleluxe-lite.exe` & Cross-Platform Clay UI)**: Zero Python, Wine, Box64, or `libwebp` dependencies; `nicbarker/clay` UI with `Atkinson Hyperlegible` + `JetBrains Mono`, Light/Dark/System themes, resizable adaptive layouts, inline-below portrait submenus, 2D console scrolling, Preferences, Patch Presets, dual public GitHub/GitLab auto-updater, on-demand elevation (UAC / `pkexec` / `kdesu`), and headless CLI.
- **Dual Modes (`Full-Game` & `Patch-Only`)**:
  - **Full-Game**: Turnkey `1200x675` HD (16:9) deployment with 20 reconstructed levels, static PNG fallbacks (`loadingscreen.png`, `mmscreen.png`, zero `libwebp`), custom `layout.xml`, 21 `perm_thumbnails/`, and non-destructive `bak/` backups.
  - **Patch-Only**: Default `640x480` vanilla with arbitrary `W x H >= 480x320`, Official vs Legacy extra spheres, and granular `147`-bit component toggles.
- **Native 5-OS Runtime Overhaul (`ZC_AOT_BUNDLE_VERSION = 7`)**: Executes retail `Zuma.exe` + 20 active Lite DLLs natively via Patch-Time AOT ELF64 (`libzuma_aot.so` / `.zcaot`, `0` RWX on Android/Linux), separated sidecar `ImageBase` addresses (`0` overlaps), `.reloc` auto-seeding, `DDImage` blitter acceleration, ARM64 NEON `pal8` paths, GLES `.bgr` fragment shader swizzle + double-buffered swap, Android ADPF `APerformanceHintManager` (API 33+), Game Mode, and streaming keep-alive parity.
- **Adaptive 3-D Visual Acceleration & Extended Options (`zumaextraoption.dll`)**: CPUID-dispatched SSE2 + scalar fixed-point 2x2 bilinear rotation/scaling (`mIs3D=0`), plus **`Animated WebP`** (locked stone-gray in Lite) and **`Colorblind Mode`** checkboxes synced to `properties/zucomplexconf.ini`.
- **12-Color Spheres & Dynamic Color Ramp (`zumaextracolor.dll`, `zumacolorramp.dll`)**: Expands 6 to 12 colors with declarative Layer 1 `<Settings colorramp="..." />` and unbounded Layer 2 auto-ramp balancing.
- **Multi-Curve (`4..10`), 10-Hole Skulls & Portal Teleportation (`zumaextracurve.dll`, `zumapathattr.dll`)**: Up to 10 simultaneous tracks, 10 physical skulls (`HoleMgr` `0x308` B), `ZPV1` unconstrained float32 trailers, portal teleportation, and `WayPointMgr::CalcPerp` crash guard (`0x004074B4`).
- **Priority `0..20` Layers & 33 Affinity Blend Modes (`zumapriority.dll`, `zumablends.dll`)**: Decoupled `0..20` depth layers + Earthquake Bake and hybrid 33 Affinity blend modes (D3D7 GPU + SSE2 SIMD + 32-bit `Lock/Unlock`).
- **Custom Resolution, Fullscreen & ARGB Hardware Cursors (`zumadisplay.dll`, `zumareshandler.dll`)**: Aspect-ratio scaling for `>= 480x320`, `F11` / `Alt+Enter` borderless fullscreen, 32-bit ARGB hardware cursors, procedural `outscreen.jpg`, smart stone menubar synthesis, and `properties/layout.xml` (`40` toggleable elements).
- **Gauntlet Custom Maps, Skins, Relative Paths & Credits (`zumacustommap.dll`, `zumaextraskin.dll`, `zumacustompath.dll`, `zumacplxcredit.dll`)**: Up to 256 custom Gauntlet maps, 3-tier thumbnails, `<Variant>` / `when="..."` skins, relative `./` / `../` / `@/` paths, and Lite credits linking to `ZuCompleluxe-lite`.
- **High-Contrast Colorblind Overlays (`zumacolorblind.dll`)**: Pre-baked uncolorized alpha cores with black outline, dual-scale neon additive glow, radial center-faded powerup sheets, and `15x15` `baDotz` symbols.
- **Achievements, Reward Trophies & Multi-Mode Adventure (`zumaachievement.dll`, `zumaextraadv.dll`)**: 85-achievement Trophy system with custom frog skins, VFX, profile titles, trophy card export ([docs/achievement_system_specification.md](docs/achievement_system_specification.md)), and `<AdventureMode>` progression selector.
- **Loading-Screen Tips Popup (`zumapopup.dll`)**: Delayed 9-slice loading-screen tips popup (`<LoadingPopup>` in `properties/layout.xml`) with randomized tips, hover-pause, `<` / `>` / `X` controls, gold timer bar, and collapsible `? TIPS` Cancun pill on 4:3 and widescreen displays.
- **5-OS Native Crash Catcher & DevTester (`zumaerrorreport.dll`, `zumatestingkit.dll`)**: Hybrid Clay crash reporter writing `<game_dir>/crash.txt` (plus Android `libsigchain`-safe `showErrorReportDialog` and iOS `UIAlertController`), and `zumatest.log`-gated virtual `DevTester` profile.

---

## Sidecar Modules (20 Active / 24 Total)

Matches `CMakeLists.txt` (`ZC_LITE_SPECIFIC_MODULES` + `ZC_LITE_SHARED_MODULES`) and [docs/sidecar_dll_overview.md](docs/sidecar_dll_overview.md):

1. `zumadllchecker.dll` (`0x61400000`, *Mandatory*) -- Pre-launch integrity gatekeeper & interactive `[Sidecars]` toggles.
2. `zumaextracurve.dll` (`0x64000000`) -- Multi-path curves `4..10` and 10-hole `HoleMgr`.
3. `zumaextracolor.dll` (`0x63c00000`) -- 12-ball color expansion & 30 extra powerups.
4. `zumacolorramp.dll` (`0x61800000`) -- Dynamic 2-layer unbounded color ramp & RAM balancer.
5. `zumaachievement.dll` (`0x64400000`) -- Achievement, reward trophy, skins/VFX & trophy card export engine.
6. `zumaextraadv.dll` (`0x65800000`) -- Multi-mode `<AdventureMode>` progression selector.
7. `zumapopup.dll` (`0x67400000`) -- Delayed 9-slice loading-screen tips popup & `? TIPS` pill.
8. `zumacustommap.dll` (`0x65400000`) -- Gauntlet custom map discovery & carousel.
9. `zumacplxcredit.dll` (`0x62800000`) -- Developer credits roll linking to `ZuCompleluxe-lite`.
10. `zumatestingkit.dll` (`0x63000000`) -- Virtual `DevTester` profile, Temple 5 & MMB instant win.
11. `zumapriority.dll` (`0x66000000`) -- Unified Priority `0..20` depth layers & Earthquake Bake.
12. `zumablends.dll` (`0x65c00000`) -- Standalone 33 Affinity blend modes engine.
13. `zumapathattr.dll` (`0x64c00000`) -- Curve v1 float32, `ZPV1` trailer, portal teleportation & `CalcPerp` guard.
14. `zumaextraoption.dll` (`0x63400000`) -- 3-D Visual Acceleration & extended Options checkboxes.
15. `zumacolorblind.dll` (`0x62400000`) -- High-contrast glowing colorblind symbol overlays.
16. `zumaerrorreport.dll` (`0x65000000`) -- Hybrid Clay SEH crash reporter & `crash.txt` writer.
17. `zumaextraskin.dll` (`0x66800000`) -- Parameterized level variants (`<Variant>`, `when="..."`).
18. `zumacustompath.dll` (`0x62c00000`) -- Relative `./`, `../`, `/`, `@/` level asset path resolver.
19. `zumadisplay.dll` (`0x61000000`) -- Windowed DirectDraw, `F11` fullscreen, ARGB cursors & outscreen border.
20. `zumareshandler.dll` (`0x61c00000`) -- Dynamic viewport scaling, `layout.xml` engine & `imagescustomres/` router.

*Omitted in Lite (`[OMITTED]` in Checker, exclusive to Full Edition):* `zumawebploader.dll`, `zumawebpplayer.dll`, `zumaoverlay.dll`, `zumatransition.dll`.

---

## Requirements & Installation (All 5 Operating Systems)

### Prerequisites
- A legally owned installation of **Zuma Deluxe** v1.0.0.1 (GameHouse, PopCap retail, Steam, RealArcade, or UPX-packed retail build).
- Zero Python, Wine, Box64, `libwebp`, or compiler setup required at runtime.

### Method A (Recommended): Install via ZuLauncher
For non-destructive isolation (keeping your root *Zuma Deluxe* directory 100% clean Vanilla), install [**ZuLauncher**](https://github.com/rizkybayuu/ZuLauncher/releases) (`v0.2.3+`) for your OS, open your *Zuma Deluxe* folder, and use the built-in **ZuCompleluxe Wizard** to install Lite (`20` active DLLs) directly into `extras/`.

### Method B: Standalone Installation

Download from [GitHub Releases](https://github.com/rizkybayuu/ZuCompleluxe-lite/releases) or [GitLab Releases](https://gitlab.com/rizkybayuu/ZuCompleluxe-lite/-/releases).

#### 1. Windows (`Windows XP SP3+`)
1. Close *Zuma Deluxe* (or click **`Quit Game`** inside ZuCompleluxe Lite).
2. Extract **`ZuCompleluxe-lite-v0.9.3-windows-x86-32bit.zip`** into its own folder or directly into your *Zuma Deluxe* folder alongside `Zuma.exe`.
3. Run **`ZuCompleluxe-lite.exe`** (`asInvoker`; UAC is prompted on demand only for protected folders).
4. Select your *Zuma Deluxe* folder, choose **Full-Game** (`1200x675` PNG fallbacks) or **Patch-Only** (`>= 480x320`, Official/Legacy spheres, Lite toggles), and click **Patch Zuma Deluxe**. Deploys all **20 active Lite DLLs** into `modules\`.
5. Click **Launch Game**, confirm `20` `[OK]` and `4` `[OMITTED]` rows in `zumadllchecker.dll`, and click **Run**. Press **`F11`** or **`Alt+Enter`** for borderless fullscreen.
6. To revert, click **Restore Original**.

#### 2. Linux (`x86_64` AppImage)
1. Extract and launch:
   ```bash
   tar -xzf ZuCompleluxe-lite-v0.9.3-linux-x86_64-64bit.tar.gz
   chmod +x ZuCompleluxe-lite.AppImage
   ./ZuCompleluxe-lite.AppImage
   ```
2. Select your retail *Zuma Deluxe* Windows folder, choose **Full-Game** or **Patch-Only**, and click **Patch** (accept `pkexec`/`kdesu` only on root-owned paths). Deploys all **20 active Lite DLLs** and compiles `libzuma_aot.so`. See [compat/linux/README.md](compat/linux/README.md).

#### 3. Android (`Android 8.0+ / API 26+`, Unified Single-APK `arm64-v8a` + `x86_64`)
1. Copy your retail *Zuma Deluxe* desktop folder onto device storage (e.g. `/sdcard/Games/Zuma Deluxe`).
2. Extract **`ZuCompleluxe-lite-v0.9.3-android-arm64-v8a_x86_64-64bit.zip`** and install **`ZuCompleluxe-lite.apk`** (`com.rizkybayuu.zucompleluxe.lite`, `16 KB` page-aligned, zero `libwebp`, zero nested APKs).
3. Grant **All Files Access** (`MANAGE_EXTERNAL_STORAGE`), pick your *Zuma Deluxe* folder, choose **Full-Game** or **Patch-Only**, and tap **Patch**.
4. Tap **Launch Game** directly inside the unified app.

#### 4. macOS (`OS X 10.9+` Intel / `macOS 11.0+` Apple Silicon)
1. Extract **`ZuCompleluxe-lite-v0.9.3-macos-<arch>-64bit.tar.gz`** (`arm64`, `x86_64`, or `universal`) and move `ZuCompleluxe-lite.app` to `/Applications`.
2. Remove quarantine on first launch (ad-hoc signed bundle):
   ```bash
   xattr -dr com.apple.quarantine ZuCompleluxe-lite.app
   ```
3. Launch `ZuCompleluxe-lite.app`, select your *Zuma Deluxe* folder via `NSOpenPanel`, and patch. See [compat/macos/README.md](compat/macos/README.md).

#### 5. iOS & iPadOS (`iOS / iPadOS 13.0+`, `arm64` `.ipa`)
1. Download **`ZuCompleluxe-lite-v0.9.3-ios-arm64-64bit.ipa`**.
2. Sideload and sign using **AltStore**, **SideStore**, **Sideloadly**, **TrollStore**, or **Xcode**.
3. Copy your *Zuma Deluxe* folder into the Files app, grant bookmark access via `UIDocumentPickerViewController`, patch on-device, and launch inside the unified app. See [compat/ios/README.md](compat/ios/README.md).

---

## Controls & Input Reference

- **Desktop (Windows / Linux / macOS)**: Mouse aim/shoot, right-click to swap color, **`F11`** / **`Alt+Enter`** for borderless fullscreen, and mouse wheel / scrollbar panning in dialogs and `DIAGNOSTIC CONSOLE`.
- **Mobile (Android & iOS)**:
  - **Patcher & Checker UI**: Single tap (click), `420 ms` long-press or 2-finger tap (right-click), touch / 2-finger scroll.
  - **In-Game (6-Gesture Parity)**: Hover on press / left-click on short release, `420 ms` long-press or 2-finger tap (right-click / swap, zero double-click spam), 2-finger long-press (middle-click), double-tap + drag (move dialogs), 2-finger swipe (scroll `WM_MOUSEWHEEL`), plus hardware OTG mouse/keyboard (`KEYCODE_BACK -> VK_ESCAPE` outside gameplay) and 3-button Pause (Back/Home/Recents).
- **Loading-Screen Tips (`zumapopup.dll`)**: Hover to pause the countdown bar, use `<` / `>` / `X` to browse or close tips, and tap `? TIPS` to reopen when hidden.

---

## Command-Line Interface (CLI)

### Windows (`ZuCompleluxe-lite.exe --cli`)
```cmd
:: Patch Full-Game (1200x675 PNG fallbacks) non-interactively
ZuCompleluxe-lite.exe --cli --dir "C:\Games\Zuma Deluxe" --full-game --width 1200 --height 675

:: Patch Patch-Only Custom Resolution (1080p)
ZuCompleluxe-lite.exe --cli --dir "C:\Games\Zuma Deluxe" --patch-only --res 1920x1080

:: Restore original vanilla files from bak\
ZuCompleluxe-lite.exe --cli --dir "C:\Games\Zuma Deluxe" --restore
```

### Linux (`ZuCompleluxe-lite.AppImage`)
```bash
./ZuCompleluxe-lite.AppImage patch "/path/to/Zuma Deluxe" --patch-only --res 1200x675
./ZuCompleluxe-lite.AppImage restore "/path/to/Zuma Deluxe"
```

### Supported Windows CLI Options

| Option | Shorthand | Description | Default |
| :--- | :--- | :--- | :--- |
| `--dir <path>` | `-d <path>` | Path to target *Zuma Deluxe* installation folder | Interactive Picker |
| `--width <w>` | `-w <w>` | Target game width in pixels (min: `480`) | Configured default |
| `--height <h>` | `-h <h>` | Target game height in pixels (min: `320`) | Configured default |
| `--res <WxH>` | | Combined resolution shortcut (e.g. `--res 1200x675`) | Configured default |
| `--cli` | `-c` | Enable headless CLI mode (`-y` / `--non-interactive` accepted) | GUI Mode |
| `--restore` | | Restore original vanilla executable and files | Disabled |
| `--full-game` | | Select Full-Game deployment mode | Configured default |
| `--patch-only` | | Select Patch-Only deployment mode | Configured default |
| `--spheres=<mode>` | | Extra ball spheres pipeline (`official` or `legacy`) | Configured default |
| `--exe <name>` | | Explicit target executable filename inside `--dir` | Auto-detected |
| `--comp-mask <hex>` | | Hexadecimal `147`-bit component toggle bitmask (`ZC_COMP_COUNT = 147`) | Lite defaults |
| `--log-file <path>` | | Append diagnostic log output to a file | Console only |

---

## Building from Source

### 1. Windows (`build_app_lite.bat` / `CMakeLists.txt`)
Ensure a 32-bit MinGW toolchain is available in `tools\w64devkit\bin\` (or `PATH`):
```bat
build_app_lite.bat
```
Or via [CMakeLists.txt](CMakeLists.txt) and [cmake/sources.cmake](cmake/sources.cmake) (builds all **20** Lite sidecar DLLs, `.zdll` bundles, and `ZuCompleluxe-lite.exe` with zero `libwebp`):
```bat
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build --parallel
```
*(Pass `-DZUCOMPLELUXE_BUILD_SIDECARS=OFF` to rebuild only `ZuCompleluxe-lite.exe` against existing sidecars.)*

### 2. Linux (`compat/linux/build_linux.sh`)
```bash
bash compat/linux/build_linux.sh --lite --appimage --tarball
```

### 3. macOS (`compat/macos/build_macos.sh`)
```bash
bash compat/macos/build_macos.sh --lite --arm64
bash compat/macos/build_macos.sh --lite --x86_64 --minos 10.9
bash compat/macos/build_macos.sh --lite --universal
```

### 4. iOS & iPadOS (`compat/ios/build_ios.sh`)
```bash
bash compat/ios/build_ios.sh --lite --device
bash compat/ios/build_ios.sh --lite --sim
```

### 5. Android Multi-ABI Unified APK (`compat/android/build_android_pc.sh` & `build_android.sh`)
```bash
# PC cross-build (NDK r27c+ & SDK 35.0.1)
bash compat/android/build_android_pc.sh --lite

# Or on-device Android Termux build
bash compat/android/build_android.sh --lite
```

---

## Code Signing & GPG Verification

Windows Authenticode signing via [SignPath Foundation](https://signpath.org/) (powered by [SignPath.io](https://about.signpath.io/)) is **planned / pending re-application and is NOT yet active**. Current releases are verified via **`SHA256SUMS.txt`**, **GPG2 detached signatures (`.asc`, [KEYS.asc](KEYS.asc))**, **Sigstore `cosign`** (Linux), **APK v2+v3** (Android), **ad-hoc `codesign`** (macOS), and **unsigned `.ipa`** (iOS). Full details: [SECURITY.md](SECURITY.md) and [docs/SIGNING_AND_TRUST.md](docs/SIGNING_AND_TRUST.md).

- **GPG Signing Key Fingerprint:** `6CC86944895CFB3EFF3BE21553A09B141189CCAA`
- **Verify Release Checksums & Signature:**
  ```bash
  gpg --import KEYS.asc
  sha256sum -c SHA256SUMS.txt
  gpg --verify SHA256SUMS.txt.asc SHA256SUMS.txt
  ```

| Platform | Artifact / Package ID | Signature Authority & Scheme | Verification |
| :--- | :--- | :--- | :--- |
| **Windows** (`x86`/`x64`) | `ZuCompleluxe-lite.exe` (20 embedded clean-room DLLs, zero WebP) | **SHA-256 + GPG2 (`.asc`)** *[Active]*; **SignPath Foundation** HSM Authenticode *[Planned / Pending Re-Application]* | `sha256sum -c SHA256SUMS.txt`<br>`gpg --verify SHA256SUMS.txt.asc SHA256SUMS.txt` |
| **Linux** (`x86_64`) | `ZuCompleluxe-lite.AppImage`, `SHA256SUMS.txt` | **SHA-256**, **GPG2** (`.asc`), keyless **Sigstore `cosign`** (`.sigstore.json`) | `cosign verify-blob --bundle ZuCompleluxe-lite.AppImage.sigstore.json --certificate-oidc-issuer https://gitlab.com --certificate-identity-regexp "^https://gitlab\.com/rizkybayuu/ZuCompleluxe-lite//" ZuCompleluxe-lite.AppImage` |
| **Android** (`arm64-v8a` + `x86_64`) | `ZuCompleluxe-lite.apk` (`com.rizkybayuu.zucompleluxe.lite`) | **APK Signature Scheme v2 + v3** (`v1` JAR disabled) | **Signer DN:** `CN=Rizky Bayuu, OU=ZuCompleluxe, O=ZuCompleluxe, C=ID`<br>**SHA-256:** `2B:00:87:AF:6A:84:59:F2:CE:94:DB:34:8B:87:3E:05:BA:10:B5:E6:AE:AD:B2:CB:5F:A9:57:D3:61:85:41:73`<br>`apksigner verify --print-certs ZuCompleluxe-lite.apk` |
| **macOS** (`arm64` / `x86_64`) | `ZuCompleluxe-lite.app` (`com.rizkybayuu.zucompleluxe.lite`) | **Ad-hoc / self-signed (`Entitlements.plist`)** + **SHA-256 / GPG2 (`.asc`)** | `codesign --verify --deep --strict ZuCompleluxe-lite.app` |
| **iOS & iPadOS** (`arm64`) | `ZuCompleluxe-lite-v0.9.3-ios-arm64-64bit.ipa` | **Unsigned sideloadable `.ipa`** + **SHA-256 / GPG2 (`.asc`)** | `unzip -l ZuCompleluxe-lite-v0.9.3-ios-arm64-64bit.ipa` |

**Security & Anti-Dropper Properties:**
- Unified Single-APK (`0` nested APKs, `0 REQUEST_INSTALL_PACKAGES`) with HTTPS/host + ZIP/DEX + anti-downgrade + SHA-256 cert pinning for in-app updates.
- Strict W^X Patch-Time AOT execution (`0` RWX) on Linux and Android.
- `usesCleartextTraffic="false"`, `allowBackup="false"`, `ZumaRunnerActivity exported="false"`, zero telemetry or ads.

---

## Troubleshooting & FAQ

- **Error: "Target executable is already patched... and no backup was found in bak\Zuma.exe!"**: Restore your original vanilla `Zuma.exe` before re-patching (re-patching works automatically whenever `bak\Zuma.exe` exists).
- **Permission Denied when patching, restoring, or launching**: Accept the on-demand Windows UAC or Linux `pkexec`/`kdesu` prompt, run elevated manually, or move *Zuma Deluxe* to a user-writable folder.
- **macOS says app is damaged**: Run `xattr -dr com.apple.quarantine ZuCompleluxe-lite.app` after extraction.
- **Android cannot access `/sdcard/Games/...`**: Enable **All Files Access** (`MANAGE_EXTERNAL_STORAGE`) for ZuCompleluxe Lite in Android Settings.
- **Screen recording or Discord stream freezes**: Update to `v0.9.3` (and `ZuLauncher v0.2.3+`) for `AAUDIO_ALLOW_CAPTURE_BY_ALL`, EGL recovery, and Game Mode parity.
- **Developer Testing Mode (`DevTester`)**: Create an empty `zumatest.log` in the *Zuma Deluxe* root folder, launch, select **`DevTester`** under **Change User**, and delete `zumatest.log` to return to normal play.
- **Crash reports**: Inspect `<game_dir>/crash.txt` and report issues on [GitHub Issues](https://github.com/rizkybayuu/ZuCompleluxe-lite/issues) or [Discord](https://discord.gg/8cgTdExQUJ).

---

## Repository Structure

```text
ZuCompleluxe-lite/
├── builder/                     # Pure-C asset/sidecar build helpers (zero libwebp / zero Python)
│   ├── zc_fullgame_gen.c        # Adaptive pure-C assets/full-game/ scanner & WebP->PNG converter
│   └── zc_zdll_pack.c           # Deflate .zdll sidecar bundler & PE timestamp/checksum stamper
├── assets/
│   ├── patch-only/              # Base spheres, colorblind sheets, menubar tiles, outscreen.jpg & layout.xml
│   └── full-game/               # Static PNG fallback UI, 20+ levels, 21 perm_thumbnails & layout.xml
├── cmake/sources.cmake          # Explicit C99 source and header manifest
├── compat/                      # Cross-platform native runtime & 4 non-Windows OS ports
│   ├── ARCHITECTURE.md          # Patch-Time AOT ELF64 translator & compatibility boundary spec
│   ├── common/                  # Shared VFS, PE/UPX patcher, scaler, brand icons & edition caps
│   ├── native_runtime/          # AOT compiler (v7), resolver, Win32/DDraw/BASS/GDI shim & blitter
│   ├── linux/                   # x86_64 AppImage GUI, CLI, SDL2 Runner, Checker & Error UI
│   ├── android/                 # Unified Single-APK Multi-ABI build & OpenMPT+AAudio JNI
│   ├── macos/                   # Native macOS Cocoa/SDL2 port (arm64/x86_64/Universal .app)
│   └── ios/                     # Native iOS/iPadOS UIKit/GLES2/CoreAudio port (arm64 .ipa)
├── docs/                        # Reverse engineering specs, signing & platform guides
├── res/                         # Lite icon, manifest, embedded fonts & zucompleluxe_lite.rc
├── src/                         # C99 sources for the 20 active Lite sidecar DLLs & standalone GUI app
│   └── app/                     # Standalone Win32 / Clay UI patcher frontend sources
├── build_app_lite.bat           # Standalone Windows Lite builder (ZuCompleluxe-lite.exe)
├── CMakeLists.txt               # CMake >= 3.20 configuration (standalone app & 20 Lite sidecar DLLs)
├── KEYS.asc                     # Public GPG signing key (6CC86944895CFB3EFF3BE21553A09B141189CCAA)
├── SECURITY.md                  # Code signing policy, privacy statement & vulnerability reporting
├── CHANGELOG.md                 # Full version release history
├── LICENSE.md                   # GPLv3 license & Section 7 interoperability exception
└── README.md                    # Project documentation
```

---

## Documentation

- **Sidecars & Toolchain**: [sidecar_dll_overview.md](docs/sidecar_dll_overview.md) | [toolchain_and_dll.md](docs/toolchain_and_dll.md) | [unique_attributes_and_signatures.md](docs/unique_attributes_and_signatures.md)
- **Graphics, Layout & Skins**: [layout_specification.md](docs/layout_specification.md) | [UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md](docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md) | [blend_modes_specification.md](docs/blend_modes_specification.md) | [custom_resolution_system.md](docs/custom_resolution_system.md) | [extravar_skins_specification.md](docs/extravar_skins_specification.md) | [repositioning_and_coordinate_spaces.md](docs/repositioning_and_coordinate_spaces.md) | [cached_thumbnail_and_skull_rotation.md](docs/cached_thumbnail_and_skull_rotation.md)
- **Achievements, Progression & Credits**: [achievement_system_specification.md](docs/achievement_system_specification.md) | [achievement_system_roadmap.md](docs/achievement_system_roadmap.md) | [level_progression_roadmap.md](docs/level_progression_roadmap.md) | [credits_system.md](docs/credits_system.md)
- **Maps & Curves**: [map_audit.md](docs/map_audit.md) | [map_curve.md](docs/map_curve.md) | [map_curvecreate.md](docs/map_curvecreate.md) | [map_leveldesc.md](docs/map_leveldesc.md) | [map_limits.md](docs/map_limits.md) | [map_loader.md](docs/map_loader.md) | [map_loops.md](docs/map_loops.md)
- **Deep Traces & Cross-Project**: [ZUMA_ENGINE_MECHANICS_AND_ZUPATHER_INTEGRATION_GUIDE.md](docs/ZUMA_ENGINE_MECHANICS_AND_ZUPATHER_INTEGRATION_GUIDE.md) | [ZUMA_EXE_DEEP_TRACE_AND_LAYOUT_SPECIFICATION.md](docs/ZUMA_EXE_DEEP_TRACE_AND_LAYOUT_SPECIFICATION.md)
- **Ports & Trust**: [compat/ARCHITECTURE.md](compat/ARCHITECTURE.md) | [compat/linux/README.md](compat/linux/README.md) | [compat/macos/README.md](compat/macos/README.md) | [compat/ios/README.md](compat/ios/README.md) | [ANDROID_COMPAT_BLUEPRINT_AND_HANDOFF.md](docs/ANDROID_COMPAT_BLUEPRINT_AND_HANDOFF.md) | [LINUX_COMPAT_BLUEPRINT_AND_HANDOFF.md](docs/LINUX_COMPAT_BLUEPRINT_AND_HANDOFF.md) | [SIGNING_AND_TRUST.md](docs/SIGNING_AND_TRUST.md) | [SECURITY.md](SECURITY.md)

---

## Community & Related Projects

- **Discord Community:** [discord.gg/8cgTdExQUJ](https://discord.gg/8cgTdExQUJ)
- **ZuLauncher (Multi-Platform ModLoader):** [GitHub](https://github.com/rizkybayuu/ZuLauncher) | [GitLab](https://gitlab.com/rizkybayuu/ZuLauncher)
- **ZuCompleluxe (Full Edition, 24 DLLs):** [GitHub](https://github.com/rizkybayuu/ZuCompleluxe) | [GitLab](https://gitlab.com/rizkybayuu/ZuCompleluxe) | [Website](https://rizkybayuu.github.io/projects/ZuCompleluxe)
- **ZuLuxer (Zuma Luxor Enhanced, 18 DLLs):** [GitHub](https://github.com/rizkybayuu/ZuLuxer) | [GitLab](https://gitlab.com/rizkybayuu/ZuLuxer)
- **ZuPather (Desktop Path & Layout Maker):** [GitHub](https://github.com/rizkybayuu/ZuPather) | [GitLab](https://gitlab.com/rizkybayuu/ZuPather) | [Website](https://rizkybayuu.github.io/projects/ZuPather)

---

## Credits & Acknowledgments

- **Project Lead, Software Developer, Reverse Engineer, Concept Designer, Level Designer & 3D Artist**: **Rizky Bayuu (`Lamp?x`)** -- [GitHub](https://github.com/rizkybayuu) | [GitLab](https://gitlab.com/rizkybayuu)
- **2D Concept Artist, UI Art Designer, Music Composer & Sound Designer**: **RizyDr (`OrbSlingers/MUZ` / Mr Update Zuma)** -- [YouTube](https://www.youtube.com/channel/UCXkXqOU5R7Ft1_x9Vjd5X3A)
- **Sphere Set Designer & Colorblind Symbol Designer**: **Jacob / JCB** -- [JCB Game Studios (YouTube)](https://www.youtube.com/channel/UCBM_XH5JYb8zZi8RMLl6ysg)
- **Sphere Set Tutorial Author**: **exavity** -- [Sphere Set Tutorial](https://docs.google.com/document/d/1r_KdqZQQsUdAmtNl4gLhT8th3Cg8yfGYHp8cUhTfJVI/)
- **Beta Testers**: Alex Zuma, JCB Game Studios, Scavanger `"Hostile"`, RizyDr `"OrbSlingers/MUZ"`, p6t15, Baldi145, Aizad Md Saleh
- **Special Thanks To**: Teal `"Blitz"`, IMCurseDC

---

## License & Legal Disclaimer

- **Trademarks & Copyrights**: *Zuma* and *Zuma Deluxe* are registered trademarks and copyrights of **PopCap Games, Inc.** (a subsidiary of **Electronic Arts Inc.**). Retail builds analyzed originate from **GameHouse, Inc.**, PopCap, RealArcade, and Steam distributions.
- **Non-Commercial Research**: Independent reverse-engineering and software preservation project conducted strictly for educational and interoperability purposes (17 U.S.C. Section 1201(f)). Not affiliated with or endorsed by PopCap Games, Electronic Arts, or GameHouse.
- **No Assets Distributed**: No proprietary game archives (`.pak`), audio tracks, or retail executables are distributed. Users must legally own *Zuma Deluxe* (v1.0.0.1).
- **Source License**: Original code, `builder/` helpers, and sidecar libraries are licensed under **GNU GPLv3** with Section 7 Non-Commercial Runtime Interoperability Exception. See [LICENSE.md](LICENSE.md).
- **Community Assets & Collaborator Licensing**: Handcrafted 6 extra spheres and colorblind symbol designs by **Jacob / JCB** ([JCB Game Studios](https://www.youtube.com/channel/UCBM_XH5JYb8zZi8RMLl6ysg)) and 2D Concept Art, UI Art, Music, and Sound Design by **RizyDr (`OrbSlingers/MUZ` / [Mr Update Zuma](https://www.youtube.com/channel/UCXkXqOU5R7Ft1_x9Vjd5X3A))** are contributed strictly for free, non-commercial community distribution (see [LICENSE.md](LICENSE.md)).
