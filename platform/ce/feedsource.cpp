/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// feedsource.cpp - see feedsource.h. Uses CE's DirectShow base classes. strmbase.lib is
// built with wchar_t as unsigned short, so this file has to be, too (/Zc:wchar_t-).
//
#include "feedsource.h"
// The C++ library of Visual Studio 2008 takes these away, but streams.h needs them
#ifndef min
#define min(a, b)       ((a) < (b) ? (a) : (b))
#endif
#ifndef max
#define max(a, b)       ((a) > (b) ? (a) : (b))
#endif
#include <streams.h>

using std::string;

#define UNITS_MS        10000               // per ms in DirectShow's times
#define VIDEO_BUFFER    (1024 * 1024)       // the largest frame in the M0 capture had 141 KB
#define VIDEO_BUFFERS   4
#define AUDIO_BUFFERS   8
#define WAIT_MS         50

// The base classes expect these from a filter's DLL
HINSTANCE g_hInst;
DWORD g_amPlatform = VER_PLATFORM_WIN32_CE;
OSVERSIONINFO g_osInfo;

static const WCHAR *const NAMES[] = { L"Stream 1", L"Stream 2" };

class FeedPin : public CBaseOutputPin
{
public:
    FeedPin(CBaseFilter *filter, CCritSec *lock, HRESULT *hr, MediaFeed *feed, int stream)
        : CBaseOutputPin(NAME("feed"), filter, lock, hr, NAMES[stream]), m_feed(feed), m_stream(stream), m_thread(NULL),
          m_stop(false), m_dropped(0)
    {
        const SdpStream &s = feed->Format(stream);
        bool info2;
        string f;

        m_video = s.kind == "video";
        if (m_video) {
            f = WmVideoFormat(s, &info2);
            m_type.SetType(&MEDIATYPE_Video);
            FOURCCMap subtype(MAKEFOURCC(s.codec[0], s.codec[1], s.codec[2], s.codec[3]));
            m_type.SetSubtype(&subtype);
            m_type.SetFormatType(info2 ? &FORMAT_VideoInfo2 : &FORMAT_VideoInfo);
            m_type.SetTemporalCompression(TRUE);
            m_type.SetVariableSize();
            m_size = VIDEO_BUFFER;
        } else {
            f = WmAudioFormat(s);
            FOURCCMap subtype((unsigned char)f[0] | ((DWORD)(unsigned char)f[1] << 8));
            m_type.SetType(&MEDIATYPE_Audio);
            m_type.SetSubtype(&subtype);
            m_type.SetFormatType(&FORMAT_WaveFormatEx);
            m_type.SetTemporalCompression(FALSE);
            m_size = (unsigned char)f[12] | ((long)(unsigned char)f[13] << 8);      // nBlockAlign
            m_type.SetSampleSize(m_size);
            if (m_size < 16384) m_size = 16384;
        }
        m_type.SetFormat((BYTE *)f.data(), (ULONG)f.size());
    }
    ~FeedPin() { End(); }

    HRESULT CheckMediaType(const CMediaType *type)
    {
        return type->majortype == m_type.majortype && type->subtype == m_type.subtype ? S_OK : S_FALSE;
    }
    HRESULT GetMediaType(int position, CMediaType *type)
    {
        if (position < 0) return E_INVALIDARG;
        if (position > 0) return VFW_S_NO_MORE_ITEMS;
        *type = m_type;
        return S_OK;
    }
    HRESULT DecideBufferSize(IMemAllocator *allocator, ALLOCATOR_PROPERTIES *p)
    {
        ALLOCATOR_PROPERTIES actual;
        HRESULT hr;

        if (p->cBuffers < (m_video ? VIDEO_BUFFERS : AUDIO_BUFFERS)) p->cBuffers = m_video ? VIDEO_BUFFERS : AUDIO_BUFFERS;
        if (p->cbBuffer < m_size) p->cbBuffer = m_size;
        if (p->cbAlign < 1) p->cbAlign = 1;
        hr = allocator->SetProperties(p, &actual);
        if (FAILED(hr)) return hr;
        return actual.cbBuffer < m_size ? E_FAIL : S_OK;
    }
    HRESULT Active()
    {
        HRESULT hr = CBaseOutputPin::Active();

        if (FAILED(hr) || !IsConnected()) return hr;
        End();
        m_stop = false;
        m_thread = CreateThread(NULL, 0, ThreadProc, this, 0, NULL);
        if (m_thread == NULL) return E_OUTOFMEMORY;
        SetThreadPriority(m_thread, THREAD_PRIORITY_ABOVE_NORMAL);
        return S_OK;
    }
    HRESULT Inactive()
    {
        HRESULT hr;

        m_stop = true;
        hr = CBaseOutputPin::Inactive();    // the allocator lets go of the thread
        End();
        return hr;
    }
    STDMETHODIMP Notify(IBaseFilter *, Quality) { return S_OK; }    // nothing to be done about lateness
    unsigned long Dropped() const { return m_dropped; }

private:
    void End()
    {
        m_stop = true;
        if (m_thread == NULL) return;
        WaitForSingleObject(m_thread, INFINITE);
        CloseHandle(m_thread);
        m_thread = NULL;
    }
    static DWORD WINAPI ThreadProc(LPVOID param)
    {
        CoInitializeEx(NULL, COINIT_MULTITHREADED);
        ((FeedPin *)param)->Run();
        CoUninitialize();
        return 0;
    }
    void Run()
    {
        MediaFeed::Result result;
        FeedFrame frame;
        unsigned long base = 0;
        bool first = true;

        DeliverNewSegment(0, MAXLONGLONG, 1.0);
        while (!m_stop) {
            result = m_feed->Read(m_stream, &frame, WAIT_MS);
            if (result == MediaFeed::NOTHING) {
                if (m_feed->Failed()) Sleep(WAIT_MS);       // the player ends it
                continue;
            }
            if (result == MediaFeed::END) {
                DeliverEndOfStream();
                return;
            }
            if (first) m_feed->StartMs(&base);
            if (!Give(frame, base, first || frame.discontinuity)) return;
            first = false;
        }
    }
    bool Give(const FeedFrame &frame, unsigned long base, bool discontinuity)
    {
        IMediaSample *sample = NULL;
        REFERENCE_TIME start = ((LONGLONG)frame.ms - base) * UNITS_MS, stop;
        BYTE *to;
        HRESULT hr;

        // After a start in the middle sound can begin before the picture
        if (!m_video && start < 0) return true;
        hr = GetDeliveryBuffer(&sample, NULL, NULL, 0);
        if (FAILED(hr)) return false;       // stopped
        if (FAILED(sample->GetPointer(&to)) || sample->GetSize() < (long)frame.data.size()) {
            m_dropped++;
            sample->Release();
            return true;
        }
        memcpy(to, frame.data.data(), frame.data.size());
        sample->SetActualDataLength((long)frame.data.size());
        stop = start + (frame.durationMs != 0 ? frame.durationMs : 1) * UNITS_MS;
        sample->SetTime(&start, frame.durationMs != 0 ? &stop : NULL);
        sample->SetMediaTime(NULL, NULL);
        sample->SetSyncPoint(!m_video || frame.key);
        sample->SetPreroll(FALSE);
        sample->SetDiscontinuity(discontinuity);
        hr = Deliver(sample);
        sample->Release();
        if (hr == S_OK || m_stop) return !m_stop;
        if (hr != S_FALSE && hr != VFW_E_WRONG_STATE) m_pFilter->NotifyEvent(EC_ERRORABORT, hr, 0);
        return false;                       // it does not want any more
    }

    MediaFeed *m_feed;
    int m_stream;
    HANDLE m_thread;
    volatile bool m_stop;
    volatile unsigned long m_dropped;
    CMediaType m_type;
    bool m_video;
    long m_size;
};

class FeedFilter : public CBaseFilter
{
public:
    FeedFilter(MediaFeed *feed) : CBaseFilter(NAME("feed"), NULL, &m_lock, GUID_NULL), m_count(0)
    {
        HRESULT hr = S_OK;
        int i;

        for (i = 0; i < feed->Streams() && i < RtspSession::MAX_STREAMS; i++)
            m_pins[m_count++] = new FeedPin(this, &m_lock, &hr, feed, i);
    }
    ~FeedFilter()
    {
        while (m_count > 0) delete m_pins[--m_count];
    }
    int GetPinCount() { return m_count; }
    CBasePin *GetPin(int i) { return i < 0 || i >= m_count ? NULL : m_pins[i]; }
    bool Elapsed(unsigned long *ms)
    {
        CAutoLock lock(&m_lock);
        CRefTime time;

        if (m_State != State_Running || m_pClock == NULL || FAILED(StreamTime(time))) return false;
        *ms = time.m_time < 0 ? 0 : (unsigned long)(time.m_time / UNITS_MS);
        return true;
    }
    unsigned long Dropped() const
    {
        unsigned long n = 0;
        int i;

        for (i = 0; i < m_count; i++) n += m_pins[i]->Dropped();
        return n;
    }

private:
    CCritSec m_lock;
    FeedPin *m_pins[RtspSession::MAX_STREAMS];
    int m_count;
};

bool FeedSource::Create(MediaFeed *feed)
{
    Release();
    if (g_osInfo.dwOSVersionInfoSize == 0) {
        g_hInst = (HINSTANCE)GetModuleHandle(NULL);
        g_osInfo.dwOSVersionInfoSize = sizeof(g_osInfo);
        GetVersionEx(&g_osInfo);
    }
    m_filter = new FeedFilter(feed);
    if (m_filter == NULL) return false;
    m_filter->AddRef();
    return true;
}

void FeedSource::Release()
{
    if (m_filter != NULL) m_filter->Release();
    m_filter = NULL;
}

IBaseFilter *FeedSource::Filter() const
{
    return m_filter;
}

IPin *FeedSource::Pin(int i) const
{
    return m_filter->GetPin(i);
}

bool FeedSource::Elapsed(unsigned long *ms) const
{
    return m_filter != NULL && m_filter->Elapsed(ms);
}

unsigned long FeedSource::Dropped() const
{
    return m_filter != NULL ? m_filter->Dropped() : 0;
}
