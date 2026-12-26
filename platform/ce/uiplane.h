/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// uiplane.h - follows the scene data and draws it on vc4disp's ARGB UI plane,
// all in one thread of its own, so that the session never waits for a frame
//
#ifndef PIMCX_UIPLANE_H
#define PIMCX_UIPLANE_H

#include <windows.h>
#include <string>
#include <vector>
#include "../../bsp/include/vc4ovl.h"
#include "../../core/scene.h"

struct UiPlaneStats
{
    DWORD frames;                           // that had changes
    double drawMs, copyMs, flipMs;          // sums
    double worstMs;                         // drawing, copying and flipping of one frame
    unsigned long over16, over33;           // frames that took longer, in milliseconds
    DWORD parseMs, longestWaitMs;           // for received data
    // Now
    size_t items, objects, dataBytes, waitingBytes;
    unsigned long messages;
    bool connected;
};

// Threads for the other processors; the caller works, too
class DrawWorkers : public SceneWorkers
{
public:
    DrawWorkers();
    ~DrawWorkers() { Stop(); }
    void Start(int priority, int threads);  // the caller included; 0: one per processor
    void Stop();
    virtual int Count() const { return m_count + 1; }
    virtual void Run(void (*work)(void *context, int part), void *context, int parts);

private:
    static DWORD WINAPI ThreadProc(LPVOID param);
    void Work();

    enum { MAX_WORKERS = 7 };
    HANDLE m_threads[MAX_WORKERS], m_wake, m_done;
    int m_count, m_parts;
    void (*m_work)(void *context, int part);
    void *m_context;
    volatile LONG m_next, m_busy;
    volatile bool m_end;
};

class UiPlane
{
public:
    UiPlane();
    ~UiPlane();
    // From Start to Stop splash and scene belong to the thread, which also calls
    // their hosts. display: false only follows the data. The thread runs even if
    // the plane cannot be created; Error() tells why.
    bool Start(Splash *splash, Scene *scene, int width, int height, bool display);
    void Stop();
    bool Running() const { return m_thread != NULL; }
    DWORD ThreadId() const { return m_threadId; }
    const char *Error() const { return m_error; }

    void Receive(const BYTE *data, size_t size);    // returns at once
    void SayHello();                                // see Splash
    void SetThreads(int threads) { m_threads = threads; }   // for drawing, before Start; 0: one per processor
    void Show(bool visible) { m_wanted = visible; }
    bool Visible() const { return m_wanted; }
    // A video plays on an overlay below the plane: the plane is transparent where
    // Media Center wants to have it. 0, 0: none any more.
    void ShowVideo(int width, int height);
    // area on the screen, source in the video; false: nowhere now
    bool VideoArea(RECT *area, RECT *source);
    UiPlaneStats TakeStats();                       // sums since the last call

private:
    struct Packet { std::string data; DWORD time; };

    static DWORD WINAPI ThreadProc(LPVOID param);
    void Run();
    void Parse();
    void Frame();
    void Copy(const RasterRect &r, int buffer);
    bool Command(DWORD command, VC4OVL_REQUEST *req);

    Splash *m_splash;
    Scene *m_scene;
    DrawWorkers m_workers;
    int m_threads;
    CRITICAL_SECTION m_lock;                // for the next three, m_stats and the video only
    std::vector<Packet *> m_packets;
    size_t m_waiting;
    bool m_hello;
    UiPlaneStats m_stats;
    HANDLE m_thread, m_stop, m_data;
    DWORD m_threadId;
    HDC m_hdc;
    VC4OVL_INFO m_info;
    BYTE *m_buffers[2];                     // NULL: no plane
    DWORD m_pitch;
    std::vector<unsigned int> m_pixels;
    RasterFrame m_frame;
    RasterRect m_before;
    int m_next;
    bool m_first, m_shown;
    volatile bool m_wanted;
    int m_videoWidth, m_videoHeight;
    RasterRect m_videoArea, m_videoSource;
    const char *m_error;
};

#endif
