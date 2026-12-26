// Host-only frames using the same layout, generated font and colour conversion as the PS5.
#include "ps5/standalone/canvas.hpp"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <string>

namespace {
using namespace rb::preview;
constexpr int width = 1920, height = 1080;
uint32_t pixels[height][width];

struct Frame {
    void clear(uint32_t color) { fill(0, 0, width, height, color); }
    void fill(int x, int y, int w, int h, uint32_t color) {
        assert(x >= 0 && y >= 0 && x + w <= width && y + h <= height);
        for (int row = y; row < y + h; ++row) std::fill_n(&pixels[row][x], w, color);
    }
};

void save(const Screens& s, const char* name, const char* version, const char* button) {
    Canvas<Frame> canvas{};
    draw(canvas, s, {"PS5", version, button, 75});
    auto* file = std::fopen((std::string(name) + ".rgba").c_str(), "wb");
    assert(file);
    const auto written = std::fwrite(pixels, 1, sizeof pixels, file);
    assert(written == sizeof pixels);
    std::fclose(file);
}
}

int main(int argc, char** argv) {
    assert(argc == 2);
    Screens s(true);
    save(s, "home", argv[1], "Triangle");
    s.press(Key::Cross);
    s.press(Key::Cross);
    s.press(Key::Cross);
    s.press(Key::Down);
    save(s, "library", argv[1], "Down");
    s.press(Key::Cross);
    save(s, "game", argv[1], "Cross");
    s.press(Key::Cross);
    s.press(Key::Options);
    s.press(Key::Cross);
    save(s, "downloads", argv[1], "Cross");
    s.press(Key::Left);
    s.press(Key::Down);
    save(s, "installed", argv[1], "Down");
    s.press(Key::Down);
    s.press(Key::Cross);
    s.press(Key::Cross);
    save(s, "settings", argv[1], "Cross");
}
