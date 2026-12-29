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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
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

static void *emu_thread_main(void *arg) {
    (void)arg;
    while (!g_emu_stop) {
        int rc = 0;
        int should_sleep = 0;
        uint64_t frames = 0;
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
                frames = g_runner.shim.frames_presented;
                rc = zc_native_runner_step(&g_runner, step_insns);
                frames = g_runner.shim.frames_presented;
                if (rc != 0) {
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
                } else if (frames == 0) {
                    snprintf(g_status_msg, sizeof(g_status_msg),
                             "Loading Zuma Deluxe... (%u DLLs | %llu API calls)",
                             g_runner.shim.loaded_dll_count,
                             (unsigned long long)g_runner.shim.stats.total_api_calls);
                } else {
                    snprintf(g_status_msg, sizeof(g_status_msg),
                             "Running %ux%u | Frames=%llu | DLLs=%u | WebP=%llu",
                             g_runner.shim.fb_w, g_runner.shim.fb_h,
                             (unsigned long long)frames,
                             g_runner.shim.loaded_dll_count,
                             (unsigned long long)g_runner.shim.webp_hijack_calls);
                }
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

    typedef int (*FnSetFrameRate)(ANativeWindow *, float, int8_t);
    FnSetFrameRate pSetFrameRate = (FnSetFrameRate)dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRate");
    if (pSetFrameRate) {
        float req_hz = g_display_refresh_hz;
        if (req_hz < 30.0f) req_hz = 60.0f;
        pSetFrameRate(win, req_hz, 0 /* ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT */);
    }

    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    eglInitialize(dpy, NULL, NULL);

    static const EGLint cfg_attrs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig cfg = NULL;
    EGLint ncfg = 0;
    eglChooseConfig(dpy, cfg_attrs, &cfg, 1, &ncfg);

    static const EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
    EGLSurface surf = eglCreateWindowSurface(dpy, cfg, (EGLNativeWindowType)(uintptr_t)win, NULL);
    eglMakeCurrent(dpy, surf, surf, ctx);
    eglSwapInterval(dpy, 1);

    static const char *kVS =
        "attribute vec2 aPos;\n"
        "attribute vec2 aUv;\n"
        "varying vec2 vUv;\n"
        "void main() { gl_Position = vec4(aPos, 0.0, 1.0); vUv = aUv; }\n";
    static const char *kFS =
        "precision mediump float;\n"
        "varying vec2 vUv;\n"
        "uniform sampler2D uTex;\n"
        "void main() { gl_FragColor = texture2D(uTex, vUv); }\n";

    GLuint prog = link_program(kVS, kFS);
    GLint aPos = glGetAttribLocation(prog, "aPos");
    GLint aUv = glGetAttribLocation(prog, "aUv");
    GLint uTex = glGetUniformLocation(prog, "uTex");

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    const uint32_t max_pixels = 2048u * 2048u;
    uint32_t *frame_buf = (uint32_t *)calloc(max_pixels, sizeof(uint32_t));
    uint32_t tex_w = 0, tex_h = 0;
    uint64_t last_fid = (uint64_t)-1;
    int prev_sw = -1, prev_sh = -1;
    int presented_once = 0;
    float prev_req_hz = g_display_refresh_hz;

    while (!g_render_stop) {
        if (pSetFrameRate && g_display_refresh_hz != prev_req_hz) {
            prev_req_hz = g_display_refresh_hz;
            if (prev_req_hz >= 30.0f) {
                pSetFrameRate(win, prev_req_hz, 0);
            }
        }
        int sw = g_surf_w > 0 ? g_surf_w : 1;
        int sh = g_surf_h > 0 ? g_surf_h : 1;
        int surf_resized = (sw != prev_sw || sh != prev_sh);

        uint32_t fw = 640, fh = 480;
        uint64_t fid = last_fid;
        int copy_rc = 0;
        if (frame_buf && __atomic_load_n(&g_runner_ready, __ATOMIC_ACQUIRE)) {
            copy_rc = zc_native_runner_wait_copy_frame(&g_runner, frame_buf, max_pixels,
                                                       last_fid, 16u, &fw, &fh, &fid);
            if (copy_rc == 1) {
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

        if (copy_rc == 1 || surf_resized || !presented_once) {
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

            eglSwapBuffers(dpy, surf);
            presented_once = 1;
        }
    }

    free(frame_buf);
    glDeleteTextures(1, &tex);
    glDeleteProgram(prog);
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(dpy, surf);
    eglDestroyContext(dpy, ctx);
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
