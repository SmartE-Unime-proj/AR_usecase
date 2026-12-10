#include "app/scene_builder.hpp"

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
    DeviceField temp{
        "temperature", "Temperature", FieldType::Float, FieldValue{28.4}, "28.4 C", 0.0, 80.0, {}};
    DeviceField bad{"pressure", "Pressure", FieldType::Integer, std::nullopt, "", {}, {}, "out of range"};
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

TEST_CASE("without a token: unavailable rings, no panels, and a global indicator") {
    Fixture f;
    f.in.auth = AuthState::Missing;
    f.view({DeviceViewState::Unavailable, nullptr, "", "Not authenticated", false});
    Scene s = f.build();
    CHECK(s.rings[0].warning);
    CHECK_FALSE(s.panel);
    const SceneNotification status = required(s.connection_status);
    CHECK(status.text.find("BEASTTAGXR_TOKEN") != std::string::npos);
}

TEST_CASE("Keystone login: credential hints, and data stays visible while logging in again") {
    Fixture f;
    f.in.keystone = true;
    f.in.auth = AuthState::Missing;
    f.view({DeviceViewState::Unavailable, nullptr, "", "Not authenticated", false});
    CHECK(required(f.build().connection_status).text.find("BEASTTAGXR_USERNAME") != std::string::npos);

    f.in.auth = AuthState::Rejected;
    CHECK(required(f.build().connection_status).text.find("Login rejected") != std::string::npos);

    Fixture g;
    g.live();
    g.in.keystone = true;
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

void add_actions(Device& d) {
    d.actions = {
        {"act-1", "test.start", "Start test", ActionKind::Command, true, std::nullopt, 42, {}},
        {"act-2", "alarm.ack", "Acknowledge", ActionKind::Acknowledge, true, std::nullopt, 42, {}},
        {"act-3", "power.off", "Power off", ActionKind::Command, false, "Running", 42, {}},
    };
}

} // namespace

TEST_CASE("a live panel lists the actions with the highlight and kinds") {
    Fixture f;
    add_actions(f.device);
    f.live();
    f.in.highlighted_action = 1;
    const ScenePanel panel = required(f.build().panel);
    REQUIRE(panel.actions.size() == 3);
    CHECK(panel.actions[0].label == "Start test");
    CHECK(panel.actions[0].command);
    CHECK_FALSE(panel.actions[0].highlighted);
    CHECK(panel.actions[1].highlighted);
    CHECK_FALSE(panel.actions[1].command);
    CHECK(panel.actions[1].enabled);
    CHECK(panel.actions[1].detail.empty());
    CHECK_FALSE(panel.actions[2].enabled);
    CHECK(panel.actions[2].detail == "Running");
    CHECK(panel.footer.find("Enter") != std::string::npos);
}

TEST_CASE("a panel without actions has no menu hint") {
    Fixture f;
    f.live();
    const ScenePanel panel = required(f.build().panel);
    CHECK(panel.actions.empty());
    CHECK(panel.footer.find("Enter") == std::string::npos);
}

TEST_CASE("the invocation state is shown on its action row") {
    Fixture f;
    add_actions(f.device);
    f.live();
    f.in.highlighted_action = 0;

    f.in.invocation = InvocationView{InvocationState::Pending, "act-1", std::nullopt, "", false};
    ScenePanel panel = required(f.build().panel);
    CHECK(panel.actions[0].detail == "Sending...");
    CHECK(panel.actions[1].detail.empty());

    f.in.invocation =
        InvocationView{InvocationState::Succeeded, "act-2", ActionResultKind::Accepted, "Starting", false};
    panel = required(f.build().panel);
    CHECK(panel.actions[0].detail.empty());
    CHECK(panel.actions[1].detail == "Accepted: Starting");

    // A newer invocation result replaces the disabled reason.
    f.in.invocation = InvocationView{InvocationState::Failed, "act-3", std::nullopt, "Disabled", false};
    panel = required(f.build().panel);
    CHECK(panel.actions[2].detail == "Failed: Disabled");

    f.in.invocation = InvocationView{InvocationState::Unknown, "act-1", std::nullopt, "", true};
    panel = required(f.build().panel);
    CHECK(panel.actions[0].detail == "Unknown outcome - Enter to retry");
    CHECK_FALSE(same_rgb(panel.actions[0].detail_color, panel.actions[1].detail_color));
}

TEST_CASE("unavailable panels show no actions") {
    Fixture f;
    add_actions(f.device);
    f.view({DeviceViewState::Unavailable, nullptr, "device-91", "Device not found", false});
    f.in.highlighted_action = 0;
    CHECK(required(f.build().panel).actions.empty());
}
