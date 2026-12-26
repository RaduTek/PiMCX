/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// rtspsession.h - a connection to Media Center's RTSP server and the RTP streams
// that belong to it. One thread uses it; Winsock 2 on Windows CE and the desktop.
//
#ifndef PIMCX_RTSPSESSION_H
#define PIMCX_RTSPSESSION_H

#include <winsock2.h>
#include <windows.h>
#include <string>
#include "../../core/rtp.h"
#include "../../core/rtsp.h"

class RtspSessionHost
{
public:
    virtual ~RtspSessionHost() {}
    virtual void OnRtspLog(const std::string &text) = 0;    // without the title of the medium
    virtual void OnRtspData() = 0;          // from Poll while it streams, packets or not
};

struct RtspStream
{
    SdpStream format;
    RtpReceiver receiver;
    SOCKET rtp, rtcp;
    sockaddr_in feedbackTo;
    unsigned long source, sender;           // SSRC of the stream and of our reports
    bool haveEnd;                           // the PC has named the last packet
    unsigned short endSequence;
    DWORD endSince, lastPacket, lastReport;
    bool timeKnown;                         // RTP time of the first packet, from the reply to PLAY
    unsigned long firstTime;
    int samplesLogged;

    // Everything has come, or will not come any more
    bool Complete(DWORD now) const { return haveEnd && (receiver.Reached(endSequence) || now - endSince > 1000); }
};

class RtspSession
{
public:
    enum { MAX_STREAMS = 2 };

    RtspSession();
    ~RtspSession();
    // Connects and reads the description. *end: everything stops when it becomes true.
    bool Open(const std::string &url, RtspSessionHost *host, const volatile bool *end);
    const SdpDescription &Description() const { return m_description; }
    bool Setup();                           // all streams of the description
    // ms: -1 = the start, without naming it. *startMs: where the PC really starts.
    // faster: at twice the speed of the medium, if the PC can.
    // scale: speed of the medium in thousandths, negative = back; then ms is needed. Only
    // key frames come, and no sound. RTP time goes on by the clock.
    bool Play(long ms, unsigned long *startMs, bool faster = false, long scale = 1000);
    void Pause();
    void Close();                           // TEARDOWN

    void Poll(DWORD waitMs);
    void Feedback();                        // reports and requests for lost packets, when due
    void KeepAlive();                       // when due
    long Scale() const { return m_scale; }  // the speed that the PC has agreed to
    bool Faster() const { return m_faster; }    // the PC has agreed to that
    void SetStreaming(bool on) { m_streaming = on; }    // whether the host gets OnRtspData
    bool Gone() const { return m_gone; }    // the PC has closed the connection

    int Streams() const { return m_count; }
    RtspStream &Stream(int i) { return m_streams[i]; }

private:
    bool Connect(const std::string &server, int port);
    bool SetupStream(RtspStream *s);
    bool OpenPorts(RtspStream *s);
    bool Send(const std::string &data);
    bool Request(const char *method, const std::string &url, const std::string &extra, RtspMessage *answer,
        DWORD timeout);
    void Packets(RtspStream *s);
    void Incoming(const RtspMessage &m);
    void LogAnswer(const RtspMessage &m);
    void Log(const char *format, ...);

    std::string m_url, m_base, m_session, m_in;
    RtspSessionHost *m_host;
    const volatile bool *m_end;
    SdpDescription m_description;
    RtspStream m_streams[MAX_STREAMS];
    int m_count;
    SOCKET m_tcp;
    sockaddr_in m_server;
    RtspMessage m_answer;
    bool m_started, m_answered, m_gone, m_streaming, m_serverPlays;
    bool m_scaled;                          // the Scale header has been used
    long m_scale;
    bool m_canFaster, m_faster;             // the PC takes the Speed header; it sends faster
    int m_number, m_waitingFor;
    DWORD m_lastKeepAlive;
};

#endif
