/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// mediafeed.h - Windows Media over RTP for a player: a thread receives the streams
// and keeps their frames until they are read
//
// The PC sends at the speed of the medium, but at a constant bit rate, so frames of
// lively scenes come seconds too late (docs/protocol.md). The player has to collect
// some time in advance: BufferedMs. When too much waits, because the player pauses,
// the PC is paused, too, and asked for the rest later.
//
#ifndef PIMCX_MEDIAFEED_H
#define PIMCX_MEDIAFEED_H

#include "rtspsession.h"            // first: Visual Studio 2008 cannot compile the SDK's stdlib.h after <deque>
#include <deque>
#include "../../core/wmrtp.h"

struct FeedFrame
{
    unsigned long ms;                       // position in the medium
    unsigned long durationMs;               // 0 = not known
    bool key, discontinuity;
    std::string data;
};

class MediaFeedHost
{
public:
    virtual ~MediaFeedHost() {}
    virtual void OnFeedLog(const std::string &text) = 0;    // from the feed's thread, too
};

class MediaFeed : public RtspSessionHost
{
public:
    enum Result { FRAME, NOTHING, END };

    MediaFeed();
    ~MediaFeed();
    // Returns when the streams are set up. False: not possible, or not known formats.
    bool Open(const std::string &url, MediaFeedHost *host);
    void Cancel();                          // from any thread: nothing waits any more
    void Close();
    // How much may wait before the PC has to pause; before Open
    void SetHoldMs(unsigned long ms) { m_holdMs = ms; }

    int Streams() const { return m_count; }
    const SdpStream &Format(int i) const { return m_session.Description().streams[i]; }
    unsigned long DurationMs() const { return (unsigned long)(m_session.Description().seconds * 1000); }

    // Drops everything and asks the PC for this place. Returns at once. No Read before.
    void Seek(unsigned long ms);
    // Where the PC really starts; false: not known yet
    bool Faster() const { return m_faster; }    // the PC sends faster than it plays; with StartMs
    bool StartMs(unsigned long *ms);
    // Any thread, one for each stream
    Result Read(int stream, FeedFrame *frame, DWORD waitMs);

    // What has been received after this position, of the stream that has the least
    unsigned long BufferedMs(unsigned long position);
    bool Complete();                        // everything up to the end has been received
    bool Failed() const { return m_failed; }
    std::string Status();                   // for logs

    virtual void OnRtspLog(const std::string &text);
    virtual void OnRtspData();

private:
    struct Queue
    {
        std::deque<FeedFrame> frames;       // under m_lock, as the next three
        bool any, complete;
        unsigned long newest;
        unsigned long skipTo;               // after an interruption: older frames are there already
        HANDLE ready;
        WmDepacketizer packets;             // the thread's own
        WmVideoFrames video;
        int logged;
    };

    static DWORD WINAPI ThreadProc(LPVOID param);
    void Run();
    void DoPlay(unsigned long ms, bool goOn);
    void Take(int i);
    void Hold();
    void Fail(const char *why);
    void Log(const char *format, ...);
    unsigned long Newest() const;
    bool AllComplete() const;

    MediaFeedHost *m_host;
    RtspSession m_session;
    Queue m_queues[RtspSession::MAX_STREAMS];
    int m_count;
    HANDLE m_thread;
    CRITICAL_SECTION m_lock;                // for the queues and the next six
    bool m_wantPlay, m_startKnown;
    unsigned long m_wantMs, m_startMs, m_readMs;
    size_t m_bytes;                         // in the queues
    volatile bool m_end, m_failed;

    // The thread's own
    bool m_playing, m_holding, m_first;
    unsigned long m_baseMs, m_holds, m_holdMs;
    volatile bool m_faster;
};

#endif
