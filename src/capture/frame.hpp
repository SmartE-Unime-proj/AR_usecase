#pragma once

#include "model/types.hpp"

#include <cstdint>
#include <vector>

namespace btxr {

// 8-bit luminance image extracted from a YUV422 capture. Rows are tightly
// packed (stride == width).
struct GrayFrame {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;
    std::uint64_t sequence = 0;
    TimePoint capture_time{};
};

} // namespace btxr
