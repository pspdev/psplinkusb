#ifndef PSPLINK_SERVER_H
#define PSPLINK_SERVER_H
#define PSPLINK_MCP_VERSION "4.0.0"
#include <jansson.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#define countof(x) (sizeof(x) / sizeof((x)[0]))

static inline bool string_is(const json_t *value, const char *s)
{
	return s && json_is_string(value) && !strcmp(json_string_value(value), s);
}

#define LIMIT 65536
#define SHELL_LIMIT (128 * 1024)

enum Tool
{
	STATUS,
	INFO,
	MEMORY,
	MODULES,
	THREADS,
	EXCEPTIONS,
	SCREEN,
	PRESS,
	ANALOG,
	RELEASE,
	LAUNCH,
	RESET,
	LOGS,
	WAIT_OUTPUT,
	SEQUENCE,
	MODULE_INFO,
	THREAD_INFO,
	EXCEPTION_INFO,
	STOP_MODULE,
	UNLOAD_MODULE,
	DEVICE_INFO,
	MONITOR,
	LIST_FILES,
	READ_FILE,
	WRITE_FILE,
	MKDIR,
	REMOVE_FILE,
	RMDIR,
	VIDEO,
	LIST_BP,
	SET_BP,
	CLEAR_BP,
	RESUME,
	STEP,
	TOOL_COUNT
};

typedef struct
{
	int fd;
	uint64_t end;
	unsigned generation;
	char bytes[LIMIT];
} Stream;

typedef struct
{
	int port, timeout, capture;
	bool input, logs, reset, lifecycle, debug, ms_write;
	const char *ms_root, *video_dir;
	json_t *tracked;
	char *root;
	json_t *manifest, *schema;
	int shell, joy;
	bool uncertain, lost, joy_lost;
	Stream streams[2];
	int legacy;
} Server;

typedef struct
{

	json_t *data;
	json_t *args, *id;
	enum Tool tool;
	int64_t deadline;
	bool cancelled, unknown, activated, released;
	unsigned completed;
	const char *phase;
	char *image;
} Call;

typedef const char *Error;
extern Server server;
extern Call *active;
int64_t now_ms(void);
bool interrupted(void);
int wait_io(int fd, short events, int64_t until);
int connect_channel(int channel, int64_t until);
void disconnect(int *fd);
void close_device(void);
void drain_stream(Stream *s);
void dispatch(const char *line, size_t length);
void queue_line(char *line, size_t n);
bool load_schema(void);
bool valid_json(json_t *v);
json_t *device_string(const char *text);
bool load_manifest(const char *path);
unsigned random_word(void);
Error shell(Call *c, const char *command, const char *arg, char **reply, uint32_t *ret);
Error sync_shell(Call *c);
Error diagnostic(Call *c, enum Tool tool, json_t *result, bool *has_joy);
bool valid_relative(const char *path);
Error files(Call *c);
Error inspect(Call *c);
void track_launch(Call *c, const char *uid);
Error input(Call *c);
Error hostfs(Call *c);
Error logs(Call *c);
#endif
