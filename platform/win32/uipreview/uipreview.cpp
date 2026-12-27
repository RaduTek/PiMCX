/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// uipreview.cpp - shows core/ui on the PC, with example pages
//
// uipreview                 in a window: arrow keys, Enter, Backspace, Esc; 1-6: page
// uipreview -save folder    saves a picture (.bmp) of every page, and of a page and the light on their way
//
#define _CRT_SECURE_NO_DEPRECATE
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "../../shared/gditext.h"
#include "../../shared/uiexample.h"

static const char *const NAMES[EXAMPLES] = { "1-welcome", "2-network", "3-key", "4-done", "5-failed", "6-settings", "7-forget" };

static std::vector<unsigned int> s_pixels(UI_WIDTH * UI_HEIGHT);

static void Draw(Ui *ui)
{
    RasterFrame frame = { &s_pixels[0], UI_WIDTH, UI_HEIGHT, UI_WIDTH };
    RasterRect all(0, 0, UI_WIDTH, UI_HEIGHT);
    RasterScratch scratch;
    size_t i;

    RasterFill(&frame, all, ui->Background());
    for (i = 0; i < ui->ItemList().size(); i++) RasterDraw(&frame, all, ui->ItemList()[i], &scratch);
}

static BITMAPINFOHEADER Header(void)
{
    BITMAPINFOHEADER h;

    memset(&h, 0, sizeof(h));
    h.biSize = sizeof(h);
    h.biWidth = UI_WIDTH;
    h.biHeight = -UI_HEIGHT;
    h.biPlanes = 1;
    h.biBitCount = 32;
    h.biSizeImage = UI_WIDTH * UI_HEIGHT * 4;
    return h;
}

static bool SavePicture(Ui *ui, const char *folder, const char *name)
{
    char path[MAX_PATH];
    BITMAPFILEHEADER file;
    BITMAPINFOHEADER h = Header();
    FILE *f;
    bool ok;

    ui->Layout(UI_WIDTH, UI_HEIGHT);
    Draw(ui);
    memset(&file, 0, sizeof(file));
    file.bfType = 0x4D42;
    file.bfOffBits = sizeof(file) + sizeof(h);
    file.bfSize = file.bfOffBits + h.biSizeImage;
    _snprintf(path, MAX_PATH - 1, "%s\\%s.bmp", folder, name);
    path[MAX_PATH - 1] = 0;
    f = fopen(path, "wb");
    if (f == NULL) return false;
    ok = fwrite(&file, sizeof(file), 1, f) == 1 && fwrite(&h, sizeof(h), 1, f) == 1 &&
        fwrite(&s_pixels[0], 4, s_pixels.size(), f) == s_pixels.size();
    printf("%s: %u items\n", path, (unsigned)ui->ItemList().size());
    return fclose(f) == 0 && ok;
}

// Time passes, then a picture of what is there; name NULL: none
static bool After(UiExample *example, unsigned long *now, int ms, const char *folder, const char *name)
{
    int i;

    for (i = 0; i < ms; i += 50) example->Tick(*now += 50);
    return name == NULL || SavePicture(&example->ui, folder, name);
}

static void Keys(UiExample *example, UiKey key, int times)
{
    while (times-- > 0) example->Key(key);
}

static void Text(UiExample *example, const char *text) { while (*text != 0) example->Char(*text++); }

static int Save(const char *folder)
{
    GdiText text;
    UiExample example(&text);
    unsigned long now = 1000;
    char name[32];
    int i, k;
    bool ok = true;

    CreateDirectoryA(folder, NULL);
    for (i = 0; i < EXAMPLES; i++) {
        example.Tick(now);
        if (i == EXAMPLE_FORGET) example.ui.ShowDialog(example.Page(i));
        else example.Go(i, 1);
        if (i == EXAMPLE_KEY) ok = After(&example, &now, 100, folder, "x-page-moves") && ok;
        ok = After(&example, &now, 1000, folder, NAMES[i]) && ok;
        if (i == EXAMPLE_FAILED) {
            Keys(&example, UI_KEY_ENTER, 1);
            for (k = 0; k < 3; k++) {
                _snprintf(name, sizeof(name), "x-light-radio-%d", k);
                ok = After(&example, &now, 50, folder, name) && ok;
            }
        }
        if (i != EXAMPLE_TABS) continue;
        Keys(&example, UI_KEY_UP, 1);
        ok = After(&example, &now, 50, folder, "x-to-the-tabs") && ok;
        ok = After(&example, &now, 1000, folder, "6a-tabs-focused") && ok;
        Keys(&example, UI_KEY_RIGHT, 1);
        ok = After(&example, &now, 50, folder, "x-tab-moves") && ok;
        After(&example, &now, 1000, folder, NULL);
        // IP settings
        Keys(&example, UI_KEY_DOWN, 1);
        ok = After(&example, &now, 1000, folder, "6b-tabs-network") && ok;
        Keys(&example, UI_KEY_ENTER, 1);
        ok = After(&example, &now, 1000, folder, "n1-ip-automatic") && ok;
        Keys(&example, UI_KEY_DOWN, 1);
        Keys(&example, UI_KEY_ENTER, 1);
        Keys(&example, UI_KEY_DOWN, 1);
        ok = After(&example, &now, 1000, folder, "n2-ip-manual") && ok;
        Text(&example, "192.168.1");
        ok = After(&example, &now, 1000, folder, "n3-ip-typing") && ok;
        Keys(&example, UI_KEY_DOWN, 5);
        Keys(&example, UI_KEY_RIGHT, 1);
        Keys(&example, UI_KEY_ENTER, 1);
        ok = After(&example, &now, 1000, folder, "n4-ip-problem") && ok;
        Keys(&example, UI_KEY_ENTER, 1);
        Keys(&example, UI_KEY_BACK, 1);
        After(&example, &now, 1000, folder, NULL);
        // Wi-Fi
        Keys(&example, UI_KEY_DOWN, 1);
        Keys(&example, UI_KEY_ENTER, 1);
        ok = After(&example, &now, 1000, folder, "w1-searching") && ok;
        ok = After(&example, &now, 3000, folder, "w2-networks") && ok;
        Keys(&example, UI_KEY_ENTER, 1);
        After(&example, &now, 1000, folder, NULL);
        Keys(&example, UI_KEY_DOWN, 2);
        Keys(&example, UI_KEY_RIGHT, 3);
        Keys(&example, UI_KEY_ENTER, 1);
        ok = After(&example, &now, 1000, folder, "w3-password") && ok;
        Text(&example, "wrongpassword");
        example.Char(27);
        Keys(&example, UI_KEY_UP, 1);
        Text(&example, "wrongpassword");
        ok = After(&example, &now, 1000, folder, "w4-password-typed") && ok;
        Keys(&example, UI_KEY_ENTER, 1);
        ok = After(&example, &now, 1000, folder, "w5-connecting") && ok;
        ok = After(&example, &now, 2000, folder, "w6-wrong") && ok;
        Keys(&example, UI_KEY_ENTER, 1);
        Text(&example, "s");
        Keys(&example, UI_KEY_ENTER, 1);
        ok = After(&example, &now, 5000, folder, "w7-connected") && ok;
        Keys(&example, UI_KEY_ENTER, 1);
        ok = After(&example, &now, 1000, folder, "w8-tab-connected") && ok;
        // Light
        Keys(&example, UI_KEY_RIGHT, 1);
        Keys(&example, UI_KEY_ENTER, 1);
        for (k = 0; k < 6; k++) {
            _snprintf(name, sizeof(name), "x-light-%d", k);
            ok = After(&example, &now, 50, folder, name) && ok;
        }
        Keys(&example, UI_KEY_RIGHT, 1);
        Keys(&example, UI_KEY_DOWN, 7);
        ok = After(&example, &now, 1000, folder, "6c-tabs-scrolled") && ok;
    }
    return ok ? 0 : 1;
}

//------------------------------------------------------------------------------
// Window

static UiExample *s_example;

static LRESULT CALLBACK Proc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    PAINTSTRUCT ps;
    BITMAPINFO info;
    RECT rc;
    UiKey key;

    switch (msg) {
    case WM_TIMER:
        s_example->Tick(GetTickCount());
        if (s_example->ui.Layout(UI_WIDTH, UI_HEIGHT)) {
            Draw(&s_example->ui);
            InvalidateRect(hWnd, NULL, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
        switch (wParam) {
        case VK_UP: key = UI_KEY_UP; break;
        case VK_DOWN: key = UI_KEY_DOWN; break;
        case VK_LEFT: key = UI_KEY_LEFT; break;
        case VK_RIGHT: key = UI_KEY_RIGHT; break;
        case VK_RETURN: key = UI_KEY_ENTER; break;
        case VK_BACK: key = UI_KEY_BACK; break;
        case VK_ESCAPE:
            if (!s_example->Char(27)) DestroyWindow(hWnd);
            return 0;
        default:
            return 0;
        }
        s_example->Key(key);
        return 0;
    case WM_CHAR:
        if (wParam < 32 || wParam > 126 || s_example->Char((char)wParam)) return 0;
        if (wParam >= '1' && wParam < '1' + EXAMPLE_FORGET) s_example->Go((int)wParam - '1', 1);
        return 0;
    case WM_PAINT:
        BeginPaint(hWnd, &ps);
        GetClientRect(hWnd, &rc);
        info.bmiHeader = Header();
        SetStretchBltMode(ps.hdc, HALFTONE);
        StretchDIBits(ps.hdc, 0, 0, rc.right, rc.bottom, 0, 0, UI_WIDTH, UI_HEIGHT, &s_pixels[0], &info, DIB_RGB_COLORS, SRCCOPY);
        EndPaint(hWnd, &ps);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hWnd, msg, wParam, lParam);
}

int main(int argc, char **argv)
{
    GdiText text;
    UiExample example(&text);
    WNDCLASSA wc;
    RECT rc = { 0, 0, UI_WIDTH, UI_HEIGHT };
    HWND hWnd;
    MSG msg;

    if (argc == 3 && strcmp(argv[1], "-save") == 0) return Save(argv[2]);
    s_example = &example;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = Proc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = "PiMcxUiPreview";
    if (!RegisterClassA(&wc)) return 1;
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    hWnd = CreateWindowA(wc.lpszClassName, "PiMCX setup preview", WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, wc.hInstance, NULL);
    if (hWnd == NULL) return 1;
    SetTimer(hWnd, 1, 15, NULL);
    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
