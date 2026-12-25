/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// waveout.cpp - the player's sound, see waveout.h
//
#include "waveout.h"
#include <string.h>

bool WaveOut::Check(MMRESULT r)
{
    if (r != MMSYSERR_NOERROR) m_error = r;
    return r == MMSYSERR_NOERROR;
}

bool WaveOut::Open(unsigned long rate, int channels)
{
    WAVEFORMATEX f;
    int i;

    Close();
    memset(&f, 0, sizeof(f));
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = (WORD)channels;
    f.nSamplesPerSec = rate;
    f.wBitsPerSample = 16;
    f.nBlockAlign = (WORD)(channels * 2);
    f.nAvgBytesPerSec = rate * f.nBlockAlign;
    if (!Check(waveOutOpen(&m_out, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL))) {
        m_out = NULL;
        return false;
    }
    m_frameBytes = f.nBlockAlign;
    m_blockBytes = rate * BLOCK_MS / 1000 * m_frameBytes;
    m_data.resize(m_blockBytes * BLOCKS);
    memset(m_headers, 0, sizeof(m_headers));
    for (i = 0; i < BLOCKS; i++) {
        m_headers[i].lpData = &m_data[i * m_blockBytes];
        m_headers[i].dwBufferLength = (DWORD)m_blockBytes;
        if (!Check(waveOutPrepareHeader(m_out, &m_headers[i], sizeof(WAVEHDR)))) {
            Close();
            return false;
        }
    }
    m_next = 0;
    Pause(true);
    return true;
}

void WaveOut::Close()
{
    int i;

    if (m_out == NULL) return;
    waveOutReset(m_out);
    for (i = 0; i < BLOCKS; i++)
        if (m_headers[i].dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(m_out, &m_headers[i], sizeof(WAVEHDR));
    waveOutClose(m_out);
    m_out = NULL;
}

bool WaveOut::Write(const char *data, size_t size)
{
    WAVEHDR *h = &m_headers[m_next];

    if (m_out == NULL || size == 0 || size > m_blockBytes || (h->dwFlags & WHDR_INQUEUE) != 0) return false;
    memcpy(h->lpData, data, size);
    h->dwBufferLength = (DWORD)size;
    h->dwFlags &= ~WHDR_DONE;
    if (!Check(waveOutWrite(m_out, h, sizeof(WAVEHDR)))) return false;
    m_next = (m_next + 1) % BLOCKS;
    return true;
}

void WaveOut::Pause(bool pause)
{
    if (m_out != NULL) Check(pause ? waveOutPause(m_out) : waveOutRestart(m_out));
}

void WaveOut::Reset()
{
    if (m_out == NULL) return;
    Check(waveOutReset(m_out));
    m_next = 0;
    Pause(true);
}

unsigned long WaveOut::PlayedFrames()
{
    MMTIME t;

    if (m_out == NULL) return 0;
    memset(&t, 0, sizeof(t));
    t.wType = TIME_BYTES;
    if (!Check(waveOutGetPosition(m_out, &t, sizeof(t)))) return 0;
    // A driver may answer in another unit than the one asked for
    return t.wType == TIME_BYTES ? t.u.cb / (DWORD)m_frameBytes : t.wType == TIME_SAMPLES ? t.u.sample : 0;
}

bool WaveOut::Empty()
{
    int i;

    for (i = 0; m_out != NULL && i < BLOCKS; i++) if (m_headers[i].dwFlags & WHDR_INQUEUE) return false;
    return true;
}

void WaveOut::SetVolume(unsigned long volume)
{
    if (m_out != NULL) Check(waveOutSetVolume(m_out, volume | (volume << 16)));
}
