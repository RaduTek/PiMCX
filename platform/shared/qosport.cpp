/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// qosport.cpp - see qosport.h
//
#include "qosport.h"
#include <stdio.h>

using std::string;

#ifdef _MSC_VER
#pragma warning(disable: 4127)              // constant condition in FD_SET
#pragma warning(disable: 4996)              // sprintf
#endif

#define SLICE_MS    250                     // Stop waits this long at most
#define LOOK_MS     100                     // for data from the first connections
#define LOOK_AT     3

QosPort::QosPort()
    : m_host(NULL), m_listen(INVALID_SOCKET), m_thread(NULL), m_end(false), m_count(0)
{
}

QosPort::~QosPort()
{
    Stop();
}

bool QosPort::Start(QosPortHost *host, int port)
{
    WSADATA wsa;
    sockaddr_in address;

    Stop();
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    m_host = host;
    m_end = false;
    m_count = 0;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((unsigned short)port);
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    m_listen = socket(AF_INET, SOCK_STREAM, 0);
    if (m_listen != INVALID_SOCKET && bind(m_listen, (sockaddr *)&address, sizeof(address)) == 0 &&
        listen(m_listen, 5) == 0) m_thread = CreateThread(NULL, 0, ThreadProc, this, 0, NULL);
    if (m_thread != NULL) return true;
    if (m_listen != INVALID_SOCKET) closesocket(m_listen);
    m_listen = INVALID_SOCKET;
    WSACleanup();
    return false;
}

void QosPort::Stop()
{
    if (m_thread == NULL) return;
    m_end = true;
    WaitForSingleObject(m_thread, INFINITE);
    CloseHandle(m_thread);
    m_thread = NULL;
    closesocket(m_listen);
    m_listen = INVALID_SOCKET;
    WSACleanup();
}

DWORD WINAPI QosPort::ThreadProc(LPVOID param)
{
    ((QosPort *)param)->Run();
    return 0;
}

static bool Readable(SOCKET s, long ms)
{
    fd_set set;
    timeval time;

    FD_ZERO(&set);
    FD_SET(s, &set);
    time.tv_sec = 0;
    time.tv_usec = ms * 1000;
    return select((int)s + 1, &set, NULL, NULL, &time) > 0;
}

void QosPort::Run()
{
    SOCKET s;

    while (!m_end) {
        if (!Readable(m_listen, SLICE_MS)) continue;
        s = accept(m_listen, NULL, NULL);
        if (s == INVALID_SOCKET) {
            Sleep(SLICE_MS);
            continue;
        }
        Answer(s);
        closesocket(s);
    }
}

void QosPort::Answer(SOCKET s)
{
    char data[32], text[160];
    int size = 0, n, i;

    shutdown(s, 1);                         // the PC knows at once that nothing will come
    if (++m_count > LOOK_AT) return;
    if (Readable(s, LOOK_MS)) size = recv(s, data, sizeof(data), 0);
    n = sprintf(text, "the PC wants to measure the network (%lu), %d bytes:", (unsigned long)m_count, size);
    for (i = 0; i < size; i++) n += sprintf(text + n, " %02x", (unsigned char)data[i]);
    m_host->OnQosLog(text);
}
