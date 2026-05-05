#pragma once
#include <string>
#include <string_view>

namespace alpha::crypto {

// Returns lowercase hex-encoded SHA-256 of the input.
// Backed by OpenSSL EVP (already linked via libcurl's TLS dependency).
// Throws std::runtime_error only on catastrophic OpenSSL failure (never in practice).
[[nodiscard]] std::string sha256_hex(std::string_view data);

} // namespace alpha::crypto
