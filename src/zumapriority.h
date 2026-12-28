/* zumapriority.h - Unified Priority 0..20 Layer & Earthquake Bake Engine
 *
 * Manages Priority 0..20 for BOTH Images (<Sprite>, <Cutout>, Earthquake Bake)
 * AND Curve/Path elements (Balls, Shadows, Sparkles), with clean Z-order
 * interleaving (layers 0..9 before Frog, 10..20 after Frog).
 *
 * Modular hybrid DLL: works independently (normal DrawImage fallback) or combined
 * with zumablends.dll (33 Affinity blend modes) and zumawebpplayer.dll.
 */
#ifndef ZUMAPRIORITY_H
#define ZUMAPRIORITY_H

#include <stdint.h>

#define ZPR_API_VERSION 1
#define ZPR_PRI_MIN     5
#define ZPR_PRI_MAX     20
#define ZPR_NSLOTS      (ZPR_PRI_MAX - ZPR_PRI_MIN + 1)

#ifdef ZPR_BUILD
#  define ZPR_API __declspec(dllexport) __stdcall
#else
#  define ZPR_API __declspec(dllimport) __stdcall
#endif

typedef struct ZPR_Sites {
    uint32_t list_ctor;
    uint32_t list_dtor;
    uint32_t list_erase;
    uint32_t xml_draw;
    uint32_t draw_image;
    uint32_t set_draw_mode;
} ZPR_Sites;

#ifdef __cplusplus
extern "C" {
#endif

int   ZPR_API ZPR_IsActive(void);
void  ZPR_API ZPR_Init(const ZPR_Sites *sites);

void  ZPR_API ZPR_OnLoadBegin(void *holemgr);
void  ZPR_API ZPR_OnHoleMgrDestroy(void *holemgr);
void *ZPR_API ZPR_GetListBase(void *holemgr, int pri);

void  ZPR_API ZPR_DrawHigh(void *level, void *graphics);
void  ZPR_API ZPR_DrawLow(void *level, void *graphics);
void  ZPR_API ZPR_DrawBake(void *holemgr, void *graphics);
void  ZPR_API ZPR_OnStateDraw(int state);
void  ZPR_API ZPR_DrawLayerBalls(void *graphics, void *sparklemgr, int pri);

int   ZPR_API ZPR_GetPriRange(int *lo, int *hi);
void *ZPR_API ZPR_GetList(void *holemgr, int pri);

void  ZPR_API ZPR_SetSparkleUpdateCb(void (__cdecl *cb)(void));
void  ZPR_API ZPR_SetSparkleDrawCb(void (__cdecl *cb)(void *graphics, int prio));
void  ZPR_API ZPR_SetSuppressVanillaSparkleAdd(int suppress);

#ifdef __cplusplus
}
#endif

#endif /* ZUMAPRIORITY_H */
