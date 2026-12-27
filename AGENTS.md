# PiMCX: Media Center Extender for Windows CE 7 on the Raspberry Pi

## What this project is
A native C/C++ application that makes a Raspberry Pi running the CEonPi BSP (Windows Embedded
Compact 7) work as a Windows Media Center Extender: pair with a Windows 7 PC, show the Media Center
UI, take input from an MCE remote, and play video and audio with VideoCore hardware decode.

It is a separate project from the BSP (`Y:\CEonPi`) and must not need changes to it. It uses the BSP
only through the driver interfaces copied into `bsp/`. If a driver or header needs a fix, make it
in CEonPi, test it there, then sync it over.

Milestones and open questions: `docs/plan.md`. Verified protocol facts: `docs/protocol.md`.

## Layout
- `core/`: portable code: discovery, pairing, RDP, virtual channels, RTSP/RTP, depacketizing, UI
  scene. No CE-only or Pi-only calls; everything it needs from the system goes through a small
  interface that `platform/` implements.
- `app/`: the device application `pimcx.exe`: pairing, session, playback, input (`app/README.md`).
- `platform/ce/`: device code it uses: DirectShow graph, `vcmmal` decode, `vc4disp` video overlay and ARGB UI plane,
  waveOut, remote and keyboard input.
- `platform/shared/`: Winsock code that is the same on the device and the desktop.
- `platform/win32/`: desktop test harness for `core/`, run on the host PC against a real Media Center
  or recorded data.
- `pcsetup/`: `PiMCXSetup.exe` for the Media Center PC (C#, .NET 3.5, VS2008): makes the device identity on the SD card and
  makes the PC accept it.
- `os/`: the OS design of the PiMCX image, which starts `pimcx.exe` instead of a desktop (`os/README.md`).
- `bsp/`: copies from CEonPi (MPL 2.0; `mmalwire.h` carries Broadcom's BSD licence). **Never edit
  here**; run `tools\sync-bsp.ps1`. `bsp/VERSION.txt` names the CEonPi commit.
- `tests/`: small sanitised test data and tests.

## Toolchains
- Device: Visual Studio 2008 (in the CEonPi build VM), Smart Device projects against the SDK
  `RaspiCE_Pi2`, exported from the RaspiCE OS design's `raspi2 ARMV7 Release` configuration. Visual
  Studio labels it "ARMv4I"; that is only its name for ARM device platforms. No Pi 1 (ARMV6) SDK yet.
- Desktop: Visual Studio 2019 on the host PC. `tests\run.bat` builds and runs the tests.
- `core/` must compile with both. So no C99 in `.c` files (declarations at the start of a block) and
  no C++11 (`auto`, lambdas, `nullptr`, range `for`, `<stdint.h>`).
- VS2008: a file must include a C header (`<stdlib.h>`, `<windows.h>`) before the first C++ header (`<string>`,
  `<algorithm>`). Otherwise the SDK's `stdlib.h` fails at line 146 (`_malloca`: undeclared identifier).
  `tools/build.py` does not show this error: it uses only the SDK's headers.
- The coding agent can build and run the desktop side on the host, and builds and tries the device application with
  `python tools\build.py --run` (CE 7 compiler from `Z:`, SDK export from the RaspiCE OS design, CEonPi's bench tools).
  Traps of its C++ library: `app/README.md`. It cannot replace a test by the user.

## Rules
- Never commit private keys, certificates with keys, credentials, or raw captures (they can contain
  account data, host names and addresses). `.gitignore` covers the usual file types; it is
  not a substitute for looking.
- **SoftSled2 has no licence file**, so it is a behaviour reference only: do not copy or translate its
  code. Write from the Microsoft open specifications and our own captures. Check the
  licence of any other code before using it, and record it.
- Never claim behaviour that was not verified. State assumptions and say how to test them.
- Commit only tested code, and only when the user asks.
- `docs/` describes the current state, not a development log. Progress goes in `docs/plan.md`.
- Source and build files are plain ASCII with CRLF line endings (`.gitattributes`).
