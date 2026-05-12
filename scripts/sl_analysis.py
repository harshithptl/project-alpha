"""
Stop-loss sweep analysis for 0DTE NIFTY iron butterfly (5-delta wings).

Reads trades.csv from each SL sweep run and compares:
  - Full period + train/test split
  - SL hit rate, avg loss on SL days, avg loss on EOD days
  - Breakeven SL: at what threshold do tighter stops start hurting EV?

Usage:
    python3 scripts/sl_analysis.py
    python3 scripts/sl_analysis.py data/backtest/sweep_sl
"""

import sys
import csv
import math
from pathlib import Path

SWEEP_DIR = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/sweep_sl")
TRAIN_CUTOFF = "2023-01-01"

SL_ORDER  = ["sl_0_20", "sl_0_30", "sl_0_40", "sl_0_50", "sl_0_60", "sl_0_75", "sl_1_00"]
SL_LABELS = {
    "sl_0_20": "+20%",
    "sl_0_30": "+30%",
    "sl_0_40": "+40%",
    "sl_0_50": "+50%",
    "sl_0_60": "+60%",
    "sl_0_75": "+75%",
    "sl_1_00": "+100%",
}


def load_trades(path: Path) -> list[dict]:
    with open(path) as f:
        return list(csv.DictReader(f))


def metrics(trades: list[dict]) -> dict:
    active = [t for t in trades if t["exit_reason"] != "no_entry"]
    if not active:
        return {}

    pnls   = [float(t["net_pnl"]) for t in active]
    n      = len(pnls)
    wins   = sum(1 for p in pnls if p > 0)
    sl_trades = [t for t in active if t["exit_reason"] == "stop_loss"]
    eod_loss  = [float(t["net_pnl"]) for t in active
                 if t["exit_reason"] == "eod" and float(t["net_pnl"]) < 0]

    total = sum(pnls)
    mean  = total / n
    var   = sum((p - mean) ** 2 for p in pnls) / n
    dvar  = sum(p * p for p in pnls if p < 0) / n
    std   = math.sqrt(var)  if var  > 0 else 0
    dstd  = math.sqrt(dvar) if dvar > 0 else 0
    sharpe  = (52 ** 0.5) * mean / std  if std  > 0 else 0
    sortino = (52 ** 0.5) * mean / dstd if dstd > 0 else 0

    peak, cum, max_dd, streak, max_streak = 0.0, 0.0, 0.0, 0, 0
    for p in pnls:
        cum += p
        if cum >= peak:
            peak = cum; streak = 0
        else:
            streak += 1
            if streak > max_streak: max_streak = streak
        if cum - peak < max_dd: max_dd = cum - peak

    avg_sl_loss  = sum(float(t["net_pnl"]) for t in sl_trades) / len(sl_trades) if sl_trades else 0
    avg_eod_loss = sum(eod_loss) / len(eod_loss) if eod_loss else 0

    return {
        "n":           n,
        "ev":          mean,
        "total_pnl":   total,
        "win_rate":    wins / n,
        "sl_count":    len(sl_trades),
        "sl_rate":     len(sl_trades) / n,
        "avg_sl_loss": avg_sl_loss,
        "avg_eod_loss":avg_eod_loss,
        "sharpe":      sharpe,
        "sortino":     sortino,
        "max_dd":      max_dd,
        "max_dd_dur":  max_streak,
    }


def print_table(title: str, rows: list[tuple[str, dict]]) -> None:
    if not rows:
        print(f"\n{title}\n  (no data)")
        return
    header = (
        f"{'SL mult':<9} {'N':>5} {'EV':>8} {'TotalPnL':>10} "
        f"{'WinRate':>8} {'SL#':>5} {'SL%':>6} {'AvgSLLoss':>10} {'AvgEODLoss':>11} "
        f"{'Sharpe':>7} {'MaxDD':>9} {'DDDur':>6}"
    )
    sep = "-" * len(header)
    print(f"\n{title}")
    print(sep)
    print(header)
    print(sep)
    for label, m in rows:
        if not m:
            print(f"{label:<9}  (no trades)")
            continue
        print(
            f"{label:<9} "
            f"{m['n']:>5} "
            f"{m['ev']:>8.0f} "
            f"{m['total_pnl']:>10.0f} "
            f"{m['win_rate']*100:>7.1f}% "
            f"{m['sl_count']:>5} "
            f"{m['sl_rate']*100:>5.1f}% "
            f"{m['avg_sl_loss']:>10.0f} "
            f"{m['avg_eod_loss']:>11.0f} "
            f"{m['sharpe']:>7.2f} "
            f"{m['max_dd']:>9.0f} "
            f"{int(m['max_dd_dur']):>6}"
        )
    print(sep)


def main():
    if not SWEEP_DIR.exists():
        print(f"Sweep directory not found: {SWEEP_DIR}")
        print("Run ./scripts/sweep_sl.sh first.")
        sys.exit(1)

    found = []
    for tag in SL_ORDER:
        p = SWEEP_DIR / tag / "trades.csv"
        if p.exists():
            found.append((tag, p))
    for d in sorted(SWEEP_DIR.iterdir()):
        if d.is_dir() and d.name not in SL_ORDER:
            p = d / "trades.csv"
            if p.exists():
                found.append((d.name, p))

    if not found:
        print(f"No trades.csv files found under {SWEEP_DIR}")
        sys.exit(1)

    full_rows, train_rows, test_rows = [], [], []
    for tag, path in found:
        label  = SL_LABELS.get(tag, tag)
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
    print("Stop method: Total Premium Stop — exit when Σ(mark_i) > Σ(entry_i) × (1 + threshold).")
    print("Slippage model: passive ₹0.75 floor (entry/EOD/PT), aggressive ₹3.00 floor (SL exits).")
    print("Each SL exit costs ~₹300 extra in slippage vs an EOD exit — SL# drives cost.")
    print("AvgSLLoss  = mean net P&L on stop-loss exits (includes ₹3.00 aggressive slippage).")
    print("AvgEODLoss = mean net P&L on losing EOD exits (includes ₹0.75 passive slippage).")
    print("Wider threshold → fewer SL hits (cheaper) but larger loss when they do trigger.")
    print("Look for the threshold where Sharpe peaks on TEST — balance SL freq vs loss size.")
    print(f"Train cutoff: {TRAIN_CUTOFF}")


if __name__ == "__main__":
    main()
