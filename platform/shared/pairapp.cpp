/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// pairapp.cpp - pairing program without user interface, see pairapp.h
//
#define _CRT_SECURE_NO_DEPRECATE 1
#define _CRT_SECURE_NO_WARNINGS
#include "pairapp.h"
#include <stdio.h>
#include <string.h>
#ifndef UNDER_CE
#define SystemFunction036 NTAPI SystemFunction036
#include <ntsecapi.h>
#undef SystemFunction036
#endif

using std::string;

static string Decimal(unsigned long v)
{
    char text[16];

    sprintf(text, "%lu", v);
    return text;
}

static bool ReadFileText(const string &path, string *text)
{
    FILE *f = fopen(path.c_str(), "rb");
    char data[1024];
    size_t n;

    text->erase();
    if (f == NULL) return false;
    while ((n = fread(data, 1, sizeof(data), f)) != 0) text->append(data, n);
    fclose(f);
    return true;
}

static bool WriteFileText(const string &path, const string &text)
{
    FILE *f = fopen(path.c_str(), "wb");
    bool ok;

    if (f == NULL) return false;
    ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    return fclose(f) == 0 && ok;
}

// Value of a "name=value" line
static string Setting(const string &text, const char *name)
{
    size_t pos = 0, end;
    string key = string(name) + "=";

    while (pos < text.size()) {
        end = text.find_first_of("\r\n", pos);
        if (end == string::npos) end = text.size();
        if (text.compare(pos, key.size(), key) == 0)
            return text.substr(pos + key.size(), end - pos - key.size());
        pos = end + 1;
    }
    return string();
}

// The lines of a pimcx.ini that a new connection does not replace: settings
// that were added by hand
static string OtherSettings(const string &text)
{
    static const char *const REPLACED[] = { "Host=", "Port=", "User=", "Password=" };
    string line, others;
    size_t pos = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0, end, i;

    for (; pos < text.size(); pos = end + 1) {
        end = text.find_first_of("\r\n", pos);
        if (end == string::npos) end = text.size();
        line = text.substr(pos, end - pos);
        for (i = 0; i < 4; i++) if (_strnicmp(line.c_str(), REPLACED[i], strlen(REPLACED[i])) == 0) break;
        if (i == 4 && !line.empty()) others += line + "\r\n";
    }
    return others;
}

PairApp::PairApp()
    : m_fNewKey(false)
{
}

bool PairApp::Open(const string &folder, bool fPair)
{
    string settings, certificate, key, text;
    PairedHost paired;

    m_folder = folder;
    if (!ReadFileText(folder + "\\device.ini", &settings) || !ReadFileText(folder + "\\device.cer", &certificate) ||
        !ReadFileText(folder + "\\device.key", &key)) {
        OnLog("ERROR device.ini, device.cer or device.key is missing in " + folder +
            " (tools\\make-certs.ps1 makes them)");
        return false;
    }
    m_identity.deviceUuid = Setting(settings, "Device");
    m_identity.rootUuid = Setting(settings, "Root");
    m_identity.friendlyName = Setting(settings, "Name");
    if (!m_pairing.Init(this, m_identity, certificate, key)) {
        OnLog("ERROR device.cer, device.key and device.ini do not fit together");
        return false;
    }
    m_fNewKey = fPair;
    if (ReadFileText(folder + "\\host.ini", &text)) {
        paired.id = Setting(text, "Id");
        paired.certificate = Setting(text, "Certificate");
        m_pairing.AddHost(paired);
        OnLog("already paired with " + paired.id);
    } else {
        m_fNewKey = true;
    }
    return true;
}

bool PairApp::Forget(const string &folder)
{
    string old;

    WCHAR path[MAX_PATH];

    if (MultiByteToWideChar(CP_ACP, 0, (folder + "\\host.ini").c_str(), -1, path, MAX_PATH) == 0) return false;
    if (!DeleteFileW(path) && ReadFileText(folder + "\\host.ini", &old)) return false;
    return !ReadFileText(folder + "\\pimcx.ini", &old) || WriteFileText(folder + "\\pimcx.ini", OtherSettings(old));
}

bool PairApp::Start(const string &localAddress, int port, string *error)
{
    return m_server.Start(&m_pairing, localAddress, port, error);
}

void PairApp::Run(int timeoutMs)
{
    string pin;
    unsigned char b;

    if (m_fNewKey) {
        while (pin.size() < SETUP_PIN_DIGITS) {
            if (!RandomBytes(&b, 1)) {
                OnLog("ERROR no random numbers");
                m_fNewKey = false;
                return;
            }
            if (b < 250) pin += (char)('0' + b % 10);
        }
        m_pairing.StartPairing(pin, GetTickCount());
        m_fNewKey = false;
        OnSetupKey(SetupKey(pin, m_identity.rootUuid));
    }
    m_server.Run(timeoutMs);
}

bool PairApp::RandomBytes(unsigned char *out, size_t size)
{
#ifdef UNDER_CE
    return CeGenRandom((DWORD)size, out) != 0;
#else
    return RtlGenRandom(out, (ULONG)size) != 0;
#endif
}

void PairApp::OnPaired(const PairedHost &host)
{
    OnLog("*** PAIRED with " + host.id);
    if (!WriteFileText(m_folder + "\\host.ini", "Id=" + host.id + "\r\nCertificate=" + host.certificate + "\r\n"))
        OnLog("ERROR cannot write host.ini");
    OnSetupKey("");
}

void PairApp::OnPairingFailed(const char *reason)
{
    OnLog(string("*** pairing FAILED: ") + reason);
    m_fNewKey = true;
}

void PairApp::OnExperience(const Experience &e)
{
    string port = Decimal((unsigned long)e.port), old;

    OnLog("*** CREDENTIALS received, signature valid: " + e.address + " port " + port + ", user " + e.user +
        ", password of " + Decimal((unsigned long)e.password.size()) + " characters");
    ReadFileText(m_folder + "\\pimcx.ini", &old);
    if (!WriteFileText(m_folder + "\\pimcx.ini", "Host=" + e.address + "\r\nPort=" + port + "\r\nUser=" + e.user +
            "\r\nPassword=" + e.password + "\r\n" + OtherSettings(old))) {
        OnLog("ERROR cannot write pimcx.ini");
        return;
    }
    OnLog("    written to " + m_folder + "\\pimcx.ini");
    OnCredentials();
}

void PairApp::OnInhibit(const string &, unsigned long reason, const string &message)
{
    OnLog("*** the PC is not available: reason " + Decimal(reason) + " " + message);
}
