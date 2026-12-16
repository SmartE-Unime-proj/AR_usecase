#include "network/s4t_schema.hpp"

#include "network/api_schema.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace btxr {
namespace {

// Ordered, so fields follow the order of the server's `reported` object.
using json = nlohmann::ordered_json;

struct SchemaError {
    std::string message;
};

constexpr std::size_t kMaxUnit = 12;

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

// Present and not null.
const json* optional(const json& o, const char* key) {
    auto it = o.find(key);
    return it == o.end() || it->is_null() ? nullptr : &*it;
}

const json& required(const json& o, const char* key, std::string_view path) {
    const json* v = optional(o, key);
    if (!v) {
        throw SchemaError{std::string(path) + "." + key + " is required"};
    }
    return *v;
}

std::string required_string(const json& o, const char* key, std::string_view path) {
    const json& v = required(o, key, path);
    if (!v.is_string()) {
        throw SchemaError{std::string(path) + "." + key + " must be a string"};
    }
    return v.get<std::string>();
}

std::optional<std::string> optional_string(const json& o, const char* key, std::string_view path) {
    const json* v = optional(o, key);
    if (!v) {
        return std::nullopt;
    }
    if (!v->is_string()) {
        throw SchemaError{std::string(path) + "." + key + " must be a string"};
    }
    return v->get<std::string>();
}

std::int64_t required_integer(const json& o, const char* key, std::string_view path, std::int64_t min) {
    const json& v = required(o, key, path);
    if (!v.is_number_integer() ||
        (v.is_number_unsigned() &&
         v.get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))) {
        throw SchemaError{std::string(path) + "." + key + " must be an integer"};
    }
    const auto value = v.get<std::int64_t>();
    if (value < min) {
        throw SchemaError{std::string(path) + "." + key + " must be >= " + std::to_string(min)};
    }
    return value;
}

// Null or absent gives nothing; otherwise an integer >= min.
std::optional<std::int64_t> optional_integer(const json& o, const char* key, std::string_view path,
                                             std::int64_t min) {
    if (!optional(o, key)) {
        return std::nullopt;
    }
    return required_integer(o, key, path, min);
}

// An optional member that must have the given JSON type when present.
const json* optional_of(const json& o, const char* key, std::string_view path, json::value_t type,
                        const char* type_name) {
    const json* v = optional(o, key);
    if (v && v->type() != type) {
        throw SchemaError{std::string(path) + "." + key + " must be " + type_name};
    }
    return v;
}

int number_at(std::string_view s, std::size_t pos, std::size_t count) {
    int v = 0;
    for (std::size_t i = pos; i < pos + count; ++i) {
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

// Days since 1970-01-01 in the proleptic Gregorian calendar (H. Hinnant).
std::int64_t days_from_civil(std::int64_t y, int m, int d) {
    y -= m <= 2;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const auto yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy =
        (153 * static_cast<unsigned>(m + (m > 2 ? -3 : 9)) + 2) / 5 + static_cast<unsigned>(d) - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

// "spindle_speed_setpoint_rpm" -> "Spindle speed setpoint rpm".
std::string humanize(std::string_view id) {
    std::string s(id);
    for (char& c : s) {
        if (c == '_') {
            c = ' ';
        }
    }
    if (!s.empty()) {
        s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    }
    return truncate_code_points(std::move(s), kMaxFieldLabel);
}

std::optional<FieldValue> to_value(const json& v) {
    if (v.is_boolean()) {
        return v.get<bool>();
    }
    if (v.is_number_integer() &&
        !(v.is_number_unsigned() &&
          v.get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))) {
        return v.get<std::int64_t>();
    }
    if (v.is_number_float() && std::isfinite(v.get<double>())) {
        return v.get<double>();
    }
    if (v.is_string()) {
        return v.get<std::string>();
    }
    return std::nullopt;
}

FieldType type_of(const FieldValue& v) {
    switch (v.index()) {
    case 0:
        return FieldType::Boolean;
    case 1:
        return FieldType::Integer;
    case 2:
        return FieldType::Float;
    default:
        return FieldType::String;
    }
}

std::string display(const FieldValue& v) {
    if (const bool* b = std::get_if<bool>(&v)) {
        return *b ? "Yes" : "No";
    }
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return std::to_string(*i);
    }
    if (const double* d = std::get_if<double>(&v)) {
        return format_number(*d);
    }
    return std::get<std::string>(v);
}

std::string display(const json& v) {
    auto value = to_value(v);
    return value ? display(*value) : "?";
}

std::optional<double> as_number(const FieldValue& v) {
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return static_cast<double>(*i);
    }
    if (const double* d = std::get_if<double>(&v)) {
        return *d;
    }
    return std::nullopt;
}

json to_json(const FieldValue& v) {
    return std::visit([](const auto& x) { return json(x); }, v);
}

std::size_t code_points(std::string_view s) {
    std::size_t n = 0;
    for (const char c : s) {
        // Count every byte except UTF-8 continuation bytes (10xxxxxx).
        const auto byte = static_cast<unsigned>(static_cast<unsigned char>(c));
        n += (byte & 0xC0U) != 0x80U ? 1 : 0;
    }
    return n;
}

// Strings without a max_length are capped at 256 (docs/api-s4t.md 6).
constexpr std::int64_t kDefaultMaxLength = 256;

std::optional<double> rule_number(const json* rule, const char* key) {
    if (!rule) {
        return std::nullopt;
    }
    const json* v = optional(*rule, key);
    return v && v->is_number() ? std::optional(v->get<double>()) : std::nullopt;
}

// Why `value` does not satisfy the allowlist `rule`, or nothing.
std::optional<std::string> rule_problem(const json& rule, const FieldValue& value) {
    const json* type = optional(rule, "type");
    const std::string t = type && type->is_string() ? type->get<std::string>() : "";
    const bool ok = (t == "boolean" && std::holds_alternative<bool>(value)) ||
                    (t == "integer" && std::holds_alternative<std::int64_t>(value)) ||
                    (t == "number" && as_number(value)) ||
                    (t == "string" && std::holds_alternative<std::string>(value));
    if (!ok) {
        return "Wrong type";
    }
    if (auto n = as_number(value)) {
        auto lo = rule_number(&rule, "min");
        auto hi = rule_number(&rule, "max");
        if ((lo && *n < *lo) || (hi && *n > *hi)) {
            return "Out of range";
        }
    }
    if (const json* choices = optional(rule, "enum"); choices && choices->is_array()) {
        const json v = to_json(value);
        bool listed = false;
        for (const json& c : *choices) {
            // A boolean never equals a number.
            listed = listed || (c.is_boolean() == v.is_boolean() && c == v);
        }
        if (!listed) {
            return "Not an allowed value";
        }
    }
    if (const auto* s = std::get_if<std::string>(&value)) {
        const json* limit = optional(rule, "max_length");
        const std::int64_t max =
            limit && limit->is_number_integer() ? limit->get<std::int64_t>() : kDefaultMaxLength;
        if (static_cast<std::int64_t>(code_points(*s)) > max) {
            return "Too long";
        }
    }
    return std::nullopt;
}

struct TwinState {
    DeviceStatus status;
    bool converging = false;                           // Some property is still pending.
    std::map<std::string, std::string> property_state; // property -> state
};

TwinState twin_state(const json* properties) {
    TwinState t;
    bool pending = false, unconfirmed = false, unknown = false;
    if (properties) {
        for (std::size_t i = 0; i < properties->size(); ++i) {
            const json& p = (*properties)[i];
            const std::string path = "properties[" + std::to_string(i) + "]";
            if (!p.is_object()) {
                throw SchemaError{path + " must be an object"};
            }
            const std::string property = required_string(p, "property", path);
            const std::string state = required_string(p, "state", path);
            pending = pending || state == "pending";
            unconfirmed = unconfirmed || state == "unconfirmed";
            unknown = unknown || (state != "converged" && state != "pending" && state != "unconfirmed");
            t.property_state[property] = state;
        }
    }
    t.converging = pending;
    if (unconfirmed) {
        t.status = {"unconfirmed", Severity::Warning, "Unconfirmed"};
    } else if (unknown) {
        t.status = {"unknown", Severity::Unknown, "Unknown state"};
    } else if (pending) {
        t.status = {"pending", Severity::Info, "Pending"};
    } else {
        t.status = {"in_sync", Severity::Normal, "In sync"};
    }
    return t;
}

DeviceField make_field(const std::string& id, const json* reported, const json* desired, const json* rule,
                       bool differs) {
    DeviceField f;
    f.id = id;
    f.label = humanize(id);
    f.minimum = rule_number(rule, "min");
    f.maximum = rule_number(rule, "max");
    std::string unit;
    if (const json* u = rule ? optional(*rule, "unit") : nullptr; u && u->is_string()) {
        unit = truncate_code_points(u->get<std::string>(), kMaxUnit);
    }

    std::string text;
    if (reported) {
        f.value = to_value(*reported);
        if (!f.value) {
            f.invalid_reason = "Unsupported value";
        } else {
            f.type = type_of(*f.value);
            text = display(*f.value);
            auto n = as_number(*f.value);
            if (n && ((f.minimum && *n < *f.minimum) || (f.maximum && *n > *f.maximum))) {
                f.invalid_reason = "Out of range";
            }
        }
    } else {
        text = "-";
    }
    if (desired && differs) {
        text += " -> " + display(*desired);
    }
    if (!unit.empty()) {
        text += " " + unit;
    }
    f.display = truncate_code_points(std::move(text), kMaxFormattedValue);
    return f;
}

std::vector<DeviceAction> make_actions(const std::vector<S4tActionPreset>& presets, const json* allowed,
                                       const json* desired, bool can_write, std::int64_t revision) {
    std::vector<DeviceAction> actions;
    for (const auto& p : presets) {
        DeviceAction a;
        a.action_instance_id = p.action_id;
        a.action_id = p.action_id;
        a.label = p.label;
        a.kind = p.kind;
        a.expected_device_version = revision;
        a.enabled = true;
        if (p.clear) {
            a.clear_property = p.clear;
        } else {
            a.payload = serialize_desired(p.set);
        }
        if (!can_write) {
            a.enabled = false;
            a.disabled_reason = "Read-only twin";
        } else if (p.clear) {
            // Any property can be withdrawn, on the allowlist or not.
            if (!desired || !desired->contains(*p.clear)) {
                a.enabled = false;
                a.disabled_reason = "Nothing to withdraw";
            }
        } else {
            for (const auto& [property, value] : p.set) {
                const json* rule = allowed ? optional(*allowed, property.c_str()) : nullptr;
                if (!rule || !rule->is_object()) {
                    a.disabled_reason = "Not allowed: " + property;
                } else if (auto problem = rule_problem(*rule, value)) {
                    a.disabled_reason = *problem + ": " + property;
                }
                if (a.disabled_reason) {
                    a.enabled = false;
                    a.disabled_reason =
                        truncate_code_points(std::move(*a.disabled_reason), kMaxDisabledReason);
                    break;
                }
            }
        }
        actions.push_back(std::move(a));
    }
    return actions;
}

Device twin_device(const json& doc, std::string_view requested_uuid, const S4tActionProfiles& presets) {
    const std::string uuid = required_string(doc, "uuid", "twin");
    if (uuid != requested_uuid) {
        throw SchemaError{"twin.uuid does not match the request"};
    }
    Device d;
    d.device_id = uuid;
    // Every top-level field is always present; the ones read here must be.
    for (const char* key : {"revision", "reported", "desired", "properties", "allowed", "can_write"}) {
        if (!doc.contains(key)) {
            throw SchemaError{std::string("twin.") + key + " is required"};
        }
    }
    // Nullable: a twin without a revision yet counts as revision 0.
    d.version = optional_integer(doc, "revision", "twin", 0).value_or(0);
    optional_string(doc, "board_type", "twin");
    if (const json* t = optional(doc, "confirm_timeout"); t && !t->is_number()) {
        throw SchemaError{"twin.confirm_timeout must be a number"};
    }
    if (auto name = optional_string(doc, "name", "twin"); name && !name->empty()) {
        d.name = truncate_code_points(std::move(*name), kMaxDeviceName);
    }
    const json* reported = optional_of(doc, "reported", "twin", json::value_t::object, "an object");
    const json* desired = optional_of(doc, "desired", "twin", json::value_t::object, "an object");
    const json* properties = optional_of(doc, "properties", "twin", json::value_t::array, "an array");
    const json* allowed = optional_of(doc, "allowed", "twin", json::value_t::object, "an object");
    const json* can_write = optional_of(doc, "can_write", "twin", json::value_t::boolean, "a boolean");
    const auto profile = optional_string(doc, "profile", "twin");

    TwinState state = twin_state(properties);
    d.status = state.status;
    d.converging = state.converging;

    auto add = [&](const std::string& id, const json* rep) {
        if (d.fields.size() >= kMaxFields || !is_s4t_property_name(id)) {
            return;
        }
        const json* want = desired ? optional(*desired, id.c_str()) : nullptr;
        auto s = state.property_state.find(id);
        const bool differs =
            want && (s == state.property_state.end() ? !rep || *rep != *want : s->second != "converged");
        const json* rule = allowed ? optional(*allowed, id.c_str()) : nullptr;
        d.fields.push_back(make_field(id, rep, want, rule && rule->is_object() ? rule : nullptr, differs));
    };
    if (reported) {
        for (const auto& [id, value] : reported->items()) {
            add(id, &value);
        }
    }
    if (desired) {
        for (const auto& [id, value] : desired->items()) {
            if (!reported || !reported->contains(id)) {
                add(id, nullptr);
            }
        }
    }

    if (profile) {
        if (auto it = presets.find(*profile); it != presets.end()) {
            d.actions =
                make_actions(it->second, allowed, desired, can_write && can_write->get<bool>(), d.version);
        }
    }
    return d;
}

// The common part of a write answer: `ok` true and a correlation id.
json write_answer(std::string_view body, const char* path) {
    json doc = parse_object(body);
    const json& ok = required(doc, "ok", path);
    if (!ok.is_boolean() || !ok.get<bool>()) {
        throw SchemaError{std::string(path) + ".ok is not true"};
    }
    return doc;
}

ActionResult write_result(const json& doc, const ActionInvocation& requested, ActionResultKind kind,
                          const char* code, const char* label) {
    ActionResult r;
    r.client_request_id = requested.client_request_id;
    r.device_id = requested.device_id;
    r.action_id = requested.action_id;
    r.result = kind;
    r.device_version = requested.expected_device_version;
    r.status_code = code;
    r.status_label = label;
    r.correlation_id = truncate_code_points(required_string(doc, "correlation_id", "write"), 128);
    return r;
}

template <typename F>
auto guarded(F&& f) -> std::expected<decltype(f()), std::string> {
    try {
        return f();
    } catch (const SchemaError& e) {
        return std::unexpected(e.message);
    }
}

} // namespace

bool is_lowercase_uuid(std::string_view s) {
    if (s.size() != 36) {
        return false;
    }
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') {
                return false;
            }
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

bool is_s4t_property_name(std::string_view s) {
    if (s.empty() || s.size() > 64) {
        return false;
    }
    auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    if (!letter(s[0])) {
        return false;
    }
    return std::ranges::all_of(s.substr(1), [&](char c) { return letter(c) || (c >= '0' && c <= '9'); });
}

std::optional<std::int64_t> rfc3339_to_unix(std::string_view s) {
    if (!is_rfc3339(s)) {
        return std::nullopt;
    }
    std::int64_t t = days_from_civil(number_at(s, 0, 4), number_at(s, 5, 2), number_at(s, 8, 2)) * 86400 +
                     std::int64_t{number_at(s, 11, 2)} * 3600 + std::int64_t{number_at(s, 14, 2)} * 60 +
                     number_at(s, 17, 2);
    std::size_t pos = 19;
    if (s[pos] == '.') {
        ++pos;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
            ++pos;
        }
    }
    const std::string_view zone = s.substr(pos);
    if (zone != "Z") {
        const std::int64_t offset =
            (std::int64_t{number_at(zone, 1, 2)} * 3600) + (std::int64_t{number_at(zone, 4, 2)} * 60);
        t += zone[0] == '+' ? -offset : offset;
    }
    return t;
}

std::string s4t_short_id_path(const MarkerId& marker) {
    return "/twin/by-short-id/" + marker.site_id + "/" + std::to_string(marker.tag_id);
}

std::string s4t_status_path(std::string_view uuid) {
    return "/twin/" + std::string(uuid) + "/status";
}

std::string s4t_desired_path(std::string_view uuid) {
    return "/twin/" + std::string(uuid) + "/desired";
}

std::string s4t_desired_property_path(std::string_view uuid, std::string_view property) {
    return s4t_desired_path(uuid) + "/" + std::string(property);
}

std::string s4t_health_path() {
    return "/health";
}

std::string keystone_tokens_path() {
    return "/auth/tokens";
}

std::string serialize_keystone_login(const KeystoneCredentials& c) {
    // Plain nlohmann::json sorts keys, so the body is deterministic.
    nlohmann::json body = {
        {"auth",
         {{"identity",
           {{"methods", {"password"}},
            {"password",
             {{"user",
               {{"name", c.user_name}, {"domain", {{"name", c.user_domain}}}, {"password", c.password}}}}}}},
          {"scope", {{"project", {{"name", c.project}, {"domain", {{"name", c.project_domain}}}}}}}}}};
    return body.dump();
}

std::string serialize_desired(const std::vector<std::pair<std::string, FieldValue>>& values) {
    nlohmann::json properties = nlohmann::json::object();
    for (const auto& [key, value] : values) {
        std::visit([&](const auto& x) { properties[key] = x; }, value);
    }
    return nlohmann::json{{"properties", std::move(properties)}}.dump();
}

std::expected<MarkerBinding, std::string> parse_s4t_short_id(std::string_view body,
                                                             const MarkerId& requested) {
    return guarded([&] {
        const json doc = parse_object(body);
        if (required_integer(doc, "short_id", "lookup", 0) != requested.tag_id) {
            throw SchemaError{"lookup.short_id does not match the request"};
        }
        if (auto room = optional_string(doc, "room", "lookup"); room && *room != requested.site_id) {
            throw SchemaError{"lookup.room does not match the request"};
        }
        MarkerBinding b;
        b.marker = requested;
        b.device_id = required_string(doc, "uuid", "lookup");
        if (!is_lowercase_uuid(b.device_id)) {
            throw SchemaError{"lookup.uuid is not a lowercase UUID"};
        }
        return b;
    });
}

std::expected<Device, std::string> parse_twin_status(std::string_view body, std::string_view requested_uuid,
                                                     const S4tActionProfiles& presets) {
    return guarded([&] { return twin_device(parse_object(body), requested_uuid, presets); });
}

std::expected<ServiceHealth, std::string> parse_s4t_health(std::string_view body) {
    return guarded([&] {
        const json doc = parse_object(body);
        const json& ok = required(doc, "ok", "health");
        if (!ok.is_boolean() || !ok.get<bool>()) {
            throw SchemaError{"health.ok is not true"};
        }
        return ServiceHealth{"ok"};
    });
}

std::expected<LoginResult, std::string> parse_keystone_login(std::string_view body) {
    return guarded([&] {
        const json doc = parse_object(body);
        const json& token = required(doc, "token", "login");
        if (!token.is_object()) {
            throw SchemaError{"login.token must be an object"};
        }
        LoginResult r;
        const std::string issued = required_string(token, "issued_at", "token");
        r.expires_at = required_string(token, "expires_at", "token");
        auto from = rfc3339_to_unix(issued);
        auto to = rfc3339_to_unix(r.expires_at);
        if (!from || !to) {
            throw SchemaError{"token.issued_at and token.expires_at must be RFC 3339"};
        }
        r.lifetime_s = *to - *from;
        if (r.lifetime_s <= 0) {
            throw SchemaError{"token.expires_at is not after token.issued_at"};
        }
        if (const json* user = optional(token, "user"); user && user->is_object()) {
            r.user_name =
                truncate_code_points(optional_string(*user, "name", "token.user").value_or(""), 128);
        }
        if (const json* project = optional(token, "project"); project && project->is_object()) {
            r.project_id =
                truncate_code_points(optional_string(*project, "id", "token.project").value_or(""), 128);
        }
        if (const json* roles = optional(token, "roles"); roles && roles->is_array()) {
            for (const json& role : *roles) {
                if (role.is_object()) {
                    if (const json* name = optional(role, "name"); name && name->is_string()) {
                        r.roles.push_back(truncate_code_points(name->get<std::string>(), 64));
                    }
                }
            }
        }
        return r;
    });
}

std::expected<ActionResult, std::string> parse_desired_result(std::string_view body,
                                                              const ActionInvocation& requested) {
    return guarded([&] {
        const json doc = write_answer(body, "desired");
        if (!optional_of(doc, "properties", "desired", json::value_t::object, "an object")) {
            throw SchemaError{"desired.properties is required"};
        }
        // The twin holds the values now; the device confirms them later and
        // the client polls the status until it does (docs/api-s4t.md 6).
        return write_result(doc, requested, ActionResultKind::Accepted, "waiting", "Waiting for the device");
    });
}

std::expected<ActionResult, std::string> parse_clear_result(std::string_view body,
                                                            const ActionInvocation& requested) {
    return guarded([&] {
        const json doc = write_answer(body, "clear");
        if (required_string(doc, "property", "clear") != requested.clear_property.value_or("")) {
            throw SchemaError{"clear.property does not match the request"};
        }
        return write_result(doc, requested, ActionResultKind::Completed, "withdrawn", "Withdrawn");
    });
}

std::optional<S4tRefusal> parse_s4t_refusal(std::string_view body) {
    const json doc = json::parse(body, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object()) {
        return std::nullopt;
    }
    const json* details = optional(doc, "details");
    if (!details || !details->is_object() || details->empty()) {
        return std::nullopt;
    }
    S4tRefusal r;
    for (const auto& [property, reason] : details->items()) {
        const std::string why = reason.is_string() ? reason.get<std::string>() : reason.dump();
        if (r.message.empty()) {
            std::string message = "Refused: ";
            message.append(property).append(" ").append(why);
            r.message = truncate_code_points(std::move(message), kMaxErrorMessage);
        }
        r.detail.append(r.detail.empty() ? "" : "; ").append(property).append(": ").append(why);
    }
    r.detail = truncate_code_points(std::move(r.detail), 1024);
    return r;
}

std::optional<std::string> parse_s4t_error_detail(std::string_view body) {
    const json doc = json::parse(body, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object()) {
        return std::nullopt;
    }
    const json* d = optional(doc, "detail");
    if (!d || !d->is_string()) {
        return std::nullopt;
    }
    return truncate_code_points(d->get<std::string>(), kMaxErrorMessage);
}

std::optional<std::string> parse_s4t_error(std::string_view body) {
    const json doc = json::parse(body, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object()) {
        return std::nullopt;
    }
    const json* e = optional(doc, "error");
    if (e && e->is_string()) {
        return truncate_code_points(e->get<std::string>(), kMaxErrorMessage);
    }
    if (e && e->is_object()) {
        if (const json* m = optional(*e, "message"); m && m->is_string()) {
            return truncate_code_points(m->get<std::string>(), kMaxErrorMessage);
        }
    }
    return std::nullopt;
}

} // namespace btxr
