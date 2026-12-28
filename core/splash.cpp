/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// splash.cpp - rendering command stream, see splash.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <algorithm>
#include <set>
#include <string.h>
#include "splash.h"

#pragma optimize("t", on)                   // see raster.cpp

using std::string;

#define PIPE_VERSION        0x00010006u
#define PIPE_MAGIC          0x19740721u
#define SERVER_INFO_SIZE    36
#define MAX_PREAMBLE        256
#define MAX_BUFFER          (32u * 1024 * 1024)     // larger means that we lost track
#define SPARE               3                       // RasterPixels::SPARE
#define MAX_DEPTH           8                       // constructors in each other
#define MESSAGE_HEADER      12                      // size, number, subject

#define COMMAND_BUFFER      1
#define COMMAND_SHUTDOWN    2
#define FLAG_BATCH          1

#define CLASS_PREFIX        "Splash::Rendering::"

// Objects that are created by a message to another object instead of the broker:
// class and number of the message, position of the new ID, class of the new object
static const struct {
    const char *name;
    long first, last;
    size_t position;
    const char *created;
} s_factories[] = {
    { CLASS_PREFIX "AnimationManager", 3, 10, 16, CLASS_PREFIX "Animation" },
    { CLASS_PREFIX "Xenon::XeDevice", 5, 5, 12, CLASS_PREFIX "SurfacePool" },
    { CLASS_PREFIX "Xenon::XeDevice", 7, 7, 20, CLASS_PREFIX "VideoPool" },
    { CLASS_PREFIX "Xenon::XeDevice", 9, 9, 12, CLASS_PREFIX "Gradient" },
    { CLASS_PREFIX "SurfacePool", 1, 1, 12, CLASS_PREFIX "Surface" },
    { CLASS_PREFIX "VideoPool", 1, 1, 12, CLASS_PREFIX "Surface" },
    { CLASS_PREFIX "Xenon::XAudSoundDevice", 0, 0, 12, CLASS_PREFIX "Sound" },
    { CLASS_PREFIX "Xenon::XAudSoundDevice", 1, 1, 12, CLASS_PREFIX "SoundBuffer" }
};

// Handshake and framing are always big-endian
static unsigned long Get32(const char *data)
{
    const unsigned char *p = (const unsigned char *)data;

    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3];
}

static string Put32(unsigned long v)
{
    string s;

    s += (char)(v >> 24);
    s += (char)(v >> 16);
    s += (char)(v >> 8);
    s += (char)v;
    return s;
}

static string Hex(unsigned long v)
{
    char text[16];

    sprintf(text, "0x%08lX", v);
    return text;
}

static string Number(long v)
{
    char text[16];

    sprintf(text, "%ld", v);
    return text;
}

Splash::Splash()
    : m_host(NULL)
{
    m_sinks[0] = m_sinks[1] = NULL;
    Init(NULL, true);
}

void Splash::Init(SplashHost *host, bool bigEndian)
{
    m_host = host;
    m_big = bigEndian;
    m_hello = false;
    m_state = HANDSHAKE;
    m_in.erase();
    m_payload.erase();
    m_pos = 0;
    m_context = m_broker = 0;
    m_bufferId = m_bufferFlags = m_bufferSize = 0;
    m_buffers = m_messages = 0;
    m_dataBytes = 0;
    m_classes.clear();
    m_objects.clear();
    m_data.clear();
    m_owners.clear();
    m_counts.clear();
    memset(m_kinds, 0, sizeof(m_kinds));
}

unsigned long Splash::Get(const char *data) const
{
    const unsigned char *p = (const unsigned char *)data;

    if (m_big) return Get32(data);
    return ((unsigned long)p[3] << 24) | ((unsigned long)p[2] << 16) | ((unsigned long)p[1] << 8) | p[0];
}

unsigned long Splash::Get16(const char *data) const
{
    const unsigned char *p = (const unsigned char *)data;

    return m_big ? ((unsigned long)p[0] << 8) | p[1] : ((unsigned long)p[1] << 8) | p[0];
}

void Splash::Fail(const string &reason)
{
    if (m_state == FAILED) return;
    m_state = FAILED;
    m_in.erase();
    string().swap(m_payload);
    m_pos = 0;
    m_host->OnSplashLog("ERROR " + reason + "; ignoring the rest");
}

void Splash::SayHello()
{
    if (m_hello) return;
    m_hello = true;
    m_host->SendSplash(Put32(MESSAGE_HEADER) + Put32(PIPE_VERSION) + Put32(PIPE_MAGIC));
}

void Splash::Receive(const unsigned char *data, size_t size)
{
    if (size == 0 || m_state == FAILED || m_state == CLOSED) return;
    SayHello();
    m_in.append((const char *)data, size);
    while (Step()) {}
    if (m_pos != 0) {
        m_in.erase(0, m_pos);
        m_pos = 0;
    }
}

// Handles the next part of the input; false if it is not complete yet
bool Splash::Step()
{
    size_t left = m_in.size() - m_pos, at;
    const char *p = m_in.data() + m_pos;
    unsigned long command;
    string data;

    switch (m_state) {
    case HANDSHAKE:
        // Media Center sends 8 undocumented bytes before its information
        at = m_in.find(Put32(PIPE_VERSION) + Put32(PIPE_MAGIC), m_pos);
        if (at == string::npos) {
            if (left > MAX_PREAMBLE) Fail("no handshake from the PC");
            return false;
        }
        if (at < m_pos + 4) {
            Fail("incomplete handshake");
            return false;
        }
        at -= 4;
        p = m_in.data() + at;
        if (m_in.size() - at < SERVER_INFO_SIZE || m_in.size() - at < Get32(p)) return false;
        if (Get32(p) < SERVER_INFO_SIZE || Get32(p) > MAX_PREAMBLE) {
            Fail("handshake of unexpected size");
            return false;
        }
        m_context = Get32(p + 16);
        m_broker = Get32(p + 32);
        m_classes[m_broker] = "Broker";
        m_host->OnSplashLog("handshake complete after " + Number((long)(at - m_pos)) +
            " other bytes; context " + Number((long)m_context) + ", broker " + Hex(m_broker));
        m_pos = at + Get32(p);
        m_state = COMMAND;
        return true;

    case COMMAND:
        if (left < 4) return false;
        command = Get32(p);
        m_pos += 4;
        if (command == COMMAND_SHUTDOWN) {
            m_host->OnSplashLog("the PC has shut down the stream");
            m_state = CLOSED;
            return false;
        }
        if (command != COMMAND_BUFFER) {
            Fail("unknown command " + Hex(command));
            return false;
        }
        m_state = BUFFER;
        return true;

    case BUFFER:
        if (left < 20) return false;
        m_bufferId = Get32(p + 8);
        m_bufferFlags = Get32(p + 12);
        m_bufferSize = Get32(p + 16);
        m_pos += 20;
        if (m_bufferSize > MAX_BUFFER) {
            Fail("buffer of " + Hex(m_bufferSize) + " bytes");
            return false;
        }
        // All at once: the strings of Windows CE's library have no room to grow, so that every
        // piece of a picture would copy the ones before it, and need the memory twice
        m_payload.reserve(m_bufferSize + SPARE);
        m_state = PAYLOAD;
        return true;

    case PAYLOAD:
        if (left > m_bufferSize - m_payload.size()) left = m_bufferSize - m_payload.size();
        m_payload.append(p, left);
        m_pos += left;
        if (m_payload.size() < m_bufferSize) return false;
        data.swap(m_payload);
        m_state = COMMAND;
        m_buffers++;
        Payload(data);
        return m_state == COMMAND;

    default:
        return false;
    }
}

// Takes the contents of data
void Splash::Payload(string &data)
{
    if (m_bufferId != 0) {
        string &old = m_data[m_bufferId];
        m_dataBytes = m_dataBytes - old.size() + data.size();
        old.swap(data);
    } else if ((m_bufferFlags & FLAG_BATCH) != 0) {
        Batches(data);
    } else {
        Message(data.data(), data.size(), 0);
    }
}

// A batch can name a data buffer that is a batch itself and comes first. Media
// Center splits large updates into long chains (18 have been seen).
bool Splash::Batches(const string &last)
{
    std::vector<std::pair<unsigned long, string> > chain;
    std::map<unsigned long, string>::iterator it;
    std::set<unsigned long> seen;
    const string *data = &last;
    unsigned long before;
    size_t i;

    for (;;) {
        if (data->size() < 8) {
            Fail("malformed batch");
            return false;
        }
        before = Get32(data->data());
        if (before == 0) break;
        if (!seen.insert(before).second) {
            Fail("batches in a circle");
            return false;
        }
        it = m_data.find(before);
        if (it == m_data.end()) {
            m_host->OnSplashLog("ERROR batch refers to unknown buffer " + Hex(before));
            break;
        }
        // Taken out of the map, because the batches could destroy it
        chain.push_back(std::make_pair(before, string()));
        chain.back().second.swap(it->second);
        m_dataBytes -= chain.back().second.size();
        m_data.erase(it);
        data = &chain.back().second;
    }
    for (i = chain.size(); i-- > 0; ) {
        if (!Batch(chain[i].second)) return false;
        Consumed(chain[i].first);
    }
    return Batch(last);
}

// Offsets are from the start of the buffer
bool Splash::Batch(const string &data)
{
    size_t pos, next, end;

    for (pos = Get32(data.data() + 4); pos != 0; pos = next) {
        if (pos < 8 || pos > data.size() || data.size() - pos < 4) {
            Fail("batch entry outside of the buffer");
            return false;
        }
        next = Get32(data.data() + pos);
        end = next != 0 ? next : data.size();
        if (end < pos + 4 || end > data.size()) {
            Fail("batch entry of negative size");
            return false;
        }
        if (!Message(data.data() + pos + 4, end - pos - 4, 0)) return false;
    }
    return true;
}

// The data that a BLOBREF (size, offset; 2 bytes each) at pos refers to
bool Splash::Blob(const char *p, size_t size, size_t pos, string *blob)
{
    size_t length, offset;

    if (size < pos + 4) return false;
    length = Get16(p + pos);
    offset = Get16(p + pos + 2);
    if (offset > size || length > size - offset) return false;
    blob->assign(p + offset, length);
    return true;
}

// What to do with messages of this class and number. Comparing the names for every
// message took a good part of the time.
Splash::Kind *Splash::GetKind(const string &name, long number)
{
    Kind *k = &m_kinds[((size_t)&name / 8 + (size_t)number) % KINDS];
    int i;

    if (k->name == &name && k->number == number) return k;     // a class keeps its string
    k->name = &name;
    k->number = number;
    k->count = &m_counts[std::make_pair(name, number)];
    k->what = OTHER;
    k->factory = -1;
    if (number == 2 && name.size() >= 9 && name.compare(name.size() - 9, 9, "::Context") == 0) k->what = FORWARD;
    else if (name == "DataBuffer" && number == 0) k->what = REGISTER_OWNER;
    else if (name == CLASS_PREFIX "Rasterizer" && number == 0) k->what = LOAD_IMAGE;
    else if (name == CLASS_PREFIX "SoundBuffer" && number == 0) k->what = LOAD_SOUND;
    for (i = 0; i < (int)(sizeof(s_factories) / sizeof(s_factories[0])); i++)
        if (name == s_factories[i].name && number >= s_factories[i].first && number <= s_factories[i].last) k->factory = i;
    return k;
}

bool Splash::Message(const char *p, size_t size, int depth)
{
    static const string dataBuffer = "DataBuffer", unknown = "?";
    std::map<unsigned long, unsigned long>::const_iterator object;
    std::map<unsigned long, string>::iterator found;
    unsigned long subject, id;
    string blob, created;
    Kind *kind;
    size_t i;
    long number;
    bool ok = true;

    if (depth > MAX_DEPTH || size < MESSAGE_HEADER || Get(p) < MESSAGE_HEADER || Get(p) > size) {
        Fail("malformed message");
        return false;
    }
    size = Get(p);              // entries are padded
    number = (long)Get(p + 4);
    subject = Get(p + 8);
    m_messages++;

    // The subject is an object, or a class for its static messages
    object = m_objects.find(subject);
    found = m_classes.find(object != m_objects.end() ? object->second : subject);
    const string &name = found != m_classes.end() ? found->second : m_data.count(subject) != 0 ? dataBuffer : unknown;
    kind = GetKind(name, number);
    if ((*kind->count)++ == 0)
        m_host->OnSplashLog("first " + name + " " + Number(number) + ", " + Number((long)size) + " bytes");

    if (subject == m_broker) {
        switch (number) {
        case 0:     // DestroyObject
            if (size < 16) { ok = false; break; }
            id = Get(p + 12);
            m_objects.erase(id);
            for (i = 0; i < SINKS; i++) if (m_sinks[i] != NULL) m_sinks[i]->OnDestroy(id);
            DropData(id);
            break;
        case 1:     // CreateObject: class, ID, constructor (a message to the new object)
            if (size < 24 || !Blob(p, size, 20, &blob)) { ok = false; break; }
            m_objects[Get(p + 16)] = Get(p + 12);
            found = m_classes.find(Get(p + 12));
            if (found != m_classes.end()) Created(Get(p + 16), found->second);
            if (!blob.empty() && !Message(blob.data(), blob.size(), depth + 1)) return false;
            break;
        case 2:     // CreateClass: name (UTF-16), ID
            if (size < 20 || !Blob(p, size, 12, &blob)) { ok = false; break; }
            created.erase();
            for (i = 0; i + 1 < blob.size(); i += 2) {
                id = Get16(blob.data() + i);
                if (id != 0) created += id < 0x7F ? (char)id : '?';
            }
            m_classes[Get(p + 16)] = created;
            memset(m_kinds, 0, sizeof(m_kinds));
            m_host->OnSplashLog("class " + Hex(Get(p + 16)) + " = " + created);
            break;
        }
    } else if (kind->what == FORWARD) {
        // ForwardMessage: the PC waits for its own message to come back
        if (size < 20 || !Blob(p, size, 16, &blob)) ok = false;
        else SendBuffer(Get(p + 12), blob);
    } else if (kind->what == REGISTER_OWNER) {
        // RegisterOwner: object, context
        if (size < 20) ok = false;
        else m_owners[subject] = std::make_pair(Get(p + 12), Get(p + 16));
    } else if (kind->what == LOAD_IMAGE) {
        // LoadRawImage: surface, buffer and more
        if (size < 20) ok = false;
        else {
            found = m_data.find(Get(p + 16));
            if (found != m_data.end()) {
                m_dataBytes -= found->second.size();
                for (i = 0; i < SINKS; i++)
                    if (m_sinks[i] != NULL) m_sinks[i]->OnImage(SplashArgs(p, size, m_big), found->second);
                m_dataBytes += found->second.size();
            }
            Consumed(Get(p + 16));
        }
    } else if (kind->what == LOAD_SOUND) {
        // LoadSoundData: buffer
        if (size < 16) ok = false;
        else {
            found = m_data.find(Get(p + 12));
            for (i = 0; i < SINKS && found != m_data.end(); i++)
                if (m_sinks[i] != NULL) m_sinks[i]->OnSoundData(subject, SplashArgs(p, size, m_big), found->second);
            Consumed(Get(p + 12));
        }
    } else {
        if (kind->factory >= 0) {
            i = kind->factory;
            if (size < s_factories[i].position + 4) ok = false;
            else {
                id = Get(p + s_factories[i].position);
                m_objects[id] = ClassId(s_factories[i].created);
                Created(id, s_factories[i].created);
            }
        }
        for (i = 0; i < SINKS && ok; i++)
            if (m_sinks[i] != NULL) m_sinks[i]->OnMessage(name, number, subject, SplashArgs(p, size, m_big));
    }
    if (!ok) Fail("malformed " + name + " " + Number(number));
    return ok;
}

// ID of a class that the PC has named; 0 (no class) if it has not
unsigned long Splash::ClassId(const char *name) const
{
    std::map<unsigned long, string>::const_iterator it;

    for (it = m_classes.begin(); it != m_classes.end(); ++it) if (it->second == name) return it->first;
    return 0;
}

void Splash::Created(unsigned long id, const string &name)
{
    int i;

    for (i = 0; i < SINKS; i++) if (m_sinks[i] != NULL) m_sinks[i]->OnCreate(id, name);
}

void Splash::DropData(unsigned long buffer)
{
    std::map<unsigned long, string>::iterator it = m_data.find(buffer);

    m_owners.erase(buffer);
    if (it == m_data.end()) return;
    m_dataBytes -= it->second.size();
    m_data.erase(it);
}

// The contents of a data buffer have been used: frees it and tells its owner
// (LocalDataBufferCallback_OnComplete), which can then free its copy
void Splash::Consumed(unsigned long buffer)
{
    std::map<unsigned long, std::pair<unsigned long, unsigned long> >::iterator it = m_owners.find(buffer);

    if (it != m_owners.end())
        SendBuffer(it->second.second, Put(MESSAGE_HEADER + 4) + Put(0) + Put(it->second.first) + Put(buffer));
    DropData(buffer);
}

// 4 bytes in the messages' byte order
string Splash::Put(unsigned long v) const
{
    string s = Put32(v);

    if (!m_big) std::reverse(s.begin(), s.end());
    return s;
}

void Splash::Reply(unsigned long context, unsigned long object, long number, unsigned long arg1, unsigned long arg2)
{
    unsigned long args[2];

    args[0] = arg1;
    args[1] = arg2;
    Reply(context, object, number, args, 2);
}

void Splash::Reply(unsigned long context, unsigned long object, long number, const unsigned long *args, size_t count)
{
    string message = Put((unsigned long)(MESSAGE_HEADER + 4 * count)) + Put((unsigned long)number) + Put(object);
    size_t i;

    for (i = 0; i < count; i++) message += Put(args[i]);
    SendBuffer(context, message);
}

void Splash::SendBuffer(unsigned long context, const string &message)
{
    m_host->SendSplash(Put32(COMMAND_BUFFER) + Put32(m_context) + Put32(context) + Put32(0) + Put32(0) +
        Put32((unsigned long)message.size()) + message);
}

static unsigned long Read(const char *data, size_t bytes, bool big)
{
    const unsigned char *p = (const unsigned char *)data;
    unsigned long v = 0;
    size_t i;

    for (i = 0; i < bytes; i++) v = (v << 8) | p[big ? i : bytes - 1 - i];
    return v;
}

unsigned long SplashArgs::Get(size_t pos) const
{
    pos += MESSAGE_HEADER;
    return pos + 4 > m_size ? 0 : Read(m_p + pos, 4, m_big);
}

unsigned long SplashArgs::Byte(size_t pos) const
{
    pos += MESSAGE_HEADER;
    return pos + 1 > m_size ? 0 : (unsigned char)m_p[pos];
}

float SplashArgs::Float(size_t pos) const
{
    unsigned int bits = (unsigned int)Get(pos);
    float f;

    memcpy(&f, &bits, 4);
    return f > -1e9f && f < 1e9f ? f : 0;
}

std::vector<unsigned long> SplashArgs::List(size_t pos) const
{
    std::vector<unsigned long> list;
    size_t length, offset;

    pos += MESSAGE_HEADER;
    if (pos + 4 > m_size) return list;
    length = Read(m_p + pos, 2, m_big);
    offset = Read(m_p + pos + 2, 2, m_big);
    if (offset > m_size || length > m_size - offset) return list;
    for (; length >= 4; length -= 4, offset += 4) list.push_back(Read(m_p + offset, 4, m_big));
    return list;
}
