/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// dslr.h - Device Services Lightweight Remoting messages ([MS-DSLR])
//
// The control channels (McxSess, devcaps, avctrl) carry DSLR messages: a
// dispatcher tag (request, one-way event or response) followed by one child
// tag with the function's arguments or result. All numbers are big-endian.
//
#ifndef PIMCX_DSLR_H
#define PIMCX_DSLR_H

#include <stddef.h>

enum DslrCall {
    DSLR_REQUEST  = 1,          // two-way: the sender waits for a response
    DSLR_RESPONSE = 2,
    DSLR_ONEWAY   = 3
};

// Results. DSLR errors use facility 0x8817.
#define DSLR_S_OK               0x00000000u
#define DSLR_S_FALSE            0x00000001u
#define DSLR_E_INVALIDFUNCTION  0x88170104u

struct DslrGuid {
    unsigned long  data1;
    unsigned short data2;
    unsigned short data3;
    unsigned char  data4[8];
};

struct DslrMessage {
    unsigned long call;             // DslrCall
    unsigned long requestHandle;
    unsigned long serviceHandle;    // not in responses; 0 = the dispenser
    unsigned long functionHandle;   // not in responses
    const unsigned char *args;      // child payload (points into the input)
    size_t argsSize;
};

// Reads one message from the start of data. Returns the number of bytes it
// takes, or 0 if data does not hold a complete, well-formed message.
size_t DslrParse(const unsigned char *data, size_t size, DslrMessage *msg);

// The dispenser's two functions (service handle 0). They are told apart by
// their arguments and not by function number: the specification says
// CreateService is 1 and DeleteService 2, but SoftSled2 handles 0 and 1 from
// a real Media Center.
bool DslrIsCreateService(const DslrMessage *msg, DslrGuid *classId, DslrGuid *serviceId,
    unsigned long *serviceHandle);
bool DslrIsDeleteService(const DslrMessage *msg, unsigned long *serviceHandle);

// Writes a response that carries only a result code. Returns its size, or 0
// if it does not fit in outSize.
#define DSLR_RESULT_SIZE        24
size_t DslrBuildResult(unsigned long requestHandle, unsigned long result,
    unsigned char *out, size_t outSize);

// The same with output parameters (already in wire format) after the result
size_t DslrBuildReply(unsigned long requestHandle, unsigned long result,
    const unsigned char *params, size_t paramsSize, unsigned char *out, size_t outSize);

// Writes a call. The dispenser (service 0) of a real Media Center's side takes
// CreateService as function 0 and DeleteService as 1.
#define DSLR_REQUEST_SIZE       28
size_t DslrBuildRequest(unsigned long requestHandle, unsigned long serviceHandle, unsigned long functionHandle,
    const unsigned char *args, size_t argsSize, unsigned char *out, size_t outSize);

void DslrPut32(unsigned char *p, unsigned long v);

// Reads the property name that starts the arguments of the property bag's
// functions ([MS-DSPA]). Fails if it is malformed or longer than nameSize - 1.
bool DslrGetPropertyName(const DslrMessage *msg, char *name, size_t nameSize);

#endif
