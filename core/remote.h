/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// remote.h - the buttons of a Media Center remote and what Media Center wants
// to get for them: keys, as scan codes
//
// The shortcuts are those of the table that Media Center sends at the start of
// a session (docs/protocol.md).
//
#ifndef PIMCX_REMOTE_H
#define PIMCX_REMOTE_H

#define REMOTE_MAX_KEYS     3
#define REMOTE_POWER        0x0C            // command of a button that is for this program, not for the PC

struct RemoteButton
{
    const char *name;
    unsigned char command;                      // RC6 code of the button
    unsigned char driverKey;                    // Windows virtual key that CEonPi's cir.dll sends for it, or 0
    bool repeats;                               // while it is held
    // Keys pressed together: PC scan codes (set 1), + 0x100 for extended keys;
    // 0 = no more. None at all: the button is left to Windows CE.
    unsigned short codes[REMOTE_MAX_KEYS];
};

const RemoteButton *RemoteAt(int index);                        // NULL behind the last
const RemoteButton *RemoteFindCommand(unsigned long command);   // NULL: unknown
// For keys of a keyboard that have the meaning of a button (Windows key, media
// keys), by virtual key. NULL: an ordinary key.
const RemoteButton *RemoteFindKey(unsigned long key);

#endif
