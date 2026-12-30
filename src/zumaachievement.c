/*
 * zumaachievement.c - ZuCompleluxe Achievements, Trophies & Rewards Engine
 *
 * Pure-retail UI powered by 12 procedurally synthesized images (0 embedded assets),
 * 100% editable and resolution-adaptive properties/layout.xml integration
 * (<MainMenu><TrophiesBtn>, <AchievementsScreen>, <RewardsScreen>),
 * interior border masking (ach_border_overlay.png) clamping rows & scrollbar,
 * 85 achievements (48 icon slots, 5 tiers, 2755 pts), 6 reward categories,
 * atomic CRC-32 per-profile persistence, and cross-edition VC70+VC80 AOB hooks.
 */
#define ZAC_BUILD
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zuma_abi.h"
#include "zuma_conf_path.h"
#include "zuma_hook_util.h"
#include "zuma_alg_synth.h"
#include "zumaachievement.h"
#include "zac_jpeg_writer.h"
#include "zc_ach_assets.h"

/* ------------------------------ Logging (Only if zumatest.log exists) ------------------------------ */

static void logf_(const char *fmt, ...)
{
    char gdir[MAX_PATH] = {0};
    char logpath[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    FILE *f = NULL;
    if (gdir[0] && strlen(gdir) + 16 < MAX_PATH) {
        snprintf(logpath, sizeof(logpath), "%s\\zumatest.log", gdir);
        if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES) f = fopen(logpath, "a");
    }
    if (!f && GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        f = fopen("zumatest.log", "a");
    }
    if (!f) return;
    fprintf(f, "[%8lu][ZAC] ", (unsigned long)GetTickCount());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

/* ------------------------------ Types & Constants ------------------------------ */

enum {
    TIER_LOCKED = 0,
    TIER_BRONZE = 1,
    TIER_SILVER = 2,
    TIER_GOLD   = 3,
    TIER_PLAT   = 4,
    TIER_COSMIC = 5
};

enum {
    ZAC_MODAL_NONE         = 0,
    ZAC_MODAL_ACHIEVEMENTS = 1,
    ZAC_MODAL_REWARDS      = 2,
    ZAC_MODAL_CARD         = 3
};

static const int k_tier_pts[6] = { 0, 10, 20, 35, 50, 60 };
static const char *const k_tier_names[6] = { "LOCKED", "BRONZE", "SILVER", "GOLD", "PLATINUM", "COSMIC" };
static const uint32_t k_tier_rgb[6] = {
    0xA8AEA0u, /* Locked   */
    0xCD7F32u, /* Bronze   */
    0xC0C8D4u, /* Silver   */
    0xFFD700u, /* Gold     */
    0x7CE8FFu, /* Platinum */
    0xC074FFu  /* Cosmic   */
};

typedef struct {
    const char *id;
    const char *title;
    const char *desc;
    uint8_t tier;       /* 1..5 */
    uint8_t slot;       /* 0..47 icon atlas slot */
    uint8_t pip_group;  /* 0 if standalone, else 1..17 */
    uint8_t pip_idx;    /* 0-based index within pip_group */
    uint8_t fg_only;    /* 1 if requires Full-Game maps */
} ZacAchDef;

/* Complete 85-achievement catalog matching docs/achievement_system_roadmap.md Section 4.
 * Counts: 15 Bronze (150) + 18 Silver (360) + 29 Gold (1015) + 15 Platinum (750) + 8 Cosmic (480) = 2755 pts. */
static const ZacAchDef k_ach_defs[ZAC_TOTAL_ACHIEVEMENTS] = {
    /* Cat 1: Gap Shot Mastery (#1-#8) */
    { "GAP_SINGLE",           "Thread the Needle",         "Score a Single Gap Bonus for the first time.",              1,  0,  1, 0, 0 },
    { "GAP_DOUBLE",           "Double Piercer",            "Pierce 2 chain gaps in a single shot.",                     2,  0,  1, 1, 0 },
    { "GAP_TRIPLE",           "Triple Eclipse",            "Pierce 3 chain gaps in a single shot.",                     3,  0,  1, 2, 0 },
    { "GAP_QUAD",             "Quadruple Singularity",     "Score a 4x+ Gap Bonus in a single shot.",                   4,  0,  1, 3, 0 },
    { "GAP_TIGHT_5K",         "Razor's Edge",              "Score >= 1,000 points from a single Gap Bonus.",            3,  1,  0, 0, 0 },
    { "GAP_STREAK_3",         "Gap Sniper",                "Land 3 consecutive shots with Gap Bonus.",                  3,  2,  0, 0, 0 },
    { "GAP_STAGE_25",         "Master of the Void",        "Accumulate 25 Gap Shots in a single stage.",                2,  3,  0, 0, 0 },
    { "GAP_TOTAL_500",        "Horizon Threader",          "Accumulate 500 lifetime Gap Shots.",                        4,  4,  0, 0, 0 },
    /* Cat 2: Combo & Chain Reactions (#9-#18) */
    { "COMBO_3X",             "Magnetic Spark",            "Trigger a 3x Combo from a single shot.",                    1,  5,  2, 0, 0 },
    { "COMBO_5X",             "Domino Catalyst",           "Trigger a 5x Combo from a single shot.",                    2,  5,  2, 1, 0 },
    { "COMBO_7X",             "Tectonic Cascade",          "Trigger a 7x Combo from a single shot.",                    3,  5,  2, 2, 0 },
    { "COMBO_9X",             "Aztec Supernova",           "Trigger a 9x+ Combo from a single shot.",                   4,  5,  2, 3, 0 },
    { "CHAIN_10X",            "Rhythm of the Frog",        "Reach a 10x Chain Bonus streak.",                           1,  6,  3, 0, 0 },
    { "CHAIN_20X",            "Unbroken Focus",            "Reach a 20x Chain Bonus streak.",                           2,  6,  3, 1, 0 },
    { "CHAIN_30X",            "Trance of Tonatiuh",        "Reach a 30x Chain Bonus streak.",                           3,  6,  3, 2, 0 },
    { "CHAIN_50X",            "Godlike Precision",         "Reach a 50x Chain Bonus streak.",                           5,  6,  3, 3, 0 },
    { "ACC_100_PCT",          "Deadeye Idol",              "Clear a level with 100% shot accuracy.",                    4,  7,  0, 0, 0 },
    { "GAP_INTO_COMBO4",      "Chain Reactionist",         "Trigger a 4x+ Combo starting from a Gap Shot.",             3,  8,  0, 0, 0 },
    /* Cat 3: Adventure Mode & Secret Temple 5 (#19-#31) */
    { "ADV_TEMPLE_1",         "Initiate of Zukulkan",      "Clear Temple 1 (Stages 1-3) in Adventure.",                 1,  9,  4, 0, 0 },
    { "ADV_TEMPLE_2",         "Serpent's Blessing",        "Clear Temple 2 (Stages 4-6) in Adventure.",                 2,  9,  4, 1, 0 },
    { "ADV_TEMPLE_3",         "Conqueror of Popo Poyolli", "Clear Temple 3 (Stages 7-9) in Adventure.",                 3,  9,  4, 2, 0 },
    { "ADV_TEMPLE_4",         "Keeper of Secret Shrine",   "Clear Temple 4 (Stages 10-12) in Adventure.",               3,  9,  4, 3, 0 },
    { "ADV_CLIMAX_3PATH",     "Skull & Serpent Sanctums",  "Clear Temple 1 climax levels (1-6, 2-6, 3-6).",             1, 10,  5, 0, 1 },
    { "ADV_CLIMAX_4_5PATH",   "Fifth Sun Tremor",          "Clear Temple 2-3 climax levels (4-7..9-8).",                2, 10,  5, 1, 1 },
    { "ADV_CLIMAX_6_7PATH",   "Underworld & Pleiades",     "Clear Temple 4 dual climax levels (10-8..12-9).",           3, 10,  5, 2, 1 },
    { "ADV_TEMPLE_5_ENTER",   "Ribbit? (In Space?)",       "Unlock and enter Secret Temple 5 (Stage 13).",              3, 11,  6, 0, 1 },
    { "ADV_PLANETS_INNER",    "Inner Orbit Guardian",      "Clear Mercury, Venus, Earth, and Mars (13-1..13-4).",       3, 11,  6, 1, 1 },
    { "ADV_PLANETS_GIANTS",   "Gas Giant Voyager",         "Clear Jupiter and Saturn (13-5, 13-6).",                    4, 11,  6, 2, 1 },
    { "ADV_PLANETS_OUTER",    "Lord of the Eight Worlds",  "Clear Uranus and Neptune Final Boss (13-7, 13-8).",         5, 11,  6, 3, 1 },
    { "ADV_TEMPLE_DEATHLESS", "Immortal Stone Frog",       "Complete a full Temple without losing a life.",             4, 12,  0, 0, 0 },
    { "ADV_FULL_NO_GAMEOVER", "Flawless Prophecy",         "Complete Adventure without any Game Over.",                 5, 13,  0, 0, 0 },
    /* Cat 4: Gauntlet Mode Mastery (#32-#44) */
    { "GAUNT_FIRST_RABBIT",   "Hopping Apprentice",        "Complete a Rabbit stage on any Gauntlet map.",              1, 14,  7, 0, 0 },
    { "GAUNT_FIRST_EAGLE",    "Wings of the Eagle",        "Reach Eagle rank on any Gauntlet map.",                     1, 14,  7, 1, 0 },
    { "GAUNT_FIRST_JAGUAR",   "Fangs of the Jaguar",       "Reach Jaguar rank on any Gauntlet map.",                    2, 14,  7, 2, 0 },
    { "GAUNT_FIRST_SUNGOD",   "Ascension of the Sun God",  "Reach Sun God rank on any Gauntlet map.",                   3, 14,  7, 3, 0 },
    { "GAUNT_FIRST_SUNGOD8",  "Beyond Divinity (SG 8+)",   "Reach Sun God 8+ (12 colors) on a Gauntlet map.",           3, 15,  8, 0, 0 },
    { "GAUNT_FIRST_LVL10",    "Solar Overlord (SG 10+)",   "Survive Sun God Level 10+ in Gauntlet.",                    4, 15,  8, 1, 0 },
    { "GAUNT_FIRST_LVL15",    "Eternal Eclipse (SG 15+)",  "Survive Sun God Level 15+ in Gauntlet.",                    5, 15,  8, 2, 0 },
    { "GAUNT_ALL_RABBIT",     "Wilderness Scout",          "Complete Rabbit on ALL active Gauntlet maps.",              2, 16,  9, 0, 0 },
    { "GAUNT_ALL_EAGLE",      "Sky Sovereign",             "Reach Eagle on ALL active Gauntlet maps.",                  3, 16,  9, 1, 0 },
    { "GAUNT_ALL_JAGUAR",     "Apex Predator",             "Reach Jaguar on ALL active Gauntlet maps.",                 3, 16,  9, 2, 0 },
    { "GAUNT_ALL_SUNGOD",     "Pantheon of the Sun",       "Reach Sun God on ALL active Gauntlet maps.",                4, 16,  9, 3, 0 },
    { "GAUNT_ALL_SUNGOD_BOTH","Twin Trials of the Sun",    "Sun God on all maps in Practice & Survival.",               4, 17, 10, 0, 0 },
    { "GAUNT_ALL_SUNGOD8",    "Omnipotent Compleluxe God", "Sun God 8+ across ALL active Gauntlet maps.",               5, 17, 10, 1, 0 },
    /* Cat 5: ZuCompleluxe Engine Specials (#45-#53) */
    { "ENG_COLOR_8",          "Chromatic Expansion",       "Win a level with 8 active sphere colors.",                  2, 18, 11, 0, 0 },
    { "ENG_COLOR_10",         "Deca-Spectrum",             "Win a level with 10 active sphere colors.",                 3, 18, 11, 1, 0 },
    { "ENG_COLOR_12_DEATHLESS","The Twelve Sacred Hues",   "Win a 12-color level without losing a life.",               4, 18, 11, 2, 0 },
    { "ENG_PATH_3",           "Tri-Track Conductor",       "Win a level with 3+ simultaneous paths.",                   2, 19, 12, 0, 0 },
    { "ENG_PATH_5",           "Penta-Labyrinth",           "Win a level with 5+ simultaneous paths.",                   3, 19, 12, 1, 0 },
    { "ENG_PATH_7",           "Hepta-Vortex Master",       "Win a level with 7+ simultaneous paths.",                   4, 19, 12, 2, 0 },
    { "ENG_PATH_8",           "Octa-Path Sovereign",       "Win a level with 8+ simultaneous paths.",                   5, 19, 12, 3, 0 },
    { "ENG_PORTAL_KILL",      "Quantum Leap",              "Destroy a sphere <= 2s after teleport exit.",               2, 20,  0, 0, 0 },
    { "ENG_COLORBLIND_STAGE", "Sight of the Ancients",     "Clear a full stage with Colorblind Mode ON.",               1, 21,  0, 0, 0 },
    /* Cat 6: Speedrun & Ace Time (#54-#59) */
    { "SPEED_FIRST_ACE",      "Swift Talon",               "Beat Ace / Par Time on any level.",                         1, 22, 13, 0, 0 },
    { "SPEED_HALF_PAR",       "Lightning of Ehecatl",      "Clear a level in <= 50% of its Ace Time.",                  3, 23,  0, 0, 0 },
    { "SPEED_SUB_30S",        "Sub-30 Blitz",              "Clear any Adventure level under 30 seconds.",               3, 24,  0, 0, 0 },
    { "SPEED_STAGE_ALL_ACE",  "Stage of Aces",             "Beat Ace Time on every level in a Stage.",                  4, 25,  0, 0, 0 },
    { "SPEED_TOTAL_50_ACE",   "Chronos of Tenochtitlan",   "Earn 50 cumulative lifetime Ace bonuses.",                  3, 22, 13, 1, 0 },
    { "SPEED_ZUMA_20S",       "Instant Zuma!",             "Fill the ZUMA! bar within 20 seconds.",                     3, 26,  0, 0, 0 },
    /* Cat 7: Powerups, Coins & High Score (#60-#72) */
    { "COIN_FIRST",           "Numismatist",               "Collect a spinning Golden Coin.",                           1, 27, 14, 0, 0 },
    { "COIN_STREAK_5",        "Greed of the Golden Idol",  "Collect 5 Golden Coins in a single level.",                 3, 28,  0, 0, 0 },
    { "COIN_TOTAL_100",       "Treasure Hoarder",          "Collect 100 lifetime Golden Coins.",                        2, 27, 14, 1, 0 },
    { "BOMB_KILL_18",         "Demolition Frog",           "Destroy 18+ spheres with one Bomb blast.",                  3, 29, 15, 0, 0 },
    { "BOMB_KILL_28",         "Nuclear Detonation",        "Destroy 28+ spheres with one Bomb blast.",                  4, 29, 15, 1, 0 },
    { "PWR_SLOW_BACK",        "Time Bender",               "Run Slow and Backwards powerups together.",                 1, 30,  0, 0, 0 },
    { "PWR_ALL_FOUR",         "Full Arsenal",              "Use all 4 classic powerups in one level.",                  2, 31,  0, 0, 0 },
    { "PWR_PURIST_STAGE7",    "Purist Stone",              "Clear Stage 7+ with zero powerups used.",                   3, 32,  0, 0, 0 },
    { "LIVES_10",             "Army of Frogs",             "Hold 10 Extra Frog Lives at once.",                         3, 33, 16, 0, 0 },
    { "LIVES_25",             "Immortal Dynasty",          "Hold 25 Extra Frog Lives at once.",                         4, 33, 16, 1, 0 },
    { "SCORE_500K",           "Half-Millionaire",          "Reach 500,000 points in a single run.",                     2, 34, 17, 0, 0 },
    { "SCORE_1M",             "Millionaire of Zuma",       "Reach 1,000,000 points in a single run.",                   3, 34, 17, 1, 0 },
    { "SCORE_5M",             "Five-Million Legend",       "Reach 5,000,000 points in a single run.",                   5, 34, 17, 2, 0 },
    /* Cat 8: Clutch Saves, Challenge & Easter Eggs (#73-#85) */
    { "CLUTCH_JAWS_5PCT",     "Jaws of Death",             "Win after spheres reach final 5% peril zone.",              3, 35,  0, 0, 0 },
    { "CLUTCH_MULTI_SKULL",   "Multi-Skull Panic",         "Win after 2+ Golden Skulls open together.",                 4, 36,  0, 0, 0 },
    { "CLUTCH_LAST_LIFE",     "Last Frog Standing",        "Clear a Stage on your very last life.",                     2, 37,  0, 0, 0 },
    { "CHAL_NO_SWAP",         "No Second Thoughts",        "Win a level without right-click ball swap.",                2, 38,  0, 0, 0 },
    { "CHAL_SWAP_50",         "Indecisive Frog",           "Swap balls 50+ times in one level and win.",                1, 39,  0, 0, 0 },
    { "CHAL_PACIFIST_15S",    "Pacifist Panic",            "Fire zero shots for first 15s, then win.",                  3, 40,  0, 0, 0 },
    { "CHAL_CLEAN_SWEEP",     "Clean Sweep",               "Win via magnetic Combo rollback cascade.",                  2, 41,  0, 0, 0 },
    { "CHAL_COLOR_EXTINCT",   "Colors of the Wind",        "Eradicate 1 color within 25s after ZUMA!.",                 2, 42,  0, 0, 0 },
    { "CHAL_ZERO_TRAIL",      "Close Call Coincidence",    "Win with trail bonus <= 100 pts from skull.",               1, 43,  0, 0, 0 },
    { "CHAL_MAX_TRAIL_5K",    "Max Trail Jackpot",         "Earn >= 5,000 pts from path trail bonus.",                  3, 44,  0, 0, 0 },
    { "SEC_CREDITS_WATCH",    "Curious Explorer",          "Open the ZuCompleluxe Credits screen.",                     1, 45,  0, 0, 0 },
    { "SEC_2D_CLASSIC",       "Retro Purist",              "Win a level with 3-D Visual Accel OFF.",                    1, 46,  0, 0, 0 },
    { "COSMIC_PLATINUM_ALL",  "Supreme Zuma Compleluxe",   "Unlock all other 84 ZuCompleluxe trophies.",                5, 47,  0, 0, 0 }
};

/* Reward Definitions (toggleable unlocked items displayed in Rewards Screen) */
enum {
    REW_CAT_SKIN    = 0,
    REW_CAT_VFX     = 1,
    REW_CAT_TITLE   = 2,
    REW_CAT_MUTATOR = 3,
    REW_CAT_PERK    = 4
};

typedef struct {
    const char *id;
    const char *short_name;
    const char *title;
    const char *desc;
    const char *unlock_hint;
    uint8_t cat;
    uint8_t icon_slot;
    uint8_t tier;
    int     val;
} ZacRewardDef;

static const ZacRewardDef k_rewards[] = {
    { "SKIN_DEFAULT",   "CLASSIC",     "Stone Frog (Classic)",    "Original PopCap carved stone idol.",           "Unlocked by default.",                 REW_CAT_SKIN,     0, 1, 0 },
    { "SKIN_EMERALD",   "EMERALD",     "Emerald Jade Frog",       "Translucent jade tint with gold trim.",        "20 Achievements or Temple 3 clear.",   REW_CAT_SKIN,     1, 2, 1 },
    { "SKIN_OBSIDIAN",  "OBSIDIAN",    "Obsidian Mirror Frog",    "Volcanic black glass veined with magma.",      "Temple 4 clear or all Gap trophies.",  REW_CAT_SKIN,     2, 3, 2 },
    { "SKIN_SUNGOD",    "SUN GOD",     "Golden Sun God Frog",     "Radiant metallic gold idol & solar glow.",     "Pantheon of the Sun (all SG maps).",   REW_CAT_SKIN,     3, 4, 3 },
    { "SKIN_COSMIC",    "COSMIC",      "Cosmic Nebula Frog",      "Indigo starfield idol with cosmic sheen.",     "Immortal Stone Frog or 13-8 Neptune.", REW_CAT_SKIN,     4, 5, 4 },
    { "SKIN_PRISMATIC", "PRISMATIC",   "Prismatic Compleluxe",    "Cycles smoothly across 12 Sacred Hues.",       "Unlock 85/85 Achievements.",           REW_CAT_SKIN,     5, 5, 5 },
    { "VFX_LASER",      "ACC LASER",   "Custom Accuracy Laser",   "Raycast-stopped golden/cyan aim beam.",        "30x Chain or 100% Accuracy.",          REW_CAT_VFX,      6, 3, 1 },
    { "VFX_BOMB",       "NOVA BOMB",   "Aztec Nova Bomb Blast",   "Triple shockwave & solar ray bomb blast.",     "Demolition Frog or Sun God 8+.",       REW_CAT_VFX,      7, 3, 2 },
    { "VFX_POP",        "SOLAR POP",   "Crystalline Sphere Pop",  "Color-matched shard burst on every match.",    "5x Combo or 25 Achievements.",         REW_CAT_VFX,     18, 2, 4 },
    { "VFX_COMBO",      "AURA WAVE",   "Combo Energy Aura Wave",  "Expanding gold/cyan wave on Combo & Gap.",     "Triple Gap or 7x Combo.",              REW_CAT_VFX,     19, 3, 8 },
    { "VFX_TRAIL",      "COMET TAIL",  "Comet Shot Trail",        "Luminous fading mote tail behind shots.",      "Quad Gap or 500 lifetime Gaps.",       REW_CAT_VFX,     20, 4, 16 },
    { "VFX_PATH_START", "SOLAR PATH",  "Path-Start Conduit Trail", "Solar comet trail on path intro & danger zone.", "Tri-Track Conductor or 15 Achievements.", REW_CAT_VFX,  21, 2, 32 },
    { "VFX_END_TRAIL",  "SKULL TRAIL", "Victory Score Conduit",    "Radiant tribute ribbon & skull burst on win.",   "Max Trail Jackpot or 35 Achievements.",   REW_CAT_VFX,  22, 3, 64 },
    { "TITLE_SEEKER",   "SEEKER",      "Title: Temple Seeker",    "Bronze carved Welcome title & trim.",          "Unlock 10 Achievements.",              REW_CAT_TITLE,    8, 1, 1 },
    { "TITLE_PIERCER",  "PIERCER",     "Title: Gap Piercer",      "Silver animated glint sweep Welcome title.",   "Unlock 25 Achievements.",              REW_CAT_TITLE,    9, 2, 2 },
    { "TITLE_PRIEST",   "PRIEST",      "Title: High Priest",      "Gold pulsing wave aura Welcome title.",        "Unlock 45 Achievements.",              REW_CAT_TITLE,   10, 3, 3 },
    { "TITLE_CHAMP",    "CHAMPION",    "Title: Fifth Sun Champ",  "Platinum cyan wave + star glints title.",      "Unlock 65 Achievements.",              REW_CAT_TITLE,   11, 4, 4 },
    { "TITLE_SUPREME",  "SUPREME",     "Title: Supreme Sovereign","Cosmic rainbow wave + Sun God Crown.",         "Unlock 85/85 Achievements.",           REW_CAT_TITLE,   12, 5, 5 },
    { "MUT_CHAOS12",    "12-COLOR",    "Mutator: 12-Color Chaos", "Force 12 sphere hues on any map.",             "Win 12-color level deathless.",        REW_CAT_MUTATOR, 13, 4, 1 },
    { "MUT_IRONFROG",   "IRON FROG",   "Mutator: Iron Frog",      "One-hit challenge (lives capped at 1).",       "Complete a Temple deathless.",         REW_CAT_MUTATOR, 14, 4, 2 },
    { "MUT_GLYPHS",     "GOLD GLYPH",  "Mutator: Golden Glyphs",  "Aztec gold gleam on Colorblind symbols.",      "Sight of Ancients + 40 trophies.",     REW_CAT_MUTATOR, 15, 3, 4 },
    { "PERK_CURSOR",    "AZTEC CURS",  "Golden Aztec Cursor",     "32x32 sculpted gold & emerald ARGB cursor.",   "Collect 100 Golden Coins.",            REW_CAT_PERK,    16, 2, 1 }
};
#define ZAC_REWARD_COUNT ((int)(sizeof(k_rewards) / sizeof(k_rewards[0])))

/* ------------------------------ XML Layout Schema ------------------------------ */

typedef struct {
    int visible;
    int x, y, w, h;
} ZacRectCfg;

typedef struct {
    int x, w;
    int columns;
    int col_gap;
    int top_pad, bottom_pad, row_gap;
    int item_h;
    int icon_size, frame_size;
    int pip_size, pip_gap, pip_offset_y;
    int text_offset_x;
    float title_scale, desc_scale, badge_scale;
    int title_dy, desc1_dy, desc2_dy, badge_dy, divider_dy;
} ZacGridCfg;

enum {
    ZAC_TOAST_MODE_FIXED    = 0,
    ZAC_TOAST_MODE_QUADRANT = 1,
    ZAC_TOAST_MODE_VERTICAL = 2
};

typedef struct {
    int   visible;
    int   x, y, w, h;
    int   margin_x, top_y, bottom_y;
    int   adaptive_mode;
    int   lock_on_spawn;
    int   close_btn;
    int   pause_on_hover;
    int   duration_ms;
    float idle_alpha;
    float hover_alpha;
} ZacToastCfg;

typedef struct {
    int x, w;
    int max_per_row;
    int tile_w, tile_h, tile_gap;
    int header_h, section_gap;
    int top_pad, bottom_pad;
    int icon_size, frame_size;
    int detail_bar_h;
} ZacShelfCfg;

typedef struct {
    int space_w, space_h;
    ZacRectCfg back_btn;
    ZacRectCfg right_btn;
    ZacRectCfg progress_bar;
    int content_mask_enabled;
    ZacRectCfg viewport;
    ZacRectCfg scrollbar;
    ZacGridCfg grid;
    ZacShelfCfg shelf;
    ZacToastCfg toast_cfg;
} ZacScreenLayout;

typedef struct {
    int mm_space_w, mm_space_h;
    int mm_has_space;
    int trophies_has_rect;
    ZacRectCfg trophies_btn;
    ZacScreenLayout ach;
    ZacScreenLayout rew;
    FILETIME last_mtime;
    int has_mtime;
} ZacLayoutCfg;

static ZacLayoutCfg g_lay;

static void set_default_layout(void)
{
    memset(&g_lay, 0, sizeof(g_lay));
    g_lay.mm_space_w = 640;
    g_lay.mm_space_h = 480;
    g_lay.mm_has_space = 0;
    g_lay.trophies_has_rect = 0;
    g_lay.trophies_btn = (ZacRectCfg){ 1, 8, 288, 128, 192 };

    g_lay.ach.space_w = 640; g_lay.ach.space_h = 480;
    g_lay.ach.back_btn     = (ZacRectCfg){ 1,   8,  2,  93,  33 };
    g_lay.ach.right_btn    = (ZacRectCfg){ 1, 539,  2,  93,  33 };
    g_lay.ach.progress_bar = (ZacRectCfg){ 1,  46, 64, 548,  22 };
    g_lay.ach.content_mask_enabled = 1;
    g_lay.ach.viewport     = (ZacRectCfg){ 1,  15, 86, 609, 376 };
    g_lay.ach.scrollbar    = (ZacRectCfg){ 1, 604, 92,   8, 346 };
    g_lay.ach.toast_cfg.visible        = 1;
    g_lay.ach.toast_cfg.x              = 420;
    g_lay.ach.toast_cfg.y              = 34;
    g_lay.ach.toast_cfg.w              = 210;
    g_lay.ach.toast_cfg.h              = 36;
    g_lay.ach.toast_cfg.margin_x       = 10;
    g_lay.ach.toast_cfg.top_y          = 34;
    g_lay.ach.toast_cfg.bottom_y       = 434;
    g_lay.ach.toast_cfg.adaptive_mode  = ZAC_TOAST_MODE_QUADRANT;
    g_lay.ach.toast_cfg.lock_on_spawn  = 1;
    g_lay.ach.toast_cfg.close_btn      = 1;
    g_lay.ach.toast_cfg.pause_on_hover = 1;
    g_lay.ach.toast_cfg.duration_ms    = 4000;
    g_lay.ach.toast_cfg.idle_alpha     = 0.45f;
    g_lay.ach.toast_cfg.hover_alpha    = 1.0f;
    g_lay.ach.grid.x = 30; g_lay.ach.grid.w = 562;
    g_lay.ach.grid.columns = 2; g_lay.ach.grid.col_gap = 18;
    g_lay.ach.grid.top_pad = 16; g_lay.ach.grid.bottom_pad = 16; g_lay.ach.grid.row_gap = 16;
    g_lay.ach.grid.item_h = 60; g_lay.ach.grid.icon_size = 40; g_lay.ach.grid.frame_size = 44;
    g_lay.ach.grid.pip_size = 8; g_lay.ach.grid.pip_gap = 2; g_lay.ach.grid.pip_offset_y = 4;
    g_lay.ach.grid.text_offset_x = 52;
    g_lay.ach.grid.title_scale = 0.94f; g_lay.ach.grid.desc_scale = 0.92f; g_lay.ach.grid.badge_scale = 0.85f;
    g_lay.ach.grid.title_dy = -1; g_lay.ach.grid.desc1_dy = 16; g_lay.ach.grid.desc2_dy = 29;
    g_lay.ach.grid.badge_dy = 49; g_lay.ach.grid.divider_dy = 8;

    g_lay.rew = g_lay.ach;
    g_lay.rew.grid.row_gap = 14;
    g_lay.rew.grid.item_h = 62;
    g_lay.rew.shelf.x = 28;
    g_lay.rew.shelf.w = 564;
    g_lay.rew.shelf.max_per_row = 6;
    g_lay.rew.shelf.tile_w = 87;
    g_lay.rew.shelf.tile_h = 78;
    g_lay.rew.shelf.tile_gap = 8;
    g_lay.rew.shelf.header_h = 18;
    g_lay.rew.shelf.section_gap = 10;
    g_lay.rew.shelf.top_pad = 8;
    g_lay.rew.shelf.bottom_pad = 10;
    g_lay.rew.shelf.icon_size = 40;
    g_lay.rew.shelf.frame_size = 44;
    g_lay.rew.shelf.detail_bar_h = 52;
}

static int xml_attr(const char *start, const char *end, const char *name, char *out, size_t cap)
{
    size_t nlen = strlen(name);
    const char *p = start;
    while (p < end) {
        while (p < end && isspace((unsigned char)*p)) p++;
        if (p >= end || *p == '/' || *p == '>') break;
        const char *ks = p;
        while (p < end && *p != '=' && !isspace((unsigned char)*p) && *p != '/' && *p != '>') p++;
        size_t klen = (size_t)(p - ks);
        while (p < end && isspace((unsigned char)*p)) p++;
        if (p >= end || *p != '=') {
            if (p < end && (*p == '/' || *p == '>')) break;
            if (p < end) p++;
            continue;
        }
        p++;
        while (p < end && isspace((unsigned char)*p)) p++;
        if (p >= end || (*p != '"' && *p != '\'')) {
            if (p < end) p++;
            continue;
        }
        char q = *p++;
        const char *vs = p;
        while (p < end && *p != q) p++;
        size_t vlen = (size_t)(p - vs);
        if (p < end) p++;
        if (klen == nlen && _strnicmp(ks, name, nlen) == 0) {
            if (vlen >= cap) vlen = cap - 1;
            memcpy(out, vs, vlen);
            out[vlen] = '\0';
            return 1;
        }
    }
    return 0;
}

static void parse_space_attr(const char *s, int *out_w, int *out_h)
{
    int w = 0, h = 0;
    if (s && sscanf(s, "%dx%d", &w, &h) == 2 && w > 0 && h > 0) {
        *out_w = w; *out_h = h;
    }
}

static void parse_bool_attr(const char *s, int *out_v)
{
    if (!s || !s[0]) return;
    if (_stricmp(s, "false") == 0 || strcmp(s, "0") == 0) *out_v = 0;
    else *out_v = 1;
}

static void parse_rect_attrs(const char *a, const char *gt, ZacRectCfg *rc)
{
    char v[64];
    if (xml_attr(a, gt, "visible", v, sizeof(v))) parse_bool_attr(v, &rc->visible);
    if (xml_attr(a, gt, "x", v, sizeof(v))) rc->x = atoi(v);
    if (xml_attr(a, gt, "y", v, sizeof(v))) rc->y = atoi(v);
    if (xml_attr(a, gt, "w", v, sizeof(v))) rc->w = atoi(v);
    if (xml_attr(a, gt, "h", v, sizeof(v))) rc->h = atoi(v);
}

static void parse_grid_attrs(const char *a, const char *gt, ZacGridCfg *g)
{
    char v[64];
    if (xml_attr(a, gt, "x", v, sizeof(v))) g->x = atoi(v);
    if (xml_attr(a, gt, "w", v, sizeof(v))) g->w = atoi(v);
    if (xml_attr(a, gt, "columns", v, sizeof(v))) {
        int c = atoi(v);
        if (c < 1) c = 1;
        if (c > 6) c = 6;
        g->columns = c;
    }
    if (xml_attr(a, gt, "colGap", v, sizeof(v))) g->col_gap = atoi(v);
    if (xml_attr(a, gt, "topPad", v, sizeof(v))) g->top_pad = atoi(v);
    if (xml_attr(a, gt, "bottomPad", v, sizeof(v))) g->bottom_pad = atoi(v);
    if (xml_attr(a, gt, "rowGap", v, sizeof(v))) g->row_gap = atoi(v);
    if (xml_attr(a, gt, "itemH", v, sizeof(v))) g->item_h = atoi(v);
    if (xml_attr(a, gt, "iconSize", v, sizeof(v))) g->icon_size = atoi(v);
    if (xml_attr(a, gt, "frameSize", v, sizeof(v))) g->frame_size = atoi(v);
    if (xml_attr(a, gt, "pipSize", v, sizeof(v))) g->pip_size = atoi(v);
    if (xml_attr(a, gt, "pipGap", v, sizeof(v))) g->pip_gap = atoi(v);
    if (xml_attr(a, gt, "pipOffsetY", v, sizeof(v))) g->pip_offset_y = atoi(v);
    if (xml_attr(a, gt, "textOffsetX", v, sizeof(v))) g->text_offset_x = atoi(v);
    if (xml_attr(a, gt, "titleScale", v, sizeof(v))) g->title_scale = (float)atof(v);
    if (xml_attr(a, gt, "descScale", v, sizeof(v))) g->desc_scale = (float)atof(v);
    if (xml_attr(a, gt, "badgeScale", v, sizeof(v))) g->badge_scale = (float)atof(v);
    if (xml_attr(a, gt, "titleDy", v, sizeof(v))) g->title_dy = atoi(v);
    if (xml_attr(a, gt, "desc1Dy", v, sizeof(v))) g->desc1_dy = atoi(v);
    if (xml_attr(a, gt, "desc2Dy", v, sizeof(v))) g->desc2_dy = atoi(v);
    if (xml_attr(a, gt, "badgeDy", v, sizeof(v))) g->badge_dy = atoi(v);
    if (xml_attr(a, gt, "dividerDy", v, sizeof(v))) g->divider_dy = atoi(v);
    if (g->icon_size < 16) g->icon_size = 16;
    if (g->frame_size < g->icon_size) g->frame_size = g->icon_size;
    if (g->item_h < 32) g->item_h = 32;
}

static void parse_shelf_attrs(const char *a, const char *gt, ZacShelfCfg *s)
{
    char v[64];
    if (xml_attr(a, gt, "x", v, sizeof(v))) s->x = atoi(v);
    if (xml_attr(a, gt, "w", v, sizeof(v))) s->w = atoi(v);
    if (xml_attr(a, gt, "maxPerRow", v, sizeof(v))) s->max_per_row = atoi(v);
    if (xml_attr(a, gt, "tileW", v, sizeof(v))) s->tile_w = atoi(v);
    if (xml_attr(a, gt, "tileH", v, sizeof(v))) s->tile_h = atoi(v);
    if (xml_attr(a, gt, "tileGap", v, sizeof(v))) s->tile_gap = atoi(v);
    if (xml_attr(a, gt, "headerH", v, sizeof(v))) s->header_h = atoi(v);
    if (xml_attr(a, gt, "sectionGap", v, sizeof(v))) s->section_gap = atoi(v);
    if (xml_attr(a, gt, "topPad", v, sizeof(v))) s->top_pad = atoi(v);
    if (xml_attr(a, gt, "bottomPad", v, sizeof(v))) s->bottom_pad = atoi(v);
    if (xml_attr(a, gt, "iconSize", v, sizeof(v))) s->icon_size = atoi(v);
    if (xml_attr(a, gt, "frameSize", v, sizeof(v))) s->frame_size = atoi(v);
    if (xml_attr(a, gt, "detailBarH", v, sizeof(v))) s->detail_bar_h = atoi(v);
    if (s->max_per_row < 2) s->max_per_row = 2;
    if (s->max_per_row > 8) s->max_per_row = 8;
    if (s->tile_w < 48) s->tile_w = 48;
    if (s->tile_h < 48) s->tile_h = 48;
    if (s->icon_size < 16) s->icon_size = 16;
    if (s->frame_size < s->icon_size) s->frame_size = s->icon_size;
    if (s->detail_bar_h < 36) s->detail_bar_h = 36;
}

static int load_layout_xml(int force)
{
    char gdir[MAX_PATH] = {0}, lpath[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    snprintf(lpath, sizeof(lpath), "%s\\properties\\layout.xml", gdir[0] ? gdir : ".");

    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExA(lpath, GetFileExInfoStandard, &fad)) {
        if (!g_lay.ach.viewport.w) set_default_layout();
        return 0;
    }
    if (!force && g_lay.has_mtime &&
        CompareFileTime(&fad.ftLastWriteTime, &g_lay.last_mtime) == 0) {
        return 0;
    }

    FILE *f = fopen(lpath, "rb");
    if (!f) {
        if (!g_lay.ach.viewport.w) set_default_layout();
        return 0;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 2 * 1024 * 1024) { fclose(f); return 0; }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return 0; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);

    set_default_layout();
    g_lay.last_mtime = fad.ftLastWriteTime;
    g_lay.has_mtime = 1;

    int sec = 0; /* 0=none, 1=MainMenu, 2=AchievementsScreen, 3=RewardsScreen */
    const char *p = buf;
    while (*p) {
        const char *lt = strchr(p, '<');
        if (!lt) break;
        if (strncmp(lt, "<!--", 4) == 0) {
            const char *ce = strstr(lt + 4, "-->");
            p = ce ? ce + 3 : lt + 4;
            continue;
        }
        const char *ts = lt + 1;
        while (*ts && isspace((unsigned char)*ts)) ts++;
        const char *gt = strchr(ts, '>');
        if (!gt) break;
        p = gt + 1;
        if (*ts == '?' || *ts == '!') continue;
        if (*ts == '/') {
            const char *cn = ts + 1;
            while (*cn && isspace((unsigned char)*cn)) cn++;
            const char *ce = cn;
            while (ce < gt && !isspace((unsigned char)*ce) && *ce != '>') ce++;
            size_t cl = (size_t)(ce - cn);
            if ((cl == 8 && _strnicmp(cn, "MainMenu", 8) == 0) ||
                (cl == 18 && _strnicmp(cn, "AchievementsScreen", 18) == 0) ||
                (cl == 13 && _strnicmp(cn, "RewardsScreen", 13) == 0)) {
                sec = 0;
            }
            continue;
        }
        const char *te = ts;
        while (te < gt && !isspace((unsigned char)*te) && *te != '/') te++;
        size_t tl = (size_t)(te - ts);
        int self_close = (gt > te && gt[-1] == '/');
        char v[64];

        if (tl == 8 && _strnicmp(ts, "MainMenu", 8) == 0) {
            if (xml_attr(te, gt, "space", v, sizeof(v))) {
                parse_space_attr(v, &g_lay.mm_space_w, &g_lay.mm_space_h);
                g_lay.mm_has_space = 1;
            }
            if (!self_close) sec = 1;
        } else if (tl == 18 && _strnicmp(ts, "AchievementsScreen", 18) == 0) {
            if (xml_attr(te, gt, "space", v, sizeof(v))) parse_space_attr(v, &g_lay.ach.space_w, &g_lay.ach.space_h);
            if (!self_close) sec = 2;
        } else if (tl == 13 && _strnicmp(ts, "RewardsScreen", 13) == 0) {
            if (xml_attr(te, gt, "space", v, sizeof(v))) parse_space_attr(v, &g_lay.rew.space_w, &g_lay.rew.space_h);
            if (!self_close) sec = 3;
        } else if (sec == 1 && tl == 11 && _strnicmp(ts, "TrophiesBtn", 11) == 0) {
            char tmpv[32];
            if (xml_attr(te, gt, "x", tmpv, sizeof(tmpv)) || xml_attr(te, gt, "y", tmpv, sizeof(tmpv)) ||
                xml_attr(te, gt, "w", tmpv, sizeof(tmpv)) || xml_attr(te, gt, "h", tmpv, sizeof(tmpv))) {
                g_lay.trophies_has_rect = 1;
            }
            parse_rect_attrs(te, gt, &g_lay.trophies_btn);
        } else if (sec == 2 || sec == 3) {
            ZacScreenLayout *sl = (sec == 2) ? &g_lay.ach : &g_lay.rew;
            if (tl == 10 && _strnicmp(ts, "BackButton", 10) == 0) parse_rect_attrs(te, gt, &sl->back_btn);
            else if (sec == 2 && tl == 13 && _strnicmp(ts, "RewardsButton", 13) == 0) parse_rect_attrs(te, gt, &sl->right_btn);
            else if (sec == 3 && tl == 10 && _strnicmp(ts, "CardButton", 10) == 0) parse_rect_attrs(te, gt, &sl->right_btn);
            else if (tl == 11 && _strnicmp(ts, "ProgressBar", 11) == 0) parse_rect_attrs(te, gt, &sl->progress_bar);
            else if (tl == 11 && _strnicmp(ts, "ContentMask", 11) == 0) {
                if (xml_attr(te, gt, "enabled", v, sizeof(v))) parse_bool_attr(v, &sl->content_mask_enabled);
            } else if (tl == 8 && _strnicmp(ts, "Viewport", 8) == 0) parse_rect_attrs(te, gt, &sl->viewport);
            else if (tl == 9 && _strnicmp(ts, "Scrollbar", 9) == 0) parse_rect_attrs(te, gt, &sl->scrollbar);
            else if (tl == 4 && _strnicmp(ts, "Grid", 4) == 0) parse_grid_attrs(te, gt, &sl->grid);
            else if (sec == 3 && tl == 5 && _strnicmp(ts, "Shelf", 5) == 0) parse_shelf_attrs(te, gt, &sl->shelf);
            else if (tl == 5 && _strnicmp(ts, "Toast", 5) == 0) {
                ZacToastCfg *tc = &sl->toast_cfg;
                if (xml_attr(te, gt, "visible", v, sizeof(v))) parse_bool_attr(v, &tc->visible);
                if (xml_attr(te, gt, "x", v, sizeof(v))) tc->x = atoi(v);
                if (xml_attr(te, gt, "y", v, sizeof(v))) tc->y = atoi(v);
                if (xml_attr(te, gt, "w", v, sizeof(v))) tc->w = atoi(v);
                if (xml_attr(te, gt, "h", v, sizeof(v))) tc->h = atoi(v);
                if (xml_attr(te, gt, "marginX", v, sizeof(v))) tc->margin_x = atoi(v);
                if (xml_attr(te, gt, "topY", v, sizeof(v))) tc->top_y = atoi(v);
                if (xml_attr(te, gt, "bottomY", v, sizeof(v))) tc->bottom_y = atoi(v);
                if (xml_attr(te, gt, "adaptiveMode", v, sizeof(v))) {
                    if (_stricmp(v, "fixed") == 0) tc->adaptive_mode = ZAC_TOAST_MODE_FIXED;
                    else if (_stricmp(v, "vertical") == 0) tc->adaptive_mode = ZAC_TOAST_MODE_VERTICAL;
                    else tc->adaptive_mode = ZAC_TOAST_MODE_QUADRANT;
                }
                if (xml_attr(te, gt, "lockOnSpawn", v, sizeof(v))) parse_bool_attr(v, &tc->lock_on_spawn);
                if (xml_attr(te, gt, "closeBtn", v, sizeof(v))) parse_bool_attr(v, &tc->close_btn);
                if (xml_attr(te, gt, "pauseOnHover", v, sizeof(v))) parse_bool_attr(v, &tc->pause_on_hover);
                if (xml_attr(te, gt, "durationMs", v, sizeof(v))) tc->duration_ms = atoi(v);
                if (xml_attr(te, gt, "idleAlpha", v, sizeof(v))) tc->idle_alpha = (float)atof(v);
                if (xml_attr(te, gt, "hoverAlpha", v, sizeof(v))) tc->hover_alpha = (float)atof(v);
                if (tc->w < 120) tc->w = 120;
                if (tc->h < 28)  tc->h = 28;
                if (tc->duration_ms < 1000) tc->duration_ms = 1000;
                if (tc->idle_alpha < 0.15f) tc->idle_alpha = 0.15f;
                if (tc->idle_alpha > 1.0f)  tc->idle_alpha = 1.0f;
                if (tc->hover_alpha < tc->idle_alpha) tc->hover_alpha = tc->idle_alpha;
                if (tc->hover_alpha > 1.0f) tc->hover_alpha = 1.0f;
            }
        }
    }
    free(buf);
    logf_("layout.xml loaded: TrophiesBtn=(%d,%d,%dx%d vis=%d space=%dx%d) AchGrid=(cols=%d icon=%d frame=%d rowGap=%d) RewGrid=(cols=%d) Toast=(%dx%d mode=%d lock=%d idle=%.2f hover=%.2f close=%d topY=%d botY=%d dur=%d)",
          g_lay.trophies_btn.x, g_lay.trophies_btn.y, g_lay.trophies_btn.w, g_lay.trophies_btn.h,
          g_lay.trophies_btn.visible, g_lay.mm_space_w, g_lay.mm_space_h,
          g_lay.ach.grid.columns, g_lay.ach.grid.icon_size, g_lay.ach.grid.frame_size, g_lay.ach.grid.row_gap,
          g_lay.rew.grid.columns,
          g_lay.ach.toast_cfg.w, g_lay.ach.toast_cfg.h, g_lay.ach.toast_cfg.adaptive_mode,
          g_lay.ach.toast_cfg.lock_on_spawn, g_lay.ach.toast_cfg.idle_alpha, g_lay.ach.toast_cfg.hover_alpha,
          g_lay.ach.toast_cfg.close_btn, g_lay.ach.toast_cfg.top_y, g_lay.ach.toast_cfg.bottom_y,
          g_lay.ach.toast_cfg.duration_ms);
    return 1;
}

/* ------------------------------ Persistence (Atomic CRC-32) ------------------------------ */

#define ZAC_SAVE_MAGIC  0x4843415Au /* 'ZACH' */
#define ZAC_SAVE_VER_V1 1u
#define ZAC_SAVE_VER    2u
#define ZAC_MAX_GAUNT_RECS 64

#pragma pack(push, 1)
typedef struct {
    char    id[28];
    uint8_t best_prac;
    uint8_t best_surv;
} ZacGauntMapRec;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint8_t  unlocked[ZAC_TOTAL_ACHIEVEMENTS];
    uint32_t unlock_ts[ZAC_TOTAL_ACHIEVEMENTS];
    uint32_t counters[32];
    int32_t  equipped_skin;
    int32_t  equipped_vfx;
    int32_t  equipped_title;
    uint32_t mutator_mask;
    uint32_t perk_mask;
    uint32_t crc32;
} ZacSaveFileV1;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint8_t  unlocked[ZAC_TOTAL_ACHIEVEMENTS];
    uint32_t unlock_ts[ZAC_TOTAL_ACHIEVEMENTS];
    uint32_t counters[32];
    int32_t  equipped_skin;
    int32_t  equipped_vfx;
    int32_t  equipped_title;
    uint32_t mutator_mask;
    uint32_t perk_mask;
    uint32_t climax_mask;
    uint32_t planet_mask;
    uint16_t gaunt_count;
    ZacGauntMapRec gaunt_maps[ZAC_MAX_GAUNT_RECS];
    uint32_t crc32;
} ZacSaveFile;
#pragma pack(pop)

static ZacSaveFile g_save;
static ZacSaveFile g_dev_save;
static int g_dev_save_inited = 0;
static int g_is_dev_mode = 0;
static char g_cur_profile[64] = "";
static int32_t g_cur_profile_id = -1;
static int g_save_loaded = 0;

static inline ZacSaveFile *cur_save(void)
{
    return g_is_dev_mode ? &g_dev_save : &g_save;
}

static void init_dev_save(void)
{
    if (g_dev_save_inited) return;
    memset(&g_dev_save, 0, sizeof(g_dev_save));
    g_dev_save.magic = ZAC_SAVE_MAGIC;
    g_dev_save.version = ZAC_SAVE_VER;
    memset(g_dev_save.unlocked, 1, ZAC_TOTAL_ACHIEVEMENTS);
    g_dev_save.equipped_skin = 0;
    g_dev_save.equipped_vfx = 0;
    g_dev_save.equipped_title = 5; /* Supreme Sovereign crest showcased cleanly */
    g_dev_save.mutator_mask = 0;
    g_dev_save.perk_mask = 0;
    g_dev_save_inited = 1;
}

static int is_devtester_active(const char *profile_safe)
{
    HMODULE hZtk = GetModuleHandleA("zumatestingkit.dll");
    if (hZtk) {
        typedef int (__cdecl *Fn)(void);
        Fn fn_dev = (Fn)(uintptr_t)GetProcAddress(hZtk, "ZTK_IsDevTesterActive");
        if (fn_dev && fn_dev()) return 1;
        Fn fn_act = (Fn)(uintptr_t)GetProcAddress(hZtk, "ZTK_IsActive");
        if (profile_safe && _stricmp(profile_safe, "devtester") == 0 && fn_act && fn_act()) return 1;
    }
    if (profile_safe && _stricmp(profile_safe, "devtester") == 0) {
        char gdir[MAX_PATH] = {0}, lpath[MAX_PATH] = {0};
        zuma_get_game_dir(gdir, MAX_PATH);
        if (gdir[0] && strlen(gdir) + 16 < MAX_PATH) {
            snprintf(lpath, sizeof(lpath), "%s\\zumatest.log", gdir);
            if (GetFileAttributesA(lpath) != INVALID_FILE_ATTRIBUTES) return 1;
        }
        if (GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) return 1;
    }
    return 0;
}

static uint32_t calc_crc32(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= p[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

static void sanitize_profile_name(const char *in, char *out, size_t cap)
{
    size_t j = 0;
    if (!in || !in[0]) in = "default";
    for (size_t i = 0; in[i] && j + 1 < cap; ++i) {
        unsigned char c = (unsigned char)in[i];
        if (isalnum(c) || c == '_' || c == '-') out[j++] = (char)tolower(c);
        else if (c == ' ') out[j++] = '_';
    }
    if (j == 0 && cap > 7) { strcpy(out, "default"); return; }
    out[j] = '\0';
}

static int resolve_app_profile_info(void *app, char *out_name, size_t cap, int32_t *out_id)
{
    if (out_name && cap > 0) out_name[0] = '\0';
    if (out_id) *out_id = -1;
    if (!app) return 0;
    void *prof = zhu_app_profile(app);
    if (!prof || IsBadReadPtr(prof, 0x24u)) return 0;
    if (out_name && cap > 0) {
        zhu_read_msvc_string(prof, out_name, cap);
    }
    if (out_id) {
        int32_t id = *(const int32_t *)((const uint8_t *)prof + 0x20u);
        *out_id = (id >= 0) ? id : -1;
    }
    return 1;
}

static void get_save_path(const char *profile, int32_t prof_id, char *out, size_t cap)
{
    char gdir[MAX_PATH] = {0}, udir[MAX_PATH] = {0}, safe[64];
    zuma_get_game_dir(gdir, MAX_PATH);
    sanitize_profile_name(profile, safe, sizeof(safe));
    snprintf(udir, sizeof(udir), "%s\\userdata", gdir[0] ? gdir : ".");
    CreateDirectoryA(udir, NULL);
    if (prof_id >= 0) {
        snprintf(out, cap, "%s\\achievements_u%d.dat", udir, prof_id);
    } else {
        snprintf(out, cap, "%s\\achievements_%s.dat", udir, safe);
    }
}

static void get_user_dat_path(int32_t prof_id, char *out, size_t cap)
{
    char gdir[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    snprintf(out, cap, "%s\\userdata\\user%d.dat", gdir[0] ? gdir : ".", prof_id);
}

static int read_save_file_into(const char *path, ZacSaveFile *dst, int *out_v1_migrated, int *out_cnt)
{
    if (out_v1_migrated) *out_v1_migrated = 0;
    if (out_cnt) *out_cnt = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int ok = 0;
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsz == (long)sizeof(ZacSaveFile)) {
        ZacSaveFile tmp;
        if (fread(&tmp, 1, sizeof(tmp), f) == sizeof(tmp) &&
            tmp.magic == ZAC_SAVE_MAGIC && tmp.version == ZAC_SAVE_VER) {
            uint32_t expected = calc_crc32(&tmp, sizeof(tmp) - sizeof(uint32_t));
            if (tmp.crc32 == expected) {
                *dst = tmp;
                ok = 1;
            }
        }
    } else if (fsz == (long)sizeof(ZacSaveFileV1)) {
        ZacSaveFileV1 v1;
        if (fread(&v1, 1, sizeof(v1), f) == sizeof(v1) &&
            v1.magic == ZAC_SAVE_MAGIC && v1.version == ZAC_SAVE_VER_V1) {
            uint32_t expected = calc_crc32(&v1, sizeof(v1) - sizeof(uint32_t));
            if (v1.crc32 == expected) {
                memset(dst, 0, sizeof(*dst));
                dst->magic = ZAC_SAVE_MAGIC;
                dst->version = ZAC_SAVE_VER;
                memcpy(dst->unlocked, v1.unlocked, sizeof(v1.unlocked));
                memcpy(dst->unlock_ts, v1.unlock_ts, sizeof(v1.unlock_ts));
                memcpy(dst->counters, v1.counters, sizeof(v1.counters));
                dst->equipped_skin  = v1.equipped_skin;
                dst->equipped_vfx   = v1.equipped_vfx;
                dst->equipped_title = v1.equipped_title;
                dst->mutator_mask   = v1.mutator_mask;
                dst->perk_mask      = v1.perk_mask;
                if (out_v1_migrated) *out_v1_migrated = 1;
                ok = 1;
            }
        }
    }
    fclose(f);
    if (ok && out_cnt) {
        int cnt = 0;
        for (int i = 0; i < ZAC_TOTAL_ACHIEVEMENTS; ++i) if (dst->unlocked[i]) cnt++;
        *out_cnt = cnt;
    }
    return ok;
}

static void save_profile_state(void)
{
    if (g_is_dev_mode) return; /* Strictly volatile DevTester session — never mutate player saves */
    char path[MAX_PATH], tmp[MAX_PATH];
    get_save_path(g_cur_profile, g_cur_profile_id, path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    g_save.magic = ZAC_SAVE_MAGIC;
    g_save.version = ZAC_SAVE_VER;
    g_save.crc32 = calc_crc32(&g_save, sizeof(g_save) - sizeof(uint32_t));

    HANDLE h = CreateFileA(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        WriteFile(h, &g_save, (DWORD)sizeof(g_save), &wr, NULL);
        FlushFileBuffers(h);
        CloseHandle(h);
        MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING);
    }

    char ini[MAX_PATH];
    zuma_conf_resolve_write(ini, sizeof(ini));
    if (ini[0]) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%d", g_save.equipped_skin);
        WritePrivateProfileStringA("Achievements", "EquippedSkin", buf, ini);
        snprintf(buf, sizeof(buf), "%d", g_save.equipped_vfx);
        WritePrivateProfileStringA("Achievements", "EquippedVfx", buf, ini);
        snprintf(buf, sizeof(buf), "%d", g_save.equipped_title);
        WritePrivateProfileStringA("Achievements", "EquippedTitle", buf, ini);
        snprintf(buf, sizeof(buf), "%u", g_save.mutator_mask);
        WritePrivateProfileStringA("Achievements", "MutatorMask", buf, ini);
        snprintf(buf, sizeof(buf), "%u", g_save.perk_mask);
        WritePrivateProfileStringA("Achievements", "PerkMask", buf, ini);
        WritePrivateProfileStringA(NULL, NULL, NULL, ini);
    }
}

static void reset_profile_transient_state(void);
static void apply_current_cursor_now(void *app);
static void *get_live_mm(void *app);
static void mark_dirty(void *w);

static void load_profile_state(const char *profile, int32_t prof_id, void *app)
{
    char safe[64];
    sanitize_profile_name(profile, safe, sizeof(safe));
    int want_dev = is_devtester_active(safe);
    if (want_dev) {
        init_dev_save();
        if (!g_is_dev_mode || g_cur_profile_id != prof_id || strcmp(g_cur_profile, safe) != 0) {
            reset_profile_transient_state();
            g_is_dev_mode = 1;
            g_cur_profile_id = prof_id;
            strncpy(g_cur_profile, safe, sizeof(g_cur_profile) - 1);
            g_cur_profile[sizeof(g_cur_profile) - 1] = '\0';
            g_save_loaded = 1;
            logf_("DevTester active ('%s', id=%d): unlocked ALL %d achievements & %d rewards (volatile)",
                  safe, prof_id, ZAC_TOTAL_ACHIEVEMENTS, ZAC_REWARD_COUNT);
            if (app) {
                apply_current_cursor_now(app);
                void *mm = get_live_mm(app);
                if (mm) mark_dirty(mm);
            }
        }
        return;
    }

    if (g_save_loaded && !g_is_dev_mode && g_cur_profile_id == prof_id && strcmp(g_cur_profile, safe) == 0) return;

    reset_profile_transient_state();
    g_is_dev_mode = 0;
    g_cur_profile_id = prof_id;
    strncpy(g_cur_profile, safe, sizeof(g_cur_profile) - 1);
    g_cur_profile[sizeof(g_cur_profile) - 1] = '\0';
    memset(&g_save, 0, sizeof(g_save));
    g_save.magic = ZAC_SAVE_MAGIC;
    g_save.version = ZAC_SAVE_VER;
    g_save_loaded = 1;

    char path[MAX_PATH];
    get_save_path(safe, prof_id, path, sizeof(path));
    int v1_mig = 0, cnt = 0;
    int loaded = read_save_file_into(path, &g_save, &v1_mig, &cnt);
    if (loaded) {
        if (v1_mig) {
            logf_("Migrated profile '%s' (id=%d) v1 -> v2 (%d unlocked)", safe, prof_id, cnt);
            save_profile_state();
        } else {
            logf_("Loaded profile '%s' (id=%d) v2 achievements (%d unlocked)", safe, prof_id, cnt);
        }
    } else if (prof_id >= 0) {
        char udat[MAX_PATH];
        get_user_dat_path(prof_id, udat, sizeof(udat));
        if (GetFileAttributesA(udat) != INVALID_FILE_ATTRIBUTES) {
            char leg_path[MAX_PATH];
            get_save_path(safe, -1, leg_path, sizeof(leg_path));
            if (read_save_file_into(leg_path, &g_save, &v1_mig, &cnt)) {
                logf_("Migrated legacy '%s' -> achievements_u%d.dat (%d unlocked, v1=%d)",
                      leg_path, prof_id, cnt, v1_mig);
                save_profile_state();
                if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) {
                    DeleteFileA(leg_path);
                    logf_("Removed migrated legacy file: %s", leg_path);
                }
                loaded = 1;
            }
        }
    }
    if (!loaded) {
        logf_("New/empty profile '%s' (id=%d): 0 unlocked", safe, prof_id);
        if (prof_id >= 0) {
            save_profile_state();
        }
    }

    if (app) {
        apply_current_cursor_now(app);
        void *mm = get_live_mm(app);
        if (mm) mark_dirty(mm);
    }
}

/* ------------------------------ Toast Queue ------------------------------ */

#define ZAC_TOAST_Q_CAP 32

typedef struct {
    int     ach_idx;   /* achievement idx when is_reward==0, reward idx when is_reward==1 */
    DWORD   start_ms;
    uint8_t is_reward;
} ZacToastItem;

static ZacToastItem g_toast_q[ZAC_TOAST_Q_CAP];
static int g_toast_head = 0, g_toast_tail = 0;

static int   g_toast_spawned        = 0;
static int   g_toast_canon_x        = 420;
static int   g_toast_canon_y        = 34;
static int   g_toast_slide_from_top = 1;
static float g_toast_cur_alpha      = 0.45f;
static DWORD g_toast_last_tick      = 0;
static DWORD g_toast_pause_accum    = 0;
static DWORD g_toast_pause_start    = 0;
static int   g_toast_hovered        = 0;
static int   g_toast_close_hovered  = 0;
static int   g_toast_close_pressed  = 0;
static int   g_toast_global_hook_active = 0;
static RECT  g_toast_last_rc        = { 0, 0, 0, 0 };
static RECT  g_toast_close_rc       = { 0, 0, 0, 0 };
static int  *g_pSoundChoral1        = NULL;
static int  *g_pSoundButton1        = NULL;

static void reset_active_toast_runtime(void)
{
    g_toast_spawned       = 0;
    g_toast_pause_accum   = 0;
    g_toast_pause_start   = 0;
    g_toast_last_tick     = 0;
    g_toast_hovered       = 0;
    g_toast_close_hovered = 0;
    g_toast_close_pressed = 0;
    g_toast_last_rc       = (RECT){ 0, 0, 0, 0 };
    g_toast_close_rc      = (RECT){ 0, 0, 0, 0 };
}

static void dismiss_active_toast(void)
{
    if (g_toast_head != g_toast_tail) {
        g_toast_head = (g_toast_head + 1) % ZAC_TOAST_Q_CAP;
    }
    reset_active_toast_runtime();
}

static void push_toast(int ach_idx)
{
    if (ach_idx < 0 || ach_idx >= ZAC_TOTAL_ACHIEVEMENTS) return;
    int nxt = (g_toast_tail + 1) % ZAC_TOAST_Q_CAP;
    if (nxt == g_toast_head) return;
    g_toast_q[g_toast_tail].ach_idx = ach_idx;
    g_toast_q[g_toast_tail].start_ms = 0;
    g_toast_q[g_toast_tail].is_reward = 0;
    g_toast_tail = nxt;
}

static void push_reward_toast(int ridx)
{
    if (ridx <= 0 || ridx >= ZAC_REWARD_COUNT) return;
    int nxt = (g_toast_tail + 1) % ZAC_TOAST_Q_CAP;
    if (nxt == g_toast_head) return;
    g_toast_q[g_toast_tail].ach_idx = ridx;
    g_toast_q[g_toast_tail].start_ms = 0;
    g_toast_q[g_toast_tail].is_reward = 1;
    g_toast_tail = nxt;
}

static int count_unlocked(void)
{
    const ZacSaveFile *sv = cur_save();
    int n = 0;
    for (int i = 0; i < ZAC_TOTAL_ACHIEVEMENTS; ++i) if (sv->unlocked[i]) n++;
    return n;
}

static int count_points(void)
{
    const ZacSaveFile *sv = cur_save();
    int pts = 0;
    for (int i = 0; i < ZAC_TOTAL_ACHIEVEMENTS; ++i) {
        if (sv->unlocked[i]) pts += k_tier_pts[k_ach_defs[i].tier];
    }
    return pts;
}

static int calc_mastery_tier(void)
{
    int n = count_unlocked();
    if (n >= 85) return 5;
    if (n >= 60) return 4;
    if (n >= 35) return 3;
    if (n >= 15) return 2;
    if (n >= 1)  return 1;
    return 0;
}

static int is_reward_unlocked(int ridx);

static void unlock_by_index(int idx)
{
    if (idx < 0 || idx >= ZAC_TOTAL_ACHIEVEMENTS) return;
    if (g_is_dev_mode) return; /* DevTester already has 85/85 unlocked — no toast spam */
    if (g_save.unlocked[idx]) return;

    uint32_t prev_rew_mask = 0;
    for (int r = 1; r < ZAC_REWARD_COUNT && r < 32; ++r) {
        if (is_reward_unlocked(r)) prev_rew_mask |= (1u << r);
    }

    g_save.unlocked[idx] = 1;
    g_save.unlock_ts[idx] = (uint32_t)GetTickCount();
    push_toast(idx);
    logf_("UNLOCKED #%d '%s' (%s +%d pts)", idx + 1, k_ach_defs[idx].title,
          k_tier_names[k_ach_defs[idx].tier], k_tier_pts[k_ach_defs[idx].tier]);

    /* Check Supreme Zuma Compleluxe (#85) */
    if (idx != 84 && count_unlocked() == 84 && !g_save.unlocked[84]) {
        g_save.unlocked[84] = 1;
        g_save.unlock_ts[84] = (uint32_t)GetTickCount();
        push_toast(84);
        logf_("UNLOCKED #85 'Supreme Zuma Compleluxe' (COSMIC +60 pts)");
    }

    for (int r = 1; r < ZAC_REWARD_COUNT && r < 32; ++r) {
        if (!(prev_rew_mask & (1u << r)) && is_reward_unlocked(r)) {
            push_reward_toast(r);
            logf_("REWARD UNLOCKED #%d '%s' (%s)", r, k_rewards[r].title, k_rewards[r].id);
        }
    }
    save_profile_state();
}

static void unlock_by_id(const char *id)
{
    if (!id || !id[0]) return;
    for (int i = 0; i < ZAC_TOTAL_ACHIEVEMENTS; ++i) {
        if (strcmp(k_ach_defs[i].id, id) == 0) {
            unlock_by_index(i);
            return;
        }
    }
}

static int is_reward_unlocked(int ridx)
{
    if (ridx < 0 || ridx >= ZAC_REWARD_COUNT) return 0;
    if (g_is_dev_mode) return 1;
    const ZacSaveFile *sv = cur_save();
    const char *id = k_rewards[ridx].id;
    int u = count_unlocked();
    if (strcmp(id, "SKIN_DEFAULT") == 0) return 1;
    if (strcmp(id, "SKIN_EMERALD") == 0) return (u >= 20 || sv->unlocked[20]);
    if (strcmp(id, "SKIN_OBSIDIAN") == 0) {
        int all_gaps = 1;
        for (int gi = 0; gi < 8; ++gi) { if (!sv->unlocked[gi]) { all_gaps = 0; break; } }
        return (sv->unlocked[21] || all_gaps);
    }
    if (strcmp(id, "SKIN_SUNGOD") == 0) return sv->unlocked[41];
    if (strcmp(id, "SKIN_COSMIC") == 0) return (sv->unlocked[28] || sv->unlocked[29]);
    if (strcmp(id, "SKIN_PRISMATIC") == 0) return sv->unlocked[84];
    if (strcmp(id, "VFX_LASER") == 0) return (sv->unlocked[14] || sv->unlocked[16]);
    if (strcmp(id, "VFX_BOMB") == 0)  return (sv->unlocked[62] || sv->unlocked[35]);
    if (strcmp(id, "VFX_POP") == 0)   return (sv->unlocked[9]  || u >= 25);
    if (strcmp(id, "VFX_COMBO") == 0) return (sv->unlocked[2]  || sv->unlocked[10]);
    if (strcmp(id, "VFX_TRAIL") == 0) return (sv->unlocked[3]  || sv->unlocked[7]);
    if (strcmp(id, "VFX_PATH_START") == 0) return (sv->unlocked[47] || u >= 15);
    if (strcmp(id, "VFX_END_TRAIL") == 0)  return (sv->unlocked[81] || u >= 35);
    if (strcmp(id, "TITLE_SEEKER") == 0) return u >= 10;
    if (strcmp(id, "TITLE_PIERCER") == 0) return u >= 25;
    if (strcmp(id, "TITLE_PRIEST") == 0) return u >= 45;
    if (strcmp(id, "TITLE_CHAMP") == 0) return u >= 65;
    if (strcmp(id, "TITLE_SUPREME") == 0) return u >= 85;
    if (strcmp(id, "MUT_CHAOS12") == 0) return sv->unlocked[46];
    if (strcmp(id, "MUT_IRONFROG") == 0) return sv->unlocked[29];
    if (strcmp(id, "MUT_GLYPHS") == 0) return (sv->unlocked[52] && u >= 40);
    if (strcmp(id, "PERK_CURSOR") == 0) return sv->unlocked[61];
    return 0;
}

/* ------------------------------ Engine Graphics & Font Helpers ------------------------------ */

typedef void (__attribute__((thiscall)) *ZacDrawDstSrcFn)(void *g, void *img, const int *dst, const int *src);
typedef void (__attribute__((thiscall)) *ZacSetColorFn)(void *g, const int *rgba);
typedef void (__attribute__((thiscall)) *ZacSetFontFn)(void *g, void *font);
typedef void (__attribute__((thiscall)) *ZacSetColorizeFn)(void *g, int on);
typedef void (__attribute__((thiscall)) *ZacSetDrawModeFn)(void *g, int mode);
typedef void (__attribute__((thiscall)) *ZacDrawStringFn)(void *g, const void *msvc_str, int x, int y);
typedef void (__attribute__((thiscall)) *ZacFillRectFn)(void *g, int x, int y, int w, int h);
typedef void (__attribute__((thiscall)) *ZacSetCursorFn)(void *app, int cursor_num);
typedef void (__attribute__((thiscall)) *ZacWidgetDrawFn)(void *w, void *g);
typedef uint8_t (__attribute__((thiscall)) *ZacWmDrawScreenFn)(void *wm);
typedef void (__attribute__((thiscall)) *ZacSetVisibleFn)(void *w, int vis);
typedef void (__attribute__((thiscall)) *ZacMarkDirtyFn)(void *w);
typedef void (__attribute__((thiscall)) *ZacStdStrAssignFn)(void *s, const char *cstr, size_t len);

static void **g_ppApp = NULL;
static void *g_fnGetImage = NULL;
static ZacDrawDstSrcFn  g_fnDrawDstSrc  = NULL;
static ZacSetDrawModeFn g_fnSetDrawMode = NULL;
static ZacSetColorFn    g_fnSetColor    = NULL;
static ZacSetFontFn     g_fnSetFont     = NULL;
static ZacSetColorizeFn g_fnSetColorize = NULL;
static ZacDrawStringFn  g_fnDrawString  = NULL;
static ZacFillRectFn    g_fnFillRect    = NULL;
static ZacSetCursorFn   g_fnSetCursor   = NULL;
static ZacStdStrAssignFn g_fnStrAssign  = NULL;

static void **g_ppFont8      = NULL;
static void **g_ppFont10     = NULL;
static void **g_ppFont12     = NULL;
static void **g_ppFontFloat  = NULL;
static void **g_ppFontDialog = NULL;
static void **g_ppFontTitle  = NULL;

static void *g_img_ach_bg      = NULL;
static void *g_img_rew_bg      = NULL;
static void *g_img_border_ov   = NULL;
static void *g_img_btn_back    = NULL;
static void *g_img_btn_rew     = NULL;
static void *g_img_btn_card    = NULL;
static void *g_img_trophies    = NULL;
static void *g_img_card_trophies = NULL;
static void *g_img_icons40     = NULL;
static void *g_img_icons_lock  = NULL;
static void *g_img_frames44    = NULL;
static void *g_img_pips8          = NULL;
static void *g_img_toast_bg       = NULL;
static void *g_img_rew_icons40    = NULL;
static void *g_img_rew_icons_lock = NULL;
static void *g_img_frog_body[6]    = { NULL, NULL, NULL, NULL, NULL, NULL };
static void *g_img_frog_top[6]     = { NULL, NULL, NULL, NULL, NULL, NULL };
static void *g_img_frog_tongue[6]  = { NULL, NULL, NULL, NULL, NULL, NULL };
static void *g_img_frog_blink[6]   = { NULL, NULL, NULL, NULL, NULL, NULL };
static void **g_ppImgShooterBottom = NULL;
static void **g_ppImgShooterTop    = NULL;
static void **g_ppImgFrogTopCover  = NULL;
static void **g_ppImgShooterTongue = NULL;
static void **g_ppImgEyeBlink      = NULL;
static void  *g_img_vfx_shockring  = NULL;
static void  *g_img_vfx_mandala    = NULL;
static void  *g_img_vfx_bloom      = NULL;
static void  *g_img_vfx_star       = NULL;
static void  *g_img_vfx_puff       = NULL;
static void  *g_img_vfx_flare      = NULL;
static int    g_vfx_tex_built      = 0;

typedef struct {
    void *img;
    int   w, h;
    int   frame_w, frame_h;
    int   num_frames;
    int   vertical;
} ZacVfxStrip;

static ZacVfxStrip g_vfx_strip_bomb       = {0};
static ZacVfxStrip g_vfx_strip_combo      = {0};
static ZacVfxStrip g_vfx_strip_pop        = {0};
static ZacVfxStrip g_vfx_strip_trail      = {0};
static ZacVfxStrip g_vfx_strip_laser      = {0};
static ZacVfxStrip g_vfx_strip_path_start = {0};
static ZacVfxStrip g_vfx_strip_end_trail  = {0};
static int g_vfx_strips_loaded = 0;
static volatile LONG g_imgs_load_state = 0; /* 0=idle, 1=loading, 2=ready */
static ZcAchSession *g_synth_sess = NULL;
static volatile LONG g_synth_session_pinned = 0;
static volatile LONG g_synth_used_count = 0;

typedef void (*ZacPreloadStepCb)(void *app, int delta);

typedef struct {
    uint32_t off;
    uint16_t bx, by;
    uint8_t  r, g, b, lum, a_hi;
    uint8_t  star_flag;
    uint16_t star_phase;
} ZacAnimPx;

typedef struct {
    uint32_t  *argb;
    ZacAnimPx *active_px;
    int        active_count;
    int        w, h;
} ZacPrismBase;
static ZacPrismBase g_prism_base[4];
static DWORD g_prism_last_ms = 0;
static ZacPrismBase g_cosmic_base[4];
static DWORD g_cosmic_last_ms = 0;

static uint8_t g_trophy_hitmask[6][128 * 192 / 8];
static int g_has_hitmask = 0;

static void *zac_memmem(const void *hay, size_t hlen, const void *ndl, size_t nlen)
{
    if (!hay || !ndl || nlen == 0 || hlen < nlen) return NULL;
    const uint8_t *h = (const uint8_t *)hay, *n = (const uint8_t *)ndl;
    for (size_t i = 0; i <= hlen - nlen; ++i) {
        if (h[i] == n[0] && memcmp(h + i, n, nlen) == 0) return (void *)(h + i);
    }
    return NULL;
}

static void **resolve_res_global_ptr(const char *res_id)
{
    uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
    if (!base) return NULL;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    const uint8_t *text_p = NULL, *rdata_p = NULL;
    uintptr_t data_lo = 0, data_hi = 0;
    size_t text_s = 0, rdata_s = 0;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (memcmp(sec[i].Name, ".text", 5) == 0) {
            text_p = base + sec[i].VirtualAddress;
            text_s = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        } else if (memcmp(sec[i].Name, ".rdata", 6) == 0) {
            rdata_p = base + sec[i].VirtualAddress;
            rdata_s = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        } else if (memcmp(sec[i].Name, ".data", 5) == 0) {
            data_lo = (uintptr_t)(base + sec[i].VirtualAddress);
            data_hi = data_lo + (sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData);
        }
    }
    if (!text_p || !rdata_p) return NULL;
    const uint8_t *sh = (const uint8_t *)zac_memmem(rdata_p, rdata_s, res_id, strlen(res_id) + 1);
    if (!sh) return NULL;
    uint32_t s_va = (uint32_t)(uintptr_t)sh;
    uint8_t pat[5] = { 0x68, 0, 0, 0, 0 };
    memcpy(pat + 1, &s_va, 4);
    const uint8_t *ph = (const uint8_t *)zac_memmem(text_p, text_s, pat, 5);
    if (!ph) return NULL;
    for (size_t i = 0; i < 96 && ph + i + 6 <= text_p + text_s; ++i) {
        uint32_t gva = 0;
        if (ph[i] == 0xA3) {
            memcpy(&gva, ph + i + 1, 4);
        } else if (ph[i] == 0x89 &&
                   (ph[i + 1] == 0x0D || ph[i + 1] == 0x15 || ph[i + 1] == 0x1D ||
                    ph[i + 1] == 0x2D || ph[i + 1] == 0x35 || ph[i + 1] == 0x3D)) {
            memcpy(&gva, ph + i + 2, 4);
        }
        if (gva && (!data_lo || ((uintptr_t)gva >= data_lo && (uintptr_t)gva + sizeof(void *) <= data_hi))) {
            return (void **)(uintptr_t)gva;
        }
    }
    return NULL;
}

static void *load_sexy_image_stem(void *app, const char *stem)
{
    if (!app || !g_fnGetImage || !stem) return NULL;
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, stem);
    void *img = zhu_call_sexy_get_image(g_fnGetImage, app, &ms, 1);
    if (!img || IsBadReadPtr(img, zhu_img_min_bytes())) return NULL;
    if (zhu_img_width(img) <= 0 || zhu_img_height(img) <= 0) return NULL;
    return img;
}

static float vfx_smoothstep(float e0, float e1, float x)
{
    float t = (x - e0) / (e1 - e0);
    if (t < 0.0f) t = 0.0f;
    else if (t > 1.0f) t = 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

static void bake_vfx_procedural_textures(void *app)
{
    if (g_vfx_tex_built || !app || !g_fnGetImage) return;
    g_vfx_tex_built = 1;

    void *arr[6];
    for (int k = 0; k < 6; ++k) {
        arr[k] = load_sexy_image_stem(app, "images\\ach_frog_sungod");
    }
    for (int k = 0; k < 6; ++k) {
        if (!arr[k]) {
            logf_("WARNING: bake_vfx_procedural_textures failed to allocate canvas[%d] (r=%p m=%p b=%p s=%p p=%p f=%p)",
                  k, arr[0], arr[1], arr[2], arr[3], arr[4], arr[5]);
            return;
        }
        for (int j = k + 1; j < 6; ++j) {
            if (arr[k] == arr[j]) {
                logf_("WARNING: GetImage returned shared pointer for VFX canvases [%d]==[%d] (%p)", k, j, arr[k]);
                return;
            }
        }
    }

    size_t flg_off = zuma_abi_is_vc80() ? 0x50u : 0x2Cu;
    static const float k_lobes[6][3] = {
        {  0.00f,  0.00f, 0.56f },
        { -0.24f, -0.18f, 0.38f },
        {  0.26f, -0.14f, 0.40f },
        { -0.18f,  0.24f, 0.36f },
        {  0.22f,  0.20f, 0.35f },
        {  0.02f, -0.28f, 0.32f }
    };
    for (int k = 0; k < 6; ++k) {
        void *img = arr[k];
        int w = zhu_img_width(img);
        int h = zhu_img_height(img);
        uint32_t *bits = (w > 0 && h > 0 && w <= 512 && h <= 512) ? zhu_img_get_bits(img) : NULL;
        if (!bits) continue;

        float cx = ((float)w - 1.0f) * 0.5f;
        float cy = ((float)h - 1.0f) * 0.5f;
        float max_r = (w < h ? (float)w : (float)h) * 0.5f - 2.0f;
        if (max_r < 8.0f) max_r = 8.0f;

        for (int y = 0; y < h; ++y) {
            size_t row = (size_t)y * (size_t)w;
            float dy = (float)y - cy;
            float ny = dy / max_r;
            for (int x = 0; x < w; ++x) {
                float dx = (float)x - cx;
                float nx = dx / max_r;
                float r = sqrtf(dx * dx + dy * dy);
                float rn = r / max_r;
                float val = 0.0f;
                uint32_t rgb_fill = 0x00FFFFFFu;

                if (k == 0) {
                    /* Shockwave ring: straight-alpha white for linear additive colorize */
                    if (rn < 0.99f) {
                        float d0 = (rn - 0.78f) / 0.055f;
                        float d1 = (rn - 0.76f) / 0.14f;
                        float d2 = (rn - 0.56f) / 0.045f;
                        val = expf(-d0 * d0) + 0.58f * expf(-d1 * d1) + 0.28f * expf(-d2 * d2);
                    }
                } else if (k == 1) {
                    /* Aztec 12-ray solar mandala + inner ring + hot starburst */
                    if (rn < 0.98f) {
                        float ang = atan2f(dy, dx);
                        float dr = (rn - 0.42f) / 0.055f;
                        float ring = 0.85f * expf(-dr * dr);
                        float taper = vfx_smoothstep(0.14f, 0.28f, rn) * (1.0f - vfx_smoothstep(0.68f, 0.96f, rn));
                        float ray_base = 0.5f + 0.5f * cosf(12.0f * ang);
                        float rays = powf(ray_base, 5.0f) * taper;
                        float star = 0.95f * expf(-(rn * rn) / 0.042f);
                        val = ring + rays + star;
                    }
                } else if (k == 2) {
                    /* Smooth radial core bloom */
                    if (rn < 0.98f) {
                        float fade = 1.0f - vfx_smoothstep(0.72f, 0.98f, rn);
                        val = (0.78f * expf(-(rn * rn) / 0.085f) + 0.45f * expf(-(rn * rn) / 0.30f)) * fade;
                    }
                } else if (k == 3) {
                    /* 8-point anti-aliased Mayan Celestial Starburst */
                    if (rn < 0.99f) {
                        float ang = atan2f(dy, dx);
                        float card = fabsf(cosf(2.0f * ang));
                        float diag = fabsf(sinf(2.0f * ang));
                        float sc_t = 1.0f - vfx_smoothstep(0.08f, 0.98f, rn);
                        float sd_t = 1.0f - vfx_smoothstep(0.06f, 0.68f, rn);
                        float dc = (1.0f - card) / 0.09f;
                        float dd = (1.0f - diag) / 0.11f;
                        float sp_c = expf(-(dc * dc)) * powf(sc_t, 1.35f);
                        float sp_d = expf(-(dd * dd)) * powf(sd_t, 1.50f) * 0.72f;
                        float core_s = expf(-(rn * rn) / 0.025f);
                        float halo_s = 0.35f * expf(-(rn * rn) / 0.11f) * (1.0f - vfx_smoothstep(0.55f, 0.98f, rn));
                        val = core_s + sp_c + sp_d + halo_s;
                    }
                } else if (k == 4) {
                    /* Multi-lobe turbulent volumetric cloud/smoke/fireball puff */
                    if (rn < 0.99f) {
                        float fbm = 0.50f * sinf(nx * 5.7f + 0.4f) * cosf(ny * 5.1f - 0.8f)
                                  + 0.30f * sinf(nx * 11.3f - ny * 9.7f + 1.2f)
                                  + 0.20f * cosf(nx * 17.9f + ny * 15.1f - 0.5f);
                        float ld = 0.0f;
                        for (int lb = 0; lb < 6; ++lb) {
                            float ldx = nx - k_lobes[lb][0];
                            float ldy = ny - k_lobes[lb][1];
                            float lr  = k_lobes[lb][2];
                            ld += expf(-((ldx * ldx + ldy * ldy) / (lr * lr)) * 2.1f);
                        }
                        ld *= (1.0f + 0.24f * fbm);
                        float edge = 1.0f - vfx_smoothstep(0.76f, 0.99f, rn);
                        float ld_c = (ld * 0.5f < 0.0f) ? 0.0f : ((ld * 0.5f > 1.0f) ? 1.0f : (ld * 0.5f));
                        val = vfx_smoothstep(0.22f, 0.96f, ld) * edge * (0.85f + 0.15f * ld_c);
                        float ld_s = (ld < 0.0f) ? 0.0f : ((ld > 1.3f) ? 1.3f : ld);
                        float sh = 0.78f + 0.22f * (0.5f + 0.5f * fbm) * ld_s;
                        if (sh < 0.78f) sh = 0.78f;
                        else if (sh > 1.0f) sh = 1.0f;
                        uint32_t g8 = (uint32_t)(sh * 255.0f + 0.5f);
                        if (g8 > 255u) g8 = 255u;
                        rgb_fill = (g8 << 16) | (g8 << 8) | g8;
                    }
                } else {
                    /* 14-tongue jagged asymmetric radial blast flare */
                    if (rn < 0.99f) {
                        float ang = atan2f(dy, dx);
                        float wave = 0.45f * cosf(5.0f * ang + 0.3f)
                                   + 0.35f * sinf(9.0f * ang + 1.1f)
                                   + 0.25f * cosf(14.0f * ang - 0.7f)
                                   + 0.20f * sinf(19.0f * ang + 2.0f);
                        float tip_r = 0.66f + 0.28f * wave;
                        if (tip_r < 0.34f) tip_r = 0.34f;
                        else if (tip_r > 0.98f) tip_r = 0.98f;
                        float tongue = 1.0f - vfx_smoothstep(tip_r - 0.16f, tip_r, rn);
                        float t_val = tongue * (0.88f - 0.42f * (rn / tip_r));
                        float inner_hot = expf(-(rn * rn) / 0.08f);
                        val = (t_val > inner_hot) ? t_val : inner_hot;
                    }
                }

                if (val <= 0.004f) {
                    bits[row + (size_t)x] = 0x00000000u;
                } else {
                    if (val > 1.0f) val = 1.0f;
                    uint32_t a = (uint32_t)(val * 255.0f + 0.5f);
                    if (a > 255u) a = 255u;
                    bits[row + (size_t)x] = (a << 24) | rgb_fill;
                }
            }
        }
        *((uint8_t *)img + flg_off)      = 1u; /* mForcedMode */
        *((uint8_t *)img + flg_off + 1u) = 1u; /* mHasTrans */
        *((uint8_t *)img + flg_off + 2u) = 1u; /* mHasAlpha */
        zhu_img_bits_changed(img);
    }

    g_img_vfx_shockring = arr[0];
    g_img_vfx_mandala   = arr[1];
    g_img_vfx_bloom     = arr[2];
    g_img_vfx_star      = arr[3];
    g_img_vfx_puff      = arr[4];
    g_img_vfx_flare     = arr[5];
    logf_("Baked procedural VFX textures: ring=%p(%dx%d) mandala=%p bloom=%p star=%p puff=%p flare=%p",
          arr[0], zhu_img_width(arr[0]), zhu_img_height(arr[0]),
          arr[1], arr[2], arr[3], arr[4], arr[5]);
}

static int is_customres_active(void)
{
    if (!zhu_has_customres_assets()) return 0;
    HMODULE hChk = GetModuleHandleA("zumadllchecker.dll");
    if (hChk) {
        typedef int (__cdecl *ZdcIsEnabledFn)(const char *);
        ZdcIsEnabledFn fn = (ZdcIsEnabledFn)GetProcAddress(hChk, "ZDC_IsModuleEnabled");
        if (fn && !fn("zumareshandler.dll")) return 0;
    }
    if (!GetModuleHandleA("zumareshandler.dll")) return 0;
    return 1;
}

static int has_ach_disk_stem(const char *subdir, const char *base_stem)
{
    if (!subdir || !subdir[0] || !base_stem || !base_stem[0]) return 0;
    static const char *const k_exts[4] = { ".webp", ".png", ".jpg", ".gif" };
    char gdir[MAX_PATH] = {0}, p[MAX_PATH];
    zuma_get_game_dir(gdir, MAX_PATH);
    for (int i = 0; i < 4; ++i) {
        snprintf(p, sizeof(p), "%s\\%s%s", subdir, base_stem, k_exts[i]);
        DWORD a = GetFileAttributesA(p);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) return 1;
        if (gdir[0]) {
            snprintf(p, sizeof(p), "%s\\%s\\%s%s", gdir, subdir, base_stem, k_exts[i]);
            a = GetFileAttributesA(p);
            if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) return 1;
        }
    }
    return 0;
}

static void load_vfx_strip_optional(void *app, const char *base_stem, ZacVfxStrip *out)
{
    if (!app || !base_stem || !out) return;
    memset(out, 0, sizeof(*out));
    char p[160];
    void *img = NULL;
    if (is_customres_active() && has_ach_disk_stem("imagescustomres", base_stem)) {
        snprintf(p, sizeof(p), "imagescustomres\\%s", base_stem);
        img = load_sexy_image_stem(app, p);
    }
    if (!img && has_ach_disk_stem("images", base_stem)) {
        snprintf(p, sizeof(p), "images\\%s", base_stem);
        img = load_sexy_image_stem(app, p);
    }
    if (!img) return;
    int w = zhu_img_width(img);
    int h = zhu_img_height(img);
    if (w <= 0 || h <= 0) return;
    out->img = img;
    out->w = w;
    out->h = h;
    if (h > w) {
        out->vertical = 1;
        out->num_frames = h / w;
        if (out->num_frames < 1) out->num_frames = 1;
        out->frame_w = w;
        out->frame_h = h / out->num_frames;
    } else if (w > h) {
        out->vertical = 0;
        out->num_frames = w / h;
        if (out->num_frames < 1) out->num_frames = 1;
        out->frame_h = h;
        out->frame_w = w / out->num_frames;
    } else {
        out->vertical = 1;
        out->num_frames = 1;
        out->frame_w = w;
        out->frame_h = h;
    }
}

static void ensure_vfx_strips_loaded(void *app)
{
    if (g_vfx_strips_loaded || !app || !g_fnGetImage) return;
    g_vfx_strips_loaded = 1;
    load_vfx_strip_optional(app, "ach_vfx_bomb",       &g_vfx_strip_bomb);
    load_vfx_strip_optional(app, "ach_vfx_combo",      &g_vfx_strip_combo);
    load_vfx_strip_optional(app, "ach_vfx_pop",        &g_vfx_strip_pop);
    load_vfx_strip_optional(app, "ach_vfx_trail",      &g_vfx_strip_trail);
    load_vfx_strip_optional(app, "ach_vfx_laser",      &g_vfx_strip_laser);
    load_vfx_strip_optional(app, "ach_vfx_path_start", &g_vfx_strip_path_start);
    load_vfx_strip_optional(app, "ach_vfx_end_trail",  &g_vfx_strip_end_trail);
    logf_("Loaded VFX strips (frames): bomb=%d combo=%d pop=%d trail=%d laser=%d path_start=%d end_trail=%d",
          g_vfx_strip_bomb.num_frames, g_vfx_strip_combo.num_frames, g_vfx_strip_pop.num_frames,
          g_vfx_strip_trail.num_frames, g_vfx_strip_laser.num_frames,
          g_vfx_strip_path_start.num_frames, g_vfx_strip_end_trail.num_frames);
}

static void draw_img_stretch(void *g, void *img, int dx, int dy, int dw, int dh, int sx, int sy, int sw, int sh);

static void draw_vfx_strip_frame(void *g, const ZacVfxStrip *st, int frame,
                                 float cx, float cy, float draw_rad,
                                 int additive, uint32_t rgb, int alpha)
{
    if (!g || !st || !st->img || st->num_frames <= 0 || !g_fnDrawDstSrc || !g_fnSetColor) return;
    if (alpha <= 2 || draw_rad < 1.0f) return;
    if (alpha > 255) alpha = 255;
    if (frame < 0) frame = 0;
    else if (frame >= st->num_frames) frame = st->num_frames - 1;
    int sx = st->vertical ? 0 : frame * st->frame_w;
    int sy = st->vertical ? frame * st->frame_h : 0;
    int d = (int)(draw_rad * 2.0f + 0.5f);
    if (d < 2) d = 2;
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, additive ? 1 : 0);
    if (g_fnSetColorize) {
        if ((rgb & 0xFFFFFFu) != 0xFFFFFFu || alpha < 255) {
            int col[4] = { (int)((rgb >> 16) & 255), (int)((rgb >> 8) & 255), (int)(rgb & 255), alpha };
            g_fnSetColor(g, col);
            g_fnSetColorize(g, 1);
        } else {
            g_fnSetColorize(g, 0);
        }
    }
    draw_img_stretch(g, st->img, (int)(cx - draw_rad + 0.5f), (int)(cy - draw_rad + 0.5f),
                     d, d, sx, sy, st->frame_w, st->frame_h);
    if (g_fnSetColorize) g_fnSetColorize(g, 0);
}

static int has_customres_ach_stem(const char *base_stem)
{
    if (!base_stem || !base_stem[0]) return 0;
    static const char *const k_exts[3] = { ".webp", ".png", ".jpg" };
    char gdir[MAX_PATH] = {0}, p[MAX_PATH];
    zuma_get_game_dir(gdir, MAX_PATH);
    for (int i = 0; i < 3; ++i) {
        snprintf(p, sizeof(p), "imagescustomres\\%s%s", base_stem, k_exts[i]);
        DWORD a = GetFileAttributesA(p);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) return 1;
        if (gdir[0]) {
            snprintf(p, sizeof(p), "%s\\imagescustomres\\%s%s", gdir, base_stem, k_exts[i]);
            a = GetFileAttributesA(p);
            if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) return 1;
        }
    }
    return 0;
}

static int has_customres_trophy_sheet(void)
{
    return has_customres_ach_stem("ach_mm_trophies_6x3_sheet");
}

static void *load_ach_ui_stem(void *app, const char *base_stem)
{
    if (!app || !base_stem) return NULL;
    char p[160];
    void *img = NULL;
    if (is_customres_active() && has_customres_ach_stem(base_stem)) {
        snprintf(p, sizeof(p), "imagescustomres\\%s", base_stem);
        img = load_sexy_image_stem(app, p);
    }
    if (!img) {
        snprintf(p, sizeof(p), "images\\%s", base_stem);
        img = load_sexy_image_stem(app, p);
    }
    return img;
}

static volatile LONG s_ach_cache_migrated = 0;

static void zac_write_cache_stamp(const char *dir)
{
    if (!dir || !dir[0]) return;
    char stamp[MAX_PATH];
    snprintf(stamp, sizeof(stamp), "%s\\.ach_cache_v2", dir);
    DWORD sattr = GetFileAttributesA(stamp);
    if (sattr != INVALID_FILE_ATTRIBUTES && !(sattr & FILE_ATTRIBUTE_DIRECTORY)) return;
    FILE *sf = fopen(stamp, "wb");
    if (sf) {
        fputs("v2\n", sf);
        fclose(sf);
    }
}

static void zac_purge_stale_ach_cache_in_dir(const char *dir)
{
    if (!dir || !dir[0]) return;
    DWORD dattr = GetFileAttributesA(dir);
    if (dattr == INVALID_FILE_ATTRIBUTES || !(dattr & FILE_ATTRIBUTE_DIRECTORY)) return;

    char stamp[MAX_PATH];
    snprintf(stamp, sizeof(stamp), "%s\\.ach_cache_v2", dir);
    DWORD sattr = GetFileAttributesA(stamp);
    if (sattr != INVALID_FILE_ATTRIBUTES && !(sattr & FILE_ATTRIBUTE_DIRECTORY)) return;

    static const char *const k_globs[2] = { "ach_*.*", "_ach_*.*" };
    int purged = 0;
    for (int gi = 0; gi < 2; ++gi) {
        char pat[MAX_PATH];
        snprintf(pat, sizeof(pat), "%s\\%s", dir, k_globs[gi]);
        WIN32_FIND_DATAA fd;
        HANDLE hf = FindFirstFileA(pat, &fd);
        if (hf != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                    char fp[MAX_PATH];
                    snprintf(fp, sizeof(fp), "%s\\%s", dir, fd.cFileName);
                    if (DeleteFileA(fp)) purged++;
                }
            } while (FindNextFileA(hf, &fd));
            FindClose(hf);
        }
    }

    zac_write_cache_stamp(dir);
    if (purged > 0) {
        logf_("[CACHE] Purged %d stale cached ach files in '%s' (migrated to .ach_cache_v2)", purged, dir);
    }
}

static void zac_migrate_ach_cache_once(void)
{
    if (InterlockedCompareExchange(&s_ach_cache_migrated, 1, 0) != 0) return;
    zac_purge_stale_ach_cache_in_dir("cached_images");
    char gdir[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    if (gdir[0]) {
        char d[MAX_PATH];
        snprintf(d, sizeof(d), "%s\\cached_images", gdir);
        zac_purge_stale_ach_cache_in_dir(d);
    }
}

static void ensure_images_loaded_stepped(void *app, ZacPreloadStepCb step_cb)
{
    if (!app || !g_fnGetImage) return;
    if (InterlockedCompareExchange(&g_imgs_load_state, 1, 0) != 0) return;
    zac_migrate_ach_cache_once();

    DWORD t0 = GetTickCount();
    InterlockedExchange(&g_synth_used_count, 0);
    InterlockedExchange(&g_synth_session_pinned, 1);

    g_img_ach_bg        = load_ach_ui_stem(app, "ach_screen_bg");
    if (step_cb) step_cb(app, 1);
    g_img_rew_bg        = g_img_ach_bg;
    if (step_cb) step_cb(app, 1);
    g_img_border_ov     = NULL;
    if (step_cb) step_cb(app, 1);
    g_img_btn_back      = load_ach_ui_stem(app, "ach_btn_back_3state");
    if (step_cb) step_cb(app, 1);
    g_img_btn_rew       = load_ach_ui_stem(app, "ach_btn_rewards_3state");
    if (step_cb) step_cb(app, 1);
    g_img_btn_card      = load_ach_ui_stem(app, "ach_btn_card_3state");
    if (step_cb) step_cb(app, 1);
    if (is_customres_active() && has_customres_trophy_sheet()) {
        g_img_trophies  = load_sexy_image_stem(app, "imagescustomres\\ach_mm_trophies_6x3_sheet");
    }
    if (!g_img_trophies) {
        g_img_trophies  = load_sexy_image_stem(app, "images\\ach_mm_trophies_6x3_sheet");
    }
    if (step_cb) step_cb(app, 1);
    g_img_card_trophies = load_ach_ui_stem(app, "ach_card_trophies_6x1_sheet");
    if (step_cb) step_cb(app, 1);
    g_img_icons40       = load_ach_ui_stem(app, "ach_icons_atlas_40");
    if (step_cb) step_cb(app, 1);
    g_img_icons_lock    = load_ach_ui_stem(app, "ach_icons_atlas_locked_40");
    if (step_cb) step_cb(app, 1);
    g_img_frames44      = load_ach_ui_stem(app, "ach_tile_frames_44");
    if (step_cb) step_cb(app, 1);
    g_img_pips8         = load_ach_ui_stem(app, "ach_tier_pips_8");
    if (step_cb) step_cb(app, 1);
    g_img_toast_bg      = load_ach_ui_stem(app, "ach_toast_bg");
    if (step_cb) step_cb(app, 1);
    g_img_rew_icons40   = load_ach_ui_stem(app, "ach_reward_icons_40");
    if (step_cb) step_cb(app, 1);
    g_img_rew_icons_lock= load_ach_ui_stem(app, "ach_reward_icons_locked_40");
    if (step_cb) step_cb(app, 1);

    static const char *const k_frog_names[6] = { NULL, "emerald", "obsidian", "sungod", "cosmic", "prismatic" };
    for (int s = 1; s <= 5; ++s) {
        char p1[96], p2[96], p3[96], p4[96];
        snprintf(p1, sizeof(p1), "images\\ach_frog_%s", k_frog_names[s]);
        snprintf(p2, sizeof(p2), "images\\ach_frog_%s_top", k_frog_names[s]);
        snprintf(p3, sizeof(p3), "images\\ach_frog_%s_tongue", k_frog_names[s]);
        snprintf(p4, sizeof(p4), "images\\ach_frog_%s_eyeblink", k_frog_names[s]);
        g_img_frog_body[s]   = load_sexy_image_stem(app, p1);
        g_img_frog_top[s]    = load_sexy_image_stem(app, p2);
        g_img_frog_tongue[s] = load_sexy_image_stem(app, p3);
        g_img_frog_blink[s]  = load_sexy_image_stem(app, p4);
        if (step_cb) step_cb(app, 1);
    }

    if (g_img_trophies) {
        int tw = zhu_img_width(g_img_trophies), th = zhu_img_height(g_img_trophies);
        uint32_t *bits = zhu_img_get_bits(g_img_trophies);
        int sw = tw / 6, sh = th / 3;
        if (bits && sw >= 16 && sh >= 16) {
            memset(g_trophy_hitmask, 0, sizeof(g_trophy_hitmask));
            for (int t = 0; t < 6; ++t) {
                for (int y = 0; y < 192; ++y) {
                    int sy = (y * sh) / 192;
                    for (int x = 0; x < 128; ++x) {
                        int sx = t * sw + (x * sw) / 128;
                        uint32_t a = (bits[(size_t)sy * (size_t)tw + (size_t)sx] >> 24) & 0xFFu;
                        if (a >= 24u) {
                            int bi = y * 128 + x;
                            g_trophy_hitmask[t][bi >> 3] |= (uint8_t)(1u << (bi & 7));
                        }
                    }
                }
            }
            g_has_hitmask = 1;
        }
    }

    ensure_vfx_strips_loaded(app);
    bake_vfx_procedural_textures(app);
    if (step_cb) step_cb(app, 1);

    InterlockedExchange(&g_synth_session_pinned, 0);
    if (g_synth_sess) {
        zc_ach_session_close(g_synth_sess);
        g_synth_sess = NULL;
    }

    DWORD dt = GetTickCount() - t0;
    logf_("Loaded ach textures in %lums (synth=%ld, via=%s): bg=%p rew=%p ov=%p tr=%p(%dx%d hm=%d) cardTr=%p(%dx%d) ic=%p rewIc=%p(%p) frogs=[%p,%p,%p,%p,%p] tops=[%p,%p,%p,%p,%p] tongues=[%p,%p,%p,%p,%p] blinks=[%p,%p,%p,%p,%p]",
          (unsigned long)dt, (long)g_synth_used_count, step_cb ? "LoadingThread" : "FallbackUI",
          g_img_ach_bg, g_img_rew_bg, g_img_border_ov,
          g_img_trophies, g_img_trophies ? zhu_img_width(g_img_trophies) : 0,
          g_img_trophies ? zhu_img_height(g_img_trophies) : 0, g_has_hitmask,
          g_img_card_trophies, g_img_card_trophies ? zhu_img_width(g_img_card_trophies) : 0,
          g_img_card_trophies ? zhu_img_height(g_img_card_trophies) : 0,
          g_img_icons40, g_img_rew_icons40, g_img_rew_icons_lock,
          g_img_frog_body[1], g_img_frog_body[2], g_img_frog_body[3], g_img_frog_body[4], g_img_frog_body[5],
          g_img_frog_top[1], g_img_frog_top[2], g_img_frog_top[3], g_img_frog_top[4], g_img_frog_top[5],
          g_img_frog_tongue[1], g_img_frog_tongue[2], g_img_frog_tongue[3], g_img_frog_tongue[4], g_img_frog_tongue[5],
          g_img_frog_blink[1], g_img_frog_blink[2], g_img_frog_blink[3], g_img_frog_blink[4], g_img_frog_blink[5]);
    InterlockedExchange(&g_imgs_load_state, 2);
}

static void ensure_images_loaded(void *app)
{
    if (g_imgs_load_state == 2 || g_imgs_load_state == 1 || !app || !g_fnGetImage) return;
    ensure_images_loaded_stepped(app, NULL);
}

static void draw_img_stretch(void *g, void *img, int dx, int dy, int dw, int dh, int sx, int sy, int sw, int sh)
{
    if (!g || !img || !g_fnDrawDstSrc || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    int dst[4] = { dx, dy, dw, dh };
    int src[4] = { sx, sy, sw, sh };
    g_fnDrawDstSrc(g, img, dst, src);
}

static void fill_rgba(void *g, int x, int y, int w, int h, uint32_t rgb, int a)
{
    if (!g || !g_fnFillRect || !g_fnSetColor || w <= 0 || h <= 0) return;
    int col[4] = { (int)((rgb >> 16) & 0xFFu), (int)((rgb >> 8) & 0xFFu), (int)(rgb & 0xFFu), a };
    g_fnSetColor(g, col);
    g_fnFillRect(g, x, y, w, h);
}

static void *pick_font(void **pp_pref)
{
    if (pp_pref && *pp_pref && !IsBadReadPtr(*pp_pref, sizeof(void *))) return *pp_pref;
    if (g_ppFont10 && *g_ppFont10) return *g_ppFont10;
    if (g_ppFontDialog && *g_ppFontDialog) return *g_ppFontDialog;
    if (g_ppFont12 && *g_ppFont12) return *g_ppFont12;
    return NULL;
}

static int font_str_w(void *font, const char *txt)
{
    if (!font || !txt || !txt[0] || IsBadReadPtr(font, sizeof(void *))) return 0;
    void **vt = *(void ***)font;
    if (!vt || IsBadCodePtr((FARPROC)(uintptr_t)vt[0x1C / 4])) return 0;
    typedef int (__attribute__((thiscall)) *StrWFn)(void *, const void *);
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, txt);
    return ((StrWFn)vt[0x1C / 4])(font, &ms);
}

static int font_height(void *font)
{
    if (!font || IsBadReadPtr(font, sizeof(void *))) return 12;
    void **vt = *(void ***)font;
    if (!vt || IsBadCodePtr((FARPROC)(uintptr_t)vt[0x10 / 4])) return 12;
    typedef int (__attribute__((thiscall)) *HFn)(void *);
    int h = ((HFn)vt[0x10 / 4])(font);
    return (h > 4 && h < 80) ? h : 12;
}

static void draw_str(void *g, void *font, const char *txt, int x, int y, uint32_t rgb, int a)
{
    if (!g || !font || !txt || !txt[0] || !g_fnSetFont || !g_fnSetColor || !g_fnDrawString) return;
    int col[4] = { (int)((rgb >> 16) & 0xFFu), (int)((rgb >> 8) & 0xFFu), (int)(rgb & 0xFFu), a };
    g_fnSetFont(g, font);
    g_fnSetColor(g, col);
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, txt);
    g_fnDrawString(g, &ms, x, y);
}

/* Word-wrap text into up to 2 lines fitting max_w pixels */
static int wrap_2lines(void *font, const char *src, int max_w, char l1[96], char l2[96])
{
    l1[0] = '\0'; l2[0] = '\0';
    if (!src || !src[0]) return 0;
    if (font_str_w(font, src) <= max_w) {
        snprintf(l1, 96, "%s", src);
        return 1;
    }
    const char *p = src;
    char cur[96] = "";
    int line = 0;
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        const char *ws = p;
        while (*p && *p != ' ') p++;
        size_t wlen = (size_t)(p - ws);
        char cand[128];
        if (cur[0]) snprintf(cand, sizeof(cand), "%s %.*s", cur, (int)wlen, ws);
        else snprintf(cand, sizeof(cand), "%.*s", (int)wlen, ws);

        if (font_str_w(font, cand) <= max_w || !cur[0]) {
            snprintf(cur, sizeof(cur), "%s", cand);
        } else if (line == 0) {
            snprintf(l1, 96, "%s", cur);
            snprintf(cur, sizeof(cur), "%.*s", (int)wlen, ws);
            line = 1;
        } else {
            snprintf(cand, sizeof(cand), "%s %.*s", cur, (int)wlen, ws);
            snprintf(cur, sizeof(cur), "%s", cand);
        }
    }
    if (line == 0) {
        snprintf(l1, 96, "%s", cur);
        return 1;
    }
    while (strlen(cur) > 3 && font_str_w(font, cur) > max_w) {
        size_t n = strlen(cur);
        cur[n - 1] = '\0';
        if (n >= 4) { cur[n - 2] = '.'; cur[n - 3] = '.'; }
    }
    snprintf(l2, 96, "%s", cur);
    return 2;
}

/* ------------------------------ Screen Metric Helpers ------------------------------ */

static void get_screen_metrics(void *app, int *out_W, int *out_H, int *out_cw, int *out_ch, int *out_xo, int *out_yo)
{
    int W = 640, H = 480;
    HMODULE hZrh = GetModuleHandleA("zumareshandler.dll");
    if (!hZrh) hZrh = GetModuleHandleA("zumadisplay.dll");
    if (hZrh) {
        typedef void (__cdecl *GetDimFn)(int *, int *);
        GetDimFn fn = (GetDimFn)(uintptr_t)GetProcAddress(hZrh, "ZRH_GetDimensions");
        if (fn) fn(&W, &H);
    }
    if (W <= 0 || H <= 0) {
        W = zhu_app_screen_w(app);
        H = zhu_app_screen_h(app);
    }
    if (W < 320) W = 640;
    if (H < 240) H = 480;
    double scx = (double)W / 640.0, scy = (double)H / 480.0;
    double sc = (scx < scy) ? scx : scy;
    int cw = (int)(640.0 * sc + 0.5);
    int ch = (int)(480.0 * sc + 0.5);
    int xo = (W - cw) / 2;
    int yo = (H - ch) / 2;
    if (out_W) *out_W = W;
    if (out_H) *out_H = H;
    if (out_cw) *out_cw = cw;
    if (out_ch) *out_ch = ch;
    if (out_xo) *out_xo = xo;
    if (out_yo) *out_yo = yo;
}

static void project_rect(const ZacRectCfg *r, int sw, int sh, int cw, int ch, RECT *out)
{
    double sx = (double)cw / (double)(sw > 0 ? sw : 640);
    double sy = (double)ch / (double)(sh > 0 ? sh : 480);
    out->left   = (LONG)(r->x * sx + (r->x < 0 ? -0.5 : 0.5));
    out->top    = (LONG)(r->y * sy + (r->y < 0 ? -0.5 : 0.5));
    out->right  = out->left + (LONG)(r->w * sx + 0.5);
    out->bottom = out->top  + (LONG)(r->h * sy + 0.5);
}

/* Unified MainMenu Trophies button projection mirroring zumareshandler MainMenuSpaceX/Y:
 *  - Case 1 (mm_has_space, e.g. Full-Game <MainMenu space="1200x675">): scale by W/sw, H/sh then subtract (xo, yo).
 *  - Case 2 (!mm_has_space && trophies_has_rect, e.g. Patch-Only populated layout.xml): already 1:1 in (0..cw, 0..ch).
 *  - Case 3 (!trophies_has_rect): auto-inherit canonical (8,288,128x192) scaled by cw/640, ch/480. */
static void project_trophies_rect(int W, int H, int cw, int ch, int xo, int yo, RECT *out)
{
    const ZacRectCfg *r = &g_lay.trophies_btn;
    if (is_customres_active() && g_lay.mm_has_space && g_lay.mm_space_w > 0 && g_lay.mm_space_h > 0) {
        double sx = (double)W / (double)g_lay.mm_space_w;
        double sy = (double)H / (double)g_lay.mm_space_h;
        out->left   = (LONG)(r->x * sx + (r->x < 0 ? -0.5 : 0.5)) - xo;
        out->top    = (LONG)(r->y * sy + (r->y < 0 ? -0.5 : 0.5)) - yo;
        out->right  = out->left + (LONG)(r->w * sx + 0.5);
        out->bottom = out->top  + (LONG)(r->h * sy + 0.5);
    } else if (is_customres_active() && g_lay.trophies_has_rect) {
        out->left   = (LONG)r->x;
        out->top    = (LONG)r->y;
        out->right  = out->left + (LONG)r->w;
        out->bottom = out->top  + (LONG)r->h;
    } else {
        ZacRectCfg def = { 1, 8, 288, 128, 192 };
        project_rect(&def, 640, 480, cw, ch, out);
    }
}

static int pt_in_rect(int x, int y, const RECT *r)
{
    return x >= r->left && x < r->right && y >= r->top && y < r->bottom;
}

/* ------------------------------ Modal & UI State ------------------------------ */

static int  g_modal_mode = ZAC_MODAL_NONE;
static int  g_trophies_state = 0; /* 0=normal, 1=hover, 2=down */
static int  g_back_state = 0;
static int  g_right_state = 0;
static int  g_export_btn_state = 0;
static RECT g_export_btn_rc = { 0, 0, 0, 0 };
static int  g_scroll_y = 0;
static int  g_wheel_accum = 0;
static int  g_max_scroll_y = 0;
static int  g_dragging_sb = 0;
static int  g_drag_start_y = 0;
static int  g_drag_start_scroll = 0;
static int  g_hover_item = -1;
static int  g_hover_arrow = 0; /* 0=none, -1=prev '<', +1=next '>' */
static int  g_selected_reward = 0;

typedef struct {
    uint8_t pip_group;
    uint8_t count;      /* 1 for standalone, 2..4 for tiered */
    uint8_t members[4]; /* indices into k_ach_defs[] ordered by pip_idx */
} ZacAchCard;

static ZacAchCard g_ach_cards[ZAC_TOTAL_ACHIEVEMENTS];
static int g_ach_card_count = 0;
static int8_t g_ach_card_peek[ZAC_TOTAL_ACHIEVEMENTS]; /* -1 = auto, else 0..count-1 */

static void build_ach_card_list(void)
{
    if (g_ach_card_count > 0) return;
    memset(g_ach_cards, 0, sizeof(g_ach_cards));
    memset(g_ach_card_peek, -1, sizeof(g_ach_card_peek));
    int n = 0;
    for (int i = 0; i < ZAC_TOTAL_ACHIEVEMENTS; ++i) {
        uint8_t pg = k_ach_defs[i].pip_group;
        if (pg == 0) {
            g_ach_cards[n].pip_group = 0;
            g_ach_cards[n].count = 1;
            g_ach_cards[n].members[0] = (uint8_t)i;
            n++;
        } else {
            int found = -1;
            for (int c = 0; c < n; ++c) {
                if (g_ach_cards[c].pip_group == pg) { found = c; break; }
            }
            if (found < 0) {
                found = n++;
                g_ach_cards[found].pip_group = pg;
                g_ach_cards[found].count = 0;
            }
            uint8_t pidx = k_ach_defs[i].pip_idx;
            if (pidx >= 4) pidx = 3;
            g_ach_cards[found].members[pidx] = (uint8_t)i;
            if ((uint8_t)(pidx + 1) > g_ach_cards[found].count) {
                g_ach_cards[found].count = (uint8_t)(pidx + 1);
            }
        }
    }
    g_ach_card_count = n;
    logf_("Consolidated %d achievements into %d cards", ZAC_TOTAL_ACHIEVEMENTS, g_ach_card_count);
}
static char g_status_banner[160] = "";
static char g_status_sub[160] = "";
static int  g_status_banner_ok = 1;
static DWORD g_status_banner_until = 0;
static int  g_mouse_fx = -1, g_mouse_fy = -1; /* game framebuffer coords (0..W, 0..H) */
static uint8_t g_saved_mm_vis[6] = { 1, 1, 1, 1, 1, 1 };
static int  g_mm_btns_hidden = 0;

static void *g_cur_mm = NULL;
static void *g_cur_board = NULL;
static HWND  g_hwnd = NULL;
static WNDPROC g_orig_wndproc = NULL;

static ZHU_Hook g_hk_drawscreen;
static ZHU_Hook g_hk_gun_draw;
static ZHU_Hook g_hk_gun_draw_scaled;
static ZHU_Hook g_hk_do_score;
static ZHU_Hook g_hk_act_power;
static ZHU_Hook g_hk_add_explosion;
static ZHU_Hook g_hk_ball_draw_expl;
static ZHU_Hook g_hk_explode_ball;
static ZHU_Hook g_hk_do_level_up;
static ZHU_Hook g_hk_do_lose_life;
static ZHU_Hook g_hk_gun_fire;
static ZHU_Hook g_hk_reset_inarow;
static ZHU_Hook g_hk_delete_user;
static ZHU_Hook g_hk_draw_bullets;
static ZHU_Hook g_hk_draw_path_sparkles;
static ZHU_Hook g_hk_level_end_bonus;
typedef void (__attribute__((thiscall)) *ZacGunCreateCachedFn)(void *gun);
typedef int  (__attribute__((thiscall)) *ZacCurveGetLenFn)(void *cm);
typedef void (__attribute__((thiscall)) *ZacCurveGetPtFn)(void *cm, int wp, int *out_x, int *out_y, uint32_t *out_prio);
typedef void (__stdcall *ZacZprSetUpdateCbFn)(void (__cdecl *cb)(void));
typedef void (__stdcall *ZacZprSetDrawCbFn)(void (__cdecl *cb)(void *g, int prio));
typedef void (__stdcall *ZacZprSetSuppressFn)(int suppress);
static ZacGunCreateCachedFn g_fnGunCreateCachedImage = NULL;
static ZacCurveGetLenFn     g_fnCurveGetPathLen      = NULL;
static ZacCurveGetPtFn      g_fnCurveGetPoint        = NULL;
static ZacZprSetUpdateCbFn  g_fnZprSetUpdateCb       = NULL;
static ZacZprSetDrawCbFn    g_fnZprSetDrawCb         = NULL;
static ZacZprSetSuppressFn  g_fnZprSetSuppressAdd    = NULL;
static void *g_cached_gun_ptr = NULL;
static int   g_cached_gun_skin = -1;
static DWORD g_cached_gun_ms = 0;
static int   g_in_gun_rebake = 0;
#define ZAC_OPT_ACH_BTN_ID 9001
static void *g_opt_dlg = NULL;
static void *g_opt_ach_btn = NULL;
static int   g_modal_from_options = 0;
static ZHU_Hook g_hk_opt_ctor;
static ZHU_Hook g_hk_opt_dtor;
static ZHU_Hook g_hk_opt_add;
static ZHU_Hook g_hk_opt_rem;
static ZHU_Hook g_hk_opt_resize;
static ZHU_Hook g_hk_opt_btndep;
typedef void (__attribute__((thiscall)) *ZacMgrWidgetFn)(void *mgr, void *w);
static ZacMgrWidgetFn g_fnMgrAdd = NULL;
static ZacMgrWidgetFn g_fnMgrRem = NULL;
typedef void * (__cdecl *ZacMakeDialogBtnFn)(int id, int listener, const void *msvc_str, int draw_frame, int u1, int u2);
static ZacMakeDialogBtnFn g_fnMakeDialogButton = NULL;
static ZacWidgetDrawFn g_orig_mm_draw = NULL;
static void **g_mm_vt_slot = NULL;
static ZacWidgetDrawFn g_orig_board_draw = NULL;
static void **g_board_vt_slot = NULL;
static int (__attribute__((thiscall)) *g_fnBallGetPowerType)(void *ball) = NULL;
static int   g_custom_laser_active = 0;
static void *g_custom_laser_board  = NULL;
static volatile int g_suppress_vanilla_bomb_exp = 0;
static volatile int g_suppress_vanilla_end_exp  = 0;
static HCURSOR g_hAztecCursor[2]   = { NULL, NULL };

static void *get_live_mm(void *app)
{
    if (!app || IsBadReadPtr(app, 0x10u)) return NULL;
    int vc80 = zuma_abi_is_vc80();
    uint32_t ab = zuma_abi_app_bias();
    size_t off = vc80 ? (0x5DCu + ab) : 0x5E8u;
    if (IsBadReadPtr((const uint8_t *)app + off, sizeof(void *))) return NULL;
    return *(void * const *)((const uint8_t *)app + off);
}

static void *get_live_board(void *app)
{
    if (!app || IsBadReadPtr(app, 0x10u)) return NULL;
    return zhu_app_board(app);
}

static void mark_dirty(void *w)
{
    if (!w || IsBadReadPtr(w, sizeof(void *))) return;
    int vc80 = zuma_abi_is_vc80();
    size_t slot = vc80 ? (0x4Cu / 4u) : (0xACu / 4u);
    void **vt = *(void ***)w;
    if (!vt || IsBadReadPtr(vt, (slot + 1u) * sizeof(void *))) return;
    ZacMarkDirtyFn fn = (ZacMarkDirtyFn)(uintptr_t)vt[slot];
    if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) fn(w);
}

static void set_mm_sibling_btns_hidden(void *mm, int hide)
{
    int vc80 = zuma_abi_is_vc80();
    uint32_t wb = zuma_abi_widget_bias();
    size_t vis_off = vc80 ? 0x54u : 0x19u;
    if (!mm || IsBadReadPtr(mm, 0x78u + wb)) return;

    /* Direct mVisible byte toggle (matches zumatestingkit.dll ZTK_DrawHelpScreen) —
     * avoids unsafe virtual SetVisible calls inside Draw(). */
    if (hide) {
        if (!g_mm_btns_hidden) {
            for (int i = 0; i < 6; ++i) {
                void *b = *(void **)((uint8_t *)mm + 0x5Cu + wb + (size_t)i * 4u);
                if (b && !IsBadReadPtr(b, vis_off + 8u) && *(void **)b != NULL) {
                    g_saved_mm_vis[i] = *((uint8_t *)b + vis_off);
                } else {
                    g_saved_mm_vis[i] = 1;
                }
            }
            g_mm_btns_hidden = 1;
        }
        for (int i = 0; i < 6; ++i) {
            void *b = *(void **)((uint8_t *)mm + 0x5Cu + wb + (size_t)i * 4u);
            if (b && !IsBadReadPtr(b, vis_off + 8u) && *(void **)b != NULL) {
                *((uint8_t *)b + vis_off) = 0;
            }
        }
    } else if (g_mm_btns_hidden) {
        for (int i = 0; i < 6; ++i) {
            void *b = *(void **)((uint8_t *)mm + 0x5Cu + wb + (size_t)i * 4u);
            if (b && !IsBadReadPtr(b, vis_off + 8u) && *(void **)b != NULL) {
                *((uint8_t *)b + vis_off) = g_saved_mm_vis[i] ? 1 : 0;
            }
        }
        g_mm_btns_hidden = 0;
    }
}

static void mark_modal_dirty(void *app)
{
    if (!app) return;
    void *mm = get_live_mm(app);
    if (mm) mark_dirty(mm);
    if (g_opt_dlg) mark_dirty(g_opt_dlg);
    void *bd = get_live_board(app);
    if (bd) mark_dirty(bd);
}

static void zac_gfx_set_trans(void *g, int x, int y)
{
    if (!g) return;
    if (zuma_abi_is_vc80()) {
        *(float *)((uint8_t *)g + 0x08u) = (float)x;
        *(float *)((uint8_t *)g + 0x0Cu) = (float)y;
    } else {
        *(int *)((uint8_t *)g + 0x08u) = x;
        *(int *)((uint8_t *)g + 0x0Cu) = y;
    }
}

static void update_prismatic_frog_textures(void);
static void update_cosmic_frog_textures(void);

static void set_modal_mode(int mode)
{
    if (mode == g_modal_mode) return;
    if (mode != ZAC_MODAL_NONE) load_layout_xml(0);
    g_modal_mode = mode;
    if (mode == ZAC_MODAL_NONE) g_modal_from_options = 0;
    g_scroll_y = 0;
    g_wheel_accum = 0;
    g_dragging_sb = 0;
    g_back_state = 0;
    g_right_state = 0;
    g_export_btn_state = 0;
    g_hover_item = -1;
    g_hover_arrow = 0;
    if (mode == ZAC_MODAL_REWARDS) {
        int sk = cur_save()->equipped_skin;
        g_selected_reward = (sk >= 0 && sk <= 5) ? sk : 0;
    } else if (mode == ZAC_MODAL_ACHIEVEMENTS) {
        memset(g_ach_card_peek, -1, sizeof(g_ach_card_peek));
    }
    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
    void *mm = get_live_mm(app);
    if (mm && !g_modal_from_options) {
        set_mm_sibling_btns_hidden(mm, mode != ZAC_MODAL_NONE);
    }
    mark_modal_dirty(app);
    if (g_fnSetCursor && app) g_fnSetCursor(app, 0);
    logf_("Modal mode -> %d (from_options=%d)", mode, g_modal_from_options);
}

/* ------------------------------ Animated Cancun Trophy Card & JPG Export ------------------------------ */

typedef struct { char ch; uint8_t r[7]; } ZacGlyph5x7;
static const ZacGlyph5x7 k_font5x7[] = {
    { ' ', {0x00,0x00,0x00,0x00,0x00,0x00,0x00} },
    { 'A', {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11} },
    { 'B', {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E} },
    { 'C', {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E} },
    { 'D', {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C} },
    { 'E', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F} },
    { 'F', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10} },
    { 'G', {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F} },
    { 'H', {0x11,0x11,0x11,0x1F,0x11,0x11,0x11} },
    { 'I', {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E} },
    { 'J', {0x07,0x02,0x02,0x02,0x12,0x12,0x0C} },
    { 'K', {0x11,0x12,0x14,0x18,0x14,0x12,0x11} },
    { 'L', {0x10,0x10,0x10,0x10,0x10,0x10,0x1F} },
    { 'M', {0x11,0x1B,0x15,0x15,0x11,0x11,0x11} },
    { 'N', {0x11,0x19,0x15,0x13,0x11,0x11,0x11} },
    { 'O', {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E} },
    { 'P', {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10} },
    { 'Q', {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D} },
    { 'R', {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11} },
    { 'S', {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E} },
    { 'T', {0x1F,0x04,0x04,0x04,0x04,0x04,0x04} },
    { 'U', {0x11,0x11,0x11,0x11,0x11,0x11,0x0E} },
    { 'V', {0x11,0x11,0x11,0x11,0x11,0x0A,0x04} },
    { 'W', {0x11,0x11,0x11,0x15,0x15,0x1B,0x11} },
    { 'X', {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11} },
    { 'Y', {0x11,0x11,0x0A,0x04,0x04,0x04,0x04} },
    { 'Z', {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F} },
    { '0', {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E} },
    { '1', {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E} },
    { '2', {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F} },
    { '3', {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E} },
    { '4', {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02} },
    { '5', {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E} },
    { '6', {0x0E,0x10,0x10,0x1E,0x11,0x11,0x0E} },
    { '7', {0x1F,0x01,0x02,0x04,0x08,0x08,0x08} },
    { '8', {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E} },
    { '9', {0x0E,0x11,0x11,0x0F,0x01,0x01,0x0E} },
    { ':', {0x00,0x04,0x04,0x00,0x04,0x04,0x00} },
    { '/', {0x01,0x01,0x02,0x04,0x08,0x10,0x10} },
    { '-', {0x00,0x00,0x00,0x1F,0x00,0x00,0x00} },
    { '.', {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C} },
    { '%', {0x19,0x19,0x02,0x04,0x08,0x13,0x13} },
    { '(', {0x02,0x04,0x08,0x08,0x08,0x04,0x02} },
    { ')', {0x08,0x04,0x02,0x02,0x02,0x04,0x08} },
    { '!', {0x04,0x04,0x04,0x04,0x04,0x00,0x04} },
    { '|', {0x04,0x04,0x04,0x04,0x04,0x04,0x04} },
    { '_', {0x00,0x00,0x00,0x00,0x00,0x00,0x1F} },
    { '>', {0x10,0x08,0x04,0x02,0x04,0x08,0x10} }
};

typedef struct {
    uint32_t bg_top;
    uint32_t bg_bot;
    uint32_t accent;
    uint32_t accent2;
    uint32_t glow;
    uint32_t border_outer;
    uint32_t border_inner;
} ZacCardTheme;

static const ZacCardTheme k_card_theme[6] = {
    { 0x20241Du, 0x10130Eu, 0xC8C2A8u, 0x8E9280u, 0x7A806Cu, 0x98947Au, 0x525648u }, /* 0 Stone    */
    { 0x2C1D14u, 0x140C08u, 0xE89B58u, 0xC87234u, 0xD88238u, 0xCD7F32u, 0x7A4A24u }, /* 1 Bronze   */
    { 0x1B222Au, 0x0E1218u, 0xE2ECF8u, 0x94B8DCu, 0xA8C8ECu, 0xC0C8D4u, 0x62748Au }, /* 2 Silver   */
    { 0x2A210Eu, 0x120E06u, 0xFFE266u, 0xFFA828u, 0xFFD440u, 0xE8BD44u, 0x8E6E20u }, /* 3 Gold     */
    { 0x0E242Cu, 0x08131Au, 0x84F2FFu, 0x48B8F0u, 0x4EE4FFu, 0x7CE8FFu, 0x2C829Cu }, /* 4 Platinum */
    { 0x1E1234u, 0x0B0818u, 0xE2A4FFu, 0x5EE8FFu, 0xB86CFFu, 0xD07AFFu, 0x4CC0FFu }  /* 5 Cosmic   */
};

static const char *const k_card_title_names[6] = {
    "NONE", "TEMPLE SEEKER", "GAP PIERCER", "HIGH PRIEST", "FIFTH SUN CHAMP", "SUPREME SOVEREIGN"
};

static const uint8_t *find_glyph5x7(char c)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    for (size_t i = 0; i < sizeof(k_font5x7) / sizeof(k_font5x7[0]); ++i) {
        if (k_font5x7[i].ch == c) return k_font5x7[i].r;
    }
    return k_font5x7[0].r;
}

static void collect_top8_achievements(const ZacSaveFile *sv, int out_idx[8])
{
    for (int i = 0; i < 8; ++i) out_idx[i] = -1;
    int got = 0;
    for (int tier = 5; tier >= 1 && got < 8; --tier) {
        for (int i = 0; i < ZAC_TOTAL_ACHIEVEMENTS && got < 8; ++i) {
            if (sv->unlocked[i] && k_ach_defs[i].tier == tier) {
                out_idx[got++] = i;
            }
        }
    }
}

static uint32_t card_lerp_rgb(uint32_t c0, uint32_t c1, float t)
{
    if (t <= 0.0f) return c0;
    if (t >= 1.0f) return c1;
    int r0 = (int)((c0 >> 16) & 0xFFu), g0 = (int)((c0 >> 8) & 0xFFu), b0 = (int)(c0 & 0xFFu);
    int r1 = (int)((c1 >> 16) & 0xFFu), g1 = (int)((c1 >> 8) & 0xFFu), b1 = (int)(c1 & 0xFFu);
    int r = r0 + (int)((float)(r1 - r0) * t + 0.5f);
    int g = g0 + (int)((float)(g1 - g0) * t + 0.5f);
    int b = b0 + (int)((float)(b1 - b0) * t + 0.5f);
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void rgb_put_px(uint8_t *rgb, int W, int H, int x, int y, uint32_t col, int alpha)
{
    if (x < 0 || y < 0 || x >= W || y >= H || alpha <= 0) return;
    uint8_t *p = rgb + ((size_t)y * (size_t)W + (size_t)x) * 3u;
    int sr = (int)((col >> 16) & 0xFFu);
    int sg = (int)((col >> 8) & 0xFFu);
    int sb = (int)(col & 0xFFu);
    if (alpha >= 255) {
        p[0] = (uint8_t)sr; p[1] = (uint8_t)sg; p[2] = (uint8_t)sb;
    } else {
        int ia = 255 - alpha;
        p[0] = (uint8_t)((sr * alpha + (int)p[0] * ia) / 255);
        p[1] = (uint8_t)((sg * alpha + (int)p[1] * ia) / 255);
        p[2] = (uint8_t)((sb * alpha + (int)p[2] * ia) / 255);
    }
}

static void rgb_put_px_add(uint8_t *rgb, int W, int H, int x, int y, uint32_t col, int alpha)
{
    if (x < 0 || y < 0 || x >= W || y >= H || alpha <= 0) return;
    uint8_t *p = rgb + ((size_t)y * (size_t)W + (size_t)x) * 3u;
    int sr = (int)p[0] + ((int)((col >> 16) & 0xFFu) * alpha) / 255;
    int sg = (int)p[1] + ((int)((col >> 8) & 0xFFu) * alpha) / 255;
    int sb = (int)p[2] + ((int)(col & 0xFFu) * alpha) / 255;
    p[0] = (uint8_t)(sr > 255 ? 255 : sr);
    p[1] = (uint8_t)(sg > 255 ? 255 : sg);
    p[2] = (uint8_t)(sb > 255 ? 255 : sb);
}

static void rgb_fill_rect(uint8_t *rgb, int W, int H, int x, int y, int rw, int rh, uint32_t col, int alpha)
{
    int x0 = (x < 0) ? 0 : x, y0 = (y < 0) ? 0 : y;
    int x1 = (x + rw > W) ? W : (x + rw), y1 = (y + rh > H) ? H : (y + rh);
    for (int yy = y0; yy < y1; ++yy) {
        for (int xx = x0; xx < x1; ++xx) rgb_put_px(rgb, W, H, xx, yy, col, alpha);
    }
}

static void rgb_draw_border(uint8_t *rgb, int W, int H, int x, int y, int rw, int rh, int thick, uint32_t col)
{
    rgb_fill_rect(rgb, W, H, x, y, rw, thick, col, 255);
    rgb_fill_rect(rgb, W, H, x, y + rh - thick, rw, thick, col, 255);
    rgb_fill_rect(rgb, W, H, x, y, thick, rh, col, 255);
    rgb_fill_rect(rgb, W, H, x + rw - thick, y, thick, rh, col, 255);
}

static void rgb_blit_argb_region(uint8_t *rgb, int W, int H,
                                 const uint32_t *bits, int iw, int ih,
                                 int sx0, int sy0, int sw, int sh,
                                 int dx0, int dy0, int dw, int dh)
{
    if (!bits || iw <= 0 || ih <= 0 || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    for (int dy = 0; dy < dh; ++dy) {
        float v = ((float)dy + 0.5f) * (float)sh / (float)dh - 0.5f;
        int iy = sy0 + (int)floorf(v + 0.5f);
        if (iy < 0) iy = 0; else if (iy >= ih) iy = ih - 1;
        for (int dx = 0; dx < dw; ++dx) {
            float u = ((float)dx + 0.5f) * (float)sw / (float)dw - 0.5f;
            int ix = sx0 + (int)floorf(u + 0.5f);
            if (ix < 0) ix = 0; else if (ix >= iw) ix = iw - 1;
            uint32_t argb = bits[(size_t)iy * (size_t)iw + (size_t)ix];
            int a = (int)((argb >> 24) & 0xFFu);
            if (a > 6) rgb_put_px(rgb, W, H, dx0 + dx, dy0 + dy, argb & 0xFFFFFFu, a);
        }
    }
}

static void rgb_draw_text5x7(uint8_t *rgb, int W, int H, int x, int y, int scale, const char *txt, uint32_t col)
{
    if (!txt || scale < 1) return;
    int cx = x;
    for (const char *p = txt; *p; ++p) {
        const uint8_t *gl = find_glyph5x7(*p);
        for (int r = 0; r < 7; ++r) {
            for (int c = 0; c < 5; ++c) {
                if (gl[r] & (1u << (4 - c))) {
                    rgb_fill_rect(rgb, W, H, cx + c * scale + 2, y + r * scale + 2, scale, scale, 0x090C07u, 200);
                }
            }
        }
        for (int r = 0; r < 7; ++r) {
            for (int c = 0; c < 5; ++c) {
                if (gl[r] & (1u << (4 - c))) {
                    rgb_fill_rect(rgb, W, H, cx + c * scale, y + r * scale, scale, scale, col, 255);
                }
            }
        }
        cx += 6 * scale;
    }
}

/* Genuine Cancun12 bitmap font loader for crisp 1200x675 JPG Trophy Card export */
typedef struct {
    int tried;
    int loaded;
    int count;
    char ch[128];
    int adv[128];
    int rx[128], ry[128], rw[128], rh[128];
    int ox[128], oy[128];
    int space_adv;
    int atlas_w, atlas_h;
    uint8_t *cov; /* grayscale 0..255 coverage atlas */
} ZacCancunFont;

static ZacCancunFont g_cancun_font;

static const char *cf_find_block(const char *txt, const char *key)
{
    const char *p = strstr(txt, key);
    if (!p) return NULL;
    p += strlen(key);
    while (*p && *p != '(') p++;
    return (*p == '(') ? (p + 1) : NULL;
}

static void ensure_cancun_font_loaded(void *app)
{
    if (g_cancun_font.tried || !app) return;
    g_cancun_font.tried = 1;
    g_cancun_font.space_adv = 5;

    char gdir[MAX_PATH] = {0}, fpath[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    snprintf(fpath, sizeof(fpath), "%s\\fonts\\Cancun12.txt", gdir[0] ? gdir : ".");

    HANDLE hf = CreateFileA(fpath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        logf_("Cancun12.txt not found at %s (5x7 fallback)", fpath);
        return;
    }
    DWORD fsz = GetFileSize(hf, NULL);
    if (fsz == INVALID_FILE_SIZE || fsz < 64 || fsz > 65536) {
        CloseHandle(hf);
        return;
    }
    char *txt = (char *)malloc(fsz + 1u);
    if (!txt) { CloseHandle(hf); return; }
    DWORD rd = 0;
    ReadFile(hf, txt, fsz, &rd, NULL);
    CloseHandle(hf);
    txt[rd] = '\0';

    /* Parse CharList (handles BOTH 'x' and "'" double-quoted single-quote token on line 7!) */
    int nc = 0;
    const char *p = cf_find_block(txt, "Define CharList");
    while (p && *p && *p != ';' && nc < 128) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',') p++;
        if (*p == ')') break;
        if (*p == '\'' || *p == '"') {
            char delim = *p++;
            g_cancun_font.ch[nc++] = *p++;
            while (*p && *p != delim) p++;
            if (*p == delim) p++;
        } else {
            p++;
        }
    }

    /* Parse WidthList */
    int nw = 0;
    p = cf_find_block(txt, "Define WidthList");
    while (p && *p && *p != ';' && nw < nc) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',') p++;
        if (*p == ')') break;
        char *endp = NULL;
        long v = strtol(p, &endp, 10);
        if (endp == p) break;
        g_cancun_font.adv[nw++] = (int)v;
        p = endp;
    }

    /* Parse RectList */
    int nr = 0;
    p = cf_find_block(txt, "Define RectList");
    while (p && *p && *p != ';' && nr < nc) {
        while (*p && *p != '(' && *p != ')') p++;
        if (*p != '(') break;
        p++;
        int vals[4] = { 0, 0, 0, 0 };
        for (int k = 0; k < 4; ++k) {
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',') p++;
            char *endp = NULL;
            vals[k] = (int)strtol(p, &endp, 10);
            p = endp;
        }
        g_cancun_font.rx[nr] = vals[0];
        g_cancun_font.ry[nr] = vals[1];
        g_cancun_font.rw[nr] = vals[2];
        g_cancun_font.rh[nr] = vals[3];
        nr++;
        while (*p && *p != ')') p++;
        if (*p == ')') p++;
    }

    /* Parse OffsetList safely (ignore extreme offsets like (256, 0) in retail Cancun12.txt) */
    int no = 0;
    p = cf_find_block(txt, "Define OffsetList");
    while (p && *p && *p != ';' && no < nc) {
        while (*p && *p != '(' && *p != ')') p++;
        if (*p != '(') break;
        p++;
        int ox = 0, oy = 0;
        char *endp = NULL;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',') p++;
        ox = (int)strtol(p, &endp, 10); p = endp;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',') p++;
        oy = (int)strtol(p, &endp, 10); p = endp;
        g_cancun_font.ox[no] = (ox >= -8 && ox <= 8) ? ox : 0;
        g_cancun_font.oy[no] = (oy >= -8 && oy <= 8) ? oy : 0;
        no++;
        while (*p && *p != ')') p++;
        if (*p == ')') p++;
    }
    free(txt);

    void *atlas = load_sexy_image_stem(app, "fonts\\_Cancun12");
    if (!atlas) atlas = load_sexy_image_stem(app, "fonts\\_cancun12");
    if (!atlas || nc <= 0 || nw != nc || nr != nc) {
        logf_("Cancun12 atlas load failed (atlas=%p nc=%d nw=%d nr=%d)", atlas, nc, nw, nr);
        return;
    }

    int aw = zhu_img_width(atlas);
    int ah = zhu_img_height(atlas);
    uint32_t *bits = zhu_img_get_bits(atlas);
    if (!bits || aw < 100 || ah < 8 || IsBadReadPtr(bits, (size_t)aw * (size_t)ah * 4u)) {
        logf_("Cancun12 bits invalid (%dx%d bits=%p)", aw, ah, bits);
        return;
    }

    uint8_t *cov = (uint8_t *)malloc((size_t)aw * (size_t)ah);
    if (!cov) return;
    for (int i = 0; i < aw * ah; ++i) {
        uint32_t px = bits[i];
        int a_ch = (int)((px >> 24) & 0xFFu);
        int lum  = (int)((px >> 16) & 0xFFu);
        cov[i] = (uint8_t)((a_ch < 255) ? ((a_ch * lum) / 255) : lum);
    }
    g_cancun_font.cov = cov;
    g_cancun_font.atlas_w = aw;
    g_cancun_font.atlas_h = ah;
    g_cancun_font.count = nc;
    g_cancun_font.loaded = 1;
    logf_("Loaded Cancun12 bitmap font (%d glyphs, atlas=%dx%d)", nc, aw, ah);
}

static int cf_find_glyph(char c)
{
    for (int i = 0; i < g_cancun_font.count; ++i) {
        if (g_cancun_font.ch[i] == c) return i;
    }
    if (c >= 'a' && c <= 'z') {
        char up = (char)(c - 'a' + 'A');
        for (int i = 0; i < g_cancun_font.count; ++i) {
            if (g_cancun_font.ch[i] == up) return i;
        }
    }
    return -1;
}

static int rgb_cancun_text_w(const char *txt, float scale)
{
    if (!txt) return 0;
    if (!g_cancun_font.loaded) {
        int s = (int)(scale * 2.0f + 0.5f); if (s < 1) s = 1;
        int n = (int)strlen(txt);
        return (n > 0) ? (n * 6 * s - s) : 0;
    }
    float w = 0.0f;
    for (const char *p = txt; *p; ++p) {
        if (*p == ' ') { w += (float)g_cancun_font.space_adv * scale; continue; }
        int gi = cf_find_glyph(*p);
        w += (float)((gi >= 0) ? g_cancun_font.adv[gi] : g_cancun_font.space_adv) * scale;
    }
    return (int)(w + 0.5f);
}

static void cf_blit_glyph_bilerp(uint8_t *rgb, int W, int H, int gi, float dx, float dy, float scale, uint32_t col, int alpha)
{
    int gx = g_cancun_font.rx[gi], gy = g_cancun_font.ry[gi];
    int gw = g_cancun_font.rw[gi], gh = g_cancun_font.rh[gi];
    if (gw <= 0 || gh <= 0) return;
    int dw = (int)ceilf((float)gw * scale);
    int dh = (int)ceilf((float)gh * scale);
    float inv_s = 1.0f / scale;
    int bx0 = (int)(dx + (float)g_cancun_font.ox[gi] * scale + 0.5f);
    int by0 = (int)(dy + (float)g_cancun_font.oy[gi] * scale + 0.5f);

    for (int py = 0; py < dh; ++py) {
        float sy = ((float)py + 0.5f) * inv_s - 0.5f;
        int y0 = (int)floorf(sy);
        float fy = sy - (float)y0;
        int yy0 = y0 < 0 ? 0 : (y0 >= gh ? gh - 1 : y0);
        int yy1 = (y0 + 1) < 0 ? 0 : ((y0 + 1) >= gh ? gh - 1 : (y0 + 1));
        for (int px = 0; px < dw; ++px) {
            float sx = ((float)px + 0.5f) * inv_s - 0.5f;
            int x0 = (int)floorf(sx);
            float fx = sx - (float)x0;
            int xx0 = x0 < 0 ? 0 : (x0 >= gw ? gw - 1 : x0);
            int xx1 = (x0 + 1) < 0 ? 0 : ((x0 + 1) >= gw ? gw - 1 : (x0 + 1));

            float c00 = (float)g_cancun_font.cov[(gy + yy0) * g_cancun_font.atlas_w + (gx + xx0)];
            float c10 = (float)g_cancun_font.cov[(gy + yy0) * g_cancun_font.atlas_w + (gx + xx1)];
            float c01 = (float)g_cancun_font.cov[(gy + yy1) * g_cancun_font.atlas_w + (gx + xx0)];
            float c11 = (float)g_cancun_font.cov[(gy + yy1) * g_cancun_font.atlas_w + (gx + xx1)];
            float c0 = c00 + (c10 - c00) * fx;
            float c1 = c01 + (c11 - c01) * fx;
            int cv = (int)(c0 + (c1 - c0) * fy + 0.5f);
            if (cv > 10) {
                int eff_a = (cv * alpha) / 255;
                rgb_put_px(rgb, W, H, bx0 + px, by0 + py, col, eff_a);
            }
        }
    }
}

static void rgb_draw_cancun_text(uint8_t *rgb, int W, int H, int x, int y, float scale, const char *txt, uint32_t col)
{
    if (!txt || !txt[0]) return;
    if (!g_cancun_font.loaded) {
        int s = (int)(scale * 2.0f + 0.5f); if (s < 1) s = 1;
        rgb_draw_text5x7(rgb, W, H, x, y, s, txt, col);
        return;
    }
    float cx = (float)x;
    for (const char *p = txt; *p; ++p) {
        if (*p == ' ') { cx += (float)g_cancun_font.space_adv * scale; continue; }
        int gi = cf_find_glyph(*p);
        if (gi < 0) { cx += (float)g_cancun_font.space_adv * scale; continue; }
        cf_blit_glyph_bilerp(rgb, W, H, gi, cx + 2.0f, (float)y + 2.0f, scale, 0x080A06u, 220);
        cf_blit_glyph_bilerp(rgb, W, H, gi, cx, (float)y, scale, col, 255);
        cx += (float)g_cancun_font.adv[gi] * scale;
    }
}

static void rgb_draw_cancun_text_centered(uint8_t *rgb, int W, int H, int cx, int y, float scale, const char *txt, uint32_t col)
{
    int tw = rgb_cancun_text_w(txt, scale);
    rgb_draw_cancun_text(rgb, W, H, cx - tw / 2, y, scale, txt, col);
}

static void compute_trophy_card_rects(const ZacScreenLayout *sl, int cw, int ch, RECT *out_card, RECT *out_export)
{
    RECT vp;
    project_rect(&sl->viewport, sl->space_w, sl->space_h, cw, ch, &vp);
    double sx = (double)cw / (double)(sl->space_w > 0 ? sl->space_w : 640);
    double sy = (double)ch / (double)(sl->space_h > 0 ? sl->space_h : 480);
    int vp_w = (int)(vp.right - vp.left);
    int vp_h = (int)(vp.bottom - vp.top);

    int btn_h = (int)(32.0 * sy + 0.5);
    int btn_w = (int)(226.0 * sx + 0.5);
    if (btn_h < 24) btn_h = 24;
    if (btn_w < 160) btn_w = 160;
    int btn_gap = (int)(12.0 * sy + 0.5);
    int status_reserve = (int)(22.0 * sy + 0.5);

    int avail_w = vp_w - (int)(28.0 * sx + 0.5);
    int avail_h = vp_h - btn_h - btn_gap - status_reserve - (int)(14.0 * sy + 0.5);
    int card_w = avail_w;
    int card_h = (card_w * 9) / 16;
    if (card_h > avail_h) {
        card_h = avail_h;
        card_w = (card_h * 16) / 9;
    }
    int card_x = vp.left + (vp_w - card_w) / 2;
    int card_y = vp.top + (int)(8.0 * sy + 0.5) + (avail_h - card_h) / 2;
    if (out_card) {
        out_card->left = card_x;
        out_card->top = card_y;
        out_card->right = card_x + card_w;
        out_card->bottom = card_y + card_h;
    }
    if (out_export) {
        int bx = vp.left + (vp_w - btn_w) / 2;
        int by = card_y + card_h + btn_gap;
        out_export->left = bx;
        out_export->top = by;
        out_export->right = bx + btn_w;
        out_export->bottom = by + btn_h;
    }
}

static void set_status_banner(const char *line1, const char *line2, int ok)
{
    snprintf(g_status_banner, sizeof(g_status_banner), "%s", line1 ? line1 : "");
    snprintf(g_status_sub, sizeof(g_status_sub), "%s", line2 ? line2 : "");
    g_status_banner_ok = ok ? 1 : 0;
    g_status_banner_until = GetTickCount() + 4500u;
}

static void play_unlock_sfx(void);

typedef struct {
    DWORD         lStructSize;
    HWND          hwndOwner;
    HINSTANCE     hInstance;
    LPCSTR        lpstrFilter;
    LPSTR         lpstrCustomFilter;
    DWORD         nMaxCustFilter;
    DWORD         nFilterIndex;
    LPSTR         lpstrFile;
    DWORD         nMaxFile;
    LPSTR         lpstrFileTitle;
    DWORD         nMaxFileTitle;
    LPCSTR        lpstrInitialDir;
    LPCSTR        lpstrTitle;
    DWORD         Flags;
    WORD          nFileOffset;
    WORD          nFileExtension;
    LPCSTR        lpstrDefExt;
    LPARAM        lCustData;
    void         *lpfnHook;
    LPCSTR        lpTemplateName;
} ZacOpenFileNameA;

static void export_trophy_card_jpg_dialog(HWND hwnd, void *app)
{
    char gdir[MAX_PATH] = {0}, udir[MAX_PATH] = {0}, file_buf[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    snprintf(udir, sizeof(udir), "%s\\userdata", gdir[0] ? gdir : ".");
    const char *prof = g_cur_profile[0] ? g_cur_profile : "player";
    snprintf(file_buf, sizeof(file_buf), "trophy_card_%s.jpg", prof);

    HMODULE hDlg = LoadLibraryA("comdlg32.dll");
    if (!hDlg) {
        set_status_banner("EXPORT FAILED", "COMDLG32.DLL UNAVAILABLE.", 0);
        logf_("Export JPG: LoadLibraryA(comdlg32.dll) failed");
        return;
    }
    typedef BOOL (WINAPI *GetSaveFn)(ZacOpenFileNameA *);
    GetSaveFn pGetSave = (GetSaveFn)(uintptr_t)GetProcAddress(hDlg, "GetSaveFileNameA");
    if (!pGetSave) {
        set_status_banner("EXPORT FAILED", "GETSAVEFILENAMEA UNAVAILABLE.", 0);
        logf_("Export JPG: GetProcAddress(GetSaveFileNameA) failed");
        return;
    }

    ZacOpenFileNameA ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize     = sizeof(ofn);
    ofn.hwndOwner       = hwnd;
    ofn.lpstrFilter     = "JPEG Image (*.jpg)\0*.jpg\0All Files (*.*)\0*.*\0";
    ofn.nFilterIndex    = 1u;
    ofn.lpstrFile       = file_buf;
    ofn.nMaxFile        = (DWORD)sizeof(file_buf);
    ofn.lpstrInitialDir = udir;
    ofn.lpstrTitle      = "Export ZuCompleluxe Trophy Card (JPG)";
    ofn.Flags           = 0x00000002u | 0x00000800u | 0x00000008u; /* OVERWRITEPROMPT | PATHMUSTEXIST | NOCHANGEDIR */
    ofn.lpstrDefExt     = "jpg";

    if (!pGetSave(&ofn) || !file_buf[0]) {
        set_status_banner("EXPORT CANCELLED", "NO FILE SAVED.", 0);
        logf_("Export JPG cancelled by user");
        mark_modal_dirty(app);
        return;
    }

    /* Ensure .jpg suffix */
    size_t flen = strlen(file_buf);
    int has_jpg = (flen >= 4 && _stricmp(file_buf + flen - 4, ".jpg") == 0) ||
                  (flen >= 5 && _stricmp(file_buf + flen - 5, ".jpeg") == 0);
    if (!has_jpg && flen + 5 < sizeof(file_buf)) strcat(file_buf, ".jpg");

    ensure_cancun_font_loaded(app);

    const int W = 1200, H = 675;
    uint8_t *rgb = (uint8_t *)malloc((size_t)W * (size_t)H * 3u);
    if (!rgb) {
        set_status_banner("EXPORT FAILED", "OUT OF MEMORY FOR 1200X675 JPG.", 0);
        logf_("Export JPG OOM");
        return;
    }

    int mt = calc_mastery_tier();
    const ZacCardTheme *th = &k_card_theme[(mt >= 0 && mt <= 5) ? mt : 0];
    const ZacSaveFile *sv = cur_save();
    int unl = count_unlocked(), pts = count_points();
    int ti = (sv->equipped_title >= 0 && sv->equipped_title <= 5) ? sv->equipped_title : 0;

    /* 1. Tier-themed rich gradient + soft radial aura behind statue + subtle stone texture */
    const float gcx = 205.0f, gcy = 295.0f;
    for (int y = 0; y < H; ++y) {
        float ty = (float)y / (float)(H - 1);
        uint32_t row_bg = card_lerp_rgb(th->bg_top, th->bg_bot, ty);
        int br = (int)((row_bg >> 16) & 0xFFu);
        int bg = (int)((row_bg >> 8) & 0xFFu);
        int bb = (int)(row_bg & 0xFFu);
        uint8_t *row = rgb + (size_t)y * (size_t)W * 3u;
        for (int x = 0; x < W; ++x) {
            int grain = (((x * 13 + y * 7) ^ (x * 3 - y * 11)) & 7) - 3;
            float dx = (float)x - gcx, dy = (float)y - gcy;
            float d2 = dx * dx + dy * dy;
            float aura = expf(-d2 / (260.0f * 260.0f)) * 0.42f;
            float dx2 = (float)x - 980.0f, dy2 = (float)y - 120.0f;
            float aura2 = expf(-(dx2 * dx2 + dy2 * dy2) / (300.0f * 300.0f)) * 0.18f;
            int rr = br + grain / 2 + (int)(aura * (float)((th->glow >> 16) & 0xFFu)) + (int)(aura2 * (float)((th->accent2 >> 16) & 0xFFu));
            int gg = bg + grain / 2 + (int)(aura * (float)((th->glow >> 8) & 0xFFu))  + (int)(aura2 * (float)((th->accent2 >> 8) & 0xFFu));
            int bl = bb + grain / 2 + (int)(aura * (float)(th->glow & 0xFFu))         + (int)(aura2 * (float)(th->accent2 & 0xFFu));
            row[x * 3 + 0] = (uint8_t)(rr < 0 ? 0 : (rr > 255 ? 255 : rr));
            row[x * 3 + 1] = (uint8_t)(gg < 0 ? 0 : (gg > 255 ? 255 : gg));
            row[x * 3 + 2] = (uint8_t)(bl < 0 ? 0 : (bl > 255 ? 255 : bl));
        }
    }

    /* Decorative 12-ray sunburst lines behind crest + star sparkles */
    for (int k = 0; k < 12; ++k) {
        float ang = (float)k * (6.2831853f / 12.0f);
        float ca = cosf(ang), sa = sinf(ang);
        for (float d = 46.0f; d < 215.0f; d += 1.5f) {
            float fade = 1.0f - (d - 46.0f) / 170.0f;
            int aa = (int)(fade * 75.0f);
            rgb_put_px_add(rgb, W, H, (int)(gcx + ca * d), (int)(gcy + sa * d), th->accent, aa);
            rgb_put_px_add(rgb, W, H, (int)(gcx + ca * d + 1.0f), (int)(gcy + sa * d), th->accent, aa / 2);
        }
    }
    for (int i = 0; i < 36; ++i) {
        int sx = 64 + ((i * 233 + mt * 97) % (W - 128));
        int sy = 56 + ((i * 151 + mt * 53) % (H - 112));
        int arm = (i % 4 == 0) ? 5 : 3;
        uint32_t sc = (i & 1) ? th->accent : th->accent2;
        rgb_fill_rect(rgb, W, H, sx - arm, sy, arm * 2 + 1, 1, sc, 165);
        rgb_fill_rect(rgb, W, H, sx, sy - arm, 1, arm * 2 + 1, sc, 165);
        rgb_put_px(rgb, W, H, sx, sy, 0xFFFFFFu, 225);
    }

    /* 2. Double carved Aztec borders & corner mosaic medallions */
    rgb_draw_border(rgb, W, H, 16, 16, W - 32, H - 32, 7, th->border_outer);
    rgb_draw_border(rgb, W, H, 28, 28, W - 56, H - 56, 3, th->border_inner);
    rgb_draw_border(rgb, W, H, 35, 35, W - 70, H - 70, 2, th->accent);
    const int cs = 22;
    rgb_fill_rect(rgb, W, H, 16, 16, cs, cs, th->accent, 255);
    rgb_fill_rect(rgb, W, H, W - 16 - cs, 16, cs, cs, th->accent, 255);
    rgb_fill_rect(rgb, W, H, 16, H - 16 - cs, cs, cs, th->accent, 255);
    rgb_fill_rect(rgb, W, H, W - 16 - cs, H - 16 - cs, cs, cs, th->accent, 255);

    /* 3. Left column: Clean grassless Trophy statue hero-centered + Mastery Rank label */
    {
        void *timg = (g_img_card_trophies && zhu_img_width(g_img_card_trophies) >= 6 &&
                      zhu_img_height(g_img_card_trophies) >= 1) ? g_img_card_trophies : g_img_trophies;
        if (timg) {
            int tw = zhu_img_width(timg), th_i = zhu_img_height(timg);
            uint32_t *bits = zhu_img_get_bits(timg);
            if (bits && tw >= 6 && th_i >= 1 && !IsBadReadPtr(bits, (size_t)tw * (size_t)th_i * 4u)) {
                int is_6x1 = (timg == g_img_card_trophies);
                int sw = tw / 6, sh = is_6x1 ? th_i : (th_i / 3);
                int dh = 384;
                int dw = (sh > 0) ? (dh * sw) / sh : 256;
                int dx = 205 - dw / 2;
                rgb_blit_argb_region(rgb, W, H, bits, tw, th_i, mt * sw, 0, sw, sh, dx, 100, dw, dh);
            }
        }
        rgb_fill_rect(rgb, W, H, 125, 498, 160, 2, th->accent, 215);
        rgb_draw_cancun_text_centered(rgb, W, H, 205, 514, 1.95f, k_tier_names[mt], th->accent);
    }

    /* 4. Right column: Cancun12 header, stats, title, top 8 earned achievement icons */
    float hdr_sc = 3.0f;
    while (hdr_sc > 1.6f && rgb_cancun_text_w("ZUCOMPLELUXE TROPHY CARD", hdr_sc) > 736) hdr_sc -= 0.05f;
    rgb_draw_cancun_text(rgb, W, H, 376, 68, hdr_sc, "ZUCOMPLELUXE TROPHY CARD", th->accent);
    rgb_fill_rect(rgb, W, H, 376, 120, 748, 3, th->accent, 230);
    rgb_fill_rect(rgb, W, H, 376, 126, 748, 1, th->border_inner, 200);

    char line[192];
    snprintf(line, sizeof(line), "PLAYER: %s", prof);
    rgb_draw_cancun_text(rgb, W, H, 378, 146, 2.35f, line, 0xF6F8ECu);

    snprintf(line, sizeof(line), "MASTERY RANK: %s", k_tier_names[mt]);
    rgb_draw_cancun_text(rgb, W, H, 378, 188, 1.9f, line, th->accent);

    snprintf(line, sizeof(line), "ACHIEVEMENTS: %d / %d (%d%%)",
             unl, ZAC_TOTAL_ACHIEVEMENTS, (unl * 100) / ZAC_TOTAL_ACHIEVEMENTS);
    rgb_draw_cancun_text(rgb, W, H, 378, 228, 1.8f, line, 0xA8F698u);

    snprintf(line, sizeof(line), "POINTS: %d / %d  -  TITLE: %s", pts, ZAC_MAX_POINTS, k_card_title_names[ti]);
    rgb_draw_cancun_text(rgb, W, H, 378, 264, 1.55f, line, 0x86ECFFu);

    rgb_draw_cancun_text(rgb, W, H, 378, 316, 1.5f, "FEATURED TROPHIES", th->accent);
    rgb_fill_rect(rgb, W, H, 378, 342, 742, 2, th->border_inner, 200);

    int top8[8];
    collect_top8_achievements(sv, top8);
    uint32_t *ic_bits = g_img_icons40 ? zhu_img_get_bits(g_img_icons40) : NULL;
    int ic_w = g_img_icons40 ? zhu_img_width(g_img_icons40) : 0;
    int ic_h = g_img_icons40 ? zhu_img_height(g_img_icons40) : 0;
    uint32_t *fr_bits = g_img_frames44 ? zhu_img_get_bits(g_img_frames44) : NULL;
    int fr_w = g_img_frames44 ? zhu_img_width(g_img_frames44) : 0;
    int fr_h = g_img_frames44 ? zhu_img_height(g_img_frames44) : 0;

    for (int i = 0; i < 8; ++i) {
        int ix = 378 + i * 92;
        int iy = 358;
        int sz = 78;
        rgb_fill_rect(rgb, W, H, ix, iy, sz, sz, 0x10130Eu, 220);
        int idx = top8[i];
        if (idx >= 0) {
            int slot = k_ach_defs[idx].slot;
            int sc = slot % 8, sr = slot / 8;
            if (ic_bits && ic_w >= 8 && ic_h >= 6) {
                int icw = ic_w / 8, ich = ic_h / 6;
                rgb_blit_argb_region(rgb, W, H, ic_bits, ic_w, ic_h, sc * icw, sr * ich, icw, ich, ix + 5, iy + 5, sz - 10, sz - 10);
            }
            if (fr_bits && fr_w >= 6 && fr_h >= 1) {
                int fcw = fr_w / 6;
                rgb_blit_argb_region(rgb, W, H, fr_bits, fr_w, fr_h, k_ach_defs[idx].tier * fcw, 0, fcw, fr_h, ix, iy, sz, sz);
            } else {
                rgb_draw_border(rgb, W, H, ix, iy, sz, sz, 3, k_tier_rgb[k_ach_defs[idx].tier]);
            }
        } else {
            rgb_draw_border(rgb, W, H, ix, iy, sz, sz, 2, 0x42483Cu);
        }
    }

    /* 5. Mastery Progress Bar + 5 Tier Pips */
    int bx = 378, by = 474, bw = 742, bh = 46;
    rgb_fill_rect(rgb, W, H, bx, by, bw, bh, 0x10130Eu, 245);
    rgb_draw_border(rgb, W, H, bx, by, bw, bh, 3, th->accent);
    int fw = (int)((double)(bw - 10) * unl / (double)ZAC_TOTAL_ACHIEVEMENTS);
    if (fw > 0) {
        rgb_fill_rect(rgb, W, H, bx + 5, by + 5, fw, bh - 10, th->border_outer, 255);
        rgb_fill_rect(rgb, W, H, bx + 5, by + 5, fw, (bh - 10) / 3, 0xFFF8D6u, 110);
    }
    snprintf(line, sizeof(line), "%d / %d UNLOCKED  -  %d / %d PTS  -  %s",
             unl, ZAC_TOTAL_ACHIEVEMENTS, pts, ZAC_MAX_POINTS, k_tier_names[mt]);
    rgb_draw_cancun_text_centered(rgb, W, H, bx + bw / 2, by + 13, 1.55f, line, 0xFFF6D6u);

    for (int p = 1; p <= 5; ++p) {
        int px = 398 + (p - 1) * 144;
        uint32_t pc = (mt >= p) ? k_tier_rgb[p] : 0x34382Eu;
        rgb_fill_rect(rgb, W, H, px, 540, 116, 16, pc, 255);
        rgb_draw_border(rgb, W, H, px, 540, 116, 16, 2, th->accent);
        rgb_draw_cancun_text_centered(rgb, W, H, px + 58, 566, 1.25f, k_tier_names[p], (mt >= p) ? k_tier_rgb[p] : 0x7A7E70u);
    }

    rgb_draw_cancun_text_centered(rgb, W, H, W / 2, 616, 1.25f, "ZUCOMPLELUXE ACHIEVEMENT SYSTEM  -  1200X675 JPG", 0xB8AE78u);

    int written = zac_write_jpeg_rgb(file_buf, rgb, W, H, 92);
    free(rgb);

    if (written > 0) {
        const char *bn = strrchr(file_buf, '\\');
        const char *bn2 = strrchr(file_buf, '/');
        if (bn2 && (!bn || bn2 > bn)) bn = bn2;
        bn = bn ? (bn + 1) : file_buf;
        char sub[160];
        snprintf(sub, sizeof(sub), "%s (%d BYTES)", bn, written);
        set_status_banner("TROPHY CARD EXPORTED (JPG)!", sub, 1);
        play_unlock_sfx();
        logf_("Exported Trophy Card JPG -> %s (%d bytes, cancun_font=%d)", file_buf, written, g_cancun_font.loaded);
    } else {
        set_status_banner("EXPORT FAILED", "COULD NOT WRITE JPG FILE.", 0);
        logf_("Export Trophy Card JPG failed -> %s", file_buf);
    }
    mark_modal_dirty(app);
}

/* ------------------------------ Live Gameplay Telemetry, VFX & Hardware Cursor ------------------------------ */

static const uint32_t k_ball_vfx_rgb[12] = {
    0x3898FFu, /* 0 Blue    */
    0xFFE23Au, /* 1 Yellow  */
    0xFF4238u, /* 2 Red     */
    0x3CE068u, /* 3 Green   */
    0xD058FFu, /* 4 Purple  */
    0xECEEE8u, /* 5 White   */
    0xFF9428u, /* 6 Orange  */
    0x4868E8u, /* 7 Navy    */
    0x2CE8F8u, /* 8 Cyan    */
    0x98A0B0u, /* 9 Black   */
    0xF8E4B8u, /* 10 Cream  */
    0xC88850u  /* 11 Brown  */
};

#define ZAC_BOMB_LOBES       9
#define ZAC_MAX_BOMB_SPARKS  256

/* Fixed-pool additive/normal VFX engine (zero malloc/free) */
typedef struct {
    int      active;
    uint8_t  kind; /* 0=default, 1=bomb streak, 2=molten rock shard, 3=rising cinder */
    float    x, y, vx, vy;
    float    size;
    float    phase;
    uint32_t rgb;
    DWORD    start_ms, dur_ms;
} ZacVfxSpark;

typedef struct {
    int   active;
    float x, y;
    DWORD start_ms, dur_ms;
    float lobe_ang[ZAC_BOMB_LOBES];
    float lobe_dist[ZAC_BOMB_LOBES];
    float lobe_rad[ZAC_BOMB_LOBES];
    float lobe_delay[ZAC_BOMB_LOBES];
    float shard_rot;
} ZacBombBlast;

typedef struct {
    int   active;
    float x, y;
    DWORD start_ms, dur_ms;
} ZacComboWave;

static ZacVfxSpark  g_vfx_sparks[320];
static ZacBombBlast g_bomb_blasts[16];
static ZacVfxSpark  g_bomb_sparks[ZAC_MAX_BOMB_SPARKS];
static ZacComboWave g_combo_waves[16];
static int          g_vfx_spark_cur  = 0;
static int          g_bomb_blast_cur = 0;
static int          g_bomb_spark_cur = 0;
static int          g_combo_wave_cur = 0;
static uint32_t     g_vfx_rng        = 0xA5C3917Du;
static DWORD        g_vfx_last_ms    = 0;
static DWORD        g_vfx_trail_ms   = 0;

/* 100Hz Priority-Aware Path-Start & Victory Score Trail Emitter Pools (zero malloc) */
#define ZAC_MAX_PATH_TRAILS   12
#define ZAC_MAX_TRAIL_PTS     256
#define ZAC_MAX_TRAIL_MILES   64
#define ZAC_MAX_PRI_SPARKS    320
#define ZAC_MAX_PRI_RINGS     48

typedef struct {
    float   x, y;
    uint8_t prio;
} ZacTrailPt;

typedef struct {
    int        active;
    int        kind; /* 0 = Path-Start Intro, 1 = Level-Complete Victory Score, 2 = Danger Zone Conduit */
    int        curve_idx;
    int        start_tick;
    int        total_ticks;
    int        cur_tick;
    int        num_pts;
    ZacTrailPt pts[ZAC_MAX_TRAIL_PTS];
    int        num_miles;
    int        miles_done;
    int        mile_ticks[ZAC_MAX_TRAIL_MILES];
    ZacTrailPt mile_pts[ZAC_MAX_TRAIL_MILES];
    int        skull_burst_done;
} ZacPathTrailEmitter;

typedef struct {
    int      active;
    uint8_t  kind; /* 0 = intro, 1 = victory end, 2 = danger zone */
    uint8_t  prio;
    float    x, y, vx, vy;
    float    size;
    uint32_t rgb;
    int      age_ticks;
    int      life_ticks;
} ZacPriSpark;

typedef struct {
    int      active;
    uint8_t  kind;    /* 0 = intro skull, 1 = end milestone, 2 = end skull mandala, 3 = danger skull */
    uint8_t  prio;
    float    x, y;
    float    r_start, r_end;
    uint32_t rgb;
    uint32_t rgb2;
    int      age_ticks;
    int      life_ticks;
} ZacPriRing;

static ZacPathTrailEmitter g_path_trails[ZAC_MAX_PATH_TRAILS];
static ZacPriSpark         g_pri_sparks[ZAC_MAX_PRI_SPARKS];
static ZacPriRing          g_pri_rings[ZAC_MAX_PRI_RINGS];
static int                 g_pri_spark_cur   = 0;
static int                 g_pri_ring_cur    = 0;
static DWORD               g_intro_batch_ms  = 0;
static int                 g_intro_batch_seq = 0;
static DWORD               g_end_batch_ms    = 0;
static int                 g_end_batch_seq   = 0;
static void               *g_last_trail_board = NULL;

static float vfx_rand01(void)
{
    g_vfx_rng = g_vfx_rng * 1664525u + 1013904223u;
    return (float)((g_vfx_rng >> 8) & 0xFFFFu) / 65535.0f;
}

static uint32_t vfx_lerp_rgb(uint32_t c0, uint32_t c1, float t)
{
    if (t <= 0.0f) return c0;
    if (t >= 1.0f) return c1;
    int r0 = (int)((c0 >> 16) & 0xFFu), g0 = (int)((c0 >> 8) & 0xFFu), b0 = (int)(c0 & 0xFFu);
    int r1 = (int)((c1 >> 16) & 0xFFu), g1 = (int)((c1 >> 8) & 0xFFu), b1 = (int)(c1 & 0xFFu);
    int r = r0 + (int)((float)(r1 - r0) * t + 0.5f);
    int g = g0 + (int)((float)(g1 - g0) * t + 0.5f);
    int b = b0 + (int)((float)(b1 - b0) * t + 0.5f);
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static int                 g_pri_vfx_dirty   = 0;
static void               *g_last_sync_board = NULL;
static int                 g_last_sync_bstate = -1;

static void clear_path_trail_pools(void)
{
    memset(g_path_trails, 0, sizeof(g_path_trails));
    memset(g_pri_sparks, 0, sizeof(g_pri_sparks));
    memset(g_pri_rings, 0, sizeof(g_pri_rings));
    g_intro_batch_ms = 0;
    g_intro_batch_seq = 0;
    g_end_batch_ms = 0;
    g_end_batch_seq = 0;
    g_pri_vfx_dirty = 0;
    g_last_sync_board = NULL;
    g_last_sync_bstate = -1;
}

static void clear_path_trail_kind(int trail_kind)
{
    if (!g_pri_vfx_dirty) return;
    if (trail_kind == 0) {
        for (int i = 0; i < ZAC_MAX_PATH_TRAILS; ++i) {
            if (g_path_trails[i].active && g_path_trails[i].kind == 0) memset(&g_path_trails[i], 0, sizeof(g_path_trails[i]));
        }
        for (int i = 0; i < ZAC_MAX_PRI_SPARKS; ++i) {
            if (g_pri_sparks[i].active && g_pri_sparks[i].kind == 0) memset(&g_pri_sparks[i], 0, sizeof(g_pri_sparks[i]));
        }
        for (int i = 0; i < ZAC_MAX_PRI_RINGS; ++i) {
            if (g_pri_rings[i].active && g_pri_rings[i].kind == 0) memset(&g_pri_rings[i], 0, sizeof(g_pri_rings[i]));
        }
        g_intro_batch_ms = 0;
        g_intro_batch_seq = 0;
    } else if (trail_kind == 1) {
        for (int i = 0; i < ZAC_MAX_PATH_TRAILS; ++i) {
            if (g_path_trails[i].active && g_path_trails[i].kind == 1) memset(&g_path_trails[i], 0, sizeof(g_path_trails[i]));
        }
        for (int i = 0; i < ZAC_MAX_PRI_SPARKS; ++i) {
            if (g_pri_sparks[i].active && g_pri_sparks[i].kind == 1) memset(&g_pri_sparks[i], 0, sizeof(g_pri_sparks[i]));
        }
        for (int i = 0; i < ZAC_MAX_PRI_RINGS; ++i) {
            if (g_pri_rings[i].active && (g_pri_rings[i].kind == 1 || g_pri_rings[i].kind == 2)) {
                memset(&g_pri_rings[i], 0, sizeof(g_pri_rings[i]));
            }
        }
        g_end_batch_ms = 0;
        g_end_batch_seq = 0;
    } else if (trail_kind == 2) {
        for (int i = 0; i < ZAC_MAX_PATH_TRAILS; ++i) {
            if (g_path_trails[i].active && g_path_trails[i].kind == 2) memset(&g_path_trails[i], 0, sizeof(g_path_trails[i]));
        }
        for (int i = 0; i < ZAC_MAX_PRI_SPARKS; ++i) {
            if (g_pri_sparks[i].active && g_pri_sparks[i].kind == 2) memset(&g_pri_sparks[i], 0, sizeof(g_pri_sparks[i]));
        }
        for (int i = 0; i < ZAC_MAX_PRI_RINGS; ++i) {
            if (g_pri_rings[i].active && g_pri_rings[i].kind == 3) memset(&g_pri_rings[i], 0, sizeof(g_pri_rings[i]));
        }
    }
    int any = 0;
    for (int i = 0; i < ZAC_MAX_PATH_TRAILS && !any; ++i) if (g_path_trails[i].active) any = 1;
    for (int i = 0; i < ZAC_MAX_PRI_SPARKS  && !any; ++i) if (g_pri_sparks[i].active)  any = 1;
    for (int i = 0; i < ZAC_MAX_PRI_RINGS   && !any; ++i) if (g_pri_rings[i].active)   any = 1;
    g_pri_vfx_dirty = any;
}

static void sync_path_trails_with_board_state(void)
{
    if (!g_cur_board) {
        g_last_sync_board = NULL;
        g_last_sync_bstate = -1;
        return;
    }
    uint32_t wb = zuma_abi_widget_bias();
    if (g_cur_board != g_last_sync_board) {
        if (IsBadReadPtr(g_cur_board, 0xD0u + wb)) {
            g_last_sync_board = NULL;
            return;
        }
        g_last_sync_board = g_cur_board;
        g_last_sync_bstate = -1;
    }
    int bstate = *(const int *)((const uint8_t *)g_cur_board + 0xC8u + wb);
    if (!g_pri_vfx_dirty && bstate == g_last_sync_bstate) return;
    g_last_sync_bstate = bstate;
    if (!g_pri_vfx_dirty) return;
    /* 4 = LEVEL_BEGIN (Intro), 1 = PLAYING, 2 = LOSING (Skull Defeat), 3 = WINNING (Victory Tally) */
    if (bstate != 4) clear_path_trail_kind(0);
    if (bstate != 3) clear_path_trail_kind(1);
    if (bstate != 1) clear_path_trail_kind(2);
}

static int g_last_visual3d = -1;

static int zac_is_visual3d_enabled(void)
{
    typedef int (__cdecl *ZacZeoVisual3DFn)(void);
    static ZacZeoVisual3DFn s_fn_zeo_v3d = NULL;
    static int s_zeo_checked = 0;
    if (!s_zeo_checked && g_ppApp && *g_ppApp) {
        HMODULE hZeo = GetModuleHandleA("zumaextraoption.dll");
        if (hZeo) {
            s_fn_zeo_v3d = (ZacZeoVisual3DFn)(uintptr_t)GetProcAddress(hZeo, "ZEO_IsVisual3DEnabled");
        }
        s_zeo_checked = 1;
    }
    if (s_fn_zeo_v3d) return s_fn_zeo_v3d() ? 1 : 0;
    return 1;
}

static void restore_static_animated_frogs(void)
{
    for (int skin = 4; skin <= 5; ++skin) {
        void *imgs[4] = {
            g_img_frog_body[skin],
            g_img_frog_top[skin],
            g_img_frog_tongue[skin],
            g_img_frog_blink[skin]
        };
        const ZacPrismBase *bases = (skin == 4) ? g_cosmic_base : g_prism_base;
        for (int slot = 0; slot < 4; ++slot) {
            void *img = imgs[slot];
            if (!img || !bases[slot].argb || IsBadReadPtr(img, zhu_img_min_bytes())) continue;
            int w = zhu_img_width(img);
            int h = zhu_img_height(img);
            if (w != bases[slot].w || h != bases[slot].h || w <= 0 || h <= 0) continue;
            uint32_t *bits = zhu_img_get_bits(img);
            if (!bits) continue;
            memcpy(bits, bases[slot].argb, (size_t)w * (size_t)h * sizeof(uint32_t));
            zhu_img_bits_changed(img);
        }
    }
    g_cosmic_last_ms = 0;
    g_prism_last_ms = 0;
    g_cached_gun_skin = -1;
}

static void clear_vfx_pools(int preserve_fresh_intro)
{
    memset(g_vfx_sparks, 0, sizeof(g_vfx_sparks));
    memset(g_bomb_blasts, 0, sizeof(g_bomb_blasts));
    memset(g_bomb_sparks, 0, sizeof(g_bomb_sparks));
    memset(g_combo_waves, 0, sizeof(g_combo_waves));
    if (!preserve_fresh_intro || g_intro_batch_ms == 0 || (GetTickCount() - g_intro_batch_ms) >= 5000u) {
        clear_path_trail_pools();
    } else {
        for (int i = 0; i < ZAC_MAX_PATH_TRAILS; ++i) {
            if (g_path_trails[i].active && g_path_trails[i].kind != 0) memset(&g_path_trails[i], 0, sizeof(g_path_trails[i]));
        }
        for (int i = 0; i < ZAC_MAX_PRI_SPARKS; ++i) {
            if (g_pri_sparks[i].active && g_pri_sparks[i].kind != 0) memset(&g_pri_sparks[i], 0, sizeof(g_pri_sparks[i]));
        }
        for (int i = 0; i < ZAC_MAX_PRI_RINGS; ++i) {
            if (g_pri_rings[i].active && g_pri_rings[i].kind != 0) memset(&g_pri_rings[i], 0, sizeof(g_pri_rings[i]));
        }
        g_end_batch_ms = 0;
        g_end_batch_seq = 0;
    }
    g_vfx_last_ms = 0;
    g_vfx_trail_ms = 0;
}

static int sync_visual3d_state(void)
{
    int v3d = zac_is_visual3d_enabled();
    if (g_last_visual3d == 1 && v3d == 0) {
        restore_static_animated_frogs();
        clear_vfx_pools(0);
    }
    g_last_visual3d = v3d;
    return v3d;
}

static void add_pri_spark(uint8_t kind, uint8_t prio, float x, float y, float vx, float vy,
                          float size, uint32_t rgb, int life_ticks)
{
    ZacPriSpark *sp = &g_pri_sparks[g_pri_spark_cur++ % ZAC_MAX_PRI_SPARKS];
    sp->active = 1;
    sp->kind = kind;
    sp->prio = (prio <= 20u) ? prio : 20u;
    sp->x = x; sp->y = y; sp->vx = vx; sp->vy = vy;
    sp->size = size;
    sp->rgb = rgb;
    sp->age_ticks = 0;
    sp->life_ticks = (life_ticks > 0) ? life_ticks : 30;
    g_pri_vfx_dirty = 1;
}

static void add_pri_ring(uint8_t kind, uint8_t prio, float x, float y, float r_start, float r_end,
                         uint32_t rgb, uint32_t rgb2, int life_ticks)
{
    ZacPriRing *rn = &g_pri_rings[g_pri_ring_cur++ % ZAC_MAX_PRI_RINGS];
    rn->active = 1;
    rn->kind = kind;
    rn->prio = (prio <= 20u) ? prio : 20u;
    rn->x = x; rn->y = y;
    rn->r_start = r_start;
    rn->r_end = r_end;
    rn->rgb = rgb;
    rn->rgb2 = rgb2;
    rn->age_ticks = 0;
    rn->life_ticks = (life_ticks > 0) ? life_ticks : 36;
    g_pri_vfx_dirty = 1;
}

static int sample_curve_to_emitter(void *cm, int kind, int start_wp, int end_wp,
                                   int start_delay, int total_ticks, int curve_idx)
{
    if (!cm || !g_fnCurveGetPoint || end_wp <= start_wp || total_ticks <= 0) return 0;
    int slot = -1;
    for (int i = 0; i < ZAC_MAX_PATH_TRAILS; ++i) {
        if (!g_path_trails[i].active) { slot = i; break; }
    }
    if (slot < 0) {
        if (kind == 2) {
            int best_tick = -1;
            for (int i = 0; i < ZAC_MAX_PATH_TRAILS; ++i) {
                if (g_path_trails[i].active && g_path_trails[i].kind == 2 &&
                    g_path_trails[i].cur_tick > best_tick) {
                    best_tick = g_path_trails[i].cur_tick;
                    slot = i;
                }
            }
        }
        if (slot < 0) slot = curve_idx % ZAC_MAX_PATH_TRAILS;
    }

    ZacPathTrailEmitter *em = &g_path_trails[slot];
    memset(em, 0, sizeof(*em));
    em->active = 1;
    em->kind = kind;
    em->curve_idx = curve_idx;
    em->start_tick = start_delay;
    em->total_ticks = total_ticks;
    em->cur_tick = 0;
    g_pri_vfx_dirty = 1;

    int span = end_wp - start_wp;
    int step = (kind == 1) ? 10 : 11;
    int est_n = (span / step) + 2;
    if (est_n > ZAC_MAX_TRAIL_PTS) {
        step = (span + ZAC_MAX_TRAIL_PTS - 2) / (ZAC_MAX_TRAIL_PTS - 1);
        if (step < 1) step = 1;
    }

    int n = 0;
    for (int wp = start_wp; wp < end_wp && n < ZAC_MAX_TRAIL_PTS - 1; wp += step) {
        int px = 0, py = 0;
        uint32_t pri = 0;
        g_fnCurveGetPoint(cm, wp, &px, &py, &pri);
        em->pts[n].x = (float)px;
        em->pts[n].y = (float)py;
        em->pts[n].prio = (pri <= 20u) ? (uint8_t)pri : 20u;
        n++;
    }
    {
        int px = 0, py = 0;
        uint32_t pri = 0;
        g_fnCurveGetPoint(cm, end_wp, &px, &py, &pri);
        em->pts[n].x = (float)px;
        em->pts[n].y = (float)py;
        em->pts[n].prio = (pri <= 20u) ? (uint8_t)pri : 20u;
        n++;
    }
    em->num_pts = n;

    if (kind == 1) {
        int m = 0, rel = 0;
        for (int wp = start_wp; wp <= end_wp && m < ZAC_MAX_TRAIL_MILES; wp += 60, rel += 4) {
            int px = 0, py = 0;
            uint32_t pri = 0;
            g_fnCurveGetPoint(cm, wp, &px, &py, &pri);
            em->mile_ticks[m] = rel;
            em->mile_pts[m].x = (float)px;
            em->mile_pts[m].y = (float)py;
            em->mile_pts[m].prio = (pri <= 20u) ? (uint8_t)pri : 20u;
            m++;
        }
        em->num_miles = m;
    }
    return n;
}

static void add_vfx_spark(float x, float y, float vx, float vy, float sz, uint32_t rgb, DWORD dur_ms)
{
    ZacVfxSpark *sp = &g_vfx_sparks[g_vfx_spark_cur++ % 320];
    sp->active = 1;
    sp->x = x; sp->y = y; sp->vx = vx; sp->vy = vy;
    sp->size = sz;
    sp->rgb = rgb;
    sp->start_ms = GetTickCount();
    sp->dur_ms = dur_ms ? dur_ms : 320u;
}

static void add_bomb_spark_ex(float x, float y, float vx, float vy, float sz,
                              uint32_t rgb, DWORD dur_ms, uint8_t kind, float phase)
{
    ZacVfxSpark *sp = &g_bomb_sparks[g_bomb_spark_cur++ % ZAC_MAX_BOMB_SPARKS];
    sp->active = 1;
    sp->kind = kind;
    sp->x = x; sp->y = y; sp->vx = vx; sp->vy = vy;
    sp->size = sz;
    sp->phase = phase;
    sp->rgb = rgb;
    sp->start_ms = GetTickCount();
    sp->dur_ms = dur_ms ? dur_ms : 560u;
}

static uint32_t vfx_blackbody_fire(float p)
{
    if (p < 0.22f) return vfx_lerp_rgb(0xFFFCE0u, 0xFFD848u, p / 0.22f);
    if (p < 0.55f) return vfx_lerp_rgb(0xFFD848u, 0xFF5A10u, (p - 0.22f) / 0.33f);
    return vfx_lerp_rgb(0xFF5A10u, 0xB81808u, (p - 0.55f) / 0.45f);
}

static void draw_vfx_sprite_norm(void *g, void *img, float cx, float cy, float rad, uint32_t rgb, int alpha)
{
    if (!g || !img || !g_fnDrawDstSrc || !g_fnSetColor || !g_fnSetColorize) return;
    if (rad < 1.5f || alpha <= 4) return;
    if (alpha > 255) alpha = 255;
    int iw = zhu_img_width(img);
    int ih = zhu_img_height(img);
    if (iw <= 0 || ih <= 0) return;
    int col[4] = { (int)((rgb >> 16) & 0xFFu), (int)((rgb >> 8) & 0xFFu), (int)(rgb & 0xFFu), alpha };
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
    g_fnSetColorize(g, 1);
    g_fnSetColor(g, col);
    int d = (int)(rad * 2.0f + 0.5f);
    draw_img_stretch(g, img, (int)(cx - rad + 0.5f), (int)(cy - rad + 0.5f), d, d, 0, 0, iw, ih);
    g_fnSetColorize(g, 0);
}

static void draw_vfx_sprite_add(void *g, void *img, float cx, float cy, float rad, uint32_t rgb, int alpha)
{
    if (!g || !img || !g_fnDrawDstSrc || !g_fnSetColor || !g_fnSetColorize) return;
    if (rad < 2.0f || alpha <= 4) return;
    if (alpha > 255) alpha = 255;
    int iw = zhu_img_width(img);
    int ih = zhu_img_height(img);
    if (iw <= 0 || ih <= 0) return;
    int col[4] = { (int)((rgb >> 16) & 0xFFu), (int)((rgb >> 8) & 0xFFu), (int)(rgb & 0xFFu), alpha };
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 1);
    g_fnSetColorize(g, 1);
    g_fnSetColor(g, col);
    int d = (int)(rad * 2.0f + 0.5f);
    draw_img_stretch(g, img, (int)(cx - rad + 0.5f), (int)(cy - rad + 0.5f), d, d, 0, 0, iw, ih);
    g_fnSetColorize(g, 0);
}

static void spawn_vfx_bomb(float x, float y)
{
    ZacBombBlast *bb = &g_bomb_blasts[g_bomb_blast_cur++ & 15];
    bb->active = 1;
    bb->x = x;
    bb->y = y;
    bb->start_ms = GetTickCount();
    bb->dur_ms = (g_vfx_strip_bomb.img && g_vfx_strip_bomb.num_frames > 0)
                 ? (DWORD)(g_vfx_strip_bomb.num_frames * 48)
                 : 1150u;
    bb->shard_rot = vfx_rand01() * 6.2831853f;

    if (g_vfx_strip_bomb.img && g_vfx_strip_bomb.num_frames > 0) return;

    for (int i = 0; i < ZAC_BOMB_LOBES; ++i) {
        bb->lobe_ang[i]   = (float)i * (6.2831853f / (float)ZAC_BOMB_LOBES) + (vfx_rand01() - 0.5f) * 0.42f;
        bb->lobe_dist[i]  = 20.0f + vfx_rand01() * 40.0f;
        bb->lobe_rad[i]   = 30.0f + vfx_rand01() * 24.0f;
        bb->lobe_delay[i] = 20.0f + vfx_rand01() * 88.0f;
    }

    /* 16 high-velocity comet streaks */
    for (int i = 0; i < 16; ++i) {
        float ang = (float)i * (6.2831853f / 16.0f) + (vfx_rand01() - 0.5f) * 0.28f;
        float spd = 115.0f + vfx_rand01() * 140.0f;
        add_bomb_spark_ex(x, y, cosf(ang) * spd, sinf(ang) * spd,
                          3.8f + vfx_rand01() * 2.2f, 0xFFE070u,
                          480u + (DWORD)(vfx_rand01() * 320.0f), 1u, vfx_rand01() * 6.2831853f);
    }
    /* 12 heavy volcanic magma shards (parabolic gravity) */
    for (int i = 0; i < 12; ++i) {
        float ang = (float)i * (6.2831853f / 12.0f) + (vfx_rand01() - 0.5f) * 0.35f;
        float spd = 78.0f + vfx_rand01() * 105.0f;
        add_bomb_spark_ex(x, y, cosf(ang) * spd, sinf(ang) * spd - 40.0f,
                          4.8f + vfx_rand01() * 2.6f, 0xFF7020u,
                          700u + (DWORD)(vfx_rand01() * 350.0f), 2u, vfx_rand01() * 6.2831853f);
    }
    /* 12 buoyant twinkling crater cinders rising after fireball clears */
    for (int i = 0; i < 12; ++i) {
        float ang = vfx_rand01() * 6.2831853f;
        float r0 = vfx_rand01() * 58.0f;
        add_bomb_spark_ex(x + cosf(ang) * r0, y + sinf(ang) * r0,
                          (vfx_rand01() - 0.5f) * 28.0f, -16.0f - vfx_rand01() * 28.0f,
                          3.2f + vfx_rand01() * 2.2f, (i & 1) ? 0xFFE478u : 0xFF9830u,
                          880u + (DWORD)(vfx_rand01() * 260.0f), 3u, vfx_rand01() * 6.2831853f);
    }
}

static void spawn_vfx_combo(float x, float y)
{
    ZacComboWave *cw = &g_combo_waves[g_combo_wave_cur++ & 15];
    cw->active = 1;
    cw->x = x;
    cw->y = y;
    cw->start_ms = GetTickCount();
    cw->dur_ms = (g_vfx_strip_combo.img && g_vfx_strip_combo.num_frames > 0)
                 ? (DWORD)(g_vfx_strip_combo.num_frames * 36)
                 : 648u;
    if (g_vfx_strip_combo.img && g_vfx_strip_combo.num_frames > 0) return;
    for (int i = 0; i < 10; ++i) {
        float ang = (float)i * (6.2831853f / 10.0f) + (vfx_rand01() - 0.5f) * 0.25f;
        float spd = 55.0f + vfx_rand01() * 95.0f;
        add_vfx_spark(x, y, cosf(ang) * spd, sinf(ang) * spd, 1.8f + vfx_rand01() * 1.2f,
                      (i & 1) ? 0xFFE870u : 0x64F0FFu, 260u + (DWORD)(vfx_rand01() * 160.0f));
    }
}

static void draw_ring_outline_add(void *g, float cx, float cy, float rad, float thick, uint32_t rgb, int alpha)
{
    if (rad < 2.0f || alpha <= 4) return;
    int segs = (rad > 70.0f) ? 40 : ((rad > 32.0f) ? 28 : 18);
    int th = (int)(thick + 0.5f);
    if (th < 1) th = 1;
    int half = th / 2;
    for (int i = 0; i < segs; ++i) {
        float a = (float)i * (6.2831853f / (float)segs);
        int px = (int)(cx + cosf(a) * rad + 0.5f) - half;
        int py = (int)(cy + sinf(a) * rad + 0.5f) - half;
        fill_rgba(g, px, py, th, th, rgb, alpha);
    }
}

static void draw_vfx_star4_glint(void *g, float cx, float cy, int arm, uint32_t rgb, int alpha)
{
    if (arm < 1 || alpha <= 4) return;
    int ix = (int)(cx + 0.5f), iy = (int)(cy + 0.5f);
    fill_rgba(g, ix - arm, iy, arm * 2 + 1, 1, rgb, alpha);
    fill_rgba(g, ix, iy - arm, 1, arm * 2 + 1, rgb, alpha);
    fill_rgba(g, ix - 1, iy - 1, 3, 3, 0xFFFFFFu, (alpha * 4) / 5);
}

static void draw_diamond_shard(void *g, float cx, float cy, float rad, uint32_t rgb, int alpha)
{
    int r = (int)(rad + 0.5f);
    if (r < 1 || alpha <= 4) return;
    for (int dy = -r; dy <= r; ++dy) {
        int hw = r - (dy < 0 ? -dy : dy);
        if (hw < 0) continue;
        fill_rgba(g, (int)(cx + 0.5f) - hw, (int)(cy + 0.5f) + dy, hw * 2 + 1, 1, rgb, alpha);
    }
    int cr = (r > 2) ? (r - 2) : 0;
    if (cr >= 1) {
        for (int dy = -cr; dy <= cr; ++dy) {
            int hw = cr - (dy < 0 ? -dy : dy);
            fill_rgba(g, (int)(cx + 0.5f) - hw, (int)(cy + 0.5f) + dy, hw * 2 + 1, 1, 0xFFFFFFu, (alpha * 3) / 4);
        }
    } else {
        fill_rgba(g, (int)(cx + 0.5f), (int)(cy + 0.5f), 1, 1, 0xFFFFFFu, alpha);
    }
}

static void draw_and_spawn_comet_trails(void *g, void *board, int paused)
{
    if (!g || !board || !g_fnFillRect || !g_fnSetColor) return;
    if ((cur_save()->equipped_vfx & 16u) == 0) return;
    uint32_t wb = zuma_abi_widget_bias();
    if (IsBadReadPtr(board, 0x268u + wb)) return;
    void *head = *(void *const *)((const uint8_t *)board + 0x260u + wb);
    if (!head || IsBadReadPtr(head, 12u)) return;
    DWORD now = GetTickCount();
    int spawn_dust = (!paused) && (g_vfx_trail_ms == 0 || (now - g_vfx_trail_ms) >= 18u);
    if (spawn_dust) g_vfx_trail_ms = now;

    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 1);

    static const float k_d[5] = { 16.0f, 23.0f, 31.0f, 40.0f, 50.0f };
    static const float k_r[5] = { 11.0f,  9.0f,  7.2f,  5.4f,  3.8f };
    static const int   k_a[5] = {  185,   145,   108,    72,    42  };
    size_t vel_off = zuma_abi_is_vc80() ? 0x6Cu : 0x68u;
    void *nd = *(void *const *)head;
    int guard = 0;
    while (nd && nd != head && guard++ < 32) {
        if (IsBadReadPtr(nd, 12u)) break;
        void *bul = *(void *const *)((const uint8_t *)nd + 8u);
        if (bul && !IsBadReadPtr(bul, vel_off + 12u) &&
            *(void *const *)((const uint8_t *)bul + vel_off + 8u) == NULL) {
            int cidx = *(const int *)((const uint8_t *)bul + 0x08u);
            float bx = *(const float *)((const uint8_t *)bul + 0x1Cu);
            float by = *(const float *)((const uint8_t *)bul + 0x20u);
            float vx = *(const float *)((const uint8_t *)bul + vel_off);
            float vy = *(const float *)((const uint8_t *)bul + vel_off + 4u);
            float spd = sqrtf(vx * vx + vy * vy);
            if (spd > 0.1f && bx > -40.0f && bx < 1640.0f && by > -40.0f && by < 1240.0f) {
                float tx = -vx / spd;
                float ty = -vy / spd;
                float px_n = -ty;
                float py_n =  tx;
                uint32_t col = k_ball_vfx_rgb[(cidx >= 0 && cidx < 12) ? cidx : 1];
                if (g_vfx_strip_trail.img && g_vfx_strip_trail.num_frames > 0 && g_fnDrawDstSrc && g_fnSetColorize) {
                    DWORD nfr = (DWORD)g_vfx_strip_trail.num_frames;
                    for (int k = 4; k >= 0; --k) {
                        uint32_t tc = (k == 0) ? vfx_lerp_rgb(col, 0xFFF8D8u, 0.45f) : col;
                        int fr = (int)(((now / 28u) + (DWORD)(k * 2)) % nfr);
                        draw_vfx_strip_frame(g, &g_vfx_strip_trail, fr,
                                             bx + tx * k_d[k], by + ty * k_d[k],
                                             k_r[k] * 1.15f, 1, tc, k_a[k]);
                    }
                } else if (g_img_vfx_bloom && g_fnDrawDstSrc && g_fnSetColorize) {
                    for (int k = 4; k >= 0; --k) {
                        uint32_t tc = (k == 0) ? vfx_lerp_rgb(col, 0xFFF8D8u, 0.45f) : col;
                        draw_vfx_sprite_add(g, g_img_vfx_bloom,
                                            bx + tx * k_d[k], by + ty * k_d[k],
                                            k_r[k], tc, k_a[k]);
                    }
                } else {
                    for (int k = 4; k >= 0; --k) {
                        int sz = (int)(k_r[k] * 0.55f + 0.5f);
                        if (sz < 1) sz = 1;
                        fill_rgba(g, (int)(bx + tx * k_d[k]) - sz, (int)(by + ty * k_d[k]) - sz,
                                  sz * 2 + 1, sz * 2 + 1, col, k_a[k]);
                    }
                }
                if (spawn_dust) {
                    float back_d = 18.0f + vfx_rand01() * 12.0f;
                    float lat = (vfx_rand01() - 0.5f) * 8.0f;
                    DWORD sp_dur = (g_vfx_strip_trail.img && g_vfx_strip_trail.num_frames > 0)
                                   ? (DWORD)(g_vfx_strip_trail.num_frames * 14)
                                   : (150u + (DWORD)(vfx_rand01() * 70.0f));
                    add_vfx_spark(bx + tx * back_d + px_n * lat,
                                  by + ty * back_d + py_n * lat,
                                  tx * (12.0f + vfx_rand01() * 16.0f) + px_n * (vfx_rand01() - 0.5f) * 14.0f,
                                  ty * (12.0f + vfx_rand01() * 16.0f) + py_n * (vfx_rand01() - 0.5f) * 14.0f,
                                  1.2f + vfx_rand01() * 0.8f,
                                  (vfx_rand01() > 0.4f) ? col : 0xFFF6D0u,
                                  sp_dur);
                }
            }
        }
        nd = *(void *const *)nd;
    }

    if (g_fnSetColorize) g_fnSetColorize(g, 0);
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
    int white[4] = { 255, 255, 255, 255 };
    g_fnSetColor(g, white);
}

static void update_and_draw_burst_vfx(void *g, int paused)
{
    if (!g || !g_fnFillRect || !g_fnSetColor) return;
    DWORD now = GetTickCount();
    DWORD delta_ms = (g_vfx_last_ms != 0 && now >= g_vfx_last_ms) ? (now - g_vfx_last_ms) : 0u;
    float dt = (g_vfx_last_ms != 0) ? ((float)delta_ms * 0.001f) : 0.016f;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.05f) dt = 0.05f;
    g_vfx_last_ms = now;

    if (paused && delta_ms > 0u) {
        for (int i = 0; i < 16;  ++i) if (g_bomb_blasts[i].active) g_bomb_blasts[i].start_ms += delta_ms;
        for (int i = 0; i < 16;  ++i) if (g_combo_waves[i].active) g_combo_waves[i].start_ms += delta_ms;
        for (int i = 0; i < ZAC_MAX_BOMB_SPARKS; ++i) if (g_bomb_sparks[i].active) g_bomb_sparks[i].start_ms += delta_ms;
        for (int i = 0; i < 320; ++i) if (g_vfx_sparks[i].active)  g_vfx_sparks[i].start_ms  += delta_ms;
        dt = 0.0f;
    }

    uint32_t evfx = (uint32_t)cur_save()->equipped_vfx;
    int any = 0;
    if ((evfx & 30u) != 0) {
        for (int i = 0; i < 320 && !any; ++i) if (g_vfx_sparks[i].active)  any = 1;
        for (int i = 0; i < 16  && !any; ++i) if (g_bomb_blasts[i].active) any = 1;
        for (int i = 0; i < ZAC_MAX_BOMB_SPARKS && !any; ++i) if (g_bomb_sparks[i].active) any = 1;
        for (int i = 0; i < 16  && !any; ++i) if (g_combo_waves[i].active) any = 1;
    }
    if (!any) return;

    /* Advance bomb spark physics once per frame */
    if (!paused) {
        for (int i = 0; i < ZAC_MAX_BOMB_SPARKS; ++i) {
            ZacVfxSpark *sp = &g_bomb_sparks[i];
            if (!sp->active) continue;
            DWORD el = (now >= sp->start_ms) ? (now - sp->start_ms) : 0u;
            if (el >= sp->dur_ms) { sp->active = 0; continue; }
            float drag = (sp->kind == 1u) ? 1.9f : ((sp->kind == 2u) ? 1.3f : 0.7f);
            float grav = (sp->kind == 2u) ? 175.0f : ((sp->kind == 1u) ? 45.0f : -18.0f);
            sp->x += sp->vx * dt;
            sp->y += sp->vy * dt;
            sp->vx *= (1.0f - drag * dt);
            sp->vy = sp->vy * (1.0f - drag * dt) + grav * dt;
        }
    }

    int have_bomb_tex = (g_img_vfx_shockring && g_img_vfx_mandala && g_img_vfx_bloom &&
                         g_img_vfx_star && g_img_vfx_puff && g_img_vfx_flare &&
                         g_fnDrawDstSrc && g_fnSetColorize);

    int have_bomb_strip = (g_vfx_strip_bomb.img && g_vfx_strip_bomb.num_frames > 0 && g_fnDrawDstSrc);
    /* PASS A (Normal blend): disk strip OR scorched stone crater + billowing dark smoke plumes */
    if (have_bomb_strip || have_bomb_tex) {
        if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
        for (int i = 0; i < 16; ++i) {
            ZacBombBlast *bb = &g_bomb_blasts[i];
            if (!bb->active) continue;
            DWORD el = (now >= bb->start_ms) ? (now - bb->start_ms) : 0u;
            if (el >= bb->dur_ms) { bb->active = 0; continue; }

            if (have_bomb_strip) {
                int f = (int)((el * (DWORD)g_vfx_strip_bomb.num_frames) / bb->dur_ms);
                draw_vfx_strip_frame(g, &g_vfx_strip_bomb, f, bb->x, bb->y, 128.0f, 0, 0xFFFFFFu, 255);
                continue;
            }

            if (el < 1120u) {
                float p = (float)el / 1120.0f;
                float fade_in = (el < 60u) ? ((float)el / 60.0f) : 1.0f;
                float fo = (p > 0.25f) ? (1.0f - (p - 0.25f) / 0.75f) : 1.0f;
                float cr_r = 58.0f + 18.0f * (1.0f - (1.0f - p) * (1.0f - p));
                draw_vfx_sprite_norm(g, g_img_vfx_bloom, bb->x, bb->y, cr_r, 0x140A06u,
                                     (int)(195.0f * fade_in * powf(fo, 1.4f)));
            }
            for (int l = 0; l < ZAC_BOMB_LOBES; ++l) {
                float delay = bb->lobe_delay[l];
                if ((float)el < delay) continue;
                float p = ((float)el - delay) / 980.0f;
                if (p >= 1.0f) continue;
                float e = 1.0f - powf(1.0f - p, 2.6f);
                float sx = bb->x + cosf(bb->lobe_ang[l]) * (bb->lobe_dist[l] * 1.18f * e);
                float sy = bb->y + sinf(bb->lobe_ang[l]) * (bb->lobe_dist[l] * 1.12f * e) - 14.0f * p;
                float sr = bb->lobe_rad[l] * (0.72f + 0.58f * e);
                uint32_t scol = vfx_lerp_rgb(0x362218u, 0x191515u, p);
                float fade_in = (p < 0.14f) ? (p / 0.14f) : 1.0f;
                float fade = fade_in * powf(1.0f - p, 1.15f);
                draw_vfx_sprite_norm(g, g_img_vfx_puff, sx, sy, sr, scol, (int)(190.0f * fade));
            }
        }
        for (int i = 0; i < ZAC_MAX_BOMB_SPARKS; ++i) {
            ZacVfxSpark *sp = &g_bomb_sparks[i];
            if (!sp->active || sp->kind != 2u) continue;
            DWORD el = (now >= sp->start_ms) ? (now - sp->start_ms) : 0u;
            if (el >= sp->dur_ms) { sp->active = 0; continue; }
            float p = (float)el / (float)sp->dur_ms;
            float sz = sp->size * (1.0f - 0.35f * p);
            draw_vfx_sprite_norm(g, g_img_vfx_puff, sp->x, sp->y, sz * 1.5f, 0x241612u, (int)((1.0f - p) * 240.0f));
        }
        if (g_fnSetColorize) g_fnSetColorize(g, 0);
    }

    /* PASS B (Additive): concussion flash, jagged flare, turbulent blackbody fireballs, shockwaves, embers */
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 1);

    /* 6-Layer Mayan Solar-Volcanic Bomb blasts (skipped when disk strip handled PASS A) */
    if (!have_bomb_strip) for (int i = 0; i < 16; ++i) {
        ZacBombBlast *bb = &g_bomb_blasts[i];
        if (!bb->active) continue;
        DWORD el = (now >= bb->start_ms) ? (now - bb->start_ms) : 0u;
        if (el >= bb->dur_ms) { bb->active = 0; continue; }

        if (have_bomb_tex) {
            if (el < 175u) {
                float p = (float)el / 175.0f;
                float e = 1.0f - (1.0f - p) * (1.0f - p);
                draw_vfx_sprite_add(g, g_img_vfx_bloom, bb->x, bb->y,
                                    34.0f + 62.0f * e, 0xFFFCE8u, (int)((1.0f - p) * 255.0f));
                draw_vfx_sprite_add(g, g_img_vfx_star, bb->x, bb->y,
                                    48.0f + 88.0f * e, 0xFFF4B8u, (int)((1.0f - p) * 240.0f));
            }
            if (el < 310u) {
                float p = (float)el / 310.0f;
                float e = 1.0f - powf(1.0f - p, 3.0f);
                draw_vfx_sprite_add(g, g_img_vfx_flare, bb->x, bb->y,
                                    38.0f + 74.0f * e, vfx_lerp_rgb(0xFFF4A8u, 0xFF6810u, p),
                                    (int)((1.0f - p) * 245.0f));
            }
            for (int l = 0; l < ZAC_BOMB_LOBES; ++l) {
                float d0 = bb->lobe_delay[l] * 0.45f;
                if ((float)el < d0) continue;
                float p = ((float)el - d0) / 640.0f;
                if (p < 0.0f || p >= 1.0f) continue;
                float e = 1.0f - powf(1.0f - p, 3.0f);
                float fx = bb->x + cosf(bb->lobe_ang[l]) * (bb->lobe_dist[l] * e);
                float fy = bb->y + sinf(bb->lobe_ang[l]) * (bb->lobe_dist[l] * e) - 4.0f * p;
                float tail_sh = (p > 0.65f) ? (0.16f * (p - 0.65f) / 0.35f) : 0.0f;
                float fr = bb->lobe_rad[l] * (0.58f + 0.56f * e) * (1.0f - tail_sh);
                float fade_in = (p < 0.08f) ? (p / 0.08f) : 1.0f;
                float fade = fade_in * powf(1.0f - p, 1.05f);
                draw_vfx_sprite_add(g, g_img_vfx_puff, fx, fy, fr,
                                    vfx_blackbody_fire(p), (int)(235.0f * fade));
            }
            if (el < 400u) {
                float p = (float)el / 400.0f;
                float e = 1.0f - powf(1.0f - p, 2.4f);
                draw_vfx_sprite_add(g, g_img_vfx_bloom, bb->x, bb->y,
                                    28.0f + 60.0f * e, vfx_blackbody_fire(p * 0.72f),
                                    (int)((1.0f - p) * 210.0f));
            }
            if (el >= 25u && el < 465u) {
                float p = (float)(el - 25u) / 440.0f;
                float e = 1.0f - powf(1.0f - p, 2.2f);
                draw_vfx_sprite_add(g, g_img_vfx_mandala, bb->x, bb->y,
                                    26.0f + 88.0f * e, vfx_lerp_rgb(0xFFD448u, 0xFF5C14u, p),
                                    (int)((1.0f - p) * 185.0f));
            }
            if (el >= 35u && el < 545u) {
                float p = (float)(el - 35u) / 510.0f;
                float e = 1.0f - powf(1.0f - p, 2.2f);
                draw_vfx_sprite_add(g, g_img_vfx_shockring, bb->x, bb->y,
                                    24.0f + 104.0f * e, vfx_lerp_rgb(0xFFE484u, 0xFF7824u, p),
                                    (int)((1.0f - p) * 225.0f));
            }
            if (el >= 110u && el < 620u) {
                float p = (float)(el - 110u) / 510.0f;
                float e = 1.0f - (1.0f - p) * (1.0f - p);
                draw_vfx_sprite_add(g, g_img_vfx_shockring, bb->x, bb->y,
                                    28.0f + 106.0f * e, vfx_lerp_rgb(0xFF9830u, 0xD82C10u, p),
                                    (int)((1.0f - p) * 165.0f));
            }
        } else {
            float p = (float)el / (float)bb->dur_ms;
            float ease = 1.0f - (1.0f - p) * (1.0f - p);
            int al = (int)((1.0f - p) * 220.0f);
            draw_ring_outline_add(g, bb->x, bb->y, 16.0f + 102.0f * ease, 3.0f, 0xFFE484u, al);
            draw_ring_outline_add(g, bb->x, bb->y, 12.0f + 82.0f * ease, 2.5f, 0xFF6810u, al);
            draw_ring_outline_add(g, bb->x, bb->y, 20.0f + 112.0f * ease, 2.5f, vfx_lerp_rgb(0xFF9830u, 0xD82C10u, p), al);
        }
    }

    /* Smooth radial Combo / Gap shockwaves (disk strip or procedural) */
    for (int i = 0; i < 16; ++i) {
        ZacComboWave *cw = &g_combo_waves[i];
        if (!cw->active) continue;
        DWORD el = (now >= cw->start_ms) ? (now - cw->start_ms) : 0u;
        if (el >= cw->dur_ms) { cw->active = 0; continue; }

        if (g_vfx_strip_combo.img && g_vfx_strip_combo.num_frames > 0 && g_fnDrawDstSrc) {
            int f = (int)((el * (DWORD)g_vfx_strip_combo.num_frames) / cw->dur_ms);
            draw_vfx_strip_frame(g, &g_vfx_strip_combo, f, cw->x, cw->y, 86.0f, 1, 0xFFFFFFu, 255);
            continue;
        }

        int have_tex = (g_img_vfx_shockring && g_img_vfx_bloom && g_fnDrawDstSrc && g_fnSetColorize);
        if (have_tex) {
            if (el < 220u) {
                float p = (float)el / 220.0f;
                float ease = 1.0f - (1.0f - p) * (1.0f - p);
                draw_vfx_sprite_add(g, g_img_vfx_bloom, cw->x, cw->y,
                                    10.0f + (34.0f - 10.0f) * ease, 0xFFE890u, (int)((1.0f - p) * 165.0f));
            }
            if (el < 380u) {
                float p = (float)el / 380.0f;
                float ease = 1.0f - (1.0f - p) * (1.0f - p);
                draw_vfx_sprite_add(g, g_img_vfx_shockring, cw->x, cw->y,
                                    14.0f + (64.0f - 14.0f) * ease, 0xFFE458u, (int)((1.0f - p) * 215.0f));
            }
            if (el >= 60u) {
                float p = (float)(el - 60u) / (float)(cw->dur_ms - 60u);
                if (p > 1.0f) p = 1.0f;
                float ease = 1.0f - (1.0f - p) * (1.0f - p);
                draw_vfx_sprite_add(g, g_img_vfx_shockring, cw->x, cw->y,
                                    18.0f + (82.0f - 18.0f) * ease, 0x38ECFFu, (int)((1.0f - p) * 195.0f));
            }
        } else {
            float p = (float)el / (float)cw->dur_ms;
            float ease = 1.0f - (1.0f - p) * (1.0f - p);
            draw_ring_outline_add(g, cw->x, cw->y, 14.0f + 50.0f * ease, 2.5f, 0xFFE458u, (int)((1.0f - p) * 210.0f));
            draw_ring_outline_add(g, cw->x, cw->y, 18.0f + 64.0f * ease, 2.0f, 0x38ECFFu, (int)((1.0f - p) * 185.0f));
        }

        /* 6 orbiting 4-point star glints */
        {
            float p = (float)el / (float)cw->dur_ms;
            float ease = 1.0f - (1.0f - p) * (1.0f - p);
            float orbit_r = 16.0f + 58.0f * ease;
            float rot = p * 1.1f;
            int sa = (int)((1.0f - p) * 235.0f);
            for (int k = 0; k < 6; ++k) {
                float ang = rot + (float)k * (6.2831853f / 6.0f);
                draw_vfx_star4_glint(g, cw->x + cosf(ang) * orbit_r, cw->y + sinf(ang) * orbit_r,
                                 (k & 1) ? 4 : 5, (k & 1) ? 0x38ECFFu : 0xFFE868u, sa);
            }
        }
    }

    /* Bomb ballistic debris (additive): comet streaks, molten shard rims, buoyant twinkling cinders */
    for (int i = 0; i < ZAC_MAX_BOMB_SPARKS; ++i) {
        ZacVfxSpark *sp = &g_bomb_sparks[i];
        if (!sp->active) continue;
        DWORD el = (now >= sp->start_ms) ? (now - sp->start_ms) : 0u;
        if (el >= sp->dur_ms) { sp->active = 0; continue; }
        float p = (float)el / (float)sp->dur_ms;

        if (have_bomb_tex) {
            if (sp->kind == 1u) {
                int al = (int)((1.0f - p) * 250.0f);
                for (int tr = 4; tr >= 1; --tr) {
                    float tx = sp->x - sp->vx * (0.011f * (float)tr);
                    float ty = sp->y - sp->vy * (0.011f * (float)tr);
                    float tr_r = sp->size * (1.15f - 0.16f * (float)tr);
                    if (tr_r < 1.4f) tr_r = 1.4f;
                    float tp = p + (float)tr * 0.14f;
                    if (tp > 1.0f) tp = 1.0f;
                    draw_vfx_sprite_add(g, g_img_vfx_bloom, tx, ty, tr_r * 1.4f,
                                        vfx_lerp_rgb(0xFFE070u, 0xFF5410u, tp), al / (tr + 1));
                }
                float tip_r = sp->size * 2.1f * (1.0f - 0.4f * p);
                if (tip_r < 3.5f) tip_r = 3.5f;
                draw_vfx_sprite_add(g, g_img_vfx_star, sp->x, sp->y, tip_r, 0xFFFCE0u, al);
            } else if (sp->kind == 2u) {
                int al = (int)((1.0f - p) * 235.0f);
                draw_vfx_sprite_add(g, g_img_vfx_bloom, sp->x, sp->y, sp->size * 2.0f,
                                    vfx_lerp_rgb(0xFFB838u, 0xD02408u, p), al);
            } else {
                float tw = 0.55f + 0.45f * sinf(p * 18.0f + sp->phase);
                int al = (int)(sinf(3.1415926f * p) * 240.0f * tw);
                float sr = sp->size * 1.9f * (0.7f + 0.3f * tw);
                if (sr < 3.0f) sr = 3.0f;
                draw_vfx_sprite_add(g, g_img_vfx_star, sp->x, sp->y, sr, sp->rgb, al);
            }
        } else {
            int alpha = (int)((1.0f - p) * 245.0f);
            int sz = (int)(sp->size * (1.0f - 0.45f * p) + 0.5f);
            if (sz < 1) sz = 1;
            fill_rgba(g, (int)sp->x - sz, (int)sp->y - sz, sz * 2 + 1, sz * 2 + 1, sp->rgb, (alpha * 3) / 4);
            fill_rgba(g, (int)sp->x - sz / 2, (int)sp->y - sz / 2, sz + 1, sz + 1, 0xFFFFFFu, alpha);
        }
    }

    for (int i = 0; i < 320; ++i) {
        ZacVfxSpark *sp = &g_vfx_sparks[i];
        if (!sp->active) continue;
        DWORD el = (now >= sp->start_ms) ? (now - sp->start_ms) : 0u;
        if (el >= sp->dur_ms) { sp->active = 0; continue; }
        sp->x += sp->vx * dt;
        sp->y += sp->vy * dt;
        sp->vx *= (1.0f - 2.2f * dt);
        sp->vy *= (1.0f - 2.2f * dt);
        float p = (float)el / (float)sp->dur_ms;
        int alpha = (int)((1.0f - p) * 245.0f);
        int sz = (int)(sp->size * (1.0f - 0.45f * p) + 0.5f);
        if (sz < 1) sz = 1;
        fill_rgba(g, (int)sp->x - sz, (int)sp->y - sz, sz * 2 + 1, sz * 2 + 1, sp->rgb, alpha / 2);
        fill_rgba(g, (int)sp->x - sz / 2, (int)sp->y - sz / 2, sz + 1, sz + 1, 0xFFFCE8u, alpha);
    }

    if (g_fnSetColorize) g_fnSetColorize(g, 0);
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
    int white[4] = { 255, 255, 255, 255 };
    g_fnSetColor(g, white);
}

static void update_and_draw_vfx(void *g, void *board)
{
    if (!zac_is_visual3d_enabled()) return;
    draw_and_spawn_comet_trails(g, board, 0);
    update_and_draw_burst_vfx(g, 0);
}

static void __cdecl zac_on_sparkle_update(void)
{
    if (!zac_is_visual3d_enabled()) return;
    sync_path_trails_with_board_state();
    static const uint32_t k_star_pal[4]   = { 0xFFE478u, 0xFFFCE8u, 0x68FFE0u, 0xFFAE42u };
    static const uint32_t k_danger_pal[4] = { 0xFF5A28u, 0xFFE468u, 0xFF3418u, 0xFFF4B8u };
    const float dt = 0.01f;

    /* 100Hz advance for Path-Start & Victory Score trail emitters (auto-freezes on pause!) */
    for (int i = 0; i < ZAC_MAX_PATH_TRAILS; ++i) {
        ZacPathTrailEmitter *em = &g_path_trails[i];
        if (!em->active) continue;
        em->cur_tick++;
        int rel = em->cur_tick - em->start_tick;
        if (rel < 0) continue;

        if (em->num_pts < 2) { em->active = 0; continue; }
        float prog = (em->total_ticks > 0) ? ((float)rel / (float)em->total_ticks) : 1.0f;
        if (prog > 1.0f) prog = 1.0f;

        /* Sub-pixel interpolated head position & priority along curve */
        float fidx = prog * (float)(em->num_pts - 1);
        int i0 = (int)fidx;
        if (i0 < 0) i0 = 0;
        if (i0 >= em->num_pts - 1) i0 = em->num_pts - 2;
        float ft = fidx - (float)i0;
        if (ft < 0.0f) ft = 0.0f;
        else if (ft > 1.0f) ft = 1.0f;
        const ZacTrailPt *p0 = &em->pts[i0];
        const ZacTrailPt *p1 = &em->pts[i0 + 1];
        float hx = p0->x + (p1->x - p0->x) * ft;
        float hy = p0->y + (p1->y - p0->y) * ft;
        uint8_t hprio = (ft < 0.5f) ? p0->prio : p1->prio;

        if (em->kind == 0) {
            if (rel <= em->total_ticks && (rel & 1) == 0) {
                for (int s = 0; s < 2; ++s) {
                    float ang = vfx_rand01() * 6.2831853f;
                    float spd = 4.0f + vfx_rand01() * 10.0f;
                    float sx = hx + (vfx_rand01() - 0.5f) * 9.0f;
                    float sy = hy + (vfx_rand01() - 0.5f) * 9.0f;
                    float sz = 4.5f + vfx_rand01() * 6.0f;
                    uint32_t sc = k_star_pal[(int)(vfx_rand01() * 4.0f) & 3];
                    int life = 28 + (int)(vfx_rand01() * 16.0f);
                    add_pri_spark(0, hprio, sx, sy, cosf(ang) * spd, sinf(ang) * spd, sz, sc, life);
                }
            }
            if (rel >= em->total_ticks && !em->skull_burst_done) {
                em->skull_burst_done = 1;
                const ZacTrailPt *sp_pt = &em->pts[em->num_pts - 1];
                int life0 = (g_vfx_strip_path_start.img && g_vfx_strip_path_start.num_frames > 0)
                            ? (g_vfx_strip_path_start.num_frames * 2 + 4) : 34;
                add_pri_ring(0, sp_pt->prio, sp_pt->x, sp_pt->y, 6.0f, 38.0f, 0xFFF2A0u, 0x68FFE0u, life0);
                for (int k = 0; k < 16; ++k) {
                    float ang = (float)k * (6.2831853f / 16.0f) + (vfx_rand01() - 0.5f) * 0.22f;
                    float spd = 28.0f + vfx_rand01() * 48.0f;
                    float sz = 5.5f + vfx_rand01() * 5.0f;
                    add_pri_spark(0, sp_pt->prio, sp_pt->x, sp_pt->y, cosf(ang) * spd, sinf(ang) * spd,
                                  sz, k_star_pal[k & 3], 28 + (int)(vfx_rand01() * 16.0f));
                }
            }
            {
                int tail0 = (g_vfx_strip_path_start.img && g_vfx_strip_path_start.num_frames > 0)
                            ? (g_vfx_strip_path_start.num_frames * 2 + 6) : 36;
                if (rel > em->total_ticks + tail0) em->active = 0;
            }
        } else if (em->kind == 2) {
            if (rel <= em->total_ticks && (rel & 1) == 0) {
                for (int s = 0; s < 2; ++s) {
                    float ang = vfx_rand01() * 6.2831853f;
                    float spd = 4.0f + vfx_rand01() * 10.0f;
                    float sx = hx + (vfx_rand01() - 0.5f) * 9.0f;
                    float sy = hy + (vfx_rand01() - 0.5f) * 9.0f;
                    float sz = 4.5f + vfx_rand01() * 5.8f;
                    uint32_t sc = k_danger_pal[(int)(vfx_rand01() * 4.0f) & 3];
                    int life = 22 + (int)(vfx_rand01() * 12.0f);
                    add_pri_spark(2, hprio, sx, sy, cosf(ang) * spd, sinf(ang) * spd, sz, sc, life);
                }
            }
            if (rel >= em->total_ticks && !em->skull_burst_done) {
                em->skull_burst_done = 1;
                const ZacTrailPt *sp_pt = &em->pts[em->num_pts - 1];
                int life2 = (g_vfx_strip_path_start.img && g_vfx_strip_path_start.num_frames > 0)
                            ? (g_vfx_strip_path_start.num_frames * 2 + 4) : 28;
                add_pri_ring(3, sp_pt->prio, sp_pt->x, sp_pt->y, 6.0f, 34.0f, 0xFF5C28u, 0xFFE868u, life2);
                for (int k = 0; k < 12; ++k) {
                    float ang = (float)k * (6.2831853f / 12.0f) + (vfx_rand01() - 0.5f) * 0.24f;
                    float spd = 24.0f + vfx_rand01() * 44.0f;
                    float sz = 5.0f + vfx_rand01() * 4.5f;
                    add_pri_spark(2, sp_pt->prio, sp_pt->x, sp_pt->y, cosf(ang) * spd, sinf(ang) * spd,
                                  sz, k_danger_pal[k & 3], 22 + (int)(vfx_rand01() * 12.0f));
                }
            }
            {
                int tail2 = (g_vfx_strip_path_start.img && g_vfx_strip_path_start.num_frames > 0)
                            ? (g_vfx_strip_path_start.num_frames * 2 + 6) : 28;
                if (rel > em->total_ticks + tail2) em->active = 0;
            }
        } else {
            /* Victory Score Conduit: +100 milestone rings every 4 ticks + grand skull mandala */
            while (em->miles_done < em->num_miles && rel >= em->mile_ticks[em->miles_done]) {
                const ZacTrailPt *mp = &em->mile_pts[em->miles_done];
                add_pri_ring(1, mp->prio, mp->x, mp->y, 5.0f, 24.0f, 0xFFE868u, 0x44F4B8u, 22);
                for (int k = 0; k < 6; ++k) {
                    float ang = (float)k * (6.2831853f / 6.0f) + (vfx_rand01() - 0.5f) * 0.35f;
                    float spd = 18.0f + vfx_rand01() * 34.0f;
                    add_pri_spark(1, mp->prio, mp->x, mp->y, cosf(ang) * spd, sinf(ang) * spd - 10.0f,
                                  5.0f + vfx_rand01() * 4.5f, k_star_pal[k & 3], 28 + (int)(vfx_rand01() * 14.0f));
                }
                em->miles_done++;
            }
            if (rel <= em->total_ticks && (rel & 1) == 0) {
                for (int s = 0; s < 2; ++s) {
                    float ang = vfx_rand01() * 6.2831853f;
                    float spd = 4.0f + vfx_rand01() * 10.0f;
                    add_pri_spark(1, hprio, hx + (vfx_rand01() - 0.5f) * 9.0f,
                                  hy + (vfx_rand01() - 0.5f) * 9.0f,
                                  cosf(ang) * spd, sinf(ang) * spd - 5.0f,
                                  4.5f + vfx_rand01() * 5.8f,
                                  k_star_pal[(int)(vfx_rand01() * 4.0f) & 3], 28 + (int)(vfx_rand01() * 16.0f));
                }
            }
            if (rel >= em->total_ticks && !em->skull_burst_done) {
                em->skull_burst_done = 1;
                const ZacTrailPt *sp_pt = &em->pts[em->num_pts - 1];
                int life_end = (g_vfx_strip_end_trail.img && g_vfx_strip_end_trail.num_frames > 0)
                               ? (g_vfx_strip_end_trail.num_frames * 4) : 72;
                add_pri_ring(2, sp_pt->prio, sp_pt->x, sp_pt->y, 10.0f, 56.0f, 0xFFE868u, 0x3CF4FFu, life_end);
                for (int k = 0; k < 18; ++k) {
                    float ang = (float)k * (6.2831853f / 18.0f) + (vfx_rand01() - 0.5f) * 0.16f;
                    float spd = 34.0f + vfx_rand01() * 64.0f;
                    add_pri_spark(1, sp_pt->prio, sp_pt->x, sp_pt->y, cosf(ang) * spd, sinf(ang) * spd,
                                  6.0f + vfx_rand01() * 5.2f, k_star_pal[k & 3], 34 + (int)(vfx_rand01() * 20.0f));
                }
            }
            {
                int tail_end = (g_vfx_strip_end_trail.img && g_vfx_strip_end_trail.num_frames > 0)
                               ? (g_vfx_strip_end_trail.num_frames * 4) : 72;
                if (rel > em->total_ticks + tail_end) em->active = 0;
            }
        }
    }

    for (int i = 0; i < ZAC_MAX_PRI_SPARKS; ++i) {
        ZacPriSpark *sp = &g_pri_sparks[i];
        if (!sp->active) continue;
        sp->age_ticks++;
        if (sp->age_ticks >= sp->life_ticks) { sp->active = 0; continue; }
        sp->x += sp->vx * dt;
        sp->y += sp->vy * dt;
        sp->vx *= 0.978f;
        sp->vy *= 0.978f;
    }

    for (int i = 0; i < ZAC_MAX_PRI_RINGS; ++i) {
        ZacPriRing *rn = &g_pri_rings[i];
        if (!rn->active) continue;
        rn->age_ticks++;
        if (rn->age_ticks >= rn->life_ticks) rn->active = 0;
    }
}

static void __cdecl zac_on_sparkle_draw(void *g, int prio)
{
    if (!zac_is_visual3d_enabled()) return;
    sync_path_trails_with_board_state();
    if (!g || prio < 0 || prio > 20 || !g_fnFillRect || !g_fnSetColor) return;
    int any = 0;
    for (int i = 0; i < ZAC_MAX_PATH_TRAILS && !any; ++i) if (g_path_trails[i].active) any = 1;
    for (int i = 0; i < ZAC_MAX_PRI_SPARKS  && !any; ++i) if (g_pri_sparks[i].active)  any = 1;
    for (int i = 0; i < ZAC_MAX_PRI_RINGS   && !any; ++i) if (g_pri_rings[i].active)   any = 1;
    if (!any) return;

    if (!g_vfx_tex_built && g_ppApp && *g_ppApp) {
        bake_vfx_procedural_textures(*g_ppApp);
    }

    static const uint32_t k_intro_c1[6] = { 0xFFD858u, 0x38E8C8u, 0xD878FFu, 0xFFA038u, 0x58B8FFu, 0x60FF98u };
    static const uint32_t k_intro_c2[6] = { 0x38F4D8u, 0x64B8FFu, 0xFF70C8u, 0xFFE868u, 0x98FFFFu, 0xFFE878u };
    int have_tex = (g_img_vfx_bloom && g_fnDrawDstSrc && g_fnSetColorize);
    int have_star = (g_img_vfx_star && g_fnDrawDstSrc && g_fnSetColorize);
    int have_ring = (g_img_vfx_shockring && g_fnDrawDstSrc && g_fnSetColorize);
    int have_mand = (g_img_vfx_mandala && g_fnDrawDstSrc && g_fnSetColorize);

    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 1);

    /* 1. Draw silky 0.25-segment sub-stepped golden-jade light filament + leading celestial starburst */
    for (int i = 0; i < ZAC_MAX_PATH_TRAILS; ++i) {
        const ZacPathTrailEmitter *em = &g_path_trails[i];
        if (!em->active || em->num_pts < 2) continue;
        int rel = em->cur_tick - em->start_tick;
        if (rel < 0) continue;

        /* State 2 only draws prio 0 (under Frog/overlays) and prio 4 (above Frog/overlays) */
        if (em->kind == 1 && prio != 0 && prio != 4) continue;

        float prog = (em->total_ticks > 0) ? ((float)rel / (float)em->total_ticks) : 1.0f;
        if (prog > 1.0f) prog = 1.0f;
        float h_fidx = prog * (float)(em->num_pts - 1);
        int post_fade_ticks = (em->kind == 0) ? 36 : ((em->kind == 2) ? 28 : 48);
        float head_fade = (rel > em->total_ticks) ? (1.0f - (float)(rel - em->total_ticks) / (float)post_fade_ticks) : 1.0f;
        if (head_fade <= 0.02f) continue;

        uint32_t c1 = (em->kind == 0) ? k_intro_c1[em->curve_idx % 6] : ((em->kind == 2) ? 0xFF5C28u : 0xFFE868u);
        uint32_t c2 = (em->kind == 0) ? k_intro_c2[em->curve_idx % 6] : ((em->kind == 2) ? 0xFFE468u : 0x3EF8B8u);

        /* 32 sub-steps x 0.50 segments = 16.0 segments smooth continuous ribbon */
        for (int s = 32; s >= 0; --s) {
            float sf = h_fidx - (float)s * 0.50f;
            if (sf < 0.0f) continue;
            int i0 = (int)sf;
            if (i0 >= em->num_pts - 1) i0 = em->num_pts - 2;
            float ft = sf - (float)i0;
            if (ft < 0.0f) ft = 0.0f;
            else if (ft > 1.0f) ft = 1.0f;
            const ZacTrailPt *p0 = &em->pts[i0];
            const ZacTrailPt *p1 = &em->pts[i0 + 1];
            uint8_t pt_prio = (ft < 0.5f) ? p0->prio : p1->prio;
            if (em->kind == 0 || em->kind == 2) {
                int dp = (pt_prio >= 10u) ? 9 : (int)pt_prio;
                if (dp != prio) continue;
            } else {
                if (prio == 0 && pt_prio >= 10u) continue;
                if (prio == 4 && pt_prio < 10u) continue;
            }

            float px = p0->x + (p1->x - p0->x) * ft;
            float py = p0->y + (p1->y - p0->y) * ft;
            float f = (float)s / 32.0f;
            float inv = 1.0f - f;
            float outer_r = 2.6f + 7.6f * powf(inv, 1.5f);
            float core_r  = 1.6f + 3.6f * inv * inv;
            int outer_a = (int)((16.0f + 135.0f * inv * inv) * head_fade);
            int core_a  = (int)((24.0f + 195.0f * inv * inv) * head_fade);
            uint32_t col = vfx_lerp_rgb(c1, c2, f);

            if (have_tex) {
                draw_vfx_sprite_add(g, g_img_vfx_bloom, px, py, outer_r, col, outer_a);
                draw_vfx_sprite_add(g, g_img_vfx_bloom, px, py, core_r, 0xFFFCE8u, core_a);
            } else {
                int sz = (int)(core_r * 0.6f + 0.5f);
                if (sz < 1) sz = 1;
                fill_rgba(g, (int)px - sz, (int)py - sz, sz * 2 + 1, sz * 2 + 1, col, outer_a);
            }

            if (s == 0 && rel <= em->total_ticks) {
                uint32_t hcol = (em->kind == 2) ? 0xFFF4D0u : 0xFFFCE8u;
                float hrad = (em->kind == 0) ? 13.5f : ((em->kind == 2) ? 13.0f : 15.0f);
                if (g_vfx_strip_path_start.img && g_vfx_strip_path_start.num_frames > 0 && g_fnDrawDstSrc) {
                    int fr = (int)(((DWORD)rel * 10u / 35u) % (DWORD)g_vfx_strip_path_start.num_frames);
                    draw_vfx_strip_frame(g, &g_vfx_strip_path_start, fr, px, py,
                                         hrad * 1.25f, 1, hcol, (int)(250.0f * head_fade));
                } else if (have_star) {
                    draw_vfx_sprite_add(g, g_img_vfx_star, px, py,
                                        hrad, hcol, (int)(250.0f * head_fade));
                } else {
                    draw_vfx_star4_glint(g, px, py, 7, hcol, (int)(245.0f * head_fade));
                }
            }
        }
    }

    /* 2. Draw priority-tagged shockrings & skull mandala finale */
    for (int i = 0; i < ZAC_MAX_PRI_RINGS; ++i) {
        const ZacPriRing *rn = &g_pri_rings[i];
        if (!rn->active) continue;
        if (rn->kind == 0 || rn->kind == 3) {
            int dp = (rn->prio >= 10u) ? 9 : (int)rn->prio;
            if (dp != prio) continue;
        } else {
            if (prio != 0 && prio != 4) continue;
            if (prio == 0 && rn->prio >= 10u) continue;
            if (prio == 4 && rn->prio < 10u) continue;
        }
        float p = (float)rn->age_ticks / (float)rn->life_ticks;
        float ease = 1.0f - (1.0f - p) * (1.0f - p);
        float rr = rn->r_start + (rn->r_end - rn->r_start) * ease;
        int al = (int)((1.0f - p) * 230.0f);
        if (rn->kind == 2 && g_vfx_strip_end_trail.img && g_vfx_strip_end_trail.num_frames > 0 && g_fnDrawDstSrc) {
            int fr = (rn->age_ticks * g_vfx_strip_end_trail.num_frames) / (rn->life_ticks > 0 ? rn->life_ticks : 1);
            draw_vfx_strip_frame(g, &g_vfx_strip_end_trail, fr, rn->x, rn->y, 72.0f, 1, 0xFFFFFFu, 255);
            continue;
        }
        if ((rn->kind == 0 || rn->kind == 3) && g_vfx_strip_path_start.img && g_vfx_strip_path_start.num_frames > 0 && g_fnDrawDstSrc) {
            int fr = (rn->age_ticks * g_vfx_strip_path_start.num_frames) / (rn->life_ticks > 0 ? rn->life_ticks : 1);
            draw_vfx_strip_frame(g, &g_vfx_strip_path_start, fr, rn->x, rn->y, rn->r_end * 1.2f, 1, rn->rgb, al);
            continue;
        }
        if (rn->kind == 2 && have_mand) {
            draw_vfx_sprite_add(g, g_img_vfx_mandala, rn->x, rn->y, rr * 0.92f, rn->rgb, (int)((1.0f - p) * 215.0f));
        }
        if (have_ring) {
            draw_vfx_sprite_add(g, g_img_vfx_shockring, rn->x, rn->y, rr, rn->rgb, al);
            if (rn->kind == 2) {
                draw_vfx_sprite_add(g, g_img_vfx_shockring, rn->x, rn->y, rr * 0.78f, rn->rgb2, (al * 4) / 5);
            } else if (rn->kind == 3) {
                draw_vfx_sprite_add(g, g_img_vfx_shockring, rn->x, rn->y, rr * 0.72f, rn->rgb2, (al * 3) / 4);
            }
        } else {
            draw_ring_outline_add(g, rn->x, rn->y, rr, 2.2f, rn->rgb, al);
        }
    }

    /* 3. Draw priority-tagged twinkling Mayan Celestial Starburst sparks (ZERO boxy squares) */
    for (int i = 0; i < ZAC_MAX_PRI_SPARKS; ++i) {
        const ZacPriSpark *sp = &g_pri_sparks[i];
        if (!sp->active) continue;
        if (sp->kind == 0 || sp->kind == 2) {
            int dp = (sp->prio >= 10u) ? 9 : (int)sp->prio;
            if (dp != prio) continue;
        } else {
            if (prio != 0 && prio != 4) continue;
            if (prio == 0 && sp->prio >= 10u) continue;
            if (prio == 4 && sp->prio < 10u) continue;
        }
        float p = (float)sp->age_ticks / (float)sp->life_ticks;
        float life_curve = sinf(3.1415926f * p);
        int alpha = (int)(life_curve * 245.0f);
        if (alpha <= 4) continue;
        if (have_star) {
            float rad = sp->size * (0.45f + 0.72f * life_curve);
            if (rad < 2.2f) rad = 2.2f;
            draw_vfx_sprite_add(g, g_img_vfx_star, sp->x, sp->y, rad, sp->rgb, alpha);
        } else if (have_tex) {
            float rad = sp->size * (0.35f + 0.55f * life_curve);
            draw_vfx_sprite_add(g, g_img_vfx_bloom, sp->x, sp->y, rad, sp->rgb, alpha);
        } else {
            draw_vfx_star4_glint(g, sp->x, sp->y, (int)(sp->size * 0.45f + 1.0f), sp->rgb, alpha);
        }
    }

    if (g_fnSetColorize) g_fnSetColorize(g, 0);
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
    int white[4] = { 255, 255, 255, 255 };
    g_fnSetColor(g, white);
}

/* Sculpted 32x32 32-bit premultiplied ARGB Golden Aztec Hardware HCURSOR */
static HCURSOR build_aztec_hardware_cursor(int is_hand)
{
    const int W = 32, H = 32;
    uint32_t px[32 * 32];
    memset(px, 0, sizeof(px));

    /* Simple polygon point-in-poly helper via inline scan */
    static const float arrow_pts[][2] = {
        { 2, 2 }, { 2, 24 }, { 8, 19 }, { 12, 28 }, { 16, 26 }, { 12, 17 }, { 20, 17 }
    };
    static const float hand_pts[][2] = {
        { 9, 2 }, { 12, 2 }, { 12, 12 }, { 16, 10 }, { 20, 11 }, { 24, 13 },
        { 25, 22 }, { 20, 29 }, { 11, 29 }, { 5, 22 }, { 5, 16 }, { 9, 17 }
    };
    const float (*poly)[2] = is_hand ? hand_pts : arrow_pts;
    int npts = is_hand ? (int)(sizeof(hand_pts) / sizeof(hand_pts[0]))
                       : (int)(sizeof(arrow_pts) / sizeof(arrow_pts[0]));

    uint8_t inside[32 * 32];
    memset(inside, 0, sizeof(inside));
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
            int cnt = 0;
            for (int i = 0, j = npts - 1; i < npts; j = i++) {
                float yi = poly[i][1], yj = poly[j][1];
                float xi = poly[i][0], xj = poly[j][0];
                if (((yi > fy) != (yj > fy)) && (fx < (xj - xi) * (fy - yi) / (yj - yi) + xi)) cnt++;
            }
            if (cnt & 1) inside[y * W + x] = 1;
        }
    }

    float gem_cx = is_hand ? 15.0f : 9.5f;
    float gem_cy = is_hand ? 20.5f : 13.0f;
    float gem_r  = is_hand ? 4.2f  : 3.6f;

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (inside[y * W + x]) {
                float d_gem = fabsf((float)x + 0.5f - gem_cx) + fabsf((float)y + 0.5f - gem_cy);
                int is_edge = (x == 0 || y == 0 || x == W - 1 || y == H - 1 ||
                               !inside[(y - 1) * W + x] || !inside[(y + 1) * W + x] ||
                               !inside[y * W + (x - 1)] || !inside[y * W + (x + 1)]);
                if (is_edge) {
                    px[y * W + x] = 0xFF1A1106u; /* Dark obsidian outline */
                } else if (d_gem <= gem_r - 1.1f) {
                    /* Beveled emerald-jade diamond gem */
                    int hi = ((float)x + 0.5f < gem_cx && (float)y + 0.5f < gem_cy);
                    px[y * W + x] = hi ? 0xFFB0FFE2u : ((d_gem < 1.3f) ? 0xFF3EF4A8u : 0xFF0FA868u);
                } else if (d_gem <= gem_r) {
                    px[y * W + x] = 0xFF422806u; /* Gem bezel */
                } else {
                    /* Bevel-shaded metallic Aztec gold body */
                    float grad = ((float)x * 0.45f + (float)y * 0.55f) / 28.0f;
                    int r = (int)(255.0f - grad * 55.0f);
                    int g = (int)(238.0f - grad * 112.0f);
                    int b = (int)(140.0f - grad * 118.0f);
                    int tl_hi = (!inside[(y - 2 >= 0 ? y - 2 : 0) * W + x] || !inside[y * W + (x - 2 >= 0 ? x - 2 : 0)]);
                    if (tl_hi) { r = 255; g = 248; b = 188; }
                    /* Stepped Aztec inner accent notch */
                    if (!is_hand && x == 6 && y >= 6 && y <= 14) { r = 186; g = 122; b = 22; }
                    if (r < 0) r = 0;
                    else if (r > 255) r = 255;
                    if (g < 0) g = 0;
                    else if (g > 255) g = 255;
                    if (b < 0) b = 0;
                    else if (b > 255) b = 255;
                    px[y * W + x] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                }
            } else {
                /* 1px crisp obsidian outer silhouette border + subtle shadow */
                int adj = 0;
                for (int dy = -1; dy <= 1 && !adj; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        int nx = x + dx, ny = y + dy;
                        if (nx >= 0 && ny >= 0 && nx < W && ny < H && inside[ny * W + nx]) { adj = 1; break; }
                    }
                }
                if (adj) px[y * W + x] = 0xE8160E04u;
            }
        }
    }

    BITMAPV5HEADER bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = W;
    bi.bV5Height = -H;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000u;
    bi.bV5GreenMask = 0x0000FF00u;
    bi.bV5BlueMask  = 0x000000FFu;
    bi.bV5AlphaMask = 0xFF000000u;

    HDC hdc = GetDC(NULL);
    void *lpBits = NULL;
    HBITMAP hColor = CreateDIBSection(hdc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &lpBits, NULL, 0);
    int mask_stride = ((W + 15) / 16) * 2;
    void *mask_bits = calloc(1, (size_t)mask_stride * (size_t)H);
    HBITMAP hMask = CreateBitmap(W, H, 1, 1, mask_bits);
    if (mask_bits) free(mask_bits);
    ReleaseDC(NULL, hdc);

    if (!hColor || !hMask || !lpBits) {
        if (hColor) DeleteObject(hColor);
        if (hMask)  DeleteObject(hMask);
        return NULL;
    }
    memcpy(lpBits, px, sizeof(px));

    ICONINFO ii;
    ZeroMemory(&ii, sizeof(ii));
    ii.fIcon = FALSE;
    ii.xHotspot = is_hand ? 10 : 2;
    ii.yHotspot = 2;
    ii.hbmMask = hMask;
    ii.hbmColor = hColor;
    HCURSOR hc = (HCURSOR)CreateIconIndirect(&ii);
    DeleteObject(hColor);
    DeleteObject(hMask);
    return hc;
}

static HCURSOR get_aztec_cursor(int cursor_num)
{
    if ((cur_save()->perk_mask & 1u) == 0) return NULL;
    int slot = (cursor_num == 1 || cursor_num == 4) ? 1 : 0;
    if (!g_hAztecCursor[slot]) {
        g_hAztecCursor[slot] = build_aztec_hardware_cursor(slot);
    }
    return g_hAztecCursor[slot];
}

static void apply_current_cursor_now(void *app)
{
    int cnum = 0;
    if (app && !IsBadReadPtr((const uint8_t *)app + zhu_app_cursor_num_off(), sizeof(int))) {
        cnum = *(const int *)((const uint8_t *)app + zhu_app_cursor_num_off());
    }
    HCURSOR hAz = get_aztec_cursor(cnum);
    if (hAz) SetCursor(hAz);
    else SetCursor(LoadCursorA(NULL, (cnum == 1 || cnum == 4) ? IDC_HAND : IDC_ARROW));
}

/* Telemetry state (strictly scoped per level / stage / temple / run) */
static void *g_obs_board               = NULL;
static int   g_obs_in_level            = 0;
static int   g_obs_last_stage          = -1;
static int   g_obs_last_sub            = -1;
static int   g_obs_last_lvl_num        = -1;
static int   g_obs_swap_count          = 0;
static int   g_obs_deaths_lvl          = 0;
static int   g_obs_deaths_temple       = 0;
static int   g_obs_temple_started_clean= 0;
static int   g_obs_stage_gaps          = 0;
static int   g_obs_stage_all_ace_ok    = 0;
static int   g_obs_stage_started_sub0  = 0;
static int   g_obs_stage_cb_ok         = 0;
static int   g_obs_adv_started_at_1_1  = 0;
static int   g_obs_adv_game_overs      = 0;
static int   g_obs_peril_5pct          = 0;
static int   g_obs_multi_skull         = 0;
static int   g_obs_seen_credits        = 0;
static int   g_obs_last_lvl_coins      = 0;
static int   g_obs_lvl_pwr_mask        = 0;
static int   g_obs_lvl_pwr_used        = 0;
static int   g_obs_lvl_shots_fired     = 0;
static int   g_obs_lvl_misses          = 0;
static int   g_obs_lvl_max_colors      = 0;
static int   g_obs_gap_streak          = 0;
static int   g_obs_combo_from_gap      = 0;
static int   g_obs_last_match_combo    = -1;
static int   g_obs_pacifist_ok         = 0;
static int   g_obs_zuma_tick           = -1;
static uint32_t g_obs_zuma_color_mask  = 0;
static int   g_in_level_transition     = 0;
static int   g_unsaved_counter_dirty   = 0;

static int is_colorblind_on(void)
{
    HMODULE hZcb = GetModuleHandleA("zumacolorblind.dll");
    if (!hZcb) return 0;
    typedef int (__cdecl *Fn)(void);
    Fn fn = (Fn)(uintptr_t)GetProcAddress(hZcb, "ZCB_IsEnabled");
    return (fn && fn() != 0) ? 1 : 0;
}

static void reset_level_telemetry(void)
{
    g_obs_swap_count       = 0;
    g_obs_deaths_lvl       = 0;
    g_obs_peril_5pct       = 0;
    g_obs_multi_skull      = 0;
    g_obs_last_lvl_coins   = 0;
    g_obs_lvl_pwr_mask     = 0;
    g_obs_lvl_pwr_used     = 0;
    g_obs_lvl_shots_fired  = 0;
    g_obs_lvl_misses       = 0;
    g_obs_lvl_max_colors   = 0;
    g_obs_gap_streak       = 0;
    g_obs_combo_from_gap   = 0;
    g_obs_last_match_combo = -1;
    g_obs_pacifist_ok      = 0;
    g_obs_zuma_tick        = -1;
    g_obs_zuma_color_mask  = 0;
}

static void reset_profile_transient_state(void)
{
    memset(g_ach_card_peek, -1, sizeof(g_ach_card_peek));
    g_selected_reward = 0;
    g_scroll_y = 0;
    g_wheel_accum = 0;
    g_hover_item = -1;
    g_toast_head = 0;
    g_toast_tail = 0;
    reset_active_toast_runtime();
    reset_level_telemetry();
    g_unsaved_counter_dirty = 0;
    g_obs_in_level = 0;
    g_obs_board = NULL;
    g_custom_laser_active = 0;
    g_custom_laser_board = NULL;
    g_cached_gun_skin = -1;
    clear_vfx_pools(0);
}

static void __attribute__((thiscall)) hk_UserProfile_DeleteUserFiles(void *prof)
{
    if (prof && !IsBadReadPtr(prof, 0x24u)) {
        char pname[64] = "", safe[64] = "";
        int32_t pid = *(const int32_t *)((const uint8_t *)prof + 0x20u);
        zhu_read_msvc_string(prof, pname, sizeof(pname));
        sanitize_profile_name(pname[0] ? pname : "default", safe, sizeof(safe));
        if (pid >= 0) {
            char p_id[MAX_PATH] = "";
            get_save_path(safe, pid, p_id, sizeof(p_id));
            if (DeleteFileA(p_id)) {
                logf_("Deleted achievement save for deleted profile '%s' (id=%d): %s", safe, pid, p_id);
            }
        }
        char p_leg[MAX_PATH] = "";
        get_save_path(safe, -1, p_leg, sizeof(p_leg));
        if (DeleteFileA(p_leg)) {
            logf_("Deleted legacy achievement save for deleted profile '%s': %s", safe, p_leg);
        }
        if (!g_is_dev_mode && g_save_loaded &&
            ((pid >= 0 && g_cur_profile_id == pid) || strcmp(g_cur_profile, safe) == 0)) {
            reset_profile_transient_state();
            memset(&g_save, 0, sizeof(g_save));
            g_save.magic = ZAC_SAVE_MAGIC;
            g_save.version = ZAC_SAVE_VER;
            g_save_loaded = 0;
            g_cur_profile_id = -1;
            g_cur_profile[0] = '\0';
        }
    }
    typedef void (__attribute__((thiscall)) *DelUserFn)(void *);
    DelUserFn orig = (DelUserFn)(uintptr_t)g_hk_delete_user.trampoline;
    if (orig) orig(prof);
}

static uint32_t scan_board_color_mask(const uint8_t *board)
{
    uint32_t wb = zuma_abi_widget_bias();
    int nc = *(const int *)(board + 0x8Cu + wb);
    if (nc > 3) nc = 3;
    uint32_t mask = 0;
    for (int i = 0; i < nc; ++i) {
        const uint8_t *cm = *(const uint8_t *const *)(board + 0x5Cu + wb + (size_t)i * 4u);
        if (!cm || IsBadReadPtr(cm, 0x38u)) continue;
        const void *head = *(const void *const *)(cm + 0x30u);
        if (!head || IsBadReadPtr(head, 12u)) continue;
        const void *nd = *(const void *const *)head;
        int guard = 0;
        while (nd && nd != head && guard++ < 512) {
            if (IsBadReadPtr(nd, 12u)) break;
            const uint8_t *ball = *(const uint8_t *const *)((const uint8_t *)nd + 8u);
            if (ball && !IsBadReadPtr(ball, 0x10u)) {
                int col = *(const int *)(ball + 0x08u);
                if (col >= 0 && col < 32) mask |= (1u << col);
            }
            nd = *(const void *const *)nd;
        }
    }
    return mask;
}

static int get_gaunt_rec_idx(const char *map_id, int create)
{
    if (!map_id || !map_id[0]) return -1;
    char low[28];
    size_t j = 0;
    for (size_t i = 0; map_id[i] && j + 1 < sizeof(low); ++i) low[j++] = (char)tolower((unsigned char)map_id[i]);
    low[j] = '\0';
    for (int i = 0; i < (int)g_save.gaunt_count && i < ZAC_MAX_GAUNT_RECS; ++i) {
        if (strcmp(g_save.gaunt_maps[i].id, low) == 0) return i;
    }
    if (!create || g_save.gaunt_count >= ZAC_MAX_GAUNT_RECS) return -1;
    int idx = (int)g_save.gaunt_count++;
    snprintf(g_save.gaunt_maps[idx].id, sizeof(g_save.gaunt_maps[idx].id), "%s", low);
    g_save.gaunt_maps[idx].best_prac = 0;
    g_save.gaunt_maps[idx].best_surv = 0;
    return idx;
}

static int is_registered_gauntlet_map(void *app, const char *map_id)
{
    if (!app || !map_id || !map_id[0]) return 0;
    if (_stricmp(map_id, "space") == 0 || _stricmp(map_id, "dummy") == 0 ||
        _stricmp(map_id, "random") == 0 || _stricmp(map_id, "sequence") == 0) {
        return 0;
    }
    void *lm = zhu_app_level_mgr(app);
    if (!lm || IsBadReadPtr((const uint8_t *)lm + 0x8Cu, 8u)) return 0;
    const uint8_t *beg = *(const uint8_t *const *)((const uint8_t *)lm + 0x8Cu);
    const uint8_t *end = *(const uint8_t *const *)((const uint8_t *)lm + 0x90u);
    if (!beg || !end || end <= beg) return 0;
    int n_maps = (int)((end - beg) / 0x1Cu);
    if (n_maps <= 0 || n_maps > 64) return 0;
    for (int i = 0; i < n_maps; ++i) {
        const uint8_t *ms = beg + (size_t)i * 0x1Cu;
        if (IsBadReadPtr(ms, 0x1Cu)) break;
        char id[64] = "";
        zhu_read_msvc_string(ms, id, sizeof(id));
        if (!id[0] || _stricmp(id, "space") == 0 || _stricmp(id, "dummy") == 0 ||
            _stricmp(id, "random") == 0 || _stricmp(id, "sequence") == 0) continue;
        if (_stricmp(id, map_id) == 0) return 1;
    }
    return 0;
}

static int read_profile_gauntlet_max_lvl_rec(const uint8_t *node, const uint8_t *head,
                                             const char *map_id, int *visited)
{
    if (!node || node == head || !visited || *visited >= 256) return 0;
    if (IsBadReadPtr(node, 0x30u)) return 0;
    if (node[0x2Du] != 0) return 0; /* MSVC 7.1 _Isnil sentinel */
    (*visited)++;
    const uint8_t *left  = *(const uint8_t *const *)(node + 0x00u);
    const uint8_t *right = *(const uint8_t *const *)(node + 0x08u);
    int best = read_profile_gauntlet_max_lvl_rec(left, head, map_id, visited);
    char key[64] = "";
    zhu_read_msvc_string(node + 0x0Cu, key, sizeof(key));
    if (key[0] && _stricmp(key, map_id) == 0) {
        int val = *(const int *)(node + 0x28u);
        if (val > best && val <= 255) best = val;
    }
    int rb = read_profile_gauntlet_max_lvl_rec(right, head, map_id, visited);
    if (rb > best) best = rb;
    return best;
}

static int read_profile_gauntlet_max_lvl(void *app, const char *map_id)
{
    if (!app || !map_id || !map_id[0] || zuma_abi_is_vc80()) return 0;
    void *prof = zhu_app_profile(app);
    if (!prof || IsBadReadPtr((const uint8_t *)prof + 0x3Cu, 0x10u)) return 0;
    const uint8_t *head = *(const uint8_t *const *)((const uint8_t *)prof + 0x40u);
    if (!head || IsBadReadPtr(head, 0x30u)) return 0;
    const uint8_t *root = *(const uint8_t *const *)(head + 0x04u);
    if (!root || root == head) return 0;
    int visited = 0;
    return read_profile_gauntlet_max_lvl_rec(root, head, map_id, &visited);
}

static void record_gauntlet_progress_and_check(void *app, const char *map_id, int is_surv, int new_lvl)
{
    if (g_is_dev_mode) return;
    if (map_id && map_id[0] && new_lvl > 0 && is_registered_gauntlet_map(app, map_id)) {
        int idx = get_gaunt_rec_idx(map_id, 1);
        if (idx >= 0) {
            uint8_t clamped = (new_lvl > 255) ? 255u : (uint8_t)new_lvl;
            if (is_surv) {
                if (clamped > g_save.gaunt_maps[idx].best_surv) { g_save.gaunt_maps[idx].best_surv = clamped; g_unsaved_counter_dirty = 1; }
            } else {
                if (clamped > g_save.gaunt_maps[idx].best_prac) { g_save.gaunt_maps[idx].best_prac = clamped; g_unsaved_counter_dirty = 1; }
            }
        }
    }
    if (!app) return;
    void *lm = zhu_app_level_mgr(app);
    if (!lm || IsBadReadPtr((const uint8_t *)lm + 0x8Cu, 8u)) return;
    const uint8_t *beg = *(const uint8_t *const *)((const uint8_t *)lm + 0x8Cu);
    const uint8_t *end = *(const uint8_t *const *)((const uint8_t *)lm + 0x90u);
    if (!beg || !end || end <= beg) return;
    int n_maps = (int)((end - beg) / 0x1Cu);
    if (n_maps <= 0 || n_maps > 64) return;

    int total_active = 0;
    int all_rab = 1, all_eag = 1, all_jag = 1, all_sg = 1, all_both = 1, all_sg8 = 1;
    for (int i = 0; i < n_maps; ++i) {
        const uint8_t *ms = beg + (size_t)i * 0x1Cu;
        if (IsBadReadPtr(ms, 0x1Cu)) break;
        char id[64] = "";
        zhu_read_msvc_string(ms, id, sizeof(id));
        if (!id[0] || _stricmp(id, "space") == 0 || _stricmp(id, "dummy") == 0 ||
            _stricmp(id, "random") == 0 || _stricmp(id, "sequence") == 0) continue;
        total_active++;
        int ri = get_gaunt_rec_idx(id, 0);
        int bp = (ri >= 0) ? (int)g_save.gaunt_maps[ri].best_prac : 0;
        int bs = (ri >= 0) ? (int)g_save.gaunt_maps[ri].best_surv : 0;
        int prof_lvl = read_profile_gauntlet_max_lvl(app, id);
        int best = (bp > bs) ? bp : bs;
        if (prof_lvl > best) best = prof_lvl;
        if (best < 1)  all_rab  = 0;
        if (best < 7)  all_eag  = 0;
        if (best < 14) all_jag  = 0;
        if (best < 21) all_sg   = 0;
        if (bp < 21 || bs < 21) all_both = 0;
        if (best < 28) all_sg8  = 0;
    }
    if (total_active > 0) {
        if (all_rab)  unlock_by_id("GAUNT_ALL_RABBIT");
        if (all_eag)  unlock_by_id("GAUNT_ALL_EAGLE");
        if (all_jag)  unlock_by_id("GAUNT_ALL_JAGUAR");
        if (all_sg)   unlock_by_id("GAUNT_ALL_SUNGOD");
        if (all_both) unlock_by_id("GAUNT_ALL_SUNGOD_BOTH");
        if (all_sg8)  unlock_by_id("GAUNT_ALL_SUNGOD8");
    }
}

/* --- Verified Cross-Edition Inline AOB Hook Handlers --- */

typedef void (__attribute__((thiscall)) *ZacDoScoreFn)(void *cm, void *ball, int numBalls, int comboCount, int gapBonus, int numGaps);
static void __attribute__((thiscall)) hk_Curve_DoScore(void *cm, void *ball, int numBalls, int comboCount, int gapBonus, int numGaps)
{
    int disp_combo = comboCount + 1;
    void *board = (cm && !IsBadReadPtr(cm, 0x10u)) ? *(void *const *)((const uint8_t *)cm + 0x08u) : NULL;
    uint32_t wb = zuma_abi_widget_bias();

    if (gapBonus > 0 || numGaps > 0) {
        int ng = (numGaps > 0) ? numGaps : 1;
        if (ng >= 1) unlock_by_id("GAP_SINGLE");
        if (ng >= 2) unlock_by_id("GAP_DOUBLE");
        if (ng >= 3) unlock_by_id("GAP_TRIPLE");
        if (ng >= 4) unlock_by_id("GAP_QUAD");
        if (gapBonus >= 1000) unlock_by_id("GAP_TIGHT_5K");
        g_obs_stage_gaps++;
        if (g_obs_stage_gaps >= 25) unlock_by_id("GAP_STAGE_25");
        if (!g_is_dev_mode) {
            g_save.counters[1]++;
            g_unsaved_counter_dirty = 1;
            if (g_save.counters[1] >= 500) unlock_by_id("GAP_TOTAL_500");
        }
        if (comboCount == 0) {
            g_obs_gap_streak++;
            g_obs_combo_from_gap = 1;
            if (g_obs_gap_streak >= 3) unlock_by_id("GAP_STREAK_3");
        }
    } else if (comboCount == 0) {
        g_obs_gap_streak = 0;
        g_obs_combo_from_gap = 0;
    }

    if (disp_combo >= 3) unlock_by_id("COMBO_3X");
    if (disp_combo >= 5) unlock_by_id("COMBO_5X");
    if (disp_combo >= 7) unlock_by_id("COMBO_7X");
    if (disp_combo >= 9) unlock_by_id("COMBO_9X");
    if (g_obs_combo_from_gap && disp_combo >= 4) unlock_by_id("GAP_INTO_COMBO4");
    g_obs_last_match_combo = comboCount;

    if (zac_is_visual3d_enabled() && (cur_save()->equipped_vfx & 8u) != 0 && ball && !IsBadReadPtr(ball, 0x28u)) {
        int chain = (board && !IsBadReadPtr(board, 0x160u + wb)) ? *(const int *)((const uint8_t *)board + 0x15Cu + wb) : 0;
        if (comboCount >= 1 || gapBonus > 0 || chain >= 5) {
            float bx = *(const float *)((const uint8_t *)ball + 0x1Cu);
            float by = *(const float *)((const uint8_t *)ball + 0x20u);
            spawn_vfx_combo(bx, by);
        }
    }

    ZacDoScoreFn orig = (ZacDoScoreFn)(uintptr_t)g_hk_do_score.trampoline;
    if (orig) orig(cm, ball, numBalls, comboCount, gapBonus, numGaps);
}

typedef void (__attribute__((thiscall)) *ZacActivatePowerFn)(void *board, void *ball);
static void __attribute__((thiscall)) hk_Board_ActivatePower(void *board, void *ball)
{
    uint32_t wb = zuma_abi_widget_bias();
    int ptype = (ball && g_fnBallGetPowerType && !IsBadReadPtr(ball, 0x70u)) ? g_fnBallGetPowerType(ball) : -1;
    int pop_before = 0;
    if (ptype >= 0 && ptype <= 3) {
        g_obs_lvl_pwr_mask |= (1 << ptype);
        g_obs_lvl_pwr_used++;
        if ((g_obs_lvl_pwr_mask & 0x0F) == 0x0F) unlock_by_id("PWR_ALL_FOUR");
    }
    if (ptype == 0 && board && !IsBadReadPtr(board, 0x1B8u + wb)) {
        pop_before = *(const int *)((const uint8_t *)board + 0x1B4u + wb);
        if (zac_is_visual3d_enabled() && (cur_save()->equipped_vfx & 2u) != 0 && ball && !IsBadReadPtr(ball, 0x28u)) {
            float bx = *(const float *)((const uint8_t *)ball + 0x1Cu);
            float by = *(const float *)((const uint8_t *)ball + 0x20u);
            spawn_vfx_bomb(bx, by);
            g_suppress_vanilla_bomb_exp = 1;
        }
    }

    ZacActivatePowerFn orig = (ZacActivatePowerFn)(uintptr_t)g_hk_act_power.trampoline;
    if (orig) orig(board, ball);
    g_suppress_vanilla_bomb_exp = 0;

    if (ptype == 0 && board && !IsBadReadPtr(board, 0x1B8u + wb)) {
        int killed = *(const int *)((const uint8_t *)board + 0x1B4u + wb) - pop_before;
        if (killed >= 18) unlock_by_id("BOMB_KILL_18");
        if (killed >= 28) unlock_by_id("BOMB_KILL_28");
    }
}

typedef void (__attribute__((thiscall)) *ZacAddExplosionFn)(void *smgr, int x, int y, int type, uint32_t color, int delay);
static void __attribute__((thiscall)) hk_SparkleMgr_AddExplosion(void *smgr, int x, int y, int type, uint32_t color, int delay)
{
    if (zac_is_visual3d_enabled() && (g_suppress_vanilla_bomb_exp || g_suppress_vanilla_end_exp) && type == 0) return;
    ZacAddExplosionFn orig = (ZacAddExplosionFn)(uintptr_t)g_hk_add_explosion.trampoline;
    if (orig) orig(smgr, x, y, type, color, delay);
}

typedef void (__attribute__((thiscall)) *ZacBallDrawExplFn)(void *ball, void *g);
static void __attribute__((thiscall)) hk_Ball_DrawExploding(void *ball, void *g)
{
    ZacBallDrawExplFn orig = (ZacBallDrawExplFn)(uintptr_t)g_hk_ball_draw_expl.trampoline;
    if (!zac_is_visual3d_enabled() || (cur_save()->equipped_vfx & 4u) == 0 || !ball || !g || IsBadReadPtr(ball, 0x3Cu) ||
        !g_fnFillRect || !g_fnSetColor) {
        if (orig) orig(ball, g);
        return;
    }

    if (!g_vfx_tex_built && g_ppApp && *g_ppApp) {
        bake_vfx_procedural_textures(*g_ppApp);
    }

    int cidx = *(const int *)((const uint8_t *)ball + 0x08u);
    float bx = *(const float *)((const uint8_t *)ball + 0x1Cu);
    float by = *(const float *)((const uint8_t *)ball + 0x20u);
    size_t expl_off = zuma_abi_is_vc80() ? 0x38u : 0x34u;
    int eframe = *(const int *)((const uint8_t *)ball + expl_off);
    if (eframe < 0) eframe = 0;
    if (eframe >= 39) return;
    float p = (float)eframe / 39.0f;
    float ease = 1.0f - (1.0f - p) * (1.0f - p);
    uint32_t col = k_ball_vfx_rgb[(cidx >= 0 && cidx < 12) ? cidx : 1];

    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 1);

    if (g_vfx_strip_pop.img && g_vfx_strip_pop.num_frames > 0 && g_fnDrawDstSrc && g_fnSetColorize) {
        int fr = (eframe * g_vfx_strip_pop.num_frames) / 39;
        draw_vfx_strip_frame(g, &g_vfx_strip_pop, fr, bx, by, 40.0f, 1, col, 255);
        if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
        int white[4] = { 255, 255, 255, 255 };
        g_fnSetColor(g, white);
        return;
    }

    if (g_img_vfx_bloom && g_img_vfx_shockring && g_fnDrawDstSrc && g_fnSetColorize) {
        draw_vfx_sprite_add(g, g_img_vfx_bloom, bx, by,
                            10.0f + 14.0f * ease, 0xFFF8E8u, (int)((1.0f - p) * 210.0f));
        draw_vfx_sprite_add(g, g_img_vfx_bloom, bx, by,
                            12.0f + 22.0f * ease, col, (int)((1.0f - p) * 170.0f));
        draw_vfx_sprite_add(g, g_img_vfx_shockring, bx, by,
                            8.0f + 26.0f * ease, col, (int)((1.0f - p) * 220.0f));
    } else {
        draw_ring_outline_add(g, bx, by, 8.0f + 24.0f * ease, 2.0f, col, (int)((1.0f - p) * 210.0f));
    }

    float seed_rot = (float)(((uintptr_t)ball >> 4) & 255u) * (6.2831853f / 256.0f);
    int sh_alpha = (int)((1.0f - p) * 245.0f);
    float sh_rad = 4.2f * (1.0f - 0.55f * p);
    if (sh_rad < 1.2f) sh_rad = 1.2f;
    for (int k = 0; k < 8; ++k) {
        float ang = seed_rot + (float)k * (6.2831853f / 8.0f) + p * 0.45f;
        float dist = 5.0f + 30.0f * ease;
        float ca = cosf(ang), sa = sinf(ang);
        float sx = bx + ca * dist;
        float sy = by + sa * dist;
        draw_diamond_shard(g, sx, sy, (k & 1) ? sh_rad * 0.8f : sh_rad, (k & 1) ? 0xFFF6D0u : col, sh_alpha);
        if (p < 0.85f) {
            draw_vfx_star4_glint(g, bx + ca * (dist - 5.5f), by + sa * (dist - 5.5f), 2, col, (sh_alpha * 2) / 3);
        }
    }

    if (g_fnSetColorize) g_fnSetColorize(g, 0);
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
    int white[4] = { 255, 255, 255, 255 };
    g_fnSetColor(g, white);
}

typedef void (__attribute__((thiscall)) *ZacExplodeBallFn)(void *cm, void *ball);
static void __attribute__((thiscall)) hk_Curve_StartExplodeBall(void *cm, void *ball)
{
    size_t expl_off = zuma_abi_is_vc80() ? 0x38u : 0x34u;
    int already_expl = 1;
    if (ball && !IsBadReadPtr(ball, expl_off + 4u)) {
        already_expl = (*(const int *)((const uint8_t *)ball + expl_off) > 0) ? 1 : 0;
    }
    if (!already_expl) {
        HMODULE hZpa = GetModuleHandleA("zumapathattr.dll");
        if (hZpa) {
            typedef int (__cdecl *ZpaPortFn)(const void *, uint32_t);
            static ZpaPortFn s_fn_zpa = NULL;
            static HMODULE s_zpa_mod = NULL;
            if (s_zpa_mod != hZpa) {
                s_zpa_mod = hZpa;
                s_fn_zpa = (ZpaPortFn)(uintptr_t)GetProcAddress(hZpa, "ZPA_WasBallRecentlyTeleported");
            }
            if (s_fn_zpa && s_fn_zpa(ball, 2000u)) unlock_by_id("ENG_PORTAL_KILL");
        }
    }
    ZacExplodeBallFn orig = (ZacExplodeBallFn)(uintptr_t)g_hk_explode_ball.trampoline;
    if (orig) orig(cm, ball);
}

typedef void (__attribute__((thiscall)) *ZacDoLevelUpFn)(void *board, int param1, char param2);
static void __attribute__((thiscall)) hk_Board_DoLevelUp(void *board, int param1, char param2)
{
    uint32_t wb = zuma_abi_widget_bias();
    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
    int is_surv = 0;

    if (board && !IsBadReadPtr(board, 0x270u + wb)) {
        int elapsed_ticks = *(const int *)((const uint8_t *)board + 0xC4u + wb);
        int lives         = *(const int *)((const uint8_t *)board + 0xC0u + wb);
        is_surv           = *(const uint8_t *)((const uint8_t *)board + 0x15Bu + wb) ? 1 : 0;
        int is_prac       = (*(const int *)((const uint8_t *)board + 0x17Cu + wb) != 0) ? 1 : 0;
        int lvl_num       = *(const int *)((const uint8_t *)board + 0x26Cu + wb);
        int num_curves    = *(const int *)((const uint8_t *)board + 0x8Cu + wb);
        const uint8_t *cur_desc  = *(const uint8_t *const *)((const uint8_t *)board + 0xF8u + wb);
        const uint8_t *next_desc = *(const uint8_t *const *)((const uint8_t *)board + 0xFCu + wb);

        int stage = -1, sub = -1, par_time = 0, next_stage = -1, max_colors = g_obs_lvl_max_colors;
        if (cur_desc && !IsBadReadPtr(cur_desc, 0x220u)) {
            par_time = *(const int *)(cur_desc + 0x78u);
            stage    = *(const int *)(cur_desc + 0xA4u);
            sub      = *(const int *)(cur_desc + 0xA8u);
            int vc = (num_curves > 3) ? 3 : (num_curves > 0 ? num_curves : 1);
            for (int i = 0; i < vc; ++i) {
                int cc = *(const int *)(cur_desc + 0xE4u + (size_t)i * 0x7Cu);
                if (cc > max_colors) max_colors = cc;
            }
        }
        next_stage = (next_desc && !IsBadReadPtr(next_desc, 0xACu)) ? *(const int *)(next_desc + 0xA4u) : (stage + 1);
        int is_stage_complete  = (!is_prac && stage >= 0 && next_stage != stage);
        int is_temple_complete = (is_stage_complete && (((stage + 1) % 3 == 0) || stage == 12));

        int total_curves = num_curves;
        if (total_curves >= 3) {
            HMODULE hZep = GetModuleHandleA("zumaextracurve.dll");
            if (hZep) {
                typedef int (__cdecl *Fn)(void);
                Fn fn = (Fn)(uintptr_t)GetProcAddress(hZep, "ZEP_ExtraCount");
                if (fn) { int ex = fn(); if (ex > 0) total_curves += ex; }
            }
        }

        /* Exact End-of-Level Path Trail Bonus (non-Survival) */
        if (!is_surv) {
            int vc = (num_curves > 3) ? 3 : (num_curves > 0 ? num_curves : 0);
            int trail_pts = 0;
            for (int i = 0; i < vc; ++i) {
                const uint8_t *cm = *(const uint8_t *const *)((const uint8_t *)board + 0x5Cu + wb + (size_t)i * 4u);
                if (!cm || IsBadReadPtr(cm, 0x7Cu)) continue;
                const uint8_t *wm = *(const uint8_t *const *)(cm + 0x0Cu);
                if (!wm || IsBadReadPtr(wm, 0x10u)) continue;
                const uint8_t *wbeg = *(const uint8_t *const *)(wm + 0x08u);
                const uint8_t *wend = *(const uint8_t *const *)(wm + 0x0Cu);
                if (!wbeg || !wend || wend <= wbeg) continue;
                int total_wp = (int)((wend - wbeg) / 0x24u);
                int last_wp = *(const int *)(cm + 0x78u);
                if (total_wp > last_wp) trail_pts += ((total_wp - last_wp) / 60 + 1) * 100;
            }
            if (trail_pts > 0 && trail_pts <= 100) unlock_by_id("CHAL_ZERO_TRAIL");
            if (trail_pts >= 5000) unlock_by_id("CHAL_MAX_TRAIL_5K");
        }

        /* Engine Specials */
        if (max_colors >= 8)  unlock_by_id("ENG_COLOR_8");
        if (max_colors >= 10) unlock_by_id("ENG_COLOR_10");
        if (max_colors >= 12 && g_obs_deaths_lvl == 0) unlock_by_id("ENG_COLOR_12_DEATHLESS");
        if (total_curves >= 3) unlock_by_id("ENG_PATH_3");
        if (total_curves >= 5) unlock_by_id("ENG_PATH_5");
        if (total_curves >= 7) unlock_by_id("ENG_PATH_7");
        if (total_curves >= 8) unlock_by_id("ENG_PATH_8");

        HMODULE hZeo = GetModuleHandleA("zumaextraoption.dll");
        if (hZeo) {
            typedef int (__cdecl *Fn)(void);
            Fn fn = (Fn)(uintptr_t)GetProcAddress(hZeo, "ZEO_IsVisual3DEnabled");
            if (fn && fn() == 0) unlock_by_id("SEC_2D_CLASSIC");
        }
        if (is_stage_complete && g_obs_stage_started_sub0 && g_obs_stage_cb_ok && is_colorblind_on()) {
            unlock_by_id("ENG_COLORBLIND_STAGE");
        }

        /* Challenge & Clutch */
        if (g_obs_swap_count == 0) unlock_by_id("CHAL_NO_SWAP");
        if (g_obs_swap_count >= 50) unlock_by_id("CHAL_SWAP_50");
        if (g_obs_pacifist_ok) unlock_by_id("CHAL_PACIFIST_15S");
        if (g_obs_last_match_combo >= 1) unlock_by_id("CHAL_CLEAN_SWEEP");
        if (g_obs_lvl_shots_fired > 0 && g_obs_lvl_misses == 0 && g_obs_deaths_lvl == 0) unlock_by_id("ACC_100_PCT");
        if (g_obs_peril_5pct && g_obs_deaths_lvl == 0) unlock_by_id("CLUTCH_JAWS_5PCT");
        if (g_obs_multi_skull && g_obs_deaths_lvl == 0) unlock_by_id("CLUTCH_MULTI_SKULL");
        if (is_stage_complete && lives == 1) unlock_by_id("CLUTCH_LAST_LIFE");
        if (!is_prac && stage >= 6 && g_obs_lvl_pwr_used == 0) unlock_by_id("PWR_PURIST_STAGE7");

        /* Speedrun & Ace Time */
        if (!is_surv && par_time > 0 && elapsed_ticks > 0 && (elapsed_ticks / 100) <= par_time) {
            unlock_by_id("SPEED_FIRST_ACE");
            if (elapsed_ticks * 2 <= par_time * 100) unlock_by_id("SPEED_HALF_PAR");
            if (!g_is_dev_mode) {
                g_save.counters[0]++;
                g_unsaved_counter_dirty = 1;
                if (g_save.counters[0] >= 50) unlock_by_id("SPEED_TOTAL_50_ACE");
            }
        } else if (!is_surv) {
            g_obs_stage_all_ace_ok = 0;
        }
        if (is_stage_complete && g_obs_stage_started_sub0 && g_obs_stage_all_ace_ok) {
            unlock_by_id("SPEED_STAGE_ALL_ACE");
        }
        if (!is_prac && elapsed_ticks > 0 && elapsed_ticks < 3000) unlock_by_id("SPEED_SUB_30S");

        /* Adventure / Gauntlet Progression */
        if (is_prac) {
            int new_lvl = lvl_num + 1;
            char map_id[64] = "";
            /* Prefer Board+0x184 (preserved across Continue/Savegame), fallback to Board+0x168 */
            zhu_read_msvc_string((const uint8_t *)board + 0x184u + wb, map_id, sizeof(map_id));
            if (!map_id[0]) {
                zhu_read_msvc_string((const uint8_t *)board + 0x168u + wb, map_id, sizeof(map_id));
            }
            if (is_registered_gauntlet_map(app, map_id)) {
                if (new_lvl >= 1)  unlock_by_id("GAUNT_FIRST_RABBIT");
                if (new_lvl >= 7)  unlock_by_id("GAUNT_FIRST_EAGLE");
                if (new_lvl >= 14) unlock_by_id("GAUNT_FIRST_JAGUAR");
                if (new_lvl >= 21) unlock_by_id("GAUNT_FIRST_SUNGOD");
                if (new_lvl >= 28) unlock_by_id("GAUNT_FIRST_SUNGOD8");
                if (new_lvl >= 30) unlock_by_id("GAUNT_FIRST_LVL10");
                if (new_lvl >= 35) unlock_by_id("GAUNT_FIRST_LVL15");
                record_gauntlet_progress_and_check(app, map_id, is_surv, new_lvl);
            }
        } else {
            if (is_stage_complete) {
                if (stage == 2)  unlock_by_id("ADV_TEMPLE_1");
                if (stage == 5)  unlock_by_id("ADV_TEMPLE_2");
                if (stage == 8)  unlock_by_id("ADV_TEMPLE_3");
                if (stage == 11) unlock_by_id("ADV_TEMPLE_4");
                if (!g_is_dev_mode) {
                    if (stage >= 0 && stage <= 2) {
                        g_save.climax_mask |= (1u << stage);
                        g_unsaved_counter_dirty = 1;
                    } else if (stage >= 3 && stage <= 8) {
                        g_save.climax_mask |= (1u << stage);
                        g_unsaved_counter_dirty = 1;
                    } else if (stage >= 9 && stage <= 11) {
                        int b0 = 9 + (stage - 9) * 2;
                        if (sub <= 7) g_save.climax_mask |= (3u << b0);
                        else          g_save.climax_mask |= (1u << (b0 + 1));
                        g_unsaved_counter_dirty = 1;
                    }
                    if ((g_save.climax_mask & 0x7u) == 0x7u)         unlock_by_id("ADV_CLIMAX_3PATH");
                    if (((g_save.climax_mask >> 3) & 0x3Fu) == 0x3Fu) unlock_by_id("ADV_CLIMAX_4_5PATH");
                    if (((g_save.climax_mask >> 9) & 0x3Fu) == 0x3Fu) unlock_by_id("ADV_CLIMAX_6_7PATH");
                }
                if (is_temple_complete && g_obs_temple_started_clean && g_obs_deaths_temple == 0) {
                    unlock_by_id("ADV_TEMPLE_DEATHLESS");
                }
            } else if (stage >= 9 && stage <= 11 && sub == 7 && !g_is_dev_mode) {
                g_save.climax_mask |= (1u << (9 + (stage - 9) * 2));
                g_unsaved_counter_dirty = 1;
            }

            if (stage == 12) {
                if (!g_is_dev_mode) {
                    if (sub >= 0 && sub < 8) g_save.planet_mask |= (1u << sub);
                    if (is_stage_complete && sub == 0) g_save.planet_mask |= 0xFFu;
                    g_unsaved_counter_dirty = 1;
                    if ((g_save.planet_mask & 0x0Fu) == 0x0Fu) unlock_by_id("ADV_PLANETS_INNER");
                    if ((g_save.planet_mask & 0x30u) == 0x30u) unlock_by_id("ADV_PLANETS_GIANTS");
                    if ((g_save.planet_mask & 0xC0u) == 0xC0u) unlock_by_id("ADV_PLANETS_OUTER");
                }
                if (is_stage_complete && g_obs_adv_started_at_1_1 && g_obs_adv_game_overs == 0) {
                    unlock_by_id("ADV_FULL_NO_GAMEOVER");
                }
            }
        }

        if (g_unsaved_counter_dirty && !g_is_dev_mode) {
            g_unsaved_counter_dirty = 0;
            save_profile_state();
        }
    }

    g_in_level_transition = 1;
    ZacDoLevelUpFn orig = (ZacDoLevelUpFn)(uintptr_t)g_hk_do_level_up.trampoline;
    if (orig) orig(board, param1, param2);
    g_in_level_transition = 0;

    if (is_surv) reset_level_telemetry();
}

typedef void (__attribute__((fastcall)) *ZacDoLoseLifeFn)(void *board);
static void __attribute__((fastcall)) hk_Board_DoLoseLife(void *board)
{
    uint32_t wb = zuma_abi_widget_bias();
    int lives = (board && !IsBadReadPtr(board, 0xC8u + wb)) ? *(const int *)((const uint8_t *)board + 0xC0u + wb) : 1;
    g_in_level_transition = 1;
    g_obs_deaths_lvl++;
    g_obs_deaths_temple++;
    g_obs_peril_5pct = 0;
    g_obs_multi_skull = 0;
    g_obs_last_lvl_coins = 0;
    if (lives <= 1) {
        g_obs_adv_game_overs++;
        if (!g_is_dev_mode && g_save.counters[3] != 0u) {
            g_save.counters[3] = 0u;
            g_unsaved_counter_dirty = 1;
        }
    }
    if (!g_is_dev_mode && g_save.counters[4] != 0u) {
        g_save.counters[4] = 0u;
        g_unsaved_counter_dirty = 1;
    }

    ZacDoLoseLifeFn orig = (ZacDoLoseLifeFn)(uintptr_t)g_hk_do_lose_life.trampoline;
    if (orig) orig(board);
    g_in_level_transition = 0;
}

typedef uint8_t (__attribute__((thiscall)) *ZacGunFireFn)(void *gun, char param1);
static uint8_t __attribute__((thiscall)) hk_Gun_Fire(void *gun, char param1)
{
    ZacGunFireFn orig = (ZacGunFireFn)(uintptr_t)g_hk_gun_fire.trampoline;
    uint8_t fired = orig ? orig(gun, param1) : 0;
    if (fired) {
        void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
        void *board = get_live_board(app);
        uint32_t wb = zuma_abi_widget_bias();
        if (board && !IsBadReadPtr(board, 0xD0u + wb) && *(const int *)((const uint8_t *)board + 0xC8u + wb) == 1) {
            g_obs_lvl_shots_fired++;
        }
    }
    return fired;
}

static void *g_reset_inarow_tramp __asm__("zac_reset_inarow_tramp") __attribute__((used)) = NULL;

static void __cdecl __attribute__((used)) hk_Board_ResetInARow_c(void *board) __asm__("zac_reset_inarow_c");
static void __cdecl __attribute__((used)) hk_Board_ResetInARow_c(void *board)
{
    uint32_t wb = zuma_abi_widget_bias();
    if (!g_in_level_transition && board && !IsBadReadPtr(board, 0xD0u + wb) &&
        *(const int *)((const uint8_t *)board + 0xC8u + wb) == 1) {
        g_obs_lvl_misses++;
        g_obs_gap_streak = 0;
    }
}

/* Board::ResetInARow is an LTCG leaf function that preserves EDX (Ball* or 0) across calls. */
static void __attribute__((naked)) hk_Board_ResetInARow_stub(void)
{
    __asm__ __volatile__ (
        "pushl %%edx\n\t"
        "pushl %%ecx\n\t"
        "pushl %%ecx\n\t"
        "call  zac_reset_inarow_c\n\t"
        "addl  $4, %%esp\n\t"
        "popl  %%ecx\n\t"
        "popl  %%edx\n\t"
        "jmp   *zac_reset_inarow_tramp\n\t"
        ::: "memory"
    );
}

static void zac_observe_frame(void *app)
{
    if (!app) return;
    /* Track profile switches cleanly (keyed by UserProfile::mId at +0x20) */
    char pname[64] = "";
    int32_t pid = -1;
    if (resolve_app_profile_info(app, pname, sizeof(pname), &pid)) {
        load_profile_state(pname[0] ? pname : "default", pid, app);
    } else if (!g_save_loaded) {
        load_profile_state("default", -1, app);
    }

    int vc80 = zuma_abi_is_vc80();
    uint32_t ab = zuma_abi_app_bias();
    uint32_t wb = zuma_abi_widget_bias();

    /* Credits screen Easter egg (#83) */
    size_t cred_off = vc80 ? (0x5F4u + ab) : 0x600u;
    if (!IsBadReadPtr((const uint8_t *)app + cred_off, sizeof(void *))) {
        void *credits = *(void *const *)((const uint8_t *)app + cred_off);
        if (credits) {
            if (!g_obs_seen_credits) {
                g_obs_seen_credits = 1;
                unlock_by_id("SEC_CREDITS_WATCH");
            }
        } else {
            g_obs_seen_credits = 0;
        }
    }

    void *board = get_live_board(app);
    if (!board || IsBadReadPtr(board, 0x270u + wb)) {
        if (g_obs_in_level) {
            clear_vfx_pools(0);
            if (g_unsaved_counter_dirty && !g_is_dev_mode) {
                g_unsaved_counter_dirty = 0;
                save_profile_state();
            }
        }
        g_obs_in_level = 0;
        g_obs_board = NULL;
        return;
    }

    int state      = *(const int *)((const uint8_t *)board + 0xC8u + wb);
    int score      = *(const int *)((const uint8_t *)board + 0xB8u + wb);
    int lives      = *(const int *)((const uint8_t *)board + 0xC0u + wb);
    int cur_ticks  = *(const int *)((const uint8_t *)board + 0xC4u + wb);
    int chain      = *(const int *)((const uint8_t *)board + 0x15Cu + wb);
    int num_curves = *(const int *)((const uint8_t *)board + 0x8Cu + wb);
    int is_surv    = *(const uint8_t *)((const uint8_t *)board + 0x15Bu + wb) ? 1 : 0;
    int is_prac    = (*(const int *)((const uint8_t *)board + 0x17Cu + wb) != 0) ? 1 : 0;
    int lvl_num    = *(const int *)((const uint8_t *)board + 0x26Cu + wb);
    int tgt_bar    = *(const int *)((const uint8_t *)board + 0x144u + wb);

    /* Active Iron Frog Mutator (one-hit challenge: cap lives at 1) */
    if ((cur_save()->mutator_mask & 2u) != 0 && lives > 1) {
        *(int *)((uint8_t *)board + 0xC0u + wb) = 1;
        lives = 1;
    }

    uint8_t *desc = *(uint8_t *const *)((const uint8_t *)board + 0xF8u + wb);
    int stage = -1, sub = -1, colors = 4;
    if (desc && !IsBadReadPtr(desc, 0x220u)) {
        stage = *(const int *)(desc + 0xA4u);
        sub   = *(const int *)(desc + 0xA8u);
        int vc = (num_curves > 3) ? 3 : (num_curves > 0 ? num_curves : 1);
        /* Active 12-Color Chaos Mutator: enforce across ALL curves + extra curves! */
        if ((cur_save()->mutator_mask & 1u) != 0 && GetModuleHandleA("zumaextracolor.dll")) {
            for (int i = 0; i < 3; ++i) {
                if (!IsBadWritePtr(desc + 0xE4u + (size_t)i * 0x7Cu, sizeof(int))) {
                    *(int *)(desc + 0xE4u + (size_t)i * 0x7Cu) = 12;
                }
            }
            for (int i = 0; i < vc; ++i) {
                uint8_t *cm = *(uint8_t *const *)((const uint8_t *)board + 0x5Cu + wb + (size_t)i * 4u);
                if (cm && !IsBadReadPtr(cm, 0x18u)) {
                    uint8_t *cd = *(uint8_t *const *)(cm + 0x14u);
                    if (cd && !IsBadWritePtr(cd + 0x38u, sizeof(int))) *(int *)(cd + 0x38u) = 12;
                }
            }
            HMODULE hZep = GetModuleHandleA("zumaextracurve.dll");
            if (hZep) {
                typedef void (__cdecl *ZepSyncFn)(void *);
                ZepSyncFn fn = (ZepSyncFn)(uintptr_t)GetProcAddress(hZep, "ZEP_SyncLevelDesc");
                if (fn) fn(desc);
            }
            colors = 12;
        } else {
            colors = *(const int *)(desc + 0xE4u);
        }
    }

    /* New level transition */
    if (!g_obs_in_level || board != g_obs_board || stage != g_obs_last_stage || sub != g_obs_last_sub || lvl_num != g_obs_last_lvl_num) {
        g_obs_in_level     = 1;
        g_obs_board        = board;
        g_obs_last_stage   = stage;
        g_obs_last_sub     = sub;
        g_obs_last_lvl_num = lvl_num;
        reset_level_telemetry();
        clear_vfx_pools(1);
        if (!is_prac) {
            if (stage == 0 && sub == 0) {
                g_obs_adv_started_at_1_1 = 1;
                g_obs_adv_game_overs = 0;
                if (!g_is_dev_mode) { g_save.counters[3] = 1u; g_unsaved_counter_dirty = 1; }
            } else if (!g_is_dev_mode && !g_obs_adv_started_at_1_1 && g_save.counters[3] == 1u) {
                g_obs_adv_started_at_1_1 = 1;
                g_obs_adv_game_overs = 0;
            }
            if (sub == 0) {
                g_obs_stage_gaps = 0;
                g_obs_stage_all_ace_ok = 1;
                g_obs_stage_started_sub0 = 1;
                g_obs_stage_cb_ok = is_colorblind_on();
            }
            if (stage >= 0 && (stage % 3) == 0 && sub == 0) {
                g_obs_deaths_temple = 0;
                g_obs_temple_started_clean = 1;
                if (!g_is_dev_mode) {
                    g_save.counters[4] = 1u;
                    g_save.counters[5] = (uint32_t)stage;
                    g_unsaved_counter_dirty = 1;
                }
            } else if (!g_is_dev_mode && !g_obs_temple_started_clean && g_save.counters[4] == 1u &&
                       stage >= (int)g_save.counters[5] &&
                       stage < (int)g_save.counters[5] + ((g_save.counters[5] == 12u) ? 1 : 3)) {
                g_obs_temple_started_clean = 1;
                g_obs_deaths_temple = 0;
            }
            if (stage == 12) unlock_by_id("ADV_TEMPLE_5_ENTER");
        }
    }

    if (colors > g_obs_lvl_max_colors) g_obs_lvl_max_colors = colors;
    if (g_obs_stage_cb_ok && !is_colorblind_on()) g_obs_stage_cb_ok = 0;

    /* Real-time milestones */
    if (lives >= 10) unlock_by_id("LIVES_10");
    if (lives >= 25) unlock_by_id("LIVES_25");
    if (score >= 500000)  unlock_by_id("SCORE_500K");
    if (score >= 1000000) unlock_by_id("SCORE_1M");
    if (score >= 5000000) unlock_by_id("SCORE_5M");

    if (chain >= 10) unlock_by_id("CHAIN_10X");
    if (chain >= 20) unlock_by_id("CHAIN_20X");
    if (chain >= 30) unlock_by_id("CHAIN_30X");
    if (chain >= 50) unlock_by_id("CHAIN_50X");

    /* Strict per-level Golden Coin tracking: GameStats[2] = mNumGemsCleared (board + 0x1B8 + wb)! */
    if (state == 1) {
        int lvl_coins = *(const int *)((const uint8_t *)board + 0x1B8u + wb);
        if (lvl_coins < g_obs_last_lvl_coins) {
            g_obs_last_lvl_coins = lvl_coins;
        } else if (lvl_coins > g_obs_last_lvl_coins) {
            int delta = lvl_coins - g_obs_last_lvl_coins;
            g_obs_last_lvl_coins = lvl_coins;
            if (!g_is_dev_mode) {
                g_save.counters[2] += (uint32_t)delta;
                g_unsaved_counter_dirty = 1;
                if (g_save.counters[2] >= 100) unlock_by_id("COIN_TOTAL_100");
            }
            unlock_by_id("COIN_FIRST");
            if (lvl_coins >= 5) unlock_by_id("COIN_STREAK_5");
        }

        if (cur_ticks >= 1500 && g_obs_lvl_shots_fired == 0) g_obs_pacifist_ok = 1;

        if (!is_surv && tgt_bar >= 256) {
            if (g_obs_zuma_tick < 0) {
                g_obs_zuma_tick = cur_ticks;
                g_obs_zuma_color_mask = scan_board_color_mask((const uint8_t *)board);
                if (cur_ticks > 0 && cur_ticks <= 2000) unlock_by_id("SPEED_ZUMA_20S");
            } else if ((cur_ticks - g_obs_zuma_tick) <= 2500) {
                uint32_t cur_mask = scan_board_color_mask((const uint8_t *)board);
                if ((g_obs_zuma_color_mask & ~cur_mask) != 0u) unlock_by_id("CHAL_COLOR_EXTINCT");
            }
        }

        /* Live Curve Checks: Slow+Back, 5% Peril Zone, Multi-Skull Danger */
        int vc = (num_curves > 3) ? 3 : (num_curves > 0 ? num_curves : 0);
        int open_skulls = 0;
        for (int i = 0; i < vc; ++i) {
            const uint8_t *cm = *(const uint8_t *const *)((const uint8_t *)board + 0x5Cu + wb + (size_t)i * 4u);
            if (!cm || IsBadReadPtr(cm, 0x80u)) continue;
            if (*(const int *)(cm + 0x58u) > 0 && *(const int *)(cm + 0x5Cu) > 0) unlock_by_id("PWR_SLOW_BACK");
            if (*(const uint8_t *)(cm + 0x7Eu) != 0) open_skulls++;
            const uint8_t *wm = *(const uint8_t *const *)(cm + 0x0Cu);
            const void *head  = *(const void *const *)(cm + 0x30u);
            if (wm && !IsBadReadPtr(wm, 0x10u) && head && !IsBadReadPtr(head, 12u)) {
                const uint8_t *wbeg = *(const uint8_t *const *)(wm + 0x08u);
                const uint8_t *wend = *(const uint8_t *const *)(wm + 0x0Cu);
                const uint8_t *prev = *(const uint8_t *const *)((const uint8_t *)head + 4u);
                if (wbeg && wend && wend > wbeg && prev && prev != (const uint8_t *)head && !IsBadReadPtr(prev, 12u)) {
                    const uint8_t *fball = *(const uint8_t *const *)(prev + 8u);
                    if (fball && !IsBadReadPtr(fball, 0x10u)) {
                        int total_wp = (int)((wend - wbeg) / 0x24u);
                        float fwp = *(const float *)(fball + 0x0Cu);
                        if (total_wp > 10 && fwp >= 0.95f * (float)(total_wp - 1)) g_obs_peril_5pct = 1;
                    }
                }
            }
        }
        if (open_skulls >= 2) g_obs_multi_skull = 1;
    }
}

/* ------------------------------ Rendering Routines ------------------------------ */

static void zac_play_sample(void *app, int snd_id)
{
    if (!app || snd_id < 0 || IsBadReadPtr(app, sizeof(void *))) return;
    void **vt = *(void ***)app;
    size_t slot = zuma_abi_is_vc80() ? (0xD8u / 4u) : (0x9Cu / 4u);
    if (!vt || IsBadReadPtr(vt + slot, sizeof(void *))) return;
    typedef void (__attribute__((thiscall)) *ZacPlaySampleFn)(void *, int);
    ZacPlaySampleFn fn = (ZacPlaySampleFn)(uintptr_t)vt[slot];
    if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) fn(app, snd_id);
}

static void zac_play_button_click(void *app)
{
    if (!g_pSoundButton1 || IsBadReadPtr(g_pSoundButton1, sizeof(int))) return;
    int sid = *g_pSoundButton1;
    if (sid >= 0 && sid <= 4096) zac_play_sample(app, sid);
}

static void zac_play_mm_hover(void *app)
{
    if (!app || !g_pSoundChoral1 || IsBadReadPtr(g_pSoundChoral1, sizeof(int))) return;
    int sid = *g_pSoundChoral1;
    if (sid < 0 || sid > 4096) return;
    size_t sm_off = zuma_abi_is_vc80() ? 0x4B4u : 0x4C0u;
    if (!IsBadReadPtr((const uint8_t *)app + sm_off, sizeof(void *))) {
        void *smgr = *(void *const *)((const uint8_t *)app + sm_off);
        if (smgr && !IsBadReadPtr(smgr, sizeof(void *))) {
            void **sm_vt = *(void ***)smgr;
            size_t gi_slot = zuma_abi_is_vc80() ? (0x20u / 4u) : (0x18u / 4u);
            if (sm_vt && !IsBadReadPtr(sm_vt + gi_slot, sizeof(void *))) {
                typedef void *(__attribute__((thiscall)) *ZacGetSoundInstFn)(void *, int);
                ZacGetSoundInstFn get_inst = (ZacGetSoundInstFn)(uintptr_t)sm_vt[gi_slot];
                void *inst = (get_inst && !IsBadCodePtr((FARPROC)(uintptr_t)get_inst)) ? get_inst(smgr, sid) : NULL;
                if (inst && !IsBadReadPtr(inst, sizeof(void *))) {
                    void **si_vt = *(void ***)inst;
                    if (si_vt && !IsBadReadPtr(si_vt, 8u * sizeof(void *))) {
                        typedef void (__attribute__((thiscall)) *ZacAdjustPitchFn)(void *, double);
                        typedef int  (__attribute__((thiscall)) *ZacPlayInstFn)(void *, int, int);
                        ZacAdjustPitchFn adj = (ZacAdjustPitchFn)(uintptr_t)si_vt[0x10u / 4u];
                        ZacPlayInstFn play   = (ZacPlayInstFn)(uintptr_t)si_vt[0x1Cu / 4u];
                        if (adj && !IsBadCodePtr((FARPROC)(uintptr_t)adj)) adj(inst, 7.0);
                        if (play && !IsBadCodePtr((FARPROC)(uintptr_t)play)) { play(inst, 0, 1); return; }
                    }
                }
            }
        }
    }
    zac_play_sample(app, sid);
}

static void play_unlock_sfx(void)
{
    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
    if (!app || !g_pSoundChoral1) return;
    if (IsBadReadPtr(g_pSoundChoral1, sizeof(int))) return;
    int sfx_id = *g_pSoundChoral1;
    if (sfx_id <= 0 || sfx_id > 4096) return;
    if (IsBadReadPtr(app, sizeof(void *))) return;
    void **vt = *(void ***)app;
    size_t play_slot = zuma_abi_is_vc80() ? (0xD8u / 4u) : (0x9Cu / 4u);
    if (!vt || IsBadReadPtr(vt, (play_slot + 1u) * sizeof(void *))) return;
    FARPROC pfn = (FARPROC)(uintptr_t)vt[play_slot];
    if (!pfn || IsBadCodePtr(pfn)) return;
    typedef void (__attribute__((thiscall)) *PlaySfxFn)(void *, int);
    ((PlaySfxFn)(uintptr_t)pfn)(app, sfx_id);
}

static void draw_img_alpha_stretch(void *g, void *img, int dx, int dy, int dw, int dh,
                                   int sx, int sy, int sw, int sh, int a255)
{
    if (!g || !img || !g_fnDrawDstSrc || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0 || a255 <= 0) return;
    if (a255 < 255 && g_fnSetColorize && g_fnSetColor) {
        int col[4] = { 255, 255, 255, a255 };
        g_fnSetColorize(g, 1);
        g_fnSetColor(g, col);
        draw_img_stretch(g, img, dx, dy, dw, dh, sx, sy, sw, sh);
        g_fnSetColorize(g, 0);
    } else {
        draw_img_stretch(g, img, dx, dy, dw, dh, sx, sy, sw, sh);
    }
}

static void draw_close_x_btn(void *g, int x, int y, int sz, int hovered, int a255)
{
    if (sz < 8) return;
    uint32_t bg_c = hovered ? 0x9A2626u : 0x20231Au;
    uint32_t bd_c = hovered ? 0xFFE276u : 0xB09E5Cu;
    uint32_t hi_c = hovered ? 0xE06056u : 0x504E38u;
    uint32_t xc   = hovered ? 0xFFF8D6u : 0xE8DEB8u;

    fill_rgba(g, x, y, sz, sz, bd_c, (235 * a255) / 255);
    fill_rgba(g, x + 1, y + 1, sz - 2, sz - 2, bg_c, (240 * a255) / 255);
    fill_rgba(g, x + 2, y + 1, sz - 4, 1, hi_c, (150 * a255) / 255);

    int m = (sz >= 14) ? 4 : 3;
    int span = sz - 1 - m * 2;
    if (span < 3) span = 3;
    for (int i = 0; i <= span; ++i) {
        int px1 = x + m + i;
        int px2 = x + m + span - i;
        int py  = y + m + i;
        fill_rgba(g, px1, py + 1, 1, 1, 0x0C0A06u, (190 * a255) / 255);
        fill_rgba(g, px2, py + 1, 1, 1, 0x0C0A06u, (190 * a255) / 255);
        fill_rgba(g, px1, py, 1, 1, xc, (250 * a255) / 255);
        fill_rgba(g, px2, py, 1, 1, xc, (250 * a255) / 255);
    }
}

static void client_to_game_fb(HWND hwnd, LPARAM lp, int W, int H, int *out_fx, int *out_fy)
{
    int mx = (int)(short)LOWORD(lp), my = (int)(short)HIWORD(lp);
    int fx = mx, fy = my;
    int handled_fs = 0;
    HMODULE hDisp = GetModuleHandleA("zumadisplay.dll");
    if (hDisp) {
        typedef void (__cdecl *S2GFn)(int, int, int *, int *);
        S2GFn fn = (S2GFn)(uintptr_t)GetProcAddress(hDisp, "ZDISP_ScreenToGameCoords");
        if (fn) {
            int tx0 = 0, ty0 = 0, tx1 = 1000, ty1 = 1000;
            fn(0, 0, &tx0, &ty0);
            fn(1000, 1000, &tx1, &ty1);
            if (tx0 != 0 || ty0 != 0 || tx1 != 1000 || ty1 != 1000) {
                fn(mx, my, &fx, &fy);
                handled_fs = 1;
            }
        }
    }
    if (!handled_fs && hwnd && IsWindow(hwnd)) {
        RECT cr;
        if (GetClientRect(hwnd, &cr) && cr.right > 0 && cr.bottom > 0 && (cr.right != W || cr.bottom != H)) {
            fx = (mx * W) / cr.right;
            fy = (my * H) / cr.bottom;
        }
    }
    if (out_fx) *out_fx = fx;
    if (out_fy) *out_fy = fy;
}

static void game_fb_to_content_4x3(int fx, int fy, int xo, int yo, int *out_lx, int *out_ly)
{
    if (out_lx) *out_lx = fx - xo;
    if (out_ly) *out_ly = fy - yo;
}

static void draw_toast(void *g, void *app, int is_board)
{
    if (g_toast_head == g_toast_tail) {
        if (g_toast_spawned) reset_active_toast_runtime();
        return;
    }
    const ZacToastCfg *tc_cfg = &g_lay.ach.toast_cfg;
    if (!tc_cfg->visible) return;

    int W, H, cw, ch, xo, yo;
    get_screen_metrics(app, &W, &H, &cw, &ch, &xo, &yo);
    int span_w = is_board ? W : cw;
    int span_h = is_board ? H : ch;
    int off_x  = is_board ? 0 : xo;
    int off_y  = is_board ? 0 : yo;
    double scx = (double)span_w / 640.0, scy = (double)span_h / 480.0;
    double s   = (scx < scy) ? scx : scy;
    if (s <= 0.1) s = 1.0;

    ZacToastItem *it = &g_toast_q[g_toast_head];
    DWORD now = GetTickCount();

    if (!g_toast_spawned || it->start_ms == 0) {
        it->start_ms = now;
        g_toast_last_tick = now;
        g_toast_pause_accum = 0;
        g_toast_pause_start = 0;
        g_toast_hovered = 0;
        g_toast_close_hovered = 0;
        g_toast_close_pressed = 0;
        g_toast_cur_alpha = tc_cfg->idle_alpha;

        /* Determine cursor position in game framebuffer (0..W, 0..H) */
        int fx = g_mouse_fx, fy = g_mouse_fy;
        if ((fx < 0 || fy < 0) && g_hwnd && IsWindow(g_hwnd)) {
            POINT pt;
            if (GetCursorPos(&pt) && ScreenToClient(g_hwnd, &pt)) {
                LPARAM lpv = MAKELPARAM((short)pt.x, (short)pt.y);
                client_to_game_fb(g_hwnd, lpv, W, H, &fx, &fy);
            }
        }
        int cx_local = (fx >= 0) ? (fx - off_x) : (span_w / 4);
        int cy_local = (fy >= 0) ? (fy - off_y) : (span_h * 3 / 4);
        int tw0 = (int)(tc_cfg->w * s + 0.5);
        int mx0 = (int)(tc_cfg->margin_x * s + 0.5);
        int top_y0 = (int)(tc_cfg->top_y * s + 0.5);
        int bot_y0 = span_h - (int)((480 - tc_cfg->bottom_y) * s + 0.5);
        if (bot_y0 < top_y0) bot_y0 = top_y0;

        if (tc_cfg->adaptive_mode == ZAC_TOAST_MODE_QUADRANT) {
            g_toast_canon_x = (cx_local < span_w / 2) ? (span_w - mx0 - tw0) : mx0;
            g_toast_canon_y = (cy_local < span_h / 2) ? bot_y0 : top_y0;
        } else if (tc_cfg->adaptive_mode == ZAC_TOAST_MODE_VERTICAL) {
            g_toast_canon_x = span_w - mx0 - tw0;
            g_toast_canon_y = (cy_local < span_h / 2) ? bot_y0 : top_y0;
        } else {
            g_toast_canon_x = (int)(tc_cfg->x * s + 0.5);
            g_toast_canon_y = (int)(tc_cfg->y * s + 0.5);
        }
        g_toast_slide_from_top = (g_toast_canon_y < span_h / 2) ? 1 : 0;
        g_toast_spawned = 1;
        play_unlock_sfx();
    }

    /* Update hover pause timing */
    DWORD dt = (now >= g_toast_last_tick) ? (now - g_toast_last_tick) : 16u;
    if (dt > 120u) dt = 120u;
    g_toast_last_tick = now;

    if (tc_cfg->pause_on_hover && g_toast_hovered) {
        if (g_toast_pause_start == 0) g_toast_pause_start = now;
    } else if (g_toast_pause_start != 0) {
        g_toast_pause_accum += (now - g_toast_pause_start);
        g_toast_pause_start = 0;
    }

    DWORD active_pause = g_toast_pause_accum + (g_toast_pause_start ? (now - g_toast_pause_start) : 0u);
    DWORD elapsed = (now >= it->start_ms + active_pause) ? (now - it->start_ms - active_pause) : 0u;
    DWORD dur = (DWORD)(tc_cfg->duration_ms >= 1000 ? tc_cfg->duration_ms : 4000);
    if (elapsed >= dur) {
        dismiss_active_toast();
        return;
    }

    /* Smooth ghost alpha transition (~140ms) between idleAlpha and hoverAlpha */
    float target_a = g_toast_hovered ? tc_cfg->hover_alpha : tc_cfg->idle_alpha;
    float step = (float)dt / 140.0f;
    if (g_toast_cur_alpha < target_a) {
        g_toast_cur_alpha += step;
        if (g_toast_cur_alpha > target_a) g_toast_cur_alpha = target_a;
    } else if (g_toast_cur_alpha > target_a) {
        g_toast_cur_alpha -= step;
        if (g_toast_cur_alpha < target_a) g_toast_cur_alpha = target_a;
    }
    int a255 = (int)(g_toast_cur_alpha * 255.0f + 0.5f);
    if (a255 < 24) a255 = 24;
    if (a255 > 255) a255 = 255;

    int tx = g_toast_canon_x;
    int ty = g_toast_canon_y;
    int tw = (int)(tc_cfg->w * s + 0.5);
    int th = (int)(tc_cfg->h * s + 0.5);
    if (tw < 100) tw = 100;
    if (th < 24)  th = 24;
    if (tx + tw > span_w - 4) tx = span_w - tw - 4;
    if (tx < 4) tx = 4;

    int y = ty;
    const DWORD slide_ms = 220u;
    if (elapsed < slide_ms) {
        double p = (double)elapsed / (double)slide_ms;
        double ease = 1.0 - (1.0 - p) * (1.0 - p);
        if (g_toast_slide_from_top) y = -th + (int)((double)(ty + th) * ease);
        else                        y = span_h - (int)((double)(span_h - ty) * ease);
    } else if (elapsed > dur - slide_ms && !g_toast_hovered) {
        double p = (double)(elapsed - (dur - slide_ms)) / (double)slide_ms;
        double ease = p * p;
        if (g_toast_slide_from_top) y = ty - (int)((double)(ty + th) * ease);
        else                        y = ty + (int)((double)(span_h - ty) * ease);
    }

    int bpx = (int)(4.0 * s + 0.5); if (bpx < 2) bpx = 2;
    int f_sz = (int)(26.0 * s + 0.5); if (f_sz < 16) f_sz = 16;
    int i_sz = (int)(24.0 * s + 0.5); if (i_sz < 14) i_sz = 14;
    int fx_i = tx + bpx + (int)(2.0 * s + 0.5);
    int fy_i = y + (th - f_sz) / 2;
    int cb_sz = (int)(14.0 * s + 0.5); if (cb_sz < 11) cb_sz = 11;
    int cb_x = tx + tw - bpx - cb_sz - (int)(2.0 * s + 0.5);
    int cb_y = y + (th - cb_sz) / 2;

    /* Store hit-test rects in game framebuffer coords (0..W, 0..H) */
    g_toast_last_rc = (RECT){ tx + off_x, y + off_y, tx + tw + off_x, y + th + off_y };
    if (tc_cfg->close_btn) {
        int pad_hit = (int)(3.0 * s + 0.5); if (pad_hit < 2) pad_hit = 2;
        g_toast_close_rc = (RECT){ cb_x - pad_hit + off_x, cb_y - pad_hit + off_y,
                                   cb_x + cb_sz + pad_hit + off_x, cb_y + cb_sz + pad_hit + off_y };
    } else {
        g_toast_close_rc = (RECT){ 0, 0, 0, 0 };
    }

    if (it->is_reward && it->ach_idx >= 0 && it->ach_idx < ZAC_REWARD_COUNT) {
        const ZacRewardDef *rd = &k_rewards[it->ach_idx];
        static const char *const k_rew_cat_tags[5] = { "SKIN", "VFX", "TITLE", "MUTATOR", "PERK" };
        const char *cat_tag = (rd->cat < 5) ? k_rew_cat_tags[rd->cat] : "REWARD";
        double t_sec = (double)now * 0.001;
        double pulse = 0.5 + 0.5 * sin(t_sec * 6.0);

        /* Blend helper for shimmering gold border and header text */
        unsigned int br_r = 0xE8u + (unsigned int)((0xFFu - 0xE8u) * pulse);
        unsigned int br_g = 0xB9u + (unsigned int)((0xF2u - 0xB9u) * pulse);
        unsigned int br_b = 0x3Cu + (unsigned int)((0xA8u - 0x3Cu) * pulse);
        uint32_t border_col = (br_r << 16) | (br_g << 8) | br_b;

        unsigned int hd_r = 0xFFu;
        unsigned int hd_g = 0xE9u + (unsigned int)((0xFFu - 0xE9u) * pulse);
        unsigned int hd_b = 0x7Du + (unsigned int)((0xFFu - 0x7Du) * pulse);
        uint32_t hdr_col = (hd_r << 16) | (hd_g << 8) | hd_b;

        /* Drop shadow + royal amethyst/indigo card with shimmering gold border */
        fill_rgba(g, tx + 1, y + 2, tw, th, 0x05020Au, (150 * a255) / 255);
        fill_rgba(g, tx, y, tw, th, border_col, (248 * a255) / 255);
        fill_rgba(g, tx + 1, y + 1, tw - 2, th - 2, 0x5B3A92u, (245 * a255) / 255);
        int ix = tx + bpx, iy = y + bpx, iw = tw - bpx * 2, ih = th - bpx * 2;
        if (iw > 0 && ih > 0) {
            fill_rgba(g, ix, iy, iw, ih, 0x17102Au, (242 * a255) / 255);
            /* Upper subtle violet sheen */
            fill_rgba(g, ix, iy, iw, ih / 2, 0x2A1A4Cu, (140 * a255) / 255);
            /* Inner luminous gold (top) and cyan (bottom) hairlines */
            fill_rgba(g, ix, iy, iw, 1, 0xFFE680u, (230 * a255) / 255);
            fill_rgba(g, ix, iy + ih - 1, iw, 1, 0x7CE8FFu, (205 * a255) / 255);

            /* Animated metallic shimmer sweep every 1400ms (clamped inside interior) */
            double sweep_phase = (double)(now % 1400u) / 1400.0;
            if (sweep_phase < 0.72) {
                double sp = sweep_phase / 0.72;
                int band_w = (int)(26.0 * s + 0.5); if (band_w < 12) band_w = 12;
                int cx = ix - band_w + (int)((double)(iw + band_w * 2) * sp);
                static const int k_strips = 4;
                for (int si = 0; si < k_strips; ++si) {
                    int sw = (band_w * (si + 1)) / k_strips;
                    int x0 = cx - sw / 2;
                    int x1 = x0 + sw;
                    if (x0 < ix) x0 = ix;
                    if (x1 > ix + iw) x1 = ix + iw;
                    if (x1 > x0) {
                        int sa = ((k_strips - si) * 28 * a255) / 255;
                        fill_rgba(g, x0, iy, x1 - x0, ih, 0xFFF8D6u, sa);
                    }
                }
            }
        }

        /* Pulsing golden glow behind reward icon frame */
        fill_rgba(g, fx_i - 2, fy_i - 2, f_sz + 4, f_sz + 4, 0xFFD966u, ((int)(45 + 65 * pulse) * a255) / 255);
        fill_rgba(g, fx_i - 1, fy_i - 1, f_sz + 2, f_sz + 2, 0xFFF3B0u, ((int)(70 + 80 * pulse) * a255) / 255);

        if (g_img_rew_icons40 && g_img_frames44) {
            int col = rd->icon_slot % 6, row = rd->icon_slot / 6;
            int iox = fx_i + (f_sz - i_sz) / 2;
            int ioy = fy_i + (f_sz - i_sz) / 2;
            int icw = zhu_img_width(g_img_rew_icons40) / 6, ich = zhu_img_height(g_img_rew_icons40) / 4;
            int fcw = zhu_img_width(g_img_frames44) / 6, fch = zhu_img_height(g_img_frames44);
            if (icw > 0 && ich > 0) {
                draw_img_alpha_stretch(g, g_img_rew_icons40, iox, ioy, i_sz, i_sz, col * icw, row * ich, icw, ich, a255);
            }
            if (fcw > 0 && fch > 0) {
                int f_tier = (rd->tier >= 0 && rd->tier < 6) ? rd->tier : 3;
                draw_img_alpha_stretch(g, g_img_frames44, fx_i, fy_i, f_sz, f_sz, f_tier * fcw, 0, fcw, fch, a255);
            }
        }

        /* Crisp text block: REWARD UNLOCKED! + category tag + reward title */
        int text_x = fx_i + f_sz + (int)(5.0 * s + 0.5);
        int text_r = (tc_cfg->close_btn ? cb_x : (tx + tw - bpx)) - (int)(4.0 * s + 0.5);
        int avail_w = text_r - text_x;
        if (avail_w > 24) {
            void *f10 = pick_font(g_ppFont10);
            int l1_y = y + (int)(16.0 * s + 0.5);
            int l2_y = y + (int)(29.0 * s + 0.5);
            int cw_tag = font_str_w(f10, cat_tag);

            draw_str(g, f10, "REWARD UNLOCKED!", text_x + 1, l1_y + 1, 0x0A0514u, (240 * a255) / 255);
            draw_str(g, f10, "REWARD UNLOCKED!", text_x,     l1_y,     hdr_col,   a255);
            if (avail_w > cw_tag + font_str_w(f10, "REWARD UNLOCKED!") + 4) {
                draw_str(g, f10, cat_tag, text_r - cw_tag + 1, l1_y + 1, 0x061018u, (240 * a255) / 255);
                draw_str(g, f10, cat_tag, text_r - cw_tag,     l1_y,     0x7CF4FFu, a255);
            }

            char ttl[64];
            strncpy(ttl, rd->title, sizeof(ttl) - 1);
            ttl[sizeof(ttl) - 1] = '\0';
            size_t tlen = strlen(ttl);
            while (tlen > 3 && font_str_w(f10, ttl) > avail_w) {
                tlen--;
                ttl[tlen] = '\0';
                if (tlen >= 2) { ttl[tlen - 1] = '.'; ttl[tlen - 2] = '.'; }
            }
            draw_str(g, f10, ttl, text_x + 1, l2_y + 1, 0x0A0514u, (240 * a255) / 255);
            draw_str(g, f10, ttl, text_x,     l2_y,     0xFFF6C8u, a255);
        }

        /* Twinkling 4-point star sparkles around icon frame and top/bottom borders */
        static const struct { float rx, ry, freq, phase; } k_sparks[5] = {
            { 0.04f, 0.22f, 5.2f, 0.0f },
            { 0.16f, 0.80f, 6.4f, 1.3f },
            { 0.42f, 0.10f, 4.7f, 2.7f },
            { 0.72f, 0.90f, 5.9f, 4.1f },
            { 0.88f, 0.18f, 7.1f, 5.2f }
        };
        for (int ki = 0; ki < 5; ++ki) {
            double sp_v = sin(t_sec * (double)k_sparks[ki].freq + (double)k_sparks[ki].phase);
            if (sp_v <= 0.15) continue;
            double inten = (sp_v - 0.15) / 0.85;
            int sx_p = tx + (int)(k_sparks[ki].rx * (double)tw);
            int sy_p = y  + (int)(k_sparks[ki].ry * (double)th);
            int arm  = (int)((2.0 + 3.0 * inten) * s + 0.5); if (arm < 2) arm = 2;
            int sa_g = ((int)(140 + 115 * inten) * a255) / 255;
            int sa_w = ((int)(190 + 65  * inten) * a255) / 255;
            uint32_t sc = (ki & 1) ? 0x9EF6FFu : 0xFFE885u;
            fill_rgba(g, sx_p - arm, sy_p, arm * 2 + 1, 1, sc, sa_g);
            fill_rgba(g, sx_p, sy_p - arm, 1, arm * 2 + 1, sc, sa_g);
            fill_rgba(g, sx_p - 1, sy_p, 3, 1, 0xFFFFFFu, sa_w);
            fill_rgba(g, sx_p, sy_p - 1, 1, 3, 0xFFFFFFu, sa_w);
        }

        if (tc_cfg->close_btn) {
            draw_close_x_btn(g, cb_x, cb_y, cb_sz, g_toast_close_hovered, a255);
        }
        return;
    }

    const ZacAchDef *ad = &k_ach_defs[it->ach_idx];
    uint32_t tier_col = k_tier_rgb[ad->tier];

    fill_rgba(g, tx + 1, y + 2, tw, th, 0x050704u, (125 * a255) / 255);
    if (g_img_toast_bg && zhu_img_width(g_img_toast_bg) > 0 && zhu_img_height(g_img_toast_bg) > 0) {
        draw_img_alpha_stretch(g, g_img_toast_bg, tx, y, tw, th,
                               0, 0, zhu_img_width(g_img_toast_bg), zhu_img_height(g_img_toast_bg), a255);
    } else {
        fill_rgba(g, tx, y, tw, th, 0x8F8248u, (240 * a255) / 255);
        fill_rgba(g, tx + bpx, y + bpx, tw - bpx * 2, th - bpx * 2, 0x1A1E17u, (238 * a255) / 255);
    }
    fill_rgba(g, tx + bpx, y + bpx, tw - bpx * 2, 1, tier_col, (210 * a255) / 255);

    if (g_img_icons40 && g_img_frames44) {
        int col = ad->slot % 8, row = ad->slot / 8;
        int iox = fx_i + (f_sz - i_sz) / 2;
        int ioy = fy_i + (f_sz - i_sz) / 2;
        int icw = zhu_img_width(g_img_icons40) / 8, ich = zhu_img_height(g_img_icons40) / 6;
        int fcw = zhu_img_width(g_img_frames44) / 6, fch = zhu_img_height(g_img_frames44);
        draw_img_alpha_stretch(g, g_img_icons40, iox, ioy, i_sz, i_sz, col * icw, row * ich, icw, ich, a255);
        draw_img_alpha_stretch(g, g_img_frames44, fx_i, fy_i, f_sz, f_sz, ad->tier * fcw, 0, fcw, fch, a255);
    }

    int text_x = fx_i + f_sz + (int)(5.0 * s + 0.5);
    int text_r = (tc_cfg->close_btn ? cb_x : (tx + tw - bpx)) - (int)(4.0 * s + 0.5);
    int avail_w = text_r - text_x;
    if (avail_w > 24) {
        void *f10 = pick_font(g_ppFont10);
        int l1_y = y + (int)(16.0 * s + 0.5);
        int l2_y = y + (int)(29.0 * s + 0.5);
        char pts_buf[16];
        snprintf(pts_buf, sizeof(pts_buf), "+%d", k_tier_pts[ad->tier]);
        int pw = font_str_w(f10, pts_buf);

        draw_str(g, f10, "ACHIEVEMENT", text_x + 1, l1_y + 1, 0x080A06u, (235 * a255) / 255);
        draw_str(g, f10, "ACHIEVEMENT", text_x,     l1_y,     tier_col,  a255);
        draw_str(g, f10, pts_buf,       text_r - pw + 1, l1_y + 1, 0x080A06u, (235 * a255) / 255);
        draw_str(g, f10, pts_buf,       text_r - pw,     l1_y,     0xFFEA82u, a255);

        char ttl[64];
        strncpy(ttl, ad->title, sizeof(ttl) - 1);
        ttl[sizeof(ttl) - 1] = '\0';
        size_t tlen = strlen(ttl);
        while (tlen > 3 && font_str_w(f10, ttl) > avail_w) {
            tlen--;
            ttl[tlen] = '\0';
            if (tlen >= 2) { ttl[tlen - 1] = '.'; ttl[tlen - 2] = '.'; }
        }
        draw_str(g, f10, ttl, text_x + 1, l2_y + 1, 0x080A06u, (240 * a255) / 255);
        draw_str(g, f10, ttl, text_x,     l2_y,     0xCCF460u, a255);
    }

    if (tc_cfg->close_btn) {
        draw_close_x_btn(g, cb_x, cb_y, cb_sz, g_toast_close_hovered, a255);
    }
}

static void draw_progress_bar(void *g, const ZacScreenLayout *sl, int cw, int ch)
{
    if (!sl->progress_bar.visible) return;
    RECT pb;
    project_rect(&sl->progress_bar, sl->space_w, sl->space_h, cw, ch, &pb);
    int w = (int)(pb.right - pb.left), h = (int)(pb.bottom - pb.top);
    fill_rgba(g, pb.left, pb.top, w, h, 0x161913u, 230);
    fill_rgba(g, pb.left + 1, pb.top + 1, w - 2, 1, 0x7E784Cu, 200);
    fill_rgba(g, pb.left + 1, pb.bottom - 2, w - 2, 1, 0x7E784Cu, 200);

    int unl = count_unlocked(), pts = count_points(), mt = calc_mastery_tier();
    int fill_w = (int)((double)(w - 4) * unl / (double)ZAC_TOTAL_ACHIEVEMENTS);
    if (fill_w > 0) {
        fill_rgba(g, pb.left + 2, pb.top + 2, fill_w, h - 4, k_tier_rgb[mt > 0 ? mt : 3], 230);
        fill_rgba(g, pb.left + 2, pb.top + 2, fill_w, (h - 4) / 3, 0xFFF6C2u, 90);
    }

    char txt[96];
    snprintf(txt, sizeof(txt), "%d / %d  UNLOCKED  -  %d / %d PTS  -  %s",
             unl, ZAC_TOTAL_ACHIEVEMENTS, pts, ZAC_MAX_POINTS, k_tier_names[mt]);
    void *f10 = pick_font(g_ppFont10);
    int tw = font_str_w(f10, txt);
    int fh = font_height(f10);
    int tx = pb.left + (w - tw) / 2;
    int ty = pb.top + (h + fh) / 2 - 2;
    draw_str(g, f10, txt, tx + 1, ty + 1, 0x0A0C08u, 230);
    draw_str(g, f10, txt, tx, ty, 0xFFF0B4u, 255);
}

static void draw_scrollbar(void *g, const ZacScreenLayout *sl, int cw, int ch, const RECT *vp_override)
{
    if (!sl->scrollbar.visible || g_max_scroll_y <= 0) return;
    RECT sb, vp;
    project_rect(&sl->scrollbar, sl->space_w, sl->space_h, cw, ch, &sb);
    if (vp_override) {
        vp = *vp_override;
        if (sb.bottom > vp.bottom - 4) sb.bottom = vp.bottom - 4;
    } else {
        project_rect(&sl->viewport, sl->space_w, sl->space_h, cw, ch, &vp);
    }
    int sw = (int)(sb.right - sb.left), sh = (int)(sb.bottom - sb.top);
    int vh = (int)(vp.bottom - vp.top);
    if (sw <= 0 || sh <= 8) return;
    int total_h = vh + g_max_scroll_y;
    int th = (int)((double)sh * vh / (double)(total_h > 0 ? total_h : 1));
    if (th < 24) th = 24;
    if (th > sh) th = sh;
    int ty = sb.top + (int)((double)(sh - th) * g_scroll_y / (double)g_max_scroll_y);

    fill_rgba(g, sb.left, sb.top, sw, sh, 0x161912u, 210);
    fill_rgba(g, sb.left + 1, ty, sw - 2, th, g_dragging_sb ? 0xFFE278u : 0xC8A23Eu, 240);
    fill_rgba(g, sb.left + 2, ty + 2, (sw > 4 ? sw - 4 : 1), 2, 0xFFF6C2u, 200);
}

static void compute_ach_grid_metrics(const ZacScreenLayout *sl, int cw, int ch, int *out_cols, int *out_col_w, int *out_total_h)
{
    double sx = (double)cw / (double)(sl->space_w > 0 ? sl->space_w : 640);
    double sy = (double)ch / (double)(sl->space_h > 0 ? sl->space_h : 480);
    int cols = sl->grid.columns;
    if (cols < 1) cols = 1;
    if (cols > 6) cols = 6;
    int gw = (int)(sl->grid.w * sx + 0.5);
    int cg = (int)(sl->grid.col_gap * sx + 0.5);
    int col_w = (gw - cg * (cols - 1)) / cols;
    if (col_w < 64) col_w = 64;

    build_ach_card_list();
    int count = g_ach_card_count;
    int rows = (count + cols - 1) / cols;
    int item_h = (int)(sl->grid.item_h * sy + 0.5);
    int rgap = (int)(sl->grid.row_gap * sy + 0.5);
    int tpad = (int)(sl->grid.top_pad * sy + 0.5);
    int bpad = (int)(sl->grid.bottom_pad * sy + 0.5);
    int total_h = tpad + rows * item_h + (rows > 1 ? (rows - 1) * rgap : 0) + bpad;
    if (out_cols) *out_cols = cols;
    if (out_col_w) *out_col_w = col_w;
    if (out_total_h) *out_total_h = total_h;
}

static void draw_str_centered_fit(void *g, void *font, const char *txt, int cx, int y, int max_w, uint32_t rgb, int a)
{
    if (!txt || !txt[0]) return;
    char buf[64];
    snprintf(buf, sizeof(buf), "%s", txt);
    size_t n = strlen(buf);
    while (n > 3 && font_str_w(font, buf) > max_w) {
        n--;
        buf[n] = '\0';
        if (n >= 2) { buf[n - 1] = '.'; buf[n - 2] = '.'; }
    }
    int tw = font_str_w(font, buf);
    draw_str(g, font, buf, cx - tw / 2, y, rgb, a);
}

static const char *const k_rew_cat_names[5] = {
    "FROG SKINS",
    "VISUAL EFFECTS",
    "PROFILE TITLES",
    "CHALLENGE MUTATORS",
    "BONUS PERKS"
};

static void compute_reward_shelf_layout(const ZacScreenLayout *sl, int cw, int ch,
                                        RECT out_tiles[ZAC_REWARD_COUNT],
                                        int out_sec_y[5], int out_sec_cnt[5],
                                        int *out_total_h, RECT *out_scroll_vp, RECT *out_detail_rc)
{
    RECT vp;
    project_rect(&sl->viewport, sl->space_w, sl->space_h, cw, ch, &vp);
    double sx = (double)cw / (double)(sl->space_w > 0 ? sl->space_w : 640);
    double sy = (double)ch / (double)(sl->space_h > 0 ? sl->space_h : 480);

    int det_h = (int)(sl->shelf.detail_bar_h * sy + 0.5);
    int vp_h = (int)(vp.bottom - vp.top);
    if (det_h > vp_h / 2) det_h = vp_h / 2;
    if (det_h < 28) det_h = 28;

    RECT scroll_vp = { vp.left, vp.top, vp.right, vp.bottom - det_h };
    RECT detail_rc = { vp.left, vp.bottom - det_h, vp.right, vp.bottom };

    int x0 = (int)(sl->shelf.x * sx + 0.5);
    int avail_w = (int)(sl->shelf.w * sx + 0.5);
    int max_pr = (sl->shelf.max_per_row >= 2) ? sl->shelf.max_per_row : 6;
    int tgap = (int)(sl->shelf.tile_gap * sx + 0.5);
    int tw = (int)(sl->shelf.tile_w * sx + 0.5);
    int th = (int)(sl->shelf.tile_h * sy + 0.5);
    if (tw * max_pr + tgap * (max_pr - 1) > avail_w) {
        tw = (avail_w - tgap * (max_pr - 1)) / max_pr;
    }
    if (tw < 40) tw = 40;
    if (th < 44) th = 44;

    int hdr_h = (int)(sl->shelf.header_h * sy + 0.5);
    int sgap  = (int)(sl->shelf.section_gap * sy + 0.5);
    int tpad  = (int)(sl->shelf.top_pad * sy + 0.5);
    int bpad  = (int)(sl->shelf.bottom_pad * sy + 0.5);

    int cy_rel = tpad;
    for (int cat = 0; cat < 5; ++cat) {
        if (out_sec_y) out_sec_y[cat] = scroll_vp.top + cy_rel - g_scroll_y;
        cy_rel += hdr_h;
        int col = 0, rows_in_cat = 0, cnt = 0;
        for (int i = 0; i < ZAC_REWARD_COUNT; ++i) {
            if (k_rewards[i].cat != cat) continue;
            if (cnt == 0) rows_in_cat = 1;
            if (col >= max_pr) {
                col = 0;
                cy_rel += th + tgap;
                rows_in_cat++;
            }
            if (out_tiles) {
                int tx = x0 + col * (tw + tgap);
                int ty = scroll_vp.top + cy_rel - g_scroll_y;
                out_tiles[i] = (RECT){ tx, ty, tx + tw, ty + th };
            }
            col++;
            cnt++;
        }
        if (out_sec_cnt) out_sec_cnt[cat] = cnt;
        if (rows_in_cat > 0) cy_rel += th;
        if (cat < 4) cy_rel += sgap;
    }
    cy_rel += bpad;

    if (out_total_h) *out_total_h = cy_rel;
    if (out_scroll_vp) *out_scroll_vp = scroll_vp;
    if (out_detail_rc) *out_detail_rc = detail_rc;
}

static int get_card_default_idx(const ZacAchCard *card, const ZacSaveFile *sv)
{
    int best = 0;
    for (int p = 0; p < card->count; ++p) {
        if (sv->unlocked[card->members[p]]) best = p;
    }
    return best;
}

static int get_card_disp_idx(int c, const ZacAchCard *card, const ZacSaveFile *sv)
{
    if (c >= 0 && c < g_ach_card_count) {
        int peek = g_ach_card_peek[c];
        if (peek >= 0 && peek < card->count) return peek;
    }
    return get_card_default_idx(card, sv);
}

static void get_ach_card_arrow_rects(int ix, int iy, int col_w, int item_h, double u_s, double sy,
                                     RECT *out_prev, RECT *out_next, RECT *out_lbl)
{
    int bw = (int)(15.0 * u_s + 0.5); if (bw < 12) bw = 12;
    int bh = (int)(13.0 * u_s + 0.5); if (bh < 11) bh = 11;
    int gap = (int)(3.0 * u_s + 0.5); if (gap < 2) gap = 2;
    int lbl_w = (int)(26.0 * u_s + 0.5); if (lbl_w < 20) lbl_w = 20;
    int by = iy + item_h - bh - (int)(1.0 * sy + 0.5);
    RECT next_rc = { ix + col_w - bw - 2, by, ix + col_w - 2, by + bh };
    RECT lbl_rc  = { next_rc.left - gap - lbl_w, by, next_rc.left - gap, by + bh };
    RECT prev_rc = { lbl_rc.left - gap - bw, by, lbl_rc.left - gap, by + bh };
    if (out_prev) *out_prev = prev_rc;
    if (out_next) *out_next = next_rc;
    if (out_lbl)  *out_lbl  = lbl_rc;
}

static void draw_chevron_btn(void *g, const RECT *r, int dir_right, int enabled, int hovered)
{
    int bw = (int)(r->right - r->left), bh = (int)(r->bottom - r->top);
    uint32_t bg = !enabled ? 0x1C1F18u : (hovered ? 0x464B2Cu : 0x2A2F22u);
    uint32_t bd = !enabled ? 0x4A4E40u : (hovered ? 0xFFE278u : 0xB89C46u);
    uint32_t fg = !enabled ? 0x686C5Eu : (hovered ? 0xFFF2A8u : 0xE8D482u);
    fill_rgba(g, r->left, r->top, bw, bh, bg, enabled ? 235 : 180);
    fill_rgba(g, r->left, r->top, bw, 1, bd, 240);
    fill_rgba(g, r->left, r->bottom - 1, bw, 1, bd, 240);
    fill_rgba(g, r->left, r->top, 1, bh, bd, 240);
    fill_rgba(g, r->right - 1, r->top, 1, bh, bd, 240);
    int cx = (int)(r->left + bw / 2);
    int cy = (int)(r->top + bh / 2);
    int hh = bh / 4;
    if (hh < 2) hh = 2;
    for (int k = 0; k <= hh; ++k) {
        int px = dir_right ? (cx - hh / 2 + k) : (cx + hh / 2 - k);
        fill_rgba(g, px, cy - (hh - k), 1, 2 * (hh - k) + 1, fg, 255);
    }
}

static void draw_trophy_card_screen(void *g, void *app, const ZacScreenLayout *sl, int cw, int ch)
{
    (void)app;
    RECT card_rc, exp_rc;
    compute_trophy_card_rects(sl, cw, ch, &card_rc, &exp_rc);
    g_export_btn_rc = exp_rc;

    int cx0 = card_rc.left, cy0 = card_rc.top;
    int card_w = (int)(card_rc.right - card_rc.left);
    int card_h = (int)(card_rc.bottom - card_rc.top);
    if (card_w < 100 || card_h < 60) return;

    int mt = calc_mastery_tier();
    const ZacCardTheme *th = &k_card_theme[(mt >= 0 && mt <= 5) ? mt : 0];
    const ZacSaveFile *sv = cur_save();
    int unl = count_unlocked(), pts = count_points();
    int ti = (sv->equipped_title >= 0 && sv->equipped_title <= 5) ? sv->equipped_title : 0;
    const char *prof = g_cur_profile[0] ? g_cur_profile : "player";

    DWORD now = GetTickCount();
    float t_sec = (float)(now % 600000u) * 0.001f;
    float pulse = 0.5f + 0.5f * sinf(t_sec * 2.4f);

    /* Clipped interior animated background */
    int *clip = (int *)zhu_gfx_clip_rect(g);
    int saved_clip[4] = { 0, 0, cw, ch };
    int tx = 0, ty = 0;
    zhu_gfx_trans_xy(g, &tx, &ty);
    if (clip && !IsBadReadPtr(clip, 16u)) {
        memcpy(saved_clip, clip, sizeof(saved_clip));
        int vx1 = tx + cx0, vy1 = ty + cy0, vx2 = tx + card_rc.right, vy2 = ty + card_rc.bottom;
        int ix1 = (saved_clip[0] > vx1) ? saved_clip[0] : vx1;
        int iy1 = (saved_clip[1] > vy1) ? saved_clip[1] : vy1;
        int ix2 = (saved_clip[0] + saved_clip[2] < vx2) ? (saved_clip[0] + saved_clip[2]) : vx2;
        int iy2 = (saved_clip[1] + saved_clip[3] < vy2) ? (saved_clip[1] + saved_clip[3]) : vy2;
        if (ix2 > ix1 && iy2 > iy1) {
            clip[0] = ix1; clip[1] = iy1; clip[2] = ix2 - ix1; clip[3] = iy2 - iy1;
        }
    }

    /* Multi-band tier gradient */
    const int bands = 16;
    for (int b = 0; b < bands; ++b) {
        int by0 = cy0 + (b * card_h) / bands;
        int by1 = cy0 + ((b + 1) * card_h) / bands;
        uint32_t col = card_lerp_rgb(th->bg_top, th->bg_bot, (float)b / (float)(bands - 1));
        fill_rgba(g, cx0, by0, card_w, by1 - by0 + 1, col, 248);
    }

    /* Live additive aura behind statue crest & drifting tier sparkles */
    float sc_x = (float)card_w / 1200.0f;
    float sc_y = (float)card_h / 675.0f;
    if (zac_is_visual3d_enabled()) {
    float aura_cx = (float)cx0 + 205.0f * sc_x;
    float aura_cy = (float)cy0 + 295.0f * sc_y;
    if (g_img_vfx_bloom && g_img_vfx_mandala && g_fnDrawDstSrc && g_fnSetColorize) {
        draw_vfx_sprite_add(g, g_img_vfx_bloom, aura_cx, aura_cy,
                            (150.0f + 24.0f * pulse) * sc_x, th->glow, (int)(75 + 35 * pulse));
        draw_vfx_sprite_add(g, g_img_vfx_mandala, aura_cx, aura_cy,
                            (185.0f + 20.0f * pulse) * sc_x, th->accent, (int)(65 + 45 * pulse));
        draw_vfx_sprite_add(g, g_img_vfx_bloom, (float)cx0 + 980.0f * sc_x, (float)cy0 + 120.0f * sc_y,
                            180.0f * sc_x, th->accent2, (int)(26 + 18 * (1.0f - pulse)));
        if (g_fnSetColorize) g_fnSetColorize(g, 0);
        if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
    }

    for (int i = 0; i < 18; ++i) {
        float px = (float)((i * 197 + mt * 41) % 1000) * 0.001f;
        float py_base = (float)((i * 131 + mt * 29) % 1000) * 0.001f;
        float py = fmodf(py_base - t_sec * (0.045f + (float)(i & 3) * 0.015f) + 10.0f, 1.0f);
        float tw = 0.5f + 0.5f * sinf(t_sec * (2.6f + (float)(i % 5) * 0.5f) + (float)i * 1.7f);
        int sx = cx0 + 16 + (int)(px * (float)(card_w - 32));
        int sy = cy0 + 16 + (int)(py * (float)(card_h - 32));
        draw_vfx_star4_glint(g, (float)sx, (float)sy, (i % 3 == 0) ? 3 : 2,
                             (i & 1) ? th->accent : th->accent2, (int)(45.0f + tw * 165.0f));
    }

    /* Periodic diagonal metallic sheen sweep across the card */
    float sweep = fmodf(t_sec * 0.24f, 1.6f) - 0.3f;
    if (sweep > -0.25f && sweep < 1.25f) {
        int band_w = card_w / 14;
        if (band_w < 12) band_w = 12;
        for (int s = 0; s < 16; ++s) {
            int sy0 = cy0 + (s * card_h) / 16;
            int sh  = (card_h + 15) / 16;
            int sx0 = cx0 + (int)((sweep - (float)s * 0.018f) * (float)card_w);
            fill_rgba(g, sx0, sy0, band_w, sh, th->accent, 18);
            fill_rgba(g, sx0 + band_w / 3, sy0, band_w / 3, sh, 0xFFFFFFu, 22);
        }
    }
    }

    /* Restore clip after animated sheen */
    if (clip && !IsBadReadPtr(clip, 16u)) {
        memcpy(clip, saved_clip, sizeof(saved_clip));
    }

    /* Double carved Aztec border + corner squares */
    fill_rgba(g, cx0, cy0, card_w, 3, th->border_outer, 255);
    fill_rgba(g, cx0, card_rc.bottom - 3, card_w, 3, th->border_outer, 255);
    fill_rgba(g, cx0, cy0, 3, card_h, th->border_outer, 255);
    fill_rgba(g, card_rc.right - 3, cy0, 3, card_h, th->border_outer, 255);
    fill_rgba(g, cx0 + 5, cy0 + 5, card_w - 10, 1, th->accent, 235);
    fill_rgba(g, cx0 + 5, card_rc.bottom - 6, card_w - 10, 1, th->accent, 235);
    fill_rgba(g, cx0 + 5, cy0 + 5, 1, card_h - 10, th->accent, 235);
    fill_rgba(g, card_rc.right - 6, cy0 + 5, 1, card_h - 10, th->accent, 235);
    const int cs = 8;
    fill_rgba(g, cx0, cy0, cs, cs, th->accent, 255);
    fill_rgba(g, card_rc.right - cs, cy0, cs, cs, th->accent, 255);
    fill_rgba(g, cx0, card_rc.bottom - cs, cs, cs, th->accent, 255);
    fill_rgba(g, card_rc.right - cs, card_rc.bottom - cs, cs, cs, th->accent, 255);

    /* Genuine Cancun fonts inside the live Trophy Card */
    void *fFloat = pick_font(g_ppFontFloat);
    if (!fFloat) fFloat = pick_font(g_ppFont12);
    void *f12 = pick_font(g_ppFont12);
    void *f10 = pick_font(g_ppFont10);
    void *f8  = pick_font(g_ppFont8);

    /* Left column: Clean grassless Trophy Statue hero-centered + Mastery Rank label */
    {
        void *timg = (g_img_card_trophies && zhu_img_width(g_img_card_trophies) >= 6 &&
                      zhu_img_height(g_img_card_trophies) >= 1) ? g_img_card_trophies : g_img_trophies;
        if (timg && zhu_img_width(timg) >= 6 && zhu_img_height(timg) >= 1) {
            int is_6x1 = (timg == g_img_card_trophies);
            int sw = zhu_img_width(timg) / 6;
            int sh = is_6x1 ? zhu_img_height(timg) : (zhu_img_height(timg) / 3);
            int dh = (int)(375.0f * sc_y + 0.5f);
            int dw = (sh > 0) ? (int)((float)dh * (float)sw / (float)sh + 0.5f) : (int)(250.0f * sc_x + 0.5f);
            int dx = cx0 + (int)(205.0f * sc_x + 0.5f) - dw / 2;
            int dy = cy0 + (int)(102.0f * sc_y + 0.5f);
            draw_img_stretch(g, timg, dx, dy, dw, dh, mt * sw, 0, sw, sh);
        }
        int rl_x = cx0 + (int)(125.0f * sc_x + 0.5f);
        int rl_y = cy0 + (int)(496.0f * sc_y + 0.5f);
        int rl_w = (int)(160.0f * sc_x + 0.5f);
        fill_rgba(g, rl_x, rl_y, rl_w, 2, th->accent, 215);
        int mr_tw = font_str_w(f12, k_tier_names[mt]);
        draw_str(g, f12, k_tier_names[mt], cx0 + (int)(205.0f * sc_x + 0.5f) - mr_tw / 2,
                 cy0 + (int)(528.0f * sc_y + 0.5f), th->accent, 250);
    }

    /* Right column: Cancun Header, Player/Rank/Title/Stats, Top 8 Icons, Shimmering Mastery Bar */
    int rx = cx0 + (int)(368.0f * sc_x + 0.5f);
    int rw_avail = (int)(card_rc.right - rx) - (int)(36.0f * sc_x + 0.5f);

    draw_str(g, fFloat, "ZUCOMPLELUXE TROPHY CARD", rx + 1, cy0 + (int)(74.0f * sc_y) + 1, 0x080A06u, 230);
    draw_str(g, fFloat, "ZUCOMPLELUXE TROPHY CARD", rx, cy0 + (int)(74.0f * sc_y), th->accent, 255);
    fill_rgba(g, rx, cy0 + (int)(92.0f * sc_y), rw_avail, 2, th->accent, 225);

    char line[160];
    snprintf(line, sizeof(line), "PLAYER: %s  -  %s", prof, k_tier_names[mt]);
    draw_str(g, f12, line, rx + 1, cy0 + (int)(146.0f * sc_y) + 1, 0x080A06u, 220);
    draw_str(g, f12, line, rx, cy0 + (int)(146.0f * sc_y), 0xF8F9F0u, 255);

    snprintf(line, sizeof(line), "ACHIEVEMENTS: %d / %d (%d%%)   PTS: %d / %d",
             unl, ZAC_TOTAL_ACHIEVEMENTS, (unl * 100) / ZAC_TOTAL_ACHIEVEMENTS, pts, ZAC_MAX_POINTS);
    draw_str(g, f10, line, rx, cy0 + (int)(196.0f * sc_y), 0xA8F698u, 250);

    snprintf(line, sizeof(line), "TITLE: %s", k_card_title_names[ti]);
    draw_str(g, f8, line, rx, cy0 + (int)(236.0f * sc_y), 0x86ECFFu, 245);

    draw_str(g, f10, "FEATURED TROPHIES", rx, cy0 + (int)(294.0f * sc_y), th->accent, 245);
    fill_rgba(g, rx, cy0 + (int)(306.0f * sc_y), rw_avail, 1, th->border_inner, 200);

    int top8[8];
    collect_top8_achievements(sv, top8);
    int gap = (int)(8.0f * sc_x + 0.5f);
    if (gap < 3) gap = 3;
    int tsz = (rw_avail - gap * 7) / 8;
    if (tsz > (int)(82.0f * sc_y)) tsz = (int)(82.0f * sc_y);
    if (tsz < 18) tsz = 18;
    int row_y = cy0 + (int)(324.0f * sc_y + 0.5f);
    for (int i = 0; i < 8; ++i) {
        int ix = rx + i * (tsz + gap);
        fill_rgba(g, ix, row_y, tsz, tsz, 0x10130Eu, 225);
        int idx = top8[i];
        if (idx >= 0) {
            int slot = k_ach_defs[idx].slot;
            int sc = slot % 8, sr = slot / 8;
            if (g_img_icons40) {
                int icw = zhu_img_width(g_img_icons40) / 8, ich = zhu_img_height(g_img_icons40) / 6;
                draw_img_stretch(g, g_img_icons40, ix + 2, row_y + 2, tsz - 4, tsz - 4, sc * icw, sr * ich, icw, ich);
            }
            if (g_img_frames44) {
                int fcw = zhu_img_width(g_img_frames44) / 6, fch = zhu_img_height(g_img_frames44);
                draw_img_stretch(g, g_img_frames44, ix, row_y, tsz, tsz, k_ach_defs[idx].tier * fcw, 0, fcw, fch);
            }
        } else {
            fill_rgba(g, ix, row_y, tsz, 1, 0x4A5042u, 200);
            fill_rgba(g, ix, row_y + tsz - 1, tsz, 1, 0x4A5042u, 200);
            fill_rgba(g, ix, row_y, 1, tsz, 0x4A5042u, 200);
            fill_rgba(g, ix + tsz - 1, row_y, 1, tsz, 0x4A5042u, 200);
        }
    }

    /* Shimmering Mastery progress bar + 5 tier pips */
    int pbx = rx, pby = cy0 + (int)(456.0f * sc_y + 0.5f);
    int pbw = rw_avail, pbh = (int)(44.0f * sc_y + 0.5f);
    if (pbh < 18) pbh = 18;
    fill_rgba(g, pbx, pby, pbw, pbh, 0x10130Eu, 240);
    fill_rgba(g, pbx, pby, pbw, 1, th->accent, 235);
    fill_rgba(g, pbx, pby + pbh - 1, pbw, 1, th->accent, 235);
    fill_rgba(g, pbx, pby, 1, pbh, th->accent, 235);
    fill_rgba(g, pbx + pbw - 1, pby, 1, pbh, th->accent, 235);
    int fw = (int)((double)(pbw - 4) * unl / (double)ZAC_TOTAL_ACHIEVEMENTS);
    if (fw > 0) {
        fill_rgba(g, pbx + 2, pby + 2, fw, pbh - 4, th->border_outer, 245);
        fill_rgba(g, pbx + 2, pby + 2, fw, (pbh - 4) / 3, 0xFFF8D6u, 110);
        int shim_x = pbx + 2 + (int)(fmodf(t_sec * 0.45f, 1.0f) * (float)fw);
        int sw_b = 18;
        if (shim_x + sw_b > pbx + 2 + fw) sw_b = (pbx + 2 + fw) - shim_x;
        if (sw_b > 1) fill_rgba(g, shim_x, pby + 2, sw_b, pbh - 4, 0xFFFFFFu, 75);
    }
    snprintf(line, sizeof(line), "%d / %d  -  %s", unl, ZAC_TOTAL_ACHIEVEMENTS, k_tier_names[mt]);
    int ltw = font_str_w(f10, line);
    draw_str(g, f10, line, pbx + (pbw - ltw) / 2, pby + (pbh + font_height(f10)) / 2 - 2, 0xFFF8DCu, 255);

    int pip_y = pby + pbh + (int)(18.0f * sc_y + 0.5f);
    int pip_w = (rw_avail - 4 * 8) / 5;
    for (int p = 1; p <= 5; ++p) {
        int px = rx + (p - 1) * (pip_w + 8);
        fill_rgba(g, px, pip_y, pip_w, 6, (mt >= p) ? k_tier_rgb[p] : 0x363A30u, 245);
        int ntw = font_str_w(f8, k_tier_names[p]);
        draw_str(g, f8, k_tier_names[p], px + (pip_w - ntw) / 2, pip_y + 18, (mt >= p) ? k_tier_rgb[p] : 0x7A7E70u, 240);
    }

    /* Sculpted interactive EXPORT TO... button centered beneath the card */
    int bw = (int)(exp_rc.right - exp_rc.left);
    int bh = (int)(exp_rc.bottom - exp_rc.top);
    int press_dy = (g_export_btn_state == 2) ? 1 : 0;
    uint32_t btn_bg = (g_export_btn_state == 2) ? 0x20341Au : ((g_export_btn_state == 1) ? 0x2A3B20u : 0x1B2416u);
    uint32_t btn_bd = (g_export_btn_state == 1) ? 0xFFE878u : ((g_export_btn_state == 2) ? 0x82EC7Au : 0xD6B242u);
    fill_rgba(g, exp_rc.left, exp_rc.top + press_dy, bw, bh, btn_bg, 248);
    fill_rgba(g, exp_rc.left, exp_rc.top + press_dy, bw, 2, btn_bd, 255);
    fill_rgba(g, exp_rc.left, exp_rc.bottom - 2 + press_dy, bw, 2, btn_bd, 255);
    fill_rgba(g, exp_rc.left, exp_rc.top + press_dy, 2, bh, btn_bd, 255);
    fill_rgba(g, exp_rc.right - 2, exp_rc.top + press_dy, 2, bh, btn_bd, 255);
    const char *elbl = "EXPORT TO... (JPG)";
    int etw = font_str_w(f10, elbl);
    int efh = font_height(f10);
    int etx = exp_rc.left + (bw - etw) / 2;
    int ety = exp_rc.top + press_dy + (bh + efh) / 2 - 2;
    draw_str(g, f10, elbl, etx + 1, ety + 1, 0x080A06u, 225);
    draw_str(g, f10, elbl, etx, ety, (g_export_btn_state == 1) ? 0xFFF6C2u : 0xFFE278u, 255);

    /* Compact status confirmation line below EXPORT TO... button */
    if (g_status_banner_until > now && g_status_banner[0]) {
        char sline[260];
        snprintf(sline, sizeof(sline), "%s  %s", g_status_banner, g_status_sub);
        int stw = font_str_w(f8, sline);
        int sx_s = (cw - stw) / 2;
        if (sx_s < 16) sx_s = 16;
        draw_str(g, f8, sline, sx_s, exp_rc.bottom + 15, g_status_banner_ok ? 0x98FF8Au : 0xFF9696u, 255);
    }
}

static void draw_modal_screen(void *g, void *app)
{
    int W, H, cw, ch, xo, yo;
    get_screen_metrics(app, &W, &H, &cw, &ch, &xo, &yo);
    const ZacScreenLayout *sl = (g_modal_mode == ZAC_MODAL_REWARDS || g_modal_mode == ZAC_MODAL_CARD) ? &g_lay.rew : &g_lay.ach;
    double sx = (double)cw / (double)(sl->space_w > 0 ? sl->space_w : 640);
    double sy = (double)ch / (double)(sl->space_h > 0 ? sl->space_h : 480);

    /* 1. Background */
    void *bg = (g_modal_mode == ZAC_MODAL_REWARDS || g_modal_mode == ZAC_MODAL_CARD) ? g_img_rew_bg : g_img_ach_bg;
    if (bg && zhu_img_width(bg) > 0 && zhu_img_height(bg) > 0) {
        draw_img_stretch(g, bg, 0, 0, cw, ch, 0, 0, zhu_img_width(bg), zhu_img_height(bg));
    } else {
        fill_rgba(g, 0, 0, cw, ch, 0x26291Eu, 255);
    }

    /* 2. Compute scroll bounds from dynamic layout.xml */
    RECT vp;
    project_rect(&sl->viewport, sl->space_w, sl->space_h, cw, ch, &vp);
    int *clip = (int *)zhu_gfx_clip_rect(g);
    if (!clip || IsBadReadPtr(clip, 16u)) return;
    int saved_clip[4] = { clip[0], clip[1], clip[2], clip[3] };
    int tx = 0, ty = 0;
    zhu_gfx_trans_xy(g, &tx, &ty);
    double u_s = (sx < sy) ? sx : sy;
    void *f10 = pick_font(g_ppFont10);
    const ZacSaveFile *sv = cur_save();

    if (g_modal_mode == ZAC_MODAL_CARD) {
        draw_trophy_card_screen(g, app, sl, cw, ch);
    } else if (g_modal_mode == ZAC_MODAL_ACHIEVEMENTS) {
        build_ach_card_list();
        int cols = 2, col_w = 260, total_h = 0;
        compute_ach_grid_metrics(sl, cw, ch, &cols, &col_w, &total_h);
        int vh = (int)(vp.bottom - vp.top);
        g_max_scroll_y = (total_h > vh) ? (total_h - vh) : 0;
        if (g_scroll_y < 0) g_scroll_y = 0;
        if (g_scroll_y > g_max_scroll_y) g_scroll_y = g_max_scroll_y;

        int vx1 = tx + vp.left, vy1 = ty + vp.top, vx2 = tx + vp.right, vy2 = ty + vp.bottom;
        int cx1 = (saved_clip[0] > vx1) ? saved_clip[0] : vx1;
        int cy1 = (saved_clip[1] > vy1) ? saved_clip[1] : vy1;
        int cx2 = (saved_clip[0] + saved_clip[2] < vx2) ? (saved_clip[0] + saved_clip[2]) : vx2;
        int cy2 = (saved_clip[1] + saved_clip[3] < vy2) ? (saved_clip[1] + saved_clip[3]) : vy2;
        if (cx2 > cx1 && cy2 > cy1) {
            clip[0] = cx1; clip[1] = cy1; clip[2] = cx2 - cx1; clip[3] = cy2 - cy1;

            int gx0   = (int)(sl->grid.x * sx + 0.5);
            int cg    = (int)(sl->grid.col_gap * sx + 0.5);
            int tpad  = (int)(sl->grid.top_pad * sy + 0.5);
            int rgap  = (int)(sl->grid.row_gap * sy + 0.5);
            int item_h = (int)(sl->grid.item_h * sy + 0.5);
            int ic_sz = (int)(sl->grid.icon_size * u_s + 0.5);
            int fr_sz = (int)(sl->grid.frame_size * u_s + 0.5);
            int pip_sz = (int)(sl->grid.pip_size * u_s + 0.5);
            int pip_gp = (int)(sl->grid.pip_gap * u_s + 0.5);
            int pip_oy = (int)(sl->grid.pip_offset_y * u_s + 0.5);
            int txt_ox = (int)(sl->grid.text_offset_x * sx + 0.5);
            int t_dy   = (int)(sl->grid.title_dy * sy + 0.5);
            int d1_dy  = (int)(sl->grid.desc1_dy * sy + 0.5);
            int d2_dy  = (int)(sl->grid.desc2_dy * sy + 0.5);
            int bd_dy  = (int)(sl->grid.badge_dy * sy + 0.5);
            int div_dy = (int)(sl->grid.divider_dy * sy + 0.5);

            int count = g_ach_card_count;
            for (int c = 0; c < count; ++c) {
                int row = c / cols, col = c % cols;
                int ix = gx0 + col * (col_w + cg);
                int iy = vp.top + tpad + row * (item_h + rgap) - g_scroll_y;
                if (iy + item_h < vp.top - 8 || iy > vp.bottom + 8) continue;

                const ZacAchCard *card = &g_ach_cards[c];
                if (c == g_hover_item) {
                    fill_rgba(g, ix - 4, iy - 3, col_w + 8, item_h + 6, 0xD8B44Cu, card->count > 1 ? 52 : 36);
                }

                int cur_p = get_card_disp_idx(c, card, sv);
                int disp_m = card->members[cur_p];
                const ZacAchDef *ad = &k_ach_defs[disp_m];
                int card_unl = sv->unlocked[disp_m] ? 1 : 0;
                int f_tier = card_unl ? ad->tier : 0;

                int ic_x = ix + (fr_sz - ic_sz) / 2;
                int ic_y = iy + (fr_sz - ic_sz) / 2;
                int s_col = ad->slot % 8, s_row = ad->slot / 8;
                void *atl = card_unl ? g_img_icons40 : g_img_icons_lock;
                if (atl) {
                    int icw = zhu_img_width(atl) / 8, ich = zhu_img_height(atl) / 6;
                    draw_img_stretch(g, atl, ic_x, ic_y, ic_sz, ic_sz, s_col * icw, s_row * ich, icw, ich);
                }
                if (g_img_frames44) {
                    int fcw = zhu_img_width(g_img_frames44) / 6, fch = zhu_img_height(g_img_frames44);
                    draw_img_stretch(g, g_img_frames44, ix, iy, fr_sz, fr_sz, f_tier * fcw, 0, fcw, fch);
                }

                /* Tiered pip indicator underneath icon frame (only for multi-tier chains) */
                if (card->count > 1 && g_img_pips8) {
                    int pw_tot = card->count * pip_sz + (card->count - 1) * pip_gp;
                    int px0 = ix + (fr_sz - pw_tot) / 2;
                    int py0 = iy + fr_sz + pip_oy;
                    int pcw = zhu_img_width(g_img_pips8) / 6, pch = zhu_img_height(g_img_pips8);
                    for (int p = 0; p < card->count; ++p) {
                        int m = card->members[p];
                        int pt = sv->unlocked[m] ? k_ach_defs[m].tier : 0;
                        draw_img_stretch(g, g_img_pips8, px0 + p * (pip_sz + pip_gp), py0, pip_sz, pip_sz, pt * pcw, 0, pcw, pch);
                    }
                }

                int text_x = ix + txt_ox;
                int max_tw = col_w - txt_ox - 2;
                char l1[96], l2[96];
                uint32_t ttl_col = card_unl ? k_tier_rgb[f_tier > 0 ? f_tier : ad->tier] : 0xB8C0B0u;
                draw_str(g, f10, ad->title, text_x + 1, iy + 13 + t_dy + 1, 0x0A0C08u, 220);
                draw_str(g, f10, ad->title, text_x, iy + 13 + t_dy, ttl_col, 255);
                int nl = wrap_2lines(f10, ad->desc, max_tw, l1, l2);
                draw_str(g, f10, l1, text_x, iy + 12 + d1_dy, card_unl ? 0xECE8D8u : 0x9CA294u, 240);
                if (nl > 1 && l2[0]) {
                    draw_str(g, f10, l2, text_x, iy + 12 + d2_dy, card_unl ? 0xECE8D8u : 0x9CA294u, 240);
                }

                void *f8 = pick_font(g_ppFont8);
                int show_arrows = (c == g_hover_item && card->count > 1);
                char btxt[64];
                uint32_t bcol;
                if (card->count == 1) {
                    snprintf(btxt, sizeof(btxt), "%s  +%d PTS%s", k_tier_names[ad->tier], k_tier_pts[ad->tier],
                             (ad->fg_only && !card_unl) ? " [FULL]" : (card_unl ? " [OK]" : ""));
                    bcol = card_unl ? 0x98EC8Au : 0x8A8E7Eu;
                } else if (show_arrows) {
                    snprintf(btxt, sizeof(btxt), "%s  +%d PTS%s", k_tier_names[ad->tier], k_tier_pts[ad->tier],
                             card_unl ? " [OK]" : "");
                    bcol = card_unl ? 0x98EC8Au : 0xB8BCA8u;
                } else {
                    snprintf(btxt, sizeof(btxt), "%s  +%d PTS%s  [%d/%d]",
                             k_tier_names[ad->tier], k_tier_pts[ad->tier],
                             card_unl ? " [OK]" : "", cur_p + 1, card->count);
                    bcol = card_unl ? 0x98EC8Au : 0x8A8E7Eu;
                }
                int b_y = iy + 10 + bd_dy;
                draw_str(g, f8, btxt, text_x, b_y, bcol, 245);

                if (show_arrows) {
                    RECT prev_rc, next_rc, lbl_rc;
                    get_ach_card_arrow_rects(ix, iy, col_w, item_h, u_s, sy, &prev_rc, &next_rc, &lbl_rc);
                    draw_chevron_btn(g, &prev_rc, 0, cur_p > 0, g_hover_arrow == -1);
                    draw_chevron_btn(g, &next_rc, 1, cur_p + 1 < card->count, g_hover_arrow == 1);
                    char ptxt[16];
                    snprintf(ptxt, sizeof(ptxt), "%d/%d", cur_p + 1, card->count);
                    int ptw = font_str_w(f8, ptxt);
                    int pfh = font_height(f8);
                    int lx_p = lbl_rc.left + ((int)(lbl_rc.right - lbl_rc.left) - ptw) / 2;
                    int ly_p = lbl_rc.top + ((int)(lbl_rc.bottom - lbl_rc.top) + pfh) / 2 - 2;
                    draw_str(g, f8, ptxt, lx_p, ly_p, 0xF4D87Eu, 255);
                }

                if (row + 1 < (count + cols - 1) / cols) {
                    fill_rgba(g, ix, iy + item_h + div_dy, col_w, 1, 0x565A48u, 110);
                }
            }

            draw_scrollbar(g, sl, cw, ch, NULL);
        }
    } else {
        /* REWARDS: Horizontal category shelves + pinned bottom detail / confirmation bar */
        RECT tiles[ZAC_REWARD_COUNT];
        int sec_y[5] = {0}, sec_cnt[5] = {0}, total_h = 0;
        RECT scroll_vp, detail_rc;
        compute_reward_shelf_layout(sl, cw, ch, tiles, sec_y, sec_cnt, &total_h, &scroll_vp, &detail_rc);
        int svh = (int)(scroll_vp.bottom - scroll_vp.top);
        g_max_scroll_y = (total_h > svh) ? (total_h - svh) : 0;
        if (g_scroll_y < 0) g_scroll_y = 0;
        if (g_scroll_y > g_max_scroll_y) g_scroll_y = g_max_scroll_y;
        compute_reward_shelf_layout(sl, cw, ch, tiles, sec_y, sec_cnt, &total_h, &scroll_vp, &detail_rc);

        int svx1 = tx + scroll_vp.left, svy1 = ty + scroll_vp.top, svx2 = tx + scroll_vp.right, svy2 = ty + scroll_vp.bottom;
        int scx1 = (saved_clip[0] > svx1) ? saved_clip[0] : svx1;
        int scy1 = (saved_clip[1] > svy1) ? saved_clip[1] : svy1;
        int scx2 = (saved_clip[0] + saved_clip[2] < svx2) ? (saved_clip[0] + saved_clip[2]) : svx2;
        int scy2 = (saved_clip[1] + saved_clip[3] < svy2) ? (saved_clip[1] + saved_clip[3]) : svy2;

        if (scx2 > scx1 && scy2 > scy1) {
            clip[0] = scx1; clip[1] = scy1; clip[2] = scx2 - scx1; clip[3] = scy2 - scy1;

            int sx0   = (int)(sl->shelf.x * sx + 0.5);
            int sw_tot = (int)(sl->shelf.w * sx + 0.5);
            int hdr_h = (int)(sl->shelf.header_h * sy + 0.5);
            int ic_sz = (int)(sl->shelf.icon_size * u_s + 0.5);
            int fr_sz = (int)(sl->shelf.frame_size * u_s + 0.5);

            for (int cat = 0; cat < 5; ++cat) {
                int hy = sec_y[cat];
                if (hy + hdr_h < scroll_vp.top - 4 || hy > scroll_vp.bottom + 4) continue;
                int cat_unl = 0;
                for (int i = 0; i < ZAC_REWARD_COUNT; ++i) {
                    if (k_rewards[i].cat == cat && is_reward_unlocked(i)) cat_unl++;
                }
                char hcnt[32];
                snprintf(hcnt, sizeof(hcnt), "%d / %d", cat_unl, sec_cnt[cat]);
                int baseline = hy + hdr_h - (int)(5.0 * sy + 0.5);
                draw_str(g, f10, k_rew_cat_names[cat], sx0 + 1, baseline + 1, 0x0A0C08u, 220);
                draw_str(g, f10, k_rew_cat_names[cat], sx0, baseline, 0xF4D87Eu, 255);
                int cw_txt = font_str_w(f10, hcnt);
                draw_str(g, f10, hcnt, sx0 + sw_tot - cw_txt, baseline, 0xC8D0B8u, 240);
                fill_rgba(g, sx0, hy + hdr_h - 2, sw_tot, 1, 0x7A7448u, 190);
            }

            for (int i = 0; i < ZAC_REWARD_COUNT; ++i) {
                RECT tr = tiles[i];
                if (tr.bottom < scroll_vp.top - 6 || tr.top > scroll_vp.bottom + 6) continue;
                int tw = (int)(tr.right - tr.left);
                int th = (int)(tr.bottom - tr.top);
                const ZacRewardDef *rw = &k_rewards[i];
                int unl = is_reward_unlocked(i);
                int eq = 0;
                if (rw->cat == REW_CAT_SKIN) eq = (sv->equipped_skin == rw->val);
                else if (rw->cat == REW_CAT_TITLE) eq = (sv->equipped_title == rw->val);
                else if (rw->cat == REW_CAT_MUTATOR) eq = ((sv->mutator_mask & (uint32_t)rw->val) != 0);
                else if (rw->cat == REW_CAT_VFX) eq = ((sv->equipped_vfx & rw->val) != 0);
                else if (rw->cat == REW_CAT_PERK) eq = ((sv->perk_mask & (uint32_t)rw->val) != 0);
                int hv = (i == g_hover_item);
                int sel = (i == g_selected_reward);

                uint32_t bg_col = eq ? 0x1E2A2Cu : (hv ? 0x282E20u : 0x191E15u);
                uint32_t bd_col = eq ? 0x64E8FFu : (hv ? 0xE8C456u : (sel ? 0xB89C46u : (unl ? 0x4C5240u : 0x30342Au)));
                fill_rgba(g, tr.left, tr.top, tw, th, bg_col, 225);
                fill_rgba(g, tr.left, tr.top, tw, 2, bd_col, 245);
                fill_rgba(g, tr.left, tr.bottom - 2, tw, 2, bd_col, 245);
                fill_rgba(g, tr.left, tr.top, 2, th, bd_col, 245);
                fill_rgba(g, tr.right - 2, tr.top, 2, th, bd_col, 245);

                int fx = tr.left + (tw - fr_sz) / 2;
                int fy = tr.top + (int)(4.0 * sy + 0.5);
                void *atl = unl ? g_img_rew_icons40 : g_img_rew_icons_lock;
                if (atl) {
                    int s_col = rw->icon_slot % 6, s_row = rw->icon_slot / 6;
                    int rcw = zhu_img_width(atl) / 6, rch = zhu_img_height(atl) / 4;
                    draw_img_stretch(g, atl, fx + (fr_sz - ic_sz) / 2, fy + (fr_sz - ic_sz) / 2, ic_sz, ic_sz,
                                     s_col * rcw, s_row * rch, rcw, rch);
                }
                if (g_img_frames44) {
                    int fcw = zhu_img_width(g_img_frames44) / 6, fch = zhu_img_height(g_img_frames44);
                    draw_img_stretch(g, g_img_frames44, fx, fy, fr_sz, fr_sz, unl ? rw->tier * fcw : 0, 0, fcw, fch);
                }

                int cx = tr.left + tw / 2;
                int nm_y = fy + fr_sz + (int)(11.0 * sy + 0.5);
                int st_y = nm_y + (int)(12.0 * sy + 0.5);
                if (st_y > tr.bottom - 3) st_y = tr.bottom - 3;
                uint32_t nm_col = eq ? 0xFFE46Au : (unl ? 0xECEEDEu : 0x9CA294u);
                draw_str_centered_fit(g, f10, rw->short_name, cx, nm_y, tw - 6, nm_col, 255);

                const char *st_txt = eq ? "EQUIPPED" : (unl ? "UNLOCKED" : "LOCKED");
                uint32_t st_col = eq ? 0x7CE8FFu : (unl ? 0x98EC8Au : 0x8A8E7Eu);
                draw_str_centered_fit(g, f10, st_txt, cx, st_y, tw - 6, st_col, 245);
            }

            draw_scrollbar(g, sl, cw, ch, &scroll_vp);
        }

        /* Pinned bottom detail / status confirmation bar (clipped to full viewport inside gold frame) */
        int vx1 = tx + vp.left, vy1 = ty + vp.top, vx2 = tx + vp.right, vy2 = ty + vp.bottom;
        int cx1 = (saved_clip[0] > vx1) ? saved_clip[0] : vx1;
        int cy1 = (saved_clip[1] > vy1) ? saved_clip[1] : vy1;
        int cx2 = (saved_clip[0] + saved_clip[2] < vx2) ? (saved_clip[0] + saved_clip[2]) : vx2;
        int cy2 = (saved_clip[1] + saved_clip[3] < vy2) ? (saved_clip[1] + saved_clip[3]) : vy2;
        if (cx2 > cx1 && cy2 > cy1) {
            clip[0] = cx1; clip[1] = cy1; clip[2] = cx2 - cx1; clip[3] = cy2 - cy1;
            int dw = (int)(detail_rc.right - detail_rc.left);
            int dh = (int)(detail_rc.bottom - detail_rc.top);
            int pad_x = (int)(16.0 * sx + 0.5);
            int l1_y = detail_rc.top + (int)(20.0 * sy + 0.5);
            int l2_y = detail_rc.top + (int)(38.0 * sy + 0.5);
            DWORD now = GetTickCount();
            if (g_status_banner_until > now && g_status_banner[0]) {
                uint32_t bg_b = g_status_banner_ok ? 0x162A18u : 0x301818u;
                uint32_t bd_b = g_status_banner_ok ? 0x82EC7Au : 0xF06868u;
                fill_rgba(g, detail_rc.left, detail_rc.top, dw, dh, bg_b, 245);
                fill_rgba(g, detail_rc.left, detail_rc.top, dw, 2, bd_b, 255);
                draw_str(g, f10, g_status_banner, detail_rc.left + pad_x, l1_y, g_status_banner_ok ? 0xA8FF9Au : 0xFF9696u, 255);
                draw_str(g, f10, g_status_sub,    detail_rc.left + pad_x, l2_y, 0xECEEDEu, 245);
            } else {
                fill_rgba(g, detail_rc.left, detail_rc.top, dw, dh, 0x141812u, 242);
                fill_rgba(g, detail_rc.left, detail_rc.top, dw, 1, 0xC6A246u, 240);
                int idx = (g_hover_item >= 0 && g_hover_item < ZAC_REWARD_COUNT) ? g_hover_item : g_selected_reward;
                if (idx < 0 || idx >= ZAC_REWARD_COUNT) idx = 0;
                const ZacRewardDef *rw = &k_rewards[idx];
                int unl = is_reward_unlocked(idx);
                int eq = 0;
                if (rw->cat == REW_CAT_SKIN) eq = (sv->equipped_skin == rw->val);
                else if (rw->cat == REW_CAT_TITLE) eq = (sv->equipped_title == rw->val);
                else if (rw->cat == REW_CAT_MUTATOR) eq = ((sv->mutator_mask & (uint32_t)rw->val) != 0);
                else if (rw->cat == REW_CAT_VFX) eq = ((sv->equipped_vfx & rw->val) != 0);
                else if (rw->cat == REW_CAT_PERK) eq = ((sv->perk_mask & (uint32_t)rw->val) != 0);
                const char *badge = eq ? "[EQUIPPED - CLICK TO OFF]"
                                  : (unl ? "[UNLOCKED - CLICK TO EQUIP]" : "[LOCKED]");
                uint32_t bcol = eq ? 0x7CE8FFu : (unl ? 0x98EC8Au : 0x8A8E7Eu);
                int bw_txt = font_str_w(f10, badge);
                draw_str(g, f10, rw->title, detail_rc.left + pad_x, l1_y, eq ? 0xFFE46Au : (unl ? k_tier_rgb[rw->tier] : 0xC0C4B4u), 255);
                draw_str(g, f10, badge, detail_rc.right - pad_x - bw_txt, l1_y, bcol, 255);
                char desc_line[160];
                if (unl) snprintf(desc_line, sizeof(desc_line), "%s", rw->desc);
                else snprintf(desc_line, sizeof(desc_line), "UNLOCK: %s", rw->unlock_hint);
                draw_str(g, f10, desc_line, detail_rc.left + pad_x, l2_y, 0xE2E4D4u, 240);
            }
        }
    }
    clip[0] = saved_clip[0]; clip[1] = saved_clip[1]; clip[2] = saved_clip[2]; clip[3] = saved_clip[3];

    /* 4. Single-asset outer frame masking using ach_screen_bg.jpg directly (no separate overlay file) */
    if (sl->content_mask_enabled && g_img_ach_bg &&
        zhu_img_width(g_img_ach_bg) > 0 && zhu_img_height(g_img_ach_bg) > 0) {
        int bgw = zhu_img_width(g_img_ach_bg), bgh = zhu_img_height(g_img_ach_bg);
        int l = vp.left, t = vp.top, r = vp.right, b = vp.bottom;
        if (l < 0) l = 0; if (t < 0) t = 0; if (r > cw) r = cw; if (b > ch) b = ch;
        int sl_l = (l * bgw) / cw, sl_t = (t * bgh) / ch;
        int sl_r = (r * bgw) / cw, sl_b = (b * bgh) / ch;
        if (t > 0 && sl_t > 0)
            draw_img_stretch(g, g_img_ach_bg, 0, 0, cw, t, 0, 0, bgw, sl_t);
        if (b < ch && sl_b < bgh)
            draw_img_stretch(g, g_img_ach_bg, 0, b, cw, ch - b, 0, sl_b, bgw, bgh - sl_b);
        if (l > 0 && sl_l > 0 && b > t && sl_b > sl_t)
            draw_img_stretch(g, g_img_ach_bg, 0, t, l, b - t, 0, sl_t, sl_l, sl_b - sl_t);
        if (r < cw && sl_r < bgw && b > t && sl_b > sl_t)
            draw_img_stretch(g, g_img_ach_bg, r, t, cw - r, b - t, sl_r, sl_t, bgw - sl_r, sl_b - sl_t);
    }

    /* 5. Progress bar & V3 header buttons */
    if (g_modal_mode != ZAC_MODAL_CARD) {
        draw_progress_bar(g, sl, cw, ch);
    }

    if (sl->back_btn.visible && g_img_btn_back && zhu_img_width(g_img_btn_back) >= 3) {
        RECT br; project_rect(&sl->back_btn, sl->space_w, sl->space_h, cw, ch, &br);
        int bw = zhu_img_width(g_img_btn_back) / 3, bh = zhu_img_height(g_img_btn_back);
        draw_img_stretch(g, g_img_btn_back, br.left, br.top, br.right - br.left, br.bottom - br.top,
                         g_back_state * bw, 0, bw, bh);
    }
    void *rbtn = (g_modal_mode == ZAC_MODAL_REWARDS) ? g_img_btn_card : g_img_btn_rew;
    if (g_modal_mode != ZAC_MODAL_CARD && sl->right_btn.visible && rbtn && zhu_img_width(rbtn) >= 3) {
        RECT rr; project_rect(&sl->right_btn, sl->space_w, sl->space_h, cw, ch, &rr);
        int rw = zhu_img_width(rbtn) / 3, rh = zhu_img_height(rbtn);
        draw_img_stretch(g, rbtn, rr.left, rr.top, rr.right - rr.left, rr.bottom - rr.top,
                         g_right_state * rw, 0, rw, rh);
    }

    if (!g_toast_global_hook_active) draw_toast(g, app, 0);
}

/* ------------------------------ Hooks ------------------------------ */

static int get_board_accuracy_alpha(void *board)
{
    if (!board) return 0;
    uint32_t wb = zuma_abi_widget_bias();
    if (IsBadReadPtr(board, 0x154u + wb)) return 0;
    int32_t cnt = *(const int32_t *)((const uint8_t *)board + 0x150u + wb);
    if (cnt >= 0 && cnt < 301) {
        int a = (cnt * 240) / 300 + 15;
        return (a < 15) ? 15 : ((a > 255) ? 255 : a);
    }
    return 255;
}

static void draw_accuracy_laser(void *g, void *gun, void *board, int master_alpha)
{
    if (!g || !gun || !board || !g_fnFillRect || !g_fnSetColor || master_alpha <= 0) return;
    if (IsBadReadPtr(gun, 0x10u)) return;
    uint32_t wb = zuma_abi_widget_bias();
    if (IsBadReadPtr(board, 0x134u + wb)) return;

    float ang = *(const float *)((const uint8_t *)gun + 0x04u);
    int gx = *(const int *)((const uint8_t *)gun + 0x08u);
    int gy = *(const int *)((const uint8_t *)gun + 0x0Cu);
    double a = (double)ang - 1.5707963267948966;
    double dir_x = cos(a), dir_y = -sin(a);
    double ox = (double)gx + dir_x * 26.0;
    double oy = (double)gy + dir_y * 26.0;

    float hit_x = *(const float *)((const uint8_t *)board + 0x120u + wb);
    float hit_y = *(const float *)((const uint8_t *)board + 0x124u + wb);
    void *hit_ball = *(void *const *)((const uint8_t *)board + 0x12Cu + wb);

    double end_x = ox + dir_x * 520.0;
    double end_y = oy + dir_y * 520.0;
    if ((hit_x != 0.0f || hit_y != 0.0f) && isfinite(hit_x) && isfinite(hit_y)) {
        end_x = (double)hit_x;
        end_y = (double)hit_y;
    }

    double vx = end_x - ox, vy = end_y - oy;
    double dist = sqrt(vx * vx + vy * vy);
    if (dist < 4.0) return;
    if (dist > 900.0) dist = 900.0;
    double ux = vx / sqrt(vx * vx + vy * vy);
    double uy = vy / sqrt(vx * vx + vy * vy);

    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 1);

    DWORD t = GetTickCount();
    int pulse_off = (int)((t / 28u) % 24u);
    double step = 6.0;
    for (double d = 0.0; d <= dist; d += step) {
        int px = (int)(ox + ux * d + 0.5);
        int py = (int)(oy + uy * d + 0.5);
        double fade = 1.0 - 0.35 * (d / (dist + 60.0));
        int ma = (int)((double)master_alpha * fade);
        if (ma < 20) ma = 20;
        /* Outer cyan-gold bloom */
        fill_rgba(g, px - 4, py - 4, 9, 9, 0x20C8FFu, (ma * 58) / 255);
        /* Inner radiant golden beam */
        fill_rgba(g, px - 2, py - 2, 5, 5, 0xFFD848u, (ma * 185) / 255);
        /* Crisp white core */
        fill_rgba(g, px - 1, py - 1, 3, 3, 0xFFFFFFu, (ma * 220) / 255);
        /* Traveling energy pulse beads */
        int di = (int)d;
        if (((di - pulse_off) % 24 + 24) % 24 < 6) {
            fill_rgba(g, px - 3, py - 3, 7, 7, 0xFFF4B8u, ma);
        }
    }

    /* Pulsing golden target lock ring & 4 crosshair ticks at exact hit point */
    if (hit_ball != NULL) {
        if (g_vfx_strip_laser.img && g_vfx_strip_laser.num_frames > 0 && g_fnDrawDstSrc) {
            int fr = (int)((t / 35u) % (DWORD)g_vfx_strip_laser.num_frames);
            draw_vfx_strip_frame(g, &g_vfx_strip_laser, fr, (float)end_x, (float)end_y,
                                 22.0f, 1, 0xFFFFFFu, master_alpha);
        } else {
            double p = 0.5 + 0.5 * sin((double)t * 0.012);
            float rr = 12.0f + (float)(p * 3.5);
            draw_ring_outline_add(g, (float)end_x, (float)end_y, rr, 2.0f, 0xFFDC50u, master_alpha);
            draw_ring_outline_add(g, (float)end_x, (float)end_y, 5.5f, 1.5f, 0x64F0FFu, master_alpha);
            int ex = (int)(end_x + 0.5), ey = (int)(end_y + 0.5);
            fill_rgba(g, ex - 1, ey - (int)rr - 4, 2, 5, 0xFFF6C0u, master_alpha);
            fill_rgba(g, ex - 1, ey + (int)rr - 1, 2, 5, 0xFFF6C0u, master_alpha);
            fill_rgba(g, ex - (int)rr - 4, ey - 1, 5, 2, 0xFFF6C0u, master_alpha);
            fill_rgba(g, ex + (int)rr - 1, ey - 1, 5, 2, 0xFFF6C0u, master_alpha);
        }
    }

    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
}

static uint32_t hsv_to_rgb(double h01, double s, double v);
static void draw_diamond_ornament(void *g, int cx, int cy, int rad, uint32_t rgb, int alpha);
static void draw_star4_glint(void *g, int cx, int cy, int sz, uint32_t rgb, int alpha);

static inline int is_frog_eyeball_px(int x, int y)
{
    int lx = 2 * x - 73;
    int ly = 2 * y - 102;
    if (lx * lx * 81 + ly * ly * 100 < 35721) return 1;
    int rx = 2 * x - 141;
    if (rx * rx * 81 + ly * ly * 100 < 35721) return 1;
    return 0;
}

static int16_t g_sin_lut[256];
static uint8_t g_rainbow_lut[256][3];
static uint8_t g_cosmic_lut[256][3];
static int     g_frog_luts_init = 0;

static void init_frog_anim_luts(void)
{
    if (g_frog_luts_init) return;
    g_frog_luts_init = 1;

    static const uint8_t k_cos_stops[6][3] = {
        {  32,  36, 155 }, /* Midnight Indigo */
        {  30, 130, 255 }, /* Electric Sapphire */
        {  42, 240, 255 }, /* Nebula Cyan */
        { 132,  48, 255 }, /* Royal Violet */
        { 242,  68, 215 }, /* Nebula Magenta */
        { 175, 130, 255 }  /* Starlight Lavender */
    };

    for (int i = 0; i < 256; ++i) {
        double s = sin((double)i * (6.283185307179586 / 256.0));
        int sv = (int)(s * 127.0 + (s >= 0.0 ? 0.5 : -0.5));
        if (sv < -128) sv = -128; else if (sv > 127) sv = 127;
        g_sin_lut[i] = (int16_t)sv;

        uint32_t rc = hsv_to_rgb((double)i / 256.0, 0.92, 1.0);
        g_rainbow_lut[i][0] = (uint8_t)((rc >> 16) & 0xFFu);
        g_rainbow_lut[i][1] = (uint8_t)((rc >> 8)  & 0xFFu);
        g_rainbow_lut[i][2] = (uint8_t)(rc & 0xFFu);

        double pos = ((double)i / 256.0) * 6.0;
        int s0 = (int)floor(pos) % 6;
        int s1 = (s0 + 1) % 6;
        double f = pos - floor(pos);
        for (int ch = 0; ch < 3; ++ch) {
            double v = (double)k_cos_stops[s0][ch] + ((double)k_cos_stops[s1][ch] - (double)k_cos_stops[s0][ch]) * f;
            int iv = (int)(v + 0.5);
            if (iv < 0) iv = 0; else if (iv > 255) iv = 255;
            g_cosmic_lut[i][ch] = (uint8_t)iv;
        }
    }
}

static void build_anim_px_table(ZacPrismBase *base, int w, int h, int x_off, int y_off,
                                int mask_eyes, int star_slot, int min_lum)
{
    free(base->active_px);
    base->active_px = NULL;
    base->active_count = 0;
    if (!base->argb || w <= 0 || h <= 0) return;

    size_t n = (size_t)w * (size_t)h;
    int cnt = 0;
    for (int y = 0; y < h; ++y) {
        size_t row = (size_t)y * (size_t)w;
        int by = y + y_off;
        for (int x = 0; x < w; ++x) {
            uint32_t px = base->argb[row + (size_t)x];
            if ((px & 0xFF000000u) == 0u) continue;
            int bx = x + x_off;
            if (mask_eyes && is_frog_eyeball_px(bx, by)) continue;
            int32_t r  = (int32_t)((px >> 16) & 0xFFu);
            int32_t gr = (int32_t)((px >> 8)  & 0xFFu);
            int32_t b  = (int32_t)(px & 0xFFu);
            int32_t lum = (r * 77 + gr * 150 + b * 29) >> 8;
            if (lum < min_lum) continue;
            cnt++;
        }
    }
    if (cnt <= 0) return;
    ZacAnimPx *tbl = (ZacAnimPx *)malloc((size_t)cnt * sizeof(ZacAnimPx));
    if (!tbl) return;

    int out = 0;
    for (int y = 0; y < h; ++y) {
        size_t row = (size_t)y * (size_t)w;
        int by = y + y_off;
        for (int x = 0; x < w; ++x) {
            uint32_t off = (uint32_t)(row + (size_t)x);
            uint32_t px = base->argb[off];
            uint8_t a_hi = (uint8_t)(px >> 24);
            if (a_hi == 0u) continue;
            int bx = x + x_off;
            if (mask_eyes && is_frog_eyeball_px(bx, by)) continue;
            int32_t r  = (int32_t)((px >> 16) & 0xFFu);
            int32_t gr = (int32_t)((px >> 8)  & 0xFFu);
            int32_t b  = (int32_t)(px & 0xFFu);
            int32_t lum = (r * 77 + gr * 150 + b * 29) >> 8;
            if (lum < min_lum) continue;
            uint8_t sf = 0u;
            uint16_t sp = 0u;
            if (star_slot && lum >= 28 && lum <= 190) {
                uint32_t hs = ((uint32_t)bx * 2654435761u) ^ ((uint32_t)by * 2246822519u);
                hs ^= hs >> 15;
                if ((hs & 0x7Fu) == 0x5Au) {
                    sf = (hs & 0x100u) ? 2u : 1u;
                    sp = (uint16_t)((hs >> 16) & 255u);
                }
            }
            if ((size_t)out < n) {
                tbl[out].off = off;
                tbl[out].bx = (uint16_t)bx;
                tbl[out].by = (uint16_t)by;
                tbl[out].r = (uint8_t)r;
                tbl[out].g = (uint8_t)gr;
                tbl[out].b = (uint8_t)b;
                tbl[out].lum = (uint8_t)lum;
                tbl[out].a_hi = a_hi;
                tbl[out].star_flag = sf;
                tbl[out].star_phase = sp;
                out++;
            }
        }
    }
    base->active_px = tbl;
    base->active_count = out;
}

/* Luma-preserving diagonal rainbow wave (~15 Hz, full 360-deg cycle every ~2.56s) */
static void update_prismatic_frog_textures(void)
{
    DWORD now = GetTickCount();
    if (g_prism_last_ms != 0 && (now - g_prism_last_ms) < 66u) return;
    g_prism_last_ms = now;
    init_frog_anim_luts();

    void *imgs[4] = {
        g_img_frog_body[5],
        g_img_frog_top[5],
        g_img_frog_tongue[5],
        g_img_frog_blink[5]
    };
    static const int k_slot_x_off[4] = { 0, 31, 0, 25 };
    static const int k_slot_y_off[4] = { 0, 12, 0, 42 };
    uint32_t t_off = (now * 100u) / 1000u;

    for (int slot = 0; slot < 4; ++slot) {
        void *img = imgs[slot];
        if (!img || IsBadReadPtr(img, zhu_img_min_bytes())) continue;
        int w = zhu_img_width(img);
        int h = zhu_img_height(img);
        if (w <= 0 || h <= 0 || w > 512 || h > 512) continue;
        uint32_t *bits = zhu_img_get_bits(img);
        if (!bits) continue;

        size_t n = (size_t)w * (size_t)h;
        if (!g_prism_base[slot].argb || g_prism_base[slot].w != w || g_prism_base[slot].h != h) {
            free(g_prism_base[slot].argb);
            g_prism_base[slot].argb = (uint32_t *)malloc(n * sizeof(uint32_t));
            if (!g_prism_base[slot].argb) continue;
            memcpy(g_prism_base[slot].argb, bits, n * sizeof(uint32_t));
            g_prism_base[slot].w = w;
            g_prism_base[slot].h = h;
            build_anim_px_table(&g_prism_base[slot], w, h,
                                k_slot_x_off[slot], k_slot_y_off[slot],
                                (slot == 0 || slot == 1), 0, 34);
        }

        const ZacAnimPx *ap_arr = g_prism_base[slot].active_px;
        const int ap_cnt = g_prism_base[slot].active_count;
        if (!ap_arr || ap_cnt <= 0) continue;

        for (int i = 0; i < ap_cnt; ++i) {
            const ZacAnimPx *ap = &ap_arr[i];
            int32_t lum = (int32_t)ap->lum;
            int32_t r = (int32_t)ap->r;
            int32_t gr = (int32_t)ap->g;
            int32_t b = (int32_t)ap->b;

            uint32_t idx = (t_off + (uint32_t)(((int)ap->bx + (int)ap->by) * 2)) & 255u;
            int32_t pr = g_rainbow_lut[idx][0];
            int32_t pg = g_rainbow_lut[idx][1];
            int32_t pb = g_rainbow_lut[idx][2];

            int32_t ir = (lum * (104 + ((pr * 210) >> 8))) >> 8;
            int32_t ig = (lum * (104 + ((pg * 210) >> 8))) >> 8;
            int32_t ib = (lum * (104 + ((pb * 210) >> 8))) >> 8;
            int32_t sheen = (g_sin_lut[(idx * 2u + 64u) & 255u] > 96) ? 18 : 0;
            ir += sheen; ig += sheen; ib += sheen;

            int32_t mix = (lum > 208) ? (196 - ((lum - 208) * 81) / 47) : 196;
            int32_t imix = 256 - mix;
            int32_t rr = (r  * imix + ir * mix) >> 8;
            int32_t gg = (gr * imix + ig * mix) >> 8;
            int32_t bb = (b  * imix + ib * mix) >> 8;
            if (rr < 0) rr = 0; else if (rr > 255) rr = 255;
            if (gg < 0) gg = 0; else if (gg > 255) gg = 255;
            if (bb < 0) bb = 0; else if (bb > 255) bb = 255;
            bits[ap->off] = ((uint32_t)ap->a_hi << 24) | ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
        }
        zhu_img_bits_changed(img);
    }
}

/* Dual counter-drifting Cosmic aurora nebula waves + twinkling embedded stars (~15 Hz) */
static void update_cosmic_frog_textures(void)
{
    DWORD now = GetTickCount();
    if (g_cosmic_last_ms != 0 && (now - g_cosmic_last_ms) < 66u) return;
    g_cosmic_last_ms = now;
    init_frog_anim_luts();

    void *imgs[4] = {
        g_img_frog_body[4],
        g_img_frog_top[4],
        g_img_frog_tongue[4],
        g_img_frog_blink[4]
    };
    static const int k_slot_x_off[4] = { 0, 31, 0, 25 };
    static const int k_slot_y_off[4] = { 0, 12, 0, 42 };
    uint32_t t1 = (now * 78u) / 1000u;
    uint32_t t2 = (now * 118u) / 1000u;
    uint32_t tw_base = now / 24u;

    for (int slot = 0; slot < 4; ++slot) {
        void *img = imgs[slot];
        if (!img || IsBadReadPtr(img, zhu_img_min_bytes())) continue;
        int w = zhu_img_width(img);
        int h = zhu_img_height(img);
        if (w <= 0 || h <= 0 || w > 512 || h > 512) continue;
        uint32_t *bits = zhu_img_get_bits(img);
        if (!bits) continue;

        size_t n = (size_t)w * (size_t)h;
        if (!g_cosmic_base[slot].argb || g_cosmic_base[slot].w != w || g_cosmic_base[slot].h != h) {
            free(g_cosmic_base[slot].argb);
            g_cosmic_base[slot].argb = (uint32_t *)malloc(n * sizeof(uint32_t));
            if (!g_cosmic_base[slot].argb) continue;
            memcpy(g_cosmic_base[slot].argb, bits, n * sizeof(uint32_t));
            g_cosmic_base[slot].w = w;
            g_cosmic_base[slot].h = h;
            build_anim_px_table(&g_cosmic_base[slot], w, h,
                                k_slot_x_off[slot], k_slot_y_off[slot],
                                (slot == 0 || slot == 1), (slot == 0 || slot == 1), 24);
        }

        const ZacAnimPx *ap_arr = g_cosmic_base[slot].active_px;
        const int ap_cnt = g_cosmic_base[slot].active_count;
        if (!ap_arr || ap_cnt <= 0) continue;

        for (int i = 0; i < ap_cnt; ++i) {
            const ZacAnimPx *ap = &ap_arr[i];
            int bx = (int)ap->bx;
            int by = (int)ap->by;
            int32_t lum = (int32_t)ap->lum;
            int32_t r = (int32_t)ap->r;
            int32_t gr = (int32_t)ap->g;
            int32_t b = (int32_t)ap->b;

            int32_t w1 = g_sin_lut[((uint32_t)(bx * 2 + by * 2) + t1) & 255u];
            int32_t w2 = g_sin_lut[((uint32_t)(bx * 3 - by * 2) - t2) & 255u];
            uint32_t cidx = (t1 + (uint32_t)(((bx + by) * 3) >> 1) +
                             (uint32_t)(w1 >> 1) + (uint32_t)(w2 >> 2)) & 255u;
            int32_t cr = g_cosmic_lut[cidx][0];
            int32_t cg = g_cosmic_lut[cidx][1];
            int32_t cb = g_cosmic_lut[cidx][2];
            int32_t boost = 248 + (((w1 + w2) * 3) >> 3);

            int32_t nr = ((((lum + 28) * (48 + ((cr * 255) >> 8))) >> 8) * boost) >> 8;
            int32_t ng = ((((lum + 28) * (48 + ((cg * 255) >> 8))) >> 8) * boost) >> 8;
            int32_t nb = ((((lum + 28) * (48 + ((cb * 255) >> 8))) >> 8) * boost) >> 8;

            int32_t rr = (r  * 52 + nr * 204) >> 8;
            int32_t gg = (gr * 52 + ng * 204) >> 8;
            int32_t bb = (b  * 52 + nb * 204) >> 8;

            if (ap->star_flag) {
                int32_t tw = g_sin_lut[(tw_base + (uint32_t)ap->star_phase) & 255u];
                if (tw > 40) {
                    int32_t amt = (tw - 40) * 2;
                    if (amt > 220) amt = 220;
                    int32_t sr = (ap->star_flag == 2u) ? 220 : 238;
                    int32_t sg = (ap->star_flag == 2u) ? 250 : 198;
                    int32_t sb = 255;
                    int32_t iamt = 256 - amt;
                    rr = (rr * iamt + sr * amt) >> 8;
                    gg = (gg * iamt + sg * amt) >> 8;
                    bb = (bb * iamt + sb * amt) >> 8;
                }
            }

            if (rr < 0) rr = 0; else if (rr > 255) rr = 255;
            if (gg < 0) gg = 0; else if (gg > 255) gg = 255;
            if (bb < 0) bb = 0; else if (bb > 255) bb = 255;
            bits[ap->off] = ((uint32_t)ap->a_hi << 24) | ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
        }
        zhu_img_bits_changed(img);
    }
}

static void draw_soft_mote(void *g, int x, int y, uint32_t core_rgb, uint32_t halo_rgb, int alpha)
{
    if (alpha <= 8) return;
    fill_rgba(g, x - 2, y - 1, 5, 3, halo_rgb, alpha / 5);
    fill_rgba(g, x - 1, y - 2, 3, 5, halo_rgb, alpha / 5);
    fill_rgba(g, x - 1, y - 1, 3, 3, halo_rgb, alpha / 2);
    fill_rgba(g, x,     y,     1, 1, core_rgb, alpha);
}

/* Subtle perimeter-only VFX (r = 50..58px) so mouth ball, back indicator & gameplay stay clean */
static void draw_frog_skin_vfx_under(void *g, void *gun, int skin)
{
    if (!g || !gun || skin < 1 || skin > 5 || !g_fnFillRect || !g_fnSetColor) return;
    if (IsBadReadPtr(gun, 0x10u)) return;
    int gx = *(const int *)((const uint8_t *)gun + 0x08u);
    int gy = *(const int *)((const uint8_t *)gun + 0x0Cu);
    if (gx < -64 || gx > 2000 || gy < -64 || gy > 2000) return;

    double t = (double)GetTickCount() * 0.001;
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 1);

    if (skin == 1) {
        /* Emerald Jade: soft jade rim */
        double p = 0.5 + 0.5 * sin(t * 1.9);
        draw_ring_outline_add(g, (float)gx, (float)gy, 51.0f, 2.0f, 0x28D888u, (int)(34 + 20 * p));
    } else if (skin == 2) {
        /* Obsidian Mirror: tight concentric smoldering lava underglow + 2 gentle heat wisps */
        double p = 0.5 + 0.5 * sin(t * 2.4);
        draw_ring_outline_add(g, (float)gx, (float)gy, 50.5f, 2.2f, 0xD82808u, (int)(48 + 28 * p));
        draw_ring_outline_add(g, (float)gx, (float)gy, 52.5f, 1.6f, 0xFF5410u, (int)(24 + 20 * (1.0 - p)));
        for (int w = 0; w < 2; ++w) {
            double dir = (w == 0) ? 0.42 : -0.34;
            double base_a = t * dir + (double)w * 3.1415926;
            for (int j = 0; j < 8; ++j) {
                double a = base_a - (double)j * 0.11 * (w == 0 ? 1.0 : -1.0);
                int px = gx + (int)(cos(a) * 51.5 + 0.5);
                int py = gy + (int)(sin(a) * 51.5 + 0.5);
                int al = 84 - j * 10;
                uint32_t wc = (j < 2) ? 0xFFA028u : 0xC02008u;
                draw_soft_mote(g, px, py, wc, 0xC02008u, al);
            }
        }
    } else if (skin == 3) {
        /* Golden Sun God: smooth warm golden halo + subtle tight 8-ray glow */
        double p = 0.5 + 0.5 * sin(t * 2.3);
        draw_ring_outline_add(g, (float)gx, (float)gy, 50.5f, 2.0f, 0xFFC430u, (int)(42 + 22 * p));
        for (int k = 0; k < 8; ++k) {
            double a = t * 0.25 + (double)k * 0.7853981;
            double ca = cos(a), sa = sin(a);
            for (double r = 50.5; r <= 55.0; r += 2.2) {
                double fade = 1.0 - (r - 50.5) / 5.5;
                int px = gx + (int)(ca * r + 0.5);
                int py = gy + (int)(sa * r + 0.5);
                fill_rgba(g, px - 1, py - 1, 2, 2, 0xFFD868u, (int)(fade * 62.0));
            }
        }
    } else if (skin == 4) {
        /* Cosmic Nebula: smooth pulsing violet-cyan nebula perimeter ring + starlight arc */
        double p = 0.5 + 0.5 * sin(t * 2.4);
        uint32_t rcol = vfx_lerp_rgb(0x7A4CF0u, 0x3CE0FFu, (float)p);
        if (g_img_vfx_shockring && g_fnDrawDstSrc && g_fnSetColorize) {
            draw_vfx_sprite_add(g, g_img_vfx_shockring, (float)gx, (float)gy, 57.5f, rcol, (int)(95 + 45 * p));
            draw_vfx_sprite_add(g, g_img_vfx_shockring, (float)gx, (float)gy, 55.5f, 0xE070FFu, (int)(45 + 30 * (1.0 - p)));
        } else {
            draw_ring_outline_add(g, (float)gx, (float)gy, 50.5f, 2.5f, rcol, (int)(95 + 45 * p));
            draw_ring_outline_add(g, (float)gx, (float)gy, 53.0f, 1.8f, 0x3CE0FFu, (int)(55 + 30 * (1.0 - p)));
        }
        double base_a = t * 0.62;
        for (int j = 0; j < 8; ++j) {
            double a = base_a + (double)j * 0.13;
            int px = gx + (int)(cos(a) * 53.0 + 0.5);
            int py = gy + (int)(sin(a) * 53.0 + 0.5);
            int al = 135 - j * 15;
            uint32_t ac = (j < 4) ? 0x68ECFFu : 0xD880FFu;
            if (al > 10) fill_rgba(g, px - 1, py - 1, 2, 2, ac, al);
        }
    } else {
        /* Prismatic: smooth rainbow-cycling perimeter ring */
        double p = 0.5 + 0.5 * sin(t * 2.2);
        uint32_t pcol = hsv_to_rgb(t * 0.35, 0.85, 1.0);
        if (g_img_vfx_shockring && g_fnDrawDstSrc && g_fnSetColorize) {
            draw_vfx_sprite_add(g, g_img_vfx_shockring, (float)gx, (float)gy, 57.5f, pcol, (int)(100 + 45 * p));
            draw_vfx_sprite_add(g, g_img_vfx_shockring, (float)gx, (float)gy, 55.0f, hsv_to_rgb(t * 0.35 + 0.5, 0.85, 1.0), (int)(50 + 30 * (1.0 - p)));
        } else {
            int segs = 28;
            for (int i = 0; i < segs; ++i) {
                double a = (double)i * (6.2831853 / (double)segs);
                double h01 = (double)i / (double)segs - t * 0.35;
                uint32_t col = hsv_to_rgb(h01, 0.85, 1.0);
                int px = gx + (int)(cos(a) * 51.0 + 0.5);
                int py = gy + (int)(sin(a) * 51.0 + 0.5);
                fill_rgba(g, px - 1, py - 1, 3, 3, col, (int)(95 + 45 * p));
            }
        }
    }

    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
    int white[4] = { 255, 255, 255, 255 };
    g_fnSetColor(g, white);
}

static void draw_frog_skin_vfx_over(void *g, void *gun, int skin)
{
    if (!g || !gun || skin < 1 || skin > 5 || !g_fnFillRect || !g_fnSetColor) return;
    if (IsBadReadPtr(gun, 0x10u)) return;
    int gx = *(const int *)((const uint8_t *)gun + 0x08u);
    int gy = *(const int *)((const uint8_t *)gun + 0x0Cu);
    if (gx < -64 || gx > 2000 || gy < -64 || gy > 2000) return;

    double t = (double)GetTickCount() * 0.001;
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 1);

    if (skin == 1) {
        /* 4 gentle jade-mint & pale-gold firefly motes */
        for (int k = 0; k < 4; ++k) {
            double a = t * 0.42 + (double)k * 1.5707963;
            double r = 52.0 + 5.0 * (0.5 + 0.5 * sin(t * 1.5 + (double)k * 2.1));
            double tw = 0.5 + 0.5 * sin(t * 2.9 + (double)k * 1.8);
            int px = gx + (int)(cos(a) * r + 0.5);
            int py = gy + (int)(sin(a) * r + 0.5);
            uint32_t core = (k & 1) ? 0xFFF4B8u : 0xD8FFE6u;
            uint32_t halo = (k & 1) ? 0xE8C840u : 0x28E090u;
            draw_soft_mote(g, px, py, core, halo, (int)(90 + tw * 55.0));
        }
    } else if (skin == 2) {
        /* 4 gently rising smooth molten cinder motes (zero blocky squares) */
        for (int k = 0; k < 4; ++k) {
            double ph = fmod(t * (0.36 + 0.07 * (double)k) + (double)k * 0.25, 1.0);
            double a = (double)k * 1.5707963 + 0.45 + t * 0.16 + 0.14 * sin(t * 2.6 + (double)k);
            double r = 51.5 + ph * 5.5;
            double fade = sin(ph * 3.1415926);
            int px = gx + (int)(cos(a) * r + 0.5);
            int py = gy + (int)(sin(a) * r + 0.5) - (int)(ph * 2.8);
            draw_soft_mote(g, px, py, 0xFFD070u, 0xE84410u, (int)(95 + fade * 60.0));
        }
    } else if (skin == 3) {
        /* 4 delicate golden 4-pt solar glints + 2 subtle turquoise jewel motes */
        for (int k = 0; k < 4; ++k) {
            double a = t * 0.32 + (double)k * 1.5707963;
            double tw = 0.5 + 0.5 * sin(t * 3.1 + (double)k * 1.7);
            double r = 52.0 + 3.0 * sin(t * 1.6 + (double)k);
            int px = gx + (int)(cos(a) * r + 0.5);
            int py = gy + (int)(sin(a) * r + 0.5);
            draw_star4_glint(g, px, py, (tw > 0.72) ? 3 : 2, 0xFFE888u, (int)(95 + tw * 50.0));
        }
        for (int k = 0; k < 2; ++k) {
            double a = -t * 0.38 + (double)k * 3.1415926 + 0.7;
            int px = gx + (int)(cos(a) * 52.0 + 0.5);
            int py = gy + (int)(sin(a) * 52.0 + 0.5);
            draw_soft_mote(g, px, py, 0xB8FFF8u, 0x20D8D0u, 110);
        }
    } else if (skin == 4) {
        /* 8 twinkling constellation stars (cyan/lavender/white) */
        for (int k = 0; k < 8; ++k) {
            double a = (double)k * (6.2831853 / 8.0) + 0.2 + t * ((k & 1) ? 0.30 : -0.22);
            double r = 51.0 + (double)((k * 3) % 7);
            double tw = 0.5 + 0.5 * sin(t * (3.2 + (double)(k % 3) * 0.65) + (double)k * 1.4);
            int px = gx + (int)(cos(a) * r + 0.5);
            int py = gy + (int)(sin(a) * r + 0.5);
            uint32_t col = (k % 3 == 0) ? 0xFFFFFFu : ((k % 3 == 1) ? 0x7CF0FFu : 0xD8B4FFu);
            if (tw > 0.52) {
                draw_star4_glint(g, px, py, (tw > 0.84) ? 4 : 3, col, (int)(155 + tw * 90.0));
            } else {
                draw_soft_mote(g, px, py, 0xFFFFFFu, col, (int)(155 + tw * 70.0));
            }
        }
    } else {
        /* Prismatic: 8 vivid rainbow-shifting 4-pt crystal star glints */
        for (int k = 0; k < 8; ++k) {
            double a = (double)k * (6.2831853 / 8.0) + t * ((k & 1) ? 0.32 : -0.24);
            double r = 51.0 + (double)((k * 2) % 6) + 0.9 * sin(t * 2.2 + (double)k);
            double tw = 0.5 + 0.5 * sin(t * (3.2 + (double)(k % 3) * 0.55) + (double)k * 1.15);
            int px = gx + (int)(cos(a) * r + 0.5);
            int py = gy + (int)(sin(a) * r + 0.5);
            uint32_t sc = hsv_to_rgb((double)k / 8.0 + t * 0.28, 0.85, 1.0);
            int sz = (tw > 0.82) ? 4 : ((tw > 0.42) ? 3 : 2);
            draw_star4_glint(g, px, py, sz, sc, (int)(160 + tw * 85.0));
        }
    }

    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
    int white[4] = { 255, 255, 255, 255 };
    g_fnSetColor(g, white);
}

static int is_live_gun_graphics(void *g)
{
    if (!g || IsBadReadPtr((const uint8_t *)g + 0x04u, sizeof(void *))) return 0;
    void *dst_img = *(void *const *)((const uint8_t *)g + 0x04u);
    if (!dst_img || IsBadReadPtr(dst_img, zhu_img_min_bytes())) return 0;
    return (zhu_img_width(dst_img) >= 320) ? 1 : 0;
}

static void __attribute__((thiscall)) hk_Gun_Draw(void *gun, void *g)
{
    ZacWidgetDrawFn orig = (ZacWidgetDrawFn)(uintptr_t)g_hk_gun_draw.trampoline;
    int v3d = sync_visual3d_state();
    const ZacSaveFile *sv = cur_save();
    int skin = sv->equipped_skin;
    int g_colorized = (g && !IsBadReadPtr((const uint8_t *)g + 0x48u, 1u) &&
                       *(const uint8_t *)((const uint8_t *)g + 0x48u) != 0);
    int live_vfx = (v3d && skin >= 1 && skin <= 5 && !g_colorized && is_live_gun_graphics(g));
    void *saved_bot = NULL, *saved_top = NULL, *saved_tng = NULL, *saved_blk = NULL;
    int swapped_bot = 0, swapped_top = 0, swapped_tng = 0, swapped_blk = 0;

    if (skin >= 1 && skin <= 5) {
        if (v3d) {
            if (skin == 4) update_cosmic_frog_textures();
            else if (skin == 5) update_prismatic_frog_textures();
        }
        if (live_vfx) draw_frog_skin_vfx_under(g, gun, skin);

        if (g_ppImgShooterBottom && !IsBadReadPtr(g_ppImgShooterBottom, sizeof(void *)) && g_img_frog_body[skin]) {
            saved_bot = *g_ppImgShooterBottom;
            *g_ppImgShooterBottom = g_img_frog_body[skin];
            swapped_bot = 1;
        }
        if (g_ppImgFrogTopCover && !IsBadReadPtr(g_ppImgFrogTopCover, sizeof(void *)) && g_img_frog_top[skin]) {
            saved_top = *g_ppImgFrogTopCover;
            *g_ppImgFrogTopCover = g_img_frog_top[skin];
            swapped_top = 1;
        }
        if (g_ppImgShooterTongue && !IsBadReadPtr(g_ppImgShooterTongue, sizeof(void *)) && g_img_frog_tongue[skin]) {
            saved_tng = *g_ppImgShooterTongue;
            *g_ppImgShooterTongue = g_img_frog_tongue[skin];
            swapped_tng = 1;
        }
        if (g_ppImgEyeBlink && !IsBadReadPtr(g_ppImgEyeBlink, sizeof(void *)) && g_img_frog_blink[skin]) {
            saved_blk = *g_ppImgEyeBlink;
            *g_ppImgEyeBlink = g_img_frog_blink[skin];
            swapped_blk = 1;
        }
    }

    if (orig) orig(gun, g);

    if (swapped_bot) *g_ppImgShooterBottom = saved_bot;
    if (swapped_top) *g_ppImgFrogTopCover  = saved_top;
    if (swapped_tng) *g_ppImgShooterTongue = saved_tng;
    if (swapped_blk) *g_ppImgEyeBlink      = saved_blk;

    if (live_vfx) draw_frog_skin_vfx_over(g, gun, skin);

    if (v3d && !g_colorized && g_custom_laser_active && g_custom_laser_board) {
        int acc_alpha = get_board_accuracy_alpha(g_custom_laser_board);
        if (acc_alpha > 0) draw_accuracy_laser(g, gun, g_custom_laser_board, acc_alpha);
    }
}

typedef void (__attribute__((thiscall)) *ZacGunDrawScaledFn)(void *gun, void *g, float scale);
static void __attribute__((thiscall)) hk_Gun_DrawScaled(void *gun, void *g, float scale)
{
    ZacGunDrawScaledFn orig = (ZacGunDrawScaledFn)(uintptr_t)g_hk_gun_draw_scaled.trampoline;
    int v3d = sync_visual3d_state();
    int skin = cur_save()->equipped_skin;
    if (v3d && skin >= 1 && skin <= 5) {
        if (skin == 4) update_cosmic_frog_textures();
        else if (skin == 5) update_prismatic_frog_textures();
    }

    /* Fix stale Gun::mCachedGunImage (+0x4C on VC70 & VC80) across skin switches & animated skins */
    if (gun && !g_in_gun_rebake && g_fnGunCreateCachedImage && !IsBadReadPtr(gun, 0x50u)) {
        void *cimg = *(void *const *)((const uint8_t *)gun + 0x4Cu);
        DWORD now = GetTickCount();
        int need_rebake = (gun != g_cached_gun_ptr) || (skin != g_cached_gun_skin) || (cimg == NULL) ||
                          (v3d && (skin == 4 || skin == 5) && (now - g_cached_gun_ms >= 66u));
        if (need_rebake) {
            g_in_gun_rebake = 1;
            g_fnGunCreateCachedImage(gun);
            cimg = *(void *const *)((const uint8_t *)gun + 0x4Cu);
            if (cimg) zhu_img_bits_changed(cimg);
            g_cached_gun_ptr = gun;
            g_cached_gun_skin = skin;
            g_cached_gun_ms = now;
            g_in_gun_rebake = 0;
        }
    }

    void *saved_bot = NULL, *saved_top = NULL, *saved_tng = NULL, *saved_blk = NULL;
    int swapped_bot = 0, swapped_top = 0, swapped_tng = 0, swapped_blk = 0;
    if (skin >= 1 && skin <= 5) {
        if (g_ppImgShooterBottom && !IsBadReadPtr(g_ppImgShooterBottom, sizeof(void *)) && g_img_frog_body[skin]) {
            saved_bot = *g_ppImgShooterBottom;
            *g_ppImgShooterBottom = g_img_frog_body[skin];
            swapped_bot = 1;
        }
        if (g_ppImgFrogTopCover && !IsBadReadPtr(g_ppImgFrogTopCover, sizeof(void *)) && g_img_frog_top[skin]) {
            saved_top = *g_ppImgFrogTopCover;
            *g_ppImgFrogTopCover = g_img_frog_top[skin];
            swapped_top = 1;
        }
        if (g_ppImgShooterTongue && !IsBadReadPtr(g_ppImgShooterTongue, sizeof(void *)) && g_img_frog_tongue[skin]) {
            saved_tng = *g_ppImgShooterTongue;
            *g_ppImgShooterTongue = g_img_frog_tongue[skin];
            swapped_tng = 1;
        }
        if (g_ppImgEyeBlink && !IsBadReadPtr(g_ppImgEyeBlink, sizeof(void *)) && g_img_frog_blink[skin]) {
            saved_blk = *g_ppImgEyeBlink;
            *g_ppImgEyeBlink = g_img_frog_blink[skin];
            swapped_blk = 1;
        }
    }
    if (orig) orig(gun, g, scale);
    if (swapped_bot) *g_ppImgShooterBottom = saved_bot;
    if (swapped_top) *g_ppImgFrogTopCover  = saved_top;
    if (swapped_tng) *g_ppImgShooterTongue = saved_tng;
    if (swapped_blk) *g_ppImgEyeBlink      = saved_blk;
}

static void destroy_opt_ach_btn(void)
{
    if (!g_opt_ach_btn) return;
    if (!IsBadReadPtr(g_opt_ach_btn, sizeof(void *))) {
        void **vt = *(void ***)g_opt_ach_btn;
        if (vt && !IsBadCodePtr((FARPROC)(uintptr_t)vt[0])) {
            typedef void (__attribute__((thiscall)) *DelDtorFn)(void *, int);
            ((DelDtorFn)(uintptr_t)vt[0])(g_opt_ach_btn, 1);
        }
    }
    g_opt_ach_btn = NULL;
}

static void zac_mgr_widget_call(void *mgr, ZacMgrWidgetFn direct_fn, int vt_slot, void *w)
{
    if (!mgr || !w || IsBadReadPtr(mgr, sizeof(void *))) return;
    if (direct_fn) {
        direct_fn(mgr, w);
        return;
    }
    void **vt = *(void ***)mgr;
    if (!vt || IsBadReadPtr(vt, (size_t)(vt_slot + 1) * sizeof(void *))) return;
    ZacMgrWidgetFn fn = (ZacMgrWidgetFn)(uintptr_t)vt[vt_slot];
    if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) fn(mgr, w);
}

static void call_widget_resize(void *w, int rx, int ry, int rw, int rh)
{
    if (!w || IsBadReadPtr(w, sizeof(void *))) return;
    int slot = zuma_abi_is_vc80() ? 40 : 13;
    void **vt = *(void ***)w;
    if (!vt || IsBadReadPtr(vt, (size_t)(slot + 1) * sizeof(void *))) return;
    typedef void (__attribute__((thiscall)) *ResFn)(void *, int, int, int, int);
    ResFn fn = (ResFn)(uintptr_t)vt[slot];
    if (fn && !IsBadCodePtr((FARPROC)(uintptr_t)fn)) fn(w, rx, ry, rw, rh);
}

static void * __attribute__((thiscall)) hk_Opt_Ctor(void *dlg, char in_game)
{
    typedef void * (__attribute__((thiscall)) *OptCtorFn)(void *, char);
    OptCtorFn orig = (OptCtorFn)(uintptr_t)g_hk_opt_ctor.trampoline;
    void *ret = orig ? orig(dlg, in_game) : dlg;
    if (!dlg || !g_fnMakeDialogButton) return ret;
    destroy_opt_ach_btn();
    g_opt_dlg = dlg;
    int listener_ptr = (int)((uintptr_t)dlg + (zuma_abi_is_vc80() ? 0x88u : 0x58u));
    ZHU_MsvcString ms;
    zhu_init_temp_msvc_string(&ms, "Achievements");
    g_opt_ach_btn = g_fnMakeDialogButton(ZAC_OPT_ACH_BTN_ID, listener_ptr, &ms, 1, 0, 3);
    logf_("OptionsDialog::Ctor created Achievements button %p (dlg=%p)", g_opt_ach_btn, dlg);
    return ret;
}

static void __attribute__((thiscall)) hk_Opt_Dtor(void *dlg)
{
    if (dlg == g_opt_dlg) {
        if (g_modal_from_options) {
            g_modal_from_options = 0;
            g_modal_mode = ZAC_MODAL_NONE;
        }
        destroy_opt_ach_btn();
        g_opt_dlg = NULL;
    }
    typedef void (__attribute__((thiscall)) *OptDtorFn)(void *);
    OptDtorFn orig = (OptDtorFn)(uintptr_t)g_hk_opt_dtor.trampoline;
    if (orig) orig(dlg);
}

static void __attribute__((thiscall)) hk_Opt_AddedToManager(void *dlg, void *mgr)
{
    typedef void (__attribute__((thiscall)) *OptMgrFn)(void *, void *);
    OptMgrFn orig = (OptMgrFn)(uintptr_t)g_hk_opt_add.trampoline;
    if (orig) orig(dlg, mgr);
    if (dlg == g_opt_dlg && g_opt_ach_btn && mgr) {
        zac_mgr_widget_call(mgr, g_fnMgrAdd, 3, g_opt_ach_btn);
        logf_("OptionsDialog::AddMgr added Achievements btn %p to mgr %p (direct=%p)", g_opt_ach_btn, mgr, g_fnMgrAdd);
    }
}

static void __attribute__((thiscall)) hk_Opt_RemovedFromManager(void *dlg, void *mgr)
{
    typedef void (__attribute__((thiscall)) *OptMgrFn)(void *, void *);
    OptMgrFn orig = (OptMgrFn)(uintptr_t)g_hk_opt_rem.trampoline;
    if (orig) orig(dlg, mgr);
    if (dlg == g_opt_dlg && g_opt_ach_btn && mgr) {
        zac_mgr_widget_call(mgr, g_fnMgrRem, 4, g_opt_ach_btn);
    }
}

static void __attribute__((thiscall)) hk_Opt_Resize(void *dlg, int x, int y, int w, int h)
{
    typedef void (__attribute__((thiscall)) *OptResFn)(void *, int, int, int, int);
    OptResFn orig = (OptResFn)(uintptr_t)g_hk_opt_resize.trampoline;
    if (orig) orig(dlg, x, y, w, h);
    if (dlg != g_opt_dlg || !g_opt_ach_btn) return;

    int vc80 = zuma_abi_is_vc80();
    void *mHelpBtn = *(void **)((uint8_t *)dlg + (vc80 ? 0x170u : 0x130u));
    void *mRegBtn  = *(void **)((uint8_t *)dlg + (vc80 ? 0x174u : 0x134u));
    size_t x_off = vc80 ? 0x30u : 0x08u;
    size_t vis_off = vc80 ? 0x54u : 0x19u;
    if (!mHelpBtn || IsBadReadPtr(mHelpBtn, x_off + 16u)) return;

    int hx = *(const int *)((const uint8_t *)mHelpBtn + x_off + 0u);
    int hy = *(const int *)((const uint8_t *)mHelpBtn + x_off + 4u);
    int hw = *(const int *)((const uint8_t *)mHelpBtn + x_off + 8u);
    int hh = *(const int *)((const uint8_t *)mHelpBtn + x_off + 12u);
    if (hw < 40 || hh < 16) return;

    int reg_vis = (mRegBtn && !IsBadReadPtr(mRegBtn, vis_off + 1u) &&
                   !IsBadReadPtr(mRegBtn, x_off + 16u) &&
                   *((const uint8_t *)mRegBtn + vis_off) != 0);
    if (!reg_vis) {
        int gap = 6;
        int lw = (hw - gap) / 2;
        int rw = hw - gap - lw;
        call_widget_resize(mHelpBtn, hx, hy, lw, hh);
        call_widget_resize(g_opt_ach_btn, hx + lw + gap, hy, rw, hh);
    } else {
        int rx = *(const int *)((const uint8_t *)mRegBtn + x_off + 0u);
        int rw_reg = *(const int *)((const uint8_t *)mRegBtn + x_off + 8u);
        int span = (rx + rw_reg) - hx;
        int gap = 4;
        int bw = (span - gap * 2) / 3;
        call_widget_resize(mHelpBtn, hx, hy, bw, hh);
        call_widget_resize(g_opt_ach_btn, hx + bw + gap, hy, bw, hh);
        call_widget_resize(mRegBtn, hx + (bw + gap) * 2, hy, span - (bw + gap) * 2, hh);
    }
}

static void __attribute__((thiscall)) hk_Opt_ButtonDepress(void *listener, int id)
{
    if (id == ZAC_OPT_ACH_BTN_ID) {
        g_modal_from_options = 1;
        set_modal_mode(ZAC_MODAL_ACHIEVEMENTS);
        return;
    }
    typedef void (__attribute__((thiscall)) *BtnDepFn)(void *, int);
    BtnDepFn orig = (BtnDepFn)(uintptr_t)g_hk_opt_btndep.trampoline;
    if (orig) orig(listener, id);
}

static void __attribute__((thiscall)) hk_MainMenu_Draw(void *mm, void *g)
{
    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
    g_cur_mm = mm;

    if (g_modal_mode != ZAC_MODAL_NONE && !g_modal_from_options) {
        set_mm_sibling_btns_hidden(mm, 1);
        draw_modal_screen(g, app);
        if (g_modal_mode == ZAC_MODAL_CARD) mark_modal_dirty(app);
        return;
    }

    set_mm_sibling_btns_hidden(mm, 0);
    if (g_orig_mm_draw) g_orig_mm_draw(mm, g);

    int W, H, cw, ch, xo, yo;
    get_screen_metrics(app, &W, &H, &cw, &ch, &xo, &yo);

    /* MainMenu TROPHIES 6x3 statue button (unified projection — zero double-scaling!) */
    if (g_lay.trophies_btn.visible && g_img_trophies && zhu_img_width(g_img_trophies) >= 6 && zhu_img_height(g_img_trophies) >= 3) {
        RECT tr;
        project_trophies_rect(W, H, cw, ch, xo, yo, &tr);
        int tier = calc_mastery_tier();
        int sw = zhu_img_width(g_img_trophies) / 6;
        int sh = zhu_img_height(g_img_trophies) / 3;
        draw_img_stretch(g, g_img_trophies, tr.left, tr.top, tr.right - tr.left, tr.bottom - tr.top,
                         tier * sw, g_trophies_state * sh, sw, sh);
    }

    if (!g_toast_global_hook_active) draw_toast(g, app, 0);
}

static int g_zpr_cbs_registered = 0;
static void ensure_zpr_callbacks(void)
{
    if (g_zpr_cbs_registered) return;
    HMODULE hZpr = GetModuleHandleA("zumapriority.dll");
    if (!hZpr) return;
    ZacZprSetUpdateCbFn fn_u = (ZacZprSetUpdateCbFn)(uintptr_t)GetProcAddress(hZpr, "ZPR_SetSparkleUpdateCb");
    if (!fn_u) fn_u = (ZacZprSetUpdateCbFn)(uintptr_t)GetProcAddress(hZpr, "ZPR_SetSparkleUpdateCb@4");
    ZacZprSetDrawCbFn fn_d = (ZacZprSetDrawCbFn)(uintptr_t)GetProcAddress(hZpr, "ZPR_SetSparkleDrawCb");
    if (!fn_d) fn_d = (ZacZprSetDrawCbFn)(uintptr_t)GetProcAddress(hZpr, "ZPR_SetSparkleDrawCb@4");
    ZacZprSetSuppressFn fn_s = (ZacZprSetSuppressFn)(uintptr_t)GetProcAddress(hZpr, "ZPR_SetSuppressVanillaSparkleAdd");
    if (!fn_s) fn_s = (ZacZprSetSuppressFn)(uintptr_t)GetProcAddress(hZpr, "ZPR_SetSuppressVanillaSparkleAdd@4");
    if (fn_u && fn_d && fn_s) {
        g_fnZprSetUpdateCb = fn_u;
        g_fnZprSetDrawCb = fn_d;
        g_fnZprSetSuppressAdd = fn_s;
        g_fnZprSetUpdateCb(zac_on_sparkle_update);
        g_fnZprSetDrawCb(zac_on_sparkle_draw);
        g_zpr_cbs_registered = 1;
        logf_("Registered zumapriority.dll sparkle callbacks (u=%p d=%p s=%p)", fn_u, fn_d, fn_s);
    }
}

typedef void (__attribute__((thiscall)) *ZacDrawBulletsFn)(void *board, void *g);
static void __attribute__((thiscall)) hk_Board_DrawBullets(void *board, void *g)
{
    ZacDrawBulletsFn orig = (ZacDrawBulletsFn)(uintptr_t)g_hk_draw_bullets.trampoline;
    uint32_t wb = zuma_abi_widget_bias();
    int paused = (board && !IsBadReadPtr(board, 0xD0u + wb) &&
                  *(const int *)((const uint8_t *)board + 0xCCu + wb) != 0);
    int v3d = zac_is_visual3d_enabled();
    if (v3d && !g_vfx_tex_built && g_ppApp && *g_ppApp) {
        bake_vfx_procedural_textures(*g_ppApp);
    }
    /* Comet Shot Trails strictly behind flying bullets & under priority 10..20 / HUD / dialogs */
    if (v3d) draw_and_spawn_comet_trails(g, board, paused);
    if (orig) orig(board, g);
    /* Bomb blasts, Combo/Gap aura waves & embers at bullet/accuracy layer (under pri 10..20 / HUD) */
    if (v3d) update_and_draw_burst_vfx(g, paused);
}

typedef uint32_t (__attribute__((thiscall)) *ZacDrawPathSparklesFn)(void *cm, int start_wp, uint32_t start_delay, int do_sound);
static uint32_t __attribute__((thiscall)) hk_Curve_DrawPathSparkles(void *cm, int start_wp, uint32_t start_delay, int do_sound)
{
    ZacDrawPathSparklesFn orig = (ZacDrawPathSparklesFn)(uintptr_t)g_hk_draw_path_sparkles.trampoline;
    ensure_zpr_callbacks();
    if (cm && !IsBadReadPtr(cm, 0x10u)) {
        void *cm_board = *(void *const *)((const uint8_t *)cm + 0x08u);
        if (cm_board) g_cur_board = cm_board;
    }
    if (zac_is_visual3d_enabled() && (cur_save()->equipped_vfx & 32u) != 0 &&
        g_fnCurveGetPathLen && g_fnCurveGetPoint && g_fnZprSetSuppressAdd && cm) {
        int total_wp = g_fnCurveGetPathLen(cm);
        if (total_wp > start_wp + 1) {
            int total_ticks = (total_wp - start_wp) / 11 + 1;
            if (do_sound != 0) {
                DWORD now = GetTickCount();
                if (g_intro_batch_ms == 0 || (now - g_intro_batch_ms) > 500u) {
                    g_intro_batch_seq = 0;
                    for (int i = 0; i < ZAC_MAX_PATH_TRAILS; ++i) {
                        if (g_path_trails[i].active && g_path_trails[i].kind == 0) g_path_trails[i].active = 0;
                    }
                }
                g_intro_batch_ms = now;
                int npts = sample_curve_to_emitter(cm, 0, start_wp, total_wp - 1, (int)start_delay, total_ticks, g_intro_batch_seq++);
                logf_("Path-Start intro trail spawned: pts=%d ticks=%d delay=%u seq=%d",
                      npts, total_ticks, start_delay, g_intro_batch_seq - 1);
            } else {
                int cidx = !IsBadReadPtr(cm, 0x20u) ? *(const int *)((const uint8_t *)cm + 0x1Cu) : 0;
                int npts = sample_curve_to_emitter(cm, 2, start_wp, total_wp - 1, (int)start_delay, total_ticks, cidx);
                logf_("Danger-Zone solar trail spawned: pts=%d ticks=%d start_wp=%d cidx=%d",
                      npts, total_ticks, start_wp, cidx);
            }
            g_fnZprSetSuppressAdd(1);
            uint32_t ret = orig ? orig(cm, start_wp, start_delay, do_sound) : (start_delay + (uint32_t)total_ticks + 60u);
            g_fnZprSetSuppressAdd(0);
            return ret;
        }
    }
    return orig ? orig(cm, start_wp, start_delay, do_sound) : start_delay;
}

typedef int (__attribute__((thiscall)) *ZacLevelEndBonusFn)(void *cm, int start_delay);
static int __attribute__((thiscall)) hk_Curve_DoLevelEndBonus(void *cm, int start_delay)
{
    ZacLevelEndBonusFn orig = (ZacLevelEndBonusFn)(uintptr_t)g_hk_level_end_bonus.trampoline;
    ensure_zpr_callbacks();
    if (cm && !IsBadReadPtr(cm, 0x10u)) {
        void *cm_board = *(void *const *)((const uint8_t *)cm + 0x08u);
        if (cm_board) g_cur_board = cm_board;
    }
    if (zac_is_visual3d_enabled() && (cur_save()->equipped_vfx & 64u) != 0 &&
        g_fnCurveGetPathLen && g_fnCurveGetPoint && cm && !IsBadReadPtr(cm, 0x80u)) {
        int wp = *(const int *)((const uint8_t *)cm + 0x78u);
        int total_wp = g_fnCurveGetPathLen(cm);
        if (total_wp > 1 && wp < total_wp) {
            int rem = (total_wp - wp) % 60;
            if (rem != 0) wp += rem;
            if (wp <= total_wp) {
                DWORD now = GetTickCount();
                if (g_end_batch_ms == 0 || (now - g_end_batch_ms) > 500u) {
                    g_end_batch_seq = 0;
                    for (int i = 0; i < ZAC_MAX_PATH_TRAILS; ++i) {
                        if (g_path_trails[i].active && g_path_trails[i].kind == 1) g_path_trails[i].active = 0;
                    }
                }
                g_end_batch_ms = now;
                int total_ticks = ((total_wp - wp) / 60 + 1) * 4;
                sample_curve_to_emitter(cm, 1, wp, total_wp - 1, start_delay, total_ticks, g_end_batch_seq++);
                g_suppress_vanilla_end_exp = 1;
                int ret = orig ? orig(cm, start_delay) : (start_delay + total_ticks);
                g_suppress_vanilla_end_exp = 0;
                return ret;
            }
        }
    }
    return orig ? orig(cm, start_delay) : start_delay;
}

static void __attribute__((thiscall)) hk_Board_Draw(void *board, void *g)
{
    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
    int v3d = sync_visual3d_state();
    if (board != g_last_trail_board) {
        g_last_trail_board = board;
        clear_vfx_pools(1);
    }
    g_cur_board = board;
    sync_path_trails_with_board_state();
    ensure_zpr_callbacks();
    uint32_t wb = zuma_abi_widget_bias();
    uint8_t saved_show_acc = 0;
    int masked_acc = 0;
    if (v3d && board && !IsBadReadPtr(board, 0x134u + wb) && (cur_save()->equipped_vfx & 1u) != 0) {
        saved_show_acc = *(const uint8_t *)((const uint8_t *)board + 0x130u + wb);
        if (saved_show_acc) {
            *(uint8_t *)((uint8_t *)board + 0x130u + wb) = 0;
            g_custom_laser_active = 1;
            g_custom_laser_board = board;
            masked_acc = 1;
        }
    }
    if (v3d && !g_vfx_tex_built && app) bake_vfx_procedural_textures(app);
    if (g_orig_board_draw) g_orig_board_draw(board, g);
    if (masked_acc) {
        *(uint8_t *)((uint8_t *)board + 0x130u + wb) = saved_show_acc;
        g_custom_laser_active = 0;
        g_custom_laser_board = NULL;
    }
    if (!g_hk_draw_bullets.trampoline) update_and_draw_vfx(g, board);
    if (!g_toast_global_hook_active) draw_toast(g, app, 1);
}

static void hook_live_widget_draw(void *w, ZacWidgetDrawFn *out_orig, void ***out_slot, ZacWidgetDrawFn detour, const char *name)
{
    if (!w || IsBadReadPtr(w, sizeof(void *))) return;
    void **vt = *(void ***)w;
    int vc80 = zuma_abi_is_vc80();
    size_t slot = vc80 ? (0x68u / 4u) : (0x40u / 4u);
    if (!vt || IsBadReadPtr(vt, (slot + 1u) * sizeof(void *))) return;
    if (*out_slot == &vt[slot] || vt[slot] == (void *)(uintptr_t)detour) return;
    DWORD old = 0;
    if (VirtualProtect(&vt[slot], sizeof(void *), PAGE_EXECUTE_READWRITE, &old)) {
        *out_orig = (ZacWidgetDrawFn)(uintptr_t)vt[slot];
        vt[slot] = (void *)(uintptr_t)detour;
        *out_slot = &vt[slot];
        VirtualProtect(&vt[slot], sizeof(void *), old, &old);
        logf_("Hooked %s::Draw vtable @ %p (orig=%p)", name, &vt[slot], *out_orig);
    }
}

static int client_to_local_mm(HWND hwnd, LPARAM lp, int *out_lx, int *out_ly)
{
    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
    int W, H, cw, ch, xo, yo;
    get_screen_metrics(app, &W, &H, &cw, &ch, &xo, &yo);
    int fx = 0, fy = 0;
    client_to_game_fb(hwnd, lp, W, H, &fx, &fy);
    game_fb_to_content_4x3(fx, fy, xo, yo, out_lx, out_ly);
    return 1;
}

static int is_mm_front_and_clear(void *app)
{
    if (!app || IsBadReadPtr(app, 0x10u)) return 0;
    void *mm = get_live_mm(app);
    if (!mm) return 0;
    int vc80 = zuma_abi_is_vc80();
    uint32_t ab = zuma_abi_app_bias();
    size_t offs[4] = {
        vc80 ? (0x5E8u + ab) : 0x5F4u, /* help */
        vc80 ? (0x5ECu + ab) : 0x5F8u, /* mg */
        vc80 ? (0x5E0u + ab) : 0x5ECu, /* gaunt */
        vc80 ? (0x5E4u + ab) : 0x5F0u  /* adv */
    };
    if (get_live_board(app)) return 0;
    for (int i = 0; i < 4; ++i) {
        if (IsBadReadPtr((const uint8_t *)app + offs[i], sizeof(void *))) return 0;
        if (*(void * const *)((const uint8_t *)app + offs[i]) != NULL) return 0;
    }
    size_t vis_off = vc80 ? 0x54u : 0x19u;
    if (IsBadReadPtr(mm, vis_off + 1u)) return 0;
    return *((const uint8_t *)mm + vis_off) != 0;
}

static int hit_test_trophies(int lx, int ly, int W, int H, int cw, int ch, int xo, int yo)
{
    if (!g_lay.trophies_btn.visible) return 0;
    RECT tr;
    project_trophies_rect(W, H, cw, ch, xo, yo, &tr);
    if (!pt_in_rect(lx, ly, &tr)) return 0;
    if (!g_has_hitmask) return 1;
    int tw = (int)(tr.right - tr.left), th = (int)(tr.bottom - tr.top);
    if (tw <= 0 || th <= 0) return 0;
    int hx = ((lx - tr.left) * 128) / tw;
    int hy = ((ly - tr.top) * 192) / th;
    if (hx < 0) hx = 0;
    if (hx > 127) hx = 127;
    if (hy < 0) hy = 0;
    if (hy > 191) hy = 191;
    int bi = hy * 128 + hx;
    int tier = calc_mastery_tier();
    if (tier < 0) tier = 0;
    if (tier > 5) tier = 5;
    return (g_trophy_hitmask[tier][bi >> 3] >> (bi & 7)) & 1;
}

static int hit_test_grid_item(const ZacScreenLayout *sl, int lx, int ly, int cw, int ch)
{
    if (g_modal_mode == ZAC_MODAL_REWARDS) {
        RECT tiles[ZAC_REWARD_COUNT];
        RECT scroll_vp, detail_rc;
        compute_reward_shelf_layout(sl, cw, ch, tiles, NULL, NULL, NULL, &scroll_vp, &detail_rc);
        if (!pt_in_rect(lx, ly, &scroll_vp)) return -1;
        for (int i = 0; i < ZAC_REWARD_COUNT; ++i) {
            if (pt_in_rect(lx, ly, &tiles[i])) return i;
        }
        return -1;
    }
    build_ach_card_list();
    RECT vp; project_rect(&sl->viewport, sl->space_w, sl->space_h, cw, ch, &vp);
    if (!pt_in_rect(lx, ly, &vp)) return -1;
    double sx = (double)cw / (double)(sl->space_w > 0 ? sl->space_w : 640);
    double sy = (double)ch / (double)(sl->space_h > 0 ? sl->space_h : 480);
    int cols = 2, col_w = 260, total_h = 0;
    compute_ach_grid_metrics(sl, cw, ch, &cols, &col_w, &total_h);
    int gx0 = (int)(sl->grid.x * sx + 0.5);
    int cg = (int)(sl->grid.col_gap * sx + 0.5);
    int tpad = (int)(sl->grid.top_pad * sy + 0.5);
    int rgap = (int)(sl->grid.row_gap * sy + 0.5);
    int item_h = (int)(sl->grid.item_h * sy + 0.5);
    int count = g_ach_card_count;
    for (int i = 0; i < count; ++i) {
        int r = i / cols, c = i % cols;
        int ix = gx0 + c * (col_w + cg);
        int iy = vp.top + tpad + r * (item_h + rgap) - g_scroll_y;
        if (lx >= ix && lx < ix + col_w && ly >= iy && ly < iy + item_h) return i;
    }
    return -1;
}

static void toggle_reward_at(int idx)
{
    if (idx < 0 || idx >= ZAC_REWARD_COUNT || !is_reward_unlocked(idx)) return;
    ZacSaveFile *sv = cur_save();
    const ZacRewardDef *rw = &k_rewards[idx];
    if (rw->cat == REW_CAT_SKIN) {
        sv->equipped_skin = (sv->equipped_skin == rw->val) ? 0 : rw->val;
        g_cached_gun_skin = -1;
    }
    else if (rw->cat == REW_CAT_TITLE) sv->equipped_title = (sv->equipped_title == rw->val) ? 0 : rw->val;
    else if (rw->cat == REW_CAT_MUTATOR) sv->mutator_mask ^= (uint32_t)rw->val;
    else if (rw->cat == REW_CAT_VFX) sv->equipped_vfx ^= rw->val;
    else if (rw->cat == REW_CAT_PERK) {
        sv->perk_mask ^= (uint32_t)rw->val;
        void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
        apply_current_cursor_now(app);
    }
    logf_("Reward toggled: %s (skin=%d vfx=%d title=%d mut=0x%x perk=0x%x)",
          rw->id, sv->equipped_skin, sv->equipped_vfx, sv->equipped_title, sv->mutator_mask, sv->perk_mask);
    save_profile_state();
}

static LRESULT CALLBACK hk_WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_DESTROY || msg == WM_CLOSE) {
        g_modal_mode = ZAC_MODAL_NONE;
        g_mm_btns_hidden = 0;
        g_cur_mm = NULL;
        g_cur_board = NULL;
        return g_orig_wndproc ? CallWindowProcA(g_orig_wndproc, hwnd, msg, wp, lp)
                              : DefWindowProcA(hwnd, msg, wp, lp);
    }

    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
    void *live_mm = get_live_mm(app);
    void *live_board = get_live_board(app);
    int W, H, cw, ch, xo, yo;
    get_screen_metrics(app, &W, &H, &cw, &ch, &xo, &yo);

    if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT && (cur_save()->perk_mask & 1u) != 0) {
        apply_current_cursor_now(app);
        return TRUE;
    }

    if (msg == WM_MOUSEMOVE) {
        int fx_m = 0, fy_m = 0;
        client_to_game_fb(hwnd, lp, W, H, &fx_m, &fy_m);
        g_mouse_fx = fx_m;
        g_mouse_fy = fy_m;

        if (g_toast_head != g_toast_tail && g_toast_spawned && g_lay.ach.toast_cfg.visible) {
            int th = pt_in_rect(fx_m, fy_m, &g_toast_last_rc);
            int chv = (g_lay.ach.toast_cfg.close_btn && pt_in_rect(fx_m, fy_m, &g_toast_close_rc));
            if (th != g_toast_hovered || chv != g_toast_close_hovered) {
                g_toast_hovered = th;
                g_toast_close_hovered = chv;
                if (g_fnSetCursor && app) g_fnSetCursor(app, chv ? 1 : 0);
                if (live_mm && g_modal_mode == ZAC_MODAL_NONE) mark_dirty(live_mm);
            }
        }
    }

    /* Anti-misfire [X] close & MainMenu click-to-open for active toast (in game FB coords!) */
    if (g_toast_head != g_toast_tail && g_toast_spawned && g_lay.ach.toast_cfg.visible) {
        if (msg == WM_LBUTTONDOWN) {
            int fx = 0, fy = 0;
            client_to_game_fb(hwnd, lp, W, H, &fx, &fy);
            if (g_lay.ach.toast_cfg.close_btn && pt_in_rect(fx, fy, &g_toast_close_rc)) {
                g_toast_close_pressed = 1;
                return 0; /* Consume click so frog NEVER misfires */
            }
            if (g_modal_mode == ZAC_MODAL_NONE && app && is_mm_front_and_clear(app) &&
                pt_in_rect(fx, fy, &g_toast_last_rc)) {
                dismiss_active_toast();
                set_modal_mode(ZAC_MODAL_ACHIEVEMENTS);
                return 0;
            }
        } else if (msg == WM_LBUTTONUP && g_toast_close_pressed) {
            int fx = 0, fy = 0;
            client_to_game_fb(hwnd, lp, W, H, &fx, &fy);
            g_toast_close_pressed = 0;
            if (pt_in_rect(fx, fy, &g_toast_close_rc)) {
                dismiss_active_toast();
                if (g_fnSetCursor && app) g_fnSetCursor(app, 0);
                if (live_mm) mark_dirty(live_mm);
            }
            return 0;
        }
    }

    if (live_board && g_modal_mode == ZAC_MODAL_NONE &&
        ((msg == WM_RBUTTONDOWN) || (msg == WM_KEYDOWN && wp == VK_SPACE && ((lp & 0x40000000L) == 0)))) {
        uint32_t wb = zuma_abi_widget_bias();
        if (!IsBadReadPtr(live_board, 0xD0u + wb) &&
            *(const int *)((const uint8_t *)live_board + 0xC8u + wb) == 1 &&
            *(const int *)((const uint8_t *)live_board + 0xCCu + wb) == 0) {
            g_obs_swap_count++;
        }
    }

    if (g_modal_mode != ZAC_MODAL_NONE && (live_mm || g_opt_dlg || g_modal_from_options)) {
        const ZacScreenLayout *sl = (g_modal_mode == ZAC_MODAL_REWARDS || g_modal_mode == ZAC_MODAL_CARD) ? &g_lay.rew : &g_lay.ach;
        RECT br, rr, sb;
        project_rect(&sl->back_btn,  sl->space_w, sl->space_h, cw, ch, &br);
        project_rect(&sl->right_btn, sl->space_w, sl->space_h, cw, ch, &rr);
        project_rect(&sl->scrollbar, sl->space_w, sl->space_h, cw, ch, &sb);
        int right_vis = (g_modal_mode != ZAC_MODAL_CARD && sl->right_btn.visible);
        RECT card_rc, exp_rc;
        if (g_modal_mode == ZAC_MODAL_CARD) {
            compute_trophy_card_rects(sl, cw, ch, &card_rc, &exp_rc);
            g_export_btn_rc = exp_rc;
        }

        if (msg == WM_KEYDOWN) {
            if (wp == VK_ESCAPE) {
                zac_play_button_click(app);
                int next_m = (g_modal_mode == ZAC_MODAL_CARD) ? ZAC_MODAL_REWARDS
                           : (g_modal_mode == ZAC_MODAL_REWARDS ? ZAC_MODAL_ACHIEVEMENTS : ZAC_MODAL_NONE);
                set_modal_mode(next_m);
                return 0;
            }
            if (g_modal_mode == ZAC_MODAL_CARD) return 0;
            if (wp == VK_DOWN)  { g_scroll_y += 36; if (g_scroll_y > g_max_scroll_y) g_scroll_y = g_max_scroll_y; mark_modal_dirty(app); return 0; }
            if (wp == VK_UP)    { g_scroll_y -= 36; if (g_scroll_y < 0) g_scroll_y = 0; mark_modal_dirty(app); return 0; }
            if (wp == VK_NEXT)  { g_scroll_y += 180; if (g_scroll_y > g_max_scroll_y) g_scroll_y = g_max_scroll_y; mark_modal_dirty(app); return 0; }
            if (wp == VK_PRIOR) { g_scroll_y -= 180; if (g_scroll_y < 0) g_scroll_y = 0; mark_modal_dirty(app); return 0; }
            if (wp == VK_HOME)  { g_scroll_y = 0; mark_modal_dirty(app); return 0; }
            if (wp == VK_END)   { g_scroll_y = g_max_scroll_y; mark_modal_dirty(app); return 0; }
        } else if (msg == WM_MOUSEWHEEL) {
            if (g_modal_mode == ZAC_MODAL_CARD) return 0;
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            g_wheel_accum += delta * 44;
            int step = g_wheel_accum / 120;
            g_wheel_accum -= step * 120;
            g_scroll_y -= step;
            if (g_scroll_y < 0) { g_scroll_y = 0; g_wheel_accum = 0; }
            if (g_scroll_y > g_max_scroll_y) { g_scroll_y = g_max_scroll_y; g_wheel_accum = 0; }
            mark_modal_dirty(app);
            return 0;
        } else if (msg == WM_MOUSEMOVE) {
            int lx = 0, ly = 0;
            client_to_local_mm(hwnd, lp, &lx, &ly);
            if (g_modal_mode == ZAC_MODAL_CARD) {
                int nb = (sl->back_btn.visible && pt_in_rect(lx, ly, &br)) ? (g_back_state == 2 ? 2 : 1) : 0;
                int ne = pt_in_rect(lx, ly, &exp_rc) ? (g_export_btn_state == 2 ? 2 : 1) : 0;
                if (nb != g_back_state || ne != g_export_btn_state) {
                    g_back_state = nb;
                    g_export_btn_state = ne;
                    if (g_fnSetCursor && app) g_fnSetCursor(app, (nb || ne) ? 1 : 0);
                    mark_modal_dirty(app);
                }
                return 0;
            }
            if (g_dragging_sb && g_max_scroll_y > 0) {
                int sh = (int)(sb.bottom - sb.top);
                int dy = ly - g_drag_start_y;
                g_scroll_y = g_drag_start_scroll + (dy * g_max_scroll_y) / (sh > 32 ? sh - 24 : 32);
                if (g_scroll_y < 0) g_scroll_y = 0;
                if (g_scroll_y > g_max_scroll_y) g_scroll_y = g_max_scroll_y;
                mark_modal_dirty(app);
                return 0;
            }
            int nb = (sl->back_btn.visible && pt_in_rect(lx, ly, &br)) ? (g_back_state == 2 ? 2 : 1) : 0;
            int nr = (right_vis && pt_in_rect(lx, ly, &rr)) ? (g_right_state == 2 ? 2 : 1) : 0;
            int hi = hit_test_grid_item(sl, lx, ly, cw, ch);
            int na = 0;
            if (g_modal_mode == ZAC_MODAL_ACHIEVEMENTS && hi >= 0 && hi < g_ach_card_count && g_ach_cards[hi].count > 1) {
                RECT vp_m; project_rect(&sl->viewport, sl->space_w, sl->space_h, cw, ch, &vp_m);
                double sx_m = (double)cw / (double)(sl->space_w > 0 ? sl->space_w : 640);
                double sy_m = (double)ch / (double)(sl->space_h > 0 ? sl->space_h : 480);
                double us_m = (sx_m < sy_m) ? sx_m : sy_m;
                int cols_m = 2, col_w_m = 260, th_m = 0;
                compute_ach_grid_metrics(sl, cw, ch, &cols_m, &col_w_m, &th_m);
                int ix_m = (int)(sl->grid.x * sx_m + 0.5) + (hi % cols_m) * (col_w_m + (int)(sl->grid.col_gap * sx_m + 0.5));
                int ih_m = (int)(sl->grid.item_h * sy_m + 0.5);
                int iy_m = vp_m.top + (int)(sl->grid.top_pad * sy_m + 0.5) + (hi / cols_m) * (ih_m + (int)(sl->grid.row_gap * sy_m + 0.5)) - g_scroll_y;
                RECT prc, nrc;
                get_ach_card_arrow_rects(ix_m, iy_m, col_w_m, ih_m, us_m, sy_m, &prc, &nrc, NULL);
                if (pt_in_rect(lx, ly, &prc)) na = -1;
                else if (pt_in_rect(lx, ly, &nrc)) na = 1;
            }
            if (nb != g_back_state || nr != g_right_state || hi != g_hover_item || na != g_hover_arrow) {
                g_back_state = nb; g_right_state = nr; g_hover_item = hi; g_hover_arrow = na;
                int hand = (nb || nr || (g_modal_mode == ZAC_MODAL_REWARDS && hi >= 0) ||
                           (g_modal_mode == ZAC_MODAL_ACHIEVEMENTS && hi >= 0 && hi < g_ach_card_count && g_ach_cards[hi].count > 1));
                if (g_fnSetCursor && app) g_fnSetCursor(app, hand ? 1 : 0);
                mark_modal_dirty(app);
            }
            return 0;
        } else if (msg == WM_LBUTTONDOWN) {
            int lx = 0, ly = 0;
            client_to_local_mm(hwnd, lp, &lx, &ly);
            if (sl->back_btn.visible && pt_in_rect(lx, ly, &br)) { zac_play_button_click(app); g_back_state = 2; mark_modal_dirty(app); return 0; }
            if (g_modal_mode == ZAC_MODAL_CARD) {
                if (pt_in_rect(lx, ly, &exp_rc)) { zac_play_button_click(app); g_export_btn_state = 2; mark_modal_dirty(app); }
                return 0;
            }
            if (right_vis && pt_in_rect(lx, ly, &rr)) { zac_play_button_click(app); g_right_state = 2; mark_modal_dirty(app); return 0; }
            if (sl->scrollbar.visible && g_max_scroll_y > 0) {
                RECT sbh = { sb.left - 10, sb.top, sb.right + 10, sb.bottom };
                if (pt_in_rect(lx, ly, &sbh)) {
                    g_dragging_sb = 1;
                    g_drag_start_y = ly;
                    g_drag_start_scroll = g_scroll_y;
                    return 0;
                }
            }
            int hi = hit_test_grid_item(sl, lx, ly, cw, ch);
            if (g_modal_mode == ZAC_MODAL_REWARDS && hi >= 0) {
                g_selected_reward = hi;
                if (is_reward_unlocked(hi)) { zac_play_button_click(app); toggle_reward_at(hi); }
                mark_modal_dirty(app);
            } else if (g_modal_mode == ZAC_MODAL_ACHIEVEMENTS && hi >= 0 && hi < g_ach_card_count && g_ach_cards[hi].count > 1) {
                const ZacAchCard *card = &g_ach_cards[hi];
                int cur_p = get_card_disp_idx(hi, card, cur_save());
                RECT vp_m; project_rect(&sl->viewport, sl->space_w, sl->space_h, cw, ch, &vp_m);
                double sx_m = (double)cw / (double)(sl->space_w > 0 ? sl->space_w : 640);
                double sy_m = (double)ch / (double)(sl->space_h > 0 ? sl->space_h : 480);
                double us_m = (sx_m < sy_m) ? sx_m : sy_m;
                int cols_m = 2, col_w_m = 260, th_m = 0;
                compute_ach_grid_metrics(sl, cw, ch, &cols_m, &col_w_m, &th_m);
                int ix_m = (int)(sl->grid.x * sx_m + 0.5) + (hi % cols_m) * (col_w_m + (int)(sl->grid.col_gap * sx_m + 0.5));
                int ih_m = (int)(sl->grid.item_h * sy_m + 0.5);
                int iy_m = vp_m.top + (int)(sl->grid.top_pad * sy_m + 0.5) + (hi / cols_m) * (ih_m + (int)(sl->grid.row_gap * sy_m + 0.5)) - g_scroll_y;
                RECT prc, nrc;
                get_ach_card_arrow_rects(ix_m, iy_m, col_w_m, ih_m, us_m, sy_m, &prc, &nrc, NULL);
                if (pt_in_rect(lx, ly, &prc)) {
                    if (cur_p > 0) { zac_play_button_click(app); g_ach_card_peek[hi] = (int8_t)(cur_p - 1); }
                } else if (pt_in_rect(lx, ly, &nrc)) {
                    if (cur_p + 1 < card->count) { zac_play_button_click(app); g_ach_card_peek[hi] = (int8_t)(cur_p + 1); }
                } else {
                    zac_play_button_click(app);
                    g_ach_card_peek[hi] = (int8_t)((cur_p + 1) % card->count);
                }
                g_hover_item = hi;
                mark_modal_dirty(app);
            }
            return 0;
        } else if (msg == WM_LBUTTONUP) {
            int lx = 0, ly = 0;
            client_to_local_mm(hwnd, lp, &lx, &ly);
            g_dragging_sb = 0;
            if (g_back_state == 2 && pt_in_rect(lx, ly, &br)) {
                int next_m = (g_modal_mode == ZAC_MODAL_CARD) ? ZAC_MODAL_REWARDS
                           : (g_modal_mode == ZAC_MODAL_REWARDS ? ZAC_MODAL_ACHIEVEMENTS : ZAC_MODAL_NONE);
                set_modal_mode(next_m);
                return 0;
            }
            if (g_modal_mode == ZAC_MODAL_CARD) {
                int was_exp = (g_export_btn_state == 2);
                g_export_btn_state = 0;
                g_back_state = 0;
                if (was_exp && pt_in_rect(lx, ly, &exp_rc)) {
                    export_trophy_card_jpg_dialog(hwnd, app);
                }
                mark_modal_dirty(app);
                return 0;
            }
            if (right_vis && g_right_state == 2 && pt_in_rect(lx, ly, &rr)) {
                if (g_modal_mode == ZAC_MODAL_ACHIEVEMENTS) set_modal_mode(ZAC_MODAL_REWARDS);
                else set_modal_mode(ZAC_MODAL_CARD);
                return 0;
            }
            g_back_state = 0; g_right_state = 0;
            mark_modal_dirty(app);
            return 0;
        } else if (msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP) {
            return 0;
        }
    } else if (app && is_mm_front_and_clear(app)) {
        if (msg == WM_MOUSEMOVE) {
            int lx = 0, ly = 0;
            client_to_local_mm(hwnd, lp, &lx, &ly);
            int hit = hit_test_trophies(lx, ly, W, H, cw, ch, xo, yo);
            int ns = hit ? (g_trophies_state == 2 ? 2 : 1) : 0;
            if (ns != g_trophies_state) {
                if (g_trophies_state == 0 && ns == 1) zac_play_mm_hover(app);
                g_trophies_state = ns;
                if (g_fnSetCursor) g_fnSetCursor(app, hit ? 1 : 0);
                mark_dirty(live_mm);
            }
        } else if (msg == WM_LBUTTONDOWN) {
            int lx = 0, ly = 0;
            client_to_local_mm(hwnd, lp, &lx, &ly);
            if (hit_test_trophies(lx, ly, W, H, cw, ch, xo, yo)) {
                zac_play_button_click(app);
                g_trophies_state = 2;
                mark_dirty(live_mm);
                return 0;
            }
        } else if (msg == WM_LBUTTONUP) {
            int lx = 0, ly = 0;
            client_to_local_mm(hwnd, lp, &lx, &ly);
            if (g_trophies_state == 2) {
                g_trophies_state = 0;
                if (hit_test_trophies(lx, ly, W, H, cw, ch, xo, yo)) {
                    set_modal_mode(ZAC_MODAL_ACHIEVEMENTS);
                    return 0;
                }
                mark_dirty(live_mm);
            }
        }
    }

    return g_orig_wndproc ? CallWindowProcA(g_orig_wndproc, hwnd, msg, wp, lp)
                          : DefWindowProcA(hwnd, msg, wp, lp);
}

static void on_drawscreen_tick(void *wm)
{
    (void)wm;
    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
    if (!app) return;

    if (!g_orig_wndproc) {
        HWND h = zhu_app_hwnd(app);
        if (h && IsWindow(h)) {
            g_hwnd = h;
            g_orig_wndproc = (WNDPROC)SetWindowLongA(h, GWL_WNDPROC, (LONG)(uintptr_t)hk_WndProc);
            logf_("Subclassed HWND %p (orig=%p)", h, g_orig_wndproc);
        }
    }

    void *mm = get_live_mm(app);
    g_cur_mm = mm;
    if (mm) {
        ensure_images_loaded(app);
        hook_live_widget_draw(mm, &g_orig_mm_draw, &g_mm_vt_slot, hk_MainMenu_Draw, "MainMenu");
        if (g_modal_mode == ZAC_MODAL_NONE && cur_save()->equipped_title >= 2 && is_mm_front_and_clear(app) && zac_is_visual3d_enabled()) {
            mark_dirty(mm);
        }
    } else if (g_modal_mode != ZAC_MODAL_NONE && !(g_modal_from_options && g_opt_dlg)) {
        g_modal_mode = ZAC_MODAL_NONE;
        g_modal_from_options = 0;
        g_mm_btns_hidden = 0;
        g_trophies_state = 0;
        g_dragging_sb = 0;
    }

    if (g_modal_mode == ZAC_MODAL_CARD && zac_is_visual3d_enabled()) {
        mark_modal_dirty(app);
    }

    void *board = get_live_board(app);
    g_cur_board = board;
    if (board) {
        ensure_images_loaded(app);
        hook_live_widget_draw(board, &g_orig_board_draw, &g_board_vt_slot, hk_Board_Draw, "Board");
    }

    zac_observe_frame(app);
}

static __attribute__((used)) uint8_t __attribute__((thiscall)) hk_DrawScreen(void *wm)
{
    on_drawscreen_tick(wm);
    ZacWmDrawScreenFn orig = (ZacWmDrawScreenFn)(uintptr_t)g_hk_drawscreen.trampoline;
    return orig ? orig(wm) : 0;
}

static void __stdcall zac_ds_tick_steam(void *wm) { on_drawscreen_tick(wm); }
static void (__stdcall *s_fn_ds_steam)(void *) = zac_ds_tick_steam;

__attribute__((naked)) static void hk_DrawScreen_Steam(void)
{
    __asm__ __volatile__(
        "pushl %%ecx\n\t"
        "pushl %%edx\n\t"
        "pushl %%edi\n\t"
        "call *%[fn]\n\t"
        "popl %%edx\n\t"
        "popl %%ecx\n\t"
        "jmp *%[tramp]\n\t"
        :
        : [fn] "m" (s_fn_ds_steam),
          [tramp] "m" (g_hk_drawscreen.trampoline)
        : "memory"
    );
}

/* ------------------------------ Initialization ------------------------------ */

static int should_activate(void)
{
    HMODULE hZdc = GetModuleHandleA("zumadllchecker.dll");
    if (hZdc) {
        typedef int (__cdecl *Fn)(const char *);
        Fn fn = (Fn)(uintptr_t)GetProcAddress(hZdc, "ZDC_IsModuleEnabled");
        if (fn && !fn("zumaachievement.dll")) return 0;
    }
    char conf[MAX_PATH];
    zuma_conf_resolve_read(conf, sizeof(conf));
    if (conf[0] && GetPrivateProfileIntA("Sidecars", "zumaachievement.dll", 1, conf) == 0) {
        return 0;
    }
    return 1;
}

static void *find_fillrect_ptr(void)
{
    if (!zuma_abi_is_vc80()) {
        return zhu_find_unique_pattern("55 8B EC 83 EC 20 56 8B F1 8B 46 2C 85 C0 74 44", "Graphics::FillRect", logf_);
    }
    uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
    if (!base) return NULL;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (memcmp(sec[i].Name, ".zdata", 6) == 0) {
            const uint8_t *zd = base + sec[i].VirtualAddress;
            DWORD zsz = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
            for (DWORD off = 0; off + 0x50 <= zsz; off += 4) {
                uint32_t m = 0;
                memcpy(&m, zd + off, 4);
                if (m == 0x53455A52u) { /* 'ZRES' ZTable */
                    void *fr = NULL;
                    memcpy(&fr, zd + off + 0x10u, sizeof(void *));
                    return fr;
                }
            }
        }
    }
    return NULL;
}

static void **resolve_frog_top_cover_ptr(const uint8_t *gun_draw)
{
    if (!gun_draw) return NULL;
    /* Scan Gun::Draw for 'push 0; push 0x2a; push 0x17' (6A 00 6A 2A 6A 17),
     * or VC70 'push 0x2a; push 0x17' (6A 2A 6A 17). Walk backwards up to 16 bytes
     * for A1 <imm32> or 8B 0D/15/1D/2D/35/3D <imm32> inside writable .data. */
    uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
    uintptr_t data_lo = 0, data_hi = 0;
    if (base) {
        IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
        IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
        IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
            if (memcmp(sec[i].Name, ".data", 5) == 0) {
                data_lo = (uintptr_t)(base + sec[i].VirtualAddress);
                data_hi = data_lo + (sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData);
            }
        }
    }
    if (IsBadReadPtr(gun_draw, 0x200u)) return NULL;
    for (int i = 0x80; i < 0x1F0; ++i) {
        if (gun_draw[i] == 0x6A && gun_draw[i + 1] == 0x2A && gun_draw[i + 2] == 0x6A && gun_draw[i + 3] == 0x17) {
            for (int b = i - 5; b >= i - 24 && b >= 0; --b) {
                uint32_t gva = 0;
                if (gun_draw[b] == 0xA1) {
                    memcpy(&gva, gun_draw + b + 1, 4);
                } else if (gun_draw[b] == 0x8B &&
                           (gun_draw[b + 1] == 0x0D || gun_draw[b + 1] == 0x15 || gun_draw[b + 1] == 0x1D ||
                            gun_draw[b + 1] == 0x2D || gun_draw[b + 1] == 0x35 || gun_draw[b + 1] == 0x3D)) {
                    memcpy(&gva, gun_draw + b + 2, 4);
                }
                if (gva && (!data_lo || ((uintptr_t)gva >= data_lo && (uintptr_t)gva + sizeof(void *) <= data_hi))) {
                    return (void **)(uintptr_t)gva;
                }
            }
        }
    }
    return NULL;
}

static ZHU_Hook g_hk_imagelib_getimg;
static ZHU_Hook g_hk_loading_thread;
static ZHU_Hook g_hk_get_num_res;
static volatile LONG s_zac_in_synth = 0;
static volatile LONG g_in_loading_thread = 0;
static volatile LONG g_added_preload_tasks = 0;
static uint32_t g_off_num_tasks = 0x514u;
static uint32_t g_off_done_tasks = 0x518u;
static uint32_t g_off_load_failed = 0x503u;
#define ZAC_LOADER_EXTRA_STEPS 25

typedef void (__attribute__((thiscall)) *ZacLoadingThreadFn)(void *app);
typedef int  (__attribute__((thiscall)) *ZacGetNumResFn)(void *resmgr, void *group_str);

static void zac_strip_rel_stem(const char *rel_path, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!rel_path) return;
    size_t n = strlen(rel_path);
    if (n >= 4 && (_stricmp(rel_path + n - 4, ".jpg") == 0 ||
                   _stricmp(rel_path + n - 4, ".gif") == 0 ||
                   _stricmp(rel_path + n - 4, ".png") == 0)) {
        n -= 4;
    } else if (n >= 5 && (_stricmp(rel_path + n - 5, ".jpeg") == 0 ||
                          _stricmp(rel_path + n - 5, ".webp") == 0)) {
        n -= 5;
    }
    if (n >= cap) n = cap - 1;
    memcpy(out, rel_path, n);
    out[n] = '\0';
}

static bool zac_io_load_rgb(void *ctx, const char *rel_path, ZcProcBuf *out_rgb)
{
    ZasGetImageFn orig = (ZasGetImageFn)ctx;
    if (!orig || !rel_path || !out_rgb) return false;
    out_rgb->w = 0; out_rgb->h = 0; out_rgb->data = NULL;
    char stem[160];
    zac_strip_rel_stem(rel_path, stem, sizeof(stem));
    ZasImageLibImg *im = zas_call_orig_or_webp_base(orig, stem, 0);
    if (!im) return false;
    size_t np = (size_t)im->mWidth * (size_t)im->mHeight;
    uint8_t *rgb = (uint8_t *)malloc(np * 3u);
    if (!rgb) { zas_free_image(im); return false; }
    for (size_t i = 0; i < np; ++i) {
        uint32_t px = im->mBits[i];
        rgb[i * 3u + 0] = (uint8_t)((px >> 16) & 0xFFu);
        rgb[i * 3u + 1] = (uint8_t)((px >>  8) & 0xFFu);
        rgb[i * 3u + 2] = (uint8_t)( px        & 0xFFu);
    }
    out_rgb->w = im->mWidth;
    out_rgb->h = im->mHeight;
    out_rgb->data = rgb;
    zas_free_image(im);
    return true;
}

static bool zac_io_load_gray(void *ctx, const char *rel_path, ZcProcBuf *out_gray)
{
    ZasGetImageFn orig = (ZasGetImageFn)ctx;
    if (!orig || !rel_path || !out_gray) return false;
    out_gray->w = 0; out_gray->h = 0; out_gray->data = NULL;
    char stem[160];
    zac_strip_rel_stem(rel_path, stem, sizeof(stem));
    ZasImageLibImg *im = zas_call_orig_or_webp_base(orig, stem, 0);
    if (!im) return false;
    size_t np = (size_t)im->mWidth * (size_t)im->mHeight;
    uint8_t *g = (uint8_t *)malloc(np);
    if (!g) { zas_free_image(im); return false; }
    for (size_t i = 0; i < np; ++i) {
        uint32_t px = im->mBits[i];
        uint8_t a = (uint8_t)((px >> 24) & 0xFFu);
        uint8_t r = (uint8_t)((px >> 16) & 0xFFu);
        uint8_t gr = (uint8_t)((px >>  8) & 0xFFu);
        uint8_t b = (uint8_t)( px        & 0xFFu);
        if (a < 255u && r == 255u && gr == 255u && b == 255u) {
            g[i] = a;
        } else {
            g[i] = (uint8_t)((r * 77u + gr * 150u + b * 29u) >> 8);
        }
    }
    out_gray->w = im->mWidth;
    out_gray->h = im->mHeight;
    out_gray->data = g;
    zas_free_image(im);
    return true;
}

static void zac_synth_log_cb(const char *msg)
{
    if (msg && msg[0]) logf_("%s", msg);
}

static int zac_is_ach_synth_stem(const char *stem)
{
    static const char *const k_exact[] = {
        "ach_screen_bg",
        "ach_toast_bg", "ach_btn_back_3state", "ach_btn_rewards_3state", "ach_btn_card_3state",
        "ach_tile_frames_44", "ach_tier_pips_8",
        "ach_mm_trophies_6x3_sheet", "ach_card_trophies_6x1_sheet",
        "ach_icons_atlas_40", "ach_icons_atlas_locked_40",
        "ach_reward_icons_40", "ach_reward_icons_locked_40"
    };
    for (size_t i = 0; i < sizeof(k_exact) / sizeof(k_exact[0]); ++i) {
        if (strcmp(stem, k_exact[i]) == 0) return 1;
    }
    if (strncmp(stem, "ach_frog_", 9) == 0) {
        static const char *const k_skins[5] = { "emerald", "obsidian", "sungod", "cosmic", "prismatic" };
        for (int s = 0; s < 5; ++s) {
            size_t sl = strlen(k_skins[s]);
            if (strncmp(stem + 9, k_skins[s], sl) == 0) {
                const char *suf = stem + 9 + sl;
                if (suf[0] == '\0' || strcmp(suf, "_top") == 0 ||
                    strcmp(suf, "_tongue") == 0 || strcmp(suf, "_eyeblink") == 0) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

/* Eye-safe & dark-outline-safe fallback tint strictly for third-party mods with non-108x108 frogs */
static void zac_tint_frog_inplace_v2(ZasImageLibImg *img, int skin_id, int mask_eyes, int x_off, int y_off)
{
    if (!img || !img->mBits) return;
    int w = img->mWidth, h = img->mHeight;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t i = (size_t)y * (size_t)w + (size_t)x;
            uint32_t px = img->mBits[i];
            uint32_t a = px & 0xFF000000u;
            if (a == 0u) continue;
            if (mask_eyes && is_frog_eyeball_px(x + x_off, y + y_off)) continue;
            uint8_t r = (uint8_t)((px >> 16) & 0xFFu);
            uint8_t g = (uint8_t)((px >>  8) & 0xFFu);
            uint8_t b = (uint8_t)( px        & 0xFFu);
            int lum = (r * 77 + g * 150 + b * 29) >> 8;
            if (lum < 34) continue;
            double hh, ss, vv;
            zas_rgb_to_hsv(r, g, b, &hh, &ss, &vv);
            double nh = hh, ns = ss, nv = vv;
            if (skin_id == 1) {
                nh = 142.0 + (hh - 100.0) * 0.25; ns = zas_clamp01(ss * 1.15 + 0.12); nv = zas_clamp01(vv * 1.04);
            } else if (skin_id == 2) {
                nh = 28.0; ns = zas_clamp01(ss * 0.28 + 0.08); nv = zas_clamp01(vv * 0.56);
            } else if (skin_id == 3) {
                nh = 44.0 + (hh - 60.0) * 0.18; ns = zas_clamp01(ss * 1.10 + 0.22); nv = zas_clamp01(vv * 1.10);
            } else if (skin_id == 4) {
                nh = 262.0 + sin((double)x * 0.09 + (double)y * 0.07) * 28.0;
                ns = zas_clamp01(ss * 0.90 + 0.26); nv = zas_clamp01(vv * 0.88 + 0.08);
            } else {
                nh = fmod(((double)x + (double)y) * 4.2, 360.0);
                ns = zas_clamp01(0.55 + ss * 0.35); nv = zas_clamp01(vv * 1.06 + 0.06);
            }
            uint8_t ro, go, bo;
            zas_hsv_to_rgb(nh, ns, nv, &ro, &go, &bo);
            img->mBits[i] = a | ((uint32_t)ro << 16) | ((uint32_t)go << 8) | (uint32_t)bo;
        }
    }
}

static ZasImageLibImg *zac_pack_rgba_to_imagelib(const uint8_t *rgba, int w, int h)
{
    ZasImageLibImg *dst = zas_alloc_image(w, h, logf_);
    if (!dst) return NULL;
    size_t np = (size_t)w * (size_t)h;
    for (size_t i = 0; i < np; ++i) {
        uint32_t r = rgba[i * 4u + 0];
        uint32_t g = rgba[i * 4u + 1];
        uint32_t b = rgba[i * 4u + 2];
        uint32_t a = rgba[i * 4u + 3];
        dst->mBits[i] = (a << 24) | (r << 16) | (g << 8) | b;
    }
    return dst;
}

static int zac_img_is_all_opaque(const ZasImageLibImg *img)
{
    if (!img || !img->mBits || img->mWidth <= 0 || img->mHeight <= 0) return 0;
    size_t np = (size_t)img->mWidth * (size_t)img->mHeight;
    for (size_t i = 0; i < np; ++i) {
        if (((img->mBits[i] >> 24) & 0xFFu) < 254u) return 0;
    }
    return 1;
}

/* Dual-mode conditional alpha for ach_frog_*:
 *  - Conditional 1: separate _ach_frog_* exists -> img already has alpha -> untouched.
 *  - Conditional 2: only RGB ach_frog_*.jpg exists -> pull unified alpha from active mod's frogpad/hatchback/tongue/eyeblink.
 */
static void zac_apply_unified_frog_alpha(ZasGetImageFn orig, const char *stem, ZasImageLibImg *img)
{
    if (!orig || !stem || strncmp(stem, "ach_frog_", 9) != 0) return;
    if (!img || !img->mBits || img->mWidth <= 0 || img->mHeight <= 0) return;
    if (!zac_img_is_all_opaque(img)) return;

    static const char *const k_skins[5] = { "emerald", "obsidian", "sungod", "cosmic", "prismatic" };
    const char *suf = NULL;
    for (int s = 0; s < 5; ++s) {
        size_t sl = strlen(k_skins[s]);
        if (strncmp(stem + 9, k_skins[s], sl) == 0) { suf = stem + 9 + sl; break; }
    }
    if (!suf) return;

    const char *alpha_stem = NULL, *fallback_donor = NULL;
    if (suf[0] == '\0')                { alpha_stem = "images/_SMALLFROGonPAD"; fallback_donor = "images/SMALLFROGonPAD"; }
    else if (strcmp(suf, "_top") == 0) { alpha_stem = "images/_hatchback";      fallback_donor = "images/hatchback"; }
    else if (strcmp(suf, "_tongue") == 0)   { alpha_stem = "images/_tongue";    fallback_donor = "images/tongue"; }
    else if (strcmp(suf, "_eyeblink") == 0) { alpha_stem = "images/_eyeblink";  fallback_donor = "images/eyeblink"; }
    else return;

    int use_luma = 1;
    ZasImageLibImg *am = zas_call_orig_or_webp_base(orig, alpha_stem, 0);
    if (!am) {
        use_luma = 0;
        am = zas_call_orig_or_webp_base(orig, fallback_donor, 1);
    }
    if (!am || !am->mBits || am->mWidth <= 0 || am->mHeight <= 0 ||
        (!use_luma && strcmp(suf, "_eyeblink") == 0 && zac_img_is_all_opaque(am))) {
        if (am) zas_free_image(am);
        if (strcmp(suf, "_eyeblink") == 0) {
            int dw = img->mWidth, dh = img->mHeight;
            int corners[4][2] = { {0, 0}, {dw - 1, 0}, {0, dh - 1}, {dw - 1, dh - 1} };
            int black_corners = 1;
            for (int c = 0; c < 4; ++c) {
                uint32_t cp = img->mBits[(size_t)corners[c][1] * (size_t)dw + (size_t)corners[c][0]];
                uint32_t sum = ((cp >> 16) & 0xFFu) + ((cp >> 8) & 0xFFu) + (cp & 0xFFu);
                if (sum >= 24u) { black_corners = 0; break; }
            }
            if (black_corners) {
                for (int i = 0; i < dw * dh; ++i) {
                    uint32_t px = img->mBits[i];
                    uint32_t r = (px >> 16) & 0xFFu;
                    uint32_t g = (px >> 8)  & 0xFFu;
                    uint32_t b = px & 0xFFu;
                    uint32_t mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
                    uint32_t a = (mx < 12u) ? 0u : (mx >= 28u ? 255u : ((mx - 12u) * 255u) / 16u);
                    img->mBits[i] = (px & 0x00FFFFFFu) | (a << 24);
                }
            }
        }
        return;
    }

    int dw = img->mWidth, dh = img->mHeight;
    int sw = am->mWidth,  sh = am->mHeight;
    for (int y = 0; y < dh; ++y) {
        int sy = (sh == dh) ? y : (y * sh) / dh;
        for (int x = 0; x < dw; ++x) {
            int sx = (sw == dw) ? x : (x * sw) / dw;
            uint32_t spx = am->mBits[(size_t)sy * (size_t)sw + (size_t)sx];
            uint32_t a = use_luma
                ? (((((spx >> 16) & 0xFFu) * 77u) + (((spx >> 8) & 0xFFu) * 150u) + ((spx & 0xFFu) * 29u)) >> 8)
                : ((spx >> 24) & 0xFFu);
            if (a > 255u) a = 255u;
            size_t di = (size_t)y * (size_t)dw + (size_t)x;
            img->mBits[di] = (img->mBits[di] & 0x00FFFFFFu) | (a << 24);
        }
    }
    zas_free_image(am);
}

static void * __cdecl hk_zac_ImageLibGetImage(void *msvc_str, int look_for_alpha)
{
    ZasGetImageFn orig = (ZasGetImageFn)(uintptr_t)g_hk_imagelib_getimg.trampoline;
    void *img = orig ? orig(msvc_str, look_for_alpha) : NULL;
    if (!orig) return img;
    if (InterlockedCompareExchange(&s_zac_in_synth, 1, 0) != 0) return img;

    char req[280] = {0}, stem[128] = {0};
    zhu_read_msvc_string(msvc_str, req, sizeof(req));
    zas_normalize_stem(req, stem, sizeof(stem));

    if (img) {
        if (look_for_alpha && strncmp(stem, "ach_frog_", 9) == 0) {
            zac_apply_unified_frog_alpha(orig, stem, (ZasImageLibImg *)img);
        }
        InterlockedExchange(&s_zac_in_synth, 0);
        return img;
    }

    ZasImageLibImg *out = NULL;
    if (zac_is_ach_synth_stem(stem)) {
        zac_migrate_ach_cache_once();
        out = zas_try_load_cached(orig, stem, look_for_alpha);
        if (out) {
            if (look_for_alpha && strncmp(stem, "ach_frog_", 9) == 0) {
                zac_apply_unified_frog_alpha(orig, stem, out);
            }
            InterlockedExchange(&s_zac_in_synth, 0);
            return out;
        }
        if (!g_synth_sess) {
            ZcAchIoCallbacks io = { (void *)(uintptr_t)orig, zac_io_load_rgb, zac_io_load_gray, NULL, NULL };
            g_synth_sess = zc_ach_session_open(&io, zac_synth_log_cb);
        }
        if (g_synth_sess) {
            uint8_t *rgba = NULL;
            int w = 0, h = 0;
            if (zc_ach_session_build_rgba(g_synth_sess, stem, &rgba, &w, &h) && rgba) {
                out = zac_pack_rgba_to_imagelib(rgba, w, h);
                free(rgba);
                if (out) {
                    InterlockedIncrement(&g_synth_used_count);
                    logf_("Synthesized missing ach asset '%s' (%dx%d) from retail donors", stem, out->mWidth, out->mHeight);
                }
            }
        }
        /* Mod-adaptive fallback for non-108x108 frog geometry or missing session */
        if (!out && strncmp(stem, "ach_frog_", 9) == 0) {
            static const char *const k_skins[5] = { "emerald", "obsidian", "sungod", "cosmic", "prismatic" };
            for (int s = 0; s < 5; ++s) {
                size_t sl = strlen(k_skins[s]);
                if (strncmp(stem + 9, k_skins[s], sl) != 0) continue;
                const char *suf = stem + 9 + sl;
                const char *donor = NULL;
                int mask_eyes = 0, x_off = 0, y_off = 0;
                if (suf[0] == '\0') { donor = "images/smallfrogonpad"; mask_eyes = 1; }
                else if (strcmp(suf, "_top") == 0) { donor = "images/hatchback"; mask_eyes = 1; x_off = 31; y_off = 12; }
                else if (strcmp(suf, "_tongue") == 0) donor = "images/tongue";
                else if (strcmp(suf, "_eyeblink") == 0) donor = "images/eyeblink";
                if (donor) {
                    out = zas_call_orig_or_webp_base(orig, donor, 1);
                    if (!out) out = zas_call_orig_or_webp_base(orig, donor, 0);
                    if (out) {
                        zac_tint_frog_inplace_v2(out, s + 1, mask_eyes, x_off, y_off);
                        InterlockedIncrement(&g_synth_used_count);
                        logf_("Fallback-tinted '%s' (%dx%d) from %s", stem, out->mWidth, out->mHeight, donor);
                    }
                }
                break;
            }
        }
        if (!g_synth_session_pinned && g_synth_sess) {
            zc_ach_session_close(g_synth_sess);
            g_synth_sess = NULL;
        }
        if (out) {
            int is_frog = (strncmp(stem, "ach_frog_", 9) == 0);
            int is_eyeblink = (is_frog && strstr(stem, "_eyeblink") != NULL);
            if (zas_save_cached_image_ex(stem, out, (is_frog && !is_eyeblink), logf_)) {
                zac_write_cache_stamp("cached_images");
                char gdir[MAX_PATH] = {0};
                zuma_get_game_dir(gdir, MAX_PATH);
                if (gdir[0]) {
                    char d[MAX_PATH];
                    snprintf(d, sizeof(d), "%s\\cached_images", gdir);
                    zac_write_cache_stamp(d);
                }
            }
        }
    }

    InterlockedExchange(&s_zac_in_synth, 0);
    return out;
}

static void zac_bump_loader(void *app, int delta)
{
    if (!app || delta <= 0) return;
    InterlockedExchangeAdd((volatile LONG *)((uint8_t *)app + g_off_done_tasks), (LONG)delta);
}

static void preload_all_sidecars_stepped(void *app)
{
    if (!app) return;
    DWORD t0 = GetTickCount();

    /* 1. Cancun12 font (1 step) */
    ensure_cancun_font_loaded(app);
    zac_bump_loader(app, 1);

    /* 2. zumareshandler outscreen borders (1 step) */
    HMODULE hZrh = GetModuleHandleA("zumareshandler.dll");
    if (hZrh) {
        typedef void (__cdecl *ZrhPreloadFn)(void *);
        ZrhPreloadFn fn = (ZrhPreloadFn)(uintptr_t)GetProcAddress(hZrh, "ZRH_PreloadAssets");
        if (fn) fn(app);
    }
    zac_bump_loader(app, 1);

    /* 3. zumacolorblind symbol + golden symbol sheets (2 steps) */
    HMODULE hZcb = GetModuleHandleA("zumacolorblind.dll");
    if (hZcb) {
        typedef void (__cdecl *ZcbPreloadFn)(void);
        ZcbPreloadFn fn = (ZcbPreloadFn)(uintptr_t)GetProcAddress(hZcb, "ZCB_PreloadAssets");
        if (fn) fn();
    }
    zac_bump_loader(app, 2);

    /* 4. All achievement textures + 5 frog skins + 3 VFX canvases (21 steps) */
    ensure_images_loaded_stepped(app, zac_bump_loader);

    /* Ensure LoaderBar reaches exact 100% cleanly */
    LONG total = *(volatile LONG *)((uint8_t *)app + g_off_num_tasks);
    if (total > 0) {
        InterlockedExchange((volatile LONG *)((uint8_t *)app + g_off_done_tasks), total);
    }
    logf_("LoadingThread sidecar preload complete in %lums (tasks=%ld, synth=%ld)",
          (unsigned long)(GetTickCount() - t0), (long)total, (long)g_synth_used_count);
}

static int __attribute__((thiscall)) hk_GetNumResources(void *resmgr, void *group_str)
{
    ZacGetNumResFn orig = (ZacGetNumResFn)(uintptr_t)g_hk_get_num_res.trampoline;
    int ret = orig ? orig(resmgr, group_str) : 0;
    if (g_in_loading_thread && InterlockedCompareExchange(&g_added_preload_tasks, 1, 0) == 0) {
        return ret + ZAC_LOADER_EXTRA_STEPS;
    }
    return ret;
}

static void __attribute__((thiscall)) hk_LoadingThreadProc(void *app)
{
    ZacLoadingThreadFn orig = (ZacLoadingThreadFn)(uintptr_t)g_hk_loading_thread.trampoline;
    InterlockedExchange(&g_added_preload_tasks, 0);
    InterlockedExchange(&g_in_loading_thread, 1);
    if (orig) orig(app);
    uint8_t failed = (app && !IsBadReadPtr((uint8_t *)app + g_off_load_failed, 1))
                   ? *((uint8_t *)app + g_off_load_failed) : 1u;
    if (app && !failed) {
        preload_all_sidecars_stepped(app);
    } else {
        logf_("LoadingThread preload skipped (failed=%u)", (unsigned)failed);
    }
    InterlockedExchange(&g_in_loading_thread, 0);
}

static void install_loading_thread_hooks(int vc80)
{
    g_off_num_tasks   = vc80 ? 0x508u : 0x514u;
    g_off_done_tasks  = g_off_num_tasks + 4u;
    g_off_load_failed = vc80 ? 0x4FDu : 0x503u;

    uint8_t *p_lt = (uint8_t *)zhu_find_unique_pattern(
        vc80 ? "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC E4 00 00 00 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F1 33 DB"
             : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC AC 00 00 00 53 56 33 DB 8B F1 57",
        "ZumaApp::LoadingThreadProc", logf_);

    /* Dynamic fallback for unseen variants: locate "LoadingThread" + "IMAGE_BALL_SHADOW" push refs */
    if (!p_lt) {
        uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
        if (base) {
            IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
            IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
            IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
            const uint8_t *tp = NULL, *rp = NULL;
            size_t ts = 0, rs = 0;
            for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
                if (memcmp(sec[i].Name, ".text", 5) == 0) {
                    tp = base + sec[i].VirtualAddress;
                    ts = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
                } else if (memcmp(sec[i].Name, ".rdata", 6) == 0) {
                    rp = base + sec[i].VirtualAddress;
                    rs = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
                }
            }
            if (tp && rp) {
                const uint8_t *s_lt = (const uint8_t *)zac_memmem(rp, rs, "LoadingThread", 14);
                const uint8_t *s_bs = (const uint8_t *)zac_memmem(rp, rs, "IMAGE_BALL_SHADOW", 18);
                if (s_lt && s_bs) {
                    uint32_t v_lt = (uint32_t)(uintptr_t)s_lt;
                    uint32_t v_bs = (uint32_t)(uintptr_t)s_bs;
                    uint8_t pat_lt[4]; memcpy(pat_lt, &v_lt, 4);
                    uint8_t pat_bs[4]; memcpy(pat_bs, &v_bs, 4);
                    for (size_t off = 0; off + 4 <= ts; ++off) {
                        if (memcmp(tp + off, pat_lt, 4) != 0) continue;
                        if (!zac_memmem(tp + off, (ts - off > 0x500 ? 0x500 : ts - off), pat_bs, 4)) continue;
                        for (size_t b = 1; b <= 0x80 && b <= off; ++b) {
                            const uint8_t *q = tp + off - b;
                            if (q[0] == 0x55 && q[1] == 0x8B && q[2] == 0xEC && q[3] == 0x6A && q[4] == 0xFF) {
                                p_lt = (uint8_t *)q;
                                break;
                            }
                        }
                        if (p_lt) break;
                    }
                }
            }
        }
    }
    if (!p_lt) {
        logf_("WARNING: LoadingThreadProc not found; using lazy UI preload fallback");
        return;
    }

    /* Extract mNumLoadingThreadTasks (2nd `89 9E <disp32>`) & mLoadingFailed (`C6 86 <disp32> 01`) */
    int z_cnt = 0;
    for (int i = 0; i < 0x90; ++i) {
        if (p_lt[i] == 0x89 && p_lt[i + 1] == 0x9E) {
            uint32_t disp = 0;
            memcpy(&disp, p_lt + i + 2, 4);
            if (disp >= 0x400u && disp <= 0x900u) {
                z_cnt++;
                if (z_cnt == 2) {
                    g_off_num_tasks = disp;
                    g_off_done_tasks = disp + 4u;
                    break;
                }
            }
        }
    }
    for (int i = 0x100; i < 0x700 && !IsBadReadPtr(p_lt + i, 8); ++i) {
        if (p_lt[i] == 0xC6 && p_lt[i + 1] == 0x86 && p_lt[i + 6] == 0x01) {
            uint32_t disp = 0;
            memcpy(&disp, p_lt + i + 2, 4);
            if (disp >= 0x400u && disp <= 0x600u) {
                g_off_load_failed = disp;
                break;
            }
        }
    }

    uint8_t *p_gnr = (uint8_t *)zhu_find_unique_pattern(
        vc80 ? (zuma_abi_is_steam()
                ? "53 56 57 8B 7C 24 10 8B F1 8B CF 8B C6 E8 ?? ?? ?? ?? 8B D8 8B CF 8B C6 E8 ?? ?? ?? ?? 03 D8 8B CF 8B C6 E8 ?? ?? ?? ?? 5F 5E 03 C3"
                : "53 56 57 8B 7C 24 10 57 8B F1 E8 ?? ?? ?? ?? 57 8B CE 8B D8 E8 ?? ?? ?? ?? 57 8B CE 03 D8 E8 ?? ?? ?? ?? 5F 5E 03 C3 5B")
             : "55 8B EC 53 56 57 8B 7D 08 57 8B F1 E8 ?? ?? ?? ?? 57 8B CE 8B D8 E8 ?? ?? ?? ?? 57 8B CE 03 D8 E8 ?? ?? ?? ?? 5F 5E 03 C3 5B 5D C2 04 00",
        "ResourceManager::GetNumResources", logf_);
    if (!p_gnr) {
        for (int i = 0x40; i < 0xC0; ++i) {
            if (p_lt[i] == 0x8B && p_lt[i + 1] == 0x8E && p_lt[i + 6] == 0x89 && p_lt[i + 7] == 0x5D &&
                p_lt[i + 8] == 0xFC && p_lt[i + 9] == 0xE8) {
                int32_t rel = 0;
                memcpy(&rel, p_lt + i + 10, 4);
                p_gnr = p_lt + i + 14 + rel;
                break;
            }
        }
    }

    if (p_gnr) {
        zhu_install_trampoline(&g_hk_get_num_res, p_gnr, vc80 ? 7 : 5,
                               (void *)(uintptr_t)hk_GetNumResources, "ResourceManager::GetNumResources", logf_);
    }
    zhu_install_trampoline(&g_hk_loading_thread, p_lt, 5,
                           (void *)(uintptr_t)hk_LoadingThreadProc, "ZumaApp::LoadingThreadProc", logf_);
    logf_("LoaderBar preload hooks ready: lt=%p gnr=%p offs=[num=0x%X done=0x%X fail=0x%X extra=%d]",
          p_lt, p_gnr, g_off_num_tasks, g_off_done_tasks, g_off_load_failed, ZAC_LOADER_EXTRA_STEPS);
}

static void init_hooks(void)
{
    static volatile LONG s_inited = 0;
    if (InterlockedCompareExchange(&s_inited, 1, 0) != 0) return;

    if (!should_activate()) {
        logf_("zumaachievement.dll disabled in config/checker — skipping hooks");
        return;
    }

    void *p_getimg = zhu_get_imagelib_getimage(logf_);
    if (p_getimg) {
        zhu_install_trampoline(&g_hk_imagelib_getimg, p_getimg, 5,
                               (void *)(uintptr_t)hk_zac_ImageLibGetImage, "ImageLib::GetImage(ZAC)", logf_);
    }

    int vc80 = zuma_abi_is_vc80();
    install_loading_thread_hooks(vc80);
    set_default_layout();
    load_layout_xml(1);

    /* Sanity check catalog total = 2755 pts */
    int max_pts = 0;
    for (int i = 0; i < ZAC_TOTAL_ACHIEVEMENTS; ++i) max_pts += k_tier_pts[k_ach_defs[i].tier];
    logf_("Catalog ready: %d achievements, %d pts max (expected %d), %d rewards",
          ZAC_TOTAL_ACHIEVEMENTS, max_pts, ZAC_MAX_POINTS, ZAC_REWARD_COUNT);

    g_ppApp = zhu_get_app_ptr(logf_);
    g_fnGetImage = zhu_get_sexy_get_image(logf_);
    g_fnStrAssign = (ZacStdStrAssignFn)(uintptr_t)zhu_get_str_assign(logf_);
    g_fnSetCursor = (ZacSetCursorFn)(uintptr_t)zhu_get_app_set_cursor(logf_);

    const ZHU_GraphicsFns *gf = zhu_get_graphics_fns(logf_);
    if (gf) {
        g_fnDrawDstSrc  = (ZacDrawDstSrcFn)(uintptr_t)gf->draw_dst_src;
        g_fnSetDrawMode = (ZacSetDrawModeFn)(uintptr_t)gf->set_draw_mode;
    }
    g_fnSetColor = (ZacSetColorFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "8B 44 24 04 8B 10 89 51 30 8B 50 04 89 51 34"
             : "55 8B EC 8B 45 08 8B 10 83 C1 20 89 11 8B 50 04",
        "Graphics::SetColor", logf_);
    g_fnSetFont = (ZacSetFontFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "8B 44 24 04 89 41 40 C2 04 00"
             : "55 8B EC 8B 45 08 89 41 40 5D C2 04 00",
        "Graphics::SetFont", logf_);
    g_fnSetColorize = (ZacSetColorizeFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "8A 44 24 04 88 41 48 C2 04 00"
             : "55 8B EC 8A 45 08 88 41 48 5D C2 04 00",
        "Graphics::SetColorizeImages", logf_);
    g_fnDrawString = (ZacDrawStringFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "8B C1 83 78 40 00 74 24 8B 48 40 8B 11 56 8D 70 20 56 8D 70 30"
             : "55 8B EC 8B C1 8B 48 40 85 C9 74 1C 8B 11 56 8D 70 10",
        "Graphics::DrawString", logf_);
    g_fnFillRect = (ZacFillRectFn)(uintptr_t)find_fillrect_ptr();

    g_ppFont8            = resolve_res_global_ptr("FONT_MAIN8");
    g_ppFont10           = resolve_res_global_ptr("FONT_MAIN10");
    g_ppFont12           = resolve_res_global_ptr("FONT_MAIN12");
    g_ppFontFloat        = resolve_res_global_ptr("FONT_FLOAT");
    g_ppFontDialog       = resolve_res_global_ptr("FONT_DIALOG");
    g_ppFontTitle        = resolve_res_global_ptr("FONT_BROWNTITLE");
    g_pSoundChoral1      = (int *)(uintptr_t)resolve_res_global_ptr("SOUND_CHORAL1");
    g_pSoundButton1      = (int *)(uintptr_t)resolve_res_global_ptr("SOUND_BUTTON1");
    g_ppImgShooterBottom = resolve_res_global_ptr("IMAGE_SHOOTER_BOTTOM");
    g_ppImgShooterTop    = resolve_res_global_ptr("IMAGE_SHOOTER_TOP");
    g_ppImgShooterTongue = resolve_res_global_ptr("IMAGE_SHOOTER_TONGUE");
    g_ppImgEyeBlink      = resolve_res_global_ptr("IMAGE_EYE_BLINK");

    void *p_gun_draw = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 83 EC 18 A1 ?? ?? ?? ?? 53 56 57 6A 00 8B F1 D9 46 04"
             : "55 8B EC 83 EC 18 53 56 57 6A 00 8B F1 8B 46 04",
        "Gun::Draw", logf_);
    if (p_gun_draw) {
        g_ppImgFrogTopCover = resolve_frog_top_cover_ptr((const uint8_t *)p_gun_draw);
        zhu_install_trampoline(&g_hk_gun_draw, p_gun_draw, 6,
                               (void *)(uintptr_t)hk_Gun_Draw, "Gun::Draw", logf_);
    }
    void *p_gun_scaled = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 83 EC 50 53 56 8B F1 8B 5E 4C 8B 4B 24 8B C1 99 2B C2 57 8B F8"
             : "55 8B EC 83 EC 50 53 56 8B F1 8B 5E 4C 8B 4B 04 8B C1 99 2B C2 57 8B F8",
        "Gun::DrawScaled", logf_);
    if (p_gun_scaled) {
        zhu_install_trampoline(&g_hk_gun_draw_scaled, p_gun_scaled, 6,
                               (void *)(uintptr_t)hk_Gun_DrawScaled, "Gun::DrawScaled", logf_);
    }

    void *p_ds = zhu_get_widgetmgr_drawscreen(logf_);
    if (p_ds) {
        int is_stm = (zuma_abi_edition() == ZUMA_ED_VC80_STEAM);
        zhu_install_trampoline(&g_hk_drawscreen, p_ds, 5,
                               is_stm ? (void *)(uintptr_t)hk_DrawScreen_Steam
                                      : (void *)(uintptr_t)hk_DrawScreen,
                               "WidgetManager::DrawScreen", logf_);
    }

    /* Install 7 verified cross-edition gameplay telemetry & VFX AOB trampolines */
    void *p_score = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 34 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F1 8B 45 0C 33 DB"
             : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 34 8B 45 0C 53 33",
        "CurveMgr::DoScore", logf_);
    if (p_score) {
        zhu_install_trampoline(&g_hk_do_score, p_score, 5, (void *)(uintptr_t)hk_Curve_DoScore, "CurveMgr::DoScore", logf_);
    }

    void *p_act = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 56 8B F1 8B 4D 08 57 E8 ?? ?? ?? ?? 85 C0 75 37 E8"
             : "55 8B EC 56 8B F1 8B 4D 08 57 E8 ?? ?? ?? ?? 85 C0 75 33 E8",
        "Board::ActivatePower", logf_);
    if (p_act) {
        const uint8_t *pa = (const uint8_t *)p_act;
        if (pa[10] == 0xE8) {
            int32_t rel = 0;
            memcpy(&rel, pa + 11, 4);
            g_fnBallGetPowerType = (int (__attribute__((thiscall)) *)(void *))(uintptr_t)(pa + 15 + rel);
        }
        zhu_install_trampoline(&g_hk_act_power, p_act, 6, (void *)(uintptr_t)hk_Board_ActivatePower, "Board::ActivatePower", logf_);
    }

    void *p_exp = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 56 57 8B 7D 08 83 7F 38 00 8B F1 0F 8F"
             : "55 8B EC 56 57 8B 7D 08 8B 47 34 85 C0 8B F1 0F 8F",
        "CurveMgr::StartExplodeBall", logf_);
    if (p_exp) {
        zhu_install_trampoline(&g_hk_explode_ball, p_exp, 5, (void *)(uintptr_t)hk_Curve_StartExplodeBall, "CurveMgr::StartExplodeBall", logf_);
    }

    void *p_lvl = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 40 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F1 8B 86 E4 00 00 00"
             : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 38 53 56 8B F1 8B 86 B4 00 00 00 C6 80 50 06 00 00 01",
        "Board::DoLevelUp", logf_);
    if (p_lvl) {
        zhu_install_trampoline(&g_hk_do_level_up, p_lvl, 5, (void *)(uintptr_t)hk_Board_DoLevelUp, "Board::DoLevelUp", logf_);
    }

    void *p_lose = zhu_find_unique_pattern(
        vc80 ? "56 8B F1 8B 86 E4 00 00 00 57 C6 80 ?? ?? 00 00 01 8B 8E B0 00 00 00 6A 00"
             : "56 8B F1 8B 86 B4 00 00 00 57 C6 80 50 06 00 00 01 8B 8E 80 00 00 00 6A 00",
        "Board::DoLoseLife", logf_);
    if (p_lose) {
        zhu_install_trampoline(&g_hk_do_lose_life, p_lose, 9, (void *)(uintptr_t)hk_Board_DoLoseLife, "Board::DoLoseLife", logf_);
    }

    void *p_fire = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 83 EC 10 56 8B F1 83 7E 34 00 74 09 32 C0 5E 8B E5 5D C2 04 00"
             : "55 8B EC 83 EC 0C 56 8B F1 8B 46 34 85 C0 75 07 8B 4E 2C 85 C9 75 09 32 C0",
        "Gun::Fire", logf_);
    if (p_fire) {
        zhu_install_trampoline(&g_hk_gun_fire, p_fire, 6, (void *)(uintptr_t)hk_Gun_Fire, "Gun::Fire", logf_);
    }

    void *p_rst = zhu_find_unique_pattern(
        vc80 ? "8B 81 8C 01 00 00 3B 81 FC 01 00 00 7E 12"
             : "8B 81 5C 01 00 00 3B 81 CC 01 00 00 7E 12",
        "Board::ResetInARow", logf_);
    if (p_rst) {
        zhu_install_trampoline(&g_hk_reset_inarow, p_rst, 6, (void *)(uintptr_t)hk_Board_ResetInARow_stub, "Board::ResetInARow", logf_);
        g_reset_inarow_tramp = g_hk_reset_inarow.trampoline;
    }

    void *p_del = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 74 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F1 8B 46 20"
             : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 38 56 8B F1 8B 46 20 50 8D 4D D8 6A 00 51",
        "UserProfile::DeleteUserFiles", logf_);
    if (p_del) {
        zhu_install_trampoline(&g_hk_delete_user, p_del, 5, (void *)(uintptr_t)hk_UserProfile_DeleteUserFiles, "UserProfile::DeleteUserFiles", logf_);
    }

    logf_("zumaachievement.dll initialized (vc80=%d app=%p frogPtrs=[bot=%p top=%p cov=%p tng=%p blk=%p] fontFloat=%p sndBtn1=%p sndChoral1=%p score=%p act=%p ptype=%p exp=%p lvl=%p lose=%p fire=%p rst=%p del=%p)",
          vc80, g_ppApp, g_ppImgShooterBottom, g_ppImgShooterTop, g_ppImgFrogTopCover, g_ppImgShooterTongue, g_ppImgEyeBlink, g_ppFontFloat, g_pSoundButton1, g_pSoundChoral1,
          p_score, p_act, g_fnBallGetPowerType, p_exp, p_lvl, p_lose, p_fire, p_rst, p_del);

    /* Non-stacking VFX trampolines: suppress vanilla Bomb explosions & bypass vanilla Ball gray shatter */
    void *p_add_exp = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 83 EC 1C 33 C0 53 56 57 8B 79 58 8D 71 54 8B 4F 04 89 45 E4 89 45 E8 89 45 EC"
             : "55 8B EC 83 EC 20 53 56 57 8B 79 58 8D 71 54 89 4D FC 8B 4F 04 8D 45 E0 50 51 57",
        "SparkleMgr::AddExplosion", logf_);
    if (p_add_exp) {
        zhu_install_trampoline(&g_hk_add_explosion, p_add_exp, 6, (void *)(uintptr_t)hk_SparkleMgr_AddExplosion,
                               "SparkleMgr::AddExplosion", logf_);
    }

    void *p_draw_expl = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 83 EC 20 53 56 8B 35 ?? ?? ?? ?? 57 8B F9 8B 4D 08 6A 01 E8 ?? ?? ?? ?? D9 47 1C 8B 46 28"
             : "55 8B EC 83 EC 18 53 56 8B 35 ?? ?? ?? ?? 57 8B F9 8B 4D 08 6A 01 E8 ?? ?? ?? ?? 8B 46 08 99 F7",
        "Ball::DrawExploding", logf_);
    if (p_draw_expl) {
        zhu_install_trampoline(&g_hk_ball_draw_expl, p_draw_expl, 6, (void *)(uintptr_t)hk_Ball_DrawExploding,
                               "Ball::DrawExploding", logf_);
    }

    /* VFX layering (Board::DrawBullets), transition frog cache rebake, and Path-Start / Level-End trails */
    void *p_draw_bul = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 8B 81 90 02 00 00 53 56 8D B1 8C 02 00 00 57 8B 38 85 F6 8B 5E 04"
             : "55 8B EC 53 56 57 8B F9 8B 87 60 02 00 00 85 C0 75 04 33 F6 EB 02 8B 30",
        "Board::DrawBullets", logf_);
    if (p_draw_bul) {
        zhu_install_trampoline(&g_hk_draw_bullets, p_draw_bul, vc80 ? 9 : 6,
                               (void *)(uintptr_t)hk_Board_DrawBullets, "Board::DrawBullets", logf_);
    }

    g_fnGunCreateCachedImage = (ZacGunCreateCachedFn)(uintptr_t)zhu_find_unique_pattern(
        vc80 ? "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 78 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F1 83 7E 4C 00 75 5F"
             : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 68 53 56 8B F1 8B 46 4C 85 C0 57 75 5D",
        "Gun::CreateCachedGunImage", logf_);

    g_fnCurveGetPathLen = (ZacCurveGetLenFn)(uintptr_t)zhu_find_unique_pattern(
        "8B 41 0C 8B 50 08 83 C0 04 85 D2 75 03 33 C0 C3 8B 48 08 2B CA B8 39 8E",
        "CurveMgr::GetPathLength", logf_);

    g_fnCurveGetPoint = (ZacCurveGetPtFn)(uintptr_t)zhu_find_unique_pattern(
        "55 8B EC 53 8B 5D 08 56 8B 71 0C 83 C6 04 85 DB 57 7D 02 33 DB 8B 7E 04",
        "CurveMgr::GetPoint", logf_);

    void *p_path_sp = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 83 EC 18 8B 45 08 53 56 57 8B F1 89 45 FC E8 ?? ?? ?? ?? 8A 5E 1C 8B 7D 0C"
             : "55 8B EC 83 EC 14 53 8B 5D 08 56 57 8B F1 E8 ?? ?? ?? ?? 8A 4E 1C 8B 7D 0C F6 D1 80 E1 01",
        "CurveMgr::DrawPathSparkles", logf_);
    if (p_path_sp) {
        zhu_install_trampoline(&g_hk_draw_path_sparkles, p_path_sp, 6,
                               (void *)(uintptr_t)hk_Curve_DrawPathSparkles, "CurveMgr::DrawPathSparkles", logf_);
    }

    void *p_end_bonus = zhu_find_unique_pattern(
        vc80 ? "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 50 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F9 89 7D D4 33 C0 89 45 C4 89 45 C8 89 45 CC 8B 5F 78"
             : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 40 53 33 C0 56 57 8B F9 89 45 D4 89 45 D8 89 45 DC 8B 77 78",
        "CurveMgr::DoLevelEndBonus", logf_);
    if (p_end_bonus) {
        zhu_install_trampoline(&g_hk_level_end_bonus, p_end_bonus, 5,
                               (void *)(uintptr_t)hk_Curve_DoLevelEndBonus, "CurveMgr::DoLevelEndBonus", logf_);
    }

    ensure_zpr_callbacks();
    logf_("VFX/Trail hooks resolved: drawBul=%p gunCache=%p pathLen=%p getPt=%p pathSpark=%p endBonus=%p zprCb=%d",
          p_draw_bul, g_fnGunCreateCachedImage, g_fnCurveGetPathLen, g_fnCurveGetPoint,
          p_path_sp, p_end_bonus, g_zpr_cbs_registered);

    /* OptionsDialog Help | Achievements split button hooks (chains cleanly with zumaextraoption.dll) */
    if (!vc80) {
        g_fnMgrAdd = (ZacMgrWidgetFn)(uintptr_t)zhu_find_unique_pattern(
            "55 8B EC 56 8B F1 8B 4E 34 8B C1 85 C0 74 02 8B 00 3B C1 57 74 12",
            "WidgetManager::AddWidget", logf_);
        g_fnMgrRem = (ZacMgrWidgetFn)(uintptr_t)zhu_find_unique_pattern(
            "55 8B EC 56 57 8B F9 8B 47 34 8B C8 85 C9 75 04 33 F6 EB 02 8B 31 3B F0",
            "WidgetManager::RemoveWidget", logf_);
    }
    uint8_t *p_opt_ctor = (uint8_t *)zhu_find_unique_pattern(
        vc80 ? "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 78 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F1 89 75 EC 33 DB 38 5D 08 BA"
             : "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 83 EC 78 8A 45 08 53 56 33 DB",
        "OptionsDialog::Ctor", logf_);
    if (p_opt_ctor) {
        const uint8_t *mk_hit = zhu_find_pattern_in_range(p_opt_ctor + 0x200, 0x320, "6A 05 C6 45 FC 09 E8 ?? ?? ?? ??");
        if (mk_hit) {
            int32_t rel = 0;
            memcpy(&rel, mk_hit + 7, 4);
            g_fnMakeDialogButton = (ZacMakeDialogBtnFn)(uintptr_t)(mk_hit + 11 + rel);
        }
        zhu_install_trampoline(&g_hk_opt_ctor, p_opt_ctor, 5, (void *)(uintptr_t)hk_Opt_Ctor, "OptionsDialog::Ctor", logf_);

        if (vc80) {
            const uint8_t *vt_store = zhu_find_pattern_in_range(p_opt_ctor + 0x120, 0xA0, "C7 06 ?? ?? ?? 00 C7 86 88 00 00 00");
            if (vt_store) {
                uintptr_t *main_vt = *(uintptr_t **)(vt_store + 2);
                uintptr_t *btn_vt  = *(uintptr_t **)(vt_store + 12);
                if (main_vt && !IsBadReadPtr(main_vt, 42 * sizeof(void *))) {
                    void *p_add    = (void *)main_vt[20];
                    void *p_rem    = (void *)main_vt[21];
                    void *p_resize = (void *)main_vt[40];
                    void *p_dtor   = NULL;
                    const uint8_t *ec = zhu_find_pattern_in_range((const uint8_t *)main_vt[0], 0x20, "E8 ?? ?? ?? ??");
                    if (ec) { int32_t r = 0; memcpy(&r, ec + 1, 4); p_dtor = (void *)(uintptr_t)(ec + 5 + r); }
                    if (p_dtor)   zhu_install_trampoline(&g_hk_opt_dtor,   p_dtor,   5, (void *)(uintptr_t)hk_Opt_Dtor,             "OptionsDialog::Dtor",   logf_);
                    if (p_add)    zhu_install_trampoline(&g_hk_opt_add,    p_add,    7, (void *)(uintptr_t)hk_Opt_AddedToManager,   "OptionsDialog::AddMgr", logf_);
                    if (p_rem)    zhu_install_trampoline(&g_hk_opt_rem,    p_rem,    7, (void *)(uintptr_t)hk_Opt_RemovedFromManager,"OptionsDialog::RemMgr", logf_);
                    if (p_resize) zhu_install_trampoline(&g_hk_opt_resize, p_resize, 6, (void *)(uintptr_t)hk_Opt_Resize,           "OptionsDialog::Resize", logf_);
                }
                if (btn_vt && !IsBadReadPtr(btn_vt, 3 * sizeof(void *))) {
                    zhu_install_trampoline(&g_hk_opt_btndep, (void *)btn_vt[2], 5,
                                           (void *)(uintptr_t)hk_Opt_ButtonDepress, "OptionsDialog::ButtonDepress", logf_);
                }
            }
        } else {
            const uint8_t *vt_store = zhu_find_pattern_in_range(p_opt_ctor + 0x100, 0x120, "C7 06 ?? ?? ?? 00 C7 46 58");
            if (vt_store) {
                uintptr_t *main_vt = *(uintptr_t **)(vt_store + 2);
                uintptr_t *btn_vt  = *(uintptr_t **)(vt_store + 9);
                if (main_vt && !IsBadReadPtr(main_vt, 16 * sizeof(void *))) {
                    void *p_add    = (void *)main_vt[1];
                    void *p_rem    = (void *)main_vt[2];
                    void *p_resize = (void *)main_vt[13];
                    void *p_dtor   = NULL;
                    const uint8_t *ec = zhu_find_pattern_in_range((const uint8_t *)main_vt[0], 0x20, "E8 ?? ?? ?? ??");
                    if (ec) { int32_t r = 0; memcpy(&r, ec + 1, 4); p_dtor = (void *)(uintptr_t)(ec + 5 + r); }
                    if (p_dtor)   zhu_install_trampoline(&g_hk_opt_dtor,   p_dtor,   5, (void *)(uintptr_t)hk_Opt_Dtor,             "OptionsDialog::Dtor",   logf_);
                    if (p_add)    zhu_install_trampoline(&g_hk_opt_add,    p_add,    5, (void *)(uintptr_t)hk_Opt_AddedToManager,   "OptionsDialog::AddMgr", logf_);
                    if (p_rem)    zhu_install_trampoline(&g_hk_opt_rem,    p_rem,    5, (void *)(uintptr_t)hk_Opt_RemovedFromManager,"OptionsDialog::RemMgr", logf_);
                    if (p_resize) zhu_install_trampoline(&g_hk_opt_resize, p_resize, 6, (void *)(uintptr_t)hk_Opt_Resize,           "OptionsDialog::Resize", logf_);
                }
                if (btn_vt && !IsBadReadPtr(btn_vt, 3 * sizeof(void *))) {
                    zhu_install_trampoline(&g_hk_opt_btndep, (void *)btn_vt[2], 5,
                                           (void *)(uintptr_t)hk_Opt_ButtonDepress, "OptionsDialog::ButtonDepress", logf_);
                }
            }
        }
    }
    logf_("Extra hooks ready: addExp=%p drawExpl=%p optCtor=%p mkBtn=%p optBtnDep=%p",
          p_add_exp, p_draw_expl, p_opt_ctor, g_fnMakeDialogButton, g_hk_opt_btndep.target);
}

/* ------------------------------ Public Exports ------------------------------ */

static void ensure_live_profile_loaded(void)
{
    void *app = (g_ppApp && !IsBadReadPtr(g_ppApp, sizeof(void *))) ? *g_ppApp : NULL;
    char pname[64] = "";
    int32_t pid = -1;
    if (app && resolve_app_profile_info(app, pname, sizeof(pname), &pid)) {
        load_profile_state(pname[0] ? pname : "default", pid, app);
        return;
    }
    if (!g_save_loaded) load_profile_state("default", -1, app);
}

ZAC_API int __cdecl ZAC_IsActive(void)
{
    init_hooks();
    return 1;
}

ZAC_API int __cdecl ZAC_GetUnlockedCount(void)
{
    ensure_live_profile_loaded();
    return count_unlocked();
}

ZAC_API int __cdecl ZAC_GetTotalPoints(void)
{
    ensure_live_profile_loaded();
    return count_points();
}

ZAC_API int __cdecl ZAC_GetMasteryTier(void)
{
    ensure_live_profile_loaded();
    return calc_mastery_tier();
}

ZAC_API void __cdecl ZAC_NotifyEvent(const char *event_id, int value)
{
    if (!event_id || !event_id[0]) return;
    ensure_live_profile_loaded();
    if (strcmp(event_id, "portal_kill") == 0) unlock_by_id("ENG_PORTAL_KILL");
    else if (strcmp(event_id, "credits_watch") == 0) unlock_by_id("SEC_CREDITS_WATCH");
    else if (strcmp(event_id, "gap_shot") == 0) {
        if (value >= 1) unlock_by_id("GAP_SINGLE");
        if (value >= 2) unlock_by_id("GAP_DOUBLE");
        if (value >= 3) unlock_by_id("GAP_TRIPLE");
        if (value >= 4) unlock_by_id("GAP_QUAD");
        if (!g_is_dev_mode) {
            g_save.counters[1]++;
            if (g_save.counters[1] >= 500) unlock_by_id("GAP_TOTAL_500");
        }
    } else if (strcmp(event_id, "bomb_kill") == 0) {
        if (value >= 18) unlock_by_id("BOMB_KILL_18");
        if (value >= 28) unlock_by_id("BOMB_KILL_28");
    } else if (strcmp(event_id, "peril_5pct") == 0) {
        g_obs_peril_5pct = 1;
    } else if (strcmp(event_id, "test_toast_preview") == 0) {
        int idx = (value >= 0 && value < ZAC_TOTAL_ACHIEVEMENTS) ? value : 11;
        push_toast(idx);
    } else {
        unlock_by_id(event_id);
    }
}

ZAC_API void __cdecl ZAC_OpenScreen(int mode)
{
    if (mode < 0 || mode > 3) mode = 0;
    set_modal_mode(mode);
}

ZAC_API int __cdecl ZAC_ReloadLayout(void)
{
    return load_layout_xml(1);
}

ZAC_API int __cdecl ZAC_IsModalOpen(void)
{
    return (g_modal_mode != ZAC_MODAL_NONE) ? 1 : 0;
}

ZAC_API void *__cdecl ZAC_GetActiveBackdrop(void)
{
    if (g_modal_mode == ZAC_MODAL_REWARDS || g_modal_mode == ZAC_MODAL_CARD) return g_img_rew_bg;
    if (g_modal_mode == ZAC_MODAL_ACHIEVEMENTS) return g_img_ach_bg;
    return NULL;
}

static uint32_t hsv_to_rgb(double h01, double s, double v)
{
    double h = fmod(h01, 1.0);
    if (h < 0.0) h += 1.0;
    h *= 6.0;
    int i = (int)h % 6;
    double f = h - floor(h);
    double p = v * (1.0 - s), q = v * (1.0 - f * s), t = v * (1.0 - (1.0 - f) * s);
    double r = 1.0, g = 1.0, b = 1.0;
    switch (i) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
    return ((uint32_t)(r * 255.0) << 16) | ((uint32_t)(g * 255.0) << 8) | (uint32_t)(b * 255.0);
}

static uint32_t lerp_rgb(uint32_t c0, uint32_t c1, double t)
{
    if (t <= 0.0) return c0;
    if (t >= 1.0) return c1;
    int r0 = (c0 >> 16) & 255, g0 = (c0 >> 8) & 255, b0 = c0 & 255;
    int r1 = (c1 >> 16) & 255, g1 = (c1 >> 8) & 255, b1 = c1 & 255;
    int r = r0 + (int)((r1 - r0) * t + 0.5);
    int g = g0 + (int)((g1 - g0) * t + 0.5);
    int b = b0 + (int)((b1 - b0) * t + 0.5);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void draw_diamond_ornament(void *g, int cx, int cy, int rad, uint32_t rgb, int alpha)
{
    for (int dy = -rad; dy <= rad; ++dy) {
        int span = rad - abs(dy);
        fill_rgba(g, cx - span, cy + dy, span * 2 + 1, 1, rgb, alpha);
    }
}

static void draw_star4_glint(void *g, int cx, int cy, int sz, uint32_t rgb, int alpha)
{
    if (sz < 2 || alpha <= 8) return;
    fill_rgba(g, cx - sz, cy, sz * 2 + 1, 1, rgb, alpha);
    fill_rgba(g, cx, cy - sz, 1, sz * 2 + 1, rgb, alpha);
    fill_rgba(g, cx - 1, cy - 1, 3, 3, 0xFFFFFFu, alpha);
}

static void draw_sun_crown(void *g, int cx, int cy, int alpha)
{
    /* Miniature sculpted Golden Sun God Crown with ruby & emerald jewels */
    fill_rgba(g, cx - 8, cy + 2, 16, 4, 0x1A1006u, alpha);
    fill_rgba(g, cx - 7, cy + 3, 14, 2, 0xFFD440u, alpha);
    /* 3 crown spires */
    fill_rgba(g, cx - 7, cy - 1, 3, 4, 0xE8A824u, alpha);
    fill_rgba(g, cx - 7, cy - 3, 2, 2, 0xFFF2A6u, alpha);
    fill_rgba(g, cx - 1, cy - 3, 3, 6, 0xFFD84Cu, alpha);
    fill_rgba(g, cx - 1, cy - 5, 3, 2, 0xFFFAD0u, alpha);
    fill_rgba(g, cx + 5, cy - 1, 3, 4, 0xE8A824u, alpha);
    fill_rgba(g, cx + 6, cy - 3, 2, 2, 0xFFF2A6u, alpha);
    /* Crown jewels */
    fill_rgba(g, cx - 5, cy + 3, 2, 2, 0x24E898u, alpha);
    fill_rgba(g, cx - 1, cy + 3, 2, 2, 0xFF4268u, alpha);
    fill_rgba(g, cx + 4, cy + 3, 2, 2, 0x3CE0FFu, alpha);
}

ZAC_API int __cdecl ZAC_HasActiveToast(void)
{
    g_toast_global_hook_active = 1;
    if (g_modal_mode != ZAC_MODAL_NONE && g_modal_from_options) return 1;
    if (!g_lay.ach.toast_cfg.visible) return 0;
    return (g_toast_head != g_toast_tail) ? 1 : 0;
}

ZAC_API void __cdecl ZAC_DrawGlobalToast(void *g)
{
    if (!g) return;
    void *app = (g_ppApp && *g_ppApp) ? *g_ppApp : NULL;
    if (!app) return;
    g_toast_global_hook_active = 1;

    if (g_modal_mode != ZAC_MODAL_NONE && g_modal_from_options) {
        ensure_images_loaded(app);
        int W, H, cw, ch, xo, yo;
        get_screen_metrics(app, &W, &H, &cw, &ch, &xo, &yo);
        int *clip = (int *)zhu_gfx_clip_rect(g);
        int saved_clip[4] = { 0, 0, W, H };
        if (clip && !IsBadReadPtr(clip, 16u)) {
            memcpy(saved_clip, clip, sizeof(saved_clip));
        }
        zac_gfx_set_trans(g, 0, 0);
        if (clip && !IsBadReadPtr(clip, 16u)) {
            clip[0] = 0; clip[1] = 0; clip[2] = W; clip[3] = H;
        }
        if (xo > 0 || yo > 0) {
            typedef void (__cdecl *DrawOutFn)(void *, int, int, int, int, int, int);
            static DrawOutFn s_fnDrawOut = NULL;
            static int s_out_checked = 0;
            if (!s_out_checked) {
                HMODULE hZrh = GetModuleHandleA("zumareshandler.dll");
                if (hZrh) s_fnDrawOut = (DrawOutFn)(uintptr_t)GetProcAddress(hZrh, "ZRH_DrawOutscreenBorders");
                s_out_checked = 1;
            }
            if (s_fnDrawOut) {
                s_fnDrawOut(g, W, H, xo, yo, cw, ch);
            } else {
                fill_rgba(g, 0, 0, W, H, 0x161913u, 255);
            }
        }
        if (clip && !IsBadReadPtr(clip, 16u)) {
            clip[0] = xo; clip[1] = yo; clip[2] = cw; clip[3] = ch;
        }
        zac_gfx_set_trans(g, xo, yo);
        draw_modal_screen(g, app);
        if (clip && !IsBadReadPtr(clip, 16u)) {
            memcpy(clip, saved_clip, sizeof(saved_clip));
        }
        zac_gfx_set_trans(g, 0, 0);
        if (g_modal_mode == ZAC_MODAL_CARD) mark_modal_dirty(app);
    }

    if (!g_lay.ach.toast_cfg.visible) return;
    if (g_toast_head == g_toast_tail) {
        if (g_toast_spawned) reset_active_toast_runtime();
        return;
    }
    ensure_images_loaded(app);
    draw_toast(g, app, 1);
}

ZAC_API int __cdecl ZAC_DrawStyledWelcomeText(void *g, const void *msvc_str, int x, int y)
{
    if (!g || !msvc_str || !g_fnDrawString || !g_fnSetColor || !g_fnSetFont) return 0;
    int tier = cur_save()->equipped_title;
    if (tier <= 0 || tier > 5) return 0;

    char buf[128] = "";
    zhu_read_msvc_string(msvc_str, buf, sizeof(buf));
    if (!buf[0]) return 0;

    void *font = NULL;
    if (!IsBadReadPtr((const uint8_t *)g + 0x40u, sizeof(void *))) {
        font = *(void *const *)((const uint8_t *)g + 0x40u);
    }
    if (!font) font = pick_font(g_ppFont10);
    if (!font) return 0;

    int tw = font_str_w(font, buf);
    int fh = font_height(font);
    int mid_y = y - fh / 2 + 2;
    int len = (int)strlen(buf);
    if (!zac_is_visual3d_enabled()) {
        static const uint32_t k_static_col[6] = {
            0xFFFFFFu, 0xDDA058u, 0xD8E4F0u, 0xFFD452u, 0x88E4FFu, 0xD8A8FFu
        };
        uint32_t col = k_static_col[tier];
        draw_str(g, font, buf, x + 1, y + 1, 0x0C0804u, 235);
        if (tier >= 3) draw_str(g, font, buf, x + 2, y + 2, 0x060402u, 150);
        draw_str(g, font, buf, x, y, col, 255);
        if (tier == 5) {
            draw_sun_crown(g, x - 16, mid_y, 255);
            draw_sun_crown(g, x + tw + 16, mid_y, 255);
        } else {
            draw_diamond_ornament(g, x - 9, mid_y, 3, col, 240);
            draw_diamond_ornament(g, x + tw + 9, mid_y, 3, col, 240);
        }
        if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
        int white[4] = { 255, 255, 255, 255 };
        g_fnSetColor(g, white);
        return 1;
    }

    double t = (double)GetTickCount() * 0.001;

    /* Additive soft aura backdrop for Gold / Platinum / Cosmic */
    if (tier >= 3 && g_fnFillRect) {
        if (g_fnSetDrawMode) g_fnSetDrawMode(g, 1);
        double pulse = 0.5 + 0.5 * sin(t * (tier == 5 ? 3.2 : 2.2));
        uint32_t aura_c = (tier == 3) ? 0xFFB820u : ((tier == 4) ? 0x3CE0FFu : hsv_to_rgb(t * 0.16, 0.72, 1.0));
        fill_rgba(g, x - 12, y - fh - 1, tw + 24, fh + 5, aura_c, (int)(26 + 22 * pulse));
        fill_rgba(g, x - 4,  y - fh + 1, tw + 8,  fh + 1, aura_c, (int)(22 + 16 * pulse));
        if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
    }

    /* Per-character styled & animated rendering preserving exact engine kerning */
    char prev[128] = "";
    char ch_s[2] = { 0, 0 };
    for (int i = 0; i < len; ++i) {
        int cx = x + (i > 0 ? font_str_w(font, prev) : 0);
        prev[i] = buf[i];
        prev[i + 1] = '\0';
        ch_s[0] = buf[i];
        if (buf[i] == ' ') continue;

        double u = (len > 1) ? ((double)i / (double)(len - 1)) : 0.0;
        uint32_t col = 0xFFFFFFu;
        int dy = 0;

        if (tier == 1) {
            /* Bronze - warm burnished copper-gold gradient + gentle sheen */
            double wave = 0.5 + 0.5 * sin(u * 3.14159 - t * 1.4);
            col = lerp_rgb(0xB86D26u, 0xF6C070u, wave);
        } else if (tier == 2) {
            /* Silver - polished chrome + sweeping bright glint */
            double sweep = fmod(t * 0.42, 1.45) - 0.22;
            double d = fabs(u - sweep);
            double glint = (d < 0.16) ? (1.0 - d / 0.16) : 0.0;
            col = lerp_rgb(0xC2CDD8u, 0xFFFFFFu, glint);
            if (glint > 0.5) col = lerp_rgb(col, 0xB8F0FFu, (glint - 0.5) * 0.6);
        } else if (tier == 3) {
            /* Gold - radiant Aztec Sun-Gold sinusoidal shimmer wave */
            double wave = 0.5 + 0.5 * sin(u * 6.0 - t * 3.0);
            col = lerp_rgb(0xFFA818u, 0xFFF288u, wave);
        } else if (tier == 4) {
            /* Platinum - luminous electric cyan-white wave */
            double wave = 0.5 + 0.5 * sin(u * 6.2 - t * 3.4);
            col = lerp_rgb(0x52C8FFu, 0xF4FFFFu, wave);
        } else {
            /* Cosmic - flowing prismatic rainbow-gold wave + delicate wave float */
            col = hsv_to_rgb(u * 0.68 - t * 0.28, 0.72, 1.0);
            dy = (int)(sin(u * 5.0 - t * 3.6) * 1.15);
        }

        /* Crisp carved shadow */
        draw_str(g, font, ch_s, cx + 1, y + dy + 1, 0x0C0804u, 235);
        if (tier >= 3) draw_str(g, font, ch_s, cx + 2, y + dy + 2, 0x060402u, 150);
        draw_str(g, font, ch_s, cx, y + dy, col, 255);
    }

    /* Tier ornaments, star glints & Cosmic Sun God Crown */
    if (tier == 1) {
        draw_diamond_ornament(g, x - 9, mid_y, 3, 0xCD7F32u, 240);
        draw_diamond_ornament(g, x + tw + 9, mid_y, 3, 0xCD7F32u, 240);
    } else if (tier == 2) {
        double p = 0.5 + 0.5 * sin(t * 2.5);
        draw_diamond_ornament(g, x - 10, mid_y, 3, lerp_rgb(0x98A8B8u, 0xFFFFFFu, p), 245);
        draw_diamond_ornament(g, x + tw + 10, mid_y, 3, lerp_rgb(0x98A8B8u, 0xFFFFFFu, 1.0 - p), 245);
    } else if (tier == 3) {
        double p = 0.5 + 0.5 * sin(t * 3.2);
        draw_star4_glint(g, x - 11, mid_y, 4, lerp_rgb(0xFFA818u, 0xFFF4B8u, p), 245);
        draw_star4_glint(g, x + tw + 11, mid_y, 4, lerp_rgb(0xFFA818u, 0xFFF4B8u, p), 245);
    } else if (tier == 4) {
        for (int k = 0; k < 6; ++k) {
            double ph = 0.5 + 0.5 * sin(t * 4.2 + (double)k * 1.17);
            int sx = x - 10 + (int)(((double)k / 5.0) * (double)(tw + 20));
            int sy = (k & 1) ? (y - fh - 1) : (y + 3);
            if (ph > 0.35) draw_star4_glint(g, sx, sy, 2 + (ph > 0.78 ? 2 : 0), 0xB8F6FFu, (int)(ph * 255.0));
        }
    } else if (tier == 5) {
        int bob = (int)(sin(t * 3.0) * 1.4);
        draw_sun_crown(g, x - 16, mid_y + bob, 255);
        draw_sun_crown(g, x + tw + 16, mid_y - bob, 255);
        for (int k = 0; k < 10; ++k) {
            double ph = 0.5 + 0.5 * sin(t * 4.8 + (double)k * 0.91);
            int sx = x - 18 + (int)(((double)k / 9.0) * (double)(tw + 36));
            int sy = (k % 2 == 0) ? (y - fh - 2 + (k % 3)) : (y + 3 - (k % 2));
            if (ph > 0.25) {
                uint32_t sc = hsv_to_rgb(t * 0.3 + (double)k * 0.11, 0.55, 1.0);
                draw_star4_glint(g, sx, sy, 2 + (ph > 0.72 ? 2 : 0), sc, (int)(ph * 255.0));
            }
        }
    }

    /* Reset graphics state cleanly for subsequent widgets */
    if (g_fnSetDrawMode) g_fnSetDrawMode(g, 0);
    int white[4] = { 255, 255, 255, 255 };
    g_fnSetColor(g, white);
    return 1;
}

ZAC_API void *__cdecl ZAC_GetCustomCursor(int cursor_num)
{
    return (void *)get_aztec_cursor(cursor_num);
}

ZAC_API int __cdecl ZAC_IsChaos12Active(void)
{
    if (!g_save_loaded) {
        void *app = (g_ppApp && !IsBadReadPtr(g_ppApp, sizeof(void *))) ? *g_ppApp : NULL;
        char pname[64] = "";
        int32_t pid = -1;
        if (app && resolve_app_profile_info(app, pname, sizeof(pname), &pid)) {
            load_profile_state(pname[0] ? pname : "default", pid, app);
        } else {
            return 0;
        }
    }
    if ((cur_save()->mutator_mask & 1u) == 0) return 0;
    return GetModuleHandleA("zumaextracolor.dll") ? 1 : 0;
}

ZAC_API int __cdecl ZAC_IsGoldenGlyphsActive(void)
{
    if (!g_save_loaded) {
        void *app = (g_ppApp && !IsBadReadPtr(g_ppApp, sizeof(void *))) ? *g_ppApp : NULL;
        char pname[64] = "";
        int32_t pid = -1;
        if (app && resolve_app_profile_info(app, pname, sizeof(pname), &pid)) {
            load_profile_state(pname[0] ? pname : "default", pid, app);
        } else {
            return 0;
        }
    }
    if ((cur_save()->mutator_mask & 4u) == 0) return 0;
    for (int i = 0; i < ZAC_REWARD_COUNT; ++i) {
        if (strcmp(k_rewards[i].id, "MUT_GLYPHS") == 0) {
            return is_reward_unlocked(i) ? 1 : 0;
        }
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved)
{
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        init_hooks();
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        if (g_hwnd && g_orig_wndproc && IsWindow(g_hwnd) &&
            (WNDPROC)GetWindowLongA(g_hwnd, GWL_WNDPROC) == hk_WndProc) {
            SetWindowLongA(g_hwnd, GWL_WNDPROC, (LONG)(uintptr_t)g_orig_wndproc);
            g_orig_wndproc = NULL;
        }
        if (g_hAztecCursor[0]) { DestroyIcon((HICON)g_hAztecCursor[0]); g_hAztecCursor[0] = NULL; }
        if (g_hAztecCursor[1]) { DestroyIcon((HICON)g_hAztecCursor[1]); g_hAztecCursor[1] = NULL; }
        for (int s = 0; s < 4; ++s) {
            free(g_prism_base[s].argb);
            g_prism_base[s].argb = NULL;
            free(g_prism_base[s].active_px);
            g_prism_base[s].active_px = NULL;
            g_prism_base[s].active_count = 0;
            g_prism_base[s].w = g_prism_base[s].h = 0;
            free(g_cosmic_base[s].argb);
            g_cosmic_base[s].argb = NULL;
            free(g_cosmic_base[s].active_px);
            g_cosmic_base[s].active_px = NULL;
            g_cosmic_base[s].active_count = 0;
            g_cosmic_base[s].w = g_cosmic_base[s].h = 0;
        }
        free(g_cancun_font.cov);
        g_cancun_font.cov = NULL;
        g_cancun_font.loaded = 0;
        if (g_fnZprSetUpdateCb)    g_fnZprSetUpdateCb(NULL);
        if (g_fnZprSetDrawCb)      g_fnZprSetDrawCb(NULL);
        if (g_fnZprSetSuppressAdd) g_fnZprSetSuppressAdd(0);
        g_zpr_cbs_registered = 0;
        destroy_opt_ach_btn();
        zhu_uninstall_trampoline(&g_hk_level_end_bonus);
        zhu_uninstall_trampoline(&g_hk_draw_path_sparkles);
        zhu_uninstall_trampoline(&g_hk_draw_bullets);
        zhu_uninstall_trampoline(&g_hk_opt_btndep);
        zhu_uninstall_trampoline(&g_hk_opt_resize);
        zhu_uninstall_trampoline(&g_hk_opt_rem);
        zhu_uninstall_trampoline(&g_hk_opt_add);
        zhu_uninstall_trampoline(&g_hk_opt_dtor);
        zhu_uninstall_trampoline(&g_hk_opt_ctor);
        zhu_uninstall_trampoline(&g_hk_ball_draw_expl);
        zhu_uninstall_trampoline(&g_hk_add_explosion);
        zhu_uninstall_trampoline(&g_hk_delete_user);
        zhu_uninstall_trampoline(&g_hk_reset_inarow);
        zhu_uninstall_trampoline(&g_hk_gun_fire);
        zhu_uninstall_trampoline(&g_hk_do_lose_life);
        zhu_uninstall_trampoline(&g_hk_do_level_up);
        zhu_uninstall_trampoline(&g_hk_explode_ball);
        zhu_uninstall_trampoline(&g_hk_act_power);
        zhu_uninstall_trampoline(&g_hk_do_score);
        zhu_uninstall_trampoline(&g_hk_gun_draw_scaled);
        zhu_uninstall_trampoline(&g_hk_gun_draw);
        if (g_synth_sess) {
            zc_ach_session_close(g_synth_sess);
            g_synth_sess = NULL;
        }
        zhu_uninstall_trampoline(&g_hk_loading_thread);
        zhu_uninstall_trampoline(&g_hk_get_num_res);
        zhu_uninstall_trampoline(&g_hk_imagelib_getimg);
        zhu_uninstall_trampoline(&g_hk_drawscreen);
    }
    return TRUE;
}
