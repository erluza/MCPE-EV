#ifndef MCPSP_PLATFORM_PATH_H
#define MCPSP_PLATFORM_PATH_H

#ifdef __cplusplus
extern "C" {
#endif

void pathInit(const char* argv0);

const char* assetPath(const char* rel);

const char* savePath(const char* rel);

void savePathInit(void);

const char* pathDevice(void);

// PS2 Storage Targets and Memory Card functions (Phase 5)
enum Ps2SaveTarget {
    PS2_SAVE_TARGET_AUTO = 0,
    PS2_SAVE_TARGET_MC0,
    PS2_SAVE_TARGET_MASS,
    PS2_SAVE_TARGET_HOST,
    PS2_SAVE_TARGET_NONE
};

void ps2SetSaveTarget(int target);
int  ps2GetSaveTarget(void);
const char* ps2GetSaveRoot(void);
const char* ps2GetAssetRoot(void);
bool ps2MassStorageAvailable(void);

bool ps2IsMemoryCardReady(int port, int slot);
int  ps2GetMemoryCardFreeKB(int port, int slot);
bool ps2FormatMemoryCard(int port, int slot);

#ifdef __cplusplus
}
#endif

#endif
