#pragma once

#include "model/marker_id.hpp"
#include "model/types.hpp"

#include <array>
#include <cstdint>

namespace btxr {

// One AprilTag detection in one processed frame (spec 2.1, 7.5).
// Coordinates are full-frame camera pixels.
struct Observation {
    MarkerId id;
    std::array<Vec2, 4> corners{};
    Vec2 center;
    int hamming = 0;
    double decision_margin = 0.0;
    std::uint64_t frame_sequence = 0;
    TimePoint capture_time{};
};

} // namespace btxr
