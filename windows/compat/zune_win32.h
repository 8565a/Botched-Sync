/* Botched Sync: Windows stand-ins for the few POSIX pieces libzune uses.
 * Force-included (-include) into every libzune source file in the Windows
 * build (MSYS2 UCRT64 / mingw-w64). libzune itself is unchanged.
 * License: GPL-3.0-or-later (same as libzune). */
#ifndef ZUNE_WIN32_COMPAT_H
#define ZUNE_WIN32_COMPAT_H
#ifdef _WIN32

/* 64-bit file sizes and offsets (videos can be over 2 GB) */
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif

/* gmtime_r / localtime_r from mingw's time.h */
#ifndef _POSIX_THREAD_SAFE_FUNCTIONS
#define _POSIX_THREAD_SAFE_FUNCTIONS 200112L
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <io.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <pthread_time.h>   /* clock_gettime (winpthreads) */
#include <sys/types.h>

/* Every file libzune opens with open() is a binary file (songs, art). Windows
 * would otherwise open them in text mode and mangle the bytes. libzune always
 * passes O_CLOEXEC, which Windows doesn't have, so it carries O_BINARY instead. */
#ifndef O_CLOEXEC
#define O_CLOEXEC _O_BINARY
#endif
#ifndef FD_CLOEXEC
#define FD_CLOEXEC 1
#endif

/* Windows' access() has no "executable" bit (and treats it as a bad argument). */
static inline int zune_win32_access(const char *path, int mode) { return _access(path, mode & 6); }
#define access zune_win32_access

/* "/dev/null" is "NUL" on Windows. */
FILE *zune_win32_fopen(const char *path, const char *mode);
#define fopen zune_win32_fopen

/* mkstemps: a new, empty temporary file (XXXXXX before a suffix). */
int mkstemps(char *path_template, int suffix_len);

/* GNU/POSIX helpers the Windows C library doesn't have. */
char *strcasestr(const char *haystack, const char *needle);
ssize_t pread(int fd, void *buf, size_t count, off_t offset);

#endif /* _WIN32 */
#endif
