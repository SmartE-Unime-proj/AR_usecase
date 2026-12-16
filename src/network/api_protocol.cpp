#include "network/api_protocol.hpp"

#include "network/api_schema.hpp"
#include "network/s4t_schema.hpp"

namespace btxr {
namespace {

ApiResult base_result(const ApiRequest& request) {
    ApiResult r;
    r.request_id = request.id;
    r.kind = request.kind;
    r.marker = request.marker;
    r.device_id = request.device_id;
    return r;
}

ApiFailure transport_failure(const TransportError& e) {
    ApiFailure f;
    f.detail = e.detail;
    switch (e.kind) {
    case TransportErrorKind::Timeout:
        f.kind = FailureKind::Timeout;
        f.message = "Service timed out";
        f.transient = true;
        break;
    case TransportErrorKind::Connection:
        f.kind = FailureKind::Transport;
        f.message = "Service unreachable";
        f.transient = true;
        break;
    case TransportErrorKind::Tls:
        f.kind = FailureKind::Transport;
        f.message = "Secure connection failed";
        f.transient = true;
        break;
    case TransportErrorKind::ResponseTooLarge:
        f.kind = FailureKind::TooLarge;
        f.message = "Response too large";
        break;
    case TransportErrorKind::Cancelled:
    case TransportErrorKind::Other:
        f.kind = FailureKind::Transport;
        f.message = "Service request failed";
        f.transient = true;
        break;
    }
    return f;
}

const char* not_found_message(ApiRequestKind kind) {
    switch (kind) {
    case ApiRequestKind::ResolveMarker:
        return "Marker not registered";
    case ApiRequestKind::FetchDevice:
        return "Device not found";
    case ApiRequestKind::Health:
        return "Health endpoint not found";
    case ApiRequestKind::InvokeAction:
        return "Action endpoint not found";
    case ApiRequestKind::Login:
        return "Login endpoint not found";
    }
    return "Not found";
}

ApiFailure http_failure(const ApiRequest& request, const HttpResponse& response, Protocol protocol) {
    ApiFailure f;
    f.http_status = response.status;
    const long s = response.status;
    if (s >= 300 && s < 400) {
        f.kind = FailureKind::Redirect;
        f.message = "Redirect rejected";
    } else if (s == 401) {
        f.kind = FailureKind::Unauthenticated;
        f.message = request.kind == ApiRequestKind::Login ? "Login rejected" : "Authentication rejected";
    } else if (s == 403) {
        f.kind = FailureKind::Forbidden;
        f.message = "Access denied";
    } else if (s == 404) {
        f.kind = FailureKind::NotFound;
        f.message = not_found_message(request.kind);
    } else if (s >= 200 && s < 300) {
        f.kind = FailureKind::InvalidResponse;
        f.message = "Invalid service response";
    } else {
        f.kind = FailureKind::Service;
        f.message = "Service error (HTTP " + std::to_string(s) + ")";
        f.transient = s == 429 || s >= 500;
    }
    f.detail = "HTTP " + std::to_string(s);

    if (protocol == Protocol::S4t || request.kind == ApiRequestKind::Login) {
        // S4T and Keystone errors carry only a message (docs/api-s4t.md 3).
        if (auto message = parse_s4t_error(response.body); message && !message->empty() &&
                                                           f.kind != FailureKind::Unauthenticated &&
                                                           f.kind != FailureKind::Redirect) {
            f.message = *message;
        }
        if (s == 422) {
            // A refused write names each property and why (D-112).
            if (auto refusal = parse_s4t_refusal(response.body)) {
                f.message = refusal->message;
                f.detail += " " + refusal->detail;
            }
        } else if (s == 409) {
            f.message = "Device has not reported yet";
        } else if (auto detail = parse_s4t_error_detail(response.body)) {
            f.detail += " " + *detail;
        }
        return f;
    }

    // The structured body refines the message and the retry decision. A 401
    // stays global whatever the body says.
    if (auto e = parse_api_error(response.body)) {
        f.error_code = e->code;
        f.correlation_id = e->correlation_id;
        f.detail += " " + e->code;
        if (f.kind != FailureKind::Unauthenticated && f.kind != FailureKind::Redirect &&
            !e->message.empty()) {
            f.message = e->message;
        }
        if (f.kind == FailureKind::Service || f.kind == FailureKind::Forbidden ||
            f.kind == FailureKind::NotFound) {
            f.transient = e->retryable;
        }
    }
    return f;
}

// Stores a parse result in `r`, or the parser's reason as an invalid response.
template <typename T, typename Invalid>
void store(ApiResult& r, std::expected<T, std::string> parsed, Invalid& invalid) {
    if (parsed) {
        r.outcome = std::move(*parsed);
    } else {
        r.outcome = invalid(std::move(parsed.error()));
    }
}

// Successful S4T and Keystone answers (docs/api-s4t.md).
template <typename Invalid>
void interpret_s4t(ApiResult& r, const ApiRequest& request, const HttpResponse& response,
                   const ProtocolContext& context, Invalid& invalid) {
    switch (request.kind) {
    case ApiRequestKind::Login:
        if (!response.subject_token || response.subject_token->empty()) {
            r.outcome = invalid("login response without X-Subject-Token");
            return;
        }
        store(r, parse_keystone_login(response.body), invalid);
        return;
    case ApiRequestKind::ResolveMarker: {
        auto binding = parse_s4t_short_id(response.body, request.marker);
        if (binding) {
            r.device_id = binding->device_id;
        }
        store(r, std::move(binding), invalid);
        return;
    }
    case ApiRequestKind::FetchDevice:
        store(r, parse_twin_status(response.body, request.device_id, context.s4t_actions), invalid);
        return;
    case ApiRequestKind::Health:
        store(r, parse_s4t_health(response.body), invalid);
        return;
    case ApiRequestKind::InvokeAction:
        if (!request.invocation) {
            r.outcome = invalid("action request without an invocation");
            return;
        }
        if (request.invocation->clear_property) {
            store(r, parse_clear_result(response.body, *request.invocation), invalid);
        } else {
            store(r, parse_desired_result(response.body, *request.invocation), invalid);
        }
        return;
    }
}

// The invocation of an S4T clear preset, or null for any other request.
const ActionInvocation* clear_invocation(const ApiRequest& request) {
    if (request.kind != ApiRequestKind::InvokeAction || !request.invocation ||
        !request.invocation->clear_property) {
        return nullptr;
    }
    return &*request.invocation;
}

// A clear that finds nothing desired leaves the twin as wanted (D-111).
ActionResult nothing_to_withdraw(const ActionInvocation& invocation) {
    ActionResult a;
    a.client_request_id = invocation.client_request_id;
    a.device_id = invocation.device_id;
    a.action_id = invocation.action_id;
    a.result = ActionResultKind::Completed;
    a.device_version = invocation.expected_device_version;
    a.status_code = "nothing_desired";
    a.status_label = "Nothing to withdraw";
    return a;
}

} // namespace

std::string request_path(const ApiRequest& request, Protocol protocol) {
    if (request.kind == ApiRequestKind::Login) {
        return keystone_tokens_path();
    }
    if (protocol == Protocol::S4t) {
        switch (request.kind) {
        case ApiRequestKind::ResolveMarker:
            return s4t_short_id_path(request.marker);
        case ApiRequestKind::FetchDevice:
            return s4t_status_path(request.device_id);
        case ApiRequestKind::Health:
            return s4t_health_path();
        case ApiRequestKind::InvokeAction:
            if (const ActionInvocation* clear = clear_invocation(request)) {
                return s4t_desired_property_path(request.device_id, clear->clear_property.value_or(""));
            }
            return s4t_desired_path(request.device_id);
        case ApiRequestKind::Login:
            break;
        }
        return {};
    }
    switch (request.kind) {
    case ApiRequestKind::ResolveMarker:
        return marker_path(request.marker);
    case ApiRequestKind::FetchDevice:
        return device_path(request.device_id);
    case ApiRequestKind::Health:
        return health_path();
    case ApiRequestKind::InvokeAction:
        return action_invocations_path();
    case ApiRequestKind::Login:
        break;
    }
    return {};
}

HttpMethod request_method(const ApiRequest& request) {
    if (clear_invocation(request)) {
        return HttpMethod::Delete;
    }
    return request.kind == ApiRequestKind::InvokeAction || request.kind == ApiRequestKind::Login
               ? HttpMethod::Post
               : HttpMethod::Get;
}

std::string request_body(const ApiRequest& request, Protocol protocol) {
    if (request.kind != ApiRequestKind::InvokeAction || !request.invocation || clear_invocation(request)) {
        return {};
    }
    return protocol == Protocol::S4t ? request.invocation->payload
                                     : serialize_action_invocation(*request.invocation);
}

std::string_view to_string(ApiRequestKind kind) {
    switch (kind) {
    case ApiRequestKind::ResolveMarker:
        return "resolve_marker";
    case ApiRequestKind::FetchDevice:
        return "fetch_device";
    case ApiRequestKind::Health:
        return "health";
    case ApiRequestKind::InvokeAction:
        return "invoke_action";
    case ApiRequestKind::Login:
        return "login";
    }
    return "unknown";
}

std::string_view to_string(FailureKind kind) {
    switch (kind) {
    case FailureKind::Unauthenticated:
        return "unauthenticated";
    case FailureKind::Forbidden:
        return "forbidden";
    case FailureKind::NotFound:
        return "not_found";
    case FailureKind::Timeout:
        return "timeout";
    case FailureKind::Transport:
        return "transport";
    case FailureKind::Redirect:
        return "redirect";
    case FailureKind::TooLarge:
        return "too_large";
    case FailureKind::Service:
        return "service";
    case FailureKind::InvalidResponse:
        return "invalid_response";
    case FailureKind::QueueFull:
        return "queue_full";
    }
    return "unknown";
}

ApiResult interpret_response(const ApiRequest& request, const HttpOutcome& outcome,
                             const ProtocolContext& context) {
    ApiResult r = base_result(request);
    if (!outcome) {
        r.outcome = transport_failure(outcome.error());
        return r;
    }
    r.http_status = outcome->status;
    const long success = request.kind == ApiRequestKind::Login ? 201 : 200;
    if (const ActionInvocation* clear = clear_invocation(request);
        clear && context.protocol == Protocol::S4t && outcome->status == 404) {
        r.outcome = nothing_to_withdraw(*clear);
        return r;
    }
    if (outcome->status != success) {
        r.outcome = http_failure(request, *outcome, context.protocol);
        return r;
    }

    auto invalid = [&](std::string detail) {
        ApiFailure f;
        f.kind = FailureKind::InvalidResponse;
        f.http_status = success;
        f.message = "Invalid service response";
        f.detail = std::move(detail);
        return f;
    };
    if (context.protocol == Protocol::S4t || request.kind == ApiRequestKind::Login) {
        interpret_s4t(r, request, *outcome, context, invalid);
        return r;
    }
    switch (request.kind) {
    case ApiRequestKind::Login:
        break; // Handled above.
    case ApiRequestKind::ResolveMarker: {
        auto binding = parse_marker_binding(outcome->body, request.marker);
        if (binding) {
            r.device_id = binding->device_id;
            r.outcome = std::move(*binding);
        } else {
            r.outcome = invalid(binding.error());
        }
        break;
    }
    case ApiRequestKind::FetchDevice: {
        auto device = parse_device(outcome->body, request.device_id);
        if (device) {
            r.outcome = std::move(*device);
        } else {
            r.outcome = invalid(device.error());
        }
        break;
    }
    case ApiRequestKind::Health: {
        auto health = parse_service_health(outcome->body);
        if (health) {
            r.outcome = std::move(*health);
        } else {
            r.outcome = invalid(health.error());
        }
        break;
    }
    case ApiRequestKind::InvokeAction: {
        if (!request.invocation) {
            r.outcome = invalid("action request without an invocation");
            break;
        }
        auto action = parse_action_result(outcome->body, *request.invocation);
        if (action) {
            r.outcome = std::move(*action);
        } else {
            r.outcome = invalid(action.error());
        }
        break;
    }
    }
    return r;
}

ApiResult local_failure(const ApiRequest& request, FailureKind kind, std::string message) {
    ApiResult r = base_result(request);
    ApiFailure f;
    f.kind = kind;
    f.transient = kind == FailureKind::QueueFull;
    f.detail = message;
    f.message = std::move(message);
    r.outcome = std::move(f);
    return r;
}

} // namespace btxr
