/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// setupui.cpp - the program's own screens (core/setupflow) on the window that covers the screen.
//
// They belong to a thread of their own, as everything that uses OpenGL ES. The window is lent:
// Media Center's picture (platform/ce/uiplane) draws on it, too, but only while this does not.
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include "app.h"
#include <stdio.h>
#include <vector>
#include "../core/raster.h"
#include "../platform/ce/glrender.h"
#include "../platform/ce/netdevice.h"
#include "../platform/shared/gditext.h"

#define IDLE_MS         500                 // for what changes by itself: SetupFlow::Tick
#define SOFTWARE_MS     150                 // between pictures
#define SHARP_WIDTH     1920                // with OpenGL ES, if the screen has as much; otherwise UI_WIDTH, UI_HEIGHT
#define SHARP_HEIGHT    1080
#define AUDIO_KEY       L"Drivers\\BuiltIn\\VcAudio"     // CEonPi's driver reads it for every sound
#define AUDIO_VALUE     L"Destination"      // 0 automatic, 1 jack, 2 HDMI

struct Item
{
    enum { EVENT, KEY, CHARACTER } kind;
    int value, code;
    std::string text;
};

static HANDLE s_hThread, s_hEnd, s_hItem, s_hHidden;
static CRITICAL_SECTION s_lock;             // for the next three
static std::vector<Item> s_items;
static std::string s_pc;
static volatile BOOL s_fShow;
static HWND s_hWindow;

//------------------------------------------------------------------------------
// What the pages want to know and do

static std::string Copy(const std::string &s) { return std::string(s.data(), s.size()); }  // CE's strings may share their memory

class CSetupDevice : public SetupDevice
{
public:
    CSetupDevice() : m_network(g_hMain, WM_APP_NETWORK) {}
    NetworkDevice *Network() { return &m_network; }

    SetupSettings Settings()
    {
        SetupSettings s;
        DWORD output = 0, size = sizeof(output);
        HKEY key;

        s.output = SOUND_FIXED;
        if (RegOpenKeyEx(HKEY_LOCAL_MACHINE, AUDIO_KEY, 0, 0, &key) == ERROR_SUCCESS) {
            RegQueryValueEx(key, AUDIO_VALUE, NULL, NULL, (BYTE *)&output, &size);
            RegCloseKey(key);
            s.output = output == 1 ? SOUND_JACK : output == 2 ? SOUND_HDMI : SOUND_AUTOMATIC;
        }
        s.menuSounds = g_settings.sounds != FALSE;
        s.graphics = g_settings.opengl != FALSE;
        s.lines = g_settings.height;
        s.skipKeys = g_settings.skip != FALSE;
        s.autoConnect = g_settings.connect != FALSE;
        return s;
    }

    void SetSettings(const SetupSettings &s)
    {
        DWORD output = s.output == SOUND_JACK ? 1 : s.output == SOUND_HDMI ? 2 : 0;
        HKEY key;

        if (s.output != SOUND_FIXED && RegOpenKeyEx(HKEY_LOCAL_MACHINE, AUDIO_KEY, 0, 0, &key) == ERROR_SUCCESS) {
            RegSetValueEx(key, AUDIO_VALUE, 0, REG_DWORD, (const BYTE *)&output, sizeof(output));
            RegCloseKey(key);
            RegFlushKey(HKEY_LOCAL_MACHINE);
        }
        g_settings.sounds = s.menuSounds;
        g_settings.opengl = s.graphics;
        if (s.lines != g_settings.height) {
            g_settings.height = s.lines;
            g_settings.width = s.lines == 480 ? 848 : s.lines * 16 / 9;     // a multiple of 8
        }
        g_settings.skip = s.skipKeys;
        g_settings.connect = s.autoConnect;
        if (!WriteChoices()) LogPost("ERROR ", "cannot write settings.ini");
    }

    std::string Pc()
    {
        std::string pc;

        EnterCriticalSection(&s_lock);
        pc = Copy(s_pc);
        LeaveCriticalSection(&s_lock);
        return pc;
    }

    std::string About()
    {
        MEMORYSTATUS memory;
        char text[64];
        std::string about = "PiMCX, Media Center Extender\nVersion of " __DATE__;

        memory.dwLength = sizeof(memory);
        GlobalMemoryStatus(&memory);
        sprintf(text, "\nMemory: %lu MB", (DWORD)((memory.dwTotalPhys + 512 * 1024) / (1024 * 1024)));
        return about + text;
    }

    std::string Screen()
    {
        char text[32];

        sprintf(text, "%d x %d", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
        return text;
    }

    bool CanExit() { return HasDesktop() != FALSE; }
    void Do(SetupAction action) { PostMessage(g_hMain, WM_APP_SETUP, action, 0); }

private:
    CeNetwork m_network;
};

//------------------------------------------------------------------------------
// Drawing

// Without OpenGL ES, a few pictures a second
class CSoftware
{
public:
    void Draw(HWND window, const Ui &ui)
    {
        RasterFrame frame;
        RasterRect all(0, 0, UI_WIDTH, UI_HEIGHT);
        BITMAPINFO info;
        HDC dc;
        size_t i;

        m_pixels.resize(UI_WIDTH * UI_HEIGHT);
        frame.pixels = &m_pixels[0];
        frame.width = frame.stride = UI_WIDTH;
        frame.height = UI_HEIGHT;
        RasterFill(&frame, all, ui.Background());
        for (i = 0; i < ui.ItemList().size(); i++) RasterDraw(&frame, all, ui.ItemList()[i], &m_scratch);
        memset(&info, 0, sizeof(info));
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = UI_WIDTH;
        info.bmiHeader.biHeight = -UI_HEIGHT;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        dc = GetDC(window);
        StretchDIBits(dc, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), 0, 0, UI_WIDTH, UI_HEIGHT,
            &m_pixels[0], &info, DIB_RGB_COLORS, SRCCOPY);
        ReleaseDC(window, dc);
    }

private:
    std::vector<unsigned int> m_pixels;
    RasterScratch m_scratch;
};

// While something moves
struct Pace
{
    DWORD frames, drawMs, worstMs, betweenMs, last;

    void Reset() { memset(this, 0, sizeof(*this)); }
    void Add(DWORD start, DWORD drawn, bool moves)
    {
        if (last != 0) {
            frames++;
            drawMs += drawn - start;
            if (drawn - start > worstMs) worstMs = drawn - start;
            betweenMs += start - last;
        }
        last = moves ? start : 0;
    }
    void Print()
    {
        char text[96];
        if (frames == 0 || betweenMs == 0) return;
        sprintf(text, "%.1f frames/s while something moves, %.1f ms to draw, at most %lu", frames * 1000.0 / betweenMs, (double)drawMs / frames, worstMs);
        LogPost("setup screens: ", text);
    }
};

static bool OpenGl(GlRender *render, Ui *ui, int *width, int *height)
{
    bool open = false;

    *width = SHARP_WIDTH;
    *height = SHARP_HEIGHT;
    if (g_settings.opengl && GetSystemMetrics(SM_CXSCREEN) >= *width && GetSystemMetrics(SM_CYSCREEN) >= *height) {
        open = render->Open(s_hWindow, *width, *height);
        if (!open) LogPost("setup screens: not in 1080p: ", render->Error());
    }
    if (!open) {
        *width = UI_WIDTH;
        *height = UI_HEIGHT;
        open = g_settings.opengl && render->Open(s_hWindow, *width, *height);
    }
    ui->SetScale((float)*height / UI_HEIGHT);
    return open;
}

static void Handle(SetupFlow *flow)
{
    std::vector<Item> items;
    size_t i;

    EnterCriticalSection(&s_lock);
    items.swap(s_items);
    LeaveCriticalSection(&s_lock);
    for (i = 0; i < items.size(); i++) {
        if (items[i].kind == Item::EVENT) flow->Event((SetupEvent)items[i].value, items[i].text, items[i].code);
        else if (!s_fShow) continue;
        else if (items[i].kind == Item::KEY) flow->Key((UiKey)items[i].value);
        else flow->Char((char)items[i].value);
    }
}

static DWORD WINAPI SetupThread(LPVOID)
{
    GdiText text;
    CSetupDevice device;
    SetupFlow flow(&text, &device);
    GlRender render;
    CSoftware software;
    RasterOverlay *osd = OsdNew();
    HANDLE events[2];
    bool open = false, gl = false, moves = false, again = false;
    DWORD opened = 0, start, drawn;
    int width = UI_WIDTH, height = UI_HEIGHT;
    Pace pace;

    pace.Reset();
    flow.ui.SetOverlay(osd);
    events[0] = s_hEnd;
    events[1] = s_hItem;
    for (;;) {
        // While something moves, Present sets the pace
        if (WaitForMultipleObjects(2, events, FALSE, !open ? INFINITE : !moves ? IDLE_MS : gl ? 0 : SOFTWARE_MS) == WAIT_OBJECT_0) break;
        if (s_fShow != (open ? TRUE : FALSE)) {
            if (open) {
                render.Close();
                pace.Print();
                pace.Reset();
            } else {
                opened = GetTickCount();
                gl = OpenGl(&render, &flow.ui, &width, &height);
                if (!gl) LogPost("the setup screens are drawn in software", g_settings.opengl ? std::string(": ") + render.Error() : std::string());
                again = true;
            }
            open = !open;
            if (!open) SetEvent(s_hHidden);
        }
        flow.Tick(GetTickCount());
        Handle(&flow);
        moves = flow.Tick(GetTickCount()) || OsdMoves();
        if (!open) continue;
        start = GetTickCount();
        if (flow.ui.Layout(width, height) || again) {
            if (gl) {
                render.Draw(flow.ui.ItemList(), flow.ui.Background());
                drawn = GetTickCount();
                render.Present();
            }
            else {
                software.Draw(s_hWindow, flow.ui);
                drawn = GetTickCount();
            }
            pace.Add(start, drawn, moves);
            again = false;
            if (opened != 0) {
                char ms[48];
                sprintf(ms, "%lu ms, %d x %d", GetTickCount() - opened, width, height);
                LogPost("setup screens shown after ", ms);
                opened = 0;
            }
        }
        else if (moves) Sleep(1);
    }
    if (open) render.Close();
    flow.ui.SetOverlay(NULL);
    delete osd;
    return 0;
}

//------------------------------------------------------------------------------
// From the main thread

BOOL SetupStart(HWND hWindow)
{
    s_hWindow = hWindow;
    InitializeCriticalSection(&s_lock);
    s_hEnd = CreateEvent(NULL, TRUE, FALSE, NULL);
    s_hItem = CreateEvent(NULL, FALSE, FALSE, NULL);
    s_hHidden = CreateEvent(NULL, FALSE, FALSE, NULL);
    s_hThread = CreateThread(NULL, 0, SetupThread, NULL, 0, NULL);
    return s_hThread != NULL;
}

void SetupStop(void)
{
    if (s_hThread == NULL) return;
    SetEvent(s_hEnd);
    WaitForSingleObject(s_hThread, INFINITE);
    CloseHandle(s_hThread);
    CloseHandle(s_hEnd);
    CloseHandle(s_hItem);
    CloseHandle(s_hHidden);
    s_hThread = NULL;
    s_fShow = FALSE;
    DeleteCriticalSection(&s_lock);
}

void SetupShow(BOOL fShow)
{
    if (s_hThread == NULL || fShow == s_fShow) return;
    s_fShow = fShow;
    SetEvent(s_hItem);
    if (!fShow) WaitForSingleObject(s_hHidden, INFINITE);       // the window is free
}

BOOL SetupShown(void) { return s_fShow; }
void SetupWake(void) { if (s_hThread != NULL) SetEvent(s_hItem); }

void SetupSetPc(const std::string &name)
{
    if (s_hThread == NULL) return;
    EnterCriticalSection(&s_lock);
    s_pc = Copy(name);
    LeaveCriticalSection(&s_lock);
}

static void Queue(const Item &item)
{
    if (s_hThread == NULL) return;
    EnterCriticalSection(&s_lock);
    s_items.push_back(item);
    s_items.back().text = Copy(item.text);
    LeaveCriticalSection(&s_lock);
    SetEvent(s_hItem);
}

void SetupTell(SetupEvent event, const std::string &text, int code)
{
    Item item;

    item.kind = Item::EVENT;
    item.value = event;
    item.code = code;
    item.text = text;
    Queue(item);
}

void SetupChar(WPARAM c)
{
    Item item;

    if ((c < 32 && c != 27) || c > 126) return;                 // 27, Esc, clears
    item.kind = Item::CHARACTER;
    item.value = (int)c;
    item.code = 0;
    Queue(item);
}

void SetupKey(WPARAM key)
{
    static const struct { int key; UiKey ui; } KEYS[] = {
        { VK_UP, UI_KEY_UP }, { VK_DOWN, UI_KEY_DOWN }, { VK_LEFT, UI_KEY_LEFT }, { VK_RIGHT, UI_KEY_RIGHT },
        { VK_RETURN, UI_KEY_ENTER }, { VK_BACK, UI_KEY_BACK }
    };
    Item item;
    int i;

    for (i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) {
        if ((int)key != KEYS[i].key) continue;
        item.kind = Item::KEY;
        item.value = KEYS[i].ui;
        item.code = 0;
        Queue(item);
    }
}
