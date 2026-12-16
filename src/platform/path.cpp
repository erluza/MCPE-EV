#include "platform/path.h"
#include "platform/asset_pak.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <sys/stat.h>
#include <dirent.h>

#if defined(PLATFORM_PS2) || defined(__PS2__)
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <libmc.h>
#include <sbv_patches.h>

extern "C" void ps2InitIop(void);
extern "C" int  sceKernelDelayThread(unsigned int microseconds);
extern "C" bool ps2McCreateIconSys(int port, int slot, const char* dirName);
extern "C" bool ps2McIsReady(int port, int slot);
extern "C" int  ps2McGetFreeKB(int port, int slot);
extern "C" bool ps2McFormat(int port, int slot);
#endif

namespace {

static char g_assetBase[256] = "data/";
static char g_saveBase[256] = "mass:/MCPE/saves/";
static char g_device[32] = "mass:";
static int  g_saveTarget = PS2_SAVE_TARGET_AUTO;

static bool fileCanOpen(const char* fullPath) {
    FILE* f = fopen(fullPath, "rb");
    if (f) {
        fclose(f);
        return true;
    }
    return false;
}

static bool probeAssetCandidate(const char* base) {
    char test[320];
    snprintf(test, sizeof(test), "%simages/terrain.png", base);
    if (fileCanOpen(test)) return true;

    snprintf(test, sizeof(test), "%simages/logo.png", base);
    if (fileCanOpen(test)) return true;

    snprintf(test, sizeof(test), "%sgui/gui.png", base);
    if (fileCanOpen(test)) return true;

    return false;
}

// A data root ends in "data/"; assets.pak lives beside data/, i.e. in the
// same install directory as the ELF.
static bool tryMountPakForDataRoot(const char* dataRoot) {
    if (!dataRoot) return false;
    size_t len = strlen(dataRoot);
    while (len > 0 && (dataRoot[len - 1] == '/' || dataRoot[len - 1] == '\\'))
        len--;
    if (len < 4) return false;
    char d0 = dataRoot[len - 4], d1 = dataRoot[len - 3], d2 = dataRoot[len - 2], d3 = dataRoot[len - 1];
    if (d0 != 'd' && d0 != 'D') return false;
    if (d1 != 'a' && d1 != 'A') return false;
    if (d2 != 't' && d2 != 'T') return false;
    if (d3 != 'a' && d3 != 'A') return false;

    char root[320];
    size_t rootLen = len - 4;
    if (rootLen >= sizeof(root)) rootLen = sizeof(root) - 1;
    memcpy(root, dataRoot, rootLen);
    root[rootLen] = '\0';
    return AssetPak::mountFrom(root);
}

} // namespace

void pathInit(const char* argv0) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    ps2InitIop();
#endif

    char launchDir[256] = {0};
    if (argv0 && argv0[0]) {
        strncpy(launchDir, argv0, sizeof(launchDir) - 1);
        char* slash = strrchr(launchDir, '/');
        if (!slash) slash = strrchr(launchDir, '\\');
        if (slash) {
            slash[1] = '\0';
        } else {
            char* colon = strchr(launchDir, ':');
            if (colon) colon[1] = '\0';
            else launchDir[0] = '\0';
        }
    }

    // 1. Asset directory discovery
    static const char* s_candidates[] = {
        "host:data/",
        "host:/data/",
        "mass:/MCPE/data/",
        "mass:/MCPSP/data/",
        "mass:/data/",
        "mass0:/MCPE/data/",
        "mass0:/data/",
        "cdrom0:/DATA/",
        "cdrom0:/data/",
        "data/",
        "./data/"
    };

    bool foundAssets = false;
    if (launchDir[0]) {
        char cand[320];
        snprintf(cand, sizeof(cand), "%sdata/", launchDir);
        if (tryMountPakForDataRoot(cand) || probeAssetCandidate(cand)) {
            strncpy(g_assetBase, cand, sizeof(g_assetBase) - 1);
            foundAssets = true;
        }
    }

    if (!foundAssets) {
        for (size_t i = 0; i < sizeof(s_candidates) / sizeof(s_candidates[0]); i++) {
            if (tryMountPakForDataRoot(s_candidates[i]) || probeAssetCandidate(s_candidates[i])) {
                strncpy(g_assetBase, s_candidates[i], sizeof(g_assetBase) - 1);
                foundAssets = true;
                break;
            }
        }
    }

    if (!foundAssets) {
        if (launchDir[0]) {
            snprintf(g_assetBase, sizeof(g_assetBase) - 1, "%sdata/", launchDir);
        } else {
            strncpy(g_assetBase, "host:data/", sizeof(g_assetBase) - 1);
        }
    }

#if defined(PLATFORM_PS2) || defined(__PS2__)
    printf("[MCPE-PS2] Asset root: %s (%s)\n", g_assetBase,
           AssetPak::mounted() ? "assets.pak" : "loose");
    fflush(stdout);
#endif

    // 2. Storage target auto-detection
    if (g_saveTarget == PS2_SAVE_TARGET_AUTO) {
        if (strncmp(g_assetBase, "host:", 5) == 0) {
            g_saveTarget = PS2_SAVE_TARGET_HOST;
        } else {
            DIR* d = opendir("mass:/");
            if (d) {
                closedir(d);
                g_saveTarget = PS2_SAVE_TARGET_MASS;
            } else {
#if defined(PLATFORM_PS2) || defined(__PS2__)
                if (ps2McIsReady(0, 0)) {
                    g_saveTarget = PS2_SAVE_TARGET_MC0;
                } else {
                    g_saveTarget = PS2_SAVE_TARGET_MASS;
                }
#else
                g_saveTarget = PS2_SAVE_TARGET_MASS;
#endif
            }
        }
    }

    ps2SetSaveTarget(g_saveTarget);
}

bool ps2MassStorageAvailable(void) {
    static const char* probes[] = { "mass:/", "mass:", "mass0:/", "mass1:/" };
    int attempts = (strncmp(g_assetBase, "host", 4) == 0) ? 1 : 30;
    for (int attempt = 0; attempt < attempts; attempt++) {
        for (size_t i = 0; i < sizeof(probes) / sizeof(probes[0]); i++) {
            DIR* d = opendir(probes[i]);
            if (d) { closedir(d); return true; }
        }
#if defined(PLATFORM_PS2) || defined(__PS2__)
        if (attempt + 1 < attempts) sceKernelDelayThread(100 * 1000);
#endif
    }
    return false;
}

void ps2SetSaveTarget(int target) {
    g_saveTarget = target;
    switch (target) {
        case PS2_SAVE_TARGET_MC0:
            // Heritage layout: worlds are top-level folders on the card.
            strncpy(g_saveBase, "mc0:", sizeof(g_saveBase) - 1);
            strncpy(g_device, "mc0:", sizeof(g_device) - 1);
            break;
        case PS2_SAVE_TARGET_MASS: {
            char massBase[256] = "mass:/MCPE/saves/";
            const char* a = g_assetBase;
            if (strncmp(a, "mass", 4) == 0) {
                const char* dataPos = strstr(a, "/data/");
                if (dataPos) {
                    size_t rootLen = (size_t)(dataPos - a);
                    if (rootLen > 0 && rootLen < sizeof(massBase) - 16) {
                        memcpy(massBase, a, rootLen);
                        strcpy(massBase + rootLen, "/saves/");
                    }
                }
            }
            strncpy(g_saveBase, massBase, sizeof(g_saveBase) - 1);
            strncpy(g_device, "mass:", sizeof(g_device) - 1);
            break;
        }
        case PS2_SAVE_TARGET_HOST:
            strncpy(g_saveBase, "host:saves/", sizeof(g_saveBase) - 1);
            strncpy(g_device, "host:", sizeof(g_device) - 1);
            break;
        case PS2_SAVE_TARGET_NONE:
            strncpy(g_saveBase, "nosave:/", sizeof(g_saveBase) - 1);
            strncpy(g_device, "nosave:", sizeof(g_device) - 1);
            break;
        default:
            strncpy(g_saveBase, "mass:/MCPE/saves/", sizeof(g_saveBase) - 1);
            strncpy(g_device, "mass:", sizeof(g_device) - 1);
            break;
    }
    g_saveBase[sizeof(g_saveBase) - 1] = '\0';
    g_device[sizeof(g_device) - 1] = '\0';
}

int ps2GetSaveTarget(void) {
    return g_saveTarget;
}

const char* ps2GetSaveRoot(void) {
    return g_saveBase;
}

const char* ps2GetAssetRoot(void) {
    return g_assetBase;
}

const char* assetPath(const char* rel) {
    static char buf[320];
    if (!rel || !rel[0]) return g_assetBase;

    const char* cleanRel = rel;
    // Prevent duplicated "data/data/..."
    if (strncmp(cleanRel, "data/", 5) == 0) {
        size_t baseLen = strlen(g_assetBase);
        if (baseLen >= 5 && strcmp(g_assetBase + baseLen - 5, "data/") == 0) {
            cleanRel += 5;
        }
    }

    snprintf(buf, sizeof(buf), "%s%s", g_assetBase, cleanRel);
    return buf;
}

const char* savePath(const char* rel) {
    static char buf[320];
    if (!rel || !rel[0]) {
        // Return root saves directory without trailing slash if present
        strncpy(buf, g_saveBase, sizeof(buf) - 1);
        size_t len = strlen(buf);
        if (len > 0 && buf[len - 1] == '/') buf[len - 1] = '\0';
        return buf;
    }

    const char* p = rel;
    // Prevent duplicate "saves/saves/..."
    if (strncmp(p, "saves/", 6) == 0) {
        p += 6;
    } else if (strcmp(p, "saves") == 0) {
        strncpy(buf, g_saveBase, sizeof(buf) - 1);
        size_t len = strlen(buf);
        if (len > 0 && buf[len - 1] == '/') buf[len - 1] = '\0';
        return buf;
    }

    snprintf(buf, sizeof(buf), "%s%s", g_saveBase, p);
    return buf;
}

const char* pathDevice(void) {
    return g_device;
}

void savePathInit(void) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    ps2InitIop();
    if (g_saveTarget == PS2_SAVE_TARGET_MC0) {
        return;
    }
#endif
    if (g_saveTarget == PS2_SAVE_TARGET_NONE) {
        return;
    }

    if (g_saveTarget == PS2_SAVE_TARGET_MASS) {
        // Derive the save root from the asset root when running from USB,
        // otherwise use the conventional MCPE folder on mass:.
        char massSaves[256];
        strncpy(massSaves, g_saveBase, sizeof(massSaves) - 1);
        massSaves[sizeof(massSaves) - 1] = '\0';
        size_t len = strlen(massSaves);
        while (len > 1 && massSaves[len - 1] == '/') massSaves[--len] = '\0';
        char* slash = strrchr(massSaves, '/');
        if (slash) {
            *slash = '\0';
            mkdir(massSaves, 0777);
            *slash = '/';
        }
        mkdir(massSaves, 0777);
    } else if (g_saveTarget == PS2_SAVE_TARGET_HOST) {
        mkdir("host:saves", 0777);
    }
}

bool ps2IsMemoryCardReady(int port, int slot) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    return ps2McIsReady(port, slot);
#else
    (void)port; (void)slot;
    return false;
#endif
}

int ps2GetMemoryCardFreeKB(int port, int slot) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    return ps2McGetFreeKB(port, slot);
#else
    (void)port; (void)slot;
    return 0;
#endif
}

bool ps2FormatMemoryCard(int port, int slot) {
#if defined(PLATFORM_PS2) || defined(__PS2__)
    return ps2McFormat(port, slot);
#else
    (void)port; (void)slot;
    return false;
#endif
}
