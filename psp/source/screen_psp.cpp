#include "screen_psp.hpp"

#include <kubridge.h>
#include <pspctrl.h>
#include <pspdisplay.h>
#include <pspkernel.h>
#include <psppower.h>

#include <cstdio>
#include <cstring>
#include <exception>

namespace {

int64_t now() { return static_cast<int64_t>(sceKernelGetSystemTimeWide()); }

template <typename... Values>
__attribute__((format(printf, 1, 0))) std::string format(const char* pattern, Values... values) {
    char text[400];
    std::snprintf(text, sizeof text, pattern, values...);
    return text;
}

// The PSP counts the pictures it shows. Nobody wrote down what the two calls answer, so this goes into the log beside it.
unsigned pictures() {
    const unsigned start = sceDisplayGetVcount();
    sceKernelDelayThread(100000);
    return sceDisplayGetVcount() - start;
}

}  // namespace

bool Screen::turn_off() {
    if (switch_.state() != State::On) return is_off();
    if (!enable_ && !find()) return false;
    // The buttons are read with each picture on the screen, and there may be none while it is off. This takes a timer instead.
    if (const int code = sceCtrlSetSamplingCycle(10000); code < 0) {
        note_(format("screen: the buttons can't be read without it (0x%08x)", static_cast<unsigned>(code)));
        return false;
    }
    const unsigned before = pictures();
    const bool off = switch_.turn_off([this](bool on) { return call(on); }, now());
    if (!off) after_turning_on();
    const unsigned after = pictures();
    note_(format("%sscreen off: call %d, answer 0x%08x; pictures in 0.1 s: %u before, %u after", off ? "" : "FAIL ", offAnswer_.call,
                static_cast<unsigned>(offAnswer_.result), before, after));
    if (!off) note_on();
    return off;
}
void Screen::turn_on() {
    if (switch_.state() == State::On) return;
    switch_.turn_on([this](bool on) { return call(on); }, now());
    after_turning_on();
    try {
        note_on();
    } catch (const std::exception&) {
    }
}
void Screen::keep_on() {
    if (switch_.state() == State::Off || switch_.due(now())) turn_on();
}

dark::ScreenAnswer Screen::call(bool on) {
    KernelCallArg values = {};
    const int code = kuKernelCall(on ? enable_ : disable_, &values);
    return (on ? onAnswer_ : offAnswer_) = {code, static_cast<int32_t>(values.ret1)};
}
void Screen::after_turning_on() {
    // The timer goes on reading the buttons as long as the screen may be off.
    if (switch_.state() == State::On) sceCtrlSetSamplingCycle(0);
    // The PSP's own timer may have turned the light off meanwhile. This turns it on.
    scePowerTick(PSP_POWER_TICK_ALL);
}
void Screen::note_on() {
    constexpr int mostLines = 3;
    const bool on = switch_.state() == State::On;
    if (switch_.failures() > mostLines) return;
    note_(format("%sscreen on: call %d, answer 0x%08x; pictures in 0.1 s: %u%s", on ? "" : "FAIL ", onAnswer_.call,
                static_cast<unsigned>(onAnswer_.result), pictures(),
                on ? "" : switch_.failures() == mostLines ? "; trying on without more lines" : "; trying again"));
}

bool Screen::find() {
    // Room for a longer record than the SDK knows.
    union {
        SceModule module;
        char room[1024];
    } found;
    memset(&found, 0, sizeof found);
    char name[] = "sceDisplay_Service";
    const int code = kuKernelFindModuleByName(name, &found.module);
    if (code != 0 || strncmp(found.module.modname, name, sizeof name) != 0) {
        note_(format("screen: the display driver was not found (0x%08x)", static_cast<unsigned>(code)));
        return false;
    }
    const auto read = [](uint32_t from, void* into, size_t size) {
        return kuKernelMemcpy(into, reinterpret_cast<const void*>(from), size) == into;
    };
    // The SDK's number of each function, then the one that firmware 6.60 and 6.61 have (ARK-4's nid_660_data.c).
    constexpr uint32_t enableNumbers[] = {0x432D133F, 0x117C3E2C}, disableNumbers[] = {0x681EE6A7, 0x33B620AF};
    const auto address_of = [&](std::span<const uint32_t> numbers) {
        return dark::find_export(read, reinterpret_cast<uint32_t>(found.module.ent_top), found.module.ent_size,
                                  "sceDisplay_driver", numbers, found.module.text_addr, found.module.text_size);
    };
    const auto enable = address_of(enableNumbers), disable = address_of(disableNumbers);
    if (!enable || !disable || *enable == *disable) {
        note_("screen: " + (!enable ? enable.error() : !disable ? disable.error() : std::string("both functions are the same")) +
             format(" (exports 0x%08x, %u bytes, code 0x%08x, %u bytes)", reinterpret_cast<unsigned>(found.module.ent_top),
                    static_cast<unsigned>(found.module.ent_size), static_cast<unsigned>(found.module.text_addr),
                    static_cast<unsigned>(found.module.text_size)));
        return false;
    }
    enable_ = reinterpret_cast<void*>(*enable);
    disable_ = reinterpret_cast<void*>(*disable);
    note_(format("screen: on is at 0x%08x, off at 0x%08x", static_cast<unsigned>(*enable), static_cast<unsigned>(*disable)));
    return true;
}
