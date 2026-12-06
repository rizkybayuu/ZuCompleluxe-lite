#ifndef ZUMACUSTOMPATH_H
#define ZUMACUSTOMPATH_H

#ifdef __cplusplus
extern "C" {
#endif

#ifdef ZCP_BUILD
#define ZCP_API __declspec(dllexport)
#else
#define ZCP_API __declspec(dllimport)
#endif

/* Returns 1 when zumacustompath.dll hooks are active (0 if disabled in config). */
ZCP_API int __cdecl ZCP_IsActive(void);

/* Resolves a level base directory from id="..." and optional dir="..." into out (with trailing '/').
 * Returns 1 on non-empty output, 0 otherwise. */
ZCP_API int __cdecl ZCP_ResolveBaseDir(const char *level_id, const char *dir_attr, char *out, int cap);

/* Resolves a level asset path (image, curve, sprite, cutout, bgalpha, variant) against base_dir_or_id.
 * Supports ./, ../, /, @/, legacy levels/... prefixes, and subfolders, clamped at the game root.
 * Returns 1 on success, 0 on empty/invalid input. */
ZCP_API int __cdecl ZCP_ResolveAsset(const char *base_dir_or_id, const char *raw_attr, char *out, int cap);

/* Sanitizes a level ID (e.g. "../pack1/longrange") into a safe thumbnail stem without slashes or '..'.
 * Returns 1 on success, 0 on empty/invalid input. */
ZCP_API int __cdecl ZCP_SanitizeThumbId(const char *level_id, char *out, int cap);

#ifdef __cplusplus
}
#endif

#endif /* ZUMACUSTOMPATH_H */
