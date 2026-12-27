#include "pace.hpp"

#include <algorithm>

namespace rb {

void Pace::second(uint64_t passed, size_t came, size_t left, bool going) {
    if (!going) return;
    if (passed > longestStep) passed = 0;
    if (!samples_.empty() && came < samples_.back().came) forget();  // another run
    if (samples_.empty()) return samples_.push_back({0, came});
    if (passed == 0) return;
    samples_.push_back({samples_.back().second + passed, came});
    while (samples_.size() > 2 && samples_[1].second + window <= samples_.back().second) samples_.pop_front();

    const uint64_t seconds = samples_.back().second - samples_.front().second;
    const size_t items = came - samples_.front().came;
    if (items == 0 || (seconds < window && (seconds < leastSeconds || items < leastItems))) {
        left_.reset();
        perHour_ = 0;
        return;
    }
    perHour_ = static_cast<uint32_t>(std::clamp<uint64_t>(uint64_t{items} * 3600 / seconds, 1, UINT32_MAX));
    const uint64_t now = uint64_t{left} * seconds / items, expected = left_ ? *left_ - std::min(*left_, passed) : 0;
    const uint64_t wrong = now > expected ? now - expected : expected - now;
    left_ = !left_ || wrong > std::max<uint64_t>(60, expected / 10) ? now : expected;
}

std::optional<uint64_t> seconds_for(uint64_t count, uint32_t perHour) {
    if (perHour == 0) return {};
    return (count * 3600 + perHour - 1) / perHour;
}

}  // namespace rb
