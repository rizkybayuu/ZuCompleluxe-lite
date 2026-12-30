#define CLAY_IMPLEMENTATION
#include "zc_clay_gles.h"
#include "../../../common/zc_brand_icons.h"

#ifdef __ANDROID__
#include <android/log.h>
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "ZcClayGles", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "ZcClayGles", __VA_ARGS__)
#else
#include "../../../common/zc_platform.h"
#define LOGI(...) ZC_LOGI("ZcClayGles", __VA_ARGS__)
#define LOGE(...) ZC_LOGE("ZcClayGles", __VA_ARGS__)
#endif
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t s_gl_lock = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    GLuint prog;
    GLint a_pos;
    GLint a_uv;
    GLint u_screen;
    GLint u_mode;
    GLint u_rect;
    GLint u_radii;
    GLint u_border;
    GLint u_color;
    GLint u_tex;
} gl_prog_t;

static struct {
#ifdef __ANDROID__
    ANativeWindow *window;
    EGLDisplay display;
    EGLSurface surface;
    EGLContext context;
    EGLConfig  config;
#elif defined(__APPLE__) && TARGET_OS_IOS
    bool   ios_ready;
    void (*ios_present_cb)(void *);
    void  *ios_present_ud;
#else
    SDL_Window   *sdl_window;
    SDL_GLContext sdl_ctx;
#endif
    int fb_w;
    int fb_h;
    float density;
    float ui_scale;
    float logical_w;
    float logical_h;

    bool has_pending_resize;
    int pending_w;
    int pending_h;
    float pending_density;

    gl_prog_t rect_prog;
    gl_prog_t text_prog;
    gl_prog_t solid_prog;
    gl_prog_t tex_prog;

    GLuint atlas_tex;
    GLuint brand_gh_light_tex;
    GLuint brand_gh_dark_tex;
    GLuint brand_gl_tex;
    GLuint app_icon_tex;
    uint8_t *app_icon_rgba;
    int    app_icon_w;
    int    app_icon_h;
    bool   app_icon_dirty;
    zc_font_atlas_info_t atlas;
    uint8_t *atlas_rgba;
    bool atlas_dirty;

    uint8_t *clay_mem;
    bool clay_init_done;
} s_gl;

#define ZC_TEXT_BATCH_MAX_GLYPHS 2048
static float         s_text_batch_verts[ZC_TEXT_BATCH_MAX_GLYPHS * 6 * 4];
static int           s_text_batch_glyphs = 0;
static unsigned char s_text_batch_rgba[4] = {0, 0, 0, 0};
static GLuint        s_active_prog = 0;

static const char *kVertSrc =
    "attribute vec2 aPos;\n"
    "attribute vec2 aUv;\n"
    "uniform vec2 uScreen;\n"
    "varying vec2 vUv;\n"
    "varying vec2 vLogPos;\n"
    "void main() {\n"
    "    vUv = aUv;\n"
    "    vLogPos = aPos;\n"
    "    vec2 ndc = vec2((aPos.x / uScreen.x) * 2.0 - 1.0, 1.0 - (aPos.y / uScreen.y) * 2.0);\n"
    "    gl_Position = vec4(ndc, 0.0, 1.0);\n"
    "}\n";

static const char *kRectFragSrc =
    "#ifdef GL_ES\nprecision mediump float;\n#endif\n"
    "varying vec2 vUv;\n"
    "varying vec2 vLogPos;\n"
    "uniform int uMode;\n"
    "uniform vec4 uRect;\n"
    "uniform vec4 uRadii;\n"
    "uniform vec4 uBorder;\n"
    "uniform vec4 uColor;\n"
    "float sdRoundBox(vec2 p, vec2 halfSz, float r) {\n"
    "    vec2 q = abs(p) - halfSz + vec2(r);\n"
    "    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;\n"
    "}\n"
    "float pickRadius(vec2 p) {\n"
    "    float rTop = (p.x < 0.0) ? uRadii.x : uRadii.y;\n"
    "    float rBot = (p.x < 0.0) ? uRadii.w : uRadii.z;\n"
    "    return (p.y < 0.0) ? rTop : rBot;\n"
    "}\n"
    "void main() {\n"
    "    vec2 halfSz = uRect.zw * 0.5;\n"
    "    vec2 center = uRect.xy + halfSz;\n"
    "    vec2 p = vLogPos - center;\n"
    "    float r = clamp(pickRadius(p), 0.0, min(halfSz.x, halfSz.y));\n"
    "    float d = sdRoundBox(p, halfSz, r);\n"
    "    if (uMode == 0) {\n"
    "        float alpha = 1.0 - smoothstep(-0.75, 0.75, d);\n"
    "        gl_FragColor = vec4(uColor.rgb, uColor.a * alpha);\n"
    "        return;\n"
    "    }\n"
    "    float bw = max(max(uBorder.x, uBorder.z), max(uBorder.y, uBorder.w));\n"
    "    vec2 innerHalf = max(vec2(0.0), halfSz - vec2(max(uBorder.w, uBorder.y), max(uBorder.x, uBorder.z)));\n"
    "    if (min(min(uBorder.x, uBorder.z), min(uBorder.y, uBorder.w)) < 0.01) {\n"
    "        bool inEdge = false;\n"
    "        if (uBorder.x > 0.0 && (vLogPos.y - uRect.y) <= uBorder.x) inEdge = true;\n"
    "        if (uBorder.z > 0.0 && (uRect.y + uRect.w - vLogPos.y) <= uBorder.z) inEdge = true;\n"
    "        if (uBorder.w > 0.0 && (vLogPos.x - uRect.x) <= uBorder.w) inEdge = true;\n"
    "        if (uBorder.y > 0.0 && (uRect.x + uRect.z - vLogPos.x) <= uBorder.y) inEdge = true;\n"
    "        gl_FragColor = inEdge ? uColor : vec4(0.0);\n"
    "        return;\n"
    "    }\n"
    "    float ir = max(0.0, r - bw);\n"
    "    float dIn = sdRoundBox(p, innerHalf, ir);\n"
    "    float outAlpha = 1.0 - smoothstep(-0.75, 0.75, d);\n"
    "    float inAlpha  = smoothstep(-0.75, 0.75, dIn);\n"
    "    gl_FragColor = vec4(uColor.rgb, uColor.a * outAlpha * inAlpha);\n"
    "}\n";

static const char *kTextFragSrc =
    "#ifdef GL_ES\nprecision mediump float;\n#endif\n"
    "varying vec2 vUv;\n"
    "uniform vec4 uColor;\n"
    "uniform sampler2D uTex;\n"
    "void main() {\n"
    "    float a = texture2D(uTex, vUv).a;\n"
    "    gl_FragColor = vec4(uColor.rgb, uColor.a * a);\n"
    "}\n";

static const char *kSolidFragSrc =
    "#ifdef GL_ES\nprecision mediump float;\n#endif\n"
    "uniform vec4 uColor;\n"
    "void main() {\n"
    "    gl_FragColor = uColor;\n"
    "}\n";

static const char *kTexRgbaFragSrc =
    "#ifdef GL_ES\nprecision mediump float;\n#endif\n"
    "varying vec2 vUv;\n"
    "uniform sampler2D uTex;\n"
    "void main() {\n"
    "    gl_FragColor = texture2D(uTex, vUv);\n"
    "}\n";

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512] = {0};
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        LOGE("Shader compile error: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static bool build_program(gl_prog_t *out, const char *frag_src) {
    memset(out, 0, sizeof(*out));
    GLuint vs = compile_shader(GL_VERTEX_SHADER, kVertSrc);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, frag_src);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }
    out->prog = glCreateProgram();
    glAttachShader(out->prog, vs);
    glAttachShader(out->prog, fs);
    glBindAttribLocation(out->prog, 0, "aPos");
    glBindAttribLocation(out->prog, 1, "aUv");
    glLinkProgram(out->prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    out->a_pos    = glGetAttribLocation(out->prog, "aPos");
    out->a_uv     = glGetAttribLocation(out->prog, "aUv");
    out->u_screen = glGetUniformLocation(out->prog, "uScreen");
    out->u_mode   = glGetUniformLocation(out->prog, "uMode");
    out->u_rect   = glGetUniformLocation(out->prog, "uRect");
    out->u_radii  = glGetUniformLocation(out->prog, "uRadii");
    out->u_border = glGetUniformLocation(out->prog, "uBorder");
    out->u_color  = glGetUniformLocation(out->prog, "uColor");
    out->u_tex    = glGetUniformLocation(out->prog, "uTex");
    return true;
}

static void clay_err_handler(Clay_ErrorData errorText) {
    LOGE("Clay error: %.*s", errorText.errorText.length, errorText.errorText.chars);
}

static void update_logical_dims(void) {
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IOS)
    if (s_gl.fb_w <= 0) s_gl.fb_w = 1080;
    if (s_gl.fb_h <= 0) s_gl.fb_h = 1920;
    if (s_gl.density <= 0.5f) s_gl.density = 2.5f;

    float target_scale = s_gl.density * 0.78f;
    if (s_gl.fb_w < s_gl.fb_h && (float)s_gl.fb_w / target_scale < 460.0f) {
        target_scale = (float)s_gl.fb_w / 460.0f;
    }
    if (target_scale < 1.2f) target_scale = 1.2f;
    if (target_scale > 3.2f) target_scale = 3.2f;
#else
    if (s_gl.fb_w <= 0) s_gl.fb_w = 980;
    if (s_gl.fb_h <= 0) s_gl.fb_h = 760;
    float target_scale = (s_gl.density >= 0.8f && s_gl.density <= 3.0f) ? s_gl.density : 1.0f;
#endif

    s_gl.ui_scale = target_scale;
    s_gl.logical_w = (float)s_gl.fb_w / target_scale;
    s_gl.logical_h = (float)s_gl.fb_h / target_scale;
}

static GLuint make_rgba_icon_tex(const uint8_t *rgba, int sz) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, sz, sz, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return tex;
}

static void upload_brand_icons(void) {
    enum { ICON_SZ = 48 };
    uint8_t buf[ICON_SZ * ICON_SZ * 4];
    if (!s_gl.brand_gh_light_tex) {
        zc_brand_render_github_rgba(buf, ICON_SZ, 240, 244, 250);
        s_gl.brand_gh_light_tex = make_rgba_icon_tex(buf, ICON_SZ);
    }
    if (!s_gl.brand_gh_dark_tex) {
        zc_brand_render_github_rgba(buf, ICON_SZ, 36, 41, 47);
        s_gl.brand_gh_dark_tex = make_rgba_icon_tex(buf, ICON_SZ);
    }
    if (!s_gl.brand_gl_tex) {
        zc_brand_render_gitlab_rgba(buf, ICON_SZ);
        s_gl.brand_gl_tex = make_rgba_icon_tex(buf, ICON_SZ);
    }
}

static void upload_atlas_tex_locked(void) {
    pthread_mutex_lock(&s_gl_lock);
#ifdef __ANDROID__
    bool has_ctx = (s_gl.context != EGL_NO_CONTEXT);
#elif defined(__APPLE__) && TARGET_OS_IOS
    bool has_ctx = s_gl.ios_ready;
#else
    bool has_ctx = (s_gl.sdl_ctx != NULL);
#endif
    if (s_gl.atlas_dirty && s_gl.atlas_rgba && has_ctx &&
        s_gl.atlas.atlas_w > 0 && s_gl.atlas.atlas_h > 0) {
        if (!s_gl.atlas_tex) {
            glGenTextures(1, &s_gl.atlas_tex);
        }
        glBindTexture(GL_TEXTURE_2D, s_gl.atlas_tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s_gl.atlas.atlas_w, s_gl.atlas.atlas_h,
                     0, GL_RGBA, GL_UNSIGNED_BYTE, s_gl.atlas_rgba);
        if (s_gl.atlas.slot_px_size[0] > 0.5f) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        } else {
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        }
        s_gl.atlas_dirty = false;
        s_gl.atlas.uploaded = true;
        LOGI("Uploaded font atlas texture (%dx%d texId=%u)",
             s_gl.atlas.atlas_w, s_gl.atlas.atlas_h, s_gl.atlas_tex);
    }
    pthread_mutex_unlock(&s_gl_lock);
}

#ifdef __ANDROID__
bool zc_clay_gles_init(ANativeWindow *window) {
    if (!window) return false;
    zc_clay_gles_shutdown();

    s_gl.window = window;
    s_gl.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (s_gl.display == EGL_NO_DISPLAY) return false;
    if (!eglInitialize(s_gl.display, NULL, NULL)) return false;

    const EGLint cfg_attr[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,
        EGL_RED_SIZE,   8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE,  8,
        EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLint num_cfg = 0;
    if (!eglChooseConfig(s_gl.display, cfg_attr, &s_gl.config, 1, &num_cfg) || num_cfg < 1) {
        LOGE("eglChooseConfig failed");
        return false;
    }

    s_gl.surface = eglCreateWindowSurface(s_gl.display, s_gl.config,
                                          (EGLNativeWindowType)(uintptr_t)window, NULL);
    if (s_gl.surface == EGL_NO_SURFACE) {
        LOGE("eglCreateWindowSurface failed: 0x%x", eglGetError());
        return false;
    }

    const EGLint ctx_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    s_gl.context = eglCreateContext(s_gl.display, s_gl.config, EGL_NO_CONTEXT, ctx_attr);
    if (s_gl.context == EGL_NO_CONTEXT) {
        LOGE("eglCreateContext failed: 0x%x", eglGetError());
        return false;
    }
    if (!eglMakeCurrent(s_gl.display, s_gl.surface, s_gl.surface, s_gl.context)) {
        LOGE("eglMakeCurrent failed");
        return false;
    }

    eglQuerySurface(s_gl.display, s_gl.surface, EGL_WIDTH,  &s_gl.fb_w);
    eglQuerySurface(s_gl.display, s_gl.surface, EGL_HEIGHT, &s_gl.fb_h);
    update_logical_dims();

    build_program(&s_gl.rect_prog,  kRectFragSrc);
    build_program(&s_gl.text_prog,  kTextFragSrc);
    build_program(&s_gl.solid_prog, kSolidFragSrc);
    build_program(&s_gl.tex_prog,   kTexRgbaFragSrc);
    upload_brand_icons();

    if (!s_gl.clay_init_done) {
        uint32_t arena_sz = Clay_MinMemorySize();
        if (arena_sz < 8u * 1024u * 1024u) arena_sz = 8u * 1024u * 1024u;
        s_gl.clay_mem = (uint8_t *)malloc(arena_sz);
        Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(arena_sz, s_gl.clay_mem);
        Clay_Initialize(arena, (Clay_Dimensions){ s_gl.logical_w, s_gl.logical_h },
                        (Clay_ErrorHandler){ clay_err_handler, NULL });
        Clay_SetMeasureTextFunction(zc_clay_gles_measure_text, NULL);
        s_gl.clay_init_done = true;
    } else {
        Clay_SetLayoutDimensions((Clay_Dimensions){ s_gl.logical_w, s_gl.logical_h });
    }

    pthread_mutex_lock(&s_gl_lock);
    if (s_gl.atlas_rgba) s_gl.atlas_dirty = true;
    pthread_mutex_unlock(&s_gl_lock);
    upload_atlas_tex_locked();
    pthread_mutex_lock(&s_gl_lock);
    if (s_gl.app_icon_dirty && s_gl.app_icon_rgba && s_gl.app_icon_w > 0 && s_gl.app_icon_h > 0) {
        if (!s_gl.app_icon_tex) glGenTextures(1, &s_gl.app_icon_tex);
        glBindTexture(GL_TEXTURE_2D, s_gl.app_icon_tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s_gl.app_icon_w, s_gl.app_icon_h,
                     0, GL_RGBA, GL_UNSIGNED_BYTE, s_gl.app_icon_rgba);
        s_gl.app_icon_dirty = false;
    }
    pthread_mutex_unlock(&s_gl_lock);

    LOGI("Initialized GLES2 on render thread (%dx%d -> %.1fx%.1f scale=%.2f)",
         s_gl.fb_w, s_gl.fb_h, s_gl.logical_w, s_gl.logical_h, s_gl.ui_scale);
    return true;
}

void zc_clay_gles_shutdown(void) {
    if (s_gl.display != EGL_NO_DISPLAY) {
        if (s_gl.surface != EGL_NO_SURFACE && s_gl.context != EGL_NO_CONTEXT) {
            eglMakeCurrent(s_gl.display, s_gl.surface, s_gl.surface, s_gl.context);
        }
        if (s_gl.rect_prog.prog)  { glDeleteProgram(s_gl.rect_prog.prog);  s_gl.rect_prog.prog = 0; }
        if (s_gl.text_prog.prog)  { glDeleteProgram(s_gl.text_prog.prog);  s_gl.text_prog.prog = 0; }
        if (s_gl.solid_prog.prog) { glDeleteProgram(s_gl.solid_prog.prog); s_gl.solid_prog.prog = 0; }
        if (s_gl.tex_prog.prog)   { glDeleteProgram(s_gl.tex_prog.prog);   s_gl.tex_prog.prog = 0; }
        if (s_gl.atlas_tex) { glDeleteTextures(1, &s_gl.atlas_tex); s_gl.atlas_tex = 0; }
        if (s_gl.brand_gh_light_tex) { glDeleteTextures(1, &s_gl.brand_gh_light_tex); s_gl.brand_gh_light_tex = 0; }
        if (s_gl.brand_gh_dark_tex)  { glDeleteTextures(1, &s_gl.brand_gh_dark_tex);  s_gl.brand_gh_dark_tex = 0; }
        if (s_gl.brand_gl_tex)       { glDeleteTextures(1, &s_gl.brand_gl_tex);       s_gl.brand_gl_tex = 0; }
        eglMakeCurrent(s_gl.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (s_gl.context != EGL_NO_CONTEXT) { eglDestroyContext(s_gl.display, s_gl.context); s_gl.context = EGL_NO_CONTEXT; }
        if (s_gl.surface != EGL_NO_SURFACE) { eglDestroySurface(s_gl.display, s_gl.surface); s_gl.surface = EGL_NO_SURFACE; }
        eglTerminate(s_gl.display);
        s_gl.display = EGL_NO_DISPLAY;
    }
    s_gl.window = NULL;
    s_active_prog = 0;
    s_text_batch_glyphs = 0;
    pthread_mutex_lock(&s_gl_lock);
    if (s_gl.atlas_rgba) s_gl.atlas_dirty = true;
    s_gl.atlas.uploaded = false;
    pthread_mutex_unlock(&s_gl_lock);
}
#elif defined(__APPLE__) && TARGET_OS_IOS
void zc_clay_gles_set_ios_present_cb(void (*present_cb)(void *), void *ud) {
    s_gl.ios_present_cb = present_cb;
    s_gl.ios_present_ud = ud;
}

bool zc_clay_gles_init_ios(int fb_w, int fb_h, float density) {
    zc_clay_gles_shutdown();

    s_gl.fb_w = (fb_w > 0) ? fb_w : 1280;
    s_gl.fb_h = (fb_h > 0) ? fb_h : 720;
    s_gl.density = (density >= 1.0f) ? density : 2.0f;
    s_gl.ios_ready = true;
    update_logical_dims();

    build_program(&s_gl.rect_prog,  kRectFragSrc);
    build_program(&s_gl.text_prog,  kTextFragSrc);
    build_program(&s_gl.solid_prog, kSolidFragSrc);
    build_program(&s_gl.tex_prog,   kTexRgbaFragSrc);
    upload_brand_icons();

    if (!s_gl.clay_init_done) {
        uint32_t arena_sz = Clay_MinMemorySize();
        if (arena_sz < 8u * 1024u * 1024u) arena_sz = 8u * 1024u * 1024u;
        s_gl.clay_mem = (uint8_t *)malloc(arena_sz);
        Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(arena_sz, s_gl.clay_mem);
        Clay_Initialize(arena, (Clay_Dimensions){ s_gl.logical_w, s_gl.logical_h },
                        (Clay_ErrorHandler){ clay_err_handler, NULL });
        Clay_SetMeasureTextFunction(zc_clay_gles_measure_text, NULL);
        s_gl.clay_init_done = true;
    } else {
        Clay_SetLayoutDimensions((Clay_Dimensions){ s_gl.logical_w, s_gl.logical_h });
    }

    pthread_mutex_lock(&s_gl_lock);
    if (s_gl.atlas_rgba) s_gl.atlas_dirty = true;
    pthread_mutex_unlock(&s_gl_lock);
    upload_atlas_tex_locked();
    return true;
}

void zc_clay_gles_shutdown(void) {
    if (s_gl.ios_ready) {
        if (s_gl.rect_prog.prog)  { glDeleteProgram(s_gl.rect_prog.prog);  s_gl.rect_prog.prog = 0; }
        if (s_gl.text_prog.prog)  { glDeleteProgram(s_gl.text_prog.prog);  s_gl.text_prog.prog = 0; }
        if (s_gl.solid_prog.prog) { glDeleteProgram(s_gl.solid_prog.prog); s_gl.solid_prog.prog = 0; }
        if (s_gl.tex_prog.prog)   { glDeleteProgram(s_gl.tex_prog.prog);   s_gl.tex_prog.prog = 0; }
        if (s_gl.atlas_tex) { glDeleteTextures(1, &s_gl.atlas_tex); s_gl.atlas_tex = 0; }
        if (s_gl.brand_gh_light_tex) { glDeleteTextures(1, &s_gl.brand_gh_light_tex); s_gl.brand_gh_light_tex = 0; }
        if (s_gl.brand_gh_dark_tex)  { glDeleteTextures(1, &s_gl.brand_gh_dark_tex);  s_gl.brand_gh_dark_tex = 0; }
        if (s_gl.brand_gl_tex)       { glDeleteTextures(1, &s_gl.brand_gl_tex);       s_gl.brand_gl_tex = 0; }
        if (s_gl.app_icon_tex)       { glDeleteTextures(1, &s_gl.app_icon_tex);       s_gl.app_icon_tex = 0; }
    }
    s_gl.ios_ready = false;
    s_active_prog = 0;
    s_text_batch_glyphs = 0;
    pthread_mutex_lock(&s_gl_lock);
    if (s_gl.atlas_rgba) s_gl.atlas_dirty = true;
    s_gl.atlas.uploaded = false;
    pthread_mutex_unlock(&s_gl_lock);
}
#else
bool zc_clay_gles_init_sdl(SDL_Window *window, SDL_GLContext gl_ctx) {
    if (!window || !gl_ctx) return false;
    zc_clay_gles_shutdown();

    s_gl.sdl_window = window;
    s_gl.sdl_ctx = gl_ctx;
    SDL_GL_MakeCurrent(window, gl_ctx);
    int dw = 860, dh = 740, ww = 860, wh = 740;
    SDL_GL_GetDrawableSize(window, &dw, &dh);
    SDL_GetWindowSize(window, &ww, &wh);
    s_gl.fb_w = (dw > 0) ? dw : 860;
    s_gl.fb_h = (dh > 0) ? dh : 740;
    s_gl.density = (ww > 0 && dw > 0) ? ((float)dw / (float)ww) : 1.0f;
    update_logical_dims();

    build_program(&s_gl.rect_prog,  kRectFragSrc);
    build_program(&s_gl.text_prog,  kTextFragSrc);
    build_program(&s_gl.solid_prog, kSolidFragSrc);
    build_program(&s_gl.tex_prog,   kTexRgbaFragSrc);
    upload_brand_icons();

    if (!s_gl.clay_init_done) {
        uint32_t arena_sz = Clay_MinMemorySize();
        if (arena_sz < 8u * 1024u * 1024u) arena_sz = 8u * 1024u * 1024u;
        s_gl.clay_mem = (uint8_t *)malloc(arena_sz);
        Clay_Arena arena = Clay_CreateArenaWithCapacityAndMemory(arena_sz, s_gl.clay_mem);
        Clay_Initialize(arena, (Clay_Dimensions){ s_gl.logical_w, s_gl.logical_h },
                        (Clay_ErrorHandler){ clay_err_handler, NULL });
        Clay_SetMeasureTextFunction(zc_clay_gles_measure_text, NULL);
        s_gl.clay_init_done = true;
    } else {
        Clay_SetLayoutDimensions((Clay_Dimensions){ s_gl.logical_w, s_gl.logical_h });
    }

    pthread_mutex_lock(&s_gl_lock);
    if (s_gl.atlas_rgba) s_gl.atlas_dirty = true;
    pthread_mutex_unlock(&s_gl_lock);
    upload_atlas_tex_locked();
    pthread_mutex_lock(&s_gl_lock);
    if (s_gl.app_icon_dirty && s_gl.app_icon_rgba && s_gl.app_icon_w > 0 && s_gl.app_icon_h > 0) {
        if (!s_gl.app_icon_tex) glGenTextures(1, &s_gl.app_icon_tex);
        glBindTexture(GL_TEXTURE_2D, s_gl.app_icon_tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s_gl.app_icon_w, s_gl.app_icon_h,
                     0, GL_RGBA, GL_UNSIGNED_BYTE, s_gl.app_icon_rgba);
        s_gl.app_icon_dirty = false;
    }
    pthread_mutex_unlock(&s_gl_lock);
    return true;
}

void zc_clay_gles_set_sdl_window(SDL_Window *window) {
    if (!window || !s_gl.sdl_ctx) return;
    bool win_changed = (s_gl.sdl_window != window);
    if (SDL_GL_MakeCurrent(window, s_gl.sdl_ctx) != 0) {
        LOGE("SDL_GL_MakeCurrent failed: %s", SDL_GetError());
        return;
    }
    s_gl.sdl_window = window;
    int dw = 860, dh = 740, ww = 860, wh = 740;
    SDL_GL_GetDrawableSize(window, &dw, &dh);
    SDL_GetWindowSize(window, &ww, &wh);
    float dens = (ww > 0 && dw > 0) ? ((float)dw / (float)ww) : 1.0f;
    if (dens < 1.0f) dens = 1.0f;
    int new_w = (dw > 0) ? dw : ww;
    int new_h = (dh > 0) ? dh : wh;
    if (win_changed || new_w != s_gl.fb_w || new_h != s_gl.fb_h || fabsf(dens - s_gl.density) > 0.01f) {
        pthread_mutex_lock(&s_gl_lock);
        s_gl.fb_w = new_w;
        s_gl.fb_h = new_h;
        s_gl.density = dens;
        s_gl.has_pending_resize = false;
        pthread_mutex_unlock(&s_gl_lock);
        update_logical_dims();
        if (s_gl.clay_init_done) {
            Clay_SetLayoutDimensions((Clay_Dimensions){ s_gl.logical_w, s_gl.logical_h });
        }
    }
}

void zc_clay_gles_shutdown(void) {
    if (s_gl.sdl_window && s_gl.sdl_ctx) {
        SDL_GL_MakeCurrent(s_gl.sdl_window, s_gl.sdl_ctx);
        if (s_gl.rect_prog.prog)  { glDeleteProgram(s_gl.rect_prog.prog);  s_gl.rect_prog.prog = 0; }
        if (s_gl.text_prog.prog)  { glDeleteProgram(s_gl.text_prog.prog);  s_gl.text_prog.prog = 0; }
        if (s_gl.solid_prog.prog) { glDeleteProgram(s_gl.solid_prog.prog); s_gl.solid_prog.prog = 0; }
        if (s_gl.tex_prog.prog)   { glDeleteProgram(s_gl.tex_prog.prog);   s_gl.tex_prog.prog = 0; }
        if (s_gl.atlas_tex) { glDeleteTextures(1, &s_gl.atlas_tex); s_gl.atlas_tex = 0; }
        if (s_gl.brand_gh_light_tex) { glDeleteTextures(1, &s_gl.brand_gh_light_tex); s_gl.brand_gh_light_tex = 0; }
        if (s_gl.brand_gh_dark_tex)  { glDeleteTextures(1, &s_gl.brand_gh_dark_tex);  s_gl.brand_gh_dark_tex = 0; }
        if (s_gl.brand_gl_tex)       { glDeleteTextures(1, &s_gl.brand_gl_tex);       s_gl.brand_gl_tex = 0; }
        if (s_gl.app_icon_tex)       { glDeleteTextures(1, &s_gl.app_icon_tex);       s_gl.app_icon_tex = 0; }
    }
    s_gl.sdl_window = NULL;
    s_gl.sdl_ctx = NULL;
    s_active_prog = 0;
    s_text_batch_glyphs = 0;
    pthread_mutex_lock(&s_gl_lock);
    if (s_gl.atlas_rgba) s_gl.atlas_dirty = true;
    if (s_gl.app_icon_rgba) s_gl.app_icon_dirty = true;
    s_gl.atlas.uploaded = false;
    pthread_mutex_unlock(&s_gl_lock);
}
#endif

void zc_clay_gles_resize(int width, int height, float density) {
    pthread_mutex_lock(&s_gl_lock);
    s_gl.pending_w = width;
    s_gl.pending_h = height;
    s_gl.pending_density = density;
    s_gl.has_pending_resize = true;
    pthread_mutex_unlock(&s_gl_lock);
}

void zc_clay_gles_upload_atlas(const zc_font_atlas_info_t *info, const uint8_t *pixels, bool is_rgba) {
    if (!info || !pixels || info->atlas_w <= 0 || info->atlas_h <= 0) return;

    size_t px_count = (size_t)info->atlas_w * (size_t)info->atlas_h;
    uint8_t *rgba = (uint8_t *)malloc(px_count * 4);
    if (!rgba) return;

    size_t non_zero = 0;
    if (is_rgba) {
        memcpy(rgba, pixels, px_count * 4);
        for (size_t i = 0; i < px_count; ++i) {
            if (rgba[i * 4 + 3] > 0) non_zero++;
        }
    } else {
        for (size_t i = 0; i < px_count; ++i) {
            uint8_t a = pixels[i];
            if (a > 0) non_zero++;
            rgba[i * 4 + 0] = 255;
            rgba[i * 4 + 1] = 255;
            rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = a;
        }
    }

    pthread_mutex_lock(&s_gl_lock);
    memcpy(&s_gl.atlas, info, sizeof(*info));
    s_gl.atlas.uploaded = true;
    free(s_gl.atlas_rgba);
    s_gl.atlas_rgba = rgba;
    s_gl.atlas_dirty = true;
    pthread_mutex_unlock(&s_gl_lock);

    LOGI("Staged font atlas %dx%d (nonZeroAlpha=%zu / %zu)",
         info->atlas_w, info->atlas_h, non_zero, px_count);
}

void zc_clay_gles_set_app_icon_rgba(const uint8_t *rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0 || w > 512 || h > 512) return;
    size_t sz = (size_t)w * (size_t)h * 4u;
    uint8_t *copy = (uint8_t *)malloc(sz);
    if (!copy) return;
    memcpy(copy, rgba, sz);
    pthread_mutex_lock(&s_gl_lock);
    free(s_gl.app_icon_rgba);
    s_gl.app_icon_rgba = copy;
    s_gl.app_icon_w = w;
    s_gl.app_icon_h = h;
    s_gl.app_icon_dirty = true;
    pthread_mutex_unlock(&s_gl_lock);
}

float zc_clay_gles_logical_w(void) { return s_gl.logical_w; }
float zc_clay_gles_logical_h(void) { return s_gl.logical_h; }
float zc_clay_gles_ui_scale(void)  { return s_gl.ui_scale; }
int   zc_clay_gles_fb_w(void)      { return s_gl.fb_w; }
int   zc_clay_gles_fb_h(void)      { return s_gl.fb_h; }

static void resolve_font_slot_and_scale(uint16_t req_fid, uint16_t req_fsz, int *out_fid, float *out_k) {
    if (s_gl.atlas.slot_px_size[0] > 0.5f) {
        int fid = ZC_FONT_REGULAR;
        if ((req_fid == ZC_FONT_BOLD || req_fid == ZC_FONT_TITLE_BOLD) && req_fsz >= 15) {
            fid = ZC_FONT_TITLE_BOLD;
        } else if (req_fid == ZC_FONT_BOLD) {
            fid = ZC_FONT_BOLD;
        } else if (req_fid == ZC_FONT_MONO_REGULAR) {
            fid = ZC_FONT_MONO_REGULAR;
        } else if (req_fid == ZC_FONT_MONO_BOLD) {
            fid = ZC_FONT_MONO_BOLD;
        }
        float k = 1.0f;
        if (req_fsz >= 20 && s_gl.atlas.slot_px_size[fid] > 1.0f) {
            k = (float)req_fsz / s_gl.atlas.slot_px_size[fid];
        }
        *out_fid = fid;
        *out_k = k;
        return;
    }

    int fid = (req_fid < ZC_FONT_COUNT) ? (int)req_fid : ZC_FONT_REGULAR;
    if (fid >= 4 && s_gl.atlas.line_h[fid] <= 0.1f) {
        fid = ZC_FONT_BOLD;
    }
    float fsz = (req_fsz > 0) ? (float)req_fsz : 14.0f;
    float base = (s_gl.atlas.base_px_size > 1.0f) ? s_gl.atlas.base_px_size : 34.0f;
    *out_fid = fid;
    *out_k = fsz / base;
}

Clay_Dimensions zc_clay_gles_measure_text(Clay_StringSlice text, Clay_TextElementConfig *config, void *userData) {
    (void)userData;
    int fid = ZC_FONT_REGULAR;
    float k = 1.0f;
    float fsz = (config && config->fontSize > 0) ? (float)config->fontSize : 14.0f;
    resolve_font_slot_and_scale(config ? config->fontId : 0, config ? config->fontSize : 14, &fid, &k);
    float w = 0.0f;
    float lspc = config ? (float)config->letterSpacing : 0.0f;

    if (!s_gl.atlas_rgba) {
        w = (float)text.length * fsz * 0.56f;
        return (Clay_Dimensions){ w, fsz * 1.25f };
    }

    for (int32_t i = 0; i < text.length; ++i) {
        unsigned char c = (unsigned char)text.chars[i];
        if (c < ZC_ATLAS_FIRST_CHAR || c > ZC_ATLAS_LAST_CHAR) c = ' ';
        int gi = c - ZC_ATLAS_FIRST_CHAR;
        w += s_gl.atlas.advance[fid][gi] * k + lspc;
    }
    float lh = (s_gl.atlas.line_h[fid] > 1.0f) ? (s_gl.atlas.line_h[fid] * k) : (fsz * 1.28f);
    return (Clay_Dimensions){ w, lh };
}

static void use_prog_cached(GLuint prog) {
    if (s_active_prog != prog) {
        glUseProgram(prog);
        s_active_prog = prog;
    }
}

static void flush_text_batch(void) {
    if (s_text_batch_glyphs <= 0) return;
    use_prog_cached(s_gl.text_prog.prog);
    glUniform2f(s_gl.text_prog.u_screen, s_gl.logical_w, s_gl.logical_h);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s_gl.atlas_tex);
    glUniform1i(s_gl.text_prog.u_tex, 0);
    glUniform4f(s_gl.text_prog.u_color,
                s_text_batch_rgba[0] / 255.0f,
                s_text_batch_rgba[1] / 255.0f,
                s_text_batch_rgba[2] / 255.0f,
                s_text_batch_rgba[3] / 255.0f);
    glEnableVertexAttribArray((GLuint)s_gl.text_prog.a_pos);
    glVertexAttribPointer((GLuint)s_gl.text_prog.a_pos, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), s_text_batch_verts);
    glEnableVertexAttribArray((GLuint)s_gl.text_prog.a_uv);
    glVertexAttribPointer((GLuint)s_gl.text_prog.a_uv, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), s_text_batch_verts + 2);
    glDrawArrays(GL_TRIANGLES, 0, s_text_batch_glyphs * 6);
    s_text_batch_glyphs = 0;
}

static void draw_quad_prog(const gl_prog_t *p, float x0, float y0, float x1, float y1,
                           float u0, float v0, float u1, float v1) {
    const float verts[16] = {
        x0, y0, u0, v0,
        x1, y0, u1, v0,
        x0, y1, u0, v1,
        x1, y1, u1, v1
    };
    glEnableVertexAttribArray((GLuint)p->a_pos);
    glVertexAttribPointer((GLuint)p->a_pos, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), verts);
    if (p->a_uv >= 0) {
        glEnableVertexAttribArray((GLuint)p->a_uv);
        glVertexAttribPointer((GLuint)p->a_uv, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), verts + 2);
    } else {
        glDisableVertexAttribArray(1);
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void draw_thick_segment(const gl_prog_t *p, float ax, float ay, float bx, float by, float half_w) {
    float dx = bx - ax;
    float dy = by - ay;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.01f) return;
    float nx = (-dy / len) * half_w;
    float ny = (dx / len) * half_w;
    const float verts[16] = {
        ax + nx, ay + ny, 0.0f, 0.0f,
        ax - nx, ay - ny, 0.0f, 1.0f,
        bx + nx, by + ny, 1.0f, 0.0f,
        bx - nx, by - ny, 1.0f, 1.0f
    };
    glEnableVertexAttribArray((GLuint)p->a_pos);
    glVertexAttribPointer((GLuint)p->a_pos, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), verts);
    if (p->a_uv >= 0) {
        glDisableVertexAttribArray((GLuint)p->a_uv);
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void set_prog_color(const gl_prog_t *p, Clay_Color c) {
    glUniform4f(p->u_color, c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
}

bool zc_clay_gles_begin_frame(float clear_r, float clear_g, float clear_b) {
#ifdef __ANDROID__
    if (s_gl.display == EGL_NO_DISPLAY || s_gl.surface == EGL_NO_SURFACE || s_gl.context == EGL_NO_CONTEXT) {
        return false;
    }
#elif defined(__APPLE__) && TARGET_OS_IOS
    if (!s_gl.ios_ready) {
        return false;
    }
#else
    if (!s_gl.sdl_window || !s_gl.sdl_ctx) {
        return false;
    }
#endif

    pthread_mutex_lock(&s_gl_lock);
    bool resized = s_gl.has_pending_resize;
    if (resized) {
        if (s_gl.pending_w > 0) s_gl.fb_w = s_gl.pending_w;
        if (s_gl.pending_h > 0) s_gl.fb_h = s_gl.pending_h;
        if (s_gl.pending_density > 0.1f) s_gl.density = s_gl.pending_density;
        s_gl.has_pending_resize = false;
    }
    pthread_mutex_unlock(&s_gl_lock);

#ifdef __ANDROID__
    EGLint sw = 0, sh = 0;
    eglQuerySurface(s_gl.display, s_gl.surface, EGL_WIDTH, &sw);
    eglQuerySurface(s_gl.display, s_gl.surface, EGL_HEIGHT, &sh);
#elif defined(__APPLE__) && TARGET_OS_IOS
    int sw = s_gl.fb_w, sh = s_gl.fb_h;
#else
    int sw = 0, sh = 0;
    SDL_GL_GetDrawableSize(s_gl.sdl_window, &sw, &sh);
#endif
    if (sw > 0 && sh > 0 && (sw != s_gl.fb_w || sh != s_gl.fb_h)) {
        s_gl.fb_w = sw;
        s_gl.fb_h = sh;
        resized = true;
    }
    if (resized) {
        update_logical_dims();
        if (s_gl.clay_init_done) {
            Clay_SetLayoutDimensions((Clay_Dimensions){ s_gl.logical_w, s_gl.logical_h });
        }
    }

    upload_atlas_tex_locked();
    pthread_mutex_lock(&s_gl_lock);
    if (s_gl.app_icon_dirty && s_gl.app_icon_rgba && s_gl.app_icon_w > 0 && s_gl.app_icon_h > 0) {
        if (!s_gl.app_icon_tex) glGenTextures(1, &s_gl.app_icon_tex);
        glBindTexture(GL_TEXTURE_2D, s_gl.app_icon_tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s_gl.app_icon_w, s_gl.app_icon_h,
                     0, GL_RGBA, GL_UNSIGNED_BYTE, s_gl.app_icon_rgba);
        s_gl.app_icon_dirty = false;
    }
    pthread_mutex_unlock(&s_gl_lock);

    glViewport(0, 0, s_gl.fb_w, s_gl.fb_h);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(clear_r, clear_g, clear_b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    s_active_prog = 0;
    s_text_batch_glyphs = 0;
    return true;
}

typedef struct { int x, y, w, h; } gl_scissor_rect_t;

void zc_clay_gles_render_commands(Clay_RenderCommandArray cmds) {
    gl_scissor_rect_t sc_stack[16];
    int sc_top = 0;
    sc_stack[0] = (gl_scissor_rect_t){ 0, 0, s_gl.fb_w, s_gl.fb_h };

    for (int32_t i = 0; i < cmds.length; ++i) {
        Clay_RenderCommand *cmd = Clay_RenderCommandArray_Get(&cmds, i);
        Clay_BoundingBox bb = cmd->boundingBox;

        switch (cmd->commandType) {
            case CLAY_RENDER_COMMAND_TYPE_RECTANGLE: {
                flush_text_batch();
                Clay_RectangleRenderData *rd = &cmd->renderData.rectangle;
                use_prog_cached(s_gl.rect_prog.prog);
                glUniform2f(s_gl.rect_prog.u_screen, s_gl.logical_w, s_gl.logical_h);
                glUniform1i(s_gl.rect_prog.u_mode, 0);
                glUniform4f(s_gl.rect_prog.u_rect, bb.x, bb.y, bb.width, bb.height);
                glUniform4f(s_gl.rect_prog.u_radii, rd->cornerRadius.topLeft, rd->cornerRadius.topRight,
                            rd->cornerRadius.bottomRight, rd->cornerRadius.bottomLeft);
                set_prog_color(&s_gl.rect_prog, rd->backgroundColor);
                draw_quad_prog(&s_gl.rect_prog, bb.x, bb.y, bb.x + bb.width, bb.y + bb.height, 0, 0, 1, 1);
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_BORDER: {
                flush_text_batch();
                Clay_BorderRenderData *bd = &cmd->renderData.border;
                use_prog_cached(s_gl.rect_prog.prog);
                glUniform2f(s_gl.rect_prog.u_screen, s_gl.logical_w, s_gl.logical_h);
                glUniform1i(s_gl.rect_prog.u_mode, 1);
                glUniform4f(s_gl.rect_prog.u_rect, bb.x, bb.y, bb.width, bb.height);
                glUniform4f(s_gl.rect_prog.u_radii, bd->cornerRadius.topLeft, bd->cornerRadius.topRight,
                            bd->cornerRadius.bottomRight, bd->cornerRadius.bottomLeft);
                glUniform4f(s_gl.rect_prog.u_border, (float)bd->width.top, (float)bd->width.right,
                            (float)bd->width.bottom, (float)bd->width.left);
                set_prog_color(&s_gl.rect_prog, bd->color);
                draw_quad_prog(&s_gl.rect_prog, bb.x, bb.y, bb.x + bb.width, bb.y + bb.height, 0, 0, 1, 1);
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_TEXT: {
                if (!s_gl.atlas.uploaded || !s_gl.atlas_tex) break;
                Clay_TextRenderData *td = &cmd->renderData.text;
                int fid = ZC_FONT_REGULAR;
                float k = 1.0f;
                float fsz = (td->fontSize > 0) ? (float)td->fontSize : 14.0f;
                resolve_font_slot_and_scale(td->fontId, td->fontSize, &fid, &k);
                bool snap1 = (fabsf(k - 1.0f) < 0.02f);
                float cursor_x = bb.x;
                float lh = (s_gl.atlas.line_h[fid] > 1.0f) ? (s_gl.atlas.line_h[fid] * k) : (fsz * 1.28f);
                float y_off = (bb.height - lh) * 0.5f;
                if (y_off < 0.0f) y_off = 0.0f;
                float cursor_y = bb.y + y_off;
                if (snap1) cursor_y = roundf(cursor_y);

                unsigned char rgba[4] = {
                    (unsigned char)(td->textColor.r < 0.0f ? 0.0f : (td->textColor.r > 255.0f ? 255.0f : td->textColor.r)),
                    (unsigned char)(td->textColor.g < 0.0f ? 0.0f : (td->textColor.g > 255.0f ? 255.0f : td->textColor.g)),
                    (unsigned char)(td->textColor.b < 0.0f ? 0.0f : (td->textColor.b > 255.0f ? 255.0f : td->textColor.b)),
                    (unsigned char)(td->textColor.a < 0.0f ? 0.0f : (td->textColor.a > 255.0f ? 255.0f : td->textColor.a))
                };
                if (s_text_batch_glyphs > 0 && memcmp(rgba, s_text_batch_rgba, 4) != 0) {
                    flush_text_batch();
                }
                memcpy(s_text_batch_rgba, rgba, 4);

                for (int32_t j = 0; j < td->stringContents.length; ++j) {
                    unsigned char ch = (unsigned char)td->stringContents.chars[j];
                    if (ch < ZC_ATLAS_FIRST_CHAR || ch > ZC_ATLAS_LAST_CHAR) ch = ' ';
                    int gi = ch - ZC_ATLAS_FIRST_CHAR;
                    float gw = s_gl.atlas.gw[fid][gi] * k;
                    float gh = s_gl.atlas.gh[fid][gi] * k;
                    float adv = s_gl.atlas.advance[fid][gi] * k + (float)td->letterSpacing;
                    if (gw > 0.1f && gh > 0.1f && ch != ' ') {
                        if (s_text_batch_glyphs >= ZC_TEXT_BATCH_MAX_GLYPHS) {
                            flush_text_batch();
                        }
                        float gx = snap1 ? roundf(cursor_x) : cursor_x;
                        float draw_w = snap1 ? roundf(gw) : gw;
                        float draw_h = snap1 ? roundf(gh) : gh;
                        float gx1 = gx + draw_w;
                        float gy1 = cursor_y + draw_h;
                        float u0 = s_gl.atlas.u0[fid][gi], v0 = s_gl.atlas.v0[fid][gi];
                        float u1 = s_gl.atlas.u1[fid][gi], v1 = s_gl.atlas.v1[fid][gi];
                        float *v = s_text_batch_verts + (s_text_batch_glyphs * 24);
                        v[0]  = gx;  v[1]  = cursor_y; v[2]  = u0; v[3]  = v0;
                        v[4]  = gx1; v[5]  = cursor_y; v[6]  = u1; v[7]  = v0;
                        v[8]  = gx;  v[9]  = gy1;      v[10] = u0; v[11] = v1;
                        v[12] = gx;  v[13] = gy1;      v[14] = u0; v[15] = v1;
                        v[16] = gx1; v[17] = cursor_y; v[18] = u1; v[19] = v0;
                        v[20] = gx1; v[21] = gy1;      v[22] = u1; v[23] = v1;
                        s_text_batch_glyphs++;
                    }
                    cursor_x += adv;
                }
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_CUSTOM: {
                flush_text_batch();
                Clay_CustomRenderData *cd = &cmd->renderData.custom;
                uintptr_t tag = (uintptr_t)cd->customData;
                /* 1) Draw checkbox rounded background pill if provided (tag 7/10/11..18 or 0x8xxxxxxx draw vector glyphs only) */
                bool no_bg_tag = (tag == 7 || tag == 10 || (tag >= 11 && tag <= 18) ||
                                  ((tag & 0xF0000000u) == 0x80000000u));
                if (!no_bg_tag && cd->backgroundColor.a > 0.5f) {
                    use_prog_cached(s_gl.rect_prog.prog);
                    glUniform2f(s_gl.rect_prog.u_screen, s_gl.logical_w, s_gl.logical_h);
                    glUniform1i(s_gl.rect_prog.u_mode, 0);
                    glUniform4f(s_gl.rect_prog.u_rect, bb.x, bb.y, bb.width, bb.height);
                    glUniform4f(s_gl.rect_prog.u_radii, cd->cornerRadius.topLeft, cd->cornerRadius.topRight,
                                cd->cornerRadius.bottomRight, cd->cornerRadius.bottomLeft);
                    set_prog_color(&s_gl.rect_prog, cd->backgroundColor);
                    draw_quad_prog(&s_gl.rect_prog, bb.x, bb.y, bb.x + bb.width, bb.y + bb.height, 0, 0, 1, 1);
                }

                /* 2) Overlay white checkmark, menu checkmark, submenu triangle, omitted dash, brand icon, or combobox triangle */
                if (tag == 7 || tag == 10 || tag == 17 || tag == 18) {
                    float cx = bb.x + bb.width * 0.5f;
                    float cy = bb.y + bb.height * 0.5f;
                    const float tri[6] = {
                        cx - 4.0f, cy - 2.0f,
                        cx + 4.0f, cy - 2.0f,
                        cx,        cy + 2.5f
                    };
                    Clay_Color chev_c = (tag == 17) ? (Clay_Color){ 255, 255, 255, 255 }
                                      : (tag == 18) ? (Clay_Color){ 0, 0, 0, 255 }
                                      : (tag == 10) ? (Clay_Color){ 85, 92, 105, 255 }
                                                    : (Clay_Color){ 160, 168, 182, 255 };
                    use_prog_cached(s_gl.solid_prog.prog);
                    glUniform2f(s_gl.solid_prog.u_screen, s_gl.logical_w, s_gl.logical_h);
                    set_prog_color(&s_gl.solid_prog, chev_c);
                    glEnableVertexAttribArray((GLuint)s_gl.solid_prog.a_pos);
                    glVertexAttribPointer((GLuint)s_gl.solid_prog.a_pos, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), tri);
                    if (s_gl.solid_prog.a_uv >= 0) glDisableVertexAttribArray((GLuint)s_gl.solid_prog.a_uv);
                    glDrawArrays(GL_TRIANGLES, 0, 3);
                } else if (tag >= 13 && tag <= 16) {
                    float cx = bb.x + bb.width * 0.5f;
                    float cy = bb.y + bb.height * 0.5f;
                    const float tri[6] = {
                        cx - 2.0f, cy - 4.0f,
                        cx + 2.5f, cy,
                        cx - 2.0f, cy + 4.0f
                    };
                    Clay_Color sub_c = (tag == 15) ? (Clay_Color){ 255, 255, 255, 255 }
                                     : (tag == 16) ? (Clay_Color){ 0, 0, 0, 255 }
                                     : (tag == 14) ? (Clay_Color){ 135, 140, 150, 255 }
                                                   : (Clay_Color){ 138, 140, 148, 255 };
                    use_prog_cached(s_gl.solid_prog.prog);
                    glUniform2f(s_gl.solid_prog.u_screen, s_gl.logical_w, s_gl.logical_h);
                    set_prog_color(&s_gl.solid_prog, sub_c);
                    glEnableVertexAttribArray((GLuint)s_gl.solid_prog.a_pos);
                    glVertexAttribPointer((GLuint)s_gl.solid_prog.a_pos, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), tri);
                    if (s_gl.solid_prog.a_uv >= 0) glDisableVertexAttribArray((GLuint)s_gl.solid_prog.a_uv);
                    glDrawArrays(GL_TRIANGLES, 0, 3);
                } else if (tag == 1 || tag == 2 || tag == 8 || tag == 9 || tag == 11 || tag == 12) {
                    use_prog_cached(s_gl.solid_prog.prog);
                    glUniform2f(s_gl.solid_prog.u_screen, s_gl.logical_w, s_gl.logical_h);
                    if (tag == 1 || tag == 8 || tag == 9 || tag == 11 || tag == 12) {
                        Clay_Color chk_c = (tag == 11) ? (Clay_Color){ 90, 205, 255, 255 }
                                         : (tag == 12) ? (Clay_Color){ 0, 102, 204, 255 }
                                         : (tag == 8)  ? (Clay_Color){ 110, 120, 136, 255 }
                                         : (tag == 9)  ? (Clay_Color){ 150, 158, 170, 255 }
                                                       : (Clay_Color){ 255, 255, 255, 255 };
                        float hw = (tag == 11 || tag == 12) ? 1.05f : 1.15f;
                        set_prog_color(&s_gl.solid_prog, chk_c);
                        float x1 = bb.x + bb.width * 0.22f, y1 = bb.y + bb.height * 0.54f;
                        float x2 = bb.x + bb.width * 0.43f, y2 = bb.y + bb.height * 0.76f;
                        float x3 = bb.x + bb.width * 0.80f, y3 = bb.y + bb.height * 0.26f;
                        draw_thick_segment(&s_gl.solid_prog, x1, y1, x2, y2, hw);
                        draw_thick_segment(&s_gl.solid_prog, x2, y2, x3, y3, hw);
                    } else {
                        set_prog_color(&s_gl.solid_prog, (Clay_Color){ 165, 175, 190, 255 });
                        draw_quad_prog(&s_gl.solid_prog,
                                       bb.x + bb.width * 0.22f, bb.y + bb.height * 0.5f - 1.0f,
                                       bb.x + bb.width * 0.78f, bb.y + bb.height * 0.5f + 1.0f,
                                       0, 0, 0, 0);
                    }
                } else if ((tag & 0xF0000000u) == 0x80000000u) {
                    /* Packed RGB glyph: kind = (tag >> 24) & 0x0F (1=check, 2=dash, 3=X), RGB = low 24 bits */
                    unsigned kind = (unsigned)((tag >> 24) & 0x0Fu);
                    Clay_Color col = {
                        (float)((tag >> 16) & 0xFFu),
                        (float)((tag >> 8) & 0xFFu),
                        (float)(tag & 0xFFu),
                        255.0f
                    };
                    use_prog_cached(s_gl.solid_prog.prog);
                    glUniform2f(s_gl.solid_prog.u_screen, s_gl.logical_w, s_gl.logical_h);
                    set_prog_color(&s_gl.solid_prog, col);
                    if (kind == 1u) {
                        float x1 = bb.x + bb.width * 0.21f, y1 = bb.y + bb.height * 0.50f;
                        float x2 = bb.x + bb.width * 0.43f, y2 = bb.y + bb.height * 0.72f;
                        float x3 = bb.x + bb.width * 0.79f, y3 = bb.y + bb.height * 0.28f;
                        draw_thick_segment(&s_gl.solid_prog, x1, y1, x2, y2, 0.95f);
                        draw_thick_segment(&s_gl.solid_prog, x2, y2, x3, y3, 0.95f);
                    } else if (kind == 2u) {
                        float cy = bb.y + bb.height * 0.50f;
                        draw_quad_prog(&s_gl.solid_prog,
                                       bb.x + bb.width * 0.28f, cy - 1.0f,
                                       bb.x + bb.width * 0.78f, cy + 1.0f,
                                       0, 0, 0, 0);
                    } else {
                        float x0 = bb.x + bb.width * 0.28f, y0 = bb.y + bb.height * 0.28f;
                        float x1 = bb.x + bb.width * 0.72f, y1 = bb.y + bb.height * 0.72f;
                        draw_thick_segment(&s_gl.solid_prog, x0, y0, x1, y1, 0.75f);
                        draw_thick_segment(&s_gl.solid_prog, x1, y0, x0, y1, 0.75f);
                    }
                } else if (tag == 3 || tag == 4 || tag == 5 || tag == 6) {
                    GLuint btex = (tag == 6) ? s_gl.app_icon_tex
                                : ((tag == 4) ? s_gl.brand_gl_tex
                                : ((tag == 5) ? s_gl.brand_gh_dark_tex : s_gl.brand_gh_light_tex));
                    if (btex && s_gl.tex_prog.prog) {
                        float pad = (tag == 6) ? 0.0f : (bb.width * 0.10f);
                        use_prog_cached(s_gl.tex_prog.prog);
                        glUniform2f(s_gl.tex_prog.u_screen, s_gl.logical_w, s_gl.logical_h);
                        glActiveTexture(GL_TEXTURE0);
                        glBindTexture(GL_TEXTURE_2D, btex);
                        glUniform1i(s_gl.tex_prog.u_tex, 0);
                        draw_quad_prog(&s_gl.tex_prog,
                                       bb.x + pad, bb.y + pad,
                                       bb.x + bb.width - pad, bb.y + bb.height - pad,
                                       0.0f, 0.0f, 1.0f, 1.0f);
                    }
                }
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_SCISSOR_START: {
                flush_text_batch();
                float sx = (float)s_gl.fb_w / s_gl.logical_w;
                float sy = (float)s_gl.fb_h / s_gl.logical_h;
                int x0 = (int)floorf(bb.x * sx);
                int x1 = (int)ceilf((bb.x + bb.width) * sx);
                int y1 = s_gl.fb_h - (int)floorf(bb.y * sy);
                int y0 = s_gl.fb_h - (int)ceilf((bb.y + bb.height) * sy);
                gl_scissor_rect_t prev = sc_stack[sc_top];
                int nx0 = (x0 > prev.x) ? x0 : prev.x;
                int ny0 = (y0 > prev.y) ? y0 : prev.y;
                int nx1 = (x1 < prev.x + prev.w) ? x1 : (prev.x + prev.w);
                int ny1 = (y1 < prev.y + prev.h) ? y1 : (prev.y + prev.h);
                if (nx1 < nx0) nx1 = nx0;
                if (ny1 < ny0) ny1 = ny0;
                if (sc_top < 15) sc_top++;
                sc_stack[sc_top] = (gl_scissor_rect_t){ nx0, ny0, nx1 - nx0, ny1 - ny0 };
                glEnable(GL_SCISSOR_TEST);
                glScissor(nx0, ny0, nx1 - nx0, ny1 - ny0);
                break;
            }
            case CLAY_RENDER_COMMAND_TYPE_SCISSOR_END: {
                flush_text_batch();
                if (sc_top > 0) sc_top--;
                if (sc_top == 0) {
                    glDisable(GL_SCISSOR_TEST);
                } else {
                    gl_scissor_rect_t cur = sc_stack[sc_top];
                    glScissor(cur.x, cur.y, cur.w, cur.h);
                }
                break;
            }
            default:
                break;
        }
    }
    flush_text_batch();
    glDisable(GL_SCISSOR_TEST);
}

void zc_clay_gles_end_frame(void) {
#ifdef __ANDROID__
    if (s_gl.display != EGL_NO_DISPLAY && s_gl.surface != EGL_NO_SURFACE) {
        if (!eglSwapBuffers(s_gl.display, s_gl.surface)) {
            EGLint err = eglGetError();
            if ((err == EGL_BAD_SURFACE || err == EGL_BAD_NATIVE_WINDOW) && s_gl.window != NULL) {
                LOGE("eglSwapBuffers failed (0x%x); recreating EGL surface", err);
                eglMakeCurrent(s_gl.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                eglDestroySurface(s_gl.display, s_gl.surface);
                s_gl.surface = eglCreateWindowSurface(s_gl.display, s_gl.config,
                                                      (EGLNativeWindowType)(uintptr_t)s_gl.window, NULL);
                if (s_gl.surface != EGL_NO_SURFACE &&
                    eglMakeCurrent(s_gl.display, s_gl.surface, s_gl.surface, s_gl.context)) {
                    eglQuerySurface(s_gl.display, s_gl.surface, EGL_WIDTH,  &s_gl.fb_w);
                    eglQuerySurface(s_gl.display, s_gl.surface, EGL_HEIGHT, &s_gl.fb_h);
                    update_logical_dims();
                }
            } else if (err == EGL_CONTEXT_LOST && s_gl.window != NULL) {
                ANativeWindow *w = s_gl.window;
                float d = s_gl.density;
                LOGE("eglSwapBuffers EGL_CONTEXT_LOST; reinitializing GLES2");
                pthread_mutex_lock(&s_gl_lock);
                if (s_gl.app_icon_rgba) s_gl.app_icon_dirty = true;
                s_gl.app_icon_tex = 0;
                pthread_mutex_unlock(&s_gl_lock);
                if (zc_clay_gles_init(w)) {
                    s_gl.density = d;
                    s_gl.pending_density = d;
                    update_logical_dims();
                }
            }
        }
    }
#elif defined(__APPLE__) && TARGET_OS_IOS
    if (s_gl.ios_present_cb) {
        s_gl.ios_present_cb(s_gl.ios_present_ud);
    }
#else
    if (s_gl.sdl_window) {
        SDL_GL_SwapWindow(s_gl.sdl_window);
    }
#endif
}
