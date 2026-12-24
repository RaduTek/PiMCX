/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// crypto.cpp - SHA-1, HMAC, base64 and RSA, see crypto.h
//
#include <string.h>
#include <vector>
#include "crypto.h"

using std::string;

typedef unsigned int u32;           // 32 bits with every compiler we use
typedef unsigned __int64 u64;

//------------------------------------------------------------------------------
// SHA-1 (FIPS 180-4) and HMAC (RFC 2104)

static u32 Rol(u32 v, int n)
{
    return (v << n) | (v >> (32 - n));
}

static void Sha1Block(Sha1 *s, const unsigned char *p)
{
    u32 w[80], a, b, c, d, e, f, k, t;
    int i;

    for (i = 0; i < 16; i++, p += 4)
        w[i] = ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
    for (; i < 80; i++) w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

    a = (u32)s->h[0]; b = (u32)s->h[1]; c = (u32)s->h[2]; d = (u32)s->h[3]; e = (u32)s->h[4];
    for (i = 0; i < 80; i++) {
        if (i < 20)      { f = (b & c) | (~b & d);          k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else             { f = b ^ c ^ d;                   k = 0xCA62C1D6; }
        t = Rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = Rol(b, 30); b = a; a = t;
    }
    s->h[0] = (u32)(s->h[0] + a);
    s->h[1] = (u32)(s->h[1] + b);
    s->h[2] = (u32)(s->h[2] + c);
    s->h[3] = (u32)(s->h[3] + d);
    s->h[4] = (u32)(s->h[4] + e);
}

void Sha1Init(Sha1 *s)
{
    memset(s, 0, sizeof(*s));
    s->h[0] = 0x67452301;
    s->h[1] = 0xEFCDAB89;
    s->h[2] = 0x98BADCFE;
    s->h[3] = 0x10325476;
    s->h[4] = 0xC3D2E1F0;
}

void Sha1Update(Sha1 *s, const void *data, size_t size)
{
    const unsigned char *p = (const unsigned char *)data;
    size_t used = s->bytesLow & 63, n;
    u32 low = (u32)s->bytesLow + (u32)size;

    if (low < (u32)s->bytesLow) s->bytesHigh++;
    s->bytesLow = low;
    while (size != 0) {
        n = 64 - used;
        if (n > size) n = size;
        memcpy(s->block + used, p, n);
        used += n;
        p += n;
        size -= n;
        if (used == 64) {
            Sha1Block(s, s->block);
            used = 0;
        }
    }
}

void Sha1Final(Sha1 *s, unsigned char out[SHA1_SIZE])
{
    unsigned char length[8], pad = 0x80;
    u64 bits = (((u64)s->bytesHigh << 32) | (u32)s->bytesLow) << 3;
    int i;

    for (i = 0; i < 8; i++) length[i] = (unsigned char)(bits >> (56 - 8 * i));
    Sha1Update(s, &pad, 1);
    pad = 0;
    while ((s->bytesLow & 63) != 56) Sha1Update(s, &pad, 1);
    Sha1Update(s, length, 8);
    for (i = 0; i < SHA1_SIZE; i++) out[i] = (unsigned char)(s->h[i / 4] >> (24 - 8 * (i % 4)));
}

string Sha1Hash(const string &data)
{
    unsigned char out[SHA1_SIZE];
    Sha1 s;

    Sha1Init(&s);
    Sha1Update(&s, data.data(), data.size());
    Sha1Final(&s, out);
    return string((const char *)out, SHA1_SIZE);
}

string HmacSha1(const string &key, const string &text)
{
    string k = key.size() > 64 ? Sha1Hash(key) : key, inner, outer;
    size_t i;

    k.resize(64, '\0');
    inner = outer = k;
    for (i = 0; i < 64; i++) {
        inner[i] = (char)(inner[i] ^ 0x36);
        outer[i] = (char)(outer[i] ^ 0x5C);
    }
    return Sha1Hash(outer + Sha1Hash(inner + text));
}

bool SecureEqual(const string &a, const string &b)
{
    unsigned char diff = 0;
    size_t i;

    if (a.size() != b.size()) return false;
    for (i = 0; i < a.size(); i++) diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0;
}

//------------------------------------------------------------------------------
// Base64

static const char s_base64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

string Base64Encode(const string &data)
{
    string out;
    size_t i, n;
    u32 v;

    for (i = 0; i < data.size(); i += 3) {
        n = data.size() - i;
        v = (u32)(unsigned char)data[i] << 16;
        if (n > 1) v |= (u32)(unsigned char)data[i + 1] << 8;
        if (n > 2) v |= (unsigned char)data[i + 2];
        out += s_base64[v >> 18];
        out += s_base64[(v >> 12) & 63];
        out += n > 1 ? s_base64[(v >> 6) & 63] : '=';
        out += n > 2 ? s_base64[v & 63] : '=';
    }
    return out;
}

bool Base64Decode(const string &text, string *data)
{
    u32 v = 0;
    int count = 0, pad = 0;
    const char *p;
    size_t i;
    char c;

    data->erase();
    for (i = 0; i < text.size(); i++) {
        c = text[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == '=') {
            pad++;
            v <<= 6;
        } else {
            p = (c != 0) ? strchr(s_base64, c) : NULL;
            if (p == NULL || pad != 0) return false;
            v = (v << 6) | (u32)(p - s_base64);
        }
        if (++count == 4) {
            if (pad > 2) return false;
            *data += (char)(v >> 16);
            if (pad < 2) *data += (char)(v >> 8);
            if (pad < 1) *data += (char)v;
            count = 0;
            v = 0;
        }
    }
    return count == 0;
}

//------------------------------------------------------------------------------
// Big numbers: little-endian arrays of 32-bit words, all as long as the modulus

typedef std::vector<u32> Num;

static Num NumFromBytes(const string &b, size_t words)
{
    Num v(words, 0);
    size_t i, k;

    for (i = 0; i < b.size(); i++) {
        k = b.size() - 1 - i;
        if (i / 4 < words) v[i / 4] |= (u32)(unsigned char)b[k] << (8 * (i % 4));
    }
    return v;
}

static string NumToBytes(const Num &v, size_t size)
{
    string b(size, '\0');
    size_t i;

    for (i = 0; i < size; i++)
        if (i / 4 < v.size()) b[size - 1 - i] = (char)(v[i / 4] >> (8 * (i % 4)));
    return b;
}

static bool NumLess(const Num &a, const Num &b)
{
    size_t i = a.size();

    while (i-- > 0)
        if (a[i] != b[i]) return a[i] < b[i];
    return false;
}

static void NumSub(Num &a, const Num &b)
{
    u64 borrow = 0, t;
    size_t i;

    for (i = 0; i < a.size(); i++) {
        t = (u64)a[i] - b[i] - borrow;
        a[i] = (u32)t;
        borrow = (t >> 32) & 1;
    }
}

// a * b / 2^(32 * words) mod n
static Num MontMul(const Num &a, const Num &b, const Num &n, u32 n0)
{
    size_t words = n.size(), i, j;
    Num t(words + 2, 0), r;
    u64 c, v;
    u32 m;

    for (i = 0; i < words; i++) {
        c = 0;
        for (j = 0; j < words; j++) {
            v = (u64)a[j] * b[i] + t[j] + c;
            t[j] = (u32)v;
            c = v >> 32;
        }
        v = (u64)t[words] + c;
        t[words] = (u32)v;
        t[words + 1] = (u32)(v >> 32);

        m = t[0] * n0;
        c = ((u64)m * n[0] + t[0]) >> 32;
        for (j = 1; j < words; j++) {
            v = (u64)m * n[j] + t[j] + c;
            t[j - 1] = (u32)v;
            c = v >> 32;
        }
        v = (u64)t[words] + c;
        t[words - 1] = (u32)v;
        t[words] = t[words + 1] + (u32)(v >> 32);
    }
    r.assign(t.begin(), t.begin() + words);
    if (t[words] != 0 || !NumLess(r, n)) NumSub(r, n);
    return r;
}

// base ^ exponent mod n, all big-endian; the result is as long as n
static bool ModExp(const string &base, const string &exponent, const string &modulus, string *out)
{
    size_t words = (modulus.size() + 3) / 4, i;
    Num n, x, r, one;
    u32 inv = 1, top;
    int bit;

    if (modulus.size() < 64 || modulus.size() > 1024 || base.size() > modulus.size()) return false;
    n = NumFromBytes(modulus, words);
    x = NumFromBytes(base, words);
    if ((n[0] & 1) == 0 || !NumLess(x, n)) return false;
    for (i = 0; i < 5; i++) inv *= 2 - n[0] * inv;      // n[0]^-1 mod 2^32

    // r = 2^(64 * words) mod n, by doubling 1
    r.assign(words, 0);
    r[0] = 1;
    for (i = 0; i < 64 * words; i++) {
        size_t k;
        top = r[words - 1] >> 31;
        for (k = words - 1; k > 0; k--) r[k] = (r[k] << 1) | (r[k - 1] >> 31);
        r[0] <<= 1;
        if (top != 0 || !NumLess(r, n)) NumSub(r, n);
    }
    one.assign(words, 0);
    one[0] = 1;
    x = MontMul(x, r, n, 0 - inv);
    r = MontMul(one, r, n, 0 - inv);
    for (i = 0; i < exponent.size(); i++) {
        for (bit = 7; bit >= 0; bit--) {
            r = MontMul(r, r, n, 0 - inv);
            if (((unsigned char)exponent[i] >> bit) & 1) r = MontMul(r, x, n, 0 - inv);
        }
    }
    *out = NumToBytes(MontMul(r, one, n, 0 - inv), modulus.size());
    return true;
}

//------------------------------------------------------------------------------
// DER

struct Der {
    const unsigned char *p, *end;
};

static bool DerNext(Der *d, int tag, Der *content)
{
    size_t len, n;
    int found;

    if (d->end - d->p < 2) return false;
    found = *d->p++;
    len = *d->p++;
    if (len & 0x80) {
        n = len & 0x7F;
        if (n == 0 || n > 3 || (size_t)(d->end - d->p) < n) return false;
        for (len = 0; n > 0; n--) len = (len << 8) | *d->p++;
    }
    if (len > (size_t)(d->end - d->p)) return false;
    content->p = d->p;
    content->end = d->p + len;
    d->p += len;
    return found == tag;
}

static bool DerNumber(Der *d, string *value)
{
    Der c;

    if (!DerNext(d, 0x02, &c)) return false;
    while (c.p < c.end && *c.p == 0) c.p++;
    value->assign((const char *)c.p, c.end - c.p);
    return true;
}

static Der DerOf(const string &der)
{
    Der d;

    d.p = (const unsigned char *)der.data();
    d.end = d.p + der.size();
    return d;
}

bool RsaKeyFromPrivateDer(const string &der, RsaKey *key)
{
    Der d = DerOf(der), seq;
    string version;

    return DerNext(&d, 0x30, &seq) && DerNumber(&seq, &version) && version.empty() &&
        DerNumber(&seq, &key->n) && DerNumber(&seq, &key->e) && DerNumber(&seq, &key->d) &&
        !key->n.empty() && !key->d.empty();
}

bool RsaKeyFromCertificate(const string &der, RsaKey *key)
{
    // rsaEncryption, 1.2.840.113549.1.1.1
    static const unsigned char oid[] = { 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01 };
    Der d = DerOf(der), cert, tbs, skip, spki, alg, id, bits, seq;

    if (!DerNext(&d, 0x30, &cert) || !DerNext(&cert, 0x30, &tbs)) return false;
    if (tbs.p < tbs.end && *tbs.p == 0xA0 && !DerNext(&tbs, 0xA0, &skip)) return false; // version
    if (!DerNext(&tbs, 0x02, &skip) ||              // serial number
        !DerNext(&tbs, 0x30, &skip) ||              // signature algorithm
        !DerNext(&tbs, 0x30, &skip) ||              // issuer
        !DerNext(&tbs, 0x30, &skip) ||              // validity
        !DerNext(&tbs, 0x30, &skip) ||              // subject
        !DerNext(&tbs, 0x30, &spki)) return false;
    if (!DerNext(&spki, 0x30, &alg) || !DerNext(&alg, 0x06, &id)) return false;
    if (id.end - id.p != sizeof(oid) || memcmp(id.p, oid, sizeof(oid)) != 0) return false;
    if (!DerNext(&spki, 0x03, &bits) || bits.p >= bits.end || *bits.p++ != 0) return false;
    if (!DerNext(&bits, 0x30, &seq)) return false;
    key->d.erase();
    return DerNumber(&seq, &key->n) && DerNumber(&seq, &key->e) && !key->n.empty() && !key->e.empty();
}

//------------------------------------------------------------------------------
// RSA paddings (RFC 8017)

static void Mgf1Xor(string &data, size_t offset, size_t size, const string &seed)
{
    string block;
    size_t i;
    char counter[4];

    for (i = 0; i < size; i++) {
        if (i % SHA1_SIZE == 0) {
            size_t c = i / SHA1_SIZE;
            counter[0] = (char)(c >> 24);
            counter[1] = (char)(c >> 16);
            counter[2] = (char)(c >> 8);
            counter[3] = (char)c;
            block = Sha1Hash(seed + string(counter, 4));
        }
        data[offset + i] = (char)(data[offset + i] ^ block[i % SHA1_SIZE]);
    }
}

bool RsaDecryptOaep(const RsaKey &key, const string &cipher, string *plain)
{
    string em, label = Sha1Hash("");
    size_t k = key.n.size(), db = 1 + SHA1_SIZE, i;
    unsigned char bad = 0;

    if (key.d.empty() || cipher.size() != k || k < 2 * SHA1_SIZE + 2) return false;
    if (!ModExp(cipher, key.d, key.n, &em)) return false;

    // em = 00 | masked seed | masked (label hash | 00.. | 01 | message)
    Mgf1Xor(em, 1, SHA1_SIZE, em.substr(db));
    Mgf1Xor(em, db, k - db, em.substr(1, SHA1_SIZE));
    bad |= (unsigned char)em[0];
    for (i = 0; i < SHA1_SIZE; i++) bad |= (unsigned char)(em[db + i] ^ label[i]);
    for (i = db + SHA1_SIZE; i < k && em[i] == 0; i++) {}
    if (bad != 0 || i >= k || em[i] != 1) return false;
    *plain = em.substr(i + 1);
    return true;
}

bool RsaVerifyPss(const RsaKey &key, const string &message, const string &signature)
{
    string em, h, db;
    size_t k = key.n.size(), emSize, bits, i, n;
    unsigned char top, mask;

    if (k == 0 || signature.size() != k || !ModExp(signature, key.e, key.n, &em)) return false;

    // The encoded message has one bit less than the modulus
    bits = 8 * k;
    for (top = (unsigned char)key.n[0]; (top & 0x80) == 0; top = (unsigned char)(top << 1)) bits--;
    bits--;
    emSize = (bits + 7) / 8;
    if (emSize < k) {
        if (em[0] != 0) return false;
        em.erase(0, 1);
    }
    if (emSize < 2 * SHA1_SIZE + 2 || (unsigned char)em[emSize - 1] != 0xBC) return false;

    // em = masked (00.. | 01 | salt) | hash | BC
    n = emSize - SHA1_SIZE - 1;
    h = em.substr(n, SHA1_SIZE);
    db = em.substr(0, n);
    mask = (unsigned char)(0xFF >> (8 * emSize - bits));
    if (((unsigned char)db[0] & ~mask) != 0) return false;
    Mgf1Xor(db, 0, n, h);
    db[0] = (char)(db[0] & mask);
    for (i = 0; i < n - SHA1_SIZE - 1; i++) if (db[i] != 0) return false;
    if (db[i] != 1) return false;
    return SecureEqual(h, Sha1Hash(string(8, '\0') + Sha1Hash(message) + db.substr(i + 1)));
}
