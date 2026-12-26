/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_scene.cpp - tests for core\scene and core\raster with messages built
// here from [MS-RRSP2]
//
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include "../core/scene.h"

using std::string;

#define R       "Splash::Rendering::"
#define W       64
#define H       48
#define BLACK   0xFF000000u
#define RED     0xFFFF0000u
#define GREEN   0xFF00FF00u
#define WHITE   0xFFFFFFFFu

static int s_failed;

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

static string N(unsigned long v)
{
    string s;
    int i;

    for (i = 24; i >= 0; i -= 8) s += (char)(v >> i);
    return s;
}

static string F(float f)
{
    unsigned int v;

    memcpy(&v, &f, 4);
    return N(v);
}

class World : public SplashHost
{
public:
    Splash splash;
    Scene scene;
    std::vector<string> sent;
    int errors;
    std::vector<unsigned int> pixels;
    RasterFrame frame;
    bool started;

    World() : errors(0), pixels(W * H), started(false)
    {
        splash.Init(this, true);
        scene.Init(&splash, this);
        frame.pixels = &pixels[0];
        frame.width = frame.stride = W;
        frame.height = H;
        Visual(1, 0, 0, 0, W, H);
        Send("Xenon::HostWindow", 8, 0, N(1));
        scene.OnCreate(90, R "RenderBuilder");
    }
    void SendSplash(const string &data) { sent.push_back(data); }
    void OnSplashLog(const string &text) { if (text.compare(0, 5, "ERROR") == 0) errors++; }

    void Send(const string &name, long number, unsigned long subject, const string &body)
    {
        string m = string(12, '\0') + body;
        scene.OnMessage(R + name, number, subject, SplashArgs(m.data(), m.size(), true));
    }
    void Visual(unsigned long id, unsigned long parent, float x, float y, float w, float h, long order = 3)
    {
        scene.OnCreate(id, R "Visual");
        Send("Visual", 26, id, "");
        if (parent != 0) Send("Visual", 1, id, N(parent) + N(0) + N(order));
        Send("Visual", 20, id, F(x) + F(y) + F(0));
        Send("Visual", 18, id, F(w) + F(h) + F(0));
    }
    void Solid(unsigned long visual, unsigned long color)
    {
        Send("Xenon::XeDevice", 4, 0, N(90) + N(color) + F(0) + F(0) + F(-1) + F(-1));
        Send("Visual", 23, visual, N(90));
    }
    void Image(unsigned long id, unsigned long w, unsigned long h, const string &data)
    {
        string m = string(12, '\0') + N(id) + N(5) + N(w) + N(h) + N(w) + N(h) + N(w * 4) + N(0x00208888) + N(0) + N(0);
        scene.OnCreate(id, R "Surface");
        scene.OnImage(SplashArgs(m.data(), m.size(), true), data);
    }
    void DrawImage(unsigned long visual, unsigned long surface, float w, float h)
    {
        Send("Surface", 1, surface, N(90) + F(0) + F(0) + F(w) + F(h) + F(0) + F(0) + F(-1) + F(-1) + N(0));
        Send("Visual", 23, visual, N(90));
    }
    // The picture made of changes always has to be the same as a new one
    unsigned int At(int x, int y)
    {
        std::vector<unsigned int> full(W * H);
        RasterFrame all = frame;

        scene.Draw(&frame, !started);
        started = true;
        all.pixels = &full[0];
        scene.Draw(&all, true);
        CHECK(full == pixels);
        return pixels[y * W + x];
    }
    void Animation(unsigned long id, long property, unsigned long visual)
    {
        scene.OnCreate(id, R "Animation");
        Send("AnimationManager", property, 0, N(visual) + N(id));
        Send("Animation", 22, id, N(6) + N(1));
        Send("Animation", 27, id, N(2));
    }
    void Key(unsigned long id, unsigned long index, float time, float value)
    {
        Send("Animation", 23, id, N(index) + F(time));
        Send("Animation", 20, id, N(index) + F(value));
    }
    void KeyXY(unsigned long id, unsigned long index, float time, float x, float y)
    {
        Send("Animation", 23, id, N(index) + F(time));
        Send("Animation", 18, id, N(index) + F(x) + F(y) + F(0));
    }
};

static bool Near(unsigned int a, unsigned int b, int by)
{
    int i;

    for (i = 0; i < 32; i += 8) if (abs((int)((a >> i) & 255) - (int)((b >> i) & 255)) > by) return false;
    return true;
}

static void TestTree()
{
    World w;

    CHECK(w.At(5, 5) == BLACK);
    w.Visual(2, 1, 10, 10, 20, 20);
    w.Solid(2, RED);
    CHECK(w.At(10, 10) == RED && w.At(29, 29) == RED && w.At(30, 29) == BLACK && w.At(9, 10) == BLACK);
    w.Visual(3, 2, 5, 5, 5, 5);                 // relative to its parent, in front of it
    w.Solid(3, GREEN);
    CHECK(w.At(15, 15) == GREEN && w.At(20, 20) == RED);
    w.Visual(4, 1, 12, 12, 4, 4, 4);            // at the back of the list
    w.Solid(4, WHITE);
    CHECK(w.At(12, 12) == RED);
    w.Send("Visual", 1, 4, N(1) + N(2) + N(1));  // before (in front of) visual 2
    CHECK(w.At(12, 12) == WHITE);
    w.Send("Visual", 1, 4, N(1) + N(2) + N(2));
    CHECK(w.At(12, 12) == RED);
    w.Send("Visual", 8, 4, N(1));               // layer
    CHECK(w.At(12, 12) == WHITE);
    w.Send("Visual", 1, 1, N(3) + N(0) + N(3));  // no loops
    w.Send("Visual", 24, 4, N(0));
    CHECK(w.At(12, 12) == RED);
    w.Send("Visual", 6, 2, string("\x80\0\0\0", 4));    // alpha, also for children
    CHECK(Near(w.At(12, 12), 0xFF800000u, 1) && Near(w.At(15, 15), 0xFF008000u, 2 + 126));
    w.Send("Visual", 6, 2, string("\xFF\0\0\0", 4));
    w.Send("Visual", 12, 2, F(0.5f) + F(0.5f) + F(0));  // half the size around the centre
    w.Send("Visual", 16, 2, F(0.5f) + F(0.5f) + F(1));
    CHECK(w.At(14, 14) == BLACK && w.At(15, 15) == RED && w.At(24, 24) == RED && w.At(25, 25) == BLACK);
    w.Send("Visual", 16, 2, F(1) + F(1) + F(1));
    w.Send("Visual", 10, 2, F(0) + F(0) + F(1) + F(0.785398f));
    CHECK(w.At(10, 10) == BLACK && w.At(20, 8) == RED && w.At(7, 20) == RED && w.At(20, 33) == RED);
    w.scene.OnDestroy(2);                       // goes from the screen with its children
    CHECK(w.At(20, 20) == BLACK && w.scene.Visuals() == 3);
    CHECK(w.errors == 0);
}

static void TestImages()
{
    string data = N(0xFFFF0000u) + N(0xFF00FF00u) + N(0x80FFFFFFu) + N(0x00FFFFFFu), grid;
    int i, x, y;
    World w;

    w.Visual(2, 1, 8, 8, 2, 2);
    w.Image(10, 2, 2, data);
    w.DrawImage(2, 10, 2, 2);
    CHECK(w.At(8, 8) == RED && w.At(9, 8) == GREEN && Near(w.At(8, 9), 0xFF808080u, 1) && w.At(9, 9) == BLACK);
    w.scene.OnDestroy(10);                      // the visual still draws it
    CHECK(w.At(8, 8) == RED && w.scene.ImageBytes() == 16);
    w.Send("Visual", 18, 2, F(20) + F(20) + F(0));
    for (i = 0; i < 6; i++) {                   // the same with and without the scaled copy
        w.Send("Visual", 6, 2, string(1, (char)(255 - i * 20)) + string(3, '\0'));
        CHECK(Near(w.At(9, 9), 0xFF000000u | ((255 - i * 20) << 16), 2));
    }
    w.Send("Visual", 23, 2, N(90));             // the builder is empty now
    CHECK(w.At(9, 9) == BLACK && w.scene.ImageBytes() == 0);

    // Nine parts: red corners of 1 pixel, green in between
    for (y = 0; y < 3; y++) for (x = 0; x < 3; x++) grid += N(x == 1 || y == 1 ? GREEN : RED);
    w.Image(11, 3, 3, grid);
    w.Send("Surface", 0, 11, N(90) + F(1) + F(1) + F(1) + F(1) + F(0) + F(0) + F(-1) + F(-1));
    w.Send("Visual", 23, 2, N(90));
    w.Send("Visual", 6, 2, string(4, '\xFF'));
    CHECK(w.At(8, 8) == RED && w.At(9, 8) == GREEN && w.At(26, 27) == GREEN && w.At(27, 27) == RED);

    // Fade: hidden left of 10, full from 14 on, and again to the right
    w.Solid(2, WHITE);
    w.scene.OnCreate(12, R "Gradient");
    w.Send("Gradient", 4, 12, F(0) + F(2) + N(0));
    w.Send("Gradient", 4, 12, F(1) + F(6) + N(0));
    w.Send("Gradient", 4, 12, F(1) + F(-4) + N(1));
    w.Send("Gradient", 4, 12, F(0) + F(0) + N(1));
    w.Send("Gradient", 2, 12, N(90));
    w.Solid(2, WHITE);
    CHECK(w.At(8, 20) == BLACK && Near(w.At(11, 20), 0xFF606060u, 2) && w.At(14, 20) == WHITE);
    CHECK(w.At(23, 20) == WHITE && Near(w.At(25, 20), 0xFFA0A0A0u, 2));
    w.Send("Gradient", 7, 12, N(0));            // mask: no effect, colours only, alpha again
    CHECK(w.At(8, 20) == WHITE && w.At(11, 20) == WHITE);
    w.Send("Gradient", 7, 12, N(0x00FFFFFFu));
    CHECK(w.At(8, 20) == BLACK && Near(w.At(11, 20), 0xFF606060u, 2) && w.At(14, 20) == WHITE);
    w.Animation(30, 3, 12);
    w.Send("Animation", 23, 30, N(0) + F(0));
    w.Send("Animation", 15, 30, N(0) + N(0x12345678u));
    w.Send("Animation", 13, 30, N(0));
    w.Send("Animation", 23, 30, N(1) + F(1));
    w.Send("Animation", 15, 30, N(1) + N(0));
    w.Send("Animation", 26, 30, "");
    w.scene.Tick(100);
    w.scene.Tick(600);
    CHECK(Near(w.At(8, 20), 0xFF808080u, 2));
    w.Send("Animation", 25, 30, "");
    CHECK(w.At(8, 20) == WHITE && w.scene.Playing() == 0);
    w.Send("Gradient", 7, 12, N(0xFF000000u));
    w.Send("Gradient", 9, 12, N(1));
    CHECK(w.At(8, 20) == WHITE && w.At(20, 8) == BLACK);
    w.scene.OnDestroy(2);
    w.Visual(2, 1, 0, 0, 20, 10);               // a fade from one visual to a later one
    w.Visual(3, 1, 0, 20, 20, 10);
    w.Visual(4, 1, 0, 30, 20, 5);
    w.Visual(5, 1, 0, 40, 20, 5);
    w.Send("Gradient", 9, 12, N(0));
    w.Send("Gradient", 1, 12, N(90));
    w.Send("Visual", 23, 2, N(90));
    w.Solid(3, WHITE);
    w.Send("Gradient", 0, 12, N(90));
    w.Send("Visual", 23, 4, N(90));
    w.Solid(5, WHITE);
    CHECK(w.At(0, 25) == BLACK && w.At(10, 25) == WHITE && w.At(0, 42) == WHITE);
    w.Send("Gradient", 2, 12, N(90));
    w.Solid(2, WHITE);
    w.Send("Visual", 10, 2, F(0) + F(0) + F(1) + F(0.3f));      // slanted
    w.At(0, 0);
    CHECK(w.errors == 0);
    w.Image(13, 2, 2, "short");
    CHECK(w.errors == 1);
}

static void TestAnimations()
{
    World w;

    w.Visual(2, 1, 0, 0, 10, 10);
    w.Solid(2, WHITE);
    w.Animation(20, 10, 2);
    w.Key(20, 0, 1.0f, 0.5f);
    w.Key(20, 1, 2.0f, 1.0f);
    w.Key(20, 2, 0.0f, 0.0f);                   // by time this is the first
    w.Send("Animation", 26, 20, "");
    CHECK(w.scene.Tick(5000) && w.At(1, 1) == BLACK);
    CHECK(w.scene.Tick(5500) && Near(w.At(1, 1), 0xFF404040u, 1));
    CHECK(w.scene.Tick(6000) && Near(w.At(1, 1), 0xFF808080u, 1));
    CHECK(w.sent.empty());
    CHECK(!w.scene.Tick(7100) && w.At(1, 1) == WHITE);
    CHECK(w.sent.size() == 1 && w.sent[0] == N(1) + N(0) + N(1) + N(0) + N(0) + N(20) +
        N(20) + N(0) + N(6) + N(20) + F(1));

    // Relative to where it is, linked to one that repeats for ever
    w.Animation(21, 8, 2);
    w.KeyXY(21, 0, 0, 0, 0);
    w.KeyXY(21, 1, 1, 20, 10);
    w.Send("Animation", 17, 21, N(0) + N(0));
    w.Send("Animation", 17, 21, N(1) + N(0));
    w.Animation(22, 8, 2);
    w.KeyXY(22, 0, 0, 40, 0);
    w.KeyXY(22, 1, 1, 50, 0);
    w.Send("Animation", 31, 22, N(0xFFFFFFFFu));
    w.Send("Animation", 0, 21, N(22));
    w.Send("Visual", 20, 2, F(4) + F(4) + F(0));
    w.Send("Animation", 26, 21, "");
    w.scene.Tick(10000);
    CHECK(w.At(4, 4) == WHITE && w.At(3, 4) == BLACK);
    w.scene.Tick(10500);
    CHECK(w.At(14, 9) == WHITE && w.At(13, 9) == BLACK);
    CHECK(w.scene.Tick(11000) && w.At(24, 14) == WHITE && w.At(23, 14) == BLACK);
    CHECK(w.sent.size() == 2);
    w.scene.Tick(11010);
    CHECK(w.At(40, 5) == WHITE);
    CHECK(w.scene.Tick(99510) && w.At(45, 5) == WHITE && w.At(44, 5) == BLACK);
    w.Send("Animation", 24, 22, N(1));          // back to the start
    CHECK(!w.scene.Tick(99520) && w.At(40, 5) == WHITE && w.sent.size() == 3);

    // The visual is gone while it is animated
    w.Send("Animation", 26, 22, "");
    w.scene.OnDestroy(2);
    w.scene.OnDestroy(22);
    CHECK(w.scene.Tick(100000) && w.At(40, 5) == BLACK);
}

static unsigned long s_random = 1;

static unsigned long Random(unsigned long n)
{
    s_random = (s_random * 1103515245 + 12345) & 0x7FFFFFFF;
    return (s_random >> 8) % n;
}

// Any messages in any order: no crash, and changes always add up to the whole
static void TestRandom()
{
    static const char *names[] = { "Visual", "Surface", "Gradient", "Animation", "RenderBuilder", "AnimationManager",
        "Xenon::XeDevice", "WaitCursor", "Xenon::HostWindow" };
    static const float values[] = { 0, 1, -1, 0.5f, 2, 10, 33.3f, -20, 60, 1000, 1e8f, -1e8f, 1e-8f, 3.14f };
    static const char *classes[] = { "Visual", "Surface", "Gradient", "Animation", "RenderBuilder" };
    World w;
    int i, k;

    for (i = 0; i < 40000; i++) {
        unsigned long id = 2 + Random(60);
        string body;
        k = (int)Random(100);
        if (k < 5) w.scene.OnCreate(id, string(R) + classes[Random(5)]);
        else if (k < 6) w.scene.OnDestroy(id);
        else if (k < 8) w.Image(id, 4, 4, string(64, (char)Random(256)));
        else {
            for (k = (int)Random(10); k > 0; k--)
                body += Random(3) == 0 ? N(1 + Random(90)) : Random(3) == 0 ? N(Random(5)) : F(values[Random(14)]);
            w.Send(names[Random(9)], (long)Random(35), id, body);
        }
        if (i % 20 == 0) {
            w.scene.Tick((unsigned long)i * 7);
            w.At(0, 0);
            w.scene.Describe();
        }
    }
}

// A source size of -1 is the whole image
static void TestWholeImage()
{
    World w;
    string data;
    int x, y;

    for (y = 0; y < 8; y++) for (x = 0; x < 8; x++) data += N(y < 4 ? (x < 4 ? 0 : RED) : GREEN);
    w.Visual(2, 1, 10, 10, 16, 16);
    w.Image(50, 8, 8, data);
    w.DrawImage(2, 50, -1, -1);
    CHECK(w.At(11, 11) == BLACK && w.At(24, 11) == RED && w.At(11, 24) == GREEN && w.At(24, 24) == GREEN);
    w.Send("Surface", 1, 50, N(90) + F(4) + F(0) + F(-1) + F(4) + F(0) + F(0) + F(-1) + F(-1) + N(0));
    w.Send("Visual", 23, 2, N(90));
    CHECK(w.At(11, 11) == RED && w.At(24, 24) == RED);
}

static string Around(float x, float y, float z, float angle)
{
    return F(x) + F(y) + F(z) + F(angle);
}

// Tilted visuals: x goes right, y down, z away from the viewer
// A video lies below the frame. Media Center draws it when it knows the size.
static void TestVideo()
{
    RasterRect area, source;
    World w;

    w.Solid(1, RED);
    w.Send("Xenon::XeDevice", 7, 0, N(5) + N(6) + N(9));        // callback, context, pool
    w.Send("Xenon::XeDevice", 7, 0, N(5) + N(6) + N(8));
    w.scene.OnCreate(10, R "Surface");
    w.Send("VideoPool", 1, 9, N(10));
    w.scene.OnCreate(11, R "Surface");
    w.Send("VideoPool", 1, 8, N(11));
    w.Send("DynamicSurfaceFactory", 2, 0, N(1) + N(0) + N(0) + N(11) + N(8));   // the desktop
    w.scene.SetVideo(640, 480);
    CHECK(w.sent.empty());
    w.Send("DynamicSurfaceFactory", 1, 0, N(2) + N(0) + N(0) + N(10) + N(9));
    CHECK(w.sent.size() == 1 && w.sent[0] == N(1) + N(0) + N(6) + N(0) + N(0) + N(44) +
        N(44) + N(1) + N(5) + N(9) + N(640) + N(480) + N(640) + N(480) + N(0) + N(1) + N(0));
    w.scene.SetVideo(640, 480);
    CHECK(w.sent.size() == 1);
    w.scene.SetVideo(0, 0);
    CHECK(w.sent.size() == 2 && w.sent[1].substr(24) == N(44) + N(1) + N(5) + N(9) + N(0) + N(0) + N(1) + N(1) +
        N(0) + N(1) + N(0));

    w.Visual(2, 1, 8, 4, 20, 10);
    w.DrawImage(2, 10, 640, 480);
    w.Visual(3, 1, 10, 6, 2, 2);                // in front of it
    w.Solid(3, GREEN);
    CHECK(w.At(8, 4) == BLACK && w.At(10, 6) == GREEN && !w.scene.VideoArea(&area, &source));
    w.scene.SetVideo(640, 480);
    CHECK(w.sent.size() == 3);
    CHECK(w.At(8, 4) == 0 && w.At(27, 13) == 0 && w.At(28, 13) == RED && w.At(10, 6) == GREEN);
    CHECK(w.scene.VideoArea(&area, &source) && area == RasterRect(8, 4, 28, 14) && source == RasterRect(0, 0, 640, 480));
    w.Send("Visual", 20, 2, F(-5) + F(4) + F(0));               // the area is not clipped
    CHECK(w.At(0, 4) == 0 && w.At(15, 4) == RED && w.scene.VideoArea(&area, &source) && area == RasterRect(-5, 4, 15, 14));
    w.Send("Visual", 20, 2, F(8) + F(4) + F(0));
    w.Send("Visual", 6, 2, string("\x80\0\0\0", 4));
    CHECK(Near(w.At(8, 4), 0x7F7F0000u, 2) && w.At(10, 6) == GREEN);     // half of it is still there
    w.scene.SetVideo(0, 0);
    CHECK(Near(w.At(8, 4), 0xFF7F0000u, 2) && !w.scene.VideoArea(&area, &source));

    w.scene.SetVideo(640, 480);
    w.Send("Visual", 6, 2, string(4, '\xFF'));
    w.DrawImage(2, 11, 20, 10);                 // the desktop stays black
    CHECK(w.At(8, 4) == BLACK && !w.scene.VideoArea(&area, &source));
    w.scene.OnDestroy(9);
    w.scene.SetVideo(320, 240);                 // nobody to tell
    CHECK(w.sent.size() == 5);
}

static void TestSpace()
{
    World w;
    int x, y, wide[2] = { 0, 0 }, rows = 0, red, green;
    string data;

    w.Visual(2, 1, 12, 4, 40, 40);
    w.Send("Visual", 12, 2, F(0.5f) + F(0.5f) + F(0));
    w.Solid(2, RED);
    w.Send("Visual", 10, 2, Around(1, 0, 0, 1.0f));
    CHECK(w.At(32, 24) == RED && w.At(32, 5) == BLACK && w.At(32, 42) == BLACK);
    for (y = 0; y < H; y++) if (w.pixels[y * W + 32] == RED) rows++;
    CHECK(rows >= 20 && rows <= 24);                    // 40 * cos 1 = 21.6
    for (x = 0; x < W; x++) {
        if (w.pixels[15 * W + x] == RED) wide[0]++;
        if (w.pixels[32 * W + x] == RED) wide[1]++;
    }
    CHECK(wide[0] > 41 && wide[1] < 39 && wide[1] > 25);        // the lower edge went away
    w.Send("Visual", 10, 2, Around(-1, 0, 0, -1.0f));
    for (x = red = 0, w.At(0, 0); x < W; x++) if (w.pixels[15 * W + x] == RED) red++;
    CHECK(red == wide[0]);                              // the same rotation
    w.Send("Visual", 10, 2, Around(0, 1, 0, 1.0f));     // sideways
    CHECK(w.At(32, 24) == RED && w.At(13, 24) == BLACK && w.At(50, 24) == BLACK && w.At(32, 5) == RED);

    // Edge-on nothing is left, on the way back the image is complete
    for (y = 0; y < 8; y++) for (x = 0; x < 8; x++) data += N(x < 4 ? RED : GREEN);
    w.Image(50, 8, 8, data);
    w.DrawImage(2, 50, 8, 8);
    w.Animation(20, 5, 2);
    w.Send("Animation", 23, 20, N(0) + F(0));
    w.Send("Animation", 11, 20, N(0) + Around(1, 0, 0, 1.5707963f));
    w.Send("Animation", 23, 20, N(1) + F(1));
    w.Send("Animation", 11, 20, N(1) + Around(0, 0, 1, 0));
    w.Send("Animation", 26, 20, "");
    w.scene.Tick(1000);
    w.At(0, 0);
    for (x = red = 0; x < W * H; x++) if (w.pixels[x] != BLACK) red++;
    CHECK(red < 60);
    w.scene.Tick(1500);
    w.At(0, 0);
    for (x = red = green = 0; x < W * H; x++) {
        if (w.pixels[x] == RED) red++;
        if (w.pixels[x] == GREEN) green++;
    }
    CHECK(red > 300 && green > 300 && abs(red - green) < 60);
    CHECK(w.At(20, 24) == RED && w.At(44, 24) == GREEN && w.At(20, 6) == BLACK);
    w.scene.Tick(2000);
    CHECK(w.At(13, 5) == RED && w.At(50, 42) == GREEN);

    // Farther away is smaller; behind the viewer is invisible
    w.Solid(2, RED);
    w.Send("Visual", 20, 2, F(12) + F(4) + F(96));      // eye 4 * half of 48
    CHECK(w.At(32, 24) == RED && w.At(20, 24) == BLACK && w.At(24, 24) == RED);
    w.Send("Visual", 20, 2, F(12) + F(4) + F(-200));
    CHECK(w.At(32, 24) == BLACK);
    w.Send("Visual", 20, 2, F(12) + F(4) + F(0));
    CHECK(w.At(13, 5) == RED);
}

// What another renderer gets
static void TestLayout()
{
    World w;
    std::vector<unsigned int> pixels(W * H, 0x12345678);
    RasterFrame frame = w.frame;
    string data;
    int i;

    w.Visual(2, 1, 4, 4, 20, 20);
    w.Solid(2, RED);
    for (i = 0; i < 4; i++) data += N(GREEN);
    w.Image(50, 2, 2, data);
    w.Image(51, 2, 2, data);
    w.Visual(3, 1, 10, 10, 30, 30);
    w.DrawImage(3, 50, 2, 2);
    CHECK(w.scene.Layout(W, H));
    CHECK(!w.scene.Layout(W, H));
    CHECK(w.scene.ItemList().size() == 2 && w.scene.ItemList()[0].image == NULL);
    CHECK(w.scene.ItemList()[1].image != NULL && w.scene.ItemList()[1].bounds == RasterRect(10, 10, 40, 40));
    w.Send("Visual", 20, 3, F(11) + F(10) + F(0));
    CHECK(w.scene.Layout(W, H) && !w.scene.Layout(W, H));
    i = (int)w.scene.ItemList()[1].image->id;
    w.DrawImage(3, 51, 2, 2);                           // the same pixels, but another image
    CHECK(w.scene.Layout(W, H) && (int)w.scene.ItemList()[1].image->id != i);
    frame.pixels = &pixels[0];
    w.scene.Render(&frame);
    w.At(0, 0);
    CHECK(pixels == w.pixels);
    CHECK(pixels[12 * W + 12] == GREEN && pixels[5 * W + 5] == RED && pixels[0] == w.scene.Background());
}

int main()
{
    TestLayout();
    TestTree();
    TestSpace();
    TestVideo();
    TestWholeImage();
    TestImages();
    TestAnimations();
    TestRandom();
    printf(s_failed ? "test_scene: %d check(s) FAILED\n" : "test_scene: passed\n", s_failed);
    return s_failed != 0;
}
