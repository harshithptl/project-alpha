#!/usr/bin/env bash
# Sweep EOD exit time for 0DTE NIFTY straddle.
# All params locked to final_v2 config. Only exit_time varies.
# Usage: ./scripts/sweep_exit.sh

set -euo pipefail

BINARY="./build/alpha-ingest"
TRUEDATA="data/trueData"
SPOT="data/spot"
FROM="2020-01-02"
TO="2026-04-30"
WING=0
SL=1.00
SLIP=0.005
VIX_CAP=27
VIX_FLOOR=15
DELTA=0
PT=0.70
PE_EXTRA=0
ENTRY="9:30"
MIN_SLIP_PASSIVE=0.75
MIN_SLIP_AGGR=3.00
KS=10000
MIN_CREDIT=0
GAP=0.012
VIX_LOT_SCALE=20

EXIT_TIMES=("13:00" "13:30" "14:00" "14:30" "15:00" "15:15" "15:25")

echo "=== Exit time sweep (final_v2 config): ${EXIT_TIMES[*]} ==="
echo ""

for ET in "${EXIT_TIMES[@]}"; do
    TAG="exit_$(echo "$ET" | tr ':' '_')"
    OUT="data/backtest/sweep_exit/$TAG"
    echo "--- exit=$ET ---"
    "$BINARY" backtest \
        "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
        "$WING" "$SL" "$SLIP" "$OUT" "$ET" \
        "$VIX_CAP" "$VIX_FLOOR" "$DELTA" "$PT" \
        "$PE_EXTRA" "$ENTRY" "$MIN_SLIP_PASSIVE" "$MIN_SLIP_AGGR" "$KS" \
        "$MIN_CREDIT" "$GAP" "$VIX_LOT_SCALE"
    echo ""
done

echo "=== Sweep done. Run: python3 scripts/exit_analysis.py ==="
