# project-alpha

A production-grade C++26 quantitative trading engine for 0DTE NIFTY 50 weekly options.

Combines a Zerodha Kite Connect data pipeline with a high-performance backtesting engine. The backtest covers Jan 2020 – Apr 2026 (6+ years, 328 expiry days) using a short ATM straddle strategy with VIX and gap filters.

**Current status:** Backtesting complete. Paper trading phase. Capital target: ₹3.5L to go live.

---

## Strategy Summary

- **Instrument:** NIFTY 50 weekly 0DTE options (short ATM call + put)
- **Entry:** 9:30 AM IST on expiry day, if VIX ∈ [15, 27] and overnight gap ≤ 1.2%
- **Exit:** Stop loss (premium doubles), profit target (70% captured), or 2:00 PM forced exit
- **Result:** 65 trades, 76.9% win rate, Sharpe 1.24¹, ₹96,885 net P&L, max drawdown ₹10,749 (72-week recovery)

---

## Architecture

```
Data Sources                Engine                    Output
────────────────            ────────────────────      ──────────────────
TrueData (2020–Apr 2026) → BacktestRunner             trades.csv
  59K option CSVs          BarMerger (spot + chain)   summary.csv
  data/trueData/           IronButterflyStrategy  →   data/backtest/
                           ExecutionSimulator
Zerodha Kite Connect    →  (slippage + taxes)
  Daily chain pull                                     Analysis Scripts
  data/chains/         →   chains_to_truedata.py  →   bootstrap.py
  data/spot/               (format converter)          margin_roi.py
                                                        robustness grid
```

---

## Prerequisites

- macOS (arm64), Clang via Homebrew LLVM or Apple Clang 17+
- CMake ≥ 3.25, vcpkg
- A Kite Connect API subscription (₹500/month)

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
# Run full backtest (final_v2 config)
./build/alpha-ingest backtest \
  data/trueData data/spot 2020-01-02 2026-04-30 \
  0 1.00 0.005 data/backtest/final_v2 14:00 \
  27 15 0 0.70 0 9:30 0.75 3.00 10000 0 0.012 20

# Parameters:
#  truedata_dir  spot_dir  from  to
#  wing_width(0=straddle)  sl_pct  slip_rate  out_dir  exit_time
#  vix_cap  vix_floor  delta_target  profit_target_pct  pe_wing_extra  entry_time
#  min_slip_passive  min_slip_aggr  kill_switch_loss  min_credit  max_gap_pct  vix_lot_scale
```

### Parameter Sweeps

```bash
# Slippage stress-test (black swan scenario)
./scripts/sweep_slip_aggr.sh && python3 scripts/slip_aggr_analysis.py

# Exit time optimisation
./scripts/sweep_exit.sh && python3 scripts/exit_analysis.py

# Parameter robustness grid (5×5: VIX floor × gap threshold)
./scripts/sweep_robustness.sh && python3 scripts/robustness_analysis.py

# Bootstrap resampling (50k iterations)
python3 scripts/bootstrap.py data/backtest/final_v2/trades.csv
```

### Margin & Capital Analysis

```bash
# ROI on margin, CAGR, benchmark comparison
python3 scripts/margin_roi.py
```

### Data Pipeline

```bash
# Auth (once per trading day, before 9:15 AM IST)
./build/alpha-ingest auth

# Daily chain pull (automated via launchd)
./build/alpha-ingest sync-instruments
./build/alpha-ingest fetch-daily $(date +%Y-%m-%d)

# Convert daily chain data to TrueData format (after each expiry)
python3 scripts/chains_to_truedata.py 2026-05-12   # specific date
python3 scripts/chains_to_truedata.py --all         # all missing dates

# Extend spot/VIX history
./build/alpha-ingest spot-history NIFTY 2026-05-01 2026-05-12
./build/alpha-ingest spot-history VIX   2026-05-01 2026-05-12
```

### Daily Automation

Indian market closes 15:30 IST ≈ 06:00 EDT. A launchd agent fires at 09:15 AM local time Mon–Fri.

```bash
# One-time setup
cp scripts/com.projectalpha.daily.plist ~/Library/LaunchAgents/
launchctl load ~/Library/LaunchAgents/com.projectalpha.daily.plist

# Each morning after 06:00 EDT — interactive OAuth
./build/alpha-ingest auth
```

---

## Key Results

| Metric | Value |
|---|---|
| Period | Jan 2020 – Apr 2026 |
| Expiry weeks | 328 (65 traded, 263 filtered by VIX/gap) |
| Win rate | 76.9% |
| Total net P&L | ₹96,885 |
| Sharpe ratio¹ | 1.24 |
| Sortino ratio¹ | 2.64 |
| Max drawdown | ₹10,749 (72-week recovery) |
| EV / trade | ₹1,491 |

¹ Capital-deployed Sharpe: computed on the full 328-week P&L series (no-entry weeks contribute ₹0). Earlier figures (2.98 / 5.93) were per-trade and overstated by ~2.4× because they ignored the 263 idle weeks.

**Walk-forward (OOS 2024–2026):** 17 trades, 82.4% win rate — parameters held out-of-sample. (Sharpe to be recomputed on weekly series.)

**Parameter robustness:** 25/25 grid cells profitable across VIX floor [13–17] × gap [0.8–2.0%]. Not a sharp spike — a plateau. (Grid Sharpe values reflect updated weekly methodology.)

---

## Project Structure

```
src/
  backtest/
    data/           TrueData chain loader + spot loader
    engine/         BacktestRunner, BarMerger, ExecutionSimulator, lot size calendar
    strategy/       IronButterfly (short ATM straddle, 0DTE)
    position/       Leg, Trade, Portfolio
    metrics/        MetricsCalculator, TaxCalculator
    output/         ResultsWriter (trades.csv + summary.csv)
  zerodha/          Kite Connect: auth, fetcher, registry, spot
  truedata/         TrueData CSV parser (mmap + from_chars, parallel)
  main.cpp          CLI dispatcher

scripts/
  sweep_*.sh        Parameter sweep runners
  *_analysis.py     Sweep result analyzers
  bootstrap.py      50k-iteration resampler
  margin_roi.py     SEBI margin estimates + capital ROI
  chains_to_truedata.py   Kite chain CSV → TrueData format converter
  robustness_analysis.py  5×5 parameter grid analysis

data/               gitignored
  trueData/         59K TrueData CSVs (Jan 2020 – Apr 2026)
  chains/           Daily Kite chain pulls (May 2026+)
  spot/             NIFTY + VIX historical candle CSVs
  backtest/         Backtest output — trades.csv + summary.csv per run
  registry.db       Zerodha instrument token registry
```
