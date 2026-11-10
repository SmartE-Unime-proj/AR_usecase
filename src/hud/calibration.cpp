#include "hud/calibration.hpp"

#include <algorithm>
#include <cmath>

namespace btxr {
namespace {

// Keeps repeated small steps from accumulating visible floating-point noise.
double quantize(double v, double step) {
    return std::round(v / step) * step;
}

} // namespace

CalibrationSession::CalibrationSession(const MappingConfig& original)
    : original_(original), working_(original) {}

CalibrationOutcome CalibrationSession::apply(CalibrationAction action) {
    switch (action) {
    case CalibrationAction::OffsetLeft:
        working_.offset.x = quantize(working_.offset.x - kOffsetStep, kOffsetStep);
        break;
    case CalibrationAction::OffsetRight:
        working_.offset.x = quantize(working_.offset.x + kOffsetStep, kOffsetStep);
        break;
    case CalibrationAction::OffsetUp:
        working_.offset.y = quantize(working_.offset.y - kOffsetStep, kOffsetStep);
        break;
    case CalibrationAction::OffsetDown:
        working_.offset.y = quantize(working_.offset.y + kOffsetStep, kOffsetStep);
        break;
    case CalibrationAction::IncreaseScale:
        working_.scale = std::clamp(quantize(working_.scale + kScaleStep, kScaleStep), kMinScale, kMaxScale);
        break;
    case CalibrationAction::DecreaseScale:
        working_.scale = std::clamp(quantize(working_.scale - kScaleStep, kScaleStep), kMinScale, kMaxScale);
        break;
    case CalibrationAction::ToggleFlipX:
        working_.flip_x = !working_.flip_x;
        break;
    case CalibrationAction::Reset:
        working_.scale = 1.0;
        working_.offset = {0.0, 0.0};
        working_.flip_x = false;
        break;
    case CalibrationAction::Accept:
        return CalibrationOutcome::Accepted;
    case CalibrationAction::Cancel:
        working_ = original_;
        return CalibrationOutcome::Cancelled;
    }
    return CalibrationOutcome::Continue;
}

} // namespace btxr
