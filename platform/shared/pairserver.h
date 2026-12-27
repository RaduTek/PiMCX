/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// pairserver.h - sockets for core/pairing: discovery on UDP 1900 and the HTTP
// server. Winsock 2, the same source for Windows CE and the desktop.
//
#ifndef PIMCX_PAIRSERVER_H
#define PIMCX_PAIRSERVER_H

#include <winsock2.h>
#include <string>
#include <vector>
#include "../../core/pairing.h"

class PairServer
{
public:
    PairServer();
    ~PairServer();

    // localAddress: dotted IPv4 address, or "" for the one towards
    // the router. On failure *error says why. WSAStartup is up to the caller.
    bool Start(Pairing *pairing, const std::string &localAddress, int port, std::string *error);
    // Handles what arrives within timeoutMs. Call it in a loop.
    void Run(int timeoutMs);
    // Says goodbye on the network and closes everything
    void Stop();
    static std::string DefaultAddress();                 // the own one now; empty: none
    const std::string &Address() const { return m_address; }

private:
    struct Client {
        SOCKET s;
        std::string in, out;
        DWORD startMs;
    };

    void Announce(bool alive);
    void ReadDiscovery();
    bool Service(Client *c, bool readable, bool writable);

    Pairing *m_pairing;
    std::string m_address, m_location;
    SOCKET m_listen, m_discovery, m_notify;
    std::vector<Client> m_clients;
    DWORD m_lastNotifyMs;
    int m_firstNotifies;
};

#endif
