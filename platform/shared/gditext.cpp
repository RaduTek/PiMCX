/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// gditext.cpp - text from GDI, see gditext.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include <string.h>
#include "gditext.h"

#define FACE        L"Segoe UI"         // in the CE image, too (segoeui.ttf)
#define FORMAT      (DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX)
#define MARGIN      2                   // letters can reach out of their cells

GdiText::GdiText() : m_dc(CreateCompatibleDC(NULL))
{
}

GdiText::~GdiText()
{
    std::map<int, HFONT>::iterator f;

    if (m_dc != NULL) DeleteDC(m_dc);
    for (f = m_fonts.begin(); f != m_fonts.end(); ++f) DeleteObject(f->second);
}

HFONT GdiText::Font(int size, bool bold)
{
    HFONT &font = m_fonts[size * 2 + (bold ? 1 : 0)];
    LOGFONTW lf;

    if (font == NULL) {
        memset(&lf, 0, sizeof(lf));
        lf.lfHeight = size;                 // of the cell
        lf.lfWeight = bold ? FW_BOLD : FW_NORMAL;
        lf.lfQuality = ANTIALIASED_QUALITY; // grey: the colours of ClearType need a known background
        lf.lfCharSet = DEFAULT_CHARSET;
        wcscpy(lf.lfFaceName, FACE);
        font = CreateFontIndirectW(&lf);
    }
    return font;
}

RasterImage *GdiText::Render(const std::string &text, int size, bool bold, int width)
{
    std::vector<WCHAR> wide;
    BITMAPINFO info;
    HGDIOBJ oldFont, oldBitmap;
    HBITMAP bitmap;
    RasterImage *image = NULL;
    const unsigned int *in;
    void *bits = NULL;
    RECT rc;
    size_t i;
    int n;

    n = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), NULL, 0);
    if (n <= 0 || m_dc == NULL || width < 1) return NULL;
    wide.resize(n);
    MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), &wide[0], n);

    oldFont = SelectObject(m_dc, Font(size, bold));
    SetRect(&rc, 0, 0, width, 0);
    DrawTextW(m_dc, &wide[0], n, &rc, FORMAT | DT_CALCRECT);
    if (rc.right > width) rc.right = width;     // one long word
    if (rc.right > 0 && rc.bottom > 0) {
        memset(&info, 0, sizeof(info));
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = rc.right + MARGIN;
        info.bmiHeader.biHeight = -rc.bottom;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        bitmap = CreateDIBSection(m_dc, &info, DIB_RGB_COLORS, &bits, NULL, 0);
        if (bitmap != NULL) {
            oldBitmap = SelectObject(m_dc, bitmap);
            memset(bits, 0, (size_t)(rc.right + MARGIN) * rc.bottom * 4);
            SetTextColor(m_dc, RGB(255, 255, 255));
            SetBkMode(m_dc, TRANSPARENT);
            DrawTextW(m_dc, &wide[0], n, &rc, FORMAT | DT_NOCLIP);
#ifndef UNDER_CE                         // which has no such function
            GdiFlush();
#endif
            image = new RasterImage;
            image->width = rc.right + MARGIN;
            image->height = rc.bottom;
            image->opaque = false;
            image->pixels.resize((size_t)image->width * image->height);
            in = (const unsigned int *)bits;
            for (i = 0; i < image->pixels.size(); i++) image->pixels[i] = ((in[i] >> 8) & 255) * 0x01010101u;
            SelectObject(m_dc, oldBitmap);
            DeleteObject(bitmap);
        }
    }
    SelectObject(m_dc, oldFont);
    return image;
}
