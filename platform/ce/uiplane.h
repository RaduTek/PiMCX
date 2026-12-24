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
    DWORD parseMs, longestWaitMs;           // for received data
    // Now
    size_t items, objects, dataBytes, waitingBytes;
    unsigned long messages;
    bool connected;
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
    void Show(bool visible) { m_wanted = visible; }
    bool Visible() const { return m_wanted; }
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
    CRITICAL_SECTION m_lock;                // for the next three and m_stats only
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
    const char *m_error;
};

#endif
