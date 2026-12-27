/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// netpages.h - pages for the network: what the settings show, IP settings, and the way to a
// Wi-Fi network (search, choose, password, connect). The platform does the work (NetworkDevice).
//
#ifndef PIMCX_NETPAGES_H
#define PIMCX_NETPAGES_H

#include <stdlib.h>                     // before C++ headers, see AGENTS.md
#include <string>
#include <vector>
#include "ui.h"

struct IpSettings
{
    IpSettings() : automatic(true) {}

    bool automatic;             // DHCP; the rest is then what it has given, if anything
    std::string address, mask, gateway, dns1, dns2;
};

struct WifiNetwork
{
    std::string name;           // UTF-8
    int signal;                 // 0..100
    bool secured;
};

enum WifiState
{
    WIFI_IDLE, WIFI_JOINING, WIFI_GETTING_ADDRESS,
    WIFI_CONNECTED, WIFI_WRONG_PASSWORD, WIFI_NOT_FOUND, WIFI_NO_ADDRESS
};

// Nothing here may take long: searching and connecting go on by themselves
class NetworkDevice
{
public:
    virtual ~NetworkDevice() {}
    virtual bool WiredConnected() = 0;                  // cable
    virtual bool HasWifi() = 0;                         // an adapter
    virtual IpSettings Ip(bool wifi) = 0;
    virtual void SetIp(bool wifi, const IpSettings &settings) = 0;
    virtual std::string WifiName() = 0;                 // that it is connected to or keeps trying; empty: none
    virtual void Search() = 0;
    virtual bool Found(std::vector<WifiNetwork> *networks) = 0;     // false: still searching
    virtual void Connect(const std::string &name, const std::string &password) = 0;    // remembers it if it works
    virtual WifiState State() = 0;                      // since Connect
    virtual void Cancel() = 0;                          // Connect
    virtual void Forget() = 0;
};

// NULL if they can be used, otherwise what is wrong
const char *IpProblem(const IpSettings &settings);

enum NetResult
{
    NET_NOT_MINE,               // the program's own ID
    NET_DONE,
    NET_CHANGED,                // the settings show something else now: show them again
    NET_CLOSED                  // the last of these pages is left: go back to the settings
};

class NetworkPages
{
public:
    NetworkPages(Ui *ui, NetworkDevice *device);

    void AddSettings(UiPage *page) const;               // the contents of a tab
    NetResult Choose(int id);                           // everything that Ui::Key returns
    bool Tick();                                        // often while Open; true: shows another page
    bool Open() const { return m_step != CLOSED; }
    int Origin() const { return m_origin; }             // what was chosen in the settings: gets the focus again

private:
    enum Step { CLOSED, IP, SEARCHING, CHOOSE, NAME, PASSWORD, CONNECTING, CONNECTED, FAILED };
    enum Question { NONE, NOTE, FORGET };

    NetResult Start(int id);
    NetResult ChooseIp(int id);
    NetResult ChooseNetwork(int id);
    NetResult ChooseFailed(int id);
    NetResult Close();
    void Note(const std::string &heading, const std::string &text);
    void ShowIp(int direction);
    void ShowSearching(int direction);
    void ShowNetworks(int direction);
    void ShowName(int direction);
    void ShowPassword(int direction);
    void Connect(int direction);
    void ShowConnecting(int direction);
    void ShowResult(WifiState state);

    Ui *m_ui;
    NetworkDevice *m_device;
    Step m_step;
    Question m_question;
    int m_origin;
    bool m_wifi, m_secured, m_other, m_visible;         // m_other: the name was entered
    IpSettings m_ip;
    std::vector<WifiNetwork> m_networks;                // strongest first
    size_t m_first;                                     // of those on the page
    std::string m_name, m_password;
    WifiState m_state;
};

#endif
