#include "actions/control_panel.hpp"

#include "actions/controls.hpp"

#include <algorithm>

namespace btxr {
namespace {

const DeviceControl* find_control(const Device& device, std::string_view property) {
    auto it = std::ranges::find(device.controls, property, &DeviceControl::property);
    return it == device.controls.end() ? nullptr : &*it;
}

// Whether a draft for `control` may stay after a refresh.
bool draft_still_applies(const Device& device, const DeviceControl* control, const FieldValue& draft) {
    if (!control || !device.can_write || control->kind == ControlKind::NotEditable ||
        value_problem(control->rule, draft)) {
        return false;
    }
    const auto& current = control->current();
    return !current || !same_value(*current, draft);
}

} // namespace

void ControlPanel::sync(const Device& device) {
    std::vector<std::string> properties;
    properties.reserve(device.controls.size());
    for (const DeviceControl& c : device.controls) {
        properties.push_back(c.property);
    }

    if (device_id_ != device.device_id) {
        device_id_ = device.device_id;
        drafts_.clear();
        index_ = 0;
        first_ = 0;
    } else if (index_ < properties_.size()) {
        auto it = std::ranges::find(properties, properties_[index_]);
        if (it != properties.end()) {
            index_ = static_cast<std::size_t>(it - properties.begin());
        }
    }
    properties_ = std::move(properties);
    index_ = properties_.empty() ? 0 : std::min(index_, properties_.size() - 1);
    std::erase_if(drafts_, [&](const auto& entry) {
        return !draft_still_applies(device, find_control(device, entry.first), entry.second);
    });
    scroll_to_highlight();
}

void ControlPanel::reset() {
    device_id_.reset();
    properties_.clear();
    drafts_.clear();
    index_ = 0;
    first_ = 0;
}

void ControlPanel::next() {
    if (!properties_.empty()) {
        index_ = (index_ + 1) % properties_.size();
        scroll_to_highlight();
    }
}

void ControlPanel::previous() {
    if (!properties_.empty()) {
        index_ = (index_ + properties_.size() - 1) % properties_.size();
        scroll_to_highlight();
    }
}

Edit ControlPanel::adjust(const Device& device, int direction, bool large) {
    if (device_id_ != device.device_id || properties_.empty()) {
        return {};
    }
    const DeviceControl* control = find_control(device, properties_[index_]);
    if (!control) {
        return {};
    }
    if (!device.can_write) {
        return {EditOutcome::ReadOnlyTwin, "Read-only twin"};
    }
    if (control->kind == ControlKind::NotEditable) {
        return {EditOutcome::NotEditable, control->not_editable_reason};
    }
    auto it = drafts_.find(control->property);
    const std::optional<FieldValue> from =
        it != drafts_.end() ? std::optional(it->second) : draft_base(*control);
    if (!from) {
        return {EditOutcome::NotEditable, control->not_editable_reason};
    }
    std::optional<FieldValue> next = step(*control, *from, direction, large);
    if (!next) {
        return {EditOutcome::NotEditable, control->not_editable_reason};
    }
    if (const auto& current = control->current(); current && same_value(*current, *next)) {
        drop_draft(control->property);
    } else {
        drafts_.insert_or_assign(control->property, std::move(*next));
    }
    return {EditOutcome::Changed, {}};
}

void ControlPanel::drop_draft(std::string_view property) {
    if (auto it = drafts_.find(property); it != drafts_.end()) {
        drafts_.erase(it);
    }
}

std::optional<std::size_t> ControlPanel::highlighted() const {
    if (properties_.empty()) {
        return std::nullopt;
    }
    return index_;
}

const FieldValue* ControlPanel::draft(std::string_view property) const {
    auto it = drafts_.find(property);
    return it == drafts_.end() ? nullptr : &it->second;
}

void ControlPanel::scroll_to_highlight() {
    if (index_ < first_) {
        first_ = index_;
    } else if (index_ >= first_ + kVisibleRows) {
        first_ = index_ + 1 - kVisibleRows;
    }
    const std::size_t last_first = properties_.size() > kVisibleRows ? properties_.size() - kVisibleRows : 0;
    first_ = std::min(first_, last_first);
}

} // namespace btxr
