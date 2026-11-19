#include "hud/text_renderer.hpp"

#include "hud/text_sanitize.hpp"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <epoxy/gl.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <unordered_map>

namespace btxr {
namespace {

constexpr std::array kFontCandidates{
    "/usr/share/fonts/fira-sans/FiraSans-Regular.otf",
    "/usr/share/fonts/source-sans-3/SourceSans3-Regular.otf",
    "/usr/share/fonts/liberation-fonts/LiberationSans-Regular.ttf",
    "/usr/share/fonts/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/noto/NotoSans-Regular.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
};

// DejaVu Sans covers many symbols the main candidates lack, such as U+2615.
constexpr std::array kFallbackCandidates{
    "/usr/share/fonts/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
};
constexpr std::string_view kNoFallback = "none";

constexpr std::uint64_t kEvictAfterFrames = 120;
constexpr std::size_t kMaxEntries = 512;
constexpr std::size_t kMaxTextLength = 200;

struct Entry {
    TextTexture tex;
    std::uint64_t last_used = 0;
};

template <std::size_t N>
std::string first_existing(const std::array<const char*, N>& candidates) {
    for (const char* candidate : candidates) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec)) {
            return candidate;
        }
    }
    return {};
}

} // namespace

struct TextRenderer::Impl {
    std::array<TTF_Font*, 3> fonts{};
    // One per role, sized like its font; SDL_ttf needs that (D-104).
    std::array<TTF_Font*, 3> fallbacks{};
    std::unordered_map<std::string, Entry> cache;
    std::uint64_t frame = 0;

    ~Impl() {
        clear();
        // Fallbacks must outlive the fonts that use them.
        for (TTF_Font* f : fonts) {
            if (f)
                TTF_CloseFont(f);
        }
        for (TTF_Font* f : fallbacks) {
            if (f)
                TTF_CloseFont(f);
        }
        TTF_Quit();
    }

    void clear() {
        for (auto& [key, e] : cache) {
            glDeleteTextures(1, &e.tex.texture);
        }
        cache.clear();
    }
};

std::expected<std::unique_ptr<TextRenderer>, std::string>
TextRenderer::create(const std::string& font_path, const std::string& fallback_path) {
    std::string path = font_path.empty() ? first_existing(kFontCandidates) : font_path;
    if (path.empty()) {
        return std::unexpected(std::string("no usable font found; set hud.font in the configuration"));
    }
    // A missing default fallback only narrows the repertoire; an explicit one
    // that fails to open is a configuration error.
    std::string fallback;
    if (fallback_path.empty()) {
        fallback = first_existing(kFallbackCandidates);
    } else if (fallback_path != kNoFallback) {
        fallback = fallback_path;
    }
    if (fallback == path) {
        fallback.clear();
    }
    if (!TTF_Init()) {
        return std::unexpected(std::string("SDL_ttf initialization failed: ") + SDL_GetError());
    }
    auto impl = std::make_unique<Impl>();
    for (TTF_Font*& f : impl->fonts) {
        f = TTF_OpenFont(path.c_str(), 24.0f);
        if (!f) {
            return std::unexpected("cannot open font '" + path + "': " + SDL_GetError());
        }
    }
    if (!fallback.empty()) {
        // Attach before the first render: glyphs looked up earlier stay
        // cached as missing.
        for (std::size_t i = 0; i < impl->fonts.size(); ++i) {
            impl->fallbacks[i] = TTF_OpenFont(fallback.c_str(), 24.0f);
            if (!impl->fallbacks[i] || !TTF_AddFallbackFont(impl->fonts[i], impl->fallbacks[i])) {
                return std::unexpected("cannot use fallback font '" + fallback + "': " + SDL_GetError());
            }
        }
    }
    return std::unique_ptr<TextRenderer>(new TextRenderer(std::move(impl), path, fallback));
}

TextRenderer::TextRenderer(std::unique_ptr<Impl> impl, std::string path, std::string fallback_path)
    : impl_(std::move(impl)), font_path_(std::move(path)), fallback_font_path_(std::move(fallback_path)) {}

TextRenderer::~TextRenderer() = default;

void TextRenderer::set_sizes(float small_px, float body_px, float title_px) {
    const std::array sizes{small_px, body_px, title_px};
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        // Fallback first: resizing a font clears its glyph cache, which
        // would otherwise keep the fallback's old metrics.
        const float size = std::max(sizes[i], 6.0f);
        if (impl_->fallbacks[i]) {
            TTF_SetFontSize(impl_->fallbacks[i], size);
        }
        TTF_SetFontSize(impl_->fonts[i], size);
    }
    impl_->clear();
}

TextTexture TextRenderer::get(FontRole role, std::string_view text) {
    if (text.empty()) {
        return {};
    }
    TTF_Font* font = impl_->fonts[static_cast<std::size_t>(role)];
    // TTF_FontHasGlyph also searches the fallback fonts.
    std::string clean = sanitize_hud_text(text, kMaxTextLength, [font](char32_t cp) {
        return TTF_FontHasGlyph(font, static_cast<Uint32>(cp));
    });
    std::string key;
    key.reserve(clean.size() + 2);
    key.push_back(static_cast<char>('0' + static_cast<int>(role)));
    key.push_back('|');
    key += clean;

    if (auto it = impl_->cache.find(key); it != impl_->cache.end()) {
        it->second.last_used = impl_->frame;
        return it->second.tex;
    }
    if (impl_->cache.size() >= kMaxEntries) {
        impl_->clear();
    }

    SDL_Surface* rendered =
        TTF_RenderText_Blended(font, clean.c_str(), clean.size(), SDL_Color{255, 255, 255, 255});
    if (!rendered) {
        return {};
    }
    SDL_Surface* rgba = SDL_ConvertSurface(rendered, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(rendered);
    if (!rgba) {
        return {};
    }

    TextTexture tex;
    tex.width = rgba->w;
    tex.height = rgba->h;
    glGenTextures(1, &tex.texture);
    glBindTexture(GL_TEXTURE_2D, tex.texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, rgba->pitch / 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, rgba->w, rgba->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba->pixels);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    SDL_DestroySurface(rgba);

    impl_->cache.emplace(std::move(key), Entry{tex, impl_->frame});
    return tex;
}

void TextRenderer::end_frame() {
    ++impl_->frame;
    std::erase_if(impl_->cache, [this](auto& kv) {
        if (impl_->frame - kv.second.last_used > kEvictAfterFrames) {
            glDeleteTextures(1, &kv.second.tex.texture);
            return true;
        }
        return false;
    });
}

} // namespace btxr
