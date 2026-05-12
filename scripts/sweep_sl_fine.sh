#!/usr/bin/env bash
# Fine-grained SL sweep around the +100% optimum.
# Fixed: 5-delta wings, VIX [15,27], PT=0.70, entry=9:30.
# Usage: ./scripts/sweep_sl_fine.sh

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
PE_EXTRA=0
ENTRY="9:30"
MIN_SLIP_PASSIVE=0.75
MIN_SLIP_AGGR=3.00

SL_VALUES=(0.80 0.90 1.00 1.10 1.20 1.50 2.00)

echo "=== Fine SL sweep (PT=${PT}, passive≥₹${MIN_SLIP_PASSIVE}, aggr≥₹${MIN_SLIP_AGGR}): ${SL_VALUES[*]} ==="
echo ""

for SL in "${SL_VALUES[@]}"; do
    TAG="sl_$(echo "$SL" | tr '.' '_')"
    OUT="data/backtest/sweep_sl_fine/$TAG"
    echo "--- SL=+$(echo "$SL * 100" | bc | cut -d. -f1)% ---"
    "$BINARY" backtest \
        "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
        "$WING" "$SL" "$SLIP" "$OUT" "$EXIT_TIME" \
        "$VIX_CAP" "$VIX_FLOOR" "$DELTA" "$PT" \
        "$PE_EXTRA" "$ENTRY" "$MIN_SLIP_PASSIVE" "$MIN_SLIP_AGGR"
    echo ""
done

echo "=== Sweep complete. Run: python3 scripts/sl_analysis.py data/backtest/sweep_sl_fine ==="
