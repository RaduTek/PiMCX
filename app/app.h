/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// app.h - what the parts of pimcx.exe have from each other
//
// pimcx.cpp       start, windows, state: pairing, connecting, session
// pairthread.cpp  the PC finds the device, pairs and sends its credentials
// rdpcontrol.cpp  the connection, through CE's RDP control
// mcsession.cpp   the channels: Media Center's requests, scene data, sounds
// playback.cpp    music and video
// appinput.cpp    remote, keyboard, focus
// replay.cpp      a recording instead of a PC
// setuptest.cpp   example pages of the setup screens
// settings.cpp    pimcx.ini
// applog.cpp      pimcx.log and the log in the window
//
// Everything runs on the thread of the main window unless it says otherwise.
//
#ifndef PIMCX_APP_H
#define PIMCX_APP_H

#include <winsock2.h>
#include <windows.h>
#include <string>
#include "../core/session.h"
#include "../platform/ce/uiplane.h"

// Messages to the main window
#define WM_APP_SEND         (WM_APP + 1)    // to SessionSend
#define WM_APP_ENDED        (WM_APP + 2)    // the RDP control has disconnected
#define WM_APP_LOG          (WM_APP + 3)    // lParam: std::string *, from another thread
#define WM_APP_PING         (WM_APP + 4)    // to InputPing
#define WM_APP_REMOTE       (WM_APP + 5)    // see remoteinput.h
#define WM_APP_OPENED       (WM_APP + 6)    // to PlaybackOpened
#define WM_APP_MEDIA        (WM_APP + 7)    // to PlaybackEvent
#define WM_APP_PAIR         (WM_APP + 8)    // from the pairing thread: PAIR_..., value
#define WM_APP_REPLAY       (WM_APP + 9)    // from the replay: size and address of data; 0 at the end

#define TIMER_ALIVE         1
#define TIMER_CLOSE         2
#define TIMER_HELLO         3
#define TIMER_FOCUS         4
#define TIMER_PRESS         5
#define TIMER_WIND          6

//--- pimcx.cpp
extern HWND g_hMain;
void ShowBlack(void);
// Whether keyboard and remote are Media Center's alone: while the user interface
// is shown. Scroll Lock hides it and gives them back to CE. From any thread.
BOOL Exclusive(void);

//--- applog.cpp
void LogOpen(void);
void LogClose(void);
void LogWindow(HWND hList);                     // shows the lines there, too; NULL: no longer
void Log(const char *fmt, ...);
BOOL LogHr(const char *what, HRESULT hr);       // only errors; whether it is none
void LogPost(const char *prefix, const std::string &text);  // from any thread
DWORD LogTime(void);                            // milliseconds since the start
bool LogWaitWritten(DWORD ms);                  // from any thread
void LogLoad(void);                             // processors and threads since the last call

//--- settings.cpp
struct Settings
{
    WCHAR host[128], user[128], domain[128], password[256];
    int port, width, height;
    int compress;                               // of the RDP connection; -1: as the control wants
    BOOL wrap, record, display, sounds, files;
    BOOL opengl;                                // FALSE: draws in software
    BOOL compare;                               // -compare: draws both ways and compares
    char caps[256];                             // "" = SESSION_DEFAULT_CAPS
};
extern Settings g_settings;
void ExePath(const WCHAR *name, WCHAR *path);   // of a file next to the program, MAX_PATH characters
BOOL ReadSettings(void);                        // FALSE: nothing to connect with

//--- pairthread.cpp
#define PAIR_STATUS         1                   // lParam: std::string *, to show; can hold the setup key
#define PAIR_CREDENTIALS    2                   // pimcx.ini has been written
BOOL PairStart(BOOL fPairAgain);
void PairStop(void);

//--- replay.cpp
BOOL ReplayStart(const WCHAR *path);
void ReplayStop(void);

//--- setuptest.cpp
BOOL SetupTestStart(HWND hWindow);              // which covers the screen
void SetupTestKey(WPARAM key);                  // WM_KEYDOWN
void SetupTestChar(WPARAM c);                   // WM_CHAR
void SetupTestStop(void);                       // before the window goes

//--- rdpcontrol.cpp
BOOL RdpCreate(HWND hView);                     // the control, as large as the window
void RdpDestroy(void);
BOOL RdpConnect(void);                          // clears the password in g_settings
void RdpDisconnect(void);
BOOL RdpActive(void);                           // from RdpConnect until the control has disconnected
void RdpLayout(void);                           // the window has another size
HRESULT RdpSend(const char *channel, const std::string &data);
HRESULT RdpSendKeys(int count, VARIANT_BOOL *up, LONG *codes);

//--- mcsession.cpp
extern UiPlane g_plane;
void SessionStart(void);                        // before RdpConnect
void SessionStartReplay(void);                  // instead of SessionStart and RdpConnect
void SessionConnected(void);
void SessionData(const char *channel, const BYTE *data, size_t size);
void SessionDisconnected(void);
BOOL SessionIsConnected(void);                  // from any thread
BOOL SessionUsed(void);                         // the PC has sent something on a channel
DWORD SessionSeconds(void);
void SessionSend(LPARAM item);
void SessionHello(void);                        // TIMER_HELLO
void SessionLogState(void);                     // every some seconds
void SessionLogSummary(void);
void SessionStop(void);
void SessionMediaOpened(bool ok);
void SessionMediaEvent(MediaEventKind kind);
size_t SessionRecordWaiting(void);              // bytes of the recording not written yet
void SessionRecordClose(void);                  // after writing them

//--- playback.cpp
void PlaybackStart(void);                       // the port for Windows' network test
void PlaybackStop(void);
bool PlaybackOpen(const std::string &url);
void PlaybackClose(void);
long PlaybackPlay(long ms, long rate);          // the rate it takes
void PlaybackPause(void);
void PlaybackVolume(unsigned long volume);
unsigned long PlaybackDuration(void);
unsigned long PlaybackPosition(void);
void PlaybackOpened(WPARAM ok, LPARAM number);
void PlaybackEvent(WPARAM kind, LPARAM number);
bool PlaybackWind(int direction);               // false: the button is only for Media Center
bool PlaybackIsFile(void);                      // played by CE's filters, not as PCM
bool PlaybackWindingVideo(void);
unsigned long PlaybackQosConnections(void);

//--- appinput.cpp
void InputStart(void);
void InputStop(void);
void InputStartRemote(void);                    // keyboard hook and infrared receiver
void InputStopRemote(void);
void InputRemote(WPARAM what, LPARAM value);
void InputSendPresses(void);                    // TIMER_PRESS
void InputWindTimer(void);                      // TIMER_WIND
void InputCheckFocus(HWND hView);               // the window of the RDP control
void InputPing(DWORD tick);
void InputExit(void);                           // as the exit keys
void InputKeyAnswered(void);
void InputLogKeys(void);

#endif
