#pragma once
#include "../../core/error.hpp"
#include <chrono>
#include <expected>
#include <filesystem>
#include <unordered_map>
#include <vector>

namespace alpha::backtest {

// Loads India VIX 1-min CSV data from spot_dir (prefix "VIX").
// Precomputes per-date daily open (first bar's close) and rolling 20-day 80th
// percentile of daily opens — both available at O(1) per query.
//
// "Daily open" uses the first bar of the IST session (typically 09:15).
// The rolling percentile is computed over the 20 *preceding* trading days
// (no lookahead: today's value is not included in its own percentile window).
class VixLoader {
public:
    [[nodiscard]] static std::expected<VixLoader, Error>
    load(const std::filesystem::path& spot_dir);

    // VIX value at session open on this date. Returns 0 if no data.
    [[nodiscard]] float daily_open(std::chrono::year_month_day date) const noexcept;

    // 80th percentile of the 20 preceding trading days' daily opens.
    // Returns 0 if fewer than 3 prior days available (don't filter on sparse data).
    [[nodiscard]] float pct80_20d(std::chrono::year_month_day date) const noexcept;

    // IV Rank over the 252 preceding trading days:
    //   (current_vix − min_252d) / (max_252d − min_252d) × 100  → [0, 100].
    // Returns 0 if fewer than 20 prior days available (filter is bypassed for early dates).
    [[nodiscard]] float iv_rank_252d(std::chrono::year_month_day date) const noexcept;

    [[nodiscard]] bool has_date(std::chrono::year_month_day date) const noexcept;

private:
    [[nodiscard]] static int32_t date_key(std::chrono::year_month_day d) noexcept;

    std::unordered_map<int32_t, float> daily_open_;   // date_key → open VIX
    std::unordered_map<int32_t, float> pct80_20d_;    // date_key → rolling pct
    std::unordered_map<int32_t, float> iv_rank_252d_; // date_key → IV rank 0-100
};

} // namespace alpha::backtest
