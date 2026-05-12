#include "zerodha/auth/kite/kite_credentials.hpp"
#include "zerodha/auth/kite/kite_session_provider.hpp"
#include "zerodha/fetcher/kite_fetcher.hpp"
#include "http/curl_http_client.hpp"
#include "zerodha/registry/instruments_fetcher.hpp"
#include "zerodha/registry/token_registry.hpp"
#include "zerodha/spot/index_registry.hpp"
#include "zerodha/spot/spot_fetcher.hpp"
#include "truedata/truedata_parser.hpp"
#include "utils/env_loader.hpp"
#include "utils/timezone.hpp"
#include "backtest/engine/backtest_runner.hpp"
#include "backtest/metrics/metrics_calculator.hpp"
#include "backtest/output/results_writer.hpp"
#include "backtest/strategy/iron_butterfly.hpp"
#include <spdlog/spdlog.h>
#include <charconv>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <memory>
#include <string_view>
#include <thread>

// ── Factory helpers ───────────────────────────────────────────────────────────

static std::shared_ptr<alpha::http::IHttpClient> make_http() {
    return std::make_shared<alpha::http::CurlHttpClient>();
}

static std::shared_ptr<alpha::auth::ISessionProvider>
make_session(const alpha::utils::EnvLoader& env,
             std::shared_ptr<alpha::http::IHttpClient> http) {
    return std::make_shared<alpha::auth::kite::KiteSessionProvider>(
        alpha::auth::kite::KiteCredentials{
            .api_key    = env.require("KITE_API_KEY"),
            .api_secret = env.require("KITE_API_SECRET"),
        },
        http,
        "data/.session.json");
}

// Parse "YYYY-MM-DD" into a year_month_day.
static std::chrono::year_month_day parse_date(std::string_view s) {
    using namespace std::chrono;
    auto n = [&](int start, int len) noexcept {
        int v = 0;
        for (int i = start; i < start + len; ++i) v = v * 10 + (s[i] - '0');
        return v;
    };
    return year{n(0,4)} / month{static_cast<unsigned>(n(5,2))} / day{static_cast<unsigned>(n(8,2))};
}

// Fetch with up to `max_retries` retries on transient errors (timeout, 5xx, 429).
// Doubles the back-off delay on each retry: 1s → 2s → 4s.
static std::expected<std::vector<alpha::fetcher::CandleRecord>, alpha::Error>
fetch_with_retry(alpha::fetcher::KiteFetcher& fetcher,
                 const alpha::fetcher::KiteFetcher::Request& req,
                 int max_retries = 3)
{
    using namespace std::chrono;
    auto delay = seconds{1};
    for (int attempt = 0; ; ++attempt) {
        auto result = fetcher.fetch_minute_candles(req);
        if (result || !result.error().is_retryable() || attempt >= max_retries)
            return result;
        spdlog::warn("    retryable error (attempt {}/{}): {} — retrying in {}s…",
                     attempt + 1, max_retries, result.error().message, delay.count());
        std::this_thread::sleep_for(delay);
        delay *= 2;
    }
}

// ── Subcommands ───────────────────────────────────────────────────────────────

static int cmd_auth(const alpha::utils::EnvLoader& env) {
    auto http    = make_http();
    auto session = make_session(env, http);

    if (auto r = session->invalidate(); !r)
        spdlog::warn("Could not clear cached session: {}", r.error().message);

    auto result = session->get_session();
    if (!result) {
        spdlog::error("Authentication failed: {}", result.error().message);
        return 1;
    }
    return 0;
}

// Downloads today's NFO instruments CSV from Kite, archives it, and upserts
// every row into the local SQLite registry.  Run this once per trading day
// before any fetch commands so the registry has current tokens.
static int cmd_sync_instruments(const alpha::utils::EnvLoader& env) {
    using namespace std::chrono;

    auto http    = make_http();
    auto session = make_session(env, http);
    alpha::registry::InstrumentsFetcher instr_fetcher{http, session};
    alpha::registry::TokenRegistry registry{"data/registry.db"};

    spdlog::info("Downloading NFO instruments from Kite...");
    auto result = instr_fetcher.fetch_and_archive("NFO", "data/instruments");
    if (!result) {
        spdlog::error("Fetch failed: {}", result.error().message);
        return 1;
    }

    const auto today = std::format("{:%Y-%m-%d}", floor<days>(system_clock::now()));
    auto count = registry.upsert(result->records, today);
    if (!count) {
        spdlog::error("Upsert failed: {}", count.error().message);
        return 1;
    }

    spdlog::info("Synced {} / {} instruments  (registry total: {})",
                 *count, result->records.size(), registry.count());

    auto expiries = registry.get_expiry_dates("NIFTY");
    if (expiries && !expiries->empty())
        spdlog::info("NIFTY expiries in registry: {} (earliest: {}  latest: {})",
                     expiries->size(), expiries->front(), expiries->back());
    return 0;
}

// Fetches 1-min OHLCV+OI candles for every NIFTY CE/PE option in the registry
// for a given expiry date, over the requested date window.  Writes one CSV to
// data/chains/<expiry>_<from>_<to>.csv.
//
// Usage: fetch-chain <expiry> <from> <to>
//   e.g. fetch-chain 2024-01-25 2024-01-15 2024-01-25
//
// Rate-limited to ~2.8 req/s (350 ms sleep between calls).
static int cmd_fetch_chain(const alpha::utils::EnvLoader& env,
                            std::string_view expiry,
                            std::string_view from_date,
                            std::string_view to_date) {
    using namespace std::chrono;
    namespace fs = std::filesystem;

    alpha::registry::TokenRegistry registry{"data/registry.db"};

    auto instruments = registry.get_strikes(expiry, "NIFTY");
    if (!instruments) {
        spdlog::error("Registry error: {}", instruments.error().message);
        return 1;
    }
    if (instruments->empty()) {
        spdlog::error("No NIFTY options found for expiry {}.  "
                      "Run sync-instruments first.", expiry);
        return 1;
    }
    spdlog::info("Found {} NIFTY options for expiry {}", instruments->size(), expiry);

    auto http    = make_http();
    auto session = make_session(env, http);
    alpha::fetcher::KiteFetcher fetcher{http, session};

    const auto from_b  = alpha::tz::session_bounds(parse_date(from_date));
    const auto to_b    = alpha::tz::session_bounds(parse_date(to_date));
    const auto from_tp = system_clock::time_point{milliseconds{from_b.open_utc_ms}};
    const auto to_tp   = system_clock::time_point{milliseconds{to_b.close_utc_ms}};

    fs::create_directories("data/chains");
    const auto out_path = std::format("data/chains/{}_{}_to_{}.csv", expiry, from_date, to_date);
    std::ofstream f{out_path};
    f << "tradingsymbol,instrument_token,strike,type,timestamp_ms,open,high,low,close,volume,oi\n";

    int64_t total_candles = 0;
    int ok = 0, failed = 0;
    const int total = static_cast<int>(instruments->size());

    for (const auto& instr : *instruments) {
        auto result = fetcher.fetch_minute_candles({
            .instrument_token = instr.instrument_token,
            .from_utc = from_tp,
            .to_utc   = to_tp,
            .oi       = true
        });

        if (!result) {
            spdlog::warn("[{}/{}] FAILED {}  {}", ok + ++failed, total,
                          instr.tradingsymbol, result.error().message);
        } else {
            for (const auto& c : *result)
                f << std::format("{},{},{:.0f},{},{},{},{},{},{},{},{}\n",
                      instr.tradingsymbol, instr.instrument_token,
                      instr.strike,        instr.instrument_type,
                      c.timestamp_ms,
                      c.open, c.high, c.low, c.close, c.volume, c.oi);
            total_candles += static_cast<int64_t>(result->size());
            spdlog::info("[{}/{}] {}  {} candles", ++ok + failed, total,
                          instr.tradingsymbol, result->size());
        }

        std::this_thread::sleep_for(milliseconds{350}); // ≈2.8 req/s
    }

    spdlog::info("Done: {} ok  {} failed  {} total candles → {}",
                 ok, failed, total_candles, out_path);
    return failed > 0 ? 1 : 0;
}

// Smoke-test: fetch a week of NIFTY 50 index candles and write to CSV.
static int cmd_test_fetch(const alpha::utils::EnvLoader& env) {
    using namespace std::chrono;
    namespace fs = std::filesystem;

    constexpr int  kToken    = 256265;
    constexpr auto kFromDay  = year{2024}/January/2;
    constexpr auto kToDay    = year{2024}/January/5;

    auto http    = make_http();
    auto session = make_session(env, http);
    alpha::fetcher::KiteFetcher fetcher{http, session};

    auto from_bounds = alpha::tz::session_bounds(kFromDay);
    auto to_bounds   = alpha::tz::session_bounds(kToDay);

    spdlog::info("Fetching NIFTY 50 index (token {}) 2024-01-02 → 2024-01-05...", kToken);

    auto result = fetcher.fetch_minute_candles({
        .instrument_token = kToken,
        .from_utc = system_clock::time_point{milliseconds{from_bounds.open_utc_ms}},
        .to_utc   = system_clock::time_point{milliseconds{to_bounds.close_utc_ms}},
        .oi       = false
    });

    if (!result) {
        spdlog::error("Fetch failed: {}", result.error().message);
        return 1;
    }
    spdlog::info("Got {} candles", result->size());

    fs::create_directories("data/test");
    const std::string out = "data/test/nifty50_2024-01-02_to_2024-01-05.csv";
    std::ofstream f{out};
    f << "timestamp_ms,open,high,low,close,volume\n";
    for (const auto& c : *result)
        f << std::format("{},{},{},{},{},{}\n",
                         c.timestamp_ms, c.open, c.high, c.low, c.close, c.volume);

    spdlog::info("Written → {}", out);
    if (!result->empty()) {
        const auto& first = result->front();
        const auto& last  = result->back();
        spdlog::info("  First: ts={}  O={} H={} L={} C={} V={}",
            first.timestamp_ms, first.open, first.high, first.low, first.close, first.volume);
        spdlog::info("  Last:  ts={}  O={} H={} L={} C={} V={}",
            last.timestamp_ms,  last.open,  last.high,  last.low,  last.close,  last.volume);
    }
    return 0;
}

// Fetches all currently-active NIFTY expiries for a single trading date.
// This is the daily incremental command — run it once per day after market close.
//
// Usage: fetch-daily [YYYY-MM-DD]   (omit date to use today in IST)
//
// Writes one CSV per expiry to data/chains/<expiry>_<date>.csv.
// Skips expiries that already have a file for that date (idempotent).
static int cmd_fetch_daily(const alpha::utils::EnvLoader& env, std::string_view date_arg) {
    using namespace std::chrono;
    namespace fs = std::filesystem;

    // Resolve the target date: argument or today in IST (UTC+5:30).
    std::string date_str;
    if (!date_arg.empty()) {
        date_str = std::string(date_arg);
    } else {
        auto ist_now = floor<days>(system_clock::now() + alpha::tz::kISTOffset);
        date_str = std::format("{:%Y-%m-%d}", ist_now);
    }

    spdlog::info("Daily fetch for {}", date_str);

    alpha::registry::TokenRegistry registry{"data/registry.db"};

    // Active expiries = those that haven't expired before this date.
    auto all_expiries = registry.get_expiry_dates("NIFTY");
    if (!all_expiries || all_expiries->empty()) {
        spdlog::error("No expiries in registry — run sync-instruments first.");
        return 1;
    }

    std::vector<std::string> active;
    for (const auto& exp : *all_expiries)
        if (exp >= date_str) active.push_back(exp);

    if (active.empty()) {
        spdlog::error("No active NIFTY expiries found for {}.", date_str);
        return 1;
    }
    spdlog::info("{} active expiries: {} → {}", active.size(), active.front(), active.back());

    auto http    = make_http();
    auto session = make_session(env, http);
    alpha::fetcher::KiteFetcher fetcher{http, session};

    const auto bounds  = alpha::tz::session_bounds(parse_date(date_str));
    const auto from_tp = system_clock::time_point{milliseconds{bounds.open_utc_ms}};
    const auto to_tp   = system_clock::time_point{milliseconds{bounds.close_utc_ms}};

    fs::create_directories("data/chains");

    int grand_ok = 0, grand_failed = 0;
    int64_t grand_candles = 0;

    for (const auto& expiry : active) {
        const auto out_path = std::format("data/chains/{}_{}.csv", expiry, date_str);
        const auto tmp_path = out_path + ".tmp";

        // Idempotent: skip only if the final file exists (no .tmp = fully written).
        // A leftover .tmp means a previous run was interrupted — delete it and retry.
        if (fs::exists(out_path)) {
            spdlog::info("  {} already complete, skipping.", out_path);
            continue;
        }
        if (fs::exists(tmp_path)) {
            spdlog::info("  Removing incomplete {}, will re-fetch.", tmp_path);
            fs::remove(tmp_path);
        }

        auto instruments = registry.get_strikes(expiry, "NIFTY");
        if (!instruments || instruments->empty()) {
            spdlog::warn("  No strikes for expiry {} — skipping.", expiry);
            continue;
        }

        spdlog::info("  Expiry {}  ({} strikes)…", expiry, instruments->size());

        // Write to .tmp; rename to .csv only on full success (zero failures).
        std::ofstream f{tmp_path};
        f << "tradingsymbol,instrument_token,strike,type,"
             "timestamp_ms,open,high,low,close,volume,oi\n";

        int ok = 0, failed = 0;
        int64_t candles = 0;
        const int total = static_cast<int>(instruments->size());

        for (const auto& instr : *instruments) {
            auto result = fetch_with_retry(fetcher, {
                .instrument_token = instr.instrument_token,
                .from_utc = from_tp,
                .to_utc   = to_tp,
                .oi       = true
            });

            if (!result) {
                spdlog::warn("    [{}/{}] FAILED {}  {}", ok + ++failed, total,
                              instr.tradingsymbol, result.error().message);
            } else {
                for (const auto& c : *result)
                    f << std::format("{},{},{:.0f},{},{},{},{},{},{},{},{}\n",
                          instr.tradingsymbol, instr.instrument_token,
                          instr.strike,        instr.instrument_type,
                          c.timestamp_ms,
                          c.open, c.high, c.low, c.close, c.volume, c.oi);
                candles += static_cast<int64_t>(result->size());
                ++ok;
            }
            std::this_thread::sleep_for(milliseconds{350}); // ≈2.8 req/s
        }

        f.close();

        if (failed == 0 && candles == 0 && ok > 0) {
            // All instruments returned success but zero candles — trading holiday or
            // market was closed for this date. Don't write an empty CSV.
            fs::remove(tmp_path);
            spdlog::warn("  {} → 0 candles across all {} instruments — "
                         "trading holiday or non-trading day, skipping file.",
                         expiry, ok);
        } else if (failed == 0) {
            fs::rename(tmp_path, out_path);
            spdlog::info("  {} → {} candles  ✓  {}", expiry, candles, out_path);
        } else {
            // Leave .tmp in place so the user can inspect it; it will be deleted on next retry.
            spdlog::warn("  {} → {} ok  {} FAILED  {} candles  (incomplete — will retry next run)",
                          expiry, ok, failed, candles);
        }

        grand_ok      += ok;
        grand_failed  += failed;
        grand_candles += candles;
    }

    spdlog::info("Done: {} ok  {} failed  {} total candles", grand_ok, grand_failed, grand_candles);
    return grand_failed > 0 ? 1 : 0;
}

// Load and parse TrueData bars for a specific trading date from the flat trueData directory.
// Prints instrument count, total bar count, arena size, and a sample of series.
//
// Usage: load-truedata <truedata_dir> <YYYY-MM-DD> [underlying]
//   e.g. load-truedata data/trueData 2022-10-06 NIFTY
static int cmd_load_truedata(std::string_view truedata_dir_arg,
                              std::string_view date_arg,
                              std::string_view underlying_arg) {
    using namespace std::chrono;
    namespace fs = std::filesystem;

    if (date_arg.empty()) {
        std::cerr << "Usage: load-truedata <truedata_dir> <YYYY-MM-DD> [underlying]\n";
        return 1;
    }

    const std::string underlying = underlying_arg.empty() ? "NIFTY"
                                                          : std::string(underlying_arg);
    const auto trading_date = parse_date(date_arg);

    spdlog::info("Loading TrueData  dir={}  date={}  underlying={}",
                 truedata_dir_arg,
                 std::format("{:%Y-%m-%d}", trading_date),
                 underlying);

    const auto t0 = steady_clock::now();
    auto result   = alpha::truedata::load_day(
                        fs::path(truedata_dir_arg), underlying, trading_date);
    const auto elapsed_ms = duration_cast<milliseconds>(steady_clock::now() - t0).count();

    if (!result) {
        spdlog::error("Load failed: {}", result.error().message);
        return 1;
    }

    const auto& store = *result;
    const int64_t total_bars = static_cast<int64_t>(store.arena.size());
    const int64_t arena_bytes = total_bars * static_cast<int64_t>(sizeof(alpha::fetcher::CandleRecord));

    spdlog::info("Loaded in {}ms", elapsed_ms);
    spdlog::info("  trading date : {}", std::format("{:%Y-%m-%d}", store.trading_date));
    spdlog::info("  instruments  : {}", store.series.size());
    spdlog::info("  total bars   : {}", total_bars);
    spdlog::info("  arena        : {:.1f} KB  ({} bytes/record, 1 allocation)",
                 arena_bytes / 1024.0, sizeof(alpha::fetcher::CandleRecord));

    // Print first 5 series as a sanity check
    const size_t preview = std::min(store.series.size(), size_t{5});
    for (size_t i = 0; i < preview; ++i) {
        const auto& s    = store.series[i];
        const char* type = s.meta.option_type == alpha::truedata::OptionType::CE ? "CE" : "PE";

        // Convert first bar's UTC ms to IST for display
        std::string first_ist = "—";
        if (!s.bars.empty()) {
            auto tp = floor<minutes>(
                system_clock::time_point{milliseconds{s.bars.front().timestamp_ms}}
                + alpha::tz::kISTOffset);
            first_ist = std::format("{:%H:%M} IST", tp);
        }
        spdlog::info("  [{:.0f} {} exp:{}]  {} bars  first={}",
                     s.meta.strike, type,
                     std::format("{:%Y-%m-%d}", s.meta.expiry),
                     s.bars.size(), first_ist);
    }
    if (store.series.size() > preview)
        spdlog::info("  ... and {} more", store.series.size() - preview);

    return 0;
}

// ── Spot subcommands ──────────────────────────────────────────────────────────

static alpha::spot::SpotFetcher make_spot_fetcher(
    const alpha::utils::EnvLoader& env,
    const std::string& registry_path = "config/index_tokens.toml")
{
    auto http    = make_http();
    auto session = make_session(env, http);
    auto reg = alpha::spot::IndexRegistry::load(registry_path);
    if (!reg) {
        spdlog::error("Failed to load index registry: {}", reg.error().message);
        std::exit(1);
    }
    return alpha::spot::SpotFetcher{http, session, std::move(*reg)};
}

// Print live last-traded price for one index.
// Usage: spot-ltp <name>   e.g. spot-ltp NIFTY
static int cmd_spot_ltp(const alpha::utils::EnvLoader& env, std::string_view name) {
    auto fetcher = make_spot_fetcher(env);
    auto result  = fetcher.fetch_ltp(name);
    if (!result) {
        spdlog::error("spot-ltp failed: {}", result.error().message);
        return 1;
    }
    spdlog::info("{} LTP: {:.2f}", name, *result);
    return 0;
}

// Print live OHLC for one index.
// Usage: spot-ohlc <name>   e.g. spot-ohlc BANKNIFTY
static int cmd_spot_ohlc(const alpha::utils::EnvLoader& env, std::string_view name) {
    auto fetcher = make_spot_fetcher(env);
    auto result  = fetcher.fetch_ohlc(name);
    if (!result) {
        spdlog::error("spot-ohlc failed: {}", result.error().message);
        return 1;
    }
    const auto& b = *result;
    spdlog::info("{} OHLC  last={:.2f}  O={:.2f}  H={:.2f}  L={:.2f}  C={:.2f}",
                 name, b.last_price, b.open, b.high, b.low, b.close);
    return 0;
}

// Fetch historical 1-min candles for one index and write to CSV.
// Usage: spot-history <name> <from> <to>   e.g. spot-history NIFTY 2020-01-01 2026-01-01
// Long ranges are auto-chunked into ≤59-day windows with 350ms pacing.
static int cmd_spot_history(const alpha::utils::EnvLoader& env,
                             std::string_view name,
                             std::string_view from_date,
                             std::string_view to_date) {
    using namespace std::chrono;

    const auto from_bounds = alpha::tz::session_bounds(parse_date(from_date));
    const auto to_bounds   = alpha::tz::session_bounds(parse_date(to_date));
    const auto from_tp     = system_clock::time_point{milliseconds{from_bounds.open_utc_ms}};
    const auto to_tp       = system_clock::time_point{milliseconds{to_bounds.close_utc_ms}};

    spdlog::info("spot-history  index={}  {} → {}", name, from_date, to_date);

    auto fetcher = make_spot_fetcher(env);
    auto result  = fetcher.fetch_history(name, from_tp, to_tp);
    if (!result) {
        spdlog::error("spot-history failed: {}", result.error().message);
        return 1;
    }

    namespace fs = std::filesystem;
    fs::create_directories("data/spot");
    const auto out_path = std::format("data/spot/{}_{}_{}.csv", name, from_date, to_date);

    std::ofstream f{out_path};
    f << "timestamp_ms,open,high,low,close,volume\n";
    for (const auto& c : *result)
        f << std::format("{},{:.2f},{:.2f},{:.2f},{:.2f},{}\n",
                         c.timestamp_ms, c.open, c.high, c.low, c.close, c.volume);

    spdlog::info("Wrote {} candles → {}", result->size(), out_path);
    return 0;
}

// ── Backtest subcommand ───────────────────────────────────────────────────────

// Run 0DTE NIFTY iron butterfly backtest over TrueData + spot CSVs.
//
// Usage:
//   backtest <truedata_dir> <spot_dir> <from> <to> <wing_width> <stop_loss_pct>
//            [slippage=0.005] [out_dir=data/backtest] [exit_time=14:00]
//            [vix_cap=30] [vix_floor=15]
//   Set vix_cap=0 to disable the VIX filter entirely.
//
// Example:
//   backtest data/trueData data/spot 2020-01-02 2026-04-30 200 1.5
//   backtest data/trueData data/spot 2020-01-02 2026-04-30 200 1.5 0.005 data/out 14:00 30 15 75
static int cmd_backtest(int argc, char** argv) {
    if (argc < 7) {
        std::cerr
            << "Usage: backtest <truedata_dir> <spot_dir> <from> <to>"
               " <wing_width> <stop_loss_pct>"
               " [slippage=0.005] [out_dir=data/backtest] [exit_time=14:00]"
               " [vix_cap=27] [vix_floor=15] [delta=0.05]"
               " [profit_target=0] [pe_wing_extra=0] [entry_time=9:30]\n"
               "  wing_width=0  — delta-based wing placement\n"
               "  profit_target — 0=off, 0.70=exit at 70% credit collected\n"
               "  pe_wing_extra — extra points on PE wing (0=symmetric)\n"
               "  lot size is always taken from the NSE historical calendar\n"
               "  e.g. backtest data/trueData data/spot 2020-01-02 2026-04-30 0 0.30\n";
        return 1;
    }

    namespace fs = std::filesystem;

    const fs::path  truedata_dir{argv[1]};
    const fs::path  spot_dir{argv[2]};
    const auto      from_date    = parse_date(argv[3]);
    const auto      to_date      = parse_date(argv[4]);
    const int32_t   wing_width   = std::stoi(argv[5]);
    const float     stop_loss    = std::stof(argv[6]);
    const float     slippage     = argc >= 8 ? std::stof(argv[7]) : 0.005f;
    const fs::path  out_dir      = argc >= 9 ? fs::path{argv[8]} : fs::path{"data/backtest"};

    // exit_time as "HH:MM" string, default 14:00 IST
    int exit_hour = 14, exit_min = 0;
    if (argc >= 10) {
        std::string_view et{argv[9]};
        const auto colon = et.find(':');
        if (colon != std::string_view::npos) {
            std::from_chars(et.data(),             et.data() + colon,      exit_hour);
            std::from_chars(et.data() + colon + 1, et.data() + et.size(), exit_min);
        }
    }

    const float   vix_cap           = argc >= 11 ? std::stof(argv[10]) : 27.0f;
    const float   vix_floor         = argc >= 12 ? std::stof(argv[11]) : 15.0f;
    const float   delta_target      = argc >= 13 ? std::stof(argv[12]) : 0.05f;
    const float   profit_target_pct = argc >= 14 ? std::stof(argv[13]) : 0.0f;
    const int32_t pe_wing_extra     = argc >= 15 ? std::stoi(argv[14]) : 0;

    // entry_time as "HH:MM" string, default 9:30 IST
    int entry_hour = 9, entry_min = 30;
    if (argc >= 16) {
        std::string_view en{argv[15]};
        const auto colon = en.find(':');
        if (colon != std::string_view::npos) {
            std::from_chars(en.data(),             en.data() + colon,      entry_hour);
            std::from_chars(en.data() + colon + 1, en.data() + en.size(), entry_min);
        }
    }

    const float min_slip_passive      = argc >= 17 ? std::stof(argv[16]) : 0.75f;
    const float min_slip_aggr         = argc >= 18 ? std::stof(argv[17]) : 3.00f;
    const float kill_switch_loss      = argc >= 19 ? std::stof(argv[18]) : 0.0f;
    const float min_entry_credit      = argc >= 20 ? std::stof(argv[19]) : 0.0f;
    const float max_open_gap_pct      = argc >= 21 ? std::stof(argv[20]) : 0.0f;
    const float vix_lot_scale_thresh  = argc >= 22 ? std::stof(argv[21]) : 0.0f;

    spdlog::info("Backtest: {} → {}  wing={}  delta={:.2f}  sl={:.0f}%  pt={:.0f}%  ks=₹{:.0f}  "
                 "min_credit=₹{:.0f}  gap={:.1f}%  lot_scale_vix={:.1f}  "
                 "pe_extra={}  slip={:.1f}%(passive≥₹{:.2f} aggr≥₹{:.2f})  "
                 "entry={}:{:02d}IST  exit={}:{:02d}IST  vix=[{:.1f},{:.1f}]  lot_size=calendar  out={}",
                 argv[3], argv[4], wing_width == 0 ? "delta" : std::to_string(wing_width),
                 delta_target,
                 stop_loss * 100.0f,
                 profit_target_pct * 100.0f,
                 kill_switch_loss,
                 min_entry_credit,
                 max_open_gap_pct * 100.0f,
                 vix_lot_scale_thresh,
                 pe_wing_extra,
                 slippage * 100.0f,
                 min_slip_passive,
                 min_slip_aggr,
                 entry_hour, entry_min,
                 exit_hour, exit_min,
                 vix_floor, vix_cap,
                 out_dir.string());

    alpha::backtest::IronButterflyConfig cfg{
        .wing_width               = wing_width,
        .delta_target             = delta_target,
        .stop_loss_pct            = stop_loss,
        .profit_target_pct        = profit_target_pct,
        .vix_floor                = vix_floor,
        .vix_abs_cap              = vix_cap,
        .pe_wing_extra            = pe_wing_extra,
        .entry_hour               = entry_hour,
        .entry_min                = entry_min,
        .exit_hour                = exit_hour,
        .exit_min                 = exit_min,
        .kill_switch_loss         = kill_switch_loss,
        .min_entry_credit         = min_entry_credit,
        .max_open_gap_pct         = max_open_gap_pct,
        .vix_lot_scale_threshold  = vix_lot_scale_thresh,
    };
    alpha::backtest::IronButterfly strategy{cfg};

    alpha::backtest::RunnerConfig runner_cfg{
        .truedata_dir  = truedata_dir,
        .spot_dir      = spot_dir,
        .underlying    = "NIFTY",
        .from_date     = from_date,
        .to_date       = to_date,
        .slippage_rate   = slippage,
        .min_slip_passive = min_slip_passive,
        .min_slip_aggr    = min_slip_aggr,
    };

    alpha::backtest::BacktestRunner runner;
    const auto records = runner.run(runner_cfg, strategy);

    const auto metrics = alpha::backtest::MetricsCalculator::compute(records);
    alpha::backtest::ResultsWriter{out_dir}.write(records, metrics);

    return 0;
}

// ── Entry point ───────────────────────────────────────────────────────────────

static void print_usage(std::string_view prog) {
    std::cerr
        << "Usage: " << prog << " <subcommand> [args]\n\n"
           "Subcommands:\n"
           "  auth                               Authenticate with Kite (interactive)\n"
           "  sync-instruments                   Download today's NFO instruments → registry\n"
           "  fetch-daily [YYYY-MM-DD]           Fetch all active NIFTY expiries for a date\n"
           "                                       (omit date → uses today in IST)\n"
           "  fetch-chain <exp> <from> <to>      Fetch one expiry over a custom date range\n"
           "  test-fetch                         Smoke test: fetch NIFTY 50 index (no registry)\n"
           "  load-truedata <dir> <YYYY-MM-DD> [under]  Parse TrueData bars for a date\n"
           "  spot-ltp     <name>                Live last-traded price  (e.g. NIFTY)\n"
           "  spot-ohlc    <name>                Live OHLC + last price\n"
           "  spot-history <name> <from> <to>    Historical 1-min candles → data/spot/\n"
           "  backtest <td_dir> <spot_dir> <from> <to> <wing> <sl_pct> [slip=0.005] [out_dir]\n"
           "                                     Run 0DTE iron butterfly backtest\n\n";
}

int main(int argc, char** argv) {
    spdlog::set_level(spdlog::level::info);
    spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%-5l%$] %v");

    if (argc < 2) { print_usage(argv[0]); return 1; }

    alpha::utils::EnvLoader env{".env"};
    const std::string_view  subcmd{argv[1]};

    if (subcmd == "auth")              return cmd_auth(env);
    if (subcmd == "sync-instruments")  return cmd_sync_instruments(env);
    if (subcmd == "test-fetch")        return cmd_test_fetch(env);
    if (subcmd == "fetch-daily")
        return cmd_fetch_daily(env, argc >= 3 ? argv[2] : "");

    if (subcmd == "fetch-chain") {
        if (argc < 5) {
            std::cerr << "Usage: fetch-chain <expiry> <from> <to>\n"
                         "  e.g. fetch-chain 2024-01-25 2024-01-15 2024-01-25\n";
            return 1;
        }
        return cmd_fetch_chain(env, argv[2], argv[3], argv[4]);
    }

    if (subcmd == "load-truedata") {
        if (argc < 4) {
            std::cerr << "Usage: load-truedata <truedata_dir> <YYYY-MM-DD> [underlying]\n"
                         "  e.g. load-truedata data/trueData 2022-10-06 NIFTY\n";
            return 1;
        }
        return cmd_load_truedata(argv[2], argv[3], argc >= 5 ? argv[4] : "");
    }

    if (subcmd == "spot-ltp") {
        if (argc < 3) { std::cerr << "Usage: spot-ltp <name>  e.g. spot-ltp NIFTY\n"; return 1; }
        return cmd_spot_ltp(env, argv[2]);
    }

    if (subcmd == "spot-ohlc") {
        if (argc < 3) { std::cerr << "Usage: spot-ohlc <name>  e.g. spot-ohlc BANKNIFTY\n"; return 1; }
        return cmd_spot_ohlc(env, argv[2]);
    }

    if (subcmd == "spot-history") {
        if (argc < 5) {
            std::cerr << "Usage: spot-history <name> <from> <to>\n"
                         "  e.g. spot-history NIFTY 2020-01-01 2026-01-01\n";
            return 1;
        }
        return cmd_spot_history(env, argv[2], argv[3], argv[4]);
    }

    if (subcmd == "backtest")
        return cmd_backtest(argc - 1, argv + 1);

    std::cerr << "Unknown subcommand: " << subcmd << "\n\n";
    print_usage(argv[0]);
    return 1;
}
