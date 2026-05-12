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
from pathlib import Path
from lib.metrics import load_trades, discover_runs, core_metrics, TRAIN_CUTOFF

SWEEP_DIR = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/sweep_iv_rank")

IVR_ORDER  = ["ivr_0", "ivr_15", "ivr_20", "ivr_25", "ivr_30", "ivr_40"]
IVR_LABELS = {
    "ivr_0":  "off",
    "ivr_15": ">15%",
    "ivr_20": ">20%",
    "ivr_25": ">25%",
    "ivr_30": ">30%",
    "ivr_40": ">40%",
}


def metrics(trades: list[dict]) -> dict:
    m = core_metrics(trades)
    if not m:
        return {}
    active    = [t for t in trades if t["exit_reason"] != "no_entry"]
    sl_trades = [t for t in active if t["exit_reason"] == "stop_loss"]
    pt_trades = [t for t in active if t["exit_reason"] == "profit_target"]
    prems     = [float(t["max_premium"]) for t in active]
    m["sl_rate"]    = len(sl_trades) / m["n"]
    m["pt_rate"]    = len(pt_trades) / m["n"]
    m["avg_credit"] = sum(prems) / m["n"]
    return m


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

    found = discover_runs(SWEEP_DIR, IVR_ORDER)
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
