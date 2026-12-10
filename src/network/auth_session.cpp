#include "network/auth_session.hpp"

#include <algorithm>

namespace btxr {

AuthSession::AuthSession(AuthSessionConfig config, bool credentials_present)
    : config_(config), state_(credentials_present ? AuthState::Authenticating : AuthState::Missing) {}

std::optional<ApiRequest> AuthSession::due(TimePoint now) {
    if (state_ == AuthState::Missing || state_ == AuthState::Rejected) {
        return std::nullopt;
    }
    if (state_ == AuthState::Active && expires_ && now >= *expires_) {
        state_ = AuthState::Authenticating;
    }
    if (pending_ != 0 || now < next_login_) {
        return std::nullopt;
    }
    pending_ = next_id_++;
    ApiRequest request;
    request.id = pending_;
    request.kind = ApiRequestKind::Login;
    return request;
}

void AuthSession::retry_later(TimePoint now) {
    next_login_ = now + config_.backoff[std::min(failures_, config_.backoff.size() - 1)];
    ++failures_;
}

bool AuthSession::apply(const ApiResult& result, TimePoint now) {
    if (result.kind != ApiRequestKind::Login || pending_ == 0 || result.request_id != pending_) {
        return false;
    }
    pending_ = 0;
    if (const auto* login = std::get_if<LoginResult>(&result.outcome)) {
        const Millis lifetime{login->lifetime_s * 1000};
        state_ = AuthState::Active;
        failures_ = 0;
        logged_in_at_ = now;
        expires_ = now + lifetime;
        next_login_ = *expires_ - std::min(config_.relogin_margin, lifetime / 2);
        return true;
    }
    const ApiFailure* failure = result.failure();
    if (failure && failure->kind == FailureKind::Unauthenticated) {
        // Keystone refused the credentials; retrying would not help (spec 12.2).
        state_ = AuthState::Rejected;
        expires_.reset();
        return true;
    }
    // Keystone unreachable or answering nonsense: the current token, if any,
    // stays usable until it expires.
    retry_later(now);
    return true;
}

bool AuthSession::unauthenticated(TimePoint now) {
    if (state_ != AuthState::Active) {
        return false;
    }
    if (now - logged_in_at_ < config_.fresh_window) {
        state_ = AuthState::Rejected;
        expires_.reset();
        return true;
    }
    state_ = AuthState::Authenticating;
    expires_.reset();
    if (pending_ == 0) {
        next_login_ = now;
    }
    return false;
}

} // namespace btxr
