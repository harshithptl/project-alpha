#!/usr/bin/env bash
# Sweep delta_target values for 0DTE iron butterfly wing placement analysis.
# Usage: ./scripts/sweep_delta.sh

set -euo pipefail

BINARY="./build/alpha-ingest"
TRUEDATA="data/trueData"
SPOT="data/spot"
FROM="2020-01-02"
TO="2026-04-30"
WING=0
SL=1.00
SLIP=0.005
EXIT_TIME="14:00"
VIX_CAP=27
VIX_FLOOR=15
PT=0.70
PE_EXTRA=0
ENTRY="9:30"
MIN_SLIP_PASSIVE=0.75
MIN_SLIP_AGGR=3.00

DELTAS=(0.03 0.05 0.08 0.10 0.12 0.15 0.20)

echo "=== Delta sweep (SL=${SL}, PT=${PT}, passive≥₹${MIN_SLIP_PASSIVE}, aggr≥₹${MIN_SLIP_AGGR}): ${DELTAS[*]} ==="
echo ""

for DELTA in "${DELTAS[@]}"; do
    TAG="delta_$(echo "$DELTA" | tr '.' '_')"
    OUT="data/backtest/sweep_delta_v2/$TAG"
    echo "--- $TAG ---"
    "$BINARY" backtest \
        "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
        "$WING" "$SL" "$SLIP" "$OUT" "$EXIT_TIME" \
        "$VIX_CAP" "$VIX_FLOOR" "$DELTA" "$PT" \
        "$PE_EXTRA" "$ENTRY" "$MIN_SLIP_PASSIVE" "$MIN_SLIP_AGGR"
    echo ""
done

echo "=== Sweep complete. Run: python3 scripts/delta_analysis.py data/backtest/sweep_delta_v2 ==="
