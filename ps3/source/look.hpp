// The app's own colours. All else comes from SaveBridge's theme. Nothing else in the app names the accent.
#pragma once
#include "sbui/theme.hpp"

namespace look {

inline constexpr sb::gfx::Color accent = sbui::theme::ACCENT;
inline constexpr sb::gfx::Color onAccent = sbui::theme::ON_ACCENT;  // text on it
inline constexpr sb::gfx::Color raised = sbui::theme::rgb(0x232B36);
// Lighter than the rest, because many controllers are nearly black.
inline constexpr sb::gfx::Color tile = sbui::theme::rgb(0x3B4656);
inline constexpr sb::gfx::Color tileChosen = sbui::theme::rgb(0x50607A);
// The bar of a download's step, below the one of the whole game in the accent colour.
inline constexpr sb::gfx::Color stepBar = sbui::theme::rgb(0x7AA5DC);

// The background in the colour of a cover (tint_of), at this place between the top, 0, and the bottom, 1000. It stays so dark that
// all texts can be read on it.
constexpr sb::gfx::Color ground(uint32_t tint, int place) {
    constexpr int top = 200, bottom = 30;  // thousandths of the tint
    if (tint == 0) return sbui::theme::GROUND;
    const int part = top + (bottom - top) * place / 1000;
    uint32_t color = 0;
    for (const int shift : {16, 8, 0}) {
        const int from = static_cast<int>(sbui::theme::GROUND.rgba >> (shift + 8) & 255), to = static_cast<int>(tint >> shift & 255);
        color |= static_cast<uint32_t>(from + (to - from) * part / 1000) << shift;
    }
    return sbui::theme::rgb(color);
}

}  // namespace look
