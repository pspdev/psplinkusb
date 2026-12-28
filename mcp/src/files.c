#include "server.h"

static const char digits[] = "0123456789ABCDEFabcdef";

bool valid_relative(const char *path)
{
	const char *chars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_- .";
	if (!path || !*path || strstr(path, ".."))
		return false;
	for (;;)
	{
		size_t n = strspn(path, chars);
		if (!n || path[0] == ' ' || path[n - 1] == '.' || path[n - 1] == ' ')
			return false;
		if (!path[n])
			return true;
		if (path[n] != '/')
			return false;
		path += n + 1;
	}
}

static Error directory(json_t *data, char *s)
{
	json_t *entries = json_array();
	json_object_set_new(data, "entries", entries);
	while (strcmp(s, "END\n") && strcmp(s, "MORE\n"))
	{
		if (json_array_size(entries) >= 128 || strncmp(s, "FILE ", 5) ||
			strspn(s + 5, digits) != 8 || s[13] != ' ' || strspn(s + 14, digits) != 8 ||
			s[22] != ' ')
			return "PROTOCOL_ERROR";
		unsigned dir = strtoul(s + 5, NULL, 16), size = strtoul(s + 14, NULL, 16);
		s += 23;
		size_t n = strspn(s, digits);
		if (dir > 1 || !n || n > 510 || n % 2 || s[n] != '\n')
			return "PROTOCOL_ERROR";
		char name[256] = {0};
		for (size_t i = 0; i < n; i += 2)
		{
			char byte[] = {s[i], s[i + 1], 0};
			if (!(name[i / 2] = (char)strtoul(byte, NULL, 16)))
				return "PROTOCOL_ERROR";
		}
		json_t *entry = json_object();
		json_array_append_new(entries, entry);
		json_object_set_new(entry, "name", device_string(name));
		json_object_set_new(entry, "directory", json_boolean(dir));
		json_object_set_new(entry, "sizeBytes", json_integer(size));
		s += n + 1;
	}
	json_object_set_new(data, "partial", json_boolean(*s == 'M'));
	return NULL;
}

static Error read_data(json_t *data, char *s, unsigned offset)
{
	char hex[8193];
	size_t total = 0;
	while (strcmp(s, "END\n"))
	{
		if (strncmp(s, "DATA ", 5))
			return "PROTOCOL_ERROR";
		s += 5;
		size_t n = strspn(s, digits);
		if (!n || n > 256 || n % 2 || total + n >= sizeof hex || s[n] != '\n')
			return "PROTOCOL_ERROR";
		memcpy(hex + total, s, n);
		total += n;
		s += n + 1;
	}
	json_object_set_new(data, "hex", json_stringn(hex, total));
	json_object_set_new(data, "nextOffset", json_integer(offset + total / 2));
	json_object_set_new(data, "eof", json_boolean(total < 8192));
	return NULL;
}

Error files(Call *c)
{
	static const char *verbs[] = {[LIST_FILES] = "list",  [READ_FILE] = "read",
								  [WRITE_FILE] = "write", [REMOVE_FILE] = "remove",
								  [MKDIR] = "mkdir",	  [RMDIR] = "rmdir"};
	const char *path = json_string_value(json_object_get(c->args, "path"));
	const char *hex = json_string_value(json_object_get(c->args, "hex"));
	unsigned offset = json_integer_value(json_object_get(c->args, "offset"));
	char full[181], arg[470];
	if ((path && !valid_relative(path)) || (!path && c->tool != LIST_FILES) ||
		snprintf(full, sizeof full, "%s%s%s", server.ms_root, path ? "/" : "", path ? path : "") >=
			(int)sizeof full ||
		(hex && (strlen(hex) % 2 || strspn(hex, digits) != strlen(hex))))
		return "INVALID_ARGUMENT";
	Error e = sync_shell(c);
	if (e)
		return e;
	size_t left = hex ? strlen(hex) : 0;
	do
	{
		size_t chunk = left > 256 ? 256 : left;
		if (hex)
			snprintf(arg, sizeof arg, "write:%08X,%.*s:%s", offset, (int)chunk, hex, full);
		else
			snprintf(arg, sizeof arg, "%s:%08X:%s", verbs[c->tool], offset, full);
		char *text = NULL;
		uint32_t ret;
		e = shell(c, "msio", arg, &text, &ret);
		if (!e)
		{
			if (c->tool == LIST_FILES)
				e = directory(c->data, text);
			else if (c->tool == READ_FILE)
				e = read_data(c->data, text, offset);
			else if (strcmp(text, "OK\n"))
				e = "PROTOCOL_ERROR";
		}
		free(text);
		if (e)
		{
			if (hex ||
				(c->tool != LIST_FILES && c->tool != READ_FILE && !strcmp(e, "PROTOCOL_ERROR")))
				c->unknown = true;
			return e;
		}
		if (hex)
		{
			left -= chunk;
			hex += chunk;
			offset += chunk / 2;
		}
	} while (left);
	if (hex)
		json_object_set_new(c->data, "nextOffset", json_integer(offset));
	return NULL;
}
