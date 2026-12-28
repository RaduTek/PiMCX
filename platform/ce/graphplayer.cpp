/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// graphplayer.cpp - see graphplayer.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include "graphplayer.h"
#include <dshow.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include "videoreserve.h"

using std::string;

#define SLICE_MS        20
#define RUN_MS          10000               // until the graph has to run
#define CUE_MS          3000                // files: OpenMedia waits this long for the first picture
#define SAME_PLACE_MS   1500                // Start with the current time is not a seek
#define LOG_MS          10000
#define TITLE           L"PiMCX video"
#define FILL_MS         2500                // RTSP: collected before it starts
#define SLOW_FILL_MS    5000                // the same if the PC sends no faster than it plays
#define MAX_FILL_MS     10000               // twice as much each time it runs out, up to this
#define LOW_MS          150                 // it has run out
#define FILL_LIMIT_MS   20000               // then it starts with what there is
#define WIND_LEAD_MS    300                 // RTSP, other speeds: the PC sends 0.2 s ahead
#define ENOUGH_BYTES    (256 * 1024 * 1024) // from here on LimitBuffers does nothing
#define MOST_BYTES      (6 * 1024 * 1024) // it plays with 1 MB, too
#define LEAST_BUFFERS   8
#define UNLIMITED       10000               // the source's 4 KB blocks, made when needed
#define UNITS           10000               // per ms in DirectShow's times

template <class T> static void Drop(T **p)
{
    if (*p != NULL) (*p)->Release();
    *p = NULL;
}

GraphPlayer::GraphPlayer()
    : m_host(NULL), m_thread(NULL), m_wantStart(false), m_wantPause(false), m_wantWind(false), m_windDirection(0), m_skip(0),
      m_startMs(-1), m_startRate(1000), m_rtsp(false), m_opening(false), m_end(false), m_volume(65535), m_duration(0), m_position(0),
      m_state(STATE_FAILED), m_winding(false), m_picture(false), m_speeds(false), m_graph(NULL), m_control(NULL), m_event(NULL), m_seeking(NULL),
      m_audio(NULL), m_video(NULL), m_window(NULL), m_width(0), m_height(0), m_codedWidth(0), m_starting(false),
      m_quiet(false), m_filling(false), m_fillMs(FILL_MS), m_baseMs(0), m_fills(0), m_rate(1000), m_feedRate(1000), m_systemClock(false)
{
    InitializeCriticalSection(&m_lock);
    m_wake = CreateEvent(NULL, FALSE, FALSE, NULL);
}

GraphPlayer::~GraphPlayer()
{
    Close();
    CloseHandle(m_wake);
    DeleteCriticalSection(&m_lock);
}

bool GraphPlayer::Open(const string &url, GraphPlayerHost *host)
{
    Close();
    m_url.assign(url.data(), url.size());
    m_rtsp = url.compare(0, 5, "rtsp:") == 0;
    m_host = host;
    m_end = m_wantStart = m_wantPause = m_wantWind = m_winding = m_picture = m_speeds = false;
    m_skip = 0;
    m_opening = true;
    m_early.clear();
    m_state = STATE_READY;
    m_duration = m_position = 0;
    m_thread = CreateThread(NULL, 0, ThreadProc, this, 0, NULL);
    return m_thread != NULL;
}

void GraphPlayer::Close()
{
    MSG msg;

    if (m_thread == NULL) return;
    m_end = true;
    m_relay.Cancel();                       // a filter may be waiting for data
    m_feed.Cancel();
    SetEvent(m_wake);
    // Its windows can send messages to ours, so answer them while waiting
    while (MsgWaitForMultipleObjects(1, &m_thread, FALSE, SLICE_MS, QS_SENDMESSAGE) != WAIT_OBJECT_0)
        PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);
    CloseHandle(m_thread);
    m_thread = NULL;
    m_relay.Close();
    m_state = STATE_FAILED;
    m_winding = false;
}

void GraphPlayer::Start(long ms, long rate)
{
    EnterCriticalSection(&m_lock);
    m_wantStart = true;
    m_wantPause = m_wantWind = false;
    m_skip = 0;
    m_startMs = ms;
    m_startRate = MediaPlayer::MediaRate(rate);
    LeaveCriticalSection(&m_lock);
    SetEvent(m_wake);
}

void GraphPlayer::Pause()
{
    EnterCriticalSection(&m_lock);
    m_wantPause = true;
    m_wantStart = m_wantWind = false;
    LeaveCriticalSection(&m_lock);
    SetEvent(m_wake);
}

bool GraphPlayer::Wind(int direction)
{
    State state = m_state;
    bool ok;

    EnterCriticalSection(&m_lock);
    if (m_wantPause || m_speeds) ok = false;
    else if (direction == 0) ok = m_winding || m_wantWind;
    else ok = state == STATE_PLAYING || state == STATE_SCANNING;
    if (ok) {
        m_wantWind = true;
        m_windDirection = direction;
    }
    LeaveCriticalSection(&m_lock);
    if (ok) SetEvent(m_wake);
    return ok;
}

bool GraphPlayer::Skip(long ms)
{
    State state = m_state;
    bool ok = state == STATE_PLAYING || state == STATE_PAUSED || (state == STATE_SCANNING && m_winding);

    if (!ok) return false;
    EnterCriticalSection(&m_lock);
    m_skip += ms;                           // each press counts
    LeaveCriticalSection(&m_lock);
    SetEvent(m_wake);
    return true;
}

//------------------------------------------------------------------------------
// Log: until OpenMedia is answered the lines wait, as in MediaPlayer. The relay's
// threads write, too.

void GraphPlayer::Log(const char *format, ...)
{
    char text[400];
    va_list args;

    va_start(args, format);
    _vsnprintf(text, sizeof(text) - 1, format, args);
    va_end(args);
    text[sizeof(text) - 1] = 0;
    Tell(text);
}

void GraphPlayer::Tell(const string &text)
{
    bool wait;

    EnterCriticalSection(&m_lock);
    wait = m_opening;
    if (wait) m_early.push_back(string(text.data(), text.size()));
    LeaveCriticalSection(&m_lock);
    if (!wait) m_host->OnPlayerLog(text);
}

void GraphPlayer::OnRelayLog(const string &text)
{
    Tell("http: " + text);
}

void GraphPlayer::OnFeedLog(const string &text)
{
    Tell(text);
}

void GraphPlayer::Opened(bool ok)
{
    std::vector<string> lines;
    bool first;
    size_t i;

    EnterCriticalSection(&m_lock);
    first = m_opening;
    m_opening = false;
    lines.swap(m_early);
    LeaveCriticalSection(&m_lock);
    if (first && !m_end) m_host->OnPlayerOpened(ok);
    for (i = 0; i < lines.size(); i++) m_host->OnPlayerLog(lines[i]);
}

//------------------------------------------------------------------------------
// The graph

DWORD WINAPI GraphPlayer::ThreadProc(LPVOID param)
{
    ((GraphPlayer *)param)->Run();
    return 0;
}

void GraphPlayer::Run()
{
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    MSG msg;
    bool ok = false;
    int blocks;

    if (FAILED(hr)) Log("ERROR no COM (0x%08lX)", hr);
    else if (m_rtsp) ok = m_feed.Open(m_url, this) && !m_end && BuildFeed();
    else ok = m_relay.Open(m_url, this) && Build();
    Opened(ok);
    if (ok) {
        Play();
        if (m_rtsp) Log("closing at %lu ms; %s", (unsigned long)m_position, m_feed.Status().c_str());
        else Log("closing at %lu ms, %lu requests", (unsigned long)m_position, m_relay.Requests());
    }
    // With controls the graph was complete, and only a filter has failed
    if (!ok && !m_end && !m_rtsp && m_control == NULL && m_relay.Kind() != NULL && !m_relay.Url().empty()) Explain();
    // Filters must not wait for data any more when they stop
    m_relay.Cancel();
    m_feed.Cancel();
    Release();
    m_feedSource.Release();
    m_feed.Close();
    blocks = VideoReserveTake();
    if (blocks > 0 && blocks < VideoReserveSize()) Log("memory for the next video: only %d of %d blocks", blocks, VideoReserveSize());
    // The window of a video renderer can leave WM_QUIT behind
    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) if (msg.message != WM_QUIT) DispatchMessage(&msg);
    if (SUCCEEDED(hr)) CoUninitialize();
}

bool GraphPlayer::Build()
{
    WCHAR url[100];
    DWORD start = GetTickCount(), took;
    HRESULT hr;

    _snwprintf(url, 99, L"%hs", m_relay.Url().c_str());
    url[99] = 0;
    hr = CoCreateInstance(CLSID_FilterGraph, NULL, CLSCTX_INPROC_SERVER, IID_IGraphBuilder, (void **)&m_graph);
    if (FAILED(hr)) {
        Log("ERROR no filter graph (0x%08lX)", hr);
        return false;
    }
    hr = m_graph->RenderFile(url, NULL);
    took = GetTickCount() - start;
    if (m_end) return false;
    Log("%sRenderFile 0x%08lX in %lu ms, %lu requests", FAILED(hr) ? "ERROR " : "", hr, took, m_relay.Requests());
    if (FAILED(hr)) return false;
    LogGraph();
    // Partly rendered: without its picture a video is of no use
    if (hr == VFW_S_VIDEO_NOT_RENDERED || hr == VFW_S_PARTIAL_RENDER) {
        Log("*** not everything can be played");
        if (strncmp(m_relay.Kind()->type, "video/", 6) == 0) return false;
    }
    if (hr == VFW_S_AUDIO_NOT_RENDERED) Log("*** the sound cannot be played");
    return Finish();
}

// The same graph with our own source. Each stream is needed: the PC may have another form.
bool GraphPlayer::BuildFeed()
{
    DWORD start = GetTickCount();
    HRESULT hr;
    int i;

    hr = CoCreateInstance(CLSID_FilterGraph, NULL, CLSCTX_INPROC_SERVER, IID_IGraphBuilder, (void **)&m_graph);
    if (FAILED(hr) || !m_feedSource.Create(&m_feed) || FAILED(hr = m_graph->AddFilter(m_feedSource.Filter(), L"PiMCX feed"))) {
        Log("ERROR no filter graph (0x%08lX)", hr);
        return false;
    }
    for (i = 0; i < m_feed.Streams() && !m_end; i++) {
        hr = m_graph->Render(m_feedSource.Pin(i));
        if (FAILED(hr)) break;
    }
    if (m_end) return false;
    Log("%sRender 0x%08lX in %lu ms", FAILED(hr) ? "ERROR " : "", hr, GetTickCount() - start);
    LogGraph();
    if (FAILED(hr)) {
        Log("*** there is no decoder for the %.8s", m_feed.Format(i).kind.c_str());
        return false;
    }
    m_fills = 0;
    m_fillMs = FILL_MS;
    return Finish();
}

// The controls, and the window of the video
bool GraphPlayer::Finish()
{
    string log;
    HRESULT hr;
    long visible;
    LONGLONG length = 0;
    int i;

    m_volumeSet = 0xFFFFFFFF;
    m_starting = m_quiet = m_filling = m_systemClock = false;
    m_feedRate = 1000;
    m_width = m_height = m_codedWidth = 0;
    m_baseMs = 0xFFFFFFFF;                  // RTSP: known when the PC has answered
    SetRectEmpty(&m_area);
    SetRectEmpty(&m_source);
    if (FAILED(m_graph->QueryInterface(IID_IMediaControl, (void **)&m_control)) ||
        FAILED(m_graph->QueryInterface(IID_IMediaEventEx, (void **)&m_event)) ||
        FAILED(m_graph->QueryInterface(IID_IMediaSeeking, (void **)&m_seeking))) {
        Log("ERROR the graph cannot be controlled");
        return false;
    }
    if (m_yuv.Replace(m_graph, &log)) {
        Log("shown by our own renderer, %ldx%ld", m_yuv.Width(), m_yuv.Height());
        LogGraph();
    } else if (!log.empty()) Log("%s", log.c_str());
    m_graph->QueryInterface(IID_IBasicAudio, (void **)&m_audio);
    m_graph->QueryInterface(IID_IBasicVideo, (void **)&m_video);
    m_graph->QueryInterface(IID_IVideoWindow, (void **)&m_window);
    // The graph itself has these interfaces always, but they only work with a renderer
    if (m_yuv.Active() || m_window == NULL || m_video == NULL || FAILED(m_window->get_Visible(&visible)) ||
        FAILED(m_video->GetVideoSize(&m_width, &m_height)) || m_width <= 0 || m_height <= 0) {
        Drop(&m_window);
        Drop(&m_video);
    }
    if (m_yuv.Active()) {
        m_width = m_yuv.Width();
        m_height = m_yuv.Height();
    }
    m_codedWidth = m_width;
    LimitBuffers();
    if (m_width > 0) VideoReserveGive();    // the decoder takes its buffers with Pause
    if (m_rtsp) {
        m_duration = m_feed.DurationMs();
        m_speeds = m_feed.Speeds();
        for (i = 0; i < m_feed.Streams(); i++) {
            const SdpStream &s = m_feed.Format(i);
            if (s.aspectX == s.aspectY || m_width != s.width) continue;     // or the decoder knows it
            m_width = MulDiv(m_width, s.aspectX, s.aspectY);
        }
        hr = S_OK;
    } else {
        hr = m_seeking->GetDuration(&length);
        if (SUCCEEDED(hr)) m_duration = (unsigned long)(length / UNITS);
    }
    Log("*** %lu ms (0x%08lX), %s %ldx%ld", (unsigned long)m_duration, hr, HasVideo() ? "video" : "no video",
        m_width, m_height);
    m_picture = HasVideo();
    if (HasVideo()) ShowWindow();
    // Let it fill its buffers while Media Center prepares Start
    if (m_rtsp) m_feed.Seek(0);
    hr = m_control->Pause();
    if (FAILED(hr)) Log("ERROR Pause 0x%08lX", hr);
    return SUCCEEDED(hr) && (m_rtsp || Cue());
}

// Waits for the first picture and sound. A decoder that cannot play the file says so only
// now, and Media Center offers another form or shows an error only if OpenMedia is refused.
bool GraphPlayer::Cue()
{
    DWORD start = GetTickCount(), took;
    OAFilterState state;
    HRESULT hr;
    MSG msg;

    while (!m_end) {
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) continue;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        hr = m_control->GetState(0, &state);
        Events();
        if (m_state == STATE_FAILED) return false;
        took = GetTickCount() - start;
        if (SUCCEEDED(hr) && hr != VFW_S_STATE_INTERMEDIATE) {
            Log("first picture or sound after %lu ms", took);
            return true;
        }
        if (took > CUE_MS) {
            Log("no picture or sound after %lu ms (0x%08lX)", took, hr);
            return true;                    // a slow PC; Play waits longer
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, SLICE_MS, QS_ALLINPUT);
    }
    return false;
}

static void GuidText(const GUID &g, char *text)
{
    static const BYTE TAIL[8] = { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 };
    char c[4];
    int i;

    if (g.Data2 == 0 && g.Data3 == 0x10 && memcmp(g.Data4, TAIL, 8) == 0) {     // FOURCC or format tag
        for (i = 0; i < 4; i++) {
            c[i] = (char)(g.Data1 >> (i * 8));
            if (c[i] < 32 || c[i] > 126) c[i] = '.';
        }
        sprintf(text, "%04lX '%.4s'", g.Data1, c);
    } else sprintf(text, "%08lX-%04X-%04X", g.Data1, g.Data2, g.Data3);
}

// The buffers between two filters, as " (count x size KB)"; empty if there are none
static void BufferText(IPin *input, char *text)
{
    IMemInputPin *memory = NULL;
    IMemAllocator *allocator = NULL;
    ALLOCATOR_PROPERTIES p;

    text[0] = 0;
    if (FAILED(input->QueryInterface(IID_IMemInputPin, (void **)&memory))) return;
    if (SUCCEEDED(memory->GetAllocator(&allocator)) && allocator != NULL) {
        memset(&p, 0, sizeof(p));
        if (SUCCEEDED(allocator->GetProperties(&p)) && p.cBuffers > 0) sprintf(text, " (%ld x %ld KB)", p.cBuffers, (p.cbBuffer + 1023) / 1024);
        allocator->Release();
    }
    memory->Release();
}

// CE's MP4 splitter makes every buffer as large as the largest frame of the file, and as many
// as for two seconds: 49 of 388 KB with one 1080p video. With 256 MB of memory that leaves
// too little for the menus.
void GraphPlayer::LimitBuffers()
{
    IEnumFilters *filters = NULL;
    IBaseFilter *filter;
    IEnumPins *pins;
    IPin *pin;
    IMemInputPin *memory;
    IMemAllocator *allocator;
    ALLOCATOR_PROPERTIES p, actual;
    MEMORYSTATUS status;
    long count;
    HRESULT hr;

    status.dwLength = sizeof(status);
    GlobalMemoryStatus(&status);
    if (status.dwTotalPhys >= ENOUGH_BYTES || FAILED(m_graph->EnumFilters(&filters))) return;
    while (filters->Next(1, &filter, NULL) == S_OK) {
        if (SUCCEEDED(filter->EnumPins(&pins))) {
            while (pins->Next(1, &pin, NULL) == S_OK) {
                memory = NULL;
                allocator = NULL;
                if (SUCCEEDED(pin->QueryInterface(IID_IMemInputPin, (void **)&memory))) {
                    if (SUCCEEDED(memory->GetAllocator(&allocator)) && allocator != NULL) {
                        memset(&p, 0, sizeof(p));
                        hr = allocator->GetProperties(&p);
                        if (SUCCEEDED(hr) && p.cbBuffer > 0 && p.cBuffers < UNLIMITED && p.cBuffers > MOST_BYTES / p.cbBuffer && p.cBuffers > LEAST_BUFFERS) {
                            count = p.cBuffers;
                            p.cBuffers = MOST_BYTES / p.cbBuffer;
                            if (p.cBuffers < LEAST_BUFFERS) p.cBuffers = LEAST_BUFFERS;
                            hr = allocator->SetProperties(&p, &actual);
                            Log("%s%ld buffers of %ld KB instead of %ld (0x%08lX)", FAILED(hr) ? "ERROR not " : "", p.cBuffers,
                                (p.cbBuffer + 1023) / 1024, count, hr);
                        }
                        allocator->Release();
                    }
                    memory->Release();
                }
                pin->Release();
            }
            pins->Release();
        }
        filter->Release();
    }
    filters->Release();
}

void GraphPlayer::LogGraph()
{
    IEnumFilters *filters = NULL;
    IBaseFilter *filter;
    IEnumPins *pins;
    IEnumMediaTypes *types;
    IPin *pin, *other;
    PIN_INFO info;
    FILTER_INFO name;
    AM_MEDIA_TYPE type, *offered;
    char major[40], sub[40], buffers[40];
    HRESULT hr;

    if (m_graph == NULL || FAILED(m_graph->EnumFilters(&filters))) return;
    while (filters->Next(1, &filter, NULL) == S_OK) {
        if (SUCCEEDED(filter->QueryFilterInfo(&name))) {
            Log("*** filter: %.80ls", name.achName);
            if (name.pGraph != NULL) name.pGraph->Release();
        }
        if (SUCCEEDED(filter->EnumPins(&pins))) {
            while (pins->Next(1, &pin, NULL) == S_OK) {
                if (SUCCEEDED(pin->QueryPinInfo(&info))) {
                    if (info.pFilter != NULL) info.pFilter->Release();
                    other = NULL;
                    memset(&type, 0, sizeof(type));
                    hr = pin->ConnectedTo(&other);
                    if (other != NULL) {
                        BufferText(other, buffers);
                        other->Release();
                        if (info.dir == PINDIR_OUTPUT && SUCCEEDED(pin->ConnectionMediaType(&type))) {
                            GuidText(type.majortype, major);
                            GuidText(type.subtype, sub);
                            Log("  out %.40ls: %s, %s%s", info.achName, major, sub, buffers);
                            if (type.pbFormat != NULL) CoTaskMemFree(type.pbFormat);
                            if (type.pUnk != NULL) type.pUnk->Release();
                        }
                    } else {
                        Log("  %s %.40ls: not connected", info.dir == PINDIR_OUTPUT ? "out" : "in", info.achName);
                        if (info.dir == PINDIR_OUTPUT && SUCCEEDED(pin->EnumMediaTypes(&types)) && types != NULL) {
                            if (types->Next(1, &offered, NULL) == S_OK) {
                                GuidText(offered->majortype, major);
                                GuidText(offered->subtype, sub);
                                Log("    offers %s, %s", major, sub);
                                if (offered->pbFormat != NULL) CoTaskMemFree(offered->pbFormat);
                                if (offered->pUnk != NULL) offered->pUnk->Release();
                                CoTaskMemFree(offered);
                            }
                            types->Release();
                        }
                    }
                }
                pin->Release();
            }
            pins->Release();
        }
        filter->Release();
    }
    filters->Release();
}

// A failed RenderFile leaves nothing behind: show how far it gets step by step
void GraphPlayer::Explain()
{
    IBaseFilter *source = NULL;
    IEnumPins *pins = NULL;
    IPin *pin;
    WCHAR url[100];
    PIN_INFO info;
    HRESULT hr;

    Release();
    hr = CoCreateInstance(CLSID_FilterGraph, NULL, CLSCTX_INPROC_SERVER, IID_IGraphBuilder, (void **)&m_graph);
    if (FAILED(hr)) return;
    _snwprintf(url, 99, L"%hs", m_relay.Url().c_str());
    url[99] = 0;
    hr = m_graph->AddSourceFilter(url, L"source", &source);
    Log("diagnosis: AddSourceFilter 0x%08lX", hr);
    if (FAILED(hr) || source == NULL) return;
    if (SUCCEEDED(source->EnumPins(&pins))) {
        while (!m_end && pins->Next(1, &pin, NULL) == S_OK) {
            if (SUCCEEDED(pin->QueryPinInfo(&info))) {
                if (info.pFilter != NULL) info.pFilter->Release();
                if (info.dir == PINDIR_OUTPUT) Log("diagnosis: Render 0x%08lX", m_graph->Render(pin));
            }
            pin->Release();
        }
        pins->Release();
    }
    source->Release();
    if (!m_end) LogGraph();
}

void GraphPlayer::Release()
{
    if (HasVideo()) m_host->OnPlayerVideo(0, 0);
    if (m_control != NULL) m_control->Stop();
    if (m_window != NULL) m_window->put_Visible(OAFALSE);
    Drop(&m_window);
    Drop(&m_video);
    Drop(&m_audio);
    Drop(&m_seeking);
    Drop(&m_event);
    Drop(&m_control);
    Drop(&m_graph);
    m_yuv.Release();
}

//------------------------------------------------------------------------------
// Video

// The renderer's window fills the screen without an owner: then the renderer needs
// no colour key, and what the video leaves free is black. It has to be in front,
// because the renderer hides the video when its window is covered, but must never
// get the focus, which belongs to the RDP control.
void GraphPlayer::ShowWindow()
{
    int width = GetSystemMetrics(SM_CXSCREEN), height = GetSystemMetrics(SM_CYSCREEN);
    HRESULT style, position;
    HWND h;

    if (m_window == NULL) {
        PlaceVideo();
        m_host->OnPlayerVideo(m_width, m_height);
        return;
    }
    m_window->put_AutoShow(OAFALSE);
    style = m_window->put_WindowStyle((long)WS_POPUP);
    m_window->put_WindowStyleEx(WS_EX_TOPMOST | WS_EX_NOACTIVATE);
    m_window->put_Caption(TITLE);
    m_window->put_BorderColor(0);
    position = m_window->SetWindowPosition(0, 0, width, height);
    h = FindWindow(NULL, TITLE);
    if (h == NULL || FAILED(style) || FAILED(position))
        Log("ERROR video window %p: style 0x%08lX, position 0x%08lX", h, style, position);
    if (h != NULL) SetWindowPos(h, HWND_TOPMOST, 0, 0, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    else m_window->put_Visible(OATRUE);
    PlaceVideo();
    m_host->OnPlayerVideo(m_width, m_height);
}

// Media Center has already given the area the right shape. Until it says where, the
// video fills the screen as far as its shape allows.
void GraphPlayer::PlaceVideo()
{
    RECT area, source;
    long width, height, w, h;
    HRESULT hr, part;

    if (!HasVideo()) return;
    if (!m_host->PlayerVideoArea(&area, &source)) {
        if (!IsRectEmpty(&m_area)) return;          // stays where it was
        width = GetSystemMetrics(SM_CXSCREEN);
        height = GetSystemMetrics(SM_CYSCREEN);
        w = width;
        h = MulDiv(width, m_height, m_width);
        if (h > height) {
            h = height;
            w = MulDiv(height, m_width, m_height);
        }
        SetRect(&area, (width - w) / 2, (height - h) / 2, (width - w) / 2 + w, (height - h) / 2 + h);
        SetRect(&source, 0, 0, m_width, m_height);
    }
    if ((EqualRect(&area, &m_area) && EqualRect(&source, &m_source)) || IsRectEmpty(&area) || IsRectEmpty(&source)) return;
    part = S_OK;
    if (m_yuv.Active()) {
        RECT coded;

        SetRect(&coded, MulDiv(source.left, m_codedWidth, m_width), source.top,
            MulDiv(source.right, m_codedWidth, m_width), source.bottom);
        if (coded.right > m_codedWidth) coded.right = m_codedWidth;
        if (coded.bottom > m_height) coded.bottom = m_height;
        hr = m_yuv.Place(coded, area) ? S_OK : E_FAIL;
        m_area = area;
        m_source = source;
        LogPlace(FAILED(hr));
        return;
    }
    if (source.left <= 1 && source.top <= 1 && source.right >= m_width - 1 && source.bottom >= m_height - 1) {
        if (!IsRectEmpty(&m_source)) part = m_video->SetDefaultSourcePosition();
    } else part = m_video->SetSourcePosition(MulDiv(source.left, m_codedWidth, m_width), source.top,
        MulDiv(source.right - source.left, m_codedWidth, m_width), source.bottom - source.top);
    m_area = area;
    m_source = source;
    hr = m_video->SetDestinationPosition(area.left, area.top, area.right - area.left, area.bottom - area.top);
    LogPlace(FAILED(hr) || FAILED(part));
}

void GraphPlayer::LogPlace(bool refused)
{
    Log("video (%ld,%ld)-(%ld,%ld) to (%ld,%ld)-(%ld,%ld)%s", m_source.left, m_source.top, m_source.right,
        m_source.bottom, m_area.left, m_area.top, m_area.right, m_area.bottom, refused ? ", ERROR refused" : "");
}

//------------------------------------------------------------------------------
// Playing

void GraphPlayer::Play()
{
    MSG msg;
    LONGLONG at;
    OAFilterState state;
    HRESULT hr;

    m_lastLog = GetTickCount();
    while (!m_end) {
        MsgWaitForMultipleObjects(1, &m_wake, FALSE, SLICE_MS, QS_ALLINPUT);
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) continue;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (m_end) break;
        Command();
        if (m_state == STATE_FAILED) continue;
        if (m_volume != m_volumeSet) {
            m_volumeSet = m_volume;
            // DirectShow wants hundredths of a decibel
            long level = m_volumeSet == 0 ? -10000 : (long)(2000 * log10((double)m_volumeSet / 65535));
            if (m_audio != NULL && FAILED(hr = m_audio->put_Volume(level))) Log("ERROR put_Volume(%ld) 0x%08lX", level, hr);
        }
        Events();
        if (m_rtsp) Fill();
        if (m_state == STATE_FAILED) continue;
        if (m_starting && !m_filling && (m_state == STATE_PLAYING || Winds())) {
            hr = m_control->GetState(0, &state);
            if (hr == S_OK && state == State_Running) {
                m_starting = false;
                Log("running after %lu ms", GetTickCount() - m_startSince);
                if (!m_quiet) m_host->OnPlayerEvent(PLAYER_BUFFERED);
            } else if (GetTickCount() - m_startSince > RUN_MS && m_winding) {
                m_starting = false;
                Log("no pictures for winding");
            } else if (GetTickCount() - m_startSince > RUN_MS) {
                Fail("the graph does not run", hr);
                continue;
            }
        }
        if (m_state == STATE_SCANNING && (m_winding || !Winds())) Scan();       // otherwise Fill has the position
        else if (m_state == STATE_PLAYING && !m_starting && !m_rtsp && SUCCEEDED(m_seeking->GetCurrentPosition(&at)))
            m_position = (unsigned long)(at / UNITS);
        if (m_duration == 0 && !m_rtsp && SUCCEEDED(m_seeking->GetDuration(&at))) m_duration = (unsigned long)(at / UNITS);
        PlaceVideo();
        if (GetTickCount() - m_lastLog > LOG_MS) {
            m_lastLog = GetTickCount();
            if (m_state == STATE_PLAYING) {
                Log("at %lu of %lu ms", (unsigned long)m_position, (unsigned long)m_duration);
                if (m_rtsp) Log("  %s; waited %lu times, %lu frames dropped", m_feed.Status().c_str(), m_fills,
                    m_feedSource.Dropped());
                if (m_yuv.Active()) Log("  %lu frames shown", m_yuv.Shown());
            }
        }
    }
}

// RTSP: starts the graph when enough has been received, and stops it for a while when
// that runs out. The PC sends lively scenes slower than they play.
void GraphPlayer::Fill()
{
    unsigned long elapsed, start, buffered;
    __int64 at;
    bool complete = m_feed.Complete();
    HRESULT hr;

    if (m_feed.Failed() && m_state != STATE_ENDED) {
        Fail("the feed has failed", 0);
        return;
    }
    if (m_state != STATE_PLAYING && !Winds()) return;
    if (!m_filling) {
        if (m_starting || !m_feedSource.Elapsed(&elapsed)) return;
        if (Winds() && m_winding) return;   // Scan has it
        if (Winds()) {
            at = m_baseMs + (__int64)elapsed * m_rate / 1000;
            if (at < 0) at = 0;
            if (m_duration != 0 && at > (__int64)m_duration) at = m_duration;
            m_position = (unsigned long)at;
            return;
        }
        m_position = m_baseMs + elapsed;
        if (m_duration != 0 && m_position > m_duration) m_position = m_duration;
        if (complete || m_feed.BufferedMs(m_position) >= LOW_MS) return;
        m_fills++;
        m_fillMs = m_fillMs * 2 > MAX_FILL_MS ? MAX_FILL_MS : m_fillMs * 2;
        hr = m_control->Pause();
        Log("run out at %lu ms, collecting %lu ms (0x%08lX); %s", (unsigned long)m_position, m_fillMs, hr,
            m_feed.Status().c_str());
        m_filling = m_starting = m_quiet = true;
        m_startSince = GetTickCount();
        return;
    }
    if (!m_feed.StartMs(&start)) return;
    if (m_baseMs != start) {
        m_baseMs = start;
        if (!m_winding) m_position = start;
    }
    if (Winds()) {
        // One picture is enough: the next ones come when they are due
        m_rate = m_feed.Rate();
        if (!complete && (m_feed.BufferedMs(start) == 0 || GetTickCount() - m_startSince < WIND_LEAD_MS)) return;
        m_filling = false;
        m_startSince = GetTickCount();
        hr = m_control->Run();
        Log("from %lu ms at %.2f times the speed (0x%08lX)", start, m_rate / 1000.0, hr);
        if (FAILED(hr)) Fail("the graph does not start", hr);
        return;
    }
    if (m_fillMs < SLOW_FILL_MS && !m_feed.Faster()) m_fillMs = SLOW_FILL_MS;
    buffered = m_feed.BufferedMs(m_position);
    if (!complete && buffered < m_fillMs && (buffered == 0 || GetTickCount() - m_startSince < FILL_LIMIT_MS)) return;
    m_filling = false;
    Log("collected %lu ms in %lu ms", complete ? 0 : buffered, GetTickCount() - m_startSince);
    m_startSince = GetTickCount();
    hr = m_control->Run();
    if (FAILED(hr)) Fail("the graph does not start", hr);
}

// Stop ends the decoders before the source, which reports the frame that they refuse as an
// error. That and an end from before a seek have nothing to do with what follows.
void GraphPlayer::DropEvents()
{
    long code, p1, p2;

    while (m_event->GetEvent(&code, &p1, &p2, 0) == S_OK) {
        if (code == EC_ERRORABORT || code == EC_STREAM_ERROR_STOPPED || code == EC_COMPLETE)
            Log("event 0x%02lX (0x%lX) of the stop, ignored", code, p1);
        m_event->FreeEventParams(code, p1, p2);
    }
}

void GraphPlayer::Events()
{
    long code, p1, p2;

    while (!m_end && m_event->GetEvent(&code, &p1, &p2, 0) == S_OK) {
        m_event->FreeEventParams(code, p1, p2);
        switch (code) {
        case EC_COMPLETE:
            Log("the end, at %lu of %lu ms", (unsigned long)m_position, (unsigned long)m_duration);
            if (m_state != STATE_PLAYING && !Winds()) break;
            m_position = Winds() && m_rate < 0 ? 0 : m_duration;
            m_state = STATE_ENDED;
            m_starting = false;
            m_host->OnPlayerEvent(PLAYER_ENDED);
            break;
        case EC_ERRORABORT:
        case EC_STREAM_ERROR_STOPPED:
            Fail("the graph has stopped", p1);
            return;
        case EC_PAUSED:                     // comes with each step
        case EC_CLOCK_CHANGED:
            break;
        default:
            Log("event 0x%02lX (0x%lX, 0x%lX)", code, p1, p2);
            break;
        }
    }
}

void GraphPlayer::Fail(const char *why, long code)
{
    if (m_state == STATE_FAILED) return;
    Log("ERROR %s (0x%08lX)", why, code);
    m_state = STATE_FAILED;
    m_winding = m_starting = m_filling = false;
    if (m_opening) return;                  // OpenMedia is refused, then Release stops the graph
    // First the event: a decoder that has failed can take seconds to stop
    m_host->OnPlayerEvent(PLAYER_DISCONNECTED);
    m_control->Stop();
}

void GraphPlayer::Command()
{
    bool start, pause, wind;
    long ms, rate, skip;
    int direction;
    HRESULT hr;

    EnterCriticalSection(&m_lock);
    start = m_wantStart;
    pause = m_wantPause;
    wind = m_wantWind;
    direction = m_windDirection;
    ms = m_startMs;
    rate = m_startRate;
    skip = m_skip;
    m_skip = 0;
    m_wantStart = m_wantPause = m_wantWind = false;
    LeaveCriticalSection(&m_lock);
    if (m_state == STATE_FAILED) return;
    if (start) {
        m_quiet = false;
        DoStart(ms, rate);
    }
    if (start || pause) m_winding = false;
    if (wind) DoWind(direction);
    else if (pause && m_state == STATE_SCANNING) {
        Seek(m_position);
        m_state = STATE_PAUSED;
    } else if (pause && m_state == STATE_PLAYING) {
        m_state = STATE_PAUSED;
        m_starting = m_filling = false;
        hr = m_control->Pause();
        Log("paused at %lu ms (0x%08lX)", (unsigned long)m_position, hr);
    }
    if (skip != 0) DoSkip(skip);
}

// The sound is the clock of a graph, but at other speeds there is none. The graph has
// to be stopped.
void GraphPlayer::SetClock(bool system)
{
    IMediaFilter *filter = NULL;
    IReferenceClock *clock = NULL;
    HRESULT hr;

    if (system == m_systemClock) return;
    if (system) {
        hr = CoCreateInstance(CLSID_SystemClock, NULL, CLSCTX_INPROC_SERVER, IID_IReferenceClock, (void **)&clock);
        if (SUCCEEDED(hr)) hr = m_graph->QueryInterface(IID_IMediaFilter, (void **)&filter);
        if (SUCCEEDED(hr)) hr = filter->SetSyncSource(clock);
    } else hr = m_graph->SetDefaultSyncSource();
    if (SUCCEEDED(hr)) m_systemClock = system;
    else Log("ERROR no other clock (0x%08lX)", hr);
    Drop(&filter);
    Drop(&clock);
}

bool GraphPlayer::Seek(unsigned long ms, long rate)
{
    LONGLONG at = (LONGLONG)ms * UNITS;
    DWORD start = GetTickCount();
    HRESULT hr;

    if (m_rtsp) {
        // The threads of the source end with Stop and start with Pause
        m_control->Stop();
        DropEvents();
        SetClock(rate != 1000);
        m_feedRate = rate;
        if (rate != 1000 && !m_speeds) m_feed.Wind(ms, rate);
        else m_feed.Seek(ms, rate);
        m_baseMs = 0xFFFFFFFF;              // known when the PC has answered
        hr = m_control->Pause();
    } else hr = m_seeking->SetPositions(&at, AM_SEEKING_AbsolutePositioning, NULL, AM_SEEKING_NoPositioning);

    Log("%sseek to %lu ms: 0x%08lX in %lu ms", FAILED(hr) ? "ERROR " : "", ms, hr, GetTickCount() - start);
    if (SUCCEEDED(hr)) m_position = ms;
    return SUCCEEDED(hr);
}

void GraphPlayer::DoStart(long ms, long rate)
{
    unsigned long position = m_position, difference;
    HRESULT hr;

    if (ms < 0) ms = m_state == STATE_ENDED ? 0 : (long)position;
    if (m_duration != 0 && (unsigned long)ms > m_duration) ms = m_duration;
    difference = (unsigned long)ms > position ? ms - position : position - ms;
    if (rate != 1000 && m_rtsp && m_speeds) {
        if (Winds() && rate == m_feedRate && difference < SAME_PLACE_MS) return;
        WindFeed(ms, rate);
        return;
    }
    if (rate != 1000) {
        DoScan(ms, rate);
        return;
    }
    // After an error in Seek it goes on from where it is
    if (m_state == STATE_PLAYING && difference < SAME_PLACE_MS) return;
    if (m_state == STATE_ENDED || m_state == STATE_SCANNING ||
        difference >= (m_state == STATE_PAUSED ? SAME_PLACE_MS : 1)) Seek(ms);
    m_startSince = GetTickCount();
    m_starting = true;
    m_state = STATE_PLAYING;
    if (m_rtsp) {                           // Fill lets it run
        m_filling = true;
        Log("play from %ld ms", ms);
        return;
    }
    hr = m_control->Run();
    Log("play from %ld ms (0x%08lX)", ms, hr);
    if (FAILED(hr)) Fail("the graph does not start", hr);
}

void GraphPlayer::WindFeed(unsigned long ms, long rate)
{
    Seek(ms, rate);
    m_rate = rate;
    m_startSince = m_scanSince = GetTickCount();
    m_scanFrom = ms;
    m_starting = m_filling = true;
    m_state = STATE_SCANNING;
    Log("%s from %lu ms, %ld times the speed", m_winding ? "stills" : "the PC winds", ms, rate / 1000);
}

void GraphPlayer::DoWind(int direction)
{
    static const long RATES[] = { 8000, 16000, 32000 };
    static const int COUNT = sizeof(RATES) / sizeof(RATES[0]);
    int i = 0;

    if (direction == 0) {
        if (!m_winding) return;
        m_winding = false;
        m_quiet = true;
        DoStart(-1, 1000);
        return;
    }
    if (m_state != STATE_PLAYING && m_state != STATE_SCANNING) return;
    if (m_state == STATE_SCANNING && (m_rate > 0) == (direction > 0))
        while (i < COUNT - 1 && RATES[i] <= (m_rate > 0 ? m_rate : -m_rate)) i++;
    m_winding = m_quiet = true;
    if (m_rtsp && HasVideo()) {
        WindFeed(m_position, direction > 0 ? RATES[i] : -RATES[i]);
        return;
    }
    DoScan(m_position, direction > 0 ? RATES[i] : -RATES[i]);
}

void GraphPlayer::DoSkip(long ms)
{
    long to = (long)m_position + ms;

    if (m_state != STATE_PLAYING && m_state != STATE_PAUSED && !(m_state == STATE_SCANNING && m_winding)) return;
    Log("skip from %lu ms to %ld ms", (unsigned long)m_position, to);
    m_winding = false;
    if (to < 0) to = 0;
    if (m_duration != 0 && (unsigned long)to >= m_duration) {
        if (m_state == STATE_PAUSED) return;
        m_control->Pause();
        m_starting = m_filling = false;
        m_position = m_duration;
        m_state = STATE_ENDED;
        m_host->OnPlayerEvent(PLAYER_ENDED);
        return;
    }
    if (m_state == STATE_PAUSED) {
        Seek(to);
        return;
    }
    m_quiet = true;
    m_state = STATE_SCANNING;               // for DoStart: another place, however near
    DoStart(to, 1000);
}

// As in MediaPlayer: the graph waits, and the position moves by the clock
void GraphPlayer::DoScan(unsigned long ms, long rate)
{
    if (m_state == STATE_PLAYING) m_control->Pause();
    m_starting = m_filling = false;
    m_state = STATE_SCANNING;
    m_rate = rate;
    m_scanFrom = m_position = ms;
    m_scanSince = GetTickCount();
    Log("scanning from %lu ms, %ld times the speed", ms, rate / 1000);
    if (!m_winding) m_host->OnPlayerEvent(PLAYER_BUFFERED);
}

void GraphPlayer::Scan()
{
    __int64 at = m_scanFrom + (__int64)(GetTickCount() - m_scanSince) * m_rate / 1000;

    if (at < 0) at = 0;
    if (m_duration != 0 && at > (__int64)m_duration) at = m_duration;
    m_position = (unsigned long)at;
    if (at == 0 && m_rate < 0 && m_winding) {
        DoWind(0);
        return;
    }
    if ((at == 0 && m_rate < 0) || (m_duration != 0 && at == (__int64)m_duration && m_rate > 0)) {
        m_state = STATE_ENDED;
        m_winding = false;
        m_host->OnPlayerEvent(PLAYER_ENDED);
    }
}
