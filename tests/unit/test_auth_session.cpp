#include "network/auth_session.hpp"

#include <doctest/doctest.h>

#include <chrono>

using namespace btxr;
using namespace std::chrono_literals;

namespace {

constexpr TimePoint t0{100s};

ApiResult logged_in(const ApiRequest& request, std::int64_t lifetime_s = 3600) {
    ApiResult r;
    r.request_id = request.id;
    r.kind = ApiRequestKind::Login;
    r.http_status = 201;
    LoginResult l;
    l.user_name = "glasses";
    l.lifetime_s = lifetime_s;
    r.outcome = l;
    return r;
}

ApiResult login_failed(const ApiRequest& request, FailureKind kind) {
    ApiResult r;
    r.request_id = request.id;
    r.kind = ApiRequestKind::Login;
    ApiFailure f;
    f.kind = kind;
    r.outcome = f;
    return r;
}

ApiRequest required(const std::optional<ApiRequest>& r) {
    REQUIRE(r.has_value());
    return r.value_or(ApiRequest{});
}

} // namespace

TEST_CASE("without credentials there is no login") {
    AuthSession s(AuthSessionConfig{}, false);
    CHECK(s.state() == AuthState::Missing);
    CHECK_FALSE(s.due(t0).has_value());
}

TEST_CASE("the first login is due at once; one login at a time") {
    AuthSession s(AuthSessionConfig{}, true);
    CHECK(s.state() == AuthState::Authenticating);
    const ApiRequest login = required(s.due(t0));
    CHECK(login.kind == ApiRequestKind::Login);
    CHECK(login.id >= AuthSession::kFirstRequestId);
    CHECK_FALSE(s.due(t0 + 1s).has_value());

    CHECK(s.apply(logged_in(login), t0 + 1s));
    CHECK(s.state() == AuthState::Active);
    CHECK_FALSE(s.due(t0 + 2s).has_value());

    // Results of other kinds or ids are not this session's.
    ApiResult other = logged_in(login);
    other.request_id += 1;
    CHECK_FALSE(s.apply(other, t0 + 2s));
}

TEST_CASE("the token is renewed before it expires") {
    AuthSessionConfig c;
    c.relogin_margin = 60s;
    AuthSession s(c, true);
    s.apply(logged_in(required(s.due(t0)), 3600), t0);
    CHECK_FALSE(s.due(t0 + 3539s).has_value());
    const ApiRequest renew = required(s.due(t0 + 3540s));
    // The current token stays usable while the renewal is in flight.
    CHECK(s.state() == AuthState::Active);
    s.apply(logged_in(renew, 3600), t0 + 3541s);
    CHECK_FALSE(s.due(t0 + 3600s).has_value());
    CHECK(s.due(t0 + 3541s + 3540s).has_value());
}

TEST_CASE("a short-lived token is renewed at half its lifetime") {
    AuthSessionConfig c;
    c.relogin_margin = 60s;
    AuthSession s(c, true);
    s.apply(logged_in(required(s.due(t0)), 90), t0);
    CHECK_FALSE(s.due(t0 + 44s).has_value());
    CHECK(s.due(t0 + 45s).has_value());
}

TEST_CASE("wrong credentials reject the session") {
    AuthSession s(AuthSessionConfig{}, true);
    s.apply(login_failed(required(s.due(t0)), FailureKind::Unauthenticated), t0);
    CHECK(s.state() == AuthState::Rejected);
    CHECK_FALSE(s.due(t0 + 1h).has_value());
}

TEST_CASE("an unreachable Keystone is retried with backoff") {
    AuthSession s(AuthSessionConfig{}, true);
    s.apply(login_failed(required(s.due(t0)), FailureKind::Transport), t0);
    CHECK(s.state() == AuthState::Authenticating);
    CHECK_FALSE(s.due(t0 + 1s).has_value());
    s.apply(login_failed(required(s.due(t0 + 2s)), FailureKind::Timeout), t0 + 2s);
    CHECK_FALSE(s.due(t0 + 6s).has_value());
    s.apply(login_failed(required(s.due(t0 + 7s)), FailureKind::Service), t0 + 7s);
    s.apply(login_failed(required(s.due(t0 + 17s)), FailureKind::InvalidResponse), t0 + 17s);
    CHECK_FALSE(s.due(t0 + 46s).has_value());
    const ApiRequest again = required(s.due(t0 + 47s)); // Capped at 30 s.
    s.apply(logged_in(again), t0 + 48s);
    CHECK(s.state() == AuthState::Active);
}

TEST_CASE("a failed renewal keeps the token until it expires") {
    AuthSession s(AuthSessionConfig{}, true);
    s.apply(logged_in(required(s.due(t0)), 100), t0);
    s.apply(login_failed(required(s.due(t0 + 50s)), FailureKind::Transport), t0 + 50s);
    CHECK(s.state() == AuthState::Active);
    CHECK_FALSE(s.due(t0 + 51s).has_value());
    s.apply(login_failed(required(s.due(t0 + 52s)), FailureKind::Transport), t0 + 52s);
    // Expired: requests stop until a login succeeds.
    CHECK(s.due(t0 + 100s).has_value());
    CHECK(s.state() == AuthState::Authenticating);
}

TEST_CASE("a 401 from the Twin API triggers one new login") {
    AuthSessionConfig c;
    c.fresh_window = 10s;
    AuthSession s(c, true);
    s.apply(logged_in(required(s.due(t0))), t0);

    CHECK_FALSE(s.unauthenticated(t0 + 60s)); // Not a rejection: log in again.
    CHECK(s.state() == AuthState::Authenticating);
    const ApiRequest relogin = required(s.due(t0 + 60s));
    CHECK_FALSE(s.unauthenticated(t0 + 60s)); // Already logging in.
    s.apply(logged_in(relogin), t0 + 61s);
    CHECK(s.state() == AuthState::Active);

    // A 401 right after a fresh login: the new token is not accepted either.
    CHECK(s.unauthenticated(t0 + 65s));
    CHECK(s.state() == AuthState::Rejected);
}

TEST_CASE("a 401 is ignored without an active session") {
    AuthSession none(AuthSessionConfig{}, false);
    CHECK_FALSE(none.unauthenticated(t0));
    CHECK(none.state() == AuthState::Missing);
}
