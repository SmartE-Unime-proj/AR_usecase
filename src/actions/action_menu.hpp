#pragma once

// Highlighted entry of the panel's action menu (spec 10.1). Pure state: the
// application syncs it with the selected device's actions every frame.

#include "model/device.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace btxr {

class ActionMenu {
public:
    // A new device starts at the first action. The same device keeps the
    // highlighted action across refreshes by instance id, or clamps the
    // position if that action is gone.
    void sync(std::string_view device_id, std::span<const DeviceAction> actions);

    // Move the highlight, wrapping around. No effect without actions.
    void next();
    void previous();

    // Forget the device (panel closed): the next sync starts at the top.
    void reset();

    std::optional<std::size_t> highlighted() const;

private:
    std::optional<std::string> device_id_;
    std::vector<std::string> instance_ids_;
    std::size_t index_ = 0;
};

} // namespace btxr
