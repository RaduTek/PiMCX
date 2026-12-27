/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// session.cpp - control channels of a Media Center session, see session.h
//
#define _CRT_SECURE_NO_DEPRECATE
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string.h>
#include "session.h"

using std::string;

const char * const SESSION_CHANNEL_NAMES[CHANNEL_COUNT] = { "McxSess", "devcaps", "avctrl", "splash" };

const char SESSION_DEFAULT_CAPS[] =
    "2DA,ANI,AUD,AUR,BIG,EXT,H10,MUT,PHO,POP,REM,RUI,SCR,SDN,VID,VOL,WID,ZOM";

#define MAX_LOG_BYTES       48
#define E_INVALID_REQUEST   0x80004007u     // [MS-DMCT] 2.2.1.1.2
#define E_INVALID_STREAM    0x800DFF01u
#define E_MEDIA_FAILED      0x80004005u     // E_FAIL

static const struct {
    DslrGuid id;
    int service;
    const char *name;
} s_classes[] = {
    { { 0xA30DC60E, 0x1E2C, 0x44F2, { 0xBF, 0xD1, 0x17, 0xE5, 0x1C, 0x0C, 0xDF, 0x19 } }, 1, "session" },
    { { 0xEF22F459, 0x6B7E, 0x48BA, { 0x88, 0x38, 0xE2, 0xBE, 0xF8, 0x21, 0xDF, 0x3C } }, 2, "capabilities" },
    { { 0x077BFD3A, 0x7028, 0x4913, { 0xBD, 0x14, 0x53, 0x96, 0x3D, 0xC3, 0x77, 0x54 } }, 2, "media properties" },
    { { 0x18C7C708, 0xC529, 0x4639, { 0xA8, 0x46, 0x58, 0x47, 0xF3, 0x1B, 0x1E, 0x83 } }, 3, "media control" }
};

static string Number(unsigned long v)
{
    char text[16];

    sprintf(text, "%lu", v);
    return text;
}

static string Hex(unsigned long v)
{
    char text[16];

    sprintf(text, "0x%08lX", v);
    return text;
}

static string Param(unsigned long v)
{
    unsigned char b[4];

    DslrPut32(b, v);
    return string((const char *)b, 4);
}

static bool Arg(const DslrMessage &m, size_t index, unsigned long *v)
{
    const unsigned char *p = m.args + index * 4;

    if (m.argsSize < (index + 1) * 4) return false;
    *v = ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3];
    return true;
}

Session::Session()
    : m_host(NULL), m_heartbeats(0), m_muted(0), m_volume(65535), m_mediaOpen(false), m_queries(0), m_events(0),
      m_lastService(0), m_lastCall(0), m_opening(false), m_started(false),
      m_mediaFailed(false)
{
    memset(&m_open, 0, sizeof(m_open));
}

void Session::Init(SessionHost *host, const SessionSettings &settings)
{
    int i;

    m_host = host;
    m_settings = settings;
    m_heartbeats = 0;
    m_opening = m_mediaOpen = false;
    m_events = 0;
    m_calls.clear();
    for (i = 0; i < CHANNEL_COUNT; i++) m_services[i].clear();
}

bool Session::HasCap(const char *name) const
{
    return strlen(name) == 3 && ("," + m_settings.caps + ",").find(string(",") + name + ",") != string::npos;
}

void Session::Reply(int channel, const DslrMessage &m, unsigned long result, const string &params)
{
    string out(DSLR_RESULT_SIZE + params.size(), '\0');

    if (m.call != DSLR_REQUEST) return;
    DslrBuildReply(m.requestHandle, result, (const unsigned char *)params.data(), params.size(),
        (unsigned char *)&out[0], out.size());
    m_host->SendReply(channel, out);
}

void Session::Unknown(int channel, const DslrMessage &m)
{
    string text = string(SESSION_CHANNEL_NAMES[channel]) + ": unknown call: service " + Number(m.serviceHandle) +
        " function " + Number(m.functionHandle) + ", " + Number((unsigned long)m.argsSize) + " bytes:";
    char byte[8];
    size_t i;

    for (i = 0; i < m.argsSize && i < MAX_LOG_BYTES; i++) {
        sprintf(byte, " %02X", m.args[i]);
        text += byte;
    }
    m_host->OnLog(text);
    Reply(channel, m, DSLR_E_INVALIDFUNCTION, "");
}

void Session::Receive(int channel, const unsigned char *data, size_t size)
{
    DslrMessage m;
    size_t pos = 0, n;

    while (pos < size && (n = DslrParse(data + pos, size - pos, &m)) != 0) {
        if (m.call != DSLR_RESPONSE) Request(channel, m);
        else Answer(channel, m);
        pos += n;
    }
    // One stray byte at the end is normal: strings are padded to even sizes
    if (pos == 0 || size - pos > 1)
        m_host->OnLog(string(SESSION_CHANNEL_NAMES[channel]) + ": " + Number((unsigned long)(size - pos)) +
            " bytes are not a DSLR message");
}

// Calls to the PC: events of the media control
void Session::Call(int channel, unsigned long service, unsigned long function, const string &args, const char *what)
{
    string out(DSLR_REQUEST_SIZE + args.size(), '\0');

    m_calls[++m_lastCall] = what;
    DslrBuildRequest(m_lastCall, service, function, (const unsigned char *)args.data(), args.size(),
        (unsigned char *)&out[0], out.size());
    m_host->SendReply(channel, out);
}

void Session::Answer(int channel, const DslrMessage &m)
{
    std::map<unsigned long, string>::iterator it = m_calls.find(m.requestHandle);
    unsigned long result = DSLR_S_FALSE;

    Arg(m, 0, &result);
    m_host->OnLog(string(SESSION_CHANNEL_NAMES[channel]) + ": " + (it == m_calls.end() ? string("a call we did not make") :
        it->second) + " answered: " + Hex(result));
    if (it != m_calls.end()) m_calls.erase(it);
}

void Session::MediaEvent(MediaEventKind kind)
{
    const char *name = kind == MEDIA_BUFFERED ? "event BUFFERING_STOP" : kind == MEDIA_ENDED ? "event END_OF_MEDIA" :
        "event END_OF_MEDIA with an error";

    if (kind == MEDIA_DISCONNECTED) {
        m_mediaFailed = true;
        if (!m_started) return;             // the PC would ignore it; Start sends it
    }
    if (m_events == 0) {
        m_host->OnLog(string("avctrl: ") + name + ": the PC has not asked for events");
        return;
    }
    // Media Center does nothing at all after RTSP_DISCONNECT, with or without an error code
    if (kind == MEDIA_DISCONNECTED) Call(CHANNEL_MEDIA, m_events, 0, Param(E_MEDIA_FAILED) + Param(MEDIA_ENDED), name);
    else Call(CHANNEL_MEDIA, m_events, 0, Param(0) + Param(kind), name);
}

void Session::Request(int channel, const DslrMessage &m)
{
    std::map<unsigned long, int>::iterator it;
    DslrGuid cls, svc;
    unsigned long handle;
    size_t i;

    if (DslrIsCreateService(&m, &cls, &svc, &handle)) {
        for (i = 0; i < sizeof(s_classes) / sizeof(s_classes[0]); i++) {
            const DslrGuid &c = s_classes[i].id;
            if (c.data1 == cls.data1 && c.data2 == cls.data2 && c.data3 == cls.data3 &&
                memcmp(c.data4, cls.data4, sizeof(c.data4)) == 0) break;
        }
        // Unknown services are accepted too: the PC gives up on the channel otherwise
        bool known = i < sizeof(s_classes) / sizeof(s_classes[0]);
        m_services[channel][handle] = known ? s_classes[i].service : SERVICE_UNKNOWN;
        m_host->OnLog(string(SESSION_CHANNEL_NAMES[channel]) + ": service " + Number(handle) + " = " +
            (known ? string(s_classes[i].name) : "unknown class " + Hex(cls.data1)));
        Reply(channel, m, DSLR_S_OK, "");
        return;
    }
    if (DslrIsDeleteService(&m, &handle)) {
        m_services[channel].erase(handle);
        m_host->OnLog(string(SESSION_CHANNEL_NAMES[channel]) + ": service " + Number(handle) + " deleted");
        Reply(channel, m, DSLR_S_OK, "");
        return;
    }
    it = m_services[channel].find(m.serviceHandle);
    switch (it == m_services[channel].end() ? (int)SERVICE_UNKNOWN : it->second) {
    case SERVICE_SESSION:    SessionCall(channel, m); break;
    case SERVICE_PROPERTIES: PropertyCall(channel, m); break;
    case SERVICE_MEDIA:      MediaCall(channel, m); break;
    default:                 Unknown(channel, m); break;
    }
}

// Media Center numbers Heartbeat 1 and ShellIsActive 2; the specification has
// them the other way round
void Session::SessionCall(int channel, const DslrMessage &m)
{
    unsigned long a = 0;

    switch (m.functionHandle) {
    case 0:     // ShellDisconnect
        Arg(m, 0, &a);
        Reply(channel, m, DSLR_S_OK, "");
        m_host->OnShellDisconnect(a);
        break;
    case 1:     // Heartbeat, every 5 s
        m_heartbeats++;
        Reply(channel, m, DSLR_S_OK, "");
        break;
    case 2:     // ShellIsActive
        Reply(channel, m, DSLR_S_OK, "");
        m_host->OnShellActive();
        break;
    case 3:     // GetQWaveSinkInfo: not running, default port
        Reply(channel, m, DSLR_S_OK, Param(0) + Param(2177));
        break;
    case 4:     // not in the specification: Media Center's keyboard shortcuts
        LogShortcuts(m);
        Reply(channel, m, DSLR_S_OK, "");
        break;
    default:
        Unknown(channel, m);
        break;
    }
}

// Version, number of commands and of key codes; for each command its number and
// how many codes it has; the codes, for all commands together (PC scan codes)
void Session::LogShortcuts(const DslrMessage &m)
{
    unsigned long commands = 0, codes = 0, command, count, code, i, j;
    char part[16];
    size_t next;
    string line;

    Arg(m, 1, &commands);
    Arg(m, 2, &codes);
    m_host->OnLog("McxSess: shortcut table, " + Number(commands) + " commands, " + Number(codes) + " key codes");
    if (commands > 1024 || codes > 4096 || m.argsSize < (3 + commands * 2 + codes) * 4) return;
    next = 3 + commands * 2;
    for (i = 0; i < commands; i++) {
        Arg(m, 3 + i * 2, &command);
        Arg(m, 4 + i * 2, &count);
        line += (line.empty() ? "" : "; ") + Number(command) + " =";
        for (j = 0; j < count && Arg(m, next, &code); j++, next++) {
            sprintf(part, " %lX", code);
            line += part;
        }
        if (line.size() > 100 || i + 1 == commands) {
            m_host->OnLog("shortcuts: " + line);
            line.erase();
        }
    }
}

void Session::PropertyCall(int channel, const DslrMessage &m)
{
    char name[64];
    string text, id;
    unsigned long v = 0;
    bool known = true;
    size_t pos;

    if (m.functionHandle != 0 && m.functionHandle != 2 && m.functionHandle != 3) {
        Unknown(channel, m);
        return;
    }
    if (!DslrGetPropertyName(&m, name, sizeof(name))) {
        Unknown(channel, m);
        return;
    }
    id = name;
    switch (m.functionHandle) {
    case 0:     // GetStringProperty
        if (channel == CHANNEL_DEVCAPS && id == "NAM") text = "McxClient";      // required value
        else if (channel == CHANNEL_DEVCAPS && id == "XTY") text = "PiMCX";
        else if (channel == CHANNEL_DEVCAPS && id == "PBV") text = "1";
        else if (channel == CHANNEL_DEVCAPS && id == "PRT") text = "rtsp-rtp-udp:*:audio/mpeg:DLNA.ORG_PN=MP3";
        else if (channel == CHANNEL_MEDIA && id == "XspHostAddress") text = m_settings.hostAddress;
        else known = false;
        m_host->OnLog(string(SESSION_CHANNEL_NAMES[channel]) + ": get " + id + (known ? " = " + text : " (unknown)"));
        Reply(channel, m, known ? DSLR_S_OK : DSLR_S_FALSE, Param((unsigned long)text.size()) + text);
        break;
    case 2:     // GetDWORDProperty
        if (channel == CHANNEL_DEVCAPS && id.size() == 3) v = HasCap(name) ? 1 : 0;
        else if (channel == CHANNEL_MEDIA && id == "IsMuted") v = m_muted;
        else if (channel == CHANNEL_MEDIA && id == "Volume") v = m_volume;
        else if (channel == CHANNEL_MEDIA && id == "WmvTrickModesSupported") v = 0;
        else known = false;
        m_host->OnLog(string(SESSION_CHANNEL_NAMES[channel]) + ": get " + id +
            (known ? " = " + Number(v) : string(" (unknown)")));
        Reply(channel, m, known ? DSLR_S_OK : DSLR_S_FALSE, Param(v));
        break;
    case 3:     // SetDWORDProperty: the value follows the name, which need not be aligned
        pos = 4 + id.size();
        if (m.argsSize < pos + 4) {
            Unknown(channel, m);
            return;
        }
        v = ((unsigned long)m.args[pos] << 24) | ((unsigned long)m.args[pos + 1] << 16) |
            ((unsigned long)m.args[pos + 2] << 8) | m.args[pos + 3];
        if (channel == CHANNEL_MEDIA && id == "IsMuted") m_muted = v;
        else if (channel == CHANNEL_MEDIA && id == "Volume") m_volume = v;
        else known = false;
        if (known) m_host->OnVolume(m_muted ? 0 : m_volume);
        m_host->OnLog(string(SESSION_CHANNEL_NAMES[channel]) + ": set " + id + " = " + Number(v) +
            (known ? "" : " (unknown)"));
        Reply(channel, m, known ? DSLR_S_OK : DSLR_S_FALSE, "");
        break;
    }
}

void Session::OpenMediaDone(bool ok)
{
    if (!m_opening) return;
    m_opening = false;
    m_mediaOpen = ok;
    m_started = m_mediaFailed = false;
    m_queries = 0;
    if (ok) m_host->OnVolume(m_muted ? 0 : m_volume);
    m_host->OnLog(ok ? "avctrl: OpenMedia succeeded" : "avctrl: OpenMedia refused");
    Reply(CHANNEL_MEDIA, m_open, ok ? DSLR_S_OK : E_INVALID_STREAM, "");
}

// Speeds are floating-point numbers; the specification says whole numbers
static long GetRate(unsigned long bits)
{
    unsigned int whole = (unsigned int)bits;
    float rate;

    memcpy(&rate, &whole, 4);
    if (rate > 1000.0f) return 1000000;
    if (rate < -1000.0f) return -1000000;
    return rate == rate ? (long)(rate * 1000.0f) : 1000;
}

static string PutRate(long thousandths)
{
    float rate = (float)thousandths / 1000.0f;
    unsigned int whole;

    memcpy(&whole, &rate, 4);
    return Param(whole);
}

// 8 bytes, in units of 10 ms
static string Time(unsigned long ms)
{
    return Param(0) + Param(ms / 10);
}

// [MS-DMCT] functions
void Session::MediaCall(int channel, const DslrMessage &m)
{
    char url[1024];
    unsigned long size = 0, high = 0, low = 0, rate = 0x3F800000, v;
    string args;
    long start, wanted, granted = 1000;

    switch (m.functionHandle) {
    case 0:     // OpenMedia: URL, surface, timeout
        if (!DslrGetPropertyName(&m, url, sizeof(url))) {
            Unknown(channel, m);
            return;
        }
        size = (unsigned long)(m.argsSize - 4 - strlen(url));
        m_host->OnLog("avctrl: OpenMedia " + string(url) + " (+" + Number(size) + " bytes)");
        OpenMediaDone(false);               // one that is still waiting
        m_mediaOpen = false;
        m_open = m;
        m_open.args = NULL;
        m_open.argsSize = 0;
        m_opening = true;
        if (!m_host->OnOpenMedia(url)) OpenMediaDone(false);
        break;
    case 1:     // CloseMedia
        m_host->OnLog("avctrl: CloseMedia");
        OpenMediaDone(false);
        m_mediaOpen = false;
        m_host->OnCloseMedia();
        Reply(channel, m, DSLR_S_OK, "");
        break;
    case 2:     // Start: time in ms (8 bytes, all ones = go on), preroll (8), speed, bandwidth (8)
        Arg(m, 0, &high);
        Arg(m, 1, &low);
        Arg(m, 4, &rate);
        start = high != 0 || low > 0x7FFFFFFF ? -1 : (long)low;
        wanted = GetRate(rate);
        if (m_mediaOpen) granted = m_host->OnStartMedia(start, wanted);
        m_host->OnLog("avctrl: Start at " + (start < 0 ? string("the same place") : Number(low) + " ms") + ", speed " +
            (wanted < 0 ? "-" + Number(0 - wanted) : Number(wanted)) + " of 1000" +
            (granted == wanted ? "" : ", but it gets " + Number(granted)));
        Reply(channel, m, m_mediaOpen ? DSLR_S_OK : E_INVALID_REQUEST, PutRate(granted));
        m_started = m_mediaOpen;
        if (m_started && m_mediaFailed) MediaEvent(MEDIA_DISCONNECTED);
        break;
    case 3:     // Pause
    case 4:     // not in the specification; Stop, as SoftSled2 takes it
        m_host->OnLog(m.functionHandle == 3 ? "avctrl: Pause" : "avctrl: Stop");
        if (m_mediaOpen) m_host->OnPauseMedia();
        Reply(channel, m, m_mediaOpen ? DSLR_S_OK : E_INVALID_REQUEST, "");
        break;
    case 5:     // GetDuration
    case 6:     // GetPosition
        v = !m_mediaOpen ? 0 : m.functionHandle == 5 ? m_host->MediaDuration() : m_host->MediaPosition();
        if (m_queries < 6 && ++m_queries != 0)      // it asks all the time
            m_host->OnLog((m.functionHandle == 5 ? "avctrl: GetDuration = " : "avctrl: GetPosition = ") + Number(v) + " ms");
        Reply(channel, m, DSLR_S_OK, Time(v));
        break;
    case 8:     // RegisterMediaEventCallback: class and service of the PC's event service; returns a cookie
        m_host->OnLog("avctrl: RegisterMediaEventCallback");
        if (m.argsSize == 32) {
            m_events = ++m_lastService;
            args.assign((const char *)m.args, 32);
            Call(channel, 0, 0, args + Param(m_events), "creating the event service");
        } else {
            m_host->OnLog("avctrl: ERROR " + Number((unsigned long)m.argsSize) + " bytes instead of two class IDs");
        }
        Reply(channel, m, DSLR_S_OK, Param(1));
        break;
    case 9:     // UnRegisterMediaEventCallback
        m_host->OnLog("avctrl: UnRegisterMediaEventCallback");
        if (m_events != 0) Call(channel, 0, 1, Param(m_events), "deleting the event service");
        m_events = 0;
        Reply(channel, m, DSLR_S_OK, "");
        break;
    default:
        Unknown(channel, m);
        break;
    }
}
