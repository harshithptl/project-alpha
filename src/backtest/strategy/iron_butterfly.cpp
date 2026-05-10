#include "iron_butterfly.hpp"
#include <array>
#include <cmath>

namespace alpha::backtest {

using OT = truedata::OptionType;

void IronButterfly::on_day_start(const DayContext& ctx) {
    date_     = ctx.date;
    lot_size_ = ctx.lot_size;
    last_bar_.reset();
    entered_  = false;
}

void IronButterfly::on_bar(const BarEvent& bar, Portfolio& port,
                           const ExecutionSimulator& sim) {
    last_bar_ = bar;

    if (!port.has_open_trade()) {
        if (!entered_) try_enter(bar, port, sim);
    } else {
        check_stop_loss(bar, port, sim);
    }
}

void IronButterfly::on_day_end(Portfolio& port, const ExecutionSimulator& sim) {
    if (!port.has_open_trade() || !last_bar_) return;
    close_at(*last_bar_, port, sim, ExitReason::eod);
}

void IronButterfly::try_enter(const BarEvent& bar, Portfolio& port,
                              const ExecutionSimulator& sim) {
    const float step = static_cast<float>(cfg_.strike_step);
    const float atm  = std::round(bar.spot.close / step) * step;
    const float wing = static_cast<float>(cfg_.wing_width);

    const auto* sc = bar.chain_bar(atm,        OT::CE);
    const auto* sp = bar.chain_bar(atm,        OT::PE);
    const auto* bc = bar.chain_bar(atm + wing, OT::CE);
    const auto* bp = bar.chain_bar(atm - wing, OT::PE);

    if (!sc || !sp || !bc || !bp) return;  // wait for next bar

    const int32_t ls = lot_size_;
    Trade t;
    t.expiry     = date_;
    t.atm_strike = atm;
    t.wing_width = cfg_.wing_width;
    t.lot_size   = ls;
    t.exit_reason = ExitReason::eod;

    // [0] sell ATM CE, [1] sell ATM PE, [2] buy wing CE, [3] buy wing PE
    t.legs[0] = { atm,        OT::CE, -1, sim.fill_price(sc->close, -1), 0.0f, bar.timestamp_ms, 0, ls };
    t.legs[1] = { atm,        OT::PE, -1, sim.fill_price(sp->close, -1), 0.0f, bar.timestamp_ms, 0, ls };
    t.legs[2] = { atm + wing, OT::CE, +1, sim.fill_price(bc->close, +1), 0.0f, bar.timestamp_ms, 0, ls };
    t.legs[3] = { atm - wing, OT::PE, +1, sim.fill_price(bp->close, +1), 0.0f, bar.timestamp_ms, 0, ls };

    port.open_trade(std::move(t));
    entered_ = true;
}

void IronButterfly::check_stop_loss(const BarEvent& bar, Portfolio& port,
                                    const ExecutionSimulator& sim) {
    const auto& trade      = port.current_trade();
    const float max_credit = trade.max_premium_collected();
    if (max_credit <= 0) return;

    std::array<float, 4> marks;
    for (int i = 0; i < 4; ++i) {
        const auto* rb = bar.latest_chain_bar(trade.legs[i].strike, trade.legs[i].type);
        marks[i] = rb ? rb->close : trade.legs[i].entry_price;
    }

    if (trade.unrealized_pnl(marks) < -cfg_.stop_loss_pct * max_credit)
        close_at(bar, port, sim, ExitReason::stop_loss);
}

void IronButterfly::close_at(const BarEvent& bar, Portfolio& port,
                             const ExecutionSimulator& sim, ExitReason reason) {
    auto& trade       = port.current_trade();
    trade.exit_reason = reason;

    for (auto& leg : trade.legs) {
        const auto* rb    = bar.latest_chain_bar(leg.strike, leg.type);
        const float quote = rb ? rb->close : leg.entry_price;
        // Exit direction is opposite entry: short leg → buy back (+qty), long → sell (-qty)
        leg.exit_price = sim.fill_price(quote, -leg.qty_lots);
        leg.exit_ts_ms = bar.timestamp_ms;
    }

    port.close_current_trade();
}

} // namespace alpha::backtest
