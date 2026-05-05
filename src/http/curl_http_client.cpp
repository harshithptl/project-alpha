#include "curl_http_client.hpp"
#include <spdlog/spdlog.h>
#include <stdexcept>

namespace alpha::http {

// One GlobalGuard for the entire process — initialises OpenSSL, WinSock, etc.
CurlHttpClient::GlobalGuard CurlHttpClient::global_guard_{};

CurlHttpClient::CurlHttpClient(int default_timeout_ms)
    : default_timeout_ms_(default_timeout_ms) {}

CurlHttpClient::EasyHandle CurlHttpClient::make_handle() const {
    CURL* h = curl_easy_init();
    if (!h) throw std::runtime_error("curl_easy_init() returned null");
    return EasyHandle{h};
}

size_t CurlHttpClient::write_cb(char* ptr, size_t size, size_t nmemb,
                                 void* userdata) noexcept {
    static_cast<std::string*>(userdata)->append(ptr, size * nmemb);
    return size * nmemb;
}

CurlHttpClient::SlistPtr CurlHttpClient::build_slist(const Headers& headers) const {
    curl_slist* list = nullptr;
    for (const auto& [k, v] : headers)
        list = curl_slist_append(list, (k + ": " + v).c_str());
    return SlistPtr{list};
}

std::string CurlHttpClient::build_query_string(CURL* h, const QueryParams& params) const {
    std::string qs;
    for (const auto& [k, v] : params) {
        if (!qs.empty()) qs += '&';
        char* ek = curl_easy_escape(h, k.c_str(), static_cast<int>(k.size()));
        char* ev = curl_easy_escape(h, v.c_str(), static_cast<int>(v.size()));
        qs += ek; qs += '='; qs += ev;
        curl_free(ek);
        curl_free(ev);
    }
    return qs;
}

std::string CurlHttpClient::url_encode_form(CURL* h, const FormParams& params) const {
    std::string body;
    for (const auto& [k, v] : params) {
        if (!body.empty()) body += '&';
        char* ek = curl_easy_escape(h, k.c_str(), static_cast<int>(k.size()));
        char* ev = curl_easy_escape(h, v.c_str(), static_cast<int>(v.size()));
        body += ek; body += '='; body += ev;
        curl_free(ek);
        curl_free(ev);
    }
    return body;
}

std::expected<Response, Error> CurlHttpClient::execute(const Request& req) {
    auto handle = make_handle();
    CURL* h     = handle.get();

    std::string response_body;
    response_body.reserve(65'536);  // 64 KB — enough for a full day of candles

    // URL — append query string for GET requests
    std::string full_url = req.url;
    if (!req.query_params.empty())
        full_url += "?" + build_query_string(h, req.query_params);

    curl_easy_setopt(h, CURLOPT_URL,           full_url.c_str());
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(h, CURLOPT_WRITEDATA,     &response_body);

    // Timeouts
    const long timeout = static_cast<long>(req.timeout_ms > 0
                                           ? req.timeout_ms
                                           : default_timeout_ms_);
    curl_easy_setopt(h, CURLOPT_TIMEOUT_MS,        timeout);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT_MS, 10'000L);

    // Transport
    curl_easy_setopt(h, CURLOPT_ACCEPT_ENCODING, "gzip, deflate");
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION,  1L);
    curl_easy_setopt(h, CURLOPT_MAXREDIRS,        5L);

    // TLS — never relax in production
    curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 2L);

    // Headers — X-Kite-Version is required on every request
    Headers merged = req.headers;
    merged.emplace("X-Kite-Version", "3");
    auto slist = build_slist(merged);
    if (slist) curl_easy_setopt(h, CURLOPT_HTTPHEADER, slist.get());

    // Method
    std::string body_data;
    switch (req.method) {
        case Request::Method::GET:
            curl_easy_setopt(h, CURLOPT_HTTPGET, 1L);
            break;

        case Request::Method::POST:
            body_data = req.form_params.empty()
                            ? req.body
                            : url_encode_form(h, req.form_params);
            if (!req.form_params.empty()) {
                // Content-Type not in merged headers yet — add it
                auto* updated = curl_slist_append(slist.release(),
                    "Content-Type: application/x-www-form-urlencoded");
                slist.reset(updated);
                curl_easy_setopt(h, CURLOPT_HTTPHEADER, slist.get());
            }
            curl_easy_setopt(h, CURLOPT_POSTFIELDS,    body_data.c_str());
            curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE, static_cast<long>(body_data.size()));
            break;

        case Request::Method::DELETE_:
            curl_easy_setopt(h, CURLOPT_CUSTOMREQUEST, "DELETE");
            break;
    }

    spdlog::debug("{} {}",
        req.method == Request::Method::POST ? "POST" :
        req.method == Request::Method::DELETE_ ? "DELETE" : "GET",
        full_url);

    const CURLcode res = curl_easy_perform(h);

    if (res != CURLE_OK) {
        const Error::Code code = (res == CURLE_OPERATION_TIMEDOUT)
                                     ? Error::Code::network_timeout
                                     : Error::Code::network_error;
        spdlog::error("curl error {}: {}", static_cast<int>(res), curl_easy_strerror(res));
        return std::unexpected(Error{code, curl_easy_strerror(res)});
    }

    long status_code = 0;
    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status_code);

    Response response;
    response.status_code = static_cast<int>(status_code);
    response.body        = std::move(response_body);

    if (!response.ok()) {
        spdlog::warn("HTTP {} for {}: {}",
            response.status_code, full_url,
            response.body.substr(0, 256));
        return std::unexpected(Error::from_http(response.status_code, response.body));
    }

    return response;
}

} // namespace alpha::http
