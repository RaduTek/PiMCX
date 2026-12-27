/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// gpumemory.cpp - see gpumemory.h
//
// The question goes to the firmware's general command service, as in CEonPi's gltest. The
// driver's functions are called with DeviceIoControl, so the program starts without it, too.
//
#include "gpumemory.h"
#include <winioctl.h>
#include <stdlib.h>
#include <string.h>
#include "../../bsp/include/vchiqapi.h"

#define TIMEOUT_MS  500

int GpuMemoryFree(void)
{
    static const char s_command[] = "get_mem reloc";
    static volatile LONG s_dead;
    DWORD message[(sizeof(VCHIQ_MSG_SEND_HDR) + sizeof(s_command) + 3) / 4], service = 0, cb = 0;
    VCHIQ_MSG_SEND_HDR *header = (VCHIQ_MSG_SEND_HDR *)message;
    VCHIQ_SERVICE_OPEN_IN open;
    VCHIQ_MSG_RECV_IN in;
    char reply[256], *value;                    // a result code, then "reloc=12M"
    int megabytes = -1;
    HANDLE device;

    if (s_dead) return -1;
    device = CreateFile(L"VCQ1:", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (device == INVALID_HANDLE_VALUE) return -1;
    open.dwFourCC = VCHIQ_FOURCC('G', 'C', 'M', 'D');
    open.wVersion = open.wVersionMin = 1;
    if (DeviceIoControl(device, IOCTL_VCHIQ_SERVICE_OPEN, &open, sizeof(open), &service, sizeof(service), &cb, NULL)) {
        header->hService = service;
        header->cbData = sizeof(s_command);
        memcpy(header + 1, s_command, sizeof(s_command));
        in.hService = service;
        in.dwTimeoutMs = TIMEOUT_MS;
        if (DeviceIoControl(device, IOCTL_VCHIQ_MSG_SEND, message, sizeof(*header) + sizeof(s_command), NULL, 0, &cb, NULL) &&
            DeviceIoControl(device, IOCTL_VCHIQ_MSG_RECV, &in, sizeof(in), reply, sizeof(reply) - 1, &cb, NULL) && cb > 4) {
            reply[cb < sizeof(reply) ? cb : sizeof(reply) - 1] = 0;
            value = strchr(reply + 4, '=');
            if (value != NULL) megabytes = atoi(value + 1);
        } else s_dead = 1;
        DeviceIoControl(device, IOCTL_VCHIQ_SERVICE_CLOSE, &service, sizeof(service), NULL, 0, &cb, NULL);
    }
    CloseHandle(device);
    return megabytes;
}
