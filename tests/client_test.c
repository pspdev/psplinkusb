/* Exercise the actual command parsers without accessing a device or disk. */
#include <assert.h>
#include <ctype.h>
#include <string.h>
#include <pspkernel.h>

static int file_size, stops, unloads, stop_result, busy;
static struct { int flags; unsigned char data[8]; } file;

static int sceIoOpen(const char *path, int flags, int mode)
{
	assert(!strcmp(path, "ms0:/test.bin"));
	file.flags = flags;
	return 1;
}

static int sceIoWrite(int fd, const void *buf, int n)
{
	assert(n > 0 && file_size + n <= sizeof(file.data));
	memcpy(file.data + file_size, buf, n);
	file_size += n;
	return n;
}

#define longjmp psplink_longjmp
#include "../psplink/client.c"

static struct Breakpoint bp;
int shprintf(const char *fmt, ...) { return 0; }
int is_hex(char ch) { return isxdigit((unsigned char)ch); }
int hex_to_int(char ch) { return isdigit(ch) ? ch - '0' : toupper(ch) - 'A' + 10; }
int shellStartupModule(int id) { return id == 1; }
int moduleHasReferences(int id) { return busy; }
int psplinkReferModule(int id, SceKernelModuleInfo *m)
{
	m->attribute = id == 2 ? 0x1000 : 0;
	m->text_addr = id == 3 ? 0x88000000 : 0x08800000;
	m->text_size = 0x100;
	return id <= 4;
}
int refer_module_by_name(const char *name, SceKernelModuleInfo *m) { return -1; }
int refer_module_by_addr(unsigned addr, SceKernelModuleInfo *m) { return -1; }
unsigned libsFindExportByNid(int uid, const char *name, unsigned nid) { return 0; }
struct PsplinkContext *exceptionByIndex(const char *arg) { return NULL; }
void exceptionResume(struct PsplinkContext *ctx, int cont) { assert(0); }
int debugUserStep(struct PsplinkContext *ctx, const SceKernelModuleInfo *m) { return 0; }
int memValidate(unsigned addr, unsigned attr) { return 4; }
struct Breakpoint *debugFindBPByIndex(int i) { return !i && bp.flags ? &bp : NULL; }
struct Breakpoint *debugSetBP(unsigned addr, unsigned flags, int thid)
{
	bp.addr = addr;
	bp.flags = flags;
	return &bp;
}
int debugDeleteBP(unsigned addr)
{
	assert(bp.addr == addr);
	bp.flags = 0;
	return 1;
}

static int run(const char *arg)
{
	char copy[256];
	strcpy(copy, arg);
	char *args[] = {copy};
	unsigned ret;
	return (!strncmp(arg, "write:", 6) ? msio_cmd : userop_cmd)(1, args, &ret);
}

int main(void)
{
	assert(run("stop:00000001") == CMD_ERROR);
	assert(run("stop:00000002") == CMD_ERROR);
	assert(run("stop:00000003") == CMD_ERROR);
	assert(run("stop:00000005") == CMD_ERROR);
	assert(run("stop:4") == CMD_ERROR);
	assert(run("set:00000004:00000002") == CMD_ERROR);
	assert(run("set:00000004:00000100") == CMD_ERROR);
	assert(run("set:00000004:FFFFFFFC") == CMD_ERROR);
	assert(run("set:00000004:000000FC") == CMD_OK);
	assert(bp.addr == 0x088000fc && bp.flags == DEBUG_BP_ONESHOT);
	assert(run("stop:00000004") == CMD_ERROR);
	assert(!stops);
	assert(run("clear:00000004:000000FC") == CMD_OK);
	stop_result = -1;
	assert(run("stop:00000004") == CMD_ERROR);
	stop_result = 0;
	assert(run("stop:00000004") == CMD_OK);
	busy = 1;
	assert(run("unload:00000004") == CMD_ERROR && !unloads);
	busy = 0;
	assert(run("unload:00000004") == CMD_OK && unloads == 1);
	assert(run("write:00000000,FF:../test.bin") == CMD_ERROR);
	assert(run("write:00000000,FF:flash0:/test.bin") == CMD_ERROR);
	assert(run("write:00000000,FF0:test.bin") == CMD_ERROR);
	assert(run("write:00000000,FF00:test.bin") == CMD_OK);
	assert(file.flags == (PSP_O_CREAT | PSP_O_EXCL | PSP_O_WRONLY));
	assert(run("write:00000001,77:test.bin") == CMD_ERROR);
	assert(run("write:00000002,77:test.bin") == CMD_OK);
	assert(file.flags == (PSP_O_APPEND | PSP_O_WRONLY));
	assert(file_size == 3 && !memcmp(file.data, "\xff\x00\x77", 3));
	return 0;
}
