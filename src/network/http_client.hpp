#pragma once

// Blocking HTTPS client adapter over cpr (spec 11.1, 12.4, 15.2, 17.3). It
// never follows redirects, pins the scheme of the base URL, bounds the
// response size, and keeps the token out of every log path.

#include "network/api_protocol.hpp"
#include "network/endpoint.hpp"

#include <atomic>
#include <cstddef>
#include <expected>
#include <memory>
#include <string>
#include <string_view>

namespace btxr {

// How the token is sent: `Authorization: Bearer` (btxr), `X-Auth-Token`
// (S4T Twin API), or not at all (Keystone login, D-107).
enum class TokenHeader { Bearer, XAuthToken, None };

struct HttpClientConfig {
    Endpoint endpoint;
    int timeout_ms = 3000;
    std::size_t max_response_bytes = 65536;
    bool verify_certificate = true;
    std::string user_agent;
    TokenHeader token_header = TokenHeader::Bearer;
    // Keystone only: copy the X-Subject-Token response header into the result.
    bool capture_subject_token = false;
};

class HttpClient {
public:
    // An empty token sends no token header until set_token().
    static std::expected<std::unique_ptr<HttpClient>, std::string> create(HttpClientConfig config,
                                                                          const std::string& token);
    ~HttpClient();
    HttpClient(const HttpClient&) = delete;
    HttpClient& operator=(const HttpClient&) = delete;

    // Blocking GET of the base URL plus `path`. Setting `cancel` aborts a
    // transfer in progress. Not thread-safe; one caller at a time.
    HttpOutcome get(std::string_view path, const std::atomic<bool>& cancel);

    // Blocking POST of a JSON body (docs/api.md 6). Same rules as get().
    HttpOutcome post(std::string_view path, std::string json_body, const std::atomic<bool>& cancel);

    // Blocking DELETE without a body (docs/api-s4t.md 6). Same rules as get().
    HttpOutcome del(std::string_view path, const std::atomic<bool>& cancel);

    // Replaces the token sent with every later request. Same thread as get().
    void set_token(const std::string& token);

private:
    struct Impl;
    explicit HttpClient(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace btxr
