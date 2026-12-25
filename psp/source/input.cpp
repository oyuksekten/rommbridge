#include "input.hpp"

#include "sbui/nav.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace {

bool has(const rb::View& view, rb::Key key) { return std::ranges::contains(view.keys, key, &std::pair<rb::Key, std::string>::first); }

}  // namespace

uint32_t stick_arrow(int x, int y) {
    const int right = x - 128, down = y - 128;
    if (std::max(std::abs(right), std::abs(down)) < 64) return 0;
    if (std::abs(right) > std::abs(down)) return right > 0 ? PadRight : PadLeft;
    return down > 0 ? PadDown : PadUp;
}

bool start_turns_screen_off(const rb::View& view) { return view.kind == rb::Kind::Downloads && !has(view, rb::Key::Downloads); }

std::vector<Press> Buttons::press(uint32_t held, int64_t milliseconds, const rb::View& view, bool listening) {
    constexpr uint32_t repeating = PadUp | PadDown | PadLeft | PadRight | PadL | PadR;
    held &= allButtons;
    if (held) lastUsed_ = milliseconds;
    if (!listening) ignored_ |= held;
    ignored_ &= held;
    uint32_t down = held & ~ignored_;
    if (!screenOn_ && (down & ~before_)) {
        screenOn_ = true;
        ignored_ |= held;
        down = 0;
    }
    const uint32_t fresh = down & ~before_;
    uint32_t repeated = 0;
    if ((down & repeating) != (before_ & repeating)) {
        since_ = milliseconds;
    } else if ((down & repeating) && sbui::repeat_fires(static_cast<long>(last_ - since_), static_cast<long>(milliseconds - since_))) {
        repeated = down & repeating;
    }
    last_ = milliseconds;
    before_ = down;

    const bool tabs = has(view, rb::Key::NextTab);
    const std::pair<uint32_t, rb::Key> meanings[] = {
        {PadUp, rb::Key::Up},
        {PadDown, rb::Key::Down},
        {PadLeft, rb::Key::Left},
        {PadRight, rb::Key::Right},
        {PadSquare, rb::Key::Select},
        {PadTriangle, rb::Key::Search},
        {PadStart, rb::Key::Downloads},
        {PadL, tabs ? rb::Key::PreviousTab : rb::Key::Previous},
        {PadR, tabs ? rb::Key::NextTab : rb::Key::Next},
        {circleIsOk_ ? PadCircle : PadCross, rb::Key::Ok},
        {circleIsOk_ ? PadCross : PadCircle, rb::Key::Back}};
    std::vector<Press> presses;
    for (const auto& [button, key] : meanings) {
        if (!((fresh | repeated) & button)) continue;
        if (button == PadStart && start_turns_screen_off(view)) screenOn_ = false;
        else presses.push_back({key, !(fresh & button)});
    }

    // Where there is no order to open, SELECT works at once.
    if (fresh & PadSelect) {
        if (has(view, rb::Key::Sort)) selectSince_ = milliseconds;
        else presses.push_back({rb::Key::ChangeView});
    }
    if (selectSince_) {
        const bool stillDown = down & PadSelect, isLong = milliseconds - *selectSince_ >= sortHold;
        if (!has(view, rb::Key::Sort) || (ignored_ & PadSelect) || !listening) {
            selectSince_.reset();
        } else if (isLong || !stillDown) {
            presses.push_back({isLong ? rb::Key::Sort : rb::Key::ChangeView});
            selectSince_.reset();
        }
    }
    return presses;
}
