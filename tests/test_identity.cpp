/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_identity.cpp - does the device's code take an identity that the PC setup made?
//   test_identity <folder>
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include <stdio.h>
#include <string>
#include "../platform/shared/pairapp.h"

class App : public PairApp
{
public:
    virtual void OnLog(const std::string &text) { printf("%s\n", text.c_str()); }
    virtual void OnSetupKey(const std::string &) {}
};

static void Write(const std::string &path, const char *text)
{
    FILE *f = fopen(path.c_str(), "wb");

    if (f == NULL) return;
    fputs(text, f);
    fclose(f);
}

static std::string Read(const std::string &path)
{
    FILE *f = fopen(path.c_str(), "rb");
    std::string text;
    int c;

    if (f == NULL) return text;
    while ((c = fgetc(f)) != EOF) text += (char)c;
    fclose(f);
    return text;
}

int main(int argc, char **argv)
{
    App app;

    if (argc != 2 || !app.Open(argv[1], false)) {
        printf("identity: FAILED\n");
        return 1;
    }
    // A PC is forgotten together with its credentials, other settings stay
    Write(std::string(argv[1]) + "\\host.ini", "Id=uuid:1\r\nCertificate=x\r\n");
    Write(std::string(argv[1]) + "\\pimcx.ini", "Host=1.2.3.4\r\nPort=3390\r\nUser=u\r\nPassword=p\r\nWrap=1\r\n");
    if (!PairApp::Forget(argv[1]) || !Read(std::string(argv[1]) + "\\host.ini").empty() ||
        Read(std::string(argv[1]) + "\\pimcx.ini") != "Wrap=1\r\n" || !PairApp::Forget(argv[1])) {
        printf("identity: forgetting the PC FAILED\n");
        return 1;
    }
    printf("identity: passed\n");
    return 0;
}
