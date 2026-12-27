/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// gpumemory.h - the memory of the VideoCore that is not in use
//
// OpenGL ES, the video decoder and the display share what gpu_mem in config.txt gives them.
//
#ifndef PIMCX_GPUMEMORY_H
#define PIMCX_GPUMEMORY_H

#include <windows.h>

// In MB; -1: not known. Asks the firmware, about 1 ms. Gives up for good when it does not answer.
int GpuMemoryFree(void);

#endif
