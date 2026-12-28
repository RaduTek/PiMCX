/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// uiplane.cpp - UI plane output, see uiplane.h
//
#include <string.h>
#include "uiplane.h"

#define FRAME_MS        33
#define GL_FRAME_MS     16              // while nothing moves; then the display sets the pace
#define FAR_OFF         32              // see farPixels
#define PARSE_MS        100             // then a frame is due, even if more data is waiting
#define BEHIND_BYTES    (128 * 1024)
#define STACK_BYTES     (256 * 1024)

static double Milliseconds()
{
    LARGE_INTEGER now, frequency;

    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return now.QuadPart * 1000.0 / frequency.QuadPart;
}

DrawWorkers::DrawWorkers()
    : m_wake(NULL), m_done(NULL), m_count(0), m_parts(0), m_work(NULL), m_context(NULL), m_next(0), m_busy(0),
      m_end(false)
{
}

void DrawWorkers::Start(int priority, int threads)
{
    int others;
#ifdef UNDER_CE
    others = (int)CeGetTotalProcessors() - 1;
#else
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    others = (int)info.dwNumberOfProcessors - 1;
#endif

    if (threads > 0 && others > threads - 1) others = threads - 1;
    if (others > MAX_WORKERS) others = MAX_WORKERS;
    if (m_count != 0 || others < 1) return;
    m_end = false;
    m_wake = CreateSemaphore(NULL, 0, MAX_WORKERS, NULL);
    m_done = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (m_wake == NULL || m_done == NULL) return;
    while (m_count < others) {
        m_threads[m_count] = CreateThread(NULL, STACK_BYTES, ThreadProc, this, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
        if (m_threads[m_count] == NULL) break;
        SetThreadPriority(m_threads[m_count], priority);
        m_count++;
    }
}

void DrawWorkers::Stop()
{
    int i;

    m_end = true;
    if (m_count != 0) ReleaseSemaphore(m_wake, m_count, NULL);
    for (i = 0; i < m_count; i++) {
        WaitForSingleObject(m_threads[i], INFINITE);
        CloseHandle(m_threads[i]);
    }
    m_count = 0;
    if (m_wake != NULL) CloseHandle(m_wake);
    if (m_done != NULL) CloseHandle(m_done);
    m_wake = m_done = NULL;
}

void DrawWorkers::Run(void (*work)(void *context, int part), void *context, int parts)
{
    m_work = work;
    m_context = context;
    m_parts = parts;
    InterlockedExchange((LONG *)&m_next, 0);
    InterlockedExchange((LONG *)&m_busy, m_count);
    if (m_count != 0) ReleaseSemaphore(m_wake, m_count, NULL);
    Work();
    // Every thread has to report, or a late one could take parts of the next job
    if (m_count != 0) WaitForSingleObject(m_done, INFINITE);
}

void DrawWorkers::Work()
{
    int part;

    while ((part = (int)InterlockedIncrement((LONG *)&m_next) - 1) < m_parts) m_work(m_context, part);
}

DWORD WINAPI DrawWorkers::ThreadProc(LPVOID param)
{
    DrawWorkers *w = (DrawWorkers *)param;

    for (;;) {
        WaitForSingleObject(w->m_wake, INFINITE);
        if (w->m_end) return 0;
        w->Work();
        if (InterlockedDecrement((LONG *)&w->m_busy) == 0) SetEvent(w->m_done);
    }
}

UiPlane::UiPlane()
    : m_splash(NULL), m_scene(NULL), m_threads(0), m_waiting(0), m_behind(false), m_hello(false), m_thread(NULL), m_stop(NULL), m_data(NULL),
      m_ready(NULL), m_window(NULL), m_gl(false), m_glError(""), m_compare(0), m_compared(0), m_worstAverage(0), m_lastStart(0), m_threadId(0),
      m_hdc(NULL), m_pitch(0), m_next(0), m_first(true), m_shown(false), m_wanted(true), m_videoWidth(0),
      m_videoHeight(0), m_error("")
{
    InitializeCriticalSection(&m_lock);
    memset(&m_info, 0, sizeof(m_info));
    memset(&m_stats, 0, sizeof(m_stats));
    memset(&m_frame, 0, sizeof(m_frame));
    m_buffers[0] = m_buffers[1] = NULL;
}

UiPlane::~UiPlane()
{
    Stop();
    DeleteCriticalSection(&m_lock);
}

bool UiPlane::Command(DWORD command, VC4OVL_REQUEST *req)
{
    req->dwSize = sizeof(*req);
    req->dwCommand = command;
    memset(&m_info, 0, sizeof(m_info));
    m_info.dwSize = sizeof(m_info);
    return ExtEscape(m_hdc, VC4OVL_ESCAPE, sizeof(*req), (LPCSTR)req, sizeof(m_info), (LPSTR)&m_info) > 0;
}

bool UiPlane::CreatePlane(int width, int height)
{
    VC4OVL_REQUEST req;

    m_hdc = GetDC(NULL);
    memset(&req, 0, sizeof(req));
    req.dwFourCC = VC4OVL_FOURCC_ARGB;
    req.dwWidth = width;
    req.dwHeight = height;
    req.dwBuffers = 2;
    if (Command(VC4OVL_CMD_CREATE, &req) && m_info.pFrame[0] != NULL && m_info.pFrame[1] != NULL) {
        m_buffers[0] = m_info.pFrame[0];
        m_buffers[1] = m_info.pFrame[1];
        m_pitch = m_info.dwPitch;
        m_pixels.assign((size_t)width * height, 0);
        m_frame.pixels = &m_pixels[0];
        return true;
    }
    ReleaseDC(NULL, m_hdc);
    m_hdc = NULL;
    return false;
}

bool UiPlane::StartThread(HANDLE ready)
{
    m_ready = ready;
    m_thread = CreateThread(NULL, STACK_BYTES, ThreadProc, this, STACK_SIZE_PARAM_IS_A_RESERVATION, &m_threadId);
    if (m_thread == NULL) return false;
    // Keyboard and network come first
    m_behind = false;
    SetThreadPriority(m_thread, THREAD_PRIORITY_BELOW_NORMAL);
    if (ready != NULL) WaitForSingleObject(ready, INFINITE);
    return true;
}

bool UiPlane::Start(Splash *splash, Scene *scene, int width, int height, bool display)
{
    HANDLE ready;

    if (m_thread != NULL) return true;
    m_splash = splash;
    m_scene = scene;
    m_error = "";
    m_next = 0;
    m_first = true;
    m_shown = false;
    m_before = RasterRect();
    m_frame.width = m_frame.stride = width;
    m_frame.height = height;
    m_lastStart = 0;
    m_compared = GetTickCount();
    m_gl = false;
    m_glError = "";
    m_stop = CreateEvent(NULL, TRUE, FALSE, NULL);
    m_data = CreateEvent(NULL, FALSE, !m_packets.empty(), NULL);
    if (display && m_window != NULL) {
        // The context belongs to the thread, so that has to try
        ready = CreateEvent(NULL, TRUE, FALSE, NULL);
        if (ready != NULL && StartThread(ready) && !m_gl) {
            WaitForSingleObject(m_thread, INFINITE);
            CloseHandle(m_thread);
            m_thread = NULL;
        }
        m_ready = NULL;
        if (ready != NULL) CloseHandle(ready);
        if (m_thread != NULL) return true;
    }
    if (display && !CreatePlane(width, height)) m_error = "the display driver has not created a UI plane";
    if (m_buffers[0] != NULL) {
        m_workers.Start(THREAD_PRIORITY_BELOW_NORMAL, m_threads);
        m_scene->SetWorkers(&m_workers);
    }
    if (!StartThread(NULL)) {
        m_error = "no thread for drawing";
        Stop();
        return false;
    }
    return true;
}

void UiPlane::Stop(bool keepData)
{
    VC4OVL_REQUEST req;
    size_t i;

    if (m_thread != NULL) {
        SetEvent(m_stop);
        WaitForSingleObject(m_thread, INFINITE);
        CloseHandle(m_thread);
        m_thread = NULL;
    }
    if (m_scene != NULL) m_scene->SetWorkers(NULL);
    m_workers.Stop();
    if (m_stop != NULL) CloseHandle(m_stop);
    if (m_data != NULL) CloseHandle(m_data);
    m_stop = m_data = NULL;
    if (!keepData) {
        for (i = 0; i < m_packets.size(); i++) delete m_packets[i];
        m_packets.clear();
        m_waiting = 0;
    }
    if (m_hdc != NULL) {
        memset(&req, 0, sizeof(req));
        req.dwFlags = VC4OVL_FLAG_UI;
        Command(VC4OVL_CMD_DESTROY, &req);
        ReleaseDC(NULL, m_hdc);
        m_hdc = NULL;
    }
    m_buffers[0] = m_buffers[1] = NULL;
}

void UiPlane::Receive(const BYTE *data, size_t size)
{
    Packet *packet = new Packet;

    packet->data.assign((const char *)data, size);
    packet->time = GetTickCount();
    EnterCriticalSection(&m_lock);
    m_packets.push_back(packet);
    m_waiting += size;
    // Data comes faster than one slow processor can handle it, and what receives it goes
    // first: without a turn the scene falls behind by seconds, and the PC gives up. Ahead
    // of the receiver it holds up the PC instead. It cannot do this itself.
    if (m_waiting > BEHIND_BYTES && !m_behind && m_thread != NULL) {
        m_behind = true;
        SetThreadPriority(m_thread, THREAD_PRIORITY_ABOVE_NORMAL);
    }
    LeaveCriticalSection(&m_lock);
    if (m_data != NULL) SetEvent(m_data);
}

void UiPlane::SayHello()
{
    EnterCriticalSection(&m_lock);
    m_hello = true;
    LeaveCriticalSection(&m_lock);
    if (m_data != NULL) SetEvent(m_data);
}

UiPlaneStats UiPlane::TakeStats()
{
    UiPlaneStats stats;

    EnterCriticalSection(&m_lock);
    stats = m_stats;
    stats.waitingBytes = m_waiting;
    m_stats.frames = m_stats.parseMs = m_stats.longestWaitMs = 0;
    m_stats.over16 = m_stats.over33 = m_stats.intervals = m_stats.compared = 0;
    m_stats.intervalMs = m_stats.difference = m_stats.worstDifference = m_stats.farPixels = 0;
    memset(&m_stats.gl, 0, sizeof(m_stats.gl));
    m_stats.drawMs = m_stats.copyMs = m_stats.flipMs = m_stats.worstMs = 0;
    LeaveCriticalSection(&m_lock);
    return stats;
}

void UiPlane::ShowVideo(int width, int height)
{
    EnterCriticalSection(&m_lock);
    m_videoWidth = width;
    m_videoHeight = height;
    LeaveCriticalSection(&m_lock);
}

bool UiPlane::VideoArea(RECT *area, RECT *source)
{
    int width = GetSystemMetrics(SM_CXSCREEN), height = GetSystemMetrics(SM_CYSCREEN);
    RasterRect r;

    EnterCriticalSection(&m_lock);
    r = m_videoArea;
    SetRect(source, m_videoSource.left, m_videoSource.top, m_videoSource.right, m_videoSource.bottom);
    LeaveCriticalSection(&m_lock);
    if (r.Empty() || m_frame.width <= 0 || m_frame.height <= 0) return false;
    area->left = r.left * width / m_frame.width;
    area->top = r.top * height / m_frame.height;
    area->right = r.right * width / m_frame.width;
    area->bottom = r.bottom * height / m_frame.height;
    return true;
}

DWORD WINAPI UiPlane::ThreadProc(LPVOID param)
{
    ((UiPlane *)param)->Run();
    return 0;
}

void UiPlane::Copy(const RasterRect &r, int buffer)
{
    int y;

    for (y = r.top; y < r.bottom; y++)
        memcpy(m_buffers[buffer] + (size_t)y * m_pitch + r.left * 4,
            m_frame.pixels + (size_t)y * m_frame.stride + r.left, (r.right - r.left) * 4);
}

void UiPlane::Run()
{
    HANDLE events[2];
    DWORD due = GetTickCount(), now, wait;

    if (m_ready != NULL) {
        if (m_compare != 0) m_render.KeepPixels();
        m_gl = m_render.Open(m_window, m_frame.width, m_frame.height);
        m_glError = m_render.Error();
        SetEvent(m_ready);
        if (!m_gl) return;
    }
    events[0] = m_stop;
    events[1] = m_data;
    for (;;) {
        now = GetTickCount();
        wait = (long)(due - now) > 0 ? due - now : 0;
        if (WaitForMultipleObjects(2, events, FALSE, wait) == WAIT_OBJECT_0) break;
        Parse();
        now = GetTickCount();
        if ((long)(now - due) < 0) continue;
        Frame();
        if (m_gl && m_lastStart != 0) {
            due = GetTickCount();           // Present has waited
            continue;
        }
        due = now + (m_gl ? GL_FRAME_MS : FRAME_MS);
        now = GetTickCount();
        if ((long)(due - now) < 1) due = now + 1;
    }
    m_render.Close();
}

// The same items in software. The clock of the session goes on, so frames are lost.
void UiPlane::Compare()
{
    std::vector<unsigned int> gl, software((size_t)m_frame.width * m_frame.height);
    RasterFrame frame = m_frame;
    double sum = 0, average;
    size_t i, far_ = 0;
    int k, d, most;

    frame.pixels = &software[0];
    m_render.Read(&gl);
    m_scene->Render(&frame);
    for (i = 0; i < gl.size(); i++) {
        if (gl[i] == software[i]) continue;
        for (k = most = 0; k < 32; k += 8) {
            d = (int)((gl[i] >> k) & 255) - (int)((software[i] >> k) & 255);
            if (d < 0) d = -d;
            if (d > most) most = d;
            sum += d;
        }
        if (most > FAR_OFF) far_++;
    }
    average = sum / 4 / gl.size();
    EnterCriticalSection(&m_lock);
    if (average >= m_stats.worstDifference) m_stats.worstDifference = average;
    if ((double)far_ / gl.size() > m_stats.farPixels) m_stats.farPixels = (double)far_ / gl.size();
    m_stats.difference += average;
    m_stats.compared++;
    LeaveCriticalSection(&m_lock);
    if (m_worstGl.empty() || average > m_worstAverage) {
        m_worstAverage = average;
        m_worstGl.swap(gl);
        m_worstSoftware.swap(software);
    }
    m_compared = GetTickCount();
}

static bool SavePicture(const WCHAR *path, const std::vector<unsigned int> &pixels, int width, int height)
{
    BITMAPFILEHEADER file;
    BITMAPINFOHEADER info;
    HANDLE h = CreateFile(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD done, size = (DWORD)pixels.size() * 4;
    bool ok;

    if (h == INVALID_HANDLE_VALUE) return false;
    memset(&file, 0, sizeof(file));
    memset(&info, 0, sizeof(info));
    file.bfType = 0x4D42;
    file.bfOffBits = sizeof(file) + sizeof(info);
    file.bfSize = file.bfOffBits + size;
    info.biSize = sizeof(info);
    info.biWidth = width;
    info.biHeight = -height;
    info.biPlanes = 1;
    info.biBitCount = 32;
    ok = WriteFile(h, &file, sizeof(file), &done, NULL) && WriteFile(h, &info, sizeof(info), &done, NULL) &&
        WriteFile(h, &pixels[0], size, &done, NULL);
    CloseHandle(h);
    return ok;
}

bool UiPlane::SaveCompared(const WCHAR *gl, const WCHAR *software)
{
    return m_thread == NULL && !m_worstGl.empty() && SavePicture(gl, m_worstGl, m_frame.width, m_frame.height) &&
        SavePicture(software, m_worstSoftware, m_frame.width, m_frame.height);
}

// Handles what has arrived; the answers go out before the next frame
void UiPlane::Parse()
{
    std::vector<Packet *> packets;
    DWORD start = GetTickCount(), longest = 0, waited;
    bool hello;
    size_t i, k, size = 0;

    EnterCriticalSection(&m_lock);
    packets.swap(m_packets);
    hello = m_hello;
    m_hello = false;
    LeaveCriticalSection(&m_lock);
    if (hello) m_splash->SayHello();
    for (i = 0; i < packets.size() && GetTickCount() - start < PARSE_MS; i++) {
        waited = GetTickCount() - packets[i]->time;
        if (waited > longest) longest = waited;
        m_splash->Receive((const unsigned char *)packets[i]->data.data(), packets[i]->data.size());
        size += packets[i]->data.size();
        delete packets[i];
    }
    k = i;
    EnterCriticalSection(&m_lock);
    if (k < packets.size()) m_packets.insert(m_packets.begin(), packets.begin() + k, packets.end());
    if (!m_packets.empty()) SetEvent(m_data);
    m_waiting -= size;
    if (m_behind && m_waiting <= BEHIND_BYTES) {
        m_behind = false;
        SetThreadPriority(m_thread, THREAD_PRIORITY_BELOW_NORMAL);
    }
    m_stats.parseMs += GetTickCount() - start;
    if (longest > m_stats.longestWaitMs) m_stats.longestWaitMs = longest;
    m_stats.objects = m_splash->Objects();
    m_stats.dataBytes = m_splash->DataBytes();
    m_stats.imageBytes = m_scene->ImageBytes();
    m_stats.messages = m_splash->Messages();
    m_stats.connected = m_splash->Connected();
    LeaveCriticalSection(&m_lock);
}

void UiPlane::Frame()
{
    VC4OVL_REQUEST req;
    RasterRect changed, area, source;
    double start = Milliseconds(), drawn, copied, end, took;
    bool wanted = m_wanted;
    int width, height;

    EnterCriticalSection(&m_lock);
    width = m_videoWidth;
    height = m_videoHeight;
    LeaveCriticalSection(&m_lock);
    m_scene->SetVideo(width, height);
    m_scene->Tick(GetTickCount());          // also without a plane: the PC waits for animations
    if (m_buffers[0] == NULL && !m_gl) return;
    if (m_gl) {
        if (m_scene->Layout(m_frame.width, m_frame.height) || m_first) {
            changed = RasterRect(0, 0, m_frame.width, m_frame.height);
            m_render.Draw(m_scene->ItemList(), m_scene->Background());
        }
    }
    else changed = m_scene->Draw(&m_frame, m_first);
    m_scene->VideoArea(&area, &source);
    EnterCriticalSection(&m_lock);
    m_videoArea = area;
    m_videoSource = source;
    LeaveCriticalSection(&m_lock);
    drawn = Milliseconds();
    if (changed.Empty()) {
        m_lastStart = 0;
    } else {
        copied = drawn;
        if (m_gl) {
            if (m_compare != 0 && GetTickCount() - m_compared >= m_compare) Compare();
            copied = Milliseconds();
            m_render.Present();
        } else {
            // This buffer has missed the frame before, too
            area = changed;
            area.Add(m_before);
            m_before = changed;
            Copy(area, m_next);
            copied = Milliseconds();
            memset(&req, 0, sizeof(req));
            req.dwFlags = VC4OVL_FLAG_UI | VC4OVL_FLAG_WAIT;
            req.dwBuffer = m_next;
            Command(VC4OVL_CMD_FLIP, &req);
            m_next ^= 1;
        }
        end = Milliseconds();
        took = m_gl ? drawn - start : end - start;
        EnterCriticalSection(&m_lock);
        m_stats.frames++;
        m_stats.drawMs += drawn - start;
        m_stats.copyMs += copied - drawn;
        m_stats.flipMs += end - copied;
        if (took > 1000.0 / 60) m_stats.over16++;
        if (took > 1000.0 / 30) m_stats.over33++;
        if (took > m_stats.worstMs) m_stats.worstMs = took;
        if (m_lastStart != 0) {
            m_stats.intervals++;
            m_stats.intervalMs += start - m_lastStart;
        }
        m_lastStart = start;
        if (m_gl) {
            GlStats gl = m_render.TakeStats();
            m_stats.gl.draws += gl.draws;
            m_stats.gl.uploads += gl.uploads;
            m_stats.gl.uploadBytes += gl.uploadBytes;
            m_stats.gl.uploadMs += gl.uploadMs;
            m_stats.gl.textures = gl.textures;
            m_stats.gl.textureBytes = gl.textureBytes;
            m_stats.notDrawn = m_render.NotDrawn();
        }
        m_stats.items = m_scene->Items();
        LeaveCriticalSection(&m_lock);
    }
    // The window for OpenGL ES is shown and hidden by its owner
    if (!m_gl && wanted != m_shown) {
        memset(&req, 0, sizeof(req));
        req.dwFlags = VC4OVL_FLAG_UI | VC4OVL_FLAG_WAIT;
        req.rcSrc.right = m_frame.width;
        req.rcSrc.bottom = m_frame.height;
        req.rcDst.right = GetSystemMetrics(SM_CXSCREEN);
        req.rcDst.bottom = GetSystemMetrics(SM_CYSCREEN);
        req.fShow = wanted;
        Command(VC4OVL_CMD_SHOW, &req);
        m_shown = wanted;
    }
    m_first = false;
}
