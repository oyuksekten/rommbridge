// Exercise the actual diagnostic entry point on the PC. No system services are used.
#include "ps5/standalone/pad.hpp"
#include "demo_renderer.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using rb::preview::PadSample;
constexpr uint32_t square = 0x8000, cross = 0x4000, circle = 0x2000, options = 8;
constexpr uint32_t systemFocus = rb::preview::systemMask;
uint64_t now = 100'000'000, stamp = 0;
bool opened = false;
int opens = 0, closes = 0, exits = 0, init = 0, closeResult = 0, exitResult = -1;
int count = 1;
PadSample batch[64]{};
uint32_t pixels[1080][1920];

void save(const char* path) {
    auto* file = std::fopen(path, "wb");
    assert(file && std::fwrite(pixels, sizeof pixels, 1, file) == 1);
    std::fclose(file);
}
}

extern "C" {
uint64_t sceKernelGetProcessTime() { return now; }
int sceUserServiceInitialize(const void*) { ++init; return 0; }
int sceUserServiceGetInitialUser(int* user) { *user = 1; return 0; }
int scePadInit() { assert(init == 1); return 0; }
int scePadOpen(int user, int, int, const void*) {
    assert(user == 1 && !opened);
    opened = true;
    return ++opens;
}
int scePadRead(int handle, PadSample* data, int capacity) {
    assert(opened && handle == opens && capacity == 64);
    if (count > 0 && count <= capacity) std::copy_n(batch, count, data);
    return count;
}
int scePadClose(int handle) {
    assert(opened && handle == opens);
    ++closes;
    if (!closeResult) opened = false;
    return closeResult;
}
int sceSystemServiceLoadExec(const char* path, const char** args) {
    assert(!opened && !args && !std::strcmp(path, "exit"));
    ++exits;
    return exitResult;
}
}

namespace ps5::demo {
void Canvas::clear(Color color) { rectangle(0, 0, 1920, 1080, color); }
void Canvas::rectangle(int x, int y, int w, int h, Color color) {
    assert(x >= 0 && y >= 0 && w >= 0 && h >= 0 && x + w <= 1920 && y + h <= 1080);
    for (int row = y; row < y + h; ++row) std::fill_n(pixels[row] + x, w, color);
}

[[noreturn]] void run_frames(void (*draw)(Canvas&) noexcept, const char*) {
    Canvas canvas;
    auto input = [&](uint32_t held, int connected = 1) {
        count = 1;
        batch[0] = {held, {}, {}, connected, ++stamp, {}};
        draw(canvas);
    };
    auto press = [&](uint32_t mask) { input(mask); input(0); };
    auto advance = [&](int seconds) { now += seconds * 1'000'000ull; input(0); };
    auto confirm = [&] { press(square); press(options); };

    input(0);
    save("before.rgba");
    advance(11);
    assert(!init && !opens);
    advance(1);
    assert(init == 1 && opens == 1 && opened);
    save("active.rgba");

    // A stale Square must never arm close, regardless of sample ordering.
    count = 2;
    batch[0] = {0, {}, {}, 1, stamp + 2, {}};
    batch[1] = {square, {}, {}, 1, stamp + 1, {}};
    stamp += 2;
    draw(canvas);
    press(options);
    assert(!exits && !closes);

    press(square);
    save("confirm.rgba");
    press(circle);
    press(options);
    press(square);
    advance(8);
    press(options);
    assert(!exits && !closes);

    // System focus came and went between consecutive draws. Even when the
    // newest sample is neutral, the pending close must have been cancelled.
    press(square);
    count = 2;
    batch[0] = {systemFocus, {}, {}, 1, ++stamp, {}};
    batch[1] = {0, {}, {}, 1, ++stamp, {}};
    draw(canvas);
    press(options);
    assert(!exits && !closes);

    press(square);
    input(systemFocus | options);
    input(options);
    input(0);
    press(options);
    assert(!exits && !closes);
    save("returned.rgba");

    press(square);
    input(0, 0);
    input(options);
    input(0);
    press(options);
    assert(!exits && !closes);
    for (int bad : {-1, 65}) {
        press(square);
        count = bad;
        draw(canvas);
        input(0);
        press(options);
        assert(!exits && !closes);
    }

    press(cross);
    assert(!opened && closes == 1);
    save("released.rgba");
    advance(11);
    assert(!opened && opens == 1);
    advance(1);
    assert(opened && opens == 2);

    closeResult = -1;
    confirm();
    assert(!exits && closes == 2 && opened && opens == 2);
    save("close-failed.rgba");
    closeResult = 0;
    confirm();
    assert(exits == 1 && !opened);
    advance(1);
    assert(opened && opens == 3);
    exitResult = 0;
    confirm();
    assert(exits == 2 && !opened);
    advance(4);
    assert(!opened);
    advance(1);
    assert(opened && opens == 4);
    advance(60);
    assert(exits == 2 && init == 1);
    std::puts("Controller lifecycle checks passed, including cleanup and failed exit recovery.");
    std::exit(0);
}
}  // namespace ps5::demo
