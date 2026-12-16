#ifndef COMPAT_PSPGE_H
#define COMPAT_PSPGE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    unsigned int context[512];
} PspGeContext;

static inline void* sceGeEdramGetAddr(void) { return (void*)0; }
static inline unsigned int sceGeEdramGetSize(void) { return 4 * 1024 * 1024; }

#ifdef __cplusplus
}
#endif

#endif
