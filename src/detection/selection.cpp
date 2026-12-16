#include "detection/selection.hpp"

#include <algorithm>

namespace btxr {
namespace {

const SelectionCandidate* closest_present(std::span<const SelectionCandidate> candidates,
                                          const std::optional<MarkerId>& exclude) {
    const SelectionCandidate* best = nullptr;
    for (const SelectionCandidate& c : candidates) {
        if (!c.present || (exclude && c.id == *exclude)) {
            continue;
        }
        // Ties are broken by identity so that the result is deterministic.
        if (!best || c.distance < best->distance || (c.distance == best->distance && c.id < best->id)) {
            best = &c;
        }
    }
    return best;
}

} // namespace

void SelectionController::select(const MarkerId& id, TimePoint now) {
    state_.selected = id;
    state_.challenger.reset();
    state_.lost = false;
    state_.panel_open = false;
    state_.dwell_progress = 0.0;
    dwell_start_ = now;
}

SelectionEvents SelectionController::update(TimePoint now, std::span<const SelectionCandidate> candidates) {
    SelectionEvents events;

    const SelectionCandidate* current = nullptr;
    if (state_.selected) {
        auto it = std::ranges::find(candidates, *state_.selected, &SelectionCandidate::id);
        if (it != candidates.end()) {
            current = &*it;
        } else {
            // Lost grace expired or the marker was otherwise removed. Any
            // edit lock ends with it.
            state_ = {};
            events.cleared = true;
        }
    }

    if (!current) {
        if (const SelectionCandidate* best = closest_present(candidates, std::nullopt)) {
            select(best->id, now);
            events.selection_changed = true;
        }
        return events;
    }

    if (!current->present) {
        if (!state_.lost) {
            state_.lost = true;
            events.became_lost = true;
        }
        // No replacement during the grace period; dwell resets immediately.
        state_.challenger.reset();
        state_.dwell_progress = 0.0;
        return events;
    }

    if (state_.lost) {
        // A returning observation restores the selection without another
        // dwell if the panel was already open.
        state_.lost = false;
        events.restored = true;
        dwell_start_ = now;
    }

    const SelectionCandidate* challenger =
        state_.locked ? nullptr : closest_present(candidates, state_.selected);
    const double threshold = current->distance * (1.0 - config_.challenger_improvement_ratio);
    if (challenger && challenger->distance < current->distance && challenger->distance <= threshold) {
        if (state_.challenger != challenger->id) {
            state_.challenger = challenger->id;
            challenger_since_ = now;
        } else if (now - challenger_since_ >= config_.switch_delay) {
            select(challenger->id, now);
            events.selection_changed = true;
            return events;
        }
    } else {
        state_.challenger.reset();
    }

    if (!state_.panel_open) {
        const double elapsed = std::chrono::duration<double, std::milli>(now - dwell_start_).count();
        const double total = static_cast<double>(config_.dwell.count());
        state_.dwell_progress = total <= 0.0 ? 1.0 : std::clamp(elapsed / total, 0.0, 1.0);
        if (state_.dwell_progress >= 1.0) {
            state_.panel_open = true;
            events.panel_opened = true;
        }
    }
    return events;
}

void SelectionController::hold(bool on) {
    state_.locked = on && state_.selected.has_value();
    if (state_.locked) {
        state_.challenger.reset();
    }
}

void SelectionController::close_panel(TimePoint now) {
    state_.panel_open = false;
    state_.dwell_progress = 0.0;
    dwell_start_ = now;
}

} // namespace btxr
