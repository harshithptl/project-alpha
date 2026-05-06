#pragma once
#include "../kite_api_base.hpp"
#include "instrument_record.hpp"
#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace alpha::registry {

class InstrumentsFetcher : public zerodha::KiteApiBase {
    static constexpr std::string_view kBaseUrl = "https://api.kite.trade/instruments";

    [[nodiscard]] static std::expected<std::vector<InstrumentRecord>, Error>
    parse_csv(std::string_view csv);

    [[nodiscard]] static bool parse_row(std::string_view line, InstrumentRecord& out);

public:
    struct FetchResult {
        std::vector<InstrumentRecord> records;
        std::string                   raw_csv;   // original bytes, for archival
    };

    InstrumentsFetcher(std::shared_ptr<http::IHttpClient>      http,
                       std::shared_ptr<auth::ISessionProvider> session)
        : KiteApiBase(std::move(http), std::move(session)) {}

    // Download instruments for one exchange (e.g. "NFO") or all exchanges ("").
    // libcurl decompresses the gzip transparently; response.body is plain CSV.
    [[nodiscard]] std::expected<FetchResult, Error>
    fetch(std::string_view exchange = "NFO");

    // Convenience: fetch + write raw CSV to data/instruments/{exchange}/YYYYMMDD.csv.
    // Creates parent directories as needed.
    [[nodiscard]] std::expected<FetchResult, Error>
    fetch_and_archive(std::string_view             exchange,
                      const std::filesystem::path& archive_root);
};

} // namespace alpha::registry
