#ifndef COMPAT_PSPIOFILEMGR_H
#define COMPAT_PSPIOFILEMGR_H

#include "pspkernel.h"
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PSP_O_RDONLY   0x0001
#define PSP_O_WRONLY   0x0002
#define PSP_O_RDWR     0x0003
#define PSP_O_NBLOCK   0x0004
#define PSP_O_DIROPEN  0x0008
#define PSP_O_APPEND   0x0100
#define PSP_O_CREAT    0x0200
#define PSP_O_TRUNC    0x0400
#define PSP_O_EXCL     0x0800
#define PSP_O_NOWAIT   0x8000

#define PSP_SEEK_SET   0
#define PSP_SEEK_CUR   1
#define PSP_SEEK_END   2

#define FIO_S_IFDIR    0x1000
#define FIO_S_ISDIR(m) (((m) & 0x1000) || ((m) & 0040000))

typedef struct {
    unsigned short year;
    unsigned short month;
    unsigned short day;
    unsigned short hour;
    unsigned short minute;
    unsigned short second;
    unsigned int   microsecond;
} ScePspDateTime;

typedef struct {
    unsigned int   st_mode;
    unsigned int   st_attr;
    int64_t        st_size;
    ScePspDateTime sce_st_ctime;
    ScePspDateTime sce_st_atime;
    ScePspDateTime sce_st_mtime;
    unsigned int   st_private[6];
} SceIoStat;

typedef struct {
    SceIoStat d_stat;
    char      d_name[256];
    void*     d_private;
} SceIoDirent;

SceUID sceIoOpen(const char* file, int flags, int mode);
int    sceIoClose(SceUID fd);
int    sceIoRead(SceUID fd, void* data, int size);
int    sceIoWrite(SceUID fd, const void* data, int size);
int64_t sceIoLseek(SceUID fd, int64_t offset, int whence);
int    sceIoLseek32(SceUID fd, int offset, int whence);
int    sceIoRemove(const char* file);
int    sceIoMkdir(const char* dir, int mode);
int    sceIoRmdir(const char* dir);
int    sceIoGetstat(const char* file, SceIoStat* stat);

SceUID sceIoDopen(const char* dir);
int    sceIoDread(SceUID fd, SceIoDirent* entry);
int    sceIoDclose(SceUID fd);

#ifdef __cplusplus
}
#endif

#endif
