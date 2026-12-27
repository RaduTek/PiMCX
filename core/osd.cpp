/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// osd.cpp - see osd.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include <math.h>
#include <stdio.h>
#include "osd.h"
#include "uiart.h"

#define FADE_MS         300
// Measured in Media Center's window: its volume, below the clock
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
#define NOTICE_X        (SCREEN_WIDTH - PANEL_X - PANEL_WIDTH)      // as far from the side
#define NOTICE_WIDTH    370
#define NOTICE_SIZE     28                  // of a line

static float Alpha(unsigned long age, unsigned long time)
{
    return age > time - FADE_MS ? (float)(time - age) / FADE_MS : 1;
}

static void Put(std::vector<RasterItem> *items, const RasterRect &screen, RasterImage *image, float x, float y, float w, float h, float alpha)
{
    RasterItem item;

    if (w <= 0) return;
    item.SetImage(image);
    item.x = x;
    item.y = y;
    item.width = w;
    item.height = h;
    item.srcWidth = (float)image->width;
    item.srcHeight = (float)image->height;
    item.alpha = alpha;
    item.Prepare(screen);
    items->push_back(item);
}

static void Free(RasterImage *image) { if (image != NULL) image->Release(); }

//------------------------------------------------------------------------------

VolumePanel::VolumePanel(UiText *text)
    : m_text(text), m_panel(NULL), m_fill(NULL), m_muted(NULL), m_number(NULL), m_level(-1), m_size(0)
{
}

VolumePanel::~VolumePanel()
{
    Free(m_panel);
    Free(m_fill);
    Free(m_muted);
    Free(m_number);
}

void VolumePanel::Add(std::vector<RasterItem> *items, int width, int height, int level, bool muted, unsigned long age)
{
    float sx = (float)width / SCREEN_WIDTH, sy = (float)height / SCREEN_HEIGHT, x = PANEL_X * sx, y = PANEL_Y * sy, alpha, middle;
    int size = (int)(NUMBER_SIZE * sy + 0.5f);
    RasterRect screen(0, 0, width, height);
    char number[16];

    if (age >= OSD_VOLUME_MS) return;
    alpha = Alpha(age, OSD_VOLUME_MS);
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
    Put(items, screen, m_panel, x, y, PANEL_WIDTH * sx, PANEL_HEIGHT * sy, alpha);
    Put(items, screen, m_fill, x + EDGE * sx, y + (PANEL_HEIGHT - EDGE - BAR_HEIGHT) * sy,
        (PANEL_WIDTH - 2 * EDGE) * sx * level / OSD_VOLUME_MAX, BAR_HEIGHT * sy, alpha);
    if (muted) Put(items, screen, m_muted, x + MUTED_X * sx, y + MUTED_Y * sy, MUTED_WIDTH * sx, MUTED_HEIGHT * sy, alpha);
    else if (m_number != NULL) {            // on whole pixels: sharp
        middle = y + (PANEL_HEIGHT - BAR_HEIGHT - 2) / 2.0f * sy;
        Put(items, screen, m_number, (float)floor(x + (PANEL_WIDTH * sx - m_number->width) / 2 + 0.5f),
            (float)floor(middle - m_number->height / 2.0f + 0.5f), (float)m_number->width, (float)m_number->height, alpha);
    }
}

//------------------------------------------------------------------------------

NoticePanel::NoticePanel(UiText *text, const char *first, const char *second)
    : m_text(text), m_panel(NULL), m_size(0)
{
    m_words[0] = first;
    m_words[1] = second;
    m_lines[0] = m_lines[1] = NULL;
}

NoticePanel::~NoticePanel()
{
    Free(m_panel);
    Free(m_lines[0]);
    Free(m_lines[1]);
}

void NoticePanel::Add(std::vector<RasterItem> *items, int width, int height, unsigned long age)
{
    float sx = (float)width / SCREEN_WIDTH, sy = (float)height / SCREEN_HEIGHT, x = NOTICE_X * sx, y = PANEL_Y * sy, alpha;
    RasterRect screen(0, 0, width, height);
    int size = (int)(NOTICE_SIZE * sy + 0.5f), i;

    if (age >= OSD_NOTICE_MS) return;
    alpha = Alpha(age, OSD_NOTICE_MS);
    if (m_panel == NULL) m_panel = UiArtMake(UIART_NOTICE);
    for (i = 0; i < 2 && size != m_size; i++) {
        Free(m_lines[i]);
        m_lines[i] = m_text->Render(m_words[i], size, false, width);
    }
    m_size = size;
    Put(items, screen, m_panel, x, y, NOTICE_WIDTH * sx, PANEL_HEIGHT * sy, alpha);
    for (i = 0; i < 2; i++) {               // on whole pixels: sharp
        if (m_lines[i] == NULL) continue;
        Put(items, screen, m_lines[i], (float)floor(x + (NOTICE_WIDTH * sx - m_lines[i]->width) / 2 + 0.5f),
            (float)floor(y + (PANEL_HEIGHT / 2 - 1) * sy + (i - 1) * size + 0.5f), (float)m_lines[i]->width, (float)m_lines[i]->height, alpha);
    }
}
