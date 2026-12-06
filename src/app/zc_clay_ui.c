#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#define CLAY_IMPLEMENTATION
#include "clay.h"
#include "zc_clay_ui.h"
#include "zc_pe_patcher.h"
#include "zc_resource.h"
#include "zc_config.h"
#include "zc_menu.h"
#include "zc_update.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <commdlg.h>
#include <commctrl.h>
#include <tlhelp32.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef ERROR_ELEVATION_REQUIRED
#define ERROR_ELEVATION_REQUIRED 740L
#endif

zc_ui_state_t g_ui_state;

#define ZC_CLAY_ARENA_CAP (16u * 1024u * 1024u)
static uint8_t *s_clay_arena_mem = NULL;
static uint8_t *zc_get_clay_arena_mem(void) {
    if (!s_clay_arena_mem) {
        s_clay_arena_mem = (uint8_t *)calloc(1, ZC_CLAY_ARENA_CAP);
    }
    return s_clay_arena_mem;
}
static bool s_clay_init_done = false;
static HDC s_measure_dc = NULL;

/* ZuPather Theme Color Definitions */
static const zc_theme_colors_t s_theme_dark = {
    .workspace_bg        = RGB(28, 31, 37),    /* Neutral charcoal */
    .card_bg             = RGB(28, 32, 40),    /* Dark slate card */
    .card_border         = RGB(55, 62, 75),    /* Card border */
    .bar_bg              = RGB(22, 24, 28),    /* ZuPather Darker Top Bar / Menu Bar / Dialog BG */
    .bar_border          = RGB(44, 48, 56),    /* ZuPather 1px Menu Bar Border */
    .btn_bg              = RGB(36, 40, 48),    /* Button surface */
    .btn_bg_pressed      = RGB(20, 22, 27),    /* Button pressed */
    .btn_border          = RGB(62, 69, 82),    /* Button outline */
    .btn_text            = RGB(222, 226, 235),
    .text_primary        = RGB(222, 226, 235),
    .text_secondary      = RGB(160, 168, 182),
    .text_accent_blue    = RGB(97, 175, 239),  /* ZuPather Cyan-Blue */
    .text_accent_green   = RGB(152, 195, 121), /* ZuPather Lime-Green */
    .text_accent_red     = RGB(224, 108, 117), /* ZuPather Soft Red */
    .text_dim            = RGB(110, 118, 132)
};

static const zc_theme_colors_t s_theme_light = {
    .workspace_bg        = RGB(238, 240, 244),
    .card_bg             = RGB(255, 255, 255),
    .card_border         = RGB(215, 220, 230),
    .bar_bg              = RGB(225, 228, 234), /* ZuPather Light Top Bar / Menu Bar / Dialog BG */
    .bar_border          = RGB(180, 185, 195), /* ZuPather 1px Menu Bar Border */
    .btn_bg              = RGB(255, 255, 255),
    .btn_bg_pressed      = RGB(218, 222, 230),
    .btn_border          = RGB(175, 182, 194),
    .btn_text            = RGB(32, 36, 44),
    .text_primary        = RGB(32, 36, 44),
    .text_secondary      = RGB(85, 92, 105),
    .text_accent_blue    = RGB(24, 90, 175),
    .text_accent_green   = RGB(22, 125, 50),
    .text_accent_red     = RGB(185, 45, 40),
    .text_dim            = RGB(115, 122, 135)
};

const zc_theme_colors_t *zc_get_theme(void) {
    return (g_ui_state.theme == ZC_THEME_DARK) ? &s_theme_dark : &s_theme_light;
}

static const zc_theme_colors_t *get_theme(void) {
    return zc_get_theme();
}

/* Metadata Definition for all 140 Patch Components */
const zc_comp_meta_t g_comp_metas[ZC_COMP_COUNT] = {
    { "zumadllchecker.dll", "modules/", 0, ZC_COMP_TYPE_CORE, false, -1,
      "Core DLL Checker - Validates integrity and prerequisites for all loaded sidecars." },
    { "zumaextracolor.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "12-Ball Color Expansion Module - Enables 6 extra ball colors and corresponding powerups." },
    { "zumaextracurve.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Extra Curve Track Engine - Unlocks multi-track and custom curve loading." },
    { "zumapriority.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Priority Layer Engine (0..20) - Renders sprites, cutouts, curves, balls & sparkles across priorities 0..20 with Earthquake Bake." },
    { "zumacustommap.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Custom Map Handler - Dispatches custom level IDs and background graphics." },
    { "zumacplxcredit.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Compleluxe Credits Screen - Replaces original credits screen with Compleluxe mod info." },
    { "zumatestingkit.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Testing & Diagnostics Kit - Enables in-game debugging overlay, hotkeys, and metrics." },
    { "zumadisplay.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Display Subsystem - Manages borderless fullscreen, aspect ratio scaling, and centering." },
    { "zumareshandler.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Resolution Handler - Loads high-resolution scaled assets from imagescustomres/." },
    { "zumapathattr.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Path Attribute Extension - Extends curve parameters and portal teleport snaps." },
    { "zumawebploader.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, true, -1,
      "Universal WebP Loader - Loads static/animated WebP across ALL images with .webp -> .png -> .jpg -> .gif priority." },
    { "zumawebpplayer.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, true, -1,
      "Universal WebP Player - Drives all detected animated .webp images across levels, cutouts, sprites, UI & overlays." },
    { "layout.xml", "properties/", 1, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 8,
      "Child of zumareshandler.dll - Core UI Layout coordinates for custom resolution & stage select." },
    { "resources_extra.xml", "properties/", 1, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll & zumatestingkit.dll - Defines XML resources for extra balls, powerups, locked buttons, and stages." },
    { "baBallBlack.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Black expansion ball sphere 30-frame animation." },
    { "baBallCream.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Cream expansion ball sphere 30-frame animation." },
    { "baBallCyan.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Cyan expansion ball sphere 30-frame animation." },
    { "baBallNavy.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Navy expansion ball sphere 30-frame animation." },
    { "baBallOrange.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Orange expansion ball sphere 30-frame animation." },
    { "baDotz_extra.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Frog shooter 12-ball indicator back dots strip." },
    { "baAccuracyBlack.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Accuracy powerup for Black balls." },
    { "baAccuracyCream.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Accuracy powerup for Cream balls." },
    { "baAccuracyCyan.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Accuracy powerup for Cyan balls." },
    { "baAccuracyNavy.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Accuracy powerup for Navy balls." },
    { "baAccuracyOrange.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Accuracy powerup for Orange balls." },
    { "baBackwardsBlack.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Backwards powerup for Black balls." },
    { "baBackwardsCream.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Backwards powerup for Cream balls." },
    { "baBackwardsCyan.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Backwards powerup for Cyan balls." },
    { "baBackwardsNavy.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Backwards powerup for Navy balls." },
    { "baBackwardsOrange.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Backwards powerup for Orange balls." },
    { "baBombBlack.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Bomb explosion powerup for Black balls." },
    { "baBombCream.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Bomb explosion powerup for Cream balls." },
    { "baBombCyan.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Bomb explosion powerup for Cyan balls." },
    { "baBombNavy.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Bomb explosion powerup for Navy balls." },
    { "baBombOrange.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Bomb explosion powerup for Orange balls." },
    { "baLightBlack.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Lighting / Precision powerup for Black balls." },
    { "baLightCream.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Lighting / Precision powerup for Cream balls." },
    { "baLightCyan.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Lighting / Precision powerup for Cyan balls." },
    { "baLightNavy.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Lighting / Precision powerup for Navy balls." },
    { "baLightOrange.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Lighting / Precision powerup for Orange balls." },
    { "baSlowBlack.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Slow-down powerup for Black balls." },
    { "baSlowCream.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Slow-down powerup for Cream balls." },
    { "baSlowCyan.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Slow-down powerup for Cyan balls." },
    { "baSlowNavy.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Slow-down powerup for Navy balls." },
    { "baSlowOrange.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Slow-down powerup for Orange balls." },
    { "advdoor5.jpg & _advdoor5.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 6,
      "Child of zumatestingkit.dll - Temple 5 Stage door frame and mask." },
    { "advtemple5.jpg & _advtemple5.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 6,
      "Child of zumatestingkit.dll - Temple 5 island map graphic and mask." },
    { "advtemple5_tut.jpg", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 6,
      "Child of zumatestingkit.dll - Temple 5 tutorial dialog preview banner." },
    { "DialogButtonLocked.jpg & _Dialogbuttonlocked.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 6,
      "Child of zumatestingkit.dll - Locked stage button graphic and mask." },
    { "helpback_dev.jpg", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 6,
      "Child of zumatestingkit.dll - Developer help modal background frame." },
    { "helpfront_dev.jpg & _helpfront_dev.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 6,
      "Child of zumatestingkit.dll - Developer help modal foreground controls." },
    { "tut_mouse_m.jpg & tut_mouse_m_.jpg", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 6,
      "Child of zumatestingkit.dll - Middle mouse click tutorial diagram." },
    { "tut_mouse_r.jpg & tut_mouse_r_.jpg", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 6,
      "Child of zumatestingkit.dll - Right mouse click tutorial diagram." },
    { "outscreen.jpg", "images/", 2, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Optional Asset - Widescreen background pillarbox border overlay image." },
    { "_mmeyemask.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Eye Alpha Mask." },
    { "_mmsunglow.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Sun Glow Backdrop Overlay." },
    { "advback.jpg & _advback.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Adventure Mode Island Screen Backdrop." },
    { "advdoor1a.jpg & _advdoor1a.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 1 Door A Graphic & Alpha Mask." },
    { "advdoor1b.jpg & _advdoor1b.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 1 Door B Graphic & Alpha Mask." },
    { "advdoor1c.jpg & _advdoor1c.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 1 Door C Graphic & Alpha Mask." },
    { "advdoor2a.jpg & _advdoor2a.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 2 Door A Graphic & Alpha Mask." },
    { "advdoor2b.jpg & _advdoor2b.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 2 Door B Graphic & Alpha Mask." },
    { "advdoor2c.jpg & _advdoor2c.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 2 Door C Graphic & Alpha Mask." },
    { "advdoor3a.jpg & _advdoor3a.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 3 Door A Graphic & Alpha Mask." },
    { "advdoor3b.jpg & _advdoor3b.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 3 Door B Graphic & Alpha Mask." },
    { "advdoor3c.jpg & _advdoor3c.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 3 Door C Graphic & Alpha Mask." },
    { "advdoor4a.jpg & _advdoor4a.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 4 Door A Graphic & Alpha Mask." },
    { "advdoor4b.jpg & _advdoor4b.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 4 Door B Graphic & Alpha Mask." },
    { "advdoor4c.jpg & _advdoor4c.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 4 Door C Graphic & Alpha Mask." },
    { "advdoor5.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 5 Door Graphic." },
    { "advhighscore.gif & _advhighscore.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Adventure High Score Plate & Mask." },
    { "advmainmenubutton.jpg & _advmainmenubutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Adventure Main Menu Button & Mask." },
    { "advmiddle.jpg & _advmiddle.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Adventure Mode Center Map Panel & Mask." },
    { "advplaybutton.jpg & _advplaybutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Adventure Play Button & Mask." },
    { "advsky.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Adventure Mode Sky Backdrop Graphic." },
    { "advstage.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Adventure Stage Marker Graphic." },
    { "advtemple1.jpg & _advtemple1.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 1 Map Graphic & Alpha Mask." },
    { "advtemple2.jpg & _advtemple2.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 2 Map Graphic & Alpha Mask." },
    { "advtemple2v.jpg & _advtemple2v.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 2 Variation Map & Alpha Mask." },
    { "advtemple3.jpg & _advtemple3.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 3 Map Graphic & Alpha Mask." },
    { "advtemple3v.jpg & _advtemple3v.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 3 Variation Map & Alpha Mask." },
    { "advtemple4.jpg & _advtemple4.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 4 Map Graphic & Alpha Mask." },
    { "advtemple5.jpg & _advtemple5.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 5 Map Graphic & Alpha Mask." },
    { "advtemple5_tut.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Temple 5 Tutorial Dialog Preview Banner." },
    { "advtitle.jpg & _advtitle.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Adventure Mode Title Header & Mask." },
    { "gauntbackbutton.jpg & _gauntbackbutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Back Button & Mask." },
    { "gauntdoor1.jpg & _gauntdoor1.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Door 1 Graphic & Mask." },
    { "gauntdoor2.jpg & _gauntdoor2.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Door 2 Graphic & Mask." },
    { "gauntdoor3.jpg & _gauntdoor3.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Door 3 Graphic & Mask." },
    { "gauntdoor4.jpg & _gauntdoor4.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Door 4 Graphic & Mask." },
    { "gaunteaglegem.gif & _gaunteaglegem.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Eagle Gem Badge & Mask." },
    { "gaunthighscore.gif & _gaunthighscore.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet High Score Plate & Mask." },
    { "gauntjaguargem.gif & _gauntjaguargem.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Jaguar Gem Badge & Mask." },
    { "gauntmainmenubutton.jpg & _gauntmainmenubutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Main Menu Button & Mask." },
    { "gauntnextbutton.jpg & _gauntnextbutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Next Button & Mask." },
    { "gauntplaybutton.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Play Button Graphic." },
    { "gauntpracticebutton.jpg & _gauntpracticebutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Practice Button & Mask." },
    { "gauntscreen.jpg & _gauntscreen.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Screen Frame & Alpha Mask." },
    { "gauntsky.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Sky Backdrop Graphic." },
    { "gauntsungem.gif & _gauntsungem.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Sun Gem Badge & Mask." },
    { "gauntsurvivalbutton.jpg & _gauntsurvivalbutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Survival Button & Mask." },
    { "gaunttitle.gif & _gaunttitle.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Gauntlet Mode Title Banner & Mask." },
    { "happyending.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Adventure Victory Ending Screen Graphic." },
    { "helpback.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Help Screen Background Frame Graphic." },
    { "helpback_dev.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Developer Help Modal Background Frame." },
    { "helpfront.jpg & _helpfront.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Help Screen Foreground Controls & Mask." },
    { "helpfront_dev.jpg & _helpfront_dev.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Developer Help Foreground Controls & Mask." },
    { "loaderbar.gif & _loaderbar.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Widescreen Scaled Loading Progress Bar." },
    { "loadingscreen.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Widescreen Scaled Loading Splash Screen." },
    { "menubar.jpg & _menubar.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Procedural Seamless Widescreen Menubar." },
    { "mmarcadebutton.jpg & _mmarcadebutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Adventure Mode Button & Mask." },
    { "mmeyeleft.gif & _mmeyeleft.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Frog Left Eye Animation & Mask." },
    { "mmeyeright.gif & _mmeyeright.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Frog Right Eye Animation & Mask." },
    { "mmgauntletbutton.jpg & _mmgauntletbutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Gauntlet Mode Button & Mask." },
    { "mmhat.jpg & _mmhat.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Hat Overlay & Alpha Mask." },
    { "mmmoregamesbutton.jpg & _mmmoregamesbutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu More Games Button & Mask." },
    { "mmoptionsbutton.jpg & _mmoptionsbutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Options Button & Mask." },
    { "mmquitbutton.jpg & _mmquitbutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Quit Game Button & Mask." },
    { "mmscreen.jpg & _mmscreen.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Background Plate & Alpha Mask." },
    { "mmsky.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Sky Backdrop Graphic." },
    { "mmsun.gif & _mmsun.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Main Menu Rotating Sun Animation & Mask." },
    { "moregamesbutton.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - More Games Dialog Button Graphic." },
    { "moregamesscreen.jpg & _moregamesscreen.gif", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - More Games Modal Screen & Alpha Mask." },
    { "nebula1.jpg", "imagescustomres/", 3, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 8,
      "Child of zumareshandler.dll - Space / Cosmos Secret Backdrop Graphic." },
    { "baBallBrown.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Brown expansion ball sphere 30-frame animation." },
    { "baAccuracyBrown.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Accuracy powerup for Brown balls." },
    { "baBackwardsBrown.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Backwards powerup for Brown balls." },
    { "baBombBrown.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Bomb explosion powerup for Brown balls." },
    { "baLightBrown.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Lighting / Precision powerup for Brown balls." },
    { "baSlowBrown.gif", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 1,
      "Child of zumaextracolor.dll - Slow-down powerup for Brown balls." },
    { "zumaoverlay.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, true, -1,
      "Stacked Overlay Engine - Loads companion <image>_overlay / _overlay1..N layers over matching images." },
    { "zumablends.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Affinity Blend Modes Engine - Implements 33 Affinity blend modes for layers and companion overlays." },
    { "overlay.xml", "properties/", 1, ZC_COMP_TYPE_OPTIONAL, true, 130,
      "Child of zumaoverlay.dll - Configures Affinity blend modes for stacked _overlay / _overlay1..N assets." },
    { "zumatransition.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, true, -1,
      "Screen Transition Engine - Drives hybrid time-warped animated WebP camera transitions between UI panels." },
    { "transitions.xml", "properties/", 1, ZC_COMP_TYPE_OPTIONAL, true, 133,
      "Child of zumatransition.dll - Configures animated WebP camera transition routes and time-warp curves." },
    { "zumaextraoption.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Extended Options & Adaptive 3-D Visual Engine - Upgrades '3-D Hardware Acceleration' to '3-D Visual Acceleration' (CPUID SSE2 + scalar bilinear rotator keeping DirectDraw in fast RAM canvas) and adds Animated WebP & Colorblind Mode checkboxes in OptionsDialog." },
    { "zumacolorblind.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Colorblind Symbol Overlay Engine - Renders high-contrast glowing symbols on full-color balls, bullets, frog mouth, and back indicator." },
    { "_baSymbol.jpg", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 136,
      "Child of zumacolorblind.dll - 12-color 32x32 colorblind ball & frog mouth symbol alpha overlay sheet." },
    { "_baDotSymbol.jpg", "images/", 2, ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, 136,
      "Child of zumacolorblind.dll - 12-color 15x15 colorblind frog next-ball indicator symbol alpha sheet." },
    { "zumacompleluxelogo.png", "images/", 2, ZC_COMP_TYPE_DEPENDENT_VISUAL, false, 5,
      "Child of zumacplxcredit.dll - Zuma Compleluxe logo banner rendered on the Credits screen." },
    { "zumaerrorreport.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Modern Clay Error & Crash Reporter - Replaces legacy Win32 crash dialogs with an adaptive Light/Dark UI, generates crash.txt, and provides Copy & GitHub/GitLab issue reporting." },
    { "zumaextraskin.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Parameterized Level Variants & Skins - Enables conditional when= sprites/cutouts/bgalphas/treasurepoints per StageProgression varN, per-profile Adventure unlocks, Gauntlet stone skin switcher, and Random-within-Random." },
    { "zumacustompath.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Relative Level Asset Path Engine - Enables forward/backward relative paths (./, ../, /, @/) for id, dir, image, curve, sprite, cutout, bgalpha, and skin assets clamped to the game root." },
    { "zumacolorramp.dll", "modules/", 0, ZC_COMP_TYPE_OPTIONAL, false, -1,
      "Dynamic Color Ramp-Up & Balance Engine - Gradually ramps active ball colors from 4..12 with Zuma Bar progress, scales repeat/single pairs, and balances high-stage pacing in RAM across Full & Patch-Only modes." },
};

#define ZC_COMP_CAT_COUNT 4

static const struct {
    const char *title;
    int cat_id;
} s_comp_cats[ZC_COMP_CAT_COUNT] = {
    { "modules/ (Sidecar Native Dynamic Libraries)", 0 },
    { "properties/ (XML Game Definitions)", 1 },
    { "images/ (UI & Gameplay Graphics)", 2 },
    { "imagescustomres/ (Widescreen Scaled Graphics)", 3 }
};

/* Collects g_comp_metas indices belonging to cat_id, keeping 12th color Brown assets grouped with sibling colors inside images/. */
static int zc_collect_cat_indices(int cat_id, int out_idxs[ZC_COMP_COUNT]) {
    int n = 0;
    if (cat_id == 2) {
        /* Spheres: Black..Orange (14..18) + Brown (124) */
        for (int i = 14; i <= 18; ++i) out_idxs[n++] = i;
        out_idxs[n++] = 124;
        /* Next-ball indicator dot strip */
        out_idxs[n++] = 19;
        /* Powerups (Accuracy, Backwards, Bomb, Light, Slow) + Brown sibling at each row end */
        for (int row = 0; row < 5; ++row) {
            int base = 20 + row * 5;
            for (int c = 0; c < 5; ++c) out_idxs[n++] = base + c;
            out_idxs[n++] = 125 + row;
        }
        /* Remaining gameplay/dev/temple5/colorblind/credits images (45..53, 137..139) */
        for (int i = 45; i <= 53; ++i) out_idxs[n++] = i;
        out_idxs[n++] = 137;
        out_idxs[n++] = 138;
        out_idxs[n++] = 139;
        return n;
    }
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        if (g_comp_metas[i].category == cat_id) {
            out_idxs[n++] = i;
        }
    }
    return n;
}

/* UI Click and Interactive Regions */
static RECT s_rc_toolbar;
static RECT s_rc_seg_patch_only;
static RECT s_rc_seg_full_game;

static RECT s_rc_btn_theme;
static RECT s_rc_input_dir;
static RECT s_rc_btn_browse;
static RECT s_rc_badge_status;

static RECT s_rc_combo_res;
static RECT s_rc_input_w;
static RECT s_rc_lbl_x;
static RECT s_rc_input_h;

static RECT s_rc_combo_spheres;

static RECT s_rc_btn_comp_check_all;
static RECT s_rc_btn_comp_desel_all;
static RECT s_rc_comp_box;
static RECT s_rc_comp_scroll_track;
static RECT s_rc_comp_scroll_thumb;
static RECT s_rc_comp_items[ZC_COMP_COUNT];
static RECT s_rc_comp_cat_headers[ZC_COMP_CAT_COUNT];
static RECT s_rc_comp_cat_all[ZC_COMP_CAT_COUNT];
static RECT s_rc_comp_cat_none[ZC_COMP_CAT_COUNT];
static RECT s_rc_comp_tooltip;
static bool s_is_dragging_comp_scroll = false;
static int  s_drag_comp_start_y = 0;
static int  s_drag_comp_start_scroll = 0;

static inline bool zc_ui_is_comp_omitted(int idx) {
    if (idx < 0 || idx >= ZC_COMP_COUNT) return false;
    if (g_ui_state.is_lite && g_comp_metas[idx].omitted_in_lite) return true;
    if (g_ui_state.custom_w == 640 && g_ui_state.custom_h == 480 && g_comp_metas[idx].category == 3) return true;
    return false;
}

static COLORREF zc_get_comp_color(zc_comp_type_t type, bool is_omitted, bool is_dark) {
    if (is_omitted) {
        return is_dark ? RGB(120, 130, 145) : RGB(140, 148, 160);
    }
    switch (type) {
        case ZC_COMP_TYPE_CORE:
            return is_dark ? RGB(56, 152, 255) : RGB(24, 110, 210);
        case ZC_COMP_TYPE_DEPENDENT_CRITICAL:
            return is_dark ? RGB(245, 140, 30) : RGB(220, 110, 10);
        case ZC_COMP_TYPE_DEPENDENT_VISUAL:
            return is_dark ? RGB(235, 195, 35) : RGB(200, 160, 10);
        case ZC_COMP_TYPE_OPTIONAL:
        default:
            return is_dark ? RGB(46, 194, 126) : RGB(30, 150, 90);
    }
}

static int zc_comp_get_total_content_h(void) {
    int item_h = 20;
    int cat_h = 20;
    int bottom_pad = 0;
    return (ZC_COMP_CAT_COUNT * cat_h) + (ZC_COMP_COUNT * item_h) + bottom_pad;
}

static int zc_comp_get_max_scroll(void) {
    int box_h = s_rc_comp_box.bottom - s_rc_comp_box.top;
    int total_h = zc_comp_get_total_content_h();
    int max_s = total_h - (box_h - 4);
    return (max_s > 0) ? max_s : 0;
}

static RECT s_rc_menu_res_items[3];
static RECT s_rc_menu_sph_items[2];

static RECT s_rc_btn_patch;
static RECT s_rc_btn_restore;
static RECT s_rc_btn_launch;
static RECT s_rc_log_card;
static RECT s_rc_btn_log_copy;
static RECT s_rc_btn_log_clear;
static DWORD s_log_copy_feedback_until = 0;
static bool  s_log_copy_feedback_active = false;
static RECT s_rc_scroll_track;
static RECT s_rc_scroll_thumb;
static RECT s_rc_hscroll_track;
static RECT s_rc_hscroll_thumb;

static void zc_sync_res_preset_auto(void) {
    if (g_ui_state.custom_w == 640 && g_ui_state.custom_h == 480) {
        g_ui_state.res_preset = ZC_RES_PRESET_640x480;
    } else if (g_ui_state.custom_w == 1200 && g_ui_state.custom_h == 675) {
        g_ui_state.res_preset = ZC_RES_PRESET_1200x675;
    } else {
        g_ui_state.res_preset = ZC_RES_PRESET_CUSTOM;
    }
}

static void zc_snapshot_patch_only_state(void) {
    g_ui_state.patch_only_res_preset = g_ui_state.res_preset;
    g_ui_state.patch_only_w = (g_ui_state.custom_w >= 480) ? g_ui_state.custom_w : 640;
    g_ui_state.patch_only_h = (g_ui_state.custom_h >= 320) ? g_ui_state.custom_h : 480;
    g_ui_state.patch_only_official_spheres = g_ui_state.official_spheres;
    memcpy(g_ui_state.patch_only_comp_checked, g_ui_state.comp_checked, sizeof(g_ui_state.comp_checked));
}

static void zc_restore_patch_only_state(void) {
    g_ui_state.custom_w = (g_ui_state.patch_only_w >= 480) ? g_ui_state.patch_only_w : 640;
    g_ui_state.custom_h = (g_ui_state.patch_only_h >= 320) ? g_ui_state.patch_only_h : 480;
    zc_sync_res_preset_auto();
    g_ui_state.official_spheres = g_ui_state.patch_only_official_spheres;
    memcpy(g_ui_state.comp_checked, g_ui_state.patch_only_comp_checked, sizeof(g_ui_state.comp_checked));
}

static void zc_commit_custom_res_edit(void) {
    if (g_ui_state.editing_custom_w) {
        int val = atoi(g_ui_state.edit_buf);
        if (val < 480) val = 480;
        g_ui_state.custom_w = val;
        zc_sync_res_preset_auto();
        g_ui_state.editing_custom_w = false;
    } else if (g_ui_state.editing_custom_h) {
        int val = atoi(g_ui_state.edit_buf);
        if (val < 320) val = 320;
        g_ui_state.custom_h = val;
        zc_sync_res_preset_auto();
        g_ui_state.editing_custom_h = false;
    }
}

static bool pt_in_rc(const RECT *rc, int x, int y) {
    return (x >= rc->left && x <= rc->right && y >= rc->top && y <= rc->bottom);
}

/* Cached GDI SolidBrush & Pen Pool (avoids per-frame Create/Delete kernel churn) */
typedef struct { COLORREF col; HBRUSH h; } zc_brush_cache_entry_t;
typedef struct { int width; COLORREF col; HPEN h; } zc_pen_cache_entry_t;
#define ZC_BRUSH_CACHE_CAP 64
#define ZC_PEN_CACHE_CAP   32
static zc_brush_cache_entry_t s_brush_cache[ZC_BRUSH_CACHE_CAP];
static int s_brush_cache_cnt = 0;
static int s_brush_cache_next = 0;
static zc_pen_cache_entry_t s_pen_cache[ZC_PEN_CACHE_CAP];
static int s_pen_cache_cnt = 0;
static int s_pen_cache_next = 0;

static HBRUSH zc_cached_brush(COLORREF col) {
    for (int i = 0; i < s_brush_cache_cnt; ++i) {
        if (s_brush_cache[i].col == col && s_brush_cache[i].h) return s_brush_cache[i].h;
    }
    HBRUSH h = CreateSolidBrush(col);
    if (!h) return (HBRUSH)GetStockObject(NULL_BRUSH);
    int slot = (s_brush_cache_cnt < ZC_BRUSH_CACHE_CAP) ? s_brush_cache_cnt++ : s_brush_cache_next;
    if (s_brush_cache_cnt == ZC_BRUSH_CACHE_CAP) {
        if (s_brush_cache[slot].h) DeleteObject(s_brush_cache[slot].h);
        s_brush_cache_next = (s_brush_cache_next + 1) % ZC_BRUSH_CACHE_CAP;
    }
    s_brush_cache[slot].col = col;
    s_brush_cache[slot].h = h;
    return h;
}

static HPEN zc_cached_pen(int width, COLORREF col) {
    for (int i = 0; i < s_pen_cache_cnt; ++i) {
        if (s_pen_cache[i].width == width && s_pen_cache[i].col == col && s_pen_cache[i].h) return s_pen_cache[i].h;
    }
    HPEN h = CreatePen(PS_SOLID, width, col);
    if (!h) return (HPEN)GetStockObject(BLACK_PEN);
    int slot = (s_pen_cache_cnt < ZC_PEN_CACHE_CAP) ? s_pen_cache_cnt++ : s_pen_cache_next;
    if (s_pen_cache_cnt == ZC_PEN_CACHE_CAP) {
        if (s_pen_cache[slot].h) DeleteObject(s_pen_cache[slot].h);
        s_pen_cache_next = (s_pen_cache_next + 1) % ZC_PEN_CACHE_CAP;
    }
    s_pen_cache[slot].width = width;
    s_pen_cache[slot].col = col;
    s_pen_cache[slot].h = h;
    return h;
}

static void zc_free_gdi_caches(void) {
    for (int i = 0; i < s_brush_cache_cnt; ++i) {
        if (s_brush_cache[i].h) { DeleteObject(s_brush_cache[i].h); s_brush_cache[i].h = NULL; }
    }
    for (int i = 0; i < s_pen_cache_cnt; ++i) {
        if (s_pen_cache[i].h) { DeleteObject(s_pen_cache[i].h); s_pen_cache[i].h = NULL; }
    }
    s_brush_cache_cnt = 0; s_brush_cache_next = 0;
    s_pen_cache_cnt = 0; s_pen_cache_next = 0;
}

static RECT zc_get_clay_rect(Clay_ElementId id) {
    Clay_ElementData d = Clay_GetElementData(id);
    if (d.found) {
        return (RECT){
            (int)d.boundingBox.x,
            (int)d.boundingBox.y,
            (int)(d.boundingBox.x + d.boundingBox.width),
            (int)(d.boundingBox.y + d.boundingBox.height)
        };
    }
    return (RECT){ 0, 0, 0, 0 };
}

/* Clay Text Measurement Callback */
static Clay_Dimensions clay_measure_text_cb(Clay_StringSlice text, Clay_TextElementConfig *config, void *userData) {
    HDC hdc = (HDC)userData;
    bool rel = false;
    if (!hdc) {
        if (!s_measure_dc) s_measure_dc = CreateCompatibleDC(NULL);
        hdc = s_measure_dc;
    }
    if (!hdc) {
        hdc = GetDC(NULL);
        rel = true;
    }

    HFONT font = g_ui_state.font_primary_regular;
    if (config->fontId == 1) font = g_ui_state.font_primary_bold;
    else if (config->fontId == 2) font = g_ui_state.font_title_bold;
    else if (config->fontId == 3) font = g_ui_state.font_mono_regular;
    else if (config->fontId == 4) font = g_ui_state.font_mono_bold;

    if (!font) font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

    HFONT old = (HFONT)SelectObject(hdc, font);
    RECT rc = {0, 0, 0, 0};
    DrawTextA(hdc, text.chars, text.length, &rc, DT_CALCRECT | DT_NOPREFIX | DT_SINGLELINE);
    SelectObject(hdc, old);

    if (rel) ReleaseDC(NULL, hdc);
    return (Clay_Dimensions){ (float)(rc.right - rc.left), (float)(rc.bottom - rc.top) };
}

static void clay_error_cb(Clay_ErrorData err) {
    char buf[512];
    snprintf(buf, sizeof(buf), "[Clay Error] %.*s\n", (int)err.errorText.length, err.errorText.chars);
    OutputDebugStringA(buf);
}

/* Process-Private Embedded Font Loader */
static void load_font_from_rcdata(int res_id, int slot) {
    size_t sz = 0;
    const void *ptr = zc_resource_get_bytes(res_id, &sz);
    if (!ptr || sz == 0) return;
    DWORD num_fonts = 0;
    HANDLE h = AddFontMemResourceEx((PVOID)ptr, (DWORD)sz, NULL, &num_fonts);
    if (h) {
        g_ui_state.font_mem_handles[slot] = h;
    }
}

static void init_embedded_fonts(void) {
    load_font_from_rcdata(IDR_FONT_ATKINSON_REGULAR, 0);
    load_font_from_rcdata(IDR_FONT_ATKINSON_BOLD, 1);
    load_font_from_rcdata(IDR_FONT_JETBRAINS_REGULAR, 2);
    load_font_from_rcdata(IDR_FONT_JETBRAINS_BOLD, 3);

    g_ui_state.font_primary_regular = CreateFontA(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, "Atkinson Hyperlegible");
    g_ui_state.font_primary_bold    = CreateFontA(-13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, "Atkinson Hyperlegible");
    g_ui_state.font_title_bold      = CreateFontA(-18, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, "Atkinson Hyperlegible");
    g_ui_state.font_mono_regular    = CreateFontA(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        FIXED_PITCH | FF_MODERN, "JetBrains Mono");
    g_ui_state.font_mono_bold       = CreateFontA(-12, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        FIXED_PITCH | FF_MODERN, "JetBrains Mono");

    if (!g_ui_state.font_primary_regular) g_ui_state.font_primary_regular = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!g_ui_state.font_primary_bold)    g_ui_state.font_primary_bold    = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!g_ui_state.font_title_bold)      g_ui_state.font_title_bold      = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (!g_ui_state.font_mono_regular)    g_ui_state.font_mono_regular    = (HFONT)GetStockObject(SYSTEM_FIXED_FONT);
    if (!g_ui_state.font_mono_bold)       g_ui_state.font_mono_bold       = (HFONT)GetStockObject(SYSTEM_FIXED_FONT);
}

void zc_ui_set_theme(zc_theme_t theme) {
    static bool s_in_ui_set_theme = false;
    if (s_in_ui_set_theme) return;
    s_in_ui_set_theme = true;

    g_ui_state.theme = theme;
    bool is_dark = (theme == ZC_THEME_DARK);

    if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
        update_window_theme_attributes(g_ui_state.hwnd, is_dark);
        InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    }

    s_in_ui_set_theme = false;
}

#ifndef PROCESS_QUERY_LIMITED_INFORMATION
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#endif

static bool zc_match_running_exe_entry(const PROCESSENTRY32 *pe) {
    if (!pe) return false;
    const char *target_exe = (g_ui_state.zuma_exe_name[0]) ? g_ui_state.zuma_exe_name : "Zuma.exe";
    if (_stricmp(pe->szExeFile, target_exe) != 0 && _stricmp(pe->szExeFile, "Zuma.exe") != 0) {
        return false;
    }
    if (!g_ui_state.zuma_dir[0]) return true;

    typedef BOOL (WINAPI *PFN_QueryFullProcessImageNameA)(HANDLE, DWORD, LPSTR, PDWORD);
    static PFN_QueryFullProcessImageNameA s_pfnQueryFull = NULL;
    static bool s_query_resolved = false;
    if (!s_query_resolved) {
        s_query_resolved = true;
        HMODULE hK32 = GetModuleHandleA("kernel32.dll");
        if (hK32) {
            s_pfnQueryFull = (PFN_QueryFullProcessImageNameA)GetProcAddress(hK32, "QueryFullProcessImageNameA");
        }
    }
    if (!s_pfnQueryFull) return true;

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe->th32ProcessID);
    if (!hProc) return true;

    char full_path[MAX_PATH] = {0};
    DWORD path_len = MAX_PATH;
    bool matched = true;
    if (s_pfnQueryFull(hProc, 0, full_path, &path_len) && path_len > 0) {
        char norm_dir[MAX_PATH] = {0};
        strncpy(norm_dir, g_ui_state.zuma_dir, sizeof(norm_dir) - 1);
        size_t dlen = strlen(norm_dir);
        while (dlen > 0 && (norm_dir[dlen - 1] == '\\' || norm_dir[dlen - 1] == '/')) {
            norm_dir[--dlen] = '\0';
        }
        matched = (dlen > 0 && _strnicmp(full_path, norm_dir, dlen) == 0 &&
                   (full_path[dlen] == '\\' || full_path[dlen] == '/'));
    }
    CloseHandle(hProc);
    return matched;
}

static bool zc_find_running_zuma_process(DWORD *out_pid) {
    if (out_pid) *out_pid = 0;
    if (!g_ui_state.is_valid_dir || !g_ui_state.zuma_dir[0]) return false;

    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return false;

    PROCESSENTRY32 pe;
    memset(&pe, 0, sizeof(pe));
    pe.dwSize = sizeof(pe);

    bool found = false;
    if (Process32First(hSnap, &pe)) {
        do {
            if (zc_match_running_exe_entry(&pe)) {
                if (out_pid) *out_pid = pe.th32ProcessID;
                found = true;
                break;
            }
        } while (Process32Next(hSnap, &pe));
    }
    CloseHandle(hSnap);
    return found;
}

void zc_ui_poll_game_status(void) {
    DWORD pid = 0;
    bool running = zc_find_running_zuma_process(&pid);
    bool changed = (running != g_ui_state.is_game_running) || (running && pid != g_ui_state.game_pid);
    if (changed) {
        bool was_running = g_ui_state.is_game_running;
        g_ui_state.is_game_running = running;
        g_ui_state.game_pid = running ? pid : 0;
        if (was_running && !running) {
            zc_ui_log("[GAME] Zuma.exe process exited.");
        }
        if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
            InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        }
    }
}

static bool zc_terminate_running_zuma_processes(bool *out_access_denied) {
    bool denied = false;
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32 pe;
        memset(&pe, 0, sizeof(pe));
        pe.dwSize = sizeof(pe);
        if (Process32First(hSnap, &pe)) {
            do {
                if (zc_match_running_exe_entry(&pe)) {
                    HANDLE hProc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
                    if (hProc) {
                        if (!TerminateProcess(hProc, 0)) {
                            if (GetLastError() == ERROR_ACCESS_DENIED) denied = true;
                        } else {
                            WaitForSingleObject(hProc, 3000);
                        }
                        CloseHandle(hProc);
                    } else if (GetLastError() == ERROR_ACCESS_DENIED) {
                        denied = true;
                    }
                }
            } while (Process32Next(hSnap, &pe));
        }
        CloseHandle(hSnap);
    }
    Sleep(150);
    zc_ui_poll_game_status();
    if (out_access_denied) *out_access_denied = denied;
    return !g_ui_state.is_game_running;
}

static bool zc_dir_exists(const char *base_dir, const char *sub_dir) {
    char p[MAX_PATH];
    snprintf(p, sizeof(p), "%s\\%s", base_dir, sub_dir);
    DWORD attr = GetFileAttributesA(p);
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
}

static bool zc_file_exists_non_dir(const char *path) {
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY));
}

static void zc_ui_log_folder_inspection(const char *source_tag) {
    char line[512];
    const char *tag = (source_tag && *source_tag) ? source_tag : "DETECT";
    snprintf(line, sizeof(line), "[DETECT] (%s) Inspecting target folder: %s",
             tag, g_ui_state.zuma_dir[0] ? g_ui_state.zuma_dir : "(none)");
    zc_ui_log(line);

    if (g_ui_state.is_valid_dir) {
        const char *exe_name = g_ui_state.zuma_exe_name[0] ? g_ui_state.zuma_exe_name : "Zuma.exe";
        char exe_path[MAX_PATH];
        snprintf(exe_path, sizeof(exe_path), "%s\\%s", g_ui_state.zuma_dir, exe_name);
        WIN32_FILE_ATTRIBUTE_DATA fad;
        DWORD kb = 0;
        if (GetFileAttributesExA(exe_path, GetFileExInfoStandard, &fad)) {
            ULONGLONG bytes = (((ULONGLONG)fad.nFileSizeHigh) << 32) | (ULONGLONG)fad.nFileSizeLow;
            kb = (DWORD)((bytes + 1023ULL) / 1024ULL);
        }
        snprintf(line, sizeof(line), "  [OK] Game executable verified: %s (32-bit PE x86, %lu KB)", exe_name, (unsigned long)kb);
        zc_ui_log(line);

        const char *core_dirs[] = { "images", "properties", "sounds", "levels", "music" };
        char dirs_found[256] = {0};
        for (size_t i = 0; i < sizeof(core_dirs) / sizeof(core_dirs[0]); ++i) {
            if (zc_dir_exists(g_ui_state.zuma_dir, core_dirs[i])) {
                if (dirs_found[0]) strncat(dirs_found, ", ", sizeof(dirs_found) - strlen(dirs_found) - 1);
                strncat(dirs_found, core_dirs[i], sizeof(dirs_found) - strlen(dirs_found) - 1);
                strncat(dirs_found, "\\", sizeof(dirs_found) - strlen(dirs_found) - 1);
            }
        }
        snprintf(line, sizeof(line), "  [OK] Core asset directories found: %s", dirs_found[0] ? dirs_found : "(minimal structure)");
        zc_ui_log(line);

        char bak1[MAX_PATH], bak2[MAX_PATH], bak3[MAX_PATH];
        snprintf(bak1, sizeof(bak1), "%s\\modules\\bak\\%s", g_ui_state.zuma_dir, exe_name);
        snprintf(bak2, sizeof(bak2), "%s\\modules\\bak\\Zuma.exe", g_ui_state.zuma_dir);
        snprintf(bak3, sizeof(bak3), "%s\\%s.bak", g_ui_state.zuma_dir, exe_name);
        bool has_bak = zc_file_exists_non_dir(bak1) || zc_file_exists_non_dir(bak2) || zc_file_exists_non_dir(bak3);

        if (g_ui_state.is_patched) {
            snprintf(line, sizeof(line), "  [OK] Patch signature detected (.zdata/.zldr section active%s)",
                     has_bak ? ", backup present" : "");
            zc_ui_log(line);
            zc_ui_log("[READY] Target folder is VALID and ALREADY PATCHED - Ready to launch or re-patch.");
        } else {
            zc_ui_log("  [OK] Clean vanilla executable detected (no prior patch sections).");
            zc_ui_log("[READY] Target folder is VALID and READY for patching.");
        }

        DWORD perm_err = 0;
        if (!zc_check_dir_writable(g_ui_state.zuma_dir, exe_name, &perm_err)) {
            if (!zc_is_process_elevated() && (perm_err == ERROR_ACCESS_DENIED || zc_is_protected_system_path(g_ui_state.zuma_dir))) {
                zc_ui_log("  [WARN] Folder requires Administrator privileges to modify. Administrator permission (UAC) will be requested when patching or restoring.");
            } else if (perm_err != ERROR_SHARING_VIOLATION) {
                zc_ui_log("  [WARN] Target folder or executable is write-protected (check file permissions or read-only flags).");
            }
        }
    } else {
        if (!g_ui_state.zuma_dir[0] || !zc_dir_exists(g_ui_state.zuma_dir, "images")) {
            zc_ui_log("  [WARN] Missing required component: images\\ asset directory not found.");
        } else {
            bool has_support = zc_dir_exists(g_ui_state.zuma_dir, "sounds") ||
                               zc_dir_exists(g_ui_state.zuma_dir, "properties") ||
                               zc_dir_exists(g_ui_state.zuma_dir, "levels") ||
                               zc_dir_exists(g_ui_state.zuma_dir, "data");
            if (!has_support) {
                zc_ui_log("  [WARN] Missing required component: sounds\\, properties\\, levels\\, or data\\ directory.");
            } else {
                zc_ui_log("  [WARN] Missing required component: valid 32-bit PE x86 Zuma.exe executable not found.");
            }
        }
        zc_ui_log("[INVALID] Target directory is not a valid Zuma Deluxe installation.");
    }
}

static void refresh_zuma_status(void) {
    static char s_last_pulled_dir[MAX_PATH] = {0};
    char exe[MAX_PATH] = "Zuma.exe";
    g_ui_state.is_valid_dir = zc_is_valid_zuma_dir(g_ui_state.zuma_dir, exe, sizeof(exe));
    if (g_ui_state.is_valid_dir) {
        strncpy(g_ui_state.zuma_exe_name, exe, sizeof(g_ui_state.zuma_exe_name) - 1);
        g_ui_state.is_patched = zc_is_already_patched(g_ui_state.zuma_dir);
        if (_stricmp(s_last_pulled_dir, g_ui_state.zuma_dir) != 0) {
            strncpy(s_last_pulled_dir, g_ui_state.zuma_dir, sizeof(s_last_pulled_dir) - 1);
            s_last_pulled_dir[sizeof(s_last_pulled_dir) - 1] = '\0';
            zc_config_pull_sidecars_from_dir(g_ui_state.zuma_dir);
        }
    } else {
        g_ui_state.is_patched = false;
    }
    zc_ui_poll_game_status();
}

static void auto_detect_zuma_dir(void) {
    // 0. Saved directory from configuration if valid
    char saved_exe[MAX_PATH] = {0};
    if (g_ui_state.zuma_dir[0] && zc_is_valid_zuma_dir(g_ui_state.zuma_dir, saved_exe, sizeof(saved_exe))) {
        strncpy(g_ui_state.zuma_exe_name, saved_exe, sizeof(g_ui_state.zuma_exe_name) - 1);
        refresh_zuma_status();
        return;
    }

    // 1. Highest Priority: The folder where ZuCompleluxe.exe itself is located
    char app_dir[MAX_PATH] = {0};
    if (GetModuleFileNameA(NULL, app_dir, sizeof(app_dir)) > 0) {
        char *last_slash = strrchr(app_dir, '\\');
        if (last_slash) *last_slash = '\0';

        char detected_exe[MAX_PATH] = {0};
        if (zc_is_valid_zuma_dir(app_dir, detected_exe, sizeof(detected_exe))) {
            strncpy(g_ui_state.zuma_dir, app_dir, sizeof(g_ui_state.zuma_dir) - 1);
            strncpy(g_ui_state.zuma_exe_name, detected_exe, sizeof(g_ui_state.zuma_exe_name) - 1);
            refresh_zuma_status();
            return;
        }
    }

    // 2. Second Priority: Current working directory
    char cur[MAX_PATH];
    GetCurrentDirectoryA(sizeof(cur), cur);
    char detected_exe[MAX_PATH] = {0};
    if (zc_is_valid_zuma_dir(cur, detected_exe, sizeof(detected_exe))) {
        strncpy(g_ui_state.zuma_dir, cur, sizeof(g_ui_state.zuma_dir) - 1);
        strncpy(g_ui_state.zuma_exe_name, detected_exe, sizeof(g_ui_state.zuma_exe_name) - 1);
        refresh_zuma_status();
        return;
    }

    // 3. Third Priority: Parent directory (e.g. if patcher is in a tools/ or patch/ subdirectory)
    if (app_dir[0]) {
        char parent_dir[MAX_PATH];
        strncpy(parent_dir, app_dir, sizeof(parent_dir) - 1);
        char *p_slash = strrchr(parent_dir, '\\');
        if (p_slash) {
            *p_slash = '\0';
            if (zc_is_valid_zuma_dir(parent_dir, detected_exe, sizeof(detected_exe))) {
                strncpy(g_ui_state.zuma_dir, parent_dir, sizeof(g_ui_state.zuma_dir) - 1);
                strncpy(g_ui_state.zuma_exe_name, detected_exe, sizeof(g_ui_state.zuma_exe_name) - 1);
                refresh_zuma_status();
                return;
            }
        }
    }

    // 4. Candidate installations
    const char *candidates[] = {
        "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Zuma Deluxe",
        "C:\\Program Files\\Steam\\steamapps\\common\\Zuma Deluxe",
        "D:\\SteamLibrary\\steamapps\\common\\Zuma Deluxe",
        "E:\\SteamLibrary\\steamapps\\common\\Zuma Deluxe",
        "C:\\Program Files (x86)\\PopCap Games\\Zuma Deluxe",
        "C:\\Program Files\\PopCap Games\\Zuma Deluxe"
    };

    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
        if (zc_is_valid_zuma_dir(candidates[i], detected_exe, sizeof(detected_exe))) {
            strncpy(g_ui_state.zuma_dir, candidates[i], sizeof(g_ui_state.zuma_dir) - 1);
            strncpy(g_ui_state.zuma_exe_name, detected_exe, sizeof(g_ui_state.zuma_exe_name) - 1);
            refresh_zuma_status();
            return;
        }
    }

    // Fallback: default to current directory or app directory
    strncpy(g_ui_state.zuma_dir, app_dir[0] ? app_dir : cur, sizeof(g_ui_state.zuma_dir) - 1);
    refresh_zuma_status();
}

void zc_ui_sanitize_omitted_components(void) {
    if (g_ui_state.full_game_mode) {
        g_ui_state.res_preset = ZC_RES_PRESET_1200x675;
        g_ui_state.custom_w = 1200;
        g_ui_state.custom_h = 675;
        g_ui_state.official_spheres = true;
        for (int i = 0; i < ZC_COMP_COUNT; ++i) {
            g_ui_state.comp_checked[i] = true;
        }
    } else {
        if (g_ui_state.custom_w < 480) g_ui_state.custom_w = 640;
        if (g_ui_state.custom_h < 320) g_ui_state.custom_h = 480;
        zc_sync_res_preset_auto();
    }
    if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
        InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    }
}

bool zc_ui_init(HWND hwnd, bool is_lite) {
    memset(&g_ui_state, 0, sizeof(g_ui_state));
    g_ui_state.hwnd = hwnd;
    g_ui_state.is_lite = is_lite;

    /* Default configuration prior to loading properties/zucomplexconf.ini */
    g_ui_state.official_spheres = true;
    g_ui_state.full_game_mode = false;
    g_ui_state.res_preset = ZC_RES_PRESET_640x480;
    g_ui_state.custom_w = 640;
    g_ui_state.custom_h = 480;
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        g_ui_state.comp_checked[i] = true;
    }
    zc_snapshot_patch_only_state();

    load_zc_config(is_lite);
    if (!g_zc_pref_remember_config) {
        g_ui_state.zuma_dir[0] = '\0';
        g_ui_state.full_game_mode = false;
        g_ui_state.official_spheres = true;
        g_ui_state.res_preset = ZC_RES_PRESET_1200x675;
        g_ui_state.custom_w = 1200;
        g_ui_state.custom_h = 675;
        for (int i = 0; i < ZC_COMP_COUNT; ++i) {
            g_ui_state.comp_checked[i] = true;
        }
        zc_snapshot_patch_only_state();
    } else if (g_zc_pref_auto_apply_preset && g_zc_active_preset >= 0 && g_zc_active_preset < g_zc_preset_count) {
        zc_preset_apply(g_zc_active_preset);
    }
    if (!g_ui_state.full_game_mode) {
        zc_snapshot_patch_only_state();
    }
    zc_ui_sanitize_omitted_components();

    bool init_dark = (g_zc_theme_pref == ZC_THEME_PREF_SYSTEM)
        ? is_system_dark_mode()
        : (g_zc_theme_pref == ZC_THEME_PREF_DARK);
    g_ui_state.theme = init_dark ? ZC_THEME_DARK : ZC_THEME_LIGHT;

    g_ui_state.window_w = 780;
    g_ui_state.window_h = 732;
    if (hwnd && IsWindow(hwnd)) {
        RECT rc;
        if (GetClientRect(hwnd, &rc) && rc.right > rc.left && rc.bottom > rc.top) {
            g_ui_state.window_w = rc.right - rc.left;
            g_ui_state.window_h = rc.bottom - rc.top;
        }
    }
    snprintf(g_ui_state.status_text, sizeof(g_ui_state.status_text), "Ready.");

    g_ui_state.comp_hovered_idx = -1;
    g_ui_state.comp_scroll_y = 0;

    init_embedded_fonts();

    if (!s_clay_init_done) {
        Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(ZC_CLAY_ARENA_CAP, zc_get_clay_arena_mem());
        Clay_Dimensions dim = { (float)g_ui_state.window_w, (float)g_ui_state.window_h };
        Clay_ErrorHandler err = { clay_error_cb, NULL };
        Clay_Initialize(arena, dim, err);
        Clay_SetMeasureTextFunction(clay_measure_text_cb, NULL);
        s_clay_init_done = true;
    }

    zc_ui_set_theme(g_ui_state.theme);
    g_ui_state.log_vis_lines = 8;
    auto_detect_zuma_dir();

    zc_ui_log("ZuCompleluxe " ZC_APP_VERSION_STR " initialized.");
    zc_ui_log_folder_inspection("STARTUP");
    if (g_ui_state.is_game_running) {
        char run_msg[128];
        snprintf(run_msg, sizeof(run_msg), "[GAME] Active %s process detected (PID %lu).",
                 g_ui_state.zuma_exe_name[0] ? g_ui_state.zuma_exe_name : "Zuma.exe",
                 (unsigned long)g_ui_state.game_pid);
        zc_ui_log(run_msg);
    }

    return true;
}

void zc_ui_cleanup(void) {
    if (g_ui_state.font_primary_regular) DeleteObject(g_ui_state.font_primary_regular);
    if (g_ui_state.font_primary_bold)    DeleteObject(g_ui_state.font_primary_bold);
    if (g_ui_state.font_title_bold)      DeleteObject(g_ui_state.font_title_bold);
    if (g_ui_state.font_mono_regular)    DeleteObject(g_ui_state.font_mono_regular);
    if (g_ui_state.font_mono_bold)       DeleteObject(g_ui_state.font_mono_bold);

    for (int i = 0; i < 4; ++i) {
        if (g_ui_state.font_mem_handles[i]) {
            RemoveFontMemResourceEx(g_ui_state.font_mem_handles[i]);
            g_ui_state.font_mem_handles[i] = NULL;
        }
    }

    if (g_ui_state.mem_bmp) DeleteObject(g_ui_state.mem_bmp);
    if (g_ui_state.mem_dc)  DeleteDC(g_ui_state.mem_dc);
    if (s_measure_dc)       DeleteDC(s_measure_dc);
    zc_free_gdi_caches();
}

void zc_ui_set_dimensions(int width, int height) {
    g_ui_state.window_w = width;
    g_ui_state.window_h = height;
    Clay_SetLayoutDimensions((Clay_Dimensions){ (float)width, (float)height });
}

static uint64_t zc_compute_hover_signature(int x, int y) {
    uint64_t sig = 14695981039346656037ULL;
    #define ZC_HOV_BIT(cond) do { sig ^= (uint64_t)((cond) ? 1u : 0u); sig *= 1099511628211ULL; } while (0)
    ZC_HOV_BIT(pt_in_rc(&s_rc_seg_patch_only, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_seg_full_game, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_input_dir, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_btn_browse, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_combo_res, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_combo_spheres, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_input_w, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_input_h, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_btn_comp_check_all, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_btn_comp_desel_all, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_comp_scroll_thumb, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_btn_log_copy, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_btn_log_clear, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_scroll_thumb, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_hscroll_thumb, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_btn_restore, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_btn_launch, x, y));
    ZC_HOV_BIT(pt_in_rc(&s_rc_btn_patch, x, y));
    bool in_cbox = pt_in_rc(&s_rc_comp_box, x, y);
    ZC_HOV_BIT(in_cbox);
    if (in_cbox) {
        for (int c = 0; c < ZC_COMP_CAT_COUNT; ++c) {
            ZC_HOV_BIT(pt_in_rc(&s_rc_comp_cat_all[c], x, y));
            ZC_HOV_BIT(pt_in_rc(&s_rc_comp_cat_none[c], x, y));
        }
        for (int i = 0; i < ZC_COMP_COUNT; ++i) {
            ZC_HOV_BIT(pt_in_rc(&s_rc_comp_items[i], x, y));
        }
    }
    if (g_ui_state.open_dropdown == ZC_DROPDOWN_RES) {
        for (int i = 0; i < 3; ++i) ZC_HOV_BIT(pt_in_rc(&s_rc_menu_res_items[i], x, y));
    }
    if (g_ui_state.open_dropdown == ZC_DROPDOWN_SPHERES) {
        for (int i = 0; i < 2; ++i) ZC_HOV_BIT(pt_in_rc(&s_rc_menu_sph_items[i], x, y));
    }
    #undef ZC_HOV_BIT
    return sig;
}

void zc_ui_set_mouse(int x, int y, bool is_down) {
    static uint64_t s_prev_hover_sig = 0;
    static bool s_prev_mouse_down = false;
    bool need_redraw = false;

    g_ui_state.mouse_x = x;
    g_ui_state.mouse_y = y;
    g_ui_state.mouse_down = is_down;
    Clay_SetPointerState((Clay_Vector2){ (float)x, (float)y }, is_down);

    if (is_down != s_prev_mouse_down) {
        s_prev_mouse_down = is_down;
        need_redraw = true;
    }

    if (!is_down) {
        if (s_is_dragging_comp_scroll) {
            s_is_dragging_comp_scroll = false;
            ReleaseCapture();
            need_redraw = true;
        }
        if (g_ui_state.is_dragging_scroll || g_ui_state.is_dragging_hscroll) {
            g_ui_state.is_dragging_scroll = false;
            g_ui_state.is_dragging_hscroll = false;
            ReleaseCapture();
            need_redraw = true;
        }
    }

    if (g_ui_state.is_dragging_scroll) {
        int track_h = s_rc_scroll_track.bottom - s_rc_scroll_track.top;
        int thumb_h = s_rc_scroll_thumb.bottom - s_rc_scroll_thumb.top;
        int travel_h = track_h - thumb_h;
        if (travel_h < 1) travel_h = track_h;
        if (travel_h > 10) {
            int dy = y - g_ui_state.drag_start_y;
            float scroll_ratio = (float)dy / (float)travel_h;
            int vis = g_ui_state.log_vis_lines > 0 ? g_ui_state.log_vis_lines : 14;
            int max_scroll = g_ui_state.log_count - vis;
            if (max_scroll < 0) max_scroll = 0;
            int new_scroll = g_ui_state.drag_start_scroll + (int)(scroll_ratio * max_scroll);
            if (new_scroll < 0) new_scroll = 0;
            if (new_scroll > max_scroll) new_scroll = max_scroll;
            if (new_scroll != g_ui_state.log_scroll) {
                g_ui_state.log_scroll = new_scroll;
                need_redraw = true;
            }
        }
    }

    if (g_ui_state.is_dragging_hscroll) {
        int track_w = s_rc_hscroll_track.right - s_rc_hscroll_track.left;
        int thumb_w = s_rc_hscroll_thumb.right - s_rc_hscroll_thumb.left;
        int travel_w = track_w - thumb_w;
        if (travel_w < 1) travel_w = track_w;
        if (travel_w > 10 && g_ui_state.log_max_scroll_x > 0) {
            int dx = x - g_ui_state.drag_start_x;
            float scroll_ratio = (float)dx / (float)travel_w;
            int new_sx = g_ui_state.drag_start_scroll_x + (int)(scroll_ratio * g_ui_state.log_max_scroll_x);
            if (new_sx < 0) new_sx = 0;
            if (new_sx > g_ui_state.log_max_scroll_x) new_sx = g_ui_state.log_max_scroll_x;
            if (new_sx != g_ui_state.log_scroll_x) {
                g_ui_state.log_scroll_x = new_sx;
                need_redraw = true;
            }
        }
    }

    if (s_is_dragging_comp_scroll) {
        int track_h = s_rc_comp_scroll_track.bottom - s_rc_comp_scroll_track.top;
        int thumb_h = s_rc_comp_scroll_thumb.bottom - s_rc_comp_scroll_thumb.top;
        int travel_h = track_h - thumb_h;
        if (travel_h < 10) travel_h = track_h;
        if (travel_h > 10) {
            int dy = y - s_drag_comp_start_y;
            float scroll_ratio = (float)dy / (float)travel_h;
            int max_comp_scroll = zc_comp_get_max_scroll();
            int new_scroll = s_drag_comp_start_scroll + (int)(scroll_ratio * max_comp_scroll);
            if (new_scroll < 0) new_scroll = 0;
            if (new_scroll > max_comp_scroll) new_scroll = max_comp_scroll;
            if (new_scroll != g_ui_state.comp_scroll_y) {
                g_ui_state.comp_scroll_y = new_scroll;
                need_redraw = true;
            }
        }
    }

    /* Hover detection for components list */
    int prev_hov = g_ui_state.comp_hovered_idx;
    int new_hov = -1;
    if (pt_in_rc(&s_rc_comp_box, x, y)) {
        for (int i = 0; i < ZC_COMP_COUNT; ++i) {
            if (pt_in_rc(&s_rc_comp_items[i], x, y)) {
                new_hov = i;
                break;
            }
        }
    }
    if (new_hov != prev_hov) {
        g_ui_state.comp_hovered_idx = new_hov;
        need_redraw = true;
    }

    uint64_t hover_sig = zc_compute_hover_signature(x, y);
    if (hover_sig != s_prev_hover_sig) {
        s_prev_hover_sig = hover_sig;
        need_redraw = true;
    }

    if (need_redraw && g_ui_state.hwnd) {
        InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    }
}

void zc_ui_handle_mouse_wheel(int delta, bool is_shift_down, bool is_ctrl_down) {
    DWORD now = GetTickCount();
    if (now - g_ui_state.last_wheel_time < 160) {
        g_ui_state.wheel_streak++;
    } else {
        g_ui_state.wheel_streak = 0;
    }
    g_ui_state.last_wheel_time = now;

    // 10x scrolling speed when Shift/Ctrl is held or when rapid continuous wheel ticks occur
    bool is_fast = is_shift_down || is_ctrl_down || (g_ui_state.wheel_streak > 2);
    int step = is_fast ? 200 : 20;

    // 0. Mouse wheel over Patch Components Box: scroll checklist
    if (pt_in_rc(&s_rc_comp_box, g_ui_state.mouse_x, g_ui_state.mouse_y)) {
        int max_comp_scroll = zc_comp_get_max_scroll();
        int step_y = (delta / WHEEL_DELTA) * 35;
        g_ui_state.comp_scroll_y -= step_y;
        if (g_ui_state.comp_scroll_y < 0) g_ui_state.comp_scroll_y = 0;
        if (g_ui_state.comp_scroll_y > max_comp_scroll) g_ui_state.comp_scroll_y = max_comp_scroll;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    // In Full-Game mode, resolution and ball spheres are strictly locked
    if (g_ui_state.full_game_mode) {
        if (pt_in_rc(&s_rc_input_w, g_ui_state.mouse_x, g_ui_state.mouse_y) ||
            pt_in_rc(&s_rc_input_h, g_ui_state.mouse_x, g_ui_state.mouse_y) ||
            pt_in_rc(&s_rc_combo_res, g_ui_state.mouse_x, g_ui_state.mouse_y) ||
            pt_in_rc(&s_rc_combo_spheres, g_ui_state.mouse_x, g_ui_state.mouse_y)) {
            return;
        }
    }

    // 1. Mouse wheel over Width Input: fast scroll with Shift/Ctrl (min 480, no upper ceiling)
    if (pt_in_rc(&s_rc_input_w, g_ui_state.mouse_x, g_ui_state.mouse_y)) {
        int w_step = is_fast ? 100 : 10;
        if (delta > 0) g_ui_state.custom_w += w_step;
        else g_ui_state.custom_w -= w_step;
        if (g_ui_state.custom_w < 480) g_ui_state.custom_w = 480;
        zc_sync_res_preset_auto();
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    // 2. Mouse wheel over Height Input: fast scroll with Shift/Ctrl (min 320, no upper ceiling)
    if (pt_in_rc(&s_rc_input_h, g_ui_state.mouse_x, g_ui_state.mouse_y)) {
        int h_step = is_fast ? 100 : 10;
        if (delta > 0) g_ui_state.custom_h += h_step;
        else g_ui_state.custom_h -= h_step;
        if (g_ui_state.custom_h < 320) g_ui_state.custom_h = 320;
        zc_sync_res_preset_auto();
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    // 3. Mouse wheel over Resolution Combobox: cycle presets
    if (pt_in_rc(&s_rc_combo_res, g_ui_state.mouse_x, g_ui_state.mouse_y)) {
        if (delta > 0) {
            if (g_ui_state.res_preset > 0) g_ui_state.res_preset--;
        } else {
            if (g_ui_state.res_preset < 2) g_ui_state.res_preset++;
        }
        if (g_ui_state.res_preset == ZC_RES_PRESET_640x480) {
            g_ui_state.custom_w = 640; g_ui_state.custom_h = 480;
        } else if (g_ui_state.res_preset == ZC_RES_PRESET_1200x675) {
            g_ui_state.custom_w = 1200; g_ui_state.custom_h = 675;
        }
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    // 4. Mouse wheel over Spheres Combobox: toggle spheres option
    if (pt_in_rc(&s_rc_combo_spheres, g_ui_state.mouse_x, g_ui_state.mouse_y)) {
        g_ui_state.official_spheres = !g_ui_state.official_spheres;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    // 5. Otherwise: Scroll live diagnostics console (Shift+Wheel scrolls horizontally)
    if (is_shift_down && pt_in_rc(&s_rc_log_card, g_ui_state.mouse_x, g_ui_state.mouse_y)) {
        int step_x = (delta / WHEEL_DELTA) * (is_ctrl_down ? 120 : 48);
        g_ui_state.log_scroll_x -= step_x;
        if (g_ui_state.log_scroll_x < 0) g_ui_state.log_scroll_x = 0;
        if (g_ui_state.log_scroll_x > g_ui_state.log_max_scroll_x) g_ui_state.log_scroll_x = g_ui_state.log_max_scroll_x;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    int lines = delta / WHEEL_DELTA * (is_fast ? 8 : 3);
    g_ui_state.log_scroll -= lines;
    int vis = g_ui_state.log_vis_lines > 0 ? g_ui_state.log_vis_lines : 14;
    int max_scroll = g_ui_state.log_count - vis;
    if (max_scroll < 0) max_scroll = 0;
    if (g_ui_state.log_scroll < 0) g_ui_state.log_scroll = 0;
    if (g_ui_state.log_scroll > max_scroll) g_ui_state.log_scroll = max_scroll;
    if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
}

void zc_ui_handle_mouse_hwheel(int delta) {
    if (g_ui_state.log_max_scroll_x <= 0) return;
    int step_x = (delta / WHEEL_DELTA) * 48;
    g_ui_state.log_scroll_x += step_x;
    if (g_ui_state.log_scroll_x < 0) g_ui_state.log_scroll_x = 0;
    if (g_ui_state.log_scroll_x > g_ui_state.log_max_scroll_x) g_ui_state.log_scroll_x = g_ui_state.log_max_scroll_x;
    if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
}

void zc_ui_handle_char(char ch) {
    if (!g_ui_state.editing_custom_w && !g_ui_state.editing_custom_h) return;

    if (ch >= '0' && ch <= '9') {
        if (g_ui_state.edit_cursor_pos == 0) {
            // Initial selection: replace with new digit
            g_ui_state.edit_buf[0] = ch;
            g_ui_state.edit_buf[1] = '\0';
            g_ui_state.edit_cursor_pos = 1;
        } else {
            int len = (int)strlen(g_ui_state.edit_buf);
            if (len < 6) {
                g_ui_state.edit_buf[len] = ch;
                g_ui_state.edit_buf[len + 1] = '\0';
                g_ui_state.edit_cursor_pos = len + 1;
            }
        }
        int val = atoi(g_ui_state.edit_buf);
        if (g_ui_state.editing_custom_w) {
            if (val >= 480) {
                g_ui_state.custom_w = val;
                zc_sync_res_preset_auto();
            } else {
                g_ui_state.res_preset = ZC_RES_PRESET_CUSTOM;
            }
        } else if (g_ui_state.editing_custom_h) {
            if (val >= 320) {
                g_ui_state.custom_h = val;
                zc_sync_res_preset_auto();
            } else {
                g_ui_state.res_preset = ZC_RES_PRESET_CUSTOM;
            }
        }
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    } else if (ch == '\b') {
        if (g_ui_state.edit_cursor_pos == 0) {
            g_ui_state.edit_buf[0] = '\0';
            g_ui_state.edit_cursor_pos = 1;
        } else {
            int len = (int)strlen(g_ui_state.edit_buf);
            if (len > 0) {
                g_ui_state.edit_buf[len - 1] = '\0';
                g_ui_state.edit_cursor_pos = len - 1;
            }
        }
        int val = atoi(g_ui_state.edit_buf);
        if (g_ui_state.editing_custom_w) {
            if (val >= 480) {
                g_ui_state.custom_w = val;
                zc_sync_res_preset_auto();
            } else {
                g_ui_state.res_preset = ZC_RES_PRESET_CUSTOM;
            }
        } else if (g_ui_state.editing_custom_h) {
            if (val >= 320) {
                g_ui_state.custom_h = val;
                zc_sync_res_preset_auto();
            } else {
                g_ui_state.res_preset = ZC_RES_PRESET_CUSTOM;
            }
        }
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    } else if (ch == '\r' || ch == '\n') {
        zc_commit_custom_res_edit();
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    }
}

void zc_ui_handle_keydown(int vk) {
    if (vk == VK_ESCAPE) {
        g_ui_state.editing_custom_w = false;
        g_ui_state.editing_custom_h = false;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    } else if (vk == VK_TAB) {
        if (g_ui_state.editing_custom_w) {
            zc_commit_custom_res_edit();
            g_ui_state.editing_custom_h = true;
            snprintf(g_ui_state.edit_buf, sizeof(g_ui_state.edit_buf), "%d", g_ui_state.custom_h);
            g_ui_state.edit_cursor_pos = (int)strlen(g_ui_state.edit_buf);
        } else if (g_ui_state.editing_custom_h) {
            zc_commit_custom_res_edit();
            g_ui_state.editing_custom_w = true;
            snprintf(g_ui_state.edit_buf, sizeof(g_ui_state.edit_buf), "%d", g_ui_state.custom_w);
            g_ui_state.edit_cursor_pos = (int)strlen(g_ui_state.edit_buf);
        }
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    } else if (!g_ui_state.editing_custom_w && !g_ui_state.editing_custom_h) {
        if (vk == VK_LEFT && g_ui_state.log_scroll_x > 0) {
            g_ui_state.log_scroll_x -= 48;
            if (g_ui_state.log_scroll_x < 0) g_ui_state.log_scroll_x = 0;
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        } else if (vk == VK_RIGHT && g_ui_state.log_scroll_x < g_ui_state.log_max_scroll_x) {
            g_ui_state.log_scroll_x += 48;
            if (g_ui_state.log_scroll_x > g_ui_state.log_max_scroll_x) g_ui_state.log_scroll_x = g_ui_state.log_max_scroll_x;
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        } else if (vk == VK_HOME && g_ui_state.log_scroll_x != 0) {
            g_ui_state.log_scroll_x = 0;
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        } else if (vk == VK_END && g_ui_state.log_scroll_x != g_ui_state.log_max_scroll_x) {
            g_ui_state.log_scroll_x = g_ui_state.log_max_scroll_x;
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        }
    }
}

void zc_ui_log(const char *msg) {
    if (!msg || !*msg) return;

    if (g_ui_state.log_count < 128) {
        strncpy(g_ui_state.log_lines[g_ui_state.log_count], msg, 255);
        g_ui_state.log_lines[g_ui_state.log_count][255] = '\0';
        g_ui_state.log_count++;
    } else {
        for (int i = 0; i < 127; ++i) {
            memcpy(g_ui_state.log_lines[i], g_ui_state.log_lines[i + 1], 256);
        }
        strncpy(g_ui_state.log_lines[127], msg, 255);
        g_ui_state.log_lines[127][255] = '\0';
    }

    // Auto scroll to bottom when enabled in Preferences
    if (g_zc_pref_auto_scroll_console) {
        int vis = g_ui_state.log_vis_lines > 0 ? g_ui_state.log_vis_lines : 14;
        int max_scroll = g_ui_state.log_count - vis;
        if (max_scroll < 0) max_scroll = 0;
        g_ui_state.log_scroll = max_scroll;
    }

    strncpy(g_ui_state.status_text, msg, sizeof(g_ui_state.status_text) - 1);

    if (g_ui_state.hwnd) {
        InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    }
}

/* Thread hook to ensure IFileOpenDialog window and explorer controls match current dark/light theme */
static HHOOK s_hCbtDialogHook = NULL;
static LRESULT CALLBACK CbtDialogHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HCBT_CREATEWND || nCode == HCBT_ACTIVATE) {
        HWND hwnd = (HWND)wParam;
        if (hwnd && IsWindow(hwnd)) {
            update_window_theme_attributes(hwnd, g_ui_state.theme == ZC_THEME_DARK);
        }
    }
    return CallNextHookEx(s_hCbtDialogHook, nCode, wParam, lParam);
}

void zc_ui_set_zuma_dir(const char *new_dir) {
    if (!new_dir || !*new_dir) return;
    if (_stricmp(g_ui_state.zuma_dir, new_dir) != 0) {
        strncpy(g_ui_state.zuma_dir, new_dir, sizeof(g_ui_state.zuma_dir) - 1);
        g_ui_state.zuma_dir[sizeof(g_ui_state.zuma_dir) - 1] = '\0';
    }
    refresh_zuma_status();
    save_zc_config(g_ui_state.is_lite);
    zc_ui_log_folder_inspection("BROWSE");
    if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
        InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    }
}

#ifndef OFN_DONTADDTORECENT
#define OFN_DONTADDTORECENT 0x02000000
#endif
#ifndef CDM_GETFILEPATH
#define CDM_GETFILEPATH (CDM_FIRST + 0x0001)
#endif
#ifndef CDM_GETFOLDERPATH
#define CDM_GETFOLDERPATH (CDM_FIRST + 0x0002)
#endif
#ifndef CDM_SETCONTROLTEXT
#define CDM_SETCONTROLTEXT (CDM_FIRST + 0x0004)
#endif
#ifndef stc3
#define stc3 0x0442
#endif
#ifndef edt1
#define edt1 0x0480
#endif
#ifndef cmb13
#define cmb13 0x047C
#endif
#ifndef LVM_GETSELECTEDCOUNT
#define LVM_GETSELECTEDCOUNT (0x1000 + 50)
#endif
#ifndef BIF_NEWDIALOGSTYLE
#define BIF_NEWDIALOGSTYLE 0x0040
#endif
#ifndef BIF_EDITBOX
#define BIF_EDITBOX 0x0010
#endif

static const char *const ZC_XP_FOLDER_PROP = "ZC_XpFolderPickCtx";

typedef struct {
    const char *ok_label;
    char initial_dir[MAX_PATH];
    char last_dir[MAX_PATH];
    char out_path[MAX_PATH];
    WNDPROC orig_proc;
    HWND owner;
    bool accepted;
    bool updating_text;
} zc_xp_folder_ctx_t;

static bool zc_xp_is_existing_dir(const char *path) {
    if (!path || !*path) return false;
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

static bool zc_xp_is_abs_path(const char *p) {
    if (!p || !*p) return false;
    if (isalpha((unsigned char)p[0]) && p[1] == ':' &&
        (p[2] == '\\' || p[2] == '/' || p[2] == '\0')) {
        return true;
    }
    return (p[0] == '\\' && p[1] == '\\');
}

static void zc_xp_strip_trailing_slash(char *path) {
    if (!path) return;
    size_t len = strlen(path);
    while (len > 0 && (path[len - 1] == '\\' || path[len - 1] == '/')) {
        /* Preserve drive root like "C:\" */
        if (len == 3 && isalpha((unsigned char)path[0]) && path[1] == ':') break;
        /* Preserve UNC prefix "\\" */
        if (len <= 2 && path[0] == '\\' && path[1] == '\\') break;
        path[--len] = '\0';
    }
}

static void zc_xp_trim_quotes_spaces(const char *src, char *dst, size_t dst_sz) {
    if (!dst || dst_sz == 0) return;
    dst[0] = '\0';
    if (!src) return;
    while (*src && (isspace((unsigned char)*src) || *src == '"')) src++;
    size_t len = strlen(src);
    while (len > 0 && (isspace((unsigned char)src[len - 1]) || src[len - 1] == '"')) len--;
    if (len >= dst_sz) len = dst_sz - 1;
    if (len > 0) memcpy(dst, src, len);
    dst[len] = '\0';
}

static void zc_xp_get_dir_display_name(const char *dir, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    if (!dir || !*dir) return;
    char tmp[MAX_PATH];
    strncpy(tmp, dir, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    zc_xp_strip_trailing_slash(tmp);
    size_t len = strlen(tmp);
    if (len <= 3 && isalpha((unsigned char)tmp[0]) && tmp[1] == ':') {
        strncpy(out, tmp, out_sz - 1);
        out[out_sz - 1] = '\0';
        return;
    }
    const char *slash1 = strrchr(tmp, '\\');
    const char *slash2 = strrchr(tmp, '/');
    const char *sep = (slash1 && (!slash2 || slash1 > slash2)) ? slash1 : slash2;
    const char *name = (sep && sep[1] != '\0') ? (sep + 1) : tmp;
    strncpy(out, name, out_sz - 1);
    out[out_sz - 1] = '\0';
}

static HWND zc_xp_find_filename_edit(HWND hDlg) {
    HWND hCmb = GetDlgItem(hDlg, cmb13);
    if (hCmb) {
        HWND hEdit = FindWindowExA(hCmb, NULL, "Edit", NULL);
        if (hEdit) return hEdit;
        HWND hInnerCmb = FindWindowExA(hCmb, NULL, "ComboBox", NULL);
        if (hInnerCmb) {
            hEdit = FindWindowExA(hInnerCmb, NULL, "Edit", NULL);
            if (hEdit) return hEdit;
        }
    }
    return GetDlgItem(hDlg, edt1);
}

static int zc_xp_get_shell_selected_count(HWND hDlg) {
    HWND hView = FindWindowExA(hDlg, NULL, "SHELLDLL_DefView", NULL);
    if (!hView) return 0;
    HWND hList = FindWindowExA(hView, NULL, "SysListView32", NULL);
    if (!hList) return 0;
    return (int)SendMessageA(hList, LVM_GETSELECTEDCOUNT, 0, 0);
}

static void zc_xp_set_folder_box_text(HWND hDlg, zc_xp_folder_ctx_t *ctx, const char *text) {
    if (!hDlg || !ctx) return;
    ctx->updating_text = true;
    SendMessageA(hDlg, CDM_SETCONTROLTEXT, edt1, (LPARAM)(text ? text : ""));
    HWND hEdit = zc_xp_find_filename_edit(hDlg);
    if (hEdit) {
        SendMessageA(hEdit, EM_SETMODIFY, FALSE, 0);
    }
    ctx->updating_text = false;
}

static void zc_xp_read_folder_box_text(HWND hDlg, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    HWND hEdit = zc_xp_find_filename_edit(hDlg);
    if (hEdit) {
        GetWindowTextA(hEdit, out, (int)out_sz);
        return;
    }
    if (!GetDlgItemTextA(hDlg, cmb13, out, (int)out_sz)) {
        GetDlgItemTextA(hDlg, edt1, out, (int)out_sz);
    }
}

static void zc_xp_center_dialog(HWND hDlg, HWND hOwner) {
    RECT rcDlg, rcRef, rcWork;
    if (!GetWindowRect(hDlg, &rcDlg)) return;
    int dlg_w = rcDlg.right - rcDlg.left;
    int dlg_h = rcDlg.bottom - rcDlg.top;

    if (!SystemParametersInfoA(SPI_GETWORKAREA, 0, &rcWork, 0)) {
        rcWork.left = 0;
        rcWork.top = 0;
        rcWork.right = GetSystemMetrics(SM_CXSCREEN);
        rcWork.bottom = GetSystemMetrics(SM_CYSCREEN);
    }

    if (hOwner && IsWindow(hOwner) && !IsIconic(hOwner) && GetWindowRect(hOwner, &rcRef)) {
        /* Center relative to owner window */
    } else {
        rcRef = rcWork;
    }

    int x = rcRef.left + ((rcRef.right - rcRef.left) - dlg_w) / 2;
    int y = rcRef.top + ((rcRef.bottom - rcRef.top) - dlg_h) / 2;
    if (x + dlg_w > rcWork.right) x = rcWork.right - dlg_w;
    if (y + dlg_h > rcWork.bottom) y = rcWork.bottom - dlg_h;
    if (x < rcWork.left) x = rcWork.left;
    if (y < rcWork.top) y = rcWork.top;

    SetWindowPos(hDlg, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void zc_xp_copy_str(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_sz) len = dst_sz - 1;
    if (len > 0) memcpy(dst, src, len);
    dst[len] = '\0';
}

static void zc_xp_resolve_folder_candidate(
    const char *cur_dir,
    const char *sel_path,
    int sel_cnt,
    const char *edit_raw,
    char *out_candidate,
    size_t out_sz
) {
    if (!out_candidate || out_sz == 0) return;
    out_candidate[0] = '\0';

    char edit_clean[MAX_PATH];
    zc_xp_trim_quotes_spaces(edit_raw, edit_clean, sizeof(edit_clean));

    /* Priority 1: explicit absolute directory typed into Folder box */
    if (zc_xp_is_abs_path(edit_clean) && zc_xp_is_existing_dir(edit_clean)) {
        zc_xp_copy_str(out_candidate, out_sz, edit_clean);
        zc_xp_strip_trailing_slash(out_candidate);
        return;
    }

    /* Priority 2: single/active selected subfolder inside Explorer view */
    if (sel_cnt > 0 && sel_path && sel_path[0] != '\0' &&
        (!cur_dir || _stricmp(sel_path, cur_dir) != 0) &&
        zc_xp_is_existing_dir(sel_path)) {
        zc_xp_copy_str(out_candidate, out_sz, sel_path);
        zc_xp_strip_trailing_slash(out_candidate);
        return;
    }

    /* Priority 3: directory currently opened in Explorer view */
    if (cur_dir && cur_dir[0] != '\0' && zc_xp_is_existing_dir(cur_dir)) {
        zc_xp_copy_str(out_candidate, out_sz, cur_dir);
        zc_xp_strip_trailing_slash(out_candidate);
        return;
    }

    /* Priority 4: relative subfolder typed into Folder box */
    if (cur_dir && cur_dir[0] != '\0' && edit_clean[0] != '\0') {
        char combined[MAX_PATH * 2];
        size_t clen = strlen(cur_dir);
        if (clen > 0 && (cur_dir[clen - 1] == '\\' || cur_dir[clen - 1] == '/')) {
            snprintf(combined, sizeof(combined), "%s%s", cur_dir, edit_clean);
        } else {
            snprintf(combined, sizeof(combined), "%s\\%s", cur_dir, edit_clean);
        }
        if (strlen(combined) < out_sz && zc_xp_is_existing_dir(combined)) {
            zc_xp_copy_str(out_candidate, out_sz, combined);
            zc_xp_strip_trailing_slash(out_candidate);
        }
    }
}

static LRESULT CALLBACK zc_xp_folder_dlg_proc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    zc_xp_folder_ctx_t *ctx = (zc_xp_folder_ctx_t *)GetPropA(hDlg, ZC_XP_FOLDER_PROP);
    WNDPROC orig = ctx ? ctx->orig_proc : NULL;

    if (msg == WM_COMMAND && LOWORD(wParam) == IDOK && HIWORD(wParam) == BN_CLICKED && ctx) {
        HWND hFocus = GetFocus();
        HWND hEdit = zc_xp_find_filename_edit(hDlg);
        HWND hCmb = GetDlgItem(hDlg, cmb13);
        bool focus_in_edit = (hFocus && (hFocus == hEdit || hFocus == hCmb || (hCmb && IsChild(hCmb, hFocus))));
        bool edit_modified = (hEdit && SendMessageA(hEdit, EM_GETMODIFY, 0, 0) != 0);

        /* If the user typed inside Folder: and pressed Enter, let comdlg32 navigate there */
        if (focus_in_edit && edit_modified) {
            return orig ? CallWindowProcA(orig, hDlg, msg, wParam, lParam) : 0;
        }

        char cur_dir[MAX_PATH] = {0};
        char sel_path[MAX_PATH] = {0};
        char edit_raw[MAX_PATH] = {0};
        char candidate[MAX_PATH] = {0};

        if (SendMessageA(hDlg, CDM_GETFOLDERPATH, (WPARAM)sizeof(cur_dir), (LPARAM)cur_dir) <= 0) {
            cur_dir[0] = '\0';
        }
        if (SendMessageA(hDlg, CDM_GETFILEPATH, (WPARAM)sizeof(sel_path), (LPARAM)sel_path) <= 0) {
            sel_path[0] = '\0';
        }
        int sel_cnt = zc_xp_get_shell_selected_count(hDlg);

        HWND hView = FindWindowExA(hDlg, NULL, "SHELLDLL_DefView", NULL);
        bool focus_in_view = (hFocus && hView && (hFocus == hView || IsChild(hView, hFocus)));
        if (focus_in_view && sel_cnt > 0 && sel_path[0] != '\0' && zc_xp_is_existing_dir(sel_path)) {
            return orig ? CallWindowProcA(orig, hDlg, msg, wParam, lParam) : 0;
        }

        zc_xp_read_folder_box_text(hDlg, edit_raw, sizeof(edit_raw));

        zc_xp_resolve_folder_candidate(cur_dir, sel_path, sel_cnt, edit_raw, candidate, sizeof(candidate));
        if (candidate[0] != '\0') {
            strncpy(ctx->out_path, candidate, sizeof(ctx->out_path) - 1);
            ctx->out_path[sizeof(ctx->out_path) - 1] = '\0';
            ctx->accepted = true;
            PostMessageA(hDlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), (LPARAM)GetDlgItem(hDlg, IDCANCEL));
            return 0;
        }

        MessageBeep(MB_ICONEXCLAMATION);
    } else if (msg == WM_NCDESTROY) {
        if (orig) {
            SetWindowLongPtrA(hDlg, GWLP_WNDPROC, (LONG_PTR)orig);
        }
        RemovePropA(hDlg, ZC_XP_FOLDER_PROP);
    }

    return orig ? CallWindowProcA(orig, hDlg, msg, wParam, lParam)
                : DefWindowProcA(hDlg, msg, wParam, lParam);
}

static UINT_PTR CALLBACK zc_xp_folder_ofn_hook(HWND hdlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    (void)wParam;
    if (msg == WM_INITDIALOG && lParam) {
        OPENFILENAMEA *ofn = (OPENFILENAMEA *)lParam;
        SetPropA(hdlg, ZC_XP_FOLDER_PROP, (HANDLE)ofn->lCustData);
        return 1;
    }

    zc_xp_folder_ctx_t *ctx = (zc_xp_folder_ctx_t *)GetPropA(hdlg, ZC_XP_FOLDER_PROP);
    if (msg == WM_NOTIFY && lParam && ctx) {
        OFNOTIFYA *pnm = (OFNOTIFYA *)lParam;
        HWND hDlg = GetParent(hdlg);
        if (pnm->hdr.code == CDN_INITDONE) {
            SetPropA(hDlg, ZC_XP_FOLDER_PROP, (HANDLE)ctx);
            if (!ctx->orig_proc) {
                ctx->orig_proc = (WNDPROC)SetWindowLongPtrA(hDlg, GWLP_WNDPROC, (LONG_PTR)zc_xp_folder_dlg_proc);
            }
            SendMessageA(hDlg, CDM_SETCONTROLTEXT, IDOK, (LPARAM)(ctx->ok_label ? ctx->ok_label : "Select Folder"));
            SendMessageA(hDlg, CDM_SETCONTROLTEXT, stc3, (LPARAM)"Folder:");
            zc_xp_center_dialog(hDlg, ctx->owner);

            char cur_dir[MAX_PATH] = {0};
            if (SendMessageA(hDlg, CDM_GETFOLDERPATH, (WPARAM)sizeof(cur_dir), (LPARAM)cur_dir) > 0 && cur_dir[0] != '\0') {
                strncpy(ctx->last_dir, cur_dir, sizeof(ctx->last_dir) - 1);
                ctx->last_dir[sizeof(ctx->last_dir) - 1] = '\0';
            } else if (ctx->initial_dir[0] != '\0') {
                strncpy(ctx->last_dir, ctx->initial_dir, sizeof(ctx->last_dir) - 1);
                ctx->last_dir[sizeof(ctx->last_dir) - 1] = '\0';
            }

            char disp[MAX_PATH] = {0};
            zc_xp_get_dir_display_name(ctx->last_dir, disp, sizeof(disp));
            zc_xp_set_folder_box_text(hDlg, ctx, disp);
        } else if (pnm->hdr.code == CDN_FOLDERCHANGE) {
            char cur_dir[MAX_PATH] = {0};
            ctx->last_dir[0] = '\0';
            if (SendMessageA(hDlg, CDM_GETFOLDERPATH, (WPARAM)sizeof(cur_dir), (LPARAM)cur_dir) > 0 && cur_dir[0] != '\0') {
                strncpy(ctx->last_dir, cur_dir, sizeof(ctx->last_dir) - 1);
                ctx->last_dir[sizeof(ctx->last_dir) - 1] = '\0';
            }
            char disp[MAX_PATH] = {0};
            zc_xp_get_dir_display_name(ctx->last_dir, disp, sizeof(disp));
            zc_xp_set_folder_box_text(hDlg, ctx, disp);
        } else if (pnm->hdr.code == CDN_SELCHANGE) {
            if (!ctx->updating_text) {
                char cur_dir[MAX_PATH] = {0};
                char sel_path[MAX_PATH] = {0};
                if (SendMessageA(hDlg, CDM_GETFOLDERPATH, (WPARAM)sizeof(cur_dir), (LPARAM)cur_dir) <= 0) {
                    cur_dir[0] = '\0';
                }
                if (SendMessageA(hDlg, CDM_GETFILEPATH, (WPARAM)sizeof(sel_path), (LPARAM)sel_path) <= 0) {
                    sel_path[0] = '\0';
                }
                int sel_cnt = zc_xp_get_shell_selected_count(hDlg);
                char disp[MAX_PATH] = {0};
                if (sel_cnt > 0 && zc_xp_is_existing_dir(sel_path)) {
                    zc_xp_get_dir_display_name(sel_path, disp, sizeof(disp));
                    zc_xp_set_folder_box_text(hDlg, ctx, disp);
                } else if (cur_dir[0] != '\0') {
                    zc_xp_get_dir_display_name(cur_dir, disp, sizeof(disp));
                    zc_xp_set_folder_box_text(hDlg, ctx, disp);
                }
            }
        } else if (pnm->hdr.code == CDN_FILEOK) {
            /* Prevent double-clicking an ordinary file from accepting as folder */
            SetWindowLongPtrA(hdlg, DWLP_MSGRESULT, 1);
            return 1;
        }
    } else if (msg == WM_DESTROY) {
        RemovePropA(hdlg, ZC_XP_FOLDER_PROP);
    }
    return 0;
}

static bool zc_xp_pick_folder_explorer(
    HWND owner,
    const char *title,
    const char *ok_label,
    const char *initial_dir,
    char *out_path,
    size_t out_sz,
    bool *out_cancelled
) {
    if (out_cancelled) *out_cancelled = false;
    if (!out_path || out_sz == 0) return false;

    zc_xp_folder_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.ok_label = ok_label ? ok_label : "Select Folder";
    ctx.owner = owner;
    if (initial_dir && zc_xp_is_existing_dir(initial_dir)) {
        strncpy(ctx.initial_dir, initial_dir, sizeof(ctx.initial_dir) - 1);
        ctx.initial_dir[sizeof(ctx.initial_dir) - 1] = '\0';
        zc_xp_strip_trailing_slash(ctx.initial_dir);
    }

    char file_buf[MAX_PATH];
    memset(file_buf, 0, sizeof(file_buf));

    OPENFILENAMEA ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(OPENFILENAMEA);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = "All Files (*.*)\0*.*\0Folders Only\0*.__zc_folders_only__\0\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = (DWORD)sizeof(file_buf);
    ofn.lpstrInitialDir = (ctx.initial_dir[0] != '\0') ? ctx.initial_dir : NULL;
    ofn.lpstrTitle = title ? title : "Select Folder";
    ofn.Flags = OFN_EXPLORER | OFN_ENABLESIZING | OFN_ENABLEHOOK |
                OFN_HIDEREADONLY | OFN_NOVALIDATE | OFN_DONTADDTORECENT | OFN_NOCHANGEDIR;
    ofn.lCustData = (LPARAM)&ctx;
    ofn.lpfnHook = zc_xp_folder_ofn_hook;

    GetOpenFileNameA(&ofn);

    if (ctx.accepted && ctx.out_path[0] != '\0') {
        strncpy(out_path, ctx.out_path, out_sz - 1);
        out_path[out_sz - 1] = '\0';
        return true;
    }

    if (CommDlgExtendedError() == 0) {
        if (out_cancelled) *out_cancelled = true;
    }
    return false;
}

static int CALLBACK zc_sh_browse_callback(HWND hwnd, UINT uMsg, LPARAM lParam, LPARAM lpData) {
    (void)lParam;
    if (uMsg == BFFM_INITIALIZED && lpData) {
        const char *init_dir = (const char *)lpData;
        if (init_dir[0] != '\0') {
            SendMessageA(hwnd, BFFM_SETSELECTIONA, TRUE, (LPARAM)init_dir);
        }
    }
    return 0;
}

bool zc_ui_pick_folder(HWND owner, const char *initial_dir, char *out_path, size_t out_sz) {
    if (!out_path || out_sz == 0) return false;
    out_path[0] = '\0';
    HWND h_owner = (owner && IsWindow(owner)) ? owner : g_ui_state.hwnd;
    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);

    /* 1. Ensure window attributes & preferred app mode match current theme prior to dialog creation */
    update_window_theme_attributes(h_owner, is_dark);

    HRESULT hr_co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    static const GUID s_CLSID_FileOpenDialog = { 0xdc1c5a9c, 0xe88a, 0x4dde, { 0xa5, 0xa1, 0x60, 0xf8, 0x2a, 0x20, 0xae, 0xf7 } };
    static const GUID s_IID_IFileOpenDialog  = { 0xd57c7288, 0xd4ad, 0x4768, { 0xbe, 0x02, 0x9d, 0x96, 0x95, 0x32, 0xd9, 0x60 } };
    static const GUID s_IID_IShellItem       = { 0x43826d1e, 0xe718, 0x42ee, { 0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe } };

    enum {
        ZC_FOS_PICKFOLDERS    = 0x20,
        ZC_FOS_FORCEFILESYSTEM = 0x40,
        ZC_FOS_PATHMUSTEXIST  = 0x800
    };
    typedef struct ZC_IFileOpenDialog ZC_IFileOpenDialog;
    typedef struct ZC_IFileOpenDialogVtbl {
        HRESULT (STDMETHODCALLTYPE *QueryInterface)(ZC_IFileOpenDialog *This, REFIID riid, void **ppvObject);
        ULONG   (STDMETHODCALLTYPE *AddRef)(ZC_IFileOpenDialog *This);
        ULONG   (STDMETHODCALLTYPE *Release)(ZC_IFileOpenDialog *This);
        HRESULT (STDMETHODCALLTYPE *Show)(ZC_IFileOpenDialog *This, HWND hwndOwner);
        void   *SetFileTypes;
        void   *SetFileTypeIndex;
        void   *GetFileTypeIndex;
        void   *Advise;
        void   *Unadvise;
        HRESULT (STDMETHODCALLTYPE *SetOptions)(ZC_IFileOpenDialog *This, DWORD fos);
        HRESULT (STDMETHODCALLTYPE *GetOptions)(ZC_IFileOpenDialog *This, DWORD *pfos);
        void   *SetDefaultFolder;
        HRESULT (STDMETHODCALLTYPE *SetFolder)(ZC_IFileOpenDialog *This, IShellItem *psi);
        void   *GetFolder;
        void   *GetCurrentSelection;
        void   *SetFileName;
        void   *GetFileName;
        HRESULT (STDMETHODCALLTYPE *SetTitle)(ZC_IFileOpenDialog *This, LPCWSTR pszTitle);
        HRESULT (STDMETHODCALLTYPE *SetOkButtonLabel)(ZC_IFileOpenDialog *This, LPCWSTR pszText);
        void   *SetFileNameLabel;
        HRESULT (STDMETHODCALLTYPE *GetResult)(ZC_IFileOpenDialog *This, IShellItem **ppsi);
    } ZC_IFileOpenDialogVtbl;
    struct ZC_IFileOpenDialog {
        const ZC_IFileOpenDialogVtbl *lpVtbl;
    };

    ZC_IFileOpenDialog *pfd = NULL;
    HRESULT hr = CoCreateInstance(&s_CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &s_IID_IFileOpenDialog, (void **)&pfd);
    bool picked = false;

    const char *init_dir = (initial_dir && *initial_dir) ? initial_dir : g_ui_state.zuma_dir;

    if (SUCCEEDED(hr) && pfd) {
        DWORD dwFlags = 0;
        pfd->lpVtbl->GetOptions(pfd, &dwFlags);
        pfd->lpVtbl->SetOptions(pfd, dwFlags | ZC_FOS_PICKFOLDERS | ZC_FOS_FORCEFILESYSTEM | ZC_FOS_PATHMUSTEXIST);
        pfd->lpVtbl->SetTitle(pfd, L"Select Zuma Deluxe Installation Directory");
        pfd->lpVtbl->SetOkButtonLabel(pfd, L"Select Folder");

        /* Set initial directory if already set */
        if (init_dir && init_dir[0] != '\0') {
            typedef HRESULT (WINAPI *PFN_SHCreateItemFromParsingName)(PCWSTR, void*, const GUID*, void**);
            HMODULE hShell = GetModuleHandleA("shell32.dll");
            if (hShell) {
                PFN_SHCreateItemFromParsingName pfnSHCreate = (PFN_SHCreateItemFromParsingName)GetProcAddress(hShell, "SHCreateItemFromParsingName");
                if (pfnSHCreate) {
                    wchar_t winit[MAX_PATH];
                    MultiByteToWideChar(CP_ACP, 0, init_dir, -1, winit, MAX_PATH);
                    IShellItem *psi_folder = NULL;
                    if (SUCCEEDED(pfnSHCreate(winit, NULL, &s_IID_IShellItem, (void **)&psi_folder)) && psi_folder) {
                        pfd->lpVtbl->SetFolder(pfd, psi_folder);
                        psi_folder->lpVtbl->Release(psi_folder);
                    }
                }
            }
        }

        /* Hook to enforce dark/light theme on modern explorer dialog */
        s_hCbtDialogHook = SetWindowsHookExA(WH_CBT, CbtDialogHookProc, NULL, GetCurrentThreadId());

        hr = pfd->lpVtbl->Show(pfd, h_owner);

        if (s_hCbtDialogHook) {
            UnhookWindowsHookEx(s_hCbtDialogHook);
            s_hCbtDialogHook = NULL;
        }

        if (SUCCEEDED(hr)) {
            IShellItem *psi = NULL;
            hr = pfd->lpVtbl->GetResult(pfd, &psi);
            if (SUCCEEDED(hr) && psi) {
                PWSTR pszPath = NULL;
                hr = psi->lpVtbl->GetDisplayName(psi, SIGDN_FILESYSPATH, &pszPath);
                if (SUCCEEDED(hr) && pszPath) {
                    WideCharToMultiByte(CP_ACP, 0, pszPath, -1, out_path, (int)out_sz, NULL, NULL);
                    CoTaskMemFree(pszPath);
                    picked = true;
                }
                psi->lpVtbl->Release(psi);
            }
        }
        pfd->lpVtbl->Release(pfd);
    }

    if (!picked && hr != (HRESULT)0x800704C7 && hr != HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        /* Tier 2 (Windows XP fallback): Explorer File Manager folder picker via GetOpenFileNameA */
        bool xp_cancelled = false;
        picked = zc_xp_pick_folder_explorer(
            h_owner,
            "Select Zuma Deluxe Installation Directory",
            "Select Folder",
            init_dir,
            out_path,
            out_sz,
            &xp_cancelled
        );

        if (!picked && !xp_cancelled) {
            /* Tier 3 (Emergency fallback): SHBrowseForFolderA with OleInitialize + edit box */
            HRESULT hr_ole = OleInitialize(NULL);
            char browse_init[MAX_PATH] = {0};
            if (init_dir && zc_xp_is_existing_dir(init_dir)) {
                strncpy(browse_init, init_dir, sizeof(browse_init) - 1);
                browse_init[sizeof(browse_init) - 1] = '\0';
                zc_xp_strip_trailing_slash(browse_init);
            }
            BROWSEINFOA bi;
            memset(&bi, 0, sizeof(bi));
            bi.hwndOwner = h_owner;
            bi.lpszTitle = "Select Zuma Deluxe Installation Directory:";
            bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
            bi.lpfn = zc_sh_browse_callback;
            bi.lParam = (LPARAM)(browse_init[0] != '\0' ? browse_init : NULL);

            PIDLIST_ABSOLUTE pidl = SHBrowseForFolderA(&bi);
            if (pidl) {
                if (SHGetPathFromIDListA(pidl, out_path) && out_path[0] != '\0') {
                    picked = true;
                }
                CoTaskMemFree(pidl);
            }
            if (SUCCEEDED(hr_ole)) {
                OleUninitialize();
            }
        }
    }

    if (SUCCEEDED(hr_co)) {
        CoUninitialize();
    }
    return picked;
}

void zc_ui_browse_folder(void) {
    char picked_dir[MAX_PATH] = {0};
    if (zc_ui_pick_folder(g_ui_state.hwnd, g_ui_state.zuma_dir, picked_dir, sizeof(picked_dir))) {
        zc_ui_set_zuma_dir(picked_dir);
    }
}

/* Worker Threads & On-Demand UAC Elevation Helpers */
static void zc_strip_trailing_slashes(char *path) {
    if (!path) return;
    size_t len = strlen(path);
    while (len > 3 && (path[len - 1] == '\\' || path[len - 1] == '/')) {
        path[--len] = '\0';
    }
}

static void zc_tail_log_file(const char *log_path, DWORD *io_offset, char *carry, size_t carry_sz) {
    if (!log_path || !*log_path || !io_offset || !carry || carry_sz < 2) return;
    HANDLE hFile = CreateFileA(log_path, GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return;

    DWORD file_sz = GetFileSize(hFile, NULL);
    if (file_sz != INVALID_FILE_SIZE && file_sz > *io_offset) {
        SetFilePointer(hFile, (LONG)*io_offset, NULL, FILE_BEGIN);
        char buf[4096];
        DWORD nread = 0;
        bool logged_any = false;
        size_t clen = strlen(carry);

        while (ReadFile(hFile, buf, sizeof(buf), &nread, NULL) && nread > 0) {
            *io_offset += nread;
            for (DWORD i = 0; i < nread; ++i) {
                char c = buf[i];
                if (c == '\r') continue;
                if (c == '\n') {
                    carry[clen] = '\0';
                    if (clen > 0) {
                        zc_ui_log(carry);
                        logged_any = true;
                    }
                    clen = 0;
                    carry[0] = '\0';
                } else {
                    if (clen + 1 < carry_sz) {
                        carry[clen++] = c;
                    } else {
                        carry[clen] = '\0';
                        zc_ui_log(carry);
                        logged_any = true;
                        clen = 0;
                        carry[0] = c;
                        clen = 1;
                    }
                }
            }
        }
        carry[clen] = '\0';
        if (logged_any && g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
            InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        }
    }
    CloseHandle(hFile);
}

void zc_ui_restore_foreground(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || IsIconic(hwnd) || !IsWindowVisible(hwnd)) return;
    if (GetForegroundWindow() != hwnd) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    } else {
        SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    }
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
}

void zc_ui_handle_elevate_exec(HWND hwnd, zc_elevate_exec_req_t *req) {
    if (!req) return;
    req->ok = FALSE;
    req->last_err = ERROR_INVALID_PARAMETER;
    req->hProcess = NULL;

    HRESULT hr_co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    SHELLEXECUTEINFOA sei;
    memset(&sei, 0, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.hwnd = hwnd;
    sei.lpVerb = "runas";
    sei.lpFile = req->exe_path;
    sei.lpParameters = req->params;
    sei.lpDirectory = req->work_dir;
    sei.nShow = req->show_cmd;

    req->ok = ShellExecuteExA(&sei);
    req->last_err = req->ok ? ERROR_SUCCESS : GetLastError();
    req->hProcess = sei.hProcess;

    if (SUCCEEDED(hr_co)) CoUninitialize();

    if (hwnd && IsWindow(hwnd) && (req->show_cmd == SW_HIDE || !req->ok)) {
        zc_ui_restore_foreground(hwnd);
        SetTimer(hwnd, ZC_TIMER_RESTORE_FG, 150, NULL);
    }
}

static void zc_dispatch_elevate_exec(zc_elevate_exec_req_t *req) {
    if (!req) return;
    HWND hOwner = (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) ? g_ui_state.hwnd : NULL;
    if (hOwner) {
        if (GetCurrentThreadId() == GetWindowThreadProcessId(hOwner, NULL)) {
            zc_ui_handle_elevate_exec(hOwner, req);
        } else {
            SendMessageA(hOwner, WM_APP_ELEVATE_EXEC, 0, (LPARAM)req);
        }
    } else {
        zc_ui_handle_elevate_exec(NULL, req);
    }
}

static bool zc_run_elevated_worker(const char *action_name, const char *cli_args) {
    const char *act_title = "Patch";
    if (_stricmp(action_name, "restore") == 0) act_title = "Restore";
    else if (_stricmp(action_name, "stop game") == 0) act_title = "Stop Game";
    char log_line[512];

    if (_stricmp(action_name, "stop game") == 0) {
        zc_ui_log("[ADMIN] Stopping an Administrator game process requires Administrator privileges.");
    } else {
        zc_ui_log("[ADMIN] Target folder requires Administrator privileges (Access Denied).");
    }
    snprintf(log_line, sizeof(log_line),
             "[ADMIN] Requesting Windows Administrator permission (UAC) to %s...", action_name);
    zc_ui_log(log_line);
    if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
        InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        if (GetCurrentThreadId() == GetWindowThreadProcessId(g_ui_state.hwnd, NULL)) {
            UpdateWindow(g_ui_state.hwnd);
        } else {
            Sleep(80);
        }
    }

    char self_exe[MAX_PATH] = {0};
    DWORD self_len = GetModuleFileNameA(NULL, self_exe, sizeof(self_exe));
    if (self_len == 0 || self_len >= sizeof(self_exe)) {
        zc_ui_log("[ERROR] Failed to resolve current executable path for elevated helper.");
        return false;
    }

    char temp_dir[MAX_PATH] = {0};
    DWORD tlen = GetTempPathA(sizeof(temp_dir), temp_dir);
    if (tlen == 0 || tlen >= sizeof(temp_dir)) {
        strcpy(temp_dir, ".");
    }
    char temp_log_path[MAX_PATH] = {0};
    snprintf(temp_log_path, sizeof(temp_log_path), "%szc_elev_%lu_%lu.log",
             temp_dir, (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());

    HANDLE hInitLog = CreateFileA(temp_log_path, GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (hInitLog != INVALID_HANDLE_VALUE) {
        CloseHandle(hInitLog);
    }

    HWND hOwner = (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) ? g_ui_state.hwnd : NULL;
    char full_params[2048];
    snprintf(full_params, sizeof(full_params),
             "%s --log-file \"%s\" --parent-pid %lu --parent-hwnd 0x%llX",
             cli_args, temp_log_path,
             (unsigned long)GetCurrentProcessId(),
             (unsigned long long)(uintptr_t)hOwner);

    zc_elevate_exec_req_t req;
    memset(&req, 0, sizeof(req));
    req.exe_path = self_exe;
    req.params = full_params;
    req.work_dir = NULL;
    req.show_cmd = SW_HIDE;
    zc_dispatch_elevate_exec(&req);

    if (!req.ok) {
        DWORD uac_err = req.last_err;
        DeleteFileA(temp_log_path);
        if (uac_err == ERROR_CANCELLED) {
            snprintf(log_line, sizeof(log_line),
                     "[ERROR] Administrator privileges were not granted (UAC cancelled). %s failed.",
                     act_title);
        } else {
            snprintf(log_line, sizeof(log_line),
                     "[ERROR] Failed to obtain Administrator privileges (Win32 error %lu). %s failed.",
                     (unsigned long)uac_err, act_title);
        }
        zc_ui_log(log_line);
        zc_ui_log("[HINT] Accept the Administrator prompt when retrying, run ZuCompleluxe as Administrator manually, or move the game folder to a writable location.");
        return false;
    }

    if (!req.hProcess) {
        DeleteFileA(temp_log_path);
        snprintf(log_line, sizeof(log_line),
                 "[ERROR] Elevated worker process handle unavailable. %s failed.", act_title);
        zc_ui_log(log_line);
        return false;
    }

    snprintf(log_line, sizeof(log_line),
             "[ADMIN] Administrator permission granted. Running elevated %s...", action_name);
    zc_ui_log(log_line);
    if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
        InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    }

    DWORD log_offset = 0;
    char carry[512] = {0};
    while (WaitForSingleObject(req.hProcess, 80) == WAIT_TIMEOUT) {
        zc_tail_log_file(temp_log_path, &log_offset, carry, sizeof(carry));
        if (g_ui_state.patch_progress < 0.90f) {
            float next_p = g_ui_state.patch_progress + 0.01f;
            g_ui_state.patch_progress = (next_p > 0.90f) ? 0.90f : next_p;
            if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
                InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
            }
        }
    }

    zc_tail_log_file(temp_log_path, &log_offset, carry, sizeof(carry));
    if (carry[0]) {
        zc_ui_log(carry);
        carry[0] = '\0';
    }

    DWORD exit_code = 1;
    GetExitCodeProcess(req.hProcess, &exit_code);
    CloseHandle(req.hProcess);
    DeleteFileA(temp_log_path);
    return (exit_code == 0);
}

static DWORD WINAPI PatchWorkerThread(LPVOID lpParam) {
    bool kill_first = (lpParam != NULL);
    g_ui_state.is_patching = true;
    g_ui_state.patch_progress = 0.1f;

    int w = 640, h = 480;
    if (g_ui_state.res_preset == ZC_RES_PRESET_1200x675) {
        w = 1200; h = 675;
    } else if (g_ui_state.res_preset == ZC_RES_PRESET_CUSTOM) {
        w = g_ui_state.custom_w; h = g_ui_state.custom_h;
    }

    zc_patch_options_t opts;
    memset(&opts, 0, sizeof(opts));
    strncpy(opts.target_zuma_dir, g_ui_state.zuma_dir, sizeof(opts.target_zuma_dir) - 1);
    strncpy(opts.target_exe_name, g_ui_state.zuma_exe_name, sizeof(opts.target_exe_name) - 1);
    opts.width = w;
    opts.height = h;
    opts.is_lite = g_ui_state.is_lite;
    opts.official_spheres = g_ui_state.official_spheres;
    opts.full_game_mode = g_ui_state.full_game_mode;
    for (int i = 0; i < ZC_COMP_COUNT; ++i) {
        opts.comp_checked[i] = zc_ui_is_comp_omitted(i) ? false : g_ui_state.comp_checked[i];
    }
    opts.logger = zc_ui_log;

    bool ok = false;
    DWORD perm_err = 0;
    bool writable = zc_check_dir_writable(opts.target_zuma_dir, opts.target_exe_name, &perm_err);
    if ((kill_first && !zc_is_process_elevated()) ||
        (!writable && !zc_is_process_elevated() &&
         (perm_err == ERROR_ACCESS_DENIED || zc_is_protected_system_path(opts.target_zuma_dir)))) {
        char comp_mask_hex[64];
        int hex_digits = (ZC_COMP_COUNT + 3) / 4;
        for (int d = 0; d < hex_digits; ++d) {
            int nibble = 0;
            for (int b = 0; b < 4; ++b) {
                int idx = d * 4 + b;
                if (idx < ZC_COMP_COUNT && opts.comp_checked[idx]) {
                    nibble |= (1 << b);
                }
            }
            comp_mask_hex[d] = "0123456789ABCDEF"[nibble];
        }
        comp_mask_hex[hex_digits] = '\0';

        char clean_dir[MAX_PATH];
        strncpy(clean_dir, opts.target_zuma_dir, sizeof(clean_dir) - 1);
        clean_dir[sizeof(clean_dir) - 1] = '\0';
        zc_strip_trailing_slashes(clean_dir);

        const char *exe_arg = opts.target_exe_name[0] ? opts.target_exe_name : "Zuma.exe";
        char cli_args[1088];
        snprintf(cli_args, sizeof(cli_args),
                 "--cli --dir \"%s\" --exe \"%s\" --width %d --height %d %s %s --comp-mask %s%s",
                 clean_dir, exe_arg, opts.width, opts.height,
                 opts.full_game_mode ? "--full-game" : "--patch-only",
                 opts.official_spheres ? "--spheres=official" : "--spheres=legacy",
                 comp_mask_hex,
                 kill_first ? " --kill-first" : "");
        ok = zc_run_elevated_worker("patch", cli_args);
    } else {
        zc_patch_result_t res;
        ok = zc_pe_patch_game(&opts, &res);
    }

    g_ui_state.is_patching = false;
    g_ui_state.patch_success = ok;
    g_ui_state.patch_progress = ok ? 1.0f : 0.0f;

    refresh_zuma_status();
    zc_safeguard_beep(ok ? MB_OK : MB_ICONWARNING);
    if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    return ok ? 0 : 1;
}

static DWORD WINAPI RestoreWorkerThread(LPVOID lpParam) {
    bool kill_first = (lpParam != NULL);
    g_ui_state.is_patching = true;
    g_ui_state.patch_progress = 0.1f;

    bool ok = false;
    const char *exe_name = g_ui_state.zuma_exe_name[0] ? g_ui_state.zuma_exe_name : "Zuma.exe";
    DWORD perm_err = 0;
    bool writable = zc_check_dir_writable(g_ui_state.zuma_dir, exe_name, &perm_err);
    if ((kill_first && !zc_is_process_elevated()) ||
        (!writable && !zc_is_process_elevated() &&
         (perm_err == ERROR_ACCESS_DENIED || zc_is_protected_system_path(g_ui_state.zuma_dir)))) {
        char clean_dir[MAX_PATH];
        strncpy(clean_dir, g_ui_state.zuma_dir, sizeof(clean_dir) - 1);
        clean_dir[sizeof(clean_dir) - 1] = '\0';
        zc_strip_trailing_slashes(clean_dir);

        char cli_args[800];
        snprintf(cli_args, sizeof(cli_args), "--restore --dir \"%s\" --exe \"%s\"%s",
                 clean_dir, exe_name, kill_first ? " --kill-first" : "");
        ok = zc_run_elevated_worker("restore", cli_args);
    } else {
        ok = zc_restore_vanilla(g_ui_state.zuma_dir, zc_ui_log);
    }

    g_ui_state.is_patching = false;
    g_ui_state.patch_success = false;
    g_ui_state.patch_progress = 0.0f;
    refresh_zuma_status();
    zc_safeguard_beep(ok ? MB_OK : MB_ICONWARNING);
    if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    return ok ? 0 : 1;
}

void zc_ui_trigger_patch(void) {
    if (g_ui_state.is_patching) return;
    if (!g_ui_state.is_valid_dir) {
        zc_ui_log("[ERROR] Cannot patch: Invalid Zuma Deluxe directory.");
        return;
    }

    zc_ui_poll_game_status();
    bool need_elevated_kill = false;
    if (g_ui_state.is_game_running) {
        if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
            const char *exe_name = g_ui_state.zuma_exe_name[0] ? g_ui_state.zuma_exe_name : "Zuma.exe";
            char warn_body[512];
            snprintf(warn_body, sizeof(warn_body),
                     "%s (PID %lu) is currently running.\n\n"
                     "Patching while the game is active will fail due to locked files. "
                     "Do you want to terminate %s and continue patching anyway?",
                     exe_name, (unsigned long)g_ui_state.game_pid, exe_name);
            if (!zc_show_safeguard_action_dialog(
                    g_ui_state.hwnd,
                    ZC_SAFE_ACTIVE_GAME,
                    "Active Game Process",
                    "Zuma Deluxe Is Still Running",
                    warn_body, 540,
                    "Patch Anyway", "Go Back", 126, 96)) {
                zc_ui_log("[PATCH] Patch aborted: Zuma.exe is still active.");
                return;
            }
        }
        zc_ui_log("[PATCH] Terminating active Zuma.exe process before patching...");
        bool access_denied = false;
        if (!zc_terminate_running_zuma_processes(&access_denied)) {
            if (access_denied && !zc_is_process_elevated()) {
                zc_ui_log("[ADMIN] Active Zuma.exe is running as Administrator; will terminate via elevated worker.");
                need_elevated_kill = true;
            } else {
                zc_ui_log("[ERROR] Could not terminate Zuma.exe. Please close the game manually.");
                if (!zc_is_process_elevated()) {
                    zc_ui_log("[HINT] If Zuma.exe is running as Administrator, close it manually or run ZuCompleluxe as Administrator.");
                }
                return;
            }
        } else {
            zc_ui_log("[SUCCESS] Active Zuma.exe process terminated. Continuing patch...");
        }
    }

    if (!g_ui_state.full_game_mode) {
        bool has_unchecked_blue = false;
        bool has_orphan_dependent = false;
        char orphan_reason[512] = {0};

        for (int i = 0; i < ZC_COMP_COUNT; ++i) {
            if (zc_ui_is_comp_omitted(i)) continue;
            if (g_comp_metas[i].type == ZC_COMP_TYPE_CORE) {
                if (!g_ui_state.comp_checked[i]) {
                    has_unchecked_blue = true;
                }
            } else if (g_comp_metas[i].type == ZC_COMP_TYPE_DEPENDENT_CRITICAL) {
                int p = g_comp_metas[i].parent_dep;
                if (p >= 0 && p < ZC_COMP_COUNT && g_ui_state.comp_checked[p] && !g_ui_state.comp_checked[i]) {
                    has_orphan_dependent = true;
                    if (!orphan_reason[0]) {
                        snprintf(orphan_reason, sizeof(orphan_reason),
                                 "'%s' is unchecked while parent '%s' is enabled",
                                 g_comp_metas[i].name, g_comp_metas[p].name);
                    }
                }
            }
        }

        if (has_unchecked_blue || has_orphan_dependent) {
            char warn_msg[1024];
            if (has_unchecked_blue && has_orphan_dependent) {
                snprintf(warn_msg, sizeof(warn_msg),
                         "Core module zumadllchecker.dll is unchecked, AND required child asset(s) are missing while their parent DLL is enabled (%s).\n\nRunning Zuma.exe without these components will cause startup or runtime crashes. Do you want to proceed anyway?",
                         orphan_reason);
            } else if (has_unchecked_blue) {
                snprintf(warn_msg, sizeof(warn_msg),
                         "Core module zumadllchecker.dll is unchecked.\n\nRunning Zuma.exe without this essential guard will cause startup failures. Do you want to proceed anyway?");
            } else {
                snprintf(warn_msg, sizeof(warn_msg),
                         "Dependent component conflict detected: %s.\n\nRunning a sidecar module without its required assets or configuration files will cause runtime errors or crashes. Do you want to proceed anyway?",
                         orphan_reason);
            }

            if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
                if (!zc_show_safeguard_confirm_dialog(
                        g_ui_state.hwnd,
                        ZC_SAFE_COMP_CONFLICT,
                        "Component Conflict Warning",
                        "Component Prerequisite Warning",
                        warn_msg)) {
                    zc_ui_log("[PATCH] Patch cancelled by user due to unchecked components or missing dependencies.");
                    return;
                }
            }
        }

        int target_w = 640, target_h = 480;
        if (g_ui_state.res_preset == ZC_RES_PRESET_1200x675) {
            target_w = 1200; target_h = 675;
        } else if (g_ui_state.res_preset == ZC_RES_PRESET_CUSTOM) {
            target_w = g_ui_state.custom_w; target_h = g_ui_state.custom_h;
        }
        if (target_w == 640 && target_h == 480) {
            if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
                if (!zc_show_safeguard_confirm_dialog(
                        g_ui_state.hwnd,
                        ZC_SAFE_LOWRES_OMIT,
                        "640x480 Resolution Notice",
                        "Custom-Resolution Assets Omitted at 640x480",
                        "In 640x480 mode, 70 custom-resolution UI assets (imagescustomres/) are automatically omitted. Continue patching at 640x480?")) {
                    zc_ui_log("[PATCH] Patch cancelled by user (640x480 omitted modules notice).");
                    return;
                }
            }
        }
    }

    CreateThread(NULL, 0, PatchWorkerThread, (LPVOID)(INT_PTR)(need_elevated_kill ? 1 : 0), 0, NULL);
}

void zc_ui_trigger_restore(void) {
    if (g_ui_state.is_patching) return;
    if (!g_ui_state.is_valid_dir) {
        zc_ui_log("[ERROR] Cannot restore: Invalid Zuma Deluxe directory.");
        return;
    }

    zc_ui_poll_game_status();
    bool need_elevated_kill = false;
    if (g_ui_state.is_game_running) {
        if (zc_safeguard_is_muted(ZC_SAFE_ACTIVE_GAME)) {
            if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
                if (!zc_show_safeguard_confirm_dialog(g_ui_state.hwnd, ZC_SAFE_RESTORE_ORIG,
                                                      "Restore Original Files",
                                                      "Restore Original Zuma Deluxe?",
                                                      "This will remove all patch files and restore your original Zuma Deluxe executable and game files. Continue?")) {
                    return;
                }
            }
        } else if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
            const char *exe_name = g_ui_state.zuma_exe_name[0] ? g_ui_state.zuma_exe_name : "Zuma.exe";
            char warn_body[512];
            snprintf(warn_body, sizeof(warn_body),
                     "%s (PID %lu) is currently running.\n\n"
                     "Restoring original files while the game is active will fail due to locked files. "
                     "Do you want to terminate %s and continue restoring anyway?",
                     exe_name, (unsigned long)g_ui_state.game_pid, exe_name);
            if (!zc_show_safeguard_action_dialog(
                    g_ui_state.hwnd,
                    ZC_SAFE_ACTIVE_GAME,
                    "Active Game Process",
                    "Zuma Deluxe Is Still Running",
                    warn_body, 540,
                    "Restore Anyway", "Go Back", 136, 96)) {
                zc_ui_log("[RESTORE] Restore aborted: Zuma.exe is still active.");
                return;
            }
        }
        zc_ui_log("[RESTORE] Terminating active Zuma.exe process before restoring...");
        bool access_denied = false;
        if (!zc_terminate_running_zuma_processes(&access_denied)) {
            if (access_denied && !zc_is_process_elevated()) {
                zc_ui_log("[ADMIN] Active Zuma.exe is running as Administrator; will terminate via elevated worker.");
                need_elevated_kill = true;
            } else {
                zc_ui_log("[ERROR] Could not terminate Zuma.exe. Please close the game manually.");
                if (!zc_is_process_elevated()) {
                    zc_ui_log("[HINT] If Zuma.exe is running as Administrator, close it manually or run ZuCompleluxe as Administrator.");
                }
                return;
            }
        } else {
            zc_ui_log("[SUCCESS] Active Zuma.exe process terminated. Continuing restore...");
        }
    } else if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
        if (!zc_show_safeguard_confirm_dialog(g_ui_state.hwnd, ZC_SAFE_RESTORE_ORIG,
                                              "Restore Original Files",
                                              "Restore Original Zuma Deluxe?",
                                              "This will remove all patch files and restore your original Zuma Deluxe executable and game files. Continue?")) {
            return;
        }
    }
    CreateThread(NULL, 0, RestoreWorkerThread, (LPVOID)(INT_PTR)(need_elevated_kill ? 1 : 0), 0, NULL);
}

void zc_ui_trigger_launch(void) {
    if (!g_ui_state.is_valid_dir) return;
    zc_ui_poll_game_status();
    const char *exe_name = g_ui_state.zuma_exe_name[0] ? g_ui_state.zuma_exe_name : "Zuma.exe";
    if (g_ui_state.is_game_running) {
        char log_line[320];
        snprintf(log_line, sizeof(log_line), "[GAME] Stopping active %s process...", exe_name);
        zc_ui_log(log_line);
        bool access_denied = false;
        if (zc_terminate_running_zuma_processes(&access_denied)) {
            zc_ui_log("[SUCCESS] Zuma Deluxe process terminated.");
        } else if (access_denied && !zc_is_process_elevated()) {
            char clean_dir[MAX_PATH];
            strncpy(clean_dir, g_ui_state.zuma_dir, sizeof(clean_dir) - 1);
            clean_dir[sizeof(clean_dir) - 1] = '\0';
            zc_strip_trailing_slashes(clean_dir);
            char cli_args[768];
            snprintf(cli_args, sizeof(cli_args), "--kill-game --dir \"%s\" --exe \"%s\"",
                     clean_dir, exe_name);
            if (zc_run_elevated_worker("stop game", cli_args)) {
                Sleep(100);
                zc_ui_poll_game_status();
                zc_ui_log("[SUCCESS] Zuma Deluxe process terminated with Administrator privileges.");
            } else {
                snprintf(log_line, sizeof(log_line), "[ERROR] Failed to terminate active %s process.", exe_name);
                zc_ui_log(log_line);
            }
        } else {
            snprintf(log_line, sizeof(log_line), "[ERROR] Failed to terminate active %s process.", exe_name);
            zc_ui_log(log_line);
            if (!zc_is_process_elevated()) {
                zc_ui_log("[HINT] The game may be running as Administrator. Close it manually or run ZuCompleluxe as Administrator.");
            }
        }
        if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
            InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        }
        return;
    }

    char exe_path[MAX_PATH];
    snprintf(exe_path, sizeof(exe_path), "%s\\%s", g_ui_state.zuma_dir, exe_name);

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);

    char log_line[600];
    snprintf(log_line, sizeof(log_line), "[LAUNCH] Launching game executable: %s", exe_name);
    zc_ui_log(log_line);
    if (CreateProcessA(exe_path, NULL, NULL, NULL, FALSE, 0, NULL, g_ui_state.zuma_dir, &si, &pi)) {
        g_ui_state.is_game_running = true;
        g_ui_state.game_pid = pi.dwProcessId;
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        zc_ui_log("[SUCCESS] Zuma Deluxe launched successfully!");
        if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
            InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        }
        if (g_zc_pref_minimize_on_launch && g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
            ShowWindow(g_ui_state.hwnd, SW_MINIMIZE);
        }
    } else {
        DWORD launch_err = GetLastError();
        snprintf(log_line, sizeof(log_line), "[ERROR] Failed to launch %s (Win32 error %lu).",
                 exe_name, (unsigned long)launch_err);
        zc_ui_log(log_line);

        bool needs_admin = !zc_is_process_elevated() &&
                           (launch_err == ERROR_ELEVATION_REQUIRED ||
                            launch_err == ERROR_ACCESS_DENIED ||
                            zc_is_protected_system_path(g_ui_state.zuma_dir));
        if (needs_admin) {
            snprintf(log_line, sizeof(log_line),
                     "[ADMIN] Launching %s requires Administrator privileges (Win32 error %lu).",
                     exe_name, (unsigned long)launch_err);
            zc_ui_log(log_line);
            zc_ui_log("[ADMIN] Requesting Windows Administrator permission (UAC) to launch game...");
            if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
                InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
                UpdateWindow(g_ui_state.hwnd);
            }

            zc_elevate_exec_req_t req;
            memset(&req, 0, sizeof(req));
            req.exe_path = exe_path;
            req.params = NULL;
            req.work_dir = g_ui_state.zuma_dir;
            req.show_cmd = SW_SHOWNORMAL;
            zc_dispatch_elevate_exec(&req);
            if (req.ok) {
                if (req.hProcess) {
                    typedef DWORD (WINAPI *pfnGetProcessId)(HANDLE);
                    pfnGetProcessId pGetProcessId = (pfnGetProcessId)(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetProcessId");
                    g_ui_state.is_game_running = true;
                    g_ui_state.game_pid = pGetProcessId ? pGetProcessId(req.hProcess) : 0;
                    CloseHandle(req.hProcess);
                }
                snprintf(log_line, sizeof(log_line), "[SUCCESS] Launched %s with Administrator privileges!", exe_name);
                zc_ui_log(log_line);
                zc_ui_poll_game_status();
                if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
                    InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
                    if (g_zc_pref_minimize_on_launch) {
                        ShowWindow(g_ui_state.hwnd, SW_MINIMIZE);
                    }
                }
            } else {
                snprintf(log_line, sizeof(log_line),
                         "[ERROR] Administrator privileges were not granted (UAC cancelled). Failed to launch %s.",
                         exe_name);
                zc_ui_log(log_line);
                if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
                    char body[640];
                    snprintf(body, sizeof(body),
                             "Could not launch %s (Win32 error %lu).\n\n"
                             "Administrator permission was not granted at the Windows prompt. Please accept the UAC prompt to launch the game from this protected folder, or run ZuCompleluxe as Administrator manually.",
                             exe_name, (unsigned long)launch_err);
                    zc_show_themed_notice_dialog_ex(g_ui_state.hwnd, "Launch Failed - Administrator Denied",
                                                    "Administrator Privileges Not Granted", body, 540, false);
                }
            }
        } else if (g_ui_state.hwnd && IsWindow(g_ui_state.hwnd)) {
            char body[768];
            if (zc_is_protected_system_path(g_ui_state.zuma_dir)) {
                snprintf(body, sizeof(body),
                         "Could not launch:\n%s\n\nWin32 error %lu.\n\n"
                         "Note: If your Zuma Deluxe installation is inside C:\\Program Files or C:\\Program Files (x86), "
                         "try running ZuCompleluxe as Administrator or check that the executable is not blocked by antivirus software.",
                         exe_path, (unsigned long)launch_err);
            } else {
                snprintf(body, sizeof(body),
                         "Could not launch:\n%s\n\nWin32 error %lu.\n\n"
                         "Please verify the executable still exists, is not corrupted, and is not blocked by antivirus software.",
                         exe_path, (unsigned long)launch_err);
            }
            zc_show_themed_notice_dialog_ex(g_ui_state.hwnd, "Launch Failed",
                                            "Unable to Launch Game Executable", body, 540, false);
        }
    }
}

/* Diagnostic Console Copy & Clear Actions */
void zc_ui_tick_feedback(void) {
    if (s_log_copy_feedback_active && (int32_t)(GetTickCount() - s_log_copy_feedback_until) >= 0) {
        s_log_copy_feedback_active = false;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    }
}

static void zc_ui_copy_log_to_clipboard(void) {
    if (g_ui_state.log_count <= 0) return;

    size_t total_len = 0;
    for (int i = 0; i < g_ui_state.log_count; ++i) {
        total_len += strlen(g_ui_state.log_lines[i]);
        if (i + 1 < g_ui_state.log_count) total_len += 2; /* \r\n */
    }
    if (total_len == 0) return;

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, total_len + 1);
    if (!hMem) return;
    char *dst = (char *)GlobalLock(hMem);
    if (!dst) {
        GlobalFree(hMem);
        return;
    }

    size_t pos = 0;
    for (int i = 0; i < g_ui_state.log_count; ++i) {
        size_t len = strlen(g_ui_state.log_lines[i]);
        if (len > 0) {
            memcpy(dst + pos, g_ui_state.log_lines[i], len);
            pos += len;
        }
        if (i + 1 < g_ui_state.log_count) {
            dst[pos++] = '\r';
            dst[pos++] = '\n';
        }
    }
    dst[pos] = '\0';
    GlobalUnlock(hMem);

    if (OpenClipboard(g_ui_state.hwnd)) {
        EmptyClipboard();
        if (!SetClipboardData(CF_TEXT, hMem)) {
            GlobalFree(hMem);
        }
        CloseClipboard();
        s_log_copy_feedback_until = GetTickCount() + 1400u;
        s_log_copy_feedback_active = true;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
    } else {
        GlobalFree(hMem);
    }
}

static void zc_ui_clear_console_log(void) {
    if (g_ui_state.log_count <= 0) return;
    g_ui_state.log_count = 0;
    g_ui_state.log_scroll = 0;
    g_ui_state.log_scroll_x = 0;
    g_ui_state.log_max_scroll_x = 0;
    s_log_copy_feedback_active = false;
    if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
}

/* User Input & Click Dispatcher */
void zc_ui_handle_click(int x, int y) {
    // 1. If Resolution Dropdown is open
    if (g_ui_state.open_dropdown == ZC_DROPDOWN_RES) {
        if (pt_in_rc(&s_rc_menu_res_items[0], x, y)) {
            g_ui_state.res_preset = ZC_RES_PRESET_640x480;
            g_ui_state.custom_w = 640;
            g_ui_state.custom_h = 480;
            g_ui_state.editing_custom_w = false;
            g_ui_state.editing_custom_h = false;
            g_ui_state.open_dropdown = ZC_DROPDOWN_NONE;
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
            return;
        }
        if (pt_in_rc(&s_rc_menu_res_items[1], x, y)) {
            g_ui_state.res_preset = ZC_RES_PRESET_1200x675;
            g_ui_state.custom_w = 1200;
            g_ui_state.custom_h = 675;
            g_ui_state.editing_custom_w = false;
            g_ui_state.editing_custom_h = false;
            g_ui_state.open_dropdown = ZC_DROPDOWN_NONE;
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
            return;
        }
        if (pt_in_rc(&s_rc_menu_res_items[2], x, y)) {
            g_ui_state.res_preset = ZC_RES_PRESET_CUSTOM;
            g_ui_state.editing_custom_w = true;
            g_ui_state.editing_custom_h = false;
            snprintf(g_ui_state.edit_buf, sizeof(g_ui_state.edit_buf), "%d", g_ui_state.custom_w);
            g_ui_state.edit_cursor_pos = (int)strlen(g_ui_state.edit_buf);
            g_ui_state.open_dropdown = ZC_DROPDOWN_NONE;
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
            return;
        }
        g_ui_state.open_dropdown = ZC_DROPDOWN_NONE;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    // 2. If Spheres Dropdown is open
    if (g_ui_state.open_dropdown == ZC_DROPDOWN_SPHERES) {
        if (pt_in_rc(&s_rc_menu_sph_items[0], x, y)) {
            g_ui_state.official_spheres = true;
            g_ui_state.open_dropdown = ZC_DROPDOWN_NONE;
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
            return;
        }
        if (pt_in_rc(&s_rc_menu_sph_items[1], x, y)) {
            g_ui_state.official_spheres = false;
            g_ui_state.open_dropdown = ZC_DROPDOWN_NONE;
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
            return;
        }
        g_ui_state.open_dropdown = ZC_DROPDOWN_NONE;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    // Sub-Toolbar Segment Switch (Patch-Only vs Full-Game)
    if (pt_in_rc(&s_rc_seg_patch_only, x, y)) {
        if (g_ui_state.full_game_mode) {
            g_ui_state.full_game_mode = false;
            g_ui_state.editing_custom_w = false;
            g_ui_state.editing_custom_h = false;
            g_ui_state.open_dropdown = ZC_DROPDOWN_NONE;
            zc_restore_patch_only_state();
            zc_ui_sanitize_omitted_components();
            save_zc_config(g_ui_state.is_lite);
            zc_ui_log("[MODE] Switched to Patch-Only Mode (Fully customizable components).");
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        }
        return;
    }

    if (pt_in_rc(&s_rc_seg_full_game, x, y)) {
        if (!g_ui_state.full_game_mode) {
            zc_commit_custom_res_edit();
            zc_snapshot_patch_only_state();
            g_ui_state.full_game_mode = true;
            g_ui_state.open_dropdown = ZC_DROPDOWN_NONE;
            g_ui_state.res_preset = ZC_RES_PRESET_1200x675;
            g_ui_state.custom_w = 1200;
            g_ui_state.custom_h = 675;
            g_ui_state.official_spheres = true;
            for (int i = 0; i < ZC_COMP_COUNT; ++i) {
                g_ui_state.comp_checked[i] = true;
            }
            save_zc_config(g_ui_state.is_lite);
            zc_ui_log("[MODE] Switched to Full-Game Mode (Standard complete package).");
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        }
        return;
    }

    // Dismiss active text editing on outside click unless clicking inputs
    if (!pt_in_rc(&s_rc_input_w, x, y) && !pt_in_rc(&s_rc_input_h, x, y)) {
        zc_commit_custom_res_edit();
    }

    // In Full-Game mode, resolution and ball spheres are strictly locked
    if (g_ui_state.full_game_mode) {
        if (pt_in_rc(&s_rc_input_w, x, y) || pt_in_rc(&s_rc_input_h, x, y) ||
            pt_in_rc(&s_rc_combo_res, x, y) || pt_in_rc(&s_rc_combo_spheres, x, y)) {
            return;
        }
    }

    // 3. Normal Controls Click (Patch-Only mode customizable controls)
    if (pt_in_rc(&s_rc_input_w, x, y)) {
        if (g_ui_state.editing_custom_h) {
            zc_commit_custom_res_edit();
        }
        g_ui_state.editing_custom_w = true;
        g_ui_state.editing_custom_h = false;
        snprintf(g_ui_state.edit_buf, sizeof(g_ui_state.edit_buf), "%d", g_ui_state.custom_w);
        g_ui_state.edit_cursor_pos = (int)strlen(g_ui_state.edit_buf);
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    if (pt_in_rc(&s_rc_input_h, x, y)) {
        if (g_ui_state.editing_custom_w) {
            zc_commit_custom_res_edit();
        }
        g_ui_state.editing_custom_h = true;
        g_ui_state.editing_custom_w = false;
        snprintf(g_ui_state.edit_buf, sizeof(g_ui_state.edit_buf), "%d", g_ui_state.custom_h);
        g_ui_state.edit_cursor_pos = (int)strlen(g_ui_state.edit_buf);
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    if (pt_in_rc(&s_rc_combo_res, x, y)) {
        g_ui_state.open_dropdown = (g_ui_state.open_dropdown == ZC_DROPDOWN_RES) ? ZC_DROPDOWN_NONE : ZC_DROPDOWN_RES;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    if (pt_in_rc(&s_rc_combo_spheres, x, y)) {
        g_ui_state.open_dropdown = (g_ui_state.open_dropdown == ZC_DROPDOWN_SPHERES) ? ZC_DROPDOWN_NONE : ZC_DROPDOWN_SPHERES;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    // Patch Components Check All / Deselect All
    if (!g_ui_state.full_game_mode) {
        if (pt_in_rc(&s_rc_btn_comp_check_all, x, y)) {
            for (int i = 0; i < ZC_COMP_COUNT; ++i) {
                if (zc_ui_is_comp_omitted(i)) continue;
                g_ui_state.comp_checked[i] = true;
            }
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
            return;
        }

        if (pt_in_rc(&s_rc_btn_comp_desel_all, x, y)) {
            for (int i = 0; i < ZC_COMP_COUNT; ++i) {
                if (zc_ui_is_comp_omitted(i)) continue;
                g_ui_state.comp_checked[i] = false;
            }
            if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
            return;
        }

        // Category and Item clicks inside comp_box
        if (pt_in_rc(&s_rc_comp_box, x, y)) {
            // Category All / None buttons
            for (int c = 0; c < ZC_COMP_CAT_COUNT; ++c) {
                int cat_id = s_comp_cats[c].cat_id;
                bool is_cat3_omitted = (cat_id == 3 && g_ui_state.custom_w == 640 && g_ui_state.custom_h == 480);
                if (pt_in_rc(&s_rc_comp_cat_all[c], x, y)) {
                    if (is_cat3_omitted) return;
                    int cat_idxs[ZC_COMP_COUNT];
                    int cat_cnt = zc_collect_cat_indices(cat_id, cat_idxs);
                    for (int k = 0; k < cat_cnt; ++k) {
                        int i = cat_idxs[k];
                        if (zc_ui_is_comp_omitted(i)) continue;
                        g_ui_state.comp_checked[i] = true;
                    }
                    if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
                    return;
                }
                if (pt_in_rc(&s_rc_comp_cat_none[c], x, y)) {
                    if (is_cat3_omitted) return;
                    int cat_idxs[ZC_COMP_COUNT];
                    int cat_cnt = zc_collect_cat_indices(cat_id, cat_idxs);
                    for (int k = 0; k < cat_cnt; ++k) {
                        int i = cat_idxs[k];
                        if (zc_ui_is_comp_omitted(i)) continue;
                        g_ui_state.comp_checked[i] = false;
                    }
                    if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
                    return;
                }
            }

            // Item toggle click
            for (int i = 0; i < ZC_COMP_COUNT; ++i) {
                if (pt_in_rc(&s_rc_comp_items[i], x, y)) {
                    if (zc_ui_is_comp_omitted(i)) {
                        return; // Omitted cannot be changed
                    }
                    g_ui_state.comp_checked[i] = !g_ui_state.comp_checked[i];
                    if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
                    return;
                }
            }
        }
    }

    if (pt_in_rc(&s_rc_comp_scroll_thumb, x, y)) {
        s_is_dragging_comp_scroll = true;
        s_drag_comp_start_y = y;
        s_drag_comp_start_scroll = g_ui_state.comp_scroll_y;
        SetCapture(g_ui_state.hwnd);
        return;
    }

    if (pt_in_rc(&s_rc_comp_scroll_track, x, y)) {
        int max_comp_scroll = zc_comp_get_max_scroll();
        if (y < s_rc_comp_scroll_thumb.top) {
            g_ui_state.comp_scroll_y -= 80;
        } else if (y > s_rc_comp_scroll_thumb.bottom) {
            g_ui_state.comp_scroll_y += 80;
        }
        if (g_ui_state.comp_scroll_y < 0) g_ui_state.comp_scroll_y = 0;
        if (g_ui_state.comp_scroll_y > max_comp_scroll) g_ui_state.comp_scroll_y = max_comp_scroll;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    if (pt_in_rc(&s_rc_input_dir, x, y)) {
        char new_dir[MAX_PATH] = {0};
        if (zc_show_dir_path_dialog(g_ui_state.hwnd, g_ui_state.zuma_dir, new_dir, sizeof(new_dir))) {
            if (new_dir[0]) {
                zc_ui_set_zuma_dir(new_dir);
            } else {
                g_ui_state.zuma_dir[0] = '\0';
                refresh_zuma_status();
                save_zc_config(g_ui_state.is_lite);
                if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
            }
        }
        return;
    }

    if (pt_in_rc(&s_rc_btn_browse, x, y)) {
        zc_ui_browse_folder();
        return;
    }

    if (pt_in_rc(&s_rc_btn_patch, x, y)) {
        zc_ui_trigger_patch();
        return;
    }

    if (pt_in_rc(&s_rc_btn_restore, x, y)) {
        zc_ui_trigger_restore();
        return;
    }

    if (pt_in_rc(&s_rc_btn_launch, x, y)) {
        zc_ui_trigger_launch();
        return;
    }

    if (pt_in_rc(&s_rc_btn_log_copy, x, y)) {
        zc_ui_copy_log_to_clipboard();
        return;
    }

    if (pt_in_rc(&s_rc_btn_log_clear, x, y)) {
        zc_ui_clear_console_log();
        return;
    }

    if (pt_in_rc(&s_rc_scroll_thumb, x, y)) {
        g_ui_state.is_dragging_scroll = true;
        g_ui_state.drag_start_y = y;
        g_ui_state.drag_start_scroll = g_ui_state.log_scroll;
        SetCapture(g_ui_state.hwnd);
        return;
    }

    if (pt_in_rc(&s_rc_scroll_track, x, y)) {
        int vis = g_ui_state.log_vis_lines > 0 ? g_ui_state.log_vis_lines : 14;
        int max_scroll = g_ui_state.log_count - vis;
        if (max_scroll < 0) max_scroll = 0;
        if (y < s_rc_scroll_thumb.top) g_ui_state.log_scroll -= vis;
        else if (y > s_rc_scroll_thumb.bottom) g_ui_state.log_scroll += vis;
        if (g_ui_state.log_scroll < 0) g_ui_state.log_scroll = 0;
        if (g_ui_state.log_scroll > max_scroll) g_ui_state.log_scroll = max_scroll;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }

    if (pt_in_rc(&s_rc_hscroll_thumb, x, y)) {
        g_ui_state.is_dragging_hscroll = true;
        g_ui_state.drag_start_x = x;
        g_ui_state.drag_start_scroll_x = g_ui_state.log_scroll_x;
        SetCapture(g_ui_state.hwnd);
        return;
    }

    if (pt_in_rc(&s_rc_hscroll_track, x, y)) {
        if (x < s_rc_hscroll_thumb.left) g_ui_state.log_scroll_x -= 120;
        else if (x > s_rc_hscroll_thumb.right) g_ui_state.log_scroll_x += 120;
        if (g_ui_state.log_scroll_x < 0) g_ui_state.log_scroll_x = 0;
        if (g_ui_state.log_scroll_x > g_ui_state.log_max_scroll_x) g_ui_state.log_scroll_x = g_ui_state.log_max_scroll_x;
        if (g_ui_state.hwnd) InvalidateRect(g_ui_state.hwnd, NULL, FALSE);
        return;
    }
}

/* Helper Drawing Functions (Directly matching ZuPather's GDI engine) */
static void draw_zupather_card(HDC hdc, int x, int y, int w, int h, const char *title, const zc_theme_colors_t *th, bool is_dark) {
    HBRUSH br = zc_cached_brush(th->card_bg);
    HPEN pen = zc_cached_pen(1, th->card_border);
    HPEN old_pen = (HPEN)SelectObject(hdc, pen);
    HBRUSH old_br = (HBRUSH)SelectObject(hdc, br);
    RoundRect(hdc, x, y, x + w, y + h, 6, 6);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);

    if (title && title[0]) {
        RECT rc_t = { x + 12, y + 8, x + w - 12, y + 26 };
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, th->text_accent_blue);
        HFONT old_f = (HFONT)SelectObject(hdc, g_ui_state.font_primary_bold);
        DrawTextA(hdc, title, -1, &rc_t, DT_SINGLELINE | DT_LEFT | DT_TOP | DT_NOPREFIX);
        SelectObject(hdc, old_f);

        int sep_y = y + 28;
        HPEN sep_pen = zc_cached_pen(1, th->card_border);
        HPEN old_sp = (HPEN)SelectObject(hdc, sep_pen);
        MoveToEx(hdc, x + 12, sep_y, NULL);
        LineTo(hdc, x + w - 12, sep_y);
        SelectObject(hdc, old_sp);
    }
}

static COLORREF blend_color_50(COLORREF c, COLORREF bg) {
    return RGB(
        ((int)GetRValue(c) + (int)GetRValue(bg)) / 2,
        ((int)GetGValue(c) + (int)GetGValue(bg)) / 2,
        ((int)GetBValue(c) + (int)GetBValue(bg)) / 2
    );
}

static void draw_zupather_button_ex(HDC hdc, const RECT *rc, const char *label, bool is_primary, bool is_pressed, bool is_hover, bool is_disabled, const zc_theme_colors_t *th, HFONT font, bool half_opacity) {
    COLORREF bg_col;
    COLORREF border_col;
    COLORREF text_col;

    if (is_disabled) {
        bg_col = th->card_bg;
        border_col = th->card_border;
        text_col = th->text_dim;
    } else if (is_primary) {
        if (g_ui_state.theme == ZC_THEME_DARK) {
            bg_col = is_pressed ? RGB(72, 145, 210) : (is_hover ? RGB(120, 190, 250) : th->text_accent_blue);
            border_col = th->text_accent_blue;
            text_col = RGB(12, 15, 20); /* High-contrast black on bright pastel cyan in Dark Mode */
        } else {
            bg_col = is_pressed ? RGB(18, 70, 140) : (is_hover ? RGB(40, 110, 200) : th->text_accent_blue);
            border_col = th->text_accent_blue;
            text_col = RGB(255, 255, 255); /* High-contrast white on dark navy in Light Mode */
        }
    } else {
        bg_col = is_pressed ? th->btn_bg_pressed : (is_hover ? (g_ui_state.theme == ZC_THEME_DARK ? RGB(45, 52, 64) : RGB(235, 240, 248)) : th->btn_bg);
        border_col = is_hover ? th->text_accent_blue : th->btn_border;
        text_col = th->btn_text;
    }

    if (half_opacity && !is_disabled) {
        bg_col = blend_color_50(bg_col, th->workspace_bg);
        border_col = blend_color_50(border_col, th->workspace_bg);
        text_col = blend_color_50(text_col, bg_col);
    }

    HBRUSH br = zc_cached_brush(bg_col);
    HPEN pen = zc_cached_pen(1, border_col);
    HBRUSH old_br = (HBRUSH)SelectObject(hdc, br);
    HPEN old_pen = (HPEN)SelectObject(hdc, pen);
    RoundRect(hdc, rc->left, rc->top, rc->right, rc->bottom, 4, 4);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, text_col);
    HFONT old_f = (HFONT)SelectObject(hdc, font ? font : g_ui_state.font_primary_regular);
    DrawTextA(hdc, label, -1, (RECT*)rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    SelectObject(hdc, old_f);
}

static void draw_zupather_button(HDC hdc, const RECT *rc, const char *label, bool is_primary, bool is_pressed, bool is_hover, bool is_disabled, const zc_theme_colors_t *th, HFONT font) {
    draw_zupather_button_ex(hdc, rc, label, is_primary, is_pressed, is_hover, is_disabled, th, font, false);
}

/* ZuPather Clean 1px Number Input Box with Non-Destructive Caret */
static void draw_zupather_num_input(HDC hdc, RECT rc, int val, bool is_editing, const char *edit_buf, bool is_dark, const zc_theme_colors_t *th, bool is_locked) {
    COLORREF bg = is_locked ? (is_dark ? RGB(26, 30, 38) : RGB(232, 236, 242))
                            : (is_editing ? (is_dark ? RGB(14, 18, 24) : RGB(242, 247, 255))
                                          : (is_dark ? RGB(20, 23, 28) : RGB(255, 255, 255)));
    COLORREF border = is_locked ? (is_dark ? RGB(55, 62, 75) : RGB(175, 182, 192))
                                : (is_editing ? th->text_accent_blue : th->card_border);

    HBRUSH br = zc_cached_brush(bg);
    HPEN pen = zc_cached_pen(1, border);
    HBRUSH old_br = (HBRUSH)SelectObject(hdc, br);
    HPEN old_pen = (HPEN)SelectObject(hdc, pen);
    Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);

    char txt[32];
    if (is_editing && !is_locked) {
        snprintf(txt, sizeof(txt), "%s", edit_buf);
    } else {
        snprintf(txt, sizeof(txt), "%d", val);
    }

    SetBkMode(hdc, TRANSPARENT);
    COLORREF text_col = is_locked ? th->text_dim : (is_editing ? th->text_accent_blue : th->text_primary);
    SetTextColor(hdc, text_col);
    SelectObject(hdc, g_ui_state.font_mono_regular);
    DrawTextA(hdc, txt, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    if (is_editing && !is_locked && ((GetTickCount() / 500u) % 2u) == 0u) {
        SIZE sz = { 0, 0 };
        int tlen = (int)strlen(txt);
        if (tlen > 0) {
            GetTextExtentPoint32A(hdc, txt, tlen, &sz);
        }
        int cx = (tlen > 0) ? ((rc.left + rc.right) / 2 + sz.cx / 2 + 1) : ((rc.left + rc.right) / 2);
        if (cx > rc.right - 4) cx = rc.right - 4;
        int cy1 = rc.top + 4;
        int cy2 = rc.bottom - 4;
        HPEN caret_pen = zc_cached_pen(2, th->text_accent_blue);
        HPEN old_cp = (HPEN)SelectObject(hdc, caret_pen);
        MoveToEx(hdc, cx, cy1, NULL);
        LineTo(hdc, cx, cy2);
        SelectObject(hdc, old_cp);
    }
}

static void draw_zupather_pill(HDC hdc, const RECT *rc, const char *label, bool is_active, bool is_hover, const zc_theme_colors_t *th, HFONT font) {
    COLORREF bg_col;
    COLORREF bd_col;
    COLORREF txt_col;

    if (is_active) {
        bg_col = th->text_accent_blue;
        bd_col = th->text_accent_blue;
        txt_col = RGB(255, 255, 255);
    } else {
        bg_col = is_hover ? (g_ui_state.theme == ZC_THEME_DARK ? RGB(42, 48, 60) : RGB(230, 235, 245)) : th->btn_bg;
        bd_col = is_hover ? th->text_accent_blue : th->btn_border;
        txt_col = th->text_primary;
    }

    HBRUSH br = zc_cached_brush(bg_col);
    HPEN pen = zc_cached_pen(1, bd_col);
    HBRUSH old_br = (HBRUSH)SelectObject(hdc, br);
    HPEN old_pen = (HPEN)SelectObject(hdc, pen);
    RoundRect(hdc, rc->left, rc->top, rc->right, rc->bottom, 4, 4);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, txt_col);
    HFONT old_f = (HFONT)SelectObject(hdc, is_active ? g_ui_state.font_primary_bold : (font ? font : g_ui_state.font_primary_regular));
    DrawTextA(hdc, label, -1, (RECT*)rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    SelectObject(hdc, old_f);
}

/* ZuPather Segmented Switch Tab Drawing (Matches Curve Tools tab style exactly) */
static void draw_zupather_segment(HDC hdc, const RECT *rc, const char *label, bool is_active, bool is_hover, const zc_theme_colors_t *th, bool is_dark, HFONT font) {
    if (is_active) {
        FillRect(hdc, rc, zc_cached_brush(th->text_accent_blue));
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, is_dark ? RGB(18, 20, 24) : RGB(255, 255, 255));
        HFONT old_f = (HFONT)SelectObject(hdc, g_ui_state.font_primary_bold);
        DrawTextA(hdc, label, -1, (RECT *)rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        SelectObject(hdc, old_f);
    } else {
        COLORREF bg = is_hover ? (is_dark ? RGB(45, 52, 65) : RGB(222, 228, 238)) : (is_dark ? RGB(36, 40, 48) : RGB(236, 240, 246));
        FillRect(hdc, rc, zc_cached_brush(bg));
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, is_hover ? th->text_primary : th->text_secondary);
        HFONT old_f = (HFONT)SelectObject(hdc, font ? font : g_ui_state.font_primary_regular);
        DrawTextA(hdc, label, -1, (RECT *)rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        SelectObject(hdc, old_f);
    }
}

/* ZuPather Themed Combobox Drawing (Bit-for-bit parity with ZuPather Settings modal) */
static void draw_zupather_combobox(HDC hdc, RECT rc, const char *text, bool is_dark, bool is_open, bool is_hovered, bool is_single_choice) {
    COLORREF bg_col = is_dark ? RGB(36, 40, 48) : RGB(255, 255, 255);
    COLORREF border_col = is_dark ? (is_open ? RGB(97, 175, 239) : ((is_hovered && !is_single_choice) ? RGB(90, 100, 118) : RGB(70, 78, 92)))
                                  : (is_open ? RGB(24, 90, 175) : ((is_hovered && !is_single_choice) ? RGB(140, 150, 165) : RGB(175, 182, 194)));
    COLORREF text_col;
    if (is_single_choice) {
        text_col = is_dark ? RGB(105, 112, 126) : RGB(150, 156, 168); /* 50% opacity dimmed text */
    } else {
        text_col = is_dark ? RGB(222, 226, 235) : RGB(32, 36, 44);
    }
    COLORREF arrow_col = is_dark ? RGB(160, 168, 182) : RGB(85, 92, 105);

    FillRect(hdc, &rc, zc_cached_brush(bg_col));

    HPEN pen = zc_cached_pen(1, border_col);
    HPEN old_pen = (HPEN)SelectObject(hdc, pen);
    HBRUSH old_br = (HBRUSH)SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);

    int btn_w = 18;
    if (!is_single_choice) {
        HPEN sep_pen = zc_cached_pen(1, border_col);
        old_pen = (HPEN)SelectObject(hdc, sep_pen);
        MoveToEx(hdc, rc.right - btn_w, rc.top + 3, NULL);
        LineTo(hdc, rc.right - btn_w, rc.bottom - 3);
        SelectObject(hdc, old_pen);

        int arrow_cx = rc.right - btn_w / 2;
        int arrow_cy = (rc.top + rc.bottom) / 2;
        POINT pts[3];
        pts[0].x = arrow_cx - 4; pts[0].y = arrow_cy - 2;
        pts[1].x = arrow_cx + 4; pts[1].y = arrow_cy - 2;
        pts[2].x = arrow_cx;     pts[2].y = arrow_cy + 2;

        HBRUSH ar_br = zc_cached_brush(arrow_col);
        HPEN ar_pen = zc_cached_pen(1, arrow_col);
        old_pen = (HPEN)SelectObject(hdc, ar_pen);
        old_br = (HBRUSH)SelectObject(hdc, ar_br);
        Polygon(hdc, pts, 3);
        SelectObject(hdc, old_br);
        SelectObject(hdc, old_pen);
    }

    const char *render_text = text;
    if (is_single_choice && strncmp(render_text, "1. ", 3) == 0) {
        render_text += 3;
    }

    RECT rc_text = { rc.left + 8, rc.top, rc.right - (is_single_choice ? 8 : btn_w + 4), rc.bottom };
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, text_col);
    HFONT old_font = (HFONT)SelectObject(hdc, g_ui_state.font_primary_regular);
    DrawTextA(hdc, render_text, -1, &rc_text, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
    SelectObject(hdc, old_font);
}

/* ZuPather Themed Dropdown Popup List (Bit-for-bit parity with ZuPather Settings dropdown) */
static void draw_zupather_dropdown_popup(HDC hdc, RECT combo_rc, const char **items, int item_count, int sel_idx, int mouse_x, int mouse_y, bool is_dark, RECT *out_item_rects) {
    int item_h = 22;
    int total_h = item_count * item_h + 2;
    int pop_top = combo_rc.bottom + 1;
    if (g_ui_state.window_h > 0 && pop_top + total_h > g_ui_state.window_h - 6 && combo_rc.top - 1 - total_h >= 40) {
        pop_top = combo_rc.top - 1 - total_h;
    }
    RECT pop_rc = { combo_rc.left, pop_top, combo_rc.right, pop_top + total_h };

    COLORREF pop_bg = is_dark ? RGB(32, 36, 44) : RGB(255, 255, 255);
    COLORREF pop_border = is_dark ? RGB(70, 78, 92) : RGB(175, 182, 194);
    COLORREF sel_bg = is_dark ? RGB(45, 60, 85) : RGB(215, 230, 252);
    COLORREF text_col = is_dark ? RGB(225, 230, 240) : RGB(30, 35, 45);
    COLORREF sel_text = is_dark ? RGB(255, 255, 255) : RGB(10, 30, 60);

    FillRect(hdc, &pop_rc, zc_cached_brush(pop_bg));

    HPEN pen = zc_cached_pen(1, pop_border);
    HPEN old_pen = (HPEN)SelectObject(hdc, pen);
    HBRUSH old_br = (HBRUSH)SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, pop_rc.left, pop_rc.top, pop_rc.right, pop_rc.bottom);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);

    HFONT old_f = (HFONT)SelectObject(hdc, g_ui_state.font_primary_regular);
    for (int i = 0; i < item_count; ++i) {
        RECT item_rc = { pop_rc.left + 1, pop_rc.top + 1 + i * item_h, pop_rc.right - 1, pop_rc.top + 1 + (i + 1) * item_h };
        if (out_item_rects) {
            out_item_rects[i] = item_rc;
        }

        bool is_sel = (i == sel_idx);
        bool is_hov = pt_in_rc(&item_rc, mouse_x, mouse_y);

        if (is_sel || is_hov) {
            FillRect(hdc, &item_rc, zc_cached_brush(sel_bg));
        }

        RECT text_rc = item_rc;
        text_rc.left += 8;
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, (is_sel || is_hov) ? sel_text : text_col);
        DrawTextA(hdc, items[i], -1, &text_rc, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
    }
    SelectObject(hdc, old_f);
}

/* Master GDI Rendering Engine */
void zc_ui_render(HDC hdc) {
    int w = g_ui_state.window_w;
    int h = g_ui_state.window_h;
    if (w <= 0 || h <= 0) return;

    HDC screen_dc = hdc ? hdc : GetDC(NULL);

    // 32-bit top-down DIB Section backbuffer (eliminates DDB conversion overhead)
    if (!g_ui_state.mem_dc) {
        g_ui_state.mem_dc = CreateCompatibleDC(screen_dc);
    }
    if (!g_ui_state.mem_bmp || g_ui_state.mem_w != w || g_ui_state.mem_h != h) {
        if (g_ui_state.mem_bmp) DeleteObject(g_ui_state.mem_bmp);
        BITMAPINFO bmi;
        memset(&bmi, 0, sizeof(bmi));
        bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = w;
        bmi.bmiHeader.biHeight      = -h;
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void *dib_bits = NULL;
        g_ui_state.mem_bmp = CreateDIBSection(screen_dc, &bmi, DIB_RGB_COLORS, &dib_bits, NULL, 0);
        if (!g_ui_state.mem_bmp) {
            g_ui_state.mem_bmp = CreateCompatibleBitmap(screen_dc, w, h);
        }
        g_ui_state.mem_w = w;
        g_ui_state.mem_h = h;
        SelectObject(g_ui_state.mem_dc, g_ui_state.mem_bmp);
    }

    if (!hdc && screen_dc) {
        ReleaseDC(NULL, screen_dc);
    }

    HDC mem = g_ui_state.mem_dc;
    const zc_theme_colors_t *th = get_theme();
    bool is_dark = (g_ui_state.theme == ZC_THEME_DARK);

    // 1. Fill Workspace Background
    RECT rc_bg = { 0, 0, w, h };
    FillRect(mem, &rc_bg, zc_cached_brush(th->workspace_bg));

    // 1. Measure Segment Tab Widths via ZuPather Rule (Text width + 18px padding)
    int seg1_w = 88;
    int seg2_w = 84;
    if (g_ui_state.font_primary_bold) {
        HFONT old_f = (HFONT)SelectObject(mem, g_ui_state.font_primary_bold);
        SIZE sz_p = {0}, sz_f = {0};
        GetTextExtentPoint32A(mem, "Patch-Only", 10, &sz_p);
        GetTextExtentPoint32A(mem, "Full-Game", 9, &sz_f);
        SelectObject(mem, old_f);
        if (sz_p.cx > 0) seg1_w = sz_p.cx + 18;
        if (sz_f.cx > 0) seg2_w = sz_f.cx + 18;
    }

    const char *hdr_title_text = g_ui_state.is_lite ? "ZuCompleluxe Lite" : "ZuCompleluxe";
    int hdr_title_w = 132;
    int hdr_title_h = 22;
    if (g_ui_state.font_title_bold) {
        HFONT old_f = (HFONT)SelectObject(mem, g_ui_state.font_title_bold);
        SIZE sz_t = {0};
        GetTextExtentPoint32A(mem, hdr_title_text, (int)strlen(hdr_title_text), &sz_t);
        SelectObject(mem, old_f);
        if (sz_t.cx > 0) hdr_title_w = sz_t.cx + 2;
        if (sz_t.cy > hdr_title_h) hdr_title_h = sz_t.cy;
    }
    int hdr_ver_w = 44;
    if (g_ui_state.font_mono_bold) {
        HFONT old_f = (HFONT)SelectObject(mem, g_ui_state.font_mono_bold);
        SIZE sz_v = {0};
        GetTextExtentPoint32A(mem, ZC_APP_VERSION_STR, (int)strlen(ZC_APP_VERSION_STR), &sz_v);
        SelectObject(mem, old_f);
        if (sz_v.cx + 14 > hdr_ver_w) hdr_ver_w = sz_v.cx + 14;
    }

    // =========================================================================
    // 2. Declarative Layout via Nic Barker's Clay Engine (Entire Window)
    // =========================================================================
    Clay_SetLayoutDimensions((Clay_Dimensions){ (float)w, (float)h });
    // Main Content Area (18px side padding, 14px vertical padding, 10px childGap)
    bool is_wide_layout = (w >= 1040);
    int avail_h = h - 40 - 28 - 38 - 28 - 20;
    int cfg_h = (avail_h * 65) / 100;
    if (cfg_h < 280) cfg_h = 280;
    if (avail_h - 10 - cfg_h < 120) {
        cfg_h = avail_h - 10 - 120;
        if (cfg_h < 250) cfg_h = 250;
    }

    Clay_BeginLayout();
    CLAY(CLAY_ID("ZCRoot"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED((float)w), CLAY_SIZING_FIXED((float)h) }
        }
    }) {
        // Toolbar Strip (Height: 40px, Left/Right Pad: 8px, Top Pad: 5px, Height: 26px - Exact ZuPather Parity)
        CLAY(CLAY_ID("ZCToolbar"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(40) },
                .padding = { 8, 8, 5, 9 },
                .childGap = 16
            }
        }) {
            CLAY(CLAY_ID("ZCSegGroup"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_FIT(), CLAY_SIZING_FIXED(26) },
                    .childGap = 0
                }
            }) {
                CLAY(CLAY_ID("ZCSegPatchOnly"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED((float)seg1_w), CLAY_SIZING_FIXED(26) } }
                }) {}
                CLAY(CLAY_ID("ZCSegFullGame"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED((float)seg2_w), CLAY_SIZING_FIXED(26) } }
                }) {}
            }
            CLAY(CLAY_ID("ZCToolbarHint"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(26) },
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {}
        }

        // Main Content Area (18px side padding, 14px vertical padding, 10px childGap)
        CLAY(CLAY_ID("ZCContent"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_GROW() },
                .padding = { 18, 18, 14, 14 },
                .childGap = 10
            }
        }) {
            // Header Row (38px)
            CLAY(CLAY_ID("ZCHeader"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(38) },
                    .childGap = 2
                }
            }) {
                CLAY(CLAY_ID("ZCHdrTitleRow"), {
                    .layout = {
                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                        .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED((float)hdr_title_h) },
                        .childGap = 8,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    }
                }) {
                    CLAY(CLAY_ID("ZCHdrTitle"), {
                        .layout = { .sizing = { CLAY_SIZING_FIXED((float)hdr_title_w), CLAY_SIZING_FIXED((float)hdr_title_h) } }
                    }) {}
                    CLAY(CLAY_ID("ZCVerBadge"), {
                        .layout = { .sizing = { CLAY_SIZING_FIXED((float)hdr_ver_w), CLAY_SIZING_FIXED(18) } }
                    }) {}
                }
                CLAY(CLAY_ID("ZCHdrSubtitle"), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_GROW() } }
                }) {}
            }

        // Responsive Cards Container (Stacked vertically <1040px, Side-by-Side >=1040px)
        CLAY(CLAY_ID("ZCCardsWrap"), {
            .layout = {
                .layoutDirection = is_wide_layout ? CLAY_LEFT_TO_RIGHT : CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_GROW() },
                .childGap = is_wide_layout ? 12 : 10
            }
        }) {
        // Card 1: Configuration Card (PATCH CONFIGURATION)
        CLAY(CLAY_ID("ZCCardConfig"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = {
                    is_wide_layout ? CLAY_SIZING_PERCENT(0.56f) : CLAY_SIZING_GROW(),
                    is_wide_layout ? CLAY_SIZING_GROW() : CLAY_SIZING_FIXED((float)cfg_h)
                },
                .padding = { 14, 14, 34, 10 },
                .childGap = 6
            }
        }) {
            // Row 1: Game Folder
            CLAY(CLAY_ID("ZCRowFolder"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) },
                    .childGap = 8,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("ZCLblFolder"), { .layout = { .sizing = { CLAY_SIZING_FIXED(100), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("ZCInputDir"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("ZCBtnBrowse"), { .layout = { .sizing = { CLAY_SIZING_FIXED(78), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("ZCBadgeStatus"), { .layout = { .sizing = { CLAY_SIZING_FIXED(68), CLAY_SIZING_FIXED(24) } } }) {}
            }

            // Row 2: Resolution (ZuPather Dropdown Combobox + Slim Inline W x H Inputs)
            CLAY(CLAY_ID("ZCRowRes"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) },
                    .childGap = 8,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("ZCLblRes"), { .layout = { .sizing = { CLAY_SIZING_FIXED(100), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("ZCComboRes"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("ZCInputW"), { .layout = { .sizing = { CLAY_SIZING_FIXED(66), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("ZCLblX"), { .layout = { .sizing = { CLAY_SIZING_FIXED(4), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("ZCInputH"), { .layout = { .sizing = { CLAY_SIZING_FIXED(66), CLAY_SIZING_FIXED(24) } } }) {}
            }

            // Row 3: Ball Spheres (ZuPather Dropdown Combobox)
            CLAY(CLAY_ID("ZCRowSpheres"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) },
                    .childGap = 8,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("ZCLblSpheres"), { .layout = { .sizing = { CLAY_SIZING_FIXED(100), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("ZCComboSpheres"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
            }

            // Row 4: Components Header & Legend & Actions (22px)
            CLAY(CLAY_ID("ZCRowCompHeader"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(22) },
                    .childGap = 8,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("ZCLblComp"), { .layout = { .sizing = { CLAY_SIZING_FIXED(118), CLAY_SIZING_FIXED(22) } } }) {}
                CLAY(CLAY_ID("ZCLegendArea"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(22) } } }) {}
                CLAY(CLAY_ID("ZCBtnCompCheckAll"), { .layout = { .sizing = { CLAY_SIZING_FIXED(74), CLAY_SIZING_FIXED(20) } } }) {}
                CLAY(CLAY_ID("ZCBtnCompDeselAll"), { .layout = { .sizing = { CLAY_SIZING_FIXED(84), CLAY_SIZING_FIXED(20) } } }) {}
            }

            // Row 5: Checklist Box (s_rc_comp_box) - Grows dynamically with ZCCardConfig
            CLAY(CLAY_ID("ZCCompBox"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_GROW() }
                }
            }) {}

            // Row 6: Live Tooltip / Dependency Info Bar (20px)
            CLAY(CLAY_ID("ZCCompTooltip"), {
                .layout = {
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) }
                }
            }) {}
        }

        // Card 2: DIAGNOSTIC CONSOLE (Grow)
        CLAY(CLAY_ID("ZCCardConsole"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_GROW() },
                .padding = { 14, 14, 34, 10 }
            }
        }) {
            CLAY(CLAY_ID("ZCConsoleBox"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_GROW() } }
            }) {}
        }
        } // end ZCCardsWrap

        // Footer Action Row
        CLAY(CLAY_ID("ZCFooter"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(28) },
                .childGap = 8,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY(CLAY_ID("ZCStatusArea"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
            CLAY(CLAY_ID("ZCBtnRestore"), { .layout = { .sizing = { CLAY_SIZING_FIXED(116), CLAY_SIZING_FIXED(28) } } }) {}
            CLAY(CLAY_ID("ZCBtnLaunch"), { .layout = { .sizing = { CLAY_SIZING_FIXED(108), CLAY_SIZING_FIXED(28) } } }) {}
            CLAY(CLAY_ID("ZCBtnPatch"), { .layout = { .sizing = { CLAY_SIZING_FIXED(142), CLAY_SIZING_FIXED(28) } } }) {}
        }
        } // end ZCContent
    } // end ZCRoot
    Clay_EndLayout(0);

    // =========================================================================
    // 3. Extract Computed Layout Rectangles directly from Clay
    // =========================================================================
    s_rc_toolbar = zc_get_clay_rect(CLAY_ID("ZCToolbar"));
    s_rc_seg_patch_only = zc_get_clay_rect(CLAY_ID("ZCSegPatchOnly"));
    s_rc_seg_full_game = zc_get_clay_rect(CLAY_ID("ZCSegFullGame"));
    RECT rc_tb_hint = zc_get_clay_rect(CLAY_ID("ZCToolbarHint"));

    RECT rc_header = zc_get_clay_rect(CLAY_ID("ZCHeader"));
    RECT rc_hdr_title = zc_get_clay_rect(CLAY_ID("ZCHdrTitle"));
    RECT rc_ver = zc_get_clay_rect(CLAY_ID("ZCVerBadge"));
    RECT rc_hdr_sub = zc_get_clay_rect(CLAY_ID("ZCHdrSubtitle"));
    (void)rc_header;
    s_rc_btn_theme = (RECT){ 0, 0, 0, 0 };
    RECT rc_card_config = zc_get_clay_rect(CLAY_ID("ZCCardConfig"));

    RECT rc_lbl_folder = zc_get_clay_rect(CLAY_ID("ZCLblFolder"));
    s_rc_input_dir = zc_get_clay_rect(CLAY_ID("ZCInputDir"));
    s_rc_btn_browse = zc_get_clay_rect(CLAY_ID("ZCBtnBrowse"));
    s_rc_badge_status = zc_get_clay_rect(CLAY_ID("ZCBadgeStatus"));

    RECT rc_lbl_res = zc_get_clay_rect(CLAY_ID("ZCLblRes"));
    s_rc_combo_res = zc_get_clay_rect(CLAY_ID("ZCComboRes"));
    s_rc_input_w = zc_get_clay_rect(CLAY_ID("ZCInputW"));
    s_rc_lbl_x = zc_get_clay_rect(CLAY_ID("ZCLblX"));
    s_rc_input_h = zc_get_clay_rect(CLAY_ID("ZCInputH"));

    RECT rc_lbl_spheres = zc_get_clay_rect(CLAY_ID("ZCLblSpheres"));
    s_rc_combo_spheres = zc_get_clay_rect(CLAY_ID("ZCComboSpheres"));

    RECT rc_lbl_comp = zc_get_clay_rect(CLAY_ID("ZCLblComp"));
    RECT rc_legend_area = zc_get_clay_rect(CLAY_ID("ZCLegendArea"));
    s_rc_btn_comp_check_all = zc_get_clay_rect(CLAY_ID("ZCBtnCompCheckAll"));
    s_rc_btn_comp_desel_all = zc_get_clay_rect(CLAY_ID("ZCBtnCompDeselAll"));
    s_rc_comp_box = zc_get_clay_rect(CLAY_ID("ZCCompBox"));
    s_rc_comp_tooltip = zc_get_clay_rect(CLAY_ID("ZCCompTooltip"));

    s_rc_log_card = zc_get_clay_rect(CLAY_ID("ZCCardConsole"));
    RECT rc_console_box = zc_get_clay_rect(CLAY_ID("ZCConsoleBox"));

    RECT rc_status_area = zc_get_clay_rect(CLAY_ID("ZCStatusArea"));
    s_rc_btn_restore = zc_get_clay_rect(CLAY_ID("ZCBtnRestore"));
    s_rc_btn_launch = zc_get_clay_rect(CLAY_ID("ZCBtnLaunch"));
    s_rc_btn_patch = zc_get_clay_rect(CLAY_ID("ZCBtnPatch"));

    // =========================================================================
    // 3b. Render Sub-Toolbar Strip & Segmented Switch (Exact ZuPather Parity)
    // =========================================================================
    HBRUSH br_tb = CreateSolidBrush(th->bar_bg);
    FillRect(mem, &s_rc_toolbar, br_tb);
    DeleteObject(br_tb);
    SetBkMode(mem, TRANSPARENT);

    // Sub-Toolbar Bottom Border (y=39)
    HPEN pen_sep = CreatePen(PS_SOLID, 1, th->bar_border);
    HPEN old_sep_pen = (HPEN)SelectObject(mem, pen_sep);
    MoveToEx(mem, 0, s_rc_toolbar.bottom - 1, NULL);
    LineTo(mem, w, s_rc_toolbar.bottom - 1);
    SelectObject(mem, old_sep_pen);
    DeleteObject(pen_sep);

    // Segmented Switch Tabs (Patch-Only | Full-Game)
    bool is_patch_active = !g_ui_state.full_game_mode;
    bool is_full_active  = g_ui_state.full_game_mode;
    bool is_hov_patch = pt_in_rc(&s_rc_seg_patch_only, g_ui_state.mouse_x, g_ui_state.mouse_y);
    bool is_hov_full  = pt_in_rc(&s_rc_seg_full_game, g_ui_state.mouse_x, g_ui_state.mouse_y);

    RECT rc_group = { s_rc_seg_patch_only.left, s_rc_seg_patch_only.top, s_rc_seg_full_game.right, s_rc_seg_full_game.bottom };

    draw_zupather_segment(mem, &s_rc_seg_patch_only, "Patch-Only", is_patch_active, is_hov_patch, th, is_dark, g_ui_state.font_primary_regular);
    draw_zupather_segment(mem, &s_rc_seg_full_game, "Full-Game", is_full_active, is_hov_full, th, is_dark, g_ui_state.font_primary_regular);

    // 1px border around the inactive tab only (preserves clean active accent tab)
    HPEN div_pen = CreatePen(PS_SOLID, 1, th->btn_border);
    HPEN old_div = (HPEN)SelectObject(mem, div_pen);

    if (is_patch_active) {
        // Full-Game tab is inactive: draw top, right, and bottom border (flush at bottom - 1)
        MoveToEx(mem, s_rc_seg_full_game.left, s_rc_seg_full_game.top, NULL);
        LineTo(mem, s_rc_seg_full_game.right, s_rc_seg_full_game.top);
        MoveToEx(mem, s_rc_seg_full_game.right - 1, s_rc_seg_full_game.top, NULL);
        LineTo(mem, s_rc_seg_full_game.right - 1, s_rc_seg_full_game.bottom);
        MoveToEx(mem, s_rc_seg_full_game.left, s_rc_seg_full_game.bottom - 1, NULL);
        LineTo(mem, s_rc_seg_full_game.right, s_rc_seg_full_game.bottom - 1);
    } else {
        // Patch-Only tab is inactive: draw top, left, and bottom border (flush at bottom - 1)
        MoveToEx(mem, s_rc_seg_patch_only.left, s_rc_seg_patch_only.top, NULL);
        LineTo(mem, s_rc_seg_patch_only.right, s_rc_seg_patch_only.top);
        MoveToEx(mem, s_rc_seg_patch_only.left, s_rc_seg_patch_only.top, NULL);
        LineTo(mem, s_rc_seg_patch_only.left, s_rc_seg_patch_only.bottom);
        MoveToEx(mem, s_rc_seg_patch_only.left, s_rc_seg_patch_only.bottom - 1, NULL);
        LineTo(mem, s_rc_seg_patch_only.right, s_rc_seg_patch_only.bottom - 1);
    }

    SelectObject(mem, old_div);
    DeleteObject(div_pen);

    // Sub-Toolbar Status Hint (guaranteed safe margin, zero overlap)
    if (w >= 650 && rc_tb_hint.right > rc_tb_hint.left) {
        SelectObject(mem, g_ui_state.font_primary_regular);
        SetTextColor(mem, th->text_dim);
        const char *tb_hint_txt = g_ui_state.full_game_mode
            ? "Full-Game: Standard 1200x675 experience with bundled Compleluxe assets"
            : "Patch-Only: Freely customize resolutions, ball spheres, and select individual patch components";
        DrawTextA(mem, tb_hint_txt, -1, &rc_tb_hint, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }

    // =========================================================================
    // 4. Render Header
    // =========================================================================
    SetBkMode(mem, TRANSPARENT);
    SelectObject(mem, g_ui_state.font_title_bold);
    SetTextColor(mem, th->text_primary);
    DrawTextA(mem, hdr_title_text, -1, &rc_hdr_title, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    HBRUSH br_ver = CreateSolidBrush(is_dark ? RGB(45, 52, 65) : RGB(218, 224, 235));
    HPEN pen_ver = CreatePen(PS_SOLID, 1, th->card_border);
    HBRUSH old_br = (HBRUSH)SelectObject(mem, br_ver);
    HPEN old_pen = (HPEN)SelectObject(mem, pen_ver);
    RoundRect(mem, rc_ver.left, rc_ver.top, rc_ver.right, rc_ver.bottom, 4, 4);
    SelectObject(mem, old_br);
    SelectObject(mem, old_pen);
    DeleteObject(br_ver);
    DeleteObject(pen_ver);
    SelectObject(mem, g_ui_state.font_mono_bold);
    SetTextColor(mem, th->text_accent_blue);
    DrawTextA(mem, ZC_APP_VERSION_STR, -1, &rc_ver, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    // Subtitle (Unified General Identity)
    SelectObject(mem, g_ui_state.font_primary_regular);
    SetTextColor(mem, th->text_secondary);
    const char *sub_text = "Zuma Deluxe Modding & Expansion Patcher";
    DrawTextA(mem, sub_text, -1, &rc_hdr_sub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    // =========================================================================
    // 5. Render Card 1: PATCH CONFIGURATION
    // =========================================================================
    draw_zupather_card(mem, rc_card_config.left, rc_card_config.top,
                       rc_card_config.right - rc_card_config.left,
                       rc_card_config.bottom - rc_card_config.top,
                       "PATCH CONFIGURATION", th, is_dark);

    // Row 1: Game Folder
    SelectObject(mem, g_ui_state.font_primary_regular);
    SetTextColor(mem, th->text_secondary);
    DrawTextA(mem, "Game Folder:", -1, &rc_lbl_folder, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    bool dir_hov = pt_in_rc(&s_rc_input_dir, g_ui_state.mouse_x, g_ui_state.mouse_y);
    HBRUSH br_dbox = CreateSolidBrush(is_dark ? RGB(20, 22, 27) : RGB(244, 247, 252));
    HPEN pen_dbox = CreatePen(PS_SOLID, 1, dir_hov ? th->text_accent_blue : th->btn_border);
    old_br = (HBRUSH)SelectObject(mem, br_dbox);
    old_pen = (HPEN)SelectObject(mem, pen_dbox);
    RoundRect(mem, s_rc_input_dir.left, s_rc_input_dir.top, s_rc_input_dir.right, s_rc_input_dir.bottom, 4, 4);
    SelectObject(mem, old_br);
    SelectObject(mem, old_pen);
    DeleteObject(br_dbox);
    DeleteObject(pen_dbox);

    RECT rc_dir_text = { s_rc_input_dir.left + 8, s_rc_input_dir.top, s_rc_input_dir.right - 8, s_rc_input_dir.bottom };
    SelectObject(mem, g_ui_state.font_mono_regular);
    SetTextColor(mem, g_ui_state.zuma_dir[0] ? th->text_primary : th->text_dim);
    DrawTextA(mem, g_ui_state.zuma_dir[0] ? g_ui_state.zuma_dir : "(Click to enter path or click Browse...)", -1, &rc_dir_text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);

    draw_zupather_button(mem, &s_rc_btn_browse, "Browse...", false,
                         pt_in_rc(&s_rc_btn_browse, g_ui_state.mouse_x, g_ui_state.mouse_y) && g_ui_state.mouse_down,
                         pt_in_rc(&s_rc_btn_browse, g_ui_state.mouse_x, g_ui_state.mouse_y), false, th, g_ui_state.font_primary_regular);

    COLORREF badge_col = g_ui_state.is_valid_dir ? (g_ui_state.is_patched ? th->text_accent_blue : th->text_accent_green) : th->text_accent_red;
    HBRUSH br_sbadge = CreateSolidBrush(badge_col);
    HPEN pen_sbadge = CreatePen(PS_SOLID, 1, badge_col);
    old_br = (HBRUSH)SelectObject(mem, br_sbadge);
    old_pen = (HPEN)SelectObject(mem, pen_sbadge);
    RoundRect(mem, s_rc_badge_status.left, s_rc_badge_status.top, s_rc_badge_status.right, s_rc_badge_status.bottom, 4, 4);
    SelectObject(mem, old_br);
    SelectObject(mem, old_pen);
    DeleteObject(br_sbadge);
    DeleteObject(pen_sbadge);

    COLORREF badge_txt_col = g_ui_state.is_valid_dir ? (is_dark ? RGB(12, 15, 20) : RGB(255, 255, 255)) : RGB(255, 255, 255);
    SetTextColor(mem, badge_txt_col);
    SelectObject(mem, g_ui_state.font_primary_bold);
    const char *status_str = g_ui_state.is_valid_dir ? (g_ui_state.is_patched ? "PATCHED" : "READY") : "INVALID";
    DrawTextA(mem, status_str, -1, &s_rc_badge_status, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Row 2: Resolution (ZuPather Dropdown Combobox + Slim Inline W x H Inputs)
    SelectObject(mem, g_ui_state.font_primary_regular);
    SetTextColor(mem, th->text_secondary);
    DrawTextA(mem, "Resolution:", -1, &rc_lbl_res, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    bool is_locked_mode = g_ui_state.full_game_mode;

    char res_display_str[128];
    if (is_locked_mode) {
        snprintf(res_display_str, sizeof(res_display_str), "1200x675 - Zuma Compleluxe (16:9 HD) [Locked]");
    } else {
        if (g_ui_state.res_preset == ZC_RES_PRESET_640x480) {
            snprintf(res_display_str, sizeof(res_display_str), "1. Vanilla Default (640x480) [Default]");
        } else if (g_ui_state.res_preset == ZC_RES_PRESET_1200x675) {
            snprintf(res_display_str, sizeof(res_display_str), "2. Zuma Compleluxe Standard (1200x675)");
        } else {
            snprintf(res_display_str, sizeof(res_display_str), "3. Custom Resolution (%d x %d)", g_ui_state.custom_w, g_ui_state.custom_h);
        }
    }
    bool is_hov_res = pt_in_rc(&s_rc_combo_res, g_ui_state.mouse_x, g_ui_state.mouse_y) && !is_locked_mode;
    draw_zupather_combobox(mem, s_rc_combo_res, res_display_str, is_dark, (!is_locked_mode && g_ui_state.open_dropdown == ZC_DROPDOWN_RES), is_hov_res, is_locked_mode);

    draw_zupather_num_input(mem, s_rc_input_w, g_ui_state.custom_w, g_ui_state.editing_custom_w, g_ui_state.edit_buf, is_dark, th, is_locked_mode);

    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, is_locked_mode ? th->text_dim : th->text_secondary);
    SelectObject(mem, g_ui_state.font_primary_regular);
    DrawTextA(mem, "x", -1, &s_rc_lbl_x, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    draw_zupather_num_input(mem, s_rc_input_h, g_ui_state.custom_h, g_ui_state.editing_custom_h, g_ui_state.edit_buf, is_dark, th, is_locked_mode);

    // Row 3: Ball Spheres (ZuPather Dropdown Combobox + Engine Status Badge)
    SelectObject(mem, g_ui_state.font_primary_regular);
    SetTextColor(mem, th->text_secondary);
    DrawTextA(mem, "Ball Spheres:", -1, &rc_lbl_spheres, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    const char *sph_display_str = "Zuma Compleluxe Standard Assets [Locked]";
    bool is_single_choice_sph = true;
    if (!is_locked_mode) {
        sph_display_str = g_ui_state.official_spheres ?
            "1. Official Handcrafted Extra Spheres (High Quality GIF) [Default]" :
            "2. Legacy Algorithmic Color Transformation (Palette LUT GIF)";
        is_single_choice_sph = false;
    }
    bool is_hov_sph = pt_in_rc(&s_rc_combo_spheres, g_ui_state.mouse_x, g_ui_state.mouse_y) && !is_single_choice_sph;
    draw_zupather_combobox(mem, s_rc_combo_spheres, sph_display_str, is_dark, (!is_single_choice_sph && g_ui_state.open_dropdown == ZC_DROPDOWN_SPHERES), is_hov_sph, is_single_choice_sph);

    // Row 4: Components Header & Legend & Actions
    SelectObject(mem, g_ui_state.font_primary_regular);
    SetTextColor(mem, th->text_secondary);
    DrawTextA(mem, "Patch Components:", -1, &rc_lbl_comp, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Legend Badges (clipped cleanly so they never overlap Check All / Deselect All)
    int leg_x = rc_legend_area.left;
    int leg_y = rc_legend_area.top + (rc_legend_area.bottom - rc_legend_area.top) / 2 - 4;
    int leg_clip_dc = SaveDC(mem);
    IntersectClipRect(mem, rc_legend_area.left, rc_legend_area.top, rc_legend_area.right - 2, rc_legend_area.bottom);
    SelectObject(mem, g_ui_state.font_mono_regular);

    #define DRAW_LEGEND_ITEM(col, txt, is_dash) do { \
        SIZE sz = {0}; \
        GetTextExtentPoint32A(mem, txt, (int)strlen(txt), &sz); \
        if (leg_x + 11 + sz.cx <= rc_legend_area.right + 12) { \
            if (is_dash) { \
                HPEN pen_d = CreatePen(PS_SOLID, 2, col); \
                HPEN old_pd = (HPEN)SelectObject(mem, pen_d); \
                MoveToEx(mem, leg_x, leg_y + 4, NULL); \
                LineTo(mem, leg_x + 8, leg_y + 4); \
                SelectObject(mem, old_pd); \
                DeleteObject(pen_d); \
            } else { \
                HBRUSH br_l = CreateSolidBrush(col); \
                HPEN pen_l = CreatePen(PS_SOLID, 1, col); \
                HBRUSH ob_l = (HBRUSH)SelectObject(mem, br_l); \
                HPEN op_l = (HPEN)SelectObject(mem, pen_l); \
                RoundRect(mem, leg_x, leg_y, leg_x + 8, leg_y + 8, 2, 2); \
                SelectObject(mem, ob_l); \
                SelectObject(mem, op_l); \
                DeleteObject(br_l); \
                DeleteObject(pen_l); \
            } \
            RECT rc_lt = { leg_x + 11, rc_legend_area.top, rc_legend_area.right, rc_legend_area.bottom }; \
            SetTextColor(mem, th->text_dim); \
            DrawTextA(mem, txt, -1, &rc_lt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX); \
            leg_x += sz.cx + 15; \
        } \
    } while(0)

    DRAW_LEGEND_ITEM(zc_get_comp_color(ZC_COMP_TYPE_CORE, false, is_dark), "Core", false);
    DRAW_LEGEND_ITEM(zc_get_comp_color(ZC_COMP_TYPE_DEPENDENT_CRITICAL, false, is_dark), "Dependent", false);
    DRAW_LEGEND_ITEM(zc_get_comp_color(ZC_COMP_TYPE_DEPENDENT_VISUAL, false, is_dark), "Companion", false);
    DRAW_LEGEND_ITEM(zc_get_comp_color(ZC_COMP_TYPE_OPTIONAL, false, is_dark), "Optional", false);
    if (g_ui_state.is_lite) {
        DRAW_LEGEND_ITEM(zc_get_comp_color(ZC_COMP_TYPE_OPTIONAL, true, is_dark), "Omitted", true);
    }
    #undef DRAW_LEGEND_ITEM
    RestoreDC(mem, leg_clip_dc);

    draw_zupather_button(mem, &s_rc_btn_comp_check_all, "Check All", false,
                         pt_in_rc(&s_rc_btn_comp_check_all, g_ui_state.mouse_x, g_ui_state.mouse_y) && g_ui_state.mouse_down,
                         pt_in_rc(&s_rc_btn_comp_check_all, g_ui_state.mouse_x, g_ui_state.mouse_y), is_locked_mode, th, g_ui_state.font_primary_regular);
    draw_zupather_button(mem, &s_rc_btn_comp_desel_all, "Deselect All", false,
                         pt_in_rc(&s_rc_btn_comp_desel_all, g_ui_state.mouse_x, g_ui_state.mouse_y) && g_ui_state.mouse_down,
                         pt_in_rc(&s_rc_btn_comp_desel_all, g_ui_state.mouse_x, g_ui_state.mouse_y), is_locked_mode, th, g_ui_state.font_primary_regular);

    // Row 5: Checklist Box (s_rc_comp_box) & Scrollbar
    HBRUSH br_cbox_bg = CreateSolidBrush(is_dark ? RGB(18, 20, 25) : RGB(244, 246, 250));
    HPEN pen_cbox_b = CreatePen(PS_SOLID, 1, is_dark ? RGB(42, 48, 60) : RGB(218, 222, 230));
    old_br = (HBRUSH)SelectObject(mem, br_cbox_bg);
    old_pen = (HPEN)SelectObject(mem, pen_cbox_b);
    RoundRect(mem, s_rc_comp_box.left, s_rc_comp_box.top, s_rc_comp_box.right, s_rc_comp_box.bottom, 4, 4);
    SelectObject(mem, old_br);
    SelectObject(mem, old_pen);
    DeleteObject(br_cbox_bg);
    DeleteObject(pen_cbox_b);

    int box_inner_w = (s_rc_comp_box.right - s_rc_comp_box.left) - 14;
    int item_h = 20;
    int total_content_h = zc_comp_get_total_content_h();
    int box_h = s_rc_comp_box.bottom - s_rc_comp_box.top;
    int max_comp_scroll = zc_comp_get_max_scroll();
    if (g_ui_state.comp_scroll_y > max_comp_scroll) g_ui_state.comp_scroll_y = max_comp_scroll;
    if (g_ui_state.comp_scroll_y < 0) g_ui_state.comp_scroll_y = 0;

    int cur_y = s_rc_comp_box.top + 2 - g_ui_state.comp_scroll_y;
    for (int c = 0; c < ZC_COMP_CAT_COUNT; ++c) {
        s_rc_comp_cat_headers[c] = (RECT){ s_rc_comp_box.left + 2, cur_y, s_rc_comp_box.left + 2 + box_inner_w, cur_y + item_h };
        s_rc_comp_cat_all[c]    = (RECT){ s_rc_comp_cat_headers[c].right - 68, cur_y + 1, s_rc_comp_cat_headers[c].right - 36, cur_y + item_h - 1 };
        s_rc_comp_cat_none[c]   = (RECT){ s_rc_comp_cat_headers[c].right - 32, cur_y + 1, s_rc_comp_cat_headers[c].right - 4, cur_y + item_h - 1 };
        cur_y += item_h;

        int cat_idxs[ZC_COMP_COUNT];
        int cat_cnt = zc_collect_cat_indices(s_comp_cats[c].cat_id, cat_idxs);
        for (int k = 0; k < cat_cnt; ++k) {
            int i = cat_idxs[k];
            s_rc_comp_items[i] = (RECT){ s_rc_comp_box.left + 2, cur_y, s_rc_comp_box.left + 2 + box_inner_w, cur_y + item_h };
            cur_y += item_h;
        }
    }

    // Clip rendering inside s_rc_comp_box
    HRGN rgn_clip = CreateRectRgn(s_rc_comp_box.left + 1, s_rc_comp_box.top + 1, s_rc_comp_box.right - 12, s_rc_comp_box.bottom - 1);
    SelectClipRgn(mem, rgn_clip);

    for (int c = 0; c < ZC_COMP_CAT_COUNT; ++c) {
        RECT r_cat = s_rc_comp_cat_headers[c];
        int cat_id = s_comp_cats[c].cat_id;
        if (r_cat.bottom > s_rc_comp_box.top && r_cat.top < s_rc_comp_box.bottom) {
            FillRect(mem, &r_cat, zc_cached_brush(is_dark ? RGB(28, 32, 42) : RGB(228, 233, 242)));

            bool is_cat3_omitted = (cat_id == 3 && g_ui_state.custom_w == 640 && g_ui_state.custom_h == 480);
            const char *cat_title = s_comp_cats[c].title;
            char cat_title_buf[128];
            if (is_cat3_omitted) {
                snprintf(cat_title_buf, sizeof(cat_title_buf),
                         "imagescustomres/ (Omitted - native images/ already match 640x480)");
                cat_title = cat_title_buf;
            }

            RECT rc_txt = { r_cat.left + 8, r_cat.top, s_rc_comp_cat_all[c].left - 4, r_cat.bottom };
            SelectObject(mem, g_ui_state.font_primary_bold);
            SetTextColor(mem, (is_locked_mode || is_cat3_omitted) ? th->text_dim : th->text_accent_blue);
            DrawTextA(mem, cat_title, -1, &rc_txt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            bool cat_btn_locked = is_locked_mode || is_cat3_omitted;
            bool all_hov = pt_in_rc(&s_rc_comp_cat_all[c], g_ui_state.mouse_x, g_ui_state.mouse_y) && pt_in_rc(&s_rc_comp_box, g_ui_state.mouse_x, g_ui_state.mouse_y);
            bool none_hov = pt_in_rc(&s_rc_comp_cat_none[c], g_ui_state.mouse_x, g_ui_state.mouse_y) && pt_in_rc(&s_rc_comp_box, g_ui_state.mouse_x, g_ui_state.mouse_y);
            draw_zupather_button(mem, &s_rc_comp_cat_all[c], "All", false, all_hov && g_ui_state.mouse_down && !cat_btn_locked, all_hov && !cat_btn_locked, cat_btn_locked, th, g_ui_state.font_mono_regular);
            draw_zupather_button(mem, &s_rc_comp_cat_none[c], "None", false, none_hov && g_ui_state.mouse_down && !cat_btn_locked, none_hov && !cat_btn_locked, cat_btn_locked, th, g_ui_state.font_mono_regular);
        }

        int cat_idxs[ZC_COMP_COUNT];
        int cat_cnt = zc_collect_cat_indices(cat_id, cat_idxs);
        for (int k = 0; k < cat_cnt; ++k) {
            int i = cat_idxs[k];
            RECT r_item = s_rc_comp_items[i];
            if (r_item.bottom <= s_rc_comp_box.top || r_item.top >= s_rc_comp_box.bottom) continue;

            bool is_hov = pt_in_rc(&r_item, g_ui_state.mouse_x, g_ui_state.mouse_y) && pt_in_rc(&s_rc_comp_box, g_ui_state.mouse_x, g_ui_state.mouse_y);
            if (is_hov) {
                FillRect(mem, &r_item, zc_cached_brush(is_dark ? RGB(32, 37, 48) : RGB(232, 237, 246)));
            }

            bool is_omitted = zc_ui_is_comp_omitted(i);
            bool is_omitted_640 = (g_ui_state.custom_w == 640 && g_ui_state.custom_h == 480 && g_comp_metas[i].category == 3);
            bool is_omitted_lite = (g_ui_state.is_lite && g_comp_metas[i].omitted_in_lite);
            bool is_chk = g_ui_state.comp_checked[i];
            bool is_locked = g_ui_state.full_game_mode;

            COLORREF accent_col = zc_get_comp_color(g_comp_metas[i].type, is_omitted, is_dark);

            if (is_locked) {
                // 50% opacity dimming for locked Full-Game mode (ZuPather Parity)
                accent_col = is_dark ? RGB(GetRValue(accent_col)/2, GetGValue(accent_col)/2, GetBValue(accent_col)/2)
                                     : RGB(128 + GetRValue(accent_col)/2, 128 + GetGValue(accent_col)/2, 128 + GetBValue(accent_col)/2);
            }

            // Checkbox rect: 13x13 at left+8, top+3
            RECT rc_cb = { r_item.left + 8, r_item.top + 3, r_item.left + 21, r_item.top + 16 };
            COLORREF cb_bg;
            if (is_omitted) {
                cb_bg = is_dark ? RGB(26, 29, 36) : RGB(230, 233, 238);
            } else if (is_locked) {
                cb_bg = is_dark ? RGB(26, 30, 38) : RGB(232, 236, 242);
            } else if (is_chk) {
                cb_bg = accent_col;
            } else {
                cb_bg = is_dark ? RGB(20, 23, 30) : RGB(255, 255, 255);
            }

            COLORREF cb_border = (is_omitted || is_locked)
                ? (is_dark ? RGB(55, 62, 75) : RGB(175, 182, 192))
                : accent_col;

            HBRUSH br_cb = zc_cached_brush(cb_bg);
            HPEN pen_cb = zc_cached_pen(1, cb_border);
            HBRUSH old_br_cb = (HBRUSH)SelectObject(mem, br_cb);
            HPEN old_pen_cb = (HPEN)SelectObject(mem, pen_cb);
            RoundRect(mem, rc_cb.left, rc_cb.top, rc_cb.right, rc_cb.bottom, 3, 3);
            SelectObject(mem, old_br_cb);
            SelectObject(mem, old_pen_cb);

            if (is_omitted) {
                // 50% opacity horizontal dash '-'
                HPEN pen_dash = zc_cached_pen(2, accent_col);
                HPEN old_pd = (HPEN)SelectObject(mem, pen_dash);
                MoveToEx(mem, rc_cb.left + 3, rc_cb.top + 6, NULL);
                LineTo(mem, rc_cb.right - 3, rc_cb.top + 6);
                SelectObject(mem, old_pd);
            } else if (is_chk) {
                // Checkmark (dimmed if locked)
                COLORREF chk_col = is_locked ? (is_dark ? RGB(110, 120, 136) : RGB(150, 158, 170)) : RGB(255, 255, 255);
                HPEN pen_chk = zc_cached_pen(2, chk_col);
                HPEN old_pc = (HPEN)SelectObject(mem, pen_chk);
                MoveToEx(mem, rc_cb.left + 3, rc_cb.top + 6, NULL);
                LineTo(mem, rc_cb.left + 5, rc_cb.top + 9);
                LineTo(mem, rc_cb.right - 3, rc_cb.top + 3);
                SelectObject(mem, old_pc);
            }

            // Component Title Label
            RECT rc_lbl = { rc_cb.right + 8, r_item.top, r_item.right - 146, r_item.bottom };
            SelectObject(mem, g_ui_state.font_primary_regular);
            COLORREF txt_col = (is_omitted || is_locked) ? th->text_dim : th->text_primary;
            SetTextColor(mem, txt_col);
            DrawTextA(mem, g_comp_metas[i].name, -1, &rc_lbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            // Badge / Target Dir on Right
            RECT rc_tag = { r_item.right - 140, r_item.top, r_item.right - 6, r_item.bottom };
            SelectObject(mem, g_ui_state.font_mono_regular);
            SetTextColor(mem, th->text_dim);
            if (is_omitted_640) {
                DrawTextA(mem, "[Omitted (640x480)]", -1, &rc_tag, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            } else if (is_omitted_lite) {
                DrawTextA(mem, "[Omitted in Lite]", -1, &rc_tag, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            } else {
                DrawTextA(mem, g_comp_metas[i].cat_name, -1, &rc_tag, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            }
        }
    }

    SelectClipRgn(mem, NULL);
    DeleteObject(rgn_clip);

    // Scrollbar Track & Thumb
    int ctrack_x = s_rc_comp_box.right - 10;
    int ctrack_y = s_rc_comp_box.top + 3;
    int ctrack_w = 6;
    int ctrack_h = s_rc_comp_box.bottom - s_rc_comp_box.top - 6;
    s_rc_comp_scroll_track = (RECT){ ctrack_x, ctrack_y, ctrack_x + ctrack_w, ctrack_y + ctrack_h };

    HBRUSH br_ctr = CreateSolidBrush(is_dark ? RGB(25, 28, 35) : RGB(232, 236, 242));
    FillRect(mem, &s_rc_comp_scroll_track, br_ctr);
    DeleteObject(br_ctr);

    if (total_content_h > (box_h - 4) && ctrack_h > 24) {
        float ratio = (float)(box_h - 4) / (float)total_content_h;
        int thumb_h = (int)(ctrack_h * ratio);
        if (thumb_h < 20) thumb_h = 20;
        if (thumb_h > ctrack_h) thumb_h = ctrack_h;

        int thumb_y = ctrack_y;
        if (max_comp_scroll > 0) {
            thumb_y += (int)((float)g_ui_state.comp_scroll_y / (float)max_comp_scroll * (ctrack_h - thumb_h));
        }
        if (thumb_y < ctrack_y) thumb_y = ctrack_y;
        if (thumb_y > ctrack_y + ctrack_h - thumb_h) thumb_y = ctrack_y + ctrack_h - thumb_h;

        s_rc_comp_scroll_thumb = (RECT){ ctrack_x, thumb_y, ctrack_x + ctrack_w, thumb_y + thumb_h };
        bool is_hov_ct = pt_in_rc(&s_rc_comp_scroll_thumb, g_ui_state.mouse_x, g_ui_state.mouse_y);
        COLORREF thumb_col = is_hov_ct ? (is_dark ? RGB(95, 105, 125) : RGB(140, 148, 160)) : (is_dark ? RGB(65, 75, 90) : RGB(175, 182, 195));
        HBRUSH br_cth = CreateSolidBrush(thumb_col);
        HPEN null_p = (HPEN)GetStockObject(NULL_PEN);
        HBRUSH old_b = (HBRUSH)SelectObject(mem, br_cth);
        HPEN old_p = (HPEN)SelectObject(mem, null_p);
        RoundRect(mem, s_rc_comp_scroll_thumb.left, s_rc_comp_scroll_thumb.top, s_rc_comp_scroll_thumb.right, s_rc_comp_scroll_thumb.bottom, 4, 4);
        SelectObject(mem, old_b);
        SelectObject(mem, old_p);
        DeleteObject(br_cth);
    } else {
        s_rc_comp_scroll_thumb = (RECT){ 0, 0, 0, 0 };
    }

    // Row 6: Live Tooltip / Dependency Info Bar (s_rc_comp_tooltip)
    HBRUSH br_tt = CreateSolidBrush(is_dark ? RGB(16, 18, 23) : RGB(236, 240, 246));
    HPEN pen_tt = CreatePen(PS_SOLID, 1, th->card_border);
    old_br = (HBRUSH)SelectObject(mem, br_tt);
    old_pen = (HPEN)SelectObject(mem, pen_tt);
    RoundRect(mem, s_rc_comp_tooltip.left, s_rc_comp_tooltip.top, s_rc_comp_tooltip.right, s_rc_comp_tooltip.bottom, 4, 4);
    SelectObject(mem, old_br);
    SelectObject(mem, old_pen);
    DeleteObject(br_tt);
    DeleteObject(pen_tt);

    COLORREF dot_col = th->text_dim;
    const char *tt_text = "Hover over any component for dependency requirements and safety advice.";

    if (g_ui_state.full_game_mode) {
        dot_col = th->text_accent_blue;
        tt_text = "Full-Game Mode Active: Standard Compleluxe configuration with bundled assets is locked.";
    } else if (g_ui_state.comp_hovered_idx >= 0 && g_ui_state.comp_hovered_idx < ZC_COMP_COUNT) {
        int idx = g_ui_state.comp_hovered_idx;
        bool is_omitted = zc_ui_is_comp_omitted(idx);
        bool is_omitted_640 = (g_ui_state.custom_w == 640 && g_ui_state.custom_h == 480 && g_comp_metas[idx].category == 3);
        dot_col = zc_get_comp_color(g_comp_metas[idx].type, is_omitted, is_dark);
        if (is_omitted_640) {
            tt_text = "Omitted for 640x480 - imagescustomres/ is not needed because native images/ already match 640x480.";
        } else {
            tt_text = g_comp_metas[idx].tooltip;
        }
    }

    int dot_x = s_rc_comp_tooltip.left + 8;
    int dot_y = s_rc_comp_tooltip.top + (s_rc_comp_tooltip.bottom - s_rc_comp_tooltip.top) / 2 - 3;
    HBRUSH br_dot = CreateSolidBrush(dot_col);
    HPEN pen_dot = CreatePen(PS_SOLID, 1, dot_col);
    old_br = (HBRUSH)SelectObject(mem, br_dot);
    old_pen = (HPEN)SelectObject(mem, pen_dot);
    RoundRect(mem, dot_x, dot_y, dot_x + 7, dot_y + 7, 2, 2);
    SelectObject(mem, old_br);
    SelectObject(mem, old_pen);
    DeleteObject(br_dot);
    DeleteObject(pen_dot);

    RECT rc_tt_text = { dot_x + 12, s_rc_comp_tooltip.top, s_rc_comp_tooltip.right - 8, s_rc_comp_tooltip.bottom };
    SelectObject(mem, g_ui_state.font_primary_regular);
    SetTextColor(mem, (g_ui_state.full_game_mode ? th->text_accent_blue : (g_ui_state.comp_hovered_idx >= 0 ? th->text_primary : th->text_dim)));
    DrawTextA(mem, tt_text, -1, &rc_tt_text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    // =========================================================================
    // 6. Render Card 2: DIAGNOSTIC CONSOLE
    // =========================================================================
    draw_zupather_card(mem, s_rc_log_card.left, s_rc_log_card.top,
                       s_rc_log_card.right - s_rc_log_card.left,
                       s_rc_log_card.bottom - s_rc_log_card.top,
                       "DIAGNOSTIC CONSOLE", th, is_dark);

    // Diagnostic Console Header Action Buttons (Copy & Clear)
    {
        if (s_log_copy_feedback_active && (int32_t)(GetTickCount() - s_log_copy_feedback_until) >= 0) {
            s_log_copy_feedback_active = false;
        }
        int btn_top = s_rc_log_card.top + 5;
        int btn_bot = s_rc_log_card.top + 24;
        int clear_w = 50;
        int copy_w  = s_log_copy_feedback_active ? 60 : 50;
        s_rc_btn_log_clear = (RECT){ s_rc_log_card.right - 12 - clear_w, btn_top, s_rc_log_card.right - 12, btn_bot };
        s_rc_btn_log_copy  = (RECT){ s_rc_btn_log_clear.left - 6 - copy_w, btn_top, s_rc_btn_log_clear.left - 6, btn_bot };
        bool log_empty = (g_ui_state.log_count <= 0);
        bool hov_copy  = pt_in_rc(&s_rc_btn_log_copy, g_ui_state.mouse_x, g_ui_state.mouse_y) && !log_empty;
        bool hov_clear = pt_in_rc(&s_rc_btn_log_clear, g_ui_state.mouse_x, g_ui_state.mouse_y) && !log_empty;
        draw_zupather_button(mem, &s_rc_btn_log_copy, s_log_copy_feedback_active ? "Copied!" : "Copy", false,
                             hov_copy && g_ui_state.mouse_down, hov_copy, log_empty, th, g_ui_state.font_primary_regular);
        draw_zupather_button(mem, &s_rc_btn_log_clear, "Clear", false,
                             hov_clear && g_ui_state.mouse_down, hov_clear, log_empty, th, g_ui_state.font_primary_regular);
    }

    // Inset Terminal Box
    HBRUSH br_cbox = CreateSolidBrush(is_dark ? RGB(18, 20, 25) : RGB(244, 246, 250));
    HPEN pen_cbox = CreatePen(PS_SOLID, 1, is_dark ? RGB(42, 48, 60) : RGB(218, 222, 230));
    old_br = (HBRUSH)SelectObject(mem, br_cbox);
    old_pen = (HPEN)SelectObject(mem, pen_cbox);
    RoundRect(mem, rc_console_box.left, rc_console_box.top, rc_console_box.right, rc_console_box.bottom, 4, 4);
    SelectObject(mem, old_br);
    SelectObject(mem, old_pen);
    DeleteObject(br_cbox);
    DeleteObject(pen_cbox);

    // Measure widest log line to decide horizontal scrollbar visibility & clamp offsets
    SelectObject(mem, g_ui_state.font_mono_regular);
    int log_view_left = rc_console_box.left + 8;
    int log_view_right = rc_console_box.right - 14;
    int view_w = log_view_right - log_view_left;
    if (view_w < 16) view_w = 16;

    int max_line_w = 0;
    for (int i = 0; i < g_ui_state.log_count; ++i) {
        const char *l = g_ui_state.log_lines[i];
        int llen = (int)strlen(l);
        if (llen <= 0) continue;
        SIZE sz = { 0, 0 };
        if (GetTextExtentPoint32A(mem, l, llen, &sz) && sz.cx > max_line_w) {
            max_line_w = sz.cx;
        }
    }

    int max_scroll_x = (max_line_w > view_w) ? (max_line_w - view_w + 10) : 0;
    bool need_hscroll = (max_scroll_x > 0);
    g_ui_state.log_max_scroll_x = max_scroll_x;
    if (g_ui_state.log_scroll_x > max_scroll_x) g_ui_state.log_scroll_x = max_scroll_x;
    if (g_ui_state.log_scroll_x < 0) g_ui_state.log_scroll_x = 0;

    // Inner Log Viewport (reserve bottom strip when horizontal scrollbar is active)
    RECT rc_log_inner = {
        log_view_left,
        rc_console_box.top + 6,
        log_view_right,
        rc_console_box.bottom - (need_hscroll ? 15 : 6)
    };
    int line_h = 16;
    int max_vis_lines = (rc_log_inner.bottom - rc_log_inner.top) / line_h;
    if (max_vis_lines < 1) max_vis_lines = 1;
    g_ui_state.log_vis_lines = max_vis_lines;

    int total_lines = g_ui_state.log_count;
    int max_scroll = total_lines - max_vis_lines;
    if (max_scroll < 0) max_scroll = 0;
    if (g_ui_state.log_scroll > max_scroll) g_ui_state.log_scroll = max_scroll;
    if (g_ui_state.log_scroll < 0) g_ui_state.log_scroll = 0;
    bool need_vscroll = (total_lines > max_vis_lines);

    // Draw Log Lines with strict GDI clipping so text never leaks outside console box
    int saved_log_dc = SaveDC(mem);
    IntersectClipRect(mem, rc_log_inner.left, rc_log_inner.top, rc_log_inner.right, rc_log_inner.bottom);
    int draw_y = rc_log_inner.top;
    int start_line = g_ui_state.log_scroll;
    if (start_line < 0) start_line = 0;

    for (int i = start_line; i < g_ui_state.log_count && i < start_line + max_vis_lines; ++i) {
        const char *l = g_ui_state.log_lines[i];
        if (strstr(l, "[ERROR]"))        SetTextColor(mem, th->text_accent_red);
        else if (strstr(l, "[SUCCESS]"))  SetTextColor(mem, th->text_accent_green);
        else if (strstr(l, "[OK]"))       SetTextColor(mem, th->text_accent_green);
        else if (strstr(l, "[WARN]"))     SetTextColor(mem, RGB(229, 192, 123));
        else if (strstr(l, "[PATCH]"))    SetTextColor(mem, th->text_accent_blue);
        else if (strstr(l, "[VERIFY]"))   SetTextColor(mem, th->text_accent_blue);
        else SetTextColor(mem, th->text_secondary);

        TextOutA(mem, rc_log_inner.left - g_ui_state.log_scroll_x, draw_y, l, (int)strlen(l));
        draw_y += line_h;
    }
    RestoreDC(mem, saved_log_dc);

    // Adaptive Theme Vertical Scrollbar (Right side of console)
    int track_x = rc_console_box.right - 10;
    int track_y = rc_console_box.top + 4;
    int track_w = 6;
    int track_h = rc_console_box.bottom - rc_console_box.top - (need_hscroll ? 16 : 8);
    s_rc_scroll_track = (RECT){ track_x, track_y, track_x + track_w, track_y + track_h };

    HBRUSH br_track = CreateSolidBrush(is_dark ? RGB(25, 28, 35) : RGB(232, 236, 242));
    FillRect(mem, &s_rc_scroll_track, br_track);
    DeleteObject(br_track);

    if (need_vscroll && track_h > 30) {
        float ratio = (float)max_vis_lines / (float)total_lines;
        int thumb_h = (int)(track_h * ratio);
        if (thumb_h < 24) thumb_h = 24;
        if (thumb_h > track_h) thumb_h = track_h;

        int thumb_y = track_y;
        if (max_scroll > 0) {
            thumb_y += (int)((float)g_ui_state.log_scroll / (float)max_scroll * (track_h - thumb_h));
        }
        if (thumb_y < track_y) thumb_y = track_y;
        if (thumb_y > track_y + track_h - thumb_h) thumb_y = track_y + track_h - thumb_h;

        s_rc_scroll_thumb = (RECT){ track_x, thumb_y, track_x + track_w, thumb_y + thumb_h };

        bool is_hov_thumb = pt_in_rc(&s_rc_scroll_thumb, g_ui_state.mouse_x, g_ui_state.mouse_y) || g_ui_state.is_dragging_scroll;
        COLORREF thumb_col = is_hov_thumb ? (is_dark ? RGB(95, 105, 125) : RGB(140, 148, 160)) : (is_dark ? RGB(65, 75, 90) : RGB(175, 182, 195));
        HBRUSH br_thumb = CreateSolidBrush(thumb_col);
        HPEN null_pen = (HPEN)GetStockObject(NULL_PEN);
        HBRUSH old_br_t = (HBRUSH)SelectObject(mem, br_thumb);
        HPEN old_pen_t = (HPEN)SelectObject(mem, null_pen);
        RoundRect(mem, s_rc_scroll_thumb.left, s_rc_scroll_thumb.top, s_rc_scroll_thumb.right, s_rc_scroll_thumb.bottom, 4, 4);
        SelectObject(mem, old_br_t);
        SelectObject(mem, old_pen_t);
        DeleteObject(br_thumb);
    } else {
        s_rc_scroll_thumb = (RECT){ 0, 0, 0, 0 };
    }

    // Adaptive Theme Horizontal Scrollbar (Bottom of console when long lines exist)
    if (need_hscroll) {
        int hx = rc_console_box.left + 4;
        int hy = rc_console_box.bottom - 10;
        int hw = (rc_console_box.right - 14) - hx;
        int hh = 6;
        if (hw > 30) {
            s_rc_hscroll_track = (RECT){ hx, hy, hx + hw, hy + hh };
            HBRUSH br_htrack = CreateSolidBrush(is_dark ? RGB(25, 28, 35) : RGB(232, 236, 242));
            FillRect(mem, &s_rc_hscroll_track, br_htrack);
            DeleteObject(br_htrack);

            int total_content_w = view_w + max_scroll_x;
            float hratio = (float)view_w / (float)total_content_w;
            int thumb_w = (int)(hw * hratio);
            if (thumb_w < 28) thumb_w = 28;
            if (thumb_w > hw) thumb_w = hw;

            int thumb_x = hx + (int)((float)g_ui_state.log_scroll_x / (float)max_scroll_x * (hw - thumb_w));
            if (thumb_x < hx) thumb_x = hx;
            if (thumb_x > hx + hw - thumb_w) thumb_x = hx + hw - thumb_w;
            s_rc_hscroll_thumb = (RECT){ thumb_x, hy, thumb_x + thumb_w, hy + hh };

            bool is_hov_ht = pt_in_rc(&s_rc_hscroll_thumb, g_ui_state.mouse_x, g_ui_state.mouse_y) || g_ui_state.is_dragging_hscroll;
            COLORREF hthumb_col = is_hov_ht ? (is_dark ? RGB(95, 105, 125) : RGB(140, 148, 160)) : (is_dark ? RGB(65, 75, 90) : RGB(175, 182, 195));
            HBRUSH br_ht = CreateSolidBrush(hthumb_col);
            HPEN null_pen = (HPEN)GetStockObject(NULL_PEN);
            HBRUSH old_br_ht = (HBRUSH)SelectObject(mem, br_ht);
            HPEN old_pen_ht = (HPEN)SelectObject(mem, null_pen);
            RoundRect(mem, s_rc_hscroll_thumb.left, s_rc_hscroll_thumb.top, s_rc_hscroll_thumb.right, s_rc_hscroll_thumb.bottom, 4, 4);
            SelectObject(mem, old_br_ht);
            SelectObject(mem, old_pen_ht);
            DeleteObject(br_ht);
        } else {
            s_rc_hscroll_track = (RECT){ 0, 0, 0, 0 };
            s_rc_hscroll_thumb = (RECT){ 0, 0, 0, 0 };
        }
    } else {
        s_rc_hscroll_track = (RECT){ 0, 0, 0, 0 };
        s_rc_hscroll_thumb = (RECT){ 0, 0, 0, 0 };
    }

    // =========================================================================
    // 7. Render Footer Action Bar
    // =========================================================================
    // Left Status Line: Crisp GDI Vector LED Indicator & Clean ASCII Text
    int led_x = rc_status_area.left + 4;
    int led_y = rc_status_area.top + (rc_status_area.bottom - rc_status_area.top) / 2 - 3;
    COLORREF led_color = th->text_accent_blue;
    const char *line_str = "Ready - Clean Zuma Deluxe installation detected";

    if (g_ui_state.is_patching) {
        led_color = th->text_accent_blue;
        line_str = "Applying patch to Zuma Deluxe...";
    } else if (g_ui_state.is_valid_dir && g_ui_state.is_patched) {
        led_color = th->text_accent_green;
        line_str = "Ready - ZuCompleluxe patch is active";
    } else if (g_ui_state.is_valid_dir) {
        led_color = th->text_accent_blue;
        line_str = "Ready - Clean Zuma Deluxe installation detected";
    } else {
        led_color = th->text_accent_red;
        line_str = "Invalid target - Please select a valid Zuma Deluxe folder";
    }

    HBRUSH br_led = CreateSolidBrush(led_color);
    HPEN pen_led = CreatePen(PS_SOLID, 1, led_color);
    old_br = (HBRUSH)SelectObject(mem, br_led);
    old_pen = (HPEN)SelectObject(mem, pen_led);
    Ellipse(mem, led_x, led_y, led_x + 7, led_y + 7);
    SelectObject(mem, old_br);
    SelectObject(mem, old_pen);
    DeleteObject(br_led);
    DeleteObject(pen_led);

    RECT rc_status_text = { led_x + 13, rc_status_area.top, rc_status_area.right, rc_status_area.bottom };
    SelectObject(mem, g_ui_state.font_primary_regular);
    SetTextColor(mem, led_color);
    DrawTextA(mem, line_str, -1, &rc_status_text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    bool is_running = g_ui_state.is_game_running;

    // Restore Original Button (50% Opacity while Zuma.exe is running)
    draw_zupather_button_ex(mem, &s_rc_btn_restore, "Restore Original", false,
                            pt_in_rc(&s_rc_btn_restore, g_ui_state.mouse_x, g_ui_state.mouse_y) && g_ui_state.mouse_down,
                            pt_in_rc(&s_rc_btn_restore, g_ui_state.mouse_x, g_ui_state.mouse_y), g_ui_state.is_patching, th,
                            g_ui_state.font_primary_regular, is_running && !g_ui_state.is_patching);

    // Launch Game / Quit Game Button (Green Accent when idle, Red Accent when Zuma.exe active)
    bool can_launch = (g_ui_state.is_valid_dir || is_running) && !g_ui_state.is_patching;
    bool launch_hov = pt_in_rc(&s_rc_btn_launch, g_ui_state.mouse_x, g_ui_state.mouse_y);
    bool launch_prs = launch_hov && g_ui_state.mouse_down;
    COLORREF launch_col;
    if (can_launch) {
        if (is_running) {
            if (is_dark) {
                launch_col = launch_prs ? RGB(205, 65, 65) : (launch_hov ? RGB(252, 125, 125) : th->text_accent_red);
            } else {
                launch_col = launch_prs ? RGB(150, 22, 22) : (launch_hov ? RGB(190, 35, 35) : th->text_accent_red);
            }
        } else {
            if (is_dark) {
                launch_col = launch_prs ? RGB(115, 165, 90) : (launch_hov ? RGB(170, 212, 140) : th->text_accent_green);
            } else {
                launch_col = launch_prs ? RGB(16, 100, 38) : (launch_hov ? RGB(28, 150, 62) : th->text_accent_green);
            }
        }
    } else {
        launch_col = th->btn_border;
    }
    HBRUSH br_ln = CreateSolidBrush(can_launch ? launch_col : th->card_bg);
    HPEN pen_ln = CreatePen(PS_SOLID, 1, can_launch ? launch_col : th->btn_border);
    old_br = (HBRUSH)SelectObject(mem, br_ln);
    old_pen = (HPEN)SelectObject(mem, pen_ln);
    RoundRect(mem, s_rc_btn_launch.left, s_rc_btn_launch.top, s_rc_btn_launch.right, s_rc_btn_launch.bottom, 4, 4);
    SelectObject(mem, old_br);
    SelectObject(mem, old_pen);
    DeleteObject(br_ln);
    DeleteObject(pen_ln);

    COLORREF launch_txt_col = can_launch ? (is_dark ? RGB(12, 15, 20) : RGB(255, 255, 255)) : th->text_dim;
    SetTextColor(mem, launch_txt_col);
    SelectObject(mem, g_ui_state.font_primary_bold);
    DrawTextA(mem, is_running ? "Quit Game" : "Launch Game", -1, &s_rc_btn_launch, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Patch Button (Blue Primary, 50% Opacity while Zuma.exe is running)
    draw_zupather_button_ex(mem, &s_rc_btn_patch, g_ui_state.is_patching ? "Patching..." : "Patch Zuma Deluxe",
                            true, pt_in_rc(&s_rc_btn_patch, g_ui_state.mouse_x, g_ui_state.mouse_y) && g_ui_state.mouse_down,
                            pt_in_rc(&s_rc_btn_patch, g_ui_state.mouse_x, g_ui_state.mouse_y), g_ui_state.is_patching, th,
                            g_ui_state.font_primary_bold, is_running && !g_ui_state.is_patching);

    // =========================================================================
    // 8. Render Floating Dropdown Popup Lists (Overlays all cards like ZuPather)
    // =========================================================================
    if (g_ui_state.open_dropdown == ZC_DROPDOWN_RES) {
        static const char *s_res_items[3] = {
            "1. Vanilla Default (640x480) [Default]",
            "2. Zuma Compleluxe Standard (1200x675)",
            "3. Custom Resolution (Manual W x H)"
        };
        int sel_idx = 0;
        if (g_ui_state.res_preset == ZC_RES_PRESET_1200x675) sel_idx = 1;
        else if (g_ui_state.res_preset == ZC_RES_PRESET_CUSTOM) sel_idx = 2;

        draw_zupather_dropdown_popup(mem, s_rc_combo_res, s_res_items, 3, sel_idx, g_ui_state.mouse_x, g_ui_state.mouse_y, is_dark, s_rc_menu_res_items);
    } else if (g_ui_state.open_dropdown == ZC_DROPDOWN_SPHERES) {
        static const char *s_sph_items[2] = {
            "1. Official Handcrafted Extra Spheres (High Quality GIF) [Default]",
            "2. Legacy Algorithmic Color Transformation (Palette LUT GIF)"
        };
        int sel_idx = g_ui_state.official_spheres ? 0 : 1;
        draw_zupather_dropdown_popup(mem, s_rc_combo_spheres, s_sph_items, 2, sel_idx, g_ui_state.mouse_x, g_ui_state.mouse_y, is_dark, s_rc_menu_sph_items);
    }

    // 9. Blit Double Buffer to Screen
    if (hdc) {
        BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    }
}

bool zc_ui_save_screenshot(const char *bmp_path) {
    if (!g_ui_state.mem_bmp || !g_ui_state.mem_dc) return false;
    int w = g_ui_state.window_w;
    int h = g_ui_state.window_h;

    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = h; // Standard bottom-up BMP
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    size_t data_size = (size_t)w * h * 4;
    uint8_t *pixels = (uint8_t *)malloc(data_size);
    if (!pixels) return false;

    // A bitmap must NOT be selected into a DC when calling GetDIBits
    HBITMAP dummy = CreateBitmap(1, 1, 1, 1, NULL);
    HBITMAP old_bmp = (HBITMAP)SelectObject(g_ui_state.mem_dc, dummy);

    HDC screen_dc = GetDC(NULL);
    int lines = GetDIBits(screen_dc, g_ui_state.mem_bmp, 0, h, pixels, &bi, DIB_RGB_COLORS);
    ReleaseDC(NULL, screen_dc);

    // Re-select original bitmap
    SelectObject(g_ui_state.mem_dc, old_bmp);
    DeleteObject(dummy);

    if (lines <= 0) {
        free(pixels);
        return false;
    }

    BITMAPFILEHEADER bfh;
    memset(&bfh, 0, sizeof(bfh));
    bfh.bfType = 0x4D42; // "BM"
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    bfh.bfSize = bfh.bfOffBits + (DWORD)data_size;

    FILE *f = fopen(bmp_path, "wb");
    if (!f) { free(pixels); return false; }
    fwrite(&bfh, sizeof(bfh), 1, f);
    fwrite(&bi.bmiHeader, sizeof(bi.bmiHeader), 1, f);
    fwrite(pixels, 1, data_size, f);
    fclose(f);
    free(pixels);
    return true;
}

/* ========================================================================= */
/* Declarative Notice / Confirm Modal Layout via Clay (100% ZuPather Parity) */
/* ========================================================================= */
bool zc_clay_layout_modal(
    int width,
    int hdr_h,
    int body_h,
    bool has_checkboxes,
    bool has_cancel,
    int btn_w,
    int btn_h,
    ZCClayModalLayout *out_layout
) {
    if (!out_layout) return false;
    memset(out_layout, 0, sizeof(*out_layout));

    if (width <= 0) width = 560;
    if (btn_w <= 0) btn_w = 92;
    if (btn_h <= 0) btn_h = 28;
    if (hdr_h < 24) hdr_h = 24;

    int icon_d = 36;
    int icon_y = 20;
    int icon_x = 22;
    int text_x = icon_x + icon_d + 16;
    int text_r = width - 20;

    int content_bottom = icon_y + hdr_h + 8 + body_h;
    if (has_checkboxes) {
        content_bottom += 10 + 20 + 4 + 20;
    }
    if (content_bottom < icon_y + icon_d) content_bottom = icon_y + icon_d;

    int btn_y = content_bottom + 20;
    int total_h = btn_y + btn_h + 20;

    if (!s_clay_init_done) {
        init_embedded_fonts();
        Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(ZC_CLAY_ARENA_CAP, zc_get_clay_arena_mem());
        Clay_Dimensions dim = { (float)width, (float)total_h };
        Clay_ErrorHandler err = { clay_error_cb, NULL };
        Clay_Initialize(arena, dim, err);
        Clay_SetMeasureTextFunction(clay_measure_text_cb, NULL);
        s_clay_init_done = true;
    }
    Clay_SetLayoutDimensions((Clay_Dimensions){ (float)width, (float)total_h });

    Clay_BeginLayout();

    CLAY(CLAY_ID("ModalRoot"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED((float)width), CLAY_SIZING_FIXED((float)total_h) },
            .padding = { 20, 20, 20, 20 }
        }
    }) {
        CLAY(CLAY_ID("ModalContentRow"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                .childGap = 16
            }
        }) {
            CLAY(CLAY_ID("ModalBadge"), {
                .layout = {
                    .sizing = { CLAY_SIZING_FIXED((float)icon_d), CLAY_SIZING_FIXED((float)icon_d) }
                }
            }) {}

            CLAY(CLAY_ID("ModalTextColumn"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() }
                }
            }) {
                CLAY(CLAY_ID("ModalHeader"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED((float)hdr_h) }
                    }
                }) {}
                CLAY(CLAY_ID("ModalGapHdrBody"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(8) }
                    }
                }) {}
                CLAY(CLAY_ID("ModalBody"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED((float)body_h) }
                    }
                }) {}
                if (has_checkboxes) {
                    CLAY(CLAY_ID("ModalGapBodyChk"), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(10) } }
                    }) {}
                    CLAY(CLAY_ID("ModalChkSession"), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) } }
                    }) {}
                    CLAY(CLAY_ID("ModalGapChks"), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(4) } }
                    }) {}
                    CLAY(CLAY_ID("ModalChkPerm"), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) } }
                    }) {}
                }
            }
        }

        CLAY(CLAY_ID("ModalGapContentButtons"), {
            .layout = {
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) }
            }
        }) {}

        CLAY(CLAY_ID("ModalButtonRow"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED((float)btn_h) },
                .childAlignment = { .x = CLAY_ALIGN_X_RIGHT, .y = CLAY_ALIGN_Y_CENTER },
                .childGap = 10
            }
        }) {
            if (has_cancel) {
                CLAY(CLAY_ID("ModalBtnPrimary"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED((float)btn_w), CLAY_SIZING_FIXED((float)btn_h) }
                    }
                }) {}
                CLAY(CLAY_ID("ModalBtnCancel"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED((float)btn_w), CLAY_SIZING_FIXED((float)btn_h) }
                    }
                }) {}
            } else {
                CLAY(CLAY_ID("ModalBtnPrimary"), {
                    .layout = {
                        .sizing = { CLAY_SIZING_FIXED((float)btn_w), CLAY_SIZING_FIXED((float)btn_h) }
                    }
                }) {}
            }
        }
    }

    Clay_EndLayout(0);

    Clay_ElementData badgeData = Clay_GetElementData(CLAY_ID("ModalBadge"));
    if (badgeData.found) {
        out_layout->rc_badge = (RECT){
            (int)badgeData.boundingBox.x,
            (int)badgeData.boundingBox.y,
            (int)(badgeData.boundingBox.x + badgeData.boundingBox.width),
            (int)(badgeData.boundingBox.y + badgeData.boundingBox.height)
        };
    } else {
        out_layout->rc_badge = (RECT){ icon_x, icon_y, icon_x + icon_d, icon_y + icon_d };
    }

    Clay_ElementData hdrData = Clay_GetElementData(CLAY_ID("ModalHeader"));
    if (hdrData.found) {
        out_layout->rc_header = (RECT){
            (int)hdrData.boundingBox.x,
            (int)hdrData.boundingBox.y,
            (int)(hdrData.boundingBox.x + hdrData.boundingBox.width),
            (int)(hdrData.boundingBox.y + hdrData.boundingBox.height)
        };
    } else {
        out_layout->rc_header = (RECT){ text_x, icon_y + 2, text_r, icon_y + 2 + hdr_h };
    }

    Clay_ElementData bodyData = Clay_GetElementData(CLAY_ID("ModalBody"));
    if (bodyData.found) {
        out_layout->rc_body = (RECT){
            (int)bodyData.boundingBox.x,
            (int)bodyData.boundingBox.y,
            (int)(bodyData.boundingBox.x + bodyData.boundingBox.width),
            (int)(bodyData.boundingBox.y + bodyData.boundingBox.height)
        };
    } else {
        int body_y = icon_y + hdr_h + 8;
        out_layout->rc_body = (RECT){ text_x, body_y, text_r, body_y + body_h };
    }

    if (has_checkboxes) {
        out_layout->rc_chk_session = zc_get_clay_rect(CLAY_ID("ModalChkSession"));
        out_layout->rc_chk_perm = zc_get_clay_rect(CLAY_ID("ModalChkPerm"));
    }

    Clay_ElementData btnPrimaryData = Clay_GetElementData(CLAY_ID("ModalBtnPrimary"));
    if (btnPrimaryData.found) {
        out_layout->rc_btn_primary = (RECT){
            (int)btnPrimaryData.boundingBox.x,
            (int)btnPrimaryData.boundingBox.y,
            (int)(btnPrimaryData.boundingBox.x + btnPrimaryData.boundingBox.width),
            (int)(btnPrimaryData.boundingBox.y + btnPrimaryData.boundingBox.height)
        };
    } else {
        int by = total_h - 20 - btn_h;
        int bx = width - 20 - btn_w;
        if (has_cancel) bx -= (btn_w + 10);
        out_layout->rc_btn_primary = (RECT){ bx, by, bx + btn_w, by + btn_h };
    }

    if (has_cancel) {
        Clay_ElementData btnCancelData = Clay_GetElementData(CLAY_ID("ModalBtnCancel"));
        if (btnCancelData.found) {
            out_layout->rc_btn_cancel = (RECT){
                (int)btnCancelData.boundingBox.x,
                (int)btnCancelData.boundingBox.y,
                (int)(btnCancelData.boundingBox.x + btnCancelData.boundingBox.width),
                (int)(btnCancelData.boundingBox.y + btnCancelData.boundingBox.height)
            };
        } else {
            int by = total_h - 20 - btn_h;
            int bx = width - 20 - btn_w;
            out_layout->rc_btn_cancel = (RECT){ bx, by, bx + btn_w, by + btn_h };
        }
    }

    out_layout->dialog_width = width;
    out_layout->dialog_height = total_h;
    return true;
}

/* ========================================================================= */
/* Declarative About Modal Layout via Clay (100% ZuPather Parity)            */
/* ========================================================================= */
bool zc_clay_layout_about(
    int width,
    int top_offset,
    ZCClayAboutLayout *out_layout
) {
    if (!out_layout) return false;
    memset(out_layout, 0, sizeof(*out_layout));
    if (width <= 0) width = 520;

    if (!s_clay_init_done) {
        init_embedded_fonts();
        Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(ZC_CLAY_ARENA_CAP, zc_get_clay_arena_mem());
        Clay_Dimensions dim = { (float)width, 420.0f };
        Clay_ErrorHandler err = { clay_error_cb, NULL };
        Clay_Initialize(arena, dim, err);
        Clay_SetMeasureTextFunction(clay_measure_text_cb, NULL);
        s_clay_init_done = true;
    }

    Clay_SetLayoutDimensions((Clay_Dimensions){ (float)width, 540.0f });
    Clay_BeginLayout();

    CLAY(CLAY_ID("AboutRoot"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
            .padding = { 18, 18, (uint16_t)(16 + top_offset), 16 },
            .childGap = 10
        }
    }) {
        /* Header identity: Icon (48x48) + Text Stack (Title 22px, Subtitle 18px, Version 18px) */
        CLAY(CLAY_ID("AboutHeaderRow"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(58) },
                .childGap = 12,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY(CLAY_ID("AboutIcon"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(48), CLAY_SIZING_FIXED(48) } }
            }) {}
            CLAY(CLAY_ID("AboutHeaderStack"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                    .childGap = 1
                }
            }) {
                CLAY(CLAY_ID("AboutTitle"), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(22) } }
                }) {}
                CLAY(CLAY_ID("AboutSubtitle"), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) } }
                }) {}
                CLAY(CLAY_ID("AboutVersion"), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) } }
                }) {}
            }
        }

        /* 2-Line Summary Description (34px) */
        CLAY(CLAY_ID("AboutDesc"), {
            .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(34) } }
        }) {}

        /* Software Information Card (Card with 7 rows, multi-line row 4 for Engine Expansion) */
        CLAY(CLAY_ID("AboutCardInfo"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                .padding = { 12, 12, 34, 10 },
                .childGap = 2
            }
        }) {
            #define DECLARE_ABOUT_ROW(n) \
                CLAY(CLAY_ID("AboutInfoRow" #n), { \
                    .layout = { \
                        .layoutDirection = CLAY_LEFT_TO_RIGHT, \
                        .sizing = { CLAY_SIZING_GROW(), (n == 4) ? CLAY_SIZING_FIXED(88) : ((n == 3) ? CLAY_SIZING_FIXED(36) : CLAY_SIZING_FIXED(19)) }, \
                        .childGap = 4, \
                        .childAlignment = { .y = (n == 3 || n == 4) ? CLAY_ALIGN_Y_TOP : CLAY_ALIGN_Y_CENTER } \
                    } \
                }) { \
                    CLAY(CLAY_ID("AboutInfoLbl" #n), { \
                        .layout = { .sizing = { CLAY_SIZING_FIXED(116), (n == 4) ? CLAY_SIZING_FIXED(88) : ((n == 3) ? CLAY_SIZING_FIXED(36) : CLAY_SIZING_FIXED(19)) } } \
                    }) {} \
                    CLAY(CLAY_ID("AboutInfoVal" #n), { \
                        .layout = { .sizing = { CLAY_SIZING_GROW(), (n == 4) ? CLAY_SIZING_FIXED(88) : ((n == 3) ? CLAY_SIZING_FIXED(36) : CLAY_SIZING_FIXED(19)) } } \
                    }) {} \
                }

            DECLARE_ABOUT_ROW(0)
            DECLARE_ABOUT_ROW(1)
            DECLARE_ABOUT_ROW(2)
            DECLARE_ABOUT_ROW(3)
            DECLARE_ABOUT_ROW(4)
            DECLARE_ABOUT_ROW(5)
            DECLARE_ABOUT_ROW(6)

            #undef DECLARE_ABOUT_ROW
        }

        /* Bottom Action Buttons: Check for Updates + Coffee + GitHub + GitLab + Close */
        CLAY(CLAY_ID("AboutBottomButtons"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(30) },
                .childGap = 8,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY(CLAY_ID("AboutBtnCheckUpdates"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(134), CLAY_SIZING_FIXED(30) } }
            }) {}
            CLAY(CLAY_ID("AboutBtnBuyCoffee"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(134), CLAY_SIZING_FIXED(30) } }
            }) {}
            CLAY(CLAY_ID("AboutBtnSpacer"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(30) } }
            }) {}
            CLAY(CLAY_ID("AboutBtnGitHub"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(72), CLAY_SIZING_FIXED(30) } }
            }) {}
            CLAY(CLAY_ID("AboutBtnGitLab"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(72), CLAY_SIZING_FIXED(30) } }
            }) {}
            CLAY(CLAY_ID("AboutBtnClose"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(72), CLAY_SIZING_FIXED(30) } }
            }) {}
        }
    }

    Clay_EndLayout(0);

    out_layout->rc_icon = zc_get_clay_rect(CLAY_ID("AboutIcon"));
    out_layout->rc_title = zc_get_clay_rect(CLAY_ID("AboutTitle"));
    out_layout->rc_subtitle = zc_get_clay_rect(CLAY_ID("AboutSubtitle"));
    out_layout->rc_version = zc_get_clay_rect(CLAY_ID("AboutVersion"));
    out_layout->rc_desc = zc_get_clay_rect(CLAY_ID("AboutDesc"));
    out_layout->rc_card_info = zc_get_clay_rect(CLAY_ID("AboutCardInfo"));

    #define GET_ABOUT_ROW(n) do { \
        out_layout->rc_info_row_lbl[n] = zc_get_clay_rect(CLAY_ID("AboutInfoLbl" #n)); \
        out_layout->rc_info_row_val[n] = zc_get_clay_rect(CLAY_ID("AboutInfoVal" #n)); \
    } while(0)

    GET_ABOUT_ROW(0);
    GET_ABOUT_ROW(1);
    GET_ABOUT_ROW(2);
    GET_ABOUT_ROW(3);
    GET_ABOUT_ROW(4);
    GET_ABOUT_ROW(5);
    GET_ABOUT_ROW(6);

    #undef GET_ABOUT_ROW

    out_layout->rc_btn_check_updates = zc_get_clay_rect(CLAY_ID("AboutBtnCheckUpdates"));
    out_layout->rc_btn_buy_coffee = zc_get_clay_rect(CLAY_ID("AboutBtnBuyCoffee"));
    out_layout->rc_btn_github = zc_get_clay_rect(CLAY_ID("AboutBtnGitHub"));
    out_layout->rc_btn_gitlab = zc_get_clay_rect(CLAY_ID("AboutBtnGitLab"));
    out_layout->rc_btn_close = zc_get_clay_rect(CLAY_ID("AboutBtnClose"));

    out_layout->dialog_width = width;
    out_layout->dialog_height = out_layout->rc_btn_close.bottom + 16;
    return true;
}

/* ========================================================================= */
/* Declarative Keyboard Shortcuts Modal Layout via Clay                      */
/* ========================================================================= */
bool zc_clay_layout_shortcuts(
    int width,
    int top_offset,
    const int card_row_counts[3],
    int uniform_badge_w,
    ZCClayShortcutsLayout *out_layout
) {
    if (!out_layout) return false;
    memset(out_layout, 0, sizeof(*out_layout));
    if (width <= 0) width = 540;
    if (top_offset < 0) top_offset = 0;

    float uniform_bw = (uniform_badge_w > 110) ? (float)uniform_badge_w : 110.0f;

    if (!s_clay_init_done) {
        init_embedded_fonts();
        Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(ZC_CLAY_ARENA_CAP, zc_get_clay_arena_mem());
        Clay_Dimensions dim = { (float)width, 700.0f };
        Clay_ErrorHandler err = { clay_error_cb, NULL };
        Clay_Initialize(arena, dim, err);
        Clay_SetMeasureTextFunction(clay_measure_text_cb, NULL);
        s_clay_init_done = true;
    }
    Clay_SetLayoutDimensions((Clay_Dimensions){ (float)width, 700.0f });

    Clay_BeginLayout();

    CLAY(CLAY_ID("ShortcutsRoot"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
            .padding = { 18, 18, (uint16_t)(16 + top_offset), 16 },
            .childGap = 10
        }
    }) {
        /* Header identity: Title (22px) + Subtitle (16px) */
        CLAY(CLAY_ID("ShortcutsHeader"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(40) },
                .childGap = 2
            }
        }) {
            CLAY(CLAY_ID("ShortcutsTitle"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(22) } }
            }) {}
            CLAY(CLAY_ID("ShortcutsSubtitle"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(16) } }
            }) {}
        }

        /* Body container: 3 Stacked Cards */
        CLAY(CLAY_ID("ShortcutsBody"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                .childGap = 10
            }
        }) {
            for (int c = 0; c < 3; ++c) {
                CLAY(CLAY_IDI("ShortcutsCard", c), {
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                        .padding = { 10, 10, 8, 8 },
                        .childGap = 1
                    }
                }) {
                    CLAY(CLAY_IDI("ShortcutsCardHdr", c), {
                        .layout = {
                            .layoutDirection = CLAY_LEFT_TO_RIGHT,
                            .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) },
                            .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                        }
                    }) {
                        CLAY(CLAY_IDI("ShortcutsCardTitle", c), {
                            .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) } }
                        }) {}
                    }

                    CLAY(CLAY_IDI("ShortcutsCardSep", c), {
                        .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(1) } }
                    }) {}

                    CLAY(CLAY_IDI("ShortcutsCardBody", c), {
                        .layout = {
                            .layoutDirection = CLAY_TOP_TO_BOTTOM,
                            .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                            .childGap = 1
                        }
                    }) {
                        int cnt = card_row_counts ? card_row_counts[c] : 0;
                        if (cnt > 10) cnt = 10;
                        for (int r = 0; r < cnt; ++r) {
                            int key_idx = c * 10 + r;
                            CLAY(CLAY_IDI("ShortcutsRowBg", key_idx), {
                                .layout = {
                                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(22) },
                                    .padding = { 6, 6, 1, 1 },
                                    .childGap = 8,
                                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                                }
                            }) {
                                CLAY(CLAY_IDI("ShortcutsRowLbl", key_idx), {
                                    .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) } }
                                }) {}
                                CLAY(CLAY_IDI("ShortcutsRowBadge", key_idx), {
                                    .layout = { .sizing = { CLAY_SIZING_FIXED(uniform_bw), CLAY_SIZING_FIXED(18) } }
                                }) {}
                            }
                        }
                    }
                }
            }
        }

        /* Footer Bar */
        CLAY(CLAY_ID("ShortcutsFooterBar"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(28) },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER },
                .childGap = 12
            }
        }) {
            CLAY(CLAY_ID("ShortcutsFooterHint"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) } }
            }) {}
            CLAY(CLAY_ID("ShortcutsBtnClose"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(96), CLAY_SIZING_FIXED(28) } }
            }) {}
        }
    }

    Clay_EndLayout(0);

    out_layout->rc_header = zc_get_clay_rect(CLAY_ID("ShortcutsHeader"));
    out_layout->rc_title = zc_get_clay_rect(CLAY_ID("ShortcutsTitle"));
    out_layout->rc_subtitle = zc_get_clay_rect(CLAY_ID("ShortcutsSubtitle"));

    for (int c = 0; c < 3; ++c) {
        out_layout->rc_card[c] = zc_get_clay_rect(CLAY_IDI("ShortcutsCard", c));
        out_layout->rc_card_hdr[c] = zc_get_clay_rect(CLAY_IDI("ShortcutsCardHdr", c));
        out_layout->rc_card_title[c] = zc_get_clay_rect(CLAY_IDI("ShortcutsCardTitle", c));
        out_layout->rc_card_sep[c] = zc_get_clay_rect(CLAY_IDI("ShortcutsCardSep", c));
        out_layout->rc_card_body[c] = zc_get_clay_rect(CLAY_IDI("ShortcutsCardBody", c));

        int cnt = card_row_counts ? card_row_counts[c] : 0;
        if (cnt > 10) cnt = 10;
        for (int r = 0; r < cnt; ++r) {
            int key_idx = c * 10 + r;
            out_layout->rc_row_bg[c][r] = zc_get_clay_rect(CLAY_IDI("ShortcutsRowBg", key_idx));
            out_layout->rc_row_lbl[c][r] = zc_get_clay_rect(CLAY_IDI("ShortcutsRowLbl", key_idx));
            out_layout->rc_row_badge[c][r] = zc_get_clay_rect(CLAY_IDI("ShortcutsRowBadge", key_idx));
        }
    }

    out_layout->rc_footer_bar = zc_get_clay_rect(CLAY_ID("ShortcutsFooterBar"));
    out_layout->rc_footer_hint = zc_get_clay_rect(CLAY_ID("ShortcutsFooterHint"));
    out_layout->rc_btn_close = zc_get_clay_rect(CLAY_ID("ShortcutsBtnClose"));
    out_layout->dialog_width = width;
    out_layout->dialog_height = out_layout->rc_footer_bar.bottom + 16;
    return true;
}

static void ensure_clay_ready(int width, int height) {
    if (!s_clay_init_done) {
        init_embedded_fonts();
        Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(ZC_CLAY_ARENA_CAP, zc_get_clay_arena_mem());
        Clay_Dimensions dim = { (float)width, (float)height };
        Clay_ErrorHandler err = { clay_error_cb, NULL };
        Clay_Initialize(arena, dim, err);
        Clay_SetMeasureTextFunction(clay_measure_text_cb, NULL);
        s_clay_init_done = true;
    }
    Clay_SetLayoutDimensions((Clay_Dimensions){ (float)width, (float)height });
}

/* ========================================================================= */
/* Declarative Settings & Preferences Layout via Clay (100% ZuPather Parity) */
/* ========================================================================= */
bool zc_clay_layout_preferences(
    int width,
    int top_offset,
    bool is_lite,
    ZCClayPrefLayout *out_layout
) {
    (void)is_lite;
    if (!out_layout) return false;
    memset(out_layout, 0, sizeof(*out_layout));
    if (width <= 0) width = 528;

    ensure_clay_ready(width, 720);
    Clay_BeginLayout();

    int pad_top = 14 + top_offset;
    int pad_bottom = 14;

    CLAY(CLAY_ID("PrefRoot"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED((float)width), CLAY_SIZING_FIT() },
            .padding = { 18, 18, (uint16_t)pad_top, (uint16_t)pad_bottom },
            .childGap = 12
        }
    }) {
        /* Header Banner (Matches ZuPather SettingsHeader) */
        CLAY(CLAY_ID("PrefHeader"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(36) },
                .childGap = 2
            }
        }) {
            CLAY(CLAY_ID("PrefHeaderTitle"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) } }
            }) {}
            CLAY(CLAY_ID("PrefHeaderSub"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(16) } }
            }) {}
        }

        /* Card 1: Patcher & Console Behavior (Matches ZuPather Card 1 style) */
        CLAY(CLAY_ID("PrefCardBehavior"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                .padding = { 12, 12, 37, 10 },
                .childGap = 6
            }
        }) {
            CLAY(CLAY_ID("PrefItemBeh1"), {
                .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() }, .childGap = 1 }
            }) {
                CLAY(CLAY_ID("PrefChkRemember"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) } } }) {}
                CLAY(CLAY_ID("PrefDescRemember"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) }, .padding = { 22, 0, 0, 0 } } }) {}
            }
            CLAY(CLAY_ID("PrefItemBeh2"), {
                .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() }, .childGap = 1 }
            }) {
                CLAY(CLAY_ID("PrefChkAutoScroll"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) } } }) {}
                CLAY(CLAY_ID("PrefDescAutoScroll"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) }, .padding = { 22, 0, 0, 0 } } }) {}
            }
            CLAY(CLAY_ID("PrefItemBeh3"), {
                .layout = { .layoutDirection = CLAY_TOP_TO_BOTTOM, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() }, .childGap = 1 }
            }) {
                CLAY(CLAY_ID("PrefChkMinLaunch"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) } } }) {}
                CLAY(CLAY_ID("PrefDescMinLaunch"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) }, .padding = { 22, 0, 0, 0 } } }) {}
            }
        }

        /* Card 2: Workspace & Environment (Matches ZuPather Card 3 verbatim structure) */
        CLAY(CLAY_ID("PrefCardWork"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                .padding = { 12, 12, 39, 10 },
                .childGap = 6
            }
        }) {
            CLAY(CLAY_ID("PrefWorkRow1"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) },
                    .childGap = 6,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("PrefLblTheme"), { .layout = { .sizing = { CLAY_SIZING_FIXED(52), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("PrefComboTheme"), { .layout = { .sizing = { CLAY_SIZING_FIXED(138), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("PrefGapWorkRow1"), { .layout = { .sizing = { CLAY_SIZING_FIXED(14), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("PrefLblAutoUpdate"), { .layout = { .sizing = { CLAY_SIZING_FIXED(88), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("PrefComboAutoUpdate"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
            }
            CLAY(CLAY_ID("PrefChkAutoApplyPreset"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) } }
            }) {}
            CLAY(CLAY_ID("PrefWorkRow3"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) },
                    .childGap = 8,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("PrefLblZumaDir"), { .layout = { .sizing = { CLAY_SIZING_FIXED(86), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("PrefTxtZumaDir"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                CLAY(CLAY_ID("PrefBtnChangeZuma"), { .layout = { .sizing = { CLAY_SIZING_FIXED(80), CLAY_SIZING_FIXED(24) } } }) {}
            }
        }

        /* Card 3: Notifications & Safeguards (Matches ZuPather Card 4: 10px:10px:10px) */
        CLAY(CLAY_ID("PrefCardSafe"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                .padding = { 12, 12, 39, 10 },
                .childGap = 10
            }
        }) {
            CLAY(CLAY_ID("PrefSafeRow1"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) },
                    .childGap = 8,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("PrefSafeLabel"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(98), CLAY_SIZING_FIXED(24) } }
                }) {}
                CLAY(CLAY_ID("PrefSafeCombo"), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } }
                }) {}
            }
            CLAY(CLAY_ID("PrefSafeRow2"), {
                .layout = {
                    .layoutDirection = CLAY_LEFT_TO_RIGHT,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) },
                    .childGap = 12,
                    .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                }
            }) {
                CLAY(CLAY_ID("PrefSafeChkSess"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(155), CLAY_SIZING_FIXED(20) } }
                }) {}
                CLAY(CLAY_ID("PrefSafeChkPerm"), {
                    .layout = { .sizing = { CLAY_SIZING_FIXED(155), CLAY_SIZING_FIXED(20) } }
                }) {}
                CLAY(CLAY_ID("PrefSafeBtnResetAll"), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } }
                }) {}
            }
        }

        /* Bottom Action Buttons (Matches ZuPather SettingsBottomButtons verbatim) */
        CLAY(CLAY_ID("PrefBottomButtons"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(28) },
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY(CLAY_ID("PrefBtnResetDefaults"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(114), CLAY_SIZING_FIXED(28) } }
            }) {}
            CLAY(CLAY_ID("PrefGapBottomSpacer"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(28) } }
            }) {}
            CLAY(CLAY_ID("PrefBtnCancel"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(90), CLAY_SIZING_FIXED(28) } }
            }) {}
            CLAY(CLAY_ID("PrefGapBottomButtons"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(10), CLAY_SIZING_FIXED(28) } }
            }) {}
            CLAY(CLAY_ID("PrefBtnSave"), {
                .layout = { .sizing = { CLAY_SIZING_FIXED(110), CLAY_SIZING_FIXED(28) } }
            }) {}
        }
    }

    Clay_EndLayout(0);

    out_layout->rc_header_title = zc_get_clay_rect(CLAY_ID("PrefHeaderTitle"));
    out_layout->rc_header_sub = zc_get_clay_rect(CLAY_ID("PrefHeaderSub"));

    out_layout->rc_card_behavior = zc_get_clay_rect(CLAY_ID("PrefCardBehavior"));
    out_layout->rc_chk_remember = zc_get_clay_rect(CLAY_ID("PrefChkRemember"));
    out_layout->rc_desc_remember = zc_get_clay_rect(CLAY_ID("PrefDescRemember"));
    out_layout->rc_chk_autoscroll = zc_get_clay_rect(CLAY_ID("PrefChkAutoScroll"));
    out_layout->rc_desc_autoscroll = zc_get_clay_rect(CLAY_ID("PrefDescAutoScroll"));
    out_layout->rc_chk_min_launch = zc_get_clay_rect(CLAY_ID("PrefChkMinLaunch"));
    out_layout->rc_desc_min_launch = zc_get_clay_rect(CLAY_ID("PrefDescMinLaunch"));

    out_layout->rc_card_workspace = zc_get_clay_rect(CLAY_ID("PrefCardWork"));
    out_layout->rc_lbl_theme = zc_get_clay_rect(CLAY_ID("PrefLblTheme"));
    out_layout->rc_combo_theme = zc_get_clay_rect(CLAY_ID("PrefComboTheme"));
    out_layout->rc_lbl_auto_update = zc_get_clay_rect(CLAY_ID("PrefLblAutoUpdate"));
    out_layout->rc_combo_auto_update = zc_get_clay_rect(CLAY_ID("PrefComboAutoUpdate"));
    out_layout->rc_chk_auto_apply_preset = zc_get_clay_rect(CLAY_ID("PrefChkAutoApplyPreset"));
    out_layout->rc_lbl_zuma_dir = zc_get_clay_rect(CLAY_ID("PrefLblZumaDir"));
    out_layout->rc_txt_zuma_dir = zc_get_clay_rect(CLAY_ID("PrefTxtZumaDir"));
    out_layout->rc_btn_change_zuma = zc_get_clay_rect(CLAY_ID("PrefBtnChangeZuma"));

    out_layout->rc_card_safeguards = zc_get_clay_rect(CLAY_ID("PrefCardSafe"));
    out_layout->rc_safeguard_label = zc_get_clay_rect(CLAY_ID("PrefSafeLabel"));
    out_layout->rc_safeguard_combo = zc_get_clay_rect(CLAY_ID("PrefSafeCombo"));
    out_layout->rc_safeguard_chk_session = zc_get_clay_rect(CLAY_ID("PrefSafeChkSess"));
    out_layout->rc_safeguard_chk_perm = zc_get_clay_rect(CLAY_ID("PrefSafeChkPerm"));
    out_layout->rc_safeguard_btn_reset_all = zc_get_clay_rect(CLAY_ID("PrefSafeBtnResetAll"));

    out_layout->rc_btn_reset_defaults = zc_get_clay_rect(CLAY_ID("PrefBtnResetDefaults"));
    out_layout->rc_btn_cancel = zc_get_clay_rect(CLAY_ID("PrefBtnCancel"));
    out_layout->rc_btn_save = zc_get_clay_rect(CLAY_ID("PrefBtnSave"));

    out_layout->dialog_width = width;
    out_layout->dialog_height = out_layout->rc_btn_save.bottom + pad_bottom;
    return true;
}

/* ========================================================================= */
/* Declarative Patch Presets Manager Layout via Clay (Separated from Prefs)  */
/* ========================================================================= */
bool zc_clay_layout_presets(
    int width,
    int top_offset,
    bool is_lite,
    ZCClayPresetsLayout *out_layout
) {
    if (!out_layout) return false;
    (void)is_lite;
    memset(out_layout, 0, sizeof(*out_layout));
    if (width <= 0) width = 628;

    ensure_clay_ready(width, 520);
    Clay_BeginLayout();

    int pad_top = 14 + top_offset;
    int pad_bottom = 14;

    CLAY(CLAY_ID("PresetsRoot"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED((float)width), CLAY_SIZING_FIT() },
            .padding = { 18, 18, (uint16_t)pad_top, (uint16_t)pad_bottom },
            .childGap = 12
        }
    }) {
        /* Header */
        CLAY(CLAY_ID("PresetsHeader"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(36) },
                .childGap = 2
            }
        }) {
            CLAY(CLAY_ID("PresetsTitle"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) } } }) {}
            CLAY(CLAY_ID("PresetsSubtitle"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(16) } } }) {}
        }

        /* Card: SAVED PATCH PRESETS */
        CLAY(CLAY_ID("PresetsCard"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                .padding = { 12, 12, 34, 12 },
                .childGap = 14
            }
        }) {
            /* Left Column: Saved List + Create Button */
            CLAY(CLAY_ID("PresetsLeft"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_FIXED(216), CLAY_SIZING_FIT() },
                    .childGap = 8
                }
            }) {
                CLAY(CLAY_ID("PresetsListHdrRow"), {
                    .layout = {
                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                        .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) }
                    }
                }) {
                    CLAY(CLAY_ID("PresetsLblList"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) } } }) {}
                    CLAY(CLAY_ID("PresetsLblCount"), { .layout = { .sizing = { CLAY_SIZING_FIXED(64), CLAY_SIZING_FIXED(18) } } }) {}
                }
                CLAY(CLAY_ID("PresetsListBox"), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(212) } }
                }) {}
                CLAY(CLAY_ID("PresetsBtnCreate"), {
                    .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(28) } }
                }) {}
            }

            /* Right Column: Editable Form + Actions */
            CLAY(CLAY_ID("PresetsRight"), {
                .layout = {
                    .layoutDirection = CLAY_TOP_TO_BOTTOM,
                    .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                    .childGap = 8
                }
            }) {
                CLAY(CLAY_ID("PresetsEdHdrRow"), {
                    .layout = {
                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                        .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) }
                    }
                }) {
                    CLAY(CLAY_ID("PresetsLblEditor"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) } } }) {}
                    CLAY(CLAY_ID("PresetsDirtyBadge"), { .layout = { .sizing = { CLAY_SIZING_FIXED(132), CLAY_SIZING_FIXED(18) } } }) {}
                }

                CLAY(CLAY_ID("PresetsEditorBox"), {
                    .layout = {
                        .layoutDirection = CLAY_TOP_TO_BOTTOM,
                        .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(212) },
                        .padding = { 12, 12, 14, 14 },
                        .childGap = 8
                    }
                }) {
                    /* Row 1: Name */
                    CLAY(CLAY_ID("PresetsRowName"), {
                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) }, .childGap = 8 }
                    }) {
                        CLAY(CLAY_ID("PresetsLblName"), { .layout = { .sizing = { CLAY_SIZING_FIXED(88), CLAY_SIZING_FIXED(24) } } }) {}
                        CLAY(CLAY_ID("PresetsEditName"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                    }
                    /* Row 2: Mode */
                    CLAY(CLAY_ID("PresetsRowMode"), {
                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) }, .childGap = 8 }
                    }) {
                        CLAY(CLAY_ID("PresetsLblMode"), { .layout = { .sizing = { CLAY_SIZING_FIXED(88), CLAY_SIZING_FIXED(24) } } }) {}
                        CLAY(CLAY_ID("PresetsModeGroup"), {
                            .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) }, .childGap = 6 }
                        }) {
                            CLAY(CLAY_ID("PresetsMode0"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                            CLAY(CLAY_ID("PresetsMode1"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                        }
                    }
                    /* Row 3: Resolution */
                    CLAY(CLAY_ID("PresetsRowRes"), {
                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) }, .childGap = 8 }
                    }) {
                        CLAY(CLAY_ID("PresetsLblRes"), { .layout = { .sizing = { CLAY_SIZING_FIXED(88), CLAY_SIZING_FIXED(24) } } }) {}
                        CLAY(CLAY_ID("PresetsResGroup"), {
                            .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) }, .childGap = 6 }
                        }) {
                            CLAY(CLAY_ID("PresetsRes0"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                            CLAY(CLAY_ID("PresetsRes1"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                            CLAY(CLAY_ID("PresetsRes2"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                        }
                    }
                    /* Row 4: Size (W x H) */
                    CLAY(CLAY_ID("PresetsRowSize"), {
                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) }, .childGap = 8 }
                    }) {
                        CLAY(CLAY_ID("PresetsLblSize"), { .layout = { .sizing = { CLAY_SIZING_FIXED(88), CLAY_SIZING_FIXED(24) } } }) {}
                        CLAY(CLAY_ID("PresetsSizeGroup"), {
                            .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) }, .childGap = 4 }
                        }) {
                            CLAY(CLAY_ID("PresetsEditW"), { .layout = { .sizing = { CLAY_SIZING_FIXED(68), CLAY_SIZING_FIXED(24) } } }) {}
                            CLAY(CLAY_ID("PresetsLblX"), { .layout = { .sizing = { CLAY_SIZING_FIXED(16), CLAY_SIZING_FIXED(24) } } }) {}
                            CLAY(CLAY_ID("PresetsEditH"), { .layout = { .sizing = { CLAY_SIZING_FIXED(68), CLAY_SIZING_FIXED(24) } } }) {}
                            CLAY(CLAY_ID("PresetsLblUnit"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) }, .padding = { 4, 0, 0, 0 } } }) {}
                        }
                    }
                    /* Row 5: Ball Spheres */
                    CLAY(CLAY_ID("PresetsRowSph"), {
                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) }, .childGap = 8 }
                    }) {
                        CLAY(CLAY_ID("PresetsLblSph"), { .layout = { .sizing = { CLAY_SIZING_FIXED(88), CLAY_SIZING_FIXED(24) } } }) {}
                        CLAY(CLAY_ID("PresetsSphGroup"), {
                            .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) }, .childGap = 6 }
                        }) {
                            CLAY(CLAY_ID("PresetsSph0"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                            CLAY(CLAY_ID("PresetsSph1"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                        }
                    }
                    /* Row 6: Components */
                    CLAY(CLAY_ID("PresetsRowComp"), {
                        .layout = { .layoutDirection = CLAY_LEFT_TO_RIGHT, .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) }, .childGap = 8 }
                    }) {
                        CLAY(CLAY_ID("PresetsLblComp"), { .layout = { .sizing = { CLAY_SIZING_FIXED(88), CLAY_SIZING_FIXED(24) } } }) {}
                        CLAY(CLAY_ID("PresetsValComp"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
                        CLAY(CLAY_ID("PresetsBtnSync"), { .layout = { .sizing = { CLAY_SIZING_FIXED(92), CLAY_SIZING_FIXED(24) } } }) {}
                    }
                }

                CLAY(CLAY_ID("PresetsEdActRow"), {
                    .layout = {
                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                        .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(28) },
                        .childGap = 8
                    }
                }) {
                    CLAY(CLAY_ID("PresetsBtnSave"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(28) } } }) {}
                    CLAY(CLAY_ID("PresetsBtnApply"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(28) } } }) {}
                    CLAY(CLAY_ID("PresetsBtnDelete"), { .layout = { .sizing = { CLAY_SIZING_FIXED(82), CLAY_SIZING_FIXED(28) } } }) {}
                }
            }
        }

        /* Bottom Footer */
        CLAY(CLAY_ID("PresetsFooterRow"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(28) },
                .childGap = 12,
                .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
            }
        }) {
            CLAY(CLAY_ID("PresetsFooterTxt"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(28) } } }) {}
            CLAY(CLAY_ID("PresetsBtnClose"), { .layout = { .sizing = { CLAY_SIZING_FIXED(96), CLAY_SIZING_FIXED(28) } } }) {}
        }
    }

    Clay_EndLayout(0);

    out_layout->rc_title = zc_get_clay_rect(CLAY_ID("PresetsTitle"));
    out_layout->rc_subtitle = zc_get_clay_rect(CLAY_ID("PresetsSubtitle"));

    out_layout->rc_card_presets = zc_get_clay_rect(CLAY_ID("PresetsCard"));
    out_layout->rc_card_presets_hdr = (RECT){
        out_layout->rc_card_presets.left + 12, out_layout->rc_card_presets.top + 8,
        out_layout->rc_card_presets.right - 12, out_layout->rc_card_presets.top + 26
    };
    out_layout->rc_dirty_badge = zc_get_clay_rect(CLAY_ID("PresetsDirtyBadge"));
    out_layout->rc_lbl_list = zc_get_clay_rect(CLAY_ID("PresetsLblList"));
    out_layout->rc_lbl_count = zc_get_clay_rect(CLAY_ID("PresetsLblCount"));
    out_layout->rc_list_box = zc_get_clay_rect(CLAY_ID("PresetsListBox"));
    out_layout->rc_btn_create = zc_get_clay_rect(CLAY_ID("PresetsBtnCreate"));

    out_layout->rc_lbl_editor = zc_get_clay_rect(CLAY_ID("PresetsLblEditor"));
    out_layout->rc_editor_box = zc_get_clay_rect(CLAY_ID("PresetsEditorBox"));
    out_layout->rc_lbl_name = zc_get_clay_rect(CLAY_ID("PresetsLblName"));
    out_layout->rc_edit_name = zc_get_clay_rect(CLAY_ID("PresetsEditName"));
    out_layout->rc_lbl_mode = zc_get_clay_rect(CLAY_ID("PresetsLblMode"));
    out_layout->rc_mode[0] = zc_get_clay_rect(CLAY_ID("PresetsMode0"));
    out_layout->rc_mode[1] = zc_get_clay_rect(CLAY_ID("PresetsMode1"));
    out_layout->rc_lbl_res = zc_get_clay_rect(CLAY_ID("PresetsLblRes"));
    out_layout->rc_res[0] = zc_get_clay_rect(CLAY_ID("PresetsRes0"));
    out_layout->rc_res[1] = zc_get_clay_rect(CLAY_ID("PresetsRes1"));
    out_layout->rc_res[2] = zc_get_clay_rect(CLAY_ID("PresetsRes2"));
    out_layout->rc_lbl_size = zc_get_clay_rect(CLAY_ID("PresetsLblSize"));
    out_layout->rc_edit_w = zc_get_clay_rect(CLAY_ID("PresetsEditW"));
    out_layout->rc_lbl_x = zc_get_clay_rect(CLAY_ID("PresetsLblX"));
    out_layout->rc_edit_h = zc_get_clay_rect(CLAY_ID("PresetsEditH"));
    out_layout->rc_lbl_unit = zc_get_clay_rect(CLAY_ID("PresetsLblUnit"));
    out_layout->rc_lbl_sph = zc_get_clay_rect(CLAY_ID("PresetsLblSph"));
    out_layout->rc_sph[0] = zc_get_clay_rect(CLAY_ID("PresetsSph0"));
    out_layout->rc_sph[1] = zc_get_clay_rect(CLAY_ID("PresetsSph1"));
    out_layout->rc_lbl_comp = zc_get_clay_rect(CLAY_ID("PresetsLblComp"));
    out_layout->rc_val_comp = zc_get_clay_rect(CLAY_ID("PresetsValComp"));
    out_layout->rc_btn_sync_main = zc_get_clay_rect(CLAY_ID("PresetsBtnSync"));
    out_layout->rc_btn_save = zc_get_clay_rect(CLAY_ID("PresetsBtnSave"));
    out_layout->rc_btn_apply = zc_get_clay_rect(CLAY_ID("PresetsBtnApply"));
    out_layout->rc_btn_delete = zc_get_clay_rect(CLAY_ID("PresetsBtnDelete"));

    out_layout->rc_footer_txt = zc_get_clay_rect(CLAY_ID("PresetsFooterTxt"));
    out_layout->rc_btn_close = zc_get_clay_rect(CLAY_ID("PresetsBtnClose"));

    out_layout->dialog_width = width;
    out_layout->dialog_height = out_layout->rc_btn_close.bottom + pad_bottom;
    return true;
}

/* ========================================================================= */
/* Declarative Update Status Layout via Clay                                 */
/* ========================================================================= */
bool zc_clay_layout_update_status(
    int width,
    bool has_progress,
    ZCClayUpdateStatusLayout *out_layout
) {
    if (!out_layout) return false;
    memset(out_layout, 0, sizeof(*out_layout));
    if (width <= 0) width = 420;

    ensure_clay_ready(width, 200);
    Clay_BeginLayout();

    CLAY(CLAY_ID("StatusRoot"), {
        .layout = {
            .layoutDirection = CLAY_LEFT_TO_RIGHT,
            .sizing = { CLAY_SIZING_FIXED((float)width), CLAY_SIZING_FIT() },
            .padding = { 16, 18, 14, 14 },
            .childGap = 14
        }
    }) {
        CLAY(CLAY_ID("StatusBadge"), {
            .layout = { .sizing = { CLAY_SIZING_FIXED(28), CLAY_SIZING_FIXED(28) } }
        }) {}
        CLAY(CLAY_ID("StatusCol"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                .childGap = 4
            }
        }) {
            CLAY(CLAY_ID("StatusTitle"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) } } }) {}
            CLAY(CLAY_ID("StatusMsg"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(22) } } }) {}
            if (has_progress) {
                CLAY(CLAY_ID("StatusPBar"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) } } }) {}
            }
        }
    }

    Clay_EndLayout(0);

    out_layout->rc_badge = zc_get_clay_rect(CLAY_ID("StatusBadge"));
    out_layout->rc_title = zc_get_clay_rect(CLAY_ID("StatusTitle"));
    out_layout->rc_msg = zc_get_clay_rect(CLAY_ID("StatusMsg"));
    if (has_progress) {
        out_layout->rc_pbar = zc_get_clay_rect(CLAY_ID("StatusPBar"));
    }
    RECT rc_root = zc_get_clay_rect(CLAY_ID("StatusRoot"));
    out_layout->dialog_width = width;
    out_layout->dialog_height = (rc_root.bottom > 0) ? rc_root.bottom : (has_progress ? 104 : 80);
    return true;
}

/* ========================================================================= */
/* Declarative Update Available Prompt Layout via Clay                       */
/* ========================================================================= */
bool zc_clay_layout_update_prompt(
    int width,
    int notes_h,
    ZCClayUpdatePromptLayout *out_layout
) {
    if (!out_layout) return false;
    memset(out_layout, 0, sizeof(*out_layout));
    if (width <= 0) width = 480;
    if (notes_h < 120) notes_h = 160;

    ensure_clay_ready(width, 500);
    Clay_BeginLayout();

    CLAY(CLAY_ID("UpdRoot"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED((float)width), CLAY_SIZING_FIT() },
            .padding = { 22, 22, 18, 18 },
            .childGap = 10
        }
    }) {
        CLAY(CLAY_ID("UpdHdr"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                .childGap = 4
            }
        }) {
            CLAY(CLAY_ID("UpdTitle"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
            CLAY(CLAY_ID("UpdVer"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(20) } } }) {}
        }
        CLAY(CLAY_ID("UpdNotesCard"), {
            .layout = {
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED((float)notes_h) },
                .padding = { 12, 12, 10, 10 }
            }
        }) {
            CLAY(CLAY_ID("UpdNotesText"), {
                .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_GROW() } }
            }) {}
        }
        CLAY(CLAY_ID("UpdBtnRow"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(30) },
                .childGap = 10
            }
        }) {
            CLAY(CLAY_ID("UpdBtnNow"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(30) } } }) {}
            CLAY(CLAY_ID("UpdBtnGithub"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(30) } } }) {}
            CLAY(CLAY_ID("UpdBtnLater"), { .layout = { .sizing = { CLAY_SIZING_FIXED(96), CLAY_SIZING_FIXED(30) } } }) {}
        }
    }

    Clay_EndLayout(0);

    out_layout->rc_title = zc_get_clay_rect(CLAY_ID("UpdTitle"));
    out_layout->rc_ver = zc_get_clay_rect(CLAY_ID("UpdVer"));
    out_layout->rc_notes_card = zc_get_clay_rect(CLAY_ID("UpdNotesCard"));
    out_layout->rc_notes_text = zc_get_clay_rect(CLAY_ID("UpdNotesText"));
    out_layout->rc_btn_now = zc_get_clay_rect(CLAY_ID("UpdBtnNow"));
    out_layout->rc_btn_github = zc_get_clay_rect(CLAY_ID("UpdBtnGithub"));
    out_layout->rc_btn_later = zc_get_clay_rect(CLAY_ID("UpdBtnLater"));

    RECT rc_root = zc_get_clay_rect(CLAY_ID("UpdRoot"));
    out_layout->dialog_width = width;
    out_layout->dialog_height = (rc_root.bottom > 0) ? rc_root.bottom : 330;
    return true;
}

/* ========================================================================= */
/* Declarative Connect to GitHub Modal Layout via Clay                       */
/* ========================================================================= */
bool zc_clay_layout_github_connect(
    int width,
    int height,
    ZCClayGitHubMode mode,
    ZCClayGitHubConnectLayout *out_layout
) {
    if (!out_layout) return false;
    memset(out_layout, 0, sizeof(*out_layout));
    if (width <= 0) width = 540;
    if (height <= 0) height = 300;

    ensure_clay_ready(width, height + 64);
    Clay_BeginLayout();

    CLAY(CLAY_ID("GhRoot"), {
        .layout = {
            .layoutDirection = CLAY_TOP_TO_BOTTOM,
            .sizing = { CLAY_SIZING_FIXED((float)width), CLAY_SIZING_FIXED((float)height) },
            .padding = { 22, 22, 18, 18 },
            .childGap = 12
        }
    }) {
        CLAY(CLAY_ID("GhHdr"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIT() },
                .childGap = 4
            }
        }) {
            CLAY(CLAY_ID("GhTitle"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(24) } } }) {}
            CLAY(CLAY_ID("GhSubtitle"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(18) } } }) {}
        }

        CLAY(CLAY_ID("GhCard"), {
            .layout = {
                .layoutDirection = CLAY_TOP_TO_BOTTOM,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_GROW() },
                .padding = { 16, 16, 14, 14 },
                .childGap = 8
            }
        }) {
            CLAY(CLAY_ID("GhStatus"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(22) } } }) {}
            CLAY(CLAY_ID("GhDetail"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_GROW() } } }) {}
            if (mode == ZC_GH_CLAY_MODE_DEVICE_CODE) {
                CLAY(CLAY_ID("GhCodeRow"), {
                    .layout = {
                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                        .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(34) },
                        .childGap = 8,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    }
                }) {
                    CLAY(CLAY_ID("GhCodeLbl"), { .layout = { .sizing = { CLAY_SIZING_FIXED(48), CLAY_SIZING_FIXED(34) } } }) {}
                    CLAY(CLAY_ID("GhCodeBox"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(34) } } }) {}
                }
            } else if (mode == ZC_GH_CLAY_MODE_TOKEN_INPUT) {
                CLAY(CLAY_ID("GhTokenRow"), {
                    .layout = {
                        .layoutDirection = CLAY_LEFT_TO_RIGHT,
                        .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(26) },
                        .childGap = 8,
                        .childAlignment = { .y = CLAY_ALIGN_Y_CENTER }
                    }
                }) {
                    CLAY(CLAY_ID("GhTokenLbl"), { .layout = { .sizing = { CLAY_SIZING_FIXED(48), CLAY_SIZING_FIXED(26) } } }) {}
                    CLAY(CLAY_ID("GhTokenBox"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(26) } } }) {}
                    CLAY(CLAY_ID("GhTokenPaste"), { .layout = { .sizing = { CLAY_SIZING_FIXED(60), CLAY_SIZING_FIXED(26) } } }) {}
                }
            }
        }

        CLAY(CLAY_ID("GhBtnRow"), {
            .layout = {
                .layoutDirection = CLAY_LEFT_TO_RIGHT,
                .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(30) },
                .childGap = 10
            }
        }) {
            CLAY(CLAY_ID("GhBtnPrimary"), { .layout = { .sizing = { CLAY_SIZING_FIXED(178), CLAY_SIZING_FIXED(30) } } }) {}
            CLAY(CLAY_ID("GhBtnSecondary"), { .layout = { .sizing = { CLAY_SIZING_GROW(), CLAY_SIZING_FIXED(30) } } }) {}
            CLAY(CLAY_ID("GhBtnClose"), { .layout = { .sizing = { CLAY_SIZING_FIXED(96), CLAY_SIZING_FIXED(30) } } }) {}
        }
    }

    Clay_EndLayout(0);

    out_layout->rc_title = zc_get_clay_rect(CLAY_ID("GhTitle"));
    out_layout->rc_subtitle = zc_get_clay_rect(CLAY_ID("GhSubtitle"));
    out_layout->rc_card = zc_get_clay_rect(CLAY_ID("GhCard"));
    out_layout->rc_status = zc_get_clay_rect(CLAY_ID("GhStatus"));
    out_layout->rc_detail = zc_get_clay_rect(CLAY_ID("GhDetail"));
    if (mode == ZC_GH_CLAY_MODE_DEVICE_CODE) {
        out_layout->rc_code_lbl = zc_get_clay_rect(CLAY_ID("GhCodeLbl"));
        out_layout->rc_code_box = zc_get_clay_rect(CLAY_ID("GhCodeBox"));
    } else if (mode == ZC_GH_CLAY_MODE_TOKEN_INPUT) {
        out_layout->rc_token_lbl = zc_get_clay_rect(CLAY_ID("GhTokenLbl"));
        out_layout->rc_token_box = zc_get_clay_rect(CLAY_ID("GhTokenBox"));
        out_layout->rc_token_paste = zc_get_clay_rect(CLAY_ID("GhTokenPaste"));
    }
    out_layout->rc_btn_primary = zc_get_clay_rect(CLAY_ID("GhBtnPrimary"));
    out_layout->rc_btn_secondary = zc_get_clay_rect(CLAY_ID("GhBtnSecondary"));
    out_layout->rc_btn_close = zc_get_clay_rect(CLAY_ID("GhBtnClose"));

    RECT rc_root = zc_get_clay_rect(CLAY_ID("GhRoot"));
    out_layout->dialog_width = width;
    out_layout->dialog_height = (rc_root.bottom > 0) ? rc_root.bottom : height;
    return true;
}
