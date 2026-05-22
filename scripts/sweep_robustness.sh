#!/usr/bin/env bash
# Parameter robustness grid: VIX floor × gap threshold.
# If Sharpe is high across a range of values (not just at one point),
# the look-ahead bias concern is mitigated.
# Usage: ./scripts/sweep_robustness.sh

set -euo pipefail
# shellcheck source=lib/final_v2_config.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/final_v2_config.sh"

VIX_FLOORS=(13 14 15 16 17)
GAP_THRESHOLDS=(0.008 0.010 0.012 0.015 0.020)

echo "=== Robustness grid: VIX floor × gap threshold ==="
echo ""

for VF in "${VIX_FLOORS[@]}"; do
    for GAP in "${GAP_THRESHOLDS[@]}"; do
        TAG="vix${VF}_gap$(echo "$GAP" | tr '.' '_')"
        OUT="data/backtest/sweep_robustness_v4/$TAG"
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
echo "=== Grid done. Run: python3 scripts/robustness_analysis.py data/backtest/sweep_robustness_v4 ==="
