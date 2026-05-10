#pragma once
#include "../position/trade.hpp"

namespace alpha::backtest {

struct TaxBreakdown {
    float stt{0};        // 0.0625% on sell-side premium turnover
    float exchange{0};   // 0.053%  on all turnover
    float sebi{0};       // ₹10 per crore of turnover
    float stamp{0};      // 0.003%  on buy-side turnover
    float brokerage{0};  // ₹20 × 8 orders = ₹160 flat
    float gst{0};        // 18% on (brokerage + exchange + sebi)

    [[nodiscard]] float total() const noexcept {
        return stt + exchange + sebi + stamp + brokerage + gst;
    }
};

// Zerodha F&O tax model for a single iron-butterfly trade (4 legs, 8 orders).
// Rates from Zerodha brokerage calculator (options, F&O segment, NSE).
class TaxCalculator {
public:
    [[nodiscard]] TaxBreakdown compute(const Trade& t) const noexcept;

private:
    static constexpr float kSTT       = 0.000625f;     // 0.0625%
    static constexpr float kExchange  = 0.00053f;      // 0.053%
    static constexpr float kSEBI      = 10.0f / 1e7f;  // ₹10 per crore
    static constexpr float kStamp     = 0.00003f;      // 0.003%
    static constexpr float kBrokerage = 160.0f;        // ₹20 × 8 orders
    static constexpr float kGST       = 0.18f;         // 18%
};

} // namespace alpha::backtest
