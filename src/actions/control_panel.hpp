#pragma once

// The selected twin's control list: highlight, scroll window and drafts
// (spec 10.1, 10.3, D-117). Pure state; the application syncs it with the
// selected twin every frame and forgets it when the panel closes.

#include "model/device.hpp"

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace btxr {

enum class EditOutcome {
    Changed,      // The draft changed (or was dropped by stepping back).
    NoControl,    // Nothing highlighted, or not the synced twin.
    ReadOnlyTwin, // `can_write` is false.
    NotEditable,  // The highlighted control cannot be edited.
};

struct Edit {
    EditOutcome outcome = EditOutcome::NoControl;
    std::string reason; // ReadOnlyTwin and NotEditable.
};

class ControlPanel {
public:
    static constexpr std::size_t kVisibleRows = 6;

    // A new twin starts at the first control without drafts. The same twin
    // keeps the highlight on its property (or clamps the position when the
    // control is gone) and drops drafts that no longer apply: the control is
    // gone or not editable, the twin is read-only, the rule refuses the value,
    // or the value equals the current one.
    void sync(const Device& device);

    // The panel closed: forget the twin and every draft.
    void reset();

    // Move the highlight, wrapping around.
    void next();
    void previous();

    // Left/Right on the highlighted control of `device`, the synced twin.
    Edit adjust(const Device& device, int direction, bool large);

    void drop_draft(std::string_view property);

    std::optional<std::size_t> highlighted() const;
    std::size_t first_visible() const { return first_; }
    const FieldValue* draft(std::string_view property) const;
    bool has_drafts() const { return !drafts_.empty(); }
    const std::optional<std::string>& device_id() const { return device_id_; }

private:
    void scroll_to_highlight();

    std::optional<std::string> device_id_;
    std::vector<std::string> properties_;
    std::size_t index_ = 0;
    std::size_t first_ = 0;
    std::map<std::string, FieldValue, std::less<>> drafts_;
};

} // namespace btxr
