/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// sounds.h - the sounds of Media Center's user interface, which arrive with
// the scene data ([MS-RRSP2])
//
#ifndef PIMCX_SOUNDS_H
#define PIMCX_SOUNDS_H

#include <map>
#include <string>
#include "splash.h"

struct SoundFormat
{
    unsigned long channels, rate;           // 16-bit PCM
};

class SoundHost
{
public:
    virtual ~SoundHost() {}
    // Little-endian samples. The sound plays to its end, even if the PC
    // destroys its objects in the meantime, which it does at once.
    virtual void OnPlaySound(const SoundFormat &format, const std::string &samples) = 0;
};

class Sounds : public SplashSink
{
public:
    Sounds() : m_host(NULL), m_log(NULL), m_played(0) {}
    void Init(SoundHost *host, SplashHost *log);
    unsigned long Played() const { return m_played; }
    size_t Buffers() const { return m_buffers.size(); }

    // SplashSink
    virtual void OnCreate(unsigned long, const std::string &) {}
    virtual void OnDestroy(unsigned long id);
    virtual void OnMessage(const std::string &name, long number, unsigned long subject, const SplashArgs &args);
    virtual void OnImage(const SplashArgs &, const std::string &) {}
    virtual void OnSoundData(unsigned long subject, const SplashArgs &args, const std::string &data);

private:
    struct Buffer { SoundFormat format; bool usable; std::string samples; };

    SoundHost *m_host;
    SplashHost *m_log;
    std::map<unsigned long, Buffer> m_buffers;
    std::map<unsigned long, unsigned long> m_sounds;    // buffer by sound
    unsigned long m_played;
};

#endif
