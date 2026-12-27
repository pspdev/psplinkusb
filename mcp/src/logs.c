#include "server.h"
#include <inttypes.h>

void drain_stream(Stream *s)
{
	unsigned char buf[8192];
	ssize_t r = recv(s->fd, buf, sizeof buf, 0);
	if (r < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
		return;
	if (r <= 0)
	{
		disconnect(&s->fd);
		return;
	}
	for (ssize_t i = 0; i < r; i++)
	{
		unsigned char ch = buf[i];
		s->bytes[s->end++ % LIMIT] = (ch < 32 && ch != '\n' && ch != '\t') || ch == 127 ? ' ' : ch;
	}
}

static bool cursor(const char *text, unsigned *generation, uint64_t *offset)
{
	if (!text || strlen(text) < 10 || text[8] != ':' || strspn(text, "0123456789abcdef") != 8 ||
		!text[9] || strspn(text + 9, "0123456789") != strlen(text + 9))
		return false;
	*generation = strtoul(text, NULL, 16);
	errno = 0;
	*offset = strtoull(text + 9, NULL, 10);
	return errno == 0;
}

Error logs(Call *c)
{
	c->phase = "logs";
	int index = string_is(json_object_get(c->args, "stream"), "stderr");
	Stream *s = &server.streams[index];
	bool wait = c->tool == WAIT_OUTPUT;
	const char *literal = json_string_value(json_object_get(c->args, "literal")),
			   *token = json_string_value(json_object_get(c->args, "cursor"));
	uint64_t start = 0, dropped = 0;
	unsigned generation = 0;
	if (token && !cursor(token, &generation, &start))
		return "INVALID_ARGUMENT";
	if (token && (generation != s->generation || s->fd < 0 || start > s->end))
		return "STALE_CURSOR";
	if (s->fd < 0)
	{
		if (s->generation)
			return "SESSION_UNCERTAIN";
		s->fd = connect_channel(2 + index, c->deadline);
		if (s->fd < 0)
			return "BRIDGE_UNREACHABLE";
		s->generation = random_word();
		s->end = 0;
		if (!s->generation)
		{
			disconnect(&s->fd);
			return "PROTOCOL_ERROR";
		}
	}
	int max = json_integer_value(json_object_get(c->args, "maxBytes"));
	if (!max)
		max = 8192;
	int timeout = json_integer_value(json_object_get(c->args, "timeout_ms"));
	if (!timeout)
		timeout = 5000;
	int64_t until = now_ms() + timeout;
	char buf[8193];
	size_t n;
	bool found = false;
	for (;;)
	{
		drain_stream(s);
		if (s->fd < 0)
			return "CONNECTION_LOST";
		if (s->end - start > LIMIT)
		{
			dropped += s->end - LIMIT - start;
			start = s->end - LIMIT;
		}
		n = s->end - start;
		if (n > (size_t)max)
			n = max;
		for (size_t i = 0; i < n; i++)
			buf[i] = s->bytes[(start + i) % LIMIT];
		buf[n] = 0;
		if (!wait)
			break;
		if (strstr(buf, literal))
		{
			found = true;
			break;
		}
		if (now_ms() >= until || interrupted())
			break;
		if (start + n < s->end)
		{
			start += n - strlen(literal) + 1;
			continue;
		}
		// The event loop drains both channels while waiting.
		wait_io(-1, 0, now_ms() + 10);
	}
	char next[40];
	snprintf(next, sizeof next, "%08x:%" PRIu64, s->generation, start + n);
	json_object_set_new(c->data, "nextCursor", json_string(next));
	json_object_set_new(c->data, "droppedBytes", json_integer(dropped));
	json_object_set_new(c->data, "text", device_string(buf));
	if (wait)
		json_object_set_new(c->data, "matched", json_boolean(found));
	return NULL;
}
