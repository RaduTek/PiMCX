/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_netpages.cpp - tests for core\netpages: IP settings and the way to a Wi-Fi network
//
#include <stdio.h>
#include "../core/netpages.h"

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

class TestDevice : public NetworkDevice
{
public:
    TestDevice() : wifi(true), found(false), cancelled(false), searches(0), state(WIFI_IDLE) {}
    bool WiredConnected() { return true; }
    bool HasWifi() { return wifi; }
    IpSettings Ip(bool w) { return ip[w]; }
    void SetIp(bool w, const IpSettings &s) { ip[w] = s; }
    std::string WifiName() { return name; }
    void Search() { searches++; }
    bool Found(std::vector<WifiNetwork> *n) { if (found) *n = networks; return found; }
    void Connect(const std::string &n, const std::string &p) { to = n; password = p; state = WIFI_JOINING; }
    WifiState State() { return state; }
    void Cancel() { cancelled = true; }
    void Forget() { name = ""; }

    bool wifi, found, cancelled;
    int searches;
    WifiState state;
    IpSettings ip[2];
    std::vector<WifiNetwork> networks;
    std::string name, to, password;
};

static UiPage Settings(const NetworkPages &pages)
{
    UiPage p(UI_TABS, "settings", "");

    p.AddTab(1, "network");
    pages.AddSettings(&p);
    return p;
}

// The element with that text gets the focus, and Enter
static NetResult Press(Ui *ui, NetworkPages *pages, const char *text)
{
    UiPage p = ui->DialogOpen() ? ui->Dialog() : ui->Page();
    size_t i;
    int id;

    for (i = 0; i < p.elements.size() && (p.elements[i].text != text || !p.elements[i].enabled); i++) {}
    if (i == p.elements.size()) {
        printf("FAILED: there is no \"%s\"\n", text);
        s_failed++;
        return NET_NOT_MINE;
    }
    p.focus = p.elements[i].id;
    if (ui->DialogOpen()) ui->ShowDialog(p);
    else ui->Show(p, 1);
    id = ui->Key(UI_KEY_ENTER);
    return id == UI_NOTHING ? NET_DONE : pages->Choose(id);
}

static void Enter(Ui *ui, const char *text) { for (; *text != 0; text++) ui->Char(*text); }

static IpSettings Ip(const char *address, const char *mask, const char *gateway, const char *dns)
{
    IpSettings s;

    s.automatic = false;
    s.address = address;
    s.mask = mask;
    s.gateway = gateway;
    s.dns1 = dns;
    return s;
}

static void TestProblems(void)
{
    CHECK(IpProblem(IpSettings()) == NULL);
    CHECK(IpProblem(Ip("192.168.1.50", "255.255.255.0", "192.168.1.1", "8.8.8.8")) == NULL);
    CHECK(IpProblem(Ip("10.1.2.3", "255.0.0.0", "", "")) == NULL);
    CHECK(IpProblem(Ip("10.1.2.3", "255.255.254.0", "10.1.3.1", "")) == NULL);
    CHECK(IpProblem(Ip("192.168.1", "255.255.255.0", "", "")) != NULL);
    CHECK(IpProblem(Ip("192.168.1.", "255.255.255.0", "", "")) != NULL);
    CHECK(IpProblem(Ip("", "255.255.255.0", "", "")) != NULL);
    CHECK(IpProblem(Ip("192.168.1.300", "255.255.255.0", "", "")) != NULL);
    CHECK(IpProblem(Ip("192.168.1.50", "255.0.255.0", "", "")) != NULL);        // a hole
    CHECK(IpProblem(Ip("192.168.1.50", "0.0.0.0", "", "")) != NULL);
    CHECK(IpProblem(Ip("192.168.1.0", "255.255.255.0", "", "")) != NULL);       // the network
    CHECK(IpProblem(Ip("192.168.1.255", "255.255.255.0", "", "")) != NULL);     // all of it
    CHECK(IpProblem(Ip("127.0.0.1", "255.0.0.0", "", "")) != NULL);
    CHECK(IpProblem(Ip("224.0.0.5", "255.255.255.0", "", "")) != NULL);
    CHECK(IpProblem(Ip("192.168.1.50", "255.255.255.0", "192.168.2.1", "")) != NULL);
    CHECK(IpProblem(Ip("192.168.1.50", "255.255.255.0", "192.168.1.50", "")) != NULL);
    CHECK(IpProblem(Ip("192.168.1.50", "255.255.255.0", "", "8.8")) != NULL);
}

static void TestIp(void)
{
    TestText text;
    TestDevice device;
    Ui ui(&text);
    NetworkPages pages(&ui, &device);

    device.wifi = false;
    ui.Show(Settings(pages), 0);
    CHECK(pages.Choose(5) == NET_NOT_MINE);
    CHECK(Press(&ui, &pages, "IP settings") == NET_DONE && pages.Open());
    CHECK(!ui.Typing());
    CHECK(Press(&ui, &pages, "Manual") == NET_DONE);
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Typing());
    Enter(&ui, "192.168.1.50");
    CHECK(Press(&ui, &pages, "Save") == NET_DONE && ui.DialogOpen() && pages.Open());      // no mask
    CHECK(Press(&ui, &pages, "OK") == NET_DONE && !ui.DialogOpen() && device.ip[0].automatic);
    // To Automatic and back: what was entered is still there
    CHECK(Press(&ui, &pages, "Automatic (DHCP)") == NET_DONE);
    CHECK(Press(&ui, &pages, "Manual") == NET_DONE);
    ui.Key(UI_KEY_DOWN);
    ui.Key(UI_KEY_ENTER);
    Enter(&ui, "255.255.255.0");
    CHECK(Press(&ui, &pages, "Save") == NET_CLOSED && !pages.Open() && pages.Origin() != 0);
    CHECK(!device.ip[0].automatic && device.ip[0].address == "192.168.1.50" && device.ip[0].mask == "255.255.255.0");
    // Cancel changes nothing
    ui.Show(Settings(pages), -1);
    Press(&ui, &pages, "IP settings");
    Press(&ui, &pages, "Automatic (DHCP)");
    CHECK(Press(&ui, &pages, "Cancel") == NET_CLOSED && !device.ip[0].automatic);
}

static void TestWifi(void)
{
    static const char *const NAMES[] = { "b", "a", "c", "d", "e", "f", "g" };
    TestText text;
    TestDevice device;
    Ui ui(&text);
    NetworkPages pages(&ui, &device);
    size_t i;

    for (i = 0; i < 7; i++) {
        WifiNetwork n;
        n.name = NAMES[i];
        n.signal = i == 1 ? 90 : 80 - (int)i * 10;
        n.secured = i != 2;
        device.networks.push_back(n);
    }
    ui.Show(Settings(pages), 0);
    CHECK(Press(&ui, &pages, "Connect to a network") == NET_DONE && device.searches == 1);
    CHECK(!pages.Tick());
    device.found = true;
    CHECK(pages.Tick() && !pages.Tick());
    CHECK(ui.Page().elements[0].text == "a");           // the strongest
    Press(&ui, &pages, "More networks");
    CHECK(ui.Page().elements[0].text == "g");
    Press(&ui, &pages, "Back to the strongest");
    CHECK(Press(&ui, &pages, "a") == NET_DONE && ui.Typing());
    // Too short, then wrong, then right
    Enter(&ui, "1234567");
    Press(&ui, &pages, "Connect");
    CHECK(ui.DialogOpen() && device.to.empty());
    Press(&ui, &pages, "OK");
    Enter(&ui, "8");
    Press(&ui, &pages, "Show the password");
    CHECK(ui.Page().elements[0].value == "12345678" && ui.Page().elements[0].type == UI_SECRET);
    Press(&ui, &pages, "Connect");
    CHECK(device.to == "a" && device.password == "12345678" && !pages.Tick());
    device.state = WIFI_WRONG_PASSWORD;
    CHECK(pages.Tick());
    Press(&ui, &pages, "Try again");
    CHECK(ui.Typing() && ui.Page().elements[0].value == "12345678");
    Enter(&ui, "9");
    Press(&ui, &pages, "Connect");
    CHECK(device.password == "123456789");
    device.state = WIFI_GETTING_ADDRESS;
    CHECK(pages.Tick() && !pages.Tick());
    device.state = WIFI_CONNECTED;
    device.name = "a";
    CHECK(pages.Tick());
    CHECK(Press(&ui, &pages, "Finish") == NET_CLOSED && !pages.Open());
    // Forget it
    ui.Show(Settings(pages), -1);
    CHECK(Press(&ui, &pages, "Forget this network") == NET_DONE && ui.DialogOpen());
    CHECK(Press(&ui, &pages, "No") == NET_DONE && device.name == "a");
    Press(&ui, &pages, "Forget this network");
    CHECK(Press(&ui, &pages, "Yes") == NET_CHANGED && device.name.empty());
    // An open one needs no password; cancelled
    ui.Show(Settings(pages), 0);
    Press(&ui, &pages, "Connect to a network");
    CHECK(pages.Tick());
    Press(&ui, &pages, "c");
    CHECK(device.to == "c" && device.password.empty());
    Press(&ui, &pages, "Cancel");
    CHECK(device.cancelled && pages.Open());
    // One that hides its name
    Press(&ui, &pages, "Network that is not in the list");
    Press(&ui, &pages, "Next");
    CHECK(ui.DialogOpen());
    Press(&ui, &pages, "OK");
    Enter(&ui, "My hidden");
    Press(&ui, &pages, "Next");
    CHECK(ui.Typing() && ui.Page().elements[0].value.empty());
    Press(&ui, &pages, "Back");
    CHECK(ui.Page().elements[0].value == "My hidden");
    Press(&ui, &pages, "Next");
    Enter(&ui, "password");
    Press(&ui, &pages, "Connect");
    CHECK(device.to == "My hidden" && device.password == "password");
    device.state = WIFI_NOT_FOUND;
    CHECK(pages.Tick());
    CHECK(pages.Choose(UI_BACK) == NET_DONE && pages.Choose(UI_BACK) == NET_CLOSED);
    // Nothing found
    device.networks.clear();
    ui.Show(Settings(pages), -1);
    Press(&ui, &pages, "Connect to a network");
    CHECK(pages.Tick());
    Press(&ui, &pages, "Search again");
    CHECK(device.searches == 4);
}

int main(void)
{
    TestProblems();
    TestIp();
    TestWifi();
    if (s_failed == 0) printf("netpages: all tests passed\n");
    return s_failed != 0;
}
