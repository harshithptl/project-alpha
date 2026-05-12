"""
Entry time sweep analysis for 0DTE NIFTY iron butterfly.

Reads trades.csv from each entry-time sweep run and compares:
  - Full period + train/test split
  - EV, Sharpe, win rate, SL rate, avg credit collected

Usage:
    python3 scripts/entry_analysis.py
    python3 scripts/entry_analysis.py data/backtest/sweep_entry
"""

import sys
from pathlib import Path
from lib.metrics import load_trades, discover_runs, core_metrics, TRAIN_CUTOFF

SWEEP_DIR = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/sweep_entry")

ENTRY_ORDER  = ["entry_9_30", "entry_10_00", "entry_10_15", "entry_10_30", "entry_11_00"]
ENTRY_LABELS = {
    "entry_9_30":  "09:30",
    "entry_10_00": "10:00",
    "entry_10_15": "10:15",
    "entry_10_30": "10:30",
    "entry_11_00": "11:00",
}


def metrics(trades: list[dict]) -> dict:
    m = core_metrics(trades)
    if not m:
        return {}
    active    = [t for t in trades if t["exit_reason"] != "no_entry"]
    sl_trades = [t for t in active if t["exit_reason"] == "stop_loss"]
    pt_trades = [t for t in active if t["exit_reason"] == "profit_target"]
    prems     = [float(t["max_premium"]) for t in active]
    m["sl_count"]   = len(sl_trades)
    m["sl_rate"]    = len(sl_trades) / m["n"]
    m["pt_count"]   = len(pt_trades)
    m["pt_rate"]    = len(pt_trades) / m["n"]
    m["avg_credit"] = sum(prems) / m["n"]
    return m


def print_table(title: str, rows: list[tuple[str, dict]]) -> None:
    if not rows:
        print(f"\n{title}\n  (no data)")
        return
    header = (
        f"{'Entry':<7} {'N':>5} {'EV':>8} {'TotalPnL':>10} "
        f"{'WinRate':>8} {'SL%':>5} {'PT%':>5} "
        f"{'AvgCredit':>10} {'Sharpe':>7} {'Sortino':>8} {'MaxDD':>9}"
    )
    sep = "-" * len(header)
    print(f"\n{title}")
    print(sep)
    print(header)
    print(sep)
    for label, m in rows:
        if not m:
            print(f"{label:<7}  (no trades)")
            continue
        print(
            f"{label:<7} "
            f"{m['n']:>5} "
            f"{m['ev']:>8.0f} "
            f"{m['total_pnl']:>10.0f} "
            f"{m['win_rate']*100:>7.1f}% "
            f"{m['sl_rate']*100:>4.0f}% "
            f"{m['pt_rate']*100:>4.0f}% "
            f"{m['avg_credit']:>10.0f} "
            f"{m['sharpe']:>7.2f} "
            f"{m['sortino']:>8.2f} "
            f"{m['max_dd']:>9.0f}"
        )
    print(sep)


def main():
    if not SWEEP_DIR.exists():
        print(f"Sweep directory not found: {SWEEP_DIR}")
        print("Run ./scripts/sweep_entry.sh first.")
        sys.exit(1)

    found = discover_runs(SWEEP_DIR, ENTRY_ORDER)
    if not found:
        print(f"No trades.csv files found under {SWEEP_DIR}")
        sys.exit(1)

    full_rows, train_rows, test_rows = [], [], []
    for tag, path in found:
        label  = ENTRY_LABELS.get(tag, tag)
        trades = load_trades(path)
        train  = [t for t in trades if t["expiry"] < TRAIN_CUTOFF]
        test   = [t for t in trades if t["expiry"] >= TRAIN_CUTOFF]
        full_rows.append((label,  metrics(trades)))
        train_rows.append((label, metrics(train)))
        test_rows.append((label,  metrics(test)))

    print_table("FULL PERIOD (2020 – Apr 2026)", full_rows)
    print_table("TRAIN  (2020 – 2022)",           train_rows)
    print_table("TEST   (2023 – Apr 2026)",        test_rows)

    print("\n--- Notes ---")
    print("Later entry → lower avg credit (less time value captured).")
    print("Earlier entry → wider spreads, noisier fills, more gamma time.")
    print("Look for the entry time where Sharpe peaks on TEST; AvgCredit shows premium tradeoff.")
    print(f"Train cutoff: {TRAIN_CUTOFF}")


if __name__ == "__main__":
    main()
