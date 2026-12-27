/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// uiexample.h - example pages of core/ui with a way through them, to try the look and the
// keys: platform/win32/uipreview on the PC, pimcx -setuptest on the device
//
#ifndef PIMCX_UIEXAMPLE_H
#define PIMCX_UIEXAMPLE_H

#include "../../core/netpages.h"

enum UiExampleId { EXAMPLE_WELCOME, EXAMPLE_NETWORK, EXAMPLE_KEY, EXAMPLE_DONE, EXAMPLE_FAILED, EXAMPLE_TABS, EXAMPLE_FORGET, EXAMPLES };

// Pretends to be the network. The password "wrongpassword" is wrong, and "Far away" never answers.
class ExampleDevice : public NetworkDevice
{
public:
    ExampleDevice();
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

class UiExample
{
public:
    explicit UiExample(UiText *text);
    UiPage Page(int example) const;
    void Key(UiKey key);
    bool Char(char c);                      // false: nothing is entered now
    void Go(int example, int direction);    // not to a dialog
    bool Tick(unsigned long ms);            // instead of ui.Tick

    Ui ui;

private:
    void Chosen(int id);

    ExampleDevice m_device;
    NetworkPages m_network;
    int m_example;
};

#endif
