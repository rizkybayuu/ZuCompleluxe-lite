#include "zc_ios_audio.h"
#include "../common/zc_platform.h"

#include <AudioToolbox/AudioToolbox.h>
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "ZuAudioiOS"
#define ZC_AUDIO_SAMPLE_RATE 44100
#define ZC_AUDIO_BUF_FRAMES  1024
#define ZC_AUDIO_NUM_BUFS    3
#define ZC_MAX_MUSIC_SLOTS   8
#define ZC_MUSIC_HANDLE_BASE 0x5001u
#define ZC_MAX_SFX_BUFS      256
#define ZC_MAX_SFX_VOICES    128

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

typedef struct {
    int             in_use;
    uint32_t        handle;
    openmpt_module *mod;
    int             playing;
    int             paused;
    int             loop;
    float           vol;
    float           pan;
} ZcMusicSlot;

typedef struct {
    int      in_use;
    int      sample_rate;
    int      channels;
    uint32_t frames;
    int16_t *pcm;
} ZcSfxBuffer;

typedef struct {
    int    in_use;
    int    buf_id;
    int    playing;
    int    looping;
    double pos;
    int    freq_hz;
    float  vol;
    float  pan;
} ZcSfxVoice;

static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_aq_mtx = PTHREAD_MUTEX_INITIALIZER;
static AudioQueueRef g_aq = NULL;
static AudioQueueBufferRef g_aq_bufs[ZC_AUDIO_NUM_BUFS] = {0};
static int g_aq_running = 0;
static volatile int g_app_paused = 0;
static volatile int g_global_music_paused = 0;
static float g_global_music_vol = 1.0f;

static ZcMusicSlot g_music[ZC_MAX_MUSIC_SLOTS];
static uint32_t g_last_music_handle = 0u;
static ZcSfxBuffer g_sfx_bufs[ZC_MAX_SFX_BUFS];
static ZcSfxVoice  g_sfx_voices[ZC_MAX_SFX_VOICES];
static float g_mix_buf[ZC_AUDIO_BUF_FRAMES * 2];
static float g_bgm_buf[ZC_AUDIO_BUF_FRAMES * 2];

static int g_openmpt_checked = 0;
static fn_create_from_memory2 p_create = NULL;
static fn_destroy p_destroy = NULL;
static fn_select_subsong p_select_subsong = NULL;
static fn_set_repeat_count p_set_repeat = NULL;
static fn_read_interleaved_float_stereo p_read_stereo = NULL;
static fn_set_position_order_row p_set_pos = NULL;

static float clampf_ios(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static int ensure_openmpt_ios(const char *native_lib_dir) {
    if (p_create && p_destroy && p_read_stereo) return 1;
    if (g_openmpt_checked) return 0;
    g_openmpt_checked = 1;

    void *h = dlopen(NULL, RTLD_NOW);
    if (!h || !dlsym(h, "openmpt_module_create_from_memory2")) {
        h = NULL;
        if (native_lib_dir && native_lib_dir[0]) {
            char p[1152];
            snprintf(p, sizeof(p), "%s/libopenmpt.dylib", native_lib_dir);
            h = dlopen(p, RTLD_NOW | RTLD_LOCAL);
        }
        if (!h) h = dlopen("@executable_path/Frameworks/libopenmpt.framework/libopenmpt", RTLD_NOW | RTLD_LOCAL);
    }
    if (!h) {
        ZC_LOGW(TAG, "libopenmpt not embedded — .mo3 BGM muted (SFX active)");
        return 0;
    }
    p_create         = (fn_create_from_memory2)dlsym(h, "openmpt_module_create_from_memory2");
    p_destroy        = (fn_destroy)dlsym(h, "openmpt_module_destroy");
    p_select_subsong = (fn_select_subsong)dlsym(h, "openmpt_module_select_subsong");
    p_set_repeat     = (fn_set_repeat_count)dlsym(h, "openmpt_module_set_repeat_count");
    p_read_stereo    = (fn_read_interleaved_float_stereo)dlsym(h, "openmpt_module_read_interleaved_float_stereo");
    p_set_pos        = (fn_set_position_order_row)dlsym(h, "openmpt_module_set_position_order_row");
    return (p_create && p_destroy && p_read_stereo) ? 1 : 0;
}

static void render_audio_locked(float *out, uint32_t frames) {
    memset(out, 0, (size_t)frames * 2u * sizeof(float));
    if (g_app_paused) return;

    if (!g_global_music_paused && p_read_stereo) {
        for (int i = 0; i < ZC_MAX_MUSIC_SLOTS; ++i) {
            ZcMusicSlot *ms = &g_music[i];
            if (!ms->in_use || !ms->mod || !ms->playing || ms->paused) continue;
            size_t got = p_read_stereo(ms->mod, ZC_AUDIO_SAMPLE_RATE, frames, g_bgm_buf);
            if (got == 0) {
                ms->playing = 0;
                continue;
            }
            float vol = clampf_ios(ms->vol * g_global_music_vol, 0.0f, 1.0f);
            float pan = clampf_ios(ms->pan, -1.0f, 1.0f);
            float gl = vol * (pan > 0.0f ? (1.0f - pan) : 1.0f);
            float gr = vol * (pan < 0.0f ? (1.0f + pan) : 1.0f);
            for (size_t f = 0; f < got; ++f) {
                out[f * 2 + 0] += g_bgm_buf[f * 2 + 0] * gl;
                out[f * 2 + 1] += g_bgm_buf[f * 2 + 1] * gr;
            }
        }
    }

    for (int v = 0; v < ZC_MAX_SFX_VOICES; ++v) {
        ZcSfxVoice *vc = &g_sfx_voices[v];
        if (!vc->in_use || !vc->playing) continue;
        if (vc->buf_id < 0 || vc->buf_id >= ZC_MAX_SFX_BUFS) { vc->playing = 0; continue; }
        ZcSfxBuffer *bf = &g_sfx_bufs[vc->buf_id];
        if (!bf->in_use || !bf->pcm || bf->frames == 0) { vc->playing = 0; continue; }
        double step = (double)(vc->freq_hz > 0 ? vc->freq_hz : bf->sample_rate) / (double)ZC_AUDIO_SAMPLE_RATE;
        float vol = clampf_ios(vc->vol, 0.0f, 1.0f) * (1.0f / 32768.0f);
        float pan = clampf_ios(vc->pan, -1.0f, 1.0f);
        float gl = vol * (pan > 0.0f ? (1.0f - pan) : 1.0f);
        float gr = vol * (pan < 0.0f ? (1.0f + pan) : 1.0f);
        for (uint32_t f = 0; f < frames; ++f) {
            uint32_t idx = (uint32_t)vc->pos;
            if (idx >= bf->frames) {
                if (vc->looping) {
                    vc->pos = fmod(vc->pos, (double)bf->frames);
                    idx = (uint32_t)vc->pos;
                } else {
                    vc->playing = 0;
                    break;
                }
            }
            float l, r;
            if (bf->channels == 2) {
                l = (float)bf->pcm[idx * 2 + 0];
                r = (float)bf->pcm[idx * 2 + 1];
            } else {
                l = r = (float)bf->pcm[idx];
            }
            out[f * 2 + 0] += l * gl;
            out[f * 2 + 1] += r * gr;
            vc->pos += step;
        }
    }
}

static void aq_callback(void *ud, AudioQueueRef q, AudioQueueBufferRef buf) {
    (void)ud;
    if (!g_aq_running) return;
    pthread_mutex_lock(&g_mtx);
    render_audio_locked(g_mix_buf, ZC_AUDIO_BUF_FRAMES);
    pthread_mutex_unlock(&g_mtx);

    int16_t *dst = (int16_t *)buf->mAudioData;
    for (uint32_t i = 0; i < ZC_AUDIO_BUF_FRAMES * 2u; ++i) {
        float s = clampf_ios(g_mix_buf[i], -1.0f, 1.0f);
        dst[i] = (int16_t)(s * 32767.0f);
    }
    buf->mAudioDataByteSize = ZC_AUDIO_BUF_FRAMES * 2u * sizeof(int16_t);
    AudioQueueEnqueueBuffer(q, buf, 0, NULL);
}

static int create_audio_queue_locked(void) {
    AudioStreamBasicDescription fmt;
    memset(&fmt, 0, sizeof(fmt));
    fmt.mSampleRate = ZC_AUDIO_SAMPLE_RATE;
    fmt.mFormatID = kAudioFormatLinearPCM;
    fmt.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
    fmt.mBitsPerChannel = 16;
    fmt.mChannelsPerFrame = 2;
    fmt.mBytesPerFrame = 4;
    fmt.mFramesPerPacket = 1;
    fmt.mBytesPerPacket = 4;

    OSStatus st = AudioQueueNewOutput(&fmt, aq_callback, NULL, NULL, NULL, 0, &g_aq);
    if (st != noErr || !g_aq) {
        ZC_LOGE(TAG, "AudioQueueNewOutput failed: %d", (int)st);
        g_aq = NULL;
        return -1;
    }
    g_aq_running = 1;
    UInt32 byte_sz = ZC_AUDIO_BUF_FRAMES * 2u * sizeof(int16_t);
    for (int i = 0; i < ZC_AUDIO_NUM_BUFS; ++i) {
        g_aq_bufs[i] = NULL;
        if (AudioQueueAllocateBuffer(g_aq, byte_sz, &g_aq_bufs[i]) == noErr) {
            memset(g_aq_bufs[i]->mAudioData, 0, byte_sz);
            g_aq_bufs[i]->mAudioDataByteSize = byte_sz;
            AudioQueueEnqueueBuffer(g_aq, g_aq_bufs[i], 0, NULL);
        }
    }
    return 0;
}

int zc_audio_engine_init(const char *native_lib_dir) {
    ensure_openmpt_ios(native_lib_dir);
    pthread_mutex_lock(&g_aq_mtx);
    if (g_aq_running && g_aq) {
        pthread_mutex_unlock(&g_aq_mtx);
        return 0;
    }
    zc_ios_audio_configure_session();
    if (create_audio_queue_locked() != 0) {
        pthread_mutex_unlock(&g_aq_mtx);
        return -1;
    }
    if (!g_app_paused) {
        AudioQueueStart(g_aq, NULL);
    }
    pthread_mutex_unlock(&g_aq_mtx);
    ZC_LOGI(TAG, "CoreAudio AudioQueue initialized (%d Hz stereo)", ZC_AUDIO_SAMPLE_RATE);
    return 0;
}

void zc_audio_engine_shutdown(void) {
    pthread_mutex_lock(&g_aq_mtx);
    if (g_aq_running && g_aq) {
        AudioQueueRef q = g_aq;
        g_aq_running = 0;
        g_aq = NULL;
        pthread_mutex_unlock(&g_aq_mtx);
        AudioQueueStop(q, true);
        AudioQueueDispose(q, true);
    } else {
        g_aq_running = 0;
        g_aq = NULL;
        pthread_mutex_unlock(&g_aq_mtx);
    }
    pthread_mutex_lock(&g_mtx);
    for (int i = 0; i < ZC_MAX_MUSIC_SLOTS; ++i) {
        if (g_music[i].mod && p_destroy) p_destroy(g_music[i].mod);
        memset(&g_music[i], 0, sizeof(g_music[i]));
    }
    for (int i = 0; i < ZC_MAX_SFX_BUFS; ++i) {
        free(g_sfx_bufs[i].pcm);
        memset(&g_sfx_bufs[i], 0, sizeof(g_sfx_bufs[i]));
    }
    memset(g_sfx_voices, 0, sizeof(g_sfx_voices));
    pthread_mutex_unlock(&g_mtx);
}

static ZcMusicSlot *find_slot(uint32_t handle) {
    for (int i = 0; i < ZC_MAX_MUSIC_SLOTS; ++i) {
        if (g_music[i].in_use && g_music[i].handle == handle) return &g_music[i];
    }
    return NULL;
}

uint32_t zc_audio_music_load_mem(const void *data, size_t size, int loop, const char *native_lib_dir) {
    if (!data || size == 0 || !ensure_openmpt_ios(native_lib_dir)) return 0u;
    int err = 0;
    const char *errmsg = NULL;
    openmpt_module *mod = p_create(data, size, NULL, NULL, NULL, NULL, &err, &errmsg, NULL);
    if (!mod) return 0u;
    if (p_set_repeat) p_set_repeat(mod, loop ? -1 : 0);

    pthread_mutex_lock(&g_mtx);
    for (int i = 0; i < ZC_MAX_MUSIC_SLOTS; ++i) {
        if (!g_music[i].in_use) {
            g_music[i].in_use = 1;
            g_music[i].handle = ZC_MUSIC_HANDLE_BASE + (uint32_t)i;
            g_music[i].mod = mod;
            g_music[i].playing = 0;
            g_music[i].paused = 0;
            g_music[i].loop = loop;
            g_music[i].vol = 1.0f;
            g_music[i].pan = 0.0f;
            g_last_music_handle = g_music[i].handle;
            pthread_mutex_unlock(&g_mtx);
            return g_music[i].handle;
        }
    }
    pthread_mutex_unlock(&g_mtx);
    if (p_destroy) p_destroy(mod);
    return 0u;
}

uint32_t zc_audio_music_load_file(const char *mo3_path, int loop, const char *native_lib_dir) {
    if (!mo3_path || !mo3_path[0]) return 0u;
    FILE *fp = fopen(mo3_path, "rb");
    if (!fp) return 0u;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    rewind(fp);
    if (sz <= 0 || sz > 32 * 1024 * 1024) { fclose(fp); return 0u; }
    void *buf = malloc((size_t)sz);
    if (!buf) { fclose(fp); return 0u; }
    size_t nr = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    uint32_t h = (nr == (size_t)sz) ? zc_audio_music_load_mem(buf, (size_t)sz, loop, native_lib_dir) : 0u;
    free(buf);
    return h;
}

void zc_audio_music_play_ex(uint32_t handle, int order, int row, int loop, int update_flags, int reset) {
    (void)update_flags;
    pthread_mutex_lock(&g_mtx);
    ZcMusicSlot *ms = find_slot(handle);
    if (ms && ms->mod) {
        ms->loop = loop;
        if (p_set_repeat) p_set_repeat(ms->mod, loop ? -1 : 0);
        if (reset && p_set_pos) p_set_pos(ms->mod, order >= 0 ? order : 0, row >= 0 ? row : 0);
        ms->playing = 1;
        ms->paused = 0;
    }
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_music_set_pos(uint32_t handle, int order, int row) {
    pthread_mutex_lock(&g_mtx);
    ZcMusicSlot *ms = find_slot(handle);
    if (ms && ms->mod && p_set_pos) p_set_pos(ms->mod, order, row);
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_music_stop(uint32_t handle) {
    pthread_mutex_lock(&g_mtx);
    ZcMusicSlot *ms = find_slot(handle);
    if (ms) { ms->playing = 0; ms->paused = 0; }
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_music_pause(uint32_t handle) {
    pthread_mutex_lock(&g_mtx);
    ZcMusicSlot *ms = find_slot(handle);
    if (ms) ms->paused = 1;
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_music_resume(uint32_t handle) {
    pthread_mutex_lock(&g_mtx);
    ZcMusicSlot *ms = find_slot(handle);
    if (ms) ms->paused = 0;
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_music_free(uint32_t handle) {
    pthread_mutex_lock(&g_mtx);
    ZcMusicSlot *ms = find_slot(handle);
    if (ms) {
        if (ms->mod && p_destroy) p_destroy(ms->mod);
        memset(ms, 0, sizeof(*ms));
    }
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_music_set_attrs(uint32_t handle, float vol01, int set_vol, float pan, int set_pan) {
    pthread_mutex_lock(&g_mtx);
    ZcMusicSlot *ms = find_slot(handle);
    if (ms) {
        if (set_vol) ms->vol = clampf_ios(vol01, 0.0f, 1.0f);
        if (set_pan) ms->pan = clampf_ios(pan, -1.0f, 1.0f);
    }
    pthread_mutex_unlock(&g_mtx);
}

int zc_audio_music_is_active(uint32_t handle) {
    pthread_mutex_lock(&g_mtx);
    ZcMusicSlot *ms = find_slot(handle);
    int act = (ms && ms->playing && !ms->paused) ? 1 : 0;
    pthread_mutex_unlock(&g_mtx);
    return act;
}

void zc_audio_music_set_global_volume(float vol01) {
    pthread_mutex_lock(&g_mtx);
    g_global_music_vol = clampf_ios(vol01, 0.0f, 1.0f);
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_music_set_global_pause(int paused) {
    g_global_music_paused = paused ? 1 : 0;
}

void zc_audio_set_app_paused(int paused) {
    int p = paused ? 1 : 0;
    g_app_paused = p;
    pthread_mutex_lock(&g_aq_mtx);
    if (g_aq_running && g_aq) {
        if (p) {
            AudioQueuePause(g_aq);
        } else {
            zc_ios_audio_configure_session();
            AudioQueueStart(g_aq, NULL);
        }
    }
    pthread_mutex_unlock(&g_aq_mtx);
}

void zc_audio_ios_handle_interruption(int began) {
    pthread_mutex_lock(&g_aq_mtx);
    if (g_aq_running && g_aq) {
        if (began) {
            AudioQueuePause(g_aq);
        } else if (!g_app_paused) {
            zc_ios_audio_configure_session();
            AudioQueueStart(g_aq, NULL);
        }
    }
    pthread_mutex_unlock(&g_aq_mtx);
}

void zc_audio_ios_ensure_running(void) {
    pthread_mutex_lock(&g_aq_mtx);
    if (g_aq_running && g_aq && !g_app_paused) {
        AudioQueueStart(g_aq, NULL);
    }
    pthread_mutex_unlock(&g_aq_mtx);
}

void zc_audio_ios_reset_queue(void) {
    AudioQueueRef old_q = NULL;
    pthread_mutex_lock(&g_aq_mtx);
    if (!g_aq_running && !g_aq) {
        pthread_mutex_unlock(&g_aq_mtx);
        return;
    }
    old_q = g_aq;
    g_aq_running = 0;
    g_aq = NULL;
    pthread_mutex_unlock(&g_aq_mtx);
    if (old_q) {
        AudioQueueStop(old_q, true);
        AudioQueueDispose(old_q, true);
    }
    pthread_mutex_lock(&g_aq_mtx);
    if (create_audio_queue_locked() == 0 && !g_app_paused) {
        AudioQueueStart(g_aq, NULL);
    }
    pthread_mutex_unlock(&g_aq_mtx);
}

int zc_audio_sfx_alloc_buf(void) {
    pthread_mutex_lock(&g_mtx);
    for (int i = 0; i < ZC_MAX_SFX_BUFS; ++i) {
        if (!g_sfx_bufs[i].in_use) {
            g_sfx_bufs[i].in_use = 1;
            pthread_mutex_unlock(&g_mtx);
            return i;
        }
    }
    pthread_mutex_unlock(&g_mtx);
    return -1;
}

void zc_audio_sfx_upload(int buf_id, const void *pcm, size_t bytes,
                         int sample_rate, int channels, int bits_per_sample) {
    if (buf_id < 0 || buf_id >= ZC_MAX_SFX_BUFS || !pcm || bytes == 0) return;
    int ch = (channels == 2) ? 2 : 1;
    int bps = (bits_per_sample == 8) ? 8 : 16;
    uint32_t frames = (uint32_t)(bytes / (size_t)(ch * (bps / 8)));
    if (frames == 0) return;
    int16_t *dst = (int16_t *)malloc((size_t)frames * (size_t)ch * sizeof(int16_t));
    if (!dst) return;
    if (bps == 8) {
        const uint8_t *s8 = (const uint8_t *)pcm;
        for (uint32_t i = 0; i < frames * (uint32_t)ch; ++i) dst[i] = (int16_t)(((int)s8[i] - 128) << 8);
    } else {
        memcpy(dst, pcm, (size_t)frames * (size_t)ch * sizeof(int16_t));
    }
    pthread_mutex_lock(&g_mtx);
    free(g_sfx_bufs[buf_id].pcm);
    g_sfx_bufs[buf_id].pcm = dst;
    g_sfx_bufs[buf_id].frames = frames;
    g_sfx_bufs[buf_id].channels = ch;
    g_sfx_bufs[buf_id].sample_rate = sample_rate > 0 ? sample_rate : 22050;
    pthread_mutex_unlock(&g_mtx);
}

int zc_audio_sfx_alloc_voice(int buf_id, int default_freq) {
    pthread_mutex_lock(&g_mtx);
    for (int i = 0; i < ZC_MAX_SFX_VOICES; ++i) {
        if (!g_sfx_voices[i].in_use) {
            g_sfx_voices[i].in_use = 1;
            g_sfx_voices[i].buf_id = buf_id;
            g_sfx_voices[i].freq_hz = default_freq;
            g_sfx_voices[i].vol = 1.0f;
            g_sfx_voices[i].pan = 0.0f;
            g_sfx_voices[i].pos = 0.0;
            g_sfx_voices[i].playing = 0;
            g_sfx_voices[i].looping = 0;
            pthread_mutex_unlock(&g_mtx);
            return i;
        }
    }
    pthread_mutex_unlock(&g_mtx);
    return -1;
}

void zc_audio_sfx_release_voice(int voice_id) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_mtx);
    memset(&g_sfx_voices[voice_id], 0, sizeof(g_sfx_voices[voice_id]));
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_sfx_play(int voice_id, int looping) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_mtx);
    g_sfx_voices[voice_id].looping = looping ? 1 : 0;
    g_sfx_voices[voice_id].playing = 1;
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_sfx_stop(int voice_id) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_mtx);
    g_sfx_voices[voice_id].playing = 0;
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_sfx_set_pos(int voice_id, uint32_t frame_pos) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_mtx);
    g_sfx_voices[voice_id].pos = (double)frame_pos;
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_sfx_set_vol(int voice_id, float vol01) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_mtx);
    g_sfx_voices[voice_id].vol = clampf_ios(vol01, 0.0f, 1.0f);
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_sfx_set_pan(int voice_id, float pan_m1_p1) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_mtx);
    g_sfx_voices[voice_id].pan = clampf_ios(pan_m1_p1, -1.0f, 1.0f);
    pthread_mutex_unlock(&g_mtx);
}

void zc_audio_sfx_set_freq(int voice_id, int freq_hz) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return;
    pthread_mutex_lock(&g_mtx);
    g_sfx_voices[voice_id].freq_hz = freq_hz;
    pthread_mutex_unlock(&g_mtx);
}

int zc_audio_sfx_is_playing(int voice_id) {
    if (voice_id < 0 || voice_id >= ZC_MAX_SFX_VOICES) return 0;
    pthread_mutex_lock(&g_mtx);
    int p = g_sfx_voices[voice_id].playing;
    pthread_mutex_unlock(&g_mtx);
    return p;
}

int zc_audio_start(const char *mo3_path, const char *native_lib_dir) {
    uint32_t h = zc_audio_music_load_file(mo3_path, 1, native_lib_dir);
    if (!h) return -1;
    zc_audio_music_play_ex(h, 0, 0, 1, 0, 1);
    return 0;
}

void zc_audio_toggle(void) {
    g_global_music_paused = !g_global_music_paused;
}

int zc_audio_is_playing(void) {
    return g_last_music_handle ? zc_audio_music_is_active(g_last_music_handle) : 0;
}

int zc_audio_is_loaded(void) {
    return g_last_music_handle != 0u;
}

void zc_audio_stop(void) {
    if (g_last_music_handle) zc_audio_music_stop(g_last_music_handle);
}
