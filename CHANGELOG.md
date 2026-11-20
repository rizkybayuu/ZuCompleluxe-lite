# Changelog

All notable changes to the **ZuCompleluxe** framework will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

---

## [0.7.3] - 2026-11-20

### Added
- **Art Designer Credit (`src/zumacplxcredit.dll.c`)**:
  - Expanded the extended credits table to `46` entries (`ZCC_CREDITS_TOTAL = 46`), adding **`Art Designer`** (`RizyDr "OrbSlingers"`) right after `Jacob "JCB Game Studios"` above the interactive `GitHub` button.
- **Layout Element Visibility Control (`visible="true|false"`, `src/zrh_layout.{h,c}`, `src/zumareshandler.dll.c`, `assets/*/properties/layout.xml`)**:
  - Added `visible="true|false"` across `40` layout elements (`12` MainMenu, `13` Adventure, `10` Gauntlet, `5` MoreGames) with `parse_xml_attr_bool()`, `ApplyWidgetVisibility()` (`Widget::SetVisible` `+0x10`, `mVisible` `+0x19`, `mMouseVisible` `+0x1A`), `15` verified MainMenu hooks (`MMSky`, `AdventureBtn`..`QuitBtn`, `WelcomeText`, `UserSwitchText`, `FrogEyes`, `Hat`/`EyeBlink`, `Sun`/`Sun1`, `MMSun`), Adventure/Gauntlet/MoreGames guards, and `[ZRES_VIS]` logging.
  - Added `assets/full-game/properties/layout.xml` setting `visible="false"` on vanilla 2D `<MMSky>`, `<FrogEyes>`, `<Hat>`, `<Sun>`, and `<MMSun>` for the 3D Main Menu scene (while `assets/patch-only/properties/layout.xml` and `zc_asset_patcher.c` default every element to `visible="true"`).
- **Composite Multi-Target Button & Trigger Mask Engine (`<CompositeButton>`, `src/zrh_layout.{h,c}`, `src/zumareshandler.dll.c`, `src/app/zc_asset_patcher.{h,c}`)**:
  - Added `<MainMenu space="1200x675">` canvas-space coordinate projection (`MainMenuSpaceX`/`MainMenuSpaceY`) and `<CompositeButton>` / `<Part>` XML parsing (`ZRH_CompositeButton`, `ZRH_CompositePart`).
  - Implemented dynamic `ZumaButton` vtable hooking (`dtor` `+0x00`, `Draw` `+0x40`, `IsPointVisible` `+0x78`) with single-draw-per-frame deduplication (`g_mm_draw_gen`, `last_draw_gen`, `last_draw_frame`) and pixel-accurate trigger-mask hit testing (`black=false`, `white=true`) driving `mmbutton.png` (`7` cells: normal + Adventure/Gauntlet/Options hover & down) from `mmbutton_trigger.jpg` (`3` cells).
  - Extended `zc_asset_patch_xml_and_media()` to inject `MM_BUTTON` (`cols="7"`) and `MM_BUTTON_TRIGGER` (`cols="3"`) into `<Resources id="MainMenu">` of `properties/resources_extra.xml` strictly in Full-Game Mode when `mmbutton` is deployed (omitted cleanly in Patch-Only Mode while retaining runtime DLL support).
- **Adaptive Native-Alpha Mask Protection & Non-Destructive Backup (`src/app/zc_resource.{h,c}`, `src/app/zc_pe_patcher.c`, `src/app/zc_image_scaler.c`, `src/zumareshandler.dll.c`)**:
  - Added header-level native-alpha detection (`zc_file_has_native_alpha()`, `zrh_file_has_native_alpha()`) for `.png` (color types `4`/`6` or `tRNS`) and `.webp` (`VP8X`/`VP8L` alpha).
  - Added `zc_resource_backup_native_alpha_masks()` to back up legacy `_<stem>.*` / `<stem>_.*` masks (`.webp`, `.png`, `.jpg`, `.jpeg`, `.gif`) into `bak/images/` (fully restored via `--restore`), runtime legacy mask suppression in `zumareshandler.dll` (`[ZRES_ALPHA]`), and `zc_image_scaler.c` skip-scaling for superseded `mmarcadebutton`/`mmgauntletbutton`/`mmoptionsbutton` when `mmbutton` is present.

### Changed
- **Level & Menu CPU/GPU Performance Optimization (`src/zumablends.c`, `src/zumareshandler.dll.c`)**:
  - **Specialized SSE2 SIMD Blend Loops & Zero-Add D3D7 Skip (`src/zumablends.c`)**:
    - Refactored `sse2_blend_row_fast` into specialized `noinline` SSE2 helpers (`sse2_blend_row_hardlight` via XOR sign-flip symmetry + branchless binary `{0,255}` alpha fast-path, `sse2_blend_row_multiply`, `sse2_blend_row_screen` via `sse2_alpha_mix_u8` and `sse2_div255_epu16`), eliminating XMM register spills and redundant alpha-lerp arithmetic.
    - Added SSE2 `populate_hw_hardlight_sse2` and `populate_hw_single_sse2` (`Multiply`/`Screen`), fixed the Pass 2 `s_hw_supported[3]` validation check, and added `has_add` tracking so D3D7 Pass 2 `Add` texture uploads (`zhu_img_bits_changed`) and full-screen quads are skipped completely whenever RGB Add is zero (`0` pixel diffs across `test_sse2_blends.exe`).
  - **Version Synchronization (`v0.7.3`)**:
    - Bumped version strings and manifests to `v0.7.3` across `src/app/zc_update.h`, `src/zumadllchecker.dll.c`, `res/app_lite.manifest`, `res/zucompleluxe_lite.rc`, `CMakeLists.txt`, `pyproject.toml`, `builder/__init__.py`, `build_app_lite.bat`, `README.md`, and `CHANGELOG.md`.
  - **Revised HD 3D Screen PNG Fallbacks & Full-Game Main Menu Assets (`assets/full-game/imagescustomres/`, `assets/full-game/properties/layout.xml`)**:
    - Replaced legacy `loadingscreen.jpg` and deprecated `loadingscreen_overlay.png` with static `1200x675` PNG fallbacks `loadingscreen.png` and `mmscreen.png` (so Lite resolves them cleanly via native `.png -> .jpg -> .gif` order without `zumawebploader.dll`), and deployed native-alpha Main Menu buttons (`mmbutton.png`, `mmbutton_trigger.jpg`, `mmmoregamesbutton.png` (`ABOUT`), `mmquitbutton.png`), revised `loaderbar.jpg` / `_loaderbar.jpg`, and `assets/full-game/properties/layout.xml`.
  - **Lite Exclusion Alignment for `zumatransition.dll` (`6` Full-Only Omitted Sidecars)**:
    - Updated `zumadllchecker.dll`, `zc_update.c`, `zc_clay_ui.{h,c}`, `zc_resource.{h,c}`, `zc_pe_stages.c`, `zc_pe_patcher.c` (`--restore` cleanup for `properties\overlay.xml` and `properties\transitions.xml`), `build_lite.bat`, `builder/patch_imports.py`, `builder/verify_pe.py`, and `builder/zc_fullgame_gen.c` (skipping `transitions/` subdirectories in Lite builds so Full-only animated screen transitions remain omitted cleanly in Lite without extra asset bloat).

### Fixed
- **`ZuCompleluxe Project` Title Resilience on Credits Screen (`src/zumacplxcredit.dll.c`)**:
  - Replaced the unhooked `55 8B EC` prologue check at `rva_draw_image_rect + 0xE0` with `zhu_get_graphics_fns` AOB/on-disk resolution (`zuma_hook_util.h`) and fallback `0xE9` trampoline acceptance so `Graphics::DrawImage(dst, src)` always resolves cleanly even when hooked by prior DLLs, and guarded entry `38` text suppression unless glyph drawing succeeds.
- **GauntletScreen Per-Frame `SlowStretchBlt` Bottleneck (`src/zumareshandler.dll.c`)**:
  - Added cached bilinear pre-scaled `MemoryImage` thumbnail rendering (`bilinear_stretch_crop`, `get_cached_scaled_gaunt_thumb`) inside `hk_draw_gauntlet_thumbnail`, keyed on source image pointer, `mBitsChanged` + 16-pixel CRC signature, and target dimensions so `GauntletScreen` draws `1:1` via `DrawImg` instead of running PopCap's software `SlowStretchBlt` every frame.
- **`<MainMenu>` Tag Resolution & `Sexy::Widget` Visibility Offsets (`src/zrh_layout.c`, `src/zumareshandler.dll.c`)**:
  - Skipped self-closing `<MainMenu ... />` button tags inside `<AdventureButtons>`/`<GauntletButtons>` so `<MainMenu space="1200x675">` and `<CompositeButton>` always resolve cleanly, and corrected `Sexy::Widget` visibility checks/writes to `+0x19` (`mVisible`) and `+0x1A` (`mMouseVisible`) instead of `+0x18` (`mDirty`).

### Removed
- **Deprecated Split Loading Screen Overlay (`assets/full-game/imagescustomres/`)**:
  - Removed deprecated `loadingscreen_overlay.png` and old `loadingscreen.jpg` (superseded by the single revised `1200x675` `loadingscreen.png` fallback).

## [0.7.2] - 2026-11-18

### Added
- **Decoupled Priority & Blending Sidecars (`zumapriority.dll`, `zumablends.dll`, `src/zuma_hook_util.h`)**:
  - Split `zumapriolayer.dll` into focused, independently composable modules:
    - `zumapriority.dll` (`src/zumapriority.c`, `.h`, `.def`) unifying Priority `0..20` rendering across XML sprites/cutouts, Earthquake Bake, and curve/ball/shadow/sparkle Z-order layers.
    - `zumablends.dll` (`src/zumablends.c`, `.h`, `.def`) as a standalone engine implementing all **33 Affinity blend modes** (`Normal`..`Erase`) with dual-backend **D3D7 GPU hardware + Runtime SSE2 128-bit SIMD** acceleration for `HardLight`, `Multiply`, and `Screen`.
  - Added shared `src/zuma_hook_util.h` for 100% AOB dynamic resolution, on-disk baseline fallback (`zhu_find_pattern_on_disk`), `DDImage` constructor/destructor/vtable detection (`zhu_get_ddimage_ctor`, `zhu_get_ddimage_dtor_and_vtbl`, `zhu_is_ddimage`), and safe trampoline chaining across sidecars.
- **Hybrid D3D7 GPU Hardware + Runtime SSE2 SIMD Blend Engine (`src/zumablends.c`, `src/zuma_hook_util.h`)**:
  - Implemented `ZBL_HwBlendHook` (`.zprio` Cave G) + an 8-slot LRU managed `DDImage*` texture cache with `DDImage::~DDImage` auto-eviction for native D3D7 1-pass (`Multiply`, `Screen`) and 2-pass (`HardLight`) hardware blending whenever `is_3d == 1` and `ValidateDevice` confirms support.
  - Added CPUID-detected **128-bit SSE2 SIMD** vectorization (`sse2_blend_row_fast` using `_mm_mullo_epi16`, branchless `(t + (t >> 8)) >> 8` `div255`, and 4-pixel `sa == 0` skipping) for `HardLight`, `Multiply`, and `Screen` whenever software `Lock/Unlock` runs (`is_3d == 0` or D3D7 fallback), verified at `0` pixel diffs across `2,430,000` `1200x675` test pixels.
- **100% Adaptive `assets/full-game/` Pipeline & Non-Destructive Backup (`builder/zc_fullgame_gen.c`, `src/app/zc_resource.*`, `src/app/zc_image_scaler.*`, `src/app/zc_asset_patcher.*`, `src/app/zc_pe_patcher.c`)**:
  - Added pure-C `builder/zc_fullgame_gen.c` (with zlib PNG encoding and automatic `.webp` -> RGBA `.png` conversion into `.build/lite_fullgame/` when building Lite) to dynamically scan every domain directory under `assets/full-game/` (`levels/`, `imagescustomres/`, etc.) from RCDATA base `2400`.
  - Implemented Option-A conflict-only backups (`bak/<domain>/`) that leave unrelated vanilla files untouched, **2-domain backups** (`bak/images/` + `bak/imagescustomres/`) whenever `assets/full-game/imagescustomres/` overrides a stem, `bak/.fullgame_deployed` state tracking across mode transitions (`Patch-Only` <-> `Full-Game` <-> `Restore Original`), and automatic skip-scaling for `imagescustomres/` overrides in Full-Game Mode.
- **HD Loading Screen, PNG Companion Overlay & Custom Loader Bar (`assets/full-game/imagescustomres/`)**:
  - Added custom `1200x675` HD `loadingscreen.jpg` paired with `loadingscreen_overlay.png` (`1200x675` static overlay auto-converted from Full's WebP via `zc_fullgame_gen`).
  - Added custom `562x62` `loaderbar.jpg` and `_loaderbar.jpg` alpha mask under `assets/full-game/imagescustomres/` with non-destructive two-domain conflict backups (`bak/images/`, `bak/imagescustomres/`) and skip-scaling in Full-Game Mode.
- **5 New Playable Custom Levels & Progression Roadmap (`assets/full-game/levels/`, `docs/level_progression_roadmap.md`)**:
  - Integrated `loopy`, `snakepit`, `groovefest`, `spaceinvaders`, and `triangle` alongside existing custom levels (with Lite-ready PNG overlays in `assets/full-game/imagescustomres/` and `levels/`), removed all trailing-`'c'` filename/XML suffixes across all 15 reconstructed levels, kept unique level `tzompantli` exclusive to Stage 1-6, and routed Stages 3/6/9/12 to `triangle` (Stage 13 remains `dummy`).
  - Added `docs/level_progression_roadmap.md` documenting Stage 1–9 unique 3/4/5-curve levels, Stage 10–12 dual 6/7-curve levels, and the 8-planet Stage 13 Solar System plan.

### Changed
- **Lite Sidecar Expansion & PE Loader Alignment (`8` -> `9` Active Sidecars)**:
  - Expanded Lite Edition from 8 to **9 active sidecars** (`zumadllchecker.dll`, `zumapriority.dll`, `zumablends.dll`, `zumacustommap.dll`, `zumacplxcredit.dll`, `zumatestingkit.dll`, `zumadisplay.dll`, `zumareshandler.dll`, `zumapathattr.dll`), clearly marking all 5 Full-only sidecars (`zumawebploader.dll`, `zumawebpplayer.dll`, `zumaoverlay.dll`, `zumaextrapath.dll`, `zumaextracolor.dll`) as `[OMITTED]` in `zumadllchecker.dll` and the Lite About modal (`src/app/zc_update.c`).
  - Removed curve/ball/sparkle priority `0..20` code from `zumapathattr.dll` (now focused strictly on Curve Version 1 float32, `ZPV1` trailer, and portal teleportation) and delegated all Priority `0..20` layers to `zumapriority.dll`.
  - Expanded `zc_stage_imports()` static arrays from `10` to `24` slots in `src/app/zc_pe_stages.c` and aligned `zc_pe_stages_ext.c`, `src/app/zc_clay_ui.c` (`decode_comp_mask` backward compatibility in `zc_config.c`), `build_app_lite.bat`, `build_lite.bat`, `builder/bootstrap.bat`, `builder/patch_imports.py`, `builder/patch_priolayer.py`, `builder/patch_assets.py`, `builder/update_level_resources.py`, and `builder/verify_pe.py`.
- **Universal `.png -> .jpg -> .gif` Image Lookup Priority (`zc_pe_stages.c`, `zc_site_resolver.*`, `builder/patch_anim_hook.py`)**:
  - Dynamically resolved `ImageLib::GetImage` JPG/PNG branch probes via AOB so Lite Edition tries `.png` before `.jpg` and `.gif` consistently across `imagescustomres/` and `images/`, and replaced legacy hardcoded `.anim` VAs in `builder/patch_anim_hook.py` with 100% unique AOB resolution.
- **CMake & Version Synchronization (`CMakeLists.txt`, `cmake/sources.cmake`, `v0.7.2`)**:
  - Synchronized `CMakeLists.txt` and `cmake/sources.cmake` with `zumapriority.dll`, `zumablends.dll`, and `zc_fullgame_gen`, and bumped version metadata to `v0.7.2` across `src/app/zc_update.h`, `src/zumadllchecker.dll.c`, `res/app_lite.manifest`, `res/zucompleluxe_lite.rc`, `CMakeLists.txt`, `pyproject.toml`, `builder/__init__.py`, `build_app_lite.bat`, `README.md`, and `CHANGELOG.md`.

### Removed
- **Legacy Monolithic Sidecar**: Removed `src/zumapriolayer.{c,h,def}`, hardcoded `custom_levels[]` cleanup lists in `zc_pe_patcher.c`, and legacy `c`-suffixed level directories under `assets/full-game/levels/`.

### Fixed
- **Gauntlet Thumbnail Resize Initialization (`src/zumareshandler.dll.c`, `src/zumadisplay.dll.c`)**:
  - Added `EnsureGraphicsFns()` guards at entry to `hk_draw_gauntlet_thumbnail`, `hk_cached_thumbnail_scale`, and `hk_draw_gauntlet_card`, plus `zhu_find_pattern_on_disk` fallback so Gauntlet thumbnails and stage cards scale consistently across custom resolutions regardless of lazy hook ordering.

## [0.7.1] - 2026-11-14

### Added
- **Pure-C Dynamic PE Patching Engine (`src/app/zc_pe_upx.*`, `zc_x86.*`, `zc_site_resolver.*`, `zc_pe_stages.*`, `zc_pe_stages_ext.c`, `zc_pe_stages_int.h`)**:
  - Replaced static/embedded master PE template extraction (`IDR_EXE_ZUMA_LITE`) with pure-C runtime PE construction directly from the user's retail `bak\Zuma.exe`.
  - Added native in-RAM UPX decompressor (`zc_pe_upx.c`: `NRV2B`, `NRV2D`, `NRV2E`, `LZMA`, plus `.upximp` import table reconstruction) so UPX-packed retail builds unpack transparently without spawning external UPX binaries.
  - Added dynamic AOB + x86 instruction analyzer (`zc_site_resolver.c`, `zc_x86.c`) and Lite PE cave section builders (`zc_pe_stages.c`, `zc_pe_stages_ext.c`) for `.zdata`/`.zldr`, `.zcm`, `.zcc`, `.ztk`, `.zprio`, and `.zres`.
- **Zlib-Compressed Sidecar Bundler & PE Timestamp/Checksum Tool (`builder/zc_zdll_pack.c`, `src/app/zc_resource.*`)**:
  - Packed sidecar DLLs as deflate-compressed `.zdll` resources (`ZDLL` container) instead of raw executables in `.rsrc`, decompressed cleanly in memory at patch time, and stamped valid PE `TimeDateStamp` + `OptionalHeader.CheckSum` values onto `ZuCompleluxe-lite.exe`.

### Changed
- **Adaptive Distributor & `zumares.dll` / `GARR` Handling (`zc_site_resolver.c`, `zc_pe_stages.c`, `zc_pe_patcher.c`)**:
  - **Case A (`GARR` + `zumares.dll` on disk)**: Preserves `zumares.dll` import and `GARR [RWX]`, routing `.zldr` execution cleanly into the GameHouse wrapper.
  - **Case B (No `GARR` / PopCap / Steam / RealArcade builds)**: Injects `.zdata` + `.zldr` directly around the resolved entry point and chains straight to `OEP_CRT` with zero `zumares.dll` dependency.
  - **Case C (`GARR` + `zumares.dll` import present, DLL missing)**: Bypasses GameHouse DRM wrapper cleanly without requiring `zumares.dll`.
- **Custom Stage & Curve Updates (`assets/full-game/levels/levels.xml`, `clawc/clawc.dat`)**:
  - Updated `clawc/clawc.dat` curve data and added `zupath1_dev_1..24` / `zupath1-dev-test` progression in `levels.xml` (`dummy` stage).
- **Build & Version Synchronization**:
  - Bumped version metadata to `v0.7.1` across `src/app/zc_update.h`, `src/zumadllchecker.dll.c`, `res/zucompleluxe_lite.rc`, `res/app_lite.manifest`, `CMakeLists.txt`, `cmake/sources.cmake`, `pyproject.toml`, `builder/__init__.py`, `build_app_lite.bat`, `README.md`, and `CHANGELOG.md`.

### Removed
- **Antivirus False-Positive Triggers (`zc_config.*`, `res/zucompleluxe_lite.rc`, `CMakeLists.txt`, `build_app_lite.bat`)**:
  - Removed embedded retail template (`IDR_EXE_ZUMA_LITE` / `bin/Zuma_lite.exe`) from `.rsrc`.
  - Removed `-lcrypt32` DPAPI linkage from link targets (`Lite` requires no GitHub login).
  - Removed `-Wl,--no-insert-timestamp` from link steps so PE headers retain real build timestamps.

### Fixed
- **`zumares.dll was not found` & `0xC0000005` Startup Crash Across Retail Distributions (`zc_pe_stages.c`)**:
  - Fixed `zumares.dll was not found` errors when applying v0.7 builds to PopCap, RealArcade, Steam, UPX-packed, or standalone GameHouse folders lacking `zumares.dll`.
  - Stripped not only `zumares.dll` but also `GARR`-scoped import descriptors (such as GameHouse's `kernel32.dll` `GetModuleHandleA` thunk at `0x001895D8`) when adapting `GARR` -> `OEP_CRT` and marking `GARR` read-execute (`[RX]`), covering both static `zumares.dll` imports and dynamic `LoadLibraryA` `GARR` wrappers without `0xC0000005` crashes.
  - Updated `zc_pe_verifier.c` and PE stage compilation to build cleanly under `-O2 -Wall -Wextra -Werror`.
- **Unwanted `zumatest.log` Auto-Creation & CLI `--restore` (`src/zumapriolayer.c`, `src/app/zc_main.c`)**:
  - Guarded `open_priolayer_log()` in `zumapriolayer.c` so `zumapriolayer.dll` only appends diagnostics when an opt-in `zumatest.log` sentinel already exists on disk (matching all other sidecar DLLs and eliminating automatic `zumatest.log` creation in end-user game folders).
  - Updated CLI `--restore` handling to automatically enable non-interactive execution without opening the GUI window.

## [0.7] - 2026-11-13

### Added
- **Native Standalone Executable & Modernized Clay UI (`ZuCompleluxe-lite.exe`)**:
  - Re-engineered the Lite patcher into a standalone, pure C99 Win32 desktop application with zero external Python or Pip runtime dependencies.
  - Powered by the `nicbarker/clay` high-performance UI layout engine with double-buffered GDI rendering, embedded Atkinson Hyperlegible & JetBrains Mono fonts, Windows 11 Light/Dark DWM theming (`DWMWCP_ROUNDSMALL`), and owner-drawn menus matching ZuPather styling.
  - Dual segmented operational modes:
    - **Full-Game Mode**: Turnkey 1200x675 HD (16:9) modded game package with bundled custom stages (1-1 to 2-3) using `1200x675` PNG overlays and locked Lite core component dependencies.
    - **Patch-Only Mode**: Customizable modding mode defaulting to 640x480 vanilla with selectable resolution presets, custom W x H inputs, and granular checklist controls for Lite components.
  - **Preferences, Patch Presets & Auto-Updater**: Separated **Preferences** (theme, auto-update, console behavior, safeguards) and **Patch Presets** dialogs, one-click Restore, plus full CLI headless automation (`--patch-only`, `--full-game`, `--dir`, `-y`, `--restore`, `--screenshot`).
  - **Live Diagnostic Console & Active Game Safeguards**: Automatic folder inspection, real-time `Zuma.exe` detection with a **`Quit Game`** control, dimmed **`Patch Zuma Deluxe`** / **`Restore Original`** buttons prompting **`Active Game Process`** (**`Patch Anyway`** / **`Restore Anyway`** vs **`Go Back`**), and **`6. Active Game Process Warning (Patch / Restore)`** in Preferences -> Safeguards.
- **Standardized CMake Build, Python Packaging & GitHub CI (`CMakeLists.txt`, `cmake/sources.cmake`, `pyproject.toml`, `.github/workflows/ci.yml`)**:
  - Added repository-standard `CMakeLists.txt` and `cmake/sources.cmake` registering `ZuCompleluxe-lite.exe` (`ZC_BUILD_LITE`), Win32 resources (`res/zucompleluxe_lite.rc`), and the 8 32-bit x86 Lite sidecar DLL targets (with `-DZUCOMPLELUXE_LITE=1` where applicable and CI object-build fallback when retail `bin/Zuma_lite.exe` is absent).
  - Added PEP 621 `pyproject.toml` and `builder/__init__.py` (`zucompleluxe-lite`, `requires-python >= 3.11`), updated `.gitignore`, and added `.github/workflows/ci.yml` for automated Windows MinGW32 CMake + Python build verification.
- **Complete Standalone Lite Build Package & 3 New Custom Stages (`build_app_lite.bat`, `src/app/`, `res/`, `assets/full-game/levels/`)**:
  - Synced full native standalone app builder (`build_app_lite.bat`, `src/app/`, `res/zucompleluxe_lite.rc`, builder scripts) into `ZuCompleluxe-lite` alongside 3 new playable custom stages (`tiltspiralc`, `underoverc`, `warshakc`) using `1200x675` PNG overlays while preserving Lite edition omissions (no WebP, no multi-path 4..10, and no 12-ball color extensions).
- **Architectural Driver Consolidation (`zumapathattr.dll` Supersedes `zumateleport.dll`)**:
  - Consolidated the experimental portal teleportation driver (`zumateleport.dll`, first introduced in `v0.6.2`) into the unified `zumapathattr.dll` sidecar.
  - `zumapathattr.dll` now serves as ZuCompleluxe's unified curve attribute, unconstrained float32 trailer (`ZPV1`), portal teleportation, and extended multi-layer priority engine.
  - Seamlessly operates in tandem with `zumapriolayer.dll` (first introduced in `v0.6` for high-priority sprites and 33 Affinity blend modes).
- **Universal Multi-Layer Priority System (Priority Layers 0..20 Interleaving)**:
  - Extended rendering across all 21 priority depth layers (`0..20`, Max 20) for rolling marbles, shadows, cutouts, and path preview sparkles (`Curve::AddPathSparkles`).
  - Implemented an independent extended sparkle engine (`g_ext_sparkles[21][1024]`, lifecycle update, and additive blend drawing) to safely process priority tiers `5..20` without touching vanilla PopCap `SparkleMgr` memory limits (preventing heap overflow and memory corruption).
  - Patched State 1 Intro loop (`0x0042642B`) limit from 5 to 10 (`cmp esi, 10`), rendering elevated track cutouts and path preview sparkles during the level intro phase.
  - Connected `ZPA_DrawLayerBalls` and `ZPL_DrawHigh` (`zumapriolayer.c`) to render sparkles for layers 10..20, correcting `SparkleMgr*` pointer resolution (`level + 0x7C`) and ensuring seamless Z-order interleaving (Cutout -> Sparkle -> Shadow -> Ball) across all 21 layers (0..20) in both State 1 Intro and State 2 Active Gameplay.
  - Clarified Zuma Deluxe Vanilla vs ZuCompleluxe limits: Vanilla PopCap engine natively allocates 5 depth layers (`0..4`) across `BallDrawer`, `HoleMgr`, `CurveMgr`, and `SparkleMgr` (retail levels only used `0` and `1`). Priority `5..20` exceeds vanilla allocations and corrupts heap memory with an immediate `0xC0000005 Access Violation`. ZuCompleluxe v0.7 safely expands curve priority handling to all 21 layers (`0..20`, Max 20).
- **Memory Safety & Multi-Layer Bounds Protection**:
  - Preserved `ECX` (`BallDrawer*` thiscall instance pointer) across all ball and shadow dispatch hooks (`Hook_BallDrawerPushBall`, `Hook_BallDrawerPushShadow`, and `Hook_BallDrawerDraw`), guaranteeing `BallDrawer` state stability during intensive multi-layer rendering.
  - Added defensive boundary validation `prio >= 0 && prio < 5` and `cnt < 1024` in `AddExtBall` and `AddExtShadow` before updating vanilla drawer arrays, alongside pointer sanity checks (`0x00010000 .. 0x7FFE0000`) on ball instances.
  - Hooked `CurveMgr::DrawHoles` (`0x00406D20`) with bounds verification (`prio >= 5 || prio < 0`), preventing out-of-bounds heap reads on stages using elevated priorities while allowing vanilla lists `0..4` to render normally.
- **Diagnostic Gatekeeper & Loader Update (`zumadllchecker.dll`, `.zldr`, build scripts)**:
  - Updated module registration and dynamic loader references from `zumateleport.dll` to `zumapathattr.dll`.
  - Aligned build summary and verification scripts to track `zumapathattr.dll` as the unified curve attribute engine.

### Changed
- **Driver Replacement**:
  - `zumateleport.dll` (introduced in `v0.6.2`) is fully replaced and superseded by `zumapathattr.dll` in `v0.7`.
  - Upgraded pre-launch gatekeeper module registry from `zumateleport.dll` to `zumapathattr.dll`.

### Deprecated
- **Legacy Batch Patcher (`build_lite.bat`)**:
  - Marked `build_lite.bat` as **Deprecated** in favor of standalone native `ZuCompleluxe-lite.exe` (`build_app_lite.bat`); the legacy `.bat` patcher is scheduled for removal in the next release.


### Fixed
- **Pattern Scanner Signature Hardening (`zumapriolayer.c`)**:
  - Replaced `xml_draw` pattern search with caller pattern in `BallDrawer::Draw` (`8B 4D 0C 53 57 E8 ?? ?? ?? ?? 8B 4D 10 53 57 E8`), resolving `0x00405AF0` dynamically with 100% uniqueness (exact 1 match) even when the function prologue contains patch caves.
  - Extended `AppPtr` signature to `55 8B EC A1 ?? ?? ?? ?? 8B 88 C0 04 00 00 8B 11` (exact 1 match in binary), eliminating ambiguous multi-match errors.
  - Corrected `ZPL_DrawHigh` cutout caller from `fn(&s->slot[idx], graphics, 0)` to `fn(hm, graphics, pri)`, ensuring `HoleMgr*` is passed cleanly and routed to `ZPL_GetListBase` via Site XD without stack or heap corruption.
- **`layout.xml` & `zumareshandler.dll` UI Layout Synchronization**:
  - Fixed pre-scaled `properties/layout.xml` coordinate handling (`g_layout.help_*` fields used directly without double-scaling), `ZRH_COORD_AUTO` fallback resolution, `ClampPushInt8` signed-byte overflow guards, `OptionsDialog` -> `HelpScreen` z-order promotion, and `HelpScreen` widescreen backdrop centering/pillar clipping.
- **Startup `HelpScreen` -> Stuck `PAUSED` Overlay (`zumareshandler.dll`)**:
  - Kept `HelpScreen` bounds at centered `4:3` `(0, 0, cw, ch)` in `hk_help_resize` (preserving child layout and `WidgetManager` translation) while adding a `Board::MouseDown` (`0x004fe8a4`) vtable guard (`hk_board_mousedown`) when `mHelpScreen` (`app + 0x5F4`) is active so clicks outside the `4:3` box (such as widescreen pillars) cannot reach `Board` and decrement `mPauseCount` out of sync (`0 -> -1`).
- **Lite Sidecar Omission Integrity, GitHub Button URL & Relative Paths (`zumadllchecker.dll.c`, `zumacplxcredit.dll.c`, `build_app_lite.bat`, `build_lite.bat`, `builder/bundle_levels.py`, `src/app/zc_clay_ui.c`)**:
  - Compiled `zumacplxcredit.dll` and `zumadllchecker.dll` cleanly with `-DZUCOMPLELUXE_LITE=1` (`v0.7`, `[OMITTED]` badges for the 4 Full-only sidecars, and in-game credits **GitHub** button opening `https://github.com/rizkybayuu/ZuCompleluxe-lite` cleanly without 404), and replaced developer-specific absolute paths with portable relative paths.
## [0.6.2] - 2026-11-08

### Added
- **Initial Portal Teleportation & Unconstrained Spacing Driver Prototype (`zumateleport.dll`)**:
  - Implemented an optional modular sidecar (`zumateleport.dll`) designed to modernize Zuma's path engine, resolve native PopCap binary parsing defects, and introduce instant portal teleportation (+1.00) and unconstrained ball spacing (>= 40.7 px). Note: In v0.7+, `zumateleport.dll` is superseded and consolidated into `zumapathattr.dll`.
    - **PopCap Curve Version 1 Memory Typo Fix**: Patched PopCap's in-memory version comparison typo where `CurveData::Load` mistakenly tested the global variable `[0x0052E0B8]` instead of `this->mVersion` (`[ebp-18h]+14h`), restoring native uncompressed float32 curve waypoint reading directly in memory without modifying on-disk executables.
  - **Hybrid ZPV1 Unconstrained float32 Waypoint Trailer Reader**: Added high-fidelity trailer parsing (`ZPV1`) appended at EOF of CURV Version 2 containers, enabling full sub-pixel path fidelity without 8-bit integer delta truncation.
  - **Explicit Teleport Snap Hook (`Hook_TeleportSnap`)**: Installed a zero-threshold teleport snap hook at `WayPointMgr::SetWayPoint` (`cmp byte ptr [edi+0x22], 0`) that instantly snaps balls across portal jump coordinates in a single frame, eliminating magic distance heuristics and preserving ultra-smooth loose motion.
  - **Portal-Safe Perpendicular & Smoothed Rotation Pre-Computation**: Pre-computes `vPerp`, `mRotation`, and `mAvgRotation` across a clamped `[i-10 .. i+11]` window around every teleport jump point `(i, i+1)` with `mHavePerpendicular = 1` and `mHaveAvgRotation = 1`, strictly isolating cross-screen chord vectors and preventing ball orientation distortion or uninitialized 0.0 rad snaps on exit waypoints.
  - **Anti-Stack-Garbage Memory Sanitizer**: Zero-initializes `pad[0..1]` across `CurveData`'s 12-byte waypoint buffers prior to parsing, guaranteeing vanilla curves never inherit uninitialized stack garbage as teleport flags.
  - **Zero Hardcoded Virtual Addresses**: Resolves all hook locations, return addresses, and internal PopCap function pointers dynamically via unique semantic AOB pattern signatures (`FindPattern`) with automatic relative offset calculation.
- **Diagnostic Gatekeeper Update (`src/zumadllchecker.dll.c`)**:
  - Registered `zumateleport.dll` at index 9 within the Gameplay Feature Modules table (`GAMEPLAY_MODULE_COUNT = 10`, `RES_MODULE_START = 10`).
  - Vertically expanded the dialog window client area to `646 x 539 px` to accommodate the new module with pixel-perfect spacing, checkbox controls, and Windows Light/Dark mode theming.
- **PE Section & Loader Integration (`builder/patch_imports.py`)**:
  - Injected dynamic loader support for `modules\zumateleport.dll` inside the `.zldr` section (`0x60000020 [RX]`), enabling graceful degradation to vanilla mechanics when the DLL is absent or unchecked.

### Changed
- **Patcher Build Scripts & PE Verification (`build_full.bat`, `build_lite.bat`, `builder/bootstrap.bat`)**:
  - Aligned sidecar compilation counters to `[FILE 1/12] .. [FILE 12/12]` in `build_full.bat` and `[FILE 1/8] .. [FILE 8/8]` in `build_lite.bat`.
  - Added `zumateleport.dll` to `:PrintBuildSummary` in `builder/bootstrap.bat`.
  - Linked standard math runtime (`-lm`) to support portal rotation trigonometry.
  - Synchronized and verified PE integrity checks across all 12 modules in Full and 8 modules in Lite via `builder/verify_pe.py`.

---

## [0.6.1.2] - 2026-11-06

### Fixed
- **InGameHUD Full-Screen Span & Board Canvas Decoupling (`zumareshandler.dll`)**:
  - Fully reverted `GetBoardCanvasSize()` capping that previously caused `inGameHUD` and in-game `Board` elements to be framed with outscreen brick textures and offset shifts (`bxo/byo`).
  - Restored in-game stage level coordinates to Top-Left `(0, 0)` spanning full screen width and height (`TARGET_W x TARGET_H`).
  - Excluded in-game `board` from `GetActiveBackdropClipBox()`, guaranteeing zero `outscreen.jpg` brick borders appear during active gameplay while preserving letterbox/pillarbox borders for menus and modal dialogs.
  - Restored full-screen canvas projection across all inGameHUD components (`menubar`, `lives_x`, `stage_cx`, `score_rx`, `zuma_x`, `menu_x`, `AdvLevelBanner`, `LivesBanner`, and stage completion frog waypoints).
  - Restored starfield spawn/wrap kill boundaries (`s_star_max_y = (float)TARGET_H;`) to prevent premature star despawning in space levels.
- **Portrait Scrolling Nebula Vertical Coverage (`patch_customres_assets.py`)**:
  - Updated `nebula1.jpg` procedural generation formula to `max(h, round(orig_h * (float(w) / float(orig_w))))`, ensuring the scrolling background spans at least full screen height `H` in Portrait resolutions (e.g. `900x1800`) to eliminate vertical cutoff and visual tearing.
- **Procedural Menubar Full Span Reconstruction (`patch_customres_assets.py`)**:
  - Restored `generate_menubar` call to use full resolution dimensions `(w, h)` instead of capped board canvas dimensions.
- **DevTester Assets Scaler & Manifest Synchronization (`patch_customres_assets.py`)**:
  - Fixed `patch_customres_assets.py` ignoring custom tags defined in `properties/resources_extra.xml` (`IMAGE_ADVTEMPLE5`, `IMAGE_ADVDOOR5`, `IMAGE_HELP_FRONT_DEV`, `IMAGE_HELP_BACK_DEV`, `IMAGE_TUT_TEMPLE5`), eliminating stale oversized assets in custom resolutions.
  - Removed `'advtemple5_tut'` skip filter, allowing tutorial preview graphics to scale proportionally with active screen resolution.
- **DevTester Help Screen & Map Screen Coordinate Synchronization (`zumatestingkit.dll`, `layout.xml`)**:
  - Fully synchronized `ZTK_DrawHelpScreen` with `<DevHelpScreen>` in `layout.xml` via dynamic struct config (`cfg->dev_help_title_x/y`, `cfg->dev_help_subtitle_x/y`, `cfg->help_dev_temple5_x/y`, `cfg->dev_help_demo_balls_x/y/spacing`, `cfg->dev_help_demo_mouse_x/y`, `cfg->dev_help_demo_click_x/y`, `cfg->dev_help_demo_clear_x/y`).
  - Dynamically scaled ball spacing (`raw_ball_sp * s`) and centered 5 balls and middle-click explosion demo animations cleanly.
  - Fixed Temple 5 and Door 5 alignment in `MapScreen` across portrait and non-standard aspect ratios.

## [0.6.1.1] - 2026-11-06

### Fixed
- **Modal Dialog Outscreen Clipping (`zumareshandler.dll`)**:
  - Implemented `IsMoreGamesActive()` to reliably detect active `MoreGamesScreen` widget states and apply strict 4:3 (`cw x ch`) outscreen clipping borders.
  - Relocated backdrop clip box bounds clamping (`vis_w/vis_h` bounded by `[cw, W]` and `[ch, H]`) outside backdrop image checks, ensuring robust letterbox/pillarbox outscreen rendering across custom aspect ratios.
- **Scrolling Nebula Height & Backdrop Aspect Ratio Preservation (`patch_customres_assets.py`)**:
  - Fixed `nebula1.jpg` procedural sizing to `max(h, round(orig_h * (w / orig_w)))`, ensuring scrolling starfields span full vertical height in portrait resolutions without visual cutoff or tearing.
  - Preserved natural aspect ratio on backdrops (aspect ratio > 1.35) during image resizing, eliminating horizontal stretching on 4:3 menu backdrops while preserving widescreen spans.

## [0.6.1] - 2026-11-06

### Added
- **Official Handcrafted Extra Spheres Mode (High Quality GIFs) & Community Collaboration (`builder/patch_assets.py`, `build_full.bat`)**:
  - Integrated official handcrafted 11-ball sprite sheets (`baBallBlack.gif`, `baBallCream.gif`, `baBallCyan.gif`, `baBallNavy.gif`, `baBallOrange.gif`) authored in collaboration with **Jacob / JCB** ([JCB Game Studios on YouTube](https://www.youtube.com/channel/UCBM_XH5JYb8zZi8RMLl6ysg), [JCBGameStudios on GitHub](https://github.com/JCBGameStudios)).
  - Added build-time sphere mode selection to `build_full.bat`: `--spheres=official` (Official Handcrafted GIFs, default) and `--spheres=legacy` (Algorithmic Palette LUT transformation).
  - Implemented dynamic sprite sheet row count detection (`detect_dynamic_ball_rows` in `builder/patch_assets.py`) that calculates frame counts from physical image dimensions and alphagrid masks, preventing sprite distortion.
  - Added dedicated collaboration & license acknowledgement in `LICENSE.md` and `README.md`.
  - Added Jacob "JCB" to the in-game developer rolling credits table (`zumacplxcredit.dll`).

### Fixed & Improved
- **Dynamic Widescreen Backdrop Auto-Centering & Outscreen Clipping (`src/zumareshandler.dll.c`)**:
  - Dynamically centers custom wide backdrops (e.g. 1057x675 or 1200x675 full widescreen) for `loadingscreen.jpg`, `mmscreen.jpg`, and `gauntscreen.jpg`.
  - Auto-shrinks `outscreen.jpg` brick borders proportionally: if the backdrop fills the full widescreen width, outscreen border margins shrink to 0 px.
  - Clears `Widget::mClip` (`w[0x1B] = 0`) in `Unclip()`, resolving the black void / clipping boundary on the right edge of stretched backdrops.
- **LoadingScreen Idle Hover Black Screen Bug Fix (`src/zumareshandler.dll.c`)**:
  - Removed full-screen black backbuffer clear (`FillBlack(g, 0, 0, W, H)`) in Graphics constructor hook, replacing it with targeted margin-only fills.
  - Automatically marks active widgets dirty in `Unclip()` (`if (w[0x19]) w[0x18] = 1;`), ensuring PopCap's dirty-rectangle invalidation loop redraws the screen even when the mouse cursor is stationary and not hovering over "CLICK HERE TO PLAY!".
- **Adventure Screen Composite Structure Restoration (`src/zumareshandler.dll.c`)**:
  - Completely removed individual sprite layer offsets (`AdvLayerOffsetX`), restoring all temple sprites (`IMG_ADVTEMPLE1..4`, `IMG_ADVMIDDLE`, `IMG_ADVTEMPLE2V`, `IMG_ADVTEMPLE3V`) to their native relative coordinates (`AdvTemplesX`, `AdvTemplesY`).
  - Anchors Adventure screen backdrop clipping to `IMG_ADVTEMPLE1` width, preventing temple destruction and misalignment.
- **Diagnostic Logging Enhancement (`src/zumareshandler.dll.c`)**:
  - Added structured diagnostic logging to `zumatest.log` for asset redirection (`[ZRES_FILE] REDIRECTED / FALLBACK`) and backdrop geometry (`[ZRES_BACKDROP] Screen=... DrawCentered: ...`).

## [0.6.0.7] - 2026-11-06

### Fixed & Improved
- **Dual-Branch DirectDraw & Direct3D Surface Blending Engine (`src/zumapriolayer.c`)**:
  - Implemented dual-branch rendering architecture in `blend_to_dd_surface` and `ZPL_DrawNode`:
    - **2D Software Rendering Mode (`mIs3D == 0`)**: Uses PopCap's native `DDImage::LockSurface` (slot 34, `0x0044CCA0`) and `DDImage::UnlockSurface` (slot 35, `0x004419E0`). Blends custom level blend modes (e.g. `spiralc` mode 14 Hard Light, Negation, etc.) directly into the locked DirectDraw backbuffer surface descriptor (`desc.lpSurface`) respecting clipping boundaries.
    - Eliminates the fatal backbuffer destruction caused by legacy CPU bits retrieval (`img_get_bits(dst_img)`) and subsequent `DDImage::BitsChanged` (`0x0044CD10`) / `DeleteDDSurface` (`0x00442400`), which previously destroyed `mSurface` and induced rapid DirectDraw reinitialization loops (`ZDISP_OnDDInit`) and screen glitching/flickering.
    - **3D Hardware Accelerated Mode (`mIs3D != 0`)**: Maintains Direct3D7 render target surface locking with `EndScene` / `GetRenderTarget` / `BeginScene`.
- **Diagnostic Log De-Spamming & Noise Reduction (`src/zumapriolayer.c`, `src/zumareshandler.dll.c`, `src/zumadisplay.dll.c`)**:
  - `src/zumapriolayer.c`: Filtered `XML-Blend:` logging to only record levels configured with non-normal blend modes (`e->blend_mode != 0`). Reduced hardware hook diagnostic limits (`s_logged_hw_calls`, `s_logged_drawnode`, etc.) to at most 2 entries.
  - `src/zumareshandler.dll.c`: Capped Gauntlet thumbnail runtime transform logging (`[GAUNT_RUNTIME] GauntThumb:`) to 2 entries. Capped Vectored Exception Handling crash guard reports (`[ZRES-GUARD]`) to at most 3 entries across the entire game lifecycle.
  - `src/zumadisplay.dll.c`: Filtered window subclassing in `hk_CreateWindowExA` to main game windows only, deduplicating subclass logging to once per unique HWND. Capped `ZDISP_OnDDInit` and `HookPrimarySurface` logs to at most 5 and 3 entries respectively.
- **Toolchain Standardization & Persistent C-Runtime Cache (`builder/bootstrap.bat`)**:
  - Removed volatile local cache override (`ZIG_GLOBAL_CACHE_DIR=%CD%\.build\zigcache`), allowing Zig CC to use the persistent `%LOCALAPPDATA%\zig` cache across all builds. Eliminates cold-cache recompilation of 8,700+ C-runtime objects on every run, reducing rebuild time from 15+ minutes down to 2-3 seconds.
  - Added Windows Console QuickEdit mode disabling via Python ctypes to prevent accidental click-to-pause hangs during compilation.
  - Added automatic orphan `.lock` cleanup when `zig.exe` is idle and displayed an informative warm-up notice on clean/first-time builds.
- **Pre-Flight Disk Space Monitor & Intelligent Compiler Diagnostics (`builder/toolchain_util.py`, `builder/bootstrap.bat`)**:
  - Pre-flight verification of free storage space across cache (`%LOCALAPPDATA%`) and workspace target drives, alerting immediately if free disk is critically low (< 500 MB).
  - Interactive toolchain C-Runtime warm-up probe with live progress timer, displaying elapsed seconds every 3s during cold-cache setup so the console never appears frozen.
  - Real-time compile telemetry displaying exact sources, compiler toolchain, elapsed time, and output binary byte size (`[OK] <dll> built in X.Xs (XX,XXX bytes)`).
  - Automated root-cause error diagnosis on compile failures (identifying disk-full, missing files, or permission restrictions).
  - Verified deployment engine with process lock detection, providing an immediate diagnostic alert when target sidecar DLLs cannot be overwritten because `Zuma.exe` is running in the background.

## [0.6.0.6] - 2026-11-05

### Fixed & Improved
- **DirectDraw 2D Software Rendering Engine & Clip Rect Hardening (`src/zumareshandler.dll.c`)**:
  - Clamped root graphics destination dimensions and clipping rectangles in `hk_rootgfx` against the actual surface bounds of `theDestImage`.
  - Prevents DirectDraw 2D software compositors (`NormalFillRect`, `NormalBlt`, `FillBlack`) from writing past surface allocations (`VirtualAlloc` page boundaries) when running in custom widescreen resolutions (1200x675) with 3D Hardware Acceleration disabled.
- **Comprehensive 2D Software Blitter Exception Recovery (Full & Lite Editions)**:
  - Extended Vectored Exception Handling (`ZRES_VehHandler`) to cover all 6 DirectDraw 2D software blitter routines in `DDImage`:
    - Method 30 (`NormalBlt`, `0x00444460 -> 0x00446663`, recovering at `0x00446664`)
    - Method 32 (`BltRotated`, `0x00442580 -> 0x00443375`, recovering at `0x00443376`)
    - Method 33 (`StretchBlt`, `0x00443390 -> 0x00443C64`, recovering at `0x00443C65`)
    - Method 28 (`NormalFillRect`, `0x00443CC0 -> 0x00444156`, recovering at `0x00444157`)
    - Method 29 (`NormalDrawLine`, `0x00444170 -> 0x00444444`, recovering at `0x00444445`)
    - Method 31 (`NormalBltMirror`, `0x00446680 -> 0x00447746`, recovering at `0x00447747`)
  - Ensures seamless stack frame unwinding (`Esp` realignment) and clean invocation of `DDImage::UnlockSurface()` upon encountering buffer overruns in legacy software rendering pipelines.
  - Configured all sidecars (`zumacustommap.dll`, `zumaextrapath.dll`, `zumacplxcredit.dll`, `zumawebpbg.dll`, `zumawebpsprite.dll`) to pass through DirectDraw subsystem exceptions directly to the Master ZRES Guard without logging spurious crash dialogs or log entries.

## [0.6.0.5] - 2026-11-05

### Fixed & Improved
- **DirectDraw 7 System Memory Surface Enforcement (`src/zumareshandler.dll.c`)**:
  - Dynamically patched `DDImage::ReInit()` (`0x00441B20`) via AOB scanning to replace `DDSCAPS_VIDEOMEMORY` (`0x4000`) with `DDSCAPS_SYSTEMMEMORY` (`0x800`).
  - Resolves fatal access violation crashes (`C0000005` at `Zuma.exe+0x42375` / `0x00442375`) occurring on Intel HD/UHD Integrated Graphics, laptops, and virtual machines where legacy DirectDraw 7 hardware texture limits (`MaxTextureWidth = 1024`) or driver aperture pitch mismatches caused buffer overflows during pixel blitting of widescreen assets (1200x675).
  - Surface memory is now allocated strictly through Windows host system memory (`VirtualAlloc`), completely eliminating GPU texture size constraints while preserving maximum rendering performance (60 FPS).
- **Multi-Module Vectored Exception Handler (VEH) Safe Guard**:
  - Added real-time crash interception and recovery guards across all sidecar modules (`zumareshandler.dll`, `zumacustommap.dll`, `zumaextrapath.dll`, `zumacplxcredit.dll`, `zumawebpbg.dll`, `zumawebpsprite.dll`).
  - Any out-of-bounds write attempt within `0x00441B70 -> 0x004423B7` in `Zuma.exe` is safely intercepted and cleanly redirected to `0x004423B8` (`DDImage::UnlockSurface()`), unlocking the surface, releasing critical sections, and returning success without aborting the game process.

## [0.6.0.4] - 2026-11-05

### Fixed & Improved
- **Zero-Warning Zig CC / LLVM Clang Strict Compilation Cleanups (src/zumatestingkit.dll.c)**:
  - Removed legacy unused inline helper functions ztk_sx and ztk_sy from src/zumatestingkit.dll.c (superseded by dynamic ztk_t5_geom resolution projection), eliminating -Wunused-function compiler warnings when building under Zig CC (python -m ziglang cc).
  - Audited and verified all 11 sidecar DLLs (Full Edition) and all 7 sidecar DLLs (Lite Edition) across both native 32-bit MinGW GCC and Zig CC toolchains for 100% zero-warning, zero-error compilation parity.

## [0.6.0.3] - 2026-11-05

### Fixed & Improved
- **Toolchain-Agnostic Zig CC Cross-Compilation Compatibility (builder/bootstrap.bat)**:
  - Isolated the GNU linker-specific argument -Wl,--enable-stdcall-fixup strictly to native 32-bit GCC (!GCC32!).
  - Purged -Wl,--enable-stdcall-fixup from generic LIBS in build_full.bat and build_lite.bat, resolving fatal error: unsupported linker arg: --enable-stdcall-fixup when compiling zumapriolayer.dll via Zig CC (python -m ziglang cc).
  - Ensured seamless 100% zero-dependency out-of-the-box build execution on clean machines without external MinGW/GCC toolchains.

## [0.6.0.2] - 2026-11-04

### Fixed & Improved
- **Pristine Vanilla `resources.xml` Preservation**:
  - `properties/resources.xml` is treated as strictly read-only and is never modified or overwritten by `patch_assets.py`.
  - All additions (11 ball colors, powerup variants, `ADVTEMPLE5`, `ADVDOOR5`, `DIALOG_BUTTON_LOCKED`, `HELP_FRONT_DEV`) are strictly isolated to `properties/resources_extra.xml` (Full Edition).
  - In Lite Edition, clean vanilla manifest is retained and any stale `resources_extra.xml` is cleanly purged.
- **Enforced Canonical UI Repatch (`properties/layout.xml`)**:
  - `ensure_layout_xml()` now unconditionally force-updates `properties/layout.xml` in the target game directory from canonical `assets/properties/layout.xml` to permanently eliminate stale or corrupted layout definitions (such as legacy `space="1200x675"` offsets pushing Main Menu buttons out of view).
- **Resolution Menu Standardized to Zuma Compleluxe (`build_full.bat` & `build_lite.bat`)**:
  - Updated interactive resolution menu option 2 to **Zuma Compleluxe Standard (1200x675)**.
  - Aligned custom resolution default fallback inputs to `1200x675`.
- **Full Architectural Parity between Full & Lite Editions**:
  - Aligned `build_lite.bat` structure directly with `build_full.bat`: added non-interactive explicit resolution enforcement (`-w 1200 -h 675`), normalized patching order (`patch_priolayer.py` before `patch_customres.py`), and added `-Wl,--enable-stdcall-fixup` to silence compiler linker warnings on `zumapriolayer.dll`.
- **Adventure Map Secret Temple 5 & Door 12 Resolution Projection (`zumareshandler.dll` & `zumatestingkit.dll`)**:
  - Exported `ZRH_AdvTemplesX/Y` and `ZRH_AdvDoorsX/Y` wrappers from `zumareshandler.dll` and resolved dynamically in `zumatestingkit.dll` to project Temple 5, Door 12 hitboxes, and background fog seamlessly on any aspect ratio and resolution.
- **Dynamic Ball Source Attribute Cloning (`builder/patch_assets.py`)**:
  - Eliminated hardcoded ball animation rows (47 vs 50); dynamically clones `rows` and `alphagrid` from source vanilla balls in `resources.xml`.

## [0.6.0.1] - 2026-11-03

### Fixed & Improved
- **Universal Canonical 640x480 UI Layout Standardization (`properties/layout.xml`)**:
  - Completely purged legacy hardcoded `space="1200x675"` widescreen tags and manual pixel offset subtractions from `properties/layout.xml`.
  - Standardized all 17 UI sections (Adventure Temples, Adventure Doors, Navigation Buttons, Labels, Gauntlet Doors, Gauntlet Controls, Main Menu buttons & frog head/sun effects, More Games quadrants, Loading Screen progress bar, and In-Game Menubar HUD) to pure Canonical PopCap 640x480 coordinates.
  - Eliminated the brittle `xo = (TARGET_W - 900) / 2` and `v - 150` subtraction hacks in `src/zumareshandler.dll.c`.
  - Upgraded coordinate transformations to use dynamic mathematical projection (`ProjectLocalX` / `ProjectLocalY` and `PARENT_LOCAL_X` / `PARENT_LOCAL_Y`) so that every UI element dynamically and perfectly scales to ANY screen resolution and aspect ratio (4:3, 16:9, 16:10, 21:9 Ultrawide, 4K, 8K) without hardcoded drift or overlapping.
  - Synchronized `ZRH_InitLayoutDefaults(void)` in `src/zrh_layout.c` to provide pure 640x480 canonical fallbacks across all screens.
  - Decoupled `IMAGE_MM_SUN` (Aztec Sun Stone Face) on Main Menu via dedicated `MMSun` XML tag.

## [0.6.0] - 2026-10-30

### Added
- **High-Priority Sprite & Cutout Layer & Earthquake Engine (`zumapriolayer.dll` & `.zprio`)**:
  - Injected an 11th modular sidecar (`zumapriolayer.dll`) in Full Edition and a 7th sidecar in Lite Edition via new executable PE code section `.zprio` (`0x60000020` `[RX]`).
  - Added 100% dynamic AOB signature scanning across 13 code caves (Sites A, B, C, D, E, M4, F, S1, S3, S4, DL, G, NB) with zero hardcoded virtual addresses.
  - Prioritized dynamic rendering for sprites and cutouts with priority >= 10 (`ZPL_PRI_MIN = 10`, `ZPL_PRI_MAX = 19`) above Frog, Coins, and Bullets across normal gameplay (State 0), level intro pan (State 1), stage transition (State 6), and score countdown (State 4).
  - Stage Completion Earthquake Engine (State 5): whole-board snapshot bake (`ZPL_DrawBake`) rendering layers 0..4 onto `MemoryImage` bake canvas before breaking into crumbling puzzle pieces with authentic screen shake and rumble.
  - Zero hooks on vanilla PopCap XML parser for 100% crash resilience and memory safety.
- **Complete 33 Affinity Blend Modes Engine (`docs/blend_modes_specification.md`)**:
  - Implemented the full suite of 33 industry-standard Affinity blend modes across Normal, Darken (Multiply, Color Burn, Linear Burn, Darker Color), Lighten (Screen, Color Dodge, Add, Lighter Color), Contrast (Overlay, Soft Light, Hard Light, Vivid Light, Linear Light, Pin Light, Hard Mix), Comparative (Difference, Exclusion, Subtract, Divide), and Component categories.
  - Pure 32-bit hardware backbuffer direct locking (`DDImage::Lock` / `Unlock`) and software fast lookup tables with zero performance penalty.
- **Universal XML UI Layout Configuration Engine (`properties/layout.xml`, `src/zrh_layout.c`, `src/zrh_layout.h`)**:
  - Extracted over 16 distinct UI coordinate blocks into user-editable `properties/layout.xml`.
  - Dynamic aspect-ratio adaptation engine: all elements defined in canonical PopCap 640x480 space and mapped with sub-pixel precision across ANY aspect ratio (4:3, 3:2, 16:9, 16:10, 21:9).
  - Configurable UI modules include:
    1. Adventure Map Temples (Temple 1..4, 2V, 3V, Middle, and Secret Temple 5).
    2. Adventure Map Doors (Doors 0..12, with distinct `doorX/doorY` entrance coords and `frogX/frogY` waypoint destinations).
    3. Adventure Navigation Buttons (Main Menu, Play).
    4. Adventure Screen Labels & Stats (Highscore, Stage number, Stage title, Subtitle).
    5. Practice & Survival Stage Carousel (Center offsets, door render positions, stage arrows, rank headers).
    6. Main Menu Buttons & Aztec Door frames.
    7. Options & Sound Settings Dialog (Checkboxes, sliders, 3D acceleration, custom cursor toggles).
    8. In-Game HUD Menubar margins, live score right-align, lives icons, stage pill center, Zuma bar, and Menu button.
    9. In-Game Text Banners (Level banner offset, lives banner center).
    10. Victory & Level Complete Banners ("STAGE COMPLETE", "TEMPLE CLEARED", bonus floating text).
    11. Credits Roll scroll start Y and reset boundaries.
    12. How-To-Play & Help Screens (Frog icon, ball target, swap button, mouse cursor).
    13. DevTester Help Screen (Adventure Mode column, Temple 5 preview, bullets, Gauntlet Mode column, bullets, middle-click cheat guide, and 5-ball interactive animation).
    14. Universal Modal Dialogs minimum top margin clamping (`minTop="10"`).
  - Automated self-generating template fallback via `ensure_layout_xml()` in `builder/patch_assets.py` to upgrade older installations without overwriting custom edits.
- **Secret Temple 5 ("The Void") & Stage 13-1 Runtime Integration**:
  - Fully interactive Secret Temple 5 on Adventure Map with custom `advtemple5` and glowing door `advdoor5`.
  - Door 12 hover and double-click triggers in `zumatestingkit.dll` allowing DevTester profile to launch Stage 13-1 ("The Void") directly from the Adventure Map.

- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`)**:
  - Exposed full granular control over previously hardcoded UI elements in `properties/layout.xml`:
    - In-Game HUD: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, and `<LevelBanner>`.
    - Main Menu: `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`, `<Sun>`, `<MMSun>`, `<EyeRay1>`, `<EyeRay2>`.
    - Help Screen: `<DontShowCheckbox>`, `<DoneBtn>`.
    - Gauntlet & Adventure Screen: `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

### Fixed
- **Gauntlet & Adventure Mode Widescreen Text Alignment & Custom Map Tag (`src/zumareshandler.dll.c`)**:
  - Repositioned `"CUSTOM MAP"` tag in Gauntlet Mode from X=150 (where it collided with the left pyramid wall) to X=190, Y=260 inside the door recess.
  - Fixed InfoBox text deformation in widescreen by maintaining canonical bounding width (150px) while scaling line spacing (14px * scale), preserving clean word wrapping.
  - Fixed High Scores title and table collision under non-4:3 aspect ratios via dynamic anchoring against header bounds.
- **Stage 13-1 Congratulations DEP Crash (`0xC0000005` in `zumareshandler.dll`)**:
  - Eliminated `.bss` trampoline hooks (`s_trampoline_AddSpeech`, `s_trampoline_AddFrogReply`, `s_trampoline_DrawCongratulations`) that attempted execution in `PAGE_READWRITE` memory.
  - Restored clean switch-case JMP hook at `0x00427340` (`CutsceneMgr::Draw`) to `hk_DrawCongratulations`, translating graphics matrix offsets (`g->mTransX`, `g->mTransY`) without touching function prologues.
- **Multi-State Skull Hole & Priority Rendering Fixes (`src/zumaextrapath.dll.c`)**:
  - Reverted intrusive cutscene state checking in `ZEP_CheckHolePriority`, ensuring golden skull holes render consistently across all game states: Level Start (Intro Pan), Normal Gameplay, In-Game Pause Menu, Stage Tally / Score Countdown, Earthquake Transition, and Gauntlet Mode.
- **DevTester Help Screen Gauntlet Instruction Alignment (`src/zumatestingkit.dll.c`)**:
  - Corrected horizontal coordinate calculation for Gauntlet Mode instructions from `col2_cx - D_LX(640 - gaunt_text_x)` to `col2_cx - D_LX(col2_base - gaunt_text_x)` (set to `col2_cx - D_LX(135)` when default).
  - Eliminates the 297px leftward offset bug, aligning bullet points cleanly beneath the "GAUNTLET MODE" heading in the right column.

### Changed
- **Framework Version Bump to v0.6**:
  - Synchronized pre-launch diagnostic window title, internal version macro, and telemetry to `v0.6` across `src/zumadllchecker.dll.c`, `build_full.bat`, and `build_lite.bat`.
  - Expanded sidecar ecosystem: Full Edition now hosts 11 sidecars (6 content + 5 core); Lite Edition hosts 7 sidecars.
  - Maintained 100% architectural parity across Full and Lite repositories.

## [0.5.1.4] - 2026-10-24

- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`)**:
  - Exposed full granular control over previously hardcoded UI elements in `properties/layout.xml`:
    - In-Game HUD: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, and `<LevelBanner>`.
    - Main Menu: `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`.
    - Help Screen: `<DontShowCheckbox>`, `<DoneBtn>`.
    - Gauntlet & Adventure Screen: `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

### Fixed
- **Gauntlet & Adventure Mode Widescreen Text Alignment & Custom Map Tag (`src/zumareshandler.dll.c`)**:
  - Repositioned `"CUSTOM MAP"` tag in Gauntlet Mode from X=150 (where it collided with the left pyramid wall) to X=190, Y=260 inside the door recess.
  - Fixed InfoBox text deformation in widescreen by maintaining canonical bounding width (150px) while scaling line spacing (14px * scale), preserving clean word wrapping.
  - Fixed High Scores title and table collision under non-4:3 aspect ratios via dynamic anchoring against header bounds.
- **2D Software Rendering Powerup Crash & Buffer Overflow (`builder/patch_extracolor.py`)**:
  - Fixed fatal crash (`C0000005` Access Violation in `Image::GetWidth()` @ `0x00447EA0`) when Bomb powerups spawn or detonate on extra ball colors (Orange, Navy, Cyan, Black, Cream) under software mode (`3D Hardware Acceleration = Off`).
  - Relocated hardcoded 2D `RotationImage` template caches from `.data` into `.zdata`:
    - Relocated powerup rotation cache (`0x00533D08`, originally 24 slots with stride 6) to `va_powerup_rot` (44 slots, stride 11) in `.zdata`.
    - Relocated Bomb Light rotation cache (`0x00533D78`, originally 6 slots) to `va_bomblight_rot` (11 slots) in `.zdata`.
    - Patched stride calculation in `FUN_00403670` (`0x0040368E`) from `lea eax, [eax+eax*2]; push edi; lea edi, [ecx+eax*2]` (stride 6) to `imul eax, eax, 11; push edi; lea edi, [ecx+eax]` (`6b c0 0b 57 8d 3c 01`, stride 11).
    - Repointed all lookup sites in `FUN_00403670` (`0x00403698`, `0x004036E5`, `0x004036EF`) and `FUN_00403790` (`0x004037AE`, `0x00403807`, `0x00403812`) to the new 11-slot `.zdata` arrays.
    - Eliminates memory corruption where extra-color Bomb and Backwards pointers previously overwrote neighboring globals `g_LastCurveBallCount` (`0x00533D94`), `g_CurveFlag` (`0x00533D98`), and `g_FrogTongueImg` (`0x00533D9C`).
  - Added missing hook at `0x004037B6` in `FUN_00403790` (`push esi; push edi; call vas['light']; nop; nop; nop`), redirecting `<COLOR>_LIGHT` resource queries to `ZEC_GetLightImage` for extra colors 6..10.
  - Adjusted 2D rotation cache cleanup loop strides in `FUN_00401090` (`0x004010E9`, `0x004010F2`) from `0x18` (6 slots) to `0x2C` (11 slots).
- **Extra Colors Powerup Visual Glitch & Double-Masking Conflict (`builder/patch_assets.py`)**:
  - Removed erroneous fallback `trans_val = int(bg_idx)` when generating 30 extra color GIF assets (`baBall*.gif`, `baAccuracy*.gif`, `baBackwards*.gif`, `baSlow*.gif`, `baBomb*.gif`, `baLight*.gif`).
  - Preserved native PopCap `transparency = None` behavior for ball and powerup textures, eliminating double-masking conflicts against 8-bit grayscale alpha masks (`_ballalpha.gif`, `_baBomb.gif`, `_baLight.gif`) in `MemoryImage::BltMasked`.
  - Fixes visual glitches where Navy Accuracy and Cream Backwards powerups previously rendered with misaligned gray boxes or disappeared on 2D software surfaces.

### Changed
- **Diagnostic Gatekeeper Version Bump (`zumadllchecker.dll`)**:
  - Synchronized pre-launch diagnostic window title, internal version macro, and telemetry to `v0.5.1.4`.

## [0.5.1.3] - 2026-10-24

### Added
- **Bundled Self-Contained 32-Bit `libwebp` SDK (`builder/libwebp/`)**:
  - Vendored a lightweight, standalone 32-bit `libwebp` development SDK (`include/webp/{decode.h, demux.h, mux_types.h, types.h}` and `lib/{libwebpdemux.a, libwebpdecoder.a}`, ~554 KB total) directly inside `builder/libwebp/`.
  - Eliminated external MSYS2/MinGW32 `libwebp` host dependencies so `zumawebpbg.dll` and `zumawebpsprite.dll` compile 100% out-of-the-box on any clean Windows machine using the embedded portable Python + Zig CC (`ziglang cc -target x86-windows-gnu`) toolchain.

- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`)**:
  - Exposed full granular control over previously hardcoded UI elements in `properties/layout.xml`:
    - In-Game HUD: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, and `<LevelBanner>`.
    - Main Menu: `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`.
    - Help Screen: `<DontShowCheckbox>`, `<DoneBtn>`.
    - Gauntlet & Adventure Screen: `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

### Fixed
- **Gauntlet & Adventure Mode Widescreen Text Alignment & Custom Map Tag (`src/zumareshandler.dll.c`)**:
  - Repositioned `"CUSTOM MAP"` tag in Gauntlet Mode from X=150 (where it collided with the left pyramid wall) to X=190, Y=260 inside the door recess.
  - Fixed InfoBox text deformation in widescreen by maintaining canonical bounding width (150px) while scaling line spacing (14px * scale), preserving clean word wrapping.
  - Fixed High Scores title and table collision under non-4:3 aspect ratios via dynamic anchoring against header bounds.
- **Zig CC `libwebp` Probe Short-Circuit (`builder/bootstrap.bat`)**:
  - Removed a premature `if "!GCC32!"=="" exit /b 0` early-return guard in `:ProbeWebp` that previously forced `WEBP_OK=0` whenever native MinGW32 `gcc.exe` was absent, even when `ZIG_OK=1` was active.
  - Updated `:ProbeWebp` to prioritize the bundled `builder\libwebp` directory and compile the verification test (`WebPGetDecoderVersion()`) using either `GCC32` or `Zig CC`.
  - Updated `build_full.bat` to pass `!WEBP_CFLAGS!` and `!WEBP_LIBS!` across both `zumawebpbg.dll` and `zumawebpsprite.dll` compilation targets.
- **Pure `[RX]` (`0x60000020`) Enforcement on `.zres` Section (`builder/patch_customres.py`, `src/zumareshandler.dll.c`, `builder/verify_pe.py`)**:
  - Eliminated the `0xE0000060` (`[RWX]`) section characteristic on `.zres` that triggered `[WARN] Section .zres is both WRITABLE and EXECUTABLE (W+X)` during `verify_pe.py`.
  - Relocated the 72-byte mutable `ZTable` synchronization block (`SLOT` at `+0x18`, `TRIED` at `+0x1C`, and dynamic boundary floats/ints) from `.zres` into `.zdata + 0x1800` (`0xC0000040 [RW]`), while retaining read-only metadata (`magic = 0x53455A52`, `ztable_va` at `+0x04`, and `w, h` at `+0x48`) inside `.zres`.
  - Updated `.zres` section characteristics to pure `0x60000020` (`IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ` — `[RX]`).
  - Updated `LoadTable()` in `src/zumareshandler.dll.c` to resolve `ZTable` from `.zdata + 0x1800` first (with backward-compatible fallback to `.zres`).
  - Removed the `.zres` W+X exemption from `builder/verify_pe.py`, leaving only the original PopCap `GARR` section exempted.
- **Python Windows Shim Target Resolution & Zig Local Cache Hardening (`builder/bootstrap.bat`)**:
  - Hardened `:EnsurePython` to resolve `.exe.__target__` shim redirects (e.g. `AppData\Local\Python\bin\python.exe.__target__`) to the underlying real `python.exe` binary, preventing unquoted path-with-spaces spawn errors.
  - Added `ZIG_LOCAL_CACHE_DIR=%CD%\.build\zigcache` alongside `ZIG_GLOBAL_CACHE_DIR` to prevent `error: CacheCheckFailed` when invoking `python -m ziglang cc` in isolated environments.

### Changed
- **Diagnostic Gatekeeper Version Bump (`zumadllchecker.dll`)**:
  - Bumped version metadata to `v0.5.1.3` across pre-launch diagnostic UI and window headers.

## [0.5.1.2] - 2026-10-23

- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`)**:
  - Exposed full granular control over previously hardcoded UI elements in `properties/layout.xml`:
    - In-Game HUD: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, and `<LevelBanner>`.
    - Main Menu: `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`.
    - Help Screen: `<DontShowCheckbox>`, `<DoneBtn>`.
    - Gauntlet & Adventure Screen: `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

### Fixed
- **Gauntlet & Adventure Mode Widescreen Text Alignment & Custom Map Tag (`src/zumareshandler.dll.c`)**:
  - Repositioned `"CUSTOM MAP"` tag in Gauntlet Mode from X=150 (where it collided with the left pyramid wall) to X=190, Y=260 inside the door recess.
  - Fixed InfoBox text deformation in widescreen by maintaining canonical bounding width (150px) while scaling line spacing (14px * scale), preserving clean word wrapping.
  - Fixed High Scores title and table collision under non-4:3 aspect ratios via dynamic anchoring against header bounds.
- **Cached Thumbnail Golden Skull Holes & Full Tangent/Fixed Rotation Pipeline (`zumareshandler.dll`)**:
  - Fixed missing skull holes on generated map thumbnails (`levels/cached_thumbnails/*.png`) caused by `zumaextrapath.dll`'s Cave M detour bypassing `HoleMgr::Draw` when `va_ptr_checkholeprio != 0`.
  - Intercepted `CreateCachedThumbnail` downscaling call site (`0x0040CD8E`) via `hk_cached_thumbnail_scale` to explicitly render all active skull holes onto the staging canvas before downscaling.
  - Fixed skull holes rendering unrotated (facing strictly upright) on software `MemoryImage` canvases:
    - Zuma engine resolves skull hole rotation via XML attribute `skullrot` (degrees to radians) or falls back to the curve tangent of the entering waypoint (`curve.points[last].mTangent`).
    - The legacy 2003 software branch at `0x00404D9B` in `HoleMgr::DrawHole` (`0x00404D50`) bypassed `Graphics::DrawImageRotated` whenever `gApp->Is3DAccelerated()` returned false.
    - Patched opcode at `0x00404D9B` from `75 37` (`JNZ`) to `EB 37` (`JMP`), forcing `HoleMgr::DrawHole` to unconditionally route through the rotated drawing pipeline (`Graphics::DrawImageRotated` at `0x004515C0`), fully supported in software by `MemoryImage::BltRotated`.
    - Both `IMAGE_HOLE` (sun disc) and `IMAGE_HOLE_COVER` (closed golden skull) are now rendered with accurate orientation matching curve geometry.
  - Implemented safe, automated headless batch thumbnail generator triggered via `gen_thumbs.flag` after 90 frames of startup initialization.
- **Aspect-Fill Thumbnail Scaling & Centered Cover Blit (`zumareshandler.dll`)**:
  - Replaced stretching and distortion of non-4:3 map preview thumbnails (e.g., 16:9 1200x675 backgrounds) with dynamic aspect-fill (`cover`) cropping.
  - Intercepted `CreateCachedThumbnail` (`0x0040CD8E`) via `hk_cached_thumbnail_scale` and `GauntletScreen` preview rendering (`0x00439202`) via `hk_draw_gauntlet_thumbnail` with symmetric crop calculations, preserving 1:1 circular geometric proportions in Gauntlet doorway previews with zero distortion.
- **In-Game Floating Text Banners Centering (`zumareshandler.dll`)**:
  - Dynamically patched `Board::SpawnFloatingBanner` (`0x00428C60`) using unique AOB signature scanning to center `"%d LIVES LEFT"`, `"LAST LIFE!"`, and `"GAME OVER"` floating banners dead-center at `(TARGET_W / 2, TARGET_H / 2)` instead of hardcoded vanilla `(320, 240)`.

### Added
- **Comprehensive Reverse-Engineering Documentation (`docs/cached_thumbnail_and_skull_rotation.md`)**:
  - Added full technical documentation detailing the cached thumbnail pipeline, Cave M root cause analysis, skull hole rotation resolution algorithms (`skullrot` vs curve tangent fallback), 2D software limitations, reverse-engineered dynamic patches, and verification results.

### Changed
- **Diagnostic Gatekeeper Version Bump (`zumadllchecker.dll`)**:
  - Bumped version metadata to `v0.5.1.2` across pre-launch diagnostic UI and window headers.

## [0.5.1.1] - 2026-10-23

- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`)**:
  - Exposed full granular control over previously hardcoded UI elements in `properties/layout.xml`:
    - In-Game HUD: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, and `<LevelBanner>`.
    - Main Menu: `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`.
    - Help Screen: `<DontShowCheckbox>`, `<DoneBtn>`.
    - Gauntlet & Adventure Screen: `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

### Fixed
- **Gauntlet & Adventure Mode Widescreen Text Alignment & Custom Map Tag (`src/zumareshandler.dll.c`)**:
  - Repositioned `"CUSTOM MAP"` tag in Gauntlet Mode from X=150 (where it collided with the left pyramid wall) to X=190, Y=260 inside the door recess.
  - Fixed InfoBox text deformation in widescreen by maintaining canonical bounding width (150px) while scaling line spacing (14px * scale), preserving clean word wrapping.
  - Fixed High Scores title and table collision under non-4:3 aspect ratios via dynamic anchoring against header bounds.
- **Button Hover Hardware Custom Cursor Visual Corruption (`zumadisplay.dll`)**:
  - Fixed visual static and corruption occurring when hovering over interactive UI buttons (switching from the default arrow cursor to `CURSOR_HAND`).
  - PopCap `MemoryImage` initializes loaded GIF assets (such as `cursor_hand.gif`) as 8-bit paletted images with `mBits` (`+0x14`) initially set to `NULL` until explicitly unpacked.
  - The hardware cursor synthesizer previously mistook the palette table pointer (`mColorTable` @ `+0x24`) for raw 32-bit pixel data, reading out-of-bounds heap memory and corrupting the cursor bitmap.
  - Resolved by invoking `MemoryImage::GetBits()` via virtual method `vftable[22]` (`+0x58`) using `__thiscall` calling convention to trigger PopCap's native palette unpacking into a clean 32-bit ARGB buffer.
  - Added robust fallback to manual palette unpacking (`pal[idx[i]]`) if `mBits` cannot be resolved.
  - Zero-initializes the 1-bpp monochrome mask bitmap (`hbmMask`) with `calloc` instead of `CreateBitmap(..., NULL)` and converts colors to premultiplied 32-bit ARGB before passing to `CreateIconIndirect`.

### Changed
- **Unified Repository Licensing Scope (`LICENSE.md`)**:
  - Streamlined Section 4 of `LICENSE.md` to reference top-level architectural directories (`builder/`, `src/`, `docs/`, `assets/`, and root build scripts) rather than listing individual filenames, ensuring permanent, maintenance-free forward compatibility for future releases.
- **Diagnostic Gatekeeper Version Bump (`zumadllchecker.dll`)**:
  - Bumped version metadata to `v0.5.1.1` across pre-launch diagnostic UI and window headers.
## [0.5.1] - 2026-10-22

### Added
- **Dual-Manifest Asset Architecture (`properties/resources.xml` vs `properties/resources_extra.xml`)**:
  - `properties/resources.xml` is strictly preserved as the clean vanilla 6-color manifest (`NEXT_BALL` with `path="baDotz"` and `cols=6`).
  - Full Edition 11-color definitions are completely isolated into `properties/resources_extra.xml`, mapping `NEXT_BALL` to `path="baDotz_extra"` and `cols=11`.
- **Discrete Frog Dotz Indicator Assets (`baDotz.gif` vs `baDotz_extra.gif`)**:
  - Preserves untouched native 6-color `images/baDotz.gif` (`90x15` at 6 frames).
  - Isolates 11-color dotz into `images/baDotz_extra.gif` (`165x15` at 11 frames) for the Full Edition.
- **Dynamic Runtime Hooking in `zumaextracolor.dll`**:
  - When `zumaextracolor.dll` is active, its `DllMain` dynamically redirects `Zuma.exe`'s resource manifest pointer (`FUN_0046e3b0`) to `properties/resources_extra.xml` and patches the frog-dots divisor (`0x0040499E`) from `DIV6` to `DIV11`.
  - When `zumaextracolor.dll` is absent, disabled, or removed, `Zuma.exe` automatically executes with native `DIV6` and loads clean `resources.xml` and `baDotz.gif`, falling back 100% seamlessly to 6-color gameplay with zero texture misalignment or crashes.

### Changed
- **Pristine Single-Binary Backup Architecture (`modules\bak\Zuma.exe`)**:
  - `modules\bak\` strictly preserves only the pristine original executable (`Zuma.exe`).
  - Extraneous asset backups (`baDotz.gif`, `resources.xml`) have been completely eliminated from `modules\bak\`.
- **Lite Edition 6-Color Integrity Enforcement (`build_lite.bat`)**:
  - Asset pipeline in `--lite` mode strictly bypasses 11-color asset synthesis, automatically restoring native 6-dot `baDotz.gif` dimensions and eliminating dotz frame offset errors in Lite builds.
- **Dedicated Omitted Status & Visual Styling in Diagnostic Gatekeeper (`zumadllchecker.dll`)**:
  - Replaced misleading red cross / `[DISABLED]` badges for omitted Lite sidecars with a dedicated muted grey rounded box featuring a horizontal strip dash (`-`) and explicit `[OMITTED]` badge text.
- **Build Console UI Standardization (`build_full.bat` & `build_lite.bat`)**:
  - Eliminated redundant stacked dividers between modules in Lite edition.
  - Standardized uniform module header borders and sequential patch steps (`[PATCH X/N]`) across both editions.

- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`)**:
  - Exposed full granular control over previously hardcoded UI elements in `properties/layout.xml`:
    - In-Game HUD: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, and `<LevelBanner>`.
    - Main Menu: `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`.
    - Help Screen: `<DontShowCheckbox>`, `<DoneBtn>`.
    - Gauntlet & Adventure Screen: `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

### Fixed
- **Gauntlet & Adventure Mode Widescreen Text Alignment & Custom Map Tag (`src/zumareshandler.dll.c`)**:
  - Repositioned `"CUSTOM MAP"` tag in Gauntlet Mode from X=150 (where it collided with the left pyramid wall) to X=190, Y=260 inside the door recess.
  - Fixed InfoBox text deformation in widescreen by maintaining canonical bounding width (150px) while scaling line spacing (14px * scale), preserving clean word wrapping.
  - Fixed High Scores title and table collision under non-4:3 aspect ratios via dynamic anchoring against header bounds.
- **DevVIP Middle-Click Cheat Survival Mode Access Violation (`0x0041131F`)**:
  - Fixed a crash in `zumatestingkit.dll` when triggering middle-click cheat in Survival mode under Lite Edition or without `zumaextrapath.dll`.
  - In vanilla Zuma, `[board + 0x68]` points to a `Curve*` object (`mStagingCurves[0]`) rather than a dynamic heap pointer array (`Curve**`). Dereferencing it as an array passed the Curve vftable (`0x004FE5EC`) to `CurveMgr::DestroyAll`, resulting in crash at `0x0041131F`.
  - Added dynamic verification of `has_extrapath`, fallback to inline curve array (`board + 0x5C + i*4`), and runtime Curve vftable sanity checking before invoking `DestroyAll`.

## [0.5.0] - 2026-10-22

### Added

- **Arbitrary Custom Resolution Engine (`zumareshandler.dll` & `.zres` PE section)**:
  - Dynamic resolution handler `zumareshandler.dll` injected via new `.zres` PE section, supporting any target resolution ≥ 480×320 (no upper ceiling). Configured via `-w <width> -h <height>` flags in `build_full.bat` / `build_lite.bat` or interactively at build time.
  - Scales all UI coordinates, fonts, and gameplay viewports uniformly using letterboxed aspect-ratio fit: `scale = min(W/640, H/480)`, with pixel-exact `X_offset = (W - content_w) / 2` and `Y_offset = (H - content_h) / 2` margins.
  - Fully repositions every screen: `LoadingScreen`, `TitleScreen`, `MainMenu`, `AdventureMap`, `PracticeScreen` (Gauntlet), `UserDialog`, `OptionsScreen`, `HelpScreen`, `InGameHUD` (Board + Menubar), `CreditsScreen`, and `CompletionScreen`.
  - All 100+ coordinate patch sites resolved via dynamic AOB signature scanning at runtime — zero hardcoded virtual addresses in `zumareshandler.dll`.
  - Exports `ZRH_IsActive`, `ZRH_ScreenToGameCoords`, `ZRH_GameToScreenCoords`, `ZRH_IsFullscreen`, `ZRH_ApplyPatches` for external sidecar interop.

- **Borderless Fullscreen Mode & F11 Toggle (`zumadisplay.dll`)**:
  - `zumadisplay.dll` subclasses the game window (`GWL_WNDPROC`) to intercept `WM_KEYDOWN`.
  - Pressing **F11** (or **Alt+Enter**) calls `ToggleFullscreen()`: toggles between windowed and borderless fullscreen on-the-fly without restarting the game.
  - In fullscreen, applies `WS_POPUP`, spans `(0,0)` across full display dimensions via `GetSystemMetrics`, and synchronizes `ZumaApp` and DirectDraw cooperative flags in memory.
  - A hooked `PrimarySurface::Blt` executes a letterboxed `fit-to-screen` stretch blit to the physical monitor, while `ClearFullscreenBorders` fills pillarbox/letterbox margins with solid black.
  - Hooked `ScreenToClient` and `ClientToScreen` transparently remap all cursor coordinates through the letterbox transform, ensuring aiming, button hit-testing, and score popups remain pixel-accurate in fullscreen.

- **Modernized True 32-bit ARGB GPU Hardware Cursors (`HCURSOR`)**:
  - Replaced PopCap's legacy 2003 software cursor surface blits (`DDInterface::DrawCursor` and its 10ms `CursorThreadProc` loop) with native Win32 hardware `HCURSOR`s.
  - Dynamically constructs 32-bit premultiplied ARGB icons via `CreateIconIndirect` from PopCap's loaded `MemoryImage` bitmaps (`IMAGE_CURSOR_POINTER`, `IMAGE_CURSOR_HAND`, etc.) on first request.
  - Silenced `DDInterface::SetCursorPos` (`0x00450550`) with an immediate `ret 8` (`C2 08 00`), completely eliminating DirectDraw primary surface critical section contention.
  - Hooked `SexyAppBase::RehookCursor` (`0x00465001`) and `WM_SETCURSOR` to maintain native hardware cursor locking across client areas.
  - Completely eliminates gameplay stutter, CPU spinning, and top-right ghost cursor artifacts in fullscreen.

- **Preserved 3D Hardware Acceleration on Fullscreen Toggle (`zumadisplay.dll`)**:
  - Eliminated the direct overwrite of `mIs3D` (`dd + 0x10`) during `ToggleFullscreen()`, preserving the user's hardware 3D acceleration setting across windowed and fullscreen transitions.

- **Outscreen Brick Border Renderer (`outscreen_data.h` & `zumadisplay.dll`)**:
  - In windowed letterbox/pillarbox margins or menu/credits screens, out-of-content areas are rendered with a seamless 160×160 px tiling brick texture (`outscreen.jpg`).
  - Embedded as a C array in `src/outscreen_data.h` and instantiated as an in-memory `PopCap MemoryImage` at runtime, completely eliminating external filesystem dependencies.

- **Smart In-Game Stone Menubar Generator (`builder/patch_menubar.py`)**:
  - Synthesizes `menubar.jpg` and `_menubar.gif` for any arbitrary target width from master tile assets in `assets/media/`.
  - Preserves the 5 HUD compartments (Lives, Stage/Level, Score, Zuma Bar, Menu) at native `1:1` unscaled size (`zero distortion`); only bridge filler segments are stretched or trimmed. Bridge alpha smoothstep-blends to zero at narrow widths (≈ 480 px).
  - Dynamically patches menubar margins (`top`, `bottom`, `left`, `right`) in `Zuma.exe` via AOB and synchronizes HUD element positions via `calc_hud_coords(w)`.

- **`HappyEnding` Fit-To-Viewport Hook (`zumareshandler.dll`)**:
  - Intercepts `happyending.jpg` credits rendering to fit and center the graphic within the content viewport, applying tiling outscreen brick margins to match other full-screen sequences.

- **Dynamic Centering for Victory & Transition Screens (`zumareshandler.dll`)**:
  - Dynamically centers `Stage Complete` and `Temple Cleared` screens across any target resolution, maintaining consistent letterbox and outscreen border fill.

- **HelpScreen Multi-Page Layout Adaptation (`zumareshandler.dll` & `zumatestingkit.dll`)**:
  - Centers and scales How-To-Play instruction pages (w1, w2, w3), lower compartments, aiming target demo, and checkbox layout while preserving native 1:1 unscaled tutorial ball/mouse sprites (`tut_mouse_m`, `tut_ball_*`) and Cancun fonts.
  - Dynamically adapts the DevTester Guide two-column layout with responsive column centering (`col1_cx`, `col2_cx`) and interactive ball roll animations.

- **Diagnostic Checker UI Refinement (`zumadllchecker.dll`)**:
  - Highlighted `[OK] Required` badge in bold cyan (`#00E5FF`) in `zumadllchecker.dll`'s diagnostic window to visually distinguish the mandatory gatekeeper from optional sidecars.
  - Added dedicated resolution category (Group 3) displaying target resolution, aspect ratio, minimum limit (480×320), and dynamic asset mode (`imagescustomres/` vs `images/`).
  - Added interactive checkbox toggling allowing players to enable/disable optional sidecars on-the-fly before launching.

- **Aligned Lite Edition (`build_lite.bat`)**:
  - Fully aligned `build_lite.bat` with `build_full.bat` — compiles 6 sidecars (`zumadllchecker.dll`, `zumacustommap.dll`, `zumacplxcredit.dll`, `zumatestingkit.dll`, `zumadisplay.dll`, `zumareshandler.dll`) and omits strictly the 4 content/heavy sidecars (`zumawebpbg.dll`, `zumawebpsprite.dll`, `zumaextrapath.dll`, `zumaextracolor.dll`).
  - Lite Edition now fully supports arbitrary custom resolutions, borderless fullscreen (F11), and high-resolution asset scaling (`imagescustomres/`).
  - Added `--lite` CLI support to `builder/patch_imports.py` and `builder/verify_pe.py` for automated PE structural verification.

- **New Technical Documentation**:
  - `docs/credits_system.md`: Cave A/B/C architecture, `__thiscall` calling convention analysis, loop fix, and fullscreen button routing.
  - `docs/sidecar_dll_overview.md`: Complete matrix of all 10 sidecars (names, sources, PE sections, key exports, purposes).
  - `docs/repositioning_and_coordinate_spaces.md`: Exhaustive guide to coordinate spaces, child parenting rules, and macro hierarchy (`SX_VAL` / `SY_VAL` / `SDIM_VAL` / `PARENT_LOCAL_*`).
  - `docs/unique_attributes_and_signatures.md`: Complete AOB signature catalog updated for `zumareshandler.dll`.

### Changed

- **Total Modular Sidecar Count: 7 → 10 (Decoupled Architecture)**:
  - Decoupled resolution & display engine into:
    - **`zumadisplay.dll`**: Low-level DirectDraw & window driver (F11 & Alt+Enter borderless fullscreen toggle, 3D acceleration preservation, native 32-bit ARGB GPU hardware cursors, PrimarySurface::Blt fit-to-screen blit hook, ScreenToClient/ClientToScreen coordinate remapping, outscreen brick border rendering).
    - **`zumareshandler.dll`**: Engine UI & coordinate layout patcher (dynamic AOB memory scanning and layout adjustments across 20+ screens, modal dialog universal centering VTable hook, gameplay board clip rect expansion, stone menubar HUD margin synchronization, and `CreateFileA` asset redirection to `imagescustomres/` with fallback to `images/`).
  - Decoupled animated WebP engine into:
    - **`zumawebpbg.dll`**: Animated WebP level background engine (`bg.webp` playback at native 1:1 aspect ratio) and PopCap ImageLib asset loader interceptor.
    - **`zumawebpsprite.dll`**: Multi-layer animated sprite engine (layer 0..4 node traversal, `LevelDesc` coordinate matching, and alpha-preserving transparent playback).
  - `build_full.bat` compiles and deploys all 10 modules (`zumadllchecker.dll`, `zumawebpbg.dll`, `zumawebpsprite.dll`, `zumaextrapath.dll`, `zumaextracolor.dll`, `zumacustommap.dll`, `zumacplxcredit.dll`, `zumatestingkit.dll`, `zumadisplay.dll`, `zumareshandler.dll`).
  - `zumadllchecker.dll` pre-launch diagnostic window dynamically displays status checks for all 10 sidecars in real time.

- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`)**:
  - Exposed full granular control over previously hardcoded UI elements in `properties/layout.xml`:
    - In-Game HUD: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, and `<LevelBanner>`.
    - Main Menu: `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`.
    - Help Screen: `<DontShowCheckbox>`, `<DoneBtn>`.
    - Gauntlet & Adventure Screen: `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

### Fixed
- **Gauntlet & Adventure Mode Widescreen Text Alignment & Custom Map Tag (`src/zumareshandler.dll.c`)**:
  - Repositioned `"CUSTOM MAP"` tag in Gauntlet Mode from X=150 (where it collided with the left pyramid wall) to X=190, Y=260 inside the door recess.
  - Fixed InfoBox text deformation in widescreen by maintaining canonical bounding width (150px) while scaling line spacing (14px * scale), preserving clean word wrapping.
  - Fixed High Scores title and table collision under non-4:3 aspect ratios via dynamic anchoring against header bounds.

- **DirectDraw 3D Acceleration Reset on F11 Fullscreen Toggle (`src/zumadisplay.dll.c`)**:
  - Fixed an issue where `ToggleFullscreen()` inadvertently overwrote `mIs3D` (`dd + 0x10`) with `0`, causing 3D hardware acceleration to be silently disabled when toggling fullscreen via F11. 3D acceleration is now 100% preserved.

- **Custom Cursor Rendering Lag & Fullscreen Ghost Artifacts (`src/zumadisplay.dll.c`)**:
  - Replaced legacy DirectDraw software primary surface blits (`DDInterface::DrawCursor` & 10ms thread polling) with native Win32 hardware `HCURSOR`s. Silenced `DDInterface::SetCursorPos` (`0x00450550`) with `ret 8` (`C2 08 00`), hooked `SexyAppBase::RehookCursor` (`0x00465001`), and intercepted `WM_SETCURSOR`. Eliminates cursor latency, CPU contention, and top-right ghost cursor artifacts in fullscreen.

- **Dynamic Asset Redirection & Clean Fallback (`src/zumareshandler.dll.c`)**:
  - Hooked `CreateFileA` inside `zumareshandler.dll` to redirect asset loads to `imagescustomres/` only when custom resolution assets exist. When `zumareshandler.dll` is omitted or deleted, asset loading automatically and cleanly falls back to vanilla `images/`.

- **Animated WebP Canvas Stretching & Aspect Distortion (`src/zumawebpbg.dll.c` & `src/zumawebpsprite.dll.c`)**:
  - Fixed a critical regression where animated WebP backgrounds and sprites were stretched to fill destination dimensions (`dw, dh`), causing distorted aspect ratios in custom resolutions.
  - Rebuilt `blit()` to enforce native 1:1 pixel rendering bounded by `min(sw, dw)` and `min(sh, dh)` with clean edge clearing.
  - Implemented `find_sprite_webp_in_leveldesc` to accurately resolve sprite WebP files per layer from `LevelDesc` coordinates `(x, y)` and priority `k`, eliminating fallback to background animations.
  - Added multi-tier pixel sampling (`sample_pixels`) supporting opaque (`alpha == 0xFF`), semi-transparent (`alpha > 0`), and uniform grid sampling, ensuring blended WebP animations maintain frame synchronization.

- **Extra Paths 4..10 Ignoring Level Settings (`zumaextrapath.dll` & `builder/patch_extrapath_stage2.py`)**:
  - In vanilla Zuma, `LevelDesc` only provides 3 inline `CurveDesc` structures (`+0xAC`, `+0x128`, `+0x1A4`). Extra paths 4..10 (`curve_idx >= 3`) failed to receive curve properties declared in `levels.xml` (`settings="<id>"` such as ball speed, start position, repeat count, score thresholds, acceleration, and timers).
  - Implemented dynamic descriptor synchronization (`ZEP_SyncLevelDesc` / `zep_sync_level_desc_`), copying 96 bytes (`0x1C..0x7B`) of runtime settings from `CurveDesc[0]` (or level settings) into `extra_desc[k]` while preserving unique trajectory paths (`mPath`).
  - Injected Cave N (`va_advance_sync`) in section `.zep2` at `STAGE2_ADVANCE_SYNC` (`0x0042173B`) before the `Board::AdvanceLevel` curve loop, ensuring extra paths 4..10 always advance with identical speed and difficulty settings.

- **Multi-Curve Color Progression Desynchronization (`builder/patch_extracolor.py`)**:
  - Fixed an issue where `zumaextracolor.dll`'s `.zcol` color loop fell out of sync with `zumaextrapath.dll` on tracks with more than 3 curves.
  - Unified the `.zcol` color loop to walk all active curve descriptors, apply `ZEC_ApplyColors` across all curves, respect manual `levels.xml` color overrides (`[edi + 0xE4]`), and clamp Lite edition curves to `<= 6` colors without corrupting extra curve arrays.

- **Testing Kit Crash on Middle-Click Cheat with > 3 Paths (`src/zumatestingkit.dll.c`)**:
  - In vanilla Zuma, `[board + 0x68]` (`mActiveCurveMgrs`) points to `&board->mCurveMgr[0]` (3 curves). With `zumaextrapath.dll`, `[board + 0x68]` points to a dynamic heap array of up to 10 `CurveMgr*` pointers.
  - Accessing `[board + 0x5C + i*4]` for `i >= 3` was reading `[board + 0x68]` itself (the pointer array), treating it as a `CurveMgr` object and calling `CurveMgr::DestroyAll` on the array pointer, causing an immediate Access Violation crash (`0xC0000005` at `0x0041132A`).
  - Fixed the curve iteration loop to read from `active_curves[i]` (`*(void***)((char*)board + 0x68)`), properly destroying balls on all active curves (1..10) in Survival and Practice modes without crashes.

- **Testing Kit Floating Score Cursor Offset in Fullscreen & Custom Resolutions (`src/zumatestingkit.dll.c`)**:
  - Retrieved cursor position from widget manager coordinates (`wm->mX`, `wm->mY`) and mapped through `ZRH_ScreenToGameCoords`, ensuring `+<diff>` floating score text spawns squarely at the cursor in fullscreen and custom resolutions.

- **True Geometric Dialog Centering (`src/zumatestingkit.dll.c`)**:
  - Overrode PopCap's hardcoded vertical bias (`+210`) in `SetupDialog` to center modals symmetrically at `(screen_w - w)/2` and `(screen_h - h)/2`.

- **Board Clipping Rect & Starfield Y Bounds (`zumareshandler.dll`)**:
  - Vanilla `Board::Draw` hardcoded the clipping rectangle to `640x480`, prematurely clipping balls, particle effects, and frog projectiles when traveling beyond vanilla boundaries in widescreen. Patched `mClipRect` and starfield Y-bounds to span the full canvas (`TARGET_W x TARGET_H`).

- **Testing Kit `DialogButtonLocked` Texture & Button State Hardening (`src/zumatestingkit.dll.c`)**:
  - Hardened `UserDialog::ButtonListener` vtable signature scanning (`push 1; push 7; ... mov [esi + 0x58], vtable`), capturing active dialog and listbox handles on init to guarantee locked grayscale textures render reliably on `Rename`/`Delete` buttons when `DevTester` is selected.

- **Floating Score Boundary Clamp (`src/zumatestingkit.dll.c`)**:
  - Clamped middle-click floating score text coordinates to prevent upward-drifting score labels from clipping or vanishing when clicking near screen edges.

- **Cave C Access Violation (`0xC0000005` at `0x00592082`) in Developer Credits (`builder/patch_zccredit.py`)**:
  - `Widget::MouseDown` uses `__thiscall` (`ecx = this`). The C `__cdecl` call to `ZCC_OnMouseDown` clobbered `ecx` and `edx`. The vanilla fallback `mov byte ptr [ecx+0x1f], 1` then wrote to a corrupted address.
  - Fixed Cave C to emit `push ecx` / `push edx` before the call and `pop edx` / `pop ecx` after, with stack argument offsets adjusted for the two saved registers. Crash at `0x00592082` fully resolved.

- **GitHub Button Unresponsive in Fullscreen (`src/zumacplxcredit.dll.c`)**:
  - `open_github_url_()` now passes the game HWND to `ShellExecuteA` and calls `ShowWindow(hwnd, SW_MINIMIZE)` to iconify the fullscreen DirectDraw surface, bringing the browser to the foreground.

- **Credits Pop-In on Loop (`src/zumareshandler.dll.c`)**:
  - `CreditsScrollResetY` and `CreditsScrollStartY` AOB patches replace the vanilla hardcoded `520` threshold with `TARGET_H + 20`, eliminating abrupt credit title appearance on loop restart at any resolution.

- **Unified Sidecar Logging into `zumatest.log` (`src/zumareshandler.dll.c`)**:
  - Replaced standalone `zuma_reshandler.log` with unified logging into `zumatest.log`, aligning `zumareshandler.dll` with all other sidecars and adhering strictly to the framework's Production Silent Mode.

---

## [0.4.2] - 2026-10-19

### Added
- **1-Click Universal Target Folder Patcher & Adaptive Game Discovery**:
  - Patcher now accepts any target Zuma Deluxe installation directory directly (via CLI argument, drag-and-drop, or native Windows folder picker).
  - Implemented `builder/find_target_exe.py` to adaptively discover valid game executables across various distributor packagings (`Zuma.exe`, `popcapgame1.exe`, etc.) with zero hardcoded paths.
  - Implemented `builder/ensure_unpacked.py` with automatic, ephemeral UPX decompression during build time, creating a clean baseline for analysis while leaving zero clutter.
  - Implemented Single-Backup Architecture (`modules\bak\Zuma.exe`) guaranteeing strict idempotency and zero duplicate backup proliferation across repeated patch runs.
  - Unified local tooling convention: isolated internal helper binaries under `builder/.tools/` with automatic ignore patterns.

- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`)**:
  - Exposed full granular control over previously hardcoded UI elements in `properties/layout.xml`:
    - In-Game HUD: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, and `<LevelBanner>`.
    - Main Menu: `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`.
    - Help Screen: `<DontShowCheckbox>`, `<DoneBtn>`.
    - Gauntlet & Adventure Screen: `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

### Fixed
- **Gauntlet & Adventure Mode Widescreen Text Alignment & Custom Map Tag (`src/zumareshandler.dll.c`)**:
  - Repositioned `"CUSTOM MAP"` tag in Gauntlet Mode from X=150 (where it collided with the left pyramid wall) to X=190, Y=260 inside the door recess.
  - Fixed InfoBox text deformation in widescreen by maintaining canonical bounding width (150px) while scaling line spacing (14px * scale), preserving clean word wrapping.
  - Fixed High Scores title and table collision under non-4:3 aspect ratios via dynamic anchoring against header bounds.
- **PE Import Directory & GameHouse Retail DRM Protection (`builder/patch_imports.py`)**:
  - Fixed `DataDirectory[12]` (IAT) bounds calculation that previously spanned 570 KB across `.rdata`, `.data`, `.rsrc`, and `GARR` sections.
  - Preserved original IAT bounds when present (`RVA=0xFE000, Size=0x398`) and strictly confined dynamic fallback calculations within `.rdata`.
  - Prevented Windows PE Loader from marking the GameHouse DRM `GARR` section as `PAGE_READONLY`, eliminating the fatal `0xC0000005` Access Violation crash in `zumares.dll` (`0x100032B0: xor byte ptr [eax], 0x83`).
- **Engine Spatial Hash Priority Overflow Crash (`0x00401EEA`)**:
  - Injected in-place assembly clamping (`cmp eax, 4; jbe .ok; push 4; pop eax`) into engine subroutines `STAGE2_SPATIAL_ADD1` (`0x00401EA0`) and `STAGE2_SPATIAL_ADD2` (`0x00401ED0`).
  - Clamped track waypoints with `priority >= 5` in `zumaextrapath.dll` (`curv_load`), preventing out-of-bounds layer bucket indexing and fatal memory corruption when balls approach the skull pit on multi-path maps (e.g. `tripleserpent-3.dat`).
- **Developer Middle-Click Cheat in Survival Mode (`src/zumatestingkit.dll.c`)**:
  - Dynamically resolved `CurveMgr::DestroyAll` (`0x00411310`) via runtime AOB signature scanning (`53 8B D9 8B 43 30 85 C0 57 75 04 33 FF EB 02 8B 38 3B 7B 30`).
  - Added an active curve iteration loop specifically for Survival mode (`mIsSurvival != 0`), bypassing vanilla engine jumps to detonate all balls instantly on middle-click.
- **Floating Score Text Color (`src/zumatestingkit.dll.c`)**:
  - Updated middle-click floating score text color in `ZTK_UpdateDevCheat` from dev cyan (`0x00E5FF`) to authentic combo yellow (`0xFFFF00` / RGB 255, 255, 0).
- **11-Color Cream Progression in Gauntlet Mode (`src/zumaextracolor.dll.c`)**:
  - Corrected 0-based sublevel threshold logic (`sub >= 7 ? 11 : 10`) in `ZEC_NumColors`, properly unlocking the 11th ball color (Cream) starting at Sun God 8.
- **Scope-Based Button Draw Wrapper & State Integrity (`src/zumatestingkit.dll.c`)**:
  - Replaced persistent image swapping with a non-destructive scope-based wrapper around `ButtonWidget::Draw`.
  - Removed reliance on global dialog pointers and hardcoded buffer addresses (`0x0054802c`), using dynamic button validation (`*(dialog+0x120/0x124) == btn`) and safe virtual memory queries.
- **Honest Distributor & Mod Metadata Detection (`src/zumadllchecker.dll.c`)**:
  - Prioritized explicit `launch.ini [Main] RealArcade=Yes` and `partner.xml` markers over guessed substrings.
  - Clearly separated distributor claims from mod expansion labels, displaying `(detected)` tags for inferred data.

## [0.4.1.1] - 2026-10-19

- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`)**:
  - Exposed full granular control over previously hardcoded UI elements in `properties/layout.xml`:
    - In-Game HUD: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, and `<LevelBanner>`.
    - Main Menu: `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`.
    - Help Screen: `<DontShowCheckbox>`, `<DoneBtn>`.
    - Gauntlet & Adventure Screen: `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

### Fixed
- **Gauntlet & Adventure Mode Widescreen Text Alignment & Custom Map Tag (`src/zumareshandler.dll.c`)**:
  - Repositioned `"CUSTOM MAP"` tag in Gauntlet Mode from X=150 (where it collided with the left pyramid wall) to X=190, Y=260 inside the door recess.
  - Fixed InfoBox text deformation in widescreen by maintaining canonical bounding width (150px) while scaling line spacing (14px * scale), preserving clean word wrapping.
  - Fixed High Scores title and table collision under non-4:3 aspect ratios via dynamic anchoring against header bounds.
- **`levels.xml` Stage Color Progression Differentiation**:
  - Differentiated stage color progression logic in `builder/patch_assets.py` between Full and Lite editions.
  - **Lite Edition Progression**: Adjusted stages 4–13 to adhere strictly to the vanilla PopCap 6-color engine boundary (Stage 1–3: 4 colors; Stage 4–6: 5 colors; Stage 7–13: 6 colors), preventing out-of-bounds palette crashes caused by attempts to spawn colors beyond vanilla limits without `zumaextracolor.dll`.
  - **Full Edition Progression**: Preserved custom 11-color palette progression powered by `zumaextracolor.dll` (Stage 1–3: 4 colors; Stage 4–6: 6 colors; Stage 7–9: 8 colors; Stage 10–12: 10 colors; Stage 13: 11 colors).
  - Updated `build_lite.bat` to pass `--lite` flag to `builder/patch_assets.py`, and added directory name suffix matching (`-lite`) for automated workspace detection.
- **Diagnostic Checker & Script Version Alignment**:
  - Synchronized `ZUCOMPLELUXE_VERSION` define and diagnostic window titles to `v0.4.1.1` in `src/zumadllchecker.dll.c`.
  - Updated builder banners and logging messages in `build_full.bat` and `build_lite.bat`.

## [0.4.1] - 2026-10-19

### Added
- **Zero-Dependency Toolchain Bootstrap (`builder/bootstrap.bat`)**:
  - Unified toolchain engine shared across Full and Lite editions.
  - Automatic detection and portable fallback to embedded Python 3.11.9 amd64 with built-in cryptographic SHA-256 integrity verification.
  - Automated pip bootstrapping and package pinning (`builder/requirements.txt`: capstone, numpy, packaging, pefile, pillow, ziglang).
  - Multi-tier 32-bit compiler probing (`builder/probe_compiler.py`) with kernel-level GUI error dialog suppression (`SetErrorMode(0x8003)`).
  - Universal Zig cross-compiler fallback targeting `x86-windows-gnu` for clean machines without native MinGW.
- **Git CRLF Line Ending Enforcement (`.gitattributes`)**:
  - Mandated `eol=crlf` for all `.bat` and `.cmd` files to ensure stability across git checkouts and zip releases.

- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`)**:
  - Exposed full granular control over previously hardcoded UI elements in `properties/layout.xml`:
    - In-Game HUD: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, and `<LevelBanner>`.
    - Main Menu: `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`.
    - Help Screen: `<DontShowCheckbox>`, `<DoneBtn>`.
    - Gauntlet & Adventure Screen: `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

### Fixed
- **Gauntlet & Adventure Mode Widescreen Text Alignment & Custom Map Tag (`src/zumareshandler.dll.c`)**:
  - Repositioned `"CUSTOM MAP"` tag in Gauntlet Mode from X=150 (where it collided with the left pyramid wall) to X=190, Y=260 inside the door recess.
  - Fixed InfoBox text deformation in widescreen by maintaining canonical bounding width (150px) while scaling line spacing (14px * scale), preserving clean word wrapping.
  - Fixed High Scores title and table collision under non-4:3 aspect ratios via dynamic anchoring against header bounds.
- **Missing Python Module Crashes**:
  - Resolved `ModuleNotFoundError: No module named 'numpy'` by enforcing prioritized dependency verification before asset generation.
- **Batch Parenthesis Syntax Error**:
  - Eliminated cmd.exe parenthesized block parse crashes (`. was unexpected at this time`).
- **Export Symbol Name Preservation**:
  - Added strict PE export verification via `pefile` to validate exact undecorated symbols across all sidecar DLLs.
- **Testing Kit Tutorial Screen & Asset Optimization (`src/zumatestingkit.dll.c` & `builder/patch_assets.py`)**:
  - Bound tutorial screen ball display directly to vanilla PopCap ball textures (`IMAGE_RED_BALL` .. `IMAGE_PURPLE_BALL`) via `ResourceManager` with global engine pointer fallbacks, rendered dynamically with 90° CCW rotation via native `Graphics::DrawImageRotatedF` (`0x00450740`).
  - Rendered mode titles (`ADVENTURE MODE`, `GAUNTLET MODE`, `MAIN MENU`) dynamically using native `CancunFloat14` font, eliminating obsolete `tut_ball_*.gif` and `tut_title_*.gif` bitmap dependencies.
  - Removed all `os.remove` file deletions from `builder/patch_assets.py`, ensuring zero-touch non-destructive behavior across game directories.

## [0.4.0.1] - 2026-10-18

- **Granular Extended Layout & Unmapped UI Engine (`docs/UNMAPPED_AND_EXTENDED_LAYOUT_ELEMENTS.md`)**:
  - Exposed full granular control over previously hardcoded UI elements in `properties/layout.xml`:
    - In-Game HUD: `<LivesPos>`, `<StageName>`, `<ScoreText>`, `<ProgressBar>`, `<MenuBtn>`, and `<LevelBanner>`.
    - Main Menu: `<WelcomeText>`, `<UserSwitchText>`, `<Hat>`.
    - Help Screen: `<DontShowCheckbox>`, `<DoneBtn>`.
    - Gauntlet & Adventure Screen: `<GauntletTitle>`, `<HighscoreRow>`, `<HighscoreTitle>`.

### Fixed
- **Gauntlet & Adventure Mode Widescreen Text Alignment & Custom Map Tag (`src/zumareshandler.dll.c`)**:
  - Repositioned `"CUSTOM MAP"` tag in Gauntlet Mode from X=150 (where it collided with the left pyramid wall) to X=190, Y=260 inside the door recess.
  - Fixed InfoBox text deformation in widescreen by maintaining canonical bounding width (150px) while scaling line spacing (14px * scale), preserving clean word wrapping.
  - Fixed High Scores title and table collision under non-4:3 aspect ratios via dynamic anchoring against header bounds.
- **Asset Patcher Re-patch & Replace (`builder/patch_assets.py`)**:
  - Modified asset pipeline to always load pristine original assets from `modules\bak\` (`baDotz.gif`, `resources.xml`, `levels.xml`) and re-synthesize/overwrite target files instead of skipping when files already exist.
  - Ensured `DialogButtonLocked.jpg` and `_Dialogbuttonlocked.gif` are always regenerated from their respective base assets and replaced deterministically.

## [0.4.0] - 2026-10-18
