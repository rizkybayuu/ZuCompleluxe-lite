# ZuCompleluxe Achievement, Reward & Story Integration Roadmap

This document specifies the complete design, progression taxonomy, unlockable reward matrix, narrative lore integration, and modular sidecar architecture (`zumaachievement.dll`) for the **ZuCompleluxe** framework (compatible with both Full and Lite editions where applicable).

---

## 1. Design Philosophy: 100% Skill-Earned, Zero Microtransactions

Modern live-service storefronts often gate cosmetic skins, progression milestones, or endgame challenges behind paywalls, timed battle passes, or paid lootboxes. **ZuCompleluxe** rejects those patterns completely:

1. **100% In-Game Skill & Mastery**:
   - Every frog skin, trail effect, gameplay mutator, profile title, lore tablet, and prestige card in ZuCompleluxe is earned **strictly through gameplay skill, exploration, and endurance** -- zero paid DLC, zero microtransactions, zero randomized lootboxes, and zero pay-to-win shortcuts.
2. **100% Procedural In-RAM Cosmetic Synthesis**:
   - Matching the zero-bloat engineering used by `zumaextraoption.dll` (`src/zuma_rotator.h`) and `zumacolorblind.dll` (`src/zumacolorblind.c`), unlocked frog skins, golden glyphs, laser beams, and menu/shot auras are generated dynamically in 32-bit ARGB system memory without bloating binary distribution size, and every cosmetic or mutator can be toggled ON/OFF freely at any time.
3. **100% AOB Engine Integration & Multi-User Safe Persistence**:
   - Designed for dynamic Pattern/AOB hooking (zero hardcoded virtual addresses), isolated per PopCap user profile (`userdata/achievements.dat`), and protected-folder persistence synced through `src/zuma_conf_path.h` (`properties/zucomplexconf.inf` + `%LOCALAPPDATA%` fallback).

---

## 2. Story & Lore Integration: *"The Shattered Fifth Sun & The Eight Cosmic Seals"*

### 2.1 Canonical PopCap *Zuma Deluxe* (2003) Baseline
In vanilla *Zuma Deluxe* (`Zuma.exe`), the player controls a sacred rotating stone frog (*Zuma*) carrying out an ancient prophecy: clearing cursed sphere chains inside Mesoamerican temples before they reach the Golden Skull drain.

- **Original 4 Temples**: *Temple of Zukulkan*, *Quetzal Quatl*, *Popo Poyolli*, and *Secret Shrine of Zuma* (Stages 1-12), followed by a single final cosmic boss level (**Stage 13: `space`**).
- **Gauntlet Rank Tiers**: Progression ranks ascending through `RABBIT -> EAGLE -> JAGUAR -> SUNGOD`.
- **Signature PopCap Humor**: Inter-temple monologue cards stored in `Zuma.exe` feature an imprisoned Sun God speaking deliberately comedic broken-English prophecy lines while the Stone Frog replies simply with translated *"Ribbit"* subtitles:
  - Early Temples: `"Interloper of puny! ... Three mystery shrines protect method!"` -> **`"Ribbit! (Werd!)"`**
  - Secret Temple Hint: `"We come from the star, return to the star!"` -> **`"Ribbit? (In space?)"`** -> **`"Ribbit. (I will fulfill the prophecy.)"`**
  - Final Victory: The Sun God frees his cosmic form and welcomes the Frog as an equal sibling ruler of outer space.

### 2.2 ZuCompleluxe Narrative & Progression Architecture
ZuCompleluxe weaves every custom engine sidecar directly into the next chapter of that Mesoamerican-cosmic mythos, mapped 1:1 to `docs/level_progression_roadmap.md`:

- **The 52-Year *Xiuhmolpilli* Fracture**: At the turning of the sacred 52-year cycle, releasing the Sun God in the original tale leaves behind shards of the Golden Skull curse. Those fragments shatter the original 6 solar spheres into **12 Sacred Hues** (`zumaextracolor.dll`), tear dimensional **teleportation portals** across ancient stone chambers (`zumapathattr.dll`), and multiply single tracks into **4-10 simultaneous paths** (`zumaextracurve.dll`).
- **The Sacred Glyphs (`_baSymbol`)**: Each of the 12 shattered solar colors manifests ancient star markings carved directly onto the spheres (`zumacolorblind.dll`), allowing the Stone Frog to distinguish every unstable cosmic hue in combat.
- **Adventure Progression Scale (13 Stages, 98 Target Sub-Levels, 44 Distinct Maps)**:
  - **21 Recurring Core Maps** across 3 Temple Groups:
    - **Group A (Stages 1, 4, 7, 10 - 7 maps)**: `spiral`, `claw`, `riverbed`, `targetglyph`, `blackswirley`, `turnaround`, `longrange`.
    - **Group B (Stages 2, 5, 8, 11 - 7 maps)**: `tiltspiral`, `underover`, `warshak`, `loopy`, `snakepit`, `groovefest`, `spaceinvaders`.
    - **Group C (Stages 3, 6, 9, 12 - 7 maps)**: `triangle`, `coaster`, `squaresville`, `tunnellevel`, `serpents`, `overunder`, `inversespiral`.
  - **15 Non-Recurring Earth Climax Maps (Stages 1-12)**:
    - **Temple 1 (Stages 1-3, 1 unique 3-Path map per stage)**: `1-6 tzompantli`, `2-6 xiuhcoatl`, `3-6 cipactli`.
    - **Temple 2 (Stages 4-6, 1 unique 4-Path map per stage)**: `4-7 nahuiollin`, `5-7 naucampa`, `6-7 tezcatla`.
    - **Temple 3 (Stages 7-9, 1 unique 5-Path map per stage)**: `7-8 cuauhxicalli`, `8-8 chicomoztoc`, `9-8 coatlicue`.
    - **Temple 4 (Stages 10-12, 2 unique maps per stage: 6-Path `-8` + 7-Path `-9`)**: `10-8 mictlantec`, `10-9 apochcalocan`, `11-8 tlaltecuhtli`, `11-9 xiuhmolpilli`, `12-8 huitzilocore`, `12-9 tianquiztli`.
  - **8 Non-Recurring Planetary Cosmic Maps in Secret Temple 5 (Stage 13, 1 -> 8 Paths)**:
    - `13-1 mercury` (1P), `13-2 venus` (2P), `13-3 earth` (3P), `13-4 mars` (4P), `13-5 jupiter` (5P), `13-6 saturn` (6P), `13-7 uranus` (7P), and **Final Boss `13-8 neptune`** (*Abyss of the Final Sea*, 8P).
  - **Target Adventure Total**: `18` (Temple 1) + `21` (Temple 2) + `24` (Temple 3) + `27` (Temple 4) + `8` (Secret Temple 5) = **98 Sub-Levels** across **44 Distinct Maps** (`21` recurring + **`23` Non-Recurring Climax & Cosmic Maps**).
- **Lore Driven by Achievements**: Clearing all **23 Non-Recurring Climax & Cosmic Maps** unlocks 23 matching stone lore tablets in *"The Codex of the Fifth Sun"* (see Section 5.5), unifying story discovery with achievement hunting.

> [!NOTE]
> Per Section 6 of `docs/level_progression_roadmap.md`, `15` of the `21` core maps and `1` unique climax (`1-6 tzompantli`) are currently bundled in `assets/full-game/levels/`, while Stages `2-6..12-9` climax maps, Group C `coaster..inversespiral`, and Stage `13-1..13-8` planetary levels (`dummy` placeholder) represent target roadmap slots tracked by these achievements as each map is authored.

---

## 3. Tier Architecture & Trophy Point System

All **85 Achievements** are organized into **5 Tiers**, assigning clear prestige weight and calculating an overall **Compleluxe Mastery Score** (up to **2,755 Trophy Points** at 100% completion):

| Tier | Difficulty Profile | Score Value | Achievement Count | Category Subtotal | Visual Accent |
| :--- | :--- | :---: | :---: | :---: | :--- |
| **Bronze** | Initiate Trials & Early Exploration | 10 pts | 15 | 150 pts | Burnished Copper (`#CD7F32`) |
| **Silver** | Temple Adept & Multi-Mechanism Skill | 20 pts | 18 | 360 pts | Polished Silver (`#C0C8D4`) |
| **Gold** | High Priest Precision & Endurance | 35 pts | 29 | 1,015 pts | Solar Aztec Gold (`#FFD700`) |
| **Platinum** | Sun God Grandmastery & Extreme Multi-Path | 50 pts | 15 | 750 pts | Luminous Platinum (`#7CE8FF`) |
| **Cosmic** | Apex Completionist & 100% Mastery | 60 pts | 8 | 480 pts | Prismatic Cosmic Violet (`#C074FF`) |
| **TOTAL** | **Full ZuCompleluxe Benchmark** | **--** | **85** | **2,755 pts** | **Evolutionary Crown** |

---

## 4. Complete Master List of All 85 Achievements

### Category 1: Gap Shot Mastery (`#1`-`#8`)
*Tracks shots fired cleanly through open gaps between rolling chains before impacting an inner curve.*

| # | ID | Achievement Name | Requirement / Trigger Condition | Engine Hook / Detection Source | Tier |
| :-: | :--- | :--- | :--- | :--- | :-: |
| 1 | `GAP_SINGLE` | **Thread the Needle** | Score a **Single Gap Bonus** for the first time. | Shot collision / curve gap traversal evaluation (`gap_count >= 1`) | Bronze |
| 2 | `GAP_DOUBLE` | **Double Piercer** | Score a **Double Gap Bonus** (pierce 2 distinct chain gaps in a single shot). | Shot collision gap traversal counter (`gap_count == 2`) | Silver |
| 3 | `GAP_TRIPLE` | **Triple Eclipse** | Score a **Triple Gap Bonus** (pierce 3 distinct chain gaps in a single shot). | Shot collision gap traversal counter (`gap_count == 3`) | Gold |
| 4 | `GAP_QUAD` | **Quadruple Singularity** | Score a **Quadruple (4x+) Gap Bonus** in a single shot on multi-path levels. | Shot collision gap traversal counter (`gap_count >= 4`) | Platinum |
| 5 | `GAP_TIGHT_5K` | **Razor's Edge** | Score a single Gap Shot awarding `>= 5,000` gap points (extremely narrow clearance). | `Board` gap score award popup (`gap_bonus >= 5000`) | Gold |
| 6 | `GAP_STREAK_3` | **Gap Sniper** | Land **3 consecutive shots** that each trigger a valid Gap Shot explosion. | Per-shot reset state tracking consecutive `gap_count >= 1` detonations | Gold |
| 7 | `GAP_STAGE_25` | **Master of the Void** | Accumulate **25 Gap Shots** within a single stage level. | Stage-scoped counter incremented on each scored gap event | Silver |
| 8 | `GAP_TOTAL_500` | **Horizon Threader** | Accumulate **500 lifetime Gap Shots** across the active profile. | Persistent lifetime counter in `userdata/achievements.dat` | Platinum |

---

### Category 2: Combo & Chain Reactions (`#9`-`#18`)
*Tracks magnetic rollback Cascades (`Combo`) and consecutive destructive shots (`Chain`) without misses.*

| # | ID | Achievement Name | Requirement / Trigger Condition | Engine Hook / Detection Source | Tier |
| :-: | :--- | :--- | :--- | :--- | :-: |
| 9 | `COMBO_3X` | **Magnetic Spark** | Trigger a **3x Combo** from a single shot. | `Curve` collision/explosion combo counter (`combo_count >= 3`) | Bronze |
| 10 | `COMBO_5X` | **Domino Catalyst** | Trigger a **5x Combo** from a single shot. | `Curve` collision/explosion combo counter (`combo_count >= 5`) | Silver |
| 11 | `COMBO_7X` | **Tectonic Cascade** | Trigger a **7x Combo** from a single shot. | `Curve` collision/explosion combo counter (`combo_count >= 7`) | Gold |
| 12 | `COMBO_9X` | **Aztec Supernova** | Trigger a **9x+ Combo** from a single shot. | `Curve` collision/explosion combo counter (`combo_count >= 9`) | Platinum |
| 13 | `CHAIN_10X` | **Rhythm of the Frog** | Reach a **10x Chain Bonus** (10 consecutive shots destroying spheres). | Consecutive match/destroy streak counter (`chain >= 10`) | Bronze |
| 14 | `CHAIN_20X` | **Unbroken Focus** | Reach a **20x Chain Bonus** without breaking streak. | Consecutive match/destroy streak counter (`chain >= 20`) | Silver |
| 15 | `CHAIN_30X` | **Trance of Tonatiuh** | Reach a **30x Chain Bonus** without breaking streak. | Consecutive match/destroy streak counter (`chain >= 30`) | Gold |
| 16 | `CHAIN_50X` | **Godlike Precision** | Reach a **50x Chain Bonus** without breaking streak. | Consecutive match/destroy streak counter (`chain >= 50`) | Cosmic |
| 17 | `ACC_100_PCT` | **Deadeye Idol** | Complete a level with **100% shot accuracy** (zero missed/wasted bullets; every shot triggers a match/bomb/coin). | Level stats: `shots_fired > 0 && shots_wasted == 0` at `StageComplete` | Platinum |
| 18 | `GAP_INTO_COMBO4` | **Chain Reactionist** | Trigger a `>= 4x` Combo whose initial shot also scored a **Gap Shot**. | Combined shot flag: `shot_had_gap && resulting_combo >= 4` | Gold |

---

### Category 3: Adventure Mode & Secret Temple 5 (`#19`-`#31`)
*Follows Adventure progression across the 4 Temples, Stage-Exclusive Climax rooms, and Stage 13 Cosmic Planets.*

| # | ID | Achievement Name | Requirement / Trigger Condition | Engine Hook / Detection Source | Tier |
| :-: | :--- | :--- | :--- | :--- | :-: |
| 19 | `ADV_TEMPLE_1` | **Initiate of Zukulkan** | Clear **Temple 1** (*Temple of Zukulkan*, Stages 1-3) in Adventure Mode. | `StageComplete` checking `stage == 3` clear flag | Bronze |
| 20 | `ADV_TEMPLE_2` | **Serpent's Blessing** | Clear **Temple 2** (*Quetzal Quatl*, Stages 4-6) in Adventure Mode. | `StageComplete` checking `stage == 6` clear flag | Silver |
| 21 | `ADV_TEMPLE_3` | **Conqueror of Popo Poyolli** | Clear **Temple 3** (*Popo Poyolli*, Stages 7-9) in Adventure Mode. | `StageComplete` checking `stage == 9` clear flag | Gold |
| 22 | `ADV_TEMPLE_4` | **Keeper of the Secret Shrine** | Clear **Temple 4** (*Secret Shrine of Zuma*, Stages 10-12) in Adventure Mode. | Stage completion hook checking `stage == 12` clear flag | Gold |
| 23 | `ADV_CLIMAX_3PATH` | **Skull & Serpent Sanctums** | Clear all three unique **3-Path Temple 1 Climax** levels: `1-6 tzompantli` (*Chamber of Skull*), `2-6 xiuhcoatl` (*Fangs of Xiuhcoatl*), and `3-6 cipactli` (*Primordial Chasm*). | Persistent bitmask covering `1-6, 2-6, 3-6` level IDs | Bronze |
| 24 | `ADV_CLIMAX_4_5PATH` | **Fifth Sun Tremor** | Clear all six unique **4-Path Temple 2 Climax** (`4-7 nahuiollin`, `5-7 naucampa`, `6-7 tezcatla`) and **5-Path Temple 3 Climax** (`7-8 cuauhxicalli`, `8-8 chicomoztoc`, `9-8 coatlicue`) levels. | Persistent bitmask covering Stages `4-7, 5-7, 6-7, 7-8, 8-8, 9-8` | Silver |
| 25 | `ADV_CLIMAX_6_7PATH` | **Underworld & Pleiades** | Clear all six dual **6-Path & 7-Path Temple 4 Climax** levels: `10-8 mictlantec`, `10-9 apochcalocan`, `11-8 tlaltecuhtli`, `11-9 xiuhmolpilli`, `12-8 huitzilocore`, and `12-9 tianquiztli`. | Persistent bitmask covering Stages `10-8, 10-9, 11-8, 11-9, 12-8, 12-9` | Gold |
| 26 | `ADV_TEMPLE_5_ENTER` | **Ribbit? (In Space?)** | Unlock and enter **Secret Temple 5** (**Stage 13: Solar System Cosmic Temple**). | Adventure transition / level load on `stage == 13` | Gold |
| 27 | `ADV_PLANETS_INNER` | **Inner Orbit Guardian** | Clear Stage **13-1 `mercury`** (1P), **13-2 `venus`** (2P), **13-3 `earth`** (3P), and **13-4 `mars`** (4P). | Planet clear bitmask bits `0..3` | Gold |
| 28 | `ADV_PLANETS_GIANTS` | **Gas Giant Voyager** | Clear Stage **13-5 `jupiter`** (5P) and **13-6 `saturn`** (6P). | Planet clear bitmask bits `4..5` | Platinum |
| 29 | `ADV_PLANETS_OUTER` | **Lord of the Eight Worlds** | Clear Stage **13-7 `uranus`** (7P) and Final Boss **13-8 `neptune`** (*Abyss of the Final Sea*, 8P). | Planet clear bitmask bits `6..7` + full Adventure victory | Cosmic |
| 30 | `ADV_TEMPLE_DEATHLESS` | **Immortal Stone Frog** | Complete a full **Temple (3 consecutive Stages)** in Adventure Mode without losing a single life. | Temple-run death counter (`deaths_this_temple == 0` across 3 stages) | Platinum |
| 31 | `ADV_FULL_NO_GAMEOVER` | **Flawless Prophecy** | Complete the entire Adventure campaign (`1-1` through `13-8`) without triggering Game Over once. | Adventure run `game_overs == 0` tracked in profile state | Cosmic |

---

### Category 4: Gauntlet Mode Mastery (`#32`-`#44`)
*Covers all engine Gauntlet rank tiers (`tier 0` = Rabbit, `tier 1` = Eagle after 7 stages, `tier 2` = Jaguar after 14 stages, `tier 3` = Sun God after 21 stages; 0-based sub-level `sub >= 0` for Sun God 1-7 and `sub >= 7` for **Sun God 8+** with 12 colors enabled) across built-in and custom `levels.xml` maps (`zumacustommap.dll` / `.zcm` PE stage).*

| # | ID | Achievement Name | Requirement / Trigger Condition | Engine Hook / Detection Source | Tier |
| :-: | :--- | :--- | :--- | :--- | :-: |
| 32 | `GAUNT_FIRST_RABBIT` | **Hopping Apprentice** | Complete a **Rabbit (`tier == 0`)** Gauntlet stage on any map. | Gauntlet stage completion check (`isGauntlet && tier >= 0`) | Bronze |
| 33 | `GAUNT_FIRST_EAGLE` | **Wings of the Eagle** | Unlock & reach **Eagle (`tier == 1`, after 7 stages)** on any Gauntlet map. | Gauntlet rank/stage check (`tier >= 1`) | Bronze |
| 34 | `GAUNT_FIRST_JAGUAR` | **Fangs of the Jaguar** | Unlock & reach **Jaguar (`tier == 2`, after 14 stages)** on any Gauntlet map. | Gauntlet rank/stage check (`tier >= 2`) | Silver |
| 35 | `GAUNT_FIRST_SUNGOD` | **Ascension of the Sun God** | Unlock & reach **Sun God (`tier == 3`, `sub >= 0`, after 21 stages)** on any Gauntlet map. | Gauntlet rank/stage check (`tier >= 3`) | Gold |
| 36 | `GAUNT_FIRST_SUNGOD8` | **Beyond Divinity (Sun God 8+)** | Reach **Sun God 8+ (`tier == 3, sub >= 7`, 12 colors unlocked)** for the first time on any Gauntlet map. | `ZEC_NumColors` / Gauntlet extended level (`tier == 3 && sub >= 7`) | Gold |
| 37 | `GAUNT_FIRST_LVL10` | **Solar Overlord (Sun God 10+)** | Survive through **Sun God Level 10+ (`tier == 3, sub >= 9`)** in a single Gauntlet session. | Gauntlet extended sub-level check (`tier == 3 && sub >= 9`) | Platinum |
| 38 | `GAUNT_FIRST_LVL15` | **Eternal Eclipse (Sun God 15+)** | Survive through **Sun God Level 15+ (`tier == 3, sub >= 14`)** in a single Gauntlet session. | Gauntlet extended sub-level check (`tier == 3 && sub >= 14`) | Cosmic |
| 39 | `GAUNT_ALL_RABBIT` | **Wilderness Scout** | Earn at least **Rabbit (`tier 0`)** completion on **ALL** active Gauntlet maps. | Profile high-rank sweep across every registered Gauntlet map | Silver |
| 40 | `GAUNT_ALL_EAGLE` | **Sky Sovereign** | Reach at least **Eagle (`tier 1`)** rank on **ALL** active Gauntlet maps. | Profile high-rank sweep across every registered Gauntlet map | Gold |
| 41 | `GAUNT_ALL_JAGUAR` | **Apex Predator** | Reach at least **Jaguar (`tier 2`)** rank on **ALL** active Gauntlet maps. | Profile high-rank sweep across every registered Gauntlet map | Gold |
| 42 | `GAUNT_ALL_SUNGOD` | **Pantheon of the Sun** | Achieve **Sun God (`tier 3`)** rank on **ALL** active Gauntlet maps (Practice or Survival). | Per-map best tier `>= 3` verified for 100% map list | Platinum |
| 43 | `GAUNT_ALL_SUNGOD_BOTH` | **Twin Trials of the Sun** | Achieve **Sun God (`tier 3`)** rank on **ALL** active Gauntlet maps in **BOTH Practice AND Survival** modes. | Per-map Practice & Survival highscores both `>= tier 3` | Platinum |
| 44 | `GAUNT_ALL_SUNGOD8` | **Omnipotent Compleluxe God** | Achieve **Sun God 8+ (`tier == 3, sub >= 7`)** across **ALL** active Gauntlet maps. *(Apex Gauntlet Mastery).* | Per-map extended best check (`tier >= 3 && max_sub >= 7`) for 100% map list | Cosmic |

---

### Category 5: ZuCompleluxe Engine Specials (`#45`-`#53`)
*Showcases custom reverse-engineered engine capabilities: 12 sphere colors, 4-10 simultaneous paths, teleportation portals, and Colorblind glyphs.*

| # | ID | Achievement Name | Requirement / Trigger Condition | Engine Hook / Detection Source | Tier |
| :-: | :--- | :--- | :--- | :--- | :-: |
| 45 | `ENG_COLOR_8` | **Chromatic Expansion** | Win a level with **8 active sphere colors** (`zumaextracolor.dll`). | Level completion check with `ZEC_NumColors(...) >= 8` | Silver |
| 46 | `ENG_COLOR_10` | **Deca-Spectrum** | Win a level with **10 active sphere colors**. | Level completion check with `ZEC_NumColors(...) >= 10` | Gold |
| 47 | `ENG_COLOR_12_DEATHLESS` | **The Twelve Sacred Hues** | Win a **12-color** level without losing a single life. | `ZEC_NumColors(...) >= 12 && deaths_in_level == 0` on victory | Platinum |
| 48 | `ENG_PATH_3` | **Tri-Track Conductor** | Win a level with **3+ simultaneous active paths** (`zumaextracurve.dll`). | Active curve count (`num_curves + ZEP_ExtraCount() >= 3`) on victory | Silver |
| 49 | `ENG_PATH_5` | **Penta-Labyrinth** | Win a level with **5+ simultaneous active paths**. | Active curve count (`num_curves + ZEP_ExtraCount() >= 5`) on victory | Gold |
| 50 | `ENG_PATH_7` | **Hepta-Vortex Master** | Win a level with **7+ simultaneous active paths**. | Active curve count (`num_curves + ZEP_ExtraCount() >= 7`) on victory | Platinum |
| 51 | `ENG_PATH_8` | **Octa-Path Sovereign** | Win a level with **8+ simultaneous active paths** (official campaign maximum: Final Boss `13-8 Neptune`). | Active curve count (`num_curves + ZEP_ExtraCount() >= 8`) on victory | Cosmic |
| 52 | `ENG_PORTAL_KILL` | **Quantum Leap** | Destroy a sphere segment within **2 seconds** after it exits a **Teleportation Portal** (`zumapathattr.dll`). | Per-ball `ZPV1_FLAG_TELEPORT` snap timestamp delta `<= 200` ticks | Silver |
| 53 | `ENG_COLORBLIND_STAGE` | **Sight of the Ancients** | Complete an entire stage with **Colorblind Mode** (`ZCB_IsEnabled()`) turned ON. | Stage completion check with `ZCB_IsEnabled() == 1` | Bronze |

---

### Category 6: Speedrun & Ace Time (`#54`-`#59`)
*Rewards rapid pacing and beat-the-clock board clearing.*

| # | ID | Achievement Name | Requirement / Trigger Condition | Engine Hook / Detection Source | Tier |
| :-: | :--- | :--- | :--- | :--- | :-: |
| 54 | `SPEED_FIRST_ACE` | **Swift Talon** | Complete any level under its **Ace / Par Time** (`partime`) for the first time. | `StageComplete` check `elapsed_ticks <= par_time_ticks` | Bronze |
| 55 | `SPEED_HALF_PAR` | **Lightning of Ehecatl** | Complete a level in `<= 50%` of its designated **Ace / Par Time**. | `StageComplete` check `elapsed_ticks * 2 <= par_time_ticks` | Gold |
| 56 | `SPEED_SUB_30S` | **Sub-30 Blitz** | Clear any Adventure level in **under 30 seconds** (`< 3,000` ticks). | `StageComplete` check `elapsed_ms < 30000` | Gold |
| 57 | `SPEED_STAGE_ALL_ACE` | **Stage of Aces** | Earn **Ace Time Bonus** on **EVERY** level within a single Adventure Stage (e.g., `1-1` through `1-6`). | Per-stage Ace tracking flag across all stage levels | Platinum |
| 58 | `SPEED_TOTAL_50_ACE` | **Chronos of Tenochtitlan** | Earn a cumulative lifetime total of **50 Ace Time Bonuses**. | Persistent profile Ace counter `>= 50` | Gold |
| 59 | `SPEED_ZUMA_20S` | **Instant Zuma!** | Fill the yellow **`ZUMA!`** gauge within **20 seconds** of starting a level. | Triggered when level score reaches `ZUMA!` bar target at `level_ticks <= 2000` | Gold |

---

### Category 7: Powerups, Coins & High Score (`#60`-`#72`)
*Celebrates resource mastery, massive bomb blasts, golden coins, extra lives, and monumental scores.*

| # | ID | Achievement Name | Requirement / Trigger Condition | Engine Hook / Detection Source | Tier |
| :-: | :--- | :--- | :--- | :--- | :-: |
| 60 | `COIN_FIRST` | **Numismatist** | Shoot and collect a spinning **Golden Coin** for the first time. | `TreasurePoint` collision hit handler | Bronze |
| 61 | `COIN_STREAK_5` | **Greed of the Golden Idol** | Hit **5 consecutive Golden Coins** in a single level without letting any spawned coin expire. | Per-level coin streak (`missed_coins == 0 && hit_coins >= 5`) | Gold |
| 62 | `COIN_TOTAL_100` | **Treasure Hoarder** | Collect a cumulative lifetime total of **100 Golden Coins**. | Persistent profile coin hit counter `>= 100` | Silver |
| 63 | `BOMB_KILL_18` | **Demolition Frog** | Destroy `>= 18` spheres in a **single Bomb Powerup blast**. | Bomb detonation destroyed sphere count `>= 18` | Gold |
| 64 | `BOMB_KILL_28` | **Nuclear Detonation** | Destroy `>= 28` spheres in a **single Bomb Powerup blast** (achievable on dense multi-path layouts). | Bomb detonation destroyed sphere count `>= 28` | Platinum |
| 65 | `PWR_SLOW_BACK` | **Time Bender** | Have **Slow** and **Backwards** powerups active simultaneously on the same track. | Curve state check `(slow_timer > 0 && back_timer > 0)` | Bronze |
| 66 | `PWR_ALL_FOUR` | **Full Arsenal** | Activate **all 4 classic Powerups** (*Bomb*, *Slow*, *Backwards*, *Accuracy*) within the same level. | Per-level 4-bit powerup activation mask `== 0x0F` | Silver |
| 67 | `PWR_PURIST_STAGE7` | **Purist Stone** | Complete any level in **Stage 7 or higher** without activating a single Powerup. | `stage >= 7 && level_powerups_triggered == 0` on victory | Gold |
| 68 | `LIVES_10` | **Army of Frogs** | Hold **10 Extra Frog Lives** simultaneously in the HUD counter. | Profile/board lives counter `>= 10` | Gold |
| 69 | `LIVES_25` | **Immortal Dynasty** | Hold **25 Extra Frog Lives** simultaneously in the HUD counter. | Profile/board lives counter `>= 25` | Platinum |
| 70 | `SCORE_500K` | **Half-Millionaire** | Reach a score of **500,000 points** in a single run. | Profile/board cumulative score `>= 500000` | Silver |
| 71 | `SCORE_1M` | **Millionaire of Zuma** | Reach a score of **1,000,000 points** in a single run. | Profile/board cumulative score `>= 1000000` | Gold |
| 72 | `SCORE_5M` | **Five-Million Legend** | Reach a score of **5,000,000 points** on a single Adventure or Gauntlet run. | Profile/board cumulative score `>= 5000000` | Cosmic |

---

### Category 8: Clutch Saves, Challenge & Secret Easter Eggs (`#73`-`#85`)
*Memorable nerve-wracking rescues, self-imposed challenges, and hidden discoveries.*

| # | ID | Achievement Name | Requirement / Trigger Condition | Engine Hook / Detection Source | Tier |
| :-: | :--- | :--- | :--- | :--- | :-: |
| 73 | `CLUTCH_JAWS_5PCT` | **Jaws of Death** | Win a level after spheres enter the **final `< 5%` danger zone** before the Golden Skull without dying. | `Board` peril flag set when `curve_pct >= 0.95` and cleared on victory | Gold |
| 74 | `CLUTCH_MULTI_SKULL` | **Multi-Skull Panic** | Win a multi-path level after **`>= 2` Golden Skulls** have opened their jaws wide simultaneously. | Multi-curve peril check (`open_skulls_simultaneous >= 2`) before victory | Platinum |
| 75 | `CLUTCH_LAST_LIFE` | **Last Frog Standing** | Clear an entire Stage while showing **`LAST LIFE!`** (`0` reserve frogs remaining). | Stage clear state check (`lives == 1`) | Silver |
| 76 | `CHAL_NO_SWAP` | **No Second Thoughts** | Win a level **without ever pressing Right-Click (Swap Ball)**. | Per-level input counter `swap_count == 0` on victory | Silver |
| 77 | `CHAL_SWAP_50` | **Indecisive Frog** | Press Right-Click (Swap Ball) **50+ times** in a single level and still win. | Per-level input counter `swap_count >= 50` on victory | Bronze |
| 78 | `CHAL_PACIFIST_15S` | **Pacifist Panic** | Fire **zero shots during the first 15 seconds** of a level, then recover and win. | Check `shots_fired == 0` at `ticks == 1500`, awarded on level clear | Gold |
| 79 | `CHAL_CLEAN_SWEEP` | **Clean Sweep** | Clear the final remaining spheres on a board via an automatic **magnetic Combo rollback** after shooting ends. | Victory triggered inside magnetic match/combo cascade rather than direct shot impact | Silver |
| 80 | `CHAL_COLOR_EXTINCT` | **Colors of the Wind** | Completely eradicate **1 sphere color** from the board in `< 25 seconds` after **`ZUMA!`** starts. | Post-`ZUMA!` color extinction timer check | Silver |
| 81 | `CHAL_ZERO_TRAIL` | **Close Call Coincidence** | Win a level when the front sphere pushes the **End-of-Level Bonus** to `<= 1` sphere width from the skull. | End-of-level trail bonus `trail_points <= 100` (non-zero, razor margin) | Bronze |
| 82 | `CHAL_MAX_TRAIL_5K` | **Max Trail Jackpot** | Earn `>= 5,000` points from the **End-of-Level Path Trail Bonus** alone. | End-of-level path sweep `trail_bonus >= 5000` | Gold |
| 83 | `SEC_CREDITS_WATCH` | **Curious Explorer** | Open the **ZuCompleluxe Credits** screen (`zumacplxcredit.dll`) and watch or click its interactive links. | Credits screen interaction / completion callback | Bronze |
| 84 | `SEC_2D_CLASSIC` | **Retro Purist** | Play and win a level with **`3-D Visual Acceleration` disabled** (`ZEO_IsVisual3DEnabled() == 0`). | Victory check polling `ZEO_IsVisual3DEnabled() == 0` | Bronze |
| 85 | `COSMIC_PLATINUM_ALL` | **Supreme Zuma Compleluxe** | **Unlock all other 84 Achievements in ZuCompleluxe.** | Automatic completion trigger when `unlocked_count == 84` | Cosmic |

---

## 5. Complete Reward & Unlockables Matrix (6 Reward Systems)

Every major milestone and apex achievement translates into tangible cosmetic, narrative, or challenge-mode rewards -- zero paid unlocks, and every reward remains strictly optional via an in-game toggle.

### 5.1 Frog Idol Skins & Dynamic Auras
*Synthesized in RAM via dynamic palette & additive aura overlays over `FrogBody` (`Gun::Draw` / `Gun::Bake`), preserving all vanilla tongue, eye-blink, and smooth `3-D Visual Acceleration` rotations.*

| # | Skin / Aura Name | Unlock Trigger | Visual & Gameplay Appearance | Technical Synthesis Path |
| :-: | :--- | :--- | :--- | :--- |
| 1 | **Emerald Jade Frog** | Unlock **20 Achievements** *or* clear **Temples 1-3 (Stages 1-9)** | Polished translucent jade-green stone body with etched golden Aztec trim. | Hue/luminance transform on cached `FrogBody` surface in RAM |
| 2 | **Obsidian Mirror Frog** | Complete all **Gap Shot Mastery** achievements *or* clear **Temple 4 (`12-9`)** | Volcanic black obsidian glass texture veined with glowing crimson-violet magma lines. | Dual-pass luminance crush + additive glowing mask (`DRAWMODE_ADDITIVE`) |
| 3 | **Golden Sun God Frog** | Earn **Pantheon of the Sun** (Sun God on all Gauntlet maps) | Solid metallic Aztec gold idol pulsing with a radiant solar aura halo behind the frog. | Gold metallic LUT + rotating additive `IMAGE_SUNGLOW` halo scaled behind `Gun` |
| 4 | **Cosmic Nebula Frog** | Clear **Stage 13-8 Neptune** (*Lord of the Eight Worlds*) *or* earn **Immortal Stone Frog** | Deep cosmic indigo/violet starfield sheen encircled by an orbiting planetary ring aura pulsing on combos. | Animated tint cycle + additive orbital halo ring |
| 5 | **Prismatic Compleluxe Idol** | Unlock **100% (85/85) Achievements** (*Supreme Zuma Compleluxe*) | Dynamic halo and dorsal gem cycling smoothly through all **12 Sacred Hues** of ZuCompleluxe. | Frame-timed 12-color HSV/ARGB interpolation synced to `Gun::mAngle` |

### 5.2 VFX Shot Trails, Custom Accuracy Lasers & Explosion Tints
*Optional combat feedback upgrades layered cleanly via `Graphics::SetDrawMode(DRAWMODE_ADDITIVE)` and `zr_blt_rotated_scaled_raw`.*

| Reward Feature | Unlock Condition | Selectable Variations / Effects |
| :--- | :--- | :--- |
| **Custom Accuracy Laser Beams** | **Trance of Tonatiuh** (30x Chain) *or* **Deadeye Idol** (100% Accuracy) | **Solar Gold**, **Cyan Lightning**, **Crimson Ruby**, or **12-Color Prismatic Beam** replacing the default dotted aim guide during Accuracy powerups. |
| **Comet Shot Trail** | **Quadruple Singularity** (4x Gap) *or* **Horizon Threader** (500 Gaps) | Fired spheres emit a trailing glowing tail of fading light motes across the screen while traveling toward the curve. |
| **Supernova Explosion Flash** | **Aztec Supernova** (9x+ Combo) *or* **Nuclear Detonation** (28+ Bomb kills) | Replaces standard match/bomb flashes with brilliant golden-solar or deep-violet cosmic shockwave rings. |
| **Main Menu & Gauntlet `IMAGE_SUNGLOW` Themes** | **Beyond Divinity** (First Sun God 8+ rank) | Customize the spinning sun halo (`IMAGE_SUNGLOW`) behind the Main Menu & Gauntlet screens: **Vanilla Solar**, **Blood Eclipse**, **Jade Sun**, or **Cosmic Supernova**. |

### 5.3 Dynamic Player Titles & Profile Crowns
*Displayed automatically on Main Menu welcome greetings (`"Welcome, [Title] [Name]!"`), High Score / Hall of Fame tables, and Trophy Cards.*

| Unlocked Milestone | Player Title | Title Color & Crown Badge |
| :---: | :--- | :--- |
| **10 / 85** | **Temple Seeker** | Burnished Bronze Accent |
| **25 / 85** | **Gap Piercer of Ehecatl** | Polished Silver Accent |
| **45 / 85** | **High Priest of Quetzalcoatl** | Aztec Gold Accent |
| **65 / 85** | **Champion of the Fifth Sun** | Luminous Platinum Accent |
| **84 / 85** | **Lord of the Eight Worlds** | Deep Cosmic Violet Accent |
| **85 / 85 (100%)** | **Supreme Sovereign of Zuma** | Prismatic Gold-Spectrum Text + Permanent **Sun God Crown Icon** next to profile name |

### 5.4 Secret Gameplay Mutators (*"Temple Mutators"*)
*Optional challenge switches accessible inside Gauntlet or Adventure Replay once earned -- designed for replayability, community speedruns, and flex value (scores tagged clearly with active mutator flags).*

| Mutator Name | Unlock Trigger | Gameplay Rule Modifier | Score Modifier |
| :--- | :--- | :--- | :-: |
| **12-Color Chaos Mode** | **The Twelve Sacred Hues** (12-color win without dying) | Forces ANY Adventure or Gauntlet map (even classic `Spiral of Perplexity`) to spawn all **12 sphere colors** via `zumaextracolor.dll`. | `1.5x` Score Bonus |
| **Hyper-Speed Overdrive** | **Stage of Aces** (All levels Ace in 1 Stage) | Increases rolling sphere speed by `1.5x` and Frog shot velocity by `1.25x` for rapid adrenaline runs. | `2.0x` Score Bonus |
| **Iron Frog (One-Hit Mode)** | **Immortal Stone Frog** (Full Temple without dying) | Forces `1` starting life with zero Extra Frog awards (extra lives capped at `1`), rewarding surgical play under maximum risk. | `2.0x` Combo & Gap Multiplier |
| **Golden Glyphs Edition** | **Sight of the Ancients** + **40 Total Achievements** | Reskins `zumacolorblind.dll`'s `_baSymbol` overlays into **Aztec Engraved Golden Runes** with subtle metallic gleam (usable aesthetically even by non-colorblind players). | Visual Style |

### 5.5 *"Codex of the Fifth Sun"* (23 Collectible Lore Tablets - 1:1 Climax & Planet Progression)
*Every single non-recurring unique Climax chamber (Temples 1-4) and Cosmic Planet seal (Secret Temple 5) mapped in `docs/level_progression_roadmap.md` (`15` Earth Climax levels + `8` Stage 13 Solar System levels = **`23` Unique Trials**) unlocks its own dedicated stone lore tablet inside the Achievements Codex UI:*

| Tablet # | Stage Slot | Level ID | Display Name | Paths | Temple Group | Lore & Mythological Inscription |
| :-: | :---: | :--- | :--- | :---: | :--- | :--- |
| **1** | **1-6** | `tzompantli` | **Chamber of Skull** | 3 | Temple 1 (3-Path Climax) | Beneath the Templo Mayor, wooden skull racks mark where 6 solar spheres first split into unstable hues. |
| **2** | **2-6** | `xiuhcoatl` | **Fangs of Xiuhcoatl** | 3 | Temple 1 (3-Path Climax) | The turquoise fire serpent strikes three sacred braziers, warning of the approaching calendar fracture. |
| **3** | **3-6** | `cipactli` | **Primordial Chasm** | 3 | Temple 1 (3-Path Climax) | Three jaws of the primordial earth monster snap inward around the Frog at Temple 1's final seal. |
| **4** | **4-7** | `nahuiollin` | **Tremor of Ollin** | 4 | Temple 2 (4-Path Climax) | Four interlocking wings herald *Nahui Ollin*, the seismic omen signaling the Fifth Sun's instability. |
| **5** | **5-7** | `naucampa` | **Apex of Teocalli** | 4 | Temple 2 (4-Path Climax) | From the pyramid summit, chains descend along the four cardinal causeways of the lake capital. |
| **6** | **6-7** | `tezcatla` | **Obsidian Mirror** | 4 | Temple 2 (4-Path Climax) | Black scrying glass of *Tezcatlipoca* reflects four converging destinies around the central stone idol. |
| **7** | **7-8** | `cuauhxicalli` | **Vessel of the Sun** | 5 | Temple 3 (5-Path Climax) | Five ritual paths spiral into the basalt eagle vessel holding offerings for *Tonatiuh*. |
| **8** | **8-8** | `chicomoztoc` | **Cavern of Origins** | 5 | Temple 3 (5-Path Climax) | Ancient subterranean tunnels behind limestone pillars test precision threading across five tracks. |
| **9** | **9-8** | `coatlicue` | **Grasp of Coatlicue** | 5 | Temple 3 (5-Path Climax) | Serpent-skirted earth monoliths coil five braided currents around Temple 3's deepest guardian gate. |
| **10** | **10-8** | `mictlantec` | **Gate of Mictlan** | 6 | Temple 4 (6-Path Dual I) | Six hexagonal obsidian lanes converge toward the lord of the underworld's threshold skull. |
| **11** | **10-9** | `apochcalocan` | **Mists of Apochcalocan** | 7 | Temple 4 (7-Path Dual II) | Seven overlapping paths vanish and emerge through blinding white *copal* incense smoke. |
| **12** | **11-8** | `tlaltecuhtli` | **Fangs of the Earth** | 6 | Temple 4 (6-Path Dual I) | Six eccentric radiating currents demand swift 360-degree fire across carved stone jaws. |
| **13** | **11-9** | `xiuhmolpilli` | **The Binding of Years** | 7 | Temple 4 (7-Path Dual II) | Seven tightly bound concentric spirals mirror the midnight fire bundle of the 52-year cycle. |
| **14** | **12-8** | `huitzilocore` | **Bastion of the Sun** | 6 | Temple 4 (6-Path Dual I) | Hummingbird war-wings carry six sharp solar currents into the high zenith citadel. |
| **15** | **12-9** | `tianquiztli` | **Altar of the Pleiades** | 7 | Temple 4 (7-Path Dual II) | Astronomic star sanctuary whose seven cosmic orbits unlock the hidden bridge to Secret Temple 5. |
| **16** | **13-1** | `mercury` | **Sanctum of Paynal** | 1 | Secret Temple 5 (1 Path) | The swift solar herald whips spheres through an extreme elliptical orbit closest to the blazing sun. |
| **17** | **13-2** | `venus` | **Spire of the Morning Star** | 2 | Secret Temple 5 (2 Paths) | Two counter-rotating retrograde lanes drift amid sulfuric gold storms of *Tlahuizcalpantecuhtli*. |
| **18** | **13-3** | `earth` | **Citadel of Tonantzin** | 3 | Secret Temple 5 (3 Paths) | Home world sanctuary guarded by three interlocking planetary-lunar gravity arcs above ocean and cloud. |
| **19** | **13-4** | `mars` | **Domain of the Red Warrior** | 4 | Secret Temple 5 (4 Paths) | Four iron-oxide canyon tracks periodically eclipsed by orbiting shadows of Phobos and Deimos. |
| **20** | **13-5** | `jupiter` | **Eye of the Smoking Mirror** | 5 | Secret Temple 5 (5 Paths) | Five alternating Coriolis storm belts churn around the Great Red Eye of *Tezcatlipoca*. |
| **21** | **13-6** | `saturn` | **Crown of Mixcoatl** | 6 | Secret Temple 5 (6 Paths) | Six crystalline ice-ring orbitals weave inward toward Saturn's shimmering polar hexagon skull. |
| **22** | **13-7** | `uranus` | **Vault of the Tilted Sky** | 7 | Secret Temple 5 (7 Paths) | Seven steep vertical polar lanes roar across a frozen wind world tilted 98 degrees on its axis. |
| **23** | **13-8** | `neptune` | **Abyss of the Final Sea** | 8 | Secret Temple 5 (8 Paths) | **FINAL BOSS**: Eight supersonic cryo-paths race past liquid-nitrogen geysers toward the eighth seal. |

### 5.6 Quality-of-Life & Prestige Perks

| Perk Name | Unlock Trigger | Effect |
| :--- | :--- | :--- |
| **Golden Aztec Cursor** | **Treasure Hoarder** (100 Golden Coins) | Transforms `zumadisplay.dll`'s native 32-bit ARGB hardware `HCURSOR` set into an engraved Aztec gold arrow cursor inlaid with emerald gems. |
| **Free Stage & Planet Selector** | **Lord of the Eight Worlds** (Clear `13-8 Neptune`) | Unlocks unrestricted Stage & Planet Replay (`1-1` through `13-8`) on standard player profiles without requiring the special `DevTester` virtual account. |
| **Main Menu Trophy Pedestal** | Automatic progression (`0% -> 100%`) | Renders a miniature evolving stone-to-cosmic medal emblem (`Stone -> Bronze -> Silver -> Gold -> Cosmic Diamond`) in the Main Menu / Trophy corner. |
| **Shareable Trophy Summary Card** | Unlocked from Achievements Screen (`0%-100%`) | Renders a clean high-res **`1200x675` Summary Card** showing profile title, `X / 85` achievement progress bar, total `Sun God` / `Sun God 8+` map counts, trophy points, and favorite skin -- ready for screenshot sharing in communities. |

---

## 6. Technical Architecture for Future `zumaachievement.dll` Sidecar

> [!IMPORTANT]
> **Implemented**: `zumaachievement.dll` (`src/zumaachievement.c`, `src/zumaachievement.h`, `src/zumaachievement.def`, `src/app/zc_ach_assets.c`) is now live in Full & Lite editions (`ImageBase 0x64400000`). See [`docs/achievement_system_specification.md`](achievement_system_specification.md) for the exact implemented API, real-time CPU Cosmic/Prismatic frog rendering math, 6 procedural VFX canvases, `ZacSaveFile` v2 schema, `layout.xml` bindings, and hook table.

When moving from design specification into C99 implementation (`src/zumaachievement.{c,h,def}`), the sidecar fits cleanly into ZuCompleluxe's existing modular ecosystem:

1. **AOB Hook Points in `Zuma.exe` (Zero Hardcoded Addresses)**:
   - **Gameplay Tracking Hooks**:
     - `Bullet` hit / gap calculation & shot miss check (tracks `GAP_*`, `GAP_STREAK_3`, `ACC_100_PCT`, `CHAL_NO_SWAP`, `CHAL_SWAP_50`).
     - `Curve` sphere match / rollback / bomb / powerup triggers (tracks `COMBO_*`, `CHAIN_*`, `BOMB_KILL_*`, `PWR_*`, `ENG_PORTAL_KILL`, `CHAL_CLEAN_SWEEP`).
     - `Board` tick / win evaluation & `StageComplete` (tracks `partime`, `SPEED_ZUMA_20S`, `CLUTCH_JAWS_5PCT`, `CLUTCH_MULTI_SKULL`, `LIVES_*`, `SCORE_*`, `ENG_COLOR_*`, `ENG_PATH_*`, `ADV_*`, `SEC_2D_CLASSIC`).
     - `Gauntlet` rank / level advance & high-score registry (tracks `GAUNT_*` including custom `levels.xml` maps and `Sun God 8+` ranks via `zumacustommap.dll` / `.zcm` PE stage).
   - **Render & UI Integration Hooks**:
     - `WidgetManager::DrawScreen`: Renders a non-blocking **Aztec Gold Toast Notification** sliding smoothly into the top-right safe area whenever an achievement unlocks (`SOUND_CHORAL1`), queuing multiple simultaneous unlocks cleanly.
     - `Gun::Draw` / `Gun::Bake` / `DDImage::BltRotated` (`zuma_rotator.h`): Applies unlocked Frog Skins, Auras, Shot Trails, Custom Accuracy Lasers, and Golden Glyphs in real time.
     - `MainMenuScreen` / `AchievementsDialog`: Adds a clean Achievements button opening a tabbed **8-Category Progress Browser + Rewards Wardrobe + Codex Lore Viewer + Shareable Card Screen**.
2. **Inter-Module Coordination (Exports)**:
   - Queries sibling sidecar states cleanly via `GetModuleHandleA` + `GetProcAddress`:
     - `ZEO_IsVisual3DEnabled()` from `zumaextraoption.dll` (verifies `SEC_2D_CLASSIC`).
     - `ZCB_IsEnabled()` from `zumacolorblind.dll` (verifies `ENG_COLORBLIND_STAGE` and applies `Golden Glyphs` toggle).
     - `ZDC_IsModuleEnabled()` from `zumadllchecker.dll`.
3. **Persistence & Protected-Folder Safety**:
   - Binary/structured profile achievement ledger stored per profile in `userdata/achievements_<profile>.dat` (using atomic write-temp + `MoveFileExA` replacement + CRC-32 validation against corruption).
   - Active cosmetic & mutator preferences (`EquippedSkin`, `EquippedLaser`, `EquippedSunglow`, `MutatorMask`) persisted cleanly in `[Achievements]` within `<ZumaDir>/properties/zucomplexconf.inf` via `src/zuma_conf_path.h`.
   - Zero-failure fallback: if `zumaachievement.dll` is unchecked in `zumadllchecker.dll` or omitted, `Zuma.exe` runs identically to standard ZuCompleluxe with zero missing symbols or crashes.
