#include <pspiofilemgr.h>
#include "world/level/storage/region_file.h"

#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <new>

#define STORAGE_LOG 0
#if STORAGE_LOG
#define LOGI printf
#else
#define LOGI(...) ((void)0)
#endif

#include "platform/compat/ps2_file_compat.h"

static const int SECTOR_BYTES = 4096;
static const int SECTOR_INTS  = SECTOR_BYTES / 4;
static const int SECTOR_COLS  = 32;
static const int COMPACT_SECTOR_BYTES = 256;
static const int COMPACT_MARKER = 0x4D504332; // "MPC2" compact 256-byte sector format
static const int STDIO_BUF_BYTES = 64 * 1024;

static void logAssert(int actual, int expected) {
    if (actual != expected)
        LOGI("RegionFile: I/O op failed (%d vs %d)\n", actual, expected);
}

RegionFile::RegionFile(const char* path)
    : file(NULL), offsets(0), freeBits(0), knownSectors(0),
      sectorBytes(SECTOR_BYTES), offsetsDirty(false), curPos(-1),
      stdioBuf(0), ioBuf(0), ioCap(0) {
    snprintf(filename, sizeof(filename), "%s", path);

    offsets    = (int*)malloc(SECTOR_INTS * sizeof(int));
    freeBits   = (unsigned char*)malloc((RF_MAX_SECTORS + 7) / 8);
}

RegionFile::~RegionFile() {
    close();
    free(offsets);
    free(freeBits);
}

bool RegionFile::open() {
    close();
    if (!offsets || !freeBits) return false;
    memset(offsets, 0, SECTOR_INTS * sizeof(int));
    memset(freeBits, 0, (RF_MAX_SECTORS + 7) / 8);
    knownSectors = 0;
    offsetsDirty = false;
    curPos = -1;

    file = fopen(filename, "r+b");
    if (file) {
        stdioBuf = (char*)malloc(STDIO_BUF_BYTES);
        if (stdioBuf) setvbuf(file, stdioBuf, _IOFBF, STDIO_BUF_BYTES);
        size_t got = fread(offsets, sizeof(int), SECTOR_INTS, file);
        logAssert((int)got, SECTOR_INTS);
        bool compact = (got == (size_t)SECTOR_INTS && offsets[SECTOR_INTS - 1] == COMPACT_MARKER);
        if (compact) {
            offsets[SECTOR_INTS - 1] = 0;
            sectorBytes = COMPACT_SECTOR_BYTES;
        } else {
            sectorBytes = SECTOR_BYTES;
        }

        fseek(file, 0, SEEK_END);
        long fsize = ftell(file);
        int fileSectors = (fsize > 0) ? (int)(fsize / sectorBytes) : 0;
        curPos = fsize > 0 ? fsize : 0;

        if (fileSectors > RF_MAX_SECTORS) fileSectors = RF_MAX_SECTORS;
        int headerSectors = SECTOR_BYTES / sectorBytes;
        if (headerSectors < 1) headerSectors = 1;
        for (int i = headerSectors; i < fileSectors; i++)
            sectorSetFree(i, true);
        for (int i = 0; i < headerSectors && i < fileSectors; i++)
            sectorSetFree(i, false);
        for (int sector = 0; sector < SECTOR_INTS - (compact ? 1 : 0); sector++) {
            int offset = offsets[sector];
            if (offset) {
                int base = offset >> 8;
                int count = offset & 0xff;
                if (count == 0 || base < headerSectors || base + count > fileSectors) {
                    offsets[sector] = 0;
                    continue;
                }
                for (int i = 0; i < count; i++)
                    sectorSetFree(base + i, false);
            }
        }
    } else {

        SceIoStat st;
        if (sceIoGetstat(filename, &st) >= 0) return false;

        file = fopen(filename, "w+b");
        if (!file) {
            LOGI("RegionFile: failed to create %s\n", filename);
            return false;
        }
        stdioBuf = (char*)malloc(STDIO_BUF_BYTES);
        if (stdioBuf) setvbuf(file, stdioBuf, _IOFBF, STDIO_BUF_BYTES);
        sectorBytes = COMPACT_SECTOR_BYTES;
        memset(offsets, 0, SECTOR_INTS * sizeof(int));
        offsets[SECTOR_INTS - 1] = COMPACT_MARKER;
        curPos = 0;
        logAssert((int)fwrite(offsets, sizeof(int), SECTOR_INTS, file), SECTOR_INTS);
        curPos += SECTOR_BYTES;
        offsets[SECTOR_INTS - 1] = 0;
        int headerSectors = SECTOR_BYTES / sectorBytes;
        for (int i = 0; i < headerSectors; i++)
            sectorSetFree(i, false);
    }
    return file != NULL;
}

void RegionFile::flushHeader() {
    if (!file || !offsetsDirty) return;
    int saved = offsets[SECTOR_INTS - 1];
    if (sectorBytes == COMPACT_SECTOR_BYTES) offsets[SECTOR_INTS - 1] = COMPACT_MARKER;
    seekTo(0);
    logAssert((int)fwrite(offsets, sizeof(int), SECTOR_INTS, file), SECTOR_INTS);
    curPos = SECTOR_BYTES;
    if (sectorBytes == COMPACT_SECTOR_BYTES) offsets[SECTOR_INTS - 1] = saved;
    offsetsDirty = false;
}

void RegionFile::close() {
    if (file) {
        flushHeader();
        fclose(file);
        file = NULL;
    }
    free(stdioBuf);
    stdioBuf = NULL;
    free(ioBuf);
    ioBuf = NULL;
    ioCap = 0;
    curPos = -1;
    offsetsDirty = false;
}

void RegionFile::seekTo(long pos) {
    if (!file) return;
    if (curPos != pos) {
        fseek(file, pos, SEEK_SET);
        curPos = pos;
    }
}

bool RegionFile::writeAt(long pos, const void* data, size_t len) {
    if (!file) return false;
    seekTo(pos);
    size_t wrote = fwrite(data, 1, len, file);
    curPos += (long)wrote;
    return wrote == len;
}

bool RegionFile::readChunk(int x, int z, unsigned char** dest, int* destLen) {
    *dest = NULL; *destLen = 0;
    if (!file) return false;
    int idx = x + z * SECTOR_COLS;
    if (idx < 0 || idx >= SECTOR_INTS) return false;

    int offset = offsets[idx];
    if (offset == 0) return false;

    int sectorNum = offset >> 8;
    int sectorCount = offset & 0xff;
    long padded = (long)sectorCount * sectorBytes;
    seekTo((long)sectorNum * sectorBytes);
    int length = 0;
    if (fread(&length, sizeof(int), 1, file) != 1) return false;
    curPos += sizeof(int);

    if (length <= (int)sizeof(int) || length > (int)padded)
        return false;
    length -= sizeof(int);

    unsigned char* data = new (std::nothrow) unsigned char[length];
    if (!data) return false;
    if ((int)fread(data, 1, length, file) != length) { delete[] data; return false; }
    curPos += length;
    int pad = (int)(padded - sizeof(int) - length);
    unsigned char scratch[512];
    while (pad > 0) {
        int n = pad > (int)sizeof(scratch) ? (int)sizeof(scratch) : pad;
        if ((int)fread(scratch, 1, n, file) != n) { delete[] data; return false; }
        curPos += n;
        pad -= n;
    }
    *dest = data;
    *destLen = length;
    return true;
}

bool RegionFile::writeChunk(int x, int z, const unsigned char* data, int len) {
    if (!file) return false;
    int idx = x + z * SECTOR_COLS;
    if (idx < 0 || idx >= SECTOR_INTS) return false;

    int size = len + sizeof(int);
    int offset = offsets[idx];
    int sectorNum = offset >> 8;
    int sectorCount = offset & 0xff;
    int sectorsNeeded = (size + sectorBytes - 1) / sectorBytes;
    if (sectorsNeeded < 1) sectorsNeeded = 1;

    if (sectorsNeeded > 255) {
        LOGI("RegionFile: chunk too big to save\n");
        return false;
    }

    long padded = (long)sectorsNeeded * sectorBytes;
    if (ioCap < (int)padded) {
        unsigned char* nb = (unsigned char*)realloc(ioBuf, (size_t)padded);
        if (!nb) return false;
        ioBuf = nb;
        ioCap = (int)padded;
    }
    memset(ioBuf, 0, (size_t)padded);
    memcpy(ioBuf, &size, sizeof(int));
    memcpy(ioBuf + sizeof(int), data, (size_t)len);

    if (sectorNum != 0 && sectorCount == sectorsNeeded) {
        if (!writeAt((long)sectorNum * sectorBytes, ioBuf, (size_t)padded)) return false;
        return true;
    }

    if (sectorNum != 0) {
        for (int i = 0; i < sectorCount; i++)
            sectorSetFree(sectorNum + i, true);
    }

    int slot = 0, runLength = 0;
    bool append = false;
    while (runLength < sectorsNeeded) {
        if (!sectorKnown(slot + runLength)) {
            append = true;
            break;
        }
        if (sectorIsFree(slot + runLength)) {
            runLength++;
        } else {
            slot = slot + runLength + 1;
            runLength = 0;
        }
    }
    if (append) {
        slot = knownSectors;
        if (slot + sectorsNeeded > RF_MAX_SECTORS) {
            LOGI("RegionFile: region full\n");
            return false;
        }
        for (int i = 0; i < sectorsNeeded; i++)
            sectorSetFree(slot + i, false);
    } else {
        if (slot + sectorsNeeded > RF_MAX_SECTORS) {
            LOGI("RegionFile: region full\n");
            return false;
        }
        for (int i = 0; i < sectorsNeeded; i++)
            sectorSetFree(slot + i, false);
    }

    if (!writeAt((long)slot * sectorBytes, ioBuf, (size_t)padded)) return false;
    offsets[idx] = (slot << 8) | sectorsNeeded;
    offsetsDirty = true;
    return true;
}
