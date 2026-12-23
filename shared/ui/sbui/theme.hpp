#pragma once

#include "sb/gfx.hpp"

#include <cstdint>

/// The PC app's colours (app/ui/style.css), as the Switch app draws them.
namespace sbui::theme
{
    /// @brief 0xRRGGBB to a colour, fully opaque.
    constexpr sb::gfx::Color rgb(uint32_t value, uint8_t alpha = 0xFF) noexcept { return sb::gfx::Color{(value << 8) | alpha}; }

    inline constexpr sb::gfx::Color GROUND = rgb(0x11151B);
    inline constexpr sb::gfx::Color SIDE   = rgb(0x171C24);
    inline constexpr sb::gfx::Color PANEL  = rgb(0x1B212A);
    inline constexpr sb::gfx::Color RAISED = rgb(0x1F2630);
    inline constexpr sb::gfx::Color LINE   = rgb(0x2A3340);
    inline constexpr sb::gfx::Color EDGE   = rgb(0x3A4553);
    inline constexpr sb::gfx::Color TEXT   = rgb(0xE8ECF1);
    inline constexpr sb::gfx::Color QUIET  = rgb(0xAEB7C2);
    inline constexpr sb::gfx::Color ACCENT = rgb(0x7FE3D4);
    inline constexpr sb::gfx::Color INFO   = rgb(0x8FC1FF);
    inline constexpr sb::gfx::Color WARN   = rgb(0xF2B84B);

    /// @brief Banner fills.
    inline constexpr sb::gfx::Color BANNER_OK   = rgb(0x16302E);
    inline constexpr sb::gfx::Color BANNER_INFO = rgb(0x172A44);
    inline constexpr sb::gfx::Color BANNER_WARN = rgb(0x3A2C10);

    /// @brief Detail text inside a banner, text on an accent button, the avatar, the dimmed area behind a dialog.
    inline constexpr sb::gfx::Color DETAIL     = rgb(0xD3DAE2);
    inline constexpr sb::gfx::Color ON_ACCENT  = rgb(0x0E2522);
    inline constexpr sb::gfx::Color AVATAR     = rgb(0x3D5A80);
    inline constexpr sb::gfx::Color DIM        = rgb(0x000000, 0xB4);
} // namespace sbui::theme
