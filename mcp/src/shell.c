#include "server.h"
#include "../../psplink/shellcmd.h"
#include <ctype.h>

// TCP has no record boundaries. Keep the FF/FE state across reads and
// require a correlated calc result before trusting any device operation.
static Error receive_reply(Call *c, const char *marker, char *out, uint32_t *ret)
{
	unsigned char buf[4096], frame[16385];
	size_t used = 0, total = 0, len = 0;
	bool inside = false, matched = false;
	while (wait_io(server.shell, POLLIN, c->deadline) > 0)
	{
		ssize_t n = recv(server.shell, buf, sizeof buf, 0);
		if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
			continue;
		if (n <= 0)
		{
			server.lost = true;
			return inside ? "PROTOCOL_ERROR" : "CONNECTION_LOST";
		}
		total += n;
		if (total > SHELL_LIMIT)
			return "OUTPUT_LIMIT";
		for (ssize_t i = 0; i < n; i++)
		{
			unsigned char ch = buf[i];
			if (!inside)
			{
				if (ch == SHELL_CMD_BEGIN)
				{
					inside = true;
					len = 0;
				}
				else if (!marker)
					return "PROTOCOL_ERROR";
				continue;
			}
			if (ch == SHELL_CMD_BEGIN)
			{
				if (!marker)
					return "PROTOCOL_ERROR";
				len = 0;
				matched = false;
				continue;
			}
			if (ch != SHELL_CMD_END)
			{
				if (!ch)
					return "PROTOCOL_ERROR";
				if (len >= sizeof(frame) - 1)
					return "OUTPUT_LIMIT";
				frame[len++] = ch;
				continue;
			}
			inside = false;
			if (!len)
				continue;
			frame[len] = 0;
			unsigned tag = frame[0];
			char *value = (char *)frame + 1;
			if (tag == SHELL_CMD_SUCCESS || tag == SHELL_CMD_ERROR)
			{
				if (marker && !matched)
					continue;
				if (len != 11 || strncmp(value, "0x", 2) ||
					strspn(value + 2, "0123456789ABCDEFabcdef") != 8)
					return "PROTOCOL_ERROR";
				if (marker && (tag != SHELL_CMD_SUCCESS || strcmp(value, marker)))
				{
					matched = false;
					continue;
				}
				if (i + 1 != n)
					return "PROTOCOL_ERROR";
				*ret = (uint32_t)strtoul(value, NULL, 16);
				out[used] = 0;
				return tag == SHELL_CMD_ERROR ? "PSP_ERROR" : NULL;
			}
			if (tag >= SHELL_CMD_SYMLOAD)
				continue;
			if (marker)
			{
				matched = (len == 12 && !memcmp(frame + 10, "\r\n", 2)) ||
						  (len == 11 && frame[10] == '\n');
				matched = matched && !memcmp(frame, marker, 10);
			}
			else
			{
				for (size_t j = 0; j < len; j++)
					if (frame[j] != '\r')
						out[used++] = (char)frame[j];
			}
		}
	}
	return marker ? "SHELL_UNRESPONSIVE" : "REPLY_TIMEOUT";
}

Error shell(Call *c, const char *command, const char *arg, char **reply, uint32_t *ret)
{
	c->phase = command;
	unsigned char wire[480];
	size_t len = strlen(command) + 1, extra = arg ? strlen(arg) + 1 : 0, sent = 0;
	if (len + extra + 1 > sizeof wire)
		return "INVALID_ARGUMENT";
	if (arg)
		for (const unsigned char *p = (const unsigned char *)arg; *p; p++)
			if (*p < 32 || *p > 126)
				return "INVALID_ARGUMENT";
	memcpy(wire, command, len);
	if (arg)
		memcpy(wire + len, arg, extra);
	len += extra;
	wire[len++] = 1;
	char *out = malloc(SHELL_LIMIT + 1);
	if (!out)
		return "OUTPUT_LIMIT";
	Error error = NULL;
	while (sent < len)
	{
		if (wait_io(server.shell, POLLOUT, c->deadline) <= 0)
		{
			error = "REPLY_TIMEOUT";
			break;
		}
		ssize_t n = send(server.shell, wire + sent, len - sent, 0);
		if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
			continue;
		if (n <= 0)
		{
			error = "CONNECTION_LOST";
			server.lost = true;
			break;
		}
		sent += n;
	}
	if (!error)
		error = receive_reply(c, !strcmp(command, "calc") ? arg : NULL, out, ret);
	if (!error)
	{
		*reply = out;
		return NULL;
	}
	free(out);
	if (strcmp(error, "PSP_ERROR"))
	{
		if (sent && sent < len)
			server.uncertain = true;
		if (sent)
			c->unknown = true;
		disconnect(&server.shell);
	}
	return error;
}

Error sync_shell(Call *c)
{
	c->phase = "connect";
	if (server.uncertain || server.lost)
		return "SESSION_UNCERTAIN";
	if (server.shell < 0)
		server.shell = connect_channel(0, c->deadline);
	if (server.shell < 0)
		return "BRIDGE_UNREACHABLE";
	unsigned nonce = random_word() & 0x7fffffff;
	if (!nonce)
		return "PROTOCOL_ERROR";
	char marker[11], *out = NULL;
	uint32_t ret;
	snprintf(marker, sizeof marker, "0x%08X", nonce);
	Error e = shell(c, "calc", marker, &out, &ret);
	free(out);
	return e;
}
