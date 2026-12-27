#pragma once
#include "i_chain_loader.hpp"
#include "../../truedata/truedata_parser.hpp"
#include <filesystem>
#include <string>

namespace alpha::backtest {

class TrueDataChainLoader final : public IChainLoader {
public:
    // Lists data_dir once here; every load_day() reuses that listing.
    TrueDataChainLoader(const std::filesystem::path& data_dir, std::string_view underlying = "NIFTY")
        : index_(truedata::build_file_index(data_dir, underlying)) {}

    [[nodiscard]] std::expected<truedata::DayStore, Error>
    load_day(std::chrono::year_month_day date) const override;

private:
    truedata::FileIndex index_;
};

} // namespace alpha::backtest
