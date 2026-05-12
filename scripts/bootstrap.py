#!/usr/bin/env python3
"""
Bootstrap resampling analysis on backtest trade P&Ls.
Gives the real distribution of outcomes — not just the single point estimate.

Usage: python3 scripts/bootstrap.py [trades_csv] [n_sims]
"""

import sys
import csv
import math
import random

def load_trades(path):
    pnls = []
    with open(path) as f:
        for r in csv.DictReader(f):
            if r["exit_reason"] == "no_entry":
                continue
            pnls.append(float(r["net_pnl"]))
    return pnls

def sharpe(pnls, periods_per_year=52):
    n = len(pnls)
    if n < 2:
        return 0.0
    mean = sum(pnls) / n
    var  = sum((p - mean) ** 2 for p in pnls) / n
    std  = math.sqrt(var)
    return (math.sqrt(periods_per_year) * mean / std) if std > 0 else 0.0

def max_drawdown(pnls):
    peak = cum = 0.0
    worst = 0.0
    for p in pnls:
        cum += p
        if cum > peak:
            peak = cum
        dd = cum - peak
        if dd < worst:
            worst = dd
    return worst

def percentile(data, pct):
    data = sorted(data)
    idx  = (len(data) - 1) * pct / 100
    lo, hi = int(idx), min(int(idx) + 1, len(data) - 1)
    return data[lo] + (data[hi] - data[lo]) * (idx - lo)

def run_bootstrap(pnls, n_sims=10_000, seed=42):
    random.seed(seed)
    n = len(pnls)

    # --- Full-history resample (same n trades as actual) ---
    full_sharpes, full_pnls, full_mdd, full_winrates = [], [], [], []

    # --- 1-year simulation (~11 trades, the actual annual frequency) ---
    trades_per_year = round(n / 6)   # 65 trades over 6 years ≈ 11/yr
    yr_pnls, yr_sharpes, yr_mdd = [], [], []
    losing_years = 0

    for _ in range(n_sims):
        # Full history
        sample = random.choices(pnls, k=n)
        full_sharpes.append(sharpe(sample))
        full_pnls.append(sum(sample))
        full_mdd.append(max_drawdown(sample))
        full_winrates.append(sum(1 for p in sample if p > 0) / n)

        # 1-year slice
        yr = random.choices(pnls, k=trades_per_year)
        yr_pnl = sum(yr)
        yr_pnls.append(yr_pnl)
        yr_sharpes.append(sharpe(yr))
        yr_mdd.append(max_drawdown(yr))
        if yr_pnl < 0:
            losing_years += 1

    return {
        "full_sharpes":  full_sharpes,
        "full_pnls":     full_pnls,
        "full_mdd":      full_mdd,
        "full_winrates": full_winrates,
        "yr_pnls":       yr_pnls,
        "yr_sharpes":    yr_sharpes,
        "yr_mdd":        yr_mdd,
        "losing_years":  losing_years / n_sims,
        "trades_per_year": trades_per_year,
        "n_sims":        n_sims,
    }

def report(pnls, res):
    n = len(pnls)
    actual_sharpe = sharpe(pnls)
    actual_pnl    = sum(pnls)
    actual_mdd    = max_drawdown(pnls)
    actual_wr     = sum(1 for p in pnls if p > 0) / n

    print("=" * 60)
    print(f"  Bootstrap Analysis  ({res['n_sims']:,} simulations)")
    print("=" * 60)
    print(f"  Input trades : {n}  (≈{res['trades_per_year']}/yr)")
    print(f"  Actual Sharpe: {actual_sharpe:.2f}")
    print(f"  Actual PnL   : ₹{actual_pnl:,.0f}")
    print(f"  Actual MaxDD : ₹{actual_mdd:,.0f}")
    print(f"  Actual WinRate: {actual_wr:.1%}")
    print()

    # --- Full history distribution ---
    print("─" * 60)
    print("  FULL-HISTORY RESAMPLE  (same trade count as backtest)")
    print("─" * 60)
    print(f"  {'Metric':<18}  {'P5':>8}  {'P25':>8}  {'P50':>8}  {'P75':>8}  {'P95':>8}")
    print(f"  {'─'*18}  {'─'*8}  {'─'*8}  {'─'*8}  {'─'*8}  {'─'*8}")

    for label, data, fmt in [
        ("Sharpe",   res["full_sharpes"], ".2f"),
        ("Total PnL (₹)", res["full_pnls"],    ",.0f"),
        ("MaxDD (₹)",     res["full_mdd"],     ",.0f"),
        ("Win rate",      res["full_winrates"], ".1%"),
    ]:
        row = [percentile(data, p) for p in [5, 25, 50, 75, 95]]
        if fmt == ".1%":
            vals = [f"{v:.1%}" for v in row]
        elif fmt == ".2f":
            vals = [f"{v:.2f}" for v in row]
        else:
            vals = [f"₹{v:,.0f}" for v in row]
        print(f"  {label:<18}  {vals[0]:>8}  {vals[1]:>8}  {vals[2]:>8}  {vals[3]:>8}  {vals[4]:>8}")

    print()

    # --- 1-year simulation ---
    print("─" * 60)
    print(f"  1-YEAR SIMULATION  ({res['trades_per_year']} trades sampled)")
    print("─" * 60)
    print(f"  {'Metric':<18}  {'P5':>8}  {'P25':>8}  {'P50':>8}  {'P75':>8}  {'P95':>8}")
    print(f"  {'─'*18}  {'─'*8}  {'─'*8}  {'─'*8}  {'─'*8}  {'─'*8}")

    for label, data, fmt in [
        ("Annual PnL (₹)", res["yr_pnls"],    ",.0f"),
        ("Annual Sharpe",  res["yr_sharpes"], ".2f"),
        ("MaxDD (₹)",      res["yr_mdd"],     ",.0f"),
    ]:
        row = [percentile(data, p) for p in [5, 25, 50, 75, 95]]
        if fmt == ".2f":
            vals = [f"{v:.2f}" for v in row]
        else:
            vals = [f"₹{v:,.0f}" for v in row]
        print(f"  {label:<18}  {vals[0]:>8}  {vals[1]:>8}  {vals[2]:>8}  {vals[3]:>8}  {vals[4]:>8}")

    print()
    print("─" * 60)
    print(f"  Probability of a losing year    : {res['losing_years']:.1%}")

    # Drawdown exceedance
    for threshold in [10_000, 20_000, 30_000]:
        prob = sum(1 for d in res["yr_mdd"] if d < -threshold) / res["n_sims"]
        print(f"  P(annual MaxDD > ₹{threshold:,})  : {prob:.1%}")

    print()
    print("─" * 60)
    print("  WHAT THIS MEANS")
    print("─" * 60)
    med_yr_pnl    = percentile(res["yr_pnls"], 50)
    p5_yr_pnl     = percentile(res["yr_pnls"], 5)
    med_sharpe    = percentile(res["full_sharpes"], 50)
    p5_sharpe     = percentile(res["full_sharpes"], 5)
    p95_sharpe    = percentile(res["full_sharpes"], 95)
    med_mdd       = percentile(res["yr_mdd"], 50)
    p95_mdd       = percentile(res["yr_mdd"], 95)

    print(f"  Median year   : ₹{med_yr_pnl:,.0f} profit")
    print(f"  Bad year (P5) : ₹{p5_yr_pnl:,.0f}")
    print(f"  Sharpe range  : {p5_sharpe:.2f} – {p95_sharpe:.2f}  (90% CI)")
    print(f"  Typical MaxDD : ₹{abs(med_mdd):,.0f}  |  Tail MaxDD (P95): ₹{abs(p95_mdd):,.0f}")
    print("=" * 60)

def main():
    path   = sys.argv[1] if len(sys.argv) > 1 else "data/backtest/final_v2/trades.csv"
    n_sims = int(sys.argv[2]) if len(sys.argv) > 2 else 10_000

    pnls = load_trades(path)
    print(f"\nLoaded {len(pnls)} trades from {path}")

    res = run_bootstrap(pnls, n_sims)
    report(pnls, res)

if __name__ == "__main__":
    main()
