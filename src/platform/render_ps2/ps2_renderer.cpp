#include "ps2_renderer.h"
#include "gpu/texture.h"

#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>

#if defined(PLATFORM_PS2) || defined(__PS2__)
#include <kernel.h>
#include <dmaKit.h>
#include <gsKit.h>
#include <gsTexture.h>
#include <gsPrimitive.h>
#include <gsInline.h>
#include <graph.h>
#include <libvux.h>
#include "Ps2ClipGuard.h"
#include "ps2_vu1_terrain.h"
#endif

namespace {

#if defined(PLATFORM_PS2) || defined(__PS2__)
static GSGLOBAL* s_gsGlobal = NULL;
static GSTEXTURE* s_boundGsTex = NULL;
struct TextureCacheEntry;
static TextureCacheEntry* s_boundEntry = NULL;
#endif

static bool s_rendererInitialized = false;
static uint32_t s_clearColor = 0xFFFFD8A8u;

// --- Matrices del Pipeline ---
static ScePspFMatrix4 s_projStack[4];
static int            s_projStackTop = 0;
static ScePspFMatrix4 s_viewStack[4];
static int            s_viewStackTop = 0;
static ScePspFMatrix4 s_modelStack[16];
static int            s_modelStackTop = 0;
static int            s_activeMatrixMode = GU_MODEL;

static ScePspFMatrix4 s_mvpMatrix;
static bool           s_mvpDirty = true;

static void identityMatrix(ScePspFMatrix4* m) {
    float* f = (float*)m;
    for (int i = 0; i < 16; i++) f[i] = (i % 5 == 0) ? 1.0f : 0.0f;
}

static void multiplyMatrix(ScePspFMatrix4* result, const ScePspFMatrix4* a, const ScePspFMatrix4* b) {
    ScePspFMatrix4 temp;
    const float* ma = (const float*)a;
    const float* mb = (const float*)b;
    float* mr = (float*)&temp;
    for (int col = 0; col < 4; col++) {
        for (int row = 0; row < 4; row++) {
            float sum = 0.0f;
            for (int k = 0; k < 4; k++) {
                sum += ma[k * 4 + row] * mb[col * 4 + k];
            }
            mr[col * 4 + row] = sum;
        }
    }
    memcpy(result, &temp, sizeof(ScePspFMatrix4));
}

static void ensureMvp(void) {
    if (!s_mvpDirty) return;
    ScePspFMatrix4 vp;
    multiplyMatrix(&vp, &s_projStack[s_projStackTop], &s_viewStack[s_viewStackTop]);
    multiplyMatrix(&s_mvpMatrix, &vp, &s_modelStack[s_modelStackTop]);
    s_mvpDirty = false;
}

static ScePspFMatrix4* getActiveMatrix(void) {
    switch (s_activeMatrixMode) {
        case GU_PROJECTION: return &s_projStack[s_projStackTop];
        case GU_VIEW:       return &s_viewStack[s_viewStackTop];
        case GU_MODEL:
        default:            return &s_modelStack[s_modelStackTop];
    }
}

// --- Texturas en GS VRAM ---
struct TextureCacheEntry {
    const Texture* orig;
#if defined(PLATFORM_PS2) || defined(__PS2__)
    GSTEXTURE gsTex;
    uint32_t  mipVram[2];
    int       mipCount;
#endif
    bool loaded;
};

#define MAX_CACHED_TEXTURES 256
static TextureCacheEntry s_texCache[MAX_CACHED_TEXTURES];
static int s_texCacheCount = 0;

static bool s_tex2dEnabled = true;
static float s_texScaleU = 1.0f;
static float s_texScaleV = 1.0f;
static float s_texOffsetU = 0.0f;
static float s_texOffsetV = 0.0f;
static bool  s_frontFaceCw = false;
static float s_fogNear = 20.0f;
static float s_fogFar  = 40.0f;
static unsigned int s_fogColor = 0xFFFFD8C0u;
static bool s_cullFaceEnabled = false;
static bool s_depthTestEnabled = true;
static bool s_depthMaskEnabled = false;
static bool s_alphaTestEnabled = true;
static bool s_alphaBlendEnabled = false;
#if defined(PLATFORM_PS2) || defined(__PS2__)
static u64  s_blendAlphaReg = GS_SETREG_ALPHA(0, 1, 0, 1, 0);
#endif
static uint32_t s_clearDepth = 0;

#if defined(PLATFORM_PS2) || defined(__PS2__)
// Piso del pool Os_Queue (3MB). La ruta mas gorda (lista texturizada STQ) usa
// ~96 bytes por vertice (RGBAQ+ST+XYZ2 como pares A+D) mas un bloque fijo de
// registros; 128 bytes/vertice + 8KB es un margen seguro. Antes se pasaba
// count*2 vertices al guard (256B/vert reales), lo que forzaba vaciados de la
// cola en mitad del frame constantemente: ahora la estimacion es justa.
static void ps2_gs_queue_guard(int vertexCount) {
    if (!s_gsGlobal) return;
    GSQUEUE* q = s_gsGlobal->Os_Queue;
    if (!q || s_gsGlobal->CurQueue != q) return;
    unsigned int needed = 8192u + (unsigned int)vertexCount * 128u;
    unsigned int remaining = (unsigned int)((uint8_t*)q->pool_max[q->dbuf] - (uint8_t*)q->pool_cur);
    if (remaining <= needed) {
        gsKit_queue_exec(s_gsGlobal);
        gsKit_queue_reset(s_gsGlobal->Os_Queue);
    }
}

static void applyDepthMaskState(void) {
    if (!s_gsGlobal) return;
    ps2_gs_queue_guard(4);
    const uint32_t zbp = s_gsGlobal->ZBuffer >> 13;
    u64* p = (u64*)gsKit_heap_alloc(s_gsGlobal, 1, 16, GIF_AD);
    p[0] = GIF_TAG(1, 1, 0, 0, 0, 1);
    p[1] = GIF_AD;
    p[2] = GS_SETREG_ZBUF(zbp, s_gsGlobal->PSMZ, s_depthMaskEnabled ? 1 : 0);
    p[3] = GS_ZBUF_1;
}
#endif
#define PS2_MAX_VRAM_FREE 128
struct VramBlock { uint32_t vram; uint32_t size; };
static VramBlock s_vramFree[PS2_MAX_VRAM_FREE];
static int       s_vramFreeCount = 0;

static inline uint32_t alignVram256(uint32_t size) {
    return (size + 255u) & ~255u;
}

static uint32_t allocGsVram(uint32_t size) {
    if (!s_gsGlobal || size == 0) return GSKIT_ALLOC_ERROR;
    uint32_t aligned = alignVram256(size);
    int best = -1;
    for (int i = 0; i < s_vramFreeCount; i++) {
        if (s_vramFree[i].size >= aligned &&
            (best < 0 || s_vramFree[i].size < s_vramFree[best].size)) {
            best = i;
        }
    }
    if (best >= 0) {
        uint32_t v = s_vramFree[best].vram;
        if (s_vramFree[best].size > aligned) {
            // Conservar el resto en el mismo slot ordenado
            s_vramFree[best].vram += aligned;
            s_vramFree[best].size -= aligned;
        } else {
            for (int i = best; i < s_vramFreeCount - 1; i++) {
                s_vramFree[i] = s_vramFree[i + 1];
            }
            s_vramFreeCount--;
        }
        return v;
    }
    return gsKit_vram_alloc(s_gsGlobal, aligned, GSKIT_ALLOC_USERBUFFER);
}

static void freeGsVram(uint32_t vram, uint32_t size) {
    if (!s_gsGlobal || vram == GSKIT_ALLOC_ERROR || size == 0) return;
    uint32_t aligned = alignVram256(size);

    // Mantener lista ordenada ascendente y coalescer bloques contiguos
    int pos = 0;
    while (pos < s_vramFreeCount && s_vramFree[pos].vram < vram) {
        pos++;
    }
    bool mergedLeft = (pos > 0 && s_vramFree[pos - 1].vram + s_vramFree[pos - 1].size == vram);
    bool mergedRight = (pos < s_vramFreeCount && vram + aligned == s_vramFree[pos].vram);

    if (mergedLeft && mergedRight) {
        s_vramFree[pos - 1].size += aligned + s_vramFree[pos].size;
        for (int i = pos; i < s_vramFreeCount - 1; i++) {
            s_vramFree[i] = s_vramFree[i + 1];
        }
        s_vramFreeCount--;
    } else if (mergedLeft) {
        s_vramFree[pos - 1].size += aligned;
    } else if (mergedRight) {
        s_vramFree[pos].vram = vram;
        s_vramFree[pos].size += aligned;
    } else if (vram + aligned == s_gsGlobal->CurrentPointer &&
               vram >= s_gsGlobal->TexturePointer) {
        s_gsGlobal->CurrentPointer = vram;
    } else if (s_vramFreeCount < PS2_MAX_VRAM_FREE) {
        for (int i = s_vramFreeCount; i > pos; i--) {
            s_vramFree[i] = s_vramFree[i - 1];
        }
        s_vramFree[pos].vram = vram;
        s_vramFree[pos].size = aligned;
        s_vramFreeCount++;
    }

    // Rebobinar el puntero lineal de gsKit si el bloque libre toca el tope
    while (s_vramFreeCount > 0) {
        VramBlock& top = s_vramFree[s_vramFreeCount - 1];
        if (top.vram + top.size == s_gsGlobal->CurrentPointer &&
            top.vram >= s_gsGlobal->TexturePointer) {
            s_gsGlobal->CurrentPointer = top.vram;
            s_vramFreeCount--;
        } else {
            break;
        }
    }
}

static inline uint16_t rgbaToCt16(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (a < 32) return 0;
    uint16_t r5 = (uint16_t)(r >> 3);
    uint16_t g5 = (uint16_t)(g >> 3);
    uint16_t b5 = (uint16_t)(b >> 3);
    return (uint16_t)(0x8000u | (b5 << 10) | (g5 << 5) | r5);
}

static inline float toTexU(float u) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!s_boundGsTex) return u;
    return (u >= -0.001f && u <= 1.001f) ? (u * (float)s_boundGsTex->Width) : u;
#else
    return u;
#endif
}

static inline float toTexV(float v) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!s_boundGsTex) return v;
    return (v >= -0.001f && v <= 1.001f) ? (v * (float)s_boundGsTex->Height) : v;
#else
    return v;
#endif
}

static inline int csm1Index(int i) {
    return (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1);
}

static void decodeTexelsToRgba(const Texture* tex, uint8_t* rgba) {
    size_t pixelCount = (size_t)tex->texW * tex->texH;
    if (tex->psm == GU_PSM_8888) {
        memcpy(rgba, tex->data, pixelCount * 4);
    } else if (tex->psm == GU_PSM_4444) {
        const uint16_t* src = (const uint16_t*)tex->data;
        for (size_t p = 0; p < pixelCount; p++) {
            uint16_t val = src[p];
            uint8_t a4 = (uint8_t)((val >> 12) & 0x0F);
            uint8_t r4 = (uint8_t)(val & 0x0F);
            uint8_t g4 = (uint8_t)((val >> 4) & 0x0F);
            uint8_t b4 = (uint8_t)((val >> 8) & 0x0F);
            rgba[p * 4 + 0] = (uint8_t)(r4 * 17);
            rgba[p * 4 + 1] = (uint8_t)(g4 * 17);
            rgba[p * 4 + 2] = (uint8_t)(b4 * 17);
            rgba[p * 4 + 3] = (uint8_t)(a4 * 17);
        }
    } else if (tex->psm == GU_PSM_5551) {
        const uint16_t* src = (const uint16_t*)tex->data;
        for (size_t p = 0; p < pixelCount; p++) {
            uint16_t val = src[p];
            rgba[p * 4 + 0] = (uint8_t)(((val & 0x1F) * 255) / 31);
            rgba[p * 4 + 1] = (uint8_t)((((val >> 5) & 0x1F) * 255) / 31);
            rgba[p * 4 + 2] = (uint8_t)((((val >> 10) & 0x1F) * 255) / 31);
            rgba[p * 4 + 3] = (val & 0x8000u) ? 255 : 0;
        }
    } else if (tex->psm == GU_PSM_5650) {
        const uint16_t* src = (const uint16_t*)tex->data;
        for (size_t p = 0; p < pixelCount; p++) {
            uint16_t val = src[p];
            rgba[p * 4 + 0] = (uint8_t)(((val & 0x1F) * 255) / 31);
            rgba[p * 4 + 1] = (uint8_t)((((val >> 5) & 0x3F) * 255) / 63);
            rgba[p * 4 + 2] = (uint8_t)((((val >> 11) & 0x1F) * 255) / 31);
            rgba[p * 4 + 3] = 255;
        }
    } else {
        memset(rgba, 0, pixelCount * 4);
    }
}

static void quantizeRgbaToT8(const uint8_t* rgba, size_t pixelCount, uint8_t* outIdx, uint32_t* outLinearClut, int* outPalCount) {
    static int16_t s_lut[32768];
    memset(s_lut, -1, sizeof(s_lut));
    memset(outLinearClut, 0, 256 * sizeof(uint32_t));
    int palCount = 1; /* index 0 reserved for transparent */

    for (size_t p = 0; p < pixelCount; p++) {
        uint8_t r = rgba[p * 4 + 0];
        uint8_t g = rgba[p * 4 + 1];
        uint8_t b = rgba[p * 4 + 2];
        uint8_t a = rgba[p * 4 + 3];
        if (a < 32) {
            outIdx[p] = 0;
            continue;
        }
        int key = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
        int16_t cached = s_lut[key];
        if (cached >= 0) {
            outIdx[p] = (uint8_t)cached;
            continue;
        }
        if (palCount < 256) {
            outLinearClut[palCount] = (0x80u << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
            s_lut[key] = (int16_t)palCount;
            outIdx[p] = (uint8_t)palCount;
            palCount++;
        } else {
            int bestIdx = 1;
            int bestDist = 0x7FFFFFFF;
            for (int c = 1; c < 256; c++) {
                uint32_t cv = outLinearClut[c];
                int dr = (int)r - (int)(cv & 0xFFu);
                int dg = (int)g - (int)((cv >> 8) & 0xFFu);
                int db = (int)b - (int)((cv >> 16) & 0xFFu);
                int d = dr * dr + dg * dg + db * db;
                if (d < bestDist) {
                    bestDist = d;
                    bestIdx = c;
                    if (d == 0) break;
                }
            }
            s_lut[key] = (int16_t)bestIdx;
            outIdx[p] = (uint8_t)bestIdx;
        }
    }
    *outPalCount = palCount;
}

static void mapRgbaWithPalette(const uint8_t* rgba, size_t pixelCount, const uint32_t* linearClut, int palCount, uint8_t* outIdx) {
    static int16_t s_lut[32768];
    memset(s_lut, -1, sizeof(s_lut));
    for (size_t p = 0; p < pixelCount; p++) {
        uint8_t r = rgba[p * 4 + 0];
        uint8_t g = rgba[p * 4 + 1];
        uint8_t b = rgba[p * 4 + 2];
        uint8_t a = rgba[p * 4 + 3];
        if (a < 32) {
            outIdx[p] = 0;
            continue;
        }
        int key = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
        int16_t cached = s_lut[key];
        if (cached >= 0) {
            outIdx[p] = (uint8_t)cached;
            continue;
        }
        int bestIdx = 1;
        int bestDist = 0x7FFFFFFF;
        for (int c = 1; c < palCount; c++) {
            uint32_t cv = linearClut[c];
            int dr = (int)r - (int)(cv & 0xFFu);
            int dg = (int)g - (int)((cv >> 8) & 0xFFu);
            int db = (int)b - (int)((cv >> 16) & 0xFFu);
            int d = dr * dr + dg * dg + db * db;
            if (d < bestDist) {
                bestDist = d;
                bestIdx = c;
                if (d == 0) break;
            }
        }
        s_lut[key] = (int16_t)bestIdx;
        outIdx[p] = (uint8_t)bestIdx;
    }
}

static TextureCacheEntry* getOrCreateGsTexture(const Texture* tex) {
    if (!tex || !tex->data || tex->texW <= 0 || tex->texH <= 0) return NULL;

    for (int i = 0; i < s_texCacheCount; i++) {
        if (s_texCache[i].orig == tex) return &s_texCache[i];
    }

    if (s_texCacheCount >= MAX_CACHED_TEXTURES) return NULL;

    TextureCacheEntry* entry = &s_texCache[s_texCacheCount];
    entry->orig = tex;
    entry->loaded = false;
    entry->mipVram[0] = 0;
    entry->mipVram[1] = 0;
    entry->mipCount   = 0;

    if (tex->texW >= 512 || tex->texH >= 512) {
        size_t pixelCount = (size_t)tex->texW * tex->texH;
        uint8_t* rgbaBuf = (uint8_t*)memalign(16, pixelCount * 4);
        uint8_t* idxBuf  = (uint8_t*)memalign(64, pixelCount);
        uint32_t* linearClut = (uint32_t*)memalign(16, 256 * sizeof(uint32_t));
        uint32_t* csm1Clut   = (uint32_t*)memalign(64, 256 * sizeof(uint32_t));
        if (!rgbaBuf || !idxBuf || !linearClut || !csm1Clut) {
            free(rgbaBuf); free(idxBuf); free(linearClut); free(csm1Clut);
            return NULL;
        }
        decodeTexelsToRgba(tex, rgbaBuf);
        int palCount = 1;
        quantizeRgbaToT8(rgbaBuf, pixelCount, idxBuf, linearClut, &palCount);
        free(rgbaBuf);
        for (int i = 0; i < 256; i++) csm1Clut[csm1Index(i)] = linearClut[i];
        free(linearClut);

        memset(&entry->gsTex, 0, sizeof(GSTEXTURE));
        entry->gsTex.Width           = tex->texW;
        entry->gsTex.Height          = tex->texH;
        entry->gsTex.PSM             = GS_PSM_T8;
        entry->gsTex.ClutPSM         = GS_PSM_CT32;
        entry->gsTex.ClutStorageMode = GS_CLUT_TEXTURE;
        entry->gsTex.Filter          = GS_FILTER_NEAREST;
        gsKit_setup_tbw(&entry->gsTex);

        uint32_t texSize  = gsKit_texture_size(tex->texW, tex->texH, GS_PSM_T8);
        uint32_t clutSize = gsKit_texture_size(16, 16, GS_PSM_CT32);
        entry->gsTex.Vram     = allocGsVram(texSize);
        entry->gsTex.VramClut = allocGsVram(clutSize);
        if (entry->gsTex.Vram == GSKIT_ALLOC_ERROR || entry->gsTex.VramClut == GSKIT_ALLOC_ERROR) {
            if (entry->gsTex.Vram != GSKIT_ALLOC_ERROR) freeGsVram(entry->gsTex.Vram, texSize);
            if (entry->gsTex.VramClut != GSKIT_ALLOC_ERROR) freeGsVram(entry->gsTex.VramClut, clutSize);
            free(idxBuf); free(csm1Clut);
            return NULL;
        }
        if (s_gsGlobal->CurQueue == s_gsGlobal->Os_Queue &&
            s_gsGlobal->Os_Queue->pool_cur > s_gsGlobal->Os_Queue->pool[s_gsGlobal->Os_Queue->dbuf]) {
            gsKit_queue_exec(s_gsGlobal);
            gsKit_queue_reset(s_gsGlobal->Os_Queue);
        }
        SyncDCache(idxBuf, idxBuf + pixelCount);
        SyncDCache(csm1Clut, csm1Clut + 256);
        entry->gsTex.Mem  = (u32*)idxBuf;
        entry->gsTex.Clut = (u32*)csm1Clut;
        gsKit_texture_upload(s_gsGlobal, &entry->gsTex);
        dmaKit_wait(DMA_CHANNEL_GIF, -1);
        entry->gsTex.ClutStorageMode = GS_CLUT_STORAGE_CSM1;
        entry->gsTex.Mem = NULL;
        free(idxBuf);
        entry->loaded = true;
        s_texCacheCount++;
        return entry;
    }

    memset(&entry->gsTex, 0, sizeof(GSTEXTURE));
    entry->gsTex.Width           = tex->texW;
    entry->gsTex.Height          = tex->texH;
    entry->gsTex.PSM             = GS_PSM_CT16;
    entry->gsTex.ClutStorageMode = GS_CLUT_NONE;
    entry->gsTex.Clut            = NULL;
    entry->gsTex.VramClut        = 0;
    entry->gsTex.Filter          = GS_FILTER_NEAREST;

    gsKit_setup_tbw(&entry->gsTex);

    uint32_t texSize = gsKit_texture_size(tex->texW, tex->texH, GS_PSM_CT16);
    entry->gsTex.Vram = allocGsVram(texSize);
    if (entry->gsTex.Vram == GSKIT_ALLOC_ERROR) return NULL;

    size_t pixelCount = (size_t)tex->texW * tex->texH;
    uint16_t* ct16Buf = (uint16_t*)memalign(64, pixelCount * sizeof(uint16_t));
    if (!ct16Buf) {
        freeGsVram(entry->gsTex.Vram, texSize);
        entry->gsTex.Vram = 0;
        return NULL;
    }

    if (tex->psm == GU_PSM_8888) {
        const uint8_t* src = (const uint8_t*)tex->data;
        for (size_t p = 0; p < pixelCount; p++) {
            ct16Buf[p] = rgbaToCt16(src[p * 4 + 0], src[p * 4 + 1], src[p * 4 + 2], src[p * 4 + 3]);
        }
    } else if (tex->psm == GU_PSM_4444) {
        const uint16_t* src = (const uint16_t*)tex->data;
        for (size_t p = 0; p < pixelCount; p++) {
            uint16_t val = src[p];
            uint8_t a4 = (uint8_t)((val >> 12) & 0x0F);
            if (a4 < 2) {
                ct16Buf[p] = 0;
            } else {
                uint8_t r4 = (uint8_t)(val & 0x0F);
                uint8_t g4 = (uint8_t)((val >> 4) & 0x0F);
                uint8_t b4 = (uint8_t)((val >> 8) & 0x0F);
                uint16_t r5 = (uint16_t)((r4 << 1) | (r4 >> 3));
                uint16_t g5 = (uint16_t)((g4 << 1) | (g4 >> 3));
                uint16_t b5 = (uint16_t)((b4 << 1) | (b4 >> 3));
                ct16Buf[p] = (uint16_t)(0x8000u | (b5 << 10) | (g5 << 5) | r5);
            }
        }
    } else if (tex->psm == GU_PSM_5551) {
        const uint16_t* src = (const uint16_t*)tex->data;
        for (size_t p = 0; p < pixelCount; p++) {
            uint16_t val = src[p];
            ct16Buf[p] = (val & 0x8000u) ? val : 0;
        }
    } else if (tex->psm == GU_PSM_5650) {
        const uint16_t* src = (const uint16_t*)tex->data;
        for (size_t p = 0; p < pixelCount; p++) {
            uint16_t val = src[p];
            uint16_t r5 = val & 0x1F;
            uint16_t g6 = (val >> 5) & 0x3F;
            uint16_t b5 = (val >> 11) & 0x1F;
            uint16_t g5 = (uint16_t)(g6 >> 1);
            ct16Buf[p] = (uint16_t)(0x8000u | (b5 << 10) | (g5 << 5) | r5);
        }
    } else {
        memcpy(ct16Buf, tex->data, pixelCount * sizeof(uint16_t));
    }

    if (s_gsGlobal->CurQueue == s_gsGlobal->Os_Queue &&
        s_gsGlobal->Os_Queue->pool_cur > s_gsGlobal->Os_Queue->pool[s_gsGlobal->Os_Queue->dbuf]) {
        gsKit_queue_exec(s_gsGlobal);
        gsKit_queue_reset(s_gsGlobal->Os_Queue);
    }
    SyncDCache(ct16Buf, (uint8_t*)ct16Buf + pixelCount * sizeof(uint16_t));
    entry->gsTex.Mem = (u32*)ct16Buf;
    gsKit_texture_upload(s_gsGlobal, &entry->gsTex);
    dmaKit_wait(DMA_CHANNEL_GIF, -1);
    free(ct16Buf);
    entry->gsTex.Mem = NULL;

    entry->loaded = true;
    s_texCacheCount++;
    return entry;
}

// --- Decodificador de vertices ---
static uint32_t s_activeColor = 0xFFFFFFFFu;

struct Vertex {
    float u, v;
    uint32_t color; // 0xAABBGGRR
    float x, y, z;
};

static void decodeVertex(const uint8_t* p, int vtype, Vertex* out) {
    out->u = 0.0f; out->v = 0.0f;
    out->color = s_activeColor;
    out->x = 0.0f; out->y = 0.0f; out->z = 0.0f;

    const uint8_t* ptr = p;

    // UV. Formato PSP GU: textura ocupa SOLO los bits [1:0]. Usar & 7 aqui
    // contamina texFmt con el bit 2 (bit bajo del campo de color): con
    // GU_COLOR_8888 (7<<2) texFmt pasaba a valer 6/7, los UV nunca se
    // decodificaban (u=v=0) y el puntero no avanzaba -> texto invisible
    // (todos los glifos muestreaban el texel (0,0) transparente de la fuente)
    // y mallas 3D totalmente corruptas.
    int texFmt = (vtype >> 0) & 3;
    if (texFmt == 1) { // 8bit
        out->u = (float)(*ptr++);
        out->v = (float)(*ptr++);
    } else if (texFmt == 2) { // 16bit (usado por mallas de chunks con uvQ)
        int16_t rawU = *(const int16_t*)ptr; ptr += 2;
        int16_t rawV = *(const int16_t*)ptr; ptr += 2;
        out->u = (float)rawU / 32767.0f;
        out->v = (float)rawV / 32767.0f;
    } else if (texFmt == 3) { // 32bit float
        out->u = *(const float*)ptr; ptr += 4;
        out->v = *(const float*)ptr; ptr += 4;
    }

    // Color
    int colFmt = (vtype >> 2) & 7;
    if (colFmt == 7) { // 8888
        out->color = *(const uint32_t*)ptr; ptr += 4;
    } else if (colFmt == 6) { // 4444
        uint16_t c = *(const uint16_t*)ptr; ptr += 2;
        uint32_t r = (c & 0xF) * 17;
        uint32_t g = ((c >> 4) & 0xF) * 17;
        uint32_t b = ((c >> 8) & 0xF) * 17;
        uint32_t a = ((c >> 12) & 0xF) * 17;
        out->color = (a << 24) | (b << 16) | (g << 8) | r;
    } else if (colFmt == 5) { // 5551
        uint16_t c = *(const uint16_t*)ptr; ptr += 2;
        uint32_t r = ((c & 0x1F) * 255) / 31;
        uint32_t g = (((c >> 5) & 0x1F) * 255) / 31;
        uint32_t b = (((c >> 10) & 0x1F) * 255) / 31;
        uint32_t a = (c & 0x8000) ? 255 : 0;
        out->color = (a << 24) | (b << 16) | (g << 8) | r;
    } else if (colFmt == 4) { // 5650
        uint16_t c = *(const uint16_t*)ptr; ptr += 2;
        uint32_t r = ((c & 0x1F) * 255) / 31;
        uint32_t g = (((c >> 5) & 0x3F) * 255) / 63;
        uint32_t b = (((c >> 11) & 0x1F) * 255) / 31;
        out->color = 0xFF000000u | (b << 16) | (g << 8) | r;
    }

    // Normal (campo de 2 bits: [6:5])
    int nrmFmt = (vtype >> 5) & 3;
    if (nrmFmt == 1) ptr += 3;
    else if (nrmFmt == 2) ptr += 6;
    else if (nrmFmt == 3) ptr += 12;

    // Position (campo de 2 bits: [8:7])
    int posFmt = (vtype >> 7) & 3;
    if (posFmt == 1) { // 8bit signed (PSP GU normalized)
        out->x = (float)(*(const int8_t*)ptr++) / 128.0f;
        out->y = (float)(*(const int8_t*)ptr++) / 128.0f;
        out->z = (float)(*(const int8_t*)ptr++) / 128.0f;
    } else if (posFmt == 2) { // 16bit signed (DrawVertex chunk meshes / POS_MODEL_SCALE)
        out->x = (float)(*(const int16_t*)ptr) / 32768.0f; ptr += 2;
        out->y = (float)(*(const int16_t*)ptr) / 32768.0f; ptr += 2;
        out->z = (float)(*(const int16_t*)ptr) / 32768.0f; ptr += 2;
        ptr += 2; // short w / 16-byte alignment padding for DrawVertex
    } else if (posFmt == 3) { // 32bit float
        out->x = *(const float*)ptr; ptr += 4;
        out->y = *(const float*)ptr; ptr += 4;
        out->z = *(const float*)ptr; ptr += 4;
    }
}

static size_t vertexStride(int vtype) {
    size_t sz = 0;
    // Campos de 2 bits segun PSP GU: textura [1:0]. Con & 7 y GU_COLOR_8888
    // el bit 2 se colaba en texFmt y el stride quedaba 8 bytes corto
    // (12 vs 16 para DrawVertex): cada vertice se leia desplazado.
    int texFmt = (vtype >> 0) & 3;
    if (texFmt == 1) sz += 2;
    else if (texFmt == 2) sz += 4;
    else if (texFmt == 3) sz += 8;

    int colFmt = (vtype >> 2) & 7;
    if (colFmt == 7) sz += 4;
    else if (colFmt == 4 || colFmt == 5 || colFmt == 6) sz += 2;

    int nrmFmt = (vtype >> 5) & 3;
    if (nrmFmt == 1) sz += 3;
    else if (nrmFmt == 2) sz += 6;
    else if (nrmFmt == 3) sz += 12;

    int posFmt = (vtype >> 7) & 3;
    if (posFmt == 1) sz += 3;
    else if (posFmt == 2) sz += 8; // short x, y, z, w (16 bytes total with UV+Color)
    else if (posFmt == 3) sz += 12;

    return sz;
}

} // namespace

// --- Interfaz de Renderizado ---

void ps2RenderInit(void) {
    if (s_rendererInitialized) return;

    for (int i = 0; i < 4; i++) identityMatrix(&s_projStack[i]);
    s_projStackTop = 0;
    for (int i = 0; i < 4; i++) identityMatrix(&s_viewStack[i]);
    s_viewStackTop = 0;
    for (int i = 0; i < 16; i++) identityMatrix(&s_modelStack[i]);
    s_modelStackTop = 0;
    s_activeMatrixMode = GU_MODEL;
    s_mvpDirty = true;

#if defined(PLATFORM_PS2) || defined(__PS2__)
    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC,
                D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);

    // Pool Os_Queue de 3MB para prevenir desbordamientos sobre el heap durante generacion/mallas de chunks
    s_gsGlobal = gsKit_init_global_custom(3 * 1024 * 1024, 64 * 1024);

    int region = graph_get_region();
    bool isPal = (region == GRAPH_MODE_PAL);

    s_gsGlobal->Mode = isPal ? GS_MODE_PAL : GS_MODE_NTSC;
    s_gsGlobal->Interlace = GS_INTERLACED;
    s_gsGlobal->Field = GS_FIELD;
    s_gsGlobal->Width = 640;
    s_gsGlobal->Height = isPal ? 512 : 448;
    s_gsGlobal->PSM = GS_PSM_CT16;
    s_gsGlobal->PSMZ = GS_PSMZ_16S;
    s_gsGlobal->DoubleBuffering = GS_SETTING_ON;
    s_gsGlobal->ZBuffering = GS_SETTING_ON;

    gsKit_init_screen(s_gsGlobal);
    gsKit_mode_switch(s_gsGlobal, GS_ONESHOT);

    // Registro TEST: Alpha Test > 0 para descartar texels transparentes (AFAIL = KEEP),
    // y Z Test GEQUAL (Near = 0xFFFF, Far = 0).
    s_gsGlobal->Test->ATE = 1;
    s_gsGlobal->Test->ATST = 6; // GS_ATST_GREATER
    s_gsGlobal->Test->AREF = 0; // Alpha > 0
    s_gsGlobal->Test->AFAIL = 0; // GS_AFAIL_KEEP
    s_gsGlobal->Test->ZTE = 1;
    s_gsGlobal->Test->ZTST = 2; // GS_ZTST_GEQUAL
    gsKit_set_test(s_gsGlobal, GS_ZTEST_ON);
    gsKit_set_test(s_gsGlobal, GS_ATEST_ON);

    s_gsGlobal->PrimAlphaEnable = GS_SETTING_ON;
    s_blendAlphaReg = GS_SETREG_ALPHA(0, 1, 0, 1, 0);
    s_gsGlobal->PrimAlpha = s_blendAlphaReg;
    gsKit_set_primalpha(s_gsGlobal, s_gsGlobal->PrimAlpha, 0);
    gsKit_set_clamp(s_gsGlobal, GS_CMODE_CLAMP);

    // Dithering hardware del GS (registro DTHE + matriz DIMX 4x4).
    // El framebuffer es CT16 (5 bits por canal): sin dithering, los gradientes
    // (cielo, niebla) muestran bandas cuantizadas como una trama estatica.
    // Es el equivalente del GU_DITHER que activaba el port de PSP.
    // Valores como nibbles positivos (valor & 0xF): seguros con o sin
    // enmascaramiento interno de gsKit al empaquetar DIMX.
    memset(s_gsGlobal->DitherMatrix, 0, sizeof(s_gsGlobal->DitherMatrix));
    s_gsGlobal->Dithering = GS_SETTING_OFF;
    gsKit_set_dither(s_gsGlobal);
    s_depthTestEnabled = true;
    s_depthMaskEnabled = false;
    applyDepthMaskState();
    {
        u64* p = (u64*)gsKit_heap_alloc(s_gsGlobal, 5, 80, GIF_AD);
        p[0] = GIF_TAG(5, 1, 0, 0, 0, 1);
        p[1] = GIF_AD;
        p[2] = GS_SETREG_TEXA(0x00, 1, 0x80);
        p[3] = GS_TEXA;
        p[4] = GS_SETREG_TEST(1, 6, 0x00, 0, 0, 0, 1, 2);
        p[5] = GS_TEST_1;
        p[6] = 0;
        p[7] = 0x44; // GS_DIMX = 0
        p[8] = 0;
        p[9] = 0x45; // GS_DTHE = 0
        p[10] = GS_SETREG_COLCLAMP(1);
        p[11] = GS_COLCLAMP;
    }
#endif

    s_rendererInitialized = true;
}

void ps2RenderTerm(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    ps2Vu1TerrainShutdown();
    if (s_gsGlobal) {
        gsKit_vram_clear(s_gsGlobal);
        gsKit_deinit_global(s_gsGlobal);
        s_gsGlobal = NULL;
    }
    s_vramFreeCount = 0;
    s_texCacheCount = 0;
#endif
    s_rendererInitialized = false;
}

void ps2RenderBeginFrame(unsigned int clearColor) {
    if (!s_rendererInitialized) ps2RenderInit();
    s_clearColor = clearColor;

#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!s_gsGlobal) return;

    s_boundGsTex = NULL;
    s_boundEntry = NULL;
    s_tex2dEnabled = true;
    s_texScaleU = 1.0f;
    s_texScaleV = 1.0f;
    s_texOffsetU = 0.0f;
    s_texOffsetV = 0.0f;
    s_frontFaceCw = false;
    s_fogNear = 20.0f;
    s_fogFar  = 40.0f;
    s_fogColor = clearColor;

    gsKit_set_scissor(s_gsGlobal, GS_SETREG_SCISSOR(0, s_gsGlobal->Width - 1, 0, s_gsGlobal->Height - 1));

    s_gsGlobal->PrimAlphaEnable = GS_SETTING_ON;
    s_blendAlphaReg = GS_SETREG_ALPHA(0, 1, 0, 1, 0);
    s_gsGlobal->PrimAlpha = s_blendAlphaReg;
    gsKit_set_primalpha(s_gsGlobal, s_gsGlobal->PrimAlpha, 0);

    s_gsGlobal->Test->ATE = 1;
    s_gsGlobal->Test->ATST = 6;
    s_gsGlobal->Test->AREF = 0;
    s_gsGlobal->Test->AFAIL = 0;
    s_gsGlobal->Test->ZTE = 1;
    s_gsGlobal->Test->ZTST = 2;
    gsKit_set_test(s_gsGlobal, GS_ZTEST_ON);
    gsKit_set_test(s_gsGlobal, GS_ATEST_ON);
    gsKit_set_clamp(s_gsGlobal, GS_CMODE_CLAMP);

    // Mantener DTHE desactivado para evitar grano/falsa nieve en degradados del cielo
    s_gsGlobal->Dithering = GS_SETTING_OFF;
    gsKit_set_dither(s_gsGlobal);
    s_depthTestEnabled = true;
    s_depthMaskEnabled = false;
    applyDepthMaskState();
    {
        u64* p = (u64*)gsKit_heap_alloc(s_gsGlobal, 5, 80, GIF_AD);
        p[0] = GIF_TAG(5, 1, 0, 0, 0, 1);
        p[1] = GIF_AD;
        p[2] = GS_SETREG_TEXA(0x00, 1, 0x80);
        p[3] = GS_TEXA;
        p[4] = GS_SETREG_TEST(1, 6, 0x00, 0, 0, 0, 1, 2);
        p[5] = GS_TEST_1;
        p[6] = 0;
        p[7] = 0x44; // GS_DIMX = 0
        p[8] = 0;
        p[9] = 0x45; // GS_DTHE = 0
        p[10] = GS_SETREG_COLCLAMP(1);
        p[11] = GS_COLCLAMP;
    }

    uint8_t r = (uint8_t)(clearColor & 0xFF);
    uint8_t g = (uint8_t)((clearColor >> 8) & 0xFF);
    uint8_t b = (uint8_t)((clearColor >> 16) & 0xFF);
    uint64_t gsClear = GS_SETREG_RGBA(r, g, b, 0x80);

    gsKit_clear(s_gsGlobal, gsClear);
#endif
}

void ps2RenderWaitVsync(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (s_gsGlobal) gsKit_vsync_wait();
#endif
}

unsigned int ps2RenderVsyncPeriodUs(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (s_gsGlobal && s_gsGlobal->Mode == GS_MODE_PAL) return 20000u;
#endif
    return 16667u;
}

void ps2RenderEndFrame(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!s_gsGlobal) return;
    ps2Vu1TerrainFlush();

    gsKit_queue_exec(s_gsGlobal);
    gsKit_sync_flip(s_gsGlobal);
    gsKit_queue_reset(s_gsGlobal->Os_Queue);
    gsKit_mode_switch(s_gsGlobal, GS_ONESHOT);
#endif
}

int ps2RenderWidth(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    return s_gsGlobal ? s_gsGlobal->Width : 640;
#else
    return 640;
#endif
}

int ps2RenderHeight(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    return s_gsGlobal ? s_gsGlobal->Height : 448;
#else
    return 448;
#endif
}

#if defined(PLATFORM_PS2) || defined(__PS2__)
#define PSRD_D1_CHCR   ((volatile unsigned int*)0x10009000)
#define PSRD_D1_MADR   ((volatile unsigned int*)0x10009010)
#define PSRD_D1_QWC    ((volatile unsigned int*)0x10009020)
#define PSRD_VIF1_STAT ((volatile unsigned int*)0x10003C00)
#define PSRD_VIF1_FIFO ((volatile u128*)0x10005000)
#define PSRD_VIF1_MSKPATH3(mask) ((u32)(mask) | ((u32)0x06 << 24))
#define PSRD_VIF1_NOP 0u
#define PSRD_VIF1_FLUSHA ((u32)0x13 << 24)
#define PSRD_VIF1_DIRECT(count) ((u32)(count) | ((u32)0x50 << 24))

static bool ps2ReadFbBand(unsigned char* dst, unsigned int fbByteAddr,
                          int fbWidth, int srcY, int bandH) {
    if (!dst || fbWidth <= 0 || bandH <= 0) return false;
    unsigned int qwc = (unsigned int)(fbWidth * bandH * 2 / 16);
    if (qwc == 0 || qwc > 0xFFFFu) return false;


    struct __attribute__((aligned(64))) ReadPacket {
        u32 dma32[4];
        u64 dma64[12];
    };
    static ReadPacket packet;
    u32* dma32 = packet.dma32;
    u64* dma64 = packet.dma64;

    dma32[0] = PSRD_VIF1_NOP;
    dma32[1] = PSRD_VIF1_MSKPATH3(0x8000);
    dma32[2] = PSRD_VIF1_FLUSHA;
    dma32[3] = PSRD_VIF1_DIRECT(6);

    // GIF AD packet: BITBLTBUF, TRXPOS, TRXREG, FINISH, TRXDIR(local->host)
    dma64[0] = (5ULL) | (1ULL << 15) | (0ULL << 46) | (0ULL << 47) | (0ULL << 58) | (1ULL << 60);
    dma64[1] = 0x0E;
    dma64[2] = GS_SETREG_BITBLTBUF(fbByteAddr >> 8, (unsigned)fbWidth / 64, GS_PSM_CT16,
                                   0, 0, GS_PSM_CT16);
    dma64[3] = 0x50;
    dma64[4] = GS_SETREG_TRXPOS(0, srcY, 0, 0, 0);
    dma64[5] = 0x51;
    dma64[6] = GS_SETREG_TRXREG((unsigned)fbWidth, (unsigned)bandH);
    dma64[7] = 0x52;
    dma64[8] = 0;
    dma64[9] = 0x61; // FINISH
    dma64[10] = GS_SETREG_TRXDIR(1);
    dma64[11] = 0x53;

    u64 prevImr = GsPutIMR(GsGetIMR() | 0x0200);
    unsigned int prevChcr = *PSRD_D1_CHCR;
    if (prevChcr & 0x0100u) {
        GsPutIMR(prevImr);
        return false;
    }

    *GS_CSR = (1ULL << 1);
    FlushCache(0);

    *PSRD_D1_QWC = 7;
    *PSRD_D1_MADR = (u32)((uintptr_t)&packet & 0x1FFFFFFFu);
    *PSRD_D1_CHCR = 0x101u;
    __asm__ __volatile__("sync.l" ::: "memory");

    unsigned int spins = 0;
    while (*PSRD_D1_CHCR & 0x0100u) {
        if (++spins > 10000000u) break;
    }
    spins = 0;
    while ((*GS_CSR & (1ULL << 1)) == 0) {
        if (++spins > 10000000u) break;
    }
    spins = 0;
    while ((*PSRD_VIF1_STAT & 0x1F000000u) != 0u) {
        if (++spins > 10000000u) break;
    }

    *PSRD_VIF1_STAT = (1u << 23);
    *GS_BUSDIR = 1ULL;
    FlushCache(0);

    *PSRD_D1_QWC = qwc;
    *PSRD_D1_MADR = (u32)((uintptr_t)dst & 0x1FFFFFFFu);
    *PSRD_D1_CHCR = 0x100u;
    __asm__ __volatile__("sync.l" ::: "memory");
    spins = 0;
    while (*PSRD_D1_CHCR & 0x0100u) {
        if (++spins > 10000000u) break;
    }

    *PSRD_D1_CHCR = 0;
    __asm__ __volatile__("sync.l" ::: "memory");
    *PSRD_VIF1_STAT = 0;
    *GS_BUSDIR = 0;
    GsPutIMR(prevImr);
    // Leave CSR.FINISH set: gsKit_queue_exec waits for it before the next
    // path-3 submission. Each band clears it at its start before its own
    // GS_FINISH command, so the last band's FINISH is the token gsKit needs.
    FlushCache(1); // invalidate stale EE cache lines over the DMA destination

    static union {
        u32 value_u32[4];
        u128 value;
    } enablePath3 __attribute__((aligned(16))) = {
        { PSRD_VIF1_MSKPATH3(0), PSRD_VIF1_NOP, PSRD_VIF1_NOP, PSRD_VIF1_NOP }
    };
    *PSRD_VIF1_FIFO = enablePath3.value;
    return true;
}
#endif

bool ps2RenderReadFramebufferRgb(unsigned char* rgb, int outW, int outH) {
    if (!rgb || outW <= 0 || outH <= 0) return false;
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!s_rendererInitialized || !s_gsGlobal) return false;
    if (s_gsGlobal->PSM != GS_PSM_CT16) return false;

    // Make sure any queued GS work and VU1 terrain packets are finished first.
    ps2Vu1TerrainFlush();
    gsKit_queue_exec(s_gsGlobal);
    gsKit_queue_reset(s_gsGlobal->Os_Queue);
    dmaKit_wait(DMA_CHANNEL_GIF, -1);
    sceGuSync(0, 0);

    const int srcW = s_gsGlobal->Width;
    const int srcH = s_gsGlobal->Height;
    if (srcW <= 0 || srcH <= 0 || srcW > 640 || outW > 640) return false;
    const unsigned int fbByteAddr = s_gsGlobal->ScreenBuffer[s_gsGlobal->ActiveBuffer & 1];

    const int bandH = 16;
    static unsigned char s_captureBand[640 * 16 * 2] __attribute__((aligned(64)));
    static unsigned int s_accR[640];
    static unsigned int s_accG[640];
    static unsigned int s_accB[640];
    static unsigned int s_accN[640];
    unsigned char* band = s_captureBand;
    unsigned int* accR = s_accR;
    unsigned int* accG = s_accG;
    unsigned int* accB = s_accB;
    unsigned int* accN = s_accN;
    memset(rgb, 0, (size_t)outW * (size_t)outH * 3);
    memset(accR, 0, sizeof(unsigned int) * (size_t)outW);
    memset(accG, 0, sizeof(unsigned int) * (size_t)outW);
    memset(accB, 0, sizeof(unsigned int) * (size_t)outW);
    memset(accN, 0, sizeof(unsigned int) * (size_t)outW);

    int curOy = -1;
    bool ok = true;
    auto flushRow = [&](int oy) {
        if (oy < 0 || oy >= outH) return;
        unsigned char* dst = rgb + (size_t)oy * (size_t)outW * 3;
        for (int x = 0; x < outW; x++) {
            unsigned int n = accN[x];
            if (n == 0) { dst[x * 3 + 0] = dst[x * 3 + 1] = dst[x * 3 + 2] = 0; continue; }
            dst[x * 3 + 0] = (unsigned char)(accR[x] / n);
            dst[x * 3 + 1] = (unsigned char)(accG[x] / n);
            dst[x * 3 + 2] = (unsigned char)(accB[x] / n);
            accR[x] = accG[x] = accB[x] = accN[x] = 0;
        }
    };

    for (int y0 = 0; y0 < srcH && ok; y0 += bandH) {
        int bh = bandH;
        if (y0 + bh > srcH) bh = srcH - y0;
        if (!ps2ReadFbBand(band, fbByteAddr, srcW, y0, bh)) { ok = false; break; }
        for (int ry = 0; ry < bh; ry++) {
            int sy = y0 + ry;
            int oy = (sy * outH) / srcH;
            if (oy != curOy) {
                if (curOy >= 0) flushRow(curOy);
                curOy = oy;
            }
            const unsigned short* line = (const unsigned short*)(band + (size_t)ry * (size_t)srcW * 2);
            for (int sx = 0; sx < srcW; sx++) {
                int ox = (sx * outW) / srcW;
                unsigned short p = line[sx];
                unsigned int r5 = p & 31u;
                unsigned int g5 = (p >> 5) & 31u;
                unsigned int b5 = (p >> 10) & 31u;
                accR[ox] += (r5 * 255u) / 31u;
                accG[ox] += (g5 * 255u) / 31u;
                accB[ox] += (b5 * 255u) / 31u;
                accN[ox]++;
            }
        }
    }
    if (ok && curOy >= 0) flushRow(curOy);
    return ok;
#else
    (void)rgb; (void)outW; (void)outH;
    return false;
#endif
}

// --- Matrices ---

void ps2MatrixMode(int mode) {
    s_activeMatrixMode = mode;
}

void ps2PushMatrix(void) {
    if (s_activeMatrixMode == GU_PROJECTION && s_projStackTop < 3) {
        s_projStack[s_projStackTop + 1] = s_projStack[s_projStackTop];
        s_projStackTop++;
        s_mvpDirty = true;
    } else if (s_activeMatrixMode == GU_VIEW && s_viewStackTop < 3) {
        s_viewStack[s_viewStackTop + 1] = s_viewStack[s_viewStackTop];
        s_viewStackTop++;
        s_mvpDirty = true;
    } else if (s_activeMatrixMode == GU_MODEL && s_modelStackTop < 15) {
        s_modelStack[s_modelStackTop + 1] = s_modelStack[s_modelStackTop];
        s_modelStackTop++;
        s_mvpDirty = true;
    }
}

void ps2PopMatrix(void) {
    if (s_activeMatrixMode == GU_PROJECTION && s_projStackTop > 0) {
        s_projStackTop--;
        s_mvpDirty = true;
    } else if (s_activeMatrixMode == GU_VIEW && s_viewStackTop > 0) {
        s_viewStackTop--;
        s_mvpDirty = true;
    } else if (s_activeMatrixMode == GU_MODEL && s_modelStackTop > 0) {
        s_modelStackTop--;
        s_mvpDirty = true;
    }
}

void ps2LoadIdentity(void) {
    identityMatrix(getActiveMatrix());
    s_mvpDirty = true;
}

void ps2LoadMatrix(const ScePspFMatrix4* m) {
    if (m) memcpy(getActiveMatrix(), m, sizeof(ScePspFMatrix4));
    s_mvpDirty = true;
}

void ps2StoreMatrix(ScePspFMatrix4* m) {
    if (m) memcpy(m, getActiveMatrix(), sizeof(ScePspFMatrix4));
}

void ps2MultMatrix(const ScePspFMatrix4* m) {
    if (m) {
        multiplyMatrix(getActiveMatrix(), getActiveMatrix(), m);
        s_mvpDirty = true;
    }
}

void ps2Translate(float x, float y, float z) {
    ScePspFMatrix4 t;
    identityMatrix(&t);
    t.w.x = x; t.w.y = y; t.w.z = z;
    multiplyMatrix(getActiveMatrix(), getActiveMatrix(), &t);
    s_mvpDirty = true;
}

void ps2RotateX(float angleRad) {
    ScePspFMatrix4 r;
    identityMatrix(&r);
    float c = cosf(angleRad), s = sinf(angleRad);
    r.y.y = c;  r.y.z = s;
    r.z.y = -s; r.z.z = c;
    multiplyMatrix(getActiveMatrix(), getActiveMatrix(), &r);
    s_mvpDirty = true;
}

void ps2RotateY(float angleRad) {
    ScePspFMatrix4 r;
    identityMatrix(&r);
    float c = cosf(angleRad), s = sinf(angleRad);
    r.x.x = c;  r.x.z = -s;
    r.z.x = s;  r.z.z = c;
    multiplyMatrix(getActiveMatrix(), getActiveMatrix(), &r);
    s_mvpDirty = true;
}

void ps2RotateZ(float angleRad) {
    ScePspFMatrix4 r;
    identityMatrix(&r);
    float c = cosf(angleRad), s = sinf(angleRad);
    r.x.x = c;  r.x.y = s;
    r.y.x = -s; r.y.y = c;
    multiplyMatrix(getActiveMatrix(), getActiveMatrix(), &r);
    s_mvpDirty = true;
}

void ps2Scale(float x, float y, float z) {
    ScePspFMatrix4 s;
    identityMatrix(&s);
    s.x.x = x; s.y.y = y; s.z.z = z;
    multiplyMatrix(getActiveMatrix(), getActiveMatrix(), &s);
    s_mvpDirty = true;
}

void ps2Perspective(float fovyDeg, float aspect, float nearVal, float farVal) {
    float f = 1.0f / tanf(fovyDeg * 0.5f * (3.1415926535f / 180.0f));
    ScePspFMatrix4 p;
    memset(&p, 0, sizeof(p));
    p.x.x = f / aspect;
    p.y.y = f;
    p.z.z = (farVal + nearVal) / (nearVal - farVal);
    p.z.w = -1.0f;
    p.w.z = (2.0f * farVal * nearVal) / (nearVal - farVal);
    multiplyMatrix(getActiveMatrix(), getActiveMatrix(), &p);
    s_mvpDirty = true;
}

void ps2Ortho(float left, float right, float bottom, float top, float nearVal, float farVal) {
    ScePspFMatrix4 o;
    identityMatrix(&o);
    o.x.x = 2.0f / (right - left);
    o.y.y = 2.0f / (top - bottom);
    o.z.z = -2.0f / (farVal - nearVal);
    o.w.x = -(right + left) / (right - left);
    o.w.y = -(top + bottom) / (top - bottom);
    o.w.z = -(farVal + nearVal) / (farVal - nearVal);
    multiplyMatrix(getActiveMatrix(), getActiveMatrix(), &o);
    s_mvpDirty = true;
}

void ps2LookAt(const ScePspFVector3* eye, const ScePspFVector3* center, const ScePspFVector3* up) {
    if (!eye || !center || !up) return;

    float fx = center->x - eye->x;
    float fy = center->y - eye->y;
    float fz = center->z - eye->z;
    float rlf = 1.0f / sqrtf(fx * fx + fy * fy + fz * fz);
    fx *= rlf; fy *= rlf; fz *= rlf;

    float sx = fy * up->z - fz * up->y;
    float sy = fz * up->x - fx * up->z;
    float sz = fx * up->y - fy * up->x;
    float rls = 1.0f / sqrtf(sx * sx + sy * sy + sz * sz);
    sx *= rls; sy *= rls; sz *= rls;

    float ux = sy * fz - sz * fy;
    float uy = sz * fx - sx * fz;
    float uz = sx * fy - sy * fx;

    ScePspFMatrix4 m;
    identityMatrix(&m);
    m.x.x = sx;  m.y.x = sy;  m.z.x = sz;
    m.x.y = ux;  m.y.y = uy;  m.z.y = uz;
    m.x.z = -fx; m.y.z = -fy; m.z.z = -fz;
    multiplyMatrix(getActiveMatrix(), getActiveMatrix(), &m);

    ps2Translate(-eye->x, -eye->y, -eye->z);
}

// --- Texturas ---

void ps2BindTexture(const Texture* tex) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!tex) {
        s_boundGsTex = NULL;
        s_boundEntry = NULL;
        return;
    }
    TextureCacheEntry* entry = getOrCreateGsTexture(tex);
    s_boundEntry = (entry && entry->loaded) ? entry : NULL;
    s_boundGsTex = s_boundEntry ? &s_boundEntry->gsTex : NULL;
#endif
}

void ps2UnbindTexture(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    s_boundGsTex = NULL;
    s_boundEntry = NULL;
#endif
}

void ps2ReleaseTexture(const Texture* tex) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!tex) return;
    for (int i = 0; i < s_texCacheCount; i++) {
        if (s_texCache[i].orig == tex) {
            if (s_boundGsTex == &s_texCache[i].gsTex) {
                s_boundGsTex = NULL;
                s_boundEntry = NULL;
            }
            uint32_t texSize = gsKit_texture_size(s_texCache[i].gsTex.Width, s_texCache[i].gsTex.Height, s_texCache[i].gsTex.PSM);
            freeGsVram(s_texCache[i].gsTex.Vram, texSize);
            if (s_texCache[i].gsTex.VramClut) {
                freeGsVram(s_texCache[i].gsTex.VramClut, gsKit_texture_size(16, 16, GS_PSM_CT32));
            }
            if (s_texCache[i].gsTex.Clut) {
                free(s_texCache[i].gsTex.Clut);
                s_texCache[i].gsTex.Clut = NULL;
            }
            int mw = s_texCache[i].gsTex.Width / 2;
            int mh = s_texCache[i].gsTex.Height / 2;
            for (int m = 0; m < 2; m++) {
                if (s_texCache[i].mipVram[m]) {
                    freeGsVram(s_texCache[i].mipVram[m], gsKit_texture_size(mw, mh, s_texCache[i].gsTex.PSM));
                }
                mw /= 2; mh /= 2;
            }
            s_texCache[i] = s_texCache[s_texCacheCount - 1];
            s_texCacheCount--;
            break;
        }
    }
#else
    (void)tex;
#endif
}

void ps2SetTexture2D(bool enable) {
    s_tex2dEnabled = enable;
}

// Sincroniza TEST_1, TEX0.TCC y ALPHA_1 con la combinacion de Alpha Test / Blend.
// En gsKit, PrimAlphaEnable controla TANTO PRIM.ABE como TEX0.TCC: para cutout
// con alpha test sin blending hay que mantener PrimAlphaEnable=ON (TCC=1 para que
// GS lea el alfa del texel) con ecuacion ALPHA_1 opaca (Cs - Cs) * As + Cs = Cs.
static void applyTestState(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!s_gsGlobal) return;
    s_gsGlobal->Test->ATE = s_alphaTestEnabled ? 1 : 0;
    s_gsGlobal->Test->ATST = 6; // GREATER
    s_gsGlobal->Test->AREF = 0x20; // Alpha > 0x20
    s_gsGlobal->Test->AFAIL = 0; // GS_AFAIL_KEEP
    // Mantener ZTE=1 siempre (ver gsInit.h: ZTE=0 tiene erratas en revisiones de GS);
    // cuando se desactiva Depth Test se usa ZTST=ALWAYS (1) en lugar de ZTE=0.
    s_gsGlobal->Test->ZTE = 1;
    s_gsGlobal->Test->ZTST = s_depthTestEnabled ? 2 : 1; // GEQUAL : ALWAYS
    u64* p = (u64*)gsKit_heap_alloc(s_gsGlobal, 1, 16, GIF_AD);
    p[0] = GIF_TAG(1, 0, 0, 0, 0, 1);
    p[1] = GIF_AD;
    p[2] = GS_SETREG_TEST(s_alphaTestEnabled ? 1 : 0, 6, 0x20, 0,
                          0, 0, 1, s_depthTestEnabled ? 2 : 1);
    p[3] = GS_TEST_1;

    bool needAlpha = s_alphaBlendEnabled || s_alphaTestEnabled;
    s_gsGlobal->PrimAlphaEnable = needAlpha ? GS_SETTING_ON : GS_SETTING_OFF;
    if (needAlpha) {
        s_gsGlobal->PrimAlpha = s_alphaBlendEnabled
            ? s_blendAlphaReg
            : GS_SETREG_ALPHA(0, 0, 0, 0, 0x80);
        gsKit_set_primalpha(s_gsGlobal, s_gsGlobal->PrimAlpha, 0);
    }
#endif
}

void ps2SetTextureFilter(int minFilter, int magFilter) { (void)minFilter; (void)magFilter; }

void ps2SetAlphaBlend(bool enable) {
    s_alphaBlendEnabled = enable;
    applyTestState();
}

void ps2SetBlendFunc(int op, int src, int dst, unsigned int srcfix, unsigned int dstfix) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    u64 alphaReg = GS_SETREG_ALPHA(0, 1, 0, 1, 0);
    if (op == GU_ADD) {
        if (src == GU_FIX && dst == GU_FIX) {
            u8 fix = (u8)(((srcfix & 0xFFu) + 1u) >> 1);
            if (fix > 0x80u) fix = 0x80u;
            if ((srcfix & 0x00FFFFFFu) != 0 && (dstfix & 0x00FFFFFFu) != 0) {
                // Additive: Cs * fix + Cd (para sol/luna/estrellas: fix = 0x80 -> Cs + Cd)
                alphaReg = GS_SETREG_ALPHA(0, 2, 2, 1, fix);
            } else if ((srcfix & 0x00FFFFFFu) == 0 && (dstfix & 0x00FFFFFFu) != 0) {
                // Solo escritura de profundidad / preserva framebuffer: 0 * Cs + Cd = Cd
                alphaReg = GS_SETREG_ALPHA(2, 2, 2, 1, 0);
            } else if ((srcfix & 0x00FFFFFFu) != 0) {
                alphaReg = GS_SETREG_ALPHA(0, 2, 2, 2, fix);
            } else {
                alphaReg = GS_SETREG_ALPHA(2, 2, 2, 2, 0);
            }
        } else if (src == GU_SRC_ALPHA && dst == GU_FIX && (dstfix & 0x00FFFFFFu) != 0) {
            alphaReg = GS_SETREG_ALPHA(0, 2, 0, 1, 0);
        }
    } else if (op == GU_SUBTRACT) {
        alphaReg = GS_SETREG_ALPHA(0, 1, 2, 2, 0x80);
    } else if (op == GU_REVERSE_SUBTRACT) {
        alphaReg = GS_SETREG_ALPHA(1, 0, 2, 2, 0x80);
    }
    s_blendAlphaReg = alphaReg;
    if (s_alphaBlendEnabled) {
        applyTestState();
    }
#else
    (void)op; (void)src; (void)dst; (void)srcfix; (void)dstfix;
#endif
}

void ps2SetAlphaTest(bool enable) {
    s_alphaTestEnabled = enable;
    applyTestState();
}

void ps2SetDither(bool enable) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    (void)enable;
    if (!s_gsGlobal) return;
    s_gsGlobal->Dithering = GS_SETTING_OFF;
    gsKit_set_dither(s_gsGlobal);
#else
    (void)enable;
#endif
}

void ps2SetDepthTest(bool enable) {
    s_depthTestEnabled = enable;
    applyTestState();
}

void ps2SetDepthMask(bool mask) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (s_depthMaskEnabled == mask) return;
    ps2Vu1TerrainFlush();
    s_depthMaskEnabled = mask;
    applyDepthMaskState();
#else
    s_depthMaskEnabled = mask;
#endif
}

void ps2SetClearDepth(unsigned int depth) {
    s_clearDepth = (depth > 0xFFFFu) ? 0xFFFFu : depth;
}

// Limpia solo el Z-buffer (GU_DEPTH_BUFFER_BIT) respetando SCISSOR_1 activo:
// bloquea escritura al framebuffer de color (FBMSK=0xFFFFFFFF) en FRAME_1 y
// sobreescribe profundidad con ZTST=ALWAYS en franjas verticales de 64 px.
void ps2Clear(int flags) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!s_gsGlobal) return;
    const bool wantColor = (flags & GU_COLOR_BUFFER_BIT) != 0;
    const bool wantDepth = (flags & GU_DEPTH_BUFFER_BIT) != 0;
    if (!wantColor && !wantDepth) return;

    ps2Vu1TerrainFlush();

    if (wantColor && wantDepth) {
        gsKit_clear(s_gsGlobal, GS_SETREG_RGBA(0, 0, 0, 0x80));
        return;
    }
    if (!wantDepth) return;

    const int nStrips = (s_gsGlobal->Width + 63) / 64;
    const int nEntries = 6 + 2 * nStrips;
    ps2_gs_queue_guard(nEntries);

    const uint32_t fbp = s_gsGlobal->ScreenBuffer[s_gsGlobal->ActiveBuffer & 1] >> 13;
    const uint32_t fbw = (uint32_t)((s_gsGlobal->Width + 63) / 64);
    const uint32_t zbp = s_gsGlobal->ZBuffer >> 13;
    const uint32_t clearZ = s_clearDepth & 0xFFFFu;

    u64* p = (u64*)gsKit_heap_alloc(s_gsGlobal, nEntries, nEntries * 16, GIF_AD);
    int idx = 0;
    p[idx++] = GIF_TAG(nEntries, 1, 0, 0, 0, 1);
    p[idx++] = GIF_AD;

    p[idx++] = GS_SETREG_FRAME(fbp, fbw, s_gsGlobal->PSM, 0xFFFFFFFFu);
    p[idx++] = GS_FRAME_1;
    p[idx++] = GS_SETREG_ZBUF(zbp, s_gsGlobal->PSMZ, 0);
    p[idx++] = GS_ZBUF_1;
    p[idx++] = GS_SETREG_TEST(0, 1, 0, 0, 0, 0, 1, 1);
    p[idx++] = GS_TEST_1;
    p[idx++] = GS_PRIM_PRIM_SPRITE;
    p[idx++] = GS_PRIM;
    p[idx++] = 0;
    p[idx++] = GS_RGBAQ;

    for (int sx = 0; sx < s_gsGlobal->Width; sx += 64) {
        int ex = sx + 64;
        if (ex > s_gsGlobal->Width) ex = s_gsGlobal->Width;
        const uint16_t ix0 = (uint16_t)gsKit_float_to_int_x(s_gsGlobal, (float)sx);
        const uint16_t iy0 = (uint16_t)gsKit_float_to_int_y(s_gsGlobal, 0.0f);
        const uint16_t ix1 = (uint16_t)gsKit_float_to_int_x(s_gsGlobal, (float)ex);
        const uint16_t iy1 = (uint16_t)gsKit_float_to_int_y(s_gsGlobal, (float)s_gsGlobal->Height);
        p[idx++] = GS_SETREG_XYZ2(ix0, iy0, clearZ);
        p[idx++] = GS_XYZ2;
        p[idx++] = GS_SETREG_XYZ2(ix1, iy1, clearZ);
        p[idx++] = GS_XYZ2;
    }

    p[idx++] = GS_SETREG_FRAME(fbp, fbw, s_gsGlobal->PSM, 0u);
    p[idx++] = GS_FRAME_1;

    applyDepthMaskState();
    applyTestState();
#else
    (void)flags;
#endif
}

void ps2SetCullFace(bool enable) {
    s_cullFaceEnabled = enable;
}

void ps2SetFrontFace(bool cw) {
    s_frontFaceCw = cw;
}

void ps2SetFog(float nearVal, float farVal, unsigned int color) {
    if (farVal <= nearVal + 0.5f) farVal = nearVal + 0.5f;
    s_fogNear  = nearVal;
    s_fogFar   = farVal;
    s_fogColor = color;
}

void ps2SetScissor(int x, int y, int w, int h) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!s_gsGlobal) return;
    if (w <= 0 || h <= 0 || (x == 0 && y == 0 && w >= 480 && h >= 272)) {
        gsKit_set_scissor(s_gsGlobal, GS_SETREG_SCISSOR(0, s_gsGlobal->Width - 1, 0, s_gsGlobal->Height - 1));
    } else {
        float scaleX = (float)s_gsGlobal->Width / 480.0f;
        float scaleY = (float)s_gsGlobal->Height / 272.0f;
        int x0 = (int)(x * scaleX);
        int y0 = (int)(y * scaleY);
        int x1 = (int)((x + w) * scaleX) - 1;
        int y1 = (int)((y + h) * scaleY) - 1;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 >= s_gsGlobal->Width) x1 = s_gsGlobal->Width - 1;
        if (y1 >= s_gsGlobal->Height) y1 = s_gsGlobal->Height - 1;
        if (x1 >= x0 && y1 >= y0) {
            gsKit_set_scissor(s_gsGlobal, GS_SETREG_SCISSOR(x0, x1, y0, y1));
        } else {
            gsKit_set_scissor(s_gsGlobal, GS_SETREG_SCISSOR(0, s_gsGlobal->Width - 1, 0, s_gsGlobal->Height - 1));
        }
    }
#else
    (void)x; (void)y; (void)w; (void)h;
#endif
}

void ps2SetColor(unsigned int color) {
    s_activeColor = color;
}

void ps2SetTextureWrap(bool repeat) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!s_gsGlobal) return;
    gsKit_set_clamp(s_gsGlobal, repeat ? GS_CMODE_REPEAT : GS_CMODE_CLAMP);
#endif
}

void ps2SetTexScale(float u, float v) {
    s_texScaleU = u;
    s_texScaleV = v;
}

void ps2SetTexOffset(float u, float v) {
    s_texOffsetU = u;
    s_texOffsetV = v;
}

// --- Helpers de color GS ---
static inline uint64_t makeGsColorModulated(uint32_t c) {
    uint8_t r = (uint8_t)((((c & 0xFF) * 128 + 127) / 255));
    uint8_t g = (uint8_t)(((((c >> 8) & 0xFF) * 128 + 127) / 255));
    uint8_t b = (uint8_t)(((((c >> 16) & 0xFF) * 128 + 127) / 255));
    uint8_t a = (uint8_t)(((((c >> 24) & 0xFF) * 128 + 127) / 255));
    return GS_SETREG_RGBA(r, g, b, a);
}

static inline uint64_t makeGsColorFlat(uint32_t c) {
    uint8_t r = (uint8_t)(c & 0xFF);
    uint8_t g = (uint8_t)((c >> 8) & 0xFF);
    uint8_t b = (uint8_t)((c >> 16) & 0xFF);
    uint8_t a = (uint8_t)(((((c >> 24) & 0xFF) * 128 + 127) / 255));
    return GS_SETREG_RGBA(r, g, b, a);
}

// --- Rasterizado de Primitivas ---

void ps2DrawArray(int prim, int vtype, int count, const void* indices, const void* vertices) {
    (void)indices;
    if (!vertices || count <= 0) return;

#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!s_gsGlobal) return;

    ps2Vu1TerrainFlush();
    ps2_gs_queue_guard(count);

    size_t stride = vertexStride(vtype);
    const uint8_t* raw = (const uint8_t*)vertices;

    float scaleX = (float)s_gsGlobal->Width / 480.0f;
    float scaleY = (float)s_gsGlobal->Height / 272.0f;
    bool is2D = (prim == GU_SPRITES) || ((vtype & GU_TRANSFORM_2D) != 0);

    bool hasTex = s_tex2dEnabled && ((vtype & 3) != 0) && (s_boundGsTex != NULL);

    int z2D = 0xFFFF; // Profundidad maxima (Near plane en GS_PSMZ_16S GEQUAL) para GUI/HUD

    s_gsGlobal->PrimAlphaEnable = GS_SETTING_ON;
    s_gsGlobal->PrimAlpha = GS_SETREG_ALPHA(0, 1, 0, 1, 0);
    gsKit_set_primalpha(s_gsGlobal, s_gsGlobal->PrimAlpha, 0);
    s_gsGlobal->Test->ATE = 1;
    s_gsGlobal->Test->ATST = 6; // GS_ATST_GREATER
    s_gsGlobal->Test->AREF = 0;
    s_gsGlobal->Test->AFAIL = 0; // GS_AFAIL_KEEP

    auto getNormU = [&](float u) -> float {
        if (!s_boundGsTex || s_boundGsTex->Width == 0) return u;
        return u / (float)s_boundGsTex->Width;
    };
    auto getNormV = [&](float v) -> float {
        if (!s_boundGsTex || s_boundGsTex->Height == 0) return v;
        return v / (float)s_boundGsTex->Height;
    };

    if (prim == GU_SPRITES && count >= 2) {
        for (int i = 0; i < count; i += 2) {
            Vertex v0, v1;
            decodeVertex(raw + i * stride, vtype, &v0);
            decodeVertex(raw + (i + 1) * stride, vtype, &v1);

            float x0 = v0.x * scaleX, y0 = v0.y * scaleY;
            float x1 = v1.x * scaleX, y1 = v1.y * scaleY;

            if (hasTex) {
                float u0 = getNormU(v0.u), v0_t = getNormV(v0.v);
                float u1 = getNormU(v1.u), v1_t = getNormV(v1.v);

                uint8_t r = (uint8_t)(v0.color & 0xFF);
                uint8_t g = (uint8_t)((v0.color >> 8) & 0xFF);
                uint8_t b = (uint8_t)((v0.color >> 16) & 0xFF);
                uint8_t a = (uint8_t)((v0.color >> 24) & 0xFF);

                GSPRIMSTQPOINT pts[6];
                gs_rgbaq col = color_to_RGBAQ(PS2_TEXCOL_GUI(r), PS2_TEXCOL_GUI(g), PS2_TEXCOL_GUI(b), (uint8_t)(a >> 1), 1.0f);

                pts[0].rgbaq = col; pts[0].stq = vertex_to_STQ(u0, v0_t); pts[0].xyz2 = vertex_to_XYZ2(s_gsGlobal, x0, y0, z2D);
                pts[1].rgbaq = col; pts[1].stq = vertex_to_STQ(u1, v0_t); pts[1].xyz2 = vertex_to_XYZ2(s_gsGlobal, x1, y0, z2D);
                pts[2].rgbaq = col; pts[2].stq = vertex_to_STQ(u0, v1_t); pts[2].xyz2 = vertex_to_XYZ2(s_gsGlobal, x0, y1, z2D);

                pts[3].rgbaq = col; pts[3].stq = vertex_to_STQ(u1, v0_t); pts[3].xyz2 = vertex_to_XYZ2(s_gsGlobal, x1, y0, z2D);
                pts[4].rgbaq = col; pts[4].stq = vertex_to_STQ(u1, v1_t); pts[4].xyz2 = vertex_to_XYZ2(s_gsGlobal, x1, y1, z2D);
                pts[5].rgbaq = col; pts[5].stq = vertex_to_STQ(u0, v1_t); pts[5].xyz2 = vertex_to_XYZ2(s_gsGlobal, x0, y1, z2D);

                gsKit_prim_list_triangle_goraud_texture_stq_3d(s_gsGlobal, s_boundGsTex, 6, pts);
            } else {
                uint8_t r = (uint8_t)(v0.color & 0xFF);
                uint8_t g = (uint8_t)((v0.color >> 8) & 0xFF);
                uint8_t b = (uint8_t)((v0.color >> 16) & 0xFF);
                uint8_t a = (uint8_t)((v0.color >> 24) & 0xFF);
                uint64_t col = GS_SETREG_RGBAQ(r, g, b, (uint8_t)(a >> 1), 0);

                gsKit_prim_triangle_gouraud_3d(s_gsGlobal,
                                               x0, y0, z2D,
                                               x1, y0, z2D,
                                               x0, y1, z2D,
                                               col, col, col);
                gsKit_prim_triangle_gouraud_3d(s_gsGlobal,
                                               x1, y0, z2D,
                                               x1, y1, z2D,
                                               x0, y1, z2D,
                                               col, col, col);
            }
        }
    } else if (prim == GU_TRIANGLES) {
        for (int i = 0; i < count - 2; i += 3) {
            Vertex v0, v1, v2;
            decodeVertex(raw + i * stride, vtype, &v0);
            decodeVertex(raw + (i + 1) * stride, vtype, &v1);
            decodeVertex(raw + (i + 2) * stride, vtype, &v2);

            float x0 = v0.x * scaleX, y0 = v0.y * scaleY;
            float x1 = v1.x * scaleX, y1 = v1.y * scaleY;
            float x2 = v2.x * scaleX, y2 = v2.y * scaleY;

            if (hasTex) {
                float u0 = getNormU(v0.u), v0_t = getNormV(v0.v);
                float u1 = getNormU(v1.u), v1_t = getNormV(v1.v);
                float u2 = getNormU(v2.u), v2_t = getNormV(v2.v);

                uint8_t r0 = (uint8_t)(v0.color & 0xFF), g0 = (uint8_t)((v0.color >> 8) & 0xFF), b0 = (uint8_t)((v0.color >> 16) & 0xFF), a0 = (uint8_t)((v0.color >> 24) & 0xFF);
                uint8_t r1 = (uint8_t)(v1.color & 0xFF), g1 = (uint8_t)((v1.color >> 8) & 0xFF), b1 = (uint8_t)((v1.color >> 16) & 0xFF), a1 = (uint8_t)((v1.color >> 24) & 0xFF);
                uint8_t r2 = (uint8_t)(v2.color & 0xFF), g2 = (uint8_t)((v2.color >> 8) & 0xFF), b2 = (uint8_t)((v2.color >> 16) & 0xFF), a2 = (uint8_t)((v2.color >> 24) & 0xFF);

                GSPRIMSTQPOINT pts[3];
                pts[0].rgbaq = color_to_RGBAQ(PS2_TEXCOL_GUI(r0), PS2_TEXCOL_GUI(g0), PS2_TEXCOL_GUI(b0), (uint8_t)(a0 >> 1), 1.0f);
                pts[0].stq   = vertex_to_STQ(u0, v0_t);
                pts[0].xyz2  = vertex_to_XYZ2(s_gsGlobal, x0, y0, z2D);

                pts[1].rgbaq = color_to_RGBAQ(PS2_TEXCOL_GUI(r1), PS2_TEXCOL_GUI(g1), PS2_TEXCOL_GUI(b1), (uint8_t)(a1 >> 1), 1.0f);
                pts[1].stq   = vertex_to_STQ(u1, v1_t);
                pts[1].xyz2  = vertex_to_XYZ2(s_gsGlobal, x1, y1, z2D);

                pts[2].rgbaq = color_to_RGBAQ(PS2_TEXCOL_GUI(r2), PS2_TEXCOL_GUI(g2), PS2_TEXCOL_GUI(b2), (uint8_t)(a2 >> 1), 1.0f);
                pts[2].stq   = vertex_to_STQ(u2, v2_t);
                pts[2].xyz2  = vertex_to_XYZ2(s_gsGlobal, x2, y2, z2D);

                gsKit_prim_list_triangle_goraud_texture_stq_3d(s_gsGlobal, s_boundGsTex, 3, pts);
            } else {
                uint8_t r0 = (uint8_t)(v0.color & 0xFF), g0 = (uint8_t)((v0.color >> 8) & 0xFF), b0 = (uint8_t)((v0.color >> 16) & 0xFF), a0 = (uint8_t)((v0.color >> 24) & 0xFF);
                uint8_t r1 = (uint8_t)(v1.color & 0xFF), g1 = (uint8_t)((v1.color >> 8) & 0xFF), b1 = (uint8_t)((v1.color >> 16) & 0xFF), a1 = (uint8_t)((v1.color >> 24) & 0xFF);
                uint8_t r2 = (uint8_t)(v2.color & 0xFF), g2 = (uint8_t)((v2.color >> 8) & 0xFF), b2 = (uint8_t)((v2.color >> 16) & 0xFF), a2 = (uint8_t)((v2.color >> 24) & 0xFF);

                gsKit_prim_triangle_gouraud_3d(s_gsGlobal,
                                               x0, y0, z2D,
                                               x1, y1, z2D,
                                               x2, y2, z2D,
                                               GS_SETREG_RGBAQ(r0, g0, b0, (uint8_t)(a0 >> 1), 0),
                                               GS_SETREG_RGBAQ(r1, g1, b1, (uint8_t)(a1 >> 1), 0),
                                               GS_SETREG_RGBAQ(r2, g2, b2, (uint8_t)(a2 >> 1), 0));
            }
        }
    } else if (prim == GU_TRIANGLE_STRIP) {
        for (int i = 0; i < count - 2; i++) {
            Vertex v0, v1, v2;
            if ((i & 1) == 0) {
                decodeVertex(raw + i * stride, vtype, &v0);
                decodeVertex(raw + (i + 1) * stride, vtype, &v1);
                decodeVertex(raw + (i + 2) * stride, vtype, &v2);
            } else {
                decodeVertex(raw + (i + 1) * stride, vtype, &v0);
                decodeVertex(raw + i * stride, vtype, &v1);
                decodeVertex(raw + (i + 2) * stride, vtype, &v2);
            }

            float x0 = v0.x * scaleX, y0 = v0.y * scaleY;
            float x1 = v1.x * scaleX, y1 = v1.y * scaleY;
            float x2 = v2.x * scaleX, y2 = v2.y * scaleY;

            if (hasTex) {
                float u0 = getNormU(v0.u), v0_t = getNormV(v0.v);
                float u1 = getNormU(v1.u), v1_t = getNormV(v1.v);
                float u2 = getNormU(v2.u), v2_t = getNormV(v2.v);

                uint8_t r0 = (uint8_t)(v0.color & 0xFF), g0 = (uint8_t)((v0.color >> 8) & 0xFF), b0 = (uint8_t)((v0.color >> 16) & 0xFF), a0 = (uint8_t)((v0.color >> 24) & 0xFF);
                uint8_t r1 = (uint8_t)(v1.color & 0xFF), g1 = (uint8_t)((v1.color >> 8) & 0xFF), b1 = (uint8_t)((v1.color >> 16) & 0xFF), a1 = (uint8_t)((v1.color >> 24) & 0xFF);
                uint8_t r2 = (uint8_t)(v2.color & 0xFF), g2 = (uint8_t)((v2.color >> 8) & 0xFF), b2 = (uint8_t)((v2.color >> 16) & 0xFF), a2 = (uint8_t)((v2.color >> 24) & 0xFF);

                GSPRIMSTQPOINT pts[3];
                pts[0].rgbaq = color_to_RGBAQ(PS2_TEXCOL_GUI(r0), PS2_TEXCOL_GUI(g0), PS2_TEXCOL_GUI(b0), (uint8_t)(a0 >> 1), 1.0f);
                pts[0].stq   = vertex_to_STQ(u0, v0_t);
                pts[0].xyz2  = vertex_to_XYZ2(s_gsGlobal, x0, y0, z2D);

                pts[1].rgbaq = color_to_RGBAQ(PS2_TEXCOL_GUI(r1), PS2_TEXCOL_GUI(g1), PS2_TEXCOL_GUI(b1), (uint8_t)(a1 >> 1), 1.0f);
                pts[1].stq   = vertex_to_STQ(u1, v1_t);
                pts[1].xyz2  = vertex_to_XYZ2(s_gsGlobal, x1, y1, z2D);

                pts[2].rgbaq = color_to_RGBAQ(PS2_TEXCOL_GUI(r2), PS2_TEXCOL_GUI(g2), PS2_TEXCOL_GUI(b2), (uint8_t)(a2 >> 1), 1.0f);
                pts[2].stq   = vertex_to_STQ(u2, v2_t);
                pts[2].xyz2  = vertex_to_XYZ2(s_gsGlobal, x2, y2, z2D);

                gsKit_prim_list_triangle_goraud_texture_stq_3d(s_gsGlobal, s_boundGsTex, 3, pts);
            } else {
                uint8_t r0 = (uint8_t)(v0.color & 0xFF), g0 = (uint8_t)((v0.color >> 8) & 0xFF), b0 = (uint8_t)((v0.color >> 16) & 0xFF), a0 = (uint8_t)((v0.color >> 24) & 0xFF);
                uint8_t r1 = (uint8_t)(v1.color & 0xFF), g1 = (uint8_t)((v1.color >> 8) & 0xFF), b1 = (uint8_t)((v1.color >> 16) & 0xFF), a1 = (uint8_t)((v1.color >> 24) & 0xFF);
                uint8_t r2 = (uint8_t)(v2.color & 0xFF), g2 = (uint8_t)((v2.color >> 8) & 0xFF), b2 = (uint8_t)((v2.color >> 16) & 0xFF), a2 = (uint8_t)((v2.color >> 24) & 0xFF);

                gsKit_prim_triangle_gouraud_3d(s_gsGlobal,
                                               x0, y0, z2D,
                                               x1, y1, z2D,
                                               x2, y2, z2D,
                                               GS_SETREG_RGBAQ(r0, g0, b0, (uint8_t)(a0 >> 1), 0),
                                               GS_SETREG_RGBAQ(r1, g1, b1, (uint8_t)(a1 >> 1), 0),
                                               GS_SETREG_RGBAQ(r2, g2, b2, (uint8_t)(a2 >> 1), 0));
            }
        }
    } else if (prim == GU_TRIANGLE_FAN && count >= 3) {
        Vertex v0;
        decodeVertex(raw, vtype, &v0);
        float x0 = v0.x * scaleX, y0 = v0.y * scaleY;
        float u0 = getNormU(v0.u), v0_t = getNormV(v0.v);
        uint8_t r0 = (uint8_t)(v0.color & 0xFF), g0 = (uint8_t)((v0.color >> 8) & 0xFF), b0 = (uint8_t)((v0.color >> 16) & 0xFF), a0 = (uint8_t)((v0.color >> 24) & 0xFF);

        for (int i = 1; i < count - 1; i++) {
            Vertex v1, v2;
            decodeVertex(raw + i * stride, vtype, &v1);
            decodeVertex(raw + (i + 1) * stride, vtype, &v2);

            float x1 = v1.x * scaleX, y1 = v1.y * scaleY;
            float x2 = v2.x * scaleX, y2 = v2.y * scaleY;

            if (hasTex) {
                float u1 = getNormU(v1.u), v1_t = getNormV(v1.v);
                float u2 = getNormU(v2.u), v2_t = getNormV(v2.v);

                uint8_t r1 = (uint8_t)(v1.color & 0xFF), g1 = (uint8_t)((v1.color >> 8) & 0xFF), b1 = (uint8_t)((v1.color >> 16) & 0xFF), a1 = (uint8_t)((v1.color >> 24) & 0xFF);
                uint8_t r2 = (uint8_t)(v2.color & 0xFF), g2 = (uint8_t)((v2.color >> 8) & 0xFF), b2 = (uint8_t)((v2.color >> 16) & 0xFF), a2 = (uint8_t)((v2.color >> 24) & 0xFF);

                GSPRIMSTQPOINT pts[3];
                pts[0].rgbaq = color_to_RGBAQ(PS2_TEXCOL_GUI(r0), PS2_TEXCOL_GUI(g0), PS2_TEXCOL_GUI(b0), (uint8_t)(a0 >> 1), 1.0f);
                pts[0].stq   = vertex_to_STQ(u0, v0_t);
                pts[0].xyz2  = vertex_to_XYZ2(s_gsGlobal, x0, y0, z2D);

                pts[1].rgbaq = color_to_RGBAQ(PS2_TEXCOL_GUI(r1), PS2_TEXCOL_GUI(g1), PS2_TEXCOL_GUI(b1), (uint8_t)(a1 >> 1), 1.0f);
                pts[1].stq   = vertex_to_STQ(u1, v1_t);
                pts[1].xyz2  = vertex_to_XYZ2(s_gsGlobal, x1, y1, z2D);

                pts[2].rgbaq = color_to_RGBAQ(PS2_TEXCOL_GUI(r2), PS2_TEXCOL_GUI(g2), PS2_TEXCOL_GUI(b2), (uint8_t)(a2 >> 1), 1.0f);
                pts[2].stq   = vertex_to_STQ(u2, v2_t);
                pts[2].xyz2  = vertex_to_XYZ2(s_gsGlobal, x2, y2, z2D);

                gsKit_prim_list_triangle_goraud_texture_stq_3d(s_gsGlobal, s_boundGsTex, 3, pts);
            } else {
                uint8_t r1 = (uint8_t)(v1.color & 0xFF), g1 = (uint8_t)((v1.color >> 8) & 0xFF), b1 = (uint8_t)((v1.color >> 16) & 0xFF), a1 = (uint8_t)((v1.color >> 24) & 0xFF);
                uint8_t r2 = (uint8_t)(v2.color & 0xFF), g2 = (uint8_t)((v2.color >> 8) & 0xFF), b2 = (uint8_t)((v2.color >> 16) & 0xFF), a2 = (uint8_t)((v2.color >> 24) & 0xFF);

                gsKit_prim_triangle_gouraud_3d(s_gsGlobal,
                                               x0, y0, z2D,
                                               x1, y1, z2D,
                                               x2, y2, z2D,
                                               GS_SETREG_RGBAQ(r0, g0, b0, (uint8_t)(a0 >> 1), 0),
                                               GS_SETREG_RGBAQ(r1, g1, b1, (uint8_t)(a1 >> 1), 0),
                                               GS_SETREG_RGBAQ(r2, g2, b2, (uint8_t)(a2 >> 1), 0));
            }
        }
    } else if (prim == GU_LINES) {
        for (int i = 0; i < count - 1; i += 2) {
            Vertex v0, v1;
            decodeVertex(raw + i * stride, vtype, &v0);
            decodeVertex(raw + (i + 1) * stride, vtype, &v1);
            float x0 = v0.x * scaleX, y0 = v0.y * scaleY;
            float x1 = v1.x * scaleX, y1 = v1.y * scaleY;
            uint8_t r = (uint8_t)(v0.color & 0xFF), g = (uint8_t)((v0.color >> 8) & 0xFF), b = (uint8_t)((v0.color >> 16) & 0xFF), a = (uint8_t)((v0.color >> 24) & 0xFF);
            uint64_t col = GS_SETREG_RGBAQ(r, g, b, (uint8_t)(a >> 1), 0);
            gsKit_prim_line_3d(s_gsGlobal, x0, y0, z2D, x1, y1, z2D, col);
        }
    }
    applyTestState();
#endif
}

void ps2GumDrawArray(int prim, int vtype, int count, const void* indices, const void* vertices) {
    (void)indices;
    if (!vertices || count <= 0) return;

#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (!s_gsGlobal) return;

    ensureMvp();
    bool hasTex = s_tex2dEnabled && ((vtype & 3) != 0) && (s_boundGsTex != NULL);

    if (prim == GU_TRIANGLES &&
        vtype == (GU_TEXTURE_16BIT | GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_3D) &&
        hasTex) {
        if (ps2Vu1TerrainDraw(s_gsGlobal, s_boundGsTex,
                              s_boundEntry ? s_boundEntry->mipVram : NULL,
                              s_boundEntry ? s_boundEntry->mipCount : 0,
                              (const float*)&s_mvpMatrix,
                              s_alphaTestEnabled, s_alphaBlendEnabled,
                              s_fogNear, s_fogFar, s_fogColor, count, (const DrawVertex*)vertices)) {
            return;
        }
    }

    ps2Vu1TerrainFlush();
    ps2_gs_queue_guard(count);

    const float* mvp = (const float*)&s_mvpMatrix;

    VU_MATRIX vu_mvp;
    memcpy(&vu_mvp, mvp, sizeof(VU_MATRIX));

    size_t stride = vertexStride(vtype);
    const uint8_t* raw = (const uint8_t*)vertices;

    const float scrW = (float)s_gsGlobal->Width;
    const float scrH = (float)s_gsGlobal->Height;
    const float gbx = 1.0f + 2.0f * PS2_GUARD_BAND_PX / scrW;
    const float gby = 1.0f + 2.0f * PS2_GUARD_BAND_PX / scrH;

    auto make_cv = [&](const Vertex& vert) -> ClipVert {
        VU_VECTOR v __attribute__((aligned(16))) = {vert.x, vert.y, vert.z, 1.0f};
        VU_VECTOR clip __attribute__((aligned(16)));
        Vu0ApplyMatrix(&vu_mvp, &v, &clip);

        ClipVert cv;
        cv.cx = clip.x;
        cv.cy = clip.y;
        cv.cz = clip.z;
        cv.cw = clip.w;
        cv.u  = vert.u * s_texScaleU + s_texOffsetU;
        cv.v  = vert.v * s_texScaleV + s_texOffsetV;
        cv.r  = (uint8_t)(vert.color & 0xFF);
        cv.g  = (uint8_t)((vert.color >> 8) & 0xFF);
        cv.bl = (uint8_t)((vert.color >> 16) & 0xFF);
        cv.a  = (uint8_t)((vert.color >> 24) & 0xFF);
        return cv;
    };

    auto project_cv = [&](const ClipVert& v, float W, float H,
                          float& sx, float& sy, int& sz, float& q) {
        q = 1.0f / v.cw;
        sx = ps2_clamp_guard((v.cx * q + 1.0f) * 0.5f * W, W);
        sy = ps2_clamp_guard((-v.cy * q + 1.0f) * 0.5f * H, H);
        float d = (1.0f - v.cz * q) * 0.5f;
        if (d < 0.0f) d = 0.0f;
        if (d > 1.0f) d = 1.0f;
        sz = (int)(d * 65535.0f);
    };

    auto is_culled_3d = [&](float x0, float y0, float x1, float y1, float x2, float y2) -> bool {
        if (!s_cullFaceEnabled) return false;
        const float area = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
        return s_frontFaceCw ? (area <= 0.0f) : (area >= 0.0f);
    };

    // Construye ClipVert reutilizando el resultado de una transformacion por
    // lotes (ps2_vu0_xform3) en lugar de llamar a Vu0ApplyMatrix por vertice.
    auto fill_cv = [&](const Vertex& vert, const VU_VECTOR& clip) -> ClipVert {
        ClipVert cv;
        cv.cx = clip.x;
        cv.cy = clip.y;
        cv.cz = clip.z;
        cv.cw = clip.w;
        cv.u  = vert.u * s_texScaleU + s_texOffsetU;
        cv.v  = vert.v * s_texScaleV + s_texOffsetV;
        cv.r  = (uint8_t)(vert.color & 0xFF);
        cv.g  = (uint8_t)((vert.color >> 8) & 0xFF);
        cv.bl = (uint8_t)((vert.color >> 16) & 0xFF);
        cv.a  = (uint8_t)((vert.color >> 24) & 0xFF);
        return cv;
    };

    // Lote de triangulos texturizados: gsKit_prim_list_*_stq_3d emite TODO el
    // bloque de registros de textura (TEX0_1/2, TEX1_1/2, CLAMP_1/2, PRIM) en
    // cada llamada. Emitirlo por triangulo saturaba la cola GIF (y forzaba
    // flushes de 3MB a mitad de frame). Se acumulan hasta PS2_TRI_BATCH
    // triangulos y se envian en una sola lista; la ordenacion z y la textura
    // ligada no cambian dentro de una misma llamada de ps2GumDrawArray.
    #define PS2_TRI_BATCH 192
    static GSPRIMSTQPOINT s_batchTex[PS2_TRI_BATCH * 3]; // BSS: 27KB, evita presion de pila
    int s_batchCount = 0;
    auto flush_tex_batch = [&]() {
        if (s_batchCount > 0) {
            gsKit_prim_list_triangle_goraud_texture_stq_3d(s_gsGlobal, s_boundGsTex,
                                                           s_batchCount * 3, s_batchTex);
            s_batchCount = 0;
        }
    };
    auto push_tex_tri = [&](const ClipVert& c0, float x0, float y0, int z0, float q0,
                            const ClipVert& c1, float x1, float y1, int z1, float q1,
                            const ClipVert& c2, float x2, float y2, int z2, float q2) {
        GSPRIMSTQPOINT* p = &s_batchTex[s_batchCount * 3];
        p[0].rgbaq = color_to_RGBAQ(PS2_TEXCOL(c0.r), PS2_TEXCOL(c0.g), PS2_TEXCOL(c0.bl), (uint8_t)(c0.a >> 1), q0);
        p[0].stq   = vertex_to_STQ(c0.u * q0, c0.v * q0);
        p[0].xyz2  = vertex_to_XYZ2(s_gsGlobal, x0, y0, z0);
        p[1].rgbaq = color_to_RGBAQ(PS2_TEXCOL(c1.r), PS2_TEXCOL(c1.g), PS2_TEXCOL(c1.bl), (uint8_t)(c1.a >> 1), q1);
        p[1].stq   = vertex_to_STQ(c1.u * q1, c1.v * q1);
        p[1].xyz2  = vertex_to_XYZ2(s_gsGlobal, x1, y1, z1);
        p[2].rgbaq = color_to_RGBAQ(PS2_TEXCOL(c2.r), PS2_TEXCOL(c2.g), PS2_TEXCOL(c2.bl), (uint8_t)(c2.a >> 1), q2);
        p[2].stq   = vertex_to_STQ(c2.u * q2, c2.v * q2);
        p[2].xyz2  = vertex_to_XYZ2(s_gsGlobal, x2, y2, z2);
        if (++s_batchCount == PS2_TRI_BATCH) flush_tex_batch();
    };

    auto submit_clip_tri = [&](const ClipVert tri[3]) {
        int oc0 = ps2_clip_outcode(tri[0].cx, tri[0].cy, tri[0].cw, gbx, gby);
        int oc1 = ps2_clip_outcode(tri[1].cx, tri[1].cy, tri[1].cw, gbx, gby);
        int oc2 = ps2_clip_outcode(tri[2].cx, tri[2].cy, tri[2].cw, gbx, gby);
        if (oc0 & oc1 & oc2) return;

        ClipVert poly[PS2_CLIP_MAX_POLY];
        poly[0] = tri[0]; poly[1] = tri[1]; poly[2] = tri[2];
        int n = 3;
        int mask = oc0 | oc1 | oc2;
        if (mask) {
            n = ps2_clip_poly_guard(poly, 3, mask, gbx, gby);
            if (n < 3) return;
        }

        for (int k = 1; k + 1 < n; k++) {
            float x0, y0, x1, y1, x2, y2;
            float q0, q1, q2;
            int z0, z1, z2;
            project_cv(poly[0],   scrW, scrH, x0, y0, z0, q0);
            project_cv(poly[k],   scrW, scrH, x1, y1, z1, q1);
            project_cv(poly[k+1], scrW, scrH, x2, y2, z2, q2);

            if (ps2_tri_offscreen(x0, y0, x1, y1, x2, y2, scrW, scrH)) continue;
            if (is_culled_3d(x0, y0, x1, y1, x2, y2)) continue;

            const ClipVert& c0 = poly[0];
            const ClipVert& c1 = poly[k];
            const ClipVert& c2 = poly[k+1];

            if (hasTex) {
                push_tex_tri(c0, x0, y0, z0, q0,
                             c1, x1, y1, z1, q1,
                             c2, x2, y2, z2, q2);
            } else {
                gsKit_prim_triangle_gouraud_3d(s_gsGlobal, x0, y0, z0, x1, y1, z1, x2, y2, z2,
                    GS_SETREG_RGBAQ(c0.r, c0.g, c0.bl, (uint8_t)(c0.a >> 1), 0),
                    GS_SETREG_RGBAQ(c1.r, c1.g, c1.bl, (uint8_t)(c1.a >> 1), 0),
                    GS_SETREG_RGBAQ(c2.r, c2.g, c2.bl, (uint8_t)(c2.a >> 1), 0));
            }
        }
    };

    if (prim == GU_TRIANGLES) {
        for (int i = 0; i < count - 2; i += 3) {
            Vertex v0, v1, v2;
            decodeVertex(raw + i * stride, vtype, &v0);
            decodeVertex(raw + (i + 1) * stride, vtype, &v1);
            decodeVertex(raw + (i + 2) * stride, vtype, &v2);

            // Transformacion por lotes: la matriz MVP se carga en registros VU0
            // una sola vez por triangulo (4 lqc2) en lugar de por vertice (12).
            VU_VECTOR p0 __attribute__((aligned(16))) = {v0.x, v0.y, v0.z, 1.0f};
            VU_VECTOR p1 __attribute__((aligned(16))) = {v1.x, v1.y, v1.z, 1.0f};
            VU_VECTOR p2 __attribute__((aligned(16))) = {v2.x, v2.y, v2.z, 1.0f};
            VU_VECTOR c0 __attribute__((aligned(16)));
            VU_VECTOR c1 __attribute__((aligned(16)));
            VU_VECTOR c2 __attribute__((aligned(16)));
            ps2_vu0_xform3(&vu_mvp, &p0, &p1, &p2, &c0, &c1, &c2);

            ClipVert tri[3] = {fill_cv(v0, c0), fill_cv(v1, c1), fill_cv(v2, c2)};
            submit_clip_tri(tri);
        }
    } else if (prim == GU_TRIANGLE_STRIP) {
        for (int i = 0; i < count - 2; i++) {
            Vertex v0, v1, v2;
            if ((i & 1) == 0) {
                decodeVertex(raw + i * stride, vtype, &v0);
                decodeVertex(raw + (i + 1) * stride, vtype, &v1);
                decodeVertex(raw + (i + 2) * stride, vtype, &v2);
            } else {
                decodeVertex(raw + (i + 1) * stride, vtype, &v0);
                decodeVertex(raw + i * stride, vtype, &v1);
                decodeVertex(raw + (i + 2) * stride, vtype, &v2);
            }
            ClipVert tri[3] = {make_cv(v0), make_cv(v1), make_cv(v2)};
            submit_clip_tri(tri);
        }
    } else if (prim == GU_TRIANGLE_FAN && count >= 3) {
        Vertex v0;
        decodeVertex(raw, vtype, &v0);
        ClipVert c0 = make_cv(v0);
        for (int i = 1; i < count - 1; i++) {
            Vertex v1, v2;
            decodeVertex(raw + i * stride, vtype, &v1);
            decodeVertex(raw + (i + 1) * stride, vtype, &v2);
            ClipVert tri[3] = {c0, make_cv(v1), make_cv(v2)};
            submit_clip_tri(tri);
        }
    } else if (prim == GU_LINES) {
        for (int i = 0; i < count - 1; i += 2) {
            Vertex v0, v1;
            decodeVertex(raw + i * stride, vtype, &v0);
            decodeVertex(raw + (i + 1) * stride, vtype, &v1);
            ClipVert c0 = make_cv(v0), c1 = make_cv(v1);
            if (c0.cw < PS2_NEAR_CLIP_W && c1.cw < PS2_NEAR_CLIP_W) continue;
            float x0, y0, x1, y1; float q0, q1; int z0, z1;
            project_cv(c0, scrW, scrH, x0, y0, z0, q0);
            project_cv(c1, scrW, scrH, x1, y1, z1, q1);
            uint8_t r = (uint8_t)(v0.color & 0xFF), g = (uint8_t)((v0.color >> 8) & 0xFF), b = (uint8_t)((v0.color >> 16) & 0xFF), a = (uint8_t)((v0.color >> 24) & 0xFF);
            uint64_t col = GS_SETREG_RGBAQ(r, g, b, (uint8_t)(a >> 1), 0);
            gsKit_prim_line_3d(s_gsGlobal, x0, y0, z0, x1, y1, z1, col);
        }
    }

    // Vaciar el lote de triangulos texturizados acumulado por esta llamada.
    flush_tex_batch();
#endif
}
