/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// m2pair.cpp - M2 test on the device: shows a setup key, pairs with the Media
// Center PC and receives its credentials. Logs to its window and m2pair.log.
//
// If m1rdp.exe is in the same folder, it is started with the credentials.
//
#define _CRT_SECURE_NO_DEPRECATE
#include "../../shared/pairapp.h"
#include <stdio.h>
#include <string.h>

using std::string;

#define PORT            3391
#define RUN_MS          50          // how long the window may have to wait
#define RETRY_MS        3000        // until the network is up
#define KEY_HEIGHT      110
#define MAX_LOG_LINES   500

static HWND s_hMain, s_hKey, s_hList;
static FILE *s_log;
static WCHAR s_folder[MAX_PATH];

static void Log(const string &text)
{
    WCHAR line[512];
    char time[24];
    string s;
    int n;

    sprintf(time, "%9.3f ", GetTickCount() / 1000.0);
    s = time + text;
    if (s_log != NULL) {
        fprintf(s_log, "%s\r\n", s.c_str());
        fflush(s_log);
    }
    n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)(s.size() < 500 ? s.size() : 500), line, 511);
    line[n] = 0;
    if (SendMessage(s_hList, LB_GETCOUNT, 0, 0) >= MAX_LOG_LINES) SendMessage(s_hList, LB_DELETESTRING, 0, 0);
    n = (int)SendMessage(s_hList, LB_ADDSTRING, 0, (LPARAM)line);
    SendMessage(s_hList, LB_SETTOPINDEX, n, 0);
}

static void ShowText(const string &text)
{
    WCHAR wide[128];

    wide[MultiByteToWideChar(CP_ACP, 0, text.c_str(), (int)text.size(), wide, 127)] = 0;
    SetWindowText(s_hKey, wide);
}

class DeviceApp : public PairApp
{
public:
    DeviceApp() : m_fStarted(false) {}
    void OnLog(const string &text) { Log(text); }
    void OnSetupKey(const string &key)
    {
        // The key is not logged: the log may be passed on
        ShowText(key.empty() ? "Paired" : "Setup key: " + key);
    }
    void OnCredentials()
    {
        WCHAR path[MAX_PATH + 16];
        PROCESS_INFORMATION pi;

        if (m_fStarted) return;         // the PC may send them again at any time
        wsprintf(path, L"%s\\m1rdp.exe", s_folder);
        if (GetFileAttributes(path) == 0xFFFFFFFF) return;
        m_fStarted = CreateProcess(path, NULL, NULL, NULL, FALSE, 0, NULL, NULL, NULL, &pi) != 0;
        if (m_fStarted) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            Log("started m1rdp.exe");
        } else {
            Log("ERROR cannot start m1rdp.exe");
        }
    }
private:
    bool m_fStarted;
};

static LRESULT CALLBACK MainProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_SIZE:
        MoveWindow(s_hKey, 0, 0, LOWORD(lParam), KEY_HEIGHT, TRUE);
        MoveWindow(s_hList, 0, KEY_HEIGHT, LOWORD(lParam),
            HIWORD(lParam) > KEY_HEIGHT ? HIWORD(lParam) - KEY_HEIGHT : 0, TRUE);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

static bool CreateWindows(HINSTANCE hInst)
{
    WNDCLASS wc;
    LOGFONT lf;
    RECT rc;

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hInst;
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = L"PiMCX_m2pair";
    if (!RegisterClass(&wc)) return false;
    s_hMain = CreateWindow(wc.lpszClassName, L"PiMCX M2 pairing", WS_CAPTION | WS_SYSMENU | WS_THICKFRAME, CW_USEDEFAULT,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, NULL, NULL, hInst, NULL);
    if (s_hMain == NULL) return false;
    s_hKey = CreateWindow(L"STATIC", L"Starting", WS_CHILD | WS_VISIBLE | SS_CENTER, 0, 0, 0, 0, s_hMain, NULL,
        hInst, NULL);
    s_hList = CreateWindow(L"LISTBOX", NULL, WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT, 0, 0, 0, 0,
        s_hMain, NULL, hInst, NULL);
    if (s_hKey == NULL || s_hList == NULL) return false;
    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = -64;
    lf.lfWeight = FW_BOLD;
    SendMessage(s_hKey, WM_SETFONT, (WPARAM)CreateFontIndirect(&lf), TRUE);     // lives as long as the program
    GetClientRect(s_hMain, &rc);
    SendMessage(s_hMain, WM_SIZE, 0, MAKELPARAM(rc.right, rc.bottom));
    ShowWindow(s_hMain, SW_SHOW);
    UpdateWindow(s_hMain);
    return true;
}

// Handles waiting messages; false when the window has been closed
static bool Messages(void)
{
    MSG msg;

    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return true;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPWSTR cmdLine, int)
{
    char folder[MAX_PATH * 2];
    WCHAR *slash;
    string error, lastError;
    bool fOpen, fStarted = false, fTried = false;
    DWORD tried = 0;
    DeviceApp app;
    WSADATA wsa;
    MSG msg;

    GetModuleFileName(NULL, s_folder, MAX_PATH);
    slash = wcsrchr(s_folder, L'\\');
    if (slash != NULL) *slash = 0;
    folder[0] = 0;
    WideCharToMultiByte(CP_ACP, 0, s_folder, -1, folder, sizeof(folder), NULL, NULL);
    s_log = fopen((string(folder) + "\\m2pair.log").c_str(), "wb");

    if (!CreateWindows(hInst)) return 1;
    Log("m2pair built " __DATE__ " " __TIME__);
    if (s_log == NULL) Log("ERROR cannot write m2pair.log");
    fOpen = app.Open(folder, wcsstr(cmdLine, L"-pair") != NULL) && WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    if (!fOpen) {
        ShowText("Cannot start");
        while (GetMessage(&msg, NULL, 0, 0) > 0) DispatchMessage(&msg);
    }
    while (fOpen && Messages()) {
        if (fStarted) {
            app.Run(RUN_MS);
            continue;
        }
        if (fTried && GetTickCount() - tried < RETRY_MS) {
            Sleep(RUN_MS);
            continue;
        }
        fTried = true;
        tried = GetTickCount();
        fStarted = app.Start("", PORT, &error);
        if (fStarted) {
            ShowText("Waiting for the PC");
            Log("\"" + app.Name() + "\" on " + app.Address() + ", port 3391");
        } else if (error != lastError) {
            ShowText("Waiting for the network");
            Log("ERROR " + error + "; trying again every 3 s");
            lastError = error;
        }
    }
    app.Stop();
    if (fOpen) WSACleanup();
    if (s_log != NULL) fclose(s_log);
    return 0;
}
