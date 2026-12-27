/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// gditext.h - text for core/ui, rendered by GDI in memory; Windows and Windows CE
//
#ifndef PIMCX_GDITEXT_H
#define PIMCX_GDITEXT_H

#include <windows.h>
#include "../../core/ui.h"

class GdiText : public UiText
{
public:
    GdiText();
    ~GdiText();
    virtual RasterImage *Render(const std::string &text, int size, bool bold, int width);

private:
    GdiText(const GdiText &);
    void operator=(const GdiText &);
    HFONT Font(int size, bool bold);

    HDC m_dc;
    std::map<int, HFONT> m_fonts;
};

#endif
