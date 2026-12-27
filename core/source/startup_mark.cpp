#include "rb/startup_mark.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace {

constexpr float middle = 14.0f;  // of the mark, which has 28 units on each side

// From shared/logo.svg. Of the curves, the left half is drawn.
constexpr float bridgeCurve[4][2] = {{6.5f, 10.5f}, {8.5f, 4.5f}, {19.5f, 4.5f}, {21.5f, 10.5f}};
constexpr float trayCurve[4][2] = {{6.8f, 18.3f}, {8.6f, 24.5f}, {19.4f, 24.5f}, {21.2f, 18.3f}};
constexpr float dotX = 6.5f, dotY = 10.5f, dotRadius = 1.9f;
constexpr float bridgeY = 6.0f;                                          // its middle, where the arrow comes from
constexpr float arrowTop = 10.3f, arrowEnd = 17.5f, arrowPoint = 17.6f;  // the line, and the head
constexpr float headSide = 3.1f;                                         // to the left and up
constexpr float lineHalf = 1.0f, frameHalf = 0.8f;                       // half the width of the strokes
constexpr float frameSide = 13.0f, frameCorner = 7.0f;                   // half the side
constexpr float glowDeviation = 1.2f, glowStrength = 0.5f;

#ifdef RB_PSP
constexpr uint32_t screen_colour(uint32_t colour) { return (colour & 255) << 16 | (colour & 0xFF00) | colour >> 16; }
#else
constexpr uint32_t screen_colour(uint32_t colour) { return colour; }
#endif
constexpr uint32_t groundColour = screen_colour(0x11151B), markColour = screen_colour(0x7FE3D4), lightColour = screen_colour(0xE6FFFA);
constexpr float lightGlow = 2.0f, lightGlowStrength = 0.45f;  // around the bridge's stroke

// When each part is drawn, in seconds.
struct Span {
    double from, to;
};
constexpr Span frameIn = {0, 0.3}, dotsIn = {0, 0.3}, bridgeIn = {0.2, 0.7}, arrowIn = {0.55, 0.95}, trayIn = {0.8, startup::drawn};

constexpr int glowUnit = 2;      // cells for each unit
constexpr int glowReach = 7;     // cells to each side
constexpr int corners = 33;      // of half a curve
constexpr int levels = 1013;     // of the colours between the ground's and the mark's

float share(double seconds, Span span) {
    return static_cast<float>(std::clamp((seconds - span.from) / (span.to - span.from), 0.0, 1.0));
}
float slow_end(float x) { return 1 - (1 - x) * (1 - x) * (1 - x); }
float slow_ends(float x) { return x < 0.5f ? 4 * x * x * x : 1 - 4 * (1 - x) * (1 - x) * (1 - x); }
// Goes a little too far first.
float spring(float x) {
    if (x <= 0) return 0;
    const float over = 1.70158f, left = x - 1;
    return 1 + (over + 1) * left * left * left + over * left * left;
}
// How much of a pixel is inside a shape that reaches `radius` from its middle line. Both in pixels.
float coverage_at(float radius, float distance) { return std::clamp(radius - distance + 0.5f, 0.0f, 1.0f); }

float square(float x) { return x * x; }
float length(float x, float y) { return std::sqrt(square(x) + square(y)); }  // the PS3's library has no hypot
// From a point to a line between two others. along: the nearest place on it, 0 to 1.
float distance_squared(float x, float y, float x0, float y0, float x1, float y1, float& along) {
    const float dx = x1 - x0, dy = y1 - y0, whole = dx * dx + dy * dy;
    along = whole > 0 ? std::clamp(((x - x0) * dx + (y - y0) * dy) / whole, 0.0f, 1.0f) : 0.0f;
    return square(x - x0 - along * dx) + square(y - y0 - along * dy);
}

int channel(uint32_t colour, int shift) { return static_cast<int>(colour >> shift & 255); }
uint32_t blend(uint32_t under, uint32_t over, float share) {
    uint32_t result = 0xFF000000;
    for (const int shift : {16, 8, 0}) {
        const int from = channel(under, shift);
        result |= static_cast<uint32_t>(static_cast<float>(from) + static_cast<float>(channel(over, shift) - from) * share + 0.5f) << shift;
    }
    return result;
}
// By how little of the ground is left, 0 to levels - 1.
std::array<uint32_t, levels> make_colours() {
    std::array<uint32_t, levels> colours;
    for (size_t i = 0; i < colours.size(); ++i)
        colours[i] = blend(markColour, groundColour, std::min(static_cast<float>(i) * 16384.0f / (255.0f * 255.0f * 255.0f), 1.0f));
    return colours;
}

}  // namespace

namespace startup {

int mark_unit(int screenHeight) {
    // SaveBridge's mark has 256 of the Vita's 544 lines.
    return screenHeight > 0 ? static_cast<int>(screenHeight * 256.0 / 544 / 28 / 2 + 0.5) * 2 : 0;
}

bool light_at(double seconds, std::optional<double> ready) { return seconds >= drawn && (!ready || *ready > drawn); }

double light_middle(double seconds) {
    const double passes = std::max(seconds - drawn, 0.0) / lightPeriod, whole = std::floor(passes);
    double place = passes - whole;
    if (std::fmod(whole, 2.0) != 0) place = 1 - place;
    return place * (1 + lightLength) - lightLength / 2;
}

Mark::Mark(int unit) {
    if (unit < 2 || unit > 64 || unit % 2 != 0) return;
    unit_ = unit;
    const int size = unit * 28;
    half_ = size / 2;
    const float scale = static_cast<float>(unit);

    frame_.resize(static_cast<size_t>(size) * static_cast<size_t>(half_));
    mask_.resize(frame_.size());
    size_t at = 0;
    for (int row = 0; row < size; ++row) {
        const float y = std::abs((static_cast<float>(row) + 0.5f) / scale - middle) - (frameSide - frameCorner);
        for (int column = 0; column < half_; ++column) {
            const float x = middle - (static_cast<float>(column) + 0.5f) / scale - (frameSide - frameCorner);
            const float outside = std::sqrt(square(std::max(x, 0.0f)) + square(std::max(y, 0.0f)));
            const float distance = std::abs(outside + std::min(std::max(x, y), 0.0f) - frameCorner);
            frame_[at++] = static_cast<uint8_t>(coverage_at(frameHalf * scale, distance * scale) * 255 + 0.5f);
        }
    }

    bridge_ = line_of(bridgeCurve, false);
    tray_ = line_of(trayCurve, true);

    // The light reaches further than the bridge's stroke, but not over the dot.
    for (const Point& point : bridge_.points) {
        const float past = std::clamp((point.distance / scale - lineHalf) / lightGlow, 0.0f, 1.0f);
        const float around = lightGlowStrength * (1 - past * past * (3 - 2 * past));
        const float dot = coverage_at(dotRadius * scale, length(point.x - dotX * scale, point.y - dotY * scale));
        const float strength = std::max(coverage_at(lineHalf * scale, point.distance), around) * (1 - dot);
        if (strength > 0) lit_.push_back({static_cast<uint16_t>(point.x), static_cast<uint16_t>(point.y), strength, point.along});
    }
    // Drawing goes on only where the stroke is.
    for (Line* line : {&bridge_, &tray_})
        std::erase_if(line->points, [&](const Point& point) { return coverage_at(lineHalf * scale, point.distance) <= 0; });

    const size_t cells = 28 * glowUnit;
    cells_.resize(cells * cells / 2);
    across_.resize(cells_.size());
    blurred_.resize(cells_.size());
    glow_.resize(cells / 2 + 2);
    for (int column = 0; column < half_; ++column) {
        const int side = unit / glowUnit, place = 2 * column + 1 + side;  // from the middle of the cell before the first, in half pixels
        between_.push_back({static_cast<uint8_t>(place / (2 * side)), static_cast<int16_t>(place % (2 * side) * 128 / side)});
    }
    // Averaging over a cell and going straight from one cell to the next blur a little themselves.
    const float variance = square(glowDeviation * glowUnit) - 0.25f;
    float sum = 0;
    for (int i = 0; i <= glowReach; ++i) {
        weights_.push_back(std::exp(-static_cast<float>(i * i) / (2 * variance)));
        sum += i == 0 ? weights_.back() : 2 * weights_.back();
    }
    for (float& weight : weights_) weight /= sum;
    size_ = size;  // from here on it can be drawn
}

// The left half of a curve and the pixels near it.
Mark::Line Mark::line_of(const float (&curve)[4][2], bool fromMiddle) const {
    const float scale = static_cast<float>(unit_);
    Line line;
    for (int i = 0; i < corners; ++i) {
        const float u = static_cast<float>(fromMiddle ? corners - 1 - i : i) / (2 * (corners - 1)), v = 1 - u;
        const float parts[4] = {v * v * v, 3 * v * v * u, 3 * v * u * u, u * u * u};
        float x = 0, y = 0;
        for (int k = 0; k < 4; ++k) {
            x += parts[k] * curve[k][0] * scale;
            y += parts[k] * curve[k][1] * scale;
        }
        line.along.push_back(i == 0 ? 0 : line.along.back() + length(x - line.x.back(), y - line.y.back()));
        line.x.push_back(x);
        line.y.push_back(y);
    }
    for (float& along : line.along) along /= line.along.back();

    const float reach = (lineHalf + lightGlow) * scale;
    const auto [low, high] = std::ranges::minmax(line.y);
    const int left = std::max(static_cast<int>(std::ranges::min(line.x) - reach), 0);
    const int top = std::max(static_cast<int>(low - reach), 0), bottom = std::min(static_cast<int>(high + reach) + 1, unit_ * 28);
    for (int row = top; row < bottom; ++row) {
        for (int column = left; column < half_; ++column) {
            const float x = static_cast<float>(column) + 0.5f, y = static_cast<float>(row) + 0.5f;
            float nearest = square(reach), place = -1;
            for (size_t i = 0; i + 1 < line.x.size(); ++i) {
                float along = 0;
                const float distance = distance_squared(x, y, line.x[i], line.y[i], line.x[i + 1], line.y[i + 1], along);
                if (distance >= nearest) continue;
                nearest = distance;
                place = line.along[i] + along * (line.along[i + 1] - line.along[i]);
            }
            if (place >= 0) line.points.push_back({static_cast<uint32_t>(row * half_ + column), std::sqrt(nearest), place, x, y});
        }
    }
    return line;
}

void Mark::cover(uint32_t at, float coverage) {
    if (coverage <= 0) return;
    uint8_t& pixel = mask_[at];
    const int before = pixel;
    pixel = static_cast<uint8_t>(before + static_cast<int>(static_cast<float>(255 - before) * coverage + 0.5f));
}

// The part of the line that is there already, with a round end.
void Mark::draw_line(const Line& line, float done, float halfWidth) {
    if (done <= 0) return;
    size_t next = 1;
    while (next + 1 < line.along.size() && line.along[next] < done) ++next;
    const float part = (done - line.along[next - 1]) / (line.along[next] - line.along[next - 1]);
    const float endX = line.x[next - 1] + part * (line.x[next] - line.x[next - 1]);
    const float endY = line.y[next - 1] + part * (line.y[next] - line.y[next - 1]);
    const float radius = halfWidth * static_cast<float>(unit_), far = square(radius + 0.5f);
    for (const Point& point : line.points) {
        float distance = point.distance;
        if (point.along > done) {
            distance = square(point.x - endX) + square(point.y - endY);
            if (distance >= far) continue;
            distance = std::sqrt(distance);
        }
        cover(point.at, coverage_at(radius, distance));
    }
}

void Mark::draw_dot(float radius) {
    if (radius <= 0) return;
    const float scale = static_cast<float>(unit_), x = dotX * scale, y = dotY * scale, reach = radius * scale + 1;
    for (int row = static_cast<int>(y - reach); row <= static_cast<int>(y + reach); ++row) {
        for (int column = static_cast<int>(x - reach); column <= static_cast<int>(x + reach); ++column) {
            const float distance = std::sqrt(square(static_cast<float>(column) + 0.5f - x) + square(static_cast<float>(row) + 0.5f - y));
            cover(static_cast<uint32_t>(row * half_ + column), coverage_at(radius * scale, distance));
        }
    }
}

// It leaves the bridge's middle as a drop, and the head opens on the way down.
void Mark::draw_arrow(float done) {
    if (done <= 0) return;
    const float scale = static_cast<float>(unit_), radius = lineHalf * scale, far = square(radius + 0.5f), x = middle * scale;
    const float top = (bridgeY + (arrowTop - bridgeY) * done) * scale, end = (bridgeY + (arrowEnd - bridgeY) * done) * scale;
    const float point = (bridgeY + (arrowPoint - bridgeY) * done) * scale, side = headSide * done * done * scale;
    const int firstRow = static_cast<int>(std::min(top, point - side) - radius) - 1, lastRow = static_cast<int>(point + radius) + 1;
    for (int row = firstRow; row <= lastRow; ++row) {
        for (int column = static_cast<int>(x - side - radius) - 1; column < half_; ++column) {
            const float px = static_cast<float>(column) + 0.5f, py = static_cast<float>(row) + 0.5f;
            float along = 0;
            const float line = square(px - x) + square(py - std::clamp(py, top, end));
            const float distance = std::min(line, distance_squared(px, py, x, point, x - side, point - side, along));
            if (distance < far) cover(static_cast<uint32_t>(row * half_ + column), coverage_at(radius, std::sqrt(distance)));
        }
    }
}

// What is drawn so far, blurred.
void Mark::make_glow() {
    constexpr int rows = 28 * glowUnit, columns = rows / 2;
    const int side = unit_ / glowUnit;
    const float whole = static_cast<float>(side * side);
    for (int row = 0; row < rows; ++row) {
        std::array<int, columns> sums = {};
        const uint8_t* pixel = mask_.data() + row * side * half_;
        for (int line = 0; line < side; ++line) {
            for (int& sum : sums)
                for (int i = 0; i < side; ++i) sum += *pixel++;
        }
        for (int column = 0; column < columns; ++column)
            cells_[static_cast<size_t>(row * columns + column)] = static_cast<float>(sums[static_cast<size_t>(column)]) / whole;
    }
    for (int row = 0; row < rows; ++row) {
        // The right half, as far as it is needed, and nothing left of the mark.
        std::array<float, columns + 2 * glowReach> line = {};
        const float* cells = cells_.data() + row * columns;
        std::copy_n(cells, columns, line.begin() + glowReach);
        for (int i = 0; i < glowReach; ++i) line[static_cast<size_t>(glowReach + columns + i)] = cells[columns - 1 - i];
        for (int column = 0; column < columns; ++column) {
            const float* from = line.data() + glowReach + column;
            float sum = from[0] * weights_[0];
            for (int i = 1; i <= glowReach; ++i) sum += (from[-i] + from[i]) * weights_[static_cast<size_t>(i)];
            across_[static_cast<size_t>(row * columns + column)] = sum;
        }
    }
    std::ranges::fill(blurred_, 0.0f);
    for (int row = 0; row < rows; ++row) {
        float* to = blurred_.data() + row * columns;
        for (int other = std::max(row - glowReach, 0); other <= std::min(row + glowReach, rows - 1); ++other) {
            const float weight = weights_[static_cast<size_t>(std::abs(other - row))] * glowStrength * 256;
            const float* from = across_.data() + other * columns;
            for (int column = 0; column < columns; ++column) to[column] += from[column] * weight;
        }
    }
}

void Mark::draw(double seconds, bool light, uint32_t* pixels, size_t rowPixels) {
    static const std::array<uint32_t, levels> colours = make_colours();
    if (size_ == 0 || !pixels || rowPixels < static_cast<size_t>(size_)) return;
    if (!std::isfinite(seconds)) {
        seconds = drawn;
        light = false;
    }

    std::ranges::fill(mask_, uint8_t{0});
    draw_line(bridge_, slow_ends(share(seconds, bridgeIn)), lineHalf);
    draw_dot(dotRadius * spring(share(seconds, dotsIn)));
    draw_arrow(slow_ends(share(seconds, arrowIn)));
    // It begins as a point, and not at once with its whole width.
    const float tray = slow_ends(share(seconds, trayIn));
    draw_line(tray_, tray, lineHalf * std::min(tray * 8, 1.0f));
    make_glow();

    // What is left of the ground at the square's stroke.
    std::array<uint32_t, 256> left;
    const float frame = slow_end(share(seconds, frameIn));
    for (size_t i = 0; i < left.size(); ++i) left[i] = static_cast<uint32_t>(255 - static_cast<int>(static_cast<float>(i) * frame + 0.5f));

    constexpr int rows = 28 * glowUnit, columns = rows / 2;
    const int side = unit_ / glowUnit;
    const uint8_t *stroke = frame_.data(), *mask = mask_.data();
    for (int row = 0; row < size_; ++row) {
        // The glow of this row at the middle of each cell, between those of the cells above and below. One more on each side.
        const int half = 2 * row + 1 - side;  // from the first cell's middle, in half pixels
        const int above = half < 0 ? -1 : half / (2 * side);
        const float part = static_cast<float>(half - above * 2 * side) / static_cast<float>(2 * side);
        const float* first = blurred_.data() + std::max(above, 0) * columns;
        const float* second = blurred_.data() + std::min(above + 1, rows - 1) * columns;
        for (int column = 0; column < columns; ++column)
            glow_[static_cast<size_t>(column) + 1] = static_cast<int32_t>(first[column] + (second[column] - first[column]) * part);
        glow_[0] = glow_[1];
        glow_[columns + 1] = glow_[columns];

        uint32_t *to = pixels + static_cast<size_t>(row) * rowPixels, *mirrored = to + size_ - 1;
        for (size_t column = 0; column < between_.size(); ++column) {
            const auto [cell, share] = between_[column];
            const int32_t glow = glow_[cell] + ((glow_[cell + 1u] - glow_[cell]) * share >> 8);
            const uint32_t ground = (left[*stroke++] * static_cast<uint32_t>(65280 - glow) >> 8) * (255u - *mask++);
            const uint32_t colour = colours[(ground + 8192) >> 14];
            *to++ = colour;
            *mirrored-- = colour;
        }
    }

    if (!light) return;
    const float place = static_cast<float>(light_middle(seconds)), reach = static_cast<float>(lightLength) / 2;
    for (const Lit& lit : lit_) {
        for (const bool right : {false, true}) {
            const float away = std::abs((right ? 1 - lit.along / 2 : lit.along / 2) - place);
            if (away >= reach) continue;
            const float wave = std::cos(1.5707963f * away / reach);
            uint32_t& pixel = pixels[static_cast<size_t>(lit.y) * rowPixels + static_cast<size_t>(right ? size_ - 1 - lit.x : lit.x)];
            pixel = blend(pixel, lightColour, wave * wave * lit.strength);
        }
    }
}

}  // namespace startup
