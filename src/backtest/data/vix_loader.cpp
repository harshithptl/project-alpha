#include "vix_loader.hpp"
#include "../../utils/timezone.hpp"
#include <algorithm>
#include <charconv>
#include <limits>
#include <chrono>
#include <fstream>
#include <spdlog/spdlog.h>
#include <string>
#include <vector>

namespace alpha::backtest {

using namespace std::chrono;

int32_t VixLoader::date_key(year_month_day d) noexcept {
    return static_cast<int32_t>(
        (sys_days{d} - sys_days{1970y/January/1}).count());
}

std::expected<VixLoader, Error>
VixLoader::load(const std::filesystem::path& spot_dir) {
    if (!std::filesystem::exists(spot_dir))
        return std::unexpected(Error::parse(
            "spot_dir does not exist: " + spot_dir.string()));

    // Collect (date_key → first-bar close) by scanning VIX_*.csv files.
    // "First bar" is the earliest timestamp_ms on that IST calendar date.
    VixLoader loader;
    std::unordered_map<int32_t, float> first_bar_seen;  // date_key → earliest ts seen
    std::unordered_map<int32_t, int64_t> earliest_ts;

    size_t files_loaded = 0;
    size_t bars_total   = 0;

    for (const auto& entry : std::filesystem::directory_iterator(spot_dir)) {
        const auto& path = entry.path();
        if (path.extension() != ".csv") continue;
        const std::string stem = path.stem().string();
        if (!stem.starts_with("VIX")) continue;

        std::ifstream f(path);
        if (!f) { spdlog::warn("VixLoader: cannot open {}", path.string()); continue; }

        std::string line;
        bool first_line = true;
        while (std::getline(f, line)) {
            if (first_line) { first_line = false; continue; }  // skip header
            if (line.empty()) continue;

            // CSV: timestamp_ms,open,high,low,close,volume
            const char* p = line.data();
            const char* end = p + line.size();

            int64_t ts_ms = 0;
            auto [p2, ec2] = std::from_chars(p, end, ts_ms);
            if (ec2 != std::errc{} || p2 >= end || *p2 != ',') continue;
            p = p2 + 1;  // skip ','

            // skip open, high, low — we want close (4th value)
            for (int i = 0; i < 3; ++i) {
                while (p < end && *p != ',') ++p;
                if (p >= end) break;
                ++p;  // skip ','
            }
            if (p >= end) continue;

            float close_val = 0.0f;
            auto [p3, ec3] = std::from_chars(p, end, close_val);
            if (ec3 != std::errc{}) continue;

            // Convert UTC timestamp to IST date
            auto utc_tp  = sys_seconds{seconds{ts_ms / 1000}};
            auto ist_tp  = utc_tp + tz::kISTOffset;
            auto ist_date = year_month_day{floor<days>(ist_tp)};
            const int32_t dk = date_key(ist_date);

            auto it = earliest_ts.find(dk);
            if (it == earliest_ts.end() || ts_ms < it->second) {
                earliest_ts[dk]      = ts_ms;
                loader.daily_open_[dk] = close_val;
            }
            ++bars_total;
        }
        ++files_loaded;
    }

    if (files_loaded == 0) {
        spdlog::warn("VixLoader: no VIX_*.csv files found in {}", spot_dir.string());
        return loader;
    }

    // Build sorted list of all date_keys to compute rolling percentile.
    std::vector<int32_t> sorted_keys;
    sorted_keys.reserve(loader.daily_open_.size());
    for (const auto& [dk, _] : loader.daily_open_) sorted_keys.push_back(dk);
    std::sort(sorted_keys.begin(), sorted_keys.end());

    // For each date at index i, use previous min(20, i) days as the window.
    // Require at least 3 prior days before applying any percentile filter.
    for (size_t i = 0; i < sorted_keys.size(); ++i) {
        const size_t window_start = i >= 20 ? i - 20 : 0;
        const size_t window_size  = i - window_start;

        if (window_size < 3) {
            loader.pct80_20d_[sorted_keys[i]] = 0.0f;  // 0 = not enough history
            continue;
        }

        std::vector<float> window;
        window.reserve(window_size);
        for (size_t j = window_start; j < i; ++j)
            window.push_back(loader.daily_open_.at(sorted_keys[j]));

        std::sort(window.begin(), window.end());
        // 80th percentile: index = floor(0.8 * (N-1)), simple nearest-rank method
        const size_t idx = static_cast<size_t>(0.8f * static_cast<float>(window.size() - 1));
        loader.pct80_20d_[sorted_keys[i]] = window[idx];
    }

    // Build iv_rank_252d: (current − min_252d) / (max_252d − min_252d) × 100.
    // Window is strictly the preceding min(252, i) trading days — no lookahead.
    for (size_t i = 0; i < sorted_keys.size(); ++i) {
        const size_t window_start = i >= 252 ? i - 252 : 0;
        const size_t window_size  = i - window_start;

        if (window_size < 20) {
            loader.iv_rank_252d_[sorted_keys[i]] = 0.0f;
            continue;
        }

        float min_v = std::numeric_limits<float>::max();
        float max_v = std::numeric_limits<float>::lowest();
        for (size_t j = window_start; j < i; ++j) {
            const float v = loader.daily_open_.at(sorted_keys[j]);
            if (v < min_v) min_v = v;
            if (v > max_v) max_v = v;
        }

        const float cur = loader.daily_open_.at(sorted_keys[i]);
        loader.iv_rank_252d_[sorted_keys[i]] = (max_v > min_v)
            ? std::clamp((cur - min_v) / (max_v - min_v) * 100.0f, 0.0f, 100.0f)
            : 50.0f;
    }

    spdlog::info("VixLoader: {} files, {} bars across {} trading days",
                 files_loaded, bars_total, loader.daily_open_.size());
    return loader;
}

float VixLoader::daily_open(year_month_day date) const noexcept {
    auto it = daily_open_.find(date_key(date));
    return it != daily_open_.end() ? it->second : 0.0f;
}

float VixLoader::pct80_20d(year_month_day date) const noexcept {
    auto it = pct80_20d_.find(date_key(date));
    return it != pct80_20d_.end() ? it->second : 0.0f;
}

float VixLoader::iv_rank_252d(year_month_day date) const noexcept {
    auto it = iv_rank_252d_.find(date_key(date));
    return it != iv_rank_252d_.end() ? it->second : 0.0f;
}

bool VixLoader::has_date(year_month_day date) const noexcept {
    return daily_open_.contains(date_key(date));
}

} // namespace alpha::backtest
