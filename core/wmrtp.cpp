/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// wmrtp.cpp - Windows Media over RTP, see wmrtp.h
//
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "wmrtp.h"

using std::string;

#define HEADER          17                  // 0xC1, time of sending (ms), NTP time, time of sending again
#define FIRST_BYTE      0xC1

// The byte after it
#define FLAG_TIME       0x01                // more about the frame follows
#define FLAG_BREAK      0x08
#define FLAG_KEY        0x10
#define FLAG_FIRST      0x40                // piece of the frame
#define FLAG_LAST       0x80

// The byte after that
#define INFO_EXTENSION  0x01
#define INFO_TIME       0x20                // 8 bytes, ms from the start

static unsigned char At(const string &s, size_t pos)
{
    return (unsigned char)s[pos];
}

void WmDepacketizer::Reset()
{
    m_frames.clear();
    m_frame.data.erase();
    m_open = m_gap = false;
}

void WmDepacketizer::Lost()
{
    m_open = false;
    m_gap = true;
}

// RFC 2250: 2 bytes 0, 2 bytes offset in the frame, then whole frames or a piece of a large
// one. The decoder finds the frames itself, so each packet can be handed on alone.
void WmDepacketizer::AddMpegAudio(const RtpPacket &packet)
{
    const string &p = packet.payload;

    if (p.size() <= 4 || At(p, 0) != 0 || At(p, 1) != 0 ||
        (At(p, 2) == 0 && At(p, 3) == 0 && (p.size() < 8 || At(p, 4) != 0xFF || (At(p, 5) & 0xE0) != 0xE0))) {
        m_unknown++;
        Lost();
        return;
    }
    m_frame.time = packet.time;
    m_frame.durationMs = 0;
    m_frame.key = true;
    m_frame.discontinuity = m_gap;
    m_frame.data.assign(p, 4, string::npos);
    m_frames.push_back(m_frame);
    m_gap = false;
}

void WmDepacketizer::Add(const RtpPacket &packet)
{
    if (m_mpegAudio) {
        AddMpegAudio(packet);
        return;
    }
    const string &p = packet.payload;
    size_t pos = HEADER + 1, size;
    unsigned char flags, info, id = 0;
    unsigned long duration = 0;

    if (p.size() <= HEADER || At(p, 0) != FIRST_BYTE ||
        (At(p, HEADER) & ~(FLAG_TIME | FLAG_BREAK | FLAG_KEY | FLAG_FIRST | FLAG_LAST)) != 0) {
        m_unknown++;
        Lost();
        return;
    }
    flags = At(p, HEADER);
    if (flags & FLAG_TIME) {
        info = pos < p.size() ? At(p, pos) : 0;
        pos++;
        if ((info & ~(INFO_EXTENSION | INFO_TIME)) != 0) {
            m_unknown++;
            Lost();
            return;
        }
        if (info & INFO_TIME) pos += 8;
        for (id = 0; (info & INFO_EXTENSION) != 0 && (id & 0x80) == 0 && pos + 2 <= p.size(); ) {
            id = At(p, pos);
            size = At(p, pos + 1);
            pos += 2;
            // The only one seen: the duration in ms, 2 bytes, little-endian
            if (size == 2 && pos + 2 <= p.size()) duration = At(p, pos) | (At(p, pos + 1) << 8);
            pos += size;
        }
        if ((info & INFO_EXTENSION) != 0 && (id & 0x80) == 0) pos = p.size() + 1;    // cut off
    }
    if (pos > p.size()) {
        m_unknown++;
        Lost();
        return;
    }
    if (flags & FLAG_FIRST) {
        if (m_open) m_gap = true;           // the one before has no end
        m_open = true;
        m_frame.data.erase();
        m_frame.time = packet.time;
        m_frame.durationMs = duration;
        m_frame.key = (flags & FLAG_KEY) != 0;
        m_frame.discontinuity = m_gap || (flags & FLAG_BREAK) != 0;
    } else if (!m_open) return;             // the start is missing
    else if (packet.time != m_frame.time) {
        Lost();
        return;
    }
    m_frame.data.append(p, pos, string::npos);
    if (flags & FLAG_LAST) {
        m_frames.push_back(m_frame);
        m_open = m_gap = false;
    }
}

bool WmDepacketizer::Next(WmFrame *frame)
{
    if (m_frames.empty()) return false;
    frame->time = m_frames.front().time;
    frame->durationMs = m_frames.front().durationMs;
    frame->key = m_frames.front().key;
    frame->discontinuity = m_frames.front().discontinuity;
    frame->data.swap(m_frames.front().data);
    m_frames.pop_front();
    return true;
}

//------------------------------------------------------------------------------
// Formats

static void Little(string *s, unsigned long v, int bytes)
{
    for (; bytes > 0; bytes--, v >>= 8) *s += (char)v;
}

static unsigned long Number(const SdpStream &s, const char *name)
{
    return strtoul(RtspParameter(s.parameters, name).c_str(), NULL, 10);
}

bool WmIsMpegAudio(const SdpStream &s)
{
    return s.kind == "audio" && s.encoding == "MPA" && s.clock == 90000 && Number(s, "layer") == 3 &&
        Number(s, "samplerate") >= 8000;
}

static unsigned long AudioTag(const SdpStream &s)
{
    string version = RtspParameter(s.parameters, "version");

    if (WmIsMpegAudio(s)) return 0x55;
    if (s.encoding != "wma") return 0;
    if (version == "STD") return 0x161;
    if (version == "PRO") return 0x162;     // these two have not been seen
    return version == "LSL" ? 0x163 : 0;
}

bool WmKnown(const SdpStream &s)
{
    if (s.kind == "audio") return AudioTag(s) != 0 && s.channels >= 1;
    if (s.kind != "video" || s.width <= 0 || s.height <= 0 || s.codec.size() != 4) return false;
    return s.encoding == "wmv" || (s.encoding == "x-wmf-pf" && !s.formatBlock.empty());
}

string WmAudioFormat(const SdpStream &s)
{
    unsigned long rate = Number(s, "samplerate"), bits = Number(s, "bitrate");
    string f;

    Little(&f, AudioTag(s), 2);
    Little(&f, s.channels, 2);
    Little(&f, rate, 4);
    Little(&f, bits / 8, 4);
    if (WmIsMpegAudio(s)) {                 // MPEGLAYER3WAVEFORMAT
        Little(&f, 1, 2);
        Little(&f, 0, 2);
        Little(&f, 12, 2);
        Little(&f, 1, 2);
        Little(&f, 0, 4);
        Little(&f, (rate >= 32000 ? 144 : 72) * bits / rate, 2);
        Little(&f, 1, 2);
        Little(&f, 0, 2);
        return f;
    }
    Little(&f, Number(s, "blocksize"), 2);
    Little(&f, Number(s, "samplesize"), 2);
    Little(&f, (unsigned long)s.codecData.size(), 2);
    return f + s.codecData;
}

string WmVideoFormat(const SdpStream &s, bool *info2)
{
    string f;
    int i;

    *info2 = s.formatInfo2;
    if (!s.formatBlock.empty()) return s.formatBlock;
    *info2 = false;
    f.assign(32, '\0');                     // both rectangles: everything
    Little(&f, s.bitRate, 4);
    Little(&f, 0, 4);
    Little(&f, s.framesPerSecond > 0 ? (unsigned long)(1e7 / s.framesPerSecond + 0.5) : 0, 4);
    Little(&f, 0, 4);
    Little(&f, (unsigned long)(40 + s.codecData.size()), 4);        // BITMAPINFOHEADER
    Little(&f, s.width, 4);
    Little(&f, s.height, 4);
    Little(&f, 1, 2);
    Little(&f, 24, 2);
    f += s.codec;
    for (i = 0; i < 5; i++) Little(&f, 0, 4);
    return f + s.codecData;
}

//------------------------------------------------------------------------------
// Frames

static bool StartCode(const string &s, size_t pos)
{
    return pos + 3 < s.size() && s[pos] == 0 && s[pos + 1] == 0 && s[pos + 2] == 1;
}

static size_t FindStartCode(const string &s, size_t pos)
{
    for (; pos + 3 < s.size(); pos++) if (StartCode(s, pos)) return pos;
    return string::npos;
}

// NAL units with their size in front, as in MP4 files, to units with start codes
static bool FromSizes(string *data)
{
    const string &s = *data;
    size_t pos = 0, size;
    string out;

    while (pos + 4 <= s.size()) {
        size = ((size_t)At(s, pos) << 24) | (At(s, pos + 1) << 16) | (At(s, pos + 2) << 8) | At(s, pos + 3);
        pos += 4;
        if (size == 0 || size > s.size() - pos) return false;
        out.append("\0\0\0\1", 4);
        out.append(s, pos, size);
        pos += size;
    }
    if (pos != s.size() || out.empty()) return false;
    data->swap(out);
    return true;
}

// MPEG-4 part 2, the names vcvdec knows
static bool IsMpeg4(const string &codec)
{
    static const char *const NAMES[] = { "M4S2", "MP4V", "XVID", "DIVX", "DX50", "FMP4" };
    size_t i, j;

    for (i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
        for (j = 0; j < codec.size() && toupper((unsigned char)codec[j]) == NAMES[i][j]; j++) {}
        if (j == 4 && codec.size() == 4) return true;
    }
    return false;
}

void WmVideoFrames::Init(const SdpStream &stream)
{
    size_t pos;

    m_codec = stream.codec;
    m_mpeg4 = IsMpeg4(m_codec);
    m_headers.erase();
    m_first = true;
    if (m_codec == "WVC1") {                // behind one more byte
        pos = FindStartCode(stream.codecData, 0);
        if (pos != string::npos) m_headers = stream.codecData.substr(pos);
    } else if (m_mpeg4 && StartCode(stream.codecData, 0)) m_headers = stream.codecData;
}

void WmVideoFrames::Prepare(string *data)
{
    size_t pos, slice;
    bool headers = false;
    int type;

    if (m_codec == "WVC1") {
        if (!StartCode(*data, 0)) data->insert(0, "\0\0\1\x0D", 4);     // frame
        headers = At(*data, 3) == 0x0F;                                 // sequence
    } else if (m_codec == "H264" || m_codec == "h264" || m_codec == "avc1") {
        if (!StartCode(*data, 0) && !StartCode(*data, 1)) FromSizes(data);
        slice = string::npos;
        for (pos = 0; (pos = FindStartCode(*data, pos)) != string::npos; pos += 3) {
            type = At(*data, pos + 3) & 31;
            if (type == 7) headers = true;                              // sequence parameters
            if (type == 1 || type == 5) {
                slice = pos;
                break;
            }
        }
        if (headers && m_headers.empty() && slice != string::npos) m_headers = data->substr(0, slice);
    } else if (m_mpeg4) {
        for (pos = 0; !headers && (pos = FindStartCode(*data, pos)) != string::npos; pos += 3) {
            type = At(*data, pos + 3);
            if (type == 0xB6) break;                                    // picture
            headers = type >= 0x20 && type <= 0x2F;                     // video object layer
        }
    } else return;
    if (m_first && !headers) data->insert(0, m_headers);
    m_first = false;
}
