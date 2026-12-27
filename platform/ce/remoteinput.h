/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// remoteinput.h - takes the keyboard and the remote for Media Center alone, so
// that no key can start something in Windows CE or take the focus away
//
// Keyboard: a low-level hook takes all keys except shift, control, alt and the
// lock keys, which cannot do harm and whose state the RDP control asks CE for,
// and the volume keys. It posts them to the control's input window, as the
// control's own hook does. Keys that mean a button of the remote (core/remote.h)
// become that button.
// Remote: buttons are read from CIR1:. cir.dll also sends keys for them, but it
// queues the button first. So the hook finds out which keys come from there and
// drops them, whatever the driver's MceKeymap setting is.
//
#ifndef PIMCX_REMOTEINPUT_H
#define PIMCX_REMOTEINPUT_H

#include <windows.h>

// wParam of the message to the window
#define REMOTE_BUTTON       0       // lParam: const RemoteButton *, pressed (again while it is held)
#define REMOTE_UNKNOWN      1       // lParam: RC6 code of a button that is not in core/remote
#define REMOTE_NO_HOOK      2       // lParam: error; keys go where CE sends them
#define REMOTE_NO_RECEIVER  3       // lParam: error; CIR1: cannot be opened or read
#define REMOTE_READY        4       // lParam: 0 = the hook, 1 = the receiver

class RemoteInput
{
public:
    RemoteInput();
    ~RemoteInput() { Stop(); }
    void Start(HWND window, UINT message);  // one instance at a time
    void Stop();
    // The RDP control's input window. NULL: keyboard and remote belong to CE.
    void Capture(HWND control);
    // Whether a key (virtual key; VK_CONTROL and so on: any of the two) is down,
    // which CE does not know for keys that the hook takes
    bool Down(int key) const;
    // Ctrl+Alt+Q since Start, however short
    bool ExitPressed() const;

private:
    static DWORD WINAPI HookThread(LPVOID param);
    static DWORD WINAPI ReceiverThread(LPVOID param);

    HANDLE m_hook, m_receiver;
    DWORD m_hookId;
};

#endif
