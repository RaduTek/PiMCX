/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// volume.cpp - the volume keys of remote and keyboard: CE's system volume, and showing it
//
// Media Center could show a volume, too (capabilities VOL and MUT), but it is the one of its session
// on the PC, which no sound passes through.
//
// The level is kept where CE's control panel and CEonPi's voltray.exe keep it. If voltray runs, the
// keys are its own.
//
#include "app.h"
#include <mmsystem.h>
#include "../core/volumebar.h"
#include "../platform/shared/gditext.h"

#define KEY             L"ControlPanel\\Volume"
#define VALUE           L"Volume"
#define REPEAT_DELAY_MS 400                 // while a key is held
#define REPEAT_MS       80
#define SAVE_MS         1000                // after the last change: the registry is on the card
#ifndef MOD_KEYUP
#define MOD_KEYUP       0x1000
#endif

static volatile LONG s_level = VOLUMEBAR_MAX, s_muted, s_shown;       // s_shown: when it was changed, 0: never
static BOOL s_fKeys, s_fUnsaved;
static int s_held;                          // hot key

static DWORD ToWave(int level)
{
    DWORD w = (DWORD)level * 0xFFFF / VOLUMEBAR_MAX;

    return w | (w << 16);
}

static int FromWave(DWORD volume)
{
    DWORD l = LOWORD(volume), r = HIWORD(volume);

    return (int)(((l > r ? l : r) * VOLUMEBAR_MAX + 0x7FFF) / 0xFFFF);
}

static void Apply(void)
{
    MMRESULT result = waveOutSetVolume((HWAVEOUT)0, s_muted ? 0 : ToWave(s_level));

    if (result != MMSYSERR_NOERROR) Log("ERROR volume: waveOutSetVolume %u", result);
}

static void Save(void)
{
    DWORD volume = ToWave(s_level), other;
    HKEY key;

    KillTimer(g_hMain, TIMER_VOLUME_SAVE);
    if (!s_fUnsaved) return;
    s_fUnsaved = FALSE;
    if (RegCreateKeyEx(HKEY_CURRENT_USER, KEY, 0, NULL, 0, 0, NULL, &key, &other) != ERROR_SUCCESS) return;
    RegSetValueEx(key, VALUE, 0, REG_DWORD, (const BYTE *)&volume, sizeof(volume));
    RegCloseKey(key);
    RegFlushKey(HKEY_CURRENT_USER);
}

static void Release(void)
{
    KillTimer(g_hMain, TIMER_VOLUME);
    s_held = 0;
}

static void Change(int key)
{
    int level = s_level;

    if (key == HOTKEY_MUTE) InterlockedExchange((LONG *)&s_muted, !s_muted);
    else {
        level += key == HOTKEY_LOUDER ? 1 : -1;
        InterlockedExchange((LONG *)&s_level, level < 0 ? 0 : level > VOLUMEBAR_MAX ? VOLUMEBAR_MAX : level);
        InterlockedExchange((LONG *)&s_muted, 0);
    }
    Apply();
    InterlockedExchange((LONG *)&s_shown, (LONG)(GetTickCount() | 1));
    SetupWake();
    if (key != HOTKEY_MUTE) {
        s_fUnsaved = TRUE;
        SetTimer(g_hMain, TIMER_VOLUME_SAVE, SAVE_MS, NULL);
    }
}

void VolumeKey(int key, LPARAM lParam)
{
    if (LOWORD(lParam) & MOD_KEYUP) {
        if (key == s_held) Release();
        return;
    }
    Release();
    Change(key);
    if (key == HOTKEY_MUTE) return;
    s_held = key;
    SetTimer(g_hMain, TIMER_VOLUME, REPEAT_DELAY_MS, NULL);
}

void VolumeTimer(WPARAM timer)
{
    if (timer == TIMER_VOLUME_SAVE) Save();
    else if (s_held == 0 || s_level == (s_held == HOTKEY_LOUDER ? VOLUMEBAR_MAX : 0)) Release();
    else {
        Change(s_held);
        SetTimer(g_hMain, TIMER_VOLUME, REPEAT_MS, NULL);
    }
}

void VolumeStart(void)
{
    DWORD volume = 0, size = sizeof(volume), type = 0;
    HKEY key;

    s_fKeys = RegisterHotKey(g_hMain, HOTKEY_MUTE, 0, VK_VOLUME_MUTE) &&
        RegisterHotKey(g_hMain, HOTKEY_QUIETER, MOD_KEYUP, VK_VOLUME_DOWN) &&
        RegisterHotKey(g_hMain, HOTKEY_LOUDER, MOD_KEYUP, VK_VOLUME_UP);
    if (!s_fKeys) {
        Log("volume: another program has the keys (%lu)", GetLastError());
        VolumeStop();
        return;
    }
    if (RegOpenKeyEx(HKEY_CURRENT_USER, KEY, 0, 0, &key) == ERROR_SUCCESS) {
        if (RegQueryValueEx(key, VALUE, NULL, &type, (BYTE *)&volume, &size) != ERROR_SUCCESS) type = 0;
        RegCloseKey(key);
    }
    if (type == REG_DWORD || waveOutGetVolume((HWAVEOUT)0, &volume) == MMSYSERR_NOERROR) s_level = FromWave(volume);
    Apply();
    Log("volume: %ld of %d", s_level, VOLUMEBAR_MAX);
}

void VolumeStop(void)
{
    if (s_fKeys && s_muted) {               // nothing else here could turn it on again
        s_muted = 0;
        Apply();
    }
    Save();
    Release();
    UnregisterHotKey(g_hMain, HOTKEY_MUTE);
    UnregisterHotKey(g_hMain, HOTKEY_QUIETER);
    UnregisterHotKey(g_hMain, HOTKEY_LOUDER);
    s_fKeys = FALSE;
}

BOOL VolumeShown(void)
{
    LONG shown = s_shown;

    return shown != 0 && GetTickCount() - (DWORD)shown < VOLUMEBAR_MS + 100;     // one picture without it
}

class CVolumeOverlay : public RasterOverlay
{
public:
    CVolumeOverlay() : m_bar(&m_text) {}
    void Add(std::vector<RasterItem> *items, int width, int height)
    {
        LONG shown = s_shown;
        DWORD age = GetTickCount() - (DWORD)shown;

        if ((long)age < 0) age = 0;         // the tick is rounded up
        if (shown != 0) m_bar.Add(items, width, height, s_level, s_muted != 0, age);
    }

private:
    GdiText m_text;
    VolumeBar m_bar;
};

RasterOverlay *VolumeNewOverlay(void) { return new CVolumeOverlay; }
