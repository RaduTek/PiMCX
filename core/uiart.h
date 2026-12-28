/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// uiart.h - the artwork of the setup screens, computed at the start: no image files
//
// Made after the look of Media Center's settings, but not from its files.
//
#ifndef PIMCX_UIART_H
#define PIMCX_UIART_H

#include "raster.h"

#define UIART_GLEAM_HEAD    30  // the round end of UIART_GLEAM; the rest can be stretched

enum UiArtId
{
    UIART_BACKGROUND,           // opaque, to be stretched to the screen
    UIART_FOCUS,                // glass behind the focused element, see UIART_CORNER
    UIART_BUTTON,               // outline of a button without the focus
    UIART_PANEL,                // of a dialog, see UIART_PANEL_CORNER
    UIART_CHECKBOX,
    UIART_CHECKBOX_FOCUS,
    UIART_CHECK,                // the mark in the box
    UIART_RADIO,
    UIART_RADIO_FOCUS,
    UIART_BULLET,
    UIART_BUSY,                 // ring
    UIART_BUSY_ARC,             // turns on it
    UIART_GLEAM,                // drop of light that crosses what was chosen, its tip at the left
    UIART_TAB_GLOW,             // behind the tabs, ends at a sharp line at the bottom
    UIART_LOGO,
    UIART_GLOW,                 // soft light behind a wizard's text
    UIART_BIG_ARROW,            // large pale symbols beside the text
    UIART_BIG_CHECK,
    UIART_BIG_WARNING,
    UIART_START,                // opaque: background of the start screen
    UIART_BIG_LOGO,             // for it, to be shown at half the size
    UIART_VOLUME,               // for osd, all four twice as large as shown: the panel
    UIART_VOLUME_LEVEL,         // what is filled of its bar
    UIART_MUTED,
    UIART_NOTICE,               // a wide panel without the bar
    UIART_COUNT
};

#define UIART_CORNER        10  // the outer pixels of FOCUS and BUTTON keep their size,
#define UIART_PANEL_CORNER  28  // the ones of PANEL, with the glow along its edges
#define UIART_MARK          40  // size of check boxes, radio buttons and their marks

// The caller releases it. scale: the ones with sharp edges have so many times the pixels
RasterImage *UiArtMake(UiArtId id, float scale = 1);
// UIART_GLEAM inside of a radio button (round) or check box, UIART_MARK * scale pixels large. at: left end of
// the drop, length: of it, both from the edge of the light; tint: 0..1 for all of the shape.
RasterImage *UiArtMarkGleam(bool round, float at, float length, float tint, float scale = 1);

#endif
