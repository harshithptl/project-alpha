#!/usr/bin/env bash
# Sweep EOD exit time for 0DTE NIFTY straddle.
# All params locked to final_v2 config. Only exit_time varies.
# Usage: ./scripts/sweep_exit.sh

set -euo pipefail
# shellcheck source=lib/final_v2_config.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib/final_v2_config.sh"

EXIT_TIMES=("13:00" "13:30" "14:00" "14:30" "15:00" "15:15" "15:25")

echo "=== Exit time sweep (final_v2 config): ${EXIT_TIMES[*]} ==="
echo ""

for ET in "${EXIT_TIMES[@]}"; do
    TAG="exit_$(echo "$ET" | tr ':' '_')"
    OUT="data/backtest/sweep_exit/$TAG"
    echo "--- exit=$ET ---"
    "$BINARY" backtest \
        "$TRUEDATA" "$SPOT" "$FROM" "$TO" \
        "$WING" "$SL" "$SLIP" "$OUT" "$ET" \
        "$VIX_CAP" "$VIX_FLOOR" "$DELTA" "$PT" \
        "$PE_EXTRA" "$ENTRY" "$MIN_SLIP_PASSIVE" "$MIN_SLIP_AGGR" "$KS" \
        "$MIN_CREDIT" "$GAP" "$VIX_LOT_SCALE"
    echo ""
done

echo "=== Sweep done. Run: python3 scripts/exit_analysis.py ==="
