# Introduction

PSPLINK allows you to start and debug homebrew for the Playstation Portable through USB. This can speed up development and make finding out what is causing a crash or bug easier. This page explains how to set it up and use it.

# Usage

The usage of psplinkusb was migrated, check it out [here](https://pspdev.github.io/debugging.html).

## Optional MCP host tool

[psplink-mcp](mcp/README.md) connects a local MCP client to an existing USB bridge.
Build it separately with `make -C mcp`. Close competing clients before device calls.

## Exiting PSPLink from the PSP

Press **HOME** once while PSPLink is idle to return directly to the XMB.
This works without a USB host. Set `idleexit=0` in `psplink.ini`
and restart PSPLink to disable the shortcut.

PSPLink records its startup modules before processing `modload.ini`.
The shortcut requires that same set of modules and no active shell command
or pending load/start. While any extra module is loaded, including RemoteJoy,
PSPLink leaves HOME to the module. If HOME was held during startup or unload,
release it and press it again. You can also exit with `pspsh -e "exit"`.

## Restarting usbhostfs_pc

Update both `usbhostfs.prx` on the PSP and `usbhostfs_pc` on the computer to
restart the host without unplugging the cable. Each restart begins a new
session. Reopen files and directories on `host0:` after reconnecting.
An interrupted transfer may leave a partial file.

Older drivers still use the original USB attach handshake. If the host
cannot reconnect with an older driver, unplug and reconnect the cable.

## Full manual

If you need any additional information, check out the [complete online manual](psplink_manual.pdf).

## Running commands with a timeout

```sh
pspsh --timeout 5000 -e "thlist"
pspsh -t 15000 -e "scrshot host0:/screen.bmp"
```

The timeout is in milliseconds per shell reply, including the initial
`cd .` and each remote command in a script. It defaults to 0 (unlimited).
It starts after sending a command. It does not cover connection setup,
local commands such as `joy`, or time spent waiting for keyboard input.

| Exit code | Meaning |
| --- | --- |
| 0 | Command completed successfully or the client was asked to exit |
| 1 | Invalid arguments, a script error or a command failure |
| 2 | Shell connection or transport error |
| 124 | Timed out waiting for a shell reply |

A timeout or disconnect stops the client. The PSP may still have executed
the command. Check the device state before repeating an operation.

## Scripted controller input

Load `remotejoy.prx` once per PSPLink session. Adjust the path to your installation.

```sh
pspsh -e "ld ms0:/PSP/GAME/psplinkusb/remotejoy.prx"
pspsh -e "joy press up+cross 300"
pspsh -e "joy analog 255 128 500"
pspsh -e "joy release"
```

The same commands work in interactive sessions and scripts. Durations range
from 1 to 10000 ms and default to 120 ms. Each axis ranges from 0 to 255,
with 128 at the center. Use one client at a time on the RemoteJoy channel.

The bridge does not acknowledge delivery to the PSP. If a connection drops
or the client is killed, reconnect and run `joy release` to clear injected
input. Use `reset` to restart PSPLink before changing the module. Unloading
RemoteJoy while its controller hooks are active can crash the PSP.

## Saving screenshots

Run `pspsh -e "scrshot host0:/screen.bmp"` to save a BMP on the host.
Check the command status before using the image. A failed write can leave
a partial file.

# Building from source

Requirement: [PSPSDK](https://github.com/pspdev/pspsdk)

Get it using git:

```bash
git clone https://github.com/pspdev/psplinkusb.git && cd psplinkusb
```

Build it:

```bash
make all
```

## Native client builds

`pspsh` and the RemoteJoy clients use the controller header from the installed
PSPSDK (located with `psp-config`). To build only the host clients without a PSP
toolchain, use an existing PSPSDK source checkout instead:

```bash
git clone https://github.com/pspdev/pspsdk.git ../pspsdk
make -f Makefile.clients PSPSDK_CTRL_DIR="$(cd ../pspsdk/src/ctrl && pwd)"
```

Only `pspctrl.h` is needed from that checkout; PSPSDK does not need to be built.
The standalone `usbhostfs_pc` build does not require the controller header.

# License

 - (c) TyRaNiD 2005-2007
 - (c) Julian T 2005/2006
 - (c) Rasmus B 2006
 - (c) John_K 2005
 - (c) pspdev 2010-2020

PSPLINK is licensed under the BSD license, see [LICENSE](LICENSE) file for details.
