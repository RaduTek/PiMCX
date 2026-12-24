/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// mediaprobe.h - asks Media Center's server what it offers for a media URL, and
// logs the answer. A thread of its own; Winsock 2 on Windows CE and the desktop.
//
#ifndef PIMCX_MEDIAPROBE_H
#define PIMCX_MEDIAPROBE_H

#include <windows.h>
#include <string>
#include "../../core/rtsp.h"

// Called on the probe's thread
class MediaProbeHost
{
public:
    virtual ~MediaProbeHost() {}
    virtual void OnProbeLog(const std::string &text) = 0;       // without the title of the medium
    virtual void OnProbeDone(bool described) = 0;               // last call; not after Stop
};

class MediaProbe
{
public:
    MediaProbe();
    ~MediaProbe() { Stop(); }
    // Ends a probe that is still running
    bool Start(const std::string &url, MediaProbeHost *host);
    void Stop();                            // can take as long as looking up a host name

private:
    static DWORD WINAPI ThreadProc(LPVOID param);
    void Run();
    bool Ask(const std::string &server, int port);
    void LogAnswer(const RtspMessage &m);
    bool Left() const;

    std::string m_url;
    MediaProbeHost *m_host;
    HANDLE m_thread;
    volatile bool m_end;
    DWORD m_start;
};

#endif
