/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// rtsp.cpp - RTSP messages and media descriptions, see rtsp.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rtsp.h"

using std::string;

#define MAX_HEAD        16384
#define MAX_BODY        (1024 * 1024)
#define DEFAULT_PORT    554

static char Lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
}

static bool Same(const string &a, const char *b)
{
    size_t i;

    for (i = 0; i < a.size() && b[i] != 0; i++) if (Lower(a[i]) != Lower(b[i])) return false;
    return i == a.size() && b[i] == 0;
}

static bool Starts(const string &s, const char *with)
{
    return s.compare(0, strlen(with), with) == 0;
}

string RtspMessage::Header(const char *name) const
{
    size_t i;

    for (i = 0; i < headers.size(); i++) if (Same(headers[i].first, name)) return headers[i].second;
    return "";
}

bool RtspParseUrl(const string &url, string *host, int *port)
{
    size_t end, colon;

    if (!Starts(url, "rtsp://")) return false;
    end = url.find('/', 7);
    *host = url.substr(7, end == string::npos ? string::npos : end - 7);
    *port = DEFAULT_PORT;
    colon = host->find(':');
    if (colon != string::npos) {
        *port = atoi(host->c_str() + colon + 1);
        host->erase(colon);
    }
    return !host->empty() && *port > 0 && *port < 65536;
}

string RtspRequest(const char *method, const string &url, int number, const string &session, const string &extra)
{
    char text[32];

    sprintf(text, "CSeq: %d\r\n", number);
    return string(method) + " " + url + " RTSP/1.0\r\n" + extra +
        (session.empty() ? string() : "Session: " + session + "\r\n") + text + "\r\n";
}

size_t RtspParse(const char *data, size_t size, RtspMessage *m)
{
    string head(data, size < MAX_HEAD ? size : (size_t)MAX_HEAD), line;
    size_t end = head.find("\r\n\r\n"), pos, next, colon, value;
    long length;

    if (end == string::npos) return size < MAX_HEAD ? 0 : RTSP_BAD;
    m->headers.clear();
    m->body.erase();
    next = head.find("\r\n");
    m->firstLine = head.substr(0, next);
    m->status = 0;
    if (Starts(m->firstLine, "RTSP/")) {
        pos = m->firstLine.find(' ');
        if (pos != string::npos) m->status = atoi(m->firstLine.c_str() + pos);
        if (m->status < 100) return RTSP_BAD;
    } else if (m->firstLine.find(" RTSP/") == string::npos) return RTSP_BAD;
    for (pos = next + 2; pos < end + 2; pos = next + 2) {
        next = head.find("\r\n", pos);
        line = head.substr(pos, next - pos);
        colon = line.find(':');
        if (colon == string::npos) return RTSP_BAD;
        for (value = colon + 1; value < line.size() && line[value] == ' '; value++) ;
        m->headers.push_back(std::make_pair(line.substr(0, colon), line.substr(value)));
    }
    length = atol(m->Header("Content-Length").c_str());
    if (length < 0 || length > MAX_BODY) return RTSP_BAD;
    end += 4;
    if (size - end < (size_t)length) return 0;
    m->body.assign(data + end, (size_t)length);
    return end + (size_t)length;
}

//------------------------------------------------------------------------------

// "name=value" between semicolons; the value can be in quotes
string RtspParameter(const string &list, const char *name)
{
    size_t pos = 0, end, size = strlen(name);
    string value;

    while (pos < list.size()) {
        while (pos < list.size() && (list[pos] == ' ' || list[pos] == ';')) pos++;
        end = list.find(';', pos);
        if (end == string::npos) end = list.size();
        if (end - pos > size && list[pos + size] == '=' && list.compare(pos, size, name) == 0) {
            value = list.substr(pos + size + 1, end - pos - size - 1);
            if (value.size() >= 2 && value[0] == '"' && value[value.size() - 1] == '"')
                value = value.substr(1, value.size() - 2);
            return value;
        }
        pos = end;
    }
    return "";
}

// url=audio;seq=3328;rtptime=50172, url=video;seq=26804;rtptime=30968
bool RtspRtpInfo(const string &header, const string &control, unsigned short *sequence, unsigned long *time)
{
    size_t pos, end;
    string entry, url;

    for (pos = 0; pos < header.size(); pos = end + 1) {
        end = header.find(',', pos);
        if (end == string::npos) end = header.size();
        entry = header.substr(pos, end - pos);
        url = RtspParameter(entry, "url");
        if (url != control && (url.size() <= control.size() ||
            url.compare(url.size() - control.size() - 1, string::npos, "/" + control) != 0)) continue;
        if (RtspParameter(entry, "seq").empty()) return false;
        *sequence = (unsigned short)strtoul(RtspParameter(entry, "seq").c_str(), NULL, 10);
        *time = strtoul(RtspParameter(entry, "rtptime").c_str(), NULL, 10);
        return true;
    }
    return false;
}

static int Digit(char c)
{
    c = Lower(c);
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static string FromHex(const string &hex)
{
    string s;
    size_t i;

    for (i = 0; i + 1 < hex.size(); i += 2) {
        if (Digit(hex[i]) < 0 || Digit(hex[i + 1]) < 0) return "";
        s += (char)(Digit(hex[i]) * 16 + Digit(hex[i + 1]));
    }
    return s;
}

static unsigned long Little(const string &s, size_t pos)
{
    const unsigned char *p = (const unsigned char *)s.data() + pos;

    return pos + 4 > s.size() ? 0 :
        p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

// config of x-wmf-pf: major type / fixed size / temporal compression / sample
// size / format type / format block in hexadecimal. The block is a
// VIDEOINFOHEADER or VIDEOINFOHEADER2; both end with a BITMAPINFOHEADER and the
// decoder's data. Values are little-endian.
static void MediaType(const string &config, SdpStream *s)
{
    std::vector<string> parts;
    size_t pos = 0, end, header, size, i;
    string block;
    double frameTime;

    do {
        end = config.find('/', pos);
        parts.push_back(config.substr(pos, end == string::npos ? string::npos : end - pos));
        pos = end + 1;
    } while (end != string::npos);
    if (parts.size() < 6) return;
    if (Same(parts[4], "F72A76A0-EB0A-11D0-ACE4-0000C0CC16BA")) header = 72;            // FORMAT_VideoInfo2
    else if (Same(parts[4], "05589F80-C356-11CE-BF01-00AA0055595A")) header = 48;       // FORMAT_VideoInfo
    else return;
    block = FromHex(parts[5]);
    if (block.size() < header + 40) return;
    s->formatBlock = block;
    s->formatInfo2 = header == 72;
    s->bitRate = Little(block, 32);
    frameTime = Little(block, 40) + Little(block, 44) * 4294967296.0;                   // in 100 ns
    if (frameTime > 0) s->framesPerSecond = 1e7 / frameTime;
    size = Little(block, header);
    s->width = (long)Little(block, header + 4);
    s->height = (long)Little(block, header + 8);
    if (s->codec.empty()) {
        for (i = 0; i < 4; i++) {
            char c = block[header + 16 + i];
            s->codec += c > ' ' && c < 0x7F ? c : '?';
        }
    }
    if (size > 40 && size <= block.size() - header) s->codecData = block.substr(header + 40, size - 40);
}

// "-20,-10,-1/2,1/2,2;...": is there one forward and one back? Media Center asks the
// same before it passes on Fast forward and Rewind.
static bool BothWays(const char *p)
{
    bool forward = false, back = false;

    for (;; p++) {
        int speed = atoi(p);
        if (speed < 0 || *p == '-') back = true;
        else if (speed > 0) forward = true;
        while (*p != 0 && *p != ',' && *p != ';') p++;
        if (*p != ',') return forward && back;
    }
}

bool SdpParse(const string &text, SdpDescription *d)
{
    SdpStream *s = NULL;
    std::vector<int> wanted;                // payload formats of the stream, in order
    size_t pos, next, i;
    string line, rest, aspect;
    int payload;
    double from, to;

    d->seconds = 0;
    d->speeds = false;
    d->streams.clear();
    if (!Starts(text, "v=0")) return false;
    for (pos = 0; pos < text.size(); pos = next) {
        next = text.find('\n', pos);
        if (next == string::npos) next = text.size();
        line = text.substr(pos, next - pos);
        if (next < text.size()) next++;
        while (!line.empty() && (line[line.size() - 1] == '\r' || line[line.size() - 1] == '\n')) line.erase(line.size() - 1);

        if (Starts(line, "a=contentFeatures.dlna.org:") && (i = line.find("DLNA.ORG_PS=")) != string::npos)
            d->speeds = BothWays(line.c_str() + i + 12);
        if (Starts(line, "m=")) {
            d->streams.push_back(SdpStream());
            s = &d->streams.back();
            s->kind = line.substr(2, line.find(' ') - 2);
            s->payload = s->rtxPayload = -1;
            s->clock = s->channels = 0;
            s->width = s->height = 0;
            s->framesPerSecond = 0;
            s->bitRate = 0;
            s->formatInfo2 = false;
            s->aspectX = s->aspectY = 1;
        } else if (s == NULL) {
            if (Starts(line, "a=range:npt=") && sscanf(line.c_str() + 12, "%lf-%lf", &from, &to) == 2 && to > from)
                d->seconds = to - from;
        } else if (Starts(line, "a=control:")) {
            s->control = line.substr(10);
        } else if (Starts(line, "a=rtpmap:")) {
            payload = atoi(line.c_str() + 9);
            i = line.find(' ');
            if (i == string::npos) continue;
            rest = line.substr(i + 1);
            i = rest.find('/');
            string encoding = rest.substr(0, i);
            if (Same(encoding, "rtx")) {
                if (s->rtxPayload < 0) s->rtxPayload = payload;
            } else if (s->payload < 0) {
                s->payload = payload;
                s->encoding = encoding;
                if (i != string::npos) {
                    s->clock = atoi(rest.c_str() + i + 1);
                    i = rest.find('/', i + 1);
                    if (i != string::npos) s->channels = atoi(rest.c_str() + i + 1);
                }
            }
        } else if (Starts(line, "a=framerate:")) {
            s->framesPerSecond = atof(line.c_str() + 12);
        } else if (Starts(line, "a=fmtp:")) {
            i = line.find(' ');
            if (i == string::npos || atoi(line.c_str() + 7) != s->payload || s->payload < 0) continue;
            s->parameters = line.substr(i + 1);
            if (Same(s->encoding, "x-wmf-pf")) {
                s->codec = RtspParameter(s->parameters, "codec");
                MediaType(RtspParameter(s->parameters, "config"), s);
            } else if (Same(s->encoding, "wmv")) {
                s->codec = RtspParameter(s->parameters, "version");
                s->width = atol(RtspParameter(s->parameters, "width").c_str());
                s->height = atol(RtspParameter(s->parameters, "height").c_str());
                s->bitRate = strtoul(RtspParameter(s->parameters, "bitrate").c_str(), NULL, 10);
                s->codecData = FromHex(RtspParameter(s->parameters, "config"));
                aspect = RtspParameter(s->parameters, "aspect");
                if (aspect.find(':') != string::npos && atoi(aspect.c_str()) > 0 &&
                    atoi(aspect.c_str() + aspect.find(':') + 1) > 0) {
                    s->aspectX = atoi(aspect.c_str());
                    s->aspectY = atoi(aspect.c_str() + aspect.find(':') + 1);
                }
            } else if (Same(s->encoding, "wma")) s->codecData = FromHex(RtspParameter(s->parameters, "config"));
        }
    }
    return true;
}

string SdpSummary(const SdpStream &s)
{
    char text[160];
    string rate = RtspParameter(s.parameters, "samplerate");

    if (s.kind == "video" && s.codec.empty()) return s.kind + ": " + s.encoding;     // no details, as for MPEG-2
    if (s.kind == "video") {
        sprintf(text, "%.8s, %ldx%ld, %.2f frames/s, %lu kbit/s, %u bytes of codec data",
            s.codec.c_str(), s.width, s.height, s.framesPerSecond, s.bitRate / 1000,
            (unsigned)s.codecData.size());
    } else if (rate.empty()) {              // PCM (L16): the clock is the sample rate
        sprintf(text, "%d channels, clock %d Hz", s.channels, s.clock);
    } else {
        sprintf(text, "%d channels, %.12s Hz, %.12s bit/s, profile %.8s", s.channels,
            rate.c_str(), RtspParameter(s.parameters, "bitrate").c_str(),
            RtspParameter(s.parameters, "profile").c_str());
    }
    return s.kind + ": " + s.encoding + ", " + text;
}
