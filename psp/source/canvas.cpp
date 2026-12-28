#include "canvas.hpp"

#include <array>
#include <cmath>
#include <cstddef>

namespace {

constexpr int largestRadius = 10;

uint8_t part_of(float coverage) { return static_cast<uint8_t>(std::clamp(coverage, 0.0f, 1.0f) * 255 + 0.5f); }

// How much of each pixel in the top left corner is inside, for each radius.
const uint8_t* corner(int radius) {
    static const auto all = [] {
        std::array<std::array<uint8_t, largestRadius * largestRadius>, largestRadius + 1> corners{};
        for (int r = 1; r <= largestRadius; ++r)
            for (int y = 0; y < r; ++y)
                for (int x = 0; x < r; ++x) {
                    const float dx = static_cast<float>(r - x) - 0.5f, dy = static_cast<float>(r - y) - 0.5f;
                    corners[static_cast<size_t>(r)][static_cast<size_t>(y * r + x)] =
                        part_of(static_cast<float>(r) + 0.5f - std::sqrt(dx * dx + dy * dy));
                }
        return corners;
    }();
    return all[static_cast<size_t>(radius)].data();
}

struct Point {
    float x, y;
};
// How far it is from the line between two points.
float away(Point at, Point a, Point b) {
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float along = std::clamp(((at.x - a.x) * dx + (at.y - a.y) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
    const float x = at.x - a.x - along * dx, y = at.y - a.y - along * dy;
    return std::sqrt(x * x + y * y);
}
// The same for a line through all points.
template <size_t count>
float away(Point at, const std::array<Point, count>& points) {
    float least = 1000;
    for (size_t i = 0; i + 1 < count; ++i) least = std::min(least, away(at, points[i], points[i + 1]));
    return least;
}

// How far it is inside a star with five points around 0, whose first one is up. All ten parts of its edge are alike, so the place is
// turned over until it is beside the first one: that is much quicker than to look at each part.
float star(Point at) {
    constexpr float outer = 7.6f, inner = 3.5f, sine = 0.587785f, cosine = 0.809017f;  // of a tenth of the circle
    at.x = std::fabs(at.x);
    for (int i = 0; i < 2; ++i) {
        const float beyond = at.x * cosine - at.y * sine;
        if (beyond > 0) at = {at.x - 2 * beyond * cosine, at.y + 2 * beyond * sine};
        at.x = std::fabs(at.x);
    }
    // The line from the point at the top to the next corner between two points.
    constexpr float x = inner * sine, y = inner * cosine - outer;
    return (x * (outer - at.y) + y * at.x) / std::hypot(x, y);
}

// at: from the top left of a symbol of 10 x 10, 14 x 14 for the tick, and 16 x 16 from Play on.
float coverage(Symbol symbol, Point at) {
    constexpr float half = 0.75f, thick = 0.85f, thin = 0.6f;  // of a line's width
    switch (symbol) {
        case Symbol::Star: return star({at.x - 8, 8.6f - at.y}) + 0.5f;
        case Symbol::Cross: return half + 0.5f - std::min(away(at, {2, 2}, {8, 8}), away(at, {8, 2}, {2, 8}));
        case Symbol::Circle: return half + 0.5f - std::fabs(std::hypot(at.x - 5, at.y - 5) - 3.4f);
        case Symbol::Square: return half + 0.5f - away(at, std::array<Point, 5>{{{1.8f, 1.8f}, {8.2f, 1.8f}, {8.2f, 8.2f}, {1.8f, 8.2f}, {1.8f, 1.8f}}});
        case Symbol::Triangle: return half + 0.5f - away(at, std::array<Point, 4>{{{5, 1.4f}, {9, 8.4f}, {1, 8.4f}, {5, 1.4f}}});
        case Symbol::Tick: return 0.95f + 0.5f - away(at, std::array<Point, 3>{{{3.4f, 7.3f}, {6, 9.8f}, {10.6f, 4.4f}}});
        case Symbol::Arrows: {
            // Two filled ones that point away from the middle, each 5 wide and 8 high.
            const float x = std::fabs(at.x - 5) - 1.2f, y = std::fabs(at.y - 5);
            return std::min(x + 0.5f, (5 - x) * 0.62f - y * 0.78f + 0.5f);
        }
        case Symbol::Play: return std::min(at.x - 3, (15 - at.x) * 0.504f - std::fabs(at.y - 8) * 0.864f) + 0.5f;
        case Symbol::Download: {
            const float arrow = std::min(away(at, {8, 1}, {8, 11}), away(at, std::array<Point, 3>{{{4, 7}, {8, 11}, {12, 7}}}));
            return thick + 0.5f - std::min(arrow, away(at, std::array<Point, 4>{{{1.5f, 11}, {1.5f, 15}, {14.5f, 15}, {14.5f, 11}}}));
        }
        case Symbol::Delete: {
            const float can = std::min({away(at, {1.5f, 3.2f}, {14.5f, 3.2f}), away(at, {6, 1.2f}, {10, 1.2f}),
                                        away(at, std::array<Point, 4>{{{3, 3.2f}, {4, 15}, {12, 15}, {13, 3.2f}}})});
            const float ribs = std::min(away(at, {6.5f, 6}, {6.5f, 12}), away(at, {9.5f, 6}, {9.5f, 12}));
            return std::max(thick - can, thin - ribs) + 0.5f;
        }
        case Symbol::List: {
            float line = 1000;
            for (const float y : {3.5f, 8.5f, 13.5f}) line = std::min({line, away(at, {5.5f, y}, {14.5f, y}), away(at, {1.5f, y}, {1.7f, y})});
            return thick + 0.5f - line;
        }
        case Symbol::Stack: {
            // A card, and the upper edges of two behind it.
            const float card = away(at, std::array<Point, 5>{{{1.5f, 7.2f}, {14.5f, 7.2f}, {14.5f, 14.8f}, {1.5f, 14.8f}, {1.5f, 7.2f}}});
            return thick + 0.5f - std::min({card, away(at, {3, 4.2f}, {13, 4.2f}), away(at, {4.5f, 1.2f}, {11.5f, 1.2f})});
        }
        case Symbol::Info: {
            const float ring = std::fabs(std::hypot(at.x - 8, at.y - 8) - 6.7f);
            return thick + 0.5f - std::min({ring, away(at, {8, 7.4f}, {8, 11.4f}), away(at, {8, 4.7f}, {8, 4.8f})});
        }
    }
    return 0;
}

}  // namespace

void Canvas::fill(const Rect& box, Pixel color) {
    const Rect area = both(box, clip_);
    if (area.empty()) return;
    for (int y = area.y; y < area.bottom(); ++y) std::fill_n(line(y) + area.x, area.w, color);
}

void Canvas::round(const Rect& box, int radius, Pixel color) {
    radius = std::min({radius, box.w / 2, box.h / 2, largestRadius});
    if (radius <= 0) return fill(box, color);
    fill({box.x, box.y + radius, box.w, box.h - 2 * radius}, color);
    fill({box.x + radius, box.y, box.w - 2 * radius, radius}, color);
    fill({box.x + radius, box.bottom() - radius, box.w - 2 * radius, radius}, color);
    const uint8_t* parts = corner(radius);
    const auto put = [&](int x, int y, uint8_t part) {
        if (x < clip_.x || y < clip_.y || x >= clip_.right() || y >= clip_.bottom()) return;
        Pixel& pixel = line(y)[x];
        pixel = mix(pixel, color, part);
    };
    for (int y = 0; y < radius; ++y)
        for (int x = 0; x < radius; ++x) {
            const uint8_t part = parts[y * radius + x];
            for (const int py : {box.y + y, box.bottom() - 1 - y})
                for (const int px : {box.x + x, box.right() - 1 - x}) put(px, py, part);
        }
}

void Canvas::dim(const Rect& box, Pixel color, uint32_t part) {
    const Rect area = both(box, clip_);
    for (int y = area.y; y < area.bottom(); ++y)
        for (int x = area.x; x < area.right(); ++x) line(y)[x] = mix(line(y)[x], color, part);
}

void Canvas::mask(int x, int y, int w, int h, const uint8_t* coverage, Pixel color) {
    const Rect area = both({x, y, w, h}, clip_);
    for (int row = area.y; row < area.bottom(); ++row) {
        const uint8_t* parts = coverage + (row - y) * w - x;
        Pixel* pixels = line(row);
        for (int at = area.x; at < area.right(); ++at) {
            if (parts[at] == 0) continue;
            pixels[at] = parts[at] == 255 ? color : mix(pixels[at], color, parts[at]);
        }
    }
}

void Canvas::picture(int x, int y, int w, int h, const Pixel* source, bool transparent, bool faint) {
    const Rect area = both({x, y, w, h}, clip_);
    if (area.empty()) return;
    for (int row = area.y; row < area.bottom(); ++row) {
        const Pixel* from = source + (row - y) * w - x;
        Pixel* pixels = line(row);
        if (!transparent) {
            std::copy(from + area.x, from + area.right(), pixels + area.x);
            continue;
        }
        for (int at = area.x; at < area.right(); ++at) {
            const uint32_t part = from[at] >> 24;
            pixels[at] = mix(pixels[at], from[at], faint ? part * 2 / 5 : part);
        }
    }
}

void Canvas::symbol(const Rect& box, Symbol symbol, Pixel color) {
    const int side = symbol >= Symbol::Play ? 16 : symbol == Symbol::Tick ? 14 : 10, wide = symbol == Symbol::Arrows ? 14 : side;
    uint8_t parts[16 * 16];
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < wide; ++x)
            parts[y * wide + x] = part_of(::coverage(symbol, {static_cast<float>(x - (wide - side) / 2) + 0.5f, static_cast<float>(y) + 0.5f}));
    mask(box.x + (box.w - wide) / 2, box.y + (box.h - side) / 2, wide, side, parts, color);
}
