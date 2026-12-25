// What the program itself has to say to the player. Without anything of the console, so that the PC tests cover it.
#pragma once
#include "rb/console.hpp"
#include "rb/name.hpp"
#include "wifi.hpp"

#include <cstdint>
#include <string>
#include <utility>

// The PSP's models, as kuKernelGetModel numbers them.
inline constexpr int modelOne = 0, modelGo = 4, modelStreet = 10;

// Why the app can't run on this PSP at all, or nothing.
inline std::string model_problem(int model) {
    const std::string name = rb::appName;
    if (model == modelOne) return "This PSP-1000 has too little memory for " + name + ". It needs a PSP-2000, a PSP-3000 or a PSP Go.";
    if (model == modelStreet) return "This PSP has no Wi-Fi, and " + name + " needs it to reach your server.";
    return {};
}
inline std::string file_problem(const std::string& file) {
    return std::string(rb::appName) + " can't read its file " + file + ". Copy the folder ROMMBRIDGE to the PSP again.";
}

inline std::string wifi_notice(Joiner::Trouble trouble) {
    switch (trouble) {
        case Joiner::Trouble::None: return {};
        case Joiner::Trouble::SwitchOff: return "Wi-Fi is off. Turn it on with the WLAN switch.";  // a PSP Go has none
        case Joiner::Trouble::NothingChosen: return "No Wi-Fi yet. Choose a connection in Settings.";
        case Joiner::Trouble::Failed: return "Couldn't join Wi-Fi. Trying again.";
    }
    return {};
}
// When the drive of the app and its games is gone. App keeps the changes until it is back, but only while it runs. No longer than
// these: beside the widest hint there is no more room.
inline std::string drive_notice() {
    return rb::games_drive() == "ef0:" ? "Can't read System Storage. Close now and changes are lost."
                                       : "Memory stick out: put it back before closing, or lose changes.";
}

// One text in the bar for a while. A new one takes the place of the last.
class Notice {
public:
    static constexpr int64_t shown = 6000;  // milliseconds

    void say(std::string text, int64_t now) {
        text_ = std::move(text);
        until_ = now + shown;
    }
    const std::string& at(int64_t now) {
        if (now >= until_) text_.clear();
        return text_;
    }

private:
    std::string text_;
    int64_t until_ = 0;
};
