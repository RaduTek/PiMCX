/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// pairthread.cpp - pairing with the PC on its own thread, see app.h
//
// The PC finds the device here, also later: whenever it does, it sends its credentials again.
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include "app.h"
#include "../platform/shared/pairapp.h"

#define PAIR_PORT           3391
#define RUN_MS              50              // how long the end may have to wait
#define RETRY_MS            3000            // until the network is up
#define ADDRESS_MS          3000            // looks whether the address is still the same

static HANDLE s_hThread;
static volatile BOOL s_fEnd, s_fNetwork;
static BOOL s_fPairAgain;                   // until it is done

class CPairApp : public PairApp
{
public:
    void OnLog(const std::string &text) { LogPost("pair: ", text); }
    // The key is not logged: the log may be passed on
    void OnSetupKey(const std::string &key)
    {
        std::string *p = new std::string(key.data(), key.size());       // CE's strings may share their memory

        if (key.empty()) s_fPairAgain = FALSE;
        if (!PostMessage(g_hMain, WM_APP_PAIR, PAIR_KEY, (LPARAM)p)) delete p;
    }
    // A PC that is known sends them at once. The setup key has to stay then.
    void OnCredentials() { if (!s_fPairAgain) PostMessage(g_hMain, WM_APP_PAIR, PAIR_CREDENTIALS, 0); }
};

static std::string Folder(void)
{
    WCHAR path[MAX_PATH];
    char folder[MAX_PATH * 2];

    ExePath(L"", path);
    path[wcslen(path) - 1] = 0;             // the last backslash
    folder[0] = 0;
    WideCharToMultiByte(CP_ACP, 0, path, -1, folder, sizeof(folder), NULL, NULL);
    return folder;
}

static void Wait(DWORD ms)
{
    DWORD wait;

    for (wait = 0; wait < ms && !s_fEnd; wait += RUN_MS) Sleep(RUN_MS);
}

static DWORD WINAPI PairThread(LPVOID)
{
    CPairApp app;
    WSADATA wsa;
    std::string error, lastError;
    DWORD checked;
    BOOL fChanged = FALSE;

    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
    if (!app.Open(Folder(), s_fPairAgain != FALSE)) {
        PostMessage(g_hMain, WM_APP_PAIR, PAIR_NO_IDENTITY, 0);
        WSACleanup();
        return 1;
    }
    while (!s_fEnd) {
        if (!app.Start("", PAIR_PORT, &error)) {
            if (error != lastError) {
                PostMessage(g_hMain, WM_APP_PAIR, PAIR_NO_NETWORK, 0);
                app.OnLog("ERROR " + error + "; trying again every 3 s");
                lastError = error;
            }
            Wait(RETRY_MS);
            continue;
        }
        lastError = "";
        app.OnLog("\"" + app.Name() + "\" on " + app.Address() + ", port 3391");
        if (fChanged && app.Address() != "127.0.0.1") PostMessage(g_hMain, WM_APP_PAIR, PAIR_NETWORK, 0);
        s_fNetwork = FALSE;
        checked = GetTickCount();
        while (!s_fEnd) {
            app.Run(RUN_MS);
            if (GetTickCount() - checked < ADDRESS_MS) continue;
            checked = GetTickCount();
            if (!s_fNetwork && PairServer::DefaultAddress() == app.Address()) continue;
            app.OnLog("the network has changed");
            fChanged = TRUE;
            break;
        }
        app.Stop();
    }
    WSACleanup();
    return 0;
}

void PairNetwork(void) { s_fNetwork = TRUE; }

void PairForget(void)
{
    if (!PairApp::Forget(Folder())) Log("ERROR cannot forget the PC (%lu)", GetLastError());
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
