#pragma once
#include <chrono>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>

namespace alpha::tz {

// IST is UTC+5:30 — fixed offset, no DST, no IANA database required.
inline constexpr auto kISTOffset = std::chrono::hours{5} + std::chrono::minutes{30};

// Parse Kite API candle timestamp "2017-12-15T09:15:00+0530" → UTC epoch milliseconds.
// Format is always exactly 24 chars: YYYY-MM-DDTHH:MM:SS+HHMM (no colon in offset).
[[nodiscard]] inline int64_t parse_kite_timestamp(std::string_view ts) {
    using namespace std::chrono;

    if (ts.size() < 24)
        throw std::runtime_error("Malformed Kite timestamp: " + std::string(ts));

    auto to_int = [](std::string_view s) noexcept {
        int v = 0;
        for (char c : s) v = v * 10 + (c - '0');
        return v;
    };

    const int y   = to_int(ts.substr(0,  4));
    const int mo  = to_int(ts.substr(5,  2));
    const int d   = to_int(ts.substr(8,  2));
    const int h   = to_int(ts.substr(11, 2));
    const int mi  = to_int(ts.substr(14, 2));
    const int s   = to_int(ts.substr(17, 2));
    const int sign     = (ts[19] == '-') ? -1 : +1;
    const int off_h    = to_int(ts.substr(20, 2));
    const int off_m    = to_int(ts.substr(22, 2));
    const int offset_s = sign * (off_h * 3600 + off_m * 60);

    auto ymd = year{y} / month{static_cast<unsigned>(mo)} / day{static_cast<unsigned>(d)};
    sys_seconds local_tp{sys_days{ymd} + hours{h} + minutes{mi} + seconds{s}};
    sys_seconds utc_tp = local_tp - seconds{offset_s};

    return duration_cast<milliseconds>(utc_tp.time_since_epoch()).count();
}

// Convert UTC time_point → Kite API date parameter "YYYY-MM-DD HH:MM:SS" (IST).
// Shifts by +5:30 and formats as-if UTC to produce the IST wall-clock string.
[[nodiscard]] inline std::string to_kite_date_str(
    std::chrono::system_clock::time_point utc_tp)
{
    using namespace std::chrono;
    auto ist_as_sys = floor<seconds>(utc_tp) + kISTOffset;
    return std::format("{:%Y-%m-%d %H:%M:%S}", ist_as_sys);
}

// Parse Kite login_time "YYYY-MM-DD HH:MM:SS" (IST) and return the session expiry,
// which is 06:00:00 IST on the following calendar day (regulatory requirement).
[[nodiscard]] inline std::chrono::system_clock::time_point
parse_login_expiry(std::string_view login_time_ist) {
    using namespace std::chrono;

    if (login_time_ist.size() < 19)
        throw std::runtime_error("Failed to parse login_time: " + std::string(login_time_ist));

    auto to_int = [&](int start, int len) noexcept {
        int v = 0;
        for (int i = start; i < start + len; ++i)
            v = v * 10 + (login_time_ist[i] - '0');
        return v;
    };

    const int y = to_int(0, 4), mo = to_int(5, 2), d  = to_int(8,  2);
    const int h = to_int(11, 2), mi = to_int(14, 2), s = to_int(17, 2);

    auto ymd = year{y} / month{static_cast<unsigned>(mo)} / day{static_cast<unsigned>(d)};
    // Treat the IST wall-clock string as if it were UTC to do day arithmetic on the IST calendar date
    sys_seconds ist_naive{sys_days{ymd} + hours{h} + minutes{mi} + seconds{s}};

    // Next IST calendar day at 06:00, then subtract offset to get UTC
    auto next_0600_ist = floor<days>(ist_naive) + days{1} + hours{6};
    return next_0600_ist - kISTOffset;
}

// Market session open/close as UTC milliseconds for a given IST calendar date.
struct SessionBounds {
    int64_t open_utc_ms;   // 09:15 IST
    int64_t close_utc_ms;  // 15:30 IST
};

[[nodiscard]] inline SessionBounds session_bounds(std::chrono::year_month_day ymd) {
    using namespace std::chrono;
    // IST midnight of this calendar day expressed in UTC
    auto ist_midnight_utc = sys_seconds{sys_days{ymd}} - kISTOffset;
    return {
        .open_utc_ms  = duration_cast<milliseconds>(
            (ist_midnight_utc + hours{9}  + minutes{15}).time_since_epoch()).count(),
        .close_utc_ms = duration_cast<milliseconds>(
            (ist_midnight_utc + hours{15} + minutes{30}).time_since_epoch()).count()
    };
}

} // namespace alpha::tz
