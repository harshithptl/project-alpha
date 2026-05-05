#include "kite_fetcher.hpp"
#include "../../utils/timezone.hpp"
#include <simdjson.h>
#include <spdlog/spdlog.h>
#include <format>

namespace alpha::fetcher {

KiteFetcher::KiteFetcher(
    std::shared_ptr<http::IHttpClient>      http,
    std::shared_ptr<auth::ISessionProvider> session)
    : http_(std::move(http))
    , session_(std::move(session))
{}

std::expected<std::vector<CandleRecord>, Error>
KiteFetcher::fetch_minute_candles(const Request& req) {
    auto session = session_->get_session();
    if (!session) return std::unexpected(session.error());

    const std::string url = std::format("{}/{}/minute",
        kHistoricalBase, req.instrument_token);

    const std::string from_str = alpha::tz::to_kite_date_str(req.from_utc);
    const std::string to_str   = alpha::tz::to_kite_date_str(req.to_utc);

    spdlog::debug("fetch token={} from='{}' to='{}'",
        req.instrument_token, from_str, to_str);

    auto resp = http_->get(
        url,
        {{"from", from_str},
         {"to",   to_str},
         {"oi",   req.oi ? "1" : "0"}},
        {{"Authorization", session->authorization_header()}});

    if (!resp) return std::unexpected(resp.error());

    return parse_candles(resp->body);
}

std::expected<std::vector<CandleRecord>, Error>
KiteFetcher::parse_candles(std::string_view json) const {
    simdjson::ondemand::parser parser;
    simdjson::padded_string    padded(json);
    auto doc = parser.iterate(padded);

    std::string_view status;
    if (doc["status"].get(status) != simdjson::SUCCESS || status != "success") {
        std::string_view msg;
        doc["message"].get(msg);
        return std::unexpected(Error{
            Error::Code::parse_error,
            std::string(msg.empty() ? "Unexpected API response status" : msg)});
    }

    auto candles_result = doc["data"]["candles"].get_array();
    if (candles_result.error()) {
        // Missing or null candles array — treat as zero-volume day, not an error
        return std::vector<CandleRecord>{};
    }

    std::vector<CandleRecord> records;
    records.reserve(400);  // 375 bars per full trading day + buffer

    for (auto candle_val : candles_result.value()) {
        auto arr = candle_val.get_array();
        if (arr.error()) continue;

        CandleRecord rec{};
        size_t i = 0;

        for (auto field : arr.value()) {
            switch (i++) {
                case 0: {
                    std::string_view ts;
                    if (field.get_string().get(ts) == simdjson::SUCCESS)
                        rec.timestamp_ms = alpha::tz::parse_kite_timestamp(ts);
                    break;
                }
                case 1: { double v; if (field.get_double().get(v) == simdjson::SUCCESS) rec.open   = static_cast<float>(v); break; }
                case 2: { double v; if (field.get_double().get(v) == simdjson::SUCCESS) rec.high   = static_cast<float>(v); break; }
                case 3: { double v; if (field.get_double().get(v) == simdjson::SUCCESS) rec.low    = static_cast<float>(v); break; }
                case 4: { double v; if (field.get_double().get(v) == simdjson::SUCCESS) rec.close  = static_cast<float>(v); break; }
                case 5: { int64_t v; if (field.get_int64().get(v) == simdjson::SUCCESS) rec.volume = static_cast<int32_t>(v); break; }
                case 6: { int64_t v; if (field.get_int64().get(v) == simdjson::SUCCESS) rec.oi     = static_cast<int32_t>(v); break; }
                default: break;
            }
        }

        if (rec.timestamp_ms != 0)  // skip any malformed rows
            records.push_back(rec);
    }

    spdlog::debug("parsed {} candles", records.size());
    return records;
}

} // namespace alpha::fetcher
