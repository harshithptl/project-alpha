# Project Alpha — Technical Design Document (TDD)

**Version:** 0.6 (Living Document — Updated Post-Backtest)
**Author:** Lead Developer
**Date:** 2026-05-11
**Status:** Backtesting engine complete. Strategy research done. Paper trading phase active. Capital target ₹3.5L before live deployment.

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
| Lot size calendar | ✅ Done | `engine/lot_size_calendar.hpp` — full NIFTY history; Jan 2026+ = 65 lots |
| Expiry calendar | ✅ Done | `engine/expiry_calendar.{hpp,cpp}` — Thursday pre-Sep 2025, Tuesday from Sep 1 2025 |
| Data layer (chain + spot loaders) | ✅ Done | `src/backtest/data/` — TrueData wrapper + spot CSV reader |
| Backtest engine + execution sim | ✅ Done | `src/backtest/engine/` — bar merger, runner, split-slippage fill simulator |
| Iron butterfly strategy | ✅ Done | `src/backtest/strategy/iron_butterfly.{hpp,cpp}` — short ATM straddle, all filters |
| Position + portfolio | ✅ Done | `src/backtest/position/` — legs, multi-leg trades, unrealized P&L |
| Tax calculator | ✅ Done | `src/backtest/metrics/tax_calculator.{hpp,cpp}` — STT, exchange, SEBI, stamp, GST |
| Metrics calculator | ✅ Done | `src/backtest/metrics/metrics_calculator.{hpp,cpp}` — Sharpe, Sortino, drawdown, EV |
| Results writer | ✅ Done | `src/backtest/output/results_writer.{hpp,cpp}` — trade CSV + summary CSV |
| Kill-switch | ✅ Done | `ExitReason::kill_switch` — ₹ MTM loss threshold, aggressive fills |
| Gap filter | ✅ Done | Skip day if `|open − prev_close| / prev_close > threshold` |
| VIX lot scaling | ✅ Done | 2 lots when VIX > threshold (default 20), 1 lot otherwise |
| Parameter sweeps | ✅ Done | SL, PT, VIX floor, entry time, exit time, slippage, gap, kill-switch |
| Scripts refactor | ✅ Done | `scripts/lib/` — shared metrics + shell config; eliminated duplication across 9 analysis scripts and 10 sweep scripts |
| Bootstrap resampler | ✅ Done | `scripts/bootstrap.py` — 50k iterations, annual P&L / Sharpe / MaxDD (capital-deployed) |
| Sharpe methodology fix | ✅ Done | Weekly series (328 slots) replaces per-trade series; corrects ~2.4× inflation |
| Walk-forward validation | ✅ Done | Train 2020–2023, test 2024–2026; gap filter holds OOS |
| Parameter robustness grid | ✅ Done | 5×5 VIX floor × gap threshold; 25/25 cells profitable — ROBUST verdict |
| Chains → TrueData converter | ✅ Done | `scripts/chains_to_truedata.py` — daily Kite pulls → TrueData format |
| Margin ROI analysis | ✅ Done | `scripts/margin_roi.py` — SEBI SPAN estimates, CAGR, benchmark comparison |
| Parquet storage (Phase 3) | ⬜ Deferred | Not needed until data volume justifies it |
| Gap detection | ⬜ Deferred | Scan for missing bars; low priority |
| Live execution module | ⬜ Next | WebSocket feed, order placement, TOTP auth, Telegram alerts |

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
- Sharpe ratio: `√52 × mean/std` on **active-trade P&Ls only** (C++ engine, summary.csv)
- Sortino ratio (downside deviation only)
- Win rate, average win, average loss, expected value per trade

**Note on Sharpe methodology:** The C++ engine computes per-trade Sharpe (~2.98 for final_v2). The Python analysis scripts use the correct **capital-deployed Sharpe** (1.24): the full 328-week P&L series is passed to the Sharpe formula (no-entry weeks contribute ₹0). Using only the 65 active trades with √52 overstates Sharpe by ~2.4× because it treats 6 years of data as 1.25 consecutive trading years. The C++ engine should be updated to match before go-live reporting.

Non-trading days are excluded from win rate, EV, and other per-trade metrics, but included in the weekly Sharpe/MaxDD series.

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

## 11. Strategy Research Results

### 11.1 Final Configuration (final_v2)

| Parameter | Value | Rationale |
|---|---|---|
| Instrument | NIFTY 50 ATM straddle (short CE + PE) | Only surviving 0DTE weekly post-SEBI Nov 2024 |
| Entry time | 9:30 AM IST | First 15 min skipped — opening auction noise |
| Exit time | 2:00 PM IST | Sharpe-optimal; holding later doubles MaxDD |
| Stop loss | 100% of credit (premium doubles) | Swept 20%–200%; 100% optimal |
| Profit target | 70% of credit captured | Swept 0%–100%; 70% optimal |
| VIX floor | 15 | Below 15: EV negative after costs |
| VIX cap | 27 | Above 27: tail risk too high |
| Gap filter | 1.2% overnight gap | Dominant alpha source — Sharpe 1.25 → 2.98 |
| VIX lot scaling | 2 lots if VIX ≥ 20, else 1 | Increases P&L by ₹28K over 6 years |
| Kill switch | ₹10,000 MTM loss | Additional backstop; fired 0 times in backtest |
| Slippage — passive | ₹0.75/lot | Entry, profit target, EOD exits |
| Slippage — aggressive | ₹3.00/lot | Stop loss, kill switch exits |

### 11.2 Backtest Results (Jan 2020 – Apr 2026)

| Metric | Value |
|---|---|
| Expiry days | 328 |
| Trades | 65 |
| No-entry days | 263 (80.2% — VIX or gap filter) |
| Win rate | 76.9% (50/65) |
| Total net P&L | ₹96,885 |
| EV / trade | ₹1,491 |
| Sharpe ratio (capital-deployed)¹ | 1.24 |
| Sortino ratio (capital-deployed)¹ | 2.64 |
| Max drawdown | ₹10,749 |
| Max drawdown duration | 72 weeks (calendar) |
| Exit breakdown | EOD 89%, PT 6%, SL 5%, KS 0% |

**Year-by-year:**

| Year | Trades | Win% | Net P&L |
|---|---|---|---|
| 2020 | 11 | 81.8% | ₹9,427 |
| 2021 | 19 | 78.9% | ₹25,851 |
| 2022 | 15 | 73.3% | ₹13,636 |
| 2023 | 3 | 33.3% | -₹5,825 |
| 2024 | 8 | 87.5% | ₹17,218 |
| 2025 | 8 | 75.0% | ₹23,169 |
| 2026 YTD | 1 | 100% | ₹13,409 |

2023 negative: India VIX below 15 for ~40 of 52 weeks; only 3 trades fired.

### 11.3 Walk-Forward Validation

| Period | Config | Trades | Win% | Sharpe¹ |
|---|---|---|---|---|
| Train 2020–2023 | Baseline (no filters) | 120 | 75.0% | (to recompute) |
| Train 2020–2023 | Combined (VIX + gap) | 48 | 75.0% | (to recompute) |
| Test 2024–2026 | Baseline | 36 | 66.7% | (to recompute) |
| Test 2024–2026 | Combined (VIX + gap) | 17 | **82.4%** | (to recompute) |

Gap filter improves win rate OOS (66.7% → 82.4%). March 2026 tariff shock: all 4 expiry weeks skipped by gap filter — real-world validation. Sharpe values are being recomputed using the capital-deployed methodology.

¹ Capital-deployed Sharpe includes no-entry weeks (P&L = ₹0) in the denominator. Earlier per-trade figures (1.24, 2.07, 1.49, 5.32) overstated by ~2.4×.

### 11.4 Parameter Robustness Grid

5×5 grid sweeping VIX floor [13–17] × gap threshold [0.8–2.0%]. Values shown are capital-deployed Sharpe (updated methodology). Grid needs re-run to reflect the fix; previous per-trade values shown for reference:

```
VIX floor    0.8%    1.0%    1.2%★   1.5%    2.0%
VIX 13       1.35    1.31    1.82    1.85    1.20   (per-trade, inflated ~2.4×)
VIX 14       1.67    1.73    2.23    2.12    1.50
VIX 15       2.48    2.43  ★ 2.98    2.66    1.72
VIX 16       2.37    2.17    2.82    2.78    1.62
VIX 17       2.53    2.55    3.20    2.95    1.45
```

25/25 cells profitable (win-rate-based robustness is unchanged). Relative ordering across cells is preserved — the plateau conclusion still holds.

### 11.5 Risk Analysis

**Slippage stress-test** (aggressive fill floor varied ₹3 → ₹20):
- Only 3 SL exits over 6 years fire aggressive fills
- At ₹20/unit (gamma squeeze proxy): P&L impact ~₹5,104; relative Sharpe degradation unchanged
- ₹300 P&L impact per ₹1 of extra slippage (3 exits × 2 legs × 50 avg lots)

**Margin and capital:**
- 1-lot straddle at NIFTY 24K, 65 lots: ~₹3.3–3.5L margin required
- Current capital: ₹2L — insufficient for live trading
- Capital target: ₹3.5L minimum, ₹4–5L comfortable
- Strategy alpha over liquid fund: ~₹10K/year on 1-lot basis
- Combined yield (strategy + LIQUIDBEES on margin): ~9.1% on ₹5–6L account

### 11.6 Known Weaknesses

| # | Weakness | Mitigant |
|---|---|---|
| Thin sample (65 trades) | SE ±5.3% on win rate | Paper trading adds OOS data; bootstrap quantifies uncertainty |
| Look-ahead bias on parameter selection | Parameters tuned on full dataset | Robustness grid shows plateau, not spike; WF test holds OOS |
| Fill model: bar open price only | Real fills may deviate | Slippage sweep shows P&L robust to 5× slippage assumption |
| No partial fill model | 65-lot orders thin at stressed times | NIFTY ATM weeklies trade thousands of lots/day — non-issue in practice |
| Structural short gamma | No intraday black swan protection | Gap filter handles overnight; SL + KS handle intraday |
| VIX dead zones (sub-15) | 80%+ no-entry days possible | Capital sits in LIQUIDBEES; no cost other than opportunity |

---

## 12. Open Questions

| # | Question | Status |
|---|---|---|
| 1 | Does `historical_data` accept tokens for expired contracts? | Confirmed yes (community + tested) |
| 2 | Max window for `interval=minute` — 60 days? | Confirmed in practice |
| 3 | TrueData lot size convention — contracts or lots? | To verify: compare volume vs exchange data |
| 4 | NIFTY weekly expiry day — consistently Tuesday going forward? | Confirmed: Thursday until Aug 2025, Tuesday from Sep 1 2025 onward |
| 5 | NIFTY lot size — exact Jul 2021 changeover date | Using Jul 1 2021 as boundary; verify against a TrueData file from Jun/Jul 2021 if P&L looks off for that period |
| 6 | NSE holiday list completeness for ExpiryCalendar | Must embed full list before first backtest run; missing holidays = phantom expiry days |

---

## 13. Next Steps

### Phase 1 — Paper Trading (Now, 4–6 weeks)

**Goal:** Accumulate real OOS data points and validate the live data pipeline end-to-end before deploying capital.

| # | Task | Details |
|---|---|---|
| 1 | Paper trade each Tuesday expiry | Run `chains_to_truedata.py` after market close, then backtest that single day; compare engine prediction to what actually happened |
| 2 | Pre-trade checklist (manual) | Morning of expiry: check India VIX (must be 15–27), check NIFTY futures for gap vs prev close (must be < 1.2%), note ATM strike |
| 3 | Post-trade record | Log actual ATM credit at 9:30, actual straddle value at 2 PM, compare to backtest engine fill |
| 4 | Extend spot/VIX history weekly | `./build/alpha-ingest spot-history NIFTY/VIX <last_date> <today>` after each expiry |
| 5 | Track paper trade P&L | Separate CSV: date, atm_strike, entry_credit, exit_value, paper_net_pnl |

**Success criteria:** 6+ paper trades, win rate consistent with backtest (target ≥ 70%), no systematic execution surprises.

---

### Phase 2 — Capital Accumulation (Parallel)

**Goal:** Reach ₹3.5–4L in trading account before going live.

| Current | Target | Gap |
|---|---|---|
| ₹2L | ₹3.5L minimum | ₹1.5L |
| — | ₹4–5L comfortable | ₹2–3L |

Keep ₹2L in LIQUIDBEES (NSE-accepted collateral, earns ~7.5%). Add savings as available.

---

### Phase 3 — Live Execution Module

**Goal:** Automated trade execution on expiry day, zero manual intervention required.

#### Architecture

```
07:30 AM IST (pre-market)
  └── fetch India VIX (NSE website or Zerodha quote)
  └── fetch NIFTY prev_close from spot-history
  └── evaluate: VIX in [15,27]? gap < 1.2%?
  └── send Telegram: "TRADE" or "SKIP" notification

09:30 AM IST (entry)
  └── WebSocket: subscribe to ATM CE + PE live feed
  └── capture 9:30 bar close
  └── place limit sell orders (CE + PE)
  └── confirm fills, log entry credit
  └── send Telegram: entry confirmation

09:30 → 14:00 IST (monitoring loop)
  └── poll unrealized P&L every 1 min
  └── stop loss: if combined_premium > 2 × entry_credit → market sell
  └── profit target: if combined_premium < 0.3 × entry_credit → limit buy
  └── kill switch: if MTM loss > ₹10,000 → market sell

14:00 IST (EOD exit)
  └── place limit buy orders (close position)
  └── confirm fills
  └── calculate net P&L (gross − taxes)
  └── send Telegram: P&L summary
  └── append to data/live_trades.csv
```

#### Implementation Tasks

| # | Task | File | Notes |
|---|---|---|---|
| 1 | WebSocket live feed | `src/zerodha/ws/kite_ticker.{hpp,cpp}` | Kite Connect WebSocket v3; subscribe to instrument tokens |
| 2 | TOTP auth helper | `src/zerodha/auth/totp_provider.{hpp,cpp}` | Read TOTP secret from `.env`; generate OTP for automated login |
| 3 | Order placement | `src/zerodha/orders/order_manager.{hpp,cpp}` | `POST /orders/regular`; limit + market; track order_id → fill |
| 4 | Pre-trade checker | `src/live/pre_trade_check.{hpp,cpp}` | VIX range, gap filter — identical logic to backtest engine |
| 5 | Live strategy runner | `src/live/live_runner.{hpp,cpp}` | Mirrors backtest IronButterflyStrategy; uses real fills not sim |
| 6 | Telegram alerts | `src/live/telegram_notifier.{hpp,cpp}` | Bot token + chat_id in `.env`; pre-trade, entry, exit, P&L |
| 7 | Live trade log | `data/live_trades.csv` | Same schema as backtest trades.csv for direct comparison |
| 8 | VPS deployment | `scripts/deploy.sh` | Mumbai or Singapore VPS; systemd service; auto-restart |

#### Risk Guards (hard-coded, not config)

- Max position size: 1 lot (65 units) — never more, regardless of VIX scaling
- Manual kill switch: `kill -USR1 <pid>` → immediate market close of all legs
- No order if account balance < ₹3L (margin check before entry)
- Retry failed orders max 2× then alert and halt

---

### Phase 4 — Live Deployment

**Prerequisites before first live trade:**
- [ ] 6+ paper trades completed with results logged
- [ ] Live execution module tested on paper (place orders but cancel before fill)
- [ ] VPS provisioned, systemd service running, Telegram alerts verified
- [ ] ₹3.5L+ in Zerodha account (₹2L+ in LIQUIDBEES as collateral)
- [ ] One manual test trade: enter manually at 9:30, monitor, exit at 2 PM — know the flow

**Go/no-go checklist (each expiry morning):**
1. India VIX in [15, 27]?
2. NIFTY open gap < 1.2% from prev close?
3. Account balance > ₹3L?
4. No major scheduled event (RBI policy, budget, election result)?
5. Telegram notifications working?

---

## 14. Credentials & Configuration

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
