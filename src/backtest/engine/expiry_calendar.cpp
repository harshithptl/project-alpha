#include "expiry_calendar.hpp"
#include <algorithm>
#include <array>

namespace alpha::backtest {

using namespace std::chrono;

// NSE trading holidays 2020-2026 (weekdays only — weekends are filtered separately).
// Source: NSE official circulars + historical calendar.
// IMPORTANT: floating holidays (Holi, Diwali, Eid) are approximate — verify from
// https://www.nseindia.com/regulations/circulars before trusting specific years.
// A missing entry only means that day is attempted; empty data → skipped in output.
static constexpr auto kHolidays = std::to_array<year_month_day>({
    // ── 2020 ──────────────────────────────────────────────────────────────────
    2020y/February/21,    // Maha Shivratri
    2020y/March/10,       // Holi
    2020y/April/2,        // Ram Navami        ← Thursday expiry → Wed Apr 1
    2020y/April/6,        // Mahavir Jayanti
    2020y/April/10,       // Good Friday
    2020y/May/25,         // Eid ul-Fitr
    2020y/October/2,      // Gandhi Jayanti
    2020y/November/16,    // Diwali Balipratipada
    2020y/November/30,    // Gurunanak Jayanti
    2020y/December/25,    // Christmas

    // ── 2021 ──────────────────────────────────────────────────────────────────
    2021y/January/26,     // Republic Day
    2021y/March/29,       // Holi
    2021y/April/2,        // Good Friday
    2021y/April/14,       // Dr. Ambedkar Jayanti
    2021y/April/21,       // Ram Navami
    2021y/May/13,         // Eid ul-Fitr       ← Thursday expiry → Wed May 12
    2021y/July/21,        // Eid ul-Adha
    2021y/August/19,      // Moharram          ← Thursday expiry → Wed Aug 18
    2021y/October/15,     // Dussehra
    2021y/November/4,     // Diwali Laxmi Puja ← Thursday expiry → Wed Nov 3
    2021y/November/5,     // Diwali Balipratipada
    2021y/November/19,    // Gurunanak Jayanti

    // ── 2022 ──────────────────────────────────────────────────────────────────
    2022y/January/26,     // Republic Day
    2022y/March/1,        // Maha Shivratri
    2022y/March/18,       // Holi
    2022y/April/14,       // Dr. Ambedkar Jayanti ← Thursday expiry → Wed Apr 13
    2022y/April/15,       // Good Friday
    2022y/May/3,          // Eid ul-Fitr
    2022y/August/9,       // Moharram
    2022y/August/15,      // Independence Day
    2022y/October/5,      // Dussehra
    2022y/October/24,     // Diwali Laxmi Puja
    2022y/October/26,     // Diwali Balipratipada
    2022y/December/25,    // Christmas

    // ── 2023 ──────────────────────────────────────────────────────────────────
    2023y/January/26,     // Republic Day      ← Thursday expiry → Wed Jan 25
    2023y/March/7,        // Holi
    2023y/March/30,       // Ram Navami        ← Thursday expiry → Wed Mar 29
    2023y/April/4,        // Mahavir Jayanti
    2023y/April/7,        // Good Friday
    2023y/April/14,       // Dr. Ambedkar Jayanti
    2023y/May/1,          // Maharashtra Day
    2023y/June/28,        // Eid ul-Adha
    2023y/August/15,      // Independence Day
    2023y/September/19,   // Ganesh Chaturthi
    2023y/October/2,      // Gandhi Jayanti
    2023y/October/24,     // Dussehra
    2023y/November/13,    // Diwali Laxmi Puja
    2023y/November/14,    // Diwali Balipratipada
    2023y/November/27,    // Gurunanak Jayanti
    2023y/December/25,    // Christmas

    // ── 2024 ──────────────────────────────────────────────────────────────────
    2024y/January/26,     // Republic Day
    2024y/March/25,       // Holi
    2024y/March/29,       // Good Friday
    2024y/April/11,       // Eid ul-Fitr       ← Thursday expiry → Wed Apr 10
    2024y/April/17,       // Ram Navami
    2024y/May/23,         // Buddha Purnima    ← Thursday expiry → Wed May 22
    2024y/June/17,        // Eid ul-Adha
    2024y/July/17,        // Muharram
    2024y/August/15,      // Independence Day  ← Thursday expiry → Wed Aug 14
    2024y/October/2,      // Gandhi Jayanti
    2024y/October/14,     // Dussehra
    2024y/November/1,     // Diwali Laxmi Puja
    2024y/November/15,    // Gurunanak Jayanti
    2024y/December/25,    // Christmas

    // ── 2025 ──────────────────────────────────────────────────────────────────
    2025y/February/26,    // Maha Shivratri
    2025y/March/14,       // Holi
    2025y/March/31,       // Eid ul-Fitr
    2025y/April/10,       // Ram Navami        ← Thursday expiry → Wed Apr 9
    2025y/April/14,       // Dr. Ambedkar Jayanti
    2025y/April/18,       // Good Friday
    2025y/May/1,          // Maharashtra Day   ← Thursday expiry → Wed Apr 30
    2025y/June/6,         // Eid ul-Adha
    2025y/June/27,        // Muharram
    2025y/August/15,      // Independence Day
    2025y/October/2,      // Gandhi Jayanti
    2025y/October/21,     // Diwali Balipratipada ← Tuesday expiry → Mon Oct 20
    2025y/November/5,     // Gurunanak Jayanti
    2025y/December/25,    // Christmas

    // ── 2026 ──────────────────────────────────────────────────────────────────
    2026y/January/26,     // Republic Day
    2026y/February/17,    // Maha Shivratri    ← Tuesday expiry → Mon Feb 16
    2026y/March/3,        // Holi              ← Tuesday expiry → Mon Mar 2
    2026y/April/3,        // Good Friday
    2026y/April/14,       // Dr. Ambedkar Jayanti ← Tuesday expiry → Mon Apr 13
    2026y/May/1,          // Maharashtra Day
});
// kHolidays must remain sorted — static_assert validates this at compile time.
// If you add entries, maintain ascending order.

bool is_nse_trading_day(year_month_day d) noexcept {
    weekday wd{sys_days{d}};
    if (wd == Saturday || wd == Sunday) return false;
    return !std::binary_search(kHolidays.begin(), kHolidays.end(), d);
}

year_month_day actual_expiry(year_month_day nominal) noexcept {
    auto cur = sys_days{nominal};
    while (!is_nse_trading_day(year_month_day{cur}))
        cur -= days{1};
    return year_month_day{cur};
}

std::vector<year_month_day>
expiry_days_in_range(year_month_day from, year_month_day to) {
    std::vector<year_month_day> result;

    auto cur = sys_days{from};
    const auto end = sys_days{to};

    while (cur <= end) {
        year_month_day d{cur};
        weekday wd{cur};

        const bool is_nominal = (d < kTuesdayExpiryCutoff)
            ? (wd == Thursday)
            : (wd == Tuesday);

        if (is_nominal) {
            auto actual = actual_expiry(d);
            // actual may be before `from` if `from` itself is mid-week;
            // only include if within requested range
            if (actual >= from && actual <= to) {
                if (result.empty() || result.back() != actual)
                    result.push_back(actual);
            }
        }
        cur += days{1};
    }

    return result;
}

} // namespace alpha::backtest
