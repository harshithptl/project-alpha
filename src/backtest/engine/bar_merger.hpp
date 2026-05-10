#pragma once
#include "bar_event.hpp"
#include <functional>

namespace alpha::backtest {

// Drives the minute-bar loop for one trading day.
// Iterates spot bars within 09:15–15:29 IST and emits a BarEvent at each step.
// The ChainStore pointer in each BarEvent is valid for the duration of the callback.
class BarMerger {
public:
    explicit BarMerger(const DayContext& ctx) noexcept : ctx_(ctx) {}

    void run(const std::function<void(const BarEvent&)>& on_bar) const;

private:
    const DayContext& ctx_;
};

} // namespace alpha::backtest
