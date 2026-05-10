#pragma once
#include "../../truedata/instrument_meta.hpp"
#include <cstdint>

namespace alpha::backtest {

struct Leg {
    float                    strike;
    truedata::OptionType     type;
    int32_t                  qty_lots;      // negative = short (sold)
    float                    entry_price;   // fill price at entry (post-slippage)
    float                    exit_price{0};
    int64_t                  entry_ts_ms;
    int64_t                  exit_ts_ms{0};
    int32_t                  lot_size;

    [[nodiscard]] float gross_pnl() const noexcept {
        return (exit_price - entry_price) * static_cast<float>(qty_lots * lot_size);
    }

    [[nodiscard]] bool is_short() const noexcept { return qty_lots < 0; }
    [[nodiscard]] bool is_closed() const noexcept { return exit_ts_ms != 0; }

    // Premium turnover for this leg (entry side); used for tax calculation.
    [[nodiscard]] float entry_turnover() const noexcept {
        return entry_price * static_cast<float>(std::abs(qty_lots) * lot_size);
    }
    [[nodiscard]] float exit_turnover() const noexcept {
        return exit_price * static_cast<float>(std::abs(qty_lots) * lot_size);
    }
};

} // namespace alpha::backtest
