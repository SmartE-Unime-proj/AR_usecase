#include "actions/control_writer.hpp"

#include "actions/controls.hpp"

#include <doctest/doctest.h>

#include <chrono>

using namespace btxr;
using namespace std::chrono_literals;

namespace {

constexpr TimePoint t0{100s};

MarkerId marker(int tag = 0) {
    return {"building-a", "tag36h11", tag};
}

DeviceControl spindle(std::optional<FieldValue> desired = std::nullopt) {
    DeviceControl c;
    c.property = "spindle_speed_setpoint_rpm";
    c.label = "Spindle speed setpoint";
    c.rule.type = FieldType::Integer;
    c.rule.minimum = 800;
    c.rule.maximum = 3000;
    c.kind = control_kind(c.rule);
    c.reported = std::int64_t{1500};
    c.desired = std::move(desired);
    return c;
}

DeviceControl coolant() {
    DeviceControl c;
    c.property = "coolant_on";
    c.label = "Coolant on";
    c.rule.type = FieldType::Boolean;
    c.kind = ControlKind::Toggle;
    c.reported = true;
    return c;
}

Device mill(std::string id = "mill-1") {
    Device d;
    d.device_id = std::move(id);
    d.version = 412;
    d.name = "cnc-mill-01";
    d.can_write = true;
    d.controls = {spindle(FieldValue{std::int64_t{1800}}), coolant()};
    return d;
}

ActionInvocation invocation_of(const ApiRequest& r) {
    REQUIRE(r.invocation.has_value());
    return r.invocation.value_or(ActionInvocation{});
}

ApiRequest only_request(ControlWriter& writer) {
    auto requests = writer.take_requests();
    REQUIRE(requests.size() == 1);
    return requests.front();
}

ApiResult success(const ApiRequest& request, ActionResultKind kind = ActionResultKind::Accepted,
                  std::string label = "Waiting for the device") {
    ApiResult r;
    r.request_id = request.id;
    r.kind = ApiRequestKind::InvokeAction;
    r.marker = request.marker;
    r.device_id = request.device_id;
    r.http_status = 200;
    ActionResult a;
    a.client_request_id = invocation_of(request).client_request_id;
    a.device_id = request.device_id;
    a.property = invocation_of(request).property;
    a.result = kind;
    a.status_label = std::move(label);
    a.correlation_id = "c-1";
    r.outcome = a;
    return r;
}

ApiResult failure(const ApiRequest& request, FailureKind kind, std::string message = "Boom") {
    ApiResult r;
    r.request_id = request.id;
    r.kind = ApiRequestKind::InvokeAction;
    r.marker = request.marker;
    r.device_id = request.device_id;
    ApiFailure f;
    f.kind = kind;
    f.message = std::move(message);
    r.outcome = f;
    return r;
}

WriteCompletion completed(const std::optional<WriteCompletion>& c) {
    REQUIRE(c.has_value());
    return c.value_or(WriteCompletion{});
}

WriteView viewed(const std::optional<WriteView>& v) {
    REQUIRE(v.has_value());
    return v.value_or(WriteView{});
}

} // namespace

TEST_CASE("set: one property, its value and the request id") {
    ControlWriter writer;
    const Device d = mill();
    const auto s = writer.set(marker(), d, d.controls[0], std::int64_t{1850}, "uuid-1", t0);
    CHECK(s.result == SubmitResult::Sent);
    const ApiRequest r = only_request(writer);
    CHECK(r.kind == ApiRequestKind::InvokeAction);
    CHECK(r.id >= ControlWriter::kFirstRequestId);
    CHECK(r.device_id == "mill-1");
    const ActionInvocation inv = invocation_of(r);
    CHECK(inv.property == "spindle_speed_setpoint_rpm");
    CHECK(inv.value == FieldValue{std::int64_t{1850}});
    CHECK_FALSE(inv.withdraw());
    CHECK(inv.label == "Spindle speed setpoint");
    CHECK(inv.device_version == 412);
    CHECK(inv.client_request_id == "uuid-1");
    CHECK(inv.marker == marker());

    const auto v = viewed(writer.view("mill-1", "spindle_speed_setpoint_rpm", t0));
    CHECK(v.state == WriteState::Pending);
    CHECK(v.text() == "Sending...");
    CHECK(writer.pending("mill-1", "spindle_speed_setpoint_rpm"));
    CHECK_FALSE(writer.pending("mill-1", "coolant_on"));
    CHECK_FALSE(writer.view("mill-1", "coolant_on", t0));
}

TEST_CASE("only the property with a request in flight is busy (spec 10.3)") {
    ControlWriter writer;
    const Device d = mill();
    writer.set(marker(), d, d.controls[0], std::int64_t{1850}, "uuid-1", t0);
    CHECK(writer.set(marker(), d, d.controls[0], std::int64_t{1900}, "uuid-2", t0).result ==
          SubmitResult::Busy);
    CHECK(writer.withdraw(marker(), d, d.controls[0], "uuid-3", t0).result == SubmitResult::Busy);
    CHECK(writer.set(marker(), d, d.controls[1], false, "uuid-4", t0).result == SubmitResult::Sent);
    CHECK(writer.take_requests().size() == 2);
}

TEST_CASE("refusals: read-only twin, a value the rule refuses, nothing to withdraw") {
    ControlWriter writer;
    Device d = mill();
    d.can_write = false;
    auto s = writer.set(marker(), d, d.controls[0], std::int64_t{1850}, "u", t0);
    CHECK(s.result == SubmitResult::Refused);
    CHECK(s.reason == "Read-only twin");
    CHECK(writer.withdraw(marker(), d, d.controls[0], "u", t0).reason == "Read-only twin");

    d.can_write = true;
    s = writer.set(marker(), d, d.controls[0], std::int64_t{5000}, "u", t0);
    CHECK(s.result == SubmitResult::Refused);
    CHECK(s.reason == "Out of range");

    s = writer.withdraw(marker(), d, d.controls[1], "u", t0); // coolant has no desired value
    CHECK(s.result == SubmitResult::Refused);
    CHECK(s.reason == "Nothing to withdraw");
    CHECK(writer.take_requests().empty());
}

TEST_CASE("withdraw: a DELETE for the property") {
    ControlWriter writer;
    const Device d = mill();
    CHECK(writer.withdraw(marker(), d, d.controls[0], "uuid-1", t0).result == SubmitResult::Sent);
    const ActionInvocation inv = invocation_of(only_request(writer));
    CHECK(inv.withdraw());
    CHECK(inv.property == "spindle_speed_setpoint_rpm");
    CHECK(viewed(writer.view("mill-1", "spindle_speed_setpoint_rpm", t0)).text() == "Withdrawing...");
}

TEST_CASE("a success completes the write; the name comes from the twin") {
    ControlWriter writer;
    const Device d = mill();
    writer.set(marker(), d, d.controls[0], std::int64_t{1850}, "uuid-1", t0);
    const ApiRequest r = only_request(writer);
    const auto c = completed(writer.apply(success(r), t0 + 1s));
    CHECK(c.state == WriteState::Succeeded);
    CHECK(c.device_name == "cnc-mill-01");
    CHECK(c.invocation.property == "spindle_speed_setpoint_rpm");
    CHECK(c.correlation_id == "c-1");
    CHECK(c.text() == "Accepted: Waiting for the device");
    CHECK_FALSE(writer.pending("mill-1", "spindle_speed_setpoint_rpm"));
    CHECK(viewed(writer.view("mill-1", "spindle_speed_setpoint_rpm", t0 + 1s)).text() ==
          "Accepted: Waiting for the device");

    Device unnamed = mill("mill-2");
    unnamed.name.reset();
    writer.withdraw(marker(), unnamed, unnamed.controls[0], "uuid-2", t0);
    const auto w =
        completed(writer.apply(success(only_request(writer), ActionResultKind::Completed, "Withdrawn"), t0));
    CHECK(w.device_name == "mill-2");
    CHECK(w.text() == "Done: Withdrawn");
}

TEST_CASE("rejections are failures; timeouts and unreadable answers are unknown outcomes") {
    ControlWriter writer;
    const Device d = mill();
    writer.set(marker(), d, d.controls[0], std::int64_t{1850}, "u1", t0);
    auto c = completed(writer.apply(failure(only_request(writer), FailureKind::Service, "Refused: x"), t0));
    CHECK(c.state == WriteState::Failed);
    CHECK(c.text() == "Failed: Refused: x");

    for (FailureKind k : {FailureKind::Timeout, FailureKind::Transport, FailureKind::InvalidResponse}) {
        writer.set(marker(), d, d.controls[0], std::int64_t{1850}, "u2", t0);
        c = completed(writer.apply(failure(only_request(writer), k), t0));
        CHECK(c.state == WriteState::Unknown);
    }
    CHECK(viewed(writer.view("mill-1", "spindle_speed_setpoint_rpm", t0)).text() ==
          "Unknown outcome - Enter to retry");
}

TEST_CASE("after an unknown outcome the same write is resent with its request id") {
    ControlWriter writer;
    const Device d = mill();
    writer.set(marker(), d, d.controls[0], std::int64_t{1850}, "uuid-1", t0);
    const ApiRequest first = only_request(writer);
    writer.apply(failure(first, FailureKind::Timeout), t0 + 3s);

    auto s = writer.set(marker(), d, d.controls[0], std::int64_t{1850}, "uuid-2", t0 + 5s);
    CHECK(s.result == SubmitResult::Retried);
    const ApiRequest retry = only_request(writer);
    CHECK(retry.id != first.id);
    CHECK(invocation_of(retry).client_request_id == "uuid-1");

    // A different value is a new write; so is the same value after ten minutes.
    writer.apply(failure(retry, FailureKind::Timeout), t0 + 6s);
    CHECK(writer.set(marker(), d, d.controls[0], std::int64_t{1900}, "uuid-3", t0 + 7s).result ==
          SubmitResult::Sent);
    writer.apply(failure(only_request(writer), FailureKind::Timeout), t0 + 8s);
    CHECK(writer.set(marker(), d, d.controls[0], std::int64_t{1900}, "uuid-4", t0 + 8s + 11min).result ==
          SubmitResult::Sent);
    CHECK(invocation_of(only_request(writer)).client_request_id == "uuid-4");

    // A withdraw after an unknown withdraw is a retry; its hint names Del.
    Device w = mill("mill-3");
    writer.withdraw(marker(), w, w.controls[0], "uuid-5", t0);
    writer.apply(failure(only_request(writer), FailureKind::Timeout), t0);
    CHECK(viewed(writer.view("mill-3", "spindle_speed_setpoint_rpm", t0)).text() ==
          "Unknown outcome - Del to retry");
    CHECK(writer.withdraw(marker(), w, w.controls[0], "uuid-6", t0).result == SubmitResult::Retried);
}

TEST_CASE("stale and foreign results are ignored") {
    ControlWriter writer;
    const Device d = mill();
    writer.set(marker(), d, d.controls[0], std::int64_t{1850}, "u", t0);
    ApiRequest r = only_request(writer);
    ApiRequest other = r;
    other.id = r.id + 100;
    CHECK_FALSE(writer.apply(success(other), t0));
    ApiResult fetch = success(r);
    fetch.kind = ApiRequestKind::FetchDevice;
    CHECK_FALSE(writer.apply(fetch, t0));
    CHECK(writer.apply(success(r), t0));
    CHECK_FALSE(writer.apply(success(r), t0)); // Already completed.
}

TEST_CASE("the writer keeps at most 64 entries and never evicts a pending one") {
    ControlWriter writer;
    const Device first = mill("pending");
    writer.set(marker(), first, first.controls[0], std::int64_t{1850}, "u", t0);
    writer.take_requests();
    for (int i = 0; i < 80; ++i) {
        const Device d = mill("d" + std::to_string(i));
        writer.set(marker(), d, d.controls[1], false, "u", t0 + std::chrono::seconds(i));
        writer.apply(success(only_request(writer)), t0 + std::chrono::seconds(i));
    }
    CHECK(writer.size() <= ControlWriter::kMaxEntries);
    CHECK(writer.pending("pending", "spindle_speed_setpoint_rpm"));
}
