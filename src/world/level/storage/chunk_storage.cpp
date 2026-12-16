#include "world/level/storage/chunk_storage.h"
#include "platform/power.h"
#include "world/level/storage/region_file.h"
#include "world/level/world.h"
#include "world/level/chunk/chunk.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <pspkernel.h>
#include <dirent.h>
#include <pspthreadman.h>
#include <zlib.h>
#include "platform/compat/ps2_file_compat.h"

#define STORAGE_LOG 0
#if STORAGE_LOG
#define LOGI printf
#else
#define LOGI(...) ((void)0)
#endif

static const int CH_BLOCKS = 16 * 16 * 128;
static const int CH_NIBBLE = CH_BLOCKS / 2;
static const int CH_COLS   = 256;
static const int CH_PAYLOAD = CH_BLOCKS + CH_NIBBLE * 3 + CH_COLS;
static const int OFF_DATA = CH_BLOCKS;
static const int OFF_SKY  = OFF_DATA + CH_NIBBLE;
static const int OFF_BLK  = OFF_SKY  + CH_NIBBLE;
static const int OFF_UPD  = OFF_BLK  + CH_NIBBLE;

static const char CH_MAGIC[4] = { 'M', 'P', 'S', 'P' };
static const char CH_COMP_MAGIC[4] = { 'M', 'P', 'C', 'Z' };
static const int CH_TR_FLAGS = CH_PAYLOAD + 4;
static const int CH_TR_CRC   = CH_PAYLOAD + 8;
static const int CH_TRAILER  = 12;
static const int CH_RECORD   = CH_PAYLOAD + CH_TRAILER;
static const int CH_COMP_HEADER = 16;
static const unsigned char CH_TR_UNPOPULATED = 0x01;
static const unsigned int CH_FLAG_RLE = 0x02;
static const unsigned int CH_FLAG_PLANE_LIGHT = 0x04;
static const unsigned int CH_FLAG_HEIGHT = 0x08;
static const int CH_ZLIB_LEVEL = Z_BEST_SPEED;
static const int CH_RLE_MAX = CH_PAYLOAD + CH_PAYLOAD / 128 + 32;

static inline void putU32(unsigned char* p, unsigned int v) {
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}
static inline unsigned int getU32(const unsigned char* p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static unsigned int chunkCrc32(const unsigned char* p, int n) {
    return (unsigned int)crc32(0L, p, (uInt)n);
}

// Simple PackBits-style RLE used before zlib. Chunk payloads are mostly long
// uniform runs (air/stone columns, light planes), so this shrinks the input
// to zlib by ~10x and makes saving dramatically faster on the EE.
static inline int rleRunLen(const unsigned char* p, int avail, unsigned char c) {
    int max = avail < 128 ? avail : 128;
    if (max < 3) return max;
    int n = 1;
    unsigned long long pat = (unsigned long long)c * 0x0101010101010101ULL;
    while (n + 8 <= max) {
        unsigned long long w;
        memcpy(&w, p + n, 8);
        if (w != pat) break;
        n += 8;
    }
    while (n < max && p[n] == c) n++;
    return n;
}

static int rleEncode(const unsigned char* src, int n, unsigned char* dst, int cap) {
    int i = 0, o = 0;
    while (i < n) {
        int run = rleRunLen(src + i, n - i, src[i]);
        if (run >= 3) {
            if (o + 2 > cap) return 0;
            dst[o++] = (unsigned char)(0x80 | (run - 1));
            dst[o++] = src[i];
            i += run;
            continue;
        }
        int start = i;
        int lit = 0;
        while (i < n && lit < 128) {
            if (i + 2 < n && src[i + 1] == src[i] && src[i + 2] == src[i]) break;
            i++;
            lit++;
        }
        if (lit == 0) {
            if (o + 2 > cap) return 0;
            dst[o++] = 0;
            dst[o++] = src[i++];
            continue;
        }
        if (o + 1 + lit > cap) return 0;
        dst[o++] = (unsigned char)(lit - 1);
        memcpy(dst + o, src + start, (size_t)lit);
        o += lit;
    }
    return o;
}

static bool rleDecode(const unsigned char* src, int n, unsigned char* dst, int expected) {
    int i = 0, o = 0;
    while (i < n && o < expected) {
        unsigned char c = src[i++];
        if (c & 0x80) {
            int run = (c & 0x7F) + 1;
            if (i >= n || o + run > expected) return false;
            unsigned char v = src[i++];
            if (run >= 16) {
                unsigned long long pat = (unsigned long long)v * 0x0101010101010101ULL;
                unsigned char* p = dst + o;
                int rem = run;
                while (rem >= 8) { memcpy(p, &pat, 8); p += 8; rem -= 8; }
                while (rem-- > 0) *p++ = v;
            } else {
                for (int k = 0; k < run; k++) dst[o + k] = v;
            }
            o += run;
        } else {
            int lit = (int)c + 1;
            if (i + lit > n || o + lit > expected) return false;
            if (lit >= 16) {
                memcpy(dst + o, src + i, (size_t)lit);
            } else {
                for (int k = 0; k < lit; k++) dst[o + k] = src[i + k];
            }
            o += lit;
            i += lit;
        }
    }
    return i == n && o == expected;
}

static bool trailerOk(const unsigned char* buf, int len) {
    return len >= CH_RECORD && memcmp(buf + CH_PAYLOAD, CH_MAGIC, 4) == 0;
}

static inline int chunkIdx(int lx, int lz, int y) { return (lx << 11) | (lz << 7) | y; }
static inline void nibSet(unsigned char* base, int idx, int v) {
    unsigned char& b = base[idx >> 1];
    if (idx & 1) b = (b & 0x0F) | ((v & 0x0F) << 4);
    else         b = (b & 0xF0) | (v & 0x0F);
}
static inline int nibGet(const unsigned char* base, int idx) {
    unsigned char b = base[idx >> 1];
    return (idx & 1) ? (b >> 4) & 0x0F : b & 0x0F;
}

unsigned int g_chunkCrcFails = 0;

#define REGION_CACHE 4

struct OpenRegion {
    RegionFile* rf;
    int rx, rz;
    bool valid;
};
static OpenRegion s_cache[REGION_CACHE];
static int  s_next = 0;
static char s_dir[256];
static bool s_haveDir = false;

static unsigned char* s_payload = 0;
static unsigned char* s_compressed = 0;
static int s_compressedCap = 0;
static unsigned char* s_rle = 0;
static unsigned char* s_decoded = 0;
static z_stream s_defStream;
static bool     s_defInit = false;
static z_stream s_infStream;
static bool     s_infInit = false;

static bool ensureDeflate() {
    if (!s_defInit) {
        memset(&s_defStream, 0, sizeof(s_defStream));
        if (deflateInit2(&s_defStream, CH_ZLIB_LEVEL, Z_DEFLATED, 12, 5, Z_DEFAULT_STRATEGY) != Z_OK)
            return false;
        s_defInit = true;
    }
    return deflateReset(&s_defStream) == Z_OK;
}

static bool ensureInflate() {
    if (!s_infInit) {
        memset(&s_infStream, 0, sizeof(s_infStream));
        if (inflateInit(&s_infStream) != Z_OK)
            return false;
        s_infInit = true;
    }
    return inflateReset(&s_infStream) == Z_OK;
}

static inline int regionOf(int c) { return c >> 5; }

static void regionPath(char* out, size_t n, int rx, int rz) {

    if (rx == 0 && rz == 0) snprintf(out, n, "%s/chunks.dat", s_dir);
    else                    snprintf(out, n, "%s/r.%d.%d.dat", s_dir, rx, rz);
}

static bool s_unreachable = false;
static unsigned int s_probedAt = 0;

bool chunkStorageUnreachable() {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    return false;
#else
    return s_unreachable;
#endif
}

static void probeStick() {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    s_unreachable = false;
    return;
#else
    unsigned int now = sceKernelGetSystemTimeLow();
    if (s_probedAt && (unsigned int)(now - s_probedAt) < 500000u) return;
    s_probedAt = now ? now : 1;

    char root[320];
    snprintf(root, sizeof(root), "%s", s_dir);
    size_t n = strlen(root);
    while (n > 1 && (root[n - 1] == '/' || root[n - 1] == '\\')) root[--n] = 0;
    while (n > 1 && root[n - 1] != '/' && root[n - 1] != '\\') root[--n] = 0;
    if (n == 0) return;

    DIR* d = opendir(root);
    if (d) { closedir(d); s_unreachable = false; }
    else    s_unreachable = true;
#endif
}

static RegionFile* regionFor(int cx, int cz, bool create) {
    if (!s_haveDir) return 0;
    int rx = regionOf(cx), rz = regionOf(cz);
    for (int i = 0; i < REGION_CACHE; i++)
        if (s_cache[i].valid && s_cache[i].rx == rx && s_cache[i].rz == rz)
            return s_cache[i].rf;

    char path[320];
    regionPath(path, sizeof(path), rx, rz);
    if (!create) {
        FILE* f = fopen(path, "rb");

        if (!f) { probeStick(); return 0; }
        fclose(f);
    }

    OpenRegion* slot = &s_cache[s_next];
    s_next = (s_next + 1) % REGION_CACHE;
    if (slot->valid) { delete slot->rf; slot->rf = 0; slot->valid = false; }

    RegionFile* rf = new (std::nothrow) RegionFile(path);
    if (!rf) return 0;
    if (!rf->open()) { delete rf; return 0; }
    slot->rf = rf; slot->rx = rx; slot->rz = rz; slot->valid = true;
    s_unreachable = false;
    return rf;
}

static SceUID s_lock = -1;
static void storageLock() {
    if (s_lock < 0) s_lock = sceKernelCreateSema("mcChunkStore", 0, 1, 1, NULL);
    if (s_lock >= 0) sceKernelWaitSema(s_lock, 1, NULL);
}
static void storageUnlock() {
    if (s_lock >= 0) sceKernelSignalSema(s_lock, 1);
}

namespace { struct StorageGuard {
    StorageGuard()  { storageLock(); }
    ~StorageGuard() { storageUnlock(); }
    PowerHold hold;
}; }

void chunkStorageInit(const char* absDir) {
    chunkStorageShutdown();
    snprintf(s_dir, sizeof(s_dir), "%s", absDir);
    s_haveDir = true;
}

void chunkStorageShutdown() {
    StorageGuard guard;
    for (int i = 0; i < REGION_CACHE; i++) {
        if (s_cache[i].valid) delete s_cache[i].rf;
        s_cache[i].rf = 0; s_cache[i].valid = false;
    }
    s_next = 0;
    s_haveDir = false;
    if (s_defInit) { deflateEnd(&s_defStream); s_defInit = false; }
    if (s_infInit) { inflateEnd(&s_infStream); s_infInit = false; }
    free(s_payload); s_payload = 0;
    free(s_compressed); s_compressed = 0; s_compressedCap = 0;
    free(s_rle); s_rle = 0;
    free(s_decoded); s_decoded = 0;
}

void chunkStorageDropOpenFiles() {
    StorageGuard guard;
    for (int i = 0; i < REGION_CACHE; i++) {
        if (s_cache[i].valid) delete s_cache[i].rf;
        s_cache[i].rf = 0; s_cache[i].valid = false;
    }
    s_next = 0;

}

bool chunkStorageHasSave(const char* absDir) {

    char path[320];
    snprintf(path, sizeof(path), "%s/chunks.dat", absDir);
    FILE* f = fopen(path, "rb");
    if (f) { fclose(f); return true; }
    return false;
}

static unsigned char* payload() {
    if (!s_payload) s_payload = (unsigned char*)malloc(CH_RECORD);
    return s_payload;
}

int chunkStorageSector(int cx, int cz) {
    StorageGuard guard;
    RegionFile* rf = regionFor(cx, cz, false);
    if (!rf) return 0;
    return rf->chunkSector(cx & 31, cz & 31);
}

bool chunkStorageLoad(World* w, int cx, int cz, bool* outGotLight, bool* outPopulated) {
    if (outGotLight) *outGotLight = true;
    if (outPopulated) *outPopulated = true;

    StorageGuard guard;
    RegionFile* rf = regionFor(cx, cz, false);
    if (!rf) return false;

    unsigned char* buf = NULL;
    int len = 0;
    if (!rf->readChunk(cx & 31, cz & 31, &buf, &len)) return false;

    const unsigned char* data = buf;
    bool usingSharedDecoded = false;
    bool haveTrailer = false;
    unsigned int stored = 0;
    bool unpopulated = false;
    bool planeLight = false;
    bool hasHeights = false;

    if (len >= CH_COMP_HEADER && memcmp(buf, CH_COMP_MAGIC, 4) == 0) {
        unsigned int rawSize = getU32(buf + 4);
        unsigned int flags = getU32(buf + 8);
        if (rawSize != (unsigned int)CH_PAYLOAD) {
            delete[] buf;
            return false;
        }
        if (!s_decoded) s_decoded = (unsigned char*)malloc(CH_PAYLOAD);
        if (!s_decoded) { delete[] buf; return false; }
        usingSharedDecoded = true;
        bool rle = (flags & CH_FLAG_RLE) != 0;
        int zr = Z_DATA_ERROR;
        auto runInflate = [&](unsigned char* dst, int dstCap, uLongf* outGot) -> int {
            if (ensureInflate()) {
                s_infStream.next_in = (Bytef*)(buf + CH_COMP_HEADER);
                s_infStream.avail_in = (uInt)(len - CH_COMP_HEADER);
                s_infStream.next_out = dst;
                s_infStream.avail_out = (uInt)dstCap;
                int r = inflate(&s_infStream, Z_FINISH);
                if (r == Z_STREAM_END) {
                    *outGot = (uLongf)s_infStream.total_out;
                    return Z_OK;
                }
                return Z_DATA_ERROR;
            }
            *outGot = (uLongf)dstCap;
            return uncompress(dst, outGot, buf + CH_COMP_HEADER, (uLong)(len - CH_COMP_HEADER));
        };
        if (rle) {
            if (!s_rle) s_rle = (unsigned char*)malloc(CH_RLE_MAX);
            if (!s_rle) { delete[] buf; return false; }
            uLongf midLen = (uLongf)CH_RLE_MAX;
            zr = runInflate(s_rle, CH_RLE_MAX, &midLen);
            if (zr == Z_OK && !rleDecode(s_rle, (int)midLen, s_decoded, CH_PAYLOAD)) zr = Z_DATA_ERROR;
        } else {
            uLongf outLen = (uLongf)CH_PAYLOAD;
            zr = runInflate(s_decoded, CH_PAYLOAD, &outLen);
            if (zr == Z_OK && outLen != (uLongf)CH_PAYLOAD) zr = Z_DATA_ERROR;
        }
        if (zr != Z_OK) {
            delete[] buf;
            return false;
        }
        haveTrailer = true;
        unpopulated = (flags & CH_TR_UNPOPULATED) != 0;
        planeLight = (flags & CH_FLAG_PLANE_LIGHT) != 0;
        hasHeights = (flags & CH_FLAG_HEIGHT) != 0;
        data = s_decoded;
        // zlib's uncompress() already validates the stream's Adler-32 checksum,
        // so a second full-payload CRC pass is redundant on compressed saves.
    } else {
        if (len < OFF_DATA + CH_NIBBLE) { delete[] buf; return false; }
        haveTrailer = trailerOk(buf, len);
        if (haveTrailer) {
            stored = getU32(buf + CH_TR_CRC);
            unpopulated = (buf[CH_TR_FLAGS] & CH_TR_UNPOPULATED) != 0;
            planeLight = (buf[CH_TR_FLAGS] & CH_FLAG_PLANE_LIGHT) != 0;
            hasHeights = (buf[CH_TR_FLAGS] & CH_FLAG_HEIGHT) != 0;
            if (stored && stored != chunkCrc32(buf, CH_PAYLOAD)) {
                LOGI("chunkStorage: chunk %d,%d fails its checksum -- regenerating\n", cx, cz);
                g_chunkCrcFails++;
                delete[] buf;
                return false;
            }
        }
    }

    if (outPopulated && haveTrailer && unpopulated)
        *outPopulated = false;

    blockChunkSetColumnData(w, cx, cz, data);
    if (hasHeights) {
        int slotIdx = worldSlotIndex(w, cx, cz);
        memcpy(&w->heightmap[slotIdx << 8], data + OFF_UPD, 256);
    }
    bool hasLitRedstone = (memchr(data, BLOCK_ORE_REDSTONE_LIT, CH_BLOCKS) != NULL);
    for (int lx = 0; lx < 16; lx++) {
        for (int lz = 0; lz < 16; lz++) {
            int gx = cx * 16 + lx, gz = cz * 16 + lz;
            int dstBase = chunkIdx(lx, lz, 0);
            const unsigned char* col = data + dstBase;

            if (!hasHeights) {
                unsigned char* hcol = &w->heightmap[worldColumn(w, gx, gz)];
                int hy = 0;
                for (int y = 127; y >= 0; y--) {
                    unsigned char id = col[y];
                    if (id && lightOpacity(id) > 0) { hy = y + 1; break; }
                }
                *hcol = (unsigned char)hy;
            }

            worldDataColumnPut(w, gx, gz, data + OFF_DATA + (dstBase >> 1));
            if (hasLitRedstone) {
                const unsigned char* scan = col;
                while (scan < col + 128) {
                    const unsigned char* hit = (const unsigned char*)memchr(scan, BLOCK_ORE_REDSTONE_LIT, (size_t)(col + 128 - scan));
                    if (!hit) break;
                    worldScheduleTick(w, gx, (int)(hit - col), gz, BLOCK_ORE_REDSTONE_LIT, 30);
                    scan = hit + 1;
                }
            }
        }
    }
    bool haveLight = haveTrailer;
    if (haveLight && !unpopulated) {
        if (planeLight)
            lightLoadChunkPlanes(w, cx, cz, data + OFF_SKY, data + OFF_BLK);
        else
            lightLoadChunk(w, cx, cz, data + OFF_SKY, data + OFF_BLK);
        if (outGotLight) *outGotLight = true;
    } else {
        if (outGotLight) *outGotLight = false;
    }
    (void)usingSharedDecoded;
    delete[] buf;
    return true;
}

bool chunkStorageSave(World* w, int cx, int cz) {
    StorageGuard guard;
    RegionFile* rf = regionFor(cx, cz, true);
    if (!rf) return false;
    unsigned char* buf = payload();
    if (!buf) { LOGI("chunkStorage: no room for the save buffer\n"); return false; }

    memset(buf + CH_PAYLOAD, 0, CH_TRAILER);
    blockChunkGetColumnData(w, cx, cz, buf);
    for (int lx = 0; lx < 16; lx++) {
        for (int lz = 0; lz < 16; lz++) {
            int gx = cx * 16 + lx, gz = cz * 16 + lz;
            int dstBase = chunkIdx(lx, lz, 0);
            worldDataColumnGet(w, gx, gz, buf + OFF_DATA + (dstBase >> 1));
        }
    }
    {
        int slotIdx = worldSlotIndex(w, cx, cz);
        memcpy(buf + OFF_UPD, &w->heightmap[slotIdx << 8], 256);
        for (int layer = 0; layer < 2; layer++) {
            unsigned char* out = buf + (layer == 0 ? OFF_SKY : OFF_BLK);
            int slot0 = (slotIdx << 8) | layer;
            for (int y = 0; y < 128; y++) {
                unsigned int id = w->lightIdx[slot0 + y * 2];
                unsigned char* plane = out + y * 128;
                if (id == LP_ALL0) memset(plane, 0, 128);
                else if (id == LP_ALL15) memset(plane, 0xFF, 128);
                else memcpy(plane, lightPage(w, id), 128);
            }
        }
    }
    buf[CH_TR_FLAGS] = (unsigned char)(CH_FLAG_PLANE_LIGHT | CH_FLAG_HEIGHT);
    if (!worldSlot(w, cx, cz)->terrainPopulated) buf[CH_TR_FLAGS] |= CH_TR_UNPOPULATED;

    bool wrote = false;
    int rleLen = 0;
    if (!s_rle) s_rle = (unsigned char*)malloc(CH_RLE_MAX);
    if (s_rle) rleLen = rleEncode(buf, CH_PAYLOAD, s_rle, CH_RLE_MAX);
    const unsigned char* compSrc = (rleLen > 0) ? s_rle : buf;
    uLong compSrcLen = (uLong)((rleLen > 0) ? rleLen : CH_PAYLOAD);
    uLongf compCap = (uLongf)compressBound((uLong)CH_PAYLOAD);
    if (!s_compressed || s_compressedCap < (int)compCap) {
        free(s_compressed);
        s_compressed = (unsigned char*)malloc((size_t)compCap);
        s_compressedCap = s_compressed ? (int)compCap : 0;
    }
    if (s_compressed) {
        memcpy(s_compressed, CH_COMP_MAGIC, 4);
        putU32(s_compressed + 4, (unsigned int)CH_PAYLOAD);
        putU32(s_compressed + 8, (unsigned int)(buf[CH_TR_FLAGS] &
                                 (CH_TR_UNPOPULATED | CH_FLAG_PLANE_LIGHT | CH_FLAG_HEIGHT)) |
                                 (rleLen > 0 ? CH_FLAG_RLE : 0u));
        putU32(s_compressed + 12, 0);
        uLongf destLen = compCap - CH_COMP_HEADER;
        int zr = Z_DATA_ERROR;
        if (ensureDeflate()) {
            s_defStream.next_in = (Bytef*)compSrc;
            s_defStream.avail_in = (uInt)compSrcLen;
            s_defStream.next_out = s_compressed + CH_COMP_HEADER;
            s_defStream.avail_out = (uInt)destLen;
            if (deflate(&s_defStream, Z_FINISH) == Z_STREAM_END) {
                destLen = (uLongf)s_defStream.total_out;
                zr = Z_OK;
            }
        } else {
            zr = compress2(s_compressed + CH_COMP_HEADER, &destLen, compSrc, compSrcLen, CH_ZLIB_LEVEL);
        }
        if (zr == Z_OK) {
            wrote = rf->writeChunk(cx & 31, cz & 31, s_compressed, CH_COMP_HEADER + (int)destLen);
        }
    }
    if (!wrote) {
        unsigned int crc = chunkCrc32(buf, CH_PAYLOAD);
        putU32(buf + CH_TR_CRC, crc);
        memcpy(buf + CH_PAYLOAD, CH_MAGIC, 4);
        wrote = rf->writeChunk(cx & 31, cz & 31, buf, CH_RECORD);
    }
    if (!wrote) return false;
    worldSlot(w, cx, cz)->unsaved = false;
    return true;
}
