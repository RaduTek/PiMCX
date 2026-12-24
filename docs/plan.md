# Plan

Native C/C++, not .NET Compact Framework: the decode, overlay, UI plane and audio paths are already
native in the BSP.

## Milestones

| | Goal | Passes when | State |
|---|---|---|---|
| M0 | Reference: SoftSled2 against a Windows 7 PC | Session works, traffic captured | Done 2026-12-24 |
| M1 | RDP: try CE's `mstscax` on host port 3390 | `devcaps` requests arrive, session stays up | Done 2026-12-24 on the Pi 3 with `platform/ce/m1rdp`: UI drawn through RDP (GDI mode), mouse and keyboard work, 202 s until closed by the user |
| M2 | Pairing: discovery, trust exchange, credentials | The PC finds and pairs the device | Done 2026-12-24 on the Pi 3 with `platform/ce/m2pair`: found, paired, and `m1rdp` held a session with the received credentials until it was closed from Media Center (396 s) |
| M3 | Session: dispatcher, capabilities, state, media-control stubs | Media Center starts its shell and sends scene data | Passed 2026-12-24 on the Pi 3 with `m1rdp`: shell active, 20 MB of scene data in 50 s, no errors, data buffers given back to the PC |
| M4 | UI renderer (largest part) | Start menu correct and usable; frame times logged on both boards | Runs on the Pi 3 (2026-12-24): start menu, libraries, details pages, dialogs, setup wizards and slide show are drawn correctly; 13-21 ms per frame in the start menu, 23-39 ms in the libraries with four drawing threads (58-68 ms in the album grid with one). Drawing and file writing have threads of their own, because both held up the session and with it the keyboard. Key times are short on most pages (logged). Open: returning to the music library waits for 11 MB of pictures, 3 s on a cable and 7-8 s with the PC on Wi-Fi, because the PC sends only 8 KB per round trip (`docs/protocol.md`; raising its `OutBufCount` setting from 6 to 24 made it faster by eye, the limit was not captured again); the now playing screen took 230 ms per frame before drawing stopped allocating memory, not measured since. Then the Pi 1 |
| M5 | Input (remote, keyboard) and UI sounds | The UI can be driven from the remote | |
| M6 | Playback: music, then video, then seek, trick play, A/V sync | Library items play | |
| M7 | Finish: reconnect, settings and pairing screen, autostart | | |

Develop on the Pi 3 first; the Pi 1 is the performance target.

## Design
- **UI:** advertise remote rendering, so the PC sends a scene graph on the `splash` channel
  (MS-RRSP2). It is composed in software at 1280x720; the ARGB UI plane scales it and blends it over the
  video. Every frame is compared with the last one as a list of things to draw, and only the areas that
  differ are drawn. Images that stay at the same scaled size are kept scaled.
  The areas are drawn in bands by one thread per processor, which cannot help the Pi 1. Drawing an area
  allocates no memory, because the heap of CE is slow: the album grid took 160-250 ms
  per frame with one thread and 250-610 ms with four until then.
- **RDP:** `mstscax` first. Fallback: a small client of our own in `core/` (standard RDP security,
  static channels, keyboard input, no drawing orders). Only the fallback can be tested on the
  desktop, so M1's result decides how much of the session code is portable.
- **Pairing:** our own small SSDP/HTTP/SOAP server (`core/upnp`, `core/pairing`, sockets in
  `platform/shared`). The device has a certificate from the user's own private CA
  (`tools/make-certs.ps1`), which has to be installed on the PC.
- **Media:** RTSP/RTP into `vcmmal`, shown on the video overlay; audio is the master clock.

## Open questions
- Can scene data be little-endian (`BIG`=0)? It would save byte swapping, but only `BIG`=1 is known to work.
- Does `mstscax` survive the private fast-path message 0x0D (UI sounds, video rectangle)?
- Which video codec does Media Center send inside `x-wmf-pf`? The VideoCore decodes WVC1 but
  not WMV3, so WMV3 would mean no hardware decode. The codec is described in an ASF header that is not
  visible in the M0 UDP capture.
- Can the capabilities we advertise make Media Center send H.264 directly?
- The specification only names the animation curves (ease in, S-curve and so on); their shapes in
  `core/scene` are assumed. Compare the movement with Media Center on the PC.
- What a gradient's colour mask does to the colours (`core/scene`: 0 = no effect, per channel) is concluded from
  the data; the specification does not say it.
- Is software composition fast enough on the Pi 1? Fallbacks: fewer animations, or a 960x540 UI.
- Does the PC's original `Mcx2Prov.exe` accept our certificate once our CA and its revocation list are
  installed? SoftSled2's certificates have no revocation list, which is why it needs a patched one.

DRM-protected recordings are out of scope.
