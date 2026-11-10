#pragma once

// SDL_ttf text rasterized into cached OpenGL textures. Requires a current
// OpenGL context for its whole lifetime.

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>

namespace btxr {

enum class FontRole { Small, Body, Title };

struct TextTexture {
    unsigned int texture = 0;  // GL_RGBA, white glyphs with alpha coverage.
    int width = 0;
    int height = 0;
};

class TextRenderer {
public:
    // `font_path` may be empty to search the built-in list.
    static std::expected<std::unique_ptr<TextRenderer>, std::string> create(const std::string& font_path);
    ~TextRenderer();
    TextRenderer(const TextRenderer&) = delete;
    TextRenderer& operator=(const TextRenderer&) = delete;

    // Pixel sizes for each role; changing sizes clears the cache.
    void set_sizes(float small_px, float body_px, float title_px);

    // Returns a cached texture for sanitized `text`, or an empty texture for
    // empty input. Entries not used for a while are evicted by end_frame().
    TextTexture get(FontRole role, std::string_view text);
    void end_frame();

    const std::string& font_path() const { return font_path_; }

private:
    struct Impl;
    explicit TextRenderer(std::unique_ptr<Impl> impl, std::string path);
    std::unique_ptr<Impl> impl_;
    std::string font_path_;
};

} // namespace btxr
