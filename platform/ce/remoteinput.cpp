/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// remoteinput.cpp - keyboard and remote, see remoteinput.h
//
#include "remoteinput.h"
#include "../../bsp/include/cirapi.h"
#include "../../core/remote.h"

#define MCE_ADDRESS         0x800F04        // of the buttons of a Media Center remote
#define RECEIVER_WAIT_MS    250             // Stop takes this long at most
#define REPEAT_DELAY_MS     500
#define FRESH_MS            200             // from a button to the driver's key for it

// From CE's pwinuser.h, which the SDK does not have
#ifndef WH_KEYBOARD_LL
#define WH_KEYBOARD_LL      20
#endif
typedef LRESULT (CALLBACK *HOOK)(int code, WPARAM wParam, LPARAM lParam);
typedef HANDLE (WINAPI *SETHOOK)(int id, HOOK hook, HINSTANCE module, DWORD thread);
typedef LRESULT (WINAPI *NEXTHOOK)(HANDLE hook, int code, WPARAM wParam, LPARAM lParam);
typedef BOOL (WINAPI *UNHOOK)(HANDLE hook);
typedef struct { DWORD vkCode, scanCode, flags, time, dwExtraInfo; } HOOKKEY;

// What has been done with a key that is down; the same is done when it goes up
enum { KEY_UP, KEY_PASSED, KEY_POSTED, KEY_DROPPED };

static HWND s_window;
static UINT s_message;
static HANDLE s_hook;
static NEXTHOOK s_next;
static volatile BOOL s_end, s_hooked, s_exit;
static volatile HWND s_control;
static volatile BYTE s_keys[256];
// The hook's own view of the receiver
static HANDLE s_frames = INVALID_HANDLE_VALUE;
static CIR_GET_FRAME_IN s_frameIn;
static CIR_FRAME s_frame;

static HANDLE OpenReceiver(void)
{
    return CreateFile(CIR_DEVICE_NAME, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
}

static bool IsButton(const CIR_FRAME &frame)
{
    return frame.dwProtocol == CIR_PROTO_RC6_MCE && frame.dwAddress == MCE_ADDRESS;
}

// Whether cir.dll has just sent this key: the newest button is one for which it does
static bool FromRemote(DWORD key)
{
    static const RemoteButton *button;
    static DWORD tick;
    DWORD got;

    if (s_frames == INVALID_HANDLE_VALUE) return false;
    // Does not wait; fails when there are no more
    while (DeviceIoControl(s_frames, IOCTL_CIR_GET_FRAME, &s_frameIn, sizeof(s_frameIn), &s_frame, sizeof(s_frame),
        &got, NULL)) {
        s_frameIn.dwLastSeq = s_frame.dwSeq;
        if (!IsButton(s_frame)) continue;
        button = RemoteFindCommand(s_frame.dwCommand);
        tick = s_frame.dwTick;
    }
    return button != NULL && button->driverKey == key && GetTickCount() - tick < FRESH_MS;
}

static bool LeftToCe(DWORD key)
{
    switch (key) {
    case VK_SHIFT: case VK_CONTROL: case VK_MENU:
    case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL: case VK_LMENU: case VK_RMENU:
    case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
    case VK_VOLUME_MUTE: case VK_VOLUME_DOWN: case VK_VOLUME_UP:
        return true;
    }
    return false;
}

// To the RDP control: a message as its own hook makes it
static void Post(HWND control, const HOOKKEY *k, WPARAM message, bool up)
{
    DWORD scan = k->scanCode & 0xFF;

    if ((k->scanCode & 0xFF00) == 0xE000) scan |= 0x100;        // extended key
    if (GetAsyncKeyState(VK_MENU) & 0x8000) scan |= 0x2000;
    if (up) scan |= 0x8000;
    PostMessage(control, (UINT)message, k->vkCode, (LPARAM)((scan << 16) | 1));
}

static LRESULT CALLBACK KeyHook(int code, WPARAM wParam, LPARAM lParam)
{
    const HOOKKEY *k = (const HOOKKEY *)lParam;
    const RemoteButton *button;
    HWND control = s_control;
    BYTE what;
    bool up = wParam == WM_KEYUP || wParam == WM_SYSKEYUP;

    if (code == 0 && k->vkCode < 256) {                         // HC_ACTION
        what = s_keys[k->vkCode];
        if (up) s_keys[k->vkCode] = KEY_UP;
        else if (what == KEY_UP) {
            what = KEY_PASSED;
            if (k->vkCode == 'Q' && (s_keys[VK_CONTROL] || s_keys[VK_LCONTROL] || s_keys[VK_RCONTROL]) &&
                (s_keys[VK_MENU] || s_keys[VK_LMENU] || s_keys[VK_RMENU])) s_exit = TRUE;
            if (control != NULL && !LeftToCe(k->vkCode)) {
                button = RemoteFindKey(k->vkCode);
                what = KEY_POSTED;
                if (FromRemote(k->vkCode)) what = KEY_DROPPED;  // ReceiverThread sees to it
                else if (button != NULL) {
                    PostMessage(s_window, s_message, REMOTE_BUTTON, (LPARAM)button);
                    what = KEY_DROPPED;
                }
            }
            s_keys[k->vkCode] = what;
        }
        if (what == KEY_POSTED && control != NULL) Post(control, k, wParam, up);
        if (what == KEY_POSTED || what == KEY_DROPPED) return 1;
    }
    return s_next != NULL ? s_next(s_hook, code, wParam, lParam) : 0;
}

// A thread of its own: all keys wait for the hook, and the session's thread can be busy
DWORD WINAPI RemoteInput::HookThread(LPVOID)
{
    HMODULE core = GetModuleHandle(L"coredll.dll");
    SETHOOK set = (SETHOOK)GetProcAddress(core, L"SetWindowsHookExW");
    UNHOOK unhook = (UNHOOK)GetProcAddress(core, L"UnhookWindowsHookEx");
    MSG msg;

    PeekMessage(&msg, NULL, 0, 0, PM_NOREMOVE);     // creates the queue, for Stop
    s_next = (NEXTHOOK)GetProcAddress(core, L"CallNextHookEx");
    memset((void *)s_keys, 0, sizeof(s_keys));
    s_frames = OpenReceiver();
    s_frameIn.dwLastSeq = 1;                        // the oldest that is still there
    s_frameIn.dwTimeoutMs = 0;
    if (set != NULL && unhook != NULL) s_hook = set(WH_KEYBOARD_LL, KeyHook, GetModuleHandle(NULL), 0);
    if (s_hook == NULL) PostMessage(s_window, s_message, REMOTE_NO_HOOK, (LPARAM)GetLastError());
    else {
        s_hooked = TRUE;
        PostMessage(s_window, s_message, REMOTE_READY, 0);
        while (!s_end && GetMessage(&msg, NULL, 0, 0) > 0) DispatchMessage(&msg);
        s_hooked = FALSE;
        unhook(s_hook);
        s_hook = NULL;
    }
    if (s_frames != INVALID_HANDLE_VALUE) CloseHandle(s_frames);
    s_frames = INVALID_HANDLE_VALUE;
    return 0;
}

DWORD WINAPI RemoteInput::ReceiverThread(LPVOID)
{
    static CIR_FRAME frame;
    CIR_GET_FRAME_IN in = { 0, RECEIVER_WAIT_MS };
    const RemoteButton *button;
    HANDLE device = OpenReceiver();
    DWORD got, error, pressed = 0;

    if (device == INVALID_HANDLE_VALUE) {
        PostMessage(s_window, s_message, REMOTE_NO_RECEIVER, (LPARAM)GetLastError());
        return 0;
    }
    PostMessage(s_window, s_message, REMOTE_READY, 1);
    while (!s_end) {
        if (!DeviceIoControl(device, IOCTL_CIR_GET_FRAME, &in, sizeof(in), &frame, sizeof(frame), &got, NULL)) {
            error = GetLastError();
            if (error == ERROR_TIMEOUT) continue;
            PostMessage(s_window, s_message, REMOTE_NO_RECEIVER, (LPARAM)error);
            break;
        }
        in.dwLastSeq = frame.dwSeq;
        if (!IsButton(frame) || s_control == NULL) continue;
        button = RemoteFindCommand(frame.dwCommand);
        if ((frame.dwFlags & CIR_FLAG_REPEAT) == 0) pressed = frame.dwTick;
        else if (button == NULL || !button->repeats || frame.dwTick - pressed < REPEAT_DELAY_MS) continue;
        if (button == NULL) PostMessage(s_window, s_message, REMOTE_UNKNOWN, (LPARAM)frame.dwCommand);
        // Without the hook the driver's key arrives as well
        else if (button->codes[0] != 0 && (s_hooked || button->driverKey == 0))
            PostMessage(s_window, s_message, REMOTE_BUTTON, (LPARAM)button);
    }
    CloseHandle(device);
    return 0;
}

RemoteInput::RemoteInput() : m_hook(NULL), m_receiver(NULL), m_hookId(0)
{
}

void RemoteInput::Start(HWND window, UINT message)
{
    Stop();
    s_window = window;
    s_message = message;
    s_control = NULL;
    s_end = s_exit = FALSE;
    m_hook = CreateThread(NULL, 0, HookThread, NULL, 0, &m_hookId);
    if (m_hook != NULL) SetThreadPriority(m_hook, THREAD_PRIORITY_HIGHEST);
    m_receiver = CreateThread(NULL, 0, ReceiverThread, NULL, 0, NULL);
}

void RemoteInput::Stop()
{
    s_control = NULL;
    s_end = TRUE;
    if (m_hook != NULL) {
        // Repeated, in case the thread has no message queue yet
        do PostThreadMessage(m_hookId, WM_QUIT, 0, 0); while (WaitForSingleObject(m_hook, 50) == WAIT_TIMEOUT);
        CloseHandle(m_hook);
        m_hook = NULL;
    }
    if (m_receiver != NULL) {
        WaitForSingleObject(m_receiver, INFINITE);
        CloseHandle(m_receiver);
        m_receiver = NULL;
    }
}

void RemoteInput::Capture(HWND control)
{
    s_control = control;
}

bool RemoteInput::ExitPressed() const { return s_exit != FALSE; }

bool RemoteInput::Down(int key) const
{
    if (!s_hooked) return (GetAsyncKeyState(key) & 0x8000) != 0;
    switch (key) {
    case VK_SHIFT:   if (s_keys[VK_LSHIFT] || s_keys[VK_RSHIFT]) return true; break;
    case VK_CONTROL: if (s_keys[VK_LCONTROL] || s_keys[VK_RCONTROL]) return true; break;
    case VK_MENU:    if (s_keys[VK_LMENU] || s_keys[VK_RMENU]) return true; break;
    }
    return s_keys[key & 0xFF] != KEY_UP;
}
