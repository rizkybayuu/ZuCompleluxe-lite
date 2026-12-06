#ifndef ZUMACOLORRAMP_H
#define ZUMACOLORRAMP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#  ifdef ZCR_BUILD
#    define ZCR_API __declspec(dllexport)
#  else
#    define ZCR_API __declspec(dllimport)
#  endif
#else
#  define ZCR_API
#  ifndef __cdecl
#    define __cdecl
#  endif
#endif

/* Returns 1 when zumacolorramp.dll hooks are active (0 if disabled or hook failed). */
ZCR_API int __cdecl ZCR_IsActive(void);

/* Called from zumaextracolor.dll!ZEC_ApplyColors at level setup.
 * Initializes runtime snapshot, applies balanced start colors + RAM <Settings>
 * compensation, syncs zumaextracurve.dll if loaded, and returns start_colors (> 0)
 * when active, or 0 to fall back to static ZEC_NumColors behavior. */
ZCR_API int __cdecl ZCR_OnApplyLevel(uint8_t *level, int count, int isGauntlet);

#ifdef __cplusplus
}
#endif

#endif /* ZUMACOLORRAMP_H */
