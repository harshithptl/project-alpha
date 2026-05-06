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

# Weekday check in IST (market is closed on weekends)
DOW=$(TZ=Asia/Kolkata date +%u)   # 1=Mon … 7=Sun
if [[ $DOW -ge 6 ]]; then
    echo "Weekend in IST — skipping."
    exit 0
fi

if [[ ! -f "$PROJECT_DIR/data/.session.json" ]]; then
    echo "ERROR: No session file. Run: ./build/alpha-ingest auth"
    notify "Auth needed — run ./build/alpha-ingest auth"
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
