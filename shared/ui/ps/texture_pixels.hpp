// The pixels of a texture made from one of our own ARGB images (a glyph, a rounded corner, a logo's mask, a bar glyph), so that every
// renderer shows the image whole. Pure, so the host tests cover it; common/sdl/gfx_sdl.cpp makes every such texture through it.
// Why (on a PSP-3000 the stems of t, l, i and f vanished, and text looked blocky): SDL's PSP renderer
// (SDL 2.32.10, src/render/psp/SDL_render_psp.c) has no ARGB8888 textures, so SDL_CreateTexture made each one in the first format it has
// with alpha, ABGR1555, and its one bit of alpha turned every soft glyph edge on or off. And the PSP's GE reads a texture's rows a
// buffer width apart that it rounds down to whole 16 bytes (0 becomes 16 bytes), while SDL packs the rows at the width's power of two: a
// texture whose row is under 16 bytes was read with the wrong stride, so a glyph 1 to 4 pixels wide kept only its top rows.
#pragma once
#include <cstdint>
#include <vector>

namespace ps
{
    /// @brief SDL_PIXELFORMAT_ARGB8888 and SDL_PIXELFORMAT_ABGR8888 (gfx_sdl.cpp checks them against SDL's own).
    inline constexpr uint32_t PIXELS_ARGB8888 = 0x16362004u;
    inline constexpr uint32_t PIXELS_ABGR8888 = 0x16762004u;

    /// @brief The narrowest texture made: 4 pixels of 4 bytes are the GE's 16-byte row.
    inline constexpr int MIN_TEXTURE_WIDTH = 4;

    /// @brief The format our ARGB textures are made in on a renderer with these texture formats: ARGB8888 when it has it, else
    /// ABGR8888 when it has that (the PSP's 8888), else ARGB8888 (SDL converts, as before).
    uint32_t texture_format(const std::vector<uint32_t> &rendererFormats);

    /// @brief A texture's pixels: width x height, row after row, in the format they were made for.
    struct TexturePixels
    {
            int width{};
            int height{};
            std::vector<uint32_t> pixels{};
    };

    /// @brief The image (argb: width x height, 0xAARRGGBB) as a texture's pixels in `format` (PIXELS_ARGB8888 or PIXELS_ABGR8888): at
    /// least MIN_TEXTURE_WIDTH wide, with transparent columns on the right. Draw it with the source rect {0, 0, width, height} of the
    /// image, so the added columns never show. Empty for an empty image.
    ps::TexturePixels texture_pixels(const uint32_t *argb, int width, int height, uint32_t format);

    /// @brief A glyph's alpha for stb_truetype's coverage: 255 * (coverage / 255) ^ 0.8. Below 1 it thickens thin strokes a little, so
    /// they survive the console upscaling a 1080p frame to a 4K TV.
    uint8_t glyph_alpha(uint8_t coverage);
} // namespace ps
