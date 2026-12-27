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
// Only the custom firmware can give them.
inline std::string random_problem() {
    return "This PSP gives no random numbers for a safe connection. " + std::string(rb::appName) + " needs the custom firmware ARK for that.";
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
// these: the bar has no room for more beside most hints.
inline std::string drive_notice() {
    return rb::games_drive() == "ef0:" ? "Can't read System Storage. Changes are lost if you close."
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
    // It isn't true any more. Another text stays.
    void take_back(const std::string& text) {
        if (text_ == text) text_.clear();
    }
    const std::string& at(int64_t now) {
        if (now >= until_) text_.clear();
        return text_;
    }

private:
    std::string text_;
    int64_t until_ = 0;
};

// When to look at the drive of the games, and when the player hears that it is gone. The PSP's stick is always away for a moment
// around sleep, so it has to be missing in several looks in a row while the PSP is awake and the page can be seen. Looks are counted and not time, because
// the clock can jump over the sleep.
class DriveWatch {
public:
    static constexpr int64_t every = 1000;  // milliseconds
    static constexpr int looks = 4;         // so it is missing for at least 3 seconds

    bool due(int64_t now) {
        if (now < next_) return false;
        next_ = now + every;
        return true;
    }
    // awake: it isn't about to sleep. covered: a window of the PSP is open, so nobody would see the notice. True when `there` has
    // changed.
    bool seen(bool there, bool awake, bool covered, int64_t now, Notice& notice) {
        if (there || !awake || covered) missing_ = 0;
        else if (missing_ < looks && ++missing_ == looks) notice.say(drive_notice(), now);
        if (there) notice.take_back(drive_notice());
        return std::exchange(there_, there) != there;
    }
    // It slept: look now, and count anew.
    void woke() {
        next_ = 0;
        missing_ = 0;
    }

private:
    int64_t next_ = 0;
    int missing_ = 0;
    bool there_ = true;
};
