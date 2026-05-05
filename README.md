# project-alpha

A production-grade C++26 quantitative trading data engine for Nifty 50 option chains.

Fetches 1-minute OHLCV + OI candles for all active NIFTY CE/PE strikes from the Zerodha Kite Connect REST API and writes them as CSV files for downstream consumption.

## Architecture

- **Historical data**: sourced externally (True Data) and ingested separately
- **Daily incremental**: this engine runs once per day after Indian market close to fetch all active option chain strikes

```mermaid
graph TB
    subgraph CLI["alpha-ingest (CLI)"]
        direction LR
        A1[auth]
        A2[sync-instruments]
        A3[fetch-daily / fetch-chain]
    end

    subgraph Core["Core Layers"]
        direction TB
        HTTP["CurlHttpClient\n(libcurl · gzip · TLS)"]
        AUTH["KiteSessionProvider\n+ KiteAuthFlow"]
        REG["InstrumentsFetcher\n+ TokenRegistry"]
        FETCH["KiteFetcher\n(1-min OHLCV+OI)"]
    end

    subgraph External["External"]
        KAPI["Zerodha Kite Connect API"]
    end

    subgraph Storage["Local Storage"]
        ENV[".env\ncredentials"]
        SESSION["data/.session.json\naccess token"]
        DB[("data/registry.db\nSQLite WAL")]
        CSV["data/chains/\n&lt;expiry&gt;_&lt;date&gt;.csv"]
        ARCH["data/instruments/\nNFO CSVs archive"]
    end

    A1 --> AUTH
    A2 --> REG
    A3 --> REG
    A3 --> FETCH

    AUTH --> HTTP
    REG  --> HTTP
    FETCH --> HTTP

    HTTP --> KAPI

    AUTH   --> ENV
    AUTH   <--> SESSION
    REG    --> DB
    REG    --> ARCH
    A3     --> CSV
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

### Daily workflow (from the US)

Indian market closes at 15:30 IST (~05:00 EST). Run this once per day:

```bash
cd ~/Personal/project-alpha && \
caffeinate -i ./build/alpha-ingest sync-instruments && \
caffeinate -i ./build/alpha-ingest fetch-daily $(date +%Y-%m-%d)
```

Output lands in `data/chains/<expiry>_<date>.csv` — one file per active expiry.

## Output format

```
tradingsymbol,instrument_token,strike,type,timestamp_ms,open,high,low,close,volume,oi
NIFTY26MAY24000CE,12345678,24000,CE,1746340500000,185.0,190.5,183.0,188.5,1200,45000
```

`timestamp_ms` is UTC epoch milliseconds. In Python: `pd.to_datetime(ts, unit='ms', utc=True)`.

## Project structure

```
src/
  auth/         Kite Connect OAuth flow and session management
  fetcher/      1-minute candle fetcher (KiteFetcher)
  http/         libcurl RAII wrapper
  registry/     SQLite-backed instrument token registry
  utils/        env loader, SHA-256, IST timezone helpers
data/
  .session.json Cached Kite access token (gitignored)
  instruments/  Daily archived NFO instruments CSVs
  chains/       Output — one CSV per expiry per date
  registry.db   SQLite instrument registry
```