// The bar's button glyphs (the white disc with a face button's symbol, the rounded box behind L, R and the labelled buttons), drawn
// anti-aliased on the CPU at the screen's pixel size, so the SDL side makes one texture per glyph and size and the host tests can
// check them. The SDL side draws the box's label (L, START, ...) and a disc's letter over the image with the font.
#pragma once
#include <cstdint>
#include <vector>

namespace ps
{
    /// The layout (1280x720 units) the bar and the chips are drawn in.
    namespace bar_glyph
    {
        inline constexpr int HEIGHT = 24;   // every glyph's height, and a disc's width
        inline constexpr int LR_WIDTH = 32; // the L and R boxes' width
    } // namespace bar_glyph

    /// @brief Disc: the plain disc (a letter goes on it). Cross, Circle, Square, Triangle: the disc with that face button's symbol.
    /// Box: the rounded box with a one-unit rim.
    enum class GlyphShape
    {
        Disc,
        Cross,
        Circle,
        Square,
        Triangle,
        Box
    };

    /// @brief width x height pixels, row by row, each 0xAARRGGBB (SDL_PIXELFORMAT_ARGB8888) with straight alpha.
    struct GlyphImage
    {
            int width{};
            int height{};
            std::vector<uint32_t> argb{};

            uint32_t at(int x, int y) const { return argb[static_cast<size_t>(y) * width + x]; }
    };

    /// @brief The glyph in width x height pixels, at scale pixels per layout unit (0.75 on the Vita, 1.5 on the PS4): the disc or the
    /// box fills the whole image (a disc is rounded all the way), and the symbol, the box's corners and its rim are sized in units.
    /// body is the disc's colour, or the box's rim; mark is the symbol's, or the box's inside; both 0xRRGGBB. Coverage is 16x16
    /// supersampled. An empty image for a width or height outside 1..1024 or a scale that is not > 0.
    GlyphImage draw_bar_glyph(GlyphShape shape, int width, int height, double scale, uint32_t body, uint32_t mark);
} // namespace ps
