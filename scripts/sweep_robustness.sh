#!/usr/bin/env bash
# Parameter robustness grid: VIX floor × gap threshold.
# If Sharpe is high across a range of values (not just at one point),
# the look-ahead bias concern is mitigated.
# Usage: ./scripts/sweep_robustness.sh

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
DELTA=0
PT=0.70
PE_EXTRA=0
ENTRY="9:30"
MIN_SLIP_PASSIVE=0.75
MIN_SLIP_AGGR=3.00
KS=10000
MIN_CREDIT=0
VIX_LOT_SCALE=20

VIX_FLOORS=(13 14 15 16 17)
GAP_THRESHOLDS=(0.008 0.010 0.012 0.015 0.020)

echo "=== Robustness grid: VIX floor × gap threshold ==="
echo ""

for VF in "${VIX_FLOORS[@]}"; do
    for GAP in "${GAP_THRESHOLDS[@]}"; do
        TAG="vix${VF}_gap$(echo "$GAP" | tr '.' '_')"
        OUT="data/backtest/sweep_robustness/$TAG"
        "$BINARY" backtest \
            "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
            "$WING" "$SL" "$SLIP" "$OUT" "$EXIT_TIME" \
            "$VIX_CAP" "$VF" "$DELTA" "$PT" \
            "$PE_EXTRA" "$ENTRY" "$MIN_SLIP_PASSIVE" "$MIN_SLIP_AGGR" "$KS" \
            "$MIN_CREDIT" "$GAP" "$VIX_LOT_SCALE" 2>/dev/null
        echo -n "."
    done
done

echo ""
echo "=== Grid done. Run: python3 scripts/robustness_analysis.py ==="
