
#ifndef MCPSP_PLATFORM_DCACHE_H
#define MCPSP_PLATFORM_DCACHE_H

#if defined(PLATFORM_PS2) || defined(__PS2__)
#include <kernel.h>
#include <stddef.h>
#include <stdint.h>

static inline void dcacheFlush(const void* p, size_t bytes) {
    SyncDCache((void*)p, (void*)((uintptr_t)p + bytes));
}
#else
#include <pspkernel.h>
#include <stddef.h>

static inline void dcacheFlush(const void* p, size_t bytes) {
    unsigned int a = (unsigned int)p & ~63u;
    unsigned int e = ((unsigned int)p + (unsigned int)bytes + 63u) & ~63u;
    sceKernelDcacheWritebackRange((void*)a, e - a);
}
#endif

#endif
