/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// rtp.cpp - receiving one RTP stream, see rtp.h
//
#include <string.h>
#include "rtp.h"

using std::string;

#define REORDER_MS      20                  // a packet can be late before it counts as lost
#define ASK_AGAIN_MS    100
#define MAX_ASKED       64                  // lost packets in one message
#define MAX_JUMP        1000                // more is a new start and not a loss
#define CNAME           "PiMCX"

static unsigned long Get16(const unsigned char *p)
{
    return ((unsigned long)p[0] << 8) | p[1];
}

static unsigned long Get32(const unsigned char *p)
{
    return (Get16(p) << 16) | Get16(p + 2);
}

static void Put16(string *s, unsigned long v)
{
    *s += (char)(v >> 8);
    *s += (char)v;
}

static void Put32(string *s, unsigned long v)
{
    Put16(s, v >> 16);
    Put16(s, v);
}

void RtpReceiver::Init(int payload, int rtxPayload)
{
    m_payload = payload;
    m_rtxPayload = rtxPayload;
    m_received = m_bytes = m_recovered = m_lost = m_before = 0;
    Restart();
}

void RtpReceiver::Restart()
{
    m_packets.clear();
    m_gaps.clear();
    m_any = m_started = m_startAny = false;
    m_highest = m_next = m_first = 0;
    m_lastExpected = m_lastReceived = 0;
    m_before = m_received;
}

void RtpReceiver::SetStart(long sequence, unsigned long nowMs)
{
    unsigned long i;

    if (sequence < 0) {
        m_startAny = m_packets.empty();
        if (m_startAny) return;
        m_next = m_packets.begin()->first;
    } else if (m_any) {
        m_next = m_highest + (short)(unsigned short)(sequence - m_highest);
    } else {
        m_next = 0x10000 + (sequence & 0xFFFF);
        m_highest = m_next - 1;
        m_any = true;
    }
    m_started = true;
    m_first = m_next;
    // What came before belongs to the time before a seek
    m_packets.erase(m_packets.begin(), m_packets.lower_bound(m_next));
    m_gaps.erase(m_gaps.begin(), m_gaps.lower_bound(m_next));
    if ((long)(m_highest - m_next) < -1) m_highest = m_next - 1;
    // The first packets can be lost, too
    for (i = m_next; (long)(m_highest - i) > 0 && i - m_next < MAX_JUMP; i++) {
        Gap gap = { nowMs, 0, false };
        if (m_packets.find(i) == m_packets.end() && m_gaps.find(i) == m_gaps.end()) m_gaps[i] = gap;
    }
    m_before = m_received - (unsigned long)m_packets.size();
}

bool RtpReceiver::Receive(const char *data, size_t size, unsigned long nowMs)
{
    const unsigned char *p = (const unsigned char *)data;
    size_t start, end = size;
    unsigned long sequence, i;
    bool retransmitted;
    long ahead;
    int type;

    if (size < 12 || (p[0] >> 6) != 2) return false;
    type = p[1] & 0x7F;
    retransmitted = type == m_rtxPayload && m_rtxPayload >= 0;
    if (type != m_payload && !retransmitted) return false;
    start = 12 + (p[0] & 15) * 4;
    if (p[0] & 0x10) {                      // header extension
        if (size < start + 4) return false;
        start += 4 + Get16(p + start + 2) * 4;
    }
    if (p[0] & 0x20) end -= p[size - 1] < size ? p[size - 1] : size;    // padding
    sequence = Get16(p + 2);
    if (retransmitted) {                    // starts with the original number
        if (start + 2 > end) return false;
        sequence = Get16(p + start);
        start += 2;
    }
    if (start > end) return false;

    if (!m_any) {
        m_any = true;
        m_highest = 0x10000 + sequence - 1;
    }
    ahead = (short)(unsigned short)(sequence - m_highest);
    if (ahead > MAX_JUMP && !retransmitted && m_started) {
        // Too many to ask for
        m_packets.clear();
        m_gaps.clear();
        m_highest += ahead - 1;
        m_next = m_first = m_highest + 1;
        m_before = m_received;
        m_lastReceived = m_lastExpected = 0;
        ahead = 1;
    }
    sequence = m_highest + ahead;           // extended
    if (m_startAny) {
        m_startAny = false;
        m_started = true;
        m_next = m_first = sequence;
    }
    if (m_started && (long)(sequence - m_next) < 0) return true;    // too late, or twice
    if (m_packets.find(sequence) != m_packets.end()) return true;
    for (i = m_highest + 1; ahead > 1 && i != sequence; i++) {
        Gap gap = { nowMs, 0, false };
        m_gaps[i] = gap;
    }
    if (ahead > 0) m_highest = sequence;
    if (m_gaps.erase(sequence) != 0 && retransmitted) m_recovered++;
    RtpPacket &packet = m_packets[sequence];
    packet.time = Get32(p + 4);
    packet.marker = (p[1] & 0x80) != 0;
    packet.payload.assign(data + start, end - start);
    m_received++;
    m_bytes += (unsigned long)(end - start);
    return true;
}

bool RtpReceiver::Next(RtpPacket *packet)
{
    Packets::iterator it = m_packets.begin();

    if (!m_started || it == m_packets.end() || it->first != m_next) return false;
    packet->time = it->second.time;
    packet->marker = it->second.marker;
    packet->payload.swap(it->second.payload);
    m_packets.erase(it);
    m_next++;
    return true;
}

unsigned long RtpReceiver::MissingMs(unsigned long nowMs) const
{
    Gaps::const_iterator it = m_gaps.find(m_next);

    return !m_started || it == m_gaps.end() ? 0 : nowMs - it->second.since + 1;
}

void RtpReceiver::SkipMissing()
{
    if (!m_started || m_gaps.erase(m_next) == 0) return;
    m_next++;
    m_lost++;
}

bool RtpReceiver::Reached(unsigned short sequence) const
{
    return m_started && (short)(unsigned short)(m_next - sequence) >= 0;
}

string RtpReceiver::Report(unsigned long sender, unsigned long source)
{
    unsigned long expected = m_started ? m_highest + 1 - m_first : 0, interval, came, fraction = 0;
    unsigned long received = m_received - m_before, lost = expected > received ? expected - received : 0;
    string s;

    interval = expected - m_lastExpected;
    came = received - m_lastReceived;
    if (interval != 0 && interval > came && interval < 0x10000) fraction = (interval - came) * 256 / interval;
    if (fraction > 255) fraction = 255;
    m_lastExpected = expected;
    m_lastReceived = received;
    if (lost > 0x7FFFFF) lost = 0x7FFFFF;

    Put32(&s, 0x81C90007);                  // receiver report on one source
    Put32(&s, sender);
    Put32(&s, source);
    Put32(&s, (fraction << 24) | lost);
    Put32(&s, m_highest - 0x10000);
    Put32(&s, 0);                           // jitter: not measured
    Put32(&s, 0);                           // last sender report: not used
    Put32(&s, 0);
    Put32(&s, 0x81CA0004);                  // name: 1, size, text, 0, filled up to 4 bytes
    Put32(&s, sender);
    s += (char)1;
    s += (char)(sizeof(CNAME) - 1);
    s.append(CNAME, sizeof(CNAME));
    while (s.size() < 52) s += (char)0;
    return s;
}

string RtpReceiver::Requests(unsigned long sender, unsigned long source, unsigned long nowMs)
{
    Gaps::iterator it;
    string list, s;
    unsigned long first = 0, mask = 0, count = 0;
    bool open = false;

    if (m_rtxPayload < 0) return "";
    for (it = m_gaps.begin(); it != m_gaps.end() && count < MAX_ASKED; ++it) {
        Gap &gap = it->second;
        if (nowMs - gap.since < REORDER_MS || (gap.requested && nowMs - gap.asked < ASK_AGAIN_MS)) continue;
        gap.requested = true;
        gap.asked = nowMs;
        count++;
        if (open && it->first - first <= 16) {
            mask |= 1ul << (it->first - first - 1);
            continue;
        }
        if (open) Put32(&list, ((first & 0xFFFF) << 16) | mask);
        first = it->first;
        mask = 0;
        open = true;
    }
    if (!open) return "";
    Put32(&list, ((first & 0xFFFF) << 16) | mask);
    s = Report(sender, source);             // RTCP messages start with a report
    Put32(&s, 0x81CD0000 | (unsigned long)(2 + list.size() / 4));
    Put32(&s, sender);
    Put32(&s, source);
    return s + list;
}
