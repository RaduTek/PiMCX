/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// appinput.cpp - remote, keyboard and focus, see app.h
//
// core/remote and platform/ce/remoteinput translate the remote's buttons; from here they go
// to the PC through the RDP control, or to the player.
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include "app.h"
#include <stdio.h>
#include <vector>
#include "../core/remote.h"
#include "../platform/ce/remoteinput.h"

#define FOCUS_MS            500
#define PRESS_RETRY_MS      20
#define PRESS_GIVE_UP_MS    1000            // a later answer would only surprise
#define WIND_SHOW_MS        2500            // Media Center hides the position after some seconds
#define WIND_BACK_MS        500
#define SKIP_SHOW_MS        300             // then the player is there
#define SKIP_BACK_MS        10000
#define SKIP_FORWARD_MS     30000
#define KEYS_MS             20
#define EXIT_MS             10000           // then the exit keys end the process

static RemoteInput s_remote;
static HANDLE s_hKeys, s_hKeysEnd;
static volatile BOOL s_fExitKeys;

//------------------------------------------------------------------------------
// Remote

// Presses the button's keys together through the control
static HRESULT PressButton(const RemoteButton *button)
{
    VARIANT_BOOL up[REMOTE_MAX_KEYS * 2];
    LONG codes[REMOTE_MAX_KEYS * 2];
    int count = 0, i;

    while (count < REMOTE_MAX_KEYS && button->codes[count] != 0) count++;
    for (i = 0; i < count * 2; i++) {
        codes[i] = button->codes[i < count ? i : count * 2 - 1 - i];
        up[i] = i < count ? VARIANT_FALSE : VARIANT_TRUE;
    }
    return RdpSendKeys(count * 2, up, codes);
}

typedef struct {
    const RemoteButton *button;
    DWORD tick;
    int tries;
    BOOL fQuiet;                            // not by the user
} PRESS;

static std::vector<PRESS> s_presses;        // in this order
static BOOL s_fSending;

// SendKeys fails now and then with E_FAIL, before it has sent anything: the
// control still has input of its own to send. Then it is tried again.
//
// It handles messages while it waits, so the timer or another button can get here again.
// Those must leave the queue alone: the call that is under way sees to the new buttons.
void InputSendPresses(void)
{
    HRESULT hr;
    DWORD waited;
    PRESS p;

    if (s_fSending) return;
    s_fSending = TRUE;
    while (!s_presses.empty()) {
        s_presses.front().tries++;
        p = s_presses.front();
        hr = SessionIsConnected() ? PressButton(p.button) : E_ABORT;
        waited = GetTickCount() - p.tick;
        if (hr == E_FAIL && waited < PRESS_GIVE_UP_MS) {
            SetTimer(g_hMain, TIMER_PRESS, PRESS_RETRY_MS, NULL);
            s_fSending = FALSE;
            return;
        }
        if (FAILED(hr)) Log("ERROR remote: %s: SendKeys hr=0x%08lX after %d tries", p.button->name, hr, p.tries);
        else if (p.tries > 1) Log("remote: %s, after %d tries in %lu ms", p.button->name, p.tries, waited);
        else if (!p.fQuiet) Log("remote: %s", p.button->name);
        s_presses.erase(s_presses.begin());
    }
    KillTimer(g_hMain, TIMER_PRESS);
    s_fSending = FALSE;
}

static void QueuePress(const RemoteButton *button, BOOL fQuiet)
{
    PRESS p;

    p.button = button;
    p.tick = GetTickCount();
    p.tries = 0;
    p.fQuiet = fQuiet;
    s_presses.push_back(p);
    if (s_presses.size() == 1) InputSendPresses();       // otherwise the timer is running
}

// Where the PC lists no other speeds, as for music, Media Center drops the request
// before it gets to us (docs/protocol.md). There the player winds alone and Media
// Center only sees the position. Play then goes on from there. Media Center gets Fast
// forward and Rewind all the same: it shows the position then, but only for a while.
//
// It goes on counting when the position moves back, until it gets one of these buttons:
// so it gets Rewind again and again, and once more when that is over. But not in a pause,
// which Rewind would end; after that it has the right position anyway. So where Rewind
// would make it wind, it gets a pause that the player ignores.
static const RemoteButton *s_windButton;

static BOOL WindMedia(const RemoteButton *button)
{
    int direction;
    BOOL fBack = s_windButton != NULL && s_windButton->command == 0x15;

    switch (button->command) {
    case 0x14: direction = 1; break;        // Fast forward
    case 0x15: direction = -1; break;       // Rewind
    case 0x16:                              // Play
    case 0x6E: direction = 0; break;        // Play/Pause
    case 0x18:                              // Pause
    case 0x19:                              // Stop
        KillTimer(g_hMain, TIMER_WIND);
        return FALSE;
    default: return FALSE;
    }
    if (g_settings.skip && direction != 0) {
        if (!PlaybackSkip(direction > 0 ? SKIP_FORWARD_MS : -SKIP_BACK_MS)) return FALSE;
        Log("remote: %s, skips", button->name);
        s_windButton = button;
        SetTimer(g_hMain, TIMER_WIND, SKIP_SHOW_MS, NULL);
        return TRUE;
    }
    if (!PlaybackWind(direction)) return FALSE;
    Log("remote: %s, for the player", button->name);
    if (direction == 0) {
        if (fBack) SetTimer(g_hMain, TIMER_WIND, SKIP_SHOW_MS, NULL);
        else KillTimer(g_hMain, TIMER_WIND);
        return TRUE;
    }
    s_windButton = button;
    QueuePress(button, FALSE);
    if (direction < 0) SetTimer(g_hMain, TIMER_WIND, WIND_BACK_MS, NULL);
    else if (PlaybackIsFile()) SetTimer(g_hMain, TIMER_WIND, WIND_SHOW_MS, NULL);
    else KillTimer(g_hMain, TIMER_WIND);
    return TRUE;
}

void InputWindTimer(void)
{
    BOOL fWinding = PlaybackWinding(), fBack = s_windButton->command == 0x15;

    if (!fWinding) KillTimer(g_hMain, TIMER_WIND);
    if (!SessionIsConnected() || !PlaybackPlaying() || !s_presses.empty()) return;
    if (!fWinding && PlaybackHasSpeeds()) {
        PlaybackIgnorePause();
        QueuePress(RemoteFindCommand(0x18), TRUE);
        QueuePress(RemoteFindCommand(0x16), TRUE);
    } else if (fWinding ? fBack || PlaybackWindingVideo() : fBack || g_settings.skip) QueuePress(s_windButton, TRUE);
}

static volatile BOOL s_fTest;

void InputTest(BOOL fTest) { s_fTest = fTest; }

static void Tested(const RemoteButton *button) { SetupTell(EVENT_BUTTON, button->name, button->driverKey == VK_BACK); }

BOOL InputTestKey(WPARAM key)
{
    static const struct { int key; const char *name; } KEYS[] = {
        { VK_UP, "Up, keyboard" }, { VK_DOWN, "Down, keyboard" }, { VK_LEFT, "Left, keyboard" }, { VK_RIGHT, "Right, keyboard" },
        { VK_RETURN, "Enter, keyboard" }, { VK_BACK, "Backspace, keyboard" }
    };
    int i;

    if (!s_fTest) return FALSE;
    for (i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++)
        if ((int)key == KEYS[i].key) SetupTell(EVENT_BUTTON, KEYS[i].name, key == VK_BACK);
    return TRUE;
}

// For this program, not for the PC
static BOOL PowerButton(const RemoteButton *button)
{
    if (button->command != REMOTE_POWER) return FALSE;
    if (OsdNoticeShown()) ExitMediaCenter();
    else OsdShowNotice();
    return TRUE;
}

void InputRemote(WPARAM what, LPARAM value)
{
    switch (what) {
    case REMOTE_BUTTON:
        if (s_fTest) Tested((const RemoteButton *)value);
        else if (Exclusive() && !PowerButton((const RemoteButton *)value) && !WindMedia((const RemoteButton *)value)) QueuePress((const RemoteButton *)value, FALSE);
        break;
    case REMOTE_UNKNOWN:
        Log("remote: button 0x%02lX is not known", (DWORD)value);
        break;
    case REMOTE_NO_HOOK:
        Log("ERROR remote: no keyboard hook (%lu), CE can take keys", (DWORD)value);
        break;
    case REMOTE_NO_RECEIVER:
        Log("remote: no infrared receiver (%lu)", (DWORD)value);
        break;
    case REMOTE_READY:
        Log("remote: %s ready", value == 0 ? "keyboard hook" : "infrared receiver");
        break;
    }
}

//------------------------------------------------------------------------------
// Keyboard and focus

// How long keys take: from the press, seen by KeysThread, to the next scene
// data. That data can have another reason, so this is a lower limit.
static volatile LONG s_keyTick;             // of the oldest key without an answer, or 0
static volatile LONG s_fPinged;
static DWORD s_keys, s_keySum, s_keyWorst, s_heldWorst;

void InputKeyAnswered(void)
{
    DWORD tick = (DWORD)InterlockedExchange((LONG *)&s_keyTick, 0), ms;

    if (tick == 0) return;
    ms = GetTickCount() - tick;
    if ((LONG)ms < 0) ms = 0;               // the tick is made odd, never 0
    s_keys++;
    s_keySum += ms;
    if (ms > s_keyWorst) s_keyWorst = ms;
}

void InputLogKeys(void)
{
    if (s_keys != 0) Log("keys: %lu answered, after %lu ms on average, %lu ms at most", s_keys, s_keySum / s_keys, s_keyWorst);
    if (s_keyTick != 0) Log("keys: one waiting for %lu ms", GetTickCount() - (DWORD)s_keyTick);
    if (s_heldWorst >= 100) Log("main thread: held up for %lu ms at most", s_heldWorst);
    s_keys = s_keySum = s_keyWorst = s_heldWorst = 0;
}

void InputPing(DWORD tick)
{
    if (GetTickCount() - tick > s_heldWorst) s_heldWorst = GetTickCount() - tick;
    InterlockedExchange((LONG *)&s_fPinged, 0);
}

static const char *Describe(HWND h, char *text)
{
    WCHAR name[40];

    name[0] = 0;
    if (h != NULL) GetClassName(h, name, 40);
    name[39] = 0;
    sprintf(text, "%p %ls", h, h == NULL ? L"none" : name);
    return text;
}

static HWND s_hControlFocus;        // the control's input window

// It may not have had the focus yet: the setup screens have it until the session is shown
static HWND FindInput(HWND hParent)
{
    WCHAR name[40];
    HWND h, hFound;

    for (h = hParent != NULL ? GetWindow(hParent, GW_CHILD) : NULL; h != NULL; h = GetWindow(h, GW_HWNDNEXT)) {
        if (GetClassName(h, name, 40) != 0 && wcscmp(name, L"IHWindowClass") == 0) return h;
        hFound = FindInput(h);
        if (hFound != NULL) return hFound;
    }
    return NULL;
}

// The keyboard belongs to the RDP control. When this or another window gets it
// instead, give it back.
void InputCheckFocus(HWND hView)
{
    static HWND s_hLastFocus, s_hLastFront;
    static BOOL s_fKnown;
    HWND focus = GetFocus(), front = GetForegroundWindow();
    WCHAR name[40];
    char a[80], b[80];

    if (SetupShown()) {
        if (front != g_hMain) SetForegroundWindow(g_hMain);
        if (GetFocus() != g_hMain) SetFocus(g_hMain);       // the RDP control takes it when it connects
        return;
    }
    if (!s_fKnown || focus != s_hLastFocus || front != s_hLastFront) {
        Log("focus: %s; foreground: %s; main window %p", Describe(focus, a), Describe(front, b), g_hMain);
        s_fKnown = TRUE;
        s_hLastFocus = focus;
        s_hLastFront = front;
    }
    if (focus != NULL && hView != NULL && IsChild(hView, focus)) {
        if (focus != s_hControlFocus && GetClassName(focus, name, 40) != 0 && wcscmp(name, L"IHWindowClass") == 0)
            s_hControlFocus = focus;
        if (front == g_hMain) return;
    }
    if (!SessionIsConnected()) return;
    if (s_hControlFocus == NULL || !IsWindow(s_hControlFocus)) s_hControlFocus = FindInput(hView);
    if (s_hControlFocus == NULL) return;
    if (front != g_hMain) {
        if (!Exclusive()) return;
        Log("focus: taking the foreground back");
        SetForegroundWindow(g_hMain);
    } else {
        Log("focus: back to the RDP control");
    }
    SetFocus(s_hControlFocus);
}

static BOOL Pressed(int key)
{
    return s_remote.Down(key);
}

// Asks the keyboard itself, so that this works whatever the other threads and
// the focus do
static DWORD WINAPI KeysThread(LPVOID)
{
    static const int KEYS[] = { VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN, VK_RETURN, VK_BACK };
    BOOL fScroll = FALSE, fNow, fKey = FALSE;
    int i;

    while (!s_fExitKeys && !s_remote.ExitPressed() && (!Pressed(VK_CONTROL) || !Pressed(VK_MENU) || !Pressed('Q'))) {
        fNow = Pressed(VK_SCROLL);
        if (fNow && !fScroll) g_plane.Show(!g_plane.Visible());
        fScroll = fNow;
        s_remote.Capture(Exclusive() ? s_hControlFocus : s_fTest ? g_hMain : NULL);
        fNow = FALSE;
        for (i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) if (Pressed(KEYS[i])) fNow = TRUE;
        if (fNow && !fKey && s_keyTick == 0) InterlockedExchange((LONG *)&s_keyTick, (LONG)(GetTickCount() | 1));
        fKey = fNow;
        if (InterlockedExchange((LONG *)&s_fPinged, 1) == 0 &&
            !PostMessage(g_hMain, WM_APP_PING, 0, (LPARAM)GetTickCount())) InterlockedExchange((LONG *)&s_fPinged, 0);
        if (WaitForSingleObject(s_hKeysEnd, KEYS_MS) != WAIT_TIMEOUT) return 0;
    }
    s_fExitKeys = TRUE;
    s_remote.Capture(NULL);
    g_plane.Show(false);
    PostMessage(g_hMain, WM_CLOSE, 0, 0);
    for (i = 0; i < EXIT_MS / KEYS_MS; i++) if (WaitForSingleObject(s_hKeysEnd, KEYS_MS) != WAIT_TIMEOUT) return 0;
    // Nobody reacts
    if (!HasDesktop()) StartAgain();
    LogWaitWritten(2000);
    TerminateProcess(GetCurrentProcess(), 1);
    return 0;
}

void InputExit(void) { s_fExitKeys = TRUE; }
BOOL InputExitAsked(void) { return s_fExitKeys; }

void InputStart(void)
{
    s_hKeysEnd = CreateEvent(NULL, TRUE, FALSE, NULL);
    s_hKeys = CreateThread(NULL, 0, KeysThread, NULL, 0, NULL);
    if (s_hKeys != NULL) SetThreadPriority(s_hKeys, THREAD_PRIORITY_ABOVE_NORMAL);
    SetTimer(g_hMain, TIMER_FOCUS, FOCUS_MS, NULL);
    if (!RegisterHotKey(g_hMain, HOTKEY_EXIT, MOD_CONTROL | MOD_ALT, 'Q')) Log("no hot key (%lu)", GetLastError());
}

void InputStop(void)
{
    SetEvent(s_hKeysEnd);
    if (s_hKeys != NULL) {
        WaitForSingleObject(s_hKeys, INFINITE);
        CloseHandle(s_hKeys);
    }
    CloseHandle(s_hKeysEnd);
}

void InputStartRemote(void) { s_remote.Start(g_hMain, WM_APP_REMOTE); }
void InputStopRemote(void) { s_remote.Stop(); }
