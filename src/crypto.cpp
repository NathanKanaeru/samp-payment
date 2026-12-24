#include "crypto.hpp"
#include <cstdio>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/sha.h>
#include <openssl/hmac.h>
#endif

namespace qris {

std::string Sha512Hex(const std::string& input) {
    unsigned char digest[64];
#ifdef _WIN32
    // BCryptCreateHash path (Vista+) instead of BCryptHash (Win8+ only).
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA512_ALGORITHM, nullptr, 0)))
        return "";
    BCRYPT_HASH_HANDLE hash = nullptr;
    NTSTATUS st = BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0);
    if (BCRYPT_SUCCESS(st))
        st = BCryptHashData(hash,
                            reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
                            static_cast<ULONG>(input.size()), 0);
    if (BCRYPT_SUCCESS(st))
        st = BCryptFinishHash(hash, digest, sizeof(digest), 0);
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!BCRYPT_SUCCESS(st)) return "";
#else
    SHA512(reinterpret_cast<const unsigned char*>(input.data()), input.size(), digest);
#endif
    char out[129];
    for (int i = 0; i < 64; ++i) std::snprintf(out + i * 2, 3, "%02x", digest[i]);
    return std::string(out, 128);
}


static std::string ToHex(const unsigned char* d, int n) {
    std::string out; char buf[3];
    for (int i = 0; i < n; ++i) { std::snprintf(buf, 3, "%02x", d[i]); out += buf; }
    return out;
}

#ifdef _WIN32
static bool BcryptHash(const wchar_t* algo, const std::string& input,
                       const std::string* hmac_key, unsigned char* digest, ULONG len) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    ULONG flags = hmac_key ? BCRYPT_ALG_HANDLE_HMAC_FLAG : 0;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, algo, nullptr, flags)))
        return false;
    BCRYPT_HASH_HANDLE hash = nullptr;
    NTSTATUS st = BCryptCreateHash(alg, &hash, nullptr, 0,
        hmac_key ? reinterpret_cast<PUCHAR>(const_cast<char*>(hmac_key->data())) : nullptr,
        hmac_key ? static_cast<ULONG>(hmac_key->size()) : 0, 0);
    if (BCRYPT_SUCCESS(st))
        st = BCryptHashData(hash,
            reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
            static_cast<ULONG>(input.size()), 0);
    if (BCRYPT_SUCCESS(st)) st = BCryptFinishHash(hash, digest, len, 0);
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    return BCRYPT_SUCCESS(st);
}
#endif

std::string Sha256Hex(const std::string& input) {
    unsigned char digest[32];
#ifdef _WIN32
    if (!BcryptHash(BCRYPT_SHA256_ALGORITHM, input, nullptr, digest, 32)) return "";
#else
    SHA256(reinterpret_cast<const unsigned char*>(input.data()), input.size(), digest);
#endif
    return ToHex(digest, 32);
}

std::string HmacSha256Hex(const std::string& key, const std::string& data) {
    unsigned char digest[32];
#ifdef _WIN32
    if (!BcryptHash(BCRYPT_SHA256_ALGORITHM, data, &key, digest, 32)) return "";
#else
    unsigned int len = 0;
    HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()),
         reinterpret_cast<const unsigned char*>(data.data()), data.size(), digest, &len);
#endif
    return ToHex(digest, 32);
}

} // namespace qris
