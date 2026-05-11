"""
Profit-target sweep analysis for 0DTE NIFTY iron butterfly.

Reads trades.csv from each PT sweep run and compares:
  - Full period + train/test split
  - PT hit rate, avg PT exit P&L, avg SL loss, avg EOD loss
  - Time-in-trade reduction vs no PT (proxy: fewer EOD exits)

Usage:
    python3 scripts/pt_analysis.py
    python3 scripts/pt_analysis.py data/backtest/sweep_pt
"""

import sys
import csv
import math
from pathlib import Path

SWEEP_DIR = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/sweep_pt")
TRAIN_CUTOFF = "2023-01-01"

PT_ORDER  = ["pt_0", "pt_0_40", "pt_0_50", "pt_0_60", "pt_0_70", "pt_0_80", "pt_0_90"]
PT_LABELS = {
    "pt_0":    "off",
    "pt_0_40": "40%",
    "pt_0_50": "50%",
    "pt_0_60": "60%",
    "pt_0_70": "70%",
    "pt_0_80": "80%",
    "pt_0_90": "90%",
}


def load_trades(path: Path) -> list[dict]:
    with open(path) as f:
        return list(csv.DictReader(f))


def metrics(trades: list[dict]) -> dict:
    active = [t for t in trades if t["exit_reason"] != "no_entry"]
    if not active:
        return {}

    pnls      = [float(t["net_pnl"]) for t in active]
    n         = len(pnls)
    wins      = sum(1 for p in pnls if p > 0)
    sl_trades = [t for t in active if t["exit_reason"] == "stop_loss"]
    pt_trades = [t for t in active if t["exit_reason"] == "profit_target"]
    eod_trades= [t for t in active if t["exit_reason"] == "eod"]
    eod_loss  = [float(t["net_pnl"]) for t in eod_trades if float(t["net_pnl"]) < 0]

    total = sum(pnls)
    mean  = total / n
    var   = sum((p - mean) ** 2 for p in pnls) / n
    dvar  = sum(p * p for p in pnls if p < 0) / n
    std   = math.sqrt(var)  if var  > 0 else 0
    dstd  = math.sqrt(dvar) if dvar > 0 else 0
    sharpe  = (52 ** 0.5) * mean / std  if std  > 0 else 0
    sortino = (52 ** 0.5) * mean / dstd if dstd > 0 else 0

    peak, cum, max_dd = 0.0, 0.0, 0.0
    for p in pnls:
        cum += p
        if cum >= peak:
            peak = cum
        dd = cum - peak
        if dd < max_dd:
            max_dd = dd

    avg_sl_loss  = sum(float(t["net_pnl"]) for t in sl_trades) / len(sl_trades) if sl_trades else 0
    avg_pt_pnl   = sum(float(t["net_pnl"]) for t in pt_trades) / len(pt_trades) if pt_trades else 0
    avg_eod_loss = sum(eod_loss) / len(eod_loss) if eod_loss else 0

    return {
        "n":           n,
        "ev":          mean,
        "total_pnl":   total,
        "win_rate":    wins / n,
        "sl_count":    len(sl_trades),
        "sl_rate":     len(sl_trades) / n,
        "pt_count":    len(pt_trades),
        "pt_rate":     len(pt_trades) / n,
        "eod_count":   len(eod_trades),
        "avg_sl_loss": avg_sl_loss,
        "avg_pt_pnl":  avg_pt_pnl,
        "avg_eod_loss":avg_eod_loss,
        "sharpe":      sharpe,
        "sortino":     sortino,
        "max_dd":      max_dd,
    }


def print_table(title: str, rows: list[tuple[str, dict]]) -> None:
    if not rows:
        print(f"\n{title}\n  (no data)")
        return
    header = (
        f"{'PT tgt':<7} {'N':>5} {'EV':>8} {'TotalPnL':>10} "
        f"{'WinRate':>8} {'SL#':>4} {'SL%':>5} {'PT#':>4} {'PT%':>5} "
        f"{'AvgSLLoss':>10} {'AvgPTPnL':>9} {'Sharpe':>7} {'MaxDD':>9}"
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
            f"{m['sl_count']:>4} "
            f"{m['sl_rate']*100:>4.0f}% "
            f"{m['pt_count']:>4} "
            f"{m['pt_rate']*100:>4.0f}% "
            f"{m['avg_sl_loss']:>10.0f} "
            f"{m['avg_pt_pnl']:>9.0f} "
            f"{m['sharpe']:>7.2f} "
            f"{m['max_dd']:>9.0f}"
        )
    print(sep)


def main():
    if not SWEEP_DIR.exists():
        print(f"Sweep directory not found: {SWEEP_DIR}")
        print("Run ./scripts/sweep_pt.sh first.")
        sys.exit(1)

    found = []
    for tag in PT_ORDER:
        p = SWEEP_DIR / tag / "trades.csv"
        if p.exists():
            found.append((tag, p))
    for d in sorted(SWEEP_DIR.iterdir()):
        if d.is_dir() and d.name not in PT_ORDER:
            p = d / "trades.csv"
            if p.exists():
                found.append((d.name, p))

    if not found:
        print(f"No trades.csv files found under {SWEEP_DIR}")
        sys.exit(1)

    full_rows, train_rows, test_rows = [], [], []
    for tag, path in found:
        label  = PT_LABELS.get(tag, tag)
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
    print("PT tgt     = profit target as % of credit collected (off = hold to EOD or SL).")
    print("AvgPTPnL   = mean net P&L on profit-target exits (should be ~PT × avg_credit).")
    print("Lower PT   → more exits early, smaller avg win, but less gamma exposure.")
    print("Look for the PT where Sharpe peaks on TEST without meaningfully cutting EV.")
    print(f"Train cutoff: {TRAIN_CUTOFF}")


if __name__ == "__main__":
    main()
