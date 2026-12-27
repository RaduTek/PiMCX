/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// uiexample.cpp - example pages, see uiexample.h
//
#include "uiexample.h"

enum { ID_NEXT = 1, ID_BACK, ID_CANCEL, ID_YES, ID_NO, ID_PC,
    ID_AUTO, ID_HDMI, ID_JACK, ID_UISOUNDS, ID_RETRY,
    ID_TAB_PC, ID_TAB_NETWORK, ID_TAB_SOUND, ID_TAB_PICTURE, ID_TAB_REMOTE, ID_TAB_ABOUT, ID_TAB_POWER, ID_FORGET, ID_OTHER };

#define TAB_NETWORK     1           // its place

UiPage UiExample::Page(int example) const
{
    UiPage p;

    switch (example) {
    case EXAMPLE_WELCOME:
        p = UiPage(UI_WIZARD, "Setup", "Welcome");
        p.symbol = UI_ARROW;
        p.AddBody("This device shows Windows Media Center from a PC in your home on this TV.");
        p.AddBody("You need a PC with Windows Media Center on the same network. Turn it on and sign in before you continue.");
        p.AddCommand(ID_NEXT, "Next");
        break;
    case EXAMPLE_NETWORK:
        p = UiPage(UI_WIZARD, "Setup", "Looking for the network");
        p.AddBody("Connect a network cable to this device if you have not done so yet.");
        p.AddBusy("Waiting for an address");
        p.AddCommand(ID_BACK, "Back");
        p.AddCommand(ID_NEXT, "Next");
        p.focus = ID_NEXT;
        break;
    case EXAMPLE_KEY:
        p = UiPage(UI_WIZARD, "Setup", "Enter this key on your PC");
        p.AddBody("On the PC, open Windows Media Center and choose Tasks, then add extender. Type this key when it asks for it:");
        p.AddCode("1234 5678");
        p.AddBusy("Waiting for the PC");
        p.AddCommand(ID_BACK, "Back");
        p.AddCommand(ID_NEXT, "Next");
        p.focus = ID_NEXT;
        break;
    case EXAMPLE_DONE:
        p = UiPage(UI_WIZARD, "Setup", "You are ready");
        p.symbol = UI_CHECK;
        p.AddBody("This device is connected to LIVINGROOM-PC and starts Media Center by itself from now on.");
        p.AddCommand(ID_NEXT, "Finish");
        break;
    case EXAMPLE_FAILED:
        p = UiPage(UI_WIZARD, "Connection", "The PC does not answer");
        p.symbol = UI_WARNING;
        p.AddBody("LIVINGROOM-PC cannot be reached. It may be turned off or asleep, or not on this network.");
        p.AddRadio(ID_AUTO, "Keep trying", true);
        p.AddRadio(ID_JACK, "Connect to another PC", false);
        p.AddCommand(ID_BACK, "Settings");
        p.AddCommand(ID_NEXT, "Continue", false);
        break;
    case EXAMPLE_TABS:
        p = UiPage(UI_TABS, "settings", "");
        p.AddTab(ID_TAB_PC, "extender");
        p.AddItem(ID_PC, "PC", "LIVINGROOM-PC");
        p.AddItem(ID_RETRY, "Connect now");
        p.AddCheck(100, "Connect when the device starts", true);
        p.AddItem(ID_OTHER, "Set up another PC");
        p.AddItem(ID_FORGET, "Forget this PC");
        p.AddTab(ID_TAB_NETWORK, "network");
        m_network.AddSettings(&p);
        p.AddTab(ID_TAB_SOUND, "sound");
        p.AddBody("Play sound through");
        p.AddRadio(ID_AUTO, "HDMI if the TV supports it, otherwise the jack", true);
        p.AddRadio(ID_HDMI, "HDMI", false);
        p.AddRadio(ID_JACK, "Headphone jack", false);
        p.AddBody("Menus");
        p.AddCheck(ID_UISOUNDS, "Play sounds when moving through menus", true);
        p.AddTab(ID_TAB_PICTURE, "picture");
        p.AddBody("Resolution of the TV");
        p.AddRadio(120, "Automatic", true);
        p.AddRadio(121, "1920 x 1080, 60 Hz", false);
        p.AddRadio(122, "1920 x 1080, 50 Hz", false);
        p.AddRadio(123, "1280 x 720, 60 Hz", false);
        p.AddRadio(124, "1280 x 720, 50 Hz", false);
        p.AddBody("Size of the picture");
        p.AddCheck(130, "The TV cuts off the edges", false);
        p.AddItem(131, "Adjust the edges");
        p.AddBody("Drawing");
        p.AddCheck(132, "Use the graphics processor", true);
        p.AddCheck(133, "Animations", true);
        p.AddItem(134, "Show a test picture");
        p.AddTab(ID_TAB_REMOTE, "remote");
        p.AddItem(140, "Test the buttons");
        p.AddCheck(141, "Infrared receiver", true);
        p.AddTab(ID_TAB_ABOUT, "about");
        p.AddBody("PiMCX\nMedia Center Extender for the Raspberry Pi");
        p.AddBody("This page has only text, so that nothing on it can be chosen.");
        p.AddTab(ID_TAB_POWER, "power");
        p.AddItem(150, "Restart");
        p.AddItem(151, "Power off");
        break;
    case EXAMPLE_FORGET:
        p = UiPage(UI_DIALOG, "", "FORGET THIS PC");
        p.AddBody("This device will no longer connect to LIVINGROOM-PC. To use it again you have to enter a new key. Do you want to go on?");
        p.AddCommand(ID_YES, "Yes");
        p.AddCommand(ID_NO, "No");
        p.focus = ID_NO;
        break;
    }
    return p;
}

ExampleDevice::ExampleDevice() : now(0), m_start(0)
{
    m_ip[0].address = "192.168.1.50";
    m_ip[1].address = "192.168.1.51";
    m_ip[0].mask = m_ip[1].mask = "255.255.255.0";
    m_ip[0].gateway = m_ip[1].gateway = m_ip[0].dns1 = m_ip[1].dns1 = "192.168.1.1";
}

void ExampleDevice::SetIp(bool wifi, const IpSettings &settings)
{
    IpSettings &ip = m_ip[wifi ? 1 : 0];

    ip = settings;
    if (ip.automatic) ip.address = wifi ? "192.168.1.51" : "192.168.1.50";
}

bool ExampleDevice::Found(std::vector<WifiNetwork> *networks)
{
    static const struct { const char *name; int signal; bool secured; } NETWORKS[] = {
        { "Kitchen", 42, true }, { "HomeNet", 91, true }, { "HomeNet 5G", 74, true }, { "Guests", 66, false }, { "Printer", 38, true },
        { "Far away", 8, true }, { "Second floor", 27, true }, { "Garden", 15, false }
    };
    WifiNetwork n;
    size_t i;

    if (now - m_start < 2500) return false;
    networks->clear();
    for (i = 0; i < sizeof(NETWORKS) / sizeof(NETWORKS[0]); i++) {
        n.name = NETWORKS[i].name;
        n.signal = NETWORKS[i].signal;
        n.secured = NETWORKS[i].secured;
        networks->push_back(n);
    }
    return true;
}

void ExampleDevice::Connect(const std::string &name, const std::string &password)
{
    m_start = now;
    m_joining = name;
    m_password = password;
}

WifiState ExampleDevice::State()
{
    if (m_joining.empty()) return WIFI_IDLE;
    if (now - m_start < 1800) return WIFI_JOINING;
    if (m_joining == "Far away") return WIFI_NOT_FOUND;
    if (m_password == "wrongpassword") return WIFI_WRONG_PASSWORD;
    if (now - m_start < 3300) return WIFI_GETTING_ADDRESS;
    m_name = m_joining;
    return WIFI_CONNECTED;
}

UiExample::UiExample(UiText *text) : ui(text), m_network(&ui, &m_device), m_example(EXAMPLE_WELCOME)
{
    ui.Show(Page(m_example), 0);
}

void UiExample::Go(int example, int direction)
{
    if (example < 0 || example >= EXAMPLE_FORGET || ui.DialogOpen() || m_network.Open()) return;
    m_example = example;
    ui.Show(Page(example), direction);
}

bool UiExample::Tick(unsigned long ms)
{
    ui.Tick(ms);
    m_device.now = ms;
    m_network.Tick();
    return ui.Tick(ms);
}

void UiExample::Key(UiKey key) { Chosen(ui.Key(key)); }

bool UiExample::Char(char c)
{
    if (!ui.Typing()) return false;
    Chosen(ui.Char(c));
    return true;
}

void UiExample::Chosen(int id)
{
    UiPage p;

    if (id == UI_NOTHING) return;
    switch (m_network.Choose(id)) {
    case NET_NOT_MINE:
        break;
    case NET_CHANGED:
        ui.Show(Page(EXAMPLE_TABS), 0);
        return;
    case NET_CLOSED:
        p = Page(EXAMPLE_TABS);
        p.tab = TAB_NETWORK;
        p.focus = m_network.Origin();
        ui.Show(p, -1);
        return;
    default:
        return;
    }
    if (ui.DialogOpen()) {
        ui.CloseDialog();
        return;
    }
    switch (id) {
    case ID_NEXT: Go(m_example + 1, 1); break;
    case ID_JACK: if (m_example == EXAMPLE_FAILED) Go(m_example + 1, 1); break;
    case ID_PC:
    case ID_FORGET: ui.ShowDialog(Page(EXAMPLE_FORGET)); break;
    case UI_BACK:
    case ID_BACK: Go(m_example - 1, -1); break;
    }
}
