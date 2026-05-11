"""
IV rank sweep analysis for 0DTE NIFTY iron butterfly.

Reads trades.csv from each IV rank sweep run and compares:
  - Full period + train/test split
  - Trade count, EV, Sharpe, SL/PT rates
  - Tradeoff: fewer trades (higher rank min) vs better trade quality

Usage:
    python3 scripts/iv_rank_analysis.py
    python3 scripts/iv_rank_analysis.py data/backtest/sweep_iv_rank
"""

import sys
import csv
import math
from pathlib import Path

SWEEP_DIR = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/sweep_iv_rank")
TRAIN_CUTOFF = "2023-01-01"

IVR_ORDER  = ["ivr_0", "ivr_15", "ivr_20", "ivr_25", "ivr_30", "ivr_40"]
IVR_LABELS = {
    "ivr_0":  "off",
    "ivr_15": ">15%",
    "ivr_20": ">20%",
    "ivr_25": ">25%",
    "ivr_30": ">30%",
    "ivr_40": ">40%",
}


def load_trades(path: Path) -> list[dict]:
    with open(path) as f:
        return list(csv.DictReader(f))


def metrics(trades: list[dict]) -> dict:
    active = [t for t in trades if t["exit_reason"] != "no_entry"]
    if not active:
        return {}

    pnls      = [float(t["net_pnl"]) for t in active]
    prems     = [float(t["max_premium"]) for t in active]
    n         = len(pnls)
    wins      = sum(1 for p in pnls if p > 0)
    sl_trades = [t for t in active if t["exit_reason"] == "stop_loss"]
    pt_trades = [t for t in active if t["exit_reason"] == "profit_target"]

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

    return {
        "n":          n,
        "ev":         mean,
        "total_pnl":  total,
        "win_rate":   wins / n,
        "sl_rate":    len(sl_trades) / n,
        "pt_rate":    len(pt_trades) / n,
        "avg_credit": sum(prems) / n,
        "sharpe":     sharpe,
        "sortino":    sortino,
        "max_dd":     max_dd,
        "max_dd_dur": max_streak,
    }


def print_table(title: str, rows: list[tuple[str, dict]]) -> None:
    if not rows:
        print(f"\n{title}\n  (no data)")
        return
    header = (
        f"{'IVR min':<7} {'N':>5} {'EV':>8} {'TotalPnL':>10} "
        f"{'WinRate':>8} {'SL%':>5} {'PT%':>5} "
        f"{'AvgCredit':>10} {'Sharpe':>7} {'Sortino':>8} {'MaxDD':>9} {'DDDur':>6}"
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
            f"{m['max_dd']:>9.0f} "
            f"{int(m['max_dd_dur']):>6}"
        )
    print(sep)


def main():
    if not SWEEP_DIR.exists():
        print(f"Sweep directory not found: {SWEEP_DIR}")
        print("Run ./scripts/sweep_iv_rank.sh first.")
        sys.exit(1)

    found = []
    for tag in IVR_ORDER:
        p = SWEEP_DIR / tag / "trades.csv"
        if p.exists():
            found.append((tag, p))
    for d in sorted(SWEEP_DIR.iterdir()):
        if d.is_dir() and d.name not in IVR_ORDER:
            p = d / "trades.csv"
            if p.exists():
                found.append((d.name, p))

    if not found:
        print(f"No trades.csv files found under {SWEEP_DIR}")
        sys.exit(1)

    full_rows, train_rows, test_rows = [], [], []
    for tag, path in found:
        label  = IVR_LABELS.get(tag, tag)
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
    print("IVR min    = minimum 252-day IV rank to trade (off = no filter).")
    print("Higher IVR → fewer trades, higher avg credit, but less diversification.")
    print("Watch for: Sharpe improving on TEST without large N drop or EV collapse.")
    print("Key risk: IV rank filter has <1yr history at start — early trades bypass filter.")
    print(f"Train cutoff: {TRAIN_CUTOFF}")


if __name__ == "__main__":
    main()
