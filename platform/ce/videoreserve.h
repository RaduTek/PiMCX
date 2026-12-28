/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// videoreserve.h - keeps memory for the video decoder on a board that has little
//
// The decoder's buffers have to be in one piece each, 3 MB for a 1080p picture. After some
// scrolling through pictures the free memory is in small pieces, and no video plays any more,
// even with 70 MB free. So the program takes such blocks when it starts, and gives them back
// just before a video is opened. vchiq.dll keeps them for the decoder (registry KeepMemory).
//
#ifndef PIMCX_VIDEORESERVE_H
#define PIMCX_VIDEORESERVE_H

// Takes what is missing; returns how many blocks of VideoReserveSize it has.
// Does nothing with 256 MB or more for Windows CE.
int VideoReserveTake(void);
void VideoReserveGive(void);
int VideoReserveSize(void);

#endif
