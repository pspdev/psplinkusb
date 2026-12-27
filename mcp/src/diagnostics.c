#include "server.h"
static const char hex[] = "0123456789ABCDEFabcdef";

static void hex_field(json_t *o, const char *key, unsigned value, int width)
{
	char s[16];
	snprintf(s, sizeof s, "0x%0*X", width, value);
	json_object_set_new(o, key, json_string(s));
}

static Error lists(json_t *data, char *text, bool modules, bool *joy)
{
	char *save = NULL, *line = strtok_r(text, "\n", &save);
	int end = 0;
	unsigned reported = 0, seen[100], n = 0;
	if (!line)
		return "PROTOCOL_ERROR";
	sscanf(line, modules ? "<Module List (%3u modules)>%n" : "<Thread List (%3u entries)>%n",
		   &reported, &end);
	if (!end || line[end] || reported > 100)
		return "PROTOCOL_ERROR";
	json_t *items = json_array();
	json_object_set_new(data, modules ? "modules" : "threads", items);
	bool partial = reported == 100;
	while ((line = strtok_r(NULL, "\n", &save)))
	{
		if (!strncmp(line, "ERROR: Unknown ", 15))
		{
			partial = true;
			continue;
		}
		unsigned uid = 0, attr = 0;
		end = 0;
		if (n >= 100 || strncmp(line, "UID: 0x", 7) || strspn(line + 7, hex) != 8)
			return "PROTOCOL_ERROR";
		if (modules)
		{
			sscanf(line, "UID: 0x%8x Attr: %4x - Name: %n", &uid, &attr, &end);
			if (!end || !strstr(line, " Attr: ") || strspn(strstr(line, " Attr: ") + 7, hex) != 4)
				return "PROTOCOL_ERROR";
		}
		else
			sscanf(line, "UID: 0x%8x - Name: %n", &uid, &end);
		if (!end || !line[end] || strlen(line + end) > 128)
			return "PROTOCOL_ERROR";
		for (unsigned i = 0; i < n; i++)
			if (seen[i] == uid)
				return "PROTOCOL_ERROR";
		seen[n++] = uid;
		json_t *item = json_object();
		json_array_append_new(items, item);
		hex_field(item, "uid", uid, 8);
		json_object_set_new(item, "name", device_string(line + end));
		if (modules)
			hex_field(item, "attributes", attr, 4);
		if (joy && !strcmp(line + end, "RemoteJoy"))
			*joy = true;
	}
	json_object_set_new(data, "reportedCount", json_integer(reported));
	json_object_set_new(data, "partial", json_boolean(partial || reported != n));
	if (partial || reported != n)
		json_object_set_new(data, "warning", json_string("Enumeration may be incomplete"));
	return NULL;
}

static Error exceptions(json_t *data, char *text)
{
	json_t *items = json_array();
	json_object_set_new(data, "exceptions", items);
	bool registered = strcmp(text, "No exception handler registered\n") != 0;
	json_object_set_new(data, "handlerRegistered", json_boolean(registered));
	if (!registered)
		return NULL;
	char *save = NULL;
	int n = 0;
	for (char *s = strtok_r(text, "\n", &save); s; s = strtok_r(NULL, "\n", &save))
	{
		unsigned i, epc;
		int end = 0;
		sscanf(s, "Exception %3u : EPC 0x%8x, Cause %n", &i, &epc, &end);
		if (!end || !s[end] || ++n > 100 || !strstr(s, "EPC 0x") ||
			strspn(strstr(s, "EPC 0x") + 6, hex) != 8)
			return "PROTOCOL_ERROR";
		json_t *item = json_object();
		json_array_append_new(items, item);
		json_object_set_new(item, "index", json_integer(i));
		hex_field(item, "epc", epc, 8);
		json_object_set_new(item, "cause", device_string(s + end));
	}
	return NULL;
}

// meminfo 2 can also print partition 3. Only report the user partition.
static Error memory_info(json_t *data, char *text)
{
	const char prefix[] = "pid: 2\nMemory Partitions:\n";
	if (strncmp(text, prefix, sizeof prefix - 1))
		return "PROTOCOL_ERROR";
	char *save = NULL;
	bool found = false;
	unsigned long size = 0, total = 0, largest = 0;
	for (char *row = strtok_r(text, "\n", &save); row; row = strtok_r(NULL, "\n", &save))
	{
		if (row[0] != '2' || row[1] != ' ')
			continue;
		char bytes[10], free_bytes[10], block[10];
		int end = 0;
		sscanf(row,
			   "2 | 0x%*8[0123456789ABCDEFabcdef] | %9[0-9] | %9[0-9] | %9[0-9] | "
			   "%*4[0123456789ABCDEFabcdef] |%n",
			   bytes, free_bytes, block, &end);
		if (found || !end || row[end])
			return "PROTOCOL_ERROR";
		size = strtoul(bytes, NULL, 10);
		total = strtoul(free_bytes, NULL, 10);
		largest = strtoul(block, NULL, 10);
		if (!size || total > size || largest > total)
			return "PROTOCOL_ERROR";
		found = true;
	}
	if (!found)
		return "PROTOCOL_ERROR";
	json_object_set_new(data, "partitionId", json_integer(2));
	json_object_set_new(data, "sizeBytes", json_integer(size));
	json_object_set_new(data, "totalFreeBytes", json_integer(total));
	json_object_set_new(data, "maxFreeBlockBytes", json_integer(largest));
	return NULL;
}

Error diagnostic(Call *c, enum Tool tool, json_t *data, bool *joy)
{
	const char *commands[] = {"ver", "pspver", "meminfo", "modlist", "thlist", "exlist"};
	Error e = sync_shell(c);
	if (e)
		return e;
	char *s = NULL;
	uint32_t ret;
	e = shell(c, commands[tool], tool == MEMORY ? "2" : NULL, &s, &ret);
	if (e)
		return e;

	if (tool == MEMORY)
		e = memory_info(data, s);
	else if (tool == MODULES || tool == THREADS)
		e = lists(data, s, tool == MODULES, joy);
	else if (tool == EXCEPTIONS)
		e = exceptions(data, s);
	else if (tool == STATUS)
	{
		s[strcspn(s, "\n")] = 0;
		unsigned a, b, f;
		if (strncmp(s, "PSPLink v", 9) || strlen(s) > 128 ||
			sscanf(s + 9, "%3u.%3u.%3u", &a, &b, &f) != 3)
			e = "PROTOCOL_ERROR";
		else
		{
			json_object_set_new(data, "version", device_string(s + 8));
			json_object_set_new(data, "bridgeConnected", json_boolean(true));
			json_object_set_new(data, "shellResponsive", json_boolean(true));
		}
	}
	else
	{
		unsigned a, b, f, rev;
		int end = 0;
		sscanf(s, "Version: %3u.%3u.%3u (0x%8x)%n", &a, &b, &f, &rev, &end);
		if (!end || strcmp(s + end, "\n") || !strstr(s, "(0x") ||
			strspn(strstr(s, "(0x") + 3, hex) != 8)
			e = "PROTOCOL_ERROR";
		else
		{
			char fw[20];
			snprintf(fw, sizeof fw, "%u.%u.%u", a, b, f);
			json_object_set_new(data, "firmware", json_string(fw));
			hex_field(data, "devkitVersion", rev, 8);
		}
	}
	free(s);
	return e;
}
