#pragma once
#include <algorithm>
#include <cstdint>

namespace alpha::backtest {

// Applies per-leg slippage to simulate realistic fill prices.
// Effective slip = max(rate × quote, min_abs) per unit.
//
// Two fill modes:
//   passive    (aggressive=false): simulates a limit order near the midpoint.
//              Default min_abs ₹0.75 — realistic for liquid NIFTY strikes with patience.
//              Used for: entry, profit-target exits, EOD exits.
//   aggressive (aggressive=true):  simulates a market/urgency order crossing the spread.
//              Default min_abs ₹3.00 — realistic for stop-loss exits at open or under stress.
//
// Sell legs (qty < 0) receive max(0, quote - slip).
// Buy  legs (qty > 0) pay    quote + slip.
class ExecutionSimulator {
public:
    explicit ExecutionSimulator(float slippage_rate    = 0.005f,
                                float min_abs_passive  = 0.75f,
                                float min_abs_aggr     = 3.00f) noexcept
        : rate_(slippage_rate),
          min_abs_passive_(min_abs_passive),
          min_abs_aggr_(min_abs_aggr) {}

    [[nodiscard]] float fill_price(float quote, int32_t qty_lots,
                                   bool aggressive = false) const noexcept {
        const float min_abs = aggressive ? min_abs_aggr_ : min_abs_passive_;
        const float slip    = std::max(rate_ * quote, min_abs);
        if (qty_lots < 0) return std::max(0.0f, quote - slip);
        return quote + slip;
    }

    [[nodiscard]] float slippage_rate()    const noexcept { return rate_; }
    [[nodiscard]] float min_slip_passive() const noexcept { return min_abs_passive_; }
    [[nodiscard]] float min_slip_aggr()    const noexcept { return min_abs_aggr_; }

private:
    float rate_;
    float min_abs_passive_;
    float min_abs_aggr_;
};

} // namespace alpha::backtest
