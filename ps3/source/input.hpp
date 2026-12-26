// What the buttons mean, and when. Without anything of the console, so that the PC tests cover it.
#pragma once
#include "rb/app.hpp"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

enum Button : uint32_t {
    PadUp = 1,
    PadDown = 2,
    PadLeft = 4,
    PadRight = 8,
    PadCross = 16,
    PadCircle = 32,
    PadSquare = 64,
    PadTriangle = 128,
    PadStart = 256,
    PadL1 = 512,
    PadR1 = 1024,
    PadL2 = 2048,
    PadR2 = 4096,
    PadSelect = 8192,
    PadR3 = 16384
};

// The arrow that an analog stick stands for, or 0. x and y go from 0 to 255 with 128 in the middle.
uint32_t stick_arrow(int x, int y);

class Buttons {
public:
    // On consoles sold in Japan, Circle means OK and Cross means Back.
    explicit Buttons(bool circleIsOk) : circleIsOk_(circleIsOk) {}

    // `held`: the Buttons that are down now. An arrow, L1 or R1 that stays down repeats. While not listening, for example because the
    // PS menu is open, all is ignored, and what is down then counts only after it was let go. reported: a pad sent something
    // new since the last call. The button that closed the menu can come with the first report after it, so that one is
    // ignored too, when it comes soon.
    std::vector<rb::Key> press(uint32_t held, int64_t milliseconds, bool listening, bool reported = true);
    // Whether this key, one of the last press, only repeats because its button is still down.
    bool repeated(rb::Key) const;
    // What is down at the next press counts only after it was let go. Unlike after not listening, a press right after that counts.
    void ignore_held() { ignoresHeld_ = true; }

private:
    const bool circleIsOk_;
    uint32_t before_ = 0, ignored_ = 0, repeats_ = 0;
    bool awaitsReport_ = false, ignoresHeld_ = false;
    int64_t deaf_ = 0;  // when it was last not listening
    int64_t since_ = 0, last_ = 0;  // of the button that repeats
};

// Whose text the PS3's keyboard is for. App can drop its request while the keyboard is still open.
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

// Tells once when the network works again after it didn't.
class NetworkWatch {
public:
    bool is_back(bool ready) {
        const bool back = ready && !ready_;
        ready_ = ready;
        return back;
    }

private:
    bool ready_ = true;
};

// Counts the frames that were skipped because the memory was short, for the log.
class SkippedFrames {
public:
    void add() { ++count_; }
    // Calls tell(count) at most once a minute, when there is something to tell. When it returns false, the next call tries
    // again.
    template <typename Tell>
    void tell(int64_t milliseconds, Tell tell) {
        if (count_ == 0 || milliseconds < next_ || !tell(count_)) return;
        count_ = 0;
        next_ = milliseconds + 60000;
    }

private:
    int count_ = 0;
    int64_t next_ = 0;
};

// What each thread does: work() until there is nothing left, then wait(). After stopping() it goes on until work() has
// nothing left, because App finishes something then.
template <typename Work, typename Stopping, typename Wait>
void work_until_stopped(Work work, Stopping stopping, Wait wait) {
    for (;;) {
        const bool last = stopping();
        if (work()) continue;
        if (last) return;
        wait();
    }
}
