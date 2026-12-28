/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// ui.cpp - pages, focus and animations, see ui.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ui.h"

using std::string;

#define PAGE_MS         300
#define DIALOG_MS       200
#define FOCUS_MS        140
#define TAB_MS          220
#define TAB_FOCUS_MS    220             // between the tabs and what is below them
#define SCROLL_MS       140
#define GLEAM_SPEED     3.0f            // pixels in a millisecond, at most
#define GLEAM_MS        200             // at least: slower on what is small
#define GLEAM_SIZE      0.5f            // of the width that it crosses
#define TINT_MS         200             // of all that was chosen, at the same time
#define HOLD_MS         170             // what follows a choice waits so long for the light
#define BUSY_MS         1200            // one turn
#define PAGE_SHIFT      60              // pixels that pages move while they fade

#define WHITE           0xFFF2F7FFu
#define BLUE            0xFF8FCDF7u     // text of wizards
#define TEAL            0xFF35A6D8u     // tabs that are not shown
#define PALE            0xFFC4E6FFu     // headings of dialogs
#define DISABLED_ALPHA  0.35f

#define SIZE_NAME       42
#define SIZE_WIZARD     40              // headings of wizards
#define SIZE_TEXT       30
#define SIZE_SMALL      26
#define SIZE_CODE       96
#define ROW             46              // height of items and commands
#define ROW_STEP        50
#define ROW_TEXT        (ROW - SIZE_TEXT)
#define PADDING         14              // from the edge of a row to its text
#define WIZARD_X        226
#define WIZARD_WIDTH    828
#define WIZARD_TEXT     660             // the symbol is at its right
#define WIZARD_RIGHT    1100
#define BAND_TOP        104
#define BAND_BOTTOM     104
#define BUTTON_WIDTH    170
#define DIALOG_WIDTH    560
#define DIALOG_RIGHT    1200
#define DIALOG_BOTTOM   650
#define DIALOG_PADDING  22
#define SIZE_TITLE      92
#define SIZE_TAB        32
#define SIZE_TAB_SHOWN  38
#define SIZE_CHEVRON    50
#define LARGE_TAB       35              // the same with the focus on the tabs
#define LARGE_TAB_SHOWN 42
#define LARGE_CHEVRON   55
#define TAB_GROWS       0.10f
#define PAGE_SHRINKS    0.08f           // below them, at the same time
#define PAGE_FADES      0.60f
#define GLOW_TOP        40
#define GLOW_BOTTOM     198             // the sharp line
#define TAB_X           212             // of the one that is shown; the others follow
#define TAB_Y           132
#define TAB_HEIGHT      48
#define TAB_GAP         58
#define TAB_SHIFT       90
#define COLUMN_WIDTH    680
#define COLUMN_X        ((UI_WIDTH - COLUMN_WIDTH) / 2)
#define VIEW_TOP        206             // the part of the screen in which the column scrolls
#define VIEW_BOTTOM     642
#define VIEW_FADE       36
#define SCROLL_STEP     100             // for text alone
#define MARK_X          (UIART_MARK + 10)

#define START_LOGO      120             // size on the start screen; the boot picture of os/PiMCX has the same place
#define START_LOGO_Y    168
#define START_NAME      64
#define START_NAME_Y    292
#define START_Y         436             // what is below them
#define START_WIDTH     900
#define START_BUSY      56

#define FIELD_X         0.38f           // of the width: where the box begins, after its name
#define FIELD_SHOWN     28              // characters; of a longer text the end is shown
#define CAP_FIRST       0x10000         // IDs of the keys on the screen: this and the character
#define CAP_DELETE      (CAP_FIRST + 8)
#define CAP_CAPITALS    (CAP_FIRST + 1)
#define CAP_SIGNS       (CAP_FIRST + 2)
#define CAPS            40              // with a character, ten in a row; then four wide ones

static const char *const LAYERS[] = {
    "1234567890qwertyuiopasdfghjkl-zxcvbnm._@",
    "1234567890QWERTYUIOPASDFGHJKL-ZXCVBNM._@",
    "1234567890!\"#$%&'()*+,/:;<=>?[\\]^`{|}~-_"
};

enum { LEFT, CENTER, RIGHT };

//------------------------------------------------------------------------------
// UiPage

UiPage::UiPage(UiStyle style_, const string &name_, const string &heading_)
    : style(style_), name(name_), heading(heading_), symbol(UI_NO_SYMBOL), focus(0), tab(0), layer(0)
{
}

void UiPage::Add(UiKind kind, int id, const string &text, const string &value, bool enabled, bool checked)
{
    UiElement e;

    e.kind = kind;
    e.id = id;
    e.text = text;
    e.value = value;
    e.enabled = enabled;
    e.checked = checked;
    e.type = UI_PLAIN;
    e.most = 0;
    e.tab = (int)tabs.size() - 1;
    e.x = e.y = e.width = e.height = 0;
    elements.push_back(e);
}

void UiPage::AddTab(int id, const string &text)
{
    UiTab t;

    t.id = id;
    t.text = text;
    t.height = 0;
    tabs.push_back(t);
}

void UiPage::AddItem(int id, const string &text, const string &value) { Add(UI_ITEM, id, text, value, true, false); }
void UiPage::AddCommand(int id, const string &text, bool enabled) { Add(UI_COMMAND, id, text, "", enabled, false); }
void UiPage::AddCheck(int id, const string &text, bool checked) { Add(UI_CHECKBOX, id, text, "", true, checked); }
void UiPage::AddRadio(int id, const string &text, bool checked) { Add(UI_RADIO, id, text, "", true, checked); }
void UiPage::AddBody(const string &text) { Add(UI_BODY, 0, text, "", true, false); }
void UiPage::AddCode(const string &text) { Add(UI_CODE, 0, text, "", true, false); }
void UiPage::AddBusy(const string &text) { Add(UI_BUSY, 0, text, "", true, false); }

void UiPage::AddField(int id, const string &text, const string &value, UiFieldType type, int most, bool enabled)
{
    Add(UI_FIELD, id, text, value, enabled, false);
    elements.back().type = type;
    elements.back().most = most;
}

void UiPage::AddKeyboard()
{
    int i;

    for (i = 0; i < CAPS; i++) Add(UI_CAP, CAP_FIRST, "", "", true, false);
    Add(UI_CAP, CAP_CAPITALS, "", "", true, false);
    Add(UI_CAP, CAP_SIGNS, "", "", true, false);
    Add(UI_CAP, CAP_FIRST + ' ', "Space", "", true, false);
    Add(UI_CAP, CAP_DELETE, "Delete", "", true, false);
    SetLayer(0);
}

void UiPage::SetLayer(int shown)
{
    size_t i, n = 0;

    layer = shown;
    for (i = 0; i < elements.size(); i++) {
        UiElement &e = elements[i];
        if (e.kind != UI_CAP) continue;
        if (n < CAPS) {                     // the focus stays at its place
            int id = CAP_FIRST + LAYERS[layer][n];
            if (focus == e.id && focus != CAP_FIRST) focus = id;
            e.id = id;
            e.text = string(1, LAYERS[layer][n]);
        }
        if (e.id == CAP_CAPITALS) e.text = layer == 1 ? "abc" : "ABC";
        if (e.id == CAP_SIGNS) e.text = layer == 2 ? "abc" : "#+=";
        n++;
    }
}

string UiPage::Value(int id) const
{
    size_t i;

    for (i = 0; i < elements.size(); i++) if (elements[i].id == id) return elements[i].value;
    return "";
}

bool UiPage::Checked(int id) const
{
    size_t i;

    for (i = 0; i < elements.size(); i++) if (elements[i].id == id) return elements[i].checked;
    return false;
}

//------------------------------------------------------------------------------
// Ui: pages and focus

Ui::Ui(UiText *text)
    : m_text(text), m_overlay(NULL), m_direction(0), m_dialogOpen(false), m_now(0), m_pageStart(0), m_dialogStart(0), m_focusStart(0),
      m_tabStart(0), m_scrollStart(0), m_gleamStart(0), m_gleamOn(NULL), m_gleamKind(UI_ITEM), m_fresh(true), m_dialogLeaves(false), m_ticked(false), m_pageMoves(false), m_dialogMoves(false), m_focusMoves(false),
      m_tabMoves(false), m_scrollMoves(false), m_oldTab(0), m_tabDirection(0), m_scrollFrom(0), m_scrollTo(0), m_oldScroll(0),
      m_tabFocusStart(0), m_tabFocusFrom(0), m_tabFocusTo(0), m_alpha(1), m_dx(0), m_dy(0), m_zoom(1), m_scale(1)
{
    int i;

    for (i = 0; i < UIART_COUNT; i++) m_art[i] = NULL;
}

Ui::~Ui()
{
    std::map<TextKey, Text>::iterator t;
    int i;

    for (t = m_texts.begin(); t != m_texts.end(); ++t) if (t->second.image != NULL) t->second.image->Release();
    for (i = 0; i < UIART_COUNT; i++) if (m_art[i] != NULL) m_art[i]->Release();
}

static bool HasKeyboard(const UiPage &page)
{
    size_t i;

    for (i = 0; i < page.elements.size(); i++) if (page.elements[i].kind == UI_CAP) return true;
    return false;
}

bool Ui::CanFocus(const UiPage &page, const UiElement &e)
{
    if (e.kind == UI_FIELD && !page.elements.empty() && HasKeyboard(page)) return false;
    return (e.tab < 0 || e.tab == page.tab) && e.enabled && e.id != 0 && e.kind != UI_BODY && e.kind != UI_CODE && e.kind != UI_BUSY;
}

int Ui::Find(const UiPage &page, int id)
{
    size_t i;

    for (i = 0; id != 0 && i < page.elements.size(); i++) if (page.elements[i].id == id) return (int)i;
    return -1;
}

int Ui::Focus() const { return Active().focus; }

int Ui::Target(const UiPage &page)
{
    int at = Find(page, page.focus);
    size_t i;

    if (at >= 0 && page.elements[at].kind == UI_FIELD) return at;
    if (!HasKeyboard(page)) return -1;
    for (i = 0; i < page.elements.size(); i++) if (page.elements[i].kind == UI_FIELD) return (int)i;
    return -1;
}

bool Ui::Type(UiElement *e, char c)
{
    string &v = e->value, part;
    int dots = 0;
    size_t i;

    if (e->type != UI_ADDRESS) {
        if ((int)v.size() >= e->most) return false;
        v += c;
        return true;
    }
    for (i = 0; i < v.size(); i++) {
        part = v[i] == '.' ? "" : part + v[i];
        if (v[i] == '.') dots++;
    }
    if (c == '.' || c == ',' || c == '*' || c == '#') {
        if (part.empty() || dots == 3) return false;
        v += '.';
        return true;
    }
    if (c < '0' || c > '9') return false;
    if (part == "0" || part.size() == 3 || (part.size() == 2 && part + c > "255")) {
        if (dots == 3) return false;        // the number is complete: the next one
        v += '.';
    }
    v += c;
    return true;
}

// 8 deletes, 27 deletes all. The ID of the field if it has changed.
int Ui::Edit(char c)
{
    UiPage &page = Active();
    int at = Target(page);
    string before;

    if (at < 0) return UI_NOTHING;
    before = page.elements[at].value;
    if (c == 27) page.elements[at].value = "";
    else if (c == 8) page.elements[at].value = before.substr(0, before.empty() ? 0 : before.size() - 1);
    else {
        if (m_fresh && page.elements[at].kind == UI_FIELD && !HasKeyboard(page)) page.elements[at].value = "";
        if (!Type(&page.elements[at], c)) page.elements[at].value = before;
    }
    if (page.elements[at].value == before) return UI_NOTHING;
    m_fresh = false;
    return page.elements[at].id;
}

int Ui::Char(char c)
{
    UiPage &page = Active();
    int result;
    size_t i;

    if ((c < 32 && c != 8 && c != 27) || c > 126) return UI_NOTHING;
    result = Edit(c);
    // Letters come from a real keyboard: Enter there means the last button, not a key on the screen
    if (result != UI_NOTHING && HasKeyboard(page) && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
        for (i = page.elements.size(); i > 0; i--) {
            if (page.elements[i - 1].kind != UI_COMMAND || !page.elements[i - 1].enabled) continue;
            page.focus = page.elements[i - 1].id;
            StartFocus(false);
            break;
        }
    }
    return result;
}

int Ui::PressCap(int at)
{
    UiPage &page = Active();
    int id = page.elements[at].id;

    if (id == CAP_CAPITALS) page.SetLayer(page.layer == 1 ? 0 : 1);
    else if (id == CAP_SIGNS) page.SetLayer(page.layer == 2 ? 0 : 2);
    else return Edit((char)(id - CAP_FIRST));
    return UI_NOTHING;
}

void Ui::SetFocus(UiPage *page, int wanted)
{
    int at = Find(*page, wanted);
    size_t i;

    page->focus = 0;
    if (at >= 0 && CanFocus(*page, page->elements[at])) page->focus = wanted;
    for (i = 0; page->focus == 0 && i < page->elements.size(); i++)
        if (CanFocus(*page, page->elements[i])) page->focus = page->elements[i].id;
}

static RasterRect Bounds(const UiElement &e)
{
    if (e.tab < 0 && (e.kind == UI_CHECKBOX || e.kind == UI_RADIO)) return RasterRect(e.x, e.y, e.x + UIART_MARK, e.y + UIART_MARK);
    return RasterRect(e.x, e.y, e.x + e.width, e.y + e.height);
}

// The light goes to the focused element, from where it is now, or at once
void Ui::StartFocus(bool jump)
{
    const UiPage &page = Active();
    int at = Find(page, page.focus);
    RasterRect to;

    if (at >= 0) to = Bounds(page.elements[at]);
    if (jump || m_focusTo.Empty() || to.Empty()) {
        m_focusFrom = m_focusTo = to;
        m_focusMoves = false;
        return;
    }
    if (to == m_focusTo) return;
    if (m_focusMoves) {                     // from the place that it has reached
        float t = (float)(m_now - m_focusStart) / FOCUS_MS;
        if (t > 1) t = 1;
        m_focusFrom.left += (int)((m_focusTo.left - m_focusFrom.left) * t);
        m_focusFrom.top += (int)((m_focusTo.top - m_focusFrom.top) * t);
        m_focusFrom.right += (int)((m_focusTo.right - m_focusFrom.right) * t);
        m_focusFrom.bottom += (int)((m_focusTo.bottom - m_focusFrom.bottom) * t);
    }
    else m_focusFrom = m_focusTo;
    m_focusTo = to;
    m_focusMoves = true;
    m_focusStart = m_now;
}

void Ui::Show(const UiPage &page, int direction)
{
    int focus = direction == 0 ? m_page.focus : 0, tab = m_page.tab, layer = m_page.layer;
    bool dialog = m_dialogOpen, onTabs = direction == 0 && !m_page.tabs.empty() && m_page.focus == 0;

    if (direction != 0) {
        m_old = m_page;
        m_gleamOn = m_gleamOn == &m_page ? &m_old : m_gleamOn == &m_old ? NULL : m_gleamOn;
        m_oldScroll = Scroll();
        m_tabMoves = false;
        m_direction = direction;
        m_pageMoves = true;
        m_pageStart = Held();
    }
    m_page = page;
    if (direction == 0 && tab < (int)m_page.tabs.size()) m_page.tab = tab;
    if (direction == 0 && layer != 0) m_page.SetLayer(layer);
    if (dialog) CloseDialog();
    Arrange(&m_page);
    SetFocus(&m_page, Find(m_page, focus) >= 0 ? focus : page.focus);
    if (onTabs) m_page.focus = 0;
    if (direction != 0 || m_page.focus != focus) m_fresh = true;
    if (direction != 0) ScrollTo(0, true);
    ScrollToFocus(direction != 0);
    StartFocus(direction != 0 || dialog);
    UpdateTabFocus(direction != 0);
}

void Ui::ShowDialog(const UiPage &page)
{
    m_dialog = page;
    m_dialogLeaves = false;
    if (m_gleamOn == &m_dialog) m_gleamOn = NULL;
    m_dialog.style = UI_DIALOG;
    m_dialogOpen = m_dialogMoves = true;
    m_dialogStart = Held();
    Arrange(&m_dialog);
    SetFocus(&m_dialog, page.focus);
    StartFocus(true);
}

void Ui::CloseDialog()
{
    if (!m_dialogOpen) return;
    m_dialogOpen = false;
    m_dialogLeaves = m_dialogMoves = true;
    m_dialogStart = Held();
    StartFocus(true);
}

// The light starts to cross the element
void Ui::Gleam(const UiElement &e)
{
    m_gleam = Bounds(e);
    m_gleamKind = e.tab < 0 ? e.kind : UI_ITEM;
    m_gleamOn = &Active();
    m_gleamStart = m_now;
}

unsigned long Ui::Held() const
{
    return m_gleamOn != NULL && m_now - m_gleamStart < HOLD_MS ? m_gleamStart + HOLD_MS : m_now;
}

// How far the drop goes: over the element, and until its tip has left, too
float Ui::GleamLength() const
{
    float w = (float)(m_gleam.right - m_gleam.left) - 4, h = (float)(m_gleam.bottom - m_gleam.top) - 4;

    return w + (w * GLEAM_SIZE > 2 * h ? w * GLEAM_SIZE : 2 * h);
}

int Ui::GleamTime() const
{
    int ms = (int)(GleamLength() / GLEAM_SPEED) + 1;

    return ms > GLEAM_MS ? ms : GLEAM_MS;
}

float Ui::Part(unsigned long start, int ms) const
{
    long passed = (long)(m_now - start);    // negative: it is held

    return passed <= 0 ? 0 : passed >= ms ? 1 : (float)passed / ms;
}

// The nearest element in that direction: distance along it, and more for being beside it
bool Ui::MoveFocus(int dx, int dy)
{
    UiPage &page = Active();
    int at = Find(page, page.focus), along, beside, value, best = 0x7FFFFFFF;
    size_t i, found = 0;
    RasterRect from, to;

    if (at < 0) return false;
    from = Bounds(page.elements[at]);
    for (i = 0; i < page.elements.size(); i++) {
        if ((int)i == at || !CanFocus(page, page.elements[i])) continue;
        to = Bounds(page.elements[i]);
        if (dy != 0) {
            along = dy > 0 ? to.top - from.bottom : from.top - to.bottom;
            beside = to.left > from.right ? to.left - from.right : from.left > to.right ? from.left - to.right : 0;
        } else {
            along = dx > 0 ? to.left - from.right : from.left - to.right;
            beside = to.top > from.bottom ? to.top - from.bottom : from.top > to.bottom ? from.top - to.bottom : 0;
        }
        if (along < 0) continue;
        value = along + beside * 3;
        if (value < best) {
            best = value;
            found = i;
        }
    }
    if (best == 0x7FFFFFFF) return false;
    page.focus = page.elements[found].id;
    m_fresh = true;
    StartFocus(false);
    return true;
}

//------------------------------------------------------------------------------
// Tabs

static float Ease(unsigned long passed, int ms)
{
    float t = (float)passed / ms;

    return t >= 1 ? 1 : 1 - (1 - t) * (1 - t);
}

float Ui::TabFocus(const UiPage &page) const
{
    if (&page != &m_page) return !page.tabs.empty() && page.focus == 0 ? 1.0f : 0.0f;
    return m_tabFocusFrom + (m_tabFocusTo - m_tabFocusFrom) * Ease(m_now - m_tabFocusStart, TAB_FOCUS_MS);
}

void Ui::UpdateTabFocus(bool jump)
{
    float to = !m_page.tabs.empty() && m_page.focus == 0 ? 1.0f : 0.0f;

    if (!jump && to == m_tabFocusTo) return;
    m_tabFocusFrom = jump ? to : TabFocus(m_page);
    m_tabFocusTo = to;
    m_tabFocusStart = m_now;
}

int Ui::Scroll() const
{
    if (!m_scrollMoves) return m_scrollTo;
    return m_scrollFrom + (int)((m_scrollTo - m_scrollFrom) * Ease(m_now - m_scrollStart, SCROLL_MS));
}

void Ui::ScrollTo(int position, bool jump)
{
    int most = m_page.tabs.empty() ? 0 : m_page.tabs[m_page.tab].height - (VIEW_BOTTOM - VIEW_TOP);

    if (position > most) position = most;
    if (position < 0) position = 0;
    if (!jump && position == m_scrollTo) return;
    m_scrollFrom = jump ? position : Scroll();
    m_scrollTo = position;
    m_scrollMoves = !jump;
    m_scrollStart = m_now;
}

// So that the elements before and after it are visible, too
void Ui::ScrollToFocus(bool jump)
{
    int at = Find(m_page, m_page.focus), position = m_scrollTo, top, bottom;
    size_t i;

    if (m_page.tabs.empty() || at < 0) {
        ScrollTo(position, jump);           // the contents can be shorter now
        return;
    }
    top = m_page.elements[at].y - VIEW_TOP - ROW_STEP;
    bottom = m_page.elements[at].y + m_page.elements[at].height + ROW_STEP - VIEW_BOTTOM;
    if (position < bottom) position = bottom;
    if (position > top) position = top;
    // With the first one, also the text above it
    for (i = 0; i < m_page.elements.size() && !CanFocus(m_page, m_page.elements[i]); i++) {}
    if ((int)i == at && bottom - ROW_STEP <= 0) position = 0;
    ScrollTo(position, jump);
}

void Ui::ChangeTab(int direction)
{
    int count = (int)m_page.tabs.size();
    bool onTabs = m_page.focus == 0;

    if (count < 2) return;
    m_oldTab = m_page.tab;
    m_oldScroll = Scroll();
    m_page.tab = (m_page.tab + direction + count) % count;
    m_tabDirection = direction;
    if (m_gleamOn == &m_page) m_gleamOn = NULL;
    m_tabMoves = true;
    m_tabStart = m_now;
    SetFocus(&m_page, 0);
    if (onTabs) m_page.focus = 0;
    ScrollTo(0, true);
    StartFocus(true);
}

bool Ui::KeyInTabs(UiKey key)
{
    if (m_dialogOpen || m_page.tabs.empty()) return false;
    switch (key) {
    case UI_KEY_LEFT:
    case UI_KEY_RIGHT:
        ChangeTab(key == UI_KEY_RIGHT ? 1 : -1);
        return true;
    case UI_KEY_UP:
        if (m_page.focus == 0) ScrollTo(m_scrollTo - SCROLL_STEP, false);
        else if (MoveFocus(0, -1)) ScrollToFocus(false);
        else {
            m_page.focus = 0;
            ScrollTo(0, false);
            StartFocus(true);
        }
        return true;
    case UI_KEY_DOWN:
        if (m_page.focus == 0) {
            SetFocus(&m_page, 0);
            if (m_page.focus != 0) {
                ScrollToFocus(false);
                StartFocus(true);
                return true;
            }
        }
        else if (MoveFocus(0, 1)) {
            ScrollToFocus(false);
            return true;
        }
        ScrollTo(m_scrollTo + SCROLL_STEP, false);      // text below the last one
        return true;
    default:
        return false;
    }
}

int Ui::Key(UiKey key)
{
    UiPage &page = Active();
    size_t i;
    int at = Target(page);

    if (at >= 0 && key == UI_KEY_BACK && !page.elements[at].value.empty() && (!m_fresh || HasKeyboard(page))) return Edit(8);
    if (at >= 0 && page.elements[at].id == page.focus && (key == UI_KEY_LEFT || key == UI_KEY_RIGHT)) {
        m_fresh = false;
        return key == UI_KEY_LEFT ? Edit(8) : page.elements[at].type == UI_ADDRESS ? Edit('.') : UI_NOTHING;
    }
    if (KeyInTabs(key)) {
        UpdateTabFocus(false);
        return UI_NOTHING;
    }
    switch (key) {
    case UI_KEY_UP:     MoveFocus(0, -1); break;
    case UI_KEY_DOWN:   MoveFocus(0, 1); break;
    case UI_KEY_LEFT:   MoveFocus(-1, 0); break;
    case UI_KEY_RIGHT:  MoveFocus(1, 0); break;
    case UI_KEY_BACK:   return UI_BACK;
    case UI_KEY_ENTER:
        at = Find(page, page.focus);
        if (at < 0) break;
        if (page.elements[at].kind == UI_FIELD) {
            MoveFocus(0, 1);
            break;
        }
        Gleam(page.elements[at]);
        if (page.elements[at].kind == UI_CAP) return PressCap(at);
        if (page.elements[at].kind == UI_CHECKBOX) page.elements[at].checked = !page.elements[at].checked;
        if (page.elements[at].kind == UI_RADIO) {
            if (page.elements[at].checked) break;
            for (i = at; i > 0 && page.elements[i - 1].kind == UI_RADIO && page.elements[i - 1].tab == page.elements[at].tab; i--) {}
            for (; i < page.elements.size() && page.elements[i].kind == UI_RADIO && page.elements[i].tab == page.elements[at].tab; i++)
                page.elements[i].checked = (int)i == at;
        }
        return page.focus;
    }
    return UI_NOTHING;
}

//------------------------------------------------------------------------------
// Places

void Ui::Arrange(UiPage *page)
{
    int x, y, width, commandX, commandY, height;
    size_t i;
    int commands = 0, n = 0, tab = -1, caps = 0;

    for (i = 0; i < page->elements.size(); i++) if (page->elements[i].kind == UI_COMMAND) commands++;
    if (page->style == UI_WIZARD) {
        x = WIZARD_X;
        width = page->symbol == UI_NO_SYMBOL ? WIZARD_WIDTH : WIZARD_TEXT;
        y = BAND_TOP + 26;
        if (!page->heading.empty()) y += TextHeight(page->heading, SIZE_WIZARD, false, WIZARD_WIDTH) + 14;
    } else if (page->style == UI_TABS) {
        x = COLUMN_X;
        width = COLUMN_WIDTH;
        y = VIEW_TOP + 12;
    } else if (page->style == UI_START) {
        x = (UI_WIDTH - START_WIDTH) / 2;
        width = START_WIDTH;
        y = START_Y;
    } else {
        x = DIALOG_RIGHT - DIALOG_WIDTH + DIALOG_PADDING;
        width = DIALOG_WIDTH - 2 * DIALOG_PADDING;
        y = 0;                              // moved up below
        if (!page->heading.empty()) y += TextHeight(page->heading, SIZE_TEXT, true, width) + 6;
    }
    for (i = 0; i < page->elements.size(); i++) {
        UiElement &e = page->elements[i];
        if (e.kind == UI_COMMAND) continue;
        if (page->style == UI_TABS && e.tab != tab) {
            tab = e.tab;
            y = VIEW_TOP + 12;
        }
        e.x = x;
        e.y = y;
        e.width = width;
        switch (e.kind) {
        case UI_CAP:
            // Rows of ten, then four wide ones
            e.height = ROW;
            e.x += caps < CAPS ? caps % 10 * (width / 10) : (caps - CAPS) * (width / 10 * 10 / 4);
            e.width = (caps < CAPS ? width / 10 : width / 10 * 10 / 4) - 4;
            caps++;
            if (caps == CAPS + 4) y += ROW_STEP + 8;
            else if (caps <= CAPS && caps % 10 == 0) y += ROW_STEP;
            break;
        case UI_FIELD:
        case UI_ITEM:
            e.height = ROW;
            y += ROW_STEP;
            break;
        case UI_CHECKBOX:
        case UI_RADIO:
            if (page->style == UI_TABS) {   // as an item, with the mark at the right
                height = TextHeight(e.text, SIZE_TEXT, false, width - 2 * PADDING - UIART_MARK) + ROW_TEXT;
                e.height = height > ROW ? height : ROW;
                y += e.height + ROW_STEP - ROW;
                break;
            }
            if (page->style == UI_WIZARD) e.x += 24;
            e.width = x + width - e.x;
            height = TextHeight(e.text, SIZE_TEXT, false, e.width - MARK_X);
            e.height = height > UIART_MARK ? height : UIART_MARK;
            y += e.height + 8;
            break;
        case UI_CODE:
            e.height = SIZE_CODE;
            y += e.height + 20;
            break;
        case UI_BUSY:
            e.height = page->style == UI_START ? ROW + START_BUSY : 56;
            y += e.height + 16;
            break;
        default:
            if (page->style == UI_TABS && i > 0 && page->elements[i - 1].tab == tab && page->elements[i - 1].kind != UI_BODY)
                e.y = y += 16;              // a new group
            e.height = TextHeight(e.text, page->style == UI_TABS ? SIZE_SMALL : SIZE_TEXT, false,
                width - (page->style == UI_TABS ? 2 * PADDING : 0));
            y += e.height + (page->style == UI_TABS ? 4 : 20);
            break;
        }
        if (tab >= 0) page->tabs[tab].height = y - VIEW_TOP;
    }
    // Commands
    commandX = x;
    commandY = y;
    if (page->style == UI_WIZARD) {
        width = BUTTON_WIDTH;
        commandX = WIZARD_RIGHT - commands * (BUTTON_WIDTH + 24) + 24;
        commandY = UI_HEIGHT - BAND_BOTTOM + (BAND_BOTTOM - ROW) / 2 - 6;
    } else if (page->style == UI_START) {
        width = BUTTON_WIDTH;
        commandX = (UI_WIDTH - commands * (BUTTON_WIDTH + 24) + 24) / 2;
    } else if (page->style == UI_DIALOG) {
        if (commands != 0) width = (width = DIALOG_WIDTH - 2 * DIALOG_PADDING, (width - (commands - 1) * 12) / commands);
        if (commands != 0) y += ROW + DIALOG_PADDING;
    }
    for (i = 0; i < page->elements.size(); i++) {
        UiElement &e = page->elements[i];
        if (e.kind != UI_COMMAND) continue;
        e.x = commandX;
        e.y = commandY;
        e.width = width;
        e.height = ROW;
        if (page->style != UI_DIALOG) e.x += n * (BUTTON_WIDTH + 24);
        else e.x += n * (width + 12);
        n++;
    }
    // A dialog ends at a fixed line and grows upwards
    if (page->style == UI_DIALOG)
        for (i = 0; i < page->elements.size(); i++) page->elements[i].y += DIALOG_BOTTOM - y;
}

//------------------------------------------------------------------------------
// Drawing

RasterImage *Ui::Art(UiArtId id)
{
    if (m_art[id] == NULL) m_art[id] = UiArtMake(id, m_scale);
    return m_art[id];
}

void Ui::SetScale(float scale)
{
    std::map<TextKey, Text>::iterator t;
    int i;

    if (scale == m_scale) return;
    m_scale = scale;
    for (t = m_texts.begin(); t != m_texts.end(); ++t) if (t->second.image != NULL) t->second.image->Release();
    m_texts.clear();
    for (i = 0; i < UIART_COUNT; i++) {
        if (m_art[i] != NULL) m_art[i]->Release();
        m_art[i] = NULL;
    }
    // Text can have other heights now
    Arrange(&m_page);
    Arrange(&m_old);
    Arrange(&m_dialog);
    ScrollToFocus(true);
    StartFocus(true);
}

RasterImage *Ui::GetText(const string &text, int size, bool bold, int width)
{
    return GetPixels(text, (int)(size * m_scale + 0.5f), bold, (int)(width * m_scale));
}

RasterImage *Ui::GetPixels(const string &text, int size, bool bold, int width)
{
    TextKey key(text, std::pair<int, int>(size, width * 2 + (bold ? 1 : 0)));
    std::map<TextKey, Text>::iterator t = m_texts.find(key);

    if (text.empty() || width < 1) return NULL;
    if (t == m_texts.end()) {
        Text made;
        made.image = m_text->Render(text, size, bold, width);
        t = m_texts.insert(std::pair<const TextKey, Text>(key, made)).first;
    }
    t->second.used = true;
    return t->second.image;
}

int Ui::TextHeight(const string &text, int size, bool bold, int width)
{
    RasterImage *image = GetText(text, size, bold, width);

    return image == NULL ? 0 : (int)ceil(Units(image->height));
}

void Ui::Put(RasterImage *image, float x, float y, float w, float h, unsigned long color, float alpha)
{
    RasterItem item;

    if (alpha * m_alpha < 0.004f || w <= 0 || h <= 0) return;
    item.SetImage(image);
    item.x = UI_WIDTH / 2 + (x + m_dx - UI_WIDTH / 2) * m_zoom;
    item.y = VIEW_TOP + (y + m_dy - VIEW_TOP) * m_zoom;
    item.width = w * m_zoom;
    item.height = h * m_zoom;
    if (image != NULL) {
        item.srcWidth = (float)image->width;
        item.srcHeight = (float)image->height;
    }
    item.color = color;
    item.alpha = alpha * m_alpha;
    item.gradients = m_fades;
    m_items.push_back(item);
}

void Ui::PutPart(RasterImage *image, float x, float y, float w, float h, float sx, float sy, float sw, float sh, float alpha)
{
    size_t before = m_items.size();

    Put(image, x, y, w, h, 0xFFFFFFFFu, alpha);
    if (m_items.size() == before) return;
    m_items.back().srcX = sx;
    m_items.back().srcY = sy;
    m_items.back().srcWidth = sw;
    m_items.back().srcHeight = sh;
}

// Corners keep their size, the rest is stretched. Whole pixels of the picture, so that the parts meet.
void Ui::PutFrame(UiArtId id, int corner, float x, float y, float w, float h, float alpha)
{
    RasterImage *image = Art(id);
    float c = (float)corner, iw = (float)image->width, ih = (float)image->height;
    float dx[4], dy[4], sx[4], sy[4];
    int i, j;

    x = (float)floor((x + m_dx) * m_scale + 0.5f) / m_scale - m_dx;
    y = (float)floor((y + m_dy) * m_scale + 0.5f) / m_scale - m_dy;
    w = (float)floor(w * m_scale + 0.5f) / m_scale;
    h = (float)floor(h * m_scale + 0.5f) / m_scale;
    dx[0] = x; dx[1] = x + c; dx[2] = x + w - c; dx[3] = x + w;
    dy[0] = y; dy[1] = y + c; dy[2] = y + h - c; dy[3] = y + h;
    c *= m_scale;
    sx[0] = 0; sx[1] = c; sx[2] = iw - c; sx[3] = iw;
    sy[0] = 0; sy[1] = c; sy[2] = ih - c; sy[3] = ih;
    for (j = 0; j < 3; j++) for (i = 0; i < 3; i++)
        PutPart(image, dx[i], dy[j], dx[i + 1] - dx[i], dy[j + 1] - dy[j], sx[i], sy[j], sx[i + 1] - sx[i], sy[j + 1] - sy[j], alpha);
}

// height 0: y is the top; otherwise the text is in the middle of that height
void Ui::PutText(const string &text, int size, bool bold, int width, float x, float y, float height, int align,
    unsigned long color, float alpha)
{
    RasterImage *image = GetText(text, size, bold, width);

    if (image == NULL) return;
    if (align == CENTER) x += (int)((width * m_scale - image->width) / 2) / m_scale;
    if (align == RIGHT) x += width - Units(image->width);
    if (height > 0) y += (float)floor((height * m_scale - image->height) / 2) / m_scale;
    Put(image, x, y, Units(image->width), Units(image->height), color, alpha);
}

void Ui::PutBand(float y, float height, float alpha)
{
    float dx = m_dx;

    m_dx = 0;                               // over the whole width while the page moves
    Put(NULL, 0, y, UI_WIDTH, height, 0xFF020A1Eu, 0.50f * alpha);
    m_dx = dx;
}

void Ui::DrawBusy(float x, float y, float size)
{
    RasterImage *arc = Art(UIART_BUSY_ARC);
    float angle = (float)(m_now % BUSY_MS) * 6.2831853f / BUSY_MS, c = (float)cos(angle), s = (float)sin(angle);
    float cx, cy;
    size_t before;

    Put(Art(UIART_BUSY), x, y, size, size, 0xFFFFFFFFu, 1);
    before = m_items.size();
    Put(arc, x, y, size, size, 0xFFFFFFFFu, 1);
    if (m_items.size() == before) return;
    cx = m_items.back().x + m_items.back().width / 2;
    cy = m_items.back().y + m_items.back().height / 2;
    m_items.back().matrix = RasterMatrix(c, s, -s, c, cx - c * cx + s * cy, cy - s * cx - c * cy);
}

// What pages of a style have in common; stays while one follows another
void Ui::DrawFurniture(const UiPage &page, float alpha)
{
    if (page.style == UI_START) {
        RasterImage *name = GetPixels("PiMCX", 2 * START_NAME, false, UI_WIDTH);    // always these pixels: as in the boot picture
        Put(Art(UIART_BIG_LOGO), (UI_WIDTH - START_LOGO) / 2, START_LOGO_Y, START_LOGO, START_LOGO, 0xFFFFFFFFu, alpha);
        if (name != NULL)
            Put(name, (float)floor(UI_WIDTH / 2 - name->width / 4.0f), START_NAME_Y, name->width / 2.0f, name->height / 2.0f, WHITE, alpha);
    }
    if (page.style != UI_WIZARD) return;
    Put(Art(UIART_GLOW), -170, 120, 640, 640, 0xFFFFFFFFu, alpha);
    PutBand(0, BAND_TOP, alpha);
    PutBand(UI_HEIGHT - BAND_BOTTOM, BAND_BOTTOM, alpha);
    PutText("PiMCX", SIZE_SMALL, false, 200, WIZARD_RIGHT - 250, 48, 40, RIGHT, WHITE, alpha);
    Put(Art(UIART_LOGO), WIZARD_RIGHT - 40, 48, 40, 40, 0xFFFFFFFFu, alpha);
}

// On a tab with only text that does not recede: the focus never gets there
bool Ui::HasFocusable(const UiPage &page, int tab)
{
    size_t i;

    for (i = 0; i < page.elements.size(); i++) if (page.elements[i].tab == tab && page.elements[i].id != 0 && page.elements[i].enabled) return true;
    return false;
}

void Ui::DrawFocus(const UiPage &page)
{
    int at = Find(page, page.focus);
    float t = 1, x, y, w, h, tabs = TabFocus(page);
    size_t i;

    // Below the tabs it fades out on the first element, from where the focus went up
    for (i = 0; !page.tabs.empty() && page.focus == 0 && at < 0 && tabs < 1 && i < page.elements.size(); i++)
        if (CanFocus(page, page.elements[i])) at = (int)i;
    if (at < 0 || (&page == &Active() && page.focus != 0 && m_focusTo.Empty())) return;
    if (&page != &Active() || page.focus == 0) {               // it is leaving
        RasterRect r = Bounds(page.elements[at]);
        x = (float)r.left;
        y = (float)r.top;
        w = (float)(r.right - r.left);
        h = (float)(r.bottom - r.top);
    } else {
    if (m_focusMoves) {
        t = (float)(m_now - m_focusStart) / FOCUS_MS;
        t = t > 1 ? 1 : 1 - (1 - t) * (1 - t);
    }
    x = m_focusFrom.left + (m_focusTo.left - m_focusFrom.left) * t;
    y = m_focusFrom.top + (m_focusTo.top - m_focusFrom.top) * t;
    w = m_focusFrom.right + (m_focusTo.right - m_focusFrom.right) * t - x;
    h = m_focusFrom.bottom + (m_focusTo.bottom - m_focusFrom.bottom) * t - y;
    }
    if (page.elements[at].tab >= 0) PutFrame(UIART_FOCUS, UIART_CORNER, x, y, w, h, 1 - tabs);
    else if (page.elements[at].kind == UI_CHECKBOX) Put(Art(UIART_CHECKBOX_FOCUS), x, y, w, h, 0xFFFFFFFFu, 1);
    else if (page.elements[at].kind == UI_RADIO) Put(Art(UIART_RADIO_FOCUS), x, y, w, h, 0xFFFFFFFFu, 1);
    else PutFrame(UIART_FOCUS, UIART_CORNER, x, y, w, h, 1);
}

void Ui::AddFade(bool vertical, float from, float to)
{
    RasterGradient g;
    RasterGradient::Point p;

    // Position 0 where it is invisible, 1 where it is not faded
    if (vertical) g.v = 1 / (to - from);
    else g.u = 1 / (to - from);
    g.w = -from / (to - from);
    p.position = p.value = 0;
    g.points.push_back(p);
    p.position = p.value = 1;
    g.points.push_back(p);
    m_fades.push_back(g);
}

// In a strip that grows with the focus, around its left end. At both ends of that the text has its
// own size, so that it is sharp. y: the middle of the text.
void Ui::PutTabText(const string &text, int size, int large, bool bold, float x, float y, float focus, unsigned long color,
    float alpha)
{
    RasterImage *image = GetText(text, focus > 0.5f ? large : size, bold, 500);
    float grown = 1 + TAB_GROWS * focus, scale = focus > 0.5f ? grown * size / large : grown;

    GetText(text, focus > 0.5f ? size : large, bold, 500);     // stays ready for the way back
    if (image == NULL) return;
    if (focus >= 1) scale = 1;
    x = TAB_X + (x - TAB_X) * grown;
    y = TAB_Y + TAB_HEIGHT / 2 + (y - TAB_Y - TAB_HEIGHT / 2) * grown;
    Put(image, x, y - Units(image->height) * scale / 2, Units(image->width) * scale, Units(image->height) * scale, color, alpha);
}

// big: 1 as the one that is shown, 0 as the others
void Ui::DrawTab(const UiPage &page, int tab, float x, float big, float focus, float alpha)
{
    const string &text = page.tabs[tab].text;

    if (big > 0) PutTabText(text, SIZE_TAB_SHOWN, LARGE_TAB_SHOWN, true, x, TAB_Y + TAB_HEIGHT / 2, focus, WHITE, alpha * big);
    if (big < 1) PutTabText(text, SIZE_TAB, LARGE_TAB, false, x, TAB_Y + TAB_HEIGHT / 2 + 2, focus, TEAL, alpha * (1 - big));
}

// The one that is shown stands at the left, the others follow it, round and round
void Ui::DrawTabs(const UiPage &page, bool active)
{
    int count = (int)page.tabs.size(), i, at;
    std::vector<float> places(count), old(count);
    bool moves = m_tabMoves && &page == &m_page;
    float t = moves ? Ease(m_now - m_tabStart, TAB_MS) : 1, x, focus = TabFocus(page);
    RasterImage *image;

    for (i = 0, x = TAB_X; i < count; i++) {
        at = (page.tab + i) % count;
        places[at] = x;
        image = GetText(page.tabs[at].text, i == 0 ? SIZE_TAB_SHOWN : SIZE_TAB, i == 0, 500);
        if (image != NULL) x += Units(image->width) + TAB_GAP;
    }
    for (i = 0, x = TAB_X; moves && i < count; i++) {
        at = (m_oldTab + i) % count;
        old[at] = x;
        image = GetText(page.tabs[at].text, i == 0 ? SIZE_TAB_SHOWN : SIZE_TAB, i == 0, 500);
        if (image != NULL) x += Units(image->width) + TAB_GAP;
    }
    AddFade(false, UI_WIDTH - 4, UI_WIDTH - 110);
    for (i = 0; i < count; i++) {
        if (!moves) DrawTab(page, i, places[i], i == page.tab ? 1.0f : 0.0f, focus, 1);
        else if (m_tabDirection > 0 && i == m_oldTab) {         // leaves at the left, comes back as the last
            DrawTab(page, i, TAB_X - TAB_SHIFT * t, 1, focus, t < 0.4f ? 1 - 2.5f * t : 0);
            DrawTab(page, i, places[i], 0, focus, t > 0.6f ? (t - 0.6f) * 2.5f : 0);
        } else if (m_tabDirection < 0 && i == page.tab) {       // was the last, comes from the left
            DrawTab(page, i, old[i], 0, focus, t < 0.4f ? 1 - 2.5f * t : 0);
            DrawTab(page, i, TAB_X - TAB_SHIFT * (1 - t), 1, focus, t > 0.6f ? (t - 0.6f) * 2.5f : 0);
        }
        else DrawTab(page, i, old[i] + (places[i] - old[i]) * t, i == page.tab ? t : i == m_oldTab ? 1 - t : 0, focus, 1);
    }
    m_fades.clear();
    if (count > 1 && active) {
        // Bright while up and down leave the tabs
        x = 0.45f + 0.55f * focus;
        image = GetText(page.tabs[page.tab].text, SIZE_TAB_SHOWN, true, 500);
        PutTabText("\xE2\x80\xB9", SIZE_CHEVRON, LARGE_CHEVRON, true, TAB_X - 28, TAB_Y + TAB_HEIGHT / 2 - 3, focus, WHITE, t * x);
        if (image != NULL)
            PutTabText("\xE2\x80\xBA", SIZE_CHEVRON, LARGE_CHEVRON, true, TAB_X + Units(image->width) + 8, TAB_Y + TAB_HEIGHT / 2 - 3, focus, WHITE, t * x);
    }
}

void Ui::DrawTabPage(const UiPage &page, bool active)
{
    float alpha = m_alpha, dx = m_dx, t = 1, focus = TabFocus(page), below;
    bool moves = m_tabMoves && &page == &m_page;
    int scroll = &page == &m_page ? Scroll() : m_oldScroll, most, count = 0, number = 0;
    char text[32];
    size_t i;

    if (page.tabs.empty()) return;
    m_dx = 0;                               // over the whole width while the page moves
    Put(Art(UIART_TAB_GLOW), 0, GLOW_TOP, UI_WIDTH, GLOW_BOTTOM - GLOW_TOP, 0xFFFFFFFFu, 0.16f);
    m_dx = dx;
    AddFade(true, 128, 50);
    PutText(page.name, SIZE_TITLE, false, 700, 520, 26, 0, RIGHT, TEAL, 0.5f);
    m_fades.clear();
    DrawTabs(page, active);

    if (moves) t = Ease(m_now - m_tabStart, TAB_MS);
    // What is below steps back while the tabs have the focus
    if (!HasFocusable(page, t < 0.5f ? m_oldTab : page.tab)) focus = 0;
    below = alpha * (1 - PAGE_FADES * focus);
    m_zoom = 1 - PAGE_SHRINKS * focus;
    if (t < 0.5f) {                         // the old one goes, then the new one comes
        AddFade(true, VIEW_TOP - 2, VIEW_TOP + VIEW_FADE);
        AddFade(true, VIEW_BOTTOM + 2, VIEW_BOTTOM - VIEW_FADE);
        m_alpha = below * (1 - 2 * t);
        m_dx = dx - (float)floor(m_tabDirection * PAGE_SHIFT * t);
        m_dy -= m_oldScroll;
        DrawElements(page, m_oldTab, false);
        m_dy += m_oldScroll;
        m_fades.clear();
    }
    most = page.tabs[page.tab].height - (VIEW_BOTTOM - VIEW_TOP);
    if (scroll > 0) AddFade(true, VIEW_TOP - 2, (float)(VIEW_TOP + (scroll < VIEW_FADE ? scroll : VIEW_FADE)));
    if (scroll < most) AddFade(true, VIEW_BOTTOM + 2, (float)(VIEW_BOTTOM - (most - scroll < VIEW_FADE ? most - scroll : VIEW_FADE)));
    m_alpha = below * (moves ? (t > 0.3f ? (t - 0.3f) / 0.7f : 0) : 1);
    m_dx = dx + (float)floor(m_tabDirection * PAGE_SHIFT * (1 - t) + 0.5f);
    m_dy -= scroll;
    DrawElements(page, page.tab, active);
    m_dy += scroll;
    m_fades.clear();
    m_dx = dx;
    m_zoom = 1;

    // Which one of how many
    for (i = 0; i < page.elements.size(); i++) {
        if (!CanFocus(page, page.elements[i])) continue;
        count++;
        if (page.elements[i].id == page.focus) number = count;
    }
    if (number == 0) number = 1;            // the focus comes back there
    if (count != 0) {
        sprintf(text, "%d", number);
        PutText(text, SIZE_TEXT, true, 90, 1004, 654, 40, RIGHT, WHITE, 1);
        Put(NULL, 1102, 659, 2, 30, BLUE, 0.7f);
        sprintf(text, "%d", count);
        PutText(text, SIZE_TEXT, false, 90, 1112, 654, 40, LEFT, BLUE, 1);
    }
    m_alpha = alpha;
}

// Name at the left, box with the text at the right; without a name only the box
void Ui::DrawField(const UiPage &page, const UiElement &e, bool active)
{
    float left = e.text.empty() ? 0 : (float)floor(e.width * FIELD_X), x = e.x + left, y = (float)e.y, w = e.width - left;
    float alpha = e.enabled ? 1 : DISABLED_ALPHA, end;
    int at = Target(page);
    bool entered = active && at >= 0 && page.elements[at].id == e.id;
    string shown = e.value;
    RasterImage *image;
    size_t i;

    if (!e.text.empty()) PutText(e.text, SIZE_TEXT, false, (int)left - PADDING, (float)e.x + PADDING, y, ROW, LEFT, WHITE, alpha);
    if (e.text.empty()) PutFrame(UIART_BUTTON, UIART_CORNER, x, y, (float)(e.width / 10 * 10 - 4), ROW, alpha);     // as wide as the keyboard
    else PutFrame(UIART_BUTTON, UIART_CORNER, x + 4, y + 4, w - 8, ROW - 8, alpha);
    if (shown.size() > FIELD_SHOWN) shown = shown.substr(shown.size() - FIELD_SHOWN);
    if (e.type == UI_SECRET) {
        i = shown.size();
        for (shown = ""; i > 0; i--) shown += "\xE2\x80\xA2";
    }
    if (e.value.size() > FIELD_SHOWN) shown = "\xE2\x80\xA6" + shown;
    image = GetText(shown, SIZE_TEXT, false, (int)w - 2 * PADDING);
    end = x + PADDING + (image == NULL ? 0 : Units(image->width));
    // Marked: what is entered now replaces it
    if (entered && m_fresh && !HasKeyboard(page) && image != NULL)
        Put(NULL, x + PADDING - 3, y + 8, Units(image->width) + 5, ROW - 16, 0xFF3C8FD8u, 0.55f);
    if (image != NULL) Put(image, x + PADDING, y + (float)floor((ROW * m_scale - image->height) / 2) / m_scale, Units(image->width), Units(image->height), WHITE, alpha);
    if (entered && (!m_fresh || image == NULL || HasKeyboard(page))) Put(NULL, end + 1, y + 10, 2, ROW - 20, WHITE, 0.9f);
}

// Only inside of the element: the part of the image that is there
void Ui::DrawGleam()
{
    RasterImage *image = Art(UIART_GLEAM);
    float passed = (float)(m_now - m_gleamStart), x = (float)m_gleam.left + 2, y = (float)m_gleam.top + 2;
    float w = (float)(m_gleam.right - m_gleam.left) - 4, h = (float)(m_gleam.bottom - m_gleam.top) - 4;
    float drop = GleamLength() - w, at, from, to, starts[3], parts[3], tint = 0.16f * (1 - Part(m_gleamStart, TINT_MS));
    int i;

    if (m_gleamKind == UI_CHECKBOX || m_gleamKind == UI_RADIO) {        // in its shape
        image = UiArtMarkGleam(m_gleamKind == UI_RADIO, passed * GleamLength() / GleamTime() - drop, drop, tint, m_scale);
        Put(image, x - 2, y - 2, UIART_MARK, UIART_MARK, 0xFFFFFFFFu, 1);
        image->Release();
        return;
    }
    Put(NULL, x, y, w, h, 0xFFBFE4FFu, tint);
    // The round end keeps its shape, the tail is as long as the element needs it
    at = (float)floor(passed * GleamLength() / GleamTime() - drop);
    starts[0] = at;
    starts[1] = (float)floor(at + drop - h * UIART_GLEAM_HEAD / image->height);
    starts[2] = at + drop;
    parts[0] = 0;
    parts[1] = (float)(image->width - UIART_GLEAM_HEAD);
    parts[2] = (float)image->width;
    for (i = 0; i < 2; i++) {
        float scale = (parts[i + 1] - parts[i]) / (starts[i + 1] - starts[i]);
        from = starts[i] < 0 ? 0 : starts[i];
        to = starts[i + 1] > w ? w : starts[i + 1];
        if (to > from)
            PutPart(image, x + from, y, to - from, h, parts[i] + (from - starts[i]) * scale, 0, (to - from) * scale, (float)image->height, 1);
    }
}

void Ui::DrawPage(const UiPage &page, bool active)
{
    static const UiArtId SYMBOLS[] = { UIART_COUNT, UIART_BIG_ARROW, UIART_BIG_CHECK, UIART_BIG_WARNING };
    float x, y;
    size_t i;

    if (page.style == UI_TABS) {
        DrawTabPage(page, active);
        return;
    }
    if (page.style == UI_WIZARD) {
        PutText(page.name, SIZE_NAME, false, 560, WIZARD_X, 44, 48, LEFT, BLUE, 1);
        PutText(page.heading, SIZE_WIZARD, false, WIZARD_WIDTH, WIZARD_X, BAND_TOP + 26, 0, LEFT, WHITE, 1);
        if (page.symbol != UI_NO_SYMBOL) Put(Art(SYMBOLS[page.symbol]), 896, 170, 220, 220, 0xFFFFFFFFu, 0.17f);
    } else if (page.style == UI_DIALOG) {
        x = DIALOG_RIGHT - DIALOG_WIDTH;
        y = DIALOG_BOTTOM;                  // the first line: heading or element
        for (i = 0; i < page.elements.size(); i++) if (page.elements[i].y < y) y = (float)page.elements[i].y;
        if (!page.heading.empty()) y -= TextHeight(page.heading, SIZE_TEXT, true, DIALOG_WIDTH - 2 * DIALOG_PADDING) + 6;
        PutFrame(UIART_PANEL, UIART_PANEL_CORNER, x, y - DIALOG_PADDING + 6, DIALOG_WIDTH, DIALOG_BOTTOM - y + DIALOG_PADDING - 6, 1);
        PutText(page.heading, SIZE_TEXT, true, DIALOG_WIDTH - 2 * DIALOG_PADDING, x + DIALOG_PADDING, y, 0, LEFT, PALE, 1);
    }
    DrawElements(page, -1, active);
}

void Ui::DrawElements(const UiPage &page, int tab, bool active)
{
    unsigned long textColor = page.style == UI_WIZARD || page.style == UI_TABS ? BLUE : WHITE;
    float x, y, alpha;
    size_t i;

    // Buttons without the light have an outline, items have none
    for (i = 0; i < page.elements.size(); i++) {
        const UiElement &e = page.elements[i];
        bool focused = active && e.id != 0 && e.id == page.focus;
        if (e.tab != tab) continue;
        if ((e.kind == UI_COMMAND || e.kind == UI_CAP) && !focused && e.enabled)
            PutFrame(UIART_BUTTON, UIART_CORNER, (float)e.x, (float)e.y, (float)e.width, (float)e.height, 1);
        if (e.tab < 0 && (e.kind == UI_CHECKBOX || e.kind == UI_RADIO) && !focused)
            Put(Art(e.kind == UI_RADIO ? UIART_RADIO : UIART_CHECKBOX), (float)e.x, (float)e.y, UIART_MARK, UIART_MARK, 0xFFFFFFFFu, 1);
    }
    if (active) DrawFocus(page);

    for (i = 0; i < page.elements.size(); i++) {
        const UiElement &e = page.elements[i];
        bool focused = active && e.id != 0 && e.id == page.focus;
        if (e.tab != tab) continue;
        x = (float)e.x;
        y = (float)e.y;
        alpha = e.enabled ? 1 : DISABLED_ALPHA;
        switch (e.kind) {
        case UI_ITEM:
            PutText(e.text, SIZE_TEXT, false, e.width - 2 * PADDING, x + PADDING, y, (float)e.height, LEFT, WHITE, alpha);
            PutText(e.value, SIZE_SMALL, false, e.width / 2 - PADDING, x + e.width / 2, y, (float)e.height, RIGHT, BLUE, alpha);
            break;
        case UI_FIELD:
            DrawField(page, e, active);
            break;
        case UI_CAP:
            PutText(e.text, e.width > ROW * 2 ? SIZE_SMALL : SIZE_TEXT, false, e.width, x, y, (float)e.height, CENTER, WHITE, 1);
            break;
        case UI_COMMAND:
            PutText(e.text, SIZE_SMALL, false, e.width, x, y, (float)e.height, CENTER, focused || page.style == UI_DIALOG ? WHITE : BLUE, alpha);
            break;
        case UI_CHECKBOX:
        case UI_RADIO:
            if (e.tab >= 0) {
                float mx = x + e.width - UIART_MARK - 6, my = y + (e.height - UIART_MARK) / 2;
                Put(Art(e.kind == UI_RADIO ? UIART_RADIO : UIART_CHECKBOX), mx, my, UIART_MARK, UIART_MARK, 0xFFFFFFFFu, 1);
                if (e.checked) Put(Art(e.kind == UI_RADIO ? UIART_BULLET : UIART_CHECK), mx, my, UIART_MARK, UIART_MARK, 0xFFFFFFFFu, 1);
                PutText(e.text, SIZE_TEXT, false, e.width - 2 * PADDING - UIART_MARK, x + PADDING, y, (float)e.height, LEFT, WHITE, alpha);
                break;
            }
            if (e.checked) Put(Art(e.kind == UI_RADIO ? UIART_BULLET : UIART_CHECK), x, y, UIART_MARK, UIART_MARK, 0xFFFFFFFFu, 1);
            PutText(e.text, SIZE_TEXT, false, e.width - MARK_X, x + MARK_X, y, (float)e.height, LEFT, WHITE, alpha);
            break;
        case UI_CODE:
            PutText(e.text, SIZE_CODE, false, e.width, x, y, 0, LEFT, WHITE, 1);
            break;
        case UI_BUSY:
            if (page.style == UI_START) {
                PutText(e.text, SIZE_TEXT, false, e.width, x, y, 0, CENTER, WHITE, 1);
                DrawBusy(x + (e.width - START_BUSY) / 2, y + ROW, START_BUSY);
                break;
            }
            DrawBusy(x - 8, y, 56);
            PutText(e.text, SIZE_TEXT, false, e.width - 60, x + 60, y, (float)e.height, LEFT, WHITE, 1);
            break;
        default:
            if (page.style == UI_TABS) PutText(e.text, SIZE_SMALL, false, e.width - 2 * PADDING, x + PADDING, y, 0, LEFT, textColor, 1);
            else PutText(e.text, SIZE_TEXT, false, e.width, x, y, 0, page.style == UI_START ? CENTER : LEFT, textColor, 1);
            break;
        }
    }
    if (m_gleamOn == &page && (tab < 0 || tab == page.tab)) DrawGleam();
}

bool Ui::Tick(unsigned long ms)
{
    size_t i;
    bool busy = false;

    if (!m_ticked) {                        // what was shown before the first frame starts now
        m_ticked = true;
        m_pageStart = m_dialogStart = m_focusStart = m_tabStart = m_scrollStart = m_gleamStart = m_tabFocusStart = ms;
    }
    m_now = ms;
    if (Part(m_pageStart, PAGE_MS) >= 1) m_pageMoves = false;
    if (Part(m_dialogStart, DIALOG_MS) >= 1) m_dialogMoves = m_dialogLeaves = false;
    if (m_gleamOn != NULL && (m_now - m_gleamStart >= (unsigned long)GleamTime() || (m_gleamOn == &m_old && !m_pageMoves) ||
        (m_gleamOn == &m_dialog && !m_dialogOpen && !m_dialogLeaves))) m_gleamOn = NULL;
    if (m_now - m_focusStart >= FOCUS_MS && m_focusMoves) {
        m_focusMoves = false;
        m_focusFrom = m_focusTo;
    }
    if (m_now - m_tabStart >= TAB_MS) m_tabMoves = false;
    if (m_now - m_scrollStart >= SCROLL_MS) m_scrollMoves = false;
    if (m_now - m_tabFocusStart >= TAB_FOCUS_MS) m_tabFocusFrom = m_tabFocusTo;
    for (i = 0; i < Active().elements.size(); i++) if (Active().elements[i].kind == UI_BUSY) busy = true;
    for (i = 0; i < m_page.elements.size(); i++) if (m_page.elements[i].kind == UI_BUSY) busy = true;
    return busy || m_pageMoves || m_dialogMoves || m_focusMoves || m_tabMoves || m_scrollMoves || m_gleamOn != NULL ||
        m_tabFocusFrom != m_tabFocusTo;
}

static UiArtId Backdrop(const UiPage &page) { return page.style == UI_START ? UIART_START : UIART_BACKGROUND; }

bool Ui::Layout(int width, int height)
{
    std::map<TextKey, Text>::iterator t, next;
    RasterRect screen(0, 0, width, height);
    float at = 1, dim, shown, sx = (float)width / UI_WIDTH, sy = (float)height / UI_HEIGHT;
    bool same, first = m_old.elements.empty() && m_old.name.empty();
    size_t i, k;

    m_items.swap(m_last);
    m_items.clear();
    for (t = m_texts.begin(); t != m_texts.end(); ++t) t->second.used = false;

    m_alpha = m_zoom = 1;
    m_dx = m_dy = 0;
    Art(UIART_GLEAM);                       // now, because later the light would have to wait for it
    if (m_pageMoves) {
        at = Part(m_pageStart, PAGE_MS);
        at = 1 - (1 - at) * (1 - at) * (1 - at);
    }
    // The start screen is the first after the boot picture: its background appears around the logo
    same = !m_pageMoves || Backdrop(m_old) == Backdrop(m_page);
    if (!same && !first) Put(Art(Backdrop(m_old)), 0, 0, UI_WIDTH, UI_HEIGHT, 0xFFFFFFFFu, 1);
    Put(Art(Backdrop(m_page)), 0, 0, UI_WIDTH, UI_HEIGHT, 0xFFFFFFFFu, same ? 1 : at);
    // A page below a dialog steps back
    shown = m_dialogMoves ? Part(m_dialogStart, DIALOG_MS) : 1;
    if (!m_dialogOpen) shown = m_dialogLeaves ? 1 - shown : 0;
    dim = 1 - 0.6f * shown;
    same = m_pageMoves && (m_old.style == m_page.style || (first && m_page.style == UI_START));
    if (m_pageMoves && !same) DrawFurniture(m_old, 1 - at);
    DrawFurniture(m_page, same ? 1 : at);
    if (m_pageMoves) {
        m_alpha = (at < 0.5f ? 1 - 2 * at : 0) * dim;   // is gone before the new one is in its way
        m_dx = m_old.style == UI_START ? 0 : (float)floor(-m_direction * PAGE_SHIFT * at);
        DrawPage(m_old, true);
    }
    m_alpha = (m_pageMoves ? (at > 0.3f ? (at - 0.3f) / 0.7f : 0) : 1) * dim;
    m_dx = m_page.style == UI_START ? 0 : (float)floor(m_direction * PAGE_SHIFT * (1 - at) + 0.5f);
    DrawPage(m_page, !m_dialogOpen);
    if (m_dialogOpen || m_dialogLeaves) {
        m_alpha = shown;
        m_dx = 0;
        m_dy = m_dialogOpen ? (float)floor(24 * (1 - shown)) : 0;
        DrawPage(m_dialog, true);
    }

    for (i = 0; i < m_items.size(); i++) {
        RasterItem &item = m_items[i];
        if (width != UI_WIDTH || height != UI_HEIGHT) {
            item.matrix.a *= sx; item.matrix.c *= sx; item.matrix.e *= sx;
            item.matrix.b *= sy; item.matrix.d *= sy; item.matrix.f *= sy;
            for (k = 0; k < item.gradients.size(); k++) {
                item.gradients[k].u /= sx;
                item.gradients[k].v /= sy;
            }
        }
        item.Prepare(screen);
    }
    if (m_overlay != NULL) m_overlay->Add(&m_items, width, height);
    // Text that is no longer on the screen
    for (t = m_texts.begin(); !m_pageMoves && t != m_texts.end(); t = next) {
        next = t;
        ++next;
        if (t->second.used) continue;
        if (t->second.image != NULL) t->second.image->Release();
        m_texts.erase(t);
    }
    return !(m_items == m_last);
}
