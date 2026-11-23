#pragma once

// OpenGL 3.3 HUD renderer. Draws a Scene in the order required by spec 5.6:
// background, leader line, marks, panel background, panel text, then
// notifications and global status.

#include "capture/frame.hpp"
#include "hud/scene.hpp"

#include <expected>
#include <memory>
#include <string>

namespace btxr {

class Renderer {
public:
    // Requires a current OpenGL context. `ui_scale` is applied at startup.
    static std::expected<std::unique_ptr<Renderer>, std::string>
    create(const std::string& font_path, const std::string& fallback_font_path, double ui_scale);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Uploads the detection region of `frame` for the calibration preview.
    void upload_preview(const GrayFrame& frame, const Rect& roi_px);

    void render(const Scene& scene, int width_px, int height_px);

    const std::string& font_path() const;
    const std::string& fallback_font_path() const;

private:
    struct Impl;
    explicit Renderer(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace btxr
