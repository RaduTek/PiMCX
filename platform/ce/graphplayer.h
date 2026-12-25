/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// graphplayer.h - plays the original files of Media Center's HTTP server, sound
// and video, with Windows CE's DirectShow filters
//
// It is used like MediaPlayer (platform/shared). The graph has a thread of its own,
// which also owns the window of the video renderer. That window fills the screen
// below the UI plane; the plane shows the video where it is transparent.
//
#ifndef PIMCX_GRAPHPLAYER_H
#define PIMCX_GRAPHPLAYER_H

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

class GraphPlayer : public HttpRelayHost
{
public:
    GraphPlayer();
    ~GraphPlayer();
    // As in MediaPlayer
    bool Open(const std::string &url, GraphPlayerHost *host);
    void Close();
    void Start(long ms, long rate);
    void Pause();
    bool Wind(int direction);
    void SetVolume(unsigned long volume) { m_volume = volume; }
    unsigned long DurationMs() const { return m_duration; }
    unsigned long PositionMs() const { return m_position; }

    virtual void OnRelayLog(const std::string &text);

private:
    enum State { STATE_READY, STATE_PLAYING, STATE_SCANNING, STATE_PAUSED, STATE_ENDED, STATE_FAILED };

    static DWORD WINAPI ThreadProc(LPVOID param);
    void Run();
    bool Build();
    void Explain();
    void Release();
    void Play();
    void Command();
    void DoStart(long ms, long rate);
    void DoWind(int direction);
    void DoScan(unsigned long ms, long rate);
    void Scan();
    void Events();
    void ShowWindow();
    void PlaceVideo();
    void LogGraph();
    void Fail(const char *why, long code);
    bool Seek(unsigned long ms);
    void Log(const char *format, ...);
    void Tell(const std::string &text);
    void Opened(bool ok);

    std::string m_url;
    GraphPlayerHost *m_host;
    HttpRelay m_relay;
    HANDLE m_thread, m_wake;
    CRITICAL_SECTION m_lock;                // for the next seven and m_early
    bool m_wantStart, m_wantPause, m_wantWind;
    int m_windDirection;
    long m_startMs, m_startRate;
    bool m_opening;
    std::vector<std::string> m_early;       // log lines that wait for the answer to Open
    volatile bool m_end;
    volatile unsigned long m_volume, m_duration, m_position;
    volatile State m_state;                 // Wind reads it, too
    volatile bool m_winding;                // scanning because of Wind

    // The thread's own
    IGraphBuilder *m_graph;
    IMediaControl *m_control;
    IMediaEventEx *m_event;
    IMediaSeeking *m_seeking;
    IBasicAudio *m_audio;                   // NULL: no sound
    IBasicVideo *m_video;                   // NULL: no video
    IVideoWindow *m_window;
    unsigned long m_volumeSet;
    long m_width, m_height;                 // of the video as it is to be shown
    RECT m_area, m_source;
    bool m_starting, m_quiet;               // waits until it runs; Media Center has not asked for that
    DWORD m_startSince, m_lastLog;
    long m_rate;                            // while scanning
    unsigned long m_scanFrom;
    DWORD m_scanSince;
};

#endif
