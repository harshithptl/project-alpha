#!/usr/bin/env python3
"""
Bootstrap resampling analysis on backtest trade P&Ls.
Gives the real distribution of outcomes — not just the single point estimate.

Usage: python3 scripts/bootstrap.py [trades_csv] [n_sims]
"""

import sys
import random
from lib.metrics import load_trades, sharpe, max_drawdown, percentile

PERIODS_PER_YEAR = 52


def _weekly_series(sampled_trades: list[float], total_weeks: int) -> list[float]:
    """Embed sampled trades in a zero-padded weekly series for correct annualisation."""
    zeros = [0.0] * (total_weeks - len(sampled_trades))
    return sampled_trades + zeros


def run_bootstrap(pnls: list[float], total_weeks: int,
                  n_sims: int = 10_000, seed: int = 42) -> dict:
    """
    pnls        — P&Ls of the actual trades (no-entry rows excluded).
    total_weeks — total expiry-week slots in the backtest (traded + skipped).
                  Used to correctly embed resampled trades in the weekly series
                  so Sharpe is annualised over actual calendar time.
    """
    random.seed(seed)
    n = len(pnls)
    weeks_per_year = round(total_weeks / 6)   # ≈ 52–55

    full_sharpes, full_pnls, full_mdd, full_winrates = [], [], [], []

    trades_per_year = round(n / 6)   # ≈ 11 actual trades/yr
    yr_total_weeks  = round(total_weeks / 6)
    yr_pnls, yr_sharpes, yr_mdd = [], [], []
    losing_years = 0

    for _ in range(n_sims):
        # Full-history resample: same trade count, embedded in full weekly series
        sample  = random.choices(pnls, k=n)
        weekly  = _weekly_series(sample, total_weeks)
        full_sharpes.append(sharpe(weekly))
        full_pnls.append(sum(sample))
        full_mdd.append(max_drawdown(weekly)[0])
        full_winrates.append(sum(1 for p in sample if p > 0) / n)

        # 1-year slice: resample ~11 trades embedded in ~52 weekly slots
        yr       = random.choices(pnls, k=trades_per_year)
        yr_wkly  = _weekly_series(yr, yr_total_weeks)
        yr_pnl   = sum(yr)
        yr_pnls.append(yr_pnl)
        yr_sharpes.append(sharpe(yr_wkly))
        yr_mdd.append(max_drawdown(yr_wkly)[0])
        if yr_pnl < 0:
            losing_years += 1

    return {
        "full_sharpes":    full_sharpes,
        "full_pnls":       full_pnls,
        "full_mdd":        full_mdd,
        "full_winrates":   full_winrates,
        "yr_pnls":         yr_pnls,
        "yr_sharpes":      yr_sharpes,
        "yr_mdd":          yr_mdd,
        "losing_years":    losing_years / n_sims,
        "trades_per_year": trades_per_year,
        "n_sims":          n_sims,
    }


def report(pnls: list[float], total_weeks: int, res: dict) -> None:
    n             = len(pnls)
    weekly        = _weekly_series(pnls, total_weeks)
    actual_sharpe = sharpe(weekly)
    actual_pnl    = sum(pnls)
    actual_mdd    = max_drawdown(weekly)[0]
    actual_wr     = sum(1 for p in pnls if p > 0) / n

    print("=" * 60)
    print(f"  Bootstrap Analysis  ({res['n_sims']:,} simulations)")
    print("=" * 60)
    print(f"  Input trades  : {n}  (≈{res['trades_per_year']}/yr)")
    print(f"  Total weeks   : {total_weeks}  (traded + skipped)")
    print(f"  Actual Sharpe : {actual_sharpe:.2f}  (capital-deployed, weekly series)")
    print(f"  Actual PnL    : ₹{actual_pnl:,.0f}")
    print(f"  Actual MaxDD  : ₹{actual_mdd:,.0f}")
    print(f"  Actual WinRate: {actual_wr:.1%}  (on traded weeks only)")
    print()

    print("─" * 60)
    print("  FULL-HISTORY RESAMPLE  (same trade count as backtest)")
    print("─" * 60)
    print(f"  {'Metric':<18}  {'P5':>8}  {'P25':>8}  {'P50':>8}  {'P75':>8}  {'P95':>8}")
    print(f"  {'─'*18}  {'─'*8}  {'─'*8}  {'─'*8}  {'─'*8}  {'─'*8}")

    for label, data, fmt in [
        ("Sharpe",        res["full_sharpes"],  ".2f"),
        ("Total PnL (₹)", res["full_pnls"],     ",.0f"),
        ("MaxDD (₹)",     res["full_mdd"],      ",.0f"),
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
        vals = ([f"{v:.2f}" for v in row] if fmt == ".2f"
                else [f"₹{v:,.0f}" for v in row])
        print(f"  {label:<18}  {vals[0]:>8}  {vals[1]:>8}  {vals[2]:>8}  {vals[3]:>8}  {vals[4]:>8}")

    print()
    print("─" * 60)
    print(f"  Probability of a losing year    : {res['losing_years']:.1%}")

    for threshold in [10_000, 20_000, 30_000]:
        prob = sum(1 for d in res["yr_mdd"] if d < -threshold) / res["n_sims"]
        print(f"  P(annual MaxDD > ₹{threshold:,})  : {prob:.1%}")

    print()
    print("─" * 60)
    print("  WHAT THIS MEANS")
    print("─" * 60)
    med_yr_pnl = percentile(res["yr_pnls"],     50)
    p5_yr_pnl  = percentile(res["yr_pnls"],     5)
    p5_sharpe  = percentile(res["full_sharpes"], 5)
    p95_sharpe = percentile(res["full_sharpes"], 95)
    med_mdd    = percentile(res["yr_mdd"],       50)
    p95_mdd    = percentile(res["yr_mdd"],       95)

    print(f"  Median year   : ₹{med_yr_pnl:,.0f} profit")
    print(f"  Bad year (P5) : ₹{p5_yr_pnl:,.0f}")
    print(f"  Sharpe range  : {p5_sharpe:.2f} – {p95_sharpe:.2f}  (90% CI)")
    print(f"  Typical MaxDD : ₹{abs(med_mdd):,.0f}  |  Tail MaxDD (P95): ₹{abs(p95_mdd):,.0f}")
    print("=" * 60)


def main():
    path   = sys.argv[1] if len(sys.argv) > 1 else "data/backtest/final_v2/trades.csv"
    n_sims = int(sys.argv[2]) if len(sys.argv) > 2 else 10_000

    all_trades  = load_trades(path)
    total_weeks = len(all_trades)
    pnls        = [float(t["net_pnl"]) for t in all_trades if t["exit_reason"] != "no_entry"]
    print(f"\nLoaded {len(pnls)} trades + {total_weeks - len(pnls)} no-entry weeks from {path}")

    res = run_bootstrap(pnls, total_weeks, n_sims)
    report(pnls, total_weeks, res)


if __name__ == "__main__":
    main()
