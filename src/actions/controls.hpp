#pragma once

// Rules, value editing and labels for panel controls (spec 10.1-10.3,
// D-117, D-119). Pure: shared by the Twin API parser, the draft editor and
// the check before a write.

#include "model/device.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace btxr {

// How a rule is edited, and why it cannot be (empty when it can).
ControlKind control_kind(const ControlRule& rule);
std::string not_editable_reason(const ControlRule& rule);

// Why `value` breaks `rule` ("Wrong type", "Out of range", "Not an allowed
// value", "Too long"), or nothing. A boolean is never a number.
std::optional<std::string> value_problem(const ControlRule& rule, const FieldValue& value);

// (max - min) / 50 rounded to 1, 2 or 5 times a power of ten; whole and at
// least 1 for integers. Only meaningful for a Number control.
double number_step(const ControlRule& rule);

// `from` moved one step in `direction` (+1 or -1); `large` steps ten times
// as far. Toggles flip and choices wrap. Nothing for a control that cannot
// be edited.
std::optional<FieldValue> step(const DeviceControl& control, const FieldValue& from, int direction,
                               bool large);

// The value a new draft starts from: desired, else reported, else false,
// the first choice or the minimum.
std::optional<FieldValue> draft_base(const DeviceControl& control);

// "Yes"/"No", the number or the text, then the unit if any.
std::string format_value(const FieldValue& value, std::string_view unit);

// Equal values; integers and numbers compare by value, a boolean only with
// a boolean.
bool same_value(const FieldValue& a, const FieldValue& b);

// "spindle_speed_setpoint_rpm" with unit "rpm" -> "Spindle speed setpoint".
// A trailing word that repeats the unit is dropped (`pct` counts as `%`).
std::string control_label(std::string_view property, std::string_view unit);

// A sensor reporting an alarm: the key contains "alarm" (any case) and the
// value is a non-empty string, true or non-zero.
bool is_alarm(std::string_view key, const FieldValue& value);

} // namespace btxr
