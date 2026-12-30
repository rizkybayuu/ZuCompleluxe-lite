#include "zc_audio_openmpt.h"

#include <aaudio/AAudio.h>
#include <android/log.h>
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "ZuAudio", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "ZuAudio", __VA_ARGS__)

#define ZC_AUDIO_SAMPLE_RATE 44100
#define ZC_MAX_MUSIC_SLOTS   8
#define ZC_MUSIC_HANDLE_BASE 0x5001u
#define ZC_MAX_SFX_BUFS      256
#define ZC_MAX_SFX_VOICES    256

typedef struct openmpt_module openmpt_module;
typedef void (*openmpt_log_func)(const char *message, void *user);
typedef int  (*openmpt_error_func)(int error, void *user);

typedef openmpt_module *(*fn_create_from_memory2)(
    const void *filedata, size_t filesize,
    openmpt_log_func logfunc, void *loguser,
    openmpt_error_func errfunc, void *erruser,
    int *error, const char **error_message,
    const void *ctls);
typedef void   (*fn_destroy)(openmpt_module *mod);
typedef int    (*fn_select_subsong)(openmpt_module *mod, int32_t subsong);
typedef int    (*fn_set_repeat_count)(openmpt_module *mod, int32_t repeat_count);
typedef size_t (*fn_read_interleaved_float_stereo)(
    openmpt_module *mod, int32_t samplerate, size_t count, float *interleaved_stereo);
typedef double (*fn_set_position_order_row)(openmpt_module *mod, int32_t order, int32_t row);
typedef int    (*fn_ctl_set_text)(openmpt_module *mod, const char *ctl, const char *value);

typedef struct ZcMusicSlot {
    int             in_use;
    uint32_t        handle;
    openmpt_module *mod;
    uint8_t        *raw_data;
    size_t          raw_size;
    int             playing;
    int             paused;
    int             loop;
    float           vol;
    float           pan;
} ZcMusicSlot;

typedef struct ZcSfxBuffer {
    int      in_use;
    int      sample_rate;
    int      channels;
    uint32_t frames;
    int      refcount;
    float   *pcm; /* Interleaved stereo (frames * 2) */
} ZcSfxBuffer;

typedef struct ZcSfxVoice {
    int    in_use;
    int    buf_id;
    int    playing;
    int    looping;
    double pos;
    int    freq_hz;
    float  vol;
    float  pan;
} ZcSfxVoice;

static void *g_lib_openmpt = NULL;
static fn_create_from_memory2 p_create = NULL;
static fn_destroy p_destroy = NULL;
static fn_select_subsong p_select_subsong = NULL;
static fn_set_repeat_count p_set_repeat = NULL;
static fn_read_interleaved_float_stereo p_read_stereo = NULL;
static fn_set_position_order_row p_set_pos_order_row = NULL;
static fn_ctl_set_text p_ctl_set_text = NULL;

static AAudioStream   *g_stream = NULL;
static volatile int    g_stream_needs_reopen = 0;
static volatile int    g_audio_shutdown = 0;
static volatile int    g_reopen_in_flight = 0;
static pthread_mutex_t g_audio_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_stream_mtx = PTHREAD_MUTEX_INITIALIZER;
static char            g_native_lib_dir[1024] = {0};

static ZcMusicSlot     g_music_slots[ZC_MAX_MUSIC_SLOTS];
static uint32_t        g_last_music_handle = 0;
static volatile int    g_global_music_paused = 0;
static volatile int    g_app_audio_paused = 0;
static float           g_global_music_vol = 1.0f;

static ZcSfxBuffer     g_sfx_bufs[ZC_MAX_SFX_BUFS];
static ZcSfxVoice      g_sfx_voices[ZC_MAX_SFX_VOICES];
static float           g_bgm_scratch[8192 * 2];

static float clamp_f(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static void preload_bundled_deps(const char *native_lib_dir) {
    static const char *const kDeps[] = {
        "libmpg123.so",
        "libogg.so",
        "libvorbis.so",
        "libvorbisfile.so",
        "libc++_shared.so"
    };
    if (!native_lib_dir || !native_lib_dir[0]) return;
    for (size_t i = 0; i < sizeof(kDeps) / sizeof(kDeps[0]); ++i) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", native_lib_dir, kDeps[i]);
        void *h = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
        if (!h) {
            LOGW("Optional dep preload %s: %s", path, dlerror());
        }
    }
}

static int ensure_openmpt_loaded(const char *native_lib_dir) {
    if (g_lib_openmpt) return 1;
    preload_bundled_deps(native_lib_dir);

    char path[1024];
    if (native_lib_dir && native_lib_dir[0]) {
        snprintf(path, sizeof(path), "%s/libopenmpt.so", native_lib_dir);
        g_lib_openmpt = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    }
    if (!g_lib_openmpt) {
        g_lib_openmpt = dlopen("libopenmpt.so", RTLD_NOW | RTLD_LOCAL);
    }
    if (!g_lib_openmpt) {
        LOGW("Failed to dlopen libopenmpt.so: %s", dlerror());
        return 0;
    }

    p_create            = (fn_create_from_memory2)dlsym(g_lib_openmpt, "openmpt_module_create_from_memory2");
    p_destroy           = (fn_destroy)dlsym(g_lib_openmpt, "openmpt_module_destroy");
    p_select_subsong    = (fn_select_subsong)dlsym(g_lib_openmpt, "openmpt_module_select_subsong");
    p_set_repeat        = (fn_set_repeat_count)dlsym(g_lib_openmpt, "openmpt_module_set_repeat_count");
    p_read_stereo       = (fn_read_interleaved_float_stereo)dlsym(g_lib_openmpt, "openmpt_module_read_interleaved_float_stereo");
    p_set_pos_order_row = (fn_set_position_order_row)dlsym(g_lib_openmpt, "openmpt_module_set_position_order_row");
    p_ctl_set_text      = (fn_ctl_set_text)dlsym(g_lib_openmpt, "openmpt_module_ctl_set_text");

    if (!p_create || !p_destroy || !p_set_repeat || !p_read_stereo) {
        LOGW("Missing symbols in libopenmpt.so");
        dlclose(g_lib_openmpt);
        g_lib_openmpt = NULL;
        return 0;
    }
    LOGI("Loaded libopenmpt.so successfully (ctl_set_text=%s)", p_ctl_set_text ? "yes" : "no");
    return 1;
}

static ZcMusicSlot *find_music_slot_locked(uint32_t handle) {
    if (handle == 0u) return NULL;
    for (int i = 0; i < ZC_MAX_MUSIC_SLOTS; ++i) {
        if (g_music_slots[i].in_use && g_music_slots[i].handle == handle) {
            return &g_music_slots[i];
        }
    }
    return NULL;
}

static void mix_sfx_voices_locked(float *out, int32_t numFrames) {
    for (int v = 0; v < ZC_MAX_SFX_VOICES; ++v) {
        ZcSfxVoice *vc = &g_sfx_voices[v];
        if (!vc->in_use || !vc->playing) continue;
        if (vc->buf_id < 0 || vc->buf_id >= ZC_MAX_SFX_BUFS) {
            vc->playing = 0;
            continue;
        }
        const ZcSfxBuffer *buf = &g_sfx_bufs[vc->buf_id];
        if (!buf->in_use || !buf->pcm || buf->frames == 0u) {
            vc->playing = 0;
            continue;
        }

        double rate = (vc->freq_hz > 0) ? (double)vc->freq_hz : (double)buf->sample_rate;
        if (rate <= 100.0) rate = (double)ZC_AUDIO_SAMPLE_RATE;
        double step = rate / (double)ZC_AUDIO_SAMPLE_RATE;

        float pan = clamp_f(vc->pan, -1.0f, 1.0f);
        float vol = clamp_f(vc->vol, 0.0f, 2.0f);
        float gl = vol * ((pan > 0.0f) ? (1.0f - pan) : 1.0f);
        float gr = vol * ((pan < 0.0f) ? (1.0f + pan) : 1.0f);

        const float *src = buf->pcm;
        uint32_t nf = buf->frames;
        double pos = vc->pos;

        for (int32_t i = 0; i < numFrames; ++i) {
            uint32_t i0 = (uint32_t)pos;
            if (i0 >= nf) {
                if (vc->looping) {
                    pos = fmod(pos, (double)nf);
                    i0 = (uint32_t)pos;
                } else {
                    vc->playing = 0;
                    break;
                }
            }
            float frac = (float)(pos - (double)i0);
            uint32_t i1 = i0 + 1u;
            if (i1 >= nf) {
                i1 = vc->looping ? 0u : (nf - 1u);
            }
            float sl = src[i0 * 2u + 0u] + (src[i1 * 2u + 0u] - src[i0 * 2u + 0u]) * frac;
            float sr = src[i0 * 2u + 1u] + (src[i1 * 2u + 1u] - src[i0 * 2u + 1u]) * frac;
            out[i * 2 + 0] += sl * gl;
            out[i * 2 + 1] += sr * gr;
            pos += step;
        }
        vc->pos = pos;
    }
}

static aaudio_data_callback_result_t aaudio_cb(
    AAudioStream *stream, void *userData, void *audioData, int32_t numFrames)
{
    (void)stream;
    (void)userData;
    float *out = (float *)audioData;
    size_t samples = (size_t)numFrames * 2u;
    memset(out, 0, samples * sizeof(float));

    if (__atomic_load_n(&g_app_audio_paused, __ATOMIC_ACQUIRE)) {
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    if (pthread_mutex_trylock(&g_audio_mtx) != 0) {
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    if (!g_global_music_paused && p_read_stereo) {
        for (int s = 0; s < ZC_MAX_MUSIC_SLOTS; ++s) {
            ZcMusicSlot *ms = &g_music_slots[s];
            if (!ms->in_use || !ms->mod || !ms->playing || ms->paused) continue;

            float pan = clamp_f(ms->pan, -1.0f, 1.0f);
            float base_vol = clamp_f(ms->vol * g_global_music_vol, 0.0f, 1.0f);
            float gl = base_vol * ((pan > 0.0f) ? (1.0f - pan) : 1.0f);
            float gr = base_vol * ((pan < 0.0f) ? (1.0f + pan) : 1.0f);

            int32_t done = 0;
            while (done < numFrames) {
                int32_t chunk = numFrames - done;
                if (chunk > 8192) chunk = 8192;
                size_t got = p_read_stereo(ms->mod, ZC_AUDIO_SAMPLE_RATE, (size_t)chunk, g_bgm_scratch);
                if (got == 0u) {
                    ms->playing = 0;
                    break;
                }
                if (gl > 0.0f || gr > 0.0f) {
                    float *dst = out + (size_t)done * 2u;
                    for (size_t i = 0; i < got; ++i) {
                        dst[i * 2u + 0u] += g_bgm_scratch[i * 2u + 0u] * gl;
                        dst[i * 2u + 1u] += g_bgm_scratch[i * 2u + 1u] * gr;
                    }
                }
                done += (int32_t)got;
                if ((int32_t)got < chunk) {
                    ms->playing = 0;
                    break;
                }
            }
        }
    }

    mix_sfx_voices_locked(out, numFrames);
    pthread_mutex_unlock(&g_audio_mtx);

    for (size_t i = 0; i < samples; ++i) {
        out[i] = clamp_f(out[i], -1.0f, 1.0f);
    }
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

static void *aaudio_reopen_worker(void *arg) {
    (void)arg;
    usleep(80000u);
    if (!__atomic_load_n(&g_audio_shutdown, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&g_stream_needs_reopen, __ATOMIC_ACQUIRE)) {
        zc_audio_engine_init(g_native_lib_dir);
    }
    __atomic_store_n(&g_reopen_in_flight, 0, __ATOMIC_RELEASE);
    return NULL;
}

static void aaudio_err_cb(AAudioStream *stream, void *userData, aaudio_result_t error) {
    (void)stream;
    (void)userData;
    LOGW("AAudio stream error (%d), scheduling reopen", error);
    __atomic_store_n(&g_stream_needs_reopen, 1, __ATOMIC_RELEASE);
    if (!__atomic_load_n(&g_audio_shutdown, __ATOMIC_ACQUIRE) &&
        __atomic_exchange_n(&g_reopen_in_flight, 1, __ATOMIC_ACQ_REL) == 0) {
        pthread_t th;
        if (pthread_create(&th, NULL, aaudio_reopen_worker, NULL) == 0) {
            pthread_detach(th);
        } else {
            __atomic_store_n(&g_reopen_in_flight, 0, __ATOMIC_RELEASE);
        }
    }
}

int zc_audio_engine_init(const char *native_lib_dir) {
    if (native_lib_dir && native_lib_dir[0]) {
        snprintf(g_native_lib_dir, sizeof(g_native_lib_dir), "%s", native_lib_dir);
    }

    __atomic_store_n(&g_audio_shutdown, 0, __ATOMIC_RELEASE);
    pthread_mutex_lock(&g_stream_mtx);
    if (g_stream && __atomic_load_n(&g_stream_needs_reopen, __ATOMIC_ACQUIRE)) {
        AAudioStream *old = g_stream;
        g_stream = NULL;
        g_stream_needs_reopen = 0;
        AAudioStream_close(old);
    }
    if (g_stream) {
        pthread_mutex_unlock(&g_stream_mtx);
        return 1;
    }

    AAudioStreamBuilder *builder = NULL;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) {
        pthread_mutex_unlock(&g_stream_mtx);
        return 0;
    }
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setSampleRate(builder, ZC_AUDIO_SAMPLE_RATE);
    AAudioStreamBuilder_setChannelCount(builder, 2);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_NONE);
    {
        typedef void (*fn_aaudio_set_usage)(AAudioStreamBuilder *, int32_t);
        typedef void (*fn_aaudio_set_content_type)(AAudioStreamBuilder *, int32_t);
        typedef void (*fn_aaudio_set_capture_policy)(AAudioStreamBuilder *, int32_t);
        fn_aaudio_set_usage p_set_usage =
            (fn_aaudio_set_usage)dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setUsage");
        fn_aaudio_set_content_type p_set_ct =
            (fn_aaudio_set_content_type)dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setContentType");
        fn_aaudio_set_capture_policy p_set_cap =
            (fn_aaudio_set_capture_policy)dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setAllowedCapturePolicy");
        if (p_set_usage) p_set_usage(builder, AAUDIO_USAGE_GAME);
        if (p_set_ct)    p_set_ct(builder, AAUDIO_CONTENT_TYPE_MUSIC);
        if (p_set_cap)   p_set_cap(builder, AAUDIO_ALLOW_CAPTURE_BY_ALL);
    }
    AAudioStreamBuilder_setDataCallback(builder, aaudio_cb, NULL);
    AAudioStreamBuilder_setErrorCallback(builder, aaudio_err_cb, NULL);

    AAudioStream *stream = NULL;
    aaudio_result_t rc = AAudioStreamBuilder_openStream(builder, &stream);
    AAudioStreamBuilder_delete(builder);
    if (rc != AAUDIO_OK || !stream) {
        LOGW("AAudio openStream failed: %d", rc);
        pthread_mutex_unlock(&g_stream_mtx);
        return 0;
    }
    if (AAudioStream_requestStart(stream) != AAUDIO_OK) {
        LOGW("AAudio requestStart failed");
        AAudioStream_close(stream);
        pthread_mutex_unlock(&g_stream_mtx);
        return 0;
    }
    g_stream = stream;
    g_stream_needs_reopen = 0;
    pthread_mutex_unlock(&g_stream_mtx);
    LOGI("AAudio mixer stream initialized (44100Hz stereo float)");
    ensure_openmpt_loaded(g_native_lib_dir);
    return 1;
}

void zc_audio_engine_shutdown(void) {
    __atomic_store_n(&g_audio_shutdown, 1, __ATOMIC_RELEASE);
    pthread_mutex_lock(&g_stream_mtx);
    AAudioStream *stream = g_stream;
    g_stream = NULL;
    g_stream_needs_reopen = 0;
    if (stream) {
        AAudioStream_requestStop(stream);
        AAudioStream_close(stream);
    }
    pthread_mutex_unlock(&g_stream_mtx);

    openmpt_module *mods_to_free[ZC_MAX_MUSIC_SLOTS] = {0};
    uint8_t *raws_to_free[ZC_MAX_MUSIC_SLOTS] = {0};

    pthread_mutex_lock(&g_audio_mtx);
    for (int i = 0; i < ZC_MAX_MUSIC_SLOTS; ++i) {
        mods_to_free[i] = g_music_slots[i].mod;
        raws_to_free[i] = g_music_slots[i].raw_data;
        memset(&g_music_slots[i], 0, sizeof(g_music_slots[i]));
    }
    g_last_music_handle = 0;
    g_global_music_paused = 0;
    __atomic_store_n(&g_app_audio_paused, 0, __ATOMIC_RELEASE);
    for (int i = 0; i < ZC_MAX_SFX_VOICES; ++i) {
        memset(&g_sfx_voices[i], 0, sizeof(g_sfx_voices[i]));
    }
    for (int i = 0; i < ZC_MAX_SFX_BUFS; ++i) {
        free(g_sfx_bufs[i].pcm);
        memset(&g_sfx_bufs[i], 0, sizeof(g_sfx_bufs[i]));
    }
    pthread_mutex_unlock(&g_audio_mtx);

    for (int i = 0; i < ZC_MAX_MUSIC_SLOTS; ++i) {
        if (mods_to_free[i] && p_destroy) p_destroy(mods_to_free[i]);
        free(raws_to_free[i]);
    }
}

static openmpt_module *create_openmpt_mod_locked_helper(const uint8_t *data, size_t sz, int loop) {
    if (!data || sz == 0u || !p_create) return NULL;
    int err = 0;
    const char *err_msg = NULL;
    openmpt_module *mod = p_create(data, sz, NULL, NULL, NULL, NULL, &err, &err_msg, NULL);
    if (!mod) {
        LOGW("openmpt decode failed (%d): %s", err, err_msg ? err_msg : "unknown");
        return NULL;
    }
    if (p_ctl_set_text) {
        p_ctl_set_text(mod, "play.at_end", loop ? "continue" : "stop");
    }
    if (p_set_repeat) p_set_repeat(mod, loop ? -1 : 0);
    return mod;
}

uint32_t zc_audio_music_load_mem(const void *data, size_t size, int loop, const char *native_lib_dir) {
    const char *nld = (native_lib_dir && native_lib_dir[0]) ? native_lib_dir : g_native_lib_dir;
    zc_audio_engine_init(nld);
    if (!data || size == 0u || size > 64u * 1024u * 1024u) return 0u;
    if (!ensure_openmpt_loaded(nld)) return 0u;

    uint8_t *raw_copy = (uint8_t *)malloc(size);
    if (!raw_copy) return 0u;
    memcpy(raw_copy, data, size);

    openmpt_module *mod = create_openmpt_mod_locked_helper(raw_copy, size, loop);
    if (!mod) {
        free(raw_copy);
        return 0u;
    }

    uint32_t out_handle = 0u;
    pthread_mutex_lock(&g_audio_mtx);
    for (int i = 0; i < ZC_MAX_MUSIC_SLOTS; ++i) {
        if (!g_music_slots[i].in_use) {
            ZcMusicSlot *ms = &g_music_slots[i];
            memset(ms, 0, sizeof(*ms));
            ms->in_use = 1;
            ms->handle = ZC_MUSIC_HANDLE_BASE + (uint32_t)i;
            ms->mod = mod;
            ms->raw_data = raw_copy;
            ms->raw_size = size;
            ms->playing = 0;
            ms->paused = 0;
            ms->loop = loop ? 1 : 0;
            ms->vol = 1.0f;
            ms->pan = 0.0f;
            out_handle = ms->handle;
            g_last_music_handle = out_handle;
            break;
        }
    }
    pthread_mutex_unlock(&g_audio_mtx);

    if (out_handle == 0u) {
        if (p_destroy) p_destroy(mod);
        free(raw_copy);
        return 0u;
    }
    LOGI("Loaded OpenMPT slot handle=0x%x (size=%zu, loop=%d)", out_handle, size, loop);
    return out_handle;
}

uint32_t zc_audio_music_load_file(const char *mo3_path, int loop, const char *native_lib_dir) {
    const char *nld = (native_lib_dir && native_lib_dir[0]) ? native_lib_dir : g_native_lib_dir;
    zc_audio_engine_init(nld);
    if (!mo3_path || !mo3_path[0]) return 0u;
    if (!ensure_openmpt_loaded(nld)) return 0u;

    FILE *f = fopen(mo3_path, "rb");
    if (!f) {
        LOGW("Cannot open music file: %s", mo3_path);
        return 0u;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    rewind(f);
    if (sz <= 0 || sz > 64L * 1024L * 1024L) {
        fclose(f);
        return 0u;
    }
    void *data = malloc((size_t)sz);
    if (!data) {
        fclose(f);
        return 0u;
    }
    size_t rd = fread(data, 1, (size_t)sz, f);
    fclose(f);

    uint32_t handle = zc_audio_music_load_mem(data, rd, loop, nld);
    free(data);
    if (handle != 0u) {
        LOGI("Loaded MO3 module: %s -> handle=0x%x", mo3_path, handle);
    }
    return handle;
}

void zc_audio_music_play_ex(uint32_t handle, int order, int row, int loop, int update_flags, int reset) {
    zc_audio_engine_init(g_native_lib_dir);

    /* Prepare a fresh module outside lock if reset=1 was requested */
    uint8_t *raw_ptr = NULL;
    size_t raw_sz = 0;
    int eff_loop = loop;

    pthread_mutex_lock(&g_audio_mtx);
    ZcMusicSlot *ms = find_music_slot_locked(handle);
    if (!ms) {
        pthread_mutex_unlock(&g_audio_mtx);
        return;
    }
    if (order == -2) {
        ms->paused = 0;
        ms->playing = 1;
        pthread_mutex_unlock(&g_audio_mtx);
        return;
    }
    if (order == -3) {
        if (update_flags) {
            ms->loop = loop ? 1 : 0;
            if (ms->mod) {
                if (p_ctl_set_text) p_ctl_set_text(ms->mod, "play.at_end", ms->loop ? "continue" : "stop");
                if (p_set_repeat) p_set_repeat(ms->mod, ms->loop ? -1 : 0);
            }
        }
        pthread_mutex_unlock(&g_audio_mtx);
        return;
    }
    if (update_flags) {
        ms->loop = loop ? 1 : 0;
    }
    eff_loop = ms->loop;
    if (reset && ms->raw_data && ms->raw_size > 0u && order >= 0) {
        raw_ptr = ms->raw_data;
        raw_sz = ms->raw_size;
    }
    pthread_mutex_unlock(&g_audio_mtx);

    openmpt_module *fresh_mod = NULL;
    if (raw_ptr) {
        fresh_mod = create_openmpt_mod_locked_helper(raw_ptr, raw_sz, eff_loop);
    }

    openmpt_module *old_mod = NULL;
    pthread_mutex_lock(&g_audio_mtx);
    ms = find_music_slot_locked(handle);
    if (ms) {
        if (fresh_mod) {
            old_mod = ms->mod;
            ms->mod = fresh_mod;
            fresh_mod = NULL;
        }
        if (ms->mod) {
            if (p_ctl_set_text) p_ctl_set_text(ms->mod, "play.at_end", ms->loop ? "continue" : "stop");
            if (p_set_repeat) p_set_repeat(ms->mod, ms->loop ? -1 : 0);
            if (order >= 0 && p_set_pos_order_row) {
                p_set_pos_order_row(ms->mod, order, row >= 0 ? row : 0);
            }
            ms->paused = 0;
            ms->playing = 1;
        }
    }
    pthread_mutex_unlock(&g_audio_mtx);

    if (fresh_mod && p_destroy) p_destroy(fresh_mod);
    if (old_mod && p_destroy) p_destroy(old_mod);
}

void zc_audio_music_set_pos(uint32_t handle, int order, int row) {
    pthread_mutex_lock(&g_audio_mtx);
    ZcMusicSlot *ms = find_music_slot_locked(handle);
    if (ms && ms->mod && order >= 0 && p_set_pos_order_row) {
        p_set_pos_order_row(ms->mod, order, row >= 0 ? row : 0);
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

void zc_audio_music_stop(uint32_t handle) {
    pthread_mutex_lock(&g_audio_mtx);
    if (handle == 0u) {
        for (int i = 0; i < ZC_MAX_MUSIC_SLOTS; ++i) {
            if (g_music_slots[i].in_use) {
                g_music_slots[i].playing = 0;
                g_music_slots[i].paused = 0;
            }
        }
    } else {
        ZcMusicSlot *ms = find_music_slot_locked(handle);
        if (ms) {
            ms->playing = 0;
            ms->paused = 0;
        }
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

void zc_audio_music_pause(uint32_t handle) {
    pthread_mutex_lock(&g_audio_mtx);
    ZcMusicSlot *ms = find_music_slot_locked(handle);
    if (ms && ms->playing) {
        ms->paused = 1;
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

void zc_audio_music_resume(uint32_t handle) {
    zc_audio_engine_init(g_native_lib_dir);
    pthread_mutex_lock(&g_audio_mtx);
    ZcMusicSlot *ms = find_music_slot_locked(handle);
    if (ms && ms->mod) {
        ms->paused = 0;
        ms->playing = 1;
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

void zc_audio_music_free(uint32_t handle) {
    openmpt_module *mods[ZC_MAX_MUSIC_SLOTS] = {0};
    uint8_t *raws[ZC_MAX_MUSIC_SLOTS] = {0};
    int cnt = 0;

    pthread_mutex_lock(&g_audio_mtx);
    if (handle == 0u) {
        for (int i = 0; i < ZC_MAX_MUSIC_SLOTS; ++i) {
            if (g_music_slots[i].in_use) {
                mods[cnt] = g_music_slots[i].mod;
                raws[cnt] = g_music_slots[i].raw_data;
                cnt++;
                memset(&g_music_slots[i], 0, sizeof(g_music_slots[i]));
            }
        }
        g_last_music_handle = 0;
    } else {
        ZcMusicSlot *ms = find_music_slot_locked(handle);
        if (ms) {
            mods[0] = ms->mod;
            raws[0] = ms->raw_data;
            cnt = 1;
            memset(ms, 0, sizeof(*ms));
            if (g_last_music_handle == handle) g_last_music_handle = 0;
        }
    }
    pthread_mutex_unlock(&g_audio_mtx);

    for (int i = 0; i < cnt; ++i) {
        if (mods[i] && p_destroy) p_destroy(mods[i]);
        free(raws[i]);
    }
}

void zc_audio_music_set_attrs(uint32_t handle, float vol01, int set_vol, float pan, int set_pan) {
    pthread_mutex_lock(&g_audio_mtx);
    ZcMusicSlot *ms = find_music_slot_locked(handle);
    if (ms) {
        if (set_vol) ms->vol = clamp_f(vol01, 0.0f, 1.0f);
        if (set_pan) ms->pan = clamp_f(pan, -1.0f, 1.0f);
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

int zc_audio_music_is_active(uint32_t handle) {
    pthread_mutex_lock(&g_audio_mtx);
    int res = 0;
    ZcMusicSlot *ms = find_music_slot_locked(handle);
    if (ms && ms->playing) {
        res = ms->paused ? 3 : 1; /* BASS_ACTIVE_PAUSED=3, BASS_ACTIVE_PLAYING=1 */
    }
    pthread_mutex_unlock(&g_audio_mtx);
    return res;
}

void zc_audio_music_set_global_volume(float vol01) {
    pthread_mutex_lock(&g_audio_mtx);
    g_global_music_vol = clamp_f(vol01, 0.0f, 1.0f);
    pthread_mutex_unlock(&g_audio_mtx);
}

void zc_audio_music_set_global_pause(int paused) {
    pthread_mutex_lock(&g_audio_mtx);
    g_global_music_paused = paused ? 1 : 0;
    pthread_mutex_unlock(&g_audio_mtx);
}

void zc_audio_set_app_paused(int paused) {
    int p = paused ? 1 : 0;
    __atomic_store_n(&g_app_audio_paused, p, __ATOMIC_RELEASE);
    if (!p && __atomic_load_n(&g_stream_needs_reopen, __ATOMIC_ACQUIRE)) {
        zc_audio_engine_init(g_native_lib_dir);
    }
}

int zc_audio_sfx_alloc_buf(void) {
    pthread_mutex_lock(&g_audio_mtx);
    int found = -1;
    for (int i = 0; i < ZC_MAX_SFX_BUFS; ++i) {
        if (!g_sfx_bufs[i].in_use) {
            memset(&g_sfx_bufs[i], 0, sizeof(g_sfx_bufs[i]));
            g_sfx_bufs[i].in_use = 1;
            g_sfx_bufs[i].refcount = 1;
            found = i;
            break;
        }
    }
    pthread_mutex_unlock(&g_audio_mtx);
    return found;
}

void zc_audio_sfx_upload(int buf_id, const void *pcm, size_t bytes,
                         int sample_rate, int channels, int bits_per_sample) {
    if (buf_id < 0 || buf_id >= ZC_MAX_SFX_BUFS || !pcm || bytes == 0u) return;
    if (channels <= 0) channels = 1;
    if (bits_per_sample != 8 && bits_per_sample != 16) bits_per_sample = 16;
    if (sample_rate <= 0) sample_rate = ZC_AUDIO_SAMPLE_RATE;

    size_t frame_bytes = (size_t)channels * (size_t)(bits_per_sample / 8);
    if (frame_bytes == 0u) return;
    uint32_t frames = (uint32_t)(bytes / frame_bytes);
    if (frames == 0u) return;

    float *stereo = (float *)malloc((size_t)frames * 2u * sizeof(float));
    if (!stereo) return;

    if (bits_per_sample == 16) {
        const int16_t *s16 = (const int16_t *)pcm;
        if (channels == 1) {
            for (uint32_t i = 0; i < frames; ++i) {
                float v = (float)s16[i] / 32768.0f;
                stereo[i * 2u + 0u] = v;
                stereo[i * 2u + 1u] = v;
            }
        } else {
            for (uint32_t i = 0; i < frames; ++i) {
                stereo[i * 2u + 0u] = (float)s16[i * (size_t)channels + 0u] / 32768.0f;
                stereo[i * 2u + 1u] = (float)s16[i * (size_t)channels + 1u] / 32768.0f;
            }
        }
    } else {
        const uint8_t *u8 = (const uint8_t *)pcm;
        if (channels == 1) {
            for (uint32_t i = 0; i < frames; ++i) {
                float v = ((float)u8[i] - 128.0f) / 128.0f;
                stereo[i * 2u + 0u] = v;
                stereo[i * 2u + 1u] = v;
            }
        } else {
            for (uint32_t i = 0; i < frames; ++i) {
                stereo[i * 2u + 0u] = ((float)u8[i * (size_t)channels + 0u] - 128.0f) / 128.0f;
                stereo[i * 2u + 1u] = ((float)u8[i * (size_t)channels + 1u] - 128.0f) / 128.0f;
            }
        }
    }

    pthread_mutex_lock(&g_audio_mtx);
    float *old = NULL;
    if (g_sfx_bufs[buf_id].in_use) {
        old = g_sfx_bufs[buf_id].pcm;
        g_sfx_bufs[buf_id].pcm = stereo;
        g_sfx_bufs[buf_id].sample_rate = sample_rate;
        g_sfx_bufs[buf_id].channels = channels;
        g_sfx_bufs[buf_id].frames = frames;
    } else {
        old = stereo;
    }
    pthread_mutex_unlock(&g_audio_mtx);
    free(old);
}

int zc_audio_sfx_alloc_voice(int buf_id, int default_freq) {
    if (buf_id < 0 || buf_id >= ZC_MAX_SFX_BUFS) return -1;
    pthread_mutex_lock(&g_audio_mtx);
    int found = -1;
    for (int i = 0; i < ZC_MAX_SFX_VOICES; ++i) {
        if (!g_sfx_voices[i].in_use) {
            ZcSfxVoice *vc = &g_sfx_voices[i];
            memset(vc, 0, sizeof(*vc));
            vc->in_use = 1;
            vc->buf_id = buf_id;
            vc->freq_hz = (default_freq > 0) ? default_freq : g_sfx_bufs[buf_id].sample_rate;
            vc->vol = 1.0f;
            vc->pan = 0.0f;
            if (g_sfx_bufs[buf_id].in_use) g_sfx_bufs[buf_id].refcount++;
            found = i;
            break;
        }
    }
    pthread_mutex_unlock(&g_audio_mtx);
    return found;
}

void zc_audio_sfx_release_voice(int voice_id) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    float *to_free = NULL;
    pthread_mutex_lock(&g_audio_mtx);
    ZcSfxVoice *vc = &g_sfx_voices[voice_id];
    if (vc->in_use) {
        int bid = vc->buf_id;
        memset(vc, 0, sizeof(*vc));
        if (bid >= 0 && bid < ZC_MAX_SFX_BUFS && g_sfx_bufs[bid].in_use) {
            if (--g_sfx_bufs[bid].refcount <= 0) {
                to_free = g_sfx_bufs[bid].pcm;
                memset(&g_sfx_bufs[bid], 0, sizeof(g_sfx_bufs[bid]));
            }
        }
    }
    pthread_mutex_unlock(&g_audio_mtx);
    free(to_free);
}

void zc_audio_sfx_play(int voice_id, int looping) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    zc_audio_engine_init(g_native_lib_dir);
    pthread_mutex_lock(&g_audio_mtx);
    ZcSfxVoice *vc = &g_sfx_voices[voice_id];
    if (vc->in_use) {
        vc->looping = looping ? 1 : 0;
        vc->playing = 1;
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

void zc_audio_sfx_stop(int voice_id) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_audio_mtx);
    if (g_sfx_voices[voice_id].in_use) {
        g_sfx_voices[voice_id].playing = 0;
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

void zc_audio_sfx_set_pos(int voice_id, uint32_t frame_pos) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_audio_mtx);
    ZcSfxVoice *vc = &g_sfx_voices[voice_id];
    if (vc->in_use) {
        vc->pos = (double)frame_pos;
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

void zc_audio_sfx_set_vol(int voice_id, float vol01) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_audio_mtx);
    if (g_sfx_voices[voice_id].in_use) {
        g_sfx_voices[voice_id].vol = clamp_f(vol01, 0.0f, 1.0f);
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

void zc_audio_sfx_set_pan(int voice_id, float pan_m1_p1) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_audio_mtx);
    if (g_sfx_voices[voice_id].in_use) {
        g_sfx_voices[voice_id].pan = clamp_f(pan_m1_p1, -1.0f, 1.0f);
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

void zc_audio_sfx_set_freq(int voice_id, int freq_hz) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_audio_mtx);
    ZcSfxVoice *vc = &g_sfx_voices[voice_id];
    if (vc->in_use && freq_hz > 100) {
        vc->freq_hz = freq_hz;
    }
    pthread_mutex_unlock(&g_audio_mtx);
}

int zc_audio_sfx_is_playing(int voice_id) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return 0;
    pthread_mutex_lock(&g_audio_mtx);
    int p = (g_sfx_voices[voice_id].in_use && g_sfx_voices[voice_id].playing) ? 1 : 0;
    pthread_mutex_unlock(&g_audio_mtx);
    return p;
}

/* Legacy compatibility wrappers */
int zc_audio_start(const char *mo3_path, const char *native_lib_dir) {
    uint32_t h = zc_audio_music_load_file(mo3_path, 1, native_lib_dir);
    if (!h) return 0;
    zc_audio_music_play_ex(h, -1, 0, 1, 1, 0);
    return 1;
}

void zc_audio_toggle(void) {
    uint32_t h = g_last_music_handle;
    if (!h) return;
    int act = zc_audio_music_is_active(h);
    if (act == 1) zc_audio_music_pause(h);
    else zc_audio_music_resume(h);
}

int zc_audio_is_playing(void) {
    return g_last_music_handle ? (zc_audio_music_is_active(g_last_music_handle) == 1) : 0;
}

int zc_audio_is_loaded(void) {
    return g_last_music_handle != 0u;
}

void zc_audio_stop(void) {
    zc_audio_music_stop(0u);
}
