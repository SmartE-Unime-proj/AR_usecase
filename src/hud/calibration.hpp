#pragma once

// Interactive calibration of HUD scale, offset, and horizontal flip (spec 6.4).
// Changes apply to an in-memory working copy immediately; the caller decides
// what to do on accept or cancel.

#include "hud/mapping.hpp"
#include "input/input.hpp"

namespace btxr {

enum class CalibrationOutcome { Continue, Accepted, Cancelled };

class CalibrationSession {
public:
    static constexpr double kOffsetStep = 0.005;
    static constexpr double kScaleStep = 0.01;
    static constexpr double kMinScale = 0.1;
    static constexpr double kMaxScale = 5.0;

    // `original` is restored on cancel. Reset returns scale, offset, and flip
    // to identity while keeping the configured safe area and distance.
    explicit CalibrationSession(const MappingConfig& original);

    CalibrationOutcome apply(CalibrationAction action);

    const MappingConfig& working() const { return working_; }
    const MappingConfig& original() const { return original_; }

private:
    MappingConfig original_;
    MappingConfig working_;
};

} // namespace btxr
