#ifndef ZC_AUDIO_OPENMPT_H
#define ZC_AUDIO_OPENMPT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int  zc_audio_engine_init(const char *native_lib_dir);
void zc_audio_engine_shutdown(void);

uint32_t zc_audio_music_load_file(const char *mo3_path, int loop, const char *native_lib_dir);
uint32_t zc_audio_music_load_mem(const void *data, size_t size, int loop, const char *native_lib_dir);
void zc_audio_music_play_ex(uint32_t handle, int order, int row, int loop, int update_flags, int reset);
void zc_audio_music_set_pos(uint32_t handle, int order, int row);
void zc_audio_music_stop(uint32_t handle);
void zc_audio_music_pause(uint32_t handle);
void zc_audio_music_resume(uint32_t handle);
void zc_audio_music_free(uint32_t handle);
void zc_audio_music_set_attrs(uint32_t handle, float vol01, int set_vol, float pan, int set_pan);
int  zc_audio_music_is_active(uint32_t handle);
void zc_audio_music_set_global_volume(float vol01);
void zc_audio_music_set_global_pause(int paused);
void zc_audio_set_app_paused(int paused);

int  zc_audio_sfx_alloc_buf(void);
void zc_audio_sfx_upload(int buf_id, const void *pcm, size_t bytes,
                         int sample_rate, int channels, int bits_per_sample);
int  zc_audio_sfx_alloc_voice(int buf_id, int default_freq);
void zc_audio_sfx_release_voice(int voice_id);
void zc_audio_sfx_play(int voice_id, int looping);
void zc_audio_sfx_stop(int voice_id);
void zc_audio_sfx_set_pos(int voice_id, uint32_t frame_pos);
void zc_audio_sfx_set_vol(int voice_id, float vol01);
void zc_audio_sfx_set_pan(int voice_id, float pan_m1_p1);
void zc_audio_sfx_set_freq(int voice_id, int freq_hz);
int  zc_audio_sfx_is_playing(int voice_id);

/* Legacy compatibility helpers */
int  zc_audio_start(const char *mo3_path, const char *native_lib_dir);
void zc_audio_toggle(void);
int  zc_audio_is_playing(void);
int  zc_audio_is_loaded(void);
void zc_audio_stop(void);

#ifdef __cplusplus
}
#endif

#endif /* ZC_AUDIO_OPENMPT_H */
