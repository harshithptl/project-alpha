#include "backtest_runner.hpp"
#include "bar_merger.hpp"
#include "expiry_calendar.hpp"
#include "lot_size_calendar.hpp"
#include "../data/spot_loader.hpp"
#include "../data/truedata_chain_loader.hpp"
#include "../data/vix_loader.hpp"
#include <array>
#include <format>
#include <spdlog/spdlog.h>

namespace alpha::backtest {

std::vector<TradeRecord>
BacktestRunner::run(const RunnerConfig& cfg, IStrategy& strategy) {
    using namespace std::chrono;

    // Load all spot data once up front
    auto spot_result = SpotLoader::load(cfg.spot_dir, cfg.underlying);
    if (!spot_result) {
        spdlog::error("BacktestRunner: SpotLoader failed: {}", spot_result.error().message);
        return {};
    }
    SpotLoader& spot = *spot_result;

    // Load VIX data — optional; if absent, VIX filter is bypassed
    std::optional<VixLoader> vix;
    if (auto vix_result = VixLoader::load(cfg.spot_dir); vix_result)
        vix = std::move(*vix_result);
    else
        spdlog::warn("BacktestRunner: VIX data not loaded ({}), VIX filter disabled",
                     vix_result.error().message);

    TrueDataChainLoader chain_loader{cfg.truedata_dir, cfg.underlying};

    const auto expiry_days = expiry_days_in_range(cfg.from_date, cfg.to_date);
    spdlog::info("BacktestRunner: {} expiry days  [{} → {}]",
                 expiry_days.size(),
                 std::format("{:%Y-%m-%d}", cfg.from_date),
                 std::format("{:%Y-%m-%d}", cfg.to_date));

    std::vector<TradeRecord> records;
    records.reserve(expiry_days.size());

    int   skipped         = 0;
    float prev_spot_close = 0.0f;

    for (const auto& expiry : expiry_days) {
        // Skip days with no spot data (holidays already excluded by expiry_calendar,
        // but data gaps can still exist)
        if (!spot.has_date(expiry)) {
            spdlog::debug("BacktestRunner: no spot data {} — skipping",
                          std::format("{:%Y-%m-%d}", expiry));
            ++skipped;
            continue;
        }

        auto chain_opt = chain_loader.load_day(expiry);
        if (!chain_opt) {
            spdlog::warn("BacktestRunner: chain load failed {}: {}",
                         std::format("{:%Y-%m-%d}", expiry), chain_opt.error().message);
            ++skipped;
            continue;
        }

        const auto    spot_bars = spot.bars_for(expiry);
        const int32_t lot_size  = nifty_lot_size_on(expiry);
        const float   spot_open = spot_bars.empty() ? 0.0f : spot_bars.front().open;
        DayContext ctx{expiry, lot_size, *chain_opt, spot_bars,
                       vix ? vix->daily_open(expiry)   : 0.0f,
                       vix ? vix->pct80_20d(expiry)    : 0.0f,
                       vix ? vix->iv_rank_252d(expiry) : 0.0f,
                       spot_open,
                       prev_spot_close};

        Portfolio          port;
        ExecutionSimulator sim{cfg.slippage_rate, cfg.min_slip_passive, cfg.min_slip_aggr};

        strategy.on_day_start(ctx);

        // Track worst unrealized P&L seen while a trade was open (MAE)
        float min_unrealized = 0.0f;

        BarMerger{ctx}.run([&](const BarEvent& bar) {
            // Sample unrealized P&L BEFORE on_bar so the stop-loss bar itself
            // is included in MAE (on_bar may close the trade on this same bar).
            if (port.has_open_trade()) {
                const auto& trade = port.current_trade();
                std::array<float, 4> marks;
                for (int i = 0; i < 4; ++i) {
                    const auto* rb = bar.latest_chain_bar(
                        trade.legs[i].strike, trade.legs[i].type);
                    marks[i] = rb ? rb->close : trade.legs[i].entry_price;
                }
                const float upnl = trade.unrealized_pnl(marks);
                if (upnl < min_unrealized) min_unrealized = upnl;
            }

            strategy.on_bar(bar, port, sim);
        });

        strategy.on_day_end(port, sim);

        const float day_vix = ctx.vix_open;

        auto& closed = port.closed_trades();
        if (closed.empty()) {
            // Strategy chose not to enter (e.g. VIX filter, no valid chain data)
            TradeRecord rec{};
            rec.expiry      = expiry;
            rec.exit_reason = ExitReason::no_entry;
            rec.vix_open    = day_vix;
            records.push_back(rec);
        } else {
            for (const auto& trade : closed) {
                const auto tb = tax_calc_.compute(trade);
                TradeRecord rec{};
                rec.expiry                = trade.expiry;
                rec.atm_strike            = trade.atm_strike;
                rec.wing_width            = trade.wing_width;
                rec.lot_size              = trade.lot_size;
                rec.entry_ts_ms           = trade.entry_ts_ms();
                rec.exit_ts_ms            = trade.exit_ts_ms();
                rec.exit_reason           = trade.exit_reason;
                rec.gross_pnl             = trade.gross_pnl();
                rec.taxes                 = tb.total();
                rec.net_pnl               = rec.gross_pnl - rec.taxes;
                rec.max_adverse_excursion = min_unrealized;
                rec.max_premium_collected = trade.max_premium_collected();
                rec.vix_open              = day_vix;
                rec.net_delta_entry       = trade.net_delta_entry;
                records.push_back(rec);

                const char* reason_str =
                    trade.exit_reason == ExitReason::stop_loss     ? "SL"  :
                    trade.exit_reason == ExitReason::profit_target ? "PT"  : "EOD";
                spdlog::info("  {} atm={:.0f} credit={:.0f} gross={:.0f} net={:.0f} mae={:.0f} [{}]",
                             std::format("{:%Y-%m-%d}", rec.expiry),
                             rec.atm_strike, rec.max_premium_collected,
                             rec.gross_pnl, rec.net_pnl,
                             rec.max_adverse_excursion, reason_str);
            }
        }
        if (!spot_bars.empty()) prev_spot_close = spot_bars.back().close;
        port.clear_closed();
    }

    spdlog::info("BacktestRunner: {} records  {} days skipped", records.size(), skipped);
    return records;
}

} // namespace alpha::backtest
