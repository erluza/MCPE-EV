#ifndef COMPAT_PSPSYSMEM_H
#define COMPAT_PSPSYSMEM_H

#define PSP_HEAP_SIZE_KB(n)
#define PSP_HEAP_SIZE_MAX()
static inline unsigned int sceKernelTotalFreeMemSize(void) { return 30 * 1024 * 1024; }
static inline unsigned int sceKernelMaxFreeMemSize(void)   { return 28 * 1024 * 1024; }

#endif
