/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// m1rdp.cpp - M1 test: can CE's RDP control hold a Media Center session?
//
// Hosts mstscax.dll, connects to the PC's extender port with the credentials
// from m1rdp.ini, opens the extender's virtual channels and logs everything
// that happens to the window and to m1rdp.log (both files next to the exe).
//
// It answers what Media Center needs to start its shell: service creation, the
// session service and the capability queries. Every other call gets "unknown
// function". See README.md for how to run it and read the log.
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
#include "../../../core/dslr.h"

#define WM_APP_SEND         (WM_APP + 1)    // lParam: SENDITEM *
#define WM_APP_ENDED        (WM_APP + 2)    // the control has disconnected
#define TIMER_ALIVE         1
#define TIMER_CLOSE         2
#define ALIVE_MS            5000
#define CLOSE_TIMEOUT_MS    5000
#define MAX_LOG_LINES       500             // in the window
#define MAX_MESSAGES_LOGGED 200             // per channel; then only counted
#define DUMP_BYTES          96              // of each message

#define MAX_REPLY_PARAMS    64

#define PDU_HEADER_SIZE     8
#define PDU_FLAGS           0x13            // first | last | show protocol

// Class ID of the session service on McxSess ([MS-DSMN])
static const DslrGuid s_sessionClass =
    { 0xA30DC60E, 0x1E2C, 0x44F2, { 0xBF, 0xD1, 0x17, 0xE5, 0x1C, 0x0C, 0xDF, 0x19 } };

// Class ID of the property bag, as created on devcaps ([MS-DSPA])
static const DslrGuid s_propertyClass =
    { 0xEF22F459, 0x6B7E, 0x48BA, { 0x88, 0x38, 0xE2, 0xBE, 0xF8, 0x21, 0xDF, 0x3C } };

static const WCHAR * const s_channels[] = { L"McxSess", L"devcaps", L"avctrl", L"splash" };
#define CHANNEL_COUNT       (sizeof(s_channels) / sizeof(s_channels[0]))
#define CHANNEL_DEVCAPS     1
#define CHANNEL_SPLASH      3

typedef struct {
    DWORD received;
    DWORD bytes;
    DWORD sent;
    DWORD calls;                    // calls beyond CreateService/DeleteService
    DWORD sessionHandle;            // the session service, 0 = none
    DWORD propertyHandle;           // the property bag, 0 = none
} CHANNELSTATE;

typedef struct {
    int channel;
    size_t size;
    BYTE data[PDU_HEADER_SIZE + DSLR_RESULT_SIZE + MAX_REPLY_PARAMS];
} SENDITEM;

static HWND s_hMain, s_hView, s_hList;
static HANDLE s_hLog = INVALID_HANDLE_VALUE;
static DWORD s_startTick, s_connectedTick;
static BOOL s_fConnecting, s_fClosing;
static CHANNELSTATE s_state[CHANNEL_COUNT];

static WCHAR s_host[128], s_user[128], s_domain[128], s_password[256];
static int s_port = 3390, s_width = 1280, s_height = 720;
static BOOL s_fWrap = TRUE;
// Capabilities answered with 1 ([MS-DSPA] 2.2.1.3.1.2); all others are 0.
// GDI without RUI: Media Center draws through RDP itself.
static char s_caps[256] = "AUD,AUR,EXT,GDI,H10,HTM,MUT,PHO,POP,REM,SDN,VID,VOL,W32,WID";

static IUnknown *s_pControl;
static IMsRdpClient *s_pClient;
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
    DWORD t = GetTickCount() - s_startTick, cb;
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
    if (s_hLog != INVALID_HANDLE_VALUE) {
        text[len++] = '\r';
        text[len++] = '\n';
        WriteFile(s_hLog, text, len, &cb, NULL);
        // Not for every line: slow card writes would stall the session
        if (fmt[0] == '*' || fmt[0] == 'E') FlushFileBuffers(s_hLog);
    }
}

static BOOL LogHr(const char *what, HRESULT hr)
{
    if (FAILED(hr)) Log("ERROR %s: hr=0x%08lX", what, hr);
    return SUCCEEDED(hr);
}

static void LogDump(const BYTE *p, size_t size)
{
    char line[80];
    size_t i, k, n;

    if (size > DUMP_BYTES) size = DUMP_BYTES;
    for (i = 0; i < size; i += 16) {
        n = 0;
        for (k = i; k < i + 16 && k < size; k++) n += sprintf(line + n, "%02X ", p[k]);
        for (; k < i + 16; k++) n += sprintf(line + n, "   ");
        for (k = i; k < i + 16 && k < size; k++)
            line[n++] = (p[k] >= 0x20 && p[k] < 0x7F) ? (char)p[k] : '.';
        line[n] = 0;
        Log("    %04X  %s", (unsigned)i, line);
    }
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

static void Setting(const char *name, const char *value)
{
    if (_stricmp(name, "Host") == 0) SetText(s_host, 128, value);
    else if (_stricmp(name, "User") == 0) SetText(s_user, 128, value);
    else if (_stricmp(name, "Domain") == 0) SetText(s_domain, 128, value);
    else if (_stricmp(name, "Password") == 0) SetText(s_password, 256, value);
    else if (_stricmp(name, "Port") == 0) s_port = atoi(value);
    else if (_stricmp(name, "Width") == 0) s_width = atoi(value);
    else if (_stricmp(name, "Height") == 0) s_height = atoi(value);
    else if (_stricmp(name, "Wrap") == 0) s_fWrap = atoi(value) != 0;
    else if (_stricmp(name, "Caps") == 0) {
        strncpy(s_caps, value, sizeof(s_caps) - 1);
        s_caps[sizeof(s_caps) - 1] = 0;
    }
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

    if (s_host[0] == 0 || s_user[0] == 0 || s_password[0] == 0) {
        Log("ERROR m1rdp.ini needs Host, User and Password");
        return FALSE;
    }
    Log("host %ls port %d, %dx%d, wrap %d (password not logged)", s_host, s_port,
        s_width, s_height, s_fWrap);
    Log("capabilities: %s", s_caps);
    return TRUE;
}

//------------------------------------------------------------------------------
// Channels

// Queues a reply. It is sent from the message loop, not from inside the
// control's event.
static void QueueReply(int channel, DWORD requestHandle, DWORD result, const BYTE *params,
    size_t paramsSize)
{
    SENDITEM *p = (SENDITEM *)LocalAlloc(LPTR, sizeof(SENDITEM));
    BYTE *out;

    if (p == NULL) return;
    p->channel = channel;
    out = p->data;
    if (paramsSize > MAX_REPLY_PARAMS) paramsSize = 0;
    if (s_fWrap) {
        // CHANNEL_PDU_HEADER, little-endian: message length, flags
        out[0] = (BYTE)(DSLR_RESULT_SIZE + paramsSize);
        out[4] = PDU_FLAGS;
        out += PDU_HEADER_SIZE;
    }
    out += DslrBuildReply(requestHandle, result, params, paramsSize, out,
        DSLR_RESULT_SIZE + MAX_REPLY_PARAMS);
    p->size = out - p->data;
    if (!PostMessage(s_hMain, WM_APP_SEND, 0, (LPARAM)p)) LocalFree(p);
}

static void QueueResult(int channel, DWORD requestHandle, DWORD result)
{
    QueueReply(channel, requestHandle, result, NULL, 0);
}

static BOOL HasCap(const char *name)
{
    size_t n = strlen(name);
    const char *p = s_caps;

    while (*p != 0) {
        while (*p == ',' || *p == ' ') p++;
        if (n != 0 && _strnicmp(p, name, n) == 0 && (p[n] == ',' || p[n] == ' ' || p[n] == 0)) return TRUE;
        p += strcspn(p, ", ");
    }
    return FALSE;
}

// The property bag's functions: GetStringProperty 0, GetDWORDProperty 2.
// An unknown property is S_FALSE with an empty value.
static void PropertyCall(int channel, const DslrMessage *m)
{
    BYTE params[MAX_REPLY_PARAMS];
    char name[32];
    const char *text = NULL;
    size_t n;
    BOOL f;

    if ((m->functionHandle != 0 && m->functionHandle != 2) ||
        !DslrGetPropertyName(m, name, sizeof(name))) {
        QueueResult(channel, m->requestHandle, DSLR_E_INVALIDFUNCTION);
        return;
    }
    if (m->functionHandle == 2) {
        // Only capabilities: three letters, on devcaps
        if (channel != CHANNEL_DEVCAPS || strlen(name) != 3) {
            Log("  number %s: unknown", name);
            DslrPut32(params, 0);
            QueueReply(channel, m->requestHandle, DSLR_S_FALSE, params, 4);
            return;
        }
        f = HasCap(name);
        Log("  capability %s = %d", name, f);
        DslrPut32(params, f ? 1 : 0);
        QueueReply(channel, m->requestHandle, DSLR_S_OK, params, 4);
        return;
    }
    if (channel == CHANNEL_DEVCAPS) {
        if (strcmp(name, "NAM") == 0) text = "McxClient";       // required value
        else if (strcmp(name, "XTY") == 0) text = "PiMCX";
        else if (strcmp(name, "PBV") == 0) text = "1";
        else if (strcmp(name, "PRT") == 0) text = "rtsp-rtp-udp:*:audio/mpeg:DLNA.ORG_PN=MP3";
    }
    Log("  string %s = %s", name, text != NULL ? text : "(unknown)");
    n = (text != NULL) ? strlen(text) : 0;
    DslrPut32(params, (unsigned long)n);
    if (n != 0) memcpy(params + 4, text, n);
    QueueReply(channel, m->requestHandle, text != NULL ? DSLR_S_OK : DSLR_S_FALSE, params, 4 + n);
}

static BOOL SameGuid(const DslrGuid *a, const DslrGuid *b)
{
    return a->data1 == b->data1 && a->data2 == b->data2 && a->data3 == b->data3 &&
        memcmp(a->data4, b->data4, sizeof(a->data4)) == 0;
}

static unsigned long ArgU32(const DslrMessage *m)
{
    if (m->argsSize < 4) return 0;
    return ((unsigned long)m->args[0] << 24) | ((unsigned long)m->args[1] << 16) |
        ((unsigned long)m->args[2] << 8) | m->args[3];
}

// [MS-DSMN] functions. Media Center numbers Heartbeat 1 and ShellIsActive 2;
// the specification has them the other way round.
static void SessionCall(int channel, const DslrMessage *m)
{
    BYTE params[8];

    switch (m->functionHandle) {
    case 0:
        Log("*** ShellDisconnect: reason %lu (2 = initialization error, 15 = closed by the user)",
            ArgU32(m));
        break;
    case 1:     // Heartbeat, every 5 s
        break;
    case 2:
        Log("*** ShellIsActive: Media Center's shell is running");
        break;
    case 3:     // GetQWaveSinkInfo: not running, default port
        DslrPut32(params, 0);
        DslrPut32(params + 4, 2177);
        QueueReply(channel, m->requestHandle, DSLR_S_OK, params, 8);
        return;
    case 4:     // not in the specification; Media Center sends a table
        break;
    default:
        QueueResult(channel, m->requestHandle, DSLR_E_INVALIDFUNCTION);
        return;
    }
    QueueResult(channel, m->requestHandle, DSLR_S_OK);
}

static void SendQueued(SENDITEM *p)
{
    BSTR name, data;
    HRESULT hr = E_OUTOFMEMORY;

    if (s_pClient != NULL) {
        name = SysAllocString(s_channels[p->channel]);
        data = SysAllocStringByteLen((const char *)p->data, (UINT)p->size);
        if (name != NULL && data != NULL) hr = s_pClient->SendOnVirtualChannel(name, data);
        SysFreeString(name);
        SysFreeString(data);
        if (SUCCEEDED(hr)) s_state[p->channel].sent++;
        Log("%ls: reply sent, %u bytes, hr=0x%08lX", s_channels[p->channel],
            (unsigned)p->size, hr);
    }
    LocalFree(p);
}

static void HandleMessage(int channel, const DslrMessage *m, BOOL fLog)
{
    CHANNELSTATE *st = &s_state[channel];
    DslrGuid cls, svc;
    unsigned long handle;

    if (DslrIsCreateService(m, &cls, &svc, &handle)) {
        if (fLog) {
            Log("  CreateService fn=%lu handle=%lu class={%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
                m->functionHandle, handle, cls.data1, cls.data2, cls.data3, cls.data4[0],
                cls.data4[1], cls.data4[2], cls.data4[3], cls.data4[4], cls.data4[5],
                cls.data4[6], cls.data4[7]);
        }
        if (SameGuid(&cls, &s_sessionClass)) st->sessionHandle = handle;
        if (SameGuid(&cls, &s_propertyClass)) st->propertyHandle = handle;
        QueueResult(channel, m->requestHandle, DSLR_S_OK);
        return;
    }
    if (DslrIsDeleteService(m, &handle)) {
        if (fLog) Log("  DeleteService fn=%lu handle=%lu", m->functionHandle, handle);
        if (handle == st->sessionHandle) st->sessionHandle = 0;
        if (handle == st->propertyHandle) st->propertyHandle = 0;
        QueueResult(channel, m->requestHandle, DSLR_S_OK);
        return;
    }
    if (m->call == DSLR_RESPONSE) {
        if (fLog) Log("  response to request %lu", m->requestHandle);
        return;
    }

    if (st->calls++ == 0) Log("*** %ls: first real call: the PC accepted our reply", s_channels[channel]);
    if (fLog) {
        Log("  %s service=%lu fn=%lu request=%lu args=%u bytes",
            m->call == DSLR_ONEWAY ? "event" : "call", m->serviceHandle, m->functionHandle,
            m->requestHandle, (unsigned)m->argsSize);
    }
    if (m->call != DSLR_REQUEST) return;

    if (m->serviceHandle != 0 && m->serviceHandle == st->sessionHandle) SessionCall(channel, m);
    else if (m->serviceHandle != 0 && m->serviceHandle == st->propertyHandle) PropertyCall(channel, m);
    else QueueResult(channel, m->requestHandle, DSLR_E_INVALIDFUNCTION);
}

static void ChannelData(BSTR name, BSTR data)
{
    const BYTE *p = (const BYTE *)data;
    size_t size = SysStringByteLen(data), pos = 0, n;
    CHANNELSTATE *st;
    DslrMessage m;
    BOOL fLog;
    int i;

    for (i = 0; i < CHANNEL_COUNT; i++) {
        if (name != NULL && _wcsicmp(name, s_channels[i]) == 0) break;
    }
    if (i == CHANNEL_COUNT) {
        Log("data on unknown channel %ls, %u bytes", name != NULL ? name : L"?", (unsigned)size);
        return;
    }
    st = &s_state[i];
    if (st->received == 0) Log("*** first data on %ls", s_channels[i]);
    st->received++;
    st->bytes += (DWORD)size;
    fLog = st->received <= MAX_MESSAGES_LOGGED;
    if (fLog) {
        Log("%ls: received %u bytes", s_channels[i], (unsigned)size);
        LogDump(p, size);
        if (st->received == MAX_MESSAGES_LOGGED)
            Log("%ls: further messages are only counted", s_channels[i]);
    }
    if (i == CHANNEL_SPLASH) return;        // rendering protocol, not DSLR

    while (pos < size && (n = DslrParse(p + pos, size - pos, &m)) != 0) {
        HandleMessage(i, &m, fLog);
        pos += n;
    }
    if (pos == 0) Log("%ls: NOT a DSLR message", s_channels[i]);
    else if (size - pos > 1) Log("%ls: %u bytes left over", s_channels[i], (unsigned)(size - pos));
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
    int i;

    channels[0] = 0;
    for (i = 0; i < CHANNEL_COUNT; i++) {
        if (i != 0) wcscat(channels, L",");
        wcscat(channels, s_channels[i]);
    }

    if (!PutString("Server", &IMsTscAx::put_Server, s_host)) return FALSE;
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
    int i;

    Log("---- summary ----");
    for (i = 0; i < CHANNEL_COUNT; i++) {
        Log("%ls: %lu messages, %lu bytes received; %lu replies sent; %lu calls after CreateService",
            s_channels[i], s_state[i].received, s_state[i].bytes, s_state[i].sent, s_state[i].calls);
    }
    Log("M1 requests on devcaps: %s", s_state[CHANNEL_DEVCAPS].received != 0 ? "YES" : "NO");
    FlushFileBuffers(s_hLog);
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

static LRESULT CALLBACK MainProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_SIZE:
        if (s_hView != NULL) Layout();
        return 0;

    case WM_APP_SEND:
        SendQueued((SENDITEM *)lParam);
        return 0;

    case WM_APP_ENDED:
        LogSummary();
        if (s_fClosing) DestroyWindow(hWnd);
        return 0;

    case WM_TIMER:
        if (wParam == TIMER_CLOSE) {
            Log("no OnDisconnected within %d ms, closing anyway", CLOSE_TIMEOUT_MS);
            DestroyWindow(hWnd);
        } else if (s_connectedTick != 0) {
            Log("connected for %lu s; messages: %lu %lu %lu %lu",
                (GetTickCount() - s_connectedTick) / 1000, s_state[0].received,
                s_state[1].received, s_state[2].received, s_state[3].received);
            FlushFileBuffers(s_hLog);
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
        DestroyControl();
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
    s_hMain = CreateWindow(wc.lpszClassName, L"PiMCX M1: RDP control test",
        WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, rc.left, rc.top, rc.right - rc.left,
        rc.bottom - rc.top, NULL, NULL, hInst, NULL);
    if (s_hMain == NULL) return FALSE;
    s_hView = CreateWindow(L"STATIC", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 0, 0,
        s_hMain, NULL, hInst, NULL);
    s_hList = CreateWindow(L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
        0, 0, 0, 0, s_hMain, NULL, hInst, NULL);
    if (s_hView == NULL || s_hList == NULL) return FALSE;
    Layout();
    ShowWindow(s_hMain, SW_SHOW);
    UpdateWindow(s_hMain);
    return TRUE;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int)
{
    WCHAR path[MAX_PATH];
    MSG msg;

    s_startTick = GetTickCount();
    ExePath(L"m1rdp.log", path);
    s_hLog = CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);

    if (!CreateWindows(hInst)) return 1;
    Log("m1rdp built " __DATE__ " " __TIME__);
    if (s_hLog == INVALID_HANDLE_VALUE) Log("ERROR cannot write %ls", path);

    if (LogHr("CoInitializeEx", CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) {
        if (ReadSettings() && CreateControl() && Connect()) SetTimer(s_hMain, TIMER_ALIVE, ALIVE_MS, NULL);
        else Log("not connected; close the window to exit");

        while (GetMessage(&msg, NULL, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        CoUninitialize();
    }
    if (s_hLog != INVALID_HANDLE_VALUE) CloseHandle(s_hLog);
    return 0;
}
