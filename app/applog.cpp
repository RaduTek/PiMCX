/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// applog.cpp - pimcx.log and the log in the window, see app.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include "app.h"
#include "../platform/ce/gpumemory.h"
#include <stdio.h>
#include <stdarg.h>
#include <tlhelp32.h>
#include "../platform/ce/filewriter.h"

#define MAX_LOG_LINES       500             // in the window

static FileWriter s_log;
static DWORD s_startTick;
static HWND s_hList;

void LogOpen(void)
{
    WCHAR path[MAX_PATH], old[MAX_PATH];

    s_startTick = GetTickCount();
    ExePath(L"pimcx.log", path);
    ExePath(L"pimcx-old.log", old);          // of the run before: after a crash the program starts again
    DeleteFile(old);
    MoveFile(path, old);
    s_log.Open(path, THREAD_PRIORITY_NORMAL);
    if (!s_log.IsOpen()) Log("ERROR cannot write %ls", path);
}

void LogClose(void) { s_log.Close(); }
void LogWindow(HWND hList) { s_hList = hList; }
DWORD LogTime(void) { return GetTickCount() - s_startTick; }
bool LogWaitWritten(DWORD ms) { return s_log.WaitWritten(ms); }

void Log(const char *fmt, ...)
{
    char text[640];
    WCHAR wide[640];
    DWORD t = GetTickCount() - s_startTick;
    int n, len;
    va_list args;

    n = _snprintf(text, sizeof(text) - 3, "%6lu.%03lu ", t / 1000, t % 1000);
    va_start(args, fmt);
    len = _vsnprintf(text + n, sizeof(text) - 3 - n, fmt, args);
    va_end(args);
    len = (len < 0) ? (int)sizeof(text) - 3 : n + len;
    text[len] = 0;

    if (s_hList != NULL) {
        MultiByteToWideChar(CP_ACP, 0, text, -1, wide, 640);
        wide[639] = 0;
        if (SendMessage(s_hList, LB_GETCOUNT, 0, 0) >= MAX_LOG_LINES)
            SendMessage(s_hList, LB_DELETESTRING, 0, 0);
        n = (int)SendMessage(s_hList, LB_ADDSTRING, 0, (LPARAM)wide);
        SendMessage(s_hList, LB_SETTOPINDEX, n, 0);
    }
    text[len++] = '\r';
    text[len++] = '\n';
    s_log.Write(std::string(text, len), true);
}

BOOL LogHr(const char *what, HRESULT hr)
{
    if (FAILED(hr)) Log("ERROR %s: hr=0x%08lX", what, hr);
    return SUCCEEDED(hr);
}

void LogPost(const char *prefix, const std::string &text)
{
    std::string *p = new std::string(prefix + text);

    if (!PostMessage(g_hMain, WM_APP_LOG, 0, (LPARAM)p)) delete p;
}

// How busy the processors and this program's threads were since the last call
void LogLoad(void)
{
    typedef BOOL (WINAPI *GETIDLE)(DWORD, LPDWORD);
    typedef HANDLE (WINAPI *SNAPSHOT)(DWORD, DWORD);
    typedef BOOL (WINAPI *CLOSESNAPSHOT)(HANDLE);
    typedef BOOL (WINAPI *WALK)(HANDLE, LPTHREADENTRY32);
    static const DWORD MAX_CPUS = 8, MAX_THREADS = 64;
    static GETIDLE s_getIdle;
    static SNAPSHOT s_snapshot;
    static CLOSESNAPSHOT s_closeSnapshot;
    static WALK s_walkFirst, s_walkNext;
    static DWORD s_last, s_cpus, s_idle[MAX_CPUS], s_ids[MAX_THREADS], s_used[MAX_THREADS], s_mainThread;
    static BOOL s_fReady, s_fSeen[MAX_THREADS];
    DWORD now = GetTickCount(), elapsed = now - s_last, i, idle, used, part;
    FILETIME created, ended, kernel, user;
    THREADENTRY32 entry;
    HANDLE list, thread;
    std::string text = "load: idle";
    char part_[64];

    if (!s_fReady) {
        HMODULE core = GetModuleHandle(L"coredll.dll"), help = LoadLibrary(L"toolhelp.dll");
        s_getIdle = (GETIDLE)GetProcAddress(core, L"CeGetIdleTimeEx");
        s_cpus = CeGetTotalProcessors();
        if (s_cpus > MAX_CPUS) s_cpus = MAX_CPUS;
        if (help != NULL) {
            s_snapshot = (SNAPSHOT)GetProcAddress(help, L"CreateToolhelp32Snapshot");
            s_closeSnapshot = (CLOSESNAPSHOT)GetProcAddress(help, L"CloseToolhelp32Snapshot");
            s_walkFirst = (WALK)GetProcAddress(help, L"Thread32First");
            s_walkNext = (WALK)GetProcAddress(help, L"Thread32Next");
        }
        s_mainThread = GetCurrentThreadId();
    }
    if (elapsed == 0) return;
    for (i = 0; i < s_cpus && s_getIdle != NULL; i++) {
        if (!s_getIdle(i + 1, &idle)) break;
        part = (idle - s_idle[i]) * 100 / elapsed;
        s_idle[i] = idle;
        sprintf(part_, " %lu%%", part);
        text += part_;
    }
    text += " per processor; threads:";
    list = s_snapshot != NULL && s_closeSnapshot != NULL && s_walkFirst != NULL && s_walkNext != NULL
        ? s_snapshot(TH32CS_SNAPTHREAD, 0) : INVALID_HANDLE_VALUE;
    if (list != INVALID_HANDLE_VALUE) {
        entry.dwSize = sizeof(entry);
        if (s_walkFirst(list, &entry)) do {
            if (entry.th32OwnerProcessID != GetCurrentProcessId()) continue;
            thread = OpenThread(THREAD_ALL_ACCESS, FALSE, entry.th32ThreadID);
            if (thread == NULL) continue;
            if (GetThreadTimes(thread, &created, &ended, &kernel, &user)) {
                // 32 bits of 100 ns are 7 minutes; only the difference counts
                used = kernel.dwLowDateTime + user.dwLowDateTime;
                for (i = 0; i < MAX_THREADS && s_ids[i] != 0 && s_ids[i] != entry.th32ThreadID; i++) ;
                if (i < MAX_THREADS) {
                    part = (used - s_used[i]) / 100 / elapsed;
                    s_ids[i] = entry.th32ThreadID;
                    s_used[i] = used;
                    s_fSeen[i] = TRUE;
                    if (part >= 2) {
                        if (s_ids[i] == s_mainThread) sprintf(part_, " main %lu%%", part);
                        else if (s_ids[i] == g_plane.ThreadId()) sprintf(part_, " drawing %lu%%", part);
                        else sprintf(part_, " %08lX %lu%%", s_ids[i], part);
                        text += part_;
                    }
                }
            }
            CloseHandle(thread);
        } while (s_walkNext(list, &entry));
        s_closeSnapshot(list);
        // Threads that have ended make room for new ones
        for (i = used = 0; i < MAX_THREADS; i++) {
            if (!s_fSeen[i]) continue;
            s_fSeen[i] = FALSE;
            s_ids[used] = s_ids[i];
            s_used[used++] = s_used[i];
        }
        for (; used < MAX_THREADS; used++) s_ids[used] = s_used[used] = 0;
    }
    MEMORYSTATUS memory;
    memory.dwLength = sizeof(memory);
    GlobalMemoryStatus(&memory);
    sprintf(part_, "; memory: %lu of %lu MB free, GPU %d MB", (DWORD)(memory.dwAvailPhys >> 20), (DWORD)(memory.dwTotalPhys >> 20),
        GpuMemoryFree());
    text += part_;
    if (s_fReady) Log("%s", text.c_str());      // the first time there is nothing to compare with
    s_fReady = TRUE;
    s_last = now;
}
