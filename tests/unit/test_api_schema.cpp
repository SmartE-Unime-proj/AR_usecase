#include "network/api_schema.hpp"

#include <doctest/doctest.h>

#include <string>

using namespace btxr;

namespace {

MarkerId marker() {
    return {"building-a", "tag36h11", 125};
}

// Spec 11.4 example response.
const char* const kDevice = R"({
  "schema_version": 1,
  "device_id": "device-91",
  "version": 42,
  "name": "Laser Cutter",
  "status": {"code": "available", "severity": "normal", "label": "Available"},
  "fields": [
    {"id": "temperature", "label": "Temperature", "type": "float", "value": 28.4,
     "formatted": "28.4 C", "minimum": 0.0, "maximum": 80.0},
    {"id": "ready", "label": "Ready", "type": "boolean", "value": true, "formatted": "Yes"}
  ],
  "updated_at": "2026-11-09T11:40:00Z",
  "actions": [
    {"action_instance_id": "act-7f31", "action_id": "test.start", "label": "Start test",
     "kind": "command", "enabled": true, "disabled_reason": null, "expected_device_version": 42}
  ]
})";

std::string device_with_fields(const std::string& fields) {
    return R"({"schema_version": 1, "device_id": "d1", "version": 1,
               "status": {"code": "ok", "severity": "info", "label": "OK"}, "fields": [)" +
           fields + "]}";
}

DeviceField single_field(const std::string& field) {
    auto d = parse_device(device_with_fields(field), "d1");
    REQUIRE_MESSAGE(d.has_value(), (d ? "" : d.error()));
    REQUIRE(d->fields.size() == 1);
    return d->fields[0];
}

// REQUIRE stops the test case; value_or keeps the access checked.
template <typename T>
T required(const std::optional<T>& o) {
    REQUIRE(o.has_value());
    return o.value_or(T{});
}

void check_rejected(const std::string& body, const char* why) {
    INFO(why);
    CHECK_FALSE(parse_device(body, "d1").has_value());
}

} // namespace

TEST_CASE("identifier rules") {
    CHECK(is_valid_device_id("device-91"));
    CHECK(is_valid_device_id("A.b_c-9"));
    CHECK_FALSE(is_valid_device_id(""));
    CHECK_FALSE(is_valid_device_id("a/b"));
    CHECK_FALSE(is_valid_device_id("a%2Fb"));
    CHECK_FALSE(is_valid_device_id(std::string(65, 'a')));
    CHECK(is_valid_code("test.start"));
    CHECK(is_valid_code("a"));
    CHECK_FALSE(is_valid_code("Test"));
    CHECK_FALSE(is_valid_code("1abc"));
    CHECK_FALSE(is_valid_code(""));
    CHECK_FALSE(is_valid_code("a" + std::string(64, 'b')));
}

TEST_CASE("request paths") {
    CHECK(marker_path(marker()) == "/sites/building-a/markers/tag36h11/125");
    CHECK(device_path("device-91") == "/devices/device-91");
}

TEST_CASE("marker binding: spec example is accepted") {
    auto b = parse_marker_binding(R"({"schema_version": 1, "site_id": "building-a", "family": "tag36h11",
                                      "tag_id": 125, "device_id": "device-91", "binding_version": 3,
                                      "extra": {"ignored": true}})",
                                  marker());
    REQUIRE_MESSAGE(b.has_value(), (b ? "" : b.error()));
    CHECK(b->marker == marker());
    CHECK(b->device_id == "device-91");
    CHECK(b->binding_version == 3);
}

TEST_CASE("marker binding: violations reject the response") {
    auto reject = [](const char* body) { return !parse_marker_binding(body, marker()).has_value(); };
    CHECK(reject("not json"));
    CHECK(reject("[]"));
    CHECK(reject(R"({"schema_version": 2, "site_id": "building-a", "family": "tag36h11", "tag_id": 125,
                    "device_id": "d", "binding_version": 1})"));
    CHECK(reject(R"({"schema_version": 1, "site_id": "building-b", "family": "tag36h11", "tag_id": 125,
                    "device_id": "d", "binding_version": 1})"));
    CHECK(reject(R"({"schema_version": 1, "site_id": "building-a", "family": "tag36h11", "tag_id": 126,
                    "device_id": "d", "binding_version": 1})"));
    CHECK(reject(R"({"schema_version": 1, "site_id": "building-a", "family": "tag36h11", "tag_id": 125,
                    "device_id": "../admin", "binding_version": 1})"));
    CHECK(reject(R"({"schema_version": 1, "site_id": "building-a", "family": "tag36h11", "tag_id": 125,
                    "binding_version": 1})"));
    CHECK(reject(R"({"schema_version": 1, "site_id": "building-a", "family": "tag36h11", "tag_id": 125,
                    "device_id": "d", "binding_version": -1})"));
    CHECK(reject(R"({"schema_version": 1, "site_id": "building-a", "family": "tag36h11", "tag_id": 125.0,
                    "device_id": "d", "binding_version": 1})"));
}

TEST_CASE("device: spec example is accepted") {
    auto d = parse_device(kDevice, "device-91");
    REQUIRE_MESSAGE(d.has_value(), (d ? "" : d.error()));
    CHECK(d->device_id == "device-91");
    CHECK(d->version == 42);
    CHECK(d->name == "Laser Cutter");
    CHECK(d->status.code == "available");
    CHECK(d->status.severity == Severity::Normal);
    CHECK(d->status.label == "Available");
    REQUIRE(d->fields.size() == 2);
    CHECK(d->fields[0].id == "temperature");
    CHECK(d->fields[0].type == FieldType::Float);
    CHECK(d->fields[0].valid());
    CHECK(d->fields[0].value == FieldValue{28.4});
    CHECK(d->fields[0].display == "28.4 C");
    CHECK(d->fields[0].minimum == 0.0);
    CHECK(d->fields[0].maximum == 80.0);
    CHECK(d->fields[1].type == FieldType::Boolean);
    CHECK(d->fields[1].value == FieldValue{true});
    CHECK(d->updated_at == "2026-11-09T11:40:00Z");
    REQUIRE(d->actions.size() == 1);
    CHECK(d->actions[0].action_instance_id == "act-7f31");
    CHECK(d->actions[0].action_id == "test.start");
    CHECK(d->actions[0].kind == ActionKind::Command);
    CHECK(d->actions[0].enabled);
    CHECK_FALSE(d->actions[0].disabled_reason);
    CHECK(d->actions[0].expected_device_version == 42);
}

TEST_CASE("device: optional properties may be absent or null") {
    auto d = parse_device(R"({"schema_version": 1, "device_id": "d1", "version": 0, "name": null,
                              "status": {"code": "idle", "severity": "unknown", "label": "Idle"},
                              "fields": null, "updated_at": null, "actions": null})",
                          "d1");
    REQUIRE_MESSAGE(d.has_value(), (d ? "" : d.error()));
    CHECK_FALSE(d->name);
    CHECK(d->fields.empty());
    CHECK(d->actions.empty());
    CHECK_FALSE(d->updated_at);
}

TEST_CASE("device: severities map to the client palette; unknown values become unknown") {
    auto severity = [](const char* s) {
        auto d = parse_device(std::string(R"({"schema_version":1,"device_id":"d1","version":1,
            "status":{"code":"x","severity":")") +
                                  s + R"(","label":"X"}})",
                              "d1");
        REQUIRE(d.has_value());
        return d->status.severity;
    };
    CHECK(severity("normal") == Severity::Normal);
    CHECK(severity("info") == Severity::Info);
    CHECK(severity("warning") == Severity::Warning);
    CHECK(severity("critical") == Severity::Critical);
    CHECK(severity("unknown") == Severity::Unknown);
    CHECK(severity("catastrophic") == Severity::Unknown);
}

TEST_CASE("device: structural violations reject the whole response") {
    const std::string status = R"("status": {"code": "ok", "severity": "info", "label": "OK"})";
    auto dev = [&](const std::string& rest) {
        return R"({"schema_version": 1, "device_id": "d1", "version": 1, )" + rest + "}";
    };
    check_rejected("{", "malformed JSON");
    check_rejected(dev(status + R"(, "name": ")" + std::string(81, 'n') + "\""), "name too long");
    check_rejected(dev(status + R"(, "name": "")"), "empty name");
    check_rejected(
        dev(R"("status": {"code": "ok", "severity": "info", "label": ")" + std::string(41, 'l') + "\"}"),
        "status label too long");
    check_rejected(dev(R"("status": {"code": "ok", "severity": "info"})"), "status label missing");
    check_rejected(dev(R"("status": {"code": "OK!", "severity": "info", "label": "OK"})"), "bad status code");
    check_rejected(dev(R"("name": "x")"), "status missing");
    check_rejected(dev(status + R"(, "updated_at": "yesterday")"), "bad timestamp");
    check_rejected(R"({"schema_version": 1, "device_id": "other", "version": 1, )" + status + "}",
                   "device id mismatch");
    check_rejected(R"({"schema_version": 1, "device_id": "d1", )" + status + "}", "version missing");
    check_rejected(R"({"schema_version": 1, "device_id": "d1", "version": "1", )" + status + "}",
                   "version not an integer");
    check_rejected(R"({"device_id": "d1", "version": 1, )" + status + "}", "schema version missing");

    std::string seventeen;
    for (int i = 0; i < 17; ++i) {
        seventeen += (i ? "," : "") + std::string(R"({"id":"f)") + std::to_string(i) +
                     R"(","label":"F","type":"integer","value":1})";
    }
    check_rejected(device_with_fields(seventeen), "more than 16 fields");
    check_rejected(device_with_fields(R"({"id":"a","label":"A","type":"integer","value":1},
                                         {"id":"a","label":"B","type":"integer","value":2})"),
                   "duplicate field id");
    check_rejected(device_with_fields(R"({"label":"A","type":"integer","value":1})"), "field id missing");
    check_rejected(device_with_fields(R"({"id":"a","type":"integer","value":1})"), "field label missing");
    check_rejected(device_with_fields(R"({"id":"a","label":")" + std::string(41, 'x') +
                                      R"(","type":"integer","value":1})"),
                   "field label too long");
    check_rejected(device_with_fields(R"({"id":"a","label":"A","value":1})"), "field type missing");
}

TEST_CASE("device: sixteen fields are accepted") {
    std::string sixteen;
    for (int i = 0; i < 16; ++i) {
        sixteen += (i ? "," : "") + std::string(R"({"id":"f)") + std::to_string(i) +
                   R"(","label":"F","type":"integer","value":1})";
    }
    auto d = parse_device(device_with_fields(sixteen), "d1");
    REQUIRE(d.has_value());
    CHECK(d->fields.size() == 16);
}

TEST_CASE("device: field values are typed and formatted by the client when needed") {
    auto b = single_field(R"({"id":"a","label":"A","type":"boolean","value":false})");
    CHECK(b.valid());
    CHECK(b.display == "No");
    auto i = single_field(R"({"id":"a","label":"A","type":"integer","value":-12})");
    CHECK(i.value == FieldValue{std::int64_t{-12}});
    CHECK(i.display == "-12");
    auto f = single_field(R"({"id":"a","label":"A","type":"float","value":3})");
    CHECK(f.valid()); // Any JSON number is a valid float.
    CHECK(f.value == FieldValue{3.0});
    CHECK(f.display == "3");
    auto f2 = single_field(R"({"id":"a","label":"A","type":"float","value":0.125})");
    CHECK(f2.display == "0.125");
    auto s = single_field(R"({"id":"a","label":"A","type":"string","value":"Door open"})");
    CHECK(s.value == FieldValue{std::string("Door open")});
    CHECK(s.display == "Door open");
}

TEST_CASE("device: field-level problems invalidate only that field") {
    auto invalid = [](const std::string& field) {
        DeviceField f = single_field(field);
        CHECK_FALSE(f.valid());
        CHECK_FALSE(f.value);
        return f;
    };
    invalid(R"({"id":"a","label":"A","type":"integer","value":1.5})");
    invalid(R"({"id":"a","label":"A","type":"integer","value":"1"})");
    invalid(R"({"id":"a","label":"A","type":"boolean","value":1})");
    invalid(R"({"id":"a","label":"A","type":"string","value":false})");
    invalid(R"({"id":"a","label":"A","type":"float","value":null})");
    invalid(R"({"id":"a","label":"A","type":"float"})");
    invalid(R"({"id":"a","label":"A","type":"float","value":90.0,"minimum":0,"maximum":80})");
    invalid(R"({"id":"a","label":"A","type":"integer","value":-1,"minimum":0})");
    invalid(R"({"id":"a","label":"A","type":"integer","value":5,"minimum":10,"maximum":0})");
    invalid(R"({"id":"a","label":"A","type":"integer","value":5,"formatted":")" + std::string(41, 'x') +
            "\"}");
    invalid(R"({"id":"a","label":"A","type":"string","value":")" + std::string(41, 'x') + "\"}");
    auto unsupported = invalid(R"({"id":"a","label":"A","type":"vector","value":[1,2]})");
    CHECK_FALSE(unsupported.type);

    // Boundaries are inclusive, and a long string with a short `formatted` is fine.
    CHECK(single_field(R"({"id":"a","label":"A","type":"float","value":80.0,"minimum":0,"maximum":80})")
              .valid());
    CHECK(single_field(R"({"id":"a","label":"A","type":"string","value":")" + std::string(60, 'x') +
                       R"(","formatted":"short"})")
              .valid());

    // The rest of the device stays usable.
    auto d = parse_device(device_with_fields(R"({"id":"a","label":"A","type":"integer","value":"bad"},
                                                {"id":"b","label":"B","type":"integer","value":2})"),
                          "d1");
    REQUIRE(d.has_value());
    CHECK_FALSE(d->fields[0].valid());
    CHECK(d->fields[1].valid());
}

TEST_CASE("device: lengths are counted in code points") {
    // 40 two-byte characters fit the 40-character label limit.
    std::string label;
    for (int i = 0; i < 40; ++i) {
        label += "\xC3\xA9"; // U+00E9
    }
    auto d = parse_device(R"({"schema_version":1,"device_id":"d1","version":1,
        "status":{"code":"x","severity":"info","label":")" +
                              label + R"("}})",
                          "d1");
    REQUIRE_MESSAGE(d.has_value(), (d ? "" : d.error()));
    CHECK(d->status.label == label);
}

TEST_CASE("device: action violations reject the response") {
    auto with_actions = [](const std::string& actions) {
        return R"({"schema_version": 1, "device_id": "d1", "version": 1,
                   "status": {"code": "ok", "severity": "info", "label": "OK"}, "actions": [)" +
               actions + "]}";
    };
    auto action = [](const std::string& id, const std::string& extra = "") {
        return R"({"action_instance_id":")" + id +
               R"(","action_id":"test.start","label":"Start","kind":"acknowledge","enabled":false,)" +
               R"("disabled_reason":"Busy","expected_device_version":1)" + extra + "}";
    };
    auto ok = parse_device(with_actions(action("a1") + "," + action("a2") + "," + action("a3") + "," +
                                        action("a4", R"(,"url":"https://evil.example","method":"DELETE")")),
                           "d1");
    REQUIRE_MESSAGE(ok.has_value(), (ok ? "" : ok.error()));
    CHECK(ok->actions.size() == 4);
    CHECK(ok->actions[0].kind == ActionKind::Acknowledge);
    CHECK(ok->actions[0].disabled_reason == "Busy");

    check_rejected(with_actions(action("a1") + "," + action("a2") + "," + action("a3") + "," + action("a4") +
                                "," + action("a5")),
                   "more than four actions");
    check_rejected(with_actions(action("a1") + "," + action("a1")), "duplicate action instance");
    check_rejected(
        with_actions(R"({"action_instance_id":"a1","action_id":"Bad Id","label":"S","kind":"command",
                                    "enabled":true,"expected_device_version":1})"),
        "bad action id");
    check_rejected(with_actions(R"({"action_instance_id":"a1","action_id":"x","label":"S","kind":"launch",
                                    "enabled":true,"expected_device_version":1})"),
                   "unknown kind");
    check_rejected(with_actions(R"({"action_instance_id":"a1","action_id":"x","label":")" +
                                std::string(49, 'l') +
                                R"(","kind":"command","enabled":true,"expected_device_version":1})"),
                   "label too long");
    check_rejected(with_actions(R"({"action_instance_id":"a1","action_id":"x","label":"S","kind":"command",
                                    "expected_device_version":1})"),
                   "enabled missing");
}

TEST_CASE("error bodies") {
    auto e = required(
        parse_api_error(R"({"error": {"code": "device_state_conflict", "message": "Device state has changed",
                                           "retryable": true, "correlation_id": "srv-83d1"}})"));
    CHECK(e.code == "device_state_conflict");
    CHECK(e.message == "Device state has changed");
    CHECK(e.retryable);
    CHECK(e.correlation_id == "srv-83d1");

    auto minimal = required(parse_api_error(R"({"error": {"code": "not_found", "message": "Nope"}})"));
    CHECK_FALSE(minimal.retryable);
    CHECK(minimal.correlation_id.empty());

    auto long_message =
        required(parse_api_error(R"({"error": {"code": "x", "message": ")" + std::string(300, 'm') + "\"}}"));
    CHECK(long_message.message.size() <= kMaxErrorMessage);

    CHECK_FALSE(parse_api_error(""));
    CHECK_FALSE(parse_api_error("<html>Bad gateway</html>"));
    CHECK_FALSE(parse_api_error(R"({"error": "boom"})"));
    CHECK_FALSE(parse_api_error(R"({"error": {"message": "no code"}})"));
}

TEST_CASE("health") {
    auto ok = parse_service_health(R"({"schema_version": 1, "status": "ok"})");
    REQUIRE(ok.has_value());
    CHECK(ok->status == "ok");
    CHECK_FALSE(parse_service_health(R"({"schema_version": 2, "status": "ok"})").has_value());
    CHECK_FALSE(parse_service_health(R"({"schema_version": 1, "status": "degraded"})").has_value());
    CHECK_FALSE(parse_service_health(R"({"schema_version": 1, "status": 1})").has_value());
    CHECK_FALSE(parse_service_health(R"({"schema_version": 1})").has_value());
    CHECK_FALSE(parse_service_health("not json").has_value());
}

namespace {

ActionInvocation invocation() {
    return {"act-7f31",   "test.start",
            "Start test", "device-91",
            42,           "018fa7d4-8fd4-7b50-a386-71df1ee5513d",
            marker(),     {}};
}

// Spec 11.6 example response.
const char* const kActionResult = R"({
  "client_request_id": "018fa7d4-8fd4-7b50-a386-71df1ee5513d",
  "device_id": "device-91",
  "device_name": "Laser Cutter",
  "action_id": "test.start",
  "result": "accepted",
  "device_version": 43,
  "state": {"status_code": "starting", "status_label": "Starting"}
})";

std::string action_result_with(const std::string& from, const std::string& to) {
    std::string body = kActionResult;
    const auto pos = body.find(from);
    REQUIRE(pos != std::string::npos);
    return body.replace(pos, from.size(), to);
}

} // namespace

TEST_CASE("action invocation: path and body") {
    CHECK(action_invocations_path() == "/action-invocations");
    // Key order is fixed, so a retry resends byte-identical JSON.
    CHECK(serialize_action_invocation(invocation()) ==
          R"({"action_instance_id":"act-7f31","client_request_id":"018fa7d4-8fd4-7b50-a386-71df1ee5513d",)"
          R"("device_id":"device-91","expected_device_version":42,)"
          R"("marker":{"family":"tag36h11","site_id":"building-a","tag_id":125}})");
}

TEST_CASE("action result: spec example is accepted") {
    auto r = parse_action_result(kActionResult, invocation());
    REQUIRE_MESSAGE(r.has_value(), (r ? "" : r.error()));
    CHECK(r->client_request_id == "018fa7d4-8fd4-7b50-a386-71df1ee5513d");
    CHECK(r->device_id == "device-91");
    CHECK(r->device_name == "Laser Cutter");
    CHECK(r->action_id == "test.start");
    CHECK(r->result == ActionResultKind::Accepted);
    CHECK(r->device_version == 43);
    CHECK(r->status_code == "starting");
    CHECK(r->status_label == "Starting");

    auto completed = parse_action_result(action_result_with("\"accepted\"", "\"completed\""), invocation());
    REQUIRE(completed.has_value());
    CHECK(completed->result == ActionResultKind::Completed);

    auto unnamed =
        parse_action_result(action_result_with(R"("device_name": "Laser Cutter",)", ""), invocation());
    REQUIRE(unnamed.has_value());
    CHECK_FALSE(unnamed->device_name);
}

TEST_CASE("action result: violations reject the response") {
    auto rejected = [](const std::string& body, const char* why) {
        INFO(why);
        CHECK_FALSE(parse_action_result(body, invocation()).has_value());
    };
    rejected("[]", "not an object");
    rejected(
        action_result_with("018fa7d4-8fd4-7b50-a386-71df1ee5513d", "018fa7d4-0000-7b50-a386-71df1ee5513d"),
        "different client_request_id");
    rejected(action_result_with(R"("device_id": "device-91")", R"("device_id": "device-92")"),
             "different device");
    rejected(action_result_with("\"test.start\"", "\"Test Start\""), "bad action id");
    rejected(action_result_with("\"accepted\"", "\"queued\""), "unknown result");
    rejected(action_result_with("43", "-1"), "negative version");
    rejected(action_result_with("43", "43.5"), "fractional version");
    rejected(action_result_with("\"Starting\"", "\"\""), "empty status label");
    rejected(action_result_with("\"Starting\"", "\"" + std::string(41, 's') + "\""), "status label too long");
    rejected(action_result_with("\"starting\"", "\"Starting!\""), "bad status code");
    rejected(action_result_with("\"Laser Cutter\"", "\"" + std::string(81, 'n') + "\""), "name too long");
    rejected(action_result_with(R"("state":)", R"("status":)"), "state missing");
}
