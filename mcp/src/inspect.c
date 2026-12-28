#include "server.h"

static const char hex[] = "0123456789ABCDEFabcdef";

static json_t *address(unsigned value)
{
	char s[11];
	snprintf(s, sizeof s, "0x%08X", value);
	return json_string(s);
}

// Consume exactly one fixed-width shell record. Never accept partial rows.
static bool record(char **cursor, const char *tag, unsigned *out, size_t count)
{
	char *s = *cursor;
	if (strncmp(s, tag, strlen(tag)))
		return false;
	s += strlen(tag);
	for (size_t i = 0; i < count; ++i)
	{
		if (*s++ != ' ' || strspn(s, hex) != 8)
			return false;
		out[i] = (unsigned)strtoul(s, NULL, 16);
		s += 8;
	}
	if (*s != '\n')
		return false;
	*cursor = s + 1;
	return true;
}

static json_t *read_name(char *s)
{
	if (!strcmp(s, "NAME -\n"))
		return json_string("");
	if (strncmp(s, "NAME ", 5))
		return NULL;
	s += 5;
	size_t n = strspn(s, hex);
	if (!n || n > 64 || n % 2 || strcmp(s + n, "\n"))
		return NULL;
	char name[33] = {0};
	for (size_t i = 0; i < n; i += 2)
	{
		char pair[] = {s[i], s[i + 1], 0};
		if (!(name[i / 2] = (char)strtoul(pair, NULL, 16)))
			return NULL;
	}
	return device_string(name);
}

static Error details(Call *c, const char *uid, bool thread, json_t *data)
{
	char *text = NULL;
	uint32_t ret;
	Error e = shell(c, thread ? "thstat" : "modstat", uid, &text, &ret);
	if (e)
		return e;
	unsigned f[12];
	char *s = text;
	json_t *name;
	if (!record(&s, thread ? "THR1" : "MOD1", f, thread ? 12 : 8) ||
		f[0] != strtoul(uid, NULL, 16) || !(name = read_name(s)))
	{
		free(text);
		return "PROTOCOL_ERROR";
	}
	free(text);
	json_object_set_new(data, "name", name);
	json_object_set_new(data, "uid", address(f[0]));
	json_object_set_new(data, "attributes", address(f[1]));
	if (thread)
	{
		json_object_set_new(data, "status", address(f[2]));
		json_object_set_new(data, "entry", address(f[3]));
		json_object_set_new(data, "stackAddress", address(f[4]));
		json_object_set_new(data, "stackBytes", json_integer(f[5]));
		json_object_set_new(data, "initialPriority", json_integer(f[6]));
		json_object_set_new(data, "currentPriority", json_integer(f[7]));
		json_object_set_new(data, "waitType", json_integer(f[8]));
		json_object_set_new(data, "waitId", address(f[9]));
		char clocks[19];
		snprintf(clocks, sizeof clocks, "0x%08X%08X", f[10], f[11]);
		json_object_set_new(data, "runClocks", json_string(clocks));
	}
	else
	{
		json_object_set_new(data, "entry", address(f[2]));
		json_object_set_new(data, "gp", address(f[3]));
		json_object_set_new(data, "textAddress", address(f[4]));
		json_object_set_new(data, "textBytes", json_integer(f[5]));
		json_object_set_new(data, "dataBytes", json_integer(f[6]));
		json_object_set_new(data, "bssBytes", json_integer(f[7]));
	}
	return NULL;
}

void track_launch(Call *c, const char *uid)
{
	json_t *build;
	size_t i;
	json_object_del(server.tracked, uid);
	json_array_foreach (json_object_get(server.manifest, "builds"), i, build)
	{
		if (!json_equal(json_object_get(build, "id"), json_object_get(c->args, "id")))
			continue;
		json_t *symbols = json_object_get(build, "symbols");
		if (!symbols)
			return;
		// The launch already succeeded. A missing snapshot must not turn it
		// into a failed launch that the caller might repeat.
		json_t *info = json_object();
		bool ok = json_object_size(server.tracked) < 64 && !details(c, uid, false, info);
		if (ok)
		{
			unsigned attr =
				strtoul(json_string_value(json_object_get(info, "attributes")), NULL, 16);
			unsigned base =
				strtoul(json_string_value(json_object_get(info, "textAddress")), NULL, 16);
			ok = !(attr & 0xf000) && base >= 0x08800000 && base < 0x0c000000;
		}
		if (ok)
		{
			json_t *item = json_pack("{s:O}", "info", info);
			json_object_set(item, "symbols", symbols);
			ok = !json_object_set_new(server.tracked, uid, item);
		}
		json_decref(info);
		json_object_set_new(c->data, "tracked", json_boolean(ok));
		return;
	}
}

static void symbolize(json_t *frame, unsigned offset)
{
	const char *uid = json_string_value(json_object_get(frame, "moduleUid"));
	json_t *item = json_object_get(server.tracked, uid);
	json_t *info = json_object_get(item, "info");
	if (!info ||
		!json_equal(json_object_get(info, "textAddress"), json_object_get(frame, "textAddress")) ||
		offset >= json_integer_value(json_object_get(info, "textBytes")))
		return;
	json_object_set(frame, "moduleName", json_object_get(info, "name"));
	size_t i;
	json_t *entry;
	json_array_foreach (json_object_get(item, "symbols"), i, entry)
	{
		json_int_t delta = offset - json_integer_value(json_array_get(entry, 0));
		if (delta >= 0 && delta < json_integer_value(json_array_get(entry, 1)))
		{
			json_object_set(frame, "symbol", json_array_get(entry, 2));
			json_object_set_new(frame, "symbolOffset", json_integer(delta));
			break;
		}
	}
}

static Error exception_info(json_t *data, char *s)
{
	static const char *fields[] = {"threadUid", "epc", "cause", "badVAddr", "status",
								   "hi",		"lo",  "type",	"drcntl"};
	static const char *names[] = {"zero", "at", "v0", "v1", "a0", "a1", "a2", "a3",
								  "t0",	  "t1", "t2", "t3", "t4", "t5", "t6", "t7",
								  "s0",	  "s1", "s2", "s3", "s4", "s5", "s6", "s7",
								  "t8",	  "t9", "k0", "k1", "gp", "sp", "fp", "ra"};
	unsigned f[9], row[4];
	if (!record(&s, "EX1", f, countof(fields)) || f[7] > 1)
		return "PROTOCOL_ERROR";
	for (size_t i = 0; i < countof(fields); i++)
		if (f[7] ? (i != 2 && i != 3) : i != 8)
			json_object_set_new(data, fields[i], address(f[i]));
	json_t *regs = json_object(), *frames = json_array();
	json_object_set_new(data, "registers", regs);
	json_object_set_new(data, "frames", frames);
	json_object_set_new(data, "bestEffort", json_true());
	unsigned pc = f[1];
	for (size_t i = 0; i < countof(names); i += 4)
	{
		if (!record(&s, "GPR", row, 4))
			return "PROTOCOL_ERROR";
		for (size_t j = 0; j < 4; j++)
			json_object_set_new(regs, names[i + j], address(row[j]));
	}
	unsigned sp = row[1]; // Register 29 in the last GPR record.
	while (*s)
	{
		size_t depth = json_array_size(frames);
		if (depth >= 16 || !record(&s, "FRAME", row, 4) || row[2] < row[1] || (row[2] & 3) ||
			(!depth && (row[2] != pc || row[3] != sp)) || (depth && row[3] <= sp))
			return "PROTOCOL_ERROR";
		sp = row[3];
		json_t *frame = json_object();
		json_array_append_new(frames, frame);
		json_object_set_new(frame, "moduleUid", address(row[0]));
		json_object_set_new(frame, "textAddress", address(row[1]));
		json_object_set_new(frame, "pc", address(row[2]));
		json_object_set_new(frame, "sp", address(sp));
		json_object_set_new(frame, "offset", json_integer(row[2] - row[1]));
		symbolize(frame, row[2] - row[1]);
	}
	return NULL;
}

static Error monitor(Call *c)
{
	int samples = json_integer_value(json_object_get(c->args, "samples"));
	int interval = json_integer_value(json_object_get(c->args, "interval_ms"));
	if ((samples - 1) * interval > 15000)
		return "INVALID_ARGUMENT";
	json_t *rows = json_array();
	json_object_set_new(c->data, "samples", rows);
	int64_t start = now_ms();
	c->deadline += (samples - 1) * interval;
	for (int i = 0; i < samples; i++)
	{
		if (i && wait_io(-1, 0, start + i * interval) < 0)
			return "CANCELLED";
		json_t *row = json_object();
		json_array_append_new(rows, row);
		Error e = diagnostic(c, MEMORY, row, NULL);
		if (e)
			return e;
		json_object_set_new(row, "elapsedMs", json_integer(now_ms() - start));
	}
	return NULL;
}

static Error device(Call *c)
{
	static const char *names[] = {
		"modelId",		  "cpuMHz",	  "busMHz",			"externalPower",
		"batteryPresent", "charging", "batteryPercent", "batteryMillivolts",
		"batteryCelsius"};
	unsigned f[countof(names)];
	char *text = NULL;
	uint32_t ret;
	Error e = sync_shell(c);
	if (!e)
		e = shell(c, "devstat", NULL, &text, &ret);
	if (e)
		return e;
	char *s = text;
	if (!record(&s, "DEV1", f, countof(f)) || *s)
		e = "PROTOCOL_ERROR";
	else
		for (size_t i = 0; i < countof(f); i++)
			json_object_set_new(c->data, names[i],
								f[i] > INT32_MAX   ? json_null()
								: i >= 3 && i <= 5 ? json_boolean(f[i])
												   : json_integer(f[i]));
	free(text);
	return e;
}

static Error user_operation(Call *c, const char *uid)
{
	static const char *verbs[] = {[STOP_MODULE] = "stop", [UNLOAD_MODULE] = "unload",
								  [LIST_BP] = "list",	  [SET_BP] = "set",
								  [CLEAR_BP] = "clear",	  [STEP] = "step",
								  [RESUME] = "resume"};
	const char *verb = verbs[c->tool];
	char arg[48], *text = NULL;
	uint32_t ret;
	unsigned offset = json_integer_value(json_object_get(c->args, "offset"));
	if (!uid)
		snprintf(arg, sizeof arg, "%s:%d", verb,
				 (int)json_integer_value(json_object_get(c->args, "index")));
	else if (c->tool == SET_BP || c->tool == CLEAR_BP)
	{

		snprintf(arg, sizeof arg, "%s:%s:%08X", verb, uid + 2, offset);
	}
	else
		snprintf(arg, sizeof arg, "%s:%s", verb, uid + 2);
	Error e = shell(c, "userop", arg, &text, &ret);
	if (e)
		return e;
	char *s = text;
	unsigned f[3];
	if (uid)
		json_object_set_new(c->data, "uid", json_string(uid));
	if (c->tool == LIST_BP)
	{
		json_t *items = json_array();
		json_object_set_new(c->data, "breakpoints", items);
		while (strcmp(s, "END\n"))
		{
			if (json_array_size(items) >= 32 || !record(&s, "BP1", f, 3))
			{
				e = "PROTOCOL_ERROR";
				break;
			}
			json_t *bp = json_object();
			json_array_append_new(items, bp);
			json_object_set_new(bp, "address", address(f[0]));
			json_object_set_new(bp, "offset", json_integer(f[1]));
			json_object_set_new(bp, "flags", json_integer(f[2]));
		}
	}
	else if (!uid)
	{
		if (strcmp(s, "RESUMED\n"))
			e = "PROTOCOL_ERROR";
		else
			json_object_set_new(c->data, "state", json_string("submitted"));
	}
	else if (c->tool == SET_BP || c->tool == CLEAR_BP)
	{
		if (!record(&s, "BP1", f, 1) || *s)
			e = "PROTOCOL_ERROR";
		else
			json_object_set_new(c->data, "address", address(f[0]));
	}
	else if (!record(&s, "OK", f, 1) || *s || f[0] != strtoul(uid, NULL, 16) || ret > INT32_MAX)
		e = "PROTOCOL_ERROR";
	else
	{
		if (c->tool == UNLOAD_MODULE)
			json_object_del(server.tracked, uid);
		json_object_set_new(c->data, "state",
							json_string(c->tool == STOP_MODULE ? "stopped" : "unloaded"));
	}
	if (e && c->tool != LIST_BP)
		c->unknown = true;
	free(text);
	return e;
}

Error inspect(Call *c)
{
	if ((c->tool == SET_BP || c->tool == CLEAR_BP) &&
		(json_integer_value(json_object_get(c->args, "offset")) & 3))
		return "INVALID_ARGUMENT";
	if (c->tool == MONITOR)
		return monitor(c);
	if (c->tool == DEVICE_INFO)
		return device(c);
	if (c->tool == RESUME || c->tool == STEP)
	{
		Error e = sync_shell(c);
		return e ? e : user_operation(c, NULL);
	}
	if (c->tool == EXCEPTION_INFO)
	{
		int index = (int)json_integer_value(json_object_get(c->args, "index"));
		char arg[] = {(char)('0' + index), 0};
		char *text = NULL;
		uint32_t ret;
		Error e = sync_shell(c);
		if (!e)
			e = shell(c, "exstat", arg, &text, &ret);
		if (!e)
		{
			json_object_set_new(c->data, "index", json_integer(index));
			e = exception_info(c->data, text);
		}
		free(text);
		return e;
	}
	const char *arg = json_string_value(json_object_get(c->args, "uid"));
	if (!arg || strncmp(arg, "0x", 2) || strspn(arg + 2, hex) != 8)
		return "INVALID_ARGUMENT";
	unsigned value = strtoul(arg, NULL, 16);
	if (!value || value > INT32_MAX)
		return "INVALID_ARGUMENT";
	char uid[11];
	snprintf(uid, sizeof uid, "0x%08X", value);
	Error e = sync_shell(c);
	if (e)
		return e;
	if (c->tool == MODULE_INFO || c->tool == THREAD_INFO)
		return details(c, uid, c->tool == THREAD_INFO, c->data);
	return user_operation(c, uid);
}
