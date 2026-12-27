#include <assert.h>
#include <stdio.h>
#define __PSPLINK_H
#define SHELL_PRINT(...) ((void)0)
#include "../psplink/bitmap.c"

static enum { OK, OPEN_ERROR, WRITE_ERROR, ZERO_WRITE, CLOSE_ERROR } fault;
static unsigned int total;
static int opened, closed;

int sceIoOpen(const char *path, int flags, int mode)
{
	assert(flags == (PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC));
	opened++;
	total = 0;
	return fault == OPEN_ERROR ? -1 : 7;
}

int sceIoWrite(int fd, const void *data, unsigned int size)
{
	assert(fd == 7);
	if(total && fault == WRITE_ERROR)
		return -1;
	if(total && fault == ZERO_WRITE)
		return 0;
	if(size > 8192)
		size = 8192;
	total += size;
	return size;
}

int sceIoClose(int fd)
{
	assert(fd == 7);
	closed++;
	return fault == CLOSE_ERROR ? -1 : 0;
}

static void test_bitmap(void)
{
	static uint32_t frame[480 * 272];
	static unsigned char buffer[512 * 1024];
	const struct BitmapHeader *header = (const struct BitmapHeader *)buffer;
	frame[271 * 480] = 0x123456;
	assert(bitmapWrite(frame, buffer, 480, -1, "bad.bmp") < 0);
	assert(bitmapWrite(frame, buffer, 479, PSP_DISPLAY_PIXEL_FORMAT_565, "bad.bmp") < 0);
	assert(!opened);
	for(int fmt = PSP_DISPLAY_PIXEL_FORMAT_565; fmt <= PSP_DISPLAY_PIXEL_FORMAT_8888; ++fmt)
	{
		assert(bitmapWrite(frame, buffer, 480, fmt, "ok.bmp") == 0);
		assert(total == 54 + 480 * 272 * 3 && header->filesize == total);
		assert(!memcmp(header->id, "BM", 2) && header->offset == 54);
		assert(opened == closed);
	}
	assert(!memcmp(buffer + 54, "\x12\x34\x56", 3));
	for(fault = OPEN_ERROR; fault <= CLOSE_ERROR; fault++)
	{
		opened = closed = 0;
		assert(bitmapWrite(frame, buffer, 480, PSP_DISPLAY_PIXEL_FORMAT_8888, "fail.bmp") < 0);
		assert(opened == 1 && closed == (fault != OPEN_ERROR));
	}
}

int main(void)
{
	test_bitmap();
	puts("PSPLink bitmap tests passed");
	return 0;
}
