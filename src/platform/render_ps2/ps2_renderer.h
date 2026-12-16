#ifndef PS2_RENDERER_H
#define PS2_RENDERER_H

#include <stdint.h>
#include <stdbool.h>
#include "pspgu.h"
#include "pspgum.h"

#ifdef __cplusplus
extern "C" {
#endif

// --- Ciclo de vida y gestion de pantalla GS ---
void ps2RenderInit(void);
void ps2RenderTerm(void);
void ps2RenderBeginFrame(unsigned int clearColor);
void ps2RenderEndFrame(void);
void ps2RenderWaitVsync(void);
unsigned int ps2RenderVsyncPeriodUs(void);

int ps2RenderWidth(void);
int ps2RenderHeight(void);

// Captura el framebuffer GS actual y lo reescala a un buffer RGB888.
bool ps2RenderReadFramebufferRgb(unsigned char* rgb, int outW, int outH);

// --- Pila Matricial PS2 ---
void ps2MatrixMode(int mode);
void ps2PushMatrix(void);
void ps2PopMatrix(void);
void ps2LoadIdentity(void);
void ps2LoadMatrix(const ScePspFMatrix4* m);
void ps2StoreMatrix(ScePspFMatrix4* m);
void ps2MultMatrix(const ScePspFMatrix4* m);
void ps2Translate(float x, float y, float z);
void ps2RotateX(float angleRad);
void ps2RotateY(float angleRad);
void ps2RotateZ(float angleRad);
void ps2Scale(float x, float y, float z);
void ps2Perspective(float fovyDeg, float aspect, float nearVal, float farVal);
void ps2Ortho(float left, float right, float bottom, float top, float nearVal, float farVal);
void ps2LookAt(const ScePspFVector3* eye, const ScePspFVector3* center, const ScePspFVector3* up);

struct Texture;
void ps2BindTexture(const struct Texture* tex);
void ps2UnbindTexture(void);
void ps2ReleaseTexture(const struct Texture* tex);
void ps2SetTexture2D(bool enable);
void ps2SetColor(unsigned int color);
void ps2SetTextureWrap(bool repeat);
void ps2SetTexScale(float u, float v);
void ps2SetTexOffset(float u, float v);
void ps2SetTextureFilter(int minFilter, int magFilter);
void ps2SetAlphaBlend(bool enable);
void ps2SetBlendFunc(int op, int src, int dst, unsigned int srcfix, unsigned int dstfix);
void ps2SetAlphaTest(bool enable);
void ps2SetDither(bool enable);
void ps2SetDepthTest(bool enable);
void ps2SetDepthMask(bool mask);
void ps2SetClearDepth(unsigned int depth);
void ps2Clear(int flags);
void ps2SetCullFace(bool enable);
void ps2SetFrontFace(bool cw);
void ps2SetFog(float nearVal, float farVal, unsigned int color);
void ps2SetScissor(int x, int y, int w, int h);

// --- Rasterizado de Primitivas ---
void ps2DrawArray(int prim, int vtype, int count, const void* indices, const void* vertices);
void ps2GumDrawArray(int prim, int vtype, int count, const void* indices, const void* vertices);

#ifdef __cplusplus
}
#endif

#endif // PS2_RENDERER_H
