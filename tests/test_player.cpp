/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_player.cpp - tests for core\rtp and platform\shared\mediaplayer, against a
// server in this program that behaves as the PC did in the M0 capture: packets
// before the reply to PLAY, retransmissions, ANNOUNCE at the end. It also loses
// and swaps packets. Everything runs at several times the real speed.
//
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include <winsock2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <set>
#include <string>
#include <vector>
#include "../platform/shared/mediaplayer.h"

using std::string;

#pragma warning(disable: 4310)              // (char)0x80 is meant

static int s_failed;

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

#define RATE            44100
#define SPEED           4
#define PACKET_FRAMES   353
#define TOTAL_PACKETS   750                 // 6 s
#define TOTAL_FRAMES    (PACKET_FRAMES * TOTAL_PACKETS)
#define FIRST_SEQUENCE  65500               // wraps around soon
#define FIRST_TIME      0xFFFFF000u         // this, too

static short Sample(unsigned long frame, int channel)
{
    return (short)(frame * 7 + channel * 1000 + 1);
}

//------------------------------------------------------------------------------
// core/rtp

static string Packet(int type, unsigned short sequence, unsigned long time, const string &payload)
{
    string s;

    s += (char)0x80;
    s += (char)type;
    s += (char)(sequence >> 8);
    s += (char)sequence;
    s += (char)(time >> 24);
    s += (char)(time >> 16);
    s += (char)(time >> 8);
    s += (char)time;
    s += "SSRC";
    return s + payload;
}

static bool Give(RtpReceiver *r, int type, unsigned short sequence, const string &payload, unsigned long now)
{
    const string p = Packet(type, sequence, 1000 + sequence, payload);

    return r->Receive(p.data(), p.size(), now);
}

static string TakeAll(RtpReceiver *r)
{
    RtpPacket p;
    string s;

    while (r->Next(&p)) s += p.payload;
    return s;
}

static void TestReceiver()
{
    RtpReceiver r;
    RtpPacket p;
    string s;

    r.Init(96, 97);
    // Before the reply to PLAY: nothing is given out. Old packets are dropped then.
    CHECK(Give(&r, 96, 65533, "old", 0) && Give(&r, 96, 65535, "B", 0));
    CHECK(!r.Next(&p));
    r.SetStart(65534, 0);
    CHECK(!r.Next(&p) && r.MissingMs(5) == 6);
    CHECK(r.Requests(1, 2, 5) == "");               // may only be late
    s = r.Requests(0x11223344, 0x55667788, 50);
    CHECK(s.size() == 52 + 16 && s.substr(52) == string("\x81\xCD\0\3\x11\x22\x33\x44\x55\x66\x77\x88\xFF\xFE\0\0", 16));
    CHECK(s.compare(0, 4, string("\x81\xC9\0\7", 4)) == 0 && s.compare(32, 4, string("\x81\xCA\0\4", 4)) == 0);
    CHECK(r.Requests(1, 2, 60) == "" && r.Requests(1, 2, 160) != "");
    CHECK(Give(&r, 97, 7, string("\xFF\xFE", 2) + "A", 170));   // retransmission
    CHECK(TakeAll(&r) == "AB" && r.Recovered() == 1 && r.Lost() == 0 && r.MissingMs(200) == 0);
    // Wraps around; wrong order; twice; other payload types; too late
    CHECK(Give(&r, 96, 1, "D", 0) && Give(&r, 96, 0, "C", 0) && Give(&r, 96, 1, "X", 0) && !Give(&r, 98, 2, "Y", 0));
    CHECK(TakeAll(&r) == "CD" && Give(&r, 96, 0, "Z", 0) && TakeAll(&r) == "");
    CHECK(r.Reached(2) && !r.Reached(3) && r.Reached(65535));
    // Two lost ones in one request; then given up
    CHECK(Give(&r, 96, 5, "H", 1000));
    s = r.Requests(1, 2, 1100);
    CHECK(s.size() == 68 && s.substr(64) == string("\0\2\0\3", 4));
    CHECK(TakeAll(&r) == "" && r.MissingMs(1100) == 101);
    r.SkipMissing();
    r.SkipMissing();
    r.SkipMissing();
    CHECK(TakeAll(&r) == "H" && r.Lost() == 3);
    r.SkipMissing();
    CHECK(r.Lost() == 3);
    // Start without a number
    r.Restart();
    r.SetStart(-1, 0);
    CHECK(Give(&r, 96, 500, "a", 0) && Give(&r, 96, 501, "b", 0) && TakeAll(&r) == "ab");
    // Damaged packets
    s = Packet(96, 502, 1, "abcd");
    for (size_t i = 0; i < 12; i++) CHECK(!r.Receive(s.data(), i, 0));
    s[0] = (char)0xBF;
    r.Receive(s.data(), s.size(), 0);
    s[0] = (char)0xA0;
    s[s.size() - 1] = (char)200;
    CHECK(!r.Receive(s.data(), s.size(), 0));
}

//------------------------------------------------------------------------------
// The server

enum Kind { KIND_PCM, KIND_500, KIND_MP3, KIND_SILENT, KIND_BREAKS };

struct Server
{
    Kind kind;
    bool damage;                            // loses and swaps packets
    int forEver;                            // this packet cannot be had; -1 = none
    SOCKET listener;
    int port;
    HANDLE thread;
    volatile bool end;
    std::vector<string> requests;           // first lines and ranges
    int retransmissions, reports, answersToAnnounce;

    Server(Kind k) : kind(k), damage(false), forEver(-1), end(false), retransmissions(0), reports(0), answersToAnnounce(0)
    {
        sockaddr_in a = { 0 };
        int size = sizeof(a);
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = inet_addr("127.0.0.1");
        listener = socket(AF_INET, SOCK_STREAM, 0);
        CHECK(bind(listener, (sockaddr *)&a, sizeof(a)) == 0 && listen(listener, 1) == 0);
        getsockname(listener, (sockaddr *)&a, &size);
        port = ntohs(a.sin_port);
    }
    void Begin() { thread = CreateThread(NULL, 0, Proc, this, 0, NULL); }
    void End()
    {
        end = true;
        closesocket(listener);
        WaitForSingleObject(thread, 5000);
        CloseHandle(thread);
    }
    string Url(const char *scheme) const
    {
        char url[80];
        sprintf_s(url, "%s://127.0.0.1:%d/McxDMS/x/?mediaid=1", scheme, port);
        return url;
    }
    bool Asked(const char *text) const
    {
        for (size_t i = 0; i < requests.size(); i++) if (requests[i].find(text) != string::npos) return true;
        return false;
    }
    static DWORD WINAPI Proc(LPVOID p) { ((Server *)p)->Run(); return 0; }
    void Run();
    static string PacketNumber(int index)
    {
        string payload;
        for (int i = 0; i < PACKET_FRAMES; i++) {
            for (int c = 0; c < 2; c++) {
                short v = Sample(index * PACKET_FRAMES + i, c);
                payload += (char)(v >> 8);
                payload += (char)v;
            }
        }
        return Packet(96, (unsigned short)(FIRST_SEQUENCE + index), FIRST_TIME + index * PACKET_FRAMES, payload);
    }
};

void Server::Run()
{
    SOCKET s = accept(listener, NULL, NULL), rtp = socket(AF_INET, SOCK_DGRAM, 0), rtcp = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in to = { 0 }, a = { 0 };
    int size = sizeof(a), rtcpPort, next = 0, n, began = 0;
    bool playing = false, announced = false;
    unsigned long nonBlocking = 1;
    char buffer[4096], text[400];
    string in, held;
    RtspMessage m;
    size_t used;
    DWORD start = 0;

    to.sin_family = a.sin_family = AF_INET;
    to.sin_addr.s_addr = a.sin_addr.s_addr = inet_addr("127.0.0.1");
    bind(rtcp, (sockaddr *)&a, sizeof(a));
    getsockname(rtcp, (sockaddr *)&a, &size);
    rtcpPort = ntohs(a.sin_port);
    ioctlsocket(rtcp, FIONBIO, &nonBlocking);
    ioctlsocket(s, FIONBIO, &nonBlocking);
    while (!end) {
        n = recv(s, buffer, sizeof(buffer), 0);
        if (n == 0) break;
        if (n > 0) in.append(buffer, n);
        while (!in.empty() && (used = RtspParse(in.data(), in.size(), &m)) != 0 && used != RTSP_BAD) {
            in.erase(0, used);
            if (m.status != 0) {
                answersToAnnounce++;
                continue;
            }
            requests.push_back(m.firstLine + " " + m.Header("Range"));
            if (kind == KIND_SILENT) continue;
            string head = "RTSP/1.0 200 OK\r\nCSeq: " + m.Header("CSeq") + "\r\n", body;
            if (m.firstLine.compare(0, 8, "DESCRIBE") == 0) {
                if (kind == KIND_500) head = "RTSP/1.0 500 Internal Server Error\r\nCSeq: " + m.Header("CSeq") + "\r\n";
                else body = string("v=0\r\ns=Secret title\r\na=range:npt=0-5.996\r\nm=audio 0 RTP/AVPF 96 97\r\na=rtpmap:96 ") +
                    (kind == KIND_MP3 ? "MPA/90000/2" : "L16/44100/2") + "\r\na=rtpmap:97 rtx/44100\r\na=control:audio\r\n";
                sprintf_s(text, "Content-Base: rtsp://127.0.0.1/McxDMS/x/\r\nContent-Length: %u\r\n", (unsigned)body.size());
                head += text;
            } else if (m.firstLine.compare(0, 5, "SETUP") == 0) {
                to.sin_port = htons((unsigned short)atoi(m.Header("Transport").c_str() + m.Header("Transport").find("client_port=") + 12));
                sprintf_s(text, "Transport: RTP/AVPF/UDP;unicast;server_port=%d-%d;ssrc=53535243;rtcp-fb-ssrc=0a0b0c0d;mode=PLAY\r\n"
                    "Session: 12345;timeout=60\r\n", rtcpPort - 1, rtcpPort);
                head += text;
            } else {
                CHECK(m.Header("Session") == "12345");
            }
            if (m.firstLine.compare(0, 5, "PAUSE") == 0) playing = false;
            if (m.firstLine.compare(0, 4, "PLAY") == 0) {
                double from = m.Header("Range").empty() ? 0 : atof(m.Header("Range").c_str() + 4);
                next = (int)(from * RATE / PACKET_FRAMES);
                began = next;
                playing = true;
                announced = false;
                start = GetTickCount();
                sprintf_s(text, "Range: npt=%.3f-5.996\r\nRTP-Info: url=audio;seq=%d;rtptime=%lu\r\n",
                    next * PACKET_FRAMES / (double)RATE, (FIRST_SEQUENCE + next) & 0xFFFF, FIRST_TIME + next * PACKET_FRAMES);
                head += text;
                // As the real one: the first packets overtake the reply
                for (int i = damage ? 1 : 0; i < 3; i++) {
                    string p = PacketNumber(next + i);
                    sendto(rtp, p.data(), (int)p.size(), 0, (sockaddr *)&to, sizeof(to));
                }
                next += 3;
                Sleep(20);
            }
            head += "\r\n" + body;
            send(s, head.data(), (int)head.size(), 0);
        }
        while (playing && next < TOTAL_PACKETS &&
            (next - began) * 1000.0 * PACKET_FRAMES / RATE < (GetTickCount() - start + 60.0) * SPEED) {
            if (kind == KIND_BREAKS && next > TOTAL_PACKETS / 2) {
                end = true;
                break;
            }
            string p = PacketNumber(next);
            bool lose = next == forEver || (damage && next % 40 < 2);
            if (damage && next % 30 == 7) held = p;         // changes places with the next one
            else if (!lose) sendto(rtp, p.data(), (int)p.size(), 0, (sockaddr *)&to, sizeof(to));
            if (next % 30 == 8 && !held.empty()) {
                sendto(rtp, held.data(), (int)held.size(), 0, (sockaddr *)&to, sizeof(to));
                held.erase();
            }
            next++;
        }
        if (playing && next == TOTAL_PACKETS && !announced) {
            announced = true;
            sprintf_s(text, "ANNOUNCE rtsp://x/ RTSP/1.0\r\nRTP-Info: url=audio;seq=%d;rtptime=1\r\nEvent-Type.dlna.org: 2000\r\nCSeq: 1\r\n\r\n",
                (FIRST_SEQUENCE + next) & 0xFFFF);
            send(s, text, (int)strlen(text), 0);
        }
        while ((n = recv(rtcp, buffer, sizeof(buffer), 0)) > 0) {
            const unsigned char *p = (const unsigned char *)buffer;
            reports++;
            CHECK(n >= 52 && p[1] == 201 && memcmp(p + 4, "\x0A\x0B\x0C\x0D" "SSRC", 8) == 0);
            for (int at = 64; at + 4 <= n; at += 4) {
                int first = p[at] * 256 + p[at + 1], mask = p[at + 2] * 256 + p[at + 3];
                for (int bit = 0; bit <= 16; bit++) {
                    if (bit != 0 && (mask & (1 << (bit - 1))) == 0) continue;
                    int index = (first + bit - FIRST_SEQUENCE) & 0xFFFF;
                    if (index == forEver || index >= TOTAL_PACKETS) continue;
                    string original = PacketNumber(index), again = original.substr(0, 12);
                    again[1] = 97;
                    again[2] = again[3] = 0;
                    again += (char)((FIRST_SEQUENCE + index) >> 8);
                    again += (char)(FIRST_SEQUENCE + index);
                    again += original.substr(12);
                    sendto(rtp, again.data(), (int)again.size(), 0, (sockaddr *)&to, sizeof(to));
                    retransmissions++;
                }
            }
        }
        Sleep(2);
    }
    closesocket(s);
    closesocket(rtp);
    closesocket(rtcp);
}

//------------------------------------------------------------------------------
// The other side: a sound device that only counts, and the application

class Sink : public AudioSink
{
public:
    string all;                             // since the last Reset
    bool paused;
    int resets, opened;
    unsigned long volume;
    double played;
    DWORD since;

    Sink() : paused(true), resets(0), opened(0), volume(0), played(0), since(0) {}
    bool Open(unsigned long rate, int channels) { opened++; return rate == RATE && channels == 2; }
    void Close() { opened--; }
    size_t BlockBytes() const { return RATE / 25 * 4; }
    bool Write(const char *data, size_t size)
    {
        CHECK(size > 0 && size <= BlockBytes());
        Advance();
        if (all.size() / 4 - played > RATE) return false;
        all.append(data, size);
        return true;
    }
    void Pause(bool pause) { Advance(); paused = pause; }
    void Reset() { all.erase(); played = 0; paused = true; resets++; }
    unsigned long PlayedFrames() { Advance(); return (unsigned long)played; }
    bool Empty() { Advance(); return played >= all.size() / 4; }
    void SetVolume(unsigned long v) { volume = v; }

private:
    void Advance()
    {
        DWORD now = GetTickCount();
        if (!paused) played += (now - since) * (double)RATE * SPEED / 1000;
        if (played > all.size() / 4) played = (double)(all.size() / 4);
        since = now;
    }
};

class Host : public MediaPlayerHost
{
public:
    std::vector<string> log;
    std::vector<int> events;
    HANDLE opened, buffered, ended;
    int calls;
    bool ok;

    Host() : calls(0), ok(false)
    {
        opened = CreateEvent(NULL, TRUE, FALSE, NULL);
        buffered = CreateEvent(NULL, FALSE, FALSE, NULL);
        ended = CreateEvent(NULL, FALSE, FALSE, NULL);
    }
    ~Host() { CloseHandle(opened); CloseHandle(buffered); CloseHandle(ended); }
    void OnPlayerLog(const string &text) { log.push_back(text); }
    void OnPlayerOpened(bool result) { calls++; ok = result; SetEvent(opened); }
    void OnPlayerEvent(PlayerEvent e) { events.push_back(e); SetEvent(e == PLAYER_BUFFERED ? buffered : ended); }
    bool Has(const char *text) const
    {
        for (size_t i = 0; i < log.size(); i++) if (log[i].find(text) != string::npos) return true;
        return false;
    }
    void Show() const { for (size_t i = 0; i < log.size(); i++) printf("    %s\n", log[i].c_str()); }
};

// The frames from this one to the end; the packet that could not be had is silent
static bool Right(const string &all, unsigned long first, int silent, bool toTheEnd = true)
{
    const short *p = (const short *)all.data();
    unsigned long i, frames = (unsigned long)(all.size() / 4);

    for (i = 0; i < frames; i++) {
        bool none = silent >= 0 && (first + i) / PACKET_FRAMES == (unsigned long)silent;
        if (p[i * 2] != (none ? 0 : Sample(first + i, 0)) || p[i * 2 + 1] != (none ? 0 : Sample(first + i, 1))) {
            printf("    wrong at frame %lu of %lu\n", i, frames);
            return false;
        }
    }
    return !toTheEnd || first + frames == TOTAL_FRAMES;
}

static bool Wait(HANDLE h)
{
    return WaitForSingleObject(h, 8000) == WAIT_OBJECT_0;
}

static void TestToTheEnd(bool damage, int forEver)
{
    Server server(KIND_PCM);
    Host host;
    Sink sink;
    MediaPlayer player;
    int before = s_failed;

    server.damage = damage;
    server.forEver = forEver;
    server.Begin();
    player.SetVolume(30000);
    CHECK(player.Open(server.Url("rtsp"), &sink, &host) && Wait(host.opened) && host.ok);
    CHECK(player.DurationMs() == 5996 && player.PositionMs() == 0);
    player.Start(0, 1000);
    CHECK(Wait(host.buffered));
    player.Start(-1, 1000);                       // changes nothing
    CHECK(Wait(host.ended));
    CHECK(player.PositionMs() == 5996);
    CHECK(host.events.size() == 2 && host.events[0] == PLAYER_BUFFERED && host.events[1] == PLAYER_ENDED);
    player.Close();
    server.End();
    CHECK(Right(sink.all, 0, forEver));
    CHECK(sink.volume == 30000 && sink.opened == 0 && host.calls == 1);
    CHECK(server.answersToAnnounce == 1 && server.reports > 1 && server.Asked("TEARDOWN") && !server.Asked("PAUSE"));
    CHECK(server.Asked("PLAY rtsp") && !server.Asked("npt=") && server.Asked("SETUP rtsp://127.0.0.1/McxDMS/x/audio "));
    CHECK(!damage || server.retransmissions > 20);
    CHECK(host.Has(forEver >= 0 ? "1 lost" : "0 lost") && !host.Has("Secret"));
    if (s_failed != before) host.Show();
}

static void TestPauseAndSeek()
{
    Server server(KIND_PCM);
    Host host;
    Sink sink;
    MediaPlayer player;
    unsigned long position;
    int before = s_failed;

    server.Begin();
    CHECK(player.Open(server.Url("rtsp"), &sink, &host) && Wait(host.opened) && host.ok);
    player.Start(-1, 1000);
    CHECK(Wait(host.buffered));
    Sleep(300);
    player.Pause();
    Sleep(100);
    position = player.PositionMs();
    CHECK(position > 500 && position < 3000 && server.Asked("PAUSE"));
    Sleep(100);
    CHECK(player.PositionMs() == position);
    player.Start(-1, 1000);                       // asks for the same place again
    CHECK(Wait(host.buffered) && server.Asked("npt="));
    CHECK(player.PositionMs() + 20 >= position);
    player.Start(5000, 1000);
    CHECK(Wait(host.buffered) && server.Asked("npt=5.000-"));
    CHECK(player.PositionMs() >= 4980);
    CHECK(Wait(host.ended) && host.events.back() == PLAYER_ENDED);
    CHECK(Right(sink.all, 5000 * (RATE / 100) / 10 / PACKET_FRAMES * PACKET_FRAMES, -1));
    player.Start(0, 1000);                        // again from the start
    CHECK(Wait(host.buffered) && player.PositionMs() < 1500);
    player.Close();
    CHECK(sink.all.size() > 40000 && Right(sink.all, 0, -1, false));
    CHECK(host.log.back().find(" 0 lost") != string::npos && host.log.back().find(" 0 came again") != string::npos);
    server.End();
    CHECK(sink.resets == 4 && sink.opened == 0);
    if (s_failed != before) host.Show();
}

static void TestScan()
{
    Server server(KIND_PCM);
    Host host;
    Sink sink;
    MediaPlayer player;
    unsigned long position;
    int before = s_failed;

    server.Begin();
    CHECK(player.Open(server.Url("rtsp"), &sink, &host) && Wait(host.opened) && host.ok);
    player.Start(0, 1000);
    CHECK(Wait(host.buffered));
    player.Start(1000, 5000);               // forward, without sound
    CHECK(Wait(host.buffered));
    Sleep(400);
    position = player.PositionMs();
    CHECK(position > 2500 && position < 4500 && sink.all.empty() && server.Asked("PAUSE"));
    player.Start(-1, 1000);                 // goes on from there
    CHECK(Wait(host.buffered) && player.PositionMs() + 20 >= position && player.PositionMs() < position + 1500);
    player.Start(-1, -10000);               // back to the start
    CHECK(Wait(host.buffered) && Wait(host.ended) && player.PositionMs() == 0 && host.events.back() == PLAYER_ENDED);
    player.Start(0, 1000);
    CHECK(Wait(host.buffered));
    player.Start(-1, 20000);                // to the end
    CHECK(Wait(host.buffered) && Wait(host.ended) && player.PositionMs() == 5996);
    player.Start(2000, 3000);
    CHECK(Wait(host.buffered));
    player.Pause();
    Sleep(100);
    position = player.PositionMs();
    Sleep(100);
    CHECK(position >= 2000 && player.PositionMs() == position);
    player.Close();
    server.End();
    if (s_failed != before) host.Show();
}

static void TestSkip()
{
    Server server(KIND_PCM);
    Host host;
    Sink sink;
    MediaPlayer player;
    unsigned long position;
    int before = s_failed;

    CHECK(!player.Skip(1000));
    server.Begin();
    CHECK(player.Open(server.Url("rtsp"), &sink, &host) && Wait(host.opened) && host.ok);
    CHECK(!player.Skip(1000));
    player.Start(0, 1000);
    CHECK(Wait(host.buffered));
    CHECK(player.Skip(1000) && player.Skip(1000));      // both count
    Sleep(400);
    position = player.PositionMs();
    CHECK(position >= 2000 && position < 3500 && sink.all.size() > 0 && !sink.paused && server.Asked("npt="));
    CHECK(player.Skip(-1000));                          // near, but another place
    Sleep(50);
    CHECK(player.PositionMs() < position && player.PositionMs() >= 1000);
    CHECK(player.Skip(-10000));
    Sleep(300);
    CHECK(player.PositionMs() < 2000 && sink.all.size() > 0 && Right(sink.all, 0, -1, false));
    CHECK(player.Wind(1) && player.Winding() && player.Playing());
    Sleep(50);
    CHECK(player.Skip(1000));
    Sleep(50);
    CHECK(!player.Winding());
    CHECK(host.events.size() == 1);                     // Media Center has not heard of any of this
    player.Pause();
    Sleep(100);
    position = player.PositionMs();
    CHECK(player.Skip(1000));
    Sleep(100);
    CHECK(!player.Playing() && player.PositionMs() == position + 1000 && sink.paused && host.events.size() == 1);
    CHECK(player.Skip(30000));                          // paused: not to the end
    Sleep(50);
    CHECK(player.PositionMs() == position + 1000 && host.events.size() == 1);
    player.Start(-1, 1000);
    Sleep(300);
    CHECK(player.PositionMs() >= position + 1000 && player.PositionMs() < position + 2500);
    CHECK(player.Skip(30000) && Wait(host.ended));
    CHECK(player.PositionMs() == 5996 && !player.Skip(-1000));
    player.Close();
    CHECK(!player.Skip(1000));
    server.End();
    if (s_failed != before) host.Show();
}

// Fast forward and rewind that Media Center does not know about
static void TestWind()
{
    Server server(KIND_PCM);
    Host host;
    Sink sink;
    MediaPlayer player;
    unsigned long position;
    int before = s_failed;

    CHECK(!player.Wind(1) && !player.Wind(0));
    server.Begin();
    CHECK(player.Open(server.Url("rtsp"), &sink, &host) && Wait(host.opened) && host.ok);
    CHECK(!player.Wind(1));
    player.Start(0, 1000);
    CHECK(Wait(host.buffered));
    CHECK(!player.Wind(0));                 // nothing to end
    CHECK(player.Wind(1));
    Sleep(250);
    position = player.PositionMs();
    CHECK(position > 1000 && position < 3500 && server.Asked("PAUSE") && host.Has("8 times"));
    CHECK(player.Wind(0));
    Sleep(200);
    CHECK(player.PositionMs() > position && sink.all.size() > 0 && !sink.paused && server.Asked("npt="));
    CHECK(player.Wind(-1));
    CHECK(player.Wind(-1));                 // at least one of them counts
    Sleep(900);                             // back to the start, and it plays again
    CHECK(sink.all.size() > 0 && Right(sink.all, 0, -1, false) && !sink.paused);
    CHECK(host.events.size() == 1);         // Media Center has not heard of any of this
    CHECK(player.Wind(1));
    Sleep(50);
    player.Pause();
    Sleep(50);
    position = player.PositionMs();
    Sleep(50);
    CHECK(player.PositionMs() == position && !player.Wind(1) && !player.Wind(0));
    player.Start(-1, 1000);
    CHECK(Wait(host.buffered) && player.PositionMs() + 20 >= position);
    CHECK(player.Wind(1));
    Sleep(50);
    CHECK(player.Wind(1) && Wait(host.ended) && host.Has("16 times"));
    CHECK(host.events.back() == PLAYER_ENDED && player.PositionMs() == 5996 && !player.Wind(0) && !player.Wind(1));
    player.Close();
    CHECK(!player.Wind(1));
    server.End();
    if (s_failed != before) host.Show();
}

static void TestRefused(Kind kind, const char *scheme, const char *log)
{
    Server server(kind);
    Host host;
    Sink sink;
    MediaPlayer player;

    server.Begin();
    CHECK(player.Open(server.Url(scheme), &sink, &host) && Wait(host.opened) && !host.ok && host.calls == 1);
    player.Close();
    server.End();
    CHECK(host.calls == 1 && host.Has(log) && server.requests.size() == 1 && sink.opened <= 0 && !host.Has("Secret"));
}

static void TestTrouble()
{
    Server silent(KIND_SILENT), breaks(KIND_BREAKS);
    MediaPlayer player;
    Sink sink;
    Host host, other;
    DWORD start = GetTickCount();

    // No answer: Close must not wait for it
    silent.Begin();
    CHECK(player.Open(silent.Url("rtsp"), &sink, &host));
    Sleep(200);
    player.Close();
    CHECK(GetTickCount() - start < 1500 && host.calls == 0);
    silent.End();

    // The connection breaks while it plays
    breaks.Begin();
    CHECK(player.Open(breaks.Url("rtsp"), &sink, &other) && Wait(other.opened) && other.ok);
    player.Start(0, 1000);
    CHECK(Wait(other.ended) && other.events.back() == PLAYER_DISCONNECTED);
    player.Close();
    breaks.End();
}

int main()
{
    WSADATA wsa;

    TestReceiver();
    CHECK(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    TestToTheEnd(false, -1);
    TestToTheEnd(true, -1);
    TestToTheEnd(true, 333);
    TestPauseAndSeek();
    TestScan();
    TestWind();
    TestSkip();
    TestRefused(KIND_500, "rtsp", "500 Internal");
    TestRefused(KIND_MP3, "rtsp", "*** audio: MPA");
    TestTrouble();
    WSACleanup();
    printf(s_failed ? "test_player: %d check(s) FAILED\n" : "test_player: passed\n", s_failed);
    return s_failed != 0;
}
