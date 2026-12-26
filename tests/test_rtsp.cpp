/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_rtsp.cpp - tests for core\rtsp. The media
// description is one that a real Media Center sent; address, title and name of
// the PC have been changed.
//
#include <stdio.h>
#include <string.h>
#include <string>
#include "../core/rtsp.h"

using std::string;

static int s_failed;

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

static const char SDP[] =
    "v=0\r\n"
    "o=- 202612241636200970 202612241636200970 IN IP4 0.0.0.0\r\n"
    "s=Secret title\r\n"
    "c=IN IP4 0.0.0.0\r\n"
    "b=AS:6184\r\n"
    "t=0 0\r\n"
    "a=control:rtsp://10.0.0.2/McxDMS/Mcx1-PC/\r\n"
    "a=range:npt=0-30.093\r\n"
    "m=audio 0 RTP/AVPF 96 97\r\n"
    "b=AS:193\r\n"
    "a=rtpmap:96 wma/1000/2\r\n"
    "a=rtpmap:97 rtx/1000\r\n"
    "a=fmtp:96 version=STD;profile=3;samplesize=16;samplerate=44100;blocksize=4459;bitrate=192040;preroll=1579;"
        "config=008800000f0000000000\r\n"
    "a=fmtp:97 apt=96;rtx-time=20000\r\n"
    "a=control:audio\r\n"
    "m=video 0 RTP/AVPF 98 99\r\n"
    "b=AS:5943\r\n"
    "a=rtpmap:98 x-wmf-pf/1000\r\n"
    "a=rtpmap:99 rtx/1000\r\n"
    "a=fmtp:98 video/vnd.avi;codec=\"WVC1\";config=73646976-0000-0010-8000-00AA00389B71/0/1/0/"
        "F72A76A0-EB0A-11D0-ACE4-0000C0CC16BA/"
        "0000000000000000000000000000000000000000000000000000000000000000"
        "72ab5a0000000000631705000000000000000000000000001000000009000000"
        "00000000000000003e00000000050000d0020000010000005756433100000000"
        "00000000000000000000000000000000"
        "270000010fdbfe27f16788800000010e10c49fc59c80;extsys=C6BD9450-867F-4907-83A3-C77921B733AD/2\r\n"
    "a=fmtp:99 apt=98;rtx-time=20000\r\n"
    "a=control:video\r\n";

static bool Speeds(const char *list)
{
    SdpDescription d;
    return SdpParse(string("v=0\r\na=contentFeatures.dlna.org:DLNA.ORG_OP=10;") + list + "\r\nm=audio 0 RTP/AVPF 96\r\n", &d) && d.speeds;
}

static void TestSpeeds()
{
    SdpDescription d;

    CHECK(Speeds("DLNA.ORG_PS=-20,-10,-1/2,1/2,3/4,2,20;DLNA.ORG_FLAGS=83100000;DLNA.ORG_MAXSP=5"));
    CHECK(Speeds("DLNA.ORG_PS=-1/2,1/2"));
    CHECK(!Speeds("DLNA.ORG_PS=2,5,10;DLNA.ORG_FLAGS=-1,2"));
    CHECK(!Speeds("DLNA.ORG_PS=-5,-2"));
    CHECK(!Speeds("DLNA.ORG_PS="));
    CHECK(!Speeds("DLNA.ORG_FLAGS=83100000"));
    CHECK(SdpParse(SDP, &d) && !d.speeds);
}

static string Answer(const string &body)
{
    char size[32];

    sprintf_s(size, "%u", (unsigned)body.size());
    return string("RTSP/1.0 200 OK\r\nServer: Test\r\ncontent-length: ") + size + "\r\nCSeq: 1\r\n\r\n" + body;
}

static void TestMessages()
{
    const string data = Answer("v=0\r\n") + "RTSP/1.0 500 Internal Server Error\r\nCSeq: 2\r\n\r\n";
    RtspMessage m;
    string host, bad;
    size_t used, i;
    int port;

    used = RtspParse(data.data(), data.size(), &m);
    CHECK(used == Answer("v=0\r\n").size() && m.status == 200 && m.body == "v=0\r\n");
    CHECK(m.Header("SERVER") == "Test" && m.Header("Content-Length") == "5" && m.Header("None") == "");
    for (i = 0; i < used; i++) CHECK(RtspParse(data.data(), i, &m) == 0);
    CHECK(RtspParse(data.data() + used, data.size() - used, &m) == data.size() - used && m.status == 500);
    bad = RtspRequest("OPTIONS", "rtsp://x/", 7, "12", "A: b\r\n");
    CHECK(bad == "OPTIONS rtsp://x/ RTSP/1.0\r\nA: b\r\nSession: 12\r\nCSeq: 7\r\n\r\n");
    CHECK(RtspParse(bad.data(), bad.size(), &m) == bad.size() && m.status == 0);
    bad = "HTTP/1.0 200 OK\r\n\r\n";
    CHECK(RtspParse(bad.data(), bad.size(), &m) == RTSP_BAD);
    bad = "RTSP/1.0 200 OK\r\nContent-Length: -5\r\n\r\n";
    CHECK(RtspParse(bad.data(), bad.size(), &m) == RTSP_BAD);
    bad.assign(100000, 'x');
    CHECK(RtspParse(bad.data(), bad.size(), &m) == RTSP_BAD);

    CHECK(RtspParseUrl("rtsp://pc:8554/a:b", &host, &port) && host == "pc" && port == 8554);
    CHECK(RtspParseUrl("rtsp://10.0.0.2/McxDMS/?mediaid=1", &host, &port) && host == "10.0.0.2" && port == 554);
    const string info = "url=audio;seq=3328;rtptime=50172, url=rtsp://pc/x/video;seq=26804;rtptime=30968";
    unsigned short sequence = 0;
    unsigned long time = 0;
    CHECK(RtspRtpInfo(info, "audio", &sequence, &time) && sequence == 3328 && time == 50172);
    CHECK(RtspRtpInfo(info, "video", &sequence, &time) && sequence == 26804 && time == 30968);
    CHECK(!RtspRtpInfo(info, "text", &sequence, &time) && !RtspRtpInfo("", "audio", &sequence, &time));
    CHECK(!RtspRtpInfo("url=audio;rtptime=1", "audio", &sequence, &time));

    CHECK(!RtspParseUrl("http://pc/", &host, &port) && !RtspParseUrl("rtsp:///x", &host, &port));
}

static void TestDescription()
{
    SdpDescription d;
    string text = SDP;
    size_t i;

    CHECK(SdpParse(text, &d) && d.streams.size() == 2 && d.seconds > 30.09 && d.seconds < 30.1);
    if (d.streams.size() != 2) return;
    const SdpStream &a = d.streams[0], &v = d.streams[1];
    CHECK(a.kind == "audio" && a.control == "audio" && a.payload == 96 && a.rtxPayload == 97);
    CHECK(a.encoding == "wma" && a.clock == 1000 && a.channels == 2);
    CHECK(SdpSummary(a) == "audio: wma, 2 channels, 44100 Hz, 192040 bit/s, profile 3");
    CHECK(v.kind == "video" && v.payload == 98 && v.rtxPayload == 99 && v.codec == "WVC1");
    CHECK(v.width == 1280 && v.height == 720 && v.framesPerSecond > 29.96 && v.framesPerSecond < 29.98);
    CHECK(v.bitRate == 5942130 && v.codecData.size() == 22 && v.codecData.compare(1, 4, string("\0\0\1\x0F", 4)) == 0);
    // What the PC offers after the first form was refused: PCM, WMV3
    CHECK(SdpParse("v=0\r\nm=audio 0 RTP/AVPF 96 97\r\na=rtpmap:96 L16/44100/2\r\na=rtpmap:97 rtx/44100\r\n"
        "m=video 0 RTP/AVPF 98 99\r\na=rtpmap:98 wmv/1000\r\na=fmtp:98 version=WMV3;profile=1;level=1;ts=DTS;"
        "bitrate=1872000;preroll=3000;width=720;height=576;aspect=64:45;config=4fd1000100\r\na=framerate:29.970\r\n"
        "m=video 0 RTP/AVPF 126\r\na=rtpmap:126 vnd.ms.wm-MPV/90000\r\n", &d) && d.streams.size() == 3);
    if (d.streams.size() != 3) return;
    CHECK(SdpSummary(d.streams[0]) == "audio: L16, 2 channels, clock 44100 Hz");
    CHECK(SdpSummary(d.streams[1]) == "video: wmv, WMV3, 720x576, 29.97 frames/s, 1872 kbit/s, 5 bytes of codec data");
    CHECK(SdpSummary(d.streams[2]) == "video: vnd.ms.wm-MPV");
    CHECK(!SdpParse("", &d));
    // Damaged descriptions must not crash
    for (i = 0; i < text.size(); i++) {
        string bad = text.substr(0, i);
        SdpParse(bad, &d);
        for (size_t k = 0; k < d.streams.size(); k++) SdpSummary(d.streams[k]);
        bad = text;
        bad[i] = '/';
        SdpParse(bad, &d);
        for (size_t k = 0; k < d.streams.size(); k++) SdpSummary(d.streams[k]);
    }
}

int main()
{
    TestMessages();
    TestSpeeds();
    TestDescription();
    printf(s_failed ? "test_rtsp: %d check(s) FAILED\n" : "test_rtsp: passed\n", s_failed);
    return s_failed != 0;
}
