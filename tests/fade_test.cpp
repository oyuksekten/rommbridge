#include "check.hpp"
#include "rb/fade.hpp"

#include <array>
#include <vector>

namespace {
// From the address sanitizer's point of view all fits; pictures of 4 pixels are enough here.
const std::vector<uint32_t> logo = {0xFF11151B, 0xFFFFFFFF, 0xFF000000, 0xFF7FE3D4}, app = {0xFF11151B, 0xFF000000, 0xFFFFFFFF, 0xFF102030};
}  // namespace

TEST(the_weight_begins_and_ends_softly) {
    CHECK(fade_weight(0, 250) == 0 && fade_weight(125, 250) == 128 && fade_weight(250, 250) == 256 && fade_weight(9999, 250) == 256);
    CHECK(fade_weight(25, 250) < 10 && fade_weight(225, 250) > 246 && fade_weight(-5, 250) == 0);
}

TEST(two_pictures_mix_like_their_bytes) {
    std::vector<uint32_t> out(4);
    for (uint32_t w = 0; w <= 256; ++w) {
        mix_pictures(logo.data(), app.data(), w, out.data(), 4);
        for (size_t i = 0; i < 4; ++i) {
            for (int shift = 0; shift < 32; shift += 8) {
                const uint32_t f = logo[i] >> shift & 255, t = app[i] >> shift & 255;
                CHECK((out[i] >> shift & 255) == (f == t ? t : (f * (256 - w) + t * w) >> 8));
            }
        }
    }
    CHECK(out == app);
}

TEST(it_goes_from_the_logo_to_the_page) {
    std::vector<uint32_t> canvas = logo;
    Fade fade;
    CHECK(!fade.waits());
    fade.keep(canvas.data(), 4);
    CHECK(fade.waits());
    canvas = {1, 2, 3, 4};  // half a page: a drawing that was given up
    fade.keep(canvas.data(), 4);
    canvas = app;
    int64_t time = 1000;
    std::vector<std::vector<uint32_t>> shown;
    const int frames = fade.run(canvas.data(), [&] { return time; }, [&] {
        shown.push_back(canvas);
        time += 16667;
        return true;
    });
    CHECK(frames == static_cast<int>(shown.size()) && frames >= 15 && frames <= 17);
    CHECK(shown.size() > 2 && shown.front() == logo && shown.back() == app && canvas == app);
    for (size_t i = 1; i < shown.size(); ++i) CHECK((shown[i][2] & 255) >= (shown[i - 1][2] & 255));
    CHECK(!fade.waits());
    CHECK(fade.run(canvas.data(), [&] { return time; }, [] { return true; }) == 0);  // only once
}

TEST(a_fade_that_is_ended_leaves_the_page) {
    std::vector<uint32_t> canvas = logo;
    Fade fade;
    fade.keep(canvas.data(), 4);
    canvas = app;
    int64_t time = 0;
    int calls = 0;
    const int frames = fade.run(canvas.data(), [&] { return time += 16667; }, [&] { return ++calls < 3; });
    CHECK(calls == 3 && frames == 2 && canvas == app && !fade.waits());
}

TEST(without_memory_there_is_no_fade) {
    std::vector<uint32_t> canvas = app;
    Fade fade([](size_t) -> uint32_t* { return nullptr; });
    fade.keep(canvas.data(), 4);
    CHECK(!fade.waits());
    int calls = 0;
    CHECK(fade.run(canvas.data(), [] { return int64_t{0}; }, [&] { return ++calls > 0; }) == 0 && calls == 0 && canvas == app);

    int given = 0;  // the first copy, but not the second
    Fade half([&](size_t pixels) -> uint32_t* { return given++ == 0 ? new uint32_t[pixels] : nullptr; });
    half.keep(logo.data(), 4);
    CHECK(half.waits() && half.run(canvas.data(), [] { return int64_t{0}; }, [&] { return ++calls > 0; }) == 0 && calls == 0 && canvas == app);
}

TEST_MAIN
