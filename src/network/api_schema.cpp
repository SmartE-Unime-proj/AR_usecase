#include "network/api_schema.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>

namespace btxr {
namespace {

using json = nlohmann::json;

// Internal only: converted to std::expected at the parser boundary, like the
// configuration reader.
struct SchemaError {
    std::string message;
};

std::size_t code_points(std::string_view s) {
    // Input is valid UTF-8 (the JSON parser rejects anything else), so every
    // byte that is not a continuation byte starts a code point.
    std::size_t n = 0;
    for (char c : s) {
        n += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    }
    return n;
}

std::string truncate_code_points(std::string s, std::size_t max) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80 && n++ == max) {
            s.resize(i);
            break;
        }
    }
    return s;
}

bool is_token_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
           c == '_' || c == '-';
}

bool is_digits(std::string_view s, std::size_t pos, std::size_t count) {
    if (pos + count > s.size()) {
        return false;
    }
    for (std::size_t i = pos; i < pos + count; ++i) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
    }
    return true;
}

int number_at(std::string_view s, std::size_t pos, std::size_t count) {
    int v = 0;
    for (std::size_t i = pos; i < pos + count; ++i) {
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

// RFC 3339 date-time: YYYY-MM-DDTHH:MM:SS[.frac](Z|+HH:MM|-HH:MM).
bool is_rfc3339(std::string_view s) {
    if (s.size() < 20 || !is_digits(s, 0, 4) || s[4] != '-' || !is_digits(s, 5, 2) || s[7] != '-' ||
        !is_digits(s, 8, 2) || s[10] != 'T' || !is_digits(s, 11, 2) || s[13] != ':' || !is_digits(s, 14, 2) ||
        s[16] != ':' || !is_digits(s, 17, 2)) {
        return false;
    }
    const int month = number_at(s, 5, 2), day = number_at(s, 8, 2);
    if (month < 1 || month > 12 || day < 1 || day > 31 || number_at(s, 11, 2) > 23 ||
        number_at(s, 14, 2) > 59 || number_at(s, 17, 2) > 60) {
        return false;
    }
    std::size_t pos = 19;
    if (s[pos] == '.') {
        const std::size_t start = ++pos;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
            ++pos;
        }
        if (pos == start || pos - start > 9) {
            return false;
        }
    }
    std::string_view zone = s.substr(pos);
    if (zone == "Z") {
        return true;
    }
    return zone.size() == 6 && (zone[0] == '+' || zone[0] == '-') && is_digits(zone, 1, 2) &&
           zone[3] == ':' && is_digits(zone, 4, 2) && number_at(zone, 1, 2) <= 23 &&
           number_at(zone, 4, 2) <= 59;
}

std::string format_number(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

// Typed accessors on one JSON object; `path` names it in error messages.
class Object {
public:
    Object(const json& j, std::string path) : j_(j), path_(std::move(path)) {
        if (!j_.is_object()) {
            throw SchemaError{path_ + " must be an object"};
        }
    }

    // Present and not null.
    const json* optional(const char* key) const {
        auto it = j_.find(key);
        return it == j_.end() || it->is_null() ? nullptr : &*it;
    }

    const json& required(const char* key) const {
        const json* v = optional(key);
        if (!v) {
            throw SchemaError{name(key) + " is required"};
        }
        return *v;
    }

    std::string string(const char* key) const { return as_string(required(key), key); }

    std::optional<std::string> optional_string(const char* key) const {
        const json* v = optional(key);
        return v ? std::optional(as_string(*v, key)) : std::nullopt;
    }

    // Plain text with a length in code points.
    std::string text(const char* key, std::size_t min, std::size_t max) const {
        return check_length(string(key), key, min, max);
    }

    std::optional<std::string> optional_text(const char* key, std::size_t min, std::size_t max) const {
        auto s = optional_string(key);
        return s ? std::optional(check_length(std::move(*s), key, min, max)) : std::nullopt;
    }

    std::int64_t integer(const char* key, std::int64_t min = std::numeric_limits<std::int64_t>::min()) const {
        const json& v = required(key);
        if (!v.is_number_integer() ||
            (v.is_number_unsigned() &&
             v.get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))) {
            throw SchemaError{name(key) + " must be an integer"};
        }
        const auto value = v.get<std::int64_t>();
        if (value < min) {
            throw SchemaError{name(key) + " must be >= " + std::to_string(min)};
        }
        return value;
    }

    bool boolean(const char* key) const {
        const json& v = required(key);
        if (!v.is_boolean()) {
            throw SchemaError{name(key) + " must be a boolean"};
        }
        return v.get<bool>();
    }

    const json* optional_array(const char* key, std::size_t max_items) const {
        const json* v = optional(key);
        if (!v) {
            return nullptr;
        }
        if (!v->is_array()) {
            throw SchemaError{name(key) + " must be an array"};
        }
        if (v->size() > max_items) {
            throw SchemaError{name(key) + " has " + std::to_string(v->size()) + " items; the limit is " +
                              std::to_string(max_items)};
        }
        return v;
    }

    std::string name(std::string_view key) const { return path_ + "." + std::string(key); }

private:
    std::string as_string(const json& v, const char* key) const {
        if (!v.is_string()) {
            throw SchemaError{name(key) + " must be a string"};
        }
        return v.get<std::string>();
    }

    std::string check_length(std::string s, const char* key, std::size_t min, std::size_t max) const {
        const std::size_t n = code_points(s);
        if (n < min || n > max) {
            throw SchemaError{name(key) + " must have " + std::to_string(min) + ".." + std::to_string(max) +
                              " characters"};
        }
        return s;
    }

    const json& j_;
    std::string path_;
};

json parse_object(std::string_view body) {
    json doc = json::parse(body, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded()) {
        throw SchemaError{"response is not valid JSON"};
    }
    if (!doc.is_object()) {
        throw SchemaError{"response must be a JSON object"};
    }
    return doc;
}

void check_schema_version(const Object& o) {
    if (o.integer("schema_version") != kSchemaVersion) {
        throw SchemaError{"unsupported schema_version (expected 1)"};
    }
}

Severity parse_severity(std::string_view s) {
    if (s == "normal")
        return Severity::Normal;
    if (s == "info")
        return Severity::Info;
    if (s == "warning")
        return Severity::Warning;
    if (s == "critical")
        return Severity::Critical;
    return Severity::Unknown; // Includes values from a newer service.
}

std::optional<FieldType> parse_field_type(std::string_view s) {
    if (s == "boolean")
        return FieldType::Boolean;
    if (s == "integer")
        return FieldType::Integer;
    if (s == "float")
        return FieldType::Float;
    if (s == "string")
        return FieldType::String;
    return std::nullopt;
}

// Value-level checks that invalidate only this field (docs/api.md 5.3).
// Returns the reason, or nothing if the field is valid.
std::optional<std::string> check_field_value(const json* value, const Object& o, DeviceField& f) {
    if (!f.type) {
        return "unsupported type";
    }
    if (!value) {
        return "value missing";
    }
    std::optional<double> numeric;
    switch (*f.type) {
    case FieldType::Boolean:
        if (!value->is_boolean())
            return "value is not a boolean";
        f.value = value->get<bool>();
        break;
    case FieldType::Integer:
        if (!value->is_number_integer() ||
            (value->is_number_unsigned() &&
             value->get<std::uint64_t>() >
                 static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))) {
            return "value is not an integer";
        }
        f.value = value->get<std::int64_t>();
        numeric = static_cast<double>(value->get<std::int64_t>());
        break;
    case FieldType::Float:
        if (!value->is_number() || !std::isfinite(value->get<double>()))
            return "value is not a finite number";
        f.value = value->get<double>();
        numeric = value->get<double>();
        break;
    case FieldType::String:
        if (!value->is_string())
            return "value is not a string";
        f.value = value->get<std::string>();
        break;
    }

    for (auto [key, out] : {std::pair{"minimum", &f.minimum}, std::pair{"maximum", &f.maximum}}) {
        if (const json* bound = o.optional(key)) {
            if (!bound->is_number() || !std::isfinite(bound->get<double>())) {
                return std::string(key) + " is not a number";
            }
            *out = bound->get<double>();
        }
    }
    if (numeric) {
        if (f.minimum && f.maximum && *f.minimum > *f.maximum)
            return "minimum exceeds maximum";
        if ((f.minimum && *numeric < *f.minimum) || (f.maximum && *numeric > *f.maximum))
            return "value out of range";
    }

    if (const json* formatted = o.optional("formatted")) {
        if (!formatted->is_string())
            return "formatted is not a string";
        f.display = formatted->get<std::string>();
    } else if (const auto* b = std::get_if<bool>(&*f.value)) {
        f.display = *b ? "Yes" : "No";
    } else if (const auto* i = std::get_if<std::int64_t>(&*f.value)) {
        f.display = std::to_string(*i);
    } else if (const auto* d = std::get_if<double>(&*f.value)) {
        f.display = format_number(*d);
    } else {
        f.display = std::get<std::string>(*f.value);
    }
    if (code_points(f.display) > kMaxFormattedValue) {
        return "display text longer than 40 characters";
    }
    return std::nullopt;
}

DeviceField parse_field(const json& j, std::size_t index) {
    const Object o(j, "fields[" + std::to_string(index) + "]");
    DeviceField f;
    f.id = o.string("id");
    if (!is_valid_code(f.id)) {
        throw SchemaError{o.name("id") + " is invalid"};
    }
    f.label = o.text("label", 1, kMaxFieldLabel);
    f.type = parse_field_type(o.string("type"));
    if (auto reason = check_field_value(o.optional("value"), o, f)) {
        f.invalid_reason = std::move(*reason);
        f.value.reset();
        f.display.clear();
    }
    return f;
}

DeviceAction parse_action(const json& j, std::size_t index) {
    const Object o(j, "actions[" + std::to_string(index) + "]");
    DeviceAction a;
    a.action_instance_id = o.string("action_instance_id");
    if (!is_valid_device_id(a.action_instance_id)) {
        throw SchemaError{o.name("action_instance_id") + " is invalid"};
    }
    a.action_id = o.string("action_id");
    if (!is_valid_code(a.action_id)) {
        throw SchemaError{o.name("action_id") + " is invalid"};
    }
    a.label = o.text("label", 1, kMaxActionLabel);
    const std::string kind = o.string("kind");
    if (kind == "acknowledge") {
        a.kind = ActionKind::Acknowledge;
    } else if (kind == "command") {
        a.kind = ActionKind::Command;
    } else {
        throw SchemaError{o.name("kind") + " must be acknowledge or command"};
    }
    a.enabled = o.boolean("enabled");
    a.disabled_reason = o.optional_text("disabled_reason", 0, kMaxDisabledReason);
    a.expected_device_version = o.integer("expected_device_version", 0);
    return a;
}

Device parse_device_object(const json& doc, std::string_view requested) {
    const Object o(doc, "device");
    check_schema_version(o);
    Device d;
    d.device_id = o.string("device_id");
    if (d.device_id != requested) {
        throw SchemaError{"device_id does not match the request"};
    }
    d.version = o.integer("version", 0);
    d.name = o.optional_text("name", 1, kMaxDeviceName);

    const Object status(o.required("status"), "device.status");
    d.status.code = status.string("code");
    if (!is_valid_code(d.status.code)) {
        throw SchemaError{"device.status.code is invalid"};
    }
    d.status.severity = parse_severity(status.string("severity"));
    d.status.label = status.text("label", 1, kMaxStatusLabel);

    if (const json* fields = o.optional_array("fields", kMaxFields)) {
        std::set<std::string> ids;
        for (std::size_t i = 0; i < fields->size(); ++i) {
            DeviceField f = parse_field((*fields)[i], i);
            if (!ids.insert(f.id).second) {
                throw SchemaError{"duplicate field id '" + f.id + "'"};
            }
            d.fields.push_back(std::move(f));
        }
    }

    d.updated_at = o.optional_string("updated_at");
    if (d.updated_at && !is_rfc3339(*d.updated_at)) {
        throw SchemaError{"device.updated_at is not an RFC 3339 date-time"};
    }

    if (const json* actions = o.optional_array("actions", kMaxActions)) {
        std::set<std::string> ids;
        for (std::size_t i = 0; i < actions->size(); ++i) {
            DeviceAction a = parse_action((*actions)[i], i);
            if (!ids.insert(a.action_instance_id).second) {
                throw SchemaError{"duplicate action_instance_id '" + a.action_instance_id + "'"};
            }
            d.actions.push_back(std::move(a));
        }
    }
    return d;
}

} // namespace

bool is_valid_device_id(std::string_view id) {
    return !id.empty() && id.size() <= 64 && std::ranges::all_of(id, is_token_char);
}

bool is_valid_code(std::string_view code) {
    if (code.empty() || code.size() > 64 || code[0] < 'a' || code[0] > 'z') {
        return false;
    }
    return std::ranges::all_of(code, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
    });
}

std::string marker_path(const MarkerId& marker) {
    return "/sites/" + marker.site_id + "/markers/" + marker.family + "/" + std::to_string(marker.tag_id);
}

std::string device_path(std::string_view device_id) {
    return "/devices/" + std::string(device_id);
}

std::string health_path() {
    return "/health";
}

std::string action_invocations_path() {
    return "/action-invocations";
}

std::string serialize_action_invocation(const ActionInvocation& invocation) {
    // nlohmann::json objects keep their keys sorted.
    const json body = {
        {"action_instance_id", invocation.action_instance_id},
        {"device_id", invocation.device_id},
        {"expected_device_version", invocation.expected_device_version},
        {"client_request_id", invocation.client_request_id},
        {"marker",
         {{"site_id", invocation.marker.site_id},
          {"family", invocation.marker.family},
          {"tag_id", invocation.marker.tag_id}}},
    };
    return body.dump();
}

std::expected<MarkerBinding, std::string> parse_marker_binding(std::string_view body,
                                                               const MarkerId& requested) {
    try {
        const json doc = parse_object(body);
        const Object o(doc, "binding");
        check_schema_version(o);
        MarkerBinding b;
        b.marker.site_id = o.string("site_id");
        b.marker.family = o.string("family");
        const std::int64_t tag_id = o.integer("tag_id", 0);
        b.marker.tag_id = static_cast<int>(std::min<std::int64_t>(tag_id, std::numeric_limits<int>::max()));
        if (tag_id > std::numeric_limits<int>::max() || b.marker != requested) {
            throw SchemaError{"marker identity does not match the request"};
        }
        b.device_id = o.string("device_id");
        if (!is_valid_device_id(b.device_id)) {
            throw SchemaError{"device_id must match [A-Za-z0-9._-]{1,64}"};
        }
        b.binding_version = o.integer("binding_version", 0);
        return b;
    } catch (const SchemaError& e) {
        return std::unexpected(e.message);
    }
}

std::expected<Device, std::string> parse_device(std::string_view body, std::string_view requested_device_id) {
    try {
        return parse_device_object(parse_object(body), requested_device_id);
    } catch (const SchemaError& e) {
        return std::unexpected(e.message);
    }
}

std::expected<ServiceHealth, std::string> parse_service_health(std::string_view body) {
    try {
        const json doc = parse_object(body);
        const Object o(doc, "health");
        check_schema_version(o);
        ServiceHealth h{o.string("status")};
        if (h.status != "ok") {
            throw SchemaError{"health.status must be \"ok\""};
        }
        return h;
    } catch (const SchemaError& e) {
        return std::unexpected(e.message);
    }
}

std::expected<ActionResult, std::string> parse_action_result(std::string_view body,
                                                             const ActionInvocation& requested) {
    try {
        const json doc = parse_object(body);
        const Object o(doc, "action_result");
        ActionResult r;
        r.client_request_id = o.string("client_request_id");
        if (r.client_request_id != requested.client_request_id) {
            throw SchemaError{"client_request_id does not match the request"};
        }
        r.device_id = o.string("device_id");
        if (r.device_id != requested.device_id) {
            throw SchemaError{"device_id does not match the request"};
        }
        r.device_name = o.optional_text("device_name", 1, kMaxDeviceName);
        r.action_id = o.string("action_id");
        if (!is_valid_code(r.action_id)) {
            throw SchemaError{"action_result.action_id is invalid"};
        }
        const std::string result = o.string("result");
        if (result == "accepted") {
            r.result = ActionResultKind::Accepted;
        } else if (result == "completed") {
            r.result = ActionResultKind::Completed;
        } else {
            throw SchemaError{"action_result.result must be accepted or completed"};
        }
        r.device_version = o.integer("device_version", 0);
        const Object state(o.required("state"), "action_result.state");
        r.status_code = state.string("status_code");
        if (!is_valid_code(r.status_code)) {
            throw SchemaError{"action_result.state.status_code is invalid"};
        }
        r.status_label = state.text("status_label", 1, kMaxStatusLabel);
        return r;
    } catch (const SchemaError& e) {
        return std::unexpected(e.message);
    }
}

std::optional<ApiError> parse_api_error(std::string_view body) {
    json doc = json::parse(body, nullptr, /*allow_exceptions=*/false);
    if (!doc.is_object()) {
        return std::nullopt;
    }
    auto err = doc.find("error");
    if (err == doc.end() || !err->is_object()) {
        return std::nullopt;
    }
    auto code = err->find("code");
    auto message = err->find("message");
    if (code == err->end() || !code->is_string() || message == err->end() || !message->is_string()) {
        return std::nullopt;
    }
    ApiError e;
    e.code = truncate_code_points(code->get<std::string>(), 64);
    e.message = truncate_code_points(message->get<std::string>(), kMaxErrorMessage);
    if (auto r = err->find("retryable"); r != err->end() && r->is_boolean()) {
        e.retryable = r->get<bool>();
    }
    if (auto c = err->find("correlation_id"); c != err->end() && c->is_string()) {
        e.correlation_id = truncate_code_points(c->get<std::string>(), 64);
    }
    return e;
}

} // namespace btxr
