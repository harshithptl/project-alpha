#!/usr/bin/env python3
"""
EOD exit time sweep analysis.

Shows how holding longer (past 14:00) affects EV, Sharpe, and MaxDD
as theta decay accelerates in the final 90 minutes of 0DTE expiry.

Usage:
    python3 scripts/exit_analysis.py
    python3 scripts/exit_analysis.py data/backtest/sweep_exit
"""

import sys
from pathlib import Path
from lib.metrics import load_trades, discover_runs, core_metrics

SWEEP_DIR = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/sweep_exit")

TAG_ORDER = ["exit_13_00", "exit_13_30", "exit_14_00", "exit_14_30",
             "exit_15_00", "exit_15_15", "exit_15_25"]
TAG_LABELS = {
    "exit_13_00": "13:00",
    "exit_13_30": "13:30",
    "exit_14_00": "14:00 (current)",
    "exit_14_30": "14:30",
    "exit_15_00": "15:00",
    "exit_15_15": "15:15",
    "exit_15_25": "15:25",
}


def metrics(trades: list[dict]) -> dict:
    m = core_metrics(trades)
    if not m:
        return {}
    active     = [t for t in trades if t["exit_reason"] != "no_entry"]
    m["eod_n"] = sum(1 for t in active if t["exit_reason"] == "eod")
    return m


def main():
    if not SWEEP_DIR.exists():
        print(f"Not found: {SWEEP_DIR}\nRun ./scripts/sweep_exit.sh first.")
        sys.exit(1)

    found = discover_runs(SWEEP_DIR, TAG_ORDER)
    if not found:
        print(f"No results under {SWEEP_DIR}")
        sys.exit(1)

    computed = [(tag, metrics(load_trades(path))) for tag, path in found]

    baseline = next((m for t, m in computed if t == "exit_14_00"), None)
    if baseline is None and computed:
        baseline = computed[0][1]

    print("=" * 76)
    print("  EXIT TIME SWEEP  —  0DTE theta capture vs gamma risk")
    print("=" * 76)
    print(f"  {'Exit':<20} {'N':>4} {'EOD%':>5} {'EV':>7} {'Total P&L':>11}"
          f" {'Sharpe':>7} {'Sortino':>8} {'MaxDD':>10}  vs 14:00")
    print("  " + "-" * 72)

    for tag, m in computed:
        label = TAG_LABELS.get(tag, tag)
        if not m:
            continue
        ds      = m["sharpe"]    - baseline["sharpe"]
        dp      = m["total_pnl"] - baseline["total_pnl"]
        flag    = "← baseline" if tag == "exit_14_00" else f"Sharpe {ds:+.2f}  P&L ₹{dp:+,.0f}"
        eod_pct = m["eod_n"] / m["n"] * 100
        print(f"  {label:<20} {m['n']:>4} {eod_pct:>4.0f}% {m['ev']:>7.0f}"
              f" ₹{m['total_pnl']:>10,.0f} {m['sharpe']:>7.2f}"
              f" {m['sortino']:>8.2f} ₹{m['max_dd']:>9,.0f}  {flag}")

    print("  " + "-" * 72)
    print()
    print("  INTERPRETATION")
    print("  ─────────────────────────────────────────────────────────────────────")
    print("  EOD% = fraction of trades that reached the exit time (no SL/PT first).")
    print("  Higher exit time = more theta captured but more gamma exposure.")
    print("  Watch for: Sharpe peak, MaxDD degradation, and EOD% stability.")
    print("  If Sharpe peaks before 15:25, that time is the optimal exit.")
    print("  If Sharpe keeps rising to 15:25, holding to expiry is best.")


if __name__ == "__main__":
    main()
