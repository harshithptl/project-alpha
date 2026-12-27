"""Shared metrics computations for all sweep analysis scripts."""

import csv
import math
from pathlib import Path

TRAIN_CUTOFF     = "2023-01-01"
PERIODS_PER_YEAR = 52  # NIFTY weekly expiries ≈ 52/year


def load_trades(path: Path) -> list[dict]:
    with open(path) as f:
        return list(csv.DictReader(f))


def discover_runs(sweep_dir: Path, tag_order: list[str]) -> list[tuple[str, Path]]:
    """Return (tag, trades_csv_path) in canonical order then alphabetically for extras."""
    found = []
    seen  = set()
    for tag in tag_order:
        p = sweep_dir / tag / "trades.csv"
        if p.exists():
            found.append((tag, p))
            seen.add(tag)
    for d in sorted(sweep_dir.iterdir()):
        if d.is_dir() and d.name not in seen:
            p = d / "trades.csv"
            if p.exists():
                found.append((d.name, p))
    return found


def sharpe(pnls: list[float], periods: int = PERIODS_PER_YEAR) -> float:
    n = len(pnls)
    if n < 2:
        return 0.0
    mean = sum(pnls) / n
    var  = sum((p - mean) ** 2 for p in pnls) / n
    std  = math.sqrt(var)
    return math.sqrt(periods) * mean / std if std > 0 else 0.0


def sortino(pnls: list[float], periods: int = PERIODS_PER_YEAR) -> float:
    n = len(pnls)
    if n < 2:
        return 0.0
    mean = sum(pnls) / n
    dvar = sum(p * p for p in pnls if p < 0) / n
    dstd = math.sqrt(dvar)
    return math.sqrt(periods) * mean / dstd if dstd > 0 else 0.0


def max_drawdown(pnls: list[float]) -> tuple[float, int]:
    """Returns (max_drawdown_rupees, max_weeks_below_equity_peak).

    Duration counts every slot in pnls (traded or not) where cumulative P&L
    is below the running peak — i.e. calendar weeks in drawdown, not just
    losing-trade count.  Pass the full weekly series (include no-entry zeros)
    for an accurate calendar figure.
    """
    peak = cum = worst = 0.0
    streak = max_streak = 0
    for p in pnls:
        cum += p
        if cum >= peak:
            peak   = cum
            streak = 0
        else:
            streak += 1
            if streak > max_streak:
                max_streak = streak
        dd = cum - peak
        if dd < worst:
            worst = dd
    return worst, max_streak


def percentile(data: list[float], pct: float) -> float:
    data = sorted(data)
    idx  = (len(data) - 1) * pct / 100
    lo   = int(idx)
    hi   = min(lo + 1, len(data) - 1)
    return data[lo] + (data[hi] - data[lo]) * (idx - lo)


def core_metrics(trades: list[dict]) -> dict:
    """Base metrics every sweep analysis needs.

    `trades` must be the FULL list including no_entry rows — this is what
    load_trades() returns.  Sharpe, Sortino, and MaxDD are computed on the
    complete weekly P&L series (no-entry weeks contribute 0), which gives
    the capital-deployed Sharpe.  EV, WinRate, and N count only actual trades.

    Why the full series for Sharpe: passing only the active trades with √52
    would treat them as consecutive weeks, compressing ~6 years of calendar
    time into however many weeks were traded and inflating Sharpe.  Including
    the zero-P&L no-entry weeks gives the correct annualised figure.  The C++
    MetricsCalculator uses the same method, so both report the same Sharpe.
    """
    active = [t for t in trades if t["exit_reason"] != "no_entry"]
    if not active:
        return {}

    all_pnls    = [float(t["net_pnl"]) for t in trades]   # full weekly series
    active_pnls = [float(t["net_pnl"]) for t in active]
    n           = len(active_pnls)
    total       = sum(active_pnls)
    wins        = sum(1 for p in active_pnls if p > 0)
    mdd, mdd_weeks = max_drawdown(all_pnls)

    return {
        "n":          n,
        "ev":         total / n,
        "total_pnl":  total,
        "win_rate":   wins / n,
        "sharpe":     sharpe(all_pnls),     # capital-deployed, full weekly series
        "sortino":    sortino(all_pnls),    # capital-deployed, full weekly series
        "max_dd":     mdd,
        "max_dd_dur": mdd_weeks,            # calendar weeks below equity peak
    }
