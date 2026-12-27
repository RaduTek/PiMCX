/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// pimcx.cpp - Media Center Extender for Windows CE 7 on the Raspberry Pi
//
// Pairs with a Media Center PC and shows its session. See README.md; app.h lists the
// parts of the program.
//
// pimcx [-pair | -record | -replay [file] | -setuptest | -quit]
//     -pair   pairs again, although a PC is known
//     -record as Record=1 in pimcx.ini, this time
//     -replay shows a recording (default: pimcx.splash) without the PC, logs the frame times and ends
//     -setuptest shows example pages of the setup screens, for keyboard and remote; Esc ends
//     -quit   ends the program that is running; the exit code is 0 when it is gone
//
#define _CRT_SECURE_NO_DEPRECATE
#include "app.h"
#include <string.h>

#define MAIN_CLASS          L"PiMcxApp"
#define ALIVE_MS            5000
#define COMPARE_MS          1000
#define CLOSE_TIMEOUT_MS    5000
#define STATUS_HEIGHT       110
#define QUIT_MS             15000           // -quit: then the other one is ended by force. After a session CE
                                            // needs 5 s to end the process.
#define QUIT_SAVE_MS        40000           // more, while it only saves a recording

typedef enum {
    APP_WAITING,                            // for the PC's credentials
    APP_CONNECTING,                         // until the PC sends something on a channel
    APP_SESSION,
    APP_REPLAY,
    APP_SETUPTEST,
    APP_ENDED
} APPSTATE;

HWND g_hMain;
static HWND s_hView, s_hList, s_hStatus;
static HWND s_hBlack;                       // covers the desktop below the video, see ShowBlack
static APPSTATE s_state = APP_WAITING;
static BOOL s_fNewCredentials;              // have come while connecting with older ones
static BOOL s_fClosing;
static BOOL s_fRecord;                      // -record
static BOOL s_fSoftware;                    // -software
static int s_exitCode;

//------------------------------------------------------------------------------
// Windows

static void Layout(void)
{
    RECT rc;
    BOOL fStatus = s_state == APP_WAITING || s_state == APP_ENDED;
    int top;

    GetClientRect(g_hMain, &rc);
    // The whole desktop if it leaves room for the log
    top = fStatus ? STATUS_HEIGHT : min(g_settings.height, rc.bottom * 3 / 4);
    MoveWindow(fStatus ? s_hStatus : s_hView, 0, 0, rc.right, top, TRUE);
    MoveWindow(s_hList, 0, top, rc.right, rc.bottom - top, TRUE);
    ShowWindow(s_hStatus, fStatus ? SW_SHOW : SW_HIDE);
    ShowWindow(s_hView, fStatus ? SW_HIDE : SW_SHOW);
    RdpLayout();
}

static void SetState(APPSTATE state)
{
    s_state = state;
    Layout();
}

static void ShowStatus(const char *text)
{
    WCHAR wide[128];

    MultiByteToWideChar(CP_ACP, 0, text, -1, wide, 128);
    wide[127] = 0;
    SetWindowText(s_hStatus, wide);
}

BOOL Exclusive(void)
{
    return SessionIsConnected() && g_settings.display && g_plane.Visible();
}

// The desktop would be visible where the user interface is transparent for the
// video and there is no picture yet. The window exists from the start and keeps
// its place in the Z order: a video window comes later, so it is always above.
// The renderer hides the video when its window is covered.
void ShowBlack(void)
{
    static BOOL s_fShown;
    BOOL fShow = Exclusive() && g_plane.Running() && g_plane.Error()[0] == 0;

    if (s_hBlack == NULL || fShow == s_fShown) return;
    s_fShown = fShow;
    SetWindowPos(s_hBlack, NULL, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
        SWP_NOZORDER | SWP_NOACTIVATE | (fShow ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    if (fShow) UpdateWindow(s_hBlack);
}

// After ReadSettings
static void PrepareDrawing(void)
{
    if (s_fSoftware) g_settings.opengl = FALSE;
    // The black window is there anyway, covers the screen and is shown when the plane is
    g_plane.SetWindow(g_settings.opengl ? s_hBlack : NULL);
    g_plane.SetCompare(g_settings.compare ? COMPARE_MS : 0);
}

//------------------------------------------------------------------------------
// State

static void Connect(void)
{
    s_fNewCredentials = FALSE;
    if (!ReadSettings()) return;
    PrepareDrawing();
    if (s_fRecord) g_settings.record = TRUE;
    RdpDestroy();                           // of an attempt before
    SetState(APP_CONNECTING);
    if (RdpCreate(s_hView) && RdpConnect()) return;
    ShowStatus("Cannot connect");
    SetState(APP_WAITING);
}

static void Replay(const WCHAR *file)
{
    WCHAR path[MAX_PATH];

    ReadSettings();                         // for the drawing; without a password it is fine, too
    PrepareDrawing();
    memset(g_settings.password, 0, sizeof(g_settings.password));
    ExePath(L"pimcx.splash", path);
    if (file[0] != 0) {
        wcsncpy(path, file, MAX_PATH - 1);
        path[MAX_PATH - 1] = 0;
    }
    SetState(APP_REPLAY);
    SessionStartReplay();
    if (ReplayStart(path)) return;
    s_exitCode = 1;
    PostMessage(g_hMain, WM_CLOSE, 0, 0);
}

static void SetupTest(void)
{
    ReadSettings();
    memset(g_settings.password, 0, sizeof(g_settings.password));
    SetState(APP_SETUPTEST);
    if (s_hBlack != NULL) {
        ShowWindow(s_hBlack, SW_SHOWNA);
        UpdateWindow(s_hBlack);
        SetForegroundWindow(g_hMain);
        SetFocus(g_hMain);
        if (SetupTestStart(s_hBlack)) return;
    }
    s_exitCode = 1;
    PostMessage(g_hMain, WM_CLOSE, 0, 0);
}

static void ReplayData(size_t size, const BYTE *data)
{
    if (size != 0) {
        SessionData(SESSION_CHANNEL_NAMES[CHANNEL_SPLASH], data, size);
        return;
    }
    Log("replay: end");
    SessionDisconnected();
    SessionLogSummary();
    DestroyWindow(g_hMain);
}

static void Credentials(void)
{
    if (s_state == APP_WAITING) {
        Connect();
    } else if (s_state == APP_CONNECTING && !SessionUsed()) {
        Log("new credentials, for another attempt if this one fails");
        s_fNewCredentials = TRUE;
    }
}

static void Ended(void)
{
    BOOL fUsed = SessionUsed();

    SessionLogSummary();
    if (s_fClosing) {
        DestroyWindow(g_hMain);
    } else if (fUsed) {
        ShowStatus("The session has ended");
        SetState(APP_ENDED);
    } else {
        ShowStatus("Waiting for the PC");
        SetState(APP_WAITING);
        if (s_fNewCredentials) Connect();
    }
}

static LRESULT CALLBACK MainProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_SIZE:
        if (s_hView != NULL) Layout();
        return 0;

    case WM_APP_SEND:
        SessionSend(lParam);
        return 0;

    case WM_APP_PING:
        InputPing((DWORD)lParam);
        ShowBlack();
        return 0;

    case WM_APP_LOG:
        Log("%s", ((std::string *)lParam)->c_str());
        delete (std::string *)lParam;
        return 0;

    case WM_APP_PAIR:
        if (wParam == PAIR_CREDENTIALS) {
            Credentials();
        } else {
            ShowStatus(((std::string *)lParam)->c_str());
            delete (std::string *)lParam;
        }
        return 0;

    case WM_APP_REPLAY:
        ReplayData(wParam, (const BYTE *)lParam);
        return 0;

    case WM_APP_OPENED:
        PlaybackOpened(wParam, lParam);
        return 0;

    case WM_APP_MEDIA:
        PlaybackEvent(wParam, lParam);
        return 0;

    case WM_APP_REMOTE:
        InputRemote(wParam, lParam);
        return 0;

    case WM_KEYDOWN:
        if (s_state != APP_SETUPTEST) break;
        SetupTestKey(wParam);
        return 0;

    case WM_CHAR:
        if (s_state != APP_SETUPTEST) break;
        SetupTestChar(wParam);
        return 0;

    case WM_HOTKEY:             // the other way for the keys thread to know
        InputExit();
        return 0;

    case WM_SETFOCUS:
        InputCheckFocus(s_hView);
        return 0;

    case WM_APP_ENDED:
        Ended();
        return 0;

    case WM_TIMER:
        switch (wParam) {
        case TIMER_CLOSE:
            Log("no OnDisconnected within %d ms, closing anyway", CLOSE_TIMEOUT_MS);
            DestroyWindow(hWnd);
            break;
        case TIMER_PRESS: InputSendPresses(); break;
        case TIMER_WIND:  InputWindTimer(); break;
        case TIMER_FOCUS: InputCheckFocus(s_hView); break;
        case TIMER_HELLO: SessionHello(); break;
        case TIMER_ALIVE:
            if (s_state == APP_CONNECTING && SessionUsed()) s_state = APP_SESSION;
            SessionLogState();
            break;
        }
        return 0;

    case WM_CLOSE:
        if (RdpActive()) {
            if (!s_fClosing) {
                s_fClosing = TRUE;
                Log("closing: disconnecting");
                SetTimer(hWnd, TIMER_CLOSE, CLOSE_TIMEOUT_MS, NULL);
                RdpDisconnect();
            }
        } else {
            DestroyWindow(hWnd);
        }
        return 0;

    case WM_DESTROY:
        KillTimer(hWnd, TIMER_ALIVE);
        KillTimer(hWnd, TIMER_CLOSE);
        KillTimer(hWnd, TIMER_HELLO);
        KillTimer(hWnd, TIMER_FOCUS);
        KillTimer(hWnd, TIMER_PRESS);
        KillTimer(hWnd, TIMER_WIND);
        InputStopRemote();
        SessionStop();
        PlaybackClose();
        RdpDestroy();
        SetupTestStop();
        if (s_hBlack != NULL) DestroyWindow(s_hBlack);
        s_hBlack = NULL;
        LogWindow(NULL);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

static BOOL CreateWindows(HINSTANCE hInst)
{
    WNDCLASS wc;
    LOGFONT lf;
    RECT rc;

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = MAIN_CLASS;
    if (!RegisterClass(&wc)) return FALSE;

    SystemParametersInfo(SPI_GETWORKAREA, 0, &rc, 0);
    g_hMain = CreateWindow(wc.lpszClassName, L"PiMCX", WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, rc.left, rc.top,
        rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, hInst, NULL);
    if (g_hMain == NULL) return FALSE;
    s_hView = CreateWindow(L"STATIC", L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, g_hMain, NULL, hInst, NULL);
    s_hStatus = CreateWindow(L"STATIC", L"Starting", WS_CHILD | WS_VISIBLE | SS_CENTER, 0, 0, 0, 0, g_hMain, NULL,
        hInst, NULL);
    s_hList = CreateWindow(L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
        0, 0, 0, 0, g_hMain, NULL, hInst, NULL);
    if (s_hView == NULL || s_hStatus == NULL || s_hList == NULL) return FALSE;
    LogWindow(s_hList);
    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = -64;
    lf.lfWeight = FW_BOLD;
    SendMessage(s_hStatus, WM_SETFONT, (WPARAM)CreateFontIndirect(&lf), TRUE);     // lives as long as the program
    wc.lpfnWndProc = DefWindowProc;
    wc.hCursor = NULL;
    wc.lpszClassName = L"PiMcxBlack";
    // Without an owner: it would come to the front together with that. Disabled: libEGL.dll hides
    // the surface of a window that others cover, but not of a disabled one, and a video window is above.
    if (RegisterClass(&wc)) s_hBlack = CreateWindowEx(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP | WS_DISABLED,
        0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, hInst, NULL);
    if (s_hBlack == NULL) Log("ERROR no black window (%lu)", GetLastError());
    Layout();
    ShowWindow(g_hMain, SW_SHOW);
    UpdateWindow(g_hMain);
    return TRUE;
}

//------------------------------------------------------------------------------
// Start and end

static HWND FindRunning(void)
{
    HWND hWnd = NULL;
    int i;

    // It may just be starting
    for (i = 0; i < 20 && (hWnd = FindWindow(MAIN_CLASS, NULL)) == NULL; i++) Sleep(100);
    return hWnd;
}

// 0: the other one is gone, 1: it had to be ended by force, 2: it is still there
static int Quit(void)
{
    HWND hWnd = FindRunning();
    HANDLE hProcess;
    DWORD id = 0;
    int result = 0;

    if (hWnd == NULL) return 2;
    GetWindowThreadProcessId(hWnd, &id);
    hProcess = OpenProcess(PROCESS_ALL_ACCESS, FALSE, id);
    if (hProcess == NULL) return 2;
    PostMessage(hWnd, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(hProcess, QUIT_MS) != WAIT_OBJECT_0) {
        if (IsWindow(hWnd)) {
            TerminateProcess(hProcess, 1);
            result = 1;
        }
        if (WaitForSingleObject(hProcess, QUIT_SAVE_MS) != WAIT_OBJECT_0) result = 2;
    }
    CloseHandle(hProcess);
    return result;
}

static void SaveRecording(HINSTANCE hInst)
{
    HWND hSaving = NULL;

    if (SessionRecordWaiting() != 0) {
        // The other windows are gone: say why the drive must stay where it is
        hSaving = CreateWindowEx(WS_EX_TOPMOST, L"STATIC", L"Saving the recording. Do not remove the drive yet.",
            WS_POPUP | WS_BORDER | WS_VISIBLE | SS_CENTER, 0, 0, GetSystemMetrics(SM_CXSCREEN), 40, NULL, NULL, hInst, NULL);
        if (hSaving != NULL) UpdateWindow(hSaving);
    }
    SessionRecordClose();
    if (hSaving != NULL) DestroyWindow(hSaving);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPWSTR cmdLine, int)
{
    const WCHAR *replay = wcsstr(cmdLine, L"-replay");
    const WCHAR *option;
    BOOL fPair = wcsstr(cmdLine, L"-pair") != NULL, fQuit = wcsstr(cmdLine, L"-quit") != NULL;
    HANDLE hRunning = CreateMutex(NULL, FALSE, L"PiMcxApp");
    HWND hWnd;
    MSG msg;

    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (fQuit) return Quit();
        hWnd = FindRunning();
        if (hWnd != NULL) SetForegroundWindow(hWnd);
        return 3;
    }
    if (fQuit) return 0;
    s_fRecord = wcsstr(cmdLine, L"-record") != NULL;

    LogOpen();
    if (!CreateWindows(hInst)) return 1;
    Log("pimcx built " __DATE__ " " __TIME__);
    option = wcsstr(cmdLine, L"-software");
    if (option != NULL) s_fSoftware = TRUE;
    if (wcsstr(cmdLine, L"-compare") != NULL) g_settings.compare = TRUE;
    InputStart();
    if (LogHr("CoInitializeEx", CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) {
        SetTimer(g_hMain, TIMER_ALIVE, ALIVE_MS, NULL);
        if (replay != NULL) {
            replay += 7;
            while (*replay == ' ') replay++;
            Replay(replay);
        } else if (wcsstr(cmdLine, L"-setuptest") != NULL) {
            SetupTest();
        } else {
            if (!fPair) Connect();
            if (!PairStart(fPair)) Log("ERROR no thread for pairing (%lu)", GetLastError());
            InputStartRemote();
            PlaybackStart();
        }

        while (GetMessage(&msg, NULL, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        ReplayStop();
        PlaybackStop();
        PairStop();
        CoUninitialize();
    }
    InputStop();
    SaveRecording(hInst);
    LogClose();
    CloseHandle(hRunning);
    return s_exitCode;
}
