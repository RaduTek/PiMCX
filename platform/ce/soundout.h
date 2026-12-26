/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// soundout.h - plays sounds with waveOut, each as a stream of its own: CE mixes
// them. A thread does it, because opening the sound device can take a while.
//
#ifndef PIMCX_SOUNDOUT_H
#define PIMCX_SOUNDOUT_H

#include <windows.h>
#include <mmsystem.h>
#include <string>
#include <vector>
#include "../../core/sounds.h"

class SoundOut : public SoundHost
{
public:
    SoundOut();
    ~SoundOut();
    bool Start();
    void Stop();                            // cuts off what is playing
    virtual void OnPlaySound(const SoundFormat &format, const std::string &samples);    // returns at once
    // Of the last sound that failed, and how many did, since Start
    MMRESULT LastError() const { return m_error; }
    LONG Failed() const { return m_failed; }
    DWORD SlowestOpenMs() const { return m_slowest; }

private:
    // Not a string: waveOut wants the samples at an even address, and the strings of CE's own
    // C++ library begin at an odd one
    struct Voice { SoundFormat format; std::vector<char> samples; HWAVEOUT out; WAVEHDR header; };

    static DWORD WINAPI ThreadProc(LPVOID param);
    void Run();
    bool Open(Voice *v);
    static void Close(Voice *v);

    enum { MAX_VOICES = 6 };
    CRITICAL_SECTION m_lock;                // for m_new
    std::vector<Voice *> m_new;
    HANDLE m_event, m_thread;
    volatile bool m_end;
    volatile MMRESULT m_error;
    volatile LONG m_failed;
    volatile DWORD m_slowest;
};

#endif
