#include "server.h"
#define REV "2026-07-28"
#define NS "io.modelcontextprotocol/"
static const unsigned char schema[] = {
#include "schema.inc"
};
static Val *definitions;

bool load_schema(void)
{
	server.schema = yyjson_read((const char *)schema, sizeof schema, 0);
	definitions = yyjson_doc_get_root(server.schema);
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
											[WAIT_OUTPUT] = "psp_wait_for_output"};
	if (yyjson_arr_size(definitions) != TOOL_COUNT)
		return false;
	for (size_t i = 0; i < TOOL_COUNT; i++)
		if (!names[i] ||
			!yyjson_equals_str(yyjson_obj_get(yyjson_arr_get(definitions, i), "name"), names[i]))
			return false;
	return true;
}

// Enforce duplicate-key and length rules before any method lookup.
static bool check(Val *v, int *budget, int depth)
{
	if (--*budget < 0 || depth > 32)
		return false;
	size_t i, n;
	Val *k, *item;
	if (yyjson_is_str(v))
		return strlen(yyjson_get_str(v)) == yyjson_get_len(v);
	if (yyjson_is_arr(v))
	{
		yyjson_arr_foreach (v, i, n, item)
			if (!check(item, budget, depth + 1))
				return false;
	}
	if (yyjson_is_obj(v))
	{
		if (yyjson_obj_size(v) > 128)
			return false;
		yyjson_obj_foreach (v, i, n, k, item)
		{
			if (strlen(yyjson_get_str(k)) != yyjson_get_len(k) ||
				yyjson_obj_get(v, yyjson_get_str(k)) != item || !check(item, budget, depth + 1))
				return false;
		}
	}
	return true;
}

bool valid_json(Val *v)
{
	int budget = 4096;
	return v && check(v, &budget, 0);
}

static bool enabled(int t)
{
	switch (t)
	{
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
static bool matches(Val *s, Val *v)
{
	size_t i, n;
	Val *k, *a, *type = yyjson_obj_get(s, "type"), *options = yyjson_obj_get(s, "oneOf");
	if (options)
	{
		int hits = 0;
		yyjson_arr_foreach (options, i, n, a)
			hits += matches(a, v);
		return hits == 1;
	}
	if (yyjson_equals_str(type, "object"))
	{
		if (v && !yyjson_is_obj(v))
			return false;
		yyjson_arr_foreach (yyjson_obj_get(s, "required"), i, n, k)
			if (!yyjson_obj_get(v, yyjson_get_str(k)))
				return false;
		if (!v)
			return true;
		yyjson_obj_foreach (v, i, n, k, a)
			if (!matches(yyjson_obj_get(yyjson_obj_get(s, "properties"), yyjson_get_str(k)), a))
				return false;
		return true;
	}
	if (yyjson_equals_str(type, "integer"))
		return yyjson_is_uint(v) &&
			   yyjson_get_uint(v) >= (uint64_t)yyjson_get_int(yyjson_obj_get(s, "minimum")) &&
			   yyjson_get_uint(v) <= (uint64_t)yyjson_get_int(yyjson_obj_get(s, "maximum"));
	if (yyjson_equals_str(type, "string"))
	{
		if (!yyjson_get_str(v))
			return false;
		options = yyjson_obj_get(s, "enum");
		if (options)
		{
			if (!yyjson_arr_size(options))
				return true; // dynamic build IDs checked against manifest
			yyjson_arr_foreach (options, i, n, a)
				if (yyjson_equals_str(v, yyjson_get_str(a)))
					return true;
			return false;
		}
		return yyjson_get_len(v) >= (size_t)yyjson_get_int(yyjson_obj_get(s, "minLength")) &&
			   yyjson_get_len(v) <= (size_t)yyjson_get_int(yyjson_obj_get(s, "maxLength"));
	}
	if (yyjson_equals_str(type, "array"))
	{
		size_t len = yyjson_arr_size(v);
		if (len < (size_t)yyjson_get_int(yyjson_obj_get(s, "minItems")) ||
			len > (size_t)yyjson_get_int(yyjson_obj_get(s, "maxItems")))
			return false;
		yyjson_arr_foreach (v, i, n, a)
		{
			if (!matches(yyjson_obj_get(s, "items"), a))
				return false;
			if (yyjson_obj_get(s, "uniqueItems"))
				for (size_t j = 0; j < i; j++)
					if (yyjson_equals(a, yyjson_arr_get(v, j)))
						return false;
		}
		return true;
	}
	return false;
}

static Obj *identity(Doc *d)
{
	Obj *o = yyjson_mut_obj(d);
	yyjson_mut_obj_add_strcpy(d, o, "name", "psplink-mcp");
	yyjson_mut_obj_add_strcpy(d, o, "version", "0.1.0");
	return o;
}

static void capabilities(Doc *d, Obj *result)
{
	Obj *cap = yyjson_mut_obj(d);
	yyjson_mut_obj_add_val(d, cap, "tools", yyjson_mut_obj(d));
	yyjson_mut_obj_add_val(d, result, "capabilities", cap);
}

static void list_tools(Doc *d, Obj *result)
{
	Obj *tools = yyjson_mut_arr(d);
	yyjson_mut_obj_add_val(d, result, "tools", tools);
	for (int i = 0; i < TOOL_COUNT; i++)
		if (enabled(i))
		{
			Obj *tool = yyjson_val_mut_copy(d, yyjson_arr_get(definitions, i));
			if (i == LAUNCH)
			{
				Obj *ids = tool;
				const char *path[] = {"inputSchema", "properties", "id", "enum"};
				for (size_t j = 0; j < countof(path); j++)
					ids = yyjson_mut_obj_get(ids, path[j]);
				Val *build;
				size_t j, n;
				yyjson_arr_foreach (yyjson_obj_get(yyjson_doc_get_root(server.manifest), "builds"),
									j, n, build)
					yyjson_mut_arr_append(ids, yyjson_val_mut_copy(d, yyjson_obj_get(build, "id")));
			}
			yyjson_mut_arr_append(tools, tool);
		}
}

static Error execute(Call *c, Val *schema_def)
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
				yyjson_mut_obj_add_strcpy(c->doc, c->data, "state", "submitted");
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

static void tool_result(Call *c, Obj *result, Error e)
{
	Doc *d = c->doc;
	if (e)
	{
		c->data = yyjson_mut_obj(d);
		Obj *error = yyjson_mut_obj(d);
		yyjson_mut_obj_add_val(d, c->data, "error", error);
		yyjson_mut_obj_add_strcpy(d, error, "code", e);
		yyjson_mut_obj_add_strcpy(d, error, "phase", c->phase);
		yyjson_mut_obj_add_strcpy(d, error, "outcome", c->unknown ? "unknown" : "failed");
		yyjson_mut_obj_add_bool(d, error, "retrySafe", !c->unknown && c->tool <= EXCEPTIONS);
		yyjson_mut_obj_add_strcpy(d, error, "message", explain(e));
		yyjson_mut_obj_add_strcpy(
			d, error, "recovery",
			c->unknown
				? "Check PSP state before issuing further commands. Do not retry automatically."
				: "Check tool arguments, configuration and exclusive bridge access.");
		if (c->activated)
		{
			yyjson_mut_obj_add_bool(d, error, "releaseAttempted", true);
			yyjson_mut_obj_add_bool(d, error, "releaseSent", c->released);
		}
		if (c->tool == SEQUENCE)
		{
			yyjson_mut_obj_add_int(d, error, "completed", c->completed);
			yyjson_mut_obj_add_int(d, error, "failedIndex", c->completed);
		}
	}
	yyjson_mut_obj_add_bool(d, c->data, "ok", !e);
	yyjson_mut_obj_add_bool(d, result, "isError", e != NULL);
	yyjson_mut_obj_add_val(d, result, "structuredContent", c->data);
	Obj *content = yyjson_mut_arr(d);
	yyjson_mut_obj_add_val(d, result, "content", content);
	Obj *text = yyjson_mut_obj(d);
	yyjson_mut_arr_append(content, text);
	yyjson_mut_obj_add_strcpy(d, text, "type", "text");
	char *json = yyjson_mut_val_write(
		c->data, YYJSON_WRITE_ALLOW_INVALID_UNICODE | YYJSON_WRITE_ESCAPE_UNICODE, NULL);
	if (json)
		yyjson_mut_obj_add_strcpy(d, text, "text", json);
	free(json);
	if (c->image && !e)
	{
		Obj *image = yyjson_mut_obj(d);
		yyjson_mut_arr_append(content, image);
		yyjson_mut_obj_add_strcpy(d, image, "type", "image");
		yyjson_mut_obj_add_strcpy(d, image, "mimeType", "image/png");
		yyjson_mut_obj_add_strcpy(d, image, "data", c->image);
	}
}

static int method(Doc *d, Obj *result, Val *m, Val *p, Val *id, bool *silent)
{
	Val *meta = yyjson_obj_get(p, "_meta"), *rev = yyjson_obj_get(meta, NS "protocolVersion");
	bool modern = rev != NULL;
	if (p && !yyjson_is_obj(p))
		return -32602;
	if (yyjson_equals_str(m, "initialize"))
	{
		if (server.legacy || modern || !yyjson_get_str(yyjson_obj_get(p, "protocolVersion")) ||
			!yyjson_is_obj(yyjson_obj_get(p, "capabilities")) ||
			!yyjson_get_str(yyjson_obj_get(yyjson_obj_get(p, "clientInfo"), "name")) ||
			!yyjson_get_str(yyjson_obj_get(yyjson_obj_get(p, "clientInfo"), "version")))
			return -32602;
		server.legacy = 1;
		capabilities(d, result);
		yyjson_mut_obj_add_val(d, result, "serverInfo", identity(d));
		yyjson_mut_obj_add_strcpy(d, result, "protocolVersion", "2025-11-25");
		return 0;
	}
	if (modern)
	{
		if (!yyjson_get_str(rev))
			return -32602;
		if (!yyjson_equals_str(rev, REV))
			return -32022;
		if (!yyjson_is_obj(yyjson_obj_get(meta, NS "clientCapabilities")))
			return -32602;
		Obj *info = yyjson_mut_obj(d);
		yyjson_mut_obj_add_val(d, info, NS "serverInfo", identity(d));
		yyjson_mut_obj_add_val(d, result, "_meta", info);
		yyjson_mut_obj_add_strcpy(d, result, "resultType", "complete");
		if (yyjson_equals_str(m, "server/discover") || yyjson_equals_str(m, "tools/list"))
		{
			yyjson_mut_obj_add_int(d, result, "ttlMs", 0);
			yyjson_mut_obj_add_strcpy(d, result, "cacheScope", "private");
		}
		if (yyjson_equals_str(m, "server/discover"))
		{
			Obj *versions = yyjson_mut_arr(d);
			yyjson_mut_arr_append(versions, yyjson_mut_str(d, REV));
			yyjson_mut_arr_append(versions, yyjson_mut_str(d, "2025-11-25"));
			yyjson_mut_obj_add_val(d, result, "supportedVersions", versions);
			capabilities(d, result);
			return 0;
		}
	}
	else
	{
		if (yyjson_equals_str(m, "ping") && server.legacy)
			return 0;
		if (server.legacy != 2)
			return -32602;
	}
	if (yyjson_equals_str(m, "tools/list"))
	{
		if (yyjson_obj_get(p, "cursor"))
			return -32602;
		list_tools(d, result);
		return 0;
	}
	if (!yyjson_equals_str(m, "tools/call"))
		return -32601;
	Val *name = yyjson_obj_get(p, "name");
	for (int i = 0; i < TOOL_COUNT; i++)
	{
		Val *def = yyjson_arr_get(definitions, i);
		if (!enabled(i) || !yyjson_equals_str(name, yyjson_get_str(yyjson_obj_get(def, "name"))))
			continue;
		Call c = {.doc = d,
				  .data = yyjson_mut_obj(d),
				  .args = yyjson_obj_get(p, "arguments"),
				  .id = id,
				  .tool = i,
				  .phase = "validate"};
		Error e = execute(&c, yyjson_obj_get(def, "inputSchema"));
		*silent = c.cancelled;
		if (!*silent)
			tool_result(&c, result, e);
		free(c.image);
		return 0;
	}
	return -32602;
}

void dispatch(const char *line, size_t length)
{
	yyjson_doc *request = yyjson_read(line, length, 0);
	Val *r = yyjson_doc_get_root(request), *m = yyjson_obj_get(r, "method"),
		*p = yyjson_obj_get(r, "params"), *id = yyjson_obj_get(r, "id");
	bool valid_id = yyjson_get_str(id) || yyjson_is_int(id);
	int code = 0;
	bool silent = false;
	Doc *d = yyjson_mut_doc_new(NULL);
	Obj *reply = yyjson_mut_obj(d), *result = yyjson_mut_obj(d);
	if (!request)
		code = -32700;
	else if (!valid_json(r) || !yyjson_equals_str(yyjson_obj_get(r, "jsonrpc"), "2.0") ||
			 !yyjson_get_str(m) || (id && !valid_id))
	{
		if (!m && (yyjson_obj_get(r, "result") || yyjson_obj_get(r, "error")))
			goto done;
		code = -32600;
	}
	else if (!id)
	{
		if (yyjson_equals_str(m, "notifications/initialized") && server.legacy == 1 &&
			(!p || yyjson_is_obj(p)))
			server.legacy = 2;
		if (yyjson_equals_str(m, "notifications/cancelled") && active &&
			yyjson_equals(yyjson_obj_get(p, "requestId"), active->id))
			active->cancelled = true;
		goto done;
	}
	else if (active && yyjson_equals(id, active->id))
		goto done;
	else
		code = method(d, result, m, p, id, &silent);
	if (silent)
		goto done;
	yyjson_mut_obj_add_strcpy(d, reply, "jsonrpc", "2.0");
	yyjson_mut_obj_add_val(d, reply, "id",
						   valid_id ? yyjson_val_mut_copy(d, id) : yyjson_mut_null(d));
	if (code)
	{
		Obj *err = yyjson_mut_obj(d);
		yyjson_mut_obj_add_val(d, reply, "error", err);
		yyjson_mut_obj_add_int(d, err, "code", code);
		yyjson_mut_obj_add_strcpy(d, err, "message",
								  code == -32700   ? "Parse error"
								  : code == -32600 ? "Invalid request"
								  : code == -32601 ? "Method not found"
								  : code == -32022 ? "Unsupported protocol version"
												   : "Invalid parameters or unavailable tool");
		if (code == -32022)
		{
			Obj *data = yyjson_mut_obj(d), *versions = yyjson_mut_arr(d);
			yyjson_mut_obj_add_val(d, err, "data", data);
			yyjson_mut_obj_add_val(d, data, "requested",
								   yyjson_val_mut_copy(d, yyjson_obj_get(yyjson_obj_get(p, "_meta"),
																		 NS "protocolVersion")));
			yyjson_mut_arr_append(versions, yyjson_mut_str(d, REV));
			yyjson_mut_obj_add_val(d, data, "supported", versions);
		}
	}
	else
		yyjson_mut_obj_add_val(d, reply, "result", result);
	size_t n = 0;
	char *out = yyjson_mut_val_write(
		reply, YYJSON_WRITE_ALLOW_INVALID_UNICODE | YYJSON_WRITE_ESCAPE_UNICODE, &n);
	queue_line(out, n);
	free(out);
done:
	yyjson_mut_doc_free(d);
	yyjson_doc_free(request);
}
