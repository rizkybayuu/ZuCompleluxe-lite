/*
 * zumaachievement.h - Public API for ZuCompleluxe Achievements, Trophies & Rewards Engine
 *
 * Exports are intentionally C-callable and independent of sibling sidecar DLLs.
 * Callers load zumaachievement.dll optionally via GetModuleHandleA/GetProcAddress.
 */
#ifndef ZUMAACHIEVEMENT_H
#define ZUMAACHIEVEMENT_H

#ifdef __cplusplus
extern "C" {
#endif

#ifdef ZAC_BUILD
#  define ZAC_API __declspec(dllexport)
#else
#  define ZAC_API __declspec(dllimport)
#endif

#define ZAC_TOTAL_ACHIEVEMENTS  85
#define ZAC_TOTAL_ICON_SLOTS    48
#define ZAC_MAX_POINTS          2755

/* Returns 1 when zumaachievement.dll is active (0 if disabled in DLL Checker/config). */
ZAC_API int __cdecl ZAC_IsActive(void);

/* Returns number of unlocked achievements for the active profile (0..85). */
ZAC_API int __cdecl ZAC_GetUnlockedCount(void);

/* Returns total Trophy Points for the active profile (0..2755). */
ZAC_API int __cdecl ZAC_GetTotalPoints(void);

/* Returns Main Menu trophy mastery tier (0=Stone, 1=Bronze, 2=Silver, 3=Gold, 4=Platinum, 5=Cosmic). */
ZAC_API int __cdecl ZAC_GetMasteryTier(void);

/* Optional external event hook for sibling sidecars (e.g. "portal_kill", "credits_watch", "gap_shot"). */
ZAC_API void __cdecl ZAC_NotifyEvent(const char *event_id, int value);

/* Opens/closes overlay modal programmatically (0=Close, 1=Achievements, 2=Rewards). */
ZAC_API void __cdecl ZAC_OpenScreen(int mode);

/* Forces immediate hot-reload of properties/layout.xml Achievement & Rewards sections. */
ZAC_API int __cdecl ZAC_ReloadLayout(void);

/* Returns non-zero when the Achievements (1) or Rewards (2) modal overlay is open. */
ZAC_API int __cdecl ZAC_IsModalOpen(void);

/* Returns the active modal backdrop SexyAppBase Image* (or NULL if closed/not loaded). */
ZAC_API void *__cdecl ZAC_GetActiveBackdrop(void);

/* Returns 1 when an achievement toast is currently queued/visible and needs rendering. */
ZAC_API int __cdecl ZAC_HasActiveToast(void);

/* Draws the active toast directly onto root Graphics in full framebuffer (0..W, 0..H) coords. */
ZAC_API void __cdecl ZAC_DrawGlobalToast(void *g);

/* Draws styled/animated MainMenu Welcome text in-place; returns 1 if handled, 0 for vanilla. */
ZAC_API int __cdecl ZAC_DrawStyledWelcomeText(void *g, const void *msvc_str, int x, int y);

/* Returns cached 32x32 ARGB hardware HCURSOR when PERK_CURSOR is equipped, else NULL. */
ZAC_API void *__cdecl ZAC_GetCustomCursor(int cursor_num);

/* Returns 1 when MUT_CHAOS12 is active and zumaextracolor.dll is loaded. */
ZAC_API int __cdecl ZAC_IsChaos12Active(void);

/* Returns 1 when MUT_GLYPHS (Golden Glyphs) mutator is equipped and unlocked. */
ZAC_API int __cdecl ZAC_IsGoldenGlyphsActive(void);

#ifdef __cplusplus
}
#endif

#endif /* ZUMAACHIEVEMENT_H */
