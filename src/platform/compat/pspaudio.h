#ifndef COMPAT_PSPAUDIO_H
#define COMPAT_PSPAUDIO_H

#ifdef __cplusplus
extern "C" {
#endif

#define PSP_AUDIO_VOLUME_MAX 0x8000
#define PSP_AUDIO_CHANNEL_STEREO 0
#define PSP_AUDIO_FORMAT_STEREO 0

static inline int sceAudioChReserve(int channel, int samplecount, int format) {
    (void)channel; (void)samplecount; (void)format;
    return 0;
}
static inline int sceAudioChRelease(int channel) { (void)channel; return 0; }
static inline int sceAudioOutputBlocking(int channel, int vol, void* buf) {
    (void)channel; (void)vol; (void)buf; return 0;
}
static inline int sceAudioOutputPannedBlocking(int channel, int leftvol, int rightvol, void* buf) {
    (void)channel; (void)leftvol; (void)rightvol; (void)buf; return 0;
}
static inline int sceAudioSetChannelDataLen(int channel, int samplecount) {
    (void)channel; (void)samplecount; return 0;
}

#ifdef __cplusplus
}
#endif

#endif
