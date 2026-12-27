/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// panels.cpp - the panels of core/osd above Media Center and the setup screens, see app.h
//
// They are shown by the main thread and drawn by others, each with images of its own.
//
#include "app.h"
#include "../core/osd.h"
#include "../platform/shared/gditext.h"

static volatile LONG s_level, s_muted;
static volatile LONG s_volumeTick, s_noticeTick;    // when they were shown; 0: never, or no longer

static void ShowNow(volatile LONG *tick)
{
    InterlockedExchange((LONG *)tick, (LONG)(GetTickCount() | 1));
    SetupWake();
}

static bool Shown(LONG tick, DWORD ms, DWORD *age)
{
    if (tick == 0) return false;
    *age = GetTickCount() - (DWORD)tick;
    if ((LONG)*age < 0) *age = 0;                   // the tick is made odd
    return *age < ms;
}

void OsdShowVolume(int level, BOOL fMuted)
{
    InterlockedExchange((LONG *)&s_level, level);
    InterlockedExchange((LONG *)&s_muted, fMuted);
    ShowNow(&s_volumeTick);
}

void OsdShowNotice(void) { ShowNow(&s_noticeTick); }
void OsdHideNotice(void) { InterlockedExchange((LONG *)&s_noticeTick, 0); }

BOOL OsdNoticeShown(void)
{
    DWORD age;

    return Shown(s_noticeTick, OSD_NOTICE_MS, &age);
}

BOOL OsdMoves(void)
{
    DWORD age;

    // With one more picture without them
    return Shown(s_volumeTick, OSD_VOLUME_MS + 100, &age) || Shown(s_noticeTick, OSD_NOTICE_MS + 100, &age);
}

class COsd : public RasterOverlay
{
public:
    COsd() : m_volume(&m_text), m_notice(&m_text, "Press the power button again", "to exit Media Center") {}
    void Add(std::vector<RasterItem> *items, int width, int height)
    {
        DWORD age;

        if (Shown(s_noticeTick, OSD_NOTICE_MS, &age)) m_notice.Add(items, width, height, age);
        if (Shown(s_volumeTick, OSD_VOLUME_MS, &age)) m_volume.Add(items, width, height, s_level, s_muted != 0, age);
    }

private:
    GdiText m_text;
    VolumePanel m_volume;
    NoticePanel m_notice;
};

RasterOverlay *OsdNew(void) { return new COsd; }
