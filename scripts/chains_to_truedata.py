#!/usr/bin/env python3
"""
Convert data/chains/<expiry>_<trading_date>.csv files into TrueData format
files under data/trueData/.

Usage:
  # Convert a specific trading date (0DTE: expiry == trading_date)
  python3 scripts/chains_to_truedata.py 2026-05-12

  # Convert all missing 0DTE dates found in data/chains/
  python3 scripts/chains_to_truedata.py --all

TrueData filename format : NIFTY<YYMMDD><strike><type>.csv
TrueData row format      : YYYYMMDD,HH:MM,open,high,low,close,volume,oi
"""

import sys
import os
import csv
from datetime import datetime, timezone, timedelta
from collections import defaultdict

CHAINS_DIR   = "data/chains"
TRUEDATA_DIR = "data/trueData"
IST          = timedelta(hours=5, minutes=30)


def ts_to_ist(ts_ms: int):
    """Convert UTC timestamp_ms to (YYYYMMDD_str, HH:MM_str) in IST."""
    utc_dt  = datetime.fromtimestamp(ts_ms / 1000, tz=timezone.utc)
    ist_dt  = utc_dt + IST
    date_s  = ist_dt.strftime("%Y%m%d")
    time_s  = ist_dt.strftime("%H:%M")
    return date_s, time_s


def expiry_to_yymmdd(expiry: str) -> str:
    """2026-05-12 → 260512"""
    parts = expiry.split("-")
    return parts[0][2:] + parts[1] + parts[2]


def convert_chains_file(chains_path: str, expiry: str, trading_date: str):
    """Read one chains CSV and write per-instrument TrueData files."""
    # Group rows by (strike, type)
    instruments: dict[tuple, list] = defaultdict(list)

    with open(chains_path, newline="") as f:
        for row in csv.DictReader(f):
            strike = int(float(row["strike"]))
            itype  = row["type"].strip().upper()   # CE or PE
            instruments[(strike, itype)].append(row)

    yymmdd = expiry_to_yymmdd(expiry)
    written = 0

    for (strike, itype), rows in instruments.items():
        fname   = f"NIFTY{yymmdd}{strike}{itype}.csv"
        outpath = os.path.join(TRUEDATA_DIR, fname)

        if os.path.exists(outpath):
            continue  # already converted, skip

        # Sort by timestamp
        rows.sort(key=lambda r: int(r["timestamp_ms"]))

        with open(outpath, "w") as out:
            for r in rows:
                ts_ms  = int(r["timestamp_ms"])
                o, h, l, c = r["open"], r["high"], r["low"], r["close"]
                vol, oi = r["volume"], r["oi"]
                date_s, time_s = ts_to_ist(ts_ms)
                out.write(f"{date_s},{time_s},{o},{h},{l},{c},{vol},{oi}\n")

        written += 1

    return written


def find_0dte_files():
    """Return list of (chains_path, expiry, trading_date) for 0DTE files."""
    results = []
    for fname in sorted(os.listdir(CHAINS_DIR)):
        if not fname.endswith(".csv"):
            continue
        # Format: <expiry>_<trading_date>.csv
        stem = fname[:-4]
        parts = stem.split("_")
        if len(parts) != 2:
            continue
        expiry, trading_date = parts[0], parts[1]
        if expiry == trading_date:  # 0DTE: expiry day == trading day
            results.append((os.path.join(CHAINS_DIR, fname), expiry, trading_date))
    return results


def already_converted(expiry: str) -> bool:
    """Check if TrueData files for this expiry already exist."""
    yymmdd = expiry_to_yymmdd(expiry)
    prefix = f"NIFTY{yymmdd}"
    return any(f.startswith(prefix) for f in os.listdir(TRUEDATA_DIR))


def run(target_date: str | None = None, convert_all: bool = False):
    os.makedirs(TRUEDATA_DIR, exist_ok=True)

    files = find_0dte_files()

    if not files:
        print("No 0DTE chain files found in data/chains/")
        return

    if target_date:
        files = [(p, e, t) for p, e, t in files if e == target_date]
        if not files:
            print(f"No 0DTE chains file found for {target_date}")
            print(f"Available 0DTE dates: {[t for _, _, t in find_0dte_files()]}")
            return

    if not convert_all and not target_date:
        print("Specify a date (e.g. 2026-05-12) or --all")
        return

    total_written = 0
    for path, expiry, trading_date in files:
        if not convert_all and already_converted(expiry):
            print(f"  {expiry}: already in TrueData, skipping")
            continue

        n = convert_chains_file(path, expiry, trading_date)
        total_written += n
        print(f"  {expiry} ({trading_date}): wrote {n} instrument files")

    print(f"\nDone — {total_written} new TrueData files written to {TRUEDATA_DIR}/")


if __name__ == "__main__":
    args = sys.argv[1:]
    if "--all" in args:
        run(convert_all=True)
    elif args:
        run(target_date=args[0])
    else:
        print(__doc__)
