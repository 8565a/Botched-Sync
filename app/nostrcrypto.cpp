// zunesync — Nostr cryptography for Nostr Wallet Connect (see nostrcrypto.h).
// BIP-340 is written out step by step from the spec, using OpenSSL's
// secp256k1 point arithmetic.
// License: GPL-3.0-or-later
#include "nostrcrypto.h"

#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/obj_mac.h>

#include <cstring>
#include <memory>

namespace nostr {
namespace {

struct Curve {
    EC_GROUP *group = nullptr;
    BIGNUM *n = nullptr;   // order
    BIGNUM *p = nullptr;   // field prime
    Curve()
    {
        group = EC_GROUP_new_by_curve_name(NID_secp256k1);
        n = BN_new();
        p = BN_new();
        if (group) {
            EC_GROUP_get_order(group, n, nullptr);
            EC_GROUP_get_curve(group, p, nullptr, nullptr, nullptr);
        }
    }
    ~Curve()
    {
        EC_GROUP_free(group);
        BN_free(n);
        BN_free(p);
    }
};
const Curve &curve()
{
    static const Curve c;
    return c;
}

using BnPtr = std::unique_ptr<BIGNUM, decltype(&BN_clear_free)>;
using PointPtr = std::unique_ptr<EC_POINT, decltype(&EC_POINT_clear_free)>;
using CtxPtr = std::unique_ptr<BN_CTX, decltype(&BN_CTX_free)>;

BnPtr bn() { return BnPtr(BN_new(), &BN_clear_free); }
BnPtr bnFrom(const unsigned char *b32) { return BnPtr(BN_bin2bn(b32, 32, nullptr), &BN_clear_free); }
PointPtr point() { return PointPtr(EC_POINT_new(curve().group), &EC_POINT_clear_free); }

bool toBytes32(const BIGNUM *v, unsigned char *out) { return BN_bn2binpad(v, out, 32) == 32; }

// x and "is y even" of a point
bool affine(const EC_POINT *pt, unsigned char *x32, bool &evenY, BN_CTX *ctx)
{
    BnPtr x = bn(), y = bn();
    if (!EC_POINT_get_affine_coordinates(curve().group, pt, x.get(), y.get(), ctx))
        return false;
    evenY = !BN_is_odd(y.get());
    return toBytes32(x.get(), x32);
}

// The point with this x and an even y (BIP-340 lift_x).
bool liftX(const unsigned char *x32, EC_POINT *out, BN_CTX *ctx)
{
    BnPtr x = bnFrom(x32);
    if (!x || BN_cmp(x.get(), curve().p) >= 0)
        return false;
    return EC_POINT_set_compressed_coordinates(curve().group, out, x.get(), 0, ctx) == 1;
}

Bytes32 taggedHash(const char *tag, const unsigned char *a, size_t alen,
                   const unsigned char *b = nullptr, size_t blen = 0,
                   const unsigned char *c = nullptr, size_t clen = 0)
{
    const Bytes32 t = sha256(reinterpret_cast<const unsigned char *>(tag), std::strlen(tag));
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> s(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    Bytes32 out{};
    unsigned int len = 0;
    if (!s || EVP_DigestInit_ex(s.get(), EVP_sha256(), nullptr) != 1)
        return out;
    EVP_DigestUpdate(s.get(), t.data(), 32);
    EVP_DigestUpdate(s.get(), t.data(), 32);
    EVP_DigestUpdate(s.get(), a, alen);
    if (b) EVP_DigestUpdate(s.get(), b, blen);
    if (c) EVP_DigestUpdate(s.get(), c, clen);
    EVP_DigestFinal_ex(s.get(), out.data(), &len);
    return out;
}

// secret in [1, n-1]
bool validSecret(const BIGNUM *d)
{
    return !BN_is_zero(d) && BN_cmp(d, curve().n) < 0;
}

} // namespace

Bytes32 sha256(const unsigned char *data, size_t len)
{
    Bytes32 out{};
    unsigned int n = 0;
    EVP_Digest(data, len, out.data(), &n, EVP_sha256(), nullptr);
    return out;
}

bool xonlyPublicKey(const Bytes32 &secret, Bytes32 &pubOut)
{
    CtxPtr ctx(BN_CTX_new(), &BN_CTX_free);
    BnPtr d = bnFrom(secret.data());
    if (!curve().group || !d || !validSecret(d.get()))
        return false;
    PointPtr P = point();
    bool even = false;
    return EC_POINT_mul(curve().group, P.get(), d.get(), nullptr, nullptr, ctx.get())
           && affine(P.get(), pubOut.data(), even, ctx.get());
}

bool schnorrSign(const Bytes32 &msg, const Bytes32 &secret, const Bytes32 &auxRand,
                 std::array<unsigned char, 64> &sigOut)
{
    const Curve &C = curve();
    CtxPtr ctx(BN_CTX_new(), &BN_CTX_free);
    BnPtr d0 = bnFrom(secret.data());
    if (!C.group || !d0 || !validSecret(d0.get()))
        return false;

    // P = d'G; d = d' if P has even y, else n - d'
    PointPtr P = point();
    unsigned char px[32];
    bool pEven = false;
    if (!EC_POINT_mul(C.group, P.get(), d0.get(), nullptr, nullptr, ctx.get())
        || !affine(P.get(), px, pEven, ctx.get()))
        return false;
    BnPtr d = bn();
    if (pEven) BN_copy(d.get(), d0.get());
    else BN_sub(d.get(), C.n, d0.get());
    unsigned char dBytes[32];
    if (!toBytes32(d.get(), dBytes))
        return false;

    // t = bytes(d) xor hash_aux(a); rand = hash_nonce(t || bytes(P) || m)
    const Bytes32 aux = taggedHash("BIP0340/aux", auxRand.data(), 32);
    unsigned char t[32];
    for (int i = 0; i < 32; ++i)
        t[i] = dBytes[i] ^ aux[i];
    const Bytes32 rand = taggedHash("BIP0340/nonce", t, 32, px, 32, msg.data(), 32);

    // k' = int(rand) mod n; fail if 0
    BnPtr k0 = bnFrom(rand.data());
    BN_mod(k0.get(), k0.get(), C.n, ctx.get());
    if (BN_is_zero(k0.get()))
        return false;
    PointPtr R = point();
    unsigned char rx[32];
    bool rEven = false;
    if (!EC_POINT_mul(C.group, R.get(), k0.get(), nullptr, nullptr, ctx.get())
        || !affine(R.get(), rx, rEven, ctx.get()))
        return false;
    BnPtr k = bn();
    if (rEven) BN_copy(k.get(), k0.get());
    else BN_sub(k.get(), C.n, k0.get());

    // e = int(hash_challenge(bytes(R) || bytes(P) || m)) mod n
    const Bytes32 eh = taggedHash("BIP0340/challenge", rx, 32, px, 32, msg.data(), 32);
    BnPtr e = bnFrom(eh.data());
    BN_mod(e.get(), e.get(), C.n, ctx.get());

    // sig = bytes(R) || bytes((k + e*d) mod n)
    BnPtr s = bn();
    BN_mod_mul(s.get(), e.get(), d.get(), C.n, ctx.get());
    BN_mod_add(s.get(), s.get(), k.get(), C.n, ctx.get());
    std::memcpy(sigOut.data(), rx, 32);
    if (!toBytes32(s.get(), sigOut.data() + 32))
        return false;

    std::memset(dBytes, 0, sizeof dBytes);
    std::memset(t, 0, sizeof t);
    // Check our own signature, as BIP-340 recommends.
    Bytes32 pub;
    std::memcpy(pub.data(), px, 32);
    return schnorrVerify(msg, pub, sigOut);
}

bool schnorrVerify(const Bytes32 &msg, const Bytes32 &xonlyPub, const std::array<unsigned char, 64> &sig)
{
    const Curve &C = curve();
    CtxPtr ctx(BN_CTX_new(), &BN_CTX_free);
    PointPtr P = point();
    if (!C.group || !liftX(xonlyPub.data(), P.get(), ctx.get()))
        return false;
    BnPtr r = bnFrom(sig.data()), s = bnFrom(sig.data() + 32);
    if (BN_cmp(r.get(), C.p) >= 0 || BN_cmp(s.get(), C.n) >= 0)
        return false;
    const Bytes32 eh = taggedHash("BIP0340/challenge", sig.data(), 32, xonlyPub.data(), 32, msg.data(), 32);
    BnPtr e = bnFrom(eh.data());
    BN_mod(e.get(), e.get(), C.n, ctx.get());
    // R = sG - eP
    BnPtr negE = bn();
    BN_sub(negE.get(), C.n, e.get());
    BN_mod(negE.get(), negE.get(), C.n, ctx.get());
    PointPtr R = point();
    if (!EC_POINT_mul(C.group, R.get(), s.get(), P.get(), negE.get(), ctx.get()))
        return false;
    if (EC_POINT_is_at_infinity(C.group, R.get()))
        return false;
    unsigned char rx[32];
    bool even = false;
    if (!affine(R.get(), rx, even, ctx.get()) || !even)
        return false;
    return std::memcmp(rx, sig.data(), 32) == 0;
}

bool sharedSecret(const Bytes32 &secret, const Bytes32 &theirXonlyPub, Bytes32 &out)
{
    const Curve &C = curve();
    CtxPtr ctx(BN_CTX_new(), &BN_CTX_free);
    BnPtr d = bnFrom(secret.data());
    PointPtr Q = point(), S = point();
    if (!C.group || !d || !validSecret(d.get()) || !liftX(theirXonlyPub.data(), Q.get(), ctx.get()))
        return false;
    bool even = false;
    return EC_POINT_mul(C.group, S.get(), nullptr, Q.get(), d.get(), ctx.get())
           && affine(S.get(), out.data(), even, ctx.get());
}

static bool aesCbc(bool encrypt, const Bytes32 &key, const std::array<unsigned char, 16> &iv,
                   const Bytes &in, Bytes &out)
{
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> c(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    if (!c || EVP_CipherInit_ex(c.get(), EVP_aes_256_cbc(), nullptr, key.data(), iv.data(), encrypt ? 1 : 0) != 1)
        return false;   // PKCS#7 padding is on by default
    out.assign(in.size() + 16, 0);
    int n1 = 0, n2 = 0;
    if (EVP_CipherUpdate(c.get(), out.data(), &n1, in.data(), int(in.size())) != 1
        || EVP_CipherFinal_ex(c.get(), out.data() + n1, &n2) != 1)
        return false;
    out.resize(size_t(n1 + n2));
    return true;
}

bool aes256cbcEncrypt(const Bytes32 &key, const std::array<unsigned char, 16> &iv, const Bytes &plain, Bytes &out)
{
    return aesCbc(true, key, iv, plain, out);
}

bool aes256cbcDecrypt(const Bytes32 &key, const std::array<unsigned char, 16> &iv, const Bytes &cipher, Bytes &out)
{
    return aesCbc(false, key, iv, cipher, out);
}

std::string toHex(const unsigned char *p, size_t n)
{
    static const char *digits = "0123456789abcdef";
    std::string s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; ++i) {
        s.push_back(digits[p[i] >> 4]);
        s.push_back(digits[p[i] & 15]);
    }
    return s;
}

bool fromHex(const std::string &hex, unsigned char *out, size_t n)
{
    if (hex.size() != n * 2)
        return false;
    auto val = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < n; ++i) {
        const int hi = val(hex[2 * i]), lo = val(hex[2 * i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out[i] = static_cast<unsigned char>(hi * 16 + lo);
    }
    return true;
}

} // namespace nostr
