// SHA-512 hex digest (Midtrans signature_key). OpenSSL on Linux,
// BCrypt on Windows.
#pragma once
#include <string>
namespace qris {
std::string Sha512Hex(const std::string& input);
} // namespace qris
