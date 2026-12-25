/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// httprelay.h - offers a file of Media Center's HTTP server on this computer,
// in a form that Windows CE's DirectShow can use.
//
// Media Center's URL has no file extension and the server calls every file
// application/octet-stream, but CE chooses its filters by the extension. The
// server also refuses requests without the right DLNA header. So the relay looks
// at the file's first bytes, gives it a name that fits and adds the headers.
//
#ifndef PIMCX_HTTPRELAY_H
#define PIMCX_HTTPRELAY_H

#include <winsock2.h>
#include <windows.h>
#include <string>
#include <vector>

struct HttpFileKind
{
    const char *extension, *type;           // ".m4a", "audio/mp4"
    bool usable;                            // Windows CE has a reader for it
};
// By the first bytes (64 are enough); NULL: unknown
const HttpFileKind *HttpRecognize(const unsigned char *data, size_t size);

// Called on the relay's threads and in Open; not after Close
class HttpRelayHost
{
public:
    virtual ~HttpRelayHost() {}
    virtual void OnRelayLog(const std::string &text) = 0;
};

class HttpRelay
{
public:
    HttpRelay();
    ~HttpRelay();
    // Looks at the file and offers it. False: not available, or nothing for CE.
    // Takes as long as the server needs; Cancel ends it, from any thread.
    bool Open(const std::string &url, HttpRelayHost *host);
    void Cancel() { m_end = true; }         // ends all connections soon; before the next Open: Close
    void Close();                           // waits for the threads
    const std::string &Url() const { return m_local; }     // http://127.0.0.1:<port>/medium<extension>
    const HttpFileKind *Kind() const { return m_kind; }
    unsigned __int64 Size() const { return m_size; }
    unsigned long Requests() const { return m_requests; }

private:
    struct Client { HttpRelay *relay; SOCKET s; HANDLE thread; volatile bool done; };
    struct Answer { bool connected; int status; std::string head; std::string body; };     // body: what has come with the head

    static DWORD WINAPI ListenProc(LPVOID param);
    static DWORD WINAPI ClientProc(LPVOID param);
    void Listen();
    void Serve(SOCKET s);
    bool Listener();
    SOCKET Connect();
    SOCKET Ask(unsigned __int64 from, unsigned __int64 to, Answer *answer);
    bool Look();
    bool Send(SOCKET s, const char *data, size_t size);
    int Receive(SOCKET s, char *buffer, int size, DWORD timeout);
    void Log(const char *format, ...);

    HttpRelayHost *m_host;
    std::string m_server, m_path, m_local;
    sockaddr_in m_address;
    const HttpFileKind *m_kind;
    unsigned __int64 m_size;
    bool m_started;                         // Winsock
    volatile bool m_interactive;            // transfer mode that the server wants
    volatile bool m_end;
    volatile LONG m_requests;
    SOCKET m_listen;
    HANDLE m_thread;
    std::vector<Client *> m_clients;        // of the listening thread
};

#endif
