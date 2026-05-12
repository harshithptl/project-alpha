#!/usr/bin/env bash
# Sweep profit_target_pct for 0DTE iron butterfly.
# Fixed: 5-delta wings, VIX [15,27], SL=+30%.
# Usage: ./scripts/sweep_pt.sh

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
SL=1.00
PE_EXTRA=0
ENTRY="9:30"
MIN_SLIP_PASSIVE=0.75
MIN_SLIP_AGGR=3.00

PT_VALUES=(0 0.40 0.50 0.60 0.70 0.80 0.90)

echo "=== PT sweep (VIX_CAP=${VIX_CAP}, SL=${SL}, passive≥₹${MIN_SLIP_PASSIVE}, aggr≥₹${MIN_SLIP_AGGR}): ${PT_VALUES[*]} ==="
echo ""

for PT in "${PT_VALUES[@]}"; do
    TAG="pt_$(echo "$PT" | tr '.' '_')"
    OUT="data/backtest/sweep_pt_v2/$TAG"
    echo "--- $TAG ---"
    "$BINARY" backtest \
        "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
        "$WING" "$SL" "$SLIP" "$OUT" "$EXIT_TIME" \
        "$VIX_CAP" "$VIX_FLOOR" "$DELTA" "$PT" \
        "$PE_EXTRA" "$ENTRY" "$MIN_SLIP_PASSIVE" "$MIN_SLIP_AGGR"
    echo ""
done

echo "=== Sweep complete. Run: python3 scripts/pt_analysis.py data/backtest/sweep_pt_v2 ==="
