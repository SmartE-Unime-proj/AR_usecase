#include "actions/controls.hpp"

#include "network/api_schema.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace btxr {
namespace {

std::optional<double> as_number(const FieldValue& v) {
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return static_cast<double>(*i);
    }
    if (const double* d = std::get_if<double>(&v)) {
        return *d;
    }
    return std::nullopt;
}

bool has_range(const ControlRule& rule) {
    return rule.minimum && rule.maximum && *rule.minimum <= *rule.maximum;
}

bool numeric(FieldType t) {
    return t == FieldType::Integer || t == FieldType::Float;
}

// Rounds `v` to the decimal places of a fractional `step`, so 0.1 + 0.02 is
// 0.12. Whole steps keep the value's own decimals (205.5 + 5 is 210.5).
double round_to_step(double v, double step) {
    if (step >= 1.0) {
        return v;
    }
    const double scale = std::pow(10.0, std::ceil(-std::log10(step)));
    return std::round(v * scale) / scale;
}

std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace

ControlKind control_kind(const ControlRule& rule) {
    if (!rule.choices.empty()) {
        return ControlKind::Choice;
    }
    if (rule.type == FieldType::Boolean) {
        return ControlKind::Toggle;
    }
    if (numeric(rule.type) && has_range(rule)) {
        return ControlKind::Number;
    }
    return ControlKind::NotEditable;
}

std::string not_editable_reason(const ControlRule& rule) {
    if (control_kind(rule) != ControlKind::NotEditable) {
        return {};
    }
    return numeric(rule.type) ? "No range" : "Text input not supported";
}

std::optional<std::string> value_problem(const ControlRule& rule, const FieldValue& value) {
    const bool type_ok = (rule.type == FieldType::Boolean && std::holds_alternative<bool>(value)) ||
                         (rule.type == FieldType::Integer && std::holds_alternative<std::int64_t>(value)) ||
                         (rule.type == FieldType::Float && as_number(value)) ||
                         (rule.type == FieldType::String && std::holds_alternative<std::string>(value));
    if (!type_ok) {
        return "Wrong type";
    }
    if (auto n = as_number(value);
        n && ((rule.minimum && *n < *rule.minimum) || (rule.maximum && *n > *rule.maximum))) {
        return "Out of range";
    }
    if (!rule.choices.empty() &&
        std::ranges::none_of(rule.choices, [&](const FieldValue& c) { return same_value(c, value); })) {
        return "Not an allowed value";
    }
    if (const auto* s = std::get_if<std::string>(&value);
        s && static_cast<std::int64_t>(code_points(*s)) > rule.max_length) {
        return "Too long";
    }
    return std::nullopt;
}

double number_step(const ControlRule& rule) {
    // A Number control has both bounds; value_or only satisfies the checker.
    const double span = has_range(rule) ? rule.maximum.value_or(0.0) - rule.minimum.value_or(0.0) : 0.0;
    double step = 1.0;
    if (span > 0.0) {
        const double raw = span / 50.0;
        const double magnitude = std::pow(10.0, std::floor(std::log10(raw)));
        // Nearest of 1, 2, 5 and 10 times the magnitude, on a log scale.
        double best = magnitude;
        for (double m : {2.0, 5.0, 10.0}) {
            if (std::abs(std::log(raw / (m * magnitude))) < std::abs(std::log(raw / best))) {
                best = m * magnitude;
            }
        }
        step = best;
    }
    if (rule.type == FieldType::Integer) {
        step = std::max(1.0, std::round(step));
    }
    return step;
}

std::optional<FieldValue> step(const DeviceControl& control, const FieldValue& from, int direction,
                               bool large) {
    const int dir = direction < 0 ? -1 : 1;
    switch (control.kind) {
    case ControlKind::Toggle: {
        const bool* b = std::get_if<bool>(&from);
        return FieldValue{!(b && *b)};
    }
    case ControlKind::Choice: {
        const auto& choices = control.rule.choices;
        auto it = std::ranges::find_if(choices, [&](const FieldValue& c) { return same_value(c, from); });
        if (it == choices.end()) {
            return choices.front();
        }
        const auto n = static_cast<std::ptrdiff_t>(choices.size());
        const std::ptrdiff_t i = (std::distance(choices.begin(), it) + dir + n) % n;
        return choices[static_cast<std::size_t>(i)];
    }
    case ControlKind::Number: {
        const double lo = control.rule.minimum.value_or(0.0);
        const double hi = control.rule.maximum.value_or(lo);
        const double unit = number_step(control.rule);
        const double current = as_number(from).value_or(lo);
        double next = current + dir * unit * (large ? 10.0 : 1.0);
        next = std::clamp(round_to_step(next, unit), lo, hi);
        if (control.rule.type == FieldType::Integer) {
            return FieldValue{static_cast<std::int64_t>(std::llround(next))};
        }
        return FieldValue{next};
    }
    case ControlKind::NotEditable:
        break;
    }
    return std::nullopt;
}

std::optional<FieldValue> draft_base(const DeviceControl& control) {
    if (const auto& current = control.current()) {
        return current;
    }
    switch (control.kind) {
    case ControlKind::Toggle:
        return FieldValue{false};
    case ControlKind::Choice:
        return control.rule.choices.front();
    case ControlKind::Number:
        if (control.rule.type == FieldType::Integer) {
            return FieldValue{static_cast<std::int64_t>(std::llround(control.rule.minimum.value_or(0.0)))};
        }
        return FieldValue{control.rule.minimum.value_or(0.0)};
    case ControlKind::NotEditable:
        break;
    }
    return std::nullopt;
}

std::string format_value(const FieldValue& value, std::string_view unit) {
    std::string text;
    if (const bool* b = std::get_if<bool>(&value)) {
        text = *b ? "Yes" : "No";
    } else if (const auto* i = std::get_if<std::int64_t>(&value)) {
        text = std::to_string(*i);
    } else if (const double* d = std::get_if<double>(&value)) {
        text = format_number(*d);
    } else {
        text = std::get<std::string>(value);
    }
    if (!unit.empty()) {
        text += ' ';
        text += unit;
    }
    return text;
}

bool same_value(const FieldValue& a, const FieldValue& b) {
    auto na = as_number(a);
    auto nb = as_number(b);
    if (na && nb) {
        return *na == *nb;
    }
    return a == b;
}

std::string control_label(std::string_view property, std::string_view unit) {
    std::string_view words = property;
    if (const auto cut = property.rfind('_'); cut != std::string_view::npos && cut > 0 && !unit.empty()) {
        const std::string last = lower(property.substr(cut + 1));
        if (last == lower(unit) || (last == "pct" && unit == "%")) {
            words = property.substr(0, cut);
        }
    }
    std::string s(words);
    std::ranges::replace(s, '_', ' ');
    if (!s.empty()) {
        s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    }
    return truncate_code_points(std::move(s), kMaxFieldLabel);
}

bool is_alarm(std::string_view key, const FieldValue& value) {
    if (lower(key).find("alarm") == std::string::npos) {
        return false;
    }
    if (const bool* b = std::get_if<bool>(&value)) {
        return *b;
    }
    if (const auto* s = std::get_if<std::string>(&value)) {
        return !s->empty();
    }
    return as_number(value).value_or(0.0) != 0.0;
}

} // namespace btxr
