#pragma once
#include "trade.hpp"
#include <optional>
#include <vector>

namespace alpha::backtest {

// Holds at most one open trade (0DTE iron butterfly: one position per expiry day).
// Completed trades accumulate in closed_ and are drained by the runner after each day.
class Portfolio {
public:
    void open_trade(Trade t) {
        open_ = std::move(t);
    }

    [[nodiscard]] bool has_open_trade() const noexcept { return open_.has_value(); }

    [[nodiscard]] Trade& current_trade() { return *open_; }
    [[nodiscard]] const Trade& current_trade() const { return *open_; }

    void close_current_trade() {
        if (open_) {
            closed_.push_back(std::move(*open_));
            open_.reset();
        }
    }

    // Runner drains this after each day.
    [[nodiscard]] std::vector<Trade>& closed_trades() noexcept { return closed_; }
    void clear_closed() { closed_.clear(); }

private:
    std::optional<Trade> open_;
    std::vector<Trade>   closed_;
};

} // namespace alpha::backtest
