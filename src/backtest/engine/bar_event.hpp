#pragma once
#include "../../core/candle_record.hpp"
#include "../../truedata/instrument_meta.hpp"
#include "../../truedata/truedata_parser.hpp"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <span>

namespace alpha::backtest {

struct DayContext {
    std::chrono::year_month_day            date;
    int32_t                                lot_size;
    const truedata::DayStore&              chain;
    std::span<const fetcher::CandleRecord> spot_bars;
    float                                  vix_open{0.0f};      // VIX at session open
    float                                  vix_pct80_20d{0.0f}; // 80th pct of prev 20 days
    float                                  iv_rank{0.0f};       // 252-day IV rank (0–100)
    float                                  spot_open{0.0f};     // first bar's open for this day
    float                                  spot_prev_close{0.0f}; // last bar's close of prior session
};

// Emitted once per spot bar. Provides the current spot price and a zero-copy
// window into the DayStore for option chain lookups at this timestamp.
struct BarEvent {
    int64_t                         timestamp_ms;
    fetcher::CandleRecord           spot;
    const truedata::DayStore*       chain;  // non-owning; valid for the duration of on_bar

    // Returns the bar for (strike, type) at exactly this timestamp, or nullptr
    // if there was no trade that minute (sparse TrueData — common for OTM options).
    [[nodiscard]] const fetcher::CandleRecord*
    chain_bar(float strike, truedata::OptionType type) const noexcept {
        auto* s = find_series(strike, type);
        if (!s) return nullptr;
        return find_exact(s->bars, timestamp_ms);
    }

    // Returns the most recent bar for (strike, type) at or before this timestamp.
    // Useful for unrealized P&L calculations between sparse option bars.
    // Returns nullptr if the option has never traded up to this point.
    [[nodiscard]] const fetcher::CandleRecord*
    latest_chain_bar(float strike, truedata::OptionType type) const noexcept {
        auto* s = find_series(strike, type);
        if (!s || s->bars.empty()) return nullptr;
        // last bar with timestamp_ms <= this timestamp
        auto it = std::upper_bound(s->bars.begin(), s->bars.end(), timestamp_ms,
            [](int64_t ts, const fetcher::CandleRecord& r) { return ts < r.timestamp_ms; });
        if (it == s->bars.begin()) return nullptr;
        return &*std::prev(it);
    }

private:
    const truedata::DayStore::Series*
    find_series(float strike, truedata::OptionType type) const noexcept {
        if (!chain) return nullptr;
        // DayStore contains options for ALL active expiries on trading_date.
        // Binary-search to the first (strike, type) entry, then scan forward
        // to find the one whose expiry matches trading_date (our 0DTE target).
        auto it = std::lower_bound(chain->series.begin(), chain->series.end(),
            std::pair{strike, type},
            [](const truedata::DayStore::Series& s,
               const std::pair<float, truedata::OptionType>& key) {
                if (s.meta.strike != key.first) return s.meta.strike < key.first;
                return static_cast<uint8_t>(s.meta.option_type)
                     < static_cast<uint8_t>(key.second);
            });
        while (it != chain->series.end()
               && it->meta.strike    == strike
               && it->meta.option_type == type) {
            if (it->meta.expiry == chain->trading_date) return &*it;
            ++it;
        }
        return nullptr;
    }

    static const fetcher::CandleRecord*
    find_exact(std::span<const fetcher::CandleRecord> bars, int64_t ts_ms) noexcept {
        auto it = std::lower_bound(bars.begin(), bars.end(), ts_ms,
            [](const fetcher::CandleRecord& r, int64_t ts) { return r.timestamp_ms < ts; });
        if (it == bars.end() || it->timestamp_ms != ts_ms) return nullptr;
        return &*it;
    }
};

} // namespace alpha::backtest
