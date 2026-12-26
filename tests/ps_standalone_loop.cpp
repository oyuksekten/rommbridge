// Links the unmodified ps5/standalone/main.cpp and its real worker thread on a PC.
// The simulated pad, clock and TV run the same trip as ps_session_frames, pixel for pixel.
#include "demo_renderer.hpp"
#include "ps_session_fixture.hpp"
#include "ps5/standalone/pad.hpp"
#include <chrono>
#include <thread>

namespace {
constexpr int width = 1920, height = 1080;
uint32_t pixels[height][width], expected[height][width];
uint32_t held = 0;
unsigned seconds = 100;
}

extern "C" {
uint64_t sceKernelGetProcessTime() { return uint64_t(seconds) * 1000000; }
int sceUserServiceInitialize(const void*) { return 0; }
int sceUserServiceGetInitialUser(int* player) { *player = 1; return 0; }
int scePadInit() { return 0; }
int scePadOpen(int, int, int, const void*) { return 1; }
int scePadRead(int, rb::preview::PadSample* data, int count) {
    static uint64_t stamp = 0;
    CHECK(count == 64);
    *data = {};
    data->buttons = held;
    data->connected = 1;
    data->microseconds = ++stamp;
    return 1;
}
}

namespace ps5::demo {
void Canvas::clear(Color color) { rectangle(0, 0, width, height, color); }
void Canvas::rectangle(int x, int y, int w, int h, Color color) {
    assert(x >= 0 && y >= 0 && x + w <= width && y + h <= height);
    for (int row = y; row < y + h; ++row) std::fill_n(&pixels[row][x], w, color);
}

[[noreturn]] void run_frames(void (*draw)(Canvas&) noexcept, const char*) {
    fixture.platform = "ps5";
    Canvas canvas;
    draw(canvas);
    auto press = [&](Button key) {
        for (const auto& button : rb::preview::buttons) {
            if (key != button.key) continue;
            held = button.mask;
            draw(canvas);
            held = 0;
            draw(canvas);
            return;
        }
        std::abort();
    };
    auto wait_for = [&](const char* name, bool advance = false) {
        const std::string path = std::string("/tmp/") + name + ".rgba";
        auto* file = std::fopen(path.c_str(), "rb");
        assert(file && std::fread(expected, sizeof expected, 1, file) == 1);
        std::fclose(file);
        for (int i = 0; i < 300; ++i) {
            if (advance && i % 10 == 0) ++seconds;
            draw(canvas);
            if (std::memcmp(expected, pixels, sizeof pixels) == 0) {
                std::printf("Matched standalone frame %s\n", name);
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        std::fprintf(stderr, "Timed out waiting for %s\n", name);
        std::exit(1);
    };
    // Exercise the sequence that used to request a process exit. The same Home
    // tiles must return and the next Settings trip must still accept input.
    std::memcpy(expected, pixels, sizeof pixels);
    for (auto mask : {rb::preview::systemMask | 0x2000u, 0x2000u, 0x2000u, 0u}) {
        held = mask;
        draw(canvas);
        CHECK(std::memcmp(expected, pixels, sizeof pixels) == 0);
    }
    press(Button::Circle);
    CHECK(std::memcmp(expected, pixels, sizeof pixels) != 0);
    press(Button::Circle);
    CHECK(std::memcmp(expected, pixels, sizeof pixels) == 0);
    for (auto k : {Button::Circle, Button::Down, Button::Down, Button::Down, Button::Cross, Button::Cross}) press(k);
    int at = 10;
    for (char c : host()) {
        const int next = int(std::string_view(rb::preview::ServerEditor::keys).find(c));
        assert(next >= 0 && next < 39);
        while (at % 10 < next % 10) { press(Button::Right); ++at; }
        while (at % 10 > next % 10) { press(Button::Left); --at; }
        while (at < next) { press(Button::Down); at += 10; }
        while (at > next) { press(Button::Up); at -= 10; }
        press(Button::Cross);
    }
    press(Button::Options);
    wait_for("ready");
    press(Button::Triangle);
    wait_for("pairing.png");
    wait_for("ps5.png", true);
    press(Button::Cross);
    wait_for("library.png");
    press(Button::R1);
    wait_for("page-two.png");
    press(Button::Circle);
    for (auto k : {Button::Triangle, Button::Cross, Button::Down, Button::Right, Button::Right, Button::Right,
                   Button::Cross, Button::Up, Button::Left, Button::Left, Button::Cross, Button::Right, Button::Right,
                   Button::Right, Button::Cross, Button::Down, Button::Right, Button::Right, Button::Right,
                   Button::Right, Button::Cross}) press(k);
    wait_for("keyboard.png");
    press(Button::Options);
    wait_for("search.png");
    press(Button::Cross);
    wait_for("game.png");
    for (int i = 0; i < 3; ++i) press(Button::Circle);
    wait_for("disconnect.png");
    seconds = 200;
    press(Button::Square);
    wait_for("returned");
    CHECK(fixture.revoked == 1);
    std::exit(check::failed ? 1 : 0);
}
}  // namespace ps5::demo
