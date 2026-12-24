# m1rdp

M1 test: can CE's own RDP control (`mstscax.dll`) hold a Media Center session? It connects to the PC,
opens the four extender channels and logs all traffic to its window and to `m1rdp.log`.

It answers service creation, the session service and the capability queries; every other call gets
"unknown function". By default it advertises GDI rendering, so Media Center should draw its UI through
RDP. PiMCX itself will use remote rendering (`RUI`) instead.

## Build
Open `m1rdp.sln` in Visual Studio 2008 with the `RaspiCE_Pi2` SDK installed and build **Release**.

## Run
1. The PC must already be paired. `m2pair` writes a complete `m1rdp.ini`. Without it, the credentials come from SoftSled2's `Config.xml` (next to
   `SoftSled.exe`): `RdpLoginHost`, `RdpLoginUserName`, `RdpLoginPassword`.
2. Copy `m1rdp.ini.example` to `m1rdp.ini` next to `m1rdp.exe` on the device and fill them in. In
   `Config.xml`, `&amp;` stands for `&`, `&lt;` for `<` and `&gt;` for `>`. The file holds a password:
   delete it from the card after testing.
3. Close SoftSled2: it uses the same account.
4. Run `m1rdp.exe`, leave it for two minutes, then close its window.

## Reading the log
| Line | Meaning |
|---|---|
| `*** OnConnected` | The RDP connection works |
| `*** first data on devcaps` | Receiving works: first half of the M1 pass criterion |
| `*** <channel>: first real call` | The PC accepted a reply, so sending works |
| `connected for N s` | Every 5 s while the session is up: second half |
| `*** ShellIsActive` | Media Center's shell has started |
| `*** ShellDisconnect` | Media Center is ending the session; the reasons are listed in MS-DSMN 2.2.1.1 |
| `*** OnDisconnected` | With the reason codes and the session length |

`Caps=` in `m1rdp.ini` replaces the list of capabilities answered with "yes" (names in MS-DSPA
2.2.1.3.1.2).

If requests arrive but `first real call` never appears, try `Wrap=0` in `m1rdp.ini`.

The log never contains the password, but it does contain the host address, user name and channel data.
