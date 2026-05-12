#include "iron_butterfly.hpp"
#include "../../utils/timezone.hpp"
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <spdlog/spdlog.h>

namespace {

constexpr float kTradingHoursPerYear = 6.5f * 252.0f;  // 1638h

// Standard normal CDF via complementary error function.
[[nodiscard]] float norm_cdf(float x) noexcept {
    return static_cast<float>(0.5 * std::erfc(-static_cast<double>(x) * 0.7071067811865476));
}


// Inverse normal CDF (probit) — Acklam rational approximation.
// Accurate to |ε| < 1.15e-9 across the full range. No platform dependencies.
[[nodiscard]] float probit(float p) noexcept {
    // Coefficients from Peter J. Acklam, 2002.
    static constexpr double a[] = {
        -3.969683028665376e+01,  2.209460984245205e+02,
        -2.759285104469687e+02,  1.383577518672690e+02,
        -3.066479806614716e+01,  2.506628277459239e+00 };
    static constexpr double b[] = {
        -5.447609879822406e+01,  1.615858368580409e+02,
        -1.556989798598866e+02,  6.680131188771972e+01,
        -1.328068155288572e+01 };
    static constexpr double c[] = {
        -7.784894002430293e-03, -3.223964580411365e-01,
        -2.400758277161838e+00, -2.549732539343734e+00,
         4.374664141464968e+00,  2.938163982698783e+00 };
    static constexpr double d[] = {
         7.784695709041462e-03,  3.224671290700398e-01,
         2.445134137142996e+00,  3.754408661907416e+00 };

    const double pp = static_cast<double>(p);
    double x;
    if (pp < 0.02425) {
        const double q = std::sqrt(-2.0 * std::log(pp));
        x = (((((c[0]*q+c[1])*q+c[2])*q+c[3])*q+c[4])*q+c[5])
          / ((((d[0]*q+d[1])*q+d[2])*q+d[3])*q+1.0);
    } else if (pp <= 0.97575) {
        const double q = pp - 0.5, r = q * q;
        x = (((((a[0]*r+a[1])*r+a[2])*r+a[3])*r+a[4])*r+a[5])*q
          / (((((b[0]*r+b[1])*r+b[2])*r+b[3])*r+b[4])*r+1.0);
    } else {
        const double q = std::sqrt(-2.0 * std::log(1.0 - pp));
        x = -(((((c[0]*q+c[1])*q+c[2])*q+c[3])*q+c[4])*q+c[5])
           / ((((d[0]*q+d[1])*q+d[2])*q+d[3])*q+1.0);
    }
    return static_cast<float>(x);
}

// Compute wing offset using Black-Scholes lognormal expected move.
//   spot       = current index level
//   vix_pct    = India VIX (e.g. 18.0 = 18% annualised vol)
//   hours_left = hours from entry bar to 15:30 IST expiry
//   delta_tgt  = target delta for OTM wing (0.10 = 10-delta)
//
// For a lognormal model the OTM strike at delta_tgt satisfies:
//   K ≈ S × exp(z × σ × √T),  offset ≈ S × z × σ × √T  (small-z approx)
// where z = Φ⁻¹(1 − delta_tgt).
// Snapped to nearest 50-pt strike step, minimum 50.
[[nodiscard]] float delta_wing_offset(float spot, float vix_pct,
                                      float hours_left, float delta_tgt) noexcept {
    constexpr float kStrikeStep = 50.0f;

    const float sigma = vix_pct / 100.0f;
    const float T     = hours_left / kTradingHoursPerYear;
    const float z     = probit(1.0f - delta_tgt);
    const float raw   = spot * sigma * std::sqrt(T) * z;

    return std::max(kStrikeStep, std::round(raw / kStrikeStep) * kStrikeStep);
}

} // anonymous namespace

namespace alpha::backtest {

using OT = truedata::OptionType;

void IronButterfly::on_day_start(const DayContext& ctx) {
    using namespace std::chrono;
    date_     = ctx.date;
    lot_size_ = ctx.lot_size;
    last_bar_.reset();
    entered_  = false;
    skip_day_ = false;
    n_lots_   = (cfg_.vix_lot_scale_threshold > 0.0f && ctx.vix_open > cfg_.vix_lot_scale_threshold)
                ? 2 : 1;

    // Compute UTC timestamps for entry/exit gates from IST wall-clock config
    auto ist_midnight_utc = sys_seconds{sys_days{ctx.date}} - tz::kISTOffset;
    const int64_t day_base_ms = duration_cast<milliseconds>(
        ist_midnight_utc.time_since_epoch()).count();
    entry_ts_ms_ = day_base_ms + cfg_.entry_hour * 3'600'000LL + cfg_.entry_min * 60'000LL;
    exit_ts_ms_  = day_base_ms + cfg_.exit_hour  * 3'600'000LL + cfg_.exit_min  * 60'000LL;

    vix_open_     = ctx.vix_open;
    expiry_ts_ms_ = day_base_ms + 15 * 3'600'000LL + 30 * 60'000LL;  // 15:30 IST

    // VIX filter — disabled entirely when vix_abs_cap == 0 or no VIX data
    if (cfg_.vix_abs_cap > 0.0f && ctx.vix_open > 0.0f) {
        if (ctx.vix_open < cfg_.vix_floor) {
            spdlog::info("IronButterfly: skip {} — VIX {:.2f} < floor {:.2f} (premium too thin)",
                         std::format("{:%Y-%m-%d}", ctx.date),
                         ctx.vix_open, cfg_.vix_floor);
            skip_day_ = true;
            return;
        }
        if (ctx.vix_open > cfg_.vix_abs_cap) {
            spdlog::info("IronButterfly: skip {} — VIX {:.2f} > cap {:.2f} (market too chaotic)",
                         std::format("{:%Y-%m-%d}", ctx.date),
                         ctx.vix_open, cfg_.vix_abs_cap);
            skip_day_ = true;
            return;
        }
        spdlog::debug("IronButterfly: VIX ok {} — {:.2f} in [{:.2f}, {:.2f}]",
                      std::format("{:%Y-%m-%d}", ctx.date),
                      ctx.vix_open, cfg_.vix_floor, cfg_.vix_abs_cap);
    }

    // Gap filter — skip trending/gap days where straddle has immediate directional bias
    if (cfg_.max_open_gap_pct > 0.0f
            && ctx.spot_prev_close > 0.0f && ctx.spot_open > 0.0f) {
        const float gap = std::abs(ctx.spot_open - ctx.spot_prev_close) / ctx.spot_prev_close;
        if (gap > cfg_.max_open_gap_pct) {
            spdlog::info("IronButterfly: skip {} — gap {:.2f}% > max {:.2f}%",
                         std::format("{:%Y-%m-%d}", ctx.date),
                         gap * 100.0f, cfg_.max_open_gap_pct * 100.0f);
            skip_day_ = true;
            return;
        }
        spdlog::debug("IronButterfly: gap ok {} — {:.2f}%",
                      std::format("{:%Y-%m-%d}", ctx.date), gap * 100.0f);
    }

}

void IronButterfly::on_bar(const BarEvent& bar, Portfolio& port,
                           const ExecutionSimulator& sim) {
    if (skip_day_) return;

    last_bar_ = bar;

    if (port.has_open_trade()) {
        if (bar.timestamp_ms >= exit_ts_ms_) {
            close_at(bar, port, sim, ExitReason::eod);
            return;
        }
        if (cfg_.kill_switch_loss > 0.0f) {
            check_kill_switch(bar, port, sim);
            if (!port.has_open_trade()) return;
        }
        if (cfg_.profit_target_pct > 0.0f) {
            check_profit_target(bar, port, sim);
            if (!port.has_open_trade()) return;
        }
        if (cfg_.stop_loss_pct > 0.0f)
            check_stop_loss(bar, port, sim);
    } else if (!entered_ && bar.timestamp_ms >= entry_ts_ms_) {
        try_enter(bar, port, sim);
    }
}

void IronButterfly::on_day_end(Portfolio& port, const ExecutionSimulator& sim) {
    if (!port.has_open_trade() || !last_bar_) return;
    close_at(*last_bar_, port, sim, ExitReason::eod);
}

void IronButterfly::try_enter(const BarEvent& bar, Portfolio& port,
                              const ExecutionSimulator& sim) {
    const float step = static_cast<float>(cfg_.strike_step);
    const float spot = bar.spot.close;
    const float atm  = std::round(spot / step) * step;

    const float hours_left = static_cast<float>(expiry_ts_ms_ - bar.timestamp_ms) / 3'600'000.0f;
    float wing;
    if (cfg_.wing_width > 0) {
        wing = static_cast<float>(cfg_.wing_width);
    } else {
        wing = delta_wing_offset(spot, vix_open_, std::max(0.25f, hours_left), cfg_.delta_target);
    }

    const bool straddle = (cfg_.delta_target <= 0.0f);

    const auto* sc = bar.chain_bar(atm, OT::CE);
    const auto* sp = bar.chain_bar(atm, OT::PE);
    if (!sc || !sp) {
        spdlog::debug("IronButterfly: no ATM chain bar at ts={} atm={:.0f}", bar.timestamp_ms, atm);
        return;
    }

    const int32_t ls = lot_size_ * n_lots_;
    Trade t;
    t.expiry      = date_;
    t.atm_strike  = atm;
    t.lot_size    = ls;
    t.exit_reason = ExitReason::eod;

    if (straddle) {
        // [0] sell ATM CE, [1] sell ATM PE, [2][3] inactive (qty=0)
        t.wing_width = 0;
        t.legs[0] = { atm, OT::CE, -1, sim.fill_price(sc->close, -1), 0.0f, bar.timestamp_ms, 0, ls };
        t.legs[1] = { atm, OT::PE, -1, sim.fill_price(sp->close, -1), 0.0f, bar.timestamp_ms, 0, ls };
        t.legs[2] = { atm, OT::CE,  0, 0.0f, 0.0f, bar.timestamp_ms, 0, ls };
        t.legs[3] = { atm, OT::PE,  0, 0.0f, 0.0f, bar.timestamp_ms, 0, ls };
    } else {
        const float pe_wing = wing + static_cast<float>(cfg_.pe_wing_extra);
        const auto* bc = bar.chain_bar(atm + wing,    OT::CE);
        const auto* bp = bar.chain_bar(atm - pe_wing, OT::PE);
        if (!bc || !bp) {
            spdlog::debug("IronButterfly: no wing chain bar at ts={} atm={:.0f} (bc={} bp={})",
                          bar.timestamp_ms, atm, bc!=nullptr, bp!=nullptr);
            return;
        }
        t.wing_width = static_cast<int32_t>(wing);
        t.legs[0] = { atm,           OT::CE, -1, sim.fill_price(sc->close, -1), 0.0f, bar.timestamp_ms, 0, ls };
        t.legs[1] = { atm,           OT::PE, -1, sim.fill_price(sp->close, -1), 0.0f, bar.timestamp_ms, 0, ls };
        t.legs[2] = { atm + wing,    OT::CE, +1, sim.fill_price(bc->close, +1), 0.0f, bar.timestamp_ms, 0, ls };
        t.legs[3] = { atm - pe_wing, OT::PE, +1, sim.fill_price(bp->close, +1), 0.0f, bar.timestamp_ms, 0, ls };
    }

    const float net_credit = t.max_premium_collected();

    if (cfg_.min_entry_credit > 0.0f && net_credit < cfg_.min_entry_credit) {
        spdlog::debug("IronButterfly: skip entry ts={} — credit={:.2f} < min={:.2f}",
                      bar.timestamp_ms, net_credit, cfg_.min_entry_credit);
        return;
    }

    const float sigma      = vix_open_ / 100.0f;
    const float T_entry = std::max(0.25f, hours_left) / kTradingHoursPerYear;
    const float sigT    = sigma * std::sqrt(T_entry);
    if (sigT > 0.0f) {
        // Both body legs at same ATM strike: net_delta = 1 - 2×N(d1_atm). Wings cancel.
        const float d1 = (std::log(spot / atm) + 0.5f * sigma * sigma * T_entry) / sigT;
        t.net_delta_entry = 1.0f - 2.0f * norm_cdf(d1);
    }

    spdlog::debug("IronButterfly: ENTER ts={} atm={:.0f} delta={:+.3f} sc={:.2f} sp={:.2f} bc={:.2f} bp={:.2f} credit={:.2f}",
                  bar.timestamp_ms, atm, t.net_delta_entry,
                  t.legs[0].entry_price, t.legs[1].entry_price,
                  t.legs[2].entry_price, t.legs[3].entry_price,
                  net_credit);

    port.open_trade(std::move(t));
    entered_ = true;
}

void IronButterfly::check_profit_target(const BarEvent& bar, Portfolio& port,
                                        const ExecutionSimulator& sim) {
    const auto& trade      = port.current_trade();
    const float max_credit = trade.max_premium_collected();
    if (max_credit <= 0.0f) return;

    std::array<float, 4> marks;
    for (int i = 0; i < 4; ++i) {
        const auto* rb = bar.latest_chain_bar(trade.legs[i].strike, trade.legs[i].type);
        marks[i] = rb ? rb->close : trade.legs[i].entry_price;
    }

    const float upnl   = trade.unrealized_pnl(marks);
    const float target = cfg_.profit_target_pct * max_credit;
    spdlog::debug("IronButterfly: PT check ts={} upnl={:.2f} target={:.2f}",
                  bar.timestamp_ms, upnl, target);
    if (upnl >= target) {
        spdlog::debug("IronButterfly: PROFIT_TARGET hit upnl={:.2f}", upnl);
        close_at(bar, port, sim, ExitReason::profit_target);
    }
}

void IronButterfly::check_kill_switch(const BarEvent& bar, Portfolio& port,
                                      const ExecutionSimulator& sim) {
    const auto& trade = port.current_trade();

    std::array<float, 4> marks;
    for (int i = 0; i < 4; ++i) {
        const auto* rb = bar.latest_chain_bar(trade.legs[i].strike, trade.legs[i].type);
        marks[i] = rb ? rb->close : trade.legs[i].entry_price;
    }

    const float upnl = trade.unrealized_pnl(marks);
    spdlog::debug("IronButterfly: KS check ts={} upnl={:.2f} threshold={:.2f}",
                  bar.timestamp_ms, upnl, -cfg_.kill_switch_loss);
    if (upnl < -cfg_.kill_switch_loss) {
        spdlog::info("IronButterfly: KILL_SWITCH triggered ts={} upnl={:.2f} threshold=₹{:.0f}",
                     bar.timestamp_ms, upnl, cfg_.kill_switch_loss);
        close_at(bar, port, sim, ExitReason::kill_switch);
    }
}

void IronButterfly::check_stop_loss(const BarEvent& bar, Portfolio& port,
                                    const ExecutionSimulator& sim) {
    const auto& trade = port.current_trade();

    // Total Premium Stop: exit when the combined mark of all 4 legs exceeds
    // initial combined premium by stop_loss_pct (e.g. 0.50 = +50% expansion).
    // Measured on per-unit prices; lot_size is uniform across legs and cancels.
    float total_entry = 0.0f, total_current = 0.0f;
    for (int i = 0; i < 4; ++i) {
        if (trade.legs[i].qty_lots == 0) continue;
        const auto* rb = bar.latest_chain_bar(trade.legs[i].strike, trade.legs[i].type);
        const float mark = rb ? rb->close : trade.legs[i].entry_price;
        total_entry   += trade.legs[i].entry_price;
        total_current += mark;
    }

    const float threshold = total_entry * (1.0f + cfg_.stop_loss_pct);
    spdlog::debug("IronButterfly: SL check ts={} total_entry={:.2f} total_current={:.2f} threshold={:.2f}",
                  bar.timestamp_ms, total_entry, total_current, threshold);
    if (total_entry > 0.0f && total_current > threshold) {
        spdlog::debug("IronButterfly: STOP_LOSS triggered total_current={:.2f}", total_current);
        close_at(bar, port, sim, ExitReason::stop_loss);
    }
}

void IronButterfly::close_at(const BarEvent& bar, Portfolio& port,
                             const ExecutionSimulator& sim, ExitReason reason) {
    auto& trade       = port.current_trade();
    trade.exit_reason = reason;

    // SL and kill-switch exits are urgent (market/aggressive order); others are passive/limit.
    const bool aggressive = (reason == ExitReason::stop_loss || reason == ExitReason::kill_switch);
    for (auto& leg : trade.legs) {
        if (leg.qty_lots == 0) continue;
        const auto* rb    = bar.latest_chain_bar(leg.strike, leg.type);
        if (!rb) spdlog::warn("IronButterfly: no LOCF for strike={:.0f} {} at exit — using entry price (P&L understated)",
                              leg.strike, leg.type == truedata::OptionType::CE ? "CE" : "PE");
        const float quote = rb ? rb->close : leg.entry_price;
        leg.exit_price = sim.fill_price(quote, -leg.qty_lots, aggressive);
        leg.exit_ts_ms = bar.timestamp_ms;
    }

    const char* reason_str = reason == ExitReason::eod          ? "eod"
                           : reason == ExitReason::stop_loss    ? "stop_loss"
                           : reason == ExitReason::kill_switch  ? "kill_switch"
                           : reason == ExitReason::profit_target ? "profit_target"
                           : "unknown";
    spdlog::debug("IronButterfly: CLOSE reason={} gross_pnl={:.2f}", reason_str, trade.gross_pnl());
    port.close_current_trade();
}

} // namespace alpha::backtest
