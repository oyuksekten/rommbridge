// Joins what Power, Joiner and App want: when the queue stops, when Wi-Fi is joined, and each step of going to sleep and waking.
// The console's calls come from main, so that the PC tests cover all of it.
#pragma once
#include "power.hpp"
#include "rb/app.hpp"
#include "waking.hpp"
#include "wifi.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

// What the console says now.
struct Sensors {
    int64_t now = 0;           // milliseconds
    int64_t lastButton = 0;    // Buttons::last_used
    int battery = -1;          // percent, or -1
    bool charger = false;
    bool working = false;      // View::working
    uint32_t powerEvents = 0;  // all flags that the power callback got since the last call
    Radio radio = {};
};
// What it is told. None of these waits, but for the stick.
struct Controls {
    std::function<bool()> join;    // the chosen connection; false when the PSP refuses
    std::function<void()> leave;
    std::function<void()> stayAwake;
    std::function<void()> prepare;  // it will sleep in a moment: leave the stick alone
    std::function<void(bool on)> lockSwitch;  // on: the power switch only tells the app
    std::function<void()> sleep;
    std::function<void()> awake;    // it slept, or didn't want to: all goes on, and the screen is on
};

class Pilot {
public:
    // The switch is locked from the start. App can come later.
    explicit Pilot(Controls controls) : controls_(std::move(controls)) {}

    void set_app(rb::App* app) { app_ = app; }
    // About ten times a second.
    void step(const Sensors&);
    // The app ends: nobody waits for Wi-Fi any more, and it doesn't sleep.
    void close();

    Joiner& wifi() { return joiner_; }
    // The PSP is about to sleep or the app ends, so nothing new begins.
    bool hurry() const { return closing_ || hold_ == goingToSleep; }

private:
    // As the switch can be moved while it is locked, unlocking alone may put the PSP to sleep. Asking for it as well would then
    // make it sleep a second time after waking. So it is asked for only when it is still awake after this time.
    static constexpr int64_t switchTime = 500;
    // The same switch wakes it, and that isn't meant for the app.
    static constexpr int64_t afterWaking = 3000;

    void go_to_sleep(int64_t now);
    void wake_up();

    const Controls controls_;
    rb::App* app_ = nullptr;
    Power power_;
    Joiner joiner_;
    Waking waking_{2000};
    std::string hold_;
    bool closing_ = false;
    bool unlocked_ = false;
    std::optional<int64_t> sleepAt_;
    std::optional<int64_t> wokeAt_;
};
