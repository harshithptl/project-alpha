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
import csv
import math
from pathlib import Path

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


def load(path):
    with open(path) as f:
        return list(csv.DictReader(f))


def metrics(trades):
    active = [t for t in trades if t["exit_reason"] != "no_entry"]
    if not active:
        return {}
    pnls   = [float(t["net_pnl"]) for t in active]
    n      = len(pnls)
    wins   = sum(1 for p in pnls if p > 0)
    total  = sum(pnls)
    mean   = total / n
    var    = sum((p - mean) ** 2 for p in pnls) / n
    dvar   = sum(p * p for p in pnls if p < 0) / n
    std    = math.sqrt(var)  if var  > 0 else 0.0
    dstd   = math.sqrt(dvar) if dvar > 0 else 0.0
    sharpe  = math.sqrt(52) * mean / std  if std  > 0 else 0.0
    sortino = math.sqrt(52) * mean / dstd if dstd > 0 else 0.0
    peak = cum = mdd = 0.0
    for p in pnls:
        cum += p
        peak = max(peak, cum)
        mdd  = min(mdd, cum - peak)
    eod_n = sum(1 for t in active if t["exit_reason"] == "eod")
    return {
        "n": n, "wins": wins, "total": total, "ev": mean,
        "sharpe": sharpe, "sortino": sortino, "mdd": mdd, "eod_n": eod_n,
    }


def main():
    if not SWEEP_DIR.exists():
        print(f"Not found: {SWEEP_DIR}\nRun ./scripts/sweep_exit.sh first.")
        sys.exit(1)

    rows = []
    for tag in TAG_ORDER:
        p = SWEEP_DIR / tag / "trades.csv"
        if p.exists():
            rows.append((tag, load(p)))
    for d in sorted(SWEEP_DIR.iterdir()):
        if d.is_dir() and d.name not in TAG_ORDER:
            p = d / "trades.csv"
            if p.exists():
                rows.append((d.name, load(p)))

    if not rows:
        print(f"No results under {SWEEP_DIR}")
        sys.exit(1)

    # Build all metrics first, then set baseline to 14:00
    computed = []
    for tag, trades in rows:
        m = metrics(trades)
        computed.append((tag, m))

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
        ds = m["sharpe"] - baseline["sharpe"]
        dp = m["total"]  - baseline["total"]
        flag = "← baseline" if tag == "exit_14_00" else f"Sharpe {ds:+.2f}  P&L ₹{dp:+,.0f}"
        eod_pct = m["eod_n"] / m["n"] * 100
        print(f"  {label:<20} {m['n']:>4} {eod_pct:>4.0f}% {m['ev']:>7.0f}"
              f" ₹{m['total']:>10,.0f} {m['sharpe']:>7.2f}"
              f" {m['sortino']:>8.2f} ₹{m['mdd']:>9,.0f}  {flag}")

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
