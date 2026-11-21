/* zumacolorblind.h - Colorblind Symbol Overlay & Ball Dimming Sidecar for Zuma Deluxe
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite
 * Overlays baSymbol.jpg (384x32, 32x32 per color) on track, bullet, powerup, and
 * frog-mouth balls and baDotSymbol.jpg (180x15, 15x15 per color) on the frog's
 * next-ball color indicator (baDotz), with 3D-acceleration-aware rotation and
 * reversible ~70% ball dimming for high symbol legibility across all 12 ball colors.
 */
#ifndef ZUMACOLORBLIND_H
#define ZUMACOLORBLIND_H

#ifdef ZCB_BUILD
#  define ZCB_API __declspec(dllexport)
#else
#  define ZCB_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

int  ZCB_API __cdecl ZCB_IsActive(void);
void ZCB_API __cdecl ZCB_SetEnabled(int enabled);
int  ZCB_API __cdecl ZCB_IsEnabled(void);

#ifdef __cplusplus
}
#endif

#endif /* ZUMACOLORBLIND_H */
