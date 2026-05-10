#include "metrics_calculator.hpp"
#include <cmath>

namespace alpha::backtest {

BacktestMetrics MetricsCalculator::compute(const std::vector<TradeRecord>& records) {
    BacktestMetrics m{};

    std::vector<float> pnls;
    pnls.reserve(records.size());

    for (const auto& r : records) {
        if (r.exit_reason == ExitReason::no_entry) { ++m.no_entry_days; continue; }
        ++m.total_trades;
        m.total_pnl += r.net_pnl;
        pnls.push_back(r.net_pnl);
        if (r.net_pnl > 0)                           ++m.winning_trades;
        if (r.exit_reason == ExitReason::stop_loss)  ++m.stop_loss_exits;
        else if (r.exit_reason == ExitReason::eod)   ++m.eod_exits;
    }

    const int n = static_cast<int>(pnls.size());
    if (n == 0) return m;

    m.win_rate       = static_cast<float>(m.winning_trades) / static_cast<float>(n);
    m.expected_value = m.total_pnl / static_cast<float>(n);

    const float mean = m.expected_value;
    float var = 0, dvar = 0;
    for (float p : pnls) {
        const float d = p - mean;
        var += d * d;
        if (p < 0) dvar += p * p;  // downside deviation relative to 0 threshold
    }
    const float std_dev  = std::sqrt(var  / static_cast<float>(n));
    const float down_dev = std::sqrt(dvar / static_cast<float>(n));

    // Annualize assuming ~52 weekly expiry periods per year
    constexpr float kSqrt52 = 7.2111f;
    m.sharpe_ratio  = std_dev  > 0 ? kSqrt52 * mean / std_dev  : 0.0f;
    m.sortino_ratio = down_dev > 0 ? kSqrt52 * mean / down_dev : 0.0f;

    // Max drawdown: most negative peak-to-trough on cumulative net P&L
    float peak = 0, cum = 0;
    for (float p : pnls) {
        cum += p;
        if (cum > peak) peak = cum;
        const float dd = cum - peak;
        if (dd < m.max_drawdown) m.max_drawdown = dd;
    }

    return m;
}

} // namespace alpha::backtest
