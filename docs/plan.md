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
| M4 | UI renderer (largest part) | Start menu correct and usable; frame times logged | Done 2026-12-25 on the Pi 3 with `m1rdp`: start menu, libraries, details pages, dialogs, setup wizards and slide show are drawn correctly; 13-21 ms per frame in the start menu, 23-39 ms in the libraries with four drawing threads. What was left open is listed below |
| M5 | Input (remote, keyboard) and UI sounds | The UI can be driven from the remote, and its sounds are heard | Passed 2026-12-25 on the Pi 3 with `m1rdp`: 3 minutes driven with the remote (navigation, digits, green button, More info), focus never lost, 63 sounds played, none failed. Two of 101 presses were lost because the control's `SendKeys` failed; it is tried again now, not yet run on the device |
| M6 | Playback: music, then video, then seek, trick play, A/V sync | Library items play | Started: `m1rdp` answers OpenMedia by asking the PC for the description of the medium, logs it (`media:`) and refuses. Run on the device with five kinds of file: all are offered in a form that looks playable (`docs/protocol.md`). Music as PCM is written (play, pause, seek, end) and tested on the desktop with a simulated server. On the device M4A and MP3 play to the end, with the right time, pause and resume, Skip and the next song of a queue. Fast forward and Rewind work for `.wmv` with Media Center; for the rest the player does it alone (8, 16, 32 times, without sound; Play goes on from there). The original files over HTTP, sound and video, are written (`httprelay`, `graphplayer`, transparent video area in `core/scene`); on the device M4A and MP3 play this way, with seeking and Skip. H.264 MP4 plays too, full screen and in the corner, with seeking, from the library and from an add-in's own server. 4:3 video and Media Center's zoom modes work too. A black window covers the desktop below the video. Video and WMA over RTSP, as converted by the PC, play on the device (H.264, WVC1, WMV3, WMV2, MPEG-4). The PC sends files of the library at twice the speed; videos of an add-in come at normal speed, and play without a pause |
| M7 | Finish: reconnect, settings and pairing screen, autostart | | Started: setup screens in `app/`; the image in `os/` starts the program on the Pi 3 without a desktop and reaches Media Center's menu 29 s after power on. It connects again by itself after the network cable was out. Left: a long session |

`m1rdp` and `m2pair` are the test programs from which `app/` (`pimcx.exe`) was made.

Develop on the Pi 3 first; the Pi 1 is the performance target.

## Left open in M4
- Returning to the music library waits for 11 MB of pictures: 3 s on a cable, 7-8 s with the PC on Wi-Fi, because
  the PC sends only 8 KB per round trip (`docs/protocol.md`). Moving up and down on the Start screen waits for pictures
  in the same way (350-1000 KB). Pi 3, until the menu moves: 0.09-0.24 s through a switch, 0.22-0.65 s through a
  powerline adapter. A TCP forwarder on the PC, which confirms the data at once, made it 0.05-0.13 s with either. Not
  used: a cable is fast enough without it. For slow connections it is kept as `pcsetup/Forwarder.cs`.
- The now playing screen took 230 ms per frame before drawing stopped allocating memory; not measured since.
- Pi 1: the menus wait for the processor, which is busy with receiving. Music library and back (720p, no transitions): 18 MB,
  12.2 s of processor time, 0.7 s per MB. RDP control: 30 % decrypting and unpacking (half of it RC4, SHA-1 and MD5) and 8 %
  sending; network stack, NDIS and USB 34 %; `main` 8 %; scene and drawing 17 %. With `pcsetup/Forwarder.cs` 10.1 s.
  Without encryption from the PC to the extender (`MinEncryptionLevel` 1 instead of 3 at the PC's listener `EH-Tcp`, restart the
  PC; the menus then cross the network in clear), counted with `CeGetIdleTimeEx`, same steps: 13.8 s before, 11.6 s without
  encryption, 9.3 s without encryption and with the forwarder.
  Media Center finishes sending a page before it reacts to a key.
- The specification only names the animation curves (ease in, S-curve and so on); their shapes in
  `core/scene` are assumed. Compare the movement with Media Center on the PC.
- What a gradient's colour mask does to the colours (`core/scene`: 0 = no effect, per channel) is concluded from
  the data; the specification does not say it.

## Design
- **UI:** advertise remote rendering, so the PC sends a scene graph on the `splash` channel
  (MS-RRSP2). It is composed in software at 1280x720; the ARGB UI plane scales it and blends it over the
  video. Every frame is compared with the last one as a list of things to draw, and only the areas that
  differ are drawn. Images that stay at the same scaled size are kept scaled.
  The areas are drawn in bands by one thread per processor, which cannot help the Pi 1. Drawing an area
  allocates no memory, because the heap of CE is slow: the album grid took 160-250 ms
  per frame with one thread and 250-610 ms with four until then.
- **UI sounds:** each is a waveOut stream of its own; CE mixes them.
- **Input:** keyboard and remote belong to Media Center alone while its interface is shown
  (`platform/ce/remoteinput`). A low-level hook takes all keys but shift, control, alt, the lock keys and volume, and
  posts them to the RDP control's input window. The remote is read from `CIR1:`; its buttons are pressed with the
  control's `SendKeys`, and the keys that `cir.dll` sends for them are dropped, so its settings do not matter. If
  another window comes to the front, the foreground is taken back. Volume and mute are hot keys of the program (`app/volume`).
- **RDP:** `mstscax` first. Fallback: a small client of our own in `core/` (standard RDP security,
  static channels, keyboard input, no drawing orders). Only the fallback can be tested on the
  desktop, so M1's result decides how much of the session code is portable.
- **Pairing:** our own small SSDP/HTTP/SOAP server (`core/upnp`, `core/pairing`, sockets in
  `platform/shared`). The device has a certificate from a private CA of its own.
  `pcsetup/` (`PiMCXSetup.exe`, .NET 3.5) makes it on the Media Center PC, installs the CA there and changes `Mcx2Prov.exe`, which
  otherwise accepts only Microsoft's certificates. `tools/make-certs.ps1` makes the same files with openssl.
- **Media, original files (HTTP):** a DirectShow graph with CE's MP4 reader and the BSP's decoders and renderer
  (`platform/ce/graphplayer`). CE chooses its filters by the file extension, which Media Center's URL does not have, so
  `platform/shared/httprelay` offers the file on 127.0.0.1 with a fitting name and adds the DLNA header. The
  renderer's window fills the screen, stays in front and never gets the focus. The UI plane is transparent where the scene
  has a video surface, and the video is fitted into that area in its own shape. If the graph cannot be built, OpenMedia
  is refused and Media Center offers the converted form.
- **Media over RTSP:** PCM is played by `platform/shared/mediaplayer`. Windows Media goes into the same kind of graph as the
  original files: `platform/shared/mediafeed` receives the streams (`rtspsession`, `core/rtp`), joins packets to frames
  (`core/wmrtp`) and keeps them, `platform/ce/feedsource` gives them to CE's and the BSP's decoders. The audio renderer is the clock.
  It starts with 2.5 s in store, or 5 s if the PC sends no faster than it plays. When that runs out, the graph pauses and collects twice as much, up to 10 s.
  With 60 s or 24 MB in store the PC pauses. A seek stops the graph and starts it again.
- **Video decoded in software** (WMV3, WMV2, also what the PC makes of MPEG-1): CE's `VideoMixingRenderer` tears, wraps the lines of
  video 720 pixels wide, and stopped
  with 0x80040211 when a 1280x720 video went into the corner. So `platform/ce/yuvrender` takes its place in the finished graph. It
  copies each YV12 frame into one of three buffers of the overlay, so that none is written while it may be on the screen.

## Open questions
- **1080p menus** (settings, picture) work on the Pi 3 with a 1080p H.264 video, and look smooth: 52 frames a second in the menus over the
  video, 41-58 in the libraries. The now playing screen with its wall of covers runs at 24-27 (37-41 ms to
  draw, about 200 draw calls per frame) and still looks smooth, because it moves slowly. Not measured at 720p, which is still the default.
- **The program's own screens** are always drawn at 1280x720 and scaled. To follow the setting, `core/ui` has to make text and
  artwork at the real size; `Ui::Layout` only scales the places.
- **Pi 1:** runs, with 1080p H.264 at 25 frames/s under 1080p menus. A recorded session at 720p: 5-6 ms to draw a full screen,
  60 frames/s, processor half idle. Only branches of the scene that changed are laid out again. 480p not measured yet.
- Can scene data be little-endian (`BIG`=0)? It would save byte swapping, but only `BIG`=1 is known to work.
- Does `mstscax` survive the private fast-path message 0x0D (UI sounds, video rectangle)?
- Videos of an add-in on a server that needs its host name do not play, because Media Center sends only the address. Playing the
  converted form (video over RTSP) would avoid it, because there the PC fetches the file.
- Video over RTSP: are small frames put together in one packet?
- Videos of an add-in come at normal speed (`docs/protocol.md`). A stock of 2.5 s ran out once, always at the same place; 5 s were enough for
  three videos. Are they for livelier ones?
- WVC1 and MPEG-2 need the codecs enabled in the VideoCore's firmware. WMV3 does not decode there: what does Media Center
  offer for WMV3 files, and for DivX and DVD?
- 1.9 s pass from Skip to the next M4A song, 0.4 s for each of four measurements of the network (`docs/protocol.md`). Playing the
  original file saves one. 0.3 s of each need CE's LLTD responder in the image; a measurement that works may take time, too.
- **Fast forward and Rewind where the PC lists speeds** (`.wmv`) work on the device with Media Center's knowledge, at 5 times the speed,
  forward and back. Not tried: more presses (7 and 10 times), and winding back to the start.
- **Fast forward and Rewind for everything else** is ours alone (`Wind`): 8, 16 and 32 times the speed. No extender can do it with Media
  Center's knowledge; a Linksys DMA2200 ignores the buttons. For video over RTSP the feed asks the PC for one place after the other and
  shows a key frame of each (`MediaFeed::Wind`); video over HTTP and music have only the position. Media Center gets the buttons,
  too, so that it shows the position, again every 2.5 s while a video winds forward and every 0.5 s back (`docs/protocol.md`,
  its clock does not follow a position that moves back). Works on the device. Not measured: how many
  stills come in a second.
- VideoCore's decoder keeps two pictures back: when winding, the first came with the third key frame, 1.3 s late. So each key frame is
  now given to it three times. Does every decoder take that?
- On the device, a constant that the compiler kept in the register d8 (to be preserved by every call) was apparently lost
  over calls to waveOut: the position stayed 0. With whole numbers in `mediaplayer` it is right. If a small test program confirms
  it, the fault is in CE or the BSP and can affect all floating-point code.
- The commands of the shortcut table for TV, Teletext and the coloured buttons are concluded from their order and letters
  (`core/remote`). Press them to test.
- Remotes with one Play/Pause button, and a keyboard's: `core/remote` takes it as Play. Choose by the player's state in M6.
- The USB keyboard did nothing in one session on the device while the remote worked, and worked again later without a change. The log
  shows no error. If it comes back: does CE get the keys at all (Scroll Lock hides the interface)?

## Out of scope
- **TV and Recorded TV, for the moment.** The sample recording does not play, and there is no tuner to test the rest. Not known:
  whether recordings are encrypted (`a=key-mgmt:wmdrm`), although the URL says `WMDRMND=0`; the RTP data would show it.
- DRM-protected recordings, also later.
