#pragma once
#include "../../core/candle_record.hpp"
#include "../../core/error.hpp"
#include <chrono>
#include <expected>
#include <filesystem>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace alpha::backtest {

// Loads all NIFTY_*.csv files from spot_dir into memory, grouped by IST date.
// The full dataset (~2.7 MB for 6 years) is loaded once at construction.
class SpotLoader {
public:
    [[nodiscard]] static std::expected<SpotLoader, Error>
    load(const std::filesystem::path& spot_dir, std::string_view prefix = "NIFTY");

    // Returns bars for this IST date sorted by timestamp_ms. Empty span if no data.
    [[nodiscard]] std::span<const fetcher::CandleRecord>
    bars_for(std::chrono::year_month_day date) const noexcept;

    [[nodiscard]] bool has_date(std::chrono::year_month_day date) const noexcept;

    // Close of the most recent trading day strictly before `date`.
    // Returns 0.0f if no prior data found within 10 calendar days.
    [[nodiscard]] float prev_close_before(std::chrono::year_month_day date) const noexcept;

private:
    // key = days since 1970-01-01 for O(1) lookup
    std::unordered_map<int32_t, std::vector<fetcher::CandleRecord>> by_date_;

    [[nodiscard]] static int32_t date_key(std::chrono::year_month_day d) noexcept;
};

} // namespace alpha::backtest
