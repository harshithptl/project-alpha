#!/usr/bin/env python3
"""
VIX threshold analysis — find natural breakpoints for abs cap and percentile filter.

Usage:
    python3 scripts/vix_threshold_analysis.py [trades_csv] [vix_csv]

Defaults:
    trades_csv = data/backtest_full/trades.csv
    vix_csv    = data/spot/VIX_2020-01-01_2026-04-30.csv
"""

import sys
import pandas as pd
import numpy as np
from datetime import timezone, timedelta

IST = timezone(timedelta(hours=5, minutes=30))


# ── load data ─────────────────────────────────────────────────────────────────

def load_trades(path: str) -> pd.DataFrame:
    df = pd.read_csv(path, parse_dates=["expiry"])
    df = df[df["exit_reason"] != "no_entry"].copy()
    df["win"] = df["net_pnl"] > 0
    return df


def load_vix_daily(path: str) -> pd.DataFrame:
    """Extract daily open VIX (first bar of each IST date) from 1-min CSV."""
    df = pd.read_csv(path, names=["ts_ms","open","high","low","close","volume"],
                     header=0)
    df["date"] = (pd.to_datetime(df["ts_ms"], unit="ms", utc=True)
                    .dt.tz_convert(IST)
                    .dt.date)
    # first bar of each day = daily open VIX
    daily = df.groupby("date").first().reset_index()[["date", "close"]]
    daily.columns = ["date", "vix"]
    daily["date"] = pd.to_datetime(daily["date"])
    daily = daily.sort_values("date").reset_index(drop=True)
    # rolling 20-day 80th percentile (previous 20 days, no lookahead)
    daily["vix_pct80_20d"] = (daily["vix"]
                               .shift(1)
                               .rolling(20, min_periods=3)
                               .quantile(0.80))
    return daily


# ── abs-cap bucket analysis ───────────────────────────────────────────────────

def abs_cap_analysis(trades: pd.DataFrame) -> None:
    bins   = [0, 11, 13, 15, 17, 19, 20, 22, 25, 30, 200]
    labels = ["<11","11-13","13-15","15-17","17-19","19-20",
              "20-22","22-25","25-30","30+"]

    trades["vix_bucket"] = pd.cut(trades["vix_open"], bins=bins, labels=labels)

    grp = trades.groupby("vix_bucket", observed=True).agg(
        count    = ("net_pnl", "count"),
        win_rate = ("win",     "mean"),
        avg_pnl  = ("net_pnl", "mean"),
        total_pnl= ("net_pnl", "sum"),
    ).round(2)

    print("\n=== ABS CAP: P&L by VIX level ===")
    print(f"{'Bucket':<10} {'Count':>6} {'Win%':>7} {'AvgPnL':>9} {'TotalPnL':>11}")
    print("-" * 48)
    for bucket, row in grp.iterrows():
        marker = " ←" if row["avg_pnl"] < 0 else ""
        print(f"{str(bucket):<10} {int(row['count']):>6} {row['win_rate']*100:>6.1f}%"
              f" {row['avg_pnl']:>9.0f} {row['total_pnl']:>11.0f}{marker}")

    print("\nLook for the bucket where AvgPnL first turns negative (←).")
    print("That's your natural abs cap.")


# ── percentile filter analysis ────────────────────────────────────────────────

def percentile_analysis(trades: pd.DataFrame, vix_daily: pd.DataFrame) -> None:
    merged = trades.merge(
        vix_daily[["date", "vix", "vix_pct80_20d"]],
        left_on="expiry", right_on="date", how="left"
    )
    merged = merged.dropna(subset=["vix_pct80_20d"])

    # Percentile rank: where does today's VIX sit in the last 20-day window?
    # We reconstruct it as: pct_rank = vix / pct80 (ratio, not rank)
    # A cleaner proxy: compute actual rolling percentile rank
    merged["pct_rank"] = merged.apply(
        lambda r: _rolling_rank(vix_daily, r["expiry"], r["vix_open"]), axis=1
    )

    bins   = [0, 20, 40, 60, 70, 80, 90, 101]
    labels = ["<20th","20-40","40-60","60-70","70-80","80-90","90-100th"]
    merged["rank_bucket"] = pd.cut(merged["pct_rank"], bins=bins, labels=labels)

    grp = merged.groupby("rank_bucket", observed=True).agg(
        count    = ("net_pnl", "count"),
        win_rate = ("win",     "mean"),
        avg_pnl  = ("net_pnl", "mean"),
        total_pnl= ("net_pnl", "sum"),
    ).round(2)

    print("\n=== PERCENTILE FILTER: P&L by VIX rank in last 20 days ===")
    print(f"{'Bucket':<12} {'Count':>6} {'Win%':>7} {'AvgPnL':>9} {'TotalPnL':>11}")
    print("-" * 50)
    for bucket, row in grp.iterrows():
        marker = " ←" if row["avg_pnl"] < 0 else ""
        print(f"{str(bucket):<12} {int(row['count']):>6} {row['win_rate']*100:>6.1f}%"
              f" {row['avg_pnl']:>9.0f} {row['total_pnl']:>11.0f}{marker}")

    print("\nLook for the rank bucket where AvgPnL turns negative (←).")
    print("e.g. if 80-90th and 90-100th are both negative → use 80th percentile as filter.")


def _rolling_rank(vix_daily: pd.DataFrame, trade_date: pd.Timestamp, vix_val: float) -> float:
    """Percentile rank of vix_val within the 20 trading days before trade_date."""
    window = vix_daily[vix_daily["date"] < trade_date].tail(20)["vix"].values
    if len(window) < 3:
        return 50.0  # not enough history, treat as median
    return float((window < vix_val).sum()) / len(window) * 100.0


# ── year-by-year breakdown ────────────────────────────────────────────────────

def yearly_breakdown(trades: pd.DataFrame) -> None:
    trades = trades.copy()
    trades["year"] = trades["expiry"].dt.year

    grp = trades.groupby("year").agg(
        count    = ("net_pnl", "count"),
        win_rate = ("win",     "mean"),
        avg_pnl  = ("net_pnl", "mean"),
        total_pnl= ("net_pnl", "sum"),
        avg_vix  = ("vix_open","mean"),
    ).round(2)

    print("\n=== YEAR-BY-YEAR BREAKDOWN ===")
    print(f"{'Year':<6} {'Count':>6} {'Win%':>7} {'AvgPnL':>9} {'TotalPnL':>11} {'AvgVIX':>8}")
    print("-" * 54)
    for year, row in grp.iterrows():
        marker = " ←" if row["total_pnl"] < 0 else ""
        print(f"{year:<6} {int(row['count']):>6} {row['win_rate']*100:>6.1f}%"
              f" {row['avg_pnl']:>9.0f} {row['total_pnl']:>11.0f}"
              f" {row['avg_vix']:>7.1f}{marker}")


# ── walk-forward split ────────────────────────────────────────────────────────

def walkforward_split(trades: pd.DataFrame, split_year: int = 2023) -> None:
    train = trades[trades["expiry"].dt.year < split_year]
    test  = trades[trades["expiry"].dt.year >= split_year]

    print(f"\n=== WALK-FORWARD: train <{split_year}, test ≥{split_year} ===")
    for label, df in [("TRAIN", train), ("TEST", test)]:
        if df.empty:
            continue
        wr  = df["win"].mean() * 100
        ev  = df["net_pnl"].mean()
        tot = df["net_pnl"].sum()
        print(f"  {label}: n={len(df):>3}  win={wr:.1f}%  avg={ev:.0f}  total={tot:.0f}")

    print("\nAfter you find your threshold from TRAIN data,")
    print("re-run the backtest with that threshold on the TEST period.")
    print("If metrics are similar → threshold generalizes. If not → it was overfit.")


# ── main ──────────────────────────────────────────────────────────────────────

if __name__ == "__main__":
    trades_path = sys.argv[1] if len(sys.argv) > 1 else "data/backtest_full/trades.csv"
    vix_path    = sys.argv[2] if len(sys.argv) > 2 else "data/spot/VIX_2020-01-01_2026-04-30.csv"

    print(f"Loading trades: {trades_path}")
    print(f"Loading VIX:    {vix_path}")

    trades    = load_trades(trades_path)
    vix_daily = load_vix_daily(vix_path)

    print(f"\nLoaded {len(trades)} trades  ({trades['expiry'].min().date()} → {trades['expiry'].max().date()})")
    print(f"VIX range in trades: {trades['vix_open'].min():.1f} – {trades['vix_open'].max():.1f}")

    yearly_breakdown(trades)
    abs_cap_analysis(trades)
    percentile_analysis(trades, vix_daily)
    walkforward_split(trades)
