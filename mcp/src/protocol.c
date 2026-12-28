#include "server.h"
#define REV "2026-07-28"
#define NS "io.modelcontextprotocol/"
static const unsigned char schema[] = {
#include "schema.inc"
};
static json_t *definitions;

bool load_schema(void)
{
	server.schema = json_loadb((const char *)schema, sizeof schema, JSON_REJECT_DUPLICATES, NULL);
	definitions = server.schema;
	// A reordered descriptor must never silently select a different action.
	static const char *names[TOOL_COUNT] = {[STATUS] = "psp_status",
											[INFO] = "psp_info",
											[MEMORY] = "psp_memory_info",
											[MODULES] = "psp_list_modules",
											[THREADS] = "psp_list_threads",
											[EXCEPTIONS] = "psp_get_exceptions",
											[SCREEN] = "psp_screenshot",
											[PRESS] = "psp_press",
											[ANALOG] = "psp_analog",
											[RELEASE] = "psp_release",
											[SEQUENCE] = "psp_sequence",
											[LAUNCH] = "psp_launch",
											[RESET] = "psp_reset",
											[LOGS] = "psp_get_logs",
											[WAIT_OUTPUT] = "psp_wait_for_output",
											[MODULE_INFO] = "psp_module_info",
											[THREAD_INFO] = "psp_thread_info",
											[EXCEPTION_INFO] = "psp_exception_info",
											[STOP_MODULE] = "psp_stop_module",
											[UNLOAD_MODULE] = "psp_unload_module",
											[DEVICE_INFO] = "psp_device_info",
											[MONITOR] = "psp_monitor_memory",
											[LIST_FILES] = "psp_list_files",
											[READ_FILE] = "psp_read_file",
											[WRITE_FILE] = "psp_write_file",
											[MKDIR] = "psp_make_directory",
											[REMOVE_FILE] = "psp_remove_file",
											[RMDIR] = "psp_remove_directory",
											[VIDEO] = "psp_capture_video",
											[LIST_BP] = "psp_list_breakpoints",
											[SET_BP] = "psp_set_breakpoint",
											[CLEAR_BP] = "psp_clear_breakpoint",
											[RESUME] = "psp_resume",
											[STEP] = "psp_step"};
	if (json_array_size(definitions) != TOOL_COUNT)
		return false;
	for (size_t i = 0; i < TOOL_COUNT; i++)
		if (!names[i] ||
			!string_is(json_object_get(json_array_get(definitions, i), "name"), names[i]))
			return false;
	return true;
}

// Device names and logs can contain non-UTF-8 bytes or end mid-character.
// Keep valid UTF-8 intact and replace malformed bytes in the JSON view only.
json_t *device_string(const char *text)
{
	json_t *value = json_string(text);
	if (value)
		return value;
	size_t length = strlen(text);
	char *copy = malloc(length + 1);
	if (!copy)
		return NULL;
	for (size_t i = 0; i < length;)
	{
		unsigned char byte = text[i];
		if (byte < 128)
		{
			copy[i] = text[i];
			i++;
			continue;
		}
		size_t width = byte < 0xe0 ? 2 : byte < 0xf0 ? 3 : 4;
		json_t *unit = width <= length - i ? json_stringn(text + i, width) : NULL;
		if (!unit)
		{
			copy[i++] = '?';
			continue;
		}
		json_decref(unit);
		memcpy(copy + i, text + i, width);
		i += width;
	}
	copy[length] = 0;
	value = json_string(copy);
	free(copy);
	return value;
}

// Jansson rejects duplicates during parsing. Bound the structure before dispatch.
static bool check(json_t *v, int *budget, int depth)
{
	if (--*budget < 0 || depth > 32)
		return false;
	size_t i;
	json_t *item;
	if (json_is_string(v))
		return strlen(json_string_value(v)) == json_string_length(v);
	if (json_is_array(v))
	{
		json_array_foreach (v, i, item)
			if (!check(item, budget, depth + 1))
				return false;
	}
	if (json_is_object(v))
	{
		if (json_object_size(v) > 128)
			return false;
		const char *key;
		json_object_foreach (v, key, item)
		{
			if (!check(item, budget, depth + 1))
				return false;
		}
	}
	return true;
}

bool valid_json(json_t *v)
{
	int budget = 4096;
	return v && check(v, &budget, 0);
}

static bool enabled(int t)
{
	switch (t)
	{
	case STOP_MODULE:
	case UNLOAD_MODULE:
		return server.lifecycle;
	case LIST_BP:
	case SET_BP:
	case CLEAR_BP:
	case RESUME:
	case STEP:
		return server.debug;
	case VIDEO:
		return server.video_dir != NULL;
	case LIST_FILES:
	case READ_FILE:
		return server.ms_root != NULL;
	case WRITE_FILE:
	case MKDIR:
	case REMOVE_FILE:
	case RMDIR:
		return server.ms_write;
	case SCREEN:
		return server.root != NULL;
	case LAUNCH:
		return server.manifest != NULL;
	case RESET:
		return server.reset;
	case LOGS:
	case WAIT_OUTPUT:
		return server.logs;
	case PRESS:
	case ANALOG:
	case RELEASE:
	case SEQUENCE:
		return server.input;
	default:
		return true;
	}
}

// Only the subset of JSON Schema used by tools.json is supported.
static bool matches(json_t *s, json_t *v)
{
	size_t i;
	json_t *k, *a, *type = json_object_get(s, "type"), *options = json_object_get(s, "oneOf");
	if (options)
	{
		int hits = 0;
		json_array_foreach (options, i, a)
			hits += matches(a, v);
		return hits == 1;
	}
	if (string_is(type, "object"))
	{
		if (v && !json_is_object(v))
			return false;
		json_array_foreach (json_object_get(s, "required"), i, k)
			if (!json_object_get(v, json_string_value(k)))
				return false;
		if (!v)
			return true;
		const char *key;
		json_object_foreach (v, key, a)
			if (!matches(json_object_get(json_object_get(s, "properties"), key), a))
				return false;
		return true;
	}
	if (string_is(type, "integer"))
		return json_is_integer(v) &&
			   json_integer_value(v) >= json_integer_value(json_object_get(s, "minimum")) &&
			   json_integer_value(v) <= json_integer_value(json_object_get(s, "maximum"));
	if (string_is(type, "string"))
	{
		if (!json_string_value(v))
			return false;
		options = json_object_get(s, "enum");
		if (options)
		{
			if (!json_array_size(options))
				return true; // dynamic build IDs checked against manifest
			json_array_foreach (options, i, a)
				if (string_is(v, json_string_value(a)))
					return true;
			return false;
		}
		return json_string_length(v) >=
				   (size_t)json_integer_value(json_object_get(s, "minLength")) &&
			   json_string_length(v) <= (size_t)json_integer_value(json_object_get(s, "maxLength"));
	}
	if (string_is(type, "array"))
	{
		size_t len = json_array_size(v);
		if (len < (size_t)json_integer_value(json_object_get(s, "minItems")) ||
			len > (size_t)json_integer_value(json_object_get(s, "maxItems")))
			return false;
		json_array_foreach (v, i, a)
		{
			if (!matches(json_object_get(s, "items"), a))
				return false;
			if (json_object_get(s, "uniqueItems"))
				for (size_t j = 0; j < i; j++)
					if (json_equal(a, json_array_get(v, j)))
						return false;
		}
		return true;
	}
	return false;
}

static json_t *identity(void)
{
	json_t *o = json_object();
	json_object_set_new(o, "name", json_string("psplink-mcp"));
	json_object_set_new(o, "version", json_string(PSPLINK_VERSION_NUMBER));
	return o;
}

static void capabilities(json_t *result)
{
	json_t *cap = json_object();
	json_object_set_new(cap, "tools", json_object());
	json_object_set_new(result, "capabilities", cap);
}

static void list_tools(json_t *result)
{
	json_t *tools = json_array();
	json_object_set_new(result, "tools", tools);
	for (int i = 0; i < TOOL_COUNT; i++)
		if (enabled(i))
		{
			json_t *tool = json_deep_copy(json_array_get(definitions, i));
			if (i == LAUNCH)
			{
				json_t *ids = tool;
				const char *path[] = {"inputSchema", "properties", "id", "enum"};
				for (size_t j = 0; j < countof(path); j++)
					ids = json_object_get(ids, path[j]);
				json_t *build;
				size_t j;
				json_array_foreach (json_object_get(server.manifest, "builds"), j, build)
					json_array_append(ids, json_object_get(build, "id"));
			}
			json_array_append_new(tools, tool);
		}
}

static Error execute(Call *c, json_t *schema_def)
{
	if (!matches(schema_def, c->args))
		return "INVALID_ARGUMENT";
	if (active)
		return "DEVICE_BUSY";
	active = c;
	c->deadline =
		now_ms() + ((c->tool == SCREEN || c->tool == LAUNCH) ? server.capture : server.timeout);
	Error e = NULL;
	switch (c->tool)
	{
	case LIST_FILES:
	case READ_FILE:
	case WRITE_FILE:
	case MKDIR:
	case REMOVE_FILE:
	case RMDIR:
		e = files(c);
		break;
	case VIDEO:
		e = input(c);
		break;
	case DEVICE_INFO:
	case MONITOR:
	case LIST_BP:
	case SET_BP:
	case CLEAR_BP:
	case RESUME:
	case STEP:
	case MODULE_INFO:
	case THREAD_INFO:
	case EXCEPTION_INFO:
	case STOP_MODULE:
	case UNLOAD_MODULE:
		e = inspect(c);
		break;
	case PRESS:
	case ANALOG:
	case RELEASE:
	case SEQUENCE:
		e = input(c);
		break;
	case SCREEN:
	case LAUNCH:
		e = hostfs(c);
		break;
	case LOGS:
	case WAIT_OUTPUT:
		e = logs(c);
		break;
	case RESET:
	{
		if (server.joy >= 0)
		{
			c->tool = RELEASE;
			e = input(c);
			c->tool = RESET;
		}
		if (!e)
			e = sync_shell(c);
		if (!e)
		{
			char *text = NULL;
			uint32_t ret;
			e = shell(c, "reset", NULL, &text, &ret);
			free(text);
			close_device();
			if (!e)
				json_object_set_new(c->data, "state", json_string("submitted"));
		}
		break;
	}
	default:
		e = diagnostic(c, c->tool, c->data, NULL);
	}
	active = NULL;
	return e;
}

static const char *explain(Error e)
{
	static const struct
	{
		Error code;
		const char *message;
	} errors[] = {
		{"INVALID_ARGUMENT", "Arguments do not match the enabled tool schema or operation limits."},
		{"DEVICE_BUSY", "Another operation is in progress."},
		{"BRIDGE_UNREACHABLE", "Could not connect to the configured local bridge."},
		{"SHELL_UNRESPONSIVE", "The bridge did not return the expected PSPLink marker."},
		{"SESSION_UNCERTAIN", "Channel state is uncertain. Verify exclusive access and a clean "
							  "device session before restarting the client."},
		{"PROTOCOL_ERROR", "Unexpected or incomplete PSPLink response."},
		{"CONNECTION_LOST", "The bridge closed a channel."},
		{"PSP_ERROR", "PSPLink reported a command failure."},
		{"REPLY_TIMEOUT", "The operation exceeded its deadline."},
		{"HOST_ROOT_MISMATCH", "Could not verify the configured directory through host0."},
		{"REMOTEJOY_MISSING", "RemoteJoy was not found. Load the PRX before connecting."},
		{"RELEASE_UNCERTAIN",
		 "Input may remain active. Close the client and use pspsh joy release."},
		{"BUILD_UNAVAILABLE", "The configured build is no longer available or allowed."},
		{"VIDEO_IO", "Could not record RemoteJoy frames in the configured host directory."},
		{"LAUNCH_PENDING", "The PSP may still start this module."},
		{"STALE_CURSOR", "This cursor does not belong to the current stream."},
		{"CAPTURE_IO", "Could not access the private HostFS capture directory or file."},
		{"INVALID_BITMAP", "Expected a complete 480 by 272 PSPLink BMP."},
		{"PNG_ERROR", "Failed to encode the screenshot."},
		{"OUTPUT_LIMIT", "The result exceeded the resource limit."}};

	for (size_t i = 0; i < countof(errors); i++)
		if (!strcmp(e, errors[i].code))
			return errors[i].message;
	return e;
}

static void tool_result(Call *c, json_t *result, Error e)
{
	if (e)
	{
		json_decref(c->data);
		c->data = json_object();
		json_t *error = json_object();
		json_object_set_new(c->data, "error", error);
		json_object_set_new(error, "code", json_string(e));
		json_object_set_new(error, "phase", json_string(c->phase));
		json_object_set_new(error, "outcome", json_string(c->unknown ? "unknown" : "failed"));
		json_object_set_new(
			error, "retrySafe",
			json_boolean(!c->unknown && (c->tool <= EXCEPTIONS ||
										 (c->tool >= MODULE_INFO && c->tool <= EXCEPTION_INFO))));
		json_object_set_new(error, "message", json_string(explain(e)));
		json_object_set_new(
			error, "recovery",
			json_string(
				c->unknown
					? "Check PSP state before issuing further commands. Do not retry automatically."
					: "Check tool arguments, configuration and exclusive bridge access."));
		if (c->activated)
		{
			json_object_set_new(error, "releaseAttempted", json_boolean(true));
			json_object_set_new(error, "releaseSent", json_boolean(c->released));
		}
		if (c->tool == SEQUENCE)
		{
			json_object_set_new(error, "completed", json_integer(c->completed));
			json_object_set_new(error, "failedIndex", json_integer(c->completed));
		}
	}
	json_object_set_new(c->data, "ok", json_boolean(!e));
	json_object_set_new(result, "isError", json_boolean(e != NULL));
	json_object_set_new(result, "structuredContent", c->data);
	json_t *content = json_array();
	json_object_set_new(result, "content", content);
	json_t *text = json_object();
	json_array_append_new(content, text);
	json_object_set_new(text, "type", json_string("text"));
	char *json = json_dumps(c->data, JSON_COMPACT);
	if (json)
		json_object_set_new(text, "text", json_string(json));
	free(json);
	if (c->image && !e)
	{
		json_t *image = json_object();
		json_array_append_new(content, image);
		json_object_set_new(image, "type", json_string("image"));
		json_object_set_new(image, "mimeType", json_string("image/png"));
		json_object_set_new(image, "data", json_string(c->image));
	}
}

static int method(json_t *result, json_t *m, json_t *p, json_t *id, bool *silent)
{
	json_t *meta = json_object_get(p, "_meta"), *rev = json_object_get(meta, NS "protocolVersion");
	bool modern = rev != NULL;
	if (p && !json_is_object(p))
		return -32602;
	if (string_is(m, "initialize"))
	{
		if (server.legacy || modern || !json_string_value(json_object_get(p, "protocolVersion")) ||
			!json_is_object(json_object_get(p, "capabilities")) ||
			!json_string_value(json_object_get(json_object_get(p, "clientInfo"), "name")) ||
			!json_string_value(json_object_get(json_object_get(p, "clientInfo"), "version")))
			return -32602;
		server.legacy = 1;
		capabilities(result);
		json_object_set_new(result, "serverInfo", identity());
		json_object_set_new(result, "protocolVersion", json_string("2025-11-25"));
		return 0;
	}
	if (modern)
	{
		if (!json_string_value(rev))
			return -32602;
		if (!string_is(rev, REV))
			return -32022;
		if (!json_is_object(json_object_get(meta, NS "clientCapabilities")))
			return -32602;
		json_t *info = json_object();
		json_object_set_new(info, NS "serverInfo", identity());
		json_object_set_new(result, "_meta", info);
		json_object_set_new(result, "resultType", json_string("complete"));
		if (string_is(m, "server/discover") || string_is(m, "tools/list"))
		{
			json_object_set_new(result, "ttlMs", json_integer(0));
			json_object_set_new(result, "cacheScope", json_string("private"));
		}
		if (string_is(m, "server/discover"))
		{
			json_t *versions = json_array();
			json_array_append_new(versions, json_string(REV));
			json_array_append_new(versions, json_string("2025-11-25"));
			json_object_set_new(result, "supportedVersions", versions);
			capabilities(result);
			return 0;
		}
	}
	else
	{
		if (string_is(m, "ping") && server.legacy)
			return 0;
		if (server.legacy != 2)
			return -32602;
	}
	if (string_is(m, "tools/list"))
	{
		if (json_object_get(p, "cursor"))
			return -32602;
		list_tools(result);
		return 0;
	}
	if (!string_is(m, "tools/call"))
		return -32601;
	json_t *name = json_object_get(p, "name");
	for (int i = 0; i < TOOL_COUNT; i++)
	{
		json_t *def = json_array_get(definitions, i);
		if (!enabled(i) || !string_is(name, json_string_value(json_object_get(def, "name"))))
			continue;
		Call c = {.data = json_object(),
				  .args = json_object_get(p, "arguments"),
				  .id = id,
				  .tool = i,
				  .phase = "validate"};
		Error e = execute(&c, json_object_get(def, "inputSchema"));
		*silent = c.cancelled;
		if (!*silent)
			tool_result(&c, result, e);
		else
			json_decref(c.data);
		free(c.image);
		return 0;
	}
	return -32602;
}

void dispatch(const char *line, size_t length)
{
	json_error_t parse_error = {0};
	json_t *request =
		json_loadb(line, length, JSON_REJECT_DUPLICATES | JSON_DECODE_ANY, &parse_error);
	json_t *r = request, *m = json_object_get(r, "method"), *p = json_object_get(r, "params"),
		   *id = json_object_get(r, "id");
	bool valid_id = json_string_value(id) || json_is_integer(id);
	int code = 0;
	bool silent = false;

	json_t *reply = json_object(), *result = json_object();
	if (!request)
		code = json_error_code(&parse_error) == json_error_duplicate_key ? -32600 : -32700;
	else if (!valid_json(r) || !string_is(json_object_get(r, "jsonrpc"), "2.0") ||
			 !json_string_value(m) || (id && !valid_id))
	{
		if (!m && (json_object_get(r, "result") || json_object_get(r, "error")))
			goto done;
		code = -32600;
	}
	else if (!id)
	{
		if (string_is(m, "notifications/initialized") && server.legacy == 1 &&
			(!p || json_is_object(p)))
			server.legacy = 2;
		if (string_is(m, "notifications/cancelled") && active &&
			json_equal(json_object_get(p, "requestId"), active->id))
			active->cancelled = true;
		goto done;
	}
	else if (active && json_equal(id, active->id))
		goto done;
	else
		code = method(result, m, p, id, &silent);
	if (silent)
		goto done;
	json_object_set_new(reply, "jsonrpc", json_string("2.0"));
	json_object_set(reply, "id", valid_id ? id : json_null());
	if (code)
	{
		json_t *err = json_object();
		json_object_set_new(reply, "error", err);
		json_object_set_new(err, "code", json_integer(code));
		json_object_set_new(err, "message",
							json_string(code == -32700	 ? "Parse error"
										: code == -32600 ? "Invalid request"
										: code == -32601 ? "Method not found"
										: code == -32022
											? "Unsupported protocol version"
											: "Invalid parameters or unavailable tool"));
		if (code == -32022)
		{
			json_t *data = json_object(), *versions = json_array();
			json_object_set_new(err, "data", data);
			json_object_set(data, "requested",
							json_object_get(json_object_get(p, "_meta"), NS "protocolVersion"));
			json_array_append_new(versions, json_string(REV));
			json_object_set_new(data, "supported", versions);
		}
	}
	else
		json_object_set(reply, "result", result);
	char *out = json_dumps(reply, JSON_COMPACT);
	queue_line(out, out ? strlen(out) : 0);
	free(out);
done:
	json_decref(result);
	json_decref(reply);
	json_decref(request);
}
