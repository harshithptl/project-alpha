#pragma once
#include "http_types.hpp"
#include "../core/error.hpp"
#include <expected>
#include <string>
#include <utility>

namespace alpha::http {

class IHttpClient {
public:
    virtual ~IHttpClient() = default;

    virtual std::expected<Response, Error> execute(const Request& req) = 0;

    // ── Convenience wrappers built on execute() ───────────────────────────────

    std::expected<Response, Error> get(
        std::string  url,
        QueryParams  params  = {},
        Headers      headers = {})
    {
        return execute({
            .method       = Request::Method::GET,
            .url          = std::move(url),
            .headers      = std::move(headers),
            .query_params = std::move(params)
        });
    }

    std::expected<Response, Error> post_form(
        std::string url,
        FormParams  params,
        Headers     headers = {})
    {
        return execute({
            .method      = Request::Method::POST,
            .url         = std::move(url),
            .headers     = std::move(headers),
            .form_params = std::move(params)
        });
    }

    std::expected<Response, Error> del(
        std::string url,
        Headers     headers = {})
    {
        return execute({
            .method  = Request::Method::DELETE_,
            .url     = std::move(url),
            .headers = std::move(headers)
        });
    }
};

} // namespace alpha::http
