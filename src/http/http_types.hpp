#pragma once
#include <string>
#include <unordered_map>
#include <vector>

namespace alpha::http {

using Headers     = std::unordered_map<std::string, std::string>;
using QueryParams = std::vector<std::pair<std::string, std::string>>;
using FormParams  = std::vector<std::pair<std::string, std::string>>;

struct Request {
    enum class Method { GET, POST, DELETE_ };

    Method       method       {Method::GET};
    std::string  url;
    Headers      headers;
    QueryParams  query_params;  // URL-encoded and appended to URL
    FormParams   form_params;   // application/x-www-form-urlencoded body
    std::string  body;          // raw body (used when form_params is empty on POST)
    int          timeout_ms   {30'000};
};

struct Response {
    int         status_code {0};
    Headers     headers;
    std::string body;

    [[nodiscard]] bool ok()     const noexcept { return status_code >= 200 && status_code < 300; }
    [[nodiscard]] bool is_4xx() const noexcept { return status_code >= 400 && status_code < 500; }
    [[nodiscard]] bool is_5xx() const noexcept { return status_code >= 500; }
};

} // namespace alpha::http
