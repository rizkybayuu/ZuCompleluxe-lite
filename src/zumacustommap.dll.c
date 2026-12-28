#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include "zuma_abi.h"
#include "zuma_conf_path.h"
#include "zuma_hook_util.h"

/*
 * zumacustommap.dll - Gauntlet Custom Map & Skin Sidecar for Zuma Deluxe
 *
 * Implements Option 1 (Rabbit first, natural progression):
 * - Discovers custom maps parsed from levels/levels.xml that are NOT in StageProgression.
 * - Dynamically expands Gauntlet board count so carousel navigates vanilla + custom maps.
 * - Provides LevelDesc ID and DisplayName to PracticeScreen::SyncLevel.
 * - Preserves natural progression: beating 7 stages in Gauntlet unlocks Eagle, 14 Jaguar, 21 Sun God.
 * - Renders Gauntlet status tags (neutralizing legacy .zcm Cave D "CUSTOM MAP" once resolved):
 *     * "CUSTOM MAP"        (green  #00FF00)
 *     * "CUSTOM SKIN"       (cyan   #00EBFF) via zumaextraskin.dll ZEV_IsPracticeSkinCustom
 *     * "CUSTOM MAP & SKIN" (orchid #FF82FF)
 */

#define MAX_CUSTOM_MAPS 256

/* Logging: writes to zumatest.log if present in game directory */
static void logf_(const char *fmt, ...)
{
    char gdir[MAX_PATH] = {0};
    char logpath[MAX_PATH] = {0};
    zuma_get_game_dir(gdir, MAX_PATH);
    FILE *f = NULL;
    if (gdir[0] && strlen(gdir) + 16 < MAX_PATH) {
        snprintf(logpath, sizeof(logpath), "%s\\zumatest.log", gdir);
        if (GetFileAttributesA(logpath) != INVALID_FILE_ATTRIBUTES) f = fopen(logpath, "a");
    }
    if (!f && GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES) {
        f = fopen("zumatest.log", "a");
    }
    if (!f) return;
    fprintf(f, "[%8lu][CustomMap] ", (unsigned long)GetTickCount());
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

typedef struct {
    int levelDescIndex; /* 0-based index into LevelMgr.mLevels (vector<LevelDesc>) */
} CustomMapEntry;

static int g_V = 0x7FFFFFFF; /* Initialized to 0x7FFFFFFF per architect specification */
static void** g_ppApp_override = NULL;

static void** zcm_get_app_global(void) {
    if (g_ppApp_override) return g_ppApp_override;
    void** p = zhu_get_app_ptr(logf_);
    if (p) return p;
    return zuma_abi_is_vc80() ? NULL : (void**)0x0057EF00;
}

static CustomMapEntry s_customMaps[MAX_CUSTOM_MAPS];
static int s_customMapCount = 0;
static int s_customMapsBuilt = 0;

/* Helper: read C string from MSVC std::string (28 bytes / 0x1C) */
static const char* GetStdStringCStr(const void* pStr) {
    if (!pStr) return "";
    const char* base = (const char*)pStr;
    size_t res = *(const size_t*)(base + 0x18);
    if (res < 16) {
        return base + 0x04;
    } else {
        const char* const* ppBuf = (const char* const*)(base + 0x04);
        return ppBuf ? *ppBuf : "";
    }
}

/* Helper: read string length from MSVC std::string */
static size_t GetStdStringSize(const void* pStr) {
    if (!pStr) return 0;
    return *(const size_t*)((const char*)pStr + 0x14);
}

/* Build list of custom maps from LevelMgr */
static void BuildCustomMapsIfNeeded(void* pLevelMgrOpt) {
    if (s_customMapsBuilt) return;

    void* pLevelMgr = pLevelMgrOpt;
    void** ppApp = zcm_get_app_global();
    if (!pLevelMgr) {
        void* pApp = ppApp ? *ppApp : NULL;
        if (pApp) {
            pLevelMgr = zhu_app_level_mgr(pApp);
        }
    }
    if (!pLevelMgr) {
        logf_("BuildCustomMaps: LevelMgr* is NULL (ppApp=%p)", ppApp);
        return;
    }

    /* vector<LevelDesc> at LevelMgr + 0x2C (sizeof LevelDesc == 0x220) */
    char* pDescStart = *(char**)((char*)pLevelMgr + 0x2C);
    char* pDescEnd   = *(char**)((char*)pLevelMgr + 0x30);
    if (!pDescStart || !pDescEnd || pDescEnd <= pDescStart) {
        logf_("BuildCustomMaps: LevelDesc vector invalid (start=%p, end=%p)", pDescStart, pDescEnd);
        return;
    }

    int totalLevels = (int)((pDescEnd - pDescStart) / 0x220);

    /* vector<std::string> (StageProgression vanilla boards) at LevelMgr + 0x8C (sizeof std::string == 0x1C) */
    char* pProgStart = *(char**)((char*)pLevelMgr + 0x8C);
    char* pProgEnd   = *(char**)((char*)pLevelMgr + 0x90);
    int numVanillaBoards = 0;
    if (pProgStart && pProgEnd && pProgEnd > pProgStart) {
        numVanillaBoards = (int)((pProgEnd - pProgStart) / 0x1C);
    }

    logf_("BuildCustomMaps: scanning LevelMgr %p (totalLevels=%d, vanillaBoards=%d)",
          pLevelMgr, totalLevels, numVanillaBoards);

    s_customMapCount = 0;

    for (int i = 0; i < totalLevels; i++) {
        char* pDesc = pDescStart + i * 0x220;
        const void* pIdStr = pDesc + 0x04;
        const char* idCStr = GetStdStringCStr(pIdStr);
        size_t idLen = GetStdStringSize(pIdStr);

        if (idLen == 0 || !idCStr || !idCStr[0]) continue;

        /* Check if this ID is in StageProgression vanilla boards */
        int isVanilla = 0;
        for (int v = 0; v < numVanillaBoards; v++) {
            const void* pVanillaStr = pProgStart + v * 0x1C;
            const char* vCStr = GetStdStringCStr(pVanillaStr);
            if (strcmp(idCStr, vCStr) == 0) {
                isVanilla = 1;
                break;
            }
        }
        if (isVanilla) continue;

        /* Deduplicate: multiple <Level> elements can reference the same graphics/board id */
        int alreadyExists = 0;
        for (int c = 0; c < s_customMapCount; c++) {
            char* pExistingDesc = pDescStart + s_customMaps[c].levelDescIndex * 0x220;
            const char* existingId = GetStdStringCStr(pExistingDesc + 0x04);
            if (strcmp(idCStr, existingId) == 0) {
                alreadyExists = 1;
                break;
            }
        }
        if (alreadyExists) continue;

        /* Add to custom maps list */
        if (s_customMapCount < MAX_CUSTOM_MAPS) {
            s_customMaps[s_customMapCount].levelDescIndex = i;

            const void* pNameStr = pDesc + 0x20;
            const char* nameCStr = GetStdStringSize(pNameStr) > 0 ? GetStdStringCStr(pNameStr) : idCStr;

            logf_("Custom map #%d: id='%s', dispName='%s', levelDescIndex=%d",
                  s_customMapCount, idCStr, nameCStr, i);

            s_customMapCount++;
        }
    }

    logf_("BuildCustomMaps complete: %d custom map(s) registered", s_customMapCount);
    s_customMapsBuilt = 1;
}

/* Export: AdjustCount for Hook A */
__declspec(dllexport) int __cdecl zcm_AdjustCount(int items) {
    BuildCustomMapsIfNeeded(NULL);
    int keep_all_vanilla = 0;
    void** ppApp = zcm_get_app_global();
    void* pApp = ppApp ? *ppApp : NULL;
    void* pLevelMgr = pApp ? zhu_app_level_mgr(pApp) : NULL;
    if (pLevelMgr) {
        char* pProgStart = *(char**)((char*)pLevelMgr + 0x8C);
        char* pProgEnd   = *(char**)((char*)pLevelMgr + 0x90);
        int numVanillaBoards = (pProgStart && pProgEnd && pProgEnd > pProgStart)
            ? (int)((pProgEnd - pProgStart) / 0x1C) : 0;
        if (numVanillaBoards > 0 && items == numVanillaBoards) {
            const char* last_id = GetStdStringCStr(pProgStart + (numVanillaBoards - 1) * 0x1C);
            if (numVanillaBoards == 1 ||
                (last_id && _stricmp(last_id, "space") != 0 && _stricmp(last_id, "dummy") != 0)) {
                keep_all_vanilla = 1;
            }
        }
    }
    int total_vanilla_slots = keep_all_vanilla ? (items + 1) : items;
    g_V = total_vanilla_slots - 1;
    int newCount = total_vanilla_slots + s_customMapCount;
    logf_("zcm_AdjustCount(items=%d, keep_all=%d) -> g_V=%d, returning %d (custom=%d)",
          items, keep_all_vanilla, g_V, newCount, s_customMapCount);
    return newCount;
}

/* Export: GetSrcId for Hook B */
__declspec(dllexport) const void* __cdecl zcm_GetSrcId(int idx) {
    if (idx < 0 || idx >= s_customMapCount) {
        logf_("zcm_GetSrcId(idx=%d) -> OUT OF BOUNDS (count=%d)", idx, s_customMapCount);
        return NULL;
    }
    void** ppApp = zcm_get_app_global();
    void* pApp = ppApp ? *ppApp : NULL;
    if (!pApp) return NULL;
    void* pLevelMgr = zhu_app_level_mgr(pApp);
    if (!pLevelMgr) return NULL;
    char* pDescStart = *(char**)((char*)pLevelMgr + 0x2C);
    if (!pDescStart) return NULL;

    char* pDesc = pDescStart + s_customMaps[idx].levelDescIndex * 0x220;
    const void* pIdStr = pDesc + 0x04;
    logf_("zcm_GetSrcId(idx=%d) -> id='%s' (pDesc=%p, &mId=%p)",
          idx, GetStdStringCStr(pIdStr), pDesc, pIdStr);
    return pIdStr;
}

/* Export: GetSrcName for Hook B */
__declspec(dllexport) const void* __cdecl zcm_GetSrcName(int idx) {
    if (idx < 0 || idx >= s_customMapCount) {
        logf_("zcm_GetSrcName(idx=%d) -> OUT OF BOUNDS (count=%d)", idx, s_customMapCount);
        return NULL;
    }
    void** ppApp = zcm_get_app_global();
    void* pApp = ppApp ? *ppApp : NULL;
    if (!pApp) return NULL;
    void* pLevelMgr = zhu_app_level_mgr(pApp);
    if (!pLevelMgr) return NULL;
    char* pDescStart = *(char**)((char*)pLevelMgr + 0x2C);
    if (!pDescStart) return NULL;

    char* pDesc = pDescStart + s_customMaps[idx].levelDescIndex * 0x220;
    const void* pNameStr = pDesc + 0x20;
    const void* pRet = (GetStdStringSize(pNameStr) > 0) ? pNameStr : (pDesc + 0x04);
    logf_("zcm_GetSrcName(idx=%d) -> dispName='%s'",
          idx, GetStdStringCStr(pRet));
    return pRet;
}

/* Export: GetV for Hook B, C, D */
static int s_loggedV = -1;
__declspec(dllexport) int __cdecl zcm_GetV(void) {
    if (g_V != s_loggedV) {
        logf_("zcm_GetV() -> %d", g_V);
        s_loggedV = g_V;
    }
    return g_V;
}

/* Export: GetVPtr for backwards compatibility */
__declspec(dllexport) int* __cdecl zcm_GetVPtr(void) {
    return &g_V;
}

/* Export: Optional dynamic ZumaApp pointer setter */
__declspec(dllexport) void __cdecl zcm_SetAppPtr(void** ppApp) {
    if (ppApp) g_ppApp_override = ppApp;
}

/* Native GCC thiscall function pointer types for LevelMgr methods */
typedef void* (__attribute__((thiscall)) *fn_GetLevelDesc_t)(void* this_ptr, const void* pIdStr, int diff);
typedef void* (__attribute__((thiscall)) *fn_PickRandom_t)(void* this_ptr, int diff, int num, void* pProf, void* pRecent);
typedef void* (__attribute__((thiscall)) *fn_PickGauntlet_t)(void* this_ptr, int diff, int num, void* pProf);

/* Helper: invoke __thiscall with 2 arguments (LevelMgr::GetLevelDesc) */
static void* CallThiscallGetLevelDesc(void* fn, void* this_ptr, const void* pIdStr, int diff) {
    fn_GetLevelDesc_t f = (fn_GetLevelDesc_t)fn;
    return f(this_ptr, pIdStr, diff);
}

/* Helper: invoke __thiscall with 4 arguments (LevelMgr::PickRandomLevel) */
static void* CallThiscallPickRandom(void* fn, void* this_ptr, int diff, int num, void* pProf, void* pRecent) {
    fn_PickRandom_t f = (fn_PickRandom_t)fn;
    return f(this_ptr, diff, num, pProf, pRecent);
}

/* Helper: invoke __thiscall with 3 arguments (LevelMgr::PickGauntletLevel) */
static void* CallThiscallPickGauntlet(void* fn, void* this_ptr, int diff, int num, void* pProf) {
    fn_PickGauntlet_t f = (fn_PickGauntlet_t)fn;
    return f(this_ptr, diff, num, pProf);
}

/* Helper: check if a board ID belongs to a registered custom map */
static int IsCustomMapId(const char* key) {
    if (!key || !key[0]) return 0;
    for (int i = 0; i < s_customMapCount; i++) {
        const void* pIdStr = zcm_GetSrcId(i);
        const char* idCStr = GetStdStringCStr(pIdStr);
        if (idCStr && strcmp(idCStr, key) == 0) return 1;
    }
    return 0;
}

/* Helper: check if a board ID is in the recent list */
static int IsInRecentList(void* pRecentList, const char* id) {
    if (!pRecentList || !id || !id[0]) return 0;
    int size = *(const int*)((const char*)pRecentList + 8);
    if (size <= 0) return 0;
    void* head = *(void**)((const char*)pRecentList + 4);
    if (!head) return 0;
    void* node = *(void**)((const char*)head + 0);
    int safety = 0;
    while (node && node != head && safety++ < 32) {
        const char* nodeStr = GetStdStringCStr((const char*)node + 8);
        if (nodeStr && strcmp(nodeStr, id) == 0) {
            return 1;
        }
        node = *(void**)((const char*)node + 0);
    }
    return 0;
}

/* In-order traversal of UserProfile+0x3c std::map to collect unlocked vanilla board IDs.
 * MSVC 7.1 std::_Tree_nod layout:
 *   +0x00: void* left
 *   +0x04: void* parent
 *   +0x08: void* right
 *   +0x0C: std::pair<const std::string, PracticeBoardStats> (first = std::string at +0x0C)
 *   +0x2C: char _Color
 *   +0x2D: char _Isnil (1 if nil/head sentinel, 0 if data node)
 */
static void CollectUnlockedVanillaBoards(void* node, void* head, const char** outKeys, int* pCount, int maxCount) {
    if (!node || node == head || *(const char*)((const char*)node + 0x2D) != 0) return;
    void* left = *(void**)((char*)node + 0x00);
    CollectUnlockedVanillaBoards(left, head, outKeys, pCount, maxCount);
    if (*pCount < maxCount) {
        const char* key = GetStdStringCStr((const char*)node + 0x0C);
        if (key && key[0] && strcmp(key, "random") != 0 && strcmp(key, "sequence") != 0 && !IsCustomMapId(key)) {
            outKeys[(*pCount)++] = key;
        }
    }
    void* right = *(void**)((char*)node + 0x08);
    CollectUnlockedVanillaBoards(right, head, outKeys, pCount, maxCount);
}

/* Helper: check if UserProfile is the DevTester virtual profile */
static int IsDevTesterProfile(void* pProfile) {
    if (!pProfile) return 0;
    const char* name = GetStdStringCStr(pProfile);
    if (name && strcmp(name, "DevTester") == 0) return 1;
    return 0;
}

/* Build full candidate pool of std::string pointers for Gauntlet board selection */
static int BuildGauntletCandidates(
    void* pLevelMgr,
    void* pProfile,
    const void** outCandidates,
    int maxCandidates,
    int* pNumVanilla
) {
    if (!pLevelMgr || !outCandidates || maxCandidates <= 0) return 0;

    BuildCustomMapsIfNeeded(pLevelMgr);

    char* pProgStart = *(char**)((char*)pLevelMgr + 0x8C);
    char* pProgEnd   = *(char**)((char*)pLevelMgr + 0x90);
    int numProg = (pProgStart && pProgEnd && pProgEnd > pProgStart) ? (int)((pProgEnd - pProgStart) / 0x1C) : 0;

    int count = 0;
    int isDev = IsDevTesterProfile(pProfile);

    /* Check if profile has unlocked vanilla boards (only for non-DevTester profiles) */
    const char* unlockedKeys[64];
    int numUnlocked = 0;
    if (pProfile && !isDev) {
        void* pMap = (char*)pProfile + 0x3c;
        void* head = *(void**)((char*)pMap + 4);
        if (head) {
            void* root = *(void**)((char*)head + 4);
            CollectUnlockedVanillaBoards(root, head, unlockedKeys, &numUnlocked, 64);
        }
    }

    if (isDev) {
        /* DevTester: ALL boards from StageProgression are unconditionally unlocked (excluding boss 'space') */
        for (int v = 0; v < numProg && count < maxCandidates; v++) {
            const void* pVStr = pProgStart + v * 0x1C;
            const char* vCStr = GetStdStringCStr(pVStr);
            if (vCStr && vCStr[0] && strcmp(vCStr, "space") != 0) {
                outCandidates[count++] = pVStr;
            }
        }
    } else if (numUnlocked > 0) {
        /* Normal profile: ONLY vanilla boards that the player has unlocked in Adventure mode */
        for (int u = 0; u < numUnlocked && count < maxCandidates; u++) {
            const char* key = unlockedKeys[u];
            /* Find matching std::string in StageProgression */
            for (int v = 0; v < numProg; v++) {
                const void* pVStr = pProgStart + v * 0x1C;
                const char* vCStr = GetStdStringCStr(pVStr);
                if (vCStr && strcmp(vCStr, key) == 0) {
                    outCandidates[count++] = pVStr;
                    break;
                }
            }
        }
    } else {
        /* Normal profile with 0 vanilla boards unlocked: 0 vanilla boards added */
    }

    if (pNumVanilla) *pNumVanilla = count;

    /* Add custom maps (skip if already in outCandidates) */
    for (int c = 0; c < s_customMapCount && count < maxCandidates; c++) {
        const void* pCustomId = zcm_GetSrcId(c);
        if (pCustomId) {
            const char* cId = GetStdStringCStr(pCustomId);
            int duplicate = 0;
            for (int k = 0; k < count; k++) {
                const char* existId = GetStdStringCStr(outCandidates[k]);
                if (existId && cId && strcmp(existId, cId) == 0) {
                    duplicate = 1;
                    break;
                }
            }
            if (!duplicate) {
                outCandidates[count++] = pCustomId;
            }
        }
    }

    logf_("BuildGauntletCandidates: total=%d (vanilla=%d, custom=%d, isDev=%d)",
          count, (pNumVanilla ? *pNumVanilla : 0), s_customMapCount, isDev);

    return count;
}

static void EnsureRandomSeeded(void) {
    static int s_seeded = 0;
    if (!s_seeded) {
        LARGE_INTEGER qpc;
        QueryPerformanceCounter(&qpc);
        srand((unsigned int)(GetTickCount() ^ qpc.LowPart ^ (GetCurrentProcessId() << 8)));
        s_seeded = 1;
    }
}

/* Export: Hook for Random Level selection (0x00419170 in Board::InitLevel) */
__declspec(dllexport) void* __cdecl zcm_PickRandomLevel(
    void* pLevelMgr,
    int difficulty,
    int level_num,
    void* pProfile,
    void* pRecentList,
    void* fnVanillaRandom,
    void* fnGetLevelDesc
) {
    EnsureRandomSeeded();
    BuildCustomMapsIfNeeded(pLevelMgr);

    if (!pLevelMgr) {
        return CallThiscallPickRandom(fnVanillaRandom, pLevelMgr, difficulty, level_num, pProfile, pRecentList);
    }

    const void* candidates[MAX_CUSTOM_MAPS + 64];
    int numVanilla = 0;
    int totalPool = BuildGauntletCandidates(pLevelMgr, pProfile, candidates, MAX_CUSTOM_MAPS + 64, &numVanilla);

    if (totalPool <= 0) {
        logf_("zcm_PickRandomLevel: candidate pool empty, delegating to vanilla");
        return CallThiscallPickRandom(fnVanillaRandom, pLevelMgr, difficulty, level_num, pProfile, pRecentList);
    }

    /* Pick a random board, retrying if in recent list */
    int pick = rand() % totalPool;
    if (totalPool > 1 && pRecentList) {
        for (int retry = 0; retry < 15; retry++) {
            const char* id = GetStdStringCStr(candidates[pick]);
            if (!IsInRecentList(pRecentList, id)) {
                break;
            }
            pick = rand() % totalPool;
        }
    }

    const void* pChosenIdStr = candidates[pick];
    const char* chosenId = GetStdStringCStr(pChosenIdStr);
    int isCustom = (pick >= numVanilla);

    logf_("zcm_PickRandomLevel: totalPool=%d (vanilla=%d, custom=%d), pick=%d -> id='%s' (isCustom=%d)",
          totalPool, numVanilla, s_customMapCount, pick, chosenId, isCustom);

    void* pDesc = CallThiscallGetLevelDesc(fnGetLevelDesc, pLevelMgr, pChosenIdStr, difficulty);
    if (!pDesc) {
        logf_("zcm_PickRandomLevel: WARNING GetLevelDesc returned NULL for '%s', falling back to vanilla", chosenId);
        return CallThiscallPickRandom(fnVanillaRandom, pLevelMgr, difficulty, level_num, pProfile, pRecentList);
    }

    return pDesc;
}

/* Export: Hook for Gauntlet progression level selection (0x00418F50 in Board::InitLevel) */
__declspec(dllexport) void* __cdecl zcm_PickGauntletLevel(
    void* pLevelMgr,
    int difficulty,
    int level_num,
    void* pProfile,
    void* fnVanillaGauntlet,
    void* fnGetLevelDesc
) {
    BuildCustomMapsIfNeeded(pLevelMgr);

    if (!pLevelMgr) {
        return CallThiscallPickGauntlet(fnVanillaGauntlet, pLevelMgr, difficulty, level_num, pProfile);
    }

    const void* candidates[MAX_CUSTOM_MAPS + 64];
    int numVanilla = 0;
    int totalPool = BuildGauntletCandidates(pLevelMgr, pProfile, candidates, MAX_CUSTOM_MAPS + 64, &numVanilla);

    if (totalPool <= 0) {
        logf_("zcm_PickGauntletLevel: candidate pool empty, delegating to vanilla");
        return CallThiscallPickGauntlet(fnVanillaGauntlet, pLevelMgr, difficulty, level_num, pProfile);
    }

    int cycleIdx = (level_num >= 0 ? level_num : 0) % totalPool;
    const void* pChosenIdStr = candidates[cycleIdx];
    const char* chosenId = GetStdStringCStr(pChosenIdStr);
    int isCustom = (cycleIdx >= numVanilla);

    logf_("zcm_PickGauntletLevel: level_num=%d, totalPool=%d (vanilla=%d, custom=%d) -> cycleIdx=%d ('%s', isCustom=%d)",
          level_num, totalPool, numVanilla, s_customMapCount, cycleIdx, chosenId, isCustom);

    void* pDesc = CallThiscallGetLevelDesc(fnGetLevelDesc, pLevelMgr, pChosenIdStr, difficulty);
    if (!pDesc) {
        logf_("zcm_PickGauntletLevel: WARNING GetLevelDesc returned NULL for '%s', falling back to vanilla", chosenId);
        return CallThiscallPickGauntlet(fnVanillaGauntlet, pLevelMgr, difficulty, 0, pProfile);
    }

    return pDesc;
}

/* ------------------------------ Dynamic Gauntlet Tag Rendering ------------------------------ */

typedef struct {
    uint32_t pad;
    union {
        char buf[16];
        const char *ptr;
    } u;
    uint32_t size;
    uint32_t res;
} ZcmMsvcStr;

static void init_ro_msvc_str(ZcmMsvcStr *s, const char *lit) {
    memset(s, 0, sizeof(*s));
    if (!lit) {
        s->res = 15u;
        return;
    }
    size_t len = strlen(lit);
    s->size = (uint32_t)len;
    if (len < 16u) {
        memcpy(s->u.buf, lit, len + 1u);
        s->res = 15u;
    } else {
        s->u.ptr = lit;
        s->res = (uint32_t)len + 1u;
    }
}

typedef void (__attribute__((thiscall)) *ZcmPracticeDrawFn)(void *ps, void *g);
typedef void (__attribute__((thiscall)) *ZcmSetFontFn)(void *g, void *font);
typedef void (__attribute__((thiscall)) *ZcmSetColorFn)(void *g, const int *rgba4);
typedef void (__attribute__((thiscall)) *ZcmDrawStringFn)(void *g, const void *msvc_str, int x, int y);
typedef int  (__cdecl *ZevIsPracticeSkinCustomFn)(const void *pPracticeScreen);

static ZHU_Hook          g_hkPracticeDraw     = {0};
static ZcmPracticeDrawFn g_origPracticeDraw   = NULL;
static ZcmSetFontFn      g_fnSetFont          = NULL;
static ZcmSetColorFn     g_fnSetColor         = NULL;
static ZcmDrawStringFn   g_fnDrawString       = NULL;
static void            **g_ppFontMain10Outline = NULL;

static const int32_t    *g_pCaveDTagX         = NULL;
static const int32_t    *g_pCaveDTagY         = NULL;
static int               g_cave_d_checked     = 0;
static int               g_cave_d_suppressed  = 0;
static int               g_draw_error_logged  = 0;

static void **resolve_main_exe_res_global_ptr(const char *res_id) {
    if (!res_id || !res_id[0]) return NULL;
    uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
    if (!base) return NULL;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);

    size_t id_len = strlen(res_id) + 1u;
    uint32_t str_va = 0;
    uintptr_t data_lo = 0, data_hi = 0;

    for (WORD s = 0; s < nt->FileHeader.NumberOfSections; s++) {
        uint8_t *sd = base + sec[s].VirtualAddress;
        DWORD sz = sec[s].Misc.VirtualSize ? sec[s].Misc.VirtualSize : sec[s].SizeOfRawData;
        if ((sec[s].Characteristics & IMAGE_SCN_MEM_WRITE) && !(sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE)) {
            if (strcmp((const char *)sec[s].Name, ".data") == 0) {
                data_lo = (uintptr_t)sd;
                data_hi = (uintptr_t)(sd + sz);
            }
        }
        if (!str_va && !(sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE) && sz >= id_len) {
            for (DWORD i = 0; i <= sz - (DWORD)id_len; i++) {
                if (memcmp(sd + i, res_id, id_len) == 0) {
                    str_va = (uint32_t)(uintptr_t)(sd + i);
                    break;
                }
            }
        }
    }
    if (!str_va) return NULL;

    uint8_t push_pat[5];
    push_pat[0] = 0x68;
    memcpy(push_pat + 1, &str_va, 4);

    for (WORD s = 0; s < nt->FileHeader.NumberOfSections; s++) {
        if (!(sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uint8_t *sd = base + sec[s].VirtualAddress;
        DWORD sz = sec[s].Misc.VirtualSize ? sec[s].Misc.VirtualSize : sec[s].SizeOfRawData;
        if (sz < 5u) continue;
        for (DWORD i = 0; i <= sz - 5u; i++) {
            if (memcmp(sd + i, push_pat, 5) != 0) continue;
            const uint8_t *ph = sd + i;
            for (DWORD j = 0; j < 96u && i + j + 6u <= sz; j++) {
                uint32_t gva = 0;
                if (ph[j] == 0xA3) {
                    memcpy(&gva, ph + j + 1, 4);
                } else if (ph[j] == 0x89 &&
                           (ph[j + 1] == 0x0D || ph[j + 1] == 0x15 || ph[j + 1] == 0x1D ||
                            ph[j + 1] == 0x2D || ph[j + 1] == 0x35 || ph[j + 1] == 0x3D)) {
                    memcpy(&gva, ph + j + 2, 4);
                }
                if (gva && (!data_lo || ((uintptr_t)gva >= data_lo && (uintptr_t)gva + sizeof(void *) <= data_hi))) {
                    return (void **)(uintptr_t)gva;
                }
            }
        }
    }
    return NULL;
}

static int cave_d_match_at(const uint8_t *p) {
    /* 7E|EB 56 53 68 00 FF 00 00 8D 4D ?? E8 */
    if ((p[0] != 0x7E && p[0] != 0xEB) ||
        p[1] != 0x56 || p[2] != 0x53 || p[3] != 0x68 ||
        p[4] != 0x00 || p[5] != 0xFF || p[6] != 0x00 || p[7] != 0x00 ||
        p[8] != 0x8D || p[9] != 0x4D || p[11] != 0xE8) {
        return 0;
    }
    /* Verify push imm32 (tag_y), push imm32 (tag_x), lea eax, [ebp+disp], push eax, mov ecx, esi */
    if (p[0x2A] != 0x68 || p[0x2F] != 0x68 ||
        p[0x34] != 0x8D || p[0x35] != 0x45 ||
        p[0x37] != 0x50 || p[0x38] != 0x89 || p[0x39] != 0xF1) {
        return 0;
    }
    return 1;
}

static void ensure_cave_d_tag_coords_and_suppress(void) {
    if (g_cave_d_checked) return;
    g_cave_d_checked = 1;

    uint8_t *base = (uint8_t *)GetModuleHandleA(NULL);
    if (!base) return;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);

    uint8_t *found = NULL;
    for (WORD s = 0; s < nt->FileHeader.NumberOfSections && !found; s++) {
        if (!(sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uint8_t *sd = base + sec[s].VirtualAddress;
        DWORD sz = sec[s].Misc.VirtualSize ? sec[s].Misc.VirtualSize : sec[s].SizeOfRawData;
        if (sz < 0x3Au) continue;
        for (DWORD i = 0; i <= sz - 0x3Au; i++) {
            if (cave_d_match_at(sd + i)) {
                found = sd + i;
                break;
            }
        }
    }

    if (!found) {
        logf_("Cave D signature not found (tag coords fallback to scaled 190,260)");
        return;
    }

    g_pCaveDTagY = (const int32_t *)(found + 0x2B);
    g_pCaveDTagX = (const int32_t *)(found + 0x30);

    int can_draw = (g_fnSetFont && g_fnSetColor && g_fnDrawString && g_ppFontMain10Outline);
    if (!can_draw) {
        logf_("Cave D found @ %p (x=%d, y=%d), leaving legacy draw active (missing draw fn/font)",
              found, (int)*g_pCaveDTagX, (int)*g_pCaveDTagY);
        return;
    }

    if (found[0] == 0xEB) {
        g_cave_d_suppressed = 1;
        logf_("Cave D @ %p already neutralized (x=%d, y=%d)",
              found, (int)*g_pCaveDTagX, (int)*g_pCaveDTagY);
        return;
    }

    DWORD oldp = 0;
    if (VirtualProtect(found, 1, PAGE_EXECUTE_READWRITE, &oldp)) {
        found[0] = 0xEB;
        VirtualProtect(found, 1, oldp, &oldp);
        FlushInstructionCache(GetCurrentProcess(), found - 0x20, 0x80);
        g_cave_d_suppressed = 1;
        logf_("Cave D @ %p neutralized (7E->EB) for dynamic tags (x=%d, y=%d)",
              found, (int)*g_pCaveDTagX, (int)*g_pCaveDTagY);
    } else {
        logf_("WARN: VirtualProtect failed on Cave D @ %p (err=%lu)", found, (unsigned long)GetLastError());
    }
}

static int query_is_custom_skin(const void *ps) {
    static ZevIsPracticeSkinCustomFn s_fn = NULL;
    static HMODULE s_last_mod = NULL;
    HMODULE hSkin = GetModuleHandleA("zumaextraskin.dll");
    if (!hSkin) {
        s_last_mod = NULL;
        s_fn = NULL;
        return 0;
    }
    if (hSkin != s_last_mod) {
        s_last_mod = hSkin;
        s_fn = (ZevIsPracticeSkinCustomFn)(uintptr_t)GetProcAddress(hSkin, "ZEV_IsPracticeSkinCustom");
    }
    if (!s_fn) return 0;
    return s_fn(ps) ? 1 : 0;
}

static void __attribute__((thiscall)) hk_Practice_Draw(void *ps, void *g) {
    if (g_origPracticeDraw) g_origPracticeDraw(ps, g);
    ensure_cave_d_tag_coords_and_suppress();

    const int vc80 = zuma_abi_is_vc80();
    if (!ps || !g || !g_fnSetFont || !g_fnSetColor || !g_fnDrawString ||
        !g_ppFontMain10Outline || IsBadReadPtr(g_ppFontMain10Outline, sizeof(void *)) ||
        !*g_ppFontMain10Outline) {
        return;
    }
    if (IsBadReadPtr(ps, vc80 ? 0x168u : 0x130u) || IsBadReadPtr(g, 0x50u)) return;

    int cur_idx    = *(const int *)((const uint8_t *)ps + (vc80 ? 0x120u : 0xECu));
    uint8_t locked = *(const uint8_t *)((const uint8_t *)ps + (vc80 ? 0x160u : 0x12Cu));

    int is_custom_map = (g_V != 0x7FFFFFFF && cur_idx > g_V) ? 1 : 0;
    int is_custom_skin = (!locked && cur_idx > 0) ? query_is_custom_skin(ps) : 0;
    if (!is_custom_map && !is_custom_skin) return;

    if (!g_cave_d_suppressed && is_custom_map) {
        /* Legacy Cave D already drew "CUSTOM MAP" and couldn't be patched; avoid double-draw */
        if (!g_draw_error_logged) {
            g_draw_error_logged = 1;
            logf_("WARN: Cave D not suppressed; skipping duplicate custom-map tag draw");
        }
        return;
    }

    const char *label = NULL;
    int col_rgba[4];
    if (is_custom_map && is_custom_skin) {
        label = "CUSTOM MAP & SKIN";
        col_rgba[0] = 255; col_rgba[1] = 130; col_rgba[2] = 255; col_rgba[3] = 255;
    } else if (is_custom_map) {
        label = "CUSTOM MAP";
        col_rgba[0] = 0; col_rgba[1] = 255; col_rgba[2] = 0; col_rgba[3] = 255;
    } else {
        label = "CUSTOM SKIN";
        col_rgba[0] = 0; col_rgba[1] = 235; col_rgba[2] = 255; col_rgba[3] = 255;
    }

    int tag_x = 190;
    int tag_y = 260;
    if (g_pCaveDTagX && g_pCaveDTagY) {
        tag_x = (int)*g_pCaveDTagX;
        tag_y = (int)*g_pCaveDTagY;
    } else {
        int ps_w = *(const int *)((const uint8_t *)ps + (vc80 ? 0x38u : 0x10u));
        int ps_h = *(const int *)((const uint8_t *)ps + (vc80 ? 0x3Cu : 0x14u));
        if (ps_w > 0 && ps_h > 0) {
            tag_x = (190 * ps_w + 320) / 640;
            tag_y = (260 * ps_h + 240) / 480;
        }
    }

    const uint32_t col_off = vc80 ? 0x30u : 0x20u;
    void *old_font = *(void **)((uint8_t *)g + 0x40u);
    int old_color[4];
    memcpy(old_color, (const uint8_t *)g + col_off, sizeof(old_color));

    ZcmMsvcStr s_tag;
    init_ro_msvc_str(&s_tag, label);
    g_fnSetFont(g, *g_ppFontMain10Outline);
    g_fnSetColor(g, col_rgba);
    g_fnDrawString(g, &s_tag, tag_x, tag_y);
    g_fnSetFont(g, old_font);
    g_fnSetColor(g, old_color);
}

static void init_tag_hooks(void) {
    static volatile LONG s_inited = 0;
    if (InterlockedCompareExchange(&s_inited, 1, 0) != 0) return;

    const int vc80 = zuma_abi_is_vc80();

    g_fnSetColor = (ZcmSetColorFn)(uintptr_t)zhu_find_unique_pattern(
        vc80
        ? "8B 44 24 04 8B 10 89 51 30 8B 50 04 89 51 34"
        : "55 8B EC 8B 45 08 8B 10 83 C1 20 89 11 8B 50 04",
        "Graphics::SetColor", logf_);
    g_fnSetFont = (ZcmSetFontFn)(uintptr_t)zhu_find_unique_pattern(
        vc80
        ? "8B 44 24 04 89 41 40 C2 04 00"
        : "55 8B EC 8B 45 08 89 41 40 5D C2 04 00",
        "Graphics::SetFont", logf_);
    g_fnDrawString = (ZcmDrawStringFn)(uintptr_t)zhu_find_unique_pattern(
        vc80
        ? "8B C1 83 78 40 00 74 24 8B 48 40 8B 11 56 8D 70 20 56 8D 70 30"
        : "55 8B EC 8B C1 8B 48 40 85 C9 74 1C 8B 11 56 8D 70 10",
        "Graphics::DrawString", logf_);

    const uint8_t *pDraw = NULL;
    if (vc80) {
        const uint8_t *ps_ctor = (const uint8_t *)zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 81 EC 84 00 00 00 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F1 89 75 D0 E8",
            "PracticeScreen::ctor", logf_);
        if (ps_ctor) {
            const uint8_t *vt_ins = zhu_find_pattern_in_range(ps_ctor + 0x20, 0x80, "C7 06 ?? ?? ?? 00");
            if (vt_ins) {
                void **ps_vt = *(void ***)(vt_ins + 2);
                if (ps_vt && !IsBadReadPtr(ps_vt, 30 * sizeof(void *))) {
                    pDraw = (const uint8_t *)ps_vt[26];
                }
            }
        }
    } else {
        pDraw = (const uint8_t *)zhu_find_unique_pattern(
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 64 89 25 00 00 00 00 81 EC BC 00 00 00",
            "PracticeScreen::Draw", logf_);
    }

    if (pDraw) {
        const uint8_t *font_ref = zhu_find_pattern_in_range(pDraw + 0x140, 0x40, "8B 1D ?? ?? ?? ?? 68 FF FF FF 00");
        if (font_ref) {
            g_ppFontMain10Outline = *(void ***)(font_ref + 2);
        }
    }
    if (!g_ppFontMain10Outline) {
        g_ppFontMain10Outline = resolve_main_exe_res_global_ptr("FONT_MAIN10OUTLINE");
    }

    if (pDraw && g_fnSetFont && g_fnSetColor && g_fnDrawString && g_ppFontMain10Outline) {
        if (zhu_install_trampoline(&g_hkPracticeDraw, (void *)(uintptr_t)pDraw, 5,
                                   (void *)hk_Practice_Draw, "PracticeScreen::Draw", logf_)) {
            g_origPracticeDraw = (ZcmPracticeDrawFn)g_hkPracticeDraw.trampoline;
        }
    }
    logf_("Tag hook init: pDraw=%p font=%p setFont=%p setCol=%p drawStr=%p hooked=%d",
          pDraw, g_ppFontMain10Outline, g_fnSetFont, g_fnSetColor, g_fnDrawString,
          g_origPracticeDraw ? 1 : 0);
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    (void)hinstDLL;
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        logf_("zumacustommap.dll loaded (Gauntlet Custom Map & Skin sidecar)");
        init_tag_hooks();
    }
    return TRUE;
}
