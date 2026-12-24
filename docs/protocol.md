# Protocol facts

Observed with SoftSled2 against a Windows 7 Media Center PC (M0, 2026-12-24). Nothing here has been
tested with our own code yet.

## Connections
| Purpose | Where |
|---|---|
| Discovery (SSDP) | UDP 1900 |
| Extender's UPnP/HTTP device, as SoftSled2 runs it | port 3391 on the extender |
| RDP session, extender connects to the PC | port 3390 on the PC |
| Media (RTSP) | port 554 on the PC |

Virtual channels: `McxSess`, `devcaps`, `avctrl`, `splash`.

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
