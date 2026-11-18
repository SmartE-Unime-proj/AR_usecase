// Development probe for the VITURE glasses SDK (D-096, spec 9.3).
//
// Finds the connected glasses, opens them read-only through libglasses and
// prints every state callback until Ctrl+C. The glasses' buttons do not emit
// HID events on any interface, so this checks whether presses surface as SDK
// state changes (brightness, volume, display mode, ...) before a phase 4
// input adapter is designed around them. It changes no device settings.

#include <viture_glasses_provider.h>
#include <viture_protocol_public.h>
#include <viture_version.h>

#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <thread>

namespace {

constexpr std::string_view kVitureVendorId = "35ca";

std::atomic<bool> g_stop{false};
std::mutex g_print_mutex;

std::string_view state_name(int id) {
    switch (id) {
    case VITURE_CALLBACK_ID_BRIGHTNESS:
        return "brightness";
    case VITURE_CALLBACK_ID_VOLUME:
        return "volume";
    case VITURE_CALLBACK_ID_DISPLAY_MODE:
        return "display_mode";
    case VITURE_CALLBACK_ID_ELECTROCHROMIC_FILM:
        return "electrochromic_film";
    case VITURE_CALLBACK_ID_NATIVE_DOF:
        return "native_dof";
    case VITURE_CALLBACK_ID_WEAR_STATUS:
        return "wear_status";
    case VITURE_CALLBACK_ID_DISPLAY_DISTANCE:
        return "display_distance";
    case VITURE_CALLBACK_ID_DISPLAY_SIZE:
        return "display_size";
    default:
        return "unknown";
    }
}

double seconds_since_start() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// Runs on the SDK's internal thread.
void on_state(int id, int value) {
    const std::scoped_lock lock{g_print_mutex};
    std::println("{:9.3f} state {} ({}) = {}", seconds_since_start(), state_name(id), id, value);
    std::fflush(stdout);
}

void on_log(int level, const char* tag, const char* message) {
    const std::scoped_lock lock{g_print_mutex};
    std::println(stderr, "{:9.3f} sdk[{}] {}: {}", seconds_since_start(), level, tag != nullptr ? tag : "",
                 message != nullptr ? message : "");
}

std::string read_line(const std::filesystem::path& path) {
    std::ifstream in{path};
    std::string line;
    std::getline(in, line);
    return line;
}

// The first VITURE USB device whose product id the SDK accepts as glasses.
std::optional<int> find_glasses_product_id() {
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator{"/sys/bus/usb/devices", ec}) {
        if (read_line(entry.path() / "idVendor") != kVitureVendorId) {
            continue;
        }
        const auto product = read_line(entry.path() / "idProduct");
        int pid = 0;
        const auto [ptr, rc] = std::from_chars(product.data(), product.data() + product.size(), pid, 16);
        if (rc == std::errc{} && xr_device_provider_is_product_id_valid(pid) != 0) {
            return pid;
        }
    }
    return std::nullopt;
}

int run(int argc, char** argv) {
    const bool sdk_debug = argc > 1 && std::string_view{argv[1]} == "--sdk-debug";
    xr_device_provider_set_log_level(sdk_debug ? LOG_LEVEL_DEBUG : LOG_LEVEL_ERROR);
    xr_device_provider_set_log_hook(on_log);
    std::println("libglasses {} (headers {})", GetVersionString(), VITURE_VERSION_STRING);

    const auto pid = find_glasses_product_id();
    if (!pid) {
        std::println(stderr, "no VITURE glasses found (vendor {})", kVitureVendorId);
        return 1;
    }
    char market_name[64] = {};
    int length = sizeof market_name;
    xr_device_provider_get_market_name(*pid, market_name, &length);
    std::println("glasses: {} (product 0x{:04x}, native dof {})", market_name, *pid,
                 xr_device_provider_is_product_support_native_dof(*pid));

    XRDeviceProviderHandle handle = xr_device_provider_create(*pid);
    if (handle == nullptr) {
        std::println(stderr, "xr_device_provider_create failed (hidraw permissions?)");
        return 1;
    }
    std::println("device type {}", xr_device_provider_get_device_type(handle));

    int rc = xr_device_provider_initialize(handle, nullptr, nullptr);
    if (rc != VITURE_GLASSES_SUCCESS) {
        std::println(stderr, "xr_device_provider_initialize failed: {}", rc);
        xr_device_provider_destroy(handle);
        return 1;
    }
    rc = xr_device_provider_register_state_callback(handle, on_state);
    if (rc != VITURE_GLASSES_SUCCESS) {
        std::println(stderr, "xr_device_provider_register_state_callback failed: {}", rc);
    }
    rc = xr_device_provider_start(handle);
    if (rc != VITURE_GLASSES_SUCCESS) {
        std::println(stderr, "xr_device_provider_start failed: {}", rc);
        xr_device_provider_shutdown(handle);
        xr_device_provider_destroy(handle);
        return 1;
    }

    {
        const std::scoped_lock lock{g_print_mutex};
        std::println("brightness {}, volume {}", xr_device_provider_get_brightness_level(handle),
                     xr_device_provider_get_volume_level(handle));
        std::println("listening for state changes; press the glasses' buttons, Ctrl+C to stop");
        std::fflush(stdout);
    }

    std::signal(SIGINT, [](int) { g_stop = true; });
    std::signal(SIGTERM, [](int) { g_stop = true; });
    while (!g_stop) {
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
    }

    xr_device_provider_stop(handle);
    xr_device_provider_shutdown(handle);
    xr_device_provider_destroy(handle);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::fputs(e.what(), stderr);
        std::fputc('\n', stderr);
        return 1;
    }
}
