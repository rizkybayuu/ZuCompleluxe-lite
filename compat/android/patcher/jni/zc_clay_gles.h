#ifndef ZC_CLAY_GLES_H
#define ZC_CLAY_GLES_H

#include "clay.h"
#ifdef __ANDROID__
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <android/native_window.h>
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IOS
#define GLES_SILENCE_DEPRECATION 1
#include <OpenGLES/ES2/gl.h>
#else
#define GL_SILENCE_DEPRECATION 1
#include <SDL2/SDL.h>
#include <OpenGL/gl.h>
#endif
#else
#include <SDL2/SDL.h>
#include <GLES2/gl2.h>
#endif
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_FONT_REGULAR      0
#define ZC_FONT_BOLD         1
#define ZC_FONT_MONO_REGULAR 2
#define ZC_FONT_MONO_BOLD    3
#define ZC_FONT_TITLE_BOLD   4
#define ZC_FONT_COUNT        5
#define ZC_ATLAS_FIRST_CHAR  32
#define ZC_ATLAS_LAST_CHAR   126
#define ZC_ATLAS_CHAR_COUNT  95

typedef struct {
    float advance[ZC_FONT_COUNT][ZC_ATLAS_CHAR_COUNT];
    float u0[ZC_FONT_COUNT][ZC_ATLAS_CHAR_COUNT];
    float v0[ZC_FONT_COUNT][ZC_ATLAS_CHAR_COUNT];
    float u1[ZC_FONT_COUNT][ZC_ATLAS_CHAR_COUNT];
    float v1[ZC_FONT_COUNT][ZC_ATLAS_CHAR_COUNT];
    float gw[ZC_FONT_COUNT][ZC_ATLAS_CHAR_COUNT];
    float gh[ZC_FONT_COUNT][ZC_ATLAS_CHAR_COUNT];
    float ascent[ZC_FONT_COUNT];
    float line_h[ZC_FONT_COUNT];
    float slot_px_size[ZC_FONT_COUNT];
    float base_px_size;
    int   atlas_w;
    int   atlas_h;
    bool  uploaded;
} zc_font_atlas_info_t;

#ifdef __ANDROID__
bool zc_clay_gles_init(ANativeWindow *window);
#elif defined(__APPLE__) && TARGET_OS_IOS
bool zc_clay_gles_init_ios(int fb_w, int fb_h, float density);
void zc_clay_gles_set_ios_present_cb(void (*present_cb)(void *), void *ud);
#else
bool zc_clay_gles_init_sdl(SDL_Window *window, SDL_GLContext gl_ctx);
void zc_clay_gles_set_sdl_window(SDL_Window *window);
#endif
void zc_clay_gles_shutdown(void);
void zc_clay_gles_resize(int width, int height, float density);
void zc_clay_gles_upload_atlas(const zc_font_atlas_info_t *info, const uint8_t *pixels, bool is_rgba);
void zc_clay_gles_set_app_icon_rgba(const uint8_t *rgba, int w, int h);

float zc_clay_gles_logical_w(void);
float zc_clay_gles_logical_h(void);
float zc_clay_gles_ui_scale(void);
int   zc_clay_gles_fb_w(void);
int   zc_clay_gles_fb_h(void);

bool zc_clay_gles_begin_frame(float clear_r, float clear_g, float clear_b);
void zc_clay_gles_render_commands(Clay_RenderCommandArray cmds);
void zc_clay_gles_end_frame(void);

Clay_Dimensions zc_clay_gles_measure_text(Clay_StringSlice text, Clay_TextElementConfig *config, void *userData);

#ifdef __cplusplus
}
#endif

#endif /* ZC_CLAY_GLES_H */
