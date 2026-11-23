#pragma once

// Application configuration: hard-coded defaults, overridden by a JSON file,
// overridden by command-line options (spec 18). Secrets are never accepted
// from the configuration file.

#include "hud/mapping.hpp"
#include "model/types.hpp"

#include <expected>
#include <string>
#include <string_view>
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

struct NetworkConfig {
    std::string base_url = "https://example.invalid";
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
