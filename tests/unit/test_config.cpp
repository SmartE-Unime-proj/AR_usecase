#include "app/cli.hpp"
#include "config/config.hpp"

#include <doctest/doctest.h>

#include <array>
#include <string_view>

using namespace btxr;

TEST_CASE("defaults are valid and match the specification") {
    Config c;
    CHECK(validate(c).has_value());
    CHECK(c.detection.family == "tag36h11");
    CHECK(c.detection.confirmation_hits == 2);
    CHECK(c.detection.confirmation_window == 3);
    CHECK(c.detection.lost_grace_ms == 1000);
    CHECK(c.detection.track_expiry_ms == 500);
    CHECK(c.detection.maximum_active_markers == 5);
    CHECK(c.selection.switch_delay_ms == 1000);
    CHECK(c.selection.challenger_improvement_ratio == doctest::Approx(0.10));
    CHECK(c.selection.dwell_ms == 1000);
    CHECK(c.mapping.safe_area == Rect{0.05, 0.05, 0.90, 0.90});
    CHECK(c.hud.show_center_marker);
    CHECK(c.hud.show_safe_area);
    CHECK_FALSE(c.hud.camera_feed);
    CHECK(c.hud.camera_feed_brightness == doctest::Approx(0.8));
    CHECK(c.network.health_interval_ms == 10000);
}

TEST_CASE("JSON configuration overrides only the keys present") {
    Config c;
    auto r = apply_json_config(c, R"({
        "site_id": "building-a",
        "camera": {"device": "/dev/video2", "roi": [0.1, 0.0, 0.8, 1.0]},
        "detection": {"confirmation_hits": 3, "confirmation_window": 4},
        "mapping": {"scale": 1.2, "offset": [0.01, -0.02], "flip_x": true},
        "hud": {"background": [0.0, 0.0, 0.1, 1.0]}
    })");
    REQUIRE(r.has_value());
    CHECK(r->empty());
    CHECK(c.site_id == "building-a");
    CHECK(c.camera.device == "/dev/video2");
    CHECK(c.camera.width == 1920);
    CHECK(c.camera.roi == Rect{0.1, 0.0, 0.8, 1.0});
    CHECK(c.detection.confirmation_hits == 3);
    CHECK(c.detection.lost_grace_ms == 1000);
    CHECK(c.mapping.scale == doctest::Approx(1.2));
    CHECK(c.mapping.offset.y == doctest::Approx(-0.02));
    CHECK(c.mapping.flip_x);
    CHECK(c.hud.background.b == doctest::Approx(0.1f));
    CHECK(validate(c).has_value());
}

TEST_CASE("JSON configuration errors leave the configuration unchanged") {
    Config c;
    CHECK_FALSE(apply_json_config(c, "{not json").has_value());
    auto r = apply_json_config(c, R"({"site_id": "x", "camera": {"width": "wide"}})");
    REQUIRE_FALSE(r.has_value());
    CHECK(r.error() == "camera.width must be an integer");
    CHECK(c.site_id == "default");
    CHECK_FALSE(apply_json_config(c, R"({"mapping": {"offset": [1]}})").has_value());
    CHECK_FALSE(apply_json_config(c, R"([1, 2])").has_value());
}

TEST_CASE("JSON configuration warns about unknown keys") {
    Config c;
    auto r = apply_json_config(c, R"({"camera": {"devcie": "/dev/video9"}, "extra": 1})");
    REQUIRE(r.has_value());
    CHECK(r->size() == 2);
    CHECK(c.camera.device == "/dev/video0");
}

TEST_CASE("JSON configuration rejects secrets") {
    Config c;
    CHECK_FALSE(apply_json_config(c, R"({"network": {"token": "abc"}})").has_value());
    CHECK_FALSE(apply_json_config(c, R"({"jwt": "abc"})").has_value());
}

TEST_CASE("validation catches out-of-range values") {
    Config c;
    c.detection.confirmation_hits = 4;
    CHECK_FALSE(validate(c).has_value());
    c = {};
    c.camera.roi = {0.5, 0.0, 0.6, 1.0};
    CHECK_FALSE(validate(c).has_value());
    c = {};
    c.detection.maximum_active_markers = 6;
    CHECK_FALSE(validate(c).has_value());
    c = {};
    c.site_id = "bad site";
    CHECK_FALSE(validate(c).has_value());
}

TEST_CASE("configuration precedence: defaults < file < command line") {
    Config c;
    REQUIRE(apply_json_config(c, R"({
        "camera": {"device": "/dev/video2", "width": 1280, "height": 720, "fps": 60},
        "hud": {"fullscreen": true},
        "logging": {"level": "warn"}
    })")
                .has_value());

    std::array<std::string_view, 7> args{
        "--camera",   "/dev/v4l/by-id/glasses", "--camera-size=640x480", "--windowed", "--log-level", "debug",
        "--calibrate"};
    auto cli = parse_cli(args);
    REQUIRE(cli.has_value());
    apply_cli_overrides(c, *cli);

    CHECK(c.camera.device == "/dev/v4l/by-id/glasses"); // CLI over file
    CHECK(c.camera.width == 640);
    CHECK(c.camera.height == 480);
    CHECK(c.camera.fps == 60); // file over default
    CHECK_FALSE(c.hud.fullscreen);
    CHECK(c.logging.level == "debug");
    CHECK(c.selection.dwell_ms == 1000); // untouched default
    CHECK(cli->calibrate);
}

TEST_CASE("command-line parsing errors") {
    auto parse = [](std::initializer_list<std::string_view> a) {
        return parse_cli(std::span<const std::string_view>(a.begin(), a.size()));
    };
    CHECK_FALSE(parse({"--camera"}).has_value());
    CHECK_FALSE(parse({"--camera-size", "1920"}).has_value());
    CHECK_FALSE(parse({"--camera-size", "0x10"}).has_value());
    CHECK_FALSE(parse({"--camera-fps", "abc"}).has_value());
    CHECK_FALSE(parse({"--calibrate=yes"}).has_value());
    CHECK_FALSE(parse({"--bogus"}).has_value());
    auto ok = parse({"--config=x.json", "--camera-fps", "30"});
    REQUIRE(ok.has_value());
    CHECK(*ok->config_path == "x.json");
    CHECK(*ok->camera_fps == 30);
}

TEST_CASE("demonstration camera feed settings") {
    Config c;
    auto r = apply_json_config(c, R"({"hud": {"camera_feed": true, "camera_feed_brightness": 0.6}})");
    REQUIRE(r.has_value());
    CHECK(r->empty());
    CHECK(c.hud.camera_feed);
    CHECK(c.hud.camera_feed_brightness == doctest::Approx(0.6));
    CHECK(validate(c).has_value());

    c.hud.camera_feed_brightness = -0.1;
    CHECK_FALSE(validate(c).has_value());
    c.hud.camera_feed_brightness = 1.1;
    CHECK_FALSE(validate(c).has_value());

    Config d;
    std::array<std::string_view, 1> args{"--camera-feed"};
    auto cli = parse_cli(args);
    REQUIRE(cli.has_value());
    apply_cli_overrides(d, *cli);
    CHECK(d.hud.camera_feed);
    std::array<std::string_view, 1> bad{"--camera-feed=yes"};
    CHECK_FALSE(parse_cli(bad).has_value());
}

TEST_CASE("network configuration and transport policy") {
    Config c;
    CHECK_FALSE(c.network.development_mode);
    auto r = apply_json_config(c, R"({"network": {"protocol": "btxr", "base_url": "http://127.0.0.1:8765",
                                                  "development_mode": true, "verify_certificate": false}})");
    REQUIRE(r.has_value());
    CHECK(r->empty());
    CHECK(c.network.development_mode);
    CHECK(validate(c).has_value());

    c.network.development_mode = false;
    auto plain = validate(c);
    REQUIRE_FALSE(plain.has_value());
    CHECK(plain.error().find("network.base_url") != std::string::npos);

    c = {};
    c.network.base_url = "https://devices.example.org/api?x";
    CHECK_FALSE(validate(c).has_value());
    c = {};
    c.network.maximum_response_bytes = 65537; // Above the 64 KiB bound (spec 11.9).
    CHECK_FALSE(validate(c).has_value());
    c = {};
    c.network.request_timeout_ms = 60000;
    CHECK_FALSE(validate(c).has_value());
}

TEST_CASE("command-line network overrides") {
    std::array<std::string_view, 3> args{"--base-url", "http://localhost:8765", "--dev-network"};
    auto cli = parse_cli(args);
    REQUIRE(cli.has_value());
    Config c;
    apply_cli_overrides(c, *cli);
    CHECK(c.network.base_url == "http://localhost:8765");
    CHECK(c.network.development_mode);
    CHECK(validate(c).has_value());
}

TEST_CASE("HUD indicator and health probe settings") {
    Config c;
    auto r = apply_json_config(c, R"({
        "hud": {"show_center_marker": false, "show_safe_area": false},
        "network": {"health_interval_ms": 5000}
    })");
    REQUIRE(r.has_value());
    CHECK(r->empty());
    CHECK_FALSE(c.hud.show_center_marker);
    CHECK_FALSE(c.hud.show_safe_area);
    CHECK(c.network.health_interval_ms == 5000);
    CHECK(validate(c).has_value());

    c.network.health_interval_ms = 0;
    CHECK_FALSE(validate(c).has_value());
    c.network.health_interval_ms = 999;
    CHECK_FALSE(validate(c).has_value());
    c.network.health_interval_ms = 600001;
    CHECK_FALSE(validate(c).has_value());
}

TEST_CASE("fallback font setting") {
    Config c;
    CHECK(c.hud.fallback_font.empty());
    auto r = apply_json_config(c, R"({"hud": {"fallback_font": "none"}})");
    REQUIRE(r.has_value());
    CHECK(r->empty());
    CHECK(c.hud.fallback_font == "none");
    CHECK(to_json(c).find(R"("fallback_font": "none")") != std::string::npos);
}

TEST_CASE("S4T protocol is the default and btxr can be selected") {
    Config c;
    CHECK(c.network.protocol == Protocol::S4t);
    CHECK(c.network.keystone.user_domain == "Default");
    CHECK(c.network.keystone.project_domain == "Default");
    CHECK(c.network.keystone.project.empty());
    CHECK(c.network.keystone.relogin_margin_s == 60);
    CHECK(c.network.s4t_actions.empty());

    REQUIRE(apply_json_config(c, R"({"network": {"protocol": "btxr"}})").has_value());
    CHECK(c.network.protocol == Protocol::Btxr);
    CHECK_FALSE(apply_json_config(c, R"({"network": {"protocol": "soap"}})").has_value());
    CHECK(to_string(Protocol::S4t) == "s4t");
    CHECK(to_json(Config{}).find(R"("protocol": "s4t")") != std::string::npos);
}

TEST_CASE("Keystone settings and the auth_url transport policy") {
    Config c;
    auto r = apply_json_config(c, R"({"network": {
        "base_url": "http://127.0.0.1:8892", "auth_url": "http://127.0.0.1:5001/v3",
        "development_mode": true,
        "keystone": {"user_domain": "Lab", "project": "smart-e", "project_domain": "Lab", "relogin_margin_s": 30}
    }})");
    REQUIRE(r.has_value());
    CHECK(r->empty());
    CHECK(c.network.auth_url == "http://127.0.0.1:5001/v3");
    CHECK(c.network.keystone.user_domain == "Lab");
    CHECK(c.network.keystone.project == "smart-e");
    CHECK(c.network.keystone.project_domain == "Lab");
    CHECK(c.network.keystone.relogin_margin_s == 30);
    CHECK(validate(c).has_value());

    c.network.auth_url = "http://devices.example.org:5001/v3";
    auto plain = validate(c);
    REQUIRE_FALSE(plain.has_value());
    CHECK(plain.error().find("network.auth_url") != std::string::npos);

    // The Keystone URL is not used with the btxr protocol.
    c.network.protocol = Protocol::Btxr;
    CHECK(validate(c).has_value());

    c = {};
    c.network.keystone.relogin_margin_s = -1;
    CHECK_FALSE(validate(c).has_value());

    // A password never belongs in the file, even under keystone.
    Config d;
    CHECK_FALSE(apply_json_config(d, R"({"network": {"keystone": {"password": "x"}}})").has_value());
}

TEST_CASE("S4T action presets") {
    Config c;
    auto r = apply_json_config(c, R"({"network": {"s4t_actions": {
        "cnc_mill": [
            {"action_id": "coolant.on", "label": "Coolant on", "kind": "command", "set": {"coolant_on": true}},
            {"action_id": "spindle.slow", "label": "Spindle 900 rpm",
             "set": {"spindle_speed_setpoint_rpm": 900, "mode": "manual", "feed": 0.5}}
        ]
    }}})");
    REQUIRE(r.has_value());
    CHECK(r->empty());
    REQUIRE(c.network.s4t_actions.contains("cnc_mill"));
    const auto& presets = c.network.s4t_actions.at("cnc_mill");
    REQUIRE(presets.size() == 2);
    CHECK(presets[0].action_id == "coolant.on");
    CHECK(presets[0].kind == ActionKind::Command);
    REQUIRE(presets[0].set.size() == 1);
    CHECK(presets[0].set[0].first == "coolant_on");
    CHECK(std::get<bool>(presets[0].set[0].second));
    CHECK(presets[1].kind == ActionKind::Command); // Default kind.
    REQUIRE(presets[1].set.size() == 3);
    // Properties are sorted by name.
    CHECK(presets[1].set[0].first == "feed");
    CHECK(std::get<double>(presets[1].set[0].second) == doctest::Approx(0.5));
    CHECK(std::get<std::string>(presets[1].set[1].second) == "manual");
    CHECK(presets[1].set[2].first == "spindle_speed_setpoint_rpm");
    CHECK(std::get<std::int64_t>(presets[1].set[2].second) == 900);
    CHECK(validate(c).has_value());
    CHECK(to_json(c).find("spindle.slow") != std::string::npos);

    auto rejects = [](const char* json) {
        Config x;
        return !apply_json_config(x, json).has_value();
    };
    CHECK(rejects(
        R"({"network": {"s4t_actions": {"p": [{"action_id": "Bad", "label": "x", "set": {"a": 1}}]}}})"));
    CHECK(rejects(
        R"({"network": {"s4t_actions": {"p": [{"action_id": "a", "label": "", "set": {"a": 1}}]}}})"));
    CHECK(rejects(R"({"network": {"s4t_actions": {"p": [{"action_id": "a", "label": "x", "set": {}}]}}})"));
    CHECK(rejects(
        R"({"network": {"s4t_actions": {"p": [{"action_id": "a", "label": "x", "set": {"a": [1]}}]}}})"));
    CHECK(rejects(R"({"network": {"s4t_actions": {"p": [{"action_id": "a", "label": "x", "kind": "x",
                                                        "set": {"a": 1}}]}}})"));
    CHECK(rejects(R"({"network": {"s4t_actions": {"p": [{"action_id": "a", "label": "x", "set": {"a": 1}},
        {"action_id": "a", "label": "y", "set": {"a": 2}}]}}})")); // Duplicate id.
    CHECK(rejects(R"({"network": {"s4t_actions": {"p": [
        {"action_id": "a", "label": "x", "set": {"a": 1}}, {"action_id": "b", "label": "x", "set": {"a": 1}},
        {"action_id": "c", "label": "x", "set": {"a": 1}}, {"action_id": "d", "label": "x", "set": {"a": 1}},
        {"action_id": "e", "label": "x", "set": {"a": 1}}]}}})")); // More than four.
}
