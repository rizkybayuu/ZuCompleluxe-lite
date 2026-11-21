/* zumaextraoption.h - Extended In-Game Options Dialog Sidecar for Zuma Deluxe
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite
 * Adds "Animated WebP" (zumawebpplayer.dll) and "Colorblind Mode" (zumacolorblind.dll)
 * checkboxes directly below "3-D Hardware Acceleration" in OptionsDialog, persists
 * values in properties/zucomplexconf.inf ([ExtraOptions]), and dynamically locks and
 * grayscale-transforms any checkbox whose backing module is disabled or omitted.
 */
#ifndef ZUMAEXTRAOPTION_H
#define ZUMAEXTRAOPTION_H

#ifdef ZEO_BUILD
#  define ZEO_API __declspec(dllexport)
#else
#  define ZEO_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

int ZEO_API __cdecl ZEO_IsActive(void);

#ifdef __cplusplus
}
#endif

#endif /* ZUMAEXTRAOPTION_H */
