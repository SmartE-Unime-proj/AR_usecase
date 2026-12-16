#include "network/api_protocol.hpp"

#include <doctest/doctest.h>

#include <string>

using namespace btxr;

namespace {

MarkerId marker() {
    return {"building-a", "tag36h11", 125};
}

ApiRequest resolve_request() {
    return {7, ApiRequestKind::ResolveMarker, marker(), ""};
}

ApiRequest fetch_request() {
    return {8, ApiRequestKind::FetchDevice, marker(), "device-91"};
}

HttpOutcome http(long status, std::string body) {
    return HttpResponse{status, std::move(body)};
}

// By value: callers often pass a temporary result.
ApiFailure failure_of(const ApiResult& r) {
    REQUIRE(r.failure());
    return *r.failure();
}

} // namespace

TEST_CASE("request paths by kind") {
    CHECK(request_path(resolve_request(), Protocol::Btxr) == "/sites/building-a/markers/tag36h11/125");
    CHECK(request_path(fetch_request(), Protocol::Btxr) == "/devices/device-91");
}

TEST_CASE("a 200 binding response becomes a MarkerBinding result") {
    auto r = interpret_response(resolve_request(),
                                http(200, R"({"schema_version":1,"site_id":"building-a","family":"tag36h11",
                                              "tag_id":125,"device_id":"device-91","binding_version":3})"));
    CHECK(r.request_id == 7);
    CHECK(r.kind == ApiRequestKind::ResolveMarker);
    CHECK(r.marker == marker());
    CHECK(r.http_status == 200);
    REQUIRE(std::holds_alternative<MarkerBinding>(r.outcome));
    CHECK(std::get<MarkerBinding>(r.outcome).device_id == "device-91");
    CHECK(r.device_id == "device-91");
}

TEST_CASE("a 200 device response becomes a Device result") {
    auto r = interpret_response(fetch_request(),
                                http(200, R"({"schema_version":1,"device_id":"device-91","version":4,
                                              "status":{"code":"ok","severity":"warning","label":"Hot"}})"));
    REQUIRE(std::holds_alternative<Device>(r.outcome));
    CHECK(std::get<Device>(r.outcome).status.severity == Severity::Warning);
}

TEST_CASE("an invalid 200 body is an invalid response, not transient") {
    const auto& f = failure_of(interpret_response(fetch_request(), http(200, R"({"schema_version":1})")));
    CHECK(f.kind == FailureKind::InvalidResponse);
    CHECK_FALSE(f.transient);
    CHECK(f.message == "Invalid service response");
    CHECK_FALSE(f.detail.empty());
}

TEST_CASE("HTTP status classification") {
    auto kind = [](long status, const std::string& body = "") {
        return failure_of(interpret_response(fetch_request(), http(status, body))).kind;
    };
    CHECK(kind(401) == FailureKind::Unauthenticated);
    CHECK(kind(403) == FailureKind::Forbidden);
    CHECK(kind(404) == FailureKind::NotFound);
    CHECK(kind(301) == FailureKind::Redirect);
    CHECK(kind(307) == FailureKind::Redirect);
    CHECK(kind(400) == FailureKind::Service);
    CHECK(kind(429) == FailureKind::Service);
    CHECK(kind(503) == FailureKind::Service);
    CHECK(kind(204) == FailureKind::InvalidResponse); // Only 200 carries a body we accept.
}

TEST_CASE("server error messages are shown and correlated") {
    const auto& f = failure_of(interpret_response(
        resolve_request(),
        http(404, R"({"error":{"code":"marker_not_found","message":"Tag 125 is not registered",
                                                  "retryable":false,"correlation_id":"srv-1"}})")));
    CHECK(f.kind == FailureKind::NotFound);
    CHECK(f.http_status == 404);
    CHECK(f.message == "Tag 125 is not registered");
    CHECK(f.error_code == "marker_not_found");
    CHECK(f.correlation_id == "srv-1");
    CHECK_FALSE(f.transient);
}

TEST_CASE("generic messages without an error body") {
    auto message = [](long status) {
        return failure_of(interpret_response(resolve_request(), http(status, "<html/>"))).message;
    };
    CHECK(message(401) == "Authentication rejected");
    CHECK(message(403) == "Access denied");
    CHECK(message(404) == "Marker not registered");
    CHECK(message(302) == "Redirect rejected");
    CHECK(message(500) == "Service error (HTTP 500)");
    CHECK(failure_of(interpret_response(fetch_request(), http(404, ""))).message == "Device not found");
}

TEST_CASE("transient failures") {
    auto transient = [](long status, const std::string& body = "") {
        return failure_of(interpret_response(fetch_request(), http(status, body))).transient;
    };
    CHECK(transient(429));
    CHECK(transient(500));
    CHECK(transient(503));
    CHECK_FALSE(transient(400));
    CHECK_FALSE(transient(404));
    CHECK_FALSE(transient(401));
    CHECK(transient(409, R"({"error":{"code":"busy","message":"Busy","retryable":true}})"));
    CHECK_FALSE(transient(503, R"({"error":{"code":"down","message":"Down","retryable":false}})"));
}

TEST_CASE("transport errors") {
    auto failure = [](TransportErrorKind k) {
        return failure_of(interpret_response(fetch_request(), std::unexpected(TransportError{k, "detail"})));
    };
    CHECK(failure(TransportErrorKind::Timeout).kind == FailureKind::Timeout);
    CHECK(failure(TransportErrorKind::Timeout).message == "Service timed out");
    CHECK(failure(TransportErrorKind::Timeout).transient);
    CHECK(failure(TransportErrorKind::Connection).kind == FailureKind::Transport);
    CHECK(failure(TransportErrorKind::Connection).message == "Service unreachable");
    CHECK(failure(TransportErrorKind::Connection).transient);
    CHECK(failure(TransportErrorKind::Tls).message == "Secure connection failed");
    CHECK(failure(TransportErrorKind::ResponseTooLarge).kind == FailureKind::TooLarge);
    CHECK_FALSE(failure(TransportErrorKind::ResponseTooLarge).transient);
    CHECK(failure(TransportErrorKind::Connection).detail == "detail");
}

TEST_CASE("local failures") {
    auto r = local_failure(fetch_request(), FailureKind::QueueFull, "Request queue full");
    const auto& f = failure_of(r);
    CHECK(r.request_id == 8);
    CHECK(f.kind == FailureKind::QueueFull);
    CHECK(f.transient);
    CHECK(f.message == "Request queue full");
}

TEST_CASE("a 200 health response becomes a ServiceHealth result") {
    const ApiRequest probe{9, ApiRequestKind::Health, {}, ""};
    CHECK(request_path(probe, Protocol::Btxr) == "/health");
    auto r = interpret_response(probe, http(200, R"({"schema_version":1,"status":"ok"})"));
    CHECK(r.kind == ApiRequestKind::Health);
    REQUIRE(std::holds_alternative<ServiceHealth>(r.outcome));
    CHECK(std::get<ServiceHealth>(r.outcome).status == "ok");

    CHECK(failure_of(interpret_response(probe, http(200, R"({"schema_version":1})"))).kind ==
          FailureKind::InvalidResponse);
    CHECK(failure_of(interpret_response(probe, http(404, ""))).message == "Health endpoint not found");
    CHECK(failure_of(interpret_response(probe, http(401, ""))).kind == FailureKind::Unauthenticated);
}

namespace {

ApiRequest action_request() {
    ApiRequest r{11, ApiRequestKind::InvokeAction, marker(), "device-91"};
    r.invocation = ActionInvocation{"act-7f31",   "test.start",
                                    "Start test", "device-91",
                                    42,           "018fa7d4-8fd4-7b50-a386-71df1ee5513d",
                                    marker(),     {}};
    return r;
}

} // namespace

TEST_CASE("action requests are POSTs with a JSON body") {
    const ApiRequest r = action_request();
    CHECK(request_path(r, Protocol::Btxr) == "/action-invocations");
    CHECK(request_method(r) == HttpMethod::Post);
    CHECK(request_body(r, Protocol::Btxr)
              .find(R"("client_request_id":"018fa7d4-8fd4-7b50-a386-71df1ee5513d")") != std::string::npos);
    CHECK(request_method(fetch_request()) == HttpMethod::Get);
    CHECK(request_body(fetch_request(), Protocol::Btxr).empty());
    CHECK(to_string(ApiRequestKind::InvokeAction) == "invoke_action");
}

TEST_CASE("a 200 action response becomes an ActionResult") {
    auto r = interpret_response(action_request(),
                                http(200, R"({"client_request_id":"018fa7d4-8fd4-7b50-a386-71df1ee5513d",
                                              "device_id":"device-91","action_id":"test.start",
                                              "result":"completed","device_version":43,
                                              "state":{"status_code":"idle","status_label":"Idle"}})"));
    CHECK(r.kind == ApiRequestKind::InvokeAction);
    CHECK(r.device_id == "device-91");
    CHECK(r.marker == marker());
    REQUIRE(std::holds_alternative<ActionResult>(r.outcome));
    CHECK(std::get<ActionResult>(r.outcome).status_label == "Idle");

    CHECK(failure_of(interpret_response(action_request(), http(200, "{}"))).kind ==
          FailureKind::InvalidResponse);
}

TEST_CASE("action rejections carry the server's code and message") {
    const auto& f = failure_of(
        interpret_response(action_request(), http(409, R"({"error":{"code":"device_version_mismatch",
                                                 "message":"Device state has changed"}})")));
    CHECK(f.kind == FailureKind::Service);
    CHECK(f.error_code == "device_version_mismatch");
    CHECK(f.message == "Device state has changed");
    CHECK(failure_of(interpret_response(action_request(), http(404, ""))).message ==
          "Action endpoint not found");
}

// ---- S4T (docs/api-s4t.md) ---------------------------------------------------

namespace {

const char* kTwin = "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13";

ProtocolContext s4t() {
    ProtocolContext c;
    c.protocol = Protocol::S4t;
    c.s4t_actions["cnc_mill"] = {
        {"coolant.off", "Coolant off", ActionKind::Command, {{"coolant_on", false}}}};
    return c;
}

std::string twin_body(const std::string& state = "pending") {
    return std::string(R"({"uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13", "name": "cnc-mill-01",
        "profile": "cnc_mill", "revision": 412, "reported": {"coolant_on": true}, "desired": {"coolant_on": false},
        "properties": [{"property": "coolant_on", "state": ")") +
           state + R"("}], "allowed": {"coolant_on": {"type": "boolean"}}, "can_write": true})";
}

ApiRequest s4t_action_request() {
    ApiRequest r{12, ApiRequestKind::InvokeAction, marker(), kTwin};
    r.invocation = ActionInvocation{"coolant.off", "coolant.off",
                                    "Coolant off", kTwin,
                                    412,           "018fa7d4-8fd4-7b50-a386-71df1ee5513d",
                                    marker(),      R"({"properties":{"coolant_on":false}})"};
    return r;
}

ApiRequest s4t_clear_request() {
    ApiRequest r = s4t_action_request();
    r.invocation->action_instance_id = "coolant.withdraw";
    r.invocation->payload.clear();
    r.invocation->clear_property = "coolant_on";
    return r;
}

} // namespace

TEST_CASE("S4T request paths, methods and bodies") {
    CHECK(request_path(resolve_request(), Protocol::S4t) == "/twin/by-short-id/building-a/125");
    const ApiRequest fetch{8, ApiRequestKind::FetchDevice, marker(), kTwin};
    CHECK(request_path(fetch, Protocol::S4t) == std::string("/twin/") + kTwin + "/status");
    CHECK(request_path({9, ApiRequestKind::Health, {}, ""}, Protocol::S4t) == "/health");
    const ApiRequest action = s4t_action_request();
    CHECK(request_path(action, Protocol::S4t) == std::string("/twin/") + kTwin + "/desired");
    CHECK(request_body(action, Protocol::S4t) == R"({"properties":{"coolant_on":false}})");
    CHECK(request_method(action) == HttpMethod::Post);
    const ApiRequest clear = s4t_clear_request();
    CHECK(request_path(clear, Protocol::S4t) == std::string("/twin/") + kTwin + "/desired/coolant_on");
    CHECK(request_method(clear) == HttpMethod::Delete);
    CHECK(request_body(clear, Protocol::S4t).empty());
    const ApiRequest login{10, ApiRequestKind::Login, {}, ""};
    CHECK(request_path(login, Protocol::S4t) == "/auth/tokens");
    CHECK(request_method(login) == HttpMethod::Post);
    // The worker builds the login body; requests never carry the password.
    CHECK(request_body(login, Protocol::S4t).empty());
    CHECK(to_string(ApiRequestKind::Login) == "login");
}

TEST_CASE("S4T responses become the shared result types") {
    auto b = interpret_response(
        resolve_request(),
        http(200,
             R"({"short_id": 125, "room": "building-a", "uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13"})"),
        s4t());
    REQUIRE(std::holds_alternative<MarkerBinding>(b.outcome));
    CHECK(b.device_id == kTwin);

    const ApiRequest fetch{8, ApiRequestKind::FetchDevice, marker(), kTwin};
    auto d = interpret_response(fetch, http(200, twin_body()), s4t());
    REQUIRE(std::holds_alternative<Device>(d.outcome));
    const Device& device = std::get<Device>(d.outcome);
    CHECK(device.status.severity == Severity::Info);
    REQUIRE(device.actions.size() == 1); // Presets come from the context.
    CHECK(device.actions[0].payload == R"({"properties":{"coolant_on":false}})");

    auto h = interpret_response({9, ApiRequestKind::Health, {}, ""},
                                http(200, R"({"ok": true, "writes": 0})"), s4t());
    CHECK(std::holds_alternative<ServiceHealth>(h.outcome));

    auto a = interpret_response(
        s4t_action_request(),
        http(200, R"({"ok": true, "correlation_id": "c-9", "properties": {"coolant_on": false}})"), s4t());
    REQUIRE(std::holds_alternative<ActionResult>(a.outcome));
    CHECK(std::get<ActionResult>(a.outcome).result == ActionResultKind::Accepted);
    CHECK(std::get<ActionResult>(a.outcome).correlation_id == "c-9");
    // The old draft answer (a status body) is not a write result.
    CHECK(failure_of(interpret_response(s4t_action_request(), http(200, twin_body()), s4t())).kind ==
          FailureKind::InvalidResponse);

    auto c = interpret_response(
        s4t_clear_request(), http(200, R"({"ok": true, "correlation_id": "c-10", "property": "coolant_on"})"),
        s4t());
    REQUIRE(std::holds_alternative<ActionResult>(c.outcome));
    CHECK(std::get<ActionResult>(c.outcome).result == ActionResultKind::Completed);

    // A clear that finds nothing desired has nothing left to do.
    auto gone = interpret_response(s4t_clear_request(), http(404, R"({"error": "nothing desired"})"), s4t());
    REQUIRE(std::holds_alternative<ActionResult>(gone.outcome));
    CHECK(std::get<ActionResult>(gone.outcome).result == ActionResultKind::Completed);
    CHECK(std::get<ActionResult>(gone.outcome).status_label == "Nothing to withdraw");
}

TEST_CASE("S4T errors use the plain message") {
    const ApiRequest fetch{8, ApiRequestKind::FetchDevice, marker(), kTwin};
    auto f = failure_of(interpret_response(fetch, http(404, R"({"error": "board has no twin"})"), s4t()));
    CHECK(f.kind == FailureKind::NotFound);
    CHECK(f.message == "board has no twin");
    CHECK(f.error_code.empty());
    f = failure_of(interpret_response(fetch, http(502, R"({"error": "twin store unreachable"})"), s4t()));
    CHECK(f.transient);
    CHECK(f.message == "twin store unreachable");
    f = failure_of(interpret_response(fetch, http(401, R"({"error": "token expired"})"), s4t()));
    CHECK(f.kind == FailureKind::Unauthenticated);
    CHECK(f.message == "Authentication rejected");
    f = failure_of(interpret_response(s4t_action_request(), http(403, R"({"error": "read-only"})"), s4t()));
    CHECK(f.kind == FailureKind::Forbidden);
    CHECK(f.message == "read-only");

    // A refused write names the first property and why; the log gets all of them.
    f = failure_of(interpret_response(s4t_action_request(), http(422, R"({"error": "refused", "details": {
        "coolant_on": "must be a boolean", "rpm": "must be at most 3000"}})"),
                                      s4t()));
    CHECK(f.kind == FailureKind::Service);
    CHECK_FALSE(f.transient);
    CHECK(f.message == "Refused: coolant_on must be a boolean");
    CHECK(f.detail == "HTTP 422 coolant_on: must be a boolean; rpm: must be at most 3000");

    f = failure_of(interpret_response(s4t_action_request(),
                                      http(409, R"({"error": "device has never reported"})"), s4t()));
    CHECK_FALSE(f.transient);
    CHECK(f.message == "Device has not reported yet");

    f = failure_of(
        interpret_response(s4t_action_request(), http(503, R"({"error": "audit log unavailable"})"), s4t()));
    CHECK(f.transient);
    CHECK(f.message == "audit log unavailable");

    f = failure_of(interpret_response(
        fetch, http(502, R"({"error": "twin store unreachable", "detail": "ditto: 503"})"), s4t()));
    CHECK(f.message == "twin store unreachable");
    CHECK(f.detail == "HTTP 502 ditto: 503");

    // A 404 on a write is still a failure.
    CHECK(failure_of(interpret_response(s4t_action_request(), http(404, R"({"error": "no twin"})"), s4t()))
              .kind == FailureKind::NotFound);
}

TEST_CASE("Keystone login: 201 with a subject token") {
    const ApiRequest login{10, ApiRequestKind::Login, {}, ""};
    const char* body = R"({"token": {"user": {"name": "glasses"}, "project": {"id": "b21e"},
        "issued_at": "2026-12-07T14:00:00.000000Z", "expires_at": "2026-12-07T15:00:00.000000Z"}})";
    auto r = interpret_response(login, HttpResponse{201, body, "gAAAAABtoken"}, s4t());
    REQUIRE(std::holds_alternative<LoginResult>(r.outcome));
    CHECK(std::get<LoginResult>(r.outcome).lifetime_s == 3600);

    // Without the header the login is useless.
    CHECK(failure_of(interpret_response(login, HttpResponse{201, body}, s4t())).kind ==
          FailureKind::InvalidResponse);
    // Only 201 is a successful login.
    CHECK(failure_of(interpret_response(login, HttpResponse{200, body, "t"}, s4t())).kind ==
          FailureKind::InvalidResponse);
    auto f = failure_of(interpret_response(
        login,
        http(
            401,
            R"({"error": {"code": 401, "title": "Unauthorized", "message": "The request you have made requires authentication."}})"),
        s4t()));
    CHECK(f.kind == FailureKind::Unauthenticated);
    CHECK(f.message == "Login rejected");
    CHECK(failure_of(interpret_response(login, http(503, ""), s4t())).transient);
}
