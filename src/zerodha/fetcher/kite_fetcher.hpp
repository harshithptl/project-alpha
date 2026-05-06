#pragma once
#include "../kite_api_base.hpp"
#include "../../core/candle_record.hpp"
#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <vector>

namespace alpha::fetcher {

class KiteFetcher : public zerodha::KiteApiBase {
    static constexpr std::string_view kHistoricalBase =
        "https://api.kite.trade/instruments/historical";

public:
    struct Request {
        int32_t                               instrument_token;
        std::chrono::system_clock::time_point from_utc;
        std::chrono::system_clock::time_point to_utc;
        bool                                  oi{true};
    };

    KiteFetcher(std::shared_ptr<http::IHttpClient>      http,
                std::shared_ptr<auth::ISessionProvider> session)
        : KiteApiBase(std::move(http), std::move(session)) {}

    // Fetches 1-minute OHLCV+OI candles for the given instrument and UTC window.
    // from_utc / to_utc are converted to IST strings internally before calling the API.
    // Returns an empty vector (not an error) when the instrument had zero trades.
    [[nodiscard]] std::expected<std::vector<CandleRecord>, Error>
    fetch_minute_candles(const Request& req);
};

} // namespace alpha::fetcher
