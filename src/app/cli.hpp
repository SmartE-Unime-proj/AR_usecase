#pragma once

// Command-line parsing (spec 14.1, 14.2, 18.1).

#include "config/config.hpp"

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace btxr {

struct CliOptions {
    std::optional<std::string> config_path;
    std::optional<std::string> camera;
    std::optional<int> camera_width;
    std::optional<int> camera_height;
    std::optional<int> camera_fps;
    std::optional<std::string> site_id;
    std::optional<std::string> log_level;
    std::optional<bool> fullscreen;
    std::optional<std::string> base_url;
    bool dev_network = false;
    bool calibrate = false;
    bool camera_feed = false;
    bool require_auth = false;

    // Diagnostics that exit without opening the HUD.
    bool help = false;
    bool version = false;
    bool print_config = false;
    bool list_formats = false;
};

std::expected<CliOptions, std::string> parse_cli(std::span<const std::string_view> args);

// Applies command-line overrides on top of an already merged configuration.
void apply_cli_overrides(Config& config, const CliOptions& options);

std::string cli_usage(std::string_view program);

} // namespace btxr
