#ifndef COMPAT_PSPGU_H
#define COMPAT_PSPGU_H

#include <stdint.h>
#include <stddef.h>
#include "pspge.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float x, y, z, w;
} ScePspFVector4;

typedef struct {
    float x, y, z;
} ScePspFVector3;

typedef struct {
    ScePspFVector4 x;
    ScePspFVector4 y;
    ScePspFVector4 z;
    ScePspFVector4 w;
} ScePspFMatrix4;

typedef struct {
    int x[4];
    int y[4];
    int z[4];
    int w[4];
} ScePspIMatrix4;

#define GU_POINTS         0
#define GU_LINES          1
#define GU_LINE_STRIP     2
#define GU_TRIANGLES      3
#define GU_TRIANGLE_STRIP 4
#define GU_TRIANGLE_FAN   5
#define GU_SPRITES        6

#define GU_TEXTURE_SHIFT(n)   ((n)<<0)
#define GU_TEXTURE_8BIT       GU_TEXTURE_SHIFT(1)
#define GU_TEXTURE_16BIT      GU_TEXTURE_SHIFT(2)
#define GU_TEXTURE_32BITF     GU_TEXTURE_SHIFT(3)

#define GU_COLOR_SHIFT(n)     ((n)<<2)
#define GU_COLOR_5650         GU_COLOR_SHIFT(4)
#define GU_COLOR_5551         GU_COLOR_SHIFT(5)
#define GU_COLOR_4444         GU_COLOR_SHIFT(6)
#define GU_COLOR_8888         GU_COLOR_SHIFT(7)

#define GU_NORMAL_SHIFT(n)    ((n)<<5)
#define GU_NORMAL_8BIT        GU_NORMAL_SHIFT(1)
#define GU_NORMAL_16BIT       GU_NORMAL_SHIFT(2)
#define GU_NORMAL_32BITF      GU_NORMAL_SHIFT(3)

#define GU_VERTEX_SHIFT(n)    ((n)<<7)
#define GU_VERTEX_8BIT        GU_VERTEX_SHIFT(1)
#define GU_VERTEX_16BIT       GU_VERTEX_SHIFT(2)
#define GU_VERTEX_32BITF      GU_VERTEX_SHIFT(3)

#define GU_TRANSFORM_3D       (0<<23)
#define GU_TRANSFORM_2D       (1<<23)

#define GU_ALPHA_TEST         0
#define GU_DEPTH_TEST         1
#define GU_SCISSOR_TEST       2
#define GU_STENCIL_TEST       3
#define GU_BLEND              4
#define GU_CULL_FACE          5
#define GU_DITHER             6
#define GU_FOG                7
#define GU_CLIP_PLANES        8
#define GU_TEXTURE_2D         9
#define GU_LIGHTING           10

#define GU_NEVER              0
#define GU_ALWAYS             1
#define GU_EQUAL              2
#define GU_NOTEQUAL           3
#define GU_LESS               4
#define GU_LEQUAL             5
#define GU_GREATER            6
#define GU_GEQUAL             7

#define GU_ADD                0
#define GU_SUBTRACT           1
#define GU_REVERSE_SUBTRACT   2
#define GU_MIN                3
#define GU_MAX                4
#define GU_ABS                5

#define GU_SRC_ALPHA          0
#define GU_ONE_MINUS_SRC_ALPHA 1
#define GU_SRC_COLOR          2
#define GU_ONE_MINUS_SRC_COLOR 3
#define GU_DST_ALPHA          4
#define GU_ONE_MINUS_DST_ALPHA 5
#define GU_OTHER_COLOR        6
#define GU_ONE_MINUS_OTHER_COLOR 7
#define GU_DST_COLOR          8
#define GU_ONE_MINUS_DST_COLOR 9
#define GU_FIX                10

#define GU_NEAREST            0
#define GU_LINEAR             1
#define GU_NEAREST_MIPMAP_NEAREST 2
#define GU_LINEAR_MIPMAP_NEAREST  3
#define GU_NEAREST_MIPMAP_LINEAR  4
#define GU_LINEAR_MIPMAP_LINEAR   5

#define GU_TEXTURE_CONST      0
#define GU_TEXTURE_SLOPE      1

#define GU_REPEAT             0
#define GU_CLAMP              1

#define GU_CW                 0
#define GU_CCW                1

#define GU_PROJECTION         0
#define GU_VIEW               1
#define GU_MODEL              2
#define GU_TEXTURE            3

#define GU_COLOR_BUFFER_BIT   1
#define GU_DEPTH_BUFFER_BIT   2
#define GU_FAST               0
#define GU_DIRECT             0
#define GU_CALL               1
#define GU_TAIL               2

#define GU_PSM_5650           0
#define GU_PSM_5551           1
#define GU_PSM_4444           2
#define GU_PSM_8888           3
#define GU_PSM_T4             4
#define GU_PSM_T8             5
#define GU_PSM_T16            6
#define GU_PSM_T32            7

#define GU_SMOOTH             0
#define GU_FLAT               1
#define GU_TEXTURE_AUTO       2

#define GU_FALSE              0
#define GU_TRUE               1

#define GU_TFX_MODULATE       0
#define GU_TFX_DECAL          1
#define GU_TFX_BLEND          2
#define GU_TFX_REPLACE        3
#define GU_TFX_ADD            4

#define GU_TCC_RGB            0
#define GU_TCC_RGBA           1

void sceGuEnable(int state);
void sceGuDisable(int state);
void sceGuBlendFunc(int op, int src, int dst, unsigned int srcfix, unsigned int dstfix);
void sceGuDepthFunc(int func);
void sceGuDepthMask(int mask);
void sceGuDepthRange(int nearVal, int farVal);
void sceGuDepthOffset(unsigned int offset);
void sceGuAlphaFunc(int func, int value, int mask);
void sceGuTexMode(int tpsm, int maxmips, int a2, int swizzle);
void sceGuTexImage(int mipmap, int width, int height, int tbw, const void* tbp);
void sceGuTexFunc(int tfx, int tcc);
void sceGuTexScale(float u, float v);
void sceGuTexOffset(float u, float v);
void sceGuTexFilter(int min, int mag);
void sceGuTexLevelMode(int mode, float bias);
void sceGuTexWrap(int u, int v);
void sceGuFog(float nearVal, float farVal, unsigned int color);
void sceGuFrontFace(int order);
void sceGuClear(int flags);
void sceGuClearColor(unsigned int color);
void sceGuClearDepth(unsigned int depth);
void sceGuColor(unsigned int color);
void sceGuScissor(int x, int y, int w, int h);
void sceGuDrawArray(int prim, int vtype, int count, const void* indices, const void* vertices);
void* sceGuGetMemory(int size);
int  sceGuFinish(void);
void sceGuSync(int mode, int what);
void sceGuStart(int cid, void* list);
void sceGuSendList(int mode, const void* list, void* context);
void sceGuCallList(const void* list);
void sceGuClutMode(unsigned int cpsm, unsigned int shift, unsigned int mask, unsigned int a3);
void sceGuClutLoad(int num_blocks, const void* cbp);
void sceGuDrawBufferList(int psm, void* fbp, int tbw);
void sceGuCopyImage(int psm, int sx, int sy, int width, int height, int srcw, const void* src, int dx, int dy, int destw, void* dest);
void sceGuSetDither(const ScePspIMatrix4* dither);
void sceGuSetAllStatus(int status);
int  sceGuGetAllStatus(void);
void sceGuDepthBuffer(void* zbp, int tbw);
void sceGuOffset(unsigned int x, unsigned int y);
void sceGuViewport(int cx, int cy, int width, int height);
void sceGuShadeModel(int model);
void* sceGuInit(void);
void sceGuTerm(void);
void sceGuDrawBuffer(int psm, void* fbp, int tbw);
void sceGuDispBuffer(int width, int height, void* dispbp, int tbw);
void sceGuDisplay(int state);
void* sceGuSwapBuffers(void);
void sceGuTexFlush(void);

extern unsigned int gu_list;
extern unsigned int gu_curr_context;
extern unsigned int ge_edram_address;

#ifdef __cplusplus
}
#endif

#endif
