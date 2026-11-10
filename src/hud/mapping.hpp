#pragma once

// Approximate camera-to-HUD mapping (spec 6).

#include "model/types.hpp"

#include <optional>

namespace btxr {

struct MappingConfig {
    Rect safe_area{0.05, 0.05, 0.90, 0.90};
    double scale = 1.0;
    Vec2 offset{0.0, 0.0};
    bool flip_x = false;
    double nominal_distance_m = 1.5;

    friend bool operator==(const MappingConfig&, const MappingConfig&) = default;
};

// Normalizes a full-frame camera pixel position to the detection region.
Vec2 normalize_to_roi(Vec2 camera_px, const Rect& roi_px);

// Maps an ROI-normalized camera position to unclamped normalized HUD
// coordinates. Horizontal flipping is applied before scale and offset.
Vec2 map_to_hud(Vec2 normalized, const MappingConfig& mapping);

struct OffscreenArrow {
    Vec2 position;     // On the safe-area boundary, normalized HUD coordinates.
    double angle_rad;  // Screen-space direction (pixels, y down) toward the target.
};

// Returns nullopt when `hud` lies within the safe area. Otherwise returns an
// arrow on the safe-area boundary pointing from the safe-area center toward
// the unclamped position. `aspect` is display width / height and is used only
// for the screen-space angle.
std::optional<OffscreenArrow> offscreen_arrow(Vec2 hud, const Rect& safe_area, double aspect);

} // namespace btxr
