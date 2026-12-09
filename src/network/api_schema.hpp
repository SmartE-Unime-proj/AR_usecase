#pragma once

// JSON schema validation for device-service responses (spec 11, docs/api.md).
// nlohmann/json stays inside api_schema.cpp; callers only see project types.

#include "model/action.hpp"
#include "model/device.hpp"
#include "model/marker_id.hpp"

#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace btxr {

// Defensive bounds (spec 11.9, docs/api.md 3.2). Lengths are in code points.
inline constexpr std::size_t kMaxDeviceName = 80;
inline constexpr std::size_t kMaxStatusLabel = 40;
inline constexpr std::size_t kMaxFieldLabel = 40;
inline constexpr std::size_t kMaxFormattedValue = 40;
inline constexpr std::size_t kMaxFields = 16;
inline constexpr std::size_t kMaxActions = 4;
inline constexpr std::size_t kMaxActionLabel = 48;
inline constexpr std::size_t kMaxDisabledReason = 80;
inline constexpr std::size_t kMaxErrorMessage = 256;
inline constexpr std::size_t kMaxResponseBytes = 65536;
inline constexpr int kSchemaVersion = 1;

struct ApiError {
    std::string code;
    std::string message; // Truncated to kMaxErrorMessage code points.
    bool retryable = false;
    std::string correlation_id;
};

// Number of code points in valid UTF-8.
std::size_t code_points(std::string_view s);
// The first `max` code points of valid UTF-8.
std::string truncate_code_points(std::string s, std::size_t max);
// RFC 3339 date-time: YYYY-MM-DDTHH:MM:SS[.frac](Z|+HH:MM|-HH:MM).
bool is_rfc3339(std::string_view s);
// Shortest readable form of a number for the HUD ("%.6g").
std::string format_number(double v);

// device_id and action_instance_id: [A-Za-z0-9._-]{1,64}.
bool is_valid_device_id(std::string_view id);
// action_id, status code and field id: [a-z][a-z0-9_.-]{0,63}.
bool is_valid_code(std::string_view code);

// Request paths (docs/api.md 4, 5). Callers pass validated identifiers.
std::string marker_path(const MarkerId& marker);
std::string device_path(std::string_view device_id);
std::string health_path();
std::string action_invocations_path();

// The `POST /action-invocations` body (docs/api.md 6.1). Keys are written in
// a fixed order, so the same invocation always serializes to the same bytes.
std::string serialize_action_invocation(const ActionInvocation& invocation);

// Each parser rejects the whole response with a reason, or returns a fully
// validated value. Field-level problems are recorded on the field instead.
std::expected<MarkerBinding, std::string> parse_marker_binding(std::string_view body,
                                                               const MarkerId& requested);
std::expected<Device, std::string> parse_device(std::string_view body, std::string_view requested_device_id);

// `{"schema_version": 1, "status": "ok"}` (docs/api.md 10).
std::expected<ServiceHealth, std::string> parse_service_health(std::string_view body);

// Validates an action result against the invocation it answers (docs/api.md 6.4).
std::expected<ActionResult, std::string> parse_action_result(std::string_view body,
                                                             const ActionInvocation& requested);

// Reads the structured error body (spec 11.8); nothing if it is malformed.
std::optional<ApiError> parse_api_error(std::string_view body);

} // namespace btxr
