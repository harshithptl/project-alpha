#include "index_registry.hpp"
#include <toml++/toml.hpp>
#include <spdlog/spdlog.h>

namespace alpha::spot {

std::expected<IndexRegistry, Error>
IndexRegistry::load(const std::filesystem::path& toml_path) {
    toml::table tbl;
    try {
        tbl = toml::parse_file(toml_path.string());
    } catch (const toml::parse_error& e) {
        return std::unexpected(Error::parse(
            "index_tokens.toml: " + std::string(e.what())));
    }

    IndexRegistry reg;
    for (auto&& [key, val] : tbl) {
        const auto* section = val.as_table();
        if (!section) continue;

        const auto token_node  = section->get("token");
        const auto symbol_node = section->get("symbol");
        if (!token_node || !symbol_node) {
            spdlog::warn("IndexRegistry: skipping '{}' — missing token or symbol",
                         std::string_view{key});
            continue;
        }

        const auto token  = token_node->value<int64_t>();
        const auto symbol = symbol_node->value<std::string>();
        if (!token || !symbol) {
            spdlog::warn("IndexRegistry: skipping '{}' — wrong value types",
                         std::string_view{key});
            continue;
        }

        reg.entries_.emplace(
            std::string{key},
            IndexInfo{static_cast<int32_t>(*token), std::move(*symbol)});
    }

    spdlog::info("IndexRegistry: {} indices loaded from {}",
                 reg.entries_.size(), toml_path.string());
    return reg;
}

std::optional<IndexInfo>
IndexRegistry::find(std::string_view name) const {
    const auto it = entries_.find(std::string{name});
    return (it != entries_.end()) ? std::optional{it->second} : std::nullopt;
}

} // namespace alpha::spot
