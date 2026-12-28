/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// ui.h - the program's own screens: pages with lists, buttons, check boxes and text, for
// a remote control. Makes the same item list as core/scene, for the same renderers.
//
// Places and sizes are those of a screen of 1280x720; Layout can make it larger, and SetScale
// gives text and artwork the pixels for that. Text comes from the platform (UiText). One thread.
//
#ifndef PIMCX_UI_H
#define PIMCX_UI_H

#include <stdlib.h>                     // before C++ headers, see AGENTS.md
#include <map>
#include <string>
#include <vector>
#include "raster.h"
#include "uiart.h"

#define UI_WIDTH    1280
#define UI_HEIGHT   720

class UiText
{
public:
    virtual ~UiText() {}
    // White, transparent around it; UTF-8. size: height of a line in pixels. Wider text
    // continues on the next line, \n starts one. The caller releases the image. NULL: no text.
    virtual RasterImage *Render(const std::string &text, int size, bool bold, int width) = 0;
};

enum UiStyle
{
    UI_WIZARD,                  // text, options below it, commands at the bottom
    UI_TABS,                    // tabs at the top, below them one centred column that scrolls
    UI_DIALOG,                  // small, above the page that is there
    UI_START                    // the logo on a background of its own; text, what is going on, commands centred below it
};

enum UiSymbol { UI_NO_SYMBOL, UI_ARROW, UI_CHECK, UI_WARNING };

enum UiKind { UI_ITEM, UI_COMMAND, UI_CHECKBOX, UI_RADIO, UI_BODY, UI_CODE, UI_BUSY,
    UI_FIELD, UI_CAP };         // text to be entered; key of the keyboard on the screen

enum UiFieldType { UI_PLAIN, UI_SECRET, UI_ADDRESS };   // ADDRESS: IPv4, from the number buttons

struct UiElement
{
    UiKind kind;
    int id;                     // of the program, > 0; 0 for text
    std::string text, value;
    bool enabled, checked;
    UiFieldType type;           // of a field, and how many characters it takes
    int most;
    int tab;                    // on which it is; -1: the page has none
    int x, y, width, height;    // set by Ui
};

struct UiTab
{
    int id;
    std::string text;
    int height;                 // of what is on it; set by Ui
};

// What a page shows. Elements appear in the order in which they are added.
class UiPage
{
public:
    // name: of the whole group of pages; heading: of this one
    UiPage(UiStyle style, const std::string &name, const std::string &heading);
    UiPage() : style(UI_WIZARD), symbol(UI_NO_SYMBOL), focus(0), tab(0), layer(0) {}

    void AddTab(int id, const std::string &text);                       // what is added next is on it
    void AddItem(int id, const std::string &text, const std::string &value = std::string());
    void AddCommand(int id, const std::string &text, bool enabled = true);
    void AddCheck(int id, const std::string &text, bool checked);
    void AddRadio(int id, const std::string &text, bool checked);      // one of those that follow each other is checked
    void AddBody(const std::string &text);
    void AddCode(const std::string &text);                             // large, to be typed elsewhere
    void AddBusy(const std::string &text);                             // something is going on
    // What has the focus takes numbers. Type over it, or continue at its end with left (deletes)
    // and right (dot of an address, or just the end).
    void AddField(int id, const std::string &text, const std::string &value, UiFieldType type, int most, bool enabled = true);
    void AddKeyboard();                                                // for the one field of a wizard's page, which is above it
    bool Checked(int id) const;
    std::string Value(int id) const;
    void SetLayer(int layer);                                          // of the keyboard: small, capital, signs

    UiStyle style;
    std::string name, heading;
    UiSymbol symbol;            // large and pale beside a wizard's text
    int focus;                  // ID; 0: the first that can have it
    std::vector<UiElement> elements;
    std::vector<UiTab> tabs;
    int tab;                    // index of the one that is shown
    int layer;

private:
    void Add(UiKind kind, int id, const std::string &text, const std::string &value, bool enabled, bool checked);
};

enum UiKey { UI_KEY_UP, UI_KEY_DOWN, UI_KEY_LEFT, UI_KEY_RIGHT, UI_KEY_ENTER, UI_KEY_BACK };

#define UI_NOTHING  0
#define UI_BACK     (-1)

class Ui
{
public:
    explicit Ui(UiText *text);
    ~Ui();

    // direction: 1 the next page, -1 back to one before, 0 the same page with other
    // contents, which keeps the tab, and the focus if its element is still there. Closes the dialog.
    void Show(const UiPage &page, int direction);
    void ShowDialog(const UiPage &page);
    void CloseDialog();
    bool DialogOpen() const { return m_dialogOpen; }
    const UiPage &Page() const { return m_page; }       // as it is now, for Checked
    const UiPage &Dialog() const { return m_dialog; }
    int Focus() const;                                  // ID; 0: nothing can have it, or the tabs have it

    // Animations start at the time of the last Tick: call that first if it was not needed for a while.
    // UI_NOTHING, UI_BACK, or the ID of what was chosen: an item, a command, or an
    // option that has changed. Left and right change the tab, from anywhere on the page.
    // While something is entered, back deletes; it is UI_BACK when nothing is left or was entered.
    // A field that has changed returns its ID.
    int Key(UiKey key);
    // Of a real keyboard, or a number button: ASCII, 8 deletes a character, 27 all. Result as of Key.
    int Char(char c);
    bool Typing() const { return Target(Active()) >= 0; }   // Char has a use

    // Any clock in milliseconds. True if something moves, so that another frame is needed.
    // After a choice, light crosses it; Show and dialogs wait a moment for that.
    bool Tick(unsigned long ms);
    // As in Scene
    bool Layout(int width, int height);
    // Pixels of text and artwork per unit, 1 at first: height of the picture / UI_HEIGHT makes them sharp there
    void SetScale(float scale);
    void SetOverlay(RasterOverlay *overlay) { m_overlay = overlay; }    // asked for every picture; NULL: none
    const std::vector<RasterItem> &ItemList() const { return m_items; }
    unsigned long Background() const { return 0xFF000000u; }

private:
    Ui(const Ui &);
    void operator=(const Ui &);

    typedef std::pair<std::string, std::pair<int, int> > TextKey;      // text; size, width * 2 + bold
    struct Text { RasterImage *image; bool used; };

    UiPage &Active() { return m_dialogOpen ? m_dialog : m_page; }
    const UiPage &Active() const { return m_dialogOpen ? m_dialog : m_page; }
    static bool CanFocus(const UiPage &page, const UiElement &e);
    static int Target(const UiPage &page);              // field that is entered, or -1
    static bool Type(UiElement *e, char c);             // false: does not fit
    int Edit(char c);
    int PressCap(int at);
    void DrawField(const UiPage &page, const UiElement &e, bool active);
    static int Find(const UiPage &page, int id);        // index, or -1
    void Arrange(UiPage *page);
    void SetFocus(UiPage *page, int wanted);
    bool MoveFocus(int dx, int dy);                     // false: nothing there
    void ChangeTab(int direction);
    void ScrollTo(int position, bool jump);
    void ScrollToFocus(bool jump);
    int Scroll() const;                                 // now
    static bool HasFocusable(const UiPage &page, int tab);
    bool KeyInTabs(UiKey key);                          // false: as on other pages
    void StartFocus(bool jump);
    RasterImage *GetText(const std::string &text, int size, bool bold, int width);
    RasterImage *GetPixels(const std::string &text, int size, bool bold, int width);    // without the scale
    float Units(int pixels) const { return pixels / m_scale; }
    int TextHeight(const std::string &text, int size, bool bold, int width);
    RasterImage *Art(UiArtId id);

    // All drawing is moved by m_dx, m_dy, scaled by m_zoom around the top centre of the column, and faded by m_alpha
    void Put(RasterImage *image, float x, float y, float w, float h, unsigned long color, float alpha);
    void PutPart(RasterImage *image, float x, float y, float w, float h, float sx, float sy, float sw, float sh, float alpha);    // s: pixels of the image
    void PutFrame(UiArtId id, int corner, float x, float y, float w, float h, float alpha);
    void PutText(const std::string &text, int size, bool bold, int width, float x, float y, float height,
        int align, unsigned long color, float alpha);
    void PutBand(float y, float height, float alpha);
    void DrawFurniture(const UiPage &page, float alpha);
    void DrawPage(const UiPage &page, bool active);
    void DrawElements(const UiPage &page, int tab, bool active);
    void DrawTabs(const UiPage &page, bool active);
    void DrawTab(const UiPage &page, int tab, float x, float big, float focus, float alpha);
    void DrawTabPage(const UiPage &page, bool active);
    void PutTabText(const std::string &text, int size, int large, bool bold, float x, float y, float focus,
        unsigned long color, float alpha);
    void UpdateTabFocus(bool jump);
    float TabFocus(const UiPage &page) const;           // 1: the tabs have the focus, 0: what is below
    void AddFade(bool vertical, float from, float to);  // from: invisible
    void DrawFocus(const UiPage &page);
    void Gleam(const UiElement &e);
    void DrawGleam();
    float GleamLength() const;
    int GleamTime() const;
    unsigned long Held() const;                         // when what follows a choice may start
    float Part(unsigned long start, int ms) const;      // 0..1 of an animation
    void DrawBusy(float x, float y, float size);

    UiText *m_text;
    RasterOverlay *m_overlay;
    std::map<TextKey, Text> m_texts;
    RasterImage *m_art[UIART_COUNT];
    UiPage m_page, m_old, m_dialog;
    int m_direction;
    bool m_dialogOpen;
    unsigned long m_now, m_pageStart, m_dialogStart, m_focusStart;
    unsigned long m_tabStart, m_scrollStart, m_gleamStart;
    const UiPage *m_gleamOn;                            // NULL: none
    RasterRect m_gleam;
    UiKind m_gleamKind;                                 // UI_CHECKBOX, UI_RADIO: only a mark
    bool m_fresh;                                       // nothing entered since the field got the focus
    bool m_dialogLeaves;                                // is no longer open, but still fades
    bool m_ticked, m_pageMoves, m_dialogMoves, m_focusMoves, m_tabMoves, m_scrollMoves;
    int m_oldTab, m_tabDirection, m_scrollFrom, m_scrollTo, m_oldScroll;
    std::vector<RasterGradient> m_fades;                // for everything that is put
    RasterRect m_focusFrom, m_focusTo;
    unsigned long m_tabFocusStart;
    float m_tabFocusFrom, m_tabFocusTo;
    float m_alpha, m_dx, m_dy, m_zoom, m_scale;
    std::vector<RasterItem> m_items, m_last;
};

#endif
