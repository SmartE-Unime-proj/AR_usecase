#include "actions/action_invoker.hpp"

#include <doctest/doctest.h>

#include <chrono>

using namespace btxr;
using namespace std::chrono_literals;

namespace {

constexpr TimePoint t0{100s};

MarkerId marker(int tag = 125) {
    return {"building-a", "tag36h11", tag};
}

Device device(std::string id = "device-91", std::int64_t version = 42) {
    Device d;
    d.device_id = std::move(id);
    d.version = version;
    d.name = "Laser Cutter";
    DeviceAction start{"act-1", "test.start", "Start test", ActionKind::Command,
                       true,    std::nullopt, version,      {}};
    DeviceAction ack{"act-2", "alarm.ack",  "Acknowledge", ActionKind::Acknowledge,
                     true,    std::nullopt, version,       {}};
    DeviceAction off{"act-3", "power.off", "Power off", ActionKind::Command, false, "Running", version, {}};
    DeviceAction silent{"act-4", "x.y", "Silent", ActionKind::Command, false, std::nullopt, version, {}};
    d.actions = {start, ack, off, silent};
    return d;
}

// REQUIRE stops the test case; value_or keeps the access checked.
ActionInvocation invocation_of(const ApiRequest& r) {
    REQUIRE(r.invocation.has_value());
    return r.invocation.value_or(ActionInvocation{});
}

ApiRequest only_request(ActionInvoker& invoker) {
    auto requests = invoker.take_requests();
    REQUIRE(requests.size() == 1);
    return requests.front();
}

ApiResult success(const ApiRequest& request, ActionResultKind kind = ActionResultKind::Accepted,
                  std::optional<std::string> name = "Laser Cutter (srv)") {
    ApiResult r;
    r.request_id = request.id;
    r.kind = ApiRequestKind::InvokeAction;
    r.marker = request.marker;
    r.device_id = request.device_id;
    r.http_status = 200;
    r.outcome = ActionResult{invocation_of(request).client_request_id,
                             request.device_id,
                             std::move(name),
                             invocation_of(request).action_id,
                             kind,
                             43,
                             "starting",
                             "Starting"};
    return r;
}

ApiResult failure(const ApiRequest& request, FailureKind kind, long status = 0,
                  std::string message = "Boom") {
    ApiResult r;
    r.request_id = request.id;
    r.kind = ApiRequestKind::InvokeAction;
    r.marker = request.marker;
    r.device_id = request.device_id;
    r.http_status = status;
    ApiFailure f;
    f.kind = kind;
    f.http_status = status;
    f.message = std::move(message);
    r.outcome = f;
    return r;
}

ActionCompletion completed(const std::optional<ActionCompletion>& c) {
    REQUIRE(c.has_value());
    return c.value_or(ActionCompletion{});
}

InvocationView viewed(const std::optional<InvocationView>& v) {
    REQUIRE(v.has_value());
    return v.value_or(InvocationView{});
}

} // namespace

TEST_CASE("activation builds a version-bound POST with the given request id") {
    ActionInvoker invoker;
    const auto a = invoker.activate(marker(), device(), 0, "uuid-1", t0);
    CHECK(a.result == ActivateResult::Sent);
    const ApiRequest r = only_request(invoker);
    CHECK(r.kind == ApiRequestKind::InvokeAction);
    CHECK(r.id >= ActionInvoker::kFirstRequestId);
    CHECK(r.device_id == "device-91");
    CHECK(r.marker == marker());
    CHECK(invocation_of(r).action_instance_id == "act-1");
    CHECK(invocation_of(r).action_id == "test.start");
    CHECK(invocation_of(r).action_label == "Start test");
    CHECK(invocation_of(r).expected_device_version == 42);
    CHECK(invocation_of(r).client_request_id == "uuid-1");
    CHECK(invocation_of(r).marker == marker());

    const auto v = viewed(invoker.view("device-91", t0));
    CHECK(v.state == InvocationState::Pending);
    CHECK(v.action_instance_id == "act-1");
    CHECK(v.text() == "Sending...");
    CHECK(invoker.pending("device-91"));
}

TEST_CASE("the expected version comes from the action, not the device") {
    Device d = device();
    d.actions[1].expected_device_version = 40;
    ActionInvoker invoker;
    invoker.activate(marker(), d, 1, "uuid-1", t0);
    CHECK(invocation_of(only_request(invoker)).expected_device_version == 40);
}

TEST_CASE("disabled actions send nothing and report their reason") {
    ActionInvoker invoker;
    auto a = invoker.activate(marker(), device(), 2, "uuid-1", t0);
    CHECK(a.result == ActivateResult::Disabled);
    CHECK(a.reason == "Running");
    a = invoker.activate(marker(), device(), 3, "uuid-2", t0);
    CHECK(a.result == ActivateResult::Disabled);
    CHECK(a.reason == "Action disabled");
    a = invoker.activate(marker(), device(), 9, "uuid-3", t0);
    CHECK(a.result == ActivateResult::Disabled);
    CHECK(invoker.take_requests().empty());
    CHECK_FALSE(invoker.view("device-91", t0));
}

TEST_CASE("one pending invocation per device") {
    ActionInvoker invoker;
    invoker.activate(marker(), device(), 0, "uuid-1", t0);
    CHECK(invoker.activate(marker(), device(), 1, "uuid-2", t0).result == ActivateResult::Busy);
    CHECK(invoker.activate(marker(7), device("printer"), 0, "uuid-3", t0).result == ActivateResult::Sent);
    CHECK(invoker.take_requests().size() == 2);
}

TEST_CASE("a success completes the invocation") {
    ActionInvoker invoker;
    invoker.activate(marker(), device(), 0, "uuid-1", t0);
    const ApiRequest r = only_request(invoker);
    const auto c = completed(invoker.apply(success(r), t0 + 1s));
    CHECK(c.state == InvocationState::Succeeded);
    CHECK(c.device_id == "device-91");
    CHECK(c.device_name == "Laser Cutter (srv)");
    CHECK(c.marker == marker());
    CHECK(c.invocation.client_request_id == "uuid-1");
    CHECK(c.device_version == 43);
    CHECK(c.text() == "Accepted: Starting");
    CHECK_FALSE(invoker.pending("device-91"));

    const auto v = viewed(invoker.view("device-91", t0 + 1s));
    CHECK(v.state == InvocationState::Succeeded);
    CHECK(v.text() == "Accepted: Starting");
}

TEST_CASE("the device name falls back to the cached device, then to its id") {
    ActionInvoker invoker;
    invoker.activate(marker(), device(), 0, "uuid-1", t0);
    auto r = only_request(invoker);
    auto c = completed(invoker.apply(success(r, ActionResultKind::Completed, std::nullopt), t0));
    CHECK(c.device_name == "Laser Cutter");
    CHECK(c.text() == "Done: Starting");

    Device unnamed = device();
    unnamed.name.reset();
    invoker.activate(marker(), unnamed, 0, "uuid-2", t0);
    r = only_request(invoker);
    c = completed(invoker.apply(success(r, ActionResultKind::Completed, std::nullopt), t0));
    CHECK(c.device_name == "device-91");
}

TEST_CASE("server rejections and local failures are failures") {
    for (auto [kind, status] :
         {std::pair{FailureKind::Service, 409L}, std::pair{FailureKind::Service, 422L},
          std::pair{FailureKind::Service, 500L}, std::pair{FailureKind::Forbidden, 403L},
          std::pair{FailureKind::NotFound, 404L}, std::pair{FailureKind::Redirect, 302L},
          std::pair{FailureKind::QueueFull, 0L}, std::pair{FailureKind::Unauthenticated, 401L}}) {
        CAPTURE(status);
        ActionInvoker invoker;
        invoker.activate(marker(), device(), 0, "uuid-1", t0);
        const auto c = completed(
            invoker.apply(failure(only_request(invoker), kind, status, "Device state has changed"), t0));
        CHECK(c.state == InvocationState::Failed);
        CHECK(c.text() == "Failed: Device state has changed");
    }
}

TEST_CASE("timeouts and unreadable answers are unknown outcomes") {
    for (FailureKind kind : {FailureKind::Timeout, FailureKind::Transport, FailureKind::TooLarge,
                             FailureKind::InvalidResponse}) {
        ActionInvoker invoker;
        invoker.activate(marker(), device(), 0, "uuid-1", t0);
        const auto c = completed(invoker.apply(failure(only_request(invoker), kind), t0));
        CHECK(c.state == InvocationState::Unknown);
        CHECK(c.text() == "Unknown outcome");
        const auto v = viewed(invoker.view("device-91", t0));
        CHECK(v.retry_available);
        CHECK(v.text() == "Unknown outcome - Enter to retry");
    }
}

TEST_CASE("a retry after an unknown outcome resends the original body") {
    ActionInvoker invoker;
    invoker.activate(marker(), device(), 0, "uuid-1", t0);
    const ApiRequest first = only_request(invoker);
    invoker.apply(failure(first, FailureKind::Timeout), t0 + 3s);

    // A refresh has meanwhile loaded a newer version of the device.
    const auto a = invoker.activate(marker(), device("device-91", 43), 0, "uuid-2", t0 + 5s);
    CHECK(a.result == ActivateResult::Retried);
    const ApiRequest retry = only_request(invoker);
    CHECK(retry.id != first.id);
    CHECK(request_body(retry, Protocol::Btxr) == request_body(first, Protocol::Btxr));
    CHECK(invocation_of(retry).client_request_id == "uuid-1");
    CHECK(invocation_of(retry).expected_device_version == 42);

    const auto c = completed(invoker.apply(success(retry), t0 + 6s));
    CHECK(c.state == InvocationState::Succeeded);
    // The retry is spent: the next activation is new.
    invoker.activate(marker(), device("device-91", 43), 0, "uuid-3", t0 + 7s);
    CHECK(invocation_of(only_request(invoker)).client_request_id == "uuid-3");
}

TEST_CASE("another action or ten minutes drop the retry") {
    ActionInvoker invoker;
    invoker.activate(marker(), device(), 0, "uuid-1", t0);
    invoker.apply(failure(only_request(invoker), FailureKind::Timeout), t0);
    invoker.activate(marker(), device(), 1, "uuid-2", t0 + 1s);
    const ApiRequest other = only_request(invoker);
    CHECK(invocation_of(other).client_request_id == "uuid-2");
    invoker.apply(success(other), t0 + 2s);
    invoker.activate(marker(), device(), 0, "uuid-3", t0 + 3s);
    CHECK(invocation_of(only_request(invoker)).client_request_id == "uuid-3");

    ActionInvoker later;
    later.activate(marker(), device(), 0, "uuid-1", t0);
    later.apply(failure(only_request(later), FailureKind::Timeout), t0);
    CHECK(viewed(later.view("device-91", t0 + 10min - 1s)).retry_available);
    CHECK_FALSE(viewed(later.view("device-91", t0 + 10min)).retry_available);
    CHECK(viewed(later.view("device-91", t0 + 10min)).text() == "Unknown outcome");
    CHECK(later.activate(marker(), device(), 0, "uuid-2", t0 + 10min).result == ActivateResult::Sent);
    CHECK(invocation_of(only_request(later)).client_request_id == "uuid-2");
}

TEST_CASE("stale and foreign results are ignored") {
    ActionInvoker invoker;
    invoker.activate(marker(), device(), 0, "uuid-1", t0);
    const ApiRequest r = only_request(invoker);
    ApiRequest other = r;
    other.id = r.id + 100;
    CHECK_FALSE(invoker.apply(success(other), t0));
    ApiResult fetch = success(r);
    fetch.kind = ApiRequestKind::FetchDevice;
    CHECK_FALSE(invoker.apply(fetch, t0));
    CHECK(invoker.pending("device-91"));
    CHECK(invoker.apply(success(r), t0));
    CHECK_FALSE(invoker.apply(success(r), t0));
}

TEST_CASE("the invoker keeps at most 64 devices and never evicts a pending one") {
    ActionInvoker invoker;
    invoker.activate(marker(), device("pending"), 0, "uuid-p", t0);
    for (int i = 0; i < 80; ++i) {
        const std::string id = "d" + std::to_string(i);
        invoker.activate(marker(), device(id), 0, "uuid", t0 + std::chrono::seconds(i));
        for (const ApiRequest& r : invoker.take_requests()) {
            if (r.device_id == id) {
                invoker.apply(success(r), t0 + std::chrono::seconds(i));
            }
        }
    }
    CHECK(invoker.size() <= ActionInvoker::kMaxEntries);
    CHECK(invoker.pending("pending"));
    CHECK(invoker.view("d79", t0 + 80s));
    CHECK_FALSE(invoker.view("d0", t0 + 80s));
}
