#ifndef ZC_IOS_AUDIO_H
#define ZC_IOS_AUDIO_H

#include "../android/jni/zc_audio_openmpt.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Uses CoreAudio AudioQueue (AudioToolbox) + optional weak/static libopenmpt. */
void zc_ios_audio_configure_session(void);
void zc_audio_ios_handle_interruption(int began);
void zc_audio_ios_ensure_running(void);
void zc_audio_ios_reset_queue(void);

#ifdef __cplusplus
}
#endif

#endif /* ZC_IOS_AUDIO_H */
