/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// lockit.cpp - the lock of the C++ library, for tools/build.py only: Visual Studio has it in
// its libcmt.lib for CE, which is not on this PC
//
#include <windows.h>
#include <yvals.h>

static CRITICAL_SECTION s_lock;
static volatile LONG s_state;               // 1: being made, 2: ready

_STD_BEGIN

_Lockit::_Lockit()
{
    if (s_state != 2) {                     // can come before the constructors of static objects
        if (InterlockedCompareExchange((LONG *)&s_state, 1, 0) == 0) {
            InitializeCriticalSection(&s_lock);
            InterlockedExchange((LONG *)&s_state, 2);
        } else while (s_state != 2) Sleep(1);
    }
    EnterCriticalSection(&s_lock);
}

_Lockit::~_Lockit()
{
    LeaveCriticalSection(&s_lock);
}

_STD_END
