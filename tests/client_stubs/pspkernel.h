#pragma once
#include "psptypes.h"
typedef struct {
	char d_name[256];
	struct { unsigned st_mode, st_size; } d_stat;
} SceIoDirent;
#define FIO_S_ISDIR(mode) ((mode) & 1)
#define PSP_O_RDONLY 1
#define PSP_O_WRONLY 2
#define PSP_O_APPEND 4
#define PSP_O_CREAT 8
#define PSP_O_EXCL 16
#define PSP_SEEK_SET 0
#define PSP_SEEK_END 2
#define sceIoDopen(path) (-1)
#define sceIoDread(fd, entry) (-1)
#define sceIoDclose(fd) ((void)0)
#define sceIoMkdir(path, mode) (-1)
#define sceIoRemove(path) (-1)
#define sceIoRmdir(path) (-1)
#define sceIoRead(fd, bytes, n) (-1)
static inline int sceIoClose(int fd) { (void)fd; return 0; }
#define sceIoLseek32(fd, off, mode) file_size
#define sceKernelStopModule(uid, n, data, status, opts) (++stops, stop_result)
#define sceKernelUnloadModule(uid) (++unloads, 0)
