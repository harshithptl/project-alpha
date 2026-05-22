# project-alpha

A production-grade C++26 quantitative trading engine for 0DTE NIFTY 50 weekly options.

Combines a Zerodha Kite Connect data pipeline with a high-performance backtesting engine. The backtest covers Jan 2020 – May 2026 (6+ years, 333 expiry weeks) using a short ATM straddle strategy with VIX and overnight-gap filters.

**Status:** Backtesting complete · Paper trading active · Pre-live.
For research findings, methodology notes, and the deployment roadmap, see [TDD.md](TDD.md).

---

## Strategy Summary

- **Instrument:** NIFTY 50 weekly 0DTE options — short ATM straddle (CE + PE)
- **Entry:** 9:30 IST on expiry day · VIX ∈ [15, 27] · overnight gap ≤ 1.2% (vs previous trading day close)
- **Exit:** Stop loss (premium doubles), profit target (70% captured), kill switch (₹10K MTM), or 14:00 IST forced
- **Result (final_v4):** 146 trades, 71.9% win rate, Sharpe 0.82, ₹1,21,466 net P&L, MaxDD ₹35,285
- **Robustness:** 25/25 grid cells profitable across VIX floor [13–17] × gap [0.8%–2.0%]

---

## Architecture

```
Data Sources                Engine                    Output
────────────────            ────────────────────      ──────────────────
TrueData (2020 → May 2026) → BacktestRunner             trades.csv
  59K option CSVs            BarMerger (spot + chain)   summary.csv
  data/trueData/             IronButterflyStrategy  →   data/backtest/
                             ExecutionSimulator
Zerodha Kite Connect    →    (slippage + taxes)
  Daily chain pull                                       Analysis Scripts
  data/chains/         →     chains_to_truedata.py  →   bootstrap.py
  data/spot/                 (format converter)          margin_roi.py
                                                          robustness_analysis.py
```

---

## Prerequisites

- macOS (arm64), Clang via Homebrew LLVM or Apple Clang 17+
- CMake ≥ 3.25, vcpkg
- Kite Connect API subscription (₹500/month)

## Build

```bash
~/vcpkg/vcpkg install
cmake -B build \
  -DCMAKE_TOOLCHAIN_FILE=~/vcpkg/scripts/buildsystems/vcpkg.cmake \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## Setup

```bash
cp .env.example .env
# set KITE_API_KEY and KITE_API_SECRET
```

---

## Usage

### Backtesting

```bash
# Full backtest — final_v4 canonical config
./build/alpha-ingest backtest \
  data/trueData data/spot 2020-01-02 2026-05-12 \
  0 1.00 0.005 data/backtest/final_v4 14:00 \
  27 15 0 0.70 0 9:30 0.75 3.00 10000 0 0.012 20

# Parameter order:
#  truedata_dir  spot_dir  from  to
#  wing_width(0=straddle)  sl_pct  slip_rate  out_dir  exit_time
#  vix_cap  vix_floor  delta_target  profit_target_pct  pe_wing_extra  entry_time
#  min_slip_passive  min_slip_aggr  kill_switch_loss  min_credit  max_gap_pct  vix_lot_scale
```

### Parameter Sweeps & Analysis

```bash
# Robustness grid (5×5: VIX floor × gap threshold)
./scripts/sweep_robustness.sh && python3 scripts/robustness_analysis.py

# Exit time optimization
./scripts/sweep_exit.sh && python3 scripts/exit_analysis.py

# Slippage stress test
./scripts/sweep_slip_aggr.sh && python3 scripts/slip_aggr_analysis.py

# Bootstrap (10K resamples)
python3 scripts/bootstrap.py data/backtest/final_v4/trades.csv

# Margin ROI + capital analysis
python3 scripts/margin_roi.py
```

### Data Pipeline

```bash
# Auth (once per trading day, before 9:15 IST)
./build/alpha-ingest auth

# Daily chain pull (automated via launchd; see Daily Automation below)
./build/alpha-ingest sync-instruments
./build/alpha-ingest fetch-daily $(date +%Y-%m-%d)

# Convert daily Kite chain CSVs to TrueData format (after each expiry)
python3 scripts/chains_to_truedata.py 2026-05-12     # specific date
python3 scripts/chains_to_truedata.py --all          # all missing dates

# Extend spot/VIX history
./build/alpha-ingest spot-history NIFTY 2026-05-01 2026-05-12
./build/alpha-ingest spot-history VIX   2026-05-01 2026-05-12
```

### Daily Automation

```bash
# One-time setup — launchd fires at 09:15 IST Mon–Fri
cp scripts/com.projectalpha.daily.plist ~/Library/LaunchAgents/
launchctl load ~/Library/LaunchAgents/com.projectalpha.daily.plist

# Each morning before market open — interactive OAuth
./build/alpha-ingest auth
```

---

## Project Structure

```
src/
  backtest/
    data/           TrueData chain loader + spot loader
    engine/         BacktestRunner, BarMerger, ExecutionSimulator, calendars
    strategy/       IronButterfly (short ATM straddle, 0DTE)
    position/       Leg, Trade, Portfolio
    metrics/        MetricsCalculator, TaxCalculator
    output/         ResultsWriter (trades.csv + summary.csv)
  zerodha/          Kite Connect: auth, fetcher, registry, spot
  truedata/         TrueData CSV parser (mmap + from_chars, parallel)
  main.cpp          CLI dispatcher

scripts/
  lib/              Shared Python metrics + shell config
  sweep_*.sh        Parameter sweep runners
  *_analysis.py     Sweep result analyzers
  bootstrap.py      Bootstrap resampler (10K iterations)
  margin_roi.py     SEBI margin estimates + capital ROI
  chains_to_truedata.py   Kite chain CSV → TrueData format converter
  robustness_analysis.py  5×5 parameter grid analysis

data/               (gitignored)
  trueData/         59K TrueData CSVs
  chains/           Daily Kite chain pulls
  spot/             NIFTY + VIX historical candles
  backtest/         Engine output per run
  registry.db       Zerodha instrument token registry
```

---

## License

This repository is published for portfolio and review purposes. All rights reserved — see [LICENSE](LICENSE). No part may be copied, modified, redistributed, or used in production without prior written permission.

For licensing inquiries: harshithptl@gmail.com
