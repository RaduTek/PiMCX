// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// filewriter.h - writes a file in a thread of its own: writing to a USB drive
// or card, and flushing above all, can take seconds
//
#ifndef PIMCX_FILEWRITER_H
#define PIMCX_FILEWRITER_H

#include <windows.h>
#include <string>
#include <vector>

class FileWriter
{
public:
    FileWriter();
    ~FileWriter();
    bool Open(const WCHAR *path, int priority);     // priority of the thread
    bool IsOpen() const { return m_thread != NULL; }
    void Write(const std::string &data, bool flush);    // returns at once
    size_t Waiting();                               // bytes not written yet
    bool WaitWritten(DWORD ms);                     // false: not all is written
    void Close();                                   // after writing everything

private:
    static DWORD WINAPI ThreadProc(LPVOID param);
    void Run();

    CRITICAL_SECTION m_lock;                        // for the next three
    std::vector<std::string *> m_items;
    size_t m_waiting;
    bool m_flush;
    volatile bool m_end;
    HANDLE m_file, m_event, m_thread;
};

#endif
