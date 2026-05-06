#include "spot_fetcher.hpp"
#include "../../utils/timezone.hpp"
#include <simdjson.h>
#include <spdlog/spdlog.h>
#include <format>
#include <thread>

namespace alpha::spot {

using namespace std::chrono;

SpotFetcher::SpotFetcher(std::shared_ptr<http::IHttpClient>      http,
                         std::shared_ptr<auth::ISessionProvider> session,
                         IndexRegistry                          registry)
    : KiteApiBase(std::move(http), std::move(session))
    , registry_(std::move(registry))
{}

// ── Live quotes ───────────────────────────────────────────────────────────────

std::expected<float, Error>
SpotFetcher::fetch_ltp(std::string_view name) const {
    const auto info = registry_.find(name);
    if (!info)
        return std::unexpected(Error::parse("unknown index: " + std::string{name}));

    spdlog::debug("SpotFetcher::fetch_ltp  symbol={}", info->symbol);

    auto resp = authorized_get(std::string{kQuoteBase} + "/ltp",
                               {{"i", info->symbol}});
    if (!resp) return std::unexpected(resp.error());

    return parse_ltp(resp->body, info->symbol);
}

std::expected<SpotFetcher::OhlcBar, Error>
SpotFetcher::fetch_ohlc(std::string_view name) const {
    const auto info = registry_.find(name);
    if (!info)
        return std::unexpected(Error::parse("unknown index: " + std::string{name}));

    spdlog::debug("SpotFetcher::fetch_ohlc  symbol={}", info->symbol);

    auto resp = authorized_get(std::string{kQuoteBase} + "/ohlc",
                               {{"i", info->symbol}});
    if (!resp) return std::unexpected(resp.error());

    return parse_ohlc(resp->body, info->symbol);
}

// ── Historical candles ────────────────────────────────────────────────────────

std::expected<std::vector<fetcher::CandleRecord>, Error>
SpotFetcher::fetch_history(std::string_view              name,
                            system_clock::time_point  from_utc,
                            system_clock::time_point  to_utc) const {
    const auto info = registry_.find(name);
    if (!info)
        return std::unexpected(Error::parse("unknown index: " + std::string{name}));

    const std::string url = std::format("{}/{}/minute",
        kHistoricalBase, info->token);

    std::vector<fetcher::CandleRecord> all;
    auto chunk_from = from_utc;
    bool first_chunk = true;

    while (chunk_from < to_utc) {
        const auto chunk_to = std::min(chunk_from + days{kMaxChunkDays}, to_utc);

        const std::string from_str = alpha::tz::to_kite_date_str(chunk_from);
        const std::string to_str   = alpha::tz::to_kite_date_str(chunk_to);

        spdlog::debug("SpotFetcher::fetch_history  token={}  from='{}'  to='{}'",
                      info->token, from_str, to_str);

        if (!first_chunk)
            std::this_thread::sleep_for(milliseconds{350}); // ≈2.8 req/s
        first_chunk = false;

        auto resp = authorized_get(url, {{"from", from_str}, {"to", to_str}, {"oi", "0"}});
        if (!resp) return std::unexpected(resp.error());

        auto bars = parse_candle_response(resp->body);
        if (!bars) return std::unexpected(bars.error());

        all.insert(all.end(),
                   std::make_move_iterator(bars->begin()),
                   std::make_move_iterator(bars->end()));

        chunk_from = chunk_to + minutes{1};
    }

    spdlog::info("SpotFetcher::fetch_history  {} total candles for {}", all.size(), name);
    return all;
}

// ── JSON parsers ──────────────────────────────────────────────────────────────

std::expected<float, Error>
SpotFetcher::parse_ltp(std::string_view json, std::string_view symbol) const {
    simdjson::ondemand::parser parser;
    simdjson::padded_string    padded{json};
    auto doc = parser.iterate(padded);

    std::string_view status;
    if (doc["status"].get(status) != simdjson::SUCCESS || status != "success") {
        std::string_view msg;
        doc["message"].get(msg);
        return std::unexpected(Error{Error::Code::parse_error,
            std::string(msg.empty() ? "quote/ltp API error" : msg)});
    }

    double ltp{};
    if (doc["data"][symbol]["last_price"].get(ltp) != simdjson::SUCCESS)
        return std::unexpected(Error::parse(
            "last_price not found for " + std::string{symbol}));

    return static_cast<float>(ltp);
}

std::expected<SpotFetcher::OhlcBar, Error>
SpotFetcher::parse_ohlc(std::string_view json, std::string_view symbol) const {
    simdjson::ondemand::parser parser;
    simdjson::padded_string    padded{json};
    auto doc = parser.iterate(padded);

    std::string_view status;
    if (doc["status"].get(status) != simdjson::SUCCESS || status != "success") {
        std::string_view msg;
        doc["message"].get(msg);
        return std::unexpected(Error{Error::Code::parse_error,
            std::string(msg.empty() ? "quote/ohlc API error" : msg)});
    }

    auto entry = doc["data"][symbol];

    OhlcBar bar{};
    double v{};

    if (entry["last_price"].get(v) == simdjson::SUCCESS) bar.last_price = static_cast<float>(v);

    // Iterate ohlc object in forward order to avoid simdjson cursor rewinding issues.
    auto ohlc = entry["ohlc"].get_object();
    if (ohlc.error() == simdjson::SUCCESS) {
        for (auto field : ohlc) {
            std::string_view k;
            if (field.unescaped_key().get(k) != simdjson::SUCCESS) continue;
            if (field.value().get_double().get(v) != simdjson::SUCCESS) continue;
            const auto fv = static_cast<float>(v);
            if      (k == "open" ) bar.open  = fv;
            else if (k == "high" ) bar.high  = fv;
            else if (k == "low"  ) bar.low   = fv;
            else if (k == "close") bar.close = fv;
        }
    }

    if (bar.last_price == 0.f && bar.close == 0.f)
        return std::unexpected(Error::parse(
            "no quote data found for " + std::string{symbol}));

    return bar;
}

} // namespace alpha::spot
