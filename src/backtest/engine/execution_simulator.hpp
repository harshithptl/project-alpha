#pragma once
#include <cmath>

namespace alpha::backtest {

// Applies per-leg slippage to simulate realistic fill prices.
// Sell legs (qty < 0) receive close * (1 - rate) — less than quoted.
// Buy  legs (qty > 0) pay    close * (1 + rate) — more than quoted.
class ExecutionSimulator {
public:
    explicit ExecutionSimulator(float slippage_rate = 0.005f) noexcept
        : rate_(slippage_rate) {}

    [[nodiscard]] float fill_price(float quote, int32_t qty_lots) const noexcept {
        return qty_lots < 0 ? quote * (1.0f - rate_)
                            : quote * (1.0f + rate_);
    }

    [[nodiscard]] float slippage_rate() const noexcept { return rate_; }

private:
    float rate_;
};

} // namespace alpha::backtest
