/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// mediaprobe.cpp - what the PC offers for a medium, see mediaprobe.h
//
#define _CRT_SECURE_NO_DEPRECATE
#define _CRT_SECURE_NO_WARNINGS
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include <winsock2.h>
#include "mediaprobe.h"
#include <stdio.h>
#include <string.h>

using std::string;

#ifdef _MSC_VER
#pragma warning(disable: 4127)              // constant condition in FD_SET
#endif

#define GIVE_UP_MS      6000
#define SLICE_MS        100                 // Stop waits this long
#define LINE_SIZE       400                 // longer lines are logged in pieces

// What the extender in the M0 capture sent (docs/protocol.md)
static const char HEADERS[] =
    "Accept: application/sdp\r\n"
    "Accept-Language: en-us, *;q=0.1\r\n"
    "Supported: com.microsoft.wm.srvppair, com.microsoft.wm.sswitch, com.microsoft.wm.eosmsg, "
        "com.microsoft.wm.predstrm, com.microsoft.wm.fastcache, com.microsoft.wm.locid, com.microsoft.wm.rtp.asf, "
        "dlna.announce, dlna.rtx, dlna.rtx-dup, com.microsoft.wm.startupprofile\r\n"
    "User-Agent: MCExtender/1.50.X.090522.00\r\n";

MediaProbe::MediaProbe()
    : m_host(NULL), m_thread(NULL), m_end(false), m_start(0)
{
}

bool MediaProbe::Start(const string &url, MediaProbeHost *host)
{
    Stop();
    m_url.assign(url.data(), url.size());
    m_host = host;
    m_end = false;
    m_start = GetTickCount();
    m_thread = CreateThread(NULL, 0, ThreadProc, this, 0, NULL);
    return m_thread != NULL;
}

void MediaProbe::Stop()
{
    if (m_thread == NULL) return;
    m_end = true;
    WaitForSingleObject(m_thread, INFINITE);
    CloseHandle(m_thread);
    m_thread = NULL;
}

DWORD WINAPI MediaProbe::ThreadProc(LPVOID param)
{
    ((MediaProbe *)param)->Run();
    return 0;
}

bool MediaProbe::Left() const
{
    return !m_end && GetTickCount() - m_start < GIVE_UP_MS;
}

// Waits until the socket can be read or written
static int Wait(SOCKET s, bool write)
{
    fd_set set, errors;
    timeval time;

    FD_ZERO(&set);
    FD_ZERO(&errors);
    FD_SET(s, &set);
    FD_SET(s, &errors);
    time.tv_sec = 0;
    time.tv_usec = SLICE_MS * 1000;
    if (select((int)s + 1, write ? NULL : &set, write ? &set : NULL, &errors, &time) < 0) return -1;
    if (FD_ISSET(s, &errors)) return -1;
    return FD_ISSET(s, &set) ? 1 : 0;
}

// No second try after "500 Internal Server Error": the PC does not offer the file
// in this form, and Media Center has another URL when this one is refused.
bool MediaProbe::Ask(const string &server, int port)
{
    sockaddr_in a;
    hostent *entry;
    SOCKET s;
    unsigned long nonBlocking = 1;
    string request, in;
    RtspMessage answer;
    char buffer[4096], text[128];
    size_t sent, used;
    int n, ready = 0;
    bool done = false;

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = inet_addr(server.c_str());
    if (a.sin_addr.s_addr == INADDR_NONE) {
        entry = gethostbyname(server.c_str());
        if (entry == NULL || entry->h_addrtype != AF_INET) {
            m_host->OnProbeLog("ERROR the host name in the URL is unknown");
            return false;
        }
        memcpy(&a.sin_addr, entry->h_addr_list[0], 4);
    }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return false;
    ioctlsocket(s, FIONBIO, &nonBlocking);
    if (connect(s, (sockaddr *)&a, sizeof(a)) == 0) ready = 1;
    while (ready == 0 && Left()) ready = Wait(s, true);
    if (ready != 1) {
        sprintf(text, "ERROR no connection to port %d", port);
        if (!m_end) m_host->OnProbeLog(text);
        closesocket(s);
        return false;
    }
    if (Left()) do {
        request = RtspRequest("DESCRIBE", m_url, 1, "", HEADERS);
        for (sent = 0; sent < request.size() && Left(); ) {
            n = send(s, request.data() + sent, (int)(request.size() - sent), 0);
            if (n > 0) sent += n;
            else if (WSAGetLastError() != WSAEWOULDBLOCK || Wait(s, true) < 0) break;
        }
        if (sent < request.size()) break;
        for (used = 0; used == 0 && Left(); ) {
            n = Wait(s, false);
            if (n < 0) break;
            if (n == 0) continue;
            n = recv(s, buffer, sizeof(buffer), 0);
            if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) continue;
            if (n <= 0) break;
            in.append(buffer, n);
            used = RtspParse(in.data(), in.size(), &answer);
        }
        if (used == 0 || used == RTSP_BAD) {
            if (!m_end) m_host->OnProbeLog(used == 0 ? "ERROR no complete answer" : "ERROR the answer is not RTSP");
            break;
        }
        LogAnswer(answer);
        done = true;
    } while (0);
    closesocket(s);
    return done && answer.status == 200;
}

void MediaProbe::LogAnswer(const RtspMessage &m)
{
    SdpDescription d;
    size_t i, pos, next;
    string line;
    char text[96];

    sprintf(text, "answer after %lu ms: ", GetTickCount() - m_start);
    m_host->OnProbeLog(text + m.firstLine);
    if (SdpParse(m.body, &d)) {
        sprintf(text, "*** %u streams, %.1f s", (unsigned)d.streams.size(), d.seconds);
        m_host->OnProbeLog(text);
        for (i = 0; i < d.streams.size(); i++) m_host->OnProbeLog("*** " + SdpSummary(d.streams[i]));
    }
    for (i = 0; i < m.headers.size(); i++) m_host->OnProbeLog("  " + m.headers[i].first + ": " + m.headers[i].second);
    for (pos = 0; pos < m.body.size(); pos = next) {
        next = m.body.find('\n', pos);
        next = next == string::npos ? m.body.size() : next + 1;
        line = m.body.substr(pos, next - pos);
        while (!line.empty() && (line[line.size() - 1] == '\r' || line[line.size() - 1] == '\n')) line.erase(line.size() - 1);
        if (line.compare(0, 2, "s=") == 0) line = "s=(title)";
        for (i = 0; i < line.size(); i += LINE_SIZE) m_host->OnProbeLog((i == 0 ? "  " : "  ... ") + line.substr(i, LINE_SIZE));
    }
}

void MediaProbe::Run()
{
    string server;
    int port;
    bool described = false;
    WSADATA wsa;

    if (!RtspParseUrl(m_url, &server, &port)) m_host->OnProbeLog("not an RTSP URL");
    else if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) m_host->OnProbeLog("ERROR no Winsock");
    else {
        described = Ask(server, port);
        WSACleanup();
    }
    if (!m_end) m_host->OnProbeDone(described);
}
