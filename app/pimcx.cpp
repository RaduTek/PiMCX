/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// pimcx.cpp - Media Center Extender for Windows CE 7 on the Raspberry Pi
//
// Pairs with a Media Center PC and shows its session. See README.md; app.h lists the
// parts of the program.
//
// pimcx [-pair | -record | -replay [file] | -quit]
//     -pair   pairs again, although a PC is known
//     -record as Record=1 in pimcx.ini, this time
//     -replay shows a recording (default: pimcx.splash) without the PC, logs the frame times and ends
//     -quit   ends the program that is running; the exit code is 0 when it is gone
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include "app.h"
#include "../platform/shared/pairserver.h"
#include "../platform/ce/videoreserve.h"
#include <pm.h>
#include <stdio.h>
#include <string.h>

#define MAIN_CLASS          L"PiMcxApp"
#define ALIVE_MS            5000
#define COMPARE_MS          1000
#define CLOSE_TIMEOUT_MS    5000
#define STATUS_HEIGHT       110
#define QUIT_MS             15000           // -quit: then the other one is ended by force. After a session CE
                                            // needs 5 s to end the process.
#define QUIT_SAVE_MS        40000           // more, while it only saves a recording

#define AGAIN_S             45              // -again: for the end of the other copy
#define LOGON_S             60              // normally 1 s; the first time Windows makes the account ready
#define LOGON_NEW_S         10              // there are newer credentials
#define NETWORK_S           20              // to get an address after the start
#define NETWORK_POLL_MS     250
#define REVEAL_S            180             // Media Center may want something before it says that it is ready

typedef enum {
    APP_IDLE,                               // the setup screens do what there is to do
    APP_CONNECTING,                         // until the PC sends something on a channel
    APP_SESSION,
    APP_REPLAY
} APPSTATE;

HWND g_hMain;
static HWND s_hView, s_hList;               // no list of the log without a desktop
static HWND s_hBlack;                       // covers the desktop below the video, see ShowBlack
static APPSTATE s_state = APP_IDLE;
static BOOL s_fNewCredentials;              // have come while connecting with older ones
static BOOL s_fConnectAgain;                // as soon as the old connection has ended
static BOOL s_fRefused;                     // see CheckLogon
static BOOL s_fPairing;                     // for a new PC
static BOOL s_fExit;                        // the user has ended the session here
static BOOL s_fClosing;
static BOOL s_fRecord;                      // -record
static BOOL s_fSoftware;                    // -software
static DWORD s_networkTick;                 // when waiting for the network began
static int s_exitCode;

//------------------------------------------------------------------------------
// Windows

static void Layout(void)
{
    RECT rc;
    int top;

    GetClientRect(g_hMain, &rc);
    // The whole desktop if it leaves room for the log
    top = s_hList == NULL ? rc.bottom : min(g_settings.height, rc.bottom * 3 / 4);
    MoveWindow(s_hView, 0, 0, rc.right, top, TRUE);
    if (s_hList != NULL) MoveWindow(s_hList, 0, top, rc.right, rc.bottom - top, TRUE);
    RdpLayout();
}

BOOL Exclusive(void)
{
    return SessionIsConnected() && g_settings.display && g_plane.Visible() && !SessionHidden() && !SetupShown();
}

// The setup screens are drawn on this window. During a session the desktop would be visible where the user interface is transparent for the
// video and there is no picture yet. The window exists from the start and keeps
// its place in the Z order: a video window comes later, so it is always above.
// The renderer hides the video when its window is covered.
void ShowBlack(void)
{
    static BOOL s_fShown;
    BOOL fShow = SetupShown() || (Exclusive() && g_plane.Running() && g_plane.Error()[0] == 0) ||
        (s_state == APP_SESSION && !SessionIsConnected());      // the setup screens come next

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

static void ShowSetup(void)
{
    SetupShow(TRUE);
    ShowBlack();
    InputCheckFocus(s_hView);
}

void Reveal(void)
{
    if (!SetupShown()) return;
    SetupShow(FALSE);
    SessionReveal();
    ShowBlack();
    InputCheckFocus(s_hView);
}

// The PC that is known, if any. The password is read again for the connection.
static void UpdatePc(void)
{
    char host[256], user[256];

    host[0] = user[0] = 0;
    if (ReadSettings()) {
        WideCharToMultiByte(CP_UTF8, 0, g_settings.host, -1, host, sizeof(host), NULL, NULL);
        WideCharToMultiByte(CP_UTF8, 0, g_settings.user, -1, user, sizeof(user), NULL, NULL);
    }
    memset(g_settings.password, 0, sizeof(g_settings.password));
    host[sizeof(host) - 1] = user[sizeof(user) - 1] = 0;
    SetupSetPc(HostName(user, host));
}

// The program can be ready before the network
static BOOL WaitForNetwork(void)
{
    std::string address = PairServer::DefaultAddress();

    KillTimer(g_hMain, TIMER_NETWORK);
    if (!address.empty() && address != "0.0.0.0" && address != "127.0.0.1") {
        if (s_networkTick != 0) Log("network: address after %lu ms", GetTickCount() - s_networkTick);
    } else if (s_networkTick == 0 || GetTickCount() - s_networkTick < NETWORK_S * 1000) {
        if (s_networkTick == 0) {
            s_networkTick = GetTickCount() | 1;
            SetupTell(EVENT_PHASE, "", PHASE_NETWORK);
        }
        if (SetTimer(g_hMain, TIMER_NETWORK, NETWORK_POLL_MS, NULL)) return TRUE;
    } else {
        Log("network: no address after %d s", NETWORK_S);
    }
    s_networkTick = 0;
    return FALSE;
}

static void Connect(void)
{
    if (WaitForNetwork()) return;
    SetupTell(EVENT_PHASE, "", PHASE_PC);
    s_fNewCredentials = s_fConnectAgain = s_fRefused = FALSE;
    if (RdpActive()) {                      // a cancelled one
        s_fConnectAgain = TRUE;
        return;
    }
    if (!ReadSettings()) {
        SetupTell(EVENT_ENDED, "", END_REFUSED);
        return;
    }
    PrepareDrawing();
    if (s_fRecord) g_settings.record = TRUE;
    RdpDestroy();                           // of an attempt before
    s_state = APP_CONNECTING;
    if (RdpCreate(s_hView) && RdpConnect()) {
        InputCheckFocus(s_hView);
        return;
    }
    s_state = APP_IDLE;
    SetupTell(EVENT_ENDED, "This device cannot connect. Restart it and try again.", END_OTHER);
}

static void Pair(BOOL fNew)
{
    PairStop();
    s_fPairing = fNew;
    if (!PairStart(fNew)) Log("ERROR no thread for pairing (%lu)", GetLastError());
}

static void Power(DWORD state)
{
    DWORD error;

    Log("power: %s", state == POWER_STATE_RESET ? "restart" : "off");
    RegFlushKey(HKEY_LOCAL_MACHINE);
    LogWaitWritten(1000);
    error = SetSystemPowerState(NULL, state, POWER_FORCE);
    if (error != ERROR_SUCCESS) Log("ERROR SetSystemPowerState: %lu", error);
}

// What was chosen in the setup screens
static void Do(SetupAction action)
{
    switch (action) {
    case DO_CONNECT:    Connect(); break;
    case DO_DISCONNECT:
        s_fNewCredentials = s_fConnectAgain = FALSE;
        KillTimer(g_hMain, TIMER_NETWORK);
        s_networkTick = 0;
        if (RdpActive()) RdpDisconnect();
        break;
    case DO_PAIR:       Pair(TRUE); break;
    case DO_KEEP_PC:    if (s_fPairing) Pair(FALSE); break;
    case DO_FORGET:
        PairStop();
        PairForget();
        UpdatePc();
        Pair(TRUE);
        break;
    case DO_TEST_REMOTE:    InputTest(TRUE); break;
    case DO_END_TEST:       InputTest(FALSE); break;
    case DO_RESTART:        Power(POWER_STATE_RESET); break;
    case DO_POWER_OFF:      Power(POWER_STATE_SUSPEND); break;
    case DO_EXIT:           PostMessage(g_hMain, WM_CLOSE, 0, 0); break;
    }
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
    s_state = APP_REPLAY;
    SessionStartReplay();
    if (ReplayStart(path)) return;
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
    s_fPairing = FALSE;
    if (s_state != APP_IDLE) {
        if (SessionUsed()) return;          // read again before the next connection
        if (s_state == APP_CONNECTING && !SessionIsConnected() && RdpActive()) {
            // The PC is there, but does not answer: it may have another address now
            Log("new credentials before the PC has answered: connecting again with them");
            s_fConnectAgain = TRUE;
            RdpDisconnect();
            return;
        }
        Log("new credentials, for another attempt if this one fails");
        s_fNewCredentials = TRUE;
        return;
    }
    UpdatePc();
    SetupTell(EVENT_CREDENTIALS, "", 0);
}

// With a wrong password Windows waits at the logon screen, which nobody sees, and disconnects after 30 s
static void CheckLogon(void)
{
    if (s_state != APP_CONNECTING || !SessionIsConnected() || RdpLoggedOn() || SessionUsed() || s_fRefused ||
        SessionSeconds() < (DWORD)(s_fNewCredentials ? LOGON_NEW_S : LOGON_S)) return;
    Log("ERROR no logon after %lu s: the PC does not accept the credentials", SessionSeconds());
    s_fRefused = TRUE;
    RdpDisconnect();
}

static void PairEvent(WPARAM what, std::string *text)
{
    switch (what) {
    case PAIR_CREDENTIALS:  Credentials(); break;
    case PAIR_NO_IDENTITY:  SetupTell(EVENT_NO_IDENTITY, "", 0); break;
    case PAIR_NO_NETWORK:   SetupTell(EVENT_NO_NETWORK, "", 0); break;
    case PAIR_NETWORK:      SetupTell(EVENT_NETWORK, "", 0); break;
    case PAIR_KEY:
        SetupTell(EVENT_KEY, *text, 0);
        delete text;
        break;
    }
}

// The reasons of OnDisconnected are those of IMsTscAxEvents in Microsoft's documentation; the
// low byte is the kind of error
static SetupEnd WhyEnded(BOOL fUsed, std::string *text)
{
    LONG reason = RdpEndReason();
    char number[80];

    if (s_fExit) return END_CLOSED;
    if (s_fRefused) return END_REFUSED;
    if (SessionEndReason() == 15) return END_CLOSED;
    switch (reason) {
    case 2055: case 2567: case 2823: case 3079: case 3335: case 3591: case 3847: case 4615:
        return END_REFUSED;                 // logon: password, account
    }
    if (SessionEndReason() != 0) {
        sprintf(number, "Media Center on the PC has ended the connection (reason %lu).", SessionEndReason());
        *text = number;
        return END_OTHER;
    }
    if (fUsed) return END_LOST;
    switch (reason) {
    case 260: case 264: case 516: case 520: case 772: case 1028: case 1288: case 1796: case 2308:
        return END_NO_ANSWER;               // name, time, socket
    case 1: case 2: case 3:                 // the PC has ended it, see CheckLogon
        if (!RdpLoggedOn()) return END_REFUSED;
        break;
    }
    sprintf(number, "The connection could not be made (reason %ld).", reason);
    *text = number;
    return END_OTHER;
}

void ExitMediaCenter(void)
{
    if (s_fClosing || !RdpActive()) return;
    Log("exit from Media Center: disconnecting");
    s_fExit = TRUE;
    RdpDisconnect();
}

static void Ended(void)
{
    BOOL fUsed = SessionUsed();
    std::string text;
    SetupEnd end;

    SessionLogSummary();
    s_state = APP_IDLE;
    if (s_fClosing) {
        DestroyWindow(g_hMain);
        return;
    }
    if (s_fConnectAgain || (!fUsed && s_fNewCredentials)) {
        UpdatePc();
        Connect();
        return;
    }
    end = WhyEnded(fUsed, &text);
    s_fExit = FALSE;
    OsdHideNotice();
    UpdatePc();                             // new credentials may have come
    SetupTell(EVENT_ENDED, text, end);
    ShowSetup();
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
        PairEvent(wParam, (std::string *)lParam);
        return 0;

    case WM_APP_NETWORK:
        if (wParam != 0) Log("ERROR network: the IP settings are saved, but not in use (%lu)", (DWORD)wParam);
        else Log("network: IP settings in use");
        PairNetwork();
        return 0;

    case WM_APP_SETUP:
        Do((SetupAction)wParam);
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
        if (!SetupShown()) break;
        if (!InputTestKey(wParam)) SetupKey(wParam);
        return 0;

    case WM_CHAR:
        if (!SetupShown()) break;
        SetupChar(wParam);
        return 0;

    case WM_HOTKEY:             // the other way for the keys thread to know
        if (wParam == HOTKEY_EXIT) InputExit();
        else VolumeKey((int)wParam, lParam);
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
        case TIMER_NETWORK: Connect(); break;
        case TIMER_VOLUME:
        case TIMER_VOLUME_SAVE: VolumeTimer(wParam); break;
        case TIMER_ALIVE:
            if (s_state == APP_CONNECTING && SessionUsed()) s_state = APP_SESSION;
            CheckLogon();
            if (!s_fClosing && SessionSilent()) {
                Log("ERROR nothing from the PC any more: disconnecting");
                RdpDisconnect();
                break;
            }
            if (SessionHidden() && SessionUsed() && SessionSeconds() >= REVEAL_S) {
                Log("Media Center has not said that it is ready: showing it anyway");
                Reveal();
            }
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
        KillTimer(hWnd, TIMER_NETWORK);
        VolumeStop();
        InputStopRemote();
        SetupStop();
        SessionStop();
        PlaybackClose();
        RdpDestroy();
        if (s_hBlack != NULL) DestroyWindow(s_hBlack);
        s_hBlack = NULL;
        LogWindow(NULL);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

// They are not visible yet, see ShowMain
static BOOL CreateWindows(HINSTANCE hInst)
{
    BOOL fDesktop = HasDesktop();
    WNDCLASS wc;
    RECT rc;

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hInst;
    wc.hCursor = fDesktop ? LoadCursor(NULL, IDC_ARROW) : NULL;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = MAIN_CLASS;
    if (!RegisterClass(&wc)) return FALSE;

    if (fDesktop) SystemParametersInfo(SPI_GETWORKAREA, 0, &rc, 0);
    else SetRect(&rc, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    g_hMain = CreateWindow(wc.lpszClassName, L"PiMCX", (fDesktop ? WS_CAPTION | WS_SYSMENU : WS_POPUP) | WS_CLIPCHILDREN,
        rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, hInst, NULL);
    if (g_hMain == NULL) return FALSE;
    s_hView = CreateWindow(L"STATIC", L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, g_hMain, NULL, hInst, NULL);
    if (fDesktop) s_hList = CreateWindow(L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT,
        0, 0, 0, 0, g_hMain, NULL, hInst, NULL);
    if (s_hView == NULL || (fDesktop && s_hList == NULL)) return FALSE;
    LogWindow(s_hList);
    wc.lpfnWndProc = DefWindowProc;
    wc.hCursor = NULL;
    wc.lpszClassName = L"PiMcxBlack";
    // Without an owner: it would come to the front together with that. Disabled: libEGL.dll hides
    // the surface of a window that others cover, but not of a disabled one, and a video window is above.
    if (RegisterClass(&wc)) s_hBlack = CreateWindowEx(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP | WS_DISABLED,
        0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), NULL, NULL, hInst, NULL);
    if (s_hBlack == NULL) Log("ERROR no black window (%lu)", GetLastError());
    Layout();
    return TRUE;
}

// After the setup screens, which cover it
static void ShowMain(void)
{
    ShowWindow(g_hMain, SW_SHOW);
    UpdateWindow(g_hMain);
    if (!HasDesktop()) {                    // CE shows an arrow in the middle of the screen, also without a mouse
        SetCursorPos(GetSystemMetrics(SM_CXSCREEN) - 1, GetSystemMetrics(SM_CYSCREEN) - 1);
        SetCursor(NULL);
    }
}

//------------------------------------------------------------------------------
// Start and end

BOOL HasDesktop(void) { return FindWindow(L"HHTaskBar", NULL) != NULL; }

void StartAgain(void)
{
    WCHAR path[MAX_PATH];
    PROCESS_INFORMATION pi;

    GetModuleFileName(NULL, path, MAX_PATH);
    if (!CreateProcess(path, L"-again", NULL, NULL, FALSE, 0, NULL, NULL, NULL, &pi)) return;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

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
    int blocks;
    BOOL fPair = wcsstr(cmdLine, L"-pair") != NULL, fQuit = wcsstr(cmdLine, L"-quit") != NULL;
    HANDLE hRunning = CreateMutex(NULL, FALSE, L"PiMcxApp");
    BOOL fRunning = GetLastError() == ERROR_ALREADY_EXISTS;
    WSADATA wsa;
    HWND hWnd;
    MSG msg;
    int i;

    for (i = 0; fRunning && i < AGAIN_S * 10 && wcsstr(cmdLine, L"-again") != NULL; i++) {
        CloseHandle(hRunning);
        Sleep(100);
        hRunning = CreateMutex(NULL, FALSE, L"PiMcxApp");
        fRunning = GetLastError() == ERROR_ALREADY_EXISTS;
    }
    if (fRunning) {
        if (fQuit) return Quit();
        hWnd = FindRunning();
        if (hWnd != NULL) SetForegroundWindow(hWnd);
        return 3;
    }
    if (fQuit) return 0;
    s_fRecord = wcsstr(cmdLine, L"-record") != NULL;

    WSAStartup(MAKEWORD(2, 2), &wsa);
    LogOpen();
    if (!CreateWindows(hInst)) return 1;
    Log("pimcx built " __DATE__ " " __TIME__);
    option = wcsstr(cmdLine, L"-software");
    if (option != NULL) s_fSoftware = TRUE;
    if (wcsstr(cmdLine, L"-compare") != NULL) g_settings.compare = TRUE;
    blocks = VideoReserveTake();
    if (blocks > 0) Log("memory for videos: %d of %d blocks", blocks, VideoReserveSize());
    InputStart();
    if (LogHr("CoInitializeEx", CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) {
        SetTimer(g_hMain, TIMER_ALIVE, ALIVE_MS, NULL);
        if (replay != NULL) {
            replay += 7;
            while (*replay == ' ') replay++;
            ShowMain();
            Replay(replay);
        } else {
            if (s_hBlack == NULL || !SetupStart(s_hBlack)) Log("ERROR no setup screens (%lu)", GetLastError());
            UpdatePc();
            if (s_fSoftware) g_settings.opengl = FALSE;
            SetupTell(EVENT_START, "", fPair);
            ShowSetup();
            ShowMain();
            Pair(fPair);
            InputStartRemote();
            VolumeStart();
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
    if (InputExitAsked() && !HasDesktop()) StartAgain();
    CloseHandle(hRunning);
    return s_exitCode;
}
