# project-alpha

A production-grade C++26 quantitative trading data engine for Nifty 50 option chains.

Fetches 1-minute OHLCV + OI candles for all active NIFTY CE/PE strikes from the Zerodha Kite Connect REST API and writes them as CSV files for downstream consumption.

## Architecture

- **Historical data**: sourced externally (True Data) and ingested separately
- **Daily incremental**: this engine runs once per day after Indian market close to fetch all active option chain strikes

```mermaid
graph LR
    subgraph CLI["alpha-ingest (CLI)"]
        A1[auth]
        A2[sync-instruments]
        A3[fetch-daily\nfetch-chain]
    end

    subgraph Engine["Engine"]
        AUTH["Auth\n(session cache)"]
        REG["Instrument Registry\n(SQLite WAL)"]
        FETCH["Candle Fetcher\n(1-min OHLCV+OI)"]
        HTTP["HTTP Client\n(libcurl · TLS · gzip)"]
    end

    KAPI[("Zerodha\nKite API")]

    subgraph Store["Storage"]
        DB[("registry.db")]
        CSV["data/chains/\n*.csv"]
    end

    A1 --> AUTH
    A2 --> REG
    A3 --> REG & FETCH

    AUTH & REG & FETCH --> HTTP
    HTTP --> KAPI

    REG  --> DB
    FETCH --> CSV
```

## Prerequisites

- macOS (arm64), Clang via Homebrew LLVM or Apple Clang 17+
- CMake >= 3.25
- vcpkg
- A Kite Connect API subscription

## Build

```bash
# 1. Install vcpkg dependencies
~/vcpkg/vcpkg install

# 2. Configure
cmake -B build \
  -DCMAKE_TOOLCHAIN_FILE=~/vcpkg/scripts/buildsystems/vcpkg.cmake \
  -DCMAKE_BUILD_TYPE=Release

# 3. Build
cmake --build build
```

## Setup

Copy `.env.example` to `.env` and fill in your Kite API credentials:

```bash
cp .env.example .env
# edit .env — set KITE_API_KEY and KITE_API_SECRET
```

## Usage

```bash
# Authenticate (interactive — once per trading day, token expires at 06:00 IST)
./build/alpha-ingest auth

# Download today's NFO instruments into the local SQLite registry
./build/alpha-ingest sync-instruments

# Fetch all active NIFTY option chain strikes for a given date
./build/alpha-ingest fetch-daily YYYY-MM-DD

# Smoke test: fetch NIFTY 50 index candles for a fixed week (no registry needed)
./build/alpha-ingest test-fetch
```

### Daily workflow (from the US) — automated

Indian market closes at 15:30 IST ≈ 06:00 EDT. A `launchd` agent fires at **09:15 AM local time Mon–Fri** automatically.

**One-time setup (already done if you cloned this repo):**
```bash
cp scripts/com.projectalpha.daily.plist ~/Library/LaunchAgents/
launchctl load ~/Library/LaunchAgents/com.projectalpha.daily.plist
```

**Daily action (yours — ~30 seconds):**
```bash
# Each morning after 06:00 EDT, before 09:15 AM:
./build/alpha-ingest auth   # interactive OAuth — paste request_token from browser
```

The `launchd` agent then runs at 09:15 AM:
```bash
./build/alpha-ingest sync-instruments
./build/alpha-ingest fetch-daily $(date +%Y-%m-%d)
```

Output lands in `data/chains/<expiry>_<date>.csv` — one file per active expiry.
A macOS notification fires on completion (or on auth failure).

> **Why you must auth on the same day:** Kite tokens expire at 06:00 IST (00:30 UTC).
> Instrument tokens for expired contracts are purged from the NFO list the next business day —
> running `sync-instruments` after expiry will miss those contracts permanently.

## Output format

```
tradingsymbol,instrument_token,strike,type,timestamp_ms,open,high,low,close,volume,oi
NIFTY26MAY24000CE,12345678,24000,CE,1746340500000,185.0,190.5,183.0,188.5,1200,45000
```

`timestamp_ms` is UTC epoch milliseconds. In Python: `pd.to_datetime(ts, unit='ms', utc=True)`.

## Project structure

```
src/
  core/         Shared types — error.hpp, candle_record.hpp
  http/         libcurl RAII wrapper
  utils/        env loader, SHA-256, IST timezone helpers
  zerodha/      All Kite Connect code
    auth/       OAuth flow, session cache, credentials
    fetcher/    1-minute candle fetcher (KiteFetcher)
    registry/   SQLite-backed instrument token registry
  truedata/     TrueData CSV parser — mmap + from_chars, parallel load
data/
  .session.json Cached Kite access token (gitignored)
  instruments/  Daily archived NFO instruments CSVs
  chains/       Output — one CSV per expiry per date
  trueData/     TrueData exports: NSE_OPT_1MIN_YYYYMMDD/
  registry.db   SQLite instrument registry
```