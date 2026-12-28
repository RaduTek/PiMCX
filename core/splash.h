/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// splash.h - the stream of rendering commands on the splash channel
// ([MS-RRSP2]): handshake, framing, objects and the replies that keep it going
//
// Drawing and sounds are up to SplashSinks (scene.h, sounds.h).
//
#ifndef PIMCX_SPLASH_H
#define PIMCX_SPLASH_H

#include <stddef.h>
#include <map>
#include <string>
#include <utility>
#include <vector>

class SplashHost
{
public:
    virtual ~SplashHost() {}
    virtual void SendSplash(const std::string &data) = 0;
    virtual void OnSplashLog(const std::string &text) = 0;
};

// The arguments of a message. Positions are in bytes and start after the
// header; what is outside of the message reads as 0.
class SplashArgs
{
public:
    SplashArgs(const char *message, size_t size, bool bigEndian) : m_p(message), m_size(size), m_big(bigEndian) {}
    bool BigEndian() const { return m_big; }
    unsigned long Get(size_t pos) const;
    unsigned long Byte(size_t pos) const;
    float Float(size_t pos) const;                      // never infinite or not a number
    std::vector<unsigned long> List(size_t pos) const;  // behind the BLOBREF at pos

private:
    const char *m_p;                                    // the whole message
    size_t m_size;
    bool m_big;
};

// Gets the objects and messages in order. Names are the PC's class names.
class SplashSink
{
public:
    virtual ~SplashSink() {}
    virtual void OnCreate(unsigned long id, const std::string &name) = 0;
    virtual void OnDestroy(unsigned long id) = 0;
    // After OnCreate for messages that create an object
    virtual void OnMessage(const std::string &name, long number, unsigned long subject, const SplashArgs &args) = 0;
    // Rasterizer_LoadRawImage; the first sink can take the data, which nobody needs any more
    virtual void OnImage(const SplashArgs &args, std::string &data) = 0;
    virtual void OnSoundData(unsigned long, const SplashArgs &, const std::string &) {}     // SoundBuffer_LoadSoundData
};

class Splash
{
public:
    // Messages by class name and number
    typedef std::map<std::pair<std::string, long>, unsigned long> Counts;

    Splash();
    // bigEndian: byte order of the messages, as announced with capability BIG
    void Init(SplashHost *host, bool bigEndian);
    // Optional; before the first Receive. Both get everything.
    void SetSink(SplashSink *sink, SplashSink *second = NULL) { m_sinks[0] = sink; m_sinks[1] = second; }
    // Sends a message with two arguments to a callback object of the PC
    void Reply(unsigned long context, unsigned long object, long number, unsigned long arg1, unsigned long arg2);
    // The same with any number of them
    void Reply(unsigned long context, unsigned long object, long number, const unsigned long *args, size_t count);
    // The client's half of the handshake; later calls do nothing. Receive does
    // it when the PC speaks first, as Media Center does with BIG=1.
    void SayHello();
    // Any piece of the stream. After an error the rest is ignored.
    void Receive(const unsigned char *data, size_t size);

    bool Connected() const { return m_state >= COMMAND && m_state != FAILED; }
    bool HasFailed() const { return m_state == FAILED; }
    unsigned long Buffers() const { return m_buffers; }
    unsigned long Messages() const { return m_messages; }
    size_t Objects() const { return m_objects.size(); }
    size_t DataBytes() const { return m_dataBytes; }    // held in data buffers
    const Counts &MessageCounts() const { return m_counts; }

private:
    enum State { HANDSHAKE, COMMAND, BUFFER, PAYLOAD, CLOSED, FAILED };

    bool Step();
    void Fail(const std::string &reason);
    void Payload(std::string &data);
    struct Kind                                     // of messages, by class and number
    {
        const std::string *name;
        long number;
        unsigned long *count;                       // in m_counts
        int what, factory;
    };
    enum { OTHER, FORWARD, REGISTER_OWNER, LOAD_IMAGE, LOAD_SOUND };
    Kind *GetKind(const std::string &name, long number);
    bool Batches(const std::string &last);
    bool Batch(const std::string &data);
    bool Message(const char *p, size_t size, int depth);
    bool Blob(const char *p, size_t size, size_t pos, std::string *blob);
    unsigned long Get(const char *p) const;         // in the messages' byte order
    unsigned long Get16(const char *p) const;
    std::string Put(unsigned long v) const;
    unsigned long ClassId(const char *name) const;
    void Consumed(unsigned long buffer);
    void DropData(unsigned long buffer);
    void Created(unsigned long id, const std::string &name);
    void SendBuffer(unsigned long context, const std::string &message);

    SplashHost *m_host;
    enum { SINKS = 2 };
    SplashSink *m_sinks[SINKS];
    bool m_big, m_hello;
    State m_state;
    std::string m_in, m_payload;                    // m_payload: the buffer that is arriving
    size_t m_pos;                                   // consumed part of m_in
    unsigned long m_context, m_broker;              // ours; the broker class
    unsigned long m_bufferId, m_bufferFlags, m_bufferSize;
    unsigned long m_buffers, m_messages;
    size_t m_dataBytes;
    std::map<unsigned long, std::string> m_classes; // name by ID
    std::map<unsigned long, unsigned long> m_objects;   // class by ID
    std::map<unsigned long, std::string> m_data;    // data buffers by ID
    // Who wants to know when a data buffer is not needed any more: object, context
    std::map<unsigned long, std::pair<unsigned long, unsigned long> > m_owners;
    Counts m_counts;
    enum { KINDS = 127 };
    Kind m_kinds[KINDS];                            // the last ones used
};

#endif
