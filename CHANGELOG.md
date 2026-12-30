# Changelog

All notable changes to the **ZuCompleluxe** framework will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

---

## [v0.9.3] - 2026-12-30

### Added
- **Sidecar #20 - Loading-Screen Tips Popup (`zumapopup.dll`)**:
  - Added a 9-slice stone `dialogbox` tips popup during loading with delayed appearance, randomized tips, hover-pause, `<` / `>` / `X` controls, gold countdown timer bar, collapsible `? TIPS` Cancun pill (16:9 and 4:3), `<LoadingPopup>` `layout.xml` configuration, and automatic sprite visual-bounds detection (`detect_btn_visual_bounds`).
- **Android & iOS Synchronous Native Crash Catcher & Error Report UI (`zuma_runner_jni.c`, `zc_win32_native.{h,c}`, `zc_ios_glview.m`)**:
  - Added ART `libsigchain`-safe `SIGSEGV`/`SIGBUS`/`SIGFPE`/`SIGILL` fault capture on both the Android emulator thread and worker pthreads, extracting live ARM64 AOT guest registers + module RVA, writing `crash.txt`, and opening `showErrorReportDialog`.
  - Added pure-POSIX synchronous fault capture (`SIGSEGV`/`SIGBUS`/`SIGFPE`/`SIGILL` + `sigaltstack` + `sigsetjmp`) and native `UIAlertController` crash dialog (with Copy Crash Log) on iOS (`zc_ios_glview.m`).
- **Android ADPF Performance Hinting (`zuma_runner_jni.c`)**:
  - Dynamically loads `APerformanceHintManager` (`libandroid.so`, API 33+) with a `16.67 ms` frame target to keep gameplay scheduled on big cores.
- **Documentation (`docs/`)**:
  - Added `docs/achievement_system_specification.md`, updated `docs/sidecar_dll_overview.md` (`20` Lite modules with `ImageBase` map), and cross-linked `docs/achievement_system_roadmap.md` Section 6.

### Changed
- **ARM64 / Native Runtime Performance Overhaul (`ZC_AOT_BUNDLE_VERSION = 7`)**:
  - Separated colliding `ImageBase` addresses (`zumablends.dll`, `zumacolorramp.dll`, `zumaextraadv.dll`, `zumapopup.dll`) for 100% AOT execution across all 20 Lite sidecars.
  - Extended `zc_aot_compiler.c` (`.reloc` auto-seeding, `0x53`/`0x52` prologues, `8B 41` thunks, post-trampoline resumes) and added ARM64 `0xF7 /4,/5,/6,/7` (`MUL`/`IMUL`/`DIV`/`IDIV`) + x86_64 `0xF7 /4,/5` emitters.
  - Added native ARM64 `hook_BgStars_UpdateLoop` (`0x00412201`), `DDImage` support in `MemoryImage::Blt`/`FillRect`/`StretchBlt`/`BltRotated`, ARM64 NEON `pal8` `NormalBlt`/`StretchBlt`/`axis0` `BltRotated` + shadow darkening, GLES `.bgr` shader swizzle with double-buffered swap, `MSVCRT.DLL!strncat`, and `zumapathattr.dll` pointer caching + fast early-returns.

### Fixed
- **Achievement Path-Trail CPU Bug (`zumaachievement.c`)**: Fixed `clear_path_trail_kind()` zeroing empty slots every 100 Hz tick (`kind == 0`).
- **`WayPointMgr::CalcPerp` Crash Guard (`0x004074B4`, `zumapathattr.dll`)**: Added empty/OOB guards across `CalcPerp`, `CalcAvgRotation`, `GetPerp`, and `GetRot`.
- **Module Checker Parity**: Synchronized all `20` Lite sidecars (including `zumaextraadv.dll` and `zumapopup.dll`) across all platforms while keeping WebP/Transition/Overlay excluded from Lite.
- **Android & iOS Screen Recording, Discord Streaming, Game Mode & Touch Input**: Unified streaming stability (`singleTop`, `onStop`/`onStart`, `FLAG_KEEP_SCREEN_ON`, EGL recovery, 15 Hz keep-alive, AAudio capture + Game Mode, iOS `AVAudioSession`/`GCSupportsGameMode`), unblocked top-edge buttons (`WindowInsetsController` + `SHORT_EDGES` + `KEYCODE_BACK -> VK_ESCAPE`), and refined release-on-tap + 420 ms long-press right-click touch semantics without post-long-press double-click spam.

## [v0.9.2] - 2026-12-29

### Fixed
- Android & cross-platform SAF file/folder pickers and native save export (`ACTION_CREATE_DOCUMENT`, `NSSavePanel`, iOS document export).
- In-process `ZuLuxer` Android/iOS installation support and standalone `ZuLuxer` Luxor folder/`data.mjz` picker.
- Explicit desktop-only notice for `ZuPather` on Android/iOS (requires Windows, Linux, or macOS).
- Lowered Intel `x86_64` macOS minimum deployment target from `10.14` to **`10.9 Mavericks`** (`mach_absolute_time` / `gettimeofday` replacing macOS 10.12 `clock_gettime`; `--minos` flag + `sdl2-compat` classic SDL2 warning).
- Added 2-finger vertical swipe scroll (`WM_MOUSEWHEEL`) with fractional wheel accumulation (`g_wheel_accum`) and wider scrollbar hitbox (`±10 px`) in `zumaachievement.dll`, preserving 2-finger tap right-click & 1-finger controls.
- Added hardware `ACTION_SCROLL`, physical keyboard nav/editing keys, and upgraded standalone `PatcherActivity` `resolveTreeDocPath()` (`home:`, `raw:`, trailing `/`).
- Converted VC70 1-channel grayscale alpha-mask JPEGs to 3-channel RGB JPEGs for `SexyAppFramework` compatibility (eliminating black corruption/crashes) and resolved stale `zumadllchecker.dll` version cache.
- Added XP-safe TLS bypass `ZRH_PushBypassImagesRedirect`/`ZRH_PopBypassImagesRedirect` (`zumareshandler.dll`) via `zas_call_orig_or_webp_base()` plus one-time `.ach_cache_v2` / `.ztk_cache_v2` self-healing cache migration, fixing `...CTIONS` ghost text on `ach_screen_bg.jpg` and `K | B` split on `ach_btn_back_3state.jpg` when `imagescustomres/` is active.
- Fixed missing coin-shattering and foreground sparkles (`prio=5`) in `zumapriority.dll`: removed per-frame `ClearExtSparkles()` from `ClearExtDrawer()`, moved cleanup to `ZPR_OnLoadBegin()` / `ZPR_OnHoleMgrDestroy()`, and raised extended sparkle interception from `prio >= 5` to `prio >= 6`.
- Fixed multi-edition VC80 (`PopCap 1.1` & `Steam PopCapLoader`) hooks in `zumaachievement.dll` (`Board::DoLoseLife` + Steam `ResourceManager::GetNumResources` AOB) and `zumaextraadv.dll` (`.zdata` `'ZRES'` `Graphics::FillRect`, silenced spurious VC80 `std::string::assign` error, and `0x610 + zuma_abi_app_bias()` for `HighScoreMgr::GetHighScores` / `AddHighScore`).
- Fixed Full-Game `images/` and `imagescustomres/` coexistence (`src/app/zc_resource.c`): stopped moving vanilla `images/` assets to `bak/images/` when deploying `imagescustomres/` overrides so disabling `zumareshandler.dll` never loses vanilla assets, and added Windows resource parity for `ach_mm_trophies_6x3_sheet.jpg` & `_ach_mm_trophies_6x3_sheet.jpg`.
- Hardened `zumareshandler.dll`: added cross-extension shadowing guard (`zrh_has_customres_sibling_ext`) and opaque `imagescustomres/<stem>.webp` legacy alpha-mask suppression (`zrh_should_suppress_legacy_mask`) so vanilla `images/LoaderBar.gif` and `images/_mmscreen.gif` cannot override or corrupt HD `imagescustomres/` assets.
- Hardened `zumadisplay.dll`: added VC70 `Board::Pause` underflow clamp (`0x403fe0`) preventing stuck pause unable to continue, replaced global `g_pfnOrigWndProc` with a 16-slot per-HWND subclass table eliminating WndProc recursion/stack overflow on Fullscreen toggle, and added `SyncActiveDimensions()` when `zumareshandler.dll=0`.

## [v0.9.1] - 2026-12-29

### Fixed
- **`zumaextraadv.dll` & `zumaachievement.dll` `Sexy::Font` Vtable Fix (`src/zumaextraadv.c`, `src/zumaachievement.c`)**: Fixed `font_ascent()` (`vt[0x00]` -> `vt[0x04]`, `Font::GetAscent()`) and `font_height()` (`vt[0x04]` -> `vt[0x10]`, `Font::GetHeight()`), preventing `FONT_DIALOG` destruction, missing Adventure Mode labels, and `R6025` crashes.
- **5-OS Structural Asset Parity (`compat/macos/build_macos.sh`, `compat/ios/build_ios.sh`, `compat/android/build_android_pc.sh`)**: Fixed macOS & iOS Lite bundling to include all `176` Lite `assets/full-game` files (`22 MB`), and added the `16` missing Achievement Trophy/VFX files to Android Lite (`72/72` `patch-only` parity across all platforms).
- **CI/CD Speedup & Parity Gates (`.github/workflows/ci.yml`)**: Switched macOS/iOS runners to `macos-15`, added `concurrency` cancellation, Homebrew caching, and strict `DLL=19`, `FG=176`, `PO=72` assertions.

## [v0.9.0.1] - 2026-12-29

### Fixed
- **`zumaextraadv.dll` Adventure Mode Dialog Font Destruction & `R6025` Crash (`src/zumaextraadv.c`)**:
  - Corrected `Sexy::ImageFont` vtable offsets in `font_ascent()` (`vt[0x00]` → `vt[0x04]`, `Font::GetAscent()`) and `font_height()` (`vt[0x04]` → `vt[0x10]`, `Font::GetHeight()`).
  - Previously, calling `vt[0x00]` invoked `ImageFont::~ImageFont` directly on `FONT_DIALOG` during dialog rendering, hiding mode labels and causing a fatal `R6025 - pure virtual function call` crash on dismiss.

## [0.9] - 2026-12-28

### Added
- **Synced with ZuCompleluxe v0.9 (19 Sidecars, 5 OSes)**:
  - Added **Achievements, Trophies & Unlockable Rewards System** (`zumaachievement.dll`, sidecar #18) with dual-source VFX strips, frog skins (including fixed full-RGB eyeblink cache), single `ach_screen_bg.jpg` consolidation, and persistent per-mod `cached_images/` JPEG pair caching.
  - Added **Multi-Mode Extra Adventure Engine** (`zumaextraadv.dll`, sidecar #19) with `<AdventureMode>` wrapper parsing and adaptive mode picker dialog.
  - Added **Colorblind Official Embedded Symbols** (`zcb_embedded_symbols.h` + `zc_tiny_inflate.h`) so cached `_baSymbol.jpg` and `_baDotSymbol.jpg` match official repo sheets exactly.
  - Added **macOS & iOS Native Compatibility** (`compat/macos/`, `compat/ios/`) and Apple CI jobs (`build-macos`, `build-ios` with `--lite` and 19 sidecars).
  - Updated `zuma_linux_checker_ui.c` to clip floating group box titles inside the scroll container (`CLAY_CLIP_TO_ATTACHED_PARENT`).
  - Excluded Full-only WebP/Overlay/Transition modules (`zumawebploader`, `zumawebpplayer`, `zumaoverlay`, `zumatransition`) and `.webp` media to keep Lite compact.

---

## [0.8.2] - 2026-12-23

### Changed
- **Public Full Edition Repository & Simplified Auto-Updater (`src/app/zc_menu.{h,c}`, `src/app/zc_main.c`, `src/app/zc_clay_ui.{h,c}`, `src/app/zc_config.{h,c}`, `src/app/zc_update.{h,c}`, `compat/linux/zc_linux_updater.c`, `compat/linux/zuma_linux_gui.c`, `compat/android/patcher/`)**:
  - Synced shared updater/UI cleanup from ZuCompleluxe Full Edition (`v0.8.2`), unifying public dual-provider failover (`GitHub -> GitLab`) across Windows, Linux, and Android without authentication prompts or credential vault code.

### Fixed
- **Steam Windows `modules\zumadllchecker.dll` / `bass.dll` Load Failure (`src/app/zc_pe_stages.c`, `src/app/zc_pe_stages_ext.c`, `src/zuma_conf_path.h`, `src/zumadllchecker.dll.c`, sidecar DLLs)**:
  - Fixed launch failure on Windows Vista/7/10/11 Steam builds where `DRMProtectRun2` extracts the inner patched executable to `C:\ProgramData\PopCap Games\Zuma\popcapgame1.exe` and passes `-changedir="<game_dir>"`. Previously `.zldr` called `SetDllDirectoryA("modules")` (removing CWD from the Win32 DLL search order) before passing relative `"modules\\zumadllchecker.dll"` to `LoadLibraryA`, and `.zres` failed to resolve `"modules\\zumareshandler.dll"` reliably.
  - Updated `.zldr` (pure `[RX]`, stack-allocated scratch buffers, preserving verbatim `"modules\\<dll>"` strings for sidecar neutralization) to resolve `<game_dir>` in 3-tier order (`-changedir=` -> CWD -> executable directory), call `SetCurrentDirectoryA`, call `SetDllDirectoryA("<game_dir>\\modules")` while loading all sidecars via absolute `<game_dir>\\modules\\<dll>` paths, and then switch `SetDllDirectoryA` to `<game_dir>` (or `NULL` if empty) before `OEP` so `LoadLibraryA("bass.dll")` resolves cleanly under Steam `DRMProtectRun2`. Updated `.zres` (`zc_pe_stages_ext.c`) to check `name_va[0] != '\0'` for neutralization and pass `"modules\\zumareshandler.dll"` relative to CWD.
  - Added `-changedir=` parsing as Step 0 in `zuma_conf_resolve_exe_dir()` (`src/zuma_conf_path.h`), updated `CheckModules()` in `zumadllchecker.dll`, and replaced raw `GetModuleFileNameA(NULL, ...)` game-directory lookups with `zuma_get_game_dir()` across the shared sidecars (`zrh_layout.c`, `zumacolorblind.c`, `zumadisplay.dll.c`, `zumaextraoption.c`, `zumaextraskin.c`, `zumapathattr.dll.c`, `zumapriority.c`, `zumareshandler.dll.c`).
- **Static PE `.tls` (`fs:0x2c`) Support in Native Runtime (`compat/native_runtime/zc_pe_loader_native.{h,c}`, `compat/native_runtime/zc_win32_native.{h,c}`)**:
  - Added per-thread TLS pointer array allocation (`teb_va + 0x200`, linked at `teb_va + 0x2C`), sequential `tls_slot` assignment into `*img->tls_index_va`, and `.tls` template copying/zero-fill for main and worker threads so MSYS2/GCC-compiled sidecar DLLs execute cleanly on Linux and Android native runtimes.

---

## [0.8.1] - 2026-12-06

### Added
- **Dynamic 2-Layer Unbounded Color Ramp & RAM Balancing Sidecar (`zumacolorramp.dll`, `src/zumacolorramp.{h,c,def}`, `src/zumaextracolor.dll.c`, `assets/full-game/levels/levels.xml`, `src/app/*`, `compat/*`)**:
  - Added standalone Sidecar #21 (ID `143`, Full + Lite, 100% AOB-resolved `CurveMgr::AddPendingBalls` across VC70 & VC80) that dynamically ramps active ball colors alongside live Zuma Bar progress (`0..100%`), scales clump `repeat` and `single` density per curve count (`1P..6P+`), and balances `speed`, `start`, `slowfactor`, and powerup frequencies strictly in RAM for `>= 8`-color levels without altering vanilla `levels.xml`.
  - **Layer 1 (Declarative XML)**: Dynamic `realloc`-based `levels.xml` parser (`ZcrXmlDb`, tolerating duplicate attributes and supporting `diffi`/`diff` & Stage 13 Cosmic `dmylvl` bypass onto `lvl131`) reads `<Settings colorramp="..." />` (`"4@0,5@35"`, `"6..10@68"`, `"7..12@75"`, `"off"`/`"flat"`, single values) and optional `rampbalance="off"`. Updated Full-Game Adventure `<Settings>` (`lvl11..131`) and replaced `colors="5"` on `lvl16` (*tzompantli*) with `colorramp="4@0,5@35"`.
  - **Layer 2 (Unbounded Fallback)**: Dynamically computes smooth ramps with zero fixed bounds on stage index, sub-level (`1-6..1-100+`, `14+`), or curve count (`1P..10P+`) following canonical `4 / 6 / 8 / 10 / 12` caps (`Stages 1-3: 4`, `4-6: 6`, `7-9: 8`, `10-12: 10`, `13+: 12`; Gauntlet Rabbit/Eagle/Jaguar/Sun God 1-7/8+), powering Patch-Only and Gauntlet automatically.
- **Multi-Edition Retail *Zuma Deluxe* Support (`src/zuma_abi.h`, `src/zuma_hook_util.h`, `src/app/zc_pe_upx.{h,c}`, `src/app/zc_site_resolver.{h,c}`, `src/app/zc_pe_stages*.c`, `src/app/zc_pe_verifier.c`, `src/app/zc_pe_patcher.c`, `src/*.c`, `compat/*`)**:
  - Added simultaneous support across the Windows PE patcher, PE integrity verifier, all injected sidecar DLLs, and Linux/Android native runtimes for Vanilla Retail `v1.0.0.1` (`VC7.0`, `widget_bias = 0x00`, `app_bias = 0x00`), Steam `AppID 3330` (`VC8.0` LTCG wrapped inside `!popcapdrmprotect!`, `widget_bias = 0x30`, `app_bias = 0x154`), and PopCap Direct `v1.1.0.0` (`UPX` + Authenticode `VC8.0`, `widget_bias = 0x30`, `app_bias = 0x15C`), including VC80 `Widget` / `ZumaApp` / `DDImage` struct-bias dispatch and `WriteCenteredLine` hidden `sret` (`ret 0x10`) ABI handling.
  - Preserves Steam's `1,855,906`-byte outer `!popcapdrmprotect!` DRM container byte-for-byte (updating only the outer PE `CheckSum` and zeroing `DataDirectory[4]`) while unpacking, patching, and re-wrapping the inner engine PE32 under GPLv3 + Section 7 Runtime Interoperability Exception.
- **Parameterized Level Variants & Gauntlet Skin System (`src/zumaextraskin.{h,c,def}`, `src/zumablends.c`, `src/zumapriority.c`, `src/zumadllchecker.dll.c`, `src/app/*`, `compat/*`)**:
  - Added standalone zero-dependency sidecar `zumaextraskin.dll` (ID `141`, 100% AOB-resolved) enabling a single `<Graphics>` definition in `levels/levels.xml` to take per-slot `<StageProgression var1..var13>` inputs and filter `<Sprite>`, `<Cutout>`, `<BackgroundAlpha>`, and `<TreasurePoint>` nodes using single, negated (`!`), or multi-condition `when="..."` expressions (`when="sunset,night"`, `when="!sunset"`), plus optional background image overrides via `<Variant>` or `<Graphics vars="...">`. Omitted/`default`/`none`/`all` `when` values render unconditionally across all modes, explicit skin conditions activate filtering, and declaring any `<Variant>` replaces the implicit `Default` slot with the map's first variant as its always-unlocked base skin (reverting to implicit `Default` when 0 variants are declared).
  - Binds active variants independently per `LevelDesc` instance before `SpriteMgr` async background loading (zero unused sprite decoding), preserves the bound skin across life-restart resets (`Board::Reset` with `isRestart != 0`), and notifies `zumablends.dll` and `zumapriority.dll` dynamically via optional `GetModuleHandleA("zumaextraskin.dll")` -> `ZEV_MatchWhenForActiveLevel`.
  - Added per-profile Adventure-to-Gauntlet variant unlock tracking (`userdata/variants.ini`, `DevTester` unlocks all), automatic Random-within-Random / Sequence-within-Random variant selection, `<SkinSwitcher>` XML layout controls in `properties/layout.xml` (dynamically scaled across all resolutions from `480x320` to `4K`+), and 4-stage **`day` (`opacity="1"`, Stages 1-3) / `sunset` (`../spiral/sunset`, `opacity="0.9"`, Stages 4-6) / `night` (`../spiral/moonlight`, `opacity="0.8"`, Stages 7-9) / `storm` (`../spiral/storm_des` `color` + `../spiral/storm_lit` `hard_light`, `opacity="0.7"`, Stages 10-12)** overlays paired with per-map `lights` across all `20` playable Full-Game levels (excluding `dummy` and `tzompantli`).
- **Relative Forward/Backward Level Asset Paths (`src/zumacustompath.{h,c,def}`, `src/zumaextracurve.dll.c`, `src/zuma_hook_util.h`, `src/app/*`, `compat/*`)**:
  - Renamed `zumaextrapath.dll` -> `zumaextracurve.dll` and introduced standalone zero-dependency sidecar **`zumacustompath.dll`** (Sidecar #20, ID `142`, Full + Lite), hooking `LevelParser::FixFileName` cleanly via dynamic AOB to resolve relative forward (`./`), backward (`../`, parent-clamped to the game root with Windows drive stripping), root-anchored (`/`, `@/`), and `dir="..."` asset paths across `levels/levels.xml`, `zumaextracurve.dll`, `zumaextraskin.dll`, `zumawebploader.dll`, `zumawebpplayer.dll`, and `zumareshandler.dll` (thumbnail ID sanitization), with automatic legacy config migration and stale `zumaextrapath.dll` cleanup.
- **Per-Layer `opacity="0..1"` Support in `levels/levels.xml` (`src/zumapriority.c`)**:
  - Added optional `opacity` floating-point attribute (`0.0..1.0`, default `1.0`) across `<Sprite>` and `<Cutout>` layers (`pri 0..20`) in `zumapriority.dll`, composing multiplicatively with Stage transition fades (States 1, 2, 5, and 6), `when="..."` skin conditions, and all 33 Affinity blend modes in `zumablends.dll` on Windows and Linux.
- **Full-Game Level `overunder` (*Sun Monolith*) & `tunnellevel` / `groovefest` Updates (`assets/full-game/levels/overunder/`, `assets/full-game/levels/tunnellevel/`, `assets/full-game/levels/groovefest/`, `assets/full-game/levels/perm_thumbnails/overunder.jpg`, `assets/full-game/levels/levels.xml`)**:
  - Added reconstructed `1200x675` level `overunder` (*Sun Monolith*) with `4` priority sprites, `1` tunnel cutout, `pri="12"` `hard_light` overlay (`overlay3.webp`) paired with shared `sunset`/`night` (`pri="10"`/`pri="11"`) & `day`/`sunset`/`night` opacity rules (`1`/`0.8`/`0.6`), pre-rendered `320x240` `perm_thumbnails/overunder.jpg`, and Stage `6-6`, `9-6`, `12-6` progression entries (`lvl66`/`lvl96`/`lvl126`).
  - Updated `tunnellevel` (*Citadel of Quetzalcoatl*) `pri="12"` overlay (`overlay.webp`), backdrop (`tunnellevel.jpg`), and both `tunnellevel.dat` & `groovefest.dat` curve data (final tunnel attributes) to the latest mod assets.
- **Linux & Android Native Runtime Fault Capture, SEH Unwinding & Expanded Win32/WinNLS/DirectSound Stubs (`compat/linux/zuma_linux_runner.c`, `compat/native_runtime/zc_win32_native.{h,c}`)**:
  - Added `SIGSEGV`/`SIGBUS` `sigaction` (`SA_ONSTACK`) + `siglongjmp` capture on the Linux emulation thread to route runtime faults cleanly into the Clay Error Report UI and `crash.txt`, plus guest-stack SEH `RaiseException`/`RtlUnwind` dispatch, closed-handle worker thread slot reclamation, `IDirectSoundBuffer::GetFormat`, `KERNEL32.DLL` file-mapping (`CreateFileMappingA/W`, `OpenFileMappingA/W`, `MapViewOfFile`, `MapViewOfFileEx`, `UnmapViewOfFile`, `FlushViewOfFile`), `IsBadStringPtrA`, `ConvertDefaultLocale`, WinNLS/locale/codepage (`GetACP`, `GetOEMCP`, `IsValidCodePage`, `IsValidLocale`, `GetCPInfo`, `GetLocaleInfoA/W`, `GetStringTypeA/W`, `LCMapStringA/W`, `CompareStringA/W`, `EnumSystemLocalesA`), and `MSVCRT.DLL` character-classification/case stubs (`toupper`, `isalpha`, `isdigit`, `isalnum`, `islower`, `isupper`, `isspace`, `isxdigit`).
- **Credits Sidecar Update (`src/zumacplxcredit.dll.c`, `docs/credits_system.md`)**:
  - Added Beta Tester `p6t15` directly above `Baldi145` in the extended Credits table (`ZCC_CREDITS_TOTAL = 70`).
- **Windows XP SP3 & Unpatched Windows 7 Embedded BearSSL TLS 1.2 Auto-Updater (`src/app/zc_tls12_http.{h,c}`, `src/app/zc_tls12_trust_anchors.h`, `third_party/bearssl/`, `src/app/zc_update.c`, `src/app/zc_config.{h,c}`)**:
  - Embedded zero-SIMD **BearSSL 0.6** (TLS 1.2 + 170 Mozilla Root CA anchors over `ws2_32` + `advapi32`) as direct HTTPS transport on Windows XP (`os_maj < 6`) and automatic WinHTTP fallback on unpatched Windows 7, enabling GitHub/GitLab Auto-Update checks, OAuth/session requests, and binary downloads without OS Schannel TLS 1.2 support.

### Changed
- **O(1) `.zabi` Runtime Dispatch & Patcher UI Rendering Optimization (`src/zuma_abi.h`, `src/zuma_hook_util.h`, `src/app/zc_pe_stages.c`, `src/app/zc_clay_ui.c`, `src/*.c`)**:
  - Stamped pre-resolved `ZumaAbiHeader` (`magic = 0x4942415A`) at `.zdata + 0xC80` during PE patching so sidecars and native runners read edition biases and core engine RVAs in `O(1)` at initialization instead of repeating runtime AOB and disk scans.
  - Added cached GDI brush/pen pools, a 32-bit top-down `DIBSection` backbuffer, and hover-signature redraw deduplication in `ZuCompleluxe.exe`.
- **`zumaextrapath.dll` -> `zumaextracurve.dll` Module Rename & Automatic Upgrade Migration (`src/zumaextracurve.dll.c`, `src/zumatestingkit.dll.c`, `src/zumadllchecker.dll.c`, `src/app/*`, `compat/*`, `CMakeLists.txt`, `build_app_*.bat`, `res/*.rc`, `docs/*`)**:
  - Renamed the 4-10 multi-curve engine sidecar from `zumaextrapath.dll` to `zumaextracurve.dll` across Full and Lite editions (Windows, Linux, and Android), with automatic legacy `zucomplexconf.ini` key migration and stale `zumaextrapath.dll` removal during patching and checker startup.
- **Full-Text Error Report GitHub/GitLab Issue URLs (`src/zumaerrorreport.c`, `compat/linux/zuma_linux_error_ui.c`, `compat/android/runner/java/com/rizkybayuu/zumadeluxe/ZumaRunnerActivity.java`)**:
  - Replaced hardcoded `850`/`900`/`1200`-character truncation limits with `+` space encoding and dynamic URL-length fitting (`7,600` bytes on Windows Vista+/Linux/Android and `2,000` bytes on Windows XP) so full `crash.txt` reports populate directly without clipping whenever within HTTP `GET` limits, falling back to UTF-8/newline-safe clipping plus automatic clipboard copy if exceeded.
- **Pure C99 Procedural Retail Asset Synthesis (`src/app/zc_proc_assets.{h,c}`, `src/app/zc_proc_recipes.h`, `src/app/zc_image_scaler.c`, `src/app/zc_asset_patcher.c`, `src/zumareshandler.dll.c`, `compat/common/zc_android_image_scaler.c`, `compat/common/zc_android_pe_patcher.c`)**:
  - Replaced **30** PopCap-derived and AI-generated image files in `assets/patch-only/images/` (22 menubar tile/mask PNGs, `helpfront_dev.jpg`, `_helpfront_dev.gif`, `helpback_dev.jpg`, `tut_mouse_m.jpg`, `advtemple5.jpg`, `_advtemple5.gif`, `advdoor5.jpg`, and `outscreen.jpg`) with on-the-fly pure C99 procedural synthesis strictly from local retail *Zuma Deluxe* assets across Windows, Linux, and Android, leaving only the 9 handcrafted assets in `assets/patch-only/images/`.
  - Synthesized `images/outscreen.jpg` (`480x160`) as 3 mutually-seamless 6-octave toroidal Perlin temple masonry tiles (`helpback.jpg`, `helpfront.jpg`, `Menubar.jpg`, `advtemple1.jpg`) featuring outward-protruding `_baSymbol.jpg` carvings for all 12 ball symbols (`1-4`, `5-8`, `9-12`), removed the static `src/outscreen_data.h` array, and updated `zumareshandler.dll` to slice and tile the 3 stone themes seamlessly across border grids.
- **Windows XP Explorer File Manager Folder Picker (`src/app/zc_clay_ui.c`, `CMakeLists.txt`, `build_app_full.bat`, `build_app_lite.bat`)**:
  - Upgraded the Windows XP folder browse fallback in `zc_ui_pick_folder()` from `SHBrowseForFolderA` tree view to a native File Explorer dialog (`GetOpenFileNameA` with `OFN_EXPLORER | OFN_ENABLESIZING | OFN_ENABLEHOOK`), supporting initial directory opening, subfolder/parent selection, typed path navigation, Places Bar, and view modes, while keeping Vista+ `IFileOpenDialog` and an upgraded `OleInitialize` + `BIF_EDITBOX` `SHBrowseForFolderA` emergency fallback.
- **GPU/SIMD Skin Rendering & WebP Memory Optimization (`src/zumablends.c`, `src/zumawebp_player.c`, `src/zumawebpplayer.c`, `compat/native_runtime/zc_native_blitter_inject.c`, `compat/native_runtime/zc_native_webp_inject.c`)**:
  - Extended `zumablends.dll` D3D7 GPU hardware acceleration (`Hard Light`, `Multiply`, `Screen`) to translucent `opacity < 1` layers (eliminating per-frame PCIe backbuffer `Lock`/`Unlock` stalls on `sunset`/`night` overlays) and trimmed `MAX_HW_CACHE` from `8` -> `3` active slots.
  - Added native Linux x86_64 SSE2 and runtime-dispatched AVX2 SIMD row blenders across core Affinity blend modes (`Normal`, `Darken`, `Multiply`, `Lighten`, `Screen`, `Add`, `Overlay`, `Hard Light`, `Difference`), alpha/fade `NormalBlt` paths, and `VP8X` `SrcOver` WebP compositing.
  - Added direct-to-backbuffer zero-copy WebP decoding (`direct_back`) for standalone-frame animations (saving one full `w x h` BGRA canvas and full-frame copy per player) and tightened off-screen WebP hibernation timeout from `2500` ms -> `400` ms.
  - Added `madvise(..., MADV_DONTNEED)` physical memory reclamation in `zc_win32_native_guest_free()`, converted Linux SDL2 SFX storage from interleaved `float32` stereo to native-channel `int16_t` (`50-75%` less SFX RAM), capped host glibc arenas (`M_ARENA_MAX=2`) with periodic `malloc_trim(0)`, right-sized the runner framebuffer, throttled busy `Sleep(0)` loops, and added unfocused/idle throttling in `zucompleluxe-gui` (`poll_running_game_status` `250` ms -> `1500` ms + `SDL_WaitEventTimeout`).

### Fixed
- **Windows Coin Disappear Animation Missing Under `Visual3D=1` (`src/zuma_rotator.h`, `src/zumaextraoption.c`, `compat/native_runtime/zc_native_blitter_inject.c`)**:
  - Added `zr_stretch_blt_raw`, `zr_stretch_blt_to_mem`, and `zr_stretch_blt_to_dd` (with 8-bit paletted decoding, RGBA tint/alpha fade, 32/16-bit surface support, and source frame sub-rect clamping) and hooked `DDImage::StretchBlt` and `MemoryImage::StretchBlt` in `zumaextraoption.dll`, fixing the invisible 8-bit upscaled `IMAGE_COIN` zoom/fade animation caused by PopCap's broken `MemoryImage::SlowStretchBlt` 8-bit upscale path on Windows.
  - Added `zumaextraoption.dll` `StretchBlt` detour interception (`hook_zeo_DDImage_StretchBlt` / `hook_zeo_MemoryImage_StretchBlt`) and tight source sub-rect clamping in `compat/native_runtime/zc_native_blitter_inject.c` to preserve native C/ARM64 acceleration on Linux and Android.
- **12-Color Powerup & `baDotz_extra.gif` JCB Color Alignment (`src/app/zc_image_scaler.c`, `compat/common/zc_android_image_scaler.c`)**:
  - Updated `Orange`, `Cyan`, and `Cream` powerup palette generation (`baAccuracy`, `baBackwards`, `baBomb`, `baLight`, `baSlow`) and `baDotz_extra.gif` dots `6, 8, 10` to use perceptual HSV + JCB tone-curve transforms (`zc_hsv_jcb_transform` / `sc_hsv_jcb_transform`) sourced from `Yellow -> Orange`, `Blue -> Cyan`, and `Yellow -> Cream`, preserving white icons, specular highlights, and glow sprites while leaving `Navy`, `Black`, and `Brown` powerups and legacy ball paths untouched.
  - Replaced `baDotz_extra.gif` dots `7` (`Navy`, from Blue dot `0`) and `9` (`Black`, from Green dot `3`) with darkened midnight navy (`zc_dot_dark_navy_transform` / `sc_dot_dark_navy_transform`) and obsidian black (`zc_dot_dark_black_transform` / `sc_dot_dark_black_transform`) using continuous Phong soft-specular curves so `Navy` clearly separates from Vanilla `Blue`, while keeping dot `11` (`Brown`) unchanged.
- **Authenticode-Safe Trailing ZIP Overlay & Clean PE Symbol Table (`src/app/zc_resource.c`, `builder/zc_zdll_pack.c`, `CMakeLists.txt`)**:
  - Updated `zc_zip_overlay_open()` to inspect PE `DataDirectory[4]` (`IMAGE_DIRECTORY_ENTRY_SECURITY`) and scan for End of Central Directory before any appended Authenticode `WIN_CERTIFICATE` signature table, preventing embedded full-game asset extraction failures on signed Windows builds.
  - Preserved intact COFF symbol/string tables when locating clean PE end offsets in `pe_clean_end_offset()` and linked `ZuCompleluxe.exe` with `--build-id`, `--nxcompat`, and `--dynamicbase` for clean static binary verification (`0` VirusTotal detections).
- **x86 Emulator Memory Bit-String Offset in `BT`/`BTS`/`BTR`/`BTC` (`compat/native_runtime/zc_x86_patch_exec.c`)**:
  - Added signed register bit-index memory byte displacement (`((int32_t)reg >> 5) * 4` for 32-bit, `((int16_t)reg >> 4) * 2` for 16-bit) and 16-bit operand-size handling to `BT`, `BTS`, `BTR`, `BTC`, and Group-8 `imm8` handlers, preventing 256-bit stack bitset aliasing inside VC80 CRT `strcspn` / `setlocale`.

---

## [0.8.0.4] - 2026-11-29

### Fixed
- **Completion Score OK & Last-Ball Stage-End Freeze (`src/app/zc_pe_stages.c`, `src/zumadllchecker.dll.c`)**:
  - Patched `HighScoreMgr::AddScore` (`74 FC` -> `90 90` via static patcher stage `zc_stage_engine_bugfixes` and runtime fallback `ZDC_ApplyEngineHotfixes`) to eliminate the infinite `je` self-loop that randomly froze the game on score ties when the high-score list held more than 10 entries.
- **Scrolling Nebula Stars Stopping (`src/app/zc_pe_stages.c`, `src/zumadllchecker.dll.c`)**:
  - Neutralized the engine debug keybinds (`Board::KeyChar` `'S'` and `StageScreen::KeyChar` `'s'`, `75` -> `EB`) that silently paused background nebula/star movement on keypress.
- **Audio & Settings Persistence Across Repatch (`src/zuma_portable_reg.h`, `compat/linux/zuma_linux_patcher.c`, `compat/android/patcher/jni/zc_patcher_clay_app.c`)**:
  - Enabled portable INI registry redirection even when `ZUMA_NO_CHECKER` is active, seeded missing `[GameOptions]` keys (`MusicVolume`, `SfxVolume`) via one-time Windows Registry fallback migration, and raised `MAX_PRESERVE` from `512` to `4096` lines so trailing `[GameOptions]` and `[ExtraOptions]` sections are no longer truncated when repatching.
- **Low-Volume UI Hover Sound Cutoff (`src/app/zc_pe_stages.c`, `src/zumadllchecker.dll.c`)**:
  - Lowered `VolumeToDB`'s hard mute threshold from `-2000` mB to `-2300` mB so low-volume menu hover sounds remain audible without dropping straight to `-10000` mB.
- **Any-Resolution MainMenu, Gauntlet & HelpScreen Dynamic Layout (`src/app/zc_pe_patcher.c`, `src/app/zc_asset_patcher.c`, `src/app/zc_image_scaler.c`, `src/zumareshandler.dll.c`, `compat/common/zc_android_image_scaler.c`, `assets/full-game/properties/layout.xml`)**:
  - Preserved `assets/full-game/properties/layout.xml` when patching Full-Game mode at `1200x675` on Windows while restricting `MM_BUTTON` injection and individual button scaling skips to `1200x675`, so non-`1200x675` resolutions properly scale `mmarcadebutton`, `mmgauntletbutton`, and `mmoptionsbutton`.
  - Replaced hardcoded `GauntletDoors`, `GauntletButtons`, and `HelpScreen` coordinates with dynamic AOB extraction from `Zuma.exe` across Windows, Linux, Android patchers and `zumareshandler.dll`, locked `HelpScreen` `DoneBtn` height to the unscaled `DialogButton.jpg` texture height (`48` px, `y = target_h - 48`) to prevent vertical tiling, and clamped `DoneBtn` and `DontShowCheckbox` inside the viewport bounds.
- **Sub-`640x480` Smoothstep Menubar & Synchronized `InGameHUD` Layout (`src/app/zc_image_scaler.c`, `compat/common/zc_android_image_scaler.c`, `src/zumareshandler.dll.c`, `src/app/zc_asset_patcher.c`)**:
  - Restored `7` px smoothstep seam blending across trimmed top-bar compartments (`s1..s5`) for `480 <= W < 591` (eliminating right-edge `MENU` and pillar truncation below `591` px), balanced odd-width bottom Aztec border tiling, synchronized `zumareshandler.dll` `InGameHUD` widget offsets to `s1..s5`, removed `<MenubarMargins>` double-scaling in generated `layout.xml`, and clamped `MenubarMargins` `push` byte patches to `0..127`.
- **Unrestricted Resolution Bounds (`>= 480x320`, No Upper Ceiling) (`src/app/zc_config.c`, `compat/android/patcher/jni/zc_patcher_clay_app.c`, `compat/android/runner/java/com/rizkybayuu/zumadeluxe/ZumaRunnerActivity.java`)**:
  - Removed unintended `640x480` / `360` minimum floor overrides and `3840x2160` / `7680x4320` upper caps across the Windows Presets modal, Linux/Android Clay UI inline and modal inputs, and Android `.zres`/`.zdata` header parser, restoring uniform `480x320` minimum resolution with no upper limit.
- **Linux Native Runner Guest Heap Exhaustion (`compat/native_runtime/zc_win32_native.c`, `compat/native_runtime/zc_win32_native.h`)**:
  - Fixed guest memory leaks in `sh_DeleteObject`, `sh_DSBuf_Release`, and `IDirectDrawSurface::AddRef`/`Release`, and upgraded `zc_win32_native_guest_alloc`/`_free` with O(1) boundary-tag backward/forward coalescing, block splitting, and tail-cursor reclamation to prevent `std::bad_alloc` halts around `0x004D2BFD`.
- **Android Lite UCRT / API-Set CRT Import Halt (`compat/native_runtime/zc_win32_native.c`)**:
  - Added API-set and UCRT DLL normalization (`api-ms-win-crt-*`, `ucrtbase*`, `vcruntime*`, `msvcr*` -> `MSVCRT.DLL`; `api-ms-win-core-*` -> `KERNEL32.DLL`) alongside `_initterm_e` (`sh_msvcrt_initterm_e`) and standard UCRT startup, atexit, stdio, argv, and SEH stubs to resolve `Unimplemented API: API-MS-WIN-CRT-RUNTIME-L1-1-0.DLL!_initterm_e` on launch.

---

## [0.8.0.3] - 2026-11-28

### Fixed
- **Zero-Detection Windows Updater & Trailing-ZIP Asset Packaging (`src/app/zc_update.c`, `src/app/zc_resource.c`, `builder/zc_zdll_pack.c`, `res/zucompleluxe.rc`, `CMakeLists.txt`, `.gitlab-ci.yml`)**:
  - Migrated Windows HTTPS release checks and update downloads from `wininet.dll` to native COM `IWinHttpRequest` via `IDispatch` (`ole32.dll` / `oleaut32.dll`), removing all static/dynamic `wininet`/`winhttp` imports while keeping WinXP SP3 through Win11 and Wine TLS 1.2+ compatibility.
  - Moved `assets/full-game/` out of the Win32 PE `.rsrc` section into a standard zlib-compressed trailing ZIP overlay (`zc_zdll_pack append-zip` + CRC-32 verified reader in `zc_resource.c`), achieving `0` VirusTotal detections across Windows, Linux, and Android binaries.
- **Sidecar DLL Windows `VS_VERSION_INFO` Metadata (`CMakeLists.txt`, `res/sidecar_version.rc.in`, `res/zumaerrorreport.rc`)**:
  - Embedded standard Win32 `VS_VERSION_INFO` (`VFT_DLL`, `FILEVERSION 0,8,0,3`, `CompanyName`, `ProductName`, `FileDescription`, `OriginalFilename`, `LegalCopyright`) into every sidecar DLL module built for Full and Lite editions (plus `zumaerrorreport.dll` alongside its embedded RCDATA fonts) with WinXP SP3 (`5.1`) subsystem flags, eliminating false-positive `Microsoft: Trojan:Win32/Wacatac.C!ml` and `Elastic` detections on inner sidecar DLLs inside Linux AppImage and Android APK packages.
- **Windows Static Binary Build & PE Import Gate (`CMakeLists.txt`, `.gitlab-ci.yml`)**:
  - Added `-static` plus WinXP SP3 flags (`_WIN32_WINNT=0x0501`, `WINVER=0x0501`, `-march=i686 -mno-sse -mno-sse2 -mstackrealign`, `--major-os-version=5,--minor-os-version=1`) and trimmed unused non-XP link libraries on `ZuCompleluxe` and `zumadllchecker`, eliminating the `zlib1.dll was not found` launch error on MinGW CI builds.
  - Added a mandatory Python PE Import Table check in `.gitlab-ci.yml` (`build_windows`) that fails CI immediately if `ZuCompleluxe.exe` or any `bin/modules/*.dll` imports a non-system DLL.
- **Android APK Installation Block & Safe Update Flow (`compat/android/`)**:
  - Removed `<uses-permission android:name="android.permission.REQUEST_INSTALL_PACKAGES" />` and `PackageInstaller` self-install code from `compat/android/patcher/AndroidManifest.xml` and `PatcherActivity.java` (restoring the `0 REQUEST_INSTALL_PACKAGES` assertion in `build_android_pc.sh`), resolving Play Protect / MIUI `"App not installed"` installation blocks seen on `v0.8.0.2`.
  - Replaced Android `PackageInstaller` staging with verified in-app download + SHA-256 certificate pinning + extraction of the signed `.apk` into `Download/ZuCompleluxe/` (`MediaStore.Downloads` API 29+ / `MediaScannerConnection`) before opening system Downloads (`DownloadManager.ACTION_VIEW_DOWNLOADS`).
- **Bandicam `bdcap32.dll` `0xC0000096` False Crash (`src/zumaerrorreport.c`)**:
  - Removed `AddVectoredContinueHandler` (`zer_vch_handler`) so already-handled third-party capture hook exceptions (`EXCEPTION_PRIV_INSTRUCTION` / `0xC0000096` in `bdcap32.dll` when starting Bandicam recording) are never intercepted as fatal crashes, while keeping `SetUnhandledExceptionFilter` + `SetProcessUserModeExceptionPolicy` (`PROCESS_CALLBACK_FILTER_ENABLED` cleared) for genuine unhandled exceptions.
- **Skull Defeat (State 6) Overlay Fade-Out (`src/zumapriority.c`)**:
  - Hooked `Transition::DrawState6` (`FUN_00426260` -> `DrawFade`) via `hk_State6DrawFade` so high-priority (`pri 10..20`) overlays smoothly fade out (`255 -> 0` over 90 ticks) when balls reach the skull, matching State 2 level-win behavior.
- **Clipped Top-Left Version Badge in Windows Patcher (`src/app/zc_clay_ui.c`, `compat/android/patcher/jni/zc_patcher_clay_app.c`)**:
  - Wrapped `ZCHdrTitleRow`, `ZCHdrTitle`, `ZCVerBadge`, and `ZCHdrSubtitle` cleanly inside Nic Barker's Clay layout with dynamic `GetTextExtentPoint32A` badge width measurement + padding so 4-segment versions (`v0.8.0.3`) never clip to `v0.8.0.`, and added `CLAY_TEXT_WRAP_NONE` on `ZCVerBadge` across Linux/Android Clay UI.
- **Linux `libpng16` / `libjpeg` ABI Clash & `ZRH_FindPattern` Disk Fallback (`compat/native_runtime/zc_native_blitter_inject.c`, `compat/native_runtime/zc_native_webp_inject.c`)**:
  - Updated `ensure_libpng_loaded()` and `ensure_libjpeg_loaded()` to resolve symbols from the already-linked process image (`dlopen(NULL, RTLD_NOW)`) and versioned bundled SONAMEs (`libpng16.so.16`, `libjpeg.so.8` / `libjpeg.so.62`) before falling back to unversioned `.so` names, eliminating the LoadingScreen `SIGSEGV` caused by ELF symbol interposition between bundled AppImage `libpng16.so.16` and newer host `/usr/lib/libpng16.so`.
  - Enabled clean disk `Zuma.exe` fallback (`allow_disk_fallback=1`) in `hook_zrh_find_pattern()` and honored `require_unique=0` in `scan_zuma_aob_impl()`, fixing `DrawImg=00000000` / `DrawImgStretch=00000000` in `zumareshandler.dll` on Linux and Android when earlier sidecars already hooked the live RAM prologues.

---

## [0.8.0.2] - 2026-11-28

### Added
- **In-App Self-Installing Auto-Update (Android & Linux)**:
  - Android patcher (`compat/android/patcher/AndroidManifest.xml`, `PatcherUpdateManager.java`, `PatcherActivity.java`) now declares `REQUEST_INSTALL_PACKAGES` with explicit user-confirmed `PackageInstaller` sessions (without silent-install permissions), enforces HTTPS + trusted repository hosts on download and redirect hops, validates ZIP/DEX/manifest/anti-nested-APK structure plus package-name, anti-downgrade, and signing-certificate SHA-256 pinning (`verifyUpdateApkForSelfInstall`), and installs release APKs in-app.
  - Linux updater (`compat/linux/zc_linux_updater.c`, `zuma_linux_patcher.c`) now accepts `.tar.gz`/`.tgz` release archives alongside bare AppImages, enforces HTTPS + trusted hosts on manual redirects, validates USTAR TAR header checksums and full gzip EOF CRC-32 streams via `libz`, verifies full ELF64 + AppImage Type-2 (`AI\x02`) headers and symlink-safe `replace-self` staging, swaps atomically, and relaunches.
- **Android ARM64 Multi-Ball & AOT Performance (`compat/native_runtime/zc_arm64_emit.c`, `zc_aot_bundle.h`, `zc_native_blitter_inject.c`, `zc_native_webp_inject.c`)**:
  - Added native ARM64 x87 FPU (`0xD8..0xDF`, `WAIT`, `SAHF`) translation inside the AOT compiler plus register-hoisted trampoline dispatch, hook-safe direct tail-call block chaining (`BR X3`), and intra-block dead-flag elimination (`ZC_AOT_BUNDLE_VERSION = 5`).
  - Added 4-pixel ARM64 NEON bilinear opaque, black-shadow, and general alpha/additive rotated-sprite blitters (`rot_blend_4x_opaque_neon`, `rot_blend_4x_shadow_neon`, `rot_blend_4x_general_neon`), 4-pixel pal8 transparent skips, 16-pixel NEON `AddBlt` / overlay blending (`neon_blend_row32`), and 16-pixel NEON animated WebP canvas compositing (`composite_src_over_bgra`).

### Fixed
- **Android / Sidecar Native Hook Resilience (`v0.8.0.1 -> v0.8.0.2`)**: Exported explicit symbols (`ZBL_BlendRectToSurfacePixels`, `ZWP_DecodeFrameOntoWork`, `ZT_UploadPlayerToSurface`, `ZT_HookAddrs`, `ZT_FindUniquePattern`, `ZRH_DrawGauntletThumbnail`, `ZRH_GauntletDimsAddrs`, `ZRH_FindPattern`) from `zumablends.dll`, `zumawebpplayer.dll`, `zumatransition.dll`, and `zumareshandler.dll`, and updated `zc_native_blitter_inject.c` / `zc_native_webp_inject.c` to resolve hooks via PE export lookup before prologue signature fallback so compiler upgrades never drop ARM64/NEON acceleration back to x86 loops.
- **Android Automatic Soft Keyboard Popup**: Replaced manual `"KB"` toggle button and hover-only `IDC_IBEAM` heuristic with direct `EditWidget` focus monitoring (`WidgetManager::mFocusWidget` against dynamically resolved `EditWidget` vtable + `CURSOR_TEXT` fallback), automatically opening the Android soft keyboard when typing dialogs (`RENAME USER`, `NEW USER`, high score entry) receive focus and hiding it on blur or gameplay entry.

### Changed
- **Windows Auto-Update Hardening (`src/app/zc_update.c`)**: Enforced HTTPS + trusted host validation on release downloads/redirects alongside full PE32/PE32+ header verification (`e_lfanew`, `PE\0\0`, machine, non-DLL executable flags, optional header magic) prior to atomic NTFS swap.
- **Linux AppImage Packaging**: Switched AppImage SquashFS compression in `compat/linux/build_linux.sh` from `gzip` to `zstd` (`-Xcompression-level 19 -b 1M`) so Full release archives stay comfortably under the 125 MiB mirror upload cap.

---

## [0.8.0.1] - 2026-11-28

### Added
- **Android On-Screen Soft Keyboard (IME) Support (`compat/android/runner/`, `compat/native_runtime/zc_win32_native.{h,c}`, `zc_native_runner.{h,c}`)**:
  - Added `GameSurfaceView` with `BaseInputConnection` (`commitText`, `deleteSurroundingText`, `sendKeyEvent`, `performEditorAction`) wired to native `WM_CHAR` / virtual-key events (`zc_win32_native_push_char`, `nativeCharEvent`) for profile creation, user rename, and high-score text entry.
  - Added automatic IME popup on `IDC_IBEAM` caret cursor outside gameplay, a non-gameplay floating `KB` toggle pill button, and Back-button keyboard dismissal before opening pause/exit dialogs.
- **Android On-Demand Background AOT Bundle Preparation (`compat/android/runner/`, `compat/android/patcher/`)**:
  - Added silent background AOT bundle verification/preparation (`nativeEnsureAotBundleSilent`) prior to runner launch so pre-existing or re-launched installs avoid interpreter-only fallbacks.
- **Android W^X Sidecar DLL AOT Caching (`compat/native_runtime/zc_aot_loader.{h,c}`, `zc_native_runner.c`, `compat/android/build_android_pc.sh`)**:
  - Enabled AOT ELF64 compilation & caching (`dll_<abi>_<sha16>.zcaot`) for loaded sidecar DLLs in `on_dll_loaded_pre_init` with isolated emitters (`zc_arm64_emit.c`, `zc_x86_64_emit.c`, `zc_aot_compiler.c`), eliminating interpreter overhead inside per-frame sidecar hooks.

### Changed
- **PC & Cross-Platform Per-Ball Rendering & Curve Hot-Path Performance (`src/zuma_rotator.h`, `src/zumacolorblind.c`, `src/zumapriority.c`, `src/zumapathattr.dll.c`, `src/zumaoverlay.c`)**:
  - Eliminated per-ball `IsBadReadPtr` / `IsBadCodePtr` SEH probes across `zumacolorblind.dll`, `zumapriority.dll`, and `zuma_rotator.h` (`zumaextraoption.dll`) via pointer validation caching and per-frame `Is3DAccelerated` refresh.
  - Replaced per-scanline `floor()` calls in `zr_blt_rotated_scaled_raw` with 16.16 fixed-point row stepping, skipped redundant `Lock`/`Unlock` virtual calls when surfaces are already locked, and added transparent-quad early-skip plus zero-dest-read opaque-interior SSE2 and scalar SWAR fast paths in `zuma_rotator.h`.
  - Added O(1) most-recently-used curve slot caching in `zumapathattr.dll` (`RecordBallArcDist`) and instant zero-parent-overlay early exit in `zumaoverlay.dll`.
- **Android & Linux Native Blitter Performance (`compat/native_runtime/zc_native_blitter_inject.c`)**:
  - Added an ARM64 NEON 8-pixel interior fast path with transparent early-skip for `angle == 0` subpixel blits (`Ball::DrawShadow` / `Ball::DrawPowerup`), hoisted an untinted opaque-interior SWAR fast path in `blt_rotated_scaled_exec`, and replaced `/ 255` integer divisions with shift-add approximations in `NormalBlt` and `MemoryImage::Blt`.
- **Android Exit Toast Localization (`compat/android/runner/java/com/rizkybayuu/zumadeluxe/ZumaRunnerActivity.java`)**:
  - Updated the double-Back exit prompt text to English (`"Press Back again to exit"`).

### Fixed
- **`MemoryImage::SlowStretchBlt` 32-Bit Vertical Clamp & VEH Guard (`src/zumareshandler.dll.c`)**:
  - Rebuilt and synchronized the `[ebp-0x20]` stride-slot redirect across both Full and Lite `zumareshandler.dll` sidecars and added a `ZRES_VehHandler` row-clamp fallback guard (`0x0044AEF5` / `0x0044B848` loops), resolving level-transition floating-banner Access Violations (`LEVEL 1-2` / `LEVEL 1-3` / `SUNGOD 1`).
- **Windows Crash Capture Reliability (`src/zumaerrorreport.c`)**:
  - Registered a dynamic `AddVectoredContinueHandler` fallback alongside `SetUnhandledExceptionFilter` with immediate `crash.txt` flushing so unhandled crashes inside Windows 10/11 WOW64 callbacks always generate `crash.txt` and display the Clay crash dialog instead of the native OS error popup.
- **Unsupported / DRM-Wrapped `Zuma.exe` OEP Diagnostic (`src/app/zc_site_resolver.c`)**:
  - Clarified the OEP signature failure diagnostic to explicitly indicate DRM-wrapped or unsupported executables and guide users to unwrapped GameHouse/RealArcade `1.0.0.1` builds.
- **GameHouse / MSVC 2005+ Retail Executable Compatibility (`compat/native_runtime/zc_win32_native.{h,c}`)**:
  - Implemented 30+ missing MSVC CRT Win32 APIs (`EncodePointer`/`DecodePointer`, `Fls*`, `InitializeSListHead`, `Interlocked*`, `Heap*Information`, `GetModuleHandleExA/W`, `GetCommandLineW`, `GetStartupInfoW`, `GetVersionExW`, `GetTickCount64`, Console/ActCtx/FilePointerEx/VerifyVersionInfo) and returned `NULL` (`ERROR_PROC_NOT_FOUND`) on unregistered virtual DLL `GetProcAddress` probes so MSVC 2005+ `Zuma.exe` builds boot cleanly on Linux and Android.
- **Unblocked Stuck `"Opening Browser"` Modal Dialog (`compat/native_runtime/zc_win32_native.c`)**:
  - Enqueued `WM_ACTIVATEAPP(0)` -> `WM_ACTIVATEAPP(1)` lifecycle notifications inside `ShellExecuteA`/`ShellExecuteW` so external browser launches return control cleanly to the game window.
- **DirectDraw Surface Colorfill Flag (`compat/native_runtime/zc_win32_native.c`)**:
  - Fixed `DDBLT_COLORFILL` bitmask (`0x04000000` -> `0x00000400`) in native DirectDraw surface `Blt`.
- **Linux CI Signing Resilience (`compat/linux/sign_linux_artifacts.sh`)**:
  - Added a secret-key availability guard (`gpg --list-secret-keys`) before attempting detached GPG signing on CI runner hosts.

---

## [0.8] - 2026-11-27

### Added
- **Cross-Platform Native Compatibility Core, Patch-Time AOT Translator & Dynamic Guest Resolver (`compat/ARCHITECTURE.md`, `compat/native_runtime/`, `compat/common/`)**:
  - Introduced a native compatibility runtime enabling retail 32-bit x86 *Zuma Deluxe* (`Zuma.exe`) and all 18 sidecar DLLs (`14` core+expansion DLLs in Lite) to execute natively on **Android 8.0+** (`arm64-v8a` + `x86_64`, API 26+) and **Linux `x86_64`** with zero Wine, Box64, or precompiled retail binary blobs.
  - Added a **Patch-Time Ahead-of-Time (AOT) Binary Translator** (`zc_elf_emit.{h,c}`, `zc_aot_compiler.{h,c}`, `zc_arm64_emit.{h,c}`, `zc_x86_64_emit.{h,c}`, `zc_aot_loader.{h,c}`, `zc_aot_bundle.h`) that compiles patched `Zuma.exe` into a W^X-compliant ELF64 shared library (`libzuma_aot.so`, `0` runtime JIT / `0` RWX), backed by an x86-32/x87/SSE2 interpreter fallback with dirty-page invalidation (`zc_native_runner.{h,c}`, `zc_native_cpu.{h,c}`, `zc_pe_loader_native.{h,c}`, `zc_x86_patch_exec.{h,c}`).
  - Added a **Dynamic Unique-Attribute Guest Symbol Resolver** (`zc_guest_resolver.{h,c}`) resolving game pointers, VTables (`DDImage`, `MemoryImage`, `ImageLib::Image`), PE imports, and `.zdata` `ZEP_EngineConfig` offsets at runtime without hardcoded virtual addresses.
  - Added shared Win32/MSVCRT/DirectDraw/DirectSound/BASS/GDI/Shell emulation (`zc_win32_native.{h,c}`), hardware rendering (OpenGL ES 2.0 on Android / SDL2 on Linux), OpenMPT tracker & SFX mixing, native `libwebp`/`libjpeg`/`libpng16` decoding (`zc_native_webp_inject.{h,c}`), NEON/scalar Affinity blend acceleration (`zc_native_blitter_inject.{h,c}`), case-insensitive VFS (`zc_vfs.{h,c}`), and native URL dispatch (`ShellExecuteA`/`W`).
- **Native Linux `x86_64` Port — Desktop Patcher GUI, CLI, SDL2 Runner & Auto-Root (`compat/linux/`, `docs/LINUX_COMPAT_BLUEPRINT_AND_HANDOFF.md`)**:
  - Added **`ZuCompleluxe.AppImage`** and **`ZuCompleluxe-lite.AppImage`** desktop bundles alongside **`ZuCompleluxe-v0.8-linux-x86_64.tar.gz`** and **`ZuCompleluxe-lite-v0.8-linux-x86_64.tar.gz`** release archives (`build_linux.sh`, `CMakeLists.txt`).
  - Added **`zucompleluxe-gui`** (`zuma_linux_gui.c`, FreeType2 `zc_font_atlas_ft.{h,c}`): resizable SDL2 + OpenGL ES 2.0 `nicbarker/clay` Patcher UI with Full-Game / Patch-Only modes, Official/Legacy sphere selector, resolution & sidecar toggles, Light/Dark/System themes, adaptive inline-below submenu reflow on narrow/portrait layouts, `DIAGNOSTIC CONSOLE` 2D vertical + horizontal scroll/drag panning, Presets, GitHub/GitLab token auth & auto-updater (`zc_linux_updater.{h,c}`), standalone `<App Name>.AppImage` export, XDG `.desktop` installer, and **`zucompleluxe-patcher`** CLI (`info`, `patch`, `aot`, `restore`, `kill-game`, `replace-self`).
  - Added **`zucompleluxe-runner`** (`zuma_linux_runner.c`, `zc_audio_sdl2.c`) with the **Pre-Launch Module & Dependency Checker** (`zuma_linux_checker_ui.{h,c}`, `--skip-checker`), aspect-ratio letterboxed SDL2 hardware display, in-game **Options -> Fullscreen** and `F11` / `Alt+Enter` fullscreen switching, custom 32-bit ARGB cursors, 8-slot `.mo3` + 256-voice audio, and headless `--headless-frames N --dump-ppm` testing.
  - Added **On-Demand Linux Auto-Root (`pkexec` / `kdesu`)** across `zuma_linux_gui.c`, `zuma_linux_runner.c`, `zc_linux_updater.c`, and CLI actions for protected or root-owned folders and AppImage self-updates.
- **Native Android Port (`arm64-v8a` + `x86_64`) — Unified Single-APK Patcher + Runner & Dual-Input Runtime (`compat/android/`, `compat/common/`, `docs/ANDROID_COMPAT_BLUEPRINT_AND_HANDOFF.md`)**:
  - Added **`ZuCompleluxe.apk`** and **`ZuCompleluxe-lite.apk`** **Unified Single-APK** Multi-ABI builds (`arm64-v8a` + `x86_64` combining Patcher + integrated Runner in one APK with `0` nested APKs and `0 REQUEST_INSTALL_PACKAGES`) alongside **`ZuCompleluxe-v0.8-android.zip`** and **`ZuCompleluxe-lite-v0.8-android.zip`** release archives (`build_android_pc.sh` using NDK r27c & SDK build-tools 35.0.1, 16 KB page-aligned, v2/v3 signed).
  - Added `nicbarker/clay` OpenGL ES 2.0 Patcher UI (`zc_clay_gles.{h,c}`, `zc_patcher_clay_app.{h,c}`, `zuma_patcher_jni.c`, `PatcherActivity.java`, `PatcherUpdateManager.java`) with Full-Game (`1200x675`) & Patch-Only modes, adaptive inline-below submenu reflow on narrow/portrait displays, `DIAGNOSTIC CONSOLE` 2D vertical + horizontal touch-drag scrolling, pure-C on-device PE patching/UPX unpacking/scaling (`zc_android_pe_patcher.{h,c}`, `zc_android_image_scaler.{h,c}`), and non-destructive `bak/` backup & restore.
  - Added the integrated Runner host (`ZumaRunnerActivity.java`, `ZumaNativeBridge.java`, `zuma_runner_jni.c`) featuring a Portrait/Landscape Pre-Launch Checker (8-field PE `RT_VERSION`/`launch.ini`/`partner.xml` parity), storage permission & folder picker, 60Hz/120Hz display sync, NEON framebuffer copy, 3-button gameplay pause (**Back**, **Home**, **Recents**), and simultaneous **touchscreen** + **hardware OTG mouse** input.
- **Windows Patcher Resizable `nicbarker/clay` UI, Game Folder Path Modal & Diagnostic Console Actions (`src/app/zc_main.c`, `src/app/zc_clay_ui.{h,c}`, `src/app/zc_config.{h,c}`)**:
  - Enabled free window resizing (`ZuCompleluxe.exe` / `ZuCompleluxe-lite.exe`) down to `640x560` client size with automatic single-column (`< 1040px`) / two-column (`>= 1040px`) card reflow, plus `--screenshot-width` / `--screenshot-height` flags and **`Copy`** / **`Clear`** actions in the `DIAGNOSTIC CONSOLE` header.
  - Added a clickable **`Game Folder:`** path field opening a themed **`Game Folder Path`** modal dialog (`zc_show_dir_path_dialog`, `Apply` | `Clear` | `Cancel`, `Enter`/`Esc`/`Ctrl+A`, whitespace & quote trimming) matching the Linux (`zuma_linux_gui.c` / `zc_patcher_clay_app.c`) and Android (`PatcherActivity.java` `AlertDialog` with `Apply` | `Clear` | `Cancel`) folder-path editor.
- **Smooth Level-Transition Overlay (`pri >= 10`) Blending & Global Alpha Support (`src/zumapriority.c`, `src/zumablends.c`, `compat/native_runtime/zc_native_blitter_inject.c`)**:
  - Added `0.90s` smoothstep fade-out in Transition State 2 (`FUN_00426460`) and `1.50s` smoothstep fade-in across frames `85..235` for `mNextHoleMgr` `pri = 10..20` overlays in Transition State 5 (`FUN_004271e0`, right after `Transition::DrawGun`), keeping the frog beneath `pri >= 10` overlays through earthquake jumps with `s_state5_revealed_hm` handoff into State 1 Intro (`0.75s` fallback for direct starts) while keeping ball/path sparkles at `100%` opacity.
  - Updated `zumablends.dll` (32-bit/16-bit SSE2 & scalar paths across all 33 Affinity blend modes plus State-5 `mNextLevelDesc` blend lookup) and native `hook_zumablends_blend_rect` to honor `Graphics` colorize alpha across all platforms.
- **Reconstructed Group C-5 Level `serpents` (*Celestial Serpent*) & `perm_thumbnails` Expansion (`assets/full-game/levels/serpents/`, `assets/full-game/levels/perm_thumbnails/serpents.jpg`, `assets/full-game/levels/levels.xml`)**:
  - Added **`serpents`** (*Celestial Serpent*, `gx="627" gy="341"`, `skullrot="0"`, dual curves `serpents-1.dat` and `serpents-2.dat`, `_tunnel1.jpg`, `_tunnel2.jpg`, `sprite1..3.png`, and animated `overlay.webp` / Lite static frame-0 `overlay.png`) to the bundled Full-Game assets (`-c` suffixes stripped to match reconstructed naming conventions).
  - Added pre-rendered `320x240` full-composite JPEG thumbnail `perm_thumbnails/serpents.jpg` (expanding bundled thumbnails from 19 to 20).
  - Registered `<Graphics id="serpents">` and `<Level graphics="serpents" progression="zupath2-medium" />` in `levels.xml`, unlocking Adventure Stage Slots `3-5`, `6-5`, `9-5`, and `12-5` (`lvl35`, `lvl65`, `lvl95`, `lvl125`).
- **macOS & iOS Port Scaffolding (`compat/macos/`, `compat/ios/`)**:
  - Added initial target documentation and layout scaffolding for future native macOS and iOS ports sharing the `compat/` core.
- **Cross-Platform `zumaerrorreport.dll` & Hybrid Checker + Diagnostic Console Error Reporter (`src/zumaerrorreport.{h,def,c}`, `res/zumaerrorreport.rc`, `compat/linux/zuma_linux_error_ui.{h,c}`, `compat/linux/zc_font_atlas_ft.{h,c}`, `compat/android/runner/.../ZumaRunnerActivity.java`)**:
  - Added **`zumaerrorreport.dll`** (Module #18 Full / #14 Lite, `CompMask` index `140`, `ZC_COMP_COUNT = 141`, `IDR_DLL_ERRORREPORT = 2018`, exports `ZER_IsActive` & `ZER_ShowReportA`) across Windows, Linux, and Android to replace legacy PopCap Win32 SEH / `MessageBoxA` crash dialogs.
  - Built an adaptive Light/Dark **nicbarker/clay** dialog anchored to `zumadllchecker.dll`'s outer chrome (GroupBoxes, Checker buttons, balanced per-line `Crash & Fault Summary`) with an embedded 1:1 **DIAGNOSTIC CONSOLE** log viewport (`JetBrains Mono` 12px, syntax-colored lines, 6px vertical right & horizontal bottom scrollbars with 2D scroll/drag panning), freely resizable windows with dynamic Clay reflow across both Checker (`>= 540x420`, narrow `< 580px` info-column stacking, 6px vertical scrollbar) and Error Reporter (`>= 520x420`) dialogs on Windows & Linux, automatic `<game_dir>/crash.txt` export, and **Copy Report**, **Report on GitHub**, **Report on GitLab**, and **Close** buttons.
- **Cross-Platform Digital Signing, Verification & OS Trust Infrastructure (`SECURITY.md`, `docs/SIGNING_AND_TRUST.md`, `.gitlab-ci.yml`, `compat/linux/sign_linux_artifacts.sh`)**:
  - Added automated GitLab CI **SignPath Foundation** HSM Authenticode signing configuration for Windows (`ZuCompleluxe.exe`), `SHA256SUMS.txt` + detached **GPG2** (`.asc`) + keyless **Sigstore `cosign`** (`.sigstore.json`) verification for Linux (`ZuCompleluxe.AppImage`), and **APK Signature Scheme v2 + v3** signing (`v1` JAR disabled, Signer DN `CN=Rizky Bayuu, OU=ZuCompleluxe, O=ZuCompleluxe, C=ID`, SHA-256 `2B:00:87:AF:6A:84:59:F2:CE:94:DB:34:8B:87:3E:05:BA:10:B5:E6:AE:AD:B2:CB:5F:A9:57:D3:61:85:41:73`) with hardened Unified Single-APK manifest flags (`usesCleartextTraffic="false"`, `allowBackup="false"`, `ZumaRunnerActivity exported="false"`, `0` nested APKs, `0 REQUEST_INSTALL_PACKAGES`).

### Changed
- **Unified Portable `properties/zucomplexconf.ini` & Zero-Registry Windows Persistence (`src/zuma_conf_path.h`, `src/zuma_portable_reg.h`, `src/zumadllchecker.dll.c`, `src/zumareshandler.dll.c`, `src/app/zc_config.c`, `compat/native_runtime/zc_win32_native.c`, `compat/linux/`, `compat/android/`)**:
  - Unified Patcher (`[Preferences]`, `[Safeguards]`, `[Zuma]`, `[PatchOnly]`, `[Presets]`), DLL Checker (`[Sidecars]` + `CompMask`), Extra Options (`[ExtraOptions]`), and PopCap game options (`[GameOptions]`, `[GameOptions:Test3D]` for `ScreenMode`, `CustomCursors`, `MusicVolume`, `SfxVolume`, `CurUser`, etc.) into **`properties/zucomplexconf.ini`** shared across Windows, Linux, and Android, with automatic migration from legacy `properties/zucomplexconf.inf` and `zuma_android_reg.ini`.
  - Installed early `ADVAPI32.dll` IAT Registry hooks via shared `src/zuma_portable_reg.h` in `zumadllchecker.dll` / `zumareshandler.dll` before `SexyAppBase::Init()` so `ScreenMode`, `CustomCursors`, and all `PopCap\Zuma` keys persist cleanly in `properties/zucomplexconf.ini` without touching the host Windows Registry.
- **Cross-Platform Framework Scope (`README.md`, `CHANGELOG.md`)**:
  - Expanded **ZuCompleluxe** from Windows-only (`x86`) to a cross-platform framework targeting **Windows (`x86`)**, **Linux (`x86_64`)**, and **Android (`arm64-v8a` + `x86_64`)** across Full and Lite editions.
- **Lite Edition Expansion to 14 Active Sidecars (`compat/common/zc_edition_caps.h`, `src/app/zc_site_resolver.c`, `src/app/zc_pe_stages.c`, `src/app/zc_clay_ui.c`, `src/zumadllchecker.dll.c`)**:
  - Unlocked **`zumaextracolor.dll`** (12 ball colors, Official/Legacy 6 extra spheres selector, `baDotz_extra.gif`, and 30 extra powerups) and **`zumaextrapath.dll`** (multi-path curve engine up to 10 curves) in **ZuCompleluxe Lite** across Windows, Linux, and Android (`11 -> 14` active DLLs in Lite alongside new **`zumaerrorreport.dll`**, vs. `18` in Full), keeping the 4 WebP-family modules (`zumawebploader.dll`, `zumawebpplayer.dll`, `zumaoverlay.dll`, `zumatransition.dll`) and Full-Game WebP media exclusive to **ZuCompleluxe Full**.
- **Cross-Platform `Developer: Rizky Bayuu` GitHub & GitLab Vector Icons (`compat/common/zc_brand_icons.h`, `src/zumadllchecker.dll.c`, `src/app/zc_update.c`, `compat/linux/`, `compat/android/`)**:
  - Replaced plain developer link text with `Rizky Bayuu` paired with clickable **GitHub** and **GitLab** vector icons across Windows GDI (`4x4 SSAA`), Linux SDL2/Clay & Checker dialogs, and Android Patcher & Runner UIs.
- **Full-Game UI Bundled Assets Wording & Token-Only GitHub/GitLab Auth (`src/app/zc_clay_ui.c`, `src/app/zc_update.c`, `compat/android/patcher/jni/zc_patcher_clay_app.c`, `compat/linux/zc_linux_updater.c`, `compat/android/patcher/java/.../PatcherActivity.java`)**:
  - Updated Full-Game mode banner and lock status strings across Windows, Linux, and Android from outdated `(1-1 to 2-3)` level-range wording to **`bundled Compleluxe assets`** / **`bundled assets`**.
  - Standardized GitHub and GitLab authentication modals across all three platforms to a direct Personal Access Token flow (`Verify & Connect` + `Open Token Page` + `Paste`) without an unconfigured browser OAuth step.
- **Extended Developer Credits Update (`src/zumacplxcredit.dll.c`, `docs/credits_system.md`, `README.md`, `LICENSE.md`)**:
  - Expanded the rolling credits table to `69` entries (`0..68`), adding `Music Composer` and `Sound Designer` roles for `RizyDr "OrbSlingers/MUZ"` (Mr Update Zuma) and removing `Nash` from `Special Thanks To`.

### Fixed
- **WinXP SP3 SSE2 Stack-Alignment Crash (`0xc0000005` in `zumawebpplayer.dll`) (`CMakeLists.txt`, `build_app_full.bat`, `build_app_lite.bat`, `src/zumawebp_player.c`, `src/zumablends.c`, `src/zuma_rotator.h`)**:
  - Added `-mstackrealign` across all 32-bit x86 sidecar DLL build targets alongside `__attribute__((force_align_arg_pointer))` (`ZC_ALIGN_STACK`) on `wp_worker_proc`, `blend_over_rect_sse2`, `zumablends.c` SSE2 kernels, and `zuma_rotator.h` SSE2 scanlines, eliminating `movaps` stack-spill faults on 4-byte-aligned `CreateThread` / MSVC 2003 stacks on Windows XP SP3.
- **`tunnellevel.dat` Tunnel Path Attribute Fix (`assets/full-game/levels/tunnellevel/tunnellevel.dat`)**:
  - Updated `tunnellevel.dat` from `tunnellevelc.dat` to restore a missing `tunnel=true` point attribute along the level path in *Citadel of Quetzalcoatl*.
- **Treasure Coin Shot/Collection Stretch Crash (`src/zumareshandler.dll.c`)**:
  - Fixed heap buffer over-reads (`0xc0000005` Access Violation at `0x0044B86C` and `0x0044AEF5`) in `MemoryImage::SlowStretchBlt` (`FUN_0044a750`) when `Board::DrawTreasure` (`0x004041A0`) or stretched overlays sample multi-frame images such as `IMAGE_COIN` (`coin.gif`, `36x1080`) on frames `1..29`: replaced PopCap's flawed `(srcRect.y + srcRect.h) - 1.0` float check with `[ebp-0x4]` integer row-bounds clamps across both 8-bit (`0x0044B81A`, `pSlowStretch8`) and 32-bit (`0x0044AEC1`, `pSlowStretch32`) vertical stretch loops, and relocated the 32-bit loop's colliding `stride_bytes` scratch store/reload (`0x0044AE47` / `0x0044AF69`) from `[ebp-0x4]` to dead stack slot `[ebp-0x20]` on Windows XP SP3 and newer.
- **Earthquake `<BackgroundAlpha>` Off-Screen Slide Unclamp (`src/zumareshandler.dll.c`)**:
  - Fixed non-edge `<BackgroundAlpha>` layers getting stuck at screen borders when `vx > 0` or `vy > 0` during earthquake transitions (`frame > 100`) via `EarthquakeSlideUnclampCave` in `HoleMgr::UpdateEarthquake` (`FUN_00405b30 @ 0x00405BE5`).

### Removed
- **Deprecated Legacy Python/Batch Patcher Removal (`build_full.bat`, `build_lite.bat`, `pyproject.toml`, legacy `builder/*`)**:
  - Permanently removed the previously deprecated Python/batch CLI patcher scripts and packaging files; all Windows, Linux, and Android builds now standardize on pure-C native toolchains (`build_app_full.bat`, `build_app_lite.bat`, `compat/linux/build_linux.sh`, `compat/android/build_android_pc.sh`) alongside `builder/zc_zdll_pack.c`, `builder/zc_fullgame_gen.c`, and `builder/libwebp/`.

---

## [0.7.4] - 2026-11-25

### Added
- **Three New Reconstructed Group C Levels (`assets/full-game/levels/{coaster,squaresville,tunnellevel}`, `assets/full-game/levels/levels.xml`, `builder/bundle_levels.py`, `docs/`)**:
  - Added **`coaster`** (*Cascade of Tlaloc*, `gx="575" gy="312"`, with `_tunnel1.jpg`, `_tunnel2.jpg`, and animated `overlay.webp`), **`squaresville`** (*Crypt of Mixtec*, `gx="606" gy="385"`, with animated `overlay.webp`), and **`tunnellevel`** (*Citadel of Quetzalcoatl*, `gx="494" gy="334"`, with animated `overlay.webp`) to the bundled Full-Game assets (`-c` suffixes stripped to match reconstructed naming conventions).
  - Generated `320x240` full-composite JPEG thumbnails (`coaster.jpg`, `squaresville.jpg`, `tunnellevel.jpg`) in `assets/full-game/levels/perm_thumbnails/` (expanding bundled thumbnails from 16 to 19).
  - Registered the new `<Graphics>` and `<Level progression="zupath1-medium" />` entries in `assets/full-game/levels/levels.xml`, expanded Adventure `<StageProgression>` Slots `3-2..3-4`, `6-2..6-4`, `9-2..9-4`, and `12-2..12-4` (`lvl31..34`, `lvl61..64`, `lvl91..94`, `lvl121..124`), and updated `builder/bundle_levels.py`, `README.md`, `docs/cached_thumbnail_and_skull_rotation.md`, and `docs/level_progression_roadmap.md`.
- **On-Demand UAC Administrator Elevation & Protected-Folder Permission Handling (`res/app.manifest`, `res/app_lite.manifest`, `src/app/zc_pe_patcher.{h,c}`, `src/app/zc_clay_ui.c`, `src/app/zc_main.c`)**:
  - Added `<trustInfo>` (`requestedExecutionLevel level="asInvoker"`) to application manifests so `ZuCompleluxe.exe` launches normally without triggering UAC at startup while disabling silent Windows UAC VirtualStore redirection on protected paths such as `C:\Program Files` and `C:\Program Files (x86)`.
  - Added `zc_is_process_elevated()`, `zc_is_protected_system_path()`, and `zc_check_dir_writable()` to verify write access to any target game folder and executable prior to patching or restoring, with clear Win32 error codes and Administrator guidance on permission errors.
  - Added on-demand UAC elevation in the GUI (`zc_run_elevated_worker()`, `zc_tail_log_file()`, `ShellExecuteExA("runas")`) paired with CLI helper flags (`--log-file`, `--comp-mask`, `--exe`): when running as a standard user against any write-protected directory, clicking **Patch** or **Restore** prints an `[ADMIN]` status message in the Diagnostic Console, prompts Windows UAC without closing the window, streams elevated progress live into the Diagnostic Console if approved, or logs a clear `Administrator privileges were not granted (UAC cancelled)` failure if declined.
  - Upgraded **Launch Game** (`zc_ui_trigger_launch()`) to report exact executable names and Win32 error codes on failure, automatically prompting UAC elevation when launching from protected folders or when `ERROR_ELEVATION_REQUIRED` (`740`) / `ERROR_ACCESS_DENIED` (`5`) occurs, and logging an explicit denial error if cancelled.
- **Adaptive 3-D Visual Acceleration Engine (`src/zuma_rotator.h`, `src/zumaextraoption.{h,c,def}`, `src/zumacolorblind.c`)**:
  - Upgraded PopCap's legacy `"3-D Hardware Acceleration"` option (checkbox `ID 4`) to **`"3-D Visual Acceleration"`** backed by `[ExtraOptions] Visual3D=1` (default ON) in `properties/zucomplexconf.inf` (`ZEO_IsVisual3DEnabled()` export for sibling sidecars including `zumacolorblind.dll`).
  - Installed caller-scoped hooks on `SexyAppBase::Is3DAccelerated` and `Gun::DrawScaled` so rolling 50-frame track/bullet balls, ball/coin drop shadows, bomb sub-pixel coords, powerup glow/rotation, exploding balls, skull rotation, floating text linear filtering, spinning menu sunbursts, rotated colorblind frog/ball symbols, and shadow+rotated+scaled stage-intro/outro frog zoom all work seamlessly with zero `mD3DInterface` NULL dereferences while keeping Direct3D 7 (`mIs3D = 0`) bypassed across modern and legacy hardware.

### Changed
- **Progressive Ace Time (`partime`) Rebalance (`assets/full-game/levels/levels.xml`)**:
  - Increased Adventure/Gauntlet Ace Time targets (`partime`) across all 77 `<Settings id="lvl11">..<Settings id="lvl131">` definitions using a progressive temple scale rounded to 5-second increments (+25% in Temple 1, +30% in Temple 2, +40% in Temple 3, and +50% in Temple 4 and Stage 13) to account for 1200x675 reconstructed curve lengths and expanded multi-color stages.
- **Zero-Stall 128-bit SSE2 Software Rendering & Legacy D3D7/WDDM Bottleneck Elimination (`src/zuma_rotator.h`, `src/zumaextraoption.c`)**:
  - **Eliminated WDDM D3D7 Surface-Lock & Readback Stalls**: Permanently keeps DirectDraw in fast 32-bit/16-bit system RAM canvas (`DDInterface::Init` and `SexyAppBase::Set3DAccelerated` enforce `mIs3D = 0`), removing Direct3D7-over-D3D9 WDDM PCIe lock stalls while ensuring `zumablends.dll` executes on its fast 128-bit SSE2 path instead of slow GPU readbacks.
  - **CPUID-Dispatched 128-bit SSE2 2x2 Bilinear Blitter + Pre-SSE2 Fallback**: Replaced PopCap's slow scalar/RTTI `DDImage::BltRotated` and `MemoryImage::BltRotated` (which called per-blit `__RTDynamicCast` and rejected tinted/`DRAWMODE_ADDITIVE` calls) with runtime `__get_cpuid` + `IsProcessorFeaturePresent(10)` dispatched `__attribute__((target("sse2")))` parallel SIMD loops (`zr_scanline_interior_sse2_32` / `zr_scanline_interior_sse2_16`) alongside an exact 16:16 fixed-point scalar fallback (`zr_scanline_interior_scalar`) for pre-SSE2 CPUs.
  - **Branchless Interior Scanlines, Early-Skip & Zero-Expansion Paletted Reads**: `zr_clip_fp_axis()` separates outer 1px edge border pixels from branchless zero-bounds-check interior spans (`0..rect_w-1`), skips fully transparent bilinear corners (`a_sum <= 0`) before touching destination memory, performs zero-read opaque writes (`a_out >= 255`), and reads 8-bit palettized sprites (`mColorTable`/`mColorIndices`) natively without expanding temporary 32-bit `GetBits()` copies.
  - **Instantaneous Flicker-Free Live Toggling & No `Test3D` Startup Delay**: Toggling **`"3-D Visual Acceleration"`** applies immediately in `hk_FinishOptionsDialog` without tearing down DirectDraw surfaces or triggering legacy `D3DTester::Test3D` VRAM (>4 GB overflow), single-pixel blend (`0x7F007F`), or `HKLM` Registry checks.
- **GPLv3 Relicensing with Non-Commercial Runtime Interoperability Exception (`LICENSE.md`, `README.md`, `src/zumadllchecker.dll.c`, `src/app/zc_update.c`, `res/zucompleluxe{,_lite}.rc`)**:
  - Relicensed all 100% original *ZuCompleluxe* C99 sources, PE builders, modular runtime sidecars, GUI patcher code, and technical documentation from MIT License to **GNU General Public License Version 3, 29 June 2007 (GPLv3)** with an **Additional Permission under GPLv3 Section 7 for Non-Commercial Runtime Interoperability** (permitting personal, non-commercial dynamic interoperation with a legally owned retail *Zuma Deluxe* `Zuma.exe` host, automatically revoked upon commercial, paid DLC, or closed-source bundling) plus a comprehensive **Third-Party Trademark & Original Game Asset Disclaimer**.
  - Updated active UI, version resource, and README license notices (`zumadllchecker.dll` diagnostic dialog, `ZuCompleluxe.exe` About dialog & `LegalCopyright` PE resource, top badge, and README License & Legal Disclaimer section) from `MIT License` to `GPLv3 License`.
- **Colorblind Naming Standardization & Seamless Migration (`src/zumacolorblind.{c,h,def}`, `src/zumaextraoption.{c,h}`, `src/zumadllchecker.dll.c`, `src/app/zc_{clay_ui,config,pe_patcher,pe_stages,resource}.{h,c}`, build/docs)**:
  - Renamed the colorblind sidecar module and all public/internal identifiers from `Blindcolor` / `zumablindcolor.dll` / `ZBC_*` to `Colorblind` / `zumacolorblind.dll` / `ZCB_*` (`ZCB_IsActive`, `ZCB_SetEnabled`, `ZCB_IsEnabled`, `IDR_DLL_COLORBLIND`, log tag `[Colorblind]`).
  - Renamed the in-game `OptionsDialog` checkbox label from `"Blindcolor Mode"` to **`"Colorblind Mode"`** and its `[ExtraOptions]` config key from `BlindcolorMode` to `ColorblindMode` (and `[Sidecars]` key from `zumablindcolor.dll` to `zumacolorblind.dll`).
  - Added automatic backward-compatible migration: `zumacolorblind.dll`, `zumaextraoption.dll`, `zumadllchecker.dll`, and `ZuCompleluxe.exe` read legacy `BlindcolorMode` / `zumablindcolor.dll` keys when the new keys are absent, clean up the legacy INI keys when saving, and automatically delete any leftover `modules\zumablindcolor.dll` during patching or `--restore`.

### Fixed
- **Clump-Aware Physical Rolling Ball Animation (`src/zumapathattr.dll.c`)**:
  - Fixed vanilla `Zuma.exe`'s inverted rolling ball animation across variable clump spacing inside `zumapathattr.dll` (where tight clumps with smaller pixel gaps per waypoint spun excessively fast and wide clumps rolled too slowly).
  - Added per-curve cumulative physical pixel arc-length tables (`BuildCurveArcDistTable()`, excluding portal jump spans where `is_teleport != 0`), recorded each ball's physical arc position during `Hook_TeleportSnap` (`RecordBallArcDist()`, `WayPointMgr::SetWayPoint`), and hooked `Ball::DrawNormal` (`0x00403E6A` via `Hook_BallDrawNormalRoll` / `ComputeBallRollIndex()`) to drive rolling cel selection at a uniform `1.0 cel / physical pixel` (100% identical to vanilla on normal 32 px spacing while keeping flying/frog bullets on standard fallback).
- **Protected-Folder `zucomplexconf.inf` Persistence (`src/zuma_conf_path.h`, `src/zumaextraoption.c`, `src/zumadllchecker.dll.c`, `src/zumacolorblind.c`, `src/zumawebpplayer.c`, `src/app/zc_config.c`)**:
  - Fixed in-game `OptionsDialog` toggles (`Animated WebP`, `Colorblind Mode`) and `zumadllchecker.dll` sidecar states reverting inside UAC-protected paths such as `C:\Program Files (x86)\...` (where Windows `luafv.sys` exempts `.inf` files from VirtualStore redirection and non-elevated `WritePrivateProfileStringA` fails with `ERROR_ACCESS_DENIED`).
  - Added shared pure-`kernel32` path resolver `src/zuma_conf_path.h` with automatic write fallback to `%LOCALAPPDATA%\ZuCompleluxe\installs\<hash16>\zucomplexconf.inf`, newest-mtime (`FILETIME`) read selection across all sidecars and the patcher, and automatic fallback-to-primary merge + cleanup when writable.
  - Added `zc_grant_users_write_acl()` during elevated patching/config writes to grant `BUILTIN\Users` Read+Write permission on `<ZumaDir>\properties\zucomplexconf.inf`, and added `test_file_writable()` in `zc_config_get_file_path()` before choosing `<exe_dir>\properties\zucomplexconf.inf`.
- **UAC Elevation & Modal Dialog Window Z-Order + Elevated Game Termination (`src/app/zc_clay_ui.{h,c}`, `src/app/zc_main.c`, `src/app/zc_update.c`, `src/app/zc_config.c`)**:
  - Fixed `ZuCompleluxe` dropping backward in window Z-order after UAC prompts and modal dialogs: dispatched `ShellExecuteExA("runas")` cleanly on the main UI thread (`WM_APP_ELEVATE_EXEC`), passed `--parent-pid` / `--parent-hwnd` so the elevated helper calls `AllowSetForegroundWindow` and `PostMessageA(WM_APP_RESTORE_FOREGROUND)` with `ZC_TIMER_RESTORE_FG` + `zc_ui_restore_foreground()`, and added `zc_modal_close_and_restore_owner()` across all 8 modal dialogs to re-enable and activate the owner before `DestroyWindow`.
  - Added `--kill-game` and `--kill-first` CLI termination support so **Quit Game**, **Patch**, and **Restore** cleanly terminate an Administrator-elevated `Zuma.exe` via UAC instead of failing with `ERROR_ACCESS_DENIED`.
- **Custom Executable Name Restoration (`src/app/zc_pe_patcher.c`)**:
  - Updated `zc_restore_vanilla()` to resolve the actual detected game executable name (e.g., `zuma deluxe v1.0.exe`) via `zc_is_valid_zuma_dir()` instead of hardcoding `Zuma.exe` when restoring backups.

---

## [0.7.3] - 2026-11-20

### Added
- **Extended In-Game Options Sidecar & Dynamic Locked Checkbox Renderer (`zumaextraoption.dll`, `src/zumaextraoption.{c,h,def}`)**:
  - Added `zumaextraoption.dll` (available in both Full and Lite Editions) using 100% AOB dynamic resolution (`OptionsDialog::Ctor`, `ZumaApp::FinishOptionsDialog`, `MakeCheckbox`, `DrawCheckboxText`, `Widget::Layout`, `WidgetMgr::AddWidget`/`RemoveWidget`, `Graphics::SetColor`, `DDImage` ctor) to extend `OptionsDialog` directly below `3-D Hardware Acceleration` with a single aligned side-by-side row in a symmetrically centered `432px` frame (`Animated WebP` left `ID 9` -> `ZWP_SetGlobalEnabled`, and `Blindcolor Mode` right `ID 10` -> `ZBC_SetEnabled`, aligned with `Custom Cursors` at `ZEO_RIGHT_COL_PAD = 120` and matching `46px` vertical row spacing). Checkbox toggles are staged inside the dialog and committed/persisted only on **Done** / **Back to Game** via `ZumaApp::FinishOptionsDialog` (matching vanilla `Fullscreen`, `Custom Cursors`, and `3-D Hardware Acceleration`).
  - Implemented strict backing-module lock behavior: only `zumawebpplayer.dll` (for `Animated WebP`) and `zumablindcolor.dll` (for `Blindcolor Mode`) govern lock state via `GetModuleHandleA` + `ZDC_IsModuleEnabled`. When a backing DLL is omitted or unchecked in `zumadllchecker.dll`, the checkbox becomes non-clickable (`mMouseVisible=0`, `mDisabled=1`, `mDoFinger=0`), **strictly preserves** its stored `true`/`false` value in `properties/zucomplexconf.inf` (`[ExtraOptions]`) without resetting to `false`, and renders that preserved state using an in-memory stone-gray pixel transformer (`create_locked_gray_image` on `checkbutton`, `checkboxsliver`, `checkboxcap`) matching `DialogButtonLocked.jpg` with zero baked assets in `assets/`.
- **Colorblind Symbol Overlay Sidecar (`zumablindcolor.dll`, `src/zumablindcolor.{c,h,def}`, `assets/patch-only/images/_baSymbol.jpg`, `_baDotSymbol.jpg`)**:
  - Added PopCap alpha-image resources `images/_baSymbol.jpg` (`384x32`, 12x `32x32` cells) and `images/_baDotSymbol.jpg` (`180x15`, 12x `15x15` cells) loaded natively via `ImageLib::GetImage` (`_` alpha convention), and pre-bakes 6 uncolorized 32-bit ARGB sheets in-memory (`DRAWMODE_NORMAL` natural un-thickened linear alpha core framed by a tight pure-black `(0,0,0)` outline and color-matched soft outer shadow; `DRAWMODE_ADDITIVE` dual-Gaussian color-matched neon glow; radial center-fade `0.38x..1.0x` on powerup balls so Bomb, Slow, Backwards, and Accuracy icons remain clear alongside the outlined glowing emblem) while preserving original full PopCap ball and `baDotz` colors untouched.
  - Hooks `Ball::Draw` and `Gun::Draw` to draw `_baSymbol` over track balls, powerup balls, flying shot bullets, and the frog-mouth ball (after `FrogBodyTop` so the frog snout never clips the symbol), plus `_baDotSymbol` over frog back dots (rotated via `DrawImageRotatedPivot` in 3D HW mode, or upright tracking PopCap's Y-down orbit math in 2D software mode).
- **Animated WebP Global Player Toggle & 3-Way `properties/zucomplexconf.inf` Sync (`zumawebpplayer.dll`, `zumatransition.dll`, `zumadllchecker.dll`, `src/app/zc_config.{h,c}`, `zc_clay_ui.{h,c}`, `zc_pe_patcher.{h,c}`, `zc_resource.{h,c}`, `zc_pe_stages.c`)**:
  - Exported `ZWP_SetGlobalEnabled` / `ZWP_IsGlobalEnabled` in `zumawebpplayer.dll` (`AnimatedWebP` config key) so toggling Animated WebP OFF cleanly resets all active and hibernated multi-frame `.webp` slots back to frame `0` (`zhu_img_bits_changed`), and gated `zumatransition.dll` animated transition routes on `is_webp_globally_enabled()`.
  - Expanded `zumadllchecker.dll` to **17 modules** (`15` gameplay + `2` `.zres`) and `ZC_COMP_COUNT` to `140` components across `zc_pe_patcher.h`, `zc_clay_ui.{h,c}`, `zc_resource.{h,c}`, `.rc` resources, `build_app_*.bat`, `CMakeLists.txt`, and `cmake/sources.cmake`.
  - Exported `ZDC_IsModuleEnabled` in `zumadllchecker.dll` and added 3-way `[Sidecars]` + `CompMask` + `[ExtraOptions]` synchronization in `<ZumaDir>/properties/zucomplexconf.inf` shared across `ZuCompleluxe.exe`, `zumadllchecker.dll`, and `zumaextraoption.dll` (whether co-located or in separate folders).
- **Credits Screen Overhaul (`src/zumacplxcredit.dll.c`, `assets/patch-only/images/zumacompleluxelogo.png`)**:
  - Expanded the extended credits table to `68` entries (`ZCC_CREDITS_TOTAL = 68`) and added the centered `images/zumacompleluxelogo.png` (`380x179`, resource `2218`, component `139`) directly beneath `"ZuCompleluxe Project"`.
  - Updated the contributor hierarchy (ordered top-to-bottom by leadership and contribution):
    - `Project Lead`, `Software Developer`, `Reverse Engineer`, `Concept Designer`, `Level Designer`, `3D Artist`: `Rizky Bayuu "Lamp?x"`.
    - `2D Concept Artist`, `UI Art Designer` *(initial 2D Loading Screen & Main Menu concepts)*: `RizyDr "OrbSlingers/MUZ"`.
    - `Sphere Set Designer`, `Colorblind Symbol Designer`: `JCB Game Studios`.
    - `Sphere Set Tutorial Author`: [`exavity`](https://docs.google.com/document/d/1r_KdqZQQsUdAmtNl4gLhT8th3Cg8yfGYHp8cUhTfJVI/) (*Making Sphere Set Tutorial Document*), paired with an interactive **`Tutorial`** dialog button directly below `exavity` opening the Google Docs guide in the browser.
    - `Beta Testers` *(ordered by testing contribution)*: `Alex Zuma`, `JCB Game Studios`, `Scavanger "Hostile"`, `RizyDr "OrbSlingers/MUZ"`, `Baldi145`, `Aizad Md Saleh`.
    - `Special Thanks To`: `Teal "Blitz"` (Blindcolor Mode suggestion), `IMCurseDC` (8 planet levels in Stage 13 & Gauntlet post-Sun God 8+ badge suggestion), and `Nash` (12th color Brown suggestion & `crash.txt` test diagnostics), followed by the centered side-by-side interactive **`GitHub`** and **`GitLab`** buttons (`handle_repo_pair_buttons_`, `draw_credit_button_label_`, and `get_dialog_button_metrics_()` centering `IMAGE_DIALOG_BUTTON`'s opaque stone frames for true visual symmetry).
- **Dual-Provider GitHub/GitLab Auto-Update & Private Mirror Authentication (`src/app/zc_update.{h,c}`, `src/app/zc_config.{h,c}`, `src/app/zc_menu.{h,c}`, `src/app/zc_main.c`, `src/app/zc_clay_ui.{h,c}`)**:
  - Added dual-provider release resolution (`fetch_release_from_provider()`, `pick_better_release_result()`) with automatic failover between private GitHub (`rizkybayuu/ZuCompleluxe`) and private GitLab (`rizkybayuu/ZuCompleluxe`) Releases API v4 using `Authorization: Bearer` headers, automatic OAuth2 token refresh-rotation (`ZuCompleluxe/GitLabRefresh`), and `GET` redirect resolution for Generic Package Registry binary assets (ignoring `assets.sources` archives).
  - Added **Help -> Connect to GitLab...** (`ID_MENU_HELP_GITLAB_CONNECT`) supporting unified OAuth 2.0 Device Flow (`Sign in via Browser`) and Personal Access Tokens backed by Windows Credential Manager vault entries (`ZuCompleluxe/GitLabSession`, `ZuCompleluxe/GitLabRefresh`), plus a side-by-side **`GitLab`** repository button alongside **`GitHub`** inside the `580px`-wide **About ZuCompleluxe** dialog (`AboutBtnGitLab`).
- **Hybrid WebP Screen Transition Engine (`zumatransition.dll`, `src/zumatransition.{c,h,def}`, `src/zumatransition_math.h`, `assets/patch-only/properties/transitions.xml`)** *(Full Only — `14 -> 15` Active Sidecars)*:
  - Implemented a 100% AOB dynamic hooking sidecar targeting `ZumaApp::ShowMainMenu`, `ShowAdventureScreen`, `ShowGauntletScreen`, `ShowMoreGames`, `CheckSavedGame` (preserving native *"Resume Saved Game?"* prompts), `WidgetMover::MoveWidget` / `RemoveWidget` (suppressing vanilla horizontal slide during active WebP transitions without widget leaks), `WidgetManager::DrawScreen`, `WidgetManager::MouseDown` (swallowing duplicate clicks mid-flight), and `Graphics::Graphics`.
  - Added hot-reloaded declarative `properties/transitions.xml` covering 7 routes (`loading -> mainmenu`, `mainmenu <-> adventure`, `mainmenu <-> gauntlet`, `mainmenu <-> moregames`) with support for `packed` 150-frame multi-checkpoint WebPs (`5 x 30` frames), modular wrap-around for non-divisible loop frame counts (e.g. `148`-frame `loadingscreen.webp` and `151`-frame `mmscreen.webp`), `split` `<stem>_CCC.webp` clips, and `single` clips, falling back instantaneously to vanilla PopCap screen switches whenever a route's `.webp` file is absent.
  - Added Hybrid Time-Warp curve planning (`zumatransition_math.h`) combining remaining gap `G` to the next 30-frame checkpoint `C` (`0, 30, 60, 90, 120`) + clip length `D` (`30` frames) via smooth C1/C2 velocity curves (`front_weighted`, `quintic`, `hermite`, `linear`) starting and landing at `1.0x` with nearest-frame selection, optional `adaptive="0.01"` scaling, and smooth 2D UI cross-fade (`fade_ui_ms`).
- **WebP Frame-Sync & Random-Seek Interop (`src/zumawebp_player.{h,c}`, `src/zumawebpplayer.{h,c,def}`)**:
  - Added `wp_current_frame`, `wp_frame_duration_ms`, `wp_is_standalone_frame`, and thread-safe `wp_set_frame` (direct keyframe decode / incremental forward step, async lookahead prefetch, and loop timer resynchronization), plus exported `ZWP_GetSlotInfo`, `ZWP_SetSlotFrame`, and `ZWP_SetSlotPaused` (`zumawebpplayer.dll`) for phase-locked checkpoint synchronization with `zumatransition.dll`.
- **Layout Element Visibility Control (`visible="true|false"`, `src/zrh_layout.{h,c}`, `src/zumareshandler.dll.c`, `assets/*/properties/layout.xml`)**:
  - Added `visible="true|false"` across `40` layout elements (`12` MainMenu, `13` Adventure, `10` Gauntlet, `5` MoreGames) with `parse_xml_attr_bool()`, `ApplyWidgetVisibility()` (`Widget::SetVisible` `+0x10`, `mVisible` `+0x19`, `mMouseVisible` `+0x1A`), `15` verified MainMenu hooks (`MMSky`, `AdventureBtn`..`QuitBtn`, `WelcomeText`, `UserSwitchText`, `FrogEyes`, `Hat`/`EyeBlink`, `Sun`/`Sun1`, `MMSun`), Adventure/Gauntlet/MoreGames guards, and `[ZRES_VIS]` logging.
  - Added `assets/full-game/properties/layout.xml` setting `visible="false"` on vanilla 2D `<MMSky>`, `<FrogEyes>`, `<Hat>`, `<Sun>`, and `<MMSun>` for the 3D animated Main Menu scene (while `assets/patch-only/properties/layout.xml` and `zc_asset_patcher.c` default every element to `visible="true"`).
- **Composite Multi-Target Button & Trigger Mask Engine (`<CompositeButton>`, `src/zrh_layout.{h,c}`, `src/zumareshandler.dll.c`, `src/app/zc_asset_patcher.{h,c}`)**:
  - Added `<MainMenu space="1200x675">` canvas-space coordinate projection (`MainMenuSpaceX`/`MainMenuSpaceY`) and `<CompositeButton>` / `<Part>` XML parsing (`ZRH_CompositeButton`, `ZRH_CompositePart`).
  - Implemented dynamic `ZumaButton` vtable hooking (`dtor` `+0x00`, `Draw` `+0x40`, `IsPointVisible` `+0x78`) with single-draw-per-frame deduplication (`g_mm_draw_gen`, `last_draw_gen`, `last_draw_frame`) and pixel-accurate trigger-mask hit testing (`black=false`, `white=true`) driving `mmbutton.png` (`7` cells: normal + Adventure/Gauntlet/Options hover & down) from `mmbutton_trigger.jpg` (`3` cells).
  - Extended `zc_asset_patch_xml_and_media()` to inject `MM_BUTTON` (`cols="7"`) and `MM_BUTTON_TRIGGER` (`cols="3"`) into `<Resources id="MainMenu">` of `properties/resources_extra.xml` strictly in Full-Game Mode when `mmbutton` is deployed (omitted cleanly in Patch-Only Mode while retaining runtime DLL support).
- **Adaptive Native-Alpha Mask Protection & Non-Destructive Backup (`src/app/zc_resource.{h,c}`, `src/app/zc_pe_patcher.c`, `src/app/zc_image_scaler.c`, `src/zumareshandler.dll.c`, `src/zumawebploader.c`)**:
  - Added header-level native-alpha detection (`zc_file_has_native_alpha()`, `zrh_file_has_native_alpha()`, `zwl_png_has_alpha()`) for `.png` (color types `4`/`6` or `tRNS`) and `.webp` (`VP8X`/`VP8L` alpha).
  - Added `zc_resource_backup_native_alpha_masks()` to back up legacy `_<stem>.*` / `<stem>_.*` masks (`.webp`, `.png`, `.jpg`, `.jpeg`, `.gif`) into `bak/images/` (fully restored via `--restore`), runtime legacy mask suppression in `zumareshandler.dll` (`[ZRES_ALPHA]`) and `zumawebploader.dll`, and `zc_image_scaler.c` skip-scaling for superseded `mmarcadebutton`/`mmgauntletbutton`/`mmoptionsbutton` when `mmbutton` is present.
- **3-Tier Gauntlet Thumbnail Lookup (`perm_thumbnails/ -> zupather_thumbnails/ -> cached_thumbnails/`) & Priority-Aware Sprite/Skull Thumbnail Compositing (`src/zumareshandler.dll.c`, `src/app/zc_resource.{h,c}`, `builder/bundle_levels.py`, `assets/full-game/levels/perm_thumbnails/`, `docs/cached_thumbnail_and_skull_rotation.md`)**:
  - Hooked `LevelMgr::GetLevelThumbnail` (`hk_GetLevelThumbnail`) via AOB to resolve Gauntlet preview thumbnails in strict 3-tier priority order: `levels/perm_thumbnails/<id>` -> `levels/zupather_thumbnails/<id>` -> `levels/cached_thumbnails/<id>` before falling back to runtime thumbnail generation.
  - Enhanced `hk_cached_thumbnail_scale` (`DrawThumbSpritesAtPriority`) to composite level `<Sprite>` and `<Cutout>` layers across priorities `0..9` (via `zumapriority.dll`'s `ZPR_GetList` or vanilla `HoleMgr::mSlots[0..4]`) interleaved with priority-matched rotated skulls (`ZEP_CheckHolePriority` / `Level::DrawHole`) so runtime-generated `cached_thumbnails/` include all map sprites, cutouts, and skulls.
  - Replaced `assets/full-game/levels/cached_thumbnails/*.png` with 16 pre-rendered `320x240` full-composite `.jpg` thumbnails in `assets/full-game/levels/perm_thumbnails/` (with full-game conflict backup/restore support for `levels/perm_thumbnails` in `zc_resource.c` and `builder/bundle_levels.py`).

### Changed
- **Revised HD 3D Screen Overhaul, Main Menu Button Assets & Sidecar Alignment (`assets/full-game/imagescustomres/`, `15` Active Sidecars)**:
  - Replaced `loadingscreen.jpg` + `loadingscreen_overlay.webp` with the optimized `148`-frame animated `assets/full-game/imagescustomres/loadingscreen.webp` (`1200x675`), added the `151`-frame animated `mmscreen.webp` and `5` split transition clips `transitions/loading_to_mainmenu_{000,030,060,090,120}.webp` (`30` frames each), and deployed native-alpha Main Menu button assets (`mmbutton.png`, `mmbutton_trigger.jpg`, `mmmoregamesbutton.png` (`ABOUT`), `mmquitbutton.png`) alongside revised `loaderbar.jpg` and `_loaderbar.jpg`.
  - Expanded Full Edition from 14 to **15 active sidecars** and wired `zumatransition.dll` / `properties/transitions.xml` into `zumadllchecker.dll`, `zc_pe_stages.c`, `zc_resource.{h,c}`, `zc_clay_ui.{h,c}`, `zc_update.c`, `res/zucompleluxe.rc`, `build_app_full.bat`, `build_full.bat`, `CMakeLists.txt`, `cmake/sources.cmake`, and `builder/*` (`patch_imports.py`, `patch_assets.py`, `verify_pe.py`), updated `builder/zc_fullgame_gen.c` to skip `transitions/` subdirectories in Lite builds, and updated `--restore` (`zc_pe_patcher.c`) to clean up `properties\overlay.xml` and `properties\transitions.xml`.
- **Level & Menu CPU/GPU Performance Optimization (`src/zumablends.c`, `src/zumawebp_player.c`, `src/zumawebpplayer.c`, `src/zumaoverlay.c`, `src/zumareshandler.dll.c`)**:
  - **Specialized SSE2 SIMD Blend Loops & Zero-Add D3D7 Skip (`src/zumablends.c`)**:
    - Refactored `sse2_blend_row_fast` into specialized `noinline` SSE2 helpers (`sse2_blend_row_hardlight` using XOR sign-flip symmetry + branchless binary `{0,255}` alpha fast-path, `sse2_blend_row_multiply`, `sse2_blend_row_screen` via `sse2_alpha_mix_u8` and `sse2_div255_epu16`), eliminating XMM register spills and redundant alpha-lerp passes on 100% binary-alpha level overlays (`spiral`, `claw`, `triangle`, `warshak`).
    - Added SSE2 `populate_hw_hardlight_sse2` and `populate_hw_single_sse2` (`Multiply`/`Screen`), fixed the Pass 2 `s_hw_supported[3]` validation check, and added `has_add` tracking so D3D7 Pass 2 `Add` texture uploads (`zhu_img_bits_changed`) and full-screen quads are skipped completely whenever RGB Add is zero.
    - Cuts software `Spiral` gameplay (`is_3d == 0`) `MAIN` thread CPU (`88.2% -> 47.9%` at `99.7 FPS` / `100.0 UPS`, `zumablends.dll 21.6% -> 8.8%`) and maintains `0` pixel diffs across exhaustive `256x256x6x7` tests for `HardLight`, `Multiply`, and `Screen` plus HW LUT checks (`test_sse2_blends.exe`).
  - **SSE2 WebP Frame Compositing & Hibernation Tuning (`src/zumawebp_player.c`, `src/zumawebpplayer.c`)**:
    - Added CPUID-gated `blend_over_rect_sse2` (`has_sse2_wp`, `wp_sse2_div255`) with 4-pixel `sa == 0` skip, `sa == 255` 128-bit stores, branchless `{0,255}` selection, and `da == 255` blending, speeding up `spiral/overlay.webp` `loader_f0` (`23.06 ms -> 8.89 ms`) and `warshak/overlay.webp` (`21.95 ms -> 6.57 ms`) (`render_wp_update 0.019 ms`, `0` mismatches across `417/417` frames in `verify_webp_parity.exe`).
    - Raised active WebP worker auto-hibernation threshold from `500 ms` to `2500 ms` (`age > 2500u`) to prevent decode/hibernation thrashing during brief stalls or dialog transitions.
  - **Lockless Companion Overlay Fast-Path (`src/zumaoverlay.c`)**:
    - Added lockless `InterlockedIncrement` / `InterlockedDecrement` bucket and global counters (`g_parent_bucket_cnt`, `g_child_bucket_cnt`, `g_total_parents`, `g_total_children`) so vanilla sprites bypass `EnterCriticalSection` cleanly on every draw call.
  - **Version Synchronization (`v0.7.3`)**:
    - Bumped version strings and manifests to `v0.7.3` across `src/app/zc_update.h`, `src/zumadllchecker.dll.c`, `res/app.manifest`, `res/app_lite.manifest`, `res/zucompleluxe.rc`, `res/zucompleluxe_lite.rc`, `CMakeLists.txt`, `pyproject.toml`, `builder/__init__.py`, `build_app_full.bat`, `build_app_lite.bat`, `README.md`, and `CHANGELOG.md`.
- **Declarative Clay Flexbox UI Layout for Pre-Launch Dependency Checker (`src/zumadllchecker.dll.c`)**:
  - Refactored `zumadllchecker.dll` to use `nicbarker/clay` (`src/app/clay.h` v0.14) declarative flexbox auto-layout (`ZDC_BuildClayLayout`, `ZDC_RenderClayCommandsGdi`, `ZDC_DeclareKVRow`, `ZDC_DeclareTableHeader`, `ZDC_DeclareModuleRow`) with dynamic arena sizing (`Clay_MinMemorySize() + 1 MB`) and GDI `DT_CALCRECT` text measurement (`ZDC_ClayMeasureText`).
  - Automatically computes window client height (`656x666`) so all 13 gameplay sidecar rows (including `zumapathattr.dll`) and 2 `.zres` sidecar rows fit cleanly inside their groupboxes with zero bottom-border clipping, uniform `92px` key-value label alignment across both `Game & Patch Information` columns, word-wrapped descriptions/footer tips, and identical Dark/Light Win32 GDI theme styling.

### Fixed
- **`ZuCompleluxe Project` Title Missing on Credits Screen (`src/zumacplxcredit.dll.c`)**:
  - Replaced the unhooked `55 8B EC` prologue check at `rva_draw_image_rect + 0xE0` (which failed whenever earlier-loading Full Edition sidecars such as `zumawebpplayer.dll` or `zumaoverlay.dll` had already installed a `0xE9` JMP hook on `Graphics::DrawImage(dst, src)`) with `zhu_get_graphics_fns` AOB/on-disk resolution (`zuma_hook_util.h`) and fallback `0xE9` detection, and guarded entry `38` text suppression so fallback `DrawString` stays intact if custom glyph drawing ever returns `0`.
- **GauntletScreen Per-Frame `SlowStretchBlt` Bottleneck (`src/zumareshandler.dll.c`)**:
  - Added cached bilinear pre-scaled `MemoryImage` thumbnail rendering (`bilinear_stretch_crop`, `get_cached_scaled_gaunt_thumb`) inside `hk_draw_gauntlet_thumbnail`, keyed on source image pointer, `mBitsChanged` + 16-pixel CRC signature, and target dimensions so `GauntletScreen` draws `1:1` via `DrawImg` instead of running PopCap's software `SlowStretchBlt` (`FUN_0044a750`) every frame (`MAIN` CPU **`79.4% -> 27.4%`** at **`100.0 FPS` / `100.0 UPS`**).
- **Level-Switch D3D7 Blend Crash (`0x0044CB00` / `0x0045D9D1`, `src/zumablends.c`)**:
  - Fixed a multi-threading race where Zuma's background level-loading thread invoked `ZBL_ResetLevelCache()` (`evict_hw_cache_for_image(-1)`) and `DDImage::~DDImage` off the render thread while the active level's animated blend overlay was still drawing in `try_hw_blend_draw`. Added active-slot pinning (`in_use`, `pending_evict`), render-thread-only deferred `DDImage` destruction (`enqueue_deferred_destroy_locked`, `flush_deferred_destroys`), and thread-safe `levels.xml` blend-rule table synchronization (`g_hw_cs`, `MAX_BLEND_ENTRIES = 256`).
- **`<BackgroundAlpha>` 640x480 Canvas Cutout Limit (`src/zumareshandler.dll.c`)**:
  - Patched `HoleMgr::SetupBackgroundTransition`'s offscreen `MemoryImage::Create(640, 480)` call (`0x004125E1`) to `TARGET_W x TARGET_H` (`1200x675`) so wide `<BackgroundAlpha>` pieces (such as `riverbed` `quake1..quake8`) composite at full custom resolution cleanly.

### Removed
- **Deprecated Split Loading Screen Overlay (`assets/full-game/imagescustomres/`)**:
  - Removed deprecated `loadingscreen_overlay.webp` and `loadingscreen.jpg` (superseded by the single revised 148-frame animated `loadingscreen.webp`).

## [0.7.2] - 2026-11-18

### Added
- **Hybrid Modular Rendering, WebP & Stacked Overlay Sidecars (`zumapriority.dll`, `zumablends.dll`, `zumawebploader.dll`, `zumawebpplayer.dll`, `zumaoverlay.dll`, `src/zuma_hook_util.h`)**:
  - Added `zumapriority.dll` (`src/zumapriority.c`, `.h`, `.def`) unifying Priority `0..20` rendering across XML sprites/cutouts, Earthquake Bake, and curve/ball/shadow/sparkle Z-order layers.
  - Added `zumablends.dll` (`src/zumablends.c`, `.h`, `.def`) as a standalone engine implementing all 33 Affinity blend modes (`Normal`..`Erase`) for both layers and companion overlays, with dual-backend **D3D7 GPU hardware + Runtime SSE2 128-bit SIMD** acceleration for `HardLight`, `Multiply`, and `Screen`.
  - Added `zumawebploader.dll` (`src/zumawebploader.c`, `.h`, `.def`, Full-only) implementing unified `.webp -> .png -> .jpg -> .gif` resolution across `levels/`, `images/`, and `imagescustomres/`, enforcing `imagescustomres/` directory precedence and protecting RGBA WebP transparency against legacy `_alpha.gif` overrides.
  - Added `zumawebpplayer.dll` (`src/zumawebpplayer.c`, `.h`, `.def`, Full-only) driving all detected animated `.webp` images across backgrounds, UI screens, buttons, dialogs, sprites, cutouts, and overlays via streaming RIFF chunk decoding, async background worker threads, and demand-driven auto-hibernation.
  - Added `zumaoverlay.dll` (`src/zumaoverlay.c`, `.h`, `.def`, Full-only) + user-configurable `assets/patch-only/properties/overlay.xml` (`<OverlayRules>`) automatically discovering and stacking companion `<image>_overlay` / `_overlay1.._overlay16` layers over matching game images with zero hardcoded rules (defaulting to `Normal` unless overridden with custom Affinity blend modes).
  - Added shared `src/zuma_hook_util.h` for 100% AOB dynamic resolution, on-disk baseline fallback (`zhu_find_pattern_on_disk`), `DDImage` constructor/destructor/vtable discovery (`zhu_get_ddimage_ctor`, `zhu_get_ddimage_dtor_and_vtbl`, `zhu_is_ddimage`), and safe trampoline chaining across sidecars.
- **Streaming RIFF WebP Engine, Async Worker Thread & Demand-Driven Hibernation (`src/zumawebp_player.c`/`.h`, `src/zumawebploader.c`, `src/zumawebpplayer.c`/`.def`)**:
  - Replaced whole-file heap loads and `WebPAnimDecoder` full-buffer demuxing with a lightweight streaming RIFF `ANMF` chunk offset indexer (`wp_open`) calling `WebPDecodeBGRAInto()` directly into reusable buffers, plus single-pass `wp_decode_first_frame()` in `ZWL_LoadImage` using bit-exact `wp_div255()` Porter-Duff compositing and 4-pixel `sa == 0` transparent skipping (`0` pixel diffs across `417/417` frames vs `libwebp`).
  - Offloaded frame decoding to an asynchronous worker thread (`wp_worker_proc`) with lockless O(1) `front_pixels <-> back_pixels` pointer swaps in `wp_update()` (`0.017 ms` avg / `0.135 ms` max main-thread update on `loadingscreen_overlay.webp`).
  - Hooked `Graphics::DrawImage*` (`xy`, `srcRect`, `dst,src`, `F(xy)`) and exported `ZWP_NotifyDrawn` (`last_drawn_ms`) so only drawn WebP surfaces decode actively: preloaded off-screen levels (such as `claw/overlay.webp` during `spiral`) stay hibernated at `0` decoder RAM/CPU and active slots undrawn for `> 500 ms` auto-hibernate (`wp_close`), while lockless caches (`s_bg_cache[8]`, `s_non_webp_sprites[256]`, `s_fast_hm[4]`), `memcpy`-fast `blit_rgba`, and 16-sample `calc_bits_crc` eliminate 100 Hz disk syscalls.
- **Hybrid D3D7 GPU Hardware + Runtime SSE2 SIMD Blend Engine (`src/zumablends.c`, `src/zuma_hook_util.h`)**:
  - Implemented `ZBL_HwBlendHook` (`.zprio` Cave G) + an 8-slot LRU managed `DDImage*` texture cache with `DDImage::~DDImage` auto-eviction for native D3D7 1-pass (`Multiply`, `Screen`) and 2-pass (`HardLight`) hardware blending whenever `is_3d == 1` and `ValidateDevice` confirms support.
  - Added CPUID-detected **128-bit SSE2 SIMD** vectorization (`sse2_blend_rect_32_fast` using `_mm_mullo_epi16`, branchless `(t + (t >> 8)) >> 8` `div255`, and 4-pixel `sa == 0` skipping) on `HardLight`, `Multiply`, and `Screen` whenever software `Lock/Unlock` runs (`is_3d == 0` or D3D7 fallback), verified at `0` pixel diffs across `2,430,000` `1200x675` pixels and reducing live Windows 11 footprint (`LoadingScreen` peak RAM `185.5 MB -> 139.5 MB`, `MainMenu` CPU `25.0%` at `63.3 MB` private RAM, active `spiral` CPU `92.2%–135.9% -> 76.5%–107.8%` at `104.8–106.5 MB` private RAM).
- **100% Adaptive `assets/full-game/` Pipeline & Non-Destructive Backup (`builder/zc_fullgame_gen.c`, `src/app/zc_resource.*`, `src/app/zc_image_scaler.*`, `src/app/zc_asset_patcher.*`, `src/app/zc_pe_patcher.c`)**:
  - Added pure-C `builder/zc_fullgame_gen.c` (with zlib PNG encoding + `libwebp` decoding) to dynamically scan every domain directory under `assets/full-game/` (`levels/`, `imagescustomres/`, etc.) from RCDATA base `2400` and auto-convert standalone `.webp` files into valid RGBA PNGs in `.build/lite_fullgame/` for Lite builds without mutating source `.webp` assets.
  - Implemented Option-A conflict-only backups (`bak/<domain>/`) that leave unrelated vanilla files untouched, **2-domain backups** (`bak/images/` + `bak/imagescustomres/`) whenever `assets/full-game/imagescustomres/` overrides a stem, `bak/.fullgame_deployed` state tracking across mode transitions (`Patch-Only` <-> `Full-Game` <-> `Restore Original`), and automatic skip-scaling for `imagescustomres/` overrides in Full-Game Mode.
- **HD Loading Screen, Animated WebP Overlay & Custom Loader Bar (`assets/full-game/imagescustomres/`)**:
  - Added custom `1200x675` HD `loadingscreen.jpg` paired with a 150-frame animated `loadingscreen_overlay.webp` (auto-discovered by `zumaoverlay.dll` with default `Normal` blend mode; auto-converted to `loadingscreen_overlay.png` in Lite).
  - Added custom `562x62` `loaderbar.jpg` and `_loaderbar.jpg` alpha mask under `assets/full-game/imagescustomres/` so Full-Game Mode preserves custom progress bar branding while backing up conflicting `images/` / `imagescustomres/` stems.
- **5 New Playable Custom Levels & Progression Roadmap (`assets/full-game/levels/`, `docs/level_progression_roadmap.md`)**:
  - Integrated `loopy`, `snakepit`, `groovefest`, `spaceinvaders`, and `triangle` alongside existing custom levels, removed all trailing-`'c'` filename/XML suffixes across all 15 reconstructed levels inside `assets/full-game/levels/`, kept unique level `tzompantli` exclusive to Stage 1-6, and routed Stages 3/6/9/12 to `triangle` (Stage 13 remains `dummy`).
  - Added `docs/level_progression_roadmap.md` documenting Stage 1–9 unique 3/4/5-curve levels, Stage 10–12 dual 6/7-curve levels, and the 8-planet Stage 13 Solar System plan.

### Changed
- **Sidecar Architecture Decoupling (`zumapriolayer` / `zumawebpbg` / `zumawebpsprite` -> 5 Specialized DLLs)**:
  - Expanded Full Edition from 12 to **14 active sidecars** and Lite Edition from 8 to **9 active sidecars** (`zumadllchecker.dll` updated to `GAMEPLAY_MODULE_COUNT = 12`, `RES_MODULE_START = 12`, distinguishing 5 Lite-excluded modules: `zumawebploader.dll`, `zumawebpplayer.dll`, `zumaoverlay.dll`, `zumaextrapath.dll`, `zumaextracolor.dll`).
  - Removed curve/ball/sparkle priority `0..20` code from `zumapathattr.dll` (now focused strictly on Curve Version 1 float32, `ZPV1` trailer, and portal teleportation) and delegated all Priority `0..20` layers to `zumapriority.dll`.
  - Expanded `zc_stage_imports()` static arrays from `10` to `24` slots in `src/app/zc_pe_stages.c` and updated `.anim` / `.zprio` stages, `src/app/zc_clay_ui.c` component metadata (backward-compatible `decode_comp_mask` in `zc_config.c`), `zc_update.c` About dialog summary, `build_app_full.bat`, `build_app_lite.bat`, `build_full.bat`, `build_lite.bat`, `builder/bootstrap.bat`, `builder/patch_imports.py`, `builder/patch_priolayer.py`, `builder/patch_assets.py`, `builder/update_level_resources.py`, and `builder/verify_pe.py`.
- **Universal `.png -> .jpg -> .gif` Image Lookup Priority (`zc_pe_stages.c`, `zc_site_resolver.*`, `builder/patch_anim_hook.py`)**:
  - Dynamically resolved `ImageLib::GetImage` JPG/PNG branch probes via AOB in both Full and Lite builds so native PopCap lookup tries `.png` before `.jpg` and `.gif` (with `zumawebploader.dll` prepending `.webp` on Full).
  - Replaced legacy hardcoded `.anim` VAs (`HOOK_VA`, `BITS_VA`, `LOADIMG_VA`) in `builder/patch_anim_hook.py` with 100% unique AOB resolution.
- **CMake & Version Synchronization (`CMakeLists.txt`, `cmake/sources.cmake`, `v0.7.2`)**:
  - Synchronized `CMakeLists.txt` and `cmake/sources.cmake` with the new sidecars and `zc_fullgame_gen` resource step, and bumped version metadata to `v0.7.2` across `src/app/zc_update.h`, `src/zumadllchecker.dll.c`, `res/app.manifest`, `res/app_lite.manifest`, `res/zucompleluxe.rc`, `res/zucompleluxe_lite.rc`, `CMakeLists.txt`, `pyproject.toml`, `builder/__init__.py`, `build_app_full.bat`, `build_app_lite.bat`, `README.md`, and `CHANGELOG.md`.

### Removed
- **Legacy Monolithic Sidecars**: Removed `src/zumapriolayer.{c,h,def}`, `src/zumawebpbg.dll.c`, `src/zumawebpsprite.dll.c`, hardcoded `custom_levels[]` cleanup lists in `zc_pe_patcher.c`, and legacy `c`-suffixed level directories under `assets/full-game/levels/`.

### Fixed
- **`ImageLib::GetImage` Re-Entry Clobbering Companion Overlays (`src/zumawebploader.c`)**:
  - Fixed recursive `ZWL_LoadImage` re-entry calls for alpha masks (`images/_loadingscreen`, `images/loadingscreen_`) overwriting `LastLoadMeta` mid-call, which previously caused `zumaoverlay.dll` to search for `loadingscreen__overlay` instead of `loadingscreen_overlay`; guarded first-attempt tracking (`LastLoadMeta.attempted`) and exact `req_name` matching before assigning WebP frame metadata.
- **Gauntlet Thumbnail Resize Initialization (`src/zumareshandler.dll.c`)**:
  - Added `EnsureGraphicsFns()` guards at entry to `hk_draw_gauntlet_thumbnail`, `hk_cached_thumbnail_scale`, and `hk_draw_gauntlet_card`, plus `zhu_find_pattern_on_disk` fallback in `zumadisplay.dll.c` / `zumareshandler.dll.c` so Gauntlet thumbnails and stage cards scale consistently across custom resolutions regardless of lazy hook ordering.

## [0.7.1] - 2026-11-14

### Added
- **Pure-C Dynamic PE Patching Engine (`src/app/zc_pe_upx.*`, `zc_x86.*`, `zc_site_resolver.*`, `zc_pe_stages.*`, `zc_pe_stages_ext.c`, `zc_pe_stages_int.h`)**:
  - Replaced static/embedded master PE template extraction (`IDR_EXE_ZUMA_FULL` / `IDR_EXE_ZUMA_LITE`) with pure-C runtime PE construction directly from the user's retail `bak\Zuma.exe`.
  - Added native in-RAM UPX decompressor (`zc_pe_upx.c`: `NRV2B`, `NRV2D`, `NRV2E`, `LZMA`, plus `.upximp` import table reconstruction) so UPX-packed retail builds unpack transparently without spawning external UPX binaries.
  - Added dynamic AOB + x86 instruction analyzer (`zc_site_resolver.c`, `zc_x86.c`) and all PE cave section builders (`zc_pe_stages.c`, `zc_pe_stages_ext.c`) for `.zdata`/`.zldr`, `.zcol`, `.anim`, `.zep`, `.zep2`, `.zcm`, `.zcc`, `.ztk`, `.zprio`, and `.zres`.
- **Zlib-Compressed Sidecar Bundler & PE Timestamp/Checksum Tool (`builder/zc_zdll_pack.c`, `src/app/zc_resource.*`)**:
  - Packed sidecar DLLs as deflate-compressed `.zdll` resources (`ZDLL` container) instead of raw executables in `.rsrc`, decompressed cleanly in memory at patch time, and stamped valid PE `TimeDateStamp` + `OptionalHeader.CheckSum` values onto built patcher executables.

### Changed
- **Windows Defender Hardening & Credential Vault Migration (`zc_config.*`, `zc_update.c`, `CMakeLists.txt`, `build_app_*.bat`)**:
  - Migrated Full Edition GitHub session storage (`ZuCompleluxe/GitHubSession`) from `-lcrypt32` DPAPI hex blobs to native Windows Credential Manager (`<wincred.h>` / `ADVAPI32`), supporting Browser OAuth Device Flow and manual Personal Access Token input without referencing external Git credentials.
- **Adaptive Distributor & `zumares.dll` / `GARR` Handling (`zc_site_resolver.c`, `zc_pe_stages.c`, `zc_pe_patcher.c`)**:
  - **Case A (`GARR` + `zumares.dll` on disk)**: Preserves `zumares.dll` import and `GARR [RWX]`, routing `.zldr` execution cleanly into the GameHouse wrapper.
  - **Case B (No `GARR` / PopCap / Steam / RealArcade builds)**: Injects `.zdata` + `.zldr` directly around the resolved entry point and chains straight to `OEP_CRT` with zero `zumares.dll` dependency.
  - **Case C (`GARR` + `zumares.dll` import present, DLL missing)**: Bypasses GameHouse DRM wrapper cleanly without requiring `zumares.dll`.
- **Custom Stage & Curve Updates (`assets/full-game/levels/levels.xml`, `clawc/clawc.dat`)**:
  - Updated `clawc/clawc.dat` curve data and added `zupath1_dev_1..24` / `zupath1-dev-test` progression in `levels.xml` (`dummy` stage).
- **Build & Version Synchronization**:
  - Bumped version metadata to `v0.7.1` across `src/app/zc_update.h`, `src/zumadllchecker.dll.c`, `res/*.rc`, `res/*.manifest`, `CMakeLists.txt`, `cmake/sources.cmake`, `pyproject.toml`, `builder/__init__.py`, `build_app_full.bat`, `build_app_lite.bat`, `README.md`, and `CHANGELOG.md`.

### Removed
- **Antivirus False-Positive Triggers (`res/*.rc`, `CMakeLists.txt`, `build_app_*.bat`)**:
  - Removed embedded retail template EXEs (`bin/Zuma_full.exe`, `bin/Zuma_lite.exe`) from `.rsrc`.
  - Removed `-lcrypt32` dependency, external `git credential` process spawning, and external Git credential target lookups in favor of app-scoped `ZuCompleluxe/GitHubSession` storage via Windows Credential Manager.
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
- **Native Standalone Executable & Modernized Clay UI (`ZuCompleluxe.exe` & `ZuCompleluxe-lite.exe`)**:
  - Re-engineered the patcher into a standalone, pure C99 Win32 desktop application with zero external Python or Pip runtime dependencies.
  - Powered by the `nicbarker/clay` high-performance UI layout engine with double-buffered GDI rendering, embedded Atkinson Hyperlegible & JetBrains Mono fonts, Windows 11 Light/Dark DWM theming (`DWMWCP_ROUNDSMALL`), and owner-drawn menus matching ZuPather styling.
  - Dual segmented operational modes:
    - **Full-Game Mode**: Turnkey 1200x675 HD (16:9) modded game package with bundled custom stages (1-1 to 2-3), official handcrafted 3D-shaded spheres, and locked core dependencies.
    - **Patch-Only Mode**: Customizable modding mode defaulting to 640x480 vanilla with selectable resolution presets, custom W x H inputs, sphere pipeline selection, and granular component toggles.
  - **Preferences, Patch Presets & Auto-Updater**: Separated **Preferences** (theme, auto-update, console behavior, safeguards, optional DPAPI GitHub sign-in) and **Patch Presets** dialogs, one-click Restore, plus full CLI headless automation (`--patch-only`, `--full-game`, `--dir`, `-y`, `--restore`, `--screenshot`).
  - **Live Diagnostic Console & Active Game Safeguards**: Automatic folder inspection, real-time `Zuma.exe` detection with a **`Quit Game`** control, dimmed **`Patch Zuma Deluxe`** / **`Restore Original`** buttons prompting **`Active Game Process`** (**`Patch Anyway`** / **`Restore Anyway`** vs **`Go Back`**), and **`6. Active Game Process Warning (Patch / Restore)`** in Preferences -> Safeguards.
- **Standardized CMake Build, Python Packaging & GitHub CI (`CMakeLists.txt`, `cmake/sources.cmake`, `pyproject.toml`, `.github/workflows/ci.yml`)**:
  - Added repository-standard `CMakeLists.txt` and `cmake/sources.cmake` registering `ZuCompleluxe.exe`, Win32 resources (`res/zucompleluxe.rc`), and the 12 32-bit x86 sidecar DLL targets (with optional `libwebp` detection and CI object-build fallback when retail `bin/Zuma_full.exe` is absent).
  - Added PEP 621 `pyproject.toml` and `builder/__init__.py` (`zucompleluxe`, `requires-python >= 3.11`), updated `.gitignore`, and added `.github/workflows/ci.yml` for automated Windows MinGW32 CMake + Python build verification.
- **3 New Playable Custom Stages (`tiltspiralc`, `underoverc`, `warshakc`)**:
  - Added `tiltspiralc`, `underoverc`, and `warshakc` level tracks, backgrounds, sprites, animated WebP overlays (Full) / static `1200x675` PNG overlays (Lite), and cached thumbnails into `assets/full-game/levels/`, registered across `zc_resource.h`, `zc_resource.c`, `res/zucompleluxe.rc`, `res/zucompleluxe_lite.rc`, and `builder/bundle_levels.py`.
- **12th Ball Color Extension (Brown) & Community Collaboration (`zumaextracolor.dll`, `patch_extracolor.py`)**:
  - Integrated official handcrafted 12-ball sprite sheets (`baBallBlack.gif`, `baBallCream.gif`, `baBallCyan.gif`, `baBallNavy.gif`, `baBallOrange.gif`, `baBallBrown.gif`) created for *Zuma Compleluxe* in collaboration with **Jacob / JCB** ([JCB Game Studios](https://www.youtube.com/channel/UCBM_XH5JYb8zZi8RMLl6ysg) on YouTube, [JCBGameStudios](https://github.com/JCBGameStudios) on GitHub), further customized and re-shaded in **Blender** by Rizky Bayuu for richer **3D shading** and visual depth.
  - Updated in-game developer rolling credits table (`src/zumacplxcredit.dll.c`) to acknowledge Jacob "JCB" for the "6 Extra Spheres Mod".
  - Expanded engine palette from 11 to 12 colors (`ZEC_NSLOTS = 12`, `ZEC_NEXTRA = 6`) across `zumaextracolor.dll`, `.zcol` thunks, and asset synthesizers.
  - Fixed in-engine `.zcol` assembly getter clamps in 32-bit PE (`builder/patch_extracolor.py`): upgraded both ball and powerup image getter comparisons from `cmp eax, 10` (`\x83\xF8\x0A`) to `cmp eax, 11` (`\x83\xF8\x0B`), allowing the 12th color (index 11) to be dispatched dynamically without truncation to Cream.
  - Expanded 2D rotation caches (`va_powerup_rot` with 48 slots / stride=12, `va_bomblight_rot` with 12 slots), particle template caches (`va_particle_balls` with 12 slots), and rotation cleanup loop bounds (`stride=0x30` = 12 * 4).
  - Configured natural 12-color progression: Adventure Stage 13+ and Gauntlet Sun God 8+ naturally spawn all 12 colors (Cream and Brown appearing synchronously) without requiring explicit XML overrides.
  - Added universal XML color override: explicit `colors="..."` attributes in `levels.xml` now cleanly override defaults across all game modes (clamped between 1 and 12).
  - Upgraded runtime frog shooter indicator dots divisor to DIV12 (`push 0x0C` / `6A 0C 59 F7 F9`).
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
- **Legacy Batch Patchers (`build_full.bat` & `build_lite.bat`)**:
  - Marked `build_full.bat` and `build_lite.bat` as **Deprecated** in favor of standalone native `ZuCompleluxe.exe` (`build_app_full.bat`) and `ZuCompleluxe-lite.exe` (`build_app_lite.bat`); both legacy `.bat` patchers are scheduled for removal in the next release.


### Fixed
- **Pattern Scanner Signature Hardening (`zumapriolayer.c`)**:
  - Replaced `xml_draw` pattern search with caller pattern in `BallDrawer::Draw` (`8B 4D 0C 53 57 E8 ?? ?? ?? ?? 8B 4D 10 53 57 E8`), resolving `0x00405AF0` dynamically with 100% uniqueness (exact 1 match) even when the function prologue contains patch caves.
  - Extended `AppPtr` signature to `55 8B EC A1 ?? ?? ?? ?? 8B 88 C0 04 00 00 8B 11` (exact 1 match in binary), eliminating ambiguous multi-match errors.
  - Corrected `ZPL_DrawHigh` cutout caller from `fn(&s->slot[idx], graphics, 0)` to `fn(hm, graphics, pri)`, ensuring `HoleMgr*` is passed cleanly and routed to `ZPL_GetListBase` via Site XD without stack or heap corruption.
- **`layout.xml` & `zumareshandler.dll` UI Layout Synchronization**:
  - Fixed pre-scaled `properties/layout.xml` coordinate handling (`g_layout.help_*` fields used directly without double-scaling), `ZRH_COORD_AUTO` fallback resolution, `ClampPushInt8` signed-byte overflow guards, `OptionsDialog` -> `HelpScreen` z-order promotion, and `HelpScreen` widescreen backdrop centering/pillar clipping across both Normal and DevTester (`zumatestingkit.dll`) modes.
- **Startup `HelpScreen` -> Stuck `PAUSED` Overlay (`zumareshandler.dll`)**:
  - Kept `HelpScreen` bounds at centered `4:3` `(0, 0, cw, ch)` in `hk_help_resize` (preserving child layout and `WidgetManager` translation) while adding a `Board::MouseDown` (`0x004fe8a4`) vtable guard (`hk_board_mousedown`) when `mHelpScreen` (`app + 0x5F4`) is active so clicks outside the `4:3` box (such as widescreen pillars) cannot reach `Board` and decrement `mPauseCount` out of sync (`0 -> -1`).
- **Lite Edition Sidecar Isolation & Repository URL Routing (`zumadllchecker.dll.c`, `zumacplxcredit.dll.c`, `build_app_lite.bat`, `build_lite.bat`)**:
  - Routed `zumacplxcredit.dll`'s in-game **GitHub** credits button via `#ifdef ZUCOMPLELUXE_LITE` to `https://github.com/rizkybayuu/ZuCompleluxe-lite` (preventing 404s for public Lite users while Full keeps `ZuCompleluxe`), bumped `zumadllchecker.dll` version macro to `v0.7`, and isolated Lite DLL builds into `.build\lite_modules\` with `-DZUCOMPLELUXE_LITE=1` so Lite `[OMITTED]` badges never collide with Full builds.
- **Relative Repository Paths (`builder/bundle_levels.py`, `src/app/zc_clay_ui.c`)**:
  - Replaced remaining developer-specific absolute filesystem paths with relative workspace paths for clean open-source builds.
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
- **Backdrop Aspect Ratio Preservation (`patch_customres_assets.py`)**:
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

### Added
- **7-Sidecar Modular Architecture & `modules\` Subdirectory Isolation**:
  - Expanded the framework from 3 root DLLs to 7 specialized, single-responsibility DLLs isolated inside the `modules\` subdirectory (1 mandatory gatekeeper + 6 optional feature sidecars):
    1. `modules\zumadllchecker.dll` (`.zldr` section): **Mandatory Pre-Launch Gatekeeper & Dependency Checker**.
    2. `modules\zumawebp.dll` (`.anim` section): Animated WebP background and multi-layer sprite engine.
    3. `modules\zumaextrapath.dll` (`.zep` & `.zep2` sections): Up to 10 simultaneous ball paths (`curve4`..`curve10`), 10-hole `HoleMgr`, and priority-aware skull rendering.
    4. `modules\zumaextracolor.dll` (`.zcol` section): 11-color ball expansion, dynamic Adventure/Gauntlet color progression, and PopCap resource tree extraction.
    5. `modules\zumacustommap.dll` (`.zcm` section): Gauntlet Custom Map expansion, unreferenced `levels.xml` map discovery, custom `<Gauntlet>` XML support, and 4-tier rank progression.
    6. `modules\zumacplxcredit.dll` (`.zcc` section): Dedicated Developer Credits sidecar (decoupled from `zumaextrapath.dll`) with interactive `GitHub` stone button.
    7. `modules\zumatestingkit.dll` (`.ztk` section): Conditional Developer Testing Kit (`DevTester` virtual profile) activated via `zumatest.log`.
- **Lite Edition 1-Click Builder (`build_lite.bat`) & Dynamic Neutralization**:
  - Added dedicated `build_lite.bat` pipeline for users desiring core gameplay additions without heavy sidecars (`zumawebp.dll`, `zumaextrapath.dll`, `zumaextracolor.dll`).
  - Automatically compiles and deploys the 4 core modules (`zumadllchecker.dll` with `-DZUCOMPLELUXE_LITE=1`, `zumacustommap.dll`, `zumacplxcredit.dll`, `zumatestingkit.dll`), while purging excluded sidecars from `modules\`.
  - In Lite Edition, `zumadllchecker.dll` displays `ZuCompleluxe v0.4 Lite`, informs users of the limited core mod scope via bottom notes, and marks omitted sidecars as `[DISABLED]`.
  - Added `DisableLiteExcludedModules()` inside `src/zumadllchecker.dll.c`: upon pressing **Run**, actively neutralizes excluded DLL paths in `.zldr` memory so that `LoadLibraryA` is never invoked and excluded DLLs are completely ignored even if manually copied into `modules\`.
- **Mandatory Pre-Launch Gatekeeper & Dependency Checker (`zumadllchecker.dll` & `builder/patch_imports.py`)**:
  - **Hard Gatekeeper Enforcement in `.zldr` (`0x0058C000`)**:
    - Unlike the 6 optional feature sidecars, `modules\zumadllchecker.dll` is a strictly required dependency enforced at the very start of the `.zldr` startup stub.
    - Resolves `ExitProcess` (`kernel32.dll`) and `MessageBoxA` (`user32.dll`) dynamically at startup. If `modules\zumadllchecker.dll` is missing, corrupt, or fails to export `ZDC_RunChecker`, `.zldr` displays a modal error dialog and immediately aborts execution via `ExitProcess(1)` before any game code runs.
    - Invokes `ZDC_RunChecker()` prior to loading optional feature sidecars; clicking **Quit** or closing the window cleanly terminates the process (`ExitProcess(0)`), while clicking **Run** proceeds to load available feature sidecars and jump to the PopCap entry point (`0x00589000`).
  - **Dynamic PE Version Resource Metadata Extraction**:
    - Queries `Zuma.exe`'s Win32 Version Resource (`GetFileVersionInfoA` / `VerQueryValueA` across `VS_FIXEDFILEINFO` and `\VarFileInfo\Translation`) with zero hardcoded game strings, dynamically displaying `Product` (`ProductName`), `Publisher` (`CompanyName`), `Version` (`FileVersion`), `Special Build` (`SpecialBuild`), and `Target File` (`Zuma.exe`).
  - **Patch & Author Attribution with Interactive GitHub Hyperlink**:
    - Displays `Patch: ZuCompleluxe v0.4`, `License: MIT License`, and `Developer: Rizky Bayuu`.
    - Renders `Rizky Bayuu` as an interactive hyperlink (underlined GitHub accent blue `#58A6FF` in Dark Mode / `#0969DA` in Light Mode, hover highlight `#79C0FF`, instant `IDC_HAND` / `IDC_ARROW` cursor state management across `WM_MOUSEMOVE`, `WM_SETCURSOR`, and `WM_MOUSELEAVE`, and `ShellExecuteA` click handler opening `https://github.com/rizkybayuu`).
  - **Classic Adaptive Win32 Dialog & Dependency Table**:
    - Inspects all 7 modules in `modules\` and renders a compact status table (`[OK] Required`, `[OK] Present`, or `[MISSING]`).
    - Automatically detects Windows system theme (`HKCU\...\Personalize\AppsUseLightTheme`), applies DWM Immersive Dark Mode titlebar attributes (`DwmSetWindowAttribute` 20/19), and renders double-buffered GDI controls with compact owner-drawn `Quit` and `Run` buttons (`68x24` px).
- **100% Independent & Optional Feature Sidecars (Zero-Dependency Graceful Degradation)**:
  - **Dynamic Runtime Sidecar Loader (`.zldr` RX section @ `0x0058C000`)**:
    - Replaced static PE import descriptors for mod DLLs with an in-executable dynamic loader stub in `.zldr`.
    - Terminates `DataDirectory[1]` (Import Directory) immediately after vanilla DLL imports (`KERNEL32.dll`, `USER32.dll`, `GDI32.dll`, `ADVAPI32.dll`, `SHELL32.dll`, `ole32.dll`, `WINMM.dll`, `WSOCK32.dll`, `bass.dll`), guaranteeing Windows PE loader never triggers "DLL Not Found" errors if optional feature sidecar DLLs are removed.
    - Dynamically probes `modules\<dll>` (with root folder fallback) via `LoadLibraryA` and resolves exports via `GetProcAddress` into zero-initialized `.zdata` IAT slots before returning cleanly to the original PopCap entry point (`0x00589000`).
  - **Comprehensive Per-Hook IAT Null-Checking & Vanilla Fallbacks**:
    - Every code cave across `.zcol`, `.anim`, `.zep2`, `.zcm`, `.zcc`, and `.ztk` validates its `.zdata` IAT function pointer before invocation and gracefully degrades to vanilla behavior when absent:
      - **Without `zumaextracolor.dll`**: Copies all 36 vanilla ball/powerup `Image*` globals in-engine into `.zdata` lookup tables, replicates slot 0 as a safe fallback for slots 6..10, and clamps Adventure and Gauntlet curve `mNumColors` to `<= 6`.
      - **Without `zumaextrapath.dll`**: Clamps curve counts to `<= 3` and routes `STAGE2_HOLE_BG_END` (Cave M) and `STAGE2_STATIC_BOARD_DRAW` (Cave L) back into the vanilla `FUN_00407250` hole drawing loop so skulls and glowing eye animations render identically to vanilla Zuma.
      - **Without `zumacustommap.dll`**: Gauntlet screen displays the 12 vanilla stages and uses standard level pickers.
      - **Without `zumacplxcredit.dll`**: Credits screen loads the original vanilla credits table (`0x00503A08` / `0x0054948C`) and standard fonts.
      - **Without `zumatestingkit.dll`**: User profile dialog, stage unlocking, Gauntlet defaults, Help screen, and dialog button rendering operate as pure vanilla.
      - **Without `zumawebp.dll`**: Image loading falls back directly to PopCap's built-in ImageLib (`.jpg`, `.png`, `.gif`).
- **Gauntlet Custom Map Sidecar (`zumacustommap.dll` & `builder/patch_custommap.py`)**:
  - Automatically discovers custom maps defined in `levels/levels.xml` outside of Adventure `StageProgression` (up to 256 custom maps).
  - Dynamically expands the Gauntlet carousel count (`zcm_AdjustCount`) and supplies custom `id` and `dispname` strings (`zcm_GetSrcId`, `zcm_GetSrcName`) to `PracticeScreen::SyncLevel`.
  - Supports optional `<Gauntlet>` XML tags for custom map ordering and rank thresholds while preserving natural 4-tier progression (7 stages -> Eagle, 14 -> Jaguar, 21 -> Sun God).
  - Hooks random and survival level pickers (`zcm_PickRandomLevel`, `zcm_PickGauntletLevel`) in pure RX section `.zcm`.
- **Developer Testing Kit Sidecar (`zumatestingkit.dll` & `builder/patch_testingkit.py`)**:
  - Conditionally activated only when `zumatest.log` is present in the game directory; completely invisible and inert during normal gameplay.
  - Injects a zero-disk-pollution virtual user profile **`DevTester`** directly beneath `(CREATE A NEW USER)` in `UserDialog` (`ZTK_OnUserDialogInit`, `ZTK_CheckCurUserSkip`).
  - Renders `DevTester` in the user list and `"Welcome to Zuma, DevTester!"` on the Main Menu in glowing neon cyan-blue (`0x00E5FF` via `ZTK_GetItemColor` and `ZTK_GetWelcomeColor`).
  - Unlocks all 12 Adventure stages (`ZTK_CheckStageUnlock`) and all Gauntlet maps up to **Sun God** rank via an in-memory MSVC 7.1 Dinkumware Red-Black Tree (`std::map<std::string, short>`).
  - Defaults Gauntlet mode for `DevTester` to **Random** map (`mSelectedStage = 0`) and **Practice** mode (`mIsSurvival = 0`).
  - Protects `DevTester` in `UserDialog`: clicking **Rename** or **Delete** triggers a centered native PopCap warning dialog (`"ACTION NOT ALLOWED"`, `"Built-in profile cannot be modified."` via `ZTK_CheckUserDialogAction`).
  - Visually locks `Rename` and `Delete` buttons when `DevTester` is highlighted (`ZTK_PreButtonDraw`, `ZTK_OnRegisterResources`), rendering custom grayscale stone button textures (`DialogButtonLocked.jpg` & `_Dialogbuttonlocked.gif`) with `#505050` text and continuous dirty redraws (`0x00433840` patch).
  - **Secret Temple 5 (`advtemple5` + `_advtemple5.gif`) & Door 5 (`advdoor5`) in Adventure Map (Stage 13: "The Void")**:
    - Introduced a secret 5th temple and interactive 5th door in `MapScreen` (Adventure Mode), strictly accessible only when the `DevTester` profile is active (`zumatest.log` mode).
    - Multi-layer visual hierarchy: rendered strictly above layer `advtemple4` and below layers `advtemple1`, `advtemple2`, and `advtemple3`, with alpha mask `_advtemple5.gif` and seamless 50% opacity fog blending applied via `IMAGE_ADVMIDDLE` overlay.
    - Precise geometry & middle anchor alignment:
      - Temple 5 (`advtemple5`): center anchor `(x=321, y=198)` -> top-left `(126, 148)`, size 391x100.
      - Door 5 (`advdoor5`): center anchor `(x=323, y=201)` -> top-left `(291, 176)`, normalized to 192x50 (64x50 per cel, 3 columns).
    - 3-State Interactive Doorway:
      - Frame 0 (Open / Black): Default idle state.
      - Frame 1 (Hover / Green): Mouse hover highlights door in green and activates `IDC_HAND` cursor (`ZTK_CheckDoor5Hit`).
      - Frame 2 (Selected / Red): Click highlights door in red and displays custom Stage 13 banner (`ZTK_CheckDoor5Click`).
    - **Isolated Virtual State in Sidecar**: Solved a fatal vanilla stack landmine where vanilla `MapScreen::Draw` allocated stack arrays `local_48` (4 temples) and `local_dc` (12 doors), causing instant Access Violation crashes if door index 12 was stored into `[MapScreen + 0x1B8]`. By maintaining `[MapScreen + 0x1B8] = -1` and managing selection state inside `zumatestingkit.dll`, vanilla loops are completely bypassed.
    - Custom Stage 13 Banner Display:
      - Centered title `"THE VOID"` rendered using `FONT_TITLE32` and description `"THE PLACE OF NO ENDING"` rendered using `FONT_BROWSER`, alongside stage badge (`IMAGE_ADVSTAGE`) with text `"13"`.
    - Seamless Level Launching:
      - Double-clicking Door 5 or clicking the vanilla `Play` button immediately launches Stage 13-1 (`space`) via `StartAdventure(app, 12)` using Hook Site P (`0x004334C0`) and export `ZTK_GetSelectedStage`.
  - **DevVIP Testing Cheat (Middle Mouse Click / `VK_MBUTTON`)**:
    - Available strictly for the `DevTester` profile during active stage gameplay (`Board`).
    - **Dynamic Score Differential**: Computes `diff = targetScore - currentScore` and invokes `Board::IncScore(board, diff, 1)` to instantly fill the Zuma progress bar to 100%.
    - **Floating Score Text**: Spawns PopCap `FloatingText` displaying `+<diff>` (e.g. `+8000`) floating upward directly from the mouse cursor coordinates (`ScreenToClient`), rendered in signature DevTester neon cyan-blue (`0x00E5FF`) with combo font.
    - **Instant `destroyall` & Level Clear**: Forces `mDestroyAll = 1` (`[board + 0x15B] = 1`), plays `SOUND_BAR_FULL`, triggers Zuma bar flash timers (`0xE0` and `0x32`), and executes `Board::WinLevel(board, 1, 0)` to instantly explode all balls on every curve and clear the stage immediately.
    - **Zero Hardcoded Addresses**: Injects Hook Site Q at `Board::Update` (`0x0040D330`) with Cave Q in section `.ztk`, dynamically resolving all internal engine routines via runtime PE AOB signature scanning.
  - **Custom DevTester Guide (`HelpScreen::Draw` Replacement @ `0x00437CA8` Hook Site R)**:
    - Replaces the standard 3-panel How-To-Play `HelpScreen` when `DevTester` is active (`ZTK_DrawHelpScreen` via Hook Site R at `0x00437CA8`).
    - Custom stone tablet frame (`helpfront_dev.jpg` + `_helpfront_dev.gif` alpha mask & `helpback_dev.jpg` parchment background).
    - Header: `"DEVTESTER GUIDE"` (`FONT_TITLE32`, gold `#FFEA01`) and subtitle `"Welcome, DevTester! Exclusive privileges unlocked:"` (`FONT_MAIN12`, cyan `#00E5FF`).
    - **Adventure Mode Column**: Pre-rendered 0.75x `CancunFloat14` header (`tut_title_adv.gif`), glowing green-eyed Secret Temple 5 preview (`advtemple5_tut.jpg`, `190x75`), and word-wrapped privilege summary.
    - **Gauntlet Mode Column**: Pre-rendered 0.75x header (`tut_title_gaunt.gif`), 5 animated 50-frame ball sprites rotated 90 degrees counter-clockwise (`tut_ball_red.gif`, `tut_ball_yellow.gif`, `tut_ball_green.gif`, `tut_ball_blue.gif`, `tut_ball_purple.gif`) with synced vertical rolling animation, and Sun God rank privilege summary.
    - **Middle Mouse Button - Instant Win Section**: Pre-rendered 0.75x cyan header (`tut_title_mmb.gif`), middle-mouse icon (`tut_mouse_m.jpg` + `tut_mouse_m_.jpg`), and wrapped description of the MMB instant-win mechanic.
- **Standalone Developer Credits Sidecar (`zumacplxcredit.dll` & `builder/patch_zccredit.py`)**:
  - Extracted developer credits logic from `zumaextrapath.dll` into its own dedicated sidecar `zumacplxcredit.dll` and pure RX section `.zcc`.
  - Appends custom developer credits at the bottom of the Zuma Credits roll (42 entries total):
    - Title: `ZuCompleluxe Project` (rendered with scaled Native Alien font at 66.67% scale).
    - Role: `Developer` (`FONT_HEADER`).
    - Name: `Rizky Bayuu "Lamp?x"` (`FONT_NAME`).
    - Interactive Button: 3-state `GitHub` stone button (`DialogButton.jpg`, 120x48) with hover highlight, `IDC_HAND` cursor, press state, and `ShellExecuteA` click handler opening `https://github.com/rizkybayuu/ZuCompleluxe`.
- **Direct Installation Folder Patcher (`build_full.bat` & `build_lite.bat`) & Automated Asset Synthesis (`patch_assets.py`)**:
  - **Direct Game Folder Patching**: `build_full.bat` (Full Edition) and `build_lite.bat` (Lite Edition) operate directly on any target Zuma Deluxe installation folder.
  - **Modern Folder Selection Dialog (`builder/select_folder.ps1`)**: Native Windows Explorer `IFileOpenDialog` (`FOS_PICKFOLDERS`) with a custom `"Patch Folder"` button, alongside CLI argument (`build_full.bat "<path>" /yes`) and console fallback support.
  - **Centralized Backup Vault (`modules\bak\`)**: Automatically backs up original vanilla `Zuma.exe`, `resources.xml`, `levels.xml`, and `baDotz.gif` into `modules\bak\`, migrating any legacy `.bak` files cleanly.
  - **Automated 11-Color, Temple 5 & DevTester HelpScreen Asset Generator (`builder/patch_assets.py` & `color_tables.json`)**:
    - Synthesizes all 30 extra ball and powerup GIF sprites (`Orange`, `Navy`, `Cyan`, `Black`, `Cream` across `Accuracy`, `Backwards`, `Ball`, `Bomb`, `Light`, `Slow`) from vanilla GIFs using exact palette LUTs (`color_tables.json`) and affine RGB fallback transforms.
    - Automatically extends `images/baDotz.gif` from 6 to 11 frog back-dots.
    - Generates `images/DialogButtonLocked.jpg` and `images/_Dialogbuttonlocked.gif` for locked UI buttons.
    - Deploys Secret Temple 5 (`advtemple5.jpg`, `_advtemple5.gif`, `advdoor5.jpg`) and synthesizes DevTester HelpScreen media (`advtemple5_tut.jpg`, `tut_title_*.gif`, `tut_ball_*.gif`).
    - Updates `properties/resources.xml` and `levels/levels.xml` (scaling stage color counts up to 11 colors) idempotently.

### Fixed
- **Off-by-3 Jump Displacement Crash in `.zcol` Image Getter Thunks (`0x0058D083`)**:
  - Fixed an Access Violation crash (`0xc0000005` at `0x0058D083`) when `zumaextracolor.dll` was removed. Replaced hardcoded `\x75\x0B` displacement in `make_getter` with `\x75\x05` (skipping the 5-byte `mov eax, [va_default]` instruction cleanly to `ret`), preventing mid-instruction execution (`0x58` / `pop eax`) and stack pointer misalignment.
- **Off-by-1 Jump Displacement in `.zcol` Adventure Color Clamp Loop**:
  - Fixed a conditional jump displacement (`\x7E\x07` -> dynamic `+6` bytes over `mov dword ptr [edi], 6`) in `builder/patch_extracolor.py` when clamping Adventure curves without `zumaextracolor.dll`.
- **Off-by-1 Jump Displacement in `.zcc` Credits Table Fallback (Cave A)**:
  - Fixed a conditional jump displacement (`\x74\x06` -> dynamic `+7` bytes over 6-byte `call [ZCC_GetCreditsTable]` + 1-byte `ret`) in `builder/patch_zccredit.py`, ensuring `mov eax, orig_table` executes properly when `zumacplxcredit.dll` is absent.
- **Missing Skulls When `zumaextrapath.dll` is Removed**:
  - Added Cave M (`va_cave_hole_bg_end`) at `STAGE2_HOLE_BG_END` (`0x0040727C`) and updated Cave L (`va_draw_static_board`) in `builder/patch_extrapath_stage2.py` so that when `ZEP_CheckHolePriority` is null, `FUN_00407250` executes its native hole rendering loop instead of jumping unconditionally to the function epilogue.
- **Stage 13 Banner Occlusion & Temple 5 Alpha Mask (`0x0043653A` Hook Site O & `_advtemple5.gif`)**:
  - Registered `alphamask="_advtemple5"` in `resources.xml` and `ZTK_OnRegisterResources` so `advtemple5.jpg` renders with clean alpha transparency instead of opaque black bounding boxes.
  - Added Site O (`0x0043653A`) with Cave O (`va_cave_o`) replacing `jl 0x00436781` (6 bytes). When `[MapScreen + 0x1B8] < 0` and Door 5 is selected, Cave O invokes `ZTK_DrawStage13Banner` on top of Temple 1 to render the authentic `STAGE 13` stone badge (`IMAGE_ADVSTAGE` + `"13"` in `FONT_MAIN14`), `"THE VOID"` in `FONT_TITLE32` (`#FFFFFF`), and `"THE PLACE OF NO ENDING"` in `FONT_BROWSER` (`#FFEA01`).
  - Automatically initializes selection to Door 5 upon entering Adventure mode as `DevTester` (`[MapScreen + 0x1B8] >= 12`), matching vanilla's behavior of selecting the highest unlocked stage.
- **Play Button Launch Dispatch for Stage 13 / Door 5 (`0x004334C0` Hook Site P)**:
  - Added Site P (`0x004334C0`) and Cave P (`va_cave_p`) in section `.ztk` (replacing 10 bytes: `mov eax, [edx + 0x160]` + `test eax, eax` + `jl 0x4334d9`), calling `ZTK_GetSelectedStage(MapScreen*)` so clicking PLAY with Door 5 selected launches Stage 13-1 (`space`).
  - When `zumatestingkit.dll` is absent, Cave P executes verbatim vanilla fallback logic, maintaining 100% graceful degradation.

---

## [0.3.0.3] - 2026-10-16

### Added
- **Priority-Aware Skull (Hole) Rendering Subsystem**:
  - Implemented dynamic priority tracking for all skulls (holes): each skull now inherits its rendering priority (`0..4`) from the terminal waypoint (`waypoint[count - 1].priority`) of the curve feeding into it (with multi-curve shared skulls adopting the maximum priority among feeding curves).
  - Implemented strict intra-priority layer ordering: within the same priority level `P`, elements are drawn in the order `Overlay (Cutout/Sprite, prio P)` -> `Skull (prio P)` -> `Balls (prio P)`. Same-priority cutouts and sprites no longer occlude skulls.
  - Seamless inter-priority occlusion: cutouts and sprites with higher priority (`prio > P`) naturally cover skulls with lower priority (`prio P`), while lower-priority elements (`prio < P`) render beneath them.
  - Full screen support: Priority-aware layering operates across gameplay (`Board::Draw`), board rendering, level preview/intro, and level start/completion transitions (`FUN_00407300`).
- **Dynamic Patcher Site Expansion**:
  - Added 4 new Stage 2 hook and write sites to `site_resolver.py` (`STAGE2_OVERLAY_DRAW`, `STAGE2_HOLE_BG_END`, `STAGE2_HOLE_DRAW_LOOP`, `STAGE2_STATIC_BOARD_DRAW`), expanding total resolved sites from 59 to 63 (57 total write sites).
  - All branch targets dynamically extracted via Capstone without hardcoded virtual addresses.
- **Sidecar Hole Storage Expansion**:
  - Expanded `ZepHoleData` in `zumaextrapath.dll` to support up to 32 hole priority entries across 16 round-robin instances to guarantee zero slot exhaustion across long gameplay sessions.
### Fixed
- **Credits Screen HoleMgr Buffer Overflow Crash**:
  - Fixed an Access Violation crash (`0xc0000005` at `0x004017A8`) occurring upon entering the Credits screen (e.g. by clicking the Main Menu UFO easter egg or completing the game).
  - Cause: In vanilla Zuma, `CreditsScreen` (`FUN_00430490`) allocated only `300` bytes (`0x12C`) for its internal `HoleMgr` instance used to render space starfield graphics (`images/nebula1`). With `HOLEMGR_MAX_HOLES` expanded to 10 in Stage 1, `HoleMgr`'s constructor initialized 10 hole objects (`0x2B4` bytes), overflowing the 300-byte allocation and writing into unmapped heap memory.
  - Fix: Added `STAGE1_HOLEMGR_CREDITS_ALLOC` write site (`0x004304E8`), expanding `CreditsScreen`'s `HoleMgr` heap allocation to `HOLEMGR_BUFFER_SIZE` (`0x308` / 776 bytes).
  - Expanded dynamic site resolver from 63 to 64 sites (58 total write sites).

---

## [0.3.0.2] - 2026-10-16

### Added
- **Adaptive Executable Staging in `build.bat`**:
  - Direct folder path ingestion: Users can specify either a direct executable path (`Zuma.exe`) or the parent directory containing the game (e.g., `"D:\...\Zuma800x600"`), with automatic handling of surrounding quotes and trailing slashes.
  - Automatic executable discovery: If a directory is specified, the builder dynamically locates and stages `Zuma.exe`, `Zuma800x600.exe`, or any available `*.exe` without producing corrupt directory metadata files.
- **Polite Compatibility Advisory & Centralized Failure Handling**:
  - Unified error handling across all 5 patch scripts (`patch_imports.py`, `patch_extracolor.py`, `patch_anim_hook.py`, `patch_extrapath.py`, `patch_extrapath_stage2.py`).
  - Added centralized `:PatchFailed` handler in `build.bat` displaying clear technical error details alongside a polite, non-coercive recommendation:
    `(RECOMMENDED: Zuma Deluxe v1.0.0.1 GameHouse / PopCap Retail)`.

### Changed
- **Eliminated Rigid Upfront Byte-Size and Hash Gatekeeping**:
  - Removed rigid `1,292,157` byte-size checks and upfront SHA-256 rejection. The builder now attempts dynamic AOB patching on any valid PE executable provided.
  - Verified 100% full patching compatibility with unpacked DRM-free binaries and widescreen community editions (`Zuma800x600.exe`, 1,290,240 bytes).
- **Eliminated Hardcoded Sibling Directory Sniffing**:
  - Removed automatic background scanning of arbitrary sibling folders (`..\Zuma Deluxe - Vanilla`, `Clean Assets`, `ProgramFiles`, etc.), ensuring explicit, predictable user-controlled input paths.

---

## [0.3.0.1] - 2026-10-15

### Fixed
- **Strict `levels.xml` Asset Resolution in `zumawebp.dll`**:
  - Eliminated automatic folder-to-`bg.webp` redirection in `resolve_webp_path`: previously, any level with `image="<level_id>"` (such as `image="spiral"`) was hijacked to load `bg.webp` if present in the level folder. The loader now strictly follows the declared attribute in `levels.xml`.
  - Removed blind `try_candidate` fallback in `find_bg_path`: non-WebP backgrounds (vanilla JPG/PNG assets) are no longer overridden at runtime by unreferenced `bg.webp` files.
  - Full backward compatibility: levels explicitly specifying `image="bg"` continue to load and animate `bg.webp` as intended.

---

## [0.3.0] - 2026-10-15

### Added
- **Dynamic AOB & Capstone Structural Signature Resolver (`site_resolver.py`)**:
  - Dynamically resolves all 59 engine sites (38 Stage 1, 15 Stage 2, 4 Engine Config symbols, 1 read reference, and 1 count function) from vanilla baseline using signature patterns and Capstone x86 operand inspection.
  - Completely eliminated brittle hardcoded virtual addresses.
- **Dynamic Engine Config v2 (`.zdata` @ +0x400)**:
  - Injected 52-byte runtime engine configuration passing engine RVAs (`Curve::Curve`, `CurveDesc::CurveDesc`, `std::string::assign`, `Curve::Init`, `op_new`, etc.), `sizeof(Curve)=0x84`, and dynamic `max_holes=10`.
  - Single Source of Truth architecture: constants shared directly between patcher and sidecar DLL.
  - Automatic fail-safe fallback to vanilla mode (3 holes, vanilla curves) if config is invalid or out of bounds.
- **10-Hole Skull & Multi-Path Subsystem**:
  - Unlocked `HoleMgr` proxy guards in `zumaextrapath.dll` to support up to 10 distinct skull endpoints.
  - Full visual rendering and independent mouth-opening animation for all 10 paths simultaneously.
- **5-Gate Strict Acceptance Test Suite (`test_aob_scan.py`)**:
  - Gate 1: Cryptographic SHA-256 hash validation across all 4 mod binaries.
  - Gate 2: Nominal VA assertions for all 59 sites.
  - Gate 3: Negative tamper and patched binary rejection tests.
  - Gate 4: Bidirectional byte-by-byte diff audit (proving exactly 263 modified bytes in `.text`, 0 unowned diffs).
  - Gate 5: Zero ghost sites, zero overlapping sites.

### Fixed
- **Definitive Resolution of Ball Waypoint Crash (PageHeap UAF / Out-of-Bounds)**:
  - Repointed `Ball::SetWayPoint` (`0x00401D20`) and `Ball::GetWayPoint` (`0x00401D40`) to dynamic sidecar implementations, eliminating hardcoded 3-curve bounds in the `Ball` struct.
- **Multi-Curve Loop Clamping & Crash Preventions**:
  - Clamped `TreasurePoint` node distance loop (`0x00413D0B` / `0x00413D48`) to `min(mNumCurves, 3)` via pure RX cave in `.zep2`, preventing heap overread beyond the fixed 3-element distance array.
  - Clamped `DescReset` loop (`0x00421BF7` / `0x00421C61`) to `min(mNumCurves, 3)` via `.zep2` cave (`va_clamp_ecx` & `va_clamp_eax`), preventing heap overwrite past `LevelDesc`.
  - Comprehensive audit of all 30+ curve-iterating loops in the engine.
- **Multi-Skull Visual Bug (Missing Skulls on Path 9 & 10)**:
  - Relieved hardcoded `num_holes < 3` and `h >= 3` checks in `zumaextrapath.dll`, allowing distinct curve endpoints to provision physical skull holes and render all skulls in multi-path levels (`spiral`).

---

## [0.2.0] - 2026-10-14

### Added
- **Dedicated 11-Color Sidecar (`zumaextracolor.dll`)**:
  - Implemented dynamic ball color progression across both Adventure and Gauntlet modes.
  - Adventure mode dynamically maps stage progression (4 up to 11 colors), while Gauntlet mode scales by rank (Rabbit: 4, Eagle: 6, Jaguar: 8, Sun God: 10/11).
  - Explicit `colors="X"` attributes in `levels.xml` cleanly override dynamic progression and propagate across all curve slots.
  - Runtime std::map tree walker dynamically extracts mod image assets (`IMAGE_<COLOR>_<KIND>`) directly from PopCap's resource manager without hardcoded pointers.
  - Implemented sentinel constructor patch in `CurveDesc` (`mNumColors = 0`) to distinguish explicit XML overrides from unassigned curves.
- **Pure RX `.zcol` Trampoline Architecture**:
  - Introduced `.zcol` pure executable section (Execute/Read) for trampoline stubs and IAT forwarding.
  - Eliminated raw `.text` padding code caves (formerly 0x4FD900 cave) and abolished all W+X (Writable + Executable) section flags.
  - Preserved `.rdata` read-only characteristics (`0x40000040`) and authentic PopCap DRM entry point `0x00589000`.
- **Clean 4-File Mod Distribution Model**:
  - Removed redundant commercial vanilla libraries (`zumares.dll`, `bass.dll`) from build output and prerequisite checks.
  - Distribution produces strictly the 4 modified files (`Zuma.exe`, `zumawebp.dll`, `zumaextrapath.dll`, `zumaextracolor.dll`).
- **PE Security & Integrity Audit Tool (`verify_pe.py`)**:
  - Validates section permissions (no W+X, `.rdata` read-only, `.zcol` pure RX), entry point authenticity, IAT integrity, and DLL export presence.

### Removed
- Removed legacy monolithic patcher `builder/build_mod_exe.py` (fully replaced by `builder/patch_extracolor.py` and `zumaextracolor.dll`).
- Removed obsolete `src/zumares.dll.helper.c` and `src/zumares.dll.def`.

---

## [0.1.1] - 2026-10-14

### Added
- **Smart WebP Asset Resolution**:
  - `zumawebp.dll` now automatically detects and loads `.webp` files even when referenced without file extensions in `levels.xml` (e.g., `image="bg"` and `<Sprite image="sprite" />` seamlessly resolve to `bg.webp` and `sprite.webp`).
- **Format Priority Hierarchy**:
  - Implemented strict format priority: if multiple image formats are present (`bg.webp`, `bg.png`, `bg.jpg`, `bg.bmp`, `bg.img`), WebP is always prioritized as #1.
  - Seamless fallback to Zuma's vanilla asset loader (`.jpg`, `.png`, `.gif`) if no matching WebP asset is located.

### Changed
- Relaxed string length constraints (`size < 1` instead of `size < 6`) in `Anim_LoadImage` to allow short asset names like `bg`.
- Removed hardcoded extension filtering in `Anim_LoadImage` and level memory scanner (`try_explicit_path`).

---

## [0.1.0] - 2026-10-13

Initial milestone release establishing the core binary modification framework engineered to power the upcoming **Zuma Compleluxe** total conversion mod.

### Added
- **Multi-Curve Architecture**:
  - Full support for up to 10 simultaneous ball paths per level (`curve` through `curve10`), overcoming the engine's hardcoded 3-curve limitation.
  - Rewritten Board curve array references across all engine game loops and transition routines for complete runtime stability.
- **Dynamic Skull Hole Subsystem**:
  - Expanded `HoleMgr` heap layout to `0x308` bytes (10 inline `Hole` objects + 7 extra curve maps, percentages, and aux values).
  - Proxy hooking for `HoleMgr::AddHole` (`0x00402860`), `HoleMgr::SetHolePercent` (`0x00402790`), and `HoleMgr::SetHoleSomething` (`0x00402810`) routed via `zumaextrapath.dll`.
  - Automatic hole reuse for curves ending at shared skull endpoints (distance threshold < 20 px).
  - Merged skull mouth opening percentage calculation (`max` across all curves feeding into the hole).
  - Dedicated staging reset synchronization (`ZEP_HoleReset`) ensuring clean level transitions.
- **11-Color Ball Extension**:
  - Custom palette definitions in `levels.xml` allowing levels with up to 11 distinct ball colors.
- **Animated WebP Backgrounds & Multi-Layer Sprites**:
  - `zumawebp.dll` sidecar utilizing `libwebp` to stream animated `bg.webp` backgrounds and dynamic sprite overlays.
  - Runtime hooks on `PreDraw` and `LoadImage` without unpacking `.pak` archives.
- **Automated Build Pipeline**:
  - `build_binary.bat`: One-click master builder detecting toolchains (MSVC / MinGW-w64).
  - Python-based PE injectors in `builder/` (`build_mod_exe.py`, `patch_anim_hook.py`, `patch_extrapath.py`, `patch_extrapath_stage2.py`).
- **Comprehensive Technical Documentation**:
  - Detailed audit notes, disassemblies, loop indexes, and struct memory maps in `docs/`.
  - Thorough legal disclaimers and licensing documentation in `LICENSE.md`.
- **Production Silent Mode**:
  - Defaulted all sidecar DLLs (`zumaextrapath.dll`, `zumawebp.dll`, `zumares.dll`, `bass.dll`) to silent mode, eliminating disk writes and log file clutter.
