/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_qosport.cpp - a connection must be accepted and ended at once
//
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#include "../platform/shared/qosport.h"
#include <stdio.h>
#include <vector>

#define PORT 52177                          // the real one belongs to Windows here

static int s_failed;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

#pragma warning(disable: 4127)

class Host : public QosPortHost
{
public:
    std::vector<std::string> log;
    void OnQosLog(const std::string &text) { log.push_back(text); }
};

// Returns the time until the other side has ended the connection, or -1
static long Try(const char *data)
{
    sockaddr_in a;
    char b;
    DWORD start = GetTickCount(), wait = 2000;
    long took = -1;
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(PORT);
    a.sin_addr.s_addr = inet_addr("127.0.0.1");
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&wait, sizeof(wait));
    if (connect(s, (sockaddr *)&a, sizeof(a)) == 0) {
        if (data != NULL) send(s, data, (int)strlen(data), 0);
        if (recv(s, &b, 1, 0) == 0) took = (long)(GetTickCount() - start);
    }
    closesocket(s);
    return took;
}

int main()
{
    WSADATA wsa;
    Host host;
    QosPort port, second;
    long took;
    int i;

    WSAStartup(MAKEWORD(2, 2), &wsa);
    CHECK(port.Start(&host, PORT));
    CHECK(!second.Start(&host, PORT));      // taken: no crash, and it can be destroyed
    for (i = 0; i < 6; i++) {
        took = Try(i == 0 ? "AB" : NULL);
        CHECK(took >= 0 && took < 150);
    }
    port.Stop();
    CHECK(port.Connections() == 6);
    CHECK(host.log.size() == 3);
    CHECK(!host.log.empty() && host.log[0].find("2 bytes: 41 42") != std::string::npos);
    CHECK(Try(NULL) < 0);                   // really closed
    CHECK(port.Start(&host, PORT));         // and again
    CHECK(Try(NULL) >= 0);
    port.Stop();
    WSACleanup();
    printf(s_failed == 0 ? "qosport: passed\n" : "qosport: %d FAILED\n", s_failed);
    return s_failed != 0;
}
