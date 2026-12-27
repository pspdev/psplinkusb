#include "server.h"
static const char hex[] = "0123456789ABCDEFabcdef";

static void hex_field(Doc *d, Obj *o, const char *key, unsigned value, int width)
{
	char s[16];
	snprintf(s, sizeof s, "0x%0*X", width, value);
	yyjson_mut_obj_add_strcpy(d, o, key, s);
}

static Error lists(Doc *d, Obj *data, char *text, bool modules, bool *joy)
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
	Obj *items = yyjson_mut_arr(d);
	yyjson_mut_obj_add_val(d, data, modules ? "modules" : "threads", items);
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
		Obj *item = yyjson_mut_obj(d);
		yyjson_mut_arr_append(items, item);
		hex_field(d, item, "uid", uid, 8);
		yyjson_mut_obj_add_strcpy(d, item, "name", line + end);
		if (modules)
			hex_field(d, item, "attributes", attr, 4);
		if (joy && !strcmp(line + end, "RemoteJoy"))
			*joy = true;
	}
	yyjson_mut_obj_add_int(d, data, "reportedCount", reported);
	yyjson_mut_obj_add_bool(d, data, "partial", partial || reported != n);
	if (partial || reported != n)
		yyjson_mut_obj_add_strcpy(d, data, "warning", "Enumeration may be incomplete");
	return NULL;
}

static Error exceptions(Doc *d, Obj *data, char *text)
{
	Obj *items = yyjson_mut_arr(d);
	yyjson_mut_obj_add_val(d, data, "exceptions", items);
	bool registered = strcmp(text, "No exception handler registered\n") != 0;
	yyjson_mut_obj_add_bool(d, data, "handlerRegistered", registered);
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
		Obj *item = yyjson_mut_obj(d);
		yyjson_mut_arr_append(items, item);
		yyjson_mut_obj_add_int(d, item, "index", i);
		hex_field(d, item, "epc", epc, 8);
		yyjson_mut_obj_add_strcpy(d, item, "cause", s + end);
	}
	return NULL;
}

// meminfo 2 can also print partition 3. Only report the user partition.
static Error memory_info(Doc *d, Obj *data, char *text)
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
	yyjson_mut_obj_add_int(d, data, "partitionId", 2);
	yyjson_mut_obj_add_uint(d, data, "sizeBytes", size);
	yyjson_mut_obj_add_uint(d, data, "totalFreeBytes", total);
	yyjson_mut_obj_add_uint(d, data, "maxFreeBlockBytes", largest);
	return NULL;
}

Error diagnostic(Call *c, enum Tool tool, Obj *data, bool *joy)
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
	Doc *d = c->doc;
	if (tool == MEMORY)
		e = memory_info(d, data, s);
	else if (tool == MODULES || tool == THREADS)
		e = lists(d, data, s, tool == MODULES, joy);
	else if (tool == EXCEPTIONS)
		e = exceptions(d, data, s);
	else if (tool == STATUS)
	{
		s[strcspn(s, "\n")] = 0;
		unsigned a, b, f;
		if (strncmp(s, "PSPLink v", 9) || strlen(s) > 128 ||
			sscanf(s + 9, "%3u.%3u.%3u", &a, &b, &f) != 3)
			e = "PROTOCOL_ERROR";
		else
		{
			yyjson_mut_obj_add_strcpy(d, data, "version", s + 8);
			yyjson_mut_obj_add_bool(d, data, "bridgeConnected", true);
			yyjson_mut_obj_add_bool(d, data, "shellResponsive", true);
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
			yyjson_mut_obj_add_strcpy(d, data, "firmware", fw);
			hex_field(d, data, "devkitVersion", rev, 8);
		}
	}
	free(s);
	return e;
}
