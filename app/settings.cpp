/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// settings.cpp - pimcx.ini: name=value lines, see app.h and pimcx.ini.example
//
#define _CRT_SECURE_NO_DEPRECATE 1
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Settings g_settings = { L"", L"", L"", L"", 3390, 1280, 720, -1, TRUE, FALSE, TRUE, TRUE, TRUE, FALSE, TRUE, TRUE, FALSE, "" };

void ExePath(const WCHAR *name, WCHAR *path)
{
    WCHAR *p;

    GetModuleFileName(NULL, path, MAX_PATH);
    if (_wcsnicmp(path, L"\\Windows\\", 9) == 0) {
        // Part of the image (os/PiMCX): PiMCXSetup.exe makes this folder on the card
        wcscpy(path, L"\\PiMCX\\");
        CreateDirectory(L"\\PiMCX", NULL);
    }
    p = wcsrchr(path, L'\\');
    p = (p != NULL) ? p + 1 : path;
    wcsncpy(p, name, MAX_PATH - (p - path));
    path[MAX_PATH - 1] = 0;
}

static void SetText(WCHAR *dst, int cch, const char *value)
{
    if (MultiByteToWideChar(CP_UTF8, 0, value, -1, dst, cch) == 0)
        MultiByteToWideChar(CP_ACP, 0, value, -1, dst, cch);
    dst[cch - 1] = 0;
}

static void Setting(const char *name, const char *value)
{
    if (_stricmp(name, "Host") == 0) SetText(g_settings.host, 128, value);
    else if (_stricmp(name, "User") == 0) SetText(g_settings.user, 128, value);
    else if (_stricmp(name, "Domain") == 0) SetText(g_settings.domain, 128, value);
    else if (_stricmp(name, "Password") == 0) SetText(g_settings.password, 256, value);
    else if (_stricmp(name, "Port") == 0) g_settings.port = atoi(value);
    else if (_stricmp(name, "Width") == 0) g_settings.width = atoi(value);
    else if (_stricmp(name, "Height") == 0) g_settings.height = atoi(value);
    else if (_stricmp(name, "Compress") == 0) g_settings.compress = atoi(value) != 0;
    else if (_stricmp(name, "Threads") == 0) {
        g_plane.SetThreads(atoi(value));
        Log("drawing threads: %d (0 = one per processor)", atoi(value));
    }
    else if (_stricmp(name, "Wrap") == 0) g_settings.wrap = atoi(value) != 0;
    else if (_stricmp(name, "Caps") == 0) {
        strncpy(g_settings.caps, value, sizeof(g_settings.caps) - 1);
        g_settings.caps[sizeof(g_settings.caps) - 1] = 0;
    }
    else if (_stricmp(name, "Record") == 0) g_settings.record = atoi(value) != 0;
    else if (_stricmp(name, "Sounds") == 0) g_settings.sounds = atoi(value) != 0;
    else if (_stricmp(name, "Files") == 0) g_settings.files = atoi(value) != 0;
    else if (_stricmp(name, "OpenGL") == 0) g_settings.opengl = atoi(value) != 0;
    else if (_stricmp(name, "AutoConnect") == 0) g_settings.connect = atoi(value) != 0;
    else if (_stricmp(name, "SkipKeys") == 0) g_settings.skip = atoi(value) != 0;
    else if (_stricmp(name, "Display") == 0) g_settings.display = atoi(value) != 0;
    else Log("settings: unknown setting \"%.32s\" ignored", name);
}

static BOOL ReadFileSettings(const WCHAR *name)
{
    WCHAR path[MAX_PATH];
    char buf[4096], *line, *next, *eq;
    HANDLE h;
    DWORD cb = 0;

    ExePath(name, path);
    h = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    ReadFile(h, buf, sizeof(buf) - 1, &cb, NULL);
    CloseHandle(h);
    buf[cb] = 0;

    line = buf;
    if (cb >= 3 && memcmp(buf, "\xEF\xBB\xBF", 3) == 0) line += 3;
    for (; line != NULL; line = next) {
        next = strchr(line, '\n');
        if (next != NULL) *next++ = 0;
        line[strcspn(line, "\r")] = 0;
        if (line[0] == ';' || line[0] == 0) continue;
        eq = strchr(line, '=');
        if (eq == NULL) continue;
        *eq = 0;
        Setting(line, eq + 1);
    }
    memset(buf, 0, sizeof(buf));
    return TRUE;
}

BOOL ReadSettings(void)
{
    BOOL fFound;

    g_settings.host[0] = g_settings.user[0] = g_settings.password[0] = 0;
    fFound = ReadFileSettings(L"pimcx.ini");
    ReadFileSettings(L"settings.ini");
    if (!fFound) {
        Log("no pimcx.ini: waiting for the PC's credentials");
        return FALSE;
    }
    if (g_settings.host[0] == 0 || g_settings.user[0] == 0 || g_settings.password[0] == 0) {
        Log("ERROR pimcx.ini needs Host, User and Password");
        return FALSE;
    }
    Log("host %ls port %d, %dx%d, wrap %d (password not logged)", g_settings.host, g_settings.port,
        g_settings.width, g_settings.height, g_settings.wrap);
    if (g_settings.caps[0] == 0) strcpy(g_settings.caps, SESSION_DEFAULT_CAPS);
    Log("capabilities: %s", g_settings.caps);
    return TRUE;
}

// A file of its own: the pairing thread writes pimcx.ini at any time
BOOL WriteChoices(void)
{
    WCHAR path[MAX_PATH];
    char text[256];
    HANDLE h;
    DWORD done = 0;
    BOOL ok;

    ExePath(L"settings.ini", path);
    h = CreateFile(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    sprintf(text, "AutoConnect=%d\r\nSounds=%d\r\nOpenGL=%d\r\nWidth=%d\r\nHeight=%d\r\nSkipKeys=%d\r\n", g_settings.connect != 0, g_settings.sounds != 0,
        g_settings.opengl != 0, g_settings.width, g_settings.height, g_settings.skip != 0);
    ok = WriteFile(h, text, (DWORD)strlen(text), &done, NULL) && done == strlen(text);
    FlushFileBuffers(h);
    CloseHandle(h);
    return ok;
}
