#pragma once
#include <chrono>
#include <string>

namespace alpha::auth {

struct Session {
    std::string                           api_key;
    std::string                           access_token;
    std::string                           user_id;
    std::string                           user_name;
    std::string                           email;
    std::chrono::system_clock::time_point expires_at;

    // Token expires at 06:00 IST the day after login (regulatory requirement).
    [[nodiscard]] bool is_valid() const noexcept {
        return !access_token.empty() &&
               std::chrono::system_clock::now() < expires_at;
    }

    // Value for the HTTP Authorization header on every signed request.
    [[nodiscard]] std::string authorization_header() const {
        return "token " + api_key + ":" + access_token;
    }
};

} // namespace alpha::auth
