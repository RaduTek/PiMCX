/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// m1rdp.cpp - a Media Center session through CE's RDP control (M1, M3 to M6)
//
// Hosts mstscax.dll, connects to the PC's extender port with the credentials
// from m1rdp.ini and opens the extender's virtual channels. core/session
// answers the control channels, core/splash and core/scene follow the scene
// data, and uiplane draws it on the display driver's UI plane. core/sounds and
// soundout play the sounds, mediaplayer plays music that the PC converts, graphplayer the
// original files, core/remote and remoteinput translate the remote's buttons. Logs to the
// window and to m1rdp.log and records the scene data in m1rdp.splash (all files next to the
// exe). See README.md.
//
#define _CRT_SECURE_NO_DEPRECATE
#include <windows.h>
#include <ole2.h>
#include <olectl.h>
#include <mstsax.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <tlhelp32.h>
#include <vector>
#include "../../../core/remote.h"
#include "../../../core/session.h"
#include "../../../core/sounds.h"
#include "../../../core/splash.h"
#include "../filewriter.h"
#include "../graphplayer.h"
#include "../remoteinput.h"
#include "../soundout.h"
#include "../uiplane.h"
#include "../../shared/mediaplayer.h"
#include "../../shared/qosport.h"
#include "../../shared/waveout.h"

#define WM_APP_SEND         (WM_APP + 1)    // lParam: SENDITEM *
#define WM_APP_ENDED        (WM_APP + 2)    // the control has disconnected
#define WM_APP_PING         (WM_APP + 4)    // lParam: GetTickCount, from KeysThread
#define WM_APP_LOG          (WM_APP + 3)    // lParam: std::string *, from another thread
#define WM_APP_REMOTE       (WM_APP + 5)    // see remoteinput.h
#define WM_APP_OPENED       (WM_APP + 6)    // from s_player, lParam: s_mediaNumber; OpenMedia can be answered
#define WM_APP_MEDIA        (WM_APP + 7)    // from s_player: PlayerEvent, s_mediaNumber
#define TIMER_ALIVE         1
#define TIMER_CLOSE         2
#define TIMER_HELLO         3
#define TIMER_FOCUS         4
#define TIMER_PRESS         5
#define TIMER_WIND          6
#define FOCUS_MS            500
#define PRESS_RETRY_MS      20
#define PRESS_GIVE_UP_MS    1000            // a later answer would only surprise
#define KEYS_MS             20
#define EXIT_MS             10000           // then the exit keys end the process
#define WIND_SHOW_MS        2500            // Media Center hides the position after some seconds
#define HELLO_MS            10000           // see TIMER_HELLO
#define ALIVE_MS            5000
#define CLOSE_TIMEOUT_MS    5000
#define MAX_LOG_LINES       500             // in the window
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

static HWND s_hMain, s_hView, s_hList;
static HWND s_hBlack;               // covers the desktop below the video, see ShowBlack
static void ShowBlack(void);
static HANDLE s_hKeysEnd;
static volatile BOOL s_fExitKeys;
static FileWriter s_log, s_record;  // the second: scene data, for platform/win32/splashdump
static DWORD s_startTick, s_connectedTick;
static BOOL s_fConnecting, s_fClosing;
static CHANNELSTATE s_state[CHANNEL_COUNT];

static WCHAR s_hostName[128], s_user[128], s_domain[128], s_password[256];
static int s_port = 3390, s_width = 1280, s_height = 720;
static BOOL s_fWrap = TRUE;
static int s_compress = -1;         // of the RDP connection; -1: as the control wants
static char s_caps[256];             // "" = SESSION_DEFAULT_CAPS
static BOOL s_fRecord = FALSE, s_fDisplay = TRUE, s_fSounds = TRUE, s_fFiles = TRUE;
static DWORD s_recorded;

static IUnknown *s_pControl;
static IMsRdpClient *s_pClient;
static IMsRdpClientNonScriptable *s_pKeys;
static IOleObject *s_pOle;
static IOleInPlaceObject *s_pInPlace;
static IConnectionPoint *s_pPoint;
static DWORD s_cookie;

//------------------------------------------------------------------------------
// Log

static void Log(const char *fmt, ...)
{
    char text[640];
    WCHAR wide[640];
    DWORD t = GetTickCount() - s_startTick;
    int n, len;
    va_list args;

    n = _snprintf(text, sizeof(text) - 3, "%6lu.%03lu ", t / 1000, t % 1000);
    va_start(args, fmt);
    len = _vsnprintf(text + n, sizeof(text) - 3 - n, fmt, args);
    va_end(args);
    len = (len < 0) ? (int)sizeof(text) - 3 : n + len;
    text[len] = 0;

    if (s_hList != NULL) {
        MultiByteToWideChar(CP_ACP, 0, text, -1, wide, 640);
        wide[639] = 0;
        if (SendMessage(s_hList, LB_GETCOUNT, 0, 0) >= MAX_LOG_LINES)
            SendMessage(s_hList, LB_DELETESTRING, 0, 0);
        n = (int)SendMessage(s_hList, LB_ADDSTRING, 0, (LPARAM)wide);
        SendMessage(s_hList, LB_SETTOPINDEX, n, 0);
    }
    text[len++] = '\r';
    text[len++] = '\n';
    s_log.Write(std::string(text, len), true);
}

static BOOL LogHr(const char *what, HRESULT hr)
{
    if (FAILED(hr)) Log("ERROR %s: hr=0x%08lX", what, hr);
    return SUCCEEDED(hr);
}

//------------------------------------------------------------------------------
// Settings: name=value lines

static void ExePath(const WCHAR *name, WCHAR *path)
{
    WCHAR *p;

    GetModuleFileName(NULL, path, MAX_PATH);
    p = wcsrchr(path, L'\\');
    p = (p != NULL) ? p + 1 : path;
    wcsncpy(p, name, MAX_PATH - (p - path));
    path[MAX_PATH - 1] = 0;
}

static void SetText(WCHAR *dst, int cch, const char *value)
{
    if (MultiByteToWideChar(CP_UTF8, 0, value, -1, dst, cch) == 0)
        MultiByteToWideChar(CP_ACP, 0, value, -1, dst, cch);
    dst[cch - 1] = 0;
}

static UiPlane s_plane;             // while it runs, s_splash and s_scene are its own

static void Setting(const char *name, const char *value)
{
    if (_stricmp(name, "Host") == 0) SetText(s_hostName, 128, value);
    else if (_stricmp(name, "User") == 0) SetText(s_user, 128, value);
    else if (_stricmp(name, "Domain") == 0) SetText(s_domain, 128, value);
    else if (_stricmp(name, "Password") == 0) SetText(s_password, 256, value);
    else if (_stricmp(name, "Port") == 0) s_port = atoi(value);
    else if (_stricmp(name, "Width") == 0) s_width = atoi(value);
    else if (_stricmp(name, "Height") == 0) s_height = atoi(value);
    else if (_stricmp(name, "Compress") == 0) s_compress = atoi(value) != 0;
    else if (_stricmp(name, "Threads") == 0) {
        s_plane.SetThreads(atoi(value));
        Log("drawing threads: %d (0 = one per processor)", atoi(value));
    }
    else if (_stricmp(name, "Wrap") == 0) s_fWrap = atoi(value) != 0;
    else if (_stricmp(name, "Caps") == 0) {
        strncpy(s_caps, value, sizeof(s_caps) - 1);
        s_caps[sizeof(s_caps) - 1] = 0;
    }
    else if (_stricmp(name, "Record") == 0) s_fRecord = atoi(value) != 0;
    else if (_stricmp(name, "Sounds") == 0) s_fSounds = atoi(value) != 0;
    else if (_stricmp(name, "Files") == 0) s_fFiles = atoi(value) != 0;
    else if (_stricmp(name, "Display") == 0) s_fDisplay = atoi(value) != 0;
    else Log("m1rdp.ini: unknown setting \"%.32s\" ignored", name);
}

static BOOL ReadSettings(void)
{
    WCHAR path[MAX_PATH];
    char buf[4096], *line, *next, *eq;
    HANDLE h;
    DWORD cb = 0;

    ExePath(L"m1rdp.ini", path);
    h = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        Log("ERROR cannot open %ls (error %lu)", path, GetLastError());
        return FALSE;
    }
    ReadFile(h, buf, sizeof(buf) - 1, &cb, NULL);
    CloseHandle(h);
    buf[cb] = 0;

    line = buf;
    if (cb >= 3 && memcmp(buf, "\xEF\xBB\xBF", 3) == 0) line += 3;
    for (; line != NULL; line = next) {
        next = strchr(line, '\n');
        if (next != NULL) *next++ = 0;
        line[strcspn(line, "\r")] = 0;
        if (line[0] == ';' || line[0] == 0) continue;
        eq = strchr(line, '=');
        if (eq == NULL) continue;
        *eq = 0;
        Setting(line, eq + 1);
    }
    memset(buf, 0, sizeof(buf));

    if (s_hostName[0] == 0 || s_user[0] == 0 || s_password[0] == 0) {
        Log("ERROR m1rdp.ini needs Host, User and Password");
        return FALSE;
    }
    Log("host %ls port %d, %dx%d, wrap %d (password not logged)", s_hostName, s_port,
        s_width, s_height, s_fWrap);
    if (s_caps[0] == 0) strcpy(s_caps, SESSION_DEFAULT_CAPS);
    Log("capabilities: %s", s_caps);
    return TRUE;
}

//------------------------------------------------------------------------------
// Channels

// Queues data. It is sent from the message loop, not from inside the control's
// event.
static void QueueSend(int channel, const std::string &data)
{
    SENDITEM *p = new SENDITEM;

    p->channel = channel;
    if (s_fWrap && channel != CHANNEL_SPLASH) {
        // CHANNEL_PDU_HEADER, little-endian: message length, flags
        p->data.assign(PDU_HEADER_SIZE, 0);
        p->data[0] = (char)data.size();
        p->data[1] = (char)(data.size() >> 8);
        p->data[4] = PDU_FLAGS;
    }
    p->data += data;
    if (!PostMessage(s_hMain, WM_APP_SEND, 0, (LPARAM)p)) delete p;
}

static void SendQueued(SENDITEM *p)
{
    WCHAR channel[16];
    BSTR name, data;
    HRESULT hr = E_OUTOFMEMORY;

    if (s_pClient != NULL) {
        MultiByteToWideChar(CP_ACP, 0, SESSION_CHANNEL_NAMES[p->channel], -1, channel, 16);
        name = SysAllocString(channel);
        data = SysAllocStringByteLen(p->data.data(), (UINT)p->data.size());
        if (name != NULL && data != NULL) hr = s_pClient->SendOnVirtualChannel(name, data);
        SysFreeString(name);
        SysFreeString(data);
        if (SUCCEEDED(hr)) s_state[p->channel].sent++;
        else Log("ERROR %s: sending %u bytes: hr=0x%08lX", SESSION_CHANNEL_NAMES[p->channel],
            (unsigned)p->data.size(), hr);
    }
    delete p;
}

static WaveOut s_music;             // belongs to s_player
static MediaPlayer s_player;        // RTSP: music as PCM
static GraphPlayer s_graph;         // HTTP: original files; RTSP: Windows Media
static std::string s_mediaUrl;
static BOOL s_fGraph;               // which of them has the medium
static LONG s_mediaNumber;          // changes only while no medium is open

static void CloseMedia(void)
{
    s_player.Close();
    s_graph.Close();
}

class CHost : public SessionHost, public SplashHost, public GraphPlayerHost, public QosPortHost
{
public:
    void SendReply(int channel, const std::string &data) { QueueSend(channel, data); }
    void OnShellActive() { Log("*** ShellIsActive: Media Center's shell is running"); }
    void OnShellDisconnect(unsigned long reason)
    {
        Log("*** ShellDisconnect: reason %lu (2 = initialization error, 15 = closed by the user)", reason);
    }
    void OnLog(const std::string &text) { Log("%s", text.c_str()); }
    bool OnOpenMedia(const std::string &url)
    {
        CloseMedia();
        s_mediaNumber++;
        s_mediaUrl = url;
        s_fGraph = url.compare(0, 5, "http:") == 0;
        if (!s_fGraph) return s_player.Open(url, &s_music, this);
        return s_fFiles && s_graph.Open(url, this);
    }
    void OnCloseMedia() { CloseMedia(); }
    long OnStartMedia(long ms, long rate)
    {
        if (s_fGraph) s_graph.Start(ms, rate);
        else s_player.Start(ms, rate);
        return MediaPlayer::MediaRate(rate);
    }
    void OnPauseMedia()
    {
        if (s_fGraph) s_graph.Pause();
        else s_player.Pause();
    }
    unsigned long MediaDuration() { return s_fGraph ? s_graph.DurationMs() : s_player.DurationMs(); }
    unsigned long MediaPosition() { return s_fGraph ? s_graph.PositionMs() : s_player.PositionMs(); }
    void OnVolume(unsigned long volume)
    {
        s_player.SetVolume(volume);
        s_graph.SetVolume(volume);
    }
    // These five come from the players' threads
    void OnPlayerLog(const std::string &text)
    {
        std::string *p = new std::string("media: " + text);
        if (!PostMessage(s_hMain, WM_APP_LOG, 0, (LPARAM)p)) delete p;
    }
    void OnPlayerOpened(bool ok) { PostMessage(s_hMain, WM_APP_OPENED, ok, s_mediaNumber); }
    void OnPlayerEvent(PlayerEvent event) { PostMessage(s_hMain, WM_APP_MEDIA, event, s_mediaNumber); }
    void OnPlayerVideo(int width, int height) { s_plane.ShowVideo(width, height); }
    bool PlayerVideoArea(RECT *area, RECT *source) { return s_plane.VideoArea(area, source); }
    void OnQosLog(const std::string &text)
    {
        std::string *p = new std::string("qos: " + text);
        if (!PostMessage(s_hMain, WM_APP_LOG, 0, (LPARAM)p)) delete p;
    }
    void SendSplash(const std::string &data) { QueueSend(CHANNEL_SPLASH, data); }
    // Comes from the drawing thread, which must not wait for the window
    void OnSplashLog(const std::string &text)
    {
        std::string *p = new std::string("splash: " + text);
        if (!PostMessage(s_hMain, WM_APP_LOG, 0, (LPARAM)p)) delete p;
    }
};

static CHost s_sessionHost;
static QosPort s_qosPort;
static Session s_session;
static Splash s_splash;
static Scene s_scene;
static Sounds s_sounds;                     // belongs to s_plane, too
static SoundOut s_soundOut;
static RemoteInput s_remote;
static UiPlaneStats s_total;

static void LogFrames(const char *when, const UiPlaneStats &s)
{
    if (s.frames == 0) return;
    Log("UI %s: %lu frames, on average %.1f ms (draw %.1f, copy %.1f, flip %.1f), worst %.1f ms; %u items", when, s.frames,
        (s.drawMs + s.copyMs + s.flipMs) / s.frames, s.drawMs / s.frames, s.copyMs / s.frames, s.flipMs / s.frames,
        s.worstMs, (unsigned)s.items);
}

static UiPlaneStats TakeFrames(void)
{
    UiPlaneStats s = s_plane.TakeStats();

    LogFrames("now", s);
    s_total.frames += s.frames;
    s_total.drawMs += s.drawMs;
    s_total.copyMs += s.copyMs;
    s_total.flipMs += s.flipMs;
    if (s.worstMs > s_total.worstMs) s_total.worstMs = s.worstMs;
    s_total.items = s.items;
    if (s.parseMs != 0) Log("UI data: %lu ms of work, waited up to %lu ms", s.parseMs, s.longestWaitMs);
    return s;
}

static void StartSession(void)
{
    SessionSettings settings;
    char host[128];

    WideCharToMultiByte(CP_ACP, 0, s_hostName, -1, host, sizeof(host), NULL, NULL);
    settings.hostAddress = host;
    settings.caps = s_caps;
    s_session.Init(&s_sessionHost, settings);
    s_splash.Init(&s_sessionHost, s_session.HasCap("BIG"));
    s_scene.Init(&s_splash, &s_sessionHost);
    s_sounds.Init(&s_soundOut, &s_sessionHost);
    s_splash.SetSink(&s_scene, &s_sounds);
    if (s_fSounds && !s_soundOut.Start()) Log("ERROR no thread for sounds (%lu)", GetLastError());
}

// Records: milliseconds and size (4 bytes each, little-endian), data
static void Record(const BYTE *p, DWORD size)
{
    WCHAR path[MAX_PATH];
    DWORD header[2];
    std::string item;

    if (!s_fRecord) return;
    if (!s_record.IsOpen()) {
        ExePath(L"m1rdp.splash", path);
        if (!s_record.Open(path, THREAD_PRIORITY_LOWEST)) {
            Log("ERROR cannot write m1rdp.splash");
            s_fRecord = FALSE;
            return;
        }
    }
    header[0] = GetTickCount() - s_startTick;
    header[1] = size;
    item.assign((const char *)header, 8);
    item.append((const char *)p, size);
    s_record.Write(item, false);
    s_recorded += 8 + size;
    if (s_recorded > MAX_RECORD_BYTES || s_record.Waiting() > MAX_RECORD_WAITING) {
        Log("recording stopped after %lu bytes%s", s_recorded,
            s_recorded > MAX_RECORD_BYTES ? "" : ": the drive is too slow");
        s_fRecord = FALSE;
    }
}

// How long keys take: from the press, seen by KeysThread, to the next scene
// data. That data can have another reason, so this is a lower limit.
static volatile LONG s_keyTick;             // of the oldest key without an answer, or 0
static volatile LONG s_fPinged;
static DWORD s_keys, s_keySum, s_keyWorst, s_heldWorst;

static void KeyAnswered(void)
{
    DWORD tick = (DWORD)InterlockedExchange((LONG *)&s_keyTick, 0), ms;

    if (tick == 0) return;
    ms = GetTickCount() - tick;
    if ((LONG)ms < 0) ms = 0;               // the tick is made odd, never 0
    s_keys++;
    s_keySum += ms;
    if (ms > s_keyWorst) s_keyWorst = ms;
}

static void LogKeys(void)
{
    if (s_keys != 0) Log("keys: %lu answered, after %lu ms on average, %lu ms at most", s_keys, s_keySum / s_keys, s_keyWorst);
    if (s_keyTick != 0) Log("keys: one waiting for %lu ms", GetTickCount() - (DWORD)s_keyTick);
    if (s_heldWorst >= 100) Log("main thread: held up for %lu ms at most", s_heldWorst);
    s_keys = s_keySum = s_keyWorst = s_heldWorst = 0;
}

static void ChannelData(BSTR name, BSTR data)
{
    const BYTE *p = (const BYTE *)data;
    size_t size = SysStringByteLen(data);
    char channel[16];
    int i;

    channel[0] = 0;
    if (name != NULL) WideCharToMultiByte(CP_ACP, 0, name, -1, channel, sizeof(channel), NULL, NULL);
    channel[15] = 0;
    for (i = 0; i < CHANNEL_COUNT; i++) if (_stricmp(channel, SESSION_CHANNEL_NAMES[i]) == 0) break;
    if (i == CHANNEL_COUNT) {
        Log("data on unknown channel %s, %u bytes", channel, (unsigned)size);
        return;
    }
    if (s_state[i].received++ == 0) Log("*** first data on %s", channel);
    s_state[i].bytes += (DWORD)size;
    if (i == CHANNEL_SPLASH) {
        KeyAnswered();
        Record(p, (DWORD)size);
        if (s_connectedTick == 0) return;       // the end has been handled already
        if (!s_plane.Running() && !s_plane.Start(&s_splash, &s_scene, s_width, s_height, s_fDisplay != FALSE))
            Log("ERROR %s (%lu)", s_plane.Error(), GetLastError());
        if (s_state[i].received == 1 && s_fDisplay) {
            if (s_plane.Error()[0] != 0) Log("ERROR %s", s_plane.Error());
            else Log("UI plane created; Scroll Lock hides and shows it, Ctrl+Alt+Q exits");
        }
        s_plane.Receive(p, size);
    } else {
        s_session.Receive(i, p, size);
    }
}

//------------------------------------------------------------------------------
// Control events. IDs from the type library in mstscax.dll; arguments arrive
// in reverse order.

static const char *EventName(DISPID id)
{
    switch (id) {
    case 1:  return "OnConnecting";
    case 2:  return "OnConnected";
    case 3:  return "OnLoginComplete";
    case 5:  return "OnEnterFullScreenMode";
    case 6:  return "OnLeaveFullScreenMode";
    case 8:  return "OnRequestGoFullScreen";
    case 9:  return "OnRequestLeaveFullScreen";
    case 12: return "OnRemoteDesktopSizeChange";
    case 13: return "OnIdleTimeoutNotification";
    case 14: return "OnRequestContainerMinimize";
    case 18: return "OnAuthenticationWarningDisplayed";
    case 19: return "OnAuthenticationWarningDismissed";
    case 24: return "OnUserNameAcquired";
    case 26: return "OnMouseInputModeChanged";
    case 28: return "OnServiceMessageReceived";
    }
    return "unknown event";
}

static LONG ArgLong(const DISPPARAMS *p, UINT i)
{
    if (p == NULL || i >= p->cArgs) return 0;
    if (V_VT(&p->rgvarg[i]) == VT_I2) return V_I2(&p->rgvarg[i]);
    return V_I4(&p->rgvarg[i]);
}

static void SetBoolArg(const DISPPARAMS *p, UINT i, VARIANT_BOOL value)
{
    if (p != NULL && i < p->cArgs && V_VT(&p->rgvarg[i]) == (VT_BYREF | VT_BOOL) &&
        V_BOOLREF(&p->rgvarg[i]) != NULL) {
        *V_BOOLREF(&p->rgvarg[i]) = value;
    }
}

static void Disconnected(LONG reason)
{
    ExtendedDisconnectReasonCode ext = (ExtendedDisconnectReasonCode)0;

    if (s_pClient != NULL) s_pClient->get_ExtendedDisconnectReason(&ext);
    Log("*** OnDisconnected: reason=%ld (0x%lX) extended=%d, session lasted %lu s", reason, reason,
        (int)ext, s_connectedTick != 0 ? (GetTickCount() - s_connectedTick) / 1000 : 0);
    s_connectedTick = 0;
    s_fConnecting = FALSE;
    if (s_plane.Running()) {
        TakeFrames();
        s_plane.Stop();
    }
    s_soundOut.Stop();
    CloseMedia();
    ShowBlack();
    PostMessage(s_hMain, WM_APP_ENDED, 0, 0);
}

class CEvents : public IDispatch
{
public:
    // The one instance is static, so it is not reference counted
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv)
    {
        if (riid == IID_IUnknown || riid == IID_IDispatch || riid == __uuidof(IMsTscAxEvents)) {
            *ppv = static_cast<IDispatch *>(this);
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() { return 2; }
    STDMETHODIMP_(ULONG) Release() { return 1; }

    STDMETHODIMP GetTypeInfoCount(UINT *p) { *p = 0; return S_OK; }
    STDMETHODIMP GetTypeInfo(UINT, LCID, ITypeInfo **) { return E_NOTIMPL; }
    STDMETHODIMP GetIDsOfNames(REFIID, LPOLESTR *, UINT, LCID, DISPID *) { return E_NOTIMPL; }

    STDMETHODIMP Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS *p, VARIANT *, EXCEPINFO *, UINT *)
    {
        switch (id) {
        case 2:
            s_connectedTick = GetTickCount();
            Log("*** OnConnected");
            if (s_session.HasCap("RUI")) SetTimer(s_hMain, TIMER_HELLO, HELLO_MS, NULL);
            break;
        case 4:
            Disconnected(ArgLong(p, 0));
            break;
        case 7:     // chanName, data
            if (p != NULL && p->cArgs == 2 && V_VT(&p->rgvarg[1]) == VT_BSTR &&
                V_VT(&p->rgvarg[0]) == VT_BSTR) {
                ChannelData(V_BSTR(&p->rgvarg[1]), V_BSTR(&p->rgvarg[0]));
            } else {
                Log("ERROR OnChannelReceivedData with unexpected arguments");
            }
            break;
        case 10:
            Log("ERROR OnFatalError: %ld", ArgLong(p, 0));
            break;
        case 11:
            Log("OnWarning: %ld", ArgLong(p, 0));
            break;
        case 15:    // pfAllowClose
            SetBoolArg(p, 0, VARIANT_TRUE);
            break;
        case 16:    // publicKey, pfContinueLogon
            Log("OnReceivedTSPublicKey: continuing");
            SetBoolArg(p, 0, VARIANT_TRUE);
            break;
        case 17:    // disconnectReason, attemptCount, pArcContinueStatus
            Log("OnAutoReconnecting: reason=%ld attempt=%ld, stopping it", ArgLong(p, 2), ArgLong(p, 1));
            if (p != NULL && p->cArgs == 3 && (V_VT(&p->rgvarg[0]) & VT_BYREF) &&
                V_I4REF(&p->rgvarg[0]) != NULL) {
                *V_I4REF(&p->rgvarg[0]) = 1;    // autoReconnectContinueStop
            }
            break;
        default:
            Log("%s (%ld)", EventName(id), id);
            break;
        }
        return S_OK;
    }
};

//------------------------------------------------------------------------------
// Minimal ActiveX container: one control filling s_hView, no menus or toolbars

class CFrame : public IOleInPlaceFrame
{
public:
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv)
    {
        if (riid == IID_IUnknown || riid == IID_IOleWindow || riid == IID_IOleInPlaceUIWindow ||
            riid == IID_IOleInPlaceFrame) {
            *ppv = static_cast<IOleInPlaceFrame *>(this);
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() { return 2; }
    STDMETHODIMP_(ULONG) Release() { return 1; }
    STDMETHODIMP GetWindow(HWND *p) { *p = s_hMain; return S_OK; }
    STDMETHODIMP ContextSensitiveHelp(BOOL) { return E_NOTIMPL; }
    STDMETHODIMP GetBorder(LPRECT) { return INPLACE_E_NOTOOLSPACE; }
    STDMETHODIMP RequestBorderSpace(LPCBORDERWIDTHS) { return INPLACE_E_NOTOOLSPACE; }
    STDMETHODIMP SetBorderSpace(LPCBORDERWIDTHS) { return S_OK; }
    STDMETHODIMP SetActiveObject(IOleInPlaceActiveObject *, LPCOLESTR) { return S_OK; }
    STDMETHODIMP InsertMenus(HMENU, LPOLEMENUGROUPWIDTHS) { return E_NOTIMPL; }
    STDMETHODIMP SetMenu(HMENU, HOLEMENU, HWND) { return S_OK; }
    STDMETHODIMP RemoveMenus(HMENU) { return E_NOTIMPL; }
    STDMETHODIMP SetStatusText(LPCOLESTR) { return S_OK; }
    STDMETHODIMP EnableModeless(BOOL) { return S_OK; }
    STDMETHODIMP TranslateAccelerator(LPMSG, WORD) { return S_FALSE; }
};

static CEvents s_events;
static CFrame s_frame;

class CSite : public IOleClientSite, public IOleInPlaceSite
{
public:
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv)
    {
        if (riid == IID_IUnknown || riid == IID_IOleClientSite) {
            *ppv = static_cast<IOleClientSite *>(this);
        } else if (riid == IID_IOleWindow || riid == IID_IOleInPlaceSite) {
            *ppv = static_cast<IOleInPlaceSite *>(this);
        } else {
            *ppv = NULL;
            return E_NOINTERFACE;
        }
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() { return 2; }
    STDMETHODIMP_(ULONG) Release() { return 1; }

    STDMETHODIMP SaveObject() { return E_NOTIMPL; }
    STDMETHODIMP GetMoniker(DWORD, DWORD, IMoniker **pp) { *pp = NULL; return E_NOTIMPL; }
    STDMETHODIMP GetContainer(IOleContainer **pp) { *pp = NULL; return E_NOINTERFACE; }
    STDMETHODIMP ShowObject() { return S_OK; }
    STDMETHODIMP OnShowWindow(BOOL) { return S_OK; }
    STDMETHODIMP RequestNewObjectLayout() { return E_NOTIMPL; }

    STDMETHODIMP GetWindow(HWND *p) { *p = s_hView; return S_OK; }
    STDMETHODIMP ContextSensitiveHelp(BOOL) { return E_NOTIMPL; }
    STDMETHODIMP CanInPlaceActivate() { return S_OK; }
    STDMETHODIMP OnInPlaceActivate() { return S_OK; }
    STDMETHODIMP OnUIActivate() { return S_OK; }
    STDMETHODIMP GetWindowContext(IOleInPlaceFrame **ppFrame, IOleInPlaceUIWindow **ppDoc,
        LPRECT prcPos, LPRECT prcClip, LPOLEINPLACEFRAMEINFO pInfo)
    {
        *ppFrame = &s_frame;
        *ppDoc = NULL;
        GetClientRect(s_hView, prcPos);
        *prcClip = *prcPos;
        pInfo->fMDIApp = FALSE;
        pInfo->hwndFrame = s_hMain;
        pInfo->haccel = NULL;
        pInfo->cAccelEntries = 0;
        return S_OK;
    }
    STDMETHODIMP Scroll(SIZE) { return S_FALSE; }
    STDMETHODIMP OnUIDeactivate(BOOL) { return S_OK; }
    STDMETHODIMP OnInPlaceDeactivate() { return S_OK; }
    STDMETHODIMP DiscardUndoState() { return E_NOTIMPL; }
    STDMETHODIMP DeactivateAndUndo() { return E_NOTIMPL; }
    STDMETHODIMP OnPosRectChange(LPCRECT) { return S_OK; }
};

static CSite s_site;

typedef HRESULT (STDAPICALLTYPE *PFN_GETCLASSOBJECT)(REFCLSID, REFIID, LPVOID *);

// Takes the control straight from mstscax.dll, as cetsc.exe does:
// CoCreateInstance fails with REGDB_E_CLASSNOTREG on the device, although the
// image registers the class. The DLL stays loaded until the process ends.
static HRESULT CreateFromDll(IUnknown **ppControl)
{
    HMODULE hDll;
    PFN_GETCLASSOBJECT pfnGetClassObject;
    IClassFactory *pFactory = NULL;
    HRESULT hr;
    DWORD error;

    hDll = LoadLibraryW(L"mstscax.dll");
    if (hDll == NULL) {
        error = GetLastError();
        Log("ERROR loading mstscax.dll: %lu", error);
        return error != 0 ? HRESULT_FROM_WIN32(error) : E_FAIL;
    }
    pfnGetClassObject = (PFN_GETCLASSOBJECT)GetProcAddressW(hDll, L"DllGetClassObject");
    if (pfnGetClassObject == NULL) {
        Log("ERROR: mstscax.dll has no DllGetClassObject");
        return E_NOINTERFACE;
    }
    hr = pfnGetClassObject(__uuidof(MsRdpClientNotSafeForScripting), IID_IClassFactory,
        (void **)&pFactory);
    if (!LogHr("getting the RDP control's class factory", hr)) return hr;
    hr = pFactory->CreateInstance(NULL, IID_IUnknown, (void **)ppControl);
    pFactory->Release();
    return hr;
}

static BOOL CreateControl(void)
{
    IPersistStreamInit *pInit = NULL;
    IConnectionPointContainer *pCpc = NULL;
    BSTR version = NULL;
    RECT rc;
    HRESULT hr;

    hr = CreateFromDll(&s_pControl);
    if (!LogHr("creating the RDP control", hr)) return FALSE;

    hr = s_pControl->QueryInterface(__uuidof(IMsRdpClient), (void **)&s_pClient);
    if (!LogHr("IMsRdpClient", hr)) return FALSE;
    if (SUCCEEDED(s_pClient->get_Version(&version))) Log("RDP control version %ls", version);
    SysFreeString(version);

    hr = s_pControl->QueryInterface(IID_IOleObject, (void **)&s_pOle);
    if (!LogHr("IOleObject", hr)) return FALSE;
    if (!LogHr("SetClientSite", s_pOle->SetClientSite(&s_site))) return FALSE;

    if (SUCCEEDED(s_pControl->QueryInterface(IID_IPersistStreamInit, (void **)&pInit))) {
        LogHr("InitNew", pInit->InitNew());
        pInit->Release();
    }

    hr = s_pControl->QueryInterface(IID_IConnectionPointContainer, (void **)&pCpc);
    if (SUCCEEDED(hr)) {
        hr = pCpc->FindConnectionPoint(__uuidof(IMsTscAxEvents), &s_pPoint);
        pCpc->Release();
    }
    if (SUCCEEDED(hr)) hr = s_pPoint->Advise(&s_events, &s_cookie);
    if (!LogHr("connecting the events", hr)) return FALSE;

    GetClientRect(s_hView, &rc);
    hr = s_pOle->DoVerb(OLEIVERB_INPLACEACTIVATE, NULL, &s_site, 0, s_hView, &rc);
    if (!LogHr("activating the control", hr)) return FALSE;
    if (SUCCEEDED(s_pControl->QueryInterface(IID_IOleInPlaceObject, (void **)&s_pInPlace)))
        s_pInPlace->SetObjectRects(&rc, &rc);
    return TRUE;
}

static void DestroyControl(void)
{
    if (s_pPoint != NULL) {
        if (s_cookie != 0) s_pPoint->Unadvise(s_cookie);
        s_pPoint->Release();
        s_pPoint = NULL;
    }
    if (s_pInPlace != NULL) {
        s_pInPlace->InPlaceDeactivate();
        s_pInPlace->Release();
        s_pInPlace = NULL;
    }
    if (s_pOle != NULL) {
        s_pOle->Close(OLECLOSE_NOSAVE);
        s_pOle->SetClientSite(NULL);
        s_pOle->Release();
        s_pOle = NULL;
    }
    if (s_pKeys != NULL) {
        s_pKeys->Release();
        s_pKeys = NULL;
    }
    if (s_pClient != NULL) {
        s_pClient->Release();
        s_pClient = NULL;
    }
    if (s_pControl != NULL) {
        s_pControl->Release();
        s_pControl = NULL;
    }
}

//------------------------------------------------------------------------------
// Connection

static BOOL PutString(const char *what, HRESULT (STDMETHODCALLTYPE IMsTscAx::*pfn)(BSTR),
    const WCHAR *value)
{
    BSTR b = SysAllocString(value);
    HRESULT hr = (b != NULL) ? (s_pClient->*pfn)(b) : E_OUTOFMEMORY;

    SysFreeString(b);
    return LogHr(what, hr);
}

static BOOL Connect(void)
{
    IMsTscAdvancedSettings *pBase = NULL;
    IMsRdpClientAdvancedSettings7 *pAdv = NULL;
    IMsRdpClientNonScriptable3 *pNs = NULL;
    WCHAR channels[128];
    BSTR b;
    HRESULT hr;
    int i, n;

    StartSession();
    channels[0] = 0;
    for (i = 0; i < CHANNEL_COUNT; i++) {
        if (i != 0) wcscat(channels, L",");
        n = (int)wcslen(channels);
        MultiByteToWideChar(CP_ACP, 0, SESSION_CHANNEL_NAMES[i], -1, channels + n, 128 - n);
    }

    if (!PutString("Server", &IMsTscAx::put_Server, s_hostName)) return FALSE;
    if (!PutString("UserName", &IMsTscAx::put_UserName, s_user)) return FALSE;
    if (s_domain[0] != 0 && !PutString("Domain", &IMsTscAx::put_Domain, s_domain)) return FALSE;
    LogHr("DesktopWidth", s_pClient->put_DesktopWidth(s_width));
    LogHr("DesktopHeight", s_pClient->put_DesktopHeight(s_height));
    LogHr("ColorDepth", s_pClient->put_ColorDepth(16));

    hr = s_pClient->get_AdvancedSettings(&pBase);
    if (SUCCEEDED(hr)) {
        hr = pBase->QueryInterface(__uuidof(IMsRdpClientAdvancedSettings7), (void **)&pAdv);
        pBase->Release();
    }
    if (!LogHr("IMsRdpClientAdvancedSettings7", hr)) return FALSE;
    hr = pAdv->put_RDPPort(s_port);
    LogHr("EnableAutoReconnect", pAdv->put_EnableAutoReconnect(VARIANT_FALSE));
    if (s_compress >= 0) LogHr("Compress", pAdv->put_Compress(s_compress));
    {
        LONG compress = -1;
        pAdv->get_Compress(&compress);
        Log("RDP compression: %ld", compress);
    }
    LogHr("AuthenticationLevel", pAdv->put_AuthenticationLevel(0));
    LogHr("AudioRedirectionMode", pAdv->put_AudioRedirectionMode(2));      // no sound
    LogHr("RedirectClipboard", pAdv->put_RedirectClipboard(VARIANT_FALSE));
    LogHr("RedirectDrives", pAdv->put_RedirectDrives(VARIANT_FALSE));
    pAdv->Release();
    if (!LogHr("RDPPort", hr)) return FALSE;

    hr = s_pControl->QueryInterface(__uuidof(IMsRdpClientNonScriptable3), (void **)&pNs);
    if (!LogHr("IMsRdpClientNonScriptable3", hr)) return FALSE;
    // CE's control rejects put_NegotiateSecurityLayer(VARIANT_FALSE) with
    // E_INVALIDARG; the session connects without it
    LogHr("EnableCredSspSupport", pNs->put_EnableCredSspSupport(VARIANT_FALSE));
    LogHr("PromptForCredentials", pNs->put_PromptForCredentials(VARIANT_FALSE));
    LogHr("WarnAboutSendingCredentials", pNs->put_WarnAboutSendingCredentials(VARIANT_FALSE));
    LogHr("IMsRdpClientNonScriptable", s_pControl->QueryInterface(__uuidof(IMsRdpClientNonScriptable), (void **)&s_pKeys));
    b = SysAllocString(s_password);
    hr = (b != NULL) ? pNs->put_ClearTextPassword(b) : E_OUTOFMEMORY;
    if (b != NULL) memset(b, 0, SysStringByteLen(b));
    SysFreeString(b);
    memset(s_password, 0, sizeof(s_password));
    pNs->Release();
    if (!LogHr("ClearTextPassword", hr)) return FALSE;

    b = SysAllocString(channels);
    hr = (b != NULL) ? s_pClient->CreateVirtualChannels(b) : E_OUTOFMEMORY;
    SysFreeString(b);
    if (!LogHr("CreateVirtualChannels", hr)) return FALSE;
    Log("channels registered: %ls", channels);

    s_fConnecting = TRUE;
    if (!LogHr("Connect", s_pClient->Connect())) {
        s_fConnecting = FALSE;
        return FALSE;
    }
    return TRUE;
}

static void LogSummary(void)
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
    Log("qos: %lu connections", s_qosPort.Connections());
    Log("M4 user interface drawn: %s", s_total.frames != 0 ? "YES" : "NO");
}

//------------------------------------------------------------------------------
// Remote

// Presses the button's keys together through the control. CE's SendKeys takes
// plain scan codes, + 0x100 for extended keys; its documentation says the lParam
// of WM_KEYDOWN, but with that the PC gets the repeat count as the scan code.
static HRESULT PressButton(const RemoteButton *button)
{
    VARIANT_BOOL up[REMOTE_MAX_KEYS * 2];
    LONG codes[REMOTE_MAX_KEYS * 2];
    int count = 0, i;
    HRESULT hr = E_NOINTERFACE;

    while (count < REMOTE_MAX_KEYS && button->codes[count] != 0) count++;
    for (i = 0; i < count * 2; i++) {
        codes[i] = button->codes[i < count ? i : count * 2 - 1 - i];
        up[i] = i < count ? VARIANT_FALSE : VARIANT_TRUE;
    }
    if (s_pKeys != NULL) hr = s_pKeys->SendKeys(count * 2, up, codes);
    return hr;
}

typedef struct {
    const RemoteButton *button;
    DWORD tick;
    int tries;
} PRESS;

static std::vector<PRESS> s_presses;        // in this order

// SendKeys fails now and then with E_FAIL, before it has sent anything: the
// control still has input of its own to send. Then it is tried again.
static void SendPresses(void)
{
    HRESULT hr;
    DWORD waited;

    while (!s_presses.empty()) {
        PRESS &p = s_presses.front();
        p.tries++;
        hr = s_connectedTick != 0 ? PressButton(p.button) : E_ABORT;
        waited = GetTickCount() - p.tick;
        if (hr == E_FAIL && waited < PRESS_GIVE_UP_MS) {
            SetTimer(s_hMain, TIMER_PRESS, PRESS_RETRY_MS, NULL);
            return;
        }
        if (FAILED(hr)) Log("ERROR remote: %s: SendKeys hr=0x%08lX after %d tries", p.button->name, hr, p.tries);
        else if (p.tries > 1) Log("remote: %s, after %d tries in %lu ms", p.button->name, p.tries, waited);
        else Log("remote: %s", p.button->name);
        s_presses.erase(s_presses.begin());
    }
    KillTimer(s_hMain, TIMER_PRESS);
}

static void QueuePress(const RemoteButton *button)
{
    PRESS p;

    p.button = button;
    p.tick = GetTickCount();
    p.tries = 0;
    s_presses.push_back(p);
    if (s_presses.size() == 1) SendPresses();       // otherwise the timer is running
}

// Where the PC lists no other speeds, as for music, Media Center drops the request
// before it gets to us (docs/protocol.md). There the player winds alone and Media
// Center only sees the position. Play then goes on from there. Media Center gets Fast
// forward and Rewind all the same: it shows the position then, but only for a while.
static const RemoteButton *s_windButton;

static BOOL WindMedia(const RemoteButton *button)
{
    int direction;

    switch (button->command) {
    case 0x14: direction = 1; break;        // Fast forward
    case 0x15: direction = -1; break;       // Rewind
    case 0x16:                              // Play
    case 0x6E: direction = 0; break;        // Play/Pause
    default: return FALSE;
    }
    if (!(s_fGraph ? s_graph.Wind(direction) : s_player.Wind(direction))) return FALSE;
    Log("remote: %s, for the player", button->name);
    KillTimer(s_hMain, TIMER_WIND);
    if (direction != 0) {
        s_windButton = button;
        QueuePress(button);
        if (s_fGraph) SetTimer(s_hMain, TIMER_WIND, WIND_SHOW_MS, NULL);
    }
    return TRUE;
}

static void RemoteMessage(WPARAM what, LPARAM value)
{
    switch (what) {
    case REMOTE_BUTTON:
        if (s_connectedTick != 0 && !WindMedia((const RemoteButton *)value)) QueuePress((const RemoteButton *)value);
        break;
    case REMOTE_UNKNOWN:
        Log("remote: button 0x%02lX is not known", (DWORD)value);
        break;
    case REMOTE_NO_HOOK:
        Log("ERROR remote: no keyboard hook (%lu), CE can take keys", (DWORD)value);
        break;
    case REMOTE_NO_RECEIVER:
        Log("remote: no infrared receiver (%lu)", (DWORD)value);
        break;
    case REMOTE_READY:
        Log("remote: %s ready", value == 0 ? "keyboard hook" : "infrared receiver");
        break;
    }
}

//------------------------------------------------------------------------------
// Window

static void Layout(void)
{
    RECT rc;
    int top;

    GetClientRect(s_hMain, &rc);
    // The whole desktop if it leaves room for the log
    top = min(s_height, rc.bottom * 3 / 4);
    MoveWindow(s_hView, 0, 0, rc.right, top, TRUE);
    MoveWindow(s_hList, 0, top, rc.right, rc.bottom - top, TRUE);
    if (s_pInPlace != NULL) {
        GetClientRect(s_hView, &rc);
        s_pInPlace->SetObjectRects(&rc, &rc);
    }
}

static const char *Describe(HWND h, char *text)
{
    WCHAR name[40];

    name[0] = 0;
    if (h != NULL) GetClassName(h, name, 40);
    name[39] = 0;
    sprintf(text, "%p %ls", h, h == NULL ? L"none" : name);
    return text;
}

static HWND s_hControlFocus;        // the control's input window

// Whether keyboard and remote are Media Center's alone: while the user interface
// is shown. Scroll Lock hides it and gives them back to CE.
static BOOL Exclusive(void)
{
    return s_connectedTick != 0 && s_fDisplay && s_plane.Visible();
}

// The keyboard belongs to the RDP control. When this or another window gets it
// instead, give it back.
static void CheckFocus(void)
{
    static HWND s_hLastFocus, s_hLastFront;
    static BOOL s_fKnown;
    HWND focus = GetFocus(), front = GetForegroundWindow();
    WCHAR name[40];
    char a[80], b[80];

    if (!s_fKnown || focus != s_hLastFocus || front != s_hLastFront) {
        Log("focus: %s; foreground: %s; main window %p", Describe(focus, a), Describe(front, b), s_hMain);
        s_fKnown = TRUE;
        s_hLastFocus = focus;
        s_hLastFront = front;
    }
    if (focus != NULL && s_hView != NULL && IsChild(s_hView, focus)) {
        if (focus != s_hControlFocus && GetClassName(focus, name, 40) != 0 && wcscmp(name, L"IHWindowClass") == 0)
            s_hControlFocus = focus;
        if (front == s_hMain) return;
    }
    if (s_connectedTick == 0 || s_hControlFocus == NULL || !IsWindow(s_hControlFocus)) return;
    if (front != s_hMain) {
        if (!Exclusive()) return;
        Log("focus: taking the foreground back");
        SetForegroundWindow(s_hMain);
    } else {
        Log("focus: back to the RDP control");
    }
    SetFocus(s_hControlFocus);
}

static BOOL Pressed(int key)
{
    return s_remote.Down(key);
}

// Asks the keyboard itself, so that this works whatever the other threads and
// the focus do
static DWORD WINAPI KeysThread(LPVOID)
{
    static const int KEYS[] = { VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN, VK_RETURN, VK_BACK };
    BOOL fScroll = FALSE, fNow, fKey = FALSE;
    int i;

    while (!s_fExitKeys && (!Pressed(VK_CONTROL) || !Pressed(VK_MENU) || !Pressed('Q'))) {
        fNow = Pressed(VK_SCROLL);
        if (fNow && !fScroll) s_plane.Show(!s_plane.Visible());
        fScroll = fNow;
        s_remote.Capture(Exclusive() ? s_hControlFocus : NULL);
        fNow = FALSE;
        for (i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) if (Pressed(KEYS[i])) fNow = TRUE;
        if (fNow && !fKey && s_keyTick == 0) InterlockedExchange((LONG *)&s_keyTick, (LONG)(GetTickCount() | 1));
        fKey = fNow;
        if (InterlockedExchange((LONG *)&s_fPinged, 1) == 0 &&
            !PostMessage(s_hMain, WM_APP_PING, 0, (LPARAM)GetTickCount())) InterlockedExchange((LONG *)&s_fPinged, 0);
        if (WaitForSingleObject(s_hKeysEnd, KEYS_MS) != WAIT_TIMEOUT) return 0;
    }
    s_remote.Capture(NULL);
    s_plane.Show(false);
    PostMessage(s_hMain, WM_CLOSE, 0, 0);
    for (i = 0; i < EXIT_MS / KEYS_MS; i++) if (WaitForSingleObject(s_hKeysEnd, KEYS_MS) != WAIT_TIMEOUT) return 0;
    // Nobody reacts
    s_log.WaitWritten(2000);
    TerminateProcess(GetCurrentProcess(), 1);
    return 0;
}

// How busy the processors and this program's threads were since the last call
static void LogLoad(void)
{
    typedef BOOL (WINAPI *GETIDLE)(DWORD, LPDWORD);
    typedef HANDLE (WINAPI *SNAPSHOT)(DWORD, DWORD);
    typedef BOOL (WINAPI *CLOSESNAPSHOT)(HANDLE);
    typedef BOOL (WINAPI *WALK)(HANDLE, LPTHREADENTRY32);
    static const DWORD MAX_CPUS = 8, MAX_THREADS = 64;
    static GETIDLE s_getIdle;
    static SNAPSHOT s_snapshot;
    static CLOSESNAPSHOT s_closeSnapshot;
    static WALK s_walkFirst, s_walkNext;
    static DWORD s_last, s_cpus, s_idle[MAX_CPUS], s_ids[MAX_THREADS], s_used[MAX_THREADS], s_mainThread;
    static BOOL s_fReady;
    DWORD now = GetTickCount(), elapsed = now - s_last, i, idle, used, part;
    FILETIME created, ended, kernel, user;
    THREADENTRY32 entry;
    HANDLE list, thread;
    std::string text = "load: idle";
    char part_[64];

    if (!s_fReady) {
        HMODULE core = GetModuleHandle(L"coredll.dll"), help = LoadLibrary(L"toolhelp.dll");
        s_getIdle = (GETIDLE)GetProcAddress(core, L"CeGetIdleTimeEx");
        s_cpus = CeGetTotalProcessors();
        if (s_cpus > MAX_CPUS) s_cpus = MAX_CPUS;
        if (help != NULL) {
            s_snapshot = (SNAPSHOT)GetProcAddress(help, L"CreateToolhelp32Snapshot");
            s_closeSnapshot = (CLOSESNAPSHOT)GetProcAddress(help, L"CloseToolhelp32Snapshot");
            s_walkFirst = (WALK)GetProcAddress(help, L"Thread32First");
            s_walkNext = (WALK)GetProcAddress(help, L"Thread32Next");
        }
        s_mainThread = GetCurrentThreadId();
    }
    if (elapsed == 0) return;
    for (i = 0; i < s_cpus && s_getIdle != NULL; i++) {
        if (!s_getIdle(i + 1, &idle)) break;
        part = (idle - s_idle[i]) * 100 / elapsed;
        s_idle[i] = idle;
        sprintf(part_, " %lu%%", part);
        text += part_;
    }
    text += " per processor; threads:";
    list = s_snapshot != NULL && s_closeSnapshot != NULL && s_walkFirst != NULL && s_walkNext != NULL
        ? s_snapshot(TH32CS_SNAPTHREAD, 0) : INVALID_HANDLE_VALUE;
    if (list != INVALID_HANDLE_VALUE) {
        entry.dwSize = sizeof(entry);
        if (s_walkFirst(list, &entry)) do {
            if (entry.th32OwnerProcessID != GetCurrentProcessId()) continue;
            thread = OpenThread(THREAD_ALL_ACCESS, FALSE, entry.th32ThreadID);
            if (thread == NULL) continue;
            if (GetThreadTimes(thread, &created, &ended, &kernel, &user)) {
                // 32 bits of 100 ns are 7 minutes; only the difference counts
                used = kernel.dwLowDateTime + user.dwLowDateTime;
                for (i = 0; i < MAX_THREADS && s_ids[i] != 0 && s_ids[i] != entry.th32ThreadID; i++) ;
                if (i < MAX_THREADS) {
                    part = (used - s_used[i]) / 100 / elapsed;
                    s_ids[i] = entry.th32ThreadID;
                    s_used[i] = used;
                    if (part >= 2) {
                        if (s_ids[i] == s_mainThread) sprintf(part_, " main %lu%%", part);
                        else if (s_ids[i] == s_plane.ThreadId()) sprintf(part_, " drawing %lu%%", part);
                        else sprintf(part_, " %08lX %lu%%", s_ids[i], part);
                        text += part_;
                    }
                }
            }
            CloseHandle(thread);
        } while (s_walkNext(list, &entry));
        s_closeSnapshot(list);
    }
    if (s_fReady) Log("%s", text.c_str());      // the first time there is nothing to compare with
    s_fReady = TRUE;
    s_last = now;
}

// The desktop would be visible where the user interface is transparent for the
// video and there is no picture yet. The window exists from the start and keeps
// its place in the Z order: a video window comes later, so it is always above.
// The renderer hides the video when its window is covered.
static void ShowBlack(void)
{
    static BOOL s_fShown;
    BOOL fShow = Exclusive() && s_plane.Running() && s_plane.Error()[0] == 0;

    if (s_hBlack == NULL || fShow == s_fShown) return;
    s_fShown = fShow;
    SetWindowPos(s_hBlack, NULL, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
        SWP_NOZORDER | SWP_NOACTIVATE | (fShow ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    if (fShow) UpdateWindow(s_hBlack);
}

static LRESULT CALLBACK MainProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_SIZE:
        if (s_hView != NULL) Layout();
        return 0;

    case WM_APP_SEND:
        SendQueued((SENDITEM *)lParam);
        return 0;

    case WM_APP_PING:
        if (GetTickCount() - (DWORD)lParam > s_heldWorst) s_heldWorst = GetTickCount() - (DWORD)lParam;
        InterlockedExchange((LONG *)&s_fPinged, 0);
        ShowBlack();
        return 0;

    case WM_APP_LOG:
        Log("%s", ((std::string *)lParam)->c_str());
        delete (std::string *)lParam;
        return 0;

    case WM_APP_OPENED:
        if (lParam != s_mediaNumber) return 0;
        // Only the description tells which player it is for
        if (wParam == 0 && !s_fGraph && s_player.OtherFormat()) {
            s_player.Close();
            s_fGraph = TRUE;
            if (s_graph.Open(s_mediaUrl, &s_sessionHost)) return 0;
        }
        s_session.OpenMediaDone(wParam != 0);
        return 0;

    case WM_APP_MEDIA:
        if (lParam == s_mediaNumber) s_session.MediaEvent((MediaEventKind)wParam);
        return 0;

    case WM_APP_REMOTE:
        RemoteMessage(wParam, lParam);
        return 0;

    case WM_HOTKEY:             // the other way for KeysThread to know
        s_fExitKeys = TRUE;
        return 0;

    case WM_SETFOCUS:
        CheckFocus();
        return 0;

    case WM_APP_ENDED:
        LogSummary();
        if (s_fClosing) DestroyWindow(hWnd);
        return 0;

    case WM_TIMER:
        if (wParam == TIMER_CLOSE) {
            Log("no OnDisconnected within %d ms, closing anyway", CLOSE_TIMEOUT_MS);
            DestroyWindow(hWnd);
        } else if (wParam == TIMER_PRESS) {
            SendPresses();
        } else if (wParam == TIMER_WIND) {
            if (s_connectedTick != 0 && s_fGraph && s_graph.WindingVideo()) QueuePress(s_windButton);
            else KillTimer(hWnd, TIMER_WIND);
        } else if (wParam == TIMER_FOCUS) {
            CheckFocus();
        } else if (wParam == TIMER_HELLO) {
            // Normally the PC speaks first on splash and we answer. If it
            // waits for us, as the specification says, start ourselves.
            KillTimer(hWnd, TIMER_HELLO);
            if (s_state[CHANNEL_SPLASH].received == 0) {
                Log("nothing on splash yet, sending our handshake first");
                if (s_plane.Start(&s_splash, &s_scene, s_width, s_height, s_fDisplay != FALSE)) s_plane.SayHello();
            }
        } else if (s_connectedTick != 0) {
            UiPlaneStats now = TakeFrames();
            LogKeys();
            LogLoad();
            Log("connected for %lu s; heartbeats %lu; scene: %lu KB, %lu messages, %u objects, %u KB of data, %u KB waiting",
                (GetTickCount() - s_connectedTick) / 1000, s_session.Heartbeats(), s_state[CHANNEL_SPLASH].bytes / 1024,
                now.messages, (unsigned)now.objects, (unsigned)(now.dataBytes / 1024), (unsigned)(now.waitingBytes / 1024));
        }
        return 0;

    case WM_CLOSE:
        if (s_fConnecting && s_pClient != NULL) {
            if (!s_fClosing) {
                s_fClosing = TRUE;
                Log("closing: disconnecting");
                SetTimer(hWnd, TIMER_CLOSE, CLOSE_TIMEOUT_MS, NULL);
                s_pClient->Disconnect();
            }
        } else {
            DestroyWindow(hWnd);
        }
        return 0;

    case WM_DESTROY:
        KillTimer(hWnd, TIMER_ALIVE);
        KillTimer(hWnd, TIMER_CLOSE);
        KillTimer(hWnd, TIMER_HELLO);
        KillTimer(hWnd, TIMER_FOCUS);
        KillTimer(hWnd, TIMER_PRESS);
        KillTimer(hWnd, TIMER_WIND);
        s_remote.Stop();
        s_plane.Stop();
        s_soundOut.Stop();
        CloseMedia();
        DestroyControl();
        if (s_hBlack != NULL) DestroyWindow(s_hBlack);
        s_hBlack = NULL;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

static BOOL CreateWindows(HINSTANCE hInst)
{
    WNDCLASS wc;
    RECT rc;

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"PiMcxM1Rdp";
    if (!RegisterClass(&wc)) return FALSE;

    SystemParametersInfo(SPI_GETWORKAREA, 0, &rc, 0);
    s_hMain = CreateWindow(wc.lpszClassName, L"PiMCX: session test",
        WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, rc.left, rc.top, rc.right - rc.left,
        rc.bottom - rc.top, NULL, NULL, hInst, NULL);
    if (s_hMain == NULL) return FALSE;
    s_hView = CreateWindow(L"STATIC", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 0, 0,
        s_hMain, NULL, hInst, NULL);
    s_hList = CreateWindow(L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
        0, 0, 0, 0, s_hMain, NULL, hInst, NULL);
    if (s_hView == NULL || s_hList == NULL) return FALSE;
    wc.lpfnWndProc = DefWindowProc;
    wc.hCursor = NULL;
    wc.lpszClassName = L"PiMcxBlack";
    // Without an owner: it would come to the front together with that
    if (RegisterClass(&wc)) s_hBlack = CreateWindowEx(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP,
        0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, hInst, NULL);
    if (s_hBlack == NULL) Log("ERROR no black window (%lu)", GetLastError());
    Layout();
    ShowWindow(s_hMain, SW_SHOW);
    UpdateWindow(s_hMain);
    return TRUE;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int)
{
    WCHAR path[MAX_PATH];
    MSG msg;
    HANDLE hKeys;
    HWND hSaving = NULL;

    s_startTick = GetTickCount();
    ExePath(L"m1rdp.log", path);
    s_log.Open(path, THREAD_PRIORITY_NORMAL);

    if (!CreateWindows(hInst)) return 1;
    Log("m1rdp built " __DATE__ " " __TIME__);
    if (!s_log.IsOpen()) Log("ERROR cannot write %ls", path);

    s_hKeysEnd = CreateEvent(NULL, TRUE, FALSE, NULL);
    hKeys = CreateThread(NULL, 0, KeysThread, NULL, 0, NULL);
    if (hKeys != NULL) SetThreadPriority(hKeys, THREAD_PRIORITY_ABOVE_NORMAL);
    SetTimer(s_hMain, TIMER_FOCUS, FOCUS_MS, NULL);
    if (!RegisterHotKey(s_hMain, 1, MOD_CONTROL | MOD_ALT, 'Q')) Log("no hot key (%lu)", GetLastError());

    if (LogHr("CoInitializeEx", CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) {
        if (ReadSettings() && CreateControl() && Connect()) SetTimer(s_hMain, TIMER_ALIVE, ALIVE_MS, NULL);
        else Log("not connected; close the window to exit");
        s_remote.Start(s_hMain, WM_APP_REMOTE);
        if (!s_qosPort.Start(&s_sessionHost)) Log("ERROR no port %d: songs start later", QOS_PORT);

        while (GetMessage(&msg, NULL, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        s_qosPort.Stop();
        CoUninitialize();
    }
    SetEvent(s_hKeysEnd);
    if (hKeys != NULL) {
        WaitForSingleObject(hKeys, INFINITE);
        CloseHandle(hKeys);
    }
    CloseHandle(s_hKeysEnd);
    if (s_record.Waiting() != 0) {
        // The other windows are gone: say why the drive must stay where it is
        hSaving = CreateWindowEx(WS_EX_TOPMOST, L"STATIC", L"Saving the recording. Do not remove the drive yet.",
            WS_POPUP | WS_BORDER | WS_VISIBLE | SS_CENTER, 0, 0, GetSystemMetrics(SM_CXSCREEN), 40, NULL, NULL, hInst, NULL);
        if (hSaving != NULL) UpdateWindow(hSaving);
    }
    s_record.Close();
    s_log.Close();
    if (hSaving != NULL) DestroyWindow(hSaving);
    return 0;
}
