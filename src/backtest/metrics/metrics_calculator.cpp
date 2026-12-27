#include "metrics_calculator.hpp"
#include <cmath>

namespace alpha::backtest {

BacktestMetrics MetricsCalculator::compute(const std::vector<TradeRecord>& records) {
    BacktestMetrics m{};

    // Two series:
    //  - pnls:   active trades only. EV and win rate are per trade.
    //  - weekly: every expiry week, with no-entry weeks as 0. Sharpe, Sortino and
    //            drawdown are computed on this one, so the √52 annualisation sees
    //            the real calendar span. Passing only the active trades with √52
    //            would treat them as consecutive weeks and inflate Sharpe.
    //            Matches scripts/lib/metrics.py core_metrics().
    std::vector<float> pnls;
    std::vector<float> weekly;
    std::vector<std::chrono::year_month_day> dates;  // one per weekly entry
    pnls.reserve(records.size());
    weekly.reserve(records.size());
    dates.reserve(records.size());

    for (const auto& r : records) {
        weekly.push_back(r.exit_reason == ExitReason::no_entry ? 0.0f : r.net_pnl);
        dates.push_back(r.expiry);
        if (r.exit_reason == ExitReason::no_entry) { ++m.no_entry_days; continue; }
        ++m.total_trades;
        m.total_pnl += r.net_pnl;
        pnls.push_back(r.net_pnl);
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

    // Sharpe / Sortino on the full weekly series (population std, downside vs 0).
    const int w = static_cast<int>(weekly.size());
    double sum = 0;
    for (float p : weekly) sum += p;
    const double mean = sum / w;
    double var = 0, dvar = 0;
    for (float p : weekly) {
        const double d = p - mean;
        var += d * d;
        if (p < 0) dvar += static_cast<double>(p) * p;
    }
    const double std_dev  = std::sqrt(var  / w);
    const double down_dev = std::sqrt(dvar / w);

    // Annualise: ~52 weekly expiries per year.
    const double sqrt52 = std::sqrt(52.0);
    m.sharpe_ratio  = std_dev  > 0 ? static_cast<float>(sqrt52 * mean / std_dev)  : 0.0f;
    m.sortino_ratio = down_dev > 0 ? static_cast<float>(sqrt52 * mean / down_dev) : 0.0f;

    // Max drawdown + duration on the weekly series: most negative peak-to-trough,
    // and the longest run of consecutive weeks with equity below its prior peak
    // (+ calendar days spanned by that run).
    float peak = 0, cum = 0;
    int   dd_streak = 0, dd_start_idx = 0;
    int   max_streak_start = 0, max_streak_end = 0;
    for (int i = 0; i < w; ++i) {
        cum += weekly[i];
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
