// Three of SaveBridge's widgets, for RomMBridge: rounded boxes, button glyphs and the colour behind a missing cover.
#pragma once
#include "ps/ui_size.hpp"
#include "sb/gfx.hpp"
#include "sbui/nav.hpp"
#include "sbui/theme.hpp"

#include <string_view>

namespace sbui
{
    inline constexpr int SCREEN_W = 1280;
    inline constexpr int SCREEN_H = 720;

    /// @brief A filled rectangle with rounded corners. `radius` is limited to half the shorter side.
    void fill_round(const Rect &r, int radius, sb::gfx::Color c);

    /// @brief One glyph ("cross", "circle", "square", "triangle", or "menu", "SELECT", "R3", "L1 R1" or "L2 R2" for a labelled box) drawn in `r` at `size`; glyph_size is
    /// the width it needs (its height is ps::grown(24, size)).
    void draw_glyph(const Rect &r, std::string_view glyph, ps::Size size);
    int glyph_size(std::string_view glyph, ps::Size size);

    /// @brief The colour of the box that stands for a missing cover.
    sb::gfx::Color cover_color(std::string_view name);
} // namespace sbui
