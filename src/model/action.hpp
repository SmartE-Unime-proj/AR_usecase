#pragma once

// Action invocation request and validated result (spec 11.6, docs/api.md 6).

#include "model/marker_id.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace btxr {

// Everything the client sends in `POST /action-invocations`, plus the
// action id and label for logs and notifications. A retry after an unknown
// outcome resends the same value, so the idempotent body never changes.
struct ActionInvocation {
    std::string action_instance_id;
    std::string action_id;    // Not sent; for logs and results.
    std::string action_label; // Not sent; for the HUD.
    std::string device_id;
    std::int64_t expected_device_version = 0;
    std::string client_request_id;
    MarkerId marker;
    std::string payload; // S4T only: the desired-values body (D-109).
    // S4T only: the property a clear preset withdraws; sent as a DELETE
    // instead of the payload.
    std::optional<std::string> clear_property = std::nullopt;
};

enum class ActionResultKind { Accepted, Completed };

struct ActionResult {
    std::string client_request_id;
    std::string device_id;
    std::optional<std::string> device_name;
    std::string action_id;
    ActionResultKind result = ActionResultKind::Completed;
    std::int64_t device_version = 0;
    std::string status_code;
    std::string status_label;
    std::string correlation_id = {}; // S4T: links the write to the audit record.
};

} // namespace btxr
