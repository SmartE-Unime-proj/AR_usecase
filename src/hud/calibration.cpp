#include "hud/calibration.hpp"

#include <algorithm>
#include <cmath>

namespace btxr {
namespace {

// Keeps repeated small steps from accumulating visible floating-point noise.
double quantize(double v, double step) {
    return std::round(v / step) * step;
}

// Moves the start of a [start, start + size] span by `delta`, keeping it
// inside [0, 1].
double move_span(double start, double size, double delta) {
    return std::clamp(quantize(start + delta, CalibrationSession::kAreaStep), 0.0, 1.0 - size);
}

// Moves both edges of a span by one step, keeping it inside [0, 1] and no
// smaller than the minimum. At a screen edge the span grows away from it.
void resize_span(double& start, double& size, int direction) {
    constexpr double step = CalibrationSession::kAreaStep;
    const double new_size =
        std::clamp(quantize(size + 2.0 * step * direction, step), CalibrationSession::kMinAreaSize, 1.0);
    start = std::clamp(quantize(start - (new_size - size) / 2.0, step / 2.0), 0.0, 1.0 - new_size);
    size = new_size;
}

} // namespace

CalibrationSession::CalibrationSession(const MappingConfig& original)
    : original_(original), working_(original) {}

CalibrationOutcome CalibrationSession::apply(CalibrationAction action) {
    switch (action) {
    case CalibrationAction::SwitchTarget:
        target_ =
            target_ == CalibrationTarget::Mapping ? CalibrationTarget::SafeArea : CalibrationTarget::Mapping;
        return CalibrationOutcome::Continue;
    case CalibrationAction::Accept:
        return CalibrationOutcome::Accepted;
    case CalibrationAction::Cancel:
        working_ = original_;
        return CalibrationOutcome::Cancelled;
    default:
        break;
    }
    if (target_ == CalibrationTarget::Mapping) {
        apply_mapping(action);
    } else {
        apply_safe_area(action);
    }
    return CalibrationOutcome::Continue;
}

void CalibrationSession::apply_mapping(CalibrationAction action) {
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
    default:
        // Height changes apply to the HUD area only.
        break;
    }
}

void CalibrationSession::apply_safe_area(CalibrationAction action) {
    Rect& a = working_.safe_area;
    switch (action) {
    case CalibrationAction::OffsetLeft:
        a.left = move_span(a.left, a.width, -kAreaStep);
        break;
    case CalibrationAction::OffsetRight:
        a.left = move_span(a.left, a.width, kAreaStep);
        break;
    case CalibrationAction::OffsetUp:
        a.top = move_span(a.top, a.height, -kAreaStep);
        break;
    case CalibrationAction::OffsetDown:
        a.top = move_span(a.top, a.height, kAreaStep);
        break;
    case CalibrationAction::IncreaseScale:
        resize_span(a.left, a.width, 1);
        break;
    case CalibrationAction::DecreaseScale:
        resize_span(a.left, a.width, -1);
        break;
    case CalibrationAction::IncreaseHeight:
        resize_span(a.top, a.height, 1);
        break;
    case CalibrationAction::DecreaseHeight:
        resize_span(a.top, a.height, -1);
        break;
    case CalibrationAction::Reset:
        a = original_.safe_area;
        break;
    default:
        // Flip belongs to the mapping.
        break;
    }
}

} // namespace btxr
