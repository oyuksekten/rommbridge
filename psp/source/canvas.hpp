// Draws into a picture in memory. It is the PSP's own kind: 480 x 272, 32 bits, red in the lowest byte, and lines of 512
// pixels, so that main can copy it to the screen as it is. Without anything of the console, so that the PC draws the same.
#pragma once
#include <algorithm>
#include <cstdint>

inline constexpr int screenWidth = 480, screenHeight = 272, screenLine = 512;

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    int right() const { return x + w; }
    int bottom() const { return y + h; }
    bool empty() const { return w <= 0 || h <= 0; }
    bool operator==(const Rect&) const = default;
};
inline Rect both(const Rect& a, const Rect& b) {  // what they share
    const int x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    return {x, y, std::min(a.right(), b.right()) - x, std::min(a.bottom(), b.bottom()) - y};
}
inline Rect around(const Rect& a, const Rect& b) {  // the smallest one that holds them
    if (a.empty()) return b;
    if (b.empty()) return a;
    const int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.right(), b.right()) - x, std::max(a.bottom(), b.bottom()) - y};
}
inline Rect grown(const Rect& a, int by) { return {a.x - by, a.y - by, a.w + 2 * by, a.h + 2 * by}; }

using Pixel = uint32_t;  // 0xAABBGGRR
constexpr Pixel solid(uint32_t value) { return 0xFF000000 | (value & 0xFF) << 16 | (value & 0xFF00) | (value >> 16 & 0xFF); }
// part: from 0 to 255 of `over`. The result is opaque.
inline Pixel mix(Pixel under, Pixel over, uint32_t part) {
    part += part >> 7;
    const uint32_t rest = 256 - part;
    const uint32_t redBlue = ((under & 0xFF00FF) * rest + (over & 0xFF00FF) * part) >> 8 & 0xFF00FF;
    const uint32_t green = ((under & 0xFF00) * rest + (over & 0xFF00) * part) >> 8 & 0xFF00;
    return 0xFF000000 | redBlue | green;
}

// The symbols on the PSP's buttons, the tick in a box, what the buttons of a game's page do, and the mark of a favourite.
enum class Symbol : uint8_t { Cross, Circle, Square, Triangle, Arrows, Tick, Play, Download, Delete, List, Star, Info, Stack };

class Canvas {
public:
    // pixels: screenLine * screenHeight of them. They stay the caller's.
    explicit Canvas(Pixel* pixels) : pixels_(pixels) {}

    // Nothing is drawn outside.
    void clip(const Rect& area) { clip_ = both(area, {0, 0, screenWidth, screenHeight}); }

    void fill(const Rect& box, Pixel color);
    void round(const Rect& box, int radius, Pixel color);  // radius: at most 10
    // Mixes everything there with this color.
    void dim(const Rect& box, Pixel color, uint32_t part);
    // coverage: one byte for each pixel, row by row.
    void mask(int x, int y, int w, int h, const uint8_t* coverage, Pixel color);
    // transparent: by the pixels' own alpha.
    void picture(int x, int y, int w, int h, const Pixel* source, bool transparent, bool faint = false);
    // In the middle of the box, 10 pixels large, 14 for a tick, and 16 from Play on.
    void symbol(const Rect& box, Symbol symbol, Pixel color);

private:
    Pixel* line(int y) { return pixels_ + y * screenLine; }

    Pixel* pixels_;
    Rect clip_ = {0, 0, screenWidth, screenHeight};
};
