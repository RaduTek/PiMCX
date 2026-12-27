/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// volumebar.cpp - see volumebar.h
//
#define _CRT_SECURE_NO_DEPRECATE
#include <math.h>
#include <stdio.h>
#include "volumebar.h"
#include "uiart.h"

#define FADE_MS         300
// Measured in Media Center's window: its panel, below the clock
#define SCREEN_WIDTH    1366
#define SCREEN_HEIGHT   768
#define PANEL_X         1158
#define PANEL_Y         58
#define PANEL_WIDTH     150
#define PANEL_HEIGHT    80
#define EDGE            5
#define BAR_HEIGHT      10                  // at the bottom, inside of the edge
#define NUMBER_SIZE     46
#define MUTED_X         63                  // in the panel
#define MUTED_Y         17
#define MUTED_WIDTH     32
#define MUTED_HEIGHT    28

VolumeBar::VolumeBar(UiText *text)
    : m_text(text), m_panel(NULL), m_fill(NULL), m_muted(NULL), m_number(NULL), m_level(-1), m_size(0)
{
}

VolumeBar::~VolumeBar()
{
    if (m_panel != NULL) m_panel->Release();
    if (m_fill != NULL) m_fill->Release();
    if (m_muted != NULL) m_muted->Release();
    if (m_number != NULL) m_number->Release();
}

void VolumeBar::Put(std::vector<RasterItem> *items, RasterImage *image, float x, float y, float w, float h, float alpha)
{
    RasterItem item;

    if (w <= 0) return;
    item.SetImage(image);
    item.x = x;
    item.y = y;
    item.width = w;
    item.height = h;
    if (image != NULL) {
        item.srcWidth = (float)image->width;
        item.srcHeight = (float)image->height;
    }
    item.alpha = alpha;
    item.Prepare(m_screen);
    items->push_back(item);
}

void VolumeBar::Add(std::vector<RasterItem> *items, int width, int height, int level, bool muted, unsigned long age)
{
    float sx = (float)width / SCREEN_WIDTH, sy = (float)height / SCREEN_HEIGHT, x = PANEL_X * sx, y = PANEL_Y * sy, alpha, middle;
    int size = (int)(NUMBER_SIZE * sy + 0.5f);
    char number[16];

    if (age >= VOLUMEBAR_MS) return;
    alpha = age > VOLUMEBAR_MS - FADE_MS ? (float)(VOLUMEBAR_MS - age) / FADE_MS : 1;
    if (m_panel == NULL) {
        m_panel = UiArtMake(UIART_VOLUME);
        m_fill = UiArtMake(UIART_VOLUME_LEVEL);
        m_muted = UiArtMake(UIART_MUTED);
    }
    if (level != m_level || size != m_size) {
        if (m_number != NULL) m_number->Release();
        sprintf(number, "%d", level);
        m_number = m_text->Render(number, size, false, width);
        m_level = level;
        m_size = size;
    }
    m_screen = RasterRect(0, 0, width, height);
    Put(items, m_panel, x, y, PANEL_WIDTH * sx, PANEL_HEIGHT * sy, alpha);
    Put(items, m_fill, x + EDGE * sx, y + (PANEL_HEIGHT - EDGE - BAR_HEIGHT) * sy,
        (PANEL_WIDTH - 2 * EDGE) * sx * level / VOLUMEBAR_MAX, BAR_HEIGHT * sy, alpha);
    if (muted) Put(items, m_muted, x + MUTED_X * sx, y + MUTED_Y * sy, MUTED_WIDTH * sx, MUTED_HEIGHT * sy, alpha);
    else if (m_number != NULL) {            // on whole pixels: sharp
        middle = y + (PANEL_HEIGHT - BAR_HEIGHT - 2) / 2.0f * sy;
        Put(items, m_number, (float)floor(x + (PANEL_WIDTH * sx - m_number->width) / 2 + 0.5f),
            (float)floor(middle - m_number->height / 2.0f + 0.5f), (float)m_number->width, (float)m_number->height, alpha);
    }
}
