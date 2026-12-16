#ifndef COMPAT_PSPDISPLAY_H
#define COMPAT_PSPDISPLAY_H

#ifdef __cplusplus
extern "C" {
#endif

static inline int sceDisplayWaitVblankStart(void) { return 0; }
static inline int sceDisplayWaitVblankStartCB(void) { return 0; }

#define PSP_DISPLAY_SETBUF_IMMEDIATE 0
#define PSP_DISPLAY_SETBUF_NEXTFRAME 1

#define PSP_DISPLAY_PIXEL_FORMAT_565 0
#define PSP_DISPLAY_PIXEL_FORMAT_5551 1
#define PSP_DISPLAY_PIXEL_FORMAT_4444 2
#define PSP_DISPLAY_PIXEL_FORMAT_8888 3

static inline int sceDisplaySetMode(int mode, int width, int height) { (void)mode; (void)width; (void)height; return 0; }
static inline int sceDisplaySetFrameBuf(void* topaddr, int bufferwidth, int pixelformat, int sync) {
    (void)topaddr; (void)bufferwidth; (void)pixelformat; (void)sync; return 0;
}
static inline int sceDisplayGetFrameBuf(void** topaddr, int* bufferwidth, int* pixelformat, int sync) {
    (void)topaddr; (void)bufferwidth; (void)pixelformat; (void)sync; return 0;
}
uint64_t sceKernelGetSystemTimeWide(void);
static inline unsigned int sceDisplayGetVcount(void) {
    return (unsigned int)(sceKernelGetSystemTimeWide() / 16666ULL);
}
static inline int sceDisplayIsVblank(void) { return 1; }

#ifdef __cplusplus
}
#endif

#endif
