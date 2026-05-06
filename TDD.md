# Project Alpha — Technical Design Document (TDD)

**Version:** 0.4 (Living Document — Updated Post-Implementation)
**Author:** Lead Developer
**Date:** 2026-05-06
**Status:** Spot price capture shipped. Next: backtesting engine → iron butterfly strategy.

---

## Implementation Status

| Component | Status | Notes |
|---|---|---|
| HTTP layer (libcurl RAII) | ✅ Done | `src/http/curl_http_client.cpp` |
| Kite Connect auth + session cache | ✅ Done | `src/zerodha/auth/kite/` — SHA-256 checksum, `.session.json` |
| Instrument registry (SQLite WAL) | ✅ Done | `src/zerodha/registry/` — STRICT tables, batch upsert |
| Candle fetcher (`KiteFetcher`) | ✅ Done | Refactored to inherit `KiteApiBase`; same public API |
| CLI: `auth` | ✅ Done | Interactive OAuth — paste request_token from browser |
| CLI: `sync-instruments` | ✅ Done | Downloads NFO CSV, archives to `data/instruments/`, upserts registry |
| CLI: `fetch-daily` | ✅ Done | All active NIFTY expiries for a date; idempotent `.tmp`→`.csv` rename |
| CLI: `fetch-chain` | ✅ Done | Single expiry, custom date range |
| CLI: `test-fetch` | ✅ Done | Smoke test — NIFTY 50 index candles |
| Retry logic | ✅ Done | `fetch_with_retry()` — 3 retries, 1s→2s→4s exponential backoff |
| Idempotent output | ✅ Done | `.tmp` file + atomic rename; skip completed `.csv` files |
| Daily automation (launchd) | ✅ Done | `scripts/daily-fetch.sh` + launchd plist — fires 11:00 AM Mon–Fri |
| TrueData CSV parser | ✅ Done | mmap + `from_chars` + parallel load; flat `data/trueData/` dir, multi-date files, per-row date parsing |
| `KiteApiBase` (OOP refactor) | ✅ Done | Base class: `authorized_get` + `parse_candle_response`; `KiteFetcher`, `InstrumentsFetcher`, `SpotFetcher` all inherit it |
| Index spot price capture | ✅ Done | `SpotFetcher`: live LTP/OHLC (`/quote/ltp`, `/quote/ohlc`) + historical candles with 59-day chunking. Config-driven via `config/index_tokens.toml` |
| CLI: `spot-ltp`, `spot-ohlc` | ✅ Done | Live index quotes |
| CLI: `spot-history` | ✅ Done | Historical candles → `data/spot/<name>_<from>_<to>.csv` |
| Backtesting engine (C++) | ⬜ Planned | Load option chain + spot; simulate iron butterfly |
| Iron butterfly strategy | ⬜ Planned | 0DTE Tuesday, ATM sell + OTM wings |
| Parquet storage (Phase 3) | ⬜ Planned | Replace CSV; ~5-10x compression, mmap-friendly |
| Gap detection | ⬜ Planned | Scan for missing bars across TrueData + Kite data |

---

## 1. Mission Statement

Build a **high-performance, crash-resilient C++26 engine** that archives 1-minute OHLCV+OI data for the complete Nifty 50 option chain — every active CE and PE strike — and maintains that archive via a daily sync triggered after Indian market close.

**Data sources:**
- **History (2020 → present):** TrueData — paid vendor CSV export. One file per instrument, 1-minute bars, sparse format.
- **Daily incremental (today forward):** Zerodha Kite Connect REST API. Fetched once per day after market close.

**Design philosophy:** Every component is written to production systems standards — RAII throughout, no raw owning pointers, `std::expected<T,E>` for error propagation, no silent failures.

---

## 2. Data Sources

### 2.1 Zerodha Kite Connect (Daily Incremental)

Zerodha's `historical_data` endpoint is used exclusively for **daily top-up** — fetching the most recent trading day's 1-minute candles after market close. It is not used for historical backfill.

**API details:**
- **Cost:** ₹500/month (reduced from ₹2000 previously)
- **Rate limit:** 3 historical API requests per second
- **Date format:** IST strings — `"YYYY-MM-DD HH:MM:SS"` — the API interprets inputs as IST
- **Candle response:** 6 fields (timestamp, open, high, low, close, volume) + OI as 7th field for F&O
- **Instrument token problem:** Tokens are only available in the live NFO instruments list; expired contracts disappear. Solved by archiving daily NFO snapshots via `sync-instruments`

**NIFTY option chain specifics:**
- **Weekly expiry day: Tuesday** (changed from Thursday in late 2024)
- Index token: 256265 (NIFTY 50 spot)
- Active expiries per day: typically 15–20 (nearest weekly + monthlies + quarterly)
- Strikes per expiry: 100–200 CE+PE pairs
- Total tokens per daily fetch: ~788 for a full run (observed on 2026-05-04)

**Daily workflow:**
```bash
# Indian market closes 15:30 IST ≈ 05:00 EST
cd ~/Personal/project-alpha && \
caffeinate -i ./build/alpha-ingest sync-instruments && \
caffeinate -i ./build/alpha-ingest fetch-daily $(date +%Y-%m-%d)
```

`caffeinate -i` is a macOS built-in that prevents the system from idle-sleeping during the run.

**Output:** `data/chains/<expiry>_<date>.csv` — one file per active expiry per date.

```
tradingsymbol,instrument_token,strike,type,timestamp_ms,open,high,low,close,volume,oi
NIFTY26MAY24000CE,12345678,24000,CE,1746340500000,185.0,190.5,183.0,188.5,1200,45000
```

`timestamp_ms` is UTC epoch milliseconds. In Python: `pd.to_datetime(ts, unit='ms', utc=True)`.

---

### 2.2 TrueData (Historical — 2020 → Present)

TrueData provides the full NIFTY option chain history as CSV exports. This is the authoritative source for backtesting.

**File naming convention:**
```
{underlying}{YYMMDD}{strike}{type}.csv
```
Examples:
- `NIFTY22112417350CE.csv` → NIFTY, expiry 24-Nov-2022, strike 17350, CE
- `NIFTY22112418000PE.csv` → NIFTY, expiry 24-Nov-2022, strike 18000, PE

Parsing the filename:
- `underlying` = first alphabetic prefix (`NIFTY`)
- `YYMMDD` = next 6 digits — expiry date in YY-MM-DD format (221124 = 2022-11-24)
- `strike` = next run of digits until the type suffix (`17350`)
- `type` = last 2 chars (`CE` or `PE`)

**File format (no header row):**
```
YYYYMMDD,HH:MM,open,high,low,close,volume,oi
20221006,09:24,523.95,526.00,523.95,526.00,202,100
20221006,09:29,526.00,527.95,525.00,526.90,186,100
```

| Column | Type | Notes |
|---|---|---|
| date | `YYYYMMDD` | IST calendar date |
| time | `HH:MM` | IST wall-clock time of candle open |
| open | float | |
| high | float | |
| low | float | |
| close | float | |
| volume | int | Contracts traded (NIFTY lot size = 75 currently; was 50 pre-2024) |
| oi | int | Open interest at candle close |

**Key properties:**
- **Sparse:** missing minutes simply absent — not zero-filled. A file may have 10 rows or 370 rows depending on liquidity.
- **IST timestamps:** same timezone convention as Kite API.
- **No header row.**
- **Gap between rows is meaningful:** missing bar = zero trades that minute (far OTM or illiquid).

---

## 3. Instrument Token Problem (Solved)

**The constraint:** Zerodha's instruments endpoint only returns *currently live* contracts. Expired contracts disappear. You need an instrument token to call `historical_data`.

**Solution — Daily NFO archive:**

`sync-instruments` downloads `GET https://api.kite.trade/instruments/NFO` (no auth required) daily after market open and:
1. Archives a copy to `data/instruments/YYYYMMDD.csv`
2. Upserts all NIFTY option contracts into `data/registry.db` (SQLite WAL)

Because tokens are captured every day they are live, the registry accumulates a complete historical token map. An NIFTY strike that expired last month still has its token in the registry.

**Token Registry Schema (implemented, SQLite STRICT + WAL):**
```sql
CREATE TABLE instruments (
    tradingsymbol       TEXT    NOT NULL,
    exchange            TEXT    NOT NULL,
    instrument_token    INTEGER NOT NULL,
    name                TEXT    NOT NULL,
    expiry              TEXT    NOT NULL,
    strike              REAL    NOT NULL,
    instrument_type     TEXT    NOT NULL,
    lot_size            INTEGER,
    last_seen           TEXT    NOT NULL,
    PRIMARY KEY (tradingsymbol, exchange)
) STRICT;

CREATE INDEX idx_expiry ON instruments(name, expiry, instrument_type);
```

`last_seen` is updated on every `sync-instruments` run; the primary key is `(tradingsymbol, exchange)` — not `instrument_token` — because tokens can theoretically be reassigned but tradingsymbols are deterministic.

---

## 4. Rate Limiting and Retry

**Current implementation (serial with sleep):**

`fetch_with_retry()` issues requests sequentially with a 350ms inter-request delay to stay under the 3 req/s limit. On failure:
- `is_retryable()` errors (curl timeout = error 28, HTTP 5xx, HTTP 429): retry up to 3 times with 1s→2s→4s exponential backoff
- Non-retryable errors: logged, counted as `failed`; fetch continues to next instrument

Idempotency: each expiry output file follows the pattern:
```
data/chains/<expiry>_<date>.csv       ← completed, skip on re-run
data/chains/<expiry>_<date>.csv.tmp   ← partial, deleted and re-fetched
```

**Planned (Phase 2):** Replace serial loop with `curl_multi` for concurrent requests, proper token-bucket rate limiter (lock-free CAS), and per-day call budget tracking in SQLite.

---

## 5. IST Timezone Handling

**The invariant:** All timestamps on disk are **UTC unix milliseconds (int64)**. All market-hours logic operates in IST (UTC+5:30).

**Implementation:** IST is a **fixed UTC+5:30 offset** — no DST, no IANA database required.

```cpp
// src/utils/timezone.hpp
inline constexpr auto kISTOffset = std::chrono::hours{5} + std::chrono::minutes{30};
```

All timezone functions use plain chrono arithmetic with this constant. `std::chrono::locate_zone` / `zoned_time` are intentionally avoided — LLVM 22 does not expose these APIs on macOS without a system timezone database, and the fixed-offset approach is simpler and more portable.

Key functions in `src/utils/timezone.hpp`:
- `parse_kite_timestamp()` — parses `"2017-12-15T09:15:00+0530"` → UTC epoch ms
- `to_kite_date_str()` — UTC `time_point` → `"YYYY-MM-DD HH:MM:SS"` (IST string for Kite API)
- `parse_login_expiry()` — parses login_time IST string → session expiry UTC time_point (06:00 IST next day)
- `session_bounds()` — given a `year_month_day`, returns open (09:15 IST) and close (15:30 IST) as UTC ms

---

## 6. Auth Flow

Option A (implemented — interactive paste):

```
$ ./build/alpha-ingest auth
Open this URL in your browser:
  https://kite.zerodha.com/connect/login?api_key=abc123&v=3

After login, paste the request_token from the redirect URL: _______
```

Token exchange: `POST /session/token` with `checksum = SHA256(api_key + request_token + api_secret)`. Access token cached in `data/.session.json`.

Session expiry: tokens expire at **06:00 IST** the following day (Zerodha regulatory requirement). `parse_login_expiry()` computes this from the `login_time` field in the session response.

---

## 7. Build System (macOS arm64)

Four fixes were required to build cleanly with Homebrew LLVM 22 + cmake 4.2.3:

1. **LLVM 22 availability guards** — `from_chars` (float) and chrono APIs annotated as requiring macOS 26. Fixed: `-D_LIBCPP_DISABLE_AVAILABILITY`.
2. **LLVM/Apple libc++ ABI mismatch** — compiled against LLVM 22 headers but linked Apple's older runtime → `__hash_memory` undefined. Fixed: `-L/opt/homebrew/opt/llvm/lib/c++ -Wl,-rpath,...`.
3. **cmake 4.2.3 `FindThreads` failure** — `CMAKE_OSX_SYSROOT` empty in `try_compile`. Fixed: `execute_process(xcrun --show-sdk-path)` at top of CMakeLists.txt.
4. **Generator expressions with spaces** — `$<$<CONFIG:Debug>:-O0 -g3 ...>` passed as one token. Fixed: each flag in its own `$<$<CONFIG:Debug>:flag>`.

---

## 8. Project Structure (Current)

```
project-alpha/
├── CMakeLists.txt
├── vcpkg.json
├── .clangd
├── .env.example
├── TDD.md
├── config/
│   └── index_tokens.toml             # NIFTY/BANKNIFTY/VIX token+symbol mapping (user-maintainable)
│
├── src/
│   ├── main.cpp                      # CLI dispatcher (all subcommands)
│   │
│   ├── core/                         # Shared types — no external dependencies
│   │   ├── error.hpp                 # Error struct + Code enum
│   │   └── candle_record.hpp         # CandleRecord (32 bytes, 1-min OHLCV+OI)
│   │
│   ├── http/                         # Shared HTTP infrastructure
│   │   └── curl_http_client.{hpp,cpp} # RAII CURL* wrapper, std::expected errors
│   │
│   ├── utils/                        # Shared utilities
│   │   ├── env_loader.hpp            # .env KEY=VALUE parser
│   │   ├── sha256.{hpp,cpp}          # OpenSSL EVP_Digest wrapper
│   │   └── timezone.hpp              # IST ↔ UTC using fixed kISTOffset
│   │
│   ├── zerodha/                      # All Kite Connect / Zerodha code
│   │   ├── kite_api_base.{hpp,cpp}   # Base class: authorized_get + parse_candle_response
│   │   ├── auth/
│   │   │   ├── session.hpp           # Session struct (token, expiry, user info)
│   │   │   ├── i_session_provider.hpp # Abstract session interface
│   │   │   └── kite/
│   │   │       ├── kite_credentials.hpp
│   │   │       ├── kite_auth_flow.{hpp,cpp}
│   │   │       └── kite_session_provider.{hpp,cpp}
│   │   ├── fetcher/
│   │   │   └── kite_fetcher.{hpp,cpp}  # : KiteApiBase — option candle fetch
│   │   ├── registry/
│   │   │   ├── instrument_record.hpp
│   │   │   ├── instruments_fetcher.{hpp,cpp}  # : KiteApiBase — NFO CSV download
│   │   │   └── token_registry.{hpp,cpp}
│   │   └── spot/
│   │       ├── index_registry.{hpp,cpp}  # TOML-driven name→{token,symbol} mapping
│   │       └── spot_fetcher.{hpp,cpp}    # : KiteApiBase — live LTP/OHLC + historical
│   │
│   └── truedata/                     # TrueData historical CSV parser
│       ├── instrument_meta.hpp
│       ├── truedata_parser.hpp
│       └── truedata_parser.cpp       # mmap + from_chars, parallel load via std::async
│
└── data/                             # gitignored
    ├── .session.json                 # Cached Kite access token
    ├── instruments/                  # Daily archived NFO instrument CSVs
    ├── chains/                       # Option chain CSVs — one per expiry per date
    ├── spot/                         # Index historical candle CSVs from spot-history
    ├── trueData/                     # 59,459 flat TrueData CSV files (one per instrument)
    └── registry.db                   # SQLite instrument registry
```

---

## 9. Dependency Stack

| Library | Purpose | Status |
|---|---|---|
| `libcurl` | HTTPS REST client — TLS, gzip, keepalive | Integrated |
| `simdjson` | SIMD JSON parsing — on-demand zero-copy API | Integrated |
| `sqlite3` | Token registry | Integrated |
| `spdlog` | Structured logging | Integrated |
| `toml++` | Config parsing | Integrated — `config/index_tokens.toml` loaded by `IndexRegistry` |
| `OpenSSL` | SHA-256 for Kite checksum | Integrated |
| `libarrow` + `libparquet` | Parquet I/O (Phase 3) | Not yet |

---

## 10. Next Tasks — Roadmap

### Task 1: TrueData CSV Parser

Parse historical option chain data from TrueData exports into a unified in-memory representation compatible with the backtesting engine.

**Scope:**
- Parse filename to extract `(underlying, expiry_date, strike, option_type)`
- Parse file body: `YYYYMMDD,HH:MM,open,high,low,close,volume,oi` (no header, sparse bars, IST)
- Convert IST `date+time` → UTC epoch milliseconds using `kISTOffset`
- Represent missing bars as absent (not zero-filled) — preserve sparse semantics
- Batch-load a full expiry's CE+PE files into a single sorted in-memory structure

**Suggested interface:**
```cpp
struct CandleBar {
    int64_t timestamp_ms;  // UTC epoch ms
    float   open, high, low, close;
    int32_t volume, oi;
};

struct OptionSeries {
    std::string underlying;
    std::chrono::year_month_day expiry;
    float       strike;
    std::string option_type;   // "CE" or "PE"
    std::vector<CandleBar> bars;  // sorted by timestamp_ms
};

// Load all CE/PE files for a single expiry from a directory
std::vector<OptionSeries> load_truedata_expiry(
    std::filesystem::path data_dir,
    std::string_view underlying,
    std::chrono::year_month_day expiry);
```

**File:** `src/truedata/truedata_parser.{hpp,cpp}`

---

### Task 2: Index Spot Price Capture ✅ Done

**Implemented:** `src/zerodha/spot/` + `config/index_tokens.toml`

**Architecture (`KiteApiBase` inheritance hierarchy):**
```
KiteApiBase  (authorized_get + parse_candle_response)
  ├── KiteFetcher        — option historical candles
  ├── InstrumentsFetcher — NFO instruments list
  └── SpotFetcher        — live quotes + index historical candles
```

**`config/index_tokens.toml`** (user-maintainable, no recompile):
```toml
[NIFTY]    token = 256265  symbol = "NSE:NIFTY 50"
[BANKNIFTY] token = 260105 symbol = "NSE:NIFTY BANK"
[VIX]      token = 264969  symbol = "NSE:INDIA VIX"
```

**Live quotes (market hours only):**
```bash
./build/alpha-ingest spot-ltp  NIFTY        # last traded price
./build/alpha-ingest spot-ohlc BANKNIFTY    # OHLC + last price
```

**Historical candles (years of data, auto-chunked):**
```bash
./build/alpha-ingest spot-history NIFTY 2020-01-01 2026-01-01
# → data/spot/NIFTY_2020-01-01_2026-01-01.csv
```

Rate limit: 59-day chunks, 350ms between chunks (~39 calls for 6 years ≈ 21 seconds total).

Output format (same `CandleRecord` layout as option chain CSVs):
```
timestamp_ms,open,high,low,close,volume
1577691900000,12221.65,12241.10,12210.50,12227.00,0
```

---

### Task 3: C++ Backtesting Engine

Load option chain data (TrueData CSVs + Kite incremental CSVs) and simulate iron butterfly trades for historical analysis.

**Design:**
```
BacktestEngine
  ├── DataLoader       — loads OptionSeries for a date range (TrueData + Kite)
  ├── StrategyRunner   — iterates over 0DTE Tuesdays, calls strategy::on_bar()
  ├── PositionManager  — tracks open legs, P&L per trade
  └── ResultsWriter    — outputs trade log CSV for Python plotting
```

**Output per trade:**
```
date,expiry,atm_strike,entry_time_ms,exit_time_ms,
sell_ce_strike,sell_pe_strike,buy_ce_strike,buy_pe_strike,
entry_pnl,exit_pnl,net_pnl,max_loss,status
```

**File:** `src/backtest/`

---

### Task 4: Iron Butterfly Strategy (0DTE)

**Setup (enter at 09:15–09:30 IST on expiry Tuesday):**
1. Determine ATM strike from NIFTY spot at entry time (round to nearest 50)
2. Sell ATM CE + ATM PE (short straddle — the body)
3. Buy OTM CE + OTM PE (protection — the wings, typically ±200–300 points from ATM)

**Exit rules:**
- Primary: EOD (15:25 IST, before market close)
- Stop-loss: net position loss exceeds X% of max premium collected (parameter)

**Parameters to tune via backtest:**
- Wing width (e.g., ±100, ±200, ±300 points)
- Entry time window (09:15 vs 09:30)
- Stop-loss threshold (25%, 50%, 100% of premium)
- Days to backtest: all Tuesdays where NIFTY weekly expiry exists (2022–present)

**File:** `src/backtest/strategy/iron_butterfly.{hpp,cpp}`

---

### Task 5: Parquet Storage (Phase 3)

Replace per-expiry-per-date CSV output with Parquet files for the final archive:
- ~5-10x compression vs CSV
- Column-store layout for fast analytical reads (time-range scans, strike slices)
- Compatible with Python (`pandas`, `polars`, `pyarrow`) for charting

**Schema:** unchanged from implementation status table above. One Parquet file per expiry, sorted by `(strike ASC, option_type ASC, timestamp_ms ASC)`.

---

### Task 6: Gap Detection

After each `fetch-daily` run or TrueData import, scan for missing bars:
- Expected: 375 bars per instrument per trading day (09:15–15:29 IST inclusive)
- Legitimate zero-bar minutes: far OTM with no trades (sparse is OK)
- True gap: entire trading day missing for a known-active instrument

Report format: instrument × date matrix with gap counts and % completeness.

---

## 11. Open Questions

| # | Question | Status |
|---|---|---|
| 1 | Does `historical_data` accept tokens for expired contracts? | Confirmed yes (community + tested) |
| 2 | Max window for `interval=minute` — 60 days? | Confirmed in practice |
| 3 | TrueData lot size convention — contracts or lots? | To verify: compare volume vs exchange data |
| 4 | NIFTY weekly expiry day — consistently Tuesday going forward? | Confirmed Tuesday as of late 2024 |
| 5 | NIFTY lot size history — when did it change from 50→75? | To verify for correct P&L calculation |

---

## 12. Credentials & Configuration

**`.env` (never committed):**
```
KITE_API_KEY=xxxxxxxxxxxx
KITE_API_SECRET=yyyyyyyyyyyyyyyy
```
Session token stored separately in `data/.session.json` and refreshed via `auth` command.

**System cron (daily sync, post-market):**
```cron
# IST 15:40 = UTC 10:10
10 10 * * 2-6  cd ~/Personal/project-alpha && \
               caffeinate -i ./build/alpha-ingest sync-instruments && \
               caffeinate -i ./build/alpha-ingest fetch-daily $(date +%Y-%m-%d) \
               >> ~/Personal/project-alpha/data/ingest.log 2>&1
```

Note: runs Mon–Fri UTC (= Tue–Sat IST; Indian market trades Mon–Fri IST).
