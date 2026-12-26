/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// rtsp.h - RTSP messages (RFC 2326) and the description of a medium that Media
// Center's server sends (SDP, RFC 4566, with the Windows Media payload formats)
//
#ifndef PIMCX_RTSP_H
#define PIMCX_RTSP_H

#include <stddef.h>
#include <string>
#include <utility>
#include <vector>

struct RtspMessage
{
    std::string firstLine;
    int status;                             // of a reply; 0 = a request
    std::vector<std::pair<std::string, std::string> > headers;
    std::string body;

    std::string Header(const char *name) const;     // "" if it is not there
};

// rtsp://host[:port]/path. False: something else.
bool RtspParseUrl(const std::string &url, std::string *host, int *port);

// extra: more header lines, each with its line end
std::string RtspRequest(const char *method, const std::string &url, int number, const std::string &session,
    const std::string &extra);

// Reads the message at the start of the data. Returns its size, 0 if it is not
// complete yet, or RTSP_BAD.
#define RTSP_BAD    ((size_t)-1)
size_t RtspParse(const char *data, size_t size, RtspMessage *message);

// The value of "name=value" in a list with semicolons, without quotes; "" if it is not there
std::string RtspParameter(const std::string &list, const char *name);
// RTP-Info: the first packet of a stream (in ANNOUNCE: the one after the last)
bool RtspRtpInfo(const std::string &header, const std::string &control, unsigned short *sequence, unsigned long *time);

struct SdpStream
{
    std::string kind;                       // "audio", "video"
    std::string control;                    // for SETUP
    int payload, clock, channels;           // the first payload format that is not a retransmission
    std::string encoding, parameters;       // "wma", "x-wmf-pf"; the fmtp line
    int rtxPayload;                         // retransmissions; -1 = none

    // Video in x-wmf-pf: a DirectShow media type
    std::string codec;                      // FOURCC
    long width, height;
    double framesPerSecond;                 // 0 = unknown
    unsigned long bitRate;
    std::string codecData;                  // for the decoder
    std::string formatBlock;                // VIDEOINFOHEADER or, if formatInfo2, VIDEOINFOHEADER2
    bool formatInfo2;
    int aspectX, aspectY;                   // of a pixel; 1, 1 if the PC does not say
};

struct SdpDescription
{
    double seconds;                         // 0 = unknown, live
    bool speeds;                            // the PC can play it faster, forward and back
    std::vector<SdpStream> streams;
};

bool SdpParse(const std::string &text, SdpDescription *description);
std::string SdpSummary(const SdpStream &stream);    // one line, for logs

#endif
