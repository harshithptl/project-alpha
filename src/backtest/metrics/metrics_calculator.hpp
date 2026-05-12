#pragma once
#include "trade_record.hpp"
#include <vector>

namespace alpha::backtest {

struct BacktestMetrics {
    float   sharpe_ratio{0};
    float   sortino_ratio{0};
    float   max_drawdown{0};    // most negative peak-to-trough (≤ 0)
    float   win_rate{0};        // fraction of trades (excl. no_entry) with net_pnl > 0
    float   expected_value{0};  // mean net_pnl per trading trade
    float   total_pnl{0};
    int32_t total_trades{0};          // excludes no_entry days
    int32_t winning_trades{0};
    int32_t stop_loss_exits{0};
    int32_t kill_switch_exits{0};
    int32_t profit_target_exits{0};
    int32_t eod_exits{0};
    int32_t no_entry_days{0};
    int32_t max_drawdown_duration{0}; // longest consecutive streak of trades below prior equity peak
    int32_t max_drawdown_days{0};     // calendar days from first to last trade in that streak
};

class MetricsCalculator {
public:
    [[nodiscard]] static BacktestMetrics compute(const std::vector<TradeRecord>& records);
};

} // namespace alpha::backtest
