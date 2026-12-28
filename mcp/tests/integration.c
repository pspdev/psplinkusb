// Real stdio child and loopback sockets. No running USB bridge required.
#include "server.h"
#include <png.h>
#include <assert.h>
#include <arpa/inet.h>
#include <dirent.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
static int listeners[5], sh = -1, port;
static char tmp[] = "/tmp/psplink-mcp-test-XXXXXX", root[128], manifest[128], symbols[128],
			prx[128];
static FILE *to, *from;
static pid_t child;
static json_t *doc;
static int counter;

static void setup(void)
{
	assert(mkdtemp(tmp));
	snprintf(root, sizeof root, "%s/root", tmp);
	snprintf(manifest, sizeof manifest, "%s/builds.json", tmp);
	snprintf(prx, sizeof prx, "%s/root/counter.prx", tmp);
	assert(mkdir(root, 0700) == 0);
	FILE *f = fopen(prx, "w");
	assert(f);
	fputs("test", f);
	fclose(f);
	snprintf(symbols, sizeof symbols, "%s/counter.nm", tmp);
	f = fopen(symbols, "w");
	assert(f);
	fputs("00000040 00000010 T paint\n", f);
	fclose(f);
	assert(!chmod(symbols, 0600));
	f = fopen(manifest, "w");
	assert(f);
	fprintf(f, "{\"builds\":[{\"id\":\"counter\",\"path\":\"counter.prx\",\"symbols\":\"%s\"}]}",
			symbols);
	fclose(f);
	assert(!chmod(manifest, 0600));
	for (int attempt = 0; attempt < 100; attempt++)
	{
		int i;
		for (i = 0; i < 5; i++)
		{
			listeners[i] = socket(AF_INET, SOCK_STREAM, 0);
			assert(listeners[i] >= 0);
			struct sockaddr_in a = {.sin_family = AF_INET,
									.sin_port = htons(i ? port + i : 0),
									.sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
			if (bind(listeners[i], (struct sockaddr *)&a, sizeof a))
				break;
			socklen_t len = sizeof a;
			assert(!getsockname(listeners[i], (struct sockaddr *)&a, &len));
			if (!i)
			{
				port = ntohs(a.sin_port);
				if (port < 20000 || port > 65528)
					break;
			}
			assert(!listen(listeners[i], 2));
		}
		if (i == 5)
			return;
		while (i >= 0)
			close(listeners[i--]);
	}
	abort();
}

static void start(bool full)
{
	int a[2], b[2];
	assert(!pipe(a) && !pipe(b));
	child = fork();
	assert(child >= 0);
	if (!child)
	{
		dup2(a[0], 0);
		dup2(b[1], 1);
		close(a[0]);
		close(a[1]);
		close(b[0]);
		close(b[1]);
		for (int i = 0; i < 5; i++)
			close(listeners[i]);
		char p[16];
		snprintf(p, sizeof p, "%d", port);
		if (!full)
			execl("./psplink-mcp", "psplink-mcp", "--base-port", p, (char *)NULL);
		execl("./psplink-mcp", "psplink-mcp", "--base-port", p, "--host-root", root, "--timeout-ms",
			  "1500", "--allow-reset", "--enable-logs", "--launch-manifest", manifest,
			  "--allow-module-control", "--allow-debug", "--ms-root", "ms0:/PSP/TEST",
			  "--allow-ms-write",
#if WITH_JOY
			  "--enable-input", "--video-dir", tmp,
#endif
			  (char *)NULL);
		_exit(127);
	}
	close(a[0]);
	close(b[1]);
	to = fdopen(a[1], "w");
	from = fdopen(b[0], "r");
	assert(to && from);
	setvbuf(to, NULL, _IONBF, 0);
}

static void finish(void)
{
	if (to)
		fclose(to);
	fclose(from);
	int status;
	assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && !WEXITSTATUS(status));
	if (sh >= 0)
		close(sh);
	sh = -1;
}

static json_t *response(void)
{
	char *line = NULL;
	size_t cap = 0;
	ssize_t n = getline(&line, &cap, from);
	assert(n > 0 && line[n - 1] == '\n');
	json_decref(doc);
	doc = json_loadb(line, n, JSON_REJECT_DUPLICATES, NULL);
	free(line);
	assert(doc);
	json_t *r = doc;
	assert(string_is(json_object_get(r, "jsonrpc"), "2.0"));
	return r;
}

static json_t *result(void)
{
	json_t *r = response();
	assert(json_integer_value(json_object_get(r, "id")) == 7 && json_object_get(r, "result"));
	return json_object_get(r, "result");
}

static json_t *success(void)
{
	json_t *r = result(), *data = json_object_get(r, "structuredContent");
	assert(json_is_false(json_object_get(r, "isError")) &&
		   json_is_true(json_object_get(data, "ok")));
	return data;
}

static void failure(const char *code)
{
	json_t *r = result();
	assert(json_is_true(json_object_get(r, "isError")) &&
		   string_is(json_object_get(
						 json_object_get(json_object_get(r, "structuredContent"), "error"), "code"),
					 code));
}

static void call(const char *name, const char *args)
{
	fprintf(to,
			"{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/"
			"call\",\"params\":{\"name\":\"psp_%s\",\"arguments\":%s}}\n",
			name, args);
}

static void handshake(int tools)
{
	fputs(
		"{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"server/"
		"discover\",\"params\":{\"_meta\":{\"io.modelcontextprotocol/"
		"protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientCapabilities\":{}}}}\r\n",
		to);
	assert(string_is(json_object_get(json_object_get(response(), "result"), "resultType"),
					 "complete"));
	fputs("{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"initialize\",\"params\":{\"protocolVersion\":"
		  "\"2025-11-25\",\"capabilities\":{},\"clientInfo\":{\"name\":\"test\",\"version\":\"1\"}}"
		  "}\n",
		  to);
	json_t *init = result();
	assert(string_is(json_object_get(init, "protocolVersion"), "2025-11-25"));
	assert(string_is(json_object_get(json_object_get(init, "serverInfo"), "version"),
					 PSPLINK_VERSION_NUMBER));
	fputs("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/"
		  "initialized\"}\n{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/list\"}\n",
		  to);
	assert(json_array_size(json_object_get(result(), "tools")) == (size_t)tools);
}

static int channel(int i)
{
	int fd = accept(listeners[i], NULL, NULL);
	assert(fd >= 0);
	return fd;
}

static void send_all(int fd, const void *data, size_t len)
{
	const char *p = data;
	while (len)
	{
		ssize_t n = write(fd, p, len);
		assert(n > 0);
		p += n;
		len -= n;
	}
}

static char *command(const char *expected)
{
	static char buf[480];
	size_t i = 0;
	for (;;)
	{
		assert(i < sizeof buf && read(sh, buf + i, 1) == 1);
		if (buf[i] == 1)
			break;
		i++;
	}
	assert(i && buf[i - 1] == 0 && !strcmp(expected, buf));
	buf[i] = 0;
	return buf + strlen(buf) + 1;
}

static void reply(const char *text, unsigned ret)
{
	char wire[2048];
	int n = snprintf(wire, sizeof wire,
					 "\xff%s\xfe\xff\xfd"
					 "0x%08X\xfe",
					 text, ret);
	assert(n > 0 && (size_t)n < sizeof wire);
	send_all(sh, wire, n);
}

static char *sync_command(const char *cmd)
{
	if (sh < 0)
		sh = channel(0);
	char *marker = command("calc");
	assert(strlen(marker) == 10);
	char wire[256];
	int n = snprintf(wire, sizeof wire,
					 "\xff\xfbhost0:/\xfe\xff\xfd"
					 "0x00000000\xfe\xff%s\r\n\xfe\xff\xfd%s\xfe",
					 marker, marker);
	send_all(sh, wire, 8);
	send_all(sh, wire + 8, n - 8);
	return command(cmd);
}

static void mapping(bool match)
{
	char path[512], row[512];
	char *arg = sync_command("ls");
	assert(!strncmp(arg, "host0:/psplink-mcp-", 19) && !strstr(arg, ".."));
	snprintf(path, sizeof path, "%s/%s", root, arg + 7);
	DIR *d = opendir(path);
	assert(d);
	struct dirent *ent;
	row[0] = 0;
	while ((ent = readdir(d)))
		if (!strncmp(ent->d_name, "check-", 6))
			snprintf(row, sizeof row, "-rw-------        0 01-01-2026 00:00 %.32s\r\n",
					 match ? ent->d_name : "check-wrong");
	closedir(d);
	assert(*row);
	reply(row, 0);
}

static void le32(unsigned char *p, unsigned v)
{
	for (int i = 0; i < 4; i++)
		p[i] = v >> (8 * i);
}

// Keep comparisons entirely on the test side. A mask marks dynamic pixels
// (e.g. a timer) and tolerance applies to each RGB component separately.
static unsigned differences(const unsigned char *reference, const unsigned char *actual,
							const unsigned char *mask, int tolerance)
{
	unsigned changed = 0;
	for (unsigned i = 0; i < 480 * 272; i++)
	{
		if (mask && mask[i])
			continue;
		for (unsigned j = i * 3; j < i * 3 + 3; j++)
		{
			if (abs(reference[j] - actual[j]) > tolerance)
			{
				changed++;
				break;
			}
		}
	}
	return changed;
}

static void picture(bool corrupt)
{
	call("screenshot", "{}");
	mapping(true);
	char *arg = command("scrshot");
	assert(!strncmp(arg, "host0:/psplink-mcp-", 19) && !strstr(arg, ".."));
	char path[640];
	snprintf(path, sizeof path, "%s/%s", root, arg + 7);
	FILE *f = fopen(path, "wb");
	assert(f);
	unsigned char bmp[54] = {'B', 'M'};
	le32(bmp + 2, 391734);
	le32(bmp + 10, 54);
	le32(bmp + 14, 40);
	le32(bmp + 18, corrupt ? 512 : 480);
	le32(bmp + 22, 272);
	le32(bmp + 26, 0x180001);
	le32(bmp + 34, 391680);
	fwrite(bmp, 1, sizeof bmp, f);
	for (int y = 271; y >= 0; y--)
		for (int x = 0; x < 480; x++)
		{
			fputc(counter, f);
			fputc(y & 255, f);
			fputc(x & 255, f);
		}
	fclose(f);
	reply("frame_addr 0x04000000\r\n", 0);
	if (corrupt)
	{
		failure("INVALID_BITMAP");
		return;
	}
	json_t *r = result(), *image = json_array_get(json_object_get(r, "content"), 1);
	assert(string_is(json_object_get(image, "mimeType"), "image/png"));
	const char *s = json_string_value(json_object_get(image, "data"));
	assert(s);
	unsigned char *png = malloc(strlen(s)), *rgb = NULL;
	assert(png);
	unsigned acc = 0, bits = 0, w = 0, h = 0;
	size_t n = 0;
	const char *alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	for (; *s && *s != '='; s++)
	{
		const char *p = strchr(alphabet, *s);
		assert(p);
		acc = acc * 64 + (p - alphabet);
		bits += 6;
		if (bits >= 8)
		{
			bits -= 8;
			png[n++] = acc >> bits;
		}
	}
	assert((json_int_t)n == json_integer_value(json_object_get(
								json_object_get(r, "structuredContent"), "byteLength")));
	png_image image_info = {.version = PNG_IMAGE_VERSION};
	assert(png_image_begin_read_from_memory(&image_info, png, n));
	w = image_info.width;
	h = image_info.height;
	assert(w == 480 && h == 272);
	image_info.format = PNG_FORMAT_RGB;
	rgb = malloc(PNG_IMAGE_SIZE(image_info));
	assert(rgb && png_image_finish_read(&image_info, NULL, rgb, 0, NULL));
	png_image_free(&image_info);
	static unsigned char expected[480 * 272 * 3], mask[480 * 272];
	for (unsigned i = 0; i < w * h; i++)
	{
		expected[i * 3] = i % w & 255;
		expected[i * 3 + 1] = i / w & 255;
		expected[i * 3 + 2] = counter;
	}
	assert(differences(expected, rgb, NULL, 0) == 0);
	// A single changed pixel must fail an exact comparison.
	rgb[0]++;
	assert(differences(expected, rgb, NULL, 0) == 1);
	assert(differences(expected, rgb, NULL, 1) == 0);
	mask[0] = 1;
	assert(differences(expected, rgb, mask, 0) == 0);
	free(rgb);
	free(png);
	assert(access(path, F_OK) < 0);
}

static void memory_reply(const char *rows)
{
	call("memory_info", "{}");
	assert(!strcmp(sync_command("meminfo"), "2"));
	char text[1024];
	snprintf(text, sizeof text,
			 "pid: 2\r\nMemory Partitions:\r\n"
			 "N  |    BASE    |   SIZE   | TOTALFREE |  MAXFREE  | ATTR |\r\n"
			 "---|------------|----------|-----------|-----------|------|\r\n%s",
			 rows);
	reply(text, 0);
}

static void memory_tests(void)
{
	memory_reply("2  | 0x08800000 | 57671680 |    786432 |    524288 | 000F |\r\n"
				 "3  | 0x88000000 |  3145728 |    716032 |    699648 | 000C |\r\n");
	json_t *info = success();
	assert(json_integer_value(json_object_get(info, "partitionId")) == 2);
	assert(json_integer_value(json_object_get(info, "sizeBytes")) == 57671680);
	assert(json_integer_value(json_object_get(info, "totalFreeBytes")) == 786432);
	assert(json_integer_value(json_object_get(info, "maxFreeBlockBytes")) == 524288);
	memory_reply("2  | 0x08800000 | 57671680 | 0 | 0 | 000F |\r\n");
	info = success();
	assert(json_is_integer(json_object_get(info, "maxFreeBlockBytes")));
	memory_reply("3  | 0x88000000 | 3145728 | 716032 | 699648 | 000C |\r\n");
	failure("PROTOCOL_ERROR");
	memory_reply("2  | 0x08800000 | 57671680 | 100 | 200 | 000F |\r\n");
	failure("PROTOCOL_ERROR");
	memory_reply("2  | 0x08800000 | 57671680 | -1 | 0 | 000F |\r\n");
	failure("PROTOCOL_ERROR");
	memory_reply("2  | 0x08800000 | 57671680 | 100 | 20 | 000F |\r\n"
				 "2  | 0x08800000 | 57671680 | 100 | 20 | 000F |\r\n");
	failure("PROTOCOL_ERROR");
}

static void modules(void)
{
	sync_command("modlist");
	reply("<Module List (2 modules)>\r\nUID: 0x03808963 Attr: 0000 - Name: PSPLINK\r\nUID: "
		  "0x03001122 Attr: 1000 - Name: RemoteJoy\r\n",
		  0);
}
#if WITH_JOY
static void event(int fd, unsigned type, unsigned value)
{
	unsigned char bytes[12], want[12] = {0xef, 0xcc, 0x9a, 0x90};
	le32(want + 4, type);
	le32(want + 8, value);
	for (size_t i = 0; i < 12; i++)
		assert(read(fd, bytes + i, 1) == 1);
	assert(!memcmp(bytes, want, 12));
}

static void video_tests(void)
{
	call("capture_video", "{\"frames\":3}");
	modules();
	int fd = channel(4);
	event(fd, 5, 0x05000003);
	unsigned char header[16] = {0xef, 0xcc, 0x9a, 0x90};
	static unsigned char frame[240 * 136 * 2];
	le32(header + 8, sizeof frame);
	for (int mode = 0; mode < 3; mode++)
	{
		le32(header + 4, mode);
		send_all(fd, header, 5);
		send_all(fd, header + 5, 11);
		send_all(fd, frame, sizeof frame);
	}
	event(fd, 5, 0);
	close(fd);
	const char *path = json_string_value(json_object_get(success(), "path"));
	FILE *video = fopen(path, "rb");
	char line[128];
	assert(video && fgets(line, sizeof line, video) && strstr(line, "W240 H136 F10:1"));
	for (int i = 0; i < 3; i++)
	{
		assert(fgets(line, sizeof line, video) && !strcmp(line, "FRAME\n"));
		for (int j = 0; j < 240 * 136 * 3; j++)
			assert(fgetc(video) == (j < 240 * 136 ? 16 : 128));
	}
	assert(fgetc(video) == EOF);
	fclose(video);
	assert(!unlink(path));
	call("capture_video", "{\"frames\":1}");
	modules();
	fd = channel(4);
	event(fd, 5, 0x05000003);
	le32(header + 8, UINT32_MAX);
	send_all(fd, header, sizeof header);
	event(fd, 5, 0);
	close(fd);
	failure("PROTOCOL_ERROR");
	call("capture_video", "{\"frames\":1}");
	modules();
	fd = channel(4);
	event(fd, 5, 0x05000003);
	send_all(fd, header, 5);
	fputs("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/"
		  "cancelled\",\"params\":{\"requestId\":7}}\n",
		  to);
	event(fd, 5, 0);
	close(fd);
}

static void interruption(bool terminate)
{
	start(true);
	handshake(34);
	call("press", "{\"buttons\":[\"cross\"],\"duration_ms\":10000}");
	modules();
	int fd = channel(4);
	event(fd, 1, 0x4000);
	if (terminate)
		assert(!kill(child, SIGTERM));
	else
	{
		fclose(to);
		to = NULL;
	}
	event(fd, 2, 0x4000);
	close(fd);
	finish();
}

static void controller(void)
{
	call("press", "{\"buttons\":[\"home\"]}");
	failure("INVALID_ARGUMENT");
	call("analog", "{\"x\":256,\"y\":0}");
	failure("INVALID_ARGUMENT");
	call("sequence", "{\"steps\":[{\"kind\":\"wait\",\"duration_ms\":10000},{\"kind\":\"wait\","
					 "\"duration_ms\":6000}]}");
	failure("INVALID_ARGUMENT");
	call("press", "{\"buttons\":[\"cross\"]}");
	sync_command("modlist");
	reply("<Module List (0 modules)>\r\n", 0);
	failure("REMOTEJOY_MISSING");
	int fd = -1;
	int loops = getenv("MCP_SOAK") ? 100 : 1;
	for (int attempt = 0; attempt < loops; attempt++)
	{
		call("press", "{\"buttons\":[\"cross\"],\"duration_ms\":150}");
		modules();
		if (fd < 0)
			fd = channel(4);
		event(fd, 1, 0x4000);
		struct pollfd p = {fd, POLLIN, 0};
		assert(poll(&p, 1, 80) == 0);
		event(fd, 2, 0x4000);
		counter++;
		assert(string_is(json_object_get(success(), "delivery"), "unconfirmed"));
		picture(false);
	}
	call("sequence", "{\"steps\":[{\"kind\":\"wait\",\"duration_ms\":1},{\"kind\":\"analog\",\"x\":"
					 "0,\"y\":255},{\"kind\":\"press\",\"buttons\":[\"up\",\"cross\"]}]}");
	modules();
	event(fd, 4, 0);
	event(fd, 3, 255);
	event(fd, 4, 128);
	event(fd, 3, 128);
	event(fd, 1, 0x4010);
	event(fd, 2, 0x4010);
	assert(json_integer_value(json_object_get(success(), "completed")) == 3);
	call("analog", "{\"x\":12,\"y\":11,\"duration_ms\":10000}");
	modules();
	event(fd, 4, 12);
	event(fd, 3, 11);
	fputs("{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"tools/"
		  "call\",\"params\":{\"name\":\"psp_status\"}}\n",
		  to);
	json_t *busy = response();
	assert(json_integer_value(json_object_get(busy, "id")) == 8 &&
		   json_is_true(json_object_get(json_object_get(busy, "result"), "isError")));
	fputs("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/"
		  "cancelled\",\"params\":{\"requestId\":7}}\n",
		  to);
	event(fd, 4, 128);
	event(fd, 3, 128);
	call("release", "{}");
	event(fd, 2, UINT32_MAX);
	event(fd, 4, 128);
	event(fd, 3, 128);
	success();
	close(fd);
}
#endif
static const char snapshot[] =
	"MOD1 00000042 00000000 08800100 08801000 08800000 00001000 00000040 00000080\n"
	"NAME 436F756E746572\n";

static void user_test(const char *tool, const char *args, const char *expected,
					  const char *response_text)
{
	call(tool, args);
	assert(!strcmp(sync_command("userop"), expected));
	reply(response_text, 0);
	success();
}

static void diagnostics_tests(void)
{
	const char *uid = "{\"uid\":\"0x00000042\"}";
	const char *bp = "{\"uid\":\"0x00000042\",\"offset\":64}";
	call("module_info", "{\"uid\":\"0x0000000G\"}");
	failure("INVALID_ARGUMENT");
	call("module_info", uid);
	assert(!strcmp(sync_command("modstat"), "0x00000042"));
	reply(snapshot, 0);
	assert(string_is(json_object_get(success(), "name"), "Counter"));
	call("module_info", "{\"uid\":\"0x00000043\"}");
	sync_command("modstat");
	reply(snapshot, 0);
	failure("PROTOCOL_ERROR");
	call("thread_info", uid);
	sync_command("thstat");
	reply("THR1 00000042 00000000 00000001 08800010 08900000 00001000 00000018 00000020 "
		  "00000000 00000000 00000001 00000002\nNAME 4D61696E\n",
		  0);
	assert(string_is(json_object_get(success(), "runClocks"), "0x0000000100000002"));
	call("device_info", "{}");
	sync_command("devstat");
	reply("DEV1 00000001 000000DE 0000006F 00000001 00000000 FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF\n",
		  0);
	json_t *info = success();
	assert(json_is_null(json_object_get(info, "batteryPercent")));
	assert(json_integer_value(json_object_get(info, "cpuMHz")) == 222);
	call("monitor_memory", "{\"samples\":32,\"interval_ms\":1000}");
	failure("INVALID_ARGUMENT");
	call("monitor_memory", "{\"samples\":2,\"interval_ms\":100}");
	for (int i = 0; i < 2; i++)
	{
		assert(!strcmp(sync_command("meminfo"), "2"));
		reply("pid: 2\nMemory Partitions:\n2 | 0x08800000 | 100 | 50 | 40 | 000F |\n", 0);
	}
	assert(json_array_size(json_object_get(success(), "samples")) == 2);
	call("exception_info", "{\"index\":8}");
	failure("INVALID_ARGUMENT");
	call("exception_info", "{\"index\":2}");
	assert(!strcmp(sync_command("exstat"), "2"));
	reply("EX1 00000042\n", 0);
	failure("PROTOCOL_ERROR");
	call("set_breakpoint", "{\"uid\":\"0x00000042\",\"offset\":1}");
	failure("INVALID_ARGUMENT");
	user_test("set_breakpoint", bp, "set:00000042:00000040", "BP1 08800040\n");
	user_test("list_breakpoints", uid, "list:00000042", "BP1 08800040 00000040 00000001\nEND\n");
	user_test("clear_breakpoint", bp, "clear:00000042:00000040", "BP1 08800040\n");
	user_test("step", "{\"index\":2}", "step:2", "RESUMED\n");
	user_test("resume", "{\"index\":2}", "resume:2", "RESUMED\n");
	// This module predates the MCP session. No launch or manifest match required.
	call("stop_module", uid);
	assert(!strcmp(sync_command("userop"), "stop:00000042"));
	send_all(sh,
			 "\xff\xfc"
			 "0x80020148\xfe",
			 13);
	failure("PSP_ERROR");
	user_test("stop_module", uid, "stop:00000042", "OK 00000042\n");
	user_test("unload_module", uid, "unload:00000042", "OK 00000042\n");
}

static void symbols_test(void)
{
	call("exception_info", "{\"index\":1}");
	assert(!strcmp(sync_command("exstat"), "1"));
	char text[1024] =
		"EX1 00000001 08800044 00000010 00000000 00000002 00000001 00000000 00000000 00000000\n";
	for (int i = 0; i < 7; i++)
		strcat(text, "GPR 00000000 00000000 00000000 00000000\n");
	strcat(text, "GPR 00000000 08900000 00000000 08800088\n"
				 "FRAME 00000042 08800000 08800044 08900000\n"
				 "FRAME 00000042 08800000 08800080 08900010\n");
	reply(text, 0);
	json_t *data = success(), *frames = json_object_get(data, "frames");
	assert(json_object_size(json_object_get(data, "registers")) == 32);
	assert(json_array_size(frames) == 2);
	assert(string_is(json_object_get(json_array_get(frames, 0), "symbol"), "paint"));
	assert(json_integer_value(json_object_get(json_array_get(frames, 0), "symbolOffset")) == 4);
	assert(!json_object_get(json_array_get(frames, 1), "symbol"));
}

static void files_tests(void)
{
	call("remove_file", "{\"path\":\"../other\"}");
	failure("INVALID_ARGUMENT");
	call("read_file", "{\"path\":\"flash0:/x\"}");
	failure("INVALID_ARGUMENT");
	call("write_file", "{\"path\":\"demo\",\"hex\":\"gg\"}");
	failure("INVALID_ARGUMENT");
	call("list_files", "{}");
	assert(!strcmp(sync_command("msio"), "list:00000000:PSP/TEST"));
	reply("FILE 00000000 00000002 64656D6F\nEND\n", 0);
	assert(json_array_size(json_object_get(success(), "entries")) == 1);
	call("read_file", "{\"path\":\"demo\"}");
	assert(!strcmp(sync_command("msio"), "read:00000000:PSP/TEST/demo"));
	reply("DATA 00FF\nEND\n", 0);
	assert(string_is(json_object_get(success(), "hex"), "00FF"));
	call("write_file", "{\"path\":\"x\",\"hex\":\"00FF\"}");
	assert(!strcmp(sync_command("msio"), "write:00000000,00FF:PSP/TEST/x"));
	reply("OK\n", 0);
	assert(json_integer_value(json_object_get(success(), "nextOffset")) == 2);
	char arg[320];
	snprintf(arg, sizeof arg, "{\"path\":\"demo\",\"hex\":\"%0260d\"}", 0);
	call("write_file", arg);
	assert(!strncmp(sync_command("msio"), "write:00000000,", 15));
	reply("OK\n", 0);
	assert(!strcmp(command("msio"), "write:00000080,0000:PSP/TEST/demo"));
	send_all(sh,
			 "\xff\xfc"
			 "0x80020148\xfe",
			 13);
	failure("PSP_ERROR");
	const char *tools[] = {"remove_file", "make_directory", "remove_directory"};
	const char *ops[] = {"remove", "mkdir", "rmdir"};
	for (int i = 0; i < 3; i++)
	{
		call(tools[i], "{\"path\":\"x\"}");
		snprintf(arg, sizeof arg, "%s:00000000:PSP/TEST/x", ops[i]);
		assert(!strcmp(sync_command("msio"), arg));
		reply("OK\n", 0);
		success();
	}
}

int main(void)
{
	alarm(getenv("MCP_SOAK") ? 300 : 45);
	setup();
	start(false);
	handshake(11);
	fputs("{\"jsonrpc\":\"2.0\",\"id\":9007199254740993,\"method\":\"ping\"}\n", to);
	assert(json_integer_value(json_object_get(response(), "id")) == INT64_C(9007199254740993));
	const char *hidden[] = {"stop_module", "unload_module", "set_breakpoint", "resume",
							"list_files",  "write_file",	"capture_video"};
	for (size_t i = 0; i < countof(hidden); i++)
	{
		call(hidden[i], "{}");
		assert(json_integer_value(json_object_get(json_object_get(response(), "error"), "code")) ==
			   -32602);
	}
	call("reset", "{}");
	assert(json_integer_value(json_object_get(json_object_get(response(), "error"), "code")) ==
		   -32602);
	for (int i = 0; i <= LIMIT; i++)
		fputc('x', to);
	fputs("\n", to);
	assert(json_integer_value(json_object_get(json_object_get(response(), "error"), "code")) ==
		   -32700);
	fputs("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\",\"method\":\"ping\"}\n", to);
	assert(json_integer_value(json_object_get(json_object_get(response(), "error"), "code")) ==
		   -32600);
	finish();
	start(true);
	handshake(WITH_JOY ? 34 : 29);
	fputs("{\"jsonrpc\":\"2.0\",\"id\":\"L\",\"method\":\"tools/"
		  "list\",\"params\":{\"_meta\":{\"io.modelcontextprotocol/"
		  "protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientCapabilities\":{}}}}\n",
		  to);
	json_t *modern = response();
	assert(string_is(json_object_get(modern, "id"), "L") &&
		   string_is(json_object_get(json_object_get(modern, "result"), "cacheScope"), "private"));
	call("status", "{\"command\":\"reset\"}");
	failure("INVALID_ARGUMENT");
	call("get_logs", "{\"stream\":\"stdout\",\"cursor\":\"00000001:4\"}");
	failure("STALE_CURSOR");
	call("launch", "{\"id\":\"../counter\"}");
	failure("INVALID_ARGUMENT");
	struct pollfd p = {listeners[0], POLLIN, 0};
	assert(!poll(&p, 1, 0));
	call("status", "{}");
	sync_command("ver");
	reply("PSPLink v3.3.0\r\n", 0);
	assert(string_is(json_object_get(success(), "version"), "v3.3.0"));
	call("info", "{}");
	sync_command("pspver");
	reply("Version: 6.6.1 (0x06060110)\r\n", 0);
	assert(string_is(json_object_get(success(), "firmware"), "6.6.1"));
	memory_tests();
	diagnostics_tests();
	files_tests();
	call("list_modules", "{}");
	modules();
	assert(json_array_size(json_object_get(success(), "modules")) == 2);
	call("list_threads", "{}");
	sync_command("thlist");
	reply("<Thread List (1 entries)>\r\nUID: 0x0447D14D - Name: PspLinkIdle\r\n", 0);
	success();
	call("get_exceptions", "{}");
	sync_command("exlist");
	reply("Exception 0 : EPC 0x08804000, Cause Address load\r\n", 0);
	assert(json_array_size(json_object_get(success(), "exceptions")) == 1);
	picture(false);
#if WITH_JOY
	video_tests();
	controller();
#endif
	picture(true);
	call("screenshot", "{}");
	mapping(false);
	failure("HOST_ROOT_MISMATCH");
	call("launch", "{\"id\":\"counter\"}");
	mapping(true);
	assert(!strcmp(command("ld"), "host0:/counter.prx"));
	reply("Failed to Load/Start module\r\n", 0x80020148);
	failure("PSP_ERROR");
	call("launch", "{\"id\":\"counter\"}");
	mapping(true);
	command("ld");
	reply("Load/Start host0:/counter.prx UID: 0x00000042\r\n", 66);
	assert(!strcmp(command("modstat"), "0x00000042"));
	reply(snapshot, 0);
	assert(string_is(json_object_get(success(), "uid"), "0x00000042"));
	symbols_test();
	call("launch", "{\"id\":\"counter\"}");
	mapping(true);
	command("ld");
	reply("Load/Start host0:/counter.prx still pending after 5 s\r\n", 0);
	failure("LAUNCH_PENDING");
	assert(!unlink(prx) && !symlink(manifest, prx));
	call("launch", "{\"id\":\"counter\"}");
	mapping(true);
	failure("BUILD_UNAVAILABLE");
	assert(!unlink(prx));
	FILE *restored = fopen(prx, "w");
	assert(restored);
	fputs("test", restored);
	fclose(restored);
	call("wait_for_output", "{\"stream\":\"stdout\",\"literal\":\"ready\"}");
	int log = channel(2);
	send_all(log, "rea", 3);
	send_all(log, "dy\n", 3);
	json_t *data = success();
	assert(json_is_true(json_object_get(data, "matched")));
	char args[128];
	snprintf(args, sizeof args, "{\"stream\":\"stdout\",\"cursor\":\"%s\"}",
			 json_string_value(json_object_get(data, "nextCursor")));
	send_all(log, "A\xff\xc3\xa9!", 5);
	call("wait_for_output", "{\"stream\":\"stdout\",\"literal\":\"!\",\"timeout_ms\":1000}");
	success();
	call("get_logs", args);
	assert(strstr(json_string_value(json_object_get(success(), "text")), "A?\xc3\xa9!"));
	close(log);
	call("reset", "{}");
	sync_command("reset");
	reply("", 0);
	success();
	close(sh);
	sh = -1;
	call("status", "{}");
	sync_command("ver");
	send_all(sh,
			 "\xff\xfc"
			 "0x00000000\xfe",
			 13);
	failure("PSP_ERROR");
	call("status", "{}");
	sync_command("ver");
	send_all(sh,
			 "\xff"
			 "A\xff",
			 3);
	failure("PROTOCOL_ERROR");
	close(sh);
	sh = -1;
	call("status", "{}");
	sh = channel(0);
	command("calc");
	reply("stale\r\n", 0);
	failure("SHELL_UNRESPONSIVE");
	finish();
#if WITH_JOY
	interruption(false);
	interruption(true);
#endif
	json_decref(doc);
	for (int i = 0; i < 5; i++)
		close(listeners[i]);
	assert(!unlink(prx) && !unlink(manifest) && !unlink(symbols) && !rmdir(root) && !rmdir(tmp));
	puts("PSPLink MCP integration passed");
	return 0;
}
