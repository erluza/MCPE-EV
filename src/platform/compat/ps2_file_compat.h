#ifndef PS2_FILE_COMPAT_H
#define PS2_FILE_COMPAT_H

#include <cstdio>

#if defined(PLATFORM_PS2) || defined(__PS2__)

#ifdef __cplusplus
extern "C" {
#endif

FILE* ps2_compat_fopen(const char* path, const char* mode);
int   ps2_compat_fclose(FILE* stream);
int   ps2_compat_remove(const char* path);
int   ps2_compat_rename(const char* oldpath, const char* newpath);

#ifdef __cplusplus
}
#endif

#define fopen(p, m)   ps2_compat_fopen(p, m)
#define fclose(s)     ps2_compat_fclose(s)
#define remove(p)     ps2_compat_remove(p)
#define rename(o, n)  ps2_compat_rename(o, n)

#endif // PLATFORM_PS2

#endif // PS2_FILE_COMPAT_H
