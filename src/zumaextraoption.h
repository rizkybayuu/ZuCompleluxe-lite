/* zumaextraoption.h - Extended In-Game Options & Adaptive 3-D Visual Acceleration Engine
 *
 * Part of ZuCompleluxe / ZuCompleluxe-lite
 * - Upgrades PopCap's legacy "3-D Hardware Acceleration" option to adaptive
 *   "3-D Visual Acceleration" ([ExtraOptions] Visual3D=1): keeps DirectDraw safely on
 *   high-speed 32-bit/16-bit system RAM surfaces (zero D3D7/WDDM PCIe lock stalls or
 *   >4 GB VRAM rejections) while enabling CPUID-dispatched (SSE2 + scalar fixed-point)
 *   2x2 bilinear software rotation, tinting, additive glow, rolling balls, shadows,
 *   menu sunburst rotation, and scaled+rotated frog zoom across ancient and modern GPUs.
 * - Adds "Animated WebP" (zumawebpplayer.dll) and "Colorblind Mode" (zumacolorblind.dll)
 *   checkboxes directly below "3-D Visual Acceleration" in OptionsDialog, persists
 *   values in properties/zucomplexconf.inf ([ExtraOptions]), and dynamically locks and
 *   grayscale-transforms any checkbox whose backing module is disabled or omitted.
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
int ZEO_API __cdecl ZEO_IsVisual3DEnabled(void);

#ifdef __cplusplus
}
#endif

#endif /* ZUMAEXTRAOPTION_H */
