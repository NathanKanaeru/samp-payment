#include "crypto.hpp"
#include <cstdio>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/sha.h>
#endif

namespace qris {

std::string Sha512Hex(const std::string& input) {
    unsigned char digest[64];
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA512_ALGORITHM, nullptr, 0)))
        return "";
    NTSTATUS st = BCryptHash(alg, nullptr, 0,
                             reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
                             static_cast<ULONG>(input.size()), digest, sizeof(digest));
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!BCRYPT_SUCCESS(st)) return "";
#else
    SHA512(reinterpret_cast<const unsigned char*>(input.data()), input.size(), digest);
#endif
    char out[129];
    for (int i = 0; i < 64; ++i) std::snprintf(out + i * 2, 3, "%02x", digest[i]);
    return std::string(out, 128);
}

} // namespace qris
