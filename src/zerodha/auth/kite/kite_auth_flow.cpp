#include "kite_auth_flow.hpp"
#include "../../../utils/sha256.hpp"
#include <format>
#include <iostream>

namespace alpha::auth::kite {

std::string KiteAuthFlow::login_url(const KiteCredentials& creds) {
    return std::format(
        "https://kite.zerodha.com/connect/login?v=3&api_key={}", creds.api_key);
}

std::expected<std::string, Error> KiteAuthFlow::prompt_request_token() {
    std::cout
        << "\n╔══════════════════════════════════════════════════════╗\n"
           "║          Project Alpha — Kite Connect Auth           ║\n"
           "╚══════════════════════════════════════════════════════╝\n\n"
           "  1. Open the URL printed above in your browser.\n"
           "  2. Log in with your Zerodha credentials.\n"
           "  3. After the redirect, copy the value of\n"
           "     'request_token' from the address bar.\n\n"
           "  Paste request_token: ";
    std::cout.flush();

    std::string token;
    if (!std::getline(std::cin, token))
        return std::unexpected(Error{Error::Code::auth_invalid_token, "stdin closed"});

    const auto a = token.find_first_not_of(" \t\r\n");
    const auto b = token.find_last_not_of(" \t\r\n");
    if (a == std::string::npos)
        return std::unexpected(Error{Error::Code::auth_invalid_token, "empty request_token"});

    return token.substr(a, b - a + 1);
}

std::expected<std::string, Error> KiteAuthFlow::compute_checksum(
    const KiteCredentials& creds, std::string_view request_token)
{
    try {
        // Documented order: api_key + request_token + api_secret (no separators)
        return alpha::crypto::sha256_hex(
            creds.api_key + std::string(request_token) + creds.api_secret);
    } catch (const std::exception& ex) {
        return std::unexpected(Error{Error::Code::auth_checksum_error, ex.what()});
    }
}

} // namespace alpha::auth::kite
