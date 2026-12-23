// Our ARGB images as texture pixels every renderer shows whole (ps/texture_pixels.hpp).
#include "ps/texture_pixels.hpp"

#include <algorithm>
#include <array>
#include <cmath>

uint32_t ps::texture_format(const std::vector<uint32_t> &rendererFormats)
{
    const auto has = [&rendererFormats](uint32_t format) { return std::find(rendererFormats.begin(), rendererFormats.end(), format) != rendererFormats.end(); };
    if (has(ps::PIXELS_ARGB8888)) { return ps::PIXELS_ARGB8888; }
    if (has(ps::PIXELS_ABGR8888)) { return ps::PIXELS_ABGR8888; }
    return ps::PIXELS_ARGB8888;
}

ps::TexturePixels ps::texture_pixels(const uint32_t *argb, int width, int height, uint32_t format)
{
    if (!argb || width <= 0 || height <= 0) { return {}; }
    ps::TexturePixels out{.width = std::max(width, ps::MIN_TEXTURE_WIDTH), .height = height};
    out.pixels.assign(static_cast<size_t>(out.width) * static_cast<size_t>(height), 0u);
    const bool swap = format == ps::PIXELS_ABGR8888;
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            const uint32_t p = argb[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
            // ABGR: red and blue change places.
            out.pixels[static_cast<size_t>(y) * static_cast<size_t>(out.width) + static_cast<size_t>(x)] =
                swap ? (p & 0xFF00FF00u) | ((p >> 16) & 0xFFu) | ((p & 0xFFu) << 16) : p;
        }
    }
    return out;
}

uint8_t ps::glyph_alpha(uint8_t coverage)
{
    static const std::array<uint8_t, 256> table = []
    {
        std::array<uint8_t, 256> t{};
        for (int i = 0; i < 256; ++i) { t[static_cast<size_t>(i)] = static_cast<uint8_t>(std::lround(255.0 * std::pow(i / 255.0, 0.8))); }
        return t;
    }();
    return table[coverage];
}
