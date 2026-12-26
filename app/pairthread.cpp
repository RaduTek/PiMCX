/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// pairthread.cpp - pairing with the PC on its own thread, see app.h
//
// The PC finds the device here, also later: whenever it does, it sends its credentials again.
//
#define _CRT_SECURE_NO_DEPRECATE
#include "app.h"
#include "../platform/shared/pairapp.h"

#define PAIR_PORT           3391
#define RUN_MS              50              // how long the end may have to wait
#define RETRY_MS            3000            // until the network is up

static HANDLE s_hThread;
static volatile BOOL s_fEnd;
static BOOL s_fPairAgain;                   // until it is done

static void Status(const std::string &text)
{
    std::string *p = new std::string(text.data(), text.size());     // CE's strings may share their memory

    if (!PostMessage(g_hMain, WM_APP_PAIR, PAIR_STATUS, (LPARAM)p)) delete p;
}

class CPairApp : public PairApp
{
public:
    void OnLog(const std::string &text) { LogPost("pair: ", text); }
    // The key is not logged: the log may be passed on
    void OnSetupKey(const std::string &key)
    {
        if (key.empty()) s_fPairAgain = FALSE;
        Status(key.empty() ? "Paired" : "Setup key: " + key);
    }
    // A PC that is known sends them at once. The setup key has to stay then.
    void OnCredentials() { if (!s_fPairAgain) PostMessage(g_hMain, WM_APP_PAIR, PAIR_CREDENTIALS, 0); }
};

static DWORD WINAPI PairThread(LPVOID)
{
    CPairApp app;
    WSADATA wsa;
    WCHAR path[MAX_PATH];
    char folder[MAX_PATH * 2];
    std::string error, lastError;
    DWORD wait;

    ExePath(L"", path);
    path[wcslen(path) - 1] = 0;             // the last backslash
    folder[0] = 0;
    WideCharToMultiByte(CP_ACP, 0, path, -1, folder, sizeof(folder), NULL, NULL);
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
    if (!app.Open(folder, s_fPairAgain != FALSE)) {
        Status("This card has no identity: prepare it on the PC");
        WSACleanup();
        return 1;
    }
    while (!s_fEnd && !app.Start("", PAIR_PORT, &error)) {
        if (error != lastError) {
            Status("Waiting for the network");
            app.OnLog("ERROR " + error + "; trying again every 3 s");
            lastError = error;
        }
        for (wait = 0; wait < RETRY_MS && !s_fEnd; wait += RUN_MS) Sleep(RUN_MS);
    }
    if (!s_fEnd) {
        Status("Waiting for the PC");
        app.OnLog("\"" + app.Name() + "\" on " + app.Address() + ", port 3391");
    }
    while (!s_fEnd) app.Run(RUN_MS);
    app.Stop();
    WSACleanup();
    return 0;
}

BOOL PairStart(BOOL fPairAgain)
{
    s_fPairAgain = fPairAgain;
    s_fEnd = FALSE;
    s_hThread = CreateThread(NULL, 0, PairThread, NULL, 0, NULL);
    return s_hThread != NULL;
}

void PairStop(void)
{
    if (s_hThread == NULL) return;
    s_fEnd = TRUE;
    WaitForSingleObject(s_hThread, INFINITE);
    CloseHandle(s_hThread);
    s_hThread = NULL;
}
