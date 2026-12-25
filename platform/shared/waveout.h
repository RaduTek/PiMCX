/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// waveout.h - the player's sound as one waveOut stream. The same on Windows CE
// and the desktop.
//
#ifndef PIMCX_WAVEOUT_H
#define PIMCX_WAVEOUT_H

#include <windows.h>
#include <mmsystem.h>
#include <vector>
#include "../../core/audiosink.h"

class WaveOut : public AudioSink
{
public:
    WaveOut() : m_out(NULL), m_blockBytes(0), m_frameBytes(4), m_next(0), m_error(0) {}
    ~WaveOut() { Close(); }
    bool Open(unsigned long rate, int channels);
    void Close();
    size_t BlockBytes() const { return m_blockBytes; }
    bool Write(const char *data, size_t size);
    void Pause(bool pause);
    void Reset();
    unsigned long PlayedFrames();
    bool Empty();
    void SetVolume(unsigned long volume);
    MMRESULT Error() const { return m_error; }      // of the last call that failed

private:
    enum { BLOCKS = 25, BLOCK_MS = 40 };            // 1 s together
    bool Check(MMRESULT r);

    HWAVEOUT m_out;
    size_t m_blockBytes, m_frameBytes;
    WAVEHDR m_headers[BLOCKS];
    std::vector<char> m_data;
    int m_next;                                     // block to fill
    MMRESULT m_error;
};

#endif
