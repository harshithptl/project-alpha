# Project Alpha — Technical Design Document (TDD)

**Version:** 0.5 (Living Document — Updated Post-Implementation)
**Author:** Lead Developer
**Date:** 2026-05-08
**Status:** Spot price capture shipped. Backtesting engine architecture finalized — implementation begins next.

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
| Lot size calendar | ⬜ Planned | `engine/lot_size_calendar.hpp` — full NIFTY history 2000–present |
| Expiry calendar | ⬜ Planned | `engine/expiry_calendar.{hpp,cpp}` — valid 0DTE days; Thu→Tue Sep 1 2025 changeover |
| Data layer (chain + spot loaders) | ⬜ Planned | `src/backtest/data/` — TrueData wrapper + spot CSV reader |
| Backtest engine + execution sim | ⬜ Planned | `src/backtest/engine/` — bar merger, runner, fill simulator |
| Iron butterfly strategy | ⬜ Planned | `src/backtest/strategy/iron_butterfly.{hpp,cpp}` — implements `IStrategy` |
| Position + portfolio | ⬜ Planned | `src/backtest/position/` — legs, multi-leg trades, running P&L |
| Tax calculator | ⬜ Planned | `src/backtest/metrics/tax_calculator.{hpp,cpp}` — STT, exchange, SEBI, stamp, GST |
| Metrics calculator | ⬜ Planned | `src/backtest/metrics/metrics_calculator.{hpp,cpp}` — Sharpe, drawdown, EV |
| Results writer | ⬜ Planned | `src/backtest/output/results_writer.{hpp,cpp}` — trade CSV + summary CSV |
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
- **Weekly expiry day: Tuesday** (changed from Thursday effective September 1, 2025)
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
| volume | int | Contracts traded (lot size varies — see Section 10.2) |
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
│   ├── truedata/                     # TrueData historical CSV parser
│   │   ├── instrument_meta.hpp
│   │   ├── truedata_parser.hpp
│   │   └── truedata_parser.cpp       # mmap + from_chars, parallel load via std::async
│   │
│   └── backtest/                     # Backtesting engine (planned)
│       ├── data/
│       │   ├── i_chain_loader.hpp              # Abstract: load_day(date) → DayStore
│       │   ├── truedata_chain_loader.{hpp,cpp} # Wraps truedata::load_day()
│       │   └── spot_loader.{hpp,cpp}           # Reads data/spot/NIFTY_*.csv
│       ├── engine/
│       │   ├── lot_size_calendar.hpp           # nifty_lot_size_on(date) constexpr table
│       │   ├── expiry_calendar.{hpp,cpp}       # Valid 0DTE expiry day iterator + holidays
│       │   ├── bar_merger.{hpp,cpp}            # Merge spot + chain on timestamp_ms
│       │   ├── backtest_runner.{hpp,cpp}       # Outer loop: expiry days → strategy
│       │   └── execution_simulator.{hpp,cpp}   # Order → Fill with slippage
│       ├── strategy/
│       │   ├── i_strategy.hpp                  # Abstract strategy interface
│       │   └── iron_butterfly.{hpp,cpp}        # 0DTE iron butterfly implementation
│       ├── position/
│       │   ├── leg.hpp                         # Single option position
│       │   ├── trade.hpp                       # Multi-leg trade + P&L
│       │   └── portfolio.hpp                   # Active trades + unrealized P&L
│       ├── metrics/
│       │   ├── trade_record.hpp                # Immutable POD after trade closes
│       │   ├── tax_calculator.{hpp,cpp}        # STT, exchange, SEBI, stamp, GST
│       │   └── metrics_calculator.{hpp,cpp}    # Sharpe, drawdown, EV, win rate
│       └── output/
│           └── results_writer.{hpp,cpp}        # Trade CSV + summary CSV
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

**Data coverage:** TrueData Jan 2020 – Apr 2026 (sole historical source). Zerodha from May 2026 forward — no overlap with backtest window.

**Sample:** ~328 valid NIFTY 0DTE expiry days across 6.3 years. Thursdays through Aug 2025; Tuesdays from Sep 1 2025 onward. Days with no data are skipped and logged — not counted toward trade metrics or Sharpe.

---

#### 10.2 NIFTY Lot Size Calendar

Lot size determines P&L scale and tax amounts. For 0DTE weekly options the correct lookup key is the **expiry date** — a newly listed weekly contract adopts the lot size in effect when it was introduced, which for a 0DTE contract equals the expiry date.

| Period | Lot Size | Key transition |
|---|---|---|
| Jun 2000 – Mar 2005 | 200 | Original listing |
| Apr 2005 – Feb 22 2007 | 100 | |
| Feb 23 2007 – Oct 30 2014 | 50 | |
| Oct 31 2014 – Oct 29 2015 | 25 | |
| Oct 30 2015 – Jun 2021 | 75 | Reset in 2015 |
| Jul 2021 – Apr 25 2024 | 50 | July 2021 monthly expiry onwards |
| Apr 26 2024 – Nov 19 2024 | 25 | SEBI mandate — halved |
| Nov 20 2024 – Dec 31 2025 | 75 | SEBI ₹15L min contract value floor |
| Jan 1 2026 onward | 65 | Current as of May 2026 |

**Transition rule:** existing contracts run to their expiry at the old lot size; only newly introduced contracts use the new size. For 0DTE weekly options (introduced ~1 week before expiry), expiry date lookup is the correct and sufficient key.

```cpp
// src/backtest/engine/lot_size_calendar.hpp
[[nodiscard]] constexpr int32_t nifty_lot_size_on(std::chrono::year_month_day d) noexcept {
    using namespace std::chrono;
    if (d < 2005y/April/1)      return 200;
    if (d < 2007y/February/23)  return 100;
    if (d < 2014y/October/31)   return 50;
    if (d < 2015y/October/30)   return 25;
    if (d < 2021y/July/1)       return 75;
    if (d < 2024y/April/26)     return 50;
    if (d < 2024y/November/20)  return 25;
    if (d < 2026y/January/1)    return 75;
    return 65;
}
```

---

#### Module 1 — Data Layer (`src/backtest/data/`)

| File | Purpose |
|---|---|
| `i_chain_loader.hpp` | Abstract: `load_day(date) → DayStore` |
| `truedata_chain_loader.{hpp,cpp}` | Wraps existing `truedata::load_day()` — no new parsing logic |
| `spot_loader.{hpp,cpp}` | Parses `data/spot/NIFTY_*.csv` → map of date → `vector<CandleRecord>` |

**Missing data policy:**
- Entry bar absent (sparse TrueData) → wait for next available bar; log actual entry timestamp
- Spot bar absent for a minute → LOCF (last observation carried forward)
- Entire day absent from TrueData → skip day; record in `skipped_days` output

**Source priority:** TrueData for all historical dates (Jan 2020 – Apr 2026). `KiteChainLoader` stubbed for future forward-test mode — not used in the initial backtest.

---

#### Module 2 — Engine (`src/backtest/engine/`)

| File | Purpose |
|---|---|
| `lot_size_calendar.hpp` | `nifty_lot_size_on(date)` — see Section 10.2 |
| `expiry_calendar.{hpp,cpp}` | Iterates valid NIFTY 0DTE expiry days; embeds NSE holiday list; Thursday pre-Sep 1 2025, Tuesday from Sep 1 2025 |
| `bar_merger.{hpp,cpp}` | Merge-joins spot + chain bars on `timestamp_ms`; emits `BarEvent` |
| `backtest_runner.{hpp,cpp}` | Outer loop: iterate expiry days, load DayData one at a time, drive strategy bar-by-bar, release before next day |
| `execution_simulator.{hpp,cpp}` | `Order → Fill` with configurable per-leg slippage |

**Memory discipline:** `BacktestRunner` loads one `DayStore` at a time (~4.8 MB peak), processes all bars, then releases before advancing to the next expiry day. Never holds multiple days in memory simultaneously.

**Slippage model:** `fill = close × (1 ± rate)` where `rate ∈ {0.005, 0.010}`. Sell legs receive less than close; buy legs pay more. Full backtest runs twice — once at each rate — for stress comparison. Rate is a constructor parameter on `ExecutionSimulator`.

---

#### Module 3 — Strategy (`src/backtest/strategy/`)

```cpp
// src/backtest/strategy/i_strategy.hpp
struct DayContext {
    std::chrono::year_month_day            date;
    int32_t                                lot_size;
    const truedata::DayStore&              chain;
    std::span<const fetcher::CandleRecord> spot_bars;
};

struct BarEvent {
    int64_t               timestamp_ms;
    fetcher::CandleRecord spot;
    // zero-copy chain view: (strike, OptionType) → const CandleRecord*
    // null pointer = no bar for this instrument at this minute (sparse)
};

class IStrategy {
public:
    virtual void on_day_start(const DayContext& ctx) = 0;
    virtual void on_bar(const BarEvent& e, Portfolio& pf, ExecutionSimulator& exec) = 0;
    virtual void on_day_end(const DayContext& ctx, Portfolio& pf) = 0;
    virtual ~IStrategy() = default;
};
```

---

#### Module 4 — Position (`src/backtest/position/`)

| File | Contents |
|---|---|
| `leg.hpp` | `{strike, OptionType, qty_lots, entry_price, entry_ts_ms, lot_size}` |
| `trade.hpp` | 4 `Leg`s + entry/exit timestamps + `exit_reason` enum + realized P&L |
| `portfolio.hpp` | Active trades + `unrealized_pnl(current_prices)` |

P&L per leg: `(exit_price − entry_price) × qty_lots × lot_size`. Short legs have negative `qty_lots`.

---

#### Module 5 — Metrics (`src/backtest/metrics/`)

**`TradeRecord`** (immutable POD written when each trade closes):
```
date, expiry, atm_strike, wing_width,
entry_time_ms, exit_time_ms, lot_size, exit_reason,
gross_pnl, taxes, net_pnl, max_adverse_excursion
```

**`MetricsCalculator`** operates post-run on `std::vector<TradeRecord>`:
- Cumulative P&L curve
- Max drawdown (peak-to-trough on cumulative net P&L)
- Sharpe ratio: annualized from per-expiry-day P&L (`√52 × mean/std`)
- Sortino ratio (downside deviation only)
- Win rate, average win, average loss, expected value per trade

Non-trading days (skipped, no data) are excluded from all trade-level metrics and the Sharpe denominator.

**`TaxCalculator`** per trade (Zerodha schedule — verify exact rates before first production run):

| Component | Rate | Applied to |
|---|---|---|
| STT | 0.0625% of premium turnover | Sell-side legs only |
| Exchange transaction charges | 0.053% of premium turnover | All legs |
| SEBI charges | ₹10 per crore of turnover | All legs |
| Stamp duty | 0.003% of premium | Buy-side legs only |
| Brokerage | ₹20 per executed order | 4 orders per trade = ₹80 |
| GST | 18% on (brokerage + exchange + SEBI) | — |

STT on exercise: 0.125% of intrinsic settlement value — applies if iron butterfly short legs expire ITM at the day's close.

---

#### Module 6 — Output (`src/backtest/output/`)

`results_writer.{hpp,cpp}` writes two files per run:
- `backtest_trades_<params>.csv` — one row per `TradeRecord`; Python/pandas-compatible
- `backtest_summary_<params>.csv` — aggregate metrics (net P&L, Sharpe, max drawdown, win rate, total taxes, skipped days)

Filename includes key parameters (`slippage`, `wing_width`, `stop_loss_pct`) so stress-test runs don't overwrite each other.

---

#### Next Action Items (ordered implementation sequence)

| # | Task | File(s) | Est. |
|---|---|---|---|
| 1 | Lot size calendar | `engine/lot_size_calendar.hpp` | 30 min |
| 2 | Expiry calendar + NSE holiday list | `engine/expiry_calendar.{hpp,cpp}` | 2–3 hr |
| 3 | Spot loader | `data/spot_loader.{hpp,cpp}` | 1–2 hr |
| 4 | TrueData chain loader | `data/truedata_chain_loader.{hpp,cpp}` | 1 hr |
| 5 | Bar merger | `engine/bar_merger.{hpp,cpp}` | 2 hr |
| 6 | Position types | `position/leg.hpp`, `trade.hpp`, `portfolio.hpp` | 1–2 hr |
| 7 | Strategy interface | `strategy/i_strategy.hpp` | 30 min |
| 8 | Execution simulator | `engine/execution_simulator.{hpp,cpp}` | 1–2 hr |
| 9 | Trade record + tax calculator | `metrics/trade_record.hpp`, `tax_calculator.{hpp,cpp}` | 2–3 hr |
| 10 | Iron butterfly strategy | `strategy/iron_butterfly.{hpp,cpp}` | 3–4 hr |
| 11 | Backtest runner | `engine/backtest_runner.{hpp,cpp}` | 3–4 hr |
| 12 | Metrics calculator | `metrics/metrics_calculator.{hpp,cpp}` | 2–3 hr |
| 13 | Results writer | `output/results_writer.{hpp,cpp}` | 1–2 hr |
| 14 | CLI: `backtest` command | `src/main.cpp` | 1–2 hr |

---

### Task 4: Iron Butterfly Strategy (0DTE)

Implements `IStrategy`. Targets NIFTY 0DTE expiry days: **Thursdays** through Aug 2025, **Tuesdays** from Sep 1 2025 onward (as tracked by `ExpiryCalendar`).

**Entry (09:15–09:30 IST window on expiry day):**
1. Wait for first spot bar at or after 09:15 IST
2. ATM strike = round NIFTY spot to nearest 50
3. Sell ATM CE + Sell ATM PE (short straddle — the body)
4. Buy (ATM + width) CE + Buy (ATM − width) PE (wing protection)
5. If ATM CE or ATM PE has no bar by 09:30 IST → skip day entirely

**Exit rules:**
- **Primary:** 15:25 IST — force-close all legs before market close
- **Stop-loss:** net unrealized loss exceeds `stop_loss_pct × max_premium_collected`

**Stress-test parameter matrix:**

| Parameter | Values |
|---|---|
| Wing width | 100, 150, 200, 250, 300 points |
| Stop-loss threshold | 25%, 50%, 75%, 100% of premium collected |
| Slippage rate | 0.5%, 1.0% per leg |
| Entry time | 09:15 vs 09:20 vs 09:30 IST first bar |

Each combination is a separate backtest run. Results files are named with the parameter set for easy comparison.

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
| 4 | NIFTY weekly expiry day — consistently Tuesday going forward? | Confirmed: Thursday until Aug 2025, Tuesday from Sep 1 2025 onward |
| 5 | NIFTY lot size — exact Jul 2021 changeover date | Using Jul 1 2021 as boundary; verify against a TrueData file from Jun/Jul 2021 if P&L looks off for that period |
| 6 | NSE holiday list completeness for ExpiryCalendar | Must embed full list before first backtest run; missing holidays = phantom expiry days |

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
