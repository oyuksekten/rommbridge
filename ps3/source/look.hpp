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

}  // namespace look
