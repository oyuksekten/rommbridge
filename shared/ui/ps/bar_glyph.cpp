// The bar's button glyphs (ps/bar_glyph.hpp). Each shape is a set of inside tests in layout units around the glyph's centre (y down),
// sampled 16x16 per pixel. The symbols keep the sizes the widgets drew them at with whole-pixel fills: the cross's bars from -5 to 5
// on both diagonals, the circle's ring from 5 to 7, the square's outline from 4 to 6, the triangle 14 wide and 12 high. The triangle
// is now a uniform 2-unit outline like the circle and the square (the row fills made its sides about 3.6 and its base 1).
#include "ps/bar_glyph.hpp"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr int SAMPLES = 16; // per pixel side

    // The cross: two round-ended bars, as wide as the old 2x2 steps' union on average.
    constexpr double CROSS_ARM = 5.0, CROSS_HALF = 1.1;
    // The circle's ring and the square's outline: inner and outer half sizes.
    constexpr double RING_IN = 5.0, RING_OUT = 7.0;
    constexpr double SQUARE_IN = 4.0, SQUARE_OUT = 6.0;
    // The triangle: equilateral, base 14 at y = 6, with a 2-unit outline (the hole is the triangle shrunk about its centre).
    constexpr double TRI_HALF_BASE = 7.0, TRI_BASE_Y = 6.0, TRI_STROKE = 2.0;
    // The box: corner radius 6, rim 1 (the widgets' fill_round(r, 6) with fill_round(inset 1, 5) over it).
    constexpr double BOX_RADIUS = 6.0, BOX_RIM = 1.0;

    /// Inside a rounded box of half sizes hw x hh, corner radius r, centred on the origin.
    bool in_round_box(double x, double y, double hw, double hh, double r)
    {
        r = std::min({r, hw, hh});
        const double ax = std::abs(x), ay = std::abs(y);
        if (ax > hw || ay > hh) { return false; }
        const double dx = ax - (hw - r), dy = ay - (hh - r);
        return dx <= 0 || dy <= 0 || dx * dx + dy * dy <= r * r;
    }

    /// Distance squared from (x, y) to the segment (ax, ay) - (bx, by).
    double segment_d2(double x, double y, double ax, double ay, double bx, double by)
    {
        const double ux = bx - ax, uy = by - ay;
        const double t  = std::clamp(((x - ax) * ux + (y - ay) * uy) / (ux * ux + uy * uy), 0.0, 1.0);
        const double dx = x - (ax + t * ux), dy = y - (ay + t * uy);
        return dx * dx + dy * dy;
    }

    /// Inside the triangle with its apex up on the y axis, half base `half` at y = base: below the apex, above the base, and
    /// within both sides (tested on |x|, so it is exactly symmetric).
    bool in_triangle(double x, double y, double apexY, double half, double base)
    {
        if (y > base || y < apexY) { return false; }
        return std::abs(x) <= half * (y - apexY) / (base - apexY);
    }

    struct Triangle
    {
            double apexY, half, base;
    };

    Triangle outer_triangle() { return {TRI_BASE_Y - TRI_HALF_BASE * std::sqrt(3.0), TRI_HALF_BASE, TRI_BASE_Y}; }

    /// The outer triangle shrunk about its centre (its incentre) so every side moves in by the stroke.
    Triangle inner_triangle()
    {
        const Triangle o      = outer_triangle();
        const double inradius = TRI_HALF_BASE / std::sqrt(3.0);
        const double k        = (inradius - TRI_STROKE) / inradius;
        const double cy       = o.base - inradius;
        return {cy + k * (o.apexY - cy), k * o.half, cy + k * (o.base - cy)};
    }

    /// Whether a point of the symbol is on the mark (the symbol's ink).
    bool in_mark(ps::GlyphShape shape, double x, double y, const Triangle &outer, const Triangle &inner)
    {
        switch (shape)
        {
            case ps::GlyphShape::Cross:
            {
                constexpr double h2 = CROSS_HALF * CROSS_HALF;
                return segment_d2(x, y, -CROSS_ARM, -CROSS_ARM, CROSS_ARM, CROSS_ARM) <= h2 ||
                       segment_d2(x, y, CROSS_ARM, -CROSS_ARM, -CROSS_ARM, CROSS_ARM) <= h2;
            }
            case ps::GlyphShape::Circle:
            {
                const double d2 = x * x + y * y;
                return d2 >= RING_IN * RING_IN && d2 <= RING_OUT * RING_OUT;
            }
            case ps::GlyphShape::Square:
            {
                const double m = std::max(std::abs(x), std::abs(y));
                return m >= SQUARE_IN && m <= SQUARE_OUT;
            }
            case ps::GlyphShape::Triangle:
                return in_triangle(x, y, outer.apexY, outer.half, outer.base) && !in_triangle(x, y, inner.apexY, inner.half, inner.base);
            default: return false;
        }
    }

    uint8_t channel(uint32_t rgb, int shift) { return static_cast<uint8_t>(rgb >> shift); }

    /// a over b by t in 0..n, rounded.
    uint32_t mix(uint32_t a, uint32_t b, int t, int n)
    {
        uint32_t out = 0;
        for (int shift : {16, 8, 0})
        {
            const int v = (channel(a, shift) * t + channel(b, shift) * (n - t) + n / 2) / n;
            out |= static_cast<uint32_t>(v) << shift;
        }
        return out;
    }
} // namespace

ps::GlyphImage ps::draw_bar_glyph(GlyphShape shape, int width, int height, double scale, uint32_t body, uint32_t mark)
{
    GlyphImage img{};
    if (width < 1 || height < 1 || width > 1024 || height > 1024 || !(scale > 0)) { return img; }
    img.width  = width;
    img.height = height;
    img.argb.resize(static_cast<size_t>(width) * height);

    const double hw = width / scale / 2.0, hh = height / scale / 2.0; // half sizes in units
    const bool box = shape == GlyphShape::Box;
    const double outerR = box ? BOX_RADIUS : std::min(hw, hh); // a disc is a box rounded all the way
    const Triangle outer = outer_triangle(), inner = inner_triangle();

    // Samples inside the disc or box (covered) and, of those, on the symbol or the box's inside (inked): n x n of them at the
    // centres of an n x n grid on the pixel, or with `border` n + 1 x n + 1 on the grid's lines, the pixel's edges and corners
    // included. Relative to the centre in pixels first, so mirrored samples are exact negatives and a symmetric shape stays symmetric.
    const auto sample = [&](int px, int py, int n, bool border, int &covered, int &inked) {
        covered = inked = 0;
        const int count = border ? n + 1 : n;
        const double at = border ? 0.0 : 0.5;
        for (int sy = 0; sy < count; ++sy)
        {
            const double y = (py + (sy + at) / n - height / 2.0) / scale;
            for (int sx = 0; sx < count; ++sx)
            {
                const double x = (px + (sx + at) / n - width / 2.0) / scale;
                if (!in_round_box(x, y, hw, hh, outerR)) { continue; }
                ++covered;
                const bool in = box ? in_round_box(x, y, hw - BOX_RIM, hh - BOX_RIM, BOX_RADIUS - BOX_RIM) : in_mark(shape, x, y, outer, inner);
                if (in) { ++inked; }
            }
        }
    };

    constexpr int COARSE = 4, N = SAMPLES * SAMPLES;
    for (int py = 0; py < height; ++py)
    {
        for (int px = 0; px < width; ++px)
        {
            // Most pixels are wholly inside or outside every edge: a 5x5 look over the pixel, its edges and corners included, that
            // finds them all alike is taken as the answer, and only the rest are sampled 16x16 (about 6x faster for a whole bar). An
            // edge entering the pixel must cross its border, so only one crossing it within a quarter of a pixel can be missed.
            int covered = 0, inked = 0;
            sample(px, py, COARSE, true, covered, inked);
            constexpr int C = (COARSE + 1) * (COARSE + 1);
            if ((covered == 0 || covered == C) && (inked == 0 || inked == covered))
            {
                covered = covered ? N : 0;
                inked   = inked ? N : 0;
            }
            else { sample(px, py, SAMPLES, false, covered, inked); }
            const uint32_t a   = static_cast<uint32_t>((covered * 255 + N / 2) / N);
            const uint32_t rgb = covered ? mix(mark, body, inked, covered) : 0;
            img.argb[static_cast<size_t>(py) * width + px] = (a << 24) | rgb;
        }
    }
    return img;
}
