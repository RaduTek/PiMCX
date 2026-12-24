// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// filewriter.cpp - see filewriter.h
//
#include "filewriter.h"

#define BLOCK_BYTES         (256 * 1024)

FileWriter::FileWriter()
    : m_waiting(0), m_flush(false), m_end(false), m_file(INVALID_HANDLE_VALUE), m_event(NULL), m_thread(NULL)
{
    InitializeCriticalSection(&m_lock);
}

FileWriter::~FileWriter()
{
    Close();
    DeleteCriticalSection(&m_lock);
}

bool FileWriter::Open(const WCHAR *path, int priority)
{
    Close();
    m_end = false;
    m_file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    if (m_file == INVALID_HANDLE_VALUE) return false;
    m_event = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (m_event != NULL) m_thread = CreateThread(NULL, 0, ThreadProc, this, 0, NULL);
    if (m_thread == NULL) {
        Close();
        return false;
    }
    SetThreadPriority(m_thread, priority);
    return true;
}

void FileWriter::Write(const std::string &data, bool flush)
{
    std::string *item;

    if (m_thread == NULL) return;
    item = new std::string(data.data(), data.size());
    EnterCriticalSection(&m_lock);
    m_items.push_back(item);
    m_waiting += item->size();
    if (flush) m_flush = true;
    LeaveCriticalSection(&m_lock);
    SetEvent(m_event);
}

size_t FileWriter::Waiting()
{
    size_t waiting;

    EnterCriticalSection(&m_lock);
    waiting = m_waiting;
    LeaveCriticalSection(&m_lock);
    return waiting;
}

bool FileWriter::WaitWritten(DWORD ms)
{
    DWORD start = GetTickCount();

    while (Waiting() != 0) {
        if (GetTickCount() - start >= ms) return false;
        Sleep(10);
    }
    return true;
}

void FileWriter::Close()
{
    if (m_thread != NULL) {
        m_end = true;
        SetEvent(m_event);
        WaitForSingleObject(m_thread, INFINITE);
        CloseHandle(m_thread);
        m_thread = NULL;
    }
    if (m_event != NULL) CloseHandle(m_event);
    m_event = NULL;
    if (m_file != INVALID_HANDLE_VALUE) CloseHandle(m_file);
    m_file = INVALID_HANDLE_VALUE;
}

DWORD WINAPI FileWriter::ThreadProc(LPVOID param)
{
    ((FileWriter *)param)->Run();
    return 0;
}

void FileWriter::Run()
{
    std::vector<std::string *> items;
    std::string block;
    DWORD written;
    bool end, flush;
    size_t i, size;

    do {
        WaitForSingleObject(m_event, INFINITE);
        end = m_end;
        EnterCriticalSection(&m_lock);
        items.swap(m_items);
        flush = m_flush;
        m_flush = false;
        LeaveCriticalSection(&m_lock);
        size = 0;
        for (i = 0; i < items.size(); i++) {
            // Together, because every small write costs as much as a large one
            block += *items[i];
            size += items[i]->size();
            delete items[i];
            if (block.size() < BLOCK_BYTES && i + 1 < items.size()) continue;
            WriteFile(m_file, block.data(), (DWORD)block.size(), &written, NULL);
            block.erase();
        }
        items.clear();
        if (flush) FlushFileBuffers(m_file);
        EnterCriticalSection(&m_lock);
        m_waiting -= size;
        LeaveCriticalSection(&m_lock);
    } while (!end);
}
