/* Minimal kernel declarations for the native bitmap test. */
#define PSP_O_WRONLY 2
#define PSP_O_CREAT 0x200
#define PSP_O_TRUNC 0x400
int sceIoOpen(const char *path, int flags, int mode);
int sceIoWrite(int fd, const void *data, unsigned int size);
int sceIoClose(int fd);
