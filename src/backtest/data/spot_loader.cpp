#include "spot_loader.hpp"
#include "../../utils/timezone.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <fstream>
#include <spdlog/spdlog.h>
#include <string>

namespace alpha::backtest {

using namespace std::chrono;

int32_t SpotLoader::date_key(year_month_day d) noexcept {
    return static_cast<int32_t>(
        (sys_days{d} - sys_days{1970y/January/1}).count());
}

// Parse one CSV line: timestamp_ms,open,high,low,close,volume
static bool parse_spot_row(std::string_view line, fetcher::CandleRecord& r) {
    auto next = [&](size_t& pos) -> std::string_view {
        const size_t start = pos;
        const size_t comma = line.find(',', start);
        if (comma == std::string_view::npos) { pos = line.size(); return line.substr(start); }
        pos = comma + 1;
        return line.substr(start, comma - start);
    };

    auto parse_i64 = [](std::string_view s, int64_t& v) {
        return std::from_chars(s.data(), s.data() + s.size(), v).ec == std::errc{};
    };
    auto parse_f32 = [](std::string_view s, float& v) {
        return std::from_chars(s.data(), s.data() + s.size(), v).ec == std::errc{};
    };
    auto parse_i32 = [](std::string_view s, int32_t& v) {
        return std::from_chars(s.data(), s.data() + s.size(), v).ec == std::errc{};
    };

    size_t pos = 0;
    if (!parse_i64(next(pos), r.timestamp_ms)) return false;
    if (!parse_f32(next(pos), r.open))         return false;
    if (!parse_f32(next(pos), r.high))         return false;
    if (!parse_f32(next(pos), r.low))          return false;
    if (!parse_f32(next(pos), r.close))        return false;
    auto vol_sv = next(pos);
    if (vol_sv.ends_with('\r')) vol_sv.remove_suffix(1);
    parse_i32(vol_sv, r.volume);
    r.oi = 0;
    return true;
}

std::expected<SpotLoader, Error>
SpotLoader::load(const std::filesystem::path& spot_dir, std::string_view prefix) {
    if (!std::filesystem::exists(spot_dir))
        return std::unexpected(Error::parse(
            "spot_dir does not exist: " + spot_dir.string()));

    SpotLoader loader;
    size_t files_loaded = 0;
    size_t bars_total   = 0;

    for (const auto& entry : std::filesystem::directory_iterator(spot_dir)) {
        const auto& path = entry.path();
        if (path.extension() != ".csv") continue;
        const std::string stem = path.stem().string();
        if (!stem.starts_with(prefix)) continue;

        std::ifstream f(path);
        if (!f) { spdlog::warn("SpotLoader: cannot open {}", path.string()); continue; }

        std::string line;
        bool first = true;
        while (std::getline(f, line)) {
            if (first) { first = false; continue; }  // skip header
            if (line.empty()) continue;

            fetcher::CandleRecord r{};
            if (!parse_spot_row(line, r)) continue;

            // Convert UTC timestamp to IST date for grouping
            auto utc_tp = sys_seconds{seconds{r.timestamp_ms / 1000}};
            auto ist_tp = utc_tp + tz::kISTOffset;
            auto ist_date = year_month_day{floor<days>(ist_tp)};

            loader.by_date_[date_key(ist_date)].push_back(r);
            ++bars_total;
        }
        ++files_loaded;
    }

    // Sort each day's bars by timestamp
    for (auto& [key, bars] : loader.by_date_)
        std::sort(bars.begin(), bars.end(),
            [](const fetcher::CandleRecord& a, const fetcher::CandleRecord& b) {
                return a.timestamp_ms < b.timestamp_ms;
            });

    spdlog::info("SpotLoader: {} files, {} bars across {} trading days",
                 files_loaded, bars_total, loader.by_date_.size());
    return loader;
}

std::span<const fetcher::CandleRecord>
SpotLoader::bars_for(year_month_day date) const noexcept {
    auto it = by_date_.find(date_key(date));
    if (it == by_date_.end()) return {};
    return it->second;
}

bool SpotLoader::has_date(year_month_day date) const noexcept {
    return by_date_.contains(date_key(date));
}

float SpotLoader::prev_close_before(year_month_day date) const noexcept {
    auto d = sys_days{date};
    for (int i = 0; i < 10; ++i) {
        d -= days{1};
        auto bars = bars_for(year_month_day{d});
        if (!bars.empty()) return bars.back().close;
    }
    return 0.0f;
}

} // namespace alpha::backtest
