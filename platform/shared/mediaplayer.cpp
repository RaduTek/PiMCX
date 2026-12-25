/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// mediaplayer.cpp - plays a medium from the PC, see mediaplayer.h
//
#define _CRT_SECURE_NO_DEPRECATE
#define _CRT_SECURE_NO_WARNINGS
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include "mediaplayer.h"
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
#define FIRST_FILL_MS   250                 // sound to collect before it starts: the user waits for it
#define FILL_MS         600                 // the same after the sound has run out
#define GIVE_UP_MS      400                 // lost packets
#define LOW_MS          100                 // with less sound than this they are given up sooner
#define GIVE_UP_LOW_MS  40
#define SILENCE_MS      5000                // no packets: the end, or a broken connection
#define REPORT_MS       500                 // as in the M0 capture
#define KEEP_ALIVE_MS   30000
#define LOG_MS          10000
#define SAME_PLACE_MS   1500                // Start with the current time is not a seek
#define MAX_GAP_FRAMES  (48000 * 5)
#define LINE_SIZE       400                 // longer lines are logged in pieces
#define FIRST_PORT      50000
#define LAST_PORT       50100

// What the extender in the M0 capture sent (docs/protocol.md)
static const char LANGUAGE[] = "Accept-Language: en-us, *;q=0.1\r\n";
static const char COMMON[] =
    "Supported: com.microsoft.wm.srvppair, com.microsoft.wm.sswitch, com.microsoft.wm.eosmsg, "
        "com.microsoft.wm.predstrm, com.microsoft.wm.fastcache, com.microsoft.wm.locid, com.microsoft.wm.rtp.asf, "
        "dlna.announce, dlna.rtx, dlna.rtx-dup, com.microsoft.wm.startupprofile\r\n"
    "User-Agent: MCExtender/1.50.X.090522.00\r\n";
static const char BUFFER_INFO[] = "Buffer-Info.dlna.org: dejitter=6624000;CDB=6553600;BTM=0;TD=2000;BFR=1\r\n";

static void CloseSocket(SOCKET *s)
{
    if (*s != INVALID_SOCKET) closesocket(*s);
    *s = INVALID_SOCKET;
}

MediaPlayer::MediaPlayer()
    : m_sink(NULL), m_host(NULL), m_thread(NULL), m_wantStart(false), m_wantPause(false), m_wantWind(false),
      m_windDirection(0), m_startMs(-1), m_startRate(1000), m_end(false),
      m_volume(65535), m_duration(0), m_position(0), m_volumeSet(0), m_state(STATE_FAILED), m_winding(false), m_tcp(INVALID_SOCKET),
      m_rtp(INVALID_SOCKET), m_rtcp(INVALID_SOCKET)
{
    InitializeCriticalSection(&m_lock);
}

MediaPlayer::~MediaPlayer()
{
    Close();
    DeleteCriticalSection(&m_lock);
}

bool MediaPlayer::Open(const string &url, AudioSink *sink, MediaPlayerHost *host)
{
    Close();
    // A copy of its own: CE's strings may share their memory between threads
    m_url.assign(url.data(), url.size());
    m_sink = sink;
    m_host = host;
    m_end = m_wantStart = m_wantPause = m_wantWind = m_winding = false;
    m_state = STATE_READY;
    m_duration = m_position = 0;
    m_thread = CreateThread(NULL, 0, ThreadProc, this, 0, NULL);
    if (m_thread == NULL) return false;
    // It sleeps nearly always, but has to be on time while the interface is drawn
    SetThreadPriority(m_thread, THREAD_PRIORITY_HIGHEST);
    return true;
}

void MediaPlayer::Close()
{
    if (m_thread == NULL) return;
    m_end = true;
    WaitForSingleObject(m_thread, INFINITE);
    CloseHandle(m_thread);
    m_thread = NULL;
    m_state = STATE_FAILED;
    m_winding = false;
}

void MediaPlayer::Start(long ms, long rate)
{
    EnterCriticalSection(&m_lock);
    m_wantStart = true;
    m_wantPause = m_wantWind = false;
    m_startMs = ms;
    m_startRate = MediaRate(rate);
    LeaveCriticalSection(&m_lock);
}

void MediaPlayer::Pause()
{
    EnterCriticalSection(&m_lock);
    m_wantPause = true;
    m_wantStart = m_wantWind = false;
    LeaveCriticalSection(&m_lock);
}

bool MediaPlayer::Wind(int direction)
{
    State state = m_state;
    bool ok;

    EnterCriticalSection(&m_lock);
    if (m_wantPause) ok = false;
    else if (direction == 0) ok = m_winding || m_wantWind;
    else ok = (state == STATE_PLAYING || state == STATE_SCANNING);
    if (ok) {
        m_wantWind = true;
        m_windDirection = direction;
    }
    LeaveCriticalSection(&m_lock);
    return ok;
}

DWORD WINAPI MediaPlayer::ThreadProc(LPVOID param)
{
    ((MediaPlayer *)param)->Run();
    return 0;
}

void MediaPlayer::Log(const char *format, ...)
{
    char text[320];
    va_list args;

    va_start(args, format);
    _vsnprintf(text, sizeof(text) - 1, format, args);
    va_end(args);
    text[sizeof(text) - 1] = 0;
    Tell(text);
}

// Writing the log takes the host time, and Media Center is waiting for the
// answer to OpenMedia: the answer comes first
void MediaPlayer::Tell(const string &text)
{
    if (m_opening) m_early.push_back(text);
    else m_host->OnPlayerLog(text);
}

void MediaPlayer::Opened(bool ok)
{
    size_t i;

    if (!m_opening) return;
    m_opening = false;
    if (!m_end) m_host->OnPlayerOpened(ok);
    for (i = 0; i < m_early.size(); i++) m_host->OnPlayerLog(m_early[i]);
    m_early.clear();
}

void MediaPlayer::Run()
{
    string server;
    RtspMessage answer;
    WSADATA wsa;
    int port;
    bool ok = false;

    m_opening = true;
    m_early.clear();
    m_in.erase();
    m_session.erase();
    m_base.erase();
    m_pcm.erase();
    m_gone = m_answered = false;
    m_number = m_waitingFor = 0;
    m_serverPlays = m_played = m_streaming = m_filling = m_bufferedSent = m_haveEnd = m_all = false;
    m_fillMs = FIRST_FILL_MS;
    m_interruptions = m_framesIn = m_framesOut = m_baseMs = 0;
    m_samplesLogged = 0;
    m_volumeSet = 0xFFFFFFFF;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        Log("ERROR no Winsock");
        Opened(false);
        return;
    }
    if (RtspParseUrl(m_url, &server, &port)) ok = Connect(server, port) && Describe() && Setup();
    else Log("ERROR not an RTSP URL");

    Opened(ok);
    if (ok) Play();
    if (!m_session.empty() && !m_gone) {
        m_streaming = false;
        Request("TEARDOWN", m_url, string(LANGUAGE) + COMMON, &answer, GOODBYE_MS);
    }
    m_sink->Close();
    CloseSocket(&m_tcp);
    CloseSocket(&m_rtp);
    CloseSocket(&m_rtcp);
    WSACleanup();
}

//------------------------------------------------------------------------------
// Connection

bool MediaPlayer::Connect(const string &server, int port)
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
    while (n == 0 && !m_end && GetTickCount() - start < CONNECT_MS) {
        FD_ZERO(&set);
        FD_ZERO(&errors);
        FD_SET(m_tcp, &set);
        FD_SET(m_tcp, &errors);
        time.tv_sec = 0;
        time.tv_usec = 50000;
        n = select((int)m_tcp + 1, NULL, &set, &errors, &time);
        if (n > 0 && FD_ISSET(m_tcp, &errors)) n = -1;
    }
    if (n <= 0 && !m_end) Log("ERROR no connection to port %d", port);
    return n > 0;
}

bool MediaPlayer::Send(const string &data)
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
bool MediaPlayer::Request(const char *method, const string &url, const string &extra, RtspMessage *answer, DWORD timeout)
{
    DWORD start = GetTickCount();
    bool ending = m_end;                    // TEARDOWN is sent after Close

    if (m_gone) return false;
    m_waitingFor = ++m_number;
    m_answered = false;
    m_lastKeepAlive = start;
    if (!Send(RtspRequest(method, url, m_number, m_session, extra))) m_gone = true;
    while (!m_answered && !m_gone && (!m_end || ending) && GetTickCount() - start < timeout) Poll(SLICE_MS);
    m_waitingFor = 0;
    if (!m_answered) {
        if (!m_end) Log("ERROR no answer to %s", method);
        return false;
    }
    *answer = m_answer;
    return true;
}

// Waits for data on any socket and takes it
void MediaPlayer::Poll(DWORD waitMs)
{
    static const int SOCKETS = 3;
    SOCKET all[SOCKETS];
    char buffer[4096];
    RtspMessage m;
    sockaddr_in from;
    fd_set set;
    timeval time;
    size_t used;
    int i, n, size, high = 0, packets;

    all[0] = m_gone ? INVALID_SOCKET : m_tcp;
    all[1] = m_rtp;
    all[2] = m_rtcp;
    FD_ZERO(&set);
    for (i = 0; i < SOCKETS; i++) {
        if (all[i] == INVALID_SOCKET) continue;
        FD_SET(all[i], &set);
        if ((int)all[i] > high) high = (int)all[i];
    }
    time.tv_sec = 0;
    time.tv_usec = waitMs * 1000;
    if (high == 0) Sleep(waitMs);
    else if (select(high + 1, &set, NULL, NULL, &time) > 0) {
        for (i = 1; i < SOCKETS; i++) {
            if (all[i] == INVALID_SOCKET || !FD_ISSET(all[i], &set)) continue;
            for (packets = 0; packets < 200; packets++) {
                size = sizeof(from);
                n = recvfrom(all[i], buffer, sizeof(buffer), 0, (sockaddr *)&from, &size);
                if (n <= 0) break;
                if (i != 1 || from.sin_addr.s_addr != m_server.sin_addr.s_addr) continue;
                if (m_samplesLogged < 3) {  // the format is only described, so show it
                    char text[160];
                    int k, pos = sprintf(text, "packet of %d bytes:", n);
                    for (k = 0; k < n && k < 40; k++) pos += sprintf(text + pos, "%s%02x", k % 4 == 0 ? " " : "",
                        (unsigned char)buffer[k]);
                    m_samplesLogged++;
                    Tell(text);
                }
                if (m_receiver.Receive(buffer, n, GetTickCount())) m_lastPacket = GetTickCount();
            }
        }
        if (all[0] != INVALID_SOCKET && FD_ISSET(m_tcp, &set)) {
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
    if (m_streaming) Feed();
}

void MediaPlayer::Incoming(const RtspMessage &m)
{
    unsigned short sequence = 0;
    unsigned long time = 0;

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
    if (m.Header("Event-Type.dlna.org").compare(0, 4, "2000") == 0 && m_streaming) {
        // The number is that of the packet after the last
        m_haveEnd = RtspRtpInfo(m.Header("RTP-Info"), m_stream.control, &sequence, &time);
        m_endSequence = sequence;
        m_endSince = GetTickCount();
        if (!m_haveEnd) Log("the end has no packet number: %.200s", m.Header("RTP-Info").c_str());
    }
}

//------------------------------------------------------------------------------
// Opening

bool MediaPlayer::Describe()
{
    RtspMessage answer;
    SdpDescription d;
    size_t slash;

    if (!Request("DESCRIBE", m_url, string("Accept: application/sdp\r\n") + LANGUAGE + COMMON, &answer, ANSWER_MS))
        return false;
    LogAnswer(answer);
    // 500 is final: the PC does not offer the file in this form, and Media Center
    // has another URL when this one is refused
    if (answer.status != 200 || !SdpParse(answer.body, &d)) return false;
    m_duration = (unsigned long)(d.seconds * 1000);
    m_base = answer.Header("Content-Base");
    if (m_base.empty()) {
        slash = m_url.rfind('/');
        m_base = m_url.substr(0, slash + 1);
    }
    if (d.streams.size() != 1 || d.streams[0].encoding != "L16" || d.streams[0].clock < 8000 ||
        d.streams[0].clock > 48000 || d.streams[0].channels < 1 || d.streams[0].channels > 2) {
        Log("not PCM: there is no decoder yet");
        return false;
    }
    m_stream = d.streams[0];
    m_frameBytes = m_stream.channels * 2;
    return true;
}

// Two ports next to each other, the first one even
bool MediaPlayer::OpenPorts()
{
    unsigned long nonBlocking = 1;
    sockaddr_in a;
    int port, size = 256 * 1024;

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    for (port = FIRST_PORT; port < LAST_PORT; port += 2) {
        m_rtp = socket(AF_INET, SOCK_DGRAM, 0);
        m_rtcp = socket(AF_INET, SOCK_DGRAM, 0);
        if (m_rtp == INVALID_SOCKET || m_rtcp == INVALID_SOCKET) break;
        a.sin_port = htons((unsigned short)port);
        if (bind(m_rtp, (sockaddr *)&a, sizeof(a)) == 0) {
            a.sin_port = htons((unsigned short)(port + 1));
            if (bind(m_rtcp, (sockaddr *)&a, sizeof(a)) == 0) {
                ioctlsocket(m_rtp, FIONBIO, &nonBlocking);
                ioctlsocket(m_rtcp, FIONBIO, &nonBlocking);
                setsockopt(m_rtp, SOL_SOCKET, SO_RCVBUF, (const char *)&size, sizeof(size));
                m_feedbackTo.sin_port = htons((unsigned short)port);    // until Setup reads the PC's
                return true;
            }
        }
        CloseSocket(&m_rtp);
        CloseSocket(&m_rtcp);
    }
    CloseSocket(&m_rtp);
    CloseSocket(&m_rtcp);
    Log("ERROR no free ports");
    return false;
}

bool MediaPlayer::Setup()
{
    RtspMessage answer;
    string url, transport;
    char text[96];
    int port;
    size_t dash;

    if (!m_sink->Open(m_stream.clock, m_stream.channels)) {
        Log("ERROR the sound device cannot be opened");
        return false;
    }
    if (!OpenPorts()) return false;
    port = ntohs(m_feedbackTo.sin_port);
    sprintf(text, "Transport: RTP/AVPF/UDP;unicast;client_port=%d-%d\r\n", port, port + 1);
    url = m_stream.control.find("://") != string::npos ? m_stream.control :
        m_base + (m_base[m_base.size() - 1] == '/' ? "" : "/") + m_stream.control;
    if (!Request("SETUP", url, string(text) + LANGUAGE + BUFFER_INFO + COMMON, &answer, ANSWER_MS)) return false;
    transport = answer.Header("Transport");
    if (answer.status != 200) {
        Log("ERROR SETUP: %.100s", answer.firstLine.c_str());
        return false;
    }
    m_session = answer.Header("Session");
    if (m_session.find(';') != string::npos) m_session.erase(m_session.find(';'));
    transport = transport.substr(0, transport.find(','));
    m_source = strtoul(RtspParameter(transport, "ssrc").c_str(), NULL, 16);
    m_sender = strtoul(RtspParameter(transport, "rtcp-fb-ssrc").c_str(), NULL, 16);
    m_feedbackTo = m_server;
    url = RtspParameter(transport, "server_port");
    dash = url.find('-');
    port = dash == string::npos ? atoi(url.c_str()) + 1 : atoi(url.c_str() + dash + 1);
    m_feedbackTo.sin_port = htons((unsigned short)port);
    m_receiver.Init(m_stream.payload, m_stream.rtxPayload);
    Log("SETUP done: %.200s", transport.c_str());
    return true;
}

void MediaPlayer::LogAnswer(const RtspMessage &m)
{
    SdpDescription d;
    size_t i, pos, next;
    string line;

    Log("DESCRIBE: %.100s", m.firstLine.c_str());
    if (SdpParse(m.body, &d)) {
        Log("*** %u streams, %.1f s", (unsigned)d.streams.size(), d.seconds);
        for (i = 0; i < d.streams.size(); i++) Tell("*** " + SdpSummary(d.streams[i]));
        // Nothing new in the description of PCM
        if (d.streams.size() == 1 && d.streams[0].encoding == "L16") return;
    }
    for (i = 0; i < m.headers.size(); i++) Tell("  " + m.headers[i].first + ": " + m.headers[i].second);
    for (pos = 0; pos < m.body.size(); pos = next) {
        next = m.body.find('\n', pos);
        next = next == string::npos ? m.body.size() : next + 1;
        line = m.body.substr(pos, next - pos);
        while (!line.empty() && (line[line.size() - 1] == '\r' || line[line.size() - 1] == '\n')) line.erase(line.size() - 1);
        if (line.compare(0, 2, "s=") == 0) line = "s=(title)";
        for (i = 0; i < line.size(); i += LINE_SIZE) Tell((i == 0 ? "  " : "  ... ") + line.substr(i, LINE_SIZE));
    }
}

//------------------------------------------------------------------------------
// Playing

void MediaPlayer::Play()
{
    RtspMessage answer;

    m_lastKeepAlive = GetTickCount();
    while (!m_end) {
        Command();
        Poll(SLICE_MS);
        if (m_state == STATE_FAILED) continue;
        if (m_volume != m_volumeSet) {
            m_volumeSet = m_volume;
            m_sink->SetVolume(m_volumeSet);
        }
        if (m_state == STATE_PLAYING) {
            Feedback();
            if (GetTickCount() - m_lastLog >= LOG_MS) LogPlaying("playing");
        }
        if (m_state == STATE_SCANNING) Scan();
        if (m_gone && !m_all && m_state != STATE_ENDED) Fail("the PC has closed the connection");
        else if (!m_gone && GetTickCount() - m_lastKeepAlive > KEEP_ALIVE_MS)
            Request("OPTIONS", m_url, string(LANGUAGE) + COMMON, &answer, ANSWER_MS);
    }
    if (m_state == STATE_PLAYING) LogPlaying("closed");
}

void MediaPlayer::Fail(const string &why)
{
    if (m_end) return;
    Tell("ERROR " + why);
    m_state = STATE_FAILED;
    m_streaming = false;
    m_sink->Reset();
    m_host->OnPlayerEvent(PLAYER_DISCONNECTED);
}

void MediaPlayer::Command()
{
    bool start, pause, wind;
    long ms, rate;
    int direction;

    EnterCriticalSection(&m_lock);
    start = m_wantStart;
    pause = m_wantPause;
    wind = m_wantWind;
    direction = m_windDirection;
    ms = m_startMs;
    rate = m_startRate;
    m_wantStart = m_wantPause = m_wantWind = false;
    LeaveCriticalSection(&m_lock);
    if (m_state == STATE_FAILED) return;
    if (start) DoStart(ms, rate);
    if (start || pause) m_winding = false;
    if (wind) DoWind(direction);
    else if (pause && m_state == STATE_PLAYING) DoPause();
    else if (pause && m_state == STATE_SCANNING) m_state = STATE_PAUSED;
}

void MediaPlayer::DoPause()
{
    RtspMessage answer;

    m_state = STATE_PAUSED;
    m_streaming = false;
    m_sink->Pause(true);
    LogPlaying("paused");
    if (Request("PAUSE", m_url, string(LANGUAGE) + COMMON, &answer, ANSWER_MS) && answer.status != 200)
        Log("PAUSE: %.100s", answer.firstLine.c_str());
    m_serverPlays = false;
}

// After a pause the PC is asked for the same place again: what was collected
// before the pause does not have to fit to what comes after it
void MediaPlayer::DoStart(long ms, long rate)
{
    RtspMessage answer;
    string extra, range;
    unsigned short sequence = 0;
    unsigned long position = m_position, difference;
    char text[64];
    bool known;

    if (ms < 0) ms = m_state == STATE_ENDED ? 0 : (long)position;
    difference = (unsigned long)ms > position ? ms - position : position - ms;
    if (m_duration != 0 && (unsigned long)ms > m_duration) ms = m_duration;
    if (rate != 1000) {
        DoScan(ms, rate);
        return;
    }
    if (m_state == STATE_PLAYING && difference < SAME_PLACE_MS) return;

    m_streaming = false;
    if (m_serverPlays) Request("PAUSE", m_url, string(LANGUAGE) + COMMON, &answer, ANSWER_MS);
    m_sink->Reset();
    m_pcm.erase();
    m_receiver.Restart();
    m_haveEnd = m_all = m_timeKnown = false;
    m_framesIn = m_framesOut = 0;
    // The first PLAY from the start is sent without a range, as in the M0 capture
    if (m_played || ms != 0) {
        sprintf(text, "Range: npt=%ld.%03ld-\r\n", ms / 1000, ms % 1000);
        extra = text;
    }
    if (!Request("PLAY", m_url, extra + LANGUAGE + COMMON, &answer, ANSWER_MS) || answer.status != 200) {
        if (m_answered) Log("PLAY: %.100s", answer.firstLine.c_str());
        Fail("the PC does not play");
        return;
    }
    m_played = m_serverPlays = true;
    range = answer.Header("Range");
    m_baseMs = range.compare(0, 4, "npt=") == 0 ? (unsigned long)(atof(range.c_str() + 4) * 1000 + 0.5) : ms;
    known = RtspRtpInfo(answer.Header("RTP-Info"), m_stream.control, &sequence, &m_firstTime);
    m_timeKnown = known;
    m_receiver.SetStart(known ? (long)sequence : -1, GetTickCount());
    Log("PLAY from %ld ms: the PC starts at %lu ms, packet %d, time %lu", ms, m_baseMs, known ? (int)sequence : -1,
        known ? m_firstTime : 0);
    m_state = STATE_PLAYING;
    m_streaming = m_filling = true;
    m_bufferedSent = false;
    m_lastPacket = m_lastReport = m_lastLog = GetTickCount();
    m_logBytes = m_receiver.Bytes();
}

void MediaPlayer::DoWind(int direction)
{
    static const long RATES[] = { 8000, 16000, 32000 };
    static const int COUNT = sizeof(RATES) / sizeof(RATES[0]);
    int i = 0;

    if (direction == 0) {
        if (!m_winding) return;
        m_winding = false;
        DoStart(-1, 1000);
        m_bufferedSent = true;              // Media Center has not asked for this start
        return;
    }
    if (m_state != STATE_PLAYING && m_state != STATE_SCANNING) return;
    if (m_state == STATE_SCANNING && (m_rate > 0) == (direction > 0))
        while (i < COUNT - 1 && RATES[i] <= (m_rate > 0 ? m_rate : -m_rate)) i++;
    m_winding = true;
    DoScan(m_position, direction > 0 ? RATES[i] : -RATES[i]);
}

// Fast forward and rewind: PCM comes only at normal speed. So the PC pauses, and the
// position moves by the clock until the next Start.
void MediaPlayer::DoScan(unsigned long ms, long rate)
{
    RtspMessage answer;

    if (m_state == STATE_PLAYING) LogPlaying("scanning");
    m_streaming = false;
    m_sink->Reset();
    if (m_serverPlays) Request("PAUSE", m_url, string(LANGUAGE) + COMMON, &answer, ANSWER_MS);
    m_serverPlays = false;
    m_state = STATE_SCANNING;
    m_rate = rate;
    m_scanFrom = m_position = ms;
    m_scanSince = GetTickCount();
    Log("scanning from %lu ms, %ld times the speed", ms, rate / 1000);
    // Media Center can answer this event with Start at normal speed
    if (!m_winding) m_host->OnPlayerEvent(PLAYER_BUFFERED);
}

void MediaPlayer::Scan()
{
    __int64 at = m_scanFrom + (__int64)(GetTickCount() - m_scanSince) * m_rate / 1000;

    if (at < 0) at = 0;
    if (m_duration != 0 && at > (__int64)m_duration) at = m_duration;
    m_position = (unsigned long)at;
    if (at == 0 && m_rate < 0 && m_winding) {
        DoWind(0);
        return;
    }
    // At the start Media Center takes this event as the sign to play again
    if ((at == 0 && m_rate < 0) || (m_duration != 0 && at == (__int64)m_duration && m_rate > 0)) {
        m_state = STATE_ENDED;
        m_winding = false;
        m_host->OnPlayerEvent(PLAYER_ENDED);
    }
}

// Only whole numbers here: on the device a floating-point constant that the compiler
// kept in d8 did not survive the calls to the sound device (docs/plan.md)
unsigned long MediaPlayer::Ms(unsigned long frames) const
{
    unsigned long clock = m_stream.clock;

    return frames / clock * 1000 + frames % clock * 1000 / clock;
}

unsigned long MediaPlayer::QueuedMs() const
{
    unsigned long played = m_sink->PlayedFrames();

    return m_framesIn <= played ? 0 : Ms(m_framesIn - played);
}

// Appends the samples of a packet; silence in place of lost ones
void MediaPlayer::Take(RtpPacket *packet)
{
    size_t size = packet->payload.size() / m_frameBytes * m_frameBytes, skip = 0, i, at;
    long gap;

    if (!m_timeKnown) {
        m_firstTime = packet->time;
        m_timeKnown = true;
    }
    gap = (long)(packet->time - (m_firstTime + m_framesIn));
    if (gap > MAX_GAP_FRAMES || gap < -MAX_GAP_FRAMES) {
        Log("time jumps by %ld frames", gap);
        m_firstTime += gap;
    } else if (gap > 0) {
        m_pcm.append(gap * m_frameBytes, '\0');
        m_framesIn += gap;
    } else if (gap < 0) {
        skip = -gap * m_frameBytes;
        if (skip >= size) return;
    }
    // L16 is big-endian (RFC 3551)
    at = m_pcm.size();
    m_pcm.append(packet->payload, skip, size - skip);
    for (i = at; i + 1 < m_pcm.size(); i += 2) {
        char c = m_pcm[i];
        m_pcm[i] = m_pcm[i + 1];
        m_pcm[i + 1] = c;
    }
    m_framesIn += (unsigned long)((size - skip) / m_frameBytes);
}

// From the packets to the sound device
void MediaPlayer::Feed()
{
    DWORD now = GetTickCount();
    RtpPacket packet;
    size_t block = m_sink->BlockBytes(), size, pos = 0;
    unsigned long queued, missing;

    if (m_state != STATE_PLAYING) return;
    for (;;) {
        while (m_receiver.Next(&packet)) Take(&packet);
        missing = m_receiver.MissingMs(now);
        if (missing <= GIVE_UP_LOW_MS || (missing <= GIVE_UP_MS && (m_filling || QueuedMs() >= LOW_MS))) break;
        m_receiver.SkipMissing();
    }
    if (!m_all && m_haveEnd && (m_receiver.Reached(m_endSequence) || now - m_endSince > 1000)) m_all = true;
    if (!m_all && now - m_lastPacket > SILENCE_MS) {
        // Without word from the PC: close to the end it is the end
        if (m_duration == 0 || m_baseMs + Ms(m_framesIn) + 2000 < m_duration) {
            Fail("no more data from the PC");
            return;
        }
        Log("no more data, taken as the end");
        m_all = true;
    }

    while (m_pcm.size() - pos >= block || (m_all && m_pcm.size() > pos)) {
        size = m_pcm.size() - pos < block ? m_pcm.size() - pos : block;
        if (!m_sink->Write(m_pcm.data() + pos, size)) break;
        pos += size;
        m_framesOut += (unsigned long)(size / m_frameBytes);
    }
    m_pcm.erase(0, pos);

    queued = QueuedMs();
    if (m_filling && (queued >= m_fillMs || m_all)) {
        m_filling = false;
        m_sink->Pause(false);
        if (!m_bufferedSent) {
            m_bufferedSent = true;
            m_host->OnPlayerEvent(PLAYER_BUFFERED);
        }
    } else if (!m_filling && !m_all && m_sink->Empty()) {
        m_interruptions++;
        Log("the sound has run out: %lu packets received, %lu lost", m_receiver.Received(), m_receiver.Lost());
        m_sink->Pause(true);
        m_filling = true;
        m_fillMs = FILL_MS;
    }
    m_position = m_baseMs + Ms(m_sink->PlayedFrames());
    if (m_all && m_pcm.empty() && !m_filling && m_sink->Empty()) {
        LogPlaying("played to the end");
        if (m_duration != 0) m_position = m_duration;
        m_state = STATE_ENDED;
        m_streaming = false;
        m_host->OnPlayerEvent(PLAYER_ENDED);
    }
}

void MediaPlayer::Feedback()
{
    DWORD now = GetTickCount();
    string data = m_receiver.Requests(m_sender, m_source, now);

    if (data.empty()) {
        if (now - m_lastReport < REPORT_MS) return;
        data = m_receiver.Report(m_sender, m_source);
    }
    m_lastReport = now;
    sendto(m_rtcp, data.data(), (int)data.size(), 0, (sockaddr *)&m_feedbackTo, sizeof(m_feedbackTo));
}

void MediaPlayer::LogPlaying(const char *what)
{
    DWORD now = GetTickCount(), took = now - m_lastLog;
    unsigned long came = Ms((unsigned long)((m_receiver.Bytes() - m_logBytes) / m_frameBytes));

    Log("%s: at %lu ms, %lu ms waiting; the PC sent %lu %% of real time; %lu packets, %lu came again, %lu lost; "
        "interrupted %lu times", what, m_position, QueuedMs(),
        took != 0 ? came * 100 / took : 0, m_receiver.Received(),
        m_receiver.Recovered(), m_receiver.Lost(), m_interruptions);
    m_lastLog = now;
    m_logBytes = m_receiver.Bytes();
}
