#!/usr/bin/env bash
# Sweep entry time for 0DTE iron butterfly.
# Fixed: 5-delta wings, VIX [15,27], SL=+30%, PT=0.70.
# Usage: ./scripts/sweep_entry.sh

set -euo pipefail

BINARY="./build/alpha-ingest"
TRUEDATA="data/trueData"
SPOT="data/spot"
FROM="2020-01-02"
TO="2026-04-30"
WING=0
EXIT_TIME="14:00"
VIX_CAP=27
VIX_FLOOR=15
DELTA=0.05
SLIP=0.005
SL=0.30
PT=0.70
PE_EXTRA=0
MIN_SLIP_PASSIVE=0.75
MIN_SLIP_AGGR=3.00

ENTRY_TIMES=("9:30" "9:35" "9:40" "9:45" "9:50" "9:55" "10:00")

echo "=== Entry time sweep (VIX_CAP=${VIX_CAP}, SL=${SL}, PT=${PT}): ${ENTRY_TIMES[*]} ==="
echo ""

for ENTRY in "${ENTRY_TIMES[@]}"; do
    TAG="entry_$(echo "$ENTRY" | tr ':' '_')"
    OUT="data/backtest/sweep_entry/$TAG"
    echo "--- $TAG ---"
    "$BINARY" backtest \
        "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
        "$WING" "$SL" "$SLIP" "$OUT" "$EXIT_TIME" \
        "$VIX_CAP" "$VIX_FLOOR" "$DELTA" "$PT" \
        "$PE_EXTRA" "$ENTRY" "$MIN_SLIP_PASSIVE" "$MIN_SLIP_AGGR"
    echo ""
done

echo "=== Sweep complete. Run: python3 scripts/entry_analysis.py ==="
