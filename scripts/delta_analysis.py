#!/usr/bin/env python3
"""
Delta target sweep analysis for 0DTE NIFTY iron butterfly.

Reads trades.csv from each delta sweep run and compares:
  - Full period metrics
  - Train (2020-2022) vs test (2023-2026) split to catch overfitting

Usage:
    python3 scripts/delta_analysis.py
    python3 scripts/delta_analysis.py data/backtest/sweep   # custom sweep dir
"""

import sys
from pathlib import Path
from lib.metrics import load_trades, discover_runs, core_metrics, TRAIN_CUTOFF

SWEEP_DIR = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/sweep")

DELTA_ORDER = ["delta_0_05", "delta_0_08", "delta_0_10", "delta_0_12",
               "delta_0_15", "delta_0_20", "delta_0_25"]
DELTA_LABELS = {
    "delta_0_05": "0.05 (5δ)",
    "delta_0_08": "0.08 (8δ)",
    "delta_0_10": "0.10 (10δ)",
    "delta_0_12": "0.12 (12δ)",
    "delta_0_15": "0.15 (15δ)",
    "delta_0_20": "0.20 (20δ)",
    "delta_0_25": "0.25 (25δ)",
}


def metrics(trades: list[dict]) -> dict:
    m = core_metrics(trades)
    if not m:
        return {}
    active = [t for t in trades if t["exit_reason"] != "no_entry"]
    sl     = sum(1 for t in active if t["exit_reason"] == "stop_loss")
    wings  = [int(t["wing_width"]) for t in active if int(t["wing_width"]) > 0]
    m["sl_rate"]  = sl / m["n"]
    m["avg_wing"] = sum(wings) / len(wings) if wings else 0
    return m


def print_table(title: str, rows: list[tuple[str, dict]]) -> None:
    if not rows:
        print(f"\n{title}\n  (no data)")
        return
    header = (
        f"{'Delta':<12} {'N':>5} {'EV':>8} {'TotalPnL':>10} "
        f"{'WinRate':>8} {'SL%':>6} {'Sharpe':>7} {'Sortino':>8} "
        f"{'MaxDD':>9} {'DDDur':>6} {'AvgWing':>8}"
    )
    sep = "-" * len(header)
    print(f"\n{title}")
    print(sep)
    print(header)
    print(sep)
    for label, m in rows:
        if not m:
            print(f"{label:<12}  (no trades)")
            continue
        print(
            f"{label:<12} "
            f"{m['n']:>5} "
            f"{m['ev']:>8.0f} "
            f"{m['total_pnl']:>10.0f} "
            f"{m['win_rate']*100:>7.1f}% "
            f"{m['sl_rate']*100:>5.1f}% "
            f"{m['sharpe']:>7.2f} "
            f"{m['sortino']:>8.2f} "
            f"{m['max_dd']:>9.0f} "
            f"{int(m['max_dd_dur']):>6} "
            f"{m['avg_wing']:>8.0f}"
        )
    print(sep)


def main():
    if not SWEEP_DIR.exists():
        print(f"Sweep directory not found: {SWEEP_DIR}")
        print("Run ./scripts/sweep_delta.sh first.")
        sys.exit(1)

    found = discover_runs(SWEEP_DIR, DELTA_ORDER)
    if not found:
        print(f"No trades.csv files found under {SWEEP_DIR}")
        print("Run ./scripts/sweep_delta.sh first.")
        sys.exit(1)

    full_rows, train_rows, test_rows = [], [], []
    for tag, path in found:
        label  = DELTA_LABELS.get(tag, tag)
        trades = load_trades(path)
        train  = [t for t in trades if t["expiry"] < TRAIN_CUTOFF]
        test   = [t for t in trades if t["expiry"] >= TRAIN_CUTOFF]
        full_rows.append((label,  metrics(trades)))
        train_rows.append((label, metrics(train)))
        test_rows.append((label,  metrics(test)))

    print_table("FULL PERIOD (2020 – Apr 2026)", full_rows)
    print_table(f"TRAIN  (2020 – 2022)", train_rows)
    print_table(f"TEST   (2023 – Apr 2026)", test_rows)

    print("\n--- Notes ---")
    print("AvgWing = mean realized wing offset in index points (0 = fixed override, not delta-based).")
    print("DDDur   = longest consecutive streak of trades below prior equity peak.")
    print("Best delta = highest test Sharpe with AvgWing that makes structural sense.")
    print(f"Train cutoff: {TRAIN_CUTOFF}")


if __name__ == "__main__":
    main()
