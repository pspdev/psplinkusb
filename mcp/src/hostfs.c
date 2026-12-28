#include "server.h"
#include <png.h>
#include <sys/stat.h>
#include <limits.h>
#define PIXELS (480 * 272)
#define BMP_SIZE (54 + PIXELS * 3)

static bool identifier(const char *s)
{
	return s && *s && strlen(s) <= 48 &&
		   strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") ==
			   strlen(s);
}

// Walk components relative to the operator's root. The bridge opens paths
// independently, so the operator must keep this directory trusted and stable.
static bool approved(const char *path)
{
	if (!path || strlen(path) < 5 || strlen(path) > 400 || strcmp(path + strlen(path) - 4, ".prx"))
		return false;
	if (strspn(path, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./") !=
		strlen(path))
		return false;
	char copy[401];
	strcpy(copy, path);
	int fd = open(server.root, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
	char *p = copy;
	while (fd >= 0)
	{
		char *slash = strchr(p, '/');
		if (slash)
			*slash = 0;
		if (!*p || !strcmp(p, ".") || !strcmp(p, ".."))
		{
			close(fd);
			return false;
		}
		int next = openat(fd, p, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | (slash ? O_DIRECTORY : 0));
		close(fd);
		fd = next;
		if (!slash)
			break;
		p = slash + 1;
	}
	if (fd < 0)
		return false;
	struct stat st;
	bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_nlink == 1 && st.st_size > 0;
	close(fd);
	return ok;
}

// Optional operator-supplied psp-nm -n -S --defined-only output. Load once
// at startup so exception handling never runs a subprocess or opens a path.
static bool load_symbols(json_t *build, const char *path)
{
	if (!path || *path != '/')
		return false;
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
	if (fd < 0)
		return false;
	struct stat st;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size > 1024 * 1024 ||
		st.st_uid != geteuid() || (st.st_mode & 0022))
	{
		close(fd);
		return false;
	}
	FILE *file = fdopen(fd, "r");
	if (!file)
	{
		close(fd);
		return false;
	}
	json_t *entries = json_array();
	char line[1024], type, name[256];
	unsigned start, size;
	while (fgets(line, sizeof line, file))
	{
		if (sscanf(line, "%8x %8x %c %255s", &start, &size, &type, name) != 4 ||
			(type != 'T' && type != 't') || !size)
			continue;
		if (json_array_size(entries) >= 16384 ||
			json_array_append_new(entries,
								  json_pack("[IIs]", (json_int_t)start, (json_int_t)size, name)))
			break;
	}
	bool ok = feof(file) && !ferror(file) && json_array_size(entries);
	fclose(file);
	if (ok)
		ok = !json_object_set(build, "symbols", entries);
	json_decref(entries);
	return ok;
}

bool load_manifest(const char *path)
{
	if (path[0] != '/')
		return false;
	char full[PATH_MAX];
	struct stat st;
	if (!realpath(path, full) ||
		(!strncmp(full, server.root, strlen(server.root)) && full[strlen(server.root)] == '/'))
		return false;
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
	if (fd < 0)
		return false;
	char buf[LIMIT + 1];
	ssize_t n = read(fd, buf, sizeof buf);
	bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() &&
			  !(st.st_mode & 0022) && st.st_nlink == 1 && n == st.st_size && n > 0 && n <= LIMIT;
	close(fd);
	if (!ok)
		return false;
	server.manifest = json_loadb(buf, n, JSON_REJECT_DUPLICATES, NULL);
	json_t *root = server.manifest, *builds = json_object_get(root, "builds"), *b;
	if (!valid_json(root) || json_object_size(root) != 1 || !json_array_size(builds) ||
		json_array_size(builds) > 64)
		return false;
	size_t i;
	json_array_foreach (builds, i, b)
	{
		const char *id = json_string_value(json_object_get(b, "id"));
		json_t *symbols = json_object_get(b, "symbols");
		if (json_object_size(b) != (symbols ? 3u : 2u) || !identifier(id) ||
			(symbols && !load_symbols(b, json_string_value(symbols))) ||
			!approved(json_string_value(json_object_get(b, "path"))))
			return false;
		for (size_t j = 0; j < i; j++)
			if (string_is(json_object_get(json_array_get(builds, j), "id"), id))
				return false;
	}
	return true;
}

static Error launch(Call *c, const char *path)
{
	if (!approved(path))
		return "BUILD_UNAVAILABLE";
	char arg[420];
	snprintf(arg, sizeof arg, "host0:/%s", path);
	char *text = NULL;
	uint32_t ret;
	Error e = shell(c, "ld", arg, &text, &ret);
	if (e)
		return e;
	char expected[480];
	snprintf(expected, sizeof expected, "Load/Start %s UID: 0x%08X", arg, ret);
	size_t len = strlen(expected);
	if (strstr(text, "still pending"))
	{
		e = "LAUNCH_PENDING";
		c->unknown = true;
	}
	else if (ret > INT32_MAX || strstr(text, "Failed to Load/Start"))
		e = "PSP_ERROR";
	else if (strncmp(text, expected, len) ||
			 (text[len] != '\n' && strncmp(text + len, " Name: ", 7)))
	{
		e = "PROTOCOL_ERROR";
		c->unknown = true;
	}
	else
	{
		char uid[11];
		snprintf(uid, sizeof uid, "0x%08X", ret);
		json_object_set_new(c->data, "uid", json_string(uid));
		track_launch(c, uid);
		json_object_set_new(c->data, "id",
							json_string(json_string_value(json_object_get(c->args, "id"))));
	}
	free(text);
	return e;
}

static uint32_t le(const unsigned char *p)
{
	return p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (uint32_t)p[3] << 24;
}

static char *base64(const unsigned char *bytes, size_t n)
{
	const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	char *out = malloc((n + 2) / 3 * 4 + 1);
	if (!out)
		return NULL;
	size_t j = 0;
	for (size_t i = 0; i < n; i += 3)
	{
		unsigned x = bytes[i] << 16;
		if (i + 1 < n)
			x |= bytes[i + 1] << 8;
		if (i + 2 < n)
			x |= bytes[i + 2];
		out[j++] = alphabet[x >> 18];
		out[j++] = alphabet[(x >> 12) & 63];
		out[j++] = i + 1 < n ? alphabet[(x >> 6) & 63] : '=';
		out[j++] = i + 2 < n ? alphabet[x & 63] : '=';
	}
	out[j] = 0;
	return out;
}

static Error encode(Call *c, const unsigned char *b)
{
	if (memcmp(b, "BM", 2) || le(b + 2) != BMP_SIZE || le(b + 6) || le(b + 10) != 54 ||
		le(b + 14) != 40 || le(b + 18) != 480 || le(b + 22) != 272 ||
		le(b + 26) != (24u << 16 | 1) || le(b + 30) || le(b + 34) != PIXELS * 3)
		return "INVALID_BITMAP";
	unsigned char *rgb = malloc(PIXELS * 3), *png = NULL;
	png_alloc_size_t size = 1048576;
	if (!rgb)
		return "OUTPUT_LIMIT";
	for (int y = 0; y < 272; y++)
		for (int x = 0; x < 480; x++)
		{
			const unsigned char *src = b + 54 + ((271 - y) * 480 + x) * 3;
			unsigned char *dest = rgb + (y * 480 + x) * 3;
			dest[0] = src[2];
			dest[1] = src[1];
			dest[2] = src[0];
		}
	png_image image = {
		.version = PNG_IMAGE_VERSION, .width = 480, .height = 272, .format = PNG_FORMAT_RGB};
	png = malloc(size);
	bool encoded = png && png_image_write_to_memory(&image, png, &size, 0, rgb, 0, NULL);
	png_image_free(&image);
	free(rgb);
	if (encoded && size >= 8 && size <= 1048576 && !memcmp(png, "\211PNG\r\n\032\n", 8))
		c->image = base64(png, size);
	free(png);
	if (!c->image)
		return "PNG_ERROR";
	if (now_ms() >= c->deadline)
		return "REPLY_TIMEOUT";
	json_object_set_new(c->data, "width", json_integer(480));
	json_object_set_new(c->data, "height", json_integer(272));
	json_object_set_new(c->data, "byteLength", json_integer(size));
	json_object_set_new(c->data, "mimeType", json_string("image/png"));
	return NULL;
}

static Error capture(Call *c, int dir, const char *path)
{
	char *text = NULL;
	uint32_t ret;
	struct stat st;
	if (!fstatat(dir, "frame.bmp", &st, AT_SYMLINK_NOFOLLOW) || errno != ENOENT)
		return "CAPTURE_IO";
	Error e = shell(c, "scrshot", path, &text, &ret);
	if (e)
		return e;
	if (!strstr(text, "frame_addr ") || strstr(text, "Error") || strstr(text, "Failed"))
		e = "PSP_ERROR";
	free(text);
	if (e)
		return e;
	int fd = openat(dir, "frame.bmp", O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
	if (fd < 0)
		return "CAPTURE_IO";
	unsigned char *bmp = NULL;
	if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_nlink == 1 && st.st_size == BMP_SIZE)
		bmp = malloc(BMP_SIZE + 1);
	size_t n = 0;
	while (bmp && n < BMP_SIZE + 1)
	{
		ssize_t r = read(fd, bmp + n, BMP_SIZE + 1 - n);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
		{
			if (r < 0)
				n = 0;
			break;
		}
		n += r;
	}
	close(fd);
	e = n == BMP_SIZE ? encode(c, bmp) : "INVALID_BITMAP";
	free(bmp);
	return e;
}

Error hostfs(Call *c)
{
	const char *build = NULL;
	if (c->tool == LAUNCH)
	{
		size_t i;
		json_t *entry;
		json_array_foreach (json_object_get(server.manifest, "builds"), i, entry)
			if (string_is(json_object_get(c->args, "id"),
						  json_string_value(json_object_get(entry, "id"))))
				build = json_string_value(json_object_get(entry, "path"));
		if (!build)
			return "INVALID_ARGUMENT";
	}
	Error e = sync_shell(c);
	if (e)
		return e;
	char tmp[PATH_MAX], marker[32], path[128];
	unsigned nonce = random_word();
	if (!nonce ||
		snprintf(tmp, sizeof tmp, "%s/psplink-mcp-XXXXXX", server.root) >= (int)sizeof tmp ||
		!mkdtemp(tmp))
		return "CAPTURE_IO";
	snprintf(marker, sizeof marker, "check-%08x", nonce);
	int dir = open(tmp, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
	int fd = dir < 0 ? -1 : openat(dir, marker, O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW, 0600);
	bool owned = fd >= 0, wrote = false;
	if (!owned)
	{
		e = "CAPTURE_IO";
		goto done;
	}
	close(fd);
	snprintf(path, sizeof path, "host0:/%s/", strrchr(tmp, '/') + 1);
	char *listing = NULL;
	uint32_t ret;
	e = shell(c, "ls", path, &listing, &ret);
	if (e)
		goto done;
	bool found = false;
	char *save = NULL;
	if (!strstr(listing, "Could not") && !strstr(listing, "Error"))
	{
		for (char *s = strtok_r(listing, "\n", &save); s; s = strtok_r(NULL, "\n", &save))
		{
			char *last = strrchr(s, ' ');
			if (*s == '-' && last && !strcmp(last + 1, marker))
				found = true;
		}
	}
	free(listing);
	if (!found)
		e = "HOST_ROOT_MISMATCH";
	else if (build)
		e = launch(c, build);
	else
	{
		strcat(path, "frame.bmp");
		struct stat st;
		if (!fstatat(dir, "frame.bmp", &st, AT_SYMLINK_NOFOLLOW) || errno != ENOENT)
			e = "CAPTURE_IO";
		else
		{
			wrote = true;
			e = capture(c, dir, path);
		}
	}
done:
	if (wrote && unlinkat(dir, "frame.bmp", 0) && errno != ENOENT)
		fprintf(stderr, "Capture cleanup failed\n");
	if (owned && unlinkat(dir, marker, 0))
		fprintf(stderr, "Marker cleanup failed\n");
	if (dir >= 0)
		close(dir);
	if (rmdir(tmp))
		fprintf(stderr, "Private HostFS directory could not be removed\n");
	return e;
}
