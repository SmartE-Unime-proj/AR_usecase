#include "network/device_directory.hpp"

#include <doctest/doctest.h>

#include <vector>

using namespace btxr;
using namespace std::chrono_literals;

namespace {

MarkerId tag(int id) {
    return {"site", "tag36h11", id};
}

ApiResult bound(const ApiRequest& r, const std::string& device_id) {
    ApiResult out{r.id, r.kind, r.marker, device_id, 200, 1.0, MarkerBinding{r.marker, device_id, 1}};
    return out;
}

ApiResult loaded(const ApiRequest& r, std::int64_t version = 1, Severity severity = Severity::Normal) {
    Device d;
    d.device_id = r.device_id;
    d.version = version;
    d.name = "Device " + r.device_id;
    d.status = {"ok", severity, "OK"};
    return {r.id, r.kind, r.marker, r.device_id, 200, 1.0, d};
}

ApiResult failed(const ApiRequest& r, FailureKind kind, bool transient, std::string message = "Failure") {
    ApiFailure f;
    f.kind = kind;
    f.transient = transient;
    f.message = std::move(message);
    return {r.id, r.kind, r.marker, r.device_id, 0, 1.0, f};
}

// A directory whose login has already succeeded.
DeviceDirectory logged_in(DirectoryConfig config) {
    DeviceDirectory d{std::move(config), true};
    d.set_auth(AuthState::Active);
    return d;
}

struct Harness {
    DeviceDirectory dir = logged_in(DirectoryConfig{});
    TimePoint now{};

    std::vector<ApiRequest> want(int id, Millis dt = 10ms) {
        now += dt;
        dir.want(tag(id), now);
        return dir.take_requests();
    }

    // Resolves `id` to `device_id` and loads the device.
    void load(int id, const std::string& device_id) {
        auto r = want(id);
        REQUIRE(r.size() == 1);
        dir.apply(bound(r[0], device_id), now);
        auto f = dir.take_requests();
        REQUIRE(f.size() == 1);
        dir.apply(loaded(f[0]), now);
    }
};

} // namespace

TEST_CASE("without a token nothing is requested and markers are unavailable") {
    DeviceDirectory dir{DirectoryConfig{}, false};
    dir.want(tag(1), TimePoint{});
    CHECK(dir.auth() == AuthState::Missing);
    CHECK(dir.take_requests().empty());
    CHECK_FALSE(dir.refresh(tag(1), TimePoint{}));
    auto v = dir.view(tag(1));
    CHECK(v.state == DeviceViewState::Unavailable);
    CHECK(v.reason == "Not authenticated");
}

TEST_CASE("a confirmed marker is resolved, then its device is fetched") {
    Harness h;
    auto r = h.want(1);
    REQUIRE(r.size() == 1);
    CHECK(r[0].kind == ApiRequestKind::ResolveMarker);
    CHECK(r[0].marker == tag(1));
    CHECK(h.dir.view(tag(1)).state == DeviceViewState::Loading);

    // Wanting it again while pending does not duplicate the request.
    CHECK(h.want(1).empty());

    h.dir.apply(bound(r[0], "dev-a"), h.now);
    auto f = h.dir.take_requests();
    REQUIRE(f.size() == 1);
    CHECK(f[0].kind == ApiRequestKind::FetchDevice);
    CHECK(f[0].device_id == "dev-a");
    CHECK(f[0].id != r[0].id);
    auto loading = h.dir.view(tag(1));
    CHECK(loading.state == DeviceViewState::Loading);
    CHECK(loading.device_id == "dev-a");

    h.dir.apply(loaded(f[0]), h.now);
    auto v = h.dir.view(tag(1));
    CHECK(v.state == DeviceViewState::Live);
    REQUIRE(v.device);
    CHECK(v.device->name == "Device dev-a");
    CHECK_FALSE(v.refreshing);

    // Cached for the process lifetime: no periodic refresh.
    CHECK(h.want(1, 1h).empty());
}

TEST_CASE("markers bound to the same device share one lookup") {
    Harness h;
    h.load(1, "shared");
    auto r = h.want(2);
    REQUIRE(r.size() == 1);
    h.dir.apply(bound(r[0], "shared"), h.now);
    CHECK(h.dir.take_requests().empty());
    CHECK(h.dir.view(tag(2)).state == DeviceViewState::Live);
    CHECK(h.dir.view(tag(2)).device == h.dir.view(tag(1)).device);
    CHECK(h.dir.device_count() == 1);
}

TEST_CASE("two markers resolving concurrently to one device issue one fetch") {
    Harness h;
    h.now += 10ms;
    h.dir.want(tag(1), h.now);
    h.dir.want(tag(2), h.now);
    auto r = h.dir.take_requests();
    REQUIRE(r.size() == 2);
    h.dir.apply(bound(r[0], "shared"), h.now);
    h.dir.apply(bound(r[1], "shared"), h.now);
    auto f = h.dir.take_requests();
    REQUIRE(f.size() == 1);
    h.dir.apply(loaded(f[0]), h.now);
    CHECK(h.dir.view(tag(1)).state == DeviceViewState::Live);
    CHECK(h.dir.view(tag(2)).state == DeviceViewState::Live);
}

TEST_CASE("a failed resolution is unavailable with the server's reason") {
    Harness h;
    auto r = h.want(1);
    h.dir.apply(failed(r[0], FailureKind::NotFound, false, "Tag 1 is not registered"), h.now);
    auto v = h.dir.view(tag(1));
    CHECK(v.state == DeviceViewState::Unavailable);
    CHECK(v.reason == "Tag 1 is not registered");
    // Non-transient failures are retried only by an explicit refresh.
    CHECK(h.want(1, 1min).empty());
    CHECK(h.dir.refresh(tag(1), h.now));
    auto again = h.dir.take_requests();
    REQUIRE(again.size() == 1);
    CHECK(again[0].kind == ApiRequestKind::ResolveMarker);
    CHECK(h.dir.view(tag(1)).state == DeviceViewState::Loading);
}

TEST_CASE("transient failures are retried after the retry interval") {
    Harness h;
    auto r = h.want(1);
    h.dir.apply(failed(r[0], FailureKind::Timeout, true, "Service timed out"), h.now);
    CHECK(h.dir.view(tag(1)).state == DeviceViewState::Unavailable);
    CHECK(h.want(1, 5s).empty());
    auto retry = h.want(1, 5s);
    REQUIRE(retry.size() == 1);
    CHECK(retry[0].kind == ApiRequestKind::ResolveMarker);
}

TEST_CASE("a failed device fetch is unavailable and retried when transient") {
    Harness h;
    auto r = h.want(1);
    h.dir.apply(bound(r[0], "dev-a"), h.now);
    auto f = h.dir.take_requests();
    h.dir.apply(failed(f[0], FailureKind::Service, true, "Service error (HTTP 503)"), h.now);
    auto v = h.dir.view(tag(1));
    CHECK(v.state == DeviceViewState::Unavailable);
    CHECK(v.reason == "Service error (HTTP 503)");
    CHECK(v.device_id == "dev-a");
    auto retry = h.want(1, 11s);
    REQUIRE(retry.size() == 1);
    CHECK(retry[0].kind == ApiRequestKind::FetchDevice);
}

TEST_CASE("refresh keeps the previous data visible and replaces it on success") {
    Harness h;
    h.load(1, "dev-a");
    CHECK(h.dir.refresh(tag(1), h.now));
    auto r = h.dir.take_requests();
    REQUIRE(r.size() == 1);
    CHECK(r[0].kind == ApiRequestKind::FetchDevice);
    auto v = h.dir.view(tag(1));
    CHECK(v.state == DeviceViewState::Live);
    CHECK(v.refreshing);

    // A second refresh while pending does not queue another request.
    CHECK(h.dir.refresh(tag(1), h.now));
    CHECK(h.dir.take_requests().empty());

    h.dir.apply(loaded(r[0], 2, Severity::Critical), h.now);
    v = h.dir.view(tag(1));
    CHECK_FALSE(v.refreshing);
    CHECK(v.device->version == 2);
    CHECK(v.device->status.severity == Severity::Critical);
}

TEST_CASE("a failed refresh keeps the previous data") {
    Harness h;
    h.load(1, "dev-a");
    h.dir.refresh(tag(1), h.now);
    auto r = h.dir.take_requests();
    auto u = h.dir.apply(failed(r[0], FailureKind::Timeout, true), h.now);
    CHECK(u.refresh_failed);
    auto v = h.dir.view(tag(1));
    CHECK(v.state == DeviceViewState::Live);
    CHECK(v.device->version == 1);
    CHECK_FALSE(v.refreshing);
    // Valid data is not retried automatically.
    CHECK(h.want(1, 1min).empty());
}

TEST_CASE("an invalid refresh response is rejected atomically") {
    Harness h;
    h.load(1, "dev-a");
    h.dir.refresh(tag(1), h.now);
    auto r = h.dir.take_requests();
    h.dir.apply(failed(r[0], FailureKind::InvalidResponse, false), h.now);
    CHECK(h.dir.view(tag(1)).device->version == 1);
}

TEST_CASE("a rejected session hides all device data and stops further requests") {
    Harness h;
    h.load(1, "dev-a");
    auto r = h.want(2);
    REQUIRE(r.size() == 1);
    h.dir.set_auth(AuthState::Rejected); // The AuthSession decided (D-107).
    CHECK(h.dir.apply(failed(r[0], FailureKind::Unauthenticated, false), h.now).stale);
    for (int id : {1, 2}) {
        auto v = h.dir.view(tag(id));
        CHECK(v.state == DeviceViewState::Unavailable);
        CHECK(v.device == nullptr);
        CHECK(v.reason == "Authentication rejected");
    }
    CHECK(h.dir.device_count() == 0);
    CHECK(h.want(3).empty());
    CHECK_FALSE(h.dir.refresh(tag(1), h.now));
}

TEST_CASE("results that do not match a pending request are ignored") {
    Harness h;
    auto r = h.want(1);
    ApiRequest bogus = r[0];
    bogus.id += 100;
    CHECK(h.dir.apply(bound(bogus, "dev-x"), h.now).stale);
    CHECK(h.dir.view(tag(1)).state == DeviceViewState::Loading);

    h.dir.apply(bound(r[0], "dev-a"), h.now);
    CHECK(h.dir.apply(bound(r[0], "dev-b"), h.now).stale); // Duplicate delivery.
    CHECK(h.dir.view(tag(1)).device_id == "dev-a");
}

TEST_CASE("results after authentication was rejected are ignored") {
    Harness h;
    h.now += 10ms;
    h.dir.want(tag(1), h.now);
    h.dir.want(tag(2), h.now);
    auto r = h.dir.take_requests();
    h.dir.set_auth(AuthState::Rejected); // After a 401 the AuthSession gave up (D-107).
    CHECK(h.dir.apply(failed(r[0], FailureKind::Unauthenticated, false), h.now).stale);
    CHECK(h.dir.apply(bound(r[1], "dev-b"), h.now).stale);
    CHECK(h.dir.take_requests().empty());
    CHECK(h.dir.view(tag(2)).state == DeviceViewState::Unavailable);
}

TEST_CASE("a full worker queue counts as a transient failure") {
    Harness h;
    auto r = h.want(1);
    h.dir.apply(local_failure(r[0], FailureKind::QueueFull, "Request queue full"), h.now);
    CHECK(h.dir.view(tag(1)).state == DeviceViewState::Unavailable);
    CHECK(h.want(1, 11s).size() == 1);
}

TEST_CASE("caches are bounded; least recently used idle entries are evicted") {
    DirectoryConfig config;
    config.max_entries = 2;
    DeviceDirectory dir = logged_in(config);
    TimePoint now{};
    auto load = [&](int id) {
        now += 1s;
        dir.want(tag(id), now);
        auto r = dir.take_requests();
        REQUIRE(r.size() == 1);
        dir.apply(bound(r[0], "dev-" + std::to_string(id)), now);
        auto f = dir.take_requests();
        REQUIRE(f.size() == 1);
        dir.apply(loaded(f[0]), now);
    };
    load(1);
    load(2);
    now += 1s;
    dir.want(tag(1), now); // Touch 1, so 2 is the least recently used.
    CHECK(dir.take_requests().empty());
    load(3);
    CHECK(dir.binding_count() == 2);
    CHECK(dir.device_count() == 2);
    CHECK(dir.view(tag(1)).state == DeviceViewState::Live);
    CHECK(dir.view(tag(3)).state == DeviceViewState::Live);
    CHECK(dir.view(tag(2)).state == DeviceViewState::Loading); // Forgotten; would be requested again.
}

// ---- Re-authentication (D-107) -----------------------------------------------

TEST_CASE("the directory waits for a login") {
    DeviceDirectory dir{DirectoryConfig{}, true};
    CHECK(dir.auth() == AuthState::Authenticating);
    dir.want(tag(1), TimePoint{});
    CHECK(dir.take_requests().empty());
    CHECK(dir.view(tag(1)).state == DeviceViewState::Loading);
    CHECK_FALSE(dir.refresh(tag(1), TimePoint{}));

    dir.set_auth(AuthState::Active);
    dir.want(tag(1), TimePoint{1s});
    CHECK(dir.take_requests().size() == 1);

    DeviceDirectory none{DirectoryConfig{}, false};
    CHECK(none.auth() == AuthState::Missing);
}

TEST_CASE("a 401 keeps data and requests again after the login") {
    Harness h;
    h.dir = DeviceDirectory{DirectoryConfig{}, true};
    h.dir.set_auth(AuthState::Active);
    h.load(1, "dev-a");

    // An unresolved marker and a refresh are both answered with 401.
    auto r = h.want(2);
    REQUIRE(r.size() == 1);
    REQUIRE(h.dir.refresh(tag(1), h.now));
    auto refresh = h.dir.take_requests();
    REQUIRE(refresh.size() == 1);
    auto u = h.dir.apply(failed(r[0], FailureKind::Unauthenticated, false), h.now);
    CHECK(u.auth_lost);
    CHECK(h.dir.auth() == AuthState::Authenticating);
    // A result that was already in flight still applies.
    CHECK_FALSE(h.dir.apply(failed(refresh[0], FailureKind::Unauthenticated, false), h.now).stale);

    // Cached data stays visible; nothing is requested until the login succeeds.
    auto v = h.dir.view(tag(1));
    CHECK(v.state == DeviceViewState::Live);
    CHECK_FALSE(v.refreshing);
    CHECK(h.dir.view(tag(2)).state == DeviceViewState::Loading);
    CHECK(h.want(2).empty());

    h.dir.set_auth(AuthState::Active);
    auto again = h.want(2);
    REQUIRE(again.size() == 1);
    CHECK(again[0].kind == ApiRequestKind::ResolveMarker);
}

TEST_CASE("with re-authentication a 401 for an uncached device fetches it again") {
    Harness h;
    h.dir = DeviceDirectory{DirectoryConfig{}, true};
    h.dir.set_auth(AuthState::Active);
    auto r = h.want(1);
    h.dir.apply(bound(r[0], "dev-a"), h.now);
    auto f = h.dir.take_requests();
    REQUIRE(f.size() == 1);
    h.dir.apply(failed(f[0], FailureKind::Unauthenticated, false), h.now);
    CHECK(h.dir.view(tag(1)).state == DeviceViewState::Loading);
    h.dir.set_auth(AuthState::Active);
    auto again = h.want(1);
    REQUIRE(again.size() == 1);
    CHECK(again[0].kind == ApiRequestKind::FetchDevice);
}

TEST_CASE("a rejected login hides all data") {
    Harness h;
    h.dir = DeviceDirectory{DirectoryConfig{}, true};
    h.dir.set_auth(AuthState::Active);
    h.load(1, "dev-a");
    h.dir.set_auth(AuthState::Rejected);
    CHECK(h.dir.device_count() == 0);
    CHECK(h.dir.view(tag(1)).reason == "Authentication rejected");
    CHECK(h.want(1).empty());
}

namespace {

DirectoryConfig s4t_config(bool lookup = false, Millis poll = 2000ms) {
    DirectoryConfig c;
    c.static_bindings[tag(1)] = "twin-a";
    c.static_bindings[tag(3)] = "twin-a";
    c.lookup_unmapped = lookup;
    c.poll_interval = poll;
    return c;
}

ApiResult converging(const ApiRequest& r, bool pending) {
    ApiResult out = loaded(r);
    std::get<Device>(out.outcome).converging = pending;
    return out;
}

} // namespace

TEST_CASE("a configured marker is bound without a lookup") {
    Harness h;
    h.dir = logged_in(s4t_config());
    auto r = h.want(1);
    REQUIRE(r.size() == 1);
    CHECK(r[0].kind == ApiRequestKind::FetchDevice);
    CHECK(r[0].device_id == "twin-a");
    CHECK(h.dir.view(tag(1)).device_id == "twin-a");

    // A second marker for the same twin shares the fetch.
    CHECK(h.want(3).empty());
    h.dir.apply(loaded(r[0]), h.now);
    CHECK(h.dir.view(tag(3)).state == DeviceViewState::Live);

    // Refresh fetches the twin again; there is nothing to resolve.
    REQUIRE(h.dir.refresh(tag(1), h.now));
    auto again = h.dir.take_requests();
    REQUIRE(again.size() == 1);
    CHECK(again[0].kind == ApiRequestKind::FetchDevice);
}

TEST_CASE("an unmapped marker without the lookup is not registered") {
    Harness h;
    h.dir = logged_in(s4t_config(false));
    CHECK(h.want(2).empty());
    auto v = h.dir.view(tag(2));
    CHECK(v.state == DeviceViewState::Unavailable);
    CHECK(v.reason == "Marker not registered");
    // Never retried, and refresh has nothing to request.
    CHECK(h.want(2, 60s).empty());
    CHECK_FALSE(h.dir.refresh(tag(2), h.now));
    CHECK(h.dir.take_requests().empty());
}

TEST_CASE("an unmapped marker with the lookup is resolved") {
    Harness h;
    h.dir = logged_in(s4t_config(true));
    auto r = h.want(2);
    REQUIRE(r.size() == 1);
    CHECK(r[0].kind == ApiRequestKind::ResolveMarker);
    // Mapped markers still skip it.
    auto m = h.want(1);
    REQUIRE(m.size() == 1);
    CHECK(m[0].kind == ApiRequestKind::FetchDevice);
}

TEST_CASE("a converging twin is polled while selected") {
    Harness h;
    h.dir = logged_in(s4t_config());
    auto r = h.want(1);
    REQUIRE(r.size() == 1);
    h.dir.apply(converging(r[0], true), h.now);

    // Not before the interval has passed since the last fetch.
    CHECK_FALSE(h.dir.poll(tag(1), h.now + 1999ms));
    CHECK(h.dir.take_requests().empty());
    h.now += 2s;
    REQUIRE(h.dir.poll(tag(1), h.now));
    auto p = h.dir.take_requests();
    REQUIRE(p.size() == 1);
    CHECK(p[0].kind == ApiRequestKind::FetchDevice);
    // At most one poll in flight.
    CHECK_FALSE(h.dir.poll(tag(1), h.now + 10s));
    CHECK(h.dir.view(tag(1)).refreshing);

    // The answer starts a new interval; a converged twin is not polled.
    h.dir.apply(converging(p[0], false), h.now + 100ms);
    CHECK_FALSE(h.dir.poll(tag(1), h.now + 10s));
    CHECK(h.dir.take_requests().empty());
}

TEST_CASE("polling stops on failures, while logging in, and when disabled") {
    Harness h;
    h.dir = logged_in(s4t_config());
    auto r = h.want(1);
    h.dir.apply(converging(r[0], true), h.now);
    h.now += 2s;
    REQUIRE(h.dir.poll(tag(1), h.now));
    auto p = h.dir.take_requests();
    // A failed poll keeps the data and waits a full interval before the next one.
    h.dir.apply(failed(p[0], FailureKind::Timeout, true), h.now + 500ms);
    CHECK(h.dir.view(tag(1)).state == DeviceViewState::Live);
    CHECK_FALSE(h.dir.poll(tag(1), h.now + 2s));
    CHECK(h.dir.poll(tag(1), h.now + 2500ms));
    h.dir.take_requests();

    // Unknown or unbound markers are never polled.
    CHECK_FALSE(h.dir.poll(tag(2), h.now + 1h));
    CHECK_FALSE(h.dir.poll(tag(9), h.now + 1h));

    DeviceDirectory relogin = logged_in(s4t_config());
    relogin.want(tag(1), h.now);
    auto lr = relogin.take_requests();
    REQUIRE(lr.size() == 1);
    relogin.apply(converging(lr[0], true), h.now);
    relogin.set_auth(AuthState::Authenticating);
    CHECK_FALSE(relogin.poll(tag(1), h.now + 1h));

    Harness off;
    off.dir = logged_in(s4t_config(false, 0ms));
    auto o = off.want(1);
    off.dir.apply(converging(o[0], true), off.now);
    CHECK_FALSE(off.dir.poll(tag(1), off.now + 1h));
}
