#!/usr/bin/env python3
"""
Parameter robustness analysis: VIX floor × gap threshold grid.

A strategy is robust if it generates positive Sharpe across a wide range
of parameter values, not just at the exact optimum. A sharp spike = overfit.

Usage:
    python3 scripts/robustness_analysis.py
    python3 scripts/robustness_analysis.py data/backtest/sweep_robustness
"""

import sys
from pathlib import Path
from lib.metrics import load_trades, sharpe

SWEEP_DIR   = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("data/backtest/sweep_robustness_v4")
VIX_FLOORS  = [13, 14, 15, 16, 17]
GAP_THRESHS = [0.008, 0.010, 0.012, 0.015, 0.020]
OPTIMAL_VF  = 15
OPTIMAL_GAP = 0.012


def load_sharpe(path: Path) -> tuple[float, int] | None:
    try:
        all_rows = load_trades(path)
    except FileNotFoundError:
        return None
    active = [r for r in all_rows if r["exit_reason"] != "no_entry"]
    if len(active) < 3:
        return None
    all_pnls = [float(r["net_pnl"]) for r in all_rows]   # full weekly series
    return sharpe(all_pnls), len(active)


def main():
    results: dict[tuple, tuple] = {}
    for vf in VIX_FLOORS:
        for gap in GAP_THRESHS:
            tag  = f"vix{vf}_gap{f'{gap:.3f}'.replace('.', '_')}"
            path = SWEEP_DIR / tag / "trades.csv"
            results[(vf, gap)] = load_sharpe(path)

    gap_labels = [f"{g*100:.1f}%" for g in GAP_THRESHS]

    print("=" * 72)
    print("  PARAMETER ROBUSTNESS GRID  —  Sharpe ratio")
    print(f"  Rows = VIX floor  |  Cols = gap threshold  |  ★ = optimal (15, 1.2%)")
    print("=" * 72)

    col_w  = 10
    header = f"  {'VIX floor':<10}" + "".join(f"{g:>{col_w}}" for g in gap_labels)
    print(header)
    print("  " + "-" * (10 + col_w * len(GAP_THRESHS)))

    sharpes = []
    for vf in VIX_FLOORS:
        row = f"  {vf:<10}"
        for gap in GAP_THRESHS:
            r = results.get((vf, gap))
            if r is None:
                cell = "  —"
            else:
                sh, n = r
                mark  = "★" if (vf == OPTIMAL_VF and abs(gap - OPTIMAL_GAP) < 1e-6) else " "
                cell  = f"{mark}{sh:>5.2f}({n:>2})"
                sharpes.append(sh)
            row += f"{cell:>{col_w}}"
        print(row)

    print("  " + "-" * (10 + col_w * len(GAP_THRESHS)))
    print("  (n) = number of trades at that parameter combination")
    print()

    positive = sum(1 for s in sharpes if s > 0)
    above_1  = sum(1 for s in sharpes if s > 1.0)
    above_2  = sum(1 for s in sharpes if s > 2.0)
    total    = len(sharpes)

    opt_r  = results.get((OPTIMAL_VF, OPTIMAL_GAP))
    opt_sh = opt_r[0] if opt_r else 0.0

    print("  ROBUSTNESS VERDICT")
    print("  " + "-" * 55)
    above_half = sum(1 for s in sharpes if s > 0.5)

    print(f"  Grid cells with data:      {total}")
    print(f"  Sharpe > 0   (profitable): {positive}/{total}  ({positive/total:.0%})")
    print(f"  Sharpe > 0.5 (viable):     {above_half}/{total}  ({above_half/total:.0%})")
    print(f"  Sharpe > 1.0 (strong):     {above_1}/{total}  ({above_1/total:.0%})")
    print(f"  Optimal Sharpe (15, 1.2%): {opt_sh:.2f}")
    print()

    if positive / total >= 0.9 and above_half / total >= 0.7:
        verdict = "ROBUST — Strategy profitable across virtually the entire parameter space."
    elif positive / total >= 0.7:
        verdict = "MODERATE — Profitable broadly but Sharpe varies meaningfully across the grid."
    else:
        verdict = "FRAGILE — Sharpe is highly sensitive to parameter choice. Overfit risk is real."

    print(f"  Verdict: {verdict}")
    print()
    print("  HOW TO READ THIS:")
    print("  If the ★ cell is surrounded by similarly high Sharpe values, the")
    print("  strategy's alpha is real — the exact parameter values don't matter much.")
    print("  If the ★ cell is an island of high values, it's overfit to the data.")


if __name__ == "__main__":
    main()
