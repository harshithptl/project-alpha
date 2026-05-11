#!/usr/bin/env bash
# Sweep delta_target values for 0DTE iron butterfly wing placement analysis.
# Runs one full backtest per delta value; each writes to its own output dir.
#
# Usage: ./scripts/sweep_delta.sh
#
# Prerequisites: binary built at ./build/alpha-ingest

set -euo pipefail

BINARY="./build/alpha-ingest"
TRUEDATA="data/trueData"
SPOT="data/spot"
FROM="2020-01-02"
TO="2026-04-30"
WING=0           # 0 = delta-based
SL=1.5
SLIP=0.005
EXIT_TIME="14:00"
VIX_CAP=30
VIX_FLOOR=15
LOT_SIZE=75

DELTAS=(0.05 0.08 0.10 0.12 0.15 0.20 0.25)

echo "=== Delta sweep: ${DELTAS[*]} ==="
echo ""

for DELTA in "${DELTAS[@]}"; do
    TAG="delta_$(echo "$DELTA" | tr '.' '_')"
    OUT="data/backtest/sweep/$TAG"
    echo "--- $TAG ---"
    "$BINARY" backtest \
        "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
        "$WING" "$SL" "$SLIP" "$OUT" "$EXIT_TIME" \
        "$VIX_CAP" "$VIX_FLOOR" "$LOT_SIZE" "$DELTA"
    echo ""
done

echo "=== Sweep complete. Run: python3 scripts/delta_analysis.py ==="
