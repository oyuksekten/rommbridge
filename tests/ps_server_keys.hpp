#pragma once
#include "shared/ui/ps/preview.hpp"
#include <cassert>

namespace rb::preview {
inline void enter_address(Screens& s, std::string_view host) {
    assert(s.card() == Card::Server);
    for (char c : host) {
        const auto pos = std::string_view(ServerEditor::keys).find(c);
        assert(pos != std::string_view::npos);
        const int start = s.editor().key;
        const int dx = int(pos) % 10 - start % 10, dy = int(pos) / 10 - start / 10;
        for (int i = 0; i < dx; ++i) s.press(Key::Right);
        for (int i = 0; i > dx; --i) s.press(Key::Left);
        for (int i = 0; i < dy; ++i) s.press(Key::Down);
        for (int i = 0; i > dy; --i) s.press(Key::Up);
        s.press(Key::Cross);
    }
}
}  // namespace rb::preview
