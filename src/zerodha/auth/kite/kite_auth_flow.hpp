#pragma once
#include "kite_credentials.hpp"
#include "../../../core/error.hpp"
#include <expected>
#include <string>
#include <string_view>

namespace alpha::auth::kite {

// Stateless helpers for the three-step Kite Connect OAuth flow.
// No network calls — only URL construction, terminal I/O, and SHA-256.
class KiteAuthFlow {
public:
    KiteAuthFlow() = delete;

    // Step 1 — URL the user must open in a browser.
    [[nodiscard]] static std::string login_url(const KiteCredentials& creds);

    // Step 2 — Prints the login URL prompt and reads the request_token from stdin.
    [[nodiscard]] static std::expected<std::string, Error> prompt_request_token();

    // Step 3 — SHA-256(api_key + request_token + api_secret), lowercase hex.
    [[nodiscard]] static std::expected<std::string, Error> compute_checksum(
        const KiteCredentials& creds,
        std::string_view       request_token);
};

} // namespace alpha::auth::kite
