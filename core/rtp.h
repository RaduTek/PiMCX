/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// rtp.h - receiving one RTP stream (RFC 3550): puts packets in order, finds the
// lost ones and asks for them again (RFC 4585 NACK, RFC 4588 retransmission)
//
#ifndef PIMCX_RTP_H
#define PIMCX_RTP_H

#include <stddef.h>
#include <map>
#include <string>

struct RtpPacket
{
    unsigned long time;                     // RTP timestamp
    bool marker;
    std::string payload;
};

class RtpReceiver
{
public:
    RtpReceiver() { Init(-1, -1); }
    void Init(int payload, int rtxPayload); // payload types; rtxPayload -1 = none
    // Before PLAY: forgets all packets. Those that come before the reply to PLAY are kept.
    void Restart();
    // From the reply to PLAY: number of the first packet; -1 = not known, take the lowest
    void SetStart(long sequence, unsigned long nowMs);
    bool Receive(const char *data, size_t size, unsigned long nowMs);   // false: not a packet of this stream
    bool Next(RtpPacket *packet);           // in order; false: nothing there, or the next one is missing

    // The next packet has been missing for this long, while later ones are there; 0 = it is not missing
    unsigned long MissingMs(unsigned long nowMs) const;
    void SkipMissing();                     // gives up on it
    // True if everything before this packet number has been taken with Next or skipped
    bool Reached(unsigned short sequence) const;

    // RTCP to send: receiver report and name; requests for lost packets, "" if none are due
    std::string Report(unsigned long sender, unsigned long source);
    std::string Requests(unsigned long sender, unsigned long source, unsigned long nowMs);

    unsigned long Received() const { return m_received; }
    unsigned long Bytes() const { return m_bytes; }             // of payload
    unsigned long Recovered() const { return m_recovered; }     // came after they had been missing
    unsigned long Lost() const { return m_lost; }               // given up

private:
    struct Gap { unsigned long since, asked; bool requested; };
    typedef std::map<unsigned long, RtpPacket> Packets;         // by extended sequence number
    typedef std::map<unsigned long, Gap> Gaps;

    int m_payload, m_rtxPayload;
    Packets m_packets;
    Gaps m_gaps;
    bool m_any, m_started;                  // a packet has come; m_next is valid
    bool m_startAny;                        // start with the first packet that comes
    unsigned long m_highest, m_next;
    unsigned long m_received, m_bytes, m_recovered, m_lost;
    unsigned long m_first, m_before, m_lastExpected, m_lastReceived;    // for reports
};

#endif
