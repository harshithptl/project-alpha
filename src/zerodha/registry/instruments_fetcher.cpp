#include "instruments_fetcher.hpp"
#include <charconv>
#include <chrono>
#include <format>
#include <fstream>
#include <spdlog/spdlog.h>

namespace alpha::registry {

// ── CSV helpers ───────────────────────────────────────────────────────────────

namespace {

std::string_view next_field(std::string_view line, size_t& pos) {
    const size_t start = pos;
    const size_t comma = line.find(',', start);
    if (comma == std::string_view::npos) {
        pos = std::string_view::npos;
        return line.substr(start);
    }
    pos = comma + 1;
    return line.substr(start, comma - start);
}

template<typename T>
T parse_num(std::string_view s, T fallback = T{}) noexcept {
    if (s.empty()) return fallback;
    T v{};
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    return (ec == std::errc{}) ? v : fallback;
}

float parse_float(std::string_view s) noexcept {
    if (s.empty()) return 0.f;
    float v{};
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    return (ec == std::errc{}) ? v : 0.f;
}

} // namespace

// ── InstrumentsFetcher ────────────────────────────────────────────────────────

std::expected<InstrumentsFetcher::FetchResult, Error>
InstrumentsFetcher::fetch(std::string_view exchange) {
    std::string url{kBaseUrl};
    if (!exchange.empty()) { url += '/'; url += exchange; }

    auto resp = authorized_get(url);
    if (!resp) return std::unexpected(resp.error());

    spdlog::info("Instruments CSV: {} bytes (exchange={})",
                 resp->body.size(), exchange.empty() ? "all" : exchange);

    auto records = parse_csv(resp->body);
    if (!records) return std::unexpected(records.error());

    spdlog::info("Parsed {} instrument records", records->size());

    return FetchResult{
        .records = std::move(*records),
        .raw_csv = std::move(resp->body)
    };
}

std::expected<InstrumentsFetcher::FetchResult, Error>
InstrumentsFetcher::fetch_and_archive(std::string_view             exchange,
                                       const std::filesystem::path& archive_root) {
    auto result = fetch(exchange);
    if (!result) return result;

    const auto today = std::chrono::year_month_day{
        std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now())};
    const std::string filename = std::format("{:04}{:02}{:02}.csv",
        static_cast<int>(today.year()),
        static_cast<unsigned>(today.month()),
        static_cast<unsigned>(today.day()));

    const auto dir  = archive_root / std::string(exchange);
    const auto path = dir / filename;

    std::filesystem::create_directories(dir);
    std::ofstream f(path, std::ios::trunc);
    if (!f) {
        spdlog::warn("Could not archive instruments CSV to {}", path.string());
    } else {
        f << result->raw_csv;
        spdlog::info("Archived instruments CSV → {}", path.string());
    }

    return result;
}

// ── CSV parsing ───────────────────────────────────────────────────────────────

bool InstrumentsFetcher::parse_row(std::string_view line, InstrumentRecord& r) {
    size_t pos = 0;

    const auto f0  = next_field(line, pos); // instrument_token
    const auto f1  = next_field(line, pos); // exchange_token
    const auto f2  = next_field(line, pos); // tradingsymbol
    const auto f3  = next_field(line, pos); // name
    const auto f4  = next_field(line, pos); // last_price
    const auto f5  = next_field(line, pos); // expiry
    const auto f6  = next_field(line, pos); // strike
    const auto f7  = next_field(line, pos); // tick_size
    const auto f8  = next_field(line, pos); // lot_size
    const auto f9  = next_field(line, pos); // instrument_type
    const auto f10 = next_field(line, pos); // segment
    const auto f11 = next_field(line, pos); // exchange

    if (f2.empty() || f9.empty()) return false;

    r.instrument_token = parse_num<int32_t>(f0);
    r.exchange_token   = parse_num<int32_t>(f1);
    r.tradingsymbol    = std::string(f2);
    r.name             = std::string(f3);
    r.last_price       = parse_float(f4);
    r.expiry           = std::string(f5);
    r.strike           = parse_float(f6);
    r.tick_size        = parse_float(f7);
    r.lot_size         = parse_num<int32_t>(f8);
    r.instrument_type  = std::string(f9);
    r.segment          = std::string(f10);
    r.exchange         = std::string(f11);

    if (!r.exchange.empty() && r.exchange.back() == '\r')
        r.exchange.pop_back();

    return true;
}

std::expected<std::vector<InstrumentRecord>, Error>
InstrumentsFetcher::parse_csv(std::string_view csv) {
    std::vector<InstrumentRecord> records;
    records.reserve(50'000);

    size_t line_start = 0;
    bool   first_line = true;

    while (line_start < csv.size()) {
        const size_t line_end = csv.find('\n', line_start);
        const bool   is_last  = (line_end == std::string_view::npos);
        const auto   line     = csv.substr(line_start,
                                            is_last ? std::string_view::npos
                                                    : line_end - line_start);
        line_start = is_last ? csv.size() : line_end + 1;

        if (line.empty()) continue;

        if (first_line) { first_line = false; continue; }

        InstrumentRecord rec;
        if (parse_row(line, rec))
            records.push_back(std::move(rec));
    }

    return records;
}

} // namespace alpha::registry
