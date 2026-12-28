# PSPLink MCP server

`psplink-mcp` is an optional C11 stdio host tool for a **dedicated, trusted** PSPLink setup. The developer runs `usbhostfs_pc` and controls its lifetime. The server connects to its existing loopback TCP ports on demand. No PSP firmware changes, scripting runtime, readline, libusb linkage or network-facing MCP listener are required.

**Close pspsh and competing RemoteJoy and log clients before making device calls.** Each new client replaces the previous connection on that bridge channel. A TCP probe can itself cause a takeover. Use one client process per bridge. Do not attach during a long idle test. Only use a trusted network and a dedicated HostFS directory. The bridge and homebrew can access files independently of this tool.

## Build and test

Install the host development packages for Jansson 2.11 or later and libpng 1.6 with simplified read/write support. The Makefile uses `pkg-config` to locate both libraries. Only the optional MCP tool needs these packages.

| Host | Install |
| --- | --- |
| macOS | `brew install pkgconf jansson libpng` |
| Debian / Ubuntu | `sudo apt install pkg-config libjansson-dev libpng-dev` |
| Fedora | `sudo dnf install pkgconf-pkg-config jansson-devel libpng-devel` |
| Alpine | `apk add pkgconf jansson-dev libpng-dev` |
| Cygwin | Select `pkg-config`, `libjansson-devel` and `libpng-devel` in setup |

Run `pkg-config --modversion jansson libpng` to verify detection. For a nonstandard installation, add the host library directory containing the .pc files to `PKG_CONFIG_PATH`. When copying the executable to another machine, install the corresponding runtime libraries there too.

From the repository root with a POSIX host C compiler, make, awk and od, run

```sh
make -C mcp check
make -C mcp install PREFIX=/absolute/toolchain
```

With a PSPSDK installation, the defaults use `psp-config`. Otherwise pass `PSPSDK_CTRL_DIR=/absolute/pspsdk/src/ctrl` for the controller constants or `WITH_JOY=0` to omit input and video support. The optional targets in Makefile.clients are `mcp`, `check-mcp`, `install-mcp`, `clean-mcp` and `mcp-source`. The latter stages sources under release/pc for a standalone `make -C release/pc/mcp check`. Regular PSP and client builds remain independent.

`check` launches the executable over pipes against ephemeral loopback listeners. It validates protocol responses, malformed requests, framing, stale replies, launch outcomes, log cursors, capture errors, every decoded RGB pixel and, with input enabled, timing and release during cancellation, SIGTERM and EOF. It never uses the operator’s bridge. Run `MCP_SOAK=1 make -C mcp check` with controller support for 100 press and capture iterations.

## Connect a client

Launch PSPLink on the PSP. Start a single bridge in a terminal, for example `usbhostfs_pc -b 12000 /absolute/test-root`. For input, first load the matching `remotejoy.prx` from your installation and a test application with `pspsh -p 12000`. Close pspsh before connecting the client. Do not unload active controller hooks. A loaded RemoteJoy module can suppress the idle HOME shortcut.

Configure an MCP client with the executable and arguments. Adjust the configuration format to your client. This example enables diagnostics, screenshots and controller input.

```json
{
  "mcpServers": {
    "psplink": {
      "command": "/absolute/toolchain/bin/psplink-mcp",
      "args": ["--stdio", "--base-port", "12000", "--host-root", "/absolute/test-root", "--enable-input"]
    }
  }
}
```

Use a client timeout of at least 30 seconds with default settings. Use interactive client approval for state-changing calls, especially launch and reset. The server cannot enforce a client's approval UI. All PSP strings, screenshots and log contents are untrusted application data.

## Tool reference

| Enable with | Tools | Behavior |
| --- | --- | --- |
| Default | `psp_status`, `psp_info` | Live shell version and firmware version |
| Default | `psp_memory_info` | User memory size, total free bytes and largest contiguous free block |
| Default | `psp_list_modules`, `psp_list_threads`, `psp_get_exceptions` | Structured IDs and names, partial list indicators, exception contexts |
| `--host-root DIR` | `psp_screenshot` | Verify a marker through host0, write a private temporary BMP and return a 480×272 PNG image |
| `--enable-input` | `psp_press`, `psp_analog`, `psp_release` | Timed buttons or analog axes, plus emergency release of all injected controls |
| `--enable-input` | `psp_sequence` | Up to 16 press, analog or wait steps, 15 seconds total |
| `--enable-logs` | `psp_get_logs`, `psp_wait_for_output` | Read stdout or stderr, wait for a literal, continue with an explicit cursor |
| `--launch-manifest FILE` and `--host-root DIR` | `psp_launch` | Start one configured PRX by ID |
| `--allow-reset` | `psp_reset` | Request a PSPLink reset. This disrupts the running application |
| Default | `psp_module_info`, `psp_thread_info`, `psp_exception_info` | UID details, indexed registers and best-effort stack frames |
| Default | `psp_device_info`, `psp_monitor_memory` | Power, model, clocks and timed memory samples |
| `--allow-module-control` | `psp_stop_module`, `psp_unload_module` | Cooperative user module control by UID |
| `--allow-debug` | `psp_list_breakpoints`, `psp_set_breakpoint`, `psp_clear_breakpoint`, `psp_step`, `psp_resume` | Module-relative traps and indexed execution control |
| `--ms-root ms0:/DIR` | `psp_list_files`, `psp_read_file` | Bounded directory and file reads |
| `--ms-root ms0:/DIR --allow-ms-write` | `psp_write_file`, `psp_make_directory`, `psp_remove_file`, `psp_remove_directory` | Create, append and non-recursive removal |
| `--video-dir DIR` | `psp_capture_video` | Record a bounded video clip to the host |

See [tools.json](tools.json) for the argument schemas. Launch IDs are populated at startup. No tool accepts arbitrary shell commands, controller masks, host paths or TCP destinations. Discovery opens no device sockets. The base port defaults to 10000. `--timeout-ms` defaults to 5000 and `--capture-timeout-ms` to 15000 for capture and launch. Specify each option once.

### Diagnostics and memory sampling

Install a matching PSPLink build with `modstat`, `thstat`, `exstat`, `devstat`, `userop` and
`msio` for the extended tools. Older shells can reject these commands. Discovery reflects
startup options and does not probe the console. The original tools still work independently.

Use UIDs returned by the module or thread lists, for example `{"uid":"0x01234567"}`.
`psp_device_info` returns the raw model ID, CPU and bus MHz, power state, battery
percentage, millivolts and temperature. Unavailable readings are null. To track
fragmentation, call `psp_monitor_memory` with `{"samples":10,"interval_ms":500}`.
The server samples partition 2 and reports elapsed milliseconds per sample. The maximum
is 32 samples spanning 15 seconds. The call occupies the device slot and can be cancelled.

### Crash inspection and symbols

Call `psp_get_exceptions`, then `psp_exception_info` with an index such as `{"index":0}`.
This reads the indexed context without changing the selected thread. The response includes
32 named integer registers, EPC, HI, LO, status, the applicable exception fields and up to
16 best-effort stack frames. The first PC is the saved EPC. Frames may be absent or
incomplete for optimized code, kernel addresses, unsupported prologues or damaged stacks.

For function names, generate a map from the matching unstripped, zero-based PRX ELF.

```sh
psp-nm -n -S --defined-only counter.elf > /absolute/private/counter.nm
chmod 600 /absolute/private/counter.nm
```

Add the map to the launch manifest and restart the server after rebuilding.

```json
{"builds":[{"id":"counter","path":"counter.prx","symbols":"/absolute/private/counter.nm"}]}
```

Maps are read at startup (1 MiB and 16,384 sized text symbols per build). Use a regular
file owned by the operator without group or other write permission. After launch,
`tracked:true` means the module UID and text base were recorded for symbol matching.
A successful launch with `tracked:false` must not be repeated just to obtain symbols.
Unmatched addresses remain numeric. Shell disconnect, reset or unloading invalidates
the corresponding associations. Maps are optional and do not authorize module control.

### Module control and breakpoints

`--allow-module-control` enables cooperative stop and unload by UID even for homebrew
launched outside MCP. Check `psp_module_info` immediately before targeting a module.
Clear breakpoints, request `psp_stop_module`, confirm shutdown, then request
`psp_unload_module` with the same UID. Check the module list and free memory before
relaunching. A PRX needs to implement clean shutdown and release its threads and callbacks.
There is no forced kill. A failed operation may require manual recovery.

`--allow-debug` independently enables one-shot software breakpoints. For example,
call `psp_set_breakpoint` with `{"uid":"0x01234567","offset":64}`. The offset is
in bytes from the module text base and must be word-aligned. Use the same arguments
to clear it before it fires. List breakpoints by UID. After a hit inspect the exception,
then pass its index to `psp_step` or `psp_resume`. Refresh the exception list after each
step. Stepping outside the module is rejected. Resuming a fault may fault again.

These controls exclude privileged and startup modules. User mode does not establish
provenance. Use a dedicated test device and require client confirmation for mutations.
Do not automatically retry changes after a timeout or transport error.

### Memory Stick workspace

`--ms-root ms0:/PSP/TEST` exposes an existing dedicated directory for reads. Supply
`--allow-ms-write` as well for mutations. Directory and file arguments are relative
to that directory. Components support ASCII letters, digits, spaces, dots, underscores
and hyphens. Traversal, absolute paths and device prefixes are rejected.

- List the root with `psp_list_files` and `{}`. A listing is capped at 128 entries.
- Read `{"path":"save.dat","offset":0}` with `psp_read_file`. Each result returns
  up to 4096 bytes as hex. Continue at `nextOffset` until `eof`.
- Create a file with `psp_write_file` and `{"path":"new.dat","hex":"00FF"}`.
  Each request accepts up to 4096 bytes, transmitted in chunks of 128 bytes.
  A nonzero offset appends only at the current end. Inspect the file after any
  failure or cancellation because earlier chunks can remain on disk.
- Use `{"path":"subdir"}` for directory creation or empty-directory removal.
  File deletion is permanent. There is no recursive deletion or flash access.

### RemoteJoy video

With RemoteJoy loaded, configure `--video-dir /absolute/private/captures` and call
`psp_capture_video` with `{"frames":50}`. This does not require input injection permission.
The server records 1–150 consecutive frames from the RemoteJoy screen channel to a
new private host file and returns its path, frame count and elapsed time. The file
is silent YUV4MPEG2, 240×136, 4:4:4, with nominal playback at 10 fps (about 14 MiB
maximum). Actual timing depends on the application's display updates. Use
`ffplay -f yuv4mpegpipe /path/from/result` to view it. A static application may
time out. The server requests screen shutdown on completion or cancellation and
discards incomplete files. RemoteJoy has no delivery acknowledgement. Use a dedicated
device because the PSP plugin installs display hooks that can persist until reset.

### Checking memory before launch

Call `psp_memory_info` with no arguments. It reads PSPLink's `meminfo 2` and returns `partitionId` (2), `sizeBytes`, `totalFreeBytes` and `maxFreeBlockBytes`. Check the largest block before starting another application. Fragmentation can prevent a single allocation even when total free memory looks sufficient. The PRX, its stack and its heap all need space. A snapshot cannot guarantee that startup will succeed.

The counter requests a 256 KiB heap so it leaves room for another PRX. With the default automatic heap, the first application can reserve nearly all user memory. A second application may then exit during startup and trigger PSPLink's `resetonexit` behavior even after `ld` reported a UID.

### First visual test

Build the included PSP sample with `make -C mcp/tests/psp` using a PSP toolchain. Place `counter.prx` in the test root and run `ld host0:/counter.prx` after loading RemoteJoy in pspsh. Close pspsh. In the MCP client call status, info, module list, thread list and exceptions. Confirm RemoteJoy and McpCounter are listed. Capture the initial screen, then call `psp_press` with `{"buttons":["cross"],"duration_ms":150}` and capture again. Verify the count advanced exactly once, the background changed and the screen shows RELEASED. If the screen has not refreshed, take another screenshot before deciding whether to repeat input.

For analog and combinations use `psp_sequence` with

```json
{"steps":[{"kind":"analog","x":255,"y":128},{"kind":"wait","duration_ms":300},{"kind":"press","buttons":["up","cross"]}]}
```

Durations default to 120 ms for activations and range from 1 to 10000 ms. Wait steps require a duration. Axes range from 0 to 255 with neutral 128. HOME and system buttons are excluded. Check that the analog indicator latched. Cancel a long hold and verify release on screen. RemoteJoy has no delivery acknowledgement. Successful submission reports `delivery: "unconfirmed"`. Power loss, SIGKILL and transport failures can prevent cleanup. If release is uncertain, close the client, verify exclusive access and run `joy release` in pspsh.

### Launch and reset

Create a private manifest outside the HostFS tree, owned by the operator and without group or other write permission. Supply its absolute path. Example

```json
{"builds":[{"id":"counter","path":"samples/counter.prx"}]}
```

The example requires a nonempty regular file at `samples/counter.prx` relative to the configured root. Call `psp_launch` with `{"id":"counter"}`. Use up to 64 unique IDs of 1–48 ASCII letters, digits, underscores or hyphens. Paths support ASCII letters, digits, dot, underscore, hyphen and slash. Absolute paths, dot components, symlinks and hard-linked builds are rejected. Keep the directory trusted and unchanged during use. The allowlist authorizes paths, and the bridge independently opens them. It does not authenticate file contents or sandbox executable code.

A pending load can still start. Never automatically repeat a launch or reset after a timeout or lost session. Check device state separately. Reset closes device sockets and invalidates cursors. A lost connection can require restarting the MCP process after checking the PSP and bridge.

### Logs

Start with `psp_get_logs` and `{"stream":"stdout"}` before triggering output. Each channel starts collecting on first access and retains 64 KiB. Pass the returned `nextCursor` as `cursor` to continue. Without a cursor the reader starts at the beginning of the retained history, reporting overwritten bytes. Read up to 8192 bytes using `maxBytes`. For `psp_wait_for_output` use `{"stream":"stderr","literal":"ready","timeout_ms":2000}` and optionally a cursor. The literal is limited to 128 bytes and the wait to 10 seconds. A timeout returns `matched:false`. No logs are written to disk. A request occupies the single device slot while waiting.

## Transport and recovery

The server handles [2026-07-28 discovery](https://modelcontextprotocol.io/specification/2026-07-28) and [2025-11-25 initialization](https://modelcontextprotocol.io/specification/2025-11-25/basic/lifecycle). Send one UTF-8 JSON-RPC object per line, up to 64 KiB. Use string IDs or signed 64-bit integer IDs. Responses include text and structured data, plus image content for captures. Inspect `isError` and `structuredContent.error`. Overlapping device calls return DEVICE_BUSY. Cancellation uses `notifications/cancelled` with the original request ID. Close stdin to stop.

The shell channel uses a fresh internal calc literal before each transaction to distinguish a responsive PSP from stale prompt records. A silent USB connection can still accept TCP writes. The marker cannot authenticate a bridge or protect against concurrent clients. After SESSION_UNCERTAIN, close the client and confirm a clean PSPLink session before reconnecting. A partially sent shell command may require restarting PSPLink. No automatic reconnect loop, keepalive, launch retry or bridge management runs in the background.
