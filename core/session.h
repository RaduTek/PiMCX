/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// session.h - the extender's side of a Media Center session: answers the
// calls on the three control channels
//
// McxSess: session state ([MS-DSMN]); devcaps: capabilities ([MS-DSPA]);
// avctrl: media control ([MS-DMCT]) and its properties ([MS-DSPA]).
//
#ifndef PIMCX_SESSION_H
#define PIMCX_SESSION_H

#include <map>
#include <string>
#include "dslr.h"

enum SessionChannel { CHANNEL_SESSION, CHANNEL_DEVCAPS, CHANNEL_MEDIA, CHANNEL_SPLASH, CHANNEL_COUNT };
extern const char * const SESSION_CHANNEL_NAMES[CHANNEL_COUNT];

// Capabilities ([MS-DSPA] 2.2.1.3.1.2) that are answered with "yes" by default:
// remote rendering, big-endian scene data
extern const char SESSION_DEFAULT_CAPS[];

struct SessionSettings {
    std::string caps;           // three-letter names, separated by commas
    std::string hostAddress;    // the PC's address, as text
};

class SessionHost
{
public:
    virtual ~SessionHost() {}
    virtual void SendReply(int channel, const std::string &data) = 0;
    virtual void OnShellActive() = 0;
    // reason: [MS-DSMN] 2.2.1.1; 2 = initialization error, 15 = closed by the user
    virtual void OnShellDisconnect(unsigned long reason) = 0;
    virtual void OnLog(const std::string &text) = 0;
    // The PC wants to play something and waits for the answer. True: the host
    // calls OpenMediaDone later. False: refused.
    virtual bool OnOpenMedia(const std::string &) { return false; }
    // The PC has closed the medium, or OpenMedia is not waited for any more
    virtual void OnCloseMedia() {}
    // Only while a medium is open. Times in milliseconds; -1 = go on where it was paused.
    // Speeds in thousandths, negative = backwards; returns the one it plays with.
    virtual long OnStartMedia(long, long) { return 1000; }
    virtual void OnPauseMedia() {}
    virtual unsigned long MediaDuration() { return 0; }
    virtual unsigned long MediaPosition() { return 0; }
    virtual void OnVolume(unsigned long) {}     // 0 (also when muted) to 65535
};

// [MS-DMCT] 2.2.2.1.2
enum MediaEventKind { MEDIA_BUFFERED = 1, MEDIA_ENDED = 2, MEDIA_DISCONNECTED = 3 };

class Session
{
public:
    Session();
    void Init(SessionHost *host, const SessionSettings &settings);
    // Data that arrived on one of the control channels (not CHANNEL_SPLASH)
    void Receive(int channel, const unsigned char *data, size_t size);
    void OpenMediaDone(bool ok);            // does nothing if nobody waits
    // Tells the PC. MEDIA_DISCONNECTED: the medium cannot be played (any more), whatever the reason
    void MediaEvent(MediaEventKind kind);
    bool HasCap(const char *name) const;
    unsigned long Heartbeats() const { return m_heartbeats; }

private:
    enum Service { SERVICE_UNKNOWN, SERVICE_SESSION, SERVICE_PROPERTIES, SERVICE_MEDIA };

    void Request(int channel, const DslrMessage &m);
    void SessionCall(int channel, const DslrMessage &m);
    void LogShortcuts(const DslrMessage &m);
    void PropertyCall(int channel, const DslrMessage &m);
    void MediaCall(int channel, const DslrMessage &m);
    void Reply(int channel, const DslrMessage &m, unsigned long result, const std::string &params);
    void Unknown(int channel, const DslrMessage &m);
    void Call(int channel, unsigned long service, unsigned long function, const std::string &args, const char *what);
    void Answer(int channel, const DslrMessage &m);

    SessionHost *m_host;
    SessionSettings m_settings;
    std::map<unsigned long, int> m_services[CHANNEL_COUNT];     // by service handle
    unsigned long m_heartbeats, m_muted, m_volume;
    bool m_mediaOpen;
    int m_queries;                          // of position and duration that were logged
    unsigned long m_events;                 // our handle for the PC's event service; 0 = none
    unsigned long m_lastService, m_lastCall;
    std::map<unsigned long, std::string> m_calls;   // ours, not answered yet
    bool m_opening;                         // OpenMedia has not been answered
    bool m_started, m_mediaFailed;          // the medium that is open: Start has come; it cannot be played
    DslrMessage m_open;                     // the call; its arguments are not valid any more
};

#endif
