/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_flow.cpp - tests for core\setupflow: which page follows which. Windows would want to
// elevate a program with "setup" in its name
//
#include "../core/setupflow.h"
#include <stdio.h>

static int s_failed;

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

class TestText : public UiText
{
public:
    RasterImage *Render(const std::string &, int size, bool, int)
    {
        RasterImage *image = new RasterImage;
        image->width = image->height = size;
        image->opaque = false;
        image->pixels.assign((size_t)size * size, 0xFFFFFFFFu);
        return image;
    }
};

class TestDevice : public SetupDevice, public NetworkDevice
{
public:
    TestDevice() : cable(true)
    {
        settings.output = SOUND_AUTOMATIC;
        settings.menuSounds = settings.autoConnect = settings.graphics = true;
        settings.lines = 720;
        settings.skipKeys = false;
    }
    NetworkDevice *Network() { return this; }
    SetupSettings Settings() { return settings; }
    void SetSettings(const SetupSettings &s) { settings = s; }
    std::string Pc() { return pc; }
    std::string About() { return "about"; }
    std::string Screen() { return "1 x 1"; }
    bool CanExit() { return true; }
    void Do(SetupAction a) { done += (char)('a' + a); if (a == DO_FORGET) pc = ""; }

    bool WiredConnected() { return cable; }
    bool HasWifi() { return false; }
    IpSettings Ip(bool) { return ip; }
    void SetIp(bool, const IpSettings &s) { ip = s; }
    std::string WifiName() { return ""; }
    void Search() {}
    bool Found(std::vector<WifiNetwork> *) { return false; }
    void Connect(const std::string &, const std::string &) {}
    WifiState State() { return WIFI_IDLE; }
    void Cancel() {}
    void Forget() {}

    // Whether exactly this was done since the last call
    bool Did(SetupAction a) { bool r = done == std::string(1, (char)('a' + a)); done = ""; return r; }
    bool DidNothing() { bool r = done.empty(); done = ""; return r; }

    std::string pc, done;
    SetupSettings settings;
    IpSettings ip;
    bool cable;
};

static bool Shows(const SetupFlow &f, const char *heading) { return f.ui.Page().heading == heading; }

// The start screen, with this text ("": only its buttons)
static bool Starts(const SetupFlow &f, const char *text)
{
    const UiPage &p = f.ui.Page();

    return p.style == UI_START && (*text == 0 ? p.elements[0].text == "Connect" && p.elements[1].text == "Settings" && p.elements.size() == 2 :
        p.elements[0].text == text);
}

static bool HasText(const SetupFlow &f, const char *part)
{
    size_t i;

    for (i = 0; i < f.ui.Page().elements.size(); i++) if (f.ui.Page().elements[i].text.find(part) != std::string::npos) return true;
    return false;
}

static void Press(SetupFlow *f, const char *text)
{
    UiPage p = f->ui.DialogOpen() ? f->ui.Dialog() : f->ui.Page();
    size_t i;

    for (i = 0; i < p.elements.size() && (p.elements[i].text != text || p.elements[i].id == 0); i++) {}
    if (i == p.elements.size()) {
        printf("FAILED: there is no \"%s\"\n", text);
        s_failed++;
        return;
    }
    p.focus = p.elements[i].id;
    if (p.elements[i].tab >= 0) p.tab = p.elements[i].tab;
    if (f->ui.DialogOpen()) f->ui.ShowDialog(p);
    else f->ui.Show(p, 1);
    f->Key(UI_KEY_ENTER);
}

static void TestFirstStart(void)
{
    TestText text;
    TestDevice d;
    SetupFlow f(&text, &d);

    f.Tick(1000);
    f.Event(EVENT_START, "", 0);
    CHECK(Shows(f, "Welcome") && d.DidNothing());
    Press(&f, "Next");
    CHECK(Shows(f, "Looking for the network") && d.DidNothing());       // it waits for a PC anyway
    f.Event(EVENT_NO_NETWORK, "", 0);
    CHECK(Shows(f, "Looking for the network"));
    f.Event(EVENT_KEY, "1234 5678", 0);
    CHECK(!HasText(f, "replaces"));
    CHECK(Shows(f, "Enter this key on your PC") && f.ui.Page().elements[1].text == "1234 5678");
    // A look at the settings; the key is still there
    Press(&f, "Settings");
    f.Key(UI_KEY_BACK);
    CHECK(Shows(f, "Welcome"));
    Press(&f, "Next");
    CHECK(Shows(f, "Enter this key on your PC"));
    f.Event(EVENT_KEY, "", 0);
    CHECK(Shows(f, "Your PC has accepted this device"));
    d.pc = "10.0.0.2";
    f.Event(EVENT_CREDENTIALS, "", 0);
    CHECK(Shows(f, "Connecting to your PC") && d.Did(DO_CONNECT));
    CHECK(!HasText(f, "first time"));
    f.Event(EVENT_PHASE, "", PHASE_SIGN_IN);
    CHECK(Shows(f, "Starting Media Center") && HasText(f, "first time"));
    f.Event(EVENT_PHASE, "", PHASE_MEDIA_CENTER);
    CHECK(Shows(f, "Starting Media Center") && HasText(f, "first time"));
    // Again after a failure, until it has worked
    f.Event(EVENT_ENDED, "x", END_OTHER);
    Press(&f, "Try again");
    f.Event(EVENT_PHASE, "", PHASE_MEDIA_CENTER);
    CHECK(d.Did(DO_CONNECT) && HasText(f, "first time"));
    f.Event(EVENT_ENDED, "", END_LOST);
    Press(&f, "Try again");
    f.Event(EVENT_PHASE, "", PHASE_MEDIA_CENTER);
    CHECK(d.Did(DO_CONNECT) && Shows(f, "Starting Media Center") && !HasText(f, "first time"));
    f.Event(EVENT_ENDED, "", END_CLOSED);
    CHECK(Starts(f, "Media Center was closed") && d.DidNothing());
}

static void TestNoIdentity(void)
{
    TestText text;
    TestDevice d;
    SetupFlow f(&text, &d);

    f.Event(EVENT_START, "", 0);
    f.Event(EVENT_NO_IDENTITY, "", 0);
    CHECK(Shows(f, "Prepare the SD card on your PC first"));
    Press(&f, "Settings");
    f.Key(UI_KEY_BACK);
    CHECK(Shows(f, "Prepare the SD card on your PC first"));
    CHECK(!HasText(f, "Power off"));
    Press(&f, "Settings");
    Press(&f, "Power off");
    CHECK(f.ui.DialogOpen() && d.DidNothing());
    Press(&f, "Yes");
    CHECK(d.Did(DO_POWER_OFF));
    f.Key(UI_KEY_BACK);
    // A PC is known, but the files are gone
    d.pc = "10.0.0.2";
    f.Event(EVENT_START, "", 0);
    f.Event(EVENT_ENDED, "", END_REFUSED);
    d.DidNothing();
    Press(&f, "Set up again");
    CHECK(Shows(f, "Prepare the SD card on your PC first") && d.DidNothing());
}

static void TestConnection(void)
{
    TestText text;
    TestDevice d;
    SetupFlow f(&text, &d);

    d.pc = "10.0.0.2";
    f.Tick(1000);
    f.Event(EVENT_START, "", 0);
    CHECK(Starts(f, "Connecting to your PC") && d.Did(DO_CONNECT));
    f.Event(EVENT_PHASE, "", PHASE_NETWORK);
    CHECK(Starts(f, "Waiting for the network"));
    f.Event(EVENT_PHASE, "", PHASE_PC);
    CHECK(Starts(f, "Connecting to your PC"));
    f.Event(EVENT_PHASE, "", PHASE_SIGN_IN);
    CHECK(Starts(f, "Signing in"));
    f.Event(EVENT_PHASE, "", PHASE_MEDIA_CENTER);
    CHECK(Starts(f, "Starting Media Center") && !HasText(f, "first time"));
    f.Event(EVENT_ENDED, "", END_NO_ANSWER);
    CHECK(Shows(f, "The PC does not answer"));
    // By itself after a while, but not while somebody uses the remote
    f.Tick(25000);
    f.Key(UI_KEY_LEFT);
    f.Tick(32000);
    CHECK(d.DidNothing());
    f.Tick(56000);
    CHECK(d.Did(DO_CONNECT) && Shows(f, "Connecting to your PC"));
    // The PC is back earlier
    f.Event(EVENT_ENDED, "", END_NO_ANSWER);
    f.Event(EVENT_CREDENTIALS, "", 0);
    CHECK(d.Did(DO_CONNECT));
    f.Event(EVENT_ENDED, "", END_LOST);
    f.Tick(62000);
    CHECK(d.Did(DO_CONNECT));
    // The network is back, which matters only if it was the reason
    f.Event(EVENT_NETWORK, "", 0);
    CHECK(d.DidNothing());
    f.Event(EVENT_ENDED, "", END_NO_ANSWER);
    f.Event(EVENT_NETWORK, "", 0);
    CHECK(d.Did(DO_CONNECT) && Shows(f, "Connecting to your PC"));
    // Cancelled: what comes later does not matter
    Press(&f, "Cancel");
    CHECK(d.Did(DO_DISCONNECT) && Starts(f, ""));
    f.Event(EVENT_ENDED, "", END_LOST);
    f.Event(EVENT_CREDENTIALS, "", 0);
    f.Tick(200000);
    CHECK(d.DidNothing() && Starts(f, ""));
    // Back cancels, too, where there is no button
    Press(&f, "Connect");
    CHECK(d.Did(DO_CONNECT) && Starts(f, "Connecting to your PC"));
    f.Key(UI_KEY_BACK);
    CHECK(d.Did(DO_DISCONNECT) && Starts(f, ""));
    // Refused: a new key
    Press(&f, "Connect");
    CHECK(d.Did(DO_CONNECT));
    f.Event(EVENT_ENDED, "", END_REFUSED);
    f.Event(EVENT_NETWORK, "", 0);
    f.Tick(300000);
    CHECK(d.DidNothing());
    f.Event(EVENT_CREDENTIALS, "", 0);              // the PC may have started again: it sends new ones then
    CHECK(d.Did(DO_CONNECT));
    f.Event(EVENT_ENDED, "", END_REFUSED);
    Press(&f, "Set up again");
    CHECK(d.Did(DO_PAIR) && Shows(f, "Looking for the network"));
    f.Event(EVENT_KEY, "1", 0);
    CHECK(HasText(f, "replaces 10.0.0.2"));
    Press(&f, "Cancel");
    CHECK(d.Did(DO_KEEP_PC) && Starts(f, ""));
    f.Event(EVENT_KEY, "", 0);
    CHECK(Starts(f, ""));
}

static void TestSettings(void)
{
    TestText text;
    TestDevice d;
    SetupFlow f(&text, &d);

    d.pc = "10.0.0.2";
    d.settings.autoConnect = false;
    f.Tick(1000);
    f.Event(EVENT_START, "", 0);
    CHECK(Starts(f, "") && d.DidNothing());
    Press(&f, "Settings");
    Press(&f, "Connect when the device starts");
    CHECK(d.settings.autoConnect && d.settings.menuSounds && d.settings.graphics && d.settings.output == SOUND_AUTOMATIC);
    Press(&f, "Headphone jack");
    CHECK(d.settings.output == SOUND_JACK && d.settings.autoConnect);
    Press(&f, "Play sounds when moving through menus");
    CHECK(!d.settings.menuSounds);
    CHECK(d.settings.lines == 720);
    Press(&f, "1920 x 1080, sharpest");
    CHECK(d.settings.lines == 1080 && d.settings.output == SOUND_JACK && d.settings.graphics);
    d.settings.lines = 600;                         // by hand: stays with other changes
    f.Key(UI_KEY_BACK);
    Press(&f, "Settings");
    Press(&f, "Draw Media Center with the graphics processor");
    CHECK(d.settings.lines == 600 && !d.settings.graphics && !d.settings.skipKeys);
    Press(&f, "Skip 10 seconds back or 30 seconds forward");
    CHECK(d.settings.skipKeys && d.settings.lines == 600);
    Press(&f, "Keep going until Play, faster with each press");
    CHECK(!d.settings.skipKeys);
    Press(&f, "Skip 10 seconds back or 30 seconds forward");
    Press(&f, "HDMI");
    CHECK(d.settings.skipKeys);
    // Not interrupted
    f.Event(EVENT_CREDENTIALS, "", 0);
    CHECK(d.DidNothing());
    // The cable is pulled out: seen without leaving the tab
    CHECK(f.ui.Page().tab == 2);
    d.cable = false;
    f.Tick(4000);
    CHECK(f.ui.Page().tab == 2 && f.ui.Page().elements[5].text == "Wired network: no cable");
    // Remote
    Press(&f, "Test the buttons");
    CHECK(d.Did(DO_TEST_REMOTE));
    f.Event(EVENT_BUTTON, "Guide", 0);
    CHECK(f.ui.Page().elements[1].text == "Guide");
    f.Event(EVENT_BUTTON, "Back", 1);
    f.Event(EVENT_BUTTON, "OK", 0);
    f.Event(EVENT_BUTTON, "Back", 1);
    CHECK(d.DidNothing());
    f.Event(EVENT_BUTTON, "Back", 1);
    CHECK(d.Did(DO_END_TEST) && f.ui.Page().tab == 4);
    // IP settings and back
    Press(&f, "IP settings");
    f.Key(UI_KEY_BACK);
    CHECK(f.ui.Page().tab == 1);
    Press(&f, "Forget this PC");
    f.Key(UI_KEY_BACK);
    CHECK(d.DidNothing() && !f.ui.DialogOpen());
    Press(&f, "Forget this PC");
    Press(&f, "Yes");
    CHECK(d.Did(DO_FORGET) && Shows(f, "Welcome"));
}

int main(void)
{
    TestFirstStart();
    TestNoIdentity();
    TestConnection();
    TestSettings();
    if (s_failed == 0) printf("setupflow: all tests passed\n");
    return s_failed != 0;
}
