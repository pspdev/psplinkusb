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

### Shell snapshots for automation

Use `modstat UID`, `thstat UID` and `exstat INDEX` for line-oriented diagnostic records.
The existing `modinfo`, `thinfo` and `exprint` commands remain available for interactive use.
Use the index from `exlist` (0–7). Neither `exstat` nor `exprint INDEX` changes the selected context.

Each numeric field is eight hexadecimal digits. The records below are in wire order.

- `MOD1` carries UID, attributes, entry, GP, text address, text bytes, data bytes and BSS bytes.
- `THR1` carries UID, attributes, status, entry, stack address, stack bytes, initial priority,
  current priority, wait type, wait ID and the high and low words of the run clock.
- Both records are followed by `NAME` with the raw name encoded as hex or `-` for an empty name.
- `EX1` carries thread UID, EPC, cause, bad address, status, HI, LO, exception type and DRCNTL.
  Eight `GPR` rows of four words follow, in register order. Normal exceptions use cause and
  bad address. Debug exceptions use DRCNTL.
- Zero to sixteen `FRAME` rows carry module UID, text base, PC and SP. The first PC is the
  saved EPC. Caller PCs point at the call instruction (saved RA minus eight).

The stack walk is a best-effort diagnostic for fixed-size MIPS frames with a saved RA.
It checks the actual bounds of user partition 2, the thread stack and each module's text.
If the partition query fails, only the captured registers are returned. Optimized code,
leaf functions, corrupt stacks and unusual prologues can truncate or mislead the walk.
The captured registers are still available when no frame can be recovered.

`modstop`, `modunld` and `modstun` report kernel failures through the shell error response.
A failed stop aborts the combined operation. Applications must implement cooperative
shutdown before their code can safely be unloaded.

### Device status and bounded shell operations

`devstat` returns a `DEV1` row with model ID, CPU and bus MHz, external power,
battery present, charging, charge percent, millivolts and temperature in Celsius.
Negative signed values indicate unavailable readings. Firmware 6.60 and 6.61 use
different [export IDs](https://github.com/uofw/uofwinst/blob/master/SystemControl/nid_660_data.c)
from the legacy SDK. Runtime lookup checks those IDs first on these versions.
When the power service cannot supply battery temperature, PSPLink tries the
[Syscon battery API](https://github.com/uofw/uofw/blob/master/src/syscon/syscon.c).
Some controllers do not support this measurement. In that case the interactive
`power` command displays `unavailable` and the snapshot retains a negative sentinel.

`userop` accepts a single colon-separated argument. UIDs and offsets are eight
hex digits without a prefix. It rejects startup modules, privileged modules and
targets outside user RAM. The startup snapshot is taken even with `idleexit=0`.
These checks identify eligible modules by location and attributes. They cannot
establish who authored a module. Use a dedicated test console.

- `userop stop:01234567` requests a cooperative stop. `userop unload:01234567`
  requests unload after shutdown. Both reject active breakpoints in the module.
  Unload also checks for remaining threads and callbacks with entry points in
  the module. This cannot detect all references. Never unload code still in use.
- `userop set:01234567:00000040` sets a one-shot software breakpoint 64 bytes
  into the text section. Use `clear` with the same arguments to remove it early.
  `userop list:01234567` prints address, offset and flags for each breakpoint.
- `userop step:0` and `userop resume:0` target decimal exception slot 0.
  Single-step rejects destinations outside the current module. Inspect the
  context before resuming. A faulting instruction may immediately fault again.

`msio` uses Memory Stick paths relative to `ms0:/`. Example operations follow.
These commands access the actual filesystem and do not provide an undo operation.

- `msio list:00000000:PSP/TEST` lists up to 128 entries with hex-encoded names.
  The final record is `MORE` if truncated and `END` otherwise.
- `msio read:00000000:PSP/TEST/save.dat` reads up to 4096 bytes as hex from
  the given byte offset. The result ends with `END`.
- `msio write:00000000,0102:PSP/TEST/save.dat` creates a new file.
  A nonzero offset appends only at the current end. Each write accepts up to
  128 bytes. A failed operation may have written a partial file.
- Replace `list` with `mkdir`, `remove` or `rmdir` to create one directory,
  delete one file or remove one empty directory respectively.

### Testing a cooperative homebrew

Build the standalone probe with `make -C tests/psp`. It exports `module_stop` and runs
a worker that calls `probe_tick` every 100 ms. Run
`psp-nm -n -S --defined-only tests/psp/lifecycle.elf` to find the text offset of `probe_checkpoint`.
On a dedicated test setup load `lifecycle.prx`, check for `LifecycleProbe` in
`modlist` and `ProbeWorker` in `thlist`. Optionally set a one-shot breakpoint on
`probe_checkpoint` inside `probe_tick`, after its return address has been saved.
Check for frames in `probe_tick` and its caller `run` using `exstat`, then resume. Stop the module, verify
the worker is gone, unload it and verify the module disappears. Load it again and
check that PSPLink stayed connected throughout. Always use the current UID.
