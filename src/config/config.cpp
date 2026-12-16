#include "config/config.hpp"

#include "diagnostics/log.hpp"
#include "model/marker_id.hpp"
#include "network/api_schema.hpp"
#include "network/endpoint.hpp"
#include "network/s4t_schema.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <sstream>

namespace btxr {
namespace {

using json = nlohmann::json;

struct ConfigError {
    std::string message;
};

// Keys that might carry secrets; tokens must come from the environment.
constexpr std::array kSecretKeys{"token", "jwt", "authorization", "bearer", "password", "secret"};

class Reader {
public:
    Reader(const json& object, std::string path, std::vector<std::string>& warnings)
        : obj_(object), path_(std::move(path)), warnings_(warnings) {
        if (!obj_.is_object()) {
            throw ConfigError{path_ + " must be an object"};
        }
    }

    // Records unknown keys as warnings and rejects secret-looking keys.
    void check_keys(std::initializer_list<std::string_view> known) const {
        for (const auto& [key, value] : obj_.items()) {
            for (const char* secret : kSecretKeys) {
                if (key == secret) {
                    throw ConfigError{key_path(key) + ": secrets are not accepted in the configuration file; "
                                                      "use the BEASTTAGXR_* environment variables"};
                }
            }
            bool found = false;
            for (std::string_view k : known) {
                found = found || k == key;
            }
            if (!found) {
                warnings_.push_back("unknown configuration key " + key_path(key));
            }
        }
    }

    bool has(const char* key) const { return obj_.contains(key); }

    std::vector<std::string>& warnings() const { return warnings_; }

    // The raw value, for structures the typed readers do not cover.
    const json* value(const char* key) const { return find(key); }

    std::string key_path(std::string_view key) const {
        return path_.empty() ? std::string(key) : path_ + "." + std::string(key);
    }

    Reader child(const char* key) const { return Reader(obj_.at(key), key_path(key), warnings_); }

    void read(const char* key, std::string& out) const {
        if (const json* v = find(key)) {
            if (!v->is_string())
                throw type_error(key, "a string");
            out = v->get<std::string>();
        }
    }

    void read(const char* key, bool& out) const {
        if (const json* v = find(key)) {
            if (!v->is_boolean())
                throw type_error(key, "a boolean");
            out = v->get<bool>();
        }
    }

    void read(const char* key, int& out) const {
        if (const json* v = find(key)) {
            if (!v->is_number_integer())
                throw type_error(key, "an integer");
            auto value = v->get<std::int64_t>();
            if (value < INT32_MIN || value > INT32_MAX)
                throw type_error(key, "a 32-bit integer");
            out = static_cast<int>(value);
        }
    }

    void read(const char* key, double& out) const {
        if (const json* v = find(key)) {
            if (!v->is_number())
                throw type_error(key, "a number");
            out = v->get<double>();
            if (!std::isfinite(out))
                throw type_error(key, "a finite number");
        }
    }

    template <std::size_t N>
    void read_numbers(const char* key, std::array<double, N>& out) const {
        if (const json* v = find(key)) {
            if (!v->is_array() || v->size() != N) {
                throw type_error(key, "an array of " + std::to_string(N) + " numbers");
            }
            for (std::size_t i = 0; i < N; ++i) {
                if (!(*v)[i].is_number()) {
                    throw type_error(key, "an array of " + std::to_string(N) + " numbers");
                }
                out[i] = (*v)[i].get<double>();
            }
        }
    }

    void read(const char* key, Rect& out) const {
        std::array<double, 4> a{out.left, out.top, out.width, out.height};
        read_numbers(key, a);
        out = {a[0], a[1], a[2], a[3]};
    }

    void read(const char* key, Vec2& out) const {
        std::array<double, 2> a{out.x, out.y};
        read_numbers(key, a);
        out = {a[0], a[1]};
    }

    void read(const char* key, Color& out) const {
        std::array<double, 4> a{out.r, out.g, out.b, out.a};
        read_numbers(key, a);
        out = {static_cast<float>(a[0]), static_cast<float>(a[1]), static_cast<float>(a[2]),
               static_cast<float>(a[3])};
    }

private:
    const json* find(const char* key) const {
        auto it = obj_.find(key);
        return it == obj_.end() ? nullptr : &*it;
    }

    ConfigError type_error(const char* key, const std::string& expected) const {
        return ConfigError{key_path(key) + " must be " + expected};
    }

    const json& obj_;
    std::string path_;
    std::vector<std::string>& warnings_;
};

FieldValue preset_value(const json& v, const std::string& path) {
    if (v.is_boolean()) {
        return v.get<bool>();
    }
    if (v.is_number_integer()) {
        if (v.is_number_unsigned() &&
            v.get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            throw ConfigError{path + " is out of range"};
        }
        return v.get<std::int64_t>();
    }
    if (v.is_number()) {
        return v.get<double>();
    }
    if (v.is_string()) {
        return v.get<std::string>();
    }
    throw ConfigError{path + " must be a boolean, number or string"};
}

S4tActionPreset read_preset(const Reader& r) {
    r.check_keys({"action_id", "label", "kind", "set", "clear"});
    S4tActionPreset a;
    std::string kind = "command";
    r.read("action_id", a.action_id);
    r.read("label", a.label);
    r.read("kind", kind);
    if (!is_valid_code(a.action_id)) {
        throw ConfigError{r.key_path("action_id") + " must match [a-z][a-z0-9_.-]{0,63}"};
    }
    const std::size_t label = code_points(a.label);
    if (label < 1 || label > kMaxActionLabel) {
        throw ConfigError{r.key_path("label") + " must have 1.." + std::to_string(kMaxActionLabel) +
                          " characters"};
    }
    if (kind == "command") {
        a.kind = ActionKind::Command;
    } else if (kind == "acknowledge") {
        a.kind = ActionKind::Acknowledge;
    } else {
        throw ConfigError{r.key_path("kind") + " must be \"command\" or \"acknowledge\""};
    }
    const json* set = r.value("set");
    const json* clear = r.value("clear");
    if (set && clear) {
        throw ConfigError{r.key_path("clear") + " and set are mutually exclusive"};
    }
    if (clear) {
        // Withdraws one desired value (D-111).
        if (!clear->is_string() || !is_s4t_property_name(clear->get<std::string>())) {
            throw ConfigError{r.key_path("clear") +
                              " must be a property name matching [A-Za-z_][A-Za-z0-9_]{0,63}"};
        }
        a.clear = clear->get<std::string>();
        return a;
    }
    if (!set || !set->is_object() || set->empty()) {
        throw ConfigError{r.key_path("set") + " must be a non-empty object"};
    }
    for (const auto& [property, v] : set->items()) {
        const std::string path = r.key_path("set") + "." + property;
        if (!is_s4t_property_name(property)) {
            throw ConfigError{path + ": property names must match [A-Za-z_][A-Za-z0-9_]{0,63}"};
        }
        a.set.emplace_back(property, preset_value(v, path));
    }
    return a;
}

// network.s4t_actions: {"<profile>": [preset, ...]} (D-109).
std::map<std::string, std::vector<S4tActionPreset>> read_s4t_actions(const json& v, const std::string& path,
                                                                     std::vector<std::string>& warnings) {
    if (!v.is_object()) {
        throw ConfigError{path + " must be an object"};
    }
    std::map<std::string, std::vector<S4tActionPreset>> result;
    for (const auto& [profile, list] : v.items()) {
        std::string p = path;
        p += '.';
        p += profile;
        if (!is_valid_scope_token(profile)) {
            throw ConfigError{p + ": profile names must match [A-Za-z0-9._-]{1,64}"};
        }
        if (!list.is_array() || list.size() > kMaxActions) {
            throw ConfigError{p + " must be an array of at most " + std::to_string(kMaxActions) + " actions"};
        }
        std::vector<S4tActionPreset> presets;
        for (std::size_t i = 0; i < list.size(); ++i) {
            S4tActionPreset a = read_preset(Reader(list[i], p + "[" + std::to_string(i) + "]", warnings));
            for (const auto& other : presets) {
                if (other.action_id == a.action_id) {
                    throw ConfigError{p + ": duplicate action_id " + a.action_id};
                }
            }
            presets.push_back(std::move(a));
        }
        result[profile] = std::move(presets);
    }
    return result;
}

// The largest tag ID accepted in network.s4t_markers; larger than any
// supported family.
constexpr int kMaxMarkerTagId = 999999;

// network.s4t_markers: {"<site_id>": {"<tag_id>": "<uuid>"}} (D-113).
S4tMarkerMap read_s4t_markers(const json& v, const std::string& path) {
    if (!v.is_object()) {
        throw ConfigError{path + " must be an object"};
    }
    S4tMarkerMap result;
    for (const auto& [site, tags] : v.items()) {
        std::string p = path;
        p.append(".").append(site);
        if (!is_valid_scope_token(site)) {
            throw ConfigError{p + ": site ids must match [A-Za-z0-9._-]{1,64}"};
        }
        if (!tags.is_object()) {
            throw ConfigError{p + " must be an object of tag ID -> board UUID"};
        }
        auto& site_map = result[site];
        for (const auto& [id, uuid] : tags.items()) {
            std::string q = p;
            q.append(".").append(id);
            const bool digits = !id.empty() && id.size() <= 6 &&
                                std::ranges::all_of(id, [](char ch) { return ch >= '0' && ch <= '9'; }) &&
                                (id.size() == 1 || id[0] != '0');
            if (!digits) {
                throw ConfigError{q + ": tag IDs must be decimal integers in 0.." +
                                  std::to_string(kMaxMarkerTagId)};
            }
            if (!uuid.is_string() || !is_lowercase_uuid(uuid.get<std::string>())) {
                throw ConfigError{q + " must be a lowercase board UUID"};
            }
            site_map[std::stoi(id)] = uuid.get<std::string>();
        }
    }
    return result;
}

json s4t_markers_json(const S4tMarkerMap& markers) {
    json j = json::object();
    for (const auto& [site, tags] : markers) {
        json t = json::object();
        for (const auto& [id, uuid] : tags) {
            t[std::to_string(id)] = uuid;
        }
        j[site] = std::move(t);
    }
    return j;
}

json preset_value_json(const FieldValue& v) {
    return std::visit([](const auto& x) { return json(x); }, v);
}

json s4t_actions_json(const std::map<std::string, std::vector<S4tActionPreset>>& actions) {
    json j = json::object();
    for (const auto& [profile, presets] : actions) {
        json list = json::array();
        for (const auto& a : presets) {
            json preset = {{"action_id", a.action_id},
                           {"label", a.label},
                           {"kind", a.kind == ActionKind::Command ? "command" : "acknowledge"}};
            if (a.clear) {
                preset["clear"] = *a.clear;
            } else {
                json set = json::object();
                for (const auto& [property, value] : a.set) {
                    set[property] = preset_value_json(value);
                }
                preset["set"] = std::move(set);
            }
            list.push_back(std::move(preset));
        }
        j[profile] = std::move(list);
    }
    return j;
}

void read_config(const Reader& root, Config& c) {
    root.check_keys({"site_id", "camera", "detection", "selection", "mapping", "hud", "network", "logging"});
    root.read("site_id", c.site_id);

    if (root.has("camera")) {
        Reader r = root.child("camera");
        r.check_keys({"device", "width", "height", "fps", "roi"});
        r.read("device", c.camera.device);
        r.read("width", c.camera.width);
        r.read("height", c.camera.height);
        r.read("fps", c.camera.fps);
        r.read("roi", c.camera.roi);
    }
    if (root.has("detection")) {
        Reader r = root.child("detection");
        r.check_keys({"family", "confirmation_hits", "confirmation_window", "lost_grace_ms",
                      "track_expiry_ms", "maximum_active_markers", "minimum_decision_margin",
                      "maximum_hamming", "position_smoothing_alpha", "threads", "quad_decimate", "quad_sigma",
                      "refine_edges"});
        auto& d = c.detection;
        r.read("family", d.family);
        r.read("confirmation_hits", d.confirmation_hits);
        r.read("confirmation_window", d.confirmation_window);
        r.read("lost_grace_ms", d.lost_grace_ms);
        r.read("track_expiry_ms", d.track_expiry_ms);
        r.read("maximum_active_markers", d.maximum_active_markers);
        r.read("minimum_decision_margin", d.minimum_decision_margin);
        r.read("maximum_hamming", d.maximum_hamming);
        r.read("position_smoothing_alpha", d.position_smoothing_alpha);
        r.read("threads", d.threads);
        r.read("quad_decimate", d.quad_decimate);
        r.read("quad_sigma", d.quad_sigma);
        r.read("refine_edges", d.refine_edges);
    }
    if (root.has("selection")) {
        Reader r = root.child("selection");
        r.check_keys({"switch_delay_ms", "challenger_improvement_ratio", "dwell_ms"});
        r.read("switch_delay_ms", c.selection.switch_delay_ms);
        r.read("challenger_improvement_ratio", c.selection.challenger_improvement_ratio);
        r.read("dwell_ms", c.selection.dwell_ms);
    }
    if (root.has("mapping")) {
        Reader r = root.child("mapping");
        r.check_keys({"hud_safe_area", "scale", "offset", "flip_x", "nominal_distance_m"});
        r.read("hud_safe_area", c.mapping.safe_area);
        r.read("scale", c.mapping.scale);
        r.read("offset", c.mapping.offset);
        r.read("flip_x", c.mapping.flip_x);
        r.read("nominal_distance_m", c.mapping.nominal_distance_m);
    }
    if (root.has("hud")) {
        Reader r = root.child("hud");
        r.check_keys({"ui_scale", "background", "fullscreen", "hide_cursor", "font", "fallback_font",
                      "show_center_marker", "show_safe_area", "camera_feed", "camera_feed_brightness"});
        r.read("ui_scale", c.hud.ui_scale);
        r.read("background", c.hud.background);
        r.read("fullscreen", c.hud.fullscreen);
        r.read("hide_cursor", c.hud.hide_cursor);
        r.read("font", c.hud.font);
        r.read("fallback_font", c.hud.fallback_font);
        r.read("show_center_marker", c.hud.show_center_marker);
        r.read("show_safe_area", c.hud.show_safe_area);
        r.read("camera_feed", c.hud.camera_feed);
        r.read("camera_feed_brightness", c.hud.camera_feed_brightness);
    }
    if (root.has("network")) {
        Reader r = root.child("network");
        r.check_keys({"protocol", "base_url", "auth_url", "keystone", "s4t_actions", "s4t_markers",
                      "s4t_short_id_lookup", "s4t_poll_interval_ms", "request_timeout_ms",
                      "health_interval_ms", "maximum_response_bytes", "allow_redirects", "verify_certificate",
                      "development_mode"});
        std::string protocol(to_string(c.network.protocol));
        r.read("protocol", protocol);
        if (protocol == "s4t") {
            c.network.protocol = Protocol::S4t;
        } else if (protocol == "btxr") {
            c.network.protocol = Protocol::Btxr;
        } else {
            throw ConfigError{"network.protocol must be \"s4t\" or \"btxr\""};
        }
        r.read("base_url", c.network.base_url);
        r.read("auth_url", c.network.auth_url);
        if (r.has("keystone")) {
            Reader k = r.child("keystone");
            k.check_keys({"user_domain", "project", "project_domain", "relogin_margin_s"});
            k.read("user_domain", c.network.keystone.user_domain);
            k.read("project", c.network.keystone.project);
            k.read("project_domain", c.network.keystone.project_domain);
            k.read("relogin_margin_s", c.network.keystone.relogin_margin_s);
        }
        if (const json* actions = r.value("s4t_actions")) {
            c.network.s4t_actions = read_s4t_actions(*actions, r.key_path("s4t_actions"), r.warnings());
        }
        if (const json* markers = r.value("s4t_markers")) {
            c.network.s4t_markers = read_s4t_markers(*markers, r.key_path("s4t_markers"));
        }
        r.read("s4t_short_id_lookup", c.network.s4t_short_id_lookup);
        r.read("s4t_poll_interval_ms", c.network.s4t_poll_interval_ms);
        r.read("request_timeout_ms", c.network.request_timeout_ms);
        r.read("health_interval_ms", c.network.health_interval_ms);
        r.read("maximum_response_bytes", c.network.maximum_response_bytes);
        r.read("allow_redirects", c.network.allow_redirects);
        r.read("verify_certificate", c.network.verify_certificate);
        r.read("development_mode", c.network.development_mode);
    }
    if (root.has("logging")) {
        Reader r = root.child("logging");
        r.check_keys({"level", "format"});
        r.read("level", c.logging.level);
        r.read("format", c.logging.format);
    }
}

bool unit_rect(const Rect& r) {
    return r.left >= 0.0 && r.top >= 0.0 && r.width > 0.0 && r.height > 0.0 && r.right() <= 1.0 + 1e-9 &&
           r.bottom() <= 1.0 + 1e-9;
}

json rect_json(const Rect& r) {
    return json::array({r.left, r.top, r.width, r.height});
}

json mapping_json(const MappingConfig& m) {
    return {{"hud_safe_area", rect_json(m.safe_area)},
            {"scale", m.scale},
            {"offset", json::array({m.offset.x, m.offset.y})},
            {"flip_x", m.flip_x},
            {"nominal_distance_m", m.nominal_distance_m}};
}

} // namespace

std::expected<std::vector<std::string>, std::string> apply_json_config(Config& config,
                                                                       std::string_view json_text) {
    json doc = json::parse(json_text, nullptr, /*allow_exceptions=*/false, /*ignore_comments=*/true);
    if (doc.is_discarded()) {
        return std::unexpected(std::string("configuration is not valid JSON"));
    }
    std::vector<std::string> warnings;
    Config updated = config;
    try {
        read_config(Reader(doc, "", warnings), updated);
    } catch (const ConfigError& e) {
        return std::unexpected(e.message);
    }
    config = std::move(updated);
    return warnings;
}

std::expected<std::vector<std::string>, std::string> apply_json_config_file(Config& config,
                                                                            const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::unexpected("cannot open configuration file '" + path + "'");
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    auto result = apply_json_config(config, buffer.str());
    if (!result) {
        return std::unexpected(path + ": " + result.error());
    }
    return result;
}

std::expected<void, std::string> validate(const Config& c) {
    auto fail = [](std::string msg) { return std::unexpected(std::move(msg)); };

    if (!is_valid_scope_token(c.site_id)) {
        return fail("site_id must match [A-Za-z0-9._-]{1,64}");
    }
    if (c.camera.device.empty())
        return fail("camera.device must not be empty");
    if (c.camera.width <= 0 || c.camera.height <= 0)
        return fail("camera size must be positive");
    if (c.camera.fps <= 0 || c.camera.fps > 240)
        return fail("camera.fps must be in 1..240");
    if (!unit_rect(c.camera.roi))
        return fail("camera.roi must lie within [0, 1]");

    const auto& d = c.detection;
    if (!is_valid_scope_token(d.family))
        return fail("detection.family is invalid");
    if (d.confirmation_window < 1 || d.confirmation_window > 32) {
        return fail("detection.confirmation_window must be in 1..32");
    }
    if (d.confirmation_hits < 1 || d.confirmation_hits > d.confirmation_window) {
        return fail("detection.confirmation_hits must be in 1..confirmation_window");
    }
    if (d.lost_grace_ms < 0)
        return fail("detection.lost_grace_ms must be non-negative");
    if (d.track_expiry_ms < 0)
        return fail("detection.track_expiry_ms must be non-negative");
    if (d.maximum_active_markers < 1 || d.maximum_active_markers > 5) {
        return fail("detection.maximum_active_markers must be in 1..5");
    }
    if (d.minimum_decision_margin < 0.0)
        return fail("detection.minimum_decision_margin must be >= 0");
    if (d.maximum_hamming < 0 || d.maximum_hamming > 2) {
        return fail("detection.maximum_hamming must be in 0..2");
    }
    if (d.position_smoothing_alpha <= 0.0 || d.position_smoothing_alpha > 1.0) {
        return fail("detection.position_smoothing_alpha must be in (0, 1]");
    }
    if (d.threads < 1 || d.threads > 64)
        return fail("detection.threads must be in 1..64");
    if (d.quad_decimate < 1.0 || d.quad_decimate > 8.0) {
        return fail("detection.quad_decimate must be in 1..8");
    }
    if (d.quad_sigma < 0.0)
        return fail("detection.quad_sigma must be >= 0");

    const auto& s = c.selection;
    if (s.switch_delay_ms < 0)
        return fail("selection.switch_delay_ms must be non-negative");
    if (s.dwell_ms < 0)
        return fail("selection.dwell_ms must be non-negative");
    if (s.challenger_improvement_ratio < 0.0 || s.challenger_improvement_ratio >= 1.0) {
        return fail("selection.challenger_improvement_ratio must be in [0, 1)");
    }

    const auto& m = c.mapping;
    if (!unit_rect(m.safe_area))
        return fail("mapping.hud_safe_area must lie within [0, 1]");
    if (m.scale <= 0.0)
        return fail("mapping.scale must be positive");
    if (m.nominal_distance_m <= 0.0)
        return fail("mapping.nominal_distance_m must be positive");

    if (c.hud.ui_scale < 0.25 || c.hud.ui_scale > 4.0)
        return fail("hud.ui_scale must be in 0.25..4");
    for (float v : {c.hud.background.r, c.hud.background.g, c.hud.background.b, c.hud.background.a}) {
        if (v < 0.0f || v > 1.0f)
            return fail("hud.background components must be in [0, 1]");
    }
    if (c.hud.camera_feed_brightness < 0.0 || c.hud.camera_feed_brightness > 1.0)
        return fail("hud.camera_feed_brightness must be in [0, 1]");

    if (c.network.request_timeout_ms <= 0 || c.network.request_timeout_ms > 30000) {
        return fail("network.request_timeout_ms must be in 1..30000");
    }
    if (c.network.health_interval_ms < 1000 || c.network.health_interval_ms > 600000) {
        return fail("network.health_interval_ms must be in 1000..600000");
    }
    if (c.network.s4t_poll_interval_ms != 0 &&
        (c.network.s4t_poll_interval_ms < 500 || c.network.s4t_poll_interval_ms > 60000)) {
        return fail("network.s4t_poll_interval_ms must be 0 or in 500..60000");
    }
    if (c.network.maximum_response_bytes <= 0 ||
        c.network.maximum_response_bytes > static_cast<int>(kMaxResponseBytes)) {
        return fail("network.maximum_response_bytes must be in 1..65536");
    }
    if (auto endpoint = check_transport_policy(c.network); !endpoint) {
        return fail(endpoint.error());
    }
    if (c.network.protocol == Protocol::S4t) {
        if (auto endpoint = check_auth_url_policy(c.network); !endpoint) {
            return fail(endpoint.error());
        }
    }
    if (c.network.keystone.relogin_margin_s < 0 || c.network.keystone.relogin_margin_s > 3600) {
        return fail("network.keystone.relogin_margin_s must be in 0..3600");
    }

    if (!log::parse_level(c.logging.level)) {
        return fail("logging.level must be one of debug, info, warn, error");
    }
    if (c.logging.format != "json")
        return fail("logging.format must be \"json\"");
    return {};
}

std::string to_json(const Config& c, int indent) {
    const auto& d = c.detection;
    json j = {
        {"site_id", c.site_id},
        {"camera",
         {{"device", c.camera.device},
          {"width", c.camera.width},
          {"height", c.camera.height},
          {"fps", c.camera.fps},
          {"roi", rect_json(c.camera.roi)}}},
        {"detection",
         {{"family", d.family},
          {"confirmation_hits", d.confirmation_hits},
          {"confirmation_window", d.confirmation_window},
          {"lost_grace_ms", d.lost_grace_ms},
          {"track_expiry_ms", d.track_expiry_ms},
          {"maximum_active_markers", d.maximum_active_markers},
          {"minimum_decision_margin", d.minimum_decision_margin},
          {"maximum_hamming", d.maximum_hamming},
          {"position_smoothing_alpha", d.position_smoothing_alpha},
          {"threads", d.threads},
          {"quad_decimate", d.quad_decimate},
          {"quad_sigma", d.quad_sigma},
          {"refine_edges", d.refine_edges}}},
        {"selection",
         {{"switch_delay_ms", c.selection.switch_delay_ms},
          {"challenger_improvement_ratio", c.selection.challenger_improvement_ratio},
          {"dwell_ms", c.selection.dwell_ms}}},
        {"mapping", mapping_json(c.mapping)},
        {"hud",
         {{"ui_scale", c.hud.ui_scale},
          {"background",
           json::array({c.hud.background.r, c.hud.background.g, c.hud.background.b, c.hud.background.a})},
          {"fullscreen", c.hud.fullscreen},
          {"hide_cursor", c.hud.hide_cursor},
          {"font", c.hud.font},
          {"fallback_font", c.hud.fallback_font},
          {"show_center_marker", c.hud.show_center_marker},
          {"show_safe_area", c.hud.show_safe_area},
          {"camera_feed", c.hud.camera_feed},
          {"camera_feed_brightness", c.hud.camera_feed_brightness}}},
        {"network",
         {{"protocol", to_string(c.network.protocol)},
          {"base_url", c.network.base_url},
          {"auth_url", c.network.auth_url},
          {"keystone",
           {{"user_domain", c.network.keystone.user_domain},
            {"project", c.network.keystone.project},
            {"project_domain", c.network.keystone.project_domain},
            {"relogin_margin_s", c.network.keystone.relogin_margin_s}}},
          {"s4t_actions", s4t_actions_json(c.network.s4t_actions)},
          {"s4t_markers", s4t_markers_json(c.network.s4t_markers)},
          {"s4t_short_id_lookup", c.network.s4t_short_id_lookup},
          {"s4t_poll_interval_ms", c.network.s4t_poll_interval_ms},
          {"request_timeout_ms", c.network.request_timeout_ms},
          {"health_interval_ms", c.network.health_interval_ms},
          {"maximum_response_bytes", c.network.maximum_response_bytes},
          {"allow_redirects", c.network.allow_redirects},
          {"verify_certificate", c.network.verify_certificate},
          {"development_mode", c.network.development_mode}}},
        {"logging", {{"level", c.logging.level}, {"format", c.logging.format}}},
    };
    return j.dump(indent);
}

std::string_view to_string(Protocol protocol) {
    switch (protocol) {
    case Protocol::S4t:
        return "s4t";
    case Protocol::Btxr:
        return "btxr";
    }
    return "s4t";
}

std::string mapping_fragment_json(const MappingConfig& mapping) {
    return json{{"mapping", mapping_json(mapping)}}.dump(2);
}

} // namespace btxr
