#ifndef ZC_WIN32_SHIM_H
#define ZC_WIN32_SHIM_H

#include "zc_pe_loader.h"
#include <pthread.h>
#include <stdint.h>
#include <unicorn/unicorn.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_GUEST_STACK_BASE   0x00100000u
#define ZC_GUEST_STACK_SIZE   0x00100000u
#define ZC_GUEST_STACK_TOP    0x001FE000u

#define ZC_GUEST_HEAP_BASE    0x10000000u
#define ZC_GUEST_HEAP_INITIAL 0x01000000u /* 16 MB initial mapped heap */
#define ZC_GUEST_HEAP_MAX     0x20000000u /* Up to 256 MB */

#define ZC_GUEST_DATA_BASE    0x7FFD8000u /* Fixed Win32 strings / structs */
#define ZC_GUEST_DATA_SIZE    0x00004000u /* 0x7FFD8000..0x7FFDBFFF (before PEB) */

#define ZC_GUEST_TEB_BASE     0x7FFD0000u
#define ZC_GUEST_PEB_BASE     0x7FFDC000u
#define ZC_GUEST_GDT_BASE     0x7FFC0000u
#define ZC_GUEST_KUSER_BASE   0x7FFE0000u

#define ZC_GUEST_STUB_BASE    0x7F000000u
#define ZC_GUEST_STUB_SIZE    0x00040000u
#define ZC_GUEST_EXIT_SENTINEL 0x7EFF0000u
#define ZC_GUEST_THREAD_EXIT_SENTINEL (ZC_GUEST_EXIT_SENTINEL + 0x10u)

#define ZC_MAX_STUBS          2048
#define ZC_MAX_MISSING_APIS   128
#define ZC_MAX_DD_SURFACES    64
#define ZC_MAX_WND_CLASSES    32
#define ZC_MSG_QUEUE_CAP      256
#define ZC_MAX_GUEST_THREADS  8

typedef struct ZcGuestThread {
    int in_use;
    int alive;
    int finished;
    int blocked;
    uint32_t wait_event_handle;
    uint64_t wait_deadline_ms;
    int wait_timed_out;
    int sleeping;
    int sleep_done;
    uint64_t sleep_until_ms;
    uint32_t tid;
    uint32_t handle;
    uint32_t stack_base;
    uint32_t stack_size;
    uint32_t exit_code;
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp, esp, eip, eflags;
    uint32_t seh_head;
    uint32_t tls_values[64];
} ZcGuestThread;

typedef struct ZcWin32Shim ZcWin32Shim;

typedef uint32_t (*ZcShimFn)(ZcWin32Shim *shim, const uint32_t *args, uint32_t ret_eip);

typedef struct ZcAudioCallbacks {
    void (*on_music_load)(const char *abs_path, void *user_data);
    void (*on_music_play)(void *user_data);
    void (*on_music_stop)(void *user_data);
    void *user_data;
} ZcAudioCallbacks;

typedef struct ZcApiStub {
    char dll[64];
    char name[128];
    uint16_t ordinal;
    uint16_t arg_count; /* __stdcall arg DWORD count; 0xFFFF => __cdecl */
    ZcShimFn fn;
    uint32_t call_count;
    uint32_t stub_va;
} ZcApiStub;

typedef struct ZcDdSurface {
    int in_use;
    uint32_t obj_va;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t bpp;
    uint32_t pixels_va;
    uint32_t attached_idx;
    uint32_t color_key;
    int is_primary;
    int is_backbuffer;
    int locked;
} ZcDdSurface;

typedef struct ZcWndClass {
    char name[96];
    uint32_t wndproc;
} ZcWndClass;

typedef struct ZcGuestMsg {
    uint32_t hwnd;
    uint32_t message;
    uint32_t wparam;
    uint32_t lparam;
    uint32_t time_ms;
    int32_t pt_x;
    int32_t pt_y;
} ZcGuestMsg;

typedef struct ZcShimStats {
    uint64_t total_api_calls;
    uint32_t missing_api_count;
    int exit_requested;
    uint32_t exit_code;
    int winmain_reached;
    int ddraw_initialized;
    int bass_initialized;
    int halted_on_missing;
    char last_halt_reason[256];
} ZcShimStats;

struct ZcWin32Shim {
    uc_engine *uc;
    char game_root[512];
    ZcPeImage *main_image;

    uint32_t heap_cursor;
    uint32_t heap_mapped_end;
    uint32_t static_cursor;
    uint32_t last_error;
    uint32_t next_tls_slot;
    uint32_t tls_values[64];
    uint32_t cmdline_va;
    uint32_t modpath_va;
    uint32_t env_ansi_va;
    uint32_t env_wide_va;

    uint32_t dd_com_obj_va;
    uint32_t dd_vt_va;
    uint32_t dd_clip_obj_va;
    uint32_t dd_surf_vt_va;
    uint32_t ds_com_obj_va;
    uint32_t ds_buf_obj_va;

    ZcDdSurface surfaces[ZC_MAX_DD_SURFACES];
    uint32_t primary_surf_idx;
    uint32_t mode_w;
    uint32_t mode_h;
    uint32_t mode_bpp;

    pthread_mutex_t fb_mtx;
    uint32_t *fb_rgba;
    uint32_t fb_w;
    uint32_t fb_h;
    uint64_t frames_presented;

    ZcWndClass wnd_classes[ZC_MAX_WND_CLASSES];
    uint32_t wnd_class_count;
    uint32_t main_hwnd;
    uint32_t main_wndproc;

    pthread_mutex_t msg_mtx;
    ZcGuestMsg msg_queue[ZC_MSG_QUEUE_CAP];
    uint32_t msg_head;
    uint32_t msg_tail;
    int32_t cursor_x;
    int32_t cursor_y;
    uint8_t key_state[256];

    ZcAudioCallbacks audio_cb;

    ZcApiStub stubs[ZC_MAX_STUBS];
    uint32_t stub_count;

    int trace_calls;
    uint32_t unique_call_logged[ZC_MAX_STUBS];
    char missing_apis[ZC_MAX_MISSING_APIS][192];
    uint32_t missing_api_count;

    uint32_t trace_calls_unused;
    ZcGuestThread threads[ZC_MAX_GUEST_THREADS];
    uint32_t current_thread_idx;
    uint32_t active_worker_count;
    uint32_t sleep_requested_ms;

    ZcShimStats stats;
};

int zc_win32_switch_thread(ZcWin32Shim *shim, uint32_t next_idx);

void zc_win32_on_worker_exit(ZcWin32Shim *shim, uint32_t exit_code);

int zc_win32_shim_init(ZcWin32Shim *shim, uc_engine *uc, const char *game_root,
                       ZcPeImage *main_image, int trace_calls);

void zc_win32_shim_destroy(ZcWin32Shim *shim);

void zc_win32_set_audio_callbacks(ZcWin32Shim *shim, const ZcAudioCallbacks *cb);

void zc_win32_push_mouse(ZcWin32Shim *shim, int32_t x, int32_t y, uint32_t message, uint32_t wparam);

void zc_win32_push_key(ZcWin32Shim *shim, uint32_t vk, int down);

int zc_win32_copy_framebuffer(ZcWin32Shim *shim, uint32_t *out_rgba, uint32_t max_pixels,
                              uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id);

uint32_t zc_win32_resolve_import(const char *dll_name, const char *func_name,
                                 uint16_t ordinal, uint32_t iat_va,
                                 void *user_data);

int zc_win32_handle_stub_call(ZcWin32Shim *shim, uint32_t stub_va);

uint32_t zc_win32_guest_alloc(ZcWin32Shim *shim, uint32_t size);

void zc_win32_dump_summary(const ZcWin32Shim *shim);

#ifdef __cplusplus
}
#endif

#endif /* ZC_WIN32_SHIM_H */
