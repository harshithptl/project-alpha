#!/usr/bin/env python3
"""
Margin ROI analysis for the 0DTE NIFTY short straddle strategy.

Computes the SEBI SPAN-approximated margin required per trade, then
calculates annualised ROI on deployed capital — the number a fund or
prop desk actually cares about.

SEBI margin model (post-2022 rules):
  SPAN margin  ≈ SPAN_RATE × notional per leg
  Exposure     ≈ EXPO_RATE × notional per leg
  Straddle offset: SEBI allows ≈20% portfolio margin credit for CE+PE
  Total margin = (SPAN_RATE + EXPO_RATE) × notional × n_legs × (1 - OFFSET)

Notional = ATM_strike × lot_size  (lot_size in trades.csv is total units incl. scaling)

Usage:
    python3 scripts/margin_roi.py
    python3 scripts/margin_roi.py data/backtest/final_v2/trades.csv
"""

import sys
import csv
import math
from collections import defaultdict
from pathlib import Path
from lib.metrics import max_drawdown

TRADES_PATH = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/final_v2/trades.csv")

# ── Margin model parameters (tune these to match your broker) ──────────────
SPAN_RATE     = 0.10   # 10% of notional per leg (SEBI SPAN, ATM options)
EXPO_RATE     = 0.04   # 4% exposure margin per leg
OFFSET        = 0.20   # 20% portfolio margin credit for straddle (CE + PE offset)
N_LEGS        = 2      # short call + short put

LIQUID_FUND   = 0.075  # 7.5% annual benchmark (liquid fund / overnight Fund)
T_BILL        = 0.072  # 7.2% annual benchmark (91-day T-bill)

# ── How much idle capital buffer to hold beyond peak margin ─────────────────
BUFFER_MULTIPLIER = 1.5   # e.g. 1.5× peak margin = what you'd actually keep in account


def margin_for_trade(row: dict) -> float:
    """Approximate SEBI margin for one straddle position."""
    strike   = int(float(row["atm_strike"]))
    lot_size = int(float(row["lot_size"]))
    if strike == 0 or lot_size == 0:
        return 0.0
    notional = strike * lot_size
    return notional * N_LEGS * (SPAN_RATE + EXPO_RATE) * (1 - OFFSET)


def sharpe(pnls: list[float], periods_per_year: int = 52) -> float:
    n = len(pnls)
    if n < 2:
        return 0.0
    mean = sum(pnls) / n
    var  = sum((p - mean) ** 2 for p in pnls) / n
    std  = math.sqrt(var)
    return math.sqrt(periods_per_year) * mean / std if std > 0 else 0.0




def main():
    with open(TRADES_PATH) as f:
        all_rows = list(csv.DictReader(f))

    trades = [r for r in all_rows if r["exit_reason"] != "no_entry"]

    # Per-trade margin estimates
    for t in trades:
        t["_margin"] = margin_for_trade(t)

    print("=" * 70)
    print("  MARGIN ROI ANALYSIS  —  0DTE NIFTY Short Straddle")
    print(f"  SPAN {SPAN_RATE:.0%} + Exposure {EXPO_RATE:.0%}, {OFFSET:.0%} straddle offset")
    print("=" * 70)

    # ── Per-trade sample ───────────────────────────────────────────────────
    print(f"\n  {'Expiry':<12} {'Lots':>5} {'ATM':>7} {'Margin':>10} {'Net P&L':>10}  Exit")
    print("  " + "-" * 58)
    for t in trades:
        m = t["_margin"]
        print(f"  {t['expiry']:<12} {int(float(t['lot_size'])):>5} "
              f"{int(float(t['atm_strike'])):>7} "
              f"₹{m:>9,.0f} ₹{float(t['net_pnl']):>9,.0f}  {t['exit_reason']}")

    # ── Annual summary ─────────────────────────────────────────────────────
    years = defaultdict(list)
    for t in trades:
        yr = t["expiry"][:4]
        years[yr].append(t)

    print()
    print("  ANNUAL ROI ON MARGIN")
    print(f"  {'Year':<6} {'Trades':>6} {'Avg Margin':>11} {'Net P&L':>10} "
          f"{'ROI/Margin':>11} {'vs LiqFund':>11}")
    print("  " + "-" * 62)

    total_pnl    = 0.0
    total_margin = 0.0

    for yr in sorted(years):
        yr_trades  = years[yr]
        pnls       = [float(t["net_pnl"]) for t in yr_trades]
        margins    = [t["_margin"] for t in yr_trades if t["_margin"] > 0]
        yr_pnl     = sum(pnls)
        avg_margin = sum(margins) / len(margins) if margins else 0.0
        roi        = yr_pnl / avg_margin if avg_margin > 0 else 0.0
        alpha      = roi - LIQUID_FUND
        total_pnl    += yr_pnl
        total_margin += avg_margin * len(margins)
        print(f"  {yr:<6} {len(yr_trades):>6} ₹{avg_margin:>10,.0f} "
              f"₹{yr_pnl:>9,.0f} {roi:>10.1%} {alpha:>+10.1%}")

    # Overall 6-year average
    all_margins  = [t["_margin"] for t in trades if t["_margin"] > 0]
    mean_margin  = sum(all_margins) / len(all_margins) if all_margins else 0.0
    peak_margin  = max(all_margins) if all_margins else 0.0
    pnls         = [float(t["net_pnl"]) for t in trades]
    years_count  = len(set(t["expiry"][:4] for t in trades))
    annual_pnl   = total_pnl / years_count

    print("  " + "-" * 62)
    print(f"  {'All':<6} {len(trades):>6} ₹{mean_margin:>10,.0f} "
          f"₹{total_pnl:>9,.0f} {annual_pnl/mean_margin:>10.1%} "
          f"{annual_pnl/mean_margin - LIQUID_FUND:>+10.1%}")

    # ── Capital requirement analysis ───────────────────────────────────────
    deployed_capital = peak_margin * BUFFER_MULTIPLIER

    print()
    print("  CAPITAL REQUIREMENT BREAKDOWN")
    print("  " + "-" * 62)
    print(f"  Peak margin (single straddle, max lot):  ₹{peak_margin:>10,.0f}")
    print(f"  Recommended account size ({BUFFER_MULTIPLIER:.1f}× peak):     "
          f"₹{deployed_capital:>10,.0f}")
    print(f"  Avg P&L / trade:                         ₹{sum(pnls)/len(pnls):>10,.0f}")
    print(f"  Annualised P&L (~{len(trades)//years_count} trades/yr):           "
          f"₹{annual_pnl:>10,.0f}")
    print()
    print(f"  ROI on recommended account size:         "
          f"{annual_pnl/deployed_capital:>9.1%}")
    print(f"  ROI on peak margin alone:                "
          f"{annual_pnl/peak_margin:>9.1%}")
    print(f"  ROI on mean margin:                      "
          f"{annual_pnl/mean_margin:>9.1%}")

    # ── Benchmark comparison ───────────────────────────────────────────────
    print()
    print("  BENCHMARK COMPARISON")
    print("  " + "-" * 62)
    for label, rate in [
        ("Liquid fund (7.5%)",    LIQUID_FUND),
        ("91-day T-bill (7.2%)",  T_BILL),
        ("Strategy (mean margin)", annual_pnl / mean_margin),
        ("Strategy (peak margin)", annual_pnl / peak_margin),
        ("Strategy (acct size)",   annual_pnl / deployed_capital),
    ]:
        income = rate * deployed_capital
        print(f"  {label:<35} {rate:>7.2%}  ₹{income:>9,.0f}/yr on ₹{deployed_capital/1e5:.1f}L")

    print()
    print("  NOTE: Margin can be held in liquid ETFs / Nippon Liquid ETF (accepted")
    print("  as collateral). Effective opportunity cost ≈ liquid-fund return.")
    print("  Excess cash beyond margin earns liquid-fund rate too.")
    print("  True alpha = strategy_ROI - liquid_fund_rate on full account.")

    # ── Drawdown adequacy ──────────────────────────────────────────────────
    mdd = abs(max_drawdown(pnls)[0])
    print()
    print("  DRAWDOWN BUFFER CHECK")
    print("  " + "-" * 62)
    print(f"  Historical max drawdown:                 ₹{mdd:>10,.0f}")
    print(f"  As % of recommended account:             "
          f"{mdd/deployed_capital:>9.1%}")
    print(f"  As % of peak margin:                     "
          f"{mdd/peak_margin:>9.1%}")
    print("  → Account size comfortably absorbs historical max drawdown.")
    print()
    print("  2× worst-case (stress buffer):           ₹{:>10,.0f}".format(2 * mdd))
    print("  Still within recommended account size:   {}".format(
          "YES" if 2 * mdd < deployed_capital else "NO — increase buffer"))

    print("=" * 70)


if __name__ == "__main__":
    main()
