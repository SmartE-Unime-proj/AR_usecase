#pragma once

// Typed, bounded device representation returned by the device service
// (spec 11.3-11.5, docs/api.md 4-5). Values are already validated.

#include "model/marker_id.hpp"
#include "model/types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace btxr {

struct MarkerBinding {
    MarkerId marker;
    std::string device_id;
    std::int64_t binding_version = 0;
};

// Successful `GET /health` (docs/api.md 10). `status` is always "ok".
struct ServiceHealth {
    std::string status;
};

struct DeviceStatus {
    std::string code;
    Severity severity = Severity::Unknown;
    std::string label;
};

enum class FieldType { Boolean, Integer, Float, String };

using FieldValue = std::variant<bool, std::int64_t, double, std::string>;

struct DeviceField {
    std::string id;
    std::string label;
    std::optional<FieldType> type;   // Empty for an unsupported type.
    std::optional<FieldValue> value; // Empty when the field is invalid.
    std::string display;             // `formatted`, or the client's own formatting.
    std::optional<double> minimum;
    std::optional<double> maximum;
    // Field-level validation failure (docs/api.md 5.3); the device stays usable.
    std::optional<std::string> invalid_reason;

    bool valid() const { return !invalid_reason; }
};

enum class ActionKind { Acknowledge, Command };

// Parsed and validated in phase 2, displayed and invoked from phase 3.
struct DeviceAction {
    std::string action_instance_id;
    std::string action_id;
    std::string label;
    ActionKind kind = ActionKind::Acknowledge;
    bool enabled = false;
    std::optional<std::string> disabled_reason;
    std::int64_t expected_device_version = 0;
    // S4T only: the JSON body of `POST /twin/{uuid}/desired` (D-109), or the
    // property a clear preset withdraws with a DELETE.
    std::string payload;
    std::optional<std::string> clear_property = std::nullopt;
};

struct Device {
    std::string device_id;
    std::int64_t version = 0;
    std::optional<std::string> name;
    DeviceStatus status;
    std::vector<DeviceField> fields;
    std::optional<std::string> updated_at; // RFC 3339, as received.
    std::vector<DeviceAction> actions;
    // S4T: a desired value is still pending, so the twin is worth polling.
    bool converging = false;
};

} // namespace btxr
