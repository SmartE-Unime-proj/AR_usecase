#pragma once

#include "actions/control_panel.hpp"
#include "actions/control_writer.hpp"
#include "detection/marker_tracker.hpp"
#include "detection/selection.hpp"
#include "hud/calibration.hpp"
#include "hud/mapping.hpp"
#include "hud/scene.hpp"
#include "network/device_directory.hpp"
#include "network/health_monitor.hpp"

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace btxr {

enum class AppMode { Hud, Calibration };

struct SceneInputs {
    AppMode mode = AppMode::Hud;
    Color background;
    MappingConfig mapping; // Working mapping in calibration mode.
    CalibrationTarget calibration_target = CalibrationTarget::Mapping;
    Rect roi_px;
    double aspect = 16.0 / 9.0;       // Display width / height.
    std::vector<const Track*> tracks; // Confirmed tracks.
    SelectionState selection;
    // Device state per confirmed marker; a missing entry counts as loading.
    std::unordered_map<MarkerId, DeviceView, MarkerIdHash> devices;
    // Controls of the selected twin's panel (spec 10): highlight, window and
    // drafts, and the latest write per property.
    const ControlPanel* controls = nullptr;
    std::map<std::string, WriteView, std::less<>> writes;
    AuthState auth = AuthState::Active;
    ServerState server = ServerState::Unknown;
    bool frames_fresh = true; // A frame was processed within the last second.
    bool show_center_marker = true;
    bool show_safe_area = true;
    bool camera_feed = false; // Demonstration feed behind the HUD (D-095).
    double camera_feed_brightness = 0.8;
    double time_s = 0.0; // Animation clock (loading pulse).
    std::string camera_description;
    std::vector<SceneNotification> notifications;
    std::optional<SceneNotification> global_status;
};

Scene build_scene(const SceneInputs& in);

} // namespace btxr
