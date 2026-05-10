#pragma once
#include "../metrics/metrics_calculator.hpp"
#include "../metrics/trade_record.hpp"
#include <filesystem>
#include <vector>

namespace alpha::backtest {

// Writes two CSVs to out_dir/:
//   trades.csv   — one row per TradeRecord
//   summary.csv  — one row of aggregate BacktestMetrics
class ResultsWriter {
public:
    explicit ResultsWriter(std::filesystem::path out_dir) : out_dir_(std::move(out_dir)) {}

    void write(const std::vector<TradeRecord>& records,
               const BacktestMetrics& metrics) const;

private:
    void write_trades(const std::vector<TradeRecord>& records) const;
    void write_summary(const BacktestMetrics& metrics, size_t n_records) const;

    std::filesystem::path out_dir_;
};

} // namespace alpha::backtest
