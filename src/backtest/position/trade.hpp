#pragma once
#include "leg.hpp"
#include <array>
#include <chrono>
#include <cstdint>

namespace alpha::backtest {

enum class ExitReason : uint8_t { eod, stop_loss, no_entry, profit_target, kill_switch };

// A 4-leg iron butterfly: [0]=sell_ce, [1]=sell_pe, [2]=buy_ce, [3]=buy_pe
struct Trade {
    std::chrono::year_month_day expiry;
    float                       atm_strike;
    int32_t                     wing_width;  // points from ATM
    int32_t                     lot_size;
    std::array<Leg, 4>          legs;
    ExitReason                  exit_reason{ExitReason::eod};
    float                       net_delta_entry{0.0f};  // BSM net delta at entry (per underlying unit)

    [[nodiscard]] float gross_pnl() const noexcept {
        float sum = 0;
        for (const auto& l : legs) sum += l.gross_pnl();
        return sum;
    }

    // Net credit received at entry: short-leg premium minus long-leg cost.
    // This is the actual P&L ceiling and the correct basis for stop-loss sizing.
    [[nodiscard]] float max_premium_collected() const noexcept {
        float net = 0;
        for (const auto& l : legs) {
            const float tv = l.entry_price * static_cast<float>(std::abs(l.qty_lots) * l.lot_size);
            net += l.is_short() ? tv : -tv;
        }
        return net;
    }

    // Unrealized P&L given current mark prices for each leg (same order as legs[]).
    [[nodiscard]] float unrealized_pnl(const std::array<float, 4>& marks) const noexcept {
        float sum = 0;
        for (int i = 0; i < 4; ++i)
            sum += (marks[i] - legs[i].entry_price)
                 * static_cast<float>(legs[i].qty_lots * lot_size);
        return sum;
    }

    [[nodiscard]] int64_t entry_ts_ms() const noexcept { return legs[0].entry_ts_ms; }
    [[nodiscard]] int64_t exit_ts_ms()  const noexcept { return legs[0].exit_ts_ms; }
};

} // namespace alpha::backtest
