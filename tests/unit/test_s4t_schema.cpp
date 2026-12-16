#include "network/s4t_schema.hpp"

#include "network/api_schema.hpp"

#include <doctest/doctest.h>

#include <string>

using namespace btxr;

namespace {

const char* kUuid = "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13";

// The example from the S4T team (docs/api-s4t.md 5).
const char* kStatus = R"({
  "uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13", "name": "cnc-mill-01", "board_type": "gateway",
  "profile": "cnc_mill", "revision": 412,
  "reported": {"run": true, "mode": "auto", "spindle_speed_setpoint_rpm": 1500, "coolant_on": true},
  "desired": {"spindle_speed_setpoint_rpm": 1800},
  "properties": [{"property": "spindle_speed_setpoint_rpm", "desired": 1800, "reported": 1500,
                  "has_reported": true, "state": "pending", "pending_seconds": 12.4}],
  "allowed": {"spindle_speed_setpoint_rpm": {"type": "integer", "min": 800, "max": 3000, "unit": "rpm"},
              "coolant_on": {"type": "boolean"}},
  "can_write": true, "confirm_timeout": 60
})";

const DeviceField* field(const Device& d, const std::string& id) {
    for (const auto& f : d.fields) {
        if (f.id == id) {
            return &f;
        }
    }
    return nullptr;
}

const DeviceControl* control(const Device& d, const std::string& property) {
    for (const auto& c : d.controls) {
        if (c.property == property) {
            return &c;
        }
    }
    return nullptr;
}

std::string replace(std::string s, const std::string& from, const std::string& to) {
    s.replace(s.find(from), from.size(), to);
    return s;
}

} // namespace

TEST_CASE("S4T paths and request bodies") {
    MarkerId m{"building-a", "tag36h11", 42};
    CHECK(s4t_short_id_path(m) == "/twin/by-short-id/building-a/42");
    CHECK(s4t_status_path(kUuid) == std::string("/twin/") + kUuid + "/status");
    CHECK(s4t_desired_path(kUuid) == std::string("/twin/") + kUuid + "/desired");
    CHECK(s4t_desired_property_path(kUuid, "coolant_on") ==
          std::string("/twin/") + kUuid + "/desired/coolant_on");
    CHECK(s4t_health_path() == "/health");
    CHECK(keystone_tokens_path() == "/auth/tokens");

    KeystoneCredentials c{"glasses", "p\"w", "Default", "smart-e", "Lab"};
    CHECK(serialize_keystone_login(c) ==
          R"({"auth":{"identity":{"methods":["password"],"password":{"user":{"domain":{"name":"Default"},)"
          R"("name":"glasses","password":"p\"w"}}},"scope":{"project":{"domain":{"name":"Lab"},)"
          R"("name":"smart-e"}}}})");

    CHECK(serialize_desired(
              {{"coolant_on", false}, {"rpm", std::int64_t{900}}, {"mode", std::string("x")}, {"t", 1.5}}) ==
          R"({"properties":{"coolant_on":false,"mode":"x","rpm":900,"t":1.5}})");
}

TEST_CASE("S4T property names follow the Twin API") {
    CHECK(is_s4t_property_name("coolant_on"));
    CHECK(is_s4t_property_name("Spindle_RPM"));
    CHECK(is_s4t_property_name("_internal"));
    CHECK(is_s4t_property_name(std::string(64, 'a')));
    CHECK_FALSE(is_s4t_property_name(std::string(65, 'a')));
    CHECK_FALSE(is_s4t_property_name(""));
    CHECK_FALSE(is_s4t_property_name("1st"));
    CHECK_FALSE(is_s4t_property_name("fan.on"));
    CHECK_FALSE(is_s4t_property_name("fan-on"));
    CHECK_FALSE(is_s4t_property_name("Bad Key"));
}

TEST_CASE("UUID and RFC 3339 helpers") {
    CHECK(is_lowercase_uuid(kUuid));
    CHECK_FALSE(is_lowercase_uuid("3F8A1C52-7D0E-4B6A-9E21-5C4D8B7A0F13"));
    CHECK_FALSE(is_lowercase_uuid("3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f1"));
    CHECK_FALSE(is_lowercase_uuid("3f8a1c52x7d0e-4b6a-9e21-5c4d8b7a0f13"));

    CHECK(rfc3339_to_unix("1970-01-01T00:00:00Z") == 0);
    CHECK(rfc3339_to_unix("2026-12-07T14:00:00.000000Z") == 1796652000);
    CHECK(rfc3339_to_unix("2026-12-07T15:00:00+01:00") == 1796652000);
    CHECK(rfc3339_to_unix("2000-03-01T00:00:00Z") == 951868800);
    CHECK_FALSE(rfc3339_to_unix("yesterday").has_value());
}

TEST_CASE("short-ID lookup") {
    MarkerId m{"building-a", "tag36h11", 1042};
    auto b = parse_s4t_short_id(
        R"({"short_id": 1042, "room": "building-a", "uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13",
            "name": "cnc-mill-01"})",
        m);
    REQUIRE(b.has_value());
    CHECK(b->device_id == kUuid);
    CHECK(b->marker == m);
    CHECK(b->binding_version == 0);

    // The draft response without a room is accepted.
    CHECK(parse_s4t_short_id(R"({"short_id": 1042, "uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13"})", m));
    CHECK_FALSE(parse_s4t_short_id(R"({"short_id": 7, "uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13"})", m));
    CHECK_FALSE(parse_s4t_short_id(
        R"({"short_id": 1042, "room": "lab", "uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13"})", m));
    CHECK_FALSE(parse_s4t_short_id(R"({"short_id": 1042, "uuid": "../devices"})", m));
    CHECK_FALSE(parse_s4t_short_id(R"({"short_id": 1042})", m));
    CHECK_FALSE(parse_s4t_short_id("not json", m));
}

TEST_CASE("twin status maps onto a device") {
    auto d = parse_twin_status(kStatus, kUuid);
    REQUIRE(d.has_value());
    CHECK(d->device_id == kUuid);
    CHECK(d->version == 412);
    CHECK(d->name == "cnc-mill-01");
    CHECK(d->status.code == "pending");
    CHECK(d->status.severity == Severity::Info);
    CHECK(d->status.label == "Pending");
    CHECK(d->converging);
    CHECK(d->can_write);

    // Sensors: reported values that are not controls, in server order (D-119).
    REQUIRE(d->fields.size() == 2);
    CHECK(d->fields[0].id == "run");
    CHECK(d->fields[0].label == "Run");
    CHECK(d->fields[0].display == "Yes");
    CHECK(d->fields[1].display == "auto");
    CHECK(d->hidden_fields == 0);
    CHECK(field(*d, "spindle_speed_setpoint_rpm") == nullptr);

    // Controls: one per allowed property, in the allowlist's order (D-117).
    REQUIRE(d->controls.size() == 2);
    const DeviceControl& rpm = d->controls[0];
    CHECK(rpm.property == "spindle_speed_setpoint_rpm");
    CHECK(rpm.label == "Spindle speed setpoint");
    CHECK(rpm.kind == ControlKind::Number);
    CHECK(rpm.rule.type == FieldType::Integer);
    CHECK(rpm.rule.minimum == 800.0);
    CHECK(rpm.rule.maximum == 3000.0);
    CHECK(rpm.rule.unit == "rpm");
    CHECK(rpm.reported == FieldValue{std::int64_t{1500}});
    CHECK(rpm.desired == FieldValue{std::int64_t{1800}});
    CHECK(rpm.state == PropertyState::Pending);
    CHECK(rpm.display == "1500 -> 1800 rpm");
    CHECK_FALSE(rpm.invalid_reason);
    const DeviceControl& coolant = d->controls[1];
    CHECK(coolant.kind == ControlKind::Toggle);
    CHECK(coolant.display == "Yes");
    CHECK(coolant.state == PropertyState::NoneDesired);
    CHECK_FALSE(coolant.desired);
}

TEST_CASE("twin status: controls from allowed rules") {
    const char* allowed =
        R"("allowed": {"spindle_speed_setpoint_rpm": {"type": "integer", "min": 800, "max": 3000, "unit": "rpm"},
              "coolant_on": {"type": "boolean"}})";
    std::string body = replace(kStatus, allowed, R"("allowed": {
        "mode": {"type": "string", "enum": ["auto", "manual", "maintenance"], "description": "Operating mode."},
        "label": {"type": "string", "max_length": 4},
        "feed_override_pct": {"type": "integer", "min": 50, "max": 120, "unit": "%"},
        "speed": {"type": "integer", "enum": [1, 2, 3]},
        "rpm": {"type": "integer"},
        "Bad Key": {"type": "boolean"},
        "odd": {"type": "colour"},
        "flat": 3})");
    auto d = parse_twin_status(body, kUuid);
    REQUIRE(d.has_value());
    REQUIRE(d->controls.size() == 5); // Bad names, unknown types and non-objects are skipped.

    const DeviceControl* mode = control(*d, "mode");
    REQUIRE(mode);
    CHECK(mode->kind == ControlKind::Choice);
    REQUIRE(mode->rule.choices.size() == 3);
    CHECK(mode->rule.choices[1] == FieldValue{std::string("manual")});
    CHECK(mode->rule.description == "Operating mode.");
    CHECK(mode->display == "auto");
    // "mode" is a control, so it is no longer a field.
    CHECK(field(*d, "mode") == nullptr);

    const DeviceControl* label = control(*d, "label");
    REQUIRE(label);
    CHECK(label->kind == ControlKind::NotEditable);
    CHECK(label->not_editable_reason == "Text input not supported");
    CHECK(label->rule.max_length == 4);
    CHECK(label->display == "-"); // Never reported.

    const DeviceControl* feed = control(*d, "feed_override_pct");
    REQUIRE(feed);
    CHECK(feed->label == "Feed override");
    CHECK(feed->display == "- %");

    const DeviceControl* speed = control(*d, "speed");
    REQUIRE(speed);
    CHECK(speed->kind == ControlKind::Choice);
    CHECK(speed->rule.choices[0] == FieldValue{std::int64_t{1}});

    const DeviceControl* rpm = control(*d, "rpm");
    REQUIRE(rpm);
    CHECK(rpm->not_editable_reason == "No range");

    // The spindle and coolant are no longer allowed: they are fields again.
    CHECK(field(*d, "spindle_speed_setpoint_rpm"));
    CHECK(field(*d, "coolant_on"));
}

TEST_CASE("twin status: at most 32 controls") {
    std::string rules;
    for (int i = 0; i < 40; ++i) {
        rules += (i ? ", " : "") + std::string(R"("p)") + std::to_string(i) + R"(": {"type": "boolean"})";
    }
    std::string body = replace(
        kStatus,
        R"("allowed": {"spindle_speed_setpoint_rpm": {"type": "integer", "min": 800, "max": 3000, "unit": "rpm"},
              "coolant_on": {"type": "boolean"}})",
        "\"allowed\": {" + rules + "}");
    auto d = parse_twin_status(body, kUuid);
    REQUIRE(d.has_value());
    CHECK(d->controls.size() == kMaxControls);
    CHECK(d->controls.back().property == "p31");
}

TEST_CASE("twin status: sensors put alarms and invalid values first, show 24 and count the rest") {
    std::string reported;
    for (int i = 0; i < 30; ++i) {
        reported += "\"s" + std::to_string(i) + "\": " + std::to_string(i) + ", ";
    }
    reported += R"("alarm_code": "TWF", "alarm_text": "", "blob": [1], )";
    std::string body = replace(kStatus, R"("reported": {"run": true, "mode": "auto",)",
                               "\"reported\": {" + reported + R"("run": true, "mode": "auto",)");
    auto d = parse_twin_status(body, kUuid);
    REQUIRE(d.has_value());
    REQUIRE(d->fields.size() == kMaxFieldsShown);
    CHECK(d->fields[0].id == "alarm_code");
    CHECK(d->fields[0].alarm);
    CHECK(d->fields[1].id == "blob"); // Invalid: an array.
    CHECK_FALSE(d->fields[1].valid());
    CHECK(d->fields[2].id == "s0");
    // 30 + 3 + run + mode = 35 sensors (the spindle and coolant are controls).
    CHECK(d->hidden_fields == 35 - kMaxFieldsShown);

    // At most 64 reported keys are read.
    std::string many;
    for (int i = 0; i < 100; ++i) {
        many += "\"m" + std::to_string(i) + "\": 1, ";
    }
    body = replace(kStatus, R"("reported": {"run": true, "mode": "auto",)",
                   "\"reported\": {" + many + R"("run": true, "mode": "auto",)");
    d = parse_twin_status(body, kUuid);
    REQUIRE(d.has_value());
    CHECK(d->fields.size() + d->hidden_fields == kMaxFieldsRead);
}

TEST_CASE("twin status: severity from property states") {
    auto state_of = [](const char* properties) {
        std::string body =
            replace(kStatus,
                    R"([{"property": "spindle_speed_setpoint_rpm", "desired": 1800, "reported": 1500,
                  "has_reported": true, "state": "pending", "pending_seconds": 12.4}])",
                    properties);
        auto d = parse_twin_status(body, kUuid);
        REQUIRE(d.has_value());
        return d->status;
    };
    auto s = state_of("[]");
    CHECK(s.code == "in_sync");
    CHECK(s.severity == Severity::Normal);
    CHECK(s.label == "In sync");
    s = state_of(R"([{"property": "a", "state": "converged"}, {"property": "b", "state": "pending"},
                     {"property": "c", "state": "unconfirmed"}])");
    CHECK(s.code == "unconfirmed");
    CHECK(s.severity == Severity::Warning);
    CHECK(s.label == "Unconfirmed");
    s = state_of(R"([{"property": "a", "state": "converged"}])");
    CHECK(s.severity == Severity::Normal);
    s = state_of(R"([{"property": "a", "state": "melting"}])");
    CHECK(s.severity == Severity::Unknown);
    CHECK(s.label == "Unknown state");
}

TEST_CASE("twin status: read-only twin, odd values") {
    std::string ro = replace(kStatus, R"("can_write": true)", R"("can_write": false)");
    auto d = parse_twin_status(ro, kUuid);
    REQUIRE(d.has_value());
    CHECK_FALSE(d->can_write);
    CHECK(d->controls.size() == 2); // Still shown, not editable (spec 10.2).

    // A reported value outside the rule makes the control's value invalid.
    std::string out = replace(kStatus, R"("spindle_speed_setpoint_rpm": 1500, "coolant_on")",
                              R"("spindle_speed_setpoint_rpm": 9000, "coolant_on")");
    d = parse_twin_status(out, kUuid);
    REQUIRE(d.has_value());
    CHECK(control(*d, "spindle_speed_setpoint_rpm")->invalid_reason == "Out of range");

    // Objects and arrays are not displayable; keys that are not codes are skipped.
    std::string odd = replace(kStatus, R"("run": true,)",
                              R"("run": {"x": 1}, "Bad Key": 1, "load": 0.25, "Axis_X": 2, "_raw": 3,)");
    d = parse_twin_status(odd, kUuid);
    REQUIRE(d.has_value());
    CHECK_FALSE(field(*d, "run")->valid());
    CHECK(field(*d, "Bad Key") == nullptr);
    // Twin API property names may have capitals and a leading underscore.
    REQUIRE(field(*d, "Axis_X"));
    CHECK(field(*d, "Axis_X")->label == "Axis X");
    CHECK(field(*d, "_raw"));
    CHECK(field(*d, "load")->display == "0.25");
    CHECK(field(*d, "load")->type == FieldType::Float);

    // A desired value that was never reported, on a property that is not a control.
    std::string desired_only = replace(kStatus, R"("desired": {"spindle_speed_setpoint_rpm": 1800})",
                                       R"("desired": {"spindle_speed_setpoint_rpm": 1800, "fan_on": true})");
    d = parse_twin_status(desired_only, kUuid);
    REQUIRE(d.has_value());
    REQUIRE(field(*d, "fan_on"));
    CHECK(field(*d, "fan_on")->display == "- -> Yes");
}

TEST_CASE("twin status: nullable top-level fields") {
    std::string nulls = replace(kStatus, R"("name": "cnc-mill-01", "board_type": "gateway",
  "profile": "cnc_mill", "revision": 412,)",
                                R"("name": null, "board_type": null, "profile": null, "revision": null,)");
    auto d = parse_twin_status(nulls, kUuid);
    REQUIRE(d.has_value());
    CHECK(d->version == 0);
    CHECK_FALSE(d->name);
    CHECK(d->controls.size() == 2); // Controls come from `allowed`, not the profile.

    // pending_seconds may be null; confirm_timeout is a number.
    std::string ages = replace(kStatus, R"("pending_seconds": 12.4)", R"("pending_seconds": null)");
    CHECK(parse_twin_status(ages, kUuid));
    CHECK_FALSE(
        parse_twin_status(replace(kStatus, R"("confirm_timeout": 60)", R"("confirm_timeout": "60")"), kUuid));
}

TEST_CASE("twin status: converging only while a value is pending") {
    auto converging = [](const char* properties) {
        std::string body =
            replace(kStatus,
                    R"([{"property": "spindle_speed_setpoint_rpm", "desired": 1800, "reported": 1500,
                  "has_reported": true, "state": "pending", "pending_seconds": 12.4}])",
                    properties);
        auto d = parse_twin_status(body, kUuid);
        REQUIRE(d.has_value());
        return d->converging;
    };
    CHECK_FALSE(converging("[]"));
    CHECK_FALSE(converging(R"([{"property": "a", "state": "converged"}])"));
    CHECK_FALSE(converging(R"([{"property": "a", "state": "unconfirmed"}])"));
    // The summary is "Unconfirmed", but b may still converge.
    CHECK(
        converging(R"([{"property": "a", "state": "unconfirmed"}, {"property": "b", "state": "pending"}])"));
}

TEST_CASE("twin status: rejected responses") {
    CHECK_FALSE(parse_twin_status(kStatus, "6c2d9e14-0b3a-4f7e-8d51-2a9c7e4b1f60"));
    CHECK_FALSE(parse_twin_status(replace(kStatus, R"("revision": 412)", R"("revision": "412")"), kUuid));
    CHECK_FALSE(parse_twin_status(replace(kStatus, R"("revision": 412)", R"("revision": -1)"), kUuid));
    CHECK_FALSE(parse_twin_status(replace(kStatus, R"("can_write": true)", R"("can_write": 1)"), kUuid));
    CHECK_FALSE(
        parse_twin_status(R"({"uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13", "name": "broken"})", kUuid));
    CHECK_FALSE(parse_twin_status("[]", kUuid));
}

TEST_CASE("Keystone login body") {
    auto r = parse_keystone_login(R"({"token": {"methods": ["password"],
        "user": {"id": "8f3c", "name": "glasses", "domain": {"id": "default", "name": "Default"}},
        "project": {"id": "b21e", "name": "smart-e", "domain": {"id": "default", "name": "Default"}},
        "roles": [{"id": "9fe2", "name": "member"}, {"id": "1", "name": "reader"}],
        "issued_at": "2026-12-07T14:00:00.000000Z", "expires_at": "2026-12-07T15:00:00.000000Z",
        "catalog": []}})");
    REQUIRE(r.has_value());
    CHECK(r->user_name == "glasses");
    CHECK(r->project_id == "b21e");
    CHECK(r->roles == std::vector<std::string>{"member", "reader"});
    CHECK(r->lifetime_s == 3600);
    CHECK(r->expires_at == "2026-12-07T15:00:00.000000Z");

    CHECK_FALSE(parse_keystone_login(R"({"token": {"issued_at": "2026-12-07T14:00:00Z"}})"));
    CHECK_FALSE(parse_keystone_login(
        R"({"token": {"issued_at": "2026-12-07T15:00:00Z", "expires_at": "2026-12-07T14:00:00Z"}})"));
    CHECK_FALSE(parse_keystone_login("{}"));
}

TEST_CASE("S4T health and errors") {
    CHECK(parse_s4t_health(
        R"({"ok": true, "audit_queue": true, "writes": 12, "records": 14, "record_failures": 0})"));
    CHECK(parse_s4t_health(R"({"ok": true})"));
    CHECK_FALSE(parse_s4t_health(R"({"ok": false})"));
    CHECK_FALSE(parse_s4t_health(R"({"ok": "true"})"));
    CHECK_FALSE(parse_s4t_health(R"({"status": "ok"})"));
    CHECK_FALSE(parse_s4t_health("ok"));

    CHECK(parse_s4t_error(R"({"error": "no twin for this board"})") == "no twin for this board");
    CHECK(parse_s4t_error(R"({"error": {"code": 401, "title": "Unauthorized", "message": "Nope."}})") ==
          "Nope.");
    CHECK_FALSE(parse_s4t_error(R"({"detail": "x"})"));
    CHECK_FALSE(parse_s4t_error("<html>"));

    auto r = parse_s4t_refusal(R"({"error": "refused", "details": {
        "spindle_speed_setpoint_rpm": "must be at most 3000", "mode": "not allowed"}})");
    REQUIRE(r.has_value());
    CHECK(r->message == "Refused: spindle_speed_setpoint_rpm must be at most 3000");
    CHECK(r->detail == "spindle_speed_setpoint_rpm: must be at most 3000; mode: not allowed");
    CHECK_FALSE(parse_s4t_refusal(R"({"error": "refused"})"));
    CHECK_FALSE(parse_s4t_refusal(R"({"error": "refused", "details": {}})"));
    CHECK_FALSE(parse_s4t_refusal("not json"));
}

TEST_CASE("S4T write results") {
    ActionInvocation inv;
    inv.device_id = kUuid;
    inv.property = "coolant_on";
    inv.value = false;
    inv.client_request_id = "018fa7d4-8fd4-7b50-a386-71df1ee5513d";
    const char* kWritten = R"({"ok": true, "correlation_id": "6b1e0f3a-2c4d-4e8f-9a1b-3c5d7e9f1a2b",
                              "properties": {"coolant_on": false}})";
    auto a = parse_desired_result(kWritten, inv);
    REQUIRE(a.has_value());
    CHECK(a->client_request_id == inv.client_request_id);
    CHECK(a->device_id == kUuid);
    CHECK_FALSE(a->device_name);
    CHECK(a->property == "coolant_on");
    CHECK(a->result == ActionResultKind::Accepted);
    CHECK(a->correlation_id == "6b1e0f3a-2c4d-4e8f-9a1b-3c5d7e9f1a2b");
    CHECK(a->status_label == "Waiting for the device");

    CHECK_FALSE(parse_desired_result(R"({"ok": false, "correlation_id": "x", "properties": {}})", inv));
    CHECK_FALSE(parse_desired_result(R"({"ok": true, "properties": {}})", inv));
    CHECK_FALSE(parse_desired_result(R"({"ok": true, "correlation_id": "x"})", inv));
    CHECK_FALSE(parse_desired_result(kStatus, inv));

    inv.property = "spindle_speed_setpoint_rpm";
    inv.value.reset();
    auto c = parse_clear_result(
        R"({"ok": true, "correlation_id": "c-1", "property": "spindle_speed_setpoint_rpm"})", inv);
    REQUIRE(c.has_value());
    CHECK(c->result == ActionResultKind::Completed);
    CHECK(c->correlation_id == "c-1");
    CHECK(c->status_label == "Withdrawn");
    CHECK_FALSE(parse_clear_result(R"({"ok": true, "correlation_id": "c-1", "property": "fan_on"})", inv));
    CHECK_FALSE(parse_clear_result(R"({"ok": true, "property": "spindle_speed_setpoint_rpm"})", inv));
}
