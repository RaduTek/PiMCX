# os: the PiMCX image

A Windows CE 7 OS design for CEonPi's BSP `raspi2` (Pi 3) that starts `pimcx.exe` instead of a desktop. It has no Explorer, Internet
Explorer, .NET or sample programs: only Remote Desktop, DirectShow with the decoders, network, USB keyboard and Ethernet, the
infrared receiver, OpenGL ES, audio and the SD card as the root file system. The BSP is used unchanged from `CEonPi`.

| Configuration | |
|---|---|
| `raspi2 ARMV7 Release` | For use. No test agent |
| `raspi2 ARMV7 Test` | The same with CEonPi's test agent, for the bench |
| `raspi2 ARMV7 Checked` | With debug checks and the test agent |

All three write the boot log to the serial port (GPIO14).

## Build
CEonPi has to be set up in the VM first (its `AGENTS.md`). In Visual Studio 2008 with Platform Builder: open `PiMCX.sln`, choose the
configuration, Build Solution. It builds the app (`app\mcxapp.vcproj`) and `pcsetup` first. The app's project must not be called
`pimcx`: Visual Studio then does not load it together with the OS design.

Or from the host PC, with CEonPi's build worker (`docs/automation.md` there, "Other OS designs"):

    python tools\build.py                                                        the app
    python ..\CEonPi\utils\vmbuild.py full raspi2 Test --design PiMCX            after a change of the design
    python ..\CEonPi\utils\vmbuild.py makeimg raspi2 Test --design PiMCX         after a change of the app or these files
    python ..\CEonPi\utils\bench.py test raspi2 Test --design PiMCX

The image takes the app that was built last, in either way (`PiMCX\bin`), and `PiMCXSetup.exe` from `pcsetup\bin\Release`.
For daily work on the app, `tools\build.py --run` is faster: it starts the new program from `\Temp`.

## Install
1. Copy the contents of `PiMCX\RelDir\<configuration>\sdcard` to an empty FAT32 card.
2. Put it into the Media Center PC and start `PiMCXSetup.exe` from it (`pcsetup/README.md`).
3. Put it into the Pi.

A start takes about 30 s from power on to Media Center's menu.

To update, replace `kernel7.img`. The registry is on the card, too: delete `\Windows\Registry` there if the new image changes it.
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
- `OSDesign.dat` puts `PiMCXSetup.exe` on the card: the BSP's `mksdcard.ps1` copies the files listed there.
- `design.conf` tells the bench when the image is up.
