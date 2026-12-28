/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// graphplayer.h - plays sound and video with Windows CE's DirectShow filters: the
// original files of Media Center's HTTP server, and what the PC sends as Windows
// Media over RTSP
//
// It is used like MediaPlayer (platform/shared). The graph has a thread of its own,
// which also owns the window of the video renderer. That window fills the screen
// below the UI plane; the plane shows the video where it is transparent. Video that is
// decoded in software goes to our own renderer (yuvrender), which has no window.
//
#ifndef PIMCX_GRAPHPLAYER_H
#define PIMCX_GRAPHPLAYER_H

#include "feedsource.h"
#include "yuvrender.h"
#include "../shared/httprelay.h"
#include "../shared/mediaplayer.h"

struct IGraphBuilder;
struct IMediaControl;
struct IMediaEventEx;
struct IMediaSeeking;
struct IBasicAudio;
struct IBasicVideo;
struct IVideoWindow;

// Called on the player's threads; not after Close
class GraphPlayerHost : public MediaPlayerHost
{
public:
    virtual void OnPlayerVideo(int width, int height) = 0;      // there is a video; 0, 0: not any more
    // Where the video belongs, in pixels of the screen, and which part of it; false: nowhere now
    virtual bool PlayerVideoArea(RECT *area, RECT *source) = 0;
};

class GraphPlayer : public HttpRelayHost, public MediaFeedHost
{
public:
    GraphPlayer();
    ~GraphPlayer();
    // As in MediaPlayer
    bool Open(const std::string &url, GraphPlayerHost *host);
    void Close();
    void Start(long ms, long rate);
    void Pause();
    bool Wind(int direction);               // false: the button is only for Media Center
    bool Winding() const { return m_winding || m_wantWind; }
    bool Playing() const { return (m_state == STATE_PLAYING || m_state == STATE_SCANNING) && !m_wantPause; }
    bool Skip(long ms);
    bool HasSpeeds() const { return m_speeds; }     // Media Center winds it
    bool WindingVideo() const { return m_winding && m_picture; }
    void SetVolume(unsigned long volume) { m_volume = volume; }
    unsigned long DurationMs() const { return m_duration; }
    unsigned long PositionMs() const { return m_position; }

    virtual void OnRelayLog(const std::string &text);
    virtual void OnFeedLog(const std::string &text);

private:
    enum State { STATE_READY, STATE_PLAYING, STATE_SCANNING, STATE_PAUSED, STATE_ENDED, STATE_FAILED };

    static DWORD WINAPI ThreadProc(LPVOID param);
    void Run();
    bool Build();
    bool BuildFeed();
    bool Finish();
    bool Cue();
    void Fill();
    void Explain();
    void Release();
    void Play();
    void Command();
    void DoStart(long ms, long rate);
    void DoWind(int direction);
    void DoSkip(long ms);
    void DoScan(unsigned long ms, long rate);
    void Scan();
    // The feed has pictures at another speed, from the PC or, if m_winding, one by one
    bool Winds() const { return m_state == STATE_SCANNING && m_feedRate != 1000; }
    void WindFeed(unsigned long ms, long rate);
    void SetClock(bool system);
    void Events();
    void DropEvents();
    bool HasVideo() const { return m_window != NULL || m_yuv.Active(); }
    void ShowWindow();
    void PlaceVideo();
    void LogPlace(bool refused);
    void LimitBuffers();
    void LogGraph();
    void Fail(const char *why, long code);
    bool Seek(unsigned long ms, long rate = 1000);
    void Log(const char *format, ...);
    void Tell(const std::string &text);
    void Opened(bool ok);

    std::string m_url;
    GraphPlayerHost *m_host;
    HttpRelay m_relay;                      // HTTP
    MediaFeed m_feed;                       // RTSP
    FeedSource m_feedSource;
    bool m_rtsp;                            // which of them
    HANDLE m_thread, m_wake;
    CRITICAL_SECTION m_lock;                // for the next eight and m_early
    bool m_wantStart, m_wantPause, m_wantWind;
    int m_windDirection;
    long m_skip;                            // 0: not wanted
    long m_startMs, m_startRate;
    bool m_opening;
    std::vector<std::string> m_early;       // log lines that wait for the answer to Open
    volatile bool m_end;
    volatile unsigned long m_volume, m_duration, m_position;
    volatile State m_state;                 // Wind reads it, too
    volatile bool m_winding;                // scanning because of Wind
    volatile bool m_picture;                // it has video
    volatile bool m_speeds;                 // Media Center asks for other speeds itself

    // The thread's own
    IGraphBuilder *m_graph;
    IMediaControl *m_control;
    IMediaEventEx *m_event;
    IMediaSeeking *m_seeking;               // not used with RTSP
    IBasicAudio *m_audio;                   // NULL: no sound
    IBasicVideo *m_video;                   // NULL: no video
    IVideoWindow *m_window;
    YuvRenderer m_yuv;                      // or this one instead of the two
    unsigned long m_volumeSet;
    long m_width, m_height;                 // of the video as it is to be shown
    long m_codedWidth;                      // as the renderer counts
    RECT m_area, m_source;
    bool m_starting, m_quiet;               // waits until it runs; Media Center has not asked for that
    DWORD m_startSince, m_lastLog;
    bool m_filling;                         // RTSP: collects before it runs
    unsigned long m_fillMs, m_baseMs, m_fills;
    long m_rate;                            // while scanning
    long m_feedRate;                        // RTSP: what the PC was asked for
    bool m_systemClock;
    unsigned long m_scanFrom;
    DWORD m_scanSince;
};

#endif
