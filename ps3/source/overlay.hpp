// The app's picture while the system draws over it, as the PS menu does: when to copy, when to draw, and what the log says
// about it. Without anything of the console, so that the PC tests cover it.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

inline constexpr int64_t renewMilliseconds = 500;  // how long the picture is still renewed after the system has ended
inline constexpr int flipMilliseconds = 200;       // the longest wait for a flip in one frame: one that never comes must not hang the app

// What the system says about its drawing. Times in milliseconds.
class Overlay {
public:
    void menu(bool open, int64_t time) { set(menu_, open, time); }
    void system_draws(bool draws, int64_t time) { set(draws_, draws, time); }

    bool open() const { return menu_ || draws_; }
    int64_t closed() const { return closed_; }  // when it was last closed
    // The system may have drawn into the picture that the app wants to show, so it has to be copied for every flip.
    bool renews(int64_t time) const { return open() || (wasOpen_ && time - closed_ < renewMilliseconds); }
    // Not while renewing either: a drawing takes some 100 ms, and what the system left would stay on the screen that long.
    bool may_draw(int64_t time, bool keyboardOpen) const { return !renews(time) && !keyboardOpen; }

private:
    void set(bool& which, bool value, int64_t time) {
        const bool before = open();
        which = value;
        wasOpen_ |= open();
        if (before && !open()) closed_ = time;
    }

    bool menu_ = false, draws_ = false, wasOpen_ = false;
    int64_t closed_ = 0;
};

// Which picture goes into the back buffer before a flip.
enum class Copy {
    None,    // it is there already
    Canvas,  // what the app drew
    Shown    // the one on the screen. Reading it back is slow
};

// The canvas and the two buffers that take turns on the screen.
class Pictures {
public:
    // Between these two the canvas holds half a picture, also when the drawing is given up.
    void drawing() { whole_ = fresh_ = false; }
    void drawn() { whole_ = fresh_ = true; }
    // Whether the next flip shows a new drawing.
    bool fresh() const { return fresh_; }
    // Whether a buffer is still to be renewed, because late flips took longer than the time for it.
    bool owes() const { return toRenew_ > 0; }

    // Shows what was drawn, or the last picture again. First wait, then copy: before the last flip has happened, the back
    // buffer is still on the screen. When it is late, nothing is done and this returns false: the next call waits for the same
    // flip again. With a second one behind it, nobody could tell which of them has come.
    // Console: bool wait() for that flip, false when it hasn't come yet; copy(Copy); flip().
    template <typename Console>
    bool flip(bool renews, Console& console) {
        if (!console.wait()) {
            if (renews) toRenew_ = 2;
            return false;
        }
        console.copy(next(renews));
        console.flip();
        return true;
    }

private:
    Copy next(bool renews) {
        const bool canvas = whole_ && (fresh_ || otherIsOld_ || renews || toRenew_ > 0);
        const Copy copy = canvas ? Copy::Canvas : otherIsOld_ ? Copy::Shown : Copy::None;
        if (canvas && toRenew_ > 0) --toRenew_;
        otherIsOld_ = fresh_;
        fresh_ = false;
        return copy;
    }

    bool whole_ = false;
    bool fresh_ = false;       // drawn, and not in any buffer yet
    bool otherIsOld_ = false;  // the back buffer still has the picture before the one on the screen
    int toRenew_ = 0;          // buffers that a late flip kept from being renewed, perhaps until the time for that was over
};

// ---- For the log

using Pixels = std::array<uint32_t, 64>;  // 0x00RRGGBB; the upper byte is ignored

// Where they are: in the middle of 8 x 8 equal parts of the screen.
constexpr uint32_t pixel_x(size_t i, uint32_t width) { return (2 * (static_cast<uint32_t>(i) % 8) + 1) * width / 16; }
constexpr uint32_t pixel_y(size_t i, uint32_t height) { return (2 * (static_cast<uint32_t>(i) / 8) + 1) * height / 16; }

// What became of the pixels that the app had put into a buffer.
struct Look {
    int changed = 0;
    // Of the changed ones, from 0 to 255: now, and as the app put them. 0 when there are none.
    int brightness = 0, before = 0;
};
inline Look look_at(const Pixels& now, const Pixels& put) {
    const auto brightness = [](uint32_t pixel) {
        return static_cast<int>((pixel >> 16 & 255) + (pixel >> 8 & 255) + (pixel & 255)) / 3;
    };
    Look look;
    for (size_t i = 0; i < now.size(); ++i) {
        if (((now[i] ^ put[i]) & 0xFFFFFF) == 0) continue;
        ++look.changed;
        look.brightness += brightness(now[i]);
        look.before += brightness(put[i]);
    }
    if (look.changed > 0) {
        look.brightness /= look.changed;
        look.before /= look.changed;
    }
    return look;
}

struct Flip {
    int64_t milliseconds = 0;        // when
    bool isNew = false;              // a new drawing
    std::optional<Look> look;        // at the back buffer, before the copy
    int64_t copyMicroseconds = 0;
};

// Tells what happened to the picture: once a second while the system draws, once when the renewing has ended, and at the
// first new drawing after it. Nothing at other times.
class OverlayWatch {
public:
    // For every flip, not for a frame that had to leave it out. renews: whether the picture was renewed for this one. Calls tell(const char* what, long long value) for
    // each line.
    template <typename Tell>
    void flipped(const Flip& flip, const Overlay& overlay, bool renews, Tell tell) {
        const int64_t time = flip.milliseconds, gap = last_ ? time - *last_ : 0;
        last_ = time;
        if (renews) {
            if (!watching_) begin(time);
            watching_ = true;
            awaitsNew_ = false;
            gap_ = std::max(gap_, gap);
            copy_ = std::max(copy_, flip.copyMicroseconds);
            if (flip.look && flip.look->changed >= worst_.changed) worst_ = *flip.look;
            if (overlay.open()) {
                lastChange_ = firstNew_ = -1;
                if (time - since_ >= 1000) {
                    tell_group(tell);
                    begin(time);
                }
            } else {
                if (flip.look && flip.look->changed > 0) lastChange_ = time - overlay.closed();
                if (flip.isNew && firstNew_ < 0) firstNew_ = time - overlay.closed();  // only after a late flip
            }
        } else if (watching_) {
            watching_ = false;
            awaitsNew_ = firstNew_ < 0;
            tell_group(tell);
            tell("overlay closed, last changed pixels after ms, -1 is none:", lastChange_);
            if (!awaitsNew_) tell(newPicture, firstNew_);
        }
        if (flip.isNew && awaitsNew_) {
            awaitsNew_ = false;
            tell(newPicture, time - overlay.closed());
        }
    }

private:
    static constexpr const char* newPicture = "overlay closed, first new picture after ms:";

    void begin(int64_t time) {
        since_ = time;
        worst_ = {};
        gap_ = copy_ = 0;
    }
    template <typename Tell>
    void tell_group(Tell& tell) const {
        tell("overlay, changed pixels of 64:", worst_.changed);
        if (worst_.changed > 0) {
            tell("overlay, their brightness of 255:", worst_.brightness);
            tell("overlay, their brightness before:", worst_.before);
        }
        tell("overlay, longest time between flips in ms:", gap_);
        tell("overlay, longest copy in us:", copy_);
    }

    std::optional<int64_t> last_;  // flip
    bool watching_ = false, awaitsNew_ = false;
    // Since the last lines:
    int64_t since_ = 0, gap_ = 0, copy_ = 0;
    Look worst_;  // the flip with the most changed pixels
    int64_t lastChange_ = -1, firstNew_ = -1;  // after closing
};

// Tells how many frames were left out so far because the flip before was late, at once and then at most once a second.
class LateFlips {
public:
    void add() { ++count_; }
    template <typename Tell>
    void tell(int64_t milliseconds, Tell tell) {
        if (count_ == told_ || (told_ > 0 && milliseconds < next_)) return;
        told_ = count_;
        next_ = milliseconds + 1000;
        tell("frames left out for a late flip, so far:", count_);
    }

private:
    int count_ = 0, told_ = 0;
    int64_t next_ = 0;
};
