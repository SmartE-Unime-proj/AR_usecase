#pragma once

// A control write and its validated result (spec 10.3, docs/api-s4t.md 6).

#include "model/device.hpp"
#include "model/marker_id.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace btxr {

// One write to one property of a twin: `POST /twin/{uuid}/desired` with that
// property, or `DELETE /twin/{uuid}/desired/{property}` without a value. A
// retry after an unknown outcome resends the same value, which is harmless:
// the value is absolute.
struct ActionInvocation {
    std::string device_id;
    std::string property;
    std::optional<FieldValue> value; // Empty: withdraw the desired value.
    std::string label;               // The control's label, for the HUD.
    std::int64_t device_version = 0; // Twin revision when sent; for the audit log.
    std::string client_request_id;   // For the audit log only: the Twin API has no idempotency keys.
    MarkerId marker;

    bool withdraw() const { return !value.has_value(); }
};

enum class ActionResultKind { Accepted, Completed };

struct ActionResult {
    std::string client_request_id;
    std::string device_id;
    std::optional<std::string> device_name;
    std::string property;
    ActionResultKind result = ActionResultKind::Completed;
    std::int64_t device_version = 0;
    std::string status_code;
    std::string status_label;
    std::string correlation_id = {}; // Links the write to the service's audit record.
};

} // namespace btxr
