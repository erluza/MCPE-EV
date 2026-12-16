#ifndef COMPAT_PSPUTILITY_H
#define COMPAT_PSPUTILITY_H

#ifdef __cplusplus
extern "C" {
#endif

#define PSP_MODULE_AV_AVCODEC 0x0300
#define PSP_MODULE_AV_MP3     0x0302

static inline int sceUtilityLoadModule(int mod) { (void)mod; return 0; }
static inline int sceUtilityUnloadModule(int mod) { (void)mod; return 0; }

typedef struct {
    int dummy;
} pspUtilitySavedataParam;

static inline int sceUtilitySavedataInitStart(pspUtilitySavedataParam* params) { (void)params; return 0; }
static inline int sceUtilitySavedataGetStatus(void) { return 0; }
static inline int sceUtilitySavedataUpdate(int n) { (void)n; return 0; }
static inline int sceUtilitySavedataShutdownStart(void) { return 0; }

#define PSP_UTILITY_OSK_LANGUAGE_DEFAULT 0
#define PSP_UTILITY_OSK_INPUTTYPE_ALL    0

#define PSP_SYSTEMPARAM_ID_INT_LANGUAGE    1
#define PSP_SYSTEMPARAM_ID_INT_UNKNOWN     2
#define PSP_SYSTEMPARAM_ID_STRING_NICKNAME 3

static inline int sceUtilityGetSystemParamString(int id, char* str, int len) {
    (void)id;
    if (str && len > 0) {
        for (int i = 0; i < len; i++) str[i] = '\0';
        const char* def = "Player";
        for (int i = 0; def[i] && i < len - 1; i++) str[i] = def[i];
    }
    return 0;
}

#define PSP_UTILITY_DIALOG_NONE     0
#define PSP_UTILITY_DIALOG_INIT     1
#define PSP_UTILITY_DIALOG_VISIBLE  2
#define PSP_UTILITY_DIALOG_QUIT     3
#define PSP_UTILITY_DIALOG_FINISHED 4

typedef struct {
    int size;
    int language;
    int buttonSwap;
    int graphicsThread;
    int accessThread;
    int fontThread;
    int soundThread;
    int result;
    int reserved[4];
} pspUtilityDialogCommon;

typedef struct {
    int unk_00;
    int unk_04;
    int language;
    int lines;
    int unk_10;
    int inputtype;
    unsigned short* desc;
    unsigned short* intext;
    int outtextlength;
    unsigned short* outtext;
    int result;
    int outtextlimit;
    int unk_24;
} SceUtilityOskData;

typedef struct {
    pspUtilityDialogCommon base;
    int datacount;
    SceUtilityOskData* data;
} SceUtilityOskParams;

static inline int sceUtilityGetSystemParamInt(int id, int* val) {
    (void)id;
    if (val) *val = 0;
    return 0;
}

static inline int sceUtilityOskInitStart(SceUtilityOskParams* params) {
    (void)params;
    return 0;
}

static inline int sceUtilityOskGetStatus(void) {
    return PSP_UTILITY_DIALOG_NONE;
}

static inline int sceUtilityOskUpdate(int n) {
    (void)n;
    return 0;
}

static inline int sceUtilityOskShutdownStart(void) {
    return 0;
}

#ifdef __cplusplus
}
#endif

#endif
