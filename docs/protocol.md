# Protocol facts

Observed with SoftSled2 against a Windows 7 Media Center PC (M0, 2026-12-24), and with
`platform/ce/m1rdp` where it says so.

## Connections
| Purpose | Where |
|---|---|
| Discovery (SSDP) | UDP 1900 |
| Extender's UPnP/HTTP device, as SoftSled2 runs it | port 3391 on the extender |
| RDP session, extender connects to the PC | port 3390 on the PC |
| Media (RTSP) | port 554 on the PC |

Virtual channels: `McxSess`, `devcaps`, `avctrl`, `splash`. SoftSled2 connects with standard RDP
security (no TLS or NLA).

## Control channel messages (MS-DSLR)
`McxSess`, `devcaps` and `avctrl` carry MS-DSLR messages (`core/dslr.h`); `splash` carries MS-RRSP2.
Confirmed with `m1rdp` on the Pi:
- CreateService and DeleteService arrive as functions 0 and 1; the specification says 1 and 2.
- The PC accepts replies that start with an 8-byte channel header (little-endian length, then flags
  0x13), as SoftSled2 sends them. Replies without it are untested. Requests arrive without one.
- `devcaps` carries a property bag (MS-DSPA), class ID `ef22f459-6b7e-48ba-8838-e2bef821df3c`. The PC
  asks for each capability with GetDWORDProperty (function 2) and a three-letter name.
- On `McxSess`, Heartbeat is function 1 (every 5 s, 4-byte screensaver flag) and ShellIsActive is
  function 2 (once, no arguments); MS-DSMN has the two numbers the other way round.
- `McxSess` gets a call that MS-DSMN does not describe: function 4, 1240 bytes of arguments.
- With every capability query and function 4 refused, the PC sends ShellDisconnect with reason 2
  (initialization error) about 6 s after connecting. With both answered, the shell starts and the
  session stays up.
- With `GDI`=1 and `RUI`=0 Media Center draws its UI as ordinary RDP graphics and takes RDP mouse and
  keyboard input. It then sent nothing on `avctrl` or `splash`; no playback was tried.

Session service on `McxSess` (MS-DSMN): class ID `a30dc60e-1e2c-44f2-bfd1-17e51c0cdf19`.

## Pairing
The extender shows a PIN that the user types in Media Center, Settings > Extenders. M0 paired with
SoftSled2's own CA: its root certificate installed on the PC, and the PC's `Mcx2Prov.exe` replaced
with SoftSled2's patched version. Pairing with an unmodified PC has not been demonstrated.

## Playback
- Media URL: `rtsp://<host>:554/McxDMS/<hostname>/?mediaid=<guid>`
- Sequence: OpenMedia, DESCRIBE (SDP), SETUP for audio and video over UDP, PLAY, then RTP (AVPF).
- Video: `x-wmf-pf` payload. The codec inside is unknown (see the open questions in `plan.md`).
- Audio: WMA, `wma/1000/2`, 44100 Hz, 16 bit, 192 kbps, block size 4459.
- Each stream has a companion retransmission (RTX) payload.

SoftSled2 played the audio but showed no video, although the video RTP arrived.

## References
- Local, not in this repository: captures in `C:\Dev\wmc_mcx`, SoftSled2 in `C:\Dev\SoftSled2`.
- Microsoft open specifications: MS-DTAG, MS-RXAD (pairing), MS-RRSP2 (remote rendering).
