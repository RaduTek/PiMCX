/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// netpages.cpp - pages for the network, see netpages.h
//
#include "netpages.h"
#include <algorithm>

using std::string;

#define ON_PAGE     6           // networks; two more rows fit below them
#define NAME_MOST   32
#define KEY_MOST    63          // of WPA
#define KEY_LEAST   8

enum {
    ID_IP_WIRED = 0x4000, ID_IP_WIFI, ID_WIFI, ID_FORGET, ID_YES, ID_NO,
    ID_AUTOMATIC, ID_MANUAL, ID_ADDRESS, ID_MASK, ID_GATEWAY, ID_DNS1, ID_DNS2, ID_SAVE,
    ID_CANCEL, ID_BACK, ID_NEXT, ID_AGAIN, ID_MORE, ID_OTHER, ID_NAME, ID_SECURED, ID_PASSWORD, ID_VISIBLE,
    ID_NETWORK                  // the first; must be the last
};

//------------------------------------------------------------------------------
// Addresses

static bool Address(const string &text, unsigned long *value)
{
    unsigned long part = 0;
    int digits = 0, parts = 0;
    size_t i;

    *value = 0;
    for (i = 0; i <= text.size(); i++) {
        if (i < text.size() && text[i] >= '0' && text[i] <= '9') {
            part = part * 10 + (text[i] - '0');
            if (++digits > 3 || part > 255) return false;
            continue;
        }
        if ((i < text.size() && text[i] != '.') || digits == 0 || ++parts > 4) return false;
        *value = *value << 8 | part;
        part = 0;
        digits = 0;
    }
    return parts == 4;
}

const char *IpProblem(const IpSettings &s)
{
    unsigned long address, mask, gateway, dns, hosts;

    if (s.automatic) return NULL;
    if (!Address(s.address, &address)) return "The IP address is not complete. It has four numbers, like 192.168.1.50.";
    if (!Address(s.mask, &mask)) return "The subnet mask is not complete. In most homes it is 255.255.255.0.";
    hosts = ~mask & 0xFFFFFFFFul;
    if (mask == 0 || (hosts & (hosts + 1)) != 0 || hosts < 3) return "This subnet mask cannot be used. In most homes it is 255.255.255.0.";
    if (address >> 24 == 0 || address >> 24 == 127 || address >> 24 >= 224 || (address & hosts) == 0 || (address & hosts) == hosts)
        return "This IP address cannot be used for a device.";
    if (!s.gateway.empty()) {
        if (!Address(s.gateway, &gateway)) return "The gateway is not complete. It is usually the address of the router.";
        if ((gateway & mask) != (address & mask) || gateway == address)
            return "The gateway must be another device in the same network as the IP address.";
    }
    if ((!s.dns1.empty() && (!Address(s.dns1, &dns) || dns == 0)) || (!s.dns2.empty() && (!Address(s.dns2, &dns) || dns == 0)))
        return "The address of a DNS server is not complete.";
    return NULL;
}

//------------------------------------------------------------------------------
// Settings

NetworkPages::NetworkPages(Ui *ui, NetworkDevice *device)
    : m_ui(ui), m_device(device), m_step(CLOSED), m_question(NONE), m_origin(0), m_wifi(false), m_secured(true), m_other(false),
      m_visible(true), m_first(0), m_state(WIFI_IDLE)
{
}

static string IpText(const IpSettings &ip)
{
    return (ip.automatic ? "Automatic" : "Manual") + (ip.address.empty() ? string() : ": " + ip.address);
}

void NetworkPages::AddSettings(UiPage *page) const
{
    string name;

    page->AddBody(m_device->WiredConnected() ? "Wired network: connected" : "Wired network: no cable");
    page->AddItem(ID_IP_WIRED, "IP settings", IpText(m_device->Ip(false)));
    if (!m_device->HasWifi()) {
        page->AddBody("Wi-Fi: this device has no adapter");
        return;
    }
    name = m_device->WifiName();
    page->AddBody("Wi-Fi");
    page->AddItem(ID_WIFI, name.empty() ? "Connect to a network" : "Network", name);
    if (name.empty()) return;
    page->AddItem(ID_IP_WIFI, "IP settings", IpText(m_device->Ip(true)));
    page->AddItem(ID_FORGET, "Forget this network");
}

NetResult NetworkPages::Start(int id)
{
    UiPage p(UI_DIALOG, "", "FORGET THIS NETWORK");

    switch (id) {
    case ID_IP_WIRED:
    case ID_IP_WIFI:
        m_origin = id;
        m_wifi = id == ID_IP_WIFI;
        m_ip = m_device->Ip(m_wifi);
        ShowIp(1);
        return NET_DONE;
    case ID_WIFI:
        m_origin = id;
        ShowSearching(1);
        return NET_DONE;
    case ID_FORGET:
        p.AddBody("This device will no longer connect to " + m_device->WifiName() + ". Do you want to go on?");
        p.AddCommand(ID_YES, "Yes");
        p.AddCommand(ID_NO, "No");
        p.focus = ID_NO;
        m_question = FORGET;
        m_ui->ShowDialog(p);
        return NET_DONE;
    }
    return NET_NOT_MINE;
}

void NetworkPages::Note(const string &heading, const string &text)
{
    UiPage p(UI_DIALOG, "", heading);

    p.AddBody(text);
    p.AddCommand(ID_YES, "OK");
    m_question = NOTE;
    m_ui->ShowDialog(p);
}

NetResult NetworkPages::Close()
{
    m_step = CLOSED;
    m_password.assign(m_password.size(), 0);
    m_password = "";
    m_networks.clear();
    return NET_CLOSED;
}

NetResult NetworkPages::Choose(int id)
{
    Question question = m_question;

    if (m_ui->DialogOpen()) {
        if (question == NONE) return NET_NOT_MINE;
        m_question = NONE;
        m_ui->CloseDialog();
        if (question != FORGET || id != ID_YES) return NET_DONE;
        m_device->Forget();
        return NET_CHANGED;
    }
    switch (m_step) {
    case CLOSED:    return Start(id);
    case IP:        return ChooseIp(id);
    case CONNECTED: return Close();
    case FAILED:    return ChooseFailed(id);
    default:        return ChooseNetwork(id);
    }
}

//------------------------------------------------------------------------------
// IP settings

void NetworkPages::ShowIp(int direction)
{
    UiPage p(UI_WIZARD, m_wifi ? "Wi-Fi" : "Wired network", "IP settings");
    bool on = !m_ip.automatic;

    p.AddRadio(ID_AUTOMATIC, "Automatic (DHCP)", !on);
    p.AddRadio(ID_MANUAL, "Manual", on);
    p.AddField(ID_ADDRESS, "IP address", m_ip.address, UI_ADDRESS, 15, on);
    p.AddField(ID_MASK, "Subnet mask", m_ip.mask, UI_ADDRESS, 15, on);
    p.AddField(ID_GATEWAY, "Gateway", m_ip.gateway, UI_ADDRESS, 15, on);
    p.AddField(ID_DNS1, "DNS server", m_ip.dns1, UI_ADDRESS, 15, on);
    p.AddField(ID_DNS2, "Second DNS server", m_ip.dns2, UI_ADDRESS, 15, on);
    if (on) p.AddBody("Enter numbers with the number buttons. Right adds a dot, Left deletes.");
    p.AddCommand(ID_CANCEL, "Cancel");
    p.AddCommand(ID_SAVE, "Save");
    p.focus = on ? ID_MANUAL : ID_AUTOMATIC;
    m_step = IP;
    m_ui->Show(p, direction);
}

NetResult NetworkPages::ChooseIp(int id)
{
    const UiPage &p = m_ui->Page();
    const char *problem;

    if (id == ID_CANCEL || id == UI_BACK) return Close();
    m_ip.automatic = p.Checked(ID_AUTOMATIC);
    m_ip.address = p.Value(ID_ADDRESS);
    m_ip.mask = p.Value(ID_MASK);
    m_ip.gateway = p.Value(ID_GATEWAY);
    m_ip.dns1 = p.Value(ID_DNS1);
    m_ip.dns2 = p.Value(ID_DNS2);
    if (id == ID_AUTOMATIC || id == ID_MANUAL) ShowIp(0);
    if (id != ID_SAVE) return NET_DONE;
    problem = IpProblem(m_ip);
    if (problem != NULL) {
        Note("IP SETTINGS", problem);
        return NET_DONE;
    }
    m_device->SetIp(m_wifi, m_ip);
    return Close();
}

//------------------------------------------------------------------------------
// Wi-Fi

static bool Stronger(const WifiNetwork &a, const WifiNetwork &b) { return a.signal > b.signal; }

void NetworkPages::ShowSearching(int direction)
{
    UiPage p(UI_WIZARD, "Wi-Fi", "Looking for networks");

    p.AddBusy("This takes a few seconds");
    p.AddCommand(ID_CANCEL, "Cancel");
    m_step = SEARCHING;
    m_device->Search();
    m_ui->Show(p, direction);
}

void NetworkPages::ShowNetworks(int direction)
{
    UiPage p(UI_WIZARD, "Wi-Fi", "Choose your network");
    size_t i;

    if (m_networks.empty()) p.AddBody("No network was found. Move the device or its antenna closer to the router and search again.");
    for (i = m_first; i < m_networks.size() && i < m_first + ON_PAGE; i++) {
        const WifiNetwork &n = m_networks[i];
        p.AddItem(ID_NETWORK + (int)i, n.name,
            string(n.signal >= 60 ? "Strong" : n.signal >= 30 ? "Medium" : "Weak") + (n.secured ? ", secured" : ", open"));
    }
    if (m_networks.size() > ON_PAGE) p.AddItem(ID_MORE, i < m_networks.size() ? "More networks" : "Back to the strongest");
    p.AddItem(ID_OTHER, "Network that is not in the list");
    p.AddCommand(ID_CANCEL, "Cancel");
    p.AddCommand(ID_AGAIN, "Search again");
    if (m_networks.empty()) p.focus = ID_AGAIN;
    for (i = 0; i < p.elements.size(); i++) if (p.elements[i].kind == UI_ITEM && p.elements[i].text == m_name) p.focus = p.elements[i].id;
    m_step = CHOOSE;
    m_ui->Show(p, direction);
}

void NetworkPages::ShowName(int direction)
{
    UiPage p(UI_WIZARD, "Wi-Fi", "Enter the name of the network");

    p.AddField(ID_NAME, "", m_other ? m_name : "", UI_PLAIN, NAME_MOST);
    p.AddKeyboard();
    p.AddCheck(ID_SECURED, "The network has a password", m_other ? m_secured : true);
    p.AddCommand(ID_BACK, "Back");
    p.AddCommand(ID_NEXT, "Next");
    m_step = NAME;
    m_ui->Show(p, direction);
}

void NetworkPages::ShowPassword(int direction)
{
    UiPage p(UI_WIZARD, "Wi-Fi", "Enter the password of " + m_name);

    p.AddField(ID_PASSWORD, "", m_password, m_visible ? UI_PLAIN : UI_SECRET, KEY_MOST);
    p.AddKeyboard();
    p.AddCheck(ID_VISIBLE, "Show the password", m_visible);
    p.AddCommand(ID_BACK, "Back");
    p.AddCommand(ID_NEXT, "Connect");
    m_step = PASSWORD;
    m_ui->Show(p, direction);
}

void NetworkPages::Connect(int direction)
{
    m_device->Connect(m_name, m_secured ? m_password : string());
    m_state = WIFI_JOINING;
    ShowConnecting(direction);
}

void NetworkPages::ShowConnecting(int direction)
{
    UiPage p(UI_WIZARD, "Wi-Fi", "Connecting to " + m_name);

    p.AddBusy(m_state == WIFI_GETTING_ADDRESS ? "Getting an IP address" : "Joining the network");
    p.AddCommand(ID_CANCEL, "Cancel");
    m_step = CONNECTING;
    m_ui->Show(p, direction);
}

void NetworkPages::ShowResult(WifiState state)
{
    UiPage p(UI_WIZARD, "Wi-Fi", "Connected");
    IpSettings ip;

    m_state = state;
    if (state == WIFI_CONNECTED) {
        ip = m_device->Ip(true);
        p.symbol = UI_CHECK;
        p.AddBody("This device is connected to " + m_name + (ip.address.empty() ? "." : " and has the IP address " + ip.address + "."));
        p.AddCommand(ID_NEXT, "Finish");
        m_step = CONNECTED;
        m_ui->Show(p, 1);
        return;
    }
    p.symbol = UI_WARNING;
    if (state == WIFI_WRONG_PASSWORD) {
        p.heading = "The password is not right";
        p.AddBody(m_name + " did not accept it. Capital and small letters are different.");
    } else if (state == WIFI_NO_ADDRESS) {
        p.heading = "No IP address";
        p.AddBody("The connection to " + m_name + " works, but this device did not get an IP address. Restart the router, or enter an address in the IP settings.");
    } else {
        p.heading = "The network does not answer";
        p.AddBody(m_name + " cannot be reached. It may be too far away, or turned off.");
    }
    p.AddCommand(ID_CANCEL, "Cancel");
    p.AddCommand(ID_BACK, "Networks");
    p.AddCommand(ID_NEXT, "Try again");
    p.focus = ID_NEXT;
    m_step = FAILED;
    m_ui->Show(p, 1);
}

NetResult NetworkPages::ChooseFailed(int id)
{
    if (id == ID_CANCEL) return Close();
    if (id == ID_NEXT && m_state == WIFI_WRONG_PASSWORD && m_secured) ShowPassword(-1);
    else if (id == ID_NEXT) Connect(1);
    else ShowNetworks(-1);
    return NET_DONE;
}

NetResult NetworkPages::ChooseNetwork(int id)
{
    const UiPage &p = m_ui->Page();

    if (m_step == CONNECTING) {
        if (id != ID_CANCEL && id != UI_BACK) return NET_DONE;
        m_device->Cancel();
        ShowNetworks(-1);
        return NET_DONE;
    }
    if (id == ID_CANCEL || (id == UI_BACK && (m_step == SEARCHING || m_step == CHOOSE))) return Close();
    if (m_step == CHOOSE) {
        if (id == ID_AGAIN) ShowSearching(-1);
        else if (id == ID_OTHER) ShowName(1);
        else if (id == ID_MORE) {
            m_first = m_first + ON_PAGE < m_networks.size() ? m_first + ON_PAGE : 0;
            ShowNetworks(1);
        } else if (id >= ID_NETWORK && id - ID_NETWORK < (int)m_networks.size()) {
            const WifiNetwork &n = m_networks[id - ID_NETWORK];
            if (n.name != m_name) m_password = "";
            m_name = n.name;
            m_secured = n.secured;
            m_other = false;
            if (m_secured) ShowPassword(1);
            else Connect(1);
        }
    } else if (m_step == NAME) {
        if (id == ID_BACK || id == UI_BACK) ShowNetworks(-1);
        else if (id == ID_NEXT && p.Value(ID_NAME).empty()) Note("NAME OF THE NETWORK", "Enter the name of the network first.");
        else if (id == ID_NEXT) {
            if (p.Value(ID_NAME) != m_name) m_password = "";
            m_name = p.Value(ID_NAME);
            m_secured = p.Checked(ID_SECURED);
            m_other = true;
            if (m_secured) ShowPassword(1);
            else Connect(1);
        }
    } else if (m_step == PASSWORD) {
        m_password = p.Value(ID_PASSWORD);
        if (id == ID_BACK || id == UI_BACK) {
            if (m_other) ShowName(-1);
            else ShowNetworks(-1);
        } else if (id == ID_VISIBLE) {
            m_visible = p.Checked(ID_VISIBLE);
            ShowPassword(0);
        }
        else if (id == ID_NEXT && m_password.size() < KEY_LEAST) Note("PASSWORD", "The password of a Wi-Fi network has at least 8 characters.");
        else if (id == ID_NEXT) Connect(1);
    }
    return NET_DONE;
}

bool NetworkPages::Tick()
{
    WifiState state;

    if (m_step == SEARCHING) {
        if (!m_device->Found(&m_networks)) return false;
        std::stable_sort(m_networks.begin(), m_networks.end(), Stronger);
        m_first = 0;
        m_name = "";
        ShowNetworks(1);
        return true;
    }
    if (m_step != CONNECTING) return false;
    state = m_device->State();
    if (state == m_state || state == WIFI_IDLE) return false;
    m_state = state;
    if (state == WIFI_JOINING || state == WIFI_GETTING_ADDRESS) ShowConnecting(0);
    else ShowResult(state);
    return true;
}
