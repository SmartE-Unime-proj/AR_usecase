#include "network/api_protocol.hpp"

#include "network/api_schema.hpp"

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
    }
    return "Not found";
}

ApiFailure http_failure(const ApiRequest& request, const HttpResponse& response) {
    ApiFailure f;
    f.http_status = response.status;
    const long s = response.status;
    if (s >= 300 && s < 400) {
        f.kind = FailureKind::Redirect;
        f.message = "Redirect rejected";
    } else if (s == 401) {
        f.kind = FailureKind::Unauthenticated;
        f.message = "Authentication rejected";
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

} // namespace

std::string ApiRequest::path() const {
    switch (kind) {
    case ApiRequestKind::ResolveMarker:
        return marker_path(marker);
    case ApiRequestKind::FetchDevice:
        return device_path(device_id);
    case ApiRequestKind::Health:
        return health_path();
    case ApiRequestKind::InvokeAction:
        return action_invocations_path();
    }
    return {};
}

HttpMethod ApiRequest::method() const {
    return kind == ApiRequestKind::InvokeAction ? HttpMethod::Post : HttpMethod::Get;
}

std::string ApiRequest::body() const {
    return invocation && kind == ApiRequestKind::InvokeAction ? serialize_action_invocation(*invocation)
                                                              : std::string();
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

ApiResult interpret_response(const ApiRequest& request, const HttpOutcome& outcome) {
    ApiResult r = base_result(request);
    if (!outcome) {
        r.outcome = transport_failure(outcome.error());
        return r;
    }
    r.http_status = outcome->status;
    if (outcome->status != 200) {
        r.outcome = http_failure(request, *outcome);
        return r;
    }

    auto invalid = [&](std::string detail) {
        ApiFailure f;
        f.kind = FailureKind::InvalidResponse;
        f.http_status = 200;
        f.message = "Invalid service response";
        f.detail = std::move(detail);
        return f;
    };
    switch (request.kind) {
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
