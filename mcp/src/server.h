#ifndef PSPLINK_SERVER_H
#define PSPLINK_SERVER_H
#include "yyjson.h"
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
typedef yyjson_val Val;
typedef yyjson_mut_val Obj;
typedef yyjson_mut_doc Doc;
#define countof(x) (sizeof(x) / sizeof((x)[0]))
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
	bool input, logs, reset;
	char *root;
	yyjson_doc *manifest, *schema;
	int shell, joy;
	bool uncertain, lost, joy_lost;
	Stream streams[2];
	int legacy;
} Server;

typedef struct
{
	Doc *doc;
	Obj *data;
	Val *args, *id;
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
bool valid_json(Val *v);
bool load_manifest(const char *path);
unsigned random_word(void);
Error shell(Call *c, const char *command, const char *arg, char **reply, uint32_t *ret);
Error sync_shell(Call *c);
Error diagnostic(Call *c, enum Tool tool, Obj *result, bool *has_joy);
Error input(Call *c);
Error hostfs(Call *c);
Error logs(Call *c);
#endif
