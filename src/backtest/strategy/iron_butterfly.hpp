#pragma once
#include "i_strategy.hpp"
#include <optional>

namespace alpha::backtest {

struct IronButterflyConfig {
    int32_t wing_width;          // distance from ATM to wing strikes (e.g. 200 = ±200 pts)
    float   stop_loss_pct;       // e.g. 1.5 = exit when loss > 150% of initial credit
    int32_t strike_step{50};     // NIFTY option strike spacing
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
    void check_stop_loss(const BarEvent& bar, Portfolio& port, const ExecutionSimulator& sim);
    void close_at(const BarEvent& bar, Portfolio& port, const ExecutionSimulator& sim,
                  ExitReason reason);

    IronButterflyConfig              cfg_;
    std::chrono::year_month_day      date_{};
    int32_t                          lot_size_{0};
    std::optional<BarEvent>          last_bar_;
    bool                             entered_{false};
};

} // namespace alpha::backtest
