/* zumaextraadv.h - Extra Adventure (Multi-StageProgression) Engine for ZuLuxer */
#ifndef ZUMAEXTRAADV_H
#define ZUMAEXTRAADV_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#  ifdef ZUMAEXTRAADV_EXPORTS
#    define ZEA_API __declspec(dllexport) __cdecl
#  else
#    define ZEA_API __declspec(dllimport) __cdecl
#  endif
#else
#  define ZEA_API
#endif

/* Returns 1 when zumaextraadv.dll hooks are active (0 if disabled or failed). */
int ZEA_API ZEA_IsActive(void);

/* Returns the number of Extra Adventures parsed from levels/levels.xml
 * (excluding the primary Normal Adventure at index 0). */
int ZEA_API ZEA_GetExtraCount(void);

/* Returns active adventure index: 0 = Normal Adventure, 1..N = Extra Adventure. */
int ZEA_API ZEA_GetActiveIndex(void);

/* Returns active adventure id ("" when Normal, e.g. "spiral" for Spiral Edition). */
const char * ZEA_API ZEA_GetActiveAdventureId(void);

/* Returns active adventure display name ("" when Normal, e.g. "Spiral Edition"). */
const char * ZEA_API ZEA_GetActiveAdventureName(void);

/* When an Extra Adventure is active, writes the varN skin for (level_num, level_id)
 * into out (may be "" if that slot has no explicit var) and returns 1.
 * Returns 0 when Normal Adventure is active so zumaextraskin.dll uses primary vars. */
int ZEA_API ZEA_GetActiveAdventureVar(uint32_t level_num, const char *level_id, char *out, size_t cap);

/* Selects adventure index (0 = Normal, 1..N = Extra Adventure), swapping LevelMgr::mStages
 * and isolating profile progress (userdata/extraadv.ini). Returns 1 on success. */
int ZEA_API ZEA_SelectAdventure(int idx);

#ifdef __cplusplus
}
#endif

#endif /* ZUMAEXTRAADV_H */
