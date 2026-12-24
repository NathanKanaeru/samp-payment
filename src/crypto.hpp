// Hash/HMAC helpers. OpenSSL on Linux, BCrypt on Windows.
#pragma once
#include <string>
namespace qris {
std::string Sha512Hex(const std::string& input);
std::string Sha256Hex(const std::string& input);
std::string HmacSha256Hex(const std::string& key, const std::string& data);
} // namespace qris
