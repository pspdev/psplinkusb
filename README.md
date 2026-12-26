# Introduction

PSPLINK allows you to start and debug homebrew for the Playstation Portable through USB. This can speed up development and make finding out what is causing a crash or bug easier. This page explains how to set it up and use it.

# Usage

The usage of psplinkusb was migrated, check it out [here](https://pspdev.github.io/debugging.html).

## Restarting usbhostfs_pc

Update both `usbhostfs.prx` on the PSP and `usbhostfs_pc` on the computer to
restart the host without unplugging the cable. Each restart begins a new
session. Reopen files and directories on `host0:` after reconnecting.
An interrupted transfer may leave a partial file.

Older drivers still use the original USB attach handshake. If the host
cannot reconnect with an older driver, unplug and reconnect the cable.

## Full manual

If you need any additional information, check out the [complete online manual](psplink_manual.pdf).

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

# License

 - (c) TyRaNiD 2005-2007
 - (c) Julian T 2005/2006
 - (c) Rasmus B 2006
 - (c) John_K 2005
 - (c) pspdev 2010-2020

PSPLINK is licensed under the BSD license, see [LICENSE](LICENSE) file for details.
