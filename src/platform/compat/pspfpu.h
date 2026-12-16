#ifndef COMPAT_PSPFPU_H
#define COMPAT_PSPFPU_H

#define PSP_FPU_RM_NEAREST 0
#define PSP_FPU_RM_UP      1
#define PSP_FPU_RM_DOWN    2
#define PSP_FPU_RM_ZERO    3

static inline void pspFpuSetRoundMode(int m) { (void)m; }
static inline void pspFpuSetEnable(int e) { (void)e; }

#endif
