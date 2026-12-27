/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// pairing.h - pairing with a Media Center PC and receiving its credentials
//
// The device side of [MS-DTAG] (trust from a PIN that the user types on the
// PC) and [MS-RXAD] (the paired PC delivers address, user name and password
// for the RDP session, signed with its certificate). No sockets, files or
// clock: the caller passes requests in and implements PairingHost.
//
#ifndef PIMCX_PAIRING_H
#define PIMCX_PAIRING_H

#include <string>
#include <vector>
#include "crypto.h"
#include "upnp.h"

struct PairedHost {
    std::string id;                 // "uuid:..."
    std::string certificate;        // as received: base64 with a 6-byte header
};

struct Experience {
    std::string hostId, address, user, password;
    int port;
};

// What to call the PC: its name, which is in the account that Media Center makes for the
// extender ("Mcx1-NAME"), or the address if the account has another form.
std::string HostName(const std::string &user, const std::string &address);

// The key that the user types in Media Center, "1234-5678". Only the first
// SETUP_PIN_DIGITS digits, the pin, are secret and used for pairing. Media
// Center finds the device by the next three, and the last is a check digit.
#define SETUP_PIN_DIGITS    4
std::string SetupKey(const std::string &pin, const std::string &rootUuid);

class PairingHost
{
public:
    // Cryptographically strong random bytes; false if there are none
    virtual bool RandomBytes(unsigned char *out, size_t size) = 0;
    // Trust is established: store the host for AddHost at the next start
    virtual void OnPaired(const PairedHost &host) = 0;
    // The attempt is over without success. The PIN must not be used again.
    virtual void OnPairingFailed(const char *reason) = 0;
    virtual void OnExperience(const Experience &e) = 0;
    virtual void OnInhibit(const std::string &hostId, unsigned long reason, const std::string &message) = 0;
    virtual void OnLog(const std::string &text) = 0;
};

class Pairing
{
public:
    Pairing();

    // Certificate and private key are DER. False if they do not fit together
    // or the certificate is not for identity.deviceUuid.
    bool Init(PairingHost *host, const UpnpIdentity &identity, const std::string &certificate,
        const std::string &privateKey);
    void AddHost(const PairedHost &host);

    // Waits for a PC with this PIN, replacing any attempt in progress.
    // nowMs is any millisecond counter; it may wrap.
    void StartPairing(const std::string &pin, unsigned long nowMs);
    bool IsPairing() const { return m_state != IDLE; }
    // Call at least every few seconds: ends an attempt after a minute's silence
    void Poll(unsigned long nowMs);

    std::string HandleHttp(const HttpRequest &request, unsigned long nowMs);
    const UpnpIdentity &Identity() const { return m_identity; }

private:
    enum State { IDLE, EXCHANGING, COMMITTING, VALIDATING, CONFIRMING };

    std::string Dispatch(const HttpRequest &request, unsigned long nowMs);
    std::string Trust(const std::string &action, const std::string &body);
    std::string Exchange(const std::string &body);
    std::string Commit(const std::string &body);
    std::string Validate(const std::string &body);
    std::string Confirm(const std::string &body);
    std::string AcquireNonce(const std::string &body);
    std::string Advertise(const std::string &action, const std::string &body);
    std::string Fail(int code, const char *description, const char *reason);
    std::string PinPart(int iteration) const;
    bool NewNonce(std::string *nonce);
    void Reset();

    PairingHost *m_host;
    UpnpIdentity m_identity;
    RsaKey m_key;
    std::string m_certificate;      // as sent
    std::vector<PairedHost> m_hosts;

    State m_state;
    unsigned long m_lastMs;
    std::string m_pin;
    int m_rounds, m_iteration;
    PairedHost m_peer;
    std::string m_peerConfirm, m_peerValidate;      // the host's authenticators
    std::string m_confirmNonce, m_validateNonce;    // ours

    bool m_adNonceValid;
    unsigned long m_adNonce;
};

#endif
