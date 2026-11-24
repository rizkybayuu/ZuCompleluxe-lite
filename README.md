# ZuCompleluxe Lite (v0.7.4)

> **Version:** 0.7.4 (Lite Edition)  
> **Target Game:** *Zuma Deluxe* v1.0.0.1 (GameHouse / PopCap / Steam / RealArcade / UPX PE Builds)  
> **Architecture:** 32-bit x86 Pure-C Dynamic PE Binary Patching + Modular Sidecar DLLs  
> **Project Scope:** Lightweight Core Engine Framework for Zuma Deluxe Modding  
> **Developer:** [Rizky Bayuu](https://github.com/rizkybayuu)  
> **Full Edition:** [ZuCompleluxe (Full Edition)](https://github.com/rizkybayuu/ZuCompleluxe)  
> **Repositories:** [GitHub](https://github.com/rizkybayuu/ZuCompleluxe-lite) | [GitLab](https://gitlab.com/rizkybayuu/ZuCompleluxe-lite)  
> **License:** [![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE.md) [GPLv3 License (with Interoperability Exception)](LICENSE.md)  
> **Changelog:** [CHANGELOG.md](CHANGELOG.md)

**ZuCompleluxe Lite** is the official lightweight edition of the ZuCompleluxe reverse-engineering and modding framework for *Zuma Deluxe* (v1.0.0.1). It delivers the core engine enhancements—the pre-launch integrity gatekeeper (`zumadllchecker.dll`), Gauntlet custom map subsystem (`zumacustommap.dll`), developer credits mod (`zumacplxcredit.dll`), developer testing kit (`zumatestingkit.dll`), display driver with F11 borderless fullscreen (`zumadisplay.dll`), arbitrary custom resolution engine (`zumareshandler.dll`), unified Priority `0..20` layer & Earthquake Bake engine (`zumapriority.dll`), standalone 33 Affinity blend modes engine (`zumablends.dll`), curve engine & portal teleportation driver (`zumapathattr.dll`), extended in-game Options dialog sidecar (`zumaextraoption.dll`), and high-contrast glowing colorblind symbol overlay sidecar (`zumacolorblind.dll`)—while omitting WebP loading/playback, stacked companion overlays, hybrid WebP screen transitions, multi-path `4..10`, and 12-ball color extensions (`zumawebploader.dll`, `zumawebpplayer.dll`, `zumaoverlay.dll`, `zumatransition.dll`, `zumaextrapath.dll`, `zumaextracolor.dll`).

This framework represents the foundational engine layer (**v0.7.4**) engineered specifically to power **Zuma Compleluxe**—an upcoming, highly ambitious total conversion mod currently in active development.

> [!NOTE]
> **Full Edition Status & Availability:**  
> The complete framework with full capabilities—including multi-path (up to 10 curves), 12-ball colors, universal `.webp -> .png -> .jpg -> .gif` resolution, animated WebP playback, stacked companion overlays, and hybrid WebP screen transitions—is hosted at [ZuCompleluxe](https://github.com/rizkybayuu/ZuCompleluxe). The Full Edition is currently in private development and will be made **public** simultaneously with the official release of the **Zuma Compleluxe** mod.

---

## Core Architecture & Engineering Philosophy

The Lite framework is built upon four core reverse-engineering pillars:

### 1. `Zuma.exe`-Exclusive Binary Patching & `modules\` Isolation
Modifications are isolated cleanly from vanilla game files:
- **Exclusive Executable Modifications**: All engine modifications, hook stubs, and feature extensions are concentrated 100% within `Zuma.exe` through native PE section injection (`.zdata`, `.zldr`, `.zcm`, `.zcc`, `.ztk`, `.zprio`, `.zres`, plus `.png -> .jpg -> .gif` ImageLib hierarchy swap).
- **Dedicated `modules\` Subdirectory**: All 11 active modular sidecar DLLs (`zumadllchecker.dll`, `zumapriority.dll`, `zumablends.dll`, `zumacustommap.dll`, `zumacplxcredit.dll`, `zumatestingkit.dll`, `zumadisplay.dll`, `zumareshandler.dll`, `zumapathattr.dll`, `zumaextraoption.dll`, `zumacolorblind.dll`) are housed inside `modules\` to keep the root game directory clean, while original vanilla files are backed up automatically to `bak\` (`modules\bak\` for legacy CLI scripts).
- **Untouched Commercial Dependencies**: Third-party commercial retail dependencies—including `bass.dll` (Un4seen audio engine) and optional `zumares.dll` (GameHouse DRM handshake, when present)—remain 100% untouched vanilla. When `zumares.dll` is absent (PopCap retail, Steam, RealArcade, or standalone GameHouse executables), `ZuCompleluxe Lite` automatically strips `zumares.dll` + `GARR`-scoped thunks and adapts the GameHouse wrapper directly to `OEP_CRT` so `zumares.dll` is never required at launch.

### 2. Mandatory Gatekeeper (`zumadllchecker.dll`) & Pre-Launch Diagnostics
Unlike the optional feature sidecars, `modules\zumadllchecker.dll` is a **strictly binding dependency**:
- **Hard Gatekeeper Enforcement in `.zldr` (`0x0058C000`)**: Before loading any optional feature modules or executing game code, `.zldr` enforces `modules\zumadllchecker.dll`. If `zumadllchecker.dll` is missing or fails to load, `Zuma.exe` displays a modal error dialog and immediately terminates via `ExitProcess(1)`.
- **Dynamic PE Version Metadata Extraction**: Reads `ProductName`, `CompanyName`, `FileVersion`, `SpecialBuild`, and `FileName` dynamically from `Zuma.exe`'s Win32 PE Version Resource (`VS_FIXEDFILEINFO` and `\VarFileInfo\Translation`) with zero hardcoded game strings.
- **Classic Adaptive Diagnostic Dialog**: Displays game metadata, patch version (`ZuCompleluxe v0.7.4 Lite`), developer link (**Rizky Bayuu** -> `https://github.com/rizkybayuu`), license (`GPLv3 License`), aspect ratio, resolution, and real-time presence checks for all 11 active sidecars (and `[OMITTED]` status for the 6 Full-only sidecars across 17 rows) in `modules\`, synced 3-way with `ZuCompleluxe-lite.exe` & `zumaextraoption.dll` in `properties/zucomplexconf.inf` and adapting automatically to Windows Light/Dark mode (`AppsUseLightTheme` + DWM Immersive Dark Mode).

### 3. 100% Independent & Optional Feature Sidecars (Zero-Dependency Graceful Degradation)
Every feature sidecar DLL in ZuCompleluxe Lite is completely optional and independent:
- **Dynamic Runtime Sidecar Loader (`.zldr`)**: `DataDirectory[1]` (Import Directory) preserves only valid vanilla DLL descriptors (omitting `zumares.dll` and `GARR`-scoped thunks when bypassing a missing `zumares.dll`) so the Windows PE loader never aborts startup if optional feature sidecars or `zumares.dll` are removed. At startup (after `zumadllchecker.dll` approval), `.zldr` dynamically loads present feature DLLs from `modules\` via `LoadLibraryA` and populates `.zdata` IAT slots via `GetProcAddress` before transferring execution cleanly to the `GARR` stub or `OEP_CRT`.
- **Airtight Per-Hook IAT Fallbacks**: Every code cave across `.zcm`, `.zcc`, `.ztk`, and `.zprio` performs a null-check on its `.zdata` IAT pointer before calling into any sidecar:
  - **Missing `zumacustommap.dll`**: Gauntlet mode falls back to the 12 vanilla stages and standard level pickers.
  - **Missing `zumacplxcredit.dll`**: Credits roll falls back to the vanilla credit table (`0x00503A08` / `0x0054948C`) and standard fonts.
  - **Missing `zumatestingkit.dll`**: User profile dialog, stage unlocking, Gauntlet defaults, Help screen, and button rendering run as pure vanilla.
  - **Missing `zumareshandler.dll`**: Asset loading automatically falls back to standard `images/`.
  - **Omitted/unchecked `zumawebpplayer.dll` or `zumacolorblind.dll` (`zumaextraoption.dll`)**: Because `zumawebpplayer.dll` is omitted in Lite Edition (or if `zumacolorblind.dll` is unchecked in `zumadllchecker.dll`), that row's checkbox in the in-game `Options` dialog locks non-clickable (`mMouseVisible=0`, `mDisabled=1`), preserves its stored `true`/`false` state in `properties/zucomplexconf.inf` (`[ExtraOptions]`), and renders dynamically in stone-gray opacity matching `DialogButtonLocked.jpg`. Meanwhile `3-D Visual Acceleration` remains active and powered locally by `zumaextraoption.dll`.
  - **Missing `zumaextraoption.dll` / `zumacolorblind.dll`**: `OptionsDialog` reverts to vanilla `"3-D Hardware Acceleration"` + 3 checkboxes cleanly, and balls/dots render without high-contrast glowing symbol overlays.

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
    - **Full-Game Mode**: Turnkey 1200x675 HD (16:9) modded experience featuring 18 reconstructed levels (`spiral`..`tunnellevel`, Stages 1–12), Stage 1-6 signature level (`tzompantli`), `assets/full-game/imagescustomres/` UI & Main Menu overrides (`loadingscreen.png` & `mmscreen.png` static PNG fallbacks resolved via native `.png -> .jpg -> .gif` order without `zumawebploader.dll`, `mmbutton.png`, `mmbutton_trigger.jpg`, `mmmoregamesbutton.png` (`ABOUT`), `mmquitbutton.png`, `loaderbar.jpg`, `_loaderbar.jpg`), `assets/full-game/properties/layout.xml`, adaptive **Option-A + 2-domain** non-destructive conflict & native-alpha underscore mask backups (`bak/<domain>/`, `bak/images/`, `bak/.fullgame_deployed`), and locked Lite core dependencies.
    - **Patch-Only Mode**: Customizable modding mode defaulting to 640x480 vanilla with selectable resolution presets, custom W x H inputs, and granular Lite component toggles.
  - **Preferences, Patch Presets & Dual-Provider Auto-Updater**: Independent **Preferences** (theme, auto-update, console behavior, safeguards) and **Patch Presets** dialogs, dual-provider public GitHub & GitLab Releases failover (`rizkybayuu/ZuCompleluxe-lite`), one-click game folder restoration, and full CLI headless automation (`--cli`, `--patch-only`, `--full-game`, `--dir`, `--exe`, `--comp-mask`, `--log-file`, `-y`, `--restore`, `--screenshot`).
  - **Live Diagnostic Console, Active Game Safeguards & On-Demand UAC Elevation**: Starts normally as standard user (`asInvoker`, zero automatic UAC at startup); inspects folder/executable write permissions on protected paths (such as `C:\Program Files (x86)\...`), logs an `[ADMIN]` prompt in the Diagnostic Console and requests Windows UAC on demand when clicking **Patch**, **Restore**, or **Launch Game** (streaming elevated output live if approved, or reporting `Administrator privileges were not granted` if cancelled), plus real-time running `Zuma.exe` detection with a **`Quit Game`** control.
- **Arbitrary Custom Resolution Engine (`zumareshandler.dll` & `.zres`)** *(New in v0.5.1)*:
  - Scales all UI coordinates, fonts, and gameplay viewports uniformly to any target resolution $\ge 480 \times 320$ (e.g. 800×600 SVGA, 1080p, 1440p, 4K, 21:9 Ultrawide).
  - Letterboxed aspect-ratio fit: `scale = min(W/640, H/480)` with symmetric `X_offset`/`Y_offset` pillarbox margins.
  - Repositions 20+ screens with zero hardcoded virtual addresses (with `EnsureGraphicsFns()` guards for Gauntlet thumbnails and `zhu_find_pattern_on_disk` fallback).
  - Generates scaled visual assets into `imagescustomres/` via Bicubic interpolation with `.png -> .jpg -> .gif` ImageLib resolution precedence and automatic fallback to `images/`.
- **Borderless Fullscreen Mode & F11 Toggle (`zumadisplay.dll`)** *(New in v0.5.1)*:
  - Press **F11** (or **Alt+Enter**) during gameplay to toggle between windowed and borderless fullscreen without restarting the game.
  - **3D Acceleration 100% Preserved**: Hardware 3D acceleration is strictly preserved across fullscreen toggles.
  - Seamless outscreen brick border fill (`outscreen_data.h`) for letterbox/pillarbox margins.
  - Pixel-exact mouse coordinate remapping through `ScreenToClient` and `ClientToScreen` hooks.
- **Modernized True 32-bit ARGB GPU Hardware Cursors (`HCURSOR`)** *(New in v0.5.1)*:
  - Replaced legacy 2003 DirectDraw software cursor surface blits (`DDInterface::DrawCursor` & 10ms thread polling) with native Win32 hardware `HCURSOR`s.
  - Silenced `DDInterface::SetCursorPos` to eliminate DirectDraw critical section contention.
  - Completely eliminates cursor movement lag and top-right ghost cursor artifacts in fullscreen.
- **Pre-Launch Module & Dependency Checker (`zumadllchecker.dll`)**:
  - Mandatory gatekeeper dialog executed prior to engine initialization, powered by `nicbarker/clay` (`src/app/clay.h` v0.14) declarative flexbox auto-layout (`ZDC_BuildClayLayout`, `ZDC_RenderClayCommandsGdi`) with dynamic window height calculation (`656px` width fitting all 17 listed rows — 15 gameplay + 2 `.zres` — cleanly inside their groupboxes with zero bottom-border clipping), uniform `92px` key-value label columns across `Game & Patch Information`, and word-wrapped descriptions and footer tips.
  - Dynamically queries PE version resources alongside `ZuCompleluxe v0.7.4 Lite` metadata, `GPLv3 License` notice, and an interactive hyperlink to [Rizky Bayuu](https://github.com/rizkybayuu).
  - Verifies presence and health of all 11 active sidecars (and marks the 6 Full-only sidecars as `[OMITTED]`) in `modules\` with interactive checkbox toggles synced 3-way via `properties/zucomplexconf.inf`.
- **Adaptive 3-D Visual Acceleration & Extended In-Game Options (`zumaextraoption.dll`, `src/zuma_rotator.h`)**:
  - Upgrades PopCap's legacy `"3-D Hardware Acceleration"` option (ID 4) to adaptive **`"3-D Visual Acceleration"`** (`[ExtraOptions] Visual3D=1` default ON): keeps DirectDraw safely in fast 32-bit/16-bit system RAM canvas (`mIs3D=0`) — eliminating Direct3D 7 `Test3D` >4 GB VRAM overflows, single-pixel alpha errors, `HKLM` permission failures, and WDDM lock stalls — while hooking `DDImage::BltRotated`, `MemoryImage::BltRotated`, `SexyAppBase::Is3DAccelerated` (caller-scoped), and `Gun::DrawScaled` with a CPUID-dispatched **SSE2 + pre-SSE2 scalar fixed-point 2x2 bilinear renderer** (supporting RGBA colorize tinting, `DRAWMODE_ADDITIVE` glow, rolling 50-frame balls, ball/coin shadows, powerup glow, bomb float coords, explosion rotation, skull rotation, floating text filtering, spinning menu sunbursts, and scaled+rotated frog zoom).
  - Extends `Zuma.exe`'s in-game `Options` dialog directly below `3-D Visual Acceleration` with **`Animated WebP`** and **`Colorblind Mode`** synced to `[ExtraOptions]` in `properties/zucomplexconf.inf`.
  - Since `zumawebpplayer.dll` is omitted in Lite Edition (and whenever `zumacolorblind.dll` is unchecked in `zumadllchecker.dll`), its Options checkbox is non-clickable, strictly preserves its saved `true`/`false` state in `zucomplexconf.inf`, and renders a dynamic in-memory stone-gray clone of `checkbutton` / `checkboxsliver` / `checkboxcap` matching `DialogButtonLocked.jpg` (zero baked assets in `assets/`).
- **High-Contrast Glowing Colorblind Symbol Overlay Sidecar (`zumacolorblind.dll`, `_baSymbol.jpg`, `_baDotSymbol.jpg`)**:
  - Preserves original full PopCap ball and frog `baDotz` colors untouched while loading PopCap alpha-image resources `images/_baSymbol.jpg` (`384x32`, 12x `32x32`) and `images/_baDotSymbol.jpg` (`180x15`, 12x `15x15`) once in-memory and pre-baking 6 uncolorized 32-bit ARGB sheets: natural un-thickened linear alpha cores framed by a tight pure-black outline (`0,0,0`) + color-matched soft outer shadow (`DRAWMODE_NORMAL`), dual-scale 2D Gaussian color-matched additive neon glow (`DRAWMODE_ADDITIVE`), radial center-faded powerup sheets so Bomb/Slow/Backwards/Accuracy icons stay sharp alongside the outlined glowing emblem, and crisp `15x15` `baDotz` sheets. Draws symbols over track balls, flying shot bullets, powerup balls, the frog mouth ball (rendered above `FrogBodyTop` in `Gun::Draw`), and back-dot indicators (rotated in 3D HW mode, upright in 2D software mode).
- **Legacy 1-Click Batch Patcher (`build_lite.bat`) — *Deprecated***:
  - *(Scheduled for removal in the next major release in favor of standalone **`ZuCompleluxe-lite.exe`** built via `build_app_lite.bat`.)*
  - Opens a modern Windows Explorer folder selection dialog (`builder/select_folder.ps1`) or accepts CLI arguments (`build_lite.bat /yes -d "<path>" -w 800 -h 600`).
  - Automatic UPX decompression (`builder/ensure_unpacked.py`) to create clean baseline PE.
  - Single-Backup Architecture (`modules\bak\Zuma.exe`) guaranteeing strict idempotency.
- **Gauntlet Custom Map Subsystem (`zumacustommap.dll` & `.zcm`)**:
  - Automatically discovers custom maps defined in `levels/levels.xml` outside of Adventure `StageProgression` (up to 256 custom maps) and adds them to the Gauntlet carousel.
  - Enforces a 3-tier Gauntlet thumbnail lookup priority (`levels/perm_thumbnails/` -> `levels/zupather_thumbnails/` -> `levels/cached_thumbnails/`) via `hk_GetLevelThumbnail` in `zumareshandler.dll`, enhances `hk_cached_thumbnail_scale` with priority-aware `<Sprite>` / `<Cutout>` (`pri=0..9`) and rotated skull compositing, and bundles 19 pre-rendered `320x240` full-composite `.jpg` thumbnails under `assets/full-game/levels/perm_thumbnails/`.
- **Developer Testing Kit (`zumatestingkit.dll` & `.ztk`)**:
  - Activated exclusively when `zumatest.log` exists in the game folder; completely inert during normal play.
  - Injects virtual user profile **`DevTester`**, unlocks all 12 Adventure stages, all Gauntlet maps at **Sun God** rank, Secret Temple 5 & Door 5 ("The Void"), Middle Mouse Button instant win cheat, and custom DevTester Guide.
- **Standalone Interactive Developer Credits (`zumacplxcredit.dll` & `.zcc`)**:
  - Extended developer credits roll (`46` entries total: `ZuCompleluxe Project`, `Developer` / `Rizky Bayuu "Lamp?x"`, `6 Extra Spheres Mod` / `Jacob "JCB Game Studios"`, `Art Designer` / `RizyDr "OrbSlingers"`) with an interactive `GitHub` button opening [ZuCompleluxe-lite](https://github.com/rizkybayuu/ZuCompleluxe-lite) via `ShellExecuteA` in Lite Edition.

- **Priority `0..20` Layer, Earthquake Bake & 33 Affinity Blend Modes (`zumapriority.dll`, `zumablends.dll` & `.zprio`)**:
  - Split monolithic `zumapriolayer.dll` into two standalone hybrid DLLs using shared `src/zuma_hook_util.h`:
    - **`zumapriority.dll`**: Manages unified Priority `0..20` (`ZPR_PRI_MIN..ZPR_PRI_MAX`) across XML `<Sprite>` / `<Cutout>`, Stage Completion Earthquake Bake (State 5 whole-board snapshot onto `MemoryImage`), and extended curve ball/shadow/sparkle pools cleanly separated from vanilla PopCap `0..4` limits.
    - **`zumablends.dll`**: Standalone **33 Affinity blend modes** engine (`docs/blend_modes_specification.md`) across Normal, Darken (Multiply, Color Burn, Linear Burn, Darker Color), Lighten (Screen, Color Dodge, Add, Lighter Color), Contrast (Overlay, Soft Light, Hard Light, Vivid Light, Linear Light, Pin Light, Hard Mix), Comparative (Difference, Exclusion, Subtract, Divide), Component, Specialized, and Erase categories using hybrid acceleration: native D3D7 1-pass/2-pass hardware render-state blending (`ZBL_HwBlendHook` + 8-slot LRU `DDImage*` cache) for `HardLight`, `Multiply`, and `Screen` when `is_3d == 1`, automatic runtime **128-bit SSE2 SIMD** vectorization when locking surfaces (`is_3d == 0` or fallback), and exact 32-bit `DDImage::Lock` / `Unlock` compositing for all remaining modes.
- **Universal XML UI Layout Configuration Engine (`properties/layout.xml`, `src/zrh_layout.c`, `src/zrh_layout.h`)**:
  - Extracted over 16 distinct UI coordinate blocks into user-editable `properties/layout.xml`.
  - Dynamic aspect-ratio adaptation engine: all elements defined in canonical PopCap 640x480 space and mapped with sub-pixel precision across ANY aspect ratio (4:3, 3:2, 16:9, 16:10, 21:9).
  - Configurable UI modules include Adventure Map Temples (Temple 1..5, Middle), Doors (0..12 with separate `doorX/doorY` and `frogX/frogY`), navigation buttons, labels & stats, practice/survival carousel, score banner, lives banner, HUD menubar margins, dialogs, and DevHelpScreen.
  - Supports `visible="true|false"` per-element toggling across `40` layout elements (`12` MainMenu, `13` Adventure, `10` Gauntlet, `5` MoreGames), `<MainMenu space="1200x675">` canvas-space projection, `<CompositeButton>` + pixel trigger-mask hit testing (`MM_BUTTON` / `MM_BUTTON_TRIGGER` in `properties/resources_extra.xml`), and adaptive native-alpha legacy mask suppression (`zumareshandler.dll`).
  - Automated self-generating template fallback via `ensure_layout_xml()` in `builder/patch_assets.py`.
- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`, `docs/layout_specification.md`)**:
  - Full granular control over previously hardcoded UI elements: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, `<LevelBanner>`, `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`, `<Sun>`, `<MMSun>`, `<EyeRay1>`, `<EyeRay2>`, `<DontShowCheckbox>`, `<DoneBtn>`, `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

- **Curve Engine & Portal Teleportation Driver (`zumapathattr.dll`)** *(Introduced as `zumateleport.dll` in v0.6.2, evolved and consolidated into `zumapathattr.dll` in v0.7)*:
  - Dynamically restores PopCap's native float32 Curve Version 1 waypoint reader by patching the in-memory version comparison typo (`[ebp-18h]+14h` vs global).
  - Integrates the unconstrained float32 waypoint trailer reader (`ZPV1`), enabling lossless, sub-pixel path fidelity without 8-bit integer truncation.
  - Implements an explicit teleport snap hook inside `WayPointMgr::SetWayPoint` (`cmp byte ptr [edi+0x22], 0`) that instantly snaps balls across portal jump coordinates in a single frame with zero magic distance thresholds.
  - Pre-computes portal-safe perpendicular vectors and smoothed ball rotation angles across the `[i-10 .. i+11]` portal boundary window, preventing rotation contamination from cross-screen chords and ensuring uninitialized rotation never occurs.
  - 100% dynamic AOB pattern scanning (`zuma_hook_util.h`) with zero hardcoded virtual addresses, providing seamless fallback to vanilla Zuma mechanics when the DLL is absent. (Priority `0..20` layer management now lives cleanly in `zumapriority.dll`.)

---

## Repository Structure

```text
ZuCompleluxe-lite/
├── builder/                     # Byte-level PE patchers, code cave generators, and asset tools
│   ├── __init__.py              # PEP 517 package marker for the builder toolkit
│   ├── bootstrap.bat            # Multi-tier zero-dependency toolchain bootstrap engine
│   ├── customres_sigs.json      # Dynamic AOB signature definitions for custom resolution
│   ├── ensure_unpacked.py       # Ephemeral UPX decompression baseline tool
│   ├── find_target_exe.py       # Adaptive Zuma Deluxe executable discovery
│   ├── gen_color_tables_h.py    # Header generator from color_tables.json
│   ├── bundle_levels.py         # Full-Game custom levels & thumbnails bundler
│   ├── color_tables.json        # Exact RGB palette lookup tables
│   ├── patch_anim_hook.py       # ImageLib .png -> .jpg -> .gif resolution order hook (.anim)
│   ├── patch_assets.py          # Asset patcher (Temple 5 & Dev Help media, --lite mode)
│   ├── patch_custommap.py       # Gauntlet Custom Map hooks (.zcm RX section)
│   ├── patch_customres.py        # .zres RX section injection, .zdata ZTable setup & resolution AOB patching
│   ├── patch_customres_assets.py # Bicubic-scaled high-res UI asset generator (imagescustomres/)
│   ├── patch_imports.py         # Mandatory gatekeeper + dynamic loader (.zldr) with --lite support
│   ├── patch_menubar.py         # Smart menubar synthesizer for arbitrary target widths
│   ├── patch_priolayer.py       # High-priority sprite/cutout layer, earthquake bake & blend modes (.zprio RX section)
│   ├── patch_testingkit.py      # Developer Testing Kit hooks (.ztk RX section)
│   ├── patch_zccredit.py        # Developer Credits & GitHub button hooks (.zcc RX section)
│   ├── pe_util.py               # Pure-Python PE parser and section manipulator
│   ├── prepare_embed.py         # Isolated-mode .pth patcher for embedded Python
│   ├── probe_compiler.py        # 32-bit compiler detector and runtime GUI dialog suppressor
│   ├── requirements.txt         # Pinned Python package dependencies for automated bootstrap
│   ├── select_folder.ps1        # Modern Windows Explorer IFileOpenDialog folder picker
│   ├── select_folder.py         # Tkinter folder picker fallback
│   ├── site_resolver.py         # Dynamic AOB & Capstone structural site resolver
│   ├── toolchain_util.py        # Universal toolchain manager & DLL compile helper
│   ├── update_level_resources.py # Wrapper invoking zc_fullgame_gen for adaptive resource regeneration
│   ├── verify_pe.py             # Automated PE security, section, and export audit (--lite)
│   ├── zc_fullgame_gen.c        # Adaptive pure-C assets/full-game/ scanner & Lite WebP->PNG converter
│   └── zc_zdll_pack.c           # Deflate .zdll sidecar bundler & PE timestamp/checksum stamper
├── assets/
│   ├── patch-only/              # Engine & UI assets used by Patch-Only and as base layer
│   │   ├── images/              # Colorblind symbol alpha sprite sheets (_baSymbol.jpg 384x32 & _baDotSymbol.jpg 180x15)
│   │   ├── media/               # Menubar tile assets, outscreen.jpg, and Secret Temple 5 / DevTester media
│   │   └── properties/          # User-editable UI layout configuration
│   │       └── layout.xml       # Universal XML layout specification for all aspect ratios
│   └── full-game/               # Adaptive Turnkey Full-Game content (auto-scanned by domain)
│       ├── imagescustomres/     # loadingscreen.png, mmscreen.png (PNG fallbacks), mmbutton.png, mmbutton_trigger.jpg, mmmoregamesbutton.png, mmquitbutton.png, loaderbar.jpg, _loaderbar.jpg
│       ├── levels/              # 18 reconstructed levels + tzompantli + dummy, 19 perm_thumbnails & levels.xml
│       └── properties/          # Full-Game layout.xml overrides (visible="false" for 2D elements & <CompositeButton>)
├── docs/                        # Reverse engineering audits, memory maps, and struct notes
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
├── src/                         # C source files for the 11 Lite sidecar DLLs & standalone GUI app
│   ├── app/                     # Standalone C99 Win32 / Clay UI patcher frontend sources
│   ├── zuma_conf_path.h         # Shared protected-folder zucomplexconf.inf resolver (%LOCALAPPDATA% fallback)
│   ├── zuma_hook_util.h         # Shared AOB scanner, on-disk baseline fallback & trampoline utilities
│   ├── zuma_rotator.h           # CPUID-dispatched SSE2 + fixed-point 2x2 bilinear rotated+scaled blitter
│   ├── zumadllchecker.dll.c     # Mandatory pre-launch gatekeeper, PE metadata reader & dependency UI
│   ├── zumaextraoption.c / .h / .def # Adaptive 3-D Visual Acceleration, OptionsDialog extension, locked checkboxes & INF sync
│   ├── zumacolorblind.c / .h / .def  # Un-thickened alpha + pure-black outline + color-matched glow/shadow symbol engine
│   ├── zumapriority.c / .h / .def # Unified Priority 0..20 layer, curve/ball/sparkle pools & Earthquake Bake
│   ├── zumablends.c / .h / .def # Standalone 33 Affinity blend modes engine (D3D7 GPU + SSE2 SIMD)
│   ├── zrh_layout.c / .h        # XML layout parser and coordinate mapping subsystem for zumareshandler
│   ├── zumacplxcredit.dll.c     # Standalone Developer Credits, zumacompleluxelogo.png banner & Tutorial/GitHub buttons
│   ├── zumacustommap.dll.c      # Gauntlet Custom Map discovery, carousel & progression
│   ├── zumatestingkit.dll.c     # Virtual DevTester profile, Temple 5, MMB cheat & DevTester Guide
│   ├── zumadisplay.dll.c        # Display & window driver, F11 borderless fullscreen, GPU hardware cursor
│   ├── zumareshandler.dll.c     # Resolution & viewport handler, screen repositioning, asset redirection
│   ├── zumapathattr.dll.c / .def # Curve Version 1 float32, ZPV1 trailer, portal teleport & clump-aware rolling driver
│   └── outscreen_data.h         # Embedded 160x160 brick texture for pillarbox/letterbox fill
├── build_app_lite.bat           # Standalone Native GUI App Builder (ZuCompleluxe-lite.exe)
├── build_lite.bat               # [DEPRECATED] Legacy CLI/Batch Patcher & Builder (Lite Edition)
├── CMakeLists.txt               # CMake >= 3.20 build configuration (standalone app & Lite sidecar DLLs)
├── pyproject.toml               # PEP 621 / setuptools Python packaging & dependency manifest
├── .gitattributes               # Line ending normalizations (*.bat eol=crlf)
├── .gitignore                   # Git exclusion rules
├── LICENSE.md                   # Legal notices, GPLv3 license & interop exception
├── CHANGELOG.md                 # Version release history
└── README.md                    # Project documentation
```

---

## Build & Installation Instructions

### Prerequisites
1. **Windows OS**: Windows 7, 8, 10, or 11 (32-bit or 64-bit).
2. **Authentic Zuma Deluxe Game**: A working installation of *Zuma Deluxe* v1.0.0.1 (GameHouse, PopCap retail, Steam, or compatible regional build).
3. **Zero Manual Toolchain Setup**:
   - The patcher runs out-of-the-box with zero prior development setup.
   - If Python or a C compiler is not installed on your system, the automated bootstrap engine (`builder/bootstrap.bat`) transparently provisions portable embedded Python 3.11.9 and a 32-bit Zig cross-compiler (`ziglang cc -target x86-windows-gnu`) with SHA-256 integrity verification inside `.build\tools\`.

---

### Step-by-Step Installation Guide (Quick Start)

> [!IMPORTANT]
> **Do NOT extract the patcher files directly into your Zuma Deluxe folder!**  
> Extract the downloaded release archive (`ZuCompleluxe-lite-v0.7.4-windows.zip`) into its own separate folder (e.g. `Downloads\ZuCompleluxe-lite\` or `Desktop\ZuCompleluxe-lite\`). The patcher will safely inject the necessary modules, assets, and code caves into your target game directory.

#### Step 1: Close the Game
Ensure *Zuma Deluxe* (`Zuma.exe`) is completely closed and not running in the background.

#### Step 2: Run the Patcher
Navigate to your extracted patcher folder and launch:
- **`ZuCompleluxe-lite.exe`** for the **Lite Edition** standalone native GUI/CLI patcher (or build from source via `build_app_lite.bat`).

> [!WARNING]
> **Deprecation Notice (`build_lite.bat`):**  
> The legacy Python/batch patcher script **`build_lite.bat`** is now **Deprecated** and will likely be **removed in the next release**. Please use **`ZuCompleluxe-lite.exe`** instead.

*(Tip: `ZuCompleluxe-lite.exe` starts without forcing UAC at startup (`asInvoker`). If your Zuma Deluxe is installed under protected system paths like `C:\Program Files (x86)\...`, you can either right-click and choose **"Run as administrator"** from the start, or run normally and click **Patch** / **Restore** / **Launch Game** — the Diagnostic Console will automatically prompt Windows UAC elevation on demand.)*

#### Step 3: Select Your Zuma Deluxe Folder
1. A Windows Explorer folder selection window will appear automatically.
2. Browse to and select your *Zuma Deluxe* installation directory (the folder containing `Zuma.exe`).
3. Click the **"Patch Folder"** (or **"Select Folder"**) button.

*(Note: If the graphical folder picker is closed or unavailable, the console will safely prompt you to paste your game path manually).*

#### Step 4: Choose Display Resolution
The console will ask you to select your preferred display resolution:
- **Option 1 (Default):** `640x480` — Authentic vanilla 4:3 resolution.
- **Option 2:** `800x600` — High-definition SVGA 4:3 with automatically synthesized high-res UI textures (`imagescustomres/`).
- **Option 3:** `Custom Resolution` — Enter any custom width and height $\ge 480 \times 320$ (e.g., `1280x720`, `1920x1080` FHD, `2560x1440` QHD, `3840x2160` 4K, or 21:9 Ultrawide).

#### Step 5: Automated Build & PE Injection
The builder pipeline automatically handles the entire installation process:
1. **Safety Backup**: Creates an untouched, byte-exact backup of your original executable at `<ZumaDir>\modules\bak\Zuma.exe` and archives vanilla manifests (`resources.xml`, `levels.xml`, `baDotz.gif`).
2. **Decompression**: Transparently decompresses UPX-packed executables to a clean baseline PE.
3. **Module Compilation**: Compiles the 11 Lite sidecar DLLs into `<ZumaDir>\modules\`:
   - `modules\zumadllchecker.dll` *(Mandatory Gatekeeper)*
   - `modules\zumacustommap.dll` *(Optional — Gauntlet Custom Maps)*
   - `modules\zumacplxcredit.dll` *(Optional — Developer Credits)*
   - `modules\zumatestingkit.dll` *(Optional — DevTester & Temple 5)*
   - `modules\zumadisplay.dll` *(Optional — Display Driver, F11 Fullscreen, Hardware Cursors)*
   - `modules\zumareshandler.dll` *(Optional — Resolution Engine & Asset Router)*
   - `modules\zumapriority.dll` *(Optional — Priority 0..20 Layer, Curve Pools & Earthquake Bake)*
   - `modules\zumablends.dll` *(Optional — Standalone 33 Affinity Blend Modes Engine)*
   - `modules\zumapathattr.dll` *(Optional — Curve Engine & Portal Teleportation Driver)*
   - `modules\zumaextraoption.dll` *(Optional — Extended In-Game Options Dialog & Locked Checkbox Renderer)*
   - `modules\zumacolorblind.dll` *(Optional — High-Contrast Glowing Colorblind Symbol Overlay Sidecar)*
4. **PE Injection**: Injects native code cave sections (`.zdata`, `.zldr`, `.zcm`, `.zcc`, `.ztk`, `.zprio`, `.zres`, plus `.png -> .jpg -> .gif` ImageLib swap) directly into `Zuma.exe`.
5. **Asset Synthesis**: Generates locked button sprites, Secret Temple 5 media, DevTester HelpScreen assets, colorblind `_baSymbol.jpg` / `_baDotSymbol.jpg` alpha sheets, and high-res UI graphics (`imagescustomres/`).
6. **Integrity Audit**: Runs `verify_pe.py --lite` to ensure 100% clean PE header compliance and export validity.

#### Step 6: Launch & Play!
1. Open your *Zuma Deluxe* game folder.
2. Launch **`Zuma.exe`**.
3. The **ZuCompleluxe Pre-Launch Gatekeeper** (`zumadllchecker.dll`) dialog will appear:
   - It displays detected game metadata, patch version (`ZuCompleluxe v0.7.4 Lite`), and the real-time presence of all 11 active modules (`[OMITTED]` for the 6 Full-only modules) in `modules\`.
   - Click **Run** to start the game!

---

### Restoring Vanilla Game (Unpatching)

ZuCompleluxe Lite uses a strictly non-destructive **Single-Backup Architecture**. If you ever wish to revert your game to 100% vanilla:
1. Navigate to your Zuma Deluxe folder: `<ZumaDir>\modules\bak\`.
2. Copy `Zuma.exe` from `modules\bak\` back into your root Zuma Deluxe folder, replacing the patched `Zuma.exe`.
3. *(Optional)* Delete the `modules\` and `imagescustomres\` folders.
4. Your game is now restored to its authentic vanilla state.

*(Inside `ZuCompleluxe-lite.exe`, clicking **Restore Original** performs this safely—dimming to 50% opacity and prompting **`Active Game Process`** with **`Restore Anyway`** / **`Go Back`** if `Zuma.exe` is still running.)*

---

### Building from Source (CMake & Python Packaging)

#### 1. Native MinGW Batch Build (Recommended Quick Build)
Ensure a 32-bit MinGW toolchain is available in `tools\w64devkit\bin\` (or `PATH`), then run:
```bat
build_app_lite.bat
```

#### 2. Standard CMake Build (C99 + Win32 Resources)
Uses [CMakeLists.txt](CMakeLists.txt) and [cmake/sources.cmake](cmake/sources.cmake) to run `zc_fullgame_gen lite` (generating `.build/fullgame_lite.rc` & `.build/zc_fullgame_lite.inc`), pack zlib-compressed `.zdll` sidecar bundles, build the 11 32-bit x86 Lite sidecar DLLs and the standalone `ZuCompleluxe-lite.exe`, and stamp valid PE timestamps/checksums:
```bat
:: Configure with 32-bit MinGW Makefiles and build
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build --parallel
```
*(Pass `-DZUCOMPLELUXE_BUILD_SIDECARS=OFF` if you only want to recompile `ZuCompleluxe-lite.exe` against existing sidecar DLLs.)*

#### 3. Python Builder Package (`pyproject.toml`)
The `builder/` PE-patching and asset toolkit includes PEP 621 / PEP 517 metadata ([pyproject.toml](pyproject.toml)) aligned with [builder/requirements.txt](builder/requirements.txt) (Python `>= 3.11`):
```bat
pip install -e .
```
Direct script execution (`python builder/verify_pe.py --lite ...`, etc.) remains fully supported.

---

### Command-Line & Automation Interface (CLI)

#### Official Project Build Command (1200x675 Widescreen Standard)

> [!IMPORTANT]
> The canonical resolution standard for ZuCompleluxe widescreen UI layout is **1200x675** (16:9).
> In non-interactive mode (`--non-interactive` / `/yes` / `-y`), resolution flags (`-w 1200 -h 675` or `--res 1200x675`) are **strictly enforced** by the builder script to prevent silent regressions to vanilla 640x480.

```cmd
:: Official Lite Edition Build Command
build_lite.bat --dir "<ZumaDir>" --non-interactive -w 1200 -h 675
```

For custom resolutions, headless deployments, batch modding, or automated testing, you can pass parameters directly:

```cmd
:: Patch Lite Edition with 1080p resolution in non-interactive mode
build_lite.bat -d "C:\Games\Zuma Deluxe" -w 1920 -h 1080 /yes

:: Patch Lite Edition at 800x600 SVGA
build_lite.bat -d "C:\Games\Zuma Deluxe" --res 800x600 -y
```

#### Supported CLI Options:

| Option | Shorthand | Description | Default |
| :--- | :--- | :--- | :--- |
| `--dir <path>` | `-d <path>` | Path to the target Zuma Deluxe installation folder | Interactive Picker |
| `--width <w>` | `-w <w>` | Target game width in pixels (minimum: `480`) | Required in non-interactive mode |
| `--height <h>`| `-h <h>` | Target game height in pixels (minimum: `320`) | Required in non-interactive mode |
| `--res <WxH>`  | | Combined resolution shortcut (e.g. `--res 1200x675`) | Required in non-interactive mode |
| `--non-interactive` | `/yes`, `-y` | Run silently without any interactive prompts | Disabled |
| `--cli` | `-c` | Enable headless CLI mode in standalone `ZuCompleluxe-lite.exe` | GUI Mode |
| `--restore` | | Restore original vanilla game executable and files (supports custom exe names) | Disabled |
| `--full-game` | | Select Full-Game deployment mode (`ZuCompleluxe-lite.exe`) | Configured default |
| `--patch-only` | | Select Patch-Only deployment mode (`ZuCompleluxe-lite.exe`) | Configured default |
| `--exe <name>` | | Explicit target executable filename inside `--dir` | Auto-detected |
| `--comp-mask <hex>` | | Hexadecimal 140-bit component toggle bitmask for Patch-Only automation | Lite defaults |
| `--log-file <path>` | | Append clean diagnostic log output to a file (also used for live UAC streaming) | Console only |

---

### Troubleshooting & FAQ

- **Error: "Target executable is already patched with ZuCompleluxe sections"**:
  - The patcher prevents double-patching an already-modified executable to protect binary integrity.
  - *Solution:* If you want to change resolutions or re-patch, copy the clean backup from `modules\bak\Zuma.exe` back to the root folder first, or delete the patched `Zuma.exe` and restore it from `modules\bak\`.
- **Antivirus warning on `upx.exe`**:
  - `builder/.tools/upx.exe` is fetched directly from the official UPX GitHub repository with SHA-256 verification solely to decompress retail Zuma executables. Some antivirus software flags UPX with heuristic false positives. It is completely safe.
- **Permission Denied / Access Denied when patching, restoring, or launching**:
  - If your game is in `C:\Program Files`, `C:\Program Files (x86)`, or another NTFS-protected directory, Windows restricts write access for standard users.
  - *Solutions:*
    1. When clicking **Patch**, **Restore**, or **Launch Game** in `ZuCompleluxe-lite.exe`, accept the on-demand Windows Administrator (UAC) prompt triggered by the Diagnostic Console (cancelling UAC aborts safely with an error).
    2. Right-click `ZuCompleluxe-lite.exe` (or legacy `build_lite.bat`) and choose **"Run as administrator"** from the start.
    3. Move your Zuma Deluxe folder outside `Program Files` to a user-writable folder (e.g., `D:\Games\Zuma Deluxe`).
- **Can I run `build_lite.bat` multiple times?**
  - Yes! Because the original vanilla executable is safely archived in `modules\bak\Zuma.exe`, the patcher always uses the clean backup as its source baseline whenever re-patching.

---

### Activating Developer Testing Mode (`DevTester`)
To enable the built-in **`DevTester`** profile (unlocking all 12 Adventure stages, Secret Stage 13 / Temple 5, all Gauntlet maps at Sun God rank, Middle Mouse Button instant win, and the custom DevTester Guide without modifying your save files):
- Create an empty file named `zumatest.log` in your Zuma Deluxe root folder.
- Launch `Zuma.exe`, click **Run** in the Dependency Checker dialog, open **Change User**, and select **`DevTester`**.
- Delete or rename `zumatest.log` at any time to return to normal gameplay.

---

## License & Legal Disclaimer

- **Trademarks & Copyrights**: *Zuma* and *Zuma Deluxe* are registered trademarks and copyrights of **PopCap Games, Inc.** (a subsidiary of **Electronic Arts Inc.**). The retail edition analyzed in this project originates from the **GameHouse, Inc.** distribution channel.
- **Non-Commercial Research**: This repository is an independent reverse engineering and software preservation project conducted strictly for educational and interoperability purposes under statutory exemptions (e.g., 17 U.S.C. Section 1201(f)). It is not affiliated with or endorsed by PopCap Games, Electronic Arts, or GameHouse.
- **No Assets Distributed**: This repository does not distribute any proprietary game assets (such as `.pak` archives, audio tracks, or retail executables). Users must legally own an authentic retail copy of *Zuma Deluxe* (v1.0.0.1) to apply the patches.
- **Source License**: All original code, scripts in `builder/`, and sidecar libraries in this repository are authored by [Rizky Bayuu](https://github.com/rizkybayuu) and contributors and licensed under the **GNU General Public License Version 3 (GPLv3)** with an **Additional Permission under GPLv3 Section 7 for Non-Commercial Runtime Interoperability** (automatically revoked upon commercial or closed-source bundling); see [LICENSE.md](LICENSE.md) for full terms and third-party notices.
- **Official Collaboration & Extra Spheres Credits**:
  - **Collaborator**: Special thanks to **JCB** (also known as **Jacob** / [JCB Game Studios](https://www.youtube.com/channel/UCBM_XH5JYb8zZi8RMLl6ysg) on YouTube, [JCBGameStudios](https://github.com/JCBGameStudios) on GitHub) for collaborating with the project and creating the official handcrafted 5 extra sphere assets (Black, Cream, Cyan, Navy, Orange) specifically designed for *Zuma Compleluxe*.
  - *Note on GitHub availability*: The developer's GitHub profile may return HTTP 404 for public visitors due to regional/sanctions restrictions affecting developers in the Russian Federation, but Jacob actively collaborates on project repositories and accepts private repository collaboration invitations.
  - *Asset Licensing*: By mutual agreement between Jacob and Rizky Bayuu, the extra sphere assets remain contributor IP and follow the project's strict non-commercial community license and Third-Party IP Disclaimer in [LICENSE.md](LICENSE.md).

