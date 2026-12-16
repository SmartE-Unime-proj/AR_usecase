#pragma once

// Fixed keyboard bindings (spec 9.2). The HUD window converts toolkit key
// events into KeyPress values so that this adapter stays free of SDL types.

#include "input/input.hpp"

#include <optional>
#include <vector>

namespace btxr {

enum class Key {
    Up,
    Down,
    Left,
    Right,
    Tab,
    Enter,
    Space,
    Escape,
    Backspace,
    R,
    F5,
    F,
    C,
    Q,
    V,
    Delete,
};

struct KeyPress {
    Key key;
    bool shift = false;
    bool repeat = false;
};

// Pure translation of one key press in the given mode.
std::optional<InputEvent> translate_key(const KeyPress& press, InputMode mode);

class KeyboardAdapter final : public InputAdapter {
public:
    void push(const KeyPress& press) { pending_.push_back(press); }
    void collect(InputMode mode, std::vector<InputEvent>& out) override;

private:
    std::vector<KeyPress> pending_;
};

} // namespace btxr
