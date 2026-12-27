/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// rtspsession.cpp - see rtspsession.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#define _CRT_SECURE_NO_WARNINGS
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include "rtspsession.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using std::string;

#ifdef _MSC_VER
#pragma warning(disable: 4127)              // constant condition in FD_SET
#endif

#define CONNECT_MS      6000
#define ANSWER_MS       6000
#define GOODBYE_MS      300                 // for TEARDOWN: Close waits for it
#define SLICE_MS        10
#define REPORT_MS       500                 // as in the M0 capture
#define KEEP_ALIVE_MS   30000
#define LINE_SIZE       400                 // longer lines are logged in pieces
#define FIRST_PORT      50000
#define LAST_PORT       50100

// What the extender in the M0 capture sent (docs/protocol.md)
static const char COMMON[] =
    "Accept-Language: en-us, *;q=0.1\r\n"
    "Supported: com.microsoft.wm.srvppair, com.microsoft.wm.sswitch, com.microsoft.wm.eosmsg, "
        "com.microsoft.wm.predstrm, com.microsoft.wm.fastcache, com.microsoft.wm.locid, com.microsoft.wm.rtp.asf, "
        "dlna.announce, dlna.rtx, dlna.rtx-dup, com.microsoft.wm.startupprofile\r\n"
    "User-Agent: MCExtender/1.50.X.090522.00\r\n";
static const char AUDIO_BUFFER[] = "Buffer-Info.dlna.org: dejitter=6624000;CDB=6553600;BTM=0;TD=2000;BFR=1\r\n";
static const char VIDEO_BUFFER[] = "Buffer-Info.dlna.org: dejitter=2750000;CDB=39321600;BTM=0;TD=2000;BFR=1\r\n";

static void CloseSocket(SOCKET *s)
{
    if (*s != INVALID_SOCKET) closesocket(*s);
    *s = INVALID_SOCKET;
}

RtspSession::RtspSession()
    : m_host(NULL), m_end(NULL), m_count(0), m_tcp(INVALID_SOCKET), m_started(false), m_answered(false),
      m_gone(true), m_streaming(false), m_serverPlays(false), m_scaled(false), m_scale(1000), m_canFaster(false), m_faster(false), m_number(0), m_waitingFor(0), m_lastKeepAlive(0)
{
    int i;

    m_description.seconds = 0;
    for (i = 0; i < MAX_STREAMS; i++) m_streams[i].rtp = m_streams[i].rtcp = INVALID_SOCKET;
}

RtspSession::~RtspSession()
{
    Close();
}

void RtspSession::Log(const char *format, ...)
{
    char text[320];
    va_list args;

    va_start(args, format);
    _vsnprintf(text, sizeof(text) - 1, format, args);
    va_end(args);
    text[sizeof(text) - 1] = 0;
    m_host->OnRtspLog(text);
}

//------------------------------------------------------------------------------
// Connection

bool RtspSession::Connect(const string &server, int port)
{
    hostent *entry;
    unsigned long nonBlocking = 1;
    DWORD start = GetTickCount();
    fd_set set, errors;
    timeval time;
    int n = 0;

    memset(&m_server, 0, sizeof(m_server));
    m_server.sin_family = AF_INET;
    m_server.sin_port = htons((unsigned short)port);
    m_server.sin_addr.s_addr = inet_addr(server.c_str());
    if (m_server.sin_addr.s_addr == INADDR_NONE) {
        entry = gethostbyname(server.c_str());
        if (entry == NULL || entry->h_addrtype != AF_INET) {
            Log("ERROR the host name in the URL is unknown");
            return false;
        }
        memcpy(&m_server.sin_addr, entry->h_addr_list[0], 4);
    }
    m_tcp = socket(AF_INET, SOCK_STREAM, 0);
    if (m_tcp == INVALID_SOCKET) return false;
    ioctlsocket(m_tcp, FIONBIO, &nonBlocking);
    if (connect(m_tcp, (sockaddr *)&m_server, sizeof(m_server)) == 0) return true;
    while (n == 0 && !*m_end && GetTickCount() - start < CONNECT_MS) {
        FD_ZERO(&set);
        FD_ZERO(&errors);
        FD_SET(m_tcp, &set);
        FD_SET(m_tcp, &errors);
        time.tv_sec = 0;
        time.tv_usec = 50000;
        n = select((int)m_tcp + 1, NULL, &set, &errors, &time);
        if (n > 0 && FD_ISSET(m_tcp, &errors)) n = -1;
    }
    if (n <= 0 && !*m_end) Log("ERROR no connection to port %d", port);
    return n > 0;
}

bool RtspSession::Send(const string &data)
{
    size_t sent = 0;
    DWORD start = GetTickCount();
    int n;

    while (sent < data.size()) {
        n = send(m_tcp, data.data() + sent, (int)(data.size() - sent), 0);
        if (n > 0) sent += n;
        else if (WSAGetLastError() != WSAEWOULDBLOCK || GetTickCount() - start > GOODBYE_MS) return false;
        else Sleep(5);
    }
    return true;
}

// The connection and the ports are served while it waits
bool RtspSession::Request(const char *method, const string &url, const string &extra, RtspMessage *answer, DWORD timeout)
{
    DWORD start = GetTickCount();
    bool ending = *m_end;                   // TEARDOWN is sent after Close

    if (m_gone) return false;
    m_waitingFor = ++m_number;
    m_answered = false;
    m_lastKeepAlive = start;
    if (!Send(RtspRequest(method, url, m_number, m_session, extra))) m_gone = true;
    while (!m_answered && !m_gone && (!*m_end || ending) && GetTickCount() - start < timeout) Poll(SLICE_MS);
    m_waitingFor = 0;
    if (!m_answered) {
        if (!*m_end) Log("ERROR no answer to %s", method);
        return false;
    }
    *answer = m_answer;
    return true;
}

// Waits for data on any socket and takes it
void RtspSession::Poll(DWORD waitMs)
{
    SOCKET s;
    char buffer[4096];
    RtspMessage m;
    fd_set set;
    timeval time;
    size_t used;
    int i, n, high = 0;

    FD_ZERO(&set);
    for (i = 0; i <= m_count * 2; i++) {
        s = i == m_count * 2 ? (m_gone ? INVALID_SOCKET : m_tcp) : i % 2 != 0 ? m_streams[i / 2].rtcp : m_streams[i / 2].rtp;
        if (s == INVALID_SOCKET) continue;
        FD_SET(s, &set);
        if ((int)s > high) high = (int)s;
    }
    time.tv_sec = 0;
    time.tv_usec = waitMs * 1000;
    if (high == 0) Sleep(waitMs);
    else if (select(high + 1, &set, NULL, NULL, &time) > 0) {
        for (i = 0; i < m_count; i++) {
            if (m_streams[i].rtp != INVALID_SOCKET && FD_ISSET(m_streams[i].rtp, &set)) Packets(&m_streams[i]);
            // The PC's reports are not used
            if (m_streams[i].rtcp != INVALID_SOCKET && FD_ISSET(m_streams[i].rtcp, &set))
                while (recv(m_streams[i].rtcp, buffer, sizeof(buffer), 0) > 0) ;
        }
        if (!m_gone && FD_ISSET(m_tcp, &set)) {
            n = recv(m_tcp, buffer, sizeof(buffer), 0);
            if (n == 0 || (n < 0 && WSAGetLastError() != WSAEWOULDBLOCK)) m_gone = true;
            if (n > 0) m_in.append(buffer, n);
            while (!m_in.empty() && (used = RtspParse(m_in.data(), m_in.size(), &m)) != 0) {
                if (used == RTSP_BAD) {
                    Log("ERROR the PC does not speak RTSP");
                    m_gone = true;
                    break;
                }
                m_in.erase(0, used);
                Incoming(m);
            }
        }
    }
    if (m_streaming) m_host->OnRtspData();
}

void RtspSession::Packets(RtspStream *s)
{
    char buffer[4096], text[200];
    sockaddr_in from;
    int n, size, packets, k, pos;

    for (packets = 0; packets < 200; packets++) {
        size = sizeof(from);
        n = recvfrom(s->rtp, buffer, sizeof(buffer), 0, (sockaddr *)&from, &size);
        if (n <= 0) break;
        if (from.sin_addr.s_addr != m_server.sin_addr.s_addr) continue;
        if (s->samplesLogged < 3) {         // the formats are only partly described, so show them
            pos = sprintf(text, "%.8s packet of %d bytes:", s->format.kind.c_str(), n);
            for (k = 0; k < n && k < 60; k++) pos += sprintf(text + pos, "%s%02x", k % 4 == 0 ? " " : "",
                (unsigned char)buffer[k]);
            s->samplesLogged++;
            m_host->OnRtspLog(text);
        }
        if (s->receiver.Receive(buffer, n, GetTickCount())) s->lastPacket = GetTickCount();
    }
}

void RtspSession::Incoming(const RtspMessage &m)
{
    unsigned short sequence;
    unsigned long time;
    int i;

    if (m.status != 0) {
        if (m_waitingFor == 0 || atoi(m.Header("CSeq").c_str()) != m_waitingFor) return;    // came too late
        m_answer = m;
        m_answered = true;
        return;
    }
    Send("RTSP/1.0 200 OK\r\nCSeq: " + m.Header("CSeq") + "\r\n" +
        (m_session.empty() ? string() : "Session: " + m_session + "\r\n") + "\r\n");
    Log("the PC says: %.60s, event %.40s", m.firstLine.substr(0, m.firstLine.find(' ')).c_str(),
        m.Header("Event-Type.dlna.org").c_str());
    if (m.Header("Event-Type.dlna.org").compare(0, 4, "2000") != 0 || !m_streaming) return;
    for (i = 0; i < m_count; i++) {
        RtspStream &s = m_streams[i];
        // The number is that of the packet after the last
        if (RtspRtpInfo(m.Header("RTP-Info"), s.format.control, &sequence, &time)) {
            s.haveEnd = true;
            s.endSequence = sequence;
            s.endSince = GetTickCount();
        } else Log("the end of %.8s has no packet number: %.200s", s.format.kind.c_str(), m.Header("RTP-Info").c_str());
    }
}

//------------------------------------------------------------------------------
// Opening

bool RtspSession::Open(const string &url, RtspSessionHost *host, const volatile bool *end)
{
    RtspMessage answer;
    string server;
    WSADATA wsa;
    int port;

    Close();
    m_url.assign(url.data(), url.size());
    m_host = host;
    m_end = end;
    m_in.erase();
    m_session.erase();
    m_description.streams.clear();
    m_gone = m_answered = m_streaming = m_serverPlays = false;
    m_number = m_waitingFor = 0;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        Log("ERROR no Winsock");
        return false;
    }
    m_started = true;
    if (!RtspParseUrl(m_url, &server, &port)) {
        Log("ERROR not an RTSP URL");
        return false;
    }
    if (!Connect(server, port) ||
        !Request("DESCRIBE", m_url, string("Accept: application/sdp\r\n") + COMMON, &answer, ANSWER_MS)) return false;
    LogAnswer(answer);
    // 500 is final: the PC does not offer the file in this form, and Media Center
    // has another URL when this one is refused
    if (answer.status != 200 || !SdpParse(answer.body, &m_description)) return false;
    // Without this word a client must not send Speed (MS-RTSP 2.2.6.10.2)
    m_scaled = false;
    m_canFaster = answer.Header("Supported").find("com.microsoft.wm.fastcache") != string::npos;
    m_base = answer.Header("Content-Base");
    if (m_base.empty()) m_base = m_url.substr(0, m_url.rfind('/') + 1);
    return true;
}

void RtspSession::Close()
{
    RtspMessage answer;
    int i;

    if (!m_started) return;
    m_streaming = false;
    if (!m_session.empty()) Request("TEARDOWN", m_url, COMMON, &answer, GOODBYE_MS);
    m_session.erase();
    CloseSocket(&m_tcp);
    for (i = 0; i < MAX_STREAMS; i++) {
        CloseSocket(&m_streams[i].rtp);
        CloseSocket(&m_streams[i].rtcp);
    }
    m_count = 0;
    m_gone = true;
    m_started = false;
    WSACleanup();
}

// Two ports next to each other, the first one even
bool RtspSession::OpenPorts(RtspStream *s)
{
    unsigned long nonBlocking = 1;
    sockaddr_in a;
    int port, size = s->format.kind == "video" ? 1024 * 1024 : 256 * 1024;

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    for (port = FIRST_PORT; port < LAST_PORT; port += 2) {
        s->rtp = socket(AF_INET, SOCK_DGRAM, 0);
        s->rtcp = socket(AF_INET, SOCK_DGRAM, 0);
        if (s->rtp == INVALID_SOCKET || s->rtcp == INVALID_SOCKET) break;
        a.sin_port = htons((unsigned short)port);
        if (bind(s->rtp, (sockaddr *)&a, sizeof(a)) == 0) {
            a.sin_port = htons((unsigned short)(port + 1));
            if (bind(s->rtcp, (sockaddr *)&a, sizeof(a)) == 0) {
                ioctlsocket(s->rtp, FIONBIO, &nonBlocking);
                ioctlsocket(s->rtcp, FIONBIO, &nonBlocking);
                if (setsockopt(s->rtp, SOL_SOCKET, SO_RCVBUF, (const char *)&size, sizeof(size)) != 0)
                    Log("no receive buffer of %d bytes (%d)", size, WSAGetLastError());
                s->feedbackTo.sin_port = htons((unsigned short)port);   // until SetupStream reads the PC's
                return true;
            }
        }
        CloseSocket(&s->rtp);
        CloseSocket(&s->rtcp);
    }
    CloseSocket(&s->rtp);
    CloseSocket(&s->rtcp);
    Log("ERROR no free ports");
    return false;
}

bool RtspSession::Setup()
{
    size_t i;

    if (m_description.streams.empty() || m_description.streams.size() > MAX_STREAMS) return false;
    for (i = 0; i < m_description.streams.size(); i++) {
        m_streams[i].format = m_description.streams[i];
        if (!SetupStream(&m_streams[i])) return false;
        m_count = (int)i + 1;
    }
    m_lastKeepAlive = GetTickCount();
    return true;
}

bool RtspSession::SetupStream(RtspStream *s)
{
    RtspMessage answer;
    string url, transport;
    char text[96];
    int port;
    size_t dash;

    s->haveEnd = s->timeKnown = false;
    s->samplesLogged = 0;
    s->source = s->sender = s->firstTime = 0;
    if (!OpenPorts(s)) return false;
    port = ntohs(s->feedbackTo.sin_port);
    sprintf(text, "Transport: RTP/AVPF/UDP;unicast;client_port=%d-%d\r\n", port, port + 1);
    url = s->format.control.find("://") != string::npos ? s->format.control :
        m_base + (m_base[m_base.size() - 1] == '/' ? "" : "/") + s->format.control;
    if (!Request("SETUP", url, string(text) + (s->format.kind == "video" ? VIDEO_BUFFER : AUDIO_BUFFER) + COMMON,
        &answer, ANSWER_MS)) return false;
    transport = answer.Header("Transport");
    if (answer.status != 200) {
        Log("ERROR SETUP: %.100s", answer.firstLine.c_str());
        return false;
    }
    m_session = answer.Header("Session");
    if (m_session.find(';') != string::npos) m_session.erase(m_session.find(';'));
    transport = transport.substr(0, transport.find(','));
    s->source = strtoul(RtspParameter(transport, "ssrc").c_str(), NULL, 16);
    s->sender = strtoul(RtspParameter(transport, "rtcp-fb-ssrc").c_str(), NULL, 16);
    s->feedbackTo = m_server;
    url = RtspParameter(transport, "server_port");
    dash = url.find('-');
    port = dash == string::npos ? atoi(url.c_str()) + 1 : atoi(url.c_str() + dash + 1);
    s->feedbackTo.sin_port = htons((unsigned short)port);
    s->receiver.Init(s->format.payload, s->format.rtxPayload);
    Log("SETUP done: %.200s", transport.c_str());
    return true;
}

void RtspSession::LogAnswer(const RtspMessage &m)
{
    SdpDescription d;
    size_t i, pos, next;
    string line;

    Log("DESCRIBE: %.100s", m.firstLine.c_str());
    if (SdpParse(m.body, &d)) {
        Log("*** %u streams, %.1f s, %s", (unsigned)d.streams.size(), d.seconds,
            d.speeds ? "can be played faster" : "no other speeds");
        for (i = 0; i < d.streams.size(); i++) m_host->OnRtspLog("*** " + SdpSummary(d.streams[i]));
        // Nothing new in the description of PCM
        if (d.streams.size() == 1 && d.streams[0].encoding == "L16") return;
    }
    for (i = 0; i < m.headers.size(); i++) m_host->OnRtspLog("  " + m.headers[i].first + ": " + m.headers[i].second);
    for (pos = 0; pos < m.body.size(); pos = next) {
        next = m.body.find('\n', pos);
        next = next == string::npos ? m.body.size() : next + 1;
        line = m.body.substr(pos, next - pos);
        while (!line.empty() && (line[line.size() - 1] == '\r' || line[line.size() - 1] == '\n')) line.erase(line.size() - 1);
        if (line.compare(0, 2, "s=") == 0) line = "s=(title)";
        for (i = 0; i < line.size(); i += LINE_SIZE) m_host->OnRtspLog((i == 0 ? "  " : "  ... ") + line.substr(i, LINE_SIZE));
    }
}

//------------------------------------------------------------------------------
// Playing

bool RtspSession::Play(long ms, unsigned long *startMs, bool faster, long scale)
{
    RtspMessage answer;
    string extra, range;
    unsigned short sequence;
    char text[64];
    int i;

    m_streaming = false;
    Pause();
    for (i = 0; i < m_count; i++) {
        m_streams[i].receiver.Restart();
        m_streams[i].haveEnd = m_streams[i].timeKnown = false;
    }
    if (ms >= 0) {
        sprintf(text, "Range: npt=%ld.%03ld-\r\n", ms / 1000, ms % 1000);
        extra = text;
    }
    // As a Linksys DMA2200 does it; it names the scale each time
    if (scale != 1000 || m_scaled) {
        sprintf(text, "Scale: %.3f\r\n", scale / 1000.0);
        extra += text;
        m_scaled = true;
    }
    faster = faster && m_canFaster && scale == 1000;
    if (!Request("PLAY", m_url, extra + (faster ? "Speed: 2.0\r\n" : "") + COMMON, &answer, ANSWER_MS)) return false;
    if (faster && answer.status != 200) {
        Log("PLAY at twice the speed: %.100s", answer.firstLine.c_str());
        m_canFaster = false;
        if (!Request("PLAY", m_url, extra + COMMON, &answer, ANSWER_MS)) return false;
    }
    if (answer.status != 200 && scale != 1000 && scale != 5000 && scale != -5000) {
        Log("PLAY at %.2f times the speed: %.100s", scale / 1000.0, answer.firstLine.c_str());
        return Play(ms, startMs, false, scale < 0 ? -5000 : 5000);      // known to work
    }
    if (answer.status != 200) {
        Log("PLAY: %.100s", answer.firstLine.c_str());
        return false;
    }
    m_serverPlays = true;
    m_scale = 1000;
    if (scale != 1000) {
        m_scale = (long)(atof(answer.Header("Scale").c_str()) * 1000);
        if (m_scale == 0) m_scale = 1000;   // it says nothing about it
        Log("PLAY: asked for %.2f times the speed, the PC says '%.20s'", scale / 1000.0, answer.Header("Scale").c_str());
    }
    m_faster = faster && atof(answer.Header("Speed").c_str()) > 1;
    if (faster) Log("PLAY: asked for speed 2, the PC says '%.20s'", answer.Header("Speed").c_str());
    range = answer.Header("Range");
    *startMs = range.compare(0, 4, "npt=") == 0 ? (unsigned long)(atof(range.c_str() + 4) * 1000 + 0.5) : ms < 0 ? 0 : ms;
    for (i = 0; i < m_count; i++) {
        RtspStream &s = m_streams[i];
        s.timeKnown = RtspRtpInfo(answer.Header("RTP-Info"), s.format.control, &sequence, &s.firstTime);
        s.receiver.SetStart(s.timeKnown ? (long)sequence : -1, GetTickCount());
        s.lastPacket = s.lastReport = GetTickCount();
        Log("PLAY from %ld ms: the PC starts at %lu ms, %.8s packet %d, time %lu", ms, *startMs, s.format.kind.c_str(),
            s.timeKnown ? (int)sequence : -1, s.timeKnown ? s.firstTime : 0);
    }
    m_streaming = true;
    return true;
}

void RtspSession::Pause()
{
    RtspMessage answer;

    if (!m_serverPlays) return;
    m_serverPlays = false;
    if (Request("PAUSE", m_url, COMMON, &answer, ANSWER_MS) && answer.status != 200)
        Log("PAUSE: %.100s", answer.firstLine.c_str());
}

void RtspSession::Feedback()
{
    DWORD now = GetTickCount();
    string data;
    int i;

    for (i = 0; i < m_count; i++) {
        RtspStream &s = m_streams[i];
        data = s.receiver.Requests(s.sender, s.source, now);
        if (data.empty()) {
            if (now - s.lastReport < REPORT_MS) continue;
            data = s.receiver.Report(s.sender, s.source);
        }
        s.lastReport = now;
        sendto(s.rtcp, data.data(), (int)data.size(), 0, (sockaddr *)&s.feedbackTo, sizeof(s.feedbackTo));
    }
}

void RtspSession::KeepAlive()
{
    RtspMessage answer;

    if (!m_gone && GetTickCount() - m_lastKeepAlive > KEEP_ALIVE_MS) Request("OPTIONS", m_url, COMMON, &answer, ANSWER_MS);
}
