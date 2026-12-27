/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// test_pairing.cpp - tests for core\crypto, upnp and pairing
//
// The PC's side is simulated with Windows' own RSA (CNG). Keys are made at
// run time: the repository holds none.
//
#include <windows.h>
#include <bcrypt.h>
#include <stdio.h>
#include <string.h>
#include "../core/pairing.h"

using std::string;

static int s_failed;

#define CHECK(x) \
    do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); s_failed++; } } while (0)

static string Hex(const string &s)
{
    string out;
    char t[4];
    size_t i;

    for (i = 0; i < s.size(); i++) {
        sprintf_s(t, "%02x", (unsigned char)s[i]);
        out += t;
    }
    return out;
}

//------------------------------------------------------------------------------
// A key made by CNG, with its private key and a minimal certificate as DER

static string Tlv(int tag, const string &content)
{
    string s(1, (char)tag);
    size_t n = content.size();

    if (n >= 0x100) { s += '\x82'; s += (char)(n >> 8); }
    else if (n >= 0x80) s += '\x81';
    return s + (char)n + content;
}

static string Integer(const string &v)
{
    return Tlv(2, ((unsigned char)v[0] & 0x80) ? string(1, '\0') + v : v);
}

struct TestKey {
    BCRYPT_ALG_HANDLE alg;
    BCRYPT_KEY_HANDLE key;
    string privateDer, certificate;

    TestKey(int bits, const string &uuid)
    {
        static const char rsa[] = "\x06\x09\x2A\x86\x48\x86\xF7\x0D\x01\x01\x01\x05";
        ULONG size = 0;
        const BYTE *p;
        string blob, n, e, d, zero(1, '\0'), algorithm = Tlv(0x30, string(rsa, 13)), dummy = Tlv(0x30, "");

        BCryptOpenAlgorithmProvider(&alg, BCRYPT_RSA_ALGORITHM, NULL, 0);
        BCryptGenerateKeyPair(alg, &key, bits, 0);
        BCryptFinalizeKeyPair(key, 0);
        BCryptExportKey(key, NULL, BCRYPT_RSAFULLPRIVATE_BLOB, NULL, 0, &size, 0);
        blob.resize(size);
        BCryptExportKey(key, NULL, BCRYPT_RSAFULLPRIVATE_BLOB, (PUCHAR)&blob[0], size, &size, 0);
        const BCRYPT_RSAKEY_BLOB *h = (const BCRYPT_RSAKEY_BLOB *)blob.data();
        p = (const BYTE *)(h + 1);
        e.assign((const char *)p, h->cbPublicExp);
        n.assign((const char *)p + h->cbPublicExp, h->cbModulus);
        // e, n, p, q, dp, dq, qinv, d
        d.assign((const char *)p + h->cbPublicExp + h->cbModulus + 3 * h->cbPrime1 + 2 * h->cbPrime2, h->cbModulus);
        privateDer = Tlv(0x30, Tlv(2, zero) + Integer(n) + Integer(e) + Integer(d));
        certificate = Tlv(0x30, Tlv(0x30, Tlv(0xA0, Tlv(2, "\x02")) + Tlv(2, "\x01") + algorithm + dummy + dummy +
            dummy + Tlv(0x30, algorithm + Tlv(3, zero + Tlv(0x30, Integer(n) + Integer(e)))) +
            Tlv(0xA3, Tlv(0x86, uuid))) + algorithm + Tlv(3, zero));
    }
    ~TestKey()
    {
        BCryptDestroyKey(key);
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    string Encrypt(const string &plain)
    {
        BCRYPT_OAEP_PADDING_INFO pad = { BCRYPT_SHA1_ALGORITHM, NULL, 0 };
        BYTE out[512];
        ULONG size = 0;

        CHECK(BCryptEncrypt(key, (PUCHAR)plain.data(), (ULONG)plain.size(), &pad, NULL, 0, out, sizeof(out), &size,
            BCRYPT_PAD_OAEP) == 0);
        return string((char *)out, size);
    }
    string Sign(const string &text)
    {
        BCRYPT_PSS_PADDING_INFO pad = { BCRYPT_SHA1_ALGORITHM, 20 };
        string hash = Sha1Hash(text);
        BYTE out[512];
        ULONG size = 0;

        CHECK(BCryptSignHash(key, &pad, (PUCHAR)hash.data(), (ULONG)hash.size(), out, sizeof(out), &size,
            BCRYPT_PAD_PSS) == 0);
        return string((char *)out, size);
    }
private:
    TestKey(const TestKey &);
    TestKey &operator=(const TestKey &);
};

//------------------------------------------------------------------------------

static void TestHash()
{
    string out;

    CHECK(Hex(Sha1Hash("")) == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK(Hex(Sha1Hash("abc")) == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(Hex(Sha1Hash(string(1000000, 'a'))) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
    // RFC 2202
    CHECK(Hex(HmacSha1("Jefe", "what do ya want for nothing?")) == "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79");
    CHECK(Hex(HmacSha1(string(80, '\xaa'), "Test Using Larger Than Block-Size Key - Hash Key First")) ==
        "aa4ae5e15272d00e95705637ce8a3b55ed402112");

    CHECK(Base64Encode("") == "" && Base64Encode("f") == "Zg==" && Base64Encode("fo") == "Zm8=");
    CHECK(Base64Encode("foobar") == "Zm9vYmFy");
    CHECK(Base64Decode("Zm9v\r\nYg==", &out) && out == "foob");
    CHECK(Base64Decode("Zm8=", &out) && out == "fo");
    CHECK(!Base64Decode("Zm9", &out) && !Base64Decode("Zm9*", &out) && !Base64Decode("Zg==Zg==", &out));
    CHECK(!Base64Decode("Z===", &out));
}

static void TestRsa()
{
    static const int sizes[] = { 1024, 2048 };
    string plain, c, s;
    RsaKey key, pub;
    size_t i, k;

    for (i = 0; i < 2; i++) {
        TestKey t(sizes[i], "uuid:x");
        CHECK(RsaKeyFromPrivateDer(t.privateDer, &key) && RsaKeyFromCertificate(t.certificate, &pub));
        CHECK(key.n == pub.n && key.e == pub.e && key.n.size() == (size_t)sizes[i] / 8);
        for (k = 0; k < t.certificate.size() - 1; k += 7)
            CHECK(!RsaKeyFromCertificate(t.certificate.substr(0, k), &pub));
        RsaKeyFromCertificate(t.certificate, &pub);
        for (k = 0; k < 10; k++) {
            string text(k * 4, (char)('a' + k));
            c = t.Encrypt(text);
            CHECK(RsaDecryptOaep(key, c, &plain) && plain == text);
            c[5] ^= 1;
            CHECK(!RsaDecryptOaep(key, c, &plain));
            s = t.Sign(text);
            CHECK(RsaVerifyPss(pub, text, s));
            CHECK(!RsaVerifyPss(pub, text + "x", s));
            s[s.size() / 2] ^= 1;
            CHECK(!RsaVerifyPss(pub, text, s));
        }
        CHECK(!RsaVerifyPss(pub, "", "") && !RsaDecryptOaep(key, "", &plain) && !RsaDecryptOaep(pub, c, &plain));
    }
}

static void TestMessages()
{
    string get = "GET /device.xml HTTP/1.1\r\nHost: x\r\n\r\n", post, text, service, action;
    HttpRequest r;
    UpnpIdentity id;
    size_t i;

    CHECK(HttpParseRequest(get, &r) == HTTP_COMPLETE && r.method == "GET" && r.path == "/device.xml");
    post = "POST /a HTTP/1.1\r\ncontent-length: 3\r\nSOAPACTION: \"urn:s:1#Do\"\r\n\r\nabc";
    for (i = 0; i < post.size(); i++) CHECK(HttpParseRequest(post.substr(0, i), &r) == HTTP_INCOMPLETE);
    CHECK(HttpParseRequest(post, &r) == HTTP_COMPLETE && r.body == "abc");
    CHECK(SoapParseAction(r.soapAction, &service, &action) && service == "urn:s:1" && action == "Do");
    CHECK(!SoapParseAction("\"", &service, &action) && !SoapParseAction("\"abc\"", &service, &action));
    CHECK(HttpParseRequest("nonsense\r\n\r\n", &r) == HTTP_BAD);
    CHECK(HttpParseRequest("POST / HTTP/1.1\r\nContent-Length: 999999\r\n\r\n", &r) == HTTP_BAD);
    CHECK(HttpParseRequest("POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n", &r) == HTTP_BAD);
    CHECK(HttpParseRequest(string(20000, 'a'), &r) == HTTP_BAD);

    CHECK(XmlElement("<a><m:B x='1'>1 &lt;&#174;&#x41;</m:B></a>", "B", &text) && text == "1 <\xC2\xAE" "A");
    CHECK(XmlElement("<a><B/></a>", "B", &text) && text.empty());
    CHECK(XmlElement("<a><B></B></a>", "B", &text) && text.empty());
    CHECK(!XmlElement("<a><B>", "B", &text) && !XmlElement("<a><B>&bad;</B></a>", "B", &text));
    CHECK(!XmlElement("<a><B><c/></B></a>", "B", &text) && !XmlElement("<", "B", &text));
    CHECK(!XmlElement("<Bx>1</Bx>", "B", &text));

    id.rootUuid = "uuid:root";
    id.deviceUuid = "uuid:dev";
    id.friendlyName = "A & B";
    text = UpnpDeviceDescription(id);
    CHECK(text.find("A &amp; B") != string::npos && text.find("<UDN>uuid:dev</UDN>") != string::npos);
    CHECK(UpnpServiceDescription("/trust.xml").find("<name>Exchange</name>") != string::npos);
    CHECK(UpnpServiceDescription("/other.xml").empty());

    string search = "M-SEARCH * HTTP/1.1\r\nHost:239.255.255.250:1900\r\n"
        "ST:urn:schemas-microsoft-com:device:MediaCenterExtender:1\r\nMan:\"ssdp:discover\"\r\nMX:3\r\n\r\n";
    std::vector<string> replies = SsdpReplies(id, "http://1.2.3.4:5/device.xml", search);
    CHECK(replies.size() == 1);
    CHECK(replies.size() == 1 && replies[0].find("USN: uuid:dev::urn:schemas-microsoft-com:device:"
        "MediaCenterExtender:1\r\n") != string::npos);
    CHECK(SsdpReplies(id, "", "M-SEARCH * HTTP/1.1\r\nST: ssdp:all\r\nMan: \"ssdp:discover\"\r\n\r\n").size() == 8);
    CHECK(SsdpReplies(id, "", "M-SEARCH * HTTP/1.1\r\nST: upnp:other\r\nMan: \"ssdp:discover\"\r\n\r\n").empty());
    CHECK(SsdpReplies(id, "", "NOTIFY * HTTP/1.1\r\n\r\n").empty() && SsdpReplies(id, "", "").empty());
}

//------------------------------------------------------------------------------
// The PC

#define DEVICE  "uuid:11111111-2222-3333-4444-555555555555"
#define PC      "uuid:aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee"

class Listener : public PairingHost
{
public:
    int paired, failed, experiences, inhibits;
    PairedHost host;
    Experience last;

    Listener() : paired(0), failed(0), experiences(0), inhibits(0) {}
    bool RandomBytes(unsigned char *out, size_t size)
    {
        return BCryptGenRandom(NULL, out, (ULONG)size, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
    }
    void OnPaired(const PairedHost &h) { paired++; host = h; }
    void OnPairingFailed(const char *) { failed++; }
    void OnExperience(const Experience &e) { experiences++; last = e; }
    void OnInhibit(const string &, unsigned long, const string &) { inhibits++; }
    void OnLog(const string &) {}
};

static string Call(Pairing *p, const char *path, const char *service, const char *action, const SoapArgs &args,
    unsigned long now)
{
    HttpRequest r;
    size_t i;

    r.method = "POST";
    r.path = path;
    r.soapAction = string("\"") + service + "#" + action + "\"";
    r.body = string("<s:Envelope><s:Body><m:") + action + ">";
    for (i = 0; i < args.size(); i++)
        r.body += "<" + args[i].first + " dt:dt=\"string\">" + XmlEscape(args[i].second) + "</" + args[i].first + ">";
    r.body += string("</m:") + action + "></s:Body></s:Envelope>";
    return p->HandleHttp(r, now);
}

static string Trust(Pairing *p, const char *action, const SoapArgs &args, unsigned long now = 0)
{
    return Call(p, "/trust.control", UPNP_TRUST_SERVICE, action, args, now);
}

static SoapArgs Args(const char *n1, const string &v1, const char *n2 = NULL, const string &v2 = "",
    const char *n3 = NULL, const string &v3 = "", const char *n4 = NULL, const string &v4 = "")
{
    SoapArgs a;

    a.push_back(std::make_pair(string(n1), v1));
    if (n2 != NULL) a.push_back(std::make_pair(string(n2), v2));
    if (n3 != NULL) a.push_back(std::make_pair(string(n3), v3));
    if (n4 != NULL) a.push_back(std::make_pair(string(n4), v4));
    return a;
}

static string Get(const string &xml, const char *name)
{
    string v;

    XmlElement(xml, name, &v);
    return v;
}

static bool Fault(const string &reply, const char *code)
{
    return reply.compare(0, 12, "HTTP/1.1 500") == 0 && Get(reply, "errorCode") == code;
}

static string Pack(const string &der)
{
    string s("\0\0\1\0", 4);

    return Base64Encode(s + (char)(der.size() >> 8) + (char)der.size() + der);
}

// Pairs as the PC does; parts are the pieces of the PIN that it was given
static bool PairAsPc(Pairing *p, const string &certificate, const string *parts, int rounds, bool stopEarly = false)
{
    string pin, n = "0", mac, nonce(20, 'n'), r, deviceMac, deviceCert, confirmMac;
    int i;

    n = string(1, (char)('0' + rounds));
    for (i = 0; i < rounds; i++) pin += parts[i];
    r = Trust(p, "Exchange", Args("HostID", PC, "HostCertificate", certificate, "IterationsRequired", n,
        "HostConfirmAuthenticator", Base64Encode(HmacSha1(nonce, n + pin + PC + certificate))));
    if (Get(r, "DeviceID") != DEVICE) return false;
    deviceCert = Get(r, "DeviceCertificate");
    confirmMac = Get(r, "DeviceConfirmAuthenticator");
    if (stopEarly) return true;
    for (i = 1; i <= rounds; i++) {
        string it(1, (char)('0' + i));
        r = Trust(p, "Commit", Args("HostID", PC, "Iteration", it, "HostValidateAuthenticator",
            Base64Encode(HmacSha1(nonce, it + parts[i - 1] + PC + certificate))));
        deviceMac = Get(r, "DeviceValidateAuthenticator");
        r = Trust(p, "Validate", Args("HostID", PC, "Iteration", it, "HostValidateNonce", Base64Encode(nonce)));
        if (!Base64Decode(Get(r, "DeviceValidateNonce"), &mac) || mac.size() != 20) return false;
        if (Base64Encode(HmacSha1(mac, it + parts[i - 1] + DEVICE + deviceCert)) != deviceMac) return false;
    }
    r = Trust(p, "Confirm", Args("HostID", PC, "IterationsRequired", n, "HostConfirmNonce", Base64Encode(nonce)));
    if (!Base64Decode(Get(r, "DeviceConfirmNonce"), &mac)) return false;
    return Base64Encode(HmacSha1(mac, n + pin + DEVICE + deviceCert)) == confirmMac;
}

static string Experienced(Pairing *p, const char *action, const SoapArgs &args)
{
    return Call(p, "/experience.control", UPNP_EXPERIENCE_SERVICE, action, args, 0);
}

static SoapArgs AdvertiseArgs(TestKey *pc, TestKey *device, const string &nonce, const string &password,
    const string &id = PC)
{
    static const char * const names[] = { "Nonce", "HostId", "ApplicationId", "ApplicationVersion",
        "ApplicationData", "HostFriendlyName", "ExperienceFriendlyName", "ExperienceIconUri",
        "ExperienceEndpointUri", "ExperienceEndpointData", "SignatureAlgorithm" };
    string values[] = { nonce, id, "uuid:app", "pc3.0.0", "version=dv2.0.0;", "", "Windows\xC2\xAE <7>", "",
        "xsp://10.0.0.2:3390/", "user=Mcx1-PC;passwordlength=20;encryptedpassword=" +
        Base64Encode(device->Encrypt(password)), "rSASSA-PSS-Default-Identifier" };
    string text = "Advertise";
    SoapArgs a;
    int i;

    for (i = 0; i < 11; i++) {
        a.push_back(std::make_pair(string(names[i]), values[i]));
        text += values[i];
    }
    a.push_back(std::make_pair(string("Signature"), Base64Encode(pc->Sign(text))));
    a.push_back(std::make_pair(string("HostCertificate"), string()));
    return a;
}

static void TestHostName()
{
    CHECK(HostName("Mcx1-DEN-PC", "10.0.0.2") == "DEN-PC" && HostName("mcx12-LIVING-ROOM", "10.0.0.2") == "LIVING-ROOM");
    CHECK(HostName("Mcx1-", "10.0.0.2") == "10.0.0.2" && HostName("Mcx-PC", "10.0.0.2") == "10.0.0.2");
    CHECK(HostName("somebody", "10.0.0.2") == "10.0.0.2" && HostName("", "10.0.0.2") == "10.0.0.2");
}

static void TestPairing()
{
    static const string four[] = { "12", "34", "56", "78" }, wrong[] = { "12", "34", "57", "78" };
    static const string uneven[] = { "T", "ha", "tC", "at" };       // the example in [MS-DTAG] 3.1.1
    TestKey device(2048, DEVICE), pc(2048, PC), other(1024, PC);
    string certificate = Pack(pc.certificate), r, nonce;
    UpnpIdentity id;
    Listener l;
    PairedHost old;
    Pairing p;
    SoapArgs ad;

    id.rootUuid = "uuid:root";
    id.deviceUuid = PC;
    CHECK(!p.Init(&l, id, device.certificate, device.privateDer));      // certificate for another ID
    id.deviceUuid = DEVICE;
    CHECK(!p.Init(&l, id, device.certificate, pc.privateDer));          // another key
    CHECK(p.Init(&l, id, device.certificate, device.privateDer));

    // SoftSled's well-known ID and key
    CHECK(SetupKey("1234", "uuid:68c4b624-e1a0-42c5-94b8-4f5fa6fec622") == "1234-3706");

    CHECK(!PairAsPc(&p, certificate, four, 4));     // not waiting for a PC
    CHECK(l.failed == 0);

    old.id = "uuid:old";
    old.certificate = Pack(other.certificate);
    p.AddHost(old);
    p.StartPairing("12345678", 0);
    CHECK(PairAsPc(&p, certificate, four, 4) && l.paired == 1 && !p.IsPairing());
    CHECK(l.host.id == PC && l.host.certificate == certificate);
    CHECK(!PairAsPc(&p, certificate, four, 4));     // the PIN works once

    p.StartPairing("ThatCat", 0);
    CHECK(PairAsPc(&p, certificate, uneven, 4) && l.paired == 2);

    p.StartPairing("12345678", 0);
    CHECK(!PairAsPc(&p, certificate, wrong, 4) && l.failed == 1 && l.paired == 2 && !p.IsPairing());

    p.StartPairing("12345678", 0);                  // calls out of order
    r = Trust(&p, "Confirm", Args("HostID", PC, "IterationsRequired", "4", "HostConfirmNonce", ""));
    CHECK(Fault(r, "501"));
    CHECK(Fault(Trust(&p, "Exchange", Args("HostID", PC)), "402") && p.IsPairing());
    CHECK(PairAsPc(&p, certificate, four, 4, true));
    r = Trust(&p, "Validate", Args("HostID", PC, "Iteration", "1", "HostValidateNonce", ""));
    CHECK(Fault(r, "501"));
    r = Trust(&p, "Commit", Args("HostID", DEVICE, "Iteration", "1", "HostValidateAuthenticator", ""));
    CHECK(Fault(r, "501"));                         // another PC
    CHECK(Fault(Trust(&p, "Other", SoapArgs()), "401"));
    p.Poll(59000);
    CHECK(p.IsPairing());
    p.Poll(61000);
    CHECK(!p.IsPairing() && l.failed == 2);
    p.StartPairing("12345678", 0);                  // the PIN waits for the user
    p.Poll(600000);
    CHECK(p.IsPairing());
    CHECK(!PairAsPc(&p, Pack(device.certificate), four, 4) && l.failed == 3);   // certificate without the PC's ID

    // The PC that was paired before
    nonce = Get(Experienced(&p, "AcquireNonce", Args("HostId", old.id)), "Nonce");
    ad = AdvertiseArgs(&other, &device, nonce, "x", old.id);
    CHECK(Fault(Experienced(&p, "Advertise", ad), "501") && l.experiences == 0);

    r = Experienced(&p, "AcquireNonce", Args("HostId", PC));
    nonce = Get(r, "Nonce");
    CHECK(!nonce.empty() && Get(r, "AttachCertificate") == "0");
    ad = AdvertiseArgs(&pc, &device, nonce, "secret password 1234");
    CHECK(Experienced(&p, "Advertise", ad).compare(0, 12, "HTTP/1.1 200") == 0 && l.experiences == 1);
    CHECK(l.last.address == "10.0.0.2" && l.last.port == 3390 && l.last.user == "Mcx1-PC");
    CHECK(l.last.password == "secret password 1234");
    CHECK(Fault(Experienced(&p, "Advertise", ad), "501"));              // replayed

    nonce = Get(Experienced(&p, "AcquireNonce", Args("HostId", PC)), "Nonce");
    ad = AdvertiseArgs(&other, &device, nonce, "x");                    // signed by somebody else
    CHECK(Fault(Experienced(&p, "Advertise", ad), "501"));
    nonce = Get(Experienced(&p, "AcquireNonce", Args("HostId", PC)), "Nonce");
    ad = AdvertiseArgs(&pc, &device, nonce, "x");
    ad[8].second = "xsp://10.0.0.3:3390/";                              // changed on the way
    CHECK(Fault(Experienced(&p, "Advertise", ad), "501"));
    CHECK(l.experiences == 1);
}

int main()
{
    TestHash();
    TestRsa();
    TestMessages();
    TestHostName();
    TestPairing();
    printf(s_failed ? "test_pairing: %d check(s) FAILED\n" : "test_pairing: passed\n", s_failed);
    return s_failed != 0;
}
