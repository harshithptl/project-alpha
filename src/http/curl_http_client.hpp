#pragma once
#include "i_http_client.hpp"
#include <curl/curl.h>
#include <memory>

namespace alpha::http {

class CurlHttpClient final : public IHttpClient {
    // ── RAII wrappers ─────────────────────────────────────────────────────────

    // curl_global_init / curl_global_cleanup — one per process lifetime.
    struct GlobalGuard {
        GlobalGuard()  noexcept { curl_global_init(CURL_GLOBAL_DEFAULT); }
        ~GlobalGuard() noexcept { curl_global_cleanup(); }
    };
    static GlobalGuard global_guard_;

    struct EasyDeleter {
        void operator()(CURL* h) const noexcept { curl_easy_cleanup(h); }
    };
    using EasyHandle = std::unique_ptr<CURL, EasyDeleter>;

    struct SlistDeleter {
        void operator()(curl_slist* s) const noexcept { curl_slist_free_all(s); }
    };
    using SlistPtr = std::unique_ptr<curl_slist, SlistDeleter>;

    // ── Private helpers ───────────────────────────────────────────────────────

    int default_timeout_ms_;

    [[nodiscard]] EasyHandle  make_handle() const;
    [[nodiscard]] SlistPtr    build_slist(const Headers& headers) const;
    [[nodiscard]] std::string build_query_string(CURL* h, const QueryParams& p) const;
    [[nodiscard]] std::string url_encode_form(CURL* h, const FormParams& p) const;

    static size_t write_cb(char* ptr, size_t size, size_t nmemb, void* userdata) noexcept;

public:
    explicit CurlHttpClient(int default_timeout_ms = 30'000);
    ~CurlHttpClient() override = default;

    CurlHttpClient(const CurlHttpClient&)            = delete;
    CurlHttpClient& operator=(const CurlHttpClient&) = delete;
    CurlHttpClient(CurlHttpClient&&)                 = delete;
    CurlHttpClient& operator=(CurlHttpClient&&)      = delete;

    std::expected<Response, Error> execute(const Request& req) override;
};

} // namespace alpha::http
