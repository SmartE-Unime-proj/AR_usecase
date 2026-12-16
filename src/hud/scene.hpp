#pragma once

// Toolkit-independent description of one HUD frame. Positions are normalized
// HUD coordinates (0..1 on both axes); the renderer converts them to pixels.

#include "model/types.hpp"

#include <optional>
#include <string>
#include <vector>

namespace btxr {

struct SceneRing {
    Vec2 position;
    std::string label;
    Color color;
    bool selected = false;
    bool lost = false;
    bool warning = false;                 // Device data unavailable (spec 5.8).
    bool locked = false;                  // Edit lock on the selection (spec 8.6).
    std::optional<double> dwell_progress; // 0..1, drawn as a radial arc.
};

struct SceneArrow {
    Vec2 position; // On the safe-area boundary.
    double angle_rad = 0.0;
    std::string label;
    Color color;
    bool selected = false;
    bool lost = false;
};

struct SceneField {
    std::string label;
    std::string value;
    bool invalid = false; // Drawn as a warning instead of a value.
    bool alarm = false;   // Drawn in the warning colour (D-119).
};

// One visible control row of the panel (spec 10.1).
struct SceneControl {
    std::string label;
    std::string value;  // The current value, or the draft as "[1850 rpm]".
    bool draft = false; // `value` is an unsent draft: drawn in the draft colour.
    bool highlighted = false;
    bool editable = true; // Dimmed when the control or the twin cannot be edited.
    bool invalid = false; // The reported value breaks the rule.
    std::string detail;   // The latest write's state; may be empty.
    Color detail_color;
};

struct ScenePanel {
    std::string title;
    std::string identity;
    std::string status;
    Color accent;
    bool lost = false;
    std::vector<SceneField> fields;
    bool two_columns = false;           // More than eight fields.
    std::string more_fields;            // "+N more" for sensors beyond the bound; may be empty.
    std::vector<SceneControl> controls; // The visible window only.
    bool more_above = false;            // Hidden controls above the window.
    bool more_below = false;
    std::string controls_position; // "3/9" when the list scrolls; may be empty.
    std::string controls_note;     // "Read-only"; may be empty.
    std::string hint;              // About the highlighted control; may be empty.
    std::string footer;
};

struct SceneNotification {
    std::string text;
    Color color;
};

// Greyscale camera image: always in calibration, and in the HUD while the
// demonstration camera feed is on (D-095).
struct ScenePreview {
    Rect hud_rect;            // Where the detection ROI appears in HUD space.
    bool mirrored = false;    // Horizontal flip.
    float brightness = 0.55f; // Tint factor; calibration keeps it dim.
};

// Liveness and server indicator at the top-left of the safe area (D-066).
struct SceneHeartbeat {
    Color color;
    double intensity = 1.0; // 0..1 opacity factor; pulses while frames arrive.
};

enum class SafeAreaStyle { Hidden, Corners, Outline };

struct Scene {
    Color background{0.0f, 0.0f, 0.0f, 1.0f};
    Rect safe_area{0.05, 0.05, 0.90, 0.90};
    SafeAreaStyle safe_area_style = SafeAreaStyle::Hidden;
    std::optional<ScenePreview> preview;
    std::optional<SceneHeartbeat> heartbeat;
    // The mapped camera-frame center that selection measures from (D-067).
    std::optional<Vec2> center_marker;

    // Leader line runs from the selected mark to the panel when both exist.
    std::optional<Vec2> leader_from;
    std::vector<SceneRing> rings;
    std::vector<SceneArrow> arrows;
    std::optional<ScenePanel> panel;

    std::vector<std::string> info_lines; // Diagnostics, bottom-left.
    std::vector<SceneNotification> notifications;
    // Persistent connection or authentication indicator, top right.
    std::optional<SceneNotification> connection_status;
    std::optional<SceneNotification> global_status;
};

} // namespace btxr
