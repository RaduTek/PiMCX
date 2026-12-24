/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// soundout.cpp - plays sounds with waveOut, see soundout.h
//
#include "soundout.h"

SoundOut::SoundOut()
    : m_event(NULL), m_thread(NULL), m_end(false), m_error(0), m_failed(0), m_slowest(0)
{
    InitializeCriticalSection(&m_lock);
}

SoundOut::~SoundOut()
{
    Stop();
    DeleteCriticalSection(&m_lock);
}

bool SoundOut::Start()
{
    if (m_thread != NULL) return true;
    m_end = false;
    m_error = 0;
    m_failed = 0;
    m_slowest = 0;
    m_event = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (m_event == NULL) return false;
    m_thread = CreateThread(NULL, 0, ThreadProc, this, 0, NULL);
    if (m_thread != NULL) return true;
    CloseHandle(m_event);
    m_event = NULL;
    return false;
}

void SoundOut::Stop()
{
    if (m_thread == NULL) return;
    m_end = true;
    SetEvent(m_event);
    WaitForSingleObject(m_thread, INFINITE);
    CloseHandle(m_thread);
    CloseHandle(m_event);
    m_thread = m_event = NULL;
}

void SoundOut::OnPlaySound(const SoundFormat &format, const std::string &samples)
{
    Voice *v;

    if (m_thread == NULL) return;
    v = new Voice;
    v->format = format;
    // A copy of its own: CE's strings may share their memory between threads
    v->samples.assign(samples.data(), samples.size());
    v->out = NULL;
    memset(&v->header, 0, sizeof(v->header));
    EnterCriticalSection(&m_lock);
    m_new.push_back(v);
    LeaveCriticalSection(&m_lock);
    SetEvent(m_event);
}

DWORD WINAPI SoundOut::ThreadProc(LPVOID param)
{
    ((SoundOut *)param)->Run();
    return 0;
}

bool SoundOut::Open(Voice *v)
{
    WAVEFORMATEX f;
    DWORD start = GetTickCount(), took;
    MMRESULT r;

    memset(&f, 0, sizeof(f));
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = (WORD)v->format.channels;
    f.nSamplesPerSec = v->format.rate;
    f.wBitsPerSample = 16;
    f.nBlockAlign = (WORD)(f.nChannels * 2);
    f.nAvgBytesPerSec = f.nSamplesPerSec * f.nBlockAlign;
    r = waveOutOpen(&v->out, WAVE_MAPPER, &f, (DWORD)m_event, 0, CALLBACK_EVENT);
    if (r != MMSYSERR_NOERROR) v->out = NULL;
    else {
        v->header.lpData = &v->samples[0];
        v->header.dwBufferLength = (DWORD)v->samples.size();
        r = waveOutPrepareHeader(v->out, &v->header, sizeof(v->header));
        if (r == MMSYSERR_NOERROR) r = waveOutWrite(v->out, &v->header, sizeof(v->header));
    }
    took = GetTickCount() - start;
    if (took > m_slowest) m_slowest = took;
    if (r == MMSYSERR_NOERROR) return true;
    m_error = r;
    InterlockedIncrement((LONG *)&m_failed);
    return false;
}

void SoundOut::Close(Voice *v)
{
    if (v->out != NULL) {
        waveOutReset(v->out);
        if (v->header.dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(v->out, &v->header, sizeof(v->header));
        waveOutClose(v->out);
    }
    delete v;
}

void SoundOut::Run()
{
    std::vector<Voice *> playing, add;
    size_t i;

    while (!m_end) {
        // waveOut sets the event, too, when a sound has ended
        WaitForSingleObject(m_event, playing.empty() ? INFINITE : 200);
        for (i = playing.size(); i-- > 0; ) {
            if ((playing[i]->header.dwFlags & WHDR_DONE) == 0) continue;
            Close(playing[i]);
            playing.erase(playing.begin() + i);
        }
        add.clear();
        EnterCriticalSection(&m_lock);
        add.swap(m_new);
        LeaveCriticalSection(&m_lock);
        for (i = 0; i < add.size(); i++) {
            if (playing.size() >= MAX_VOICES) {     // the oldest makes room
                Close(playing[0]);
                playing.erase(playing.begin());
            }
            if (Open(add[i])) playing.push_back(add[i]);
            else Close(add[i]);
        }
    }
    for (i = 0; i < playing.size(); i++) Close(playing[i]);
    EnterCriticalSection(&m_lock);
    add.clear();
    add.swap(m_new);
    LeaveCriticalSection(&m_lock);
    for (i = 0; i < add.size(); i++) Close(add[i]);
}
