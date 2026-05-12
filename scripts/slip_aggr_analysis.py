#!/usr/bin/env python3
"""
Aggressive slippage stress-test analysis.

Shows how Sharpe, P&L, and max-drawdown degrade as the aggressive fill
floor (used on SL and kill-switch exits) rises from ₹3 (baseline) to ₹20
(black-swan / gamma-squeeze proxy).

Usage:
    python3 scripts/slip_aggr_analysis.py
    python3 scripts/slip_aggr_analysis.py data/backtest/sweep_slip_aggr
"""

import sys
from pathlib import Path
from lib.metrics import load_trades, discover_runs, core_metrics

SWEEP_DIR = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/sweep_slip_aggr")

TAG_ORDER  = ["aggr_3_00", "aggr_5_00", "aggr_7_50", "aggr_10_00", "aggr_15_00", "aggr_20_00"]
TAG_LABELS = {
    "aggr_3_00":  "₹3  (baseline)",
    "aggr_5_00":  "₹5",
    "aggr_7_50":  "₹7.50",
    "aggr_10_00": "₹10",
    "aggr_15_00": "₹15 (stress)",
    "aggr_20_00": "₹20 (black-swan)",
}


def metrics(trades: list[dict]) -> dict:
    m = core_metrics(trades)
    if not m:
        return {}
    active   = [t for t in trades if t["exit_reason"] != "no_entry"]
    m["sl_n"] = sum(1 for t in active if t["exit_reason"] == "stop_loss")
    m["ks_n"] = sum(1 for t in active if t["exit_reason"] == "kill_switch")
    return m


def main():
    if not SWEEP_DIR.exists():
        print(f"Directory not found: {SWEEP_DIR}")
        print("Run ./scripts/sweep_slip_aggr.sh first.")
        sys.exit(1)

    found = discover_runs(SWEEP_DIR, TAG_ORDER)
    if not found:
        print(f"No trades.csv files under {SWEEP_DIR}")
        sys.exit(1)

    computed = [(tag, metrics(load_trades(path))) for tag, path in found]

    baseline_sharpe = None
    baseline_pnl    = None

    print("=" * 80)
    print("  AGGRESSIVE SLIPPAGE STRESS-TEST  (SL + kill-switch fills)")
    print("  All other parameters fixed to final_v2 config")
    print("=" * 80)
    print(f"  {'Aggr Slip':<22} {'N':>4} {'SL+KS':>5} {'EV':>7} {'Total P&L':>11} "
          f"{'Sharpe':>7} {'Sortino':>8} {'MaxDD':>10}  {'vs baseline'}")
    print("  " + "-" * 76)

    for tag, m in computed:
        label = TAG_LABELS.get(tag, tag)
        if not m:
            print(f"  {label:<22}  (no trades)")
            continue
        if baseline_sharpe is None:
            baseline_sharpe = m["sharpe"]
            baseline_pnl    = m["total_pnl"]
        ds        = m["sharpe"]    - baseline_sharpe
        dp        = m["total_pnl"] - baseline_pnl
        delta_str = f"Sharpe {ds:+.2f}  P&L ₹{dp:+,.0f}"
        print(f"  {label:<22} {m['n']:>4} {m['sl_n']+m['ks_n']:>5} "
              f"{m['ev']:>7.0f} ₹{m['total_pnl']:>10,.0f} "
              f"{m['sharpe']:>7.2f} {m['sortino']:>8.2f} "
              f"₹{m['max_dd']:>9,.0f}  {delta_str}")

    print("  " + "-" * 76)
    print()
    print("  INTERPRETATION")
    print("  ─────────────────────────────────────────────────────────────────────────")
    print("  SL+KS = number of stop-loss + kill-switch exits (the only aggressive fills).")
    print("  'vs baseline' = absolute change from ₹3.00 floor.")
    print()
    print("  With 3 SL exits over 6 years, incremental slippage cost per extra ₹1/unit:")
    print("  (rough: 3 exits × 2 legs × avg_lots × ₹1 extra)")

    for tag, path in found:
        trades    = load_trades(path)
        sl_trades = [t for t in trades if t["exit_reason"] in ("stop_loss", "kill_switch")]
        if sl_trades:
            avg_ls        = sum(int(t["lot_size"]) for t in sl_trades) / len(sl_trades)
            cost_per_rupee = len(sl_trades) * 2 * avg_ls
            print(f"  ≈ {len(sl_trades)} exits × 2 legs × {avg_ls:.0f} lots = "
                  f"₹{cost_per_rupee:,.0f} per ₹1 of extra aggressive slippage")
            break

    print()
    print("  STRUCTURAL PROTECTION AGAINST EXTREME SLIPPAGE")
    print("  ─────────────────────────────────────────────────────────────────────────")
    print("  1. Gap filter already eliminates the most dangerous entries (overnight gaps")
    print("     > 1.2%). March 2026 tariff shock: 4 weeks skipped automatically.")
    print("  2. Intraday events (circuit breakers, sudden news) are not filtered.")
    print("     For those, only adding OTM wings (iron butterfly) caps the max loss.")
    print("  3. Even at ₹20 slippage, total P&L impact is bounded by:")
    print("     (n_sl_exits × 2_legs × avg_lot_size × extra_slip_vs_baseline)")
    print("     — small relative to ₹96K total P&L from the EOD/PT wins.")


if __name__ == "__main__":
    main()
