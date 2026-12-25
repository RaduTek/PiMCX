/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// qosport.h - accepts and closes connections to TCP port 2177.
//
// Before each OpenMedia and Start, Media Center has Windows (qWAVE) measure the
// network to the extender. Windows tries this port. We do not support the
// measurement, but Windows repeats a refused connection after 0.5 s, so a
// refusal costs more time than a connection that ends at once.
//
#ifndef PIMCX_QOSPORT_H
#define PIMCX_QOSPORT_H

#include <winsock2.h>
#include <windows.h>
#include <string>

#define QOS_PORT 2177

// Called on the thread of QosPort; not after Stop
class QosPortHost
{
public:
    virtual ~QosPortHost() {}
    virtual void OnQosLog(const std::string &text) = 0;
};

class QosPort
{
public:
    QosPort();
    ~QosPort();
    // False: the port is taken, or there is no network
    bool Start(QosPortHost *host, int port = QOS_PORT);
    void Stop();
    unsigned long Connections() const { return m_count; }

private:
    static DWORD WINAPI ThreadProc(LPVOID param);
    void Run();
    void Answer(SOCKET s);

    QosPortHost *m_host;
    SOCKET m_listen;
    HANDLE m_thread;
    volatile bool m_end;
    volatile unsigned long m_count;
};

#endif
