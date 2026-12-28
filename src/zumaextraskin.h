#ifndef ZUMAEXTRASKIN_H
#define ZUMAEXTRASKIN_H

#include <windows.h>

#ifdef ZEV_BUILD
#define ZEV_API __declspec(dllexport)
#else
#define ZEV_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

ZEV_API int WINAPI ZEV_IsActive(void);
ZEV_API int __cdecl ZEV_MatchWhen(const char *when_expr, const char *active_var);
ZEV_API const char * __cdecl ZEV_GetActiveVarForLevelDesc(const void *pLevelDesc);
ZEV_API int __cdecl ZEV_MatchWhenForActiveLevel(const char *when_expr);
ZEV_API int __cdecl ZEV_GetCurveOverride(const void *pLevelDesc, int curve_idx_1based, char *out_buf, int cap);
ZEV_API int __cdecl ZEV_GetSkullRotOverride(const void *pLevelDesc, int curve_idx_1based, int *out_rot);
ZEV_API int __cdecl ZEV_GetDirOverride(const void *pLevelDesc, char *out_buf, int cap);
ZEV_API int __cdecl ZEV_GetDispNameOverride(const void *pLevelDesc, char *out_buf, int cap);
ZEV_API int __cdecl ZEV_IsVariantCustom(const char *level_id, const char *var_id);
ZEV_API int __cdecl ZEV_IsPracticeSkinCustom(const void *pPracticeScreen);

#ifdef __cplusplus
}
#endif

#endif /* ZUMAEXTRASKIN_H */
