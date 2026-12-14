// zunesync — the small bit of Nostr cryptography Nostr Wallet Connect needs,
// on OpenSSL's libcrypto: BIP-340 Schnorr signatures, x-only public keys,
// the NIP-04 shared secret (ECDH x coordinate) and AES-256-CBC.
// Plain C++ (no Qt) so it can be tested on its own.
// License: GPL-3.0-or-later
#pragma once

#include <array>
#include <string>
#include <vector>

namespace nostr {

using Bytes32 = std::array<unsigned char, 32>;
using Bytes = std::vector<unsigned char>;

// All return false on bad input (e.g. a secret key of zero or >= the curve order).
bool xonlyPublicKey(const Bytes32 &secret, Bytes32 &pubOut);
bool schnorrSign(const Bytes32 &msg, const Bytes32 &secret, const Bytes32 &auxRand,
                 std::array<unsigned char, 64> &sigOut);
bool schnorrVerify(const Bytes32 &msg, const Bytes32 &xonlyPub, const std::array<unsigned char, 64> &sig);
// NIP-04: x coordinate of secret * (the even-y point with this x).
bool sharedSecret(const Bytes32 &secret, const Bytes32 &theirXonlyPub, Bytes32 &out);

Bytes32 sha256(const unsigned char *data, size_t len);
bool aes256cbcEncrypt(const Bytes32 &key, const std::array<unsigned char, 16> &iv,
                      const Bytes &plain, Bytes &out);
bool aes256cbcDecrypt(const Bytes32 &key, const std::array<unsigned char, 16> &iv,
                      const Bytes &cipher, Bytes &out);

std::string toHex(const unsigned char *p, size_t n);
bool fromHex(const std::string &hex, unsigned char *out, size_t n);   // exactly n bytes

} // namespace nostr
