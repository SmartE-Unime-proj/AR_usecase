#include "network/health_monitor.hpp"

#include <doctest/doctest.h>

#include <chrono>

using namespace btxr;
using namespace std::chrono_literals;

namespace {

constexpr TimePoint t0{100s};

ApiResult ok(const ApiRequest& request) {
    ApiResult r;
    r.request_id = request.id;
    r.kind = ApiRequestKind::Health;
    r.http_status = 200;
    r.outcome = ServiceHealth{"ok"};
    return r;
}

ApiResult failed(const ApiRequest& request, FailureKind kind) {
    ApiResult r;
    r.request_id = request.id;
    r.kind = ApiRequestKind::Health;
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

TEST_CASE("the first probe is due immediately and then once per interval") {
    HealthMonitor h(HealthConfig{10000ms});
    const ApiRequest first = required(h.due(t0, AuthState::Active));
    CHECK(first.kind == ApiRequestKind::Health);
    CHECK(request_path(first, Protocol::Btxr) == "/health");
    CHECK(first.id >= HealthMonitor::kFirstRequestId);

    // Only one probe in flight.
    CHECK_FALSE(h.due(t0 + 20s, AuthState::Active));
    h.apply(ok(first), t0 + 1s);
    CHECK_FALSE(h.due(t0 + 10s, AuthState::Active));
    const ApiRequest second = required(h.due(t0 + 11s, AuthState::Active));
    CHECK(second.id != first.id);
}

TEST_CASE("server state follows the probe outcome") {
    HealthMonitor h(HealthConfig{10000ms});
    CHECK(h.state(t0, AuthState::Active) == ServerState::Unknown);

    const ApiRequest p1 = required(h.due(t0, AuthState::Active));
    h.apply(ok(p1), t0);
    CHECK(h.state(t0, AuthState::Active) == ServerState::Reachable);

    const ApiRequest p2 = required(h.due(t0 + 10s, AuthState::Active));
    h.apply(failed(p2, FailureKind::Transport), t0 + 10s);
    CHECK(h.state(t0 + 10s, AuthState::Active) == ServerState::Unreachable);

    const ApiRequest p3 = required(h.due(t0 + 20s, AuthState::Active));
    h.apply(failed(p3, FailureKind::Service), t0 + 20s);
    CHECK(h.state(t0 + 20s, AuthState::Active) == ServerState::Unreachable);

    const ApiRequest p4 = required(h.due(t0 + 30s, AuthState::Active));
    h.apply(ok(p4), t0 + 30s);
    CHECK(h.state(t0 + 30s, AuthState::Active) == ServerState::Reachable);
}

TEST_CASE("a reachable state goes stale without fresh confirmation") {
    HealthMonitor h(HealthConfig{10000ms});
    const ApiRequest p = required(h.due(t0, AuthState::Active));
    h.apply(ok(p), t0);
    CHECK(h.state(t0 + 29s, AuthState::Active) == ServerState::Reachable);
    CHECK(h.state(t0 + 31s, AuthState::Active) == ServerState::Unknown);
}

TEST_CASE("a probe without a result does not block probing forever") {
    HealthMonitor h(HealthConfig{10000ms});
    required(h.due(t0, AuthState::Active));
    CHECK_FALSE(h.due(t0 + 29s, AuthState::Active));
    CHECK(h.due(t0 + 31s, AuthState::Active));
}

TEST_CASE("no probes without a token or after a rejection") {
    HealthMonitor h(HealthConfig{10000ms});
    CHECK_FALSE(h.due(t0, AuthState::Missing));
    CHECK(h.state(t0, AuthState::Missing) == ServerState::NoToken);
    CHECK_FALSE(h.due(t0, AuthState::Rejected));
    CHECK(h.state(t0, AuthState::Rejected) == ServerState::Rejected);
}

TEST_CASE("results that do not match the pending probe are ignored") {
    HealthMonitor h(HealthConfig{10000ms});
    const ApiRequest p = required(h.due(t0, AuthState::Active));
    ApiRequest other = p;
    other.id = p.id + 100;
    h.apply(ok(other), t0);
    CHECK(h.state(t0, AuthState::Active) == ServerState::Unknown);
    h.apply(ok(p), t0);
    CHECK(h.state(t0, AuthState::Active) == ServerState::Reachable);
}

TEST_CASE("a full queue or a 401 clears the probe without changing the state") {
    HealthMonitor h(HealthConfig{10000ms});
    const ApiRequest p1 = required(h.due(t0, AuthState::Active));
    h.apply(ok(p1), t0);
    const ApiRequest p2 = required(h.due(t0 + 10s, AuthState::Active));
    h.apply(failed(p2, FailureKind::QueueFull), t0 + 10s);
    CHECK(h.state(t0 + 10s, AuthState::Active) == ServerState::Reachable);
    // The directory owns the rejection; the monitor only reports it.
    const ApiRequest p3 = required(h.due(t0 + 20s, AuthState::Active));
    h.apply(failed(p3, FailureKind::Unauthenticated), t0 + 20s);
    CHECK(h.state(t0 + 20s, AuthState::Rejected) == ServerState::Rejected);
}

TEST_CASE("an unauthenticated health endpoint is probed while logging in (S4T)") {
    HealthMonitor h(HealthConfig{10000ms, false});
    const ApiRequest p = required(h.due(t0, AuthState::Authenticating));
    h.apply(ok(p), t0);
    CHECK(h.state(t0, AuthState::Authenticating) == ServerState::Reachable);
    // Without credentials the dot still says so, but the service is probed.
    CHECK(h.due(t0 + 10s, AuthState::Missing).has_value());
    CHECK(h.state(t0 + 10s, AuthState::Missing) == ServerState::NoToken);

    // With an authenticated endpoint nothing is sent while logging in.
    HealthMonitor authed(HealthConfig{10000ms});
    CHECK_FALSE(authed.due(t0, AuthState::Authenticating).has_value());
}
