/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// pairing.cpp - pairing with a Media Center PC, see pairing.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pairing.h"

using std::string;

#define ACTION_TIMEOUT_MS       60000
#define MIN_ROUNDS              2
#define MAX_ROUNDS              20
#define SIGNATURE_ALGORITHM     "rSASSA-PSS-Default-Identifier"

static string Decimal(unsigned long v)
{
    char text[16];

    sprintf(text, "%lu", v);
    return text;
}

static bool ParseNumber(const string &text, unsigned long *v)
{
    if (text.empty() || text.size() > 10 || text.find_first_not_of("0123456789") != string::npos) return false;
    *v = strtoul(text.c_str(), NULL, 10);
    return true;
}

// Certificates travel as base64 of 00 00 01 00, the size (2 bytes) and the DER
static string PackCertificate(const string &der)
{
    string s("\0\0\1\0", 4);

    s += (char)(der.size() >> 8);
    s += (char)der.size();
    return Base64Encode(s + der);
}

static bool UnpackCertificate(const string &text, string *der)
{
    string s;

    if (!Base64Decode(text, &s) || s.size() < 6) return false;
    if ((((size_t)(unsigned char)s[4] << 8) | (unsigned char)s[5]) != s.size() - 6) return false;
    *der = s.substr(6);
    return true;
}

static string LowerCase(string s)
{
    size_t i;

    for (i = 0; i < s.size(); i++) if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] + 32);
    return s;
}

// The endpoint's ID is in the certificate as an alternative name, "uuid:..."
static bool CertificateNames(const string &der, const string &id)
{
    return id.size() == 41 && LowerCase(id.substr(0, 5)) == "uuid:" &&
        LowerCase(der).find(LowerCase(id)) != string::npos;
}

string SetupKey(const string &pin, const string &rootUuid)
{
    unsigned long hash = 0;
    char text[8];
    string key;
    size_t i;
    int sum = 0;

    for (i = 0; i < rootUuid.size(); i++)
        hash = (((hash << 13) | (hash >> 19)) + (unsigned char)rootUuid[i]) & 0xFFFFFFFFUL;
    sprintf(text, "%03lu", hash % 997 + 2);
    key = pin + text;
    for (i = 0; i < key.size(); i++) sum += (key[i] - '0') * (i % 2 == 0 ? 3 : 1);     // as in a WPS PIN
    key += (char)('0' + (10 - sum % 10) % 10);
    return key.substr(0, 4) + "-" + key.substr(4);
}

Pairing::Pairing()
    : m_host(NULL), m_state(IDLE), m_lastMs(0), m_rounds(0), m_iteration(0), m_adNonceValid(false),
      m_adNonce(0)
{
}

string HostName(const string &user, const string &address)
{
    size_t i = 3;

    if (user.size() < 3 || (user[0] | 32) != 'm' || (user[1] | 32) != 'c' || (user[2] | 32) != 'x') return address;
    while (i < user.size() && user[i] >= '0' && user[i] <= '9') i++;
    if (i == 3 || i + 1 >= user.size() || user[i] != '-') return address;
    return user.substr(i + 1);
}

bool Pairing::Init(PairingHost *host, const UpnpIdentity &identity, const string &certificate,
    const string &privateKey)
{
    RsaKey pub;

    if (certificate.size() > 0xFFFF || !RsaKeyFromCertificate(certificate, &pub) ||
        !RsaKeyFromPrivateDer(privateKey, &m_key) || pub.n != m_key.n || pub.e != m_key.e) return false;
    if (!CertificateNames(certificate, identity.deviceUuid)) return false;
    m_host = host;
    m_identity = identity;
    m_certificate = PackCertificate(certificate);
    return true;
}

void Pairing::AddHost(const PairedHost &host)
{
    size_t i;

    for (i = 0; i < m_hosts.size(); i++) {
        if (m_hosts[i].id == host.id) {
            m_hosts[i] = host;
            return;
        }
    }
    m_hosts.push_back(host);
}

void Pairing::Reset()
{
    m_state = IDLE;
    m_pin.erase();
    m_peerConfirm.erase();
    m_peerValidate.erase();
    m_confirmNonce.erase();
    m_validateNonce.erase();
}

void Pairing::StartPairing(const string &pin, unsigned long nowMs)
{
    Reset();
    m_pin = pin;
    m_iteration = 1;
    m_lastMs = nowMs;
    m_state = EXCHANGING;
}

void Pairing::Poll(unsigned long nowMs)
{
    // The PIN itself may wait for the user as long as it takes
    if (m_state > EXCHANGING && nowMs - m_lastMs > ACTION_TIMEOUT_MS) {
        Reset();
        m_host->OnPairingFailed("the PC stopped answering");
    }
}

bool Pairing::NewNonce(string *nonce)
{
    unsigned char b[SHA1_SIZE];

    if (!m_host->RandomBytes(b, sizeof(b))) return false;
    nonce->assign((const char *)b, sizeof(b));
    return true;
}

// Ends the attempt: every round reveals a part of the PIN
string Pairing::Fail(int code, const char *description, const char *reason)
{
    Reset();
    m_host->OnPairingFailed(reason);
    return SoapFault(code, description);
}

// Part 1..m_rounds of the PIN; the last (length mod rounds) parts are one longer
string Pairing::PinPart(int iteration) const
{
    size_t rounds = m_rounds, size = m_pin.size() / rounds, extra = m_pin.size() % rounds;
    size_t index = iteration - 1, start = index * size;

    if (index >= rounds - extra) {
        start += index - (rounds - extra);
        size++;
    }
    return m_pin.substr(start, size);
}

//------------------------------------------------------------------------------
// [MS-DTAG] actions

string Pairing::Exchange(const string &body)
{
    string id, certificate, rounds, confirm, der, nonce, mac;
    unsigned long n;
    RsaKey key;
    SoapArgs out;

    if (!XmlElement(body, "HostID", &id) || !XmlElement(body, "HostCertificate", &certificate) ||
        !XmlElement(body, "IterationsRequired", &rounds) || !ParseNumber(rounds, &n) ||
        !XmlElement(body, "HostConfirmAuthenticator", &confirm) || !Base64Decode(confirm, &mac) ||
        mac.size() != SHA1_SIZE) return SoapFault(UPNP_ERROR_INVALID_ARGS, "Invalid Args");
    if (n < MIN_ROUNDS || n > MAX_ROUNDS || n > m_pin.size())
        return Fail(UPNP_ERROR_INVALID_ARGS, "Invalid Args", "the PC asked for an unsupported number of rounds");
    if (!UnpackCertificate(certificate, &der) || !RsaKeyFromCertificate(der, &key) || !CertificateNames(der, id))
        return Fail(802, "Invalid Certificate", "the PC's certificate is not usable");
    if (!NewNonce(&m_confirmNonce))
        return Fail(UPNP_ERROR_ACTION_FAILED, "Action Failed", "no random numbers");

    m_peer.id = id;
    m_peer.certificate = certificate;
    m_peerConfirm = mac;
    m_rounds = (int)n;
    m_iteration = 1;
    m_state = COMMITTING;

    out.push_back(std::make_pair(string("DeviceID"), m_identity.deviceUuid));
    out.push_back(std::make_pair(string("DeviceCertificate"), m_certificate));
    out.push_back(std::make_pair(string("DeviceConfirmAuthenticator"), Base64Encode(HmacSha1(m_confirmNonce,
        Decimal(m_rounds) + m_pin + m_identity.deviceUuid + m_certificate))));
    return SoapResponse(UPNP_TRUST_SERVICE, "Exchange", out);
}

string Pairing::Commit(const string &body)
{
    string text, mac;
    unsigned long n;
    SoapArgs out;

    if (!XmlElement(body, "Iteration", &text) || !ParseNumber(text, &n) || n != (unsigned long)m_iteration ||
        !XmlElement(body, "HostValidateAuthenticator", &text) || !Base64Decode(text, &mac) ||
        mac.size() != SHA1_SIZE) return SoapFault(UPNP_ERROR_INVALID_ARGS, "Invalid Args");
    if (!NewNonce(&m_validateNonce))
        return Fail(UPNP_ERROR_ACTION_FAILED, "Action Failed", "no random numbers");

    m_peerValidate = mac;
    m_state = VALIDATING;
    out.push_back(std::make_pair(string("DeviceValidateAuthenticator"), Base64Encode(HmacSha1(m_validateNonce,
        Decimal(m_iteration) + PinPart(m_iteration) + m_identity.deviceUuid + m_certificate))));
    return SoapResponse(UPNP_TRUST_SERVICE, "Commit", out);
}

string Pairing::Validate(const string &body)
{
    string text, nonce;
    unsigned long n;
    SoapArgs out;

    if (!XmlElement(body, "Iteration", &text) || !ParseNumber(text, &n) || n != (unsigned long)m_iteration ||
        !XmlElement(body, "HostValidateNonce", &text) || !Base64Decode(text, &nonce) ||
        nonce.size() != SHA1_SIZE) return SoapFault(UPNP_ERROR_INVALID_ARGS, "Invalid Args");
    if (!SecureEqual(m_peerValidate, HmacSha1(nonce,
            Decimal(m_iteration) + PinPart(m_iteration) + m_peer.id + m_peer.certificate)))
        return Fail(803, "Invalid Nonce", "the PIN typed on the PC is wrong");

    m_iteration++;
    m_state = m_iteration > m_rounds ? CONFIRMING : COMMITTING;
    out.push_back(std::make_pair(string("DeviceValidateNonce"), Base64Encode(m_validateNonce)));
    return SoapResponse(UPNP_TRUST_SERVICE, "Validate", out);
}

string Pairing::Confirm(const string &body)
{
    string text, nonce, reply;
    unsigned long n;
    SoapArgs out;

    if (!XmlElement(body, "IterationsRequired", &text) || !ParseNumber(text, &n) ||
        n != (unsigned long)m_rounds || !XmlElement(body, "HostConfirmNonce", &text) ||
        !Base64Decode(text, &nonce) || nonce.size() != SHA1_SIZE)
        return SoapFault(UPNP_ERROR_INVALID_ARGS, "Invalid Args");
    if (!SecureEqual(m_peerConfirm, HmacSha1(nonce, Decimal(m_rounds) + m_pin + m_peer.id + m_peer.certificate)))
        return Fail(803, "Invalid Nonce", "the final check of the PIN failed");

    out.push_back(std::make_pair(string("DeviceConfirmNonce"), Base64Encode(m_confirmNonce)));
    reply = SoapResponse(UPNP_TRUST_SERVICE, "Confirm", out);
    Reset();
    m_hosts.clear();                            // one PC: the one before must not send its credentials any more
    AddHost(m_peer);
    m_host->OnPaired(m_peer);
    return reply;
}

string Pairing::Trust(const string &action, const string &body)
{
    string id;

    if (action != "Exchange" && action != "Commit" && action != "Validate" && action != "Confirm")
        return SoapFault(UPNP_ERROR_INVALID_ACTION, "Invalid Action");
    if (action == "Exchange" && m_state == EXCHANGING) return Exchange(body);
    if (m_state > EXCHANGING && XmlElement(body, "HostID", &id) && id == m_peer.id) {
        if (action == "Commit" && m_state == COMMITTING) return Commit(body);
        if (action == "Validate" && m_state == VALIDATING) return Validate(body);
        if (action == "Confirm" && m_state == CONFIRMING) return Confirm(body);
    }
    return SoapFault(UPNP_ERROR_ACTION_FAILED, "Action Failed");
}

//------------------------------------------------------------------------------
// [MS-RXAD] actions

string Pairing::AcquireNonce(const string &body)
{
    unsigned char b[4];
    string id;
    SoapArgs out;

    if (!XmlElement(body, "HostId", &id)) return SoapFault(UPNP_ERROR_INVALID_ARGS, "Invalid Args");
    if (!m_host->RandomBytes(b, sizeof(b))) return SoapFault(UPNP_ERROR_ACTION_FAILED, "Action Failed");
    m_adNonce = ((unsigned long)b[0] << 24) | ((unsigned long)b[1] << 16) | ((unsigned long)b[2] << 8) | b[3];
    m_adNonceValid = true;
    out.push_back(std::make_pair(string("Nonce"), Decimal(m_adNonce)));
    out.push_back(std::make_pair(string("SupportedSignatureAlgorithms"), string(SIGNATURE_ALGORITHM)));
    out.push_back(std::make_pair(string("AttachCertificate"), string("0")));
    return SoapResponse(UPNP_EXPERIENCE_SERVICE, "AcquireNonce", out);
}

// Value of name in "name=value;name=value;..."
static string DataField(const string &data, const char *name)
{
    size_t pos = 0, end;
    string key = string(name) + "=";

    while (pos < data.size()) {
        end = data.find(';', pos);
        if (end == string::npos) end = data.size();
        if (data.compare(pos, key.size(), key) == 0)
            return data.substr(pos + key.size(), end - pos - key.size());
        pos = end + 1;
    }
    return string();
}

// Advertise and Inhibit: both are signed over the action's name followed by
// the values of all arguments except Signature and HostCertificate
string Pairing::Advertise(const string &action, const string &body)
{
    static const char * const advertise[] = { "Nonce", "HostId", "ApplicationId", "ApplicationVersion",
        "ApplicationData", "HostFriendlyName", "ExperienceFriendlyName", "ExperienceIconUri",
        "ExperienceEndpointUri", "ExperienceEndpointData", "SignatureAlgorithm", NULL };
    static const char * const inhibit[] = { "Nonce", "HostId", "ApplicationId", "ApplicationVersion",
        "ApplicationData", "ReasonCode", "ReasonMessage", "SignatureAlgorithm", NULL };
    const char * const *names = action == "Advertise" ? advertise : inhibit;
    string text = action, value, id, uri, data, message, signature, der, cipher;
    unsigned long nonce = 0, reason = 0, port = 0;
    Experience e;
    RsaKey key;
    size_t i, a, b;

    for (; *names != NULL; names++) {
        string name = *names;
        if (!XmlElement(body, *names, &value)) return SoapFault(UPNP_ERROR_INVALID_ARGS, "Invalid Args");
        text += value;
        if (name == "Nonce" && !ParseNumber(value, &nonce)) return SoapFault(UPNP_ERROR_INVALID_ARGS, "Invalid Args");
        if (name == "SignatureAlgorithm" && value != SIGNATURE_ALGORITHM)
            return SoapFault(UPNP_ERROR_INVALID_ARGS, "Invalid Args");
        if (name == "HostId") id = value;
        if (name == "ExperienceEndpointUri") uri = value;
        if (name == "ExperienceEndpointData") data = value;
        if (name == "ReasonCode") ParseNumber(value, &reason);
        if (name == "ReasonMessage") message = value;
    }
    if (!XmlElement(body, "Signature", &value) || !Base64Decode(value, &signature))
        return SoapFault(UPNP_ERROR_INVALID_ARGS, "Invalid Args");

    if (!m_adNonceValid || nonce != m_adNonce) {
        m_host->OnLog(action + " refused: wrong nonce");
        return SoapFault(UPNP_ERROR_ACTION_FAILED, "Action Failed");
    }
    m_adNonceValid = false;                     // single use
    for (i = 0; i < m_hosts.size() && m_hosts[i].id != id; i++) {}
    if (i == m_hosts.size()) {
        m_host->OnLog(action + " refused: not paired with " + id);
        return SoapFault(UPNP_ERROR_ACTION_FAILED, "Action Failed");
    }
    if (!UnpackCertificate(m_hosts[i].certificate, &der) || !RsaKeyFromCertificate(der, &key) ||
        !RsaVerifyPss(key, text, signature)) {
        m_host->OnLog(action + " refused: the signature is not from the paired PC");
        return SoapFault(UPNP_ERROR_ACTION_FAILED, "Action Failed");
    }
    if (action == "Inhibit") {
        m_host->OnInhibit(id, reason, message);
        return SoapResponse(UPNP_EXPERIENCE_SERVICE, action, SoapArgs());
    }

    // xsp://address:port/
    a = uri.find("://");
    b = (a == string::npos) ? a : uri.find(':', a + 3);
    if (b == string::npos || !ParseNumber(uri.substr(b + 1, uri.find('/', b) - b - 1), &port) || port == 0 ||
        port > 65535) {
        m_host->OnLog("Advertise refused: unexpected address " + uri);
        return SoapFault(UPNP_ERROR_INVALID_ARGS, "Invalid Args");
    }
    e.hostId = id;
    e.address = uri.substr(a + 3, b - a - 3);
    e.port = (int)port;
    e.user = DataField(data, "user");
    if (e.user.empty() || !Base64Decode(DataField(data, "encryptedpassword"), &cipher) ||
        !RsaDecryptOaep(m_key, cipher, &e.password)) {
        m_host->OnLog("Advertise refused: cannot decrypt the password");
        return SoapFault(UPNP_ERROR_ACTION_FAILED, "Action Failed");
    }
    m_host->OnExperience(e);
    return SoapResponse(UPNP_EXPERIENCE_SERVICE, action, SoapArgs());
}

//------------------------------------------------------------------------------

string Pairing::HandleHttp(const HttpRequest &request, unsigned long nowMs)
{
    string reply = Dispatch(request, nowMs), service, action, code;

    if (SoapParseAction(request.soapAction, &service, &action)) action = " " + action;
    if (XmlElement(reply, "errorCode", &code)) code = " error " + code;
    m_host->OnLog(request.method + " " + request.path + action + ": " + reply.substr(9, 3) + code);
    return reply;
}

string Pairing::Dispatch(const HttpRequest &request, unsigned long nowMs)
{
    string service, action, text;

    Poll(nowMs);
    if (request.method == "GET") {
        if (request.path == "/" || request.path == UPNP_PATH_DEVICE)
            return HttpResponse(200, UpnpDeviceDescription(m_identity));
        text = UpnpServiceDescription(request.path);
        return text.empty() ? HttpResponse(404, "") : HttpResponse(200, text);
    }
    if (request.method != "POST") return HttpResponse(405, "");
    if (!SoapParseAction(request.soapAction, &service, &action)) return HttpResponse(400, "");
    if (request.path == UPNP_PATH_TRUST ".control" && service == UPNP_TRUST_SERVICE) {
        m_lastMs = nowMs;
        return Trust(action, request.body);
    }
    if (request.path == UPNP_PATH_EXPERIENCE ".control" && service == UPNP_EXPERIENCE_SERVICE) {
        if (action == "AcquireNonce") return AcquireNonce(request.body);
        if (action == "Advertise" || action == "Inhibit") return Advertise(action, request.body);
    }
    return SoapFault(UPNP_ERROR_INVALID_ACTION, "Invalid Action");
}
