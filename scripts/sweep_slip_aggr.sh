#!/usr/bin/env bash
# Stress-test aggressive (SL/kill-switch) fill slippage.
# Sweeps min_abs_aggr from ₹3 (baseline) to ₹20 (black-swan proxy).
# All other parameters are locked to the final_v2 config.
# Usage: ./scripts/sweep_slip_aggr.sh

set -euo pipefail
# shellcheck source=lib/final_v2_config.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/final_v2_config.sh"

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
