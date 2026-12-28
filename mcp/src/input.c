#include "server.h"
#if WITH_JOY
#include "pspctrl.h"
#include "../../pspsh/joy.h"
#include "../../tools/remotejoy/remotejoy.h"
#include "../../usbhostfs/usbasync.h"

static const struct
{
	const char *name;
	unsigned mask;
} buttons[] = {
	{"cross", PSP_CTRL_CROSS},		 {"circle", PSP_CTRL_CIRCLE}, {"square", PSP_CTRL_SQUARE},
	{"triangle", PSP_CTRL_TRIANGLE}, {"up", PSP_CTRL_UP},		  {"down", PSP_CTRL_DOWN},
	{"left", PSP_CTRL_LEFT},		 {"right", PSP_CTRL_RIGHT},	  {"ltrigger", PSP_CTRL_LTRIGGER},
	{"rtrigger", PSP_CTRL_RTRIGGER}, {"start", PSP_CTRL_START},	  {"select", PSP_CTRL_SELECT}};

static int duration(json_t *v)
{
	json_t *ms = json_object_get(v, "duration_ms");
	return ms ? json_integer_value(ms) : JOY_DURATION_DEFAULT_MS;
}

// Once a packet has started, finish its remaining bytes before sending
// release. Cleanup must still make progress after a signal or stdin EOF.
static bool packet(unsigned type, unsigned value, int64_t until, bool cleanup)
{
	uint32_t fields[] = {JOY_MAGIC, type, value};
	unsigned char bytes[12];
	for (size_t i = 0; i < sizeof bytes; i++)
		bytes[i] = (unsigned char)(fields[i / 4] >> (8 * (i % 4)));
	size_t sent = 0;
	while (sent < sizeof bytes)
	{
		int64_t left = until - now_ms();
		if (left <= 0 || server.joy < 0)
			break;
		if (cleanup || sent)
		{
			struct pollfd p = {server.joy, POLLOUT, 0};
			int rc = poll(&p, 1, left > 100 ? 100 : (int)left);
			if (!rc || (rc < 0 && errno == EINTR))
				continue;
			if (rc < 0)
				break;
		}
		else if (wait_io(server.joy, POLLOUT, until) <= 0)
			return false;
		ssize_t n = send(server.joy, bytes + sent, sizeof bytes - sent, 0);
		if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
			continue;
		if (n <= 0)
			break;
		sent += n;
	}
	if (sent == sizeof bytes)
		return true;
	disconnect(&server.joy);
	server.joy_lost = true;
	return false;
}

static Error step(Call *c, json_t *v)
{
	int ms = duration(v);
	json_t *keys = json_object_get(v, "buttons");
	if (string_is(json_object_get(v, "kind"), "wait"))
	{
		if (wait_io(-1, 0, now_ms() + ms) < 0)
			return "CANCELLED";
		return NULL;
	}
	unsigned mask = 0;
	size_t i;
	json_t *key;
	json_array_foreach (keys, i, key)
		for (size_t j = 0; j < countof(buttons); j++)
			if (string_is(key, buttons[j].name))
				mask |= buttons[j].mask;
	bool all = c->tool == RELEASE;
	bool ok = true;
	c->activated = true;
	c->released = false;
	c->phase = "input";
	if (!all)
	{
		if (keys)
			ok = packet(TYPE_BUTTON_DOWN, mask, c->deadline, false);
		else
			ok = packet(TYPE_ANALOG_X, json_integer_value(json_object_get(v, "x")), c->deadline,
						false) &&
				 packet(TYPE_ANALOG_Y, json_integer_value(json_object_get(v, "y")), c->deadline,
						false);
		if (ok)
			ok = wait_io(-1, 0, now_ms() + ms) >= 0;
	}
	c->phase = "release";
	int64_t until = now_ms() + 500;
	bool released = true;
	if (keys || all)
		released = packet(TYPE_BUTTON_UP, all ? UINT32_MAX : mask, until, true);
	if (!keys && released)
		released = packet(TYPE_ANALOG_X, JOY_ANALOG_CENTER, until, true) &&
				   packet(TYPE_ANALOG_Y, JOY_ANALOG_CENTER, until, true);
	c->released = released;
	if (!released || !ok)
		c->unknown = true;
	if (!released)
	{
		fprintf(stderr, "RemoteJoy release uncertain. Check PSP and use pspsh joy release.\n");
		return "RELEASE_UNCERTAIN";
	}
	return ok ? NULL : "CONNECTION_LOST";
}

#define WIDTH 240
#define HEIGHT 136
#define PIXELS (WIDTH * HEIGHT)

static Error receive_bytes(Call *c, unsigned char *p, size_t left)
{
	while (left)
	{
		if (wait_io(server.joy, POLLIN, c->deadline) <= 0)
			return "REPLY_TIMEOUT";
		ssize_t n = recv(server.joy, p, left, 0);
		if (n < 0 && (errno == EAGAIN || errno == EINTR || errno == EWOULDBLOCK))
			continue;
		if (n <= 0)
			return "CONNECTION_LOST";
		p += n;
		left -= n;
	}
	return NULL;
}

static unsigned word(const unsigned char *p)
{
	return p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}

// RemoteJoy converts 8888 to 5650 unless FULLCOLOR is requested. Record
// the three 16-bit pixel formats as planar BT.601 limited-range YUV444.
static void convert(unsigned char *dst, const unsigned char *src, unsigned mode)
{
	unsigned bits = mode == 2 ? 4 : 5, green = mode == 0 ? 6 : bits;
	unsigned mask = (1u << bits) - 1, gmask = (1u << green) - 1;
	for (size_t i = 0; i < PIXELS; i++)
	{
		unsigned v = src[2 * i] | (unsigned)src[2 * i + 1] << 8;
		int r = (v & mask) * 255 / mask;
		int g = ((v >> bits) & gmask) * 255 / gmask;
		int b = ((v >> (bits + green)) & mask) * 255 / mask;
		dst[i] = (66 * r + 129 * g + 25 * b + 128) / 256 + 16;
		dst[i + PIXELS] = (-38 * r - 74 * g + 112 * b + 32896) / 256;
		dst[i + 2 * PIXELS] = (112 * r - 94 * g - 18 * b + 32896) / 256;
	}
}

static Error video(Call *c)
{
	char path[4096];
	if (snprintf(path, sizeof path, "%s/psplink-XXXXXX", server.video_dir) >= (int)sizeof path)
		return "VIDEO_IO";
	int fd = mkstemp(path);
	if (fd < 0)
		return "VIDEO_IO";
	FILE *file = fdopen(fd, "wb");
	if (!file)
	{
		close(fd);
		unlink(path);
		return "VIDEO_IO";
	}
	int frames = json_integer_value(json_object_get(c->args, "frames"));
	unsigned char *buf = malloc(5 * PIXELS);
	Error e = NULL;
	c->deadline += frames * 100;
	c->phase = "video";
	if (!buf || fprintf(file, "YUV4MPEG2 W240 H136 F10:1 Ip A1:1 C444\n") < 0)
		e = "VIDEO_IO";
	else if (!packet(TYPE_SCREEN_CMD, SCREEN_CMD_ACTIVE | SCREEN_CMD_HSIZE | SCREEN_CMD_DROPRATE(5),
					 c->deadline, false))
		e = "CONNECTION_LOST";
	int64_t start = now_ms();
	int count = 0;
	while (!e && count < frames)
	{
		unsigned char header[16];
		e = receive_bytes(c, header, sizeof header);
		if (e)
			break;
		unsigned mode = word(header + 4), size = word(header + 8);
		if (word(header) != JOY_MAGIC)
		{
			e = "PROTOCOL_ERROR";
			break;
		}
		if (mode == UINT32_MAX && !size)
			continue;
		if (mode > 2 || size != 2 * PIXELS)
		{
			e = "PROTOCOL_ERROR";
			break;
		}
		e = receive_bytes(c, buf, size);
		if (e)
			break;
		convert(buf + size, buf, mode);
		if (fputs("FRAME\n", file) < 0 || fwrite(buf + size, 1, 3 * PIXELS, file) != 3 * PIXELS)
			e = "VIDEO_IO";
		count++;
	}
	free(buf);
	// A partial frame may remain queued after cancellation. Reopen this
	// channel on the next request instead of treating pixels as a header.
	if (!packet(TYPE_SCREEN_CMD, 0, now_ms() + 500, true))
	{
		c->unknown = true;
		e = "CONNECTION_LOST";
	}
	disconnect(&server.joy);
	if (fclose(file))
		e = "VIDEO_IO";
	if (e)
	{
		unlink(path);
		return e;
	}
	json_object_set_new(c->data, "path", device_string(path));
	json_object_set_new(c->data, "format", json_string("yuv4mpegpipe"));
	json_object_set_new(c->data, "frames", json_integer(count));
	json_object_set_new(c->data, "elapsedMs", json_integer(now_ms() - start));
	return NULL;
}

Error input(Call *c)
{
	json_t *steps = json_object_get(c->args, "steps"), *v;
	size_t i;
	int total = 0;
	json_array_foreach (steps, i, v)
		total += duration(v);
	if (total > 15000)
		return "INVALID_ARGUMENT";
	if (server.joy_lost)
		return "SESSION_UNCERTAIN";
	if (c->tool != RELEASE)
	{
		bool present = false;
		json_t *modules = json_object();
		Error e = diagnostic(c, MODULES, modules, &present);
		json_decref(modules);
		if (e)
			return e;
		if (!present)
			return "REMOTEJOY_MISSING";
	}
	c->phase = "remotejoy";
	if (server.joy < 0)
		server.joy = connect_channel(ASYNC_USER, c->deadline);
	if (server.joy < 0)
		return "BRIDGE_UNREACHABLE";

	if (c->tool == VIDEO)
		return video(c);

	json_t *data = c->data;
	if (steps)
	{
		json_array_foreach (steps, i, v)
		{
			if (interrupted() || now_ms() >= c->deadline)
			{
				c->unknown = c->completed > 0;
				return "REPLY_TIMEOUT";
			}
			Error e = step(c, v);
			if (e)
				return e;
			c->completed++;
			c->deadline += duration(v);
		}
		json_object_set_new(data, "completed", json_integer(c->completed));
	}
	else
	{
		Error e = step(c, c->args);
		if (e)
			return e;
		if (c->tool != RELEASE)
		{
			json_object_set_new(data, "duration_ms", json_integer(duration(c->args)));
			if (c->tool == PRESS)
				json_object_set(data, "buttons", json_object_get(c->args, "buttons"));
			else
			{
				json_object_set(data, "x", json_object_get(c->args, "x"));
				json_object_set(data, "y", json_object_get(c->args, "y"));
			}
		}
	}
	json_object_set_new(data, "delivery", json_string("unconfirmed"));
	json_object_set_new(data, "releaseSent", json_boolean(c->released));
	return NULL;
}
#else
Error input(Call *c)
{
	(void)c;
	return "INVALID_ARGUMENT";
}
#endif
