#pragma once

// Interactive calibration of HUD scale, offset, and horizontal flip (spec 6.4),
// plus the HUD safe area (D-069). Changes apply to an in-memory working copy
// immediately; the caller decides what to do on accept or cancel.

#include "hud/mapping.hpp"
#include "input/input.hpp"

namespace btxr {

enum class CalibrationOutcome { Continue, Accepted, Cancelled };

// What arrows and Shift+arrows adjust.
enum class CalibrationTarget { Mapping, SafeArea };

class CalibrationSession {
public:
    static constexpr double kOffsetStep = 0.005;
    static constexpr double kScaleStep = 0.01;
    static constexpr double kMinScale = 0.1;
    static constexpr double kMaxScale = 5.0;
    static constexpr double kAreaStep = 0.005; // Per edge; a resize moves both edges.
    static constexpr double kMinAreaSize = 0.2;

    // `original` is restored on cancel. In the Mapping target, Reset returns
    // scale, offset, and flip to identity while keeping the safe area and
    // distance. In the SafeArea target it restores the original safe area.
    explicit CalibrationSession(const MappingConfig& original);

    CalibrationOutcome apply(CalibrationAction action);

    const MappingConfig& working() const { return working_; }
    const MappingConfig& original() const { return original_; }
    CalibrationTarget target() const { return target_; }

private:
    void apply_mapping(CalibrationAction action);
    void apply_safe_area(CalibrationAction action);

    MappingConfig original_;
    MappingConfig working_;
    CalibrationTarget target_ = CalibrationTarget::Mapping;
};

} // namespace btxr
