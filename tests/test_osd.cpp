/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_osd.cpp - tests for core\osd above core\scene. With a file name: saves a picture of it
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include <stdio.h>
#include "../core/scene.h"
#include "../core/osd.h"
#include "../platform/shared/gditext.h"

static int s_failed;

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

class Overlay : public RasterOverlay
{
public:
    Overlay() : level(6), muted(false), age(0), m_bar(&m_text) {}
    void Add(std::vector<RasterItem> *items, int width, int height) { m_bar.Add(items, width, height, level, muted, age); }
    int level;
    bool muted;
    unsigned long age;

private:
    GdiText m_text;
    VolumePanel m_bar;
};

static void Save(const char *name, const std::vector<unsigned int> &pixels, int width, int height)
{
    BITMAPFILEHEADER file = { 0x4D42, 0, 0, 0, sizeof(file) + sizeof(BITMAPINFOHEADER) };
    BITMAPINFOHEADER info = { sizeof(info), width, -height, 1, 32, 0, 0, 0, 0, 0, 0 };
    FILE *f = fopen(name, "wb");

    if (f == NULL) return;
    fwrite(&file, sizeof(file), 1, f);
    fwrite(&info, sizeof(info), 1, f);
    fwrite(&pixels[0], 4, pixels.size(), f);
    fclose(f);
}

static void TestAt(int width, int height, const char *name)
{
    Overlay overlay;                        // before the scene, which keeps its images
    Scene scene;
    std::vector<unsigned int> pixels((size_t)width * height), before;
    RasterFrame frame = { &pixels[0], width, height, width };
    RasterRect changed;
    size_t i;

    scene.SetOverlay(&overlay);
    overlay.age = OSD_VOLUME_MS;
    scene.Draw(&frame, true);
    CHECK(scene.Items() == 0);
    before = pixels;

    overlay.age = 0;
    changed = scene.Draw(&frame, false);
    CHECK(scene.Items() == 3 && !changed.Empty());
    CHECK(changed.left > width * 3 / 4 && changed.top > 0 && changed.right < width && changed.bottom < height / 4);
    if (name != NULL) Save(name, pixels, width, height);
    overlay.age = 1000;
    CHECK(scene.Draw(&frame, false).Empty());           // stands still
    CHECK(!scene.Layout(width, height) || scene.Items() == 3);
    for (i = 0; i < scene.ItemList().size(); i++) CHECK(!scene.ItemList()[i].bounds.Empty());

    overlay.level = 10;
    CHECK(!scene.Draw(&frame, false).Empty());
    CHECK(scene.ItemList()[1].width > scene.ItemList()[0].width * 0.45f && scene.ItemList()[1].width < scene.ItemList()[0].width * 0.5f);
    overlay.muted = true;
    CHECK(!scene.Draw(&frame, false).Empty() && scene.Items() == 3);
    if (name != NULL) Save((std::string(name) + "-muted.bmp").c_str(), pixels, width, height);
    overlay.muted = false;
    overlay.level = 0;                      // no bar, but the number
    scene.Draw(&frame, false);
    CHECK(scene.Items() == 2);

    overlay.age = OSD_VOLUME_MS - 100;
    CHECK(!scene.Draw(&frame, false).Empty() && scene.ItemList()[0].alpha < 0.5f);
    overlay.age = OSD_VOLUME_MS;
    CHECK(!scene.Draw(&frame, false).Empty() && scene.Items() == 0);
    CHECK(pixels == before);                // nothing is left behind
    scene.SetOverlay(NULL);
    CHECK(!scene.Layout(width, height));
}

class Notice : public RasterOverlay
{
public:
    Notice() : age(0), m_panel(&m_text, "Press the power button again", "to exit Media Center") {}
    void Add(std::vector<RasterItem> *items, int width, int height) { m_panel.Add(items, width, height, age); }
    unsigned long age;

private:
    GdiText m_text;
    NoticePanel m_panel;
};

static void TestNotice(int width, int height, const char *name)
{
    Notice notice;
    Scene scene;
    std::vector<unsigned int> pixels((size_t)width * height);
    RasterFrame frame = { &pixels[0], width, height, width };
    size_t i;

    scene.SetOverlay(&notice);
    scene.Draw(&frame, true);
    CHECK(scene.Items() == 3);
    for (i = 1; i < scene.Items(); i++) {       // the text is inside of the panel, and the lines do not touch
        const RasterItem &panel = scene.ItemList()[0], &line = scene.ItemList()[i];
        CHECK(line.x > panel.x + panel.width * 0.03f && line.x + line.width < panel.x + panel.width * 0.97f);
        CHECK(line.y > panel.y + panel.height * 0.06f && line.y + line.height < panel.y + panel.height * 0.94f);
    }
    CHECK(scene.ItemList()[0].bounds.right < width / 2);
    if (name != NULL) Save((std::string(name) + "-notice.bmp").c_str(), pixels, width, height);
    notice.age = OSD_NOTICE_MS;
    CHECK(!scene.Draw(&frame, false).Empty() && scene.Items() == 0);
    scene.SetOverlay(NULL);
}

int main(int argc, char **argv)
{
    TestAt(1280, 720, argc > 1 ? argv[1] : NULL);
    TestAt(1920, 1080, NULL);
    TestAt(848, 480, NULL);
    TestNotice(1280, 720, argc > 1 ? argv[1] : NULL);
    TestNotice(1920, 1080, NULL);
    TestNotice(848, 480, NULL);
    printf(s_failed ? "test_osd: %d check(s) FAILED\n" : "test_osd: passed\n", s_failed);
    return s_failed != 0;
}
