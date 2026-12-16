#include "ps2_vu1_terrain.h"

#if defined(PLATFORM_PS2) || defined(__PS2__)

#include "world/level/chunk/chunk.h"
#include "platform/render_ps2/Ps2ClipGuard.h"

#include <kernel.h>
#include <dma.h>
#include <dma_tags.h>
#include <gif_tags.h>
#include <gs_psm.h>
#include <gs_gp.h>
#include <draw_tests.h>
#include <ee_regs.h>
#include <malloc.h>
#include <string.h>
#include <stdint.h>

extern "C" {
extern unsigned char mcpeVu1Terrain_CodeStart[] __attribute__((section(".vudata")));
extern unsigned char mcpeVu1Terrain_FastEntry[] __attribute__((section(".vudata")));
extern unsigned char mcpeVu1Terrain_ClipEntry[] __attribute__((section(".vudata")));
extern unsigned char mcpeVu1Terrain_CodeEnd[]   __attribute__((section(".vudata")));
}

namespace {

const int kQueueQwords     = 65536;
const int kPingPongBase[2] = { 86, 550 };
const int kMaxBatchVerts   = 60; /* FastEntry: 20 tris */
const int kMaxClipVerts    = 12; /* ClipEntry: 4 tris -> <= 84 out verts */

static inline u32 f2u(float f) {
    u32 u;
    memcpy(&u, &f, sizeof(u));
    return u;
}

static inline u32 vifNop(void)                { return 0x00000000u; }
static inline u32 vifStcycl(u32 cl, u32 wl) { return 0x01000000u | ((wl & 0xFFu) << 8) | (cl & 0xFFu); }
static inline u32 vifItop(u32 addr)         { return 0x04000000u | (addr & 0x3FFu); }
static inline u32 vifFlush(void)            { return 0x11000000u; }
static inline u32 vifFlusha(void)           { return 0x13000000u; }
static inline u32 vifMscal(u32 addr)        { return 0x14000000u | (addr & 0xFFFFu); }
static inline u32 vifDirect(u32 qwords)     { return 0x50000000u | (qwords & 0xFFFFu); }
static inline u32 vifMpg(u32 num, u32 addr) { return 0x4A000000u | ((num & 0xFFu) << 16) | (addr & 0xFFFFu); }
static inline u32 vifUnpack(u32 vnvl, u32 num, u32 addr, bool usn) {
    return 0x60000000u | ((vnvl & 0xFu) << 24) | ((num & 0xFFu) << 16) | (usn ? 0x4000u : 0u) | (addr & 0x3FFu);
}

static qword_t s_pages[2][kQueueQwords] __attribute__((aligned(64)));
static int      s_writePage = 0;
static qword_t* s_q         = nullptr;
static qword_t* s_pageEnd   = nullptr;
static int      s_ppIdx     = 0;
static bool     s_inited    = false;
static bool     s_vu1Disabled = false;
static bool     s_frameOpen = false;
static bool     s_dmaInFlight = false;

static u32 s_fastEntryAddr = 0;
static u32 s_clipEntryAddr = 0;

static float          s_lastMvp[16];
static bool           s_hasMvp = false;
static const GSTEXTURE* s_lastTex = nullptr;
static int              s_lastMipCount = 0;
static bool             s_lastAlphaTest = false;
static bool             s_lastAlphaBlend = false;
static float            s_lastFogNear = 20.0f;
static float            s_lastFogFar  = 40.0f;
static u32              s_lastFogColor = 0;
static bool             s_hasPass = false;

static qword_t* ucabPtr(qword_t* p) {
    return (qword_t*)((uintptr_t)p | 0x30000000u);
}

static void resetPage(int idx) {
    s_q       = ucabPtr(&s_pages[idx][0]);
    s_pageEnd = ucabPtr(&s_pages[idx][kQueueQwords - 64]);
}

static void emitDmaCnt(qword_t* tag, int qwc, u32 vif0, u32 vif1) {
    tag->dw[0] = (u64)(qwc & 0xFFFF) | (1ULL << 28);
    tag->sw[2] = vif0;
    tag->sw[3] = vif1;
}

static void emitDmaRef(qword_t* tag, const void* addr, int qwc, u32 vif0, u32 vif1) {
    u32 phys = (u32)((uintptr_t)addr & 0x1FFFFFFFu);
    tag->dw[0] = (u64)(qwc & 0xFFFF) | (3ULL << 28) | ((u64)phys << 32);
    tag->sw[2] = vif0;
    tag->sw[3] = vif1;
}

static void emitDmaEnd(qword_t* tag) {
    tag->dw[0] = (7ULL << 28);
    tag->sw[2] = vifFlusha();
    tag->sw[3] = vifNop();
}

static inline u32 eeCount(void) {
    u32 c;
    __asm__ __volatile__("mfc0 %0, $9" : "=r"(c));
    return c;
}

static void recoverVu1Stall(void) {
    *R_EE_D1_CHCR    = 0;
    *R_EE_VIF1_FBRST = 0x02;
    *R_EE_VIF1_FBRST = 0x01;
    *R_EE_VIF1_ERR   = 0;
    *R_EE_GIF_CTRL   = 0x01;
    *R_EE_D_STAT     = 0x02;
    __asm__ __volatile__("sync.l; sync.p" ::: "memory");
    dma_channel_initialize(DMA_CHANNEL_VIF1, nullptr, 0);
    s_vu1Disabled = true;
    s_dmaInFlight = false;
}

static void waitVif1Dma(void) {
    if (!s_dmaInFlight) return;
    const u32 maxWait = 294912u * 300u;
    u32 start = eeCount();
    for (u32 iter = 0; (*R_EE_D1_CHCR & 0x100u) != 0u; ++iter) {
        if ((eeCount() - start) > maxWait || iter > 20000000u) {
            recoverVu1Stall();
            break;
        }
    }
    s_dmaInFlight = false;
}

static void startVif1Chain(const void* chainAddr) {
    *R_EE_D1_QWC  = 0;
    *R_EE_D1_TADR = (u32)((uintptr_t)chainAddr & 0x1FFFFFFFu);
    __asm__ __volatile__("sync.l" ::: "memory");
    *R_EE_D1_CHCR = 0x145u;
    s_dmaInFlight = true;
}

static void uploadMicroprogram(void) {
    u8* codeStart = mcpeVu1Terrain_CodeStart;
    u8* codeEnd   = mcpeVu1Terrain_CodeEnd;
    int totalBytes  = (int)(codeEnd - codeStart);
    int totalDwords = (totalBytes + 7) / 8;

    s_fastEntryAddr = (u32)((mcpeVu1Terrain_FastEntry - codeStart) / 8);
    s_clipEntryAddr = (u32)((mcpeVu1Terrain_ClipEntry - codeStart) / 8);

    int offset = 0;
    int vuAddr = 0;
    while (offset < totalDwords) {
        int chunk = totalDwords - offset;
        if (chunk > 254) chunk = 254;
        int qwc = (chunk + 1) / 2;

        resetPage(0);
        emitDmaRef(s_q++, codeStart + offset * 8, qwc, vifNop(), vifMpg((u32)(chunk & 0xFF), (u32)vuAddr));
        emitDmaEnd(s_q++);
        startVif1Chain(&s_pages[0][0]);
        waitVif1Dma();

        offset += chunk;
        vuAddr += chunk;
    }
}

/* ---- SoA conversion cache keyed by (vertices, count) ---- */
struct SoaCacheSlot {
    const void* src;
    int         count;
    s16*        pos;
    s16*        uv;
    u8*         col;
    float       minX, minY, minZ;
    float       maxX, maxY, maxZ;
    u32         lastUsed;
    bool        used;
};

const int kMaxSoaSlots = 2048;
static SoaCacheSlot s_soaSlots[kMaxSoaSlots];
static u32          s_useTick = 0;
static u32          s_frameStartTick = 0;

static void freeSoaSlot(SoaCacheSlot* s) {
    if (s->pos) { free(s->pos); s->pos = nullptr; }
    if (s->uv)  { free(s->uv);  s->uv  = nullptr; }
    if (s->col) { free(s->col); s->col = nullptr; }
    s->src   = nullptr;
    s->count = 0;
    s->used  = false;
}

static const SoaCacheSlot* getOrBuildSoa(const DrawVertex* verts, int count) {
    ++s_useTick;
    int freeIdx = -1;
    int lruIdx  = 0;
    u32 lruTick = 0xFFFFFFFFu;

    for (int i = 0; i < kMaxSoaSlots; ++i) {
        SoaCacheSlot* s = &s_soaSlots[i];
        if (s->used && s->src == verts && s->count == count) {
            s->lastUsed = s_useTick;
            return s;
        }
        if (!s->used && freeIdx < 0) freeIdx = i;
        if (s->used && s->lastUsed < lruTick) {
            lruTick = s->lastUsed;
            lruIdx  = i;
        }
    }

    int idx = (freeIdx >= 0) ? freeIdx : lruIdx;
    SoaCacheSlot* slot = &s_soaSlots[idx];
    if (slot->used) {
        if (s_frameOpen && slot->lastUsed + 1 >= s_frameStartTick) {
            ps2Vu1TerrainFlush();
        } else {
            waitVif1Dma();
        }
        freeSoaSlot(slot);
    }

    int allocVerts = (count + 3) & ~3;
    slot->pos = (s16*)memalign(16, (size_t)allocVerts * 4 * sizeof(s16));
    slot->uv  = (s16*)memalign(16, (size_t)allocVerts * 2 * sizeof(s16));
    slot->col = (u8*) memalign(16, (size_t)allocVerts * 4 * sizeof(u8));
    if (!slot->pos || !slot->uv || !slot->col) {
        freeSoaSlot(slot);
        return nullptr;
    }

    s16 minX = 32767, minY = 32767, minZ = 32767;
    s16 maxX = -32768, maxY = -32768, maxZ = -32768;

    for (int i = 0; i < count; ++i) {
        const DrawVertex& dv = verts[i];
        slot->pos[i * 4 + 0] = dv.x;
        slot->pos[i * 4 + 1] = dv.y;
        slot->pos[i * 4 + 2] = dv.z;
        slot->pos[i * 4 + 3] = 0;

        if (dv.x < minX) minX = dv.x;
        if (dv.x > maxX) maxX = dv.x;
        if (dv.y < minY) minY = dv.y;
        if (dv.y > maxY) maxY = dv.y;
        if (dv.z < minZ) minZ = dv.z;
        if (dv.z > maxZ) maxZ = dv.z;

        slot->uv[i * 2 + 0] = dv.u;
        slot->uv[i * 2 + 1] = dv.v;

        u32 c = dv.color;
        u8 r = (u8)(c & 0xFFu);
        u8 g = (u8)((c >> 8) & 0xFFu);
        u8 b = (u8)((c >> 16) & 0xFFu);
        u8 a = (u8)((c >> 24) & 0xFFu);
        slot->col[i * 4 + 0] = PS2_TEXCOL(r);
        slot->col[i * 4 + 1] = PS2_TEXCOL(g);
        slot->col[i * 4 + 2] = PS2_TEXCOL(b);
        slot->col[i * 4 + 3] = (u8)(a >> 1);
    }

    SyncDCache(slot->pos, slot->pos + (size_t)count * 4);
    SyncDCache(slot->uv,  slot->uv  + (size_t)count * 2);
    SyncDCache(slot->col, slot->col + (size_t)count * 4);

    slot->minX = (float)minX / 32768.0f;
    slot->minY = (float)minY / 32768.0f;
    slot->minZ = (float)minZ / 32768.0f;
    slot->maxX = (float)maxX / 32768.0f;
    slot->maxY = (float)maxY / 32768.0f;
    slot->maxZ = (float)maxZ / 32768.0f;
    slot->src      = verts;
    slot->count    = count;
    slot->lastUsed = s_useTick;
    slot->used     = true;
    return slot;
}

static bool aabbSafeForFast(const float* m, const SoaCacheSlot* s) {
    for (int c = 0; c < 8; ++c) {
        float x = (c & 1) ? s->maxX : s->minX;
        float y = (c & 2) ? s->maxY : s->minY;
        float z = (c & 4) ? s->maxZ : s->minZ;
        float cx = m[0] * x + m[4] * y + m[8]  * z + m[12];
        float cy = m[1] * x + m[5] * y + m[9]  * z + m[13];
        float cz = m[2] * x + m[6] * y + m[10] * z + m[14];
        float cw = m[3] * x + m[7] * y + m[11] * z + m[15];
        if (cw < 0.05f) return false;
        if (cz + cw < 0.0f) return false;
        if (cx >  1.35f * cw || cx < -1.35f * cw) return false;
        if (cy >  1.35f * cw || cy < -1.35f * cw) return false;
    }
    return true;
}

static int ilog2(int v) {
    int l = 0;
    while ((1 << l) < v && l < 10) ++l;
    return l;
}

static void emitStaticContext(GSGLOBAL* gs, float fogNear, float fogFar) {
    /* Wait for any prior VU1 microprogram before updating static context 4..14 */
    emitDmaCnt(s_q++, 0, vifFlush(), vifNop());
    /* Upload static context qwords 4..14 (MVP 0..3 uploaded separately) */
    emitDmaCnt(s_q++, 11, vifStcycl(4, 4), vifUnpack(0x0C /* V4_32 */, 11, 4, false));

    /* 4: Screen scale */
    float sx = (float)gs->Width * 0.5f;
    float sy = -(float)gs->Height * 0.5f;
    float sz = -32767.0f;
    s_q->sw[0] = f2u(sx); s_q->sw[1] = f2u(sy); s_q->sw[2] = f2u(sz); s_q->sw[3] = 0;
    s_q++;

    /* 5: Screen offset (aligned with gsKit OffsetX / OffsetY) */
    float ox = (float)gs->OffsetX / 16.0f + (float)gs->Width * 0.5f;
    float oy = (float)gs->OffsetY / 16.0f + (float)gs->Height * 0.5f;
    s_q->sw[0] = f2u(ox); s_q->sw[1] = f2u(oy); s_q->sw[2] = f2u(32768.0f); s_q->sw[3] = 0;
    s_q++;

    /* 6: Decode (posScale = 1/32768, uvScale = 1/32767) & Fog */
    if (fogFar <= fogNear + 0.5f) fogFar = fogNear + 0.5f;
    const float fogDenom = fogFar - fogNear;
    s_q->sw[0] = f2u(1.0f / 32768.0f);
    s_q->sw[1] = f2u(1.0f / 32767.0f);
    s_q->sw[2] = f2u(-255.0f / fogDenom);
    s_q->sw[3] = f2u(255.0f * fogFar / fogDenom);
    s_q++;
    s_lastFogNear = fogNear;
    s_lastFogFar  = fogFar;

    /* 7: Clamps (16-bit Z max 65535.0f) */
    s_q->sw[0] = f2u(0.0f); s_q->sw[1] = f2u(4095.9375f); s_q->sw[2] = f2u(65535.0f); s_q->sw[3] = f2u(255.0f);
    s_q++;

    /* 8: GIF A+D tag (NLOOP=1, REGS=0xE) */
    s_q->dw[0] = GIF_SET_TAG(1, 0, 0, 0, GIF_FLG_PACKED, 1);
    s_q->dw[1] = GIF_REG_AD;
    s_q++;

    /* 9..14: 6 Clip planes */
    const float gx = 1.4f;
    const float gy = 1.4f;
    const float planes[6][4] = {
        {  0.0f,  0.0f,  1.0f, 1.0f },
        {  0.0f,  0.0f,  0.0f, 1.0f },
        { -1.0f,  0.0f,  0.0f, gx   },
        {  1.0f,  0.0f,  0.0f, gx   },
        {  0.0f, -1.0f,  0.0f, gy   },
        {  0.0f,  1.0f,  0.0f, gy   }
    };
    for (int p = 0; p < 6; ++p) {
        s_q->sw[0] = f2u(planes[p][0]);
        s_q->sw[1] = f2u(planes[p][1]);
        s_q->sw[2] = f2u(planes[p][2]);
        s_q->sw[3] = f2u(planes[p][3]);
        s_q++;
    }
}

static void emitMvp(const float* m) {
    emitDmaCnt(s_q++, 4, vifFlush(), vifUnpack(0x0C /* V4_32 */, 4, 0, false));
    for (int c = 0; c < 4; ++c) {
        s_q->sw[0] = f2u(m[c * 4 + 0]);
        s_q->sw[1] = f2u(m[c * 4 + 1]);
        s_q->sw[2] = f2u(m[c * 4 + 2]);
        s_q->sw[3] = f2u(m[c * 4 + 3]);
        s_q++;
    }
    memcpy(s_lastMvp, m, 16 * sizeof(float));
    s_hasMvp = true;
}

static void emitPassState(GSGLOBAL* gs, GSTEXTURE* tex, const uint32_t* mipVram, int mipCount, bool alphaTest, bool alphaBlend, uint32_t fogColor) {
    const int nRegs = (mipCount > 0) ? 8 : 7;
    emitDmaCnt(s_q++, 1 + nRegs, vifFlusha(), vifDirect(1 + nRegs));
    PACK_GIFTAG(s_q, GIF_SET_TAG(nRegs, 1, 0, 0, GIF_FLG_PACKED, 1), GIF_REG_AD);
    s_q++;

    int tbw = (tex->Width + 63) / 64;
    if (tbw < 1) tbw = 1;
    bool hasClut = (tex->PSM == GS_PSM_T8 || tex->PSM == GS_PSM_T4) && tex->VramClut != 0;
    s_q->dw[0] = GS_SET_TEX0(tex->Vram / 256, tbw, tex->PSM,
                             ilog2(tex->Width), ilog2(tex->Height), 1, 0,
                             hasClut ? (tex->VramClut / 256) : 0,
                             hasClut ? tex->ClutPSM : 0, 0, 0, hasClut ? 1 : 0);
    s_q->dw[1] = GS_REG_TEX0_1;
    s_q++;

    if (mipCount > 0 && mipVram) {
        int mw0 = tex->Width / 2;
        int mh0 = tex->Height / 2;
        int tbw0 = (mw0 + 63) / 64; if (tbw0 < 1) tbw0 = 1;
        int mw1 = mw0 / 2;
        int tbw1 = (mw1 + 63) / 64; if (tbw1 < 1) tbw1 = 1;
        (void)mh0;

        s_q->dw[0] = GS_SET_TEX1(1, 0, 0, 0 /* NEAREST */, 0, 0, 0);
        s_q->dw[1] = GS_REG_TEX1_1;
        s_q++;

        s_q->dw[0] = GS_SET_MIPTBP1(
            mipVram[0] ? (mipVram[0] / 256) : 0, tbw0,
            (mipCount > 1 && mipVram[1]) ? (mipVram[1] / 256) : 0, tbw1,
            0, 0);
        s_q->dw[1] = GS_REG_MIPTBP1_1;
        s_q++;
    } else {
        s_q->dw[0] = GS_SET_TEX1(1, 0, 0, 0 /* NEAREST */, 0, 0, 0);
        s_q->dw[1] = GS_REG_TEX1_1;
        s_q++;
    }

    s_q->dw[0] = GS_SET_TEXA(0x00, 1, 0x80);
    s_q->dw[1] = GS_REG_TEXA;
    s_q++;

    s_q->dw[0] = GS_SET_TEST(alphaTest ? 1 : 0, ATEST_METHOD_GREATER, 0x20,
                             ATEST_KEEP_FRAMEBUFFER, 0, 0, 1, ZTEST_METHOD_GREATER_EQUAL);
    s_q->dw[1] = GS_REG_TEST_1;
    s_q++;

    s_q->dw[0] = alphaBlend ? GS_SET_ALPHA(0, 1, 0, 1, 0) : GS_SET_ALPHA(0, 0, 0, 0, 0x80);
    s_q->dw[1] = GS_REG_ALPHA_1;
    s_q++;

    u8 fr = (u8)(fogColor & 0xFFu);
    u8 fg = (u8)((fogColor >> 8) & 0xFFu);
    u8 fb = (u8)((fogColor >> 16) & 0xFFu);
    s_q->dw[0] = GS_SET_FOGCOL(fr, fg, fb);
    s_q->dw[1] = GS_REG_FOGCOL;
    s_q++;

    s_q->dw[0] = GS_SET_SCISSOR(0, gs->Width - 1, 0, gs->Height - 1);
    s_q->dw[1] = GS_REG_SCISSOR_1;
    s_q++;

    s_lastTex        = tex;
    s_lastMipCount   = mipCount;
    s_lastAlphaTest  = alphaTest;
    s_lastAlphaBlend = alphaBlend;
    s_lastFogColor   = fogColor;
    s_hasPass        = true;
}

static void flushMidFrame(GSGLOBAL* gs, GSTEXTURE* tex, const uint32_t* mipVram, int mipCount, bool alphaTest, bool alphaBlend, float fogNear, float fogFar, uint32_t fogColor, const float* mvp) {
    emitDmaEnd(s_q++);
    startVif1Chain(&s_pages[s_writePage][0]);
    waitVif1Dma();
    s_writePage ^= 1;
    s_ppIdx = 0;
    resetPage(s_writePage);
    emitStaticContext(gs, fogNear, fogFar);
    emitMvp(mvp);
    emitPassState(gs, tex, mipVram, mipCount, alphaTest, alphaBlend, fogColor);
}

} /* namespace */

void ps2Vu1TerrainInit(void) {
    if (s_inited) return;
    dma_channel_initialize(DMA_CHANNEL_VIF1, nullptr, 0);
    s_vu1Disabled = false;
    s_dmaInFlight = false;
    uploadMicroprogram();
    s_writePage = 0;
    s_ppIdx = 0;
    resetPage(0);
    memset(s_soaSlots, 0, sizeof(s_soaSlots));
    s_inited = true;
}

void ps2Vu1TerrainShutdown(void) {
    if (!s_inited) return;
    waitVif1Dma();
    for (int i = 0; i < kMaxSoaSlots; ++i) {
        if (s_soaSlots[i].used) freeSoaSlot(&s_soaSlots[i]);
    }
    s_inited = false;
}

void ps2Vu1TerrainInvalidate(const void* vertices) {
    if (!vertices) return;
    for (int i = 0; i < kMaxSoaSlots; ++i) {
        if (s_soaSlots[i].used && s_soaSlots[i].src == vertices) {
            freeSoaSlot(&s_soaSlots[i]);
            break;
        }
    }
}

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
                       const DrawVertex* vertices) {
    if (!gsGlobal || !gsTex || !mvp16 || !vertices || count <= 0) return false;
    if (!s_inited) ps2Vu1TerrainInit();
    if (s_vu1Disabled) return false;

    const SoaCacheSlot* slot = getOrBuildSoa(vertices, count);
    if (!slot) return false;

    if (!s_frameOpen) {
        /* Drain gsKit Os_Queue before Path1 takes over GS */
        gsKit_queue_exec(gsGlobal);
        gsKit_queue_reset(gsGlobal->Os_Queue);
        waitVif1Dma();
        s_frameStartTick = s_useTick;
        s_writePage ^= 1;
        s_ppIdx = 0;
        resetPage(s_writePage);
        emitStaticContext(gsGlobal, fogNear, fogFar);
        s_hasMvp  = false;
        s_hasPass = false;
        s_frameOpen = true;
    }

    if (fogNear != s_lastFogNear || fogFar != s_lastFogFar) {
        if (s_q + 32 >= s_pageEnd) flushMidFrame(gsGlobal, gsTex, mipVram, mipCount, alphaTest, alphaBlend, fogNear, fogFar, fogColor, mvp16);
        else emitStaticContext(gsGlobal, fogNear, fogFar);
    }

    if (!s_hasMvp || memcmp(s_lastMvp, mvp16, 16 * sizeof(float)) != 0) {
        if (s_q + 32 >= s_pageEnd) flushMidFrame(gsGlobal, gsTex, mipVram, mipCount, alphaTest, alphaBlend, fogNear, fogFar, fogColor, mvp16);
        else emitMvp(mvp16);
    }

    if (!s_hasPass || s_lastTex != gsTex || s_lastMipCount != mipCount || s_lastAlphaTest != alphaTest || s_lastAlphaBlend != alphaBlend || s_lastFogColor != fogColor) {
        if (s_q + 32 >= s_pageEnd) flushMidFrame(gsGlobal, gsTex, mipVram, mipCount, alphaTest, alphaBlend, fogNear, fogFar, fogColor, mvp16);
        else emitPassState(gsGlobal, gsTex, mipVram, mipCount, alphaTest, alphaBlend, fogColor);
    }

    bool needsClip = true;
    int start = 0;
    while (start < count) {
        if (s_q + 24 >= s_pageEnd) flushMidFrame(gsGlobal, gsTex, mipVram, mipCount, alphaTest, alphaBlend, fogNear, fogFar, fogColor, mvp16);
        if (s_vu1Disabled) return false;

        int maxVerts = needsClip ? kMaxClipVerts : kMaxBatchVerts;
        int n = count - start;
        if (n > maxVerts) n = maxVerts;
        n = (n / 3) * 3;
        if (n <= 0) break;

        int posQwc  = (n * 8 + 15) / 16;
        int uvQwc   = (n * 4 + 15) / 16;
        int colQwc  = (n * 4 + 15) / 16;
        int posPadN = posQwc * 2;
        int uvPadN  = uvQwc  * 4;
        int colPadN = colQwc * 4;

        int base   = kPingPongBase[s_ppIdx];
        int posOff = 8;
        int uvOff  = posOff + posPadN;
        int colOff = uvOff  + uvPadN;
        int outOff = colOff + colPadN;

        emitDmaCnt(s_q++, 5, vifItop((u32)base), vifUnpack(0x0C /* V4_32 */, 5, (u32)base, false));

        s_q->sw[0] = (u32)n;
        s_q->sw[1] = (u32)posOff;
        s_q->sw[2] = (u32)uvOff;
        s_q->sw[3] = (u32)colOff;
        s_q++;

        s_q->sw[0] = (u32)outOff;
        s_q->sw[1] = 0; s_q->sw[2] = 0; s_q->sw[3] = 0;
        s_q++;

        s_q->sw[0] = 0; s_q->sw[1] = 0; s_q->sw[2] = 0; s_q->sw[3] = 0;
        s_q++;

        u64 prim = GS_SET_PRIM(GS_PRIM_TRIANGLE, 1, 1, 1, alphaBlend ? 1 : 0, 0, 0, 0, 0);
        s_q->dw[0] = GIF_SET_TAG(n, 1, 1, prim, GIF_FLG_PACKED, 3);
        s_q->dw[1] = (GIF_REG_ST) | (GIF_REG_RGBAQ << 4) | (GIF_REG_XYZF2 << 8);
        s_q++;

        /* CLAMP_1 A+D payload: CLAMP (0,0,0,0,0,0) = REPEAT (UVs already inset) */
        s_q->dw[0] = GS_SET_CLAMP(0, 0, 0, 0, 0, 0);
        s_q->dw[1] = GS_REG_CLAMP_1;
        s_q++;

        emitDmaRef(s_q++, slot->pos + start * 4, posQwc,
                   vifNop(), vifUnpack(0x0D /* V4_16 */, (u32)posPadN, (u32)(base + posOff), false));
        emitDmaRef(s_q++, slot->uv + start * 2, uvQwc,
                   vifNop(), vifUnpack(0x05 /* V2_16 */, (u32)uvPadN, (u32)(base + uvOff), false));
        emitDmaRef(s_q++, slot->col + start * 4, colQwc,
                   vifNop(), vifUnpack(0x0E /* V4_8 */, (u32)colPadN, (u32)(base + colOff), true));

        u32 entry = needsClip ? s_clipEntryAddr : s_fastEntryAddr;
        emitDmaCnt(s_q++, 0, vifNop(), vifMscal(entry));

        s_ppIdx ^= 1;
        start += n;
    }

    return true;
}

void ps2Vu1TerrainFlush(void) {
    if (!s_inited || !s_frameOpen) return;
    if (!s_vu1Disabled) {
        emitDmaEnd(s_q++);
        startVif1Chain(&s_pages[s_writePage][0]);
        waitVif1Dma();
        for (u32 iter = 0; (*R_EE_VIF1_STAT & 0x1F000004u) != 0u && iter < 1000000u; ++iter) {
        }
    }
    s_frameOpen = false;
    s_hasMvp    = false;
    s_hasPass   = false;
}

#else

void ps2Vu1TerrainInit(void) {}
void ps2Vu1TerrainShutdown(void) {}
void ps2Vu1TerrainInvalidate(const void*) {}

#endif
