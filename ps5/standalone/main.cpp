// Controller layout, frame callback and exit adapted from ps5-native-app-boilerplate 1b8dc01,
// examples/self-update/src/main.cpp (Copyright (C) 2026 BlackBearReloaded, GPL-3.0-or-later).
#include "buttons.hpp"
#include "canvas.hpp"
#include "demo_renderer.hpp"
#include "version.hpp"
#include "heartbeat.hpp"
#include "session.hpp"
#include "shared/ui/ps/tv_paint.hpp"

#include <atomic>
#include <pthread.h>

namespace {
struct PadSample {
    uint32_t buttons;
    uint8_t sticksAndTriggers[6];
    uint8_t reserved0[66];
    int32_t connected;
    uint64_t microseconds;
    uint8_t reserved1[32];
};
static_assert(sizeof(PadSample) == 120);
}

extern "C" {
uint64_t sceKernelGetProcessTime(void);
int sceKernelUsleep(uint32_t);
int sceSystemServiceLoadExec(const char*, const char**);
int sceUserServiceInitialize(const void*);
int sceUserServiceGetInitialUser(int*);
int scePadInit(void);
int scePadOpen(int, int, int, const void*);
int scePadRead(int, PadSample*, int);
}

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

constinit Screens screens(true);
constinit rb::tv::Browser browser;
constinit rb::tv::Session session;
rb::tv::Request job;
rb::tv::Answer answer;
Buttons buttons;
const char* last = "None yet";
int pad = -1;
uint64_t nextTry = 0;

[[noreturn]] void close_app() {
    sceSystemServiceLoadExec("exit", nullptr);
    for (;;) sceKernelUsleep(1'000'000);
}

// The frame callback primes both buffers, then alternates them. A third draw
// covers a change while the second buffer is primed and then reused.
unsigned redraw = 3;

void poll(uint64_t now) {
    if (pad < 0 && now >= nextTry) {
        nextTry = now + 1'000'000;
        int user = 0;
        if (sceUserServiceGetInitialUser(&user) == 0) pad = scePadOpen(user, 0, 0, nullptr);
        redraw = 3;
        last = pad < 0 ? "No controller" : "None yet";
    }
    if (pad < 0) return;
    PadSample samples[16];
    const int count = scePadRead(pad, samples, 16);
    if (count < 0) {
        redraw = 3;
        last = "Read failed";
        buttons.reset();
        return;
    }
    for (int i = 0; i < count; ++i) {
        if (const auto* button = buttons.read(samples[i].buttons)) {
            redraw = 3;
            last = button->name;
            if (browser.active()) browser.press(button->key);
            else if (button->key == Key::Triangle && browser.start(screens)) continue;
            else if (screens.press(button->key)) close_app();
        }
    }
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
