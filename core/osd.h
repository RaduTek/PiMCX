/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// osd.h - panels that are shown for a moment above whatever is on the screen, as Media Center's
// volume: glass around a blue area
//
// They belong to the thread that draws their items. age: milliseconds since they were shown;
// nothing is added when their time is over.
//
#ifndef PIMCX_OSD_H
#define PIMCX_OSD_H

#include "raster.h"
#include "ui.h"

#define OSD_VOLUME_MAX  20
#define OSD_VOLUME_MS   2200                // with the time to fade out
#define OSD_NOTICE_MS   4000

// At the top right
class VolumePanel
{
public:
    explicit VolumePanel(UiText *text);
    ~VolumePanel();
    // level: 0 to OSD_VOLUME_MAX
    void Add(std::vector<RasterItem> *items, int width, int height, int level, bool muted, unsigned long age);

private:
    VolumePanel(const VolumePanel &);
    void operator=(const VolumePanel &);

    UiText *m_text;
    RasterImage *m_panel, *m_fill, *m_muted, *m_number;
    int m_level, m_size;                    // of m_number
};

// At the top left: two lines of text
class NoticePanel
{
public:
    NoticePanel(UiText *text, const char *first, const char *second);
    ~NoticePanel();
    void Add(std::vector<RasterItem> *items, int width, int height, unsigned long age);

private:
    NoticePanel(const NoticePanel &);
    void operator=(const NoticePanel &);

    UiText *m_text;
    const char *m_words[2];
    RasterImage *m_panel, *m_lines[2];
    int m_size;                             // of m_lines
};

#endif
