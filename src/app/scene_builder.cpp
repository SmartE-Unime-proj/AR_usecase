#include "app/scene_builder.hpp"

#include "actions/controls.hpp"
#include "network/api_schema.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

namespace btxr {
namespace {

std::string format(const char* fmt, auto... args) {
    char buf[160];
    std::snprintf(buf, sizeof buf, fmt, args...);
    return buf;
}

// Shows the detection region through the same mapping as the rings, so a
// well-calibrated ring sits on the tag in the preview.
ScenePreview mapped_roi_preview(const MappingConfig& m, float brightness) {
    Vec2 a = map_to_hud({0.0, 0.0}, m);
    Vec2 b = map_to_hud({1.0, 1.0}, m);
    return {Rect{std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y)}, m.flip_x,
            brightness};
}

void add_calibration_overlay(const SceneInputs& in, Scene& s) {
    const MappingConfig& m = in.mapping;
    const bool area = in.calibration_target == CalibrationTarget::SafeArea;
    s.safe_area_style = SafeAreaStyle::Outline;
    s.preview = mapped_roi_preview(m, ScenePreview{}.brightness);

    s.info_lines.push_back(std::string("CALIBRATION [") + (area ? "HUD area" : "mapping") +
                           "]  -  nominal distance " + format("%.1f m", m.nominal_distance_m));
    s.info_lines.push_back(format("scale %.3f   offset (%.3f, %.3f)   flip_x %s", m.scale, m.offset.x,
                                  m.offset.y, m.flip_x ? "on" : "off"));
    const Rect& sa = m.safe_area;
    s.info_lines.push_back(
        format("hud_safe_area [%.3f, %.3f, %.3f, %.3f]", sa.left, sa.top, sa.width, sa.height));
    if (in.tracks.empty()) {
        s.info_lines.emplace_back("No calibration tag detected");
    }
    for (const Track* t : in.tracks) {
        Vec2 hud = map_to_hud(t->center_norm, m);
        s.info_lines.emplace_back(
            format("tag %d: camera (%.0f, %.0f) px  norm (%.3f, %.3f)  hud (%.3f, %.3f)", t->id.tag_id,
                   t->center_px.x, t->center_px.y, t->center_norm.x, t->center_norm.y, hud.x, hud.y));
    }
    s.info_lines.emplace_back(in.camera_description);
    s.info_lines.emplace_back(area ? "Arrows: move area   Shift+Arrows: resize   R: reset area   "
                                     "Tab: mapping   Enter: accept   Esc: cancel"
                                   : "Arrows: offset   Shift+Left/Right: scale   F: flip   R: reset   "
                                     "Tab: HUD area   Enter: accept   Esc: cancel");
}

constexpr Color kWarnColor{1.0f, 0.72f, 0.10f, 1.0f};
constexpr Color kErrorColor{1.0f, 0.35f, 0.30f, 1.0f};
constexpr Color kOkColor{0.30f, 0.85f, 0.40f, 1.0f};
constexpr Color kDimColor{0.70f, 0.70f, 0.72f, 1.0f};
constexpr double kStalledIntensity = 0.35;
// More fields than this are laid out in two columns (D-119).
constexpr std::size_t kSingleColumnFields = 8;

// Opacity between 35 % and 100 %, once per `period_s`, peaking at t = 0.
double pulse(double time_s, double period_s) {
    const double phase = std::fmod(time_s, period_s) / period_s;
    const double wave = 0.5 + 0.5 * std::cos(2.0 * std::numbers::pi * phase);
    return 0.35 + 0.65 * wave;
}

// The pulse shows that frames are being processed; the color shows the
// service state (D-066).
SceneHeartbeat heartbeat(const SceneInputs& in) {
    Color color = severity_color(Severity::Unknown);
    switch (in.server) {
    case ServerState::Unknown:
        break;
    case ServerState::Reachable:
        color = kOkColor;
        break;
    case ServerState::Unreachable:
    case ServerState::NoToken:
        color = kWarnColor;
        break;
    case ServerState::Rejected:
        color = kErrorColor;
        break;
    }
    return {color, in.frames_fresh ? pulse(in.time_s, 1.0) : kStalledIntensity};
}

bool contains(const Rect& r, Vec2 p) {
    return p.x >= r.left && p.x <= r.right() && p.y >= r.top && p.y <= r.bottom();
}

DeviceView view_for(const SceneInputs& in, const MarkerId& id) {
    auto it = in.devices.find(id);
    return it == in.devices.end() ? DeviceView{} : it->second;
}

// Ring color and style per marker state (spec 5.7, 5.8).
Color mark_color(const DeviceView& v, double time_s) {
    const Color neutral = severity_color(Severity::Unknown);
    switch (v.state) {
    case DeviceViewState::Live:
        return severity_color(v.device->status.severity);
    case DeviceViewState::Loading:
        return neutral.with_alpha(static_cast<float>(pulse(time_s, 1.2)));
    case DeviceViewState::Unavailable:
        break;
    }
    return neutral;
}

// "2026-11-09T11:40:00.123Z" -> "2026-11-09 11:40:00Z".
std::string format_timestamp(std::string_view ts) {
    std::string out(ts.substr(0, 10));
    out += ' ';
    out += ts.substr(11, 8);
    const auto zone = ts.find_first_of("Z+-", 19);
    if (zone != std::string_view::npos) {
        out += ts.substr(zone);
    }
    return out;
}

std::string identity_line(const MarkerId& id, const DeviceView& v) {
    std::string s = id.to_string();
    if (!v.device_id.empty()) {
        s += "  |  " + v.device_id;
    }
    return s;
}

Color write_color(WriteState state) {
    switch (state) {
    case WriteState::Pending:
        break;
    case WriteState::Succeeded:
        return kOkColor;
    case WriteState::Failed:
        return kErrorColor;
    case WriteState::Unknown:
        return kWarnColor;
    }
    return kDimColor;
}

// What may be picked: "800-3000 rpm, step 50", "auto / manual", "Yes / No".
std::string range_text(const DeviceControl& c) {
    switch (c.kind) {
    case ControlKind::Toggle:
        return "Yes / No";
    case ControlKind::Choice: {
        std::string out;
        for (const FieldValue& v : c.rule.choices) {
            out += (out.empty() ? "" : " / ") + format_value(v, "");
        }
        return out;
    }
    case ControlKind::Number: {
        std::string out =
            format_number(c.rule.minimum.value_or(0.0)) + "-" + format_number(c.rule.maximum.value_or(0.0));
        if (!c.rule.unit.empty()) {
            out += " " + c.rule.unit;
        }
        return out + ", step " + format_number(number_step(c.rule));
    }
    case ControlKind::NotEditable:
        break;
    }
    return c.not_editable_reason;
}

// The highlighted control's hint: with a draft, what it replaces; otherwise
// the rule's description and what may be picked (spec 10.1).
std::string hint_text(const DeviceControl& c, const FieldValue* draft) {
    if (draft) {
        return "Now " + c.display + ". Enter: send";
    }
    std::string range = range_text(c);
    if (c.rule.description.empty()) {
        return range;
    }
    return range.empty() ? c.rule.description : c.rule.description + " " + range;
}

void add_controls(ScenePanel& p, const Device& d, const SceneInputs& in) {
    if (d.controls.empty() || !in.controls) {
        return;
    }
    const ControlPanel& panel = *in.controls;
    const std::optional<std::size_t> highlighted = panel.highlighted();
    const std::size_t first = std::min(panel.first_visible(), d.controls.size() - 1);
    const std::size_t last = std::min(first + ControlPanel::kVisibleRows, d.controls.size());
    for (std::size_t i = first; i < last; ++i) {
        const DeviceControl& c = d.controls[i];
        SceneControl row;
        row.label = c.label;
        row.highlighted = highlighted == i;
        row.editable = d.can_write && c.kind != ControlKind::NotEditable;
        row.invalid = c.invalid_reason.has_value();
        if (const FieldValue* draft = panel.draft(c.property)) {
            row.value = "[" + format_value(*draft, c.rule.unit) + "]";
            row.draft = true;
        } else {
            row.value = c.display;
        }
        row.detail_color = kDimColor;
        if (auto it = in.writes.find(c.property); it != in.writes.end()) {
            row.detail = it->second.text();
            row.detail_color = write_color(it->second.state);
        } else if (row.invalid) {
            row.detail = *c.invalid_reason;
            row.detail_color = kWarnColor;
        }
        p.controls.push_back(std::move(row));
    }
    p.more_above = first > 0;
    p.more_below = last < d.controls.size();
    if (d.controls.size() > ControlPanel::kVisibleRows && highlighted) {
        p.controls_position = std::to_string(*highlighted + 1) + "/" + std::to_string(d.controls.size());
    }
    if (!d.can_write) {
        p.controls_note = "Read-only";
    }
    if (highlighted && *highlighted < d.controls.size()) {
        const DeviceControl& c = d.controls[*highlighted];
        p.hint = hint_text(c, panel.draft(c.property));
    }
}

ScenePanel live_panel(const MarkerId& id, const DeviceView& v, bool lost, const SceneInputs& in) {
    const Device& d = *v.device;
    ScenePanel p;
    p.title = d.name.value_or("Tag " + std::to_string(id.tag_id));
    p.identity = identity_line(id, v);
    p.status = lost ? "LOST  -  " + d.status.label : d.status.label;
    p.lost = lost;
    const Color accent = severity_color(d.status.severity);
    p.accent = lost ? accent.with_alpha(0.6f) : accent;
    for (const DeviceField& f : d.fields) {
        p.fields.push_back(f.valid() ? SceneField{f.label, f.display, false, f.alarm}
                                     : SceneField{f.label, "Invalid", true, false});
    }
    p.two_columns = p.fields.size() > kSingleColumnFields;
    if (d.hidden_fields > 0) {
        p.more_fields = "+" + std::to_string(d.hidden_fields) + " more";
    }
    if (d.updated_at) {
        p.footer = "Updated " + format_timestamp(*d.updated_at);
    }
    if (v.refreshing) {
        p.footer += p.footer.empty() ? "Refreshing..." : "   Refreshing...";
    }
    add_controls(p, d, in);
    if (!p.controls.empty()) {
        const char* keys = d.can_write ? "Up/Down  Left/Right: change  Enter: send  Del: withdraw  Esc: close"
                                       : "Up/Down  Esc: close";
        p.footer += p.footer.empty() ? keys : std::string("   ") + keys;
    }
    return p;
}

ScenePanel unavailable_panel(const MarkerId& id, const DeviceView& v, bool lost) {
    ScenePanel p;
    p.title = "Tag " + std::to_string(id.tag_id);
    p.identity = identity_line(id, v);
    p.status = lost ? "LOST  -  Unavailable" : "Unavailable";
    p.lost = lost;
    p.accent = severity_color(Severity::Unknown).with_alpha(lost ? 0.6f : 1.0f);
    p.fields.push_back({"Reason", v.reason, false});
    p.footer = "R: retry";
    return p;
}

std::optional<SceneNotification> connection_status(AuthState auth) {
    switch (auth) {
    case AuthState::Missing:
        return SceneNotification{"No credentials: set BEASTTAGXR_USERNAME and _PASSWORD, restart",
                                 kWarnColor};
    case AuthState::Rejected:
        return SceneNotification{"Login rejected: check the credentials and restart", kErrorColor};
    case AuthState::Authenticating:
        return SceneNotification{"Logging in...", kWarnColor};
    case AuthState::Active:
        break;
    }
    return std::nullopt;
}

} // namespace

Scene build_scene(const SceneInputs& in) {
    Scene s;
    s.background = in.background;
    s.safe_area = in.mapping.safe_area;
    s.notifications = in.notifications;
    s.connection_status = connection_status(in.auth);
    s.global_status = in.global_status;
    s.heartbeat = heartbeat(in);
    s.safe_area_style = in.show_safe_area ? SafeAreaStyle::Corners : SafeAreaStyle::Hidden;
    if (in.show_center_marker) {
        const Vec2 center = map_to_hud({0.5, 0.5}, in.mapping);
        if (contains(in.mapping.safe_area, center)) {
            s.center_marker = center;
        }
    }

    const bool calibrating = in.mode == AppMode::Calibration;
    const SelectionState& sel = in.selection;

    std::optional<Vec2> selected_position;
    for (const Track* t : in.tracks) {
        const bool selected = sel.selected && *sel.selected == t->id;
        const bool lost = selected ? sel.lost : !t->present;
        const DeviceView view = view_for(in, t->id);
        const Color color = mark_color(view, in.time_s);
        const bool warning = view.state == DeviceViewState::Unavailable;
        const Vec2 hud = map_to_hud(t->center_norm, in.mapping);
        const std::string label = std::to_string(t->id.tag_id);

        if (auto arrow = offscreen_arrow(hud, in.mapping.safe_area, in.aspect)) {
            s.arrows.push_back({arrow->position, arrow->angle_rad, label, color, selected, lost});
            if (selected)
                selected_position = arrow->position;
        } else {
            SceneRing ring{hud, label, color, selected, lost, warning, selected && sel.locked, std::nullopt};
            if (selected && !sel.panel_open && !sel.lost && !calibrating) {
                ring.dwell_progress = sel.dwell_progress;
            }
            s.rings.push_back(std::move(ring));
            if (selected)
                selected_position = hud;
        }
    }

    if (calibrating) {
        add_calibration_overlay(in, s);
        return s;
    }
    // A frozen image would misrepresent the scene, so a stalled camera hides it.
    if (in.camera_feed && in.frames_fresh) {
        s.preview = mapped_roi_preview(in.mapping, static_cast<float>(in.camera_feed_brightness));
    }

    // A panel needs data or an explicit failure: loading markers get none,
    // and neither does any marker without an accepted token (spec 5.8, 12.1).
    // While logging in again, cached data stays visible (D-107).
    if (sel.selected && sel.panel_open &&
        (in.auth == AuthState::Active || in.auth == AuthState::Authenticating)) {
        const DeviceView view = view_for(in, *sel.selected);
        if (view.state == DeviceViewState::Live) {
            s.panel = live_panel(*sel.selected, view, sel.lost, in);
        } else if (view.state == DeviceViewState::Unavailable) {
            s.panel = unavailable_panel(*sel.selected, view, sel.lost);
        }
        if (s.panel) {
            s.leader_from = selected_position;
        }
    }
    return s;
}

} // namespace btxr
