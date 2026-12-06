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

#ifdef __cplusplus
}
#endif

#endif /* ZUMAEXTRASKIN_H */
