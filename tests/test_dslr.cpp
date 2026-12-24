/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_dslr.cpp - tests for core\dslr.cpp; layouts from [MS-DSLR] 2.2 and 4.2
//
#include <stdio.h>
#include <string.h>
#include "../core/dslr.h"

static int s_failed;

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

// CreateService for the session service (class ID from [MS-DSMN]), sent
// with function number 0
static const unsigned char s_create[] = {
    0x00,0x00,0x00,0x10, 0x00,0x01,
    0x00,0x00,0x00,0x01, 0x12,0x34,0x56,0x78, 0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x24, 0x00,0x00,
    0xA3,0x0D,0xC6,0x0E, 0x1E,0x2C, 0x44,0xF2, 0xBF,0xD1,0x17,0xE5,0x1C,0x0C,0xDF,0x19,
    0x73,0xE8,0xF4,0x8C, 0x03,0x3C, 0x45,0x90, 0xA5,0x9F,0xFB,0x84,0x4E,0xB2,0x46,0x81,
    0x00,0x00,0x00,0x05
};

static const unsigned char s_result[] = {
    0x00,0x00,0x00,0x08, 0x00,0x01,
    0x00,0x00,0x00,0x02, 0x12,0x34,0x56,0x78,
    0x00,0x00,0x00,0x04, 0x00,0x00,
    0x88,0x17,0x01,0x04
};

static void TestCreateService(void)
{
    DslrMessage m;
    DslrGuid cls, svc;
    unsigned long handle = 0;
    unsigned char buf[sizeof(s_create) + 2];

    CHECK(DslrParse(s_create, sizeof(s_create), &m) == sizeof(s_create));
    CHECK(m.call == DSLR_REQUEST);
    CHECK(m.requestHandle == 0x12345678);
    CHECK(DslrIsCreateService(&m, &cls, &svc, &handle));
    CHECK(cls.data1 == 0xA30DC60E && cls.data2 == 0x1E2C && cls.data3 == 0x44F2);
    CHECK(cls.data4[0] == 0xBF && cls.data4[7] == 0x19);
    CHECK(svc.data1 == 0x73E8F48C && svc.data4[7] == 0x81);
    CHECK(handle == 5);
    CHECK(!DslrIsDeleteService(&m, &handle));

    // The numbering in the specification is accepted too
    memcpy(buf, s_create, sizeof(s_create));
    buf[21] = 1;
    CHECK(DslrParse(buf, sizeof(s_create), &m) == sizeof(s_create));
    CHECK(DslrIsCreateService(&m, &cls, &svc, &handle));

    // Not the dispenser: an ordinary call
    buf[17] = 5;
    CHECK(DslrParse(buf, sizeof(s_create), &m) == sizeof(s_create));
    CHECK(!DslrIsCreateService(&m, &cls, &svc, &handle));

    // Trailing bytes belong to the next message
    memcpy(buf, s_create, sizeof(s_create));
    buf[sizeof(s_create)] = buf[sizeof(s_create) + 1] = 0;
    CHECK(DslrParse(buf, sizeof(buf), &m) == sizeof(s_create));
}

static void TestBadInput(void)
{
    DslrMessage m;
    unsigned char buf[sizeof(s_create)];
    size_t n;

    for (n = 0; n < sizeof(s_create); n++) CHECK(DslrParse(s_create, n, &m) == 0);

    memcpy(buf, s_create, sizeof(buf));     // absurd argument size
    memset(buf + 22, 0xFF, 4);
    CHECK(DslrParse(buf, sizeof(buf), &m) == 0);
    memcpy(buf, s_create, sizeof(buf));     // absurd dispatcher size
    memset(buf, 0xFF, 4);
    CHECK(DslrParse(buf, sizeof(buf), &m) == 0);
    memcpy(buf, s_create, sizeof(buf));     // unknown call type
    buf[9] = 9;
    CHECK(DslrParse(buf, sizeof(buf), &m) == 0);
}

static void TestResult(void)
{
    unsigned char out[DSLR_RESULT_SIZE];
    DslrMessage m;

    CHECK(DslrBuildResult(0x12345678, DSLR_E_INVALIDFUNCTION, out, sizeof(out)) == sizeof(out));
    CHECK(memcmp(out, s_result, sizeof(out)) == 0);
    CHECK(DslrBuildResult(1, DSLR_S_OK, out, sizeof(out) - 1) == 0);

    CHECK(DslrParse(s_result, sizeof(s_result), &m) == sizeof(s_result));
    CHECK(m.call == DSLR_RESPONSE && m.requestHandle == 0x12345678 && m.argsSize == 4);
}

static void TestProperty(void)
{
    // GetDWORDProperty("RUI") as received from Media Center
    static const unsigned char request[] = {
        0x00,0x00,0x00,0x10, 0x00,0x01,
        0x00,0x00,0x00,0x01, 0x00,0x00,0x00,0x02, 0x00,0x00,0x00,0x01, 0x00,0x00,0x00,0x02,
        0x00,0x00,0x00,0x07, 0x00,0x00, 0x00,0x00,0x00,0x03, 'R','U','I'
    };
    static const unsigned char reply[] = {
        0x00,0x00,0x00,0x08, 0x00,0x01, 0x00,0x00,0x00,0x02, 0x00,0x00,0x00,0x02,
        0x00,0x00,0x00,0x08, 0x00,0x00, 0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x01
    };
    unsigned char buf[sizeof(request)], out[sizeof(reply)], value[4];
    char name[4];
    DslrMessage m;

    CHECK(DslrParse(request, sizeof(request), &m) == sizeof(request));
    CHECK(DslrGetPropertyName(&m, name, sizeof(name)) && strcmp(name, "RUI") == 0);
    CHECK(!DslrGetPropertyName(&m, name, 3));

    memcpy(buf, request, sizeof(buf));      // name longer than the arguments
    buf[31] = 4;
    CHECK(DslrParse(buf, sizeof(buf), &m) == sizeof(buf));
    CHECK(!DslrGetPropertyName(&m, name, 100));
    memset(buf + 28, 0xFF, 4);
    CHECK(!DslrGetPropertyName(&m, name, sizeof(name)));

    DslrPut32(value, 1);
    CHECK(DslrBuildReply(2, DSLR_S_OK, value, 4, out, sizeof(out)) == sizeof(reply));
    CHECK(memcmp(out, reply, sizeof(reply)) == 0);
    CHECK(DslrBuildReply(2, DSLR_S_OK, value, 4, out, sizeof(out) - 1) == 0);
}

int main(void)
{
    TestCreateService();
    TestBadInput();
    TestResult();
    TestProperty();
    printf(s_failed ? "test_dslr: %d check(s) FAILED\n" : "test_dslr: passed\n", s_failed);
    return s_failed != 0;
}
