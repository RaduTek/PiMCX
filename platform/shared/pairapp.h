/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// pairapp.h - everything of a pairing program except its user interface:
// identity and paired PC in files, setup keys, the server. The same source for
// Windows CE and the desktop.
//
// Files in the folder: device.ini, device.cer and device.key from
// tools\make-certs.ps1; host.ini (the paired PC) and pimcx.ini (the
// credentials) are written here.
//
#ifndef PIMCX_PAIRAPP_H
#define PIMCX_PAIRAPP_H

#include "pairserver.h"

class PairApp : public PairingHost
{
public:
    PairApp();
    virtual ~PairApp() {}

    // Reads the files; false (and a log line) if there is no usable identity.
    // Waits for a new PC if none is paired yet or fPair is set.
    bool Open(const std::string &folder, bool fPair);
    // The PC of the folder and its credentials; the settings in pimcx.ini stay
    static bool Forget(const std::string &folder);
    // WSAStartup is up to the caller
    bool Start(const std::string &localAddress, int port, std::string *error);
    void Run(int timeoutMs);
    void Stop() { m_server.Stop(); }
    const std::string &Address() const { return m_server.Address(); }
    const std::string &Name() const { return m_identity.friendlyName; }

    // For the user interface
    virtual void OnLog(const std::string &text) = 0;
    virtual void OnSetupKey(const std::string &key) = 0;    // "" = none needed any more
    virtual void OnCredentials() {}                         // pimcx.ini has been written

    // PairingHost
    virtual bool RandomBytes(unsigned char *out, size_t size);
    virtual void OnPaired(const PairedHost &host);
    virtual void OnPairingFailed(const char *reason);
    virtual void OnExperience(const Experience &e);
    virtual void OnInhibit(const std::string &hostId, unsigned long reason, const std::string &message);

private:
    std::string m_folder;
    UpnpIdentity m_identity;
    Pairing m_pairing;
    PairServer m_server;
    bool m_fNewKey;
};

#endif
