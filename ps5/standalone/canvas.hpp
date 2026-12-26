#pragma once
#include "shared/ui/ps/preview_draw.hpp"
#include "fonts.hpp"

namespace rb::preview {

// VideoOut expects red in the low byte. Text is blended against the solid panel beneath it.
inline uint32_t pixel(uint32_t rgb, uint32_t bg = 0, unsigned alpha = 255) {
    const auto channel = [&](int shift) {
        return (((rgb >> shift) & 255) * alpha + ((bg >> shift) & 255) * (255 - alpha) + 127) / 255;
    };
    return 0xff000000u | (channel(0) << 16) | (channel(8) << 8) | channel(16);
}

template<class Frame>
struct Canvas {
    Frame frame;
    bool dimmed = false;
    uint32_t shade(uint32_t rgb) const { return dimmed ? (rgb & 0xfcfcfc) >> 2 : rgb; }
    void clear(uint32_t rgb) { frame.clear(pixel(shade(rgb))); }
    void fill(int x, int y, int w, int h, uint32_t rgb) { frame.fill(x, y, w, h, pixel(shade(rgb))); }
    void logo(int x, int y) {
        for (const auto& dot : logoPixels) fill(x + dot.x, y + dot.y, 1, 1, dot.rgb);
    }
    int measure(Font font, std::string_view value) const {
        int width = 0;
        for (unsigned char ch : value) {
            if (ch < 32 || ch > 126) ch = '?';
            width += glyphs[static_cast<unsigned>(font) * 95 + ch - 32].advance;
        }
        return width;
    }
    void text(int x, int y, Font font, uint32_t rgb, uint32_t bg, std::string_view value) {
        for (unsigned char ch : value) {
            if (ch < 32 || ch > 126) ch = '?';
            const auto glyph = glyphs[static_cast<unsigned>(font) * 95 + ch - 32];
            for (unsigned i = glyph.first; i < glyph.end; ++i) {
                const auto run = ink[i];
                frame.fill(x + run.x - 4, y + run.y, run.width, 1, pixel(shade(rgb), shade(bg), run.alpha));
            }
            x += glyph.advance;
        }
    }
};

}  // namespace rb::preview
