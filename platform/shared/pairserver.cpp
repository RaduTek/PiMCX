/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// pairserver.cpp - sockets for pairing, see pairserver.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#define _CRT_SECURE_NO_WARNINGS
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include "pairserver.h"
#include <ws2tcpip.h>
#include <stdio.h>
#include <string.h>

using std::string;

#ifdef _MSC_VER
#pragma warning(disable: 4127)          // constant condition in FD_SET
#endif

#define SSDP_GROUP          "239.255.255.250"
#define SSDP_PORT           1900
#define NOTIFY_MS           600000      // well inside max-age (1800 s)
#define FIRST_NOTIFY_MS     1000        // the first ones are repeated: UDP gets lost
#define FIRST_NOTIFIES      3
#define CLIENT_TIMEOUT_MS   10000
#define MAX_CLIENTS         16

static sockaddr_in Address4(unsigned long address, int port)
{
    sockaddr_in a;

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = address;
    a.sin_port = htons((unsigned short)port);
    return a;
}

static bool Failed(string *error, const char *what)
{
    char text[80];

    sprintf(text, "%s failed (Winsock error %d)", what, WSAGetLastError());
    *error = text;
    return false;
}

static void Close(SOCKET *s)
{
    if (*s != INVALID_SOCKET) closesocket(*s);
    *s = INVALID_SOCKET;
}

// The local address that packets to this destination leave from. Connecting a
// UDP socket only looks up the route, it sends nothing.
static string RouteAddress(const char *destination)
{
    SOCKET s = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a = Address4(inet_addr(destination), SSDP_PORT);
    int size = sizeof(a);
    string address;

    if (s == INVALID_SOCKET) return address;
    if (connect(s, (sockaddr *)&a, sizeof(a)) == 0 && getsockname(s, (sockaddr *)&a, &size) == 0 &&
        a.sin_addr.s_addr != 0) address = inet_ntoa(a.sin_addr);
    closesocket(s);
    return address;
}

// The address towards the router (192.0.2.1 is reserved for documentation, so
// it takes the default route). The multicast route is only for networks without
// a router: Windows can choose a disconnected adapter for it.
string PairServer::DefaultAddress()
{
    string address = RouteAddress("192.0.2.1");

    return address.empty() ? RouteAddress(SSDP_GROUP) : address;
}

PairServer::PairServer()
    : m_pairing(NULL), m_listen(INVALID_SOCKET), m_discovery(INVALID_SOCKET), m_notify(INVALID_SOCKET),
      m_lastNotifyMs(0), m_firstNotifies(0)
{
}

PairServer::~PairServer()
{
    Stop();
}

bool PairServer::Start(Pairing *pairing, const string &localAddress, int port, string *error)
{
    unsigned long local, nonBlocking = 1;
    sockaddr_in a;
    ip_mreq group;
    BOOL on = TRUE;
    int ttl = 4;
    char text[64];

    Stop();
    m_pairing = pairing;
    m_address = localAddress.empty() ? DefaultAddress() : localAddress;
    local = inet_addr(m_address.c_str());
    if (m_address.empty() || local == INADDR_NONE || local == 0) {
        *error = "no usable network address";
        return false;
    }
    sprintf(text, ":%d" UPNP_PATH_DEVICE, port);
    m_location = "http://" + m_address + text;

    m_listen = socket(AF_INET, SOCK_STREAM, 0);
    a = Address4(local, port);
    if (m_listen == INVALID_SOCKET || bind(m_listen, (sockaddr *)&a, sizeof(a)) != 0 ||
        listen(m_listen, SOMAXCONN) != 0) return Failed(error, "opening the HTTP port");
    ioctlsocket(m_listen, FIONBIO, &nonBlocking);

    // Others (the system's own SSDP service) may use port 1900 too
    m_discovery = socket(AF_INET, SOCK_DGRAM, 0);
    a = Address4(INADDR_ANY, SSDP_PORT);
    group.imr_multiaddr.s_addr = inet_addr(SSDP_GROUP);
    group.imr_interface.s_addr = local;
    if (m_discovery == INVALID_SOCKET ||
        setsockopt(m_discovery, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof(on)) != 0 ||
        bind(m_discovery, (sockaddr *)&a, sizeof(a)) != 0) return Failed(error, "opening UDP port 1900");
    if (setsockopt(m_discovery, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char *)&group, sizeof(group)) != 0)
        return Failed(error, "joining the discovery group");
    ioctlsocket(m_discovery, FIONBIO, &nonBlocking);

    m_notify = socket(AF_INET, SOCK_DGRAM, 0);
    a = Address4(local, 0);
    if (m_notify == INVALID_SOCKET || bind(m_notify, (sockaddr *)&a, sizeof(a)) != 0)
        return Failed(error, "opening the notification socket");
    setsockopt(m_notify, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&group.imr_interface,
        sizeof(group.imr_interface));
    setsockopt(m_notify, IPPROTO_IP, IP_MULTICAST_TTL, (const char *)&ttl, sizeof(ttl));

    m_firstNotifies = FIRST_NOTIFIES;
    m_lastNotifyMs = GetTickCount() - FIRST_NOTIFY_MS;
    return true;
}

void PairServer::Stop()
{
    size_t i;

    if (m_notify != INVALID_SOCKET) Announce(false);
    for (i = 0; i < m_clients.size(); i++) closesocket(m_clients[i].s);
    m_clients.clear();
    Close(&m_listen);
    Close(&m_discovery);
    Close(&m_notify);
}

void PairServer::Announce(bool alive)
{
    std::vector<string> list = SsdpNotifications(m_pairing->Identity(), m_location, alive);
    sockaddr_in a = Address4(inet_addr(SSDP_GROUP), SSDP_PORT);
    size_t i;

    for (i = 0; i < list.size(); i++)
        sendto(m_notify, list[i].data(), (int)list[i].size(), 0, (sockaddr *)&a, sizeof(a));
}

void PairServer::ReadDiscovery()
{
    std::vector<string> list;
    char data[2048];
    sockaddr_in from;
    int size, fromSize, count;
    size_t i;

    for (count = 0; count < 32; count++) {
        fromSize = sizeof(from);
        size = recvfrom(m_discovery, data, sizeof(data), 0, (sockaddr *)&from, &fromSize);
        if (size <= 0) return;
        list = SsdpReplies(m_pairing->Identity(), m_location, string(data, size));
        for (i = 0; i < list.size(); i++)
            sendto(m_notify, list[i].data(), (int)list[i].size(), 0, (sockaddr *)&from, sizeof(from));
    }
}

// False when the connection is finished
bool PairServer::Service(Client *c, bool readable, bool writable)
{
    HttpRequest request;
    char data[4096];
    int size;

    if (GetTickCount() - c->startMs > CLIENT_TIMEOUT_MS) return false;
    if (c->out.empty()) {
        if (!readable) return true;
        size = recv(c->s, data, sizeof(data), 0);
        if (size < 0) return WSAGetLastError() == WSAEWOULDBLOCK;
        if (size == 0) return false;
        c->in.append(data, size);
        switch (HttpParseRequest(c->in, &request)) {
        case HTTP_INCOMPLETE: return true;
        case HTTP_BAD:        c->out = HttpResponse(400, ""); break;
        case HTTP_COMPLETE:   c->out = m_pairing->HandleHttp(request, GetTickCount()); break;
        }
        writable = true;
    }
    if (!writable) return true;
    size = send(c->s, c->out.data(), (int)c->out.size(), 0);
    if (size < 0) return WSAGetLastError() == WSAEWOULDBLOCK;
    c->out.erase(0, size);
    if (!c->out.empty()) return true;
    shutdown(c->s, SD_SEND);
    return false;
}

void PairServer::Run(int timeoutMs)
{
    fd_set readSet, writeSet;
    unsigned long nonBlocking = 1;
    timeval timeout;
    size_t i;

    if (m_listen == INVALID_SOCKET) return;
    if (GetTickCount() - m_lastNotifyMs >= (DWORD)(m_firstNotifies > 0 ? FIRST_NOTIFY_MS : NOTIFY_MS)) {
        Announce(true);
        m_lastNotifyMs = GetTickCount();
        if (m_firstNotifies > 0) m_firstNotifies--;
    }
    m_pairing->Poll(GetTickCount());

    FD_ZERO(&readSet);
    FD_ZERO(&writeSet);
    FD_SET(m_discovery, &readSet);
    if (m_clients.size() < MAX_CLIENTS) FD_SET(m_listen, &readSet);
    for (i = 0; i < m_clients.size(); i++) {
        if (m_clients[i].out.empty()) FD_SET(m_clients[i].s, &readSet);
        else FD_SET(m_clients[i].s, &writeSet);
    }
    timeout.tv_sec = timeoutMs / 1000;
    timeout.tv_usec = (timeoutMs % 1000) * 1000;
    if (select(0, &readSet, &writeSet, NULL, &timeout) < 0) {
        Sleep(timeoutMs);
        return;
    }
    if (FD_ISSET(m_discovery, &readSet)) ReadDiscovery();
    for (i = m_clients.size(); i-- > 0;) {
        if (!Service(&m_clients[i], FD_ISSET(m_clients[i].s, &readSet) != 0,
                FD_ISSET(m_clients[i].s, &writeSet) != 0)) {
            closesocket(m_clients[i].s);
            m_clients.erase(m_clients.begin() + i);
        }
    }
    if (FD_ISSET(m_listen, &readSet)) {
        Client c;
        c.s = accept(m_listen, NULL, NULL);
        if (c.s != INVALID_SOCKET) {
            ioctlsocket(c.s, FIONBIO, &nonBlocking);
            c.startMs = GetTickCount();
            m_clients.push_back(c);
        }
    }
}
