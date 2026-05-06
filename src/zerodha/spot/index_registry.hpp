#pragma once
#include "../../core/error.hpp"
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace alpha::spot {

struct IndexInfo {
    int32_t     token;   // Kite instrument_token (historical candle API)
    std::string symbol;  // "NSE:NIFTY 50" (quote LTP / OHLC API)
};

// Loads index configuration from a TOML file (config/index_tokens.toml).
// Keeps the token mapping user-maintainable without recompiling.
class IndexRegistry {
    std::unordered_map<std::string, IndexInfo> entries_;

    IndexRegistry() = default;

public:
    [[nodiscard]] static std::expected<IndexRegistry, Error>
    load(const std::filesystem::path& toml_path);

    // Returns info for the given name (e.g. "NIFTY"), or nullopt if not found.
    [[nodiscard]] std::optional<IndexInfo> find(std::string_view name) const;

    [[nodiscard]] const std::unordered_map<std::string, IndexInfo>&
    all() const noexcept { return entries_; }
};

} // namespace alpha::spot
