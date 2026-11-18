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

// viture_device.h uses uint64_t without including <stdint.h>; it relies on
// viture_protocol_public.h above.
#include <viture_device.h>

#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdint>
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
std::atomic<unsigned> g_imu_samples{0};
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

// Runs on the SDK's IMU read thread; only counted, never printed.
void on_imu_raw(float* /*data*/, std::uint64_t /*timestamp*/, std::uint64_t /*vsync*/) {
    g_imu_samples.fetch_add(1, std::memory_order_relaxed);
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

struct Options {
    bool sdk_debug = false;
    bool poll = true;
    bool open_imu = false;
    std::optional<int> native_mode;
};

std::optional<Options> parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--sdk-debug") {
            options.sdk_debug = true;
        } else if (arg == "--no-poll") {
            options.poll = false;
        } else if (arg == "--open-imu") {
            options.open_imu = true;
        } else if (arg == "--native-mode" && i + 1 < argc &&
                   (std::string_view{argv[i + 1]} == "0" || std::string_view{argv[i + 1]} == "1")) {
            options.native_mode = argv[++i][0] - '0';
        } else {
            std::println(stderr,
                         "usage: viture_probe [--sdk-debug] [--no-poll] [--open-imu] [--native-mode 0|1]");
            return std::nullopt;
        }
    }
    return options;
}

// Values read back from the device. Polling them shows whether a button
// changed the device state even when no callback arrives.
struct Snapshot {
    int brightness = 0;
    int volume = 0;
    int native_mode = 0;
    int native_dof = 0;
    int display_mode = 0;
    int wear = 0;
    int display_distance = 0;
    int display_size = 0;

    bool operator==(const Snapshot&) const = default;
};

Snapshot read_snapshot(XRDeviceProviderHandle handle) {
    Snapshot snapshot;
    snapshot.brightness = xr_device_provider_get_brightness_level(handle);
    snapshot.volume = xr_device_provider_get_volume_level(handle);
    snapshot.native_mode = xr_device_provider_native_get_mode(handle);
    snapshot.native_dof = xr_device_provider_native_get_dof(handle);
    // The two display-mode tables are valid only in their own mode.
    snapshot.display_mode = snapshot.native_mode == 1 ? xr_device_provider_native_get_display_mode(handle)
                                                      : xr_device_provider_get_display_mode(handle);
    std::uint8_t wear = 0;
    const int rc = xr_device_provider_get_wear_status(handle, &wear);
    snapshot.wear = rc == VITURE_GLASSES_SUCCESS ? wear : rc;
    snapshot.display_distance = xr_device_provider_native_get_display_distance(handle);
    snapshot.display_size = xr_device_provider_native_get_display_size(handle);
    return snapshot;
}

void print_snapshot(std::string_view label, const Snapshot& s) {
    const std::scoped_lock lock{g_print_mutex};
    std::println(
        "{:9.3f} {} brightness={} volume={} native_mode={} native_dof={} display_mode=0x{:02x} wear={} "
        "distance={} size={}",
        seconds_since_start(), label, s.brightness, s.volume, s.native_mode, s.native_dof,
        static_cast<unsigned>(s.display_mode) & 0xffU, s.wear, s.display_distance, s.display_size);
    std::fflush(stdout);
}

int run(int argc, char** argv) {
    const auto options = parse_options(argc, argv);
    if (!options) {
        return 2;
    }
    xr_device_provider_set_log_level(options->sdk_debug ? LOG_LEVEL_DEBUG : LOG_LEVEL_ERROR);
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
        std::println(stderr, "xr_device_provider_create failed (USB permissions?)");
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
    if (options->open_imu) {
        // Callbacks are documented as running on the IMU read thread, so
        // state notifications may need an open IMU stream.
        xr_device_provider_register_imu_raw_callback(handle, on_imu_raw);
    }
    rc = xr_device_provider_start(handle);
    if (rc != VITURE_GLASSES_SUCCESS) {
        std::println(stderr, "xr_device_provider_start failed: {}", rc);
        xr_device_provider_shutdown(handle);
        xr_device_provider_destroy(handle);
        return 1;
    }

    char firmware[128] = {};
    int firmware_length = sizeof firmware;
    rc = xr_device_provider_get_glasses_version(handle, firmware, &firmware_length);
    if (rc == VITURE_GLASSES_SUCCESS) {
        std::println("firmware {}", std::string_view{firmware, static_cast<std::size_t>(firmware_length)});
    } else {
        std::println("firmware unknown ({})", rc);
    }

    Snapshot last = read_snapshot(handle);
    print_snapshot("initial", last);
    // --native-mode is the only setting the probe changes; it is restored on exit.
    const int original_native_mode = last.native_mode;
    if (options->native_mode && *options->native_mode != original_native_mode) {
        rc = xr_device_provider_native_set_mode(handle, *options->native_mode);
        std::println("native_set_mode({}) = {}", *options->native_mode, rc);
    }
    if (options->open_imu) {
        rc = xr_device_provider_open_imu(handle, VITURE_IMU_MODE_RAW, VITURE_IMU_FREQUENCY_LOW);
        std::println("open_imu(raw, 60 Hz) = {}", rc);
    }
    {
        const std::scoped_lock lock{g_print_mutex};
        std::println("listening for callbacks and polling every 250 ms; press the buttons, Ctrl+C to stop");
        std::fflush(stdout);
    }

    std::signal(SIGINT, [](int) { g_stop = true; });
    std::signal(SIGTERM, [](int) { g_stop = true; });
    while (!g_stop) {
        std::this_thread::sleep_for(std::chrono::milliseconds{250});
        if (!options->poll) {
            continue;
        }
        const Snapshot now = read_snapshot(handle);
        if (now != last) {
            print_snapshot("poll", now);
            last = now;
        }
    }

    if (options->open_imu) {
        rc = xr_device_provider_close_imu(handle, VITURE_IMU_MODE_RAW);
        std::println("close_imu = {} after {} raw IMU samples", rc, g_imu_samples.load());
    }
    if (options->native_mode && *options->native_mode != original_native_mode) {
        rc = xr_device_provider_native_set_mode(handle, original_native_mode);
        std::println("restored native_set_mode({}) = {}", original_native_mode, rc);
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
