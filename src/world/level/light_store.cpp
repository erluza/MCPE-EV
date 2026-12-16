
#include "world/level/world.h"

#include <stdlib.h>
#include <string.h>

static const int LIGHT_PLANES = 2 * (WORLD_CHUNKS_X * WORLD_CHUNKS_Z) * WORLD_H;

bool lightAlloc(World* w) {
    memset(w->lightPool, 0, sizeof(w->lightPool));
    w->lightBlocksUsed   = 0;
    w->lightPagesUsed    = 0;
    w->lightPagesAlloced = 0;
    w->lightFreeHead     = LP_ALL0;
    w->lightOomDrops     = 0;

    w->lightIdx = (unsigned short*)malloc((size_t)LIGHT_PLANES * sizeof(unsigned short));
    if (!w->lightIdx) return false;

    for (int i = 0; i < LIGHT_PLANES; i++) w->lightIdx[i] = LP_ALL0;
    return true;
}

void lightFree(World* w) {
    for (int i = 0; i < w->lightBlocksUsed; i++)
        if (w->lightPool[i]) { free(w->lightPool[i]); w->lightPool[i] = 0; }
    w->lightBlocksUsed   = 0;
    w->lightPagesUsed    = 0;
    w->lightPagesAlloced = 0;
    w->lightFreeHead     = LP_ALL0;
    if (w->lightIdx) { free(w->lightIdx); w->lightIdx = 0; }
}

void lightClearAll(World* w) {
    for (int i = 0; i < LIGHT_PLANES; i++) w->lightIdx[i] = LP_ALL0;
    w->lightPagesUsed    = 0;
    w->lightPagesAlloced = 0;
    w->lightFreeHead     = LP_ALL0;
}

static unsigned int lightPagePromoteOpts(World* w, int idxSlot, unsigned char prefill, bool clearPage) {
    unsigned int id;

    if (w->lightFreeHead != LP_ALL0) {

        id = w->lightFreeHead;
        unsigned char* p = lightPage(w, id);
        w->lightFreeHead = (unsigned short)(p[0] | (p[1] << 8));
    } else {
        int blk = w->lightPagesAlloced >> 8;
        if (blk >= LP_MAX_BLKS) { w->lightOomDrops++; return LP_ALL0; }
        if (blk >= w->lightBlocksUsed) {
            unsigned char* nb = (unsigned char*)malloc(LP_BLK_PAGES * LP_PAGE);
            if (!nb) { w->lightOomDrops++; return LP_ALL0; }
            w->lightPool[blk] = nb;
            w->lightBlocksUsed = blk + 1;
        }
        id = (unsigned int)w->lightPagesAlloced++;
    }

    if (clearPage) memset(lightPage(w, id), prefill, LP_PAGE);
    w->lightIdx[idxSlot] = (unsigned short)id;
    w->lightPagesUsed++;
    return id;
}

unsigned int lightPagePromote(World* w, int idxSlot, unsigned char prefill) {
    return lightPagePromoteOpts(w, idxSlot, prefill, true);
}

static void lightPageFree(World* w, unsigned int id) {
    unsigned char* p = lightPage(w, id);
    p[0] = (unsigned char)(w->lightFreeHead & 0xFF);
    p[1] = (unsigned char)(w->lightFreeHead >> 8);
    w->lightFreeHead = (unsigned short)id;
    w->lightPagesUsed--;
}

void lightSlotRelease(World* w, int slotIdx) {
    int slot0 = (slotIdx << 7) << 1;
    for (int i = 0; i < 2 * WORLD_H; i++) {
        unsigned int id = w->lightIdx[slot0 + i];
        if (id < LP_SENT) lightPageFree(w, id);
        w->lightIdx[slot0 + i] = LP_ALL0;
    }
}

void lightChunkClearBlock(World* w, int cx, int cz) {
    int slot0 = lightPlaneSlot0(w, 1, cx, cz);
    for (int y = 0; y < WORLD_H; y++) {
        int slot = slot0 + y * 2;
        unsigned int id = w->lightIdx[slot];
        if (id < LP_SENT) lightPageFree(w, id);
        w->lightIdx[slot] = LP_ALL0;
    }
}

void lightInitSkyChunk(World* w, int cx, int cz) {
            int hmin = WORLD_H, hmax = 0;
            for (int lx = 0; lx < 16; lx++)
                for (int lz = 0; lz < 16; lz++) {
                    int hy = w->heightmap[worldColumn(w, cx * 16 + lx, cz * 16 + lz)];
                    if (hy < hmin) hmin = hy;
                    if (hy > hmax) hmax = hy;
                }
            int slot0 = lightPlaneSlot0(w, 0, cx, cz);
            for (int y = 0; y < WORLD_H; y++) {
                int slot = slot0 + y * 2;

                unsigned int old = w->lightIdx[slot];
                if (old < LP_SENT) { w->lightIdx[slot] = LP_ALL0; lightPageFree(w, old); }
                if (y < hmin)  { w->lightIdx[slot] = LP_ALL0;  continue; }
                if (y >= hmax) { w->lightIdx[slot] = LP_ALL15; continue; }
                unsigned int id = lightPagePromote(w, slot, 0x00);
                if (id >= LP_SENT) continue;
                unsigned char* p = lightPage(w, id);
                for (int lx = 0; lx < 16; lx++)
                    for (int lz = 0; lz < 16; lz++) {
                        if (y < w->heightmap[worldColumn(w, cx * 16 + lx, cz * 16 + lz)]) continue;
                        int pi = (lx << 4) | lz;
                        p[pi >> 1] |= (unsigned char)(0x0F << ((pi & 1) * 4));
                    }
            }
}

void lightInitSkyFromHeightmap(World* w) {
    for (int cx = 0; cx < WORLD_CHUNKS_X; cx++) {
        for (int cz = 0; cz < WORLD_CHUNKS_Z; cz++) {
            int hmin = WORLD_H, hmax = 0;
            for (int lx = 0; lx < 16; lx++)
                for (int lz = 0; lz < 16; lz++) {
                    int hy = w->heightmap[worldColumn(w, cx * 16 + lx, cz * 16 + lz)];
                    if (hy < hmin) hmin = hy;
                    if (hy > hmax) hmax = hy;
                }
            int slot0 = lightPlaneSlot0(w, 0, cx, cz);
            for (int y = 0; y < WORLD_H; y++) {
                int slot = slot0 + y * 2;
                if (y < hmin)       { w->lightIdx[slot] = LP_ALL0;  continue; }
                if (y >= hmax)      { w->lightIdx[slot] = LP_ALL15; continue; }
                unsigned int id = lightPagePromote(w, slot, 0x00);
                if (id >= LP_SENT) continue;
                unsigned char* p = lightPage(w, id);
                for (int lx = 0; lx < 16; lx++)
                    for (int lz = 0; lz < 16; lz++) {
                        if (y < w->heightmap[worldColumn(w, cx * 16 + lx, cz * 16 + lz)]) continue;
                        int pi = (lx << 4) | lz;
                        p[pi >> 1] |= (unsigned char)(0x0F << ((pi & 1) * 4));
                    }
            }
        }
    }
}

static void loadLayerPlanes(World* w, int layer, int cx, int cz, const unsigned char* nib) {
    int slot0 = lightPlaneSlot0(w, layer, cx, cz);
    // Nibbles are stored column-major: each (lx,lz) column is 64 contiguous
    // bytes (128 y nibbles). Classify each y plane once, then fill only the
    // non-uniform planes.
    unsigned char state[WORLD_H]; // 1 = all 0, 2 = all 15, 3 = mixed
    for (int y = 0; y < WORLD_H; y++) {
        unsigned char b = nib[y >> 1];
        unsigned char v = (y & 1) ? (unsigned char)(b >> 4) : (unsigned char)(b & 0x0F);
        state[y] = (v == 0) ? 1 : (v == 15) ? 2 : 3;
    }
    for (int c = 1; c < 256; c++) {
        const unsigned char* col = nib + c * 64;
        for (int y = 0; y < WORLD_H; y++) {
            unsigned char st = state[y];
            if (st == 3) continue;
            unsigned char b = col[y >> 1];
            unsigned char v = (y & 1) ? (unsigned char)(b >> 4) : (unsigned char)(b & 0x0F);
            if ((st == 1 && v != 0) || (st == 2 && v != 15)) state[y] = 3;
        }
    }
    for (int y = 0; y < WORLD_H; y++) {
        int slot = slot0 + y * 2;
        if (state[y] == 1) { w->lightIdx[slot] = LP_ALL0; continue; }
        if (state[y] == 2) { w->lightIdx[slot] = LP_ALL15; continue; }
        unsigned int id = lightPagePromote(w, slot, 0x00);
        if (id >= LP_SENT) continue;
        unsigned char* p = lightPage(w, id);
        int yy = y >> 1;
        int shift = (y & 1) ? 4 : 0;
        for (int c = 0; c < 256; c++) {
            unsigned char v = (unsigned char)((nib[c * 64 + yy] >> shift) & 15);
            if (!v) continue;
            p[c >> 1] |= (unsigned char)(v << ((c & 1) * 4));
        }
    }
}static void loadPlaneLayer(World* w, int layer, int cx, int cz, const unsigned char* planes) {
    int slot0 = lightPlaneSlot0(w, layer, cx, cz);
    for (int y = 0; y < WORLD_H; y++) {
        const unsigned char* pl = planes + y * LP_PAGE;
        unsigned int orv = 0, andv = 0xFFFFFFFFu;
        for (int k = 0; k < LP_PAGE / 4; k++) {
            unsigned int v;
            memcpy(&v, pl + k * 4, 4);
            orv |= v;
            andv &= v;
        }
        int slot = slot0 + y * 2;
        if (orv == 0u) { w->lightIdx[slot] = LP_ALL0; continue; }
        if (andv == 0xFFFFFFFFu) { w->lightIdx[slot] = LP_ALL15; continue; }
        unsigned int id = lightPagePromoteOpts(w, slot, 0x00, false);
        if (id >= LP_SENT) continue;
        memcpy(lightPage(w, id), pl, LP_PAGE);
    }
}

void lightLoadChunkPlanes(World* w, int cx, int cz,
                          const unsigned char* skyPlanes, const unsigned char* blockPlanes) {
    loadPlaneLayer(w, 0, cx, cz, skyPlanes);
    loadPlaneLayer(w, 1, cx, cz, blockPlanes);
}

void lightLoadChunk(World* w, int cx, int cz,
                    const unsigned char* skyNib, const unsigned char* blockNib) {
    loadLayerPlanes(w, 0, cx, cz, skyNib);
    loadLayerPlanes(w, 1, cx, cz, blockNib);
}

static bool compactGroup(World* w, int group) {

    int slot0 = (group >> 1) * (WORLD_H * 2) + (group & 1);
    bool any = false;
    for (int y = 0; y < WORLD_H; y++) {
        int slot = slot0 + y * 2;
        unsigned int id = w->lightIdx[slot];
        if (id >= LP_SENT) continue;
        const unsigned char* p = lightPage(w, id);
        unsigned char first = p[0];
        if (first != 0x00 && first != 0xFF) continue;
        bool uniform = true;
        for (int i = 1; i < LP_PAGE; i++)
            if (p[i] != first) { uniform = false; break; }
        if (!uniform) continue;
        w->lightIdx[slot] = (first == 0xFF) ? LP_ALL15 : LP_ALL0;
        lightPageFree(w, id);
        any = true;
    }
    return any;
}

void lightCompactStep(World* w) {
    static int cursor = 0;
    compactGroup(w, cursor);
    cursor = (cursor + 1) % (WORLD_CHUNKS_X * WORLD_CHUNKS_Z * 2);
}

void lightCompactAll(World* w) {
    for (int g = 0; g < WORLD_CHUNKS_X * WORLD_CHUNKS_Z * 2; g++) compactGroup(w, g);
}

unsigned int lightBytes(const World* w) {
    return (unsigned int)LIGHT_PLANES * sizeof(unsigned short)
         + (unsigned int)w->lightBlocksUsed * (LP_BLK_PAGES * LP_PAGE);
}
