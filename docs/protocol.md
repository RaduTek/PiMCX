# Protocol facts

Observed with SoftSled2 against a Windows 7 Media Center PC (M0, 2026-12-24), and with
`m1rdp`, the test program before `app/`, where it says so.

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
- `McxSess` gets a call that MS-DSMN does not describe: function 4, 1240 bytes of arguments. According to
  SoftSled2 it is Media Center's shortcut table: version, 76 commands, 155 key codes, then a pair (command,
  number of codes) for each command and all codes. The size fits. Codes are PC scan codes, + 0x10000 for extended keys,
  or + 0x1000000 for a character (digits, `*`, `#`). Logged by `m1rdp`; most agree with Microsoft's list of keyboard
  shortcuts (MSDN bb189249). Commands: 3 Ctrl+M (music), 4 Ctrl+I (pictures), 5 Ctrl+E (videos), 6 Ctrl+Shift+S (stop),
  7 Ctrl+R (record), 8 Ctrl+Shift+P (play), 9 Ctrl+P (pause), 10 Ctrl+Shift+B (rewind), 11 Ctrl+Shift+F (fast forward),
  12 and 13 the media keys previous and next (E0 10, E0 19), 15 Ctrl+D (more info), 21, 22 and 26 F10, F9 and F8 (volume
  up, down, mute), 23 Win+Alt+Enter (start), 27 Ctrl+O (recorded TV), 28 Ctrl+G (guide), 29 Ctrl+T (live TV), 30
  Ctrl+Shift+M (DVD menu), 43 Esc (clear: in the music library it asks to delete the album), 48 Ctrl+Shift+Z (zoom),
  54 to 58 Ctrl+Alt+T, R, G, Y, B (by their letters teletext and the coloured buttons).
- `VOL` and `MUT` allow Media Center to show its own volume and mute display. It is the volume of the session on the PC, which no
  sound of the extender passes through: always 25, and `Volume` on `avctrl` is never set. With both 0 it shows nothing.
- With every capability query and function 4 refused, the PC sends ShellDisconnect with reason 2
  (initialization error) about 6 s after connecting. With both answered, the shell starts and the
  session stays up.
- With `GDI`=1 and `RUI`=0 Media Center draws its UI as ordinary RDP graphics and takes RDP mouse and
  keyboard input. It sent nothing on `avctrl` or `splash` until media was
  started.
- Starting media makes the PC create three services on `avctrl` (classes `18C7C708-C529-4639-A846-5847F31B1E83`,
  `077BFD3A-7028-4913-BD14-53963DC37754`, `B707AF79-CA99-42D1-8C60-469FE112001E`) and call function 0 of the
  second (the media properties of MS-DSPA) with the string `XspHostAddress`, the PC's own address. `m1rdp` answered "unknown function"; the PC then made no further
  media calls.

Session service on `McxSess` (MS-DSMN): class ID `a30dc60e-1e2c-44f2-bfd1-17e51c0cdf19`.

## Scene data (MS-RRSP2 on `splash`)
Confirmed with `m1rdp` on the Pi, `RUI`=1 and `BIG`=1:
- The PC sends 8 undocumented bytes, the client answers with its handshake, then the PC sends its own. The
  specification has the client speak first.
- Handshake and framing are big-endian, and so are the messages with `BIG`=1. `BIG`=0 is untested.
- Batch offsets count from the start of the buffer, BLOBREF offsets from the start of the message.
- Class names are UTF-16: `Splash::Messaging::Context`, `Splash::Rendering::Visual`,
  `Splash::Rendering::Xenon::XeDevice` and so on; 26 classes at the start. A constructor in CreateObject is a
  complete message to the new object.
- Context_ForwardMessage has to be answered by sending the enclosed message back (about 1.4 per second).
- Animations, surface and video pools, gradients, surfaces, sounds and sound buffers are not created by the
  broker but by messages to the animation manager, device, pool or sound device.
- Pictures (32-bit ARGB, Rasterizer_LoadRawImage) and sounds arrive in data buffers. The PC registers an owner
  for each, just before its only use, and waits for LocalDataBufferCallback_OnComplete: without it, it did
  not free any of 294 buffers; with it, it destroyed all 90 of the next run. Batches in data buffers (predicates) have no owner and are used once.
- Video: Media Center creates a video pool with a callback (XeDevice_CreateVideoPool), a surface in it, and links both with
  DynamicSurfaceFactory_CreateVideoInstance. The RDP desktop uses CreateSurfaceInstance instead. It draws the
  surface only after the extender has told the callback the size of the video. Without that it draws nothing at all: the
  scene had 0 items while a video filled the screen. The specification does not mention the callback; seen
  working on the device (sizes 1920x1080 and 1280x720), and read in
  `Microsoft.MediaCenter.UI.dll` and `ehshell.dll` 6.1.7601: message 1, OnInputChanged, with the pool, the size of the
  video, its shape (both as width and height), the frame rate as a fraction and a format. Only size and shape are
  used. Media Center does letterboxing and zoom itself, with the source and target of the draw message.
- The start and some menus took 20 MB in 50 s, nearly all of it pictures.
- Going back to a page sends all its pictures again (11 MB for the music library), and their data arrives before the
  messages that show the page. The PC keeps no list of what the extender already had.
- The PC never has more than 8 KB (5 channel chunks of 1635 bytes on the wire) unconfirmed, although CE offers a
  receive window of 1.2 MB. So the speed is 8 KB per round trip: about 5 MB/s through a switch (1.5 ms; a ping takes
  0.7 ms, of which the Pi's drivers and network chip need 0.25), 1.85 MB/s through a powerline adapter,
  1.4 MB/s over Wi-Fi. RDP compression and the Pi's processors make no difference.
  Neither does `OutBufCount` = 24 at the PC's listener (`WinStations\EH-Tcp`): captured after a restart, still 8 KB.
- CE's RDP control does not notice when the PC is silent or closes the connection with a FIN only. `pimcx` ends the
  session when nothing at all has come for about 20 s, once Media Center has sent its first heartbeat.
- Pictures are 0xAARRGGBB in the byte order of the messages (A, R, G, B with `BIG`=1), alpha not premultiplied.
- The scene is 1365x768, scaled to 1280x720 by a visual near the root. Positions have z = 0, except that a
  page moves back to z = 120 while its menu is open. Rotations
  are in radians (the specification says degrees), mostly around the z axis (positive: clockwise). Details pages
  tilt into view around the x axis, from 25 degrees to 0; x is assumed to go right, y down and z away from the viewer.
- A width or height of -1 in Surface_Draw means all of it: of the image in the source, of the visual in the target.
- HostWindow_SetPerspectiveSettings comes twice at the start: nearest plane 2, eye -10, then 2 and -4. The unit is
  unknown; `core/scene` assumes half the height of the screen.
- Children are drawn from the bottom of the list to the top; destroying a visual takes it off the screen, while
  surfaces and gradients are destroyed when visuals still draw them. Visual_SetContent empties the builder.
- Width and height -1 in a target rectangle mean the size of the visual.
- Keyframes play in the order of their times, not of their indexes: the PC adds the one at time 0 last. The
  curve of a keyframe is for the way to the next one.
- Animation message 31 sets the number of repeats (0 = play once, 0xFFFFFFFF = for ever); the specification has it
  as 30. The PC never destroyed an animation, probably because we did not send LocalAnimationCallback_OnComplete.
- A batch names the data buffer that comes before it. Large updates are long chains: 18 batches for a music library.
- A gradient's colour mask selects what the gradient changes: with 0 it has no effect. Media Center animates it, for
  example for buttons (0, 0x00FFFFFF for half a second, 0) and page transitions (0xFF000000).
- Gradient_Push and Gradient_Pop are used in different visuals, in the music library for example.
- Animation message 25 (not in the specification, no arguments) is sent to animations that repeat for ever; we
  take it as a stop with the command that was set before.
- `SOU`=0 does not stop the PC from creating UI sounds on this channel.
- Sounds: XAudSoundDevice 1 creates a buffer (ID, WAVEFORMATEX, size, then 7 and 1, meaning unknown), 0 a sound (ID,
  buffer). SoundBuffer 0 loads a data buffer and Sound 1 plays; the PC destroys the sound right after that, so it
  has to play on. All were 16-bit PCM, 44.1 kHz, stereo, in the byte order of the messages. Media Center has used three:
  one of 6 s at the start, and two of 0.4 and 0.5 s in the menus.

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
  device certificate (RSA-OAEP, SHA-1). The user is `Mcx<n>-<name of the PC>`; the setup screens show that name.
- In the first session after pairing, Media Center can draw its start page long before it reacts: once `ShellIsActive` came 121 s
  after connecting instead of 2 to 3 s. Until then there were no heartbeats, and buttons sent to it (without errors) had no effect.
- Advertise is signed with the PC's certificate: RSA-PSS (SHA-1, 20-byte salt) over the action name
  followed by all argument values except Signature and HostCertificate, unescaped, in UTF-8.
- The device certificate names the device's UUID as a `URI:uuid:...` alternative name and has the key
  usages client authentication and 1.3.6.1.4.1.311.10.5.12.

**An unmodified PC accepts only certificates from Microsoft.** After the four rounds `ehome\Mcx2Prov.exe` checks the
device certificate against the PC's trusted roots, and then with `CERT_CHAIN_POLICY_MICROSOFT_ROOT`. With our own CA, installed
with a revocation list, Media Center stops there with "Invalid Device Certificate" and never sends Confirm. With the policy's
number changed from 7 to 1 (one byte, `pcsetup/Provisioner.cs`) Windows 7 x64 pairs. SoftSled2's patched file has the same change.

## Playback
From the M0 captures (SoftSled2 as the extender, a WVC1 `.wmv` file):
- URL in OpenMedia: `rtsp://<PC>/McxDMS/<extender user>-<PC>/?mediaid=<guid>`, on port 554. The server is Windows Media
  Player Network Sharing's (`WMPNss`).
- RTSP over one TCP connection: DESCRIBE, SETUP of `audio` and of `video`, PLAY, OPTIONS after 30 s to keep the session,
  then PAUSE and TEARDOWN. At the end the PC sends ANNOUNCE with `Event-Type.dlna.org: 2000` and expects a reply.
- SETUP: `Transport: RTP/AVPF/UDP;unicast;client_port=50002-50003`, and `Buffer-Info.dlna.org`. The PC sends from
  port 5004 in blocks of up to 1450 bytes. The reply has the SSRC of the stream and one for feedback.
- The reply to PLAY has the first sequence number and RTP time of each stream (`RTP-Info`). Clocks are 1000 Hz.
- The description (SDP) gives the length, the trick play speeds (`DLNA.ORG_PS`, -20 to 20) and for each stream a payload
  format, a second one for retransmissions (`rtx`), and NACK feedback (`a=rtcp-fb`).
- Video: `x-wmf-pf`. Its `config` is a DirectShow media type: major type, three numbers, format type
  and format block in hexadecimal (`core/rtsp`). Here `WVC1`, 1280x720, 29.97 frames/s, 5.9 Mbit/s, advanced profile, with
  sequence and entry point headers behind one byte (0x27). The file was sent as it is, not converted.
- Audio: `wma/1000/2`, WMA standard profile 3, 44100 Hz, 16 bit, 192 kbit/s, block size 4459, 10 bytes of codec data.

SoftSled2 played the audio but showed no video, although the video RTP arrived.

### RTP and control
From the M0 capture:
- The first RTP packet can arrive before the reply to PLAY. The capture's receiver report, every 0.5 s, is RR + SDES to the
  second `server_port`, with `rtcp-fb-ssrc` as our SSRC. The PC sent at the speed of the medium, without filling a buffer first.
- WMA and `x-wmf-pf` payloads, worked out from all 19,000 packets of the capture (`core/wmrtp`): 0xC1; time of sending in ms (4 bytes), as
  NTP time (8) and again in ms (4); a byte of flags: 0x40 first and 0x80 last piece of the frame, 0x10 key frame, 0x08 first
  frame after PLAY, 0x01 more follows. That is a byte with 0x20 = time from the start in ms (8 bytes), 0x01 = extensions,
  each with a type (0x80 = the last one), a size and data. The only one seen is the frame's duration in ms, 2 bytes,
  little-endian. Then the data. Every packet carried one piece of one frame. How small frames look that share a packet is not known.
- The 901 video frames put together this way decode without an error in ffmpeg. WVC1 frames come without start codes,
  and the sequence headers are only in the description. MPEG-4 (`M4S2`) has start codes, but its headers are only in the
  description, too. H.264 has start codes, and its parameter sets are in the first frame.
- The RTP time is the position of the frame. The PC sends at a constant bit rate: in the capture the video was up to
  5.3 s behind its own time, the sound 0.8 s. It answers PLAY with `Speed: 1`. Its answer to DESCRIBE
  lists `com.microsoft.wm.fastcache`, which allows a client to ask for more with `Speed` in PLAY (MS-RTSP 2.2.6.10.2).
  Asked for 2.0, it answered `2` for files of the library and sent that fast, but `1` for two videos of an add-in, which the PC
  itself gets over HTTP. Their video was up to 2.7 s behind.
- **Other speeds**, from a capture of a Linksys DMA2200 with the WVC1 `.wmv` at 5 times the speed, forward and back: PAUSE, then
  PLAY with `Range: npt=<from>-` and `Scale: 5.000` or `-5.000`. The reply has the `Scale` that the PC grants. No sound comes, only the video's key frames,
  each when it is due by the clock, 0.2 s ahead. RTP time counts by the clock: place in the medium = start + time since the start * scale
  (checked with four frames; their packets also name the place itself). For normal speed it sends PAUSE and PLAY with
  `Scale: 1.000`. Media Center's own speeds for videos on an extender are 5, 7 and 10 (`ehshell.dll`); 7 is not in the PC's list, and its
  answer to it is not known.
- PCM is plain RFC 3551: big-endian samples
  directly after the RTP header, in packets of about 1370 bytes. It came at 100 % of real time, without losses.
- The packet number in ANNOUNCE is the one after the last packet.

[MS-DMCT], the events also confirmed on the device:
- Start has a time in ms, but GetDuration and GetPosition answer in units of 10 ms.
- **Media Center asks for the position about 9 times a second, but its clock follows it only forward.** When it moves back without a Start of
  its own, Media Center goes on counting by itself, also for the rest of the medium. Seen to correct it: a Rewind button (where it cannot
  wind the medium, it reads the position again and does nothing else) and Play after a pause. Event 1 and Play without a pause do not. In a pause
  it does not ask for the position, and Rewind is taken as Play.
- With RegisterMediaEventCallback the PC names a service that the extender creates **on the PC** (function 0 of service 0)
  and calls (function 0: error code, event): 1 = sound or picture has started, 2 = end, 3 = connection lost.
- **When a medium fails:** Media Center ignores event 3, before and after Start, with error code 0 or 0x80004005: "Buffering" or a black
  picture stays for good. Event 2 with error code 0x80004005 makes it send CloseMedia at once and go back to the page of the video, but only after
  Start; earlier events are ignored, too. So a file that cannot be played is best refused in OpenMedia, see below.
- Function 4, not in the specification, is Stop.
- The speeds in Start are 32-bit floating-point numbers (seen: 0x3F800000 = 1), not whole numbers as specified. After
  BUFFERING_STOP Media Center sends Start a second time, with "same place".

SoftSled2 found that the PC slows down formats that offer `bfr` (recorded TV) if it gets no buffer reports.

### What the PC offers
From our own client, when it refused every OpenMedia with 0x800DFF01. For a library file, Media Center then
calls OpenMedia again within a second, with up to four URLs in this order:
1. RTSP, port 554: the file as it is. "500 Internal Server Error" for M4A and MP4, however often it is repeated.
2. HTTP, port 10244 (same path): the original file, as `application/octet-stream` with its length and `Accept-Ranges: bytes`.
   Seen for M4A and MP4 (they start with `ftyp`). `transferMode.dlna.org` must be `Interactive` for these two and `Streaming`
   for MP3, otherwise the answer is 406; the answer names the right mode.
3. RTSP: converted by the PC. This one worked for each file.
4. HTTP: for MP4 the original file again.

AVI with MPEG-4 (Xvid) and MP3: the first form works, video as `x-wmf-pf` with the headers in the stream, sound as `MPA/90000`
(RFC 2250: 4 bytes, then whole MP3 frames; seen with one frame per packet), with fast forward by the PC. Over HTTP Windows CE's AVI reader
wants the index at the end and reads the whole file first (120 MB: 122 s, Media Center shows its waiting ring), so
`httprelay` refuses AVI files over 16 MB, for the converted form to be offered (not yet seen with such a file).

An item that is itself an HTTP URL, as from an add-in, is offered in the same order, with its own URL instead of 2 and 4. But Media Center
looks up the host name and puts the IPv4 address into the URL (seen, and read in `ehReplay.dll` 6.1.7601). The extender never gets
the name, so a server that chooses the site by the `Host` header does not find it.

So a refusal must come at once; the client should not repeat DESCRIBE after 500. Measured with `m1rdp`: 0.82 to 0.85 s from our
answer to the next OpenMedia, from a successful OpenMedia to Start, and from the Play or Pause button to Start.

Where that time goes: before each OpenMedia and Start, Media Center asks Windows (qWAVE, `QOSAddSocketToFlow`) for the
bandwidth to the extender (read in `ehReplay.dll` 6.1.7601, Windows 7 SP1). In the M0 captures Windows first sends 6 LLTD
frames `QosInitializeSink`, 50 ms apart, and then tries TCP port 2177. If nobody answers, the next round starts 0.80 to
0.87 s after the one before. Measured on Windows 10: a port that refuses at once costs 0.5 s, too, because Windows tries
again after 0.5 s. `platform/shared/qosport` therefore accepts the connection and ends it. With it, a round on the device
takes 0.40 to 0.46 s, and Skip to the PLAY of the next M4A song 1.9 s instead of 4.3 s. The PC sends 4 bytes on the
connection (`01 00 00 01`). The LLTD part, 0.3 s, needs a responder: CE has one with the QoS messages
(`SYSGEN_LLTD_RESPONDER`).

| File | First RTSP offer | Second RTSP offer (converted) |
|---|---|---|
| MP3 | `MPA/90000/2`, layer 3, 44100 Hz, 320 kbit/s | `L16/44100/2` (PCM) |
| M4A | 500 | `L16/44100/2` (PCM) |
| MP4, H.264 1080p + AAC | 500 | `x-wmf-pf` with H264, 1920x1080, 25 frames/s, 4.2 Mbit/s, no codec data; WMA profile 2, 128 kbit/s |
| `.wmv`, WVC1 + WMA | WVC1 and WMA as in the file | `wmv/1000` with WMV3 main profile, 720x576, 1.9 Mbit/s; WMA profile 2, 128 kbit/s |
| Recorded TV sample | many payload formats, see below | none seen |

- MP4 over RTSP: the H.264 is probably the original stream in other packets. For two files the size of the original gives
  2177 and 921 kbit/s for everything, and the description 2044 and 790 for the video; the rest fits the original sound.
  The sound is converted to WMA.
- **Which items have other speeds (Fast forward, Rewind).** Media Center asks for them only if the PC's streaming session lists
  speeds, at least one forward and one back; otherwise `ehReplay.dll` 6.1.7601 drops the request silently (for music the symbol
  only flashes, and there is no call). The description probably shows the same list as `DLNA.ORG_PS`. The PC has never asked us for
  `WmvTrickModesSupported` of [MS-DSPA].
- The WVC1 `.wmv` in its original form has `DLNA.ORG_PS` from -20 to 20. MP3 and converted items have none, but
  `a=type:notstridable`. Windows 10's `winmde.dll` explains it: only video over RTSP in its original form gets the list, less the
  speeds that the PC's reader of the file cannot do with key frames only. Sound, all converted forms and original files over
  HTTP get none. A Linksys DMA2200 on the same PC confirms it: it winds the `.wmv`; with the other videos and the music that were tried, the buttons do nothing.
  (Version 6.3.9600 of `ehReplay.dll`, Windows 8.1, never fills the list.)
- Recorded TV: the URL ends with `&WMDRMND=0`; the length is open (`npt=0-`). The description lists every format that could
  come: MPEG-2 video (`vnd.ms.wm-MPV/90000`) or H264 (`x-wmf-pf`), and MPEG audio layer 1 or 2, AC-3 or PCM. The payload
  type of the RTP packets tells which one it is. It also has `a=key-mgmt:wmdrm`; whether the data is encrypted is
  not known.

## References
- Microsoft's "RTP Payload Format for Windows Media Audio and Video" is **not used**: its licence allows implementations only
  as object code. The format above comes from our own capture.
- Local, not in this repository: captures in `C:\Dev\wmc_mcx`, SoftSled2 in `C:\Dev\SoftSled2`.
- Microsoft open specifications: MS-DTAG, MS-RXAD (pairing), MS-RRSP2 (remote rendering).
