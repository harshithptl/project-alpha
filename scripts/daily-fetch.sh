#!/bin/bash
# Runs after manual auth — fetches today's NIFTY option chain from Kite.
# Triggered by launchd at 11:00 AM local time on weekdays.

set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TODAY=$(date +%Y-%m-%d)
LOG_FILE="$PROJECT_DIR/logs/fetch-${TODAY}.log"
mkdir -p "$PROJECT_DIR/logs"

notify() {
    # terminal-notifier (brew install terminal-notifier) is the most reliable
    # method from launchd — it's a registered macOS app with its own Notifications entry.
    # Falls back to osascript which appears under "Script Editor" in System Settings.
    if command -v terminal-notifier &>/dev/null; then
        terminal-notifier -title "project-alpha" -message "$1" -sound Glass 2>/dev/null || true
    else
        /usr/bin/osascript - <<OSASCRIPT 2>/dev/null || true
display notification "$1" with title "project-alpha" sound name "Glass"
OSASCRIPT
    fi
}

exec >> "$LOG_FILE" 2>&1

echo ""
echo "════════════════════════════════════════"
echo "  project-alpha daily fetch"
echo "  date   : $TODAY"
echo "  started: $(date -u +%Y-%m-%dT%H:%M:%SZ) UTC"
echo "════════════════════════════════════════"

trap 'echo ""; echo "✗ FAILED at $(date -u +%Y-%m-%dT%H:%M:%SZ) UTC — see above for error"; notify "FAILED — check logs/fetch-${TODAY}.log"' ERR

# Weekday check using local (US) date — TODAY is already a US date and the
# Kite API returns completed candles for any past date regardless of call time.
# Using IST here was wrong: after ~6:30 PM EDT the IST clock rolls to Saturday,
# blocking valid Friday manual runs even though the data is available.
DOW=$(date +%u)   # 1=Mon … 7=Sun (local time)
if [[ $DOW -ge 6 ]]; then
    echo "Market closed — weekend. Nothing to fetch."
    exit 0
fi

SESSION="$PROJECT_DIR/data/.session.json"
if [[ ! -f "$SESSION" ]]; then
    echo "✗ No Kite session file found."
    echo "  Fix: cd $PROJECT_DIR && ./build/alpha-ingest auth"
    notify "Auth needed — no session file"
    exit 1
fi

# Verify session has not expired (parse expires_at_unix from JSON)
EXPIRES=$(python3 -c "
import json
try:
    print(json.load(open('$SESSION')).get('expires_at_unix', 0))
except Exception:
    print(0)
" 2>/dev/null || echo 0)
NOW=$(date +%s)
EXPIRES_HUMAN=$(date -r "${EXPIRES:-0}" '+%Y-%m-%d %H:%M:%S %Z' 2>/dev/null || echo "unknown")
if [[ "${EXPIRES:-0}" -le "$NOW" ]]; then
    echo "✗ Kite session expired at $EXPIRES_HUMAN."
    echo "  Fix: cd $PROJECT_DIR && ./build/alpha-ingest auth"
    notify "Auth needed — session expired at $EXPIRES_HUMAN"
    exit 1
fi
echo "✓ Session valid until $EXPIRES_HUMAN"

cd "$PROJECT_DIR"

echo ""
echo "── Step 1/2: sync-instruments ──────────"
./build/alpha-ingest sync-instruments

echo ""
echo "── Step 2/2: fetch-daily $TODAY ────────"
./build/alpha-ingest fetch-daily "$TODAY"

echo ""
echo "✓ Done at $(date -u +%Y-%m-%dT%H:%M:%SZ) UTC"
notify "Done — fetched $TODAY"
