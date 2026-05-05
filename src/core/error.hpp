#pragma once
#include <string>

namespace alpha {

struct Error {
    enum class Code : int {
        ok = 0,
        unknown,
        // Network
        network_timeout,
        network_error,
        // HTTP
        http_rate_limited,   // 429
        http_unauthorized,   // 401
        http_client_error,   // other 4xx
        http_server_error,   // 5xx
        // Auth
        auth_invalid_token,
        auth_exchange_failed,
        auth_checksum_error,
        // Parse
        parse_error,
        parse_missing_field,
        // IO
        io_file_not_found,
        io_write_failed,
    };

    Code        code   {Code::unknown};
    std::string message;
    int         http_status {0};

    [[nodiscard]] bool ok()           const noexcept { return code == Code::ok; }
    [[nodiscard]] bool is_retryable() const noexcept {
        return code == Code::http_rate_limited ||
               code == Code::http_server_error ||
               code == Code::network_timeout   ||
               code == Code::network_error;
    }

    static Error none() noexcept { return {Code::ok, {}, 0}; }

    static Error from_http(int status, std::string msg = {}) {
        Code c = (status == 429) ? Code::http_rate_limited
               : (status == 401) ? Code::http_unauthorized
               : (status >= 500) ? Code::http_server_error
               :                   Code::http_client_error;
        return {c, std::move(msg), status};
    }

    static Error parse(std::string msg) { return {Code::parse_error, std::move(msg), 0}; }
    static Error io(std::string msg)    { return {Code::io_write_failed, std::move(msg), 0}; }
};

} // namespace alpha
