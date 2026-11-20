/* zumablends.h - Standalone 33 Affinity Blend Modes Engine for Zuma Deluxe
 *
 * Modular hybrid DLL: works independently on vanilla layers 0..4, with
 * zumapriority.dll (layers 0..20), and/or with zumaoverlay.dll (overlay stack).
 */
#ifndef ZUMABLENDS_H
#define ZUMABLENDS_H

#include <stdint.h>

#define ZBL_API_VERSION 1

#ifdef ZBL_BUILD
#  define ZBL_API __declspec(dllexport) __stdcall
#else
#  define ZBL_API __declspec(dllimport) __stdcall
#endif

typedef struct ZBL_Rect {
    int x;
    int y;
    int w;
    int h;
} ZBL_Rect;

typedef struct ZBL_Sites {
    uint32_t draw_image;     /* Graphics::DrawImage(img, x, y) ret 0xC */
    uint32_t set_draw_mode;  /* Graphics::SetDrawMode(mode) ret 4      */
} ZBL_Sites;

/* Full 33 Affinity Blend Modes (0..32) */
enum {
    /* Category 1: Normal / Standard */
    ZBL_BLEND_NORMAL          = 0,
    ZBL_BLEND_PIGMENT         = 1,

    /* Category 2: Darken */
    ZBL_BLEND_DARKEN          = 2,
    ZBL_BLEND_MULTIPLY        = 3,
    ZBL_BLEND_COLOR_BURN      = 4,
    ZBL_BLEND_LINEAR_BURN     = 5,
    ZBL_BLEND_DARKER_COLOR    = 6,

    /* Category 3: Lighten */
    ZBL_BLEND_LIGHTEN         = 7,
    ZBL_BLEND_SCREEN          = 8,
    ZBL_BLEND_COLOR_DODGE     = 9,
    ZBL_BLEND_ADD             = 10,
    ZBL_BLEND_LIGHTER_COLOR   = 11,

    /* Category 4: Contrast */
    ZBL_BLEND_OVERLAY         = 12,
    ZBL_BLEND_SOFT_LIGHT      = 13,
    ZBL_BLEND_HARD_LIGHT      = 14,
    ZBL_BLEND_VIVID_LIGHT     = 15,
    ZBL_BLEND_LINEAR_LIGHT    = 16,
    ZBL_BLEND_PIN_LIGHT       = 17,
    ZBL_BLEND_HARD_MIX        = 18,

    /* Category 5: Comparative */
    ZBL_BLEND_DIFFERENCE      = 19,
    ZBL_BLEND_EXCLUSION       = 20,
    ZBL_BLEND_SUBTRACT        = 21,
    ZBL_BLEND_DIVIDE          = 22,

    /* Category 6: Component / HSL */
    ZBL_BLEND_HUE             = 23,
    ZBL_BLEND_SATURATION      = 24,
    ZBL_BLEND_COLOR           = 25,
    ZBL_BLEND_LUMINOSITY      = 26,

    /* Category 7: Specialized */
    ZBL_BLEND_AVERAGE         = 27,
    ZBL_BLEND_NEGATION        = 28,
    ZBL_BLEND_REFLECT         = 29,
    ZBL_BLEND_GLOW            = 30,
    ZBL_BLEND_CONTRAST_NEGATE = 31,

    /* Category 8: Utility / Masking */
    ZBL_BLEND_ERASE           = 32,

    ZBL_BLEND_MAX             = 32
};

#ifdef __cplusplus
extern "C" {
#endif

int  ZBL_API ZBL_IsActive(void);
void ZBL_API ZBL_Init(const ZBL_Sites *sites);
void ZBL_API ZBL_ResetLevelCache(void);
int  ZBL_API ZBL_ParseBlendName(const char *name);
int  ZBL_API ZBL_HwBlendHook(void *dev);
void ZBL_API ZBL_DrawNode(void *node, void *g, void *img, int x, int y);
void ZBL_API ZBL_BlendImage(void *g, void *img, int x, int y, int blend_mode);
void ZBL_API ZBL_BlendImageRect(void *g, void *img, const ZBL_Rect *dst_rect, const ZBL_Rect *src_rect, int blend_mode);

#ifdef __cplusplus
}
#endif

#endif /* ZUMABLENDS_H */
