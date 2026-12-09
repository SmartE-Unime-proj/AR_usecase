#include "network/health_monitor.hpp"

namespace btxr {

std::string_view to_string(ServerState state) {
    switch (state) {
    case ServerState::Unknown:
        return "unknown";
    case ServerState::Reachable:
        return "reachable";
    case ServerState::Unreachable:
        return "unreachable";
    case ServerState::NoToken:
        return "no_token";
    case ServerState::Rejected:
        return "rejected";
    }
    return "unknown";
}

std::optional<ApiRequest> HealthMonitor::due(TimePoint now, AuthState auth) {
    if (config_.requires_auth && auth != AuthState::Active) {
        return std::nullopt;
    }
    if (pending_ != 0 && now - sent_at_ < config_.interval * kStaleIntervals) {
        return std::nullopt;
    }
    if (started_ && now < next_probe_) {
        return std::nullopt;
    }
    started_ = true;
    pending_ = next_id_++;
    sent_at_ = now;
    next_probe_ = now + config_.interval;
    ApiRequest request;
    request.id = pending_;
    request.kind = ApiRequestKind::Health;
    return request;
}

void HealthMonitor::apply(const ApiResult& result, TimePoint now) {
    if (result.kind != ApiRequestKind::Health || result.request_id != pending_ || pending_ == 0) {
        return;
    }
    pending_ = 0;
    // The next probe is scheduled from the answer, so a slow service is not
    // probed back to back.
    next_probe_ = now + config_.interval;
    const ApiFailure* failure = result.failure();
    if (!failure) {
        last_ = Outcome::Success;
        last_success_ = now;
        return;
    }
    // A full queue says nothing about the service, and a 401 is reported
    // through the directory's AuthState.
    if (failure->kind == FailureKind::QueueFull || failure->kind == FailureKind::Unauthenticated) {
        return;
    }
    last_ = Outcome::Failure;
}

ServerState HealthMonitor::state(TimePoint now, AuthState auth) const {
    switch (auth) {
    case AuthState::Missing:
        return ServerState::NoToken;
    case AuthState::Rejected:
        return ServerState::Rejected;
    case AuthState::Authenticating:
    case AuthState::Active:
        break;
    }
    switch (last_) {
    case Outcome::None:
        return ServerState::Unknown;
    case Outcome::Failure:
        return ServerState::Unreachable;
    case Outcome::Success:
        break;
    }
    return now - last_success_ <= config_.interval * kStaleIntervals ? ServerState::Reachable
                                                                     : ServerState::Unknown;
}

} // namespace btxr
