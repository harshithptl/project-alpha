#pragma once
#include "i_strategy.hpp"
#include <optional>

namespace alpha::backtest {

struct IronButterflyConfig {
    // Wing placement: 0 = delta-based (recommended), >0 = fixed points override
    int32_t wing_width{0};
    // Target delta for OTM wing strikes when wing_width == 0.
    // 0.05 = 5-delta ≈ 1.65σ expected move. Lower = wider wings.
    float   delta_target{0.05f};

    // Total Premium Stop: exit when Σ(mark) > Σ(entry) × (1 + stop_loss_pct).
    float   stop_loss_pct{0.30f};

    // Profit target: exit when unrealized P&L ≥ profit_target_pct × max_credit.
    // 0 = disabled.  0.70 = take profit at 70% of credit collected.
    float   profit_target_pct{0.0f};

    int32_t strike_step{50};     // NIFTY option strike spacing

    // VIX filter — trade only when vix_floor ≤ VIX < vix_abs_cap
    // Set vix_abs_cap = 0 to disable the filter entirely.
    float   vix_floor{15.0f};
    float   vix_abs_cap{27.0f};

    // Asymmetric PE wing: buy puts this many points further OTM than the CE wing.
    // 0 = symmetric iron butterfly.  50 = tilt toward put skew.
    int32_t pe_wing_extra{0};

    // Entry/exit timing (IST wall-clock)
    int     entry_hour{9};   int entry_min{30};
    int     exit_hour{14};   int exit_min{0};

    // Kill-switch: flash-close with aggressive fills if MTM loss exceeds this ₹ amount.
    // 0 = disabled. Checked before the percentage-based SL on every bar.
    float   kill_switch_loss{0.0f};

    // Minimum combined net credit (₹, per-unit × lot_size) to enter.
    // Skips thin-premium days where risk/reward is poor. 0 = disabled.
    float   min_entry_credit{0.0f};

    // Gap filter: skip if |spot_open - prev_close| / prev_close > this fraction.
    // 0.01 = 1% gap. 0 = disabled.
    float   max_open_gap_pct{0.0f};

    // VIX lot scaling: trade 2 lots when vix_open > this threshold, else 1 lot.
    // 0 = disabled (always 1 lot).
    float   vix_lot_scale_threshold{0.0f};
};

// 0DTE NIFTY iron butterfly.
// Entry: first bar of the session that has valid chain data for all 4 legs.
// Stop-loss: intraday unrealized loss > stop_loss_pct × initial credit collected.
// Exit: EOD close at latest available prices.
class IronButterfly : public IStrategy {
public:
    explicit IronButterfly(IronButterflyConfig cfg) noexcept : cfg_(cfg) {}

    void on_day_start(const DayContext& ctx) override;
    void on_bar(const BarEvent& bar, Portfolio& port,
                const ExecutionSimulator& sim) override;
    void on_day_end(Portfolio& port, const ExecutionSimulator& sim) override;

private:
    void try_enter(const BarEvent& bar, Portfolio& port, const ExecutionSimulator& sim);
    void check_profit_target(const BarEvent& bar, Portfolio& port, const ExecutionSimulator& sim);
    void check_kill_switch(const BarEvent& bar, Portfolio& port, const ExecutionSimulator& sim);
    void check_stop_loss(const BarEvent& bar, Portfolio& port, const ExecutionSimulator& sim);
    void close_at(const BarEvent& bar, Portfolio& port, const ExecutionSimulator& sim,
                  ExitReason reason);

    IronButterflyConfig              cfg_;
    std::chrono::year_month_day      date_{};
    int32_t                          lot_size_{0};
    float                            vix_open_{0.0f};
    std::optional<BarEvent>          last_bar_;
    bool                             entered_{false};
    bool                             skip_day_{false};
    int64_t                          entry_ts_ms_{0};
    int64_t                          exit_ts_ms_{0};
    int64_t                          expiry_ts_ms_{0};  // 15:30 IST — for hours_left calc
    int32_t                          n_lots_{1};        // VIX-scaled lot multiplier
};

} // namespace alpha::backtest
