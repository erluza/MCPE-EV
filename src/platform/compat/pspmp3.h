#ifndef COMPAT_PSPMP3_H
#define COMPAT_PSPMP3_H

#include <stdint.h>
#include "pspkernel.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    unsigned int mp3StreamStart;
    unsigned int mp3StreamEnd;
    void* mp3Buf;
    int mp3BufSize;
    void* pcmBuf;
    int pcmBufSize;
} SceMp3InitArg;

static inline int sceMp3InitResource(void) { return 0; }
static inline int sceMp3TermResource(void) { return 0; }
static inline int sceMp3ReserveMp3Handle(SceMp3InitArg* args) { (void)args; return 1; }
static inline int sceMp3ReleaseMp3Handle(int handle) { (void)handle; return 0; }
static inline int sceMp3Init(int handle) { (void)handle; return 0; }
static inline int sceMp3CheckStreamDataNeeded(int handle) { (void)handle; return 0; }
static inline int sceMp3GetInfoToAddStreamData(int handle, unsigned char** dst, SceInt32* towrite, SceInt32* srcpos) {
    (void)handle; (void)dst; (void)towrite; (void)srcpos; return -1;
}
static inline int sceMp3NotifyAddStreamData(int handle, int got) { (void)handle; (void)got; return 0; }
static inline int sceMp3Decode(int handle, SceShort16** pcm) { (void)handle; (void)pcm; return 0; }

#ifdef __cplusplus
}
#endif

#endif
