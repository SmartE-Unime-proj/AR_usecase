#include "actions/action_menu.hpp"

#include <algorithm>

namespace btxr {

void ActionMenu::sync(std::string_view device_id, std::span<const DeviceAction> actions) {
    std::vector<std::string> ids;
    ids.reserve(actions.size());
    for (const DeviceAction& a : actions) {
        ids.push_back(a.action_instance_id);
    }

    if (!device_id_ || *device_id_ != device_id) {
        device_id_ = std::string(device_id);
        index_ = 0;
    } else if (index_ < instance_ids_.size()) {
        auto it = std::ranges::find(ids, instance_ids_[index_]);
        if (it != ids.end()) {
            index_ = static_cast<std::size_t>(it - ids.begin());
        }
    }
    instance_ids_ = std::move(ids);
    if (!instance_ids_.empty()) {
        index_ = std::min(index_, instance_ids_.size() - 1);
    }
}

void ActionMenu::next() {
    if (!instance_ids_.empty()) {
        index_ = (index_ + 1) % instance_ids_.size();
    }
}

void ActionMenu::previous() {
    if (!instance_ids_.empty()) {
        index_ = (index_ + instance_ids_.size() - 1) % instance_ids_.size();
    }
}

void ActionMenu::reset() {
    device_id_.reset();
    instance_ids_.clear();
    index_ = 0;
}

std::optional<std::size_t> ActionMenu::highlighted() const {
    if (!device_id_ || instance_ids_.empty()) {
        return std::nullopt;
    }
    return index_;
}

} // namespace btxr
