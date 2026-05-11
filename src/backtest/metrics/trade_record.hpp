#pragma once
#include "../position/trade.hpp"
#include <chrono>
#include <cstdint>

namespace alpha::backtest {

// Immutable snapshot written when a trade closes. Used for metrics + CSV output.
struct TradeRecord {
    std::chrono::year_month_day expiry;
    float                       atm_strike;
    int32_t                     wing_width;
    int32_t                     lot_size;
    int64_t                     entry_ts_ms;
    int64_t                     exit_ts_ms;
    ExitReason                  exit_reason;
    float                       gross_pnl;
    float                       taxes;
    float                       net_pnl;
    float                       max_adverse_excursion;  // worst intraday drawdown on this trade
    float                       max_premium_collected;
    float                       vix_open{0.0f};         // India VIX at session open that day
    float                       net_delta_entry{0.0f};  // BSM net delta at entry (per underlying unit)
};

} // namespace alpha::backtest
