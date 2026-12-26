#include "input.hpp"

#include "sbui/nav.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

uint32_t stick_arrow(int x, int y) {
    const int right = x - 128, down = y - 128;
    if (std::max(std::abs(right), std::abs(down)) < 64) return 0;
    if (std::abs(right) > std::abs(down)) return right > 0 ? PadRight : PadLeft;
    return down > 0 ? PadDown : PadUp;
}

std::vector<rb::Key> Buttons::press(uint32_t held, int64_t milliseconds, bool listening, bool reported) {
    constexpr uint32_t repeating = PadUp | PadDown | PadLeft | PadRight | PadL1 | PadR1;
    if (!listening) {
        ignored_ |= held;
        deaf_ = milliseconds;
        awaitsReport_ = true;
    } else if (awaitsReport_) {
        constexpr int64_t soon = 500;
        if (milliseconds - deaf_ <= soon) ignored_ |= held;
        awaitsReport_ = !reported && milliseconds - deaf_ <= soon;
    }
    if (std::exchange(ignoresHeld_, false)) ignored_ |= held;
    ignored_ &= held;
    const uint32_t down = held & ~ignored_, fresh = down & ~before_;

    uint32_t now = fresh;
    if ((down & repeating) != (before_ & repeating)) {
        since_ = milliseconds;
    } else if ((down & repeating) && sbui::repeat_fires(static_cast<long>(last_ - since_), static_cast<long>(milliseconds - since_))) {
        now |= down & repeating;
    }
    last_ = milliseconds;
    before_ = down;
    repeats_ = now & ~fresh;

    const std::pair<uint32_t, rb::Key> meanings[] = {
        {PadUp, rb::Key::Up},          {PadDown, rb::Key::Down},
        {PadLeft, rb::Key::Left},      {PadRight, rb::Key::Right},
        {PadSquare, rb::Key::Select},  {PadTriangle, rb::Key::Search},
        {PadStart, rb::Key::Downloads},
        {PadL1, rb::Key::Previous},    {PadR1, rb::Key::Next},
        {PadL2, rb::Key::PreviousLetter}, {PadR2, rb::Key::NextLetter},
        {PadSelect, rb::Key::ChangeView}, {PadR3, rb::Key::Sort},
        {circleIsOk_ ? PadCircle : PadCross, rb::Key::Ok},
        {circleIsOk_ ? PadCross : PadCircle, rb::Key::Back}};
    std::vector<rb::Key> keys;
    for (const auto& [button, key] : meanings)
        if (now & button) keys.push_back(key);
    return keys;
}

bool Buttons::repeated(rb::Key key) const {
    switch (key) {
        case rb::Key::Up: return repeats_ & PadUp;
        case rb::Key::Down: return repeats_ & PadDown;
        case rb::Key::Left: return repeats_ & PadLeft;
        case rb::Key::Right: return repeats_ & PadRight;
        case rb::Key::Previous: return repeats_ & PadL1;
        case rb::Key::Next: return repeats_ & PadR1;
        default: return false;  // no other one repeats
    }
}
