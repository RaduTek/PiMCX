/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_feed.cpp - tests for core\wmrtp and platform\shared\mediafeed, against a server
// in this program. The packets have the form of the M0 capture, their contents are made up.
//
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include <winsock2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include "../platform/shared/mediafeed.h"

using std::string;

#pragma warning(disable: 4310)              // (char)0x80 is meant

static int s_failed;

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

#define FRAMES          200                 // of video, 40 ms each; sound: one of 160 ms for 4 of these
#define KEY_EVERY       10
#define SPEED           8
#define VIDEO_TIME      0xFFFFFF00u
#define AUDIO_TIME      5000

static string Four(unsigned long v)
{
    string s;

    for (int i = 24; i >= 0; i -= 8) s += (char)(v >> i);
    return s;
}

static string Payload(int flags, const string &info, const string &data)
{
    return string("\xC1", 1) + Four(1) + Four(2) + Four(3) + Four(1) + (char)flags + info + data;
}

static RtpPacket Packet(unsigned long time, const string &payload)
{
    RtpPacket p;

    p.time = time;
    p.marker = false;
    p.payload = payload;
    return p;
}

static const string VIDEO_INFO = string("\x21\0\0\0\0\0\0\0\0\x84\2\x28\0", 13);
static const string AUDIO_INFO = string("\x20\0\0\0\0\0\0\0\0", 9);

//------------------------------------------------------------------------------
// core/wmrtp

static void TestPackets()
{
    WmDepacketizer d;
    WmFrame f;

    d.Add(Packet(7, Payload(0x59, VIDEO_INFO, "abc")));
    d.Add(Packet(7, Payload(0x18, "", "def")));
    CHECK(!d.Next(&f));
    d.Add(Packet(7, Payload(0x98, "", "g")));
    CHECK(d.Next(&f) && f.data == "abcdefg" && f.time == 7 && f.durationMs == 40 && f.key && f.discontinuity && !d.Next(&f));
    d.Add(Packet(8, Payload(0xC1, AUDIO_INFO, "whole")));
    CHECK(d.Next(&f) && f.data == "whole" && f.durationMs == 0 && !f.key && !f.discontinuity);
    // The middle is lost: no part of it comes out, and the next one says so
    d.Add(Packet(9, Payload(0x41, VIDEO_INFO, "x")));
    d.Lost();
    d.Add(Packet(9, Payload(0x80, "", "y")));
    CHECK(!d.Next(&f));
    d.Add(Packet(10, Payload(0xC1, VIDEO_INFO, "z")));
    CHECK(d.Next(&f) && f.data == "z" && f.discontinuity);
    d.Add(Packet(11, Payload(0xC1, VIDEO_INFO, "z")));
    CHECK(d.Next(&f) && !f.discontinuity);
    // The end and the next start are lost
    d.Add(Packet(12, Payload(0x41, VIDEO_INFO, "x")));
    d.Add(Packet(13, Payload(0x80, "", "y")));
    CHECK(!d.Next(&f) && d.Unknown() == 0);
    // Damaged, or not known
    string p = Payload(0xC1, VIDEO_INFO, "");
    for (size_t i = 0; i < p.size(); i++) d.Add(Packet(14, p.substr(0, i)));
    CHECK(!d.Next(&f) && d.Unknown() == p.size());
    d.Add(Packet(15, Payload(0xC3, VIDEO_INFO, "z")));
    d.Add(Packet(15, Payload(0xC1, "\x61", "z")));
    p[0] = 'x';
    d.Add(Packet(15, p));
    CHECK(!d.Next(&f) && d.Unknown() == p.size() + 3);
}

static void TestMpegAudio()
{
    WmDepacketizer d(true);
    WmFrame f;

    d.Add(Packet(90, string("\0\0\0\0\xFF\xFB\xB0\x44" "abc", 11)));
    CHECK(d.Next(&f) && f.data == "\xFF\xFB\xB0\x44" "abc" && f.time == 90 && f.key && !f.discontinuity);
    d.Add(Packet(90, string("\0\0\0\x9" "rest", 8)));       // of a large frame
    CHECK(d.Next(&f) && f.data == "rest" && !f.discontinuity);
    d.Lost();
    d.Add(Packet(99, string("\0\0\0\0\xFF\xFB\xB0\x44", 8)));
    CHECK(d.Next(&f) && f.discontinuity && !d.Next(&f) && d.Unknown() == 0);
    // Damaged, or not known
    d.Add(Packet(100, ""));
    d.Add(Packet(100, string("\0\0\0\0", 4)));
    d.Add(Packet(100, string("\0\0\0\0\xFF\xFB", 6)));
    d.Add(Packet(100, string("\0\0\0\0abcd", 8)));
    d.Add(Packet(100, Payload(0xC1, AUDIO_INFO, "wma")));
    CHECK(!d.Next(&f) && d.Unknown() == 5);
}

static void TestFormats()
{
    SdpDescription d;
    WmVideoFrames v;
    string s;
    bool info2 = true;

    CHECK(SdpParse("v=0\r\na=range:npt=0-30\r\nm=audio 0 RTP/AVPF 96\r\na=rtpmap:96 wma/1000/2\r\n"
        "a=fmtp:96 version=STD;profile=2;samplesize=16;samplerate=44100;blocksize=5945;bitrate=128000;config=0088\r\n"
        "m=video 0 RTP/AVPF 98\r\na=rtpmap:98 wmv/1000\r\na=fmtp:98 version=WMV3;bitrate=1872000;width=720;height=576;"
        "aspect=64:45;config=4fd1000100\r\na=framerate:25.000\r\nm=audio 0 RTP/AVPF 9\r\na=rtpmap:9 MPA/90000/2\r\n", &d));
    CHECK(d.streams.size() == 3 && WmKnown(d.streams[0]) && WmKnown(d.streams[1]) && !WmKnown(d.streams[2]));
    CHECK(WmAudioFormat(d.streams[0]) == string("\x61\1\2\0\x44\xAC\0\0\x80\x3E\0\0\x39\x17\x10\0\2\0\0\x88", 20));
    s = WmVideoFormat(d.streams[1], &info2);
    CHECK(!info2 && s.size() == 48 + 40 + 5 && s.substr(40, 8) == string("\x80\x1A\6\0\0\0\0\0", 8));
    CHECK(s.substr(48, 20) == string("\x2D\0\0\0\xD0\2\0\0\x40\2\0\0\1\0\x18\0WMV3", 20));
    CHECK(s.substr(88) == string("\x4F\xD1\0\1\0", 5));
    CHECK(d.streams[1].aspectX == 64 && d.streams[1].aspectY == 45 && d.streams[0].aspectX == 1);

    d.streams[2].parameters = "layer=2;mode=stereo;samplerate=44100;bitrate=192000";
    CHECK(!WmKnown(d.streams[2]));
    d.streams[2].parameters = "layer=3;mode=stereo;samplerate=44100;bitrate=192000";
    CHECK(WmKnown(d.streams[2]) && WmIsMpegAudio(d.streams[2]) && !WmIsMpegAudio(d.streams[0]));
    CHECK(WmAudioFormat(d.streams[2]) ==
        string("\x55\0\2\0\x44\xAC\0\0\xC0\x5D\0\0\1\0\0\0\x0C\0\1\0\0\0\0\0\x72\2\1\0\0\0", 30));

    // Frames of WVC1 come without start codes, the headers only in the description
    d.streams[1].codec = "WVC1";
    d.streams[1].codecData = string("\x27\0\0\1\x0Fseq\0\0\1\x0E" "ent", 15);
    v.Init(d.streams[1]);
    s = "frame";
    v.Prepare(&s);
    CHECK(s == string("\0\0\1\x0Fseq\0\0\1\x0E" "ent\0\0\1\x0D" "frame", 23));
    s = "frame";
    v.Prepare(&s);
    CHECK(s == string("\0\0\1\x0D" "frame", 9));
    v.Restart();
    v.Prepare(&s);
    CHECK(s.size() == 23);

    // H.264: sizes to start codes; the parameter sets come back after a seek
    d.streams[1].codec = "H264";
    d.streams[1].codecData.erase();
    v.Init(d.streams[1]);
    s = string("\0\0\0\2\x67S\0\0\0\2\x68P\0\0\0\3\x65KK", 19);
    v.Prepare(&s);
    CHECK(s == string("\0\0\0\1\x67S\0\0\0\1\x68P\0\0\0\1\x65KK", 19));
    s = string("\0\0\0\1\x41" "abc", 8);
    v.Prepare(&s);
    CHECK(s.size() == 8);
    v.Restart();
    s = string("\0\0\0\3\x65KK", 7);
    v.Prepare(&s);
    CHECK(s == string("\0\0\0\1\x67S\0\0\0\1\x68P\0\0\0\0\1\x65KK", 20) || s == string("\0\0\0\1\x67S\0\0\0\1\x68P\0\0\0\1\x65KK", 19));
    s = string("\0\0\0\x9\x65KK", 7);            // neither one nor the other
    v.Prepare(&s);
    CHECK(s == string("\0\0\0\x9\x65KK", 7));
    s.erase();
    v.Prepare(&s);
    CHECK(s.empty());

    // MPEG-4: the headers only in the description, too
    d.streams[1].codec = "M4S2";
    d.streams[1].codecData = string("\0\0\1\xB0\3\0\0\1\x20vol", 12);
    v.Init(d.streams[1]);
    s = string("\0\0\1\xB6pic", 7);
    v.Prepare(&s);
    CHECK(s == string("\0\0\1\xB0\3\0\0\1\x20vol\0\0\1\xB6pic", 19));
    s = string("\0\0\1\xB6pic", 7);
    v.Prepare(&s);
    CHECK(s.size() == 7);
    v.Restart();
    s = string("\0\0\1\x20VOL\0\0\1\xB6pic", 14);  // has its own
    v.Prepare(&s);
    CHECK(s.size() == 14);
}

//------------------------------------------------------------------------------
// The server. What the packets carry is made from the number of the frame.

static string Data(int stream, int frame)
{
    char text[32];
    size_t size = stream == 1 ? 700 + frame * 37 % 3000 : 900;
    string s;

    sprintf_s(text, "%d/%d:", stream, frame);
    while (s.size() < size) s += text;
    return s;
}

struct Server
{
    SOCKET listener, rtp;
    int port, loseEvery;
    HANDLE thread;
    volatile bool end;
    bool slow;                              // takes Speed, but answers 1
    bool breaks, canFaster, refuses;        // names the feature for Speed; does not take it all the same
    std::vector<string> requests;           // under lock
    mutable CRITICAL_SECTION lock;
    std::vector<string> sent[2];            // packets by number, for asking again
    int again;

    Server() : loseEvery(0), end(false), slow(false), breaks(false), canFaster(false), refuses(false), again(0)
    {
        sockaddr_in a = { 0 };
        int size = sizeof(a);
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = inet_addr("127.0.0.1");
        listener = socket(AF_INET, SOCK_STREAM, 0);
        CHECK(bind(listener, (sockaddr *)&a, sizeof(a)) == 0 && listen(listener, 1) == 0);
        getsockname(listener, (sockaddr *)&a, &size);
        port = ntohs(a.sin_port);
        InitializeCriticalSection(&lock);
        thread = CreateThread(NULL, 0, Proc, this, 0, NULL);
    }
    ~Server()
    {
        end = true;
        closesocket(listener);
        WaitForSingleObject(thread, 5000);
        CloseHandle(thread);
        DeleteCriticalSection(&lock);
    }
    string Url() const
    {
        char url[80];
        sprintf_s(url, "rtsp://127.0.0.1:%d/McxDMS/x/?mediaid=1", port);
        return url;
    }
    int Asked(const char *text) const
    {
        int n = 0;
        EnterCriticalSection(&lock);
        for (size_t i = 0; i < requests.size(); i++) if (requests[i].find(text) != string::npos) n++;
        LeaveCriticalSection(&lock);
        return n;
    }
    static DWORD WINAPI Proc(LPVOID p) { ((Server *)p)->Run(); return 0; }
    void Run();
    void Send(int stream, int frame, sockaddr_in *to, long at = -1);
};

// at: ms after the start of the medium, if not where the frame belongs
void Server::Send(int stream, int frame, sockaddr_in *to, long at)
{
    string data = Data(stream, frame), piece, packet;
    unsigned long time = stream == 1 ? VIDEO_TIME + frame * 40 : AUDIO_TIME + frame * 160;
    size_t pos;
    int flags;

    if (at >= 0) time = VIDEO_TIME + at;

    for (pos = 0; pos < data.size(); pos += piece.size()) {
        piece = data.substr(pos, 1000);
        flags = stream == 1 && frame % KEY_EVERY == 0 ? 0x10 : 0;
        if (pos == 0) flags |= 0x41;
        if (pos + piece.size() == data.size()) flags |= 0x80;
        packet = string("\x80", 1) + (char)(stream == 1 ? 98 : 96) + (char)(sent[stream].size() >> 8) + (char)sent[stream].size() +
            Four(time) + "SSRC" + Payload(flags, pos != 0 ? "" : stream == 1 ? VIDEO_INFO : AUDIO_INFO, piece);
        sent[stream].push_back(packet);
        if (loseEvery == 0 || sent[stream].size() % loseEvery != 0)
            sendto(rtp, packet.data(), (int)packet.size(), 0, (sockaddr *)&to[stream], sizeof(to[stream]));
    }
}

void Server::Run()
{
    SOCKET s = accept(listener, NULL, NULL), rtcp = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in to[2], a = { 0 };
    int size = sizeof(a), rtcpPort, next = 0, n, began = 0, i, scale = 1;
    double from = 0;
    bool playing = false;
    unsigned long nonBlocking = 1;
    char buffer[4096], text[400];
    string in;
    RtspMessage m;
    size_t used;
    DWORD start = 0;

    rtp = socket(AF_INET, SOCK_DGRAM, 0);
    memset(to, 0, sizeof(to));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = inet_addr("127.0.0.1");
    to[0] = to[1] = a;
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
            if (m.status != 0) continue;
            EnterCriticalSection(&lock);
            requests.push_back(m.firstLine + " " + m.Header("Range") + " speed=" + m.Header("Speed") +
                " scale=" + m.Header("Scale"));
            LeaveCriticalSection(&lock);
            string head = "RTSP/1.0 200 OK\r\nCSeq: " + m.Header("CSeq") + "\r\n", body;
            if (m.firstLine.compare(0, 8, "DESCRIBE") == 0) {
                body = "v=0\r\ns=Secret title\r\na=range:npt=0-8.000\r\n"
                    "m=audio 0 RTP/AVPF 96 97\r\na=rtpmap:96 wma/1000/2\r\na=rtpmap:97 rtx/1000\r\n"
                    "a=fmtp:96 version=STD;samplesize=16;samplerate=44100;blocksize=900;bitrate=128000\r\na=control:audio\r\n"
                    "m=video 0 RTP/AVPF 98 99\r\na=rtpmap:98 wmv/1000\r\na=rtpmap:99 rtx/1000\r\n"
                    "a=fmtp:98 version=WMV3;bitrate=1872000;width=720;height=576\r\na=control:video\r\n";
                sprintf_s(text, "Content-Base: rtsp://127.0.0.1/McxDMS/x/\r\nContent-Length: %u\r\n", (unsigned)body.size());
                head += text;
                if (canFaster) head += "Supported: com.microsoft.wm.eosmsg, com.microsoft.wm.fastcache\r\n";
            } else if (m.firstLine.compare(0, 5, "SETUP") == 0) {
                i = m.firstLine.find("/video") != string::npos;
                to[i].sin_port = htons((unsigned short)atoi(m.Header("Transport").c_str() + m.Header("Transport").find("client_port=") + 12));
                sprintf_s(text, "Transport: RTP/AVPF/UDP;unicast;server_port=%d-%d;ssrc=53535243;rtcp-fb-ssrc=0%d;mode=PLAY\r\n"
                    "Session: 12345;timeout=60\r\n", rtcpPort - 1, rtcpPort, i);
                head += text;
            }
            if (m.firstLine.compare(0, 5, "PAUSE") == 0) playing = false;
            if (m.firstLine.compare(0, 4, "PLAY") == 0 && atoi(m.Header("Scale").c_str()) == 7) {
                head = "RTSP/1.0 457 Invalid Range\r\nCSeq: " + m.Header("CSeq") + "\r\n";
            } else if (refuses && !m.Header("Speed").empty()) {
                head = "RTSP/1.0 451 Parameter Not Understood\r\nCSeq: " + m.Header("CSeq") + "\r\n";
            } else if (m.firstLine.compare(0, 4, "PLAY") == 0) {
                from = m.Header("Range").empty() ? 0 : atof(m.Header("Range").c_str() + 4);
                next = (int)(from * 25) / 20 * 20;              // key frame before it, where sound starts, too
                scale = m.Header("Scale").empty() ? 1 : atoi(m.Header("Scale").c_str());
                while (scale > 1 && next < from * 25) next += KEY_EVERY;    // the next key frame that way
                began = next;
                playing = true;
                start = GetTickCount();
                sprintf_s(text, "Range: npt=%.3f-8.000\r\nRTP-Info: url=audio;seq=%d;rtptime=%lu, url=video;seq=%d;rtptime=%lu\r\n",
                    scale == 1 ? next / 25.0 : from, (int)sent[0].size() & 0xFFFF, AUDIO_TIME + next * 40ul, (int)sent[1].size() & 0xFFFF,
                    VIDEO_TIME + (scale == 1 ? next * 40 : (int)(from * 1000)));
                head += text;
                if (scale != 1) {
                    sprintf_s(text, "Scale: %d\r\n", scale);
                    head += text;
                }
                if (!m.Header("Speed").empty()) head += slow ? "Speed: 1\r\n" : "Speed: 2\r\n";
            }
            head += "\r\n" + body;
            send(s, head.data(), (int)head.size(), 0);
        }
        // As in the capture of a Linksys DMA2200: key frames by the clock, no sound
        while (playing && scale != 1) {
            long after = (long)((next * 40 - from * 1000) / scale);
            if (next >= 0 && next < FRAMES && after > (long)(GetTickCount() - start) * SPEED) break;
            if (next < 0 || next >= FRAMES) {
                playing = false;
                sprintf_s(text, "ANNOUNCE rtsp://x/ RTSP/1.0\r\nRTP-Info: url=audio;seq=%d;rtptime=1, url=video;seq=%d;rtptime=1\r\n"
                    "Event-Type.dlna.org: 2000\r\nCSeq: 1\r\n\r\n", (int)sent[0].size() & 0xFFFF, (int)sent[1].size() & 0xFFFF);
                send(s, text, (int)strlen(text), 0);
                break;
            }
            Send(1, next, to, (long)(from * 1000) + after);
            next += scale < 0 ? -KEY_EVERY : KEY_EVERY;
        }
        while (playing && scale == 1 && next < FRAMES && (next - began) * 40 < (int)(GetTickCount() - start) * SPEED) {
            if (breaks && next > FRAMES / 2) {
                end = true;
                break;
            }
            Send(1, next, to);
            if (next % 4 == 0) Send(0, next / 4, to);
            if (++next == FRAMES) {
                sprintf_s(text, "ANNOUNCE rtsp://x/ RTSP/1.0\r\nRTP-Info: url=audio;seq=%d;rtptime=1, url=video;seq=%d;rtptime=1\r\n"
                    "Event-Type.dlna.org: 2000\r\nCSeq: 1\r\n\r\n", (int)sent[0].size() & 0xFFFF, (int)sent[1].size() & 0xFFFF);
                send(s, text, (int)strlen(text), 0);
            }
        }
        while ((n = recv(rtcp, buffer, sizeof(buffer), 0)) > 0) {
            const unsigned char *p = (const unsigned char *)buffer;
            i = p[7];
            for (int at = 64; at + 4 <= n; at += 4) {
                int first = p[at] * 256 + p[at + 1], mask = p[at + 2] * 256 + p[at + 3];
                for (int bit = 0; bit <= 16; bit++) {
                    if ((bit != 0 && (mask & (1 << (bit - 1))) == 0) || first + bit >= (int)sent[i].size()) continue;
                    string p2 = sent[i][first + bit];
                    p2 = p2.substr(0, 12) + p2.substr(2, 2) + p2.substr(12);
                    p2[1] = (char)(i == 1 ? 99 : 97);
                    sendto(rtp, p2.data(), (int)p2.size(), 0, (sockaddr *)&to[i], sizeof(to[i]));
                    again++;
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

class Host : public MediaFeedHost
{
public:
    std::vector<string> log;
    CRITICAL_SECTION lock;

    Host() { InitializeCriticalSection(&lock); }
    ~Host() { DeleteCriticalSection(&lock); }
    void OnFeedLog(const string &text)
    {
        EnterCriticalSection(&lock);
        log.push_back(text);
        LeaveCriticalSection(&lock);
    }
    void Show() const { for (size_t i = 0; i < log.size(); i++) printf("    %.250s\n", log[i].c_str()); }
};

// Reads a stream to the end; true if it has every frame from this one, with the right contents
static bool ReadAll(MediaFeed *feed, int stream, int first)
{
    int step = stream == 1 ? 40 : 160, count = stream == 1 ? FRAMES : FRAMES / 4, n = first;
    DWORD start = GetTickCount();
    FeedFrame f;
    MediaFeed::Result r;

    while (GetTickCount() - start < 8000) {
        r = feed->Read(stream, &f, 50);
        if (r == MediaFeed::END) return n == count;
        if (r == MediaFeed::NOTHING) continue;
        if (f.ms != (unsigned long)(n * step) || f.data != Data(stream, n) || f.discontinuity ||
            (stream == 1 && f.key != (n % KEY_EVERY == 0))) {
            printf("    stream %d: frame %d is wrong: at %lu ms, %u bytes\n", stream, n, f.ms, (unsigned)f.data.size());
            return false;
        }
        n++;
    }
    return false;
}

static void TestFeed(int loseEvery)
{
    Server server;
    Host host;                              // before the feed, whose thread uses it
    MediaFeed feed;
    FeedFrame f;
    unsigned long ms;
    int before = s_failed, i;

    server.loseEvery = loseEvery;
    CHECK(feed.Open(server.Url(), &host) && feed.Streams() == 2 && feed.DurationMs() == 8000);
    CHECK(feed.Format(0).kind == "audio" && feed.Format(1).codec == "WMV3" && !feed.StartMs(&ms));
    feed.Seek(0);
    CHECK(feed.BufferedMs(0) == 0 && !feed.Complete());
    CHECK(ReadAll(&feed, 1, 0) && ReadAll(&feed, 0, 0));
    CHECK(feed.Complete() && !feed.Failed() && feed.StartMs(&ms) && ms == 0);
    CHECK(loseEvery == 0 || server.again > 5);
    // Again from the middle; the PC starts earlier, at 4000
    feed.Seek(4500);
    CHECK(!feed.Complete() && feed.Read(0, &f, 0) == MediaFeed::NOTHING);
    for (i = 0; i < 300 && feed.BufferedMs(4000) < 1000; i++) Sleep(10);
    CHECK(i < 300 && feed.StartMs(&ms) && ms == 4000 && feed.BufferedMs(1000000) == 0);
    feed.Seek(2000);                            // changes its mind; it starts at 1600
    for (i = 0; i < 300 && !feed.StartMs(&ms); i++) Sleep(10);
    CHECK(ms == 1600 && ReadAll(&feed, 1, 40) && ReadAll(&feed, 0, 10));
    CHECK(server.Asked("npt=4.500-") == 1 && server.Asked("npt=2.000-") == 1 && server.Asked("SETUP") == 2);
    feed.Close();
    CHECK(server.Asked("TEARDOWN") == 1);
    for (size_t k = 0; k < host.log.size(); k++) CHECK(host.log[k].find("Secret") == string::npos);
    if (s_failed != before) host.Show();
}

// The reader is slower than the PC, which has to pause; nothing is lost or comes twice
static void TestHold()
{
    Server server;
    Host host;                              // before the feed, whose thread uses it
    MediaFeed feed;
    int before = s_failed;

    feed.SetHoldMs(3000);
    CHECK(feed.Open(server.Url(), &host));
    feed.Seek(0);
    Sleep(700);
    CHECK(server.Asked("PAUSE") == 1 && feed.BufferedMs(0) < 5000 && !feed.Complete());
    CHECK(ReadAll(&feed, 0, 0) || ReadAll(&feed, 1, 0));
    CHECK(server.Asked("PAUSE") >= 1 && server.Asked("PLAY") >= 2 && !feed.Failed());
    if (s_failed != before) host.Show();
}

// Speed is only for a PC that names the feature, and not needed to play
static void TestFaster(bool can, bool refuses, bool slow)
{
    Server server;
    Host host;                              // before the feed, whose thread uses it
    MediaFeed feed;
    int before = s_failed;

    server.canFaster = can;
    server.refuses = refuses;
    server.slow = slow;
    CHECK(feed.Open(server.Url(), &host));
    feed.Seek(0);
    CHECK(ReadAll(&feed, 1, 0) && ReadAll(&feed, 0, 0) && !feed.Failed());
    CHECK(feed.Faster() == (can && !refuses && !slow));
    CHECK(server.Asked("speed=2.0") == (can ? 1 : 0) && server.Asked("PLAY") == (refuses ? 2 : 1));
    feed.Seek(1600);                            // after a refusal it does not ask again
    CHECK(ReadAll(&feed, 1, 40) && server.Asked("speed=2.0") == (!can ? 0 : refuses ? 1 : 2));
    if (s_failed != before) host.Show();
}

// Key frames only, at times that count by the clock; the sound is at its end at once
static bool ReadWinding(MediaFeed *feed, unsigned long from, int scale, int first)
{
    FeedFrame f;
    unsigned long ms = 0;
    DWORD start = GetTickCount();
    MediaFeed::Result r;
    int n = first, copy = 0;

    while (GetTickCount() - start < 8000) {
        r = feed->Read(1, &f, 50);
        if (r == MediaFeed::NOTHING) continue;
        if (!feed->StartMs(&ms) || ms != from || feed->Rate() != scale * 1000) return false;
        if (r == MediaFeed::END) return (n < 0 || n >= FRAMES) && feed->Read(0, &f, 0) == MediaFeed::END && feed->Complete();
        if (!f.key || f.data != Data(1, n) || (long)f.ms != (long)from + (n * 40 - (long)from) / scale + copy) {
            printf("    winding: frame %d is wrong: at %lu ms\n", n, f.ms);
            return false;
        }
        if (++copy < 3) continue;           // for the decoder
        copy = 0;
        n += scale < 0 ? -KEY_EVERY : KEY_EVERY;
    }
    return false;
}

static void TestWinding()
{
    Server server;
    Host host;                              // before the feed, whose thread uses it
    MediaFeed feed;
    int before = s_failed;

    server.canFaster = true;
    CHECK(feed.Open(server.Url(), &host));
    feed.Seek(3000, 5000);
    CHECK(ReadWinding(&feed, 3000, 5, 80));
    CHECK(server.Asked("npt=3.000- speed= scale=5.000") == 1);
    feed.Seek(5000, -5000);
    CHECK(ReadWinding(&feed, 5000, -5, 120));
    feed.Seek(1600);                        // the normal speed again, by name
    CHECK(ReadAll(&feed, 1, 40) && ReadAll(&feed, 0, 10) && feed.Rate() == 1000);
    CHECK(server.Asked("npt=1.600- speed=2.0 scale=1.000") == 1);
    feed.Seek(3000, 7000);                  // refused
    CHECK(ReadWinding(&feed, 3000, 5, 80) && !feed.Failed());
    CHECK(server.Asked("scale=7.000") == 1 && server.Asked("scale=5.000") == 2);
    if (s_failed != before) host.Show();
}

// The PC starts at the key frame before the place that it is asked for
static void Stills(MediaFeed *feed, unsigned long from, int scale)
{
    FeedFrame f;
    DWORD start = GetTickCount();
    unsigned long last = 0;
    long at, place;
    int n, count = 0, wrong = 0;

    feed->Wind(from, scale * 1000);
    while (GetTickCount() - start < 1900) {
        if (feed->Read(1, &f, 20) != MediaFeed::FRAME) continue;
        at = f.ms - count % 3;
        if (count % 3 == 0) {
            if (count != 0 && f.ms < last + 98) wrong++;
            // A late still is one for an earlier place
            place = (long)from + (at - (long)from + 400) * scale;
            for (n = 0; n < FRAMES && Data(1, n) != f.data; n += 20) ;
            if (n >= FRAMES || !f.key || !f.discontinuity || place - n * 40 > 800 + 400 || place - n * 40 < -400) {
                printf("    still %d is of %d ms, not %ld\n", count / 3, n * 40, place);
                wrong++;
            }
        } else if (f.ms != last + 1 || !f.key || f.discontinuity) wrong++;
        last = f.ms;
        count++;
    }
    CHECK(wrong == 0 && count % 3 == 0 && count >= 9);
    CHECK(feed->Rate() == scale * 1000 && feed->Read(0, &f, 0) == MediaFeed::END);
    CHECK(!feed->Failed() && feed->Read(1, &f, 0) == MediaFeed::NOTHING);     // beyond the medium it only waits
}

static void TestStills()
{
    Server server;
    Host host;                              // before the feed, whose thread uses it
    MediaFeed feed;
    int before = s_failed;

    CHECK(feed.Open(server.Url(), &host));
    feed.Seek(0);
    Stills(&feed, 500, 4);
    Stills(&feed, 7500, -4);
    CHECK(server.Asked("scale=4") == 0);
    feed.Seek(1600);
    CHECK(ReadAll(&feed, 1, 40) && ReadAll(&feed, 0, 10) && feed.Rate() == 1000);
    if (s_failed != before) host.Show();
}

static void TestTrouble()
{
    Server breaks, stopped;
    Host host;                              // before the feed, whose thread uses it
    MediaFeed feed;
    FeedFrame f;
    DWORD start;
    int i;

    breaks.breaks = true;
    CHECK(feed.Open(breaks.Url(), &host));
    feed.Seek(0);
    for (i = 0; i < 300 && !feed.Failed(); i++) Sleep(10);
    CHECK(feed.Failed() && !feed.Complete());
    feed.Close();

    CHECK(feed.Open(stopped.Url(), &host) && !feed.Failed());
    start = GetTickCount();
    feed.Cancel();
    CHECK(feed.Read(0, &f, 5000) == MediaFeed::NOTHING);
    feed.Close();
    CHECK(GetTickCount() - start < 1000);
}

int main()
{
    WSADATA wsa;

    TestPackets();
    TestMpegAudio();
    TestFormats();
    CHECK(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    TestFeed(0);
    TestFeed(23);
    TestHold();
    TestFaster(false, false, false);
    TestFaster(true, false, false);
    TestFaster(true, false, true);
    TestFaster(true, true, false);
    TestWinding();
    TestStills();
    TestTrouble();
    WSACleanup();
    printf(s_failed ? "test_feed: %d check(s) FAILED\n" : "test_feed: passed\n", s_failed);
    return s_failed != 0;
}
