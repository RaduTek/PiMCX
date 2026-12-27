/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// wmrtp.h - Windows Media over RTP: joins packets to frames and prepares the
// formats and frames for decoders. The packet format is taken from the M0 capture
// (docs/protocol.md), not from a specification.
//
#ifndef PIMCX_WMRTP_H
#define PIMCX_WMRTP_H

#include "rtp.h"
#include "rtsp.h"
#include <deque>
#include <string>

struct WmFrame
{
    unsigned long time;                     // RTP timestamp
    unsigned long durationMs;               // 0 = not known
    bool key;                               // video only
    bool discontinuity;                     // something is missing before it
    std::string data;
};

class WmDepacketizer
{
public:
    // mpegAudio: packets of RFC 2250, see WmIsMpegAudio
    explicit WmDepacketizer(bool mpegAudio = false) : m_mpegAudio(mpegAudio), m_unknown(0) { Reset(); }
    void Reset();
    void Add(const RtpPacket &packet);
    void Lost();                            // a packet is missing here
    bool Next(WmFrame *frame);
    unsigned long Unknown() const { return m_unknown; }     // packets in a form that is not known

private:
    void AddMpegAudio(const RtpPacket &packet);

    std::deque<WmFrame> m_frames;
    WmFrame m_frame;
    bool m_mpegAudio, m_open, m_gap;
    unsigned long m_unknown;
};

// Whether the decoders can be given this stream at all
bool WmKnown(const SdpStream &stream);
// MP3 as it is, which comes with the video of AVI files
bool WmIsMpegAudio(const SdpStream &stream);
// WAVEFORMATEX with the codec data
std::string WmAudioFormat(const SdpStream &stream);
// VIDEOINFOHEADER, or VIDEOINFOHEADER2 (info2), with the codec data
std::string WmVideoFormat(const SdpStream &stream, bool *info2);

// Brings frames into the form that VideoCore's decoder wants: with start codes,
// and with the sequence headers in front of the first one
class WmVideoFrames
{
public:
    void Init(const SdpStream &stream);
    void Restart() { m_first = true; }      // the decoder starts anew
    void Prepare(std::string *data);

private:
    std::string m_codec, m_headers;
    bool m_first, m_mpeg4;
};

#endif
