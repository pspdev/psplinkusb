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

static int duration(Val *v)
{
	Val *ms = yyjson_obj_get(v, "duration_ms");
	return ms ? yyjson_get_int(ms) : JOY_DURATION_DEFAULT_MS;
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

static Error step(Call *c, Val *v)
{
	int ms = duration(v);
	Val *keys = yyjson_obj_get(v, "buttons");
	if (yyjson_equals_str(yyjson_obj_get(v, "kind"), "wait"))
	{
		if (wait_io(-1, 0, now_ms() + ms) < 0)
			return "CANCELLED";
		return NULL;
	}
	unsigned mask = 0;
	size_t i, n;
	Val *key;
	yyjson_arr_foreach (keys, i, n, key)
		for (size_t j = 0; j < countof(buttons); j++)
			if (yyjson_equals_str(key, buttons[j].name))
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
			ok =
				packet(TYPE_ANALOG_X, yyjson_get_int(yyjson_obj_get(v, "x")), c->deadline, false) &&
				packet(TYPE_ANALOG_Y, yyjson_get_int(yyjson_obj_get(v, "y")), c->deadline, false);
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

Error input(Call *c)
{
	Val *steps = yyjson_obj_get(c->args, "steps"), *v;
	size_t i, n;
	int total = 0;
	yyjson_arr_foreach (steps, i, n, v)
		total += duration(v);
	if (total > 15000)
		return "INVALID_ARGUMENT";
	if (server.joy_lost)
		return "SESSION_UNCERTAIN";
	if (c->tool != RELEASE)
	{
		bool present = false;
		Error e = diagnostic(c, MODULES, yyjson_mut_obj(c->doc), &present);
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
	Doc *d = c->doc;
	Obj *data = c->data;
	if (steps)
	{
		yyjson_arr_foreach (steps, i, n, v)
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
		yyjson_mut_obj_add_int(d, data, "completed", c->completed);
	}
	else
	{
		Error e = step(c, c->args);
		if (e)
			return e;
		if (c->tool != RELEASE)
		{
			yyjson_mut_obj_add_int(d, data, "duration_ms", duration(c->args));
			if (c->tool == PRESS)
				yyjson_mut_obj_add_val(d, data, "buttons",
									   yyjson_val_mut_copy(d, yyjson_obj_get(c->args, "buttons")));
			else
			{
				yyjson_mut_obj_add_int(d, data, "x", yyjson_get_int(yyjson_obj_get(c->args, "x")));
				yyjson_mut_obj_add_int(d, data, "y", yyjson_get_int(yyjson_obj_get(c->args, "y")));
			}
		}
	}
	yyjson_mut_obj_add_strcpy(d, data, "delivery", "unconfirmed");
	yyjson_mut_obj_add_bool(d, data, "releaseSent", c->released);
	return NULL;
}
#else
Error input(Call *c)
{
	(void)c;
	return "INVALID_ARGUMENT";
}
#endif
