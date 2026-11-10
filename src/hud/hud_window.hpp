#pragma once

// Borderless fullscreen SDL3 window with an OpenGL 3.3 core context
// (spec 5.2). The user places the window on the VITURE output manually.

#include "input/keyboard_adapter.hpp"

#include <expected>
#include <memory>
#include <string>

namespace btxr {

struct WindowSettings {
    std::string title = "BeastTagXR";
    bool fullscreen = true;
    bool hide_cursor = true;
};

class HudWindow {
public:
    static std::expected<std::unique_ptr<HudWindow>, std::string> create(const WindowSettings& settings);
    ~HudWindow();
    HudWindow(const HudWindow&) = delete;
    HudWindow& operator=(const HudWindow&) = delete;

    // Forwards key presses to `keyboard`. Returns false when the window was
    // closed or the process received a quit request.
    bool pump_events(KeyboardAdapter& keyboard);

    void size_in_pixels(int& width, int& height) const;
    void swap();
    bool has_vsync() const { return vsync_; }
    std::string display_name() const;

private:
    struct Impl;
    explicit HudWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
    bool vsync_ = false;
};

} // namespace btxr
