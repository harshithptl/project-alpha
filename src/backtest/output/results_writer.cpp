#include "results_writer.hpp"
#include <format>
#include <fstream>
#include <spdlog/spdlog.h>

namespace alpha::backtest {

static const char* exit_reason_str(ExitReason r) noexcept {
    switch (r) {
        case ExitReason::eod:           return "eod";
        case ExitReason::stop_loss:     return "stop_loss";
        case ExitReason::kill_switch:   return "kill_switch";
        case ExitReason::no_entry:      return "no_entry";
        case ExitReason::profit_target: return "profit_target";
    }
    return "unknown";
}

void ResultsWriter::write(const std::vector<TradeRecord>& records,
                          const BacktestMetrics& metrics) const {
    namespace fs = std::filesystem;
    fs::create_directories(out_dir_);
    write_trades(records);
    write_summary(metrics, records.size());
}

void ResultsWriter::write_trades(const std::vector<TradeRecord>& records) const {
    const auto path = out_dir_ / "trades.csv";
    std::ofstream f{path};
    f << "expiry,atm_strike,wing_width,lot_size,entry_ts_ms,exit_ts_ms,"
         "exit_reason,gross_pnl,taxes,net_pnl,mae,max_premium,vix_open,net_delta_entry\n";

    for (const auto& r : records) {
        f << std::format("{:%Y-%m-%d},{:.0f},{},{},{},{},{},{:.2f},{:.2f},{:.2f},{:.2f},{:.2f},{:.2f},{:+.4f}\n",
            r.expiry,
            r.atm_strike,
            r.wing_width,
            r.lot_size,
            r.entry_ts_ms,
            r.exit_ts_ms,
            exit_reason_str(r.exit_reason),
            r.gross_pnl,
            r.taxes,
            r.net_pnl,
            r.max_adverse_excursion,
            r.max_premium_collected,
            r.vix_open,
            r.net_delta_entry);
    }

    spdlog::info("ResultsWriter: {} records → {}", records.size(), path.string());
}

void ResultsWriter::write_summary(const BacktestMetrics& metrics, size_t n_records) const {
    const auto path = out_dir_ / "summary.csv";
    std::ofstream f{path};
    f << "total_expiry_days,total_trades,winning_trades,stop_loss_exits,kill_switch_exits,"
         "profit_target_exits,eod_exits,no_entry_days,win_rate,expected_value,total_pnl,"
         "sharpe_ratio,sortino_ratio,max_drawdown,max_drawdown_duration,max_drawdown_days\n";

    f << std::format("{},{},{},{},{},{},{},{},{:.4f},{:.2f},{:.2f},{:.4f},{:.4f},{:.2f},{},{}\n",
        n_records,
        metrics.total_trades,
        metrics.winning_trades,
        metrics.stop_loss_exits,
        metrics.kill_switch_exits,
        metrics.profit_target_exits,
        metrics.eod_exits,
        metrics.no_entry_days,
        metrics.win_rate,
        metrics.expected_value,
        metrics.total_pnl,
        metrics.sharpe_ratio,
        metrics.sortino_ratio,
        metrics.max_drawdown,
        metrics.max_drawdown_duration,
        metrics.max_drawdown_days);

    spdlog::info("ResultsWriter: summary → {}", path.string());
    spdlog::info("  trades={}  SL={}  KS={}  PT={}  EOD={}  win_rate={:.1f}%  EV={:.0f}  "
                 "Sharpe={:.2f}  MaxDD={:.0f}  MaxDDDur={} ({} days)",
        metrics.total_trades,
        metrics.stop_loss_exits,
        metrics.kill_switch_exits,
        metrics.profit_target_exits,
        metrics.eod_exits,
        metrics.win_rate * 100.0f,
        metrics.expected_value,
        metrics.sharpe_ratio,
        metrics.max_drawdown,
        metrics.max_drawdown_duration,
        metrics.max_drawdown_days);
}

} // namespace alpha::backtest
