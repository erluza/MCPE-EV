#ifndef COMPAT_PSPTHREADMAN_H
#define COMPAT_PSPTHREADMAN_H

#include "pspkernel.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PSP_THREAD_ATTR_USER 0
#define PSP_THREAD_ATTR_VFPU 0

SceUID sceKernelCreateSema(const char* name, unsigned int attr, int initVal, int maxVal, void* opt);
int sceKernelDeleteSema(SceUID sema);
int sceKernelSignalSema(SceUID sema, int signal);
int sceKernelWaitSema(SceUID sema, int signal, void* timeout);
int sceKernelWaitSemaCB(SceUID sema, int signal, void* timeout);
int sceKernelPollSema(SceUID sema, int signal);

SceUID sceKernelGetThreadId(void);

typedef int (*SceKernelThreadEntry)(SceSize args, void* argp);
SceUID sceKernelCreateThread(const char* name, SceKernelThreadEntry entry, int initPriority, int stackSize, unsigned int attr, void* option);
int    sceKernelStartThread(SceUID thid, SceSize arglen, void* argp);
int    sceKernelExitDeleteThread(int status);
int sceKernelGetThreadCurrentPriority(void);
int sceKernelChangeThreadPriority(SceUID thid, int priority);
static inline int sceKernelWaitThreadEnd(SceUID thid, SceUInt* timeout) { (void)thid; (void)timeout; return 0; }
static inline int sceKernelDeleteThread(SceUID thid) { (void)thid; return 0; }

#ifdef __cplusplus
}
#endif

#endif
