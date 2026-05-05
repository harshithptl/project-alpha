#pragma once
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>

namespace alpha::utils {

// Header-only .env parser.
// Handles: KEY=VALUE, KEY="VALUE", KEY='VALUE', inline # comments, blank lines.
class EnvLoader {
    std::unordered_map<std::string, std::string> entries_;

    static std::string_view trim(std::string_view s) noexcept {
        auto a = s.find_first_not_of(" \t\r\n");
        if (a == std::string_view::npos) return {};
        auto b = s.find_last_not_of(" \t\r\n");
        return s.substr(a, b - a + 1);
    }

    static std::string unquote(std::string_view s) {
        if (s.size() >= 2 &&
            ((s.front() == '"'  && s.back() == '"') ||
             (s.front() == '\'' && s.back() == '\'')))
            return std::string(s.substr(1, s.size() - 2));
        return std::string(s);
    }

public:
    EnvLoader() = default;

    explicit EnvLoader(const std::filesystem::path& path) {
        std::ifstream f(path);
        if (!f.is_open()) return;

        std::string line;
        while (std::getline(f, line)) {
            auto sv = trim(line);
            if (sv.empty() || sv[0] == '#') continue;

            auto eq = sv.find('=');
            if (eq == std::string_view::npos) continue;

            auto key = trim(sv.substr(0, eq));
            auto val = trim(sv.substr(eq + 1));

            // Strip inline comments (space + #)
            auto cmt = val.find(" #");
            if (cmt != std::string_view::npos) val = trim(val.substr(0, cmt));

            entries_.emplace(std::string(key), unquote(val));
        }
    }

    [[nodiscard]] std::optional<std::string_view> get(std::string_view key) const {
        auto it = entries_.find(std::string(key));
        if (it == entries_.end()) return std::nullopt;
        return std::string_view{it->second};
    }

    // Returns the value or throws if the key is absent.
    // Use only at startup for required credentials — not inside hot loops.
    [[nodiscard]] std::string require(std::string_view key) const {
        if (auto v = get(key)) return std::string(*v);
        throw std::runtime_error("Required .env key missing: " + std::string(key));
    }
};

} // namespace alpha::utils
