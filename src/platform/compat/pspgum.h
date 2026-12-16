#ifndef COMPAT_PSPGUM_H
#define COMPAT_PSPGUM_H

#include "pspgu.h"

#ifdef __cplusplus
extern "C" {
#endif

void sceGumMatrixMode(int mode);
void sceGumPushMatrix(void);
void sceGumPopMatrix(void);
void sceGumLoadIdentity(void);
void sceGumLoadMatrix(const ScePspFMatrix4* m);
void sceGumStoreMatrix(ScePspFMatrix4* m);
void sceGumMultMatrix(const ScePspFMatrix4* m);
void sceGumPerspective(float fovy, float aspect, float nearVal, float farVal);
void sceGumOrtho(float left, float right, float bottom, float top, float nearVal, float farVal);
void sceGumLookAt(ScePspFVector3* eye, ScePspFVector3* center, ScePspFVector3* up);
void sceGumRotateX(float angle);
void sceGumRotateY(float angle);
void sceGumRotateZ(float angle);
void sceGumTranslate(const ScePspFVector3* v);
void sceGumScale(const ScePspFVector3* v);
void sceGumDrawArray(int prim, int vtype, int count, const void* indices, const void* vertices);
void gumMultMatrix(ScePspFMatrix4* result, const ScePspFMatrix4* a, const ScePspFMatrix4* b);

#ifdef __cplusplus
}
#endif

#endif
