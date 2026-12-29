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
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define ZC_IOS_BOOKMARK_KEY @"ZcSavedZumaFolderBookmark"
#define ZC_IOS_MAX_FRAME_PIXELS (1920u * 1080u)

static __weak ZcIosGLView *g_active_view = nil;
static volatile int g_in_game_mode = 0;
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
        zc_patcher_app_record_patched_version("v0.9.2");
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

    while (!g_emu_stop) {
        int sr = zc_native_runner_step(&g_runner, 250000ULL);
        if (sr != 0) break;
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
@property (nonatomic, assign) BOOL oneFingerDown;
@property (nonatomic, assign) BOOL twoFingerActive;
@property (nonatomic, assign) BOOL twoFingerMoved;
@property (nonatomic, assign) float twoFingerStartY;
@property (nonatomic, assign) float twoFingerLastY;
@property (nonatomic, assign) float twoFingerScrollAccum;
@property (nonatomic, assign) int32_t twoFingerGx;
@property (nonatomic, assign) int32_t twoFingerGy;
@end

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
    _swapBtn.frame = CGRectMake(self.bounds.size.width - 78, self.bounds.size.height - 82, 56, 56);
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
    zc_audio_set_app_paused(1);
    if (g_in_game_mode) zc_native_runner_request_gameplay_pause(&g_runner);
    [self stopDisplayLoop];
}

- (void)handleAppWillEnterForeground {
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
    _swapBtn.hidden = !inGame;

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
    if (g_in_game_mode) {
        CGPoint mid; NSInteger activeCount = 0;
        [self computeActiveTouchesMidpoint:event outPoint:&mid outCount:&activeCount];
        if (activeCount >= 2) {
            if (_oneFingerDown) {
                zc_native_runner_push_mouse(&g_runner, _twoFingerGx, _twoFingerGy, 0x0202u /* WM_LBUTTONUP */, 0u);
                _oneFingerDown = NO;
            }
            int32_t gx, gy;
            [self mapTouchPoint:mid toGuestX:&gx y:&gy];
            _twoFingerActive = YES;
            _twoFingerMoved = NO;
            _twoFingerStartY = (float)mid.y;
            _twoFingerLastY = (float)mid.y;
            _twoFingerScrollAccum = 0.0f;
            _twoFingerGx = gx;
            _twoFingerGy = gy;
            return;
        }
        UITouch *t = [touches anyObject];
        CGPoint pt = [t locationInView:self];
        int32_t gx, gy;
        [self mapTouchPoint:pt toGuestX:&gx y:&gy];
        _oneFingerDown = YES;
        _twoFingerGx = gx;
        _twoFingerGy = gy;
        zc_native_runner_push_mouse(&g_runner, gx, gy, 0x0200u /* WM_MOUSEMOVE */, 0u);
        zc_native_runner_push_mouse(&g_runner, gx, gy, 0x0201u /* WM_LBUTTONDOWN */, 1u);
    } else {
        UITouch *t = [touches anyObject];
        CGPoint pt = [t locationInView:self];
        float sc = (float)self.contentScaleFactor;
        zc_patcher_app_on_touch(0, (float)pt.x * sc, (float)pt.y * sc);
    }
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    if (g_in_game_mode) {
        if (_twoFingerActive) {
            CGPoint mid; NSInteger activeCount = 0;
            [self computeActiveTouchesMidpoint:event outPoint:&mid outCount:&activeCount];
            if (activeCount >= 2) {
                float dy = (float)mid.y - _twoFingerLastY;
                _twoFingerLastY = (float)mid.y;
                if (fabsf((float)mid.y - _twoFingerStartY) > 16.0f) {
                    _twoFingerMoved = YES;
                }
                if (_twoFingerMoved && dy != 0.0f) {
                    _twoFingerScrollAccum += dy * (120.0f / 24.0f);
                    int32_t wheelDelta = (int32_t)_twoFingerScrollAccum;
                    if (abs(wheelDelta) >= 8) {
                        _twoFingerScrollAccum -= (float)wheelDelta;
                        if (wheelDelta > 32767) wheelDelta = 32767;
                        if (wheelDelta < -32768) wheelDelta = -32768;
                        uint32_t wp = ((uint32_t)(uint16_t)(int16_t)wheelDelta) << 16;
                        zc_native_runner_push_mouse(&g_runner, _twoFingerGx, _twoFingerGy, 0x020Au /* WM_MOUSEWHEEL */, wp);
                    }
                }
            }
            return;
        }
        UITouch *t = [touches anyObject];
        CGPoint pt = [t locationInView:self];
        int32_t gx, gy;
        [self mapTouchPoint:pt toGuestX:&gx y:&gy];
        _twoFingerGx = gx;
        _twoFingerGy = gy;
        zc_native_runner_push_mouse(&g_runner, gx, gy, 0x0200u /* WM_MOUSEMOVE */, 1u);
    } else {
        UITouch *t = [touches anyObject];
        CGPoint pt = [t locationInView:self];
        float sc = (float)self.contentScaleFactor;
        zc_patcher_app_on_touch(2, (float)pt.x * sc, (float)pt.y * sc);
    }
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    if (g_in_game_mode) {
        CGPoint mid; NSInteger activeCount = 0;
        [self computeActiveTouchesMidpoint:event outPoint:&mid outCount:&activeCount];
        if (_twoFingerActive) {
            if (activeCount == 0) {
                if (!_twoFingerMoved) {
                    zc_native_runner_push_mouse(&g_runner, _twoFingerGx, _twoFingerGy, 0x0204u /* WM_RBUTTONDOWN */, 2u);
                    zc_native_runner_push_mouse(&g_runner, _twoFingerGx, _twoFingerGy, 0x0205u /* WM_RBUTTONUP */, 0u);
                }
                _twoFingerActive = NO;
                _twoFingerMoved = NO;
            }
            return;
        }
        if (_oneFingerDown) {
            UITouch *t = [touches anyObject];
            CGPoint pt = [t locationInView:self];
            int32_t gx, gy;
            [self mapTouchPoint:pt toGuestX:&gx y:&gy];
            zc_native_runner_push_mouse(&g_runner, gx, gy, 0x0202u /* WM_LBUTTONUP */, 0u);
            _oneFingerDown = NO;
        }
    } else {
        UITouch *t = [touches anyObject];
        CGPoint pt = [t locationInView:self];
        float sc = (float)self.contentScaleFactor;
        zc_patcher_app_on_touch(1, (float)pt.x * sc, (float)pt.y * sc);
    }
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    if (g_in_game_mode) {
        if (_oneFingerDown) {
            zc_native_runner_push_mouse(&g_runner, _twoFingerGx, _twoFingerGy, 0x0202u /* WM_LBUTTONUP */, 0u);
            _oneFingerDown = NO;
        }
        _twoFingerActive = NO;
        _twoFingerMoved = NO;
    } else {
        UITouch *t = [touches anyObject];
        CGPoint pt = [t locationInView:self];
        float sc = (float)self.contentScaleFactor;
        zc_patcher_app_on_touch(3, (float)pt.x * sc, (float)pt.y * sc);
    }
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
