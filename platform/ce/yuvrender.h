/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// yuvrender.h - shows what a decoder in software makes (YV12) on vc4disp's video overlay
//
// It takes the place of CE's own renderer. That one lets the decoder write into a
// buffer that may still be on the screen, with the line length of the display driver.
//
#ifndef PIMCX_YUVRENDER_H
#define PIMCX_YUVRENDER_H

#include <windows.h>
#include <string>

struct IGraphBuilder;
class YuvFilter;

class YuvRenderer
{
public:
    YuvRenderer() : m_filter(NULL) {}
    ~YuvRenderer() { Release(); }
    // Replaces the renderer that gets YV12 in a stopped graph. False: there is none, or it
    // had to stay; log then says why, or is empty.
    bool Replace(IGraphBuilder *graph, std::string *log);
    void Release();                         // after the graph; the video goes
    bool Active() const { return m_filter != NULL; }
    long Width() const;
    long Height() const;
    bool Place(const RECT &source, const RECT &area);   // pixels of the video, of the screen
    unsigned long Shown() const;            // frames

private:
    YuvFilter *m_filter;
};

#endif
