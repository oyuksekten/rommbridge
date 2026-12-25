#include "input.hpp"

#include "sbui/nav.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace {

bool has(const rb::View& view, rb::Key key) { return std::ranges::contains(view.keys, key, &std::pair<rb::Key, std::string>::first); }

}  // namespace

uint32_t Stick::arrow(int x, int y, int64_t milliseconds) {
    const int right = x - 128, down = y - 128;
    const std::pair<uint32_t, int> ways[] = {{PadRight, right}, {PadLeft, -right}, {PadDown, down}, {PadUp, -down}};
    const auto [way, far] = *std::ranges::max_element(ways, {}, &std::pair<uint32_t, int>::second);
    if (far < stickLetGo) {
        wait_ = false;
        return now_ = 0;
    }
    if (wait_) return 0;
    if (now_ == 0 && far < stickPressed) return 0;
    if (now_ == 0) since_ = milliseconds;
    const int before = now_ == 0 ? 0 : std::ranges::find(ways, now_, &std::pair<uint32_t, int>::first)->second;
    if (now_ == 0 || (far >= stickPressed && far >= before + stickTurned)) now_ = way;
    if (milliseconds - since_ < longestStick) return now_;
    wait_ = true;
    return now_ = 0;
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
    if ((fresh & PadStart) && start_turns_screen_off(view)) {
        // What else is down would go on, unseen.
        screenOn_ = false;
        ignored_ |= held;
        before_ = 0;
        last_ = milliseconds;
        selectSince_.reset();
        return {};
    }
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
        presses.push_back({key, !(fresh & button)});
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
