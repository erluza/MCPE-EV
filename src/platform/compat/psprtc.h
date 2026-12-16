#ifndef COMPAT_PSPRTC_H
#define COMPAT_PSPRTC_H

#include "pspkernel.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    unsigned short year;
    unsigned short month;
    unsigned short day;
    unsigned short hour;
    unsigned short minute;
    unsigned short second;
    unsigned int microsecond;
} pspTime;

static inline int sceRtcGetCurrentClockLocalTime(pspTime* time) {
    (void)time;
    return 0;
}

#ifdef __cplusplus
}
#endif

#endif
