#include "kite_fetcher.hpp"
#include "../../utils/timezone.hpp"
#include <spdlog/spdlog.h>
#include <format>

namespace alpha::fetcher {

std::expected<std::vector<CandleRecord>, Error>
KiteFetcher::fetch_minute_candles(const Request& req) {
    const std::string url = std::format("{}/{}/minute",
        kHistoricalBase, req.instrument_token);

    const std::string from_str = alpha::tz::to_kite_date_str(req.from_utc);
    const std::string to_str   = alpha::tz::to_kite_date_str(req.to_utc);

    spdlog::debug("fetch token={} from='{}' to='{}'",
        req.instrument_token, from_str, to_str);

    auto resp = authorized_get(url, {
        {"from", from_str},
        {"to",   to_str},
        {"oi",   req.oi ? "1" : "0"}
    });
    if (!resp) return std::unexpected(resp.error());

    return parse_candle_response(resp->body);
}

} // namespace alpha::fetcher
