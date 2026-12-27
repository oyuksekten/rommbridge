#include "check.hpp"
#include "covers.hpp"
#include "rb/startup_mark.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>

namespace {

constexpr uint32_t ground = 0xFF11151B, colour = 0xFF7FE3D4;

struct Drawing {
    int size = 0;
    std::vector<uint32_t> pixels;
    // Of the mark's 28 x 28.
    uint32_t at(double x, double y) const {
        return pixels.at(static_cast<size_t>(y * size / 28) * static_cast<size_t>(size) + static_cast<size_t>(x * size / 28));
    }
    int green(double x, double y) const { return static_cast<int>(at(x, y) >> 8 & 255); }
};
Drawing draw(double seconds, bool light = false, int unit = 12) {
    startup::Mark mark(unit);
    Drawing drawing{mark.size(), std::vector<uint32_t>(static_cast<size_t>(mark.size() * mark.size()))};
    mark.draw(seconds, light, drawing.pixels.data(), static_cast<size_t>(mark.size()));
    return drawing;
}
bool drawn_there(const Drawing& drawing, double x, double y) { return drawing.at(x, y) == colour; }
bool dark_there(const Drawing& drawing, double x, double y) { return drawing.green(x, y) < 0x15 + 100; }  // at most the glow

}  // namespace

TEST(the_mark_is_half_as_high_as_the_screen) {
    CHECK(startup::mark_unit(720) == 12);
    for (const int height : {480, 576, 720, 1080}) {
        const int unit = startup::mark_unit(height);
        CHECK(unit % 2 == 0 && std::abs(unit * 28 - height * 0.47) <= 28);
        CHECK(startup::Mark(unit).size() == unit * 28);
    }
    CHECK(startup::mark_unit(0) == 0 && startup::mark_unit(-5) == 0);
}

// The package's icon was made from shared/logo.svg.
TEST(at_its_end_it_is_the_logo) {
    std::ifstream stream("ps3/pkgfiles/ICON0.PNG", std::ios::binary);
    const std::string file{std::istreambuf_iterator<char>(stream), {}};
    const Picture icon = decode_cover(file, 320, 176);
    CHECK(icon.width == 320 && icon.height == 176);
    if (!icon) return;
    const Drawing mark = draw(startup::drawn);
    if (mark.size == 0) return CHECK(false);
    constexpr double left = 91.01449275362319, top = 19.014492753623188, scale = 4.927536231884058;
    int worst = 0;
    double sum = 0;
    size_t count = 0;
    for (int y = 21; y < 155; ++y) {
        for (int x = 93; x < 227; ++x) {
            // The mark's pixels in this one of the icon.
            constexpr int parts = 8;
            int channels[3] = {};
            for (int i = 0; i < parts * parts; ++i) {
                const uint32_t pixel = mark.at((x + (i % parts + 0.5) / parts - left) / scale, (y + (i / parts + 0.5) / parts - top) / scale);
                for (int c = 0; c < 3; ++c) channels[c] += static_cast<int>(pixel >> (8 * c) & 255);
            }
            for (int c = 0; c < 3; ++c) {
                const int off = std::abs(channels[c] / (parts * parts) - static_cast<int>(icon.pixels[static_cast<size_t>(y * 320 + x)] >> (8 * c) & 255));
                worst = std::max(worst, off);
                sum += off;
                ++count;
            }
        }
    }
    std::printf("  off by at most %d, on average %.2f\n", worst, sum / static_cast<double>(count));
    // Edges are made in another way there: that is all that may differ.
    CHECK(worst <= 60);
    CHECK(sum / static_cast<double>(count) < 1.5);
}

TEST(it_begins_with_the_ground_alone) {
    const Drawing first = draw(0);
    CHECK(!first.pixels.empty() && std::ranges::all_of(first.pixels, [](uint32_t pixel) { return pixel == ground; }));
    CHECK(first.pixels == draw(-3).pixels);
}

TEST(the_parts_come_one_after_the_other) {
    const Drawing dots = draw(0.3), arrow = draw(0.75), whole = draw(1.2);
    // The square and the dots, and the bridge has only begun
    CHECK(drawn_there(dots, 14, 1) && drawn_there(dots, 6.5, 10.5) && drawn_there(dots, 21.5, 10.5));
    CHECK(dark_there(dots, 14, 6) && dark_there(dots, 14, 14) && dark_there(dots, 14, 23));
    // The bridge has met in the middle, and the arrow is on its way
    CHECK(drawn_there(arrow, 14, 6) && dark_there(arrow, 14, 17) && dark_there(arrow, 14, 23));
    // Before the end the arrow is down, and the tray not yet at its ends
    const Drawing tray = draw(1.0);
    CHECK(drawn_there(tray, 14, 17) && drawn_there(tray, 14, 22.9) && dark_there(tray, 7, 19.2));
    CHECK(drawn_there(whole, 14, 14) && drawn_there(whole, 7, 19) && drawn_there(whole, 21, 19));
    CHECK(dark_there(whole, 14, 8.2));  // between the bridge and the arrow
}

TEST(nothing_jumps) {
    for (const bool light : {false, true}) {
        const double from = light ? 1.2 : 0, step = 1.0 / 60;
        Drawing before = draw(from, light);
        double most = 0;
        for (double t = from + step; t < from + 2.6; t += step) {
            const Drawing now = draw(t, light);
            double sum = 0;
            for (size_t i = 0; i < now.pixels.size(); ++i)
                sum += std::abs(static_cast<int>(now.pixels[i] >> 8 & 255) - static_cast<int>(before.pixels[i] >> 8 & 255));
            most = std::max(most, sum / static_cast<double>(now.pixels.size()));
            before = now;
        }
        std::printf("  the largest change of the whole square in one picture: %.2f of 255\n", most);
        CHECK(most > 0 && most < 8.0);
    }
}

TEST(both_sides_are_the_same_without_the_light) {
    for (const double t : {0.1, 0.35, 0.6, 0.8, 1.0, 1.2}) {
        const Drawing drawing = draw(t);
        const auto side = static_cast<ptrdiff_t>(drawing.size);
        bool same = side > 0;
        for (ptrdiff_t y = 0; y < side; ++y) {
            const auto row = drawing.pixels.begin() + y * side;
            same &= std::equal(row, row + side / 2, std::make_reverse_iterator(row + side));
        }
        CHECK(same);
    }
}

TEST(the_mark_stays_as_it_is_after_the_draw) {
    CHECK(draw(1.2).size > 0 && draw(1.2).pixels == draw(7).pixels);
    CHECK(draw(1.2).pixels == draw(std::numeric_limits<double>::quiet_NaN(), true).pixels);
}

TEST(a_light_only_when_the_app_is_late) {
    CHECK(!startup::light_at(1.1, {}) && startup::light_at(1.2, {}));
    CHECK(!startup::light_at(1.3, 0.4) && !startup::light_at(1.2, 1.2));
    CHECK(startup::light_at(2.0, 1.9));  // it goes on until the mark goes
}

TEST(the_light_goes_along_the_bridge_and_back) {
    CHECK(startup::light_middle(1.2) < 0 && std::abs(startup::light_middle(1.8) - 0.5) < 1e-9 && startup::light_middle(2.3999) > 1);
    CHECK(startup::light_middle(2.4001) > 1 && std::abs(startup::light_middle(3.0) - 0.5) < 1e-9 && startup::light_middle(3.5999) < 0);

    const Drawing whole = draw(1.2), middle = draw(1.8, true), left = draw(1.5, true), right = draw(2.1, true), outside = draw(1.2, true);
    CHECK(whole.size > 0 && outside.pixels == whole.pixels);
    const auto light = [](uint32_t pixel) { return (pixel >> 16 & 255) > 0xC0; };
    CHECK(light(middle.at(14, 6)) && !light(left.at(14, 6)) && !light(right.at(14, 6)));
    // Only near the bridge, and never on a dot
    bool below = true;
    const auto rest = static_cast<ptrdiff_t>(14 * 12 * 336);
    if (whole.size == 336) below = std::equal(whole.pixels.begin() + rest, whole.pixels.end(), middle.pixels.begin() + rest);
    CHECK(below);
    for (double t = 1.2; t < 3.6; t += 0.05) CHECK(draw(t, true).at(6.5, 10.5) == colour && draw(t, true).at(21.5, 10.5) == colour);
    size_t lefts = 0, rights = 0;
    for (size_t i = 0; i < whole.pixels.size(); ++i) {
        if (left.pixels[i] != whole.pixels[i]) ++(i % 336 < 168 ? lefts : rights);
    }
    CHECK(lefts > 500 && rights == 0);
}

TEST(only_its_own_pixels_are_written) {
    startup::Mark mark(2);
    CHECK(mark.size() == 56);
    std::vector<uint32_t> canvas(70 * 58, 7);
    mark.draw(1.5, true, canvas.data() + 71, 70);
    bool right = true;
    for (size_t i = 0; i < canvas.size(); ++i) {
        const size_t x = i % 70, y = i / 70;
        const bool inside = x >= 1 && x < 57 && y >= 1 && y < 57;
        right &= inside ? canvas[i] >> 24 == 255 : canvas[i] == 7;
    }
    CHECK(right);
}

TEST(a_size_that_makes_no_sense_draws_nothing) {
    for (const int unit : {-2, 0, 1, 7, 66, 1000}) {
        startup::Mark mark(unit);
        uint32_t pixel = 7;
        mark.draw(1, true, &pixel, 1);
        CHECK(mark.size() == 0 && pixel == 7);
    }
    startup::Mark mark(2);
    std::vector<uint32_t> narrow(56 * 56, 7);
    mark.draw(1, false, narrow.data(), 55);
    mark.draw(1, false, nullptr, 56);
    CHECK(mark.size() == 56 && std::ranges::all_of(narrow, [](uint32_t pixel) { return pixel == 7; }));
}

TEST_MAIN
