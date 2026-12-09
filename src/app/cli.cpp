#include "app/cli.hpp"

#include <charconv>

namespace btxr {
namespace {

std::optional<int> parse_int(std::string_view s) {
    int value = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        return std::nullopt;
    }
    return value;
}

} // namespace

std::expected<CliOptions, std::string> parse_cli(std::span<const std::string_view> args) {
    CliOptions o;
    for (std::size_t i = 0; i < args.size(); ++i) {
        std::string_view arg = args[i];
        std::string_view value;
        bool has_inline_value = false;
        if (arg.starts_with("--")) {
            if (auto eq = arg.find('='); eq != std::string_view::npos) {
                value = arg.substr(eq + 1);
                arg = arg.substr(0, eq);
                has_inline_value = true;
            }
        }
        auto take_value = [&]() -> std::expected<std::string_view, std::string> {
            if (has_inline_value) {
                return value;
            }
            if (i + 1 >= args.size()) {
                return std::unexpected("option " + std::string(arg) + " requires a value");
            }
            return args[++i];
        };
        auto no_value = [&]() -> std::expected<void, std::string> {
            if (has_inline_value) {
                return std::unexpected("option " + std::string(arg) + " takes no value");
            }
            return {};
        };

        if (arg == "--config" || arg == "-c") {
            auto v = take_value();
            if (!v)
                return std::unexpected(v.error());
            o.config_path = std::string(*v);
        } else if (arg == "--camera") {
            auto v = take_value();
            if (!v)
                return std::unexpected(v.error());
            o.camera = std::string(*v);
        } else if (arg == "--camera-size") {
            auto v = take_value();
            if (!v)
                return std::unexpected(v.error());
            auto x = v->find('x');
            auto w = x == std::string_view::npos ? std::nullopt : parse_int(v->substr(0, x));
            auto h = x == std::string_view::npos ? std::nullopt : parse_int(v->substr(x + 1));
            if (!w || !h || *w <= 0 || *h <= 0) {
                return std::unexpected("--camera-size expects WIDTHxHEIGHT, got '" + std::string(*v) + "'");
            }
            o.camera_width = w;
            o.camera_height = h;
        } else if (arg == "--camera-fps") {
            auto v = take_value();
            if (!v)
                return std::unexpected(v.error());
            auto fps = parse_int(*v);
            if (!fps || *fps <= 0) {
                return std::unexpected("--camera-fps expects a positive integer");
            }
            o.camera_fps = fps;
        } else if (arg == "--site") {
            auto v = take_value();
            if (!v)
                return std::unexpected(v.error());
            o.site_id = std::string(*v);
        } else if (arg == "--log-level") {
            auto v = take_value();
            if (!v)
                return std::unexpected(v.error());
            o.log_level = std::string(*v);
        } else if (arg == "--base-url") {
            auto v = take_value();
            if (!v)
                return std::unexpected(v.error());
            o.base_url = std::string(*v);
        } else if (arg == "--dev-network") {
            if (auto r = no_value(); !r)
                return std::unexpected(r.error());
            o.dev_network = true;
        } else if (arg == "--windowed" || arg == "--fullscreen") {
            if (auto r = no_value(); !r)
                return std::unexpected(r.error());
            o.fullscreen = arg == "--fullscreen";
        } else if (arg == "--calibrate") {
            if (auto r = no_value(); !r)
                return std::unexpected(r.error());
            o.calibrate = true;
        } else if (arg == "--camera-feed") {
            if (auto r = no_value(); !r)
                return std::unexpected(r.error());
            o.camera_feed = true;
        } else if (arg == "--require-auth") {
            if (auto r = no_value(); !r)
                return std::unexpected(r.error());
            o.require_auth = true;
        } else if (arg == "--print-config") {
            if (auto r = no_value(); !r)
                return std::unexpected(r.error());
            o.print_config = true;
        } else if (arg == "--list-formats") {
            if (auto r = no_value(); !r)
                return std::unexpected(r.error());
            o.list_formats = true;
        } else if (arg == "--help" || arg == "-h") {
            o.help = true;
        } else if (arg == "--version") {
            o.version = true;
        } else {
            return std::unexpected("unknown option '" + std::string(args[i]) + "'");
        }
    }
    return o;
}

void apply_cli_overrides(Config& c, const CliOptions& o) {
    if (o.camera)
        c.camera.device = *o.camera;
    if (o.camera_width)
        c.camera.width = *o.camera_width;
    if (o.camera_height)
        c.camera.height = *o.camera_height;
    if (o.camera_fps)
        c.camera.fps = *o.camera_fps;
    if (o.site_id)
        c.site_id = *o.site_id;
    if (o.log_level)
        c.logging.level = *o.log_level;
    if (o.fullscreen)
        c.hud.fullscreen = *o.fullscreen;
    if (o.base_url)
        c.network.base_url = *o.base_url;
    if (o.dev_network)
        c.network.development_mode = true;
    if (o.camera_feed)
        c.hud.camera_feed = true;
}

std::string cli_usage(std::string_view program) {
    std::string p(program);
    return "Usage: " + p + R"( [options]

Options:
  -c, --config PATH        JSON configuration file
      --camera DEVICE      V4L2 device, e.g. /dev/video2 or /dev/v4l/by-id/...
      --camera-size WxH    Requested capture size, e.g. 1920x1080
      --camera-fps N       Requested capture frame rate
      --site ID            Site identifier used to scope marker identities
      --calibrate          Start in calibration mode
      --camera-feed        Start with the demonstration camera feed shown (V toggles)
      --windowed           Open a normal window instead of fullscreen
      --fullscreen         Force borderless fullscreen
      --log-level LEVEL    debug, info, warn, or error
      --base-url URL       Device service base URL (network.base_url)
      --dev-network        Allow plain HTTP or unverified TLS to a loopback host
      --require-auth       Fail at startup without credentials: BEASTTAGXR_USERNAME and
                           BEASTTAGXR_PASSWORD (s4t), or BEASTTAGXR_TOKEN (btxr)

Diagnostics:
      --list-formats       List the camera's YUV422 modes and exit
      --print-config       Print the effective configuration as JSON and exit
      --version            Print the version and exit
  -h, --help               Show this help and exit

Configuration precedence: built-in defaults < --config file < command line.
)";
}

} // namespace btxr
