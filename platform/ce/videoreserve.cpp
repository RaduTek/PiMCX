/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// videoreserve.cpp - see videoreserve.h
//
// The blocks come from vchiq.dll, as the decoder's do.
//
#include "videoreserve.h"
#include <windows.h>
#include <winioctl.h>
#include "../../bsp/include/vchiqapi.h"

#define ENOUGH_BYTES        (256 * 1024 * 1024)
#define TRIES               5               // the VideoCore lets go of the decoder's blocks a little later
#define TRY_MS              50

// What CEonPi's vcvdec.dll asks for with a 1080p video (vcdecoder.cpp)
#define OUTPUT_BUFFERS      11
#define OUTPUT_BYTES        (1920 * 1088 * 3 / 2)
#define INPUT_BUFFERS       10
#define INPUT_BYTES         (768 * 1024)
#define BLOCKS              (OUTPUT_BUFFERS + INPUT_BUFFERS)

static HANDLE s_device = INVALID_HANDLE_VALUE;
static DWORD s_blocks[BLOCKS];              // 0: not there

int VideoReserveSize(void) { return BLOCKS; }

int VideoReserveTake(void)
{
    MEMORYSTATUS memory;
    VCHIQ_MEM_INFO info;
    DWORD size, cb;
    int i, tries = 0, count = 0;

    if (s_device == INVALID_HANDLE_VALUE) {
        memory.dwLength = sizeof(memory);
        GlobalMemoryStatus(&memory);
        if (memory.dwTotalPhys >= ENOUGH_BYTES) return 0;
        s_device = CreateFile(VCHIQ_DEVICE_NAME, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
            OPEN_EXISTING, 0, NULL);
        if (s_device == INVALID_HANDLE_VALUE) return 0;
    }
    for (i = 0; i < BLOCKS; i++) {
        size = i < OUTPUT_BUFFERS ? OUTPUT_BYTES : INPUT_BYTES;
        while (s_blocks[i] == 0) {
            if (DeviceIoControl(s_device, IOCTL_VCHIQ_MEM_ALLOC, &size, sizeof(size), &info, sizeof(info), &cb, NULL)) s_blocks[i] = info.dwId;
            else if (++tries < TRIES) Sleep(TRY_MS);
            else break;
        }
        if (s_blocks[i] != 0) count++;
    }
    return count;
}

void VideoReserveGive(void)
{
    DWORD cb;
    int i;

    for (i = 0; i < BLOCKS; i++) {
        if (s_blocks[i] != 0) DeviceIoControl(s_device, IOCTL_VCHIQ_MEM_FREE, &s_blocks[i], sizeof(s_blocks[i]), NULL, 0, &cb, NULL);
        s_blocks[i] = 0;
    }
}
