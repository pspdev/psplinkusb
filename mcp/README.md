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

With a PSPSDK installation, the defaults use `psp-config`. Otherwise pass `PSPSDK_CTRL_DIR=/absolute/pspsdk/src/ctrl` for the controller constants or `WITH_JOY=0` to omit input support. The optional targets in Makefile.clients are `mcp`, `check-mcp`, `install-mcp`, `clean-mcp` and `mcp-source`. The latter stages sources under release/pc for a standalone `make -C release/pc/mcp check`. Regular PSP and client builds remain independent.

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

See [tools.json](tools.json) for the argument schemas. Launch IDs are populated at startup. No tool accepts arbitrary shell commands, controller masks, host paths or TCP destinations. Discovery opens no device sockets. The base port defaults to 10000. `--timeout-ms` defaults to 5000 and `--capture-timeout-ms` to 15000 for capture and launch. Specify each option once.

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
