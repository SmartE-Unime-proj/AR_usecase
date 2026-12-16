#pragma once

// Typed, bounded twin representation (spec 11.3-11.5, docs/api-s4t.md 5).
// Values are already validated.

#include "model/marker_id.hpp"
#include "model/types.hpp"

#include <cstddef>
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

// Successful `GET /health`. `status` is always "ok".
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

// A sensor: a reported value that is not a control (D-119).
struct DeviceField {
    std::string id;
    std::string label;
    std::optional<FieldType> type;   // Empty for an unsupported type.
    std::optional<FieldValue> value; // Empty when the field is invalid.
    std::string display;             // The client's own formatting.
    // Field-level validation failure; the device stays usable.
    std::optional<std::string> invalid_reason;
    // An alarm value: shown first, in the warning colour.
    bool alarm = false;

    bool valid() const { return !invalid_reason; }
};

// An `allowed` rule of a twin (docs/api-s4t.md 5): what may be written to
// one property. Bounds and the unit come from the service.
struct ControlRule {
    FieldType type = FieldType::String;
    std::optional<double> minimum;
    std::optional<double> maximum;
    std::vector<FieldValue> choices; // `enum`, in service order; empty when absent.
    std::int64_t max_length = 256;   // Strings, in code points.
    std::string unit;
    std::string description;
};

// How a control is edited (spec 10.2).
enum class ControlKind {
    Toggle,      // boolean
    Choice,      // any rule with `enum`
    Number,      // integer or number with both bounds
    NotEditable, // see DeviceControl::not_editable_reason
};

// Where a desired value stands (docs/api-s4t.md 5).
enum class PropertyState { NoneDesired, Converged, Pending, Unconfirmed, Unknown };

// One panel control: a property the token may set on this twin (spec 10,
// D-117).
struct DeviceControl {
    std::string property;
    std::string label;
    ControlRule rule;
    ControlKind kind = ControlKind::NotEditable;
    std::string not_editable_reason; // "No range", "Text input not supported".
    std::optional<FieldValue> reported;
    std::optional<FieldValue> desired;
    PropertyState state = PropertyState::NoneDesired;
    std::string display;                       // "1500 rpm", "1500 -> 1800 rpm", "- rpm".
    std::optional<std::string> invalid_reason; // The reported value breaks the rule.

    // What a draft starts from and is compared with (spec 10.3).
    const std::optional<FieldValue>& current() const { return desired ? desired : reported; }
};

struct Device {
    std::string device_id;
    std::int64_t version = 0;
    std::optional<std::string> name;
    DeviceStatus status;
    std::vector<DeviceField> fields;       // Shown sensors, alarms first.
    std::size_t hidden_fields = 0;         // Sensors beyond the display bound ("+N more").
    std::optional<std::string> updated_at; // RFC 3339, as received.
    std::vector<DeviceControl> controls;
    bool can_write = false; // The token may set and withdraw desired values.
    // A desired value is still pending, so the twin is worth polling (D-114).
    bool converging = false;
};

} // namespace btxr
