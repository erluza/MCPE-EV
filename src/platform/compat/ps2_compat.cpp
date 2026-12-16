#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "pspkernel.h"
#include "pspthreadman.h"
#include "pspiofilemgr.h"
#include "pspctrl.h"
#include "pspgu.h"
#include "pspgum.h"
#include "platform/render_ps2/ps2_renderer.h"
#include "platform/asset_pak.h"

#include <sys/time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <dirent.h>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <ctime>

#if defined(PLATFORM_PS2) || defined(__PS2__)
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <libpad.h>
#include <libmc.h>
#include <sbv_patches.h>
#include <delaythread.h>
#include "platform/compat/ps2_irx_embedded.inc"

#ifndef MC_MODE_RDONLY
#define MC_MODE_RDONLY 0x0001
#define MC_MODE_WRONLY 0x0002
#define MC_MODE_RDWR   0x0003
#define MC_MODE_CREAT  0x0200
#define MC_MODE_TRUNC  0x0400
#endif
#endif

#if defined(PLATFORM_PS2) || defined(__PS2__)
extern "C" {
static int s_mallocDepth = 0;
static int s_mallocIntrState = 0;

void __malloc_lock(struct _reent* r) {
    (void)r;
    int prev = DIntr();
    if (s_mallocDepth == 0)
        s_mallocIntrState = prev;
    s_mallocDepth++;
}

void __malloc_unlock(struct _reent* r) {
    (void)r;
    if (s_mallocDepth > 0) {
        s_mallocDepth--;
        if (s_mallocDepth == 0 && s_mallocIntrState)
            EIntr();
    }
}
} // extern "C"
#endif

// --- System Time ---
uint64_t sceKernelGetSystemTimeWide(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__) || defined(__mips__)
    static unsigned int s_lastCount = 0;
    static unsigned long long s_accumTicks = 0;
    static int s_init = 0;

    int prev = DIntr();

    unsigned int now;
    __asm__ __volatile__("mfc0 %0, $9\n" : "=r"(now)); // EE COP0 Count ($9)

    if (!s_init) {
        s_lastCount = now;
        s_init = 1;
    }
    s_accumTicks += (unsigned long long)(unsigned int)(now - s_lastCount);
    s_lastCount = now;

    // R5900 core runs at 294.912 MHz -> ticks * 1e6 / 294912000 = microseconds
    unsigned long long us = s_accumTicks * 1000000ULL / 294912000ULL;

    if (prev)
        EIntr();
    return (uint64_t)us;
#else
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000000ULL + (uint64_t)tv.tv_usec;
#endif
}

unsigned int sceKernelGetSystemTimeLow(void) {
    return (unsigned int)sceKernelGetSystemTimeWide();
}

int sceKernelDelayThread(unsigned int microseconds) {
    if (microseconds < 1000) return 0;
#if defined(PLATFORM_PS2) || defined(__PS2__)
    DelayThread(microseconds);
    return 0;
#else
    usleep(microseconds);
    return 0;
#endif
}

void sceKernelDcacheWritebackRange(const void* p, unsigned int size) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    SyncDCache((void*)p, (void*)((uintptr_t)p + size));
#else
    (void)p; (void)size;
#endif
}

void sceKernelDcacheWritebackInvalidateRange(const void* p, unsigned int size) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    SyncDCache((void*)p, (void*)((uintptr_t)p + size));
#else
    (void)p; (void)size;
#endif
}

// --- Threads and Semaphores ---
SceUID sceKernelCreateSema(const char* name, unsigned int attr, int initVal, int maxVal, void* opt) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    ee_sema_t s;
    memset(&s, 0, sizeof(s));
    s.init_count = initVal;
    s.max_count = maxVal > 0 ? maxVal : 1;
    s.attr = attr;
    s.option = (u32)opt;
    return CreateSema(&s);
#else
    (void)name; (void)attr; (void)initVal; (void)maxVal; (void)opt;
    return 1;
#endif
}

int sceKernelDeleteSema(SceUID sema) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    return DeleteSema(sema);
#else
    (void)sema;
    return 0;
#endif
}

int sceKernelSignalSema(SceUID sema, int signal) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    (void)signal;
    return SignalSema(sema);
#else
    (void)sema; (void)signal;
    return 0;
#endif
}

int sceKernelWaitSema(SceUID sema, int signal, void* timeout) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    (void)signal; (void)timeout;
    return WaitSema(sema);
#else
    (void)sema; (void)signal; (void)timeout;
    return 0;
#endif
}

int sceKernelWaitSemaCB(SceUID sema, int signal, void* timeout) {
    return sceKernelWaitSema(sema, signal, timeout);
}

int sceKernelPollSema(SceUID sema, int signal) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    (void)signal;
    return PollSema(sema);
#else
    (void)sema; (void)signal;
    return 0;
#endif
}

SceUID sceKernelGetThreadId(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    return GetThreadId();
#else
    return 1;
#endif
}

int sceKernelChangeThreadPriority(SceUID thid, int priority) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    int curTid = GetThreadId();
    int tid = (thid <= 0) ? curTid : thid;
    if (tid == curTid && priority > 64) {
        return 0;
    }
    return ChangeThreadPriority(tid, priority);
#else
    (void)thid; (void)priority;
    return 0;
#endif
}

int sceKernelGetThreadCurrentPriority(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    ee_thread_status_t status;
    if (ReferThreadStatus(GetThreadId(), &status) >= 0) {
        return status.current_priority;
    }
    return 96;
#else
    return 32;
#endif
}

#if defined(PLATFORM_PS2) || defined(__PS2__)
extern void* _gp;
#endif

struct CompatThreadInfo {
    SceUID thid;
    SceKernelThreadEntry entry;
    void* stack;
    int stackSize;
};

#define MAX_COMPAT_THREADS 32
static CompatThreadInfo s_compatThreads[MAX_COMPAT_THREADS];

struct ThreadExecContext {
    SceKernelThreadEntry entry;
    SceSize arglen;
    void* argp;
};

static void threadRunner(void* arg) {
    ThreadExecContext* ctx = (ThreadExecContext*)arg;
    if (ctx) {
        SceKernelThreadEntry entry = ctx->entry;
        SceSize arglen = ctx->arglen;
        void* argp = ctx->argp;
        free(ctx);
        if (entry) {
            entry(arglen, argp);
        }
    }
#if defined(PLATFORM_PS2) || defined(__PS2__)
    ExitDeleteThread();
#endif
}

SceUID sceKernelCreateThread(const char* name, SceKernelThreadEntry entry, int initPriority, int stackSize, unsigned int attr, void* option) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    ee_thread_t th;
    memset(&th, 0, sizeof(th));
    th.func = (void*)threadRunner;
    th.stack_size = stackSize > 0 ? stackSize : 0x10000;
    th.stack = (void*)malloc(th.stack_size);
    int p = (initPriority <= 0) ? 32 : initPriority;
    if (p > 32) p = 32;
    th.initial_priority = p;
    th.gp_reg = &_gp;
    s32 thid = CreateThread(&th);
    if (thid > 0) {
        for (int i = 0; i < MAX_COMPAT_THREADS; i++) {
            if (s_compatThreads[i].thid == 0 || s_compatThreads[i].thid == thid) {
                s_compatThreads[i].thid = thid;
                s_compatThreads[i].entry = entry;
                s_compatThreads[i].stack = th.stack;
                s_compatThreads[i].stackSize = th.stack_size;
                break;
            }
        }
    }
    return thid;
#else
    (void)name; (void)entry; (void)initPriority; (void)stackSize; (void)attr; (void)option;
    return 1;
#endif
}

int sceKernelStartThread(SceUID thid, SceSize arglen, void* argp) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    SceKernelThreadEntry entry = NULL;
    for (int i = 0; i < MAX_COMPAT_THREADS; i++) {
        if (s_compatThreads[i].thid == thid) {
            entry = s_compatThreads[i].entry;
            break;
        }
    }
    ThreadExecContext* ctx = (ThreadExecContext*)malloc(sizeof(ThreadExecContext));
    if (ctx) {
        ctx->entry = entry;
        ctx->arglen = arglen;
        ctx->argp = argp;
    }
    return StartThread(thid, ctx);
#else
    (void)thid; (void)arglen; (void)argp;
    return 0;
#endif
}

int sceKernelExitDeleteThread(int status) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    (void)status;
    ExitDeleteThread();
    return 0;
#else
    (void)status;
    return 0;
#endif
}

// --- Phase 5: PS2 File I/O, Memory Card & USB Storage Layer ---

#if defined(PLATFORM_PS2) || defined(__PS2__)
static bool s_iopInitialized = false;
static char s_padBuf[2][256] __attribute__((aligned(64)));
static bool s_padInitialized = false;
static bool s_padPortOpened[2] = {false, false};
static bool s_padDualShockSet[2] = {false, false};

// Analog calibration
static bool s_calibrated[2] = {false, false};
static unsigned char s_centerLX[2] = {128, 128};
static unsigned char s_centerLY[2] = {128, 128};
static unsigned char s_centerRX[2] = {128, 128};
static unsigned char s_centerRY[2] = {128, 128};
static int s_calibSamples[2] = {0, 0};
static int s_calibWarmup[2] = {0, 0};
static bool s_calibHaveRef[2] = {false, false};
static unsigned char s_refLX[2] = {128, 128};
static unsigned char s_refLY[2] = {128, 128};
static unsigned char s_refRX[2] = {128, 128};
static unsigned char s_refRY[2] = {128, 128};
static int s_sumLX[2] = {0, 0}, s_sumLY[2] = {0, 0};
static int s_sumRX[2] = {0, 0}, s_sumRY[2] = {0, 0};

static void resetPadCalibration(int port) {
    s_calibrated[port] = false;
    s_calibSamples[port] = 0;
    s_calibWarmup[port] = 0;
    s_calibHaveRef[port] = false;
    s_refLX[port] = s_refLY[port] = s_refRX[port] = s_refRY[port] = 128;
    s_centerLX[port] = s_centerLY[port] = s_centerRX[port] = s_centerRY[port] = 128;
    s_sumLX[port] = s_sumLY[port] = s_sumRX[port] = s_sumRY[port] = 0;
}

// Shared memory-card serialization lock and DMA-safe bounce buffer.
static SceUID s_mcIoLock = -1;
static unsigned char s_mcBounce[65536] __attribute__((aligned(64)));

static void ps2McIoLock() {
    if (s_mcIoLock < 0) {
        s_mcIoLock = sceKernelCreateSema("mcIoLock", 0, 1, 1, NULL);
    }
    if (s_mcIoLock >= 0) sceKernelWaitSema(s_mcIoLock, 1, NULL);
}

static void ps2McIoUnlock() {
    if (s_mcIoLock >= 0) sceKernelSignalSema(s_mcIoLock, 1);
}

static int ps2McSyncWait() {
    int cmd = 0;
    int result = -1;
    mcSync(MC_WAIT, &cmd, &result);
    return result;
}

extern "C" void ps2InitIop(void) {
    if (s_iopInitialized) return;

    SifInitRpc(0);
    SifLoadFileInit();

    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();
    sbv_patch_fileio();

    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:PADMAN", 0, NULL);
    SifLoadModule("rom0:MCMAN", 0, NULL);
    SifLoadModule("rom0:MCSERV", 0, NULL);

    mcInit(MC_TYPE_MC);

    padInit(0);
    if (padPortOpen(0, 0, s_padBuf[0]) != 0) s_padPortOpened[0] = true;
    if (padPortOpen(1, 0, s_padBuf[1]) != 0) s_padPortOpened[1] = true;

    // Load USB mass storage drivers into IOP
    int mod_res = 0;
    if (g_usbd_irx_size > 0 && g_usbd_irx) {
        SifExecModuleBuffer((void*)g_usbd_irx, g_usbd_irx_size, 0, NULL, &mod_res);
    }
    if (g_usbhdfsd_irx_size > 0 && g_usbhdfsd_irx) {
        SifExecModuleBuffer((void*)g_usbhdfsd_irx, g_usbhdfsd_irx_size, 0, NULL, &mod_res);
    }

    s_iopInitialized = true;
    s_padInitialized = true;
}

static void ps2InitPad(void) {
    ps2InitIop();
}

extern "C" bool ps2McIsReady(int port, int slot) {
    ps2InitIop();
    for (int retry = 0; retry < 20; retry++) {
        int type = 0, freeClusters = 0, format = 0;
        int req = mcGetInfo(port, slot, &type, &freeClusters, &format);
        if (req >= 0) {
            int result = ps2McSyncWait();
            if (result == -1) {
                mcGetInfo(port, slot, &type, &freeClusters, &format);
                result = ps2McSyncWait();
            }
            if ((result == 0 || result == -1) && format != 0) return true;
            if (result == -2) return false; // inserted card is unformatted
        }
        sceKernelDelayThread(50 * 1000);
    }
    return false;
}

extern "C" int ps2McGetFreeKB(int port, int slot) {
    ps2InitIop();
    int type = 0, freeClusters = 0, format = 0;
    if (mcGetInfo(port, slot, &type, &freeClusters, &format) < 0) return -1;
    int result = ps2McSyncWait();
    if (result == -1) {
        mcGetInfo(port, slot, &type, &freeClusters, &format);
        result = ps2McSyncWait();
    }
    if (result != 0 && result != -1) return -1;
    return freeClusters;
}

extern "C" bool ps2McFormat(int port, int slot) {
    ps2InitIop();
    if (mcFormat(port, slot) < 0) return false;
    int cmd = 0, result = -1;
    mcSync(MC_WAIT, &cmd, &result);
    return result >= 0;
}

extern "C" bool ps2McCreateIconSys(int port, int slot, const char* dirName) {
    ps2InitIop();
    ps2McIoLock();
    int req = mcMkDir(port, slot, dirName);
    if (req >= 0) ps2McSyncWait();

    static mcIcon icon __attribute__((aligned(64)));
    memset(&icon, 0, sizeof(icon));
    memcpy(icon.head, "PS2D", 4);
    icon.type = MCICON_TYPE_SAVED_DATA;
    icon.nlOffset = 16;
    icon.trans = 0x60;

    for (int i = 0; i < 4; i++) {
        icon.bgCol[i][0] = 34;
        icon.bgCol[i][1] = 68;
        icon.bgCol[i][2] = 34;
        icon.bgCol[i][3] = 128;
    }

    icon.lightDir[0][0] = 0.5f; icon.lightDir[0][1] = 0.5f; icon.lightDir[0][2] = 0.5f; icon.lightDir[0][3] = 0.0f;
    icon.lightCol[0][0] = 0.8f; icon.lightCol[0][1] = 0.8f; icon.lightCol[0][2] = 0.8f; icon.lightCol[0][3] = 1.0f;
    icon.lightAmbient[0] = 0.5f; icon.lightAmbient[1] = 0.5f; icon.lightAmbient[2] = 0.5f; icon.lightAmbient[3] = 1.0f;

    static const unsigned short s_titleSJIS[] = {
        0x826C, 0x8289, 0x828E, 0x8285, 0x8283, 0x8292, 0x8281, 0x8286, 0x8294, // Minecraft
        0x8140, // space
        0x826F, 0x8264, // PE
        0x0000
    };
    memcpy(icon.title, s_titleSJIS, sizeof(s_titleSJIS));
    strncpy((char*)icon.view, "icon.icn", sizeof(icon.view) - 1);
    strncpy((char*)icon.copy, "icon.icn", sizeof(icon.copy) - 1);
    strncpy((char*)icon.del,  "icon.icn", sizeof(icon.del) - 1);

    char iconPath[160];
    snprintf(iconPath, sizeof(iconPath), "%s/icon.sys", dirName);
    SyncDCache(&icon, (char*)&icon + sizeof(icon));
    int openReq = mcOpen(port, slot, iconPath, MC_MODE_CREAT | MC_MODE_RDWR | MC_MODE_TRUNC);
    int actualFd = (openReq >= 0) ? ps2McSyncWait() : -1;
    if (actualFd < 0) {
        ps2McIoUnlock();
        return false;
    }
    int writeReq = mcWrite(actualFd, &icon, sizeof(icon));
    int writeRes = (writeReq >= 0) ? ps2McSyncWait() : -1;
    int flushReq = mcFlush(actualFd);
    if (flushReq >= 0) ps2McSyncWait();
    int closeReq = mcClose(actualFd);
    if (closeReq >= 0) ps2McSyncWait();
    ps2McIoUnlock();
    return writeRes >= 0;
}

static bool isMcPath(const char* path, int* outPort, int* outSlot) {
    if (!path) return false;
    if (strncmp(path, "mc0:", 4) == 0 || strncmp(path, "mc0:/", 5) == 0) {
        if (outPort) *outPort = 0;
        if (outSlot) *outSlot = 0;
        return true;
    }
    if (strncmp(path, "mc1:", 4) == 0 || strncmp(path, "mc1:/", 5) == 0) {
        if (outPort) *outPort = 1;
        if (outSlot) *outSlot = 0;
        return true;
    }
    return false;
}

static void translateToMcPath(const char* inPath, char* outCardPath, size_t cap) {
    if (!inPath || !outCardPath || cap == 0) return;
    const char* p = inPath;
    if (strncmp(p, "mc0:", 4) == 0 || strncmp(p, "mc1:", 4) == 0) p += 4;
    while (*p == '/') p++;

    size_t written = 0;
    outCardPath[written++] = '/';

    const char* sep = strchr(p, '/');
    if (!sep) {
        strncpy(outCardPath + 1, p, cap - 2);
        outCardPath[cap - 1] = '\0';
        return;
    }

    size_t dirLen = (size_t)(sep - p);
    if (dirLen > cap - 3) dirLen = cap - 3;
    memcpy(outCardPath + written, p, dirLen);
    written += dirLen;
    outCardPath[written++] = '/';

    p = sep + 1;
    while (*p && written < cap - 1) {
        if (*p == '/' || *p == '\\') {
            outCardPath[written++] = '_';
        } else {
            outCardPath[written++] = *p;
        }
        p++;
    }
    outCardPath[written] = '\0';
}

#define MC_FD_BASE 0x1000
#define MAX_MC_FILES 16
struct McFileDesc {
    bool inUse;
    int mcFd;
    int port;
    int slot;
};
static McFileDesc s_mcFiles[MAX_MC_FILES];

#define MC_DIR_BASE 0x2000
#define MAX_MC_DIRS 8
#define MC_DIR_MAX_ENTRIES 64
struct McDirDesc {
    bool inUse;
    int port;
    int slot;
    int totalEntries;
    int currentIndex;
    sceMcTblGetDir entries[MC_DIR_MAX_ENTRIES];
};
static McDirDesc s_mcDirs[MAX_MC_DIRS];

static int mcListDirectory(int port, int slot, const char* cardPath,
                           sceMcTblGetDir* out, int maxEntries) {
    if (!out || maxEntries <= 0) return -1;
    char query[300];
    if (!cardPath || cardPath[0] == '\0' || strcmp(cardPath, "/") == 0) {
        snprintf(query, sizeof(query), "/*");
    } else {
        snprintf(query, sizeof(query), "%s/*", cardPath);
    }
    ps2McIoLock();
    int req = mcGetDir(port, slot, query, 0, maxEntries, out);
    int result = (req >= 0) ? ps2McSyncWait() : -1;
    ps2McIoUnlock();
    if (result < 0) return -1;
    if (result > maxEntries) result = maxEntries;
    return result;
}

static void mcFillIoStat(SceIoStat* dst, const sceMcTblGetDir* e) {
    if (!dst || !e) return;
    memset(dst, 0, sizeof(SceIoStat));
    dst->st_size = (int64_t)e->FileSizeByte;
    dst->st_mode = 0777;
    if (e->AttrFile & MC_ATTR_SUBDIR) dst->st_mode |= FIO_S_IFDIR;
    dst->sce_st_mtime.year = e->_Modify.Year;
    dst->sce_st_mtime.month = e->_Modify.Month;
    dst->sce_st_mtime.day = e->_Modify.Day;
    dst->sce_st_mtime.hour = e->_Modify.Hour;
    dst->sce_st_mtime.minute = e->_Modify.Min;
    dst->sce_st_mtime.second = e->_Modify.Sec;
}

static bool mcFindEntry(int port, int slot, const char* cardPath, sceMcTblGetDir* outEntry) {
    if (!cardPath || strcmp(cardPath, "/") == 0) return false;
    const char* slash = strrchr(cardPath, '/');
    if (!slash) return false;
    char parent[256];
    if (slash == cardPath) {
        strcpy(parent, "/");
    } else {
        size_t n = (size_t)(slash - cardPath);
        if (n >= sizeof(parent)) return false;
        memcpy(parent, cardPath, n);
        parent[n] = '\0';
    }
    const char* base = slash + 1;
    static sceMcTblGetDir entries[MC_DIR_MAX_ENTRIES] __attribute__((aligned(64)));
    int count = mcListDirectory(port, slot, parent, entries, MC_DIR_MAX_ENTRIES);
    if (count <= 0) return false;
    for (int i = 0; i < count; i++) {
        if (strcmp((const char*)entries[i].EntryName, base) == 0) {
            if (outEntry) *outEntry = entries[i];
            return true;
        }
    }
    return false;
}

static int mcCreateDirectories(int port, int slot, const char* cardPath) {
    if (!cardPath || cardPath[0] == '\0' || strcmp(cardPath, "/") == 0) return 0;
    char tmp[256];
    strncpy(tmp, cardPath, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    for (char* p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        ps2McIoLock();
        int req = mcMkDir(port, slot, tmp);
        if (req >= 0) ps2McSyncWait();
        ps2McIoUnlock();
        *p = '/';
    }
    ps2McIoLock();
    int req = mcMkDir(port, slot, tmp);
    int result = (req >= 0) ? ps2McSyncWait() : -1;
    ps2McIoUnlock();
    return result >= 0 ? 0 : 0; // existing directory is okay
}

// --- assets.pak read-only integration ---
#define PAK_FD_BASE 0x3000
#define MAX_PAK_FILES 16
struct PakFdDesc {
    bool inUse;
    int fd;
    unsigned int dataOffset;
    unsigned int size;
    unsigned int pos;
};
static PakFdDesc s_pakFiles[MAX_PAK_FILES];

#define PAK_DIR_BASE 0x4000
#define MAX_PAK_DIRS 8
struct PakDirDesc {
    bool inUse;
    std::string key;
    std::vector<std::string> children;
    size_t index;
};
static PakDirDesc* pakDirTable() {
    static PakDirDesc dirs[MAX_PAK_DIRS];
    return dirs;
}
#endif // PLATFORM_PS2

static int translateFlags(int pspFlags) {
    int flags = 0;
    if ((pspFlags & 3) == PSP_O_RDONLY) flags |= O_RDONLY;
    else if ((pspFlags & 3) == PSP_O_WRONLY) flags |= O_WRONLY;
    else if ((pspFlags & 3) == PSP_O_RDWR) flags |= O_RDWR;

    if (pspFlags & PSP_O_CREAT)  flags |= O_CREAT;
    if (pspFlags & PSP_O_TRUNC)  flags |= O_TRUNC;
    if (pspFlags & PSP_O_APPEND) flags |= O_APPEND;
    return flags;
}

SceUID sceIoOpen(const char* file, int flags, int mode) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if ((flags & (PSP_O_WRONLY | PSP_O_RDWR | PSP_O_CREAT | PSP_O_TRUNC | PSP_O_APPEND)) == 0) {
        char key[512];
        if (file && AssetPak::resolvePathToKey(file, key, sizeof(key))) {
            unsigned int dataOffset = 0, size = 0;
            int pfd = AssetPak::openReadFd(key, &dataOffset, &size);
            if (pfd >= 0) {
                for (int i = 0; i < MAX_PAK_FILES; i++) {
                    if (!s_pakFiles[i].inUse) {
                        s_pakFiles[i].inUse = true;
                        s_pakFiles[i].fd = pfd;
                        s_pakFiles[i].dataOffset = dataOffset;
                        s_pakFiles[i].size = size;
                        s_pakFiles[i].pos = 0;
                        return PAK_FD_BASE + i;
                    }
                }
                ::close(pfd);
                return -1;
            }
        }
    }
    int port = 0, slot = 0;
    if (isMcPath(file, &port, &slot)) {
        ps2InitIop();
        char cardPath[256];
        translateToMcPath(file, cardPath, sizeof(cardPath));

        int mcMode = 0;
        if ((flags & PSP_O_RDWR) == PSP_O_RDWR) mcMode |= MC_MODE_RDWR;
        else if (flags & PSP_O_WRONLY) mcMode |= MC_MODE_WRONLY;
        else mcMode |= MC_MODE_RDONLY;

        if (flags & PSP_O_CREAT) mcMode |= MC_MODE_CREAT;
        if (flags & PSP_O_TRUNC) mcMode |= MC_MODE_TRUNC;

        ps2McIoLock();
        int req = mcOpen(port, slot, cardPath, mcMode);
        int result = (req >= 0) ? ps2McSyncWait() : -1;
        if (result < 0) {
            ps2McIoUnlock();
            return -1;
        }

        for (int i = 0; i < MAX_MC_FILES; i++) {
            if (!s_mcFiles[i].inUse) {
                s_mcFiles[i].inUse = true;
                s_mcFiles[i].mcFd = result;
                s_mcFiles[i].port = port;
                s_mcFiles[i].slot = slot;
                ps2McIoUnlock();
                return MC_FD_BASE + i;
            }
        }
        int closeReq = mcClose(result);
        if (closeReq >= 0) ps2McSyncWait();
        ps2McIoUnlock();
        return -1;
    }
#endif
    return open(file, translateFlags(flags), mode);
}

int sceIoClose(SceUID fd) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (fd >= PAK_FD_BASE && fd < PAK_FD_BASE + MAX_PAK_FILES) {
        int idx = fd - PAK_FD_BASE;
        if (!s_pakFiles[idx].inUse) return -1;
        ::close(s_pakFiles[idx].fd);
        s_pakFiles[idx].inUse = false;
        s_pakFiles[idx].fd = -1;
        return 0;
    }
    if (fd >= MC_FD_BASE && fd < MC_FD_BASE + MAX_MC_FILES) {
        int idx = fd - MC_FD_BASE;
        if (s_mcFiles[idx].inUse) {
            ps2McIoLock();
            int flushReq = mcFlush(s_mcFiles[idx].mcFd);
            if (flushReq >= 0) ps2McSyncWait();
            int closeReq = mcClose(s_mcFiles[idx].mcFd);
            int closeRes = (closeReq >= 0) ? ps2McSyncWait() : -1;
            ps2McIoUnlock();
            s_mcFiles[idx].inUse = false;
            return closeRes < 0 ? -1 : 0;
        }
        return -1;
    }
#endif
    return close(fd);
}

int sceIoRead(SceUID fd, void* data, int size) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (fd >= PAK_FD_BASE && fd < PAK_FD_BASE + MAX_PAK_FILES) {
        int idx = fd - PAK_FD_BASE;
        PakFdDesc& f = s_pakFiles[idx];
        if (!f.inUse || size < 0 || (!data && size > 0)) return -1;
        if (size == 0 || f.pos >= f.size) return 0;
        unsigned int want = f.size - f.pos;
        if (want > (unsigned int)size) want = (unsigned int)size;
        if (::lseek(f.fd, (off_t)(f.dataOffset + f.pos), SEEK_SET) < 0) return -1;
        char* dst = (char*)data;
        int total = 0;
        while ((unsigned int)total < want) {
            int got = (int)::read(f.fd, dst + total, (int)(want - (unsigned int)total));
            if (got < 0) return total > 0 ? total : -1;
            if (got == 0) break;
            total += got;
        }
        f.pos += (unsigned int)total;
        return total;
    }
    if (fd >= MC_FD_BASE && fd < MC_FD_BASE + MAX_MC_FILES) {
        int idx = fd - MC_FD_BASE;
        if (!s_mcFiles[idx].inUse || size < 0 || (!data && size > 0)) return -1;
        if (size == 0) return 0;
        ps2McIoLock();
        int total = 0;
        char* dst = (char*)data;
        while (total < size) {
            int chunk = size - total;
            if (chunk > (int)sizeof(s_mcBounce)) chunk = (int)sizeof(s_mcBounce);
            int req = mcRead(s_mcFiles[idx].mcFd, s_mcBounce, chunk);
        int got = (req >= 0) ? ps2McSyncWait() : -1;
            if (got < 0) {
                total = total > 0 ? total : -1;
                break;
            }
            if (got == 0) break;
            if (got > chunk) got = chunk;
            memcpy(dst + total, s_mcBounce, (size_t)got);
            total += got;
            if (got < chunk) break;
        }
        ps2McIoUnlock();
        return total;
    }
#endif
    return read(fd, data, size);
}

int sceIoWrite(SceUID fd, const void* data, int size) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (fd >= PAK_FD_BASE && fd < PAK_FD_BASE + MAX_PAK_FILES) return -1;
    if (fd >= MC_FD_BASE && fd < MC_FD_BASE + MAX_MC_FILES) {
        int idx = fd - MC_FD_BASE;
        if (!s_mcFiles[idx].inUse || size < 0 || (!data && size > 0)) return -1;
        if (size == 0) return 0;
        ps2McIoLock();
        int total = 0;
        const char* src = (const char*)data;
        while (total < size) {
            int chunk = size - total;
            if (chunk > (int)sizeof(s_mcBounce)) chunk = (int)sizeof(s_mcBounce);
            memcpy(s_mcBounce, src + total, (size_t)chunk);
            int req = mcWrite(s_mcFiles[idx].mcFd, s_mcBounce, chunk);
        int written = (req >= 0) ? ps2McSyncWait() : -1;
            if (written <= 0) {
                total = total > 0 ? total : -1;
                break;
            }
            if (written > chunk) written = chunk;
            total += written;
        }
        ps2McIoUnlock();
        return total;
    }
#endif
    return write(fd, data, size);
}

int64_t sceIoLseek(SceUID fd, int64_t offset, int whence) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (fd >= PAK_FD_BASE && fd < PAK_FD_BASE + MAX_PAK_FILES) {
        int idx = fd - PAK_FD_BASE;
        PakFdDesc& f = s_pakFiles[idx];
        if (!f.inUse) return -1;
        int64_t base = 0;
        if (whence == PSP_SEEK_CUR) base = (int64_t)f.pos;
        else if (whence == PSP_SEEK_END) base = (int64_t)f.size;
        else if (whence != PSP_SEEK_SET) return -1;
        int64_t target = base + offset;
        if (target < 0 || target > (int64_t)f.size) return -1;
        f.pos = (unsigned int)target;
        return target;
    }
    if (fd >= MC_FD_BASE && fd < MC_FD_BASE + MAX_MC_FILES) {
        int idx = fd - MC_FD_BASE;
        if (!s_mcFiles[idx].inUse) return -1;
        int orig = SEEK_SET;
        if (whence == PSP_SEEK_CUR) orig = SEEK_CUR;
        else if (whence == PSP_SEEK_END) orig = SEEK_END;
        ps2McIoLock();
        int req = mcSeek(s_mcFiles[idx].mcFd, (int)offset, orig);
        int result = (req >= 0) ? ps2McSyncWait() : -1;
        ps2McIoUnlock();
        return (int64_t)result;
    }
#endif
    int w = SEEK_SET;
    if (whence == PSP_SEEK_CUR) w = SEEK_CUR;
    else if (whence == PSP_SEEK_END) w = SEEK_END;
    return lseek(fd, (off_t)offset, w);
}

int sceIoLseek32(SceUID fd, int offset, int whence) {
    return (int)sceIoLseek(fd, offset, whence);
}

int sceIoRemove(const char* file) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    int port = 0, slot = 0;
    if (isMcPath(file, &port, &slot)) {
        ps2InitIop();
        char cardPath[256];
        translateToMcPath(file, cardPath, sizeof(cardPath));
        ps2McIoLock();
        int req = mcDelete(port, slot, cardPath);
        int result = (req >= 0) ? ps2McSyncWait() : -1;
        ps2McIoUnlock();
        return result >= 0 ? 0 : -1;
    }
#endif
    return remove(file);
}

int sceIoMkdir(const char* dir, int mode) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    int port = 0, slot = 0;
    if (isMcPath(dir, &port, &slot)) {
        ps2InitIop();
        char cardPath[256];
        translateToMcPath(dir, cardPath, sizeof(cardPath));
        return mcCreateDirectories(port, slot, cardPath);
    }
#endif
    return mkdir(dir, mode);
}

int sceIoRmdir(const char* dir) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    int port = 0, slot = 0;
    if (isMcPath(dir, &port, &slot)) {
        ps2InitIop();
        char cardPath[256];
        translateToMcPath(dir, cardPath, sizeof(cardPath));
        if (strcmp(cardPath, "/") == 0) return 0;
        ps2McIoLock();
        int req = mcDelete(port, slot, cardPath);
        int result = (req >= 0) ? ps2McSyncWait() : -1;
        ps2McIoUnlock();
        return result >= 0 ? 0 : -1;
    }
#endif
    return rmdir(dir);
}

int sceIoGetstat(const char* file, SceIoStat* statbuf) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    int port = 0, slot = 0;
    if (isMcPath(file, &port, &slot)) {
        ps2InitIop();
        char cardPath[256];
        translateToMcPath(file, cardPath, sizeof(cardPath));
        if (!statbuf) return 0;
        if (!cardPath[0] || strcmp(cardPath, "/") == 0) {
            memset(statbuf, 0, sizeof(SceIoStat));
            statbuf->st_mode = 0777 | FIO_S_IFDIR;
            return 0;
        }
        sceMcTblGetDir dirEntry;
        memset(&dirEntry, 0, sizeof(dirEntry));
        if (mcFindEntry(port, slot, cardPath, &dirEntry)) {
            mcFillIoStat(statbuf, &dirEntry);
            return 0;
        }
        return -1;
    }
    {
        char key[512];
        if (file && AssetPak::resolvePathToKey(file, key, sizeof(key))) {
            unsigned int entrySize = 0;
            if (AssetPak::findEntry(key, NULL, &entrySize)) {
                if (statbuf) {
                    memset(statbuf, 0, sizeof(SceIoStat));
                    statbuf->st_mode = 0777u;
                    statbuf->st_size = (int64_t)entrySize;
                }
                return 0;
            }
            if (AssetPak::isDirectory(key)) {
                if (statbuf) {
                    memset(statbuf, 0, sizeof(SceIoStat));
                    statbuf->st_mode = 0777u | FIO_S_IFDIR;
                    statbuf->st_size = 0;
                }
                return 0;
            }
        }
    }
#endif
    struct stat st;
    if (stat(file, &st) != 0) return -1;
    if (statbuf) {
        memset(statbuf, 0, sizeof(SceIoStat));
        statbuf->st_mode = (unsigned int)st.st_mode;
        statbuf->st_size = (int64_t)st.st_size;
        bool isDir = S_ISDIR(st.st_mode);
        if (!isDir) {
            DIR* d = opendir(file);
            if (d) { closedir(d); isDir = true; }
        }
        if (isDir) statbuf->st_mode |= FIO_S_IFDIR;
        struct tm* lt = localtime(&st.st_mtime);
        if (lt) {
            statbuf->sce_st_mtime.year = (unsigned short)(lt->tm_year + 1900);
            statbuf->sce_st_mtime.month = (unsigned short)(lt->tm_mon + 1);
            statbuf->sce_st_mtime.day = (unsigned short)lt->tm_mday;
            statbuf->sce_st_mtime.hour = (unsigned short)lt->tm_hour;
            statbuf->sce_st_mtime.minute = (unsigned short)lt->tm_min;
            statbuf->sce_st_mtime.second = (unsigned short)lt->tm_sec;
        }
    }
    return 0;
}

#define MAX_OPEN_DIRS 16
static DIR* g_openDirs[MAX_OPEN_DIRS];
static char g_openDirPaths[MAX_OPEN_DIRS][320];

SceUID sceIoDopen(const char* dir) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    int port = 0, slot = 0;
    if (isMcPath(dir, &port, &slot)) {
        ps2InitIop();
        char cardPath[256];
        translateToMcPath(dir, cardPath, sizeof(cardPath));

        for (int i = 0; i < MAX_MC_DIRS; i++) {
            if (!s_mcDirs[i].inUse) {
                int count = mcListDirectory(port, slot, cardPath,
                                            s_mcDirs[i].entries, MC_DIR_MAX_ENTRIES);
                if (count < 0) return -1;
                s_mcDirs[i].inUse = true;
                s_mcDirs[i].port = port;
                s_mcDirs[i].slot = slot;
                s_mcDirs[i].totalEntries = count;
                s_mcDirs[i].currentIndex = 0;
                return MC_DIR_BASE + i;
            }
        }
        return -1;
    }
    {
        char key[512];
        std::vector<std::string> children;
        if (dir && AssetPak::resolvePathToKey(dir, key, sizeof(key)) &&
            !AssetPak::findEntry(key, NULL, NULL) &&
            AssetPak::listChildren(key, children) && !children.empty()) {
            PakDirDesc* dirs = pakDirTable();
            for (int i = 0; i < MAX_PAK_DIRS; i++) {
                if (!dirs[i].inUse) {
                    dirs[i].inUse = true;
                    dirs[i].key = key;
                    dirs[i].children.swap(children);
                    dirs[i].index = 0;
                    return PAK_DIR_BASE + i;
                }
            }
            return -1;
        }
    }
#endif
    DIR* d = opendir(dir);
    if (!d) return -1;
    for (int i = 0; i < MAX_OPEN_DIRS; i++) {
        if (!g_openDirs[i]) {
            g_openDirs[i] = d;
            strncpy(g_openDirPaths[i], dir, sizeof(g_openDirPaths[i]) - 1);
            g_openDirPaths[i][sizeof(g_openDirPaths[i]) - 1] = '\0';
            return i + 1;
        }
    }
    closedir(d);
    return -1;
}

int sceIoDread(SceUID fd, SceIoDirent* entry) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (fd >= PAK_DIR_BASE && fd < PAK_DIR_BASE + MAX_PAK_DIRS) {
        int idx = fd - PAK_DIR_BASE;
        PakDirDesc* dirs = pakDirTable();
        PakDirDesc& d = dirs[idx];
        if (!d.inUse || !entry) return -1;
        if (d.index >= d.children.size()) return 0;
        std::string child = d.children[d.index++];
        memset(entry, 0, sizeof(SceIoDirent));
        strncpy(entry->d_name, child.c_str(), sizeof(entry->d_name) - 1);
        std::string full;
        if (!d.key.empty()) { full = d.key; full.push_back('/'); }
        full += child;
        unsigned int entrySize = 0;
        bool isDir = false;
        if (!AssetPak::findEntry(full.c_str(), NULL, &entrySize))
            isDir = AssetPak::isDirectory(full.c_str());
        entry->d_stat.st_mode = 0777u | (isDir ? FIO_S_IFDIR : 0);
        entry->d_stat.st_size = (int64_t)entrySize;
        return 1;
    }
    if (fd >= MC_DIR_BASE && fd < MC_DIR_BASE + MAX_MC_DIRS) {
        int idx = fd - MC_DIR_BASE;
        if (!s_mcDirs[idx].inUse || !entry) return -1;

        while (s_mcDirs[idx].currentIndex < s_mcDirs[idx].totalEntries) {
            sceMcTblGetDir* e = &s_mcDirs[idx].entries[s_mcDirs[idx].currentIndex++];
            const char* ename = (const char*)e->EntryName;
            if (strcmp(ename, ".") == 0 || strcmp(ename, "..") == 0) continue;

            memset(entry, 0, sizeof(SceIoDirent));
            strncpy(entry->d_name, ename, sizeof(entry->d_name) - 1);
            mcFillIoStat(&entry->d_stat, e);
            return 1;
        }
        return 0;
    }
#endif
    int idx = fd - 1;
    if (idx < 0 || idx >= MAX_OPEN_DIRS || !g_openDirs[idx]) return -1;
    struct dirent* de = readdir(g_openDirs[idx]);
    if (!de) return 0;
    if (entry) {
        memset(entry, 0, sizeof(SceIoDirent));
        strncpy(entry->d_name, de->d_name, sizeof(entry->d_name) - 1);
        char full[640];
        const char* base = g_openDirPaths[idx];
        size_t blen = strlen(base);
        if (blen > 0 && base[blen - 1] == '/')
            snprintf(full, sizeof(full), "%s%s", base, de->d_name);
        else
            snprintf(full, sizeof(full), "%s/%s", base, de->d_name);
        bool isDir = false;
        DIR* probe = opendir(full);
        if (probe) { closedir(probe); isDir = true; }
        struct stat st;
        if (stat(full, &st) == 0) {
            entry->d_stat.st_size = (int64_t)st.st_size;
            if (S_ISDIR(st.st_mode)) isDir = true;
            struct tm* lt = localtime(&st.st_mtime);
            if (lt) {
                entry->d_stat.sce_st_mtime.year = (unsigned short)(lt->tm_year + 1900);
                entry->d_stat.sce_st_mtime.month = (unsigned short)(lt->tm_mon + 1);
                entry->d_stat.sce_st_mtime.day = (unsigned short)lt->tm_mday;
                entry->d_stat.sce_st_mtime.hour = (unsigned short)lt->tm_hour;
                entry->d_stat.sce_st_mtime.minute = (unsigned short)lt->tm_min;
                entry->d_stat.sce_st_mtime.second = (unsigned short)lt->tm_sec;
            }
        }
        entry->d_stat.st_mode = 0777 | (isDir ? FIO_S_IFDIR : 0);
    }
    return 1;
}

int sceIoDclose(SceUID fd) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    if (fd >= PAK_DIR_BASE && fd < PAK_DIR_BASE + MAX_PAK_DIRS) {
        int idx = fd - PAK_DIR_BASE;
        PakDirDesc* dirs = pakDirTable();
        if (!dirs[idx].inUse) return -1;
        dirs[idx].inUse = false;
        dirs[idx].key.clear();
        dirs[idx].children.clear();
        dirs[idx].index = 0;
        return 0;
    }
    if (fd >= MC_DIR_BASE && fd < MC_DIR_BASE + MAX_MC_DIRS) {
        int idx = fd - MC_DIR_BASE;
        if (s_mcDirs[idx].inUse) {
            s_mcDirs[idx].inUse = false;
            return 0;
        }
        return -1;
    }
#endif
    int idx = fd - 1;
    if (idx < 0 || idx >= MAX_OPEN_DIRS || !g_openDirs[idx]) return -1;
    closedir(g_openDirs[idx]);
    g_openDirs[idx] = NULL;
    g_openDirPaths[idx][0] = '\0';
    return 0;
}

// --- PS2 C Runtime File wrappers for Memory Card / Mass / Host ---
#if defined(PLATFORM_PS2) || defined(__PS2__)
struct Ps2McCookie {
    int fd;
    int port;
    int slot;
    bool readable;
    bool writable;
};

static ssize_t ps2McCookieRead(void* cookie, char* buf, size_t size) {
    Ps2McCookie* c = (Ps2McCookie*)cookie;
    if (!c || !c->readable || (!buf && size > 0)) return -1;
    if (size == 0) return 0;

    ps2McIoLock();
    size_t total = 0;
    while (total < size) {
        size_t chunk = size - total;
        if (chunk > sizeof(s_mcBounce)) chunk = sizeof(s_mcBounce);
        int req = mcRead(c->fd, s_mcBounce, (int)chunk);
        int got = (req >= 0) ? ps2McSyncWait() : -1;
        if (got < 0) {
            ps2McIoUnlock();
            return total > 0 ? (ssize_t)total : -1;
        }
        if (got == 0) break;
        if ((size_t)got > chunk) got = (int)chunk;
        memcpy(buf + total, s_mcBounce, (size_t)got);
        total += (size_t)got;
    }
    ps2McIoUnlock();
    return (ssize_t)total;
}

static ssize_t ps2McCookieWrite(void* cookie, const char* buf, size_t size) {
    Ps2McCookie* c = (Ps2McCookie*)cookie;
    if (!c || !c->writable || (!buf && size > 0)) return -1;
    if (size == 0) return 0;

    ps2McIoLock();
    size_t total = 0;
    while (total < size) {
        size_t chunk = size - total;
        if (chunk > sizeof(s_mcBounce)) chunk = sizeof(s_mcBounce);
        memcpy(s_mcBounce, buf + total, chunk);
        int req = mcWrite(c->fd, s_mcBounce, (int)chunk);
        int written = (req >= 0) ? ps2McSyncWait() : -1;
        if (written <= 0) {
            ps2McIoUnlock();
            return total > 0 ? (ssize_t)total : -1;
        }
        if ((size_t)written > chunk) written = (int)chunk;
        total += (size_t)written;
    }
    ps2McIoUnlock();
    return (ssize_t)total;
}

static int ps2McCookieSeek(void* cookie, off_t* offset, int whence) {
    Ps2McCookie* c = (Ps2McCookie*)cookie;
    if (!c || !offset) return -1;
    ps2McIoLock();
    int req = mcSeek(c->fd, (int)*offset, whence);
    int result = (req >= 0) ? ps2McSyncWait() : -1;
    ps2McIoUnlock();
    if (result < 0) return -1;
    *offset = (off_t)result;
    return 0;
}

static int ps2McCookieClose(void* cookie) {
    Ps2McCookie* c = (Ps2McCookie*)cookie;
    if (!c) return -1;
    ps2McIoLock();
    int req = mcFlush(c->fd);
    if (req >= 0) ps2McSyncWait();
    int closeReq = mcClose(c->fd);
    int closeRes = (closeReq >= 0) ? ps2McSyncWait() : -1;
    ps2McIoUnlock();
    free(c);
    return closeRes < 0 ? -1 : 0;
}

struct Ps2PakCookie {
    int fd;
    unsigned int dataOffset;
    unsigned int size;
    unsigned int pos;
};

static ssize_t ps2PakCookieRead(void* cookie, char* buf, size_t size) {
    Ps2PakCookie* c = (Ps2PakCookie*)cookie;
    if (!c || c->fd < 0 || (!buf && size > 0)) return -1;
    if (size == 0 || c->pos >= c->size) return 0;
    if (size > (size_t)(c->size - c->pos)) size = (size_t)(c->size - c->pos);
    if (::lseek(c->fd, (off_t)(c->dataOffset + c->pos), SEEK_SET) < 0) return -1;
    ssize_t total = 0;
    while ((size_t)total < size) {
        ssize_t got = ::read(c->fd, buf + total, size - (size_t)total);
        if (got < 0) return total > 0 ? total : -1;
        if (got == 0) break;
        total += got;
    }
    c->pos += (unsigned int)total;
    return total;
}

static int ps2PakCookieSeek(void* cookie, off_t* offset, int whence) {
    Ps2PakCookie* c = (Ps2PakCookie*)cookie;
    if (!c || !offset) return -1;
    int64_t base = 0;
    if (whence == SEEK_CUR) base = (int64_t)c->pos;
    else if (whence == SEEK_END) base = (int64_t)c->size;
    else if (whence != SEEK_SET) return -1;
    int64_t target = base + (int64_t)*offset;
    if (target < 0 || target > (int64_t)c->size) return -1;
    c->pos = (unsigned int)target;
    *offset = (off_t)target;
    return 0;
}

static int ps2PakCookieClose(void* cookie) {
    Ps2PakCookie* c = (Ps2PakCookie*)cookie;
    if (!c) return -1;
    if (c->fd >= 0) ::close(c->fd);
    free(c);
    return 0;
}

extern "C" FILE* ps2_compat_fopen(const char* path, const char* mode) {
    if (!path || !mode) return NULL;
    if (mode[0] == 'r' && strchr(mode, '+') == NULL) {
        char key[512];
        if (AssetPak::resolvePathToKey(path, key, sizeof(key))) {
            unsigned int dataOffset = 0, size = 0;
            int pfd = AssetPak::openReadFd(key, &dataOffset, &size);
            if (pfd >= 0) {
                Ps2PakCookie* cookie = (Ps2PakCookie*)malloc(sizeof(Ps2PakCookie));
                if (!cookie) {
                    ::close(pfd);
                    return NULL;
                }
                cookie->fd = pfd;
                cookie->dataOffset = dataOffset;
                cookie->size = size;
                cookie->pos = 0;

                cookie_io_functions_t funcs;
                funcs.read = ps2PakCookieRead;
                funcs.write = NULL;
                funcs.seek = ps2PakCookieSeek;
                funcs.close = ps2PakCookieClose;

                FILE* fp = fopencookie(cookie, mode, funcs);
                if (!fp) {
                    ps2PakCookieClose(cookie);
                    return NULL;
                }
                return fp;
            }
        }
    }
    int port = 0, slot = 0;
    if (isMcPath(path, &port, &slot)) {
        ps2InitIop();
        char cardPath[256];
        translateToMcPath(path, cardPath, sizeof(cardPath));

        bool plus = (strchr(mode, '+') != NULL);
        bool readable = false, writable = false, append = false;
        int mcMode = 0;

        if (mode[0] == 'r') {
            readable = true;
            writable = plus;
            mcMode = plus ? MC_MODE_RDWR : MC_MODE_RDONLY;
        } else if (mode[0] == 'w') {
            readable = plus;
            writable = true;
            mcMode = (plus ? MC_MODE_RDWR : MC_MODE_WRONLY) | MC_MODE_CREAT | MC_MODE_TRUNC;
        } else if (mode[0] == 'a') {
            readable = plus;
            writable = true;
            append = true;
            mcMode = (plus ? MC_MODE_RDWR : MC_MODE_WRONLY) | MC_MODE_CREAT;
        } else {
            return NULL;
        }

        ps2McIoLock();
        if (mode[0] == 'w') {
            int delReq = mcDelete(port, slot, cardPath);
            if (delReq >= 0) ps2McSyncWait();
        }
        int openReq = mcOpen(port, slot, cardPath, mcMode);
        int fd = (openReq >= 0) ? ps2McSyncWait() : -1;
        if (fd < 0) {
            ps2McIoUnlock();
            return NULL;
        }
        if (append) {
            int seekReq = mcSeek(fd, 0, SEEK_END);
            if (seekReq >= 0) ps2McSyncWait();
        }
        ps2McIoUnlock();

        Ps2McCookie* cookie = (Ps2McCookie*)malloc(sizeof(Ps2McCookie));
        if (!cookie) {
            ps2McIoLock();
            int closeReq = mcClose(fd);
            if (closeReq >= 0) ps2McSyncWait();
            ps2McIoUnlock();
            return NULL;
        }
        cookie->fd = fd;
        cookie->port = port;
        cookie->slot = slot;
        cookie->readable = readable;
        cookie->writable = writable;

        cookie_io_functions_t funcs;
        funcs.read = ps2McCookieRead;
        funcs.write = ps2McCookieWrite;
        funcs.seek = ps2McCookieSeek;
        funcs.close = ps2McCookieClose;

        FILE* fp = fopencookie(cookie, mode, funcs);
        if (!fp) {
            ps2McCookieClose(cookie);
            return NULL;
        }
        return fp;
    }
    return fopen(path, mode);
}

extern "C" int ps2_compat_fclose(FILE* stream) {
    if (!stream) return -1;
    return fclose(stream);
}

extern "C" int ps2_compat_remove(const char* path) {
    if (!path) return -1;
    int port = 0, slot = 0;
    if (isMcPath(path, &port, &slot)) {
        return sceIoRemove(path);
    }
    return remove(path);
}

static int ps2CopyAndDelete(const char* oldpath, const char* newpath) {
    FILE* in = ps2_compat_fopen(oldpath, "rb");
    if (!in) return -1;
    FILE* out = ps2_compat_fopen(newpath, "wb");
    if (!out) {
        ps2_compat_fclose(in);
        return -1;
    }

    unsigned char buf[4096];
    bool ok = true;
    long total = 0;
    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), in);
        if (n > 0) {
            if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
            total += (long)n;
        }
        if (n < sizeof(buf)) {
            if (ferror(in)) ok = false;
            break;
        }
    }

    if (ok && fflush(out) != 0) ok = false;
    if (ps2_compat_fclose(out) != 0) ok = false;
    if (ps2_compat_fclose(in) != 0) ok = false;
    if (!ok) {
        ps2_compat_remove(newpath);
        return -1;
    }

    FILE* verify = ps2_compat_fopen(newpath, "rb");
    if (!verify) {
        ps2_compat_remove(newpath);
        return -1;
    }
    bool verifyOk = true;
    long verifySize = 0;
    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), verify);
        verifySize += (long)n;
        if (n < sizeof(buf)) {
            if (ferror(verify)) verifyOk = false;
            break;
        }
    }
    if (verifySize != total) verifyOk = false;
    if (ps2_compat_fclose(verify) != 0) verifyOk = false;
    if (!verifyOk) {
        ps2_compat_remove(newpath);
        return -1;
    }

    // Destination is complete and verified. Some PS2 IOP drivers report an
    // error from remove() even though the file was deleted, so do not turn a
    // successful rename into a failure here.
    ps2_compat_remove(oldpath);
    return 0;
}

extern "C" int ps2_compat_rename(const char* oldpath, const char* newpath) {
    if (!oldpath || !newpath) return -1;
    int p1 = 0, s1 = 0, p2 = 0, s2 = 0;
    if (isMcPath(oldpath, &p1, &s1) || isMcPath(newpath, &p2, &s2)) {
        return ps2CopyAndDelete(oldpath, newpath);
    }
    if (rename(oldpath, newpath) == 0) return 0;
    return ps2CopyAndDelete(oldpath, newpath);
}
#endif

// --- Controller Driver (Phase 2 DualShock 2 libpad) ---
int sceCtrlSetSamplingCycle(int cycle) { (void)cycle; return 0; }
int sceCtrlSetSamplingMode(int mode) { (void)mode; return 0; }

#if defined(PLATFORM_PS2) || defined(__PS2__)
static void updatePadCalibration(int port, const struct padButtonStatus* pad) {
    if (s_calibrated[port]) return;

    // Let the pad settle into analog mode after padSetMainMode() before
    // treating the current stick position as its rest center.
    if (s_calibWarmup[port] < 16) {
        s_calibWarmup[port]++;
        return;
    }

    unsigned char lx = pad->ljoy_h, ly = pad->ljoy_v;
    unsigned char rx = pad->rjoy_h, ry = pad->rjoy_v;

    if (!s_calibHaveRef[port]) {
        s_calibHaveRef[port] = true;
        s_refLX[port] = lx; s_refLY[port] = ly;
        s_refRX[port] = rx; s_refRY[port] = ry;
        s_sumLX[port] = s_sumLY[port] = s_sumRX[port] = s_sumRY[port] = 0;
        s_calibSamples[port] = 0;
    } else {
        int dlx = (int)lx - (int)s_refLX[port]; if (dlx < 0) dlx = -dlx;
        int dly = (int)ly - (int)s_refLY[port]; if (dly < 0) dly = -dly;
        int drx = (int)rx - (int)s_refRX[port]; if (drx < 0) drx = -drx;
        int dry = (int)ry - (int)s_refRY[port]; if (dry < 0) dry = -dry;
        if (dlx > 24 || dly > 24 || drx > 24 || dry > 24) {
            // Stick is being moved during calibration: restart from this position.
            s_refLX[port] = lx; s_refLY[port] = ly;
            s_refRX[port] = rx; s_refRY[port] = ry;
            s_sumLX[port] = s_sumLY[port] = s_sumRX[port] = s_sumRY[port] = 0;
            s_calibSamples[port] = 0;
        }
    }

    s_sumLX[port] += lx;
    s_sumLY[port] += ly;
    s_sumRX[port] += rx;
    s_sumRY[port] += ry;
    s_calibSamples[port]++;

    if (s_calibSamples[port] >= 16) {
        s_centerLX[port] = (unsigned char)(s_sumLX[port] / 16);
        s_centerLY[port] = (unsigned char)(s_sumLY[port] / 16);
        s_centerRX[port] = (unsigned char)(s_sumRX[port] / 16);
        s_centerRY[port] = (unsigned char)(s_sumRY[port] / 16);
        s_calibrated[port] = true;
    }
}

static unsigned char normalizeAxis(unsigned char raw, unsigned char center) {
    if (raw < center) {
        int span = (int)center;
        if (span <= 0) return 128;
        int diff = (int)center - (int)raw;
        int out = 128 - (diff * 128) / span;
        if (out < 0) out = 0;
        return (unsigned char)out;
    }
    if (raw > center) {
        int span = 255 - (int)center;
        if (span <= 0) return 128;
        int diff = (int)raw - (int)center;
        int out = 128 + (diff * 127) / span;
        if (out > 255) out = 255;
        return (unsigned char)out;
    }
    return 128;
}
#endif

int sceCtrlReadBufferPositive(SceCtrlData* pad_data, int count) {
    if (!pad_data || count <= 0) return 0;

    for (int i = 0; i < count; i++) {
        pad_data[i].TimeStamp = sceKernelGetSystemTimeLow();
        pad_data[i].Buttons = 0;
        pad_data[i].Lx = 128;
        pad_data[i].Ly = 128;
        pad_data[i].Rx = 128;
        pad_data[i].Ry = 128;
        memset(pad_data[i].Rsrv, 0, sizeof(pad_data[i].Rsrv));
    }

#if defined(PLATFORM_PS2) || defined(__PS2__)
    ps2InitPad();

    for (int port = 0; port < 2; port++) {
        if (!s_padPortOpened[port]) continue;

        int state = padGetState(port, 0);
        if (state == PAD_STATE_DISCONN || state == PAD_STATE_ERROR) {
            resetPadCalibration(port);
            s_padDualShockSet[port] = false;
            continue;
        }

        if (state == PAD_STATE_STABLE && !s_padDualShockSet[port]) {
            padSetMainMode(port, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK);
            s_padDualShockSet[port] = true;
            resetPadCalibration(port);
        }

        struct padButtonStatus pad;
        int ret = padRead(port, 0, &pad);
        if (ret != 0 && pad.mode != 0 && pad.btns != 0x0000) {
            bool isAnalog = ((pad.mode >> 4) == 7 || (pad.mode >> 4) == 5);
            if (isAnalog) {
                updatePadCalibration(port, &pad);
            }

            uint16_t btns = (uint16_t)(0xFFFF ^ pad.btns);
            unsigned int pspBtns = 0;

            if (btns & PAD_LEFT)     pspBtns |= PSP_CTRL_LEFT;
            if (btns & PAD_DOWN)     pspBtns |= PSP_CTRL_DOWN;
            if (btns & PAD_RIGHT)    pspBtns |= PSP_CTRL_RIGHT;
            if (btns & PAD_UP)       pspBtns |= PSP_CTRL_UP;
            if (btns & PAD_START)    pspBtns |= PSP_CTRL_START;
            if (btns & PAD_SELECT)   pspBtns |= PSP_CTRL_SELECT;
            if (btns & PAD_SQUARE)   pspBtns |= PSP_CTRL_SQUARE;
            if (btns & PAD_CROSS)    pspBtns |= PSP_CTRL_CROSS;
            if (btns & PAD_CIRCLE)   pspBtns |= PSP_CTRL_CIRCLE;
            if (btns & PAD_TRIANGLE) pspBtns |= PSP_CTRL_TRIANGLE;
            if (btns & PAD_R1)       pspBtns |= PSP_CTRL_R1;
            if (btns & PAD_L1)       pspBtns |= PSP_CTRL_L1;
            if (btns & PAD_R2)       pspBtns |= PSP_CTRL_RTRIGGER;
            if (btns & PAD_L2)       pspBtns |= PSP_CTRL_LTRIGGER;
            if (btns & PAD_R3)       pspBtns |= PSP_CTRL_R3;
            if (btns & PAD_L3)       pspBtns |= PSP_CTRL_L3;

            unsigned char lx = 128, ly = 128, rx = 128, ry = 128;
            if (isAnalog) {
                lx = normalizeAxis(pad.ljoy_h, s_centerLX[port]);
                ly = normalizeAxis(pad.ljoy_v, s_centerLY[port]);
                rx = normalizeAxis(pad.rjoy_h, s_centerRX[port]);
                ry = normalizeAxis(pad.rjoy_v, s_centerRY[port]);
            }

            for (int i = 0; i < count; i++) {
                pad_data[i].Buttons |= pspBtns;
                if (lx != 128 || ly != 128) {
                    pad_data[i].Lx = lx;
                    pad_data[i].Ly = ly;
                }
                if (rx != 128 || ry != 128) {
                    pad_data[i].Rx = rx;
                    pad_data[i].Ry = ry;
                }
            }

            if (port == 0 && (pspBtns != 0 || lx != 128 || ly != 128 || rx != 128 || ry != 128)) {
                break;
            }
        }
    }
#endif

    return count;
}

int sceCtrlPeekBufferPositive(SceCtrlData* pad_data, int count) {
    return sceCtrlReadBufferPositive(pad_data, count);
}

// --- Graphics Shims ---
static unsigned int s_dummyGuList[64];
unsigned int gu_list = 0x01000000;
unsigned int gu_curr_context = 0;
unsigned int ge_edram_address = 0x04000000;

static uint8_t* s_currGuList = NULL;
static uint8_t* s_currGuPtr  = NULL;

void* sceGuInit(void) { ps2RenderInit(); return s_dummyGuList; }
void  sceGuTerm(void) { ps2RenderTerm(); }
void  sceGuSetDither(const ScePspIMatrix4* dither) { (void)dither; }
void  sceGuSetAllStatus(int status) { (void)status; }
int   sceGuGetAllStatus(void) { return 0; }
void  sceGuDepthBuffer(void* zbp, int tbw) { (void)zbp; (void)tbw; }
void  sceGuOffset(unsigned int x, unsigned int y) { (void)x; (void)y; }
void  sceGuViewport(int cx, int cy, int width, int height) { (void)cx; (void)cy; (void)width; (void)height; }
void  sceGuShadeModel(int model) { (void)model; }
void  sceGuDrawBuffer(int psm, void* fbp, int tbw) { (void)psm; (void)fbp; (void)tbw; }
void  sceGuDispBuffer(int width, int height, void* dispbp, int tbw) { (void)width; (void)height; (void)dispbp; (void)tbw; }
void  sceGuDisplay(int state) { (void)state; }
void* sceGuSwapBuffers(void) { return NULL; }
void  sceGuTexFlush(void) {}

void sceGuEnable(int state) {
    if (state == GU_DEPTH_TEST) ps2SetDepthTest(true);
    else if (state == GU_BLEND) ps2SetAlphaBlend(true);
    else if (state == GU_ALPHA_TEST) ps2SetAlphaTest(true);
    else if (state == GU_TEXTURE_2D) ps2SetTexture2D(true);
    else if (state == GU_CULL_FACE) ps2SetCullFace(true);
    else if (state == GU_DITHER) ps2SetDither(true);
}
void sceGuDisable(int state) {
    if (state == GU_DEPTH_TEST) ps2SetDepthTest(false);
    else if (state == GU_BLEND) ps2SetAlphaBlend(false);
    else if (state == GU_ALPHA_TEST) ps2SetAlphaTest(false);
    else if (state == GU_TEXTURE_2D) ps2SetTexture2D(false);
    else if (state == GU_CULL_FACE) ps2SetCullFace(false);
    else if (state == GU_DITHER) ps2SetDither(false);
}
void sceGuBlendFunc(int op, int src, int dst, unsigned int srcfix, unsigned int dstfix) {
    ps2SetBlendFunc(op, src, dst, srcfix, dstfix);
}
void sceGuDepthFunc(int func) { (void)func; }
void sceGuDepthMask(int mask) { ps2SetDepthMask(mask != 0); }
void sceGuDepthRange(int nearVal, int farVal) { (void)nearVal; (void)farVal; }
void sceGuAlphaFunc(int func, int value, int mask) { (void)func; (void)value; (void)mask; }
void sceGuTexMode(int tpsm, int maxmips, int a2, int swizzle) {
    (void)tpsm; (void)maxmips; (void)a2; (void)swizzle;
}
void sceGuTexImage(int mipmap, int width, int height, int tbw, const void* tbp) {
    (void)mipmap; (void)width; (void)height; (void)tbw; (void)tbp;
}
void sceGuTexFilter(int min, int mag) { ps2SetTextureFilter(min, mag); }
void sceGuTexLevelMode(int mode, float bias) { (void)mode; (void)bias; }
void sceGuTexWrap(int u, int v) {
    ps2SetTextureWrap(u == GU_REPEAT || v == GU_REPEAT);
}
void sceGuFrontFace(int order) { ps2SetFrontFace(order == GU_CW); }
void sceGuClear(int flags) { ps2Clear(flags); }
void sceGuClearColor(unsigned int color) { (void)color; }
void sceGuClearDepth(unsigned int depth) { ps2SetClearDepth(depth); }
void sceGuColor(unsigned int color) { ps2SetColor(color); }
void sceGuScissor(int x, int y, int w, int h) { ps2SetScissor(x, y, w, h); }
void sceGuDrawArray(int prim, int vtype, int count, const void* indices, const void* vertices) {
    ps2DrawArray(prim, vtype, count, indices, vertices);
}
void* sceGuGetMemory(int size) {
    if (!s_currGuPtr) return NULL;
    int aligned = (size + 3) & ~3;
    void* ret = s_currGuPtr;
    s_currGuPtr += aligned;
    return ret;
}
int  sceGuFinish(void) {
    if (!s_currGuList || !s_currGuPtr) return 0;
    return (int)(s_currGuPtr - s_currGuList);
}
void sceGuSync(int mode, int what) { (void)mode; (void)what; }
void sceGuStart(int cid, void* list) {
    (void)cid;
    s_currGuList = (uint8_t*)list;
    s_currGuPtr  = (uint8_t*)list;
}
void sceGuSendList(int mode, const void* list, void* context) {
    (void)mode; (void)list; (void)context;
}
void sceGuCallList(const void* list) { (void)list; }
void sceGuClutMode(unsigned int cpsm, unsigned int shift, unsigned int mask, unsigned int a3) {
    (void)cpsm; (void)shift; (void)mask; (void)a3;
}
void sceGuDepthOffset(unsigned int offset) { (void)offset; }
void sceGuTexFunc(int tfx, int tcc) { (void)tfx; (void)tcc; }
void sceGuDrawBufferList(int psm, void* fbp, int tbw) { (void)psm; (void)fbp; (void)tbw; }
void sceGuCopyImage(int psm, int sx, int sy, int width, int height, int srcw, const void* src, int dx, int dy, int destw, void* dest) {
    (void)psm; (void)sx; (void)sy; (void)width; (void)height; (void)srcw; (void)src; (void)dx; (void)dy; (void)destw; (void)dest;
}
void sceGuClutLoad(int num_blocks, const void* cbp) { (void)num_blocks; (void)cbp; }

void sceGumMatrixMode(int mode) { ps2MatrixMode(mode); }
void sceGumPushMatrix(void) { ps2PushMatrix(); }
void sceGumPopMatrix(void) { ps2PopMatrix(); }
void sceGumLoadIdentity(void) { ps2LoadIdentity(); }
void sceGumLoadMatrix(const ScePspFMatrix4* m) { ps2LoadMatrix(m); }
void sceGumStoreMatrix(ScePspFMatrix4* m) { ps2StoreMatrix(m); }
void sceGumMultMatrix(const ScePspFMatrix4* m) { ps2MultMatrix(m); }
void sceGumPerspective(float fovy, float aspect, float nearVal, float farVal) {
    ps2Perspective(fovy, aspect, nearVal, farVal);
}
void sceGumOrtho(float left, float right, float bottom, float top, float nearVal, float farVal) {
    ps2Ortho(left, right, bottom, top, nearVal, farVal);
}
void sceGumRotateX(float angle) { ps2RotateX(angle); }
void sceGumRotateY(float angle) { ps2RotateY(angle); }
void sceGumRotateZ(float angle) { ps2RotateZ(angle); }
void sceGumTranslate(const ScePspFVector3* v) { if (v) ps2Translate(v->x, v->y, v->z); }
void sceGumScale(const ScePspFVector3* v) { if (v) ps2Scale(v->x, v->y, v->z); }
void sceGuTexScale(float u, float v) { ps2SetTexScale(u, v); }
void sceGuTexOffset(float u, float v) { ps2SetTexOffset(u, v); }
void sceGuFog(float nearVal, float farVal, unsigned int color) { ps2SetFog(nearVal, farVal, color); }
void sceGumLookAt(ScePspFVector3* eye, ScePspFVector3* center, ScePspFVector3* up) {
    ps2LookAt(eye, center, up);
}
void sceGumDrawArray(int prim, int vtype, int count, const void* indices, const void* vertices) {
    ps2GumDrawArray(prim, vtype, count, indices, vertices);
}

void gumMultMatrix(ScePspFMatrix4* result, const ScePspFMatrix4* a, const ScePspFMatrix4* b) {
    if (!result || !a || !b) return;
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
