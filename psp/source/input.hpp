// What the PSP's buttons mean, and when. Without anything of the console, so that the PC tests cover it.
#pragma once
#include "rb/app.hpp"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

// The same numbers as PSP_CTRL_..., so main passes what sceCtrl gives.
enum Button : uint32_t {
    PadSelect = 0x1,
    PadStart = 0x8,
    PadUp = 0x10,
    PadRight = 0x20,
    PadDown = 0x40,
    PadLeft = 0x80,
    PadL = 0x100,
    PadR = 0x200,
    PadTriangle = 0x1000,
    PadCircle = 0x2000,
    PadCross = 0x4000,
    PadSquare = 0x8000
};
// The rest, such as HOME, the volume and the HOLD switch, means nothing here.
inline constexpr uint32_t allButtons = 0xF3F9;

// The arrow that the analog stick stands for.
class Stick {
public:
    // x and y go from 0 to 255 with 128 in the middle. The result, an arrow or 0, belongs to the held buttons. Call it each time.
    // The middle comes first, and again after a long time: a worn stick can rest anywhere, and that is no player.
    uint32_t arrow(int x, int y, int64_t milliseconds);

private:
    uint32_t now_ = 0;
    int64_t since_ = 0;
    bool wait_ = true;  // for the middle
};
// How far from the middle it counts as pressed, and how near as let go. Between them all stays as it is, because the numbers shake.
inline constexpr int stickPressed = 72, stickLetGo = 48;
inline constexpr int stickTurned = 24;           // how much further it has to be in another direction
inline constexpr int64_t longestStick = 30'000;  // milliseconds

// START on Downloads. App does nothing with it there.
bool start_turns_screen_off(const rb::View& view);

// In a library a short press of SELECT changes the view, and holding it this long opens the order.
inline constexpr int64_t sortHold = 500;  // milliseconds

// For App::key(key, repeated).
struct Press {
    rb::Key key;
    bool repeated = false;
    bool operator==(const Press&) const = default;
};

class Buttons {
public:
    // On consoles sold in Japan, Circle means OK and Cross means Back.
    explicit Buttons(bool circleIsOk) : circleIsOk_(circleIsOk) {}

    // `held`: the buttons that are down now. `view`: what is on the screen; its keys decide what L, R, SELECT and START
    // mean. While not listening, because a window of the PSP is open, all is ignored, and what is down then counts only after
    // it was let go. While the screen is off, any button turns it on and does nothing else.
    std::vector<Press> press(uint32_t held, int64_t milliseconds, const rb::View& view, bool listening = true);

    // Whether the screen should be on. Main turns it on or off when this changes.
    bool screen_on() const { return screenOn_; }
    // The PSP woke up, so its screen is on.
    void screen_is_on() { screenOn_ = true; }
    // When a button was down last, also while not listening.
    int64_t last_used() const { return lastUsed_; }

private:
    const bool circleIsOk_;
    bool screenOn_ = true;
    uint32_t before_ = 0, ignored_ = 0;
    int64_t since_ = 0, last_ = 0;  // of the button that repeats
    int64_t lastUsed_ = 0;
    std::optional<int64_t> selectSince_;  // SELECT is down, and it isn't known yet what for
};

// Whose text the PSP's keyboard is for. App can drop its request while the keyboard is still open.
class KeyboardRequest {
public:
    void opened(rb::Keyboard request) { request_ = std::move(request); }
    // `now` is View::keyboard. After false it stays false until the next opened.
    bool wanted(const std::optional<rb::Keyboard>& now) {
        if (now != request_) request_.reset();
        return request_.has_value();
    }

private:
    std::optional<rb::Keyboard> request_;
};
