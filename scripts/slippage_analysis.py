"""
Min-abs slippage floor sweep analysis for 0DTE NIFTY iron butterfly.

Reads trades.csv from each sweep run and shows how EV, Sharpe and MaxDD
degrade as the slippage floor rises from ₹0 (rate-only) to ₹5/unit.

Usage:
    python3 scripts/slippage_analysis.py
    python3 scripts/slippage_analysis.py data/backtest/sweep_slippage
"""

import sys
from pathlib import Path
from lib.metrics import load_trades, discover_runs, core_metrics, TRAIN_CUTOFF

SWEEP_DIR = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/sweep_slippage")

SLIP_ORDER  = ["passive_0", "passive_0_50", "passive_0_75", "passive_1_00",
               "passive_1_50", "passive_2_00"]
SLIP_LABELS = {
    "passive_0":    "₹0.00",
    "passive_0_50": "₹0.50",
    "passive_0_75": "₹0.75",
    "passive_1_00": "₹1.00",
    "passive_1_50": "₹1.50",
    "passive_2_00": "₹2.00",
}


def metrics(trades: list[dict]) -> dict:
    m = core_metrics(trades)
    if not m:
        return {}
    active     = [t for t in trades if t["exit_reason"] != "no_entry"]
    sl_trades  = [t for t in active if t["exit_reason"] == "stop_loss"]
    pt_trades  = [t for t in active if t["exit_reason"] == "profit_target"]
    eod_trades = [t for t in active if t["exit_reason"] == "eod"]
    credits    = [float(t["max_premium"]) for t in active
                  if t.get("max_premium") and t["max_premium"]]
    m["sl_pct"]     = len(sl_trades)  / m["n"]
    m["pt_pct"]     = len(pt_trades)  / m["n"]
    m["eod_pct"]    = len(eod_trades) / m["n"]
    m["avg_credit"] = sum(credits) / len(credits) if credits else 0
    return m


def print_table(title: str, rows: list[tuple[str, dict]]) -> None:
    if not rows:
        print(f"\n{title}\n  (no data)")
        return
    header = (
        f"{'MinSlip':<10} {'N':>5} {'EV':>8} {'TotalPnL':>10} "
        f"{'WinRate':>8} {'SL%':>5} {'PT%':>5} {'EOD%':>5} "
        f"{'AvgCredit':>10} {'Sharpe':>7} {'Sortino':>8} {'MaxDD':>10}"
    )
    sep = "-" * len(header)
    print(f"\n{title}")
    print(sep)
    print(header)
    print(sep)
    for label, m in rows:
        if not m:
            print(f"{label:<10}  (no trades)")
            continue
        print(
            f"{label:<10} "
            f"{m['n']:>5} "
            f"{m['ev']:>8.0f} "
            f"{m['total_pnl']:>10.0f} "
            f"{m['win_rate']*100:>7.1f}% "
            f"{m['sl_pct']*100:>4.0f}% "
            f"{m['pt_pct']*100:>4.0f}% "
            f"{m['eod_pct']*100:>4.0f}% "
            f"{m['avg_credit']:>10.0f} "
            f"{m['sharpe']:>7.2f} "
            f"{m['sortino']:>8.2f} "
            f"{m['max_dd']:>10.0f}"
        )
    print(sep)


def main():
    if not SWEEP_DIR.exists():
        print(f"Sweep directory not found: {SWEEP_DIR}")
        print("Run ./scripts/sweep_slippage.sh first.")
        sys.exit(1)

    found = discover_runs(SWEEP_DIR, SLIP_ORDER)
    if not found:
        print(f"No trades.csv files found under {SWEEP_DIR}")
        sys.exit(1)

    full_rows, train_rows, test_rows = [], [], []
    for tag, path in found:
        label  = SLIP_LABELS.get(tag, tag)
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
    print("MinSlip    = passive fill floor (₹/unit) for entry, PT, and EOD exits.")
    print("Aggressive floor (SL exits) is fixed at ₹3.00 across all runs.")
    print("₹0.00      = pure rate-based model (0.5% × quote) for passive fills.")
    print("Passive fills: limit order near midpoint.  Aggressive: market order at SL.")
    print("Look for where Sharpe degrades past 1.0 on TEST to find the realistic floor.")
    print(f"Train cutoff: {TRAIN_CUTOFF}")


if __name__ == "__main__":
    main()
