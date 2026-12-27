/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// uiplane.h - follows the scene data and draws it above the video, all in one
// thread of its own, so that the session never waits for a frame
//
// With OpenGL ES (glrender) if there is a window for it, up to 60 frames a second,
// or in software on vc4disp's ARGB UI plane, up to 30.
//
#ifndef PIMCX_UIPLANE_H
#define PIMCX_UIPLANE_H

#include <windows.h>
#include <string>
#include <vector>
#include "../../bsp/include/vc4ovl.h"
#include "../../core/scene.h"
#include "glrender.h"

struct UiPlaneStats
{
    DWORD frames;                           // that had changes
    double drawMs, copyMs, flipMs;          // sums
    double worstMs;                         // of one frame; with OpenGL ES without the flip, which waits for the display
    unsigned long over16, over33;           // frames that took longer, in milliseconds
    // While something moves: between the starts of frames that follow each other
    unsigned long intervals;
    double intervalMs;
    GlStats gl;
    // With SetCompare: OpenGL ES against software
    unsigned long compared;
    double difference, worstDifference;     // per colour and pixel, 0..255: sum of the averages, worst average
    double farPixels;                       // worst share of pixels that differ by more than 32
    unsigned long notDrawn;                 // in all
    DWORD parseMs, longestWaitMs;           // for received data
    // Now
    size_t items, objects, dataBytes, imageBytes, waitingBytes;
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
    // Before Start. The window, for OpenGL ES, has to cover the screen; NULL: software
    void SetWindow(HWND window) { m_window = window; }
    // Draws in software, too, every so many milliseconds, and compares; 0: does not. Slow.
    void SetCompare(DWORD every) { m_compare = every; }
    bool OpenGl() const { return m_gl; }                // after Start
    const char *GlError() const { return m_glError; }   // why not
    // The most different pictures that SetCompare has found; false: none
    bool SaveCompared(const WCHAR *gl, const WCHAR *software);

    // From Start to Stop splash and scene belong to the thread, which also calls
    // their hosts. display: false only follows the data. The thread runs even if
    // the plane cannot be created; Error() tells why.
    bool Start(Splash *splash, Scene *scene, int width, int height, bool display);
    void Stop(bool keepData = false);               // keepData: for another Start with the same scene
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
    bool StartThread(HANDLE ready);
    bool CreatePlane(int width, int height);
    void Run();
    void Compare();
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
    bool m_behind;                          // the thread goes before the network
    bool m_hello;
    UiPlaneStats m_stats;
    HANDLE m_thread, m_stop, m_data, m_ready;   // m_ready: OpenGL ES works, or not
    HWND m_window;
    bool m_gl;
    GlRender m_render;                      // belongs to the thread
    const char *m_glError;
    DWORD m_compare, m_compared;
    std::vector<unsigned int> m_worstGl, m_worstSoftware;
    double m_worstAverage;
    double m_lastStart;                     // 0: the frame before had no changes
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
