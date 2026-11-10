#include "hud/mapping.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace btxr {

Vec2 normalize_to_roi(Vec2 camera_px, const Rect& roi_px) {
    return {(camera_px.x - roi_px.left) / roi_px.width, (camera_px.y - roi_px.top) / roi_px.height};
}

Vec2 map_to_hud(Vec2 normalized, const MappingConfig& m) {
    double nx = m.flip_x ? 1.0 - normalized.x : normalized.x;
    double raw_x = nx * m.scale + m.offset.x;
    double raw_y = normalized.y * m.scale + m.offset.y;
    return {m.safe_area.left + raw_x * m.safe_area.width,
            m.safe_area.top + raw_y * m.safe_area.height};
}

std::optional<OffscreenArrow> offscreen_arrow(Vec2 hud, const Rect& safe, double aspect) {
    if (safe.contains(hud)) {
        return std::nullopt;
    }
    Vec2 c = safe.center();
    Vec2 d = hud - c;
    // Parameter at which the ray from the center leaves the rectangle.
    double tx = d.x != 0.0 ? (safe.width / 2.0) / std::abs(d.x) : std::numeric_limits<double>::infinity();
    double ty = d.y != 0.0 ? (safe.height / 2.0) / std::abs(d.y) : std::numeric_limits<double>::infinity();
    double t = std::min({tx, ty, 1.0});
    Vec2 pos = c + d * t;
    // Guard against rounding placing the point marginally outside.
    pos.x = std::clamp(pos.x, safe.left, safe.right());
    pos.y = std::clamp(pos.y, safe.top, safe.bottom());
    double angle = std::atan2(d.y, d.x * aspect);
    return OffscreenArrow{pos, angle};
}

} // namespace btxr
