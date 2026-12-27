/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// httprelay.cpp - see httprelay.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#define _CRT_SECURE_NO_WARNINGS
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include "httprelay.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using std::string;

#ifdef _MSC_VER
#pragma warning(disable: 4127)              // constant condition in FD_SET
#endif

#define SLICE_MS        50                  // Close waits about this long
#define CONNECT_MS      6000
#define ANSWER_MS       6000
#define REQUEST_MS      5000                // for the local request
#define SILENCE_MS      15000               // then the server is asked again for the rest
#define RETRIES         3                   // without any data in between
#define MAX_HEAD        16384
#define LOOK_BYTES      4096
#define MAX_AVI         (16 << 20)          // CE's reader wants the index at the end and reads everything before it
#define BLOCK           32768
#define MAX_CLIENTS     8
#define LOG_REQUESTS    40                  // the others are only logged if something goes wrong

#define NO_END          ((unsigned __int64)-1)

//------------------------------------------------------------------------------
// Kinds of files

static bool At(const unsigned char *data, size_t size, size_t offset, const char *text, size_t length)
{
    return size >= offset + length && memcmp(data + offset, text, length) == 0;
}

const HttpFileKind *HttpRecognize(const unsigned char *d, size_t size)
{
    static const HttpFileKind M4A = { ".m4a", "audio/mp4", true }, M4V = { ".m4v", "video/mp4", true },
        MP4 = { ".mp4", "video/mp4", true }, MP3 = { ".mp3", "audio/mpeg", true },
        ASF = { ".wmv", "video/x-ms-wmv", true }, WAV = { ".wav", "audio/wav", true },
        AVI = { ".avi", "video/avi", true }, MPG = { ".mpg", "video/mpeg", true },
        TS = { ".ts", "video/mpeg", false }, AAC = { ".aac", "audio/aac", false },
        MKV = { ".mkv", "video/x-matroska", false }, FLAC = { ".flac", "audio/flac", false },
        OGG = { ".ogg", "application/ogg", false }, WTV = { ".wtv", "video/x-ms-wtv", false };

    if (At(d, size, 4, "ftyp", 4)) {
        if (At(d, size, 8, "M4A ", 4) || At(d, size, 8, "M4B ", 4)) return &M4A;
        return At(d, size, 8, "M4V", 3) ? &M4V : &MP4;
    }
    if (At(d, size, 0, "\x30\x26\xB2\x75\x8E\x66\xCF\x11", 8)) return &ASF;
    if (At(d, size, 0, "\xB7\xD8\x00\x20\x37\x49\xDA\x11", 8)) return &WTV;
    if (At(d, size, 0, "RIFF", 4) && At(d, size, 8, "WAVE", 4)) return &WAV;
    if (At(d, size, 0, "RIFF", 4) && At(d, size, 8, "AVI ", 4)) return &AVI;
    if (At(d, size, 0, "\x00\x00\x01\xBA", 4)) return &MPG;
    if (At(d, size, 0, "\x1A\x45\xDF\xA3", 4)) return &MKV;
    if (At(d, size, 0, "fLaC", 4)) return &FLAC;
    if (At(d, size, 0, "OggS", 4)) return &OGG;
    if (At(d, size, 0, "ID3", 3)) return &MP3;
    if (size >= 2 && d[0] == 0xFF && (d[1] & 0xF6) == 0xF0) return &AAC;        // layer 0: ADTS
    if (size >= 2 && d[0] == 0xFF && (d[1] & 0xE0) == 0xE0 && (d[1] & 0x18) != 0x08) return &MP3;
    if ((size > 188 && d[0] == 0x47 && d[188] == 0x47) || (size > 196 && d[4] == 0x47 && d[196] == 0x47)) return &TS;
    return NULL;
}

//------------------------------------------------------------------------------
// Text

static unsigned __int64 ToNumber(const char *p, const char **end)
{
    unsigned __int64 v = 0;

    while (*p == ' ') p++;
    while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
    if (end != NULL) *end = p;
    return v;
}

// printf's 64-bit format differs between the compilers' libraries
static string Text(unsigned __int64 v)
{
    char text[24];
    int i = sizeof(text);

    do text[--i] = (char)('0' + (int)(v % 10)); while ((v /= 10) != 0);
    return string(text + i, sizeof(text) - i);
}

// The value of a header line; false if it is not there
static bool Header(const string &head, const char *name, string *value)
{
    size_t length = strlen(name), pos = head.find("\r\n"), end;

    while (pos != string::npos && pos + 2 < head.size()) {
        pos += 2;
        end = head.find("\r\n", pos);
        if (end == string::npos) end = head.size();
        if (end - pos > length && head[pos + length] == ':' && _strnicmp(head.c_str() + pos, name, length) == 0) {
            pos += length + 1;
            while (pos < end && head[pos] == ' ') pos++;
            *value = head.substr(pos, end - pos);
            return true;
        }
        pos = end;
    }
    return false;
}

static string FirstLine(const string &head)
{
    return head.substr(0, head.find("\r\n")).substr(0, 100);
}

//------------------------------------------------------------------------------
// Sockets: none of them blocks, so that Cancel works everywhere

static int Wait(SOCKET s, bool write, long ms)
{
    fd_set set, errors;
    timeval time;

    FD_ZERO(&set);
    FD_ZERO(&errors);
    FD_SET(s, &set);
    FD_SET(s, &errors);
    time.tv_sec = 0;
    time.tv_usec = ms * 1000;
    return select((int)s + 1, write ? NULL : &set, write ? &set : NULL, &errors, &time);
}

static void Unblock(SOCKET s)
{
    unsigned long nonBlocking = 1;

    ioctlsocket(s, FIONBIO, &nonBlocking);
}

static void CloseSocket(SOCKET *s)
{
    if (*s != INVALID_SOCKET) closesocket(*s);
    *s = INVALID_SOCKET;
}

// Waits as long as it takes: a paused player takes nothing
bool HttpRelay::Send(SOCKET s, const char *data, size_t size)
{
    int n;

    while (size > 0 && !m_end) {
        n = send(s, data, (int)size, 0);
        if (n > 0) {
            data += n;
            size -= n;
        } else if (WSAGetLastError() != WSAEWOULDBLOCK) return false;
        else Wait(s, true, SLICE_MS);
    }
    return size == 0;
}

// 0: the other side has ended the connection; -1: error, silence or Cancel
int HttpRelay::Receive(SOCKET s, char *buffer, int size, DWORD timeout)
{
    DWORD start = GetTickCount();
    int n;

    while (!m_end) {
        n = recv(s, buffer, size, 0);
        if (n >= 0) return n;
        if (WSAGetLastError() != WSAEWOULDBLOCK || GetTickCount() - start > timeout) return -1;
        Wait(s, false, SLICE_MS);
    }
    return -1;
}

SOCKET HttpRelay::Connect()
{
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    DWORD start = GetTickCount();
    int error = 0, size = sizeof(error);

    if (s == INVALID_SOCKET) return s;
    Unblock(s);
    if (connect(s, (sockaddr *)&m_address, sizeof(m_address)) == 0) return s;
    while (!m_end && WSAGetLastError() == WSAEWOULDBLOCK && GetTickCount() - start < CONNECT_MS) {
        if (Wait(s, true, SLICE_MS) <= 0) {
            WSASetLastError(WSAEWOULDBLOCK);
            continue;
        }
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&error, &size) == 0 && error == 0 && Wait(s, true, 0) > 0) {
            sockaddr_in peer;
            size = sizeof(peer);
            if (getpeername(s, (sockaddr *)&peer, &size) == 0) return s;
        }
        break;
    }
    closesocket(s);
    return INVALID_SOCKET;
}

//------------------------------------------------------------------------------
// The server

// Asks for the bytes from .. to (NO_END: all the rest) and reads the head of the
// answer. The other transfer mode is tried if the server wants that.
SOCKET HttpRelay::Ask(unsigned __int64 from, unsigned __int64 to, Answer *answer)
{
    char buffer[4096];
    string in;
    size_t end = string::npos;
    SOCKET s;
    int n, tries;
    bool interactive = m_interactive;

    for (tries = 0; tries < 2 && !m_end; tries++) {
        answer->connected = false;
        answer->status = 0;
        answer->head.erase();
        answer->body.erase();
        in.erase();
        s = Connect();
        if (s == INVALID_SOCKET) return s;
        answer->connected = true;
        in = "GET " + m_path + " HTTP/1.1\r\nHost: " + m_server + "\r\nAccept: */*\r\nRange: bytes=" + Text(from) + "-" +
            (to == NO_END ? string() : Text(to)) + "\r\ntransferMode.dlna.org: " +
            (interactive ? "Interactive" : "Streaming") +
            "\r\nUser-Agent: MCExtender/1.50.X.090522.00\r\nConnection: close\r\n\r\n";
        if (Send(s, in.data(), in.size())) {
            in.erase();
            while ((end = in.find("\r\n\r\n")) == string::npos && in.size() < MAX_HEAD) {
                n = Receive(s, buffer, sizeof(buffer), ANSWER_MS);
                if (n <= 0) break;
                in.append(buffer, n);
            }
        }
        if (end == string::npos) break;
        answer->head = in.substr(0, end + 2);
        answer->body = in.substr(end + 4);
        n = (int)answer->head.find(' ');
        answer->status = n > 0 ? atoi(answer->head.c_str() + n) : 0;
        if (answer->status != 406) {
            m_interactive = interactive;
            return s;
        }
        closesocket(s);
        interactive = !interactive;
        s = INVALID_SOCKET;
    }
    CloseSocket(&s);
    return s;
}

// Size and kind of the file
bool HttpRelay::Look()
{
    Answer answer;
    SOCKET s = Ask(0, LOOK_BYTES - 1, &answer);
    string value;
    char buffer[LOOK_BYTES], text[160];
    const unsigned char *d;
    size_t slash, pos, size;
    int n, i;
    bool partial = answer.status == 206;

    if (s == INVALID_SOCKET) {
        if (!m_end && answer.status != 0) Log("ERROR %.100s", FirstLine(answer.head).c_str());
        else if (!m_end) Log(answer.connected ? "ERROR no answer: %.80s has closed the connection, or is silent" :
            "ERROR no connection to %.80s", m_server.c_str());
        return false;
    }
    if (partial && Header(answer.head, "Content-Range", &value) && (slash = value.find('/')) != string::npos)
        m_size = ToNumber(value.c_str() + slash + 1, NULL);
    else if (answer.status == 200 && Header(answer.head, "Content-Length", &value)) m_size = ToNumber(value.c_str(), NULL);
    while (answer.body.size() < LOOK_BYTES && answer.body.size() < m_size) {
        n = Receive(s, buffer, sizeof(buffer), ANSWER_MS);
        if (n <= 0) break;
        answer.body.append(buffer, n);
    }
    closesocket(s);
    if (m_size == 0) {
        Log("ERROR %.100s, without a size", FirstLine(answer.head).c_str());
        return false;
    }
    d = (const unsigned char *)answer.body.data();
    size = answer.body.size();
    m_kind = HttpRecognize(d, size);
    Log("*** file of %s bytes, %s, %s%s", Text(m_size).c_str(), m_kind == NULL ? "unknown kind" : m_kind->type,
        m_interactive ? "interactive" : "streaming", partial ? "" : ", the server sends no parts");
    if (m_kind == NULL) {
        n = sprintf(text, "it starts with");
        for (i = 0; i < 32 && i < (int)size; i++) n += sprintf(text + n, " %02x", d[i]);
        Log("%s", text);
    } else if (At(d, size, 4, "ftyp", 4)) {
        // The first of the two boxes decides whether a player has to jump
        for (pos = 0; pos + 8 <= size; pos += n) {
            if (memcmp(d + pos + 4, "moov", 4) == 0) break;
            if (memcmp(d + pos + 4, "mdat", 4) == 0) {
                Log("the index is at the end of the file");
                break;
            }
            n = d[pos] != 0 ? -1 : d[pos + 1] << 16 | d[pos + 2] << 8 | d[pos + 3];
            if (n < 8) break;
        }
    }
    if (m_kind != NULL && !m_kind->usable) Log("Windows CE has no reader for this");
    if (m_kind != NULL && strcmp(m_kind->extension, ".avi") == 0 && m_size > MAX_AVI) {
        Log("too large for an AVI file: Windows CE would read all of it first");
        return false;
    }
    return m_kind != NULL && m_kind->usable;
}

//------------------------------------------------------------------------------
// Open and Close

HttpRelay::HttpRelay()
    : m_host(NULL), m_kind(NULL), m_size(0), m_started(false), m_interactive(true), m_end(false), m_requests(0),
      m_listen(INVALID_SOCKET), m_thread(NULL)
{
    memset(&m_address, 0, sizeof(m_address));
}

HttpRelay::~HttpRelay()
{
    Close();
}

void HttpRelay::Log(const char *format, ...)
{
    char text[320];
    va_list args;

    va_start(args, format);
    _vsnprintf(text, sizeof(text) - 1, format, args);
    va_end(args);
    text[sizeof(text) - 1] = 0;
    m_host->OnRelayLog(text);
}

bool HttpRelay::Open(const string &url, HttpRelayHost *host)
{
    WSADATA wsa;
    hostent *entry;
    size_t slash, colon;
    string name;
    int port = 80;

    m_host = host;
    m_local.erase();
    m_kind = NULL;
    m_size = 0;
    m_requests = 0;
    m_interactive = true;
    if (m_end || WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    m_started = true;
    if (url.compare(0, 7, "http://") != 0 || (slash = url.find('/', 7)) == string::npos) {
        Log("ERROR not an HTTP URL");
        return false;
    }
    m_server.assign(url, 7, slash - 7);
    m_path.assign(url, slash, string::npos);
    name = m_server;
    if ((colon = name.find(':')) != string::npos) {
        port = atoi(name.c_str() + colon + 1);
        name.erase(colon);
    }
    m_address.sin_family = AF_INET;
    m_address.sin_port = htons((unsigned short)port);
    m_address.sin_addr.s_addr = inet_addr(name.c_str());
    if (m_address.sin_addr.s_addr == INADDR_NONE) {
        entry = gethostbyname(name.c_str());
        if (entry == NULL || entry->h_addrtype != AF_INET) {
            Log("ERROR the host name in the URL is unknown");
            return false;
        }
        memcpy(&m_address.sin_addr, entry->h_addr_list[0], 4);
    }
    return Look() && Listener();
}

bool HttpRelay::Listener()
{
    sockaddr_in a;
    int size = sizeof(a);
    char text[64];

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);     // nobody else can use it
    m_listen = socket(AF_INET, SOCK_STREAM, 0);
    if (m_listen != INVALID_SOCKET && bind(m_listen, (sockaddr *)&a, sizeof(a)) == 0 && listen(m_listen, 5) == 0 &&
        getsockname(m_listen, (sockaddr *)&a, &size) == 0) {
        Unblock(m_listen);
        sprintf(text, "http://127.0.0.1:%d/medium", (int)ntohs(a.sin_port));
        m_local = string(text) + m_kind->extension;
        m_thread = CreateThread(NULL, 0, ListenProc, this, 0, NULL);
        // CE's streaming filter asks for data in a loop without a pause, above normal priority. With
        // one processor nobody else gets a turn until we answer (Pi 1: the whole system stood still)
        if (m_thread != NULL) SetThreadPriority(m_thread, THREAD_PRIORITY_HIGHEST);
    }
    if (m_thread != NULL) return true;
    Log("ERROR no local port (%d)", WSAGetLastError());
    CloseSocket(&m_listen);
    return false;
}

void HttpRelay::Close()
{
    m_end = true;
    if (m_thread != NULL) {
        WaitForSingleObject(m_thread, INFINITE);
        CloseHandle(m_thread);
        m_thread = NULL;
    }
    if (m_started) WSACleanup();
    m_started = false;
    m_end = false;
}

//------------------------------------------------------------------------------
// The player's connections

DWORD WINAPI HttpRelay::ListenProc(LPVOID param)
{
    ((HttpRelay *)param)->Listen();
    return 0;
}

DWORD WINAPI HttpRelay::ClientProc(LPVOID param)
{
    Client *client = (Client *)param;

    client->relay->Serve(client->s);
    closesocket(client->s);
    client->done = true;
    return 0;
}

void HttpRelay::Listen()
{
    SOCKET s;
    Client *client;
    size_t i;

    for (;;) {
        if (m_end) CloseSocket(&m_listen);          // no new connections while the old ones end
        for (i = 0; i < m_clients.size(); ) {
            client = m_clients[i];
            if (!client->done && !m_end) {
                i++;
                continue;
            }
            WaitForSingleObject(client->thread, INFINITE);
            CloseHandle(client->thread);
            delete client;
            m_clients.erase(m_clients.begin() + i);
        }
        if (m_listen == INVALID_SOCKET) return;
        if (m_clients.size() >= MAX_CLIENTS) {
            Sleep(SLICE_MS);
            continue;
        }
        if (Wait(m_listen, false, SLICE_MS) <= 0) continue;
        s = accept(m_listen, NULL, NULL);
        if (s == INVALID_SOCKET) continue;
        Unblock(s);
        client = new Client;
        client->relay = this;
        client->s = s;
        client->done = false;
        client->thread = CreateThread(NULL, 0, ClientProc, client, CREATE_SUSPENDED, NULL);
        if (client->thread != NULL) SetThreadPriority(client->thread, THREAD_PRIORITY_HIGHEST);
        if (client->thread == NULL) {
            closesocket(s);
            delete client;
            continue;
        }
        m_clients.push_back(client);
        ResumeThread(client->thread);
    }
}

// Range: bytes=a-b, bytes=a- or bytes=-n. False: outside of the file.
static bool ParseRange(const string &value, unsigned __int64 size, unsigned __int64 *from, unsigned __int64 *to)
{
    const char *p = value.c_str() + 6, *end;

    if (*p == '-') {
        unsigned __int64 last = ToNumber(p + 1, NULL);
        if (last == 0) return false;
        *from = last < size ? size - last : 0;
        return true;
    }
    *from = ToNumber(p, &end);
    if (*end == '-' && end[1] >= '0' && end[1] <= '9') {
        *to = ToNumber(end + 1, NULL);
        if (*to >= size) *to = size - 1;
    }
    return *from < size && *from <= *to;
}

void HttpRelay::Serve(SOCKET s)
{
    std::vector<char> buffer(BLOCK);
    string in, range, head;
    unsigned __int64 from = 0, to = m_size - 1, at, sent;
    Answer answer;
    SOCKET server;
    DWORD start = GetTickCount();
    long number = InterlockedIncrement(&m_requests);
    int n, failures = 0;
    bool part, get, ok = true;

    while (in.find("\r\n\r\n") == string::npos && in.size() < MAX_HEAD) {
        n = Receive(s, &buffer[0], BLOCK, REQUEST_MS);
        if (n <= 0) return;
        in.append(&buffer[0], n);
    }
    get = in.compare(0, 4, "GET ") == 0;
    part = Header(in, "Range", &range) && _strnicmp(range.c_str(), "bytes=", 6) == 0;
    if (part) ok = ParseRange(range, m_size, &from, &to);
    if (number <= LOG_REQUESTS) Log("request %ld: %.60s%s%.60s", number, FirstLine(in).c_str(), part ? ", " : "", part ? range.c_str() : "");
    if (!get && in.compare(0, 5, "HEAD ") != 0) {
        head = "HTTP/1.1 501 Not Implemented\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        Send(s, head.data(), head.size());
        return;
    }
    if (!ok) head = "HTTP/1.1 416 Requested Range Not Satisfiable\r\nContent-Range: bytes */" + Text(m_size) +
        "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    else head = string(part ? "HTTP/1.1 206 Partial Content" : "HTTP/1.1 200 OK") + "\r\nContent-Type: " + m_kind->type +
        "\r\nContent-Length: " + Text(to - from + 1) + "\r\nAccept-Ranges: bytes\r\n" +
        (part ? "Content-Range: bytes " + Text(from) + "-" + Text(to) + "/" + Text(m_size) + "\r\n" : string()) +
        "Cache-Control: no-store\r\nConnection: close\r\n\r\n";
    if (!Send(s, head.data(), head.size()) || !ok || !get) return;

    // The server may end the connection during a long pause: then ask for the rest
    for (at = from; ok && at <= to && !m_end; ) {
        sent = at;
        server = Ask(at, to == m_size - 1 ? NO_END : to, &answer);
        if (server != INVALID_SOCKET && (answer.status == 206 || (answer.status == 200 && at == 0))) {
            size_t size = answer.body.size();
            const char *data = answer.body.data();
            for (;;) {
                if (size > to - at + 1) size = (size_t)(to - at + 1);
                ok = Send(s, data, size);
                at += size;
                if (!ok || at > to) break;
                n = Receive(server, &buffer[0], BLOCK, SILENCE_MS);
                if (n <= 0) break;
                size = n;
                data = &buffer[0];
            }
        } else if (!m_end) Log("ERROR request %ld: %.100s", number,
            answer.status == 0 ? "no answer from the server" : FirstLine(answer.head).c_str());
        CloseSocket(&server);
        if (at != sent) failures = 0;
        else if (++failures >= RETRIES) break;
        if (ok && at <= to && !m_end) Log("request %ld: broken off at byte %s, asking for the rest", number, Text(at).c_str());
    }
    if (at > to) shutdown(s, 1);
    if (number <= LOG_REQUESTS || (!m_end && ok && at <= to)) Log("request %ld: %s of %s bytes in %lu ms%s", number, Text(at - from).c_str(), Text(to - from + 1).c_str(),
        GetTickCount() - start, at > to ? "" : m_end ? ", closed" : !ok ? ", the player has ended it" : ", ERROR given up");
}
