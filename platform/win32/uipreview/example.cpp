/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// example.cpp - pretends to be the device and the PC, see example.h
//
#include "example.h"

ExampleNetwork::ExampleNetwork() : now(0), m_start(0)
{
    m_ip[0].address = "192.168.1.50";
    m_ip[1].address = "192.168.1.51";
    m_ip[0].mask = m_ip[1].mask = "255.255.255.0";
    m_ip[0].gateway = m_ip[1].gateway = m_ip[0].dns1 = m_ip[1].dns1 = "192.168.1.1";
}

void ExampleNetwork::SetIp(bool wifi, const IpSettings &settings)
{
    IpSettings &ip = m_ip[wifi ? 1 : 0];

    ip = settings;
    if (ip.automatic) ip.address = wifi ? "192.168.1.51" : "192.168.1.50";
}

bool ExampleNetwork::Found(std::vector<WifiNetwork> *networks)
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

void ExampleNetwork::Connect(const std::string &name, const std::string &password)
{
    m_start = now;
    m_joining = name;
    m_password = password;
}

WifiState ExampleNetwork::State()
{
    if (m_joining.empty()) return WIFI_IDLE;
    if (now - m_start < 1800) return WIFI_JOINING;
    if (m_joining == "Far away") return WIFI_NOT_FOUND;
    if (m_password == "wrongpassword") return WIFI_WRONG_PASSWORD;
    if (now - m_start < 3300) return WIFI_GETTING_ADDRESS;
    m_name = m_joining;
    return WIFI_CONNECTED;
}

ExampleDevice::ExampleDevice() : answers(false), inSession(false), exit(false), test(false), m_now(0)
{
    m_settings.output = SOUND_AUTOMATIC;
    m_settings.menuSounds = m_settings.autoConnect = m_settings.graphics = true;
    m_settings.skipKeys = false;
    m_settings.lines = 720;
}

std::string ExampleDevice::About()
{
    return "PiMCX, Media Center Extender for the Raspberry Pi\nVersion of " __DATE__ "\nName: Raspberry Pi\nThis is a preview on the PC: nothing here is real.";
}

void ExampleDevice::Later(int ms, SetupEvent event, const std::string &text, int code)
{
    Item i;

    i.due = m_now + ms;
    i.event = event;
    i.text = text;
    i.code = code;
    m_items.push_back(i);
}

void ExampleDevice::Do(SetupAction action)
{
    switch (action) {
    case DO_CONNECT:
        m_items.clear();
        if (answers) {
            Later(2000, EVENT_PHASE, "", PHASE_SIGN_IN);
            Later(3300, EVENT_PHASE, "", PHASE_MEDIA_CENTER);
        }
        else Later(3000, EVENT_ENDED, "", END_NO_ANSWER);
        answers = true;
        break;
    case DO_DISCONNECT:
    case DO_KEEP_PC:
        m_items.clear();
        inSession = false;
        break;
    case DO_FORGET:
        pc = "";
        // continues
    case DO_PAIR:
        m_items.clear();
        Later(1500, EVENT_KEY, "1234 5678", 0);
        break;
    case DO_TEST_REMOTE:    test = true; break;
    case DO_END_TEST:       test = false; break;
    case DO_RESTART:
    case DO_POWER_OFF:
    case DO_EXIT:           exit = true; break;
    }
}

void ExampleDevice::Tick(SetupFlow *flow, unsigned long ms)
{
    size_t i;

    m_now = m_network.now = ms;
    for (i = 0; i < m_items.size(); i++) {
        Item item = m_items[i];
        if ((long)(ms - item.due) < 0) continue;
        m_items.erase(m_items.begin() + i);
        if (item.event == EVENT_PHASE && item.code == PHASE_MEDIA_CENTER) inSession = true;
        flow->Event(item.event, item.text, item.code);
        return;
    }
}
