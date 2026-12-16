#include "app/scene_builder.hpp"

#include "actions/controls.hpp"

#include <doctest/doctest.h>

#include <string>

using namespace btxr;

namespace {

MarkerId tag() {
    return {"building-a", "tag36h11", 7};
}

// REQUIRE stops the test case; value_or keeps the access checked.
template <typename T>
T required(const std::optional<T>& o) {
    REQUIRE(o.has_value());
    return o.value_or(T{});
}

Track centered_track() {
    Track t;
    t.id = tag();
    t.center_norm = {0.5, 0.5};
    t.center_px = {320, 240};
    t.confirmed = true;
    t.present = true;
    return t;
}

Device laser_cutter() {
    Device d;
    d.device_id = "device-91";
    d.version = 42;
    d.name = "Laser Cutter";
    d.status = {"available", Severity::Warning, "Hot"};
    DeviceField temp{"temperature", "Temperature", FieldType::Float, FieldValue{28.4}, "28.4 C", {}, false};
    DeviceField bad{"pressure", "Pressure", FieldType::Integer, std::nullopt, "", "out of range", false};
    d.fields = {temp, bad};
    d.updated_at = "2026-11-09T11:40:00Z";
    return d;
}

struct Fixture {
    Track track = centered_track();
    Device device = laser_cutter();
    SceneInputs in;

    Fixture() {
        in.tracks = {&track};
        in.selection.selected = tag();
        in.selection.panel_open = true;
        in.auth = AuthState::Active;
    }

    void view(DeviceView v) { in.devices[tag()] = std::move(v); }
    void live(bool refreshing = false) {
        view({DeviceViewState::Live, &device, device.device_id, "", refreshing});
    }
    Scene build() const { return build_scene(in); }
};

bool same_rgb(Color a, Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

} // namespace

TEST_CASE("live device: severity-colored ring and a read-only panel") {
    Fixture f;
    f.live();
    Scene s = f.build();
    REQUIRE(s.rings.size() == 1);
    CHECK(same_rgb(s.rings[0].color, severity_color(Severity::Warning)));
    CHECK(s.rings[0].color.a == 1.0f);
    CHECK_FALSE(s.rings[0].warning);

    const ScenePanel panel = required(s.panel);
    CHECK(panel.title == "Laser Cutter");
    CHECK(panel.identity.find("building-a / tag36h11 / 7") != std::string::npos);
    CHECK(panel.identity.find("device-91") != std::string::npos);
    CHECK(panel.status == "Hot"); // Color is never the only signal (spec 5.7).
    CHECK(same_rgb(panel.accent, severity_color(Severity::Warning)));
    REQUIRE(panel.fields.size() == 2);
    CHECK(panel.fields[0].label == "Temperature");
    CHECK(panel.fields[0].value == "28.4 C");
    CHECK_FALSE(panel.fields[0].invalid);
    CHECK(panel.fields[1].label == "Pressure");
    CHECK(panel.fields[1].value == "Invalid");
    CHECK(panel.fields[1].invalid);
    CHECK(panel.footer.find("2026-11-09 11:40:00Z") != std::string::npos);
    CHECK(s.leader_from);
    CHECK_FALSE(s.connection_status);
}

TEST_CASE("live device without a name is titled with the tag id") {
    Fixture f;
    f.device.name.reset();
    f.device.updated_at.reset();
    f.live(true);
    Scene s = f.build();
    const ScenePanel panel = required(s.panel);
    CHECK(panel.title == "Tag 7");
    CHECK(panel.footer.find("Refreshing") != std::string::npos);
}

TEST_CASE("loading: pulsing neutral ring and no panel even after dwell") {
    Fixture f;
    f.view({DeviceViewState::Loading, nullptr, "", "", false});
    bool dimmed = false;
    for (int step = 0; step < 20; ++step) {
        f.in.time_s = step * 0.1;
        Scene s = f.build();
        REQUIRE(s.rings.size() == 1);
        CHECK(same_rgb(s.rings[0].color, severity_color(Severity::Unknown)));
        dimmed = dimmed || s.rings[0].color.a < 0.9f;
        CHECK_FALSE(s.panel);
        CHECK_FALSE(s.leader_from);
    }
    CHECK(dimmed);
}

TEST_CASE("unavailable: warning ring and an explicit unavailable panel") {
    Fixture f;
    f.view({DeviceViewState::Unavailable, nullptr, "", "Tag 7 is not registered", false});
    Scene s = f.build();
    REQUIRE(s.rings.size() == 1);
    CHECK(s.rings[0].warning);
    CHECK(same_rgb(s.rings[0].color, severity_color(Severity::Unknown)));
    const ScenePanel panel = required(s.panel);
    CHECK(panel.title == "Tag 7");
    CHECK(panel.status == "Unavailable");
    REQUIRE(panel.fields.size() == 1);
    CHECK(panel.fields[0].value == "Tag 7 is not registered");
}

TEST_CASE("without credentials: unavailable rings, no panels, and a global indicator") {
    Fixture f;
    f.in.auth = AuthState::Missing;
    f.view({DeviceViewState::Unavailable, nullptr, "", "Not authenticated", false});
    Scene s = f.build();
    CHECK(s.rings[0].warning);
    CHECK_FALSE(s.panel);
    const SceneNotification status = required(s.connection_status);
    CHECK(status.text.find("BEASTTAGXR_USERNAME") != std::string::npos);
}

TEST_CASE("Keystone login: rejection hint, and data stays visible while logging in again") {
    Fixture f;
    f.view({DeviceViewState::Unavailable, nullptr, "", "Not authenticated", false});
    f.in.auth = AuthState::Rejected;
    CHECK(required(f.build().connection_status).text.find("Login rejected") != std::string::npos);

    Fixture g;
    g.live();
    g.in.auth = AuthState::Authenticating;
    Scene s = g.build();
    CHECK(s.panel.has_value());
    CHECK(required(s.connection_status).text.find("Logging in") != std::string::npos);
}

TEST_CASE("after an authentication rejection: no panels and a restart instruction") {
    Fixture f;
    f.in.auth = AuthState::Rejected;
    f.view({DeviceViewState::Unavailable, nullptr, "", "Authentication rejected", false});
    Scene s = f.build();
    CHECK_FALSE(s.panel);
    const SceneNotification status = required(s.connection_status);
    CHECK(status.text.find("restart") != std::string::npos);
}

TEST_CASE("lost selected live device keeps its panel with a lost indicator") {
    Fixture f;
    f.live();
    f.track.present = false;
    f.in.selection.lost = true;
    Scene s = f.build();
    const ScenePanel panel = required(s.panel);
    CHECK(panel.lost);
    CHECK(panel.status.find("LOST") != std::string::npos);
    CHECK(panel.status.find("Hot") != std::string::npos);
    CHECK(s.rings[0].lost);
}

TEST_CASE("no panel before dwell completes") {
    Fixture f;
    f.live();
    f.in.selection.panel_open = false;
    f.in.selection.dwell_progress = 0.4;
    Scene s = f.build();
    CHECK_FALSE(s.panel);
    CHECK(required(s.rings[0].dwell_progress) == doctest::Approx(0.4));
}

TEST_CASE("calibration mode shows no panel") {
    Fixture f;
    f.live();
    f.in.mode = AppMode::Calibration;
    CHECK_FALSE(f.build().panel);
}

TEST_CASE("the heartbeat dot shows server state by color") {
    Fixture f;
    auto color = [&](ServerState s) {
        f.in.server = s;
        return required(f.build().heartbeat).color;
    };
    const Color unknown = color(ServerState::Unknown);
    const Color reachable = color(ServerState::Reachable);
    const Color unreachable = color(ServerState::Unreachable);
    const Color no_token = color(ServerState::NoToken);
    const Color rejected = color(ServerState::Rejected);
    CHECK_FALSE(same_rgb(unknown, reachable));
    CHECK_FALSE(same_rgb(reachable, unreachable));
    CHECK(same_rgb(unreachable, no_token));
    CHECK_FALSE(same_rgb(unreachable, rejected));
    CHECK_FALSE(same_rgb(unknown, rejected));
}

TEST_CASE("the heartbeat pulses while frames arrive and holds still when they stop") {
    Fixture f;
    f.in.frames_fresh = true;
    f.in.time_s = 0.0;
    const double peak = required(f.build().heartbeat).intensity;
    f.in.time_s = 0.5;
    const double trough = required(f.build().heartbeat).intensity;
    CHECK(peak > trough);

    f.in.frames_fresh = false;
    f.in.time_s = 0.0;
    const double still_a = required(f.build().heartbeat).intensity;
    f.in.time_s = 0.5;
    const double still_b = required(f.build().heartbeat).intensity;
    CHECK(still_a == still_b);
    CHECK(still_a < peak);
}

TEST_CASE("the heartbeat is shown with no markers and in calibration") {
    Fixture f;
    f.in.tracks.clear();
    f.in.selection = {};
    CHECK(f.build().heartbeat);
    f.in.mode = AppMode::Calibration;
    CHECK(f.build().heartbeat);
}

TEST_CASE("the center marker sits at the mapped frame center") {
    Fixture f;
    f.in.mapping.safe_area = {0.1, 0.1, 0.8, 0.8};
    Vec2 c = required(f.build().center_marker);
    CHECK(c.x == doctest::Approx(0.5));
    CHECK(c.y == doctest::Approx(0.5));

    f.in.mapping.offset = {0.1, -0.05};
    f.in.mapping.scale = 0.8;
    c = required(f.build().center_marker);
    CHECK(c.x == doctest::Approx(0.1 + (0.5 * 0.8 + 0.1) * 0.8));
    CHECK(c.y == doctest::Approx(0.1 + (0.5 * 0.8 - 0.05) * 0.8));

    f.in.mode = AppMode::Calibration;
    CHECK(f.build().center_marker);
}

TEST_CASE("the center marker is hidden outside the safe area or when disabled") {
    Fixture f;
    f.in.mapping.offset = {0.7, 0.0};
    CHECK_FALSE(f.build().center_marker);
    f.in.mapping.offset = {0.0, 0.0};
    f.in.show_center_marker = false;
    CHECK_FALSE(f.build().center_marker);
}

TEST_CASE("safe-area style per mode and configuration") {
    Fixture f;
    CHECK(f.build().safe_area_style == SafeAreaStyle::Corners);
    f.in.show_safe_area = false;
    CHECK(f.build().safe_area_style == SafeAreaStyle::Hidden);
    f.in.mode = AppMode::Calibration;
    CHECK(f.build().safe_area_style == SafeAreaStyle::Outline);
}

TEST_CASE("calibration overlay names the adjustment target") {
    Fixture f;
    f.in.mode = AppMode::Calibration;
    auto first_line = [&] { return f.build().info_lines.at(0); };
    CHECK(first_line().find("mapping") != std::string::npos);
    f.in.calibration_target = CalibrationTarget::SafeArea;
    CHECK(first_line().find("HUD area") != std::string::npos);
    const Scene s = f.build();
    bool shows_area = false;
    for (const std::string& line : s.info_lines) {
        shows_area = shows_area || line.find("hud_safe_area") != std::string::npos;
    }
    CHECK(shows_area);
}

TEST_CASE("the demonstration camera feed is off by default") {
    Fixture f;
    CHECK_FALSE(f.build().preview);
}

TEST_CASE("the camera feed is drawn through the mapping at the configured brightness") {
    Fixture f;
    f.in.camera_feed = true;
    f.in.camera_feed_brightness = 0.8;
    f.in.mapping.scale = 0.5;
    f.in.mapping.offset = {0.1, -0.05};
    f.in.mapping.flip_x = true;
    const ScenePreview p = required(f.build().preview);
    const Vec2 a = map_to_hud({0.0, 0.0}, f.in.mapping);
    const Vec2 b = map_to_hud({1.0, 1.0}, f.in.mapping);
    CHECK(p.hud_rect.left == doctest::Approx(std::min(a.x, b.x)));
    CHECK(p.hud_rect.top == doctest::Approx(std::min(a.y, b.y)));
    CHECK(p.hud_rect.width == doctest::Approx(std::abs(b.x - a.x)));
    CHECK(p.hud_rect.height == doctest::Approx(std::abs(b.y - a.y)));
    CHECK(p.mirrored);
    CHECK(p.brightness == doctest::Approx(0.8));
}

TEST_CASE("the camera feed is hidden while frames are stale") {
    Fixture f;
    f.in.camera_feed = true;
    f.in.frames_fresh = false;
    CHECK_FALSE(f.build().preview);
}

TEST_CASE("calibration keeps its dimmed preview regardless of the camera feed") {
    Fixture f;
    f.in.mode = AppMode::Calibration;
    CHECK(required(f.build().preview).brightness == doctest::Approx(0.55));
    f.in.camera_feed = true;
    f.in.camera_feed_brightness = 1.0;
    CHECK(required(f.build().preview).brightness == doctest::Approx(0.55));
}

namespace {

DeviceControl make_control(std::string property, ControlRule rule, std::optional<FieldValue> reported,
                           std::optional<FieldValue> desired = std::nullopt) {
    DeviceControl c;
    c.property = std::move(property);
    c.label = control_label(c.property, rule.unit);
    c.kind = control_kind(rule);
    c.not_editable_reason = not_editable_reason(rule);
    c.reported = std::move(reported);
    c.desired = std::move(desired);
    c.display = c.reported ? format_value(*c.reported, rule.unit) : "-";
    c.rule = std::move(rule);
    return c;
}

// A mill with a spindle (800-3000 rpm), a mode choice, coolant and a label.
void add_controls(Device& d) {
    ControlRule rpm;
    rpm.type = FieldType::Integer;
    rpm.minimum = 800;
    rpm.maximum = 3000;
    rpm.unit = "rpm";
    rpm.description = "Spindle speed setpoint.";
    ControlRule mode;
    mode.type = FieldType::String;
    mode.choices = {std::string("auto"), std::string("manual")};
    ControlRule flag;
    flag.type = FieldType::Boolean;
    ControlRule text;
    text.type = FieldType::String;
    d.can_write = true;
    d.controls = {make_control("spindle_speed_setpoint_rpm", rpm, std::int64_t{1500}),
                  make_control("mode", mode, std::string("auto")), make_control("coolant_on", flag, true),
                  make_control("label", text, std::string("A1"))};
}

} // namespace

TEST_CASE("a live panel lists the controls with the highlight and a hint line (spec 10.1)") {
    Fixture f;
    add_controls(f.device);
    f.live();
    ControlPanel panel_state;
    panel_state.sync(f.device);
    f.in.controls = &panel_state;
    const ScenePanel panel = required(f.build().panel);
    REQUIRE(panel.controls.size() == 4);
    CHECK(panel.controls[0].label == "Spindle speed setpoint");
    CHECK(panel.controls[0].value == "1500 rpm");
    CHECK(panel.controls[0].highlighted);
    CHECK(panel.controls[0].editable);
    CHECK_FALSE(panel.controls[0].draft);
    CHECK_FALSE(panel.controls[1].highlighted);
    CHECK_FALSE(panel.controls[3].editable); // Text input is not supported.
    CHECK(panel.hint == "Spindle speed setpoint. 800-3000 rpm, step 50");
    CHECK(panel.controls_note.empty());
    CHECK(panel.controls_position.empty()); // No scrolling with four rows.
    CHECK_FALSE(panel.more_above);
    CHECK_FALSE(panel.more_below);
    CHECK(panel.footer.find("Left/Right") != std::string::npos);
    CHECK(panel.footer.find("Esc") != std::string::npos);
}

TEST_CASE("hint lines per control kind") {
    Fixture f;
    add_controls(f.device);
    f.live();
    ControlPanel panel_state;
    panel_state.sync(f.device);
    f.in.controls = &panel_state;
    panel_state.next();
    CHECK(required(f.build().panel).hint == "auto / manual");
    panel_state.next();
    CHECK(required(f.build().panel).hint == "Yes / No");
    panel_state.next();
    CHECK(required(f.build().panel).hint == "Text input not supported");
}

TEST_CASE("drafts are shown on their rows in a distinct style, wherever the highlight is") {
    Fixture f;
    add_controls(f.device);
    f.live();
    ControlPanel panel_state;
    panel_state.sync(f.device);
    panel_state.adjust(f.device, +1, false); // spindle 1550
    panel_state.next();
    f.in.controls = &panel_state;
    const ScenePanel panel = required(f.build().panel);
    CHECK(panel.controls[0].draft);
    CHECK(panel.controls[0].value == "[1550 rpm]");
    CHECK_FALSE(panel.controls[0].highlighted);
    CHECK(panel.controls[1].highlighted);
    CHECK_FALSE(panel.controls[1].draft);
}

TEST_CASE("a draft on the highlighted row shows the current value in the hint") {
    Fixture f;
    add_controls(f.device);
    f.device.controls[0].display = "1500 -> 1800 rpm";
    f.device.controls[0].desired = std::int64_t{1800};
    f.live();
    ControlPanel panel_state;
    panel_state.sync(f.device);
    panel_state.adjust(f.device, +1, false); // 1850, from the desired value
    f.in.controls = &panel_state;
    const ScenePanel panel = required(f.build().panel);
    CHECK(panel.controls[0].value == "[1850 rpm]");
    CHECK(panel.hint == "Now 1500 -> 1800 rpm. Enter: send");
}

TEST_CASE("a read-only twin shows its controls, not editable, with a note") {
    Fixture f;
    add_controls(f.device);
    f.device.can_write = false;
    f.live();
    ControlPanel panel_state;
    panel_state.sync(f.device);
    f.in.controls = &panel_state;
    const ScenePanel panel = required(f.build().panel);
    CHECK(panel.controls_note == "Read-only");
    for (const SceneControl& c : panel.controls) {
        CHECK_FALSE(c.editable);
    }
    CHECK(panel.footer.find("Left/Right") == std::string::npos);
}

TEST_CASE("six rows are visible; marks and a position show the rest") {
    Fixture f;
    ControlRule flag;
    flag.type = FieldType::Boolean;
    f.device.can_write = true;
    for (int i = 0; i < 9; ++i) {
        f.device.controls.push_back(make_control("p" + std::to_string(i), flag, false));
    }
    f.live();
    ControlPanel panel_state;
    panel_state.sync(f.device);
    f.in.controls = &panel_state;
    ScenePanel panel = required(f.build().panel);
    REQUIRE(panel.controls.size() == ControlPanel::kVisibleRows);
    CHECK_FALSE(panel.more_above);
    CHECK(panel.more_below);
    CHECK(panel.controls_position == "1/9");
    for (int i = 0; i < 7; ++i) {
        panel_state.next();
    }
    panel = required(f.build().panel);
    CHECK(panel.controls_position == "8/9");
    CHECK(panel.more_above);
    CHECK(panel.more_below);
    CHECK(panel.controls[0].label == "P2");
    CHECK(panel.controls[5].highlighted);
}

TEST_CASE("the write state is shown on its control row") {
    Fixture f;
    add_controls(f.device);
    f.live();
    ControlPanel panel_state;
    panel_state.sync(f.device);
    f.in.controls = &panel_state;
    f.in.writes["mode"] = WriteView{WriteState::Pending, false, std::nullopt, "", false};
    f.in.writes["coolant_on"] = WriteView{WriteState::Unknown, false, std::nullopt, "", true};
    ScenePanel panel = required(f.build().panel);
    CHECK(panel.controls[0].detail.empty());
    CHECK(panel.controls[1].detail == "Sending...");
    CHECK(panel.controls[2].detail == "Unknown outcome - Enter to retry");
    CHECK_FALSE(same_rgb(panel.controls[1].detail_color, panel.controls[2].detail_color));
}

TEST_CASE("a panel without controls has no control hints") {
    Fixture f;
    f.live();
    const ScenePanel panel = required(f.build().panel);
    CHECK(panel.controls.empty());
    CHECK(panel.hint.empty());
    CHECK(panel.footer.find("Enter") == std::string::npos);
}

TEST_CASE("unavailable panels show no controls") {
    Fixture f;
    add_controls(f.device);
    f.view({DeviceViewState::Unavailable, nullptr, "device-91", "Device not found", false});
    ControlPanel panel_state;
    f.in.controls = &panel_state;
    CHECK(required(f.build().panel).controls.empty());
}

TEST_CASE("sensors: alarms are flagged, two columns past eight, and a +N more line (D-119)") {
    Fixture f;
    f.device.fields.clear();
    DeviceField alarm{"alarm_code", "Alarm code", FieldType::String, FieldValue{std::string("TWF")}, "TWF",
                      {},           true};
    f.device.fields.push_back(alarm);
    for (int i = 0; i < 8; ++i) {
        f.device.fields.push_back(
            {"s" + std::to_string(i), "S", FieldType::Integer, FieldValue{std::int64_t{i}}, "1", {}, false});
    }
    f.device.hidden_fields = 11;
    f.live();
    ScenePanel panel = required(f.build().panel);
    REQUIRE(panel.fields.size() == 9);
    CHECK(panel.fields[0].alarm);
    CHECK_FALSE(panel.fields[1].alarm);
    CHECK(panel.two_columns);
    CHECK(panel.more_fields == "+11 more");

    f.device.fields.resize(8);
    f.device.hidden_fields = 0;
    panel = required(f.build().panel);
    CHECK_FALSE(panel.two_columns);
    CHECK(panel.more_fields.empty());
}

TEST_CASE("the selected ring shows the edit lock (spec 8.6)") {
    Fixture f;
    f.live();
    CHECK_FALSE(f.build().rings[0].locked);
    f.in.selection.locked = true;
    CHECK(f.build().rings[0].locked);
}
