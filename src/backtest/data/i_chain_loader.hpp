#pragma once
#include "../../core/error.hpp"
#include "../../truedata/truedata_parser.hpp"
#include <chrono>
#include <expected>

namespace alpha::backtest {

class IChainLoader {
public:
    [[nodiscard]] virtual std::expected<truedata::DayStore, Error>
    load_day(std::chrono::year_month_day date) const = 0;
    virtual ~IChainLoader() = default;
};

} // namespace alpha::backtest
