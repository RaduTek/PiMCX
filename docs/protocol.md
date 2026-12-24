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
  keyboard input. It sent nothing on `avctrl` or `splash` until media was
  started.
- Starting media makes the PC create three services on `avctrl` (classes `18C7C708-C529-4639-A846-5847F31B1E83`,
  `077BFD3A-7028-4913-BD14-53963DC37754`, `B707AF79-CA99-42D1-8C60-469FE112001E`) and call function 0 of the
  second with the string `XspHostAddress`. `m1rdp` answered "unknown function"; the PC then made no further
  media calls.

Session service on `McxSess` (MS-DSMN): class ID `a30dc60e-1e2c-44f2-bfd1-17e51c0cdf19`.

## Pairing
The extender shows a PIN that the user types in Media Center, Settings > Extenders. The PC finds the
extender by SSDP (it searches for `urn:schemas-microsoft-com:device:MediaCenterExtender:1`), reads its
UPnP descriptions and then calls two SOAP services. Checked against the M0 capture:
- **Setup key:** 8 digits, but only the first four are the PIN (OTP) of the trust exchange. The next three
  are derived from the root device's UDN, `uuid:` included and in lower case: start with 0, for each
  character rotate left by 13 bits (32-bit) and add it; then modulo 997, plus 2. The last is a check digit
  as in a WPS PIN. Media Center refuses other keys as invalid without contacting the device. Real
  Media Center accepted keys made this way.
- **Trust (MS-DTAG):** Exchange, four rounds of Commit and Validate, Confirm. The authenticators are
  computed exactly as the specification says; a round's number appears once in the text, not twice.
- Certificates travel as base64 of `00 00 01 00`, the DER size (2 bytes, big-endian) and the DER. The
  authenticators use that base64 text.
- **Credentials (MS-RXAD):** AcquireNonce, then Advertise, about 13 s after Confirm and again whenever
  the extender reappears. It carries `xsp://<PC>:3390/`, the user name and a password encrypted to the
  device certificate (RSA-OAEP, SHA-1).
- Advertise is signed with the PC's certificate: RSA-PSS (SHA-1, 20-byte salt) over the action name
  followed by all argument values except Signature and HostCertificate, unescaped, in UTF-8.
- The device certificate names the device's UUID as a `URI:uuid:...` alternative name and has the key
  usages client authentication and 1.3.6.1.4.1.311.10.5.12.

M0 paired with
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
