/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */
//
// crypto.h - the cryptography that pairing needs
//
// SHA-1, HMAC-SHA-1 and RSA (OAEP decryption, PSS verification) as fixed by
// [MS-DTAG] and [MS-RXAD]. Implemented here so that the device and the desktop
// run the same tested code. The private key operation is not constant time.
//
#ifndef PIMCX_CRYPTO_H
#define PIMCX_CRYPTO_H

#include <stddef.h>
#include <string>

#define SHA1_SIZE   20

struct Sha1 {
    unsigned long h[5];
    unsigned long bytesLow, bytesHigh;
    unsigned char block[64];
};

void Sha1Init(Sha1 *s);
void Sha1Update(Sha1 *s, const void *data, size_t size);
void Sha1Final(Sha1 *s, unsigned char out[SHA1_SIZE]);
std::string Sha1Hash(const std::string &data);
std::string HmacSha1(const std::string &key, const std::string &text);

// Compares without revealing where the first difference is
bool SecureEqual(const std::string &a, const std::string &b);

std::string Base64Encode(const std::string &data);
// White space is skipped; anything else that is not base64 fails
bool Base64Decode(const std::string &text, std::string *data);

// Big-endian numbers without leading zero bytes. d is empty in public keys.
struct RsaKey {
    std::string n, e, d;
};

bool RsaKeyFromPrivateDer(const std::string &der, RsaKey *key);     // PKCS #1
bool RsaKeyFromCertificate(const std::string &der, RsaKey *key);    // X.509

// OAEP with SHA-1, MGF1 and an empty label
bool RsaDecryptOaep(const RsaKey &key, const std::string &cipher, std::string *plain);
// PSS with SHA-1, MGF1 and a 20-byte salt
bool RsaVerifyPss(const RsaKey &key, const std::string &message, const std::string &signature);

#endif
