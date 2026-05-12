#include "metrics_calculator.hpp"
#include <cmath>

namespace alpha::backtest {

BacktestMetrics MetricsCalculator::compute(const std::vector<TradeRecord>& records) {
    BacktestMetrics m{};

    std::vector<float> pnls;
    std::vector<std::chrono::year_month_day> dates;
    pnls.reserve(records.size());
    dates.reserve(records.size());

    for (const auto& r : records) {
        if (r.exit_reason == ExitReason::no_entry) { ++m.no_entry_days; continue; }
        ++m.total_trades;
        m.total_pnl += r.net_pnl;
        pnls.push_back(r.net_pnl);
        dates.push_back(r.expiry);
        if (r.net_pnl > 0)                                   ++m.winning_trades;
        if      (r.exit_reason == ExitReason::stop_loss)     ++m.stop_loss_exits;
        else if (r.exit_reason == ExitReason::kill_switch)   ++m.kill_switch_exits;
        else if (r.exit_reason == ExitReason::profit_target) ++m.profit_target_exits;
        else if (r.exit_reason == ExitReason::eod)           ++m.eod_exits;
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

    // Max drawdown + duration: most negative peak-to-trough, and longest consecutive
    // streak of trades where equity was below its prior peak (+ calendar days spanned).
    float peak = 0, cum = 0;
    int   dd_streak = 0, dd_start_idx = 0;
    int   max_streak_start = 0, max_streak_end = 0;
    for (int i = 0; i < n; ++i) {
        cum += pnls[i];
        if (cum >= peak) {
            peak = cum;
            dd_streak = 0;
        } else {
            if (dd_streak == 0) dd_start_idx = i;
            ++dd_streak;
            if (dd_streak > m.max_drawdown_duration) {
                m.max_drawdown_duration = dd_streak;
                max_streak_start = dd_start_idx;
                max_streak_end   = i;
            }
        }
        const float dd = cum - peak;
        if (dd < m.max_drawdown) m.max_drawdown = dd;
    }

    if (m.max_drawdown_duration > 0) {
        using std::chrono::sys_days;
        m.max_drawdown_days = static_cast<int32_t>(
            (sys_days{dates[max_streak_end]} - sys_days{dates[max_streak_start]}).count());
    }

    return m;
}

} // namespace alpha::backtest
