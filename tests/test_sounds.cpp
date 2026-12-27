/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_sounds.cpp - tests for core\sounds, with messages like those of a real
// Media Center, and for core\remote
//
#include <stdio.h>
#include <string.h>
#include <vector>
#include "../core/remote.h"
#include "../core/sounds.h"

using std::string;

static int s_failed;
static bool s_big;

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

static string B32(unsigned long v)
{
    string s;
    int i;

    for (i = 24; i >= 0; i -= 8) s += (char)(v >> i);
    return s;
}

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

static string Buffer(unsigned long id, const string &data)      // a message, or data with an ID
{
    return B32(1) + B32(5) + B32(7) + B32(id) + B32(0) + B32((unsigned long)data.size()) + data;
}

static string ClassMsg(const char *name, unsigned long id)
{
    string wide;

    for (; *name != 0; name++) wide += N16((unsigned char)*name);
    return Buffer(0, Msg(2, 100, N16((unsigned long)wide.size()) + N16(20) + N32(id) + wide));
}

class Host : public SplashHost, public SoundHost
{
public:
    std::vector<string> played, sent;
    int errors;
    SoundFormat format;

    Host() : errors(0) {}
    void SendSplash(const string &data) { sent.push_back(data); }
    void OnSplashLog(const string &text) { if (text.compare(0, 5, "ERROR") == 0) errors++; }
    void OnPlaySound(const SoundFormat &f, const string &samples) { format = f; played.push_back(samples); }
};

static string CreateBuffer(unsigned long id, unsigned long tag, unsigned long bits, unsigned long size)
{
    return Buffer(0, Msg(1, 300, N32(id) + N16(tag) + N16(2) + N32(44100) + N32(176400) + N16(bits / 4) + N16(bits) +
        N32(0) + N32(size) + N32(7) + N32(1)));
}

static void TestSounds()
{
    const string info = B32(36) + B32(0x00010006) + B32(0x19740721) + B32(5) + B32(7) + B32(0) + B32(16) + B32(8) +
        B32(100);
    const string play = Buffer(0, Msg(0, 300, N32(401) + N32(400))) + Buffer(0, Msg(1, 401, "")) +
        Buffer(0, Msg(0, 100, N32(401)));
    // Two samples of two channels, and one byte too many
    const string data = N16(0x1234) + N16(0xFFFE) + N16(1) + N16(0x8000) + "x";
    const string expected = string("\x34\x12\xFE\xFF\x01\x00\x00\x80", 8);
    string all = info + ClassMsg("Splash::Rendering::SoundBuffer", 201) + ClassMsg("Splash::Rendering::Sound", 202) +
        ClassMsg("Splash::Rendering::Xenon::XAudSoundDevice", 203);
    const string init = Msg(6, 300, "");
    Splash s;
    Sounds sounds;
    Host h;
    size_t i;

    all += Buffer(0, Msg(1, 100, N32(203) + N32(300) + N16((unsigned long)init.size()) + N16(24) + init));
    all += CreateBuffer(400, 1, 16, 8);
    all += play;                                                        // nothing loaded yet
    all += Buffer(500, data) + Buffer(0, Msg(0, 500, N32(3) + N32(1))) + Buffer(0, Msg(0, 400, N32(500)));
    all += play + play;
    all += Buffer(0, Msg(0, 300, N32(402) + N32(999))) + Buffer(0, Msg(1, 402, ""));      // no such buffer
    all += Buffer(0, Msg(0, 100, N32(400))) + play;                     // destroyed

    sounds.Init(&h, &h);
    s.Init(&h, s_big);
    s.SetSink(NULL, &sounds);
    s.Receive((const unsigned char *)all.data(), all.size());
    CHECK(!s.HasFailed() && h.errors == 0);
    CHECK(h.played.size() == 2 && sounds.Played() == 2);
    CHECK(h.played.size() == 2 && h.played[0] == expected && h.played[1] == expected);
    CHECK(h.format.channels == 2 && h.format.rate == 44100);
    CHECK(sounds.Buffers() == 0 && s.DataBytes() == 0);
    CHECK(h.sent.size() == 2);                                          // handshake, data given back

    // A format that is not supported is reported and not played
    all = CreateBuffer(400, 0x161, 16, 8) + Buffer(500, data) + Buffer(0, Msg(0, 400, N32(500))) + play +
        CreateBuffer(400, 1, 8, 8) + play;
    s.Receive((const unsigned char *)all.data(), all.size());
    CHECK(h.errors == 2 && h.played.size() == 2 && !s.HasFailed());

    // Messages that are cut off
    for (i = 12; i < 48; i++) {
        string cut = Msg(1, 300, string(i - 12, '\1'));
        cut = Buffer(0, cut);
        s.Receive((const unsigned char *)cut.data(), cut.size());
        if (s.HasFailed()) {
            s.Init(&h, s_big);
            s.SetSink(NULL, &sounds);
        }
    }
}

static void TestRemote()
{
    const RemoteButton *b, *other;
    int i, k;

    for (i = 0; (b = RemoteAt(i)) != NULL; i++) {
        CHECK(RemoteFindCommand(b->command) == b);      // no code twice
        // Same keys only for buttons that mean the same
        for (k = 0; k < i && b->codes[0] != 0; k++) {
            other = RemoteAt(k);
            if (memcmp(b->codes, other->codes, sizeof(b->codes)) == 0)
                CHECK((b->command == 0x22 && other->command == 0x0B) || (b->command == 0x6E && other->command == 0x16));
        }
    }
    CHECK(i > 0 && RemoteAt(-1) == NULL && RemoteFindCommand(0xFF) == NULL);
    CHECK(RemoteFindKey(0x5B) == RemoteFindCommand(0x0D) && RemoteFindKey(0x5C) == RemoteFindKey(0x5B));
    CHECK(RemoteFindKey(0x26) == NULL && RemoteFindKey(0) == NULL && RemoteFindKey(0x0D) == NULL);
    CHECK(RemoteFindKey(0xB0) != NULL && RemoteFindKey(0xB0)->codes[0] == 0x119);
    CHECK(RemoteFindKey(0x5F) != NULL && RemoteFindKey(0x5F)->command == REMOTE_POWER);
    CHECK(RemoteFindKey(0x7C) == RemoteFindCommand(0x15) && RemoteFindKey(0x7D) == RemoteFindCommand(0x14));
    CHECK(RemoteFindCommand(0x10)->codes[0] == 0);      // volume: left to CE
}

int main()
{
    s_big = true;
    TestSounds();
    s_big = false;
    TestSounds();
    TestRemote();
    printf(s_failed ? "test_sounds: %d check(s) FAILED\n" : "test_sounds: passed\n", s_failed);
    return s_failed != 0;
}
