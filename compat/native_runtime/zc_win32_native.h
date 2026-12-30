#ifndef ZC_WIN32_NATIVE_H
#define ZC_WIN32_NATIVE_H

#include "zc_native_cpu.h"
#include "zc_pe_loader_native.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_MAX_STUBS            2048
#define ZC_MAX_MISSING_APIS     128
#define ZC_MAX_DD_SURFACES      64
#define ZC_MAX_DS_BUFFERS       256
#define ZC_MAX_WND_CLASSES      32
#define ZC_MSG_QUEUE_CAP        256
#define ZC_MAX_NATIVE_THREADS   16
#define ZC_MAX_NATIVE_HANDLES   512
#define ZC_MAX_NATIVE_CS        512
#define ZC_MAX_NATIVE_EVENTS    128
#define ZC_MAX_NATIVE_FINDS     64
#define ZC_MAX_NATIVE_MAPPINGS  128
#define ZC_MAX_LOADED_DLLS      32
#define ZC_MAX_STATIC_TLS       64

typedef struct ZcNativeAudioCallbacks {
    uint32_t (*on_music_load_file)(const char *abs_path, int loop, void *user_data);
    uint32_t (*on_music_load_mem)(const void *data, size_t size, int loop, void *user_data);
    void (*on_music_play_ex)(uint32_t handle, int order, int row, int loop,
                             int update_flags, int reset, void *user_data);
    void (*on_music_set_pos)(uint32_t handle, int order, int row, void *user_data);
    void (*on_music_stop)(uint32_t handle, void *user_data);
    void (*on_music_pause)(uint32_t handle, void *user_data);
    void (*on_music_resume)(uint32_t handle, void *user_data);
    void (*on_music_free)(uint32_t handle, void *user_data);
    void (*on_music_set_attrs)(uint32_t handle, float vol01, int set_vol,
                               float pan, int set_pan, void *user_data);
    int  (*on_music_is_active)(uint32_t handle, void *user_data);
    void (*on_music_set_global_volume)(float vol01, void *user_data);
    void (*on_music_set_global_pause)(int paused, void *user_data);
    int  (*on_sfx_alloc_buf)(void *user_data);
    void (*on_sfx_upload)(int buf_id, const void *pcm, size_t bytes,
                          int rate, int ch, int bps, void *user_data);
    int  (*on_sfx_alloc_voice)(int buf_id, int rate, void *user_data);
    void (*on_sfx_play)(int voice_id, int loop, void *user_data);
    void (*on_sfx_stop)(int voice_id, void *user_data);
    void (*on_sfx_set_pos)(int voice_id, uint32_t frame_pos, void *user_data);
    void (*on_sfx_set_vol)(int voice_id, float vol01, void *user_data);
    void (*on_sfx_set_pan)(int voice_id, float pan_m1_p1, void *user_data);
    void (*on_sfx_set_freq)(int voice_id, int freq_hz, void *user_data);
    void (*on_sfx_release)(int voice_id, void *user_data);
    int  (*on_sfx_is_playing)(int voice_id, void *user_data);
    void *user_data;
} ZcNativeAudioCallbacks;

typedef struct ZcNativeSaveDialogCallbacks {
    /* Present native Save File dialog; write writable POSIX path into out_path and return 1, or 0 if cancelled. */
    int  (*on_save_file_dialog)(const char *suggested_name, const char *title, const char *def_ext,
                                char *out_path, size_t out_cap, void *user_data);
    /* Invoked right after guest closes the file handle written to last_save_dialog_path (e.g. commit Android SAF Uri / iOS export). */
    void (*on_save_file_committed)(const char *staged_path, void *user_data);
    void *user_data;
} ZcNativeSaveDialogCallbacks;

typedef struct ZcNativeDsBuffer {
    int      in_use;
    int      is_primary;
    uint32_t obj_va;
    uint32_t refcount;
    int      buf_id;
    int      voice_id;
    uint32_t pcm_va;
    uint32_t byte_len;
    int      rate;
    int      channels;
    int      bps;
    int      looping;
} ZcNativeDsBuffer;

typedef uint32_t (*ZcNativeShimFn)(ZcWin32Native *shim, ZcCpu *cpu,
                                   const uint32_t *args, uint32_t ret_eip);

typedef struct ZcNativeApiStub {
    char           dll[64];
    char           name[128];
    uint16_t       ordinal;
    uint16_t       arg_count; /* __stdcall arg DWORDs; 0xFFFF => __cdecl */
    ZcNativeShimFn fn;
    uint32_t       call_count;
    uint32_t       stub_va;
} ZcNativeApiStub;

typedef struct ZcNativeDdSurface {
    int      in_use;
    uint32_t obj_va;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t bpp;
    uint32_t pixels_va;
    uint32_t attached_idx;
    uint32_t color_key;
    uint32_t refcount;
    int      is_primary;
    int      is_backbuffer;
    int      locked;
} ZcNativeDdSurface;

typedef struct ZcNativeWndClass {
    char     name[96];
    uint32_t wndproc;
} ZcNativeWndClass;

typedef struct ZcNativeGuestMsg {
    uint32_t hwnd;
    uint32_t target_tid;
    uint32_t message;
    uint32_t wparam;
    uint32_t lparam;
    uint32_t time_ms;
    int32_t  pt_x;
    int32_t  pt_y;
} ZcNativeGuestMsg;

typedef struct ZcNativeThreadSlot {
    int             in_use;
    int             started;
    int             finished;
    int             handle_closed;
    uint32_t        slot_idx;
    uint32_t        tid;
    uint32_t        handle;
    uint32_t        start_va;
    uint32_t        param;
    uint32_t        stack_base;
    uint32_t        stack_size;
    uint32_t        teb_va;
    uint32_t        exit_code;
    uint32_t        last_error;
    uint32_t        tls_values[64];
    pthread_t       pt;
    pthread_mutex_t mtx;
    pthread_cond_t  cond;
    ZcCpu           cpu;
    ZcWin32Native  *owner;
} ZcNativeThreadSlot;

typedef struct ZcNativeCsEntry {
    int             in_use;
    uint32_t        guest_va;
    pthread_mutex_t mtx;
} ZcNativeCsEntry;

typedef struct ZcNativeEventEntry {
    int             in_use;
    int             signaled;
    int             manual_reset;
    pthread_mutex_t mtx;
    pthread_cond_t  cond;
} ZcNativeEventEntry;

typedef struct ZcNativeFindItem {
    char     name[260];
    uint32_t attrs;
    uint64_t size;
    uint64_t mtime_sec;
} ZcNativeFindItem;

typedef struct ZcNativeFindEntry {
    int               in_use;
    ZcNativeFindItem *items;
    uint32_t          count;
    uint32_t          pos;
} ZcNativeFindEntry;

typedef struct ZcNativeShimStats {
    uint64_t total_api_calls;
    uint32_t missing_api_count;
    int      exit_requested;
    uint32_t exit_code;
    int      winmain_reached;
    int      ddraw_initialized;
    int      bass_initialized;
    int      halted_on_missing;
    char     last_halt_reason[256];
} ZcNativeShimStats;

typedef void (*ZcNativeDllLoadHookFn)(ZcWin32Native *shim, const ZcNativePeImage *img);

typedef struct ZcNativeDibSection {
    int      in_use;
    uint32_t handle;
    int32_t  w;
    int32_t  h;
    int      top_down;
    uint32_t bits_va;
} ZcNativeDibSection;

typedef struct ZcNativeCustomCursor {
    int       in_use;
    uint32_t  handle;
    int32_t   w;
    int32_t   h;
    int32_t   hot_x;
    int32_t   hot_y;
    uint32_t *argb;
} ZcNativeCustomCursor;

typedef struct ZcNativeMappingEntry {
    int      in_use;
    char     name[128];
    uint32_t guest_va;
    uint32_t size;
    uint32_t handle_refs;
    uint32_t view_refs;
} ZcNativeMappingEntry;

struct ZcWin32Native {
    ZcMemArena      arena;
    ZcCpu           main_cpu;
    ZcNativePeImage main_image;
    uint32_t        zuma_app_ptr_va;
    uint32_t        board_pause_off;
    uint32_t        edit_widget_vtable_va;
    char            game_root[512];

    pthread_mutex_t api_mtx;
    pthread_mutex_t heap_mtx;
    pthread_mutex_t cs_tbl_mtx;

    uint32_t heap_cursor;
    uint32_t heap_mapped_end;
    uint32_t heap_last_hdr;
    uint32_t heap_free_head[32];
    uint32_t static_cursor;
    uint32_t next_tls_slot;
    uint32_t cmdline_va;
    uint32_t cmdline_wide_va;
    uint32_t modpath_va;
    uint32_t env_ansi_va;
    uint32_t env_wide_va;

    uint32_t dd1_com_obj_va;
    uint32_t dd_com_obj_va;
    uint32_t dd_vt_va;
    uint32_t dd_clip_obj_va;
    uint32_t dd_surf_vt_va;
    uint32_t ds_com_obj_va;
    uint32_t ds_buf_obj_va;
    uint32_t ds_buf_vt_va;

    ZcNativeDsBuffer  ds_buffers[ZC_MAX_DS_BUFFERS];

    ZcNativeDdSurface surfaces[ZC_MAX_DD_SURFACES];
    uint32_t          primary_surf_idx;
    uint32_t          last_surf_idx;
    uint32_t          mode_w;
    uint32_t          mode_h;
    uint32_t          mode_bpp;

    pthread_mutex_t fb_mtx;
    pthread_cond_t  fb_cond;
    uint32_t       *fb_rgba;
    uint32_t       *fb_back;
    uint32_t        fb_cap_pixels;
    uint32_t        fb_back_cap_pixels;
    int             fb_keep_bgra;
    uint32_t        fb_w;
    uint32_t        fb_h;
    uint64_t        frames_presented;
    uint64_t        stop_after_frames;

    ZcNativeWndClass wnd_classes[ZC_MAX_WND_CLASSES];
    uint32_t         wnd_class_count;
    uint32_t         main_hwnd;
    uint32_t         main_wndproc;

    pthread_mutex_t  msg_mtx;
    pthread_cond_t   msg_cond;
    ZcNativeGuestMsg msg_queue[ZC_MSG_QUEUE_CAP];
    uint32_t         msg_head;
    uint32_t         msg_tail;
    int32_t          cursor_x;
    int32_t          cursor_y;
    uint8_t          key_state[256];
    uint8_t          key_down_frame_pending[256];
    uint64_t         key_down_frame_id[256];
    uint32_t         key_down_time_ms[256];

    ZcNativeAudioCallbacks audio_cb;
    uint32_t               bass_next_slot;
    uint32_t               bass_active_mask;
    uint32_t               bass_paused_mask;
    uint32_t               bass_global_vol;
    uint32_t               nls_enum_str_va;

    ZcNativeApiStub stubs[ZC_MAX_STUBS];
    uint32_t        stub_count;

    int      trace_calls;
    uint32_t unique_call_logged[ZC_MAX_STUBS];
    char     missing_apis[ZC_MAX_MISSING_APIS][192];
    uint32_t missing_api_count;

    ZcNativePeImage loaded_dlls[ZC_MAX_LOADED_DLLS];
    uint32_t        loaded_dll_count;
    uint32_t        next_dll_base;

    struct {
        uint32_t start_va;
        uint32_t raw_len;
        uint32_t total_len;
    } static_tls[ZC_MAX_STATIC_TLS];
    uint32_t        static_tls_count;

    ZcNativeThreadSlot threads[ZC_MAX_NATIVE_THREADS];
    ZcNativeCsEntry    cs_entries[ZC_MAX_NATIVE_CS];
    uint32_t           cs_hash_va[1024];
    uint32_t           cs_hash_idx[1024];
    ZcNativeEventEntry   event_entries[ZC_MAX_NATIVE_EVENTS];
    ZcNativeFindEntry    find_entries[ZC_MAX_NATIVE_FINDS];
    ZcNativeMappingEntry mappings[ZC_MAX_NATIVE_MAPPINGS];

    uint32_t seh_exrec_va;
    uint32_t seh_ctx_va;
    uint32_t seh_disp_va;
    uint32_t seh_dispatch_code_va;
    uint32_t seh_unwind_code_va;

    uint32_t msvcrt_errno_va;
    uint32_t msvcrt_iob_va;
    uint32_t msvcrt_mbcur_va;
    uint32_t msvcrt_lconv_va;
    uint32_t msvcrt_rand_state;
    int      msvcrt_rand_seeded;

    char     reg_ini_path[1024];
    char     pending_open_url[1024];
    int      pending_open_url_ready;

    pthread_mutex_t cursor_mtx;
    uint32_t cursor_gen;
    int      cursor_mode;        /* 0=arrow, 1=hand, 2=text, 3=custom_argb, 4=no, 5=hidden */
    int      last_sys_cursor_mode;
    int      cursor_has_custom;
    int      cursor_w;
    int      cursor_h;
    int      cursor_hot_x;
    int      cursor_hot_y;
    uint32_t cursor_argb[128 * 128]; /* Android ARGB_8888 (0xAARRGGBB) */
    volatile int hw_pointer_active;
    uint32_t create_cursor_seq;
    ZcNativeDibSection   dib_sections[32];
    ZcNativeCustomCursor custom_cursors[32];

    uint64_t webp_hijack_calls;
    ZcNativeDllLoadHookFn dll_load_hook;
    ZcNativeDllLoadHookFn dll_post_init_hook;

    volatile int      initial_fullscreen;
    volatile int      guest_fullscreen;
    volatile uint32_t guest_fullscreen_gen;

    volatile int shutting_down;
    ZcNativeShimStats stats;

    int  crash_pending;
    int  error_reporter_enabled;
    char crash_title[128];
    char crash_summary[256];
    char crash_path[512];
    char crash_text[16384];
    char last_save_dialog_path[1024];
    ZcNativeSaveDialogCallbacks save_dialog_cb;
};

int  zc_win32_native_init(ZcWin32Native *shim, const char *game_root, int trace_calls);
void zc_win32_native_signal_stop(ZcWin32Native *shim);
void zc_win32_native_destroy(ZcWin32Native *shim);

void zc_win32_native_set_audio_callbacks(ZcWin32Native *shim, const ZcNativeAudioCallbacks *cb);
void zc_win32_native_set_save_dialog_callbacks(ZcWin32Native *shim, const ZcNativeSaveDialogCallbacks *cb);
void zc_win32_native_set_dll_hook(ZcWin32Native *shim, ZcNativeDllLoadHookFn hook);
void zc_win32_native_set_dll_post_init_hook(ZcWin32Native *shim, ZcNativeDllLoadHookFn hook);

uint32_t zc_win32_native_resolve_import(const char *dll_name, const char *func_name,
                                        uint16_t ordinal, uint32_t iat_va, void *user_data);

int  zc_win32_native_handle_stub(ZcWin32Native *shim, ZcCpu *cpu, uint32_t stub_va);

void zc_win32_native_push_mouse(ZcWin32Native *shim, int32_t x, int32_t y,
                                uint32_t message, uint32_t wparam);
void zc_win32_native_push_key(ZcWin32Native *shim, uint32_t vk, int down);
void zc_win32_native_push_char(ZcWin32Native *shim, uint32_t ch);
int  zc_win32_native_is_in_gameplay(const ZcWin32Native *shim);
int  zc_win32_native_is_text_input_active(const ZcWin32Native *shim);
int  zc_win32_native_is_gameplay_paused(const ZcWin32Native *shim);
void zc_win32_native_request_gameplay_pause(ZcWin32Native *shim);

int  zc_win32_native_copy_framebuffer(ZcWin32Native *shim, uint32_t *out_rgba, uint32_t max_pixels,
                                      uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id);
int  zc_win32_native_wait_copy_framebuffer(ZcWin32Native *shim, uint32_t *out_rgba, uint32_t max_pixels,
                                           uint64_t last_frame_id, uint32_t timeout_ms,
                                           uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id);
int  zc_win32_native_wait_swap_framebuffer(ZcWin32Native *shim, uint32_t **io_buf, uint32_t *io_cap_pixels,
                                           uint64_t last_frame_id, uint32_t timeout_ms,
                                           uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id);
int  zc_win32_native_wait_frame(ZcWin32Native *shim, uint64_t last_frame_id, uint32_t timeout_ms,
                                uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id);

int      zc_win32_native_poll_open_url(ZcWin32Native *shim, char *out_url, size_t out_cap);
void     zc_win32_native_set_hw_pointer(ZcWin32Native *shim, int active);
void     zc_win32_native_set_custom_cursor(ZcWin32Native *shim, const uint32_t *argb,
                                           int w, int h, int hot_x, int hot_y);
uint32_t zc_win32_native_get_cursor_gen(ZcWin32Native *shim);
int      zc_win32_native_copy_cursor(ZcWin32Native *shim, int *out_mode, int *out_w, int *out_h,
                                     int *out_hot_x, int *out_hot_y, uint32_t *out_argb, size_t max_pixels);

void     zc_win32_native_set_initial_fullscreen(ZcWin32Native *shim, int is_fs);
int      zc_win32_native_poll_fullscreen(ZcWin32Native *shim, uint32_t *io_gen, int *out_fs);
void     zc_win32_native_set_guest_fullscreen(ZcWin32Native *shim, int is_fs);

uint32_t zc_win32_native_guest_alloc(ZcWin32Native *shim, uint32_t size);
FILE    *zc_win32_native_get_host_file(ZcWin32Native *shim, uint32_t guest_handle);
int      zc_win32_native_read_and_close_file_handle(ZcWin32Native *shim, uint32_t guest_handle,
                                                    uint8_t **out_buf, size_t *out_len);
void     zc_win32_native_dump_summary(const ZcWin32Native *shim);
void     zc_win32_native_record_crash(ZcWin32Native *shim, ZcCpu *cpu,
                                      const char *title, const char *summary, const char *details);
#if defined(__linux__)
int      zc_win32_native_try_worker_fault(int sig, uintptr_t addr, int si_code);
#endif

#ifdef __cplusplus
}
#endif

#endif /* ZC_WIN32_NATIVE_H */
