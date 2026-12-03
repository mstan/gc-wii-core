/* SPDX-License-Identifier: MIT */
#ifndef GC_WII_EXCLUSIVE_FILE_H
#define GC_WII_EXCLUSIVE_FILE_H
#include <stdio.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#include <wchar.h>
static inline FILE* gc_wii_fdopen_new(int descriptor, int binary) {
    if (descriptor < 0) return NULL;
    FILE* file = _fdopen(descriptor, binary ? "wb" : "w");
    if (!file) _close(descriptor);
    return file;
}
static inline FILE* gc_wii_fopen_new(const char* path, int binary) {
    return gc_wii_fdopen_new(_open(path, _O_WRONLY | _O_CREAT | _O_EXCL |
        (binary ? _O_BINARY : _O_TEXT), _S_IREAD | _S_IWRITE), binary);
}
static inline FILE* gc_wii_wfopen_new(const wchar_t* path, int binary) {
    return gc_wii_fdopen_new(_wopen(path, _O_WRONLY | _O_CREAT | _O_EXCL |
        (binary ? _O_BINARY : _O_TEXT), _S_IREAD | _S_IWRITE), binary);
}
#else
#include <unistd.h>
static inline FILE* gc_wii_fopen_new(const char* path, int binary) {
    const int descriptor = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (descriptor < 0) return NULL;
    FILE* file = fdopen(descriptor, binary ? "wb" : "w");
    if (!file) close(descriptor);
    return file;
}
#endif
#endif
