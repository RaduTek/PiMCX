/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// splashdump.cpp - runs a recording of the splash channel (m1rdp.splash)
// through core\splash and prints what it holds
//
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string>
#include "../../../core/splash.h"

class Printer : public SplashHost
{
public:
    unsigned long ms, sent;

    Printer() : ms(0), sent(0) {}
    void SendSplash(const std::string &) { sent++; }
    void OnSplashLog(const std::string &text) { printf("%9.3f %s\n", ms / 1000.0, text.c_str()); }
};

int main(int argc, char **argv)
{
    Splash::Counts::const_iterator it;
    Printer host;
    Splash splash;
    unsigned long header[2], bytes = 0;
    std::string data;
    FILE *f;

    if (argc < 2 || (f = fopen(argv[1], "rb")) == NULL) {
        printf("usage: splashdump file.splash [little]\n");
        return 2;
    }
    splash.Init(&host, argc < 3);
    while (fread(header, 1, 8, f) == 8 && header[1] < 0x10000000) {
        data.resize(header[1]);
        if (data.empty()) continue;
        if (fread(&data[0], 1, data.size(), f) != data.size()) {
            printf("the recording ends inside a record\n");
            break;
        }
        host.ms = header[0];
        bytes += header[1];
        splash.Receive((const unsigned char *)data.data(), data.size());
    }
    fclose(f);
    printf("%lu bytes, %lu buffers, %lu messages, %u objects, %u bytes of data, %lu replies\n", bytes,
        splash.Buffers(), splash.Messages(), (unsigned)splash.Objects(), (unsigned)splash.DataBytes(), host.sent);
    for (it = splash.MessageCounts().begin(); it != splash.MessageCounts().end(); ++it)
        printf("%8lu x %s %ld\n", it->second, it->first.first.c_str(), it->first.second);
    return splash.HasFailed() ? 1 : 0;
}
