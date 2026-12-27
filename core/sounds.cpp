/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// sounds.cpp - sounds of the user interface, see sounds.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include "sounds.h"

using std::string;

#define SOUND_DEVICE    "Splash::Rendering::Xenon::XAudSoundDevice"
#define SOUND           "Splash::Rendering::Sound"
#define FORMAT_PCM      1

static unsigned long Get16(const SplashArgs &args, size_t pos)
{
    return args.BigEndian() ? (args.Byte(pos) << 8) | args.Byte(pos + 1) : (args.Byte(pos + 1) << 8) | args.Byte(pos);
}

void Sounds::Init(SoundHost *host, SplashHost *log)
{
    m_host = host;
    m_log = log;
    m_buffers.clear();
    m_sounds.clear();
    m_played = 0;
}

void Sounds::OnDestroy(unsigned long id)
{
    m_buffers.erase(id);
    m_sounds.erase(id);
}

void Sounds::OnMessage(const string &name, long number, unsigned long subject, const SplashArgs &args)
{
    std::map<unsigned long, unsigned long>::const_iterator sound;
    std::map<unsigned long, Buffer>::const_iterator buffer;
    char text[128];

    if (name == SOUND_DEVICE && number == 1) {
        // CreateSoundBuffer: ID, then a WAVEFORMATEX, the size and two numbers of unknown meaning
        Buffer b;
        unsigned long tag = Get16(args, 4), align = Get16(args, 16), bits = Get16(args, 18);
        b.format.channels = Get16(args, 6);
        b.format.rate = args.Get(8);
        b.usable = tag == FORMAT_PCM && bits == 16 && (b.format.channels == 1 || b.format.channels == 2) &&
            align == b.format.channels * 2 && b.format.rate >= 8000 && b.format.rate <= 48000;
        if (!b.usable && m_log != NULL) {
            sprintf(text, "ERROR sound format not supported: tag %lu, %lu channels, %lu Hz, %lu bits", tag,
                b.format.channels, b.format.rate, bits);
            m_log->OnSplashLog(text);
        }
        m_buffers[args.Get(0)] = b;
    } else if (name == SOUND_DEVICE && number == 0) {
        // CreateSound: ID, buffer
        m_sounds[args.Get(0)] = args.Get(4);
    } else if (name == SOUND && number == 1) {
        // Play
        sound = m_sounds.find(subject);
        if (sound == m_sounds.end()) return;
        buffer = m_buffers.find(sound->second);
        if (buffer == m_buffers.end() || buffer->second.samples.empty()) return;
        m_played++;
        if (m_host != NULL) m_host->OnPlaySound(buffer->second.format, buffer->second.samples);
    }
}

// The samples have the byte order of the messages
void Sounds::OnSoundData(unsigned long subject, const SplashArgs &args, const string &data)
{
    std::map<unsigned long, Buffer>::iterator it = m_buffers.find(subject);
    size_t i, size;

    if (it == m_buffers.end() || !it->second.usable) return;
    size = data.size() - data.size() % (it->second.format.channels * 2);
    string &samples = it->second.samples;
    samples.assign(data, 0, size);
    if (!args.BigEndian()) return;
    for (i = 0; i < size; i += 2) {
        samples[i] = data[i + 1];
        samples[i + 1] = data[i];
    }
}
