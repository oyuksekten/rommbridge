// The consoles' own drawing calls, beside sb::gfx (fill, text, images), on an SDL renderer: the renderer and the screen's scale, the
// present hook, the fonts, anti-aliased shapes and bar glyphs. Everything is laid out at 1280x720 and
// scaled by `scale` here (1.5 on the PS4's 1920x1080, 0.75 on the Vita's 960x544), so edges and text stay sharp. Main thread only.
// Text alpha: sb/gfx.hpp says sb::gfx::text ignores the colour's alpha; here it is applied. sb::gfx::NO_WRAP is 0 and any wrap <= 0 draws one line.
#pragma once
#include "sb/gfx.hpp"
#include "ps/bar_glyph.hpp"
#include "ps/ui_size.hpp"

#include <SDL2/SDL.h>
#include <cstdint>
#include <span>
#include <string_view>

namespace ps::gfx
{
    /// @brief The renderer to draw with, and the screen's size over the 1280x720 layout's.
    void initialize(SDL_Renderer *renderer, float scale);

    SDL_Renderer *renderer() noexcept;

    /// @brief The layout's pixels to the screen's.
    float scale() noexcept;

    /// @brief Shows the frame drawn on `renderer`: SDL_RenderPresent, unless the platform set its own (the PS3 copies a software
    /// renderer's canvas to the screen).
    void present(SDL_Renderer *renderer) noexcept;

    /// @brief What present() does from now on; nullptr goes back to SDL_RenderPresent.
    void set_present(void (*show)(SDL_Renderer *renderer)) noexcept;

    /// @brief The smallest text drawn, in screen pixels: each font size is drawn at max(its scaled size, px), and its lines step at
    /// least that much further apart. 0 (the default) changes nothing; the PSP's 480x272 sets 11.
    void set_min_text_px(int px) noexcept;

    /// @brief The label of the bar's "menu" glyph: "OPTIONS" on the PS4, "START" on the Vita. Copied.
    void set_menu_label(std::string_view label);

    std::string_view menu_label() noexcept;

    /// @brief Font sizes from this up are drawn in the semibold face (titles), smaller ones in the regular face.
    inline constexpr int SEMIBOLD_FROM = 22;

    /// @brief Reads both TTF files. False when either can't be read or isn't a font; text then draws nothing and measures 0.
    bool fonts_start(const char *regularPath, const char *semiboldPath);

    /// @brief The same with the files' bytes, which are copied.
    bool fonts_start(std::span<const unsigned char> regular, std::span<const unsigned char> semibold);

    /// @brief Frees the glyphs, the fonts and every texture kept here.
    void fonts_stop();

    /// @brief A rounded rectangle with anti-aliased corners, in layout units: the corners come from a cached quarter-disc per physical radius.
    /// Throws std::bad_alloc when there is no memory for a new corner, like bar_glyph and sb::gfx::text; what is missing is made at a later call.
    bool fill_round(int x, int y, int w, int h, int radius, sb::gfx::Color c);

    /// @brief A bar glyph (ps::draw_bar_glyph) filling the layout rect, anti-aliased at the screen's pixels. body is the disc or the
    /// box's rim, mark the symbol or the box's inside; at ps::Size::Big the glyph's parts grow by a quarter. False when nothing was drawn.
    bool bar_glyph(ps::GlyphShape shape, int x, int y, int w, int h, sb::gfx::Color body, sb::gfx::Color mark, ps::Size size);

    /// @brief Wraps an SDL texture (taken over, also when this throws; destroyed with the image) as an sb::gfx image.
    sb::gfx::Image texture(SDL_Texture *texture, int w, int h);
} // namespace ps::gfx
