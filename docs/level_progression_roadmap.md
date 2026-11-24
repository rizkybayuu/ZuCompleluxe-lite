# ZuCompleluxe Level Progression & Future Design Roadmap

This document preserves the complete architectural design and roadmap for ZuCompleluxe's Adventure & Gauntlet progression, covering both the **21 Main Compleluxe Levels** (reconstructed from the core 3-temple loop) and the **Stage-Exclusive Unique Levels** (3–7 curves) plus the **Stage 13 Cosmic Expansion** (1–8 paths).

---

## 1. Core Design Philosophy

1. **Recurring Main Compleluxe Levels (21 Core Maps across 3 Temple Groups)**
   - Like vanilla *Zuma Deluxe*, main Adventure progression repeats across three temple groups (**Stages 1/4/7/10**, **Stages 2/5/8/11**, **Stages 3/6/9/12**), adding one recurring map per temple loop and scaling difficulty (`lvl11`–`lvl127`).
   - All reconstructed Compleluxe maps drop trailing `-c` suffixes (`spiral`, `claw`, `riverbed`, etc.) and feature upgraded 1200x675 artwork, multi-layer WebP/overlay effects, and reworked curve geometry.
2. **Stage-Exclusive Unique Climax Levels (Never Repeated Across Stages)**
   - Every stage features dedicated **unique signature level(s)** at its climax slot that **never recur in later stages** (for example, `tzompantli` appears exclusively in **Stage 1-6** and is omitted from Stages 4, 7, and 10).
   - **Stages 1–3**: 1 unique **3-curve** level per stage (`-6`).
   - **Stages 4–6**: 1 unique **4-curve** level per stage (`-7`).
   - **Stages 7–9**: 1 unique **5-curve** level per stage (`-8`).
   - **Stages 10–12**: **2 separate unique levels** per stage — a **6-curve** climax (`-8`) and a **7-curve** climax (`-9`).
3. **Stage 13: Solar System Cosmic Temple (`13-1` to `13-8`, Sequential 1 -> 8 Paths)**
   - Replaces vanilla's single `space` boss stage (`13-1`) with **8 planet-themed Aztec cosmic levels** ordered from **Mercury (`13-1`)** out to **Neptune (`13-8`)**.
   - Path count increases strictly one-by-one per planet: **`13-1` has 1 path**, **`13-2` has 2 paths**, **`13-3` has 3 paths**, ..., **`13-8` has 8 paths**.

---

## 2. Main Compleluxe Levels (Recurring 21-Map Pool)

All core Adventure maps recurring across Stages 1–12 (`assets/full-game/levels/`), paired with their vanilla Zuma Deluxe slot:

### Group A — Stages 1, 4, 7, and 10 (Temple Slot Pattern A)

| Slot | Level ID | Compleluxe Display Name | Vanilla Counterpart | Curves | Appears In | Package Status |
| :---: | :--- | :--- | :--- | :---: | :--- | :--- |
| **A-1** | `spiral` | **Spiral of Perplexity** | `spiral` (*Spiral of Doom*) | 1 Path | `1-1`, `4-1`, `7-1`, `10-1` | Implemented |
| **A-2** | `claw` | **Intricate Talon** | `claw` (*Osprey Talon*) | 1 Path | `1-2`, `4-2`, `7-2`, `10-2` | Implemented |
| **A-3** | `riverbed` | **Riverbed Tessellation** | `riverbed` (*Riverbed Mosaic*) | 1 Path | `1-3`, `4-3`, `7-3`, `10-3` | Implemented |
| **A-4** | `targetglyph` | **Tempest of Ehecatl** | `targetglyph` (*Breath of Ehecatl*) | 1 Path | `1-4`, `4-4`, `7-4`, `10-4` | Implemented |
| **A-5** | `blackswirley` | **Singularity Vortex** | `blackswirley` (*Dark Vortex*) | 2 Paths | `1-5`, `4-5`, `7-5`, `10-5` | Implemented |
| **A-6** | `turnaround` | **Switchplex** | `turnaround` (*Switchback*) | 1 Path | `4-6`, `7-6`, `10-6` | Implemented |
| **A-7** | `longrange` | **Distant Range** | `longrange` (*Long Range*) | 1 Path | `7-7`, `10-7` | Implemented |

### Group B — Stages 2, 5, 8, and 11 (Temple Slot Pattern B)

| Slot | Level ID | Compleluxe Display Name | Vanilla Counterpart | Curves | Appears In | Package Status |
| :---: | :--- | :--- | :--- | :---: | :--- | :--- |
| **B-1** | `tiltspiral` | **When Spirals Converge** | `tiltspiral` (*When Spirals Attack*) | 1 Path | `2-1`, `5-1`, `8-1`, `11-1` | Implemented |
| **B-2** | `underover` | **Subterranean Slide** | `underover` (*Mud Slide*) | 1 Path | `2-2`, `5-2`, `8-2`, `11-2` | Implemented |
| **B-3** | `warshak` | **Complach** | `warshak` (*Rorschach*) | 1 Path | `2-3`, `5-3`, `8-3`, `11-3` | Implemented |
| **B-4** | `loopy` | **Gorge of Centeotl** | `loopy` (*Mouth of Centeotl*) | 1 Path | `2-4`, `5-4`, `8-4`, `11-4` | Implemented |
| **B-5** | `snakepit` | **Snake Catacomb** | `snakepit` (*Snake Pit*) | 2 Paths | `2-5`, `5-5`, `8-5`, `11-5` | Implemented |
| **B-6** | `groovefest` | **Dune Sanctuary** | `groovefest` (*Sand Garden*) | 1 Path | `5-6`, `8-6`, `11-6` | Implemented |
| **B-7** | `spaceinvaders` | **Domain of the Mud Snake** | `spaceinvaders` (*Lair of the Mud Snake*) | 1 Path | `8-7`, `11-7` | Implemented |

### Group C — Stages 3, 6, 9, and 12 (Temple Slot Pattern C)

| Slot | Level ID | Compleluxe / Target Name | Vanilla Counterpart | Curves | Appears In | Package Status |
| :---: | :--- | :--- | :--- | :---: | :--- | :--- |
| **C-1** | `triangle` | **Landing Sanctuary** | `triangle` (*Landing Pad*) | 1 Path | `3-1`, `6-1`, `9-1`, `12-1` | Implemented |
| **C-2** | `coaster` | **Cascade of Tlaloc** | `coaster` (*Altar of Tlaloc*) | 1 Path | `3-2`, `6-2`, `9-2`, `12-2` | Implemented |
| **C-3** | `squaresville` | **Crypt of Mixtec** | `squaresville` (*Codex of Mixtec*) | 1 Path | `3-3`, `6-3`, `9-3`, `12-3` | Implemented |
| **C-4** | `tunnellevel` | **Citadel of Quetzalcoatl** | `tunnellevel` (*Shrine of Quetzalcoatl*) | 1 Path | `3-4`, `6-4`, `9-4`, `12-4` | Implemented |
| **C-5** | `serpents` | *Mirror Serpent* *(Compleluxe reconstruction)* | `serpents` (*Mirror Serpent*) | 2 Paths | `3-5`, `6-5`, `9-5`, `12-5` | Planned Reconstruction |
| **C-6** | `overunder` | *Sun Stone* *(Compleluxe reconstruction)* | `overunder` (*Sun Stone*) | 1 Path | `6-6`, `9-6`, `12-6` | Planned Reconstruction |
| **C-7** | `inversespiral` | *Zumaic Exodus* *(Compleluxe reconstruction)* | `inversespiral` (*Zumaic Exodus*) | 1 Path | `9-7`, `12-7` | Planned Reconstruction |

---

## 3. Stages 1–9: Stage-Exclusive Unique Climax Levels (3, 4, and 5 Curves)

| Stage Slot | Level ID | Display Name | Curves | Aztec Temple & Aesthetic Theme | Track & Gimmick Concept |
| :---: | :--- | :--- | :---: | :--- | :--- |
| **Stage 1-6** | `tzompantli` | **Chamber of Skull** | **3 Paths** | Underground chamber beneath the Templo Mayor lined with stacked sacrificial skulls (*Tzompantli*). | 3 stepped horizontal paths from top to bottom; frog shots must thread between wooden support pillars. *(Implemented)* |
| **Stage 2-6** | `xiuhcoatl` | **Fangs of Xiuhcoatl** | **3 Paths** | Offering altar of the turquoise cosmic fire serpent carrying the sun across the sky. | 3 sharp zig-zag lightning paths converging from separate angles into 3 sacred fire braziers. |
| **Stage 3-6** | `cipactli` | **Primordial Chasm** | **3 Paths** | Split abyssal shrine dedicated to *Cipactli*, the primal horned crocodilian earth monster. | 3 convex/concave curves forming jaws and tongue around a centered frog. |
| **Stage 4-7** | `nahuiollin` | **Tremor of Ollin** | **4 Paths** | Central chamber of the Sun Stone, symbolizing the cosmic earthquake ending the Fifth Sun (*Nahui Ollin*). | 4 interlocking diagonal elliptical tracks forming the four *Ollin* wings with 4 crossing intersections. |
| **Stage 5-7** | `naucampa` | **Apex of Teocalli** | **4 Paths** | Summit of the great stepped Tenochtitlan pyramid overlooking the 4 cardinal causeways of the lake city. | 4 descending paths wrapping down 4 stepped pyramid terraces from a summit frog vantage point. |
| **Stage 6-7** | `tezcatla` | **Obsidian Mirror** | **4 Paths** | Secret divination temple of black scrying mirrors sacred to *Tezcatlipoca*. | 4 sweeping curves orbiting 4 circular obsidian mirrors across the four quadrants. |
| **Stage 7-8** | `cuauhxicalli` | **Vessel of the Sun** | **5 Paths** | Giant basalt ceremonial bowl (*Cuauhxicalli*) holding sacred offerings in the court of *Tonatiuh*. | 5 tracks entering from 5 Aztec cardinal/ritual angles and spiraling around the circular vessel rim. |
| **Stage 8-8** | `chicomoztoc` | **Cavern of Origins** | **5 Paths** | *Chicomoztoc*, the sacred subterranean cavern complex of the seven ancestral Aztec tribes. | 5 multi-tier cave passages weaving behind natural stalactite pillars that partially obstruct sightlines. |
| **Stage 9-8** | `coatlicue` | **Grasp of Coatlicue** | **5 Paths** | Monolithic shrine of the earth/death mother goddess skirted in woven venomous serpents. | 5 tightly braided circular paths mimicking intertwined twin-cobra scales without merging. |

---

## 4. Stages 10–12: Dual Stage-Exclusive Unique Levels per Stage (6 and 7 Curves)

Each of Stages 10, 11, and 12 receives **two distinct unique maps** (`-8` with 6 curves and `-9` with 7 curves):

| Stage Slot | Level ID | Display Name | Curves | Aztec Temple & Aesthetic Theme | Track & Gimmick Concept |
| :---: | :--- | :--- | :---: | :--- | :--- |
| **Stage 10-8** | `mictlantec` | **Gate of Mictlan** | **6 Paths** | Basalt gate of the first underworld realm ruled by *Mictlantecuhtli*. | 6 symmetrical hexagonal stone-pillar lanes firing inward from 60-degree intervals toward a central gate skull. |
| **Stage 10-9** | `apochcalocan` | **Mists of Apochcalocan** | **7 Paths** | Misty underworld tier shrouded in blinding white *copal* incense smoke and freezing winds. | 7 overlapping organic curves weaving beneath drifting white smoke gaps. |
| **Stage 11-8** | `tlaltecuhtli` | **Fangs of the Earth** | **6 Paths** | Carved stone floor relief of the ravenous earth deity thirsting for offerings. | 6 eccentric radiating curves demanding rapid, continuous 360-degree frog aiming. |
| **Stage 11-9** | `xiuhmolpilli` | **The Binding of Years** | **7 Paths** | Midnight New Fire altar marking the close of the sacred 52-year calendar cycle. | 7 tightly packed concentric spirals braided like the 52 ceremonial wood bundle sticks. |
| **Stage 12-8** | `huitzilocore` | **Bastion of the Sun** | **6 Paths** | High zenith fortress temple of the sun and war deity *Huitzilopochtli*. | 6 sharply undulating tracks shaped like extended ceremonial hummingbird war-wings. |
| **Stage 12-9** | `tianquiztli` | **Altar of the Pleiades** | **7 Paths** | Summit astronomy sanctuary aligned with the Pleiades star cluster (*Tianquiztli*) — **Temple 4 climax**. | 7 high-speed cosmic orbits revolving around a golden solar disk before Stage 13 unlocks. |

---

## 5. Stage 13: Solar System Cosmic Temple (8 Planet Levels, Sequential 1 -> 8 Paths)

Stage 13 expands vanilla's single `space` stage into an **8-level Solar System progression**, escalating strictly from **1 path at Mercury (`13-1`)** up to **8 simultaneous paths at Neptune (`13-8`)**:

| Slot | Planet | Level ID | Display Name | Paths | Cosmic Aztec Temple Concept | Track & Special Gimmick |
| :---: | :--- | :--- | :--- | :---: | :--- | :--- |
| **13-1** | **Mercury** | `mercury` | **Sanctum of Paynal** | **1 Path** | Shrine of the swift solar herald skimming closest to the blazing sun. | **Extreme Elliptical Orbit**: Single flat eccentric solar oval where spheres crawl at aphelion and whip past at perihelion. |
| **13-2** | **Venus** | `venus` | **Spire of the Morning Star** | **2 Paths** | Watchtower of the Morning Star war deity *Tlahuizcalpantecuhtli*. | **Retrograde Dual Rotation**: Two retrograde counter-rotating paths shrouded amidst drifting sulfuric golden mist. |
| **13-3** | **Earth** | `earth` | **Citadel of Tonantzin** | **3 Paths** | Sanctuary of life guarded by emerald skies and azure oceans. | **Orbital Harmony Triad**: Three interlocking planetary-lunar gravity arcs co-orbiting Earth and Moon focal rings. |
| **13-4** | **Mars** | `mars` | **Domain of the Red Warrior** | **4 Paths** | Iron-oxide canyon citadel of the crimson warrior clan. | **Twin Moon Obstacles**: Four basalt crater canyon tracks crossed periodically by orbiting Phobos and Deimos shadow blockers. |
| **13-5** | **Jupiter** | `jupiter` | **Eye of the Smoking Mirror** | **5 Paths** | Temple of the Great Red Storm viewed as the smoking obsidian mirror of *Tezcatlipoca*. | **5 Counter-Flowing Coriolis Bands**: Five horizontal storm belts moving in alternating opposing directions around the storm vortex. |
| **13-6** | **Saturn** | `saturn` | **Crown of Mixcoatl** | **6 Paths** | Crown of the cosmic hunting deity set in glistening rings of ice crystals. | **Hexagonal Ice-Ring Vortex**: Six concentric orbital ring tracks weaving smoothly into Saturn's polar hexagon skull. |
| **13-7** | **Uranus** | `uranus` | **Vault of the Tilted Sky** | **7 Paths** | Ice-wind temple of *Ehecatl* aboard a world tilted 98 degrees on its side. | **7-Lane Vertical Polar Tilt**: Seven steep vertical top-to-bottom tracks subverting standard horizontal/circular instincts. |
| **13-8** | **Neptune** | `neptune` | **Abyss of the Final Sea** | **8 Paths** | **FINAL BOSS STAGE 13**: Abyssal cryo-ocean of *Chalchiuhtlicue* at the Kuiper frontier. | **8-Path Supersonic Cryo-Tempest**: Eight ultra-high-speed tracks dodging liquid-nitrogen Triton geysers into the final black singularity. |

---

## 6. Current Package Status vs Full Compleluxe Target (`Stage 1`–`Stage 13`)

Currently bundled inside `assets/full-game/levels/`:
- **Implemented Main Compleluxe Levels (18)**: `spiral`, `claw`, `riverbed`, `targetglyph`, `blackswirley`, `turnaround`, `longrange` (all 7 Group A), `tiltspiral`, `underover`, `warshak`, `loopy`, `snakepit`, `groovefest`, `spaceinvaders` (all 7 Group B), `triangle`, `coaster`, `squaresville`, `tunnellevel` (Group C-1..C-4)
- **Implemented Stage-Exclusive Unique Level (1)**: `tzompantli` *(Stage 1-6)*
- **Placeholder (1)**: `dummy` *(Stage 13 temporary slot until `13-1`..`13-8` are authored)*

### Complete Stage-by-Stage Matrix (`levels.xml` Current vs Full Roadmap Target)

| Stage | Current `levels.xml` Rotation | Target Full Compleluxe Lineup (Main + Unique / Stage 13) |
| :---: | :--- | :--- |
| **Stage 1** *(1-1..1-6)* | `spiral`, `claw`, `riverbed`, `targetglyph`, `blackswirley`, `tzompantli` | **Complete**: `spiral`, `claw`, `riverbed`, `targetglyph`, `blackswirley` + `tzompantli` *(3P)* |
| **Stage 2** *(2-1..2-6)* | `tiltspiral`, `underover`, `warshak`, `loopy`, `snakepit` | `tiltspiral`, `underover`, `warshak`, `loopy`, `snakepit` + `xiuhcoatl` *(3P)* |
| **Stage 3** *(3-1..3-6)* | `triangle`, `coaster`, `squaresville`, `tunnellevel` | `triangle`, `coaster`, `squaresville`, `tunnellevel`, `serpents` + `cipactli` *(3P)* |
| **Stage 4** *(4-1..4-7)* | `spiral`, `claw`, `riverbed`, `targetglyph`, `blackswirley`, `turnaround` | `spiral`, `claw`, `riverbed`, `targetglyph`, `blackswirley`, `turnaround` + `nahuiollin` *(4P)* |
| **Stage 5** *(5-1..5-7)* | `tiltspiral`, `underover`, `warshak`, `loopy`, `snakepit`, `groovefest` | `tiltspiral`, `underover`, `warshak`, `loopy`, `snakepit`, `groovefest` + `naucampa` *(4P)* |
| **Stage 6** *(6-1..6-7)* | `triangle`, `coaster`, `squaresville`, `tunnellevel` | `triangle`, `coaster`, `squaresville`, `tunnellevel`, `serpents`, `overunder` + `tezcatla` *(4P)* |
| **Stage 7** *(7-1..7-8)* | `spiral`, `claw`, `riverbed`, `targetglyph`, `blackswirley`, `turnaround`, `longrange` | `spiral`, `claw`, `riverbed`, `targetglyph`, `blackswirley`, `turnaround`, `longrange` + `cuauhxicalli` *(5P)* |
| **Stage 8** *(8-1..8-8)* | `tiltspiral`, `underover`, `warshak`, `loopy`, `snakepit`, `groovefest`, `spaceinvaders` | `tiltspiral`, `underover`, `warshak`, `loopy`, `snakepit`, `groovefest`, `spaceinvaders` + `chicomoztoc` *(5P)* |
| **Stage 9** *(9-1..9-8)* | `triangle`, `coaster`, `squaresville`, `tunnellevel` | `triangle`, `coaster`, `squaresville`, `tunnellevel`, `serpents`, `overunder`, `inversespiral` + `coatlicue` *(5P)* |
| **Stage 10** *(10-1..10-9)* | `spiral`, `claw`, `riverbed`, `targetglyph`, `blackswirley`, `turnaround`, `longrange` | `spiral`..`longrange` *(10-1..10-7)* + `mictlantec` *(6P, 10-8)* + `apochcalocan` *(7P, 10-9)* |
| **Stage 11** *(11-1..11-9)* | `tiltspiral`, `underover`, `warshak`, `loopy`, `snakepit`, `groovefest`, `spaceinvaders` | `tiltspiral`..`spaceinvaders` *(11-1..11-7)* + `tlaltecuhtli` *(6P, 11-8)* + `xiuhmolpilli` *(7P, 11-9)* |
| **Stage 12** *(12-1..12-9)* | `triangle`, `coaster`, `squaresville`, `tunnellevel` | `triangle`..`inversespiral` *(12-1..12-7)* + `huitzilocore` *(6P, 12-8)* + `tianquiztli` *(7P, 12-9)* |
| **Stage 13** *(13-1..13-8)* | `dummy` *(placeholder)* | `mercury` *(1P)*, `venus` *(2P)*, `earth` *(3P)*, `mars` *(4P)*, `jupiter` *(5P)*, `saturn` *(6P)*, `uranus` *(7P)*, `neptune` *(8P)* |
