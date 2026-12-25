/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// mediaplayer.h - plays what Media Center's server offers for an RTSP URL.
// So far that is 16-bit PCM over RTP; everything else is described in the log and
// refused. For HTTP URLs see graphplayer.h in platform/ce. A thread of its own; Winsock 2 on Windows CE and the desktop.
//
#ifndef PIMCX_MEDIAPLAYER_H
#define PIMCX_MEDIAPLAYER_H

#include <winsock2.h>
#include <windows.h>
#include <string>
#include <vector>
#include "../../core/audiosink.h"
#include "../../core/rtp.h"
#include "../../core/rtsp.h"

enum PlayerEvent { PLAYER_BUFFERED = 1, PLAYER_ENDED = 2, PLAYER_DISCONNECTED = 3 };    // = MediaEventKind

// Called on the player's thread; not after Close
class MediaPlayerHost
{
public:
    virtual ~MediaPlayerHost() {}
    virtual void OnPlayerLog(const std::string &text) = 0;      // without the title of the medium
    virtual void OnPlayerOpened(bool ok) = 0;                   // once after each Open
    virtual void OnPlayerEvent(PlayerEvent event) = 0;
};

class MediaPlayer
{
public:
    MediaPlayer();
    ~MediaPlayer();
    // Closes the medium before. False: no thread.
    bool Open(const std::string &url, AudioSink *sink, MediaPlayerHost *host);
    void Close();                           // waits for the thread
    // These return at once
    // ms: -1 = where it is now. rate: in thousandths; anything that MediaRate changes to 1000 is
    // normal speed, others move the position without sound.
    void Start(long ms, long rate);
    static long MediaRate(long rate) { return rate >= 2000 || rate < 0 ? rate : 1000; }
    void Pause();
    // Fast forward and rewind by the user, for media that Media Center does not wind itself
    // (the PC offers no speeds for it; docs/protocol.md).
    // 1 = forward, -1 = back, each time faster; 0 = play from there. The host gets no event,
    // except at the end of the medium. False: does not apply now, so it is Media Center's.
    bool Wind(int direction);
    void SetVolume(unsigned long volume) { m_volume = volume; }     // 0 to 65535
    unsigned long DurationMs() const { return m_duration; }
    unsigned long PositionMs() const { return m_position; }

private:
    enum State { STATE_READY, STATE_PLAYING, STATE_SCANNING, STATE_PAUSED, STATE_ENDED, STATE_FAILED };

    static DWORD WINAPI ThreadProc(LPVOID param);
    void Run();
    bool Connect(const std::string &server, int port);
    bool Describe();
    bool Setup();
    bool OpenPorts();
    void Play();
    void Command();
    void DoStart(long ms, long rate);
    void DoWind(int direction);
    void DoScan(unsigned long ms, long rate);
    void Scan();
    unsigned long Ms(unsigned long frames) const;
    void DoPause();
    void Fail(const std::string &why);

    bool Send(const std::string &data);
    bool Request(const char *method, const std::string &url, const std::string &extra, RtspMessage *answer,
        DWORD timeout);
    void Poll(DWORD waitMs);
    void Incoming(const RtspMessage &m);
    void Feed();
    void Take(RtpPacket *packet);
    void Feedback();
    void LogPlaying(const char *what);
    void LogAnswer(const RtspMessage &m);
    void Log(const char *format, ...);
    void Tell(const std::string &text);
    void Opened(bool ok);
    unsigned long QueuedMs() const;

    std::string m_url, m_base, m_session;
    AudioSink *m_sink;
    MediaPlayerHost *m_host;
    HANDLE m_thread;
    CRITICAL_SECTION m_lock;                // for the next seven
    bool m_wantStart, m_wantPause, m_wantWind;
    int m_windDirection;
    long m_startMs, m_startRate;
    volatile bool m_end;
    volatile unsigned long m_volume, m_duration, m_position;
    unsigned long m_volumeSet;

    // The thread's own
    volatile State m_state;                 // Wind reads it, too
    volatile bool m_winding;                // scanning because of Wind
    SOCKET m_tcp, m_rtp, m_rtcp;
    sockaddr_in m_server, m_feedbackTo;
    bool m_opening;
    std::vector<std::string> m_early;       // log lines that wait for the answer to Open
    std::string m_in;
    RtspMessage m_answer;
    bool m_answered, m_gone;
    int m_number, m_waitingFor;
    SdpStream m_stream;
    RtpReceiver m_receiver;
    unsigned long m_source, m_sender;       // SSRC of the stream and of our reports
    bool m_serverPlays, m_played, m_streaming, m_filling, m_bufferedSent;
    unsigned long m_fillMs;                 // sound to collect before it starts
    bool m_haveEnd, m_all;                  // the PC has named the last packet; all data is there
    unsigned short m_endSequence;
    unsigned long m_firstTime, m_baseMs, m_framesIn, m_framesOut;
    bool m_timeKnown;
    std::string m_pcm;                      // not yet written to the sink
    size_t m_frameBytes;
    long m_rate;                            // while scanning
    unsigned long m_scanFrom;
    DWORD m_scanSince;
    DWORD m_lastPacket, m_lastReport, m_lastKeepAlive, m_lastLog, m_endSince;
    unsigned long m_logBytes, m_interruptions;
    int m_samplesLogged;
};

#endif
