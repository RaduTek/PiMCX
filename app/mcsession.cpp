/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// mcsession.cpp - a Media Center session: what comes and goes on its channels, see app.h
//
// core/session answers the control channels, core/splash and core/scene follow the scene data,
// and platform/ce/uiplane draws it on the display driver's UI plane. core/sounds and
// platform/ce/soundout play the sounds of the user interface.
//
#define _CRT_SECURE_NO_DEPRECATE
#include "app.h"
#include <stdio.h>
#include <string.h>
#include "../core/sounds.h"
#include "../core/splash.h"
#include "../platform/ce/filewriter.h"
#include "../platform/ce/soundout.h"

#define HELLO_MS            10000           // see SessionHello
#define MAX_RECORD_BYTES    (192 * 1024 * 1024)
#define MAX_RECORD_WAITING  (32 * 1024 * 1024)  // in memory
#define PDU_HEADER_SIZE     8
#define PDU_FLAGS           0x13            // first | last | show protocol

typedef struct {
    DWORD received;
    DWORD bytes;
    DWORD sent;
} CHANNELSTATE;

typedef struct {
    int channel;
    std::string data;
} SENDITEM;

static CHANNELSTATE s_state[CHANNEL_COUNT];
static volatile DWORD s_connectedTick;
static FileWriter s_record;         // scene data, for platform/win32/splashdump
static DWORD s_recorded;
static BOOL s_fReplay;              // there is no PC: nothing is sent

UiPlane g_plane;                    // while it runs, s_splash and s_scene are its own

// Queues data. It is sent from the message loop, not from inside the control's
// event.
static void QueueSend(int channel, const std::string &data)
{
    SENDITEM *p;

    if (s_fReplay) return;
    p = new SENDITEM;
    p->channel = channel;
    if (g_settings.wrap && channel != CHANNEL_SPLASH) {
        // CHANNEL_PDU_HEADER, little-endian: message length, flags
        p->data.assign(PDU_HEADER_SIZE, 0);
        p->data[0] = (char)data.size();
        p->data[1] = (char)(data.size() >> 8);
        p->data[4] = PDU_FLAGS;
    }
    p->data += data;
    if (!PostMessage(g_hMain, WM_APP_SEND, 0, (LPARAM)p)) delete p;
}

void SessionSend(LPARAM item)
{
    SENDITEM *p = (SENDITEM *)item;
    const char *channel = SESSION_CHANNEL_NAMES[p->channel];
    HRESULT hr = RdpSend(channel, p->data);

    if (SUCCEEDED(hr)) s_state[p->channel].sent++;
    else Log("ERROR %s: sending %u bytes: hr=0x%08lX", channel, (unsigned)p->data.size(), hr);
    delete p;
}

class CHost : public SessionHost, public SplashHost
{
public:
    void SendReply(int channel, const std::string &data) { QueueSend(channel, data); }
    void OnShellActive() { Log("*** ShellIsActive: Media Center's shell is running"); }
    void OnShellDisconnect(unsigned long reason)
    {
        Log("*** ShellDisconnect: reason %lu (2 = initialization error, 15 = closed by the user)", reason);
    }
    void OnLog(const std::string &text) { Log("%s", text.c_str()); }
    bool OnOpenMedia(const std::string &url) { return PlaybackOpen(url); }
    void OnCloseMedia() { PlaybackClose(); }
    long OnStartMedia(long ms, long rate) { return PlaybackPlay(ms, rate); }
    void OnPauseMedia() { PlaybackPause(); }
    unsigned long MediaDuration() { return PlaybackDuration(); }
    unsigned long MediaPosition() { return PlaybackPosition(); }
    void OnVolume(unsigned long volume) { PlaybackVolume(volume); }
    void SendSplash(const std::string &data) { QueueSend(CHANNEL_SPLASH, data); }
    // Comes from the drawing thread, which must not wait for the window
    void OnSplashLog(const std::string &text) { LogPost("splash: ", text); }
};

static CHost s_sessionHost;
static Session s_session;
static Splash s_splash;
static Scene s_scene;
static Sounds s_sounds;                     // belongs to g_plane, too
static SoundOut s_soundOut;
static UiPlaneStats s_total;

static void LogFrames(const char *when, const UiPlaneStats &s)
{
    if (s.frames == 0) return;
    Log("UI %s: %lu frames, on average %.1f ms (draw %.1f, copy %.1f, flip %.1f), worst %.1f ms, %lu over 16 ms, %lu over 33 ms; %u items", when, s.frames,
        (s.drawMs + s.copyMs + s.flipMs) / s.frames, s.drawMs / s.frames, s.copyMs / s.frames, s.flipMs / s.frames,
        s.worstMs, s.over16, s.over33, (unsigned)s.items);
}

static UiPlaneStats TakeFrames(void)
{
    UiPlaneStats s = g_plane.TakeStats();

    LogFrames("now", s);
    s_total.frames += s.frames;
    s_total.drawMs += s.drawMs;
    s_total.copyMs += s.copyMs;
    s_total.flipMs += s.flipMs;
    s_total.over16 += s.over16;
    s_total.over33 += s.over33;
    if (s.worstMs > s_total.worstMs) s_total.worstMs = s.worstMs;
    s_total.items = s.items;
    if (s.parseMs != 0) Log("UI data: %lu ms of work, waited up to %lu ms", s.parseMs, s.longestWaitMs);
    return s;
}

void SessionStart(void)
{
    SessionSettings settings;
    char host[128];

    memset(s_state, 0, sizeof(s_state));
    s_total = UiPlaneStats();
    WideCharToMultiByte(CP_ACP, 0, g_settings.host, -1, host, sizeof(host), NULL, NULL);
    settings.hostAddress = host;
    settings.caps = g_settings.caps;
    s_session.Init(&s_sessionHost, settings);
    s_splash.Init(&s_sessionHost, s_session.HasCap("BIG"));
    s_scene.Init(&s_splash, &s_sessionHost);
    s_sounds.Init(&s_soundOut, &s_sessionHost);
    s_splash.SetSink(&s_scene, &s_sounds);
    if (g_settings.sounds && !s_soundOut.Start()) Log("ERROR no thread for sounds (%lu)", GetLastError());
}

void SessionStartReplay(void)
{
    s_fReplay = TRUE;
    g_settings.record = FALSE;
    if (g_settings.caps[0] == 0) strcpy(g_settings.caps, SESSION_DEFAULT_CAPS);
    SessionStart();
    SessionConnected();
}

// Records: milliseconds and size (4 bytes each, little-endian), data
static void Record(const BYTE *p, DWORD size)
{
    WCHAR path[MAX_PATH];
    DWORD header[2];
    std::string item;

    if (!g_settings.record) return;
    if (!s_record.IsOpen()) {
        ExePath(L"pimcx.splash", path);
        if (!s_record.Open(path, THREAD_PRIORITY_LOWEST)) {
            Log("ERROR cannot write pimcx.splash");
            g_settings.record = FALSE;
            return;
        }
    }
    header[0] = LogTime();
    header[1] = size;
    item.assign((const char *)header, 8);
    item.append((const char *)p, size);
    s_record.Write(item, false);
    s_recorded += 8 + size;
    if (s_recorded > MAX_RECORD_BYTES || s_record.Waiting() > MAX_RECORD_WAITING) {
        Log("recording stopped after %lu bytes%s", s_recorded,
            s_recorded > MAX_RECORD_BYTES ? "" : ": the drive is too slow");
        g_settings.record = FALSE;
    }
}

void SessionData(const char *channel, const BYTE *data, size_t size)
{
    int i;

    for (i = 0; i < CHANNEL_COUNT; i++) if (_stricmp(channel, SESSION_CHANNEL_NAMES[i]) == 0) break;
    if (i == CHANNEL_COUNT) {
        Log("data on unknown channel %s, %u bytes", channel, (unsigned)size);
        return;
    }
    if (s_state[i].received++ == 0) Log("*** first data on %s", channel);
    s_state[i].bytes += (DWORD)size;
    if (i == CHANNEL_SPLASH) {
        InputKeyAnswered();
        Record(data, (DWORD)size);
        if (s_connectedTick == 0) return;       // the end has been handled already
        if (!g_plane.Running() && !g_plane.Start(&s_splash, &s_scene, g_settings.width, g_settings.height, g_settings.display != FALSE))
            Log("ERROR %s (%lu)", g_plane.Error(), GetLastError());
        if (s_state[i].received == 1 && g_settings.display) {
            if (g_plane.Error()[0] != 0) Log("ERROR %s", g_plane.Error());
            else Log("UI plane created; Scroll Lock hides and shows it, Ctrl+Alt+Q exits");
        }
        g_plane.Receive(data, size);
    } else {
        s_session.Receive(i, data, size);
    }
}

void SessionConnected(void)
{
    s_connectedTick = GetTickCount() | 1;       // never 0
    if (s_session.HasCap("RUI")) SetTimer(g_hMain, TIMER_HELLO, HELLO_MS, NULL);
}

void SessionDisconnected(void)
{
    s_connectedTick = 0;
    if (g_plane.Running()) {
        TakeFrames();
        g_plane.Stop();
    }
    s_soundOut.Stop();
    PlaybackClose();
    ShowBlack();
}

BOOL SessionIsConnected(void) { return s_connectedTick != 0; }
DWORD SessionSeconds(void) { return s_connectedTick != 0 ? (GetTickCount() - s_connectedTick) / 1000 : 0; }

BOOL SessionUsed(void)
{
    int i;

    for (i = 0; i < CHANNEL_COUNT; i++) if (s_state[i].received != 0) return TRUE;
    return FALSE;
}

// Normally the PC speaks first on splash and we answer. If it waits for us, as
// the specification says, start ourselves.
void SessionHello(void)
{
    KillTimer(g_hMain, TIMER_HELLO);
    if (s_connectedTick == 0 || s_state[CHANNEL_SPLASH].received != 0) return;
    Log("nothing on splash yet, sending our handshake first");
    if (g_plane.Start(&s_splash, &s_scene, g_settings.width, g_settings.height, g_settings.display != FALSE))
        g_plane.SayHello();
}

void SessionLogState(void)
{
    UiPlaneStats now;

    if (s_connectedTick == 0) return;
    now = TakeFrames();
    InputLogKeys();
    LogLoad();
    Log("connected for %lu s; heartbeats %lu; scene: %lu KB, %lu messages, %u objects, %u KB of data, %u KB waiting",
        SessionSeconds(), s_session.Heartbeats(), s_state[CHANNEL_SPLASH].bytes / 1024, now.messages,
        (unsigned)now.objects, (unsigned)(now.dataBytes / 1024), (unsigned)(now.waitingBytes / 1024));
}

void SessionLogSummary(void)
{
    Splash::Counts::const_iterator it;
    int i;

    Log("---- summary ----");
    for (i = 0; i < CHANNEL_COUNT; i++) {
        Log("%s: %lu messages, %lu bytes received; %lu sent", SESSION_CHANNEL_NAMES[i],
            s_state[i].received, s_state[i].bytes, s_state[i].sent);
    }
    Log("scene: %lu buffers, %lu messages, %u objects; heartbeats: %lu", s_splash.Buffers(),
        s_splash.Messages(), (unsigned)s_splash.Objects(), s_session.Heartbeats());
    for (it = s_splash.MessageCounts().begin(); it != s_splash.MessageCounts().end(); ++it)
        Log("  %6lu x %s %ld", it->second, it->first.first.c_str(), it->first.second);
    LogFrames("in total", s_total);
    Log("sounds: %lu played, %ld failed (last error %u), opening the device took up to %lu ms", s_sounds.Played(),
        s_soundOut.Failed(), (unsigned)s_soundOut.LastError(), s_soundOut.SlowestOpenMs());
    Log("qos: %lu connections", PlaybackQosConnections());
    Log("M4 user interface drawn: %s", s_total.frames != 0 ? "YES" : "NO");
}

void SessionStop(void)
{
    g_plane.Stop();
    s_soundOut.Stop();
}

void SessionMediaOpened(bool ok) { s_session.OpenMediaDone(ok); }
void SessionMediaEvent(MediaEventKind kind) { s_session.MediaEvent(kind); }
size_t SessionRecordWaiting(void) { return s_record.Waiting(); }
void SessionRecordClose(void) { s_record.Close(); }
