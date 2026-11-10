#include "app/scene_builder.hpp"

#include <algorithm>
#include <cstdio>

namespace btxr {
namespace {

std::string format(const char* fmt, auto... args) {
    char buf[160];
    std::snprintf(buf, sizeof buf, fmt, args...);
    return buf;
}

const Track* find_track(const std::vector<const Track*>& tracks, const MarkerId& id) {
    auto it = std::ranges::find_if(tracks, [&](const Track* t) { return t->id == id; });
    return it == tracks.end() ? nullptr : *it;
}

void add_calibration_overlay(const SceneInputs& in, Scene& s) {
    const MappingConfig& m = in.mapping;
    s.show_safe_area = true;

    // Show the detection region through the same mapping as the rings, so a
    // well-calibrated ring sits on the tag in the preview.
    Vec2 a = map_to_hud({0.0, 0.0}, m);
    Vec2 b = map_to_hud({1.0, 1.0}, m);
    s.preview = ScenePreview{
        Rect{std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y)},
        m.flip_x};

    s.info_lines.push_back("CALIBRATION  -  nominal distance " + format("%.1f m", m.nominal_distance_m));
    s.info_lines.push_back(format("scale %.3f   offset (%.3f, %.3f)   flip_x %s", m.scale, m.offset.x,
                                  m.offset.y, m.flip_x ? "on" : "off"));
    if (in.tracks.empty()) {
        s.info_lines.push_back("No calibration tag detected");
    }
    for (const Track* t : in.tracks) {
        Vec2 hud = map_to_hud(t->center_norm, m);
        s.info_lines.push_back(format("tag %d: camera (%.0f, %.0f) px  norm (%.3f, %.3f)  hud (%.3f, %.3f)",
                                      t->id.tag_id, t->center_px.x, t->center_px.y, t->center_norm.x,
                                      t->center_norm.y, hud.x, hud.y));
    }
    s.info_lines.push_back(in.camera_description);
    s.info_lines.push_back("Arrows: offset   Shift+Left/Right: scale   F: flip   R: reset   "
                           "Enter: accept   Esc: cancel");
}

} // namespace

Scene build_scene(const SceneInputs& in) {
    Scene s;
    s.background = in.background;
    s.safe_area = in.mapping.safe_area;
    s.notifications = in.notifications;
    s.global_status = in.global_status;

    const bool calibrating = in.mode == AppMode::Calibration;
    const SelectionState& sel = in.selection;
    // Prototype phase 1 has no device data, so every marker is "unknown".
    const Color base = severity_color(Severity::Unknown);

    std::optional<Vec2> selected_position;
    for (const Track* t : in.tracks) {
        const bool selected = sel.selected && *sel.selected == t->id;
        const bool lost = selected ? sel.lost : !t->present;
        const Vec2 hud = map_to_hud(t->center_norm, in.mapping);
        const std::string label = std::to_string(t->id.tag_id);

        if (auto arrow = offscreen_arrow(hud, in.mapping.safe_area, in.aspect)) {
            s.arrows.push_back({arrow->position, arrow->angle_rad, label, base, selected, lost});
            if (selected) selected_position = arrow->position;
        } else {
            SceneRing ring{hud, label, base, selected, lost, std::nullopt};
            if (selected && !sel.panel_open && !sel.lost && !calibrating) {
                ring.dwell_progress = sel.dwell_progress;
            }
            s.rings.push_back(std::move(ring));
            if (selected) selected_position = hud;
        }
    }

    if (calibrating) {
        add_calibration_overlay(in, s);
        return s;
    }

    if (sel.selected && sel.panel_open) {
        ScenePanel p;
        p.title = "Tag " + std::to_string(sel.selected->tag_id);
        p.identity = sel.selected->to_string();
        p.lost = sel.lost;
        p.accent = sel.lost ? base.with_alpha(0.6f) : base;
        p.status = sel.lost ? "LOST" : "No device data";
        if (const Track* t = find_track(in.tracks, *sel.selected)) {
            p.fields.emplace_back("Center distance", format("%.3f", center_distance(t->center_norm)));
            p.fields.emplace_back("Decision margin", format("%.1f", t->decision_margin));
            p.fields.emplace_back("Camera position", format("%.0f, %.0f px", t->center_px.x, t->center_px.y));
        }
        p.footer = "Device service not connected (phase 1)";
        s.panel = std::move(p);
        s.leader_from = selected_position;
    }
    return s;
}

} // namespace btxr
