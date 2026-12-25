/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// dslr.cpp - Device Services Lightweight Remoting messages, see dslr.h
//
#include <string.h>
#include "dslr.h"

#define TAG_HEADER          6       // payload size (4), child count (2)
#define REQUEST_PAYLOAD     16      // call, request, service, function
#define RESPONSE_PAYLOAD    8       // call, request
#define CREATESERVICE_ARGS  36      // class ID, service ID, service handle
#define DELETESERVICE_ARGS  4       // service handle

static unsigned long Get16(const unsigned char *p)
{
    return ((unsigned long)p[0] << 8) | p[1];
}

static unsigned long Get32(const unsigned char *p)
{
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
        ((unsigned long)p[2] << 8) | p[3];
}

static unsigned char *Put16(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
    return p + 2;
}

static unsigned char *Put32(unsigned char *p, unsigned long v)
{
    return Put16(Put16(p, v >> 16), v);
}

static void GetGuid(const unsigned char *p, DslrGuid *g)
{
    g->data1 = Get32(p);
    g->data2 = (unsigned short)Get16(p + 4);
    g->data3 = (unsigned short)Get16(p + 6);
    memcpy(g->data4, p + 8, 8);
}

size_t DslrParse(const unsigned char *data, size_t size, DslrMessage *msg)
{
    unsigned long payload, children, childSize;
    size_t pos;

    memset(msg, 0, sizeof(*msg));
    if (size < TAG_HEADER + RESPONSE_PAYLOAD) return 0;

    payload = Get32(data);
    children = Get16(data + 4);
    msg->call = Get32(data + 6);
    msg->requestHandle = Get32(data + 10);

    if (msg->call == DSLR_REQUEST || msg->call == DSLR_ONEWAY) {
        if (payload != REQUEST_PAYLOAD || size < TAG_HEADER + REQUEST_PAYLOAD) return 0;
        msg->serviceHandle = Get32(data + 14);
        msg->functionHandle = Get32(data + 18);
    } else if (msg->call == DSLR_RESPONSE) {
        if (payload != RESPONSE_PAYLOAD) return 0;
    } else {
        return 0;
    }

    pos = TAG_HEADER + payload;
    if (children == 0) return pos;
    if (children != 1 || size - pos < TAG_HEADER) return 0;

    childSize = Get32(data + pos);
    if (Get16(data + pos + 4) != 0) return 0;   // arguments have no children
    pos += TAG_HEADER;
    if (childSize > size - pos) return 0;

    msg->args = data + pos;
    msg->argsSize = childSize;
    return pos + childSize;
}

bool DslrIsCreateService(const DslrMessage *msg, DslrGuid *classId, DslrGuid *serviceId,
    unsigned long *serviceHandle)
{
    if (msg->call != DSLR_REQUEST || msg->serviceHandle != 0) return false;
    if (msg->argsSize != CREATESERVICE_ARGS) return false;
    GetGuid(msg->args, classId);
    GetGuid(msg->args + 16, serviceId);
    *serviceHandle = Get32(msg->args + 32);
    return true;
}

bool DslrIsDeleteService(const DslrMessage *msg, unsigned long *serviceHandle)
{
    if (msg->call != DSLR_REQUEST || msg->serviceHandle != 0) return false;
    if (msg->argsSize != DELETESERVICE_ARGS) return false;
    *serviceHandle = Get32(msg->args);
    return true;
}

size_t DslrBuildReply(unsigned long requestHandle, unsigned long result,
    const unsigned char *params, size_t paramsSize, unsigned char *out, size_t outSize)
{
    unsigned char *p = out;

    if (outSize < DSLR_RESULT_SIZE || paramsSize > outSize - DSLR_RESULT_SIZE) return 0;
    p = Put32(p, RESPONSE_PAYLOAD);
    p = Put16(p, 1);
    p = Put32(p, DSLR_RESPONSE);
    p = Put32(p, requestHandle);
    p = Put32(p, 4 + (unsigned long)paramsSize);
    p = Put16(p, 0);
    p = Put32(p, result);
    if (paramsSize != 0) memcpy(p, params, paramsSize);
    return DSLR_RESULT_SIZE + paramsSize;
}

size_t DslrBuildRequest(unsigned long requestHandle, unsigned long serviceHandle, unsigned long functionHandle,
    const unsigned char *args, size_t argsSize, unsigned char *out, size_t outSize)
{
    unsigned char *p = out;

    if (outSize < DSLR_REQUEST_SIZE || argsSize > outSize - DSLR_REQUEST_SIZE) return 0;
    p = Put32(p, REQUEST_PAYLOAD);
    p = Put16(p, 1);
    p = Put32(p, DSLR_REQUEST);
    p = Put32(p, requestHandle);
    p = Put32(p, serviceHandle);
    p = Put32(p, functionHandle);
    p = Put32(p, (unsigned long)argsSize);
    p = Put16(p, 0);
    if (argsSize != 0) memcpy(p, args, argsSize);
    return DSLR_REQUEST_SIZE + argsSize;
}

size_t DslrBuildResult(unsigned long requestHandle, unsigned long result,
    unsigned char *out, size_t outSize)
{
    return DslrBuildReply(requestHandle, result, NULL, 0, out, outSize);
}

void DslrPut32(unsigned char *p, unsigned long v)
{
    Put32(p, v);
}

bool DslrGetPropertyName(const DslrMessage *msg, char *name, size_t nameSize)
{
    unsigned long n;

    if (msg->argsSize < 4) return false;
    n = Get32(msg->args);
    if (n > msg->argsSize - 4 || n >= nameSize) return false;
    memcpy(name, msg->args + 4, n);
    name[n] = 0;
    return true;
}
