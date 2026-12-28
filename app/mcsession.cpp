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
#define _CRT_SECURE_NO_DEPRECATE 1
#include "app.h"
#include <stdio.h>
#include <string.h>
#include "../core/sounds.h"
#include "../core/splash.h"
#include "../platform/ce/filewriter.h"
#include "../platform/ce/soundout.h"

#define HELLO_MS            10000           // see SessionHello
#define SILENT_CHECKS       5               // every ALIVE_MS, see SessionSilent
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
static volatile BOOL s_fHidden;      // draws nothing yet: Media Center is not ready
static unsigned long s_endReason;
static int s_silentChecks;                  // since the last data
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
    void OnShellActive() { Log("*** ShellIsActive: Media Center's shell is running"); Reveal(); }
    void OnShellDisconnect(unsigned long reason)
    {
        Log("*** ShellDisconnect: reason %lu (2 = initialization error, 15 = closed by the user)", reason);
        s_endReason = reason;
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
    if (s.intervals != 0) Log("UI %s: %.1f frames/s while something moves", when, s.intervals * 1000.0 / s.intervalMs);
    if (g_plane.OpenGl()) {
        Log("UI %s: %.1f draw calls per frame; %lu images uploaded, %lu KB in %.0f ms; %u textures, %u KB", when,
            (double)s.gl.draws / s.frames, s.gl.uploads, s.gl.uploadBytes / 1024, s.gl.uploadMs, (unsigned)s.gl.textures,
            (unsigned)(s.gl.textureBytes / 1024));
        if (s.notDrawn != 0) Log("ERROR UI: %lu times something could not be drawn completely", s.notDrawn);
    }
    if (s.compared != 0) Log("UI %s: %lu pictures compared with software: difference %.3f on average, %.3f at most (of 255); up to %.2f %% of the pixels far off",
        when, s.compared, s.difference / s.compared, s.worstDifference, s.farPixels * 100);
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
    s_total.intervals += s.intervals;
    s_total.intervalMs += s.intervalMs;
    s_total.gl.draws += s.gl.draws;
    s_total.gl.uploads += s.gl.uploads;
    s_total.gl.uploadBytes += s.gl.uploadBytes;
    s_total.gl.uploadMs += s.gl.uploadMs;
    s_total.gl.textures = s.gl.textures;
    s_total.gl.textureBytes = s.gl.textureBytes;
    s_total.notDrawn = s.notDrawn;
    s_total.compared += s.compared;
    s_total.difference += s.difference;
    if (s.worstDifference > s_total.worstDifference) s_total.worstDifference = s.worstDifference;
    if (s.farPixels > s_total.farPixels) s_total.farPixels = s.farPixels;
    if (s.parseMs != 0) Log("UI data: %lu ms of work, waited up to %lu ms", s.parseMs, s.longestWaitMs);
    return s;
}

void SessionStart(void)
{
    SessionSettings settings;
    char host[128];

    memset(s_state, 0, sizeof(s_state));
    s_endReason = 0;
    s_silentChecks = 0;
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

// While hidden it only follows the data; the PC waits for the answers
static bool StartPlane(void)
{
    static RasterOverlay *s_osd;

    if (g_plane.Running()) return true;
    if (s_osd == NULL) s_osd = OsdNew();
    s_scene.SetOverlay(s_osd);
    if (!g_plane.Start(&s_splash, &s_scene, g_settings.width, g_settings.height, g_settings.display && !s_fHidden)) {
        Log("ERROR %s (%lu)", g_plane.Error(), GetLastError());
        return false;
    }
    if (!g_settings.display || s_fHidden) return true;
    if (g_plane.Error()[0] != 0) Log("ERROR %s", g_plane.Error());
    else if (g_plane.OpenGl()) Log("the UI is drawn with OpenGL ES");
    else Log("the UI is drawn in software%s%s", g_plane.GlError()[0] != 0 ? ": " : "", g_plane.GlError());
    if (g_plane.Error()[0] == 0) Log("UI plane created; Scroll Lock hides and shows it, Ctrl+Alt+Q exits");
    return true;
}

BOOL SessionHidden(void) { return s_fHidden; }
unsigned long SessionEndReason(void) { return s_endReason; }

void SessionReveal(void)
{
    BOOL fRunning = g_plane.Running();

    s_fHidden = FALSE;
    if (!fRunning) return;
    g_plane.Stop(true);
    StartPlane();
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
    s_silentChecks = 0;
    if (i == CHANNEL_SPLASH) {
        InputKeyAnswered();
        Record(data, (DWORD)size);
        if (s_connectedTick == 0) return;       // the end has been handled already
        StartPlane();
        g_plane.Receive(data, size);
    } else {
        s_session.Receive(i, data, size);
    }
}

void SessionConnected(void)
{
    s_fHidden = SetupShown();
    s_connectedTick = GetTickCount() | 1;       // never 0
    // Received data and key presses both come as messages of this thread. While the RDP control
    // decrypts with the same priority they pile up, and a key waits for seconds on a Pi 1.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    SetupTell(EVENT_PHASE, "", PHASE_SIGN_IN);
    if (s_session.HasCap("RUI")) SetTimer(g_hMain, TIMER_HELLO, HELLO_MS, NULL);
}

static void SaveCompared(void)
{
    WCHAR gl[MAX_PATH], software[MAX_PATH];

    ExePath(L"compare-gl.bmp", gl);
    ExePath(L"compare-software.bmp", software);
    if (g_plane.SaveCompared(gl, software)) Log("the most different pictures are in compare-gl.bmp and compare-software.bmp");
}

void SessionDisconnected(void)
{
    s_connectedTick = 0;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    if (g_plane.Running()) {
        TakeFrames();
        g_plane.Stop();
        if (g_settings.compare) SaveCompared();
    }
    s_fHidden = FALSE;
    s_soundOut.Stop();
    PlaybackClose();
}

BOOL SessionIsConnected(void) { return s_connectedTick != 0; }
DWORD SessionSeconds(void) { return s_connectedTick != 0 ? (GetTickCount() - s_connectedTick) / 1000 : 0; }

BOOL SessionUsed(void)
{
    int i;

    for (i = 0; i < CHANNEL_COUNT; i++) if (s_state[i].received != 0) return TRUE;
    return FALSE;
}

// The RDP control does not notice that the PC has lost its power or has closed the connection
// without a word. Media Center sends a heartbeat every 5 s, but not before its shell runs.
// Counts the checks instead of the time: while this thread hangs, there are none.
BOOL SessionSilent(void)
{
    if (s_connectedTick == 0 || s_session.Heartbeats() == 0) return FALSE;
    return ++s_silentChecks == SILENT_CHECKS;
}

// Normally the PC speaks first on splash and we answer. If it waits for us, as
// the specification says, start ourselves.
void SessionHello(void)
{
    KillTimer(g_hMain, TIMER_HELLO);
    if (s_connectedTick == 0 || s_state[CHANNEL_SPLASH].received != 0) return;
    Log("nothing on splash yet, sending our handshake first");
    if (StartPlane()) g_plane.SayHello();
}

void SessionLogState(void)
{
    UiPlaneStats now;

    if (s_connectedTick == 0) return;
    now = TakeFrames();
    InputLogKeys();
    LogLoad();
    Log("connected for %lu s; heartbeats %lu; received %lu KB, %lu messages; scene: %u objects, %u KB of images, %u KB of data, %u KB waiting",
        SessionSeconds(), s_session.Heartbeats(), s_state[CHANNEL_SPLASH].bytes / 1024, now.messages,
        (unsigned)now.objects, (unsigned)(now.imageBytes / 1024), (unsigned)(now.dataBytes / 1024), (unsigned)(now.waitingBytes / 1024));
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
