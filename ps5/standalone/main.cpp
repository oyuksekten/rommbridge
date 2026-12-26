// Controller layout and frame callback adapted from ps5-native-app-boilerplate 1b8dc01,
// examples/self-update/src/main.cpp (Copyright (C) 2026 BlackBearReloaded, GPL-3.0-or-later).
#include "pad.hpp"
#include "canvas.hpp"
#include "demo_renderer.hpp"
#include "version.hpp"
#include "heartbeat.hpp"
#include "session.hpp"
#include "shared/ui/ps/tv_paint.hpp"

#include <atomic>
#include <pthread.h>

extern "C" uint64_t sceKernelGetProcessTime(void);

namespace {
using namespace rb::preview;
using Color = ps5::demo::Color;

struct Frame {
    ps5::demo::Canvas& canvas;
    void clear(uint32_t color) { canvas.clear(static_cast<Color>(color)); }
    void fill(int x, int y, int w, int h, uint32_t color) {
        canvas.rectangle(x, y, w, h, static_cast<Color>(color));
    }
};

#ifdef RB_PS_VERSION_ONLY
constinit Screens screens(true, false);
#else
constinit Screens screens(true);
#endif
constinit rb::tv::Browser browser;
constinit rb::tv::Session session;
rb::tv::Request job;
rb::tv::Answer answer;
constinit Pad pad;
const char* last = "None yet";

// The frame callback primes both buffers, then alternates them. A third draw
// covers a change while the second buffer is primed and then reused.
unsigned redraw = 3;

void poll(uint64_t now) {
    const auto before = pad.state();
    const auto* button = pad.poll(now);
    if (before != pad.state()) {
        redraw = 3;
        switch (pad.state()) {
            case Pad::State::Ready: last = "None yet"; break;
            case Pad::State::System: last = "System menu"; break;
            case Pad::State::ReadError: last = "Read failed"; break;
            default: last = "No controller"; break;
        }
    }
    if (!button) return;
    redraw = 3;
    last = button->name;
    if (browser.active()) browser.press(button->key);
    else if (button->key != Key::Triangle || !browser.start(screens)) screens.press(button->key);
}

// One request at a time. Only the render thread changes screens. The worker publishes a copy.
ServerAddress target{};
CheckResult reply{};
std::atomic<bool> complete{false};

bool libraryJob = false;
void* request_server(void*) noexcept {
    if (libraryJob) answer = session.perform(job);
    else reply = heartbeat(target);
    complete.store(true, std::memory_order_release);
    return nullptr;
}

void update_server(unsigned now) {
    if (complete.exchange(false, std::memory_order_acquire)) {
        if (libraryJob) browser.accept(answer, now);
        else screens.checked(reply);
        redraw = 3;
    }
    if (browser.tick(now)) redraw = 3;
    if (browser.take(job, now)) libraryJob = true;
    else if (screens.take_check(target)) libraryJob = false;
    else return;
    pthread_t worker{};
    if (pthread_create(&worker, nullptr, request_server, nullptr) == 0) pthread_detach(worker);
    else if (libraryJob) browser.worker_failed();
    else screens.checked({CheckState::Unavailable});
    redraw = 3;
}

void frame(ps5::demo::Canvas& canvas) noexcept {
    const uint64_t now = sceKernelGetProcessTime();
    static unsigned previous = 0;
    const unsigned seconds = static_cast<unsigned>(now / 1'000'000);
    if (seconds != previous && !browser.active() && (screens.page() == Page::Settings || screens.running() >= 0)) redraw = 3;
    screens.advance(seconds - previous);
    previous = seconds;
    poll(now);
    update_server(seconds);
    if (!redraw) return;
    --redraw;
    Canvas<Frame> output{{canvas}};
    if (browser.active()) rb::tv::draw_library(output, browser.view(), browser);
    else draw(output, screens, {"PS5", RB_VERSION, last, seconds});
}
}  // namespace

int main() {
    sceUserServiceInitialize(nullptr);
    scePadInit();
    ps5::demo::run_frames(frame, "RomMBridge standalone preview");
}
