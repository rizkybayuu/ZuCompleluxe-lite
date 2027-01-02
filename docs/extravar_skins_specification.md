# ExtraVar & Per-Skin `<Graphics>` Variables Specification (`zumaextraskin.dll`)

`zumaextraskin.dll` enables parameterized **level variants (skins)** inside `levels/levels.xml`. Starting with the `v0.8.3` design, skins can conditionally override not only `<Sprite>`, `<Cutout>`, `<BackgroundAlpha>`, and `<TreasurePoint>` layers, **but also nearly every `<Graphics>` attribute** — including `dispname`, frog coordinates (`gx`/`gy` exposed cleanly as `<Frog x="..." y="..." />`), background image, custom asset directory, curve paths (`curve`..`curve10`), skull rotation, curve/background styling, and generic fallback attributes via `<Var>`.

---

## 1. Strict Optionality Guarantee

This system is **100% optional** and **100% backward-compatible**:

- **Single-variant maps (standard)**: If a `<Graphics>` block only needs **one** configuration, keep writing standard attributes directly on `<Graphics>` — no `<Variant>`, `<DispName>`, `<Frog>`, or `when="..."` tags are required.
- **Multi-variant maps (`> 1` variant/skin)**: Introduce `<Variant>` and conditional override tags (`when="..."`) **only** for the attributes that should change between skins. Any attribute you omit continues to inherit the base value from `<Graphics>`.
- **Zero overhead for legacy XML**: Existing `levels.xml` files without conditional tags behave identically to vanilla Zuma Deluxe.
- **Parser safety**: All tags listed below are whitelisted by `zumaextraskin.dll`'s `LevelParser` skip hook (VC70 & VC80), so Zuma never throws an `"Invalid Section"` error.

---

## 2. Conditional `when="..."` Expression Syntax

Every override tag supports an optional `when` attribute:

| Expression | Meaning |
|---|---|
| *(omitted or empty)* | Always applies across all variants (acts as a base rule). |
| `when="storm"` | Applies only when the active variant ID is `storm`. |
| `when="night,storm"` or `when="night\|storm"` | Logical **OR**: applies when the active variant is either `night` or `storm`. |
| `when="!day"` | Logical **NOT**: applies to every variant **except** `day`. |
| `when="default"` or `when="none"` or `when="all"` | Treated as always matching / base default. |

Variant IDs are matched case-insensitively and normalized to lowercase. When a tag mentions a variant ID inside `when="..."` (e.g. `when="storm"`), `zumaextraskin.dll` automatically registers that variant if it was not already listed via `<Variant>` or `vars="..."`.

---

## 3. Complete Tag & Attribute Reference

### 3.1 Named Per-Skin Variable Tags (inside `<Graphics>`)

| Original `<Graphics>` Attribute | ExtraVar Tag | Attributes | Purpose |
|---|---|---|---|
| `gx`, `gy` | `<Frog />` | `x`, `y`, `when` | Exposes frog shooter coordinates as a single structured `frog` (`x`, `y`) tag. You may specify `x` only, `y` only, or both. |
| `dispname` | `<DispName />` | `value` *(alias: `dispname`)*, `when` | Overrides the **in-game level display name** (`LevelDesc+0x20`) without colliding with `<Variant dispname="...">` (which labels the Gauntlet skin button). |
| `image` | `<Image />` | `value` *(alias: `image`)*, `when` | Overrides the background image path (`LevelDesc+0x3C`). Resolved with the active `dir` override (if any) and `zumacustompath.dll`. |
| `dir` *(custom path)* | `<Dir />` | `value` *(alias: `dir`)*, `when` | Overrides the base asset directory used when resolving relative `image` and `curve` paths for the active skin. |
| `curve`, `curve2`..`curve10` | `<Curve />` | `index` (`1..10`, default `1`), `value` *(alias: `curve`)*, `skullrot`, `when` | Overrides curve `.dat` path for slot `index` (`1..3` in `LevelDesc`, `4..10` via `zumaextracurve.dll` dynamic interop). Optionally overrides `skullrot` for that curve at the same time. |
| `skullrot` | `<SkullRot />` | `value` *(alias: `rot`)*, `index` (`1..10` or `all`, default `1`), `when` | Overrides skull angle (degrees) without replacing the curve `.dat` file. |
| `drawcurve`, `drawtunnels`, `destroyall`, `curvecolor`, `bgcolor` | `<CurveStyle />` | `index` (`all` or `1..3`, default `all`), `drawcurve`, `drawtunnels`, `destroyall`, `curvecolor`, `bgcolor`, `when` | Groups curve rendering & background color parameters (`true`/`false`/`1`/`0`, hex `0xRRGGBB` or `#RRGGBB`). Only attributes explicitly provided are overridden. |
| Any attribute (future-proof fallback) | `<Var />` | `name`, `value`, `index` *(optional)*, `when` | Generic key/value fallback supporting: `dispname`, `leveldispname`, `image`, `dir`, `frog` (`"x,y"`), `gx`, `gy`, `bgcolor`, `curvecolor`, `drawcurve`, `drawtunnels`, `destroyall`, `skullrot`, `curve`, `curve1..curve10`, `firespeed`, `reloaddelay`, `difficulty`, `huerot`, `treasurefreq`, `partime`, `space`. |

> **Note on `id`:** The `<Graphics id="...">` attribute is intentionally **immutable** per skin because it serves as the map's primary key for `StageProgression`, `userdata/variants.ini` unlocks, and `LevelDesc` binding.

### 3.2 Shorthand Attributes Directly on `<Variant />`

For compact single-line variant declarations, you can also attach overrides directly as attributes on `<Variant>`:

- **Core variant metadata**:
  - `id="..."` — variant identifier (`""` or `"default"` for base variant).
  - `dispname="..."` — **Gauntlet skin button label** (e.g., `"Storm"`).
  - `thumbnail="..."` — optional thumbnail image override for Gauntlet selection.
- **Optional shorthand overrides** (same effect as child tags):
  - `leveldispname`, `image`, `dir`, `frog="x,y"`, `gx`, `gy`, `curve`, `curve2..curve10`, `skullrot`, `drawcurve`, `drawtunnels`, `destroyall`, `curvecolor`, `bgcolor`, `firespeed`, `reloaddelay`, `difficulty`, `huerot`, `treasurefreq`, `partime`, `space`.

```xml
<Variant id="storm" dispname="Storm" leveldispname="Spiral of Tempest"
         image="spiral_storm" frog="610,360" skullrot="45" bgcolor="0x0A1020" />
```

### 3.3 Conditional Visual / Gameplay Child Tags (Existing)

These tags continue to be filtered per variant in `LevelDesc` lists:

- `<Sprite ... when="..." />` (`LevelDesc+0x7C`)
- `<Cutout ... when="..." />` (`LevelDesc+0x7C`)
- `<BackgroundAlpha ... when="..." />` (`LevelDesc+0x88`)
- `<TreasurePoint ... when="..." />` (`LevelDesc+0x94`)

---

## 4. Resolution Priority Rules

When `Board::SetupLevelDesc` builds a level for active variant `V`, `zumaextraskin.dll` resolves every field in this exact order (later steps override earlier steps):

1. **Base `<Graphics>` attributes** — parsed natively by Zuma Deluxe.
2. **Matching conditional child tags** (`<Frog>`, `<DispName>`, `<Image>`, `<Dir>`, `<Curve>`, `<SkullRot>`, `<CurveStyle>`, `<Var>`) whose `when="..."` matches `V` (evaluated top-to-bottom; lower lines override higher lines).
3. **Explicit `<Variant id="V" ... />` shorthand attributes** — highest priority.

---

## 5. Real-World Examples

### Example A — Standard Single-Variant Map (No ExtraVar Needed)

If a map only has one look, leave `<Graphics>` completely standard:

```xml
<Graphics id="spiralbgv23" curve="spiral" image="spiral" dispname="Spiral of Nerfetari" gx="327" gy="233">
    <TreasurePoint x="574" y="403" dist1="0" />
    <TreasurePoint x="75" y="400" dist1="30" />
    <TreasurePoint x="71" y="93" dist1="40" />
</Graphics>
```

### Example B — Minimal Multi-Var `<DispName>` Override

When you want the level title itself to change for a specific skin (for example, `storm`), move or override `dispname` using `<DispName>`:

```xml
<Graphics id="spiralbgv23" curve="spiral" image="spiral" dispname="Spiral of Nerfetari" gx="327" gy="233">
    <DispName value="Spiral of Tempest" when="storm" />
    <TreasurePoint x="574" y="403" dist1="0" />
    <TreasurePoint x="75" y="400" dist1="30" />
    <TreasurePoint x="71" y="93" dist1="40" />
</Graphics>
```

- On `default`: in-game name stays `"Spiral of Nerfetari"`.
- On `storm`: in-game name becomes `"Spiral of Tempest"`.

### Example C — Complete Full `<Graphics>` Multi-Skin Example

This complete real-world example demonstrates **every** ExtraVar feature working together across four skins (`day`, `sunset`, `night`, `storm`):

```xml
<Graphics id="spiralbgv23" image="spiral" curve="spiral" dispname="Spiral of Nerfetari" gx="327" gy="233" skullrot="0">
    <!-- 1. Declare skin labels (dispname here is the Gauntlet SKIN button label, NOT the level name) -->
    <Variant id="day"    dispname="Day" />
    <Variant id="sunset" dispname="Sunset" />
    <Variant id="night"  dispname="Night"  thumbnail="spiral_night_thumb" />
    <Variant id="storm"  dispname="Storm"  thumbnail="spiral_storm_thumb" />

    <!-- 2. Level display name per skin -->
    <DispName value="Spiral of Nerfetari" when="day" />
    <DispName value="Dusk of Nerfetari"   when="sunset" />
    <DispName value="Eclipse of Set"      when="night" />
    <DispName value="Spiral of Tempest"   when="storm" />

    <!-- 3. Frog coordinates (gx/gy unified into <Frog x="" y="" />) -->
    <Frog x="327" y="233" when="!storm" />
    <Frog x="340" y="248" when="storm" />

    <!-- 4. Optional alternate background image & custom asset directory -->
    <Dir   value="spiral_storm_assets" when="storm" />
    <Image value="spiral_night"        when="night" />
    <Image value="spiral_storm"        when="storm" />

    <!-- 5. Alternate curve path (index 1..10) & skull rotation -->
    <Curve    index="1" value="spiral_alt" skullrot="180" when="storm" />
    <SkullRot index="all" value="90" when="night" />

    <!-- 6. Curve & background styling -->
    <CurveStyle index="all" drawcurve="true" drawtunnels="true" curvecolor="0xFF6600" bgcolor="0x1B0F0A" when="sunset" />
    <CurveStyle index="all" drawcurve="true" drawtunnels="true" curvecolor="0x33CCFF" bgcolor="0x050914" when="night,storm" />

    <!-- 7. Generic fallback for any additional <Graphics> / gameplay parameter -->
    <Var name="firespeed" value="1.15" when="storm" />
    <Var name="partime"   value="240"  when="storm" />

    <!-- 8. Conditional overlays & treasures -->
    <BackgroundAlpha image="quake1" x="0" y="0" vx="-1" vy="-1" when="storm" />
    <Sprite pri="1"  image="sprite1"   x="0" y="0" />
    <Sprite pri="10" image="sunset"    x="0" y="0" blend="hard_light" when="sunset" />
    <Sprite pri="10" image="moonlight" x="0" y="0" blend="hard_light" when="night" />
    <Sprite pri="11" image="storm_des" x="0" y="0" blend="color"      when="storm" />
    <Sprite pri="12" image="storm_lit" x="0" y="0" blend="hard_light" when="storm" />

    <TreasurePoint x="574" y="403" dist1="0" />
    <TreasurePoint x="75"  y="400" dist1="30" when="!storm" />
    <TreasurePoint x="71"  y="93"  dist1="40" />
</Graphics>
```

---

## 6. Binding Variants in `<StageProgression>` & Unlocking in Gauntlet

- **Adventure mode**: assign a variant per stage slot with `var1`..`var13` matching `stage1`..`stage13`:
  ```xml
  <StageProgression stage1="spiralbgv23,claw" var1="day,default"
                    stage2="spiralbgv23,claw" var2="storm,night" />
  ```
- **Gauntlet unlock persistence**: reaching a variant in Adventure records it in `userdata/variants.ini` for the active profile. The `DevTester` profile automatically unlocks all declared variants.
- **Multi-curve interop (`zumaextracurve.dll`)**: extra curves `curve4`..`curve10` dynamically query `ZEV_GetCurveOverride`, `ZEV_GetDirOverride`, and `ZEV_GetSkullRotOverride` from `zumaextraskin.dll` (zero static DLL imports).

---

## 7. Verified `LevelDesc` (`0x220` bytes) Memory Map

| Offset | Type | XML Attribute(s) |
|---|---|---|
| `+0x04` | `std::string` | `id` *(immutable)* |
| `+0x20` | `std::string` | `dispname` (`<DispName>`) |
| `+0x3C` | `std::string` | `image` (`<Image>`) |
| `+0x58` | `float` | `firespeed` |
| `+0x5C` | `int32_t` | `reloaddelay` |
| `+0x60` | `int32_t` | `gx` (`<Frog x="...">`) |
| `+0x64` | `int32_t` | `gy` (`<Frog y="...">`) |
| `+0x68` | `uint32_t` | `bgcolor` (`<CurveStyle bgcolor="...">`) |
| `+0x6C` | `int32_t` | `difficulty` |
| `+0x70` | `int32_t` | `huerot` |
| `+0x74` | `int32_t` | `treasurefreq` |
| `+0x78` | `int32_t` | `partime` |
| `+0x7C` | `std::list` | `<Sprite>` / `<Cutout>` |
| `+0x88` | `std::list` | `<BackgroundAlpha>` |
| `+0x94` | `std::list` | `<TreasurePoint>` |
| `+0xA0` | `uint8_t` | `space` |
| `+0xAC + i*0x7C` | `CurveDesc[3]` | `curve` (`+0x00`), `skullrot` (`+0x54`), `curvecolor` (`+0x74`), `drawcurve` (`+0x78`), `drawtunnels` (`+0x79`), `destroyall` (`+0x7A`) |

*Slots `index="4..10"` are stored in `zumaextracurve.dll`'s dynamic sidecar descriptors and receive overrides through `ZEV_GetCurveOverride` and `ZEV_GetSkullRotOverride`.*
