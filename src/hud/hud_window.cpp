#include "hud/hud_window.hpp"

#include "diagnostics/log.hpp"

#include <SDL3/SDL.h>

#include <optional>

namespace btxr {
namespace {

std::optional<Key> map_key(SDL_Keycode key) {
    switch (key) {
    case SDLK_UP:
        return Key::Up;
    case SDLK_DOWN:
        return Key::Down;
    case SDLK_LEFT:
        return Key::Left;
    case SDLK_RIGHT:
        return Key::Right;
    case SDLK_TAB:
        return Key::Tab;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        return Key::Enter;
    case SDLK_SPACE:
        return Key::Space;
    case SDLK_ESCAPE:
        return Key::Escape;
    case SDLK_BACKSPACE:
        return Key::Backspace;
    case SDLK_R:
        return Key::R;
    case SDLK_F5:
        return Key::F5;
    case SDLK_F:
        return Key::F;
    case SDLK_C:
        return Key::C;
    case SDLK_Q:
        return Key::Q;
    case SDLK_V:
        return Key::V;
    case SDLK_DELETE:
        return Key::Delete;
    default:
        return std::nullopt;
    }
}

} // namespace

struct HudWindow::Impl {
    SDL_Window* window = nullptr;
    SDL_GLContext context = nullptr;

    ~Impl() {
        if (context)
            SDL_GL_DestroyContext(context);
        if (window)
            SDL_DestroyWindow(window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
};

std::expected<std::unique_ptr<HudWindow>, std::string> HudWindow::create(const WindowSettings& s) {
    SDL_SetHint(SDL_HINT_APP_ID, "beasttagxr");
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        return std::unexpected(std::string("SDL video initialization failed: ") + SDL_GetError());
    }
    auto impl = std::make_unique<Impl>();

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (s.fullscreen) {
        flags |= SDL_WINDOW_FULLSCREEN | SDL_WINDOW_BORDERLESS;
    } else {
        flags |= SDL_WINDOW_RESIZABLE;
    }

    // Multisampling smooths ring edges; fall back if the driver refuses it.
    for (int samples : {4, 0}) {
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, samples > 0 ? 1 : 0);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, samples);
        impl->window = SDL_CreateWindow(s.title.c_str(), 1280, 720, flags);
        if (impl->window) {
            impl->context = SDL_GL_CreateContext(impl->window);
            if (impl->context)
                break;
            SDL_DestroyWindow(impl->window);
            impl->window = nullptr;
        }
    }
    if (!impl->window || !impl->context) {
        return std::unexpected(std::string("cannot create OpenGL window: ") + SDL_GetError());
    }
    SDL_GL_MakeCurrent(impl->window, impl->context);

    if (s.hide_cursor) {
        SDL_HideCursor();
    }

    auto window = std::unique_ptr<HudWindow>(new HudWindow(std::move(impl)));
    window->vsync_ = SDL_GL_SetSwapInterval(1);
    log::info("hud", "window_created",
              {{"video_driver", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "unknown"},
               {"fullscreen", s.fullscreen},
               {"vsync", window->vsync_}});
    return window;
}

HudWindow::HudWindow(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
HudWindow::~HudWindow() = default;

bool HudWindow::pump_events(KeyboardAdapter& keyboard) {
    bool keep_running = true;
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            keep_running = false;
            break;
        case SDL_EVENT_KEY_DOWN:
            if (auto key = map_key(ev.key.key)) {
                keyboard.push({*key, (ev.key.mod & SDL_KMOD_SHIFT) != 0, ev.key.repeat});
            }
            break;
        case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            log::info("hud", "window_display_changed", {{"display", display_name()}});
            break;
        default:
            break;
        }
    }
    return keep_running;
}

void HudWindow::size_in_pixels(int& width, int& height) const {
    if (!SDL_GetWindowSizeInPixels(impl_->window, &width, &height)) {
        width = height = 0;
    }
}

void HudWindow::swap() {
    SDL_GL_SwapWindow(impl_->window);
}

std::string HudWindow::display_name() const {
    SDL_DisplayID id = SDL_GetDisplayForWindow(impl_->window);
    const char* name = id ? SDL_GetDisplayName(id) : nullptr;
    return name ? name : "unknown";
}

} // namespace btxr
