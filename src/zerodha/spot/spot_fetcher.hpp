#pragma once
#include "../kite_api_base.hpp"
#include "index_registry.hpp"
#include "../../core/candle_record.hpp"
#include <chrono>
#include <expected>
#include <string_view>
#include <vector>

namespace alpha::spot {

// High-level index price fetcher.
// Inherits KiteApiBase for authorized HTTP access.
// Supports:
//   fetch_ltp     — live last-traded price via /quote/ltp
//   fetch_ohlc    — live OHLC + last price via /quote/ohlc
//   fetch_history — historical 1-minute candles via /instruments/historical,
//                   auto-chunked into ≤59-day windows with 350ms pacing
class SpotFetcher : public zerodha::KiteApiBase {
    IndexRegistry registry_;

    static constexpr std::string_view kQuoteBase     = "https://api.kite.trade/quote";
    static constexpr std::string_view kHistoricalBase = "https://api.kite.trade/instruments/historical";
    static constexpr int              kMaxChunkDays   = 59;

public:
    struct OhlcBar {
        float last_price;
        float open, high, low, close;
    };

    SpotFetcher(std::shared_ptr<http::IHttpClient>      http,
                std::shared_ptr<auth::ISessionProvider> session,
                IndexRegistry                          registry);

    // Live last-traded price.  name = "NIFTY" | "BANKNIFTY" | "VIX" | ...
    [[nodiscard]] std::expected<float, Error>
    fetch_ltp(std::string_view name) const;

    // Live open/high/low/close + last price.
    [[nodiscard]] std::expected<OhlcBar, Error>
    fetch_ohlc(std::string_view name) const;

    // Historical 1-minute candles for the given UTC range.
    // Automatically splits long ranges into ≤59-day chunks (Kite 60-day limit)
    // and sleeps 350 ms between chunks to stay within rate limits.
    [[nodiscard]] std::expected<std::vector<fetcher::CandleRecord>, Error>
    fetch_history(std::string_view                         name,
                  std::chrono::system_clock::time_point from_utc,
                  std::chrono::system_clock::time_point to_utc) const;

private:
    [[nodiscard]] std::expected<float,   Error> parse_ltp (std::string_view json, std::string_view symbol) const;
    [[nodiscard]] std::expected<OhlcBar, Error> parse_ohlc(std::string_view json, std::string_view symbol) const;
};

} // namespace alpha::spot
