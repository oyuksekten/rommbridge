#pragma once
#include "shared/ui/ps/preview.hpp"

namespace rb::preview {

struct Button {
    uint32_t mask;
    Key key;
    const char* name;
};
// Circle wins over a simultaneous Cross. Ignore buttons held at launch or on return from the system menu.
inline constexpr Button buttons[] = {
    {0x2000, Key::Circle, "Circle"}, {0x4000, Key::Cross, "Cross"}, {0x8, Key::Options, "Options"},
    {0x10, Key::Up, "Up"}, {0x20, Key::Right, "Right"}, {0x40, Key::Down, "Down"}, {0x80, Key::Left, "Left"},
    {0x1, Key::Other, "Create"}, {0x2, Key::Other, "L3"}, {0x4, Key::Other, "R3"},
    {0x100, Key::Other, "L2"}, {0x200, Key::Other, "R2"}, {0x400, Key::Other, "L1"}, {0x800, Key::Other, "R1"},
    {0x1000, Key::Other, "Triangle"}, {0x8000, Key::Other, "Square"}, {0x100000, Key::Other, "Touch pad"},
};

class Buttons {
public:
    const Button* read(uint32_t held) {
        if (held & 0x80000000u) {
            reset();
            return nullptr;
        }
        const uint32_t down = held & ~before_;
        before_ = held;
        for (const auto& button : buttons)
            if (down & button.mask) return &button;
        return nullptr;
    }
    void reset() { before_ = UINT32_MAX; }

private:
    uint32_t before_ = UINT32_MAX;
};

}  // namespace rb::preview
