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
from pathlib import Path
from lib.metrics import load_trades, discover_runs, core_metrics, TRAIN_CUTOFF

SWEEP_DIR = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/sweep_pt")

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


def metrics(trades: list[dict]) -> dict:
    m = core_metrics(trades)
    if not m:
        return {}
    active     = [t for t in trades if t["exit_reason"] != "no_entry"]
    sl_trades  = [t for t in active if t["exit_reason"] == "stop_loss"]
    pt_trades  = [t for t in active if t["exit_reason"] == "profit_target"]
    eod_trades = [t for t in active if t["exit_reason"] == "eod"]
    eod_loss   = [float(t["net_pnl"]) for t in eod_trades if float(t["net_pnl"]) < 0]
    m["sl_count"]    = len(sl_trades)
    m["sl_rate"]     = len(sl_trades)  / m["n"]
    m["pt_count"]    = len(pt_trades)
    m["pt_rate"]     = len(pt_trades)  / m["n"]
    m["eod_count"]   = len(eod_trades)
    m["avg_sl_loss"] = (sum(float(t["net_pnl"]) for t in sl_trades) / len(sl_trades)
                        if sl_trades else 0)
    m["avg_pt_pnl"]  = (sum(float(t["net_pnl"]) for t in pt_trades) / len(pt_trades)
                        if pt_trades else 0)
    m["avg_eod_loss"] = sum(eod_loss) / len(eod_loss) if eod_loss else 0
    return m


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

    found = discover_runs(SWEEP_DIR, PT_ORDER)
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
