#include "truedata_parser.hpp"
#include "../utils/timezone.hpp"

#include <algorithm>
#include <charconv>
#include <fcntl.h>
#include <future>
#include <optional>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace alpha::truedata {

using namespace std::chrono;
using alpha::fetcher::CandleRecord;

// ─── internal helpers ─────────────────────────────────────────────────────────

static constexpr int parse_int_n(const char* p, int n) noexcept {
    int v = 0;
    for (int i = 0; i < n; ++i) v = v * 10 + (p[i] - '0');
    return v;
}

// "YYMMDD" (6 chars) → year_month_day, treating YY as 20YY.
static year_month_day yymmdd_to_ymd(const char* p) noexcept {
    return year{2000 + parse_int_n(p, 2)}
         / month{static_cast<unsigned>(parse_int_n(p + 2, 2))}
         / day{static_cast<unsigned>(parse_int_n(p + 4, 2))};
}

// "YYYYMMDD" (8 chars) → UTC milliseconds at IST midnight of that calendar date.
// Called once per file, not once per row.
static int64_t yyyymmdd_base_ms(const char* p) noexcept {
    auto ymd = year{parse_int_n(p, 4)}
             / month{static_cast<unsigned>(parse_int_n(p + 4, 2))}
             / day{static_cast<unsigned>(parse_int_n(p + 6, 2))};
    auto ist_midnight_utc = sys_seconds{sys_days{ymd}} - tz::kISTOffset;
    return duration_cast<milliseconds>(ist_midnight_utc.time_since_epoch()).count();
}

// ─── parse_filename ───────────────────────────────────────────────────────────

std::expected<InstrumentMeta, Error> parse_filename(std::string_view stem) {
    // Layout: {underlying}{YYMMDD}{strike}{CE|PE}
    // underlying = leading alpha chars; YYMMDD = 6 digits; strike = digits; type = 2 chars
    const char* p   = stem.data();
    const char* end = p + stem.size();

    // Find where alphabetic prefix ends
    const char* dig = p;
    while (dig < end && !std::isdigit(static_cast<unsigned char>(*dig))) ++dig;

    // Need underlying + 6 (YYMMDD) + ≥1 (strike) + 2 (type)
    if (dig == p || (end - dig) < 9)
        return std::unexpected(Error::parse("bad truedata filename: " + std::string(stem)));

    // Option type = last 2 chars
    const char* type_p = end - 2;
    OptionType opt_type;
    if      (type_p[0] == 'C' && type_p[1] == 'E') opt_type = OptionType::CE;
    else if (type_p[0] == 'P' && type_p[1] == 'E') opt_type = OptionType::PE;
    else return std::unexpected(Error::parse("unknown option type in: " + std::string(stem)));

    // Strike = digits between YYMMDD and type
    const char* strike_p = dig + 6;
    float strike = 0.f;
    auto [ptr, ec] = std::from_chars(strike_p, type_p, strike);
    if (ec != std::errc{} || ptr != type_p)
        return std::unexpected(Error::parse("bad strike in: " + std::string(stem)));

    return InstrumentMeta{
        .underlying  = std::string(p, dig),
        .expiry      = yymmdd_to_ymd(dig),
        .strike      = strike,
        .option_type = opt_type,
    };
}

// ─── parse_file ───────────────────────────────────────────────────────────────

std::expected<std::vector<CandleRecord>, Error>
parse_file(const std::filesystem::path& path, int target_yyyymmdd) {
    int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return std::unexpected(Error{Error::Code::io_file_not_found, path.string()});

    struct stat st{};
    if (::fstat(fd, &st) < 0 || st.st_size == 0) {
        ::close(fd);
        return std::vector<CandleRecord>{};
    }

    const auto  sz   = static_cast<size_t>(st.st_size);
    const char* data = static_cast<const char*>(
        ::mmap(nullptr, sz, PROT_READ, MAP_PRIVATE, fd, 0));
    ::close(fd);  // fd can be closed immediately after mmap
    if (data == MAP_FAILED)
        return std::unexpected(Error::io("mmap failed: " + path.string()));

    // Hint sequential access so the kernel prefetches pages ahead of the scan.
    ::madvise(const_cast<char*>(data), sz, MADV_SEQUENTIAL);

    std::vector<CandleRecord> records;
    records.reserve(375);  // 09:15–15:29 IST = 375 bars max; avoids any reallocation

    const char* p   = data;
    const char* eof = data + sz;

    // Each file spans multiple trading days — cache the last parsed date so we
    // only recompute the UTC base when the date field actually changes.
    int     last_yyyymmdd = 0;
    int64_t date_base_ms  = 0;

    while (p < eof) {
        // Skip blank lines and line endings between rows
        while (p < eof && (*p == '\r' || *p == '\n')) ++p;
        if (p + 15 > eof) break;  // shortest valid line: "YYYYMMDD,HH:MM," = 15 chars

        // Parse YYYYMMDD from the row (8 chars + comma = 9 total).
        const int row_date = parse_int_n(p, 8);

        // If filtering by a target date, skip non-matching rows cheaply.
        if (target_yyyymmdd != 0 && row_date != target_yyyymmdd) {
            while (p < eof && *p != '\n') ++p;
            continue;
        }

        // Recompute the UTC base only when the date changes (most rows: cache hit).
        if (row_date != last_yyyymmdd) {
            date_base_ms  = yyyymmdd_base_ms(p);
            last_yyyymmdd = row_date;
        }
        p += 9;  // skip "YYYYMMDD,"

        // Parse HH:MM — 5 chars + trailing comma = 6
        if (p + 6 > eof) break;
        const int64_t hh = parse_int_n(p, 2);
        const int64_t mm = parse_int_n(p + 3, 2);
        p += 6;  // skip "HH:MM,"

        // Shift pre-computed IST midnight baseline by wall-clock hours+minutes.
        const int64_t ts_ms = date_base_ms + hh * 3'600'000LL + mm * 60'000LL;

        // Parse open,high,low,close (float) then volume,oi (int32).
        // from_chars: no locale, no allocation, branch-predictor-friendly hot path.
        CandleRecord r{.timestamp_ms = ts_ms, .open = 0, .high = 0, .low = 0, .close = 0, .volume = 0, .oi = 0};
        bool ok = true;

        auto parse_f = [&](float& out) noexcept {
            if (!ok) return;
            auto [ep, ec] = std::from_chars(p, eof, out);
            if (ec != std::errc{}) { ok = false; return; }
            p = ep;
            if (p < eof && *p == ',') ++p;
        };
        auto parse_i = [&](int32_t& out) noexcept {
            if (!ok) return;
            auto [ep, ec] = std::from_chars(p, eof, out);
            if (ec != std::errc{}) { ok = false; return; }
            p = ep;
            if (p < eof && *p == ',') ++p;
        };

        parse_f(r.open);   parse_f(r.high);
        parse_f(r.low);    parse_f(r.close);
        parse_i(r.volume); parse_i(r.oi);

        if (ok) records.push_back(r);

        // Advance past anything remaining on this line (handles trailing fields / CRLF)
        while (p < eof && *p != '\n') ++p;
    }

    ::munmap(const_cast<char*>(data), sz);
    return records;
}

// ─── file index ───────────────────────────────────────────────────────────────

FileIndex build_file_index(const std::filesystem::path& truedata_dir,
                           std::string_view             underlying) {
    FileIndex index;
    const std::string prefix{underlying};
    for (const auto& entry : std::filesystem::directory_iterator(truedata_dir)) {
        if (!entry.is_regular_file()) continue;
        const auto& fpath = entry.path();
        if (fpath.extension() != ".csv") continue;
        const auto stem = fpath.stem().string();
        if (!stem.starts_with(prefix)) continue;

        // Expiry YYMMDD starts right after the underlying prefix (e.g. after "NIFTY").
        if (stem.size() < prefix.size() + 6) continue;
        const char* yy = stem.data() + prefix.size();
        const int expiry_yyyymmdd = (2000 + parse_int_n(yy, 2)) * 10000
                                  + parse_int_n(yy + 2, 2) * 100
                                  + parse_int_n(yy + 4, 2);
        index.files.push_back({expiry_yyyymmdd, fpath});
    }
    return index;
}

// ─── load_day ─────────────────────────────────────────────────────────────────

std::expected<DayStore, Error>
load_day(const std::filesystem::path&               truedata_dir,
         std::string_view                           underlying,
         std::chrono::year_month_day                trading_date,
         std::optional<std::chrono::year_month_day> expiry_filter) {
    return load_day(build_file_index(truedata_dir, underlying), trading_date, expiry_filter);
}

std::expected<DayStore, Error>
load_day(const FileIndex&                           index,
         std::chrono::year_month_day                trading_date,
         std::optional<std::chrono::year_month_day> expiry_filter) {
    // Target date as integer for fast filename comparison and row filtering.
    const int target_yyyymmdd =
          static_cast<int>(trading_date.year())       * 10000
        + static_cast<unsigned>(trading_date.month()) * 100
        + static_cast<unsigned>(trading_date.day());

    const int expiry_filter_yyyymmdd = expiry_filter
        ? static_cast<int>(expiry_filter->year())       * 10000
          + static_cast<unsigned>(expiry_filter->month()) * 100
          + static_cast<unsigned>(expiry_filter->day())
        : 0;

    // Only keep files whose expiry >= trading_date —
    // files whose contract expired before the target date have no bars for it.
    std::vector<std::filesystem::path> files;
    for (const auto& f : index.files) {
        if (f.expiry_yyyymmdd < target_yyyymmdd) continue;
        if (expiry_filter_yyyymmdd != 0 && f.expiry_yyyymmdd != expiry_filter_yyyymmdd) continue;
        files.push_back(f.path);
    }

    DayStore store;
    store.trading_date = trading_date;
    if (files.empty()) return store;

    // Launch all parses in parallel. With libc++ (Homebrew LLVM and Apple Clang),
    // std::async(std::launch::async) starts a new thread for every call; it does not
    // use a thread pool. A 0DTE day is ~200 files, so ~200 short-lived threads per
    // day. A fixed pool of worker threads would avoid that creation cost.
    struct Parsed {
        InstrumentMeta         meta;
        std::vector<CandleRecord> bars;
    };

    std::vector<std::future<std::optional<Parsed>>> futures;
    futures.reserve(files.size());

    for (const auto& fpath : files) {
        futures.push_back(std::async(std::launch::async,
                [fpath, target_yyyymmdd]() -> std::optional<Parsed> {
            auto meta_r = parse_filename(fpath.stem().string());
            if (!meta_r) return std::nullopt;
            auto bars_r = parse_file(fpath, target_yyyymmdd);
            if (!bars_r || bars_r->empty()) return std::nullopt;
            return Parsed{std::move(*meta_r), std::move(*bars_r)};
        }));
    }

    // Collect — futures are already running; this just joins them in order.
    std::vector<Parsed> results;
    results.reserve(files.size());
    for (auto& fut : futures) {
        if (auto r = fut.get()) results.push_back(std::move(*r));
    }

    // Sort: strike ascending, CE (0) before PE (1) at each strike.
    // This layout lets the backtesting engine binary-search to any strike in O(log N).
    std::sort(results.begin(), results.end(), [](const Parsed& a, const Parsed& b) {
        if (a.meta.strike != b.meta.strike) return a.meta.strike < b.meta.strike;
        return a.meta.option_type < b.meta.option_type;
    });

    // Build flat arena: one reserve + N inserts, no reallocation.
    // Spans are set after the arena is fully populated so data pointer is stable.
    size_t total_bars = 0;
    for (const auto& r : results) total_bars += r.bars.size();

    store.arena.reserve(total_bars);
    store.series.reserve(results.size());

    // Track (offset, count) per series; set spans after all inserts.
    std::vector<std::pair<size_t, size_t>> offsets;
    offsets.reserve(results.size());

    for (auto& r : results) {
        const size_t start = store.arena.size();
        store.arena.insert(store.arena.end(), r.bars.begin(), r.bars.end());
        offsets.emplace_back(start, r.bars.size());
        store.series.push_back({std::move(r.meta), {}});
    }

    // arena.data() is now stable (no further inserts). Wire up all spans.
    const CandleRecord* base = store.arena.data();
    for (size_t i = 0; i < store.series.size(); ++i) {
        auto [off, cnt] = offsets[i];
        store.series[i].bars = std::span{base + off, cnt};
    }

    return store;
}

} // namespace alpha::truedata
