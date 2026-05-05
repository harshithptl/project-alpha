#pragma once
#include "../../core/candle_record.hpp"
#include "../auth/i_session_provider.hpp"
#include "../../http/i_http_client.hpp"
#include "../../core/error.hpp"
#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <string_view>
#include <vector>

namespace alpha::fetcher {

class KiteFetcher {
    std::shared_ptr<http::IHttpClient>      http_;
    std::shared_ptr<auth::ISessionProvider> session_;

    static constexpr std::string_view kHistoricalBase =
        "https://api.kite.trade/instruments/historical";

    [[nodiscard]] std::expected<std::vector<CandleRecord>, Error>
    parse_candles(std::string_view json) const;

public:
    struct Request {
        int32_t                               instrument_token;
        std::chrono::system_clock::time_point from_utc;
        std::chrono::system_clock::time_point to_utc;
        bool                                  oi{true};
    };

    KiteFetcher(std::shared_ptr<http::IHttpClient>      http,
                std::shared_ptr<auth::ISessionProvider> session);

    // Fetches 1-minute OHLCV+OI candles for the given instrument and UTC window.
    // from_utc / to_utc are converted to IST strings internally before calling the API.
    // Returns an empty vector (not an error) when the instrument had zero trades.
    [[nodiscard]] std::expected<std::vector<CandleRecord>, Error>
    fetch_minute_candles(const Request& req);
};

} // namespace alpha::fetcher
