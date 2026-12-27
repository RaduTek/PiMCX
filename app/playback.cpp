/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// playback.cpp - the medium that Media Center plays, see app.h
//
// platform/shared/mediaplayer plays music that the PC converts to PCM, platform/ce/graphplayer
// the original files and Windows Media.
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include "app.h"
#include "../platform/ce/graphplayer.h"
#include "../platform/shared/mediaplayer.h"
#include "../platform/shared/qosport.h"
#include "../platform/shared/waveout.h"

#define IGNORE_PAUSE_MS     1500

static WaveOut s_music;             // belongs to s_player
static MediaPlayer s_player;        // RTSP: music as PCM
static GraphPlayer s_graph;         // HTTP: original files; RTSP: Windows Media
static std::string s_mediaUrl;
static BOOL s_fGraph;               // which of them has the medium
static LONG s_mediaNumber;          // changes only while no medium is open
static QosPort s_qosPort;

// All of these come from the players' threads
class CPlayerHost : public GraphPlayerHost, public QosPortHost
{
public:
    void OnPlayerLog(const std::string &text) { LogPost("media: ", text); }
    void OnPlayerOpened(bool ok) { PostMessage(g_hMain, WM_APP_OPENED, ok, s_mediaNumber); }
    void OnPlayerEvent(PlayerEvent event) { PostMessage(g_hMain, WM_APP_MEDIA, event, s_mediaNumber); }
    void OnPlayerVideo(int width, int height) { g_plane.ShowVideo(width, height); }
    bool PlayerVideoArea(RECT *area, RECT *source) { return g_plane.VideoArea(area, source); }
    void OnQosLog(const std::string &text) { LogPost("qos: ", text); }
};

static CPlayerHost s_playerHost;

void PlaybackStart(void)
{
    if (!s_qosPort.Start(&s_playerHost)) Log("ERROR no port %d: songs start later", QOS_PORT);
}

void PlaybackStop(void)
{
    PlaybackClose();
    s_qosPort.Stop();
}

void PlaybackClose(void)
{
    s_player.Close();
    s_graph.Close();
}

bool PlaybackOpen(const std::string &url)
{
    PlaybackClose();
    s_mediaNumber++;
    s_mediaUrl = url;
    s_fGraph = url.compare(0, 5, "http:") == 0;
    if (!s_fGraph) return s_player.Open(url, &s_music, &s_playerHost);
    return g_settings.files && s_graph.Open(url, &s_playerHost);
}

void PlaybackOpened(WPARAM ok, LPARAM number)
{
    if (number != s_mediaNumber) return;
    // Only the description tells which player it is for
    if (ok == 0 && !s_fGraph && s_player.OtherFormat()) {
        s_player.Close();
        s_fGraph = TRUE;
        if (s_graph.Open(s_mediaUrl, &s_playerHost)) return;
    }
    SessionMediaOpened(ok != 0);
}

void PlaybackEvent(WPARAM kind, LPARAM number)
{
    if (number == s_mediaNumber) SessionMediaEvent((MediaEventKind)kind);
}

long PlaybackPlay(long ms, long rate)
{
    if (s_fGraph) s_graph.Start(ms, rate);
    else s_player.Start(ms, rate);
    return MediaPlayer::MediaRate(rate);
}

static DWORD s_ignoreTick;          // 0: no

void PlaybackIgnorePause(void) { s_ignoreTick = GetTickCount() | 1; }

void PlaybackPause(void)
{
    DWORD tick = s_ignoreTick;

    s_ignoreTick = 0;
    if (tick != 0 && GetTickCount() + 1 - tick < IGNORE_PAUSE_MS) return;
    if (s_fGraph) s_graph.Pause();
    else s_player.Pause();
}

void PlaybackVolume(unsigned long volume)
{
    s_player.SetVolume(volume);
    s_graph.SetVolume(volume);
}

unsigned long PlaybackDuration(void) { return s_fGraph ? s_graph.DurationMs() : s_player.DurationMs(); }
unsigned long PlaybackPosition(void) { return s_fGraph ? s_graph.PositionMs() : s_player.PositionMs(); }
bool PlaybackWind(int direction) { return s_fGraph ? s_graph.Wind(direction) : s_player.Wind(direction); }
bool PlaybackWinding(void) { return s_fGraph ? s_graph.Winding() : s_player.Winding(); }
bool PlaybackPlaying(void) { return s_fGraph ? s_graph.Playing() : s_player.Playing(); }
bool PlaybackSkip(long ms) { return s_fGraph ? s_graph.Skip(ms) : s_player.Skip(ms); }
bool PlaybackHasSpeeds(void) { return s_fGraph && s_graph.HasSpeeds(); }
bool PlaybackIsFile(void) { return s_fGraph != FALSE; }
bool PlaybackWindingVideo(void) { return s_fGraph && s_graph.WindingVideo(); }
unsigned long PlaybackQosConnections(void) { return s_qosPort.Connections(); }
