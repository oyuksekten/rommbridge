// Cut down from SaveBridge's widgets (common/sdl/sbui/widgets.cpp), see widgets.hpp.
#include "sbui/widgets.hpp"

#include "ps/bar_glyph.hpp"
#include "ps/gfx.hpp"

#include <algorithm>

namespace theme = sbui::theme;

namespace
{
    using sbui::Rect;

    int tw(int size, std::string_view text) { return sb::gfx::text_width(size, text); }

    /// @brief Text centred in a rect. Glyphs sit about 5/8 of the size below the render y.
    void put_center(const Rect &r, int size, sb::gfx::Color c, std::string_view text)
    {
        sb::gfx::text(r.x + (r.w - tw(size, text)) / 2, r.y + r.h / 2 - (size * 5) / 8, size, sb::gfx::NO_WRAP, c, text);
    }

    ps::GlyphShape disc_shape(std::string_view g)
    {
        if (g == "cross") { return ps::GlyphShape::Cross; }
        if (g == "circle") { return ps::GlyphShape::Circle; }
        if (g == "square") { return ps::GlyphShape::Square; }
        if (g == "triangle") { return ps::GlyphShape::Triangle; }
        return ps::GlyphShape::Disc;
    }
} // namespace

void sbui::fill_round(const Rect &r, int radius, sb::gfx::Color c)
{
    if (r.w <= 0 || r.h <= 0) { return; }
    radius = std::min({radius, r.w / 2, r.h / 2});
    if (radius <= 0) { sb::gfx::fill(r.x, r.y, r.w, r.h, c); }
    else { ps::gfx::fill_round(r.x, r.y, r.w, r.h, radius, c); }
}

int sbui::glyph_size(std::string_view name, ps::Size size)
{
    if (name == "menu") { return tw(ps::grown(12, size), ps::gfx::menu_label()) + ps::grown(16, size); }
    return ps::grown(ps::bar_glyph::HEIGHT, size);
}

void sbui::draw_glyph(const Rect &r, std::string_view name, ps::Size size)
{
    if (name == "menu")
    {
        ps::gfx::bar_glyph(ps::GlyphShape::Box, r.x, r.y, r.w, r.h, theme::EDGE, theme::GROUND, size);
        put_center(r, ps::grown(12, size), theme::QUIET, ps::gfx::menu_label());
        return;
    }
    ps::gfx::bar_glyph(disc_shape(name), r.x, r.y, r.w, r.h, theme::TEXT, theme::GROUND, size);
}

sb::gfx::Color sbui::cover_color(std::string_view name)
{
    static constexpr uint32_t COVERS[] = {0x5A2A22, 0x2E4A3A, 0x29405E, 0x4A3A5E, 0x3A3F47, 0x4A4226};
    uint32_t h                         = 2166136261u;
    for (const char c : name) { h = (h ^ static_cast<uint8_t>(c)) * 16777619u; }
    return theme::rgb(COVERS[h % (sizeof(COVERS) / sizeof(COVERS[0]))]);
}
