/* Bounded shell operations for host clients. */
#include <pspkernel.h>
#include <psppower.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "psplink.h"
#include "shell.h"
#include "util.h"
#include "debug.h"
#include "decodeaddr.h"
#include "libs.h"

/* A runtime lookup sees the firmware export table directly, without
 * the import translation normally performed when loading a PRX. */
static uintptr_t optional_export(const char *module, const char *library,
		unsigned legacy, unsigned fw660)
{
	SceUID uid = refer_module_by_name(module, NULL);
	if(uid < 0)
		return 0;
	unsigned version = sceKernelDevkitVersion();
	if(version == 0x06060010 || version == 0x06060110)
	{
		uintptr_t addr = libsFindExportByNid(uid, library, fw660);
		if(addr)
			return addr;
	}
	return libsFindExportByNid(uid, library, legacy);
}

static int device_model(void)
{
	int (*model)(void) = (int (*)(void))optional_export(
		"sceSystemMemoryManager", "SysMemForKernel", 0x6373995D, 0x07C586A1);
	return model ? model() : -1;
}

int shellBatteryTemperature(void)
{
	int temp = scePowerGetBatteryTemp();
	if(temp >= 0)
		return temp;

	/* Some battery controllers have no temperature sensor. Never report
	 * an error code or a different sensor as the battery temperature. */
	int (*read_temp)(int *) = (int (*)(int *))optional_export(
		"sceSYSCON_Driver", "sceSyscon_driver", 0x70C10E61, 0xCE8B6633);
	int value = -1;
	if(read_temp && read_temp(&value) == 0 && value >= 0)
		return value;
	return -1;
}

int devstat_cmd(int argc, char **argv, unsigned int *vRet)
{
	int battery = scePowerIsBatteryExist();
	SHELL_PRINT("DEV1 %08X %08X %08X %08X %08X %08X %08X %08X %08X\n",
		device_model(), scePowerGetCpuClockFrequency(), scePowerGetBusClockFrequency(),
		scePowerIsPowerOnline(), battery, battery > 0 ? scePowerIsBatteryCharging() : -1,
		battery > 0 ? scePowerGetBatteryLifePercent() : -1,
		battery > 0 ? scePowerGetBatteryVolt() : -1,
		battery > 0 ? shellBatteryTemperature() : -1);
	return CMD_OK;
}

static int user_module(SceUID uid, SceKernelModuleInfo *m)
{
	return uid > 0 && !shellStartupModule(uid) && psplinkReferModule(uid, m) &&
		!(m->attribute & 0xf000) && m->text_addr >= 0x08800000 &&
		m->text_addr < 0x0c000000 && m->text_size >= 4 &&
		m->text_size <= 0x0c000000 - m->text_addr;
}

static int in_text(const SceKernelModuleInfo *m, unsigned addr)
{
	return addr >= m->text_addr && addr - m->text_addr < m->text_size;
}

static int hex_word(const char *s, unsigned *word)
{
	unsigned n = 0;
	for(int i = 0; i < 8; i++)
	{
		if(!is_hex(s[i]))
			return 0;
		n = (n << 4) | hex_to_int(s[i]);
	}
	*word = n;
	return 1;
}

/* Validate module identity on the PSP immediately before each operation.
 * No general address expression, kernel target or forced thread termination. */
int userop_cmd(int argc, char **argv, unsigned int *vRet)
{
	char *op = argv[0], *arg = strchr(op, ':');
	SceKernelModuleInfo m;
	unsigned id, offset;
	if(!arg)
		return CMD_ERROR;
	*arg++ = 0;
	if(!strcmp(op, "resume") || !strcmp(op, "step"))
	{
		struct PsplinkContext *ctx = exceptionByIndex(arg);
		if(!ctx || !user_module(refer_module_by_addr(ctx->regs.epc, NULL), &m) ||
			!in_text(&m, ctx->regs.epc) || (ctx->regs.epc & 3) ||
			ctx->regs.epc - m.text_addr > m.text_size - 4)
			return CMD_ERROR;
		if(!strcmp(op, "step") && !debugUserStep(ctx, &m))
			return CMD_ERROR;
		exceptionResume(ctx, PSP_EXCEPTION_CONTINUE);
		SHELL_PRINT("RESUMED\n");
		return CMD_OK;
	}
	if(!hex_word(arg, &id) || !user_module(id, &m))
		return CMD_ERROR;

	if(!strcmp(op, "set") || !strcmp(op, "clear"))
	{
		if(arg[8] != ':' || !hex_word(arg+9, &offset) || arg[17] ||
			(offset & 3) || offset > m.text_size - 4)
			return CMD_ERROR;
		unsigned addr = m.text_addr + offset;
		if(memValidate(addr, MEM_ATTRIB_WRITE | MEM_ATTRIB_WORD | MEM_ATTRIB_EXEC) < 4)
			return CMD_ERROR;
		if(!strcmp(op, "set"))
		{
			if(!debugSetBP(addr, DEBUG_BP_ONESHOT, 0))
				return CMD_ERROR;
		}
		else
		{
			int found = 0;
			for(int i = 0; i < DEBUG_MAX_BPS; i++)
			{
				struct Breakpoint *bp = debugFindBPByIndex(i);
				if(bp && bp->addr == addr && !(bp->flags & (DEBUG_BP_STEP | DEBUG_BP_HARDWARE)))
					found = 1;
			}
			if(!found || !debugDeleteBP(addr))
				return CMD_ERROR;
		}
		SHELL_PRINT("BP1 %08X\n", addr);
		return CMD_OK;
	}
	if(arg[8])
		return CMD_ERROR;
	int list = !strcmp(op, "list");
	for(int i = 0; i < DEBUG_MAX_BPS; i++)
	{
		struct Breakpoint *bp = debugFindBPByIndex(i);
		if(bp && in_text(&m, bp->addr))
		{
			if(!list)
				return CMD_ERROR;
			SHELL_PRINT("BP1 %08X %08X %08X\n", bp->addr, bp->addr - m.text_addr, bp->flags);
		}
	}
	if(list)
	{
		SHELL_PRINT("END\n");
		return CMD_OK;
	}
	int status = 0, ret;
	if(!strcmp(op, "stop"))
		ret = sceKernelStopModule(id, 0, NULL, &status, NULL);
	else if(!strcmp(op, "unload"))
	{
		if(moduleHasReferences(id))
			return CMD_ERROR;
		ret = sceKernelUnloadModule(id);
	}
	else
		return CMD_ERROR;
	*vRet = ret;
	if(ret < 0 || status != 0)
		return CMD_ERROR;
	SHELL_PRINT("OK %08X\n", id);
	return CMD_OK;
}

static void encode_hex(char *out, const unsigned char *in, unsigned size)
{
	static const char digits[] = "0123456789ABCDEF";
	for(unsigned i = 0; i < size; i++)
	{
		*out++ = digits[in[i] >> 4];
		*out++ = digits[in[i] & 15];
	}
	*out = 0;
}

static int list_dir(const char *path)
{
	int fd = sceIoDopen(path);
	if(fd < 0)
		return CMD_ERROR;
	int ret = CMD_OK, count = 0;
	for(;;)
	{
		SceIoDirent entry = {0};
		int n = sceIoDread(fd, &entry);
		if(n <= 0)
		{
			if(n < 0)
				ret = CMD_ERROR;
			else
				SHELL_PRINT("END\n");
			break;
		}
		if(!strcmp(entry.d_name, ".") || !strcmp(entry.d_name, ".."))
			continue;
		if(count++ == 128)
		{
			SHELL_PRINT("MORE\n");
			break;
		}
		char name[sizeof(entry.d_name)*2 + 1];
		entry.d_name[sizeof(entry.d_name)-1] = 0;
		encode_hex(name, (const unsigned char *)entry.d_name, strlen(entry.d_name));
		SHELL_PRINT("FILE %08X %08X %s\n", FIO_S_ISDIR(entry.d_stat.st_mode) ? 1 : 0,
			(unsigned)entry.d_stat.st_size, name);
	}
	sceIoDclose(fd);
	return ret;
}

/* The path is always relative to ms0. Writes create a file or append at
 * the exact requested end, never truncate or overwrite existing bytes. */
int msio_cmd(int argc, char **argv, unsigned int *vRet)
{
	char *op = argv[0], *rel = strchr(op, ':');
	char path[200];
	if(!rel)
		return CMD_ERROR;
	*rel++ = 0;
	char *name = strchr(rel, ':');
	if(!name)
		return CMD_ERROR;
	*name++ = 0;
	if(!*name || strlen(name) > 180 || *name == '/' || strchr(name, ':') ||
		strchr(name, '\\') || strstr(name, ".."))
		return CMD_ERROR;
	strcpy(path, "ms0:/");
	strcat(path, name);
	if(!strcmp(op, "list"))
		return list_dir(path);
	if(!strcmp(op, "mkdir") || !strcmp(op, "remove") || !strcmp(op, "rmdir"))
	{
		int ret = !strcmp(op, "mkdir") ? sceIoMkdir(path, 0777) :
			!strcmp(op, "rmdir") ? sceIoRmdir(path) : sceIoRemove(path);
		if(ret < 0)
			return CMD_ERROR;
		SHELL_PRINT("OK\n");
		return CMD_OK;
	}
	unsigned offset;
	if(!hex_word(rel, &offset) || offset > 0x7fffffff)
		return CMD_ERROR;
	if(!strcmp(op, "read") && !rel[8])
	{
		int fd = sceIoOpen(path, PSP_O_RDONLY, 0);
		if(fd < 0)
			return CMD_ERROR;
		unsigned char bytes[128];
		char encoded[257];
		int ret = CMD_ERROR;
		if(sceIoLseek32(fd, offset, PSP_SEEK_SET) == (int)offset)
		{
			for(int i = 0; i < 32; i++)
			{
				int n = sceIoRead(fd, bytes, sizeof(bytes));
				if(n < 0)
					break;
				if(n)
				{
					encode_hex(encoded, bytes, n);
					SHELL_PRINT("DATA %s\n", encoded);
				}
				if(n < sizeof(bytes) || i == 31)
				{
					SHELL_PRINT("END\n");
					ret = CMD_OK;
					break;
				}
			}
		}
		sceIoClose(fd);
		return ret;
	}
	if(strcmp(op, "write") || rel[8] != ',')
		return CMD_ERROR;
	unsigned char bytes[128];
	char *hex = rel + 9;
	int len = strlen(hex);
	if(!len || len > 256 || len % 2)
		return CMD_ERROR;
	for(int i = 0; i < len; i += 2)
	{
		if(!is_hex(hex[i]) || !is_hex(hex[i+1]))
			return CMD_ERROR;
		bytes[i/2] = hex_to_int(hex[i]) * 16 + hex_to_int(hex[i+1]);
	}
	int fd = sceIoOpen(path, PSP_O_WRONLY | (offset ? PSP_O_APPEND : PSP_O_CREAT | PSP_O_EXCL), 0666);
	if(fd < 0)
		return CMD_ERROR;
	int ok = sceIoLseek32(fd, 0, PSP_SEEK_END) == (int)offset &&
		sceIoWrite(fd, bytes, len/2) == len/2;
	if(sceIoClose(fd) < 0 || !ok)
		return CMD_ERROR;
	SHELL_PRINT("OK\n");
	return CMD_OK;
}
