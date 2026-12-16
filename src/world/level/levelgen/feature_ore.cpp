#include "util/mth.h"
#include "world/level/levelgen/features.h"
#include "world/level/levelgen/Random.h"
#include "world/level/world.h"

#include <math.h>

#define MCPE_PI 3.14159265f

static const float* oreSinTable(int count, float* scratch33) {
    static bool s_inited = false;
    static float s_sin32[33], s_sin16[17], s_sin8[9], s_sin7[8], s_sin6[7];
    if (!s_inited) {
        for (int i = 0; i <= 32; i++) s_sin32[i] = sinf((float)i * MCPE_PI / 32.0f);
        for (int i = 0; i <= 16; i++) s_sin16[i] = sinf((float)i * MCPE_PI / 16.0f);
        for (int i = 0; i <= 8; i++)  s_sin8[i]  = sinf((float)i * MCPE_PI / 8.0f);
        for (int i = 0; i <= 7; i++)  s_sin7[i]  = sinf((float)i * MCPE_PI / 7.0f);
        for (int i = 0; i <= 6; i++)  s_sin6[i]  = sinf((float)i * MCPE_PI / 6.0f);
        s_inited = true;
    }
    if (count == 32) return s_sin32;
    if (count == 16) return s_sin16;
    if (count == 8)  return s_sin8;
    if (count == 7)  return s_sin7;
    if (count == 6)  return s_sin6;
    int lim = (count < 32) ? count : 32;
    for (int i = 0; i <= lim; i++) scratch33[i] = sinf((float)i * MCPE_PI / (float)count);
    return scratch33;
}

struct OreSphere {
    float xx, yy, zz, invR2;
    int xt0, yt0, zt0, xt1, yt1, zt1;
};

struct OreSecCache {
    BlockSection* sec;
    int slotIdx;
    int stoneSlot;
    int tileSlot;
    unsigned char state; // 0=unvisited, 1=nostone, 2=ready
};

static inline bool sectionMayContainStone(const BlockSection* s) {
    if (!s->page) return s->uniform == BLOCK_STONE;
    if (!s->palN) return true;
    for (int i = 0; i < s->palN; i++) {
        if (s->pal[i] == BLOCK_STONE) return true;
    }
    return false;
}

void oreFeature(World* w, Random& random, int x, int y, int z, unsigned char tile, int count) {
    float dir = random.nextFloat() * MCPE_PI;
    float sdir = sinf(dir);
    float cdir = cosf(dir);

    float x0 = x + 8 + sdir * count / 8.0f;
    float x1 = x + 8 - sdir * count / 8.0f;
    float z0 = z + 8 + cdir * count / 8.0f;
    float z1 = z + 8 - cdir * count / 8.0f;

    float y0 = (float)(y + random.nextInt(3) + 2);
    float y1 = (float)(y + random.nextInt(3) + 2);

    float scratch33[33];
    const float* sinTab = oreSinTable(count, scratch33);
    const float invCount = (count > 0) ? (1.0f / (float)count) : 1.0f;
    const float countOver16 = (float)count / 16.0f;
    const float dxSpan = x1 - x0;
    const float dySpan = y1 - y0;
    const float dzSpan = z1 - z0;

    if (count > 32 || tile == BLOCK_STONE) {
        // Fallback general si count > 32
        for (int D = 0; D <= count; D++) {
            float t = (float)D * invCount;
            float xx = x0 + dxSpan * t;
            float yy = y0 + dySpan * t;
            float zz = z0 + dzSpan * t;
            float ss = random.nextFloat() * countOver16;
            float sh = (D <= 32) ? sinTab[D] : sinf((float)D * MCPE_PI * invCount);
            float r2 = ((sh + 1.0f) * ss + 1.0f) * 0.5f;
            if (r2 <= 0.0f) continue;
            float invR2 = 1.0f / r2;
            int xt0 = Mth::floor(xx - r2), yt0 = Mth::floor(yy - r2), zt0 = Mth::floor(zz - r2);
            int xt1 = Mth::floor(xx + r2), yt1 = Mth::floor(yy + r2), zt1 = Mth::floor(zz + r2);
            if (yt0 < 0) yt0 = 0;
            if (yt1 >= WORLD_H) yt1 = WORLD_H - 1;
            for (int x2 = xt0; x2 <= xt1; x2++) {
                float xd = ((x2 + 0.5f) - xx) * invR2;
                float xd2 = xd * xd;
                if (xd2 >= 1.0f) continue;
                for (int y2 = yt0; y2 <= yt1; y2++) {
                    float yd = ((y2 + 0.5f) - yy) * invR2;
                    float xyd = xd2 + yd * yd;
                    if (xyd >= 1.0f) continue;
                    for (int z2 = zt0; z2 <= zt1; z2++) {
                        float zd = ((z2 + 0.5f) - zz) * invR2;
                        if (xyd + zd * zd < 1.0f && worldBlock(w, x2, y2, z2) == BLOCK_STONE)
                            setBlock(w, x2, y2, z2, tile);
                    }
                }
            }
        }
        return;
    }

    OreSphere spheres[33];
    int nSpheres = 0;
    int minX = 0x7FFFFFFF, minY = 0x7FFFFFFF, minZ = 0x7FFFFFFF;
    int maxX = -0x7FFFFFFF, maxY = -0x7FFFFFFF, maxZ = -0x7FFFFFFF;

    for (int D = 0; D <= count; D++) {
        float t = (float)D * invCount;
        float xx = x0 + dxSpan * t;
        float yy = y0 + dySpan * t;
        float zz = z0 + dzSpan * t;
        float ss = random.nextFloat() * countOver16;
        float sh = sinTab[D];
        float r2 = ((sh + 1.0f) * ss + 1.0f) * 0.5f;
        if (r2 <= 0.0f) continue;

        int yt0 = Mth::floor(yy - r2);
        int yt1 = Mth::floor(yy + r2);
        if (yt0 < 0) yt0 = 0;
        if (yt1 >= WORLD_H) yt1 = WORLD_H - 1;
        if (yt0 > yt1) continue;

        int xt0 = Mth::floor(xx - r2), xt1 = Mth::floor(xx + r2);
        int zt0 = Mth::floor(zz - r2), zt1 = Mth::floor(zz + r2);

        OreSphere& sp = spheres[nSpheres++];
        sp.xx = xx; sp.yy = yy; sp.zz = zz;
        sp.invR2 = 1.0f / r2;
        sp.xt0 = xt0; sp.xt1 = xt1;
        sp.yt0 = yt0; sp.yt1 = yt1;
        sp.zt0 = zt0; sp.zt1 = zt1;

        if (xt0 < minX) minX = xt0;
        if (xt1 > maxX) maxX = xt1;
        if (yt0 < minY) minY = yt0;
        if (yt1 > maxY) maxY = yt1;
        if (zt0 < minZ) minZ = zt0;
        if (zt1 > maxZ) maxZ = zt1;
    }
    if (nSpheres == 0 || minY > maxY) return;

    int cx0 = minX >> 4, cx1 = maxX >> 4;
    int cz0 = minZ >> 4, cz1 = maxZ >> 4;
    int si0 = minY >> 4, si1 = maxY >> 4;
    int nCx = cx1 - cx0 + 1;
    int nCz = cz1 - cz0 + 1;
    int nSi = si1 - si0 + 1;

    // Pre-test de caja: saltea instantaneamente vetas enteras en secciones sin piedra (aire/agua/tierra)
    bool anyStone = false;
    OreSecCache smallCache[2][2][2];
    bool useSmallCache = (nCx <= 2 && nCz <= 2 && nSi <= 2);
    for (int cx = cx0; cx <= cx1; cx++) {
        for (int cz = cz0; cz <= cz1; cz++) {
            bool ready = worldChunkReady(w, cx, cz);
            int slotIdx = ready ? worldSlotIndex(w, cx, cz) : -1;
            for (int si = si0; si <= si1; si++) {
                bool hasStone = false;
                BlockSection* s = NULL;
                if (ready) {
                    s = &w->bsec[slotIdx * N_SECTIONS + si];
                    hasStone = sectionMayContainStone(s);
                    if (hasStone) anyStone = true;
                }
                if (useSmallCache) {
                    OreSecCache& c = smallCache[cx - cx0][cz - cz0][si - si0];
                    c.sec = s;
                    c.slotIdx = slotIdx;
                    c.stoneSlot = -1;
                    c.tileSlot = -1;
                    c.state = hasStone ? 0 : 1;
                }
            }
        }
    }
    if (!anyStone) return;

    const bool liveDirty = w->lightReady;
    const int spanX = maxX - minX + 1;
    const int spanY = maxY - minY + 1;
    const int spanZ = maxZ - minZ + 1;

    if (useSmallCache && spanX <= 16 && spanY <= 16 && spanZ <= 16) {
        uint16_t mask[16][16];
        for (int dx = 0; dx < spanX; dx++) {
            memset(mask[dx], 0, (size_t)spanZ * sizeof(uint16_t));
        }

        for (int i = 0; i < nSpheres; i++) {
            const OreSphere& sp = spheres[i];
            const float invR2 = sp.invR2;
            const float xx = sp.xx, yy = sp.yy, zz = sp.zz;
            const float xd0 = ((sp.xt0 + 0.5f) - xx) * invR2;
            const float zd0 = ((sp.zt0 + 0.5f) - zz) * invR2;
            const float yd0 = ((sp.yt0 + 0.5f) - yy) * invR2;
            const unsigned int bit0 = 1u << (sp.yt0 - minY);

            float xd = xd0;
            for (int x2 = sp.xt0; x2 <= sp.xt1; x2++, xd += invR2) {
                float xd2 = xd * xd;
                if (xd2 >= 1.0f) continue;
                uint16_t* row = mask[x2 - minX];

                float zd = zd0;
                for (int z2 = sp.zt0; z2 <= sp.zt1; z2++, zd += invR2) {
                    float xzd = xd2 + zd * zd;
                    if (xzd >= 1.0f) continue;

                    float yd = yd0;
                    unsigned int bit = bit0;
                    uint16_t colBits = 0;
                    for (int y2 = sp.yt0; y2 <= sp.yt1; y2++, yd += invR2, bit <<= 1) {
                        if (xzd + yd * yd < 1.0f) {
                            colBits |= (uint16_t)bit;
                        }
                    }
                    row[z2 - minZ] |= colBits;
                }
            }
        }

        for (int dx = 0; dx < spanX; dx++) {
            int x2 = minX + dx;
            int cx = x2 >> 4;
            int lx = x2 & 15;
            for (int dz = 0; dz < spanZ; dz++) {
                unsigned int bits = mask[dx][dz];
                if (!bits) continue;

                int z2 = minZ + dz;
                int cz = z2 >> 4;
                int lz = z2 & 15;
                int cacheCx = cx - cx0;
                int cacheCz = cz - cz0;
                bool settled = !liveDirty && worldChunkSettled(w, cx, cz);

                while (bits) {
                    int bitPos = __builtin_ctz(bits);
                    bits &= bits - 1u;
                    int y2 = minY + bitPos;
                    int si = y2 >> 4;
                    OreSecCache& c = smallCache[cacheCx][cacheCz][si - si0];
                    if (c.state == 0) {
                        c.state = blockPrepareStoneSection(w, c.sec, tile, &c.stoneSlot, &c.tileSlot) ? 2 : 1;
                    }
                    if (c.state != 2) continue;

                    BlockSection* s = c.sec;
                    int off = (((lx << 4) | lz) << 4) | (y2 & 15);
                    bool replaced = false;
                    if (c.stoneSlot >= 0) {
                        unsigned char& b = s->page[off >> 1];
                        unsigned char cur = (off & 1) ? (unsigned char)(b >> 4) : (unsigned char)(b & 0x0F);
                        if (cur == (unsigned char)c.stoneSlot) {
                            b = (off & 1) ? (unsigned char)((b & 0x0F) | (c.tileSlot << 4))
                                          : (unsigned char)((b & 0xF0) | c.tileSlot);
                            replaced = true;
                        }
                    } else if (s->page[off] == BLOCK_STONE) {
                        s->page[off] = tile;
                        replaced = true;
                    }
                    if (replaced) {
                        int colIdx = (c.slotIdx << 8) | (lx << 4) | lz;
                        if (w->dataCol[colIdx]) worldDataPut(w, colIdx * WORLD_H + y2, 0);
                        if (liveDirty) {
                            worldMarkDirty(w, x2, y2, z2);
                            lightOnBlockChanged(w, x2, y2, z2);
                        } else if (settled) {
                            worldMarkDirty(w, x2, y2, z2);
                        }
                    }
                }
            }
        }
        return;
    }

    for (int i = 0; i < nSpheres; i++) {
        const OreSphere& sp = spheres[i];
        const float invR2 = sp.invR2;
        const float xx = sp.xx, yy = sp.yy, zz = sp.zz;

        for (int x2 = sp.xt0; x2 <= sp.xt1; x2++) {
            float xd = ((x2 + 0.5f) - xx) * invR2;
            float xd2 = xd * xd;
            if (xd2 >= 1.0f) continue;

            int cx = x2 >> 4;
            int lx = x2 & 15;
            for (int z2 = sp.zt0; z2 <= sp.zt1; z2++) {
                float zd = ((z2 + 0.5f) - zz) * invR2;
                float xzd = xd2 + zd * zd;
                if (xzd >= 1.0f) continue;

                int cz = z2 >> 4;
                int lz = z2 & 15;
                int yCur = sp.yt0;
                while (yCur <= sp.yt1) {
                    int si = yCur >> 4;
                    int segEnd = (si << 4) + 15;
                    if (segEnd > sp.yt1) segEnd = sp.yt1;

                    BlockSection* s = NULL;
                    int slotIdx = -1, stoneSlot = -1, tileSlot = -1;
                    bool secOk = false;

                    if (useSmallCache) {
                        OreSecCache& c = smallCache[cx - cx0][cz - cz0][si - si0];
                        if (c.state == 0) {
                            c.state = blockPrepareStoneSection(w, c.sec, tile, &c.stoneSlot, &c.tileSlot) ? 2 : 1;
                        }
                        if (c.state == 2) {
                            s = c.sec;
                            slotIdx = c.slotIdx;
                            stoneSlot = c.stoneSlot;
                            tileSlot = c.tileSlot;
                            secOk = true;
                        }
                    } else if (worldChunkReady(w, cx, cz)) {
                        slotIdx = worldSlotIndex(w, cx, cz);
                        s = &w->bsec[slotIdx * N_SECTIONS + si];
                        secOk = blockPrepareStoneSection(w, s, tile, &stoneSlot, &tileSlot);
                    }

                    if (secOk) {
                        int baseOff = ((lx << 4) | lz) << 4;
                        unsigned char* page = s->page;
                        int colIdx = (slotIdx << 8) | (lx << 4) | lz;
                        unsigned char* dcol = w->dataCol[colIdx];
                        bool settled = !liveDirty && worldChunkSettled(w, cx, cz);

                        for (int y2 = yCur; y2 <= segEnd; y2++) {
                            float yd = ((y2 + 0.5f) - yy) * invR2;
                            if (xzd + yd * yd >= 1.0f) continue;

                            int off = baseOff | (y2 & 15);
                            bool replaced = false;
                            if (stoneSlot >= 0) {
                                unsigned char& b = page[off >> 1];
                                unsigned char cur = (off & 1) ? (unsigned char)(b >> 4) : (unsigned char)(b & 0x0F);
                                if (cur == (unsigned char)stoneSlot) {
                                    b = (off & 1) ? (unsigned char)((b & 0x0F) | (tileSlot << 4))
                                                  : (unsigned char)((b & 0xF0) | tileSlot);
                                    replaced = true;
                                }
                            } else if (page[off] == BLOCK_STONE) {
                                page[off] = tile;
                                replaced = true;
                            }
                            if (replaced) {
                                if (dcol) worldDataPut(w, colIdx * WORLD_H + y2, 0);
                                if (liveDirty) {
                                    worldMarkDirty(w, x2, y2, z2);
                                    lightOnBlockChanged(w, x2, y2, z2);
                                } else if (settled) {
                                    worldMarkDirty(w, x2, y2, z2);
                                }
                            }
                        }
                    }
                    yCur = segEnd + 1;
                }
            }
        }
    }
}
