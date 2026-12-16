#pragma once

#include <stdint.h>

#if defined(PLATFORM_PS2) || defined(__PS2__)
#include <gsKit.h>
#endif

struct DrawVertex;

void ps2Vu1TerrainInit(void);
void ps2Vu1TerrainShutdown(void);
void ps2Vu1TerrainInvalidate(const void* vertices);

#if defined(PLATFORM_PS2) || defined(__PS2__)
bool ps2Vu1TerrainDraw(GSGLOBAL* gsGlobal,
                       GSTEXTURE* gsTex,
                       const uint32_t* mipVram,
                       int mipCount,
                       const float* mvp16,
                       bool alphaTest,
                       bool alphaBlend,
                       float fogNear,
                       float fogFar,
                       uint32_t fogColor,
                       int count,
                       const DrawVertex* vertices);
void ps2Vu1TerrainFlush(void);
#endif
