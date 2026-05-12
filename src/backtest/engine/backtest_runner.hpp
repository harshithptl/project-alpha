#pragma once
#include "../metrics/tax_calculator.hpp"
#include "../metrics/trade_record.hpp"
#include "../strategy/i_strategy.hpp"
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace alpha::backtest {

struct RunnerConfig {
    std::filesystem::path       truedata_dir;
    std::filesystem::path       spot_dir;
    std::string                 underlying{"NIFTY"};
    std::chrono::year_month_day from_date;
    std::chrono::year_month_day to_date;
    float                       slippage_rate{0.005f};
    float                       min_slip_passive{0.75f};
    float                       min_slip_aggr{3.00f};
};

// Orchestrates the full backtest loop over all expiry days in [from_date, to_date].
// Spot data is loaded once; chain data is loaded per-day from TrueData flat files.
// Returns one TradeRecord per expiry day processed (skips days with missing data).
class BacktestRunner {
public:
    [[nodiscard]] std::vector<TradeRecord>
    run(const RunnerConfig& cfg, IStrategy& strategy);

private:
    TaxCalculator tax_calc_;
};

} // namespace alpha::backtest
