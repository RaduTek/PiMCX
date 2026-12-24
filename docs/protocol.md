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
- The start and some menus took 20 MB in 50 s, nearly all of it pictures.
- Going back to a page sends all its pictures again (11 MB for the music library), and their data arrives before the
  messages that show the page. The PC keeps no list of what the extender already had.
- The PC never has more than 8 KB (5 channel chunks of 1635 bytes on the wire) unconfirmed, although CE offers a
  receive window of 1.2 MB. So the speed is 8 KB per round trip: about 4 MB/s on a cable (1.5 ms, most of it in the
  Pi), 1.4 MB/s over Wi-Fi. RDP compression and the Pi's processors make no difference.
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
  device certificate (RSA-OAEP, SHA-1).
- Advertise is signed with the PC's certificate: RSA-PSS (SHA-1, 20-byte salt) over the action name
  followed by all argument values except Signature and HostCertificate, unescaped, in UTF-8.
- The device certificate names the device's UUID as a `URI:uuid:...` alternative name and has the key
  usages client authentication and 1.3.6.1.4.1.311.10.5.12.

M0 paired with
SoftSled2's own CA: its root certificate installed on the PC, and the PC's `Mcx2Prov.exe` replaced
with SoftSled2's patched version. Pairing with an unmodified PC has not been demonstrated.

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

### What the PC offers
From our own client (`mediaprobe`), which refused every OpenMedia with 0x800DFF01. For a library file, Media Center then
calls OpenMedia again within a second, with up to four URLs in this order:
1. RTSP, port 554: the file as it is. "500 Internal Server Error" for M4A and MP4, however often it is repeated.
2. HTTP, port 10244 (same path): not examined.
3. RTSP: converted by the PC. This one worked for each file.
4. HTTP: not examined.

So a refusal must come at once; the client should not repeat DESCRIBE after 500.

| File | First RTSP offer | Second RTSP offer (converted) |
|---|---|---|
| MP3 | `MPA/90000/2`, layer 3, 44100 Hz, 320 kbit/s | `L16/44100/2` (PCM) |
| M4A | 500 | `L16/44100/2` (PCM) |
| MP4, H.264 1080p + AAC | 500 | `x-wmf-pf` with H264, 1920x1080, 25 frames/s, 4.2 Mbit/s, no codec data; WMA profile 2, 128 kbit/s |
| `.wmv`, WVC1 + WMA | WVC1 and WMA as in the file | `wmv/1000` with WMV3 main profile, 720x576, 1.9 Mbit/s; WMA profile 2, 128 kbit/s |
| Recorded TV sample | many payload formats, see below | none seen |

- Converted items have `DLNA.ORG_PS` missing and `a=type:notstridable`: no trick play speeds. MP3 has none either.
- Recorded TV: the URL ends with `&WMDRMND=0`; the length is open (`npt=0-`). The description lists every format that could
  come: MPEG-2 video (`vnd.ms.wm-MPV/90000`) or H264 (`x-wmf-pf`), and MPEG audio layer 1 or 2, AC-3 or PCM. The payload
  type of the RTP packets tells which one it is. It also has `a=key-mgmt:wmdrm`; whether the data is encrypted is
  not known.

## References
- Local, not in this repository: captures in `C:\Dev\wmc_mcx`, SoftSled2 in `C:\Dev\SoftSled2`.
- Microsoft open specifications: MS-DTAG, MS-RXAD (pairing), MS-RRSP2 (remote rendering).
