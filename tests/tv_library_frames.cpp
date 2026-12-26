// A PC-only trip through the local HTTPS fixture with the same frame bounds and glyphs as the native preview.
#include "ps5/standalone/canvas.hpp"
#include "shared/ui/ps/library_draw.hpp"
#include "rb/tv_library.hpp"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <cassert>
#include <cstdlib>
#include <string>

namespace {
using namespace rb;
constexpr int width = 1920, height = 1080;
uint32_t pixels[height][width];

struct Frame {
    void clear(uint32_t color) { fill(0, 0, width, height, color); }
    void fill(int x, int y, int w, int h, uint32_t color) {
        assert(x >= 0 && y >= 0 && x + w <= width && y + h <= height);
        for (int row = y; row < y + h; ++row) std::fill_n(&pixels[row][x], w, color);
    }
};

void save(const tv::Library& browser, Kind expected, const char* name, const tv::Controller& pad = {}) {
    const auto& view = browser.view();
    assert(view.kind == expected);
    preview::Canvas<Frame> canvas{};
    tv::draw_library(canvas, view, pad);
    const int written = stbi_write_png(name, width, height, 4, pixels, width * 4);
    assert(written);
}
}

int main() {
    auto http = rb::curl_http("/tmp/server/tv.pem");
    const std::string address = "https://localhost:" + std::string(std::getenv("RB_PORT_TV"));
    for (const auto device : {PairDevice::Ps4, PairDevice::Ps5}) {
        tv::Library app(*http, device);
        const auto result = app.connect(address, "0123456789abcdef0123456789abcdef", 0);
        assert(result == Api::Ok);
        if (device == PairDevice::Ps5) save(app, Kind::Pairing, "pairing.png");
        app.tick(5);
        app.tick(10);
        if (device == PairDevice::Ps4) {
            save(app, Kind::Home, "ps4.png");
        } else {
            save(app, Kind::Home, "ps5.png");
            app.key(Key::Ok);
            save(app, Kind::Library, "library.png");
            app.key(Key::Next);
            save(app, Kind::Library, "page-two.png");
            app.key(Key::Back);
            tv::Controller pad;
            using Button = preview::Key;
            for (auto key : {Button::Triangle, Button::Cross, Button::Down, Button::Right, Button::Right, Button::Right,
                             Button::Cross, Button::Up, Button::Left, Button::Left, Button::Cross, Button::Right,
                             Button::Right, Button::Right, Button::Cross, Button::Down, Button::Right, Button::Right,
                             Button::Right, Button::Right, Button::Cross})
                pad.press(app, key);
            assert(std::string(pad.draft()) == "AMBER");
            save(app, Kind::Home, "keyboard.png", pad);
            pad.press(app, Button::Options);
            assert(app.view().cells.size() == 2);
            save(app, Kind::Library, "search.png");
            app.key(Key::Ok);
            save(app, Kind::Game, "game.png");
        }
        const auto disconnected = app.disconnect();
        assert(disconnected == Api::Ok);
    }
}
