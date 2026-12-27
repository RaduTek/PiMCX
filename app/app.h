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
// setupui.cpp     the setup screens: thread, settings, what they do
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
#include "../core/setupflow.h"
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
#define WM_APP_NETWORK      (WM_APP + 11)   // other IP settings; wParam: error, or 0
#define WM_APP_SETUP        (WM_APP + 10)   // wParam: SetupAction
#define WM_APP_REPLAY       (WM_APP + 9)    // from the replay: size and address of data; 0 at the end

#define TIMER_ALIVE         1
#define TIMER_CLOSE         2
#define TIMER_HELLO         3
#define TIMER_FOCUS         4
#define TIMER_PRESS         5
#define TIMER_WIND          6
#define TIMER_NETWORK       7
#define TIMER_VOLUME        8
#define TIMER_VOLUME_SAVE   9

#define HOTKEY_EXIT         1
#define HOTKEY_MUTE         2
#define HOTKEY_QUIETER      3
#define HOTKEY_LOUDER       4

//--- pimcx.cpp
extern HWND g_hMain;
void ShowBlack(void);
// Whether keyboard and remote are Media Center's alone: while the user interface
// is shown. Scroll Lock hides it and gives them back to CE. From any thread.
BOOL Exclusive(void);
void ExitMediaCenter(void);                     // to the start screen
void Reveal(void);                              // Media Center is ready: its picture instead of the setup screens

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

//--- volume.cpp
void VolumeStart(void);
void VolumeStop(void);
void VolumeKey(int key, LPARAM lParam);         // WM_HOTKEY
void VolumeTimer(WPARAM timer);

//--- panels.cpp
void OsdShowVolume(int level, BOOL fMuted);     // for a moment
void OsdShowNotice(void);                       // that the power button has to be pressed again
void OsdHideNotice(void);
BOOL OsdNoticeShown(void);
BOOL OsdMoves(void);                            // something of it is shown; from any thread
RasterOverlay *OsdNew(void);                    // for one drawing thread

//--- settings.cpp
struct Settings
{
    WCHAR host[128], user[128], domain[128], password[256];
    int port, width, height;
    int compress;                               // of the RDP connection; -1: as the control wants
    BOOL wrap, record, display, sounds, files;
    BOOL skip;                                  // Rewind and Fast forward skip instead of winding
    BOOL opengl;                                // FALSE: draws in software
    BOOL connect;                               // to the known PC when the program starts
    BOOL compare;                               // -compare: draws both ways and compares
    char caps[256];                             // "" = SESSION_DEFAULT_CAPS
};
extern Settings g_settings;
BOOL HasDesktop(void);                          // FALSE: started instead of one, in the image of os/PiMCX
void StartAgain(void);                          // another copy, which waits for the end of this one
void ExePath(const WCHAR *name, WCHAR *path);   // of a file next to the program, or in \PiMCX if that is in the image; MAX_PATH characters
BOOL ReadSettings(void);                        // FALSE: nothing to connect with
BOOL WriteChoices(void);                        // settings.ini, what the setup screens can change

//--- pairthread.cpp
#define PAIR_KEY            1                   // lParam: std::string *, the setup key; empty: paired
#define PAIR_CREDENTIALS    2                   // pimcx.ini has been written
#define PAIR_NO_IDENTITY    3
#define PAIR_NO_NETWORK     4
#define PAIR_NETWORK        5                   // it is back, or another one
BOOL PairStart(BOOL fPairAgain);
void PairStop(void);
void PairNetwork(void);                         // the network was away: opens its ports again
void PairForget(void);                          // the PC and its credentials; between PairStop and PairStart

//--- replay.cpp
BOOL ReplayStart(const WCHAR *path);
void ReplayStop(void);

//--- setupui.cpp
BOOL SetupStart(HWND hWindow);                  // which covers the screen; nothing is shown yet
void SetupStop(void);                           // before the window goes
void SetupShow(BOOL fShow);                     // FALSE: returns when the window is free
BOOL SetupShown(void);                          // from any thread
void SetupWake(void);                           // something has to be drawn; from any thread
void SetupTell(SetupEvent event, const std::string &text, int code);    // from any thread
void SetupSetPc(const std::string &name);       // UTF-8; "": none is known
void SetupKey(WPARAM key);                      // WM_KEYDOWN
void SetupChar(WPARAM c);                       // WM_CHAR

//--- rdpcontrol.cpp
BOOL RdpCreate(HWND hView);                     // the control, as large as the window
void RdpDestroy(void);
BOOL RdpConnect(void);                          // clears the password in g_settings
void RdpDisconnect(void);
BOOL RdpLoggedOn(void);                         // the PC has accepted the credentials
LONG RdpEndReason(void);                        // of the last connection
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
BOOL SessionSilent(void);                       // the PC is gone: ask every ALIVE_MS, TRUE once
void SessionSend(LPARAM item);
void SessionHello(void);                        // TIMER_HELLO
void SessionLogState(void);                     // every some seconds
void SessionLogSummary(void);
void SessionStop(void);
BOOL SessionHidden(void);                       // its picture is not shown yet, see Reveal. From any thread
void SessionReveal(void);
unsigned long SessionEndReason(void);           // of ShellDisconnect; 0: there was none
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
void PlaybackIgnorePause(void);                 // the next one, if it comes soon
void PlaybackVolume(unsigned long volume);
unsigned long PlaybackDuration(void);
unsigned long PlaybackPosition(void);
void PlaybackOpened(WPARAM ok, LPARAM number);
void PlaybackEvent(WPARAM kind, LPARAM number);
bool PlaybackWind(int direction);               // false: the button is only for Media Center
bool PlaybackWinding(void);                     // because of PlaybackWind
bool PlaybackPlaying(void);                     // or winding
bool PlaybackSkip(long ms);                     // from here; false: nothing plays
bool PlaybackHasSpeeds(void);                   // Media Center winds it itself
bool PlaybackIsFile(void);                      // played by CE's filters, not as PCM
bool PlaybackWindingVideo(void);
unsigned long PlaybackQosConnections(void);

//--- appinput.cpp
void InputStart(void);
void InputStop(void);
void InputStartRemote(void);                    // keyboard hook and infrared receiver
void InputStopRemote(void);
void InputRemote(WPARAM what, LPARAM value);
void InputTest(BOOL fTest);                     // buttons only go to SetupTell
BOOL InputTestKey(WPARAM key);                  // WM_KEYDOWN; whether there is a test
void InputSendPresses(void);                    // TIMER_PRESS
void InputWindTimer(void);                      // TIMER_WIND
void InputCheckFocus(HWND hView);               // the window of the RDP control
void InputPing(DWORD tick);
void InputExit(void);                           // as the exit keys
BOOL InputExitAsked(void);                      // by either
void InputKeyAnswered(void);
void InputLogKeys(void);

#endif
