#!/usr/bin/env bash
# Final v2 strategy parameters — lock to these for all sensitivity sweeps and
# vary only the one parameter under study.
#
# Parameter order mirrors the alpha-ingest backtest CLI:
#   td_dir spot_dir from to wing sl slip out exit_time
#   vix_cap vix_floor delta pt pe_extra entry
#   min_slip_passive min_slip_aggr ks min_credit gap vix_lot_scale

# shellcheck source=base_config.sh
source "$(dirname "${BASH_SOURCE[0]}")/base_config.sh"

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
KS=10000
MIN_CREDIT=0
GAP=0.012
VIX_LOT_SCALE=20
