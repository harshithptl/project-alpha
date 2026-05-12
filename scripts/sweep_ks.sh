#!/usr/bin/env bash
# Kill-switch sweep for 0DTE NIFTY straddle.
# Fixed: straddle (delta=0), VIX [15,27], SL=+100%, PT=0.70, entry=9:30.
# Usage: ./scripts/sweep_ks.sh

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
DELTA=0
PT=0.70
PE_EXTRA=0
ENTRY="9:30"
MIN_SLIP_PASSIVE=0.75
MIN_SLIP_AGGR=3.00

# 0 = disabled baseline; then ₹5k, ₹7.5k, ₹10k, ₹15k, ₹20k
KS_VALUES=(0 5000 7500 10000 15000 20000)

echo "=== Kill-switch sweep (straddle, SL=+100%, PT=70%): ${KS_VALUES[*]} ==="
echo ""

for KS in "${KS_VALUES[@]}"; do
    TAG="ks_${KS}"
    OUT="data/backtest/sweep_ks/$TAG"
    echo "--- KS=₹${KS} ---"
    "$BINARY" backtest \
        "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
        "$WING" "$SL" "$SLIP" "$OUT" "$EXIT_TIME" \
        "$VIX_CAP" "$VIX_FLOOR" "$DELTA" "$PT" \
        "$PE_EXTRA" "$ENTRY" "$MIN_SLIP_PASSIVE" "$MIN_SLIP_AGGR" "$KS"
    echo ""
done

echo "=== Sweep complete. Run: python3 scripts/ks_analysis.py data/backtest/sweep_ks ==="
