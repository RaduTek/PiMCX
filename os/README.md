# os: the PiMCX image

A Windows CE 7 OS design for CEonPi's BSPs `raspi2` (Pi 3) and `raspi1` (Pi 1) that starts `pimcx.exe` instead of a desktop. It has no Explorer, Internet
Explorer, .NET or sample programs: only Remote Desktop, DirectShow with the decoders, network, USB keyboard and Ethernet, the
infrared receiver, OpenGL ES, audio and the SD card as the root file system. The BSPs are used unchanged from `CEonPi`.

| Configuration | |
|---|---|
| `raspi2 ARMV7 Release`, `raspi1 ARMV6 Release` | For use. No test agent |
| `raspi2 ARMV7 Test`, `raspi1 ARMV6 Test` | The same with CEonPi's test agent, for the bench |
| `raspi2 ARMV7 Checked`, `raspi1 ARMV6 Checked` | With debug checks, also in the app, and the test agent |

All write the boot log to the serial port (GPIO14).

## Build
CEonPi has to be set up in the VM first (its `AGENTS.md`). In Visual Studio 2008 with Platform Builder: open `PiMCX.sln`, choose the
configuration, Build Solution. It builds `pcsetup` first, then the OS with the app.

Or from the host PC, with CEonPi's build worker (`docs/automation.md` there, "Other OS designs"):

    python ..\CEonPi\utils\vmbuild.py full raspi2 Test --design PiMCX            after a change of the design
    python ..\CEonPi\utils\vmbuild.py bsp raspi2 Test --design PiMCX             after a change of the app
    python ..\CEonPi\utils\vmbuild.py makeimg raspi2 Test --design PiMCX         after a change of these files
    python ..\CEonPi\utils\bench.py test raspi2 Test --design PiMCX

The image takes `PiMCXSetup.exe` from `pcsetup\bin\Release`.
For daily work on the app, `tools\build.py --run` is faster: it starts the new program from `\Temp`. That program does not get into
the image.

### The app as a subproject
`mcxapp.pbpxml` in the root of the repository, with `dirs`, is a subproject of the OS design. Each configuration compiles the app for
its processor, with CE's own headers and libraries.
- `core`, `platform\shared` and `platform\ce` become libraries; `app` links them into `pimcx.exe`. CE's build takes sources only from
  the folder of the `sources` file and the one above it.
- `sources.cmn` has the settings for all of them. A change of it compiles nothing again: delete the
  folders `core\obj`, `platform\shared\obj`, `platform\ce\obj` and `app\obj`.
- `Release` and `Test` share the compiled files (`obj\<processor>\retail`), and CE's build copies a program only when it links it.
  So `files\fetch.bat` puts it into the release folder.
- With an error in the app, Platform Builder still makes an image, without the program or with the last one that could be built. Look at
  the errors; `vmbuild.py` reports the build as failed.
- Threads get their stack size from `LDEFSTACK` in `app\sources`; without it, it would be 64 KB.

## Install
1. Copy the contents of `PiMCX\RelDir\<configuration>\sdcard` to an empty FAT32 card.
2. Put it into the Media Center PC and start `PiMCXSetup.exe` from it (`pcsetup/README.md`).
3. Put it into the Pi.

A start takes about 30 s from power on to Media Center's menu.

To update, replace `kernel7.img` (Pi 3) or `kernel.img` (Pi 1). The registry is on the card, too: delete `\Windows\Registry` there if the new image changes it.
`\PiMCX` holds the identity, the pairing, the settings and the log; keep it. It contains a private key and a password.

## How it works
- `OSDesign.reg` starts `pimcx.exe` from `HKLM\init`. The program is in the image, in `\Windows`; then it keeps its files in `\PiMCX`
  (`ExePath`).
- Platform Builder copies only `OSDesign.*` to the release folder. The design's `PreMakeImage` custom build action (in
  `PiMCX.pbxml`) calls `files\fetch.bat`, which fetches the two programs and the boot picture. Files put into the release folder
  or `Wince700\...\oak` earlier do not survive a clean build.
- `postWINCE.bat` sets `BSP_NOTOUCH`. Without a touch driver `tchproxy.dll` must not be in the image: GWES waits for it, and nothing
  after it starts (the boot picture stays).
- `SYSGEN_PM`, the full power manager, is there for restart and power off.
- `files\splash.bmp` (24 bits per pixel, on black) takes the place of the BSP's `splash_logo.24.bmp` in the release folder.
  `uipreview -splash` makes it: at 1920 x 1080 the logo is where the app's start screen has it. `postWINCE.bat` sets the BSP's
  `BSP_NOSPLASHBAR`, which leaves the loading bar out.
- Pi 1: `postWINCE.bat` sets `BSP_GPUMEM=112` (MB for the VideoCore), and `OSDesign.reg` the `KeepMemory` of `vchiq.dll`; see
  "Memory on a Pi 1" in `app/README.md`.
- `OSDesign.dat` puts `PiMCXSetup.exe` on the card: the BSP's `mksdcard.ps1` copies the files listed there.
- `design.conf` tells the bench when the image is up.
