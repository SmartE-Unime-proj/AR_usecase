#include "network/s4t_schema.hpp"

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

S4tActionProfiles cnc_presets() {
    S4tActionProfiles p;
    p["cnc_mill"] = {
        {"coolant.off", "Coolant off", ActionKind::Command, {{"coolant_on", false}}},
        {"spindle.max",
         "Spindle 3000 rpm",
         ActionKind::Command,
         {{"spindle_speed_setpoint_rpm", std::int64_t{3000}}}},
        {"spindle.over",
         "Spindle 5000 rpm",
         ActionKind::Command,
         {{"spindle_speed_setpoint_rpm", std::int64_t{5000}}}},
        {"mode.manual", "Manual mode", ActionKind::Command, {{"mode", std::string("manual")}}},
    };
    return p;
}

const DeviceField* field(const Device& d, const std::string& id) {
    for (const auto& f : d.fields) {
        if (f.id == id) {
            return &f;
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
    auto d = parse_twin_status(kStatus, kUuid, cnc_presets());
    REQUIRE(d.has_value());
    CHECK(d->device_id == kUuid);
    CHECK(d->version == 412);
    CHECK(d->name == "cnc-mill-01");
    CHECK(d->status.code == "pending");
    CHECK(d->status.severity == Severity::Info);
    CHECK(d->status.label == "Pending");
    CHECK(d->converging);

    // Reported values in server order, then desired-only ones.
    REQUIRE(d->fields.size() == 4);
    CHECK(d->fields[0].id == "run");
    CHECK(d->fields[0].label == "Run");
    CHECK(d->fields[0].display == "Yes");
    CHECK(d->fields[1].display == "auto");
    const DeviceField* rpm = field(*d, "spindle_speed_setpoint_rpm");
    REQUIRE(rpm);
    CHECK(rpm->label == "Spindle speed setpoint rpm");
    CHECK(rpm->type == FieldType::Integer);
    CHECK(std::get<std::int64_t>(*rpm->value) == 1500);
    CHECK(rpm->display == "1500 -> 1800 rpm");
    CHECK(rpm->minimum == 800.0);
    CHECK(rpm->maximum == 3000.0);
    CHECK(rpm->valid());

    REQUIRE(d->actions.size() == 4);
    const DeviceAction& off = d->actions[0];
    CHECK(off.action_instance_id == "coolant.off");
    CHECK(off.action_id == "coolant.off");
    CHECK(off.label == "Coolant off");
    CHECK(off.kind == ActionKind::Command);
    CHECK(off.enabled);
    CHECK(off.expected_device_version == 412);
    CHECK(off.payload == R"({"properties":{"coolant_on":false}})");
    CHECK_FALSE(off.clear_property);
    CHECK(d->actions[1].enabled);
    CHECK_FALSE(d->actions[2].enabled);
    CHECK(d->actions[2].disabled_reason == "Out of range: spindle_speed_setpoint_rpm");
    CHECK_FALSE(d->actions[3].enabled);
    CHECK(d->actions[3].disabled_reason == "Not allowed: mode");
}

TEST_CASE("twin status: severity from property states") {
    auto state_of = [](const char* properties) {
        std::string body =
            replace(kStatus,
                    R"([{"property": "spindle_speed_setpoint_rpm", "desired": 1800, "reported": 1500,
                  "has_reported": true, "state": "pending", "pending_seconds": 12.4}])",
                    properties);
        auto d = parse_twin_status(body, kUuid, {});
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

TEST_CASE("twin status: read-only twin, missing profile, odd values") {
    std::string ro = replace(kStatus, R"("can_write": true)", R"("can_write": false)");
    auto d = parse_twin_status(ro, kUuid, cnc_presets());
    REQUIRE(d.has_value());
    REQUIRE_FALSE(d->actions.empty());
    CHECK_FALSE(d->actions[0].enabled);
    CHECK(d->actions[0].disabled_reason == "Read-only twin");

    // No presets for the profile: no actions.
    d = parse_twin_status(kStatus, kUuid, {});
    REQUIRE(d.has_value());
    CHECK(d->actions.empty());

    // A reported value outside the allowlist range is an invalid field.
    std::string out = replace(kStatus, R"("spindle_speed_setpoint_rpm": 1500, "coolant_on")",
                              R"("spindle_speed_setpoint_rpm": 9000, "coolant_on")");
    d = parse_twin_status(out, kUuid, {});
    REQUIRE(d.has_value());
    CHECK_FALSE(field(*d, "spindle_speed_setpoint_rpm")->valid());

    // Objects and arrays are not displayable; keys that are not codes are skipped.
    std::string odd = replace(kStatus, R"("run": true,)",
                              R"("run": {"x": 1}, "Bad Key": 1, "load": 0.25, "Axis_X": 2, "_raw": 3,)");
    d = parse_twin_status(odd, kUuid, {});
    REQUIRE(d.has_value());
    CHECK_FALSE(field(*d, "run")->valid());
    CHECK(field(*d, "Bad Key") == nullptr);
    // Twin API property names may have capitals and a leading underscore.
    REQUIRE(field(*d, "Axis_X"));
    CHECK(field(*d, "Axis_X")->label == "Axis X");
    CHECK(field(*d, "_raw"));
    CHECK(field(*d, "load")->display == "0.25");
    CHECK(field(*d, "load")->type == FieldType::Float);

    // A desired value that was never reported.
    std::string desired_only = replace(kStatus, R"("desired": {"spindle_speed_setpoint_rpm": 1800})",
                                       R"("desired": {"spindle_speed_setpoint_rpm": 1800, "fan_on": true})");
    d = parse_twin_status(desired_only, kUuid, {});
    REQUIRE(d.has_value());
    REQUIRE(field(*d, "fan_on"));
    CHECK(field(*d, "fan_on")->display == "- -> Yes");
}

TEST_CASE("twin status: nullable top-level fields") {
    std::string nulls = replace(kStatus, R"("name": "cnc-mill-01", "board_type": "gateway",
  "profile": "cnc_mill", "revision": 412,)",
                                R"("name": null, "board_type": null, "profile": null, "revision": null,)");
    auto d = parse_twin_status(nulls, kUuid, cnc_presets());
    REQUIRE(d.has_value());
    CHECK(d->version == 0);
    CHECK_FALSE(d->name);
    CHECK(d->actions.empty()); // No profile, no presets.

    // pending_seconds may be null; confirm_timeout is a number.
    std::string ages = replace(kStatus, R"("pending_seconds": 12.4)", R"("pending_seconds": null)");
    CHECK(parse_twin_status(ages, kUuid, {}));
    CHECK_FALSE(parse_twin_status(replace(kStatus, R"("confirm_timeout": 60)", R"("confirm_timeout": "60")"),
                                  kUuid, {}));
}

TEST_CASE("twin status: converging only while a value is pending") {
    auto converging = [](const char* properties) {
        std::string body =
            replace(kStatus,
                    R"([{"property": "spindle_speed_setpoint_rpm", "desired": 1800, "reported": 1500,
                  "has_reported": true, "state": "pending", "pending_seconds": 12.4}])",
                    properties);
        auto d = parse_twin_status(body, kUuid, {});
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

TEST_CASE("twin status: presets against enum, max_length and types") {
    const char* allowed =
        R"("allowed": {"spindle_speed_setpoint_rpm": {"type": "integer", "min": 800, "max": 3000, "unit": "rpm"},
              "coolant_on": {"type": "boolean"}})";
    std::string body = replace(kStatus, allowed, R"("allowed": {
        "mode": {"type": "string", "enum": ["auto", "manual", "maintenance"]},
        "label": {"type": "string", "max_length": 4},
        "note": {"type": "string"},
        "feed": {"type": "number", "min": 50, "max": 120},
        "rpm": {"type": "integer"}})");
    S4tActionProfiles p;
    p["cnc_mill"] = {
        {"m.manual", "Manual", ActionKind::Command, {{"mode", std::string("manual")}}},
        {"m.turbo", "Turbo", ActionKind::Command, {{"mode", std::string("turbo")}}},
        {"l.long", "Label", ActionKind::Command, {{"label", std::string("abcde")}}},
        {"n.long", "Note", ActionKind::Command, {{"note", std::string(257, 'x')}}},
    };
    auto d = parse_twin_status(body, kUuid, p);
    REQUIRE(d.has_value());
    REQUIRE(d->actions.size() == 4);
    CHECK(d->actions[0].enabled);
    CHECK(d->actions[1].disabled_reason == "Not an allowed value: mode");
    CHECK(d->actions[2].disabled_reason == "Too long: label");
    CHECK(d->actions[3].disabled_reason == "Too long: note"); // max_length defaults to 256.

    p["cnc_mill"] = {
        {"f.int", "Feed 100", ActionKind::Command, {{"feed", std::int64_t{100}}}}, // An integer is a number.
        {"f.bool", "Feed on", ActionKind::Command, {{"feed", true}}},              // A boolean is not.
        {"r.float", "Rpm 1.5", ActionKind::Command, {{"rpm", 1.5}}},
    };
    d = parse_twin_status(body, kUuid, p);
    REQUIRE(d.has_value());
    REQUIRE(d->actions.size() == 3);
    CHECK(d->actions[0].enabled);
    CHECK(d->actions[1].disabled_reason == "Wrong type: feed");
    CHECK(d->actions[2].disabled_reason == "Wrong type: rpm");
}

TEST_CASE("twin status: clear presets") {
    S4tActionPreset clear_rpm{"rpm.withdraw", "Withdraw speed", ActionKind::Command, {}};
    clear_rpm.clear = "spindle_speed_setpoint_rpm";
    S4tActionPreset clear_fan{"fan.withdraw", "Withdraw fan", ActionKind::Command, {}};
    clear_fan.clear = "fan_on"; // Not desired, and not on the allowlist.
    S4tActionProfiles p;
    p["cnc_mill"] = {clear_rpm, clear_fan};

    auto d = parse_twin_status(kStatus, kUuid, p);
    REQUIRE(d.has_value());
    REQUIRE(d->actions.size() == 2);
    CHECK(d->actions[0].enabled);
    CHECK(d->actions[0].clear_property == "spindle_speed_setpoint_rpm");
    CHECK(d->actions[0].payload.empty());
    CHECK_FALSE(d->actions[1].enabled);
    CHECK(d->actions[1].disabled_reason == "Nothing to withdraw");

    // Withdrawing ignores the allowlist, but needs a write role.
    std::string other = replace(kStatus, R"("desired": {"spindle_speed_setpoint_rpm": 1800})",
                                R"("desired": {"spindle_speed_setpoint_rpm": 1800, "fan_on": true})");
    d = parse_twin_status(other, kUuid, p);
    REQUIRE(d.has_value());
    CHECK(d->actions[1].enabled);
    d = parse_twin_status(replace(other, R"("can_write": true)", R"("can_write": false)"), kUuid, p);
    REQUIRE(d.has_value());
    CHECK(d->actions[1].disabled_reason == "Read-only twin");
}

TEST_CASE("twin status: rejected responses") {
    CHECK_FALSE(parse_twin_status(kStatus, "6c2d9e14-0b3a-4f7e-8d51-2a9c7e4b1f60", {}));
    CHECK_FALSE(parse_twin_status(replace(kStatus, R"("revision": 412)", R"("revision": "412")"), kUuid, {}));
    CHECK_FALSE(parse_twin_status(replace(kStatus, R"("revision": 412)", R"("revision": -1)"), kUuid, {}));
    CHECK_FALSE(parse_twin_status(replace(kStatus, R"("can_write": true)", R"("can_write": 1)"), kUuid, {}));
    CHECK_FALSE(parse_twin_status(R"({"uuid": "3f8a1c52-7d0e-4b6a-9e21-5c4d8b7a0f13", "name": "broken"})",
                                  kUuid, {}));
    CHECK_FALSE(parse_twin_status("[]", kUuid, {}));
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
    inv.action_instance_id = "coolant.off";
    inv.action_id = "coolant.off";
    inv.device_id = kUuid;
    inv.client_request_id = "018fa7d4-8fd4-7b50-a386-71df1ee5513d";
    inv.payload = R"({"properties":{"coolant_on":false}})";
    const char* kWritten = R"({"ok": true, "correlation_id": "6b1e0f3a-2c4d-4e8f-9a1b-3c5d7e9f1a2b",
                              "properties": {"coolant_on": false}})";
    auto a = parse_desired_result(kWritten, inv);
    REQUIRE(a.has_value());
    CHECK(a->client_request_id == inv.client_request_id);
    CHECK(a->device_id == kUuid);
    CHECK_FALSE(a->device_name);
    CHECK(a->action_id == "coolant.off");
    CHECK(a->result == ActionResultKind::Accepted);
    CHECK(a->correlation_id == "6b1e0f3a-2c4d-4e8f-9a1b-3c5d7e9f1a2b");
    CHECK(a->status_label == "Waiting for the device");

    CHECK_FALSE(parse_desired_result(R"({"ok": false, "correlation_id": "x", "properties": {}})", inv));
    CHECK_FALSE(parse_desired_result(R"({"ok": true, "properties": {}})", inv));
    CHECK_FALSE(parse_desired_result(R"({"ok": true, "correlation_id": "x"})", inv));
    CHECK_FALSE(parse_desired_result(kStatus, inv));

    inv.clear_property = "spindle_speed_setpoint_rpm";
    inv.payload.clear();
    auto c = parse_clear_result(
        R"({"ok": true, "correlation_id": "c-1", "property": "spindle_speed_setpoint_rpm"})", inv);
    REQUIRE(c.has_value());
    CHECK(c->result == ActionResultKind::Completed);
    CHECK(c->correlation_id == "c-1");
    CHECK(c->status_label == "Withdrawn");
    CHECK_FALSE(parse_clear_result(R"({"ok": true, "correlation_id": "c-1", "property": "fan_on"})", inv));
    CHECK_FALSE(parse_clear_result(R"({"ok": true, "property": "spindle_speed_setpoint_rpm"})", inv));
}
