#pragma once
#include "../engine/bar_event.hpp"
#include "../engine/execution_simulator.hpp"
#include "../position/portfolio.hpp"

namespace alpha::backtest {

class IStrategy {
public:
    virtual ~IStrategy() = default;

    // Called once at the start of each trading day before the bar loop.
    virtual void on_day_start(const DayContext& ctx) { (void)ctx; }

    // Called for each 1-minute bar during 09:15–15:29 IST.
    virtual void on_bar(const BarEvent& bar, Portfolio& port,
                        const ExecutionSimulator& sim) = 0;

    // Called after the last bar; strategy must close any open positions here.
    virtual void on_day_end(Portfolio& port, const ExecutionSimulator& sim) {
        (void)port; (void)sim;
    }
};

} // namespace alpha::backtest
