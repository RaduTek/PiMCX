/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// mediaplayer.cpp - plays a medium from the PC, see mediaplayer.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#define _CRT_SECURE_NO_WARNINGS
#include "mediaplayer.h"
#include "../../core/wmrtp.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using std::string;

#define SLICE_MS        10
#define FIRST_FILL_MS   250                 // sound to collect before it starts: the user waits for it
#define FILL_MS         600                 // the same after the sound has run out
#define GIVE_UP_MS      400                 // lost packets
#define LOW_MS          100                 // with less sound than this they are given up sooner
#define GIVE_UP_LOW_MS  40
#define SILENCE_MS      5000                // no packets: the end, or a broken connection
#define LOG_MS          10000
#define SAME_PLACE_MS   1500                // Start with the current time is not a seek
#define MAX_GAP_FRAMES  (48000 * 5)

MediaPlayer::MediaPlayer()
    : m_sink(NULL), m_host(NULL), m_thread(NULL), m_wantStart(false), m_wantPause(false), m_wantWind(false),
      m_windDirection(0), m_skip(0), m_startMs(-1), m_startRate(1000), m_end(false),
      m_volume(65535), m_duration(0), m_position(0), m_volumeSet(0), m_state(STATE_FAILED), m_winding(false),
      m_other(false)
{
    InitializeCriticalSection(&m_lock);
}

MediaPlayer::~MediaPlayer()
{
    Close();
    DeleteCriticalSection(&m_lock);
}

bool MediaPlayer::Open(const string &url, AudioSink *sink, MediaPlayerHost *host)
{
    Close();
    // A copy of its own: CE's strings may share their memory between threads
    m_url.assign(url.data(), url.size());
    m_sink = sink;
    m_host = host;
    m_end = m_wantStart = m_wantPause = m_wantWind = m_winding = m_other = false;
    m_skip = 0;
    m_state = STATE_READY;
    m_duration = m_position = 0;
    m_thread = CreateThread(NULL, 0, ThreadProc, this, 0, NULL);
    if (m_thread == NULL) return false;
    // It sleeps nearly always, but has to be on time while the interface is drawn
    SetThreadPriority(m_thread, THREAD_PRIORITY_HIGHEST);
    return true;
}

void MediaPlayer::Close()
{
    if (m_thread == NULL) return;
    m_end = true;
    WaitForSingleObject(m_thread, INFINITE);
    CloseHandle(m_thread);
    m_thread = NULL;
    m_state = STATE_FAILED;
    m_winding = false;
}

void MediaPlayer::Start(long ms, long rate)
{
    EnterCriticalSection(&m_lock);
    m_wantStart = true;
    m_wantPause = m_wantWind = false;
    m_skip = 0;
    m_startMs = ms;
    m_startRate = MediaRate(rate);
    LeaveCriticalSection(&m_lock);
}

void MediaPlayer::Pause()
{
    EnterCriticalSection(&m_lock);
    m_wantPause = true;
    m_wantStart = m_wantWind = false;
    LeaveCriticalSection(&m_lock);
}

bool MediaPlayer::Wind(int direction)
{
    State state = m_state;
    bool ok;

    EnterCriticalSection(&m_lock);
    if (m_wantPause) ok = false;
    else if (direction == 0) ok = m_winding || m_wantWind;
    else ok = (state == STATE_PLAYING || state == STATE_SCANNING);
    if (ok) {
        m_wantWind = true;
        m_windDirection = direction;
    }
    LeaveCriticalSection(&m_lock);
    return ok;
}

bool MediaPlayer::Skip(long ms)
{
    State state = m_state;
    bool ok = state == STATE_PLAYING || state == STATE_PAUSED || (state == STATE_SCANNING && m_winding);

    if (!ok) return false;
    EnterCriticalSection(&m_lock);
    m_skip += ms;                           // each press counts
    LeaveCriticalSection(&m_lock);
    return true;
}

DWORD WINAPI MediaPlayer::ThreadProc(LPVOID param)
{
    ((MediaPlayer *)param)->Run();
    return 0;
}

void MediaPlayer::Log(const char *format, ...)
{
    char text[320];
    va_list args;

    va_start(args, format);
    _vsnprintf(text, sizeof(text) - 1, format, args);
    va_end(args);
    text[sizeof(text) - 1] = 0;
    Tell(text);
}

// Writing the log takes the host time, and Media Center is waiting for the
// answer to OpenMedia: the answer comes first
void MediaPlayer::Tell(const string &text)
{
    if (m_opening) m_early.push_back(text);
    else m_host->OnPlayerLog(text);
}

void MediaPlayer::OnRtspLog(const string &text)
{
    Tell(text);
}

void MediaPlayer::Opened(bool ok)
{
    size_t i;

    if (!m_opening) return;
    m_opening = false;
    if (!m_end) m_host->OnPlayerOpened(ok);
    for (i = 0; i < m_early.size(); i++) m_host->OnPlayerLog(m_early[i]);
    m_early.clear();
}

void MediaPlayer::Run()
{
    bool ok;

    m_opening = true;
    m_early.clear();
    m_pcm.erase();
    m_played = m_filling = m_bufferedSent = m_all = false;
    m_fillMs = FIRST_FILL_MS;
    m_interruptions = m_framesIn = m_framesOut = m_baseMs = 0;
    m_volumeSet = 0xFFFFFFFF;
    ok = m_session.Open(m_url, this, &m_end) && Setup();
    Opened(ok);
    if (ok) Play();
    m_session.Close();
    m_sink->Close();
}

bool MediaPlayer::Setup()
{
    const SdpDescription &d = m_session.Description();
    size_t i;

    m_duration = (unsigned long)(d.seconds * 1000);
    if (d.streams.size() != 1 || d.streams[0].encoding != "L16" || d.streams[0].clock < 8000 ||
        d.streams[0].clock > 48000 || d.streams[0].channels < 1 || d.streams[0].channels > 2) {
        for (i = 0; i < d.streams.size() && WmKnown(d.streams[i]); i++) ;
        // MP3 files are better read over HTTP, which Media Center offers next
        m_other = i != 0 && i == d.streams.size() && !(i == 1 && WmIsMpegAudio(d.streams[0]));
        Log(m_other ? "not PCM: for the graph" : "there is no decoder for this");
        return false;
    }
    m_frameBytes = d.streams[0].channels * 2;
    m_clock = d.streams[0].clock;
    if (!m_sink->Open(m_clock, d.streams[0].channels)) {
        Log("ERROR the sound device cannot be opened");
        return false;
    }
    return m_session.Setup();
}

//------------------------------------------------------------------------------
// Playing

void MediaPlayer::Play()
{
    while (!m_end) {
        Command();
        m_session.Poll(SLICE_MS);
        if (m_state == STATE_FAILED) continue;
        if (m_volume != m_volumeSet) {
            m_volumeSet = m_volume;
            m_sink->SetVolume(m_volumeSet);
        }
        if (m_state == STATE_PLAYING) {
            m_session.Feedback();
            if (GetTickCount() - m_lastLog >= LOG_MS) LogPlaying("playing");
        }
        if (m_state == STATE_SCANNING) Scan();
        if (m_session.Gone() && !m_all && m_state != STATE_ENDED) Fail("the PC has closed the connection");
        else m_session.KeepAlive();
    }
    if (m_state == STATE_PLAYING) LogPlaying("closed");
}

void MediaPlayer::Fail(const string &why)
{
    if (m_end) return;
    Tell("ERROR " + why);
    m_state = STATE_FAILED;
    m_session.SetStreaming(false);
    m_sink->Reset();
    m_host->OnPlayerEvent(PLAYER_DISCONNECTED);
}

void MediaPlayer::Command()
{
    bool start, pause, wind;
    long ms, rate, skip;
    int direction;

    EnterCriticalSection(&m_lock);
    start = m_wantStart;
    pause = m_wantPause;
    wind = m_wantWind;
    direction = m_windDirection;
    ms = m_startMs;
    rate = m_startRate;
    skip = m_skip;
    m_skip = 0;
    m_wantStart = m_wantPause = m_wantWind = false;
    LeaveCriticalSection(&m_lock);
    if (m_state == STATE_FAILED) return;
    if (start) DoStart(ms, rate);
    if (start || pause) m_winding = false;
    if (wind) DoWind(direction);
    else if (pause && m_state == STATE_PLAYING) DoPause();
    else if (pause && m_state == STATE_SCANNING) m_state = STATE_PAUSED;
    if (skip != 0) DoSkip(skip);
}

void MediaPlayer::DoPause()
{
    m_state = STATE_PAUSED;
    m_session.SetStreaming(false);
    m_sink->Pause(true);
    LogPlaying("paused");
    m_session.Pause();
}

// After a pause the PC is asked for the same place again: what was collected
// before the pause does not have to fit to what comes after it
void MediaPlayer::DoStart(long ms, long rate)
{
    unsigned long position = m_position, difference, base = 0;

    if (ms < 0) ms = m_state == STATE_ENDED ? 0 : (long)position;
    difference = (unsigned long)ms > position ? ms - position : position - ms;
    if (m_duration != 0 && (unsigned long)ms > m_duration) ms = m_duration;
    if (rate != 1000) {
        DoScan(ms, rate);
        return;
    }
    if (m_state == STATE_PLAYING && difference < SAME_PLACE_MS) return;

    m_session.SetStreaming(false);
    m_session.Pause();
    m_sink->Reset();
    m_pcm.erase();
    m_all = false;
    m_framesIn = m_framesOut = 0;
    // The first PLAY from the start is sent without a range, as in the M0 capture
    if (!m_session.Play(m_played || ms != 0 ? ms : -1, &base)) {
        Fail("the PC does not play");
        return;
    }
    m_played = true;
    m_baseMs = base;
    m_state = STATE_PLAYING;
    m_filling = true;
    m_bufferedSent = false;
    m_lastLog = GetTickCount();
    m_logBytes = m_session.Stream(0).receiver.Bytes();
}

void MediaPlayer::DoWind(int direction)
{
    static const long RATES[] = { 8000, 16000, 32000 };
    static const int COUNT = sizeof(RATES) / sizeof(RATES[0]);
    int i = 0;

    if (direction == 0) {
        if (!m_winding) return;
        m_winding = false;
        DoStart(-1, 1000);
        m_bufferedSent = true;              // Media Center has not asked for this start
        return;
    }
    if (m_state != STATE_PLAYING && m_state != STATE_SCANNING) return;
    if (m_state == STATE_SCANNING && (m_rate > 0) == (direction > 0))
        while (i < COUNT - 1 && RATES[i] <= (m_rate > 0 ? m_rate : -m_rate)) i++;
    m_winding = true;
    DoScan(m_position, direction > 0 ? RATES[i] : -RATES[i]);
}

void MediaPlayer::DoSkip(long ms)
{
    long to = (long)m_position + ms;

    if (m_state != STATE_PLAYING && m_state != STATE_PAUSED && !(m_state == STATE_SCANNING && m_winding)) return;
    Log("skip from %lu ms to %ld ms", (unsigned long)m_position, to);
    m_winding = false;
    if (to < 0) to = 0;
    if (m_duration != 0 && (unsigned long)to >= m_duration) {
        if (m_state == STATE_PAUSED) return;
        m_session.SetStreaming(false);
        m_sink->Reset();
        m_session.Pause();
        m_position = m_duration;
        m_state = STATE_ENDED;
        m_host->OnPlayerEvent(PLAYER_ENDED);
        return;
    }
    m_position = to;
    if (m_state == STATE_PAUSED) return;    // Start asks for it
    m_state = STATE_SCANNING;               // for DoStart: another place, however near
    DoStart(to, 1000);
    m_bufferedSent = true;
}

// Fast forward and rewind: PCM comes only at normal speed. So the PC pauses, and the
// position moves by the clock until the next Start.
void MediaPlayer::DoScan(unsigned long ms, long rate)
{
    if (m_state == STATE_PLAYING) LogPlaying("scanning");
    m_session.SetStreaming(false);
    m_sink->Reset();
    m_session.Pause();
    m_state = STATE_SCANNING;
    m_rate = rate;
    m_scanFrom = m_position = ms;
    m_scanSince = GetTickCount();
    Log("scanning from %lu ms, %ld times the speed", ms, rate / 1000);
    // Media Center can answer this event with Start at normal speed
    if (!m_winding) m_host->OnPlayerEvent(PLAYER_BUFFERED);
}

void MediaPlayer::Scan()
{
    __int64 at = m_scanFrom + (__int64)(GetTickCount() - m_scanSince) * m_rate / 1000;

    if (at < 0) at = 0;
    if (m_duration != 0 && at > (__int64)m_duration) at = m_duration;
    m_position = (unsigned long)at;
    if (at == 0 && m_rate < 0 && m_winding) {
        DoWind(0);
        return;
    }
    // At the start Media Center takes this event as the sign to play again
    if ((at == 0 && m_rate < 0) || (m_duration != 0 && at == (__int64)m_duration && m_rate > 0)) {
        m_state = STATE_ENDED;
        m_winding = false;
        m_host->OnPlayerEvent(PLAYER_ENDED);
    }
}

// Only whole numbers here: on the device a floating-point constant that the compiler
// kept in d8 did not survive the calls to the sound device (docs/plan.md)
unsigned long MediaPlayer::Ms(unsigned long frames) const
{
    return frames / m_clock * 1000 + frames % m_clock * 1000 / m_clock;
}

unsigned long MediaPlayer::QueuedMs() const
{
    unsigned long played = m_sink->PlayedFrames();

    return m_framesIn <= played ? 0 : Ms(m_framesIn - played);
}

// Appends the samples of a packet; silence in place of lost ones
void MediaPlayer::Take(RtpPacket *packet)
{
    size_t size = packet->payload.size() / m_frameBytes * m_frameBytes, skip = 0, i, at;
    RtspStream &s = m_session.Stream(0);
    long gap;

    if (!s.timeKnown) {
        s.firstTime = packet->time;
        s.timeKnown = true;
    }
    gap = (long)(packet->time - (s.firstTime + m_framesIn));
    if (gap > MAX_GAP_FRAMES || gap < -MAX_GAP_FRAMES) {
        Log("time jumps by %ld frames", gap);
        s.firstTime += gap;
    } else if (gap > 0) {
        m_pcm.append(gap * m_frameBytes, '\0');
        m_framesIn += gap;
    } else if (gap < 0) {
        skip = -gap * m_frameBytes;
        if (skip >= size) return;
    }
    // L16 is big-endian (RFC 3551)
    at = m_pcm.size();
    m_pcm.append(packet->payload, skip, size - skip);
    for (i = at; i + 1 < m_pcm.size(); i += 2) {
        char c = m_pcm[i];
        m_pcm[i] = m_pcm[i + 1];
        m_pcm[i + 1] = c;
    }
    m_framesIn += (unsigned long)((size - skip) / m_frameBytes);
}

// From the packets to the sound device
void MediaPlayer::OnRtspData()
{
    RtspStream &s = m_session.Stream(0);
    DWORD now = GetTickCount();
    RtpPacket packet;
    size_t block = m_sink->BlockBytes(), size, pos = 0;
    unsigned long queued, missing;

    if (m_state != STATE_PLAYING) return;
    for (;;) {
        while (s.receiver.Next(&packet)) Take(&packet);
        missing = s.receiver.MissingMs(now);
        if (missing <= GIVE_UP_LOW_MS || (missing <= GIVE_UP_MS && (m_filling || QueuedMs() >= LOW_MS))) break;
        s.receiver.SkipMissing();
    }
    if (s.Complete(now)) m_all = true;
    if (!m_all && now - s.lastPacket > SILENCE_MS) {
        // Without word from the PC: close to the end it is the end
        if (m_duration == 0 || m_baseMs + Ms(m_framesIn) + 2000 < m_duration) {
            Fail("no more data from the PC");
            return;
        }
        Log("no more data, taken as the end");
        m_all = true;
    }

    while (m_pcm.size() - pos >= block || (m_all && m_pcm.size() > pos)) {
        size = m_pcm.size() - pos < block ? m_pcm.size() - pos : block;
        if (!m_sink->Write(m_pcm.data() + pos, size)) break;
        pos += size;
        m_framesOut += (unsigned long)(size / m_frameBytes);
    }
    m_pcm.erase(0, pos);

    queued = QueuedMs();
    if (m_filling && (queued >= m_fillMs || m_all)) {
        m_filling = false;
        m_sink->Pause(false);
        if (!m_bufferedSent) {
            m_bufferedSent = true;
            m_host->OnPlayerEvent(PLAYER_BUFFERED);
        }
    } else if (!m_filling && !m_all && m_sink->Empty()) {
        m_interruptions++;
        Log("the sound has run out: %lu packets received, %lu lost", s.receiver.Received(), s.receiver.Lost());
        m_sink->Pause(true);
        m_filling = true;
        m_fillMs = FILL_MS;
    }
    m_position = m_baseMs + Ms(m_sink->PlayedFrames());
    if (m_all && m_pcm.empty() && !m_filling && m_sink->Empty()) {
        LogPlaying("played to the end");
        if (m_duration != 0) m_position = m_duration;
        m_state = STATE_ENDED;
        m_session.SetStreaming(false);
        m_host->OnPlayerEvent(PLAYER_ENDED);
    }
}

void MediaPlayer::LogPlaying(const char *what)
{
    const RtpReceiver &r = m_session.Stream(0).receiver;
    DWORD now = GetTickCount(), took = now - m_lastLog;
    unsigned long came = Ms((unsigned long)((r.Bytes() - m_logBytes) / m_frameBytes));

    Log("%s: at %lu ms, %lu ms waiting; the PC sent %lu %% of real time; %lu packets, %lu came again, %lu lost; "
        "interrupted %lu times", what, m_position, QueuedMs(),
        took != 0 ? came * 100 / took : 0, r.Received(),
        r.Recovered(), r.Lost(), m_interruptions);
    m_lastLog = now;
    m_logBytes = r.Bytes();
}
