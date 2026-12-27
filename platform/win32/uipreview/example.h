/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// example.h - pretends to be the device and the PC, to try core/setupflow in a window
//
#ifndef PIMCX_EXAMPLE_H
#define PIMCX_EXAMPLE_H

#include "../../../core/setupflow.h"

// Pretends to be the network. The password "wrongpassword" is wrong, and "Far away" never answers.
class ExampleNetwork : public NetworkDevice
{
public:
    ExampleNetwork();
    bool WiredConnected() { return true; }
    bool HasWifi() { return true; }
    IpSettings Ip(bool wifi) { return m_ip[wifi ? 1 : 0]; }
    void SetIp(bool wifi, const IpSettings &settings);
    std::string WifiName() { return m_name; }
    void Search() { m_start = now; }
    bool Found(std::vector<WifiNetwork> *networks);
    void Connect(const std::string &name, const std::string &password);
    WifiState State();
    void Cancel() { m_joining = ""; }
    void Forget() { m_name = ""; }

    unsigned long now;

private:
    unsigned long m_start;
    IpSettings m_ip[2];
    std::string m_name, m_joining, m_password;
};

// The first connection fails, the next ones work until Enter is pressed in "Media Center"
class ExampleDevice : public SetupDevice
{
public:
    ExampleDevice();
    NetworkDevice *Network() { return &m_network; }
    SetupSettings Settings() { return m_settings; }
    void SetSettings(const SetupSettings &settings) { m_settings = settings; }
    std::string Pc() { return pc; }
    std::string About();
    std::string Screen() { return "1920 x 1080"; }
    bool CanExit() { return true; }
    void Do(SetupAction action);
    void Tick(SetupFlow *flow, unsigned long ms);   // before the one of flow

    std::string pc;
    bool answers;                           // whether the PC does
    bool inSession, exit, test;

private:
    void Later(int ms, SetupEvent event, const std::string &text, int code);
    struct Item { unsigned long due; SetupEvent event; std::string text; int code; };

    ExampleNetwork m_network;
    SetupSettings m_settings;
    std::vector<Item> m_items;
    unsigned long m_now;
};

#endif
