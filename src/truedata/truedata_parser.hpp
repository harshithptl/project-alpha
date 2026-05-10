#pragma once
#include "instrument_meta.hpp"
#include "../core/candle_record.hpp"
#include "../core/error.hpp"
#include <expected>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace alpha::truedata {

// Parse a TrueData filename stem (e.g. "NIFTY22112417350CE") into structured metadata.
// Pure string operation — no I/O.
[[nodiscard]] std::expected<InstrumentMeta, Error>
parse_filename(std::string_view stem);

// Parse one TrueData CSV file into a vector of CandleRecords.
// Each row's YYYYMMDD is parsed individually — files span multiple trading days.
// If target_yyyymmdd != 0, only rows matching that date are returned.
// Timestamps are converted from IST (YYYYMMDD,HH:MM) to UTC epoch milliseconds.
// Uses mmap + manual pointer scanning: no heap allocation during parse, no getline.
[[nodiscard]] std::expected<std::vector<fetcher::CandleRecord>, Error>
parse_file(const std::filesystem::path& path, int target_yyyymmdd = 0);

// Flat store for one trading day — single contiguous allocation for all bars.
// std::span into arena remains valid across moves (vector move preserves data pointer).
struct DayStore {
    std::chrono::year_month_day        trading_date;
    std::vector<fetcher::CandleRecord> arena;   // all bars, all instruments, contiguous

    struct Series {
        InstrumentMeta                         meta;
        std::span<const fetcher::CandleRecord> bars;  // view into arena — zero-copy
    };
    std::vector<Series> series;  // sorted: strike ASC, CE(0) before PE(1)
};

// Scan the flat trueData directory, filter files by underlying prefix and
// expiry >= trading_date, then parse all matching files in parallel
// (std::async / GCD thread pool on macOS), extracting only bars for trading_date.
// Returns a DayStore with a single arena allocation covering all parsed bars.
//
// expiry_filter: when set, only load files whose contract expiry == expiry_filter.
// For 0DTE backtesting pass trading_date — reduces files scanned from ~60K to ~200.
[[nodiscard]] std::expected<DayStore, Error>
load_day(const std::filesystem::path&              truedata_dir,
         std::string_view                          underlying,
         std::chrono::year_month_day               trading_date,
         std::optional<std::chrono::year_month_day> expiry_filter = std::nullopt);

} // namespace alpha::truedata
