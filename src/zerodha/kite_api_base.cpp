#include "kite_api_base.hpp"
#include "../utils/timezone.hpp"
#include <simdjson.h>
#include <spdlog/spdlog.h>

namespace alpha::zerodha {

std::expected<http::Response, Error>
KiteApiBase::authorized_get(const std::string& url, http::QueryParams params) const {
    auto session = session_->get_session();
    if (!session) return std::unexpected(session.error());

    auto resp = http_->get(url, std::move(params),
                           {{"Authorization", session->authorization_header()}});
    if (!resp) return std::unexpected(resp.error());
    return resp;
}

std::expected<std::vector<fetcher::CandleRecord>, Error>
KiteApiBase::parse_candle_response(std::string_view json) {
    simdjson::ondemand::parser parser;
    simdjson::padded_string    padded{json};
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
    if (candles_result.error())
        return std::vector<fetcher::CandleRecord>{};

    std::vector<fetcher::CandleRecord> records;
    records.reserve(400);

    for (auto candle_val : candles_result.value()) {
        auto arr = candle_val.get_array();
        if (arr.error()) continue;

        fetcher::CandleRecord rec{};
        size_t i = 0;
        for (auto field : arr.value()) {
            switch (i++) {
                case 0: { std::string_view ts; if (field.get_string().get(ts) == simdjson::SUCCESS) rec.timestamp_ms = alpha::tz::parse_kite_timestamp(ts); break; }
                case 1: { double v; if (field.get_double().get(v) == simdjson::SUCCESS) rec.open   = static_cast<float>(v); break; }
                case 2: { double v; if (field.get_double().get(v) == simdjson::SUCCESS) rec.high   = static_cast<float>(v); break; }
                case 3: { double v; if (field.get_double().get(v) == simdjson::SUCCESS) rec.low    = static_cast<float>(v); break; }
                case 4: { double v; if (field.get_double().get(v) == simdjson::SUCCESS) rec.close  = static_cast<float>(v); break; }
                case 5: { int64_t v; if (field.get_int64().get(v) == simdjson::SUCCESS) rec.volume = static_cast<int32_t>(v); break; }
                case 6: { int64_t v; if (field.get_int64().get(v) == simdjson::SUCCESS) rec.oi     = static_cast<int32_t>(v); break; }
                default: break;
            }
        }
        if (rec.timestamp_ms != 0) records.push_back(rec);
    }

    spdlog::debug("parse_candle_response: {} candles", records.size());
    return records;
}

} // namespace alpha::zerodha
