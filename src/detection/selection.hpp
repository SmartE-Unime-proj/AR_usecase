#pragma once

// Center-target selection with hysteresis and dwell (spec 8).

#include "model/marker_id.hpp"
#include "model/types.hpp"

#include <optional>
#include <span>

namespace btxr {

struct SelectionConfig {
    Millis switch_delay{1000};
    double challenger_improvement_ratio = 0.10;
    Millis dwell{1000};
};

struct SelectionCandidate {
    MarkerId id;
    double distance = 0.0; // center_distance() of the smoothed center.
    bool present = true;   // false while the marker is not being detected.
};

struct SelectionState {
    std::optional<MarkerId> selected;
    std::optional<MarkerId> challenger;
    bool lost = false;
    bool panel_open = false;
    bool locked = false;         // Edit lock (spec 8.6): no replacement while set.
    double dwell_progress = 0.0; // 0..1, meaningful while the panel is closed.
};

struct SelectionEvents {
    bool selection_changed = false;
    bool panel_opened = false;
    bool became_lost = false;
    bool restored = false;
    bool cleared = false;
};

class SelectionController {
public:
    explicit SelectionController(SelectionConfig config) : config_(config) {}

    // `candidates` are the confirmed markers. The selected marker remains
    // bound while it is listed; the tracker removes it after the lost grace.
    SelectionEvents update(TimePoint now, std::span<const SelectionCandidate> candidates);

    // Closes the panel (Back). Dwell restarts from `now`.
    void close_panel(TimePoint now);

    // Edit lock (spec 8.6, D-118): while held, no challenger is tracked or
    // promoted. Has no effect without a selection; ends when the selection
    // is cleared.
    void hold(bool on);

    const SelectionState& state() const { return state_; }

private:
    void select(const MarkerId& id, TimePoint now);

    SelectionConfig config_;
    SelectionState state_;
    TimePoint dwell_start_{};
    TimePoint challenger_since_{};
};

} // namespace btxr
