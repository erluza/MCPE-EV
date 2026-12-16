#ifndef COMPAT_PSPKERNEL_H
#define COMPAT_PSPKERNEL_H

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int SceUID;
typedef int64_t SceInt64;
typedef uint64_t SceUInt64;
typedef int32_t SceInt32;
typedef uint32_t SceUInt32;
typedef unsigned int SceUInt;
typedef short SceShort16;
typedef int64_t SceOff;
typedef int64_t SceIores;
typedef unsigned int SceSize;

#include "pspiofilemgr.h"
#include "pspthreadman.h"

uint64_t sceKernelGetSystemTimeWide(void);
unsigned int sceKernelGetSystemTimeLow(void);
int sceKernelDelayThread(unsigned int microseconds);

void sceKernelDcacheWritebackRange(const void* p, unsigned int size);
void sceKernelDcacheWritebackInvalidateRange(const void* p, unsigned int size);

static inline int sceKernelCreateCallback(const char* name, int (*func)(int, int, void*), void* arg) {
    (void)name; (void)func; (void)arg; return 1;
}
static inline int sceKernelRegisterExitCallback(int cbid) { (void)cbid; return 0; }
static inline int sceKernelSleepThreadCB(void) { return 0; }
static inline void sceKernelExitGame(void) { exit(0); }

#define PSP_MODULE_INFO(name, attr, major, minor)
#define PSP_MAIN_THREAD_ATTR(attr)
#define THREAD_ATTR_USER 0
#define THREAD_ATTR_VFPU 0

#ifdef __cplusplus
}
#endif

#endif
