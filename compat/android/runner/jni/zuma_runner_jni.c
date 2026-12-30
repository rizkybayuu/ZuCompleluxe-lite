#include "../../common/zc_edition_caps.h"
#include "../../common/zc_platform.h"
#include "../../native_runtime/zc_aot_loader.h"
#include "../../native_runtime/zc_native_blitter_inject.h"
#include "../../native_runtime/zc_native_runner.h"
#include "../../jni/zc_audio_openmpt.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <dlfcn.h>
#include <jni.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#define LOG_TAG "ZuRunner"

static ZcNativeRunner  g_runner;
static pthread_mutex_t g_runner_mtx = PTHREAD_MUTEX_INITIALIZER;
static int             g_runner_ready = 0;
static volatile int    g_emu_stop = 0;
static pthread_t       g_emu_thread;
static int             g_emu_running = 0;

static volatile int    g_app_background = 0;
static volatile int    g_bg_pause_pending = 0;
static volatile uint64_t g_bg_enter_ms = 0ULL;
static int             g_bg_retried_pause = 0;
static int             g_bg_post_pause_frames = 0;
static uint64_t        g_bg_last_frame_id = 0ULL;

static uint64_t monotonic_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static uint64_t monotonic_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static char g_game_dir[1024] = {0};
static char g_native_lib_dir[1024] = {0};
static char g_status_msg[256] = "Idle";
static volatile int g_emu_exited = 0;
static volatile int g_emu_exit_clean = 0;
static pthread_mutex_t g_shutdown_mtx = PTHREAD_MUTEX_INITIALIZER;

static JavaVM         *g_jvm = NULL;
static jobject         g_activity_ref = NULL;
static pthread_mutex_t g_save_dlg_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_save_dlg_cond = PTHREAD_COND_INITIALIZER;
static int             g_save_dlg_waiting = 0;
static int             g_save_dlg_done = 0;
static char            g_save_dlg_result[1024] = {0};

static JNIEnv *runner_get_env(int *out_attached) {
    if (out_attached) *out_attached = 0;
    if (!g_jvm) return NULL;
    JNIEnv *env = NULL;
    jint rc = (*g_jvm)->GetEnv(g_jvm, (void **)&env, JNI_VERSION_1_6);
    if (rc == JNI_EDETACHED) {
        if ((*g_jvm)->AttachCurrentThread(g_jvm, &env, NULL) == 0) {
            if (out_attached) *out_attached = 1;
            return env;
        }
        return NULL;
    }
    return (rc == JNI_OK) ? env : NULL;
}

static int on_android_save_file_dialog(const char *suggested_name, const char *title,
                                       const char *def_ext, char *out_path, size_t out_cap,
                                       void *ud) {
    (void)ud;
    if (!out_path || out_cap == 0) return 0;
    out_path[0] = '\0';

    pthread_mutex_lock(&g_save_dlg_mtx);
    jobject act = g_activity_ref;
    if (!act || !g_jvm || g_emu_stop) {
        pthread_mutex_unlock(&g_save_dlg_mtx);
        return 0;
    }
    g_save_dlg_done = 0;
    g_save_dlg_waiting = 1;
    g_save_dlg_result[0] = '\0';
    pthread_mutex_unlock(&g_save_dlg_mtx);

    int attached = 0;
    JNIEnv *env = runner_get_env(&attached);
    if (!env) {
        pthread_mutex_lock(&g_save_dlg_mtx);
        g_save_dlg_waiting = 0;
        pthread_mutex_unlock(&g_save_dlg_mtx);
        return 0;
    }
    jclass cls = (*env)->GetObjectClass(env, act);
    jmethodID mid = cls ? (*env)->GetMethodID(env, cls, "onNativeRequestSaveFile",
                                              "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V") : NULL;
    if (!mid) {
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        if (cls) (*env)->DeleteLocalRef(env, cls);
        if (attached) (*g_jvm)->DetachCurrentThread(g_jvm);
        pthread_mutex_lock(&g_save_dlg_mtx);
        g_save_dlg_waiting = 0;
        pthread_mutex_unlock(&g_save_dlg_mtx);
        return 0;
    }
    jstring js = (*env)->NewStringUTF(env, suggested_name ? suggested_name : "trophy_card.jpg");
    jstring jt = (*env)->NewStringUTF(env, title ? title : "Save File");
    jstring je = (*env)->NewStringUTF(env, def_ext ? def_ext : "");
    (*env)->CallVoidMethod(env, act, mid, js, jt, je);
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        (*env)->DeleteLocalRef(env, js);
        (*env)->DeleteLocalRef(env, jt);
        (*env)->DeleteLocalRef(env, je);
        (*env)->DeleteLocalRef(env, cls);
        if (attached) (*g_jvm)->DetachCurrentThread(g_jvm);
        pthread_mutex_lock(&g_save_dlg_mtx);
        g_save_dlg_waiting = 0;
        pthread_mutex_unlock(&g_save_dlg_mtx);
        return 0;
    }
    (*env)->DeleteLocalRef(env, js);
    (*env)->DeleteLocalRef(env, jt);
    (*env)->DeleteLocalRef(env, je);
    (*env)->DeleteLocalRef(env, cls);
    if (attached) (*g_jvm)->DetachCurrentThread(g_jvm);

    pthread_mutex_lock(&g_save_dlg_mtx);
    while (!g_save_dlg_done && !g_emu_stop) {
        pthread_cond_wait(&g_save_dlg_cond, &g_save_dlg_mtx);
    }
    g_save_dlg_waiting = 0;
    int ok = (g_save_dlg_result[0] != '\0' && !g_emu_stop) ? 1 : 0;
    if (ok) snprintf(out_path, out_cap, "%s", g_save_dlg_result);
    pthread_mutex_unlock(&g_save_dlg_mtx);
    return ok;
}

static void on_android_save_file_committed(const char *staged_path, void *ud) {
    (void)ud;
    if (!staged_path || !staged_path[0]) return;
    pthread_mutex_lock(&g_save_dlg_mtx);
    jobject act = g_activity_ref;
    pthread_mutex_unlock(&g_save_dlg_mtx);
    if (!act || !g_jvm) return;

    int attached = 0;
    JNIEnv *env = runner_get_env(&attached);
    if (!env) return;
    jclass cls = (*env)->GetObjectClass(env, act);
    jmethodID mid = cls ? (*env)->GetMethodID(env, cls, "onNativeCommitSaveFile", "(Ljava/lang/String;)V") : NULL;
    if (mid) {
        jstring jp = (*env)->NewStringUTF(env, staged_path);
        (*env)->CallVoidMethod(env, act, mid, jp);
        (*env)->DeleteLocalRef(env, jp);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (cls) (*env)->DeleteLocalRef(env, cls);
    if (attached) (*g_jvm)->DetachCurrentThread(g_jvm);
}

static void cancel_pending_save_dialog(void) {
    pthread_mutex_lock(&g_save_dlg_mtx);
    g_save_dlg_result[0] = '\0';
    g_save_dlg_done = 1;
    pthread_cond_broadcast(&g_save_dlg_cond);
    pthread_mutex_unlock(&g_save_dlg_mtx);
}

static pthread_mutex_t g_gl_mtx = PTHREAD_MUTEX_INITIALIZER;
static ANativeWindow  *g_window = NULL;
static pthread_t       g_render_thread;
static int             g_render_running = 0;
static volatile int    g_render_stop = 0;
static volatile int    g_surf_w = 1;
static volatile int    g_surf_h = 1;
static volatile float  g_display_refresh_hz = 120.0f;

static uint32_t on_music_load_file(const char *abs_path, int loop, void *ud) {
    (void)ud;
    ZC_LOGI(LOG_TAG, "Loading OpenMPT audio file %s (loop=%d)", abs_path, loop);
    return zc_audio_music_load_file(abs_path, loop, g_native_lib_dir);
}

static uint32_t on_music_load_mem(const void *data, size_t size, int loop, void *ud) {
    (void)ud;
    return zc_audio_music_load_mem(data, size, loop, g_native_lib_dir);
}

static void on_music_play_ex(uint32_t handle, int order, int row, int loop,
                             int update_flags, int reset, void *ud) {
    (void)ud;
    zc_audio_music_play_ex(handle, order, row, loop, update_flags, reset);
}

static void on_music_set_pos(uint32_t handle, int order, int row, void *ud) {
    (void)ud;
    zc_audio_music_set_pos(handle, order, row);
}

static void on_music_stop(uint32_t handle, void *ud) {
    (void)ud;
    zc_audio_music_stop(handle);
}

static void on_music_pause(uint32_t handle, void *ud) {
    (void)ud;
    zc_audio_music_pause(handle);
}

static void on_music_resume(uint32_t handle, void *ud) {
    (void)ud;
    zc_audio_music_resume(handle);
}

static void on_music_free(uint32_t handle, void *ud) {
    (void)ud;
    zc_audio_music_free(handle);
}

static void on_music_set_attrs(uint32_t handle, float vol01, int set_vol,
                               float pan, int set_pan, void *ud) {
    (void)ud;
    zc_audio_music_set_attrs(handle, vol01, set_vol, pan, set_pan);
}

static int on_music_is_active(uint32_t handle, void *ud) {
    (void)ud;
    return zc_audio_music_is_active(handle);
}

static void on_music_set_global_volume(float vol01, void *ud) {
    (void)ud;
    zc_audio_music_set_global_volume(vol01);
}

static void on_music_set_global_pause(int paused, void *ud) {
    (void)ud;
    zc_audio_music_set_global_pause(paused);
}

static int on_sfx_alloc_buf(void *ud) {
    (void)ud;
    return zc_audio_sfx_alloc_buf();
}

static void on_sfx_upload(int buf_id, const void *pcm, size_t bytes,
                          int rate, int ch, int bps, void *ud) {
    (void)ud;
    zc_audio_sfx_upload(buf_id, pcm, bytes, rate, ch, bps);
}

static int on_sfx_alloc_voice(int buf_id, int rate, void *ud) {
    (void)ud;
    return zc_audio_sfx_alloc_voice(buf_id, rate);
}

static void on_sfx_play(int voice_id, int loop, void *ud) {
    (void)ud;
    zc_audio_sfx_play(voice_id, loop);
}

static void on_sfx_stop(int voice_id, void *ud) {
    (void)ud;
    zc_audio_sfx_stop(voice_id);
}

static void on_sfx_set_pos(int voice_id, uint32_t frame_pos, void *ud) {
    (void)ud;
    zc_audio_sfx_set_pos(voice_id, frame_pos);
}

static void on_sfx_set_vol(int voice_id, float vol01, void *ud) {
    (void)ud;
    zc_audio_sfx_set_vol(voice_id, vol01);
}

static void on_sfx_set_pan(int voice_id, float pan, void *ud) {
    (void)ud;
    zc_audio_sfx_set_pan(voice_id, pan);
}

static void on_sfx_set_freq(int voice_id, int freq_hz, void *ud) {
    (void)ud;
    zc_audio_sfx_set_freq(voice_id, freq_hz);
}

static void on_sfx_release(int voice_id, void *ud) {
    (void)ud;
    zc_audio_sfx_release_voice(voice_id);
}

static int on_sfx_is_playing(int voice_id, void *ud) {
    (void)ud;
    return zc_audio_sfx_is_playing(voice_id);
}

/* ========================================================================= */
/* Synchronous Native Fault Capture (ART sigchain-safe) + ADPF Hinting       */
/* ========================================================================= */

static _Thread_local sigjmp_buf g_emu_fault_jmp;
static _Thread_local volatile sig_atomic_t g_emu_fault_armed = 0;
static _Thread_local volatile sig_atomic_t g_emu_fault_sig = 0;
static _Thread_local volatile uintptr_t g_emu_fault_addr = 0;
static _Thread_local volatile int g_emu_fault_si_code = 0;
static _Thread_local volatile uint64_t g_emu_fault_host_pc = 0;
static _Thread_local volatile int g_emu_fault_has_aot_regs = 0;
static _Thread_local volatile uint32_t g_emu_fault_aot_va = 0;
static _Thread_local volatile uint32_t g_emu_fault_aot_gpr[8] = {0};

static struct sigaction g_prev_emu_sa[4];
static const int g_emu_fault_sigs[4] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL };
static pthread_once_t g_emu_sig_once = PTHREAD_ONCE_INIT;

static void emu_fault_sigaction(int sig, siginfo_t *si, void *ucontext) {
    uintptr_t faddr = si ? (uintptr_t)si->si_addr : 0u;
    int fcode = si ? si->si_code : 0;
    if (g_emu_fault_armed) {
        g_emu_fault_armed = 0;
        g_emu_fault_sig = sig;
        g_emu_fault_addr = faddr;
        g_emu_fault_si_code = fcode;
        g_emu_fault_host_pc = 0;
        g_emu_fault_has_aot_regs = 0;
        g_emu_fault_aot_va = 0;
#if defined(__aarch64__)
        if (ucontext) {
            const ucontext_t *uc = (const ucontext_t *)ucontext;
            g_emu_fault_host_pc = (uint64_t)uc->uc_mcontext.pc;
            /* Check if fault happened directly inside ARM64 AOT code (X19=ZcCpu*, X20=arena.base) */
            if (uc->uc_mcontext.regs[19] == (uint64_t)(uintptr_t)&g_runner.shim.main_cpu &&
                uc->uc_mcontext.regs[20] == (uint64_t)(uintptr_t)g_runner.shim.arena.base) {
                g_emu_fault_has_aot_regs = 1;
                g_emu_fault_aot_va = (uint32_t)uc->uc_mcontext.regs[0];
                for (int ri = 0; ri < 8; ++ri) {
                    g_emu_fault_aot_gpr[ri] = (uint32_t)uc->uc_mcontext.regs[21 + ri];
                }
            }
        }
#elif defined(__x86_64__)
        if (ucontext) {
            const ucontext_t *uc = (const ucontext_t *)ucontext;
            g_emu_fault_host_pc = (uint64_t)uc->uc_mcontext.gregs[REG_RIP];
        }
#endif
        siglongjmp(g_emu_fault_jmp, 1);
    }
    if (zc_win32_native_try_worker_fault(sig, faddr, fcode)) {
        return;
    }
    /* Chain to previous handler (preserves Android ART libsigchain for Java threads!) */
    for (int i = 0; i < 4; ++i) {
        if (g_emu_fault_sigs[i] == sig) {
            if ((g_prev_emu_sa[i].sa_flags & SA_SIGINFO) && g_prev_emu_sa[i].sa_sigaction) {
                g_prev_emu_sa[i].sa_sigaction(sig, si, ucontext);
                return;
            }
            if (g_prev_emu_sa[i].sa_handler != SIG_DFL && g_prev_emu_sa[i].sa_handler != SIG_IGN) {
                g_prev_emu_sa[i].sa_handler(sig);
                return;
            }
            break;
        }
    }
    struct sigaction dfl;
    memset(&dfl, 0, sizeof(dfl));
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    sigaction(sig, &dfl, NULL);
    raise(sig);
}

static void install_emu_fault_handlers_once(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = emu_fault_sigaction;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int i = 0; i < 4; ++i) {
        sigaction(g_emu_fault_sigs[i], &sa, &g_prev_emu_sa[i]);
    }
}

static const char *find_guest_module_for_va(const ZcWin32Native *s, uint32_t va, uint32_t *out_rva) {
    if (out_rva) *out_rva = 0u;
    if (va >= 0x00400000u && va < 0x00600000u) {
        if (out_rva) *out_rva = va - 0x00400000u;
        return "Zuma.exe";
    }
    if (s) {
        for (uint32_t i = 0; i < s->loaded_dll_count; ++i) {
            uint32_t base = s->loaded_dlls[i].image_base;
            uint32_t sz   = s->loaded_dlls[i].image_size;
            if (base && sz && va >= base && va < base + sz) {
                if (out_rva) *out_rva = va - base;
                return s->loaded_dlls[i].module_name;
            }
        }
    }
    return "unknown";
}

typedef void *(*FnAPerfGetManager)(void);
typedef void *(*FnAPerfCreateSession)(void *, const int32_t *, size_t, int64_t);
typedef int   (*FnAPerfReportWork)(void *, int64_t);
typedef void  (*FnAPerfCloseSession)(void *);

typedef struct {
    void               *lib;
    void               *session;
    FnAPerfReportWork   report_work;
    FnAPerfCloseSession close_session;
} ZcAdpfHandle;

static void adpf_init_for_current_thread(ZcAdpfHandle *h, int64_t target_ns) {
    memset(h, 0, sizeof(*h));
    void *lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return;
    FnAPerfGetManager    fn_get    = (FnAPerfGetManager)dlsym(lib, "APerformanceHint_getManager");
    FnAPerfCreateSession fn_create = (FnAPerfCreateSession)dlsym(lib, "APerformanceHint_createSession");
    FnAPerfReportWork    fn_report = (FnAPerfReportWork)dlsym(lib, "APerformanceHint_reportActualWorkDuration");
    FnAPerfCloseSession  fn_close  = (FnAPerfCloseSession)dlsym(lib, "APerformanceHint_closeSession");
    if (!fn_get || !fn_create || !fn_report || !fn_close) {
        dlclose(lib);
        return;
    }
    void *mgr = fn_get();
    if (!mgr) {
        dlclose(lib);
        return;
    }
    int32_t tid = (int32_t)syscall(SYS_gettid);
    void *sess = fn_create(mgr, &tid, 1u, target_ns);
    if (!sess) {
        dlclose(lib);
        return;
    }
    h->lib = lib;
    h->session = sess;
    h->report_work = fn_report;
    h->close_session = fn_close;
    ZC_LOGI(LOG_TAG, "ADPF PerformanceHintSession active (tid=%d, target=%.2f ms)",
            tid, (double)target_ns / 1e6);
}

static void adpf_shutdown(ZcAdpfHandle *h) {
    if (!h) return;
    if (h->session && h->close_session) h->close_session(h->session);
    if (h->lib) dlclose(h->lib);
    memset(h, 0, sizeof(*h));
}

static void *emu_thread_main(void *arg) {
    (void)arg;
    pthread_once(&g_emu_sig_once, install_emu_fault_handlers_once);

    stack_t ss, oss;
    memset(&ss, 0, sizeof(ss));
    memset(&oss, 0, sizeof(oss));
    void *alt_mem = calloc(1, 65536u);
    int altstack_ok = 0;
    if (alt_mem) {
        ss.ss_sp = alt_mem;
        ss.ss_size = 65536u;
        ss.ss_flags = 0;
        if (sigaltstack(&ss, &oss) == 0) {
            altstack_ok = 1;
        }
    }

    ZcAdpfHandle adpf;
    adpf_init_for_current_thread(&adpf, 16666667LL);
    uint64_t adpf_accum_ns = 0ULL;

    while (!g_emu_stop) {
        int rc = 0;
        int should_sleep = 0;
        uint64_t frames_before = 0;
        uint64_t frames = 0;
        uint64_t step_t0 = 0;
        uint64_t step_t1 = 0;
        pthread_mutex_lock(&g_runner_mtx);
        if (__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) {
            uint64_t step_insns = 4000000ULL;
            if (__atomic_load_n(&g_app_background, __ATOMIC_ACQUIRE)) {
                if (__atomic_exchange_n(&g_bg_pause_pending, 0, __ATOMIC_ACQ_REL)) {
                    g_bg_retried_pause = 0;
                    g_bg_post_pause_frames = 0;
                    g_bg_last_frame_id = g_runner.shim.frames_presented;
                    zc_native_runner_request_gameplay_pause(&g_runner);
                }
                /* Never suspend emulator while LoadingScreen / boot has not presented frame 1 yet */
                if (g_runner.shim.frames_presented == 0ULL) {
                    step_insns = 4000000ULL;
                } else if (!zc_native_runner_is_in_gameplay(&g_runner)) {
                    should_sleep = 1;
                } else if (zc_native_runner_is_gameplay_paused(&g_runner)) {
                    uint64_t cur_f = g_runner.shim.frames_presented;
                    if (cur_f != g_bg_last_frame_id) {
                        g_bg_post_pause_frames++;
                        g_bg_last_frame_id = cur_f;
                    }
                    if (g_bg_post_pause_frames >= 3) {
                        should_sleep = 1;
                    } else {
                        step_insns = 2000000ULL;
                    }
                } else {
                    uint64_t enter_ms = __atomic_load_n(&g_bg_enter_ms, __ATOMIC_RELAXED);
                    uint64_t now_ms = monotonic_ms();
                    uint64_t elapsed = (now_ms >= enter_ms) ? (now_ms - enter_ms) : 0ULL;
                    if (elapsed >= 120ULL && !g_bg_retried_pause) {
                        g_bg_retried_pause = 1;
                        zc_native_runner_request_gameplay_pause(&g_runner);
                    }
                    if (elapsed >= 280ULL) {
                        should_sleep = 1;
                    } else {
                        step_insns = 2000000ULL;
                    }
                }
            }
            if (!should_sleep) {
                frames_before = g_runner.shim.frames_presented;
                step_t0 = monotonic_ns();
                if (sigsetjmp(g_emu_fault_jmp, 1) == 0) {
                    g_emu_fault_armed = 1;
                    rc = zc_native_runner_step(&g_runner, step_insns);
                    g_emu_fault_armed = 0;
                } else {
                    g_emu_fault_armed = 0;
                    int fsig = (int)g_emu_fault_sig;
                    uintptr_t faddr = g_emu_fault_addr;
                    int fcode = (int)g_emu_fault_si_code;
                    uint64_t host_pc = g_emu_fault_host_pc;

                    ZcCpu *cpu = &g_runner.shim.main_cpu;
                    if (g_emu_fault_has_aot_regs) {
                        cpu->eax = g_emu_fault_aot_gpr[0];
                        cpu->ecx = g_emu_fault_aot_gpr[1];
                        cpu->edx = g_emu_fault_aot_gpr[2];
                        cpu->ebx = g_emu_fault_aot_gpr[3];
                        cpu->esp = g_emu_fault_aot_gpr[4];
                        cpu->ebp = g_emu_fault_aot_gpr[5];
                        cpu->esi = g_emu_fault_aot_gpr[6];
                        cpu->edi = g_emu_fault_aot_gpr[7];
                        if (g_emu_fault_aot_va >= 0x00400000u && g_emu_fault_aot_va < 0x7EFF0000u) {
                            cpu->eip = g_emu_fault_aot_va;
                        }
                    }

                    const char *ftitle = "Fatal Native Fault";
                    if (fsig == SIGSEGV)      ftitle = "Access Violation (SIGSEGV) (0xC0000005)";
                    else if (fsig == SIGBUS)  ftitle = "Bus Error (SIGBUS)";
                    else if (fsig == SIGFPE)  ftitle = "Arithmetic Exception (SIGFPE)";
                    else if (fsig == SIGILL)  ftitle = "Illegal Instruction (SIGILL)";

                    uint32_t mod_rva = 0u;
                    const char *mod_name = find_guest_module_for_va(&g_runner.shim, cpu->eip, &mod_rva);

                    char fsummary[256];
                    char fdetails[512];
                    uintptr_t arena_base = (uintptr_t)g_runner.shim.arena.base;
                    if (arena_base && faddr >= arena_base && faddr < arena_base + (uintptr_t)ZC_ARENA_SIZE) {
                        uint32_t guest_va = (uint32_t)(faddr - arena_base);
                        snprintf(fsummary, sizeof(fsummary),
                                 "%s accessing unmapped/protected guest VA 0x%08X in %s+0x%X (EIP=0x%08X).",
                                 ftitle, guest_va, mod_name, mod_rva, cpu->eip);
                        snprintf(fdetails, sizeof(fdetails),
                                 "Signal=%d (si_code=%d) host_pc=0x%llX host_addr=0x%llX -> guest VA 0x%08X | Module=%s+0x%X EIP=0x%08X%s.",
                                 fsig, fcode, (unsigned long long)host_pc, (unsigned long long)faddr,
                                 guest_va, mod_name, mod_rva, cpu->eip,
                                 g_emu_fault_has_aot_regs ? " (live AOT regs captured)" : "");
                    } else {
                        snprintf(fsummary, sizeof(fsummary),
                                 "%s at host address 0x%llX in %s+0x%X (EIP=0x%08X).",
                                 ftitle, (unsigned long long)faddr, mod_name, mod_rva, cpu->eip);
                        snprintf(fdetails, sizeof(fdetails),
                                 "Signal=%d (si_code=%d) host_pc=0x%llX host_addr=0x%llX | Module=%s+0x%X EIP=0x%08X.",
                                 fsig, fcode, (unsigned long long)host_pc, (unsigned long long)faddr,
                                 mod_name, mod_rva, cpu->eip);
                    }

                    snprintf(g_runner.shim.stats.last_halt_reason,
                             sizeof(g_runner.shim.stats.last_halt_reason),
                             "%s", fsummary);
                    g_runner.shim.stats.exit_code =
                        (fsig == SIGSEGV) ? 0xC0000005u : (uint32_t)(128 + fsig);
                    zc_win32_native_record_crash(&g_runner.shim, cpu, ftitle, fsummary, fdetails);
                    g_emu_exit_clean = 0;
                    g_emu_exited = 1;
                    snprintf(g_status_msg, sizeof(g_status_msg),
                             "Crash captured: %s", fsummary);
                    rc = -99;
                }
                step_t1 = monotonic_ns();
                frames = g_runner.shim.frames_presented;
                if (rc == 0 && adpf.session && adpf.report_work && frames > 0ULL) {
                    uint64_t dt = (step_t1 > step_t0) ? (step_t1 - step_t0) : 0ULL;
                    adpf_accum_ns += dt;
                    if (frames > frames_before) {
                        uint64_t df = frames - frames_before;
                        int64_t per_frame = (int64_t)(adpf_accum_ns / df);
                        if (per_frame < 1000000LL) per_frame = 1000000LL;
                        if (per_frame > 100000000LL) per_frame = 100000000LL;
                        adpf.report_work(adpf.session, per_frame);
                        adpf_accum_ns = 0ULL;
                    }
                }
                if (rc != 0 && rc != -99) {
                    const char *halt_msg = g_runner.shim.stats.last_halt_reason[0]
                        ? g_runner.shim.stats.last_halt_reason
                        : "Execution halted";
                    if (rc != 2 && !g_runner.shim.crash_pending && !g_emu_stop) {
                        zc_win32_native_record_crash(&g_runner.shim, &g_runner.shim.main_cpu,
                                                     "Fatal Runtime Error", halt_msg,
                                                     "Unexpected abnormal guest halt.");
                    }
                    g_emu_exit_clean = (rc == 2 && !g_runner.shim.crash_pending) ? 1 : 0;
                    g_emu_exited = 1;
                    snprintf(g_status_msg, sizeof(g_status_msg),
                             "Zuma.exe stopped (rc=%d, code=%u): %s",
                             rc, g_runner.shim.stats.exit_code, halt_msg);
                } else if (rc == 0 && frames == 0) {
                    snprintf(g_status_msg, sizeof(g_status_msg),
                             "Loading Zuma Deluxe... (%u DLLs | %llu API calls)",
                             g_runner.shim.loaded_dll_count,
                             (unsigned long long)g_runner.shim.stats.total_api_calls);
                } else if (rc == 0) {
                    snprintf(g_status_msg, sizeof(g_status_msg),
                             "Running %ux%u | Frames=%llu | DLLs=%u | WebP=%llu",
                             g_runner.shim.fb_w, g_runner.shim.fb_h,
                             (unsigned long long)frames,
                             g_runner.shim.loaded_dll_count,
                             (unsigned long long)g_runner.shim.webp_hijack_calls);
                }
            } else {
                adpf_accum_ns = 0ULL;
            }
        }
        pthread_mutex_unlock(&g_runner_mtx);
        if (rc != 0) {
            zc_audio_engine_shutdown();
            break;
        }
        if (should_sleep) {
            usleep(30000u);
        }
    }

    adpf_shutdown(&adpf);
    if (altstack_ok) {
        stack_t dis;
        memset(&dis, 0, sizeof(dis));
        dis.ss_flags = SS_DISABLE;
        sigaltstack(&dis, NULL);
    }
    free(alt_mem);
    return NULL;
}

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(sh, sizeof(log), NULL, log);
        ZC_LOGE(LOG_TAG, "Shader error: %s", log);
    }
    return sh;
}

static GLuint link_program(const char *vs_src, const char *fs_src) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

static void *render_thread_main(void *arg) {
    (void)arg;
    pthread_mutex_lock(&g_gl_mtx);
    ANativeWindow *win = g_window;
    pthread_mutex_unlock(&g_gl_mtx);
    if (!win) return NULL;

    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, NULL, NULL)) {
        ZC_LOGE(LOG_TAG, "eglInitialize failed: 0x%x", eglGetError());
        return NULL;
    }

    static const EGLint cfg_attrs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig cfg = NULL;
    EGLint ncfg = 0;
    if (!eglChooseConfig(dpy, cfg_attrs, &cfg, 1, &ncfg) || ncfg < 1 || !cfg) {
        ZC_LOGE(LOG_TAG, "eglChooseConfig failed: 0x%x", eglGetError());
        eglTerminate(dpy);
        return NULL;
    }

    static const EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext ctx = EGL_NO_CONTEXT;
    EGLSurface surf = EGL_NO_SURFACE;

    static const char *kVS =
        "attribute vec2 aPos;\n"
        "attribute vec2 aUv;\n"
        "varying vec2 vUv;\n"
        "void main() { gl_Position = vec4(aPos, 0.0, 1.0); vUv = aUv; }\n";
    static const char *kFS =
        "precision mediump float;\n"
        "varying vec2 vUv;\n"
        "uniform sampler2D uTex;\n"
        "void main() { gl_FragColor = vec4(texture2D(uTex, vUv).bgr, 1.0); }\n";

    GLuint prog = 0;
    GLint aPos = -1, aUv = -1, uTex = -1;
    GLuint tex = 0;
    uint32_t tex_w = 0, tex_h = 0;
    int need_gl_objects = 1;

    uint32_t *frame_buf = NULL;
    uint32_t frame_buf_cap = 0u;
    uint64_t last_fid = (uint64_t)-1;
    int prev_sw = -1, prev_sh = -1;
    int presented_once = 0;
    uint64_t last_present_ms = 0;

    while (!g_render_stop) {
        if (ctx == EGL_NO_CONTEXT || surf == EGL_NO_SURFACE) {
            pthread_mutex_lock(&g_gl_mtx);
            win = g_window;
            pthread_mutex_unlock(&g_gl_mtx);
            if (!win) {
                usleep(16000u);
                continue;
            }
            if (ctx == EGL_NO_CONTEXT) {
                ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
                if (ctx == EGL_NO_CONTEXT) {
                    ZC_LOGE(LOG_TAG, "eglCreateContext failed: 0x%x", eglGetError());
                    usleep(16000u);
                    continue;
                }
                need_gl_objects = 1;
            }
            if (surf == EGL_NO_SURFACE) {
                surf = eglCreateWindowSurface(dpy, cfg, (EGLNativeWindowType)(uintptr_t)win, NULL);
                if (surf == EGL_NO_SURFACE) {
                    ZC_LOGE(LOG_TAG, "eglCreateWindowSurface failed: 0x%x", eglGetError());
                    usleep(16000u);
                    continue;
                }
            }
            if (!eglMakeCurrent(dpy, surf, surf, ctx)) {
                ZC_LOGE(LOG_TAG, "eglMakeCurrent failed: 0x%x", eglGetError());
                eglDestroySurface(dpy, surf);
                surf = EGL_NO_SURFACE;
                usleep(16000u);
                continue;
            }
            eglSwapInterval(dpy, 1);
            prev_sw = -1;
            prev_sh = -1;
            presented_once = 0;
        }

        if (need_gl_objects) {
            if (tex) { glDeleteTextures(1, &tex); tex = 0; }
            if (prog) { glDeleteProgram(prog); prog = 0; }
            prog = link_program(kVS, kFS);
            aPos = glGetAttribLocation(prog, "aPos");
            aUv = glGetAttribLocation(prog, "aUv");
            uTex = glGetUniformLocation(prog, "uTex");
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            tex_w = 0;
            tex_h = 0;
            last_fid = (uint64_t)-1;
            need_gl_objects = 0;
        }

        int sw = g_surf_w > 0 ? g_surf_w : 1;
        int sh = g_surf_h > 0 ? g_surf_h : 1;
        int surf_resized = (sw != prev_sw || sh != prev_sh);

        uint32_t fw = 640, fh = 480;
        uint64_t fid = last_fid;
        int copy_rc = 0;
        if (__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) {
            copy_rc = zc_native_runner_wait_swap_frame(&g_runner, &frame_buf, &frame_buf_cap,
                                                       last_fid, 16u, &fw, &fh, &fid);
            if (copy_rc == 1 && frame_buf) {
                glBindTexture(GL_TEXTURE_2D, tex);
                if (fw != tex_w || fh != tex_h) {
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)fw, (GLsizei)fh,
                                 0, GL_RGBA, GL_UNSIGNED_BYTE, frame_buf);
                    tex_w = fw;
                    tex_h = fh;
                } else {
                    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)fw, (GLsizei)fh,
                                    GL_RGBA, GL_UNSIGNED_BYTE, frame_buf);
                }
                last_fid = fid;
            }
        } else {
            usleep(16000u);
        }

        uint64_t now_ms = monotonic_ms();
        int keepalive_due = (tex_w > 0 && !__atomic_load_n(&g_app_background, __ATOMIC_ACQUIRE) &&
                             (now_ms >= last_present_ms + 66ULL));
        if (copy_rc == 1 || surf_resized || !presented_once || keepalive_due) {
            prev_sw = sw;
            prev_sh = sh;
            glViewport(0, 0, sw, sh);
            glClearColor(0.05f, 0.07f, 0.10f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);

            if (tex_w > 0 && tex_h > 0) {
                float sx = (float)sw / (float)tex_w;
                float sy = (float)sh / (float)tex_h;
                float sc = sx < sy ? sx : sy;
                float rx = ((float)tex_w * sc) / (float)sw;
                float ry = ((float)tex_h * sc) / (float)sh;

                float verts[16] = {
                    -rx, -ry, 0.0f, 1.0f,
                     rx, -ry, 1.0f, 1.0f,
                    -rx,  ry, 0.0f, 0.0f,
                     rx,  ry, 1.0f, 0.0f,
                };
                glUseProgram(prog);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, tex);
                glUniform1i(uTex, 0);
                glEnableVertexAttribArray((GLuint)aPos);
                glEnableVertexAttribArray((GLuint)aUv);
                glVertexAttribPointer((GLuint)aPos, 2, GL_FLOAT, GL_FALSE, 16, verts);
                glVertexAttribPointer((GLuint)aUv, 2, GL_FLOAT, GL_FALSE, 16, verts + 2);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            }

            if (!eglSwapBuffers(dpy, surf)) {
                EGLint err = eglGetError();
                if (err == EGL_BAD_SURFACE || err == EGL_BAD_NATIVE_WINDOW || err == EGL_CONTEXT_LOST) {
                    ZC_LOGE(LOG_TAG, "eglSwapBuffers failed (0x%x); recreating EGL surface/context", err);
                    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                    if (surf != EGL_NO_SURFACE) {
                        eglDestroySurface(dpy, surf);
                        surf = EGL_NO_SURFACE;
                    }
                    if (err == EGL_CONTEXT_LOST) {
                        if (ctx != EGL_NO_CONTEXT) {
                            eglDestroyContext(dpy, ctx);
                            ctx = EGL_NO_CONTEXT;
                        }
                        tex = 0;
                        prog = 0;
                        tex_w = 0;
                        tex_h = 0;
                        need_gl_objects = 1;
                    }
                    prev_sw = -1;
                    prev_sh = -1;
                    presented_once = 0;
                    usleep(16000u);
                    continue;
                }
            } else {
                presented_once = 1;
                last_present_ms = now_ms;
            }
        }
    }

    free(frame_buf);
    if (ctx != EGL_NO_CONTEXT && surf != EGL_NO_SURFACE) {
        eglMakeCurrent(dpy, surf, surf, ctx);
        if (tex) glDeleteTextures(1, &tex);
        if (prog) glDeleteProgram(prog);
    }
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (surf != EGL_NO_SURFACE) eglDestroySurface(dpy, surf);
    if (ctx != EGL_NO_CONTEXT) eglDestroyContext(dpy, ctx);
    eglTerminate(dpy);
    return NULL;
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeSetAotCacheDir(
    JNIEnv *env, jclass cls, jstring j_cache_dir) {
    (void)cls;
    const char *cd = j_cache_dir ? (*env)->GetStringUTFChars(env, j_cache_dir, NULL) : NULL;
    zc_aot_loader_set_cache_dir(cd ? cd : "");
    if (cd) (*env)->ReleaseStringUTFChars(env, j_cache_dir, cd);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeSetActivityHost(
    JNIEnv *env, jclass cls, jobject activity) {
    (void)cls;
    pthread_mutex_lock(&g_save_dlg_mtx);
    (*env)->GetJavaVM(env, &g_jvm);
    if (g_activity_ref) {
        (*env)->DeleteGlobalRef(env, g_activity_ref);
        g_activity_ref = NULL;
    }
    if (activity) {
        g_activity_ref = (*env)->NewGlobalRef(env, activity);
    }
    pthread_mutex_unlock(&g_save_dlg_mtx);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeCompleteSaveFileDialog(
    JNIEnv *env, jclass cls, jstring j_path) {
    (void)cls;
    const char *p = j_path ? (*env)->GetStringUTFChars(env, j_path, NULL) : NULL;
    pthread_mutex_lock(&g_save_dlg_mtx);
    if (p && p[0]) {
        snprintf(g_save_dlg_result, sizeof(g_save_dlg_result), "%s", p);
    } else {
        g_save_dlg_result[0] = '\0';
    }
    g_save_dlg_done = 1;
    pthread_cond_broadcast(&g_save_dlg_cond);
    pthread_mutex_unlock(&g_save_dlg_mtx);
    if (p) (*env)->ReleaseStringUTFChars(env, j_path, p);
}

JNIEXPORT jint JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeInit(
    JNIEnv *env, jclass cls, jstring j_game_dir, jstring j_native_lib_dir,
    jint edition_lite, jint full_game_mode) {
    (void)cls;
    (void)edition_lite;
    (void)full_game_mode;

    const char *gd = (*env)->GetStringUTFChars(env, j_game_dir, NULL);
    const char *nld = (*env)->GetStringUTFChars(env, j_native_lib_dir, NULL);
    snprintf(g_game_dir, sizeof(g_game_dir), "%s", gd ? gd : "");
    snprintf(g_native_lib_dir, sizeof(g_native_lib_dir), "%s", nld ? nld : "");
    if (gd) (*env)->ReleaseStringUTFChars(env, j_game_dir, gd);
    if (nld) (*env)->ReleaseStringUTFChars(env, j_native_lib_dir, nld);

    char exe_path[1200];
    snprintf(exe_path, sizeof(exe_path), "%s/Zuma.exe", g_game_dir);
    struct stat st;
    if (stat(exe_path, &st) != 0) {
        snprintf(g_status_msg, sizeof(g_status_msg), "Zuma.exe not found in %s", g_game_dir);
        return -1;
    }

    if (g_emu_running) {
        g_emu_stop = 1;
        zc_native_runner_request_stop(&g_runner);
        pthread_join(g_emu_thread, NULL);
        g_emu_running = 0;
    }

    pthread_mutex_lock(&g_runner_mtx);
    zc_audio_set_app_paused(0);
    __atomic_store_n(&g_app_background, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_bg_pause_pending, 0, __ATOMIC_RELEASE);
    if (__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&g_runner_ready, 0, __ATOMIC_RELEASE);
        zc_native_runner_destroy(&g_runner);
    }
    zc_native_blitter_set_native_lib_dir(g_native_lib_dir);
    zc_native_runner_set_native_lib_dir(g_native_lib_dir);
    int rc = zc_native_runner_init(&g_runner, exe_path, g_game_dir, 0);
    g_emu_exit_clean = 0;
    g_emu_exited = (rc == 0) ? 0 : 1;
    if (rc == 0) {
        g_runner.shim.fb_keep_bgra = 1;
        zc_audio_engine_init(g_native_lib_dir);
        ZcNativeAudioCallbacks acb = {
            on_music_load_file,
            on_music_load_mem,
            on_music_play_ex,
            on_music_set_pos,
            on_music_stop,
            on_music_pause,
            on_music_resume,
            on_music_free,
            on_music_set_attrs,
            on_music_is_active,
            on_music_set_global_volume,
            on_music_set_global_pause,
            on_sfx_alloc_buf,
            on_sfx_upload,
            on_sfx_alloc_voice,
            on_sfx_play,
            on_sfx_stop,
            on_sfx_set_pos,
            on_sfx_set_vol,
            on_sfx_set_pan,
            on_sfx_set_freq,
            on_sfx_release,
            on_sfx_is_playing,
            NULL
        };
        zc_native_runner_set_audio_callbacks(&g_runner, &acb);
        ZcNativeSaveDialogCallbacks scb = {
            on_android_save_file_dialog,
            on_android_save_file_committed,
            NULL
        };
        zc_native_runner_set_save_dialog_callbacks(&g_runner, &scb);
        __atomic_store_n(&g_runner_ready, 1, __ATOMIC_RELEASE);
        snprintf(g_status_msg, sizeof(g_status_msg), "Loading Zuma Deluxe...");
    } else {
        snprintf(g_status_msg, sizeof(g_status_msg), "zc_native_runner_init failed (%d)", rc);
    }
    pthread_mutex_unlock(&g_runner_mtx);

    if (rc == 0) {
        g_emu_stop = 0;
        pthread_create(&g_emu_thread, NULL, emu_thread_main, NULL);
        g_emu_running = 1;
    }
    return rc;
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeSurfaceCreated(
    JNIEnv *env, jclass cls, jobject j_surface) {
    (void)cls;
    pthread_mutex_lock(&g_gl_mtx);
    if (g_render_running) {
        g_render_stop = 1;
        pthread_mutex_unlock(&g_gl_mtx);
        pthread_join(g_render_thread, NULL);
        pthread_mutex_lock(&g_gl_mtx);
        g_render_running = 0;
    }
    if (g_window) ANativeWindow_release(g_window);
    g_window = ANativeWindow_fromSurface(env, j_surface);
    g_render_stop = 0;
    if (g_window) {
        pthread_create(&g_render_thread, NULL, render_thread_main, NULL);
        g_render_running = 1;
    }
    pthread_mutex_unlock(&g_gl_mtx);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeSurfaceChanged(
    JNIEnv *env, jclass cls, jint width, jint height) {
    (void)env; (void)cls;
    g_surf_w = width > 0 ? width : 1;
    g_surf_h = height > 0 ? height : 1;
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeSetDisplayRefreshRate(
    JNIEnv *env, jclass cls, jfloat hz) {
    (void)env; (void)cls;
    if (hz >= 30.0f && hz <= 240.0f) {
        g_display_refresh_hz = hz;
    }
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeSurfaceDestroyed(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_gl_mtx);
    if (g_render_running) {
        g_render_stop = 1;
        pthread_mutex_unlock(&g_gl_mtx);
        pthread_join(g_render_thread, NULL);
        pthread_mutex_lock(&g_gl_mtx);
        g_render_running = 0;
    }
    if (g_window) {
        ANativeWindow_release(g_window);
        g_window = NULL;
    }
    pthread_mutex_unlock(&g_gl_mtx);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativePointerEventEx(
    JNIEnv *env, jclass cls, jint action, jfloat x, jfloat y, jint buttonMask) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return;
    uint32_t msg = 0x0200u; /* WM_MOUSEMOVE */
    uint32_t wp = (uint32_t)buttonMask;
    switch (action) {
        case 0: msg = 0x0200u;                   break; /* MOVE */
        case 1: msg = 0x0201u; wp |= 0x0001u;    break; /* LBUTTONDOWN */
        case 2: msg = 0x0202u; wp &= ~0x0001u;   break; /* LBUTTONUP */
        case 3: msg = 0x0204u; wp |= 0x0002u;    break; /* RBUTTONDOWN */
        case 4: msg = 0x0205u; wp &= ~0x0002u;   break; /* RBUTTONUP */
        case 5: msg = 0x0207u; wp |= 0x0010u;    break; /* MBUTTONDOWN */
        case 6: msg = 0x0208u; wp &= ~0x0010u;   break; /* MBUTTONUP */
        default: break;
    }
    zc_native_runner_push_mouse(&g_runner, (int32_t)x, (int32_t)y, msg, wp);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativePointerEvent(
    JNIEnv *env, jclass cls, jint action, jfloat x, jfloat y) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return;
    uint32_t msg = 0x0200u; /* WM_MOUSEMOVE */
    uint32_t wp = 0u;
    switch (action) {
        case 0: msg = 0x0200u; wp = 0u;      break; /* MOVE */
        case 1: msg = 0x0201u; wp = 0x0001u; break; /* LBUTTONDOWN */
        case 2: msg = 0x0202u; wp = 0u;      break; /* LBUTTONUP */
        case 3: msg = 0x0204u; wp = 0x0002u; break; /* RBUTTONDOWN */
        case 4: msg = 0x0205u; wp = 0u;      break; /* RBUTTONUP */
        case 5: msg = 0x0207u; wp = 0x0010u; break; /* MBUTTONDOWN */
        case 6: msg = 0x0208u; wp = 0u;      break; /* MBUTTONUP */
        default: break;
    }
    zc_native_runner_push_mouse(&g_runner, (int32_t)x, (int32_t)y, msg, wp);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeMouseWheel(
    JNIEnv *env, jclass cls, jfloat x, jfloat y, jint wheelDelta) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return;
    if (wheelDelta == 0) return;
    if (wheelDelta > 32767) wheelDelta = 32767;
    if (wheelDelta < -32768) wheelDelta = -32768;
    uint32_t wp = ((uint32_t)(uint16_t)(int16_t)wheelDelta) << 16;
    zc_native_runner_push_mouse(&g_runner, (int32_t)x, (int32_t)y, 0x020Au /* WM_MOUSEWHEEL */, wp);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeKeyEvent(
    JNIEnv *env, jclass cls, jint keyCode, jboolean down) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return;
    uint32_t vk = 0;
    if (keyCode == 62) vk = 0x20u;                         /* SPACE */
    else if (keyCode == 111) vk = 0x1Bu;                   /* ESCAPE */
    else if (keyCode == 66 || keyCode == 160) vk = 0x0Du;  /* ENTER / NUMPAD_ENTER */
    else if (keyCode == 67) vk = 0x08u;                    /* DEL (Backspace) */
    else if (keyCode == 61) vk = 0x09u;                    /* TAB */
    else if (keyCode == 59 || keyCode == 60) vk = 0x10u;   /* SHIFT_LEFT / SHIFT_RIGHT */
    else if (keyCode == 113 || keyCode == 114) vk = 0x11u; /* CTRL_LEFT / CTRL_RIGHT */
    else if (keyCode == 19) vk = 0x26u;                    /* DPAD_UP -> VK_UP */
    else if (keyCode == 20) vk = 0x28u;                    /* DPAD_DOWN -> VK_DOWN */
    else if (keyCode == 21) vk = 0x25u;                    /* DPAD_LEFT -> VK_LEFT */
    else if (keyCode == 22) vk = 0x27u;                    /* DPAD_RIGHT -> VK_RIGHT */
    else if (keyCode == 92) vk = 0x21u;                    /* PAGE_UP -> VK_PRIOR */
    else if (keyCode == 93) vk = 0x22u;                    /* PAGE_DOWN -> VK_NEXT */
    else if (keyCode == 122) vk = 0x24u;                   /* MOVE_HOME -> VK_HOME */
    else if (keyCode == 123) vk = 0x23u;                   /* MOVE_END -> VK_END */
    else if (keyCode == 112) vk = 0x2Eu;                   /* FORWARD_DEL -> VK_DELETE */
    else if (keyCode >= 7 && keyCode <= 16) vk = 0x30u + (uint32_t)(keyCode - 7);   /* 0-9 */
    else if (keyCode >= 29 && keyCode <= 54) vk = 0x41u + (uint32_t)(keyCode - 29); /* A-Z */
    if (vk) zc_native_runner_push_key(&g_runner, vk, down ? 1 : 0);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeCharEvent(
    JNIEnv *env, jclass cls, jint ch) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return;
    if (ch >= 0x20 && ch <= 0x7E) {
        zc_native_runner_push_char(&g_runner, (uint32_t)ch);
    }
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeSetAppActive(
    JNIEnv *env, jclass cls, jboolean active) {
    (void)env; (void)cls;
    if (!active) {
        zc_audio_set_app_paused(1);
        if (__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&g_bg_enter_ms, monotonic_ms(), __ATOMIC_RELAXED);
            __atomic_store_n(&g_bg_pause_pending, 1, __ATOMIC_RELEASE);
            __atomic_store_n(&g_app_background, 1, __ATOMIC_RELEASE);
        }
    } else {
        __atomic_store_n(&g_bg_pause_pending, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&g_app_background, 0, __ATOMIC_RELEASE);
        zc_audio_set_app_paused(0);
    }
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeIsInGameplay(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return JNI_FALSE;
    return zc_native_runner_is_in_gameplay(&g_runner) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeIsTextInputActive(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return JNI_FALSE;
    return zc_native_runner_is_text_input_active(&g_runner) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeGetStatus(
    JNIEnv *env, jclass cls) {
    (void)cls;
    return (*env)->NewStringUTF(env, g_status_msg);
}

JNIEXPORT jlong JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeGetFramesPresented(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return 0;
    return (jlong)g_runner.shim.frames_presented;
}

JNIEXPORT jint JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeGetFrameWidth(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE) || g_runner.shim.fb_w == 0) return 640;
    return (jint)g_runner.shim.fb_w;
}

JNIEXPORT jint JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeGetFrameHeight(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE) || g_runner.shim.fb_h == 0) return 480;
    return (jint)g_runner.shim.fb_h;
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeHasExited(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    return g_emu_exited ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeIsCleanExit(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    return g_emu_exit_clean ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeHasCrashReport(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return JNI_FALSE;
    return g_runner.shim.crash_pending ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeGetCrashTitle(
    JNIEnv *env, jclass cls) {
    (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return (*env)->NewStringUTF(env, "");
    return (*env)->NewStringUTF(env, g_runner.shim.crash_title);
}

JNIEXPORT jstring JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeGetCrashPath(
    JNIEnv *env, jclass cls) {
    (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return (*env)->NewStringUTF(env, "");
    return (*env)->NewStringUTF(env, g_runner.shim.crash_path);
}

JNIEXPORT jstring JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeGetCrashText(
    JNIEnv *env, jclass cls) {
    (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return (*env)->NewStringUTF(env, "");
    return (*env)->NewStringUTF(env, g_runner.shim.crash_text);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeRequestStop(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    g_emu_stop = 1;
    g_render_stop = 1;
    cancel_pending_save_dialog();
    __atomic_store_n(&g_bg_pause_pending, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_app_background, 0, __ATOMIC_RELEASE);
    if (__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) {
        zc_native_runner_request_stop(&g_runner);
    }
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeShutdown(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    pthread_mutex_lock(&g_shutdown_mtx);

    g_emu_stop = 1;
    g_render_stop = 1;
    cancel_pending_save_dialog();
    __atomic_store_n(&g_bg_pause_pending, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_app_background, 0, __ATOMIC_RELEASE);
    zc_audio_set_app_paused(0);
    if (__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) {
        zc_native_runner_request_stop(&g_runner);
    }
    zc_audio_engine_shutdown();

    pthread_mutex_lock(&g_gl_mtx);
    if (g_render_running) {
        g_render_stop = 1;
        pthread_mutex_unlock(&g_gl_mtx);
        pthread_join(g_render_thread, NULL);
        pthread_mutex_lock(&g_gl_mtx);
        g_render_running = 0;
    }
    if (g_window) {
        ANativeWindow_release(g_window);
        g_window = NULL;
    }
    pthread_mutex_unlock(&g_gl_mtx);

    if (g_emu_running) {
        pthread_join(g_emu_thread, NULL);
        g_emu_running = 0;
    }

    pthread_mutex_lock(&g_runner_mtx);
    __atomic_store_n(&g_bg_pause_pending, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_app_background, 0, __ATOMIC_RELEASE);
    if (__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&g_runner_ready, 0, __ATOMIC_RELEASE);
        zc_native_runner_destroy(&g_runner);
    }
    pthread_mutex_unlock(&g_runner_mtx);

    pthread_mutex_unlock(&g_shutdown_mtx);
}

JNIEXPORT jstring JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativePollOpenUrl(
    JNIEnv *env, jclass cls) {
    (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return NULL;
    char url[512];
    if (!zc_native_runner_poll_open_url(&g_runner, url, sizeof(url))) {
        return NULL;
    }
    return (*env)->NewStringUTF(env, url);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeSetHwPointerActive(
    JNIEnv *env, jclass cls, jboolean active) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return;
    zc_native_runner_set_hw_pointer(&g_runner, active ? 1 : 0);
}

JNIEXPORT jint JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeGetCursorGen(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return 0;
    return (jint)zc_native_runner_get_cursor_gen(&g_runner);
}

JNIEXPORT jint JNICALL
Java_com_rizkybayuu_zumadeluxe_ZumaNativeBridge_nativeGetCursorState(
    JNIEnv *env, jclass cls, jintArray metaOut, jintArray pixelsOut) {
    (void)cls;
    if (!__atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) return 0;
    int32_t mode = 0, w = 0, h = 0, hx = 0, hy = 0;
    uint32_t tmp[128 * 128];
    uint32_t cap = pixelsOut ? (uint32_t)(*env)->GetArrayLength(env, pixelsOut) : 0u;
    if (cap > 128u * 128u) cap = 128u * 128u;
    zc_native_runner_copy_cursor(&g_runner, &mode, &w, &h, &hx, &hy,
                                 pixelsOut ? tmp : NULL, cap);
    uint32_t gen = zc_native_runner_get_cursor_gen(&g_runner);
    if (metaOut && (*env)->GetArrayLength(env, metaOut) >= 6) {
        jint meta[6] = { (jint)gen, (jint)mode, (jint)w, (jint)h, (jint)hx, (jint)hy };
        (*env)->SetIntArrayRegion(env, metaOut, 0, 6, meta);
    }
    if (pixelsOut && w > 0 && h > 0) {
        jsize n = (jsize)w * (jsize)h;
        if ((uint32_t)n <= cap) {
            (*env)->SetIntArrayRegion(env, pixelsOut, 0, n, (const jint *)tmp);
        }
    }
    return (jint)gen;
}
