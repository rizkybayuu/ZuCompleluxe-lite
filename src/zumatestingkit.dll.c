/* zumatestingkit.dll - Special Developer Testing Kit Sidecar for Zuma Deluxe
 *
 * Requirements:
 * 1. Active ONLY when "zumatest.log" exists in the root folder.
 * 2. Inactive/inert when "zumatest.log" is absent.
 * 3. Provides a virtual user "DevTester" directly beneath "(CREATE A NEW USER)" in UserDialog (Image 1).
 * 4. Text color of "DevTester" is bright glowing cyan-blue (0x00E5FF).
 * 5. On MainMenu (Image 2), "Welcome to Zuma, DevTester!" is rendered in bright glowing blue.
 * 6. Adventure Mode: All stages up to Stage 12 unlocked.
 * 7. Gauntlet Mode: All levels unlocked and set up to Sun God rank (3).
 * 8. Zero disk pollution: Does not write to users.dat or user%d.dat.
 */

#include <windows.h>
#include "zrh_layout.h"
#include "zuma_hook_util.h"
#include "zuma_alg_synth.h"
#include "zc_proc_assets.h"

typedef const ZRH_LayoutConfig* (__cdecl *fn_ZRH_GetLayout)(void);
static const ZRH_LayoutConfig* ztk_get_layout(void)
{
    static fn_ZRH_GetLayout s_fn = NULL;
    static int s_resolved = 0;
    if (!s_resolved) {
        s_resolved = 1;
        HMODULE hMod = GetModuleHandleA("zumareshandler.dll");
        if (hMod) {
            s_fn = (fn_ZRH_GetLayout)GetProcAddress(hMod, "ZRH_GetLayout");
        }
    }
    if (s_fn) return s_fn();
    return NULL;
}

typedef int (__cdecl *fn_ZRH_CoordFn)(int v);

static int ztk_adv_temples_x(int v) {
    static fn_ZRH_CoordFn s_fn = NULL;
    static int s_resolved = 0;
    if (!s_resolved) {
        s_resolved = 1;
        HMODULE hMod = GetModuleHandleA("zumareshandler.dll");
        if (hMod) s_fn = (fn_ZRH_CoordFn)GetProcAddress(hMod, "ZRH_AdvTemplesX");
    }
    return s_fn ? s_fn(v) : v;
}

static int ztk_adv_temples_y(int v) {
    static fn_ZRH_CoordFn s_fn = NULL;
    static int s_resolved = 0;
    if (!s_resolved) {
        s_resolved = 1;
        HMODULE hMod = GetModuleHandleA("zumareshandler.dll");
        if (hMod) s_fn = (fn_ZRH_CoordFn)GetProcAddress(hMod, "ZRH_AdvTemplesY");
    }
    return s_fn ? s_fn(v) : v;
}

static int ztk_adv_doors_x(int v) {
    static fn_ZRH_CoordFn s_fn = NULL;
    static int s_resolved = 0;
    if (!s_resolved) {
        s_resolved = 1;
        HMODULE hMod = GetModuleHandleA("zumareshandler.dll");
        if (hMod) s_fn = (fn_ZRH_CoordFn)GetProcAddress(hMod, "ZRH_AdvDoorsX");
    }
    return s_fn ? s_fn(v) : v;
}

static int ztk_adv_doors_y(int v) {
    static fn_ZRH_CoordFn s_fn = NULL;
    static int s_resolved = 0;
    if (!s_resolved) {
        s_resolved = 1;
        HMODULE hMod = GetModuleHandleA("zumareshandler.dll");
        if (hMod) s_fn = (fn_ZRH_CoordFn)GetProcAddress(hMod, "ZRH_AdvDoorsY");
    }
    return s_fn ? s_fn(v) : v;
}

static int ztk_adv_labels_x(int v) {
    static fn_ZRH_CoordFn s_fn = NULL;
    static int s_resolved = 0;
    if (!s_resolved) {
        s_resolved = 1;
        HMODULE hMod = GetModuleHandleA("zumareshandler.dll");
        if (hMod) s_fn = (fn_ZRH_CoordFn)GetProcAddress(hMod, "ZRH_AdvLabelsX");
    }
    return s_fn ? s_fn(v) : v;
}

static int ztk_adv_labels_y(int v) {
    static fn_ZRH_CoordFn s_fn = NULL;
    static int s_resolved = 0;
    if (!s_resolved) {
        s_resolved = 1;
        HMODULE hMod = GetModuleHandleA("zumareshandler.dll");
        if (hMod) s_fn = (fn_ZRH_CoordFn)GetProcAddress(hMod, "ZRH_AdvLabelsY");
    }
    return s_fn ? s_fn(v) : v;
}

typedef struct { int tx,ty, dx,dy, dx2,dy2, mx,my; } ZTK_T5Geom;

static void ztk_t5_geom(ZTK_T5Geom *o) {
    if (!o) return;
    const ZRH_LayoutConfig *cfg = ztk_get_layout();
    int t5_x = cfg ? cfg->adv_temple5_x : 126;
    int t5_y = cfg ? cfg->adv_temple5_y : 148;
    int d5_x = (cfg && cfg->adv_doors[12].x1 != 0) ? cfg->adv_doors[12].x1 : 291;
    int d5_y = (cfg && cfg->adv_doors[12].y1 != 0) ? cfg->adv_doors[12].y1 : 176;
    int mid_x = cfg ? cfg->adv_middle_x : 0;
    int mid_y = cfg ? cfg->adv_middle_y : 72;

    o->tx  = ztk_adv_temples_x(t5_x);
    o->ty  = ztk_adv_temples_y(t5_y);
    o->dx  = ztk_adv_doors_x(d5_x);
    o->dy  = ztk_adv_doors_y(d5_y);
    o->dx2 = ztk_adv_doors_x(d5_x + 64);
    o->dy2 = ztk_adv_doors_y(d5_y + 50);
    o->mx  = ztk_adv_temples_x(mid_x);
    o->my  = ztk_adv_temples_y(mid_y);
}

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#pragma pack(push, 1)
typedef struct {
    void *allocator;
    char buf[16];
    size_t length;
    size_t capacity;
} StdString;

typedef struct {
    int mRed;
    int mGreen;
    int mBlue;
    int mAlpha;
} PopCapColor;

/* MSVC 7.1 (.NET 2003) Dinkumware std::_Tree_nod<std::map<std::string, short>> */
typedef struct MapNode {
    struct MapNode *left;     /* 0x00 */
    struct MapNode *parent;   /* 0x04 */
    struct MapNode *right;    /* 0x08 */
    StdString key;            /* 0x0C .. 0x27 (28 bytes) */
    short val;                /* 0x28 .. 0x29 (2 bytes) */
    char pad_val[2];          /* 0x2A .. 0x2B (2 bytes) */
    char color;               /* 0x2C (0 = Red, 1 = Black) */
    char is_nil;              /* 0x2D (1 = Nil head node!) */
    char pad[2];              /* 0x2E .. 0x2F */
} MapNode;

typedef struct {
    StdString mName;           /* 0x00..0x1B */
    int mId;                   /* 0x1C */
    int mTime;                 /* 0x20 */
    int mSelectedStage;        /* 0x24: 0 = Random map */
    char mField28;             /* 0x28: mIsSurvival (0 = Practice, 1 = Survival) */
    char mPad28[3];            /* alignment */
    int mField2c;              /* 0x2C: 12 */
    int mMaxStage;             /* 0x30: 12 */
    int mHighScore;            /* 0x34: 999999 */
    char mField38;             /* 0x38: 1 */
    char mField39;             /* 0x39: 0 */
    char mField3a;             /* 0x3A: 0 */
    char mPad3b;
    void *mMapAlloc;           /* 0x3C..0x3F */
    MapNode *mMapHead;         /* 0x40..0x43 */
    int mMapSize;              /* 0x44..0x47 */
    char mRest[0x260 - 0x48];  /* Padding up to full UserProfile size (608 bytes) */
} VirtualUserProfile;
#pragma pack(pop)

_Static_assert(sizeof(StdString) == 28, "StdString size must be 28");
_Static_assert(sizeof(MapNode) == 48, "MapNode size must be 48 (0x30)");
_Static_assert(__builtin_offsetof(MapNode, is_nil) == 0x2D, "MapNode is_nil offset must be 0x2D");
_Static_assert(__builtin_offsetof(VirtualUserProfile, mMapHead) == 0x40, "mMapHead offset must be 0x40");
_Static_assert(__builtin_offsetof(VirtualUserProfile, mMapSize) == 0x44, "mMapSize offset must be 0x44");

static PopCapColor g_glow_blue = { 0, 229, 255, 255 }; /* Bright glowing neon blue (0x00E5FF) */
static MapNode g_dev_map_nil;
static VirtualUserProfile g_DevTesterProfile;
static int g_profile_init = 0;
static int g_active = 0;

static void ztk_log(const char *fmt, ...)
{
    const char *log_name = "zumatest.log";
    if (GetFileAttributesA("zumatest.log") == INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA("zumalog.test") == INVALID_FILE_ATTRIBUTES) return;
    if (GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES)
        log_name = "zumatest.log";
    else
        log_name = "zumalog.test";

    FILE *f = fopen(log_name, "a");
    if (!f) return;
    fprintf(f, "[%8lu][TestingKit] ", (unsigned long)GetTickCount());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fflush(f);
    fclose(f);
}

static void ztk_check_active(void)
{
    g_active = (GetFileAttributesA("zumatest.log") != INVALID_FILE_ATTRIBUTES ||
                GetFileAttributesA("zumalog.test") != INVALID_FILE_ATTRIBUTES);
}

static void ztk_init_dev_profile(void)
{
    if (g_profile_init) return;

    memset(&g_dev_map_nil, 0, sizeof(g_dev_map_nil));
    g_dev_map_nil.left = &g_dev_map_nil;
    g_dev_map_nil.parent = &g_dev_map_nil;
    g_dev_map_nil.right = &g_dev_map_nil;
    g_dev_map_nil.color = 1; /* Black */
    g_dev_map_nil.is_nil = 1; /* Offset 0x2D is strictly 1 */

    memset(&g_DevTesterProfile, 0, sizeof(g_DevTesterProfile));
    g_DevTesterProfile.mName.allocator = NULL;
    strcpy(g_DevTesterProfile.mName.buf, "DevTester");
    g_DevTesterProfile.mName.length = strlen("DevTester");
    g_DevTesterProfile.mName.capacity = 15;

    g_DevTesterProfile.mId = 9999;
    g_DevTesterProfile.mTime = 0;
    g_DevTesterProfile.mSelectedStage = 0; /* Default Gauntlet map: 0 = "Random" */
    g_DevTesterProfile.mField28 = 0;       /* Default Gauntlet mode: 0 = Practice (not Survival) */
    g_DevTesterProfile.mField2c = 12;
    g_DevTesterProfile.mMaxStage = 12;
    g_DevTesterProfile.mHighScore = 999999;
    g_DevTesterProfile.mField38 = 1;
    g_DevTesterProfile.mField39 = 0;
    g_DevTesterProfile.mField3a = 0;

    g_DevTesterProfile.mMapHead = &g_dev_map_nil;
    g_DevTesterProfile.mMapSize = 0;

    g_profile_init = 1;
}

static int is_dev_tester(void *user_ptr)
{
    if (!g_active || !user_ptr) return 0;
    return (user_ptr == &g_DevTesterProfile);
}

__declspec(dllexport) int __cdecl ZTK_IsActive(void)
{
    ztk_check_active();
    return g_active;
}

typedef int (__thiscall *fn_AddLine)(void *this_ptr, const StdString *str, int bSort);
typedef void (__thiscall *fn_SelectLine)(void *this_ptr, int line);

static inline int ztk_is_valid_ptr(const void *p, size_t size)
{
    if (!p || (uintptr_t)p < 0x10000 || (uintptr_t)p >= 0x7FFE0000) return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(p, &mbi, sizeof(mbi)) != sizeof(mbi)) return 0;
    if (mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    return 1;
}

typedef void (__cdecl *fn_SetupDialog)(void *theDialog, int theWidth);
typedef void* (__thiscall *fn_FindImage)(void *res_mgr, void *str_id);
typedef void (__thiscall *fn_StrAssign)(void *this_str, const char *s, size_t n);
typedef void (__cdecl *fn_Free)(void *p);

static void ***g_app_ptr = NULL;
static fn_SetupDialog g_pfn_SetupDialog = NULL;
static fn_StrAssign g_pfn_StrAssign = NULL;
static fn_Free g_pfn_Free = NULL;
static fn_FindImage g_pfn_FindImage = NULL;
static void *g_vtUserDialogListener = NULL;
static int g_engine_core_resolved = 0;

static void ztk_resolve_engine_core(void)
{
    if (g_engine_core_resolved) return;
    g_engine_core_resolved = 1;

    if (!g_app_ptr) {
        g_app_ptr = (void ***)zhu_get_app_ptr(ztk_log);
    }

    unsigned char *base = (unsigned char*)GetModuleHandleA(NULL);
    if (!base) return;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    unsigned char *text_ptr = NULL;
    size_t text_size = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (memcmp(sec[i].Name, ".text", 5) == 0) {
            text_ptr = base + sec[i].VirtualAddress;
            text_size = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
            break;
        }
    }
    if (!text_ptr || text_size < 32) return;

    if (zuma_abi_is_vc80()) {
        const uint8_t *p = zhu_find_pattern_in_range(text_ptr, text_size,
            "55 8B EC 8B 0D ?? ?? ?? ?? 83 EC 10 53 56 8B 75 08");
        if (p) {
            g_pfn_SetupDialog = (fn_SetupDialog)p;
            ztk_log("Resolved SetupDialog dynamically (VC80): %p", g_pfn_SetupDialog);
        }

        const uint8_t *sa = zhu_find_pattern_in_range(text_ptr, text_size,
            "53 55 56 8B F1 8B 4E 18 83 F9 10 8D 5E 04 72 04");
        if (!sa) {
            sa = zhu_find_pattern_in_range(text_ptr, text_size,
                "55 8B EC 53 56 8B F1 8B 4E 18 83 F9 10 57 8D 5E 04 72 04");
        }
        if (sa) {
            g_pfn_StrAssign = (fn_StrAssign)sa;
            ztk_log("Resolved StrAssign dynamically (VC80): %p", g_pfn_StrAssign);
        }

        const uint8_t *ud = zhu_find_pattern_in_range(text_ptr, text_size,
            "68 F8 00 00 00 89 5D 88 88 9D 78 FF FF FF C7 06");
        if (ud) {
            if (ud + 30 <= text_ptr + text_size &&
                ud[20] == 0xC7 && ud[21] == 0x86 &&
                *(const uint32_t *)(ud + 22) == 0x88u) {
                g_vtUserDialogListener = *(void * const *)(ud + 26);
                ztk_log("Resolved UserDialog::ButtonListener vtable dynamically (VC80): %p", g_vtUserDialogListener);
            }
            if (ud >= text_ptr + 24 && ud[-23] == 0xE8) {
                int rel = *(const int *)(ud - 22);
                g_pfn_Free = (fn_Free)(ud - 23 + 5 + rel);
                ztk_log("Resolved Free dynamically (VC80): %p", g_pfn_Free);
            }
        }
        return;
    }

    for (size_t i = 0; i <= text_size - 30; i++) {
        /* 1. g_app_ptr via: 55 8B EC A1 ?? ?? ?? ?? 8B 88 C0 04 00 00 */
        if (!g_app_ptr && text_ptr[i] == 0x55 && text_ptr[i+1] == 0x8B && text_ptr[i+2] == 0xEC &&
            text_ptr[i+3] == 0xA1 && text_ptr[i+8] == 0x8B && text_ptr[i+9] == 0x88 &&
            text_ptr[i+10] == 0xC0 && text_ptr[i+11] == 0x04) {
            g_app_ptr = *(void****)(text_ptr + i + 4);
            ztk_log("Resolved g_app_ptr dynamically: %p", g_app_ptr);
        }

        /* 2. SetupDialog via: 55 8B EC 83 EC 10 8B 0D ?? ?? ?? ?? 53 56 8B 75 08 */
        if (!g_pfn_SetupDialog && text_ptr[i] == 0x55 && text_ptr[i+1] == 0x8B && text_ptr[i+2] == 0xEC &&
            text_ptr[i+3] == 0x83 && text_ptr[i+4] == 0xEC && text_ptr[i+5] == 0x10 &&
            text_ptr[i+6] == 0x8B && text_ptr[i+7] == 0x0D && text_ptr[i+12] == 0x53 &&
            text_ptr[i+13] == 0x56 && text_ptr[i+14] == 0x8B && text_ptr[i+15] == 0x75 && text_ptr[i+16] == 0x08) {
            g_pfn_SetupDialog = (fn_SetupDialog)(text_ptr + i);
            ztk_log("Resolved SetupDialog dynamically: %p", g_pfn_SetupDialog);
        }

        /* 3. StrAssign via: 55 8B EC 53 8B D9 8B 53 18 83 FA 10 56 57 72 05 */
        if (!g_pfn_StrAssign && text_ptr[i] == 0x55 && text_ptr[i+1] == 0x8B && text_ptr[i+2] == 0xEC &&
            text_ptr[i+3] == 0x53 && text_ptr[i+4] == 0x8B && text_ptr[i+5] == 0xD9 &&
            text_ptr[i+6] == 0x8B && text_ptr[i+7] == 0x53 && text_ptr[i+8] == 0x18 &&
            text_ptr[i+9] == 0x83 && text_ptr[i+10] == 0xFA && text_ptr[i+11] == 0x10 &&
            text_ptr[i+12] == 0x56 && text_ptr[i+13] == 0x57 && text_ptr[i+14] == 0x72 && text_ptr[i+15] == 0x05) {
            g_pfn_StrAssign = (fn_StrAssign)(text_ptr + i);
            ztk_log("Resolved StrAssign dynamically: %p", g_pfn_StrAssign);
        }

        /* 4. fn_Free via caller: 83 7B 18 10 72 12 8B 43 04 50 E8 (rel32) */
        if (!g_pfn_Free && text_ptr[i] == 0x83 && text_ptr[i+1] == 0x7B && text_ptr[i+2] == 0x18 &&
            text_ptr[i+3] == 0x10 && text_ptr[i+4] == 0x72 && text_ptr[i+5] == 0x12 &&
            text_ptr[i+6] == 0x8B && text_ptr[i+7] == 0x43 && text_ptr[i+8] == 0x04 &&
            text_ptr[i+9] == 0x50 && text_ptr[i+10] == 0xE8) {
            int rel = *(int*)(text_ptr + i + 11);
            g_pfn_Free = (fn_Free)(text_ptr + i + 15 + rel);
            ztk_log("Resolved Free dynamically: %p", g_pfn_Free);
        }

        /* 5. FindImage via: 55 8B EC 8B 45 08 56 8B F1 50 8D 4D 08 51 8D 4E 04 E8 ?? ?? ?? ?? 8B 4E 08 8B 45 08 3B C1 */
        if (!g_pfn_FindImage && text_ptr[i] == 0x55 && text_ptr[i+1] == 0x8B && text_ptr[i+2] == 0xEC &&
            text_ptr[i+3] == 0x8B && text_ptr[i+4] == 0x45 && text_ptr[i+5] == 0x08 &&
            text_ptr[i+6] == 0x56 && text_ptr[i+7] == 0x8B && text_ptr[i+8] == 0xF1 &&
            text_ptr[i+9] == 0x50 && text_ptr[i+10] == 0x8D && text_ptr[i+11] == 0x4D &&
            text_ptr[i+12] == 0x08 && text_ptr[i+13] == 0x51 && text_ptr[i+14] == 0x8D &&
            text_ptr[i+15] == 0x4E && text_ptr[i+16] == 0x04 &&
            text_ptr[i+22] == 0x8B && text_ptr[i+23] == 0x4E && text_ptr[i+24] == 0x08 &&
            text_ptr[i+25] == 0x8B && text_ptr[i+26] == 0x45 && text_ptr[i+27] == 0x08 &&
            text_ptr[i+28] == 0x3B && text_ptr[i+29] == 0xC1) {
            g_pfn_FindImage = (fn_FindImage)(text_ptr + i);
            ztk_log("Resolved FindImage dynamically: %p", g_pfn_FindImage);
        }

        /* 6. UserDialog ButtonListener vtable:
         * Anchor: UserDialog::UserDialog constructor initializes Dialog base with id=7:
         * 6A 01 6A 07 50 51 8B CE (push 1; push 7; push eax; push ecx; mov ecx, esi)
         * followed shortly by setting UserDialog::ButtonListener vtable at [esi + 0x58]:
         * C7 46 58 ?? ?? ?? ?? C7 07 (mov dword ptr [esi + 0x58], vtable)
         */
        if (!g_vtUserDialogListener &&
            text_ptr[i] == 0x6A && text_ptr[i+1] == 0x01 && text_ptr[i+2] == 0x6A && text_ptr[i+3] == 0x07 &&
            text_ptr[i+4] == 0x50 && text_ptr[i+5] == 0x51 && text_ptr[i+6] == 0x8B && text_ptr[i+7] == 0xCE) {
            for (size_t k = i; k < i + 200 && k <= text_size - 10; k++) {
                if (text_ptr[k] == 0xC7 && text_ptr[k+1] == 0x46 && text_ptr[k+2] == 0x58 &&
                    text_ptr[k+7] == 0xC7 && text_ptr[k+8] == 0x07) {
                    g_vtUserDialogListener = *(void**)(text_ptr + k + 3);
                    ztk_log("Resolved UserDialog::ButtonListener vtable dynamically: %p", g_vtUserDialogListener);
                    break;
                }
            }
        }
    }
}

static inline void ***ztk_get_app_ptr(void)
{
    if (!g_app_ptr) g_app_ptr = (void ***)zhu_get_app_ptr(ztk_log);
    if (!g_app_ptr) ztk_resolve_engine_core();
    return g_app_ptr;
}

static void *g_active_user_dialog = NULL;
static void *g_active_user_listbox = NULL;

static int ztk_validate_user_dialog_button(void *btn, int *out_is_dev)
{
    const int vc80 = zuma_abi_is_vc80();
    if (!ztk_is_valid_ptr(btn, vc80 ? 0x150u : 0x110u)) return 0;

    /* 1. Fast hot-path check: Button ID must be 0 (Rename) or 1 (Delete) */
    int btn_id = *(int*)((char*)btn + (vc80 ? 0x88 : 0x58));
    if (btn_id != 0 && btn_id != 1) return 0;

    /* 2. Retrieve listener pointer from btn */
    void *listener = *(void**)((char*)btn + (vc80 ? 0x104 : 0xC0));
    if (!ztk_is_valid_ptr(listener, sizeof(void*))) return 0;

    /* 3. STRICT CHECK: listener VTable MUST match UserDialog::ButtonListener! */
    if (!g_vtUserDialogListener) {
        ztk_resolve_engine_core();
    }
    if (g_vtUserDialogListener && *(void**)listener != g_vtUserDialogListener) {
        return 0;
    }

    /* 4. Compute dialog = listener - offset */
    char *dialog = (char*)listener - (vc80 ? 0x88 : 0x58);
    if (!ztk_is_valid_ptr(dialog, vc80 ? 0x168u : 0x130u)) return 0;

    /* 5. Check dialog ID: UserDialog ID is strictly 7 (or 8/9 if custom) */
    int dlg_id = *(int*)(dialog + (vc80 ? 0x13C : 0x100));
    if (dlg_id != 7 && dlg_id != 8 && dlg_id != 9) return 0;

    /* 6. Verify button is registered child of dialog */
    void *registered_btn = (btn_id == 0)
        ? *(void**)(dialog + (vc80 ? 0x160 : 0x120))
        : *(void**)(dialog + (vc80 ? 0x164 : 0x124));
    if (registered_btn != btn) return 0;

    /* 7. Check ListBox and retrieve selected item name */
    size_t lb_bytes = vc80 ? 0xE0u : 0xB0u;
    size_t lb_sel_off = vc80 ? 0xD4u : 0xA4u;
    void *listbox = *(void**)(dialog + (vc80 ? 0x158 : 0x118));
    if (!ztk_is_valid_ptr(listbox, lb_bytes) || *(int*)((char*)listbox + lb_sel_off) < -1) {
        listbox = *(void**)(dialog + (vc80 ? 0x15C : 0x11C));
    }
    if (!ztk_is_valid_ptr(listbox, lb_bytes) && g_active_user_listbox) {
        listbox = g_active_user_listbox;
    }
    if (!ztk_is_valid_ptr(listbox, lb_bytes)) return 0;

    int sel_idx = *(int*)((char*)listbox + lb_sel_off);
    if (sel_idx < 0) return 0;

    /* Check if selected line in ListBox is "DevTester" */
    int is_dev = 0;
    size_t lines_off = vc80 ? 0xA0u : 0x70u;
    StdString *entries = *(StdString**)((char*)listbox + lines_off);
    StdString *entries_end = *(StdString**)((char*)listbox + lines_off + 4u);
    if (entries && entries_end && ztk_is_valid_ptr(entries, sizeof(StdString))) {
        size_t count = (size_t)(entries_end - entries);
        if ((size_t)sel_idx < count) {
            StdString *item = &entries[sel_idx];
            const char *item_name = (item->capacity >= 16) ? *(const char**)item->buf : item->buf;
            if (item_name && ztk_is_valid_ptr(item_name, 9) && strcmp(item_name, "DevTester") == 0) {
                is_dev = 1;
            }
        }
    }
    if (!is_dev && sel_idx == 1) {
        is_dev = 1;
    }

    if (out_is_dev) *out_is_dev = is_dev;
    return 1;
}

__declspec(dllexport) void __cdecl ZTK_OnUserDialogInit(void *listbox, void *user_dialog)
{
    if (!ZTK_IsActive()) return;
    if (!listbox) return;

    const int vc80 = zuma_abi_is_vc80();
    g_active_user_dialog = user_dialog;
    g_active_user_listbox = listbox;
    if (user_dialog && !g_vtUserDialogListener) {
        void *listener = (char*)user_dialog + (vc80 ? 0x88 : 0x58);
        if (ztk_is_valid_ptr(listener, sizeof(void*))) {
            g_vtUserDialogListener = *(void**)listener;
            ztk_log("Captured UserDialog::ButtonListener vtable directly from instance: %p", g_vtUserDialogListener);
        }
    }

    ztk_log("OnUserDialogInit: user_dialog=%p, listbox=%p", user_dialog, listbox);

    ztk_init_dev_profile();

    StdString dev_str;
    memset(&dev_str, 0, sizeof(dev_str));
    strcpy(dev_str.buf, "DevTester");
    dev_str.length = strlen("DevTester");
    dev_str.capacity = 15;

    void **vtable = *(void***)listbox;
    fn_AddLine addLine = (fn_AddLine)vtable[vc80 ? 73 : (0xBC / 4)];

    /* Insert DevTester right after index 0 "(Create a New User)" -> becomes index 1 */
    int idx = addLine(listbox, &dev_str, 0);
    ztk_log("Inserted DevTester at ListBox index %d", idx);

    /* Check if current active user is DevTester */
    void ***app_ptr = ztk_get_app_ptr();
    if (app_ptr && *app_ptr) {
        void *cur_user = zhu_app_profile(*app_ptr);
        if (is_dev_tester(cur_user)) {
            fn_SelectLine selectLine = (fn_SelectLine)vtable[vc80 ? 83 : (0xE0 / 4)];
            selectLine(listbox, idx);
            ztk_log("Selected DevTester line at index %d", idx);
        }
    }
}

__declspec(dllexport) int __cdecl ZTK_CheckCurUserSkip(void *curUser)
{
    if (!ZTK_IsActive()) return (curUser == NULL);
    if (!curUser || is_dev_tester(curUser)) return 1;
    return 0;
}

__declspec(dllexport) PopCapColor * __cdecl ZTK_GetItemColor(PopCapColor *in_color, void *listbox, int item_idx)
{
    if (!ZTK_IsActive() || !listbox) return in_color;
    /* Check if item at item_idx is DevTester */
    size_t lines_off = zuma_abi_is_vc80() ? 0xA0u : 0x70u;
    StdString *entries = *(StdString**)((char*)listbox + lines_off);
    StdString *entries_end = *(StdString**)((char*)listbox + lines_off + 4u);
    if (entries && entries_end && ztk_is_valid_ptr(entries, sizeof(StdString))) {
        size_t count = (size_t)(entries_end - entries);
        if ((size_t)item_idx < count) {
            StdString *item = &entries[item_idx];
            const char *item_name = (item->capacity >= 16) ? *(const char**)item->buf : item->buf;
            if (item_name && ztk_is_valid_ptr(item_name, 9) && strcmp(item_name, "DevTester") == 0) {
                return &g_glow_blue;
            }
        }
    }
    return in_color;
}

__declspec(dllexport) unsigned int __cdecl ZTK_GetWelcomeColor(void)
{
    if (!ZTK_IsActive()) return 0xFFFFFF;

    void ***app_ptr = ztk_get_app_ptr();
    if (app_ptr && *app_ptr) {
        void *cur_user = zhu_app_profile(*app_ptr);
        if (is_dev_tester(cur_user)) {
            /* Keep mSelectedStage reset to 0 (Random map) and mode to Practice whenever on Main Menu */
            g_DevTesterProfile.mSelectedStage = 0;
            g_DevTesterProfile.mField28 = 0;
            return 0x00E5FF; /* Glowing cyan-blue */
        }
    }
    return 0xFFFFFF;
}

typedef void* (__thiscall *fn_DoDialog)(void *this_ptr, int theDialogId, int isModal, const void *theDialogTitle, const void *theDialogLines, const void *theDialogHeader, int theButtonMode);

static void ztk_init_string(char *str_obj, const char *text)
{
    memset(str_obj, 0, 32);
    *(int*)(str_obj + 0x14) = 0;   /* len = 0 */
    *(int*)(str_obj + 0x18) = 15;  /* cap = 15 */
    if (!g_pfn_StrAssign) ztk_resolve_engine_core();
    if (g_pfn_StrAssign) {
        g_pfn_StrAssign(str_obj, text, strlen(text));
    }
}

static void ztk_free_string(char *str_obj)
{
    if (*(int*)(str_obj + 0x18) >= 16) {
        if (!g_pfn_Free) ztk_resolve_engine_core();
        if (g_pfn_Free) {
            g_pfn_Free(*(void**)(str_obj + 4));
        }
    }
}

static void ztk_center_dialog(void *dlg, int width)
{
    if (!dlg) return;

    /* Zuma native SetupDialog:
     * - Configures PopCap text wrapping, stone font styles, colors, and preferred height
     * - Repositions buttons and sets initial layout
     */
    if (!g_pfn_SetupDialog) ztk_resolve_engine_core();
    if (g_pfn_SetupDialog) {
        g_pfn_SetupDialog(dlg, width);
    }

    /* Force true geometric screen center (X and Y) across all resolutions (640x480, 800x600, etc.)
     * PopCap's SetupDialog adds a massive vertical offset (+210) to avoid overlapping the welcome banner.
     * We explicitly re-center the dialog vertically and horizontally on the actual screen.
     */
    const int vc80 = zuma_abi_is_vc80();
    void ***app_ptr = ztk_get_app_ptr();
    int screen_w = 640;
    int screen_h = 480;
    if (app_ptr && *app_ptr) {
        void *app = *app_ptr;
        size_t off_w = vc80 ? 0xC0u : 0x5Cu;
        int aw = *(int *)((char *)app + off_w);
        int ah = *(int *)((char *)app + off_w + 4u);
        if (aw > 0 && ah > 0) {
            screen_w = aw;
            screen_h = ah;
        }
    }

    void *app_obj = (app_ptr && *app_ptr) ? *app_ptr : NULL;
    void *board = app_obj ? zhu_app_board(app_obj) : NULL;

    size_t dlg_dim_off = vc80 ? 0x38u : 0x10u;
    int w = *(int *)((char *)dlg + dlg_dim_off);
    int h = *(int *)((char *)dlg + dlg_dim_off + 4u);
    if (w > 0 && h > 0) {
        int cx = 0, cy = 0;
        if (board) {
            cx = (screen_w - w) / 2;
            cy = (screen_h - h) / 2;
        } else {
            int xo = 0, yo = 0, cw = screen_w, ch = screen_h;
            if (screen_w * 3 > screen_h * 4) {
                float s = (float)screen_h / 480.0f;
                cw = (int)(640.0f * s + 0.5f);
                xo = (screen_w - cw) / 2;
            } else if (screen_w * 3 < screen_h * 4) {
                float s = (float)screen_w / 640.0f;
                ch = (int)(480.0f * s + 0.5f);
                yo = (screen_h - ch) / 2;
            }
            cx = xo + (cw - w) / 2;
            cy = yo + (ch - h) / 2;
        }
        if (cy < 10) cy = 10;

        void **vt = *(void ***)dlg;
        typedef void (__thiscall *fWidgetResize)(void *this_ptr, int x, int y, int w, int h);
        fWidgetResize resize = (fWidgetResize)vt[vc80 ? 40 : (0x34 / 4)];
        resize(dlg, cx, cy, w, h);
    }
}

static void ztk_show_dev_access_dialog(void)
{
    void ***app_ptr = ztk_get_app_ptr();
    if (!app_ptr || !*app_ptr) return;

    void *app = *app_ptr;
    void **vtable = *(void***)app;
    size_t dodlg_slot = zuma_abi_is_steam() ? 71u : (zuma_abi_is_vc80() ? 72u : (size_t)(0xD4 / 4));
    fn_DoDialog doDialog = (fn_DoDialog)vtable[dodlg_slot];

    char str_title[32];
    char str_lines[32];
    char str_btn[32];

    const char *title = "DEVELOPER ACCESS";
    const char *msg = "DevTester profile active. Special developer privileges enabled:\n\n- All Adventure Stages Unlocked (1-13)\n- All Gauntlet Temples Set to Sun God Rank\n- Volatile Session (Disk Writes Disabled)";

    ztk_init_string(str_title, title);
    ztk_init_string(str_lines, msg);
    ztk_init_string(str_btn, "OK"); /* theButton1Text */

    /* theButtonMode = 3 (BUTTONS_FOOTER / Single "OK" button matching PopCap dialog) */
    void *dlg = doDialog(app, 999, 1, str_title, str_lines, str_btn, 3);
    if (dlg) {
        ztk_center_dialog(dlg, 380);
    }

    ztk_free_string(str_title);
    ztk_free_string(str_lines);
    ztk_free_string(str_btn);

    ztk_log("Showing Developer Access dialog for DevTester selection (OK / Double-Click)");
}

typedef void* (__thiscall *fn_OrigGetProfile)(void *profileMgr, const StdString *name);

__declspec(dllexport) void * __cdecl ZTK_GetProfile(void *profileMgr, const StdString *name_str, fn_OrigGetProfile orig_fn)
{
    if (!name_str) return orig_fn(profileMgr, name_str);
    const char *name = (name_str->capacity >= 16) ? *(const char**)name_str->buf : name_str->buf;
    if (ZTK_IsActive() && name && ztk_is_valid_ptr(name, 9) && strcmp(name, "DevTester") == 0) {
        ztk_init_dev_profile();
        g_DevTesterProfile.mSelectedStage = 0; /* Default Gauntlet map: Random */
        g_DevTesterProfile.mField28 = 0;       /* Default Gauntlet mode: Practice */
        ztk_log("Virtual profile DevTester selected (%s)", name);
        ztk_show_dev_access_dialog();
        return &g_DevTesterProfile;
    }
    return orig_fn(profileMgr, name_str);
}

__declspec(dllexport) void __cdecl ZTK_SyncPractice(void *practiceScreen, char *is_unlocked)
{
    if (!ZTK_IsActive()) return;
    void ***app_ptr = ztk_get_app_ptr();
    if (!app_ptr || !*app_ptr) return;
    void *cur_user = zhu_app_profile(*app_ptr);
    if (!is_dev_tester(cur_user)) return;

    /* Max rank Sun God (3) and unlock for all maps */
    size_t wb = (size_t)zuma_abi_widget_bias();
    *(int*)((char*)practiceScreen + 0x8C + wb) = 3;
    *(int*)((char*)practiceScreen + 0x84 + wb) = 3;
    *(int*)((char*)practiceScreen + 0x88 + wb) = -1;
    if (is_unlocked) *is_unlocked = 1;
}

__declspec(dllexport) int __cdecl ZTK_CheckStageUnlock(void *stageNode)
{
    if (!ZTK_IsActive()) {
        if (!stageNode) return 0;
        return (*(int*)((char*)stageNode + 0x28) >= 0x15);
    }
    void ***app_ptr = ztk_get_app_ptr();
    if (app_ptr && *app_ptr) {
        void *cur_user = zhu_app_profile(*app_ptr);
        if (is_dev_tester(cur_user)) return 1; /* All stages 1..12 unlocked */
    }
    if (!stageNode) return 0;
    return (*(int*)((char*)stageNode + 0x28) >= 0x15);
}

__declspec(dllexport) int __cdecl ZTK_SaveDetails(void *userProfile)
{
    if (!ZTK_IsActive()) return 0;
    if (is_dev_tester(userProfile)) {
        ztk_log("Prevented disk write for DevTester (userdata preserved)");
        return 1; /* Skip disk write */
    }
    return 0;
}

static void *g_ResMgr = NULL;
static void *g_ImageDialogButtonLocked = NULL;
static void *g_ImageAdvTemple5 = NULL;
static void *g_ImageAdvDoor5 = NULL;
static void *g_imgHelpFrontDev = NULL;
static void *g_imgHelpBackDev = NULL;
static int g_Door5Hover = 0;
static int g_Door5Selected = 0;

static void *ztk_resmgr_find_image_rbtree(void *res_mgr, const char *id)
{
    if (!res_mgr || !id || !id[0]) return NULL;
    const int vc80 = zuma_abi_is_vc80();
    const ZumaAbiHeader *abi = zuma_get_abi();
    uint32_t imgmap_off = (abi && abi->size >= (uint32_t)sizeof(ZumaAbiHeader) && abi->resmgr_imgmap_offset)
        ? abi->resmgr_imgmap_offset : (vc80 ? 0x14u : 0x08u);
    if (IsBadReadPtr((const uint8_t *)res_mgr + imgmap_off, sizeof(void *))) return NULL;
    const uint8_t *head = *(const uint8_t * const *)((const uint8_t *)res_mgr + imgmap_off);
    if (!head || IsBadReadPtr(head, 0x10u)) return NULL;
    const uint8_t *node = *(const uint8_t * const *)(head + 0x04u);
    int budget = 8192;

    while (node && node != head && budget-- > 0) {
        if (IsBadReadPtr(node, 0x30u) || *(node + 0x2Du) != 0) break;
        const uint8_t *ks = node + 0x0Cu;
        uint32_t len = *(const uint32_t *)(ks + 0x14u);
        uint32_t cap = *(const uint32_t *)(ks + 0x18u);
        const char *key = (cap >= 16u) ? *(const char * const *)(ks + 0x04u) : (const char *)(ks + 0x04u);
        if (!key || len > 512u || IsBadReadPtr(key, (size_t)len + 1u)) break;
        int cmp = strcmp(id, key);
        if (cmp == 0) {
            const void *res = *(const void * const *)(node + 0x28u);
            return zhu_imgres_get_ddimage(res);
        }
        node = (cmp < 0) ? *(const uint8_t * const *)(node + 0x00u)
                         : *(const uint8_t * const *)(node + 0x08u);
    }
    return NULL;
}

static void *ztk_get_res_image(void *res_mgr, const char *str_name)
{
    const int vc80 = zuma_abi_is_vc80();
    void ***app_ptr = ztk_get_app_ptr();

    if (vc80 && str_name) {
        unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
        if (base) {
            IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
            IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
            IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
            const unsigned char *text_ptr = NULL, *rdata_ptr = NULL;
            size_t text_size = 0, rdata_size = 0;
            for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
                if (memcmp(sec[i].Name, ".text", 5) == 0) {
                    text_ptr = base + sec[i].VirtualAddress;
                    text_size = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
                } else if (memcmp(sec[i].Name, ".rdata", 6) == 0) {
                    rdata_ptr = base + sec[i].VirtualAddress;
                    rdata_size = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
                }
            }
            if (text_ptr && rdata_ptr) {
                size_t id_len = strlen(str_name) + 1;
                for (size_t s = 0; s + id_len <= rdata_size; s++) {
                    if (rdata_ptr[s] == (unsigned char)str_name[0] && memcmp(rdata_ptr + s, str_name, id_len) == 0) {
                        uint32_t s_va = (uint32_t)(uintptr_t)(rdata_ptr + s);
                        for (size_t t = 0; t + 5 <= text_size; t++) {
                            if (text_ptr[t] == 0x68 && *(const uint32_t *)(text_ptr + t + 1) == s_va) {
                                for (size_t k = 0; k < 96 && t + k + 5 <= text_size; k++) {
                                    if (text_ptr[t + k] == 0xA3) {
                                        void **gp = *(void ***)(text_ptr + t + k + 1);
                                        if (gp && !IsBadReadPtr(gp, sizeof(void *)) && *gp) return *gp;
                                    }
                                }
                                break;
                            }
                        }
                        break;
                    }
                }
            }
        }
    }

    if (!res_mgr) {
        if (g_ResMgr) {
            res_mgr = g_ResMgr;
        } else if (app_ptr && *app_ptr) {
            size_t rm_off = vc80 ? (0x4D8u + zuma_abi_app_bias()) : 0x5D8u;
            res_mgr = *(void **)((char *)(*app_ptr) + rm_off);
        }
    }
    if (!str_name) return NULL;

    void *img = NULL;
    if (vc80) {
        int has_slash = (strchr(str_name, '/') != NULL || strchr(str_name, '\\') != NULL);
        if (res_mgr && !has_slash) {
            img = ztk_resmgr_find_image_rbtree(res_mgr, str_name);
        }
        if (!img && has_slash && app_ptr && *app_ptr) {
            char str_obj[32];
            ztk_init_string(str_obj, str_name);
            static void *s_fn_get_image = NULL;
            static int s_tried_get_image = 0;
            if (!s_tried_get_image) {
                s_tried_get_image = 1;
                s_fn_get_image = zhu_get_sexy_get_image(ztk_log);
            }
            if (s_fn_get_image) {
                img = zhu_call_sexy_get_image(s_fn_get_image, *app_ptr, str_obj, 0);
            }
            ztk_free_string(str_obj);
        }
        return img;
    } else if (res_mgr) {
        char str_obj[32];
        ztk_init_string(str_obj, str_name);
        if (!g_pfn_FindImage) ztk_resolve_engine_core();
        img = g_pfn_FindImage ? g_pfn_FindImage(res_mgr, str_obj) : NULL;
        ztk_free_string(str_obj);
    }

    return img;
}

__declspec(dllexport) void __cdecl ZTK_OnRegisterResources(void *res_mgr, void *dialog_button_img)
{
    if (!ZTK_IsActive()) return;

    g_ResMgr = res_mgr;
    ztk_log("OnRegisterResources: res_mgr=%p, dialog_button=%p", res_mgr, dialog_button_img);

    g_ImageDialogButtonLocked = ztk_get_res_image(res_mgr, "IMAGE_DIALOG_BUTTON_LOCKED");
    if (!g_ImageDialogButtonLocked) {
        g_ImageDialogButtonLocked = ztk_get_res_image(res_mgr, "DIALOG_BUTTON_LOCKED");
    }
    if (g_ImageDialogButtonLocked) {
        ztk_log("Successfully resolved IMAGE_DIALOG_BUTTON_LOCKED at %p", g_ImageDialogButtonLocked);
    } else {
        ztk_log("Failed to resolve IMAGE_DIALOG_BUTTON_LOCKED from ResourceManager");
    }
}

typedef void (__thiscall *fn_OrigButtonDraw)(void *this_ptr, void *g);

__declspec(dllexport) void __cdecl ZTK_PreButtonDraw(void *btn, void *g, fn_OrigButtonDraw orig_draw)
{
    if (!ZTK_IsActive() || !btn || !orig_draw) {
        if (orig_draw && btn) orig_draw(btn, g);
        return;
    }

    const int vc80 = zuma_abi_is_vc80();
    int is_dev = 0;
    int is_target = ztk_validate_user_dialog_button(btn, &is_dev);

    void **btn_img_ptr = (void**)((char*)btn + (vc80 ? 0x120 : 0xE0)); /* mButtonImage */
    void *saved_img = *btn_img_ptr;
    PopCapColor *colors = *(PopCapColor**)((char*)btn + (vc80 ? 0x60 : 0x2C)); /* std::vector<PopCapColor> */
    PopCapColor saved_c0, saved_c1;
    int colors_saved = 0;

    if (is_target && is_dev) {
        /* Temporarily swap button image to locked image during draw */
        if (!g_ImageDialogButtonLocked) {
            g_ImageDialogButtonLocked = ztk_get_res_image(g_ResMgr, "IMAGE_DIALOG_BUTTON_LOCKED");
            if (!g_ImageDialogButtonLocked) {
                g_ImageDialogButtonLocked = ztk_get_res_image(g_ResMgr, "DIALOG_BUTTON_LOCKED");
            }
            if (g_ImageDialogButtonLocked) {
                ztk_log("PreButtonDraw: resolved g_ImageDialogButtonLocked on-demand: %p", g_ImageDialogButtonLocked);
            }
        }
        if (g_ImageDialogButtonLocked) {
            *btn_img_ptr = g_ImageDialogButtonLocked;
        }
        /* Temporarily change text color to dimmed gray */
        if (colors && ztk_is_valid_ptr(colors, sizeof(PopCapColor) * 2)) {
            saved_c0 = colors[0];
            saved_c1 = colors[1];
            colors_saved = 1;
            colors[0].mRed = 128; colors[0].mGreen = 128; colors[0].mBlue = 128; colors[0].mAlpha = 255;
            colors[1].mRed = 128; colors[1].mGreen = 128; colors[1].mBlue = 128; colors[1].mAlpha = 255;
        }
        /* Never activate finger pulse overlay on Rename/Delete (prevents green-to-purple animation loop) */
        *(char*)((char*)btn + (vc80 ? 0x14D : 0x10d)) = 0;
    }

    /* Execute original ButtonWidget::Draw */
    orig_draw(btn, g);

    /* RAII Scope Restoration: unconditionally restore original texture and colors! */
    *btn_img_ptr = saved_img;
    if (colors_saved) {
        colors[0] = saved_c0;
        colors[1] = saved_c1;
    }
}

__declspec(dllexport) int __cdecl ZTK_CheckUserDialogAction(const StdString *name_str, int btn_id)
{
    if (!ZTK_IsActive()) return 1;

    /* Check if currently targeted profile is DevTester */
    int is_virtual_dev = 0;
    if (name_str) {
        const char *name = (name_str->capacity >= 16) ? *(const char**)name_str->buf : name_str->buf;
        if (name && ztk_is_valid_ptr(name, 9) && strcmp(name, "DevTester") == 0) {
            is_virtual_dev = 1;
        }
    }

    if (is_virtual_dev) {
        const char *title = NULL;
        const char *msg = NULL;
        int action_result = 1;

        if (btn_id == 0) {
            /* RENAME button clicked */
            title = "WARNING";
            msg = "DevTester is a privileged developer testing profile with full game access and cannot be renamed.";
            action_result = 0; /* Action BLOCKED */
            ztk_log("Blocked Rename operation on virtual DevTester profile");
        } else if (btn_id == 1) {
            /* DELETE button clicked */
            title = "WARNING";
            msg = "DevTester is a privileged developer testing profile with full game access and cannot be deleted.";
            action_result = 0; /* Action BLOCKED */
            ztk_log("Blocked Delete operation on virtual DevTester profile");
        } else {
            /* OK (btn_id >= 2000), CANCEL (btn_id >= 3000), or other:
             * Do NOT show dialog here.
             * (OK and double-click are both unified in ZTK_GetProfile!)
             */
            return 1;
        }

        if (title && msg) {
            void ***app_ptr = ztk_get_app_ptr();
            if (app_ptr && *app_ptr) {
                void *app = *app_ptr;
                void **vtable = *(void***)app;
                size_t dodlg_slot = zuma_abi_is_steam() ? 71u : (zuma_abi_is_vc80() ? 72u : (size_t)(0xD4 / 4));
                fn_DoDialog doDialog = (fn_DoDialog)vtable[dodlg_slot];

                char str_title[32];
                char str_lines[32];
                char str_btn[32];

                ztk_init_string(str_title, title);
                ztk_init_string(str_lines, msg);
                ztk_init_string(str_btn, "OK"); /* theButton1Text */

                /* theButtonMode = 3 (BUTTONS_FOOTER / Single "OK" button matching PopCap dialog) */
                void *dlg = doDialog(app, 999, 1, str_title, str_lines, str_btn, 3);
                if (dlg) {
                    ztk_center_dialog(dlg, 380);
                }

                ztk_free_string(str_title);
                ztk_free_string(str_lines);
                ztk_free_string(str_btn);
            }
        }

        return action_result;
    }

    return 1; /* Action ALLOWED for all real profiles */
}

static int is_current_user_dev_tester(void)
{
    if (!ZTK_IsActive()) return 0;
    void ***app_ptr = ztk_get_app_ptr();
    if (!app_ptr || !*app_ptr) return 0;
    void *cur_user = zhu_app_profile(*app_ptr);
    return is_dev_tester(cur_user);
}

__declspec(dllexport) int __cdecl ZTK_IsDevTesterActive(void)
{
    return is_current_user_dev_tester();
}

typedef void (__thiscall *fn_DrawImage)(void *g, void *img, int x, int y);
typedef void (__thiscall *fn_DrawImageCel)(void *g, void *img, int x, int y, int cel);
typedef struct {
    int mX;
    int mY;
    int mWidth;
    int mHeight;
} PopCapRect;
typedef void (__thiscall *fn_DrawImageRotatedF)(void *g, void *img, float x, float y, double rot, const PopCapRect *srcRect);
typedef void (__thiscall *fn_SetColorizeImages)(void *g, int colorize);
typedef void (__thiscall *fn_SetColor)(void *g, const PopCapColor *color);
typedef void (__thiscall *fn_SetFont)(void *g, void *font);
typedef void (__thiscall *fn_DrawString)(void *g, void *str, int x, int y);
typedef int (__thiscall *fn_StringWidth)(void *font, void *str);

static void *g_fn_DrawImage = NULL;
static void *g_fn_DrawImageCel = NULL;
static void *g_fn_DrawImageRotatedF = NULL;
static void *g_fn_SetFont = NULL;
static void *g_fn_SetColor = NULL;
static void *g_fn_SetColorizeImages = NULL;
static void *g_fn_DrawString = NULL;
static void **g_ppFontBrownTitle = NULL;
static void **g_ppFontDialog = NULL;
static void **g_ppFontPlain = NULL;
static void **g_ppFontCancun10 = NULL;
static void **g_ppFontCancun14 = NULL;
static void **g_ppFontMain14 = NULL;
static void **g_ppFontTitle32 = NULL;
static void **g_ppFontBrowser = NULL;
static void **g_ppImageHelpBack = NULL;
static void **g_ppImageAdvMiddle = NULL;
static void **g_ppImageAdvStage = NULL;
static void **g_ppImageBallRed = NULL;
static void **g_ppImageBallYellow = NULL;
static void **g_ppImageBallGreen = NULL;
static void **g_ppImageBallBlue = NULL;
static void **g_ppImageBallPurple = NULL;
__attribute__((unused)) static void *g_ImageBallBlue = NULL;
__attribute__((unused)) static void *g_ImageBallYellow = NULL;
__attribute__((unused)) static void *g_ImageBallRed = NULL;
__attribute__((unused)) static void *g_ImageBallGreen = NULL;
__attribute__((unused)) static void *g_ImageBallPurple = NULL;
static void *g_ImageExplosion = NULL;
static int g_help_resolved = 0;

static void *ztk_memmem(const void *haystack, size_t haystacklen, const void *needle, size_t needlelen)
{
    if (!haystack || !needle || needlelen == 0 || haystacklen < needlelen) return NULL;
    const unsigned char *h = (const unsigned char*)haystack;
    const unsigned char *n = (const unsigned char*)needle;
    for (size_t i = 0; i <= haystacklen - needlelen; i++) {
        if (h[i] == n[0] && memcmp(&h[i], n, needlelen) == 0) {
            return (void*)&h[i];
        }
    }
    return NULL;
}

static void **ztk_resolve_res_global_ptr(const unsigned char *text_ptr, size_t text_size,
                                         const unsigned char *rdata_ptr, size_t rdata_size,
                                         const char *res_id)
{
    if (!text_ptr || !rdata_ptr || !res_id) return NULL;
    size_t id_len = strlen(res_id) + 1;
    const unsigned char *s_hit = (const unsigned char*)ztk_memmem(rdata_ptr, rdata_size, res_id, id_len);
    if (!s_hit) return NULL;
    uint32_t s_va = (uint32_t)(uintptr_t)s_hit;

    unsigned char pat_push[5];
    pat_push[0] = 0x68;
    memcpy(&pat_push[1], &s_va, 4);

    const unsigned char *p_hit = (const unsigned char*)ztk_memmem(text_ptr, text_size, pat_push, sizeof(pat_push));
    if (!p_hit) return NULL;

    for (size_t i = 0; i < 96 && (p_hit + i + 5) <= (text_ptr + text_size); i++) {
        if (p_hit[i] == 0xA3) {
            uint32_t g_va = *(const uint32_t*)&p_hit[i + 1];
            return (void**)(uintptr_t)g_va;
        }
    }
    return NULL;
}

static void ztk_resolve_help_signatures(void)
{
    if (g_help_resolved) return;
    g_help_resolved = 1;

    unsigned char *base = (unsigned char*)GetModuleHandleA(NULL);
    if (!base) return;

    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;

    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    unsigned char *text_ptr = NULL;
    size_t text_size = 0;
    unsigned char *rdata_ptr = NULL;
    size_t rdata_size = 0;

    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (memcmp(sec[i].Name, ".text", 5) == 0) {
            text_ptr = base + sec[i].VirtualAddress;
            text_size = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        } else if (memcmp(sec[i].Name, ".rdata", 6) == 0) {
            rdata_ptr = base + sec[i].VirtualAddress;
            rdata_size = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        }
    }

    if (!text_ptr || text_size == 0 || !rdata_ptr || rdata_size == 0) return;

    /* 1. Global resource font & image pointers */
    g_ppFontBrownTitle = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "FONT_BROWNTITLE");
    g_ppFontDialog     = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "FONT_DIALOG");
    g_ppFontPlain      = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "FONT_PLAIN");
    g_ppFontCancun10   = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "FONT_MAIN10");
    g_ppFontCancun14   = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "FONT_FLOAT");
    g_ppFontMain14     = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "FONT_MAIN14");
    g_ppFontTitle32    = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "FONT_TITLE32");
    g_ppFontBrowser    = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "FONT_BROWSER");
    if (!g_ppFontMain14)  g_ppFontMain14  = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "FONT_DIALOG");
    if (!g_ppFontTitle32) g_ppFontTitle32 = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "FONT_BROWNTITLE");
    if (!g_ppFontBrowser) g_ppFontBrowser = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "FONT_MAIN10OUTLINE2");
    g_ppImageHelpBack  = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "IMAGE_HELP_BACK");
    g_ppImageAdvMiddle = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "IMAGE_ADVMIDDLE");
    g_ppImageAdvStage  = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "IMAGE_ADVSTAGE");
    g_ppImageBallRed    = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "IMAGE_RED_BALL");
    g_ppImageBallYellow = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "IMAGE_YELLOW_BALL");
    g_ppImageBallGreen  = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "IMAGE_GREEN_BALL");
    g_ppImageBallBlue   = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "IMAGE_BLUE_BALL");
    g_ppImageBallPurple = ztk_resolve_res_global_ptr(text_ptr, text_size, rdata_ptr, rdata_size, "IMAGE_PURPLE_BALL");

    if (zuma_abi_is_vc80()) {
        const ZHU_GraphicsFns *gfns = zhu_get_graphics_fns(ztk_log);
        if (gfns && gfns->draw_xy) {
            g_fn_DrawImage = gfns->draw_xy;
        } else {
            g_fn_DrawImage = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
                "55 8B EC 83 E4 F8 D9 E8 83 EC 24");
            if (!g_fn_DrawImage) {
                g_fn_DrawImage = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
                    "D9 E8 83 EC 20 56 8B F1 D8 56 10");
            }
        }
        g_fn_DrawImageCel = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "8B 44 24 10 56 8B 74 24 08 57 8B 7E 30 99 F7 FF");
        g_fn_DrawString = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "8B C1 83 78 40 00 74 24 8B 48 40 8B 11 56 8D 70 20 56 8D 70 30");
        g_fn_SetFont = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "8B 44 24 04 89 41 40 C2 04 00");
        g_fn_SetColor = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "8B 44 24 04 8B 10 89 51 30 8B 50 04 89 51 34");
        g_fn_SetColorizeImages = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "8A 44 24 04 88 41 48 C2 04 00");
        g_fn_DrawImageRotatedF = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "55 8B EC 83 E4 C0 8B C1 D9 40 08 83 EC 34");
        if (!g_fn_DrawImageRotatedF) {
            g_fn_DrawImageRotatedF = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
                "8B C1 D9 40 08 83 EC 10 D8 44 24 18 53 56");
        }
    } else {
        /* 2. Resolve DrawImage via IMAGE_HELP_BACK draw widget (0x00434443) which is never patched:
         *    A1 <g_ppImageHelpBack> 8B 4D 08 6A 33 6A 0B 50 E8 <rel32>
         */
        if (g_ppImageHelpBack) {
            uint32_t va_hb = (uint32_t)(uintptr_t)g_ppImageHelpBack;
            unsigned char pat_mov_hb[5];
            pat_mov_hb[0] = 0xA1;
            memcpy(&pat_mov_hb[1], &va_hb, 4);

            const unsigned char *hit_hb = (const unsigned char*)ztk_memmem(text_ptr, text_size, pat_mov_hb, sizeof(pat_mov_hb));
            if (hit_hb && (hit_hb + 18) <= (text_ptr + text_size)) {
                if (hit_hb[13] == 0xE8) {
                    int rel_draw = *(const int*)(hit_hb + 14);
                    g_fn_DrawImage = (void*)((hit_hb + 13) + 5 + rel_draw);
                }
            }
        }

        /* 3. SetFont, SetColor via "Don't show this screen at startup." string in .rdata */
        const char str_dont[] = "Don't show this screen at startup.";
        const unsigned char *s_dont = (const unsigned char*)ztk_memmem(rdata_ptr, rdata_size, str_dont, sizeof(str_dont));
        if (s_dont) {
            uint32_t va_dont = (uint32_t)(uintptr_t)s_dont;
            unsigned char pat_mov[5];
            pat_mov[0] = 0xB8;
            memcpy(&pat_mov[1], &va_dont, 4);

            const unsigned char *hit_dont = (const unsigned char*)ztk_memmem(text_ptr, text_size, pat_mov, sizeof(pat_mov));
            if (hit_dont && hit_dont >= (text_ptr + 30)) {
                if (hit_dont[-29] == 0xE8) {
                    int rel_font = *(const int*)(hit_dont - 28);
                    g_fn_SetFont = (void*)((hit_dont - 29) + 5 + rel_font);
                }
                if (hit_dont[-5] == 0xE8) {
                    int rel_col = *(const int*)(hit_dont - 4);
                    g_fn_SetColor = (void*)((hit_dont - 5) + 5 + rel_col);
                }
            }
        }

        /* 4. DrawString, DrawImageCel via "Right mouse button will swap the balls." string in .rdata */
        const char str_rmouse[] = "Right mouse button will swap the balls.";
        const unsigned char *s_rmouse = (const unsigned char*)ztk_memmem(rdata_ptr, rdata_size, str_rmouse, sizeof(str_rmouse));
        if (s_rmouse) {
            uint32_t va_rmouse = (uint32_t)(uintptr_t)s_rmouse;
            unsigned char pat_mov_r[5];
            pat_mov_r[0] = 0xB8;
            memcpy(&pat_mov_r[1], &va_rmouse, 4);

            const unsigned char *hit_rmouse = (const unsigned char*)ztk_memmem(text_ptr, text_size, pat_mov_r, sizeof(pat_mov_r));
            if (hit_rmouse && hit_rmouse >= (text_ptr + 95)) {
                if (hit_rmouse[-92] == 0xE8) {
                    int rel_str = *(const int*)(hit_rmouse - 91);
                    g_fn_DrawString = (void*)((hit_rmouse - 92) + 5 + rel_str);
                }
                if (hit_rmouse[-29] == 0xE8) {
                    int rel_cel = *(const int*)(hit_rmouse - 28);
                    g_fn_DrawImageCel = (void*)((hit_rmouse - 29) + 5 + rel_cel);
                }
            }
        }

        /* 5. SetColorizeImages & DrawImageRotatedF (VC70) */
        g_fn_SetColorizeImages = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "55 8B EC 8A 45 08 88 41 48 5D C2 04 00");
        g_fn_DrawImageRotatedF = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "55 8B EC 56 8B F1 8B 4D 1C 85 C9 75 37");
    }

    ztk_log("Help Signatures Resolved (zero hardcoded addresses):");
    ztk_log("  DrawImage          = %p", g_fn_DrawImage);
    ztk_log("  DrawImageCel       = %p", g_fn_DrawImageCel);
    ztk_log("  DrawImageRotatedF  = %p", g_fn_DrawImageRotatedF);
    ztk_log("  SetFont            = %p", g_fn_SetFont);
    ztk_log("  SetColor           = %p", g_fn_SetColor);
    ztk_log("  SetColorizeImages  = %p", g_fn_SetColorizeImages);
    ztk_log("  DrawString         = %p", g_fn_DrawString);
    ztk_log("  FontBrownTitle     = %p (%p)", g_ppFontBrownTitle, g_ppFontBrownTitle ? *g_ppFontBrownTitle : NULL);
    ztk_log("  FontDialog         = %p (%p)", g_ppFontDialog, g_ppFontDialog ? *g_ppFontDialog : NULL);
    ztk_log("  FontPlain          = %p (%p)", g_ppFontPlain, g_ppFontPlain ? *g_ppFontPlain : NULL);
    ztk_log("  ImageHelpBack      = %p (%p)", g_ppImageHelpBack, g_ppImageHelpBack ? *g_ppImageHelpBack : NULL);
}

static void ztk_draw_text_centered(void *g, void *font, const char *text, int center_x, int y, const PopCapColor *color)
{
    if (!g || !font || !text) return;
    if (!g_fn_SetFont || !g_fn_SetColor || !g_fn_DrawString) {
        ztk_resolve_help_signatures();
    }
    if (!g_fn_SetFont || !g_fn_SetColor || !g_fn_DrawString) return;

    fn_SetFont setFont = (fn_SetFont)g_fn_SetFont;
    fn_SetColor setColor = (fn_SetColor)g_fn_SetColor;
    fn_DrawString drawStr = (fn_DrawString)g_fn_DrawString;
    void **font_vt = *(void***)font;
    fn_StringWidth strWidth = (fn_StringWidth)font_vt[0x1C / 4];

    char str_obj[32];
    ztk_init_string(str_obj, text);

    setFont(g, font);
    setColor(g, color);
    int w = strWidth(font, str_obj);
    drawStr(g, str_obj, center_x - (w / 2), y);

    ztk_free_string(str_obj);
}

static void ztk_draw_text_left(void *g, void *font, const char *text, int x, int y, const PopCapColor *color)
{
    if (!g || !font || !text) return;
    if (!g_fn_SetFont || !g_fn_SetColor || !g_fn_DrawString) {
        ztk_resolve_help_signatures();
    }
    if (!g_fn_SetFont || !g_fn_SetColor || !g_fn_DrawString) return;

    fn_SetFont setFont = (fn_SetFont)g_fn_SetFont;
    fn_SetColor setColor = (fn_SetColor)g_fn_SetColor;
    fn_DrawString drawStr = (fn_DrawString)g_fn_DrawString;

    char str_obj[32];
    ztk_init_string(str_obj, text);

    setFont(g, font);
    setColor(g, color);
    drawStr(g, str_obj, x, y);

    ztk_free_string(str_obj);
}

static void ztk_draw_text_sandy_glow(void *g, void *font, const char *text, int center_x, int y)
{
    if (!g || !font || !text) return;

    /* Stippled sandy grain shadow/glow offsets and colors:
     * Simulates rough sandstone carving with granular particles around the text
     */
    static const struct {
        int dx;
        int dy;
        int r, g_col, b, a;
    } s_sand_grains[] = {
        /* Distant sand dust */
        { -3, -1, 140,  95, 30, 140 },
        {  3, -1, 140,  95, 30, 140 },
        { -2,  2, 140,  95, 30, 140 },
        {  2,  2, 140,  95, 30, 140 },
        /* Mid-grain sandstone particles */
        { -2, -2, 185, 135, 45, 180 },
        {  2, -2, 185, 135, 45, 180 },
        { -3,  1, 185, 135, 45, 180 },
        {  3,  1, 185, 135, 45, 180 },
        {  0, -2, 210, 160, 60, 200 },
        {  0,  2, 120,  80, 25, 200 },
        /* Inner warm sand highlight */
        { -1, -1, 235, 195, 90, 220 },
        {  1, -1, 235, 195, 90, 220 },
        { -1,  1, 160, 110, 35, 220 },
        {  1,  1, 160, 110, 35, 220 },
    };

    for (size_t i = 0; i < sizeof(s_sand_grains)/sizeof(s_sand_grains[0]); i++) {
        PopCapColor grainCol = {
            s_sand_grains[i].r,
            s_sand_grains[i].g_col,
            s_sand_grains[i].b,
            s_sand_grains[i].a
        };
        ztk_draw_text_centered(g, font, text, center_x + s_sand_grains[i].dx, y + s_sand_grains[i].dy, &grainCol);
    }

    /* Solid sharp core text in vibrant luminous cyan */
    PopCapColor coreCol = { 0, 229, 255, 255 };
    ztk_draw_text_centered(g, font, text, center_x, y, &coreCol);
}

__declspec(dllexport) int __cdecl ZTK_CheckDoor5Hit(void *mapScreen, int mouseX, int mouseY, int vanilla_hit)
{
    (void)mapScreen;
    if (!is_current_user_dev_tester()) return vanilla_hit;

    if (vanilla_hit != -1) {
        g_Door5Hover = 0;
        return vanilla_hit;
    }

    ZTK_T5Geom g;
    ztk_t5_geom(&g);
    if (mouseX >= g.dx && mouseX < g.dx2 && mouseY >= g.dy && mouseY < g.dy2) {
        g_Door5Hover = 1;
        return 12; /* Hand cursor trigger in Zuma MapScreen */
    }

    g_Door5Hover = 0;
    return -1;
}

static void *ztk_resolve_start_adventure(void)
{
    static void *s_fn = NULL;
    static int s_tried = 0;
    if (s_tried) return s_fn;
    s_tried = 1;
    if (zuma_abi_is_vc80()) {
        s_fn = zhu_find_unique_pattern(
            "55 8B EC 56 8B F1 8B 8E ?? 07 00 00 85 C9 57 8B 7D 08 74 27 57 E8 ?? ?? ?? ?? 84 C0",
            "ZumaApp::StartAdventure", ztk_log);
    } else {
        s_fn = zhu_find_unique_pattern(
            "55 8B EC 56 8B F1 8A 86 38 06 00 00 84 C0 57 8B 7D 08 74 27",
            "ZumaApp::StartAdventure", ztk_log);
    }
    return s_fn;
}

__declspec(dllexport) int __cdecl ZTK_CheckDoor5Click(void *mapScreen, int mouseX, int mouseY)
{
    if (!is_current_user_dev_tester()) return 0;

    const int vc80 = zuma_abi_is_vc80();
    ZTK_T5Geom g;
    ztk_t5_geom(&g);
    if (mouseX >= g.dx && mouseX < g.dx2 && mouseY >= g.dy && mouseY < g.dy2) {
        if (!g_Door5Selected) {
            /* First click: select Door 5 */
            g_Door5Selected = 1;
            /* Deselect vanilla doors so MapScreen::Draw does not read local_48[4] and crash */
            *(int*)((char*)mapScreen + (vc80 ? 0x1E8 : 0x1B8)) = -1;

            /* MarkDirty */
            void **vtable = *(void***)mapScreen;
            typedef void (__thiscall *fn_MarkDirty)(void *this_ptr);
            fn_MarkDirty markDirty = (fn_MarkDirty)vtable[vc80 ? 17 : (0xAC / 4)];
            markDirty(mapScreen);
            ztk_log("Door 5 selected by DevTester (Stage 13)");
            return 1;
        } else {
            /* Second click: launch Stage 13-1 directly */
            ztk_log("Door 5 double-clicked: Launching Stage 13-1!");
            g_Door5Selected = 0;
            void ***app_ptr = ztk_get_app_ptr();
            if (app_ptr && *app_ptr) {
                void *app = *app_ptr;
                typedef void (__thiscall *fn_StartAdventure)(void *app, int stage);
                fn_StartAdventure startAdv = (fn_StartAdventure)ztk_resolve_start_adventure();
                if (startAdv) startAdv(app, 12);
            }
            return 1;
        }
    } else {
        /* Clicked outside Door 5: reset Door 5 selection */
        g_Door5Selected = 0;
        return 0;
    }
}

__declspec(dllexport) void __cdecl ZTK_DrawTemple5(void *mapScreen, void *graphics)
{
    if (!is_current_user_dev_tester()) {
        g_Door5Selected = 0;
        g_Door5Hover = 0;
        return;
    }

    const size_t cur_sel_off = zuma_abi_is_vc80() ? 0x1E8u : 0x1B8u;
    /* If entering Adventure mode with mMaxStage >= 12, vanilla set cur_sel >= 12.
     * Auto-select Door 5 and keep cur_sel = -1 to avoid vanilla stack buffer overrun.
     */
    int cur_sel = *(int*)((char*)mapScreen + cur_sel_off);
    if (cur_sel >= 12) {
        g_Door5Selected = 1;
        *(int*)((char*)mapScreen + cur_sel_off) = -1;
        ztk_log("DevTester entered MapScreen: Auto-selected Door 5 (Stage 13)");
    } else if (cur_sel != -1) {
        /* Player explicitly clicked a vanilla door 0..11 */
        g_Door5Selected = 0;
    }

    /* Lazy resolve images if needed */
    if (!g_ImageAdvTemple5) {
        g_ImageAdvTemple5 = ztk_get_res_image(g_ResMgr, "IMAGE_ADVTEMPLE5");
        if (g_ImageAdvTemple5) {
            ztk_log("Resolved IMAGE_ADVTEMPLE5 at %p", g_ImageAdvTemple5);
        }
    }
    if (!g_ImageAdvDoor5) {
        g_ImageAdvDoor5 = ztk_get_res_image(g_ResMgr, "IMAGE_ADVDOOR5");
        if (g_ImageAdvDoor5) {
            ztk_log("Resolved IMAGE_ADVDOOR5 at %p", g_ImageAdvDoor5);
        }
    }

    if (!g_ImageAdvTemple5 || !g_ImageAdvDoor5) return;

    if (!g_help_resolved) ztk_resolve_help_signatures();
    if (!g_fn_DrawImage || !g_fn_DrawImageCel || !g_fn_SetColorizeImages || !g_fn_SetColor) return;

    fn_DrawImage drawImage = (fn_DrawImage)g_fn_DrawImage;
    fn_DrawImageCel drawImageCel = (fn_DrawImageCel)g_fn_DrawImageCel;
    fn_SetColorizeImages setColorize = (fn_SetColorizeImages)g_fn_SetColorizeImages;
    fn_SetColor setColor = (fn_SetColor)g_fn_SetColor;

    ZTK_T5Geom geom;
    ztk_t5_geom(&geom);

    /* 1. Render advtemple5 configured from layout.xml */
    drawImage(graphics, g_ImageAdvTemple5, geom.tx, geom.ty);

    /* 2. Render advdoor5 configured from layout.xml */
    int door_cel = 0; /* Frame 0: Open (Black) */
    if (g_Door5Selected) {
        door_cel = 2; /* Frame 2: Click (Red) */
    } else if (g_Door5Hover) {
        door_cel = 1; /* Frame 1: Hover (Green) */
    }
    drawImageCel(graphics, g_ImageAdvDoor5, geom.dx, geom.dy, door_cel);

    /* 3. Re-apply 50% Fog via IMAGE_ADVMIDDLE overlay */
    void *advmiddle = g_ppImageAdvMiddle ? *g_ppImageAdvMiddle : NULL;
    if (advmiddle) {
        setColorize(graphics, 1);
        PopCapColor fogColor = { 255, 255, 255, 128 }; /* 50% opacity */
        setColor(graphics, &fogColor);
        drawImage(graphics, advmiddle, geom.mx, geom.my);
        setColorize(graphics, 0);
    }
}

__declspec(dllexport) void __cdecl ZTK_DrawStage13Banner(void *mapScreen, void *graphics)
{
    (void)mapScreen;
    if (!is_current_user_dev_tester() || !g_Door5Selected || !graphics) return;

    if (!g_help_resolved) ztk_resolve_help_signatures();
    if (!g_fn_DrawImage || !g_fn_SetFont || !g_fn_SetColor || !g_fn_DrawString) return;

    fn_DrawImage drawImage = (fn_DrawImage)g_fn_DrawImage;
    fn_SetFont setFont = (fn_SetFont)g_fn_SetFont;
    fn_SetColor setColor = (fn_SetColor)g_fn_SetColor;
    fn_DrawString drawStr = (fn_DrawString)g_fn_DrawString;

    void *stageBadge  = g_ppImageAdvStage ? *g_ppImageAdvStage : NULL; /* IMAGE_ADVSTAGE */
    void *fontMain14  = g_ppFontMain14    ? *g_ppFontMain14    : NULL; /* FONT_MAIN14 */
    void *fontTitle32 = g_ppFontTitle32   ? *g_ppFontTitle32   : NULL; /* FONT_TITLE32 */
    void *fontBrowser = g_ppFontBrowser   ? *g_ppFontBrowser   : NULL; /* FONT_BROWSER */

    PopCapColor colorWhite = { 255, 255, 255, 255 };
    PopCapColor colorGold  = { 255, 234, 1, 255 }; /* 0xFFEA01 matching vanilla description color */

    PopCapColor colorStageNum = { 251, 241, 176, 255 }; /* 0xFBF1B0 matching vanilla stage number color */

    const ZRH_LayoutConfig *cfg_b = ztk_get_layout();
    int raw_badge_x = cfg_b ? cfg_b->adv_s13_badge_x : 289;
    int raw_badge_y = cfg_b ? cfg_b->adv_s13_badge_y : 382;
    int raw_num_x   = cfg_b ? cfg_b->adv_s13_num_x   : 344;
    int raw_num_y   = cfg_b ? cfg_b->adv_s13_num_y   : 396;
    int raw_title_x = cfg_b ? cfg_b->adv_s13_title_x : 326;
    int raw_title_y = cfg_b ? cfg_b->adv_s13_title_y : 422;
    int raw_sub_x   = cfg_b ? cfg_b->adv_s13_sub_x   : 326;
    int raw_sub_y   = cfg_b ? cfg_b->adv_s13_sub_y   : 456;

    int b_badge_x = ztk_adv_labels_x(raw_badge_x);
    int b_badge_y = ztk_adv_labels_y(raw_badge_y);
    int b_num_x   = ztk_adv_labels_x(raw_num_x);
    int b_num_y   = ztk_adv_labels_y(raw_num_y);
    int b_title_x = ztk_adv_labels_x(raw_title_x);
    int b_title_y = ztk_adv_labels_y(raw_title_y);
    int b_sub_x   = ztk_adv_labels_x(raw_sub_x);
    int b_sub_y   = ztk_adv_labels_y(raw_sub_y);

    /* 1. Stage Badge: IMAGE_ADVSTAGE configured from layout.xml */
    if (stageBadge) {
        drawImage(graphics, stageBadge, b_badge_x, b_badge_y);
    }

    /* 2. Stage number "13" beside STAGE badge */
    if (fontMain14) {
        char str_num[32];
        ztk_init_string(str_num, "13");
        setFont(graphics, fontMain14);
        setColor(graphics, &colorStageNum);
        drawStr(graphics, str_num, b_num_x, b_num_y);
        ztk_free_string(str_num);
    }

    /* 3. Temple Title: "THE VOID" centered */
    if (fontTitle32) {
        ztk_draw_text_centered(graphics, fontTitle32, "THE VOID", b_title_x, b_title_y, &colorWhite);
    }

    /* 4. Door Description: "THE PLACE OF NO ENDING" centered */
    if (fontBrowser) {
        ztk_draw_text_centered(graphics, fontBrowser, "THE PLACE OF NO ENDING", b_sub_x, b_sub_y, &colorGold);
    }
}

__declspec(dllexport) int __cdecl ZTK_GetSelectedStage(void *mapScreen)
{
    if (ZTK_IsActive() && is_current_user_dev_tester() && g_Door5Selected) {
        ztk_log("Play button clicked with Door 5 selected: Launching Stage 13-1!");
        g_Door5Selected = 0;
        return 12; /* Stage 13-1 (space) */
    }
    if (!mapScreen) return -1;
    return *(int*)((char*)mapScreen + (zuma_abi_is_vc80() ? 0x1E8 : 0x1B8));
}

/* =========================================================================
 * DevVIP Cheat: Instant Score Full, Floating Text, and Instant DestroyAll
 * Trigger: Middle Mouse Button (VK_MBUTTON) during active gameplay
 * Zero hardcoded addresses: Dynamic AOB scanning on base module
 * ========================================================================= */
static void *g_fn_IncScore = NULL;
static void *g_fn_FT_Ctor = NULL;
static void *g_fn_FT_Add = NULL;
static void *g_fn_FT_Dtor = NULL;
static void *g_fn_free = NULL;
static void *g_fn_DestroyAll = NULL;
static int g_cheat_resolved = 0;

static void ztk_resolve_cheat_signatures(void)
{
    if (g_cheat_resolved) return;
    g_cheat_resolved = 1;

    unsigned char *base = (unsigned char*)GetModuleHandleA(NULL);
    if (!base) return;

    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;

    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    unsigned char *text_ptr = NULL;
    size_t text_size = 0;

    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (memcmp(sec[i].Name, ".text\0\0\0", 8) == 0 || memcmp(sec[i].Name, ".text", 5) == 0) {
            text_ptr = base + sec[i].VirtualAddress;
            text_size = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
            break;
        }
    }

    if (!text_ptr || text_size == 0) return;

    if (zuma_abi_is_vc80()) {
        g_fn_IncScore = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "55 8B EC 8B 45 08 85 C0 56 8B F1 0F 8E BC 00 00 00 8B 8E E8 00 00 00");
        g_fn_DestroyAll = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "55 8B EC 51 8B 41 30 53 8D 59 2C 56 57 8B 38 89 4D FC");
        g_fn_FT_Ctor = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "55 8B EC 6A FF 68 ?? ?? ?? ?? 64 A1 00 00 00 00 50 83 EC 34 53 56 57 A1 ?? ?? ?? ?? 33 C5 50 8D 45 F4 64 A3 00 00 00 00 8B F1 BB 0F 00 00 00 33 FF 89 5D D8 89 7D D4 C6 45 C4 00 8D 45 C0 50 89 7D FC E8");
        g_fn_FT_Add = (void *)zhu_find_pattern_in_range(text_ptr, text_size,
            "55 8B EC 83 EC 0C 53 56 57 8B F9 8B 77 04 33 DB 3B F3 0F 84 ?? ?? ?? ?? 8B 4F 08 2B CE B8 E9 A2 8B 2E F7 E9 C1 FA 03");
        g_fn_FT_Dtor = NULL; /* inlined by VC80; elements freed via ztk_free_string() */
        if (!g_pfn_Free) ztk_resolve_engine_core();
        if (!g_pfn_Free && g_fn_FT_Ctor) {
            const uint8_t *del_hit = zhu_find_pattern_in_range((const uint8_t *)g_fn_FT_Ctor, 0x80u,
                "72 0C 8B 4D C4 51 E8");
            if (del_hit) {
                int rel32 = *(const int *)(del_hit + 7);
                g_pfn_Free = (fn_Free)(uintptr_t)(del_hit + 11 + rel32);
            }
        }
        g_fn_free = (void *)g_pfn_Free;

        ztk_log("Cheat Signatures Resolved (VC80):");
        ztk_log("  IncScore   = 0x%p", g_fn_IncScore);
        ztk_log("  FT_Ctor    = 0x%p", g_fn_FT_Ctor);
        ztk_log("  FT_Add     = 0x%p", g_fn_FT_Add);
        ztk_log("  CRT_Free   = 0x%p", g_fn_free);
        ztk_log("  DestroyAll = 0x%p", g_fn_DestroyAll);
        return;
    }

    /* 1. IncScore: 55 8b ec 8b 45 08 85 c0 56 8b f1 0f 8e be 00 00 00 8b 8e b8 */
    static const unsigned char pat_inc[] = {
        0x55, 0x8b, 0xec, 0x8b, 0x45, 0x08, 0x85, 0xc0,
        0x56, 0x8b, 0xf1, 0x0f, 0x8e, 0xbe, 0x00, 0x00, 0x00, 0x8b, 0x8e, 0xb8
    };
    g_fn_IncScore = ztk_memmem(text_ptr, text_size, pat_inc, sizeof(pat_inc));

    /* 2. FT_Ctor: 83 ec 2c 53 56 57 33 db bf 0f 00 00 00 8b f1 89 7d e0 89 5d dc (entry = match - 24) */
    static const unsigned char pat_ft_ctor[] = {
        0x83, 0xec, 0x2c, 0x53, 0x56, 0x57, 0x33, 0xdb, 0xbf, 0x0f, 0x00, 0x00, 0x00,
        0x8b, 0xf1, 0x89, 0x7d, 0xe0, 0x89, 0x5d, 0xdc
    };
    unsigned char *hit_ft_ctor = (unsigned char*)ztk_memmem(text_ptr, text_size, pat_ft_ctor, sizeof(pat_ft_ctor));
    if (hit_ft_ctor) {
        g_fn_FT_Ctor = (void*)(hit_ft_ctor - 24);
    }

    /* 3. FT_Add: 55 8b ec 83 ec 08 57 8b 79 04 85 ff 89 4d f8 0f 84 24 01 00 00 */
    static const unsigned char pat_ft_add[] = {
        0x55, 0x8b, 0xec, 0x83, 0xec, 0x08, 0x57, 0x8b, 0x79, 0x04,
        0x85, 0xff, 0x89, 0x4d, 0xf8, 0x0f, 0x84, 0x24, 0x01, 0x00, 0x00
    };
    g_fn_FT_Add = ztk_memmem(text_ptr, text_size, pat_ft_add, sizeof(pat_ft_add));

    /* 4. FT_Dtor: 55 8b ec 56 8b f1 e8 85 b3 07 00 f6 45 08 01 74 09 */
    static const unsigned char pat_ft_dtor[] = {
        0x55, 0x8b, 0xec, 0x56, 0x8b, 0xf1, 0xe8, 0x85, 0xb3, 0x07, 0x00, 0xf6, 0x45, 0x08, 0x01, 0x74, 0x09
    };
    unsigned char *hit_ft_dtor = (unsigned char*)ztk_memmem(text_ptr, text_size, pat_ft_dtor, sizeof(pat_ft_dtor));
    if (hit_ft_dtor) {
        g_fn_FT_Dtor = (void*)hit_ft_dtor;
        /* Resolve CRT delete/free function called by FT_Dtor: look for \x56\xE8 in next 35 bytes */
        for (int j = 0; j < 35; j++) {
            if (hit_ft_dtor[j] == 0x56 && hit_ft_dtor[j+1] == 0xE8) {
                int rel32 = *(int*)&hit_ft_dtor[j+2];
                g_fn_free = (void*)((hit_ft_dtor + j + 1) + 5 + rel32);
                break;
            }
        }
    }

    /* 5. CurveMgr_DestroyAll: 53 8b d9 8b 43 30 85 c0 57 75 04 33 ff eb 02 8b 38 3b 7b 30 */
    static const unsigned char pat_destroy_all[] = {
        0x53, 0x8b, 0xd9, 0x8b, 0x43, 0x30, 0x85, 0xc0,
        0x57, 0x75, 0x04, 0x33, 0xff, 0xeb, 0x02, 0x8b, 0x38, 0x3b, 0x7b, 0x30
    };
    g_fn_DestroyAll = ztk_memmem(text_ptr, text_size, pat_destroy_all, sizeof(pat_destroy_all));

    ztk_log("Cheat Signatures Resolved (zero hardcoded addresses):");
    ztk_log("  IncScore   = 0x%p", g_fn_IncScore);
    ztk_log("  FT_Ctor    = 0x%p", g_fn_FT_Ctor);
    ztk_log("  FT_Add     = 0x%p", g_fn_FT_Add);
    ztk_log("  FT_Dtor    = 0x%p", g_fn_FT_Dtor);
    ztk_log("  CRT_Free   = 0x%p", g_fn_free);
    ztk_log("  DestroyAll = 0x%p", g_fn_DestroyAll);
}

typedef void (__attribute__((thiscall)) *fn_ZtkBoardMouseDown)(void *board, int x, int y, int btnCount);
static fn_ZtkBoardMouseDown g_fn_ZtkOrigBoardMouseDown = NULL;

static void __attribute__((thiscall)) ztk_hk_board_mousedown(void *board, int x, int y, int btnCount)
{
    if (btnCount == 3 || btnCount == -3) return;
    if (g_fn_ZtkOrigBoardMouseDown) {
        g_fn_ZtkOrigBoardMouseDown(board, x, y, btnCount);
    }
}

static void ztk_ensure_vc80_mbutton_guard(void *board)
{
    static int s_checked = 0;
    if (s_checked || !board || !zuma_abi_is_vc80()) return;
    s_checked = 1;
    /* Install fallback only when zumareshandler.dll is absent so FindVTableSlot stays clean */
    if (GetModuleHandleA("zumareshandler.dll") != NULL) return;
    if (IsBadReadPtr(board, sizeof(void *))) return;
    void **vt = *(void ***)board;
    if (!vt || IsBadReadPtr(vt, 55u * sizeof(void *))) return;
    unsigned char *fn = (unsigned char *)vt[54];
    if (!fn || IsBadReadPtr(fn, 12u) ||
        memcmp(fn, "\x55\x8B\xEC\x8B\x45\x08\x53\x8B\x5D\x10\x56\x57", 12) != 0) {
        return;
    }
    DWORD old_prot = 0;
    if (VirtualProtect(&vt[54], sizeof(void *), PAGE_EXECUTE_READWRITE, &old_prot)) {
        g_fn_ZtkOrigBoardMouseDown = (fn_ZtkBoardMouseDown)fn;
        vt[54] = (void *)(uintptr_t)ztk_hk_board_mousedown;
        VirtualProtect(&vt[54], sizeof(void *), old_prot, &old_prot);
        ztk_log("Installed VC80 fallback Board::MouseDown MMB guard @ %p (orig=%p)", &vt[54], fn);
    }
}

__declspec(dllexport) void __cdecl ZTK_UpdateDevCheat(void *board)
{
    if (!ZTK_IsActive() || !is_current_user_dev_tester() || !board) return;

    const int vc80 = zuma_abi_is_vc80();
    const size_t wb = (size_t)zuma_abi_widget_bias();
    if (vc80) ztk_ensure_vc80_mbutton_guard(board);

    /* Ensure execution only while gameplay is active:
     * mGameState == 1 (Board::UpdatePlaying)
     * mPauseCount == 0 (not paused / no modal dialog active) */
    int game_state = *(int*)((char*)board + 0xC8 + wb);
    int pause_count = *(int*)((char*)board + 0xCC + wb);
    if (game_state != 1 || pause_count != 0) return;

    /* Rising-edge debounce for VK_MBUTTON */
    static int s_mbutton_down = 0;
    int is_down = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
    if (is_down && !s_mbutton_down) {
        s_mbutton_down = 1;
    } else if (!is_down) {
        s_mbutton_down = 0;
        return;
    } else {
        return; /* Still held down */
    }

    if (!g_cheat_resolved) {
        ztk_resolve_cheat_signatures();
    }

    int cur_score = *(int*)((char*)board + 0xB8 + wb);
    int target_score = *(int*)((char*)board + 0x134 + wb);
    int diff = target_score - cur_score;

    /* 1. Add score difference to Board so score reaches targetScore */
    if (diff > 0) {
        if (g_fn_IncScore) {
            typedef void (__thiscall *fn_IncScore)(void *b, int amt, char p2);
            ((fn_IncScore)g_fn_IncScore)(board, diff, 1);
        } else {
            *(int*)((char*)board + 0xB8 + wb) = target_score;
        }

        /* 2. Spawn FloatingText "+<diff>" precisely at mouse pointer position */
        int fx_x = 0, fx_y = 0;
        void *app = *(void**)((char*)board + 0xB4 + wb);
        void *wm = app ? zhu_app_widget_mgr(app) : NULL;
        if (!wm) wm = *(void**)((char*)board + (vc80 ? 0x10 : 0x24));
        if (wm) {
            zhu_wm_mouse_xy(wm, &fx_x, &fx_y);
        } else {
            POINT pt;
            GetCursorPos(&pt);
            HWND hwnd = app ? zhu_app_hwnd(app) : GetActiveWindow();
            if (hwnd) ScreenToClient(hwnd, &pt);
            fx_x = pt.x;
            fx_y = pt.y;
            HMODULE hMod = GetModuleHandleA("zumadisplay.dll");
            if (!hMod) hMod = GetModuleHandleA("zumareshandler.dll");
            if (hMod) {
                typedef void (__cdecl *fn_S2G)(int sx, int sy, int *gx, int *gy);
                fn_S2G pfn = (fn_S2G)GetProcAddress(hMod, "ZRH_ScreenToGameCoords");
                if (pfn) pfn(fx_x, fx_y, &fx_x, &fx_y);
            }
        }

        if (g_fn_FT_Ctor && g_fn_FT_Add && (g_fn_FT_Dtor || vc80)) {
            char text_buf[32];
            sprintf(text_buf, "+%d", diff);

            char str_obj[32];
            ztk_init_string(str_obj, text_buf);

            /* 16-byte std::vector for FloatingText */
            char vec_buf[16];
            memset(vec_buf, 0, sizeof(vec_buf));

            /* Font 0x0B (Combo Font), Yellow (0xFFFF00) */
            typedef void (__thiscall *fn_FT_Ctor)(void *vec, void *s, int font_id, int color);
            ((fn_FT_Ctor)g_fn_FT_Ctor)(vec_buf, str_obj, 0x0B, 0xFFFF00);

            void *fx_mgr = *(void**)((char*)board + 0x7C + wb);
            if (fx_mgr) {
                typedef void (__thiscall *fn_FT_Add)(void *vec, void *fx, int x, int y, int delay, int extra);
                ((fn_FT_Add)g_fn_FT_Add)(vec_buf, fx_mgr, fx_x, fx_y, 0, 0);
            }

            /* Destruct and free the temporary vector elements */
            void *first = *(void**)((char*)vec_buf + 4);
            void *last  = *(void**)((char*)vec_buf + 8);
            if (first) {
                for (char *p = (char*)first; p != (char*)last; p += 0x2C) {
                    if (g_fn_FT_Dtor) {
                        typedef void (__thiscall *fn_FT_Dtor)(void *ft, int flags);
                        ((fn_FT_Dtor)g_fn_FT_Dtor)(p, 0);
                    } else {
                        ztk_free_string(p);
                    }
                }
                if (g_fn_free) {
                    typedef void (__cdecl *fn_CRT_Free)(void *ptr);
                    ((fn_CRT_Free)g_fn_free)(first);
                } else {
                    free(first);
                }
            }

            ztk_free_string(str_obj);
        }
    }

    *(int*)((char*)board + 0x140 + wb)  = 0x100;
    *(int*)((char*)board + 0x144 + wb)  = 0x100;
    *(char*)((char*)board + 0x154 + wb) = 0;
    *(char*)((char*)board + 0x155 + wb) = 0;

    if (*(char*)((char*)board + 0x15B + wb) != 0 && g_fn_DestroyAll) {
        int num_curves = *(int*)((char*)board + 0x8C + wb);
        if (num_curves < 1) num_curves = 1;
        if (num_curves > 10) num_curves = 10;

        void *curve0 = *(void**)((char*)board + 0x5C + wb);
        void *curve_vftable = NULL;
        if (curve0 && !IsBadReadPtr(curve0, sizeof(void*))) {
            curve_vftable = *(void**)curve0;
        }

        int has_extracurve = (GetModuleHandleA("zumaextracurve.dll") != NULL);
        void **extra_curves = NULL;
        if (has_extracurve) {
            void *ptr68 = *(void**)((char*)board + 0x68 + wb);
            if (ptr68 && !IsBadReadPtr(ptr68, sizeof(void*) * num_curves)) {
                if (!curve_vftable || *(void**)ptr68 != curve_vftable) {
                    extra_curves = (void**)ptr68;
                }
            }
        }

        for (int i = 0; i < num_curves; i++) {
            void *curve = NULL;
            if (i < 3) {
                curve = *(void**)((char*)board + 0x5C + wb + (size_t)i * 4);
            } else if (extra_curves) {
                curve = extra_curves[i];
            }
            if (curve && !IsBadReadPtr(curve, 0x40)) {
                if (!curve_vftable || *(void**)curve == curve_vftable) {
                    typedef void (__thiscall *fn_DestroyAll_t)(void *c);
                    ((fn_DestroyAll_t)g_fn_DestroyAll)(curve);
                }
            }
        }
    }

    ztk_log("DevVIP Cheat triggered: added %d points (score: %d/%d), primed destroyall",
            diff, cur_score + (diff > 0 ? diff : 0), target_score);
}

__declspec(dllexport) void* __cdecl ZTK_GetActiveHelpBackdrop(void)
{
    if (!ZTK_IsActive() || !is_current_user_dev_tester() || !g_ResMgr) {
        return NULL;
    }
    /* Query ResourceManager fresh every call to avoid returning freed HelpScreen Image* pointers */
    void *imgFront = ztk_get_res_image(g_ResMgr, "IMAGE_HELP_FRONT_DEV");
    void *imgBack  = ztk_get_res_image(g_ResMgr, "IMAGE_HELP_BACK_DEV");
    g_imgHelpFrontDev = imgFront;
    g_imgHelpBackDev  = imgBack;
    const size_t min_img = zhu_img_min_bytes();
    void *best = NULL;
    int best_w = 0;
    if (imgFront && !IsBadReadPtr(imgFront, min_img)) {
        int fw = zhu_img_width(imgFront);
        int fh = zhu_img_height(imgFront);
        if (fw > 0 && fw <= 4096 && fh > 0 && fh <= 4096) {
            best = imgFront;
            best_w = fw;
        }
    }
    if (imgBack && !IsBadReadPtr(imgBack, min_img)) {
        int bw = zhu_img_width(imgBack);
        int bh = zhu_img_height(imgBack);
        if (bw > 0 && bw <= 4096 && bh > 0 && bh <= 4096) {
            if (!best || bw > best_w) {
                best = imgBack;
                best_w = bw;
            }
        }
    }
    return best;
}

__declspec(dllexport) int __cdecl ZTK_DrawHelpScreen(void *helpScreen, void *graphics, void *fnDrawImage)
{
    if (fnDrawImage) {
        g_fn_DrawImage = fnDrawImage;
    }

    if (!ZTK_IsActive() || !is_current_user_dev_tester() || !helpScreen || !graphics) {
        return 0; /* Vanilla fallback */
    }

    if (!g_help_resolved) {
        ztk_resolve_help_signatures();
    }
    if (fnDrawImage) {
        g_fn_DrawImage = fnDrawImage;
    }
    if (!g_fn_DrawImage || !g_fn_DrawImageCel || !g_fn_SetFont || !g_fn_SetColor || !g_fn_DrawString) {
        return 0;
    }

    const int vc80 = zuma_abi_is_vc80();
    /* 1. Hide the four vanilla tutorial sibling widgets */
    if (vc80) {
        for (int off = 0x90; off <= 0x9C; off += 4) {
            void *w = *(void**)((char*)helpScreen + off);
            if (ztk_is_valid_ptr(w, 0x60)) {
                *(char*)((char*)w + 0x54) = 0; /* mVisible = false */
            }
        }
    } else {
        for (int off = 0x60; off <= 0x6C; off += 4) {
            void *w = *(void**)((char*)helpScreen + off);
            if (w) {
                *(char*)((char*)w + 0x19) = 0; /* mVisible = false */
            }
        }
    }

    /* 2. Retrieve image pointers from ResourceManager */
    void *imgHelpBackDev  = ztk_get_res_image(g_ResMgr, "IMAGE_HELP_BACK_DEV");
    void *imgHelpFrontDev = ztk_get_res_image(g_ResMgr, "IMAGE_HELP_FRONT_DEV");
    if (imgHelpBackDev)  g_imgHelpBackDev  = imgHelpBackDev;
    if (imgHelpFrontDev) g_imgHelpFrontDev = imgHelpFrontDev;
    void *imgTutMouseM    = ztk_get_res_image(g_ResMgr, "IMAGE_TUT_MOUSE_M");
    void *imgTutTemple5   = ztk_get_res_image(g_ResMgr, "IMAGE_TUT_TEMPLE5");

    /* Tutorial balls rendered directly from native PopCap baBall textures */
    void *imgBallRed    = ztk_get_res_image(g_ResMgr, "IMAGE_RED_BALL");
    void *imgBallYellow = ztk_get_res_image(g_ResMgr, "IMAGE_YELLOW_BALL");
    void *imgBallGreen  = ztk_get_res_image(g_ResMgr, "IMAGE_GREEN_BALL");
    void *imgBallBlue   = ztk_get_res_image(g_ResMgr, "IMAGE_BLUE_BALL");
    void *imgBallPurple = ztk_get_res_image(g_ResMgr, "IMAGE_PURPLE_BALL");
    if (!imgBallRed    && g_ppImageBallRed)    imgBallRed    = *g_ppImageBallRed;
    if (!imgBallYellow && g_ppImageBallYellow) imgBallYellow = *g_ppImageBallYellow;
    if (!imgBallGreen  && g_ppImageBallGreen)  imgBallGreen  = *g_ppImageBallGreen;
    if (!imgBallBlue   && g_ppImageBallBlue)   imgBallBlue   = *g_ppImageBallBlue;
    if (!imgBallPurple && g_ppImageBallPurple) imgBallPurple = *g_ppImageBallPurple;
    if (!g_ImageExplosion) g_ImageExplosion  = ztk_get_res_image(g_ResMgr, "IMAGE_EXPLOSION");

    if (!imgHelpBackDev && g_ppImageHelpBack) {
        imgHelpBackDev = *g_ppImageHelpBack;
    }
    if (!imgHelpFrontDev) {
        return 0; /* Fallback if assets not yet loaded */
    }

    fn_DrawImage drawImage       = (fn_DrawImage)g_fn_DrawImage;
    fn_DrawImageCel drawImageCel = (fn_DrawImageCel)g_fn_DrawImageCel;

    /* 3. Dynamic Resolution Scaling: Adaptively retrieve HelpScreen dimensions across all resolutions */
    size_t hs_dim_off = vc80 ? 0x38u : 0x10u;
    int scr_w = *(int*)((char*)helpScreen + hs_dim_off);
    int scr_h = *(int*)((char*)helpScreen + hs_dim_off + 4u);
    void ***app_ptr_dim = ztk_get_app_ptr();
    if (scr_w <= 0 || scr_h <= 0) {
        if (app_ptr_dim && *app_ptr_dim) {
            scr_w = zhu_app_screen_w(*app_ptr_dim);
            scr_h = zhu_app_screen_h(*app_ptr_dim);
        } else {
            scr_w = 640;
            scr_h = 480;
        }
    }
    float scale_w = (float)scr_w / 640.0f;
    float scale_h = (float)scr_h / 480.0f;
    float s = scale_w < scale_h ? scale_w : scale_h;
    if (s <= 0.0f) s = 1.0f;

    #define D_LX(v) ((int)((float)(v) * s + 0.5f))
    #define D_LY(v) ((int)((float)(v) * s + 0.5f))
    #define D_CFG_X(fld, def640) ((cfg && (cfg->fld) > 0) ? (cfg->fld) : D_LX(def640))
    #define D_CFG_Y(fld, def480) ((cfg && (cfg->fld) > 0) ? (cfg->fld) : D_LY(def480))

    const ZRH_LayoutConfig *cfg = ztk_get_layout();

    int col1_cx = D_CFG_X(dev_help_col1_x, 162);
    int col2_cx = D_CFG_X(dev_help_col2_x, 478);

    /* Compute full window (W, H) and 4:3 offsets (xo, yo, cw, ch) to center widescreen HelpScreen backdrops */
    int win_w = scr_w;
    int win_h = scr_h;
    if (app_ptr_dim && *app_ptr_dim) {
        int aw = zhu_app_screen_w(*app_ptr_dim);
        int ah = zhu_app_screen_h(*app_ptr_dim);
        if (aw > 0 && ah > 0) {
            win_w = aw;
            win_h = ah;
        }
    }
    float sw_full = (float)win_w / 640.0f;
    float sh_full = (float)win_h / 480.0f;
    float s_full = sw_full < sh_full ? sw_full : sh_full;
    int cw_full = (int)(640.0f * s_full + 0.5f);
    int ch_full = (int)(480.0f * s_full + 0.5f);
    int xo = (win_w - cw_full) / 2;
    int yo = (win_h - ch_full) / 2;

    /* Render solid stone background and gold masked frame in local coordinate space */
    const size_t min_img = zhu_img_min_bytes();
    if (imgHelpBackDev) {
        int bw = !IsBadReadPtr(imgHelpBackDev, min_img) ? zhu_img_width(imgHelpBackDev) : 0;
        int bh = !IsBadReadPtr(imgHelpBackDev, min_img) ? zhu_img_height(imgHelpBackDev) : 0;
        int back_x = D_CFG_X(help_back_x, 11);
        int back_y = D_CFG_Y(help_back_y, 51);
        if (bw > cw_full) {
            back_x = ((win_w - bw) / 2) - xo;
            if (bh > 0) {
                back_y = ((win_h - bh) / 2) - yo;
            }
        }
        drawImage(graphics, imgHelpBackDev, back_x, back_y);
    }
    {
        int fw = !IsBadReadPtr(imgHelpFrontDev, min_img) ? zhu_img_width(imgHelpFrontDev) : 0;
        int fh = !IsBadReadPtr(imgHelpFrontDev, min_img) ? zhu_img_height(imgHelpFrontDev) : 0;
        int fx = (fw > 0) ? (((win_w - fw) / 2) - xo) : 0;
        int fy = (fh > 0) ? (((win_h - fh) / 2) - yo) : 0;
        drawImage(graphics, imgHelpFrontDev, fx, fy);
    }

    /* 4. Font PopCap Native:
     *    fontTitle: FONT_BROWNTITLE (NativeAlienExtended16) with Sandy Aztec Glow
     *    fontHeading: FONT_FLOAT (CancunFloat14) native PopCap
     *    fontBody: FONT_MAIN10 (Cancun10) for instructional body text
     *    fontPlain: FONT_PLAIN (Arial12Bold) specifically for CLICK! labels
     */
    void *fontTitle   = g_ppFontBrownTitle ? *g_ppFontBrownTitle : NULL;
    void *fontHeading = (g_ppFontCancun14 && *g_ppFontCancun14) ? *g_ppFontCancun14 : (g_ppFontDialog ? *g_ppFontDialog : fontTitle);
    void *fontBody    = (g_ppFontCancun10 && *g_ppFontCancun10) ? *g_ppFontCancun10 : (g_ppFontPlain ? *g_ppFontPlain : fontHeading);
    void *fontPlain   = (g_ppFontPlain && *g_ppFontPlain) ? *g_ppFontPlain : fontBody;

    PopCapColor colCyan   = {   0, 229, 255, 255 }; /* 0x00E5FF - DevTester Neon Cyan */
    PopCapColor colGold   = { 255, 234,   1, 255 }; /* 0xFFEA01 - Aztec Gold */
    PopCapColor colYellow = { 255, 255,   0, 255 }; /* 0xFFFF00 - Highlight Yellow */
    PopCapColor colAmber  = { 255, 185,  45, 255 }; /* 0xFFB92D - Aztec Warm Amber */
    PopCapColor colWhite  = { 255, 255, 255, 255 }; /* 0xFFFFFF - Crisp White */

    /* =========================================================================
     * HEADER: "DEVELOPER MODE" adaptively centered (cx = scr_w / 2)
     * Effect: Sandy Grain Glow (Aztec sand granular texture)
     * ========================================================================= */
    int title_x = D_CFG_X(dev_help_title_x, 320);
    int title_y = D_CFG_Y(dev_help_title_y, 28);
    int sub_x   = D_CFG_X(dev_help_subtitle_x, 320);
    int subtitle_y = D_CFG_Y(dev_help_subtitle_y, 78);

    if (fontTitle) {
        ztk_draw_text_sandy_glow(graphics, fontTitle, "DEVELOPER MODE", title_x, title_y);
    }
    if (fontBody) {
        ztk_draw_text_centered(graphics, fontBody,
            "Special Testing Profile  -  Unrestricted Game Access", sub_x, subtitle_y, &colGold);
    }

    /* =========================================================================
     * SECTION 1 (LEFT): ADVENTURE MODE (Center: col1_cx)
     * ========================================================================= */
    int adv_hdr_y = D_CFG_Y(dev_help_adv_header_y, 108);
    if (fontHeading) {
        ztk_draw_text_centered(graphics, fontHeading, "ADVENTURE MODE", col1_cx, adv_hdr_y, &colYellow);
    }

    /* Temple 5 preview graphic with glowing green door */
    if (imgTutTemple5) {
        int temple_x = D_CFG_X(help_dev_temple5_x, 67);
        int temple_y = D_CFG_Y(help_dev_temple5_y, 114);
        drawImage(graphics, imgTutTemple5, temple_x, temple_y);
    }

    int adv_text_x  = D_CFG_X(dev_help_adv_text_x, 30);
    int adv_text_y  = D_CFG_Y(dev_help_adv_text_y, 206);
    int adv_spacing = D_CFG_Y(dev_help_adv_text_spacing, 18);

    if (fontBody) {
        ztk_draw_text_left(graphics, fontBody, "* All 13 Stages Unlocked From Start", adv_text_x, adv_text_y, &colWhite);
        ztk_draw_text_left(graphics, fontBody, "* Direct Temple 5 Access to Secret", adv_text_x, adv_text_y + adv_spacing, &colWhite);
        ztk_draw_text_left(graphics, fontBody, "  Stage 13 (\"The Void\")", adv_text_x, adv_text_y + adv_spacing * 2, &colCyan);
    }

    /* =========================================================================
     * SECTION 2 (RIGHT): GAUNTLET MODE (Center: col2_cx)
     * ========================================================================= */
    int gaunt_hdr_y = D_CFG_Y(dev_help_gaunt_header_y, 108);
    if (fontHeading) {
        ztk_draw_text_centered(graphics, fontHeading, "GAUNTLET MODE", col2_cx, gaunt_hdr_y, &colYellow);
    }

    int g_text_x      = D_CFG_X(dev_help_gaunt_text_x, 343);
    int gaunt_text_y  = D_CFG_Y(dev_help_gaunt_text_y, 132);
    int gaunt_spacing = D_CFG_Y(dev_help_gaunt_text_spacing, 21);

    if (fontBody) {
        ztk_draw_text_left(graphics, fontBody, "* All Levels Unlocked in Gauntlet", g_text_x, gaunt_text_y, &colWhite);
        ztk_draw_text_left(graphics, fontBody, "* Practice & Survival Modes Active", g_text_x, gaunt_text_y + gaunt_spacing, &colWhite);
        ztk_draw_text_left(graphics, fontBody, "* Full Sun God Rank Access Unlocked", g_text_x, gaunt_text_y + gaunt_spacing * 2, &colGold);
        ztk_draw_text_left(graphics, fontBody, "* Jump to Any Difficulty Tier or Map", g_text_x, gaunt_text_y + gaunt_spacing * 3, &colAmber);
    }

    /* =========================================================================
     * SECTION 3 (BOTTOM): MIDDLE MOUSE BUTTON CHEAT (Center: col1_cx)
     * ========================================================================= */
    int cheat_hdr_y = D_CFG_Y(dev_help_cheat_header_y, 282);
    if (fontHeading) {
        ztk_draw_text_centered(graphics, fontHeading,
            "MIDDLE MOUSE BUTTON", col1_cx, cheat_hdr_y, &colCyan);
    }

    int cheat_text_x  = D_CFG_X(dev_help_cheat_text_x, 30);
    int cheat_text_y  = D_CFG_Y(dev_help_cheat_text_y, 304);
    int cheat_spacing = D_CFG_Y(dev_help_cheat_text_spacing, 18);

    if (fontBody) {
        ztk_draw_text_left(graphics, fontBody,
            "Just play normally, or click Middle Mouse", cheat_text_x, cheat_text_y, &colWhite);
        ztk_draw_text_left(graphics, fontBody,
            "Button at any time to end it all and advance!", cheat_text_x, cheat_text_y + cheat_spacing, &colWhite);
        ztk_draw_text_left(graphics, fontBody,
            "* Instantly awards full target score", cheat_text_x, cheat_text_y + cheat_spacing * 2, &colGold);
        ztk_draw_text_left(graphics, fontBody,
            "* Triggers Zuma DestroyAll & clears all balls", cheat_text_x, cheat_text_y + cheat_spacing * 3, &colGold);
        ztk_draw_text_left(graphics, fontBody,
            "* Automatically completes the current stage", cheat_text_x, cheat_text_y + cheat_spacing * 4, &colAmber);
    }

    /* =========================================================================
     * INTERACTIVE DEMO: 5 BALLS + MIDDLE CLICK DESTROYALL ANIMATION (Center: col2_cx)
     * ========================================================================= */
    int update_cnt = *(int*)((char*)helpScreen + (vc80 ? 0x24 : 0x4C));
    if (update_cnt <= 0) update_cnt = (int)(GetTickCount() / 10u);
    int cycle = update_cnt % 180;
    int is_clicking = (cycle >= 100 && cycle <= 145);

    /* 5 Zuma balls centered at demo_balls_x (keep 32px native sprite spacing unscaled) */
    int ball_spacing  = (cfg && cfg->dev_help_demo_balls_spacing > 0) ? cfg->dev_help_demo_balls_spacing : 32;
    int ball_center_x = (cfg && cfg->dev_help_demo_balls_x > 0) ? cfg->dev_help_demo_balls_x : col2_cx;
    int base_ball_x   = ball_center_x - (4 * ball_spacing) / 2 - 16;
    int ball_x[5] = {
        base_ball_x,
        base_ball_x + ball_spacing,
        base_ball_x + ball_spacing * 2,
        base_ball_x + ball_spacing * 3,
        base_ball_x + ball_spacing * 4
    };
    int ball_y = D_CFG_Y(dev_help_demo_balls_y, 295);

    /* Clockwise ball rotation with slow cadence */
    __attribute__((unused)) int ball_cel = (50 - ((update_cnt / 3) % 50)) % 50;

    void *ball_imgs[5] = {
        imgBallRed,
        imgBallYellow,
        imgBallGreen,
        imgBallBlue,
        imgBallPurple
    };

    if (cycle < 100) {
        /* PHASE 1: 5 balls rotating clockwise with 90 degree CCW orientation (-PI/2) */
        for (int i = 0; i < 5; i++) {
            if (ball_imgs[i]) {
                int rows = zhu_img_num_rows(ball_imgs[i]);
                if (rows <= 0) rows = 50;
                int cel = (update_cnt / 3) % rows;
                if (g_fn_DrawImageRotatedF) {
                    PopCapRect rc;
                    rc.mX = 0;
                    rc.mY = cel * 32;
                    rc.mWidth = 32;
                    rc.mHeight = 32;
                    if (vc80) {
                        typedef void (__thiscall *fn_DrawImageRotatedF_VC80)(
                            void *g, void *img, float x, float y, double rot,
                            float rot_cx, float rot_cy, const PopCapRect *srcRect);
                        ((fn_DrawImageRotatedF_VC80)g_fn_DrawImageRotatedF)(graphics, ball_imgs[i],
                            (float)ball_x[i], (float)ball_y, -1.5707963267948966,
                            rc.mWidth * 0.5f, rc.mHeight * 0.5f, &rc);
                    } else {
                        ((fn_DrawImageRotatedF)g_fn_DrawImageRotatedF)(graphics, ball_imgs[i],
                            (float)ball_x[i], (float)ball_y, -1.5707963267948966, &rc);
                    }
                } else {
                    drawImageCel(graphics, ball_imgs[i], ball_x[i], ball_y, cel);
                }
            }
        }
    } else if (cycle <= 145) {
        /* PHASE 2: Middle click triggered -> DestroyAll explosion animation with Additive Blending (mDrawMode=1) */
        int exp_frame = (cycle - 100) / 3; /* 0 .. 15 */
        if (exp_frame > 16) exp_frame = 16;

        if (g_ImageExplosion) {
            int old_draw_mode = *(int*)((char*)graphics + 0x44);
            *(int*)((char*)graphics + 0x44) = 1; /* PopCap Additive Blending: eliminate black border box */
            for (int i = 0; i < 5; i++) {
                drawImageCel(graphics, g_ImageExplosion, ball_x[i] - 26, ball_y - 27, exp_frame);
            }
            *(int*)((char*)graphics + 0x44) = old_draw_mode; /* Restore to normal draw mode */
        }

        /* Floating bonus score (+100) rising upwards matching Zuma DestroyAll */
        int float_offset = (cycle - 100) / 2;
        if (fontBody) {
            for (int i = 0; i < 5; i++) {
                ztk_draw_text_centered(graphics, fontBody, "+100", ball_x[i] + 16, ball_y - 6 - float_offset, &colGold);
            }
        }
    } else {
        /* PHASE 3: Balls fully cleared (Clear!) */
        if (fontBody) {
            int clear_x = (cfg && cfg->dev_help_demo_clear_x > 0) ? cfg->dev_help_demo_clear_x : ball_center_x;
            int clear_y = D_CFG_Y(dev_help_demo_clear_y, 303);
            ztk_draw_text_centered(graphics, fontBody, "STAGE CLEARED!", clear_x, clear_y, &colGold);
        }
    }

    /* Mouse animation icon centered beneath 5 balls (Sprite tut_mouse_m unscaled 40x29) */
    if (imgTutMouseM) {
        int cel = is_clicking ? 1 : 0;
        int mouse_x = (cfg && cfg->dev_help_demo_mouse_x > 0) ? cfg->dev_help_demo_mouse_x : (ball_center_x + D_LX(30));
        int mouse_y = D_CFG_Y(dev_help_demo_mouse_y, 350);
        int click_x = (cfg && cfg->dev_help_demo_click_x > 0) ? cfg->dev_help_demo_click_x : (mouse_x - D_LX(50));
        int click_y = D_CFG_Y(dev_help_demo_click_y, 362);

        /* Animation status label above mouse: Arial CLICK! when middle button is pressed */
        if (is_clicking && fontPlain) {
            ztk_draw_text_centered(graphics, fontPlain, "CLICK!", click_x, click_y, &colWhite);
        }

        drawImageCel(graphics, imgTutMouseM, mouse_x, mouse_y, cel);
    }
    #undef D_CFG_Y
    #undef D_CFG_X
    #undef D_LX
    #undef D_LY

    return 1;
}

static ZHU_Hook s_ztk_hk_getimg;
static DWORD s_ztk_tls_in_synth = TLS_OUT_OF_INDEXES;
static CRITICAL_SECTION s_ztk_synth_cs;
static volatile LONG s_ztk_synth_cs_init = 0;

static void ztk_tint_inplace(ZasImageLibImg *img, int mode)
{
    if (!img || !img->mBits || img->mWidth <= 0 || img->mHeight <= 0) return;
    size_t npx = (size_t)img->mWidth * (size_t)img->mHeight;
    uint32_t *bits = img->mBits;
    for (size_t i = 0u; i < npx; ++i) {
        uint32_t px = bits[i];
        uint32_t a = px & 0xFF000000u;
        uint8_t r = (uint8_t)((px >> 16) & 0xFFu);
        uint8_t g = (uint8_t)((px >>  8) & 0xFFu);
        uint8_t b = (uint8_t)( px        & 0xFFu);
        uint8_t ro = r, go = g, bo = b;
        if (mode == 0) {
            /* DialogButtonLocked: neutral darkened stone slate */
            float gray = (1.85f * (float)r - 0.15f * (float)g - 0.65f * (float)b) * 0.72f;
            if (gray < 0.0f) gray = 0.0f; else if (gray > 255.0f) gray = 255.0f;
            ro = zas_clamp_u8_d((double)gray * 0.94);
            go = zas_clamp_u8_d((double)gray * 0.97);
            bo = zas_clamp_u8_d((double)gray * 1.03);
        } else if (mode == 1) {
            /* helpfront_dev / helpback_dev: Aztec slate-teal tint preserving luminance */
            double h, s, v;
            zas_rgb_to_hsv(r, g, b, &h, &s, &v);
            double nh = 186.0 + (h - 40.0) * 0.18;
            double ns = zas_clamp01(s * 0.42 + 0.12);
            double nv = zas_clamp01(v * 0.92);
            zas_hsv_to_rgb(nh, ns, nv, &ro, &go, &bo);
        } else {
            /* advtemple5 / advdoor5 / advtemple5_tut: obsidian-amethyst / violet-gold */
            double h, s, v;
            zas_rgb_to_hsv(r, g, b, &h, &s, &v);
            double nh = (s > 0.25 && v > 0.55) ? (278.0 + (h - 40.0) * 0.25) : 268.0;
            double ns = zas_clamp01(s * 0.68 + 0.18);
            double nv = zas_clamp01(v * 0.88);
            zas_hsv_to_rgb(nh, ns, nv, &ro, &go, &bo);
        }
        bits[i] = a | ((uint32_t)ro << 16) | ((uint32_t)go << 8) | (uint32_t)bo;
    }
}

static ZasImageLibImg *ztk_synth_tut_mouse_m(ZasGetImageFn orig, int look_for_alpha)
{
    ZasImageLibImg *src = zas_call_orig_or_webp_base(orig, "images/tut_mouse_r", look_for_alpha);
    if (!src) return NULL;
    int w = src->mWidth, h = src->mHeight;
    int cols = (w >= 40) ? 2 : 1;
    int cw = w / cols;
    for (int col = 0; col < cols; ++col) {
        int x0 = col * cw;
        /* Mirror unhighlighted left button half onto right half */
        for (int y = 0; y < h; ++y) {
            for (int x = cw / 2; x < cw; ++x) {
                int mx = (cw - 1) - x;
                if (mx < 0) mx = 0;
                src->mBits[(size_t)y * (size_t)w + (size_t)(x0 + x)] =
                    src->mBits[(size_t)y * (size_t)w + (size_t)(x0 + mx)];
            }
        }
        /* Highlight center middle-button / scroll wheel on pressed frame (col == 1) */
        if (col == 1) {
            int wx0 = (int)(cw * 0.42), wx1 = (int)(cw * 0.58);
            int wy0 = (int)(h * 0.10),  wy1 = (int)(h * 0.46);
            for (int y = wy0; y <= wy1 && y < h; ++y) {
                for (int x = wx0; x <= wx1 && x < cw; ++x) {
                    uint32_t px = src->mBits[(size_t)y * (size_t)w + (size_t)(x0 + x)];
                    uint32_t a = px & 0xFF000000u;
                    src->mBits[(size_t)y * (size_t)w + (size_t)(x0 + x)] = a | 0x00FFD648u;
                }
            }
        }
    }
    return src;
}

static uint8_t *s_ztk_hfd_rgb   = NULL; /* 640x480x3 */
static uint8_t *s_ztk_hfd_alpha = NULL; /* 640x480 */
static uint8_t *s_ztk_hbd_rgb   = NULL; /* 618x363x3 */
static uint8_t *s_ztk_t5_rgb    = NULL; /* 391x100x3 */
static uint8_t *s_ztk_t5_alpha  = NULL; /* 391x100 */

static uint8_t *ztk_img_to_rgb(ZasImageLibImg *im)
{
    if (!im || !im->mBits || im->mWidth <= 0 || im->mHeight <= 0) return NULL;
    size_t np = (size_t)im->mWidth * (size_t)im->mHeight;
    uint8_t *rgb = (uint8_t *)malloc(np * 3u);
    if (!rgb) return NULL;
    for (size_t i = 0; i < np; ++i) {
        uint32_t px = im->mBits[i];
        rgb[i * 3u + 0] = (uint8_t)((px >> 16) & 0xFFu);
        rgb[i * 3u + 1] = (uint8_t)((px >>  8) & 0xFFu);
        rgb[i * 3u + 2] = (uint8_t)( px        & 0xFFu);
    }
    return rgb;
}

static uint8_t *ztk_img_to_gray(ZasImageLibImg *im)
{
    if (!im || !im->mBits || im->mWidth <= 0 || im->mHeight <= 0) return NULL;
    size_t np = (size_t)im->mWidth * (size_t)im->mHeight;
    uint8_t *g = (uint8_t *)malloc(np);
    if (!g) return NULL;
    for (size_t i = 0; i < np; ++i) {
        uint32_t px = im->mBits[i];
        uint8_t a = (uint8_t)((px >> 24) & 0xFFu);
        uint8_t r = (uint8_t)((px >> 16) & 0xFFu);
        uint8_t gr = (uint8_t)((px >>  8) & 0xFFu);
        uint8_t b = (uint8_t)( px        & 0xFFu);
        g[i] = (a < 255u && r == 255u && gr == 255u && b == 255u) ? a : (uint8_t)((r * 77u + gr * 150u + b * 29u) >> 8);
    }
    return g;
}

static ZasImageLibImg *ztk_pack_rgba_img(const uint8_t *rgb, const uint8_t *alpha, int w, int h)
{
    ZasImageLibImg *dst = zas_alloc_image(w, h, ztk_log);
    if (!dst) return NULL;
    size_t np = (size_t)w * (size_t)h;
    for (size_t i = 0; i < np; ++i) {
        uint32_t a = alpha ? (uint32_t)alpha[i] : 0xFFu;
        dst->mBits[i] = (a << 24) |
            ((uint32_t)rgb[i * 3u + 0] << 16) |
            ((uint32_t)rgb[i * 3u + 1] <<  8) |
            (uint32_t)rgb[i * 3u + 2];
    }
    return dst;
}

static ZasImageLibImg *ztk_pack_rgb_img(const uint8_t *rgb, int w, int h)
{
    return ztk_pack_rgba_img(rgb, NULL, w, h);
}

static ZasImageLibImg *ztk_pack_gray_img(const uint8_t *gray, int w, int h)
{
    ZasImageLibImg *dst = zas_alloc_image(w, h, ztk_log);
    if (!dst) return NULL;
    size_t np = (size_t)w * (size_t)h;
    for (size_t i = 0; i < np; ++i) {
        uint32_t v = gray[i];
        dst->mBits[i] = 0xFF000000u | (v << 16) | (v << 8) | v;
    }
    return dst;
}

static int ztk_ensure_help_dev(ZasGetImageFn orig)
{
    if (s_ztk_hfd_rgb && s_ztk_hfd_alpha && s_ztk_hbd_rgb) return 1;
    ZasImageLibImg *hf  = zas_call_orig_or_webp_base(orig, "images/helpfront", 0);
    ZasImageLibImg *hfa = zas_call_orig_or_webp_base(orig, "images/_helpfront", 0);
    ZasImageLibImg *hb  = zas_call_orig_or_webp_base(orig, "images/helpback", 0);
    int ok = 0;
    if (hf && hfa && hb && hf->mWidth == 640 && hf->mHeight == 480 &&
        hfa->mWidth == 640 && hfa->mHeight == 480 && hb->mWidth == 618 && hb->mHeight == 363) {
        uint8_t *hf_r = ztk_img_to_rgb(hf);
        uint8_t *hfa_g = ztk_img_to_gray(hfa);
        uint8_t *hb_r = ztk_img_to_rgb(hb);
        uint8_t *o_hfr = (uint8_t *)malloc(640u * 480u * 3u);
        uint8_t *o_hfa = (uint8_t *)malloc(640u * 480u);
        uint8_t *o_hbr = (uint8_t *)malloc(618u * 363u * 3u);
        if (hf_r && hfa_g && hb_r && o_hfr && o_hfa && o_hbr &&
            zc_proc_generate_help_dev(hf_r, hfa_g, hb_r, o_hfr, o_hfa, o_hbr)) {
            free(s_ztk_hfd_rgb); free(s_ztk_hfd_alpha); free(s_ztk_hbd_rgb);
            s_ztk_hfd_rgb = o_hfr; s_ztk_hfd_alpha = o_hfa; s_ztk_hbd_rgb = o_hbr;
            o_hfr = o_hfa = o_hbr = NULL;
            ok = 1;
        }
        free(hf_r); free(hfa_g); free(hb_r); free(o_hfr); free(o_hfa); free(o_hbr);
    }
    if (hf) zas_free_image(hf);
    if (hfa) zas_free_image(hfa);
    if (hb) zas_free_image(hb);
    return ok;
}

static int ztk_ensure_temple5(ZasGetImageFn orig)
{
    if (s_ztk_t5_rgb && s_ztk_t5_alpha) return 1;
    static const char *const k_rgb[11] = {
        "images/advtemple4", "images/advtemple1", "images/advtemple2", "images/advtemple3",
        "images/advmiddle",
        "images/advdoor4A", "images/advdoor4B", "images/advdoor4C",
        "images/advdoor1A", "images/advdoor1B", "images/advdoor1C"
    };
    static const char *const k_alp[4] = {
        "images/_advtemple4", "images/_advtemple1", "images/_advtemple2", "images/_advtemple3"
    };
    uint8_t *rb[11] = {0}, *ab[4] = {0};
    ZcProcImg ri[11], ai[4];
    int ok = 1;
    for (int i = 0; i < 11; ++i) {
        ZasImageLibImg *im = zas_call_orig_or_webp_base(orig, k_rgb[i], 0);
        if (!im) { ok = 0; break; }
        rb[i] = ztk_img_to_rgb(im);
        ri[i].w = im->mWidth; ri[i].h = im->mHeight; ri[i].data = rb[i];
        zas_free_image(im);
        if (!rb[i]) { ok = 0; break; }
    }
    if (ok) {
        for (int i = 0; i < 4; ++i) {
            ZasImageLibImg *im = zas_call_orig_or_webp_base(orig, k_alp[i], 0);
            if (!im) { ok = 0; break; }
            ab[i] = ztk_img_to_gray(im);
            ai[i].w = im->mWidth; ai[i].h = im->mHeight; ai[i].data = ab[i];
            zas_free_image(im);
            if (!ab[i]) { ok = 0; break; }
        }
    }
    int done = 0;
    if (ok) {
        uint8_t *o_rgb = (uint8_t *)malloc(391u * 100u * 3u);
        uint8_t *o_alp = (uint8_t *)malloc(391u * 100u);
        if (o_rgb && o_alp && zc_proc_generate_advtemple5(ri, 11, ai, 4, o_rgb, o_alp)) {
            free(s_ztk_t5_rgb); free(s_ztk_t5_alpha);
            s_ztk_t5_rgb = o_rgb; s_ztk_t5_alpha = o_alp;
            o_rgb = o_alp = NULL;
            done = 1;
        }
        free(o_rgb); free(o_alp);
    }
    for (int i = 0; i < 11; ++i) free(rb[i]);
    for (int i = 0; i < 4; ++i) free(ab[i]);
    return done;
}

static ZasImageLibImg *ztk_synth_advdoor5_proc(ZasGetImageFn orig)
{
    static const char *const k_dr[8] = {
        "images/advdoor4A", "images/advdoor4B", "images/advdoor4C",
        "images/advdoor1A", "images/advdoor1B", "images/advdoor1C",
        "images/advtemple4", "images/advtemple1"
    };
    uint8_t *rb[8] = {0};
    ZcProcImg ri[8];
    int ok = 1;
    for (int i = 0; i < 8; ++i) {
        ZasImageLibImg *im = zas_call_orig_or_webp_base(orig, k_dr[i], 0);
        if (!im) { ok = 0; break; }
        rb[i] = ztk_img_to_rgb(im);
        ri[i].w = im->mWidth; ri[i].h = im->mHeight; ri[i].data = rb[i];
        zas_free_image(im);
        if (!rb[i]) { ok = 0; break; }
    }
    ZasImageLibImg *out = NULL;
    if (ok) {
        uint8_t *o_rgb = (uint8_t *)malloc(192u * 50u * 3u);
        if (o_rgb && zc_proc_generate_advdoor5(ri, 8, o_rgb)) {
            out = ztk_pack_rgb_img(o_rgb, 192, 50);
        }
        free(o_rgb);
    }
    for (int i = 0; i < 8; ++i) free(rb[i]);
    return out;
}

static volatile LONG s_ztk_cache_migrated = 0;

static void ztk_write_cache_stamp(const char *dir)
{
    if (!dir || !dir[0]) return;
    char stamp[MAX_PATH];
    snprintf(stamp, sizeof(stamp), "%s\\.ztk_cache_v2", dir);
    DWORD sattr = GetFileAttributesA(stamp);
    if (sattr != INVALID_FILE_ATTRIBUTES && !(sattr & FILE_ATTRIBUTE_DIRECTORY)) return;
    FILE *sf = fopen(stamp, "wb");
    if (sf) {
        fputs("v2\n", sf);
        fclose(sf);
    }
}

static void ztk_purge_stale_cache_in_dir(const char *dir)
{
    if (!dir || !dir[0]) return;
    DWORD dattr = GetFileAttributesA(dir);
    if (dattr == INVALID_FILE_ATTRIBUTES || !(dattr & FILE_ATTRIBUTE_DIRECTORY)) return;
    char stamp[MAX_PATH];
    snprintf(stamp, sizeof(stamp), "%s\\.ztk_cache_v2", dir);
    DWORD sattr = GetFileAttributesA(stamp);
    if (sattr != INVALID_FILE_ATTRIBUTES && !(sattr & FILE_ATTRIBUTE_DIRECTORY)) return;

    static const char *const k_stems[] = {
        "dialogbuttonlocked", "_dialogbuttonlocked",
        "tut_mouse_m", "_tut_mouse_m", "tut_mouse_m_",
        "helpfront_dev", "_helpfront_dev", "helpback_dev",
        "advtemple5", "_advtemple5", "advdoor5", "advtemple5_tut"
    };
    static const char *const k_exts[2] = { ".jpg", ".png" };
    int purged = 0;
    for (size_t i = 0; i < sizeof(k_stems) / sizeof(k_stems[0]); ++i) {
        for (int ei = 0; ei < 2; ++ei) {
            char fp[MAX_PATH];
            snprintf(fp, sizeof(fp), "%s\\%s%s", dir, k_stems[i], k_exts[ei]);
            if (DeleteFileA(fp)) purged++;
        }
    }
    ztk_write_cache_stamp(dir);
    if (purged > 0) {
        ztk_log("[ZTK] Purged %d stale cached files in '%s' (migrated to .ztk_cache_v2)", purged, dir);
    }
}

static void ztk_migrate_cache_once(void)
{
    if (InterlockedCompareExchange(&s_ztk_cache_migrated, 1, 0) != 0) return;
    ztk_purge_stale_cache_in_dir("cached_images");
    char gdir[MAX_PATH] = {0};
    zas_get_game_dir(gdir, MAX_PATH);
    if (gdir[0]) {
        char d[MAX_PATH];
        snprintf(d, sizeof(d), "%s\\cached_images", gdir);
        ztk_purge_stale_cache_in_dir(d);
    }
}

static void * __cdecl hk_ztk_ImageLibGetImage(void *msvc_str, int look_for_alpha)
{
    ZasGetImageFn orig = (ZasGetImageFn)(uintptr_t)s_ztk_hk_getimg.trampoline;
    if (!orig) return NULL;
    if (s_ztk_tls_in_synth != TLS_OUT_OF_INDEXES && TlsGetValue(s_ztk_tls_in_synth) != NULL) {
        return orig(msvc_str, look_for_alpha);
    }

    if (s_ztk_tls_in_synth != TLS_OUT_OF_INDEXES) {
        TlsSetValue(s_ztk_tls_in_synth, (LPVOID)(uintptr_t)1);
    }
    void *img = orig(msvc_str, look_for_alpha);
    if (img) {
        if (s_ztk_tls_in_synth != TLS_OUT_OF_INDEXES) {
            TlsSetValue(s_ztk_tls_in_synth, NULL);
        }
        return img;
    }

    char req[280] = {0}, stem[128] = {0};
    zhu_read_msvc_string(msvc_str, req, sizeof(req));
    zas_normalize_stem(req, stem, sizeof(stem));

    int is_ztk_stem =
        (strcmp(stem, "dialogbuttonlocked") == 0) ||
        (strcmp(stem, "_dialogbuttonlocked") == 0) ||
        (strcmp(stem, "tut_mouse_m") == 0) ||
        (strcmp(stem, "tut_mouse_m_") == 0) ||
        (strcmp(stem, "helpfront_dev") == 0) ||
        (strcmp(stem, "_helpfront_dev") == 0) ||
        (strcmp(stem, "helpback_dev") == 0) ||
        (strcmp(stem, "advtemple5") == 0) ||
        (strcmp(stem, "_advtemple5") == 0) ||
        (strcmp(stem, "advdoor5") == 0) ||
        (strcmp(stem, "advtemple5_tut") == 0);
    if (!is_ztk_stem) {
        if (s_ztk_tls_in_synth != TLS_OUT_OF_INDEXES) {
            TlsSetValue(s_ztk_tls_in_synth, NULL);
        }
        return NULL;
    }

    int cs_locked = 0;
    if (s_ztk_synth_cs_init) {
        EnterCriticalSection(&s_ztk_synth_cs);
        cs_locked = 1;
    }

    ztk_migrate_cache_once();
    ZasImageLibImg *out = zas_try_load_cached(orig, stem, look_for_alpha);
    if (out) {
        if (cs_locked) LeaveCriticalSection(&s_ztk_synth_cs);
        if (s_ztk_tls_in_synth != TLS_OUT_OF_INDEXES) {
            TlsSetValue(s_ztk_tls_in_synth, NULL);
        }
        return out;
    }
    if (strcmp(stem, "dialogbuttonlocked") == 0) {
        out = zas_call_orig_or_webp_base(orig, "images/DialogButton", look_for_alpha);
        if (out) ztk_tint_inplace(out, 0);
    } else if (strcmp(stem, "_dialogbuttonlocked") == 0) {
        out = zas_call_orig_or_webp_base(orig, "images/_DialogButton", 0);
    } else if (strcmp(stem, "tut_mouse_m") == 0) {
        ZasImageLibImg *tr = zas_call_orig_or_webp_base(orig, "images/tut_mouse_r", 0);
        if (tr && tr->mWidth == 40 && tr->mHeight == 29) {
            uint8_t *tr_rgb = ztk_img_to_rgb(tr);
            uint8_t *tm_rgb = (uint8_t *)malloc(40u * 29u * 3u);
            if (tr_rgb && tm_rgb && zc_proc_generate_tut_mouse_m(tr_rgb, 40, 29, tm_rgb)) {
                out = ztk_pack_rgb_img(tm_rgb, 40, 29);
                if (out && look_for_alpha) {
                    ZasImageLibImg *ma = zas_call_orig_or_webp_base(orig, "images/tut_mouse_r_", 0);
                    if (ma && ma->mWidth == 40 && ma->mHeight == 29 && ma->mBits) {
                        for (int i = 0; i < 40 * 29; ++i) {
                            uint32_t alpha = ma->mBits[i] & 0xFFu;
                            out->mBits[i] = (out->mBits[i] & 0x00FFFFFFu) | (alpha << 24);
                        }
                    }
                    if (ma) zas_free_image(ma);
                }
            }
            free(tr_rgb); free(tm_rgb);
        }
        if (tr) zas_free_image(tr);
        if (!out) out = ztk_synth_tut_mouse_m(orig, look_for_alpha);
    } else if (strcmp(stem, "tut_mouse_m_") == 0) {
        out = zas_call_orig_or_webp_base(orig, "images/tut_mouse_r_", 0);
    } else if (strcmp(stem, "helpfront_dev") == 0) {
        if (ztk_ensure_help_dev(orig)) {
            out = look_for_alpha
                ? ztk_pack_rgba_img(s_ztk_hfd_rgb, s_ztk_hfd_alpha, 640, 480)
                : ztk_pack_rgb_img(s_ztk_hfd_rgb, 640, 480);
        }
        if (!out) {
            out = zas_call_orig_or_webp_base(orig, "images/helpfront", look_for_alpha);
            if (out) ztk_tint_inplace(out, 1);
        }
    } else if (strcmp(stem, "_helpfront_dev") == 0) {
        if (ztk_ensure_help_dev(orig)) out = ztk_pack_gray_img(s_ztk_hfd_alpha, 640, 480);
        if (!out) out = zas_call_orig_or_webp_base(orig, "images/_helpfront", 0);
    } else if (strcmp(stem, "helpback_dev") == 0) {
        if (ztk_ensure_help_dev(orig)) out = ztk_pack_rgb_img(s_ztk_hbd_rgb, 618, 363);
        if (!out) {
            out = zas_call_orig_or_webp_base(orig, "images/helpback", look_for_alpha);
            if (out) ztk_tint_inplace(out, 1);
        }
    } else if (strcmp(stem, "advtemple5") == 0) {
        if (ztk_ensure_temple5(orig)) {
            out = look_for_alpha
                ? ztk_pack_rgba_img(s_ztk_t5_rgb, s_ztk_t5_alpha, 391, 100)
                : ztk_pack_rgb_img(s_ztk_t5_rgb, 391, 100);
        }
        if (!out) {
            out = zas_call_orig_or_webp_base(orig, "images/advtemple4", look_for_alpha);
            if (out) ztk_tint_inplace(out, 2);
        }
    } else if (strcmp(stem, "_advtemple5") == 0) {
        if (ztk_ensure_temple5(orig)) out = ztk_pack_gray_img(s_ztk_t5_alpha, 391, 100);
        if (!out) out = zas_call_orig_or_webp_base(orig, "images/_advtemple4", 0);
    } else if (strcmp(stem, "advdoor5") == 0) {
        out = ztk_synth_advdoor5_proc(orig);
        if (!out) {
            ZasImageLibImg *src = zas_call_orig_or_webp_base(orig, "images/advdoor4a", look_for_alpha);
            if (src) {
                if (src->mWidth >= 4 && (src->mWidth % 4) == 0) {
                    int dw = (src->mWidth * 3) / 4;
                    ZasImageLibImg *crop = zas_alloc_image(dw, src->mHeight, ztk_log);
                    if (crop) {
                        for (int y = 0; y < src->mHeight; ++y) {
                            memcpy(crop->mBits + (size_t)y * (size_t)dw,
                                   src->mBits + (size_t)y * (size_t)src->mWidth,
                                   (size_t)dw * sizeof(uint32_t));
                        }
                        zas_free_image(src);
                        out = crop;
                    } else {
                        out = src;
                    }
                } else {
                    out = src;
                }
                ztk_tint_inplace(out, 2);
            }
        }
    } else if (strcmp(stem, "advtemple5_tut") == 0) {
        if (ztk_ensure_temple5(orig)) {
            ZasImageLibImg *full = ztk_pack_rgb_img(s_ztk_t5_rgb, 391, 100);
            ZasImageLibImg *dst = zas_alloc_image(190, 75, ztk_log);
            if (full && dst) {
                zas_bilinear_resize(full->mBits, 391, 100, dst->mBits, 190, 75);
                out = dst;
                dst = NULL;
            }
            if (full) zas_free_image(full);
            if (dst) zas_free_image(dst);
        }
        if (!out) {
            ZasImageLibImg *src = zas_call_orig_or_webp_base(orig, "images/advtemple4", 0);
            if (src) {
                ZasImageLibImg *dst = zas_alloc_image(190, 75, ztk_log);
                if (dst) {
                    zas_bilinear_resize(src->mBits, src->mWidth, src->mHeight, dst->mBits, 190, 75);
                    ztk_tint_inplace(dst, 2);
                    out = dst;
                }
                zas_free_image(src);
            }
        }
    }

    if (out) {
        if (zas_save_cached_image(stem, out, ztk_log)) {
            ztk_write_cache_stamp("cached_images");
            char gdir[MAX_PATH] = {0};
            zas_get_game_dir(gdir, MAX_PATH);
            if (gdir[0]) {
                char d[MAX_PATH];
                snprintf(d, sizeof(d), "%s\\cached_images", gdir);
                ztk_write_cache_stamp(d);
            }
        }
        ztk_log("[ZTK] Synthesized missing '%s' (%dx%d) from active mod retail donors", stem, out->mWidth, out->mHeight);
    }
    if (cs_locked) {
        LeaveCriticalSection(&s_ztk_synth_cs);
    }
    if (s_ztk_tls_in_synth != TLS_OUT_OF_INDEXES) {
        TlsSetValue(s_ztk_tls_in_synth, NULL);
    }
    return out;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)h; (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        if (!s_ztk_synth_cs_init) {
            InitializeCriticalSection(&s_ztk_synth_cs);
            s_ztk_synth_cs_init = 1;
        }
        if (s_ztk_tls_in_synth == TLS_OUT_OF_INDEXES) {
            s_ztk_tls_in_synth = TlsAlloc();
        }
        ztk_check_active();
        ztk_init_dev_profile();
        ztk_resolve_cheat_signatures();
        ztk_resolve_help_signatures();
        void *p_getimg = zhu_get_imagelib_getimage(ztk_log);
        if (p_getimg) {
            zhu_install_trampoline(&s_ztk_hk_getimg, p_getimg, 5,
                                   (void *)(uintptr_t)hk_ztk_ImageLibGetImage, "ImageLib::GetImage(ZTK)", ztk_log);
        }
        ztk_log("zumatestingkit.dll loaded (Active: %d)", g_active);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (s_ztk_tls_in_synth != TLS_OUT_OF_INDEXES) {
            TlsFree(s_ztk_tls_in_synth);
            s_ztk_tls_in_synth = TLS_OUT_OF_INDEXES;
        }
        if (r == NULL && s_ztk_synth_cs_init) {
            DeleteCriticalSection(&s_ztk_synth_cs);
            s_ztk_synth_cs_init = 0;
        }
    }
    return TRUE;
}
