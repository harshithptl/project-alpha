#include "bar_merger.hpp"
#include "../../utils/timezone.hpp"

namespace alpha::backtest {

void BarMerger::run(const std::function<void(const BarEvent&)>& on_bar) const {
    const auto [open_ms, close_ms] = tz::session_bounds(ctx_.date);
    // close_ms = 15:30 IST; last valid bar open = 15:29 IST = close_ms - 60s
    const int64_t last_bar_ms = close_ms - 60'000LL;

    for (const auto& spot_bar : ctx_.spot_bars) {
        if (spot_bar.timestamp_ms < open_ms)      continue;
        if (spot_bar.timestamp_ms > last_bar_ms)  break;

        on_bar(BarEvent{
            .timestamp_ms = spot_bar.timestamp_ms,
            .spot         = spot_bar,
            .chain        = &ctx_.chain,
        });
    }
}

} // namespace alpha::backtest
