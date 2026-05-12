#!/usr/bin/env bash
# Sweep passive slippage floor for 0DTE iron butterfly.
# Aggressive floor (SL exits) is fixed at ₹3.00.
# Fixed: 5-delta wings, VIX [15,27], SL=+30%, PT=0.70, entry=9:30.
# Usage: ./scripts/sweep_slippage.sh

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
ENTRY="9:30"
MIN_SLIP_AGGR=3.00

# Passive floor: how well can we get filled on entry/EOD/PT exits?
PASSIVE_VALUES=(0 0.50 0.75 1.00 1.50 2.00)

echo "=== Passive slip floor sweep (aggr=₹${MIN_SLIP_AGGR}, rate=${SLIP}, SL=${SL}, PT=${PT}): ${PASSIVE_VALUES[*]} ==="
echo ""

for PASSIVE in "${PASSIVE_VALUES[@]}"; do
    TAG="passive_$(echo "$PASSIVE" | tr '.' '_')"
    OUT="data/backtest/sweep_slippage/$TAG"
    echo "--- passive=₹${PASSIVE} ---"
    "$BINARY" backtest \
        "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
        "$WING" "$SL" "$SLIP" "$OUT" "$EXIT_TIME" \
        "$VIX_CAP" "$VIX_FLOOR" "$DELTA" "$PT" \
        "$PE_EXTRA" "$ENTRY" "$PASSIVE" "$MIN_SLIP_AGGR"
    echo ""
done

echo "=== Sweep complete. Run: python3 scripts/slippage_analysis.py ==="
