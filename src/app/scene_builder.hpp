#pragma once

#include "detection/marker_tracker.hpp"
#include "detection/selection.hpp"
#include "hud/mapping.hpp"
#include "hud/scene.hpp"

#include <optional>
#include <string>
#include <vector>

namespace btxr {

enum class AppMode { Hud, Calibration };

struct SceneInputs {
    AppMode mode = AppMode::Hud;
    Color background;
    MappingConfig mapping; // Working mapping in calibration mode.
    Rect roi_px;
    double aspect = 16.0 / 9.0;       // Display width / height.
    std::vector<const Track*> tracks; // Confirmed tracks.
    SelectionState selection;
    std::string camera_description;
    std::vector<SceneNotification> notifications;
    std::optional<SceneNotification> global_status;
};

Scene build_scene(const SceneInputs& in);

} // namespace btxr
