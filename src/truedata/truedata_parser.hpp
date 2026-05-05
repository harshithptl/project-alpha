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
// Timestamps are converted from IST (YYYYMMDD,HH:MM) to UTC epoch milliseconds.
// Date base is computed once from the first data row — zero per-row date math.
// Uses mmap + manual pointer scanning: no heap allocation during parse, no getline.
[[nodiscard]] std::expected<std::vector<fetcher::CandleRecord>, Error>
parse_file(const std::filesystem::path& path);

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

// Scan a NSE_OPT_1MIN_YYYYMMDD directory, filter by underlying prefix, and parse
// all matching .csv files in parallel (std::async / GCD thread pool on macOS).
// Returns a DayStore with a single arena allocation covering all parsed bars.
[[nodiscard]] std::expected<DayStore, Error>
load_day(const std::filesystem::path& day_dir, std::string_view underlying);

} // namespace alpha::truedata
