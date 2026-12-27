/* Exercise both handshakes without a USB device, including a pending reply. */
#include <time.h>
static int mock_clock_gettime(clockid_t clock, struct timespec *now);
#define clock_gettime mock_clock_gettime
#define main usbhostfs_pc_main
#include "../usbhostfs_pc/main.c"
#undef main
#undef clock_gettime
#include "../usbhostfs/session.h"
#include <assert.h>

static int revision, writes, reads;
static struct HostFsSession request;
static enum { FRESH, STALE, TIMEOUT, WRONG, SHORT_WRITE, WRITE_TIMEOUT, SLOW } scenario;
static size_t stale_bytes;
static int fragment_size;
static int64_t mock_ms;
static unsigned int last_read_timeout;

static int mock_clock_gettime(clockid_t clock, struct timespec *now)
{
	assert(clock == CLOCK_MONOTONIC);
	now->tv_sec = mock_ms / 1000;
	now->tv_nsec = (mock_ms % 1000) * 1000000;
	return 0;
}

libusb_device * LIBUSB_CALL libusb_get_device(libusb_device_handle *dev)
{
	return NULL;
}

int LIBUSB_CALL libusb_get_device_descriptor(libusb_device *dev,
		struct libusb_device_descriptor *desc)
{
	memset(desc, 0, sizeof(*desc));
	desc->bcdDevice = revision;
	return 0;
}

int LIBUSB_CALL libusb_bulk_transfer(libusb_device_handle *dev, unsigned char ep,
		unsigned char *data, int length, int *transferred, unsigned int timeout)
{
	assert(timeout > 0);
	*transferred = length;
	if(ep == 0x81)
	{
		reads++;
		last_read_timeout = timeout;
		if(scenario == TIMEOUT)
			return LIBUSB_ERROR_TIMEOUT;
		if(revision == HOSTFS_SESSION_VERSION)
		{
			assert(length >= sizeof(request));
			if(stale_bytes)
			{
				size_t n = fragment_size < length ? fragment_size : length;
				if(n > stale_bytes)
					n = stale_bytes;
				memset(data, 0xA5, n);
				*transferred = n;
				stale_bytes -= n;
				return 0;
			}
			struct HostFsSession reply = request;
			if(scenario == SLOW)
			{
				unsigned int delay = USB_TIMEOUT / 2 + 1;
				mock_ms += timeout < delay ? timeout : delay;
			}
			if(scenario == WRONG || scenario == SLOW || (scenario == STALE && reads == 1))
				reply.cookie ^= 1;
			memcpy(data, &reply, sizeof(reply));
			*transferred = sizeof(reply);
		}
		else
		{
			struct HostFsHelloCmd hello = {{LE32(HOSTFS_MAGIC), LE32(HOSTFS_CMD_HELLO), 0}};
			if(scenario == WRONG)
				hello.cmd.command = LE32(HOSTFS_CMD_WRITE);
			assert(length >= sizeof(hello));
			memcpy(data, &hello, sizeof(hello));
			*transferred = sizeof(hello);
		}
		return 0;
	}

	writes++;
	if(revision == HOSTFS_SESSION_VERSION)
	{
		assert(ep == 3 && length == sizeof(request));
		memcpy(&request, data, sizeof(request));
		assert(LE32(request.magic) == HOSTFS_SESSION_MAGIC);
	}
	else
	{
		assert(ep == 2);
		assert(length == (writes == 1 ? sizeof(uint32_t) : sizeof(struct HostFsHelloResp)));
	}
	if(scenario == WRITE_TIMEOUT)
	{
		*transferred = 0;
		return LIBUSB_ERROR_TIMEOUT;
	}
	if(scenario == SHORT_WRITE)
		(*transferred)--;
	if(scenario == SLOW)
		mock_ms += timeout - 1;
	return 0;
}

static int connect_test(int version, int test)
{
	revision = version;
	scenario = test;
	writes = reads = 0;
	mock_ms = last_read_timeout = 0;
	g_timeout = 0;
	return handshake(NULL);
}

static int drain_test(size_t bytes, int fragment)
{
	stale_bytes = bytes;
	fragment_size = fragment;
	int result = connect_test(HOSTFS_SESSION_VERSION, FRESH);
	stale_bytes = 0;
	return result;
}

int main(void)
{
	const uint32_t commands[] = { HOSTFS_CMD_READ, HOSTFS_CMD_WRITE, HOSTFS_CMD_LSEEK,
		HOSTFS_CMD_IOCTL, HOSTFS_CMD_CLOSE, HOSTFS_CMD_DREAD, HOSTFS_CMD_DCLOSE };
	int old = hostfs_tag_handle(1, 3);
	int current = hostfs_tag_handle(2, 3);

	assert(old != current);
	assert(hostfs_tag_handle(1, -2) == -2);
	assert(hostfs_tag_handle(1, 256) < 0);
	assert(hostfs_tag_handle(HOSTFS_LAST_SESSION + 1, 3) < 0);
	for(size_t i = 0; i < sizeof(commands)/sizeof(commands[0]); i++)
	{
		struct HostFsWriteCmd cmd = {{HOSTFS_MAGIC, commands[i], 0}, old};
		assert(!hostfs_prepare_command(2, &cmd.cmd));
		cmd.fid = current;
		assert(hostfs_prepare_command(2, &cmd.cmd) && cmd.fid == 3);
	}

	assert(connect_test(HOSTFS_SESSION_VERSION, FRESH) && writes == 1 && reads == 1);
	assert(connect_test(HOSTFS_SESSION_VERSION, STALE) && writes == 1 && reads == 2);
	assert(drain_test(HOSTFS_MAX_BLOCK, USB_BULK_PACKET_SIZE) == HANDSHAKE_READY);
	assert(writes == 1 && reads == HOSTFS_MAX_BLOCK / USB_BULK_PACKET_SIZE + 1);
	/* A full interrupted bulk transfer, including its header and an old ACK. */
	assert(drain_test(USB_SESSION_DRAIN_LIMIT, USB_BULK_PACKET_SIZE) == HANDSHAKE_READY);
	assert(drain_test(USB_SESSION_DRAIN_LIMIT, 64) == HANDSHAKE_READY);
	assert(drain_test(USB_SESSION_DRAIN_LIMIT + 1, USB_BULK_PACKET_SIZE) == HANDSHAKE_RETRY);
	assert(!connect_test(HOSTFS_SESSION_VERSION, WRONG) && writes == 1);
	assert(reads == USB_SESSION_DRAIN_LIMIT / sizeof(request) + 1);
	/* Even continuous successful reads cannot extend the overall deadline. */
	assert(connect_test(HOSTFS_SESSION_VERSION, SLOW) == HANDSHAKE_RETRY);
	assert(writes == 1 && mock_ms == USB_SESSION_TIMEOUT && last_read_timeout < USB_TIMEOUT);
	assert(!connect_test(HOSTFS_SESSION_VERSION, TIMEOUT) && writes == 1 && reads == 1);
	assert(!connect_test(HOSTFS_SESSION_VERSION, SHORT_WRITE) && reads == 0);
	assert(connect_test(HOSTFS_SESSION_VERSION, WRITE_TIMEOUT) == HANDSHAKE_RETRY && writes == 1 && reads == 0);
	assert(connect_test(0x100, WRITE_TIMEOUT) == HANDSHAKE_LEGACY_RETRY && writes == 1 && reads == 0);
	assert(connect_test(0x100, SHORT_WRITE) == HANDSHAKE_LEGACY_RETRY && writes == 1 && reads == 0);
	assert(connect_test(0x100, FRESH) && writes == 2 && reads == 1);
	assert(connect_test(0x100, WRONG) == HANDSHAKE_REPLUG && writes == 1);
	assert(connect_test(0x100, TIMEOUT) == HANDSHAKE_REPLUG && writes == 1);
	puts("HostFS session test passed");
	return 0;
}
