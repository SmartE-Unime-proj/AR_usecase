#pragma once

// Application configuration: hard-coded defaults, overridden by a JSON file,
// overridden by command-line options (spec 18). Secrets are never accepted
// from the configuration file.

#include "hud/mapping.hpp"
#include "model/device.hpp"
#include "model/types.hpp"

#include <expected>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace btxr {

struct CameraConfig {
    std::string device = "/dev/video0";
    int width = 1920;
    int height = 1080;
    int fps = 30;
    Rect roi{0.0, 0.0, 1.0, 1.0}; // Normalized to the captured frame.
};

struct DetectionConfig {
    std::string family = "tag36h11";
    int confirmation_hits = 2;
    int confirmation_window = 3;
    int lost_grace_ms = 1000;
    int track_expiry_ms = 500;
    int maximum_active_markers = 5;
    double minimum_decision_margin = 20.0;
    int maximum_hamming = 1;
    double position_smoothing_alpha = 0.6;
    // AprilTag detector tuning (extensions to the reference example).
    int threads = 2;
    double quad_decimate = 2.0;
    double quad_sigma = 0.0;
    bool refine_edges = true;
};

struct SelectionSettings {
    int switch_delay_ms = 1000;
    double challenger_improvement_ratio = 0.10;
    int dwell_ms = 1000;
};

struct HudConfig {
    double ui_scale = 1.0;
    Color background{0.0f, 0.0f, 0.0f, 1.0f};
    bool fullscreen = true;
    bool hide_cursor = true;
    // Empty selects the first available font from a built-in search list.
    std::string font;
    // Font for glyphs the main font lacks (D-104). Empty searches for DejaVu
    // Sans; "none" disables the fallback.
    std::string fallback_font;
    // Orientation aids (D-067, D-068).
    bool show_center_marker = true;
    bool show_safe_area = true;
    // Demonstration camera feed behind the HUD (D-095).
    bool camera_feed = false;
    double camera_feed_brightness = 0.8;
};

// Device-service protocol (D-106): S4T (Keystone + Twin API, docs/api-s4t.md)
// or the original contract (docs/api.md).
enum class Protocol { S4t, Btxr };

std::string_view to_string(Protocol protocol);

// Non-secret Keystone login settings. The user name and password come from
// the environment (spec 12.1).
struct KeystoneConfig {
    std::string user_domain = "Default";
    std::string project; // Required to log in.
    std::string project_domain = "Default";
    int relogin_margin_s = 60; // Log in again this long before the token expires.
};

// A parameterless HUD action that sets fixed desired values on an S4T twin
// (D-109), or withdraws one desired value. Values are kept sorted by
// property name; `set` is empty when `clear` is present.
struct S4tActionPreset {
    std::string action_id;
    std::string label;
    ActionKind kind = ActionKind::Command;
    std::vector<std::pair<std::string, FieldValue>> set;
    std::optional<std::string> clear = std::nullopt;
};

// site_id -> AprilTag ID -> board UUID (D-113).
using S4tMarkerMap = std::map<std::string, std::map<int, std::string>>;

struct NetworkConfig {
    Protocol protocol = Protocol::S4t;
    // Twin API (s4t) or device service (btxr).
    std::string base_url = "https://example.invalid";
    // Keystone identity API including the version, like OS_AUTH_URL (s4t only).
    std::string auth_url = "https://example.invalid/v3";
    KeystoneConfig keystone;
    // Twin profile -> presets (s4t only).
    std::map<std::string, std::vector<S4tActionPreset>> s4t_actions;
    // s4t only: markers bound without a request (D-113).
    S4tMarkerMap s4t_markers;
    // s4t only: look unmapped markers up with the draft short-ID route.
    bool s4t_short_id_lookup = false;
    // s4t only: poll a selected twin this often while a desired value is
    // pending; 0 disables polling (D-114).
    int s4t_poll_interval_ms = 2000;
    int request_timeout_ms = 3000;
    int health_interval_ms = 10000; // GET /health probe period (D-094).
    int maximum_response_bytes = 65536;
    bool allow_redirects = false;
    bool verify_certificate = true;
    // Permits plain HTTP and disabled certificate verification, but only for
    // a loopback host (spec 12.4).
    bool development_mode = false;
};

struct LoggingConfig {
    std::string level = "info";
    std::string format = "json";
};

struct Config {
    std::string site_id = "default";
    CameraConfig camera;
    DetectionConfig detection;
    SelectionSettings selection;
    MappingConfig mapping;
    HudConfig hud;
    NetworkConfig network;
    LoggingConfig logging;
};

// Applies a JSON document on top of `config`. Only keys that are present are
// changed. On success returns warnings (for example unknown keys); on error
// `config` is left unmodified.
std::expected<std::vector<std::string>, std::string> apply_json_config(Config& config,
                                                                       std::string_view json_text);

std::expected<std::vector<std::string>, std::string> apply_json_config_file(Config& config,
                                                                            const std::string& path);

// Validates ranges and cross-field constraints.
std::expected<void, std::string> validate(const Config& config);

// Pretty-printed JSON of the effective configuration.
std::string to_json(const Config& config, int indent = 2);

// {"mapping": {...}} fragment for manual copying after calibration.
std::string mapping_fragment_json(const MappingConfig& mapping);

} // namespace btxr
