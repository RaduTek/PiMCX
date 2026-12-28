/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// uipreview.cpp - shows core/ui on the PC, with example pages
//
// uipreview                 in a window: arrow keys, Enter, Backspace, Esc; 1-6: page
// uipreview -1080 ...       any of the others but -splash with the pixels of 1920 x 1080
// uipreview -splash file    makes the boot picture of os/PiMCX: the logo where the start screen has it, on black
// uipreview -save folder    saves a picture (.bmp) of every page, and of a page and the light on their way
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../shared/gditext.h"
#include "example.h"

static int s_width = UI_WIDTH, s_height = UI_HEIGHT;
static std::vector<unsigned int> s_pixels;

static void Draw(Ui *ui)
{
    RasterFrame frame = { &s_pixels[0], s_width, s_height, s_width };
    RasterRect all(0, 0, s_width, s_height);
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
    h.biWidth = s_width;
    h.biHeight = -s_height;
    h.biPlanes = 1;
    h.biBitCount = 32;
    h.biSizeImage = s_width * s_height * 4;
    return h;
}

static bool SavePicture(Ui *ui, const char *folder, const char *name)
{
    char path[MAX_PATH];
    BITMAPFILEHEADER file;
    BITMAPINFOHEADER h = Header();
    FILE *f;
    bool ok;

    ui->Layout(s_width, s_height);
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
static bool After(SetupFlow *flow, ExampleDevice *device, unsigned long *now, int ms, const char *folder, const char *name)
{
    int i;

    for (i = 0; i < ms; i += 50) {
        device->Tick(flow, *now += 50);
        flow->Tick(*now);
    }
    return name == NULL || SavePicture(&flow->ui, folder, name);
}

static void Text(SetupFlow *flow, const char *text) { while (*text != 0) flow->Char(*text++); }

// Keys: u d l r e b; numbers: wait that many times 100 ms; [name] a picture. After (: text up to )
static int Save(const char *folder)
{
    static const char *const WALK[] = {
        "9[s1-welcome]e5[s2-network]20[s3-key]", "K9[s4-paired]", "C9[c1-connecting]30[c2-no-answer]e30[c3-preparing]",
        "L9[c4-lost]", "le9[t1-extender]ddde9[d1-forget]b9", "uuuuu1[x-to-the-tabs]9[t1-extender-focus]r1[x-tab-moves]9d9[t2-network]",
        "e9[n1-ip-automatic]ded9[n2-ip-manual](192.168.1)9[n3-ip-typing]dddddre9[n4-ip-problem]9e9b9",
        "9[n5-back]r9[t3-sound]e1[x-light-0]1[x-light-1]1[x-light-2]9r9[t4-picture]r9[t5-remote]e9[r1-remote]", "B9[r2-remote-button]",
        "T9r9[t6-about]r9[t7-power]de9[d2-power-off]b9b9[h1-home]",
        "e0[b0-start]1[b0-start-moves]9[b1-connecting]15[b2-signing-in]20[b3-media-center]b9",
        "re9uuuuu9r9d9de9[w1-searching]30[w2-networks]e9(wrongpassword)9[w3-password]ddddddre9[w4-connecting]40[w5-wrong]"
    };
    GdiText text;
    ExampleDevice device;
    SetupFlow flow(&text, &device);
    unsigned long now = 1000;
    size_t i;
    bool ok = true;

    CreateDirectoryA(folder, NULL);
    flow.ui.SetScale((float)s_height / UI_HEIGHT);
    flow.Tick(now);
    device.Do(DO_PAIR);
    flow.Event(EVENT_START, "", 0);
    for (i = 0; i < sizeof(WALK) / sizeof(WALK[0]); i++) {
        const char *p = WALK[i], *end;
        for (; *p != 0; p++) {
            switch (*p) {
            case 'u': flow.Key(UI_KEY_UP); break;
            case 'd': flow.Key(UI_KEY_DOWN); break;
            case 'l': flow.Key(UI_KEY_LEFT); break;
            case 'r': flow.Key(UI_KEY_RIGHT); break;
            case 'e': flow.Key(UI_KEY_ENTER); break;
            case 'b': flow.Key(UI_KEY_BACK); break;
            case 'K': flow.Event(EVENT_KEY, "", 0); break;
            case 'C': device.pc = "LIVINGROOM-PC"; flow.Event(EVENT_CREDENTIALS, "", 0); break;
            case 'L': flow.Event(EVENT_ENDED, "", END_LOST); break;
            case 'B': flow.Event(EVENT_BUTTON, "Guide", 0); break;
            case 'T': flow.Event(EVENT_BUTTON, "Back", 1); flow.Event(EVENT_BUTTON, "Back", 1); break;
            case '(':
                end = strchr(p, ')');
                Text(&flow, std::string(p + 1, end).c_str());
                p = end;
                break;
            case '[':
                end = strchr(p, ']');
                ok = SavePicture(&flow.ui, folder, std::string(p + 1, end).c_str()) && ok;
                p = end;
                break;
            default:
                After(&flow, &device, &now, strtol(p, (char **)&end, 10) * 100, folder, NULL);
                p = end - 1;
                break;
            }
        }
    }
    return ok ? 0 : 1;
}

// The BSP shows it in the middle of the screen. Made for 1920 x 1080: as far below the middle as above it.
static int SaveSplash(const char *path)
{
    const int WIDTH = 1920, HEIGHT = 1080, TOP = 246, LEFT = 720, W = WIDTH - 2 * LEFT, H = HEIGHT - 2 * TOP;
    std::vector<unsigned int> pixels(WIDTH * HEIGHT);
    RasterFrame frame = { &pixels[0], WIDTH, HEIGHT, WIDTH };
    RasterRect all(0, 0, WIDTH, HEIGHT);
    RasterScratch scratch;
    BITMAPFILEHEADER file;
    BITMAPINFOHEADER h = Header();
    GdiText text;
    Ui ui(&text);
    UiPage page(UI_START, "", "");
    FILE *f;
    size_t i;
    int x, y;
    bool ok = true;

    // When its first page begins to appear, only the logo is there
    ui.Tick(1000);
    ui.Show(page, 1);
    ui.Layout(WIDTH, HEIGHT);
    RasterFill(&frame, all, ui.Background());
    for (i = 0; i < ui.ItemList().size(); i++) RasterDraw(&frame, all, ui.ItemList()[i], &scratch);
    h.biWidth = W;
    h.biHeight = H;                         // from the bottom
    h.biBitCount = 24;
    h.biSizeImage = W * 3 * H;              // W is a multiple of 4
    memset(&file, 0, sizeof(file));
    file.bfType = 0x4D42;
    file.bfOffBits = sizeof(file) + sizeof(h);
    file.bfSize = file.bfOffBits + h.biSizeImage;
    f = fopen(path, "wb");
    if (f == NULL) return 1;
    ok = fwrite(&file, sizeof(file), 1, f) == 1 && fwrite(&h, sizeof(h), 1, f) == 1;
    for (y = H - 1; y >= 0; y--) for (x = 0; x < W; x++)
        ok = fwrite(&pixels[(TOP + y) * WIDTH + LEFT + x], 3, 1, f) == 1 && ok;
    return fclose(f) == 0 && ok ? 0 : 1;
}

//------------------------------------------------------------------------------
// Window

static SetupFlow *s_flow;
static ExampleDevice *s_device;

static LRESULT CALLBACK Proc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    PAINTSTRUCT ps;
    BITMAPINFO info;
    RECT rc;
    UiKey key;

    switch (msg) {
    case WM_TIMER:
        s_device->Tick(s_flow, GetTickCount());
        s_flow->Tick(GetTickCount());
        if (s_device->exit) DestroyWindow(hWnd);
        else if (s_flow->ui.Layout(s_width, s_height)) {
            Draw(&s_flow->ui);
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
            if (!s_flow->Char(27)) DestroyWindow(hWnd);
            return 0;
        default:
            return 0;
        }
        if (s_device->inSession && key == UI_KEY_ENTER) {
            s_device->inSession = false;            // Media Center is closed
            s_flow->Event(EVENT_ENDED, "", END_CLOSED);
        }
        else if (s_device->test) s_flow->Event(EVENT_BUTTON, key == UI_KEY_BACK ? "Back" : key == UI_KEY_ENTER ? "OK" : "Arrow", key == UI_KEY_BACK);
        else s_flow->Key(key);
        return 0;
    case WM_CHAR:
        if (wParam < 32 || wParam > 126 || s_flow->Char((char)wParam)) return 0;
        if (wParam == 'p') s_flow->Event(EVENT_KEY, "", 0);         // the PC has accepted the key
        if (wParam == 'c') {                                        // its credentials
            s_device->pc = "LIVINGROOM-PC";
            s_flow->Event(EVENT_CREDENTIALS, "", 0);
        }
        return 0;
    case WM_PAINT:
        BeginPaint(hWnd, &ps);
        GetClientRect(hWnd, &rc);
        info.bmiHeader = Header();
        SetStretchBltMode(ps.hdc, HALFTONE);
        StretchDIBits(ps.hdc, 0, 0, rc.right, rc.bottom, 0, 0, s_width, s_height, &s_pixels[0], &info, DIB_RGB_COLORS, SRCCOPY);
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
    ExampleDevice device;
    SetupFlow flow(&text, &device);
    WNDCLASSA wc;
    RECT rc = { 0, 0, 0, 0 };
    HWND hWnd;
    MSG msg;

    if (argc > 1 && strcmp(argv[1], "-1080") == 0) {
        s_width = 1920;
        s_height = 1080;
        argc--;
        argv++;
    }
    s_pixels.resize(s_width * s_height);
    rc.right = s_width;
    rc.bottom = s_height;
    flow.ui.SetScale((float)s_height / UI_HEIGHT);
    if (argc == 3 && strcmp(argv[1], "-save") == 0) return Save(argv[2]);
    if (argc == 3 && strcmp(argv[1], "-splash") == 0) return SaveSplash(argv[2]);
    s_flow = &flow;
    s_device = &device;
    if (argc != 2 || strcmp(argv[1], "-new") != 0) device.pc = "LIVINGROOM-PC";
    device.Tick(&flow, GetTickCount());
    flow.Tick(GetTickCount());
    if (device.pc.empty()) device.Do(DO_PAIR);
    flow.Event(EVENT_START, "", 0);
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
