#!/usr/bin/env python3
"""Analyse kill-switch sweep results."""

import sys
import os
import csv

def load_summary(path):
    with open(path) as f:
        reader = csv.DictReader(f)
        return next(reader)

def main():
    base = sys.argv[1] if len(sys.argv) > 1 else "data/backtest/sweep_ks"
    dirs = sorted(d for d in os.listdir(base) if os.path.isdir(os.path.join(base, d)))

    header = f"{'KS (₹)':<12}{'Trades':>8}{'SL':>6}{'KS':>6}{'PT':>6}{'EOD':>6}{'Win%':>8}{'EV':>8}{'TotalPnL':>12}{'Sharpe':>8}{'MaxDD':>12}{'MaxDDDur':>10}"
    print(header)
    print("-" * len(header))

    for d in dirs:
        summary_path = os.path.join(base, d, "summary.csv")
        if not os.path.exists(summary_path):
            print(f"{d:<20}  (no summary.csv)")
            continue

        r = load_summary(summary_path)
        ks_label = d.replace("ks_", "").replace("_", ".")

        trades   = int(r["total_trades"])
        sl       = int(r["stop_loss_exits"])
        ks       = int(r.get("kill_switch_exits", 0))
        pt       = int(r["profit_target_exits"])
        eod      = int(r["eod_exits"])
        win_pct  = float(r["win_rate"]) * 100
        ev       = float(r["expected_value"])
        total    = float(r["total_pnl"])
        sharpe   = float(r["sharpe_ratio"])
        maxdd    = float(r["max_drawdown"])
        mddur    = int(r["max_drawdown_duration"])

        print(f"{ks_label:<12}{trades:>8}{sl:>6}{ks:>6}{pt:>6}{eod:>6}{win_pct:>7.1f}%{ev:>8.0f}{total:>12.0f}{sharpe:>8.2f}{maxdd:>12.0f}{mddur:>10}")

if __name__ == "__main__":
    main()
