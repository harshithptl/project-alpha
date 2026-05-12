#!/usr/bin/env bash
# Stress-test aggressive (SL/kill-switch) fill slippage.
# Sweeps min_abs_aggr from ₹3 (baseline) to ₹20 (black-swan proxy).
# All other parameters are locked to the final_v2 config.
# Usage: ./scripts/sweep_slip_aggr.sh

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
KS=10000
MIN_CREDIT=0
GAP=0.012
VIX_LOT_SCALE=20

# ₹3 = baseline; ₹5/7.5/10/15/20 = stress levels
AGGR_VALUES=(3.00 5.00 7.50 10.00 15.00 20.00)

echo "=== Aggressive slippage stress-test (final_v2 config): ${AGGR_VALUES[*]} ==="
echo ""

for AGGR in "${AGGR_VALUES[@]}"; do
    TAG="aggr_$(echo "$AGGR" | tr '.' '_')"
    OUT="data/backtest/sweep_slip_aggr/$TAG"
    echo "--- min_slip_aggr=₹${AGGR} ---"
    "$BINARY" backtest \
        "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
        "$WING" "$SL" "$SLIP" "$OUT" "$EXIT_TIME" \
        "$VIX_CAP" "$VIX_FLOOR" "$DELTA" "$PT" \
        "$PE_EXTRA" "$ENTRY" "$MIN_SLIP_PASSIVE" "$AGGR" "$KS" \
        "$MIN_CREDIT" "$GAP" "$VIX_LOT_SCALE"
    echo ""
done

echo "=== Sweep complete. Run: python3 scripts/slip_aggr_analysis.py ==="
