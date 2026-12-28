/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_ui.cpp - tests for core\ui: focus, options, dialogs and animations
//
#include <stdio.h>
#include "../core/ui.h"

static int s_failed, s_images;
static float s_scale = 1;                              // every test runs with 1 and 1.5
static int Pixels(int units) { return (int)(units * s_scale + 0.5f); }

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

// Letters are boxes, half as wide as high
class TestText : public UiText
{
public:
    RasterImage *Render(const std::string &text, int size, bool, int width)
    {
        RasterImage *image = new RasterImage;
        int all = (int)text.size() * size / 2;

        s_images++;
        image->width = all < width ? all : width;
        image->height = size * ((all + width - 1) / width);
        image->opaque = false;
        image->pixels.assign((size_t)image->width * image->height, 0xFFFFFFFFu);
        return image;
    }
};

static UiPage List(void)
{
    UiPage p(UI_TABS, "settings", "");

    p.AddTab(9, "tab");
    p.AddBody("text");
    p.AddItem(1, "one");
    p.AddItem(2, "two", "value");
    p.AddItem(3, "three");
    return p;
}

static UiPage Options(void)
{
    UiPage p(UI_WIZARD, "Setup", "OPTIONS");

    p.AddRadio(20, "a", true);
    p.AddRadio(21, "b", false);
    p.AddCheck(22, "c", false);
    p.AddCommand(10, "Back");
    p.AddCommand(11, "Next");
    return p;
}

static void TestFocus(void)
{
    TestText text;
    Ui ui(&text);
    UiPage p = List();

    ui.SetScale(s_scale);
    ui.Show(p, 0);
    CHECK(ui.Focus() == 1);                             // not the text
    CHECK(ui.Key(UI_KEY_UP) == UI_NOTHING && ui.Focus() == 0);      // the tabs
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Focus() == 1);
    CHECK(ui.Key(UI_KEY_DOWN) == UI_NOTHING && ui.Focus() == 2);
    ui.Key(UI_KEY_LEFT);
    CHECK(ui.Focus() == 2);
    ui.Key(UI_KEY_DOWN);
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Focus() == 3);
    CHECK(ui.Key(UI_KEY_ENTER) == 3);
    CHECK(ui.Key(UI_KEY_BACK) == UI_BACK);
    // The same page with other contents keeps it, another page does not
    ui.Show(p, 0);
    CHECK(ui.Focus() == 3);
    p.elements.pop_back();
    ui.Show(p, 0);
    CHECK(ui.Focus() == 1);
    p.focus = 2;
    ui.Show(p, 1);
    CHECK(ui.Focus() == 2);
}

static void TestDisabled(void)
{
    TestText text;
    Ui ui(&text);
    UiPage p(UI_WIZARD, "Setup", "Heading");

    ui.SetScale(s_scale);
    p.AddBody("only text");
    ui.Show(p, 0);
    CHECK(ui.Focus() == 0 && ui.Key(UI_KEY_ENTER) == UI_NOTHING);
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
    p.AddCommand(1, "Back");
    p.AddCommand(2, "Next", false);
    p.AddCommand(3, "Cancel");
    p.focus = 2;
    ui.Show(p, 1);
    CHECK(ui.Focus() == 1);
    ui.Key(UI_KEY_RIGHT);
    CHECK(ui.Focus() == 3);                             // over the disabled one
    ui.Key(UI_KEY_LEFT);
    CHECK(ui.Focus() == 1);
}

static void TestOptions(void)
{
    TestText text;
    Ui ui(&text);

    ui.SetScale(s_scale);
    ui.Show(Options(), 0);
    CHECK(ui.Focus() == 20);
    CHECK(ui.Key(UI_KEY_ENTER) == UI_NOTHING);          // is chosen already
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Key(UI_KEY_ENTER) == 21);
    CHECK(!ui.Page().Checked(20) && ui.Page().Checked(21) && !ui.Page().Checked(22));
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Key(UI_KEY_ENTER) == 22 && ui.Page().Checked(22) && ui.Page().Checked(21));
    CHECK(ui.Key(UI_KEY_ENTER) == 22 && !ui.Page().Checked(22));
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Focus() == 10);                            // the nearest
    ui.Key(UI_KEY_RIGHT);
    CHECK(ui.Focus() == 11);
}

static void TestDialog(void)
{
    TestText text;
    Ui ui(&text);
    UiPage d(UI_DIALOG, "", "QUESTION");

    ui.SetScale(s_scale);
    d.AddBody("Really?");
    d.AddCommand(30, "Yes");
    d.AddCommand(31, "No");
    d.focus = 31;
    ui.Show(List(), 0);
    ui.Key(UI_KEY_DOWN);
    ui.ShowDialog(d);
    CHECK(ui.DialogOpen() && ui.Focus() == 31);
    ui.Key(UI_KEY_UP);
    CHECK(ui.Focus() == 31);                            // does not reach the page
    ui.Key(UI_KEY_LEFT);
    CHECK(ui.Key(UI_KEY_ENTER) == 30 && ui.DialogOpen());
    ui.CloseDialog();
    CHECK(!ui.DialogOpen() && ui.Focus() == 2);
    ui.ShowDialog(d);
    ui.Show(Options(), 1);
    CHECK(!ui.DialogOpen() && ui.Focus() == 20);
}

static void TestMotion(void)
{
    TestText text;
    Ui ui(&text);
    UiPage busy(UI_WIZARD, "Setup", "Busy");
    int images;

    ui.SetScale(s_scale);
    ui.Show(List(), 0);
    CHECK(!ui.Tick(5000));
    CHECK(ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
    CHECK(!ui.Tick(5016) && !ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));       // nothing to draw
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Tick(5032) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
    CHECK(!ui.Tick(6000) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));        // the last position
    CHECK(!ui.Tick(6016) && !ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
    images = s_images;
    ui.Key(UI_KEY_UP);
    ui.Tick(7000);
    ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT));
    CHECK(s_images == images + 1);                      // text is rendered once; new is the number of the focus
    ui.Show(Options(), 1);
    CHECK(ui.Tick(7100) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
    CHECK(!ui.Tick(8000));
    ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT));
    // Over the end of the clock
    ui.Tick(0xFFFFFFF0u);
    ui.Show(List(), -1);
    CHECK(ui.Tick(0x20));
    CHECK(!ui.Tick(0x400));
    busy.AddBusy("wait");
    ui.Show(busy, 1);
    CHECK(ui.Tick(0x2000) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
    CHECK(ui.Tick(0x2010) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
}

static void TestTabs(void)
{
    TestText text;
    Ui ui(&text);
    UiPage p(UI_TABS, "settings", ""), d(UI_DIALOG, "", "QUESTION");
    int i;

    ui.SetScale(s_scale);
    p.AddTab(1, "first");
    for (i = 0; i < 20; i++) p.AddItem(100 + i, "item");
    p.AddTab(2, "second");
    p.AddBody("text");
    p.AddRadio(200, "a", true);
    p.AddRadio(201, "b", false);
    p.AddBody("text");
    p.AddRadio(202, "c", true);
    p.AddRadio(203, "d", false);
    p.AddTab(3, "third");
    p.AddBody("only text");
    d.AddCommand(30, "Yes");
    d.AddCommand(31, "No");
    ui.Show(p, 0);
    CHECK(ui.Focus() == 100);
    // To the end and back; what has the focus is always in the visible part
    for (i = 0; i < 19; i++) {
        size_t k;
        bool seen = false;
        ui.Key(UI_KEY_DOWN);
        ui.Tick(1000 + i * 1000);
        ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT));
        CHECK(ui.Focus() == 101 + i);
        // The light: the only image that is as wide as the column in the middle
        for (k = 0; k < ui.ItemList().size(); k++) {
            const RasterItem &item = ui.ItemList()[k];
            if (item.image != NULL && item.image->height == Pixels(46) && item.bounds.right - item.bounds.left > Pixels(600))
                seen = item.bounds.top >= Pixels(200) && item.bounds.bottom <= Pixels(650);
        }
        CHECK(seen);
    }
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Focus() == 119);
    for (i = 0; i < 19; i++) ui.Key(UI_KEY_UP);
    CHECK(ui.Focus() == 100);
    ui.Key(UI_KEY_UP);
    CHECK(ui.Focus() == 0 && ui.Key(UI_KEY_ENTER) == UI_NOTHING);   // the tabs
    CHECK(ui.Key(UI_KEY_RIGHT) == UI_NOTHING && ui.Page().tab == 1 && ui.Focus() == 0);
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Focus() == 200);
    // Text between radio buttons separates them
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Key(UI_KEY_ENTER) == 201 && ui.Page().Checked(201) && !ui.Page().Checked(200) && ui.Page().Checked(202));
    // Other contents: tab and focus stay
    ui.Show(ui.Page(), 0);
    CHECK(ui.Page().tab == 1 && ui.Focus() == 201);
    ui.ShowDialog(d);
    ui.Key(UI_KEY_RIGHT);
    CHECK(ui.Focus() == 31 && ui.Page().tab == 1);
    ui.CloseDialog();
    CHECK(ui.Focus() == 201);
    // Nothing to choose on the third; then round to the first, and back
    ui.Key(UI_KEY_RIGHT);
    CHECK(ui.Page().tab == 2 && ui.Focus() == 0);
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Focus() == 0);
    ui.Key(UI_KEY_RIGHT);
    CHECK(ui.Page().tab == 0);
    ui.Key(UI_KEY_LEFT);
    CHECK(ui.Page().tab == 2);
    ui.Tick(50000);
    ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT));
    CHECK(!ui.Tick(50016) && !ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
}

// Of the light behind the focus, by its image: how wide it is; 0: not there
static int Glass(const Ui &ui)
{
    size_t i;
    int left = 10000, right = 0;

    for (i = 0; i < ui.ItemList().size(); i++) {
        const RasterItem &item = ui.ItemList()[i];
        if (item.image == NULL || item.image->width != Pixels(320) || item.image->height != Pixels(46)) continue;
        if (item.bounds.left < left) left = item.bounds.left;
        if (item.bounds.right > right) right = item.bounds.right;
    }
    return right > left ? right - left : 0;
}

// Below the tabs everything steps back while they have the focus
static void TestStepBack(void)
{
    TestText text;
    Ui ui(&text);
    int full, part;

    ui.SetScale(s_scale);
    ui.Show(List(), 0);
    ui.Tick(1000);
    ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT));
    full = Glass(ui);
    CHECK(full > Pixels(600));
    ui.Key(UI_KEY_UP);
    CHECK(ui.Tick(1060) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
    part = Glass(ui);
    CHECK(part > 0 && part < full);
    // Turns around on its way, from where it is
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Tick(1061) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
    CHECK(Glass(ui) >= part - 1 && Glass(ui) < full);
    CHECK(!ui.Tick(2000) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)) && Glass(ui) == full);
    ui.Key(UI_KEY_UP);
    CHECK(!ui.Tick(3000) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)) && Glass(ui) == 0);
    CHECK(!ui.Tick(3016) && !ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
}

// Whether the light that crosses a choice is there, and where
static bool Light(const Ui &ui, RasterRect *where)
{
    size_t i;
    bool found = false;

    for (i = 0; i < ui.ItemList().size(); i++) {
        const RasterItem &item = ui.ItemList()[i];
        if (item.image == NULL || item.image->width != 132 || item.image->height != 46) continue;
        if (!found) *where = item.bounds;
        if (item.bounds.left < where->left) where->left = item.bounds.left;
        if (item.bounds.right > where->right) where->right = item.bounds.right;
        found = true;
    }
    return found;
}

static void TestLight(void)
{
    TestText text;
    Ui ui(&text);
    UiPage d(UI_DIALOG, "", "QUESTION");
    RasterRect first, r;
    unsigned long t;

    ui.SetScale(s_scale);
    d.AddCommand(30, "Yes");
    ui.Show(List(), 0);
    ui.Tick(1000);
    ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT));
    CHECK(!Light(ui, &r));
    CHECK(ui.Key(UI_KEY_ENTER) == 1);
    // Crosses the row, never outside of it, and ends
    for (t = 1040; t < 1330; t += 40) {
        const UiElement &e = ui.Page().elements[1];
        CHECK(ui.Tick(t) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)) && Light(ui, &r));
        CHECK(r.left >= Pixels(e.x) && r.right <= Pixels(e.x + e.width) && r.top >= Pixels(e.y) && r.bottom <= Pixels(e.y + e.height));
        if (t == 1040) first = r;
    }
    CHECK(r.right > first.right);
    CHECK(!ui.Tick(2000));
    ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT));
    CHECK(!Light(ui, &r));
    // The next page waits for it, but has the keys at once
    ui.Key(UI_KEY_ENTER);
    ui.Show(Options(), 1);
    CHECK(ui.Focus() == 20);
    CHECK(ui.Tick(2100) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)) && Light(ui, &first));
    CHECK(ui.Tick(2150) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)) && Light(ui, &r) && r.right > first.right);
    CHECK(ui.Tick(2400));
    CHECK(!ui.Tick(2600));
    // A dialog fades after its choice
    ui.ShowDialog(d);
    CHECK(!ui.Tick(3000));
    ui.Key(UI_KEY_ENTER);
    ui.CloseDialog();
    CHECK(!ui.DialogOpen() && ui.Focus() == 20);
    CHECK(ui.Tick(3100) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)) && Light(ui, &r));
    CHECK(!ui.Tick(3500));
    ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT));
    CHECK(!ui.Tick(3516) && !ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
}

// Everything stays on the screen, in any size
// The first element is chosen. Where the front of the light is after some time, and how long it is; false: it is over
static bool Measure(const UiPage &page, int ms, int *front, int *length)
{
    TestText text;
    Ui ui(&text);
    RasterRect r;

    ui.SetScale(s_scale);
    ui.Show(page, 0);
    ui.Tick(1000);
    ui.Key(UI_KEY_ENTER);
    ui.Tick(1000 + ms);
    ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT));
    if (!Light(ui, &r)) return false;
    *front = (int)(r.right / s_scale) - ui.Page().elements[0].x;
    *length = (int)((r.right - r.left) / s_scale);
    return true;
}

// Never faster than 3 pixels in a millisecond, never shorter than 200 ms; longer on what is wider
static void TestLightSpeed(void)
{
    UiPage wide(UI_WIZARD, "Setup", "Wide"), narrow(UI_WIZARD, "Setup", "Narrow");
    int front, length;

    wide.AddItem(1, "item");
    narrow.AddCommand(1, "button");
    CHECK(Measure(wide, 40, &front, &length) && front >= 110 && front <= 126);
    CHECK(Measure(wide, 200, &front, &length) && length > 380 && length < 430);
    CHECK(Measure(narrow, 100, &front, &length) && front >= 115 && front <= 135 && length > 75 && length < 95);
    CHECK(Measure(narrow, 190, &front, &length) && Measure(wide, 385, &front, &length));
    CHECK(!Measure(narrow, 201, &front, &length) && !Measure(wide, 420, &front, &length));
}

// In a radio button or check box it has the shape of that
static void TestLightShape(void)
{
    RasterImage *round = UiArtMarkGleam(true, 0, 72, 0.2f), *box = UiArtMarkGleam(false, 0, 72, 0.2f);
    TestText text;
    Ui ui(&text);
    RasterRect r;
    int x, y;

    ui.SetScale(s_scale);
    for (y = 0; y < UIART_MARK; y++) for (x = 0; x < UIART_MARK; x++) {
        float dx = x + 0.5f - UIART_MARK / 2, dy = y + 0.5f - UIART_MARK / 2;
        unsigned int in = round->pixels[y * UIART_MARK + x] >> 24;
        if (dx * dx + dy * dy > 16 * 16) CHECK(in == 0);
        if (dx * dx + dy * dy < 14 * 14) CHECK(in != 0);
    }
    CHECK(box->pixels[8 * UIART_MARK + 8] >> 24 != 0 && round->pixels[8 * UIART_MARK + 8] >> 24 == 0);
    CHECK(box->pixels[2 * UIART_MARK + 20] == 0);
    round->Release();
    box->Release();
    ui.Show(Options(), 0);
    ui.Tick(1000);
    ui.Key(UI_KEY_ENTER);
    CHECK(ui.Tick(1100) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)) && !Light(ui, &r));
    CHECK(!ui.Tick(1200) && ui.Layout(Pixels(UI_WIDTH), Pixels(UI_HEIGHT)));
}

static void Enter(Ui *ui, const char *text)
{
    for (; *text != 0; text++) ui->Char(*text);
}

static void TestAddress(void)
{
    TestText text;
    Ui ui(&text);
    UiPage p(UI_WIZARD, "Network", "IP");

    ui.SetScale(s_scale);
    p.AddField(1, "Address", "10.0.0.7", UI_ADDRESS, 15);
    p.AddField(2, "Mask", "", UI_ADDRESS, 15);
    p.AddField(3, "Off", "1.2.3.4", UI_ADDRESS, 15, false);
    p.AddCommand(4, "Save");
    ui.Show(p, 0);
    CHECK(ui.Typing() && ui.Focus() == 1);
    CHECK(ui.Key(UI_KEY_BACK) == UI_BACK);              // nothing was entered
    CHECK(ui.Char('1') == 1 && ui.Page().Value(1) == "1");      // replaces it
    Enter(&ui, "92168");
    CHECK(ui.Page().Value(1) == "192.168");             // dots come by themselves
    CHECK(ui.Key(UI_KEY_RIGHT) == 1 && ui.Key(UI_KEY_RIGHT) == UI_NOTHING);
    Enter(&ui, "1.30");
    CHECK(ui.Page().Value(1) == "192.168.1.30");
    CHECK(ui.Char('9') == UI_NOTHING && ui.Char('x') == UI_NOTHING);        // 309 is no number
    CHECK(ui.Key(UI_KEY_LEFT) == 1 && ui.Page().Value(1) == "192.168.1.3" && ui.Focus() == 1);
    CHECK(ui.Key(UI_KEY_BACK) == 1 && ui.Page().Value(1) == "192.168.1.");
    CHECK(ui.Key(UI_KEY_ENTER) == UI_NOTHING && ui.Focus() == 2);
    Enter(&ui, "2552552550");
    CHECK(ui.Page().Value(2) == "255.255.255.0");
    CHECK(ui.Char(27) == 2 && ui.Page().Value(2).empty());
    // Coming back, left continues at the end
    ui.Key(UI_KEY_UP);
    CHECK(ui.Key(UI_KEY_LEFT) == 1 && ui.Page().Value(1) == "192.168.1");
    ui.Key(UI_KEY_DOWN);
    ui.Key(UI_KEY_DOWN);
    CHECK(ui.Focus() == 4 && !ui.Typing() && ui.Char('1') == UI_NOTHING);   // over the disabled one
    CHECK(ui.Key(UI_KEY_BACK) == UI_BACK);
}

static void TestKeyboard(void)
{
    TestText text;
    Ui ui(&text);
    UiPage p(UI_WIZARD, "Wi-Fi", "Password");
    size_t i;

    ui.SetScale(s_scale);
    p.AddField(1, "", "", UI_SECRET, 5);
    p.AddKeyboard();
    p.AddCheck(2, "show", false);
    p.AddCommand(3, "Cancel");
    p.AddCommand(4, "Connect");
    ui.Show(p, 0);
    for (i = 0; i < ui.Page().elements.size(); i++) {
        const UiElement &e = ui.Page().elements[i];
        CHECK(e.x >= 226 && e.x + e.width <= 1100 && e.y + e.height <= (e.kind == UI_COMMAND ? 720 : 616));
    }
    CHECK(ui.Key(UI_KEY_ENTER) == 1 && ui.Page().Value(1) == "1");
    ui.Key(UI_KEY_DOWN);
    ui.Key(UI_KEY_ENTER);
    ui.Key(UI_KEY_RIGHT);
    ui.Key(UI_KEY_ENTER);
    CHECK(ui.Page().Value(1) == "1qw");
    for (i = 0; i < 3; i++) ui.Key(UI_KEY_DOWN);
    CHECK(ui.Key(UI_KEY_ENTER) == UI_NOTHING);          // capitals, the focus stays
    for (i = 0; i < 3; i++) ui.Key(UI_KEY_UP);
    ui.Key(UI_KEY_ENTER);
    CHECK(ui.Page().Value(1) == "1qwQ");
    // Other contents: what was entered comes from the program, capitals stay
    p.elements[0].value = ui.Page().Value(1);
    ui.Show(p, 0);
    ui.Key(UI_KEY_ENTER);
    CHECK(ui.Page().Value(1) == "1qwQQ");
    CHECK(ui.Key(UI_KEY_ENTER) == UI_NOTHING);          // full
    for (i = 0; i < 4; i++) CHECK(ui.Key(UI_KEY_BACK) == 1);
    CHECK(ui.Page().Value(1) == "1" && ui.Char('5') == 1 && ui.Focus() != 4);       // number button
    CHECK(ui.Char('a') == 1 && ui.Focus() == 4 && ui.Page().Value(1) == "15a");     // real keyboard
    CHECK(ui.Key(UI_KEY_ENTER) == 4);
    ui.Char(27);
    CHECK(ui.Key(UI_KEY_BACK) == UI_BACK);
    // Every character of a password
    for (i = 32; i < 127; i++) {
        int layer;
        size_t k;
        bool found = false;
        for (layer = 0; layer < 3; layer++) {
            p.SetLayer(layer);
            for (k = 0; k < p.elements.size(); k++) if (p.elements[k].id == 0x10000 + (int)i) found = true;
        }
        CHECK(found);
    }
}

static void TestPlaces(void)
{
    TestText text;
    Ui ui(&text);
    std::vector<unsigned int> pixels(640 * 360);
    RasterFrame frame = { &pixels[0], 640, 360, 640 };
    RasterRect all(0, 0, 640, 360);
    RasterScratch scratch;
    size_t i;
    int k;

    ui.SetScale(s_scale);
    for (k = 0; k < 2; k++) {
        ui.Show(k == 0 ? List() : Options(), 0);
        for (i = 0; i < ui.Page().elements.size(); i++) {
            const UiElement &e = ui.Page().elements[i];
            CHECK(e.x >= 0 && e.y >= 0 && e.width > 0 && e.height > 0 && e.x + e.width <= UI_WIDTH && e.y + e.height <= UI_HEIGHT);
        }
    }
    ui.Tick(1000);
    ui.Layout(640, 360);
    for (i = 0; i < ui.ItemList().size(); i++) RasterDraw(&frame, all, ui.ItemList()[i], &scratch);
    for (i = 0; i < pixels.size() && (pixels[i] >> 24) == 255; i++) {}
    CHECK(i == pixels.size());                          // the background covers all of it
}

// Text and frames have the pixels of a larger picture
static void TestScale(void)
{
    TestText text;
    Ui ui(&text);
    size_t i, k;
    int words = 0, parts = 0, joined = 0;

    ui.Show(Options(), 0);
    ui.Tick(1000);
    ui.Layout(1920, 1080);                              // made for the other scale before
    ui.SetScale(1.5f);
    CHECK(ui.Focus() == 20);
    ui.Layout(1920, 1080);
    for (i = 0; i < ui.ItemList().size(); i++) {
        const RasterItem &a = ui.ItemList()[i];
        if (a.image == NULL) continue;
        if (a.image->pixels[0] == 0xFFFFFFFFu) {        // of TestText
            CHECK(a.matrix.a * a.width > a.srcWidth - 0.01f && a.matrix.a * a.width < a.srcWidth + 0.01f);
            CHECK(a.matrix.d * a.height > a.srcHeight - 0.01f && a.matrix.d * a.height < a.srcHeight + 0.01f);
            words++;
        }
        if (a.image->width != 96 || a.image->height != 69) continue;
        parts++;                                        // of an outline: the next one begins where this one ends
        for (k = 0; k < ui.ItemList().size(); k++) {
            const RasterItem &b = ui.ItemList()[k];
            if (b.image == a.image && b.srcX == a.srcX + a.srcWidth && b.srcY == a.srcY && b.bounds.top == a.bounds.top &&
                b.bounds.left == a.bounds.right) joined++;
        }
    }
    CHECK(words >= 6 && parts == 18 && joined == 12);
    // And back
    ui.SetScale(1);
    ui.Layout(UI_WIDTH, UI_HEIGHT);
    for (i = 0; i < ui.ItemList().size(); i++) CHECK(ui.ItemList()[i].image == NULL || ui.ItemList()[i].image->width != 96);
}

static void TestAll(void)
{
    TestFocus();
    TestDisabled();
    TestOptions();
    TestDialog();
    TestMotion();
    TestPlaces();
    TestTabs();
    TestLight();
    TestStepBack();
    TestLightSpeed();
    TestLightShape();
    TestAddress();
    TestKeyboard();
}

int main(void)
{
    TestAll();
    s_scale = 1.5f;
    TestAll();
    TestScale();
    if (s_failed == 0) printf("ui: all tests passed\n");
    return s_failed != 0;
}
