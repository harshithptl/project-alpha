#pragma once
#include "../i_session_provider.hpp"
#include "kite_credentials.hpp"
#include "../../../http/i_http_client.hpp"
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>

namespace alpha::auth::kite {

class KiteSessionProvider final : public auth::ISessionProvider {
    KiteCredentials                    creds_;
    std::shared_ptr<http::IHttpClient> http_;
    std::filesystem::path              session_file_;

    mutable std::mutex          mu_;
    std::optional<auth::Session> cached_;

    [[nodiscard]] std::expected<auth::Session, Error> load_from_file() const;
    [[nodiscard]] std::expected<void, Error>          save_to_file(const auth::Session&) const;
    [[nodiscard]] std::expected<auth::Session, Error> run_auth_flow();
    [[nodiscard]] std::expected<auth::Session, Error> exchange_token(
        std::string_view request_token);

public:
    KiteSessionProvider(KiteCredentials                    creds,
                        std::shared_ptr<http::IHttpClient> http,
                        std::filesystem::path              session_file);

    std::expected<auth::Session, Error> get_session() override;
    std::expected<void, Error>          invalidate()   override;
};

} // namespace alpha::auth::kite
