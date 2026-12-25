# m1rdp

A Media Center session through CE's own RDP control (`mstscax.dll`). It showed for M1 that the control can
hold a session, and is now the test program for the session (M3), the user interface (M4), and the remote and sounds (M5): `core/session`
answers the control channels and asks for remote rendering, `core/splash` and `core/scene` follow the scene
data that Media Center then sends, and `platform/ce/uiplane` draws it on the display driver's UI plane.

Keyboard and remote belong to Media Center while its interface is shown (`platform/ce/remoteinput`, `core/remote`):
no key reaches Windows CE except volume and mute. **Scroll Lock** hides the interface and gives them back. Sounds of the
user interface are played (`core/sounds`, `platform/ce/soundout`). `platform/shared/mediaplayer` plays music
that the PC sends as PCM; it describes everything else in the log and refuses it. Media Center then offers the next form.
`platform/ce/graphplayer` plays the original files, sound and video, with CE's DirectShow filters (`Files=0` turns it off).

## Build
Open `m1rdp.sln` in Visual Studio 2008 with the `RaspiCE_Pi2` SDK installed and build **Release**.

## Run
1. Put `m1rdp.exe` in the folder of `m2pair.exe` on the device. `m2pair` writes `m1rdp.ini` and starts it.
   It replaces `Host`, `Port`, `User` and `Password`; other settings in the file stay.
   Or fill in `m1rdp.ini.example` by hand. The file holds a password: delete it from the card after testing.
2. Media Center covers the screen. Move around with the arrow keys, Enter and Backspace. **Ctrl+Alt+Q** ends the
   session and the program, by force after 10 s. **Scroll Lock** hides and shows the picture; the log window is
   behind it.
3. Copy `m1rdp.log` back, and `m1rdp.splash` if there is one.

With `Record=1` in `m1rdp.ini`, `m1rdp.splash` is a recording of the scene data (192 MB at most). After the session a bar
at the top of the screen says when it is still being saved; leave the drive in until it is gone. It holds everything Media Center showed,
names and pictures from the library included: keep it private. On the desktop,
`platform\win32\splashdump` prints what it contains, or draws it into bitmaps.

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
| `UI plane created` | The driver has the plane and drawing has started |
| `UI now` | Every 5 s: frames with changes and the time each took; `flip` includes waiting for the display |
| `keys:` | Time from a key press to the next scene data; a lower limit, because that data can have another reason |
| `main thread: held up` | Longest time (from 100 ms) that the thread with the RDP control did not handle messages |
| `load:` | Idle time of each processor and use by this program's threads (from 2 %) since the last such line |
| `UI data` | Time spent on received data, and how long it had to wait at most |
| `focus:` | Which window has the keyboard, when it changes. It has to be one of the RDP control |
| `splash: not drawn` | A message that `core/scene` does not support |
| `shortcuts:` | Media Center's shortcut table: command = scan codes; ... |
| `remote: ... ready` | The keyboard hook works; there is an infrared receiver |
| `remote: Guide` | A button was pressed (on the remote, or a keyboard's Windows, menu or media key) and sent to the PC |
| `focus: taking the foreground back` | Another window had come to the front |
| `remote: OK, after 3 tries` | The control refused at first; it is tried for a second |
| `remote: button 0x..` | A button that `core/remote` does not know |
| `sounds:` | In the summary: sounds played and failed |
| `media: *** audio: ...`, `video:` | What the PC offers for the item: codec, size, rate. The lines after it are the full answer, without the title |
| `media: http: *** file of ...` | An original file: size, kind, and whether its index is at the end |
| `media: http: request ...` | What CE's filters read from it, and how much they got; the first 40 |
| `media: RenderFile 0x...` | The DirectShow graph; 0x0000.... = it can be played. After it the filters and what goes between them |
| `media: diagnosis: ...` | The graph could not be built: how far it gets step by step |
| `splash: told Media Center the size of the video` | Only then it draws the video |
| `media: video (...) to (...)` | Which part of the video is shown, and where on the screen. First our own guess, then what Media Center wants |
| `media: running after` | Time from Start until the graph runs |
| `media: ... packet of ...` | The first three RTP packets of a stream, up to 60 bytes |
| `media: ... frame at ...` | The first two frames, put together, before start codes are added |
| `media: Render 0x...` | The graph for video or WMA over RTSP; 0x0000.... = there are decoders for all of it |
| `media: shown by our own renderer` | The video is decoded in software. The graph is listed again after it |
| `media: PLAY: asked for speed 2 ...` | What the PC answers; the numbers for `received up to` show whether it does |
| `media: event ... of the stop, ignored` | Left over from before a seek |
| `media: collected ...` | Enough is in store, the graph runs |
| `media: run out at ...` | The PC sends slower than it plays: a pause until more has come |
| `media: enough for ...` | More than a minute is in store: the PC pauses |
| `remote: ..., for the player` | Fast forward, Rewind, or Play after them: Media Center does not get the button |
| `qos: ...` | Windows wants to measure the network before a medium starts; the first three times. The summary has the number |
| `media: scanning from ...` | Fast forward or rewind, with its speed |
| `media: playing: ...` | Every 10 s: position, sound waiting, speed of the PC's data (100 % is right), lost packets, interruptions |
| `event ... answered: 0x00000000` | The PC has accepted our word that the sound has started or ended |
| `UI in total` | In the summary at the end: frame times of the whole session |

`m1rdp.ini.example` explains the settings. The log never contains the password, but it does contain the
host address and user name.
