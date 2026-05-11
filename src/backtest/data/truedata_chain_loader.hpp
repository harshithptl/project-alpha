#pragma once
#include "i_chain_loader.hpp"
#include <filesystem>
#include <string>

namespace alpha::backtest {

class TrueDataChainLoader final : public IChainLoader {
public:
    TrueDataChainLoader(std::filesystem::path data_dir, std::string underlying = "NIFTY")
        : data_dir_(std::move(data_dir)), underlying_(std::move(underlying)) {}

    [[nodiscard]] std::expected<truedata::DayStore, Error>
    load_day(std::chrono::year_month_day date) const override;

private:
    std::filesystem::path data_dir_;
    std::string           underlying_;
};

} // namespace alpha::backtest
