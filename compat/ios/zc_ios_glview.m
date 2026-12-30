#import "zc_ios_glview.h"
#import <AVFoundation/AVFoundation.h>
#import <OpenGLES/ES2/gl.h>
#import <OpenGLES/ES2/glext.h>
#import <QuartzCore/QuartzCore.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "../android/patcher/jni/zc_clay_gles.h"
#include "../android/patcher/jni/zc_patcher_clay_app.h"
#include "../common/zc_android_pe_patcher.h"
#include "../common/zc_edition_caps.h"
#include "../common/zc_platform.h"
#include "../linux/zc_font_atlas_ft.h"
#include "../native_runtime/zc_aot_loader.h"
#include "../native_runtime/zc_native_blitter_inject.h"
#include "../native_runtime/zc_native_runner.h"
#include "zc_ios_audio.h"

#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ZC_IOS_BOOKMARK_KEY @"ZcSavedZumaFolderBookmark"
#define ZC_IOS_MAX_FRAME_PIXELS (1920u * 1080u)

static __weak ZcIosGLView *g_active_view = nil;
static volatile int g_in_game_mode = 0;
static volatile int g_ios_app_background = 0;
static volatile int g_emu_stop = 0;
static volatile int g_emu_running = 0;
static ZcNativeRunner g_runner;
static pthread_t g_emu_thread;
static pthread_mutex_t g_runner_mtx = PTHREAD_MUTEX_INITIALIZER;
static uint32_t *g_frame_rgba = NULL;
static uint32_t g_frame_w = 0, g_frame_h = 0;
static uint64_t g_frame_id = 0;
static NSURL *g_scoped_url = nil;

static uint32_t ios_music_load_file(const char *p, int loop, void *ud) { (void)ud; return zc_audio_music_load_file(p, loop, NULL); }
static uint32_t ios_music_load_mem(const void *d, size_t s, int loop, void *ud) { (void)ud; return zc_audio_music_load_mem(d, s, loop, NULL); }
static void ios_music_play_ex(uint32_t h, int o, int r, int l, int u, int rst, void *ud) { (void)ud; zc_audio_music_play_ex(h, o, r, l, u, rst); }
static void ios_music_set_pos(uint32_t h, int o, int r, void *ud) { (void)ud; zc_audio_music_set_pos(h, o, r); }
static void ios_music_stop(uint32_t h, void *ud) { (void)ud; zc_audio_music_stop(h); }
static void ios_music_pause(uint32_t h, void *ud) { (void)ud; zc_audio_music_pause(h); }
static void ios_music_resume(uint32_t h, void *ud) { (void)ud; zc_audio_music_resume(h); }
static void ios_music_free(uint32_t h, void *ud) { (void)ud; zc_audio_music_free(h); }
static void ios_music_set_attrs(uint32_t h, float v, int sv, float p, int sp, void *ud) { (void)ud; zc_audio_music_set_attrs(h, v, sv, p, sp); }
static int  ios_music_is_active(uint32_t h, void *ud) { (void)ud; return zc_audio_music_is_active(h); }
static void ios_music_global_vol(float v, void *ud) { (void)ud; zc_audio_music_set_global_volume(v); }
static void ios_music_global_pause(int p, void *ud) { (void)ud; zc_audio_music_set_global_pause(p); }
static int  ios_sfx_alloc_buf(void *ud) { (void)ud; return zc_audio_sfx_alloc_buf(); }
static void ios_sfx_upload(int b, const void *pcm, size_t sz, int rt, int ch, int bps, void *ud) { (void)ud; zc_audio_sfx_upload(b, pcm, sz, rt, ch, bps); }
static int  ios_sfx_alloc_voice(int b, int rt, void *ud) { (void)ud; return zc_audio_sfx_alloc_voice(b, rt); }
static void ios_sfx_play(int v, int l, void *ud) { (void)ud; zc_audio_sfx_play(v, l); }
static void ios_sfx_stop(int v, void *ud) { (void)ud; zc_audio_sfx_stop(v); }
static void ios_sfx_set_pos(int v, uint32_t fp, void *ud) { (void)ud; zc_audio_sfx_set_pos(v, fp); }
static void ios_sfx_set_vol(int v, float vol, void *ud) { (void)ud; zc_audio_sfx_set_vol(v, vol); }
static void ios_sfx_set_pan(int v, float pan, void *ud) { (void)ud; zc_audio_sfx_set_pan(v, pan); }
static void ios_sfx_set_freq(int v, int hz, void *ud) { (void)ud; zc_audio_sfx_set_freq(v, hz); }
static void ios_sfx_release(int v, void *ud) { (void)ud; zc_audio_sfx_release_voice(v); }
static int  ios_sfx_is_playing(int v, void *ud) { (void)ud; return zc_audio_sfx_is_playing(v); }

static int ios_save_file_dialog(const char *suggested_name, const char *title,
                                const char *def_ext, char *out_path, size_t out_cap, void *ud) {
    (void)title; (void)ud;
    if (!out_path || out_cap == 0) return 0;
    @autoreleasepool {
        NSString *raw = (suggested_name && suggested_name[0]) ? [NSString stringWithUTF8String:suggested_name] : @"trophy_card.jpg";
        NSString *base = [raw lastPathComponent];
        if (!base || base.length == 0) base = @"trophy_card.jpg";
        NSString *ext = (def_ext && def_ext[0]) ? [NSString stringWithUTF8String:def_ext] : @"";
        if (([ext caseInsensitiveCompare:@"jpg"] == NSOrderedSame || [ext caseInsensitiveCompare:@"jpeg"] == NSOrderedSame) &&
            ![[base lowercaseString] hasSuffix:@".jpg"] && ![[base lowercaseString] hasSuffix:@".jpeg"]) {
            base = [base stringByAppendingString:@".jpg"];
        }
        NSString *expDir = [NSTemporaryDirectory() stringByAppendingPathComponent:@"zc_export"];
        [[NSFileManager defaultManager] createDirectoryAtPath:expDir withIntermediateDirectories:YES attributes:nil error:nil];
        NSString *dst = [expDir stringByAppendingPathComponent:base];
        const char *u = [dst UTF8String];
        if (!u || !u[0]) return 0;
        snprintf(out_path, out_cap, "%s", u);
        return 1;
    }
}

static void ios_save_file_committed(const char *staged_path, void *ud) {
    (void)ud;
    if (!staged_path || !staged_path[0]) return;
    NSString *pathStr = [NSString stringWithUTF8String:staged_path];
    if (!pathStr.length) return;
    dispatch_async(dispatch_get_main_queue(), ^{
        UIViewController *vc = g_active_view ? [g_active_view valueForKey:@"hostVC"] : nil;
        if (!vc) return;
        NSURL *fileURL = [NSURL fileURLWithPath:pathStr];
        if (@available(iOS 14.0, *)) {
            UIDocumentPickerViewController *picker = [[UIDocumentPickerViewController alloc] initForExportingURLs:@[fileURL] asCopy:YES];
            [vc presentViewController:picker animated:YES completion:nil];
        } else {
            UIActivityViewController *avc = [[UIActivityViewController alloc] initWithActivityItems:@[fileURL] applicationActivities:nil];
            [vc presentViewController:avc animated:YES completion:nil];
        }
    });
}

static void ios_log_cb(const char *msg) {
    if (msg && msg[0]) zc_patcher_app_log(msg);
}

static void ios_present_cb(void *ud) {
    (void)ud;
    /* Handled at end of renderTick via presentRenderbuffer:GL_RENDERBUFFER */
}

static void *ios_patch_worker(void *arg) {
    (void)arg;
    char dir_path[512] = {0};
    bool is_lite = (ZUCOMPLELUXE_EDITION_LITE != 0);
    bool full_game_mode = true, official_spheres = false;
    int tw = 1200, th = 675;
    bool comp[ZC_COMP_COUNT];
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path), &is_lite, &full_game_mode,
                                    &official_spheres, &tw, &th, comp);
    NSString *assetsDir = [[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"assets"];
    zc_android_patch_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.target_dir = dir_path;
    opts.assets_root_dir = [assetsDir UTF8String];
    opts.is_lite = is_lite;
    opts.full_game_mode = full_game_mode;
    opts.official_spheres = official_spheres;
    opts.width = tw;
    opts.height = th;
    opts.comp_checked = comp;
    opts.logger = ios_log_cb;

    zc_patcher_app_set_busy(true, "Patching Zuma Deluxe...");
    zc_android_patch_result_t res;
    memset(&res, 0, sizeof(res));
    if (zc_android_patch_game(&opts, &res)) {
        zc_patcher_app_sync_target_conf();
        zc_patcher_app_set_folder(dir_path);
        zc_patcher_app_record_patched_version("v0.9.3");
        zc_patcher_app_set_status(1, "Ready - ZuCompleluxe patch is active");
    } else {
        zc_patcher_app_set_status(3, res.message[0] ? res.message : "Patch failed");
    }
    zc_patcher_app_set_busy(false, NULL);
    return NULL;
}

static void *ios_restore_worker(void *arg) {
    (void)arg;
    char dir_path[512] = {0}, err[256] = {0};
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path), NULL, NULL, NULL, NULL, NULL, NULL);
    zc_patcher_app_set_busy(true, "Restoring original Zuma.exe...");
    if (zc_android_restore_game(dir_path, ios_log_cb, err, sizeof(err))) {
        zc_patcher_app_set_folder(dir_path);
        zc_patcher_app_set_status(2, "Original Zuma.exe restored cleanly");
    } else {
        zc_patcher_app_set_status(3, err[0] ? err : "Restore failed");
    }
    zc_patcher_app_set_busy(false, NULL);
    return NULL;
}

/* Pure-POSIX synchronous fault capture (no private Darwin register structs) */
static _Thread_local sigjmp_buf g_ios_emu_fault_jmp;
static _Thread_local volatile sig_atomic_t g_ios_emu_fault_armed = 0;
static _Thread_local volatile sig_atomic_t g_ios_emu_fault_sig = 0;
static _Thread_local volatile uintptr_t g_ios_emu_fault_addr = 0;
static _Thread_local volatile int g_ios_emu_fault_si_code = 0;
static struct sigaction g_ios_prev_sa[4];
static const int g_ios_fault_sigs[4] = { SIGSEGV, SIGBUS, SIGFPE, SIGILL };
static pthread_once_t g_ios_sig_once = PTHREAD_ONCE_INIT;

static void ios_emu_fault_sigaction(int sig, siginfo_t *si, void *ucontext) {
    uintptr_t faddr = si ? (uintptr_t)si->si_addr : 0u;
    int fcode = si ? si->si_code : 0;
    if (g_ios_emu_fault_armed) {
        g_ios_emu_fault_armed = 0;
        g_ios_emu_fault_sig = sig;
        g_ios_emu_fault_addr = faddr;
        g_ios_emu_fault_si_code = fcode;
        siglongjmp(g_ios_emu_fault_jmp, 1);
    }
    for (int i = 0; i < 4; ++i) {
        if (g_ios_fault_sigs[i] == sig) {
            if ((g_ios_prev_sa[i].sa_flags & SA_SIGINFO) && g_ios_prev_sa[i].sa_sigaction) {
                g_ios_prev_sa[i].sa_sigaction(sig, si, ucontext);
                return;
            }
            if (g_ios_prev_sa[i].sa_handler != SIG_DFL && g_ios_prev_sa[i].sa_handler != SIG_IGN) {
                g_ios_prev_sa[i].sa_handler(sig);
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

static void ios_install_emu_fault_handlers_once(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = ios_emu_fault_sigaction;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int i = 0; i < 4; ++i) {
        sigaction(g_ios_fault_sigs[i], &sa, &g_ios_prev_sa[i]);
    }
}

static void ios_present_crash_alert(NSString *title, NSString *body) {
    NSString *safeTitle = (title && title.length > 0) ? title : @"Zuma Deluxe - Fatal Error";
    NSString *safeBody = (body && body.length > 0) ? body : @"An unexpected fatal error occurred.";
    dispatch_async(dispatch_get_main_queue(), ^{
        UIView *v = g_active_view;
        UIViewController *root = v.window.rootViewController;
        while (root.presentedViewController) {
            root = root.presentedViewController;
        }
        if (!root) return;
        UIAlertController *alert = [UIAlertController alertControllerWithTitle:safeTitle
                                                                       message:safeBody
                                                                preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"Copy Crash Log"
                                                  style:UIAlertActionStyleDefault
                                                handler:^(__unused UIAlertAction *action) {
            UIPasteboard.generalPasteboard.string = safeBody;
        }]];
        [alert addAction:[UIAlertAction actionWithTitle:@"Close"
                                                  style:UIAlertActionStyleCancel
                                                handler:nil]];
        [root presentViewController:alert animated:YES completion:nil];
    });
}

static void *ios_emu_main(void *arg) {
    char *game_dir = (char *)arg;
    char exe_path[1024];
    snprintf(exe_path, sizeof(exe_path), "%s/Zuma.exe", game_dir);

    NSString *caches = [NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES) firstObject];
    NSString *aotDir = [caches stringByAppendingPathComponent:@"ZuCompleluxe/aot"];
    [[NSFileManager defaultManager] createDirectoryAtPath:aotDir withIntermediateDirectories:YES attributes:nil error:nil];
    zc_aot_loader_set_cache_dir([aotDir UTF8String]);

    zc_audio_engine_init(NULL);
    pthread_mutex_lock(&g_runner_mtx);
    int rc = zc_native_runner_init(&g_runner, exe_path, game_dir, 0);
    if (rc == 0) {
        ZcNativeAudioCallbacks acb;
        memset(&acb, 0, sizeof(acb));
        acb.on_music_load_file = ios_music_load_file;
        acb.on_music_load_mem = ios_music_load_mem;
        acb.on_music_play_ex = ios_music_play_ex;
        acb.on_music_set_pos = ios_music_set_pos;
        acb.on_music_stop = ios_music_stop;
        acb.on_music_pause = ios_music_pause;
        acb.on_music_resume = ios_music_resume;
        acb.on_music_free = ios_music_free;
        acb.on_music_set_attrs = ios_music_set_attrs;
        acb.on_music_is_active = ios_music_is_active;
        acb.on_music_set_global_volume = ios_music_global_vol;
        acb.on_music_set_global_pause = ios_music_global_pause;
        acb.on_sfx_alloc_buf = ios_sfx_alloc_buf;
        acb.on_sfx_upload = ios_sfx_upload;
        acb.on_sfx_alloc_voice = ios_sfx_alloc_voice;
        acb.on_sfx_play = ios_sfx_play;
        acb.on_sfx_stop = ios_sfx_stop;
        acb.on_sfx_set_pos = ios_sfx_set_pos;
        acb.on_sfx_set_vol = ios_sfx_set_vol;
        acb.on_sfx_set_pan = ios_sfx_set_pan;
        acb.on_sfx_set_freq = ios_sfx_set_freq;
        acb.on_sfx_release = ios_sfx_release;
        acb.on_sfx_is_playing = ios_sfx_is_playing;
        zc_native_runner_set_audio_callbacks(&g_runner, &acb);
        ZcNativeSaveDialogCallbacks scb = { ios_save_file_dialog, ios_save_file_committed, NULL };
        zc_native_runner_set_save_dialog_callbacks(&g_runner, &scb);
    }
    pthread_mutex_unlock(&g_runner_mtx);

    if (rc != 0) {
        ZC_LOGE("ZuRunneriOS", "zc_native_runner_init failed (rc=%d)", rc);
        g_in_game_mode = 0;
        g_emu_running = 0;
        zc_patcher_app_set_status(3, "Failed to launch Zuma.exe on iOS");
        free(game_dir);
        return NULL;
    }

    pthread_once(&g_ios_sig_once, ios_install_emu_fault_handlers_once);
    stack_t ios_ss, ios_oss;
    memset(&ios_ss, 0, sizeof(ios_ss));
    memset(&ios_oss, 0, sizeof(ios_oss));
    void *ios_alt_mem = calloc(1, 65536u);
    int ios_alt_ok = 0;
    if (ios_alt_mem) {
        ios_ss.ss_sp = ios_alt_mem;
        ios_ss.ss_size = 65536u;
        ios_ss.ss_flags = 0;
        if (sigaltstack(&ios_ss, &ios_oss) == 0) {
            ios_alt_ok = 1;
        }
    }

    while (!g_emu_stop) {
        if (__atomic_load_n(&g_ios_app_background, __ATOMIC_ACQUIRE) && g_runner.shim.frames_presented > 0ULL) {
            usleep(30000u);
            continue;
        }
        int sr = 0;
        if (sigsetjmp(g_ios_emu_fault_jmp, 1) == 0) {
            g_ios_emu_fault_armed = 1;
            sr = zc_native_runner_step(&g_runner, 250000ULL);
            g_ios_emu_fault_armed = 0;
        } else {
            g_ios_emu_fault_armed = 0;
            int fsig = (int)g_ios_emu_fault_sig;
            uintptr_t faddr = g_ios_emu_fault_addr;
            int fcode = (int)g_ios_emu_fault_si_code;
            const char *ftitle = "Fatal Native Fault";
            if (fsig == SIGSEGV)      ftitle = "Access Violation (SIGSEGV) (0xC0000005)";
            else if (fsig == SIGBUS)  ftitle = "Bus Error (SIGBUS)";
            else if (fsig == SIGFPE)  ftitle = "Arithmetic Exception (SIGFPE)";
            else if (fsig == SIGILL)  ftitle = "Illegal Instruction (SIGILL)";
            char fsummary[256];
            char fdetails[512];
            uintptr_t arena_base = (uintptr_t)g_runner.shim.arena.base;
            if (arena_base && faddr >= arena_base && faddr < arena_base + (uintptr_t)ZC_ARENA_SIZE) {
                uint32_t guest_va = (uint32_t)(faddr - arena_base);
                snprintf(fsummary, sizeof(fsummary),
                         "%s accessing unmapped/protected guest VA 0x%08X (EIP=0x%08X).",
                         ftitle, guest_va, g_runner.shim.main_cpu.eip);
                snprintf(fdetails, sizeof(fdetails),
                         "iOS signal=%d (si_code=%d) host_addr=0x%llX -> guest VA 0x%08X (last guest EIP=0x%08X).",
                         fsig, fcode, (unsigned long long)faddr, guest_va, g_runner.shim.main_cpu.eip);
            } else {
                snprintf(fsummary, sizeof(fsummary),
                         "%s at host address 0x%llX (last guest EIP=0x%08X).",
                         ftitle, (unsigned long long)faddr, g_runner.shim.main_cpu.eip);
                snprintf(fdetails, sizeof(fdetails),
                         "iOS signal=%d (si_code=%d) host_addr=0x%llX (last guest EIP=0x%08X).",
                         fsig, fcode, (unsigned long long)faddr, g_runner.shim.main_cpu.eip);
            }
            snprintf(g_runner.shim.stats.last_halt_reason,
                     sizeof(g_runner.shim.stats.last_halt_reason),
                     "%s", fsummary);
            g_runner.shim.stats.exit_code = (fsig == SIGSEGV) ? 0xC0000005u : (uint32_t)(128 + fsig);
            zc_win32_native_record_crash(&g_runner.shim, &g_runner.shim.main_cpu, ftitle, fsummary, fdetails);
            break;
        }
        if (sr != 0) break;
    }

    NSString *crashTitle = nil;
    NSString *crashBody = nil;
    if (g_runner.shim.crash_pending) {
        crashTitle = [NSString stringWithUTF8String:(g_runner.shim.crash_title[0] ? g_runner.shim.crash_title : "Fatal Error")];
        crashBody = [NSString stringWithUTF8String:(g_runner.shim.crash_text[0] ? g_runner.shim.crash_text : "An unexpected error occurred.")];
    }

    if (ios_alt_ok) {
        stack_t dis;
        memset(&dis, 0, sizeof(dis));
        dis.ss_flags = SS_DISABLE;
        sigaltstack(&dis, NULL);
    }
    free(ios_alt_mem);

    if (crashBody) {
        ios_present_crash_alert(crashTitle, crashBody);
    }

    pthread_mutex_lock(&g_runner_mtx);
    zc_native_runner_destroy(&g_runner);
    pthread_mutex_unlock(&g_runner_mtx);
    zc_audio_engine_shutdown();
    g_in_game_mode = 0;
    g_emu_running = 0;
    free(game_dir);
    return NULL;
}

static void cb_ios_open_url(const char *url) {
    if (!url || !url[0]) return;
    NSString *s = [NSString stringWithUTF8String:url];
    dispatch_async(dispatch_get_main_queue(), ^{
        NSURL *u = [NSURL URLWithString:s];
        if (u) [[UIApplication sharedApplication] openURL:u options:@{} completionHandler:nil];
    });
}

static void cb_ios_start_patch(void) {
    pthread_t th;
    if (pthread_create(&th, NULL, ios_patch_worker, NULL) == 0) pthread_detach(th);
}

static void cb_ios_start_restore(void) {
    pthread_t th;
    if (pthread_create(&th, NULL, ios_restore_worker, NULL) == 0) pthread_detach(th);
}

static void cb_ios_launch_game(void) {
    if (g_emu_running) return;
    char dir_path[512] = {0};
    zc_patcher_app_get_patch_params(dir_path, sizeof(dir_path), NULL, NULL, NULL, NULL, NULL, NULL);
    if (!dir_path[0]) return;
    g_emu_stop = 0;
    g_emu_running = 1;
    g_in_game_mode = 1;
    char *copy = strdup(dir_path);
    if (pthread_create(&g_emu_thread, NULL, ios_emu_main, copy) == 0) {
        pthread_detach(g_emu_thread);
    } else {
        free(copy);
        g_emu_running = 0;
        g_in_game_mode = 0;
    }
}

static void cb_ios_quit_game(void) {
    g_emu_stop = 1;
    zc_native_runner_request_stop(&g_runner);
}

static void cb_ios_browse_folder(void);
static void cb_ios_text_edit(int target_id, const char *title, const char *initial_value, bool numeric_only);

@interface ZcIosGLView ()
@property (nonatomic, strong) EAGLContext *glCtx;
@property (nonatomic, strong) CADisplayLink *displayLink;
@property (nonatomic, assign) GLuint fbo;
@property (nonatomic, assign) GLuint rbo;
@property (nonatomic, assign) GLint fbW;
@property (nonatomic, assign) GLint fbH;
@property (nonatomic, assign) GLuint quadProg;
@property (nonatomic, assign) GLuint gameTex;
@property (nonatomic, weak) UIViewController *hostVC;
@property (nonatomic, strong) UIButton *exitBtn;
@property (nonatomic, strong) UIButton *swapBtn;
@property (nonatomic, assign) BOOL gestureActive;
@property (nonatomic, assign) NSInteger maxPointers;
@property (nonatomic, assign) BOOL singleMoved;
@property (nonatomic, assign) BOOL multiDragged;
@property (nonatomic, assign) BOOL longPressFired;
@property (nonatomic, assign) BOOL touchDragging;
@property (nonatomic, assign) BOOL twoFingerActive;
@property (nonatomic, assign) BOOL twoFingerMoved;
@property (nonatomic, assign) NSTimeInterval gestureStartSec;
@property (nonatomic, assign) NSTimeInterval lastSingleTapUpSec;
@property (nonatomic, assign) CGPoint lastSingleTapPt;
@property (nonatomic, assign) CGPoint singleAnchorPt;
@property (nonatomic, assign) CGPoint multiAnchorPt;
@property (nonatomic, assign) float twoFingerStartY;
@property (nonatomic, assign) float twoFingerLastY;
@property (nonatomic, assign) float twoFingerScrollAccum;
@property (nonatomic, assign) float twoFingerMidLx;
@property (nonatomic, assign) float twoFingerMidLy;
@property (nonatomic, assign) int32_t lastGx;
@property (nonatomic, assign) int32_t lastGy;
@property (nonatomic, assign) int32_t multiGx;
@property (nonatomic, assign) int32_t multiGy;
@property (nonatomic, assign) uint32_t pendingClickUpMsg;
@property (nonatomic, assign) int32_t pendingClickUpGx;
@property (nonatomic, assign) int32_t pendingClickUpGy;
@property (nonatomic, assign) uint64_t pendingClickUpGen;
@property (nonatomic, strong) NSTimer *longPressTimer;
@property (nonatomic, strong) NSTimer *multiLongPressTimer;
@property (nonatomic, assign) uint32_t lastLayoutFrameW;
@property (nonatomic, assign) uint32_t lastLayoutFrameH;
@end

static const NSTimeInterval kIosLongPressSec     = 0.42;
static const NSTimeInterval kIosMultiTapMaxSec   = 0.45;
static const NSTimeInterval kIosTapDragWindowSec = 0.32;
static const NSTimeInterval kIosTapMaxDurSec     = 0.28;
static const NSTimeInterval kIosClickHoldSec     = 0.05;
static const CGFloat        kIosSingleSlopPt     = 14.0;
static const CGFloat        kIosMultiSlopPt      = 18.0;
static const CGFloat        kIosTapDragSlopPt    = 36.0;

static void ios_trigger_haptic(BOOL medium) {
    if (@available(iOS 10.0, *)) {
        UIImpactFeedbackGenerator *gen = [[UIImpactFeedbackGenerator alloc]
            initWithStyle:(medium ? UIImpactFeedbackStyleMedium : UIImpactFeedbackStyleLight)];
        [gen impactOccurred];
    }
}

static const char *kQuadVert =
    "attribute vec2 aPos;\nattribute vec2 aUv;\nvarying vec2 vUv;\n"
    "void main(){ vUv = aUv; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
static const char *kQuadFrag =
    "precision mediump float;\nvarying vec2 vUv;\nuniform sampler2D uTex;\n"
    "void main(){ gl_FragColor = texture2D(uTex, vUv); }\n";

static GLuint compile_gl_shader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    return s;
}

@implementation ZcIosGLView

+ (Class)layerClass {
    return [CAEAGLLayer class];
}

- (instancetype)initWithFrame:(CGRect)frame {
    if ((self = [super initWithFrame:frame])) {
        g_active_view = self;
        self.multipleTouchEnabled = YES;
        CAEAGLLayer *layer = (CAEAGLLayer *)self.layer;
        layer.opaque = YES;
        layer.drawableProperties = @{
            kEAGLDrawablePropertyRetainedBacking: @NO,
            kEAGLDrawablePropertyColorFormat: kEAGLColorFormatRGBA8
        };
        self.contentScaleFactor = [UIScreen mainScreen].scale;
        self.glCtx = [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES2];
        [EAGLContext setCurrentContext:self.glCtx];

        glGenFramebuffers(1, &_fbo);
        glGenRenderbuffers(1, &_rbo);
        glBindFramebuffer(GL_FRAMEBUFFER, _fbo);
        glBindRenderbuffer(GL_RENDERBUFFER, _rbo);
        [self.glCtx renderbufferStorage:GL_RENDERBUFFER fromDrawable:layer];
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, _rbo);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &_fbW);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &_fbH);

        GLuint vs = compile_gl_shader(GL_VERTEX_SHADER, kQuadVert);
        GLuint fs = compile_gl_shader(GL_FRAGMENT_SHADER, kQuadFrag);
        _quadProg = glCreateProgram();
        glAttachShader(_quadProg, vs);
        glAttachShader(_quadProg, fs);
        glBindAttribLocation(_quadProg, 0, "aPos");
        glBindAttribLocation(_quadProg, 1, "aUv");
        glLinkProgram(_quadProg);
        glDeleteShader(vs);
        glDeleteShader(fs);
        glGenTextures(1, &_gameTex);

        if (!g_frame_rgba) {
            g_frame_rgba = (uint32_t *)calloc(ZC_IOS_MAX_FRAME_PIXELS, sizeof(uint32_t));
        }

        zc_clay_gles_set_ios_present_cb(ios_present_cb, (__bridge void *)self);
        zc_clay_gles_init_ios(_fbW, _fbH, (float)self.contentScaleFactor);
        NSString *fontDir = [[[NSBundle mainBundle] resourcePath] stringByAppendingPathComponent:@"assets/fonts"];
        zc_font_atlas_init_ft([fontDir UTF8String]);

        NSString *docs = [NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES) firstObject];
        NSString *appSup = [[NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES) firstObject]
                            stringByAppendingPathComponent:@"ZuCompleluxe"];
        [[NSFileManager defaultManager] createDirectoryAtPath:appSup withIntermediateDirectories:YES attributes:nil error:nil];

        NSString *defDir = docs;
        NSData *bm = [[NSUserDefaults standardUserDefaults] dataForKey:ZC_IOS_BOOKMARK_KEY];
        if (bm) {
            BOOL stale = NO;
            NSURL *restored = [NSURL URLByResolvingBookmarkData:bm options:0 relativeToURL:nil
                                            bookmarkDataIsStale:&stale error:nil];
            if (restored && [restored startAccessingSecurityScopedResource]) {
                g_scoped_url = restored;
                defDir = restored.path;
            }
        }

        zc_patcher_host_cbs_t cbs;
        memset(&cbs, 0, sizeof(cbs));
        cbs.on_browse_folder = cb_ios_browse_folder;
        cbs.on_request_text_edit = cb_ios_text_edit;
        cbs.on_start_patch = cb_ios_start_patch;
        cbs.on_start_restore = cb_ios_start_restore;
        cbs.on_launch_game = cb_ios_launch_game;
        cbs.on_quit_game = cb_ios_quit_game;
        cbs.on_open_url = cb_ios_open_url;
        zc_patcher_app_init(ZUCOMPLELUXE_EDITION_LITE != 0, [appSup UTF8String], [defDir UTF8String], &cbs);
        zc_patcher_app_set_permissions(true, true);
        if (@available(iOS 13.0, *)) {
            zc_patcher_app_set_system_dark(self.traitCollection.userInterfaceStyle == UIUserInterfaceStyleDark);
        }

        _exitBtn = [UIButton buttonWithType:UIButtonTypeSystem];
        [_exitBtn setTitle:@"Menu" forState:UIControlStateNormal];
        [_exitBtn setTitleColor:[UIColor whiteColor] forState:UIControlStateNormal];
        _exitBtn.backgroundColor = [UIColor colorWithWhite:0.0 alpha:0.55];
        _exitBtn.layer.cornerRadius = 8.0;
        _exitBtn.frame = CGRectMake(14, 14, 68, 34);
        _exitBtn.hidden = YES;
        [_exitBtn addTarget:self action:@selector(onTapExitGame) forControlEvents:UIControlEventTouchUpInside];
        [self addSubview:_exitBtn];

        _swapBtn = [UIButton buttonWithType:UIButtonTypeSystem];
        [_swapBtn setTitle:@"Swap" forState:UIControlStateNormal];
        [_swapBtn setTitleColor:[UIColor whiteColor] forState:UIControlStateNormal];
        _swapBtn.backgroundColor = [UIColor colorWithRed:0.15 green:0.45 blue:0.85 alpha:0.75];
        _swapBtn.layer.cornerRadius = 28.0;
        _swapBtn.hidden = YES;
        [_swapBtn addTarget:self action:@selector(onTapSwapBall) forControlEvents:UIControlEventTouchUpInside];
        [self addSubview:_swapBtn];
    }
    return self;
}

- (void)setPresentationController:(UIViewController *)vc {
    self.hostVC = vc;
}

- (void)layoutSubviews {
    [super layoutSubviews];
    if (!self.glCtx) return;
    [EAGLContext setCurrentContext:self.glCtx];
    glBindRenderbuffer(GL_RENDERBUFFER, _rbo);
    [self.glCtx renderbufferStorage:GL_RENDERBUFFER fromDrawable:(CAEAGLLayer *)self.layer];
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &_fbW);
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &_fbH);
    zc_clay_gles_resize(_fbW, _fbH, (float)self.contentScaleFactor);
    [self layoutGameOverlayButtons];
}

- (void)dealloc {
    [self cancelLongPressTimers];
    [self flushPendingClickUp];
}

- (void)cancelLongPressTimers {
    if (_longPressTimer) {
        [_longPressTimer invalidate];
        _longPressTimer = nil;
    }
    if (_multiLongPressTimer) {
        [_multiLongPressTimer invalidate];
        _multiLongPressTimer = nil;
    }
}

- (void)flushPendingClickUp {
    if (_pendingClickUpMsg != 0) {
        uint32_t msg = _pendingClickUpMsg;
        int32_t gx = _pendingClickUpGx;
        int32_t gy = _pendingClickUpGy;
        _pendingClickUpMsg = 0;
        _pendingClickUpGen++;
        zc_native_runner_push_mouse(&g_runner, gx, gy, msg, 0u);
    }
}

- (void)fireGameMouseClickDown:(uint32_t)downMsg downFlags:(uint32_t)downFlags upMsg:(uint32_t)upMsg x:(int32_t)gx y:(int32_t)gy {
    [self flushPendingClickUp];
    zc_native_runner_push_mouse(&g_runner, gx, gy, 0x0200u /* WM_MOUSEMOVE */, 0u);
    zc_native_runner_push_mouse(&g_runner, gx, gy, downMsg, downFlags);
    _pendingClickUpMsg = upMsg;
    _pendingClickUpGx = gx;
    _pendingClickUpGy = gy;
    uint64_t gen = ++_pendingClickUpGen;
    __weak typeof(self) weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(kIosClickHoldSec * NSEC_PER_SEC)),
                   dispatch_get_main_queue(), ^{
        __strong typeof(weakSelf) ss = weakSelf;
        if (!ss || ss->_pendingClickUpGen != gen || ss->_pendingClickUpMsg == 0) return;
        uint32_t um = ss->_pendingClickUpMsg;
        int32_t ux = ss->_pendingClickUpGx;
        int32_t uy = ss->_pendingClickUpGy;
        ss->_pendingClickUpMsg = 0;
        if (g_in_game_mode) {
            zc_native_runner_push_mouse(&g_runner, ux, uy, um, 0u);
        }
    });
}

- (void)releaseTouchDragIfActive {
    if (_touchDragging) {
        _touchDragging = NO;
        zc_native_runner_push_mouse(&g_runner, _lastGx, _lastGy, 0x0202u /* WM_LBUTTONUP */, 0u);
    }
}

- (void)layoutGameOverlayButtons {
    CGFloat bw = self.bounds.size.width;
    CGFloat bh = self.bounds.size.height;
    if (bw <= 0.0 || bh <= 0.0) return;
    CGFloat gw = (CGFloat)(g_frame_w > 0 ? g_frame_w : 640u);
    CGFloat gh = (CGFloat)(g_frame_h > 0 ? g_frame_h : 480u);
    CGFloat ga = gw / gh;
    CGFloat sa = bw / bh;
    CGFloat rw = (sa > ga) ? (bh * ga) : bw;
    CGFloat ox = (bw - rw) * 0.5;
    if (ox >= 72.0) {
        _exitBtn.frame = CGRectMake(8.0, 10.0, 58.0, 28.0);
    } else {
        _exitBtn.frame = CGRectMake(bw - 64.0, bh - 34.0, 56.0, 26.0);
    }
    _swapBtn.frame = CGRectMake(bw - 68.0, bh - 98.0, 54.0, 54.0);
    _lastLayoutFrameW = g_frame_w;
    _lastLayoutFrameH = g_frame_h;
}

- (void)onGameSingleLongPress:(NSTimer *)timer {
    (void)timer;
    _longPressTimer = nil;
    if (!g_in_game_mode || !_gestureActive || _maxPointers != 1 || _singleMoved || _longPressFired || _touchDragging) {
        return;
    }
    _longPressFired = YES;
    _lastSingleTapUpSec = 0.0;
    ios_trigger_haptic(YES);
    [self fireGameMouseClickDown:0x0204u /* WM_RBUTTONDOWN */ downFlags:2u upMsg:0x0205u /* WM_RBUTTONUP */ x:_lastGx y:_lastGy];
}

- (void)onGameMultiLongPress:(NSTimer *)timer {
    (void)timer;
    _multiLongPressTimer = nil;
    if (!g_in_game_mode || !_gestureActive || _maxPointers != 2 || _multiDragged || _longPressFired) {
        return;
    }
    _longPressFired = YES;
    _lastSingleTapUpSec = 0.0;
    ios_trigger_haptic(YES);
    [self fireGameMouseClickDown:0x0207u /* WM_MBUTTONDOWN */ downFlags:0x0010u upMsg:0x0208u /* WM_MBUTTONUP */ x:_multiGx y:_multiGy];
}

- (void)onUiSingleLongPress:(NSTimer *)timer {
    (void)timer;
    _longPressTimer = nil;
    if (g_in_game_mode || !_gestureActive || _singleMoved || _longPressFired) {
        return;
    }
    _longPressFired = YES;
    float sc = (float)self.contentScaleFactor;
    float px = (float)_singleAnchorPt.x * sc;
    float py = (float)_singleAnchorPt.y * sc;
    ios_trigger_haptic(YES);
    zc_patcher_app_on_touch(3, px, py);
    zc_patcher_app_on_right_click(px, py);
}

- (void)onTapExitGame {
    cb_ios_quit_game();
}

- (void)onTapSwapBall {
    if (g_in_game_mode) {
        zc_native_runner_push_mouse(&g_runner, 320, 240, 0x0204u /* WM_RBUTTONDOWN */, 2u);
        zc_native_runner_push_mouse(&g_runner, 320, 240, 0x0205u /* WM_RBUTTONUP */, 0u);
    }
}

- (void)applyPickedFolderURL:(NSURL *)url {
    if (!url) return;
    if (g_scoped_url) {
        [g_scoped_url stopAccessingSecurityScopedResource];
        g_scoped_url = nil;
    }
    if ([url startAccessingSecurityScopedResource]) {
        g_scoped_url = url;
        NSData *bm = [url bookmarkDataWithOptions:NSURLBookmarkCreationMinimalBookmark
                   includingResourceValuesForKeys:nil relativeToURL:nil error:nil];
        if (bm) {
            [[NSUserDefaults standardUserDefaults] setObject:bm forKey:ZC_IOS_BOOKMARK_KEY];
        }
    }
    const char *path = [url.path UTF8String];
    if (path && path[0]) {
        zc_patcher_app_set_folder(path);
    }
}

- (void)startDisplayLoop {
    if (_displayLink) return;
    _displayLink = [CADisplayLink displayLinkWithTarget:self selector:@selector(renderTick)];
    [_displayLink addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
}

- (void)stopDisplayLoop {
    [_displayLink invalidate];
    _displayLink = nil;
}

- (void)handleAppDidEnterBackground {
    [self cancelLongPressTimers];
    if (g_in_game_mode) {
        [self releaseTouchDragIfActive];
    }
    __atomic_store_n(&g_ios_app_background, 1, __ATOMIC_RELEASE);
    zc_audio_set_app_paused(1);
    if (g_in_game_mode) zc_native_runner_request_gameplay_pause(&g_runner);
    [self stopDisplayLoop];
    if (self.glCtx) {
        [EAGLContext setCurrentContext:self.glCtx];
        glFinish();
    }
}

- (void)handleAppWillEnterForeground {
    __atomic_store_n(&g_ios_app_background, 0, __ATOMIC_RELEASE);
    zc_audio_set_app_paused(0);
    [self startDisplayLoop];
}

- (void)renderGameFrame {
    uint32_t nw = 0, nh = 0;
    uint64_t nid = g_frame_id;
    if (zc_native_runner_copy_frame(&g_runner, g_frame_rgba, ZC_IOS_MAX_FRAME_PIXELS, &nw, &nh, &nid) == 0 &&
        nw > 0 && nh > 0) {
        g_frame_w = nw;
        g_frame_h = nh;
        g_frame_id = nid;
        if (_lastLayoutFrameW != nw || _lastLayoutFrameH != nh) {
            [self layoutGameOverlayButtons];
        }
        glBindTexture(GL_TEXTURE_2D, _gameTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)nw, (GLsizei)nh, 0, GL_RGBA, GL_UNSIGNED_BYTE, g_frame_rgba);
    }
    glViewport(0, 0, _fbW, _fbH);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (g_frame_w > 0 && g_frame_h > 0) {
        float ga = (float)g_frame_w / (float)g_frame_h;
        float sa = (float)_fbW / (float)(_fbH > 0 ? _fbH : 1);
        float sx = (sa > ga) ? (ga / sa) : 1.0f;
        float sy = (sa > ga) ? 1.0f : (sa / ga);
        float verts[] = {
            -sx, -sy, 0.0f, 1.0f,
             sx, -sy, 1.0f, 1.0f,
            -sx,  sy, 0.0f, 0.0f,
             sx,  sy, 1.0f, 0.0f
        };
        glUseProgram(_quadProg);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _gameTex);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, verts);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, verts + 2);
        glEnableVertexAttribArray(1);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

- (void)renderTick {
    [EAGLContext setCurrentContext:self.glCtx];
    glBindFramebuffer(GL_FRAMEBUFFER, _fbo);
    glBindRenderbuffer(GL_RENDERBUFFER, _rbo);

    BOOL inGame = (g_in_game_mode != 0);
    _exitBtn.hidden = !inGame;
    _swapBtn.hidden = !(inGame && zc_native_runner_is_in_gameplay(&g_runner));

    if (inGame) {
        [self renderGameFrame];
    } else {
        zc_patcher_app_draw_frame(1.0f / 60.0f);
    }
    [self.glCtx presentRenderbuffer:GL_RENDERBUFFER];
}

- (void)mapTouchPoint:(CGPoint)pt toGuestX:(int32_t *)gx y:(int32_t *)gy {
    float bw = (float)self.bounds.size.width;
    float bh = (float)self.bounds.size.height;
    float gw = (float)(g_frame_w > 0 ? g_frame_w : 640);
    float gh = (float)(g_frame_h > 0 ? g_frame_h : 480);
    float ga = gw / gh, sa = bw / (bh > 0.0f ? bh : 1.0f);
    float rw = (sa > ga) ? (bh * ga) : bw;
    float rh = (sa > ga) ? bh : (bw / ga);
    float ox = (bw - rw) * 0.5f, oy = (bh - rh) * 0.5f;
    float nx = (float)(pt.x - ox) / (rw > 0.0f ? rw : 1.0f);
    float ny = (float)(pt.y - oy) / (rh > 0.0f ? rh : 1.0f);
    if (nx < 0.0f) nx = 0.0f; if (nx > 1.0f) nx = 1.0f;
    if (ny < 0.0f) ny = 0.0f; if (ny > 1.0f) ny = 1.0f;
    *gx = (int32_t)(nx * gw);
    *gy = (int32_t)(ny * gh);
}

- (void)computeActiveTouchesMidpoint:(UIEvent *)event outPoint:(CGPoint *)outPt outCount:(NSInteger *)outCount {
    float sx = 0.0f, sy = 0.0f;
    NSInteger n = 0;
    for (UITouch *ut in event.allTouches) {
        if (ut.phase == UITouchPhaseEnded || ut.phase == UITouchPhaseCancelled) continue;
        CGPoint p = [ut locationInView:self];
        sx += (float)p.x;
        sy += (float)p.y;
        n++;
    }
    if (outCount) *outCount = n;
    if (outPt) *outPt = (n > 0) ? CGPointMake(sx / (float)n, sy / (float)n) : CGPointZero;
}

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    CGPoint mid; NSInteger activeCount = 0;
    [self computeActiveTouchesMidpoint:event outPoint:&mid outCount:&activeCount];
    NSTimeInterval now = CACurrentMediaTime();
    if (g_in_game_mode) {
        if (activeCount == 1) {
            [self cancelLongPressTimers];
            [self releaseTouchDragIfActive];
            UITouch *t = [touches anyObject];
            CGPoint pt = [t locationInView:self];
            int32_t gx = 0, gy = 0;
            [self mapTouchPoint:pt toGuestX:&gx y:&gy];
            _gestureActive = YES;
            _maxPointers = 1;
            _singleMoved = NO;
            _multiDragged = NO;
            _longPressFired = NO;
            _twoFingerActive = NO;
            _twoFingerMoved = NO;
            _gestureStartSec = now;
            _singleAnchorPt = pt;
            _lastGx = gx;
            _lastGy = gy;
            _multiGx = gx;
            _multiGy = gy;

            CGFloat tdx = pt.x - _lastSingleTapPt.x;
            CGFloat tdy = pt.y - _lastSingleTapPt.y;
            if (_lastSingleTapUpSec > 0.0
                && (now - _lastSingleTapUpSec <= kIosTapDragWindowSec)
                && (tdx * tdx + tdy * tdy <= kIosTapDragSlopPt * kIosTapDragSlopPt)) {
                [self flushPendingClickUp];
                _touchDragging = YES;
                _lastSingleTapUpSec = 0.0;
                zc_native_runner_push_mouse(&g_runner, gx, gy, 0x0200u /* WM_MOUSEMOVE */, 0u);
                zc_native_runner_push_mouse(&g_runner, gx, gy, 0x0201u /* WM_LBUTTONDOWN */, 1u);
                return;
            }
            zc_native_runner_push_mouse(&g_runner, gx, gy, 0x0200u /* WM_MOUSEMOVE */, 0u);
            _longPressTimer = [NSTimer scheduledTimerWithTimeInterval:kIosLongPressSec
                                                               target:self
                                                             selector:@selector(onGameSingleLongPress:)
                                                             userInfo:nil
                                                              repeats:NO];
            return;
        }
        if (!_gestureActive) return;
        [self cancelLongPressTimers];
        [self releaseTouchDragIfActive];
        if (activeCount > _maxPointers) _maxPointers = activeCount;
        _lastSingleTapUpSec = 0.0;
        _twoFingerActive = YES;
        _multiAnchorPt = mid;
        _twoFingerStartY = (float)mid.y;
        _twoFingerLastY = (float)mid.y;
        _twoFingerScrollAccum = 0.0f;
        int32_t gx = 0, gy = 0;
        [self mapTouchPoint:mid toGuestX:&gx y:&gy];
        _multiGx = gx;
        _multiGy = gy;
        if (_maxPointers == 2 && !_multiDragged && !_longPressFired) {
            _multiLongPressTimer = [NSTimer scheduledTimerWithTimeInterval:kIosLongPressSec
                                                                    target:self
                                                                  selector:@selector(onGameMultiLongPress:)
                                                                  userInfo:nil
                                                                   repeats:NO];
        }
    } else {
        if (activeCount >= 2) {
            [self cancelLongPressTimers];
            return;
        }
        [self cancelLongPressTimers];
        UITouch *t = [touches anyObject];
        CGPoint pt = [t locationInView:self];
        float sc = (float)self.contentScaleFactor;
        _gestureActive = YES;
        _singleMoved = NO;
        _longPressFired = NO;
        _singleAnchorPt = pt;
        zc_patcher_app_on_touch(0, (float)pt.x * sc, (float)pt.y * sc);
        _longPressTimer = [NSTimer scheduledTimerWithTimeInterval:kIosLongPressSec
                                                           target:self
                                                         selector:@selector(onUiSingleLongPress:)
                                                         userInfo:nil
                                                          repeats:NO];
    }
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    if (g_in_game_mode) {
        if (!_gestureActive) return;
        CGPoint mid; NSInteger activeCount = 0;
        [self computeActiveTouchesMidpoint:event outPoint:&mid outCount:&activeCount];
        if (activeCount > _maxPointers) _maxPointers = activeCount;
        if (_touchDragging && activeCount == 1 && _maxPointers == 1) {
            UITouch *t = [touches anyObject];
            CGPoint pt = [t locationInView:self];
            int32_t gx = 0, gy = 0;
            [self mapTouchPoint:pt toGuestX:&gx y:&gy];
            _lastGx = gx;
            _lastGy = gy;
            zc_native_runner_push_mouse(&g_runner, gx, gy, 0x0200u /* WM_MOUSEMOVE */, 1u);
            return;
        }
        if (_maxPointers == 1) {
            CGFloat dx = mid.x - _singleAnchorPt.x;
            CGFloat dy = mid.y - _singleAnchorPt.y;
            if (dx * dx + dy * dy > kIosSingleSlopPt * kIosSingleSlopPt) {
                _singleMoved = YES;
                [self cancelLongPressTimers];
            }
        } else {
            CGFloat dx = mid.x - _multiAnchorPt.x;
            CGFloat dy = mid.y - _multiAnchorPt.y;
            if (dx * dx + dy * dy > kIosMultiSlopPt * kIosMultiSlopPt) {
                _multiDragged = YES;
                [self cancelLongPressTimers];
            }
        }
        int32_t gx = 0, gy = 0;
        [self mapTouchPoint:mid toGuestX:&gx y:&gy];
        _lastGx = gx;
        _lastGy = gy;
        if (activeCount >= 2) {
            _multiGx = gx;
            _multiGy = gy;
        }
        if (activeCount == 2 && _maxPointers == 2) {
            float dy = (float)mid.y - _twoFingerLastY;
            _twoFingerLastY = (float)mid.y;
            if (_multiDragged && dy != 0.0f) {
                _twoFingerScrollAccum += dy * (120.0f / 24.0f);
                int32_t wheelDelta = (int32_t)_twoFingerScrollAccum;
                if (abs(wheelDelta) >= 8) {
                    _twoFingerScrollAccum -= (float)wheelDelta;
                    if (wheelDelta > 32767) wheelDelta = 32767;
                    if (wheelDelta < -32768) wheelDelta = -32768;
                    uint32_t wp = ((uint32_t)(uint16_t)(int16_t)wheelDelta) << 16;
                    zc_native_runner_push_mouse(&g_runner, _multiGx, _multiGy, 0x020Au /* WM_MOUSEWHEEL */, wp);
                }
                return;
            }
        }
        zc_native_runner_push_mouse(&g_runner, gx, gy, 0x0200u /* WM_MOUSEMOVE */, 0u);
    } else {
        UITouch *t = [touches anyObject];
        CGPoint pt = [t locationInView:self];
        CGFloat adx = pt.x - _singleAnchorPt.x;
        CGFloat ady = pt.y - _singleAnchorPt.y;
        if (adx * adx + ady * ady > kIosSingleSlopPt * kIosSingleSlopPt) {
            _singleMoved = YES;
            [self cancelLongPressTimers];
        }
        if (_longPressFired) return;
        float sc = (float)self.contentScaleFactor;
        zc_patcher_app_on_touch(2, (float)pt.x * sc, (float)pt.y * sc);
    }
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    CGPoint mid; NSInteger activeCount = 0;
    [self computeActiveTouchesMidpoint:event outPoint:&mid outCount:&activeCount];
    NSTimeInterval now = CACurrentMediaTime();
    if (g_in_game_mode) {
        [self cancelLongPressTimers];
        if (activeCount > 0) return;
        if (!_gestureActive) return;
        if (_touchDragging) {
            UITouch *t = [touches anyObject];
            CGPoint pt = [t locationInView:self];
            int32_t gx = 0, gy = 0;
            [self mapTouchPoint:pt toGuestX:&gx y:&gy];
            zc_native_runner_push_mouse(&g_runner, gx, gy, 0x0202u /* WM_LBUTTONUP */, 0u);
            _touchDragging = NO;
            _lastSingleTapUpSec = 0.0;
        } else if (!_longPressFired) {
            if (_maxPointers == 1) {
                UITouch *t = [touches anyObject];
                CGPoint pt = [t locationInView:self];
                int32_t gx = 0, gy = 0;
                [self mapTouchPoint:pt toGuestX:&gx y:&gy];
                _lastGx = gx;
                _lastGy = gy;
                [self fireGameMouseClickDown:0x0201u /* WM_LBUTTONDOWN */ downFlags:1u upMsg:0x0202u /* WM_LBUTTONUP */ x:gx y:gy];
                if (!_singleMoved && (now - _gestureStartSec <= kIosTapMaxDurSec)) {
                    _lastSingleTapUpSec = now;
                    _lastSingleTapPt = pt;
                } else {
                    _lastSingleTapUpSec = 0.0;
                }
            } else {
                _lastSingleTapUpSec = 0.0;
                if (_maxPointers == 2 && !_multiDragged && (now - _gestureStartSec <= kIosMultiTapMaxSec)) {
                    ios_trigger_haptic(NO);
                    [self fireGameMouseClickDown:0x0204u /* WM_RBUTTONDOWN */ downFlags:2u upMsg:0x0205u /* WM_RBUTTONUP */ x:_multiGx y:_multiGy];
                } else if (_maxPointers >= 3 && !_multiDragged && (now - _gestureStartSec <= kIosMultiTapMaxSec)) {
                    ios_trigger_haptic(YES);
                    [self fireGameMouseClickDown:0x0207u /* WM_MBUTTONDOWN */ downFlags:0x0010u upMsg:0x0208u /* WM_MBUTTONUP */ x:_multiGx y:_multiGy];
                }
            }
        } else {
            _lastSingleTapUpSec = 0.0;
        }
        _gestureActive = NO;
        _maxPointers = 0;
        _singleMoved = NO;
        _multiDragged = NO;
        _longPressFired = NO;
        _twoFingerActive = NO;
        _twoFingerMoved = NO;
    } else {
        [self cancelLongPressTimers];
        UITouch *t = [touches anyObject];
        CGPoint pt = [t locationInView:self];
        float sc = (float)self.contentScaleFactor;
        if (!_longPressFired && _gestureActive) {
            zc_patcher_app_on_touch(1, (float)pt.x * sc, (float)pt.y * sc);
        }
        _gestureActive = NO;
        _singleMoved = NO;
        _longPressFired = NO;
    }
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    (void)event;
    [self cancelLongPressTimers];
    if (g_in_game_mode) {
        [self releaseTouchDragIfActive];
        _lastSingleTapUpSec = 0.0;
    } else {
        UITouch *t = [touches anyObject];
        CGPoint pt = [t locationInView:self];
        float sc = (float)self.contentScaleFactor;
        zc_patcher_app_on_touch(3, (float)pt.x * sc, (float)pt.y * sc);
    }
    _gestureActive = NO;
    _maxPointers = 0;
    _singleMoved = NO;
    _multiDragged = NO;
    _longPressFired = NO;
    _twoFingerActive = NO;
    _twoFingerMoved = NO;
}

@end

static void cb_ios_browse_folder(void) {
    dispatch_async(dispatch_get_main_queue(), ^{
        UIViewController *vc = g_active_view.hostVC;
        if (!vc) return;
        UIDocumentPickerViewController *picker = nil;
        if (@available(iOS 14.0, *)) {
            picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypeFolder] asCopy:NO];
        } else {
            picker = [[UIDocumentPickerViewController alloc] initWithDocumentTypes:@[@"public.folder"] inMode:UIDocumentPickerModeOpen];
        }
        picker.delegate = (id<UIDocumentPickerDelegate>)vc;
        [vc presentViewController:picker animated:YES completion:nil];
    });
}

static void cb_ios_text_edit(int target_id, const char *title, const char *initial_value, bool numeric_only) {
    NSString *tStr = title ? [NSString stringWithUTF8String:title] : @"Input";
    NSString *iStr = initial_value ? [NSString stringWithUTF8String:initial_value] : @"";
    dispatch_async(dispatch_get_main_queue(), ^{
        UIViewController *vc = g_active_view.hostVC;
        if (!vc) return;
        UIAlertController *ac = [UIAlertController alertControllerWithTitle:tStr message:nil preferredStyle:UIAlertControllerStyleAlert];
        [ac addTextFieldWithConfigurationHandler:^(UITextField *tf) {
            tf.text = iStr;
            if (numeric_only) tf.keyboardType = UIKeyboardTypeNumberPad;
        }];
        [ac addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
        [ac addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:^(UIAlertAction *a) {
            (void)a;
            const char *val = [ac.textFields.firstObject.text UTF8String];
            zc_patcher_app_apply_text_edit(target_id, val ? val : "");
        }]];
        [vc presentViewController:ac animated:YES completion:nil];
    });
}
