#ifndef USBHOSTFS_SESSION_H
#define USBHOSTFS_SESSION_H

#include <string.h>
#include "usbhostfs.h"

/* PC handles are indices in 256-entry tables. Keep the generation local to
 * the PSP so even a legacy server sees only its original descriptor. */
#define HOSTFS_HANDLE_BITS 8
#define HOSTFS_HANDLE_LIMIT (1u << HOSTFS_HANDLE_BITS)
#define HOSTFS_LAST_SESSION (INT32_MAX >> HOSTFS_HANDLE_BITS)

static inline int hostfs_tag_handle(unsigned int session, int handle)
{
	if(handle < 0)
		return handle;
	if(!session || session > HOSTFS_LAST_SESSION || handle >= HOSTFS_HANDLE_LIMIT)
		return -1;
	return (session << HOSTFS_HANDLE_BITS) | handle;
}

/* Called under the bus semaphore before sending any part of the command.
 * All handle-based commands put fid/did immediately after HostFsCmd. */
static inline int hostfs_prepare_command(unsigned int session, struct HostFsCmd *cmd)
{
	uint32_t handle;
	switch(cmd->command)
	{
		case HOSTFS_CMD_READ:
		case HOSTFS_CMD_WRITE:
		case HOSTFS_CMD_CLOSE:
		case HOSTFS_CMD_LSEEK:
		case HOSTFS_CMD_IOCTL:
		case HOSTFS_CMD_DREAD:
		case HOSTFS_CMD_DCLOSE:
			memcpy(&handle, cmd + 1, sizeof(handle));
			if(!session || (handle >> HOSTFS_HANDLE_BITS) != session)
				return 0;
			handle &= HOSTFS_HANDLE_LIMIT - 1;
			memcpy(cmd + 1, &handle, sizeof(handle));
			break;
	}
	return 1;
}
#endif
