/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_httprelay.cpp - the relay between Media Center's HTTP server and a player
//
#define _CRT_SECURE_NO_WARNINGS
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include "../platform/shared/httprelay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using std::string;

#define SIZE 3000000

static int s_failed;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

#pragma warning(disable: 4127)

class Host : public HttpRelayHost
{
public:
    Host() { InitializeCriticalSection(&m_lock); }
    ~Host() { DeleteCriticalSection(&m_lock); }
    void OnRelayLog(const string &text)
    {
        EnterCriticalSection(&m_lock);
        m_log += text + "\n";
        LeaveCriticalSection(&m_lock);
    }
    bool Has(const char *text)
    {
        bool has;
        EnterCriticalSection(&m_lock);
        has = m_log.find(text) != string::npos;
        LeaveCriticalSection(&m_lock);
        return has;
    }

private:
    CRITICAL_SECTION m_lock;
    string m_log;
};

static SOCKET Listener(int *port)
{
    sockaddr_in a;
    int size = sizeof(a);
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = inet_addr("127.0.0.1");
    bind(s, (sockaddr *)&a, sizeof(a));
    listen(s, 10);
    getsockname(s, (sockaddr *)&a, &size);
    *port = ntohs(a.sin_port);
    return s;
}

// Behaves like the PC's server: one connection per request, parts of files, and
// 406 for the wrong transfer mode
struct Server
{
    string file, mode, path;
    bool gone;                              // 404
    long breakAfter;                        // ends each connection after so many bytes; 0 = never
    SOCKET listener;
    int port, requests, wrong;
    HANDLE thread;

    Server(const string &f, const char *m) : file(f), mode(m), gone(false), breakAfter(0), requests(0), wrong(0)
    {
        listener = Listener(&port);
        thread = CreateThread(NULL, 0, Proc, this, 0, NULL);
    }
    ~Server()
    {
        closesocket(listener);
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    string Url() const
    {
        char text[80];
        sprintf(text, "http://127.0.0.1:%d/McxDMS/Mcx1-PC/?mediaid=1", port);
        return text;
    }
    static DWORD WINAPI Proc(LPVOID param) { ((Server *)param)->Run(); return 0; }
    void Run()
    {
        SOCKET s;
        while ((s = accept(listener, NULL, NULL)) != INVALID_SOCKET) {
            One(s);
            closesocket(s);
        }
    }
    void One(SOCKET s)
    {
        char buffer[4096], text[300];
        string in;
        long from = 0, to = (long)file.size() - 1, size;
        size_t pos;
        int n;

        while (in.find("\r\n\r\n") == string::npos) {
            n = recv(s, buffer, sizeof(buffer), 0);
            if (n <= 0) return;
            in.append(buffer, n);
        }
        requests++;
        if (in.compare(0, 41, "GET /McxDMS/Mcx1-PC/?mediaid=1 HTTP/1.1\r\n") != 0) wrong++;
        if (gone) {
            strcpy(text, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
            send(s, text, (int)strlen(text), 0);
            return;
        }
        if (in.find("transferMode.dlna.org: " + mode) == string::npos) {
            strcpy(text, "HTTP/1.1 406 Not Acceptable\r\nContent-Length: 0\r\n\r\n");
            send(s, text, (int)strlen(text), 0);
            return;
        }
        pos = in.find("Range: bytes=");
        if (pos == string::npos) wrong++;
        else {
            from = atol(in.c_str() + pos + 13);
            pos = in.find('-', pos);
            if (in[pos + 1] != '\r') to = atol(in.c_str() + pos + 1);
            if (to >= (long)file.size()) to = (long)file.size() - 1;
        }
        size = to - from + 1;
        sprintf(text, "HTTP/1.1 206 Partial Content\r\nContent-Type: application/octet-stream\r\nContent-Length: %ld\r\n"
            "Content-Range: bytes %ld-%ld/%lu\r\n\r\n", size, from, to, (unsigned long)file.size());
        send(s, text, (int)strlen(text), 0);
        if (breakAfter != 0 && size > breakAfter) size = breakAfter;
        send(s, file.data() + from, (int)size, 0);
    }

private:
    void operator=(const Server &);
};

// The whole answer
static string Get(const string &url, const char *method, const char *range)
{
    sockaddr_in a;
    char buffer[8192];
    string out, in;
    int n;
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    size_t slash = url.find('/', 7);

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)atoi(url.c_str() + url.find(':', 7) + 1));
    a.sin_addr.s_addr = inet_addr("127.0.0.1");
    out = string(method) + " " + url.substr(slash) + " HTTP/1.1\r\nHost: x\r\n" +
        (range != NULL ? string("range: ") + range + "\r\n" : string()) + "\r\n";
    if (connect(s, (sockaddr *)&a, sizeof(a)) == 0 && send(s, out.data(), (int)out.size(), 0) > 0)
        while ((n = recv(s, buffer, sizeof(buffer), 0)) > 0) in.append(buffer, n);
    closesocket(s);
    return in;
}

static string Body(const string &answer)
{
    size_t end = answer.find("\r\n\r\n");

    return end == string::npos ? "" : answer.substr(end + 4);
}

static bool Has(const string &text, const char *what)
{
    return text.find(what) != string::npos;
}

static string File(const string &start)
{
    string file = start;
    unsigned long v = 1;

    while (file.size() < SIZE) {
        v = v * 1103515245 + 12345;
        file += (char)(v >> 16);
    }
    return file;
}

static void TestKinds()
{
#define KIND(text) HttpRecognize((const unsigned char *)text, sizeof(text) - 1)
    static const struct { const HttpFileKind *kind; const char *extension; bool usable; } ALL[] = {
        { KIND("\0\0\0\x20" "ftypM4A \0\0\0\0"), ".m4a", true }, { KIND("\0\0\0\x20" "ftypisom"), ".mp4", true },
        { KIND("\0\0\0\x20" "ftypM4VH"), ".m4v", true }, { KIND("ID3\3\0"), ".mp3", true },
        { KIND("\xFF\xFB\x90\x64"), ".mp3", true }, { KIND("\xFF\xF1\x50\x80"), ".aac", false },
        { KIND("\x30\x26\xB2\x75\x8E\x66\xCF\x11\xA6\xD9"), ".wmv", true }, { KIND("RIFF....WAVEfmt "), ".wav", true },
        { KIND("RIFF....AVI LIST"), ".avi", true }, { KIND("\0\0\1\xBA\x44"), ".mpg", true },
        { KIND("\x1A\x45\xDF\xA3"), ".mkv", false }, { KIND("fLaC\0"), ".flac", false },
    };
    string ts(400, 'x');
    size_t i;

    for (i = 0; i < sizeof(ALL) / sizeof(ALL[0]); i++) {
        if (ALL[i].kind == NULL || strcmp(ALL[i].kind->extension, ALL[i].extension) != 0 ||
            ALL[i].kind->usable != ALL[i].usable) {
            printf("kind %s is wrong\n", ALL[i].extension);
            s_failed++;
        }
    }
    ts[0] = ts[188] = 0x47;
    CHECK(HttpRecognize((const unsigned char *)ts.data(), ts.size()) != NULL);
    CHECK(KIND("") == NULL && KIND("\xFF") == NULL && KIND("RIFF") == NULL && KIND("<html>") == NULL);
}

static void TestRelay(const char *mode)
{
    string file = File(string("\0\0\0\x14" "ftypM4A \0\0\0\0isom\0\0\0\x10mdat", 28)), answer;
    Server server(file, mode);
    HttpRelay relay;
    Host host;

    CHECK(relay.Open(server.Url(), &host));
    CHECK(relay.Size() == file.size() && relay.Kind() != NULL && Has(relay.Url(), "/medium.m4a"));
    CHECK(host.Has("audio/mp4") && host.Has("the index is at the end"));

    answer = Get(relay.Url(), "GET", NULL);
    CHECK(Has(answer, "HTTP/1.1 200 OK\r\n") && Has(answer, "Content-Type: audio/mp4\r\n") &&
        Has(answer, "Content-Length: 3000000\r\n") && Has(answer, "Accept-Ranges: bytes\r\n") && Body(answer) == file);
    answer = Get(relay.Url(), "GET", "bytes=1000000-");
    CHECK(Has(answer, "HTTP/1.1 206 ") && Has(answer, "Content-Range: bytes 1000000-2999999/3000000\r\n") &&
        Body(answer) == file.substr(1000000));
    answer = Get(relay.Url(), "GET", "bytes=10-19");
    CHECK(Has(answer, "Content-Length: 10\r\n") && Body(answer) == file.substr(10, 10));
    CHECK(Body(Get(relay.Url(), "GET", "bytes=-5")) == file.substr(SIZE - 5));
    CHECK(Body(Get(relay.Url(), "GET", "bytes=2999990-9999999")) == file.substr(2999990));
    CHECK(Has(Get(relay.Url(), "GET", "bytes=3000000-"), "HTTP/1.1 416 "));
    answer = Get(relay.Url(), "HEAD", NULL);
    CHECK(Has(answer, "HTTP/1.1 200 OK\r\n") && Has(answer, "Content-Length: 3000000\r\n") && Body(answer).empty());
    CHECK(Has(Get(relay.Url(), "POST", NULL), " 501 "));

    server.breakAfter = 700000;             // the rest is asked for
    CHECK(Body(Get(relay.Url(), "GET", "bytes=5-")) == file.substr(5) && host.Has("asking for the rest"));
    server.gone = true;
    CHECK(Body(Get(relay.Url(), "GET", NULL)).empty() && host.Has("404"));
    CHECK(server.wrong == 0);
    relay.Close();
    CHECK(Get(relay.Url(), "GET", NULL).empty());
}

static void TestRefused()
{
    Server unknown(File("<html>"), "Streaming"), matroska(File("\x1A\x45\xDF\xA3"), "Streaming"), gone("", "Streaming");
    HttpRelay relay;
    Host host;
    int port;
    char text[60];

    CHECK(!relay.Open(unknown.Url(), &host) && host.Has("it starts with 3c 68"));
    relay.Close();
    CHECK(!relay.Open(matroska.Url(), &host) && host.Has("no reader"));
    relay.Close();
    gone.gone = true;
    CHECK(!relay.Open(gone.Url(), &host) && host.Has("404"));
    relay.Close();
    closesocket(Listener(&port));
    sprintf(text, "http://127.0.0.1:%d/x", port);
    CHECK(!relay.Open(text, &host) && host.Has("no connection"));
    relay.Close();
    CHECK(!relay.Open("rtsp://127.0.0.1/x", &host));
}

// A paused player takes nothing, and the relay must still end at once
static void TestClose()
{
    Server server(File("ID3\3"), "Streaming");
    HttpRelay relay;
    Host host;
    sockaddr_in a;
    DWORD start;
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    static const char REQUEST[] = "GET /medium.mp3 HTTP/1.1\r\n\r\n";
    int tiny = 4096;

    CHECK(relay.Open(server.Url(), &host));
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)atoi(relay.Url().c_str() + 17));
    a.sin_addr.s_addr = inet_addr("127.0.0.1");
    setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&tiny, sizeof(tiny));
    CHECK(connect(s, (sockaddr *)&a, sizeof(a)) == 0);
    send(s, REQUEST, sizeof(REQUEST) - 1, 0);
    Sleep(300);
    start = GetTickCount();
    relay.Close();
    CHECK(GetTickCount() - start < 500 && host.Has(", closed"));
    closesocket(s);
    CHECK(relay.Open(server.Url(), &host) && Body(Get(relay.Url(), "GET", NULL)) == server.file);
}

int main()
{
    WSADATA wsa;

    WSAStartup(MAKEWORD(2, 2), &wsa);
    TestKinds();
    TestRelay("Streaming");
    TestRelay("Interactive");
    TestRefused();
    TestClose();
    WSACleanup();
    printf(s_failed ? "test_httprelay: %d check(s) FAILED\n" : "test_httprelay: passed\n", s_failed);
    return s_failed != 0;
}
