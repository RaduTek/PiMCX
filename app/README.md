# pimcx

The Media Center Extender: pairs with a Media Center PC and shows its session. `app.h` lists the parts of the program;
the portable code is in `core/`, the rest of the device code in `platform/ce` and `platform/shared`.

## Build
- For quick tests on the host PC: `python tools\build.py`; with `--run` it also replaces and starts the program on the Pi.
  `--replay` measures the drawing with a recording, `--log` fetches the log.
  `--board raspi1` builds for the Pi 1.
- The image builds its own: the subproject `mcxapp` of the OS design (`os/README.md`, "The app as a subproject").

In CE's C++ library the text of a
`std::string` begins at an odd address, and copies share it without a lock: give no string to an interface that wants aligned
data (`waveOut` refuses it), and copy with `assign(data, size)` for another thread.

## Run
1. Make the identity with `PiMCXSetup.exe` on the Media Center PC (`pcsetup/README.md`). Put `pimcx.exe` in the folder with
   `device.ini`, `device.cer` and `device.key`.
2. Start it. Without a known PC (`host.ini`) it leads through the setup: type the key that it shows in Media Center under Settings,
   Extenders, Add Extender. The PC then sends its credentials, which are kept in `pimcx.ini`, and the session starts. From then on
   it connects by itself. The PC sends new credentials, with its address, each time the program starts.
3. Media Center covers the screen. **Ctrl+Alt+Q** ends the session and the program, by force after 10 s; without a desktop (the image of `os/`) the program then
   starts again. **Scroll Lock** hides
   and shows the picture and gives the keyboard back to Windows CE; with a desktop the log window is behind it.
4. When the session ends, or the PC cannot be reached, the setup screens say why. They try again by themselves if the PC did not answer
   or the connection was lost, at once when the network is back, but not after Media Center was closed there.

The program starts with its logo and what it is doing: waiting for the network, connecting, signing in, starting Media Center (Back
cancels). Without **connect at the start**, after Back and when Media Center was closed, the same screen has the buttons Connect and
Settings. Pairing, and connecting after a failure, use the pages of the setup.

All of these screens are drawn with the pixels of 1920 x 1080 if the screen has as many, otherwise, and without OpenGL ES, with
those of 1280 x 720. Places in `core/ui` are always those of 1280 x 720.

The setup screens (`core/setupflow`, drawn by `setupui.cpp`) are used with the arrows, OK and Back. They stay until Media Center says
that it is ready (`ShellIsActive`), for 3 minutes at most: before that it can show pages that do not react. In the settings:
- **extender**: connect, whether to do that at the start, replace the PC with another one (there is only one; the old one stays until the new one has accepted the key),
  forget the PC (deletes `host.ini` and the credentials).
- **network**: IP settings of the wired network, kept in the registry (`Parms/TcpIp` of the adapter) and used at once. Wi-Fi has
  pages (`core/netpages`), but no driver yet.
- **sound**: `Destination` of CEonPi's `VcAudio` driver, used from the next sound on; sounds of Media Center's menus.
- **picture**: size of Media Center's menus (`Width` and `Height`; on a Pi 3 a frame of the Start menu takes 11-17 ms to draw at 1080p,
  4-6 ms at 720p, 2-3 ms at 480p), OpenGL ES or software. **remote**: shows the name of each button; whether Rewind
  and Fast forward keep going or skip 10 s back and 30 s forward (`SkipKeys` in `settings.ini`). **power**: restart, power off, and exit if there is
  a desktop.

| Option | |
|---|---|
| `-pair` | Pairs again although a PC is known |
| `-record` | As `Record=1` in `pimcx.ini`, this time |
| `-replay [file]` | Shows a recording (default: `pimcx.splash`) without the PC, at its own pace, logs the frame times and ends. `Width` and `Height` have to be those of the recording: the data holds places on the screen, so another size does not scale it |
| `-software` | As `OpenGL=0` in `pimcx.ini`, this time. Options go before `-replay` |
| `-compare` | Draws once a second in software, too, logs how much the pictures differ, and saves the most different ones as `compare-gl.bmp` and `compare-software.bmp` (pictures of your library: keep them private) |
| `-quit` | Ends the running program. Exit code 0: gone, 1: ended by force, 2: still there. After a session this takes 6 s |

The user interface is drawn with OpenGL ES (`platform/ce/glrender`), which needs CEonPi's `libEGL.dll` with
`EglSetWindowOptions` and `libGLESv2.dll` (`BSP_GLES`). Without them it is drawn in software, at up to 30 frames a second instead of 60.

Memory on a Pi 1 (256 MB) is only just enough for the menus and a 1080p video together:

- The decoder needs 40 MB of Windows CE's memory, in pieces of 3 MB. Scrolling through pictures scatters the free
  memory, so the program takes these blocks when it starts and lends them to each video (`platform/ce/videoreserve`;
  log: `memory for videos: 21 of 21 blocks`). Fewer than 21: the memory was scattered before, restart the Pi.
  Between the program and the decoder the blocks stay with `vchiq.dll` (registry `KeepMemory`, set by the image in `os/`);
  without that the pictures can take the memory in the moment the video opens.
- The decoder needs 23 MB of the VideoCore's memory. Without them the firmware's media service hangs until the next
  restart. The textures leave 28 MB free (`platform/ce/glrender.cpp`). Menus and a video both in 1080p need
  `gpu_mem=112`, which the image sets; with 96 MB the video fails.
- CE's MP4 splitter makes each of its buffers as large as the largest frame of the file, and 49 of them: 19 MB with one
  1080p video, and the program ended when the details were opened. `LimitBuffers` (`platform/ce/graphplayer.cpp`) allows
  6 MB (log: `15 buffers of 388 KB instead of 49`); it plays with 3 buffers, too. With a 1080p video and 1080p menus
  9-18 MB stay free.
- Most pictures are kept only once: Windows CE's copy goes when the VideoCore has its own.
- A full-screen picture of the 1080p menus has 8 MB. It is received into one buffer of its size and converted in there
  (`RasterPixels`). The strings of CE's C++ library have no room to grow, so appending to one copies it every time; and
  when memory runs out, `new` returns NULL and the program ends with a Data Abort in `basic_string::_Copy`.

**Volume and mute** keys change CE's system volume, in 20 steps, and show it at the top right as Media Center does, also above videos
(`volume.cpp`, `core/osd`). The level is kept in the registry (`HKCU\ControlPanel\Volume`), mute is not; the image in `os/` starts with the highest. If CEonPi's
`voltray.exe` runs, the keys are its own and nothing is shown here.

**Power** on the remote (or the sleep key of a keyboard) during a session shows a notice at the top left; pressed again while that
is there (4 s), it ends the session and shows the start screen. The PC does not get the button.

**Rewind and Fast forward** are the player's own where Media Center cannot wind (music, most videos). As skips they are always the player's
own. In a pause a skip shows no new picture or time until Play. A video over RTSP (`.wmv`) needs 2 to 4 s to go on after a skip.

A second copy only brings the first to the front (exit code 3). With `-again` it waits for the end of the first.

Started from `\Windows` (in the image), the program keeps its files in `\PiMCX`, otherwise in its own folder.

`pimcx.ini.example` explains the settings; pairing replaces `Host`, `Port`, `User` and `Password` and keeps the others.
What is chosen in the setup screens is in `settings.ini`, which wins.
**The folder holds a private key and a password:** delete them from the card after testing.

With `Record=1` or `-record`, `pimcx.splash` is a recording of the scene data (192 MB at most). After the session a bar at the top of the
screen says when it is still being saved; leave the drive in until it is gone. It holds everything Media Center showed, names and
pictures from the library included: keep it private. `platform\win32\splashdump` prints it or draws it into bitmaps.

## Reading the log
| Line | Meaning |
|---|---|
| `pair: ...` | Pairing: requests of the PC, `*** PAIRED`, `*** CREDENTIALS received`. Never the setup key |
| `new credentials, for another attempt` | They came while connecting with the stored ones; used if those fail |
| `setup screens shown after` | From the start, or the end of a session, to the first picture, and its size |
| `setup screens: not in 1080p` | OpenGL ES refused that, and why; 1280 x 720 is tried next |
| `setup screens: ... frames/s` | When they are left: pace and time to draw while something moved, without waiting for the display |
| `the setup screens are drawn in software` | Without OpenGL ES, a few pictures a second, and why |
| `network: IP settings in use` | They have been changed in the setup screens; `the network has changed` follows |
| `new credentials before the PC has answered` | It may have another address now: connects again at once |
| `network: address after` | At the start the program waits for an address, for 20 s at most |
| `*** OnConnected` | The RDP connection works |
| `ERROR no logon after` | With a wrong password Windows waits at a logon screen. It disconnects after 30 s itself; earlier if there are newer credentials |
| `*** OnDisconnected: reason=` | 516: the PC cannot be reached. 1: we ended it, 2: the PC did |
| `*** ShellIsActive` | Media Center's shell has started |
| `*** first data on splash` | Media Center accepted `RUI` and starts remote rendering |
| `splash: handshake complete` | It accepted our handshake |
| `splash: class ...`, `splash: first ...` | Classes it uses; first message of each kind |
| `unknown call` | A call that `core/session` does not know, with its arguments |
| `connected for N s` | Every 5 s, with the amount of scene data |
| `*** ShellDisconnect` | Media Center is ending the session; the reasons are listed in MS-DSMN 2.2.1.1 |
| `the UI is drawn` | With OpenGL ES or in software, and why |
| `UI plane created` | The driver has the plane and drawing has started |
| `UI now` | Every 5 s: frames with changes and the time each took; `flip` includes waiting for the display. With OpenGL ES `worst` and `over` do not count the flip |
| `frames/s while something moves` | Pictures shown per second, without the pauses in which nothing changes |
| `draw calls per frame` | OpenGL ES: also images sent to the GPU, and what it holds (32 MB at most) |
| `keys:` | Time from a key press to the next scene data; a lower limit, because that data can have another reason |
| `main thread: held up` | Longest time (from 100 ms) that the thread with the RDP control did not handle messages |
| (`pimcx-old.log`) | The log of the run before, kept once |
| `load:` | Idle time of each processor and use by this program's threads (from 2 %) since the last such line; free memory of Windows CE and of the VideoCore ("GPU") |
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
| `remote: ..., skips` | Fast forward or Rewind as skips; `media: skip from ...` has the places |
| `media: scanning from ...` | Fast forward or rewind, with its speed |
| `media: playing: ...` | Every 10 s: position, sound waiting, speed of the PC's data (100 % is right), lost packets, interruptions |
| `event ... answered: 0x00000000` | The PC has accepted our word that the sound has started or ended |
| `UI in total` | In the summary at the end: frame times of the whole session |

The log never contains the password, but it does contain the
host address and user name.
