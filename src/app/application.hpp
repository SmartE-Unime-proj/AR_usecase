#pragma once

#include "actions/control_panel.hpp"
#include "actions/control_writer.hpp"
#include "app/scene_builder.hpp"
#include "capture/frame.hpp"
#include "config/config.hpp"
#include "detection/marker_tracker.hpp"
#include "detection/selection.hpp"
#include "hud/calibration.hpp"
#include "input/keyboard_adapter.hpp"
#include "network/auth_session.hpp"
#include "network/device_directory.hpp"
#include "network/health_monitor.hpp"
#include "network/s4t_schema.hpp"

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace btxr {

class AprilTagDetector;
class HudWindow;
class NetworkWorker;
class Renderer;
class V4l2Camera;

struct ApplicationOptions {
    bool start_in_calibration = false;
    // Keystone credentials from the environment; none runs unauthenticated
    // (spec 12.1). Handed to the network worker, never logged (D-107).
    std::optional<KeystoneCredentials> credentials;
    // Keystone user name, for the action audit log (spec 19.2). Set by the
    // first successful login.
    std::string token_subject;
};

// Owns the subsystems and runs the main loop (spec 15.3): SDL events,
// nonblocking capture, newest-frame detection, and rendering. HTTP requests
// run on the network worker thread; their results are applied here.
class Application {
public:
    Application(Config config, ApplicationOptions options);
    ~Application();

    // Returns the process exit status.
    int run();

private:
    struct Notification {
        std::string text;
        Color color;
        TimePoint expires;
    };

    bool initialize();
    bool start_network();
    void loop();
    void handle_input(TimePoint now);
    void handle_hud_action(InputAction action, TimePoint now);
    void handle_calibration_action(CalibrationAction action, TimePoint now);
    void enter_calibration(TimePoint now);
    void poll_camera(TimePoint now);
    void process_frame(TimePoint now);
    void update_selection(TimePoint now);
    void sync_devices(TimePoint now);
    void submit_requests(TimePoint now);
    void handle_result(const ApiResult& result, TimePoint now);
    void handle_health_result(const ApiResult& result, TimePoint now);
    void handle_login_result(const ApiResult& result, TimePoint now);
    void handle_auth_update(const DirectoryUpdate& update, const ApiResult& result, TimePoint now);
    void report_auth_rejected(const ApiResult& result, TimePoint now);
    void handle_action_result(const ApiResult& result, TimePoint now);
    void refresh_selected(TimePoint now);
    // Controls of the open panel (spec 10.3).
    struct SelectedTwin {
        MarkerId marker;
        const Device* device = nullptr;
        const DeviceControl* control = nullptr; // The highlighted one.
    };
    std::optional<SelectedTwin> selected_twin(TimePoint now, bool needs_present);
    void adjust_highlighted(int direction, bool large, TimePoint now);
    void send_draft(TimePoint now);
    void withdraw_highlighted(TimePoint now);
    void log_action_requested(const ApiRequest& request);
    void sync_controls();
    void log_tracker_events(const TrackerEvents& events, bool from_update);
    void notify(std::string text, TimePoint now, Color color = {1.0f, 1.0f, 1.0f, 1.0f});
    void fail(std::string message, TimePoint now);
    void render(TimePoint now);
    void log_stats(TimePoint now, bool force);

    Config config_;
    ApplicationOptions options_;

    std::unique_ptr<V4l2Camera> camera_;
    std::unique_ptr<AprilTagDetector> detector_;
    std::unique_ptr<HudWindow> window_;
    std::unique_ptr<Renderer> renderer_;
    std::unique_ptr<NetworkWorker> network_;
    KeyboardAdapter keyboard_;
    std::vector<InputAdapter*> input_adapters_;

    MarkerTracker tracker_;
    SelectionController selection_;
    DeviceDirectory directory_;
    HealthMonitor health_;
    AuthSession auth_; // S4T login lifecycle; idle for btxr.
    ControlPanel controls_;
    ControlWriter writer_;
    // Wall-clock send time per write request id, for the audit log.
    std::unordered_map<std::uint64_t, std::string> action_sent_at_;
    MappingConfig mapping_;
    std::optional<CalibrationSession> calibration_;
    AppMode mode_ = AppMode::Hud;

    GrayFrame frame_;
    Rect roi_px_;
    std::string camera_description_;
    bool frame_pending_preview_ = false;
    bool camera_feed_ = false; // Demonstration feed (D-095); toggled with V.
    TimePoint last_frame_time_{};
    bool capacity_exceeded_ = false;
    std::unordered_map<int, TimePoint> low_confidence_logged_;

    std::deque<Notification> notifications_;
    std::optional<std::string> fatal_error_;
    TimePoint fatal_deadline_{};
    bool quit_ = false;
    int exit_code_ = 0;
    TimePoint start_time_{};

    // Statistics for periodic debug logging.
    TimePoint stats_since_{};
    std::uint64_t stats_frames_ = 0;
    double stats_detect_ms_ = 0.0;
    std::uint64_t total_frames_ = 0;
};

} // namespace btxr
