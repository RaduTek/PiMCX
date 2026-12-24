/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// m2pair.cpp - M2 test on the desktop: pair with a real Media Center PC and
// receive its credentials, with the code that the device runs.
//
// Usage: m2pair [-data folder] [-addr local address] [-port 3391] [-pair]
//
#include "../../shared/pairapp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using std::string;

static volatile LONG s_stop;

static BOOL WINAPI OnBreak(DWORD)
{
    InterlockedExchange(&s_stop, 1);
    return TRUE;
}

class ConsoleApp : public PairApp
{
public:
    void OnLog(const string &text) { printf("%s\n", text.c_str()); }
    void OnSetupKey(const string &key)
    {
        if (!key.empty())
            printf("\n    Setup key: %s   (type it in Media Center: Settings, Extenders, Add Extender)\n\n", key.c_str());
    }
};

int main(int argc, char **argv)
{
    string folder = "tools\\certs", address, error;     // run it from the repository's root
    int port = 3391, i;
    bool pair = false;
    ConsoleApp app;
    WSADATA wsa;

    setvbuf(stdout, NULL, _IONBF, 0);
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-pair") == 0) pair = true;
        else if (strcmp(argv[i], "-data") == 0 && i + 1 < argc) folder = argv[++i];
        else if (strcmp(argv[i], "-addr") == 0 && i + 1 < argc) address = argv[++i];
        else if (strcmp(argv[i], "-port") == 0 && i + 1 < argc) port = atoi(argv[++i]);
        else {
            printf("usage: m2pair [-data folder] [-addr local address] [-port 3391] [-pair]\n");
            return 2;
        }
    }
    if (!app.Open(folder, pair)) return 1;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0 || !app.Start(address, port, &error)) {
        printf("ERROR %s\n", error.c_str());
        return 1;
    }
    printf("\"%s\" on %s port %d; Ctrl+C stops\n", app.Name().c_str(), app.Address().c_str(), port);
    SetConsoleCtrlHandler(OnBreak, TRUE);
    while (s_stop == 0) app.Run(500);
    app.Stop();
    WSACleanup();
    return 0;
}
