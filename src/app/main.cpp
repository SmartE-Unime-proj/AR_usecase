#include "app/application.hpp"
#include "app/cli.hpp"
#include "capture/v4l2_camera.hpp"
#include "config/config.hpp"
#include "diagnostics/log.hpp"

#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifndef BTXR_VERSION
#define BTXR_VERSION "unknown"
#endif

namespace {

constexpr const char* kUserVariable = "BEASTTAGXR_USERNAME";
constexpr const char* kPasswordVariable = "BEASTTAGXR_PASSWORD";

std::string environment(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

int list_formats(const std::string& device) {
    auto modes = btxr::V4l2Camera::list_modes(device);
    if (!modes) {
        std::fprintf(stderr, "beasttagxr: %s\n", modes.error().c_str());
        return 1;
    }
    if (modes->empty()) {
        std::printf("%s: no YUV422 capture modes\n", device.c_str());
        return 1;
    }
    std::printf("%s YUV422 modes:\n", device.c_str());
    for (const auto& m : *modes) {
        std::printf("  %s %dx%d%s", m.pixel_format.c_str(), m.width, m.height,
                    m.stepwise ? " (max, stepwise)" : "");
        if (!m.frame_rates.empty()) {
            std::printf("  fps:");
            for (double r : m.frame_rates)
                std::printf(" %g", r);
        }
        std::printf("\n");
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string_view> args(argv + 1, argv + argc);
    auto cli = btxr::parse_cli(args);
    if (!cli) {
        std::fprintf(stderr, "beasttagxr: %s\n\n%s", cli.error().c_str(), btxr::cli_usage(argv[0]).c_str());
        return 2;
    }
    if (cli->help) {
        std::printf("%s", btxr::cli_usage(argv[0]).c_str());
        return 0;
    }
    if (cli->version) {
        std::printf("beasttagxr %s\n", BTXR_VERSION);
        return 0;
    }

    btxr::Config config;
    if (cli->config_path) {
        auto r = btxr::apply_json_config_file(config, *cli->config_path);
        if (!r) {
            std::fprintf(stderr, "beasttagxr: %s\n", r.error().c_str());
            return 2;
        }
        for (const std::string& w : *r) {
            btxr::log::warn("config", "configuration_warning", {{"message", w}});
        }
    }
    btxr::apply_cli_overrides(config, *cli);
    if (auto valid = btxr::validate(config); !valid) {
        std::fprintf(stderr, "beasttagxr: invalid configuration: %s\n", valid.error().c_str());
        return 2;
    }
    btxr::log::set_level(*btxr::log::parse_level(config.logging.level));

    if (cli->print_config) {
        std::printf("%s\n", btxr::to_json(config).c_str());
        return 0;
    }
    if (cli->list_formats) {
        return list_formats(config.camera.device);
    }

    // The client logs in to Keystone itself (D-107). Only the
    // presence of the credentials is logged (spec 12.5).
    std::string user = environment(kUserVariable);
    std::string password = environment(kPasswordVariable);
    const bool present = !user.empty() && !password.empty();
    btxr::log::info("auth", "credentials_status",
                    {{"user_variable", kUserVariable},
                     {"password_variable", kPasswordVariable},
                     {"user_present", !user.empty()},
                     {"password_present", !password.empty()}});
    if (cli->require_auth && !present) {
        std::fprintf(stderr, "beasttagxr: %s and %s must be set when --require-auth is given\n",
                     kUserVariable, kPasswordVariable);
        return 2;
    }
    if (present && config.network.keystone.project.empty()) {
        std::fprintf(stderr, "beasttagxr: network.keystone.project must be set to log in\n");
        return 2;
    }
    std::optional<btxr::KeystoneCredentials> credentials;
    if (present) {
        const auto& k = config.network.keystone;
        credentials = btxr::KeystoneCredentials{std::move(user), std::move(password), k.user_domain,
                                                k.project, k.project_domain};
    }
    btxr::Application app(
        std::move(config),
        {.start_in_calibration = cli->calibrate, .credentials = std::move(credentials), .token_subject = {}});
    return app.run();
}
