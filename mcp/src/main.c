#include "server.h"
#ifdef __CYGWIN__
#include <io.h>
#endif
#include <signal.h>
#include <time.h>
#include <arpa/inet.h>
#include <sys/stat.h>
Server server = {.port = 10000,
				 .timeout = 5000,
				 .capture = 15000,
				 .shell = -1,
				 .joy = -1,
				 .streams = {{.fd = -1}, {.fd = -1}}};
Call *active;
static volatile sig_atomic_t stopping;

static struct
{
	char in[LIMIT + 1], out[4 * 1024 * 1024], chunk[4096];
	size_t pos, available;
	size_t used, start, end;
	bool drop;
} io;

static void stop(int sig)
{
	(void)sig;
	stopping = 1;
}

bool interrupted(void)
{
	return stopping || (active && active->cancelled);
}

int64_t now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

unsigned random_word(void)
{
	unsigned n;
	int fd = open("/dev/urandom", O_RDONLY);
	if (fd < 0)
		return 0;
	ssize_t r = read(fd, &n, sizeof n);
	close(fd);
	return r == sizeof n ? n : 0;
}

static bool nonblock(int fd)
{
	int flags = fcntl(fd, F_GETFL);
	return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

void queue_line(char *line, size_t n)
{
	if (!line || n > 2 * 1024 * 1024 || n + 1 > sizeof io.out - (io.end - io.start))
	{
		stopping = 1;
		return;
	}
	if (io.end + n + 1 > sizeof io.out)
	{
		memmove(io.out, io.out + io.start, io.end - io.start);
		io.end -= io.start;
		io.start = 0;
	}
	memcpy(io.out + io.end, line, n);
	io.end += n;
	io.out[io.end++] = '\n';
}

static bool transient(void)
{
	return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
}

static void flush_output(void)
{
	ssize_t n = write(1, io.out + io.start, io.end - io.start);
	if (n > 0)
	{
		io.start += n;
		if (io.start == io.end)
			io.start = io.end = 0;
	}
	else if (n == 0 || !transient())
		stopping = 1;
}

// Consume exactly one line before dispatch. A device operation may re-enter
// this pump to service cancellation, discovery and busy responses.
static void read_request(void)
{
	if (io.pos == io.available)
	{
		ssize_t n = read(0, io.chunk, sizeof io.chunk);
		if (n <= 0)
		{
			if (!n || !transient())
				stopping = 1;
			return;
		}
		io.pos = 0;
		io.available = n;
	}
	while (io.pos < io.available)
	{
		char b = io.chunk[io.pos++];
		if (b == '\n')
		{
			size_t len = io.drop ? 0 : io.used;
			io.used = 0;
			io.drop = false;
			dispatch(io.in, len);
			return;
		}
		if (io.used < LIMIT)
			io.in[io.used++] = b;
		else
			io.drop = true;
	}
}

int wait_io(int fd, short events, int64_t until)
{
	for (;;)
	{
		if (interrupted())
			return -1;
		int64_t left = until - now_ms();
		if (left <= 0)
			return 0;
		struct pollfd f[] = {{0, POLLIN, 0},
							 {io.end > io.start ? 1 : -1, POLLOUT, 0},
							 {fd, events, 0},
							 {server.streams[0].fd, POLLIN, 0},
							 {server.streams[1].fd, POLLIN, 0},
							 {fd == server.joy ? -1 : server.joy, POLLIN, 0}};
		int rc = poll(f, countof(f), io.pos < io.available ? 0 : (left > 250 ? 250 : (int)left));
		if (rc < 0)
		{
			if (errno == EINTR)
				continue;
			stopping = 1;
			return -1;
		}
		if (f[1].revents)
			flush_output();
		for (int i = 0; i < 2; i++)
			if (f[i + 3].revents)
				drain_stream(&server.streams[i]);
		if (f[5].revents)
		{
			char discard[4096];
			ssize_t n = recv(server.joy, discard, sizeof discard, 0);
			if (!n || (n < 0 && !transient()))
			{
				disconnect(&server.joy);
				server.joy_lost = true;
			}
		}
		if ((io.pos < io.available || f[0].revents) && !stopping)
			read_request();
		if (interrupted())
			return -1;
		if (f[2].revents)
			return now_ms() < until ? 1 : 0;
		if (!active)
			return 0;
	}
}

int connect_channel(int channel, int64_t until)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return -1;
	struct sockaddr_in addr = {.sin_family = AF_INET,
							   .sin_port = htons(server.port + channel),
							   .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	if (nonblock(fd) && fcntl(fd, F_SETFD, FD_CLOEXEC) == 0)
	{
		if (!connect(fd, (struct sockaddr *)&addr, sizeof addr))
			return fd;
		int64_t cap = now_ms() + 1500;
		if (errno == EINPROGRESS && wait_io(fd, POLLOUT, until < cap ? until : cap) > 0)
		{
			int err = 0;
			socklen_t len = sizeof err;
			if (!getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) && !err)
				return fd;
		}
	}
	close(fd);
	return -1;
}

void disconnect(int *fd)
{
	if (*fd >= 0)
		close(*fd);
	*fd = -1;
	if (fd == &server.shell)
		json_object_clear(server.tracked);
}

void close_device(void)
{
	disconnect(&server.shell);
	disconnect(&server.joy);
	for (int i = 0; i < 2; i++)
	{
		disconnect(&server.streams[i].fd);
		server.streams[i].generation = 0;
	}
}

static bool options(int argc, char **argv)
{
	enum Option
	{
		STDIO,
		INPUT,
		LOGGING,
		ALLOW_RESET,
		PORT,
		TIMEOUT,
		CAPTURE_TIMEOUT,
		HOST_ROOT,
		MANIFEST,
		MODULE_CONTROL,
		DEBUGGING,
		MS_ROOT,
		MS_WRITE,
		VIDEO_DIR
	};
	const char *keys[] = {[STDIO] = "--stdio",
						  [INPUT] = "--enable-input",
						  [LOGGING] = "--enable-logs",
						  [ALLOW_RESET] = "--allow-reset",
						  [PORT] = "--base-port",
						  [TIMEOUT] = "--timeout-ms",
						  [CAPTURE_TIMEOUT] = "--capture-timeout-ms",
						  [HOST_ROOT] = "--host-root",
						  [MANIFEST] = "--launch-manifest",
						  [MODULE_CONTROL] = "--allow-module-control",
						  [DEBUGGING] = "--allow-debug",
						  [MS_ROOT] = "--ms-root",
						  [MS_WRITE] = "--allow-ms-write",
						  [VIDEO_DIR] = "--video-dir"};
	unsigned seen = 0;
	const char *manifest = NULL;
	for (int i = 1; i < argc; i++)
	{
		size_t k = 0;
		while (k < countof(keys) && strcmp(argv[i], keys[k]))
			k++;
		if (k == countof(keys) || (seen & (1u << k)))
			return false;
		seen |= 1u << k;
		switch (k)
		{
		case STDIO:
			continue;
		case INPUT:
			if (!WITH_JOY)
				return false;
			server.input = true;
			continue;
		case LOGGING:
			server.logs = true;
			continue;
		case ALLOW_RESET:
			server.reset = true;
			continue;
		case MODULE_CONTROL:
			server.lifecycle = true;
			continue;
		case DEBUGGING:
			server.debug = true;
			continue;
		case MS_WRITE:
			server.ms_write = true;
			continue;
		}
		if (++i == argc)
			return false;
		char *s = argv[i];
		if (k == MS_ROOT)
		{
			if (strncmp(s, "ms0:/", 5) || !valid_relative(s + 5) || strlen(s + 5) > 120)
				return false;
			server.ms_root = s + 5;
		}
		else if (k == VIDEO_DIR)
		{
			struct stat st;
			if (!WITH_JOY || s[0] != '/' || lstat(s, &st) || !S_ISDIR(st.st_mode))
				return false;
			server.video_dir = s;
		}
		else if (k == HOST_ROOT)
		{
			struct stat st;
			if (*s != '/' || !(server.root = realpath(s, NULL)) || !strcmp(server.root, "/") ||
				stat(server.root, &st) || !S_ISDIR(st.st_mode))
				return false;
		}
		else if (k == MANIFEST)
			manifest = s;
		else
		{
			if (!*s || strspn(s, "0123456789") != strlen(s))
				return false;
			long n = strtol(s, NULL, 10);
			if (k == PORT)
			{
				if (n < 1 || n > 65528)
					return false;
				server.port = n;
			}
			else if (k == TIMEOUT)
			{
				if (n < 100 || n > 60000)
					return false;
				server.timeout = n;
			}
			else
			{
				if (n < 500 || n > 60000)
					return false;
				server.capture = n;
			}
		}
	}
	if (server.ms_write && !server.ms_root)
		return false;
	server.tracked = json_object();
	return server.tracked && (!manifest || (server.root && load_manifest(manifest)));
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "--version"))
	{
		puts("psplink-mcp " PSPLINK_VERSION_NUMBER);
		return 0;
	}
	if (argc == 2 && !strcmp(argv[1], "--help"))
	{
		puts("psplink-mcp [--stdio] [--base-port N] [--timeout-ms N] [--capture-timeout-ms N]\n "
			 "[--host-root DIR] [--enable-input] [--enable-logs] [--launch-manifest FILE] "
			 "[--allow-module-control] [--allow-debug] [--ms-root ms0:/DIR] [--allow-ms-write] "
			 "[--video-dir DIR] [--allow-reset]\nUse a dedicated user-started usbhostfs_pc. "
			 "Connections replace "
			 "existing clients.");
		return 0;
	}
	if (!options(argc, argv) || !load_schema())
	{
		fprintf(stderr, "Invalid configuration. See psplink-mcp --help\n");
		return 2;
	}
	fprintf(stderr,
			"Exclusive bridge access: close pspsh and competing clients before device calls.\n");
	signal(SIGPIPE, SIG_IGN);
	signal(SIGINT, stop);
	signal(SIGTERM, stop);
	signal(SIGHUP, stop);
#ifdef __CYGWIN__
	setmode(0, O_BINARY);
	setmode(1, O_BINARY);
#endif
	if (!nonblock(0) || !nonblock(1))
		return 1;
	while (!stopping)
		wait_io(-1, 0, now_ms() + 250);
	close_device();
	json_decref(server.tracked);
	json_decref(server.schema);
	json_decref(server.manifest);
	free(server.root);
	return 0;
}
