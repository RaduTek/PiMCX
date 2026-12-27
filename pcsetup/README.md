# pcsetup

`PiMCXSetup.exe` prepares a PC with Windows Media Center (Windows 7) and the SD card for the extender. It runs on .NET 3.5,
which Windows 7 includes, and asks for administrator rights.

## Use
1. Put the program in the root of the SD card, the card into the Media Center PC, and start it.
2. **Set up.** It makes an identity in the folder `PiMCX` on the card, unless there is one, and makes the PC trust it. Another
   folder can be chosen if the PC cannot see the card; copy the files to the device then.
3. Put the card into the Raspberry Pi and add the extender in Media Center: Settings, Extenders.

For another PC, start it there with the same card: **Set up** keeps the identity. **New identity** replaces it; every PC then has
to pair again. **Remove from this PC** takes back what was installed, for all PiMCX extenders, also those made with
`tools/make-certs.ps1`.

## What it does
| File in the folder | Contents |
|---|---|
| `ca.cer`, `ca.crl` | A certificate authority made for this one extender, and its empty revocation list. Not secret; needed to set up another PC |
| `device.cer`, `device.ini` | The extender's certificate; its IDs and name |
| `device.key` | Its private key. **Secret**, and not encrypted |

On the PC, `ca.cer` goes into the machine's trusted root certificates and `ca.crl` into the intermediate ones. The key of the
authority exists only in memory while the program makes the identity, so nobody can make another certificate that the PC
would trust. At the end Windows is asked whether it accepts the extender's certificate, with the check for revocation.

`ehome\Mcx2Prov.exe` checks the certificate of an extender twice: against the roots that the PC trusts, and then whether the root
is one of Microsoft's. No other extender can pass the second check (Media Center says "Invalid Device Certificate"), so the
program asks and then changes one byte in this file, which repeats the first check instead. The original is renamed to
`Mcx2Prov.exe.pimcx-original` and comes back with **Remove from this PC**. Only the 64-bit file is known; any other is left alone.
An update of Windows can bring the original back: run **Set up** again.

## Build and test
Visual Studio 2008, or without it:

    C:\Windows\Microsoft.NET\Framework\v3.5\MSBuild.exe pcsetup\PiMCXSetup.csproj /p:Configuration=Release

`tests\run.bat pcsetup` tests the identity with the device's own code and with openssl. It installs nothing.

## Forwarder for slow connections (optional)
`Forwarder.cs` is a separate program, not part of PiMCXSetup. Media Center sends only 8 KB per round trip, so the menus lag
when the extender is on a powerline adapter or Wi-Fi (`docs/protocol.md`). The forwarder runs on the PC and confirms the data
at once. On a cable it is not needed.

    C:\Windows\Microsoft.NET\Framework\v3.5\csc.exe -optimize -out:PiMCXForward.exe pcsetup\Forwarder.cs

Run `PiMCXForward.exe` on the PC, allow TCP port 3391 in its firewall, and put `Port=3391` in the extender's `settings.ini`.
Options: `-port N` (3391), `-to host` (this PC), `-toport N` (3390). Tried with the menus; not with music or video.
