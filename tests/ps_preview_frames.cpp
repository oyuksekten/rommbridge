// Host-only frames using the same layout, generated font and colour conversion as the PS5.
#include "ps5/standalone/canvas.hpp"
#include "ps_server_keys.hpp"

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
    draw(canvas, s, {s.consoles() == 2 ? "PS5" : "PS4", version, button, 75});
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
    save(s, "home", argv[1], "None");
    s.press(Key::Triangle);
    s.press(Key::Cross);
    save(s, "search", argv[1], "Cross");
    s.press(Key::Options);
    save(s, "results", argv[1], "Options");
    s.press(Key::Circle);
    s.press(Key::Cross);
    s.press(Key::Right);
    save(s, "library", argv[1], "Right");
    s.press(Key::Square);
    s.press(Key::Right);
    s.press(Key::Square);
    s.press(Key::View);
    s.press(Key::Down);
    save(s, "list", argv[1], "Down");
    s.press(Key::Cross);
    s.press(Key::Down);
    save(s, "game", argv[1], "Down");
    s.press(Key::Up);
    s.press(Key::Cross);
    s.press(Key::Options);
    s.advance(17);
    save(s, "downloads", argv[1], "Options");
    s.press(Key::Triangle);
    save(s, "options", argv[1], "Triangle");
    s.press(Key::Down);
    s.press(Key::Down);
    s.press(Key::Cross);
    save(s, "remove", argv[1], "Cross");
    s.press(Key::Cross);
    s.advance(28);
    s.press(Key::Circle);
    s.press(Key::Down);
    save(s, "menu", argv[1], "Down");
    s.press(Key::Cross);
    save(s, "installed", argv[1], "Cross");
    s.press(Key::Circle);
    s.press(Key::Down);
    s.press(Key::Cross);
    s.press(Key::Cross);
    enter_address(s, "romm.example.org:8443");
    save(s, "server", argv[1], "Cross");
    s.press(Key::Options);
    ServerAddress target;
    assert(s.take_check(target));
    save(s, "checking", argv[1], "Options");
    s.checked({CheckState::Ready, "5.5.2"});
    save(s, "connected", argv[1], "Options");
    s.press(Key::Down);
    s.press(Key::Cross);
    save(s, "settings", argv[1], "Cross");
    s.press(Key::Up);
    s.press(Key::Cross);
    enter_address(s, "9");
    s.press(Key::Options);
    save(s, "invalid", argv[1], "Options");
    s.press(Key::Square);
    s.press(Key::Options);
    assert(s.take_check(target));
    s.checked({CheckState::Failed});
    save(s, "failed", argv[1], "Options");
    s.press(Key::Cross);
    for (int i = 0; i < 100; ++i) enter_address(s, "w");
    save(s, "long-host", argv[1], "Cross");
    Screens ps4(false);
    save(ps4, "ps4-home", argv[1], "None");
    ps4.press(Key::Cross);
    ps4.press(Key::View);
    ps4.press(Key::R1);
    save(ps4, "ps4-list", argv[1], "R1");
}
