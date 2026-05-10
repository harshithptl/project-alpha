#pragma once
#include <chrono>
#include <vector>

namespace alpha::backtest {

// NIFTY weekly expiry day-of-week rule:
//   Thursday  before Sep 1, 2025
//   Tuesday   from   Sep 1, 2025
inline constexpr std::chrono::year_month_day kTuesdayExpiryCutoff{
    std::chrono::year{2025}/std::chrono::September/std::chrono::day{1}};

// True if d is a non-weekend, non-NSE-holiday trading day.
// Holiday list in expiry_calendar.cpp is best-effort from NSE circulars 2020-2026.
// A missing holiday entry causes load_day() to return empty data → skipped gracefully.
[[nodiscard]] bool is_nse_trading_day(std::chrono::year_month_day d) noexcept;

// If d is a trading day, returns d unchanged.
// Otherwise walks backward one day at a time until a trading day is found.
// Used to resolve holiday-adjusted expiries: NSE moves expiry to the preceding trading day.
[[nodiscard]] std::chrono::year_month_day
actual_expiry(std::chrono::year_month_day nominal) noexcept;

// Returns all actual 0DTE expiry dates in [from, to] inclusive, in ascending order.
// Generates nominal Thursday (pre-cutoff) / Tuesday (post-cutoff) expiries and
// applies holiday roll-back on each. Deduplicates if roll-back lands on same day.
[[nodiscard]] std::vector<std::chrono::year_month_day>
expiry_days_in_range(std::chrono::year_month_day from,
                     std::chrono::year_month_day to);

} // namespace alpha::backtest
