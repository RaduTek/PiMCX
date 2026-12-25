/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// audiosink.h - where the player's sound goes: 16-bit PCM in the byte order of
// the processor. Only the player's thread calls it.
//
#ifndef PIMCX_AUDIOSINK_H
#define PIMCX_AUDIOSINK_H

#include <stddef.h>

class AudioSink
{
public:
    virtual ~AudioSink() {}
    virtual bool Open(unsigned long rate, int channels) = 0;    // starts paused
    virtual void Close() = 0;
    virtual size_t BlockBytes() const = 0;
    virtual bool Write(const char *data, size_t size) = 0;      // up to one block; false: no room now
    virtual void Pause(bool pause) = 0;
    virtual void Reset() = 0;                                   // drops everything, pauses, and counts from 0 again
    virtual unsigned long PlayedFrames() = 0;                   // since Open or Reset
    virtual bool Empty() = 0;                                   // everything written has been played
    virtual void SetVolume(unsigned long volume) = 0;           // 0 to 65535
};

#endif
