/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_session.cpp - tests for core\session and core\splash. The calls on the
// control channels are those a real Media Center made; the scene stream is
// built here from [MS-RRSP2].
//
#include <stdio.h>
#include <string.h>
#include <vector>
#include "../core/session.h"
#include "../core/splash.h"

using std::string;

static int s_failed;

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

static string B32(unsigned long v)
{
    unsigned char b[4];

    DslrPut32(b, v);
    return string((char *)b, 4);
}

class Host : public SessionHost, public SplashHost
{
public:
    std::vector<string> sent, splash, errors, log;
    int active;
    unsigned long reason;
    int opened, closed;
    bool later;

    Host() : active(0), reason(0), opened(0), closed(0), later(false), pauses(0), volume(99), speed(0) {}
    bool OnOpenMedia(const string &url) { CHECK(url == "rtsp://x/"); opened++; return later; }
    void OnCloseMedia() { closed++; }
    std::vector<long> starts;
    int pauses;
    unsigned long volume;
    long OnStartMedia(long ms, long rate) { starts.push_back(ms); speed = rate; return rate == 500 ? 1000 : rate; }
    long speed;
    void OnPauseMedia() { pauses++; }
    unsigned long MediaDuration() { return 276240; }
    unsigned long MediaPosition() { return 12345; }
    void OnVolume(unsigned long v) { volume = v; }
    void SendReply(int, const string &data) { sent.push_back(data); }
    void OnShellActive() { active++; }
    void OnShellDisconnect(unsigned long r) { reason = r; }
    void OnLog(const string &text) { log.push_back(text); }
    void SendSplash(const string &data) { splash.push_back(data); }
    void OnSplashLog(const string &text) { if (text.compare(0, 5, "ERROR") == 0) errors.push_back(text); }
};

static unsigned long s_request;

// Sends a call; returns the reply's result code and parameters
static string Call(Session *s, Host *h, int channel, unsigned long service, unsigned long function, const string &args)
{
    string data = B32(16) + string("\0\1", 2) + B32(DSLR_REQUEST) + B32(++s_request) + B32(service) + B32(function) +
        B32((unsigned long)args.size()) + string(2, '\0') + args;
    DslrMessage m;
    size_t before = h->sent.size();

    s->Receive(channel, (const unsigned char *)data.data(), data.size());
    CHECK(h->sent.size() == before + 1);
    if (h->sent.size() != before + 1) return "";
    const string &r = h->sent.back();
    CHECK(DslrParse((const unsigned char *)r.data(), r.size(), &m) == r.size());
    CHECK(m.call == DSLR_RESPONSE && m.requestHandle == s_request);
    return string((const char *)m.args, m.argsSize);
}

static string Name(const string &name)
{
    return B32((unsigned long)name.size()) + name;
}

static string OpenCall()
{
    const string args = Name("rtsp://x/") + B32(0) + B32(30);

    return B32(16) + string("\0\1", 2) + B32(DSLR_REQUEST) + B32(++s_request) + B32(1) + B32(0) +
        B32((unsigned long)args.size()) + string(2, '\0') + args;
}

static unsigned long LastResult(const Host &h, unsigned long request)
{
    DslrMessage m;
    const string &r = h.sent.back();

    CHECK(DslrParse((const unsigned char *)r.data(), r.size(), &m) == r.size() && m.requestHandle == request);
    return m.argsSize < 4 ? 99 : ((unsigned long)m.args[0] << 24) | (m.args[1] << 16) | (m.args[2] << 8) | m.args[3];
}

// OpenMedia is answered when the host knows the result
static void TestOpenLater(Session *s, Host *h)
{
    string call = OpenCall();
    size_t before = h->sent.size();
    unsigned long first = s_request;

    h->later = true;
    s->Receive(CHANNEL_MEDIA, (const unsigned char *)call.data(), call.size());
    CHECK(h->sent.size() == before);
    s->OpenMediaDone(true);
    CHECK(h->sent.size() == before + 1 && LastResult(*h, first) == 0);
    s->OpenMediaDone(true);
    CHECK(h->sent.size() == before + 1);
    // Start: time, preroll, rate, bandwidth; the reply has the granted rate. Times in replies: 10 ms.
    CHECK(Call(s, h, CHANNEL_MEDIA, 1, 2, B32(0) + B32(2500) + B32(0) + B32(1) + B32(0x3F800000) + B32(0) + B32(0)) == B32(0) + B32(0x3F800000));
    CHECK(h->speed == 1000);
    CHECK(Call(s, h, CHANNEL_MEDIA, 1, 2, string(8, '\xFF') + B32(0) + B32(1) + B32(0xC0400000) + B32(0) + B32(0)) == B32(0) + B32(0xC0400000));
    CHECK(h->speed == -3000);
    CHECK(Call(s, h, CHANNEL_MEDIA, 1, 2, string(8, '\xFF') + B32(0) + B32(1) + B32(0x3F000000) + B32(0) + B32(0)) == B32(0) + B32(0x3F800000));
    CHECK(h->starts.size() == 3 && h->starts[0] == 2500 && h->starts[1] == -1);
    CHECK(Call(s, h, CHANNEL_MEDIA, 1, 5, "") == B32(0) + B32(0) + B32(27624));
    CHECK(Call(s, h, CHANNEL_MEDIA, 1, 6, "") == B32(0) + B32(0) + B32(1234));
    CHECK(Call(s, h, CHANNEL_MEDIA, 1, 3, "") == B32(0) && h->pauses == 1);
    CHECK(h->volume == 1000);
    before += 6;
    // A second call or CloseMedia ends the first one
    call = OpenCall();
    first = s_request;
    s->Receive(CHANNEL_MEDIA, (const unsigned char *)call.data(), call.size());
    call = OpenCall();
    s->Receive(CHANNEL_MEDIA, (const unsigned char *)call.data(), call.size());
    CHECK(h->sent.size() == before + 2 && LastResult(*h, first) != 0);
    call = B32(16) + string("\0\1", 2) + B32(DSLR_REQUEST) + B32(++s_request) + B32(1) + B32(1) + B32(0) + string(2, '\0');
    s->Receive(CHANNEL_MEDIA, (const unsigned char *)call.data(), call.size());
    CHECK(h->sent.size() == before + 4 && LastResult(*h, s_request) == 0 && h->closed == 1);
    h->later = false;
}

static bool LastIsFailure(const Host &h)
{
    DslrMessage m;

    return DslrParse((const unsigned char *)h.sent.back().data(), h.sent.back().size(), &m) != 0 &&
        m.call == DSLR_REQUEST && m.serviceHandle == 1 && m.functionHandle == 0 &&
        string((const char *)m.args, m.argsSize) == B32(0x80004005) + B32(2);
}

// The PC ignores events before Start, so a failure waits for it
static void TestFailure(Session *s, Host *h)
{
    const string args = B32(0) + B32(0) + B32(0) + B32(1) + B32(0x3F800000) + B32(0) + B32(0);
    string call, start;
    size_t n;
    int i;

    h->later = true;
    for (i = 0; i < 2; i++) {               // the second medium knows nothing of the first one
        call = OpenCall();
        s->Receive(CHANNEL_MEDIA, (const unsigned char *)call.data(), call.size());
        s->OpenMediaDone(true);
        n = h->sent.size();
        s->MediaEvent(MEDIA_DISCONNECTED);
        CHECK(h->sent.size() == n);
        start = B32(16) + string("\0\1", 2) + B32(DSLR_REQUEST) + B32(++s_request) + B32(1) + B32(2) +
            B32((unsigned long)args.size()) + string(2, '\0') + args;
        s->Receive(CHANNEL_MEDIA, (const unsigned char *)start.data(), start.size());
        CHECK(h->sent.size() == n + 2 && LastIsFailure(*h));
    }
    call = OpenCall();
    s->Receive(CHANNEL_MEDIA, (const unsigned char *)call.data(), call.size());
    s->OpenMediaDone(true);
    Call(s, h, CHANNEL_MEDIA, 1, 2, args);  // checks that there is only the reply
    n = h->sent.size();
    s->MediaEvent(MEDIA_DISCONNECTED);
    CHECK(h->sent.size() == n + 1 && LastIsFailure(*h));
    CHECK(Call(s, h, CHANNEL_MEDIA, 1, 1, "") == B32(0));     // CloseMedia
    h->later = false;
}

// We call the PC's event service
static void TestEvents(Session *s, Host *h)
{
    string call = B32(16) + string("\0\1", 2) + B32(DSLR_REQUEST) + B32(++s_request) + B32(1) + B32(8) + B32(32) +
        string(2, '\0') + string(16, 'c') + string(16, 'd'), answer;
    size_t n = h->sent.size();
    DslrMessage m;

    s->MediaEvent(MEDIA_ENDED);             // nobody listens
    CHECK(h->sent.size() == n);
    s->Receive(CHANNEL_MEDIA, (const unsigned char *)call.data(), call.size());
    CHECK(h->sent.size() == n + 2);
    if (h->sent.size() != n + 2) return;
    CHECK(DslrParse((const unsigned char *)h->sent[n].data(), h->sent[n].size(), &m) == h->sent[n].size());
    CHECK(m.call == DSLR_REQUEST && m.serviceHandle == 0 && m.functionHandle == 0 && m.argsSize == 36);
    CHECK(string((const char *)m.args, m.argsSize) == string(16, 'c') + string(16, 'd') + B32(1));
    answer = B32(8) + string("\0\1", 2) + B32(DSLR_RESPONSE) + B32(m.requestHandle) + B32(4) + string(2, '\0') + B32(0);
    s->Receive(CHANNEL_MEDIA, (const unsigned char *)answer.data(), answer.size());
    CHECK(h->sent.size() == n + 2 && h->log.back() == "avctrl: creating the event service answered: 0x00000000");
    s->MediaEvent(MEDIA_ENDED);
    CHECK(DslrParse((const unsigned char *)h->sent.back().data(), h->sent.back().size(), &m) != 0);
    CHECK(m.serviceHandle == 1 && m.functionHandle == 0 && string((const char *)m.args, m.argsSize) == B32(0) + B32(2));
    TestFailure(s, h);
}

static void TestSession()
{
    static const char session[] = "\xA3\x0D\xC6\x0E\x1E\x2C\x44\xF2\xBF\xD1\x17\xE5\x1C\x0C\xDF\x19";
    static const char caps[] = "\xEF\x22\xF4\x59\x6B\x7E\x48\xBA\x88\x38\xE2\xBE\xF8\x21\xDF\x3C";
    static const char control[] = "\x18\xC7\xC7\x08\xC5\x29\x46\x39\xA8\x46\x58\x47\xF3\x1B\x1E\x83";
    static const char properties[] = "\x07\x7B\xFD\x3A\x70\x28\x49\x13\xBD\x14\x53\x96\x3D\xC3\x77\x54";
    static const char rights[] = "\xB7\x07\xAF\x79\xCA\x99\x42\xD1\x8C\x60\x46\x9F\xE1\x12\x00\x1E";
    const string ok = B32(0), svc(16, 's'), unknown = B32(DSLR_E_INVALIDFUNCTION);
    SessionSettings settings;
    Session s;
    Host h;

    settings.caps = "RUI,BIG";
    settings.hostAddress = "10.0.0.2";
    s.Init(&h, settings);

    CHECK(Call(&s, &h, CHANNEL_SESSION, 0, 0, string(session, 16) + svc + B32(1)) == ok);
    CHECK(Call(&s, &h, CHANNEL_SESSION, 1, 3, "") == ok + B32(0) + B32(2177));
    CHECK(Call(&s, &h, CHANNEL_SESSION, 1, 4, string(1240, '\0')) == ok);
    CHECK(Call(&s, &h, CHANNEL_SESSION, 1, 4, B32(0x00010001) + B32(2) + B32(3) + B32(7) + B32(2) + B32(9) + B32(1) +
        B32(0x1D) + B32(0x32) + B32(0x15B)) == ok);
    CHECK(h.log.back() == "shortcuts: 7 = 1D 32; 9 = 15B");
    CHECK(Call(&s, &h, CHANNEL_SESSION, 1, 4, B32(1) + B32(0xFFFFFFFF) + B32(0xFFFFFFFF)) == ok);
    CHECK(Call(&s, &h, CHANNEL_SESSION, 1, 4, "") == ok);
    CHECK(Call(&s, &h, CHANNEL_SESSION, 1, 2, "") == ok && h.active == 1);
    CHECK(Call(&s, &h, CHANNEL_SESSION, 1, 1, B32(0)) == ok && s.Heartbeats() == 1);
    CHECK(Call(&s, &h, CHANNEL_SESSION, 1, 77, "") == unknown);
    CHECK(Call(&s, &h, CHANNEL_SESSION, 9, 1, "") == unknown);
    CHECK(Call(&s, &h, CHANNEL_SESSION, 1, 0, B32(15)) == ok && h.reason == 15);

    CHECK(Call(&s, &h, CHANNEL_DEVCAPS, 0, 0, string(caps, 16) + svc + B32(1)) == ok);
    CHECK(Call(&s, &h, CHANNEL_DEVCAPS, 1, 2, Name("RUI")) == ok + B32(1));
    CHECK(Call(&s, &h, CHANNEL_DEVCAPS, 1, 2, Name("GDI")) == ok + B32(0));
    CHECK(Call(&s, &h, CHANNEL_DEVCAPS, 1, 0, Name("NAM")) == ok + Name("McxClient"));
    CHECK(Call(&s, &h, CHANNEL_DEVCAPS, 1, 0, Name("ABC")) == B32(1) + B32(0));
    CHECK(Call(&s, &h, CHANNEL_DEVCAPS, 1, 0, B32(200) + "x") == unknown);
    CHECK(!s.HasCap("I,B") || s.HasCap("RUI"));

    CHECK(Call(&s, &h, CHANNEL_MEDIA, 0, 0, string(control, 16) + svc + B32(1)) == ok);
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 0, 0, string(properties, 16) + svc + B32(2)) == ok);
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 0, 0, string(rights, 16) + svc + B32(3)) == ok);
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 2, 0, Name("XspHostAddress")) == ok + Name("10.0.0.2"));
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 2, 3, Name("Volume") + B32(1000)) == ok);
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 2, 2, Name("Volume")) == ok + B32(1000));
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 2, 3, Name("Volume")) == unknown);
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 1, 0, Name("rtsp://x/") + B32(0) + B32(30)) != ok);
    CHECK(h.opened == 1);
    TestOpenLater(&s, &h);
    TestEvents(&s, &h);
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 1, 3, "") != ok);     // nothing is open
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 1, 6, "") == ok + string(8, '\0'));
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 3, 0, "x") == unknown);
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 0, 1, B32(2)) == ok);
    CHECK(Call(&s, &h, CHANNEL_MEDIA, 2, 0, Name("XspHostAddress")) == unknown);

    s.Receive(CHANNEL_MEDIA, (const unsigned char *)"garbage", 7);
}

//------------------------------------------------------------------------------

static bool s_big;

static string N32(unsigned long v)      // in the messages' byte order
{
    string s = B32(v);

    return s_big ? s : string(s.rbegin(), s.rend());
}

static string N16(unsigned long v)
{
    return s_big ? N32(v).substr(2) : N32(v).substr(0, 2);
}

static string Msg(long number, unsigned long subject, const string &body)
{
    return N32((unsigned long)(12 + body.size())) + N32((unsigned long)number) + N32(subject) + body;
}

static string Buffer(unsigned long id, unsigned long flags, const string &data)
{
    return B32(1) + B32(5) + B32(7) + B32(id) + B32(flags) + B32((unsigned long)data.size()) + data;
}

static string BatchOf(unsigned long before, const string *messages, int count)
{
    string s = B32(before) + B32(count != 0 ? 8 : 0);
    int i;

    for (i = 0; i < count; i++) {
        size_t end = s.size() + 4 + messages[i].size();
        s += B32(i + 1 < count ? (unsigned long)end : 0) + messages[i];
    }
    return s;
}

static string ClassMsg(const char *name, unsigned long id)
{
    string wide;

    for (; *name != 0; name++) wide += N16((unsigned char)*name);
    return Msg(2, 100, N16((unsigned long)wide.size()) + N16(20) + N32(id) + wide);
}

static unsigned long Count(const Splash &s, const char *name, long number)
{
    Splash::Counts::const_iterator it = s.MessageCounts().find(std::make_pair(string(name), number));

    return it == s.MessageCounts().end() ? 0 : it->second;
}

static void TestSplash(size_t chunk)
{
    const string hello = B32(12) + B32(0x00010006) + B32(0x19740721);
    const string info = B32(36) + B32(0x00010006) + B32(0x19740721) + B32(5) + B32(7) + B32(0) + B32(16) + B32(8) +
        B32(100);
    string first[4], second[3], third[8], back, init, all;
    Splash s;
    Host h;
    size_t i;

    first[0] = ClassMsg("Splash::Messaging::Context", 200);
    first[1] = ClassMsg("Splash::Visual", 201);
    init = Msg(3, 300, "");
    first[2] = Msg(1, 100, N32(201) + N32(300) + N16((unsigned long)init.size()) + N16(24) + init);
    back = Msg(0, 900, N32(1));
    first[3] = Msg(2, 200, N32(5) + N16((unsigned long)back.size()) + N16(20) + back);
    second[0] = Msg(12, 300, N32(0));
    second[1] = Msg(0, 100, N32(300));
    second[2] = Msg(0, 100, N32(400));
    all = "PREAMBLE" + info + Buffer(0, 1, BatchOf(0, first, 4)) +
        Buffer(400, 0, BatchOf(0, second, 1)) +         // data buffer that is a batch
        Buffer(0, 1, BatchOf(400, second + 1, 2)) + Buffer(0, 0, Msg(5, 201, "")) + B32(2) + "ignored";

    s.Init(&h, s_big);
    for (i = 0; i < all.size(); i += chunk)
        s.Receive((const unsigned char *)all.data() + i, chunk < all.size() - i ? chunk : all.size() - i);
    CHECK(h.errors.empty() && !s.HasFailed());
    CHECK(h.splash.size() == 2 && h.splash[0] == hello);
    CHECK(h.splash.size() == 2 && h.splash[1] == B32(1) + B32(7) + B32(5) + B32(0) + B32(0) +
        B32((unsigned long)back.size()) + back);
    CHECK(s.Buffers() == 4 && s.Messages() == 9);
    CHECK(Count(s, "Splash::Visual", 3) == 1 && Count(s, "Splash::Visual", 12) == 1);
    CHECK(Count(s, "Splash::Visual", 5) == 1 && Count(s, "Broker", 0) == 2);
    CHECK(s.Objects() == 0 && s.DataBytes() == 0);

    // Objects made by other objects, and an image that is used and given back
    third[0] = ClassMsg("Splash::Rendering::SurfacePool", 202);
    third[1] = ClassMsg("Splash::Rendering::Surface", 203);
    third[2] = ClassMsg("Splash::Rendering::Xenon::XeDevice", 204);
    third[3] = ClassMsg("Splash::Rendering::Rasterizer", 205);
    third[4] = Msg(5, 204, N32(500) + N32(0) + N32(0));
    third[5] = Msg(1, 500, N32(501));
    third[6] = Msg(0, 600, N32(3) + N32(1));
    third[7] = Msg(0, 205, N32(501) + N32(600) + string(32, '\0'));
    back = info + Buffer(600, 0, "pixels") + Buffer(0, 1, BatchOf(0, third, 8)) + Buffer(0, 0, Msg(3, 501, N32(0)));
    h.splash.clear();
    s.Init(&h, s_big);
    s.Receive((const unsigned char *)back.data(), back.size());
    CHECK(!s.HasFailed() && Count(s, "Splash::Rendering::Surface", 3) == 1 && s.Objects() == 2);
    CHECK(Count(s, "?", 0) == 0 && s.DataBytes() == 0);
    CHECK(h.splash.size() == 2 && h.splash[1] == B32(1) + B32(7) + B32(1) + B32(0) + B32(0) + B32(16) +
        Msg(0, 3, N32(600)));

    // Cut off or damaged data must neither crash nor read outside
    for (i = 0; i < all.size(); i++) {
        string bad = all;
        bad[i] = (char)(bad[i] ^ 0xFF);
        s.Init(&h, s_big);
        s.Receive((const unsigned char *)bad.data(), i);
        s.Init(&h, s_big);
        s.Receive((const unsigned char *)bad.data(), bad.size());
    }

    // A long chain of batches; the first one comes first
    string chain = info + Buffer(1000, 0, BatchOf(0, first, 3));
    for (i = 1; i < 300; i++) chain += Buffer((unsigned long)(1000 + i), 0, BatchOf((unsigned long)(999 + i), second, 1));
    chain += Buffer(0, 1, BatchOf(1299, second, 2));
    s.Init(&h, s_big);
    s.Receive((const unsigned char *)chain.data(), chain.size());
    CHECK(!s.HasFailed() && Count(s, "Splash::Visual", 12) == 300 && s.DataBytes() == 0 && s.Objects() == 0);

    // A buffer that names itself as its predecessor
    string self = Buffer(400, 0, BatchOf(400, second, 0));
    self = info + self + Buffer(0, 1, BatchOf(400, second, 0));
    s.Init(&h, s_big);
    s.Receive((const unsigned char *)self.data(), self.size());
    CHECK(s.HasFailed());
}

int main()
{
    TestSession();
    s_big = true;
    TestSplash(1);
    TestSplash(100000);
    s_big = false;
    TestSplash(7);
    printf(s_failed ? "test_session: %d check(s) FAILED\n" : "test_session: passed\n", s_failed);
    return s_failed != 0;
}
