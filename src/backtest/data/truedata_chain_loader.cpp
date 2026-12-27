#include "truedata_chain_loader.hpp"
#include "../../truedata/truedata_parser.hpp"

namespace alpha::backtest {

std::expected<truedata::DayStore, Error>
TrueDataChainLoader::load_day(std::chrono::year_month_day date) const {
    return truedata::load_day(index_, date, date);
}

} // namespace alpha::backtest
