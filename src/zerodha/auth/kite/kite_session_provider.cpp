#include "kite_session_provider.hpp"
#include "kite_auth_flow.hpp"
#include "../../../utils/timezone.hpp"
#include <simdjson.h>
#include <spdlog/spdlog.h>
#include <fstream>
#include <format>
#include <iostream>

namespace alpha::auth::kite {

static constexpr std::string_view kTokenEndpoint =
    "https://api.kite.trade/session/token";

KiteSessionProvider::KiteSessionProvider(
    KiteCredentials                    creds,
    std::shared_ptr<http::IHttpClient> http,
    std::filesystem::path              session_file)
    : creds_(std::move(creds))
    , http_(std::move(http))
    , session_file_(std::move(session_file))
{}

// ── Public interface ──────────────────────────────────────────────────────────

std::expected<auth::Session, Error> KiteSessionProvider::get_session() {
    {
        std::unique_lock lock(mu_);
        if (cached_ && cached_->is_valid())
            return *cached_;
    }

    if (auto loaded = load_from_file(); loaded && loaded->is_valid()) {
        std::unique_lock lock(mu_);
        cached_ = *loaded;
        return *loaded;
    }

    return run_auth_flow();
}

std::expected<void, Error> KiteSessionProvider::invalidate() {
    {
        std::unique_lock lock(mu_);
        cached_.reset();
    }
    std::error_code ec;
    if (std::filesystem::exists(session_file_))
        std::filesystem::remove(session_file_, ec);
    if (ec) return std::unexpected(Error::io(ec.message()));
    return {};
}

// ── Private implementation ────────────────────────────────────────────────────

std::expected<auth::Session, Error> KiteSessionProvider::run_auth_flow() {
    std::cout << "\n  Login URL:\n  " << KiteAuthFlow::login_url(creds_) << "\n";

    auto req_token = KiteAuthFlow::prompt_request_token();
    if (!req_token) return std::unexpected(req_token.error());

    return exchange_token(*req_token);
}

std::expected<auth::Session, Error> KiteSessionProvider::exchange_token(
    std::string_view request_token)
{
    auto checksum = KiteAuthFlow::compute_checksum(creds_, request_token);
    if (!checksum) return std::unexpected(checksum.error());

    auto resp = http_->post_form(
        std::string(kTokenEndpoint),
        {{"api_key",       creds_.api_key},
         {"request_token", std::string(request_token)},
         {"checksum",      *checksum}});

    if (!resp) return std::unexpected(resp.error());

    simdjson::ondemand::parser parser;
    simdjson::padded_string    padded(resp->body);
    auto doc = parser.iterate(padded);

    // status is always the first field in Kite responses
    std::string_view status;
    if (doc["status"].get(status) != simdjson::SUCCESS || status != "success") {
        std::string_view msg;
        doc["message"].get(msg);
        return std::unexpected(Error{
            Error::Code::auth_exchange_failed,
            std::string(msg.empty() ? "Token exchange failed" : msg)});
    }

    // Use find_field_unordered — data object fields are in fixed but undocumented order
    auto data = doc["data"].get_object();
    if (data.error())
        return std::unexpected(Error{Error::Code::parse_missing_field, "missing 'data'"});

    auto& obj = data.value();
    std::string_view access_token, user_id, user_name, email, login_time;
    obj.find_field_unordered("access_token").get_string().get(access_token);
    obj.find_field_unordered("user_id").get_string().get(user_id);
    obj.find_field_unordered("user_name").get_string().get(user_name);
    obj.find_field_unordered("email").get_string().get(email);
    obj.find_field_unordered("login_time").get_string().get(login_time);

    if (access_token.empty())
        return std::unexpected(Error{Error::Code::parse_missing_field, "empty access_token"});

    auth::Session s;
    s.api_key      = creds_.api_key;
    s.access_token = std::string(access_token);
    s.user_id      = std::string(user_id);
    s.user_name    = std::string(user_name);
    s.email        = std::string(email);
    s.expires_at   = alpha::tz::parse_login_expiry(login_time);

    {
        std::unique_lock lock(mu_);
        cached_ = s;
    }

    if (auto saved = save_to_file(s); !saved)
        spdlog::warn("Could not persist session to {}: {}",
                     session_file_.string(), saved.error().message);

    spdlog::info("Authenticated as {} ({}) — valid until {} UTC",
        s.user_name, s.user_id,
        std::format("{:%Y-%m-%d %H:%M:%S}",
            std::chrono::floor<std::chrono::seconds>(s.expires_at)));

    return s;
}

std::expected<auth::Session, Error> KiteSessionProvider::load_from_file() const {
    if (!std::filesystem::exists(session_file_))
        return std::unexpected(Error{Error::Code::io_file_not_found, "no session file"});

    auto json = simdjson::padded_string::load(session_file_.string());
    if (json.error())
        return std::unexpected(Error{Error::Code::io_file_not_found,
                                     "failed to read session file"});

    simdjson::ondemand::parser parser;
    auto doc = parser.iterate(json.value());

    std::string_view api_key, access_token, user_id, user_name, email;
    int64_t expires_unix = 0;

    if (doc["api_key"].get(api_key)              != simdjson::SUCCESS ||
        doc["access_token"].get(access_token)    != simdjson::SUCCESS ||
        doc["expires_at_unix"].get(expires_unix) != simdjson::SUCCESS)
        return std::unexpected(Error{Error::Code::parse_missing_field,
                                     "malformed session file"});

    doc["user_id"].get(user_id);
    doc["user_name"].get(user_name);
    doc["email"].get(email);

    auth::Session s;
    s.api_key      = std::string(api_key);
    s.access_token = std::string(access_token);
    s.user_id      = std::string(user_id);
    s.user_name    = std::string(user_name);
    s.email        = std::string(email);
    s.expires_at   = std::chrono::system_clock::time_point{
                         std::chrono::seconds{expires_unix}};
    return s;
}

std::expected<void, Error> KiteSessionProvider::save_to_file(const auth::Session& s) const {
    std::filesystem::create_directories(session_file_.parent_path());

    const auto unix_s = std::chrono::duration_cast<std::chrono::seconds>(
                            s.expires_at.time_since_epoch()).count();

    const std::string json = std::format(
        "{{\n"
        "  \"api_key\": \"{}\",\n"
        "  \"access_token\": \"{}\",\n"
        "  \"user_id\": \"{}\",\n"
        "  \"user_name\": \"{}\",\n"
        "  \"email\": \"{}\",\n"
        "  \"expires_at_unix\": {}\n"
        "}}\n",
        s.api_key, s.access_token, s.user_id, s.user_name, s.email, unix_s);

    std::ofstream f(session_file_, std::ios::trunc);
    if (!f) return std::unexpected(Error::io("Cannot write " + session_file_.string()));
    f << json;
    return {};
}

} // namespace alpha::auth::kite
