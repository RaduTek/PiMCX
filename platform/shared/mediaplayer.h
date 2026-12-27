/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// mediaplayer.h - plays what Media Center's server offers for an RTSP URL.
// That is 16-bit PCM over RTP; everything else is described in the log and refused, for
// graphplayer.h in platform/ce. A thread of its own.
//
#ifndef PIMCX_MEDIAPLAYER_H
#define PIMCX_MEDIAPLAYER_H

#include "rtspsession.h"
#include <vector>
#include "../../core/audiosink.h"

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

class MediaPlayer : public RtspSessionHost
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
    bool Winding() const { return m_winding || m_wantWind; }
    // Or winding
    bool Playing() const { return (m_state == STATE_PLAYING || m_state == STATE_SCANNING) && !m_wantPause; }
    // Plays from another place, so many ms from here; in a pause it stays paused. The host gets
    // an event only at the end of the medium. False: there is nothing to skip in.
    bool Skip(long ms);
    void SetVolume(unsigned long volume) { m_volume = volume; }     // 0 to 65535
    unsigned long DurationMs() const { return m_duration; }
    unsigned long PositionMs() const { return m_position; }
    // Valid once it is opened: refused only because it is not PCM, but the graph may play it
    bool OtherFormat() const { return m_other; }

    virtual void OnRtspLog(const std::string &text);
    virtual void OnRtspData();              // from the packets to the sound device

private:
    enum State { STATE_READY, STATE_PLAYING, STATE_SCANNING, STATE_PAUSED, STATE_ENDED, STATE_FAILED };

    static DWORD WINAPI ThreadProc(LPVOID param);
    void Run();
    bool Setup();
    void Play();
    void Command();
    void DoStart(long ms, long rate);
    void DoWind(int direction);
    void DoSkip(long ms);
    void DoScan(unsigned long ms, long rate);
    void Scan();
    unsigned long Ms(unsigned long frames) const;
    void DoPause();
    void Fail(const std::string &why);

    void Take(RtpPacket *packet);
    void LogPlaying(const char *what);
    void Log(const char *format, ...);
    void Tell(const std::string &text);
    void Opened(bool ok);
    unsigned long QueuedMs() const;

    std::string m_url;
    RtspSession m_session;
    AudioSink *m_sink;
    MediaPlayerHost *m_host;
    HANDLE m_thread;
    CRITICAL_SECTION m_lock;                // for the next eight
    bool m_wantStart, m_wantPause, m_wantWind;
    int m_windDirection;
    long m_skip;                            // 0: not wanted
    long m_startMs, m_startRate;
    volatile bool m_end;
    volatile unsigned long m_volume, m_duration, m_position;
    unsigned long m_volumeSet;

    // The thread's own
    volatile State m_state;                 // Wind reads it, too
    volatile bool m_winding;                // scanning because of Wind
    volatile bool m_other;
    bool m_opening;
    std::vector<std::string> m_early;       // log lines that wait for the answer to Open
    bool m_played, m_filling, m_bufferedSent;
    unsigned long m_fillMs;                 // sound to collect before it starts
    bool m_all;                             // all data is there
    unsigned long m_clock, m_baseMs, m_framesIn, m_framesOut;
    std::string m_pcm;                      // not yet written to the sink
    size_t m_frameBytes;
    long m_rate;                            // while scanning
    unsigned long m_scanFrom;
    DWORD m_scanSince;
    DWORD m_lastLog;
    unsigned long m_logBytes, m_interruptions;
};

#endif
