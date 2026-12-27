/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// volumebar.h - shows the volume for a moment, above whatever is on the screen, as Media Center does
//
#ifndef PIMCX_VOLUMEBAR_H
#define PIMCX_VOLUMEBAR_H

#include "raster.h"
#include "ui.h"

#define VOLUMEBAR_MAX   20
#define VOLUMEBAR_MS    2200                // after the last change, with the time to fade out

// Belongs to the thread that draws its items
class VolumeBar
{
public:
    explicit VolumeBar(UiText *text);
    ~VolumeBar();
    // level: 0 to VOLUMEBAR_MAX; age: milliseconds since it was changed. Adds nothing when the time is over.
    void Add(std::vector<RasterItem> *items, int width, int height, int level, bool muted, unsigned long age);

private:
    VolumeBar(const VolumeBar &);
    void operator=(const VolumeBar &);
    void Put(std::vector<RasterItem> *items, RasterImage *image, float x, float y, float w, float h, float alpha);

    UiText *m_text;
    RasterImage *m_panel, *m_fill, *m_muted, *m_number;
    int m_level, m_size;                    // of m_number
    RasterRect m_screen;
};

#endif
