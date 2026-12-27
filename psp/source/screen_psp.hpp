// Turns the PSP's screen off and on. Its calls belong to the kernel, so they are reached through the custom firmware.
#pragma once
#include "dark_screen.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

// Only for the main thread.
class Screen {
public:
    using State = dark::ScreenSwitch::State;

    // note: takes lines for the log.
    explicit Screen(std::function<void(const std::string&)> note) : note_(std::move(note)) {}

    bool is_off() const { return switch_.state() == State::Off; }
    // False when it can't be done. The screen is on then.
    bool turn_off();
    // Does nothing when the screen is on. Never throws. The log comes last, because it needs memory.
    void turn_on();
    // For the main loop: turns the screen on, or tries again now and then when it refused.
    void keep_on();

private:
    dark::ScreenAnswer call(bool on);
    void after_turning_on();
    void note_on();
    bool find();

    const std::function<void(const std::string&)> note_;
    void *enable_ = nullptr, *disable_ = nullptr;
    dark::ScreenSwitch switch_;
    dark::ScreenAnswer onAnswer_, offAnswer_;
};
