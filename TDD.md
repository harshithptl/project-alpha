# Project Alpha — Technical Design Document (TDD)

**Version:** 0.2 (C++26 — High-Performance Systems Engineering)
**Author:** Lead Developer
**Date:** 2026-05-04
**Status:** Awaiting review before any code is written

---

## 1. Mission Statement

Build a **high-performance, crash-resilient ingestion engine in C++26** that archives 1-minute OHLC data for the complete Nifty 50 option chain — every active CE and PE strike — historically from January 2020 through the present, and then maintains that archive via a nightly sync triggered by system cron.

The engine is written entirely in C++. No Python. No scripting glue. The output is a structured Parquet archive that feeds a downstream C++ analytics engine via `mmap`.

**Design philosophy:** Every component is written to production systems standards — RAII throughout, no raw owning pointers, zero-copy where the data path allows it, and explicit error handling with no silent failures.

---

## 2. The Three Hard Problems

### 2.1 Problem A — Instrument Token Time-Travel

**The constraint:** Zerodha's instruments endpoint only returns *currently live* contracts. An NIFTY 17500 CE that expired in March 2021 no longer appears. You need its `instrument_token` to call `historical_data`. Without the token, you cannot pull the data.

**Why this is hard:** Zerodha assigns tokens at contract creation. The token for `NIFTY25MAR2117500CE` was valid only during that contract's lifetime. No live API call today will return it.

**The Solution — Instrument Master Archive (IMA):**

Zerodha publishes a publicly accessible NFO instruments CSV daily:
```
GET https://api.kite.trade/instruments/NFO
```
This requires no authentication. It returns all current and upcoming NFO contracts with their tokens, symbols, strikes, expiries, and lot sizes.

**Phase 1 — Forward archiving (starts immediately):**

A cron job runs the `alpha-sync --snapshot-instruments` subcommand daily at **09:15 IST** and writes:
```
data/instruments/NFO/YYYYMMDD.csv
```
Each snapshot is ~5 MB. ~1,250 snapshots over 5 years ≈ 6 GB. This is the ground truth going forward.

**Phase 2 — Historical bootstrapping (2020–present):**

For contracts that expired before today, we need dated copies from those periods. Three sources ranked by reliability:

| Source | Reliability | Effort |
|--------|-------------|--------|
| NSE Bhavcopy cross-reference | High | Medium |
| Community-maintained NFO token archives | Medium | Low |
| Third-party data vendors (TrueData) | High | Paid |

**Recommended: NSE Bhavcopy.**

NSE publishes daily option chain snapshots at:
```
https://archives.nseindia.com/content/fo/BhavCopy_NSE_FO_0_0_0_YYYYMMDD_F_0000.csv.zip
```
These files contain every option contract traded on any given day, including the full `tradingsymbol`. Since Zerodha's `tradingsymbol` for NFO is deterministic (e.g., `NIFTY25MAR2117500CE`), we:
1. Parse NSE bhavcopy to get every `(symbol, expiry, strike, type)` that traded on date D.
2. Cross-reference against the nearest archived `instruments/NFO/YYYYMMDD.csv`.
3. Build a unified `token_registry` table in SQLite.

**Critical assumption (must verify before coding):** Zerodha's `historical_data` endpoint accepts tokens for *expired* contracts and returns their historical candles. The token remains valid for lookups even after the contract expires. This is confirmed by the KiteConnect community but must be tested with a known expired token before Layer 1 is coded.

**Token Registry Schema (SQLite, WAL mode):**
```sql
CREATE TABLE token_registry (
    instrument_token    INTEGER PRIMARY KEY,
    tradingsymbol       TEXT    NOT NULL,
    name                TEXT    NOT NULL,  -- 'NIFTY'
    expiry              TEXT    NOT NULL,  -- 'YYYY-MM-DD'
    strike              REAL    NOT NULL,
    instrument_type     TEXT    NOT NULL,  -- 'CE' or 'PE'
    lot_size            INTEGER,
    archived_on         TEXT    NOT NULL   -- 'YYYY-MM-DD' when token was captured
) STRICT;

CREATE INDEX idx_lookup ON token_registry(name, expiry, strike, instrument_type);
CREATE INDEX idx_expiry  ON token_registry(expiry);
```

`STRICT` mode enforces column types at the SQLite level — no silent type coercion in data you will later mmap into typed C++ structs.

SQLite WAL mode is enabled on open: `PRAGMA journal_mode=WAL;`. This allows concurrent readers while the bootstrap writer is running.

---

### 2.2 Problem B — Batching 100+ Strikes Without Getting Blocked

**The constraint:** Zerodha allows **3 historical API requests per second**. With 100–200 active strikes per expiry, a naive sequential loop wastes throughput and risks triggering abuse detection.

**The key insight — 60-day windows eliminate most multi-call overhead:**

Zerodha's `historical_data` for `interval=minute` allows up to **60 calendar days per request**. Option contracts live for:
- Monthly expiry: ~31 calendar days
- Weekly expiry: ~7 calendar days

Both fit inside a single 60-day window. This means **1 API call per instrument** pulls its entire lifetime of 1-minute data. The problem collapses from potentially hundreds of requests per instrument to one.

**Load estimate:**

| Parameter | Value |
|---|---|
| Monthly expiries (2020–2026) | ~72 |
| Weekly expiries (2020–2026) | ~312 |
| Avg strikes per expiry (CE+PE) | ~120 |
| Total instrument-expiry combos | ~46,000 |
| API calls (1 per instrument) | ~46,000 |
| Sustained throughput (3/s with jitter) | ~2.7 effective calls/s |
| Estimated wall time | **~17,000s ≈ 4.7 hours** |

4.7 hours for a complete 6-year historical backfill, resumable from any point.

**Rate Limiter Design — Lock-Free Token Bucket:**

```cpp
// token_bucket.hpp
class TokenBucket {
    std::atomic<double>                          tokens_;
    double                                       capacity_;
    double                                       refill_rate_;   // per second
    std::atomic<std::chrono::steady_clock::time_point::rep> last_refill_ticks_;
    std::mt19937                                 rng_;
    std::uniform_int_distribution<int>           jitter_dist_;   // ms

public:
    TokenBucket(double capacity, double rate, int jitter_min_ms, int jitter_max_ms);

    // Blocks until a token is available, then applies jitter.
    // Thread-safe. Called once per API request.
    void acquire();
};
```

The `acquire()` implementation uses a CAS loop on `tokens_` — no mutex, no OS-level blocking until a sleep is genuinely needed. This keeps the fetch threads lean even when running multiple concurrent requests.

**libcurl multi interface — concurrent requests up to the rate cap:**

Rather than a single serial loop (`fetch → sleep → fetch → sleep`), we use libcurl's `curl_multi` interface. This allows N sockets to be in-flight simultaneously. With a 3 req/s cap, we keep **3 handles active concurrently** — as each completes, the rate limiter gates the next one.

```
Thread model:
  Main thread:   drives curl_multi_perform(), dispatches completed responses
  Writer thread: receives completed candle batches via lock-free SPSC queue,
                 writes to Parquet buffers
  
  No per-request threads. No thread pools. One event loop.
```

This is the standard pattern in production HTTP feed handlers. It maximizes throughput without over-threading.

**Batching Loop (pseudocode, expiry-centric):**

```
for each expiry_date in sorted(all_expiry_dates):        // ~384 iterations
    strikes = token_registry.get_strikes(expiry_date)    // ~120 instruments
    for each (token, strike, type) in strikes:
        if checkpoint.already_fetched(token): continue
        rate_limiter.acquire()                           // blocks to enforce 3/s
        curl_multi.add_handle(build_request(token, expiry_window))
    
    curl_multi.run_until_all_complete()
    
    storage.flush_expiry(expiry_date, staging_buffer)    // 1 Parquet write
    staging_buffer.clear()
```

**Anti-Blocking Safeguards:**

1. **Jitter:** Random 50–150ms delay per request via `TokenBucket::acquire()`. Mechanical 333ms cadence looks like a bot.
2. **Exponential backoff:** On HTTP 429: wait 2s. On second 429: 8s. On third: 30s + log warning.
3. **Daily call budget tracking:** Checkpoint DB logs call count per calendar day. Alert if approaching 50,000/day.
4. **Session validation:** Before each run, verify the access token is valid; abort with a clear error message if not.

**Checkpoint Store (SQLite, same DB as token registry):**
```sql
CREATE TABLE fetch_log (
    instrument_token  INTEGER PRIMARY KEY REFERENCES token_registry(instrument_token),
    fetched_at        TEXT     NOT NULL,  -- ISO8601 UTC
    row_count         INTEGER  NOT NULL,
    status            TEXT     NOT NULL   -- 'ok' | 'empty' | 'holiday' | 'error'
) STRICT;

CREATE TABLE daily_call_budget (
    date       TEXT    PRIMARY KEY,  -- 'YYYY-MM-DD'
    call_count INTEGER NOT NULL DEFAULT 0
) STRICT;
```

On any crash or restart, the outer loop skips tokens with `status = 'ok'` or `status = 'empty'`. The backfill is fully idempotent.

---

### 2.3 Problem C — Data Schema and Directory Structure

**The constraint:** One file per strike per day produces:
```
46,000 instruments × ~22 avg trading days = ~1,000,000 files
```
Most filesystems degrade above ~10,000 entries per directory. `stat()` and `readdir()` become measurably slow, which matters when the C++ reader is doing `mmap` lookups.

**The Solution — Expiry-Centric Parquet files:**

One Parquet file per expiry contains **all strikes (CE and PE)** for that expiry. The entire option chain for a given expiry is one self-contained, sorted, compressed file.

```
data/
├── instruments/
│   └── NFO/
│       ├── 20200102.csv
│       └── ...                           # ~1,250 daily snapshots
│
├── registry.sqlite                       # token_registry + fetch_log + call_budget
│
├── calendar/
│   ├── nse_holidays_2020.json
│   ├── nse_holidays_2021.json
│   └── ...
│
└── raw/
    └── NIFTY/
        └── options/
            ├── monthly/
            │   ├── 2020/
            │   │   ├── expiry_2020-01-30.parquet
            │   │   └── ...               # 12 files/year
            │   ├── 2021/ ... 2026/
            └── weekly/
                ├── 2020/
                │   ├── expiry_2020-01-02.parquet
                │   └── ...               # ~52 files/year
                ├── 2021/ ... 2026/
```

**File count:** ~84 monthly + ~364 weekly + ~1,250 instrument snapshots = **~1,700 files total**, spread across leaf directories of <60 files each. No directory ever saturates.

**Parquet Schema (per expiry file):**

```
Column             Arrow type         Notes
─────────────────────────────────────────────────────────────────────
timestamp          int64              Unix epoch milliseconds, UTC
strike             float32            e.g., 17500.0
option_type        dictionary<int8,   'CE' or 'PE', dictionary-encoded
                     utf8>            (saves ~4 bytes/row vs. raw string)
open               float32
high               float32
low                float32
close              float32
volume             int32              contracts in this 1-min candle
oi                 int32              open interest at candle close
instrument_token   int32              Zerodha token (traceability)
```

**Parquet write configuration:**
- Compression: **Zstd level 3** — better ratio than Snappy, fast enough for streaming mmap reads
- Row group size: **131,072 rows** (128K, aligns to typical mmap page granularity)
- Sort order within file: `(strike ASC, option_type ASC, timestamp ASC)` — makes per-strike time-series reads physically sequential; the C++ reader can binary-search to the right strike and then scan forward linearly
- Column encoding: `DELTA_BINARY_PACKED` for `timestamp` and `volume` (monotone integer sequences compress extremely well); `PLAIN_DICTIONARY` for `option_type`

**Storage estimate:**
- Monthly expiry: ~120 strikes × 22 days × 375 candles = ~990,000 rows → ~2 MB compressed
- Weekly expiry: ~120 strikes × 5 days × 375 candles = ~225,000 rows → ~0.5 MB compressed
- Total archive (2020–2026): ~(84 × 2MB) + (364 × 0.5MB) ≈ **~350 MB**

350 MB for a complete 6-year 1-minute option chain archive.

---

## 3. System Architecture

```
┌──────────────────────────────────────────────────────────────────────────┐
│                  Project Alpha — C++26 Ingestion Engine                  │
│                                                                          │
│  ┌──────────────────┐    ┌──────────────────┐    ┌──────────────────┐   │
│  │  Layer 0         │    │  Layer 1          │    │  Layer 2         │   │
│  │  Instrument      │    │  Fetch Engine     │    │  Storage         │   │
│  │  Master Manager  │───▶│  (libcurl multi)  │───▶│  Manager         │   │
│  └──────────────────┘    └──────────────────┘    └──────────────────┘   │
│          │                        │                        │             │
│          ▼                        ▼                        ▼             │
│   registry.sqlite          fetch_log (SQLite)      raw/NIFTY/options/   │
│   (token map)              call_budget (SQLite)     (Parquet, Zstd-3)   │
│                                                                          │
│  ┌───────────────────────────────────────────────────────────────────┐  │
│  │  Layer 3 — Orchestrator (CLI binary: alpha-ingest)                │  │
│  │  Subcommands: backfill | daily-sync | dry-run | gap-report        │  │
│  │  Scheduling: system crontab (not internal timer)                  │  │
│  └───────────────────────────────────────────────────────────────────┘  │
└──────────────────────────────────────────────────────────────────────────┘
```

**Layer 0 — Instrument Master Manager**
- `InstrumentMasterManager` — downloads and archives daily NFO CSV via `CurlClient`
- `TokenRegistry` — RAII SQLite wrapper; exposes `get_token()` and `get_active_strikes(expiry)`
- `BootstrapLoader` — parses NSE bhavcopy CSV files to populate `token_registry` for historical dates

**Layer 1 — Fetch Engine**
- `CurlClient` — RAII wrapper around `CURL*`, handles connect/read timeouts, gzip decompression
- `CurlMultiDriver` — owns the `CURLM*` handle; drives `curl_multi_perform()` event loop; dispatches completed responses to a lock-free SPSC queue
- `TokenBucket` — enforces ≤3 req/s with jitter; lock-free CAS loop
- `KiteFetcher` — constructs `historical_data` request URLs, parses simdjson response into `CandleRecord` structs

**Layer 2 — Storage Manager**
- `ParquetExpirySink` — Arrow `RecordBatchBuilder` backed; accumulates rows for one expiry, flushes to disk as a single sorted, compressed Parquet file
- `SchemaRegistry` — defines the canonical Arrow schema; validates incoming batches at write time

**Layer 3 — Orchestrator**
- CLI binary `alpha-ingest` with subcommands parsed via a minimal argument parser
- `BackfillJob` — date-range loop, expiry-centric, reads from config
- `DailySyncJob` — pulls current-day data for all active strikes after market close
- Invoked by **system crontab** — no internal scheduler, no background daemon

---

## 4. C++ Dependency Stack

| Library | Purpose | Why this one |
|---------|---------|-------------|
| `libcurl` | HTTPS REST client | Industry standard; handles TLS, gzip, keepalive, multi interface |
| `simdjson` | JSON parsing | Fastest parser available; SIMD-vectorized; on-demand API is zero-copy |
| `libarrow` + `libparquet` | Parquet I/O | Apache Arrow C++ is the canonical implementation; same format the C++ reader will mmap |
| `sqlite3` | Token registry + checkpoint | Single file, zero configuration, WAL for concurrent access |
| `spdlog` | Structured logging | Header-only, lock-free async sink, zero overhead macros |
| `toml++` | Config file parsing | Header-only TOML; type-safe, no exceptions needed |
| `cpp-httplib` | Mini local HTTP server (auth only) | Header-only; used once during OAuth callback, not in hot path |

**Build system:** CMake 3.25+ with `FetchContent` or **vcpkg** for dependency management.

**C++ standard:** C++26. Key features used:
- `std::chrono` with timezone support (`std::chrono::zoned_time`, `locate_zone`) — §7
- `std::expected<T, E>` for error propagation (no exceptions in hot path)
- `std::span` for zero-copy buffer views into curl response data
- `std::atomic` with `memory_order` annotations for the lock-free rate limiter
- Structured bindings and ranges throughout

**Compile flags (release):**
```
-std=c++26 -O3 -march=native -DNDEBUG -fno-rtti
```
`-march=native` enables auto-vectorization and lets simdjson use the widest available SIMD ISA (AVX-512 on supported hardware).

---

## 5. C++26 Project Structure

```
project-alpha/
├── CMakeLists.txt
├── vcpkg.json                    # dependency manifest
├── vcpkg-configuration.json
├── config.toml                   # committed — no secrets
├── .env.example                  # template — never commit .env
├── TDD.md
│
├── data/                         # gitignored
│   ├── instruments/NFO/
│   ├── calendar/
│   ├── raw/NIFTY/options/
│   └── registry.sqlite
│
├── src/
│   ├── main.cpp                  # CLI entry: parses subcommand, dispatches
│   │
│   ├── auth/
│   │   ├── kite_auth.hpp         # AuthSession struct, token lifecycle
│   │   └── kite_auth.cpp         # OAuth flow (see §6)
│   │
│   ├── http/
│   │   ├── curl_client.hpp       # RAII CURL* wrapper, std::expected errors
│   │   ├── curl_client.cpp
│   │   ├── curl_multi_driver.hpp # CURLM* event loop, SPSC dispatch
│   │   └── curl_multi_driver.cpp
│   │
│   ├── fetcher/
│   │   ├── token_bucket.hpp      # lock-free rate limiter
│   │   ├── token_bucket.cpp
│   │   ├── kite_fetcher.hpp      # historical_data request builder + response parser
│   │   └── kite_fetcher.cpp
│   │
│   ├── registry/
│   │   ├── token_registry.hpp    # SQLite-backed; TokenRecord, get_token(), get_strikes()
│   │   ├── token_registry.cpp
│   │   └── bootstrap_loader.hpp  # NSE bhavcopy CSV → token_registry
│   │
│   ├── storage/
│   │   ├── parquet_expiry_sink.hpp   # Arrow RecordBatchBuilder per expiry
│   │   ├── parquet_expiry_sink.cpp
│   │   └── schema.hpp                # canonical Arrow schema definition
│   │
│   ├── orchestrator/
│   │   ├── backfill.hpp          # historical backfill loop
│   │   ├── backfill.cpp
│   │   ├── daily_sync.hpp        # post-market daily sync
│   │   └── daily_sync.cpp
│   │
│   └── utils/
│       ├── env_loader.hpp        # .env KEY=VALUE parser (~30 lines)
│       ├── config.hpp            # toml++ config loader, typed structs
│       ├── timezone.hpp          # IST ↔ UTC helpers using std::chrono
│       ├── trading_calendar.hpp  # holiday-aware date iteration
│       └── gap_detector.hpp      # post-run missing-bar report
│
└── tests/
    ├── CMakeLists.txt
    ├── test_token_bucket.cpp
    ├── test_timezone.cpp
    ├── test_trading_calendar.cpp
    ├── test_gap_detector.cpp
    └── test_parquet_sink.cpp
```

---

## 6. The Auth Flow in C++ (The Only Genuinely Tricky Part)

Kite Connect uses a browser-based OAuth flow. This is the one area where C++ requires explicit design work that Python abstracts away.

**Step 1 — Generate login URL:**
```cpp
std::string login_url =
    "https://kite.zerodha.com/connect/login?api_key=" + api_key + "&v=3";
```

**Step 2 — Open browser and catch redirect:**

The login URL sends the user to Zerodha's login page. After authentication, Zerodha redirects to your configured `redirect_url` with a `?request_token=XXXXX` query parameter.

Two implementations — choose one:

**Option A (Development / recommended for this project):**

Print the login URL to stdout. The user opens it in a browser, logs in, and pastes back the `request_token` that appears in the redirect URL. The binary reads it from stdin.

```
$ alpha-ingest auth
Open this URL in your browser:
  https://kite.zerodha.com/connect/login?api_key=abc123&v=3

After login, paste the request_token from the redirect URL: _______
```

This is simple, stateless, and requires no network listener. The access token is written to `.env`. This only needs to happen once per day (tokens expire at midnight IST).

**Option B (Automated flow for unattended operation):**

Spawn a temporary HTTP server on `127.0.0.1:5000` using `cpp-httplib` (header-only). Configure Zerodha's redirect URL to `http://127.0.0.1:5000/callback`. The server catches the one request, extracts `request_token`, and shuts down.

```cpp
httplib::Server svr;
std::string request_token;
svr.Get("/callback", [&](const httplib::Request& req, httplib::Response& res) {
    request_token = req.get_param_value("request_token");
    res.set_content("Login successful. You may close this tab.", "text/plain");
    svr.stop();
});
svr.listen("127.0.0.1", 5000);
// request_token is now populated
```

**Step 3 — Exchange for access token:**
```
POST https://api.kite.trade/session/token
Body: api_key=X&request_token=Y&checksum=SHA256(api_key + request_token + api_secret)
Response JSON: { "data": { "access_token": "ZZZZ", ... } }
```

The checksum is `SHA256(api_key || request_token || api_secret)` — use OpenSSL's `EVP_Digest` (already linked via libcurl's TLS).

**Step 4 — Persist:**
Write `KITE_ACCESS_TOKEN=ZZZZ` to `.env`. All subsequent subcommands read it from there. The daily cron re-runs `alpha-ingest auth` (Option A) at startup if the token is expired or missing.

---

## 7. IST Timezone Handling

**The invariant:** All timestamps on disk are **UTC unix milliseconds (int64)**. All market-hours logic operates in **`Asia/Kolkata` (UTC+5:30)**. Never store a naive datetime.

**Zerodha API behavior:** `historical_data` accepts `from` and `to` as ISO 8601 strings. Undocumented but community-confirmed: it interprets them as **IST**. Passing UTC strings without conversion shifts your window by 5h30m and silently returns wrong data.

**C++20 chrono — the right tool (no third-party date library needed):**

```cpp
// timezone.hpp
#include <chrono>

namespace alpha::tz {

inline const std::chrono::time_zone* IST() {
    static const auto* z = std::chrono::locate_zone("Asia/Kolkata");
    return z;
}

// Convert a naive IST datetime (from Zerodha JSON) to UTC epoch milliseconds.
// Input: "2021-03-25 09:15:00"
inline int64_t ist_string_to_utc_ms(std::string_view s) {
    using namespace std::chrono;
    // parse into local_time, attach IST zone, convert to sys_time
    local_seconds tp;
    std::istringstream ss{std::string(s)};
    ss >> parse("%Y-%m-%d %H:%M:%S", tp);
    zoned_time<seconds> zt{IST(), tp};
    return duration_cast<milliseconds>(zt.get_sys_time().time_since_epoch()).count();
}

// Build an IST datetime string for the Kite API from a UTC epoch milliseconds value.
inline std::string utc_ms_to_ist_api_string(int64_t utc_ms) {
    using namespace std::chrono;
    auto tp = sys_time<milliseconds>{milliseconds{utc_ms}};
    zoned_time<seconds> zt{IST(), floor<seconds>(tp)};
    return std::format("{:%Y-%m-%d %H:%M:%S}", zt.get_local_time());
}

// Market session boundaries in UTC milliseconds for a given IST date.
inline std::pair<int64_t,int64_t> session_window_utc_ms(std::chrono::year_month_day ymd) {
    using namespace std::chrono;
    auto open  = local_days{ymd} + hours{9}  + minutes{15};
    auto close = local_days{ymd} + hours{15} + minutes{30};
    return {
        ist_string_to_utc_ms(std::format("{:%Y-%m-%d} 09:15:00", local_days{ymd})),
        ist_string_to_utc_ms(std::format("{:%Y-%m-%d} 15:30:00", local_days{ymd}))
    };
}

} // namespace alpha::tz
```

`std::chrono::locate_zone("Asia/Kolkata")` is standard C++20. It reads from the system's IANA timezone database (`/usr/share/zoneinfo` on Linux/macOS). No `pytz`, no third-party library.

---

## 8. Market Holidays

Zerodha returns an empty JSON array (not an error) for holidays. Without holiday awareness, the gap detector will spuriously flag every holiday as 375 missing bars per instrument.

**NSE Holiday Calendar storage:**
```
data/calendar/nse_holidays_YYYY.json   // array of "YYYY-MM-DD" strings
```

**`TradingCalendar` interface:**
```cpp
// trading_calendar.hpp
class TradingCalendar {
    // Loaded from data/calendar/nse_holidays_*.json at construction
    std::unordered_set<std::chrono::year_month_day,
                       YMDHash> holidays_;

public:
    explicit TradingCalendar(std::string_view calendar_dir);

    bool is_trading_day(std::chrono::year_month_day d) const noexcept;

    std::vector<std::chrono::year_month_day>
    trading_days_between(std::chrono::year_month_day start,
                         std::chrono::year_month_day end) const;
};
```

The holiday set uses `std::unordered_set` with a custom hash on `year_month_day::operator sys_days()` (converts to an integer day count). `is_trading_day()` is O(1).

**Integration:**
- `BackfillJob` generates its date list via `TradingCalendar::trading_days_between()` — holidays never reach the API.
- `GapDetector` only counts missing bars on confirmed trading days.
- `fetch_log` records holidays as `status = 'holiday'` so subsequent runs skip them cleanly.

**Bootstrap:** The `alpha-ingest bootstrap-calendar --year YYYY` subcommand downloads and parses NSE's published holiday list for that year and writes the JSON file.

---

## 9. Dry-Run Mode

`alpha-ingest backfill --dry-run` computes the full cost estimate from the checkpoint DB and config, prints it, and exits without making any API calls or file writes.

**Output:**
```
══════════════════════════════════════════════════════
  Project Alpha — Backfill Dry Run
══════════════════════════════════════════════════════
  Date range        :  2020-01-01  →  2026-05-04
  Trading days      :  1,512
  Total instruments :  46,284   (372 expiries × avg 124.4 strikes)
  Already fetched   :  0        (from checkpoint)
  Remaining calls   :  46,284
  Effective rate    :  2.7 calls/s  (3/s with jitter)
  ETC               :  17,142 s  ≈  4 h 45 min
  Est. disk use     :  ~350 MB  (Parquet, Zstd-3)
══════════════════════════════════════════════════════
  Proceed? [y/N]:
```

On resume, `Already fetched` reflects the actual checkpoint count, so ETC is accurate for the remaining work.

---

## 10. Gap Detection Report

After every run, `alpha-ingest gap-report` scans all Parquet files and produces:

**What counts as a gap:**
375 bars expected per instrument per trading day (one per minute, 09:15 through 15:29 IST inclusive). A bar is missing if its timestamp is absent from the Parquet file on a confirmed trading day.

**Legitimate non-gap reasons (not flagged as errors):**
- Far OTM strikes with zero volume — Zerodha emits no candle for zero-trade minutes
- Circuit breakers — instrument halted mid-session
- Pre-listing — strike not yet available in the first hour of its first trading day

The gap detector cannot distinguish these cases from true data loss. Rows with `volume = 0 AND oi = 0` are annotated as "exchange-silent" in the report; everything else is a true gap.

**Report format (`data/gap_report_YYYYMMDD.txt`):**
```
Gap Detection Report — Generated: 2026-05-04 15:52:00 IST
════════════════════════════════════════════════════════════════
  Expiry           Instrument       Trading days  Gaps   % complete
  ──────────────────────────────────────────────────────────────────
  2021-03-25       NIFTY 14500 CE   22            0      100.0%
  2021-03-25       NIFTY 14500 PE   22            3      99.6%
  ...
  ──────────────────────────────────────────────────────────────────
  TOTAL            46,284 instr.    —             1,247  99.97%
```

Instruments with > 5% gap rate are printed to stderr with a WARNING prefix. The C++ mmap consumer should mask those instruments during the flagged date ranges.

---

## 11. Credentials & Configuration

**`.env` (never committed — in `.gitignore`):**
```
KITE_API_KEY=xxxxxxxxxxxx
KITE_API_SECRET=yyyyyyyyyyyyyyyy
KITE_ACCESS_TOKEN=zzzzzzzzzzzzzzzz
```

Parsed by `EnvLoader` — a ~30-line C++ function that reads `KEY=VALUE` lines, strips comments (`#`), and populates a `std::unordered_map<std::string, std::string>`. No third-party dotenv library needed.

**`config.toml` (committed — no secrets):**
```toml
[fetch]
rate_limit_per_second = 3
jitter_ms_min         = 50
jitter_ms_max         = 150
max_retries           = 5
backoff_base_seconds  = 2

[paths]
data_root      = "./data"
registry_db    = "./data/registry.sqlite"
calendar_dir   = "./data/calendar"

[assets]
nifty50_token  = 256265
options_name   = "NIFTY"

[backfill]
start_date = "2020-01-01"
end_date   = "today"

[daily_sync]
trigger_time_ist      = "15:40"
lookforward_expiries  = 3
```

Parsed with `toml++` (header-only, C++17, no exceptions mode available). Config struct is populated at startup and passed const-ref to all subsystems — no global state.

**System cron (daily sync):**
```cron
# IST 15:40 = UTC 10:10
10 10 * * 1-5  /usr/local/bin/alpha-ingest daily-sync >> /var/log/alpha-ingest.log 2>&1
```

No internal scheduler, no daemon process. The binary does one job and exits cleanly.

---

## 12. What This TDD Does Not Cover Yet

Out of scope until this design is approved:

- C++ binary `PriceRecord` format for the mmap consumer (downstream schema)
- The analytics / signal generation layer
- Live WebSocket feed handler (separate binary, separate TDD)
- Production deployment (cloud, VPS, colocation)

---

## 13. Open Questions (Must Verify Before Coding)

| # | Assumption | How to verify |
|---|---|---|
| 1 | `historical_data` accepts tokens for expired contracts | Call with a known 2023 expired token; observe response |
| 2 | Max window for `interval=minute` is 60 calendar days | Request a 61-day window; observe whether Kite truncates or errors |
| 3 | `GET /instruments/NFO` requires no auth header | `curl https://api.kite.trade/instruments/NFO` without `Authorization` |
| 4 | NSE bhavcopy tradingsymbol matches Zerodha exactly | Cross-check 5 known contracts manually |
| 5 | Rate limit is 3/s globally, not per-session | KiteConnect docs + community confirmation |

---

## 14. Review Checklist

Before a single `.cpp` file is created:

- [ ] Questions 1–5 above verified empirically
- [ ] Expiry-centric Parquet layout confirmed compatible with C++ mmap reader design
- [ ] Auth flow option chosen (A = manual paste, B = local server)
- [ ] vcpkg baseline pinned and dependency versions locked
- [ ] `config.toml` reviewed — start/end dates and rate limit confirmed
