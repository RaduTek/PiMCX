/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// replay.cpp - shows a recording (Record=1 or -record) without the PC, see app.h
//
// The scene data goes to the session at the pace of the recording, so the frame times can be
// compared between versions of the program. All of it is read first: the drive does not count.
//
#include "app.h"
#include <vector>

#define MAX_REPLAY_BYTES    (128 * 1024 * 1024)
#define LEAD_MS             500             // before the first data
#define TAIL_MS             2000            // after the last

static HANDLE s_hThread, s_hEnd;
static std::vector<BYTE> s_file;

static DWORD WINAPI ReplayThread(LPVOID)
{
    DWORD start = GetTickCount(), header[2], first = 0, due;
    size_t pos = 0;
    long wait;
    BOOL fFirst = TRUE;

    while (s_file.size() - pos >= sizeof(header)) {
        memcpy(header, &s_file[pos], sizeof(header));
        pos += sizeof(header);
        if (header[1] == 0) continue;
        if (header[1] > s_file.size() - pos) break;
        if (fFirst) first = header[0];
        fFirst = FALSE;
        due = start + LEAD_MS + header[0] - first;
        wait = (long)(due - GetTickCount());
        if (wait > 0 && WaitForSingleObject(s_hEnd, wait) != WAIT_TIMEOUT) return 0;
        // The data stays where it is until ReplayStop
        while (!PostMessage(g_hMain, WM_APP_REPLAY, header[1], (LPARAM)&s_file[pos]))
            if (WaitForSingleObject(s_hEnd, 10) != WAIT_TIMEOUT) return 0;
        pos += header[1];
    }
    if (WaitForSingleObject(s_hEnd, TAIL_MS) == WAIT_TIMEOUT) PostMessage(g_hMain, WM_APP_REPLAY, 0, 0);
    return 0;
}

BOOL ReplayStart(const WCHAR *path)
{
    HANDLE hFile = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, got = 0;
    BOOL fRead;

    if (hFile == INVALID_HANDLE_VALUE) {
        Log("ERROR cannot open %ls (%lu)", path, GetLastError());
        return FALSE;
    }
    size = GetFileSize(hFile, NULL);
    fRead = size != 0 && size <= MAX_REPLAY_BYTES;
    if (fRead) {
        s_file.resize(size);
        fRead = ReadFile(hFile, &s_file[0], size, &got, NULL) && got == size;
    }
    CloseHandle(hFile);
    if (!fRead) {
        Log("ERROR cannot read %ls, %lu bytes", path, size);
        return FALSE;
    }
    Log("replay of %ls, %lu KB", path, size / 1024);
    s_hEnd = CreateEvent(NULL, TRUE, FALSE, NULL);
    s_hThread = CreateThread(NULL, 0, ReplayThread, NULL, 0, NULL);
    return s_hThread != NULL;
}

void ReplayStop(void)
{
    if (s_hThread == NULL) return;
    SetEvent(s_hEnd);
    WaitForSingleObject(s_hThread, INFINITE);
    CloseHandle(s_hThread);
    CloseHandle(s_hEnd);
    s_hThread = NULL;
}
