#pragma once
#include "auth/i_session_provider.hpp"
#include "../http/i_http_client.hpp"
#include "../core/candle_record.hpp"
#include "../core/error.hpp"
#include <expected>
#include <memory>
#include <vector>

namespace alpha::zerodha {

// Shared base for all classes that make authorized Kite API calls.
// Holds the HTTP client + session provider and exposes two protected helpers:
//   authorized_get      — injects the session token and executes a GET
//   parse_candle_response — deserialises a standard /instruments/historical response
class KiteApiBase {
protected:
    std::shared_ptr<http::IHttpClient>      http_;
    std::shared_ptr<auth::ISessionProvider> session_;

    KiteApiBase(std::shared_ptr<http::IHttpClient>      http,
                std::shared_ptr<auth::ISessionProvider> session)
        : http_(std::move(http))
        , session_(std::move(session)) {}

    // Fetches session, appends Authorization header, executes GET.
    // Returns the raw Response on success (status check left to callers).
    [[nodiscard]] std::expected<http::Response, Error>
    authorized_get(const std::string&    url,
                   http::QueryParams     params = {}) const;

    // Parses the standard Kite historical candles response body:
    //   { "status":"success", "data":{ "candles": [[ts,o,h,l,c,vol,oi], ...] } }
    // Returns an empty vector (not an error) when the candles array is missing/null.
    [[nodiscard]] static std::expected<std::vector<fetcher::CandleRecord>, Error>
    parse_candle_response(std::string_view json);
};

} // namespace alpha::zerodha
