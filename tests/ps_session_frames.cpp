// A PC-only trip through the local HTTPS fixture with the same frame bounds and glyphs as the native preview.
#include "ps5/standalone/canvas.hpp"
#include "shared/ui/ps/tv_paint.hpp"
#include "ps_session_fixture.hpp"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <cassert>
#include <cstdlib>
#include <string>

namespace {

constexpr int width = 1920, height = 1080;
uint32_t pixels[height][width];

struct Frame {
    void clear(uint32_t color) { fill(0, 0, width, height, color); }
    void fill(int x, int y, int w, int h, uint32_t color) {
        assert(x >= 0 && y >= 0 && x + w <= width && y + h <= height);
        for (int row = y; row < y + h; ++row) std::fill_n(&pixels[row][x], w, color);
    }
};

void reference(const char* name) {
    const std::string path = std::string("/tmp/") + name + ".rgba";
    auto* file = std::fopen(path.c_str(), "wb");
    assert(file && std::fwrite(pixels, sizeof pixels, 1, file) == 1);
    std::fclose(file);
}

void save(const Trip& t, Kind expected, const char* name) {
    assert(t.v.kind == expected);
    rb::preview::Canvas<Frame> canvas{};
    rb::tv::draw_library(canvas, t.v, t.browser);
    reference(name);
    const int written = stbi_write_png(name, width, height, 4, pixels, width * 4);
    assert(written);
}
}

int main() {
    {
        Trip ps4(false);
        ps4.pair();
        save(ps4, Kind::Home, "ps4.png");
        ps4.disconnect();
    }
    Trip t;
    rb::preview::Canvas<Frame> canvas{};
    rb::preview::draw(canvas, t.screens, {"PS5", "pc-loop", "Options", 100});
    reference("ready");
    assert(stbi_write_png("ready.png", width, height, 4, pixels, width * 4));
    t.step(Action::Start);
    save(t, Kind::Pairing, "pairing.png");
    for (int i = 0; i < 2; ++i) {
        t.now += 5;
        CHECK(t.browser.tick(t.now));
        t.step(Action::Poll);
    }
    t.step(Action::Shelves);
    save(t, Kind::Home, "ps5.png");
    t.press(Button::Cross);
    t.step(Action::List);
    save(t, Kind::Library, "library.png");
    t.press(Button::R1);
    t.step(Action::List);
    save(t, Kind::Library, "page-two.png");
    t.press(Button::Circle);
    for (auto k : {Button::Triangle, Button::Cross, Button::Down, Button::Right, Button::Right, Button::Right,
                   Button::Cross, Button::Up, Button::Left, Button::Left, Button::Cross, Button::Right,
                   Button::Right, Button::Right, Button::Cross, Button::Down, Button::Right, Button::Right,
                   Button::Right, Button::Right, Button::Cross}) t.press(k);
    CHECK(std::string_view(t.browser.draft()) == "AMBER");
    save(t, Kind::Home, "keyboard.png");
    t.press(Button::Options);
    t.step(Action::List);
    CHECK(t.v.total == 2);
    save(t, Kind::Library, "search.png");
    t.press(Button::Cross);
    t.step(Action::Details);
    save(t, Kind::Game, "game.png");
    t.press(Button::Circle);
    t.press(Button::Circle);
    t.press(Button::Circle);
    save(t, Kind::Rows, "disconnect.png");
    t.press(Button::Square);
    t.step(Action::Disconnect);
    CHECK(!t.browser.active() && fixture.revoked == 1);
    rb::preview::draw(canvas, t.screens, {"PS5", "pc-loop", "Square", 200});
    reference("returned");
    return check::failed ? 1 : 0;
}
