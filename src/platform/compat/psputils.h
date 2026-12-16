#ifndef COMPAT_PSPUTILS_H
#define COMPAT_PSPUTILS_H

#ifdef __cplusplus
extern "C" {
#endif

// Utility functions
static inline void sceKernelDcacheWritebackAll(void) {}
static inline void sceKernelDcacheWritebackInvalidateAll(void) {}

#ifdef __cplusplus
}
#endif

#endif
