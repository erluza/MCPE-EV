
#include "world/level/world.h"

#include <stdlib.h>
#include <string.h>

unsigned int g_blockOomDrops = 0;
const unsigned char* g_edgeColumn = 0;
int g_edgeSkyFromY = 0;
const unsigned char* g_seaColumn = 0;
void (*g_onEdgeBlockChanged)(int x, int y, int z) = 0;

void blockAlloc(World* w) {

    if (!w->slotN) { worldSetWindow(w, WORLD_SLOT_BITS); worldResidentAtOrigin(w); }

    memset(w->bsec, 0, sizeof(w->bsec));
    for (int i = 0; i < BS_SECTIONS; i++) w->bsec[i].uniform = BLOCK_AIR;
    w->blockPages = 0;
    w->blockPageBytes = 0;
}

void blockFree(World* w) {
    for (int i = 0; i < BS_SECTIONS; i++)
        if (w->bsec[i].page) { free(w->bsec[i].page); w->bsec[i].page = 0; }
    blockAlloc(w);
}

void blockSlotRecycle(World* w, int slotIdx) {
    BlockSection* s0 = &w->bsec[slotIdx * N_SECTIONS];
    for (int i = 0; i < N_SECTIONS; i++) {
        BlockSection* s = &s0[i];
        s->uniform = BLOCK_AIR;
        if (!s->page) { s->palN = 0; continue; }
        memset(s->page, 0, s->palN ? BS_PAL_PAGE : BS_CELLS);

        if (s->palN) { s->pal[0] = BLOCK_AIR; s->palN = 1; }
    }
}

bool blockSectionUniform(const World* w, int x, int y, int z, unsigned char* out) {
    const BlockSection* s = &w->bsec[bsSection(w, x, y, z)];
    if (s->page) return false;
    if (out) *out = s->uniform;
    return true;
}

unsigned int blockBytes(const World* w) {
    return (unsigned int)sizeof(w->bsec) + w->blockPageBytes;
}

void blockStats(const World* w, int* uniform, int* paletted, int* raw) {
    int u = 0, p = 0, r = 0;
    for (int i = 0; i < BS_SECTIONS; i++) {
        if (!w->bsec[i].page) u++;
        else if (w->bsec[i].palN) p++;
        else r++;
    }
    *uniform = u; *paletted = p; *raw = r;
}

static bool secPageUp(World* w, BlockSection* s) {
    unsigned char* p = (unsigned char*)calloc(1, BS_PAL_PAGE);
    if (!p) { g_blockOomDrops++; return false; }
    s->pal[0] = s->uniform;
    s->palN = 1;
    s->page = p;
    w->blockPages++;
    w->blockPageBytes += BS_PAL_PAGE;
    return true;
}

static bool secRawUp(World* w, BlockSection* s) {
    unsigned char* raw = (unsigned char*)malloc(BS_CELLS);
    if (!raw) { g_blockOomDrops++; return false; }
    const unsigned char* p = s->page;
    for (int i = 0; i < BS_CELLS; i += 2) {
        unsigned char b = p[i >> 1];
        raw[i]     = s->pal[b & 0x0F];
        raw[i + 1] = s->pal[b >> 4];
    }
    free(s->page);
    s->page = raw;
    s->palN = 0;
    w->blockPageBytes += BS_CELLS - BS_PAL_PAGE;
    return true;
}

static bool secWrite(World* w, BlockSection* s, int off, unsigned char id) {
    if (!s->palN) { s->page[off] = id; return true; }
    int slot = -1;
    for (int i = 0; i < s->palN; i++) if (s->pal[i] == id) { slot = i; break; }
    if (slot < 0) {
        if (s->palN == BS_PAL_MAX) {
            if (!secRawUp(w, s)) return false;
            s->page[off] = id;
            return true;
        }
        slot = s->palN++;
        s->pal[slot] = id;
    }
    unsigned char& b = s->page[off >> 1];
    b = (off & 1) ? (unsigned char)((b & 0x0F) | (slot << 4))
                  : (unsigned char)((b & 0xF0) | slot);
    return true;
}

bool blockPut(World* w, int x, int y, int z, unsigned char id) {
    if (y < 0 || y >= WORLD_H || !worldReady(w, x, z)) return false;
    BlockSection* s = &w->bsec[bsSection(w, x, y, z)];
    if (!s->page) {

        if (id == s->uniform) return true;
        if (!secPageUp(w, s)) return false;
    }
    return secWrite(w, s, bsOffset(x, y, z), id);
}

void blockColumnGet(const World* w, int x, int z, unsigned char* out128) {
    if (!worldReady(w, x, z)) { memset(out128, BLOCK_INVISIBLE_BEDROCK, WORLD_H); return; }

    for (int y0 = 0; y0 < WORLD_H; y0 += SECTION_SY) {
        const BlockSection* s = &w->bsec[bsSection(w, x, y0, z)];
        unsigned char* dst = out128 + y0;
        if (!s->page) { memset(dst, s->uniform, SECTION_SY); continue; }
        int off0 = bsOffset(x, y0, z);
        if (!s->palN) { memcpy(dst, s->page + off0, SECTION_SY); continue; }
        const unsigned char* p = s->page + (off0 >> 1);
        for (int i = 0; i < SECTION_SY / 2; i++) {
            dst[i * 2]     = s->pal[p[i] & 0x0F];
            dst[i * 2 + 1] = s->pal[p[i] >> 4];
        }
    }
}

void blockColumnPut(World* w, int x, int z, const unsigned char* in128) {
    if (!worldReady(w, x, z)) return;

    for (int y0 = 0; y0 < WORLD_H; y0 += SECTION_SY) {
        BlockSection* s = &w->bsec[bsSection(w, x, y0, z)];
        int off0 = bsOffset(x, y0, z);
        const unsigned char* src = in128 + y0;
        if (!s->page) {
            bool same = true;
            for (int dy = 0; dy < SECTION_SY; dy++)
                if (src[dy] != s->uniform) { same = false; break; }
            if (same) continue;
            if (!secPageUp(w, s)) break;
        }
        if (!s->palN) {
            unsigned char* dst = s->page + off0;
            if (memcmp(dst, src, SECTION_SY) != 0) memcpy(dst, src, SECTION_SY);
            continue;
        }
        for (int dy = 0; dy < SECTION_SY; dy++) {
            unsigned char id = src[dy];
            int off = off0 + dy;
            unsigned char b = s->page[off >> 1];
            unsigned char cur = s->pal[(off & 1) ? (unsigned char)(b >> 4) : (unsigned char)(b & 0x0F)];
            if (cur == id) continue;
            secWrite(w, s, off, id);
            if (!s->palN) {
                if (dy + 1 < SECTION_SY)
                    memcpy(s->page + off + 1, src + dy + 1, (size_t)(SECTION_SY - dy - 1));
                break;
            }
        }
    }
}

bool blockPrepareStoneSection(World* w, BlockSection* s, unsigned char tile, int* stoneSlot, int* tileSlot) {
    if (!s->page) {
        if (s->uniform != BLOCK_STONE || tile == BLOCK_STONE) return false;
        if (!secPageUp(w, s)) return false;
        s->pal[1] = tile;
        s->palN = 2;
        *stoneSlot = 0;
        *tileSlot = 1;
        return true;
    }
    if (!s->palN) {
        *stoneSlot = -1;
        *tileSlot = -1;
        return true;
    }
    int st = -1, ti = -1;
    for (int i = 0; i < s->palN; i++) {
        if (s->pal[i] == BLOCK_STONE) st = i;
        if (s->pal[i] == tile) ti = i;
    }
    if (st < 0) return false;
    if (ti < 0) {
        if (s->palN < BS_PAL_MAX) {
            ti = s->palN++;
            s->pal[ti] = tile;
        } else {
            if (!secRawUp(w, s)) return false;
            *stoneSlot = -1;
            *tileSlot = -1;
            return true;
        }
    }
    *stoneSlot = st;
    *tileSlot = ti;
    return true;
}

static void freeSectionPage(World* w, BlockSection* s) {
    if (!s->page) return;
    free(s->page);
    s->page = 0;
    if (w->blockPages > 0) w->blockPages--;
    unsigned int bytes = s->palN ? BS_PAL_PAGE : BS_CELLS;
    if (w->blockPageBytes >= bytes) w->blockPageBytes -= bytes;
    else w->blockPageBytes = 0;
    s->palN = 0;
}

static void setSectionFromRaw(World* w, BlockSection* s, const unsigned char* raw, bool knownNonUniform) {
    unsigned char first = raw[0];
    if (!knownNonUniform) {
        uint32_t first4 = (uint32_t)first * 0x01010101u;
        bool uniform = true;
        const uint32_t* raw32 = (const uint32_t*)raw;
        for (int i = 0; i < BS_CELLS / 4; i++) {
            if (raw32[i] != first4) { uniform = false; break; }
        }
        if (uniform) {
            freeSectionPage(w, s);
            s->uniform = first;
            s->palN = 0;
            return;
        }
    }
    static unsigned char map[256];
    static bool mapInit = false;
    if (!mapInit) { memset(map, 0xFF, sizeof(map)); mapInit = true; }

    unsigned char pal[BS_PAL_MAX];
    int palN = 0;
    bool overflow = false;
    for (int i = 0; i < BS_CELLS; i++) {
        unsigned char v = raw[i];
        if (map[v] == 0xFF) {
            if (palN >= BS_PAL_MAX) { overflow = true; break; }
            map[v] = (unsigned char)palN;
            pal[palN++] = v;
        }
    }
    if (!overflow) {
        unsigned char* p = (s->page && s->palN > 0) ? s->page : NULL;
        if (!p) {
            freeSectionPage(w, s);
            p = (unsigned char*)malloc(BS_PAL_PAGE);
            if (!p) {
                for (int k = 0; k < palN; k++) map[pal[k]] = 0xFF;
                s->uniform = first; s->palN = 0; return;
            }
            w->blockPages++;
            w->blockPageBytes += BS_PAL_PAGE;
        }
        s->page = p;
        s->palN = (unsigned char)palN;
        memcpy(s->pal, pal, (size_t)palN);
        s->uniform = pal[0];
        for (int i = 0; i < BS_CELLS; i += 2) {
            p[i >> 1] = (unsigned char)(map[raw[i]] | (map[raw[i + 1]] << 4));
        }
        for (int k = 0; k < palN; k++) map[pal[k]] = 0xFF;
    } else {
        for (int k = 0; k < palN; k++) map[pal[k]] = 0xFF;
        unsigned char* p = (s->page && !s->palN) ? s->page : NULL;
        if (!p) {
            freeSectionPage(w, s);
            p = (unsigned char*)malloc(BS_CELLS);
            if (!p) { s->uniform = first; s->palN = 0; return; }
            w->blockPages++;
            w->blockPageBytes += BS_CELLS;
        }
        memcpy(p, raw, BS_CELLS);
        s->page = p;
        s->palN = 0;
        s->uniform = first;
    }
}

void blockChunkSetColumnData(World* w, int cx, int cz, const unsigned char* blocks) {
    if (!worldReady(w, cx * 16, cz * 16)) return;
    int slotIdx = worldSlotIndex(w, cx, cz);
    __attribute__((aligned(16))) unsigned char raw[BS_CELLS];
    bool aligned4 = (((uintptr_t)blocks & 3u) == 0u);
    for (int si = 0; si < N_SECTIONS; si++) {
        BlockSection* s = &w->bsec[slotIdx * N_SECTIONS + si];
        const unsigned char* base = blocks + si * SECTION_SY;
        if (aligned4) {
            unsigned char first = base[0];
            uint32_t first4 = (uint32_t)first * 0x01010101u;
            uint32_t diff = 0;
            uint32_t* dst32 = (uint32_t*)raw;
            for (int c = 0; c < 256; c++) {
                const uint32_t* s32 = (const uint32_t*)(base + c * WORLD_H);
                uint32_t w0 = s32[0], w1 = s32[1], w2 = s32[2], w3 = s32[3];
                diff |= (w0 ^ first4) | (w1 ^ first4) | (w2 ^ first4) | (w3 ^ first4);
                dst32[0] = w0;
                dst32[1] = w1;
                dst32[2] = w2;
                dst32[3] = w3;
                dst32 += 4;
            }
            if (diff == 0u) {
                freeSectionPage(w, s);
                s->uniform = first;
                s->palN = 0;
                continue;
            }
            setSectionFromRaw(w, s, raw, true);
        } else {
            unsigned char* dst = raw;
            for (int c = 0; c < 256; c++) {
                memcpy(dst, base + c * WORLD_H, SECTION_SY);
                dst += SECTION_SY;
            }
            setSectionFromRaw(w, s, raw, false);
        }
    }
}

void blockChunkGetColumnData(const World* w, int cx, int cz, unsigned char* blocks) {
    if (!worldChunkReady(w, cx, cz)) {
        memset(blocks, BLOCK_INVISIBLE_BEDROCK, 16 * 16 * WORLD_H);
        return;
    }
    int slotIdx = worldSlotIndex(w, cx, cz);
    for (int si = 0; si < N_SECTIONS; si++) {
        const BlockSection* s = &w->bsec[slotIdx * N_SECTIONS + si];
        unsigned char* base = blocks + si * SECTION_SY;
        if (!s->page) {
            for (int c = 0; c < 256; c++)
                memset(base + c * WORLD_H, s->uniform, SECTION_SY);
            continue;
        }
        if (!s->palN) {
            for (int c = 0; c < 256; c++)
                memcpy(base + c * WORLD_H, s->page + c * SECTION_SY, SECTION_SY);
            continue;
        }
        const unsigned char* page = s->page;
        const unsigned char* pal = s->pal;
        for (int c = 0; c < 256; c++) {
            unsigned char* dst = base + c * WORLD_H;
            int off0 = c * SECTION_SY;
            for (int dy = 0; dy < SECTION_SY; dy += 2) {
                unsigned char b = page[(off0 + dy) >> 1];
                dst[dy]     = pal[b & 0x0F];
                dst[dy + 1] = pal[b >> 4];
            }
        }
    }
}
