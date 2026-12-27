/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// setuptest.cpp - pimcx -setuptest: the example pages of core/ui on the screen, see app.h
//
// The pages belong to a thread of their own, as everything that uses OpenGL ES. The remote's
// arrows, OK and Back come as keys from CEonPi's cir.dll.
//
#define _CRT_SECURE_NO_DEPRECATE
#include "app.h"
#include <stdio.h>
#include <vector>
#include "../platform/ce/glrender.h"
#include "../platform/shared/gditext.h"
#include "../platform/shared/uiexample.h"

#define REPORT_MS   5000
#define CHARACTER   0x100
#define ESCAPE      27

static HANDLE s_hThread, s_hEnd, s_hKey;
static CRITICAL_SECTION s_lock;             // for s_keys
static std::vector<int> s_keys;             // UiKey, or CHARACTER and one
static HWND s_hWindow;

static void Report(DWORD frames, double sum, double worst, double layout, double draw, const GlStats &gl)
{
    char text[200];

    _snprintf(text, sizeof(text) - 1, "%lu frames, %.1f frames/s, longest gap %.1f ms; layout at most %.1f ms, draw at most %.1f ms; %lu draw calls, %lu uploads, %lu KB of textures",
        frames, sum > 0 ? frames * 1000 / sum : 0, worst, layout, draw, gl.draws, gl.uploads, (DWORD)(gl.textureBytes / 1024));
    text[sizeof(text) - 1] = 0;
    LogPost("setup test: ", text);
}

static double Now(void)
{
    LARGE_INTEGER now, frequency;

    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return now.QuadPart * 1000.0 / frequency.QuadPart;
}

static DWORD WINAPI SetupThread(LPVOID)
{
    GlRender render;
    GdiText text;
    UiExample example(&text);
    HANDLE events[2];
    std::vector<int> keys;
    double last = 0, start, made, drawn, sum = 0, worst = 0, layout = 0, draw = 0;
    DWORD frames = 0, report = GetTickCount();
    bool moves = true;
    size_t i;

    if (!render.Open(s_hWindow, UI_WIDTH, UI_HEIGHT)) {
        LogPost("ERROR setup test: ", render.Error());
        PostMessage(g_hMain, WM_CLOSE, 0, 0);
        return 1;
    }
    events[0] = s_hEnd;
    events[1] = s_hKey;
    for (;;) {
        // While something moves, Present sets the pace
        if (WaitForMultipleObjects(2, events, FALSE, moves ? 0 : INFINITE) == WAIT_OBJECT_0) break;
        EnterCriticalSection(&s_lock);
        keys.swap(s_keys);
        s_keys.clear();
        LeaveCriticalSection(&s_lock);
        start = Now();
        example.Tick(GetTickCount());
        for (i = 0; i < keys.size(); i++) {
            if (keys[i] < CHARACTER) example.Key((UiKey)keys[i]);
            else if (example.Char((char)(keys[i] - CHARACTER))) {}
            else if (keys[i] == CHARACTER + ESCAPE) PostMessage(g_hMain, WM_CLOSE, 0, 0);
            else if (keys[i] >= CHARACTER + '1' && keys[i] < CHARACTER + '1' + EXAMPLE_FORGET) example.Go(keys[i] - CHARACTER - '1', 1);
        }
        moves = example.Tick(GetTickCount());
        if (example.ui.Layout(UI_WIDTH, UI_HEIGHT)) {
            made = Now();
            render.Draw(example.ui.ItemList(), example.ui.Background());
            drawn = Now();
            render.Present();
            if (made - start > layout) layout = made - start;
            if (drawn - made > draw) draw = drawn - made;
            if (last != 0) {
                frames++;
                sum += start - last;
                if (start - last > worst) worst = start - last;
            }
        }
        else if (moves) Sleep(1);
        last = moves ? start : 0;
        if (GetTickCount() - report >= REPORT_MS && frames != 0) {
            Report(frames, sum, worst, layout, draw, render.TakeStats());
            frames = 0;
            sum = worst = layout = draw = 0;
            report = GetTickCount();
        }
    }
    render.Close();
    return 0;
}

BOOL SetupTestStart(HWND hWindow)
{
    s_hWindow = hWindow;
    InitializeCriticalSection(&s_lock);
    s_hEnd = CreateEvent(NULL, TRUE, FALSE, NULL);
    s_hKey = CreateEvent(NULL, FALSE, FALSE, NULL);
    s_hThread = CreateThread(NULL, 0, SetupThread, NULL, 0, NULL);
    return s_hThread != NULL;
}

static void Queue(int key)
{
    EnterCriticalSection(&s_lock);
    s_keys.push_back(key);
    LeaveCriticalSection(&s_lock);
    SetEvent(s_hKey);
}

void SetupTestChar(WPARAM c)
{
    if (c >= 32 && c < 127) Queue(CHARACTER + (int)c);
}

void SetupTestKey(WPARAM key)
{
    UiKey k;

    switch (key) {
    case VK_UP: k = UI_KEY_UP; break;
    case VK_DOWN: k = UI_KEY_DOWN; break;
    case VK_LEFT: k = UI_KEY_LEFT; break;
    case VK_RIGHT: k = UI_KEY_RIGHT; break;
    case VK_RETURN: k = UI_KEY_ENTER; break;
    case VK_BACK: k = UI_KEY_BACK; break;
    case VK_ESCAPE: Queue(CHARACTER + ESCAPE); return;      // clears what is entered, or ends
    default: return;
    }
    Queue(k);
}

void SetupTestStop(void)
{
    if (s_hThread == NULL) return;
    SetEvent(s_hEnd);
    WaitForSingleObject(s_hThread, INFINITE);
    CloseHandle(s_hThread);
    CloseHandle(s_hEnd);
    CloseHandle(s_hKey);
    s_hThread = NULL;
    DeleteCriticalSection(&s_lock);
}
