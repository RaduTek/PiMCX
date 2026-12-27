/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// remote.cpp - buttons of a Media Center remote, see remote.h
//
#include <stddef.h>
#include "remote.h"

#define CTRL    0x1D
#define SHIFT   0x2A
#define ALT     0x38
#define WIN     0x15B

// Driver keys: docs\cir.md of CEonPi
static const RemoteButton s_buttons[] = {
    { "0",                    0x00, '0',  false, { 0x0B } },
    { "1",                    0x01, '1',  false, { 0x02 } },
    { "2",                    0x02, '2',  false, { 0x03 } },
    { "3",                    0x03, '3',  false, { 0x04 } },
    { "4",                    0x04, '4',  false, { 0x05 } },
    { "5",                    0x05, '5',  false, { 0x06 } },
    { "6",                    0x06, '6',  false, { 0x07 } },
    { "7",                    0x07, '7',  false, { 0x08 } },
    { "8",                    0x08, '8',  false, { 0x09 } },
    { "9",                    0x09, '9',  false, { 0x0A } },
    { "Clear",                0x0A, 0x1B, false, { 0x01 } },
    { "Enter",                0x0B, 0x0D, false, { 0x1C } },
    { "Power",                REMOTE_POWER, 0, false, { 0x15E } },
    { "Start (green button)", 0x0D, 0x5B, false, { WIN, ALT, 0x1C } },
    { "Mute",                 0x0E, 0xAD, false, { 0 } },
    { "More info",            0x0F, 0x5D, false, { CTRL, 0x20 } },
    { "Volume up",            0x10, 0xAF, true,  { 0 } },
    { "Volume down",          0x11, 0xAE, true,  { 0 } },
    { "Page up",              0x12, 0x21, true,  { 0x149 } },
    { "Page down",            0x13, 0x22, true,  { 0x151 } },
    { "Fast forward",         0x14, 0x7D, false, { CTRL, SHIFT, 0x21 } },
    { "Rewind",               0x15, 0x7C, false, { CTRL, SHIFT, 0x30 } },
    { "Play",                 0x16, 0xB3, false, { CTRL, SHIFT, 0x19 } },
    { "Record",               0x17, 0x7E, false, { CTRL, 0x13 } },
    { "Pause",                0x18, 0xB3, false, { CTRL, 0x19 } },
    { "Stop",                 0x19, 0xB2, false, { CTRL, SHIFT, 0x1F } },
    { "Skip",                 0x1A, 0xB0, false, { 0x119 } },
    { "Replay",               0x1B, 0xB1, false, { 0x110 } },
    // Media Center's table has characters for these two; these are the keys of a US keyboard
    { "#",                    0x1C, 0,    false, { SHIFT, 0x04 } },
    { "*",                    0x1D, 0x6A, false, { SHIFT, 0x09 } },
    { "Up",                   0x1E, 0x26, true,  { 0x148 } },
    { "Down",                 0x1F, 0x28, true,  { 0x150 } },
    { "Left",                 0x20, 0x25, true,  { 0x14B } },
    { "Right",                0x21, 0x27, true,  { 0x14D } },
    { "OK",                   0x22, 0x0D, false, { 0x1C } },
    { "Back",                 0x23, 0x08, false, { 0x0E } },
    { "DVD menu",             0x24, 0x81, false, { CTRL, SHIFT, 0x32 } },
    { "Live TV",              0x25, 0x80, false, { CTRL, 0x14 } },
    { "Guide",                0x26, 0x7F, false, { CTRL, 0x22 } },
    { "Zoom",                 0x27, 0xFB, false, { CTRL, SHIFT, 0x2C } },
    { "TV",                   0x46, 0,    false, { CTRL, SHIFT, 0x14 } },
    { "Music",                0x47, 0,    false, { CTRL, 0x32 } },
    { "Recorded TV",          0x48, 0x82, false, { CTRL, 0x18 } },
    { "Pictures",             0x49, 0,    false, { CTRL, 0x17 } },
    { "Videos",               0x4A, 0,    false, { CTRL, 0x12 } },
    { "Radio",                0x50, 0,    false, { CTRL, 0x1E } },
    { "Teletext",             0x5A, 0x83, false, { CTRL, ALT, 0x14 } },
    { "Red",                  0x5B, 0x84, false, { CTRL, ALT, 0x13 } },
    { "Green",                0x5C, 0x85, false, { CTRL, ALT, 0x22 } },
    { "Yellow",               0x5D, 0x86, false, { CTRL, ALT, 0x15 } },
    { "Blue",                 0x5E, 0x87, false, { CTRL, ALT, 0x30 } },
    // One button for both. Play until there is a player (M6).
    { "Play/Pause",           0x6E, 0xB3, false, { CTRL, SHIFT, 0x19 } }
};

#define BUTTONS     ((int)(sizeof(s_buttons) / sizeof(s_buttons[0])))

const RemoteButton *RemoteAt(int index)
{
    return index >= 0 && index < BUTTONS ? &s_buttons[index] : NULL;
}

const RemoteButton *RemoteFindCommand(unsigned long command)
{
    int i;

    for (i = 0; i < BUTTONS; i++) if (s_buttons[i].command == command) return &s_buttons[i];
    return NULL;
}

const RemoteButton *RemoteFindKey(unsigned long key)
{
    switch (key) {
    case 0x5B:                                      // left and right Windows key
    case 0x5C:  return RemoteFindCommand(0x0D);
    case 0x5F:  return RemoteFindCommand(REMOTE_POWER);     // sleep key
    case 0x5D:  return RemoteFindCommand(0x0F);     // menu key
    case 0x7C:  return RemoteFindCommand(0x15);     // F13 and F14, as cir.dll sends rewind and fast forward
    case 0x7D:  return RemoteFindCommand(0x14);
    case 0xB0:  return RemoteFindCommand(0x1A);     // media keys: next, previous, stop, play/pause
    case 0xB1:  return RemoteFindCommand(0x1B);
    case 0xB2:  return RemoteFindCommand(0x19);
    case 0xB3:  return RemoteFindCommand(0x6E);
    }
    return NULL;
}
