# ZuCompleluxe Lite (v0.9.3)

> **Version:** 0.9.3 (Lite Edition)  
> **Target Game:** *Zuma Deluxe* v1.0.0.1 (GameHouse / PopCap / Steam / RealArcade / UPX PE Builds)  
> **Architecture:** 32-bit x86 Pure-C Dynamic PE Binary Patching + Modular Sidecar DLLs + Native Linux `x86_64`, Android (`arm64-v8a` / `x86_64`), macOS (`arm64` / `x86_64`), & iOS (`arm64`) Runtime (`ZC_AOT_BUNDLE_VERSION = 7`)  
> **Project Scope:** Lightweight Core Engine Framework for Zuma Deluxe Modding  
> **Developer:** [Rizky Bayuu](https://github.com/rizkybayuu)  
> **Full Edition:** [ZuCompleluxe (Full Edition)](https://github.com/rizkybayuu/ZuCompleluxe)  
> **Repositories:** [GitHub](https://github.com/rizkybayuu/ZuCompleluxe-lite) | [GitLab](https://gitlab.com/rizkybayuu/ZuCompleluxe-lite)  
> **Website:** [rizkybayuu.github.io/projects/ZuCompleluxe](https://rizkybayuu.github.io/projects/ZuCompleluxe)  
> **Community Discord:** [discord.gg/8cgTdExQUJ](https://discord.gg/8cgTdExQUJ)  
> **License:** [![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE.md) [GPLv3 License (with Interoperability Exception)](LICENSE.md)  
> **Changelog:** [CHANGELOG.md](CHANGELOG.md)

**ZuCompleluxe Lite** is the official lightweight edition of the ZuCompleluxe reverse-engineering and modding framework for *Zuma Deluxe* (v1.0.0.1). Across **Windows (`XP SP3+`, x86/x64)**, **Linux (`x86_64` `.AppImage` / `.tar.gz`)**, **Android (`8.0+`, API 26+, `arm64-v8a` + `x86_64` Unified Single-APK)**, **macOS (`10.9+` Intel / `11.0+` Apple Silicon, `.app`)**, and **iOS / iPadOS (`13.0+`, `arm64` `.ipa`)**, it delivers **20 active modular sidecar DLLs**—the pre-launch integrity gatekeeper (`zumadllchecker.dll`), 12-ball color expansion (`zumaextracolor.dll`), dynamic 2-layer unbounded color ramp (`zumacolorramp.dll`), multi-path curve engine `4..10` (`zumaextracurve.dll`), Gauntlet custom map/skin subsystem (`zumacustommap.dll`), developer credits mod (`zumacplxcredit.dll`), developer testing kit (`zumatestingkit.dll`), display driver with F11 & Options fullscreen (`zumadisplay.dll`), arbitrary custom resolution engine (`zumareshandler.dll`), unified Priority `0..20` layer & Earthquake Bake engine (`zumapriority.dll`), standalone 33 Affinity blend modes engine (`zumablends.dll`), curve engine & portal teleportation driver (`zumapathattr.dll`), extended in-game Options dialog sidecar (`zumaextraoption.dll`), high-contrast glowing colorblind symbol overlay sidecar (`zumacolorblind.dll`), parameterized level variant/skin engine (`zumaextraskin.dll`), relative level asset path resolver (`zumacustompath.dll`), cross-platform crash/error reporter (`zumaerrorreport.dll`), Achievement & Reward Trophy system (`zumaachievement.dll`), multi-mode Adventure selector (`zumaextraadv.dll`), and delayed loading-screen tips popup (`zumapopup.dll`)—while keeping WebP loading/playback, stacked companion overlays, and hybrid WebP screen transitions (`zumawebploader.dll`, `zumawebpplayer.dll`, `zumaoverlay.dll`, `zumatransition.dll`) exclusive to the Full Edition so Lite remains lightweight with zero `libwebp` dependencies.

This framework represents the foundational engine layer (**v0.9.3**) engineered specifically to power **Zuma Compleluxe**—an upcoming, highly ambitious total conversion mod currently in active development.

> [!NOTE]
> **Full Edition Status & Full vs Lite Difference:**  
> Starting with **`v0.8.2`**, the **Full Edition** ([ZuCompleluxe](https://github.com/rizkybayuu/ZuCompleluxe)) is **no longer private** and is now publicly open-source on GitHub and GitLab alongside **Lite Edition**. Both editions remain separate because Full Edition ships heavy animated WebP backgrounds, stacked overlays, hybrid WebP screen transitions, and animated WebP Full-Game assets (`~145 MB`), whereas **Lite Edition** omits animated WebP and `libwebp` to stay lightweight and compact (`~32-52 MB`).

---

## Supported Operating Systems & Platform Compatibility

| Platform | Supported OS Versions | CPU / ABI & Binary Packaging | Runtime Engine & Key Requirements |
| :--- | :--- | :--- | :--- |
| **Windows** | **Windows XP SP3+** (XP SP3 and newer, 32-bit & 64-bit editions) | **32-bit x86** native (`x64` supported via WoW64); `ZuCompleluxe-lite.exe` + 20 `modules\*.dll` (`PE Subsystem 5.1`, `-march=i686 -mno-sse -mno-sse2 -mstackrealign`) | Native Win32 PE execution with CPUID-dispatched SSE2 + pre-SSE2 scalar fallback, zero Vista+ static imports, zero `libwebp`, on-demand UAC (`asInvoker`), and zero Windows Registry writes (`properties/zucomplexconf.ini`). |
| **Linux** | Modern **`x86_64` glibc distributions** (Ubuntu, Debian, Fedora, Arch, Void Linux, SteamOS, etc.) | **`x86_64`** (`ZuCompleluxe-lite.AppImage` or `ZuCompleluxe-lite-v0.9.3-linux-x86_64-64bit.tar.gz`) | Native **Patch-Time AOT ELF64** (`libzuma_aot.so`) + SDL2 / OpenGL ES 2.0 / GL 2.1 (`0` Wine, `0` Box64, `0` runtime JIT, `0 libwebp`), OpenMPT audio, and on-demand Auto-Root (`pkexec` / `kdesu`). |
| **Android** | **Android 8.0+** (Oreo and newer, `API 26+`, `targetSdk 34`) | Multi-ABI **`arm64-v8a` + `x86_64`** **Unified Single-APK** (`ZuCompleluxe-lite.apk` inside `ZuCompleluxe-lite-v0.9.3-android-arm64-v8a_x86_64-64bit.zip`), **`16 KB` ELF page-aligned** (Android 15+ compliant) | Native **Patch-Time AOT ELF64** + OpenGL ES 2.0 + OpenMPT/AAudio (`0` nested APKs, `0 REQUEST_INSTALL_PACKAGES`, verified in-app APK download + SHA-256 cert pinning to `Download/ZuCompleluxe/`, `0` Wine/Box64, `0` RWX, `0 libwebp`). Requires `MANAGE_EXTERNAL_STORAGE` to patch user-owned external game folders. |
| **macOS** | **Intel `x86_64`:** **OS X 10.9 Mavericks** (`10.14.6` live-verified)<br>**Apple Silicon `arm64`:** **macOS 11.0 Big Sur** (up to **macOS 15 / 26**) | **`x86_64`**, **`arm64`**, or **Universal (`arm64;x86_64`)** `.app` / `ZuCompleluxe-lite-v0.9.3-macos-<arch>-64bit.tar.gz` | Native Cocoa bridge + SDL2 / OpenGL 2.1 + `.zcaot` (`MAP_JIT` on `arm64`) + OpenMPT/SDL2 audio; self-contained `Contents/Frameworks/`, zero `libwebp`. |
| **iOS & iPadOS** | **iOS / iPadOS 13.0** (`MinimumOSVersion 13.0`, up to **iOS / iPadOS 18 / 26**) | **`arm64`** unsigned/sideloadable `.ipa` (`ZuCompleluxe-lite-v0.9.3-ios-arm64-64bit.ipa`) | Unified UIKit / OpenGL ES 2.0 (`CAEAGLLayer`) / CoreAudio (`MixWithOthers`) + Game Mode flags + `UIDocumentPickerViewController` bookmarks, zero `libwebp`. |

> **Supported Retail *Zuma Deluxe* Builds:** *Zuma Deluxe* v1.0.0.1 across **GameHouse** (with or without `zumares.dll`), **PopCap Retail**, **Steam**, **RealArcade**, and **UPX-packed** executables.

---

## Core Architecture & Engineering Philosophy

The Lite framework is built upon four core reverse-engineering pillars:

### 1. `Zuma.exe`-Exclusive Binary Patching & `modules\` Isolation
Modifications are isolated cleanly from vanilla game files:
- **Exclusive Executable Modifications**: All engine modifications, hook stubs, and feature extensions are concentrated 100% within `Zuma.exe` through native PE section injection (`.zdata`, `.zldr`, `.zcol`, `.zep`, `.zep2`, `.zcm`, `.zcc`, `.ztk`, `.zprio`, `.zres`, plus `.png -> .jpg -> .gif` ImageLib hierarchy swap).
- **Dedicated `modules\` Subdirectory**: All 20 active modular sidecar DLLs (`zumadllchecker.dll`, `zumaextracolor.dll`, `zumacolorramp.dll`, `zumaextracurve.dll`, `zumapriority.dll`, `zumablends.dll`, `zumacustommap.dll`, `zumacplxcredit.dll`, `zumatestingkit.dll`, `zumadisplay.dll`, `zumareshandler.dll`, `zumapathattr.dll`, `zumaextraoption.dll`, `zumacolorblind.dll`, `zumaerrorreport.dll`, `zumaextraskin.dll`, `zumacustompath.dll`, `zumaachievement.dll`, `zumaextraadv.dll`, `zumapopup.dll`) are housed inside `modules\` to keep the root game directory clean, while original vanilla files are backed up automatically to `bak\`.
- **Untouched Commercial Dependencies**: Third-party commercial retail dependencies—including `bass.dll` (Un4seen audio engine) and optional `zumares.dll` (GameHouse DRM handshake, when present)—remain 100% untouched vanilla. When `zumares.dll` is absent (PopCap retail, Steam, RealArcade, or standalone GameHouse executables), `ZuCompleluxe Lite` automatically strips `zumares.dll` + `GARR`-scoped thunks and adapts the GameHouse wrapper directly to `OEP_CRT` so `zumares.dll` is never required at launch.

### 2. Mandatory Gatekeeper (`zumadllchecker.dll`) & Pre-Launch Diagnostics
Unlike the 19 optional feature and diagnostic sidecars, `modules\zumadllchecker.dll` is a **strictly binding dependency**:
- **Hard Gatekeeper Enforcement in `.zldr` (`0x0058C000`)**: Before loading any optional feature modules or executing game code, `.zldr` enforces `modules\zumadllchecker.dll`. If `zumadllchecker.dll` is missing or fails to load, `Zuma.exe` displays a modal error dialog and immediately terminates via `ExitProcess(1)`.
- **Dynamic PE Version Metadata Extraction**: Reads `ProductName`, `CompanyName`, `FileVersion`, `SpecialBuild`, and `FileName` dynamically from `Zuma.exe`'s Win32 PE Version Resource (`VS_FIXEDFILEINFO` and `\VarFileInfo\Translation`) with zero hardcoded game strings.
- **Classic Adaptive Diagnostic Dialog**: Displays game metadata, patch version (`ZuCompleluxe v0.9.3 Lite`), developer link (**Rizky Bayuu** + clickable GitHub & GitLab vector icons), license (`GPLv3 License`), aspect ratio, resolution, and real-time presence checks for all 20 active sidecars (and `[OMITTED]` status for the 4 WebP/overlay/transition modules across 24 rows) in `modules\`, synced 3-way with `ZuCompleluxe-lite` & `zumaextraoption.dll` in `properties/zucomplexconf.ini` across Windows, Linux, macOS, Android, and iOS.

### 3. 100% Independent & Optional Feature Sidecars (Zero-Dependency Graceful Degradation)
Every feature sidecar DLL in ZuCompleluxe Lite is completely optional and independent:
- **Dynamic Runtime Sidecar Loader (`.zldr`)**: `DataDirectory[1]` (Import Directory) preserves only valid vanilla DLL descriptors (omitting `zumares.dll` and `GARR`-scoped thunks when bypassing a missing `zumares.dll`) so the Windows PE loader never aborts startup if optional feature sidecars or `zumares.dll` are removed. At startup (after `zumadllchecker.dll` approval), `.zldr` dynamically loads present feature DLLs from `modules\` via `LoadLibraryA` and populates `.zdata` IAT slots via `GetProcAddress` before transferring execution cleanly to the `GARR` stub or `OEP_CRT`.
- **Airtight Per-Hook IAT Fallbacks**: Every code cave across `.zcm`, `.zcc`, `.ztk`, and `.zprio` performs a null-check on its `.zdata` IAT pointer before calling into any sidecar:
  - **Missing `zumacustommap.dll`**: Gauntlet mode falls back to the 12 vanilla stages and standard level pickers.
  - **Missing `zumacplxcredit.dll`**: Credits roll falls back to the vanilla credit table (`0x00503A08` / `0x0054948C`) and standard fonts.
  - **Missing `zumatestingkit.dll`**: User profile dialog, stage unlocking, Gauntlet defaults, Help screen, and button rendering run as pure vanilla.
  - **Missing `zumareshandler.dll`**: Asset loading automatically falls back to standard `images/`.
  - **Omitted/unchecked `zumawebpplayer.dll` or `zumacolorblind.dll` (`zumaextraoption.dll`)**: Because `zumawebpplayer.dll` is omitted in Lite Edition (or if `zumacolorblind.dll` is unchecked in `zumadllchecker.dll`), that row's checkbox in the in-game `Options` dialog locks non-clickable (`mMouseVisible=0`, `mDisabled=1`), preserves its stored `true`/`false` state in `properties/zucomplexconf.ini` (`[ExtraOptions]`), and renders dynamically in stone-gray opacity matching `DialogButtonLocked.jpg`. Meanwhile `3-D Visual Acceleration` remains active and powered locally by `zumaextraoption.dll`.
  - **Missing `zumaextraoption.dll` / `zumacolorblind.dll`**: `OptionsDialog` reverts to vanilla `"3-D Hardware Acceleration"` + 3 checkboxes cleanly, and balls/dots render without high-contrast glowing symbol overlays.
  - **Missing `zumaerrorreport.dll`**: Fatal runtime exceptions fall back to PopCap's standard Win32 crash handler without generating the interactive Hybrid Clay report or `<game_dir>/crash.txt` dump.
  - **Missing `zumaextraskin.dll`**: Conditional `when="..."` elements default to base/`none` behavior (ignored cleanly by vanilla `LevelParser`), `<StageProgression var1..var13>` attributes are ignored, and Gauntlet displays standard maps without skin selection.
  - **Missing `zumacustompath.dll`**: Level asset paths use Zuma's stock directory resolution without relative `./` / `../` / `dir="..."` path rewriting.
  - **Missing `zumacolorramp.dll`**: `zumaextracolor.dll` falls back cleanly to static per-stage `ZEC_NumColors` assignment with vanilla clump density and static curve settings.
  - **Missing `zumaachievement.dll`**: The Achievement & Reward Trophy overlay, trophy card export, and progression triggers are skipped cleanly with zero impact on core gameplay.
  - **Missing `zumaextraadv.dll`**: Adventure mode defaults to the standard single `<StageProgression>` chain cleanly without multi-mode `<AdventureMode>` switching.
  - **Missing `zumapopup.dll`**: Loading screens run directly without the delayed tips popup or `? TIPS` corner pill.

### 4. Semantic Unique Attributes over Rigid Hardcoded Addresses (AOB Signature Scanning)
ZuCompleluxe replaces static address patching with **Dynamic AOB (Array of Bytes) & Capstone Structural Scanning**:
- **Semantic Instruction Fingerprinting**: The patcher scans raw `.text` opcodes using semantic instruction fingerprints (allocation calls, register swap sequences, unique struct displacements such as `[esi + 0x5C]`) rather than static addresses.
- **In-Place Unique Attribute Modification**: All coordinate modifications, viewport margins, and clip rects are resolved dynamically at load time with zero hardcoded RVAs.

---

## Key Features

- **Native Standalone Executable & Modernized Clay UI (`ZuCompleluxe-lite.exe`)**:
  - Pure C99 Win32 desktop executable with zero external Python, Pip, or embedded retail PE template dependencies.
  - Powered by the `nicbarker/clay` high-performance UI layout engine with custom double-buffered GDI rendering, zlib-compressed `.zdll` resources, and valid PE timestamps/checksums for clean antivirus compatibility.
  - Pure-C dynamic PE patching engine (`zc_pe_upx`, `zc_x86`, `zc_site_resolver`, `zc_pe_stages`, `zc_pe_stages_ext`) that unpacks UPX binaries in-RAM (`NRV2B`/`NRV2D`/`NRV2E`/`LZMA`), resolves engine sites dynamically from the user's `bak\Zuma.exe`, and adaptively handles GameHouse (with or without `zumares.dll`), PopCap, Steam, and RealArcade builds.
  - Typographic integration: embedded Atkinson Hyperlegible (regular/bold) for interface text and JetBrains Mono (regular/bold) for numeric inputs and diagnostic logs.
  - Native Windows DWM theming: automatic light/dark mode adaptation with Windows 11 rounded window corners (`DWMWCP_ROUNDSMALL`), border color synchronization, and owner-drawn menus matching ZuPather styling with 0px discrepancy.
  - Dual segmented operational modes:
    - **Full-Game Mode**: Turnkey `1200x675` HD (16:9) modded experience featuring 20 reconstructed levels (`spiral`..`overunder` across Stages 1–12, including *Celestial Serpent* in Slots `3-5`, `6-5`, `9-5`, `12-5` and *Sun Monolith* in Slots `6-6`, `9-6`, `12-6`), Stage 1-6 signature level (`tzompantli`), `assets/full-game/imagescustomres/` UI & Main Menu overrides (`loadingscreen.png` & `mmscreen.png` static PNG fallbacks resolved via native `.png -> .jpg -> .gif` order without `zumawebploader.dll`, `mmbutton.png`, `mmbutton_trigger.jpg`, `mmmoregamesbutton.png` (`ABOUT`), `mmquitbutton.png`, `loaderbar.jpg`, `_loaderbar.jpg`), `assets/full-game/properties/layout.xml`, adaptive **Option-A + 2-domain** non-destructive conflict & native-alpha underscore mask backups (`bak/<domain>/`, `bak/images/`, `bak/.fullgame_deployed`), and locked Lite core dependencies.
    - **Patch-Only Mode**: Customizable modding mode defaulting to `640x480` vanilla with selectable resolution presets, custom `W x H` inputs, and granular Lite component toggles.
  - **Resizable Adaptive Clay UI, Preferences, Presets & Public Auto-Updater**: Free window resizing down to `640x560` with automatic single-column / two-column card reflow, adaptive inline-below submenu expansion (`View -> Theme`, `Help -> Auto-Update`) when narrow/portrait menus would clip right flyouts, `DIAGNOSTIC CONSOLE` 2D scrolling + `Copy` / `Clear` actions, independent **Preferences** & **Patch Presets** dialogs, unauthenticated dual-provider public GitHub & GitLab Releases failover (`GitHub -> GitLab`), one-click game folder restoration, and full CLI headless automation (`--cli`, `--patch-only`, `--full-game`, `--dir`, `--exe`, `--comp-mask`, `--log-file`, `-y`, `--restore`, `--screenshot`).
  - **Live Diagnostic Console, Active Game Safeguards & On-Demand UAC Elevation**: Starts normally as standard user (`asInvoker`, zero automatic UAC at startup); inspects folder/executable write permissions on protected paths (such as `C:\Program Files (x86)\...`), logs an `[ADMIN]` prompt in the Diagnostic Console and requests Windows UAC on demand when clicking **Patch**, **Restore**, or **Launch Game** (streaming elevated output live if approved, or reporting `Administrator privileges were not granted` if cancelled), plus real-time running `Zuma.exe` detection with a **`Quit Game`** control.
- **Arbitrary Custom Resolution Engine (`zumareshandler.dll` & `.zres`)** *(New in v0.5.1)*:
  - Scales all UI coordinates, fonts, and gameplay viewports uniformly to any target resolution `>= 480x320` (e.g. `800x600` SVGA, 1080p, 1440p, 4K, 21:9 Ultrawide).
  - Letterboxed aspect-ratio fit: `scale = min(W/640, H/480)` with symmetric `X_offset`/`Y_offset` pillarbox margins.
  - Repositions 20+ screens with zero hardcoded virtual addresses (with `EnsureGraphicsFns()` guards for Gauntlet thumbnails and `zhu_find_pattern_on_disk` fallback).
  - Generates scaled visual assets into `imagescustomres/` via Bicubic interpolation with `.png -> .jpg -> .gif` ImageLib resolution precedence and automatic fallback to `images/`.
- **Borderless Fullscreen Mode & F11 Toggle (`zumadisplay.dll`)** *(New in v0.5.1)*:
  - Press **F11** (or **Alt+Enter**) during gameplay to toggle between windowed and borderless fullscreen without restarting the game.
  - **3D Acceleration 100% Preserved**: Hardware 3D acceleration is strictly preserved across fullscreen toggles.
  - Procedural 3-theme `images/outscreen.jpg` brick border fill (`480x160` Perlin masonry tiles) for letterbox/pillarbox margins.
  - Pixel-exact mouse coordinate remapping through `ScreenToClient` and `ClientToScreen` hooks.
- **Modernized True 32-bit ARGB GPU Hardware Cursors (`HCURSOR`)** *(New in v0.5.1)*:
  - Replaced legacy 2003 DirectDraw software cursor surface blits (`DDInterface::DrawCursor` & 10ms thread polling) with native Win32 hardware `HCURSOR`s.
  - Silenced `DDInterface::SetCursorPos` to eliminate DirectDraw critical section contention.
  - Completely eliminates cursor movement lag and top-right ghost cursor artifacts in fullscreen.
- **Pre-Launch Module & Dependency Checker (`zumadllchecker.dll`)**:
  - Mandatory gatekeeper dialog executed prior to engine initialization, powered by `nicbarker/clay` (`src/app/clay.h` v0.14) declarative flexbox auto-layout (`ZDC_BuildClayLayout`, `ZDC_RenderClayCommandsGdi`) with dynamic window height calculation (`656px` width fitting all 24 listed rows — 20 active + 4 omitted — cleanly inside their groupboxes with zero bottom-border clipping), uniform `92px` key-value label columns across `Game & Patch Information`, and word-wrapped descriptions and footer tips.
  - Official handcrafted 6 extra sphere sprite sheets selector (**Official** vs **Legacy**) for 12-ball color expansion (`zumaextracolor.dll`) + dynamic curve 4..10 track expansion (`zumaextrapath.dll`) and Official `OfficialSpheres` preset selection.
  - Dynamically queries PE version resources alongside `ZuCompleluxe v0.9.3 Lite` metadata, `GPLv3 License` notice, and clickable GitHub/GitLab vector icons beside [Rizky Bayuu](https://github.com/rizkybayuu).
  - Verifies presence and health of all 20 active sidecars (and marks only the 4 WebP/overlay/transition modules as `[OMITTED]`) in `modules\` with interactive checkbox toggles synced 3-way via `properties/zucomplexconf.ini`.
- **Cross-Platform Crash & Error Reporter (`zumaerrorreport.dll`, `zuma_linux_error_ui.c`, `ZumaRunnerActivity.java`)**:
  - Replaces legacy PopCap Win32 SEH / `MessageBoxA` fatal crash popups with an adaptive Light/Dark Hybrid dialog sharing `zumadllchecker.dll`'s outer chrome (GroupBoxes, Checker buttons, balanced `Crash & Fault Summary`) and a 1:1 `DIAGNOSTIC CONSOLE` inner viewport (`JetBrains Mono` 12px, syntax-colored lines, 6px vertical right & horizontal bottom scrollbars with mouse-wheel and 2D click/touch-drag panning).
  - Automatically writes diagnostics to `<game_dir>/crash.txt` and provides **Copy Report**, **Report on GitHub**, **Report on GitLab**, and **Close** buttons across Windows, Linux, and Android.
- **Adaptive 3-D Visual Acceleration & Extended In-Game Options (`zumaextraoption.dll`, `src/zuma_rotator.h`)**:
  - Upgrades PopCap's legacy `"3-D Hardware Acceleration"` option (ID 4) to adaptive **`"3-D Visual Acceleration"`** (`[ExtraOptions] Visual3D=1` default ON): keeps DirectDraw safely in fast 32-bit/16-bit system RAM canvas (`mIs3D=0`) — eliminating Direct3D 7 `Test3D` >4 GB VRAM overflows, single-pixel alpha errors, `HKLM` permission failures, and WDDM lock stalls — while hooking `DDImage::BltRotated`, `MemoryImage::BltRotated`, `SexyAppBase::Is3DAccelerated` (caller-scoped), and `Gun::DrawScaled` with a CPUID-dispatched **SSE2 + pre-SSE2 scalar fixed-point 2x2 bilinear renderer** (supporting RGBA colorize tinting, `DRAWMODE_ADDITIVE` glow, rolling 50-frame balls, ball/coin shadows, powerup glow, bomb float coords, explosion rotation, skull rotation, floating text filtering, spinning menu sunbursts, and scaled+rotated frog zoom).
  - Extends `Zuma.exe`'s in-game `Options` dialog directly below `3-D Visual Acceleration` with **`Animated WebP`** and **`Colorblind Mode`** synced to `[ExtraOptions]` in `properties/zucomplexconf.ini`.
  - Since `zumawebpplayer.dll` is omitted in Lite Edition (and whenever `zumacolorblind.dll` is unchecked in `zumadllchecker.dll`), its Options checkbox is non-clickable, strictly preserves its saved `true`/`false` state in `zucomplexconf.ini`, and renders a dynamic in-memory stone-gray clone of `checkbutton` / `checkboxsliver` / `checkboxcap` matching `DialogButtonLocked.jpg` (zero baked assets in `assets/`).
- **High-Contrast Glowing Colorblind Symbol Overlay Sidecar (`zumacolorblind.dll`, `_baSymbol.jpg`, `_baDotSymbol.jpg`)**:
  - Preserves original full PopCap ball and frog `baDotz` colors untouched while loading PopCap alpha-image resources `images/_baSymbol.jpg` (`384x32`, 12x `32x32`) and `images/_baDotSymbol.jpg` (`180x15`, 12x `15x15`) once in-memory and pre-baking 6 uncolorized 32-bit ARGB sheets: natural un-thickened linear alpha cores framed by a tight pure-black outline (`0,0,0`) + color-matched soft outer shadow (`DRAWMODE_NORMAL`), dual-scale 2D Gaussian color-matched additive neon glow (`DRAWMODE_ADDITIVE`), radial center-faded powerup sheets so Bomb/Slow/Backwards/Accuracy icons stay sharp alongside the outlined glowing emblem, and crisp `15x15` `baDotz` sheets. Draws symbols over track balls, flying shot bullets, powerup balls, the frog mouth ball (rendered above `FrogBodyTop` in `Gun::Draw`), and back-dot indicators (rotated in 3D HW mode, upright in 2D software mode).
- **Native Linux & Android Compatibility Ports (`ZuCompleluxe-lite.AppImage` & Unified Single-APK `ZuCompleluxe-lite.apk`)**:
  - **Patch-Time AOT ELF64 Binary Translator, Unique-Attribute Resolver & Pure-C Native Runtime (`compat/native_runtime/`, `ZC_AOT_BUNDLE_VERSION = 7`)**: Executes retail `Zuma.exe` from any retail/publisher release alongside all 20 Lite sidecars natively on **Linux `x86_64`**, **Android 8.0+ (`arm64-v8a` + `x86_64`, API 26+, `16 KB` page-aligned Unified Single-APK)**, **macOS (`10.9+` Intel / `11.0+` Apple Silicon)**, and **iOS / iPadOS (`13.0+`, `arm64`)** with separated sidecar `ImageBase` addresses (`0` overlaps), `DDImage` blitter acceleration, ARM64 NEON `pal8` paths, GLES `.bgr` shader swizzle + double-buffered swap, Android ADPF `APerformanceHintManager` (API 33+), Game Mode / streaming parity, synchronous 5-OS crash catcher, and zero Wine, Box64, external emulators, runtime JIT (`0 RWX` on Android/Linux), or `libwebp` linkage.
- **Gauntlet Custom Map Subsystem (`zumacustommap.dll` & `.zcm`)**:
  - Automatically discovers custom maps defined in `levels/levels.xml` outside of Adventure `StageProgression` (up to 256 custom maps) and adds them to the Gauntlet carousel.
  - Enforces a 3-tier Gauntlet thumbnail lookup priority (`levels/perm_thumbnails/` -> `levels/zupather_thumbnails/` -> `levels/cached_thumbnails/`) via `hk_GetLevelThumbnail` in `zumareshandler.dll`, enhances `hk_cached_thumbnail_scale` with priority-aware `<Sprite>` / `<Cutout>` (`pri=0..9`) and rotated skull compositing, and bundles 21 pre-rendered `320x240` full-composite `.jpg` thumbnails under `assets/full-game/levels/perm_thumbnails/`.
- **Developer Testing Kit (`zumatestingkit.dll` & `.ztk`)**:
  - Activated exclusively when `zumatest.log` exists in the game folder; completely inert during normal play.
  - Injects virtual user profile **`DevTester`**, unlocks all 12 Adventure stages, all Gauntlet maps at **Sun God** rank, Secret Temple 5 & Door 5 ("The Void"), Middle Mouse Button instant win cheat, and custom DevTester Guide.
- **Standalone Interactive Developer Credits (`zumacplxcredit.dll` & `.zcc`)**:
  - Extended developer credits roll (`69` total entries: `ZuCompleluxe Project`, `zumacompleluxelogo.png` banner, `Rizky Bayuu "Lamp?x"`, `RizyDr "OrbSlingers/MUZ"` / Mr Update Zuma for 2D Concept Art, UI Art, Music & Sound Design, `JCB Game Studios`, tutorial author `exavity` + interactive `Tutorial` button, Beta Testers, and Special Thanks) with side-by-side interactive **`GitHub`** & **`GitLab`** buttons opening [ZuCompleluxe-lite](https://github.com/rizkybayuu/ZuCompleluxe-lite) / GitLab via `ShellExecuteA` in Lite Edition.

- **Priority `0..20` Layer, Earthquake Bake & 33 Affinity Blend Modes (`zumapriority.dll`, `zumablends.dll` & `.zprio`)**:
  - Split monolithic `zumapriolayer.dll` into two standalone hybrid DLLs using shared `src/zuma_hook_util.h`:
    - **`zumapriority.dll`**: Manages unified Priority `0..20` (`ZPR_PRI_MIN..ZPR_PRI_MAX`) across XML `<Sprite>` / `<Cutout>`, Stage Completion Earthquake Bake (State 5 whole-board snapshot onto `MemoryImage`), and extended curve ball/shadow/sparkle pools cleanly separated from vanilla PopCap `0..4` limits.
    - **`zumablends.dll`**: Standalone **33 Affinity blend modes** engine (`docs/blend_modes_specification.md`) across Normal, Darken (Multiply, Color Burn, Linear Burn, Darker Color), Lighten (Screen, Color Dodge, Add, Lighter Color), Contrast (Overlay, Soft Light, Hard Light, Vivid Light, Linear Light, Pin Light, Hard Mix), Comparative (Difference, Exclusion, Subtract, Divide), Component, Specialized, and Erase categories using hybrid acceleration: native D3D7 1-pass/2-pass hardware render-state blending (`ZBL_HwBlendHook` + 8-slot LRU `DDImage*` cache) for `HardLight`, `Multiply`, and `Screen` when `is_3d == 1`, automatic runtime **128-bit SSE2 SIMD** vectorization when locking surfaces (`is_3d == 0` or fallback), and exact 32-bit `DDImage::Lock` / `Unlock` compositing for all remaining modes.
- **Universal XML UI Layout Configuration Engine (`properties/layout.xml`, `src/zrh_layout.c`, `src/zrh_layout.h`)**:
  - Extracted over 16 distinct UI coordinate blocks into user-editable `properties/layout.xml`.
  - Dynamic aspect-ratio adaptation engine: all elements defined in canonical PopCap 640x480 space and mapped with sub-pixel precision across ANY aspect ratio (4:3, 3:2, 16:9, 16:10, 21:9).
  - Configurable UI modules include Adventure Map Temples (Temple 1..5, Middle), Doors (0..12 with separate `doorX/doorY` and `frogX/frogY`), navigation buttons, labels & stats, practice/survival carousel, score banner, lives banner, HUD menubar margins, dialogs, and DevHelpScreen.
  - Supports `visible="true|false"` per-element toggling across `40` layout elements (`12` MainMenu, `13` Adventure, `10` Gauntlet, `5` MoreGames), `<MainMenu space="1200x675">` canvas-space projection, `<CompositeButton>` + pixel trigger-mask hit testing (`MM_BUTTON` / `MM_BUTTON_TRIGGER` in `properties/resources_extra.xml`), and adaptive native-alpha legacy mask suppression (`zumareshandler.dll`).
  - Automated self-generating `layout.xml` template fallback built into the native C99 asset patcher.
- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`, `docs/layout_specification.md`)**:
  - Full granular control over previously hardcoded UI elements: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, `<LevelBanner>`, `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`, `<Sun>`, `<MMSun>`, `<EyeRay1>`, `<EyeRay2>`, `<DontShowCheckbox>`, `<DoneBtn>`, `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

- **Curve Engine & Portal Teleportation Driver (`zumapathattr.dll`)** *(Introduced as `zumateleport.dll` in v0.6.2, evolved and consolidated into `zumapathattr.dll` in v0.7)*:
  - Dynamically restores PopCap's native float32 Curve Version 1 waypoint reader by patching the in-memory version comparison typo (`[ebp-18h]+14h` vs global).
  - Integrates the unconstrained float32 waypoint trailer reader (`ZPV1`), enabling lossless, sub-pixel path fidelity without 8-bit integer truncation.
  - Implements an explicit teleport snap hook inside `WayPointMgr::SetWayPoint` (`cmp byte ptr [edi+0x22], 0`) that instantly snaps balls across portal jump coordinates in a single frame with zero magic distance thresholds.
  - Pre-computes portal-safe perpendicular vectors and smoothed ball rotation angles across the `[i-10 .. i+11]` portal boundary window, preventing rotation contamination from cross-screen chords and ensuring uninitialized rotation never occurs.
  - 100% dynamic AOB pattern scanning (`zuma_hook_util.h`) with zero hardcoded virtual addresses, providing seamless fallback to vanilla Zuma mechanics when the DLL is absent. (Priority `0..20` layer management now lives cleanly in `zumapriority.dll`.)
- **Loading-Screen Tips Popup (`zumapopup.dll`)**:
  - Delayed 9-slice loading-screen tips popup (`<LoadingPopup>` in `properties/layout.xml`) with randomized tips, hover-pause, `<` / `>` / `X` controls, gold countdown bar, and a collapsible `? TIPS` Cancun pill on both 4:3 and widescreen displays.
- **Achievements, Reward Trophies & Multi-Mode Adventure (`zumaachievement.dll`, `zumaextraadv.dll`)**:
  - In-game Achievement & Trophy system with custom reward frog skins/VFX/profile titles, trophy card export, and multi-mode `<AdventureMode>` selector (`<StageProgression>`, `<StageProgression2>`, etc.); documented in [docs/achievement_system_specification.md](docs/achievement_system_specification.md).
- **Streaming Stability, Game Mode & 5-OS Native Crash Catcher**:
  - Screen recording and Discord streaming stability (no `singleTask` hijack, `FLAG_KEEP_SCREEN_ON`, EGL swap recovery, `AAUDIO_ALLOW_CAPTURE_BY_ALL`, iOS `MixWithOthers`), Android/iOS Game Mode, `WayPointMgr::CalcPerp` crash guard (`0x004074B4`), and synchronous fault capture across Android (`libsigchain`-safe -> `crash.txt` + `showErrorReportDialog`) and iOS (`UIAlertController`).

---

## Repository Structure

```text
ZuCompleluxe-lite/
├── builder/                     # Pure-C asset/sidecar build helpers (zero libwebp / zero Python)
│   ├── zc_fullgame_gen.c        # Adaptive pure-C assets/full-game/ scanner & Lite WebP->PNG converter
│   └── zc_zdll_pack.c           # Deflate .zdll sidecar bundler & PE timestamp/checksum stamper
├── assets/
│   ├── patch-only/              # Engine & UI assets used by Patch-Only and as base layer
│   │   ├── images/              # Handcrafted spheres, colorblind sheets (_baSymbol.jpg / _baDotSymbol.jpg), menubar tiles, outscreen.jpg & Temple 5 / DevTester media
│   │   └── properties/          # User-editable UI layout configuration
│   │       └── layout.xml       # Universal XML layout specification for all aspect ratios
│   └── full-game/               # Adaptive Turnkey Full-Game content (auto-scanned by domain)
│       ├── imagescustomres/     # loadingscreen.png, mmscreen.png (PNG fallbacks), mmbutton.png, mmbutton_trigger.jpg, mmmoregamesbutton.png, mmquitbutton.png, loaderbar.jpg, _loaderbar.jpg
│       ├── levels/              # 20 reconstructed levels (incl. serpents, overunder) + tzompantli + dummy, 21 perm_thumbnails & levels.xml
│       └── properties/          # Full-Game layout.xml overrides (visible="false" for 2D elements & <CompositeButton>)
├── docs/                        # Reverse engineering audits, memory maps, signing & porting specs
│   ├── ANDROID_COMPAT_BLUEPRINT_AND_HANDOFF.md # Android native runtime blueprint & Multi-ABI roadmap
│   ├── LINUX_COMPAT_BLUEPRINT_AND_HANDOFF.md   # Linux x86_64 AppImage GUI, CLI, Runner & Auto-Root blueprint
│   ├── SIGNING_AND_TRUST.md     # GitLab CI code signing, OS trust & binary verification guide
│   ├── achievement_system_specification.md # Achievements, rewards, trophies & unlock specification
│   ├── achievement_system_roadmap.md # Achievement, reward & story integration roadmap (zumaachievement.dll)
│   ├── blend_modes_specification.md # Complete mathematical & technical specification for 33 Affinity blend modes
│   ├── cached_thumbnail_and_skull_rotation.md
│   ├── credits_system.md
│   ├── custom_resolution_system.md
│   ├── layout_specification.md  # Universal aspect-ratio XML layout engine architecture & schema
│   ├── level_progression_roadmap.md # Stage 1-13 progression design (unique maps & Solar System Stage 13)
│   ├── map_audit.md
│   ├── map_curve.md
│   ├── map_curvecreate.md
│   ├── map_leveldesc.md
│   ├── map_limits.md
│   ├── map_loader.md
│   ├── map_loops.md
│   ├── repositioning_and_coordinate_spaces.md
│   ├── sidecar_dll_overview.md
│   ├── toolchain_and_dll.md
│   ├── unique_attributes_and_signatures.md
│   ├── UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md # Granular control guide for all extended and unmapped UI elements
│   ├── ZUMA_ENGINE_MECHANICS_AND_ZUPATHER_INTEGRATION_GUIDE.md # Cross-project integration guide with ZuPather
│   └── ZUMA_EXE_DEEP_TRACE_AND_LAYOUT_SPECIFICATION.md # Deep assembly trace of 134 native Zuma UI elements
├── cmake/                       # CMake module helpers
│   └── sources.cmake            # Explicit C99 source and header manifest
├── res/                         # Lite icon, manifest, embedded fonts & zucompleluxe_lite.rc
├── src/                         # C source files for the 20 active Lite sidecar DLLs & standalone GUI app
│   ├── app/                     # Standalone C99 Win32 / Clay UI patcher frontend sources
│   ├── zuma_abi.h               # Shared VC70/VC80 edition bias & pre-resolved .zabi header definitions
│   ├── zuma_conf_path.h         # Shared protected-folder zucomplexconf.ini resolver (%LOCALAPPDATA% / POSIX fallback)
│   ├── zuma_hook_util.h         # Shared AOB scanner, on-disk baseline fallback & trampoline utilities
│   ├── zuma_portable_reg.h      # Early ADVAPI32 Registry IAT hook persisting PopCap keys in zucomplexconf.ini
│   ├── zuma_rotator.h           # CPUID-dispatched SSE2 + fixed-point 2x2 bilinear rotated+scaled blitter
│   ├── zumadllchecker.dll.c     # Mandatory pre-launch gatekeeper, PE metadata reader & dependency UI
│   ├── zumaerrorreport.c / .h / .def # Cross-platform Hybrid Clay Crash & Error Reporter + crash.txt writer
│   ├── zumaextracolor.dll.c     # 12-ball color progression & PopCap resource tree walker
│   ├── zumacolorramp.c / .h / .def # Dynamic 2-layer unbounded color ramp & RAM balancing engine
│   ├── zumaextracurve.dll.c     # Dynamic curve 4..10, 10-hole HoleMgr & skull priority
│   ├── zumaextraoption.c / .h / .def # Adaptive 3-D Visual Acceleration, OptionsDialog extension, locked checkboxes & INI sync
│   ├── zumacolorblind.c / .h / .def  # Un-thickened alpha + pure-black outline + color-matched glow/shadow symbol engine
│   ├── zumapriority.c / .h / .def # Unified Priority 0..20 layer, curve/ball/sparkle pools & Earthquake Bake
│   ├── zumablends.c / .h / .def # Standalone 33 Affinity blend modes engine (D3D7 GPU + SSE2 SIMD + global alpha)
│   ├── zrh_layout.c / .h        # XML layout parser and coordinate mapping subsystem for zumareshandler
│   ├── zumacplxcredit.dll.c     # Standalone Developer Credits, zumacompleluxelogo.png banner & Tutorial/GitHub buttons
│   ├── zumacustommap.dll.c      # Gauntlet Custom Map discovery, carousel & progression
│   ├── zumatestingkit.dll.c     # Virtual DevTester profile, Temple 5, MMB cheat & DevTester Guide
│   ├── zumadisplay.dll.c        # Display & window driver, F11 borderless fullscreen, GPU hardware cursor
│   ├── zumareshandler.dll.c     # Resolution & viewport handler, screen repositioning, asset redirection
│   ├── zumapathattr.dll.c / .def # Curve Version 1 float32, ZPV1 trailer, portal teleport & clump-aware rolling driver
│   ├── zumaextraskin.c / .h / .def  # Parameterized level variants (<Variant>, var1..13, <SkinSwitcher>, when="...")
│   ├── zumacustompath.c / .h / .def # Relative forward/backward level asset path resolver (./, ../, /, @/)
│   ├── zumaachievement.c / .h / .def # Achievement, reward trophy, skins/VFX & trophy card export engine
│   ├── zumaextraadv.c / .h / .def # Multi-mode <AdventureMode> progression selector
│   └── zumapopup.c / .h / .def   # Delayed 9-slice loading-screen tips popup & ? TIPS pill
├── compat/                      # Cross-platform native compatibility core (AOT ELF64 runtime, Linux AppImage, Android APK, macOS .app & iOS .ipa)
├── build_app_lite.bat           # Standalone Native GUI App Builder (ZuCompleluxe-lite.exe)
├── CMakeLists.txt               # CMake >= 3.20 build configuration (standalone app & 20 Lite sidecar DLLs)
├── SECURITY.md                  # Code signing policy, clean-room provenance & security disclosure
├── .gitattributes               # Line ending normalizations (*.bat eol=crlf)
├── .gitignore                   # Git exclusion rules
├── LICENSE.md                   # Legal notices, GPLv3 license & interop exception
├── CHANGELOG.md                 # Version release history
└── README.md                    # Project documentation
```

---

## Build & Installation Instructions

### Prerequisites
1. **Supported Operating Systems**:
   - **Windows**: **Windows XP SP3+** (`32-bit x86` or `64-bit x64` via WoW64 / `ARM64` via Prism).
   - **Linux**: Modern `x86_64` distributions (`.AppImage` / `.tar.gz`, SDL2 + OpenGL 2.1 / GLES 2.0).
   - **Android**: **Android 8.0+** (`API 26+`, `arm64-v8a` + `x86_64` Unified Single-APK, `16 KB` aligned).
   - **macOS**: **OS X 10.9+** (Intel `x86_64`) / **macOS 11.0+** (Apple Silicon `arm64`, `.app`).
   - **iOS & iPadOS**: **iOS / iPadOS 13.0+** (`arm64` sideloadable `.ipa`).
2. **Authentic *Zuma Deluxe* Game**: A legally owned working installation of *Zuma Deluxe* v1.0.0.1 (GameHouse, PopCap retail, Steam, RealArcade, or UPX-packed retail build).
3. **Zero Runtime Toolchain Setup**:
   - Standalone `ZuCompleluxe-lite.exe`, `ZuCompleluxe-lite.AppImage`, `ZuCompleluxe-lite.apk`, `ZuCompleluxe-lite.app`, and `ZuCompleluxe-lite.ipa` run out-of-the-box with zero Python, Wine, Box64, `libwebp`, or compiler setup.

---

### Recommended: Install via ZuLauncher
For non-destructive isolation (keeping your root *Zuma Deluxe* directory 100% clean Vanilla), install [**ZuLauncher**](https://github.com/rizkybayuu/ZuLauncher/releases) (`v0.2.3+`) on any supported OS, open your *Zuma Deluxe* folder, and use the built-in **ZuCompleluxe Wizard** to install Lite (`20` active DLLs) directly into `extras/`.

---

### Windows Installation & Patching (`Windows XP SP3+`)

> [!TIP]
> **Separate Folder or Directly Inside Your *Zuma Deluxe* Folder — Both Work!**  
> You can extract `ZuCompleluxe-lite-v0.9.3-windows-x86-32bit.zip` into its own separate folder (e.g. `Downloads\ZuCompleluxe-lite\`) **or directly into your *Zuma Deluxe* folder** alongside `Zuma.exe`. Placing `ZuCompleluxe-lite.exe` inside the game folder is completely safe and lets the patcher auto-detect and pre-select that folder immediately on startup!

1. **Close the Game**: Ensure *Zuma Deluxe* (`Zuma.exe`) is completely closed (or use the built-in **`Quit Game`** button inside ZuCompleluxe Lite).
2. **Run `ZuCompleluxe-lite.exe`**:
   - Starts as standard user (`asInvoker`). If your game resides in a protected folder such as `C:\Program Files (x86)\...`, Windows UAC is prompted automatically on demand when clicking **Patch**, **Restore**, **Quit Game**, or **Launch Game**.
3. **Select Your Zuma Deluxe Folder**: Click **Browse...** (defaulting to the current directory or auto-detected folder) and choose the directory containing `Zuma.exe`.
4. **Choose Mode, Resolution & Spheres**:
   - **Full-Game**: Turnkey `1200x675` HD (16:9) deployment with 20 reconstructed levels and static PNG overrides (zero `libwebp`).
   - **Patch-Only**: Custom resolution (`640x480` vanilla, `1200x675`, or any custom `W x H >= 480x320`), **Official** vs **Legacy** 6 extra spheres, and granular Lite component toggles.
5. **Automated Pure-C PE Injection**: Click **Patch Zuma Deluxe**. The patcher backs up your vanilla `Zuma.exe` + manifests (`resources.xml`, `levels.xml`, `baDotz.gif`) into `<ZumaDir>\bak\`, unpacks UPX in-RAM if packed, deploys all **20 active Lite sidecar DLLs** into `<ZumaDir>\modules\`:
   - `modules\zumadllchecker.dll` *(Mandatory Gatekeeper)*
   - `modules\zumaextracolor.dll` *(Optional — 12-Ball Color Pipeline)*
   - `modules\zumacolorramp.dll` *(Optional — Dynamic 2-Layer Unbounded Color Ramp & RAM Balancer)*
   - `modules\zumaextracurve.dll` *(Optional — Multi-Path Curve Engine `4..10`)*
   - `modules\zumacustommap.dll` *(Optional — Gauntlet Custom Maps)*
   - `modules\zumacplxcredit.dll` *(Optional — Developer Credits)*
   - `modules\zumatestingkit.dll` *(Optional — DevTester & Temple 5)*
   - `modules\zumadisplay.dll` *(Optional — Display Driver, F11/Options Fullscreen, Hardware Cursors)*
   - `modules\zumareshandler.dll` *(Optional — Resolution Engine & Asset Router)*
   - `modules\zumapriority.dll` *(Optional — Priority 0..20 Layer, Curve Pools & Earthquake Bake)*
   - `modules\zumablends.dll` *(Optional — Standalone 33 Affinity Blend Modes Engine)*
   - `modules\zumapathattr.dll` *(Optional — Curve Engine & Portal Teleportation Driver)*
   - `modules\zumaextraoption.dll` *(Optional — Extended In-Game Options Dialog & Locked Checkbox Renderer)*
   - `modules\zumacolorblind.dll` *(Optional — High-Contrast Glowing Colorblind Symbol Overlay Sidecar)*
   - `modules\zumaextraskin.dll` *(Optional — Parameterized Level Variants & Skins)*
   - `modules\zumacustompath.dll` *(Optional — Relative Level Asset Path Resolver)*
   - `modules\zumaerrorreport.dll` *(Optional — Cross-Platform Hybrid Clay Crash & Error Reporter + `crash.txt`)*
   - `modules\zumaachievement.dll` *(Optional — Achievement & Reward Trophy System)*
   - `modules\zumaextraadv.dll` *(Optional — Multi-Mode Adventure Progression Selector)*
   - `modules\zumapopup.dll` *(Optional — Delayed 9-Slice Loading-Screen Tips Popup & `? TIPS` Pill)*
   It then syncs `properties\zucomplexconf.ini` (zero Windows Registry writes), injects RX PE code caves (`.zdata`, `.zldr`, `.zcol`, `.zep`, `.zep2`, `.zcm`, `.zcc`, `.ztk`, `.zprio`, `.zres`, plus `.png -> .jpg -> .gif` ImageLib swap), and synthesizes Lite graphics (`imagescustomres/`, spheres, powerups, colorblind sheets, Temple 5 / DevTester media).
6. **Launch & Play**: Click **Launch Game** (or run `Zuma.exe`). In the **ZuCompleluxe Pre-Launch Gatekeeper** (`zumadllchecker.dll`), verify all 20 active modules show `[OK]` (and the 4 Full-only WebP/transition modules show `[OMITTED]`), then click **Run**. Press **`F11`** or **`Alt+Enter`** at any time for borderless fullscreen.
7. **Restore Vanilla**: Click **Restore Original** inside `ZuCompleluxe-lite.exe` (or copy `<ZumaDir>\bak\Zuma.exe` back to root and remove `modules\` / `imagescustomres\`).

---

### Linux Installation & Patching (`Linux x86_64`)

1. **Extract & Make Executable**:
   ```bash
   tar -xzf ZuCompleluxe-lite-v0.9.3-linux-x86_64-64bit.tar.gz
   chmod +x ZuCompleluxe-lite.AppImage
   ./ZuCompleluxe-lite.AppImage
   ```
2. **Patch Your Retail *Zuma Deluxe* Folder**:
   - Select your retail *Zuma Deluxe* v1.0.0.1 Windows folder inside `ZuCompleluxe-lite.AppImage` (or place `ZuCompleluxe-lite.AppImage` directly inside that folder alongside `Zuma.exe`).
   - Choose **Full-Game** (`1200x675` PNG fallbacks) or **Patch-Only** (`>= 480x320`, Official/Legacy spheres, Lite module toggles). *(Note: headless Linux CLI `./ZuCompleluxe-lite.AppImage patch ...` runs in `--patch-only` mode on Lite.)*
   - Click **Patch**. On root-owned paths, accept the on-demand **Auto-Root (`pkexec` / `kdesu`)** prompt. The patcher backs up to `bak/`, deploys the 20 Lite DLLs, and builds the native **Patch-Time AOT ELF64** binary (`libzuma_aot.so`, `0` Wine / `0` Box64 / `0 libwebp`).
   - *(Optional)* Export a standalone **`<App Name>.AppImage`** and desktop launcher (`.desktop`) directly from the GUI.
3. **Launch & Gameplay**:
   - Click **Launch Game** (or run your exported `<App Name>.AppImage`) -> verify the Linux **Pre-Launch Checker** -> click **Run**.
   - Toggle fullscreen via **Options -> Fullscreen** or **`F11`** / **`Alt+Enter`**. On narrow windows, submenus (`View -> Theme`, `Help -> Auto-Update`) expand inline below; `DIAGNOSTIC CONSOLE` and the native Error Reporter support 2D vertical + horizontal scroll/drag panning and write `<game_dir>/crash.txt` on fatal errors.
4. **Restore Vanilla**: Click **Restore Original** in the GUI or run `./ZuCompleluxe-lite.AppImage restore "/path/to/Zuma Deluxe"`.

---

### Android Installation & Patching (`Android 8.0+ / API 26+`, Unified Single-APK)

1. **Copy Retail Game Files**: Copy your legally owned *Zuma Deluxe* v1.0.0.1 folder (containing `Zuma.exe` and retail assets) onto Android storage (e.g. `/sdcard/Games/Zuma Deluxe`).
2. **Install the Single APK**: Extract `ZuCompleluxe-lite-v0.9.3-android-arm64-v8a_x86_64-64bit.zip` and install **`ZuCompleluxe-lite.apk`** (one unified Multi-ABI APK supporting `arm64-v8a` + `x86_64` with `16 KB` page alignment and zero `libwebp` — **no separate Runner APK install required**).
3. **Grant Storage Permission & Select Folder**: Open **ZuCompleluxe Lite**, grant All Files Access (`MANAGE_EXTERNAL_STORAGE`) when prompted so the patcher can manage backups and modules in your external game folder, and pick your *Zuma Deluxe* directory.
4. **Configure & Patch**: Choose **Patch-Only** or **Full-Game**, configure resolution/spheres/toggles, and tap **Patch**. On-device C99 patching backs up vanilla files (`bak/`), unpacks UPX, injects PE caves, prepares native Patch-Time AOT ELF64 (`0` runtime JIT / `0` RWX), scales textures, and deploys all 20 Lite DLLs into `modules/`.
   - *(UI Tip: In portrait mode, submenus such as `View -> Theme` and `Help -> Auto-Update` automatically expand inline below; `DIAGNOSTIC CONSOLE` and Error Reporter support 2D vertical + horizontal touch-drag scrolling.)*
5. **Launch Directly Inside Unified Runner**: Tap **Launch Game** directly inside the app — the integrated native Runner opens the Android **Pre-Launch Dependency Checker** (8-field `Game & Patch Information`, clickable GitHub/GitLab icons, `zucomplexconf.ini` sync), then tap **Run** to play with simultaneous **touchscreen** (6-gesture parity: hover on press / left-click on short release, `420 ms` long-press or 2-finger tap right-click, 2-finger long-press middle-click, double-tap + drag, 2-finger swipe scroll, ADPF API 33+ hints, Game Mode / streaming stability, and 3-button pause on Back/Home/Recents) and **hardware OTG mouse** (32-bit ARGB cursors) support.
6. **Restore Vanilla**: Tap **Restore Original** inside **ZuCompleluxe Lite** at any time to restore untouched vanilla files from `bak/`.

---

### macOS Installation & Patching (`OS X 10.9+` Intel / `macOS 11.0+` Apple Silicon)

1. Extract **`ZuCompleluxe-lite-v0.9.3-macos-<arch>-64bit.tar.gz`** (`arm64`, `x86_64`, or `universal`) and move `ZuCompleluxe-lite.app` to `/Applications` (or any writable folder).
2. Remove quarantine on first launch (ad-hoc signed bundle, not Apple Developer ID notarized):
   ```bash
   xattr -dr com.apple.quarantine ZuCompleluxe-lite.app
   ```
3. Launch `ZuCompleluxe-lite.app`, select your retail *Zuma Deluxe* folder via the native `NSOpenPanel` picker, and click **Patch** (deploys all 20 active Lite modules with zero `libwebp`). See [compat/macos/README.md](compat/macos/README.md).

---

### iOS & iPadOS Installation & Patching (`iOS / iPadOS 13.0+`, `arm64` `.ipa`)

1. Download **`ZuCompleluxe-lite-v0.9.3-ios-arm64-64bit.ipa`**.
2. Sideload and sign the `.ipa` using **AltStore**, **SideStore**, **Sideloadly**, **TrollStore**, or **Xcode**.
3. Copy your retail *Zuma Deluxe* folder into the Files app, open **ZuCompleluxe Lite**, grant bookmark access via `UIDocumentPickerViewController`, patch on-device, and launch directly inside the unified app (zero-JIT W^X default; optional `MAP_JIT` `.zcaot` under `CS_DEBUGGED`). See [compat/ios/README.md](compat/ios/README.md).

---

### Mobile & Desktop Controls Reference

- **Desktop (Windows / Linux / macOS)**: Mouse aim/shoot, right-click to swap color, **`F11`** / **`Alt+Enter`** for borderless fullscreen, and mouse wheel / scrollbar panning in dialogs and `DIAGNOSTIC CONSOLE`.
- **Mobile (Android & iOS)**:
  - **Patcher & Checker UI**: Single tap (click), `420 ms` long-press or 2-finger tap (right-click), touch/2-finger scroll.
  - **In-Game (6-Gesture Parity)**: Hover on press / left-click on short release, `420 ms` long-press or 2-finger tap (right-click / swap), 2-finger long-press (middle-click), double-tap + drag (move dialogs), 2-finger swipe (scroll), plus hardware OTG mouse/keyboard (`KEYCODE_BACK -> VK_ESCAPE` outside gameplay).
- **Loading-Screen Tips (`zumapopup.dll`)**: Hover to pause the countdown bar, use `<` / `>` / `X` to browse or hide, and tap `? TIPS` to reopen.

---

### Building from Source (Windows, Linux, macOS, iOS & Android)

#### 1. Native MinGW Batch Build (Windows)
Ensure a 32-bit MinGW toolchain is available in `tools\w64devkit\bin\` (or `PATH`), then run:
```bat
build_app_lite.bat
```

#### 2. Standard CMake Build (Windows C99 + Win32 Resources)
Uses [CMakeLists.txt](CMakeLists.txt) and [cmake/sources.cmake](cmake/sources.cmake) to run `zc_fullgame_gen lite` (generating `.build/fullgame_lite.rc` & `.build/zc_fullgame_lite.inc`), pack zlib-compressed `.zdll` sidecar bundles, build the 20 32-bit x86 Lite sidecar DLLs (`-march=i686 -mno-sse -mno-sse2 -mstackrealign`, PE Subsystem `5.1`) and standalone `ZuCompleluxe-lite.exe`, and stamp valid PE timestamps/checksums:
```bat
:: Configure with 32-bit MinGW Makefiles and build
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build --parallel
```
*(Pass `-DZUCOMPLELUXE_BUILD_SIDECARS=OFF` if you only want to recompile `ZuCompleluxe-lite.exe` against existing sidecar DLLs.)*

#### 3. Linux `.AppImage`, Android Multi-ABI APK, macOS `.app` & iOS `.ipa` Builds
```bash
# Linux x86_64 AppImage & tarball (20 active Lite DLLs, zero libwebp)
bash compat/linux/build_linux.sh --lite --appimage --tarball

# Android Multi-ABI Unified Single-APK (arm64-v8a + x86_64, 16 KB aligned) via NDK r27c + SDK 35 on Linux/WSL
bash compat/android/build_android_pc.sh --lite

# Or on-device Android Termux build
bash compat/android/build_android.sh --lite

# macOS (arm64 / x86_64 min 10.9 / Universal)
bash compat/macos/build_macos.sh --lite --arm64
bash compat/macos/build_macos.sh --lite --x86_64 --minos 10.9
bash compat/macos/build_macos.sh --lite --universal

# iOS & iPadOS (arm64 device .ipa / simulator .app)
bash compat/ios/build_ios.sh --lite --device
bash compat/ios/build_ios.sh --lite --sim
```

### Code Signing, Digital Signatures & Binary Verification

Windows Authenticode signing via [SignPath Foundation](https://signpath.org/) (powered by [SignPath.io](https://about.signpath.io/)) is **planned / pending re-application and is NOT yet active** (deferred until broader public community adoption). Current releases are verified via **`SHA256SUMS.txt`**, **GPG2 detached signatures (`.asc`, `KEYS.asc`)**, **Sigstore `cosign`** (Linux), **APK v2+v3** (Android), **ad-hoc `codesign`** (macOS), and **unsigned `.ipa`** (iOS). Full policy and trust portal submission steps are documented in [SECURITY.md](SECURITY.md) and [docs/SIGNING_AND_TRUST.md](docs/SIGNING_AND_TRUST.md).

- **GPG Signing Key Fingerprint:** `6CC86944895CFB3EFF3BE21553A09B141189CCAA`
- **Verify Release Checksums & Signature:**
  ```bash
  gpg --import KEYS.asc
  sha256sum -c SHA256SUMS.txt
  gpg --verify SHA256SUMS.txt.asc SHA256SUMS.txt
  ```

| Platform | Artifact / Package ID | Signature Authority & Scheme | Fingerprint / Verification Command |
| :--- | :--- | :--- | :--- |
| **Windows** (`x86`/`x64`) | `ZuCompleluxe-lite.exe` (20 embedded clean-room DLLs, zero WebP) | **SHA-256 + GPG2 (`.asc`)** *[Active]*; **SignPath Foundation** HSM Authenticode *[Planned / Pending Re-Application]* | `sha256sum -c SHA256SUMS.txt`<br>`gpg --verify *.asc` *(and `Get-AuthenticodeSignature .\ZuCompleluxe-lite.exe` once SignPath is active)* |
| **Linux** (`x86_64`) | `ZuCompleluxe-lite.AppImage`, `SHA256SUMS.txt` | **SHA-256**, **GPG2** (`.asc`), keyless **Sigstore `cosign`** (`.sigstore.json`) | `sha256sum -c SHA256SUMS.txt`<br>`gpg --verify SHA256SUMS.txt.asc SHA256SUMS.txt`<br>`cosign verify-blob --bundle ZuCompleluxe-lite.AppImage.sigstore.json --certificate-oidc-issuer https://gitlab.com --certificate-identity-regexp "^https://gitlab\.com/rizkybayuu/ZuCompleluxe-lite//" ZuCompleluxe-lite.AppImage` |
| **Android** (`arm64-v8a` + `x86_64`) | `ZuCompleluxe-lite.apk` (`com.rizkybayuu.zucompleluxe.lite`) | **APK Signature Scheme v2 + v3** (`v1` JAR disabled) | **Signer DN:** `CN=Rizky Bayuu, OU=ZuCompleluxe, O=ZuCompleluxe, C=ID`<br>**SHA-256:** `2B:00:87:AF:6A:84:59:F2:CE:94:DB:34:8B:87:3E:05:BA:10:B5:E6:AE:AD:B2:CB:5F:A9:57:D3:61:85:41:73`<br>`apksigner verify --print-certs ZuCompleluxe-lite.apk` |
| **macOS** (`arm64` / `x86_64`) | `ZuCompleluxe-lite.app` (`com.rizkybayuu.zucompleluxe.lite`) | **Ad-hoc / self-signed (`Entitlements.plist`)** + **SHA-256 / GPG2 (`.asc`)** | `codesign --verify --deep --strict ZuCompleluxe-lite.app` |
| **iOS & iPadOS** (`arm64`) | `ZuCompleluxe-lite-*-ios-arm64-64bit.ipa` | **Unsigned sideloadable `.ipa`** + **SHA-256 / GPG2 (`.asc`)** | `unzip -l ZuCompleluxe-lite-*-ios-arm64-64bit.ipa` *(signed at install by AltStore / SideStore / Sideloadly / TrollStore / Xcode)* |

**Security & Anti-Dropper Properties:**
- **Unified Single-APK (`0` Nested APKs, `0 REQUEST_INSTALL_PACKAGES`) & Verified Release Downloader:** Bundles all Patcher and Runner ABIs directly inside `lib/<abi>/` with **zero embedded `.apk` files** and **zero `REQUEST_INSTALL_PACKAGES` / `UPDATE_PACKAGES_WITHOUT_USER_ACTION` permissions**, downloading release archives over HTTPS from trusted GitHub/GitLab hosts, validating ZIP/DEX/anti-nested-APK structure + anti-downgrade + signing-certificate SHA-256 pinning, saving the verified `.apk` to `Download/ZuCompleluxe/`, and opening system Downloads for user installation.
- **Strict W^X AOT Execution (`0` RWX):** Linux and Android native execution uses Patch-Time AOT ELF64 translation (`libzuma_aot.so`) with zero runtime JIT RWX pages.
- **Hardened Mobile Manifest & Zero Telemetry:** `usesCleartextTraffic="false"`, `allowBackup="false"`, `ZumaRunnerActivity exported="false"`, zero analytics/ad SDKs, and zero external Windows Credential Manager reads.

---

### Command-Line & Automation Interface (CLI)

```cmd
:: Windows: Patch Full-Game (1200x675) non-interactively
ZuCompleluxe-lite.exe --cli --dir "C:\Games\Zuma Deluxe" --full-game --width 1200 --height 675

:: Windows: Patch Patch-Only Custom Resolution (1080p)
ZuCompleluxe-lite.exe --cli --dir "C:\Games\Zuma Deluxe" --patch-only --res 1920x1080
```

```bash
# Linux AppImage: Headless CLI patch / restore
./ZuCompleluxe-lite.AppImage patch "/path/to/Zuma Deluxe" --patch-only --res 1200x675
./ZuCompleluxe-lite.AppImage restore "/path/to/Zuma Deluxe"
```

#### Supported Windows CLI Options (`ZuCompleluxe-lite.exe --cli`):

| Option | Shorthand | Description | Default |
| :--- | :--- | :--- | :--- |
| `--dir <path>` | `-d <path>` | Path to the target Zuma Deluxe installation folder | Interactive Picker |
| `--width <w>` | `-w <w>` | Target game width in pixels (minimum: `480`) | Configured default |
| `--height <h>`| `-h <h>` | Target game height in pixels (minimum: `320`) | Configured default |
| `--res <WxH>`  | | Combined resolution shortcut (e.g. `--res 1200x675`) | Configured default |
| `--cli` | `-c` | Enable headless CLI mode in standalone `ZuCompleluxe-lite.exe` (`-y` / `--non-interactive` also accepted) | GUI Mode |
| `--restore` | | Restore original vanilla game executable and files (supports custom exe names) | Disabled |
| `--full-game` | | Select Full-Game deployment mode (`ZuCompleluxe-lite.exe`) | Configured default |
| `--patch-only` | | Select Patch-Only deployment mode (`ZuCompleluxe-lite.exe`) | Configured default |
| `--spheres=<mode>` | | Choose 6 extra ball spheres pipeline (`--spheres=official` or `--spheres=legacy`) | Configured default |
| `--exe <name>` | | Explicit target executable filename inside `--dir` | Auto-detected |
| `--comp-mask <hex>` | | Hexadecimal 144-bit component toggle bitmask for Patch-Only automation | Lite defaults |
| `--log-file <path>` | | Append clean diagnostic log output to a file (also used for live UAC streaming) | Console only |

---

### Troubleshooting & FAQ

- **Error: "Target executable is already patched with ZuCompleluxe sections, and no backup was found in bak\Zuma.exe!"**:
  - Re-patching an already-patched folder works automatically whenever `bak\Zuma.exe` is present. This error only appears if `bak\Zuma.exe` was manually deleted, preventing safe baseline recovery.
  - *Solution:* Copy back your original vanilla `Zuma.exe` (or run **Restore Original** if another backup copy exists) before re-patching.
- **Permission Denied / Access Denied when patching, restoring, or launching**:
  - If your game is in `C:\Program Files`, `C:\Program Files (x86)`, or a root-owned Linux directory, standard users lack write access.
  - *Solutions:*
    1. When clicking **Patch**, **Restore**, **Quit Game**, or **Launch Game** in `ZuCompleluxe Lite`, accept the on-demand Windows Administrator (UAC) or Linux `pkexec`/`kdesu` authentication prompt triggered automatically.
    2. Start `ZuCompleluxe-lite.exe` as Administrator (or run via `sudo` on Linux) manually.
    3. Move your Zuma Deluxe folder to a user-writable directory.
- **Can I re-patch a folder multiple times?**
  - Yes! Because the original vanilla executable is safely archived in `bak\`, the patcher always uses the clean backup as its source baseline whenever re-patching.

---

### Activating Developer Testing Mode (`DevTester`)
To enable the built-in **`DevTester`** profile (unlocking all 12 Adventure stages, Secret Stage 13 / Temple 5, all Gauntlet maps at Sun God rank, Middle Mouse Button instant win, and the custom DevTester Guide without modifying your save files):
- Create an empty file named `zumatest.log` in your Zuma Deluxe root folder.
- Launch `Zuma.exe`, click **Run** in the Dependency Checker dialog, open **Change User**, and select **`DevTester`**.
- Delete or rename `zumatest.log` at any time to return to normal gameplay.

---

## Credits & Acknowledgments

All contributors credited inside **ZuCompleluxe** (`zumacplxcredit.dll`):

- **Project Lead, Software Developer, Reverse Engineer, Concept Designer, Level Designer & 3D Artist**: **Rizky Bayuu (`Lamp?x`)** — [GitHub](https://github.com/rizkybayuu) | [GitLab](https://gitlab.com/rizkybayuu)
- **2D Concept Artist, UI Art Designer, Music Composer & Sound Designer**: **RizyDr (`OrbSlingers/MUZ` / Mr Update Zuma)** — [YouTube](https://www.youtube.com/channel/UCXkXqOU5R7Ft1_x9Vjd5X3A)
- **Sphere Set Designer & Colorblind Symbol Designer**: **Jacob / JCB** — [JCB Game Studios (YouTube)](https://www.youtube.com/channel/UCBM_XH5JYb8zZi8RMLl6ysg)
- **Sphere Set Tutorial Author**: **exavity** — [Sphere Set Tutorial](https://docs.google.com/document/d/1r_KdqZQQsUdAmtNl4gLhT8th3Cg8yfGYHp8cUhTfJVI/)
- **Beta Testers**: Alex Zuma, JCB Game Studios, Scavanger `"Hostile"`, RizyDr `"OrbSlingers/MUZ"`, p6t15, Baldi145, Aizad Md Saleh
- **Special Thanks To**: Teal `"Blitz"`, IMCurseDC

---

## Community & Related Projects

- **Discord Community:** [discord.gg/8cgTdExQUJ](https://discord.gg/8cgTdExQUJ)
- **ZuLauncher (Multi-Platform ModLoader):** [GitHub](https://github.com/rizkybayuu/ZuLauncher) | [GitLab](https://gitlab.com/rizkybayuu/ZuLauncher)
- **ZuCompleluxe (Full Edition, 24 DLLs):** [GitHub](https://github.com/rizkybayuu/ZuCompleluxe) | [GitLab](https://gitlab.com/rizkybayuu/ZuCompleluxe) | [Website](https://rizkybayuu.github.io/projects/ZuCompleluxe)
- **ZuLuxer (Zuma Luxor Enhanced, 18 DLLs):** [GitHub](https://github.com/rizkybayuu/ZuLuxer) | [GitLab](https://gitlab.com/rizkybayuu/ZuLuxer)
- **ZuPather (Desktop Path & Layout Maker):** [GitHub](https://github.com/rizkybayuu/ZuPather) | [GitLab](https://gitlab.com/rizkybayuu/ZuPather) | [Website](https://rizkybayuu.github.io/projects/ZuPather)

---

## License & Legal Disclaimer

- **Trademarks & Copyrights**: *Zuma* and *Zuma Deluxe* are registered trademarks and copyrights of **PopCap Games, Inc.** (a subsidiary of **Electronic Arts Inc.**). The retail edition analyzed in this project originates from the **GameHouse, Inc.** distribution channel.
- **Non-Commercial Research**: This repository is an independent reverse engineering and software preservation project conducted strictly for educational and interoperability purposes under statutory exemptions (e.g., 17 U.S.C. Section 1201(f)). It is not affiliated with or endorsed by PopCap Games, Electronic Arts, or GameHouse.
- **No Assets Distributed**: This repository does not distribute any proprietary game assets (such as `.pak` archives, audio tracks, or retail executables). Users must legally own an authentic retail copy of *Zuma Deluxe* (v1.0.0.1) to apply the patches.
- **Source License**: All original code, scripts in `builder/`, and sidecar libraries in this repository are authored by [Rizky Bayuu](https://github.com/rizkybayuu) and contributors and licensed under the **GNU General Public License Version 3 (GPLv3)** with an **Additional Permission under GPLv3 Section 7 for Non-Commercial Runtime Interoperability** (automatically revoked upon commercial or closed-source bundling); see [LICENSE.md](LICENSE.md) for full terms and third-party notices.
- **Community Assets & Collaborator Licensing**:
  - Handcrafted 6 extra sphere assets (Black, Cream, Cyan, Navy, Orange, Brown) and colorblind symbol designs by **Jacob / JCB** ([JCB Game Studios](https://www.youtube.com/channel/UCBM_XH5JYb8zZi8RMLl6ysg)), along with 2D Concept Art, UI Art, Music, and Sound Design by **RizyDr (`OrbSlingers/MUZ` / [Mr Update Zuma](https://www.youtube.com/channel/UCXkXqOU5R7Ft1_x9Vjd5X3A))**, remain contributor IP contributed strictly under mutual agreement for free, non-commercial community distribution (see [LICENSE.md](LICENSE.md)).

