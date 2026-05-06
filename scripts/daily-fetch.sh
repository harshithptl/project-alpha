#!/bin/bash
# Runs after manual auth — fetches today's NIFTY option chain from Kite.
# Triggered by launchd at 09:15 AM local time on weekdays.

set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LOG_FILE="$PROJECT_DIR/logs/daily-fetch.log"
mkdir -p "$PROJECT_DIR/logs"

notify() { osascript -e "display notification \"$1\" with title \"project-alpha\"" 2>/dev/null || true; }

exec >> "$LOG_FILE" 2>&1
echo ""
echo "--- $(date -u +%Y-%m-%dT%H:%M:%SZ) ---"

trap 'notify "FAILED — check logs/daily-fetch.log"' ERR

# Weekday check in IST (market is closed on weekends)
DOW=$(TZ=Asia/Kolkata date +%u)   # 1=Mon … 7=Sun
if [[ $DOW -ge 6 ]]; then
    echo "Weekend in IST — skipping."
    exit 0
fi

SESSION="$PROJECT_DIR/data/.session.json"
if [[ ! -f "$SESSION" ]]; then
    echo "ERROR: No session file. Run: ./build/alpha-ingest auth"
    notify "Auth needed — run ./build/alpha-ingest auth"
    exit 1
fi

# Check session has not expired (parse expires_at_unix from the JSON)
EXPIRES=$(python3 -c "
import json, sys
try:
    print(json.load(open('$SESSION')).get('expires_at_unix', 0))
except Exception:
    print(0)
" 2>/dev/null || echo 0)
NOW=$(date +%s)
if [[ "${EXPIRES:-0}" -le "$NOW" ]]; then
    echo "ERROR: Kite session expired. Run: ./build/alpha-ingest auth"
    notify "Auth needed — session expired"
    exit 1
fi

TODAY=$(date +%Y-%m-%d)
cd "$PROJECT_DIR"

echo "sync-instruments..."
./build/alpha-ingest sync-instruments

echo "fetch-daily $TODAY..."
./build/alpha-ingest fetch-daily "$TODAY"

notify "Done — fetched $TODAY"
echo "Done."
