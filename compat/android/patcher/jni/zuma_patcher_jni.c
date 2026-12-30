#include "zc_patcher_clay_app.h"
#include "zc_clay_gles.h"
#include "../../../common/zc_android_pe_patcher.h"
#include "../../../common/zc_edition_caps.h"
#include "../../../common/zc_ico_extract.h"
#include "../../../native_runtime/zc_aot_bundle.h"
#include "../../../native_runtime/zc_aot_compiler.h"
#include "../../../native_runtime/zc_elf_emit.h"

#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "ZcPatcherJni", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "ZcPatcherJni", __VA_ARGS__)

static JavaVM *s_jvm = NULL;
static jobject s_activity_ref = NULL;
static ANativeWindow *s_window = NULL;
static char s_last_patched_exe[512] = {0};

static JNIEnv *get_env(bool *out_attached) {
    if (out_attached) *out_attached = false;
    if (!s_jvm) return NULL;
    JNIEnv *env = NULL;
    jint rc = (*s_jvm)->GetEnv(s_jvm, (void **)&env, JNI_VERSION_1_6);
    if (rc == JNI_EDETACHED) {
        if ((*s_jvm)->AttachCurrentThread(s_jvm, &env, NULL) == 0) {
            if (out_attached) *out_attached = true;
            return env;
        }
        return NULL;
    }
    return (rc == JNI_OK) ? env : NULL;
}

static void call_void_activity_method(const char *name) {
    if (!s_activity_ref) return;
    bool attached = false;
    JNIEnv *env = get_env(&attached);
    if (!env) return;
    jclass cls = (*env)->GetObjectClass(env, s_activity_ref);
    jmethodID mid = cls ? (*env)->GetMethodID(env, cls, name, "()V") : NULL;
    if (mid) (*env)->CallVoidMethod(env, s_activity_ref, mid);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (cls) (*env)->DeleteLocalRef(env, cls);
    if (attached) (*s_jvm)->DetachCurrentThread(s_jvm);
}

static void cb_browse_folder(void)      { call_void_activity_method("onNativeBrowseFolder"); }
static void cb_start_patch(void)        { call_void_activity_method("onNativeStartPatch"); }
static void cb_start_restore(void)      { call_void_activity_method("onNativeStartRestore"); }
static void cb_launch_game(void)        { call_void_activity_method("onNativeLaunchGame"); }
static void cb_req_permissions(void)    { call_void_activity_method("onNativeRequestPermissions"); }
static void cb_exit_app(void)           { call_void_activity_method("onNativeExitApp"); }

static void cb_request_text_edit(int target_id, const char *title, const char *init_val, bool numeric) {
    if (!s_activity_ref) return;
    bool attached = false;
    JNIEnv *env = get_env(&attached);
    if (!env) return;
    jclass cls = (*env)->GetObjectClass(env, s_activity_ref);
    jmethodID mid = cls ? (*env)->GetMethodID(env, cls, "onNativeRequestTextEdit",
                                              "(ILjava/lang/String;Ljava/lang/String;Z)V") : NULL;
    if (mid) {
        jstring jt = (*env)->NewStringUTF(env, title ? title : "");
        jstring jv = (*env)->NewStringUTF(env, init_val ? init_val : "");
        (*env)->CallVoidMethod(env, s_activity_ref, mid, (jint)target_id, jt, jv, (jboolean)numeric);
        (*env)->DeleteLocalRef(env, jt);
        (*env)->DeleteLocalRef(env, jv);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (cls) (*env)->DeleteLocalRef(env, cls);
    if (attached) (*s_jvm)->DetachCurrentThread(s_jvm);
}

static void cb_open_url(const char *url) {
    if (!s_activity_ref || !url) return;
    bool attached = false;
    JNIEnv *env = get_env(&attached);
    if (!env) return;
    jclass cls = (*env)->GetObjectClass(env, s_activity_ref);
    jmethodID mid = cls ? (*env)->GetMethodID(env, cls, "onNativeOpenUrl", "(Ljava/lang/String;)V") : NULL;
    if (mid) {
        jstring ju = (*env)->NewStringUTF(env, url);
        (*env)->CallVoidMethod(env, s_activity_ref, mid, ju);
        (*env)->DeleteLocalRef(env, ju);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (cls) (*env)->DeleteLocalRef(env, cls);
    if (attached) (*s_jvm)->DetachCurrentThread(s_jvm);
}

static void cb_copy_text(const char *text, const char *toast_msg) {
    if (!s_activity_ref) return;
    bool attached = false;
    JNIEnv *env = get_env(&attached);
    if (!env) return;
    jclass cls = (*env)->GetObjectClass(env, s_activity_ref);
    jmethodID mid = cls ? (*env)->GetMethodID(env, cls, "onNativeCopyText",
                                              "(Ljava/lang/String;Ljava/lang/String;)V") : NULL;
    if (mid) {
        jstring jtxt = (*env)->NewStringUTF(env, text ? text : "");
        jstring jmsg = (*env)->NewStringUTF(env, toast_msg ? toast_msg : "");
        (*env)->CallVoidMethod(env, s_activity_ref, mid, jtxt, jmsg);
        (*env)->DeleteLocalRef(env, jtxt);
        (*env)->DeleteLocalRef(env, jmsg);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (cls) (*env)->DeleteLocalRef(env, cls);
    if (attached) (*s_jvm)->DetachCurrentThread(s_jvm);
}

static void cb_repo_auth_action(int provider, int action) {
    if (!s_activity_ref) return;
    bool attached = false;
    JNIEnv *env = get_env(&attached);
    if (!env) return;
    jclass cls = (*env)->GetObjectClass(env, s_activity_ref);
    jmethodID mid = cls ? (*env)->GetMethodID(env, cls, "onNativeRepoAuthAction", "(II)V") : NULL;
    if (mid) {
        (*env)->CallVoidMethod(env, s_activity_ref, mid, (jint)provider, (jint)action);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (cls) (*env)->DeleteLocalRef(env, cls);
    if (attached) (*s_jvm)->DetachCurrentThread(s_jvm);
}

static void cb_repo_token_submitted(int provider, const char *token) {
    if (!s_activity_ref) return;
    bool attached = false;
    JNIEnv *env = get_env(&attached);
    if (!env) return;
    jclass cls = (*env)->GetObjectClass(env, s_activity_ref);
    jmethodID mid = cls ? (*env)->GetMethodID(env, cls, "onNativeRepoTokenSubmitted",
                                              "(ILjava/lang/String;)V") : NULL;
    if (mid) {
        jstring jtok = (*env)->NewStringUTF(env, token ? token : "");
        (*env)->CallVoidMethod(env, s_activity_ref, mid, (jint)provider, jtok);
        (*env)->DeleteLocalRef(env, jtok);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (cls) (*env)->DeleteLocalRef(env, cls);
    if (attached) (*s_jvm)->DetachCurrentThread(s_jvm);
}

static void cb_check_updates(bool is_manual) {
    if (!s_activity_ref) return;
    bool attached = false;
    JNIEnv *env = get_env(&attached);
    if (!env) return;
    jclass cls = (*env)->GetObjectClass(env, s_activity_ref);
    jmethodID mid = cls ? (*env)->GetMethodID(env, cls, "onNativeCheckUpdates", "(Z)V") : NULL;
    if (mid) {
        (*env)->CallVoidMethod(env, s_activity_ref, mid, is_manual ? JNI_TRUE : JNI_FALSE);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (cls) (*env)->DeleteLocalRef(env, cls);
    if (attached) (*s_jvm)->DetachCurrentThread(s_jvm);
}

static void cb_download_update(int provider, const char *download_url, const char *asset_name) {
    if (!s_activity_ref || !download_url) return;
    bool attached = false;
    JNIEnv *env = get_env(&attached);
    if (!env) return;
    jclass cls = (*env)->GetObjectClass(env, s_activity_ref);
    jmethodID mid = cls ? (*env)->GetMethodID(env, cls, "onNativeDownloadUpdate",
                                              "(ILjava/lang/String;Ljava/lang/String;)V") : NULL;
    if (mid) {
        jstring ju = (*env)->NewStringUTF(env, download_url);
        jstring ja = (*env)->NewStringUTF(env, asset_name ? asset_name : "");
        (*env)->CallVoidMethod(env, s_activity_ref, mid, (jint)provider, ju, ja);
        (*env)->DeleteLocalRef(env, ju);
        (*env)->DeleteLocalRef(env, ja);
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (cls) (*env)->DeleteLocalRef(env, cls);
    if (attached) (*s_jvm)->DetachCurrentThread(s_jvm);
}

static void native_pe_logger(const char *msg) {
    zc_patcher_app_log(msg);
}

JNIEXPORT jint JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeIsLite(JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    return ZUCOMPLELUXE_EDITION_LITE;
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeIsFullGameMode(JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    return zc_patcher_app_is_full_game_mode() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeGetAppName(JNIEnv *env, jclass cls) {
    (void)cls;
    char app_name[64] = {0};
    zc_patcher_app_get_app_name(app_name, sizeof(app_name));
    return (*env)->NewStringUTF(env, app_name[0] ? app_name : "Zuma Deluxe");
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeInitApp(
    JNIEnv *env, jclass cls, jobject activity, jstring j_config_dir, jstring j_default_dir) {
    (void)cls;
    (*env)->GetJavaVM(env, &s_jvm);
    if (s_activity_ref) {
        (*env)->DeleteGlobalRef(env, s_activity_ref);
        s_activity_ref = NULL;
    }
    if (activity) {
        s_activity_ref = (*env)->NewGlobalRef(env, activity);
    }

    const char *cfg = j_config_dir ? (*env)->GetStringUTFChars(env, j_config_dir, NULL) : NULL;
    const char *def = j_default_dir ? (*env)->GetStringUTFChars(env, j_default_dir, NULL) : NULL;

    zc_patcher_host_cbs_t cbs = {
        .on_browse_folder        = cb_browse_folder,
        .on_request_text_edit    = cb_request_text_edit,
        .on_start_patch          = cb_start_patch,
        .on_start_restore        = cb_start_restore,
        .on_launch_game          = cb_launch_game,
        .on_request_permissions  = cb_req_permissions,
        .on_open_url             = cb_open_url,
        .on_exit_app             = cb_exit_app,
        .on_copy_text            = cb_copy_text,
        .on_repo_auth_action     = cb_repo_auth_action,
        .on_repo_token_submitted = cb_repo_token_submitted,
        .on_check_updates        = cb_check_updates,
        .on_download_update      = cb_download_update
    };
    zc_patcher_app_init(ZUCOMPLELUXE_EDITION_LITE != 0, cfg ? cfg : "", def ? def : "", &cbs);

    if (cfg) (*env)->ReleaseStringUTFChars(env, j_config_dir, cfg);
    if (def) (*env)->ReleaseStringUTFChars(env, j_default_dir, def);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeUploadFontAtlas(
    JNIEnv *env, jclass cls,
    jint atlas_w, jint atlas_h, jfloat base_px,
    jfloatArray j_adv, jfloatArray j_u0, jfloatArray j_v0, jfloatArray j_u1, jfloatArray j_v1,
    jfloatArray j_gw, jfloatArray j_gh, jfloatArray j_asc, jfloatArray j_lh,
    jbyteArray j_alpha) {
    (void)cls;
    zc_font_atlas_info_t info;
    memset(&info, 0, sizeof(info));
    info.atlas_w = atlas_w;
    info.atlas_h = atlas_h;
    info.base_px_size = base_px;

    int max_tot = ZC_FONT_COUNT * ZC_ATLAS_CHAR_COUNT;
    jsize adv_len = (*env)->GetArrayLength(env, j_adv);
    int tot = (adv_len < max_tot) ? (int)adv_len : max_tot;
    if (tot < 0) tot = 0;
    jsize asc_len = (*env)->GetArrayLength(env, j_asc);
    jsize lh_len  = (*env)->GetArrayLength(env, j_lh);
    int fcnt = ZC_FONT_COUNT;
    if (asc_len < fcnt) fcnt = (int)asc_len;
    if (lh_len  < fcnt) fcnt = (int)lh_len;
    if (fcnt < 0) fcnt = 0;

    if (tot > 0) {
        (*env)->GetFloatArrayRegion(env, j_adv, 0, tot, &info.advance[0][0]);
        (*env)->GetFloatArrayRegion(env, j_u0,  0, tot, &info.u0[0][0]);
        (*env)->GetFloatArrayRegion(env, j_v0,  0, tot, &info.v0[0][0]);
        (*env)->GetFloatArrayRegion(env, j_u1,  0, tot, &info.u1[0][0]);
        (*env)->GetFloatArrayRegion(env, j_v1,  0, tot, &info.v1[0][0]);
        (*env)->GetFloatArrayRegion(env, j_gw,  0, tot, &info.gw[0][0]);
        (*env)->GetFloatArrayRegion(env, j_gh,  0, tot, &info.gh[0][0]);
    }
    if (fcnt > 0) {
        (*env)->GetFloatArrayRegion(env, j_asc, 0, fcnt, info.ascent);
        (*env)->GetFloatArrayRegion(env, j_lh,  0, fcnt, info.line_h);
    }

    jsize len = (*env)->GetArrayLength(env, j_alpha);
    jbyte *px = (*env)->GetByteArrayElements(env, j_alpha, NULL);
    if (px && len >= atlas_w * atlas_h) {
        zc_clay_gles_upload_atlas(&info, (const uint8_t *)px, false);
    }
    if (px) (*env)->ReleaseByteArrayElements(env, j_alpha, px, JNI_ABORT);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeSurfaceCreated(JNIEnv *env, jclass cls, jobject surface) {
    (void)cls;
    if (s_window) {
        zc_clay_gles_shutdown();
        ANativeWindow_release(s_window);
        s_window = NULL;
    }
    s_window = ANativeWindow_fromSurface(env, surface);
    if (s_window) {
        zc_clay_gles_init(s_window);
    }
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeSurfaceChanged(
    JNIEnv *env, jclass cls, jint width, jint height, jfloat density) {
    (void)env; (void)cls;
    zc_clay_gles_resize(width, height, density);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeSurfaceDestroyed(JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    zc_clay_gles_shutdown();
    if (s_window) {
        ANativeWindow_release(s_window);
        s_window = NULL;
    }
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeRenderFrame(JNIEnv *env, jclass cls, jfloat dt_sec) {
    (void)env; (void)cls;
    zc_patcher_app_draw_frame(dt_sec);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeOnTouch(
    JNIEnv *env, jclass cls, jint action, jfloat x, jfloat y) {
    (void)env; (void)cls;
    zc_patcher_app_on_touch(action, x, y);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeOnRightClick(
    JNIEnv *env, jclass cls, jfloat x, jfloat y) {
    (void)env; (void)cls;
    zc_patcher_app_on_right_click(x, y);
}


JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeOnScroll(
    JNIEnv *env, jclass cls, jfloat x, jfloat y, jfloat dx, jfloat dy) {
    (void)env; (void)cls;
    zc_patcher_app_on_scroll(x, y, dx, dy);
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeOnBackPressed(JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    return zc_patcher_app_on_back_pressed() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeSetPermissions(
    JNIEnv *env, jclass cls, jboolean all_files, jboolean install_unknown) {
    (void)env; (void)cls;
    zc_patcher_app_set_permissions(all_files == JNI_TRUE, install_unknown == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeSetFolder(JNIEnv *env, jclass cls, jstring j_dir) {
    (void)cls;
    if (!j_dir) return;
    const char *dir = (*env)->GetStringUTFChars(env, j_dir, NULL);
    if (dir) {
        zc_patcher_app_set_folder(dir);
        (*env)->ReleaseStringUTFChars(env, j_dir, dir);
    }
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeApplyTextEdit(
    JNIEnv *env, jclass cls, jint target_id, jstring j_text) {
    (void)cls;
    if (!j_text) return;
    const char *txt = (*env)->GetStringUTFChars(env, j_text, NULL);
    if (txt) {
        zc_patcher_app_apply_text_edit(target_id, txt);
        (*env)->ReleaseStringUTFChars(env, j_text, txt);
    }
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeLog(JNIEnv *env, jclass cls, jstring j_msg) {
    (void)cls;
    if (!j_msg) return;
    const char *msg = (*env)->GetStringUTFChars(env, j_msg, NULL);
    if (msg) {
        zc_patcher_app_log(msg);
        (*env)->ReleaseStringUTFChars(env, j_msg, msg);
    }
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeSetStatus(
    JNIEnv *env, jclass cls, jint led_kind, jstring j_status) {
    (void)cls;
    const char *st = j_status ? (*env)->GetStringUTFChars(env, j_status, NULL) : NULL;
    zc_patcher_app_set_status(led_kind, st ? st : "");
    if (st) (*env)->ReleaseStringUTFChars(env, j_status, st);
}

JNIEXPORT jstring JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeRunPePatchAndExtractIcon(
    JNIEnv *env, jclass cls, jstring j_assets_root, jstring j_out_icon_png) {
    (void)cls;
    const char *assets_root = j_assets_root ? (*env)->GetStringUTFChars(env, j_assets_root, NULL) : NULL;
    const char *out_png     = j_out_icon_png ? (*env)->GetStringUTFChars(env, j_out_icon_png, NULL) : NULL;

    char dir_path[512] = {0};
    bool is_lite = false, full_game_mode = false, official_spheres = false;
    int target_w = 1200, target_h = 675;
    bool comp_checked[ZC_COMP_COUNT];
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path),
                                    &is_lite, &full_game_mode, &official_spheres,
                                    &target_w, &target_h, comp_checked);

    zc_patcher_app_set_busy(true, "Patching Zuma.exe...");

    zc_android_patch_opts_t opts = {
        .target_dir = dir_path,
        .assets_root_dir = assets_root,
        .is_lite = is_lite,
        .full_game_mode = full_game_mode,
        .official_spheres = official_spheres,
        .width = target_w,
        .height = target_h,
        .comp_checked = comp_checked,
        .logger = native_pe_logger
    };
    zc_android_patch_result_t res;
    bool ok = zc_android_patch_game(&opts, &res);
    jstring ret = NULL;

    if (ok && out_png) {
        snprintf(s_last_patched_exe, sizeof(s_last_patched_exe), "%s", res.exe_path);
        zc_patcher_app_sync_target_conf();
        ZcExtractedPngInfo info = {0};
        int irc = zc_pe_icon_to_png(res.exe_path, out_png, 0, &info);
        if (irc != 0) {
            char err_msg[256];
            snprintf(err_msg, sizeof(err_msg), "[ERROR] Failed to extract RT_ICON from Zuma.exe (rc=%d).", irc);
            zc_patcher_app_log(err_msg);
            zc_patcher_app_set_status(3, "Icon extraction failed");
            zc_patcher_app_set_busy(false, NULL);
        } else {
            char msg[256];
            snprintf(msg, sizeof(msg), "[APK] Extracted Zuma.exe RT_ICON (%ux%u, %zu bytes).",
                     info.width, info.height, info.png_bytes);
            zc_patcher_app_log(msg);

            char cfg[1024];
            snprintf(cfg, sizeof(cfg),
                     "game_dir=%s\nmode=%s\nedition=%s\nwidth=%d\nheight=%d\n",
                     dir_path,
                     full_game_mode ? "full_game" : "patch_only",
                     is_lite ? "lite" : "full",
                     res.patched_w, res.patched_h);
            ret = (*env)->NewStringUTF(env, cfg);
        }
    } else {
        zc_patcher_app_set_status(3, res.message[0] ? res.message : "PE patching failed");
        zc_patcher_app_set_busy(false, NULL);
    }

    if (assets_root) (*env)->ReleaseStringUTFChars(env, j_assets_root, assets_root);
    if (out_png)     (*env)->ReleaseStringUTFChars(env, j_out_icon_png, out_png);
    return ret;
}

JNIEXPORT jstring JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeGetLastPatchedExePath(JNIEnv *env, jclass cls) {
    (void)cls;
    return (*env)->NewStringUTF(env, s_last_patched_exe);
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeCompileAotElf(
    JNIEnv *env, jclass cls, jstring j_exe_path, jstring j_abi, jstring j_out_elf_path) {
    (void)cls;
    const char *exe_path = j_exe_path ? (*env)->GetStringUTFChars(env, j_exe_path, NULL) : NULL;
    const char *abi      = j_abi ? (*env)->GetStringUTFChars(env, j_abi, NULL) : NULL;
    const char *out_elf  = j_out_elf_path ? (*env)->GetStringUTFChars(env, j_out_elf_path, NULL) : NULL;

    uint32_t arch = 0u;
    if (abi && strcmp(abi, "arm64-v8a") == 0) arch = ZC_AOT_ARCH_ARM64;
    else if (abi && strcmp(abi, "x86_64") == 0) arch = ZC_AOT_ARCH_X86_64;

    jboolean ok = JNI_FALSE;
    if (!exe_path || !exe_path[0] || !out_elf || !out_elf[0] || arch == 0u) {
        char emsg[256];
        snprintf(emsg, sizeof(emsg), "[ERROR] Invalid AOT compile args (abi=%s).", abi ? abi : "null");
        zc_patcher_app_log(emsg);
        zc_patcher_app_set_status(3, "AOT args invalid");
        zc_patcher_app_set_busy(false, NULL);
    } else {
        zc_patcher_app_set_busy(true, "Compiling AOT ELF (0 JIT runtime)...");
        ZcAotCompileStats st = {0};
        char err[256] = {0};
        if (zc_aot_compile_pe_to_elf(exe_path, arch, out_elf, &st, err, sizeof(err)) == 0) {
            char msg[320];
            snprintf(msg, sizeof(msg),
                     "[AOT] Translated Zuma.exe -> libzuma_aot.so (%u blocks, %u insns, %u KB ELF in %u ms, arch=%s, 0 runtime JIT).",
                     st.block_count, st.insn_count, (st.elf_bytes + 1023u) / 1024u,
                     st.elapsed_ms, abi);
            zc_patcher_app_log(msg);
            ok = JNI_TRUE;
        } else {
            char emsg[320];
            snprintf(emsg, sizeof(emsg), "[ERROR] AOT compilation failed: %s", err[0] ? err : "unknown error");
            zc_patcher_app_log(emsg);
            zc_patcher_app_set_status(3, "AOT compile failed");
            zc_patcher_app_set_busy(false, NULL);
        }
    }

    if (exe_path) (*env)->ReleaseStringUTFChars(env, j_exe_path, exe_path);
    if (abi)      (*env)->ReleaseStringUTFChars(env, j_abi, abi);
    if (out_elf)  (*env)->ReleaseStringUTFChars(env, j_out_elf_path, out_elf);
    return ok;
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeCompileAotBundle(
    JNIEnv *env, jclass cls, jstring j_exe_path, jstring j_abi, jstring j_cache_dir) {
    (void)cls;
    const char *exe_path  = j_exe_path  ? (*env)->GetStringUTFChars(env, j_exe_path, NULL)  : NULL;
    const char *abi       = j_abi       ? (*env)->GetStringUTFChars(env, j_abi, NULL)       : NULL;
    const char *cache_dir = j_cache_dir ? (*env)->GetStringUTFChars(env, j_cache_dir, NULL) : NULL;

    uint32_t arch = 0u;
    if (abi && strcmp(abi, "arm64-v8a") == 0) arch = ZC_AOT_ARCH_ARM64;
    else if (abi && strcmp(abi, "x86_64") == 0) arch = ZC_AOT_ARCH_X86_64;

    jboolean ok = JNI_FALSE;
    uint8_t file_sha[32] = {0};
    if (!exe_path || !exe_path[0] || !cache_dir || !cache_dir[0] || arch == 0u ||
        zc_sha256_file(exe_path, file_sha) != 0) {
        char emsg[256];
        snprintf(emsg, sizeof(emsg), "[ERROR] Invalid AOT bundle args (abi=%s).", abi ? abi : "null");
        zc_patcher_app_log(emsg);
        zc_patcher_app_set_status(3, "AOT args invalid");
        zc_patcher_app_set_busy(false, NULL);
    } else {
        char sha16[17];
        for (int i = 0; i < 8; ++i) {
            snprintf(sha16 + i * 2, 3, "%02x", (unsigned)file_sha[i]);
        }
        sha16[16] = '\0';
        char out_bundle[1200];
        snprintf(out_bundle, sizeof(out_bundle), "%s/zuma_%s_%s.zcaot", cache_dir, abi, sha16);

        zc_patcher_app_set_busy(true, "Compiling W^X AOT bundle...");
        ZcAotCompileStats st = {0};
        char err[256] = {0};
        if (zc_aot_compile_pe_to_bundle(exe_path, arch, out_bundle, &st, err, sizeof(err)) == 0) {
            char msg[320];
            snprintf(msg, sizeof(msg),
                     "[AOT] Compiled Zuma.exe -> W^X AOT bundle (%u blocks, %u insns, %u KB in %u ms, arch=%s).",
                     st.block_count, st.insn_count, (st.elf_bytes + 1023u) / 1024u,
                     st.elapsed_ms, abi);
            zc_patcher_app_log(msg);
            ok = JNI_TRUE;
        } else {
            char emsg[320];
            snprintf(emsg, sizeof(emsg), "[ERROR] AOT compilation failed: %s", err[0] ? err : "unknown error");
            zc_patcher_app_log(emsg);
            zc_patcher_app_set_status(3, "AOT compile failed");
            zc_patcher_app_set_busy(false, NULL);
        }
    }

    if (exe_path)  (*env)->ReleaseStringUTFChars(env, j_exe_path, exe_path);
    if (abi)       (*env)->ReleaseStringUTFChars(env, j_abi, abi);
    if (cache_dir) (*env)->ReleaseStringUTFChars(env, j_cache_dir, cache_dir);
    return ok;
}

static int aot_bundle_header_matches(const char *path, uint32_t expected_arch) {
    if (!path || !path[0]) return 0;
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    ZcAotBundleHeader hdr;
    size_t got = fread(&hdr, 1u, sizeof(hdr), fp);
    fclose(fp);
    return (got == sizeof(hdr) &&
            hdr.magic == ZC_AOT_BUNDLE_MAGIC &&
            hdr.version == ZC_AOT_BUNDLE_VERSION &&
            hdr.arch == expected_arch &&
            hdr.code_size > 0u &&
            hdr.module_count > 0u) ? 1 : 0;
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeEnsureAotBundleSilent(
    JNIEnv *env, jclass cls, jstring j_exe_path, jstring j_abi, jstring j_cache_dir) {
    (void)cls;
    const char *exe_path  = j_exe_path  ? (*env)->GetStringUTFChars(env, j_exe_path, NULL)  : NULL;
    const char *abi       = j_abi       ? (*env)->GetStringUTFChars(env, j_abi, NULL)       : NULL;
    const char *cache_dir = j_cache_dir ? (*env)->GetStringUTFChars(env, j_cache_dir, NULL) : NULL;

    uint32_t arch = 0u;
    if (abi && strcmp(abi, "arm64-v8a") == 0) arch = ZC_AOT_ARCH_ARM64;
    else if (abi && strcmp(abi, "x86_64") == 0) arch = ZC_AOT_ARCH_X86_64;

    jboolean ok = JNI_FALSE;
    uint8_t file_sha[32] = {0};
    if (exe_path && exe_path[0] && cache_dir && cache_dir[0] && arch != 0u &&
        zc_sha256_file(exe_path, file_sha) == 0) {
        char sha16[17];
        for (int i = 0; i < 8; ++i) {
            snprintf(sha16 + i * 2, 3, "%02x", (unsigned)file_sha[i]);
        }
        sha16[16] = '\0';
        char out_bundle[1200];
        char tmp_bundle[1248];
        snprintf(out_bundle, sizeof(out_bundle), "%s/zuma_%s_%s.zcaot", cache_dir, abi, sha16);

        if (aot_bundle_header_matches(out_bundle, arch)) {
            ok = JNI_TRUE;
        } else {
            snprintf(tmp_bundle, sizeof(tmp_bundle), "%s.tmp.%ld", out_bundle, (long)getpid());
            ZcAotCompileStats cst = {0};
            char err[256] = {0};
            if (zc_aot_compile_pe_to_bundle(exe_path, arch, tmp_bundle, &cst, err, sizeof(err)) == 0) {
                if (rename(tmp_bundle, out_bundle) == 0) {
                    LOGI("Silent on-demand AOT bundle ready: %s (%u blocks, %u insns, %u KB in %u ms)",
                         out_bundle, cst.block_count, cst.insn_count,
                         (cst.elf_bytes + 1023u) / 1024u, cst.elapsed_ms);
                    ok = JNI_TRUE;
                } else {
                    unlink(tmp_bundle);
                }
            } else {
                unlink(tmp_bundle);
                LOGE("Silent on-demand AOT compile failed: %s", err[0] ? err : "unknown error");
            }
        }
    }

    if (exe_path)  (*env)->ReleaseStringUTFChars(env, j_exe_path, exe_path);
    if (abi)       (*env)->ReleaseStringUTFChars(env, j_abi, abi);
    if (cache_dir) (*env)->ReleaseStringUTFChars(env, j_cache_dir, cache_dir);
    return ok;
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeFinishBusy(
    JNIEnv *env, jclass cls, jint led_kind, jstring j_status) {
    (void)cls;
    const char *st = j_status ? (*env)->GetStringUTFChars(env, j_status, NULL) : NULL;
    zc_patcher_app_set_status(led_kind, st ? st : "");
    zc_patcher_app_set_busy(false, NULL);
    if (st) (*env)->ReleaseStringUTFChars(env, j_status, st);
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeRunRestore(JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    char dir_path[512] = {0};
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path), NULL, NULL, NULL, NULL, NULL, NULL);
    zc_patcher_app_set_busy(true, "Restoring original Zuma.exe...");
    char err[256] = {0};
    bool ok = zc_android_restore_game(dir_path, native_pe_logger, err, sizeof(err));
    zc_patcher_app_set_status(ok ? 2 : 3,
                              ok ? "Original Zuma.exe restored" : (err[0] ? err : "Restore failed"));
    zc_patcher_app_set_busy(false, NULL);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeSetSystemDarkMode(
    JNIEnv *env, jclass cls, jboolean is_dark) {
    (void)env; (void)cls;
    zc_patcher_app_set_system_dark(is_dark == JNI_TRUE);
}

JNIEXPORT jint JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeGetAutoUpdateMode(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    return (jint)zc_patcher_app_get_auto_update_mode();
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeSetRepoSession(
    JNIEnv *env, jclass cls, jint provider, jboolean connected, jboolean busy,
    jboolean repo_checked, jboolean repo_ok, jstring j_user, jstring j_status, jstring j_detail) {
    (void)cls;
    const char *u = j_user   ? (*env)->GetStringUTFChars(env, j_user, NULL)   : NULL;
    const char *s = j_status ? (*env)->GetStringUTFChars(env, j_status, NULL) : NULL;
    const char *d = j_detail ? (*env)->GetStringUTFChars(env, j_detail, NULL) : NULL;
    zc_patcher_app_set_repo_session(provider, connected == JNI_TRUE, busy == JNI_TRUE,
                                    repo_checked == JNI_TRUE, repo_ok == JNI_TRUE, u, s, d);
    if (u) (*env)->ReleaseStringUTFChars(env, j_user, u);
    if (s) (*env)->ReleaseStringUTFChars(env, j_status, s);
    if (d) (*env)->ReleaseStringUTFChars(env, j_detail, d);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeSetRepoFlowState(
    JNIEnv *env, jclass cls, jint provider, jint mode, jstring j_user_code, jstring j_uri) {
    (void)cls;
    const char *uc  = j_user_code ? (*env)->GetStringUTFChars(env, j_user_code, NULL) : NULL;
    const char *uri = j_uri       ? (*env)->GetStringUTFChars(env, j_uri, NULL)       : NULL;
    zc_patcher_app_set_repo_flow_state(provider, mode, uc, uri);
    if (uc)  (*env)->ReleaseStringUTFChars(env, j_user_code, uc);
    if (uri) (*env)->ReleaseStringUTFChars(env, j_uri, uri);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeRepoPasteToken(
    JNIEnv *env, jclass cls, jint provider, jstring j_text) {
    (void)cls;
    const char *txt = j_text ? (*env)->GetStringUTFChars(env, j_text, NULL) : NULL;
    zc_patcher_app_repo_paste_token(provider, txt ? txt : "");
    if (txt) (*env)->ReleaseStringUTFChars(env, j_text, txt);
}

JNIEXPORT jstring JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeGetActiveGameDir(
    JNIEnv *env, jclass cls) {
    (void)cls;
    char dir_path[512] = {0};
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path), NULL, NULL, NULL, NULL, NULL, NULL);
    return (*env)->NewStringUTF(env, dir_path);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeSetUpdateState(
    JNIEnv *env, jclass cls, jint state, jint provider, jboolean auth_required,
    jstring j_tag, jstring j_title, jstring j_notes, jstring j_html_url,
    jstring j_dl_url, jstring j_asset, jstring j_status_msg, jint progress_pct, jboolean open_modal) {
    (void)cls;
    const char *tag  = j_tag        ? (*env)->GetStringUTFChars(env, j_tag, NULL)        : NULL;
    const char *ttl  = j_title      ? (*env)->GetStringUTFChars(env, j_title, NULL)      : NULL;
    const char *nts  = j_notes      ? (*env)->GetStringUTFChars(env, j_notes, NULL)      : NULL;
    const char *hurl = j_html_url   ? (*env)->GetStringUTFChars(env, j_html_url, NULL)   : NULL;
    const char *durl = j_dl_url     ? (*env)->GetStringUTFChars(env, j_dl_url, NULL)     : NULL;
    const char *ast  = j_asset      ? (*env)->GetStringUTFChars(env, j_asset, NULL)      : NULL;
    const char *smsg = j_status_msg ? (*env)->GetStringUTFChars(env, j_status_msg, NULL) : NULL;
    zc_patcher_app_set_update_state(state, provider, auth_required == JNI_TRUE,
                                    tag, ttl, nts, hurl, durl, ast, smsg, progress_pct,
                                    open_modal == JNI_TRUE);
    if (tag)  (*env)->ReleaseStringUTFChars(env, j_tag, tag);
    if (ttl)  (*env)->ReleaseStringUTFChars(env, j_title, ttl);
    if (nts)  (*env)->ReleaseStringUTFChars(env, j_notes, nts);
    if (hurl) (*env)->ReleaseStringUTFChars(env, j_html_url, hurl);
    if (durl) (*env)->ReleaseStringUTFChars(env, j_dl_url, durl);
    if (ast)  (*env)->ReleaseStringUTFChars(env, j_asset, ast);
    if (smsg) (*env)->ReleaseStringUTFChars(env, j_status_msg, smsg);
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeOnShortcut(
    JNIEnv *env, jclass cls, jint shortcut_id) {
    (void)env; (void)cls;
    return zc_patcher_app_on_shortcut(shortcut_id) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeConsumeAutoRepatch(
    JNIEnv *env, jclass cls, jstring j_cur_ver) {
    (void)cls;
    const char *cur_ver = j_cur_ver ? (*env)->GetStringUTFChars(env, j_cur_ver, NULL) : NULL;
    bool res = zc_patcher_app_consume_auto_repatch(false, cur_ver);
    if (cur_ver) (*env)->ReleaseStringUTFChars(env, j_cur_ver, cur_ver);
    return res ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeRecordPatchedVersion(
    JNIEnv *env, jclass cls, jstring j_cur_ver) {
    (void)cls;
    const char *cur_ver = j_cur_ver ? (*env)->GetStringUTFChars(env, j_cur_ver, NULL) : NULL;
    zc_patcher_app_record_patched_version(cur_ver);
    if (cur_ver) (*env)->ReleaseStringUTFChars(env, j_cur_ver, cur_ver);
}

JNIEXPORT void JNICALL
Java_com_rizkybayuu_zucompleluxe_PatcherNative_nativeMarkPendingAutoRepatch(
    JNIEnv *env, jclass cls) {
    (void)env; (void)cls;
    zc_patcher_app_mark_pending_auto_repatch();
}
