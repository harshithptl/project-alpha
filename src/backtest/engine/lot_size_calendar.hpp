#pragma once
#include <chrono>
#include <cstdint>

namespace alpha::backtest {

// Full NIFTY lot size history. Source: NSE circulars.
// For 0DTE weekly options, lookup by expiry date is correct — a contract
// introduced ~1 week before expiry adopts the lot size in effect at introduction,
// which for 0DTE is effectively the same as the expiry date.
[[nodiscard]] constexpr int32_t nifty_lot_size_on(std::chrono::year_month_day d) noexcept {
    using namespace std::chrono;
    if (d < 2005y/April/1)      return 200;
    if (d < 2007y/February/23)  return 100;
    if (d < 2014y/October/31)   return 50;
    if (d < 2015y/October/30)   return 25;
    if (d < 2021y/July/1)       return 75;
    if (d < 2024y/April/26)     return 50;
    if (d < 2024y/November/20)  return 25;
    if (d < 2026y/January/1)    return 75;
    return 65;
}

} // namespace alpha::backtest
