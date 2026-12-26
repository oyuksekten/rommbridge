// The installed starter on the PS5 (docs/ps5-install-test.md): the tile with our own id. It has nothing of the app. It asks the helper to
// put the app into this process, and shows a message when nobody does. Until then it opens no picture, controller or sound.
// The end, the controller and the frame around the picture are those of ps5-native-app-boilerplate 1b8dc01 (Copyright (C) 2026
// BlackBearReloaded, GPL-3.0-or-later), examples/self-update/src/main.cpp and src/demo_renderer.hpp.
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "../shared.hpp"
#include "ask.hpp"
#include "demo_renderer.hpp"
#include "mark.hpp"
#include "pictures.hpp"
#include "version.hpp"

#include <unistd.h>

namespace {

// scePadRead's sample.
struct PadSample {
    uint32_t buttons;
    uint8_t sticksAndTriggers[6];
    uint8_t reserved0[66];
    int32_t connected;
    uint64_t microseconds;
    uint8_t reserved1[32];
};
static_assert(sizeof(PadSample) == 120);

}  // namespace

extern "C" {
uint64_t sceKernelGetTscFrequency(void);
const char* sceKernelGetFsSandboxRandomWord(void);
int sceKernelLoadStartModule(const char* path, size_t, const void*, uint32_t, void*, int*);
int sceKernelUsleep(uint32_t);
int sceSysmoduleLoadModule(uint16_t);
int sceSysmoduleLoadModuleInternal(uint32_t);
int sceSystemServiceLoadExec(const char* path, const char** arguments);
int sceUserServiceInitialize(const void*);
int sceUserServiceGetInitialUser(int* user);
int scePadInit(void);
int scePadOpen(int user, int type, int index, const void*);
int scePadRead(int pad, PadSample*, int count);
}

namespace {

using namespace rb::ps5;

constexpr int askMilliseconds = 5000;
constexpr uint64_t markSeconds = 8;  // longer than the helper looks for it

constexpr uint32_t circle = 0x2000;
constexpr uint32_t menuHasIt = 0x80000000;  // the system's own menu has the controller

int pad = -1;
bool padTried = false;
uint32_t held = circle;  // held from before the start is no press
int drawn = 0;
const Picture* picture = &helperMissing;
rb_mark mark;

[[noreturn]] void close_app() noexcept {
    // A full-screen app ends through the system, never by returning.
    sceSystemServiceLoadExec("exit", nullptr);
    for (;;) sceKernelUsleep(1'000'000);
}

// The app's system modules. After the helper has taken this process out of its sandbox, the system still looks for them inside, and finds
// none. The names of those that can't be loaded go to the helper's log. Four more come with this program, which uses them itself:
// SystemService, UserService, Pad and VideoOut.
const char* load_modules() {
    static char failed[200];
    size_t length = 0;
    const auto note = [&](const char* name, int code) {
        if (code >= 0) return;
        const int more = snprintf(failed + length, sizeof failed - length, "%s%s:%08x", length ? "," : "", name, static_cast<unsigned>(code));
        if (more > 0 && length + static_cast<size_t>(more) < sizeof failed) length += static_cast<size_t>(more);
        failed[length] = 0;
    };
    note("AudioOut", sceSysmoduleLoadModuleInternal(0x80000001));
    note("Net", sceSysmoduleLoadModuleInternal(0x8000001c));
    note("ImeDialog", sceSysmoduleLoadModule(0x0096));
    // This one has no number.
    char path[128];
    const char* const word = sceKernelGetFsSandboxRandomWord();
    snprintf(path, sizeof path, "/%s/common/lib/libSceKeyboard.sprx", word ? word : "system");
    note("Keyboard", sceKernelLoadStartModule(path, 0, nullptr, 0, nullptr, nullptr));
    return failed;
}

bool circle_pressed() noexcept {
    if (!padTried) {
        int user = 0;
        padTried = true;
        sceUserServiceInitialize(nullptr);
        if (sceUserServiceGetInitialUser(&user) == 0 && scePadInit() >= 0) pad = scePadOpen(user, 0, 0, nullptr);
    }
    if (pad < 0) return false;
    static PadSample samples[16];
    const int count = scePadRead(pad, samples, 16);
    bool pressed = false;
    for (int i = 0; i < count; ++i) {
        const uint32_t buttons = samples[i].buttons;
        if (buttons & menuHasIt) {
            held = circle;
            continue;
        }
        if (buttons & ~held & circle) pressed = true;
        held = buttons;
    }
    return pressed;
}

void draw(::ps5::demo::Canvas& canvas) noexcept {
    // It never changes, so each of the two buffers is drawn once more and then left.
    if (drawn < 2) {
        ++drawn;
        canvas.clear(static_cast<::ps5::demo::Color>(picture->ground));
        for (const Run* run = picture->runs; run != picture->end; ++run)
            canvas.rectangle(run->x, run->y, run->length, 1, static_cast<::ps5::demo::Color>(run->color));
    }
    if (circle_pressed()) close_app();
}

}  // namespace

// The app closes itself. This is for one that ended before it could.
void rb_app_returned(void) { close_app(); }

int main() {
    const char* const failed = load_modules();
    const HelperAnswer answer = ask_helper(helloPort, getpid(), RB_VERSION, failed, askMilliseconds);
    if (answer.helper == Helper::Comes)
        rb_wait_at_mark(&mark, answer.nonce, processor_clock() + markSeconds * sceKernelGetTscFrequency());
    // Still here: nobody came.
    if (answer.helper != Helper::Silent) picture = &appNotOpened;
    ::ps5::demo::run_frames(draw, picture->notice);
}
