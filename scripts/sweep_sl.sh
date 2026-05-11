#!/usr/bin/env bash
# Sweep stop_loss_pct (total premium stop) for 0DTE iron butterfly.
# Fixed: 5-delta wings, VIX [15,27], PT=0.70, 75 lots.
# Usage: ./scripts/sweep_sl.sh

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
PT=0.70

SL_VALUES=(0.20 0.30 0.40 0.50 0.60 0.75 1.00)

echo "=== SL sweep (VIX_CAP=${VIX_CAP}, PT=${PT}): ${SL_VALUES[*]} ==="
echo ""

for SL in "${SL_VALUES[@]}"; do
    TAG="sl_$(echo "$SL" | tr '.' '_')"
    OUT="data/backtest/sweep_sl/$TAG"
    echo "--- $TAG ---"
    "$BINARY" backtest \
        "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
        "$WING" "$SL" "$SLIP" "$OUT" "$EXIT_TIME" \
        "$VIX_CAP" "$VIX_FLOOR" "$DELTA" "$PT"
    echo ""
done

echo "=== Sweep complete. Run: python3 scripts/sl_analysis.py ==="
