# m1rdp

A Media Center session through CE's own RDP control (`mstscax.dll`). It showed for M1 that the control can
hold a session, and is now the M3 test: `core/session` answers the control channels and asks for remote
rendering, `core/splash` follows the scene data that Media Center then sends.

Nothing is drawn from the scene data yet (that is M4), so **the picture stays empty**; keyboard and mouse may
still work blindly. Playback is refused with an error until M6.

## Build
Open `m1rdp.sln` in Visual Studio 2008 with the `RaspiCE_Pi2` SDK installed and build **Release**.

## Run
1. Put `m1rdp.exe` in the folder of `m2pair.exe` on the device. `m2pair` writes `m1rdp.ini` and starts it.
   Or fill in `m1rdp.ini.example` by hand. The file holds a password: delete it from the card after testing.
2. Leave it for a minute, press some arrow keys, then close its window.
3. Copy `m1rdp.log` and `m1rdp.splash` back.

`m1rdp.splash` is a recording of the scene data (64 MB at most). It holds everything Media Center showed,
names and pictures from the library included: keep it private. On the desktop,
`platform\win32\splashdump` prints what it contains.

## Reading the log
| Line | Meaning |
|---|---|
| `*** OnConnected` | The RDP connection works |
| `*** ShellIsActive` | Media Center's shell has started |
| `*** first data on splash` | Media Center accepted `RUI` and starts remote rendering |
| `splash: handshake complete` | It accepted our handshake |
| `splash: class ...`, `splash: first ...` | Classes it uses; first message of each kind |
| `unknown call` | A call that `core/session` does not know, with its arguments |
| `connected for N s` | Every 5 s, with the amount of scene data |
| `*** ShellDisconnect` | Media Center is ending the session; the reasons are listed in MS-DSMN 2.2.1.1 |
| `M3 scene data: YES` | In the summary at the end: the M3 pass criterion |

`m1rdp.ini.example` explains the settings. The log never contains the password, but it does contain the
host address and user name.
