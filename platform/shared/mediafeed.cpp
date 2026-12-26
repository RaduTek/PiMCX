/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// mediafeed.cpp - see mediafeed.h
//
#define _CRT_SECURE_NO_DEPRECATE
#define _CRT_SECURE_NO_WARNINGS
#include "mediafeed.h"
#include <stdarg.h>
#include <stdio.h>

using std::string;

#define SLICE_MS        10
#define GIVE_UP_MS      1000                // lost packets; the PC keeps them for 20 s
#define SILENCE_MS      5000                // no packets at all: the end, or a broken connection
#define NEAR_END_MS     3000
#define HOLD_BYTES      (24 * 1024 * 1024)  // more than this waiting, or
#define STILL_MS        500                 // Wind: no more than one still in this time
#define STILL_LIMIT_MS  3000                // then it tries the next place
#define STILL_SHOWN_MS  400                 // from its arrival until it is seen, about
// Winding: decoders keep pictures back until others follow; VideoCore's keeps two. With
// key frames that would take seconds, so each is sent as often as this.
#define COPIES          3
#define HOLD_MS         60000               // this: the PC has to pause, until a quarter is left

MediaFeed::MediaFeed()
    : m_host(NULL), m_count(0), m_thread(NULL), m_wantPlay(false), m_startKnown(false), m_wantStills(false), m_wantRate(1000), m_wantMs(0), m_startMs(0),
      m_readMs(0), m_bytes(0), m_end(false), m_failed(false), m_playing(false), m_holding(false), m_first(true),
      m_baseMs(0), m_holds(0), m_holdMs(HOLD_MS), m_faster(false), m_rate(1000), m_playSince(0),
      m_stills(false), m_asked(false), m_askedSince(0), m_nextStill(0), m_stillTook(0), m_stillDue(0), m_stillCount(0)
{
    int i;

    InitializeCriticalSection(&m_lock);
    for (i = 0; i < RtspSession::MAX_STREAMS; i++) m_queues[i].ready = CreateEvent(NULL, FALSE, FALSE, NULL);
}

MediaFeed::~MediaFeed()
{
    int i;

    Close();
    for (i = 0; i < RtspSession::MAX_STREAMS; i++) CloseHandle(m_queues[i].ready);
    DeleteCriticalSection(&m_lock);
}

void MediaFeed::Log(const char *format, ...)
{
    char text[320];
    va_list args;

    va_start(args, format);
    _vsnprintf(text, sizeof(text) - 1, format, args);
    va_end(args);
    text[sizeof(text) - 1] = 0;
    m_host->OnFeedLog(text);
}

void MediaFeed::OnRtspLog(const string &text)
{
    m_host->OnFeedLog(text);
}

bool MediaFeed::Open(const string &url, MediaFeedHost *host)
{
    size_t i;

    Close();
    m_host = host;
    m_faster = m_end = m_failed = m_wantPlay = m_startKnown = m_playing = m_holding = m_wantStills = m_stills = false;
    m_first = true;
    m_holds = 0;
    m_bytes = 0;
    if (!m_session.Open(url, this, &m_end)) {
        m_session.Close();
        return false;
    }
    const SdpDescription &d = m_session.Description();
    for (i = 0; i < d.streams.size() && WmKnown(d.streams[i]); i++) {
        if (i == RtspSession::MAX_STREAMS) break;
        m_queues[i].frames.clear();
        m_queues[i].any = m_queues[i].complete = false;
        m_queues[i].packets = WmDepacketizer();
        m_queues[i].video.Init(d.streams[i]);
        m_queues[i].logged = 0;
    }
    if (i == 0 || i != d.streams.size()) {
        Log("there is no decoder for this");
        m_session.Close();
        return false;
    }
    if (m_session.Setup()) {
        m_count = (int)i;
        m_thread = CreateThread(NULL, 0, ThreadProc, this, 0, NULL);
    }
    if (m_thread == NULL) {
        m_session.Close();
        m_count = 0;
        return false;
    }
    SetThreadPriority(m_thread, THREAD_PRIORITY_HIGHEST);   // the sockets keep only little
    return true;
}

void MediaFeed::Cancel()
{
    int i;

    m_end = true;
    for (i = 0; i < RtspSession::MAX_STREAMS; i++) SetEvent(m_queues[i].ready);
}

void MediaFeed::Close()
{
    int i;

    Cancel();
    if (m_thread != NULL) {
        WaitForSingleObject(m_thread, INFINITE);
        CloseHandle(m_thread);
        m_thread = NULL;
    }
    m_session.Close();
    for (i = 0; i < RtspSession::MAX_STREAMS; i++) m_queues[i].frames.clear();
    m_count = 0;
}

void MediaFeed::Seek(unsigned long ms, long rate)
{
    Want(ms, rate, false);
}

void MediaFeed::Wind(unsigned long ms, long rate)
{
    Want(ms, rate, true);
}

void MediaFeed::Want(unsigned long ms, long rate, bool stills)
{
    int i;

    EnterCriticalSection(&m_lock);
    for (i = 0; i < m_count; i++) {
        m_queues[i].frames.clear();
        m_queues[i].any = m_queues[i].complete = false;
    }
    m_bytes = 0;
    m_startKnown = false;
    m_readMs = m_wantMs = ms;
    m_wantRate = rate;
    m_wantStills = stills;
    m_wantPlay = true;
    LeaveCriticalSection(&m_lock);
}

bool MediaFeed::StartMs(unsigned long *ms)
{
    bool known;

    EnterCriticalSection(&m_lock);
    known = m_startKnown;
    *ms = m_startMs;
    LeaveCriticalSection(&m_lock);
    return known;
}

MediaFeed::Result MediaFeed::Read(int stream, FeedFrame *frame, DWORD waitMs)
{
    Queue &q = m_queues[stream];
    Result result = NOTHING;
    int tries;

    for (tries = 0; tries < 2 && result == NOTHING && !m_end; tries++) {
        if (tries != 0) WaitForSingleObject(q.ready, waitMs);
        EnterCriticalSection(&m_lock);
        if (!q.frames.empty()) {
            FeedFrame &f = q.frames.front();
            frame->ms = f.ms;
            frame->durationMs = f.durationMs;
            frame->key = f.key;
            frame->discontinuity = f.discontinuity;
            frame->data.swap(f.data);
            q.frames.pop_front();
            m_bytes -= frame->data.size();
            if (frame->ms > m_readMs) m_readMs = frame->ms;
            result = FRAME;
        } else if (q.complete) result = END;
        LeaveCriticalSection(&m_lock);
    }
    return result;
}

// Under m_lock. The newest frame of the stream that is behind the others.
unsigned long MediaFeed::Newest() const
{
    unsigned long newest = 0xFFFFFFFF;
    int i;

    for (i = 0; i < m_count; i++) {
        if (m_queues[i].complete) continue;
        if (!m_queues[i].any) return 0;
        if (m_queues[i].newest < newest) newest = m_queues[i].newest;
    }
    return newest;
}

bool MediaFeed::AllComplete() const
{
    int i;

    for (i = 0; i < m_count; i++) if (!m_queues[i].complete) return false;
    return true;
}

unsigned long MediaFeed::BufferedMs(unsigned long position)
{
    unsigned long newest;

    EnterCriticalSection(&m_lock);
    newest = Newest();
    LeaveCriticalSection(&m_lock);
    return newest > position ? newest - position : 0;
}

bool MediaFeed::Complete()
{
    bool complete;

    EnterCriticalSection(&m_lock);
    complete = !m_wantPlay && AllComplete();
    LeaveCriticalSection(&m_lock);
    return complete;
}

string MediaFeed::Status()
{
    char text[200];
    string s;
    int i;

    EnterCriticalSection(&m_lock);
    for (i = 0; i < m_count; i++) {
        const RtpReceiver &r = m_session.Stream(i).receiver;
        sprintf(text, "%.8s: %u frames waiting, received up to %lu ms, %lu packets, %lu came again, %lu lost; ",
            m_session.Stream(i).format.kind.c_str(), (unsigned)m_queues[i].frames.size(),
            m_queues[i].any ? m_queues[i].newest : 0, r.Received(), r.Recovered(), r.Lost());
        s += text;
    }
    sprintf(text, "%lu KB", (unsigned long)(m_bytes / 1024));
    LeaveCriticalSection(&m_lock);
    return s + text;
}

//------------------------------------------------------------------------------
// The thread

DWORD WINAPI MediaFeed::ThreadProc(LPVOID param)
{
    ((MediaFeed *)param)->Run();
    return 0;
}

void MediaFeed::Run()
{
    unsigned long ms = 0;
    long rate;
    bool play, stills;

    while (!m_end) {
        EnterCriticalSection(&m_lock);
        play = m_wantPlay;
        ms = m_wantMs;
        rate = m_wantRate;
        stills = m_wantStills;
        LeaveCriticalSection(&m_lock);
        if (play && !m_failed) {
            m_stills = false;
            if (stills) StartStills(ms, rate);
            else DoPlay(ms, rate, false);
        }
        if (m_stills && !m_failed) NextStill();
        m_session.Poll(SLICE_MS);
        if (m_playing) m_session.Feedback();
        if (m_playing || m_holding) Hold();
        if (m_session.Gone() && !m_failed && !AllComplete()) Fail("the PC has closed the connection");
        m_session.KeepAlive();
    }
}

void MediaFeed::Fail(const char *why)
{
    if (m_end || m_failed) return;
    Log("ERROR %s", why);
    m_playing = m_holding = false;
    m_session.SetStreaming(false);
    m_failed = true;
}

void MediaFeed::StartStills(unsigned long ms, long rate)
{
    int i;

    m_playing = m_holding = m_first = m_asked = false;
    m_session.SetStreaming(false);
    m_stills = true;
    m_baseMs = ms;
    m_playSince = m_nextStill = GetTickCount();
    m_stillTook = 100;
    m_stillCount = 0;
    EnterCriticalSection(&m_lock);
    m_rate = rate;
    if (m_wantStills && m_wantMs == ms && m_wantRate == rate) {
        m_wantPlay = false;
        m_startKnown = true;
        m_startMs = m_readMs = ms;
        for (i = 0; i < m_count; i++) if (Format(i).kind != "video") m_queues[i].complete = true;
    }
    LeaveCriticalSection(&m_lock);
    for (i = 0; i < m_count; i++) SetEvent(m_queues[i].ready);
}

// Asks for the place where the winding will be when the still is seen
void MediaFeed::NextStill()
{
    DWORD now = GetTickCount();
    unsigned long start;
    __int64 at;
    int i;

    if (m_asked && now - m_askedSince < STILL_LIMIT_MS) return;
    if (!m_asked && m_playing) {            // the rest is not wanted
        m_playing = false;
        m_session.SetStreaming(false);
        m_session.Pause();
    }
    if ((long)(now - m_nextStill) < 0) return;
    if (m_asked) {
        Log("no key frame within %d ms", STILL_LIMIT_MS);
        m_stillTook = 100;
    }
    m_asked = m_playing = false;
    m_nextStill = now + STILL_MS;
    i = (int)(now - m_playSince + m_stillTook);
    m_stillDue = m_stillCount != 0 && i < (int)m_stillDue + 100 ? m_stillDue + 100 : i;     // always after the last one
    at = m_baseMs + (__int64)(m_stillDue + STILL_SHOWN_MS) * m_rate / 1000;
    if (at < 0 || (DurationMs() != 0 && at >= (__int64)DurationMs())) return;
    for (i = 0; i < m_count; i++) {
        m_queues[i].packets.Reset();
        m_queues[i].video.Restart();
        m_queues[i].skipTo = 0;
    }
    if (!m_session.Play((long)at, &start, true)) {
        Fail("the PC does not play");
        return;
    }
    m_asked = m_playing = true;
    m_askedSince = now;
}

// goOn: what is in the queues stays
void MediaFeed::DoPlay(unsigned long ms, long rate, bool goOn)
{
    unsigned long start = 0;
    bool ok;
    int i;

    m_playing = m_holding = false;
    m_session.SetStreaming(false);
    for (i = 0; i < m_count; i++) {
        m_queues[i].packets.Reset();
        if (goOn) m_queues[i].skipTo = m_queues[i].any ? m_queues[i].newest + 1 : 0;
        else {
            m_queues[i].skipTo = 0;
            m_queues[i].video.Restart();
        }
    }
    // The first PLAY from the start is sent without a range, as in the M0 capture
    // Faster than it plays: lively scenes come late at the constant rate of the PC
    ok = m_session.Play(m_first && ms == 0 && rate == 1000 ? -1 : (long)ms, &start, true, rate);
    m_first = false;
    if (!ok) {
        Fail("the PC does not play");
        return;
    }
    m_baseMs = start;
    EnterCriticalSection(&m_lock);
    m_faster = m_session.Faster();
    m_rate = m_session.Scale();
    if (!goOn && m_wantMs == ms && m_wantRate == rate) {
        m_wantPlay = false;
        m_startKnown = true;
        m_startMs = m_readMs = start;
        // No sound comes then; whoever waits for it is not to wait
        for (i = 0; i < m_count && m_rate != 1000; i++) if (Format(i).kind != "video") m_queues[i].complete = true;
    }
    LeaveCriticalSection(&m_lock);
    for (i = 0; i < m_count; i++) SetEvent(m_queues[i].ready);
    m_playSince = GetTickCount();
    m_playing = true;
}

void MediaFeed::OnRtspData()
{
    DWORD now = GetTickCount(), last = 0;
    bool any = false, wanted;
    int i;

    if (!m_playing) return;
    EnterCriticalSection(&m_lock);
    wanted = m_wantPlay;
    LeaveCriticalSection(&m_lock);
    if (wanted) return;                     // for the place before a seek
    if (m_stills) {
        for (i = 0; i < m_count && m_asked; i++) if (Format(i).kind == "video") Take(i);
        return;
    }
    for (i = 0; i < m_count; i++) {
        Take(i);
        if (!any || (long)(m_session.Stream(i).lastPacket - last) > 0) last = m_session.Stream(i).lastPacket;
        any = true;
    }
    if (AllComplete()) {
        m_playing = false;
        Log("everything received; %s", Status().c_str());
    } else if ((long)(now - last) > SILENCE_MS && m_rate != 1000) {
        // Key frames can be far apart. It is the end when the clock is beyond the medium.
        __int64 at = m_baseMs + (__int64)(now - m_playSince) * m_rate / 1000;
        if (at < 0 || (DurationMs() != 0 && at > (__int64)DurationMs())) End();
    } else if ((long)(now - last) > SILENCE_MS) {
        // Without word from the PC: close to the end it is the end
        EnterCriticalSection(&m_lock);
        wanted = DurationMs() != 0 && Newest() + NEAR_END_MS >= DurationMs();
        LeaveCriticalSection(&m_lock);
        if (!wanted) Fail("no more data from the PC");
        End();
    }
}

// Nothing more comes. After a failure the readers find that out themselves.
void MediaFeed::End()
{
    int i;

    EnterCriticalSection(&m_lock);
    for (i = 0; i < m_count && !m_failed; i++) m_queues[i].complete = true;
    LeaveCriticalSection(&m_lock);
    for (i = 0; i < m_count; i++) SetEvent(m_queues[i].ready);
}

// From the packets to the queue
void MediaFeed::Take(int i)
{
    RtspStream &s = m_session.Stream(i);
    Queue &q = m_queues[i];
    DWORD now = GetTickCount();
    RtpPacket packet;
    WmFrame frame;
    char text[200];
    long ms;
    size_t k;
    int pos;

    if (q.complete) return;
    for (;;) {
        while (s.receiver.Next(&packet)) {
            if (!s.timeKnown) {
                s.firstTime = packet.time;
                s.timeKnown = true;
            }
            q.packets.Add(packet);
        }
        if (s.receiver.MissingMs(now) <= GIVE_UP_MS) break;
        s.receiver.SkipMissing();
        q.packets.Lost();
    }
    while (q.packets.Next(&frame)) {
        // The clocks of the formats known so far count ms
        if (m_stills) {
            now = GetTickCount();
            if (!m_asked || !frame.key) continue;
            m_asked = false;
            m_stillTook = now - m_askedSince;
            if (m_stillCount++ < 5) Log("still for %lu ms: %u bytes after %lu ms", m_stillDue, (unsigned)frame.data.size(), m_stillTook);
            q.video.Prepare(&frame.data);
            frame.discontinuity = true;
            now -= m_playSince;
            if (now > m_stillDue) m_stillDue = now;
            Put(&q, &frame, m_baseMs + m_stillDue);
            continue;
        }
        ms = (long)(frame.time - s.firstTime);
        if (s.format.clock > 0 && s.format.clock != 1000) ms = (long)(ms * 1000.0 / s.format.clock);
        ms += (long)m_baseMs;
        if (ms < 0) ms = 0;
        if ((unsigned long)ms < q.skipTo) continue;
        q.skipTo = 0;
        if (q.logged < 2) {
            pos = sprintf(text, "%.8s frame at %ld ms, %u bytes%s:", s.format.kind.c_str(), ms, (unsigned)frame.data.size(),
                frame.key ? ", key" : "");
            for (k = 0; k < frame.data.size() && k < 40; k++) pos += sprintf(text + pos, "%s%02x", k % 4 == 0 ? " " : "",
                (unsigned char)frame.data[k]);
            q.logged++;
            m_host->OnFeedLog(text);
        }
        if (s.format.kind == "video") q.video.Prepare(&frame.data);
        Put(&q, &frame, ms);
    }
    if (q.packets.Unknown() != 0 && q.logged < 3) {
        q.logged = 3;
        Log("ERROR %.8s: packets in an unknown form", s.format.kind.c_str());
    }
    if (s.Complete(now) && !m_stills) {
        EnterCriticalSection(&m_lock);
        if (!m_wantPlay) q.complete = true;
        LeaveCriticalSection(&m_lock);
        SetEvent(q.ready);
    }
}

void MediaFeed::Put(Queue *q, WmFrame *frame, unsigned long ms)
{
    int copies = m_rate != 1000 && frame->key ? COPIES : 1, i;

    EnterCriticalSection(&m_lock);
    for (i = 0; i < copies && !m_wantPlay; i++) {
        q->frames.push_back(FeedFrame());
        FeedFrame &f = q->frames.back();
        f.ms = ms + i;
        f.durationMs = frame->durationMs;
        f.key = frame->key;
        f.discontinuity = frame->discontinuity && i == 0;
        if (i + 1 < copies) f.data = frame->data;
        else f.data.swap(frame->data);
        m_bytes += f.data.size();
        // With frames that are shown in another order the newest is not the last
        if (!q->any || f.ms > q->newest) q->newest = f.ms;
        q->any = true;
    }
    LeaveCriticalSection(&m_lock);
    SetEvent(q->ready);
}

// Pauses the PC when too much waits, and lets it go on
void MediaFeed::Hold()
{
    unsigned long newest, ahead;
    size_t bytes;
    bool wanted;

    EnterCriticalSection(&m_lock);
    newest = Newest();
    ahead = newest > m_readMs ? newest - m_readMs : 0;
    bytes = m_bytes;
    wanted = m_wantPlay || AllComplete();
    LeaveCriticalSection(&m_lock);
    if (wanted || m_rate != 1000) return;   // key frames come by the clock
    if (m_playing && (bytes > HOLD_BYTES || ahead > m_holdMs)) {
        m_playing = false;
        m_holding = true;
        m_session.SetStreaming(false);
        m_session.Pause();
        if (m_holds++ < 5) Log("enough for %lu ms, the PC pauses", ahead);
    } else if (m_holding && ahead < m_holdMs / 4 && bytes < HOLD_BYTES / 2) DoPlay(newest, 1000, true);
}
