#include "zc_win32_shim.h"
#include "../common/zc_platform.h"
#include "../common/zc_vfs.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TAG "ZC_WIN32"

/* =========================================================================
 * Guest Memory Helpers
 * ========================================================================= */

static int guest_read_u32(uc_engine *uc, uint32_t va, uint32_t *out) {
    return uc_mem_read(uc, va, out, 4) == UC_ERR_OK ? 0 : -1;
}

static int guest_write_u32(uc_engine *uc, uint32_t va, uint32_t val) {
    return uc_mem_write(uc, va, &val, 4) == UC_ERR_OK ? 0 : -1;
}

static int guest_read_cstr(uc_engine *uc, uint32_t va, char *buf, size_t cap) {
    if (!buf || cap == 0) return -1;
    buf[0] = '\0';
    if (va == 0) return -1;
    size_t i = 0;
    for (; i + 1 < cap; ++i) {
        char c = 0;
        if (uc_mem_read(uc, va + (uint32_t)i, &c, 1) != UC_ERR_OK) break;
        buf[i] = c;
        if (c == '\0') return 0;
    }
    buf[i] = '\0';
    return 0;
}

static uint32_t guest_write_static_cstr(ZcWin32Shim *shim, const char *s) {
    size_t len = strlen(s) + 1u;
    uint32_t va = shim->static_cursor;
    if (va + len > ZC_GUEST_DATA_BASE + ZC_GUEST_DATA_SIZE) return 0;
    uc_mem_write(shim->uc, va, s, len);
    shim->static_cursor = (va + (uint32_t)len + 3u) & ~3u;
    return va;
}

static uint32_t guest_write_static_bytes(ZcWin32Shim *shim, const void *data, size_t len) {
    uint32_t va = shim->static_cursor;
    if (va + len > ZC_GUEST_DATA_BASE + ZC_GUEST_DATA_SIZE) return 0;
    uc_mem_write(shim->uc, va, data, len);
    shim->static_cursor = (va + (uint32_t)len + 3u) & ~3u;
    return va;
}

uint32_t zc_win32_guest_alloc(ZcWin32Shim *shim, uint32_t size) {
    if (size == 0) size = 16;
    uint32_t aligned = (size + 15u) & ~15u;
    uint32_t addr = shim->heap_cursor;
    uint64_t end = (uint64_t)addr + aligned;
    if (end > ZC_GUEST_HEAP_MAX) return 0;

    while (end > shim->heap_mapped_end) {
        uint32_t chunk = 0x00400000u; /* 4 MB growth step */
        if (uc_mem_map(shim->uc, shim->heap_mapped_end, chunk, UC_PROT_ALL) != UC_ERR_OK) {
            return 0;
        }
        shim->heap_mapped_end += chunk;
    }
    shim->heap_cursor = (uint32_t)end;
    return addr;
}

/* =========================================================================
 * Handle Table & Loaded Real Guest DLLs
 * ========================================================================= */

typedef enum ZcHandleKind {
    ZC_HK_NONE = 0,
    ZC_HK_FILE,
    ZC_HK_FIND,
    ZC_HK_MUTEX,
    ZC_HK_EVENT,
    ZC_HK_HEAP,
    ZC_HK_MODULE,
    ZC_HK_HWND,
    ZC_HK_HDC,
    ZC_HK_REGKEY,
    ZC_HK_THREAD
} ZcHandleKind;

typedef struct ZcHandleEntry {
    ZcHandleKind kind;
    FILE *fp;
    char name[256];
    uint32_t val;
    uint32_t extra;
    uint32_t userdata;
    uint32_t style;
    uint32_t exstyle;
    uint32_t ctrl_id;
} ZcHandleEntry;

#define ZC_MAX_HANDLES 256
static ZcHandleEntry g_handles[ZC_MAX_HANDLES];

#define ZC_MAX_LOADED_DLLS 32
static ZcPeImage g_loaded_dlls[ZC_MAX_LOADED_DLLS];
static uint32_t g_loaded_dll_count = 0;
static uint32_t g_next_dll_base = 0x30000000u;

static uint32_t g_dd1_com_obj_va = 0;
static int g_bass_playing = 0;

static uint32_t alloc_handle(ZcHandleKind kind, FILE *fp, const char *name,
                             uint32_t val, uint32_t extra) {
    for (uint32_t i = 4; i < ZC_MAX_HANDLES; ++i) {
        if (g_handles[i].kind == ZC_HK_NONE) {
            g_handles[i].kind = kind;
            g_handles[i].fp = fp;
            g_handles[i].val = val;
            g_handles[i].extra = extra;
            if (name) {
                snprintf(g_handles[i].name, sizeof(g_handles[i].name), "%s", name);
            } else {
                g_handles[i].name[0] = '\0';
            }
            return 0x1000u + i * 4u;
        }
    }
    return 0;
}

static ZcHandleEntry *lookup_handle(uint32_t h) {
    if (h < 0x1010u || ((h - 0x1000u) & 3u) != 0) return NULL;
    uint32_t idx = (h - 0x1000u) / 4u;
    if (idx >= ZC_MAX_HANDLES || g_handles[idx].kind == ZC_HK_NONE) return NULL;
    return &g_handles[idx];
}

/* =========================================================================
 * Stub Registration & Dispatch Table
 * ========================================================================= */

static void normalize_upper(const char *src, char *dst, size_t cap) {
    size_t i = 0;
    for (; src && src[i] && i + 1 < cap; ++i) {
        dst[i] = (char)toupper((unsigned char)src[i]);
    }
    dst[i] = '\0';
}

static const char *extract_basename_ptr(const char *p) {
    if (!p) return "";
    const char *s1 = strrchr(p, '/');
    const char *s2 = strrchr(p, '\\');
    const char *b = p;
    if (s1 && s1 + 1 > b) b = s1 + 1;
    if (s2 && s2 + 1 > b) b = s2 + 1;
    return b;
}

static uint32_t register_stub(ZcWin32Shim *shim, const char *dll, const char *name,
                              uint16_t ordinal, uint16_t arg_count, ZcShimFn fn) {
    char dll_up[64];
    normalize_upper(dll, dll_up, sizeof(dll_up));

    for (uint32_t i = 0; i < shim->stub_count; ++i) {
        ZcApiStub *s = &shim->stubs[i];
        if (strcmp(s->dll, dll_up) == 0 && strcmp(s->name, name) == 0) {
            if (fn) {
                s->fn = fn;
                s->arg_count = arg_count;
                uint16_t pop_bytes = (arg_count == 0xFFFFu) ? 0u : (uint16_t)(arg_count * 4u);
                uint8_t code[4];
                if (pop_bytes == 0) {
                    code[0] = 0xC3; code[1] = 0x90; code[2] = 0x90; code[3] = 0x90;
                } else {
                    code[0] = 0xC2;
                    code[1] = (uint8_t)(pop_bytes & 0xFFu);
                    code[2] = (uint8_t)((pop_bytes >> 8) & 0xFFu);
                    code[3] = 0x90;
                }
                uc_mem_write(shim->uc, s->stub_va, code, 4);
            }
            return s->stub_va;
        }
    }

    if (shim->stub_count >= ZC_MAX_STUBS) return 0;
    uint32_t idx = shim->stub_count++;
    ZcApiStub *s = &shim->stubs[idx];
    memset(s, 0, sizeof(*s));
    snprintf(s->dll, sizeof(s->dll), "%s", dll_up);
    snprintf(s->name, sizeof(s->name), "%s", name);
    s->ordinal = ordinal;
    s->arg_count = arg_count;
    s->fn = fn;
    s->stub_va = ZC_GUEST_STUB_BASE + idx * 4u;

    uint16_t pop_bytes = (!fn || arg_count == 0xFFFFu) ? 0u : (uint16_t)(arg_count * 4u);
    uint8_t code[4];
    if (pop_bytes == 0) {
        code[0] = 0xC3;
        code[1] = 0x90;
        code[2] = 0x90;
        code[3] = 0x90;
    } else {
        code[0] = 0xC2;
        code[1] = (uint8_t)(pop_bytes & 0xFFu);
        code[2] = (uint8_t)((pop_bytes >> 8) & 0xFFu);
        code[3] = 0x90;
    }
    uc_mem_write(shim->uc, s->stub_va, code, 4);
    return s->stub_va;
}

static uint32_t find_or_create_stub(ZcWin32Shim *shim, const char *dll,
                                    const char *name, uint16_t ordinal) {
    char dll_up[64];
    normalize_upper(dll, dll_up, sizeof(dll_up));
    for (uint32_t i = 0; i < shim->stub_count; ++i) {
        ZcApiStub *s = &shim->stubs[i];
        if (strcmp(s->dll, dll_up) == 0) {
            if ((name && name[0] && strcmp(s->name, name) == 0) ||
                (ordinal != 0 && s->ordinal == ordinal && name && name[0] == '#')) {
                return s->stub_va;
            }
        }
    }
    return register_stub(shim, dll_up, (name && name[0]) ? name : "#unknown",
                         ordinal, 0u, NULL);
}

/* Stack helper when a stub is registered with arg_count=0 (plain RET 0xC3)
 * and wants to return normally as __stdcall(N args) */
static void stdcall_normal_ret(ZcWin32Shim *s, uint32_t orig_esp,
                               uint32_t ret_eip, uint16_t arg_count) {
    if (arg_count > 0) {
        uint32_t new_esp = orig_esp + (uint32_t)arg_count * 4u;
        guest_write_u32(s->uc, new_esp, ret_eip);
        uc_reg_write(s->uc, UC_X86_REG_ESP, &new_esp);
    }
}

/* =========================================================================
 * Shimmed Win32 + DDraw7 + DSound + BASS Implementations
 * ========================================================================= */

static uint32_t sh_ReturnOne(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 1u;
}

static uint32_t sh_ReturnZero(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 0u;
}

/* ---- KERNEL32 ---- */
static uint32_t sh_GetVersion(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 0x0A280105u;
}

static uint32_t sh_GetVersionExA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t ptr = a[0];
    if (!ptr) return 0;
    guest_write_u32(s->uc, ptr + 4, 5);
    guest_write_u32(s->uc, ptr + 8, 1);
    guest_write_u32(s->uc, ptr + 12, 2600);
    guest_write_u32(s->uc, ptr + 16, 2);
    return 1;
}

static uint32_t find_virtual_dll_handle(const char *name) {
    const char *base = extract_basename_ptr(name);
    if (strcasecmp(base, "kernel32") == 0 || strcasecmp(base, "kernel32.dll") == 0) return 0x77E60000u;
    if (strcasecmp(base, "user32") == 0 || strcasecmp(base, "user32.dll") == 0) return 0x77D40000u;
    if (strcasecmp(base, "gdi32") == 0 || strcasecmp(base, "gdi32.dll") == 0) return 0x77F10000u;
    if (strcasecmp(base, "winmm") == 0 || strcasecmp(base, "winmm.dll") == 0) return 0x76B40000u;
    if (strcasecmp(base, "advapi32") == 0 || strcasecmp(base, "advapi32.dll") == 0) return 0x77DD0000u;
    if (strcasecmp(base, "ddraw") == 0 || strcasecmp(base, "ddraw.dll") == 0) return 0x73760000u;
    if (strcasecmp(base, "dsound") == 0 || strcasecmp(base, "dsound.dll") == 0) return 0x73F10000u;
    if (strcasecmp(base, "bass") == 0 || strcasecmp(base, "bass.dll") == 0) return 0x11000000u;
    if (strcasecmp(base, "zumares") == 0 || strcasecmp(base, "zumares.dll") == 0) return 0x12000000u;
    if (strcasecmp(base, "version") == 0 || strcasecmp(base, "version.dll") == 0) return 0x77C00000u;
    if (strcasecmp(base, "ole32") == 0 || strcasecmp(base, "ole32.dll") == 0) return 0x774E0000u;
    if (strcasecmp(base, "oleaut32") == 0 || strcasecmp(base, "oleaut32.dll") == 0) return 0x77120000u;
    if (strcasecmp(base, "shell32") == 0 || strcasecmp(base, "shell32.dll") == 0) return 0x7C9C0000u;
    if (strcasecmp(base, "wsock32") == 0 || strcasecmp(base, "wsock32.dll") == 0 ||
        strcasecmp(base, "ws2_32") == 0 || strcasecmp(base, "ws2_32.dll") == 0) return 0x71AB0000u;
    if (strcasecmp(base, "comctl32") == 0 || strcasecmp(base, "comctl32.dll") == 0) return 0x773D0000u;
    if (strcasecmp(base, "msvcrt") == 0 || strcasecmp(base, "msvcrt.dll") == 0) return 0x77C10000u;
    return 0;
}

static uint32_t sh_GetModuleHandleA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[0] == 0) {
        return s->main_image ? s->main_image->image_base : 0x00400000u;
    }
    char name[128];
    guest_read_cstr(s->uc, a[0], name, sizeof(name));
    uint32_t vh = find_virtual_dll_handle(name);
    if (vh) return vh;

    const char *base = extract_basename_ptr(name);
    for (uint32_t i = 0; i < g_loaded_dll_count; ++i) {
        if (strcasecmp(g_loaded_dlls[i].module_name, base) == 0) {
            return g_loaded_dlls[i].image_base;
        }
    }
    return 0;
}

static int guest_read_wstr_ascii(uc_engine *uc, uint32_t va, char *buf, size_t cap) {
    if (!buf || cap == 0) return -1;
    buf[0] = '\0';
    if (!va) return -1;
    size_t i = 0;
    for (; i + 1 < cap; ++i) {
        uint16_t wc = 0;
        if (uc_mem_read(uc, va + (uint32_t)i * 2u, &wc, 2) != UC_ERR_OK) break;
        if (wc == 0) {
            buf[i] = '\0';
            return 0;
        }
        buf[i] = (wc < 128u) ? (char)wc : '?';
    }
    buf[i] = '\0';
    return 0;
}

static uint32_t sh_GetModuleHandleW(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[0] == 0) {
        return s->main_image ? s->main_image->image_base : 0x00400000u;
    }
    char name[128];
    guest_read_wstr_ascii(s->uc, a[0], name, sizeof(name));
    uint32_t vh = find_virtual_dll_handle(name);
    if (vh) return vh;

    const char *base = extract_basename_ptr(name);
    for (uint32_t i = 0; i < g_loaded_dll_count; ++i) {
        if (strcasecmp(g_loaded_dlls[i].module_name, base) == 0) {
            return g_loaded_dlls[i].image_base;
        }
    }
    return 0;
}

/* LoadLibraryA is registered with arg_count=0 so real guest DLLs can invoke DllMain via trampoline */
static uint32_t sh_LoadLibraryA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    uint32_t orig_esp = 0;
    uc_reg_read(s->uc, UC_X86_REG_ESP, &orig_esp);

    char name[256];
    guest_read_cstr(s->uc, a[0], name, sizeof(name));

    uint32_t vh = find_virtual_dll_handle(name);
    if (vh) {
        ZC_LOGI(TAG, "LoadLibraryA(\"%s\") -> virtual HMODULE 0x%08x", name, vh);
        stdcall_normal_ret(s, orig_esp, r, 1);
        return vh;
    }

    const char *base = extract_basename_ptr(name);
    for (uint32_t i = 0; i < g_loaded_dll_count; ++i) {
        if (strcasecmp(g_loaded_dlls[i].module_name, base) == 0) {
            stdcall_normal_ret(s, orig_esp, r, 1);
            return g_loaded_dlls[i].image_base;
        }
    }

    char abs_path[1024];
    int found = zc_vfs_resolve_file(s->game_root, name, abs_path, sizeof(abs_path));
    if (!found) {
        char mod_rel[300];
        snprintf(mod_rel, sizeof(mod_rel), "modules/%s", base);
        found = zc_vfs_resolve_file(s->game_root, mod_rel, abs_path, sizeof(abs_path));
    }

    if (found && g_loaded_dll_count < ZC_MAX_LOADED_DLLS) {
        ZcPeImage *img = &g_loaded_dlls[g_loaded_dll_count];
        uint32_t load_base = (g_next_dll_base + 0xFFFFu) & ~0xFFFFu;
        if (zc_pe_load_file(s->uc, abs_path, load_base, zc_win32_resolve_import, s, img) == 0) {
            g_loaded_dll_count++;
            g_next_dll_base = (load_base + img->image_size + 0xFFFFu) & ~0xFFFFu;
            uint32_t hmod = img->image_base;
            ZC_LOGI(TAG, "LoadLibraryA(\"%s\") -> loaded REAL PE \"%s\" @ 0x%08x (entry=0x%08x)",
                    name, abs_path, hmod, img->entry_va);

            if (img->entry_va != 0) {
                uint32_t tramp = zc_win32_guest_alloc(s, 32);
                if (tramp != 0) {
                    /* Trampoline:
                     * push 0; push 1; push hmod; mov eax, entry_va; call eax; mov eax, hmod; ret 4 */
                    uint8_t code[24];
                    size_t n = 0;
                    code[n++] = 0x6A; code[n++] = 0x00;
                    code[n++] = 0x6A; code[n++] = 0x01;
                    code[n++] = 0x68; memcpy(code + n, &hmod, 4); n += 4;
                    code[n++] = 0xB8; memcpy(code + n, &img->entry_va, 4); n += 4;
                    code[n++] = 0xFF; code[n++] = 0xD0;
                    code[n++] = 0xB8; memcpy(code + n, &hmod, 4); n += 4;
                    code[n++] = 0xC2; code[n++] = 0x04; code[n++] = 0x00;
                    uc_mem_write(s->uc, tramp, code, n);

                    uint32_t new_esp = orig_esp - 4u;
                    guest_write_u32(s->uc, new_esp, tramp);
                    guest_write_u32(s->uc, new_esp + 4u, r);
                    uc_reg_write(s->uc, UC_X86_REG_ESP, &new_esp);
                    return hmod;
                }
            }
            stdcall_normal_ret(s, orig_esp, r, 1);
            return hmod;
        }
    }

    ZC_LOGW(TAG, "LoadLibraryA(\"%s\") -> NOT FOUND (err=126)", name);
    s->last_error = 126u;
    stdcall_normal_ret(s, orig_esp, r, 1);
    return 0;
}

static uint32_t sh_FreeLibrary(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 1;
}

static const char *module_handle_to_dll(uint32_t h) {
    switch (h) {
        case 0x77E60000u: return "KERNEL32.DLL";
        case 0x77D40000u: return "USER32.DLL";
        case 0x77F10000u: return "GDI32.DLL";
        case 0x76B40000u: return "WINMM.DLL";
        case 0x77DD0000u: return "ADVAPI32.DLL";
        case 0x73760000u: return "DDRAW.DLL";
        case 0x73F10000u: return "DSOUND.DLL";
        case 0x11000000u: return "BASS.DLL";
        case 0x12000000u: return "ZUMARES.DLL";
        case 0x77C00000u: return "VERSION.DLL";
        case 0x774E0000u: return "OLE32.DLL";
        case 0x77120000u: return "OLEAUT32.DLL";
        case 0x7C9C0000u: return "SHELL32.DLL";
        case 0x71AB0000u: return "WSOCK32.DLL";
        case 0x773D0000u: return "COMCTL32.DLL";
        case 0x77C10000u: return "MSVCRT.DLL";
        default: {
            ZcHandleEntry *e = lookup_handle(h);
            return (e && e->kind == ZC_HK_MODULE) ? e->name : "DYNAMIC.DLL";
        }
    }
}

static uint32_t sh_GetProcAddress(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    for (uint32_t i = 0; i < g_loaded_dll_count; ++i) {
        if (g_loaded_dlls[i].image_base == a[0]) {
            const char *query = NULL;
            char proc[128];
            if (a[1] <= 0xFFFFu) {
                query = (const char *)(uintptr_t)a[1];
                snprintf(proc, sizeof(proc), "#%u", a[1]);
            } else {
                guest_read_cstr(s->uc, a[1], proc, sizeof(proc));
                query = proc;
            }
            uint32_t exp_va = zc_pe_find_export(&g_loaded_dlls[i], query);
            ZC_LOGI(TAG, "GetProcAddress(%s, \"%s\") -> real export 0x%08x",
                    g_loaded_dlls[i].module_name, proc, exp_va);
            return exp_va;
        }
    }

    const char *dll = module_handle_to_dll(a[0]);
    char proc[128];
    if (a[1] <= 0xFFFFu) {
        snprintf(proc, sizeof(proc), "#%u", a[1]);
    } else {
        guest_read_cstr(s->uc, a[1], proc, sizeof(proc));
    }
    uint32_t va = find_or_create_stub(s, dll, proc, 0);
    ZC_LOGI(TAG, "GetProcAddress(%s, \"%s\") -> stub 0x%08x", dll, proc, va);
    return va;
}

static uint32_t sh_GetModuleFileNameA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    const char *path = "C:\\Games\\Zuma\\Zuma.exe";
    uint32_t buf = a[1];
    uint32_t nsize = a[2];
    if (!buf || nsize == 0) return 0;
    size_t len = strlen(path);
    size_t copy = (len + 1u <= nsize) ? (len + 1u) : nsize;
    uc_mem_write(s->uc, buf, path, copy);
    if (copy == nsize && nsize > 0) {
        uint8_t zero = 0;
        uc_mem_write(s->uc, buf + nsize - 1u, &zero, 1);
    }
    return (uint32_t)(copy > 0 ? copy - 1u : 0);
}

static uint32_t sh_GetCommandLineA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    return s->cmdline_va;
}

static uint32_t sh_GetStartupInfoA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t ptr = a[0];
    if (!ptr) return 0;
    uint8_t zeroes[68];
    memset(zeroes, 0, sizeof(zeroes));
    zeroes[0] = 68;
    uc_mem_write(s->uc, ptr, zeroes, sizeof(zeroes));
    return 0;
}

static uint32_t sh_GetEnvironmentStrings(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    return s->env_ansi_va;
}

static uint32_t sh_GetEnvironmentStringsW(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    return s->env_wide_va;
}

static uint32_t sh_FreeEnvironmentStrings(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 1;
}

static uint32_t sh_HeapCreate(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 0x10000001u;
}

static uint32_t sh_HeapDestroy(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 1;
}

static uint32_t sh_GetProcessHeap(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 0x10000001u;
}

static uint32_t sh_HeapAlloc(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t flags = a[1];
    uint32_t sz = a[2];
    uint32_t raw = zc_win32_guest_alloc(s, sz + 16u);
    if (!raw) return 0;
    guest_write_u32(s->uc, raw, sz);
    guest_write_u32(s->uc, raw + 4, 0xABCD1234u);
    uint32_t user_ptr = raw + 16u;
    if ((flags & 0x08u) && sz > 0) {
        uint8_t *z = (uint8_t *)calloc(1, sz);
        if (z) {
            uc_mem_write(s->uc, user_ptr, z, sz);
            free(z);
        }
    }
    return user_ptr;
}

static uint32_t sh_HeapReAlloc(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t flags = a[1];
    uint32_t old_ptr = a[2];
    uint32_t new_sz = a[3];
    uint32_t old_sz = 0;
    if (old_ptr >= ZC_GUEST_HEAP_BASE + 16u) {
        uint32_t magic = 0;
        if (guest_read_u32(s->uc, old_ptr - 12u, &magic) == 0 && magic == 0xABCD1234u) {
            guest_read_u32(s->uc, old_ptr - 16u, &old_sz);
        }
    }
    uint32_t alloc_args[3] = {a[0], flags, new_sz};
    uint32_t new_ptr = sh_HeapAlloc(s, alloc_args, r);
    if (new_ptr && old_ptr && old_sz > 0) {
        uint32_t cp = old_sz < new_sz ? old_sz : new_sz;
        uint8_t *tmp = (uint8_t *)malloc(cp);
        if (tmp) {
            if (uc_mem_read(s->uc, old_ptr, tmp, cp) == UC_ERR_OK) {
                uc_mem_write(s->uc, new_ptr, tmp, cp);
            }
            free(tmp);
        }
    }
    return new_ptr;
}

static uint32_t sh_HeapFree(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 1;
}

static uint32_t sh_HeapSize(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t ptr = a[2];
    uint32_t sz = 0;
    if (ptr >= ZC_GUEST_HEAP_BASE + 16u) {
        guest_read_u32(s->uc, ptr - 16u, &sz);
    }
    return sz;
}

static uint32_t sh_VirtualAlloc(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t lp_addr = a[0];
    uint32_t sz = a[1];
    if (lp_addr != 0) return lp_addr;
    return zc_win32_guest_alloc(s, sz ? sz : 4096u);
}

static uint32_t sh_GlobalAlloc(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t alloc_args[3] = {0, (a[0] & 0x40u) ? 0x08u : 0u, a[1]};
    return sh_HeapAlloc(s, alloc_args, r);
}

static uint32_t sh_GlobalLock(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    return a[0];
}

static uint32_t sh_GetStdHandle(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    switch (a[0]) {
        case 0xFFFFFFF6u: return 0x101u;
        case 0xFFFFFFF5u: return 0x102u;
        case 0xFFFFFFF4u: return 0x103u;
        default: return 0xFFFFFFFFu;
    }
}

static uint32_t sh_GetFileType(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    if (a[0] == 0x101u || a[0] == 0x102u || a[0] == 0x103u) return 2u;
    return 1u;
}

static uint32_t sh_TlsAlloc(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    if (s->next_tls_slot >= 64) return 0xFFFFFFFFu;
    return s->next_tls_slot++;
}

static uint32_t sh_TlsGetValue(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[0] >= 64) return 0;
    s->last_error = 0;
    return s->threads[s->current_thread_idx].tls_values[a[0]];
}

static uint32_t sh_TlsSetValue(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[0] >= 64) return 0;
    s->threads[s->current_thread_idx].tls_values[a[0]] = a[1];
    s->tls_values[a[0]] = a[1];
    return 1;
}

static uint32_t sh_GetLastError(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    return s->last_error;
}

static uint32_t sh_SetLastError(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    s->last_error = a[0];
    return 0;
}

static uint32_t sh_InterlockedIncrement(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t v = 0;
    if (a[0] && guest_read_u32(s->uc, a[0], &v) == 0) {
        v += 1u;
        guest_write_u32(s->uc, a[0], v);
    }
    return v;
}

static uint32_t sh_InterlockedDecrement(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t v = 0;
    if (a[0] && guest_read_u32(s->uc, a[0], &v) == 0) {
        v -= 1u;
        guest_write_u32(s->uc, a[0], v);
    }
    return v;
}

static uint32_t sh_InterlockedExchange(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t oldv = 0;
    if (a[0] && guest_read_u32(s->uc, a[0], &oldv) == 0) {
        guest_write_u32(s->uc, a[0], a[1]);
    }
    return oldv;
}

static uint32_t sh_GetACP(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 1252u;
}

static uint32_t sh_GetOEMCP(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 437u;
}

static uint32_t sh_GetCPInfo(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t ptr = a[1];
    if (!ptr) return 0;
    uint8_t cpinfo[20];
    memset(cpinfo, 0, sizeof(cpinfo));
    cpinfo[0] = 1;
    cpinfo[4] = '?';
    uc_mem_write(s->uc, ptr, cpinfo, sizeof(cpinfo));
    return 1;
}

static uint32_t sh_GetStringTypeW(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t src = a[1];
    int32_t cch = (int32_t)a[2];
    uint32_t dst = a[3];
    if (!src || !dst) return 0;
    if (cch < 0) cch = 256;
    for (int32_t i = 0; i < cch; ++i) {
        uint16_t wc = 0, ctype = 0;
        uc_mem_read(s->uc, src + (uint32_t)i * 2u, &wc, 2);
        if (wc == 0 && (int32_t)a[2] < 0) break;
        if (wc >= '0' && wc <= '9') ctype |= 0x0004u;
        if (wc >= 'A' && wc <= 'Z') ctype |= 0x0101u;
        if (wc >= 'a' && wc <= 'z') ctype |= 0x0102u;
        if (wc == ' ' || wc == '\t' || wc == '\n' || wc == '\r') ctype |= 0x0008u;
        uc_mem_write(s->uc, dst + (uint32_t)i * 2u, &ctype, 2);
    }
    return 1;
}

static uint32_t sh_GetStringTypeA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t src = a[2];
    int32_t cch = (int32_t)a[3];
    uint32_t dst = a[4];
    if (!src || !dst) return 0;
    if (cch < 0) cch = 256;
    for (int32_t i = 0; i < cch; ++i) {
        uint8_t c = 0;
        uint16_t ctype = 0;
        uc_mem_read(s->uc, src + (uint32_t)i, &c, 1);
        if (c == 0 && (int32_t)a[3] < 0) break;
        if (c >= '0' && c <= '9') ctype |= 0x0004u;
        if (c >= 'A' && c <= 'Z') ctype |= 0x0101u;
        if (c >= 'a' && c <= 'z') ctype |= 0x0102u;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ctype |= 0x0008u;
        uc_mem_write(s->uc, dst + (uint32_t)i * 2u, &ctype, 2);
    }
    return 1;
}

static uint32_t sh_MultiByteToWideChar(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t src = a[2];
    int32_t cb = (int32_t)a[3];
    uint32_t dst = a[4];
    int32_t cch_dst = (int32_t)a[5];
    if (!src) return 0;

    int32_t len = 0;
    if (cb < 0) {
        while (len < 4096) {
            uint8_t c = 0;
            uc_mem_read(s->uc, src + (uint32_t)len, &c, 1);
            len++;
            if (c == 0) break;
        }
    } else {
        len = cb;
    }

    if (dst == 0 || cch_dst == 0) return (uint32_t)len;
    int32_t n = len < cch_dst ? len : cch_dst;
    for (int32_t i = 0; i < n; ++i) {
        uint8_t c = 0;
        uc_mem_read(s->uc, src + (uint32_t)i, &c, 1);
        uint16_t wc = c;
        uc_mem_write(s->uc, dst + (uint32_t)i * 2u, &wc, 2);
    }
    return (uint32_t)n;
}

static uint32_t sh_WideCharToMultiByte(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t src = a[2];
    int32_t cch = (int32_t)a[3];
    uint32_t dst = a[4];
    int32_t cb_dst = (int32_t)a[5];
    if (!src) return 0;

    int32_t len = 0;
    if (cch < 0) {
        for (; len < 4096; ++len) {
            uint16_t wc = 0;
            uc_mem_read(s->uc, src + (uint32_t)len * 2u, &wc, 2);
            if (wc == 0) break;
        }
        len++;
    } else {
        len = cch;
    }

    if (dst == 0 || cb_dst == 0) return (uint32_t)len;
    int32_t n = len < cb_dst ? len : cb_dst;
    for (int32_t i = 0; i < n; ++i) {
        uint16_t wc = 0;
        uc_mem_read(s->uc, src + (uint32_t)i * 2u, &wc, 2);
        uint8_t c = (wc < 128u) ? (uint8_t)wc : '?';
        uc_mem_write(s->uc, dst + (uint32_t)i, &c, 1);
    }
    return (uint32_t)n;
}

static uint32_t sh_LCMapStringW(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t flags = a[1];
    uint32_t src = a[2];
    int32_t cch = (int32_t)a[3];
    uint32_t dst = a[4];
    int32_t cch_dst = (int32_t)a[5];
    if (!src) return 0;
    int32_t len = (cch < 0) ? 256 : cch;
    int32_t actual = 0;
    for (int32_t i = 0; i < len; ++i) {
        uint16_t wc = 0;
        uc_mem_read(s->uc, src + (uint32_t)i * 2u, &wc, 2);
        if (dst && actual < cch_dst) {
            uint16_t outc = wc;
            if ((flags & 0x100u) && wc >= 'A' && wc <= 'Z') outc = wc + 32u;
            if ((flags & 0x200u) && wc >= 'a' && wc <= 'z') outc = wc - 32u;
            uc_mem_write(s->uc, dst + (uint32_t)actual * 2u, &outc, 2);
        }
        actual++;
        if (cch < 0 && wc == 0) break;
    }
    return (uint32_t)actual;
}

static uint32_t sh_LCMapStringA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t flags = a[1];
    uint32_t src = a[2];
    int32_t cb = (int32_t)a[3];
    uint32_t dst = a[4];
    int32_t cb_dst = (int32_t)a[5];
    if (!src) return 0;
    int32_t len = (cb < 0) ? 512 : cb;
    int32_t actual = 0;
    for (int32_t i = 0; i < len; ++i) {
        uint8_t c = 0;
        uc_mem_read(s->uc, src + (uint32_t)i, &c, 1);
        if (dst && actual < cb_dst) {
            uint8_t outc = c;
            if ((flags & 0x100u) && c >= 'A' && c <= 'Z') outc = c + 32u;
            if ((flags & 0x200u) && c >= 'a' && c <= 'z') outc = c - 32u;
            uc_mem_write(s->uc, dst + (uint32_t)actual, &outc, 1);
        }
        actual++;
        if (cb < 0 && c == 0) break;
    }
    return (uint32_t)actual;
}

static uint32_t sh_GetLocaleInfoA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    const char *val = "1033";
    uint32_t buf = a[2];
    uint32_t cap = a[3];
    size_t len = strlen(val) + 1u;
    if (!buf || cap == 0) return (uint32_t)len;
    size_t cp = len < cap ? len : cap;
    uc_mem_write(s->uc, buf, val, cp);
    return (uint32_t)cp;
}

static uint32_t sh_GetLocaleInfoW(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    static const uint16_t wval[5] = {'1', '0', '3', '3', 0};
    if (!a[2] || a[3] == 0) return 5u;
    uint32_t cp = a[3] < 5u ? a[3] : 5u;
    uc_mem_write(s->uc, a[2], wval, cp * 2u);
    return cp;
}

static uint32_t sh_GetCurrentProcessId(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 1000u;
}

static uint32_t sh_GetCurrentThreadId(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    return s->threads[s->current_thread_idx].tid ? s->threads[s->current_thread_idx].tid : 1001u;
}

static uint32_t sh_GetCurrentProcess(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 0xFFFFFFFFu;
}

static uint32_t sh_GetCurrentThread(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 0xFFFFFFFEu;
}

static uint32_t sh_ExitProcess(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    s->stats.exit_requested = 1;
    s->stats.exit_code = a[0];
    snprintf(s->stats.last_halt_reason, sizeof(s->stats.last_halt_reason),
             "ExitProcess(%u)", a[0]);
    uc_emu_stop(s->uc);
    return 0;
}

static uint32_t sh_GetTickCount(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return (uint32_t)(zc_time_now_sec() * 1000.0);
}

static uint32_t sh_QueryPerformanceFrequency(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint64_t freq = 1000000ULL;
    if (a[0]) uc_mem_write(s->uc, a[0], &freq, 8);
    return 1;
}

static uint32_t sh_QueryPerformanceCounter(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint64_t cnt = (uint64_t)(zc_time_now_sec() * 1000000.0);
    if (a[0]) uc_mem_write(s->uc, a[0], &cnt, 8);
    return 1;
}

static uint64_t now_ms_u64(void) {
    return (uint64_t)(zc_time_now_sec() * 1000.0);
}

static uint32_t sh_Sleep(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcGuestThread *t = &s->threads[s->current_thread_idx];
    if (s->current_thread_idx > 0) {
        if (a[0] > 0) {
            if (!t->sleep_done) {
                t->sleeping = 1;
                t->sleep_until_ms = now_ms_u64() + (uint64_t)a[0];
                uc_emu_stop(s->uc);
                return 0;
            }
            t->sleep_done = 0;
        }
        return 0;
    }

    if (a[0] > 0) {
        s->sleep_requested_ms = a[0];
        if (!t->sleep_done) {
            uint64_t now = now_ms_u64();
            int has_runnable_worker = 0;
            for (uint32_t i = 1; i < ZC_MAX_GUEST_THREADS; ++i) {
                ZcGuestThread *wt = &s->threads[i];
                if (!wt->in_use || !wt->alive || wt->finished) continue;
                if (wt->blocked && (wt->wait_deadline_ms == 0 || now < wt->wait_deadline_ms)) continue;
                if (wt->sleeping && now < wt->sleep_until_ms) continue;
                has_runnable_worker = 1;
                break;
            }
            if (has_runnable_worker) {
                t->sleeping = 1;
                t->sleep_until_ms = 0;
                uc_emu_stop(s->uc);
                return 0;
            }
        } else {
            t->sleep_done = 0;
        }
    }
    return 0;
}

int zc_win32_switch_thread(ZcWin32Shim *s, uint32_t next_idx) {
    if (!s || next_idx >= ZC_MAX_GUEST_THREADS) return -1;
    if (!s->threads[next_idx].in_use) return -1;
    if (s->current_thread_idx == next_idx) return 0;

    ZcGuestThread *cur = &s->threads[s->current_thread_idx];
    uc_reg_read(s->uc, UC_X86_REG_EAX, &cur->eax);
    uc_reg_read(s->uc, UC_X86_REG_EBX, &cur->ebx);
    uc_reg_read(s->uc, UC_X86_REG_ECX, &cur->ecx);
    uc_reg_read(s->uc, UC_X86_REG_EDX, &cur->edx);
    uc_reg_read(s->uc, UC_X86_REG_ESI, &cur->esi);
    uc_reg_read(s->uc, UC_X86_REG_EDI, &cur->edi);
    uc_reg_read(s->uc, UC_X86_REG_EBP, &cur->ebp);
    uc_reg_read(s->uc, UC_X86_REG_ESP, &cur->esp);
    uc_reg_read(s->uc, UC_X86_REG_EIP, &cur->eip);
    uc_reg_read(s->uc, UC_X86_REG_EFLAGS, &cur->eflags);
    guest_read_u32(s->uc, ZC_GUEST_TEB_BASE + 0x00u, &cur->seh_head);

    ZcGuestThread *nxt = &s->threads[next_idx];
    uc_reg_write(s->uc, UC_X86_REG_EAX, &nxt->eax);
    uc_reg_write(s->uc, UC_X86_REG_EBX, &nxt->ebx);
    uc_reg_write(s->uc, UC_X86_REG_ECX, &nxt->ecx);
    uc_reg_write(s->uc, UC_X86_REG_EDX, &nxt->edx);
    uc_reg_write(s->uc, UC_X86_REG_ESI, &nxt->esi);
    uc_reg_write(s->uc, UC_X86_REG_EDI, &nxt->edi);
    uc_reg_write(s->uc, UC_X86_REG_EBP, &nxt->ebp);
    uc_reg_write(s->uc, UC_X86_REG_ESP, &nxt->esp);
    uc_reg_write(s->uc, UC_X86_REG_EIP, &nxt->eip);
    uc_reg_write(s->uc, UC_X86_REG_EFLAGS, &nxt->eflags);

    uint32_t stack_top = nxt->stack_base + nxt->stack_size;
    uint32_t stack_bot = nxt->stack_base;
    uc_mem_write(s->uc, ZC_GUEST_TEB_BASE + 0x00u, &nxt->seh_head, 4);
    uc_mem_write(s->uc, ZC_GUEST_TEB_BASE + 0x04u, &stack_top, 4);
    uc_mem_write(s->uc, ZC_GUEST_TEB_BASE + 0x08u, &stack_bot, 4);
    uc_mem_write(s->uc, ZC_GUEST_TEB_BASE + 0x24u, &nxt->tid, 4);

    s->current_thread_idx = next_idx;
    return 0;
}

void zc_win32_on_worker_exit(ZcWin32Shim *s, uint32_t exit_code) {
    if (!s || s->current_thread_idx == 0 || s->current_thread_idx >= ZC_MAX_GUEST_THREADS) return;
    ZcGuestThread *t = &s->threads[s->current_thread_idx];
    if (t->alive && !t->finished) {
        t->alive = 0;
        t->finished = 1;
        t->exit_code = exit_code;
        if (s->active_worker_count > 0) {
            s->active_worker_count--;
        }
        ZC_LOGI(TAG, "Worker thread idx=%u (tid=%u) exited with code %u",
                s->current_thread_idx, t->tid, exit_code);
    }
}

static uint32_t spawn_guest_thread(ZcWin32Shim *s, uint32_t start_va, uint32_t param,
                                   uint32_t creation_flags, uint32_t lp_tid) {
    if (!start_va) return 0;
    uint32_t slot = 0;
    for (uint32_t i = 1; i < ZC_MAX_GUEST_THREADS; ++i) {
        if (!s->threads[i].in_use || s->threads[i].finished) {
            slot = i;
            break;
        }
    }
    if (slot == 0) {
        ZC_LOGW(TAG, "Max guest threads (%d) reached; cannot spawn 0x%08x", ZC_MAX_GUEST_THREADS, start_va);
        return 0;
    }

    uint32_t stack_size = 0x40000u; /* 256 KB per worker thread */
    uint32_t stack_base = s->threads[slot].stack_base;
    if (!stack_base) {
        stack_base = zc_win32_guest_alloc(s, stack_size);
        if (!stack_base) return 0;
    }

    uint32_t esp = stack_base + stack_size - 0x100u;
    guest_write_u32(s->uc, esp + 0u, ZC_GUEST_THREAD_EXIT_SENTINEL);
    guest_write_u32(s->uc, esp + 4u, param);

    ZcGuestThread *t = &s->threads[slot];
    memset(t, 0, sizeof(*t));
    t->in_use = 1;
    t->alive = ((creation_flags & 0x04u) == 0) ? 1 : 0; /* CREATE_SUSPENDED */
    t->finished = 0;
    t->tid = 1001u + slot;
    t->stack_base = stack_base;
    t->stack_size = stack_size;
    t->esp = esp;
    t->ebp = esp;
    t->eip = start_va;
    t->eflags = 0x202u;
    t->seh_head = 0xFFFFFFFFu;
    t->handle = alloc_handle(ZC_HK_THREAD, NULL, "thread", slot, t->tid);

    if (t->alive) {
        s->active_worker_count++;
    }
    if (lp_tid) {
        guest_write_u32(s->uc, lp_tid, t->tid);
    }

    ZC_LOGI(TAG, "Spawned guest thread slot=%u tid=%u entry=0x%08x param=0x%08x flags=0x%x -> handle 0x%x",
            slot, t->tid, start_va, param, creation_flags, t->handle);
    return t->handle;
}

static uint32_t sh_CreateThread(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    return spawn_guest_thread(s, a[2], a[3], a[4], a[5]);
}

static uint32_t sh_msvcrt_beginthreadex(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    return spawn_guest_thread(s, a[2], a[3], a[4], a[5]);
}

static uint32_t sh_ExitThread(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    if (s->current_thread_idx > 0) {
        zc_win32_on_worker_exit(s, a[0]);
        uc_emu_stop(s->uc);
        return 0;
    }
    return sh_ExitProcess(s, a, r);
}

static uint32_t sh_ResumeThread(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (e && e->kind == ZC_HK_THREAD && e->val < ZC_MAX_GUEST_THREADS) {
        ZcGuestThread *t = &s->threads[e->val];
        if (!t->alive && !t->finished) {
            t->alive = 1;
            s->active_worker_count++;
            return 1u;
        }
    }
    return 0u;
}

static uint32_t sh_CreateEventA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char name[128] = {0};
    if (a[3]) {
        guest_read_cstr(s->uc, a[3], name, sizeof(name));
    }
    /* val = signaled state, extra = manual_reset */
    return alloc_handle(ZC_HK_EVENT, NULL, name, a[2] ? 1u : 0u, a[1] ? 1u : 0u);
}

static uint32_t sh_SetEvent(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e || e->kind != ZC_HK_EVENT) return 0u;
    e->val = 1u;
    for (uint32_t i = 0; i < ZC_MAX_GUEST_THREADS; ++i) {
        ZcGuestThread *t = &s->threads[i];
        if (t->in_use && t->alive && !t->finished && t->blocked && t->wait_event_handle == a[0]) {
            t->blocked = 0;
            t->wait_timed_out = 0;
        }
    }
    return 1u;
}

static uint32_t sh_ResetEvent(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e || e->kind != ZC_HK_EVENT) return 0u;
    e->val = 0u;
    return 1u;
}

static uint32_t sh_WaitForSingleObject(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e) return 0u;

    if (e->kind == ZC_HK_EVENT) {
        if (e->val != 0u) {
            if (e->extra == 0u) e->val = 0u; /* auto-reset event */
            return 0u; /* WAIT_OBJECT_0 */
        }
        if (a[1] == 0u) {
            return 0x00000102u; /* WAIT_TIMEOUT */
        }
        ZcGuestThread *t = &s->threads[s->current_thread_idx];
        if (t->wait_timed_out) {
            t->wait_timed_out = 0;
            return 0x00000102u; /* WAIT_TIMEOUT */
        }
        if (s->current_thread_idx > 0) {
            t->blocked = 1;
            t->wait_event_handle = a[0];
            t->wait_deadline_ms = (a[1] == 0xFFFFFFFFu) ? 0ULL : (now_ms_u64() + (uint64_t)a[1]);
            uc_emu_stop(s->uc);
            return 0u;
        }
        return 0x00000102u;
    }

    if (e->kind == ZC_HK_THREAD && e->val < ZC_MAX_GUEST_THREADS) {
        ZcGuestThread *t = &s->threads[e->val];
        if (!t->finished && a[1] == 0) {
            return 0x00000102u; /* WAIT_TIMEOUT */
        }
    }
    return 0u;
}

static uint32_t sh_GetPrivateProfileIntA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    return a[2]; /* nDefault */
}

static uint32_t sh_GetPrivateProfileStringA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char def_s[256] = {0};
    if (a[2]) guest_read_cstr(s->uc, a[2], def_s, sizeof(def_s));
    uint32_t dst = a[3], nsize = a[4];
    if (!dst || nsize == 0) return 0u;
    size_t len = strlen(def_s);
    if (len >= nsize) len = nsize - 1u;
    uc_mem_write(s->uc, dst, def_s, len);
    uint8_t z = 0;
    uc_mem_write(s->uc, dst + (uint32_t)len, &z, 1);
    return (uint32_t)len;
}

static uint32_t sh_getenv(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char key[128];
    guest_read_cstr(s->uc, a[0], key, sizeof(key));
    if (strcasecmp(key, "ZUMA_NO_CHECKER") == 0) {
        return guest_write_static_cstr(s, "1");
    }
    return 0u;
}

static uint32_t sh_GetEnvironmentVariableA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char key[128];
    guest_read_cstr(s->uc, a[0], key, sizeof(key));
    if (strcasecmp(key, "ZUMA_NO_CHECKER") == 0) {
        if (a[1] && a[2] >= 2u) {
            uc_mem_write(s->uc, a[1], "1", 2);
        }
        return 1u;
    }
    s->last_error = 203u; /* ERROR_ENVVAR_NOT_FOUND */
    return 0u;
}

static uint32_t sh_GetSystemTimeAsFileTime(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint64_t ft = 133500000000000000ULL + (uint64_t)(zc_time_now_sec() * 10000000.0);
    if (a[0]) uc_mem_write(s->uc, a[0], &ft, 8);
    return 0;
}

static uint32_t sh_GetLocalTime(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint16_t st[8] = {2026, 11, 3, 25, 12, 0, 0, 0};
    if (a[0]) uc_mem_write(s->uc, a[0], st, sizeof(st));
    return 0;
}

static uint32_t sh_OutputDebugStringA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char msg[256];
    guest_read_cstr(s->uc, a[0], msg, sizeof(msg));
    size_t n = strlen(msg);
    while (n > 0 && (msg[n - 1] == '\n' || msg[n - 1] == '\r')) msg[--n] = '\0';
    ZC_LOGI(TAG, "OutputDebugStringA: %s", msg);
    return 0;
}

static const char *strip_win_drive_prefix(const char *win_path) {
    const char *rel = win_path;
    if (strlen(win_path) >= 2 && win_path[1] == ':') rel = win_path + 2;
    while (*rel == '\\' || *rel == '/') rel++;
    /* Strip simulated "Games\\Zuma\\" prefix if callers built full path */
    if (strncasecmp(rel, "Games\\Zuma\\", 11) == 0 ||
        strncasecmp(rel, "Games/Zuma/", 11) == 0) {
        rel += 11;
    }
    return rel;
}

static uint32_t sh_CreateFileA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char win_path[512];
    guest_read_cstr(s->uc, a[0], win_path, sizeof(win_path));
    uint32_t access = a[1];
    uint32_t disp = a[4];

    const char *rel = strip_win_drive_prefix(win_path);
    char abs_path[1024];
    int exists = zc_vfs_resolve_file(s->game_root, rel, abs_path, sizeof(abs_path));
    FILE *fp = NULL;
    if (exists && (disp == 3u || disp == 4u)) {
        fp = fopen(abs_path, (access & 0x40000000u) ? "r+b" : "rb");
    } else if (!exists && (disp == 1u || disp == 2u || disp == 4u)) {
        /* Guard against writing into C:\Windows\... */
        if (strncasecmp(rel, "Windows\\", 8) != 0 && strncasecmp(rel, "Windows/", 8) != 0) {
            snprintf(abs_path, sizeof(abs_path), "%s/%s", s->game_root, rel);
            for (char *p = abs_path; *p; ++p) {
                if (*p == '\\') *p = '/';
            }
            fp = fopen(abs_path, "w+b");
        }
    }

    ZC_LOGI(TAG, "CreateFileA(\"%s\", disp=%u) -> %s",
            win_path, disp, fp ? "OK" : "INVALID_HANDLE_VALUE");
    if (!fp) {
        s->last_error = 2u;
        return 0xFFFFFFFFu;
    }
    return alloc_handle(ZC_HK_FILE, fp, abs_path, 0, 0);
}

static uint32_t sh_GetFileAttributesA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char win_path[512];
    guest_read_cstr(s->uc, a[0], win_path, sizeof(win_path));
    const char *rel = strip_win_drive_prefix(win_path);
    char abs_path[1024];
    if (zc_vfs_resolve_file(s->game_root, rel, abs_path, sizeof(abs_path))) {
        return 0x80u;
    }
    snprintf(abs_path, sizeof(abs_path), "%s/%s", s->game_root, rel);
    for (char *p = abs_path; *p; ++p) {
        if (*p == '\\') *p = '/';
    }
    struct stat st;
    if (stat(abs_path, &st) == 0 && S_ISDIR(st.st_mode)) return 0x10u;
    s->last_error = 2u;
    return 0xFFFFFFFFu;
}

static uint32_t sh_GetFileSize(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e || e->kind != ZC_HK_FILE || !e->fp) return 0xFFFFFFFFu;
    long cur = ftell(e->fp);
    fseek(e->fp, 0, SEEK_END);
    long sz = ftell(e->fp);
    fseek(e->fp, cur, SEEK_SET);
    if (a[1]) guest_write_u32(s->uc, a[1], 0);
    return (uint32_t)sz;
}

static uint32_t sh_SetFilePointer(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e || e->kind != ZC_HK_FILE || !e->fp) return 0xFFFFFFFFu;
    int whence = (a[3] == 1u) ? SEEK_CUR : (a[3] == 2u ? SEEK_END : SEEK_SET);
    fseek(e->fp, (int32_t)a[1], whence);
    return (uint32_t)ftell(e->fp);
}

static uint32_t sh_ReadFile(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e || e->kind != ZC_HK_FILE || !e->fp) return 0;
    uint32_t nbytes = a[2];
    uint8_t *tmp = (uint8_t *)malloc(nbytes ? nbytes : 1u);
    if (!tmp) return 0;
    size_t got = fread(tmp, 1, nbytes, e->fp);
    if (got > 0) uc_mem_write(s->uc, a[1], tmp, got);
    free(tmp);
    if (a[3]) guest_write_u32(s->uc, a[3], (uint32_t)got);
    return 1;
}

static uint32_t sh_WriteFile(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[0] == 0x102u || a[0] == 0x103u) {
        if (a[3]) guest_write_u32(s->uc, a[3], a[2]);
        return 1;
    }
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e || e->kind != ZC_HK_FILE || !e->fp) return 0;
    uint32_t nbytes = a[2];
    uint8_t *tmp = (uint8_t *)malloc(nbytes ? nbytes : 1u);
    if (!tmp) return 0;
    uc_mem_read(s->uc, a[1], tmp, nbytes);
    size_t put = fwrite(tmp, 1, nbytes, e->fp);
    free(tmp);
    if (a[3]) guest_write_u32(s->uc, a[3], (uint32_t)put);
    return 1;
}

static uint32_t sh_CloseHandle(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e) return 1;
    if (e->kind == ZC_HK_FILE && e->fp) fclose(e->fp);
    memset(e, 0, sizeof(*e));
    return 1;
}

static uint32_t sh_GetCurrentDirectoryA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    const char *dir = "C:\\Games\\Zuma";
    size_t len = strlen(dir);
    if (a[0] > len && a[1]) uc_mem_write(s->uc, a[1], dir, len + 1u);
    return (uint32_t)len;
}

static uint32_t g_seh_exrec_va = 0;
static uint32_t g_seh_ctx_va = 0;
static uint32_t g_seh_disp_va = 0;
static uint32_t g_seh_dispatch_code_va = 0;
static uint32_t g_seh_unwind_code_va = 0;

static void ensure_seh_buffers(ZcWin32Shim *s) {
    if (g_seh_dispatch_code_va) return;
    g_seh_exrec_va = zc_win32_guest_alloc(s, 128);
    g_seh_ctx_va = zc_win32_guest_alloc(s, 768);
    g_seh_disp_va = zc_win32_guest_alloc(s, 16);
    g_seh_dispatch_code_va = zc_win32_guest_alloc(s, 64);
    g_seh_unwind_code_va = zc_win32_guest_alloc(s, 96);

    /* Guest SEH dispatch loop entered via RET from RaiseException:
     * Stack on entry: [ESP]=orig_ret_eip (caller expects clean return if ExceptionContinueExecution)
     * 64 A1 00 00 00 00       mov eax, fs:[0]
     * 89 C6                   mov esi, eax
     * loop (off=8):
     * 83 FE FF                cmp esi, -1
     * 74 21                   je done (+33 -> off=44)
     * 56                      push esi
     * 68 <disp>               push disp
     * 68 <ctx>                push ctx
     * 56                      push esi
     * 68 <exrec>              push exrec
     * 8B 46 04                mov eax, [esi+4]
     * FF D0                   call eax
     * 83 C4 10                add esp, 16
     * 5E                      pop esi
     * 85 C0                   test eax, eax
     * 74 04                   je done (+4 -> off=44)
     * 8B 36                   mov esi, [esi]
     * EB DD                   jmp loop (-35 -> off=8)
     * done (off=44):
     * C3                      ret
     */
    uint8_t d[64];
    size_t n = 0;
    d[n++] = 0x64; d[n++] = 0xA1; memset(d + n, 0, 4); n += 4;
    d[n++] = 0x89; d[n++] = 0xC6;
    size_t loop_off = n; /* 8 */
    d[n++] = 0x83; d[n++] = 0xFE; d[n++] = 0xFF;
    size_t je1_off = n; d[n++] = 0x74; d[n++] = 0x00;
    d[n++] = 0x56;
    d[n++] = 0x68; memcpy(d + n, &g_seh_disp_va, 4); n += 4;
    d[n++] = 0x68; memcpy(d + n, &g_seh_ctx_va, 4); n += 4;
    d[n++] = 0x56;
    d[n++] = 0x68; memcpy(d + n, &g_seh_exrec_va, 4); n += 4;
    d[n++] = 0x8B; d[n++] = 0x46; d[n++] = 0x04;
    d[n++] = 0xFF; d[n++] = 0xD0;
    d[n++] = 0x83; d[n++] = 0xC4; d[n++] = 0x10;
    d[n++] = 0x5E;
    d[n++] = 0x85; d[n++] = 0xC0;
    size_t je2_off = n; d[n++] = 0x74; d[n++] = 0x00;
    d[n++] = 0x8B; d[n++] = 0x36;
    int8_t back = (int8_t)((int)loop_off - (int)(n + 2));
    d[n++] = 0xEB; d[n++] = (uint8_t)back;
    size_t done_off = n;
    d[je1_off + 1] = (uint8_t)(done_off - (je1_off + 2));
    d[je2_off + 1] = (uint8_t)(done_off - (je2_off + 2));
    d[n++] = 0xC3;
    uc_mem_write(s->uc, g_seh_dispatch_code_va, d, n);

    /* Guest RtlUnwind(TargetFrame, TargetIp, pExRec, RetVal) helper:
     * Entered with stdcall return address at [ESP], args already read into globals:
     * [ESP+4]=TargetFrame, [ESP+8]=TargetIp, [ESP+12]=pExRec, [ESP+16]=RetVal
     * 53 56 57                push ebx; push esi; push edi
     * 8B 7C 24 10             mov edi, [esp+16]  ; TargetFrame
     * 8B 5C 24 18             mov ebx, [esp+24]  ; pExRec
     * 85 DB                   test ebx, ebx
     * 75 05                   jnz +5
     * BB <exrec>              mov ebx, g_seh_exrec_va
     * 83 4B 04 02             or dword ptr [ebx+4], 2  ; EH_UNWINDING
     * 64 A1 00 00 00 00       mov eax, fs:[0]
     * 89 C6                   mov esi, eax
     * uloop:
     * 83 FE FF                cmp esi, -1
     * 74 22                   je udone
     * 39 FE                   cmp esi, edi
     * 74 1E                   je udone
     * 8B 06                   mov eax, [esi]
     * 64 A3 00 00 00 00       mov fs:[0], eax   ; unlink frame BEFORE calling handler
     * 50                      push eax          ; save next
     * 68 <disp>               push disp
     * 68 <ctx>                push ctx
     * 56                      push esi
     * 53                      push ebx
     * 8B 46 04                mov eax, [esi+4]
     * FF D0                   call eax
     * 83 C4 10                add esp, 16
     * 5E                      pop esi           ; esi = next
     * EB D8                   jmp uloop
     * udone:
     * 5F 5E 5B                pop edi; pop esi; pop ebx
     * C2 10 00                ret 16
     */
    uint8_t u[96];
    n = 0;
    u[n++] = 0x53; u[n++] = 0x56; u[n++] = 0x57;
    u[n++] = 0x8B; u[n++] = 0x7C; u[n++] = 0x24; u[n++] = 0x10;
    u[n++] = 0x8B; u[n++] = 0x5C; u[n++] = 0x24; u[n++] = 0x18;
    u[n++] = 0x85; u[n++] = 0xDB;
    u[n++] = 0x75; u[n++] = 0x05;
    u[n++] = 0xBB; memcpy(u + n, &g_seh_exrec_va, 4); n += 4;
    u[n++] = 0x83; u[n++] = 0x4B; u[n++] = 0x04; u[n++] = 0x02;
    u[n++] = 0x64; u[n++] = 0xA1; memset(u + n, 0, 4); n += 4;
    u[n++] = 0x89; u[n++] = 0xC6;
    size_t uloop = n;
    u[n++] = 0x83; u[n++] = 0xFE; u[n++] = 0xFF;
    size_t uj1 = n; u[n++] = 0x74; u[n++] = 0x00;
    u[n++] = 0x39; u[n++] = 0xFE;
    size_t uj2 = n; u[n++] = 0x74; u[n++] = 0x00;
    u[n++] = 0x8B; u[n++] = 0x06;
    u[n++] = 0x64; u[n++] = 0xA3; memset(u + n, 0, 4); n += 4;
    u[n++] = 0x50;
    u[n++] = 0x68; memcpy(u + n, &g_seh_disp_va, 4); n += 4;
    u[n++] = 0x68; memcpy(u + n, &g_seh_ctx_va, 4); n += 4;
    u[n++] = 0x56;
    u[n++] = 0x53;
    u[n++] = 0x8B; u[n++] = 0x46; u[n++] = 0x04;
    u[n++] = 0xFF; u[n++] = 0xD0;
    u[n++] = 0x83; u[n++] = 0xC4; u[n++] = 0x10;
    u[n++] = 0x5E;
    int8_t uback = (int8_t)((int)uloop - (int)(n + 2));
    u[n++] = 0xEB; u[n++] = (uint8_t)uback;
    size_t udone = n;
    u[uj1 + 1] = (uint8_t)(udone - (uj1 + 2));
    u[uj2 + 1] = (uint8_t)(udone - (uj2 + 2));
    u[n++] = 0x5F; u[n++] = 0x5E; u[n++] = 0x5B;
    u[n++] = 0xC2; u[n++] = 0x10; u[n++] = 0x00;
    uc_mem_write(s->uc, g_seh_unwind_code_va, u, n);
}

static uint32_t sh_RaiseException(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    ensure_seh_buffers(s);
    uint32_t orig_esp = 0;
    uc_reg_read(s->uc, UC_X86_REG_ESP, &orig_esp);

    uint8_t er[80];
    memset(er, 0, sizeof(er));
    uint32_t code = a[0], flags = a[1], nparams = a[2], params_va = a[3];
    if (nparams > 15u) nparams = 15u;
    memcpy(er + 0x00, &code, 4);
    memcpy(er + 0x04, &flags, 4);
    memcpy(er + 0x0C, &r, 4);
    memcpy(er + 0x10, &nparams, 4);
    if (nparams > 0 && params_va) {
        uc_mem_read(s->uc, params_va, er + 0x14, nparams * 4u);
    }
    uc_mem_write(s->uc, g_seh_exrec_va, er, sizeof(er));

    uint8_t ctx[716];
    memset(ctx, 0, sizeof(ctx));
    uint32_t ctx_flags = 0x10007u;
    uint32_t ebp = 0, ebx = 0, esi = 0, edi = 0, eflags = 0x202u;
    uint32_t post_esp = orig_esp + 20u;
    uc_reg_read(s->uc, UC_X86_REG_EBP, &ebp);
    uc_reg_read(s->uc, UC_X86_REG_EBX, &ebx);
    uc_reg_read(s->uc, UC_X86_REG_ESI, &esi);
    uc_reg_read(s->uc, UC_X86_REG_EDI, &edi);
    memcpy(ctx + 0x00, &ctx_flags, 4);
    memcpy(ctx + 0x9C, &edi, 4);
    memcpy(ctx + 0xA0, &esi, 4);
    memcpy(ctx + 0xA4, &ebx, 4);
    memcpy(ctx + 0xB4, &ebp, 4);
    memcpy(ctx + 0xB8, &r, 4);
    memcpy(ctx + 0xC0, &eflags, 4);
    memcpy(ctx + 0xC4, &post_esp, 4);
    uc_mem_write(s->uc, g_seh_ctx_va, ctx, sizeof(ctx));

    /* Jump into guest SEH dispatcher with [new_esp+4]=r and popped args */
    uint32_t new_esp = orig_esp + 12u;
    guest_write_u32(s->uc, new_esp, g_seh_dispatch_code_va);
    guest_write_u32(s->uc, new_esp + 4u, r);
    uc_reg_write(s->uc, UC_X86_REG_ESP, &new_esp);
    return 0;
}

static uint32_t sh_RtlUnwind(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a;
    ensure_seh_buffers(s);
    uint32_t orig_esp = 0;
    uc_reg_read(s->uc, UC_X86_REG_ESP, &orig_esp);
    uint32_t new_esp = orig_esp - 4u;
    guest_write_u32(s->uc, new_esp, g_seh_unwind_code_va);
    guest_write_u32(s->uc, new_esp + 4u, r);
    uc_reg_write(s->uc, UC_X86_REG_ESP, &new_esp);
    return 0;
}

/* ---- MSVCRT (__cdecl) for MinGW-compiled sidecar DLLs ---- */
static uint32_t g_msvcrt_errno_va = 0;
static uint32_t g_msvcrt_iob_va = 0;
static uint32_t g_msvcrt_mbcur_va = 0;
static uint32_t g_msvcrt_initterm_va = 0;

static void ensure_msvcrt_globals(ZcWin32Shim *s) {
    if (g_msvcrt_errno_va) return;
    g_msvcrt_errno_va = zc_win32_guest_alloc(s, 16);
    g_msvcrt_iob_va = zc_win32_guest_alloc(s, 512);
    g_msvcrt_mbcur_va = zc_win32_guest_alloc(s, 16);
    uint32_t one = 1u;
    uc_mem_write(s->uc, g_msvcrt_mbcur_va, &one, 4);

    /* Guest __cdecl void _initterm(PVFV *begin, PVFV *end):
     * 56 57          push esi; push edi
     * 8B 74 24 0C    mov esi, [esp+12]
     * 8B 7C 24 10    mov edi, [esp+16]
     * loop:
     * 39 FE          cmp esi, edi
     * 73 0B          jae done
     * 8B 06          mov eax, [esi]
     * 83 C6 04       add esi, 4
     * 85 C0          test eax, eax
     * 74 F4          jz loop
     * FF D0          call eax
     * EB F0          jmp loop
     * done:
     * 5F 5E C3       pop edi; pop esi; ret
     */
    g_msvcrt_initterm_va = zc_win32_guest_alloc(s, 32);
    static const uint8_t initterm_code[] = {
        0x56, 0x57, 0x8B, 0x74, 0x24, 0x0C, 0x8B, 0x7C, 0x24, 0x10,
        0x39, 0xFE, 0x73, 0x0D, 0x8B, 0x06, 0x83, 0xC6, 0x04, 0x85,
        0xC0, 0x74, 0xF3, 0xFF, 0xD0, 0xEB, 0xEF, 0x5F, 0x5E, 0xC3
    };
    uc_mem_write(s->uc, g_msvcrt_initterm_va, initterm_code, sizeof(initterm_code));
}

static uint32_t sh_msvcrt_initterm(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a;
    ensure_msvcrt_globals(s);
    uint32_t orig_esp = 0;
    uc_reg_read(s->uc, UC_X86_REG_ESP, &orig_esp);
    uint32_t new_esp = orig_esp - 4u;
    guest_write_u32(s->uc, new_esp, g_msvcrt_initterm_va);
    guest_write_u32(s->uc, new_esp + 4u, r);
    uc_reg_write(s->uc, UC_X86_REG_ESP, &new_esp);
    return 0;
}

static uint32_t sh_msvcrt_malloc(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    uint32_t ha[3] = {0x10000001u, 0u, a[0] ? a[0] : 1u};
    return sh_HeapAlloc(s, ha, r);
}

static uint32_t sh_msvcrt_calloc(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    uint32_t total = a[0] * a[1];
    uint32_t ha[3] = {0x10000001u, 0x08u, total ? total : 1u};
    return sh_HeapAlloc(s, ha, r);
}

static uint32_t sh_msvcrt_realloc(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    if (!a[0]) {
        uint32_t ma[1] = {a[1]};
        return sh_msvcrt_malloc(s, ma, r);
    }
    uint32_t hra[4] = {0x10000001u, 0x08u, a[0], a[1]};
    return sh_HeapReAlloc(s, hra, r);
}

static uint32_t sh_msvcrt_memcpy(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[0] && a[1] && a[2] > 0 && a[2] <= 16u * 1024u * 1024u) {
        uint8_t *tmp = (uint8_t *)malloc(a[2]);
        if (tmp) {
            if (uc_mem_read(s->uc, a[1], tmp, a[2]) == UC_ERR_OK) {
                uc_mem_write(s->uc, a[0], tmp, a[2]);
            }
            free(tmp);
        }
    }
    return a[0];
}

static uint32_t sh_msvcrt_memset(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[0] && a[2] > 0 && a[2] <= 16u * 1024u * 1024u) {
        uint8_t *tmp = (uint8_t *)malloc(a[2]);
        if (tmp) {
            memset(tmp, (int)(a[1] & 0xFFu), a[2]);
            uc_mem_write(s->uc, a[0], tmp, a[2]);
            free(tmp);
        }
    }
    return a[0];
}

static uint32_t sh_msvcrt_memcmp(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[0] || !a[1] || a[2] == 0 || a[2] > 4u * 1024u * 1024u) return 0;
    uint8_t *b1 = (uint8_t *)malloc(a[2]);
    uint8_t *b2 = (uint8_t *)malloc(a[2]);
    int rc = 0;
    if (b1 && b2) {
        uc_mem_read(s->uc, a[0], b1, a[2]);
        uc_mem_read(s->uc, a[1], b2, a[2]);
        rc = memcmp(b1, b2, a[2]);
    }
    free(b1); free(b2);
    return (uint32_t)rc;
}

static uint32_t sh_msvcrt_strlen(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char buf[4096];
    guest_read_cstr(s->uc, a[0], buf, sizeof(buf));
    return (uint32_t)strlen(buf);
}

static uint32_t sh_msvcrt_strcmp(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char b1[1024], b2[1024];
    guest_read_cstr(s->uc, a[0], b1, sizeof(b1));
    guest_read_cstr(s->uc, a[1], b2, sizeof(b2));
    return (uint32_t)strcmp(b1, b2);
}

static uint32_t sh_msvcrt_stricmp(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char b1[1024], b2[1024];
    guest_read_cstr(s->uc, a[0], b1, sizeof(b1));
    guest_read_cstr(s->uc, a[1], b2, sizeof(b2));
    return (uint32_t)strcasecmp(b1, b2);
}

static uint32_t sh_msvcrt_strncmp(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char b1[1024], b2[1024];
    guest_read_cstr(s->uc, a[0], b1, sizeof(b1));
    guest_read_cstr(s->uc, a[1], b2, sizeof(b2));
    return (uint32_t)strncmp(b1, b2, a[2]);
}

static uint32_t sh_msvcrt_strnicmp(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char b1[1024], b2[1024];
    guest_read_cstr(s->uc, a[0], b1, sizeof(b1));
    guest_read_cstr(s->uc, a[1], b2, sizeof(b2));
    return (uint32_t)strncasecmp(b1, b2, a[2]);
}

static uint32_t sh_msvcrt_strcpy(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char buf[2048];
    guest_read_cstr(s->uc, a[1], buf, sizeof(buf));
    if (a[0]) uc_mem_write(s->uc, a[0], buf, strlen(buf) + 1u);
    return a[0];
}

static uint32_t sh_msvcrt_strdup(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    char buf[2048];
    guest_read_cstr(s->uc, a[0], buf, sizeof(buf));
    size_t len = strlen(buf) + 1u;
    uint32_t ma[1] = {(uint32_t)len};
    uint32_t p = sh_msvcrt_malloc(s, ma, r);
    if (p) uc_mem_write(s->uc, p, buf, len);
    return p;
}

static uint32_t sh_msvcrt_strchr(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char buf[2048];
    guest_read_cstr(s->uc, a[0], buf, sizeof(buf));
    const char *f = strchr(buf, (int)(a[1] & 0xFFu));
    return f ? (a[0] + (uint32_t)(f - buf)) : 0u;
}

static uint32_t sh_msvcrt_strrchr(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char buf[2048];
    guest_read_cstr(s->uc, a[0], buf, sizeof(buf));
    const char *f = strrchr(buf, (int)(a[1] & 0xFFu));
    return f ? (a[0] + (uint32_t)(f - buf)) : 0u;
}

static uint32_t sh_msvcrt_strstr(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char h[2048], n[512];
    guest_read_cstr(s->uc, a[0], h, sizeof(h));
    guest_read_cstr(s->uc, a[1], n, sizeof(n));
    const char *f = strstr(h, n);
    return f ? (a[0] + (uint32_t)(f - h)) : 0u;
}

static uint32_t sh_msvcrt_errno(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    ensure_msvcrt_globals(s);
    return g_msvcrt_errno_va;
}

static uint32_t sh_msvcrt_piob(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    ensure_msvcrt_globals(s);
    return g_msvcrt_iob_va;
}

static uint32_t sh_msvcrt_pmbcur(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    ensure_msvcrt_globals(s);
    return g_msvcrt_mbcur_va;
}

static uint32_t sh_wsprintfA(ZcWin32Shim *s, const uint32_t *a, uint32_t r);

static uint32_t sh_msvcrt_snprintf(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[0] || a[1] == 0) return 0;
    const uint32_t ws_args[14] = {
        a[0], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11], a[12], a[13], a[14]
    };
    uint32_t len = sh_wsprintfA(s, ws_args, r);
    return len < a[1] ? len : (a[1] - 1u);
}

static uint32_t sh_msvcrt_fopen(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char p[512], mode[32];
    guest_read_cstr(s->uc, a[0], p, sizeof(p));
    guest_read_cstr(s->uc, a[1], mode, sizeof(mode));
    const char *rel = strip_win_drive_prefix(p);
    char abs[1024];
    FILE *fp = NULL;
    if (zc_vfs_resolve_file(s->game_root, rel, abs, sizeof(abs))) {
        fp = fopen(abs, mode);
    } else if (strchr(mode, 'w') || strchr(mode, 'a')) {
        snprintf(abs, sizeof(abs), "%s/%s", s->game_root, rel);
        for (char *q = abs; *q; ++q) if (*q == '\\') *q = '/';
        fp = fopen(abs, mode);
    }
    if (!fp) return 0;
    return alloc_handle(ZC_HK_FILE, fp, abs, 0, 0);
}

static uint32_t sh_msvcrt_fread(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcHandleEntry *e = lookup_handle(a[3]);
    if (!e || e->kind != ZC_HK_FILE || !e->fp || a[1] == 0 || a[2] == 0) return 0;
    uint64_t total = (uint64_t)a[1] * (uint64_t)a[2];
    if (total > 32u * 1024u * 1024u) return 0;
    uint8_t *tmp = (uint8_t *)malloc((size_t)total);
    if (!tmp) return 0;
    size_t items = fread(tmp, a[1], a[2], e->fp);
    if (items > 0) uc_mem_write(s->uc, a[0], tmp, items * a[1]);
    free(tmp);
    return (uint32_t)items;
}

static uint32_t sh_msvcrt_fclose(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e || e->kind != ZC_HK_FILE) return 0;
    if (e->fp) fclose(e->fp);
    memset(e, 0, sizeof(*e));
    return 0;
}

static uint32_t sh_msvcrt_fseek(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e || e->kind != ZC_HK_FILE || !e->fp) return (uint32_t)-1;
    return (uint32_t)fseek(e->fp, (int32_t)a[1], (int)a[2]);
}

static uint32_t sh_msvcrt_ftell(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e || e->kind != ZC_HK_FILE || !e->fp) return (uint32_t)-1;
    return (uint32_t)ftell(e->fp);
}

static uint32_t sh_msvcrt_atoi(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char buf[128];
    guest_read_cstr(s->uc, a[0], buf, sizeof(buf));
    return (uint32_t)atoi(buf);
}

static uint32_t sh_msvcrt_tolower(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    return (uint32_t)tolower((int)(a[0] & 0xFFu));
}

static uint32_t sh_msvcrt_isspace(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    return (uint32_t)isspace((int)(a[0] & 0xFFu));
}

static uint32_t sh_msvcrt_isxdigit(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    return (uint32_t)isxdigit((int)(a[0] & 0xFFu));
}

static uint32_t sh_msvcrt_strtol(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char buf[256];
    guest_read_cstr(s->uc, a[0], buf, sizeof(buf));
    char *end = NULL;
    long v = strtol(buf, &end, (int)a[2]);
    if (a[1] && end) {
        guest_write_u32(s->uc, a[1], a[0] + (uint32_t)(end - buf));
    }
    return (uint32_t)(int32_t)v;
}

static uint32_t sh_msvcrt_strtoul(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char buf[256];
    guest_read_cstr(s->uc, a[0], buf, sizeof(buf));
    char *end = NULL;
    unsigned long v = strtoul(buf, &end, (int)a[2]);
    if (a[1] && end) {
        guest_write_u32(s->uc, a[1], a[0] + (uint32_t)(end - buf));
    }
    return (uint32_t)v;
}

static uint32_t sh_msvcrt_memchr(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[0] || a[2] == 0 || a[2] > 1048576u) return 0u;
    uint8_t *tmp = (uint8_t *)malloc(a[2]);
    if (!tmp) return 0u;
    uint32_t res = 0u;
    if (uc_mem_read(s->uc, a[0], tmp, a[2]) == UC_ERR_OK) {
        const void *p = memchr(tmp, (int)(a[1] & 0xFFu), a[2]);
        if (p) res = a[0] + (uint32_t)((const uint8_t *)p - tmp);
    }
    free(tmp);
    return res;
}

static uint32_t sh_msvcrt_wcslen(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[0]) return 0u;
    uint32_t len = 0;
    while (len < 65536u) {
        uint16_t wc = 0;
        if (uc_mem_read(s->uc, a[0] + len * 2u, &wc, 2) != UC_ERR_OK || wc == 0) break;
        len++;
    }
    return len;
}

static uint32_t sh_msvcrt_ultoa(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char out[64] = {0};
    int radix = (int)a[2];
    if (radix == 16) snprintf(out, sizeof(out), "%x", a[0]);
    else if (radix == 8) snprintf(out, sizeof(out), "%o", a[0]);
    else snprintf(out, sizeof(out), "%u", a[0]);
    if (a[1]) uc_mem_write(s->uc, a[1], out, strlen(out) + 1u);
    return a[1];
}

static uint32_t sh_msvcrt_rand_s(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    static uint32_t rng = 0x9E3779B9u;
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    if (a[0]) guest_write_u32(s->uc, a[0], rng);
    return 0u;
}

static uint32_t g_lconv_va = 0;
static uint32_t sh_msvcrt_localeconv(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    if (!g_lconv_va) {
        uint32_t dot = guest_write_static_cstr(s, ".");
        uint32_t empty = guest_write_static_cstr(s, "");
        uint32_t lc[12];
        lc[0] = dot;
        for (int i = 1; i < 12; ++i) lc[i] = empty;
        g_lconv_va = guest_write_static_bytes(s, lc, sizeof(lc));
    }
    return g_lconv_va;
}

static uint32_t sh_msvcrt_warn_stub(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a;
    ZC_LOGW(TAG, "MSVCRT stub invoked from 0x%08x", r);
    return 0u;
}

static uint32_t sh_MulDiv(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)r;
    int32_t den = (int32_t)a[2];
    if (den == 0) return 0xFFFFFFFFu;
    int64_t prod = (int64_t)(int32_t)a[0] * (int64_t)(int32_t)a[1];
    return (uint32_t)(int32_t)(prod / den);
}

static uint32_t sh_GetWindowsDirectoryA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    const char *wdir = "C:\\Windows";
    size_t len = strlen(wdir);
    if (a[0] && a[1] > len) uc_mem_write(s->uc, a[0], wdir, len + 1u);
    return (uint32_t)len;
}

static uint32_t sh_GetSystemInfo(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[0]) return 0;
    uint32_t si[9] = {0};
    si[1] = 4096u;
    si[2] = 0x00010000u;
    si[3] = 0x7FFEFFFFu;
    si[4] = 0xFu;
    si[5] = 4u;
    si[6] = 586u;
    si[7] = 65536u;
    si[8] = 0x0006u;
    uc_mem_write(s->uc, a[0], si, sizeof(si));
    return 0;
}

static uint32_t sh_VirtualQuery(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[1] || a[2] < 28u) return 0;
    uint32_t mbi[7] = {
        a[0] & ~0xFFFu, a[0] & ~0xFFFu, 0x40u, 0x00100000u,
        0x1000u, 0x40u, 0x00020000u
    };
    uc_mem_write(s->uc, a[1], mbi, sizeof(mbi));
    return 28u;
}

static uint32_t sh_VirtualProtect(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[3]) guest_write_u32(s->uc, a[3], 0x40u);
    return 1u;
}

static uint32_t sh_GetFullPathNameA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char in_p[256];
    guest_read_cstr(s->uc, a[0], in_p, sizeof(in_p));
    char out_p[320];
    snprintf(out_p, sizeof(out_p), "C:\\Games\\Zuma\\%s", in_p);
    size_t len = strlen(out_p);
    if (a[2] && a[1] > len) {
        uc_mem_write(s->uc, a[2], out_p, len + 1u);
        if (a[3]) {
            const char *sl = strrchr(out_p, '\\');
            uint32_t fp_va = a[2] + (uint32_t)(sl ? (sl + 1 - out_p) : 0);
            guest_write_u32(s->uc, a[3], fp_va);
        }
    }
    return (uint32_t)len;
}

/* ---- ZUMARES.DLL Unwrapper ---- */
static uint32_t compute_zumares_oep_key(const char *game_root) {
    char zr_path[1024];
    if (!zc_vfs_resolve_file(game_root, "zumares.dll", zr_path, sizeof(zr_path))) {
        return 0;
    }
    FILE *fp = fopen(zr_path, "rb");
    if (!fp) return 0;
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsz <= 0 || fsz > 1024 * 1024) {
        fclose(fp);
        return 0;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)fsz);
    if (!buf) {
        fclose(fp);
        return 0;
    }
    size_t got = fread(buf, 1, (size_t)fsz, fp);
    fclose(fp);

    uint32_t key = 0;
    if (got > 0x100 && buf[0] == 'M' && buf[1] == 'Z') {
        uint32_t pe_off = (uint32_t)buf[0x3C] | ((uint32_t)buf[0x3D] << 8) |
                          ((uint32_t)buf[0x3E] << 16) | ((uint32_t)buf[0x3F] << 24);
        if (pe_off + 24u < got) {
            uint16_t nsec = (uint16_t)buf[pe_off + 6] | ((uint16_t)buf[pe_off + 7] << 8);
            uint16_t opt = (uint16_t)buf[pe_off + 20] | ((uint16_t)buf[pe_off + 21] << 8);
            size_t sec_off = (size_t)pe_off + 24u + opt;
            for (uint16_t i = 0; i < nsec && sec_off + (size_t)i * 40u + 40u <= got; ++i) {
                const uint8_t *sh = buf + sec_off + (size_t)i * 40u;
                uint32_t va = (uint32_t)sh[12] | ((uint32_t)sh[13] << 8) |
                              ((uint32_t)sh[14] << 16) | ((uint32_t)sh[15] << 24);
                uint32_t rsz = (uint32_t)sh[16] | ((uint32_t)sh[17] << 8) |
                               ((uint32_t)sh[18] << 16) | ((uint32_t)sh[19] << 24);
                uint32_t rptr = (uint32_t)sh[20] | ((uint32_t)sh[21] << 8) |
                                ((uint32_t)sh[22] << 16) | ((uint32_t)sh[23] << 24);
                if (0x6000u >= va && 0x6000u < va + rsz) {
                    size_t off = (size_t)rptr + (0x6000u - va);
                    while (off < got && buf[off] != 0) {
                        key = (key >> 24) | (key << 8) | (uint32_t)buf[off];
                        off++;
                    }
                    break;
                }
            }
        }
    }
    free(buf);
    return key;
}

static uint32_t skip_guest_cstr_list(uc_engine *uc, uint32_t p, int list_mode) {
    uint8_t c = 0;
    if (!list_mode) {
        for (int i = 0; i < 1024; ++i) {
            uc_mem_read(uc, p++, &c, 1);
            if (c == 0) break;
        }
        return p;
    }
    for (int outer = 0; outer < 1024; ++outer) {
        uc_mem_read(uc, p, &c, 1);
        if (c == 0) return p + 1u;
        p = skip_guest_cstr_list(uc, p, 0);
    }
    return p;
}

static uint32_t sh_ZumaRes_DoMessage(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t param2 = a[1];
    uint32_t key = compute_zumares_oep_key(s->game_root);
    if (param2 != 0 && key != 0) {
        uint32_t p = param2 + 4u;
        p = skip_guest_cstr_list(s->uc, p, 0);
        p = skip_guest_cstr_list(s->uc, p, 0);
        p = skip_guest_cstr_list(s->uc, p, 1);
        p = skip_guest_cstr_list(s->uc, p, 1);
        uint32_t mode = 0;
        guest_read_u32(s->uc, p, &mode);
        p += 4u;
        if (mode != 0 && mode != 1) p += 4u;
        uint32_t enc_oep = 0;
        guest_read_u32(s->uc, p, &enc_oep);
        uint32_t real_oep = enc_oep ^ key;
        ZC_LOGI(TAG, "ZUMARES!DoMessage unwrapped real CRT OEP = 0x%08x (enc=0x%08x ^ key=0x%08x)",
                real_oep, enc_oep, key);

        uint32_t new_esp = ZC_GUEST_STACK_TOP - 4u;
        guest_write_u32(s->uc, new_esp, real_oep);
        guest_write_u32(s->uc, new_esp + 4u, ZC_GUEST_EXIT_SENTINEL);
        uc_reg_write(s->uc, UC_X86_REG_ESP, &new_esp);
        return 0;
    }
    return 0;
}

/* ---- USER32 / Windowing / Message Queue ---- */
static uint32_t sh_MessageBoxA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char text[256], cap[128];
    guest_read_cstr(s->uc, a[1], text, sizeof(text));
    guest_read_cstr(s->uc, a[2], cap, sizeof(cap));
    ZC_LOGI(TAG, "MessageBoxA(title=\"%s\", text=\"%s\", type=0x%x)", cap, text, a[3]);
    return 1u;
}

static uint32_t find_wndproc_for_class(const ZcWin32Shim *s, const char *cls_name) {
    for (uint32_t i = 0; i < s->wnd_class_count; ++i) {
        if (strcasecmp(s->wnd_classes[i].name, cls_name) == 0) {
            return s->wnd_classes[i].wndproc;
        }
    }
    return 0;
}

static uint32_t sh_RegisterClassCommon(ZcWin32Shim *s, uint32_t wc_va, int is_ex) {
    if (!wc_va) return 0;
    uint32_t wndproc = 0, name_ptr = 0;
    guest_read_u32(s->uc, wc_va + (is_ex ? 8u : 4u), &wndproc);
    guest_read_u32(s->uc, wc_va + (is_ex ? 40u : 36u), &name_ptr);
    char cls_name[96];
    if (name_ptr > 0xFFFFu) guest_read_cstr(s->uc, name_ptr, cls_name, sizeof(cls_name));
    else snprintf(cls_name, sizeof(cls_name), "#%u", name_ptr);

    if (s->wnd_class_count < ZC_MAX_WND_CLASSES) {
        ZcWndClass *wc = &s->wnd_classes[s->wnd_class_count++];
        snprintf(wc->name, sizeof(wc->name), "%s", cls_name);
        wc->wndproc = wndproc;
    }
    return 0xC000u + s->wnd_class_count;
}

static uint32_t sh_RegisterClassA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    return sh_RegisterClassCommon(s, a[0], 0);
}

static uint32_t sh_RegisterClassExA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    return sh_RegisterClassCommon(s, a[0], 1);
}

static uint32_t sh_CreateWindowExA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char cls[128], title[128];
    if (a[1] > 0xFFFFu) guest_read_cstr(s->uc, a[1], cls, sizeof(cls));
    else snprintf(cls, sizeof(cls), "#%u", a[1]);
    guest_read_cstr(s->uc, a[2], title, sizeof(title));
    uint32_t wndproc = find_wndproc_for_class(s, cls);
    uint32_t hwnd = alloc_handle(ZC_HK_HWND, NULL, title, wndproc, 0);
    ZcHandleEntry *e = lookup_handle(hwnd);
    if (e) {
        e->exstyle = a[0];
        e->style = a[3];
        e->ctrl_id = a[9];
        e->userdata = 0;
    }
    if ((int32_t)a[6] >= 320 || strcasecmp(cls, "MainWindow") == 0) {
        s->main_hwnd = hwnd;
        s->main_wndproc = wndproc;
        if (a[6] >= 320u && a[6] <= 2048u && a[7] >= 240u && a[7] <= 2048u) {
            s->mode_w = a[6];
            s->mode_h = a[7];
        }
    }
    ZC_LOGI(TAG, "CreateWindowExA(class=\"%s\", title=\"%s\", %ux%u, wndproc=0x%08x) -> HWND 0x%x",
            cls, title, a[6], a[7], wndproc, hwnd);
    s->stats.winmain_reached = 1;
    return hwnd;
}

static void enqueue_guest_window_msg(ZcWin32Shim *s, uint32_t hwnd,
                                     uint32_t message, uint32_t wparam, uint32_t lparam) {
    pthread_mutex_lock(&s->msg_mtx);
    uint32_t next_tail = (s->msg_tail + 1u) % ZC_MSG_QUEUE_CAP;
    if (next_tail != s->msg_head) {
        ZcGuestMsg *m = &s->msg_queue[s->msg_tail];
        m->hwnd = hwnd ? hwnd : s->main_hwnd;
        m->message = message;
        m->wparam = wparam;
        m->lparam = lparam;
        m->time_ms = (uint32_t)(zc_time_now_sec() * 1000.0);
        m->pt_x = s->cursor_x;
        m->pt_y = s->cursor_y;
        s->msg_tail = next_tail;
    }
    pthread_mutex_unlock(&s->msg_mtx);
}

static uint32_t sh_SetWindowLongA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e || e->kind != ZC_HK_HWND) return 0u;
    int32_t idx = (int32_t)a[1];
    uint32_t old = 0u;
    switch (idx) {
        case -4:  /* GWL_WNDPROC */
            old = e->val;
            e->val = a[2];
            if (a[0] == s->main_hwnd) s->main_wndproc = a[2];
            break;
        case -21: /* GWL_USERDATA */
            old = e->userdata;
            e->userdata = a[2];
            break;
        case -16: /* GWL_STYLE */
            old = e->style;
            e->style = a[2];
            break;
        case -20: /* GWL_EXSTYLE */
            old = e->exstyle;
            e->exstyle = a[2];
            break;
        case -12: /* GWL_ID */
            old = e->ctrl_id;
            e->ctrl_id = a[2];
            break;
        case -6:  /* GWL_HINSTANCE */
            old = s->main_image ? s->main_image->image_base : 0x00400000u;
            break;
        default:
            break;
    }
    return old;
}

static uint32_t sh_GetWindowLongA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcHandleEntry *e = lookup_handle(a[0]);
    if (!e || e->kind != ZC_HK_HWND) return 0u;
    switch ((int32_t)a[1]) {
        case -4:  return e->val;
        case -21: return e->userdata;
        case -16: return e->style;
        case -20: return e->exstyle;
        case -12: return e->ctrl_id;
        case -6:  return s->main_image ? s->main_image->image_base : 0x00400000u;
        default:  return 0u;
    }
}

static uint32_t sh_ShowWindow(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[0] == s->main_hwnd && a[1] != 0) {
        enqueue_guest_window_msg(s, a[0], 0x001Cu, 1u, 0u); /* WM_ACTIVATEAPP */
        enqueue_guest_window_msg(s, a[0], 0x0006u, 1u, 0u); /* WM_ACTIVATE */
        enqueue_guest_window_msg(s, a[0], 0x0007u, 0u, 0u); /* WM_SETFOCUS */
        enqueue_guest_window_msg(s, a[0], 0x000Fu, 0u, 0u); /* WM_PAINT */
    }
    return 1u;
}

static uint32_t sh_GetLastInputInfo(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[0]) return 0u;
    uint32_t ticks = (uint32_t)(zc_time_now_sec() * 1000.0);
    guest_write_u32(s->uc, a[0] + 4u, ticks);
    return 1u;
}

static uint32_t sh_GetClientRect(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[1]) return 0;
    uint32_t rc[4] = {0, 0, s->mode_w ? s->mode_w : 640u, s->mode_h ? s->mode_h : 480u};
    uc_mem_write(s->uc, a[1], rc, sizeof(rc));
    return 1;
}

static uint32_t sh_GetCursorPos(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[0]) return 0;
    int32_t pt[2] = {s->cursor_x, s->cursor_y};
    uc_mem_write(s->uc, a[0], pt, sizeof(pt));
    return 1;
}

static uint32_t sh_GetKeyState(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t vk = a[0] & 0xFFu;
    return s->key_state[vk] ? 0x8000u : 0u;
}

static uint32_t sh_PeekMessageA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t lp_msg = a[0];
    uint32_t remove_flags = a[4];
    if (!lp_msg) return 0;

    pthread_mutex_lock(&s->msg_mtx);
    if (s->msg_head == s->msg_tail) {
        pthread_mutex_unlock(&s->msg_mtx);
        return 0;
    }
    ZcGuestMsg gm = s->msg_queue[s->msg_head];
    if (remove_flags & 1u) {
        s->msg_head = (s->msg_head + 1u) % ZC_MSG_QUEUE_CAP;
    }
    pthread_mutex_unlock(&s->msg_mtx);

    uint32_t msg_raw[7] = {
        gm.hwnd ? gm.hwnd : s->main_hwnd,
        gm.message, gm.wparam, gm.lparam,
        gm.time_ms, (uint32_t)gm.pt_x, (uint32_t)gm.pt_y
    };
    uc_mem_write(s->uc, lp_msg, msg_raw, sizeof(msg_raw));
    return 1;
}

static uint32_t sh_GetMessageA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    if (sh_PeekMessageA(s, a, r) != 0) return 1;
    /* Synthesize WM_NULL so guest never blocks infinitely */
    if (a[0]) {
        uint32_t msg_raw[7] = {
            s->main_hwnd, 0u /* WM_NULL */, 0, 0,
            (uint32_t)(zc_time_now_sec() * 1000.0),
            (uint32_t)s->cursor_x, (uint32_t)s->cursor_y
        };
        uc_mem_write(s->uc, a[0], msg_raw, sizeof(msg_raw));
    }
    return 1;
}

/* DispatchMessageA is registered with arg_count=0 (plain RET) */
static uint32_t sh_DispatchMessageA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    uint32_t orig_esp = 0;
    uc_reg_read(s->uc, UC_X86_REG_ESP, &orig_esp);

    uint32_t lp_msg = a[0];
    uint32_t msg_raw[4] = {0};
    if (lp_msg) uc_mem_read(s->uc, lp_msg, msg_raw, sizeof(msg_raw));

    uint32_t hwnd = msg_raw[0];
    uint32_t message = msg_raw[1];
    uint32_t wparam = msg_raw[2];
    uint32_t lparam = msg_raw[3];

    uint32_t wndproc = 0;
    ZcHandleEntry *e = lookup_handle(hwnd);
    if (e && e->kind == ZC_HK_HWND) wndproc = e->val;
    if (!wndproc) wndproc = s->main_wndproc;

    if (wndproc == 0) {
        stdcall_normal_ret(s, orig_esp, r, 1);
        return 0;
    }

    /* Stack trampoline: new_esp = orig_esp - 16
     * [new_esp]    = wndproc (popped by stub RET)
     * [new_esp+4]  = r (popped by wndproc RET 16)
     * [new_esp+8]  = hwnd
     * [new_esp+12] = message
     * [new_esp+16] = wparam
     * [new_esp+20] = lparam
     * After wndproc's RET 16: ESP = new_esp + 24 = orig_esp + 8! */
    uint32_t new_esp = orig_esp - 16u;
    guest_write_u32(s->uc, new_esp + 0u, wndproc);
    guest_write_u32(s->uc, new_esp + 4u, r);
    guest_write_u32(s->uc, new_esp + 8u, hwnd);
    guest_write_u32(s->uc, new_esp + 12u, message);
    guest_write_u32(s->uc, new_esp + 16u, wparam);
    guest_write_u32(s->uc, new_esp + 20u, lparam);
    uc_reg_write(s->uc, UC_X86_REG_ESP, &new_esp);
    return 0;
}

static uint32_t sh_CallWindowProcA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    uint32_t orig_esp = 0;
    uc_reg_read(s->uc, UC_X86_REG_ESP, &orig_esp);
    uint32_t prev_proc = a[0];
    if (!prev_proc || (prev_proc >= ZC_GUEST_STUB_BASE && prev_proc < ZC_GUEST_STUB_BASE + ZC_GUEST_STUB_SIZE)) {
        stdcall_normal_ret(s, orig_esp, r, 5);
        return 0;
    }
    /* prev_proc takes 4 args (hwnd, msg, wParam, lParam) whereas CallWindowProcA took 5:
     * orig stack: [0]=r, [4]=prev_proc, [8..20]=4 args, caller expects esp=orig_esp+24.
     * Put [orig_esp]=prev_proc, [orig_esp+4]=r -> prev_proc RET 16 leaves esp=orig_esp+24! */
    guest_write_u32(s->uc, orig_esp + 0u, prev_proc);
    guest_write_u32(s->uc, orig_esp + 4u, r);
    return 0;
}

static uint32_t sh_GetSystemMetrics(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    switch (a[0]) {
        case 0: return s->mode_w ? s->mode_w : 640u;
        case 1: return s->mode_h ? s->mode_h : 480u;
        case 32: return 0u;
        case 33: return 0u;
        case 4: return 0u;
        default: return 0u;
    }
}

static uint32_t sh_GetDeviceCaps(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    switch (a[1]) {
        case 12: return 32u;
        case 8: return s->mode_w ? s->mode_w : 640u;
        case 10: return s->mode_h ? s->mode_h : 480u;
        case 14: return 1u;
        default: return 0u;
    }
}

static uint32_t sh_GetDC(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return 0xDC000001u;
}

static uint32_t sh_wsprintfA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    char fmt[256];
    char out[512];
    guest_read_cstr(s->uc, a[1], fmt, sizeof(fmt));
    size_t oi = 0;
    uint32_t arg_idx = 2;
    for (size_t fi = 0; fmt[fi] && oi + 1 < sizeof(out); ++fi) {
        if (fmt[fi] == '%' && fmt[fi + 1]) {
            fi++;
            while (fmt[fi] == '0' || fmt[fi] == '-' || (fmt[fi] >= '1' && fmt[fi] <= '9') || fmt[fi] == 'l') {
                fi++;
            }
            if (fmt[fi] == 's') {
                char tmp[128];
                guest_read_cstr(s->uc, a[arg_idx++], tmp, sizeof(tmp));
                int n = snprintf(out + oi, sizeof(out) - oi, "%s", tmp);
                if (n > 0) oi += (size_t)n;
            } else if (fmt[fi] == 'd' || fmt[fi] == 'i') {
                int n = snprintf(out + oi, sizeof(out) - oi, "%d", (int32_t)a[arg_idx++]);
                if (n > 0) oi += (size_t)n;
            } else if (fmt[fi] == 'u') {
                int n = snprintf(out + oi, sizeof(out) - oi, "%u", a[arg_idx++]);
                if (n > 0) oi += (size_t)n;
            } else if (fmt[fi] == 'x' || fmt[fi] == 'X') {
                int n = snprintf(out + oi, sizeof(out) - oi,
                                 fmt[fi] == 'X' ? "%X" : "%x", a[arg_idx++]);
                if (n > 0) oi += (size_t)n;
            } else {
                out[oi++] = fmt[fi];
            }
        } else {
            out[oi++] = fmt[fi];
        }
    }
    out[oi] = '\0';
    if (a[0]) uc_mem_write(s->uc, a[0], out, oi + 1u);
    return (uint32_t)oi;
}

static uint32_t sh_GetTextMetricsA(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[1]) return 0;
    uint32_t tm[14] = {0};
    tm[0] = 16; /* tmHeight */
    tm[1] = 13; /* tmAscent */
    tm[2] = 3;  /* tmDescent */
    tm[5] = 8;  /* tmAveCharWidth */
    tm[6] = 16; /* tmMaxCharWidth */
    uc_mem_write(s->uc, a[1], tm, sizeof(tm));
    return 1;
}

/* =========================================================================
 * DirectDraw7 2D Software Surface & Present Pipeline
 * ========================================================================= */

static void resize_host_framebuffer(ZcWin32Shim *s, uint32_t w, uint32_t h) {
    if (w == 0 || h == 0 || w > 2048 || h > 2048) return;
    pthread_mutex_lock(&s->fb_mtx);
    if (s->fb_w != w || s->fb_h != h || !s->fb_rgba) {
        uint32_t *nb = (uint32_t *)calloc((size_t)w * (size_t)h, sizeof(uint32_t));
        if (nb) {
            free(s->fb_rgba);
            s->fb_rgba = nb;
            s->fb_w = w;
            s->fb_h = h;
        }
    }
    pthread_mutex_unlock(&s->fb_mtx);
}

static ZcDdSurface *find_surface_by_obj(ZcWin32Shim *s, uint32_t obj_va) {
    for (uint32_t i = 0; i < ZC_MAX_DD_SURFACES; ++i) {
        if (s->surfaces[i].in_use && s->surfaces[i].obj_va == obj_va) {
            return &s->surfaces[i];
        }
    }
    return NULL;
}

static ZcDdSurface *alloc_dd_surface(ZcWin32Shim *s, uint32_t w, uint32_t h,
                                     int is_primary, int is_backbuffer, uint32_t *out_idx) {
    if (w == 0) w = s->mode_w ? s->mode_w : 640u;
    if (h == 0) h = s->mode_h ? s->mode_h : 480u;
    for (uint32_t i = 0; i < ZC_MAX_DD_SURFACES; ++i) {
        if (!s->surfaces[i].in_use) {
            ZcDdSurface *sf = &s->surfaces[i];
            memset(sf, 0, sizeof(*sf));
            sf->in_use = 1;
            sf->width = w;
            sf->height = h;
            sf->bpp = 32;
            sf->pitch = w * 4u;
            sf->is_primary = is_primary;
            sf->is_backbuffer = is_backbuffer;
            sf->attached_idx = 0xFFFFFFFFu;
            sf->obj_va = zc_win32_guest_alloc(s, 16);
            if (!sf->obj_va) {
                sf->in_use = 0;
                return NULL;
            }
            guest_write_u32(s->uc, sf->obj_va, s->dd_surf_vt_va);
            sf->pixels_va = zc_win32_guest_alloc(s, sf->pitch * sf->height);
            if (!sf->pixels_va) {
                sf->in_use = 0;
                return NULL;
            }
            if (is_primary) {
                s->primary_surf_idx = i;
                resize_host_framebuffer(s, w, h);
            }
            if (out_idx) *out_idx = i;
            return sf;
        }
    }
    return NULL;
}

static void present_guest_surface(ZcWin32Shim *s, const ZcDdSurface *sf) {
    if (!sf || !sf->pixels_va || sf->width == 0 || sf->height == 0) return;
    uint32_t w = sf->width;
    uint32_t h = sf->height;
    uint32_t pitch = sf->pitch;
    uint8_t *row_buf = (uint8_t *)malloc(pitch);
    if (!row_buf) return;

    pthread_mutex_lock(&s->fb_mtx);
    if (!s->fb_rgba || s->fb_w != w || s->fb_h != h) {
        uint32_t *nb = (uint32_t *)calloc((size_t)w * (size_t)h, sizeof(uint32_t));
        if (nb) {
            free(s->fb_rgba);
            s->fb_rgba = nb;
            s->fb_w = w;
            s->fb_h = h;
        }
    }
    if (s->fb_rgba && s->fb_w == w && s->fb_h == h) {
        for (uint32_t y = 0; y < h; ++y) {
            if (uc_mem_read(s->uc, sf->pixels_va + y * pitch, row_buf, w * 4u) != UC_ERR_OK) break;
            uint32_t *dst = s->fb_rgba + (size_t)y * w;
            for (uint32_t x = 0; x < w; ++x) {
                uint8_t b = row_buf[x * 4u + 0];
                uint8_t g = row_buf[x * 4u + 1];
                uint8_t r = row_buf[x * 4u + 2];
                dst[x] = (uint32_t)r | ((uint32_t)g << 8) |
                         ((uint32_t)b << 16) | 0xFF000000u;
            }
        }
        s->frames_presented++;
    }
    pthread_mutex_unlock(&s->fb_mtx);
    free(row_buf);
}

static void write_ddpixelformat(uc_engine *uc, uint32_t pf_va) {
    uint32_t pf[8] = {
        32u,         /* dwSize */
        0x40u,       /* DDPF_RGB */
        0u,          /* dwFourCC */
        32u,         /* dwRGBBitCount */
        0x00FF0000u, /* dwRBitMask */
        0x0000FF00u, /* dwGBitMask */
        0x000000FFu, /* dwBBitMask */
        0xFF000000u  /* dwRGBAlphaBitMask */
    };
    uc_mem_write(uc, pf_va, pf, sizeof(pf));
}

static void write_ddsurfacedesc(uc_engine *uc, uint32_t ddsd_va,
                                uint32_t w, uint32_t h, uint32_t pitch,
                                uint32_t pixels_va, int is_primary) {
    uint32_t caller_sz = 0;
    guest_read_u32(uc, ddsd_va, &caller_sz);
    uint32_t out_sz = (caller_sz == 108u || caller_sz == 124u) ? caller_sz : 124u;
    uint8_t buf[124];
    memset(buf, 0, sizeof(buf));
    uint32_t flags = 0x0000100Fu; /* CAPS|HEIGHT|WIDTH|PITCH|PIXELFORMAT */
    if (pixels_va) flags |= 0x00000004u; /* DDSD_LPSURFACE? pitch+width+height+caps+pf */
    uint32_t caps = is_primary ? 0x00000200u : 0x00000040u;

    memcpy(buf + 0x00, &out_sz, 4);
    memcpy(buf + 0x04, &flags, 4);
    memcpy(buf + 0x08, &h, 4);
    memcpy(buf + 0x0C, &w, 4);
    memcpy(buf + 0x10, &pitch, 4);
    memcpy(buf + 0x24, &pixels_va, 4);
    uint32_t pf[8] = {32u, 0x40u, 0u, 32u, 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u};
    memcpy(buf + 0x48, pf, sizeof(pf));
    memcpy(buf + 0x68, &caps, 4);
    uc_mem_write(uc, ddsd_va, buf, out_sz);
}

static uint32_t sh_DirectDrawCreate(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    s->stats.winmain_reached = 1;
    s->stats.ddraw_initialized = 1;
    if (a[1]) guest_write_u32(s->uc, a[1], g_dd1_com_obj_va);
    ZC_LOGI(TAG, "DirectDrawCreate -> IDirectDraw* @ 0x%08x", g_dd1_com_obj_va);
    return 0;
}

static uint32_t sh_DirectDrawCreateEx(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    s->stats.winmain_reached = 1;
    s->stats.ddraw_initialized = 1;
    if (a[1]) guest_write_u32(s->uc, a[1], s->dd_com_obj_va);
    ZC_LOGI(TAG, "DirectDrawCreateEx -> IDirectDraw7* @ 0x%08x", s->dd_com_obj_va);
    return 0;
}

static uint32_t sh_DDraw_QueryInterface(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    static const uint8_t kIID_IDirectDraw[16]  = {0x80,0xdb,0x14,0x6c, 0x33,0xa7, 0xce,0x11, 0xa5,0x21, 0x00,0x20,0xaf,0x0b,0xe5,0x60};
    static const uint8_t kIID_IDirectDraw2[16] = {0xc0,0x5e,0x6c,0xb3, 0x60,0x35, 0xce,0x11, 0xa5,0x21, 0x00,0x20,0xaf,0x0b,0xe5,0x60};
    static const uint8_t kIID_IDirectDraw7[16] = {0xc0,0x5e,0xe6,0x15, 0x9c,0x3b, 0xd2,0x11, 0xb9,0x2f, 0x00,0x60,0x97,0x97,0xea,0x5b};

    uint8_t guid[16] = {0};
    if (a[1]) uc_mem_read(s->uc, a[1], guid, 16);

    if (memcmp(guid, kIID_IDirectDraw, 16) == 0 || memcmp(guid, kIID_IDirectDraw2, 16) == 0) {
        if (a[2]) guest_write_u32(s->uc, a[2], g_dd1_com_obj_va);
        return 0;
    }
    if (memcmp(guid, kIID_IDirectDraw7, 16) == 0) {
        if (a[2]) guest_write_u32(s->uc, a[2], s->dd_com_obj_va);
        return 0;
    }
    /* Reject IDirect3D* / unknown interfaces so Zuma stays on 2D software pipeline */
    if (a[2]) guest_write_u32(s->uc, a[2], 0);
    return 0x80005002u; /* E_NOINTERFACE */
}

static uint32_t sh_DDraw_CreateClipper(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[2]) guest_write_u32(s->uc, a[2], s->dd_clip_obj_va);
    return 0;
}

static uint32_t sh_DDraw_CreateSurface(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t ddsd_va = a[1];
    uint32_t flags = 0, w = 0, h = 0, bb_cnt = 0, caps = 0;
    if (ddsd_va) {
        guest_read_u32(s->uc, ddsd_va + 0x04u, &flags);
        if (flags & 0x02u) guest_read_u32(s->uc, ddsd_va + 0x08u, &h);
        if (flags & 0x04u) guest_read_u32(s->uc, ddsd_va + 0x0Cu, &w);
        if (flags & 0x20u) guest_read_u32(s->uc, ddsd_va + 0x14u, &bb_cnt);
        if (flags & 0x01u) guest_read_u32(s->uc, ddsd_va + 0x68u, &caps);
    }
    int is_prim = (caps & 0x00000200u) ? 1 : 0; /* DDSCAPS_PRIMARYSURFACE */
    int is_3d = (caps & 0x00002000u) ? 1 : 0;   /* DDSCAPS_3DDEVICE */
    if (is_3d) {
        if (a[2]) guest_write_u32(s->uc, a[2], 0);
        return 0x887600D4u; /* DDERR_INVALIDCAPS: disable 3D surface */
    }
    uint32_t surf_idx = 0;
    ZcDdSurface *sf = alloc_dd_surface(s, w, h, is_prim, 0, &surf_idx);
    if (!sf) return 0x8007000Eu;
    if (is_prim && bb_cnt > 0) {
        uint32_t bb_idx = 0;
        if (alloc_dd_surface(s, sf->width, sf->height, 0, 1, &bb_idx)) {
            sf->attached_idx = bb_idx;
        }
    }
    if (a[2]) guest_write_u32(s->uc, a[2], sf->obj_va);
    ZC_LOGI(TAG, "IDirectDraw::CreateSurface(%ux%u, primary=%d, bb=%u) -> 0x%08x",
            sf->width, sf->height, is_prim, bb_cnt, sf->obj_va);
    return 0;
}

static uint32_t sh_DDraw_GetCaps(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t p_hal = a[1];
    uint32_t p_hel = a[2];
    if (p_hal) {
        uint32_t sz = 0;
        guest_read_u32(s->uc, p_hal, &sz);
        if (sz > 1024u) sz = 380u;
        if (sz >= 12u) {
            uint8_t *z = (uint8_t *)calloc(1, sz);
            if (z) {
                memcpy(z, &sz, 4);
                uint32_t vmem = 64u * 1024u * 1024u;
                if (sz >= 0x4Cu) {
                    memcpy(z + 0x44u, &vmem, 4);
                    memcpy(z + 0x48u, &vmem, 4);
                }
                uc_mem_write(s->uc, p_hal, z, sz);
                free(z);
            }
        }
    }
    if (p_hel) {
        uint32_t sz = 0;
        guest_read_u32(s->uc, p_hel, &sz);
        if (sz > 0 && sz <= 1024u) {
            uint8_t *z = (uint8_t *)calloc(1, sz);
            if (z) {
                memcpy(z, &sz, 4);
                uc_mem_write(s->uc, p_hel, z, sz);
                free(z);
            }
        }
    }
    return 0;
}

static uint32_t sh_DDraw_GetDisplayMode(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[1]) return 0x80070057u;
    uint32_t w = s->mode_w ? s->mode_w : 640u;
    uint32_t h = s->mode_h ? s->mode_h : 480u;
    write_ddsurfacedesc(s->uc, a[1], w, h, w * 4u, 0, 1);
    return 0;
}

static uint32_t sh_DDraw_SetDisplayMode(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[1] > 0 && a[2] > 0 && a[1] <= 2048 && a[2] <= 2048) {
        s->mode_w = a[1];
        s->mode_h = a[2];
        s->mode_bpp = a[3] ? a[3] : 32u;
        resize_host_framebuffer(s, s->mode_w, s->mode_h);
    }
    ZC_LOGI(TAG, "IDirectDraw::SetDisplayMode(%ux%ux%u)", s->mode_w, s->mode_h, s->mode_bpp);
    return 0;
}

static uint32_t sh_DDraw_GetAvailableVidMem(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t v = 64u * 1024u * 1024u;
    if (a[2]) guest_write_u32(s->uc, a[2], v);
    if (a[3]) guest_write_u32(s->uc, a[3], v);
    return 0;
}

static uint32_t sh_DDraw_GetGDISurface(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t obj = 0;
    if (s->primary_surf_idx < ZC_MAX_DD_SURFACES && s->surfaces[s->primary_surf_idx].in_use) {
        obj = s->surfaces[s->primary_surf_idx].obj_va;
    }
    if (a[1]) guest_write_u32(s->uc, a[1], obj);
    return obj ? 0u : 0x8876021Bu;
}

/* ---- IDirectDrawSurface7 ---- */
static uint32_t sh_DDSurf_QueryInterface(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    static const uint8_t kIID_Surf[16]  = {0x81,0xdb,0x14,0x6c, 0x33,0xa7, 0xce,0x11, 0xa5,0x21, 0x00,0x20,0xaf,0x0b,0xe5,0x60};
    static const uint8_t kIID_Surf7[16] = {0x80,0x5a,0x67,0x06, 0x9b,0x3b, 0xd2,0x11, 0xb9,0x2f, 0x00,0x60,0x97,0x97,0xea,0x5b};
    uint8_t guid[16] = {0};
    if (a[1]) uc_mem_read(s->uc, a[1], guid, 16);
    if (memcmp(guid, kIID_Surf, 16) == 0 || memcmp(guid, kIID_Surf7, 16) == 0) {
        if (a[2]) guest_write_u32(s->uc, a[2], a[0]);
        return 0;
    }
    if (a[2]) guest_write_u32(s->uc, a[2], 0);
    return 0x80005002u;
}

static uint32_t sh_DDSurf_Lock(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (!sf || !a[2]) return 0x80070057u;
    sf->locked = 1;
    write_ddsurfacedesc(s->uc, a[2], sf->width, sf->height, sf->pitch, sf->pixels_va, sf->is_primary);
    return 0;
}

static uint32_t sh_DDSurf_Unlock(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (sf) {
        sf->locked = 0;
        if (sf->is_primary || sf->is_backbuffer) {
            present_guest_surface(s, sf);
        }
    }
    return 0;
}

static uint32_t sh_DDSurf_Blt(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcDdSurface *dst = find_surface_by_obj(s, a[0]);
    if (!dst) return 0;

    int32_t dx0 = 0, dy0 = 0, dx1 = (int32_t)dst->width, dy1 = (int32_t)dst->height;
    if (a[1]) {
        int32_t rc[4] = {0};
        uc_mem_read(s->uc, a[1], rc, sizeof(rc));
        dx0 = rc[0]; dy0 = rc[1]; dx1 = rc[2]; dy1 = rc[3];
    }
    if (dx0 < 0) dx0 = 0;
    if (dy0 < 0) dy0 = 0;
    if (dx1 > (int32_t)dst->width) dx1 = (int32_t)dst->width;
    if (dy1 > (int32_t)dst->height) dy1 = (int32_t)dst->height;
    if (dx1 <= dx0 || dy1 <= dy0) return 0;

    uint32_t dw_flags = a[4];
    ZcDdSurface *src = a[2] ? find_surface_by_obj(s, a[2]) : NULL;

    if ((dw_flags & 0x04000000u) && a[5]) { /* DDBLT_COLORFILL */
        uint32_t fill = 0;
        guest_read_u32(s->uc, a[5] + 0x54u, &fill);
        uint32_t span = (uint32_t)(dx1 - dx0);
        uint32_t *line = (uint32_t *)malloc(span * 4u);
        if (line) {
            for (uint32_t x = 0; x < span; ++x) line[x] = fill;
            for (int32_t y = dy0; y < dy1; ++y) {
                uc_mem_write(s->uc, dst->pixels_va + (uint32_t)y * dst->pitch + (uint32_t)dx0 * 4u,
                             line, span * 4u);
            }
            free(line);
        }
    } else if (src && src->pixels_va) {
        int32_t sx0 = 0, sy0 = 0, sx1 = (int32_t)src->width, sy1 = (int32_t)src->height;
        if (a[3]) {
            int32_t rc[4] = {0};
            uc_mem_read(s->uc, a[3], rc, sizeof(rc));
            sx0 = rc[0]; sy0 = rc[1]; sx1 = rc[2]; sy1 = rc[3];
        }
        if (sx0 < 0) sx0 = 0;
        if (sy0 < 0) sy0 = 0;
        if (sx1 > (int32_t)src->width) sx1 = (int32_t)src->width;
        if (sy1 > (int32_t)src->height) sy1 = (int32_t)src->height;

        int32_t src_w = sx1 - sx0;
        int32_t src_h = sy1 - sy0;
        int32_t dst_w = dx1 - dx0;
        int32_t dst_h = dy1 - dy0;
        if (src_w > 0 && src_h > 0 && dst_w > 0 && dst_h > 0) {
            int use_ckey = (dw_flags & 0x00008000u) ? 1 : 0; /* DDBLT_KEYSRC */
            uint32_t ckey = src->color_key & 0x00FFFFFFu;
            uint32_t *srow = (uint32_t *)malloc((size_t)src_w * 4u);
            uint32_t *drow = (uint32_t *)malloc((size_t)dst_w * 4u);
            if (srow && drow) {
                if (dst_w == src_w && dst_h == src_h && !use_ckey) {
                    for (int32_t y = 0; y < dst_h; ++y) {
                        uc_mem_read(s->uc, src->pixels_va + (uint32_t)(sy0 + y) * src->pitch + (uint32_t)sx0 * 4u,
                                    srow, (size_t)dst_w * 4u);
                        uc_mem_write(s->uc, dst->pixels_va + (uint32_t)(dy0 + y) * dst->pitch + (uint32_t)dx0 * 4u,
                                     srow, (size_t)dst_w * 4u);
                    }
                } else {
                    for (int32_t y = 0; y < dst_h; ++y) {
                        int32_t sy = sy0 + (int32_t)(((int64_t)y * src_h) / dst_h);
                        uint32_t saddr = src->pixels_va + (uint32_t)sy * src->pitch + (uint32_t)sx0 * 4u;
                        uint32_t daddr = dst->pixels_va + (uint32_t)(dy0 + y) * dst->pitch + (uint32_t)dx0 * 4u;
                        uc_mem_read(s->uc, saddr, srow, (size_t)src_w * 4u);
                        if (use_ckey) {
                            uc_mem_read(s->uc, daddr, drow, (size_t)dst_w * 4u);
                        }
                        for (int32_t x = 0; x < dst_w; ++x) {
                            int32_t sx = (dst_w == src_w) ? x : (int32_t)(((int64_t)x * src_w) / dst_w);
                            uint32_t px = srow[sx];
                            if (!use_ckey || (px & 0x00FFFFFFu) != ckey) {
                                drow[x] = px;
                            }
                        }
                        uc_mem_write(s->uc, daddr, drow, (size_t)dst_w * 4u);
                    }
                }
            }
            free(srow);
            free(drow);
        }
    }

    if (dst->is_primary || dst->is_backbuffer) {
        present_guest_surface(s, dst);
    }
    return 0;
}

static uint32_t sh_DDSurf_BltFast(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcDdSurface *dst = find_surface_by_obj(s, a[0]);
    ZcDdSurface *src = a[3] ? find_surface_by_obj(s, a[3]) : NULL;
    if (!dst || !dst->pixels_va || !src || !src->pixels_va) return 0;

    int32_t dx = (int32_t)a[1];
    int32_t dy = (int32_t)a[2];
    int32_t sx0 = 0, sy0 = 0, sx1 = (int32_t)src->width, sy1 = (int32_t)src->height;
    if (a[4]) {
        int32_t rc[4] = {0};
        uc_mem_read(s->uc, a[4], rc, sizeof(rc));
        sx0 = rc[0]; sy0 = rc[1]; sx1 = rc[2]; sy1 = rc[3];
    }
    if (sx0 < 0) { dx -= sx0; sx0 = 0; }
    if (sy0 < 0) { dy -= sy0; sy0 = 0; }
    if (sx1 > (int32_t)src->width) sx1 = (int32_t)src->width;
    if (sy1 > (int32_t)src->height) sy1 = (int32_t)src->height;
    if (dx < 0) { sx0 -= dx; dx = 0; }
    if (dy < 0) { sy0 -= dy; dy = 0; }

    int32_t copy_w = sx1 - sx0;
    int32_t copy_h = sy1 - sy0;
    if (dx + copy_w > (int32_t)dst->width) copy_w = (int32_t)dst->width - dx;
    if (dy + copy_h > (int32_t)dst->height) copy_h = (int32_t)dst->height - dy;

    if (copy_w > 0 && copy_h > 0) {
        int use_ckey = (a[5] & 0x10u) ? 1 : 0; /* DDBLTFAST_SRCCOLORKEY */
        uint32_t ckey = src->color_key & 0x00FFFFFFu;
        uint32_t *srow = (uint32_t *)malloc((size_t)copy_w * 4u);
        uint32_t *drow = use_ckey ? (uint32_t *)malloc((size_t)copy_w * 4u) : NULL;
        if (srow) {
            for (int32_t y = 0; y < copy_h; ++y) {
                uint32_t saddr = src->pixels_va + (uint32_t)(sy0 + y) * src->pitch + (uint32_t)sx0 * 4u;
                uint32_t daddr = dst->pixels_va + (uint32_t)(dy + y) * dst->pitch + (uint32_t)dx * 4u;
                uc_mem_read(s->uc, saddr, srow, (size_t)copy_w * 4u);
                if (use_ckey && drow) {
                    uc_mem_read(s->uc, daddr, drow, (size_t)copy_w * 4u);
                    for (int32_t x = 0; x < copy_w; ++x) {
                        if ((srow[x] & 0x00FFFFFFu) != ckey) drow[x] = srow[x];
                    }
                    uc_mem_write(s->uc, daddr, drow, (size_t)copy_w * 4u);
                } else {
                    uc_mem_write(s->uc, daddr, srow, (size_t)copy_w * 4u);
                }
            }
            free(srow);
            free(drow);
        }
    }

    if (dst->is_primary || dst->is_backbuffer) {
        present_guest_surface(s, dst);
    }
    return 0;
}

static uint32_t sh_DDSurf_Flip(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (sf && sf->attached_idx < ZC_MAX_DD_SURFACES && s->surfaces[sf->attached_idx].in_use) {
        present_guest_surface(s, &s->surfaces[sf->attached_idx]);
    } else if (sf) {
        present_guest_surface(s, sf);
    }
    return 0;
}

static uint32_t sh_DDSurf_GetAttachedSurface(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (!sf || !a[2]) return 0x80070057u;
    if (sf->attached_idx >= ZC_MAX_DD_SURFACES || !s->surfaces[sf->attached_idx].in_use) {
        uint32_t bb_idx = 0;
        if (!alloc_dd_surface(s, sf->width, sf->height, 0, 1, &bb_idx)) return 0x8007000Eu;
        sf->attached_idx = bb_idx;
    }
    guest_write_u32(s->uc, a[2], s->surfaces[sf->attached_idx].obj_va);
    return 0;
}

static uint32_t sh_DDSurf_GetSurfaceDesc(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (!sf || !a[1]) return 0x80070057u;
    write_ddsurfacedesc(s->uc, a[1], sf->width, sf->height, sf->pitch, sf->pixels_va, sf->is_primary);
    return 0;
}

static uint32_t sh_DDSurf_GetPixelFormat(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (!a[1]) return 0x80070057u;
    write_ddpixelformat(s->uc, a[1]);
    return 0;
}

static uint32_t sh_DDSurf_GetCaps(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (a[1]) {
        uint32_t caps = (sf && sf->is_primary) ? 0x200u : 0x40u;
        guest_write_u32(s->uc, a[1], caps);
    }
    return 0;
}

static uint32_t sh_DDSurf_SetColorKey(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    ZcDdSurface *sf = find_surface_by_obj(s, a[0]);
    if (sf && a[2]) guest_read_u32(s->uc, a[2], &sf->color_key);
    return 0;
}

static uint32_t sh_DDSurf_GetDC(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[1]) guest_write_u32(s->uc, a[1], 0xDC000001u);
    return 0;
}

/* ---- DirectSound ---- */
static uint32_t sh_DirectSoundCreate(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[1]) guest_write_u32(s->uc, a[1], s->ds_com_obj_va);
    ZC_LOGI(TAG, "DirectSoundCreate -> IDirectSound* @ 0x%08x", s->ds_com_obj_va);
    return 0;
}

static uint32_t sh_DSound_CreateSoundBuffer(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[2]) guest_write_u32(s->uc, a[2], s->ds_buf_obj_va);
    return 0;
}

static uint32_t sh_DSBuf_GetStatus(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    if (a[1]) guest_write_u32(s->uc, a[1], 0);
    return 0;
}

static uint32_t sh_DSBuf_Lock(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t bytes = a[2] ? a[2] : 4096u;
    uint32_t buf = zc_win32_guest_alloc(s, bytes > 65536u ? 65536u : bytes);
    if (a[3]) guest_write_u32(s->uc, a[3], buf);
    if (a[4]) guest_write_u32(s->uc, a[4], bytes);
    if (a[5]) guest_write_u32(s->uc, a[5], 0);
    if (a[6]) guest_write_u32(s->uc, a[6], 0);
    return 0;
}

/* ---- BASS Audio Bridge ---- */
static uint32_t sh_BASS_Init(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    s->stats.bass_initialized = 1;
    ZC_LOGI(TAG, "BASS_Init(dev=%d, freq=%u, flags=0x%x)", (int32_t)a[0], a[1], a[2]);
    return 1;
}

static uint32_t sh_BASS_Free(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    g_bass_playing = 0;
    if (s->audio_cb.on_music_stop) s->audio_cb.on_music_stop(s->audio_cb.user_data);
    return 1;
}

static uint32_t sh_BASS_MusicLoad(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)r;
    uint32_t mem = a[0];
    if (mem == 0 && a[1]) {
        char path[512];
        guest_read_cstr(s->uc, a[1], path, sizeof(path));
        const char *rel = strip_win_drive_prefix(path);
        char abs_path[1024];
        if (zc_vfs_resolve_file(s->game_root, rel, abs_path, sizeof(abs_path))) {
            ZC_LOGI(TAG, "BASS_MusicLoad(\"%s\") -> \"%s\"", path, abs_path);
            if (s->audio_cb.on_music_load) {
                s->audio_cb.on_music_load(abs_path, s->audio_cb.user_data);
            }
            return 0x5001u;
        }
        ZC_LOGW(TAG, "BASS_MusicLoad(\"%s\") not found in %s", path, s->game_root);
    }
    return 0x5001u;
}

static uint32_t sh_BASS_MusicPlay(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    g_bass_playing = 1;
    if (s->audio_cb.on_music_play) s->audio_cb.on_music_play(s->audio_cb.user_data);
    return 1;
}

static uint32_t sh_BASS_ChannelStop(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)a; (void)r;
    g_bass_playing = 0;
    if (s->audio_cb.on_music_stop) s->audio_cb.on_music_stop(s->audio_cb.user_data);
    return 1;
}

static uint32_t sh_BASS_ChannelIsActive(ZcWin32Shim *s, const uint32_t *a, uint32_t r) {
    (void)s; (void)a; (void)r;
    return g_bass_playing ? 1u : 0u;
}

/* =========================================================================
 * Build Full COM Vtables
 * ========================================================================= */

static void init_com_objects(ZcWin32Shim *shim) {
    /* IDirectDraw7 (28 slots) */
    static const uint16_t dd7_args[28] = {
        3,1,1,1, 4,5,4,3, 5,5,1,3, 2,3,2,2, 2,2,2,1, 3,6,3,4, 2,1,2,3
    };
    uint32_t dd7_vt[28];
    for (int i = 0; i < 28; ++i) {
        char mname[48];
        snprintf(mname, sizeof(mname), "IDirectDraw7::Method%d", i);
        ZcShimFn fn = sh_ReturnZero;
        if (i == 0) fn = sh_DDraw_QueryInterface;
        else if (i == 1) fn = sh_ReturnOne;
        else if (i == 4) fn = sh_DDraw_CreateClipper;
        else if (i == 6) fn = sh_DDraw_CreateSurface;
        else if (i == 11) fn = sh_DDraw_GetCaps;
        else if (i == 12) fn = sh_DDraw_GetDisplayMode;
        else if (i == 14) fn = sh_DDraw_GetGDISurface;
        else if (i == 21) fn = sh_DDraw_SetDisplayMode;
        else if (i == 23) fn = sh_DDraw_GetAvailableVidMem;
        dd7_vt[i] = register_stub(shim, "DDRAW7_COM", mname, 0, dd7_args[i], fn);
    }
    shim->dd_vt_va = guest_write_static_bytes(shim, dd7_vt, sizeof(dd7_vt));
    shim->dd_com_obj_va = guest_write_static_bytes(shim, &shim->dd_vt_va, 4);

    /* IDirectDraw v1 (24 slots, SetDisplayMode takes 4 args instead of 6) */
    static const uint16_t dd1_args[24] = {
        3,1,1,1, 4,5,4,3, 5,5,1,3, 2,3,2,2, 2,2,2,1, 3,4,3,4
    };
    uint32_t dd1_vt[24];
    for (int i = 0; i < 24; ++i) {
        char mname[48];
        snprintf(mname, sizeof(mname), "IDirectDraw1::Method%d", i);
        ZcShimFn fn = sh_ReturnZero;
        if (i == 0) fn = sh_DDraw_QueryInterface;
        else if (i == 1) fn = sh_ReturnOne;
        else if (i == 4) fn = sh_DDraw_CreateClipper;
        else if (i == 6) fn = sh_DDraw_CreateSurface;
        else if (i == 11) fn = sh_DDraw_GetCaps;
        else if (i == 12) fn = sh_DDraw_GetDisplayMode;
        else if (i == 14) fn = sh_DDraw_GetGDISurface;
        else if (i == 21) fn = sh_DDraw_SetDisplayMode;
        else if (i == 23) fn = sh_DDraw_GetAvailableVidMem;
        dd1_vt[i] = register_stub(shim, "DDRAW1_COM", mname, 0, dd1_args[i], fn);
    }
    uint32_t dd1_vt_va = guest_write_static_bytes(shim, dd1_vt, sizeof(dd1_vt));
    g_dd1_com_obj_va = guest_write_static_bytes(shim, &dd1_vt_va, 4);

    /* IDirectDrawClipper (9 slots) */
    static const uint16_t clip_args[9] = {3,1,1, 4,2,3, 2,3,3};
    uint32_t clip_vt[9];
    for (int i = 0; i < 9; ++i) {
        char mname[48];
        snprintf(mname, sizeof(mname), "IDirectDrawClipper::Method%d", i);
        clip_vt[i] = register_stub(shim, "DDRAW_CLIP", mname, 0, clip_args[i],
                                   (i == 1) ? sh_ReturnOne : sh_ReturnZero);
    }
    uint32_t clip_vt_va = guest_write_static_bytes(shim, clip_vt, sizeof(clip_vt));
    shim->dd_clip_obj_va = guest_write_static_bytes(shim, &clip_vt_va, 4);

    /* IDirectDrawSurface7 (49 slots) */
    static const uint16_t surf_args[49] = {
        3,1,1,2, 2,6,4,6, 3,3,4,3, 3,2,2,2, 3,2,2,3, 2,2,2,3,
        1,5,2,1, 2,3,3,2, 2,6,2,3, 2,2,2,3, 3,2,2,2, 2,2,2,2, 2
    };
    uint32_t surf_vt[49];
    for (int i = 0; i < 49; ++i) {
        char mname[48];
        snprintf(mname, sizeof(mname), "IDirectDrawSurface7::Method%d", i);
        ZcShimFn fn = sh_ReturnZero;
        if (i == 0) fn = sh_DDSurf_QueryInterface;
        else if (i == 1) fn = sh_ReturnOne;
        else if (i == 5) fn = sh_DDSurf_Blt;
        else if (i == 7) fn = sh_DDSurf_BltFast;
        else if (i == 11) fn = sh_DDSurf_Flip;
        else if (i == 12) fn = sh_DDSurf_GetAttachedSurface;
        else if (i == 14) fn = sh_DDSurf_GetCaps;
        else if (i == 17) fn = sh_DDSurf_GetDC;
        else if (i == 21) fn = sh_DDSurf_GetPixelFormat;
        else if (i == 22) fn = sh_DDSurf_GetSurfaceDesc;
        else if (i == 25) fn = sh_DDSurf_Lock;
        else if (i == 29) fn = sh_DDSurf_SetColorKey;
        else if (i == 32) fn = sh_DDSurf_Unlock;
        surf_vt[i] = register_stub(shim, "DDRAW_SURF", mname, 0, surf_args[i], fn);
    }
    shim->dd_surf_vt_va = guest_write_static_bytes(shim, surf_vt, sizeof(surf_vt));

    /* IDirectSound (11 slots) */
    static const uint16_t ds_args[11] = {3,1,1,4, 2,3,3,1, 2,2,2};
    uint32_t ds_vt[11];
    for (int i = 0; i < 11; ++i) {
        char mname[48];
        snprintf(mname, sizeof(mname), "IDirectSound::Method%d", i);
        ZcShimFn fn = (i == 1) ? sh_ReturnOne
                    : (i == 3 || i == 5) ? sh_DSound_CreateSoundBuffer
                    : sh_ReturnZero;
        ds_vt[i] = register_stub(shim, "DSOUND_COM", mname, 0, ds_args[i], fn);
    }
    uint32_t ds_vt_va = guest_write_static_bytes(shim, ds_vt, sizeof(ds_vt));
    shim->ds_com_obj_va = guest_write_static_bytes(shim, &ds_vt_va, 4);

    /* IDirectSoundBuffer (21 slots) */
    static const uint16_t dsb_args[21] = {
        3,1,1,2, 3,4,2,2, 2,2,3,8, 4,2,2,2, 2,2,1,5, 1
    };
    uint32_t dsb_vt[21];
    for (int i = 0; i < 21; ++i) {
        char mname[48];
        snprintf(mname, sizeof(mname), "IDirectSoundBuffer::Method%d", i);
        ZcShimFn fn = (i == 1) ? sh_ReturnOne
                    : (i == 9) ? sh_DSBuf_GetStatus
                    : (i == 11) ? sh_DSBuf_Lock
                    : sh_ReturnZero;
        dsb_vt[i] = register_stub(shim, "DSOUND_BUF", mname, 0, dsb_args[i], fn);
    }
    uint32_t dsb_vt_va = guest_write_static_bytes(shim, dsb_vt, sizeof(dsb_vt));
    shim->ds_buf_obj_va = guest_write_static_bytes(shim, &dsb_vt_va, 4);
}

static void register_known_apis(ZcWin32Shim *shim) {
    /* KERNEL32.DLL */
    register_stub(shim, "KERNEL32.DLL", "GetVersion", 0, 0, sh_GetVersion);
    register_stub(shim, "KERNEL32.DLL", "GetVersionExA", 0, 1, sh_GetVersionExA);
    register_stub(shim, "KERNEL32.DLL", "GetModuleHandleA", 0, 1, sh_GetModuleHandleA);
    register_stub(shim, "KERNEL32.DLL", "GetModuleFileNameA", 0, 3, sh_GetModuleFileNameA);
    register_stub(shim, "KERNEL32.DLL", "LoadLibraryA", 0, 0, sh_LoadLibraryA);
    register_stub(shim, "KERNEL32.DLL", "FreeLibrary", 0, 1, sh_FreeLibrary);
    register_stub(shim, "KERNEL32.DLL", "GetProcAddress", 0, 2, sh_GetProcAddress);
    register_stub(shim, "KERNEL32.DLL", "GetCommandLineA", 0, 0, sh_GetCommandLineA);
    register_stub(shim, "KERNEL32.DLL", "GetStartupInfoA", 0, 1, sh_GetStartupInfoA);
    register_stub(shim, "KERNEL32.DLL", "GetEnvironmentStrings", 0, 0, sh_GetEnvironmentStrings);
    register_stub(shim, "KERNEL32.DLL", "GetEnvironmentStringsW", 0, 0, sh_GetEnvironmentStringsW);
    register_stub(shim, "KERNEL32.DLL", "FreeEnvironmentStringsA", 0, 1, sh_FreeEnvironmentStrings);
    register_stub(shim, "KERNEL32.DLL", "FreeEnvironmentStringsW", 0, 1, sh_FreeEnvironmentStrings);
    register_stub(shim, "KERNEL32.DLL", "HeapCreate", 0, 3, sh_HeapCreate);
    register_stub(shim, "KERNEL32.DLL", "HeapDestroy", 0, 1, sh_HeapDestroy);
    register_stub(shim, "KERNEL32.DLL", "GetProcessHeap", 0, 0, sh_GetProcessHeap);
    register_stub(shim, "KERNEL32.DLL", "HeapAlloc", 0, 3, sh_HeapAlloc);
    register_stub(shim, "KERNEL32.DLL", "HeapReAlloc", 0, 4, sh_HeapReAlloc);
    register_stub(shim, "KERNEL32.DLL", "HeapFree", 0, 3, sh_HeapFree);
    register_stub(shim, "KERNEL32.DLL", "HeapSize", 0, 3, sh_HeapSize);
    register_stub(shim, "KERNEL32.DLL", "VirtualAlloc", 0, 4, sh_VirtualAlloc);
    register_stub(shim, "KERNEL32.DLL", "VirtualFree", 0, 3, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "GlobalAlloc", 0, 2, sh_GlobalAlloc);
    register_stub(shim, "KERNEL32.DLL", "GlobalFree", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "GlobalLock", 0, 1, sh_GlobalLock);
    register_stub(shim, "KERNEL32.DLL", "GlobalUnlock", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "LocalAlloc", 0, 2, sh_GlobalAlloc);
    register_stub(shim, "KERNEL32.DLL", "LocalFree", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "GetStdHandle", 0, 1, sh_GetStdHandle);
    register_stub(shim, "KERNEL32.DLL", "SetHandleCount", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "GetFileType", 0, 1, sh_GetFileType);
    register_stub(shim, "KERNEL32.DLL", "TlsAlloc", 0, 0, sh_TlsAlloc);
    register_stub(shim, "KERNEL32.DLL", "TlsFree", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "TlsGetValue", 0, 1, sh_TlsGetValue);
    register_stub(shim, "KERNEL32.DLL", "TlsSetValue", 0, 2, sh_TlsSetValue);
    register_stub(shim, "KERNEL32.DLL", "GetLastError", 0, 0, sh_GetLastError);
    register_stub(shim, "KERNEL32.DLL", "SetLastError", 0, 1, sh_SetLastError);
    register_stub(shim, "KERNEL32.DLL", "InitializeCriticalSection", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "DeleteCriticalSection", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "EnterCriticalSection", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "LeaveCriticalSection", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "InterlockedIncrement", 0, 1, sh_InterlockedIncrement);
    register_stub(shim, "KERNEL32.DLL", "InterlockedDecrement", 0, 1, sh_InterlockedDecrement);
    register_stub(shim, "KERNEL32.DLL", "InterlockedExchange", 0, 2, sh_InterlockedExchange);
    register_stub(shim, "KERNEL32.DLL", "GetACP", 0, 0, sh_GetACP);
    register_stub(shim, "KERNEL32.DLL", "GetOEMCP", 0, 0, sh_GetOEMCP);
    register_stub(shim, "KERNEL32.DLL", "GetCPInfo", 0, 2, sh_GetCPInfo);
    register_stub(shim, "KERNEL32.DLL", "IsValidCodePage", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "GetStringTypeA", 0, 5, sh_GetStringTypeA);
    register_stub(shim, "KERNEL32.DLL", "GetStringTypeW", 0, 4, sh_GetStringTypeW);
    register_stub(shim, "KERNEL32.DLL", "MultiByteToWideChar", 0, 6, sh_MultiByteToWideChar);
    register_stub(shim, "KERNEL32.DLL", "WideCharToMultiByte", 0, 8, sh_WideCharToMultiByte);
    register_stub(shim, "KERNEL32.DLL", "LCMapStringA", 0, 6, sh_LCMapStringA);
    register_stub(shim, "KERNEL32.DLL", "LCMapStringW", 0, 6, sh_LCMapStringW);
    register_stub(shim, "KERNEL32.DLL", "GetLocaleInfoA", 0, 4, sh_GetLocaleInfoA);
    register_stub(shim, "KERNEL32.DLL", "GetLocaleInfoW", 0, 4, sh_GetLocaleInfoW);
    register_stub(shim, "KERNEL32.DLL", "GetCurrentProcess", 0, 0, sh_GetCurrentProcess);
    register_stub(shim, "KERNEL32.DLL", "GetCurrentProcessId", 0, 0, sh_GetCurrentProcessId);
    register_stub(shim, "KERNEL32.DLL", "GetCurrentThread", 0, 0, sh_GetCurrentThread);
    register_stub(shim, "KERNEL32.DLL", "GetCurrentThreadId", 0, 0, sh_GetCurrentThreadId);
    register_stub(shim, "KERNEL32.DLL", "ExitProcess", 0, 1, sh_ExitProcess);
    register_stub(shim, "KERNEL32.DLL", "TerminateProcess", 0, 2, sh_ExitProcess);
    register_stub(shim, "KERNEL32.DLL", "GetTickCount", 0, 0, sh_GetTickCount);
    register_stub(shim, "KERNEL32.DLL", "QueryPerformanceFrequency", 0, 1, sh_QueryPerformanceFrequency);
    register_stub(shim, "KERNEL32.DLL", "QueryPerformanceCounter", 0, 1, sh_QueryPerformanceCounter);
    register_stub(shim, "KERNEL32.DLL", "Sleep", 0, 1, sh_Sleep);
    register_stub(shim, "KERNEL32.DLL", "GetSystemTimeAsFileTime", 0, 1, sh_GetSystemTimeAsFileTime);
    register_stub(shim, "KERNEL32.DLL", "GetLocalTime", 0, 1, sh_GetLocalTime);
    register_stub(shim, "KERNEL32.DLL", "GetSystemTime", 0, 1, sh_GetLocalTime);
    register_stub(shim, "KERNEL32.DLL", "SetUnhandledExceptionFilter", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "UnhandledExceptionFilter", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "SetErrorMode", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "OutputDebugStringA", 0, 1, sh_OutputDebugStringA);
    register_stub(shim, "KERNEL32.DLL", "CreateFileA", 0, 7, sh_CreateFileA);
    register_stub(shim, "KERNEL32.DLL", "GetFileAttributesA", 0, 1, sh_GetFileAttributesA);
    register_stub(shim, "KERNEL32.DLL", "GetFileSize", 0, 2, sh_GetFileSize);
    register_stub(shim, "KERNEL32.DLL", "SetFilePointer", 0, 4, sh_SetFilePointer);
    register_stub(shim, "KERNEL32.DLL", "ReadFile", 0, 5, sh_ReadFile);
    register_stub(shim, "KERNEL32.DLL", "WriteFile", 0, 5, sh_WriteFile);
    register_stub(shim, "KERNEL32.DLL", "FlushFileBuffers", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "CloseHandle", 0, 1, sh_CloseHandle);
    register_stub(shim, "KERNEL32.DLL", "GetCurrentDirectoryA", 0, 2, sh_GetCurrentDirectoryA);
    register_stub(shim, "KERNEL32.DLL", "SetCurrentDirectoryA", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "CreateDirectoryA", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "DeleteFileA", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "FindFirstFileA", 0, 2, sh_GetCurrentProcess);
    register_stub(shim, "KERNEL32.DLL", "FindNextFileA", 0, 2, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "FindClose", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "CreateEventA", 0, 4, sh_CreateEventA);
    register_stub(shim, "KERNEL32.DLL", "CreateMutexA", 0, 3, sh_HeapCreate);
    register_stub(shim, "KERNEL32.DLL", "SetEvent", 0, 1, sh_SetEvent);
    register_stub(shim, "KERNEL32.DLL", "ResetEvent", 0, 1, sh_ResetEvent);
    register_stub(shim, "KERNEL32.DLL", "WaitForSingleObject", 0, 2, sh_WaitForSingleObject);
    register_stub(shim, "KERNEL32.DLL", "ReleaseMutex", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "IsBadReadPtr", 0, 2, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "IsBadWritePtr", 0, 2, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "RtlUnwind", 0, 0, sh_RtlUnwind);
    register_stub(shim, "KERNEL32.DLL", "CreateThread", 0, 6, sh_CreateThread);
    register_stub(shim, "KERNEL32.DLL", "GetUserDefaultLCID", 0, 0, sh_GetACP);
    register_stub(shim, "KERNEL32.DLL", "IsProcessorFeaturePresent", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "GlobalMemoryStatus", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "SetFileAttributesA", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "FileTimeToLocalFileTime", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "FileTimeToSystemTime", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "CompareStringA", 0, 6, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "CompareStringW", 0, 6, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "GetTimeZoneInformation", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "DuplicateHandle", 0, 7, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "InitializeCriticalSectionAndSpinCount", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "SetThreadPriority", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "GetThreadPriority", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "MulDiv", 0, 3, sh_MulDiv);
    register_stub(shim, "KERNEL32.DLL", "GetWindowsDirectoryA", 0, 2, sh_GetWindowsDirectoryA);
    register_stub(shim, "KERNEL32.DLL", "VirtualQuery", 0, 3, sh_VirtualQuery);
    register_stub(shim, "KERNEL32.DLL", "VirtualProtect", 0, 4, sh_VirtualProtect);
    register_stub(shim, "KERNEL32.DLL", "GetSystemInfo", 0, 1, sh_GetSystemInfo);
    register_stub(shim, "KERNEL32.DLL", "GetFileTime", 0, 4, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "RaiseException", 0, 0, sh_RaiseException);
    register_stub(shim, "KERNEL32.DLL", "ExitThread", 0, 1, sh_ExitThread);
    register_stub(shim, "KERNEL32.DLL", "ResumeThread", 0, 1, sh_ResumeThread);
    register_stub(shim, "KERNEL32.DLL", "GetDriveTypeA", 0, 1, sh_GetFileType);
    register_stub(shim, "KERNEL32.DLL", "GetFullPathNameA", 0, 4, sh_GetFullPathNameA);
    register_stub(shim, "KERNEL32.DLL", "GetTimeFormatA", 0, 6, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "GetDateFormatA", 0, 6, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "EnumSystemLocalesA", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "IsValidLocale", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "IsBadCodePtr", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "SetStdHandle", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "SetEnvironmentVariableA", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "SetEndOfFile", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "RemoveDirectoryA", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "GetDiskFreeSpaceA", 0, 5, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "SetDllDirectoryA", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "lstrlenA", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "DisableThreadLibraryCalls", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "FlushInstructionCache", 0, 3, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "GetModuleHandleW", 0, 1, sh_GetModuleHandleW);
    register_stub(shim, "KERNEL32.DLL", "LoadLibraryW", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "IsDebuggerPresent", 0, 0, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "GetEnvironmentVariableA", 0, 3, sh_GetEnvironmentVariableA);
    register_stub(shim, "KERNEL32.DLL", "GetPrivateProfileIntA", 0, 4, sh_GetPrivateProfileIntA);
    register_stub(shim, "KERNEL32.DLL", "GetPrivateProfileStringA", 0, 6, sh_GetPrivateProfileStringA);
    register_stub(shim, "KERNEL32.DLL", "WritePrivateProfileStringA", 0, 4, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "CreateSemaphoreA", 0, 4, sh_HeapCreate);
    register_stub(shim, "KERNEL32.DLL", "ReleaseSemaphore", 0, 3, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "WaitForSingleObjectEx", 0, 3, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "WaitForMultipleObjects", 0, 4, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "TryEnterCriticalSection", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "InitializeCriticalSectionEx", 0, 3, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "AddVectoredExceptionHandler", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "RemoveVectoredExceptionHandler", 0, 1, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "SuspendThread", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "GetThreadContext", 0, 2, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "SetThreadContext", 0, 2, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "GetProcessAffinityMask", 0, 3, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "SetProcessAffinityMask", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "OpenProcess", 0, 3, sh_GetCurrentProcess);
    register_stub(shim, "KERNEL32.DLL", "GetHandleInformation", 0, 2, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "GetFileAttributesExA", 0, 3, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "CopyFileA", 0, 3, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "CompareFileTime", 0, 2, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "IsDBCSLeadByteEx", 0, 2, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "InitializeConditionVariable", 0, 1, sh_ReturnZero);
    register_stub(shim, "KERNEL32.DLL", "SleepConditionVariableCS", 0, 3, sh_ReturnOne);
    register_stub(shim, "KERNEL32.DLL", "WakeConditionVariable", 0, 1, sh_ReturnZero);

    /* MSVCRT.DLL (__cdecl => arg_count=0xFFFFu, except _initterm uses 0) */
    register_stub(shim, "MSVCRT.DLL", "_initterm", 0, 0, sh_msvcrt_initterm);
    register_stub(shim, "MSVCRT.DLL", "__setusermatherr", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "_amsg_exit", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "_lock", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "_unlock", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "_errno", 0, 0xFFFFu, sh_msvcrt_errno);
    register_stub(shim, "MSVCRT.DLL", "__p__iob", 0, 0xFFFFu, sh_msvcrt_piob);
    register_stub(shim, "MSVCRT.DLL", "__p___mb_cur_max", 0, 0xFFFFu, sh_msvcrt_pmbcur);
    register_stub(shim, "MSVCRT.DLL", "malloc", 0, 0xFFFFu, sh_msvcrt_malloc);
    register_stub(shim, "MSVCRT.DLL", "calloc", 0, 0xFFFFu, sh_msvcrt_calloc);
    register_stub(shim, "MSVCRT.DLL", "realloc", 0, 0xFFFFu, sh_msvcrt_realloc);
    register_stub(shim, "MSVCRT.DLL", "free", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "memcpy", 0, 0xFFFFu, sh_msvcrt_memcpy);
    register_stub(shim, "MSVCRT.DLL", "memmove", 0, 0xFFFFu, sh_msvcrt_memcpy);
    register_stub(shim, "MSVCRT.DLL", "memset", 0, 0xFFFFu, sh_msvcrt_memset);
    register_stub(shim, "MSVCRT.DLL", "memcmp", 0, 0xFFFFu, sh_msvcrt_memcmp);
    register_stub(shim, "MSVCRT.DLL", "strlen", 0, 0xFFFFu, sh_msvcrt_strlen);
    register_stub(shim, "MSVCRT.DLL", "strcmp", 0, 0xFFFFu, sh_msvcrt_strcmp);
    register_stub(shim, "MSVCRT.DLL", "_stricmp", 0, 0xFFFFu, sh_msvcrt_stricmp);
    register_stub(shim, "MSVCRT.DLL", "strncmp", 0, 0xFFFFu, sh_msvcrt_strncmp);
    register_stub(shim, "MSVCRT.DLL", "_strnicmp", 0, 0xFFFFu, sh_msvcrt_strnicmp);
    register_stub(shim, "MSVCRT.DLL", "strcpy", 0, 0xFFFFu, sh_msvcrt_strcpy);
    register_stub(shim, "MSVCRT.DLL", "strncpy", 0, 0xFFFFu, sh_msvcrt_strcpy);
    register_stub(shim, "MSVCRT.DLL", "_strdup", 0, 0xFFFFu, sh_msvcrt_strdup);
    register_stub(shim, "MSVCRT.DLL", "strchr", 0, 0xFFFFu, sh_msvcrt_strchr);
    register_stub(shim, "MSVCRT.DLL", "strrchr", 0, 0xFFFFu, sh_msvcrt_strrchr);
    register_stub(shim, "MSVCRT.DLL", "strstr", 0, 0xFFFFu, sh_msvcrt_strstr);
    register_stub(shim, "MSVCRT.DLL", "_snprintf", 0, 0xFFFFu, sh_msvcrt_snprintf);
    register_stub(shim, "MSVCRT.DLL", "_vsnprintf", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "printf", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "fprintf", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "vfprintf", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "fopen", 0, 0xFFFFu, sh_msvcrt_fopen);
    register_stub(shim, "MSVCRT.DLL", "fread", 0, 0xFFFFu, sh_msvcrt_fread);
    register_stub(shim, "MSVCRT.DLL", "fclose", 0, 0xFFFFu, sh_msvcrt_fclose);
    register_stub(shim, "MSVCRT.DLL", "fflush", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "fseek", 0, 0xFFFFu, sh_msvcrt_fseek);
    register_stub(shim, "MSVCRT.DLL", "ftell", 0, 0xFFFFu, sh_msvcrt_ftell);
    register_stub(shim, "MSVCRT.DLL", "atoi", 0, 0xFFFFu, sh_msvcrt_atoi);
    register_stub(shim, "MSVCRT.DLL", "tolower", 0, 0xFFFFu, sh_msvcrt_tolower);
    register_stub(shim, "MSVCRT.DLL", "isspace", 0, 0xFFFFu, sh_msvcrt_isspace);
    register_stub(shim, "MSVCRT.DLL", "isxdigit", 0, 0xFFFFu, sh_msvcrt_isxdigit);
    register_stub(shim, "MSVCRT.DLL", "strtol", 0, 0xFFFFu, sh_msvcrt_strtol);
    register_stub(shim, "MSVCRT.DLL", "strtoul", 0, 0xFFFFu, sh_msvcrt_strtoul);
    register_stub(shim, "MSVCRT.DLL", "_strtoi64", 0, 0xFFFFu, sh_msvcrt_strtol);
    register_stub(shim, "MSVCRT.DLL", "_strtoui64", 0, 0xFFFFu, sh_msvcrt_strtoul);
    register_stub(shim, "MSVCRT.DLL", "atof", 0, 0xFFFFu, sh_msvcrt_warn_stub);
    register_stub(shim, "MSVCRT.DLL", "memchr", 0, 0xFFFFu, sh_msvcrt_memchr);
    register_stub(shim, "MSVCRT.DLL", "wcslen", 0, 0xFFFFu, sh_msvcrt_wcslen);
    register_stub(shim, "MSVCRT.DLL", "_ultoa", 0, 0xFFFFu, sh_msvcrt_ultoa);
    register_stub(shim, "MSVCRT.DLL", "rand_s", 0, 0xFFFFu, sh_msvcrt_rand_s);
    register_stub(shim, "MSVCRT.DLL", "localeconv", 0, 0xFFFFu, sh_msvcrt_localeconv);
    register_stub(shim, "MSVCRT.DLL", "qsort", 0, 0xFFFFu, sh_msvcrt_warn_stub);
    register_stub(shim, "MSVCRT.DLL", "_setjmp3", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "longjmp", 0, 0xFFFFu, sh_msvcrt_warn_stub);
    register_stub(shim, "MSVCRT.DLL", "_vsnwprintf", 0, 0xFFFFu, sh_GetCurrentProcess);
    register_stub(shim, "MSVCRT.DLL", "___lc_codepage_func", 0, 0xFFFFu, sh_GetACP);
    register_stub(shim, "MSVCRT.DLL", "___mb_cur_max_func", 0, 0xFFFFu, sh_ReturnOne);
    register_stub(shim, "MSVCRT.DLL", "_get_osfhandle", 0, 0xFFFFu, sh_GetCurrentProcess);
    register_stub(shim, "MSVCRT.DLL", "_write", 0, 0xFFFFu, sh_ReturnOne);
    register_stub(shim, "MSVCRT.DLL", "fgetwc", 0, 0xFFFFu, sh_GetCurrentProcess);
    register_stub(shim, "MSVCRT.DLL", "fputc", 0, 0xFFFFu, sh_GlobalLock);
    register_stub(shim, "MSVCRT.DLL", "fputs", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "getc", 0, 0xFFFFu, sh_GetCurrentProcess);
    register_stub(shim, "MSVCRT.DLL", "ungetc", 0, 0xFFFFu, sh_GlobalLock);
    register_stub(shim, "MSVCRT.DLL", "abort", 0, 0xFFFFu, sh_ExitProcess);
    register_stub(shim, "MSVCRT.DLL", "exit", 0, 0xFFFFu, sh_ExitProcess);
    register_stub(shim, "MSVCRT.DLL", "getenv", 0, 0xFFFFu, sh_getenv);
    register_stub(shim, "MSVCRT.DLL", "setlocale", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "srand", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "rand", 0, 0xFFFFu, sh_ReturnOne);
    register_stub(shim, "MSVCRT.DLL", "strerror", 0, 0xFFFFu, sh_ReturnZero);
    register_stub(shim, "MSVCRT.DLL", "_beginthreadex", 0, 0xFFFFu, sh_msvcrt_beginthreadex);
    register_stub(shim, "MSVCRT.DLL", "_endthreadex", 0, 0xFFFFu, sh_ExitThread);

    /* WINMM.DLL */
    register_stub(shim, "WINMM.DLL", "timeGetTime", 0, 0, sh_GetTickCount);
    register_stub(shim, "WINMM.DLL", "timeBeginPeriod", 0, 1, sh_ReturnZero);
    register_stub(shim, "WINMM.DLL", "timeEndPeriod", 0, 1, sh_ReturnZero);
    register_stub(shim, "WINMM.DLL", "timeGetDevCaps", 0, 2, sh_ReturnZero);
    register_stub(shim, "WINMM.DLL", "mixerClose", 0, 1, sh_ReturnZero);
    register_stub(shim, "WINMM.DLL", "mixerGetControlDetailsA", 0, 3, sh_ReturnOne);
    register_stub(shim, "WINMM.DLL", "mixerGetLineControlsA", 0, 3, sh_ReturnOne);
    register_stub(shim, "WINMM.DLL", "mixerGetLineInfoA", 0, 3, sh_ReturnOne);
    register_stub(shim, "WINMM.DLL", "mixerGetDevCapsA", 0, 3, sh_ReturnOne);
    register_stub(shim, "WINMM.DLL", "mixerOpen", 0, 5, sh_ReturnOne);
    register_stub(shim, "WINMM.DLL", "mixerSetControlDetails", 0, 3, sh_ReturnOne);

    /* USER32.DLL */
    register_stub(shim, "USER32.DLL", "MessageBoxA", 0, 4, sh_MessageBoxA);
    register_stub(shim, "USER32.DLL", "RegisterClassA", 0, 1, sh_RegisterClassA);
    register_stub(shim, "USER32.DLL", "RegisterClassExA", 0, 1, sh_RegisterClassExA);
    register_stub(shim, "USER32.DLL", "CreateWindowExA", 0, 12, sh_CreateWindowExA);
    register_stub(shim, "USER32.DLL", "ShowWindow", 0, 2, sh_ShowWindow);
    register_stub(shim, "USER32.DLL", "UpdateWindow", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "DestroyWindow", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "PeekMessageA", 0, 5, sh_PeekMessageA);
    register_stub(shim, "USER32.DLL", "GetMessageA", 0, 4, sh_GetMessageA);
    register_stub(shim, "USER32.DLL", "TranslateMessage", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "DispatchMessageA", 0, 0, sh_DispatchMessageA);
    register_stub(shim, "USER32.DLL", "CallWindowProcA", 0, 0, sh_CallWindowProcA);
    register_stub(shim, "USER32.DLL", "PostQuitMessage", 0, 1, sh_ExitProcess);
    register_stub(shim, "USER32.DLL", "DefWindowProcA", 0, 4, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "GetSystemMetrics", 0, 1, sh_GetSystemMetrics);
    register_stub(shim, "USER32.DLL", "LoadCursorA", 0, 2, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "LoadIconA", 0, 2, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "SetCursor", 0, 1, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "ShowCursor", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "GetDesktopWindow", 0, 0, sh_GetProcessHeap);
    register_stub(shim, "USER32.DLL", "AdjustWindowRect", 0, 3, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "AdjustWindowRectEx", 0, 4, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "SetWindowPos", 0, 7, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "MoveWindow", 0, 6, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "GetClientRect", 0, 2, sh_GetClientRect);
    register_stub(shim, "USER32.DLL", "GetWindowRect", 0, 2, sh_GetClientRect);
    register_stub(shim, "USER32.DLL", "GetWindowPlacement", 0, 2, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "ClientToScreen", 0, 2, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "ScreenToClient", 0, 2, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "GetKeyState", 0, 1, sh_GetKeyState);
    register_stub(shim, "USER32.DLL", "GetAsyncKeyState", 0, 1, sh_GetKeyState);
    register_stub(shim, "USER32.DLL", "GetCursorPos", 0, 1, sh_GetCursorPos);
    register_stub(shim, "USER32.DLL", "WindowFromPoint", 0, 2, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "SetCapture", 0, 1, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "ReleaseCapture", 0, 0, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "wsprintfA", 0, 0xFFFFu, sh_wsprintfA);
    register_stub(shim, "USER32.DLL", "SetTimer", 0, 4, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "KillTimer", 0, 2, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "FindWindowA", 0, 2, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "SetForegroundWindow", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "SetFocus", 0, 1, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "GetActiveWindow", 0, 0, sh_GetProcessHeap);
    register_stub(shim, "USER32.DLL", "GetFocus", 0, 0, sh_GetProcessHeap);
    register_stub(shim, "USER32.DLL", "SetWindowTextA", 0, 2, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "GetWindowTextA", 0, 3, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "SetWindowLongA", 0, 3, sh_SetWindowLongA);
    register_stub(shim, "USER32.DLL", "GetWindowLongA", 0, 2, sh_GetWindowLongA);
    register_stub(shim, "USER32.DLL", "SendMessageA", 0, 4, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "PostMessageA", 0, 4, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "RegisterWindowMessageA", 0, 1, sh_RegisterClassA);
    register_stub(shim, "USER32.DLL", "IsWindowVisible", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "GetLastInputInfo", 0, 1, sh_GetLastInputInfo);
    register_stub(shim, "USER32.DLL", "CloseWindow", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "LoadStringA", 0, 4, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "BeginPaint", 0, 2, sh_GetDC);
    register_stub(shim, "USER32.DLL", "EndPaint", 0, 2, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "FillRect", 0, 3, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "OffsetRect", 0, 3, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "DrawTextA", 0, 5, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "DrawTextExA", 0, 6, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "CreateCursor", 0, 7, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "DestroyCursor", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "OpenClipboard", 0, 1, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "CloseClipboard", 0, 0, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "SetClipboardData", 0, 2, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "GetClipboardData", 0, 1, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "EndDialog", 0, 2, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "GetDlgItem", 0, 2, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "DialogBoxIndirectParamA", 0, 5, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "IsDialogMessageA", 0, 2, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "GetSysColor", 0, 1, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "GetSysColorBrush", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "SystemParametersInfoA", 0, 4, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "GetDC", 0, 1, sh_GetDC);
    register_stub(shim, "USER32.DLL", "ReleaseDC", 0, 2, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "InvalidateRect", 0, 3, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "GetForegroundWindow", 0, 0, sh_GetProcessHeap);
    register_stub(shim, "USER32.DLL", "PtInRect", 0, 3, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "EqualRect", 0, 2, sh_ReturnZero);
    register_stub(shim, "USER32.DLL", "MapWindowPoints", 0, 4, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "CreateIconIndirect", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "DestroyIcon", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "TrackMouseEvent", 0, 1, sh_ReturnOne);
    register_stub(shim, "USER32.DLL", "UnregisterClassA", 0, 2, sh_ReturnOne);

    /* VERSION.DLL */
    register_stub(shim, "VERSION.DLL", "GetFileVersionInfoSizeA", 0, 2, sh_ReturnZero);
    register_stub(shim, "VERSION.DLL", "GetFileVersionInfoA", 0, 4, sh_ReturnZero);
    register_stub(shim, "VERSION.DLL", "VerQueryValueA", 0, 4, sh_ReturnZero);

    /* GDI32.DLL */
    register_stub(shim, "GDI32.DLL", "GetDeviceCaps", 0, 2, sh_GetDeviceCaps);
    register_stub(shim, "GDI32.DLL", "GetStockObject", 0, 1, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "CreateCompatibleDC", 0, 1, sh_GetDC);
    register_stub(shim, "GDI32.DLL", "DeleteDC", 0, 1, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "SelectObject", 0, 2, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "DeleteObject", 0, 1, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "CreateFontA", 0, 14, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "CreateFontIndirectA", 0, 1, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "CreateSolidBrush", 0, 1, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "GetTextMetricsA", 0, 2, sh_GetTextMetricsA);
    register_stub(shim, "GDI32.DLL", "GetTextExtentPoint32A", 0, 4, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "TextOutA", 0, 5, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "SetTextColor", 0, 2, sh_ReturnZero);
    register_stub(shim, "GDI32.DLL", "SetBkMode", 0, 2, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "GetObjectA", 0, 3, sh_ReturnZero);
    register_stub(shim, "GDI32.DLL", "IntersectClipRect", 0, 5, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "BitBlt", 0, 9, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "CreateBitmap", 0, 5, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "CreateCompatibleBitmap", 0, 3, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "CreateDIBSection", 0, 6, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "CreatePen", 0, 3, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "CreateRectRgn", 0, 4, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "SelectClipRgn", 0, 2, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "SetBkColor", 0, 2, sh_ReturnZero);
    register_stub(shim, "GDI32.DLL", "MoveToEx", 0, 4, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "LineTo", 0, 3, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "Rectangle", 0, 5, sh_ReturnOne);
    register_stub(shim, "GDI32.DLL", "RoundRect", 0, 7, sh_ReturnOne);

    /* ADVAPI32.DLL */
    register_stub(shim, "ADVAPI32.DLL", "RegOpenKeyExA", 0, 5, sh_ReturnOne);
    register_stub(shim, "ADVAPI32.DLL", "RegCreateKeyExA", 0, 9, sh_ReturnOne);
    register_stub(shim, "ADVAPI32.DLL", "RegQueryValueExA", 0, 6, sh_ReturnOne);
    register_stub(shim, "ADVAPI32.DLL", "RegSetValueExA", 0, 6, sh_ReturnZero);
    register_stub(shim, "ADVAPI32.DLL", "RegDeleteValueA", 0, 2, sh_ReturnZero);
    register_stub(shim, "ADVAPI32.DLL", "RegCloseKey", 0, 1, sh_ReturnZero);

    /* OLE32 / OLEAUT32 / SHELL32 / ZUMARES / WSOCK32 */
    register_stub(shim, "OLE32.DLL", "CoInitialize", 0, 1, sh_ReturnZero);
    register_stub(shim, "OLE32.DLL", "CoUninitialize", 0, 0, sh_ReturnZero);
    register_stub(shim, "OLE32.DLL", "CoCreateInstance", 0, 5, sh_ReturnZero);
    register_stub(shim, "OLEAUT32.DLL", "SysAllocString", 0, 1, sh_ReturnZero);
    register_stub(shim, "OLEAUT32.DLL", "SysFreeString", 0, 1, sh_ReturnZero);
    register_stub(shim, "SHELL32.DLL", "ShellExecuteA", 0, 6, sh_ReturnZero);
    register_stub(shim, "ZUMARES.DLL", "DoMessage", 0, 0, sh_ZumaRes_DoMessage);
    register_stub(shim, "WSOCK32.DLL", "WSAStartup", 0, 2, sh_ReturnZero);
    register_stub(shim, "WSOCK32.DLL", "WSACleanup", 0, 0, sh_ReturnZero);
    register_stub(shim, "WSOCK32.DLL", "__WSAFDIsSet", 0, 2, sh_ReturnZero);
    register_stub(shim, "WSOCK32.DLL", "select", 0, 5, sh_ReturnZero);
    register_stub(shim, "WSOCK32.DLL", "closesocket", 0, 1, sh_ReturnZero);
    register_stub(shim, "WSOCK32.DLL", "recv", 0, 4, sh_GetCurrentProcess);
    register_stub(shim, "WSOCK32.DLL", "send", 0, 4, sh_GetCurrentProcess);
    register_stub(shim, "WSOCK32.DLL", "WSAGetLastError", 0, 0, sh_GetLastError);
    register_stub(shim, "WSOCK32.DLL", "inet_addr", 0, 1, sh_GetCurrentProcess);
    register_stub(shim, "WSOCK32.DLL", "ioctlsocket", 0, 3, sh_ReturnZero);
    register_stub(shim, "WSOCK32.DLL", "gethostbyname", 0, 1, sh_ReturnZero);
    register_stub(shim, "WSOCK32.DLL", "htons", 0, 1, sh_GlobalLock);
    register_stub(shim, "WSOCK32.DLL", "connect", 0, 3, sh_GetCurrentProcess);
    register_stub(shim, "WSOCK32.DLL", "socket", 0, 3, sh_GetCurrentProcess);

    /* DDRAW / DSOUND / BASS */
    register_stub(shim, "DDRAW.DLL", "DirectDrawCreate", 0, 3, sh_DirectDrawCreate);
    register_stub(shim, "DDRAW.DLL", "DirectDrawCreateEx", 0, 4, sh_DirectDrawCreateEx);
    register_stub(shim, "DSOUND.DLL", "DirectSoundCreate", 0, 3, sh_DirectSoundCreate);

    register_stub(shim, "BASS.DLL", "BASS_Init", 0, 5, sh_BASS_Init);
    register_stub(shim, "BASS.DLL", "BASS_Free", 0, 0, sh_BASS_Free);
    register_stub(shim, "BASS.DLL", "BASS_Start", 0, 0, sh_ReturnOne);
    register_stub(shim, "BASS.DLL", "BASS_Stop", 0, 0, sh_BASS_Free);
    register_stub(shim, "BASS.DLL", "BASS_SetGlobalVolumes", 0, 3, sh_ReturnZero);
    register_stub(shim, "BASS.DLL", "BASS_MusicLoad", 0, 5, sh_BASS_MusicLoad);
    register_stub(shim, "BASS.DLL", "BASS_MusicPlay", 0, 1, sh_BASS_MusicPlay);
    register_stub(shim, "BASS.DLL", "BASS_MusicPlayEx", 0, 4, sh_BASS_MusicPlay);
    register_stub(shim, "BASS.DLL", "BASS_StreamCreateFile", 0, 5, sh_BASS_MusicLoad);
    register_stub(shim, "BASS.DLL", "BASS_StreamPlay", 0, 3, sh_BASS_MusicPlay);
    register_stub(shim, "BASS.DLL", "BASS_StreamFree", 0, 1, sh_ReturnOne);
    register_stub(shim, "BASS.DLL", "BASS_ChannelStop", 0, 1, sh_BASS_ChannelStop);
    register_stub(shim, "BASS.DLL", "BASS_ChannelPause", 0, 1, sh_BASS_ChannelStop);
    register_stub(shim, "BASS.DLL", "BASS_ChannelResume", 0, 1, sh_BASS_MusicPlay);
    register_stub(shim, "BASS.DLL", "BASS_ChannelSetAttributes", 0, 4, sh_ReturnOne);
    register_stub(shim, "BASS.DLL", "BASS_ChannelIsActive", 0, 1, sh_BASS_ChannelIsActive);
}

int zc_win32_shim_init(ZcWin32Shim *shim, uc_engine *uc, const char *game_root,
                       ZcPeImage *main_image, int trace_calls) {
    if (!shim || !uc || !game_root) return -1;
    memset(shim, 0, sizeof(*shim));
    memset(g_handles, 0, sizeof(g_handles));
    for (uint32_t i = 0; i < g_loaded_dll_count; ++i) {
        zc_pe_free(&g_loaded_dlls[i]);
    }
    g_loaded_dll_count = 0;
    g_next_dll_base = 0x30000000u;
    g_dd1_com_obj_va = 0;
    g_bass_playing = 0;
    g_seh_dispatch_code_va = 0;
    g_msvcrt_errno_va = 0;
    g_msvcrt_iob_va = 0;
    g_msvcrt_mbcur_va = 0;
    g_msvcrt_initterm_va = 0;
    g_lconv_va = 0;

    pthread_mutex_init(&shim->fb_mtx, NULL);
    pthread_mutex_init(&shim->msg_mtx, NULL);

    shim->uc = uc;
    snprintf(shim->game_root, sizeof(shim->game_root), "%s", game_root);
    shim->main_image = main_image;
    shim->heap_cursor = ZC_GUEST_HEAP_BASE;
    shim->heap_mapped_end = ZC_GUEST_HEAP_BASE + ZC_GUEST_HEAP_INITIAL;
    shim->static_cursor = ZC_GUEST_DATA_BASE;
    shim->trace_calls = trace_calls;
    shim->mode_w = 640u;
    shim->mode_h = 480u;
    shim->mode_bpp = 32u;
    shim->primary_surf_idx = 0xFFFFFFFFu;
    shim->fb_w = 640u;
    shim->fb_h = 480u;
    shim->fb_rgba = (uint32_t *)calloc(640u * 480u, sizeof(uint32_t));

    shim->threads[0].in_use = 1;
    shim->threads[0].alive = 1;
    shim->threads[0].finished = 0;
    shim->threads[0].tid = 1001u;
    shim->threads[0].stack_base = ZC_GUEST_STACK_BASE;
    shim->threads[0].stack_size = ZC_GUEST_STACK_SIZE;
    shim->threads[0].seh_head = 0xFFFFFFFFu;
    shim->current_thread_idx = 0;
    shim->active_worker_count = 0;

    shim->cmdline_va = guest_write_static_cstr(shim, "\"C:\\Games\\Zuma\\Zuma.exe\"");
    shim->modpath_va = guest_write_static_cstr(shim, "C:\\Games\\Zuma\\Zuma.exe");
    const char env_ansi[] = "PATH=C:\\Windows\0OS=Windows_NT\0ZUMA_NO_CHECKER=1\0";
    shim->env_ansi_va = guest_write_static_bytes(shim, env_ansi, sizeof(env_ansi));

    uint16_t env_w[64];
    size_t wi = 0;
    for (size_t i = 0; i < sizeof(env_ansi) && wi < 64; ++i) {
        env_w[wi++] = (uint16_t)(uint8_t)env_ansi[i];
    }
    shim->env_wide_va = guest_write_static_bytes(shim, env_w, wi * sizeof(uint16_t));

    register_known_apis(shim);
    init_com_objects(shim);
    return 0;
}

void zc_win32_shim_destroy(ZcWin32Shim *shim) {
    if (!shim) return;
    for (uint32_t i = 0; i < ZC_MAX_HANDLES; ++i) {
        if (g_handles[i].kind == ZC_HK_FILE && g_handles[i].fp) {
            fclose(g_handles[i].fp);
            g_handles[i].fp = NULL;
        }
        g_handles[i].kind = ZC_HK_NONE;
    }
    for (uint32_t i = 0; i < g_loaded_dll_count; ++i) {
        zc_pe_free(&g_loaded_dlls[i]);
    }
    g_loaded_dll_count = 0;

    pthread_mutex_lock(&shim->fb_mtx);
    free(shim->fb_rgba);
    shim->fb_rgba = NULL;
    pthread_mutex_unlock(&shim->fb_mtx);

    pthread_mutex_destroy(&shim->fb_mtx);
    pthread_mutex_destroy(&shim->msg_mtx);
}

void zc_win32_set_audio_callbacks(ZcWin32Shim *shim, const ZcAudioCallbacks *cb) {
    if (!shim) return;
    if (cb) shim->audio_cb = *cb;
    else memset(&shim->audio_cb, 0, sizeof(shim->audio_cb));
}

void zc_win32_push_mouse(ZcWin32Shim *shim, int32_t x, int32_t y,
                         uint32_t message, uint32_t wparam) {
    if (!shim) return;
    pthread_mutex_lock(&shim->msg_mtx);
    shim->cursor_x = x;
    shim->cursor_y = y;
    uint32_t next_tail = (shim->msg_tail + 1u) % ZC_MSG_QUEUE_CAP;
    if (next_tail != shim->msg_head) {
        ZcGuestMsg *m = &shim->msg_queue[shim->msg_tail];
        m->hwnd = shim->main_hwnd;
        m->message = message;
        m->wparam = wparam;
        m->lparam = ((uint32_t)(y & 0xFFFF) << 16) | ((uint32_t)(x & 0xFFFF));
        m->time_ms = (uint32_t)(zc_time_now_sec() * 1000.0);
        m->pt_x = x;
        m->pt_y = y;
        shim->msg_tail = next_tail;
    }
    pthread_mutex_unlock(&shim->msg_mtx);
}

void zc_win32_push_key(ZcWin32Shim *shim, uint32_t vk, int down) {
    if (!shim || vk >= 256) return;
    pthread_mutex_lock(&shim->msg_mtx);
    shim->key_state[vk] = down ? 1u : 0u;
    uint32_t next_tail = (shim->msg_tail + 1u) % ZC_MSG_QUEUE_CAP;
    if (next_tail != shim->msg_head) {
        ZcGuestMsg *m = &shim->msg_queue[shim->msg_tail];
        m->hwnd = shim->main_hwnd;
        m->message = down ? 0x0100u : 0x0101u; /* WM_KEYDOWN / WM_KEYUP */
        m->wparam = vk;
        m->lparam = down ? 1u : 0xC0000001u;
        m->time_ms = (uint32_t)(zc_time_now_sec() * 1000.0);
        m->pt_x = shim->cursor_x;
        m->pt_y = shim->cursor_y;
        shim->msg_tail = next_tail;
    }
    pthread_mutex_unlock(&shim->msg_mtx);
}

int zc_win32_copy_framebuffer(ZcWin32Shim *shim, uint32_t *out_rgba, uint32_t max_pixels,
                              uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id) {
    if (!shim) return -1;
    pthread_mutex_lock(&shim->fb_mtx);
    uint32_t w = shim->fb_w;
    uint32_t h = shim->fb_h;
    uint64_t fid = shim->frames_presented;
    int copied = 0;
    if (shim->fb_rgba && out_rgba && (uint64_t)w * (uint64_t)h <= max_pixels) {
        memcpy(out_rgba, shim->fb_rgba, (size_t)w * (size_t)h * sizeof(uint32_t));
        copied = 1;
    }
    pthread_mutex_unlock(&shim->fb_mtx);

    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    if (out_frame_id) *out_frame_id = fid;
    return copied ? 0 : -2;
}

uint32_t zc_win32_resolve_import(const char *dll_name, const char *func_name,
                                 uint16_t ordinal, uint32_t iat_va,
                                 void *user_data) {
    (void)iat_va;
    ZcWin32Shim *shim = (ZcWin32Shim *)user_data;
    if (dll_name && strcasecmp(dll_name, "MSVCRT.DLL") == 0 && func_name) {
        ensure_msvcrt_globals(shim);
        if (strcmp(func_name, "_iob") == 0) return g_msvcrt_iob_va;
        if (strcmp(func_name, "__mb_cur_max") == 0) return g_msvcrt_mbcur_va;
        if (strcmp(func_name, "__lc_codepage") == 0) return g_msvcrt_errno_va + 8u;
    }
    return find_or_create_stub(shim, dll_name, func_name, ordinal);
}

int zc_win32_handle_stub_call(ZcWin32Shim *shim, uint32_t stub_va) {
    if (stub_va < ZC_GUEST_STUB_BASE) return -1;
    uint32_t idx = (stub_va - ZC_GUEST_STUB_BASE) / 4u;
    if (idx >= shim->stub_count) return -1;

    ZcApiStub *st = &shim->stubs[idx];
    uint32_t esp = 0;
    uc_reg_read(shim->uc, UC_X86_REG_ESP, &esp);

    uint32_t words[17] = {0};
    uc_mem_read(shim->uc, esp, words, sizeof(words));
    uint32_t ret_eip = words[0];
    const uint32_t *args = &words[1];

    shim->stats.total_api_calls++;
    st->call_count++;

    if (!st->fn) {
        if (shim->missing_api_count < ZC_MAX_MISSING_APIS) {
            snprintf(shim->missing_apis[shim->missing_api_count++], 192,
                     "%s!%s (ret=0x%08x, args=0x%x,0x%x,0x%x,0x%x)",
                     st->dll, st->name, ret_eip, args[0], args[1], args[2], args[3]);
        }
        shim->stats.missing_api_count = shim->missing_api_count;
        shim->stats.halted_on_missing = 1;
        snprintf(shim->stats.last_halt_reason, sizeof(shim->stats.last_halt_reason),
                 "Unimplemented API: %s!%s @ caller 0x%08x",
                 st->dll, st->name, ret_eip);
        ZC_LOGW(TAG, "%s", shim->stats.last_halt_reason);
        uc_emu_stop(shim->uc);
        return -2;
    }

    if (shim->trace_calls && !shim->unique_call_logged[idx]) {
        shim->unique_call_logged[idx] = 1;
        ZC_LOGI(TAG, "[API #%03llu] %s!%s(0x%x, 0x%x, 0x%x) <- 0x%08x",
                (unsigned long long)shim->stats.total_api_calls,
                st->dll, st->name, args[0], args[1], args[2], ret_eip);
    }

    uint32_t ret_val = st->fn(shim, args, ret_eip);
    uc_reg_write(shim->uc, UC_X86_REG_EAX, &ret_val);
    return 0;
}

void zc_win32_dump_summary(const ZcWin32Shim *shim) {
    ZC_LOGI(TAG, "=== Win32 API Summary: total_calls=%llu, registered_stubs=%u, frames=%llu, loaded_dlls=%u ===",
            (unsigned long long)shim->stats.total_api_calls,
            shim->stub_count,
            (unsigned long long)shim->frames_presented,
            g_loaded_dll_count);
    for (uint32_t i = 0; i < shim->stub_count; ++i) {
        const ZcApiStub *s = &shim->stubs[i];
        if (s->call_count > 0) {
            ZC_LOGI(TAG, "  %4u calls | %-14s!%s", s->call_count, s->dll, s->name);
        }
    }
    if (shim->missing_api_count > 0) {
        ZC_LOGW(TAG, "=== Missing APIs (%u) ===", shim->missing_api_count);
        for (uint32_t i = 0; i < shim->missing_api_count; ++i) {
            ZC_LOGW(TAG, "  %s", shim->missing_apis[i]);
        }
    }
}
