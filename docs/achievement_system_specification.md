# ZuCompleluxe Achievement, Trophies & Rewards Engine Specification

This document describes the **implemented technical architecture** of `zumaachievement.dll` (`src/zumaachievement.c`, `src/zumaachievement.h`, `src/zumaachievement.def`, and `src/app/zc_ach_assets.c`) as shipped in **ZuCompleluxe** (Full Edition & Lite Edition, `ImageBase 0x64400000`).

For the 85-achievement design catalog, lore narrative, and progression roadmap, see [`docs/achievement_system_roadmap.md`](achievement_system_roadmap.md).

---

## 1. Overview & Rendering Model

| Property | Value |
|---|---|
| Sidecar Module | `zumaachievement.dll` (Full + Lite; omitted from `ZuLuxer`) |
| Fixed PE `ImageBase` | `0x64400000` (conflict-free across all 24 Full / 20 Lite modules) |
| Source Files | `src/zumaachievement.c`, `src/zumaachievement.h`, `src/zumaachievement.def`, `src/app/zc_ach_assets.c` |
| Achievements / Points | `85` achievements (`ZAC_TOTAL_ACHIEVEMENTS`), `48` icon slots (`ZAC_TOTAL_ICON_SLOTS`), `2,755` max Trophy Points (`ZAC_MAX_POINTS`) |
| Per-Achievement Tier Points (`k_tier_pts`) | `LOCKED = 0`, `BRONZE = 10`, `SILVER = 20`, `GOLD = 35`, `PLATINUM = 50`, `COSMIC = 60` |
| Mastery Tiers (`ZAC_GetMasteryTier()`) | `0` (0 unlocked, Stone), `1` (1-14, Bronze), `2` (15-34, Silver), `3` (35-59, Gold), `4` (60-84, Platinum), `5` (85/85, Cosmic) |
| Binary Compatibility | VC70 (PopCap `1.0.0.1`, GameHouse, RealArcade) + VC80 (PopCap `1.1`, Steam) via `src/zuma_hook_util.h` & `src/zuma_abi.h` |
| Zero-Failure Fallback | If unchecked in `zumadllchecker.dll` or omitted from `modules/`, `Zuma.exe` runs identically with zero crashes |

### Software Blitter Pipeline (No GLES 2.0 / D3D7 Pixel Shaders)

None of the achievement visual effects, animated frog skins, shockwaves, or toasts are ported to OpenGL ES 2.0 or Direct3D 7 pixel shaders:

- Every animated frog texture, procedural VFX canvas, sprite strip, glow ring, toast card, and Trophy Card is rendered **on the CPU** directly through SexyAppFramework `MemoryImage`/`DDImage` pixel buffers (`mBits`) and software blitters (accelerated on Android/Linux/macOS/iOS by NEON/SSE2 native runtime hooks in `compat/native_runtime/zc_native_blitter_inject.c`).
- OpenGL / OpenGL ES 2.0 is used **only at final framebuffer presentation** to draw the finished game canvas as a textured quad, so visuals remain identical across Windows (without requiring D3D7), Linux, macOS, Android, and iOS.

---

## 2. Real-Time Procedural Frog Skin Pipeline

The engine ships **6 Frog Idol Skins** (`REW_CAT_SKIN`, `equipped_skin = 0..5`) applied across 4 sprite slots:
- Slot `0`: `images/ach_frog_<name>` (body, coordinate offset `(0, 0)`)
- Slot `1`: `images/ach_frog_<name>_top` (head/crown, offset `(31, 12)`)
- Slot `2`: `images/ach_frog_<name>_tongue` (tongue, offset `(0, 0)`)
- Slot `3`: `images/ach_frog_<name>_eyeblink` (eyelids, offset `(25, 42)`)

| ID | Reward Key | Display Name | Unlock Requirement | Rendering Mode |
|---|---|---|---|---|
| `0` | `SKIN_DEFAULT` | Stone Frog (Classic) | Default | Static retail PopCap idol |
| `1` | `SKIN_EMERALD` | Emerald Jade Frog | 20 Achievements or Temple 3 clear | Static jade texture |
| `2` | `SKIN_OBSIDIAN` | Obsidian Mirror Frog | Temple 4 clear or all Gap trophies | Static obsidian/magma texture |
| `3` | `SKIN_SUNGOD` | Golden Sun God Frog | Pantheon of the Sun (all SG maps) | Static radiant gold texture |
| `4` | `SKIN_COSMIC` | Cosmic Nebula Frog | Immortal Stone Frog or `13-8 Neptune` | **Real-time procedural CPU (~15 Hz)** |
| `5` | `SKIN_PRISMATIC` | Prismatic Compleluxe | Unlock `85/85` Achievements | **Real-time procedural CPU (~15 Hz)** |

### How Prismatic & Cosmic Animations Work

Neither `SKIN_PRISMATIC` nor `SKIN_COSMIC` uses pre-rendered frame strips or GPU shaders. Each starts from a single static base texture cached in `ZacPrismBase`:

```c
typedef struct {
    uint32_t off;         /* Linear pixel index into MemoryImage::mBits */
    uint16_t bx, by;      /* Unified frog-space coordinates (slot offset applied) */
    uint8_t  r, g, b, lum, a_hi;
    uint8_t  star_flag;
    uint16_t star_phase;
} ZacAnimPx;

typedef struct {
    uint32_t  *argb;      /* Clean immutable backup of base texture */
    ZacAnimPx *active_px; /* Prefiltered opaque non-eye pixels above min_lum */
    int        active_count;
    int        w, h;
} ZacPrismBase;
```

- `build_anim_px_table()` scans the base texture once, skipping transparent pixels (`alpha == 0`), dark pixels below `min_lum` (`34` for Prismatic, `24` for Cosmic), and frog eyeball pixels on slots `0` and `1` (`is_frog_eyeball_px(bx, by)`). Luminance is integer Rec.601: `(r * 77 + g * 150 + b * 29) >> 8`.
- **Prismatic Frog (`update_prismatic_frog_textures`)**:
  - Throttled to `66 ms` (~15 Hz, full 360-degree rainbow cycle every ~2.56 s).
  - Time phase: `t_off = (now * 100u) / 1000u`.
  - Diagonal rainbow LUT lookup per active pixel: `idx = (t_off + ((bx + by) * 2)) & 255u` into `g_rainbow_lut[256][3]`.
  - Luma-preserving tint (`ir = (lum * (104 + ((pr * 210) >> 8))) >> 8`, plus `g`/`b`) with subtle `+18` sinusoidal sheen when `g_sin_lut[(idx * 2 + 64) & 255] > 96`.
  - Preserves bright highlights via attenuated blend factor: `mix = (lum > 208) ? (196 - ((lum - 208) * 81) / 47) : 196`.
  - Writes directly to `bits[ap->off]` and calls `zhu_img_bits_changed(img)` (`BitsChanged()`).
- **Cosmic Frog (`update_cosmic_frog_textures`)**:
  - Throttled to `66 ms` (~15 Hz).
  - Dual counter-drifting nebula waves (`t1 = (now * 78u) / 1000u`, `t2 = (now * 118u) / 1000u`, `tw_base = now / 24u`):
    - `w1 = g_sin_lut[((bx * 2 + by * 2) + t1) & 255u]`
    - `w2 = g_sin_lut[((bx * 3 - by * 2) - t2) & 255u]`
    - `cidx = (t1 + (((bx + by) * 3) >> 1) + (w1 >> 1) + (w2 >> 2)) & 255u`
  - Samples `g_cosmic_lut[cidx][0..2]`, overlays twinkling embedded stars (`star_flag`, `star_phase`) on slots `0` and `1`, writes to `mBits`, and calls `zhu_img_bits_changed(img)`.
- **3-D Visual Acceleration Toggle Integration**:
  - `sync_visual3d_state()` queries `ZEO_IsVisual3DEnabled()` from `zumaextraoption.dll`.
  - When `Visual3D` transitions `1 -> 0`, `restore_static_animated_frogs()` restores `g_cosmic_base[slot].argb` / `g_prism_base[slot].argb` back into `mBits` and calls `BitsChanged()`, and `clear_vfx_pools(0)` clears all active particles.

---

## 3. VFX System (7 Toggleable Rewards, 6 Baked Canvases & Optional Strips)

All 7 VFX rewards (`REW_CAT_VFX`) are independently toggleable via bitmask `equipped_vfx`:

| Bit | Reward Key | Label | Unlock Condition | Role |
|---|---|---|---|---|
| `1` | `VFX_LASER` | `ACC LASER` | 30x Chain or 100% Accuracy | Raycast-stopped golden/cyan aim beam |
| `2` | `VFX_BOMB` | `NOVA BOMB` | Demolition Frog or Sun God 8+ | Triple shockwave & solar ray bomb blast |
| `4` | `VFX_POP` | `SOLAR POP` | 5x Combo or 25 Achievements | Color-matched crystalline shard burst on match |
| `8` | `VFX_COMBO` | `AURA WAVE` | Triple Gap or 7x Combo | Expanding gold/cyan wave on Combo & Gap |
| `16` | `VFX_TRAIL` | `COMET TAIL` | Quad Gap or 500 lifetime Gaps | Luminous fading mote tail behind shots |
| `32` | `VFX_PATH_START` | `SOLAR PATH` | Tri-Track Conductor or 15 Achievements | Solar comet conduit trail on path intro & danger zone |
| `64` | `VFX_END_TRAIL` | `SKULL TRAIL` | Max Trail Jackpot or 35 Achievements | Radiant tribute ribbon & skull burst on win |

### 6 Procedural CPU-Baked VFX Canvases (`bake_vfx_procedural_textures`)

Allocated once via `load_sexy_image_stem(app, "images\\ach_frog_sungod")` (verifying 6 distinct `Image*` instances) and overwritten pixel-by-pixel with straight-alpha (`mForcedMode = 1`, `mHasTrans = 1`, `mHasAlpha = 1`) procedural shapes:

| Canvas Slot | Global Pointer | Procedural Shape |
|---|---|---|
| `0` | `g_img_vfx_shockring` | Triple-Gaussian concentric shockwave ring (`rn = 0.78, 0.76, 0.56`) |
| `1` | `g_img_vfx_mandala` | Aztec 12-ray solar mandala (`pow(0.5 + 0.5*cos(12*ang), 5)`) + inner ring + core star |
| `2` | `g_img_vfx_bloom` | Smooth dual-Gaussian radial core bloom with outer edge fade |
| `3` | `g_img_vfx_star` | 8-point anti-aliased Mayan Celestial Starburst (cardinal + diagonal spikes + halo) |
| `4` | `g_img_vfx_puff` | 6-lobe FBM volumetric cloud/smoke/fireball puff with grayscale self-shading (`0.78..1.0`) |
| `5` | `g_img_vfx_flare` | 14-tongue jagged asymmetric radial blast flare (4-harmonic angular wave) |

### 7 Optional Custom Sprite Strip Overrides (`ensure_vfx_strips_loaded`)

When present in `images/`, these square-frame sprite strips override procedural canvases for the corresponding VFX (horizontal or vertical orientation auto-detected):
- `ach_vfx_bomb`, `ach_vfx_combo`, `ach_vfx_pop`, `ach_vfx_trail`, `ach_vfx_laser`, `ach_vfx_path_start`, `ach_vfx_end_trail`

### Priority-Tagged Path Conduits & Idle Overhead Guard

- Pools: `g_path_trails[12]` (`ZAC_MAX_PATH_TRAILS`, up to `256` points / `64` milestones per emitter), `g_pri_sparks[320]` (`ZAC_MAX_PRI_SPARKS`), `g_pri_rings[48]` (`ZAC_MAX_PRI_RINGS`).
- Synchronized with `Board` state offset `0xC8 + zuma_abi_widget_bias()` (`4 = LEVEL_BEGIN`, `1 = PLAYING`, `2 = LOSING`, `3 = WINNING`).
- **`v0.9.3` Performance Guard**: `clear_path_trail_kind()` checks `.active != 0` before zeroing any slot and exits early when `g_pri_vfx_dirty == 0`; `sync_path_trails_with_board_state()` caches `(g_last_sync_board, g_last_sync_bstate)` so idle gameplay ticks perform zero `IsBadReadPtr` calls and zero 64 KB pool `memset` sweeps.

---

## 4. Titles, Mutators, Perk & Trophy Card Export

### 5 Dynamic Player Titles (`REW_CAT_TITLE`, `ZAC_DrawStyledWelcomeText`)

| Value | Reward Key | Label | Unlock | Welcome Text Effect |
|---|---|---|---|---|
| `1` | `TITLE_SEEKER` | `SEEKER` | 10 Achievements | Bronze carved Welcome title & trim |
| `2` | `TITLE_PIERCER` | `PIERCER` | 25 Achievements | Silver animated glint sweep |
| `3` | `TITLE_PRIEST` | `PRIEST` | 45 Achievements | Gold pulsing wave aura |
| `4` | `TITLE_CHAMP` | `CHAMPION` | 65 Achievements | Platinum cyan wave + star glints |
| `5` | `TITLE_SUPREME` | `SUPREME` | 85/85 Achievements | Cosmic rainbow wave + Sun God Crown |

### 3 Gameplay Mutators (`REW_CAT_MUTATOR`, `mutator_mask`) & 1 Perk (`REW_CAT_PERK`, `perk_mask`)

| Category | Bit | Reward Key | Label | Unlock | Effect |
|---|---|---|---|---|---|
| Mutator | `1` | `MUT_CHAOS12` | `12-COLOR` | Win 12-color level deathless | Forces 12 sphere hues on any map when `zumaextracolor.dll` is loaded (`ZAC_IsChaos12Active()`) |
| Mutator | `2` | `MUT_IRONFROG` | `IRON FROG` | Complete a Temple deathless | One-hit challenge (lives capped at 1) |
| Mutator | `4` | `MUT_GLYPHS` | `GOLD GLYPH` | Sight of Ancients + 40 trophies | Aztec gold gleam on `zumacolorblind.dll` symbols (`ZAC_IsGoldenGlyphsActive()`) |
| Perk | `1` | `PERK_CURSOR` | `AZTEC CURS` | Collect 100 Golden Coins | 32x32 sculpted gold & emerald ARGB cursor (`ZAC_GetCustomCursor()`) |

### Trophy Card & 1200x675 JPG Export (`export_trophy_card_jpg_dialog`)

- Clicking **CARD** on `RewardsScreen` opens `ZAC_MODAL_CARD`, displaying the active profile's mastery tier, top 8 achievements, and completion counters.
- Exporting renders a **`1200x675` RGB JPEG** (quality `92`) via built-in `zac_write_jpeg_rgb()` (no external JPEG dependency required inside the DLL) and prompts for destination via `comdlg32.dll!GetSaveFileNameA` (default filename: `trophy_card_<profile>.jpg`).
- On non-Windows hosts (`compat/native_runtime/zc_win32_native.c`), `GetSaveFileNameA` bridges directly to native save dialogs (Android SAF `ACTION_CREATE_DOCUMENT`, iOS `UIDocumentPickerViewController`, desktop Linux/macOS dialogs).

---

## 5. Pure-Retail Procedural UI Asset Synthesizer (`src/app/zc_ach_assets.c`)

`zumaachievement.dll` contains **zero embedded copyright bitmap images and zero Win32 dependencies** inside `zc_ach_assets.c`. All **9 UI texture targets** are synthesized at runtime directly from retail 2003 *Zuma Deluxe* assets using zlib / `zc_tiny_inflate.h` SoA donor-patch recipes (`zc_ach_recipes.h`):

- **Targets**: `TGT_ACH_BG`, `TGT_REW_BG`, `TGT_BTN_REW`, `TGT_BTN_CARD`, `TGT_TROPHIES`, `TGT_ICONS_40`, `TGT_REW_ICONS_40`, `TGT_CARD_TROPHIES`, `TGT_FROG_SKINS`.
- **RGB Donors (33 retail files)**: `images/helpback.jpg`, `images/helpfront.jpg`, `images/mmscreen.jpg`, `images/advtemple1..4.jpg`, `images/advdoor1A.jpg`, `images/advdoor4A.jpg`, `images/dialogbox.jpg`, `images/Gaunt*Button.jpg`, `images/adv*button.jpg`, `images/MenuButton.jpg`, `images/DialogButton.jpg`, `images/mm*BUTTON.jpg`, `images/GodHead.gif`, `images/COIN.gif`, `images/baBall{Yellow,White,Blue,Purple,Red,Green}.gif`, `fonts/NativeAlien48.gif`, `fonts/NativeAlienExtended18.gif`, `images/SMALLFROGonPAD.gif`.
- **Alpha Donors (20 retail masks)**: `images/_Gaunt*Button.gif`, `images/_adv*button.gif`, `images/_Menubutton.gif`, `images/_Dialogbutton.gif`, `images/_gaunt{practice,survival}button.gif`, `images/_advtemple1..4.gif`, `images/_GodHead.gif`, `images/_ballalpha.gif`, `images/_COIN.gif`, `images/_mmhat.gif`, `images/_SMALLFROGonPAD.gif`, `images/_mmQUITBUTTON.gif`, `images/_mmOPTIONSBUTTON.gif`.

---

## 6. Runtime Hooks, Public C API & Sibling Integration

### Public Exports (`src/zumaachievement.def` / `src/zumaachievement.h`, 15 functions)

| Export | Signature | Description |
|---|---|---|
| `ZAC_IsActive` | `int __cdecl (void)` | Returns `1` when active |
| `ZAC_GetUnlockedCount` | `int __cdecl (void)` | Unlocked achievements for active profile (`0..85`) |
| `ZAC_GetTotalPoints` | `int __cdecl (void)` | Total Trophy Points (`0..2755`) |
| `ZAC_GetMasteryTier` | `int __cdecl (void)` | Mastery tier (`0..5`: Stone/Bronze/Silver/Gold/Platinum/Cosmic) |
| `ZAC_NotifyEvent` | `void __cdecl (const char *event_id, int value)` | External event hook (`"portal_kill"`, `"credits_watch"`, `"gap_shot"`, `"bomb_kill"`, etc.) |
| `ZAC_OpenScreen` | `void __cdecl (int mode)` | `0=Close`, `1=Achievements`, `2=Rewards` |
| `ZAC_ReloadLayout` | `int __cdecl (void)` | Hot-reloads `properties/layout.xml` sections |
| `ZAC_IsModalOpen` | `int __cdecl (void)` | Non-zero while Achievements/Rewards/Card modal is open |
| `ZAC_GetActiveBackdrop` | `void *__cdecl (void)` | Active modal backdrop `Image*` (or `NULL`) |
| `ZAC_HasActiveToast` | `int __cdecl (void)` | Returns `1` while a toast is queued/visible |
| `ZAC_DrawGlobalToast` | `void __cdecl (void *g)` | Draws toast in root full-framebuffer coordinates (`0..W`, `0..H`) |
| `ZAC_DrawStyledWelcomeText` | `int __cdecl (void *g, const void *msvc_str, int x, int y)` | Renders styled/animated MainMenu Welcome text (`1` if handled) |
| `ZAC_GetCustomCursor` | `void *__cdecl (int cursor_num)` | Returns cached 32x32 ARGB `HCURSOR` when `PERK_CURSOR` equipped |
| `ZAC_IsChaos12Active` | `int __cdecl (void)` | `1` when `MUT_CHAOS12` active and `zumaextracolor.dll` loaded |
| `ZAC_IsGoldenGlyphsActive` | `int __cdecl (void)` | `1` when `MUT_GLYPHS` unlocked & equipped |

### `Zuma.exe` AOB Trampoline Hooks

Installed dynamically via `zhu_install_trampoline()` (zero hardcoded VAs):
- **Loader & Assets**: `ResourceManager::GetNumResources`, `ZumaApp::LoadingThreadProc`, `ImageLib::GetImage(ZAC)` (`ZAC_LOADER_EXTRA_STEPS = 25`).
- **Rendering & UI**: `WidgetManager::DrawScreen`, `Gun::Draw`, `Gun::DrawScaled`, `Ball::DrawExploding`, `Board::DrawBullets`, `CurveMgr::DrawPathSparkles`, `SparkleMgr::AddExplosion`, `OptionsDialog::{Ctor,Dtor,AddMgr,RemMgr,Resize,ButtonDepress}` (`ZAC_OPT_ACH_BTN_ID = 9001`).
- **Gameplay & Profile Tracking**: `CurveMgr::DoScore`, `CurveMgr::StartExplodeBall`, `CurveMgr::DoLevelEndBonus`, `Board::ActivatePower`, `Board::DoLevelUp`, `Board::DoLoseLife`, `Board::ResetInARow`, `Gun::Fire`, `UserProfile::DeleteUserFiles`.

### Optional Sibling Sidecar Queries (`GetModuleHandleA` + `GetProcAddress`)
- `zumaextraoption.dll!ZEO_IsVisual3DEnabled` — disables animated frog updates & extra VFX when `Visual3D=0`.
- `zumacolorblind.dll!ZCB_IsEnabled` — tracks `ENG_COLORBLIND_STAGE` and enables Golden Glyphs overlay.
- `zumatestingkit.dll!ZTK_IsDevTesterActive` — activates volatile `DevTester` 85/85 RAM session.
- `zumadllchecker.dll!ZDC_IsModuleEnabled` — respects user toggle state in pre-launch checker.

---

## 7. Persistence Format & DevTester Isolation

- **File path**: `userdata/achievements_u<profile_id>.dat` (automatic migration from legacy name-based `achievements_<profile>.dat` and `ZacSaveFileV1`).
- **Header & Integrity**: `magic = 0x4843415Au` (`'ZACH'`), `version = 2u` (`ZAC_SAVE_VER`; v1 = `1u`), trailing CRC-32 (`crc32`).
- **Binary Layout (`ZacSaveFile`, v2)**:
  - `uint32_t magic`, `uint32_t version`
  - `uint8_t unlocked[85]`
  - `uint32_t unlock_ts[85]`
  - `uint32_t counters[32]`
  - `int32_t equipped_skin`, `int32_t equipped_vfx`, `int32_t equipped_title`
  - `uint32_t mutator_mask`, `uint32_t perk_mask`
  - `uint32_t climax_mask`, `uint32_t planet_mask`
  - `uint16_t gaunt_count`, `ZacGauntMapRec gaunt_maps[64]` (`ZAC_MAX_GAUNT_RECS`)
  - `uint32_t crc32`
- **Volatile `DevTester` Mode**: When `ZTK_IsDevTesterActive()` returns non-zero, `cur_save()` points to in-memory `g_dev_save` (85/85 unlocked, toast spam suppressed). Disk saves are **never** written or altered while `g_is_dev_mode == 1`.

---

## 8. Declarative Layout Configuration (`properties/layout.xml`)

Verified elements parsed by `zumaachievement.c` (with `assets/full-game/properties/layout.xml` defaults):

```xml
<MainMenu>
    <TrophiesBtn x="15" y="405" w="180" h="270" visible="true" />
</MainMenu>

<AchievementsScreen space="640x480">
    <BackButton x="8" y="2" w="93" h="33" visible="true" />
    <RewardsButton x="539" y="2" w="93" h="33" visible="true" />
    <ProgressBar x="46" y="64" w="548" h="22" visible="true" />
    <ContentMask enabled="true" />
    <Viewport x="15" y="86" w="609" h="376" />
    <Scrollbar x="604" y="92" w="8" h="346" visible="true" />
    <Grid x="30" w="562" columns="2" colGap="18" topPad="16" bottomPad="16" rowGap="16"
          itemH="60" iconSize="40" frameSize="44" pipSize="8" pipGap="2" pipOffsetY="4"
          textOffsetX="52" titleScale="0.94" descScale="0.92" badgeScale="0.85"
          titleDy="-1" desc1Dy="16" desc2Dy="29" badgeDy="49" dividerDy="8" />
    <Toast w="210" h="36" marginX="10" topY="34" bottomY="434"
           adaptiveMode="quadrant" lockOnSpawn="true" idleAlpha="0.45" hoverAlpha="1.0"
           closeBtn="true" pauseOnHover="true" durationMs="4000" visible="true" />
</AchievementsScreen>

<RewardsScreen space="640x480">
    <BackButton x="8" y="2" w="93" h="33" visible="true" />
    <CardButton x="539" y="2" w="93" h="33" visible="true" />
    <ProgressBar x="46" y="64" w="548" h="22" visible="true" />
    <ContentMask enabled="true" />
    <Viewport x="15" y="86" w="609" h="376" />
    <Scrollbar x="604" y="92" w="8" h="346" visible="true" />
    <Grid x="30" w="562" columns="2" colGap="18" topPad="16" bottomPad="16" rowGap="14"
          itemH="62" iconSize="40" frameSize="44" textOffsetX="52" />
    <Shelf x="28" w="564" maxPerRow="6" tileW="87" tileH="78" tileGap="8"
           headerH="18" sectionGap="10" topPad="8" bottomPad="10"
           iconSize="40" frameSize="44" detailBarH="52" />
</RewardsScreen>
```

Call `ZAC_ReloadLayout()` to apply edits at runtime without restarting the game.
