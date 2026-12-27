/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// netdevice.h - the wired network of the device, for the setup screens. Wi-Fi: none yet.
//
#ifndef PIMCX_NETDEVICE_H
#define PIMCX_NETDEVICE_H

#include "../../core/netpages.h"
#include <windows.h>

class CeNetwork : public NetworkDevice
{
public:
    // The window gets the message when SetIp is done; wParam: error, or 0
    CeNetwork(HWND window, UINT message);
    ~CeNetwork();

    bool WiredConnected();
    bool HasWifi() { return false; }
    IpSettings Ip(bool wifi);
    void SetIp(bool wifi, const IpSettings &settings);      // kept in the registry; the network is gone for some seconds
    std::string WifiName() { return std::string(); }
    void Search() {}
    bool Found(std::vector<WifiNetwork> *) { return true; }
    void Connect(const std::string &, const std::string &) {}
    WifiState State() { return WIFI_IDLE; }
    void Cancel() {}
    void Forget() {}

private:
    CeNetwork(const CeNetwork &);
    void operator=(const CeNetwork &);
    bool Adapter(std::string *address, std::string *mask, std::string *gateway);
    static DWORD WINAPI RebindThread(LPVOID param);

    WCHAR m_name[64];
    DWORD m_index;                                          // 0: not found
    HANDLE m_rebind;
    HWND m_window;
    UINT m_message;
};

#endif
