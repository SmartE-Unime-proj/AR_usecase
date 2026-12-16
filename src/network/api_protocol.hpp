#pragma once

// Device-service requests and their typed results (spec 11, 15.3-15.4).
// The network worker turns an ApiRequest into HTTP and the HTTP outcome back
// into an immutable ApiResult; both translations are pure and live here.

#include "config/config.hpp"
#include "model/action.hpp"
#include "model/auth.hpp"
#include "model/device.hpp"
#include "model/marker_id.hpp"

#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace btxr {

// ---- HTTP boundary (no library types) ---------------------------------------

struct HttpResponse {
    long status = 0;
    std::string body;
    // Keystone's X-Subject-Token header (s4t login only). The network worker
    // takes it out before the response is interpreted; it is never logged.
    std::optional<std::string> subject_token = std::nullopt;
};

enum class TransportErrorKind { Timeout, Connection, Tls, ResponseTooLarge, Cancelled, Other };

struct TransportError {
    TransportErrorKind kind = TransportErrorKind::Other;
    std::string detail; // Library message for the log. Never contains the token.
};

using HttpOutcome = std::expected<HttpResponse, TransportError>;

// ---- API requests and results -----------------------------------------------

enum class ApiRequestKind { ResolveMarker, FetchDevice, Health, InvokeAction, Login };

enum class HttpMethod { Get, Post, Delete };

struct ApiRequest {
    std::uint64_t id = 0;
    ApiRequestKind kind = ApiRequestKind::ResolveMarker;
    MarkerId marker;       // ResolveMarker, InvokeAction.
    std::string device_id; // FetchDevice, InvokeAction.
    // Health and Login carry neither. The login body holds the password, so
    // only the network worker builds it.
    std::optional<ActionInvocation> invocation = std::nullopt; // InvokeAction only.
};

// What the worker needs to speak one protocol (D-106).
struct ProtocolContext {
    Protocol protocol = Protocol::Btxr;
    std::map<std::string, std::vector<S4tActionPreset>> s4t_actions; // Twin profile -> presets.
};

// Path relative to network.base_url, or to network.auth_url for Login.
std::string request_path(const ApiRequest& request, Protocol protocol);
HttpMethod request_method(const ApiRequest& request);
// JSON for a POST, empty for a GET, a DELETE and for Login.
std::string request_body(const ApiRequest& request, Protocol protocol);

enum class FailureKind {
    Unauthenticated, // 401: the token is no longer accepted (global).
    Forbidden,       // 403
    NotFound,        // 404
    Timeout,
    Transport,       // Connection, TLS, or other transport failure.
    Redirect,        // Any 3xx; redirects are never followed.
    TooLarge,        // Body above the response limit.
    Service,         // Other non-2xx status.
    InvalidResponse, // Schema violation or malformed JSON.
    QueueFull,       // The worker's bounded queue rejected the request.
};

struct ApiFailure {
    FailureKind kind = FailureKind::Service;
    long http_status = 0;
    bool transient = false;     // Eligible for automatic retry (docs/api.md 7.1).
    std::string message;        // Short text for the HUD.
    std::string detail;         // Diagnostic text for the log.
    std::string error_code;     // From the error body, if any.
    std::string correlation_id; // From the error body, if any.
};

struct ApiResult {
    std::uint64_t request_id = 0;
    ApiRequestKind kind = ApiRequestKind::ResolveMarker;
    MarkerId marker;
    std::string device_id;
    long http_status = 0;
    double latency_ms = 0.0;
    std::variant<MarkerBinding, Device, ServiceHealth, ActionResult, LoginResult, ApiFailure> outcome;

    const ApiFailure* failure() const { return std::get_if<ApiFailure>(&outcome); }
};

std::string_view to_string(ApiRequestKind kind);
std::string_view to_string(FailureKind kind);

// Classifies an HTTP outcome and validates a successful body. A login
// succeeds only with a 201 that carried a subject token.
ApiResult interpret_response(const ApiRequest& request, const HttpOutcome& outcome,
                             const ProtocolContext& context = {});

// A failure that did not reach the network (for example a full queue).
ApiResult local_failure(const ApiRequest& request, FailureKind kind, std::string message);

} // namespace btxr
